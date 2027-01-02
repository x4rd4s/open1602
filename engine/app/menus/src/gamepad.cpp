// SPDX-License-Identifier: GPL-3.0-or-later
#include "gamepad.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <string>
#include <tuple>
#include <utility>

#include "o1602/ui/localization.hpp"
#include "o1602/ui/pointer_targets.hpp"

namespace o1602::app {

namespace {

using ui::KeyAction;
using ui::KeyContext;

constexpr double kDeadZone = 0.15;
/// The stick points somewhere from here on.
constexpr double kStickTilted = 0.5;
/// Two presses of the same mouse button within this time are a double click (SDL's default).
constexpr std::uint64_t kDoubleClickMs = 500;

std::size_t index(PadButton b) noexcept {
    return static_cast<std::size_t>(b);
}

bool is_dpad(PadButton b) noexcept {
    return b == PadButton::DpadUp || b == PadButton::DpadDown || b == PadButton::DpadLeft || b == PadButton::DpadRight;
}

PadDirection dpad_direction(PadButton b) noexcept {
    return b == PadButton::DpadUp     ? PadDirection::Up
           : b == PadButton::DpadDown ? PadDirection::Down
           : b == PadButton::DpadLeft ? PadDirection::Left
                                      : PadDirection::Right;
}

/// The buttons' names in pad.cfg, in the order of PadButton.
constexpr std::array<std::string_view, kPadButtons> kFileNames = {
    "a", "b", "x", "y", "back", "start", "ls", "rs", "lb", "rb", "lt", "rt", "up", "down", "left", "right"};

/// The names of the buttons (text keys) as each style prints them, in the order of PadButton.
using NameKeys = std::array<std::string_view, kPadButtons>;
constexpr NameKeys kXboxNames = {"keys.pad.a",
                                 "keys.pad.b",
                                 "keys.pad.x",
                                 "keys.pad.y",
                                 "keys.pad.back",
                                 "keys.pad.start",
                                 "keys.pad.left_stick_press",
                                 "keys.pad.right_stick_press",
                                 "keys.pad.lb",
                                 "keys.pad.rb",
                                 "keys.pad.lt",
                                 "keys.pad.rt",
                                 "keys.pad.dpad_up",
                                 "keys.pad.dpad_down",
                                 "keys.pad.dpad_left",
                                 "keys.pad.dpad_right"};
constexpr NameKeys kPlayStationNames = {
    "keys.pad.ps.cross", "keys.pad.ps.circle",  "keys.pad.ps.square", "keys.pad.ps.triangle",
    "keys.pad.ps.share", "keys.pad.ps.options", "keys.pad.l3",        "keys.pad.r3",
    "keys.pad.l1",       "keys.pad.r1",         "keys.pad.l2",        "keys.pad.r2",
    "keys.pad.dpad_up",  "keys.pad.dpad_down",  "keys.pad.dpad_left", "keys.pad.dpad_right"};
constexpr NameKeys kNintendoNames = {"keys.pad.a",
                                     "keys.pad.b",
                                     "keys.pad.x",
                                     "keys.pad.y",
                                     "keys.pad.nintendo.minus",
                                     "keys.pad.nintendo.plus",
                                     "keys.pad.left_stick_press",
                                     "keys.pad.right_stick_press",
                                     "keys.pad.nintendo.l",
                                     "keys.pad.nintendo.r",
                                     "keys.pad.nintendo.zl",
                                     "keys.pad.nintendo.zr",
                                     "keys.pad.dpad_up",
                                     "keys.pad.dpad_down",
                                     "keys.pad.dpad_left",
                                     "keys.pad.dpad_right"};
constexpr NameKeys kSteamDeckNames = {
    "keys.pad.a",         "keys.pad.b",         "keys.pad.x",         "keys.pad.y",
    "keys.pad.deck.view", "keys.pad.deck.menu", "keys.pad.l3",        "keys.pad.r3",
    "keys.pad.l1",        "keys.pad.r1",        "keys.pad.l2",        "keys.pad.r2",
    "keys.pad.dpad_up",   "keys.pad.dpad_down", "keys.pad.dpad_left", "keys.pad.dpad_right"};

/// A row's action in pad.cfg: the clicks have their own names, the keys those of keys.cfg.
std::string_view row_name(const PadBinding& b) {
    if (b.does == PadDoes::LeftClick) {
        return "left_click";
    }
    if (b.does == PadDoes::RightClick) {
        return "right_click";
    }
    return ui::KeyBindings::name(b.action);
}

bool editable(const PadBinding& b) noexcept {
    return b.does == PadDoes::LeftClick || b.does == PadDoes::RightClick || b.does == PadDoes::Key;
}

std::string_view trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) {
        return {};
    }
    return s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}

