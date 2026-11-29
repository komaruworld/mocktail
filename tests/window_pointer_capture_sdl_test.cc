#include "window/window.h"

#include "runtime/roblox_input_router.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <memory>
#include <optional>
#include <string_view>

#include <SDL3/SDL.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#undef Status

namespace mocktail::window {
namespace {

class WindowPointerCaptureSdlTest : public testing::Test {
 protected:
  void SetUp() override {
    const char* isolated = std::getenv("MOCKTAIL_POINTER_TEST_XVFB");
    if (isolated == nullptr || std::string_view(isolated) != "1") {
      GTEST_SKIP() << "Run through run_xvfb_pointer_test.py";
    }
    ASSERT_TRUE(Init(800, 600, "Mocktail pointer regression"))
        << SDL_GetError();
    window_ = static_cast<SDL_Window*>(GetBackendWindow());
    ASSERT_NE(window_, nullptr) << SDL_GetError();
    ASSERT_TRUE(SDL_SetWindowPosition(window_, 200, 100)) << SDL_GetError();
    display_ = XOpenDisplay(nullptr);
    ASSERT_NE(display_, nullptr);
    window_id_ = static_cast<Window>(SDL_GetNumberProperty(
        SDL_GetWindowProperties(window_), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
    ASSERT_NE(window_id_, 0UL);
    int event_base = 0, error_base = 0, major = 0, minor = 0;
    ASSERT_TRUE(XTestQueryExtension(display_, &event_base, &error_base,
                                    &major, &minor));
    XSetInputFocus(display_, window_id_, RevertToParent, CurrentTime);
    QueueMotion(300, 200);
    XSync(display_, False);
    for (int attempt = 0; attempt < 8; ++attempt) {
      SDL_Delay(10);
      SDL_PumpEvents();
    }
    ASSERT_EQ(SDL_GetKeyboardFocus(), window_);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    runtime::RobloxInputSink sink{};
    sink.context = this;
    sink.mouse_move = [](void* context, float x, float y, float, float) {
      static_cast<WindowPointerCaptureSdlTest*>(context)->last_move_ = {x, y};
      return Status::Ok();
    };
    sink.mouse_button = [](void* context, float x, float y, bool down,
                           int32_t button) {
      auto& test = *static_cast<WindowPointerCaptureSdlTest*>(context);
      if (button == 1 && down) {
        test.last_press_ = PointerPosition{x, y};
        SDL_GetMouseState(&test.cached_at_press_.x, &test.cached_at_press_.y);
        ++test.presses_;
      } else if (button == 1) {
        test.last_release_ = {x, y};
        ++test.releases_;
      } else if (button == 0 && down) {
        test.left_press_ = {x, y};
      }
      return Status::Ok();
    };
    sink.mouse_wheel = [](void* context, float x, float y, float) {
      static_cast<WindowPointerCaptureSdlTest*>(context)->wheel_position_ = {x,
                                                                             y};
      return Status::Ok();
    };
    router_ = std::make_unique<runtime::RobloxInputRouter>(sink);
    const auto viewport = GetWindowViewportSnapshot();
    ASSERT_TRUE(router_
                    ->Activate({viewport.logical_width, viewport.logical_height,
                                viewport.pixel_width, viewport.pixel_height,
                                viewport.dpi_scale},
                               true)
                    .ok());
    ASSERT_TRUE(SetPlatformEventObserver(
        [](void* context, const platform::PlatformEvent& event) {
          static_cast<runtime::RobloxInputRouter*>(context)->HandleEvent(event);
        },
        router_.get()));
    ASSERT_TRUE(SetMouseLockQueryCallback(Query, this));
    ASSERT_TRUE(PumpEvents());
    ExpectPosition(300, 200);
  }

  void TearDown() override {
    if (display_ != nullptr) {
      XTestFakeButtonEvent(display_, 3, False, 0);
      if (foreign_window_ != 0) XDestroyWindow(display_, foreign_window_);
      XSync(display_, False);
      XCloseDisplay(display_);
    }
    if (window_ != nullptr) Shutdown();
  }

  static bool Query(void* context, bool* locked) {
    *locked = static_cast<WindowPointerCaptureSdlTest*>(context)->native_lock_;
    return true;
  }

  void QueueMotion(int x, int y) {
    ASSERT_NE(XTestFakeMotionEvent(display_, 0, x, y, 0), 0);
  }

  void QueueRightButton(bool down) {
    ASSERT_NE(XTestFakeButtonEvent(display_, 3, down ? True : False, 0), 0);
  }

  void Pump(bool dispatch = true) {
    XSync(display_, False);
    SDL_Delay(30);
    if (dispatch) {
      ASSERT_TRUE(PumpEvents());
    } else {
      SDL_PumpEvents();
    }
  }

  void PressShift() {
    const auto shift = XKeysymToKeycode(display_, XK_Shift_L);
    ASSERT_NE(XTestFakeKeyEvent(display_, shift, True, 0), 0);
    ASSERT_NE(XTestFakeKeyEvent(display_, shift, False, 0), 0);
    Pump();
  }

  void ExpectPosition(float x, float y) {
    XSync(display_, False);
    SDL_Delay(20);
    float actual_x = 0, actual_y = 0;
    SDL_GetGlobalMouseState(&actual_x, &actual_y);
    EXPECT_NEAR(actual_x, x, 1.0F);
    EXPECT_NEAR(actual_y, y, 1.0F);
  }

  void BeginRightDrag() {
    QueueRightButton(true);
    Pump();
    ASSERT_EQ(presses_, 1);
    ASSERT_TRUE(SDL_GetWindowRelativeMouseMode(window_));
  }

  void ReleaseRightDrag() {
    QueueRightButton(false);
    Pump();
    ASSERT_EQ(releases_, 1);
  }

  SDL_Window* window_ = nullptr;
  Display* display_ = nullptr;
  Window window_id_ = 0;
  Window foreign_window_ = 0;
  bool native_lock_ = false;
  int presses_ = 0;
  int releases_ = 0;
  std::optional<PointerPosition> last_press_;
  PointerPosition cached_at_press_;
  PointerPosition last_move_;
  PointerPosition last_release_;
  PointerPosition left_press_;
  PointerPosition wheel_position_;
  std::unique_ptr<runtime::RobloxInputRouter> router_;
};

TEST_F(WindowPointerCaptureSdlTest, RestoresTheRightButtonPressPosition) {
  BeginRightDrag();
  QueueMotion(500, 400);
  Pump();
  ReleaseRightDrag();
  EXPECT_FALSE(SDL_GetWindowRelativeMouseMode(window_));
  ExpectPosition(300, 200);
}

TEST_F(WindowPointerCaptureSdlTest, IgnoresLaterMotionInTheSameEventBatch) {
  QueueRightButton(true);
  QueueMotion(2800, 300);
  Pump();
  ASSERT_EQ(presses_, 1);
  ASSERT_TRUE(last_press_.has_value());
  EXPECT_FLOAT_EQ(last_press_->x, 100);
  EXPECT_FLOAT_EQ(last_press_->y, 100);
  ASSERT_GT(cached_at_press_.x, 800);
  ASSERT_TRUE(SDL_GetWindowRelativeMouseMode(window_));
  QueueMotion(500, 400);
  Pump();
  ReleaseRightDrag();
  ExpectPosition(300, 200);
}

TEST_F(WindowPointerCaptureSdlTest, EntireDragInOnePumpRestoresPressPosition) {
  QueueRightButton(true);
  QueueMotion(2800, 300);
  QueueRightButton(false);
  Pump();

  ASSERT_EQ(presses_, 1);
  ASSERT_EQ(releases_, 1);
  EXPECT_FALSE(SDL_GetWindowRelativeMouseMode(window_));
  EXPECT_FLOAT_EQ(last_release_.x, 100);
  EXPECT_FLOAT_EQ(last_release_.y, 100);
  ExpectPosition(300, 200);
}

TEST_F(WindowPointerCaptureSdlTest,
       RapidRightClickKeepsDesktopAndGameAtDragStart) {
  BeginRightDrag();
  ASSERT_NE(XTestFakeRelativeMotionEvent(display_, 450, 120, 0), 0);
  Pump();
  EXPECT_FLOAT_EQ(last_move_.x, 550);
  QueueRightButton(false);
  QueueRightButton(true);
  QueueRightButton(false);
  Pump();

  ASSERT_EQ(presses_, 2);
  ASSERT_EQ(releases_, 2);
  ASSERT_TRUE(last_press_);
  EXPECT_FLOAT_EQ(last_press_->x, 100);
  EXPECT_FLOAT_EQ(last_press_->y, 100);
  EXPECT_FLOAT_EQ(last_release_.x, 100);
  EXPECT_FLOAT_EQ(last_release_.y, 100);
  ExpectPosition(300, 200);
}

TEST_F(WindowPointerCaptureSdlTest,
       MotionAfterReleaseMovesTheNextClickFromDragStart) {
  BeginRightDrag();
  ASSERT_NE(XTestFakeRelativeMotionEvent(display_, 450, 120, 0), 0);
  QueueRightButton(false);
  ASSERT_NE(XTestFakeRelativeMotionEvent(display_, 15, 7, 0), 0);
  ASSERT_NE(XTestFakeButtonEvent(display_, 4, True, 0), 0);
  ASSERT_NE(XTestFakeButtonEvent(display_, 4, False, 0), 0);
  ASSERT_NE(XTestFakeButtonEvent(display_, 1, True, 0), 0);
  ASSERT_NE(XTestFakeButtonEvent(display_, 1, False, 0), 0);
  Pump();

  EXPECT_FLOAT_EQ(last_release_.x, 100);
  EXPECT_FLOAT_EQ(last_release_.y, 100);
  EXPECT_FLOAT_EQ(wheel_position_.x, 115);
  EXPECT_FLOAT_EQ(wheel_position_.y, 107);
  EXPECT_FLOAT_EQ(left_press_.x, 115);
  EXPECT_FLOAT_EQ(left_press_.y, 107);
  ExpectPosition(315, 207);
}

TEST_F(WindowPointerCaptureSdlTest, FocusLossDoesNotWarpToTheOldWindow) {
  BeginRightDrag();
  foreign_window_ = XCreateSimpleWindow(
      display_, DefaultRootWindow(display_), 2100, 100, 800, 600, 0, 0, 0);
  ASSERT_NE(foreign_window_, 0UL);
  XMapWindow(display_, foreign_window_);
  XSetInputFocus(display_, foreign_window_, RevertToParent, CurrentTime);
  Pump(false);
  ASSERT_NE(SDL_GetKeyboardFocus(), window_);
  QueueMotion(2300, 400);
  Pump(false);
  ExpectPosition(2300, 400);
  ASSERT_TRUE(PumpEvents());
  EXPECT_FALSE(SDL_GetWindowRelativeMouseMode(window_));
  ExpectPosition(2300, 400);
}

TEST_F(WindowPointerCaptureSdlTest, ShiftUnlockCentersTheNextRightClick) {
  native_lock_ = true;
  PressShift();
  QueueMotion(500, 400);
  Pump();
  native_lock_ = false;
  PressShift();
  ExpectPosition(600, 400);

  BeginRightDrag();
  ASSERT_TRUE(last_press_.has_value());
  EXPECT_FLOAT_EQ(last_press_->x, 400);
  EXPECT_FLOAT_EQ(last_press_->y, 300);
  ReleaseRightDrag();
  ExpectPosition(600, 400);
}

TEST_F(WindowPointerCaptureSdlTest, NativeLockUsesCurrentCenterAfterResizeAndRightDrag) {
  native_lock_ = true;
  ASSERT_TRUE(PumpEvents());
  ASSERT_TRUE(SDL_GetWindowRelativeMouseMode(window_));
  QueueMotion(500, 400);
  Pump();
  BeginRightDrag();
  ReleaseRightDrag();
  EXPECT_TRUE(SDL_GetWindowRelativeMouseMode(window_));
  ASSERT_TRUE(SDL_SetWindowSize(window_, 600, 400));
  ASSERT_TRUE(SDL_SyncWindow(window_));
  Pump();
  int width, height, x, y;
  ASSERT_TRUE(SDL_GetWindowSize(window_, &width, &height));
  ASSERT_EQ(width, 600);
  ASSERT_EQ(height, 400);
  ASSERT_TRUE(SDL_GetWindowPosition(window_, &x, &y));
  native_lock_ = false;
  ASSERT_TRUE(PumpEvents());
  EXPECT_FALSE(SDL_GetWindowRelativeMouseMode(window_));
  ExpectPosition(x + width / 2, y + height / 2);
}

TEST_F(WindowPointerCaptureSdlTest, ShiftLockTakingOverRightDragReleasesAtCenter) {
  BeginRightDrag();
  native_lock_ = true;
  PressShift();
  ReleaseRightDrag();
  ASSERT_TRUE(SDL_GetWindowRelativeMouseMode(window_));
  native_lock_ = false;
  ASSERT_TRUE(PumpEvents());
  ExpectPosition(600, 400);
}

TEST_F(WindowPointerCaptureSdlTest, RightDragRestoresPressWhenNativeUnlockIsDelayed) {
  BeginRightDrag();
  ASSERT_NE(XTestFakeRelativeMotionEvent(display_, 300, 0, 0), 0);
  native_lock_ = true;
  ReleaseRightDrag();
  ASSERT_TRUE(SDL_GetWindowRelativeMouseMode(window_));
  EXPECT_FLOAT_EQ(last_release_.x, 100);
  ASSERT_NE(XTestFakeRelativeMotionEvent(display_, 10, 0, 0), 0);
  Pump();
  EXPECT_FLOAT_EQ(last_move_.x, 410);
  native_lock_ = false;
  ASSERT_TRUE(PumpEvents());
  EXPECT_FLOAT_EQ(last_move_.x, 100);
  ExpectPosition(300, 200);
}

TEST_F(WindowPointerCaptureSdlTest, ResizeKeepsTheRestoredPointerInsideTheWindow) {
  QueueMotion(800, 600);
  Pump();
  BeginRightDrag();
  ASSERT_TRUE(last_press_.has_value());
  EXPECT_FLOAT_EQ(last_press_->x, 600);
  EXPECT_FLOAT_EQ(last_press_->y, 500);
  ASSERT_TRUE(SDL_SetWindowSize(window_, 300, 200));
  Pump();
  ReleaseRightDrag();
  ExpectPosition(499, 299);
}

}  // namespace
}  // namespace mocktail::window
