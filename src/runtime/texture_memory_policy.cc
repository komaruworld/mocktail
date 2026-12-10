#include "runtime/texture_memory_policy.h"

#define JSON_NOEXCEPTION 1
#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <string>

namespace mocktail {
namespace runtime {
namespace {

constexpr std::uint64_t kMebibyte = 1024U * 1024U;
// Below this the guest default is already a reasonable share of the host.
constexpr std::uint64_t kMinimumHostMemoryBytes = 4096U * kMebibyte;
constexpr std::uint64_t kMinimumBudgetBytes = 256U * kMebibyte;
constexpr std::uint64_t kMaximumBudgetBytes = 1536U * kMebibyte;
constexpr std::string_view kVideoMemoryOverride =
    "FIntRenderForceVideoMemorySize";

struct TextureCacheSetting {
  std::string_view name;
  std::string_view value;
};

// Roblox's live Android settings shrink these below the values compiled
// into the client (2.742.1059) and used by its desktop client. The orphan
// budget keeps textures nothing draws any more, so walking back into an area
// reuses them instead of downloading and decoding them again. Roblox resizes
// it from the memory left, between a floor and 64 MiB: the Android floor is
// 8 MiB (and the starting size too), the desktop floor 64 MiB. The compositor
// builds avatar clothing textures: 2 jobs on Android, 8 on desktop.
// Prefixes checked with scripts/audit_roblox_fast_flags.py.
constexpr std::array<TextureCacheSetting, 3> kDesktopTextureCacheSettings = {{
    {"FIntRenderTextureOrphanBudgetMB", "64"},
    {"FIntRenderTextureOrphanMinBudgetMB", "64"},
    {"DFIntTextureCompositorActiveJobs", "8"},
}};

}  // namespace

std::uint64_t DetectHostMemoryBytes() {
  std::ifstream input("/proc/meminfo");
  std::string key;
  while (input >> key) {
    if (key != "MemTotal:") {
      input.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
      continue;
    }
    std::uint64_t kibibytes = 0;
    if (!(input >> kibibytes)) {
      break;
    }
    if (kibibytes > std::numeric_limits<std::uint64_t>::max() / 1024U) {
      break;
    }
    return kibibytes * 1024U;
  }
  return 0;
}

std::uint64_t CalculateTextureMemoryBudgetBytes(
    std::uint64_t host_memory_bytes) {
  if (host_memory_bytes < kMinimumHostMemoryBytes) {
    return 0;
  }
  return std::clamp(host_memory_bytes / 8U, kMinimumBudgetBytes,
                    kMaximumBudgetBytes);
}

bool MergeTextureMemoryClientSettingsOverrides(std::uint64_t budget_bytes,
                                               std::string_view base_json,
                                               std::string* merged_json,
                                               std::string* error) {
  if (merged_json == nullptr) {
    if (error != nullptr) {
      *error = "texture memory client-settings output is required";
    }
    return false;
  }
  nlohmann::json overrides = nlohmann::json::parse(
      base_json.empty() ? "{}" : base_json, nullptr, false, true);
  if (overrides.is_discarded() || !overrides.is_object()) {
    if (error != nullptr) {
      *error = "texture memory client-settings input must be a JSON object";
    }
    return false;
  }
  const std::string key(kVideoMemoryOverride);
  if (budget_bytes != 0 && !overrides.contains(key)) {
    // The override is a Roblox FInt, so it cannot carry more than INT32_MAX.
    const std::uint64_t clamped = std::min<std::uint64_t>(
        budget_bytes,
        static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max()));
    overrides[key] = std::to_string(clamped);
  }
  if (budget_bytes != 0) {
    for (const TextureCacheSetting& setting : kDesktopTextureCacheSettings) {
      const std::string name(setting.name);
      if (!overrides.contains(name)) {
        overrides[name] = std::string(setting.value);
      }
    }
  }
  *merged_json = overrides.dump();
  return true;
}

}  // namespace runtime
}  // namespace mocktail