std::string chord_file_text(const PadBinding& b) {
    if (b.button == PadButton::LeftShoulder) {
        return "lb";  // LB tapped (LB held is Shift)
    }
    return (b.shift ? std::string("lb+") : std::string{}) + std::string(kFileNames[index(b.button)]);
}

}  // namespace

bool pad_assignable(PadButton button, bool shift) noexcept {
    return button == PadButton::LeftShoulder ? shift : !(shift && is_dpad(button));
}

bool pad_same_row(const PadBinding& a, const PadBinding& b) noexcept {
    return editable(a) && a.context == b.context && a.does == b.does &&
           (a.does != PadDoes::Key || a.action == b.action);
}

std::optional<PadBinding> pad_bind(std::vector<PadBinding>& bindings, const PadBinding& binding) {
    std::optional<PadBinding> taken;
    std::erase_if(bindings, [&](const PadBinding& b) {
        const bool same = b.button == binding.button && b.shift == binding.shift && b.context == binding.context;
        if (same) {
            taken = b;
        }
        return same;
    });
    bindings.push_back(binding);
    return taken;
}

void pad_unbind(std::vector<PadBinding>& bindings, const PadBinding& row) {
    std::erase_if(bindings, [&](const PadBinding& b) { return pad_same_row(b, row); });
}

std::string write_pad_changes(const std::vector<PadBinding>& bindings, const std::vector<PadBinding>& defaults) {
    // The rows of both, each once, in the order they come.
    std::vector<PadBinding> rows;
    for (const std::vector<PadBinding>* table : {&defaults, &bindings}) {
        for (const PadBinding& b : *table) {
            if (editable(b) &&
                std::none_of(rows.begin(), rows.end(), [&](const PadBinding& r) { return pad_same_row(r, b); })) {
                rows.push_back(b);
            }
        }
    }
    const auto chords = [](const std::vector<PadBinding>& table, const PadBinding& row) {
        std::vector<std::string> out;
        for (const PadBinding& b : table) {
            if (pad_same_row(b, row)) {
                out.push_back(chord_file_text(b));
            }
        }
        std::sort(out.begin(), out.end());
        return out;
    };
    std::string text;
    for (const PadBinding& row : rows) {
        const std::vector<std::string> now = chords(bindings, row);
        if (now == chords(defaults, row)) {
            continue;
        }
        text += std::string(ui::KeyBindings::context_name(row.context)) + " " + std::string(row_name(row)) + " = ";
        if (now.empty()) {
            text += "none";
        }
        for (std::size_t i = 0; i < now.size(); ++i) {
            text += (i == 0 ? "" : ", ") + now[i];
        }
        text += "\n";
    }
    return text;
}

