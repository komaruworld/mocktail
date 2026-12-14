#include "runtime/roblox_input_router.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_scancode.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "mocktail/platform/sdl_event_converter.h"

namespace mocktail {
namespace runtime {
namespace {

struct MouseMoveCall {
  float x = 0.0f;
  float y = 0.0f;
  float delta_x = 0.0f;
  float delta_y = 0.0f;
};

struct MouseButtonCall {
  float x = 0.0f;
  float y = 0.0f;
  bool pressed = false;
  int32_t button = -1;
};

struct MouseWheelCall {
  float x = 0.0f;
  float y = 0.0f;
  float delta_y = 0.0f;
};

struct TouchCall {
  int32_t pointer_id = -1;
  float x = 0.0f;
  float y = 0.0f;
  int32_t action = -1;
  int32_t width = 0;
  int32_t height = 0;
};

struct KeyCall {
  bool pressed = false;
  int32_t scan_code = 0;
  int32_t key_code = 0;
  bool repeat = false;
};

struct Probe {
  std::vector<MouseMoveCall> mouse_moves;
  std::vector<MouseButtonCall> mouse_buttons;
  std::vector<MouseWheelCall> mouse_wheels;
  std::vector<TouchCall> touches;
  std::vector<KeyCall> keys;
  std::vector<std::string> text_operations;
  std::vector<std::string> ordered_operations;
  Status next_status = Status::Ok();

  size_t CallCount() const {
    return mouse_moves.size() + mouse_buttons.size() + mouse_wheels.size() +
           touches.size() + keys.size() + text_operations.size();
  }
};

class ClipboardProbe final : public platform::TextClipboard {
 public:
  Status ReadText(std::string* text) override {
    ++read_calls;
    *text = value;
    return Status::Ok();
  }

  Status WriteText(const std::string& text) override {
    value = text;
    return Status::Ok();
  }

  std::string value;
  int read_calls = 0;
};

Status ConsumeStatus(Probe* probe) {
  Status status = probe->next_status;
  probe->next_status = Status::Ok();
  return status;
}

Status MouseMove(void* context, float x, float y, float delta_x,
                 float delta_y) {
  auto* probe = static_cast<Probe*>(context);
  probe->mouse_moves.push_back({x, y, delta_x, delta_y});
  return ConsumeStatus(probe);
}

Status MouseButton(void* context, float x, float y, bool pressed,
                   int32_t button) {
  auto* probe = static_cast<Probe*>(context);
  probe->mouse_buttons.push_back({x, y, pressed, button});
  return ConsumeStatus(probe);
}

Status MouseWheel(void* context, float x, float y, float delta_y) {
  auto* probe = static_cast<Probe*>(context);
  probe->mouse_wheels.push_back({x, y, delta_y});
  return ConsumeStatus(probe);
}

Status Touch(void* context, int32_t pointer_id, float x, float y,
             int32_t action, int32_t width, int32_t height) {
  auto* probe = static_cast<Probe*>(context);
  probe->touches.push_back({pointer_id, x, y, action, width, height});
  return ConsumeStatus(probe);
}

Status Key(void* context, bool pressed, int32_t scan_code, int32_t key_code,
           bool repeat) {
  auto* probe = static_cast<Probe*>(context);
  probe->keys.push_back({pressed, scan_code, key_code, repeat});
  probe->ordered_operations.push_back(pressed ? "key-down" : "key-up");
  return ConsumeStatus(probe);
}

Status SyncText(void* context, const char*, std::size_t, int32_t) {
  auto* probe = static_cast<Probe*>(context);
  probe->text_operations.push_back("sync");
  probe->ordered_operations.push_back("sync");
  return ConsumeStatus(probe);
}

Status PassText(void* context, int64_t, const char*, std::size_t, bool,
                int32_t) {
  auto* probe = static_cast<Probe*>(context);
  probe->text_operations.push_back("pass");
  probe->ordered_operations.push_back("pass");
  return ConsumeStatus(probe);
}

Status TextHandle(void* context, int64_t) {
  auto* probe = static_cast<Probe*>(context);
  probe->text_operations.push_back("handle");
  probe->ordered_operations.push_back("handle");
  return ConsumeStatus(probe);
}

RobloxInputSink Sink(Probe* probe) {
  RobloxInputSink sink = {probe, MouseMove, MouseButton, MouseWheel,
                          Touch, Key,       {}};
  sink.text = {probe, SyncText, PassText, TextHandle, TextHandle};
  return sink;
}

platform::PlatformEvent Event(platform::PlatformEventPayload payload) {
  return {123, std::move(payload)};
}

class RobloxInputRouterTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(router_.Activate({1280, 720, 2560, 1440, 2.0F}, true).ok());
  }

