// SPDX-License-Identifier: GPL-3.0-or-later
#include "touch_bar.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "o1602/ui/localization.hpp"
#include "o1602/ui/package_icons.hpp"

namespace o1602::app {

namespace {

using Action = TouchBar::Action;
using Context = TouchBarModel::Context;
using ui::Rect;

struct Button {
    Action action = Action::Pause;
    const char* icon = "";  ///< data/icons/ui/touch_<icon>.png
    std::string name;       ///< shown while the finger is on it
    bool enabled = true;
    bool selected = false;
};

std::vector<Button> game_buttons(const TouchBarModel& m) {
    return {{Action::Pause, m.paused ? "resume" : "pause", ui::tr(m.paused ? "touch.resume" : "touch.pause"), true,
             m.paused},
            {Action::Slower, "slower", ui::tr("touch.slower"), m.speed > 1, false},
            {Action::Faster, "faster", ui::tr("touch.faster"), true, false},
            {Action::Menu, "menu", ui::tr("touch.menu"), true, false},
            {Action::Panel, "panel", ui::tr(m.panel_hidden ? "touch.panel_show" : "touch.panel_hide"), true,
             m.panel_hidden}};
}

std::vector<Button> context_buttons(const TouchBarModel& m) {
    std::vector<Button> buttons;
    switch (m.context) {
        case Context::None:
            break;
        case Context::Held: {
            const char* what = m.confirm == TouchBarModel::Confirm::Demolish ? "touch.demolish"
                               : m.confirm == TouchBarModel::Confirm::Move   ? "touch.move"
                                                                             : "touch.build";
            buttons.push_back({Action::Confirm, "confirm", ui::tr(what), m.can_confirm, false});
            if (m.can_rotate) {
                buttons.push_back({Action::Rotate, "rotate", ui::tr("touch.rotate"), true, false});
            }
            buttons.push_back({Action::Cancel, "cancel", ui::tr("touch.cancel"), true, false});
            break;
        }
        case Context::Tools:
            if (m.can_rotate) {
                buttons.push_back({Action::Rotate, "rotate", ui::tr("touch.rotate"), true, false});
            }
            buttons.push_back({Action::Pick, "pick", ui::tr("touch.pick"), true, m.picking});
            buttons.push_back({Action::Demolish, "demolish", ui::tr("touch.demolish"), true, m.demolishing});
            buttons.push_back({Action::Cancel, "cancel", ui::tr("touch.cancel"), true, false});
            break;
        case Context::Units:
            buttons = {{Action::Attack, "attack", ui::tr("touch.attack"), true, m.attack},
                       {Action::Stop, "stop", ui::tr("touch.stop"), true, false},
                       {Action::Patrol, "patrol", ui::tr("touch.patrol"), true, m.patrol},
                       {Action::Queue, "queue", ui::tr("touch.queue"), true, m.queue},
                       {Action::Deselect, "deselect", ui::tr("touch.deselect"), true, false}};
            break;
    }
    return buttons;
}

}  // namespace

std::vector<ui::DrawItem> TouchBar::draw(const TouchBarModel& model, std::int32_t width, std::int32_t height,
                                         const std::array<const ui::Font*, ui::kFontSlots>& fonts) {
    m_groups.clear();
    m_form.clear();
    m_height = 0;
    if (!model.shown) {
        m_form.forget_mouse();
        m_pressed.reset();
        return {};
    }
    if (std::exchange(m_context, model.context) != model.context) {
        m_pressed.reset();
        m_form.cancel_press();  // another button may lie under the finger now
    }
    const double s = m_form.scale();
    const auto w = static_cast<std::int32_t>(width / s);
    const auto h = static_cast<std::int32_t>(height / s);
    m_form.set_bounds(Rect{0, 0, w, h});
    const auto group_width = [](const std::vector<Button>& buttons) {
        return kGap + static_cast<std::int32_t>(buttons.size()) * (kButton + kGap);
    };
    std::optional<std::pair<Rect, std::string>> named;
    const auto lay_out = [&](const std::vector<Button>& buttons, std::int32_t x, std::int32_t y) {
        const Rect group{x, y, group_width(buttons), kButton + 2 * kGap};
        m_groups.push_back(group);
        m_form.panel(group);
        x += kGap;
        for (const Button& b : buttons) {
            const Rect at{x, y + kGap, kButton, kButton};
            const auto id = static_cast<ui::Form::Id>(b.action);
            m_form.icon_button(id, at, ui::package_icon_sprite(std::string("open1602:touch_") + b.icon), b.name,
                               b.enabled, b.selected);
            if (m_pressed == id) {
                named.emplace(at, b.name);
            }
            x += kButton + kGap;
        }
    };
    constexpr std::int32_t kRow = kButton + 3 * kGap;
    const std::vector<Button> game = game_buttons(model);
    const std::vector<Button> context = context_buttons(model);
    const std::int32_t bottom = h - kRow;
    lay_out(game, kGap, bottom);
    std::int32_t rows = 1;
    if (!context.empty()) {
        const std::int32_t wide = group_width(context);
        if (group_width(game) + wide + 3 * kGap > w) {
            rows = 2;
        }
        lay_out(context, std::max(kGap, w - wide - kGap), bottom - (rows - 1) * kRow);
    }
    m_height = static_cast<std::int32_t>(std::ceil(rows * kRow * s));
    if (named) {
        // Above the finger, which covers the picture: what the button does, before it is let go.
        m_form.tooltip(named->first, named->second);
    }
    return m_form.draw(fonts);
}

bool TouchBar::covers(std::int32_t x, std::int32_t y) const noexcept {
    const double s = m_form.scale();
    const auto dx = static_cast<std::int32_t>(std::floor(x / s));
    const auto dy = static_cast<std::int32_t>(std::floor(y / s));
    return std::ranges::any_of(m_groups, [&](const Rect& r) { return r.contains(dx, dy); });
}

std::optional<TouchBar::Action> TouchBar::mouse(std::int32_t x, std::int32_t y, bool down) {
    if (m_groups.empty()) {
        return std::nullopt;
    }
    const auto id = m_form.mouse(x, y, down);
    m_pressed = down ? m_form.hovered() : std::nullopt;
    return id ? std::optional<Action>(static_cast<Action>(*id)) : std::nullopt;
}

}  // namespace o1602::app
