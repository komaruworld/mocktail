#ifndef MOCKTAIL_GRAPHICS_FRAME_RATE_BADGE_H_
#define MOCKTAIL_GRAPHICS_FRAME_RATE_BADGE_H_

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

// Process-local ABI between the window, which measures the frame rate, and the
// Vulkan compositor in libvulkan.so, which draws it into the game image.
extern "C" {

// 0 while the frame rate is hidden; otherwise changes with the text.
std::uint64_t mocktail_frame_rate_overlay_revision();
// Copies the NUL-terminated text and returns its revision, or 0 when the
// frame rate is hidden or the text does not fit in capacity.
std::uint64_t mocktail_frame_rate_overlay_copy(char* text,
                                               std::size_t capacity);

}  // extern "C"

namespace mocktail {
namespace graphics {

inline constexpr std::size_t kFrameRateBadgeMaxChars = 32;

struct FrameRateBadgeBitmap {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  // Straight-alpha RGBA8, rows of width * 4 bytes.
  std::vector<std::uint8_t> rgba;
};

// Integer pixel scale of the built-in 5x7 font for a surface this tall.
std::uint32_t FrameRateBadgeScale(std::uint32_t surface_height);

// Draws white text on a translucent black box. Characters the font lacks are
// left blank. Fails on empty or too long text and on a zero scale.
bool RasterizeFrameRateBadge(std::string_view text, std::uint32_t scale,
                             FrameRateBadgeBitmap* bitmap);

}  // namespace graphics
}  // namespace mocktail

#endif  // MOCKTAIL_GRAPHICS_FRAME_RATE_BADGE_H_