std::vector<std::string> read_pad_text(std::string_view text, std::vector<PadBinding>& bindings) {
    std::vector<std::string> problems;
    std::vector<PadBinding> seen;  // rows the file named: their defaults are gone
    std::size_t number = 0;
    while (!text.empty()) {
        const std::size_t end = std::min(text.find('\n'), text.size());
        std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        ++number;
        line = trim(line.substr(0, std::min(line.find('#'), line.size())));
        if (line.empty()) {
            continue;
        }
        const auto fail = [&](std::string_view why) {
            problems.push_back("line " + std::to_string(number) + ": " + std::string(why) + ": " + std::string(line));
        };
        const std::size_t eq = line.find('=');
        const std::string_view left = trim(line.substr(0, std::min(eq, line.size())));
        const std::size_t space = left.find(' ');
        if (eq == std::string_view::npos || space == std::string_view::npos) {
            fail("expected \"context action = buttons\"");
            continue;
        }
        const auto context = ui::KeyBindings::context_named(left.substr(0, space));
        const std::string_view name = trim(left.substr(space + 1));
        PadBinding row;
        if (name == "left_click" || name == "right_click") {
            row.does = name == "left_click" ? PadDoes::LeftClick : PadDoes::RightClick;
        } else if (const auto action = ui::KeyBindings::action_named(name)) {
            row.action = *action;
        } else {
            fail("unknown action");
            continue;
        }
        if (!context) {
            fail("unknown context");
            continue;
        }
        row.context = *context;
        // Every button first, so that a line with a mistake changes nothing.
        std::vector<PadBinding> chords;
        std::string_view rest = trim(line.substr(eq + 1));
        bool ok = true;
        while (rest != "none" && !rest.empty()) {
            const std::size_t comma = std::min(rest.find(','), rest.size());
            std::string_view chord = trim(rest.substr(0, comma));
            rest = trim(rest.substr(std::min(comma + 1, rest.size())));
            PadBinding b = row;
            if (chord.starts_with("lb+")) {
                b.shift = true;
                chord.remove_prefix(3);
            }
            const auto found =
                static_cast<std::size_t>(std::find(kFileNames.begin(), kFileNames.end(), chord) - kFileNames.begin());
            if (found == kFileNames.size() ||
                !pad_assignable(static_cast<PadButton>(found),
                                b.shift || static_cast<PadButton>(found) == PadButton::LeftShoulder)) {
                ok = false;
                break;
            }
            b.button = static_cast<PadButton>(found);
            b.shift = b.shift || b.button == PadButton::LeftShoulder;  // "lb": LB tapped
            chords.push_back(b);
        }
        if (!ok) {
            fail("unknown or reserved button");
            continue;
        }
        if (std::none_of(seen.begin(), seen.end(), [&](const PadBinding& r) { return pad_same_row(r, row); })) {
            pad_unbind(bindings, row);
            seen.push_back(row);
        }
        for (const PadBinding& b : chords) {
            (void)pad_bind(bindings, b);
        }
    }
    return problems;
}

std::string pad_button_name(PadButton button, PadStyle style) {
    const NameKeys& keys = style == PadStyle::PlayStation ? kPlayStationNames
                           : style == PadStyle::Nintendo  ? kNintendoNames
                           : style == PadStyle::SteamDeck ? kSteamDeckNames
                                                          : kXboxNames;
    return ui::tr(keys[index(button)]);
}

std::string pad_chord_name(PadButton button, bool shift, PadStyle style) {
    if (button == PadButton::LeftShoulder) {
        return pad_button_name(button, style);  // LB tapped
    }
    return (shift ? pad_button_name(PadButton::LeftShoulder, style) + "+" : std::string{}) +
           pad_button_name(button, style);
}