  Probe probe_;
  RobloxInputRouter router_{Sink(&probe_)};
};

TEST(RobloxInputMappingTest, MapsMouseButtonsForNativeInput) {
  EXPECT_EQ(MapSdlMouseButtonToRoblox(SDL_BUTTON_LEFT), 0);
  EXPECT_EQ(MapSdlMouseButtonToRoblox(SDL_BUTTON_RIGHT), 1);
  EXPECT_EQ(MapSdlMouseButtonToRoblox(SDL_BUTTON_MIDDLE), 2);
  EXPECT_EQ(MapSdlMouseButtonToRoblox(SDL_BUTTON_X1), 7);
  EXPECT_EQ(MapSdlMouseButtonToRoblox(SDL_BUTTON_X2), 15);
  EXPECT_EQ(MapSdlMouseButtonToRoblox(42), -1);
}

TEST(RobloxInputMappingTest, MapsSdlUsbKeysToLinuxAndAndroidCodes) {
  EXPECT_EQ(MapSdlKeyToAndroid(SDL_SCANCODE_W).scan_code, 17);
  EXPECT_EQ(MapSdlKeyToAndroid(SDL_SCANCODE_W).key_code, 51);
  EXPECT_EQ(MapSdlKeyToAndroid(SDL_SCANCODE_SPACE).scan_code, 57);
  EXPECT_EQ(MapSdlKeyToAndroid(SDL_SCANCODE_SPACE).key_code, 62);
  EXPECT_EQ(MapSdlKeyToAndroid(SDL_SCANCODE_LSHIFT).scan_code, 42);
  EXPECT_EQ(MapSdlKeyToAndroid(SDL_SCANCODE_LSHIFT).key_code, 59);
  EXPECT_FALSE(MapSdlKeyToAndroid(SDL_SCANCODE_UNKNOWN).valid());
}

TEST(SurfaceCoordinateTransformTest,
     MapsBetweenHostLogicalAndGuestPhysicalSurfaceCoordinates) {
  const platform::SurfaceCoordinateTransform retina = {1280, 720, 2560, 1440};
  ASSERT_TRUE(retina.valid());
  EXPECT_EQ(retina.rounded_guest_width(), 2560);
  EXPECT_EQ(retina.rounded_guest_height(), 1440);
  EXPECT_FLOAT_EQ(retina.HostLogicalToGuestX(321.0F), 642.0F);
  EXPECT_FLOAT_EQ(retina.GuestToHostLogicalY(246.0F), 123.0F);

  const platform::SurfaceCoordinateTransform x11 = {1624, 811, 1624, 811};
  const float host_x = x11.GuestToHostLogicalX(943.0F);
  const float host_y = x11.GuestToHostLogicalY(527.0F);
  EXPECT_FLOAT_EQ(host_x, 943.0F);
  EXPECT_FLOAT_EQ(host_y, 527.0F);
  EXPECT_FLOAT_EQ(x11.HostLogicalToGuestX(host_x), 943.0F);
  EXPECT_FLOAT_EQ(x11.HostLogicalToGuestY(host_y), 527.0F);

  // Wayland wp_viewporter fractional scaling can produce odd buffer extents
  // (e.g. 1281x721 logical at 1.5x -> 1922x1082 pixels). Per-axis ratio keeps
  // logical<->pixel mapping exact without 1px rounding drift.
  const platform::SurfaceCoordinateTransform fractional = {1281, 721, 1922,
                                                           1082};
  ASSERT_TRUE(fractional.valid());
  EXPECT_FLOAT_EQ(fractional.HostLogicalToGuestX(1281.0F), 1922.0F);
  EXPECT_FLOAT_EQ(fractional.HostLogicalToGuestY(721.0F), 1082.0F);
  EXPECT_FLOAT_EQ(fractional.GuestToHostLogicalX(1922.0F), 1281.0F);
  EXPECT_FLOAT_EQ(fractional.GuestToHostLogicalY(1082.0F), 721.0F);

  EXPECT_FLOAT_EQ(platform::ComputeSurfaceDensityScale(1280, 1920), 1.5F);
  EXPECT_FLOAT_EQ(platform::ComputeSurfaceDensityScale(0, 1920), 1.0F);
  EXPECT_FLOAT_EQ(platform::ComputeSurfaceDensityScale(1280, 0), 1.0F);
  EXPECT_FLOAT_EQ(platform::ComputeSurfaceDensityScale(-10, 1920), 1.0F);
}

TEST_F(RobloxInputRouterTest, RoutesMouseMotionButtonAndVerticalWheel) {
  EXPECT_TRUE(router_
                  .HandleEvent(Event(platform::MouseMotionEvent{
                      100.0f, 80.0f, 5.0f, -3.0f, 0}))
                  .dispatched());
  EXPECT_TRUE(router_
                  .HandleEvent(Event(platform::MouseButtonEvent{
                      true, SDL_BUTTON_RIGHT, 1, 100.0f, 80.0f}))
                  .dispatched());
  EXPECT_TRUE(router_
                  .HandleEvent(Event(
                      platform::MouseWheelEvent{0.0f, -2.0f, -4.0f, -5.0f}))
                  .dispatched());

  ASSERT_EQ(probe_.mouse_moves.size(), 1U);
  EXPECT_FLOAT_EQ(probe_.mouse_moves[0].x, 200.0f);
  EXPECT_FLOAT_EQ(probe_.mouse_moves[0].y, 160.0f);
  EXPECT_FLOAT_EQ(probe_.mouse_moves[0].delta_x, 10.0f);
  EXPECT_FLOAT_EQ(probe_.mouse_moves[0].delta_y, -6.0f);
  ASSERT_EQ(probe_.mouse_buttons.size(), 1U);
  EXPECT_FLOAT_EQ(probe_.mouse_buttons[0].x, 200.0f);
  EXPECT_FLOAT_EQ(probe_.mouse_buttons[0].y, 160.0f);
  EXPECT_EQ(probe_.mouse_buttons[0].button, 1);
  ASSERT_EQ(probe_.mouse_wheels.size(), 1U);
  EXPECT_FLOAT_EQ(probe_.mouse_wheels[0].x, 0.0f);
  EXPECT_FLOAT_EQ(probe_.mouse_wheels[0].y, 0.0f);
  EXPECT_FLOAT_EQ(probe_.mouse_wheels[0].delta_y, -2.0f);
}

TEST_F(RobloxInputRouterTest, MiddleClickUsesMouseButton3OnPressAndRelease) {
  ASSERT_TRUE(router_
                  .HandleEvent(Event(platform::MouseButtonEvent{
                      true, SDL_BUTTON_MIDDLE, 1, 100.0f, 80.0f}))
                  .dispatched());
  EXPECT_EQ(router_.Snapshot().active_mouse_buttons, 1U);
  ASSERT_TRUE(router_
                  .HandleEvent(Event(platform::MouseButtonEvent{
                      false, SDL_BUTTON_MIDDLE, 1, 100.0f, 80.0f}))
                  .dispatched());

  ASSERT_EQ(probe_.mouse_buttons.size(), 2U);
  EXPECT_TRUE(probe_.mouse_buttons[0].pressed);
  EXPECT_EQ(probe_.mouse_buttons[0].button, 2);
  EXPECT_FALSE(probe_.mouse_buttons[1].pressed);
  EXPECT_EQ(probe_.mouse_buttons[1].button, 2);
  EXPECT_EQ(router_.Snapshot().active_mouse_buttons, 0U);
}

TEST_F(RobloxInputRouterTest, MouseOriginIsAnAbsolutePosition) {
  ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseMotionEvent{
      100.0F, 80.0F, 0.0F, 0.0F, 0})).dispatched());
  ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseMotionEvent{
      0.0F, 0.0F, -4.0F, -7.0F, 0})).dispatched());

  const auto& move = probe_.mouse_moves.back();
  EXPECT_FLOAT_EQ(move.x, 0.0F);
  EXPECT_FLOAT_EQ(move.y, 0.0F);
  EXPECT_FLOAT_EQ(move.delta_x, -8.0F);
  EXPECT_FLOAT_EQ(move.delta_y, -14.0F);
}

