// SPDX-License-Identifier: GPL-3.0-or-later
//
// The buttons on the map for fingers (Open1602): what a mouse has a key or its right button for.
// At the lower left always the game's pause, speed and menu; at the lower right what goes with the
// situation: the held building (build, rotate, drop), the build menu's tools, or the orders of the
// selected units. Where the two do not fit beside each other, the second goes above the first. Shown
// only while a finger is what plays; the bar shows a TouchBarModel and tells what was tapped.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "o1602/ui/form.hpp"

namespace o1602::app {

/// What the bar shows; the viewer fills it every frame.
struct TouchBarModel {
    enum class Context : std::uint8_t {
        None,
        Tools,  ///< the build menu, or a tool in hand
        Held,   ///< a building, a road or a demolition waits to be confirmed (BuildTool::held())
        Units,  ///< own units are selected
    };
    /// What confirming does.
    enum class Confirm : std::uint8_t { Build, Demolish, Move };
    bool shown = false;
    bool paused = false;
    std::uint32_t speed = 1;
    Context context = Context::None;
    Confirm confirm = Confirm::Build;
    bool panel_hidden = false;  ///< the side panel is put away
    bool can_confirm = true;    ///< off: nothing of what is held can be built there
    bool can_rotate = false;
    bool demolishing = false;  ///< the demolish tool is in hand
    bool picking = false;      ///< the pipette is in hand
    bool attack = false;       ///< the next tap says what to attack
    bool patrol = false;       ///< the next tap says where to patrol
    bool queue = false;        ///< orders are added to those before
};

class TouchBar {
public:
    enum class Action : std::uint8_t {
        Pause,
        Slower,
        Faster,
        Menu,
        Panel,
        Confirm,
        Rotate,
        Cancel,
        Pick,
        Demolish,
        Attack,
        Stop,
        Patrol,
        Queue,
        Deselect,
    };
    /// Design units: at a scale of the display's density a button is as high as a fingertip.
    static constexpr std::int32_t kButton = 44;
    static constexpr std::int32_t kGap = 6;

    explicit TouchBar(ui::FormStyle style = {}) : m_form(style) {}

    void set_style(const ui::FormStyle& style) { m_form.set_style(style); }
    void set_scale(double scale) { m_form.set_scale(scale); }
    [[nodiscard]] double scale() const noexcept { return m_form.scale(); }

    /// Lays the bar out in an area `width` x `height` pixels large and gives everything to draw,
    /// relative to its top left; nothing while it is not shown. The mouse meets what was laid out last.
    [[nodiscard]] std::vector<ui::DrawItem> draw(const TouchBarModel& model, std::int32_t width, std::int32_t height,
                                                 const std::array<const ui::Font*, ui::kFontSlots>& fonts);
    /// Whether (x, y), pixels in that area, lies on the bar.
    [[nodiscard]] bool covers(std::int32_t x, std::int32_t y) const noexcept;
    /// The mouse there: the button tapped, if any.
    [[nodiscard]] std::optional<Action> mouse(std::int32_t x, std::int32_t y, bool down);
    /// The height the bar takes at the bottom of the area, pixels; 0 while it is not shown.
    [[nodiscard]] std::int32_t height() const noexcept { return m_height; }
    [[nodiscard]] const ui::Form& form() const noexcept { return m_form; }

private:
    ui::Form m_form;
    std::vector<ui::Rect> m_groups;  ///< design units
    std::int32_t m_height = 0;
    std::optional<ui::Form::Id> m_pressed;  ///< the button the finger is on: its name shows
    TouchBarModel::Context m_context = TouchBarModel::Context::None;
};

}  // namespace o1602::app
