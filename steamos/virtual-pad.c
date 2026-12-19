// SPDX-License-Identifier: AGPL-3.0-or-later
#include <SDL3/SDL.h>
SDL_Joystick* attach(void) {
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.nbuttons = 15;
    desc.naxes = 6;
    desc.name = "Test gamepad";
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    return SDL_OpenJoystick(id);
}
