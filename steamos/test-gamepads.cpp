// SPDX-License-Identifier: AGPL-3.0-or-later
#include <frontend/gamepads.hpp>
#include <cassert>
#include <cstdio>

using namespace snes2dhd;

static detail::Gamepads pads;

static std::vector<SDL_GamepadButton> pump() {
  std::vector<SDL_GamepadButton> actions;
  SDL_Event event;
  while(SDL_PollEvent(&event)) {
    auto button = pads.process(event);
    if(button != SDL_GAMEPAD_BUTTON_INVALID) actions.push_back(button);
  }
  return actions;
}

static auto trigger(SDL_Joystick* pad, SDL_GamepadAxis axis, Sint16 value) {
  assert(SDL_SetJoystickVirtualAxis(pad, axis, value));
  return pump();
}

static void check_polled_menu(SDL_Joystick* first, SDL_Joystick* second) {
  constexpr auto start = SDL_GAMEPAD_BUTTON_START, select = SDL_GAMEPAD_BUTTON_BACK;
  const auto id = SDL_GetJoystickID(first);
  auto set = [](SDL_Joystick* pad, SDL_GamepadButton button, bool held) {
    assert(SDL_SetJoystickVirtualButton(pad, button, held));
    SDL_UpdateJoysticks();
    SDL_FlushEvents(SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_EVENT_GAMEPAD_BUTTON_UP);
  };
  set(first, start, true);
  assert(!pads.poll_menu(true, 1) && pads.buttons(true) == (ButtonR | ButtonStart));
  set(second, select, true);
  assert(!pads.poll_menu(true, 2) && !pads.poll_menu(true, 1000));
  set(second, select, false);
  set(first, select, true);
  assert(!pads.poll_menu(true, 1010) && pads.buttons(true) == ButtonR);
  assert(!pads.poll_menu(false, 1700));
  assert(!pads.poll_menu(true, 1800) && !pads.poll_menu(true, 2399));
  assert(pads.poll_menu(true, 2400) == id && !pads.poll_menu(true, 4000));
  set(first, start, false);
  assert(!pads.poll_menu(true, 4010) && pads.buttons(true) == ButtonR);
  set(first, start, true);
  assert(!pads.poll_menu(true, 4020) && !pads.poll_menu(true, 5000));
  set(first, start, false);
  set(first, select, false);
  assert(!pads.poll_menu(true, 5010));
  set(first, select, true);
  assert(!pads.poll_menu(true, 5020) && pads.buttons(true) == (ButtonR | ButtonSelect));
  set(first, select, false);
  set(first, SDL_GAMEPAD_BUTTON_LEFT_STICK, true);
  assert(pads.poll_menu(true, 5100) == id && !pads.poll_menu(true, 5200));
  set(first, SDL_GAMEPAD_BUTTON_LEFT_STICK, false);
  assert(!pads.poll_menu(true, 5300));
  for(auto button : {SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST}) {
    set(first, button, true);
    assert(pads.poll_navigation(true) == button);
    assert(pads.poll_navigation(true) == SDL_GAMEPAD_BUTTON_INVALID);
    set(first, button, false);
    assert(pads.poll_navigation(true) == SDL_GAMEPAD_BUTTON_INVALID);
  }
}

