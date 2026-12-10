#include "runtime/runtime_config_bootstrap.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace mocktail {
namespace runtime {
namespace {

constexpr std::string_view kDefaultRuntimeConfig =
    R"yaml(# Mocktail configuration.
# Created with mode 0600. Until you edit this file, Mocktail rewrites it when
# its defaults change, so it keeps the current ones. Once you edit it,
# Mocktail never replaces your edits.

# Integer: configuration schema version. Only version 1 is supported.
version: 1

# One-line device preset. Short aliases pc, mobile, and console are accepted.
# Presets: pc-windows-11, mobile-pixel-7, console-ps5.
# Use the mapping below for a custom profile.
device: pc-windows-11

# Detailed alternative (replace the scalar device line above):
# device:
#   type: mobile
#   platform: Android
#   name: Google Pixel 9 Pro
#   manufacturer: Google
#   model: Pixel 9 Pro
#   brand: google
#   code: komodo
#   sku: pixel-9-pro
#   soc_model: Google Tensor G4
#   touch: true
#   mouse: false
#   keyboard: false

runtime:
  # Boolean (default: false): start without a visible SDL window.
  headless: false
  # String (optional): use a specific x86_64 libroblox.so instead of the
  # active verified payload.
  # roblox_library: /absolute/path/to/libroblox.so

auth:
  use_libsecret: false

appearance:
  # String (default: roblox): use Roblox's saved account theme. Supported
  # overrides: dark, light, or system (follow the desktop color scheme).
  theme: roblox

graphics:
  # String (default: direct-vulkan): graphics backend. Use opengl on hardware
  # without a working Vulkan driver; OpenGL ES 3.0 or newer is required.
  # Recommended values: direct-vulkan, opengl, system, angle-vulkan.
  backend: direct-vulkan
  # Optional string or integer: Mocktail frame-rate override. Leave commented
  # (or use -1) to let Roblox Basic Settings own the cap. Supported overrides:
  # display, unlimited, or any positive integer; fixed values are forwarded to
  # DFIntTaskSchedulerTargetFps without a whitelist.
  # frame_rate_limit: -1
  # Optional presentation synchronization override: auto, on, or off.
  # vsync: off
  # Optional present mode: auto, fifo, mailbox, or immediate. With no other
  # presentation override, native Wayland auto uses mailbox when supported.
  # Roblox's Basic Settings continue to control the frame-rate cap.
  # present_mode: auto
  # Boolean (default: true): show the frame rate measured by Mocktail in a
  # small badge in the top-right corner of the game image (direct-vulkan), and
  # with the slowest frame of the last half second in the window title, e.g.
  # "Roblox | 60 FPS | max 17 ms". Also logged every 10 seconds.
  show_fps: true
  # Boolean (default: false): draw the MangoHud overlay inside the game image
  # (direct-vulkan only). MangoHud must be installed: the mangohud package, or
  # the Flatpak extension org.freedesktop.Platform.VulkanLayer.MangoHud.
  # Right Shift+F12 toggles it.
  mangohud: false

performance:
  # Boolean (default: false): with physics_worker_mode auto, size Roblox
  # scheduler/render queues from every physical CPU core. throughput already
  # does this, and latency keeps Roblox's own sizes, so both ignore it. A
  # place's Lua/main thread can still remain serial.
  multithreaded_rendering: false
  # String (default: throughput): `throughput` makes every physical core
  # available to Roblox worker pools; `latency` preserves Roblox-managed pool
  # sizes and coalesces midphase work. Supported: auto, latency, throughput.
  physics_worker_mode: throughput
  # Integer MiB (default: 0): hard RAM cap for the Mocktail process tree.
  # 0 disables the cap. cgroup v2 also disables swap; other Linux systems use
  # an RSS+swap watchdog. 6144 is a conservative starting point for 32 GiB RAM.
  memory_limit_mb: 0
  # String (default: auto): request Feral GameMode when its host daemon and
  # client library are available. Supported values: auto, on, off.
  gamemode: auto

audio:
  # String (default: default): `default` follows the host system output.
  # To pin output, copy an exact SDL device name printed during startup.
  output_device: default
  # String (default: default): input device name, `id:<number>` printed during
  # startup, or `disabled`. IDs disambiguate duplicate names but may change
  # between boots; prefer the exact device name when it is unique.
  input_device: default

integrations:
  fleasion:
    # Boolean (default: false): trust Fleasion's CA without editing Roblox files.
    enabled: false
    # String: match Fleasion's routing mode: env or hosts.
    proxy_mode: env
    # Integer: Fleasion's local HTTP proxy port in env mode.
    proxy_port: 58443
    # Optional absolute public CA path. Default: $XDG_CONFIG_HOME/Fleasion/proxy_ca/ca.crt
    # or ~/.config/Fleasion/proxy_ca/ca.crt. Never select ca.key.
    # ca_certificate: /home/user/.config/Fleasion/proxy_ca/ca.crt
  discord_rpc:
    # Boolean (default: false): publish Mocktail activity to Discord Desktop.
    # This never signs in to Discord and never reads an account token.
    enabled: false
    # Boolean (default: true): show the current Roblox experience name.
    show_place_name: true
    # Boolean (default: true): show how long the current session has run.
    show_elapsed_time: true
    join:
      # Boolean (default: true): let friends open the current experience. When
      # Roblox provides a public server ID, the button targets that server.
      enabled: true
      # Boolean (default: true): never expose private or reserved joins.
      public_servers_only: true
      # button_label: Join Server
    # English defaults. Uncomment only the lines you want to customize.
    # text:
    #   browsing: Browsing experiences
    #   joining: Joining an experience
    #   playing: "{place_name}"
    #   state: Playing Roblox
    #   unknown_place: Unknown experience
    # Advanced: overrides the application bundled by the package maintainer.
    # application_id: 123456789012345678

window:
  # Integer (default: 1280): initial window width in logical desktop units.
  width: 1280
  # Integer (default: 720): initial window height in logical desktop units.
  height: 720
  # String (default: Roblox): window title.
  title: Roblox
  # Boolean (default: false): render at physical display-pixel density instead
  # of the logical desktop resolution. Enable only for sharper high-DPI output.
  high_dpi: false

network:
  # Boolean (default: false): follow the host HTTP/SOCKS5 proxy and
  # automatically use its current port. Do not combine with a fixed proxy.
  use_system_proxy: false
  # Optional fixed HTTP/SOCKS5 proxy. Uncomment host and port together.
  # The host must not contain a scheme such as http://.
  # proxy_scheme: http
  # String (optional, default: disabled): proxy host name or IP address.
  # proxy_host: 127.0.0.1
  # Integer (optional, default: disabled): proxy TCP port from 1 to 65535.
  # proxy_port: 8080
  # proxy_username: "user"
  # proxy_password: "password"
  # Absolute path (optional): custom PEM CA bundle. Mocktail reads this file
  # directly and does not replace it during Roblox payload updates.
  # ca_bundle: /home/user/.config/mocktail/cacert.pem

updates:
  # Boolean (default: true): check the latest Roblox version, derive an exact
  # HostAbi profile, run two isolated canaries with the selected graphics
  # backend, and promote only on success. An existing current payload is
  # preserved when probation fails.
  automatic: true
  # String (default: apk-pure): direct x86_64 APK provider selection. Both
  # accepted values resolve the provider chain, which currently starts with
  # APKPure. Supported values: auto, apk-pure.
  source: apk-pure
  # Reserved for desktop update integrations. `mocktail_updater` itself never
  # launches another process after changing the active payload.
  launch_after_update: false
)yaml";

// FNV-1a 64-bit fingerprints of every first-run configuration a Mocktail
// version has written, oldest first. A file that still matches one was never
// edited, so it can follow the current defaults. When the template above
// changes, append its new fingerprint: a test prints it.
constexpr std::uint64_t kShippedRuntimeConfigFingerprints[] = {
    0xc0dd804e6b355a87ULL, 0x24e8baa2e84a757bULL, 0x428824a22449bf62ULL,
    0x45c62e2cc9a3572dULL, 0xe4178c7822f75dcdULL, 0x0a351d08e9775f32ULL,
    0x6d9dc357ec0288cfULL, 0x98ae6034bed49a53ULL, 0x80d12da4977671b1ULL,
    0xefd58fab23c2aa33ULL, 0x130075b5e8d79760ULL, 0x147751b93d0f5600ULL,
    0x7cb97eb3347773d4ULL, 0xd390db1bcd087610ULL, 0xde81618c189d8aceULL,
    0xf1f1e035fab3ff65ULL, 0xb9b8fed12a7a9196ULL, 0x22541174762a521fULL,
    0xf563b5eff0580dc9ULL, 0x849404d47f0e9ec8ULL, 0xe184c81b342c47f0ULL,
    0x73337385197c5ed0ULL, 0x545ae9cea0d80c35ULL,
};

// Every first-run configuration is far smaller than this.
constexpr off_t kMaximumShippedConfigBytes = 64 * 1024;

std::string ErrorMessage(std::string_view action, int error_number) {
  return std::string(action) + ": " + std::strerror(error_number);
}

bool WriteAll(int file, std::string_view contents, std::string* error) {
  const char* next = contents.data();
  std::size_t remaining = contents.size();
  while (remaining != 0) {
    const ssize_t written = write(file, next, remaining);
    if (written < 0) {
      if (errno == EINTR) {
        continue;
      }
      *error = ErrorMessage("cannot write first-run configuration", errno);
      return false;
    }
    next += written;
    remaining -= static_cast<std::size_t>(written);
  }
  return true;
}

bool InspectExistingConfig(const std::filesystem::path& config_file,
                           bool* exists, std::string* error) {
  struct stat metadata = {};
  if (lstat(config_file.c_str(), &metadata) != 0) {
    if (errno == ENOENT) {
      *exists = false;
      return true;
    }
    *error = ErrorMessage("cannot inspect first-run configuration", errno);
    return false;
  }
  *exists = true;
  if (!S_ISREG(metadata.st_mode)) {
    *error = S_ISLNK(metadata.st_mode)
                 ? "refusing symlink runtime configuration"
                 : "runtime configuration must be a regular file";
    return false;
  }
  return true;
}

// Reads a regular file small enough to be a first-run configuration, without
// following symlinks. False when it cannot be read whole.
bool ReadSmallRegularFile(const std::filesystem::path& path,
                          std::string* contents) {
  const int file = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (file < 0) {
    return false;
  }
  struct stat metadata = {};
  bool complete = fstat(file, &metadata) == 0 && S_ISREG(metadata.st_mode) &&
                  metadata.st_size <= kMaximumShippedConfigBytes;
  if (complete) {
    contents->assign(static_cast<std::size_t>(metadata.st_size), '\0');
    std::size_t offset = 0;
    while (complete && offset < contents->size()) {
      const ssize_t count =
          read(file, contents->data() + offset, contents->size() - offset);
      if (count < 0 && errno == EINTR) {
        continue;
      }
      complete = count > 0;
      offset += complete ? static_cast<std::size_t>(count) : 0;
    }
  }
  if (complete) {
    // A file that grew after fstat is not the one that was measured.
    char extra = 0;
    ssize_t count = 0;
    do {
      count = read(file, &extra, 1);
    } while (count < 0 && errno == EINTR);
    complete = count == 0;
  }
  (void)close(file);
  return complete;
}

std::filesystem::path ConfigDirectory(const std::filesystem::path& file) {
  const std::filesystem::path parent = file.parent_path();
  return parent.empty() ? std::filesystem::path(".") : parent;
}

// Writes the current configuration to a private temporary file next to
// config_file and returns its path, or an empty path with error set.
std::string WriteTemporaryConfig(const std::filesystem::path& config_file,
                                 std::string* error) {
  const std::string temporary_pattern =
      (ConfigDirectory(config_file) /
       ("." + config_file.filename().string() + ".tmp.XXXXXX"))
          .string();
  std::vector<char> temporary_path(temporary_pattern.begin(),
                                   temporary_pattern.end());
  temporary_path.push_back('\0');
  const int temporary_file = mkstemp(temporary_path.data());
  if (temporary_file < 0) {
    *error = ErrorMessage("cannot create temporary configuration", errno);
    return {};
  }
  const std::string path(temporary_path.data());
  const auto fail = [&path, error](std::string message) {
    (void)unlink(path.c_str());
    *error = std::move(message);
    return std::string();
  };
  if (fcntl(temporary_file, F_SETFD, FD_CLOEXEC) != 0 ||
      fchmod(temporary_file, S_IRUSR | S_IWUSR) != 0) {
    const int operation_error = errno;
    (void)close(temporary_file);
    return fail(
        ErrorMessage("cannot secure temporary configuration", operation_error));
  }
  std::string write_error;
  if (!WriteAll(temporary_file, kDefaultRuntimeConfig, &write_error)) {
    (void)close(temporary_file);
    return fail(write_error);
  }
  if (fsync(temporary_file) != 0) {
    const int operation_error = errno;
    (void)close(temporary_file);
    return fail(ErrorMessage("cannot synchronize first-run configuration",
                             operation_error));
  }
  if (close(temporary_file) != 0) {
    return fail(ErrorMessage("cannot close first-run configuration", errno));
  }
  return path;
}

// Replaces a configuration nobody edited with the current one.
bool RefreshUneditedConfig(const std::filesystem::path& config_file,
                           std::string* warning) {
  const std::string temporary_path = WriteTemporaryConfig(config_file, warning);
  if (temporary_path.empty()) {
    return false;
  }
  if (rename(temporary_path.c_str(), config_file.c_str()) != 0) {
    *warning = ErrorMessage("cannot replace the unedited configuration", errno);
    (void)unlink(temporary_path.c_str());
    return false;
  }
  return true;
}

}  // namespace

