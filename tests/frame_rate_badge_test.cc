#include "mocktail/graphics/frame_rate_badge.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>

namespace mocktail::graphics {
namespace {

bool IsForeground(const FrameRateBadgeBitmap& bitmap, std::uint32_t x,
                  std::uint32_t y) {
  const std::size_t offset =
      (static_cast<std::size_t>(y) * bitmap.width + x) * 4;
  return bitmap.rgba[offset] == 255 && bitmap.rgba[offset + 3] == 255;
}

bool IsBackground(const FrameRateBadgeBitmap& bitmap, std::uint32_t x,
                  std::uint32_t y) {
  const std::size_t offset =
      (static_cast<std::size_t>(y) * bitmap.width + x) * 4;
  return bitmap.rgba[offset] == 0 && bitmap.rgba[offset + 3] == 170;
}

TEST(FrameRateBadgeTest, ScalesWithTheSurfaceHeight) {
  EXPECT_EQ(FrameRateBadgeScale(0), 1u);
  EXPECT_EQ(FrameRateBadgeScale(480), 1u);
  EXPECT_EQ(FrameRateBadgeScale(800), 2u);
  EXPECT_EQ(FrameRateBadgeScale(1080), 3u);
  EXPECT_EQ(FrameRateBadgeScale(1440), 4u);
  EXPECT_EQ(FrameRateBadgeScale(2160), 6u);
  EXPECT_EQ(FrameRateBadgeScale(100000), 8u);
}

TEST(FrameRateBadgeTest, SizesTheBoxFromTheTextAndScale) {
  FrameRateBadgeBitmap bitmap;
  ASSERT_TRUE(RasterizeFrameRateBadge("60 FPS", 1, &bitmap));
  // 6 characters of 5 columns and 1 gap, without a trailing gap, plus 3
  // columns of padding on each side; 7 rows plus 2 rows above and below.
  EXPECT_EQ(bitmap.width, 6u * 6u - 1u + 6u);
  EXPECT_EQ(bitmap.height, 11u);
  EXPECT_EQ(bitmap.rgba.size(),
            static_cast<std::size_t>(bitmap.width) * bitmap.height * 4);

  FrameRateBadgeBitmap scaled;
  ASSERT_TRUE(RasterizeFrameRateBadge("60 FPS", 3, &scaled));
  EXPECT_EQ(scaled.width, bitmap.width * 3);
  EXPECT_EQ(scaled.height, bitmap.height * 3);
}

TEST(FrameRateBadgeTest, DrawsGlyphPixelsOnTheTranslucentBox) {
  FrameRateBadgeBitmap bitmap;
  ASSERT_TRUE(RasterizeFrameRateBadge("1", 1, &bitmap));
  // "1" is 00100 / 01100 / 00100 x4 / 01110 starting at padding (3, 2).
  EXPECT_TRUE(IsBackground(bitmap, 0, 0));
  EXPECT_TRUE(IsForeground(bitmap, 3 + 2, 2));
  EXPECT_TRUE(IsBackground(bitmap, 3 + 1, 2));
  EXPECT_TRUE(IsForeground(bitmap, 3 + 1, 3));
  EXPECT_TRUE(IsForeground(bitmap, 3 + 1, 8));
  EXPECT_TRUE(IsForeground(bitmap, 3 + 3, 8));
  EXPECT_TRUE(IsBackground(bitmap, 3 + 4, 8));

  FrameRateBadgeBitmap scaled;
  ASSERT_TRUE(RasterizeFrameRateBadge("1", 2, &scaled));
  for (std::uint32_t dy = 0; dy < 2; ++dy) {
    for (std::uint32_t dx = 0; dx < 2; ++dx) {
      EXPECT_TRUE(IsForeground(scaled, (3 + 2) * 2 + dx, 2 * 2 + dy));
    }
  }
}

TEST(FrameRateBadgeTest, LeavesSpacesAndUnknownCharactersBlank) {
  FrameRateBadgeBitmap blank;
  ASSERT_TRUE(RasterizeFrameRateBadge(" ?", 1, &blank));
  for (std::uint32_t y = 0; y < blank.height; ++y) {
    for (std::uint32_t x = 0; x < blank.width; ++x) {
      EXPECT_TRUE(IsBackground(blank, x, y)) << x << "," << y;
    }
  }
}

TEST(FrameRateBadgeTest, DrawsEveryCharacterOfTheBadgeText) {
  for (const char character : std::string("0123456789FPSamsx|-.")) {
    FrameRateBadgeBitmap bitmap;
    ASSERT_TRUE(RasterizeFrameRateBadge(std::string(1, character), 1, &bitmap));
    bool any_foreground = false;
    for (std::uint32_t y = 0; y < bitmap.height; ++y) {
      for (std::uint32_t x = 0; x < bitmap.width; ++x) {
        any_foreground = any_foreground || IsForeground(bitmap, x, y);
      }
    }
    EXPECT_TRUE(any_foreground) << character;
  }
}

TEST(FrameRateBadgeTest, RejectsUnusableInput) {
  FrameRateBadgeBitmap bitmap;
  EXPECT_FALSE(RasterizeFrameRateBadge("", 1, &bitmap));
  EXPECT_FALSE(RasterizeFrameRateBadge("60", 0, &bitmap));
  EXPECT_FALSE(RasterizeFrameRateBadge("60", 9, &bitmap));
  EXPECT_FALSE(RasterizeFrameRateBadge("60", 1, nullptr));
  EXPECT_FALSE(RasterizeFrameRateBadge(
      std::string(kFrameRateBadgeMaxChars + 1, '6'), 1, &bitmap));
  EXPECT_TRUE(RasterizeFrameRateBadge(
      std::string(kFrameRateBadgeMaxChars, '6'), 1, &bitmap));
}

}  // namespace
}  // namespace mocktail::graphics
