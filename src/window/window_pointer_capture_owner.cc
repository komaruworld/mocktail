#include "window/window_pointer_capture_owner.h"

#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_video.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace mocktail {
namespace window {

namespace {

// ClearQuery may be called by teardown reached from the native query itself.
// Such a call owns the in-flight marker and must not wait for its own stack to
// unwind.
thread_local WindowPointerCaptureOwner* t_pointer_query_owner = nullptr;

}  // namespace

WindowPointerCaptureOwner::WindowPointerCaptureOwner(
    PointerCaptureBackend* backend, RestoreCallback on_restore)
    : backend_(backend), on_restore_(on_restore) {}

WindowPointerCaptureOwner::~WindowPointerCaptureOwner() { Shutdown(); }

bool WindowPointerCaptureOwner::RegisterQuery(MouseLockQueryCallback callback,
                                              void* context) {
  if (callback == nullptr || context == nullptr) {
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  if (clearing_ || callback_ != nullptr) {
    return false;
  }
  callback_ = callback;
  context_ = context;
  return true;
}

void WindowPointerCaptureOwner::ClearQuery() {
  std::unique_lock<std::mutex> lock(mutex_);
  condition_.wait(lock, [this] { return !clearing_; });
  clearing_ = true;
  callback_ = nullptr;
  context_ = nullptr;
  condition_.wait(lock, [this] {
    return in_flight_ == 0 || t_pointer_query_owner == this;
  });
  clearing_ = false;
  lock.unlock();
  condition_.notify_all();
}

bool WindowPointerCaptureOwner::Pump(bool text_input_active) {
  if (!focused_) {
    return Apply(false, true, PointerReleasePosition::kUnchanged);
  }
  MouseLockQueryCallback callback = nullptr;
  void* context = nullptr;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!clearing_ && callback_ != nullptr) {
      callback = callback_;
      context = context_;
      ++in_flight_;
    }
  }

  bool locked_center = false;
  const bool query_ok =
      callback != nullptr &&
      [&] {
        WindowPointerCaptureOwner* previous_query_owner =
            t_pointer_query_owner;
        t_pointer_query_owner = this;
        struct ResetCallbackMarker {
          WindowPointerCaptureOwner* previous_query_owner;
          ~ResetCallbackMarker() {
            t_pointer_query_owner = previous_query_owner;
          }
        } reset_callback_marker{previous_query_owner};
        return callback(context, &locked_center);
      }();
  if (callback != nullptr) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      --in_flight_;
    }
    condition_.notify_all();
  }
  native_lock_active_ = query_ok && locked_center;
  // Roblox can keep Shift Lock active while chat has text focus. Honor that
  // native lock so camera motion stays relative and cannot leave the window.
  // Text editing only suppresses the host's fallback RMB camera capture.
  const bool right_drag_active = right_button_held_ && !text_input_active;
  const bool capture_requested = native_lock_active_ || right_drag_active;
  if (!captured_ && capture_requested) {
    release_position_ = right_drag_active
                            ? PointerReleasePosition::kDragStart
                            : PointerReleasePosition::kWindowCenter;
  } else if (native_lock_active_ && !right_button_held_ &&
             shift_key_pressed_during_right_drag_) {
    // Shift Lock took over the drag. An ordinary drag can also leave the
    // native query locked for one more pump after button-up.
    release_position_ = PointerReleasePosition::kWindowCenter;
  }
  // When capture is released, Roblox still draws its own cursor.
  // Show the system pointer only when the native client cannot provide one.
  const bool cursor_visible = !query_ok && !capture_requested;
  return Apply(capture_requested, cursor_visible, release_position_);
}

bool WindowPointerCaptureOwner::OnRightButton(bool pressed,
                                              bool text_input_active,
                                              PointerPosition position) {
  if (pressed) {
    focused_ = true;
    if (!right_button_held_ && !captured_) right_drag_anchor_ = position;
  }
  right_button_held_ = pressed;
  const bool applied = Pump(text_input_active);
  if (!pressed) shift_key_pressed_during_right_drag_ = false;
  return applied;
}

bool WindowPointerCaptureOwner::OnShiftKeyPressed(bool text_input_active) {
  focused_ = true;
  if (right_button_held_) shift_key_pressed_during_right_drag_ = true;
  return Pump(text_input_active);
}

bool WindowPointerCaptureOwner::NeedsRightButtonReleaseRecovery(
    bool /*observed_pressed*/) const {
  return false;
}

bool WindowPointerCaptureOwner::ShouldDispatchMouseMotion() {
  return true;
}

bool WindowPointerCaptureOwner::OnFocusGained(bool text_input_active) {
  focused_ = true;
  return Pump(text_input_active);
}

bool WindowPointerCaptureOwner::OnFocusLost() {
  focused_ = false;
  right_button_held_ = false;
  right_drag_anchor_.reset();
  shift_key_pressed_during_right_drag_ = false;
  return Apply(false, true, PointerReleasePosition::kUnchanged);
}

bool WindowPointerCaptureOwner::Shutdown() {
  ClearQuery();
  in_event_batch_ = false;
  return OnFocusLost();
}

void WindowPointerCaptureOwner::BeginEventBatch() { in_event_batch_ = true; }