TEST_F(RobloxInputRouterTest, ClickAtOriginDoesNotReusePreviousPosition) {
  ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseMotionEvent{
      100.0F, 80.0F, 0.0F, 0.0F, 0})).dispatched());
  ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseButtonEvent{
      true, SDL_BUTTON_RIGHT, 1, 0.0F, 0.0F})).dispatched());

  const auto& button = probe_.mouse_buttons.back();
  EXPECT_FLOAT_EQ(button.x, 0.0F);
  EXPECT_FLOAT_EQ(button.y, 0.0F);
}

TEST_F(RobloxInputRouterTest, CapturedPointerKeepsMovingBeyondWindowEdges) {
  float x = 640.0F;
  float y = 360.0F;
  ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseMotionEvent{
      x, y, 0.0F, 0.0F, 0})).dispatched());
  float guest_x = x * 2.0F;
  float guest_y = y * 2.0F;
  const std::pair<float, float> deltas[] = {
      {4000.0F, 0.0F}, {-8000.0F, 0.0F}, {4000.0F, 0.0F},
      {0.0F, 4000.0F}, {0.0F, -8000.0F}, {0.0F, 4000.0F}};
  for (const auto& delta : deltas) {
    ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseMotionEvent{
        640.0F, 360.0F, delta.first, delta.second, SDL_BUTTON_RMASK, true}))
                    .dispatched());
    guest_x += delta.first * 2.0F;
    guest_y += delta.second * 2.0F;
    const auto& move = probe_.mouse_moves.back();
    EXPECT_FLOAT_EQ(move.x, guest_x);
    EXPECT_FLOAT_EQ(move.y, guest_y);
    EXPECT_FLOAT_EQ(move.delta_x, delta.first * 2.0F);
    EXPECT_FLOAT_EQ(move.delta_y, delta.second * 2.0F);
  }
}

TEST_F(RobloxInputRouterTest, CapturedButtonsAndWheelPreserveVirtualPosition) {
  ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseMotionEvent{
      100.0F, 80.0F, 0.0F, 0.0F, 0})).dispatched());
  ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseMotionEvent{
      1279.0F, 0.0F, 1500.0F, -200.0F, 0, true})).dispatched());
  ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseButtonEvent{
      true, SDL_BUTTON_LEFT, 1, 640.0F, 360.0F, true})).dispatched());
  EXPECT_FLOAT_EQ(probe_.mouse_buttons.back().x, 2559.0F);
  EXPECT_FLOAT_EQ(probe_.mouse_buttons.back().y, 0.0F);

  ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseWheelEvent{
      0.0F, -1.0F, 640.0F, 360.0F, true})).dispatched());
  EXPECT_FLOAT_EQ(probe_.mouse_wheels.back().x, 3200.0F);
  EXPECT_FLOAT_EQ(probe_.mouse_wheels.back().y, 0.0F);
  EXPECT_FLOAT_EQ(probe_.mouse_wheels.back().delta_y, -1.0F);

  ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseMotionEvent{
      1279.0F, 0.0F, 1.0F, 2.0F, 0, true})).dispatched());
  EXPECT_FLOAT_EQ(probe_.mouse_moves.back().x, 3202.0F);
  EXPECT_FLOAT_EQ(probe_.mouse_moves.back().y, -236.0F);
}

TEST_F(RobloxInputRouterTest, AbsoluteMotionResetsPositionAfterCapture) {
  ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseMotionEvent{
      640.0F, 360.0F, 4000.0F, -4000.0F, 0, true})).dispatched());
  ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseMotionEvent{
      20.0F, 30.0F, 0.0F, 0.0F, 0})).dispatched());
  ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseMotionEvent{
      640.0F, 360.0F, 1.0F, 2.0F, 0, true})).dispatched());
  EXPECT_FLOAT_EQ(probe_.mouse_moves.back().x, 42.0F);
  EXPECT_FLOAT_EQ(probe_.mouse_moves.back().y, 64.0F);
}

