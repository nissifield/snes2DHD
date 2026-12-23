// SPDX-License-Identifier: AGPL-3.0-or-later
#include <frontend/gamepads.hpp>

static snes2dhd::detail::Gamepads pads;
static SDL_JoystickID active_pad;

static SDL_Gamepad* current_pad() {
  auto* pad = active_pad ? SDL_GetGamepadFromID(active_pad) : nullptr;
  if(!pad && !pads.devices.empty()) pad = pads.devices.front().pad;
  return pad;
}

extern "C" const char* pad_name() {
  auto* pad = current_pad();
  return pad ? SDL_GetGamepadName(pad) : nullptr;
}

extern "C" const char* pad_layout() {
  if(auto* pad = current_pad()) {
    switch(SDL_GetGamepadButtonLabel(pad, SDL_GAMEPAD_BUTTON_SOUTH)) {
      case SDL_GAMEPAD_BUTTON_LABEL_A: return "xbox";
      case SDL_GAMEPAD_BUTTON_LABEL_B: return "nintendo";
      case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return "ps";
      default: break;
    }
  }
  return "position";
}

// GTK owns the window. The launcher only needs SDL's controller events.
extern "C" int pad_start() {
  SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
  if(!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) return 0;
  // Discard the press that closed the game while still opening connected pads.
  SDL_Event event;
  while(SDL_PollEvent(&event)) pads.process(event);
  return 1;
}

extern "C" int pad_count() {
  return static_cast<int>(pads.devices.size());
}

extern "C" void pad_stop() {
  active_pad = 0;
  pads.close();
  SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

extern "C" int pad_vertical() {
  const auto held = pads.buttons(true);
  return !!(held & snes2dhd::ButtonDown) - !!(held & snes2dhd::ButtonUp);
}

extern "C" const char* pad_poll() {
  SDL_Event event;
  while(SDL_PollEvent(&event)) {
    const auto button = pads.process(event);
    if(button != SDL_GAMEPAD_BUTTON_INVALID)
      active_pad = event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION ? event.gaxis.which : event.gbutton.which;
    switch(button) {
      case SDL_GAMEPAD_BUTTON_DPAD_UP: return "up";
      case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return "down";
      case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return "left";
      case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "right";
      case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return "page-up";
      case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return "page-down";
      case SDL_GAMEPAD_BUTTON_WEST: return "settings";
      case SDL_GAMEPAD_BUTTON_SOUTH: return "select";
      case SDL_GAMEPAD_BUTTON_EAST: return "back";
      case SDL_GAMEPAD_BUTTON_NORTH: return "games";
      case SDL_GAMEPAD_BUTTON_START: return "start";
      case SDL_GAMEPAD_BUTTON_LEFT_STICK: return "menu";
      default: break;
    }
  }
  if(const auto id = pads.poll_menu(true, SDL_GetTicks())) {
    active_pad = id;
    return "menu";
  }
  return nullptr;
}
