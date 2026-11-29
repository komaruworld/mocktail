#ifndef MOCKTAIL_WINDOW_WINDOW_POINTER_CAPTURE_OWNER_H_
#define MOCKTAIL_WINDOW_WINDOW_POINTER_CAPTURE_OWNER_H_

#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <optional>

#include "mocktail/platform/platform_runtime.h"

namespace mocktail {
namespace window {

using MouseLockQueryCallback = bool (*)(void* context, bool* locked_center);

struct PointerPosition {
  float x = 0.0f;
  float y = 0.0f;
};

enum class PointerReleasePosition { kDragStart, kWindowCenter, kUnchanged };

struct PointerCaptureRequest {
  bool relative_mode = false;
  bool cursor_visible = true;
  std::optional<PointerPosition> restore_to;
};

class PointerCaptureBackend {
 public:
  virtual ~PointerCaptureBackend() = default;
  // A null anchor selects the current center. An unfocused window has no
  // restoration target.
  virtual std::optional<PointerPosition> ResolvePosition(
      std::optional<PointerPosition> anchor) const = 0;
  virtual bool Apply(const PointerCaptureRequest& request) = 0;
};

class WindowPointerCaptureOwner final {
 public:
  using RestoreCallback = void (*)(PointerPosition);
  explicit WindowPointerCaptureOwner(PointerCaptureBackend* backend,
                                     RestoreCallback on_restore = nullptr);
  ~WindowPointerCaptureOwner();

  WindowPointerCaptureOwner(const WindowPointerCaptureOwner&) = delete;
  WindowPointerCaptureOwner& operator=(const WindowPointerCaptureOwner&) =
      delete;

  bool RegisterQuery(MouseLockQueryCallback callback, void* context);
  void ClearQuery();
  // SDL flushes queued motion on a mode switch. Replay the whole pump in
  // order, then apply its final cursor position and capture mode to SDL.
  void BeginEventBatch();
  void PrepareMouseEvent(platform::PlatformEvent& event);
  bool EndEventBatch();
  bool Pump(bool text_input_active);
  // Android's lock-center query does not represent desktop RMB camera drag,
  // so the SDL owner tracks that transient capture source independently.
  bool OnRightButton(bool pressed, bool text_input_active,
                     PointerPosition position);
  // Shift can enable Roblox's persistent mouse lock while a transient RMB
  // camera drag is active. Refresh the native state after dispatching that
  // key so the subsequent RMB release preserves the intentional lock.
  bool OnShiftKeyPressed(bool text_input_active);
  bool NeedsRightButtonReleaseRecovery(bool observed_pressed) const;
  // Mirrors Android's captured-pointer listener: the motion that releases a
  // transient capture is consumed instead of leaking one final camera delta.
  bool ShouldDispatchMouseMotion();
  // Focus loss reveals the system cursor. Regaining focus must re-apply the
  // pointer state immediately: Pump() runs at the top of the frame, before
  // SDL_PollEvent delivers the focus event, so deferring the re-apply leaves
  // the desktop arrow on screen for at least one whole frame.
  bool OnFocusGained(bool text_input_active);
  bool OnFocusLost();
  bool Shutdown();

  bool captured() const { return captured_; }
  bool cursor_visible() const { return cursor_visible_; }

 private:
  bool Apply(bool capture, bool cursor_visible,
             PointerReleasePosition release_position);
  bool Commit();

  PointerCaptureBackend* backend_ = nullptr;
  RestoreCallback on_restore_;
  std::mutex mutex_;
  std::condition_variable condition_;
  MouseLockQueryCallback callback_ = nullptr;
  void* context_ = nullptr;
  std::size_t in_flight_ = 0;
  bool clearing_ = false;
  bool focused_ = true;
  bool right_button_held_ = false;
  std::optional<PointerPosition> right_drag_anchor_;
  PointerReleasePosition release_position_ = PointerReleasePosition::kUnchanged;
  bool shift_key_pressed_during_right_drag_ = false;
  bool native_lock_active_ = false;
  bool captured_ = false;
  bool cursor_visible_ = true;
  bool in_event_batch_ = false;
  std::optional<PointerPosition> restored_cursor_;
  PointerCaptureRequest applied_;
  bool state_valid_ = true;
};

class SdlPointerCaptureBackend final : public PointerCaptureBackend {
 public:
  explicit SdlPointerCaptureBackend(void* window) : window_(window) {}

  std::optional<PointerPosition> ResolvePosition(
      std::optional<PointerPosition> anchor) const override;
  bool Apply(const PointerCaptureRequest& request) override;

 private:
  void* window_ = nullptr;
};

}  // namespace window
}  // namespace mocktail

#endif  // MOCKTAIL_WINDOW_WINDOW_POINTER_CAPTURE_OWNER_H_
