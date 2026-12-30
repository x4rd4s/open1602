// SPDX-License-Identifier: GPL-3.0-or-later
//
// SDL's touchscreen in the game (touch_gestures.hpp says what the fingers do): what they mean is
// pushed as SDL's own mouse events, so the windows, the map and the menus take it as from the
// mouse. Android's back button is Escape.
#pragma once

#include <SDL3/SDL.h>
#include <cstdint>
#include <optional>
#include <vector>

#include "display_settings.hpp"
#include "touch_gestures.hpp"

namespace o1602::app {

class MapInput;

/// Whether a mouse event of this device is a finger's (TouchInput). Without the controls for fingers
/// (kTouch) SDL's own mouse for the first finger counts as any mouse.
[[nodiscard]] bool from_finger(SDL_MouseID which) noexcept;

class TouchInput {
public:
    TouchInput();

    /// A finger's event or the back button: true when it was one.
    bool handle(const SDL_Event& event, MapInput& input, SDL_Window* window);
    /// Every frame: a press that waited for a second finger begins, one held still is felt.
    void frame(MapInput& input, SDL_Window* window);
    /// A finger, not a mouse, was used last.
    [[nodiscard]] bool used() const noexcept { return m_used; }
    /// Over everything: a ring around a finger that now counts as held.
    void draw(SDL_Window* window, SDL_Renderer* renderer) const;

private:
    void apply(const std::vector<TouchOutput>& outputs, MapInput& input, SDL_Window* window);

    TouchGestures m_gestures;
    bool m_used = kHandheld;  ///< a phone starts with its buttons for fingers
    /// Where and when a finger last counted as held, window coordinates.
    struct Hold {
        double x = 0.0;
        double y = 0.0;
        std::uint64_t ms = 0;
    };
    std::optional<Hold> m_hold;
    /// What a finger let go in motion goes on moving, slower and slower, until another touches.
    struct Glide {
        TouchOutput by;  ///< PanEnd or WheelEnd, its speed as it is now
        std::uint64_t ms = 0;
    };
    std::optional<Glide> m_glide;
};

}  // namespace o1602::app
