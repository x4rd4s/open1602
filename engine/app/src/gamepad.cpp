// SPDX-License-Identifier: GPL-3.0-or-later
#include "gamepad.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace o1602::app {

namespace {

using ui::KeyAction;
using ui::KeyContext;

constexpr double kDeadZone = 0.15;
/// Two presses of the same mouse button within this time are a double click (SDL's default).
constexpr std::uint64_t kDoubleClickMs = 500;

std::size_t index(PadButton b) noexcept {
    return static_cast<std::size_t>(b);
}

}  // namespace

const std::vector<PadBinding>& default_pad_bindings() {
    static const std::vector<PadBinding> bindings = {
        {PadButton::A, PadDoes::LeftClick},
        {PadButton::X, PadDoes::RightClick},
        {PadButton::B, PadDoes::Key, KeyAction::Cancel},
        {PadButton::Y, PadDoes::Key, KeyAction::ModeBuild},
        {PadButton::LeftShoulder, PadDoes::Shift},
        {PadButton::RightShoulder, PadDoes::Key, KeyAction::RotateViewRight},
        {PadButton::RightShoulder, PadDoes::Key, KeyAction::RotateViewLeft, KeyContext::General, true},
        {PadButton::RightShoulder, PadDoes::Key, KeyAction::RotateBuilding, KeyContext::Building},
        {PadButton::RightShoulder, PadDoes::Key, KeyAction::RotateBuildingBack, KeyContext::Building, true},
        {PadButton::LeftTrigger, PadDoes::Key, KeyAction::ZoomOut},
        {PadButton::RightTrigger, PadDoes::Key, KeyAction::ZoomIn},
        // LB+D-pad: from button to button also in the game (the side panel); in a menu without LB.
        {PadButton::DpadUp, PadDoes::Navigate, KeyAction::Cancel, KeyContext::General, true},
        {PadButton::DpadDown, PadDoes::Navigate, KeyAction::Cancel, KeyContext::General, true},
        {PadButton::DpadLeft, PadDoes::Navigate, KeyAction::Cancel, KeyContext::General, true},
        {PadButton::DpadRight, PadDoes::Navigate, KeyAction::Cancel, KeyContext::General, true},
        {PadButton::DpadUp, PadDoes::Key, KeyAction::GoodsStatistics},
        {PadButton::DpadDown, PadDoes::Key, KeyAction::ModeMilitary},
        {PadButton::DpadLeft, PadDoes::Key, KeyAction::ShipList},
        {PadButton::DpadRight, PadDoes::Key, KeyAction::CityList},
        {PadButton::Start, PadDoes::Key, KeyAction::GameMenu},
        {PadButton::Back, PadDoes::Key, KeyAction::Pause},
        {PadButton::Back, PadDoes::Key, KeyAction::Help, KeyContext::General, true},
        {PadButton::LeftStick, PadDoes::Key, KeyAction::JumpToMessage},
        {PadButton::RightStick, PadDoes::Key, KeyAction::CentreOnSelection},
    };
    return bindings;
}

std::optional<std::pair<std::int32_t, std::int32_t>> pad_navigate(std::int32_t x, std::int32_t y,
                                                                  PadDirection direction,
                                                                  const std::vector<ui::Rect>& targets) {
    const bool vertical = direction == PadDirection::Up || direction == PadDirection::Down;
    const bool forward = direction == PadDirection::Down || direction == PadDirection::Right;
    // First within 45 degrees of the direction; only when nothing lies there, anything that way.
    for (const bool cone : {true, false}) {
        std::optional<std::pair<std::int32_t, std::int32_t>> best;
        std::int64_t best_score = 0;
        for (const ui::Rect& r : targets) {
            if (r.contains(x, y)) {
                continue;  // the one under the pointer
            }
            const std::int64_t cx = r.x + r.w / 2;
            const std::int64_t cy = r.y + r.h / 2;
            const std::int64_t along = (vertical ? cy - y : cx - x) * (forward ? 1 : -1);
            const std::int64_t aside = std::abs(vertical ? cx - x : cy - y);
            if (along <= 0 || (cone && aside > along)) {
                continue;
            }
            const std::int64_t score = along + 2 * aside;
            if (!best || score < best_score) {
                best = std::pair{static_cast<std::int32_t>(cx), static_cast<std::int32_t>(cy)};
                best_score = score;
            }
        }
        if (best) {
            return best;
        }
    }
    return std::nullopt;
}

std::pair<double, double> pad_dead_zone(double x, double y) noexcept {
    const double r = std::hypot(x, y);
    if (!(r > kDeadZone)) {  // also NaN
        return {0.0, 0.0};
    }
    const double scale = std::min(1.0, (r - kDeadZone) / (1.0 - kDeadZone)) / r;
    return {x * scale, y * scale};
}

GamepadMapper::GamepadMapper(std::vector<PadBinding> bindings) : m_bindings(std::move(bindings)) {}

