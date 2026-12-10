#ifndef MOCKTAIL_WINDOW_FRAME_RATE_METER_H_
#define MOCKTAIL_WINDOW_FRAME_RATE_METER_H_

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <mutex>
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

// Text of the in-game badge, " 60 FPS". The fixed width keeps the badge from
// changing size; the window title also carries the slowest frame.
inline std::string FormatFrameRateOverlay(const FrameRateSample& sample) {
  char text[16];
  std::snprintf(text, sizeof(text), "%3.0f FPS",
                std::min(sample.frames_per_second, 999.0));
  return text;
}

// Latest badge text, published by the main thread and copied by the Vulkan
// compositor while it presents.
class FrameRateOverlayText final {
 public:
  void Publish(const std::string& text) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (text.empty()) {
      text_.clear();
      revision_.store(0, std::memory_order_release);
      return;
    }
    if (text == text_ && revision_.load(std::memory_order_relaxed) != 0) {
      return;
    }
    text_ = text;
    revision_.store(++last_revision_, std::memory_order_release);
  }

  void Clear() { Publish(std::string()); }

  // 0 while hidden.
  uint64_t revision() const {
    return revision_.load(std::memory_order_acquire);
  }

  // Copies the NUL-terminated text and returns its revision, or 0 when hidden
  // or when it does not fit.
  uint64_t Copy(char* out, std::size_t capacity) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const uint64_t revision = revision_.load(std::memory_order_relaxed);
    if (revision == 0 || out == nullptr || capacity <= text_.size()) {
      return 0;
    }
    std::memcpy(out, text_.data(), text_.size());
    out[text_.size()] = '\0';
    return revision;
  }

 private:
  mutable std::mutex mutex_;
  std::string text_;
  // Never reused, so a consumer never mistakes new text for cached text.
  uint64_t last_revision_ = 0;
  std::atomic<uint64_t> revision_{0};
};

}  // namespace window
}  // namespace mocktail

#endif  // MOCKTAIL_WINDOW_FRAME_RATE_METER_H_