void WindowPointerCaptureOwner::PrepareMouseEvent(
    platform::PlatformEvent& event) {
  if (auto* motion = std::get_if<platform::MouseMotionEvent>(&event.payload)) {
    motion->relative_mode = captured_;
    if (restored_cursor_) {
      // The coordinates in the queue still include the camera drag. Only
      // motion following the release contributes to the free cursor.
      restored_cursor_ = backend_->ResolvePosition(
          PointerPosition{restored_cursor_->x + motion->delta_x,
                          restored_cursor_->y + motion->delta_y});
      if (restored_cursor_) {
        motion->x = restored_cursor_->x;
        motion->y = restored_cursor_->y;
      }
    }
  } else if (auto* button =
                 std::get_if<platform::MouseButtonEvent>(&event.payload)) {
    button->relative_mode = captured_;
    auto position = restored_cursor_;
    if (captured_ && backend_ && button->button == SDL_BUTTON_RIGHT &&
        !button->pressed &&
        release_position_ == PointerReleasePosition::kDragStart &&
        right_drag_anchor_ &&
        !(shift_key_pressed_during_right_drag_ && native_lock_active_)) {
      // Roblox must receive button-up before its lock state can be queried.
      // Give it the drag's absolute release point in that same button event.
      position = backend_->ResolvePosition(right_drag_anchor_);
      button->use_capture_anchor = position.has_value();
    }
    if (position) {
      button->x = position->x;
      button->y = position->y;
    }
  } else if (auto* wheel =
                 std::get_if<platform::MouseWheelEvent>(&event.payload)) {
    wheel->relative_mode = captured_;
    if (restored_cursor_) {
      wheel->mouse_x = restored_cursor_->x;
      wheel->mouse_y = restored_cursor_->y;
    }
  }
}

bool WindowPointerCaptureOwner::EndEventBatch() {
  in_event_batch_ = false;
  return Commit();
}

bool WindowPointerCaptureOwner::Apply(
    bool capture, bool cursor_visible, PointerReleasePosition release_position) {
  if (capture || release_position == PointerReleasePosition::kUnchanged) {
    restored_cursor_.reset();
  } else if (captured_ && backend_) {
    if (release_position == PointerReleasePosition::kWindowCenter) {
      restored_cursor_ = backend_->ResolvePosition(std::nullopt);
    } else if (right_drag_anchor_) {
      restored_cursor_ = backend_->ResolvePosition(right_drag_anchor_);
    }
    if (restored_cursor_ && on_restore_) on_restore_(*restored_cursor_);
  }
  captured_ = capture;
  cursor_visible_ = cursor_visible;
  if (!capture && !right_button_held_) right_drag_anchor_.reset();
  return in_event_batch_ || Commit();
}

bool WindowPointerCaptureOwner::Commit() {
  PointerCaptureRequest request{captured_, cursor_visible_, restored_cursor_};
  if (restored_cursor_) {
    // A resize or a focus change can follow the last mouse event in the batch.
    request.restore_to = backend_->ResolvePosition(restored_cursor_);
    if (on_restore_ && request.restore_to &&
        (request.restore_to->x != restored_cursor_->x ||
         request.restore_to->y != restored_cursor_->y)) {
      on_restore_(*request.restore_to);
    }
  }
  restored_cursor_.reset();
  if (state_valid_ && captured_ == applied_.relative_mode &&
      cursor_visible_ == applied_.cursor_visible && !request.restore_to) {
    return true;
  }
  if (backend_ && backend_->Apply(request)) {
    if (captured_ != applied_.relative_mode) {
      std::fprintf(stderr, "  [input] SDL relative pointer capture %s\n",
                   captured_ ? "enabled" : "released");
    }
    if (cursor_visible_ != applied_.cursor_visible) {
      std::fprintf(stderr, "  [input] SDL system cursor %s\n",
                   cursor_visible_ ? "shown" : "hidden");
    }
    state_valid_ = true;
    applied_ = {captured_, cursor_visible_, std::nullopt};
    return true;
  }
  applied_ = {};
  state_valid_ = backend_ && backend_->Apply({false, true, request.restore_to});
  if (!state_valid_) restored_cursor_ = request.restore_to;
  captured_ = false;
  cursor_visible_ = true;
  return false;
}

std::optional<PointerPosition> SdlPointerCaptureBackend::ResolvePosition(
    std::optional<PointerPosition> anchor) const {
  auto* window = static_cast<SDL_Window*>(window_);
  int width = 0, height = 0;
  if (!window || SDL_GetKeyboardFocus() != window ||
      !SDL_GetWindowSize(window, &width, &height) || width <= 0 ||
      height <= 0) {
    return std::nullopt;
  }
  if (!anchor) return PointerPosition{width / 2.0f, height / 2.0f};
  if (!std::isfinite(anchor->x) || !std::isfinite(anchor->y))
    return std::nullopt;
  return PointerPosition{std::clamp(anchor->x, 0.0f, width - 1.0f),
                         std::clamp(anchor->y, 0.0f, height - 1.0f)};
}

bool SdlPointerCaptureBackend::Apply(const PointerCaptureRequest& request) {
  auto* window = static_cast<SDL_Window*>(window_);
  if (!window) {
    return false;
  }
  if (request.relative_mode && !SDL_SetWindowMouseGrab(window, true)) {
    return false;
  }
  if (request.restore_to && SDL_GetKeyboardFocus() == window) {
    SDL_WarpMouseInWindow(window, request.restore_to->x, request.restore_to->y);
  }
  if (!SDL_SetWindowRelativeMouseMode(window, request.relative_mode)) {
    return false;
  }
  if (!request.relative_mode && !SDL_SetWindowMouseGrab(window, false)) {
    return false;
  }
  return request.cursor_visible ? SDL_ShowCursor() : SDL_HideCursor();
}

}  // namespace window
}  // namespace mocktail