const std::vector<PadBinding>& default_pad_bindings() {
    static const std::vector<PadBinding> bindings = {
        {PadButton::A, PadDoes::LeftClick},
        {PadButton::X, PadDoes::RightClick},
        {PadButton::B, PadDoes::Key, KeyAction::Cancel},
        {PadButton::Y, PadDoes::Key, KeyAction::QuickBuild},
        {PadButton::Y, PadDoes::Key, KeyAction::ModeBuild, KeyContext::General, true},
        {PadButton::LeftShoulder, PadDoes::Shift},
        // LB tapped alone: the other way round, as LB+RB.
        {PadButton::LeftShoulder, PadDoes::Key, KeyAction::RotateViewLeft, KeyContext::General, true},
        {PadButton::LeftShoulder, PadDoes::Key, KeyAction::RotateBuildingBack, KeyContext::Building, true},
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
        {PadButton::DpadUp, PadDoes::TileStep, KeyAction::Cancel, KeyContext::Building},
        {PadButton::DpadDown, PadDoes::TileStep, KeyAction::Cancel, KeyContext::Building},
        {PadButton::DpadLeft, PadDoes::TileStep, KeyAction::Cancel, KeyContext::Building},
        {PadButton::DpadRight, PadDoes::TileStep, KeyAction::Cancel, KeyContext::Building},
        {PadButton::DpadUp, PadDoes::Key, KeyAction::GoodsStatistics},
        {PadButton::DpadDown, PadDoes::Key, KeyAction::ModeMilitary},
        {PadButton::DpadLeft, PadDoes::Key, KeyAction::ShipList},
        {PadButton::DpadRight, PadDoes::Key, KeyAction::CityList},
        {PadButton::Start, PadDoes::Key, KeyAction::GameMenu},
        {PadButton::Start, PadDoes::Key, KeyAction::PadMouse, KeyContext::General, true},
        {PadButton::Back, PadDoes::Key, KeyAction::Pause},
        {PadButton::Back, PadDoes::Key, KeyAction::Help, KeyContext::General, true},
        {PadButton::LeftStick, PadDoes::Key, KeyAction::JumpToMessage},
        {PadButton::LeftStick, PadDoes::Key, KeyAction::Chat, KeyContext::General, true},
        {PadButton::RightStick, PadDoes::Key, KeyAction::CentreOnSelection},
    };
    return bindings;
}

