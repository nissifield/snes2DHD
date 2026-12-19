// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <frontend/gamepad_input.hpp>
#include <SDL3/SDL.h>
#include <algorithm>
#include <vector>

namespace snes2dhd::detail {

inline auto read_gamepad(SDL_Gamepad* pad) -> GamepadSnapshot {
  GamepadSnapshot snap{};
  if(!pad) return snap;
  snap.south = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH);
  snap.east = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST);
  snap.west = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_WEST);
  snap.north = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_NORTH);
  snap.dpad_up = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP);
  snap.dpad_down = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
  snap.dpad_left = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
  snap.dpad_right = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
  snap.left_shoulder = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
  snap.right_shoulder = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
  snap.start = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START);
  snap.back = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK);
  snap.left_x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
  snap.left_y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
  return snap;
}

// Handheld and external pads share player one, regardless of connection order.
struct Gamepads {
  struct Device {
    SDL_Gamepad* pad;
    int x = 0, y = 0;
  };
  std::vector<Device> devices;

  void close() {
    for(auto& device : devices) SDL_CloseGamepad(device.pad);
    devices.clear();
  }

  // SDL queues ADDED for already connected devices on initialisation too.
  SDL_GamepadButton process(const SDL_Event& event) {
    if(event.type == SDL_EVENT_GAMEPAD_ADDED) {
      if(auto* pad = SDL_OpenGamepad(event.gdevice.which)) devices.push_back({pad});
    } else if(event.type == SDL_EVENT_GAMEPAD_REMOVED) {
      std::erase_if(devices, [&](Device& device) {
        if(SDL_GetGamepadID(device.pad) != event.gdevice.which) return false;
        SDL_CloseGamepad(device.pad);
        return true;
      });
    } else if(event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
      return static_cast<SDL_GamepadButton>(event.gbutton.button);
    } else if(event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
      const auto& axis = event.gaxis;
      if(axis.axis != SDL_GAMEPAD_AXIS_LEFTX && axis.axis != SDL_GAMEPAD_AXIS_LEFTY)
        return SDL_GAMEPAD_BUTTON_INVALID;
      for(auto& device : devices) {
        if(SDL_GetGamepadID(device.pad) != axis.which) continue;
        const bool vertical = axis.axis == SDL_GAMEPAD_AXIS_LEFTY;
        int& previous = vertical ? device.y : device.x;
        const int direction = (axis.value >= GamepadAxisDeadzone) - (axis.value <= -GamepadAxisDeadzone);
        if(!direction) {
          if(std::abs(int(axis.value)) < GamepadAxisDeadzone / 2) previous = 0;
          break;
        }
        if(direction == previous) break;
        previous = direction;
        if(vertical) return direction < 0 ? SDL_GAMEPAD_BUTTON_DPAD_UP : SDL_GAMEPAD_BUTTON_DPAD_DOWN;
        return direction < 0 ? SDL_GAMEPAD_BUTTON_DPAD_LEFT : SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
      }
    }
    return SDL_GAMEPAD_BUTTON_INVALID;
  }

  std::uint16_t buttons(bool focused) const {
    std::uint16_t held = 0;
    for(auto& device : devices) held |= gamepad_buttons(read_gamepad(device.pad), focused);
    return held;
  }
};

}  // namespace snes2dhd::detail
