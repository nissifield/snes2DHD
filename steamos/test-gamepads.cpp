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
  for(int cycle = 0; cycle < 2; ++cycle) {
    desc.name = "External";
    auto external = SDL_AttachVirtualJoystick(&desc);
    pump();
    auto* pad = SDL_OpenJoystick(external);
    assert(pad && pads.devices.size() == 2);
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
    SDL_CloseJoystick(pad);
    assert(SDL_DetachVirtualJoystick(external));
    pump();
    assert(pads.devices.size() == 1 && pads.buttons(true) == ButtonR);
  }
  SDL_CloseJoystick(first);
  assert(SDL_DetachVirtualJoystick(builtin));
  pump();
  assert(pads.devices.empty() && !pads.buttons(true));
  pads.close();
  SDL_Quit();
  puts("Two pads, focus loss, stick thresholds, disconnect and reconnect OK");
}