std::optional<std::pair<std::int32_t, std::int32_t>> pad_navigate(std::int32_t x, std::int32_t y,
                                                                  PadDirection direction,
                                                                  const std::vector<ui::Rect>& targets, bool sideways) {
    const bool vertical = direction == PadDirection::Up || direction == PadDirection::Down;
    const bool forward = direction == PadDirection::Down || direction == PadDirection::Right;
    const ui::Rect from = ui::pointer_target_at(x, y, targets).value_or(ui::Rect{x, y, 1, 1});
    // Along the direction and across it: where a target starts and ends, forward counted up.
    struct Span {
        std::int64_t from;
        std::int64_t to;
    };
    const auto along = [&](const ui::Rect& r) {
        const std::int64_t a = vertical ? r.y : r.x;
        const std::int64_t b = a + (vertical ? r.h : r.w);
        return forward ? Span{a, b} : Span{-b, -a};
    };
    const auto across = [&](const ui::Rect& r) {
        const std::int64_t a = vertical ? r.x : r.y;
        return Span{a, a + (vertical ? r.w : r.h)};
    };
    const auto middle = [](const ui::Rect& r) { return ui::Rect{r.x + r.w / 2, r.y + r.h / 2, 1, 1}; };
    // In a column that stands beside the button, as a list right of a menu, or past such a column in one of
    // its rows, as the list's arrow: left and right go there. A button of the same row is no such column: a
    // grid's last row may be shorter.
    const auto level = [](const Span& a, const Span& b) {
        const std::int64_t mid = (a.from + a.to) / 2;
        const std::int64_t own = (b.from + b.to) / 2;
        return (mid >= b.from && mid < b.to) || (own >= a.from && own < a.to);
    };
    const auto in_column_beside = [&](const ui::Rect& r) {
        return (r.x >= from.x + from.w || r.x + r.w <= from.x) && std::ranges::any_of(targets, [&](const ui::Rect& t) {
                   return t.x == r.x && t.w == r.w && (t.y != from.y || t.h != from.h) && level(along(t), along(from));
               });
    };
    const auto beside_the_menu = [&](const ui::Rect& r) {
        return std::ranges::any_of(targets, [&](const ui::Rect& t) {
            const bool there = t == r || (t.x >= from.x + from.w && r.x >= t.x + t.w) ||
                               (t.x + t.w <= from.x && r.x + r.w <= t.x);  // the column, or past it
            return there && level(along(t), along(r)) && in_column_beside(t);
        });
    };
    std::optional<std::pair<std::int32_t, std::int32_t>> best;
    std::tuple<bool, std::int64_t, std::int64_t> best_rank;
    for (const ui::Rect& r : targets) {
        // A button on its row, or the row under it: from middle to middle. Not rows whose edges overlap.
        const bool nested = from.contains(r.x + r.w / 2, r.y + r.h / 2) || r.contains(x, y);
        const Span here = along(nested ? middle(from) : from);
        const Span there = along(nested ? middle(r) : r);
        const std::int64_t gap = there.from - here.to;
        // Beside rather than behind: they overlap by more than half of the smaller one.
        if (r == from || there.from + there.to <= here.from + here.to ||
            -2 * gap > std::min(there.to - there.from, here.to - here.from)) {
            continue;
        }
        const Span beside = across(from);
        const Span side = across(r);
        const std::int64_t apart = std::max(side.from - beside.to, beside.from - side.to);
        std::int64_t aside = std::max<std::int64_t>(0, apart);
        // Beside it also with edges that overlap a little, as a route's arrow and its good's icon.
        if (vertical && (apart > 0 || -4 * apart < std::min(side.to - side.from, beside.to - beside.from))) {
            if (sideways && beside_the_menu(r)) {
                continue;
            }
            aside += (here.to - here.from) / 2;  // the button right below rather than a row beside it
        }
        // A small button on this one's far half (an amount on a good's icon) comes before all around it.
        const Span whole = along(from);
        const bool on_it = from.contains(r.x + r.w / 2, r.y + r.h / 2) && 5 * gap > whole.to - whole.from;
        const std::int64_t ahead = on_it ? 0 : std::max<std::int64_t>(0, gap);
        const auto cx = r.x + r.w / 2;
        const auto cy = r.y + r.h / 2;
        // Down a list its rows count, also from a tab far beside them; left and right the row does.
        const std::tuple rank{!vertical && !level(side, beside), vertical ? 4 * ahead + aside : ahead + 2 * aside,
                              std::int64_t{std::abs(vertical ? cx - x : cy - y)}};
        if (!best || rank < best_rank) {
            best = std::pair{cx, cy};
            best_rank = rank;
        }
    }
    return best;
}

std::optional<std::pair<std::int32_t, std::int32_t>> pad_nearest(std::int32_t x, std::int32_t y,
                                                                 const std::vector<ui::Rect>& targets) {
    const auto away = [&](const ui::Rect& r) {
        const std::int64_t dx = std::max({r.x - x, 0, x - (r.x + r.w)});
        const std::int64_t dy = std::max({r.y - y, 0, y - (r.y + r.h)});
        return dx * dx + dy * dy;
    };
    const auto best = std::ranges::min_element(targets, {}, away);
    return best != targets.end() ? std::optional(std::pair{best->x + best->w / 2, best->y + best->h / 2})
                                 : std::nullopt;
}

PadTrail::Change PadTrail::enter(std::uint32_t window, Point pointer) {
    Change change;
    if (window == m_windows.back().first) {
        return change;
    }
    m_windows.back().second = pointer;
    const auto before =
        std::ranges::find(m_windows, window, [](const std::pair<std::uint32_t, Point>& w) { return w.first; });
    if (before != m_windows.end()) {
        change.back = before->second;
        m_windows.erase(before + 1, m_windows.end());
        return change;
    }
    change.opened = true;
    m_windows.emplace_back(window, pointer);
    return change;
}