int main() {
  assert(SDL_Init(SDL_INIT_GAMEPAD));
  SDL_VirtualJoystickDesc desc;
  SDL_INIT_INTERFACE(&desc);
  desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
  desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
  desc.nbuttons = 15;
  desc.name = "Built-in";
  auto builtin = SDL_AttachVirtualJoystick(&desc);
  pump();
  assert(builtin && SDL_IsGamepad(builtin));
  auto* first = SDL_OpenJoystick(builtin);
  assert(first && SDL_SetJoystickVirtualButton(first, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, true));
  pump();
  assert(pads.buttons(true) == ButtonR);
  const auto menu = std::vector{SDL_GAMEPAD_BUTTON_LEFT_STICK};
  assert(SDL_SetJoystickVirtualButton(first, SDL_GAMEPAD_BUTTON_LEFT_STICK, true));
  assert(pump() == menu);
  assert(SDL_SetJoystickVirtualButton(first, SDL_GAMEPAD_BUTTON_LEFT_STICK, false));
  assert(pump().empty());
  constexpr auto left = SDL_GAMEPAD_AXIS_LEFT_TRIGGER, right = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
  constexpr auto up = SDL_JOYSTICK_AXIS_MIN, down = SDL_JOYSTICK_AXIS_MAX;
  assert(trigger(first, left, down).empty());
  for(int cycle = 0; cycle < 2; ++cycle) {
    desc.name = "External";
    auto external = SDL_AttachVirtualJoystick(&desc);
    pump();
    auto* pad = SDL_OpenJoystick(external);
    assert(pad && pads.devices.size() == 2);
    check_polled_menu(first, pad);
    // Mirrored inputs must not close the menu or confirm a destructive action twice.
    for(auto button : {SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_SOUTH}) {
      assert(SDL_SetJoystickVirtualButton(first, button, true));
      assert(SDL_SetJoystickVirtualButton(pad, button, true));
      assert(pump() == std::vector{button});
      assert(SDL_SetJoystickVirtualButton(first, button, false));
      assert(SDL_SetJoystickVirtualButton(pad, button, false));
      assert(pump().empty());
    }
    // A trigger on each pad never counts as a pair.
    assert(trigger(pad, right, down).empty());
    assert(trigger(pad, left, down) == menu);
    assert(trigger(first, right, down).empty());
    assert(trigger(first, right, up).empty());
    assert(trigger(first, left, up).empty());
    assert(trigger(first, left, down).empty());
    assert(trigger(pad, left, -4000).empty());
    assert(trigger(pad, left, down).empty());
    assert(trigger(pad, right, up).empty());
    assert(trigger(pad, right, down).empty());
    assert(trigger(pad, right, up).empty());
    assert(trigger(pad, left, up).empty());
    assert(trigger(pad, left, down).empty());
    assert(trigger(pad, right, down) == menu);
    assert(pads.buttons(true) == ButtonR);
    assert(SDL_SetJoystickVirtualButton(pad, SDL_GAMEPAD_BUTTON_EAST, true));
    assert(SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFTY, -22000));
    auto actions = pump();
    assert(actions.size() == 2);
    assert(pads.buttons(true) == (ButtonR | ButtonA | ButtonUp));
    assert(!pads.buttons(false));
    assert(SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFTY, -15000));
    assert(pump().empty());
    assert(SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFTY, -20000));
    assert(pump().empty());
    assert(SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFTY, 0));
    assert(pump().empty());
    assert(SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFTY, 25000));
    assert(pump() == std::vector{SDL_GAMEPAD_BUTTON_DPAD_DOWN});
    assert(SDL_SetJoystickVirtualAxis(first, SDL_GAMEPAD_AXIS_LEFTY, 22000));
    assert(pump().empty());
    assert(SDL_SetJoystickVirtualAxis(first, SDL_GAMEPAD_AXIS_LEFTY, 0));
    assert(pump().empty());
    SDL_CloseJoystick(pad);
    assert(SDL_DetachVirtualJoystick(external));
    pump();
    assert(pads.devices.size() == 1 && pads.buttons(true) == ButtonR);
  }
  assert(trigger(first, right, down) == menu);
  assert(pads.buttons(true) == ButtonR);
  SDL_CloseJoystick(first);
  assert(SDL_DetachVirtualJoystick(builtin));
  pump();
  assert(pads.devices.empty() && !pads.buttons(true));
  pads.close();
  SDL_Quit();
  puts("Polled hold and navigation, L3, trigger menu, two pads, focus loss, stick thresholds, disconnect and reconnect OK");
}
