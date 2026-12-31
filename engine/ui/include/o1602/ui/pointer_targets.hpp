// SPDX-License-Identifier: GPL-3.0-or-later
//
// Where the clickable parts of the windows that saw the mouse's last move are, in screen pixels: a
// controller's D-pad moves the pointer from one to the next (app::GamepadInput). Forms and panels
// know their widgets only in the pixels of their own region; they add them in mouse(), and the
// mouse's place there and on the screen gives the region's place on the screen.
#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "o1602/ui/panel.hpp"

namespace o1602::ui {

/// The mouse moved to (x, y) on the screen: the targets are collected anew.
void begin_pointer_targets(std::int32_t screen_x, std::int32_t screen_y) noexcept;
/// A clickable part `rect` of a window that sees the mouse at (x, y), both in its region's pixels.
void add_pointer_target(std::int32_t x, std::int32_t y, const Rect& rect);
/// Something lies over `rect` of the screen: targets added after this with their middle there are
/// left out, until the next begin_pointer_targets().
void cover_pointer_targets(const Rect& rect) noexcept;
/// The targets since the last begin_pointer_targets(), each once.
[[nodiscard]] const std::vector<Rect>& pointer_targets() noexcept;

/// The target at (x, y): the smallest of those there (a button on a row).
[[nodiscard]] std::optional<Rect> pointer_target_at(std::int32_t x, std::int32_t y,
                                                    const std::vector<Rect>& targets) noexcept;

/// As add_pointer_target(), for a part that is no target but keeps a finger's press to itself: a
/// button that cannot be pressed now, a slider's track.
void add_pointer_block(std::int32_t x, std::int32_t y, const Rect& rect);
/// A part that is dragged (a slider): a finger moving on it does not scroll the window.
void add_pointer_drag(std::int32_t x, std::int32_t y, const Rect& rect);
[[nodiscard]] bool pointer_drag_at(std::int32_t x, std::int32_t y) noexcept;
/// Where a finger's press at (x, y) counts: there, if it is on a target or a block or none is near;
/// else the closest place of the nearest target at most `reach` pixels away.
[[nodiscard]] std::pair<std::int32_t, std::int32_t> snap_to_pointer_target(std::int32_t x, std::int32_t y,
                                                                           std::int32_t reach) noexcept;

/// Where on the screen a text being typed was drawn last, for the keyboard of a phone, which must not
/// cover it; nothing since forget_typed_text().
void note_typed_text(const Rect& rect) noexcept;
void forget_typed_text() noexcept;
[[nodiscard]] std::optional<Rect> typed_text() noexcept;

/// A tab of a window, from left to right: a target the controller's shoulder buttons click too.
struct PointerTab {
    Rect rect;
    bool selected = false;  ///< its page is shown
};
/// As add_pointer_target(), for a tab.
void add_pointer_tab(std::int32_t x, std::int32_t y, const Rect& rect, bool selected);
/// The middle of the tab after (`forward`) or before the one shown, round at the ends; nothing
/// without tabs since the last begin_pointer_targets().
[[nodiscard]] std::optional<std::pair<std::int32_t, std::int32_t>> next_pointer_tab(bool forward) noexcept;
/// The middle of the target a window opens with for the controller: the one at its top left, of its
/// tabs the one shown.
[[nodiscard]] std::optional<std::pair<std::int32_t, std::int32_t>> first_pointer_target() noexcept;

/// The target `rect` is the knob of a slider that sees the mouse at (x, y): the controller's left and
/// right drag it to `less` and `more` (its middle one step on; where it is at either end).
void add_pointer_step(std::int32_t x, std::int32_t y, const Rect& rect, std::pair<std::int32_t, std::int32_t> less,
                      std::pair<std::int32_t, std::int32_t> more);
/// Where on the screen the knob at (x, y) goes a step on; nothing if none is there.
[[nodiscard]] std::optional<std::pair<std::int32_t, std::int32_t>> pointer_step_at(std::int32_t x, std::int32_t y,
                                                                                   bool more) noexcept;

/// The text field typed in is `rect` of a window that sees the mouse at (x, y), as add_pointer_target().
void set_typing_area(std::int32_t x, std::int32_t y, const Rect& rect) noexcept;
/// Where on the screen the text field typed in was at the last mouse move that saw one: the
/// system's input methods open their list of characters there. Empty without one yet.
[[nodiscard]] Rect typing_area() noexcept;

}  // namespace o1602::ui
