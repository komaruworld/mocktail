#include "mocktail/graphics/frame_rate_badge.h"

#include <algorithm>
#include <array>

namespace mocktail {
namespace graphics {
namespace {

constexpr std::uint32_t kGlyphWidth = 5;
constexpr std::uint32_t kGlyphHeight = 7;
constexpr std::uint32_t kGlyphAdvance = kGlyphWidth + 1;
constexpr std::uint32_t kPaddingX = 3;
constexpr std::uint32_t kPaddingY = 2;
constexpr std::uint32_t kMaximumScale = 8;
constexpr std::array<std::uint8_t, 4> kBackground = {0, 0, 0, 170};
constexpr std::array<std::uint8_t, 4> kForeground = {255, 255, 255, 255};

struct Glyph {
  char character;
  // One row per entry, bit 4 is the leftmost column.
  std::array<std::uint8_t, kGlyphHeight> rows;
};

constexpr Glyph kGlyphs[] = {
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}},
    {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}},
    {'3', {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}},
    {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
    {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
    {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
    {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
    {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
    {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
    {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
    {'a', {0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F}},
    {'m', {0x00, 0x00, 0x1A, 0x15, 0x15, 0x11, 0x11}},
    {'s', {0x00, 0x00, 0x0E, 0x10, 0x0E, 0x01, 0x1E}},
    {'x', {0x00, 0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11}},
    {'|', {0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
    {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
    {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}},
};

const Glyph* FindGlyph(char character) {
  for (const Glyph& glyph : kGlyphs) {
    if (glyph.character == character) {
      return &glyph;
    }
  }
  return nullptr;
}

void FillPixel(FrameRateBadgeBitmap* bitmap, std::uint32_t x, std::uint32_t y,
               const std::array<std::uint8_t, 4>& color) {
  const std::size_t offset =
      (static_cast<std::size_t>(y) * bitmap->width + x) * 4;
  std::copy(color.begin(), color.end(), bitmap->rgba.begin() + offset);
}

}  // namespace

std::uint32_t FrameRateBadgeScale(std::uint32_t surface_height) {
  return std::clamp<std::uint32_t>(surface_height / 360, 1, kMaximumScale);
}

bool RasterizeFrameRateBadge(std::string_view text, std::uint32_t scale,
                             FrameRateBadgeBitmap* bitmap) {
  if (bitmap == nullptr || text.empty() ||
      text.size() > kFrameRateBadgeMaxChars || scale == 0 ||
      scale > kMaximumScale) {
    return false;
  }
  const std::uint32_t columns = static_cast<std::uint32_t>(text.size()) *
                                    kGlyphAdvance -
                                1 + 2 * kPaddingX;
  const std::uint32_t rows = kGlyphHeight + 2 * kPaddingY;
  bitmap->width = columns * scale;
  bitmap->height = rows * scale;
  bitmap->rgba.assign(
      static_cast<std::size_t>(bitmap->width) * bitmap->height * 4, 0);
  for (std::uint32_t y = 0; y < bitmap->height; ++y) {
    for (std::uint32_t x = 0; x < bitmap->width; ++x) {
      FillPixel(bitmap, x, y, kBackground);
    }
  }
  for (std::size_t index = 0; index < text.size(); ++index) {
    const Glyph* glyph = FindGlyph(text[index]);
    if (glyph == nullptr) {
      continue;
    }
    const std::uint32_t origin_x =
        kPaddingX + static_cast<std::uint32_t>(index) * kGlyphAdvance;
    for (std::uint32_t row = 0; row < kGlyphHeight; ++row) {
      for (std::uint32_t column = 0; column < kGlyphWidth; ++column) {
        if ((glyph->rows[row] & (0x10U >> column)) == 0) {
          continue;
        }
        for (std::uint32_t dy = 0; dy < scale; ++dy) {
          for (std::uint32_t dx = 0; dx < scale; ++dx) {
            FillPixel(bitmap, (origin_x + column) * scale + dx,
                      (kPaddingY + row) * scale + dy, kForeground);
          }
        }
      }
    }
  }
  return true;
}

}  // namespace graphics
}  // namespace mocktail