std::optional<PadBinding> GamepadMapper::find(PadButton button, KeyContext context, bool shift) const {
    // With Shift and without, each in the context before the general one (a pass repeats when
    // there is no Shift or the context is the general one: harmless).
    for (const bool s : {shift, false}) {
        for (const KeyContext c : {context, KeyContext::General}) {
            for (const PadBinding& b : m_bindings) {
                if (b.button == button && b.context == c && b.shift == s) {
                    return b;
                }
            }
        }
    }
    return std::nullopt;
}

std::vector<PadOutput> GamepadMapper::button(PadButton button, bool down, KeyContext context, std::uint64_t now_ms,
                                             bool menu) {
    std::vector<PadOutput> out;
    std::optional<PadDoes>& held = m_held[index(button)];
    if (!down) {
        if (held == PadDoes::LeftClick || held == PadDoes::RightClick) {
            out.push_back({PadOutput::Kind::MouseUp, held == PadDoes::RightClick});
        } else if (held == PadDoes::Shift && --m_shift_held == 0) {
            out.push_back({PadOutput::Kind::ShiftUp});
        }
        held.reset();
        return out;
    }
    if (held) {
        return out;  // pressed again without a release in between (a lost event): once is enough
    }
    const bool dpad = button == PadButton::DpadUp || button == PadButton::DpadDown || button == PadButton::DpadLeft ||
                      button == PadButton::DpadRight;
    // In a menu the D-pad moves between the buttons as with LB held.
    const std::optional<PadBinding> b = find(button, context, m_shift_held > 0 || (menu && dpad));
    if (!b) {
        return out;
    }
    switch (b->does) {
        case PadDoes::LeftClick:
        case PadDoes::RightClick: {
            const bool right = b->does == PadDoes::RightClick;
            const bool again = m_clicks > 0 && m_last_click_right == right && now_ms - m_last_click_ms < kDoubleClickMs;
            m_clicks = again ? static_cast<std::uint8_t>(std::min(m_clicks + 1, 255)) : 1;
            m_last_click_ms = now_ms;
            m_last_click_right = right;
            out.push_back({PadOutput::Kind::MouseDown, right, m_clicks});
            held = b->does;
            break;
        }
        case PadDoes::Shift:
            if (m_shift_held++ == 0) {
                out.push_back({PadOutput::Kind::ShiftDown});
            }
            held = PadDoes::Shift;
            break;
        case PadDoes::Key:
            out.push_back({PadOutput::Kind::Key, false, 1, b->action});
            held = PadDoes::Key;
            break;
        case PadDoes::Navigate: {
            PadOutput o{PadOutput::Kind::Navigate};
            o.direction = button == PadButton::DpadUp     ? PadDirection::Up
                          : button == PadButton::DpadDown ? PadDirection::Down
                          : button == PadButton::DpadLeft ? PadDirection::Left
                                                          : PadDirection::Right;
            out.push_back(o);
            held = PadDoes::Navigate;
            break;
        }
    }
    return out;
}

void GamepadMapper::stick(bool right, double x, double y) noexcept {
    const std::size_t i = right ? 2 : 0;
    m_stick[i] = x;
    m_stick[i + 1] = y;
}

std::vector<PadOutput> GamepadMapper::trigger(bool right, double value, KeyContext context, std::uint64_t now_ms) {
    bool& down = m_trigger_down[right ? 1 : 0];
    // Two thresholds, so that a trigger resting near one does not flicker.
    const bool now_down = down ? value > 1.0 / 3.0 : value > 0.5;
    if (now_down == down) {
        return {};
    }
    down = now_down;
    return button(right ? PadButton::RightTrigger : PadButton::LeftTrigger, now_down, context, now_ms);
}

PadMotion GamepadMapper::frame(std::uint32_t delta_ms, std::int32_t screen_height) noexcept {
    PadMotion m;
    const auto [x, y] = pad_dead_zone(m_stick[0], m_stick[1]);
    // The tilt squared: slow and exact near the middle, fast at the edge.
    const double tilt = std::hypot(x, y);
    const double pixels = tilt * std::max(0, screen_height) * delta_ms / 1000.0;
    m_rest_x += x * pixels;
    m_rest_y += y * pixels;
    m.pointer_dx = static_cast<std::int32_t>(std::trunc(m_rest_x));
    m.pointer_dy = static_cast<std::int32_t>(std::trunc(m_rest_y));
    m_rest_x -= m.pointer_dx;
    m_rest_y -= m.pointer_dy;
    if (tilt == 0.0) {
        m_rest_x = 0.0;
        m_rest_y = 0.0;
    }
    std::tie(m.scroll_x, m.scroll_y) = pad_dead_zone(m_stick[2], m_stick[3]);
    return m;
}

std::vector<PadOutput> GamepadMapper::release_all() {
    std::vector<PadOutput> out;
    for (std::size_t i = 0; i < kPadButtons; ++i) {
        if (m_held[i]) {
            auto up = button(static_cast<PadButton>(i), false, KeyContext::General, 0);
            out.insert(out.end(), up.begin(), up.end());
        }
    }
    m_trigger_down = {};
    m_stick = {};
    return out;
}

}  // namespace o1602::app
