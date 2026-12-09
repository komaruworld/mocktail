#ifndef MOCKTAIL_RUNTIME_HELPER_ENVIRONMENT_H_
#define MOCKTAIL_RUNTIME_HELPER_ENVIRONMENT_H_

#include <cstring>
#include <vector>

namespace mocktail::runtime {

// Helpers do not consume FFlag overrides, which may exceed exec's environment
// string limit. Borrow the other entries without changing the parent process.
// The in-game MangoHud overlay (graphics.mangohud) stays out of helper
// windows.
inline std::vector<char*> BuildHelperEnvironment(char* const* inherited) {
  constexpr char kOverrides[] = "MOCKTAIL_CLIENT_SETTINGS_OVERRIDES_JSON=";
  constexpr char kMangoHudRequested[] = "MOCKTAIL_MANGOHUD=1";
  constexpr char kMangoHud[] = "MANGOHUD=";
  bool mangohud_requested = false;
  for (char* const* entry = inherited; entry != nullptr && *entry != nullptr;
       ++entry) {
    mangohud_requested =
        mangohud_requested || std::strcmp(*entry, kMangoHudRequested) == 0;
  }
  std::vector<char*> result;
  for (char* const* entry = inherited; entry != nullptr && *entry != nullptr;
       ++entry) {
    if (std::strncmp(*entry, kOverrides, sizeof(kOverrides) - 1) == 0 ||
        (mangohud_requested &&
         std::strncmp(*entry, kMangoHud, sizeof(kMangoHud) - 1) == 0)) {
      continue;
    }
    result.push_back(*entry);
  }
  result.push_back(nullptr);
  return result;
}

}  // namespace mocktail::runtime

#endif  // MOCKTAIL_RUNTIME_HELPER_ENVIRONMENT_H_
