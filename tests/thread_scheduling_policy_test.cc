#include "compat/thread_scheduling_policy.h"

#include <gtest/gtest.h>
#include <pthread.h>
#include <sched.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <atomic>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#include "compat/bionic_prctl_runtime.h"
#include "compat/bionic_pthread_create_runtime.h"
#include "compat/cpu_topology.h"

namespace mocktail::compat {
namespace {

class ScopedEnvVar {
 public:
  ScopedEnvVar(const char* name, const char* value) : name_(name) {
    const char* prev = std::getenv(name);
    if (prev != nullptr) {
      had_prev_ = true;
      prev_value_ = prev;
    }
    if (value != nullptr) {
      setenv(name_.c_str(), value, 1);
    } else {
      unsetenv(name_.c_str());
    }
  }

  ~ScopedEnvVar() {
    if (had_prev_) {
      setenv(name_.c_str(), prev_value_.c_str(), 1);
    } else {
      unsetenv(name_.c_str());
    }
  }

 private:
  std::string name_;
  bool had_prev_ = false;
  std::string prev_value_;
};

TEST(ThreadSchedulingPolicyTest, ParsesConfigDefaultsAndOverrides) {
  const auto def = ParseThreadSchedulingConfig("", "", "", "");
  EXPECT_TRUE(def.enabled);
  EXPECT_EQ(def.timer_slack_ns, 1000);
  EXPECT_EQ(def.background_nice, 5);
  EXPECT_EQ(def.placement, CpuPlacementMode::kOff);

  const auto custom = ParseThreadSchedulingConfig("1", "500", "10", "ccx");
  EXPECT_TRUE(custom.enabled);
  EXPECT_EQ(custom.timer_slack_ns, 500);
  EXPECT_EQ(custom.background_nice, 10);
  EXPECT_EQ(custom.placement, CpuPlacementMode::kCcx);

  const auto sub_off =
      ParseThreadSchedulingConfig("", "off", "off", "off");
  EXPECT_TRUE(sub_off.enabled);
  EXPECT_EQ(sub_off.timer_slack_ns, 0);
  EXPECT_EQ(sub_off.background_nice, 0);
  EXPECT_EQ(sub_off.placement, CpuPlacementMode::kOff);

  const auto invalid =
      ParseThreadSchedulingConfig("", "notanumber", "99", "bogus");
  EXPECT_TRUE(invalid.enabled);
  EXPECT_EQ(invalid.timer_slack_ns, 1000);
  EXPECT_EQ(invalid.background_nice, 5);
  EXPECT_EQ(invalid.placement, CpuPlacementMode::kOff);

  const auto master_off =
      ParseThreadSchedulingConfig("off", "500", "10", "ccx");
  EXPECT_FALSE(master_off.enabled);
  EXPECT_EQ(master_off.timer_slack_ns, 0);
  EXPECT_EQ(master_off.background_nice, 0);
  EXPECT_EQ(master_off.placement, CpuPlacementMode::kOff);
}

TEST(ThreadSchedulingPolicyTest, ClassifiesThreadNamesDeterministically) {
  EXPECT_EQ(ClassifyThreadName(""), ThreadRole::kDefault);
  EXPECT_EQ(ClassifyThreadName("UnrelatedThread"), ThreadRole::kDefault);

  EXPECT_EQ(ClassifyThreadName("MainThread"), ThreadRole::kLatency);
  EXPECT_EQ(ClassifyThreadName("RenderJob"), ThreadRole::kLatency);
  EXPECT_EQ(ClassifyThreadName("SurfaceControll"), ThreadRole::kLatency);
  EXPECT_EQ(ClassifyThreadName("InputPump"), ThreadRole::kLatency);
  EXPECT_EQ(ClassifyThreadName("TaskScheduler"), ThreadRole::kLatency);
  EXPECT_EQ(ClassifyThreadName("RBX Worker 1"), ThreadRole::kLatency);

  EXPECT_EQ(ClassifyThreadName("HttpClient"), ThreadRole::kBackground);
  EXPECT_EQ(ClassifyThreadName("HttpThreadPool"), ThreadRole::kBackground);
  EXPECT_EQ(ClassifyThreadName("BatchAssetApi"), ThreadRole::kBackground);
  EXPECT_EQ(ClassifyThreadName("VideoThreadPool"), ThreadRole::kBackground);
  EXPECT_EQ(ClassifyThreadName("rtc-low-prio"), ThreadRole::kBackground);
  EXPECT_EQ(ClassifyThreadName("CurlMulti"), ThreadRole::kBackground);
  EXPECT_EQ(ClassifyThreadName("AssetCacheRead"), ThreadRole::kBackground);
  EXPECT_EQ(ClassifyThreadName("ETC2Decode"), ThreadRole::kBackground);
  EXPECT_EQ(ClassifyThreadName("DecodeWorker"), ThreadRole::kBackground);
  EXPECT_EQ(ClassifyThreadName("TextureComposit"), ThreadRole::kBackground);
}

TEST(ThreadSchedulingPolicyTest, ComputesPlacementCpuSetOnlyForMultiDomainCcx) {
  const std::vector<L3Domain> single = {{{0, 1, 2, 3}, 2}};
  cpu_set_t mask;
  EXPECT_FALSE(ComputePlacementCpuSet(single, 0, 0, CpuPlacementMode::kCcx,
                                      ThreadRole::kLatency, &mask));

  const std::vector<L3Domain> dual = {
      {{0, 1, 2, 6, 7, 8}, 3},
      {{3, 4, 5, 9, 10, 11}, 3},
  };
  EXPECT_FALSE(ComputePlacementCpuSet(dual, 0, 1, CpuPlacementMode::kOff,
                                      ThreadRole::kLatency, &mask));
  EXPECT_FALSE(ComputePlacementCpuSet(dual, 0, 1, CpuPlacementMode::kCcx,
                                      ThreadRole::kDefault, &mask));

  ASSERT_TRUE(ComputePlacementCpuSet(dual, 0, 1, CpuPlacementMode::kCcx,
                                     ThreadRole::kLatency, &mask));
  EXPECT_TRUE(CPU_ISSET(0, &mask));
  EXPECT_TRUE(CPU_ISSET(8, &mask));
  EXPECT_FALSE(CPU_ISSET(3, &mask));

  ASSERT_TRUE(ComputePlacementCpuSet(dual, 0, 1, CpuPlacementMode::kCcx,
                                     ThreadRole::kBackground, &mask));
  EXPECT_TRUE(CPU_ISSET(3, &mask));
  EXPECT_TRUE(CPU_ISSET(11, &mask));
  EXPECT_FALSE(CPU_ISSET(0, &mask));
}

TEST(ThreadSchedulingPolicyTest, LatencyRoleSetsTimerSlackAndOffLeavesUntouched) {
  ScopedEnvVar master("MOCKTAIL_THREAD_POLICY", "1");
  ScopedEnvVar slack("MOCKTAIL_TIMER_SLACK_NS", "1234");
  ScopedEnvVar nice("MOCKTAIL_BACKGROUND_NICE", "5");
  ScopedEnvVar placement("MOCKTAIL_CPU_PLACEMENT", "off");
  ResetThreadSchedulingPolicyForTesting();

  std::thread t([]() {
    ApplyThreadRole(ThreadRole::kLatency);
    const long active = ::prctl(PR_GET_TIMERSLACK, 0, 0, 0, 0);
    EXPECT_EQ(active, 1234L);
  });
  t.join();

  ScopedEnvVar master_off("MOCKTAIL_THREAD_POLICY", "off");
  ResetThreadSchedulingPolicyForTesting();
  std::thread t_off([]() {
    const long before = ::prctl(PR_GET_TIMERSLACK, 0, 0, 0, 0);
    ApplyThreadRole(ThreadRole::kLatency);
    const long after = ::prctl(PR_GET_TIMERSLACK, 0, 0, 0, 0);
    EXPECT_EQ(before, after);
  });
  t_off.join();
}

TEST(ThreadSchedulingPolicyTest, BackgroundRoleRaisesNiceAndNeverLowersIt) {
  ScopedEnvVar master("MOCKTAIL_THREAD_POLICY", "1");
  ScopedEnvVar slack("MOCKTAIL_TIMER_SLACK_NS", "1000");
  ScopedEnvVar nice("MOCKTAIL_BACKGROUND_NICE", "7");
  ScopedEnvVar placement("MOCKTAIL_CPU_PLACEMENT", "off");
  ResetThreadSchedulingPolicyForTesting();

  std::thread t([]() {
    const id_t tid = static_cast<id_t>(::syscall(SYS_gettid));
    errno = 0;
    const int initial = ::getpriority(PRIO_PROCESS, tid);
    ASSERT_EQ(errno, 0);
    if (initial < 7) {
      ApplyThreadRole(ThreadRole::kBackground);
      errno = 0;
      EXPECT_EQ(::getpriority(PRIO_PROCESS, tid), 7);
    }

    // Raise nice further to 11, then re-apply target 7: must stay >= 11.
    ASSERT_EQ(::setpriority(PRIO_PROCESS, tid, 11), 0);
    ApplyThreadRole(ThreadRole::kBackground);
    errno = 0;
    EXPECT_GE(::getpriority(PRIO_PROCESS, tid), 11);
  });
  t.join();
}

TEST(ThreadSchedulingPolicyTest, PrctlSetNameAndPthreadSetnameNotifyObserver) {
  static std::atomic<int> calls{0};
  static std::string last_name;
  ConfigureBionicPrctlThreadNameObserver([](const char* name) noexcept {
    last_name = name != nullptr ? name : "";
    calls.fetch_add(1, std::memory_order_relaxed);
  });

  std::thread t([]() {
    ASSERT_EQ(mocktail_bionic_prctl(
                  PR_SET_NAME, reinterpret_cast<unsigned long>("HttpClient"), 0,
                  0, 0),
              0);
    EXPECT_EQ(last_name, "HttpClient");
    ASSERT_EQ(mocktail_bionic_pthread_setname_np(pthread_self(), "RenderJob"),
              0);
    EXPECT_EQ(last_name, "RenderJob");
  });
  t.join();
  EXPECT_EQ(calls.load(std::memory_order_relaxed), 2);
  ConfigureBionicPrctlThreadNameObserver(nullptr);
}

TEST(ThreadSchedulingPolicyTest, BionicPthreadCreateWorksWithDefaultAffinity) {
  cpu_set_t full_mask;
  CPU_ZERO(&full_mask);
  ASSERT_EQ(sched_getaffinity(0, sizeof(full_mask), &full_mask), 0);
  ConfigureBionicPthreadDefaultCpuAffinity(&full_mask);

  pthread_t thread{};
  auto* entry = +[](void* arg) -> void* {
    *static_cast<bool*>(arg) = true;
    return nullptr;
  };
  bool ran = false;
  ASSERT_EQ(mocktail_bionic_pthread_create(&thread, nullptr, entry, &ran), 0);
  ASSERT_EQ(pthread_join(thread, nullptr), 0);
  EXPECT_TRUE(ran);

  ConfigureBionicPthreadDefaultCpuAffinity(nullptr);
}

}  // namespace
}  // namespace mocktail::compat
