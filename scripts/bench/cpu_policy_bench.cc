#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <fstream>
#include <iostream>
#include <mutex>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

#include "compat/thread_scheduling_policy.h"

namespace {

constexpr uint64_t kNsPerSec = 1000000000ULL;
constexpr uint64_t kFrameIntervalNs = kNsPerSec / 240ULL;  // 4,166,666 ns

uint64_t MonotonicNs() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint64_t>(ts.tv_sec) * kNsPerSec +
         static_cast<uint64_t>(ts.tv_nsec);
}

void SleepAbsNs(uint64_t deadline_ns) {
  timespec ts{};
  ts.tv_sec = static_cast<time_t>(deadline_ns / kNsPerSec);
  ts.tv_nsec = static_cast<long>(deadline_ns % kNsPerSec);
  while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr) ==
         EINTR) {
  }
}

struct CtxtSwitches {
  uint64_t voluntary = 0;
  uint64_t nonvoluntary = 0;
};

CtxtSwitches ReadProcStatusCtxt() {
  CtxtSwitches out;
  std::ifstream in("/proc/self/status");
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind("voluntary_ctxt_switches:", 0) == 0) {
      out.voluntary = std::strtoull(line.c_str() + 24, nullptr, 10);
    } else if (line.rfind("nonvoluntary_ctxt_switches:", 0) == 0) {
      out.nonvoluntary = std::strtoull(line.c_str() + 27, nullptr, 10);
    }
  }
  return out;
}

void BackgroundWorkerLoop(std::atomic<bool>* stop, int id) {
  const char* name = (id % 2 == 0) ? "HttpClient" : "ETC2Decode";
  (void)pthread_setname_np(pthread_self(), name);
  mocktail::compat::ApplyThreadPolicyForName(name);

  // 2 MiB working set per background worker to contend on L3/CPU if unpinned.
  constexpr size_t kBufWords = (2U * 1024U * 1024U) / sizeof(uint64_t);
  std::vector<uint64_t> buf(kBufWords, static_cast<uint64_t>(id + 1));
  uint64_t acc = static_cast<uint64_t>(id + 1);
  size_t idx = 0;
  while (!stop->load(std::memory_order_relaxed)) {
    for (int k = 0; k < 512; ++k) {
      buf[idx] = buf[idx] * 6364136223846793005ULL + acc;
      acc ^= buf[idx];
      idx = (idx + 17) % kBufWords;
    }
  }
  if (acc == 0xdeadbeefULL) {
    fprintf(stderr, "ignore %llu\n", static_cast<unsigned long long>(acc));
  }
}

struct SummaryStats {
  double mean = 0.0;
  int64_t p50 = 0;
  int64_t p99 = 0;
  int64_t p999 = 0;
  int64_t max = 0;
};

SummaryStats ComputeStats(std::vector<int64_t> vals) {
  SummaryStats s;
  if (vals.empty()) return s;
  double sum = 0.0;
  for (int64_t v : vals) sum += static_cast<double>(v);
  s.mean = sum / static_cast<double>(vals.size());
  std::sort(vals.begin(), vals.end());
  auto pct = [&](double p) -> int64_t {
    const size_t idx = static_cast<size_t>(
        p * static_cast<double>(vals.size() - 1));
    return vals[idx];
  };
  s.p50 = pct(0.50);
  s.p99 = pct(0.99);
  s.p999 = pct(0.999);
  s.max = vals.back();
  return s;
}

void PrintJsonResult(const std::string& mode, int duration_ms, int bg_threads,
                     long timerslack_ns, uint64_t misses,
                     const CtxtSwitches& ctxt_delta,
                     const std::vector<int64_t>& samples) {
  const SummaryStats st = ComputeStats(samples);
  const double miss_rate =
      samples.empty()
          ? 0.0
          : static_cast<double>(misses) / static_cast<double>(samples.size());
  printf("{\n");
  printf("  \"mode\": \"%s\",\n", mode.c_str());
  printf("  \"duration_ms\": %d,\n", duration_ms);
  printf("  \"bg_threads\": %d,\n", bg_threads);
  printf("  \"timerslack_ns\": %ld,\n", timerslack_ns);
  printf("  \"count\": %zu,\n", samples.size());
  printf("  \"misses\": %llu,\n", static_cast<unsigned long long>(misses));
  printf("  \"miss_rate\": %.8f,\n", miss_rate);
  printf("  \"mean_ns\": %.2f,\n", st.mean);
  printf("  \"p50_ns\": %lld,\n", static_cast<long long>(st.p50));
  printf("  \"p99_ns\": %lld,\n", static_cast<long long>(st.p99));
  printf("  \"p999_ns\": %lld,\n", static_cast<long long>(st.p999));
  printf("  \"max_ns\": %lld,\n", static_cast<long long>(st.max));
  printf("  \"voluntary_ctxt_switches\": %llu,\n",
         static_cast<unsigned long long>(ctxt_delta.voluntary));
  printf("  \"nonvoluntary_ctxt_switches\": %llu,\n",
         static_cast<unsigned long long>(ctxt_delta.nonvoluntary));
  printf("  \"samples_ns\": [");
  for (size_t i = 0; i < samples.size(); ++i) {
    printf("%s%lld", i == 0 ? "" : ",", static_cast<long long>(samples[i]));
  }
  printf("]\n}\n");
}

