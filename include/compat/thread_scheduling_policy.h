#ifndef MOCKTAIL_COMPAT_THREAD_SCHEDULING_POLICY_H_
#define MOCKTAIL_COMPAT_THREAD_SCHEDULING_POLICY_H_

#include <sched.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "compat/cpu_topology.h"

namespace mocktail::compat {

enum class ThreadRole {
  kDefault,
  kLatency,
  kBackground,
};

enum class CpuPlacementMode {
  kOff,
  kCcx,
};

struct ThreadSchedulingConfig {
  bool enabled = true;
  long timer_slack_ns = 1000;  // 0 disables PR_SET_TIMERSLACK override.
  int background_nice = 5;     // 0 disables setpriority override.
  CpuPlacementMode placement = CpuPlacementMode::kOff;
};

struct ThreadSchedulingStats {
  std::uint64_t latency_applied = 0;
  std::uint64_t background_applied = 0;
  std::uint64_t default_seen = 0;
  std::uint64_t slack_applied = 0;
  std::uint64_t nice_applied = 0;
  std::uint64_t affinity_applied = 0;
};

// Pure config parser (no env reads, testable directly).
ThreadSchedulingConfig ParseThreadSchedulingConfig(
    std::string_view master_policy, std::string_view timer_slack_ns,
    std::string_view background_nice, std::string_view cpu_placement);

// Reads config from process environment.
ThreadSchedulingConfig ReadThreadSchedulingConfigFromEnv();

// Table-driven classification of guest/host thread names.
ThreadRole ClassifyThreadName(std::string_view name);
std::string_view ThreadRoleName(ThreadRole role);

// Pure placement mask computation. Returns true and populates `out_mask` only
// when `placement == kCcx`, `domains.size() >= 2`, and `role != kDefault`.
bool ComputePlacementCpuSet(const std::vector<L3Domain>& domains,
                            std::size_t primary_index,
                            std::size_t secondary_index,
                            CpuPlacementMode placement, ThreadRole role,
                            cpu_set_t* out_mask);

// Initializes process-wide topology, original affinity mask, and env config
// once, returning a human-readable diagnostic line for the startup log.
std::string InitializeThreadSchedulingPolicy();

// Re-initializes from current environment (intended for tests/benchmarks).
void ResetThreadSchedulingPolicyForTesting();

// Applies scheduling policy for `role` to the calling thread.
void ApplyThreadRole(ThreadRole role);

// Classifies `name` (logging up to the first 64 classifications) and applies
// the resulting role to the calling thread.
void ApplyThreadPolicyForName(std::string_view name);

// Returns true and copies the original process affinity mask if CCX placement
// is active across >= 2 L3 domains (so child threads don't inherit a pinned
// creator's mask).
bool GetDefaultGuestCpuAffinity(cpu_set_t* out_mask);

// Returns current active config and counters.
ThreadSchedulingConfig ActiveThreadSchedulingConfig();
ThreadSchedulingStats GetThreadSchedulingStats();
std::string FormatThreadSchedulingSummary();

}  // namespace mocktail::compat

extern "C" {

// Exported symbol resolved lazily by stub_vulkan (etc2_decoder.cc) via dlsym.
void mocktail_thread_policy_apply_background();

}  // extern "C"

#endif  // MOCKTAIL_COMPAT_THREAD_SCHEDULING_POLICY_H_
