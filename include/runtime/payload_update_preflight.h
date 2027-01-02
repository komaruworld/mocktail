#ifndef MOCKTAIL_RUNTIME_PAYLOAD_UPDATE_PREFLIGHT_H_
#define MOCKTAIL_RUNTIME_PAYLOAD_UPDATE_PREFLIGHT_H_

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include "runtime/environment.h"
#include "runtime/runtime_paths.h"

namespace mocktail {
namespace runtime {

struct PayloadUpdatePreflightResult {
  bool attempted = false;
  std::string error;
  std::string details;

  explicit operator bool() const { return error.empty(); }
};

enum class PayloadUpdateMode { kStartup, kForceLatest, kRecoverOutdated };

bool IsOutdatedRobloxDisconnectLog(std::string_view tag,
                                  std::string_view message);

PayloadUpdatePreflightResult RunPayloadUpdatePreflight(
    const Environment& environment, const RuntimePaths& paths,
    PayloadUpdateMode mode = PayloadUpdateMode::kStartup);

class BackgroundPayloadUpdate final {
 public:
  ~BackgroundPayloadUpdate();
  void Start(const Environment& environment, const RuntimePaths& paths,
             std::chrono::milliseconds interval = std::chrono::minutes(30));
  void Stop();

 private:
  std::mutex mutex_;
  std::condition_variable wake_;
  std::thread worker_;
  bool stopped_ = false;
  int child_ = -1;
};

}  // namespace runtime
}  // namespace mocktail

#endif  // MOCKTAIL_RUNTIME_PAYLOAD_UPDATE_PREFLIGHT_H_