std::int32_t PadWheel::step(double y, std::uint32_t delta_ms) noexcept {
    constexpr double kNotchesPerSecond = 8.0;
    if (y == 0.0) {
        m_rest = 0.0;  // let go: the next tilt starts afresh
        return 0;
    }
    m_rest -= y * kNotchesPerSecond * delta_ms / 1000.0;
    const auto notches = static_cast<std::int32_t>(std::trunc(m_rest));
    m_rest -= notches;
    return notches;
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
                                             PadPlace place) {
    std::vector<PadOutput> out;
    std::optional<PadDoes>& held = m_held[index(button)];
    if (!down && m_build_held && m_build_held->button == button) {
        if (!m_quick_build) {
            out.push_back({PadOutput::Kind::Key, false, 1, m_build_held->action});
        } else if (m_build_held_ms >= kQuickBuildHoldMs || std::hypot(m_stick[0], m_stick[1]) >= kStickTilted) {
            out.push_back({PadOutput::Kind::QuickBuildUp});
        }  // only tapped: the quick build menu stays open
        m_build_held.reset();
        m_quick_build = false;
        held.reset();
        return out;
    }
    if (!down) {
        if (m_tile_button == button) {
            m_tile_button.reset();
        }
        if (m_zoom_button == button) {
            m_zoom_rest += m_zoom_sign * std::max(0.0, kPadZoomStep - m_zoom_done);
            m_zoom_button.reset();
        }
        if (held == PadDoes::LeftClick || held == PadDoes::RightClick) {
            out.push_back({PadOutput::Kind::MouseUp, held == PadDoes::RightClick});
        } else if (held == PadDoes::Shift && --m_shift_held == 0) {
            out.push_back({PadOutput::Kind::ShiftUp});
            // Tapped alone: its own action (or, while the window of the keys waits, the tap itself).
            if (std::exchange(m_shift_tap, false) && now_ms - m_shift_since < kTapMs) {
                if (m_capture) {
                    PadOutput o{PadOutput::Kind::Captured};
                    o.button = button;
                    o.shift = true;
                    out.push_back(o);
                } else if (place == PadPlace::Window) {
                    PadOutput o{PadOutput::Kind::Tab};
                    o.direction = PadDirection::Left;
                    out.push_back(o);
                } else if (const auto tap = find(button, context, true);
                           tap && tap->shift && tap->does == PadDoes::Key) {
                    out.push_back({PadOutput::Kind::Key, false, 1, tap->action});
                }
            }
        }
        held.reset();
        return out;
    }
    if (held) {
        return out;  // pressed again without a release in between (a lost event): once is enough
    }
    m_shift_tap = false;  // another button: LB held is Shift, not a tap
    if (m_capture) {
        const std::optional<PadBinding> plain = find(button, context, false);
        if (!(plain && plain->does == PadDoes::Shift)) {
            PadOutput o{PadOutput::Kind::Captured};
            o.button = button;
            o.shift = m_shift_held > 0;
            out.push_back(o);
            return out;  // nothing held: its release does nothing
        }
    }
    // In a window the D-pad moves between the buttons as with LB held.
    const std::optional<PadBinding> b =
        find(button, context,
             m_shift_held > 0 || ((place == PadPlace::Window || place == PadPlace::Popup) && is_dpad(button)));
    if (place == PadPlace::Window && button == PadButton::RightShoulder && m_shift_held == 0 &&
        (!b || (b->does == PadDoes::Key && b->action != KeyAction::Cancel))) {
        PadOutput o{PadOutput::Kind::Tab};  // as LB tapped, unless the player clicks or goes back with it
        o.direction = PadDirection::Right;
        out.push_back(o);
        held = PadDoes::Key;
        return out;
    }
    if (!b) {
        return out;
    }
    if (place == PadPlace::Ring) {
        // The quick build menu is open: a click or its button picks, the D-pad waits.
        if (b->does == PadDoes::LeftClick ||
            (b->does == PadDoes::Key && (b->action == KeyAction::QuickBuild || b->action == KeyAction::ModeBuild))) {
            out.push_back({PadOutput::Kind::QuickBuildUp});
            held = PadDoes::Key;
            return out;
        }
        if (is_dpad(button)) {
            return out;
        }
    }
    if (place == PadPlace::Popup && b->does == PadDoes::Key && b->action == KeyAction::QuickBuild) {
        // In the pop-up it opened the quick build menu's button picks as A does.
        out.push_back({PadOutput::Kind::MouseDown});
        out.push_back({PadOutput::Kind::MouseUp});
        held = PadDoes::Key;
        return out;
    }
    if (place == PadPlace::Window && b->does == PadDoes::Key &&
        (b->action == KeyAction::ZoomIn || b->action == KeyAction::ZoomOut)) {
        PadOutput o{PadOutput::Kind::Turn};  // nothing to zoom there
        o.direction = b->action == KeyAction::ZoomIn ? PadDirection::Right : PadDirection::Left;
        out.push_back(o);
        held = PadDoes::Key;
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
                m_shift_tap = true;
                m_shift_since = now_ms;
            }
            held = PadDoes::Shift;
            break;
        case PadDoes::Key:
            held = PadDoes::Key;
            if (place != PadPlace::Window) {
                if (!m_mouse && (b->action == KeyAction::ModeBuild || b->action == KeyAction::QuickBuild)) {
                    if (!m_build_held) {
                        m_build_held = b;  // its release or frame() tells which
                        m_build_held_ms = 0;
                    }
                    break;
                }
                if (b->action == KeyAction::ZoomIn || b->action == KeyAction::ZoomOut) {
                    m_zoom_button = button;  // frame() zooms while it is held
                    m_zoom_sign = b->action == KeyAction::ZoomIn ? -1.0 : 1.0;
                    m_zoom_done = 0.0;
                    break;
                }
            }
            out.push_back({PadOutput::Kind::Key, false, 1, b->action});
            break;
        case PadDoes::Navigate: {
            PadOutput o{PadOutput::Kind::Navigate};
            o.direction = dpad_direction(button);
            out.push_back(o);
            m_tile_button = button;  // frame() steps on while it is held
            m_tile_direction = o.direction;
            m_tile_wait_ms = kStickRepeatFirstMs;
            m_tile_due = false;
            held = PadDoes::Navigate;
            break;
        }
        case PadDoes::TileStep:
            m_tile_button = button;  // frame() steps while it is held
            m_tile_direction = dpad_direction(button);
            m_tile_wait_ms = kStickRepeatFirstMs;
            m_tile_due = true;
            held = PadDoes::TileStep;
            break;
    }
    return out;
}

