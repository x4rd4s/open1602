// SPDX-License-Identifier: GPL-3.0-or-later
//
// SDL's gamepads in the game (gamepad.hpp says what each button does): the pointer is moved with
// SDL_WarpMouseInWindow, so the platform's cursor and every hover follow it; clicks and keys are
// pushed as SDL's own mouse and key events, so the windows, the map and the menus take them as
// from the mouse and the keyboard.
#pragma once

#include <SDL3/SDL.h>
#include <cstdint>
#include <utility>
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

    /// A controller is connected, or this is a Steam Deck (handhelds' own controls are one too).
    [[nodiscard]] bool controller() const;
    /// A gamepad's event (connected, gone, a button, a stick): true when it was one.
    bool handle(const SDL_Event& event, MapInput& input, SDL_Window* window);
    /// Every frame: the pointer follows the left stick, the map the right one.
    void frame(std::uint32_t delta_ms, MapInput& input, SDL_Window* window);
    /// The controller moved the pointer last, not a mouse or a finger.
    [[nodiscard]] bool points() const noexcept { return m_points; }
    /// Scripted input (--input): a button or an axis of a virtual controller, attached at its
    /// first use; its events come as a real controller's.
    void script_button(std::int32_t button, bool down);
    void script_axis(std::int32_t axis, std::int16_t value);

private:
    void apply(const std::vector<PadOutput>& outputs, MapInput& input, SDL_Window* window);
    /// The player's buttons, and whether the window of the keys waits for one, before a button counts.
    void sync(const MapInput& input);
    [[nodiscard]] SDL_Joystick* virtual_pad();
    /// The D-pad's step, once the windows have seen the mouse where it is (their buttons now).
    void navigate(PadDirection direction, const MapInput& input, SDL_Window* window);
    /// The pointer to a place in output pixels, as the windows and the map count them.
    void warp(double x, double y, SDL_Window* window);
    /// The pointer in output pixels.
    [[nodiscard]] static std::pair<double, double> pointer(SDL_Window* window);
    /// A move where the pointer is, so that the windows tell their buttons as they are now.
    static void push_motion(SDL_Window* window);
    /// The pointer to the first button of a window that opened, back to where it was in one before.
    void follow_windows(const MapInput& input, SDL_Window* window);
    using Place = std::pair<std::int32_t, std::int32_t>;  ///< in output pixels
    /// The left button pressed at one place and let go at another, where the pointer stays: a slider's
    /// knob moves; with both the same a click (the window's next tab).
    void drag(Place from, Place to, SDL_Window* window);

    bool m_ready = false;  ///< SDL's gamepad subsystem runs
    std::vector<SDL_Gamepad*> m_pads;
    SDL_Joystick* m_virtual = nullptr;   ///< the scripted input's controller
    std::uint32_t m_navigate_event = 0;  ///< our events that carry a D-pad step or a tab's (the next one); 0: none
    GamepadMapper m_mapper;
    PadPlace m_place = PadPlace::Map;  ///< in the last frame
    PadTrail m_trail;
    std::int32_t m_first_in = 0;    ///< frames until the window that opened has told its buttons; 0: none did
    std::int32_t m_lost = 0;        ///< frames the pointer was on no button of the window
    bool m_points = false;          ///< the controller moved the pointer last, not a mouse
    bool m_pointed = false;         ///< m_points in the last frame
    bool m_menu_started = false;    ///< the first menu had its first button, or a mouse was used before
    bool m_drop_step = false;       ///< that press took over from the mouse: it only shows the first button
    std::uint64_t m_warped_ms = 0;  ///< when it did
    std::uint32_t m_revision = 0;   ///< of the player's buttons in m_mapper (MapInput::pad_revision)
};

}  // namespace o1602::app