TEST_F(RobloxInputRouterTest,
       ScalesMouseCoordinatesAfterDisplayScaleChange) {
  const RobloxInputDispatchResult resize = router_.HandleEvent(
      Event(platform::WindowResizedEvent{1000, 800, 1250, 1000, 1.25F}));
  ASSERT_EQ(resize.state, RobloxInputDispatchState::kStateUpdated);

  ASSERT_TRUE(router_
                  .HandleEvent(Event(platform::MouseMotionEvent{
                      400.0f, 240.0f, 8.0f, -4.0f, 0}))
                  .dispatched());
  ASSERT_TRUE(router_
                  .HandleEvent(Event(platform::MouseButtonEvent{
                      true, SDL_BUTTON_LEFT, 1, 300.0f, 200.0f}))
                  .dispatched());
  ASSERT_TRUE(router_
                  .HandleEvent(Event(
                      platform::MouseWheelEvent{0.0f, 2.0f, 600.0f, 400.0f}))
                  .dispatched());

  ASSERT_EQ(probe_.mouse_moves.size(), 1U);
  EXPECT_FLOAT_EQ(probe_.mouse_moves[0].x, 500.0f);
  EXPECT_FLOAT_EQ(probe_.mouse_moves[0].y, 300.0f);
  EXPECT_FLOAT_EQ(probe_.mouse_moves[0].delta_x, 10.0f);
  EXPECT_FLOAT_EQ(probe_.mouse_moves[0].delta_y, -5.0f);

  ASSERT_EQ(probe_.mouse_buttons.size(), 1U);
  EXPECT_FLOAT_EQ(probe_.mouse_buttons[0].x, 375.0f);
  EXPECT_FLOAT_EQ(probe_.mouse_buttons[0].y, 250.0f);

  ASSERT_EQ(probe_.mouse_wheels.size(), 1U);
  EXPECT_FLOAT_EQ(probe_.mouse_wheels[0].x, 750.0f);
  EXPECT_FLOAT_EQ(probe_.mouse_wheels[0].y, 500.0f);
  EXPECT_FLOAT_EQ(probe_.mouse_wheels[0].delta_y, 2.0f);
}

TEST_F(RobloxInputRouterTest,
       MapsHostLogicalPointerCoordinatesToPhysicalSurface) {
  const RobloxInputDispatchResult resize = router_.HandleEvent(
      Event(platform::WindowResizedEvent{1624, 811, 1624, 811, 1.0F}));
  ASSERT_EQ(resize.state, RobloxInputDispatchState::kStateUpdated);

  ASSERT_TRUE(router_
                  .HandleEvent(Event(platform::MouseMotionEvent{
                      1080.5F, 604.0F, 10.0F, -5.0F, 0}))
                  .dispatched());

  ASSERT_EQ(probe_.mouse_moves.size(), 1U);
  EXPECT_FLOAT_EQ(probe_.mouse_moves[0].x, 1080.5F);
  EXPECT_FLOAT_EQ(probe_.mouse_moves[0].y, 604.0F);
  EXPECT_FLOAT_EQ(probe_.mouse_moves[0].delta_x, 10.0F);
  EXPECT_FLOAT_EQ(probe_.mouse_moves[0].delta_y, -5.0F);
}

TEST_F(RobloxInputRouterTest, ScalesNormalizedTouchAndKeepsStablePointerIds) {
  EXPECT_TRUE(router_
                  .HandleEvent(Event(platform::TouchEvent{
                      platform::TouchEvent::Action::kDown, 10, 1001, 0.25f,
                      0.5f, 0.0f, 0.0f, 1.0f}))
                  .dispatched());
  EXPECT_TRUE(router_
                  .HandleEvent(Event(platform::TouchEvent{
                      platform::TouchEvent::Action::kDown, 10, 9000000000LL,
                      0.75f, 0.25f, 0.0f, 0.0f, 1.0f}))
                  .dispatched());
  EXPECT_TRUE(router_
                  .HandleEvent(Event(platform::TouchEvent{
                      platform::TouchEvent::Action::kMove, 10, 1001, 0.5f, 1.0f,
                      0.25f, 0.5f, 1.0f}))
                  .dispatched());
  EXPECT_TRUE(router_
                  .HandleEvent(Event(platform::TouchEvent{
                      platform::TouchEvent::Action::kUp, 10, 1001, 0.5f, 1.0f,
                      0.0f, 0.0f, 0.0f}))
                  .dispatched());
  EXPECT_TRUE(router_
                  .HandleEvent(Event(platform::TouchEvent{
                      platform::TouchEvent::Action::kDown, 20, 2002, 0.1f, 0.1f,
                      0.0f, 0.0f, 1.0f}))
                  .dispatched());

  ASSERT_EQ(probe_.touches.size(), 5U);
  EXPECT_EQ(probe_.touches[0].pointer_id, 0);
  EXPECT_EQ(probe_.touches[0].action, 0);
  EXPECT_FLOAT_EQ(probe_.touches[0].x, 640.0f);
  EXPECT_FLOAT_EQ(probe_.touches[0].y, 720.0f);
  EXPECT_EQ(probe_.touches[0].width, 2560);
  EXPECT_EQ(probe_.touches[0].height, 1440);
  EXPECT_EQ(probe_.touches[1].pointer_id, 1);
  EXPECT_EQ(probe_.touches[2].pointer_id, 0);
  EXPECT_EQ(probe_.touches[2].action, 1);
  EXPECT_EQ(probe_.touches[3].pointer_id, 0);
  EXPECT_EQ(probe_.touches[3].action, 2);
  EXPECT_EQ(probe_.touches[4].pointer_id, 0);
  EXPECT_EQ(probe_.touches[4].action, 0);
}

