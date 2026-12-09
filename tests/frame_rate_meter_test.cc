#include "window/frame_rate_meter.h"

#include <gtest/gtest.h>

#include <thread>

namespace mocktail {
namespace window {
namespace {

constexpr uint64_t kMs = 1000000;

TEST(FrameRateMeterTest, FirstSampleOnlyStartsTheWindow) {
  FrameRateMeter meter(500 * kMs);
  FrameRateSample sample;
  meter.OnPresent(1 * kMs);
  EXPECT_FALSE(meter.Sample(10 * kMs, &sample));
  EXPECT_FALSE(meter.Sample(400 * kMs, &sample));
}

TEST(FrameRateMeterTest, ReportsRateAndSlowestFrame) {
  FrameRateMeter meter(500 * kMs);
  FrameRateSample sample;
  ASSERT_FALSE(meter.Sample(1000 * kMs, &sample));
  uint64_t now = 1000 * kMs;
  for (int frame = 0; frame < 30; ++frame) {
    now += frame == 10 ? 50 * kMs : 15 * kMs;
    meter.OnPresent(now);
  }
  ASSERT_TRUE(meter.Sample(1500 * kMs, &sample));
  EXPECT_DOUBLE_EQ(sample.frames_per_second, 60.0);
  EXPECT_DOUBLE_EQ(sample.slowest_frame_ms, 50.0);

  // A stalled game reports zero rather than the previous figures.
  ASSERT_TRUE(meter.Sample(2000 * kMs, &sample));
  EXPECT_DOUBLE_EQ(sample.frames_per_second, 0.0);
  EXPECT_DOUBLE_EQ(sample.slowest_frame_ms, 0.0);
}

TEST(FrameRateMeterTest, ResetForgetsThePreviousPresent) {
  FrameRateMeter meter(500 * kMs);
  FrameRateSample sample;
  meter.OnPresent(1 * kMs);
  meter.Reset();
  ASSERT_FALSE(meter.Sample(2000 * kMs, &sample));
  meter.OnPresent(2100 * kMs);
  meter.OnPresent(2110 * kMs);
  ASSERT_TRUE(meter.Sample(2500 * kMs, &sample));
  EXPECT_DOUBLE_EQ(sample.frames_per_second, 4.0);
  EXPECT_DOUBLE_EQ(sample.slowest_frame_ms, 10.0);
}

TEST(FrameRateMeterTest, CountsPresentsFromAnotherThread) {
  FrameRateMeter meter(500 * kMs);
  FrameRateSample sample;
  ASSERT_FALSE(meter.Sample(1000 * kMs, &sample));
  std::thread presenter([&meter] {
    for (uint64_t frame = 1; frame <= 1000; ++frame) {
      meter.OnPresent(1000 * kMs + frame * 100000);
    }
  });
  presenter.join();
  ASSERT_TRUE(meter.Sample(2000 * kMs, &sample));
  EXPECT_DOUBLE_EQ(sample.frames_per_second, 1000.0);
  EXPECT_DOUBLE_EQ(sample.slowest_frame_ms, 0.1);
}

TEST(FrameRateMeterTest, FormatsTheWindowTitle) {
  FrameRateSample sample;
  sample.frames_per_second = 59.6;
  sample.slowest_frame_ms = 33.4;
  EXPECT_EQ(FormatFrameRateTitle("Mocktail — Roblox", sample),
            "Mocktail — Roblox | 60 FPS | max 33 ms");
}

}  // namespace
}  // namespace window
}  // namespace mocktail
