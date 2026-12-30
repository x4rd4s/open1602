// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the mouse and the keys mean on the map before anything is ordered (ADR 0010): a press of
// the left button that becomes a selection rectangle, the map dragged with the right button
// (released almost in place it is a click), a group key pressed twice, the next idle unit. Needs
// no platform, so that the tests have it; MapInput acts on it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "o1602/ui/unit_selection.hpp"

namespace o1602::app {

/// The left button pressed on the map: a click, or a selection rectangle once the mouse moved
/// 5 pixels.
class LeftPress {
public:
    void press(double x, double y) {
        m_at = std::make_pair(x, y);
        m_rubber_band = false;
    }
    /// The mouse moved to (x, y) with the left button down.
    void move(double x, double y);
    /// The map moved by (dx, dy) on the screen under the button: the place pressed goes along.
    void shift(double dx, double dy) {
        if (m_at) {
            m_at->first += dx;
            m_at->second += dy;
        }
    }
    void reset() {
        m_at.reset();
        m_rubber_band = false;
    }
    /// Where the press began (screen); nothing if the left button was not pressed on the map.
    [[nodiscard]] const std::optional<std::pair<double, double>>& at() const noexcept { return m_at; }
    /// The press became a selection rectangle.
    [[nodiscard]] bool rubber_band() const noexcept { return m_rubber_band; }

private:
    std::optional<std::pair<double, double>> m_at;
    bool m_rubber_band = false;
};

/// The right (or middle) button drags the map once the mouse is `tolerance` pixels away from where
/// it was pressed; until then the map stays, and released it is a click.
class MapDrag {
public:
    /// How far a hand may slip during a right click, in pixels at a display scale of 1.
    static constexpr double kClickTolerance = 8.0;

    void press(double tolerance) {
        m_dragging = true;
        m_moved = false;
        m_tolerance = tolerance;
        m_dx = 0.0;
        m_dy = 0.0;
        m_held = 0;
    }
    /// The mouse moved by (dx, dy); true while the map follows it.
    bool move(double dx, double dy);
    /// The button went up: true if that was a click. A release without a press on the map (it went
    /// down on the panel, where the minimap already gave its order) is none, so that it does not
    /// send the selection to the tile under the mouse as well.
    bool release() {
        const bool click = m_dragging && !m_moved;
        m_dragging = false;
        return click;
    }
    /// The button is down on the map, whether or not the map follows yet.
    [[nodiscard]] bool dragging() const noexcept { return m_dragging; }
    /// Every frame while pressed: true once the button has been held `hold_ms` without moving the
    /// map (the quick build menu opens). It is no drag from then on: no scrolling, no click.
    bool held(std::uint32_t delta_ms, std::uint32_t hold_ms) noexcept;

private:
    bool m_dragging = false;
    bool m_moved = false;  ///< the mouse left the tolerance: a drag until the button goes up
    double m_tolerance = 0.0;
    double m_dx = 0.0;  ///< how far the mouse is from where the button was pressed
    double m_dy = 0.0;
    std::uint32_t m_held = 0;  ///< milliseconds held
};

/// Which way the map scrolls with the mouse at (x, y) on a screen of `width` x `height` pixels:
/// -1, 0 or 1 on each axis, towards the edges the mouse is within `margin` pixels of (both in a
/// corner).
struct EdgeScroll {
    int dx = 0;
    int dy = 0;
    friend bool operator==(const EdgeScroll&, const EdgeScroll&) = default;
};
[[nodiscard]] EdgeScroll edge_scroll_at(double x, double y, std::int32_t width, std::int32_t height,
                                        double margin) noexcept;

/// How strongly the map scrolls for a finger at `at` between the edges `low` and `high` of one axis:
/// 0 further than `margin` from both, else growing to -1 at the low and 1 at the high edge.
[[nodiscard]] double finger_pull(double at, double low, double high, double margin) noexcept;

/// A group key pressed twice within kTwiceMs goes to the group.
class GroupKey {
public:
    static constexpr std::uint64_t kTwiceMs = 500;
    /// The key of `group` was pressed at `now_ms`: true if it was the same group's key just before.
    bool press(std::size_t group, std::uint64_t now_ms);
    void reset() noexcept { m_last = kNone; }

private:
    static constexpr std::size_t kNone = 0xFF;
    std::size_t m_last = kNone;  ///< the group key pressed last
    std::uint64_t m_last_ms = 0;
};

/// The next of `idle` after the single unit selected (`selected`), the first if none of them is
/// selected; nothing if `idle` is empty.
[[nodiscard]] std::optional<std::size_t> next_idle(const std::vector<ui::UnitRef>& idle,
                                                   std::optional<ui::UnitRef> selected);

/// The entry of `items` after `current` (round), the first if `current` is not among them;
/// nothing if `items` is empty. The position in `items` (the next city: indices of World::cities()).
[[nodiscard]] std::optional<std::size_t> next_in_cycle(const std::vector<std::size_t>& items,
                                                       std::optional<std::size_t> current);

}  // namespace o1602::app