TEST_F(RobloxInputRouterTest, ResizeChangesTouchScaleAndNativeViewport) {
  RobloxInputDispatchResult resize = router_.HandleEvent(
      Event(platform::WindowResizedEvent{640, 360, 1920, 1080, 3.0F}));
  EXPECT_EQ(resize.state, RobloxInputDispatchState::kStateUpdated);

  EXPECT_TRUE(router_
                  .HandleEvent(Event(
                      platform::TouchEvent{platform::TouchEvent::Action::kDown,
                                           1, 2, 0.5f, 0.5f, 0.0f, 0.0f, 1.0f}))
                  .dispatched());

  ASSERT_EQ(probe_.touches.size(), 1U);
  EXPECT_FLOAT_EQ(probe_.touches[0].x, 960.0f);
  EXPECT_FLOAT_EQ(probe_.touches[0].y, 540.0f);
  EXPECT_EQ(probe_.touches[0].width, 1920);
  EXPECT_EQ(probe_.touches[0].height, 1080);
  EXPECT_EQ(router_.Snapshot().viewport.pixel_width, 1920);
}

TEST_F(RobloxInputRouterTest, RoutesMappedHardwareKeyAndRepeat) {
  RobloxInputDispatchResult down = router_.HandleEvent(
      Event(platform::KeyEvent{true, false, SDL_SCANCODE_W, SDLK_W, 0}));
  RobloxInputDispatchResult repeat = router_.HandleEvent(
      Event(platform::KeyEvent{true, true, SDL_SCANCODE_W, SDLK_W, 0}));
  RobloxInputDispatchResult up = router_.HandleEvent(
      Event(platform::KeyEvent{false, false, SDL_SCANCODE_W, SDLK_W, 0}));

  EXPECT_TRUE(down.dispatched());
  EXPECT_TRUE(repeat.dispatched());
  EXPECT_TRUE(up.dispatched());
  ASSERT_EQ(probe_.keys.size(), 3U);
  EXPECT_EQ(probe_.keys[0].scan_code, 17);
  EXPECT_EQ(probe_.keys[0].key_code, 51);
  EXPECT_FALSE(probe_.keys[0].repeat);
  EXPECT_TRUE(probe_.keys[1].repeat);
  EXPECT_FALSE(probe_.keys[2].pressed);
}

TEST_F(RobloxInputRouterTest, KeypadDivideUsesSlashUntilReleasedAfterChatOpens) {
  platform::KeyEvent key{true, false, SDL_SCANCODE_KP_DIVIDE, SDLK_KP_DIVIDE,
                         SDL_KMOD_NUM};
  ASSERT_TRUE(router_.HandleEvent(Event(key)).dispatched());
  ASSERT_TRUE(router_.BeginTextFocusSession({42, 1, ""}).ok());
  key.repeat = true;
  ASSERT_TRUE(router_.HandleEvent(Event(key)).dispatched());
  key = {false, false, SDL_SCANCODE_KP_DIVIDE, SDLK_KP_DIVIDE, SDL_KMOD_SHIFT};
  ASSERT_TRUE(router_.HandleEvent(Event(key)).dispatched());
  ASSERT_EQ(probe_.keys.size(), 3u);
  for (const KeyCall& call : probe_.keys) {
    EXPECT_EQ(call.scan_code, 53);
    EXPECT_EQ(call.key_code, 76);
  }
  EXPECT_TRUE(probe_.keys[1].repeat);
  EXPECT_FALSE(probe_.keys[2].pressed);

  key = {true, false, SDL_SCANCODE_KP_DIVIDE, SDLK_KP_DIVIDE, 0};
  ASSERT_TRUE(router_.HandleEvent(Event(key)).dispatched());
  EXPECT_EQ(probe_.keys.back().scan_code, 98);
  ASSERT_TRUE(router_.HandleEvent(Event(platform::TextInputEvent{"/"})).dispatched());
  EXPECT_EQ(router_.Snapshot().active_keys, 1u);
}

TEST_F(RobloxInputRouterTest, ModifiedKeypadDivideKeepsItsPhysicalBinding) {
  for (const auto mod : {SDL_KMOD_SHIFT, SDL_KMOD_CTRL, SDL_KMOD_ALT,
                         SDL_KMOD_GUI, SDL_KMOD_MODE}) {
    platform::KeyEvent key{true, false, SDL_SCANCODE_KP_DIVIDE, SDLK_KP_DIVIDE, mod};
    ASSERT_TRUE(router_.HandleEvent(Event(key)).dispatched());
    EXPECT_EQ(probe_.keys.back().scan_code, 98);
    EXPECT_EQ(probe_.keys.back().key_code, 154);
    key.pressed = false;
    key.modifiers = 0;
    ASSERT_TRUE(router_.HandleEvent(Event(key)).dispatched());
    EXPECT_EQ(probe_.keys.back().scan_code, 98);
  }
}

TEST_F(RobloxInputRouterTest, BothSlashKeysShareOnePressUntilTheLastRelease) {
  for (bool keypad_first : {false, true}) {
    probe_.keys.clear();
    platform::KeyEvent first{true, false, SDL_SCANCODE_SLASH, SDLK_SLASH, 0};
    platform::KeyEvent second{true, false, SDL_SCANCODE_KP_DIVIDE, SDLK_KP_DIVIDE, 0};
    if (keypad_first) std::swap(first, second);
    ASSERT_TRUE(router_.HandleEvent(Event(first)).dispatched());
    ASSERT_TRUE(router_.HandleEvent(Event(second)).status.ok());
    first.pressed = false;
    ASSERT_TRUE(router_.HandleEvent(Event(first)).status.ok());
    EXPECT_EQ(probe_.keys.size(), 1u);
    second.pressed = false;
    ASSERT_TRUE(router_.HandleEvent(Event(second)).dispatched());
    ASSERT_EQ(probe_.keys.size(), 2u);
    EXPECT_TRUE(probe_.keys.front().pressed);
    EXPECT_FALSE(probe_.keys.back().pressed);
    EXPECT_EQ(probe_.keys.back().scan_code, 53);
    EXPECT_EQ(router_.Snapshot().active_keys, 0u);
  }
}