int RunTimerBench(const std::string& mode, int duration_ms, int bg_threads) {
  (void)mocktail::compat::InitializeThreadSchedulingPolicy();
  (void)pthread_setname_np(pthread_self(), "MainThread");
  mocktail::compat::ApplyThreadRole(mocktail::compat::ThreadRole::kLatency);
  const long slack = ::prctl(PR_GET_TIMERSLACK, 0, 0, 0, 0);

  std::atomic<bool> stop{false};
  std::vector<std::thread> bg;
  for (int i = 0; i < bg_threads; ++i) {
    bg.emplace_back(BackgroundWorkerLoop, &stop, i);
  }
  if (bg_threads > 0) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }

  const size_t expected_samples =
      std::max<size_t>(1, (static_cast<size_t>(duration_ms) * 240U) / 1000U);
  std::vector<int64_t> overshoots;
  overshoots.reserve(expected_samples);
  uint64_t misses = 0;

  const CtxtSwitches ctxt_start = ReadProcStatusCtxt();
  uint64_t next_deadline = MonotonicNs() + kFrameIntervalNs;
  for (size_t i = 0; i < expected_samples; ++i) {
    SleepAbsNs(next_deadline);
    const uint64_t woken = MonotonicNs();
    const int64_t overshoot =
        static_cast<int64_t>(woken) - static_cast<int64_t>(next_deadline);
    overshoots.push_back(overshoot);
    if (overshoot > static_cast<int64_t>(kFrameIntervalNs / 4)) {
      ++misses;
    }
    next_deadline += kFrameIntervalNs;
    if (woken >= next_deadline) {
      next_deadline = woken + kFrameIntervalNs;
    }
  }
  const CtxtSwitches ctxt_end = ReadProcStatusCtxt();

  stop.store(true, std::memory_order_relaxed);
  for (auto& t : bg) t.join();

  const CtxtSwitches delta{
      ctxt_end.voluntary - ctxt_start.voluntary,
      ctxt_end.nonvoluntary - ctxt_start.nonvoluntary,
  };
  PrintJsonResult(mode, duration_ms, bg_threads, slack, misses, delta,
                  overshoots);
  return 0;
}

