#ifndef MOCKTAIL_WINDOW_FRAME_RATE_METER_H_
#define MOCKTAIL_WINDOW_FRAME_RATE_METER_H_

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

namespace mocktail {
namespace window {

inline constexpr uint64_t kFrameRateSampleIntervalNs = 500000000ULL;

struct FrameRateSample {
  double frames_per_second = 0.0;
  // Longest time between two presented frames in the sample: a stutter shows
  // up here even when the average frame rate looks fine.
  double slowest_frame_ms = 0.0;
};

// Measures the presented frame rate for the optional FPS display.
// OnPresent runs on the presenting thread; Sample and Reset run on the main
// thread.
class FrameRateMeter final {
 public:
  explicit FrameRateMeter(
      uint64_t sample_interval_ns = kFrameRateSampleIntervalNs)
      : sample_interval_ns_(sample_interval_ns) {}

  void OnPresent(uint64_t now_ns) {
    const uint64_t previous =
        last_present_ns_.exchange(now_ns, std::memory_order_relaxed);
    if (previous != 0 && now_ns > previous) {
      const uint64_t gap = now_ns - previous;
      uint64_t slowest = slowest_gap_ns_.load(std::memory_order_relaxed);
      while (gap > slowest &&
             !slowest_gap_ns_.compare_exchange_weak(
                 slowest, gap, std::memory_order_relaxed)) {
      }
    }
    frames_.fetch_add(1, std::memory_order_relaxed);
  }

  // Returns true once per interval with the frames presented since the
  // previous sample.
  bool Sample(uint64_t now_ns, FrameRateSample* sample) {
    if (sample == nullptr) {
      return false;
    }
    if (window_start_ns_ == 0 || now_ns < window_start_ns_) {
      window_start_ns_ = now_ns;
      frames_.store(0, std::memory_order_relaxed);
      slowest_gap_ns_.store(0, std::memory_order_relaxed);
      return false;
    }
    const uint64_t elapsed_ns = now_ns - window_start_ns_;
    if (elapsed_ns < sample_interval_ns_) {
      return false;
    }
    const uint64_t frames = frames_.exchange(0, std::memory_order_relaxed);
    const uint64_t slowest =
        slowest_gap_ns_.exchange(0, std::memory_order_relaxed);
    window_start_ns_ = now_ns;
    sample->frames_per_second =
        static_cast<double>(frames) * 1e9 / static_cast<double>(elapsed_ns);
    sample->slowest_frame_ms = static_cast<double>(slowest) / 1e6;
    return true;
  }

  void Reset() {
    window_start_ns_ = 0;
    frames_.store(0, std::memory_order_relaxed);
    slowest_gap_ns_.store(0, std::memory_order_relaxed);
    last_present_ns_.store(0, std::memory_order_relaxed);
  }

 private:
  const uint64_t sample_interval_ns_;
  uint64_t window_start_ns_ = 0;
  std::atomic<uint64_t> frames_{0};
  std::atomic<uint64_t> slowest_gap_ns_{0};
  std::atomic<uint64_t> last_present_ns_{0};
};

// "Mocktail — Roblox | 60 FPS | max 17 ms"
inline std::string FormatFrameRateTitle(const std::string& base_title,
                                        const FrameRateSample& sample) {
  char suffix[64];
  std::snprintf(suffix, sizeof(suffix), " | %.0f FPS | max %.0f ms",
                sample.frames_per_second, sample.slowest_frame_ms);
  return base_title + suffix;
}

}  // namespace window
}  // namespace mocktail

#endif  // MOCKTAIL_WINDOW_FRAME_RATE_METER_H_
