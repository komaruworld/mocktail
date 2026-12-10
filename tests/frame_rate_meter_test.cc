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

TEST(FrameRateMeterTest, FormatsTheBadgeWithAFixedWidth) {
  FrameRateSample sample;
  sample.frames_per_second = 59.6;
  sample.slowest_frame_ms = 17.2;
  EXPECT_EQ(FormatFrameRateOverlay(sample), " 60 FPS");
  sample.frames_per_second = 144.0;
  sample.slowest_frame_ms = 120.0;
  EXPECT_EQ(FormatFrameRateOverlay(sample), "144 FPS");
  sample.frames_per_second = 1500.0;
  EXPECT_EQ(FormatFrameRateOverlay(sample), "999 FPS");
}

TEST(FrameRateOverlayTextTest, StartsHiddenAndCopiesPublishedText) {
  FrameRateOverlayText overlay;
  char text[32] = {};
  EXPECT_EQ(overlay.revision(), 0u);
  EXPECT_EQ(overlay.Copy(text, sizeof(text)), 0u);

  overlay.Publish(" 60 FPS | max  17 ms");
  const uint64_t revision = overlay.revision();
  EXPECT_NE(revision, 0u);
  EXPECT_EQ(overlay.Copy(text, sizeof(text)), revision);
  EXPECT_STREQ(text, " 60 FPS | max  17 ms");
}

TEST(FrameRateOverlayTextTest, ChangesRevisionOnlyWhenTheTextChanges) {
  FrameRateOverlayText overlay;
  overlay.Publish("60 FPS");
  const uint64_t first = overlay.revision();
  overlay.Publish("60 FPS");
  EXPECT_EQ(overlay.revision(), first);
  overlay.Publish("61 FPS");
  EXPECT_NE(overlay.revision(), first);
}

TEST(FrameRateOverlayTextTest, NeverReusesARevisionAfterClear) {
  FrameRateOverlayText overlay;
  overlay.Publish("60 FPS");
  const uint64_t before = overlay.revision();
  overlay.Clear();
  EXPECT_EQ(overlay.revision(), 0u);
  overlay.Publish("60 FPS");
  EXPECT_NE(overlay.revision(), 0u);
  EXPECT_NE(overlay.revision(), before);
}

TEST(FrameRateOverlayTextTest, RefusesBuffersThatAreTooSmall) {
  FrameRateOverlayText overlay;
  overlay.Publish("60 FPS");
  char exact[7] = {};
  char short_buffer[6] = {};
  EXPECT_EQ(overlay.Copy(short_buffer, sizeof(short_buffer)), 0u);
  EXPECT_EQ(overlay.Copy(nullptr, 64), 0u);
  EXPECT_NE(overlay.Copy(exact, sizeof(exact)), 0u);
  EXPECT_STREQ(exact, "60 FPS");
}

}  // namespace
}  // namespace window
}  // namespace mocktail