void GamepadMapper::stick(bool right, double x, double y) noexcept {
    const std::size_t i = right ? 2 : 0;
    m_stick[i] = x;
    m_stick[i + 1] = y;
}

std::vector<PadOutput> GamepadMapper::trigger(bool right, double value, KeyContext context, std::uint64_t now_ms,
                                              PadPlace place) {
    bool& down = m_trigger_down[right ? 1 : 0];
    // Two thresholds, so that a trigger resting near one does not flicker.
    const bool now_down = down ? value > 1.0 / 3.0 : value > 0.5;
    if (now_down == down) {
        return {};
    }
    down = now_down;
    return button(right ? PadButton::RightTrigger : PadButton::LeftTrigger, now_down, context, now_ms, place);
}

std::optional<PadDirection> GamepadMapper::stick_step(double x, double y, std::uint32_t delta_ms) noexcept {
    // Two thresholds, so that a stick near one does not flicker.
    const double tilt = std::hypot(x, y);
    if (tilt < 0.3) {
        m_stick_used = false;
        m_stick_direction.reset();
        return std::nullopt;
    }
    if (m_stick_used || (!m_stick_direction && tilt < kStickTilted)) {
        return std::nullopt;
    }
    const PadDirection direction = std::abs(x) > std::abs(y) ? (x < 0.0 ? PadDirection::Left : PadDirection::Right)
                                                             : (y < 0.0 ? PadDirection::Up : PadDirection::Down);
    if (m_stick_direction != direction) {
        m_stick_direction = direction;
        m_stick_wait_ms = kStickRepeatFirstMs;
        return direction;
    }
    if (m_stick_wait_ms > delta_ms) {
        m_stick_wait_ms -= delta_ms;
        return std::nullopt;
    }
    m_stick_wait_ms = kStickRepeatMs;
    return direction;
}