TEST_F(RobloxInputRouterTest, FocusLossReleasesSharedSlashOnce) {
  platform::KeyEvent keypad{true, false, SDL_SCANCODE_KP_DIVIDE, SDLK_KP_DIVIDE, 0};
  platform::KeyEvent slash{true, false, SDL_SCANCODE_SLASH, SDLK_SLASH, 0};
  ASSERT_TRUE(router_.HandleEvent(Event(keypad)).dispatched());
  ASSERT_TRUE(router_.HandleEvent(Event(slash)).status.ok());
  ASSERT_TRUE(router_.HandleEvent(Event(platform::WindowFocusEvent{false})).status.ok());
  ASSERT_TRUE(router_.HandleEvent(Event(platform::WindowFocusEvent{true})).status.ok());
  keypad.pressed = slash.pressed = false;
  ASSERT_TRUE(router_.HandleEvent(Event(keypad)).status.ok());
  ASSERT_TRUE(router_.HandleEvent(Event(slash)).status.ok());
  ASSERT_EQ(probe_.keys.size(), 2u);
  EXPECT_EQ(probe_.keys.back().key_code, 76);
  EXPECT_FALSE(probe_.keys.back().pressed);
}

TEST_F(RobloxInputRouterTest, FocusLossReleasesAllPressedInputs) {
  ASSERT_TRUE(router_
                  .HandleEvent(Event(platform::MouseButtonEvent{
                      true, SDL_BUTTON_LEFT, 1, 12.0f, 34.0f}))
                  .dispatched());
  ASSERT_TRUE(router_
                  .HandleEvent(Event(
                      platform::TouchEvent{platform::TouchEvent::Action::kDown,
                                           7, 8, 0.1f, 0.2f, 0.0f, 0.0f, 1.0f}))
                  .dispatched());
  ASSERT_TRUE(router_
                  .HandleEvent(Event(platform::KeyEvent{
                      true, false, SDL_SCANCODE_SPACE, SDLK_SPACE, 0}))
                  .dispatched());

  RobloxInputDispatchResult focus =
      router_.HandleEvent(Event(platform::WindowFocusEvent{false}));
  EXPECT_EQ(focus.state, RobloxInputDispatchState::kStateUpdated);
  ASSERT_EQ(probe_.mouse_buttons.size(), 2U);
  EXPECT_FALSE(probe_.mouse_buttons.back().pressed);
  ASSERT_EQ(probe_.touches.size(), 2U);
  EXPECT_EQ(probe_.touches.back().action, 2);
  ASSERT_EQ(probe_.keys.size(), 2U);
  EXPECT_FALSE(probe_.keys.back().pressed);
  EXPECT_EQ(router_.Snapshot().active_mouse_buttons, 0U);
  EXPECT_EQ(router_.Snapshot().active_touches, 0U);
  EXPECT_EQ(router_.Snapshot().active_keys, 0U);

  const auto motion = router_.HandleEvent(
      Event(platform::MouseMotionEvent{1.0f, 2.0f, 1.0f, 1.0f, 0}));
  EXPECT_EQ(motion.state, RobloxInputDispatchState::kDispatched);
  EXPECT_TRUE(router_.Snapshot().focused);
}

TEST_F(RobloxInputRouterTest, TextFailsClosedWithoutTextboxHandle) {
  RobloxInputDispatchResult result =
      router_.HandleEvent(Event(platform::TextInputEvent{"hello"}));

  EXPECT_EQ(result.state, RobloxInputDispatchState::kIgnoredUnsupported);
  EXPECT_EQ(result.kind, RobloxInputEventKind::kText);
  EXPECT_EQ(result.status.code(), StatusCode::kUnsupported);
  EXPECT_EQ(router_.Snapshot().ignored_text_events, 1U);
  EXPECT_EQ(probe_.CallCount(), 0U);
}

TEST_F(RobloxInputRouterTest, FocusedTextSuppressesDuplicateHardwareEditKeys) {
  ASSERT_TRUE(router_.BeginTextFocusSession({42, 1, "a", false, false}).ok());
  EXPECT_TRUE(
      router_.HandleEvent(Event(platform::TextInputEvent{"b"})).dispatched());
  EXPECT_TRUE(router_
                  .HandleEvent(Event(platform::KeyEvent{
                      true, false, SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, 0}))
                  .dispatched());
  const auto key_up = router_.HandleEvent(Event(platform::KeyEvent{
      false, false, SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, 0}));
  EXPECT_EQ(key_up.state, RobloxInputDispatchState::kStateUpdated);
  EXPECT_TRUE(probe_.keys.empty());
  EXPECT_EQ(probe_.text_operations,
            (std::vector<std::string>{"sync", "pass", "sync", "pass"}));
  EXPECT_EQ(router_.Snapshot().text_events, 2u);
}

TEST_F(RobloxInputRouterTest, ReportsHostTextFocusCompletion) {
  for (const auto scancode : {SDL_SCANCODE_RETURN, SDL_SCANCODE_ESCAPE}) {
    ASSERT_TRUE(router_.BeginTextFocusSession({42, 3, "", false, false}).ok());
    EXPECT_EQ(router_.Snapshot().text_focus_generation, 3U);
    ASSERT_TRUE(router_.HandleEvent(Event(platform::KeyEvent{
        true, false, static_cast<uint32_t>(scancode), 0, 0})).status.ok());
    EXPECT_EQ(router_.Snapshot().text_focus_generation, 0U);
  }
  ASSERT_TRUE(router_.BeginTextFocusSession({43, 4, "", true, false}).ok());
  ASSERT_TRUE(router_.HandleEvent(Event(platform::KeyEvent{
      true, false, SDL_SCANCODE_RETURN, SDLK_RETURN, 0})).status.ok());
  EXPECT_EQ(router_.Snapshot().text_focus_generation, 4U);
}

