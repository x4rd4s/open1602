// SPDX-License-Identifier: GPL-3.0-or-later
// The buttons on the map for fingers (engine/app/src/touch_bar.hpp), and presses beside a button.

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../test_framework.hpp"
#include "touch_bar.hpp"

#include "o1602/ui/localization.hpp"
#include "o1602/ui/package_icons.hpp"
#include "o1602/ui/pointer_targets.hpp"

using namespace o1602;
using app::TouchBar;
using app::TouchBarModel;
using Action = TouchBar::Action;

namespace {

constexpr std::array<const ui::Font*, ui::kFontSlots> kNoFonts = {nullptr, nullptr, nullptr};

const ui::Form::Widget* button(const TouchBar& bar, Action action) {
    for (const ui::Form::Widget& w : bar.form().widgets()) {
        if (w.kind == ui::Form::Widget::Kind::Button && w.id == static_cast<ui::Form::Id>(action)) {
            return &w;
        }
    }
    return nullptr;
}

std::optional<Action> tap(TouchBar& bar, Action action) {
    const ui::Form::Widget* w = button(bar, action);
    if (w == nullptr) {
        return std::nullopt;
    }
    const auto x = static_cast<std::int32_t>((w->rect.x + w->rect.w / 2) * bar.scale());
    const auto y = static_cast<std::int32_t>((w->rect.y + w->rect.h / 2) * bar.scale());
    CHECK(bar.covers(x, y));
    (void)bar.mouse(x, y, true);
    return bar.mouse(x, y, false);
}

}  // namespace

TEST_CASE("touch bar: hidden it has no buttons and covers nothing") {
    TouchBar bar;
    TouchBarModel m;
    CHECK(bar.draw(m, 2000, 900, kNoFonts).empty());
    CHECK(!bar.covers(20, 880));
    CHECK(bar.height() == 0);
    m.shown = true;
    CHECK(!bar.draw(m, 2000, 900, kNoFonts).empty());
    CHECK(bar.covers(20, 880));
    CHECK(!bar.covers(1000, 100));
    m.shown = false;
    (void)bar.draw(m, 2000, 900, kNoFonts);
    CHECK(!bar.covers(20, 880));
}

TEST_CASE("touch bar: the buttons of the situation beside those of the game") {
    TouchBar bar;
    bar.set_scale(2.0);
    TouchBarModel m;
    m.shown = true;
    (void)bar.draw(m, 2400, 900, kNoFonts);
    CHECK(tap(bar, Action::Pause) == Action::Pause);
    CHECK(tap(bar, Action::Menu) == Action::Menu);
    CHECK(tap(bar, Action::Slower) == std::nullopt);  // already as slow as it goes
    CHECK(button(bar, Action::Attack) == nullptr);
    m.context = TouchBarModel::Context::Units;
    m.queue = true;
    (void)bar.draw(m, 2400, 900, kNoFonts);
    CHECK(tap(bar, Action::Attack) == Action::Attack);
    CHECK(tap(bar, Action::Deselect) == Action::Deselect);
    CHECK(button(bar, Action::Queue)->on);
    CHECK(button(bar, Action::Confirm) == nullptr);
    m.context = TouchBarModel::Context::Held;
    m.can_rotate = true;
    (void)bar.draw(m, 2400, 900, kNoFonts);
    CHECK(tap(bar, Action::Confirm) == Action::Confirm);
    CHECK(tap(bar, Action::Rotate) == Action::Rotate);
    CHECK(tap(bar, Action::Cancel) == Action::Cancel);
    m.can_confirm = false;
    (void)bar.draw(m, 2400, 900, kNoFonts);
    CHECK(tap(bar, Action::Confirm) == std::nullopt);
}

TEST_CASE("touch bar: on a narrow map the second group goes above the first, and nothing leaves the map") {
    TouchBar bar;
    TouchBarModel m;
    m.shown = true;
    m.context = TouchBarModel::Context::Units;
    (void)bar.draw(m, 1200, 700, kNoFonts);
    const std::int32_t one = bar.height();
    CHECK(button(bar, Action::Attack)->rect.y == button(bar, Action::Pause)->rect.y);
    (void)bar.draw(m, 400, 700, kNoFonts);
    CHECK(bar.height() == 2 * one);
    CHECK(button(bar, Action::Attack)->rect.y < button(bar, Action::Pause)->rect.y);
    for (const ui::Form::Widget& w : bar.form().widgets()) {
        CHECK(w.rect.x >= 0);
        CHECK(w.rect.x + w.rect.w <= 400);
    }
}

TEST_CASE("touch bar: a finger that goes down on one button and up after the bar changed presses none") {
    TouchBar bar;
    TouchBarModel m;
    m.shown = true;
    m.context = TouchBarModel::Context::Tools;
    (void)bar.draw(m, 1200, 700, kNoFonts);
    const ui::Rect r = button(bar, Action::Cancel)->rect;
    (void)bar.mouse(r.x + 5, r.y + 5, true);
    m.context = TouchBarModel::Context::Held;
    (void)bar.draw(m, 1200, 700, kNoFonts);
    CHECK(!bar.mouse(r.x + 5, r.y + 5, false));
}

