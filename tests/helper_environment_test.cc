#include "runtime/helper_environment.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace mocktail::runtime {
namespace {

std::vector<std::string> Build(std::vector<std::string> entries) {
  std::vector<char*> inherited;
  for (std::string& entry : entries) inherited.push_back(entry.data());
  inherited.push_back(nullptr);
  std::vector<std::string> result;
  for (char* entry : BuildHelperEnvironment(inherited.data())) {
    if (entry != nullptr) result.emplace_back(entry);
  }
  return result;
}

TEST(HelperEnvironmentTest, DropsClientSettingsOverrides) {
  EXPECT_EQ(Build({"HOME=/home/test",
                   "MOCKTAIL_CLIENT_SETTINGS_OVERRIDES_JSON={}"}),
            std::vector<std::string>{"HOME=/home/test"});
}

TEST(HelperEnvironmentTest, KeepsFpsOverlayOutOfHelpersOnlyWhenRequested) {
  EXPECT_EQ(Build({"MANGOHUD=1", "MOCKTAIL_MANGOHUD=1", "PATH=/bin"}),
            (std::vector<std::string>{"MOCKTAIL_MANGOHUD=1", "PATH=/bin"}));
  EXPECT_EQ(Build({"MANGOHUD=1", "MOCKTAIL_MANGOHUD=0"}),
            (std::vector<std::string>{"MANGOHUD=1", "MOCKTAIL_MANGOHUD=0"}));
  EXPECT_EQ(Build({"MANGOHUD=1"}), std::vector<std::string>{"MANGOHUD=1"});
}

}  // namespace
}  // namespace mocktail::runtime