TEST_F(RobloxInputRouterTest, MouseClicksKeepTextFocusUntilEngineReleasesIt) {
  RobloxTextFocusSession session{42, 1, "draft", false, false};
  session.area_x = 40;
  session.area_y = 300;
  session.area_width = 400;
  session.area_height = 30;
  ASSERT_TRUE(router_.BeginTextFocusSession(session).ok());

  for (const auto button : {SDL_BUTTON_LEFT, SDL_BUTTON_MIDDLE,
                            SDL_BUTTON_RIGHT}) {
    SCOPED_TRACE(button);
    for (const bool pressed : {true, false}) {
      ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseButtonEvent{
          pressed, static_cast<uint8_t>(button), 1, 100.0F, 310.0F}))
                      .dispatched());
      EXPECT_EQ(router_.Snapshot().text_focus_generation, 1U);
    }
  }
  EXPECT_TRUE(probe_.text_operations.empty());
  EXPECT_EQ(probe_.mouse_buttons.size(), 6U);
  EXPECT_TRUE(router_.HandleEvent(Event(platform::TextInputEvent{" next"}))
                  .dispatched());
  EXPECT_EQ(probe_.text_operations,
            (std::vector<std::string>{"sync", "pass"}));

  ASSERT_TRUE(router_.EndTextFocusSession(42, 1, false).ok());
  EXPECT_EQ(router_.Snapshot().text_focus_generation, 0U);
  EXPECT_FALSE(router_.HandleEvent(Event(platform::TextInputEvent{"late"}))
                   .dispatched());
}

TEST_F(RobloxInputRouterTest, MouseClickRespectsManualTextFocusRelease) {
  ASSERT_TRUE(router_.BeginTextFocusSession({42, 1, "draft", true, false}).ok());
  ASSERT_TRUE(router_.HandleEvent(Event(platform::MouseButtonEvent{
      true, SDL_BUTTON_LEFT, 1, 900.0F, 600.0F})).dispatched());
  EXPECT_TRUE(probe_.text_operations.empty());
  EXPECT_EQ(router_.Snapshot().text_focus_generation, 1U);
  EXPECT_TRUE(router_.HandleEvent(Event(platform::TextInputEvent{" next"}))
                  .dispatched());
}

TEST(RobloxInputRouterClipboardTest,
     CtrlVPastesWithoutForwardingTheLetterKeyToRoblox) {
  Probe probe;
  ClipboardProbe clipboard;
  clipboard.value = u8"clipboard🙂";
  RobloxInputRouter router(Sink(&probe), {}, &clipboard);
  ASSERT_TRUE(router.Activate({1280, 720, 2560, 1440}, true).ok());
  ASSERT_TRUE(router.BeginTextFocusSession({42, 1, "old", false, false}).ok());
  SDL_Event source{};
  source.type = SDL_EVENT_KEY_DOWN;
  source.key.down = true;
  source.key.scancode = SDL_SCANCODE_V;
  source.key.key = SDLK_V;
  source.key.mod = SDL_KMOD_CTRL;
  platform::PlatformEvent converted;
  auto* non_owning_window = reinterpret_cast<SDL_Window*>(0x1);
  ASSERT_TRUE(
      platform::ConvertSdlEvent(non_owning_window, source, &converted));
  const RobloxInputDispatchResult down = router.HandleEvent(converted);

  source.type = SDL_EVENT_KEY_UP;
  source.key.down = false;
  source.key.mod = SDL_KMOD_NONE;
  ASSERT_TRUE(
      platform::ConvertSdlEvent(non_owning_window, source, &converted));
  const RobloxInputDispatchResult up = router.HandleEvent(converted);

  EXPECT_TRUE(down.dispatched());
  EXPECT_EQ(down.kind, RobloxInputEventKind::kText);
  EXPECT_EQ(up.state, RobloxInputDispatchState::kStateUpdated);
  EXPECT_EQ(clipboard.read_calls, 1);
  EXPECT_TRUE(probe.keys.empty());
  EXPECT_EQ(probe.text_operations,
            (std::vector<std::string>{"sync", "pass"}));
  EXPECT_EQ(router.Snapshot().text_events, 1u);
  EXPECT_EQ(router.Snapshot().keyboard_events, 0u);
}