std::string_view DefaultRuntimeConfigYaml() { return kDefaultRuntimeConfig; }

std::uint64_t RuntimeConfigFingerprint(std::string_view contents) {
  std::uint64_t hash = 0xcbf29ce484222325ULL;
  for (const char byte : contents) {
    hash ^= static_cast<unsigned char>(byte);
    hash *= 0x100000001b3ULL;
  }
  return hash;
}

bool IsShippedRuntimeConfig(std::string_view contents) {
  const std::uint64_t fingerprint = RuntimeConfigFingerprint(contents);
  return std::find(std::begin(kShippedRuntimeConfigFingerprints),
                   std::end(kShippedRuntimeConfigFingerprints),
                   fingerprint) != std::end(kShippedRuntimeConfigFingerprints);
}

RuntimeConfigBootstrapResult EnsureRuntimeConfigFile(
    const std::filesystem::path& config_file) {
  RuntimeConfigBootstrapResult result;
  if (config_file.empty() || config_file.filename().empty()) {
    result.error = "first-run configuration path must name a file";
    return result;
  }

  bool exists = false;
  if (!InspectExistingConfig(config_file, &exists, &result.error)) {
    return result;
  }
  if (exists) {
    std::string contents;
    if (ReadSmallRegularFile(config_file, &contents) &&
        contents != kDefaultRuntimeConfig && IsShippedRuntimeConfig(contents)) {
      if (RefreshUneditedConfig(config_file, &result.warning)) {
        result.status = RuntimeConfigBootstrapStatus::kRefreshed;
      }
    }
    return result;
  }

  const std::filesystem::path parent = ConfigDirectory(config_file);
  std::error_code filesystem_error;
  const bool parent_created =
      std::filesystem::create_directories(parent, filesystem_error);
  if (filesystem_error) {
    result.error = "cannot create configuration directory " + parent.string() +
                   ": " + filesystem_error.message();
    return result;
  }
  if (parent_created) {
    const int parent_directory =
        open(parent.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
    if (parent_directory < 0 || fchmod(parent_directory, S_IRWXU) != 0) {
      const int operation_error = errno;
      if (parent_directory >= 0) {
        (void)close(parent_directory);
      }
      result.error = ErrorMessage("cannot secure configuration directory",
                                  operation_error);
      return result;
    }
    if (close(parent_directory) != 0) {
      result.error =
          ErrorMessage("cannot close configuration directory", errno);
      return result;
    }
  }

  const std::string temporary_path =
      WriteTemporaryConfig(config_file, &result.error);
  if (temporary_path.empty()) {
    return result;
  }
  if (link(temporary_path.c_str(), config_file.c_str()) != 0) {
    const int publish_error = errno;
    (void)unlink(temporary_path.c_str());
    if (publish_error == EEXIST) {
      bool raced_entry_exists = false;
      if (!InspectExistingConfig(config_file, &raced_entry_exists,
                                 &result.error)) {
        return result;
      }
      if (!raced_entry_exists) {
        result.error = "runtime configuration disappeared during creation";
      }
      return result;
    }
    result.error =
        ErrorMessage("cannot publish first-run configuration", publish_error);
    return result;
  }
  result.status = RuntimeConfigBootstrapStatus::kCreated;
  if (unlink(temporary_path.c_str()) != 0) {
    result.error = ErrorMessage(
        "configuration was created but its temporary link cannot be removed",
        errno);
  }
  return result;
}

}  // namespace runtime
}  // namespace mocktail
