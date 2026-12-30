// SPDX-License-Identifier: GPL-3.0-or-later
//
// What fingers on a touchscreen do in the game (Android): they become what the mouse does, so the
// windows, the map and the menus need nothing of their own for them.
//
//   on the map, nothing in hand:  a tap clicks, a drag moves the map
//   on the map, building:         a tap clicks, a drag draws (a road, a field)
//   on the map, held still:       let go it is a right click, moved it draws a selection rectangle;
//                                 TouchOutput::Kind::Hold tells once it is held long enough
//   on a window or the panel:     a tap clicks, a drag scrolls it; what is dragged there (a slider,
//                                 the minimap) takes the left mouse button
//   two fingers on the map:       move and zoom it
//   two fingers on a window:      the mouse wheel (its lists scroll)
//
// Needs no platform, so that the tests have it; TouchInput feeds it SDL's finger events. Places
// are in the unit the caller chooses, the same as the tolerance.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace o1602::app {

/// How far a finger may slip and still count as still, at a display scale of 1.
inline constexpr double kTouchTolerance = 10.0;

/// What a finger was put on.
enum class TouchTarget : std::uint8_t {
    Map,     ///< the map: a drag moves it
    Draw,    ///< the map with a tool in hand (or the editor's map): a drag draws with it
    Window,  ///< a part of a window, a menu or the panel that is dragged, or gives its name while held
    Scroll,  ///< the rest of them: a drag scrolls
};

/// A piece of what the mouse would do.
struct TouchOutput {
    enum class Kind : std::uint8_t {
        Move,        ///< the pointer goes to (x, y)
        LeftDown,    ///< the left button at (x, y); `clicks` 2 for the second tap of a double tap
        LeftUp,      ///< the left button let go at (x, y)
        RightClick,  ///< the right button pressed and let go at (x, y)
        PanBegin,    ///< the map is taken at (x, y)
        PanMove,     ///< the map follows by (dx, dy)
        PanEnd,      ///< the map is let go, moving on by (dx, dy) a millisecond
        Zoom,        ///< by `amount` notches of the wheel around (x, y); positive is nearer
        Wheel,       ///< the wheel by `amount` notches over (x, y); positive is up
        WheelEnd,    ///< the finger that scrolled is let go, moving on by `amount` notches a millisecond
        Hold,        ///< the finger at (x, y) counts as held from now on (to be shown and felt)
    };
    Kind kind = Kind::Move;
    double x = 0.0;
    double y = 0.0;
    double dx = 0.0;
    double dy = 0.0;
    double amount = 0.0;
    std::uint8_t clicks = 1;
};

class TouchGestures {
public:
    /// A finger held still this long on the map has another meaning than a tap.
    static constexpr std::uint64_t kHoldMs = 400;
    /// A press on a window waits this long for a second finger, which scrolls instead.
    static constexpr std::uint64_t kSecondFingerMs = 70;
    /// A press on what scrolls shows as pressed after this long; moved sooner, it scrolls.
    static constexpr std::uint64_t kPressMs = 180;
    /// The speed of a finger let go is that of its last moments.
    static constexpr std::uint64_t kSpeedMs = 80;
    /// The second tap of a double tap comes this soon after the first.
    static constexpr std::uint64_t kDoubleTapMs = 350;
    /// Notches of the wheel for two fingers twice as far apart (a zoom level, MapViewer::zoom_by).
    static constexpr double kZoomPerDoubling = 4.0;
    /// Two fingers scroll a list by a notch each time they moved this many tolerances.
    static constexpr double kWheelStep = 1.5;

    /// How far a finger may slip and still count as still.
    void set_tolerance(double tolerance) noexcept { m_tolerance = tolerance; }

    [[nodiscard]] std::vector<TouchOutput> down(std::uint64_t finger, double x, double y, TouchTarget target,
                                                std::uint64_t now_ms);
    [[nodiscard]] std::vector<TouchOutput> move(std::uint64_t finger, double x, double y, std::uint64_t now_ms);
    [[nodiscard]] std::vector<TouchOutput> up(std::uint64_t finger, double x, double y, std::uint64_t now_ms);
    /// Every frame: a press on a window that waited for a second finger begins, one on the map is held.
    [[nodiscard]] std::vector<TouchOutput> frame(std::uint64_t now_ms);
    /// The system took the fingers away (another app, a gesture of its own): nothing stays held.
    [[nodiscard]] std::vector<TouchOutput> cancel();

private:
    enum class State : std::uint8_t {
        Idle,
        Pending,  ///< one finger down, not yet known for what
        Left,     ///< it holds the left button
        Pan,      ///< it moves the map
        Two,      ///< two fingers move and zoom the map
        Wheel,    ///< two fingers scroll a window
        Scroll,   ///< one finger scrolls it
        Done,     ///< over; the fingers still down mean nothing more
    };
    struct Finger {
        std::uint64_t id = 0;
        bool down = false;
        double x = 0.0;
        double y = 0.0;
    };

    [[nodiscard]] Finger* find(std::uint64_t id) noexcept;
    [[nodiscard]] bool on_map() const noexcept { return m_target == TouchTarget::Map || m_target == TouchTarget::Draw; }
    /// Units a millisecond the first finger moved lately; nothing once it rested.
    [[nodiscard]] std::pair<double, double> speed(std::uint64_t now_ms) const noexcept;
    [[nodiscard]] bool slipped(double x, double y) const noexcept;
    /// Notches of the wheel for a way of `d`.
    [[nodiscard]] double notches(double d) const noexcept { return d / std::max(m_tolerance * kWheelStep, 1.0); }
    void press_left(std::vector<TouchOutput>& out, std::uint8_t clicks);

    struct Sample {
        double x = 0.0;
        double y = 0.0;
        std::uint64_t ms = 0;
    };
    std::array<Finger, 2> m_fingers{};
    std::vector<Sample> m_way;   ///< where the first finger was during the last kSpeedMs
    std::uint32_t m_others = 0;  ///< fingers down beyond the two
    State m_state = State::Idle;
    TouchTarget m_target = TouchTarget::Map;
    double m_tolerance = 10.0;
    double m_start_x = 0.0;  ///< where the first finger was put down
    double m_start_y = 0.0;
    std::uint64_t m_start_ms = 0;
    bool m_held = false;    ///< Hold was given: the finger is not let go or moved as a tap any more
    bool m_tapped = false;  ///< the last touch was a tap (the first of a double tap)
    double m_tap_x = 0.0;
    double m_tap_y = 0.0;
    std::uint64_t m_tap_ms = 0;
};

}  // namespace o1602::app