int RunFrameBench(int duration_ms, int bg_threads) {
  (void)mocktail::compat::InitializeThreadSchedulingPolicy();
  (void)pthread_setname_np(pthread_self(), "MainThread");
  mocktail::compat::ApplyThreadRole(mocktail::compat::ThreadRole::kLatency);
  const long slack = ::prctl(PR_GET_TIMERSLACK, 0, 0, 0, 0);

  // 8 MiB shared working set (fits inside one 16 MiB Zen 2 L3 CCX, thrashes
  // across Infinity Fabric if Main and Render sit on different CCXs).
  constexpr size_t kBufWords = (8U * 1024U * 1024U) / sizeof(uint64_t);
  std::vector<uint64_t> shared_buf(kBufWords, 1ULL);

  std::mutex mtx;
  std::condition_variable cv_render;
  std::condition_variable cv_done;
  uint64_t frame_seq = 0;
  uint64_t render_done_seq = 0;
  bool render_stop = false;

  std::thread render_thread([&]() {
    (void)pthread_setname_np(pthread_self(), "RenderThread");
    mocktail::compat::ApplyThreadRole(mocktail::compat::ThreadRole::kLatency);
    uint64_t last_seen = 0;
    for (;;) {
      std::unique_lock<std::mutex> lock(mtx);
      cv_render.wait(lock, [&]() {
        return render_stop || frame_seq > last_seen;
      });
      if (render_stop) return;
      const uint64_t seq = frame_seq;
      lock.unlock();

      // Strided read/modify pass over 8 MiB shared working set (~128 KB slice
      // per frame, rotating through the 8 MiB buffer to stay L3-resident).
      const size_t start = ((seq * 16384U) % kBufWords);
      uint64_t checksum = 0;
      for (size_t i = 0; i < 16384U; ++i) {
        const size_t idx = (start + i * 8U) % kBufWords;
        const uint64_t v = shared_buf[idx] + 1ULL;
        shared_buf[idx] = v;
        checksum ^= v;
      }
      if (checksum == 0xdeadbeefULL) {
        fprintf(stderr, "ignore %llu\n",
                static_cast<unsigned long long>(checksum));
      }

      lock.lock();
      last_seen = seq;
      render_done_seq = seq;
      lock.unlock();
      cv_done.notify_one();
    }
  });

  std::atomic<bool> stop_bg{false};
  std::vector<std::thread> bg;
  for (int i = 0; i < bg_threads; ++i) {
    bg.emplace_back(BackgroundWorkerLoop, &stop_bg, i);
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  const size_t expected_frames =
      std::max<size_t>(1, (static_cast<size_t>(duration_ms) * 240U) / 1000U);
  std::vector<int64_t> frame_times;
  frame_times.reserve(expected_frames);
  uint64_t misses = 0;

  const CtxtSwitches ctxt_start = ReadProcStatusCtxt();
  uint64_t next_deadline = MonotonicNs() + kFrameIntervalNs;
  for (size_t i = 0; i < expected_frames; ++i) {
    const uint64_t t0 = MonotonicNs();
    const size_t start = ((i * 16384U) % kBufWords);
    for (size_t j = 0; j < 16384U; ++j) {
      const size_t idx = (start + j * 8U) % kBufWords;
      shared_buf[idx] ^= static_cast<uint64_t>(i + j);
    }
    {
      std::lock_guard<std::mutex> lock(mtx);
      ++frame_seq;
    }
    cv_render.notify_one();
    {
      std::unique_lock<std::mutex> lock(mtx);
      cv_done.wait(lock, [&]() { return render_done_seq == frame_seq; });
    }
    const uint64_t t_work_end = MonotonicNs();
    const int64_t work_ns =
        static_cast<int64_t>(t_work_end) - static_cast<int64_t>(t0);
    frame_times.push_back(work_ns);
    if (t_work_end > next_deadline) {
      ++misses;
    }
    SleepAbsNs(next_deadline);
    const uint64_t now = MonotonicNs();
    next_deadline += kFrameIntervalNs;
    if (now >= next_deadline) {
      next_deadline = now + kFrameIntervalNs;
    }
  }
  const CtxtSwitches ctxt_end = ReadProcStatusCtxt();

  {
    std::lock_guard<std::mutex> lock(mtx);
    render_stop = true;
  }
  cv_render.notify_one();
  render_thread.join();

  stop_bg.store(true, std::memory_order_relaxed);
  for (auto& t : bg) t.join();

  const CtxtSwitches delta{
      ctxt_end.voluntary - ctxt_start.voluntary,
      ctxt_end.nonvoluntary - ctxt_start.nonvoluntary,
  };
  PrintJsonResult("frame", duration_ms, bg_threads, slack, misses, delta,
                  frame_times);
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  std::string mode = "timer-idle";
  int duration_ms = 500;
  int bg_threads = 12;

  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
      mode = argv[++i];
    } else if (std::strcmp(argv[i], "--duration-s") == 0 && i + 1 < argc) {
      duration_ms = std::atoi(argv[++i]) * 1000;
    } else if (std::strcmp(argv[i], "--duration-ms") == 0 && i + 1 < argc) {
      duration_ms = std::atoi(argv[++i]);
    } else if (std::strcmp(argv[i], "--bg-threads") == 0 && i + 1 < argc) {
      bg_threads = std::atoi(argv[++i]);
    }
  }

  if (mode == "timer-idle") {
    return RunTimerBench(mode, duration_ms, 0);
  }
  if (mode == "timer-loaded") {
    return RunTimerBench(mode, duration_ms, bg_threads);
  }
  if (mode == "frame") {
    return RunFrameBench(duration_ms, bg_threads);
  }
  fprintf(stderr, "unknown mode: %s\n", mode.c_str());
  return 2;
}
