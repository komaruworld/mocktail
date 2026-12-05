#include "compat/thread_scheduling_policy.h"

#include <errno.h>
#include <stdio.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>

namespace mocktail::compat {
namespace {

constexpr long kDefaultTimerSlackNs = 1000;
constexpr long kMaxTimerSlackNs = 100000000;
constexpr int kDefaultBackgroundNice = 5;
constexpr std::uint64_t kMaxClassifiedLogLines = 64;

bool EqualsIgnoreCase(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

bool ContainsIgnoreCase(std::string_view haystack, std::string_view needle) {
  if (needle.empty() || haystack.size() < needle.size()) {
    return false;
  }
  for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
    if (EqualsIgnoreCase(haystack.substr(i, needle.size()), needle)) {
      return true;
    }
  }
  return false;
}

bool IsExplicitOff(std::string_view value) {
  return EqualsIgnoreCase(value, "off") || value == "0" ||
         EqualsIgnoreCase(value, "false") || EqualsIgnoreCase(value, "no");
}

std::string_view SafeGetenv(const char* name) {
  const char* value = std::getenv(name);
  return value != nullptr ? std::string_view(value) : std::string_view();
}

struct ClassificationRule {
  std::string_view pattern;
  ThreadRole role;
};

constexpr std::array<ClassificationRule, 16> kBackgroundRules = {{
    {"httpclient", ThreadRole::kBackground},
    {"httpthreadpool", ThreadRole::kBackground},
    {"curl", ThreadRole::kBackground},
    {"assetcache", ThreadRole::kBackground},
    {"assetprovider", ThreadRole::kBackground},
    {"contentprovider", ThreadRole::kBackground},
    {"batchassetapi", ThreadRole::kBackground},
    {"etc2", ThreadRole::kBackground},
    {"decodeworker", ThreadRole::kBackground},
    {"texturecompos", ThreadRole::kBackground},
    {"videothreadpool", ThreadRole::kBackground},
    {"rtc-low-prio", ThreadRole::kBackground},
    {"analytics", ThreadRole::kBackground},
    {"telemetry", ThreadRole::kBackground},
    {"crash", ThreadRole::kBackground},
    {"loguploader", ThreadRole::kBackground},
}};

constexpr std::array<ClassificationRule, 9> kLatencyRules = {{
    {"main", ThreadRole::kLatency},
    {"render", ThreadRole::kLatency},
    {"surfacecontrol", ThreadRole::kLatency},
    {"input", ThreadRole::kLatency},
    {"taskscheduler", ThreadRole::kLatency},
    {"rbx worker", ThreadRole::kLatency},
    {"physics", ThreadRole::kLatency},
    {"simulation", ThreadRole::kLatency},
    {"sdl", ThreadRole::kLatency},
}};

struct PolicyState {
  std::mutex mutex;
  bool initialized = false;
  ThreadSchedulingConfig config;
  std::vector<L3Domain> domains;
  std::size_t primary_index = 0;
  std::size_t secondary_index = 0;
  bool has_original_mask = false;
  cpu_set_t original_mask{};
  bool has_ccx_masks = false;
  cpu_set_t primary_mask{};
  cpu_set_t secondary_mask{};
  std::atomic<std::uint64_t> classified_log_count{0};
  std::atomic<std::uint64_t> latency_applied{0};
  std::atomic<std::uint64_t> background_applied{0};
  std::atomic<std::uint64_t> default_seen{0};
  std::atomic<std::uint64_t> slack_applied{0};
  std::atomic<std::uint64_t> nice_applied{0};
  std::atomic<std::uint64_t> affinity_applied{0};
};

PolicyState& State() {
  static PolicyState* state = new PolicyState();
  return *state;
}

void InitializeLocked(PolicyState& s) {
  if (s.initialized) {
    return;
  }
  s.config = ReadThreadSchedulingConfigFromEnv();
  CPU_ZERO(&s.original_mask);
  s.has_original_mask =
      ::sched_getaffinity(0, sizeof(s.original_mask), &s.original_mask) == 0;

  const int initial_cpu = ::sched_getcpu();
  s.domains = DiscoverL3Domains(
      "/sys/devices/system/cpu",
      s.has_original_mask ? &s.original_mask : nullptr);

  s.has_ccx_masks = false;
  s.primary_index = 0;
  s.secondary_index = 0;
  if (s.config.enabled && s.config.placement == CpuPlacementMode::kCcx &&
      SelectPrimaryAndSecondaryDomains(s.domains, initial_cpu,
                                       &s.primary_index, &s.secondary_index)) {
    s.has_ccx_masks =
        ComputePlacementCpuSet(s.domains, s.primary_index, s.secondary_index,
                               s.config.placement, ThreadRole::kLatency,
                               &s.primary_mask) &&
        ComputePlacementCpuSet(s.domains, s.primary_index, s.secondary_index,
                               s.config.placement, ThreadRole::kBackground,
                               &s.secondary_mask);
  }
  s.initialized = true;
}

void EnsureInitialized() {
  PolicyState& s = State();
  std::lock_guard<std::mutex> lock(s.mutex);
  InitializeLocked(s);
}

void LogSyscallErrorOnce(std::atomic_flag& flag, const char* what, int err) {
  if (!flag.test_and_set(std::memory_order_relaxed)) {
    fprintf(stderr, "  [thread-policy] %s failed (%s); continuing unchanged\n",
            what, std::strerror(err));
  }
}

}  // namespace

ThreadSchedulingConfig ParseThreadSchedulingConfig(
    std::string_view master_policy, std::string_view timer_slack_ns,
    std::string_view background_nice, std::string_view cpu_placement) {
  ThreadSchedulingConfig config;
  if (!master_policy.empty() && IsExplicitOff(master_policy)) {
    config.enabled = false;
    config.timer_slack_ns = 0;
    config.background_nice = 0;
    config.placement = CpuPlacementMode::kOff;
    return config;
  }

  if (!timer_slack_ns.empty()) {
    if (IsExplicitOff(timer_slack_ns)) {
      config.timer_slack_ns = 0;
    } else {
      long parsed_slack = -1;
      const char* begin = timer_slack_ns.data();
      const char* end = begin + timer_slack_ns.size();
      const auto res = std::from_chars(begin, end, parsed_slack);
      if (res.ec == std::errc() && res.ptr == end && parsed_slack >= 1 &&
          parsed_slack <= kMaxTimerSlackNs) {
        config.timer_slack_ns = parsed_slack;
      } else {
        config.timer_slack_ns = kDefaultTimerSlackNs;
      }
    }
  }

  if (!background_nice.empty()) {
    if (IsExplicitOff(background_nice)) {
      config.background_nice = 0;
    } else {
      int parsed_nice = -1;
      const char* begin = background_nice.data();
      const char* end = begin + background_nice.size();
      const auto res = std::from_chars(begin, end, parsed_nice);
      if (res.ec == std::errc() && res.ptr == end && parsed_nice >= 0 &&
          parsed_nice <= 19) {
        config.background_nice = parsed_nice;
      } else {
        config.background_nice = kDefaultBackgroundNice;
      }
    }
  }

  if (EqualsIgnoreCase(cpu_placement, "ccx")) {
    config.placement = CpuPlacementMode::kCcx;
  } else {
    config.placement = CpuPlacementMode::kOff;
  }

  return config;
}

ThreadSchedulingConfig ReadThreadSchedulingConfigFromEnv() {
  return ParseThreadSchedulingConfig(
      SafeGetenv("MOCKTAIL_THREAD_POLICY"),
      SafeGetenv("MOCKTAIL_TIMER_SLACK_NS"),
      SafeGetenv("MOCKTAIL_BACKGROUND_NICE"),
      SafeGetenv("MOCKTAIL_CPU_PLACEMENT"));
}

ThreadRole ClassifyThreadName(std::string_view name) {
  if (name.empty()) {
    return ThreadRole::kDefault;
  }
  for (const auto& rule : kBackgroundRules) {
    if (ContainsIgnoreCase(name, rule.pattern)) {
      return rule.role;
    }
  }
  for (const auto& rule : kLatencyRules) {
    if (ContainsIgnoreCase(name, rule.pattern)) {
      return rule.role;
    }
  }
  return ThreadRole::kDefault;
}

std::string_view ThreadRoleName(ThreadRole role) {
  switch (role) {
    case ThreadRole::kDefault:
      return "default";
    case ThreadRole::kLatency:
      return "latency";
    case ThreadRole::kBackground:
      return "background";
  }
  return "default";
}

bool ComputePlacementCpuSet(const std::vector<L3Domain>& domains,
                            std::size_t primary_index,
                            std::size_t secondary_index,
                            CpuPlacementMode placement, ThreadRole role,
                            cpu_set_t* out_mask) {
  if (out_mask == nullptr || placement != CpuPlacementMode::kCcx ||
      domains.size() < 2 || role == ThreadRole::kDefault) {
    return false;
  }
  const std::size_t target_index =
      role == ThreadRole::kLatency ? primary_index : secondary_index;
  if (target_index >= domains.size() || domains[target_index].cpus.empty()) {
    return false;
  }
  CPU_ZERO(out_mask);
  for (int cpu : domains[target_index].cpus) {
    if (cpu >= 0 && cpu < CPU_SETSIZE) {
      CPU_SET(cpu, out_mask);
    }
  }
  return CPU_COUNT(out_mask) > 0;
}

std::string InitializeThreadSchedulingPolicy() {
  PolicyState& s = State();
  std::lock_guard<std::mutex> lock(s.mutex);
  InitializeLocked(s);

  std::ostringstream out;
  out << "  [thread-policy] enabled=" << (s.config.enabled ? 1 : 0)
      << " timer_slack_ns=" << s.config.timer_slack_ns
      << " background_nice=" << s.config.background_nice
      << " placement="
      << (s.config.placement == CpuPlacementMode::kCcx ? "ccx" : "off")
      << " l3_domains=" << s.domains.size();
  if (s.config.placement == CpuPlacementMode::kCcx && s.domains.size() < 2) {
    out << " (single-domain host; placement is a no-op)";
  } else if (s.has_ccx_masks) {
    out << " primary_domain=" << s.primary_index
        << " secondary_domain=" << s.secondary_index;
  }
  out << '\n';
  return out.str();
}

void ResetThreadSchedulingPolicyForTesting() {
  PolicyState& s = State();
  std::lock_guard<std::mutex> lock(s.mutex);
  s.initialized = false;
  s.classified_log_count.store(0, std::memory_order_relaxed);
  s.latency_applied.store(0, std::memory_order_relaxed);
  s.background_applied.store(0, std::memory_order_relaxed);
  s.default_seen.store(0, std::memory_order_relaxed);
  s.slack_applied.store(0, std::memory_order_relaxed);
  s.nice_applied.store(0, std::memory_order_relaxed);
  s.affinity_applied.store(0, std::memory_order_relaxed);
  InitializeLocked(s);
}

void ApplyThreadRole(ThreadRole role) {
  EnsureInitialized();
  PolicyState& s = State();

  if (!s.config.enabled) {
    return;
  }

  static std::atomic_flag slack_err = ATOMIC_FLAG_INIT;
  static std::atomic_flag nice_err = ATOMIC_FLAG_INIT;
  static std::atomic_flag affinity_err = ATOMIC_FLAG_INIT;

  if (role == ThreadRole::kLatency) {
    s.latency_applied.fetch_add(1, std::memory_order_relaxed);
    if (s.config.timer_slack_ns > 0) {
      if (::prctl(PR_SET_TIMERSLACK,
                  static_cast<unsigned long>(s.config.timer_slack_ns), 0, 0,
                  0) == 0) {
        s.slack_applied.fetch_add(1, std::memory_order_relaxed);
      } else {
        LogSyscallErrorOnce(slack_err, "prctl(PR_SET_TIMERSLACK)", errno);
      }
    }
    if (s.has_ccx_masks) {
      if (::sched_setaffinity(0, sizeof(s.primary_mask), &s.primary_mask) ==
          0) {
        s.affinity_applied.fetch_add(1, std::memory_order_relaxed);
      } else {
        LogSyscallErrorOnce(affinity_err, "sched_setaffinity(primary)", errno);
      }
    }
    return;
  }

  if (role == ThreadRole::kBackground) {
    s.background_applied.fetch_add(1, std::memory_order_relaxed);
    // Restore default kernel timer slack (0 resets to default 50 us) so
    // background threads do not inherit low slack from the main thread.
    if (::prctl(PR_SET_TIMERSLACK, 0UL, 0, 0, 0) != 0) {
      LogSyscallErrorOnce(slack_err, "prctl(PR_SET_TIMERSLACK, 0)", errno);
    }
    if (s.config.background_nice > 0) {
      const id_t tid = static_cast<id_t>(::syscall(SYS_gettid));
      errno = 0;
      const int current_nice = ::getpriority(PRIO_PROCESS, tid);
      if (errno == 0 && current_nice < s.config.background_nice) {
        if (::setpriority(PRIO_PROCESS, tid, s.config.background_nice) == 0) {
          s.nice_applied.fetch_add(1, std::memory_order_relaxed);
        } else {
          LogSyscallErrorOnce(nice_err, "setpriority(PRIO_PROCESS)", errno);
        }
      }
    }
    if (s.has_ccx_masks) {
      if (::sched_setaffinity(0, sizeof(s.secondary_mask), &s.secondary_mask) ==
          0) {
        s.affinity_applied.fetch_add(1, std::memory_order_relaxed);
      } else {
        LogSyscallErrorOnce(affinity_err, "sched_setaffinity(secondary)",
                            errno);
      }
    }
    return;
  }

  s.default_seen.fetch_add(1, std::memory_order_relaxed);
}

void ApplyThreadPolicyForName(std::string_view name) {
  EnsureInitialized();
  PolicyState& s = State();
  if (!s.config.enabled) {
    return;
  }
  const ThreadRole role = ClassifyThreadName(name);
  const std::uint64_t idx =
      s.classified_log_count.fetch_add(1, std::memory_order_relaxed);
  if (idx < kMaxClassifiedLogLines) {
    const std::string name_str(name);
    const std::string_view role_str = ThreadRoleName(role);
    fprintf(stderr, "  [thread-policy] classified name=%s role=%.*s\n",
            name_str.c_str(), static_cast<int>(role_str.size()),
            role_str.data());
  }
  ApplyThreadRole(role);
}

bool GetDefaultGuestCpuAffinity(cpu_set_t* out_mask) {
  if (out_mask == nullptr) {
    return false;
  }
  EnsureInitialized();
  PolicyState& s = State();
  if (!s.has_ccx_masks || !s.has_original_mask) {
    return false;
  }
  *out_mask = s.original_mask;
  return true;
}

ThreadSchedulingConfig ActiveThreadSchedulingConfig() {
  EnsureInitialized();
  return State().config;
}

ThreadSchedulingStats GetThreadSchedulingStats() {
  PolicyState& s = State();
  ThreadSchedulingStats stats;
  stats.latency_applied = s.latency_applied.load(std::memory_order_relaxed);
  stats.background_applied =
      s.background_applied.load(std::memory_order_relaxed);
  stats.default_seen = s.default_seen.load(std::memory_order_relaxed);
  stats.slack_applied = s.slack_applied.load(std::memory_order_relaxed);
  stats.nice_applied = s.nice_applied.load(std::memory_order_relaxed);
  stats.affinity_applied = s.affinity_applied.load(std::memory_order_relaxed);
  return stats;
}

std::string FormatThreadSchedulingSummary() {
  const ThreadSchedulingStats stats = GetThreadSchedulingStats();
  std::ostringstream out;
  out << "  [thread-policy] summary latency=" << stats.latency_applied
      << " background=" << stats.background_applied
      << " default=" << stats.default_seen
      << " slack_applied=" << stats.slack_applied
      << " nice_applied=" << stats.nice_applied
      << " affinity_applied=" << stats.affinity_applied << '\n';
  return out.str();
}

}  // namespace mocktail::compat

extern "C" __attribute__((visibility("default"))) void
mocktail_thread_policy_apply_background() {
  mocktail::compat::ApplyThreadRole(
      mocktail::compat::ThreadRole::kBackground);
}
