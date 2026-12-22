// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <frontend/gamepad_input.hpp>
#include <SDL3/SDL.h>
#include <algorithm>
#include <bitset>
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
    int left_trigger = 0, right_trigger = 0;
    bool menu_latched = false;
    std::bitset<SDL_GAMEPAD_BUTTON_COUNT> pressed{};
  };
  std::vector<Device> devices;

  void close() {
    for(auto& device : devices) SDL_CloseGamepad(device.pad);
    devices.clear();
  }

  // A handheld and its Steam Input mirror can report the same press twice.
  bool action_held(SDL_GamepadButton button) const {
    return std::any_of(devices.begin(), devices.end(), [&](const Device& device) {
      return device.pressed[button] || (button == SDL_GAMEPAD_BUTTON_LEFT_STICK && device.menu_latched)
          || (button == SDL_GAMEPAD_BUTTON_DPAD_UP && device.y < 0)
          || (button == SDL_GAMEPAD_BUTTON_DPAD_DOWN && device.y > 0)
          || (button == SDL_GAMEPAD_BUTTON_DPAD_LEFT && device.x < 0)
          || (button == SDL_GAMEPAD_BUTTON_DPAD_RIGHT && device.x > 0);
    });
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
    } else if(event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
      if(event.gbutton.button >= SDL_GAMEPAD_BUTTON_COUNT) return SDL_GAMEPAD_BUTTON_INVALID;
      const auto button = static_cast<SDL_GamepadButton>(event.gbutton.button);
      for(auto& device : devices) {
        if(SDL_GetGamepadID(device.pad) != event.gbutton.which) continue;
        const bool fire = event.gbutton.down && !action_held(button);
        device.pressed[button] = event.gbutton.down;
        if(fire) return button;
        break;
      }
    } else if(event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
      const auto& axis = event.gaxis;
      for(auto& device : devices) {
        if(SDL_GetGamepadID(device.pad) != axis.which) continue;
        if(axis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
          auto& trigger = axis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? device.left_trigger : device.right_trigger;
          trigger = axis.value;
          // Both triggers must return near rest before another squeeze can toggle the menu.
          if(device.left_trigger < GamepadAxisDeadzone / 2 && device.right_trigger < GamepadAxisDeadzone / 2)
            device.menu_latched = false;
          if(!device.menu_latched && device.left_trigger >= GamepadAxisDeadzone &&
              device.right_trigger >= GamepadAxisDeadzone) {
            const bool fire = !action_held(SDL_GAMEPAD_BUTTON_LEFT_STICK);
            device.menu_latched = true;
            if(fire) return SDL_GAMEPAD_BUTTON_LEFT_STICK;
          }
          break;
        }
        if(axis.axis != SDL_GAMEPAD_AXIS_LEFTX && axis.axis != SDL_GAMEPAD_AXIS_LEFTY) break;
        const bool vertical = axis.axis == SDL_GAMEPAD_AXIS_LEFTY;
        int& previous = vertical ? device.y : device.x;
        const int direction = (axis.value >= GamepadAxisDeadzone) - (axis.value <= -GamepadAxisDeadzone);
        if(!direction) {
          if(std::abs(int(axis.value)) < GamepadAxisDeadzone / 2) previous = 0;
          break;
        }
        if(direction == previous) break;
        const auto button = vertical
            ? (direction < 0 ? SDL_GAMEPAD_BUTTON_DPAD_UP : SDL_GAMEPAD_BUTTON_DPAD_DOWN)
            : (direction < 0 ? SDL_GAMEPAD_BUTTON_DPAD_LEFT : SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
        const bool fire = !action_held(button);
        previous = direction;
        if(fire) return button;
        break;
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
