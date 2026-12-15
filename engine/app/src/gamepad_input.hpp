// SPDX-License-Identifier: GPL-3.0-or-later
//
// SDL's gamepads in the game (gamepad.hpp says what each button does): the pointer is moved with
// SDL_WarpMouseInWindow, so the platform's cursor and every hover follow it; clicks and keys are
// pushed as SDL's own mouse and key events, so the windows, the map and the menus take them as
// from the mouse and the keyboard.
#pragma once

#include <SDL3/SDL.h>
#include <cstdint>
#include <vector>

#include "gamepad.hpp"

namespace o1602::app {

class MapInput;

class GamepadInput {
public:
    GamepadInput();
    ~GamepadInput();
    GamepadInput(const GamepadInput&) = delete;
    GamepadInput& operator=(const GamepadInput&) = delete;

    /// A gamepad's event (connected, gone, a button, a stick): true when it was one.
    bool handle(const SDL_Event& event, const MapInput& input, SDL_Window* window);
    /// Every frame: the pointer follows the left stick, the map the right one.
    void frame(std::uint32_t delta_ms, MapInput& input, SDL_Window* window);

private:
    void apply(const std::vector<PadOutput>& outputs, const MapInput& input, SDL_Window* window);

    bool m_ready = false;  ///< SDL's gamepad subsystem runs
    std::vector<SDL_Gamepad*> m_pads;
    GamepadMapper m_mapper;
};

}  // namespace o1602::app