TEST_F(RobloxInputRouterTest,
       FocusedTextRoutesAsciiKeyPairAndCommittedTextInSdlOrder) {
  ASSERT_TRUE(router_.BeginTextFocusSession({42, 1, "", false, false}).ok());

  const RobloxInputDispatchResult down = router_.HandleEvent(
      Event(platform::KeyEvent{true, false, SDL_SCANCODE_A, SDLK_A, 0}));
  const RobloxInputDispatchResult text =
      router_.HandleEvent(Event(platform::TextInputEvent{"a"}));
  const RobloxInputDispatchResult up = router_.HandleEvent(
      Event(platform::KeyEvent{false, false, SDL_SCANCODE_A, SDLK_A, 0}));

  EXPECT_TRUE(down.dispatched());
  EXPECT_EQ(down.kind, RobloxInputEventKind::kKeyboard);
  EXPECT_TRUE(text.dispatched());
  EXPECT_EQ(text.kind, RobloxInputEventKind::kText);
  EXPECT_TRUE(up.dispatched());
  EXPECT_EQ(up.kind, RobloxInputEventKind::kKeyboard);
  ASSERT_EQ(probe_.keys.size(), 2u);
  EXPECT_TRUE(probe_.keys[0].pressed);
  EXPECT_EQ(probe_.keys[0].scan_code, 30);
  EXPECT_EQ(probe_.keys[0].key_code, 29);
  EXPECT_FALSE(probe_.keys[0].repeat);
  EXPECT_FALSE(probe_.keys[1].pressed);
  EXPECT_EQ(probe_.keys[1].scan_code, 30);
  EXPECT_EQ(probe_.keys[1].key_code, 29);
  EXPECT_FALSE(probe_.keys[1].repeat);
  EXPECT_EQ(probe_.ordered_operations,
            (std::vector<std::string>{"key-down", "sync", "pass", "key-up"}));
  const RobloxInputSnapshot snapshot = router_.Snapshot();
  EXPECT_EQ(snapshot.keyboard_events, 2u);
  EXPECT_EQ(snapshot.text_events, 1u);
  EXPECT_EQ(snapshot.ignored_text_events, 0u);
  EXPECT_EQ(snapshot.active_keys, 0u);
  EXPECT_EQ(snapshot.native_errors, 0u);
}

TEST_F(RobloxInputRouterTest, FocusedTextEditingPreeditStreamsToNative) {
  ASSERT_TRUE(router_.BeginTextFocusSession({42, 1, "", false, false}).ok());

  const RobloxInputDispatchResult result =
      router_.HandleEvent(Event(platform::TextEditingEvent{"preedit", 0, 7}));

  EXPECT_EQ(result.state, RobloxInputDispatchState::kDispatched);
  EXPECT_EQ(result.kind, RobloxInputEventKind::kText);
  EXPECT_TRUE(result.status.ok());
  EXPECT_TRUE(probe_.keys.empty());
  EXPECT_EQ(probe_.text_operations, (std::vector<std::string>{"sync", "pass"}));
  EXPECT_EQ(probe_.ordered_operations,
            (std::vector<std::string>{"sync", "pass"}));
  const RobloxInputSnapshot snapshot = router_.Snapshot();
  EXPECT_EQ(snapshot.keyboard_events, 0u);
  EXPECT_EQ(snapshot.text_events, 1u);
  EXPECT_EQ(snapshot.ignored_text_events, 0u);
  EXPECT_EQ(snapshot.active_keys, 0u);
  EXPECT_EQ(snapshot.native_errors, 0u);
}

TEST_F(RobloxInputRouterTest, WindowFocusLossReleasesFocusedTextbox) {
  ASSERT_TRUE(
      router_.BeginTextFocusSession({42, 1, "secret", false, false}).ok());
  const auto result =
      router_.HandleEvent(Event(platform::WindowFocusEvent{false}));
  EXPECT_EQ(result.state, RobloxInputDispatchState::kStateUpdated);
  EXPECT_EQ(probe_.text_operations, (std::vector<std::string>{"handle"}));
  const auto text = router_.HandleEvent(Event(platform::TextInputEvent{"x"}));
  EXPECT_EQ(text.state, RobloxInputDispatchState::kIgnoredUnsupported);
}

TEST_F(RobloxInputRouterTest, DeactivatePreventsAllLaterNativeCalls) {
  ASSERT_TRUE(router_.Deactivate().ok());
  const size_t before = probe_.CallCount();

  RobloxInputDispatchResult result = router_.HandleEvent(Event(
      platform::MouseButtonEvent{true, SDL_BUTTON_LEFT, 1, 100.0f, 100.0f}));

  EXPECT_EQ(result.state, RobloxInputDispatchState::kIgnoredInactive);
  EXPECT_EQ(probe_.CallCount(), before);
}

TEST_F(RobloxInputRouterTest,
       ConvertedSdlClickTraversesTheProductionTypedPath) {
  SDL_Event source{};
  source.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  source.button.down = true;
  source.button.button = SDL_BUTTON_LEFT;
  source.button.clicks = 1;
  source.button.x = 321.0f;
  source.button.y = 123.0f;
  platform::PlatformEvent converted;
  auto* non_owning_window = reinterpret_cast<SDL_Window*>(0x1);

  ASSERT_TRUE(platform::ConvertSdlEvent(non_owning_window, source, &converted));
  RobloxInputDispatchResult result = router_.HandleEvent(converted);

  ASSERT_TRUE(result.dispatched());
  ASSERT_EQ(probe_.mouse_buttons.size(), 1U);
  EXPECT_FLOAT_EQ(probe_.mouse_buttons[0].x, 642.0f);
  EXPECT_FLOAT_EQ(probe_.mouse_buttons[0].y, 246.0f);
  EXPECT_TRUE(probe_.mouse_buttons[0].pressed);
  EXPECT_EQ(probe_.mouse_buttons[0].button, 0);
}

TEST_F(RobloxInputRouterTest, NativeFailuresAreObservableAndCounted) {
  probe_.next_status =
      Status::Error(StatusCode::kPlatformError, "injected failure");

  RobloxInputDispatchResult result = router_.HandleEvent(
      Event(platform::MouseMotionEvent{10.0f, 20.0f, 1.0f, 2.0f, 0}));

  EXPECT_EQ(result.state, RobloxInputDispatchState::kNativeError);
  EXPECT_EQ(result.status.code(), StatusCode::kPlatformError);
  EXPECT_EQ(router_.Snapshot().native_errors, 1U);
  EXPECT_EQ(router_.Snapshot().mouse_events, 0U);
}

}  // namespace
}  // namespace runtime
}  // namespace mocktail