bool GamepadMapper::clicking() const noexcept {
    return std::any_of(m_held.begin(), m_held.end(), [](const std::optional<PadDoes>& h) {
        return h == PadDoes::LeftClick || h == PadDoes::RightClick;
    });
}

PadMotion GamepadMapper::frame(std::uint32_t delta_ms, std::int32_t screen_height, PadPlace place) noexcept {
    PadMotion m;
    m.zoom = std::exchange(m_zoom_rest, 0.0);
    if (m_zoom_button) {
        // After a long frame no jump: at most a step at once.
        const double notches = std::min(kPadZoomPerSecond * delta_ms / 1000.0, kPadZoomStep);
        m.zoom += m_zoom_sign * notches;
        m_zoom_done += notches;
    }
    const auto [x, y] = pad_dead_zone(m_stick[0], m_stick[1]);
    if (m_build_held) {
        m_build_held_ms += delta_ms;
        if (!m_quick_build) {
            m_quick_build = m.quick_build =
                m_build_held->action == KeyAction::QuickBuild || m_build_held_ms >= kQuickBuildHoldMs;
        }
    }
    std::optional<PadDirection> again;  // the D-pad held in a window
    if (std::exchange(m_tile_due, false)) {
        m.tile_step = m_tile_direction;
    } else if (m_tile_button) {
        if (m_tile_wait_ms > delta_ms) {
            m_tile_wait_ms -= delta_ms;
        } else {
            m_tile_wait_ms = kStickRepeatMs;
            (m_held[static_cast<std::size_t>(*m_tile_button)] == PadDoes::Navigate ? again : m.tile_step) =
                m_tile_direction;
        }
    }
    const bool stepping = !m_mouse && (place == PadPlace::Popup || place == PadPlace::Window) && !clicking();
    if (m_quick_build || !stepping) {
        m_stick_used = true;
        m_stick_direction.reset();
    }
    if (m_quick_build || place == PadPlace::Ring) {
        // The stick aims in the quick build menu; the pointer stays where the menu opened. Without
        // its button held, what it aimed at stays when the stick goes back.
        m.aiming = m_quick_build || std::hypot(x, y) >= kStickTilted;
        m.aim_x = x;
        m.aim_y = y;
        m_rest_x = 0.0;
        m_rest_y = 0.0;
        std::tie(m.scroll_x, m.scroll_y) = pad_dead_zone(m_stick[2], m_stick[3]);
        return m;
    }
    if (stepping) {
        m.step = stick_step(x, y, delta_ms);
        if (!m.step) {
            m.step = again;
        }
        m_rest_x = 0.0;
        m_rest_y = 0.0;
        std::tie(m.scroll_x, m.scroll_y) = pad_dead_zone(m_stick[2], m_stick[3]);
        return m;
    }
    if (m_mouse) {
        m.step = again;
    }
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
    m_shift_tap = false;   // gone, not tapped
    m_build_held.reset();  // gone with the controller: nothing opens, an open quick build menu stays
    m_quick_build = false;
    for (std::size_t i = 0; i < kPadButtons; ++i) {
        if (m_held[i]) {
            auto up = button(static_cast<PadButton>(i), false, KeyContext::General, 0);
            out.insert(out.end(), up.begin(), up.end());
        }
    }
    m_zoom_rest = 0.0;
    m_tile_due = false;
    m_trigger_down = {};
    m_stick = {};
    return out;
}

}  // namespace o1602::app
