#ifndef MOCKTAIL_RUNTIME_RUNTIME_CONFIG_BOOTSTRAP_H_
#define MOCKTAIL_RUNTIME_RUNTIME_CONFIG_BOOTSTRAP_H_

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace mocktail {
namespace runtime {

enum class RuntimeConfigBootstrapStatus {
  kCreated,
  kPreservedExisting,
  // The file was an unedited first-run configuration from an earlier version
  // and now holds the current one.
  kRefreshed,
};

struct RuntimeConfigBootstrapResult {
  RuntimeConfigBootstrapStatus status =
      RuntimeConfigBootstrapStatus::kPreservedExisting;
  std::string error;
  // Why an unedited configuration could not be refreshed. It stays usable.
  std::string warning;

  explicit operator bool() const { return error.empty(); }
  bool created() const {
    return status == RuntimeConfigBootstrapStatus::kCreated;
  }
  bool refreshed() const {
    return status == RuntimeConfigBootstrapStatus::kRefreshed;
  }
};

// Returns the complete versioned first-run configuration. Every active option
// carries its supported default and an adjacent type/behaviour comment.
std::string_view DefaultRuntimeConfigYaml();

// FNV-1a 64-bit fingerprint of a configuration file's bytes.
std::uint64_t RuntimeConfigFingerprint(std::string_view contents);

// True when contents is byte-identical to a first-run configuration that some
// Mocktail version wrote, the current one included.
bool IsShippedRuntimeConfig(std::string_view contents);

// Atomically publishes the first-run configuration with mode 0600. An
// existing regular file that is byte-identical to an earlier first-run
// configuration was never edited and is atomically replaced by the current
// one; any other regular file is preserved byte-for-byte. Symlinks and other
// entry types are rejected without modification.
RuntimeConfigBootstrapResult EnsureRuntimeConfigFile(
    const std::filesystem::path& config_file);

}  // namespace runtime
}  // namespace mocktail

#endif  // MOCKTAIL_RUNTIME_RUNTIME_CONFIG_BOOTSTRAP_H_