TEST_CASE("touch bar: every button has its picture, and its name while a finger is on it") {
    ui::set_package_icons(ui::builtin_icons());
    TouchBar bar;
    TouchBarModel m;
    m.shown = true;
    m.can_rotate = true;
    using Context = TouchBarModel::Context;
    for (const bool paused : {false, true}) {
        for (const Context context : {Context::Tools, Context::Held, Context::Units}) {
            m.paused = paused;
            m.context = context;
            (void)bar.draw(m, 2000, 900, kNoFonts);
            for (const ui::Form::Widget& w : bar.form().widgets()) {
                CHECK((w.kind != ui::Form::Widget::Kind::Button || w.sprite.has_value()));
                CHECK(w.kind != ui::Form::Widget::Kind::Tooltip);
            }
        }
    }
    const ui::Rect r = button(bar, Action::Attack)->rect;
    (void)bar.mouse(r.x + 5, r.y + 5, true);
    (void)bar.draw(m, 2000, 900, kNoFonts);
    CHECK(bar.form().widgets().back().kind == ui::Form::Widget::Kind::Tooltip);
    CHECK(bar.form().widgets().back().text == ui::tr("touch.attack"));
    (void)bar.mouse(r.x + 5, r.y + 5, false);
    (void)bar.draw(m, 2000, 900, kNoFonts);
    CHECK(bar.form().widgets().back().kind != ui::Form::Widget::Kind::Tooltip);
    ui::set_package_icons({});
}

TEST_CASE("pointer targets: a press beside a button counts for the nearest, not past one switched off") {
    ui::begin_pointer_targets(0, 0);
    ui::add_pointer_target(0, 0, {100, 100, 40, 20});
    ui::add_pointer_target(0, 0, {160, 100, 40, 20});
    ui::add_pointer_block(0, 0, {100, 130, 40, 20});
    CHECK((ui::snap_to_pointer_target(110, 105, 15) == std::pair{110, 105}));  // on it
    CHECK((ui::snap_to_pointer_target(92, 110, 15) == std::pair{101, 110}));
    CHECK((ui::snap_to_pointer_target(153, 110, 15) == std::pair{161, 110}));  // the nearer of two
    CHECK((ui::snap_to_pointer_target(110, 125, 15) == std::pair{110, 118}));
    CHECK((ui::snap_to_pointer_target(110, 132, 15) == std::pair{110, 132}));  // on the one switched off
    CHECK((ui::snap_to_pointer_target(50, 110, 15) == std::pair{50, 110}));    // too far
    ui::begin_pointer_targets(0, 0);
    CHECK((ui::snap_to_pointer_target(92, 110, 15) == std::pair{92, 110}));
}

TEST_CASE("pointer targets: a form's buttons switched off and its sliders keep a press to themselves") {
    ui::Form form;
    form.button(1, ui::Rect{10, 10, 40, 20}, "On");
    form.button(2, ui::Rect{10, 34, 40, 20}, "Off", false);
    form.slider(3, ui::Rect{10, 58, 200, 20}, 1.0);
    ui::begin_pointer_targets(0, 0);
    (void)form.mouse(0, 0, false);
    CHECK((ui::snap_to_pointer_target(20, 35, 12) == std::pair{20, 35}));
    CHECK((ui::snap_to_pointer_target(20, 60, 40) == std::pair{20, 60}));  // the track, far from the knob
    CHECK((ui::snap_to_pointer_target(20, 32, 12) == std::pair{20, 28}));
    ui::begin_pointer_targets(0, 0);
}

TEST_CASE("form: with arrows the left half of a button chooses the previous value, without them the next") {
    ui::Form form;
    form.cycle_button(1, ui::Rect{0, 0, 200, 20}, "Value");
    form.cycle_button(2, ui::Rect{0, 30, 40, 20}, "Narrow");
    form.button(3, ui::Rect{0, 60, 200, 20}, "Plain");
    form.cycle_button(4, ui::Rect{0, 90, 200, 20}, "Own arrows", true, false);
    const auto click = [&form](std::int32_t x, std::int32_t y) {
        (void)form.mouse(x, y, true);
        CHECK(form.mouse(x, y, false).has_value());
        return form.clicked_with();
    };
    CHECK(click(20, 10) == ui::MouseButton::Left);
    ui::set_steppers(true);
    CHECK(click(20, 10) == ui::MouseButton::Right);
    CHECK(click(180, 10) == ui::MouseButton::Left);
    CHECK(click(5, 40) == ui::MouseButton::Left);  // no room for arrows
    CHECK(click(20, 70) == ui::MouseButton::Left);
    CHECK(click(20, 100) == ui::MouseButton::Left);
    ui::set_steppers(false);
}

TEST_CASE("pointer targets: a slider is dragged, a button is not") {
    ui::Form form;
    form.slider(1, ui::Rect{10, 10, 200, 20}, 0.5);
    form.button(2, ui::Rect{10, 40, 200, 20}, "Button");
    ui::begin_pointer_targets(0, 0);
    (void)form.mouse(0, 0, false);
    CHECK(ui::pointer_drag_at(20, 20));
    CHECK(!ui::pointer_drag_at(20, 50));
    ui::begin_pointer_targets(0, 0);
    CHECK(!ui::pointer_drag_at(20, 20));
}

TEST_CASE("form: only the field being typed in tells the phone's keyboard where it is") {
    ui::Form form;
    form.field(1, ui::Rect{0, 0, 200, 24}, "one");
    form.field(2, ui::Rect{0, 40, 200, 24}, "two");
    const auto typed = [&form] {
        std::vector<std::string> out;
        for (const ui::DrawItem& d : form.draw({})) {
            if (d.typed) {
                out.push_back(d.text);
            }
        }
        return out;
    };
    CHECK(typed().empty());
    form.set_focus(2);
    REQUIRE(typed().size() == 1);
    CHECK(typed()[0].starts_with("two"));
    ui::note_typed_text(ui::Rect{1, 2, 3, 4});
    CHECK((ui::typed_text() == ui::Rect{1, 2, 3, 4}));
    ui::forget_typed_text();
    CHECK(!ui::typed_text());
}
