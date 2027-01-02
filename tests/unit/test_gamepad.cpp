// SPDX-License-Identifier: GPL-3.0-or-later
// What a gamepad's buttons and sticks do in the game (engine/app/menus/src/gamepad.hpp).

#include <cmath>
#include <string>
#include <vector>

#include "../test_framework.hpp"
#include "gamepad.hpp"

#include "o1602/ui/form.hpp"
#include "o1602/ui/localization.hpp"
#include "o1602/ui/pointer_targets.hpp"

using namespace o1602;
using app::PadButton;
using app::PadDirection;
using app::PadOutput;
using ui::KeyAction;
using ui::KeyContext;

TEST_CASE("gamepad: A holds the left mouse button, X the right one, as long as they are held") {
    app::GamepadMapper pad;
    auto out = pad.button(PadButton::A, true, KeyContext::General, 1000);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::MouseDown);
    CHECK(!out[0].right);
    CHECK(out[0].clicks == 1);
    CHECK(pad.button(PadButton::A, true, KeyContext::General, 1010).empty());  // no second press without a release
    out = pad.button(PadButton::A, false, KeyContext::Building, 1100);         // the context changed: still let go
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::MouseUp);

    out = pad.button(PadButton::X, true, KeyContext::Units, 5000);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::MouseDown);
    CHECK(out[0].right);
    out = pad.button(PadButton::X, false, KeyContext::Units, 5100);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::MouseUp);
    CHECK(out[0].right);
}

TEST_CASE("gamepad: A twice quickly is a double click, slowly two clicks") {
    app::GamepadMapper pad;
    (void)pad.button(PadButton::A, true, KeyContext::General, 1000);
    (void)pad.button(PadButton::A, false, KeyContext::General, 1050);
    auto out = pad.button(PadButton::A, true, KeyContext::General, 1300);
    REQUIRE(out.size() == 1);
    CHECK(out[0].clicks == 2);
    (void)pad.button(PadButton::A, false, KeyContext::General, 1350);
    out = pad.button(PadButton::A, true, KeyContext::General, 3000);
    CHECK(out[0].clicks == 1);
    (void)pad.button(PadButton::A, false, KeyContext::General, 3050);
    out = pad.button(PadButton::X, true, KeyContext::General, 3100);  // another button: a new click
    CHECK(out[0].clicks == 1);
}

TEST_CASE("gamepad: the right shoulder turns the view, while building the building; LB turns the other way") {
    app::GamepadMapper pad;
    const auto key = [&](PadButton b, KeyContext c) {
        auto out = pad.button(b, true, c, 0);
        const auto up = pad.button(b, false, c, 0);  // the build menu's button answers its release
        out.insert(out.end(), up.begin(), up.end());
        REQUIRE(out.size() == 1);
        CHECK(out[0].kind == PadOutput::Kind::Key);
        return out[0].action;
    };
    CHECK(key(PadButton::RightShoulder, KeyContext::General) == KeyAction::RotateViewRight);
    CHECK(key(PadButton::RightShoulder, KeyContext::Units) == KeyAction::RotateViewRight);
    CHECK(key(PadButton::RightShoulder, KeyContext::Building) == KeyAction::RotateBuilding);
    CHECK(key(PadButton::B, KeyContext::Building) == KeyAction::Cancel);

    auto out = pad.button(PadButton::LeftShoulder, true, KeyContext::Building, 0);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::ShiftDown);
    CHECK(key(PadButton::RightShoulder, KeyContext::Building) == KeyAction::RotateBuildingBack);
    CHECK(key(PadButton::RightShoulder, KeyContext::General) == KeyAction::RotateViewLeft);
    CHECK(key(PadButton::Back, KeyContext::General) == KeyAction::Help);
    CHECK(key(PadButton::Y, KeyContext::General) == KeyAction::ModeBuild);
    CHECK(key(PadButton::B, KeyContext::General) == KeyAction::Cancel);  // no Shift binding: the plain one
    out = pad.button(PadButton::LeftShoulder, false, KeyContext::General, 0);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::ShiftUp);
    CHECK(key(PadButton::Back, KeyContext::General) == KeyAction::Pause);
}

TEST_CASE("gamepad: a trigger is a button pulled past half and let go below a third") {
    app::GamepadMapper pad;
    CHECK(pad.trigger(true, 0.4, KeyContext::General, 0).empty());
    auto out = pad.trigger(true, 0.6, KeyContext::General, 0, app::PadPlace::Window);
    REQUIRE(out.size() == 1);
    CHECK(out[0].direction == PadDirection::Right);
    CHECK(pad.trigger(true, 0.4, KeyContext::General, 0).empty());  // still held
    CHECK(pad.trigger(true, 0.2, KeyContext::General, 0).empty());  // let go: a key needs no release
    out = pad.trigger(true, 0.9, KeyContext::General, 0, app::PadPlace::Window);
    REQUIRE(out.size() == 1);
    out = pad.trigger(false, 1.0, KeyContext::General, 0, app::PadPlace::Window);
    REQUIRE(out.size() == 1);
    CHECK(out[0].direction == PadDirection::Left);
}

TEST_CASE("gamepad: the dead zone, the pointer's speed and the fraction kept") {
    CHECK(app::pad_dead_zone(0.1, 0.1).first == 0.0);
    CHECK(app::pad_dead_zone(0.1, 0.1).second == 0.0);
    CHECK(app::pad_dead_zone(std::nan(""), 0.0).first == 0.0);
    const auto [x, y] = app::pad_dead_zone(1.0, 0.0);
    CHECK(x == 1.0);
    CHECK(y == 0.0);

    app::GamepadMapper pad;
    pad.stick(false, 1.0, 0.0);
    // Full tilt: the screen's height (720) in a second, 12 pixels in a frame of 1/60 s.
    app::PadMotion m = pad.frame(1000 / 60, 720);
    CHECK(m.pointer_dx == 11);  // 16 ms: 11.52 px, the rest kept
    m = pad.frame(1000 / 60, 720);
    CHECK(m.pointer_dx == 12);  // 11.52 + 0.52
    CHECK(m.pointer_dy == 0);

    // A slight tilt moves slowly, by the kept fractions.
    pad.stick(false, 0.0, -0.3);
    std::int32_t moved = 0;
    for (int i = 0; i < 60; ++i) {
        moved += pad.frame(1000 / 60, 720).pointer_dy;
    }
    CHECK(moved < -20);
    CHECK(moved > -60);

    pad.stick(true, 0.0, 1.0);
    m = pad.frame(16, 720);
    CHECK(m.scroll_y == 1.0);
    CHECK(m.scroll_x == 0.0);
}

TEST_CASE("gamepad: a controller gone lets go of everything it held") {
    app::GamepadMapper pad;
    (void)pad.button(PadButton::A, true, KeyContext::General, 0);
    (void)pad.button(PadButton::LeftShoulder, true, KeyContext::General, 0);
    (void)pad.button(PadButton::Y, true, KeyContext::General, 0);
    pad.stick(false, 1.0, 1.0);
    const auto out = pad.release_all();
    REQUIRE(out.size() == 2);
    CHECK(out[0].kind == PadOutput::Kind::MouseUp);
    CHECK(out[1].kind == PadOutput::Kind::ShiftUp);
    const app::PadMotion m = pad.frame(100, 720);
    CHECK(m.pointer_dx == 0);
    CHECK(m.pointer_dy == 0);
}

TEST_CASE("gamepad: the D-pad moves between buttons in a menu, with LB also in the game") {
    app::GamepadMapper pad;
    auto out = pad.button(PadButton::DpadDown, true, KeyContext::General, 0, app::PadPlace::Window);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::Navigate);
    CHECK(out[0].direction == app::PadDirection::Down);
    (void)pad.button(PadButton::DpadDown, false, KeyContext::General, 0, app::PadPlace::Window);
    out = pad.button(PadButton::DpadDown, true, KeyContext::General, 0);  // the game: a window's key
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::Key);
    CHECK(out[0].action == KeyAction::ModeMilitary);
    (void)pad.button(PadButton::DpadDown, false, KeyContext::General, 0);
    (void)pad.button(PadButton::LeftShoulder, true, KeyContext::General, 0);
    out = pad.button(PadButton::DpadLeft, true, KeyContext::Units, 0);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::Navigate);
    CHECK(out[0].direction == app::PadDirection::Left);
}

TEST_CASE("gamepad: a number on an icon is a stop before the buttons beside it") {
    // A ware of the trade route: its icon with the amount at the foot, the slider and the next ware.
    const std::vector<ui::Rect> ware{{30, 100, 48, 48}, {32, 131, 24, 13}, {80, 110, 12, 50}, {30, 176, 48, 48}};
    CHECK((app::pad_navigate(54, 124, PadDirection::Down, ware) == std::pair{44, 137}));
    CHECK((app::pad_navigate(44, 137, PadDirection::Up, ware) == std::pair{54, 124}));
    CHECK((app::pad_navigate(44, 137, PadDirection::Down, ware) == std::pair{54, 200}));
}

TEST_CASE("gamepad: the D-pad takes the pointer to the nearest button that way") {
    // Three buttons in a column, one beside the middle one.
    const std::vector<ui::Rect> buttons{
        {100, 100, 200, 40}, {100, 160, 200, 40}, {100, 220, 200, 40}, {400, 160, 100, 40}};
    // The pointer on the middle button.
    CHECK((app::pad_navigate(200, 180, PadDirection::Down, buttons) == std::pair{200, 240}));
    CHECK((app::pad_navigate(200, 180, PadDirection::Up, buttons) == std::pair{200, 120}));
    CHECK((app::pad_navigate(200, 180, PadDirection::Right, buttons) == std::pair{450, 180}));
    CHECK(!app::pad_navigate(200, 180, PadDirection::Left, buttons));
    // From the one beside, left goes to the nearest in its row rather than one above or below.
    CHECK((app::pad_navigate(450, 180, PadDirection::Left, buttons) == std::pair{200, 180}));
    CHECK(!app::pad_navigate(0, 0, PadDirection::Up, buttons));
    CHECK(!app::pad_navigate(0, 0, PadDirection::Down, {}));
}

TEST_CASE("gamepad: up a stop's goods goes to the good above, not to the arrow whose edge overlaps it") {
    // Two rows of a stop's page: arrow, icon with its amount, slider.
    std::vector<ui::Rect> rows;
    for (const std::int32_t y : {0, 76}) {
        rows.insert(rows.end(), {{7, 13 + y, 40, 50}, {45, 11 + y, 48, 48}, {47, 44 + y, 24, 13}, {99, y, 30, 66}});
    }
    CHECK((app::pad_navigate(69, 111, PadDirection::Up, rows) == std::pair{69, 35}));
    CHECK((app::pad_navigate(27, 114, PadDirection::Up, rows) == std::pair{27, 38}));  // arrow to arrow
}

TEST_CASE("pointer targets: the text field typed in tells the system's input method its place") {
    ui::Form form;
    form.set_scale(2.0);
    form.field(1, ui::Rect{10, 20, 30, 10}, "a");
    form.field(2, ui::Rect{10, 40, 30, 10}, "b");
    form.set_focus(2);
    ui::begin_pointer_targets(310, 205);
    (void)form.mouse(10, 5, false);
    CHECK((ui::typing_area() == ui::Rect{321, 281, 60, 20}));
}

TEST_CASE("gamepad: a form's buttons as targets on the screen, from the mouse's place in its region") {
    ui::Form form;
    form.set_scale(2.0);
    form.button(1, ui::Rect{10, 20, 30, 10}, "OK");
    form.button(2, ui::Rect{50, 20, 30, 10}, "Off", false);  // disabled: no target
    form.label(ui::Rect{0, 0, 100, 10}, "Title");            // no id: no target
    // The form's region starts at (300, 200) on the screen; the mouse is at (310, 205) there.
    ui::begin_pointer_targets(310, 205);
    (void)form.mouse(10, 5, false);
    (void)form.mouse(10, 5, false);  // seen twice: once in the list
    REQUIRE(ui::pointer_targets().size() == 1);
    CHECK((ui::pointer_targets()[0] == ui::Rect{321, 241, 60, 20}));  // where it is drawn
    ui::begin_pointer_targets(0, 0);
    CHECK(ui::pointer_targets().empty());
    ui::cover_pointer_targets({0, 0, 100, 100});  // the keyboard on the screen, over a window's buttons
    ui::add_pointer_target(0, 0, {10, 10, 40, 20});
    ui::add_pointer_target(0, 0, {90, 10, 40, 20});
    CHECK((ui::pointer_targets() == std::vector<ui::Rect>{{90, 10, 40, 20}}));
    ui::begin_pointer_targets(0, 0);
}

TEST_CASE("gamepad: the D-pad keeps to its direction before it takes a button further aside") {
    // Right of the pointer at (100, 100): one a little to the right but far down, one far right in the row.
    const std::vector<ui::Rect> buttons{{110, 290, 20, 20}, {490, 90, 20, 20}};
    CHECK((app::pad_navigate(100, 100, app::PadDirection::Right, buttons) == std::pair{500, 100}));
    // Only the one far aside: taken when nothing lies within 45 degrees.
    CHECK((app::pad_navigate(100, 100, app::PadDirection::Right, {buttons[0]}) == std::pair{120, 300}));
}

TEST_CASE("gamepad: down a list its rows come one by one, also from a tab beside them") {
    // Tabs at the left, the settings' buttons at the right, "OK" right below the tabs.
    const std::vector<ui::Rect> settings{{20, 20, 80, 24},   {110, 20, 80, 24},   {500, 60, 160, 24},
                                         {500, 90, 160, 24}, {500, 120, 160, 24}, {20, 400, 80, 24}};
    CHECK((app::pad_navigate(60, 32, PadDirection::Down, settings) == std::pair{580, 72}));
    CHECK((app::pad_navigate(580, 72, PadDirection::Down, settings) == std::pair{580, 102}));
    CHECK((app::pad_navigate(580, 132, PadDirection::Down, settings) == std::pair{60, 412}));
    CHECK((app::pad_navigate(580, 72, PadDirection::Up, settings) == std::pair{150, 32}));
    CHECK((app::pad_navigate(60, 32, PadDirection::Right, settings) == std::pair{150, 32}));
    // A button on a row of its own rect: reached from the row's middle, and the row from it.
    const std::vector<ui::Rect> rows{{0, 0, 300, 30}, {0, 30, 300, 30}, {260, 5, 20, 20}};
    CHECK((app::pad_navigate(150, 15, PadDirection::Right, rows) == std::pair{270, 15}));
    CHECK((app::pad_navigate(270, 15, PadDirection::Left, rows) == std::pair{150, 15}));
    CHECK((app::pad_navigate(270, 15, PadDirection::Down, rows) == std::pair{150, 45}));
    // Left of a slider its minus, not the picture that only reaches a little into its row.
    const std::vector<ui::Rect> slider{{1094, 631, 124, 32}, {1060, 597, 35, 42}, {1063, 640, 25, 19}};
    CHECK((app::pad_navigate(1156, 647, PadDirection::Left, slider) == std::pair{1075, 649}));
    // Rows whose edges overlap a little are still one after the other.
    const std::vector<ui::Rect> tight{{0, 0, 200, 20}, {0, 18, 200, 20}, {0, 36, 200, 20}};
    CHECK((app::pad_navigate(100, 10, PadDirection::Down, tight) == std::pair{100, 28}));
    CHECK((app::pad_navigate(100, 46, PadDirection::Up, tight) == std::pair{100, 28}));
}

TEST_CASE("gamepad: a panel's row whose frame is hidden is a target, one taken away is not") {
    assets::GadgetLayout layout;
    for (std::int32_t i = 0; i < 3; ++i) {
        assets::Gadget g;
        g.id = i + 1;
        g.kind = assets::GadgetKind::Graphic;
        g.pos = {0, 20 * i};
        g.size = {100, 20};
        layout.gadgets.push_back(g);
    }
    ui::Panel panel(std::move(layout), 1.0);
    panel.set_hidden(2, true);
    panel.set_visible(3, false);
    ui::begin_pointer_targets(0, 0);
    panel.add_targets(0, 0);
    CHECK((ui::pointer_targets() == std::vector<ui::Rect>{{0, 0, 100, 20}, {0, 20, 100, 20}}));
    ui::begin_pointer_targets(0, 0);
}

TEST_CASE("gamepad: a window opens at its top left button or the tab shown") {
    ui::begin_pointer_targets(0, 0);
    CHECK(!ui::first_pointer_target());
    ui::add_pointer_target(0, 0, {700, 8, 30, 30});  // the cross
    ui::add_pointer_target(0, 0, {14, 134, 700, 46});
    ui::add_pointer_target(0, 0, {14, 88, 700, 46});
    CHECK((ui::first_pointer_target() == std::pair{364, 111}));
    ui::add_pointer_tab(0, 0, {14, 20, 80, 24}, false);
    ui::add_pointer_tab(0, 0, {104, 20, 80, 24}, true);
    CHECK((ui::first_pointer_target() == std::pair{144, 32}));
    ui::begin_pointer_targets(0, 0);
}

TEST_CASE("gamepad: back in a window, the pointer goes back to its button there") {
    using Point = app::PadTrail::Point;
    app::PadTrail trail;
    CHECK(!trail.enter(0, {1.0, 1.0}).opened);
    CHECK(trail.enter(6, {10.0, 10.0}).opened);  // the settings over the map
    CHECK(trail.enter(5, {20.0, 20.0}).opened);  // the keys from there
    CHECK(!trail.enter(5, {30.0, 30.0}).opened);
    auto change = trail.enter(6, {30.0, 30.0});
    CHECK(!change.opened);
    CHECK((change.back == Point{20.0, 20.0}));
    CHECK(trail.enter(5, {21.0, 21.0}).opened);  // opened again: from its start
    CHECK((trail.enter(0, {0.0, 0.0}).back == Point{10.0, 10.0}));
}

TEST_CASE("gamepad: the player's buttons in pad.cfg, what differs from the defaults, read back over them") {
    using app::PadBinding;
    using app::PadDoes;
    const std::vector<PadBinding>& defaults = app::default_pad_bindings();
    std::vector<PadBinding> pad = defaults;
    CHECK(app::write_pad_changes(pad, defaults).empty());
    // Zoom in on LB+RS instead of RT, no right click, Pause added to RS.
    app::pad_unbind(pad, PadBinding{PadButton::A, PadDoes::Key, KeyAction::ZoomIn});
    const auto taken = app::pad_bind(
        pad, PadBinding{PadButton::RightStick, PadDoes::Key, KeyAction::ZoomIn, KeyContext::General, true});
    CHECK(!taken);  // LB+RS was free: RS alone keeps its own
    app::pad_unbind(pad, PadBinding{PadButton::A, PadDoes::RightClick});
    const auto moved = app::pad_bind(pad, PadBinding{PadButton::RightStick, PadDoes::Key, KeyAction::Pause});
    REQUIRE(moved.has_value());
    CHECK(moved->action == KeyAction::CentreOnSelection);
    const std::string text = app::write_pad_changes(pad, defaults);
    CHECK(text.find("general zoom_in = lb+rs\n") != std::string::npos);
    CHECK(text.find("general right_click = none\n") != std::string::npos);
    CHECK(text.find("general pause = back, rs\n") != std::string::npos);
    CHECK(text.find("general centre_on_selection = none\n") != std::string::npos);
    CHECK(text.find("game_menu") == std::string::npos);  // unchanged
    std::vector<PadBinding> read = defaults;
    CHECK(app::read_pad_text("# a comment\n\n" + text, read).empty());
    CHECK(app::write_pad_changes(read, defaults) == text);
    app::GamepadMapper mapper(read);
    CHECK(mapper.find(PadButton::RightStick, KeyContext::General, true)->action == KeyAction::ZoomIn);
    CHECK(mapper.find(PadButton::RightStick, KeyContext::General, false)->action == KeyAction::Pause);
    CHECK(mapper.find(PadButton::LeftStick, KeyContext::General, true)->action == KeyAction::Chat);
    CHECK(mapper.find(PadButton::LeftStick, KeyContext::General, false)->action == KeyAction::JumpToMessage);
    CHECK(!mapper.find(PadButton::RightTrigger, KeyContext::General, false));
    CHECK(!mapper.find(PadButton::X, KeyContext::General, false));
    // LB stays Shift, LB+D-pad the steps; an unknown name or button changes nothing.
    std::vector<PadBinding> bad = defaults;
    CHECK(app::read_pad_text("general pause = lt+a\ngeneral pause = lb+up\ngeneral nothing = a\n"
                             "general pause = q\nnowhere pause = a\ngeneral pause\n",
                             bad)
              .size() == 6);
    CHECK(bad == defaults);
    CHECK(!app::pad_assignable(PadButton::LeftShoulder, false));
    CHECK(!app::pad_assignable(PadButton::DpadLeft, true));
    CHECK(app::pad_assignable(PadButton::DpadLeft, false));
}

TEST_CASE("gamepad: while the window of the keys waits, a button comes back as itself, LB as Shift") {
    app::GamepadMapper pad;
    pad.capture(true);
    CHECK(pad.button(PadButton::LeftShoulder, true, KeyContext::General, 0).front().kind == PadOutput::Kind::ShiftDown);
    const auto out = pad.button(PadButton::A, true, KeyContext::General, 10, app::PadPlace::Window);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::Captured);
    CHECK(out[0].button == PadButton::A);
    CHECK(out[0].shift);
    pad.capture(false);
    CHECK(pad.button(PadButton::A, false, KeyContext::General, 20).empty());  // nothing was held
    const auto trigger = [&] {
        pad.capture(true);
        return pad.trigger(true, 1.0, KeyContext::General, 30);
    }();
    REQUIRE(trigger.size() == 1);
    CHECK(trigger[0].button == PadButton::RightTrigger);
}

TEST_CASE("gamepad: the buttons' names as each controller prints them") {
    ui::set_language(ui::kFallbackLanguage);
    using app::PadStyle;
    CHECK(app::pad_button_name(PadButton::RightShoulder, PadStyle::Xbox) == "RB");
    CHECK(app::pad_button_name(PadButton::RightShoulder, PadStyle::PlayStation) == "R1");
    CHECK(app::pad_button_name(PadButton::RightTrigger, PadStyle::Nintendo) == "ZR");
    CHECK(app::pad_button_name(PadButton::Start, PadStyle::SteamDeck) == "Menu");
    CHECK(app::pad_button_name(PadButton::A, PadStyle::PlayStation) == "Cross");
    CHECK(app::pad_chord_name(PadButton::Y, true, PadStyle::Nintendo) == "L+Y");
    ui::set_language("de");
    CHECK(app::pad_button_name(PadButton::Y, PadStyle::PlayStation) == "Dreieck");
    ui::set_language(ui::kFallbackLanguage);
}

TEST_CASE("gamepad: the right stick over a window is its wheel, eight notches a second at full tilt") {
    app::PadWheel wheel;
    std::int32_t down = 0;
    for (int i = 0; i < 10; ++i) {
        down += wheel.step(1.0, 100);  // a second held down
    }
    CHECK(down == -8);
    CHECK(wheel.step(-0.5, 100) == 0);  // the rest of a notch first
    std::int32_t up = 0;
    for (int i = 0; i < 4; ++i) {
        up += wheel.step(-0.5, 500);
    }
    CHECK(up >= 7);
    CHECK(up <= 8);
    CHECK(wheel.step(0.0, 100) == 0);
    CHECK(wheel.step(0.1, 100) == 0);  // let go in between: no rest carried over
}

TEST_CASE("gamepad: LB tapped alone turns the other way; held with another button it stays Shift") {
    app::GamepadMapper pad;
    // Tapped: Shift down and up, then the view to the left (while building: the building back).
    (void)pad.button(PadButton::LeftShoulder, true, KeyContext::General, 1000);
    auto out = pad.button(PadButton::LeftShoulder, false, KeyContext::General, 1200);
    REQUIRE(out.size() == 2);
    CHECK(out[0].kind == PadOutput::Kind::ShiftUp);
    CHECK(out[1].kind == PadOutput::Kind::Key);
    CHECK(out[1].action == KeyAction::RotateViewLeft);
    (void)pad.button(PadButton::LeftShoulder, true, KeyContext::Building, 2000);
    out = pad.button(PadButton::LeftShoulder, false, KeyContext::Building, 2100);
    REQUIRE(out.size() == 2);
    CHECK(out[1].action == KeyAction::RotateBuildingBack);
    // Held too long, or with A meanwhile: only Shift.
    (void)pad.button(PadButton::LeftShoulder, true, KeyContext::General, 3000);
    CHECK(pad.button(PadButton::LeftShoulder, false, KeyContext::General, 3000 + app::GamepadMapper::kTapMs).size() ==
          1);
    (void)pad.button(PadButton::LeftShoulder, true, KeyContext::General, 4000);
    (void)pad.button(PadButton::A, true, KeyContext::General, 4050);
    (void)pad.button(PadButton::A, false, KeyContext::General, 4100);
    CHECK(pad.button(PadButton::LeftShoulder, false, KeyContext::General, 4150).size() == 1);
    // The window of the keys waiting: the tap comes back as LB with Shift.
    pad.capture(true);
    (void)pad.button(PadButton::LeftShoulder, true, KeyContext::General, 5000);
    out = pad.button(PadButton::LeftShoulder, false, KeyContext::General, 5100);
    REQUIRE(out.size() == 2);
    CHECK(out[1].kind == PadOutput::Kind::Captured);
    CHECK(out[1].button == PadButton::LeftShoulder);
    CHECK(out[1].shift);
    CHECK(app::pad_assignable(PadButton::LeftShoulder, true));
    ui::set_language(ui::kFallbackLanguage);
    CHECK(app::pad_chord_name(PadButton::LeftShoulder, true, app::PadStyle::Xbox) == "LB");
}

TEST_CASE("gamepad: a trigger held zooms evenly until let go, a short pull by a zoom key's step") {
    app::GamepadMapper pad;
    CHECK(pad.trigger(true, 1.0, KeyContext::General, 0).empty());
    CHECK(std::abs(pad.frame(100, 720).zoom + 1.0) < 1e-9);  // in: ten notches a second
    CHECK(std::abs(pad.frame(50, 720).zoom + 0.5) < 1e-9);
    CHECK(pad.trigger(true, 0.0, KeyContext::General, 0).empty());
    CHECK(std::abs(pad.frame(16, 720).zoom + 0.5) < 1e-9);  // what the step still lacks
    CHECK(pad.frame(16, 720).zoom == 0.0);

    (void)pad.trigger(false, 1.0, KeyContext::General, 0);
    CHECK(std::abs(pad.frame(1000, 720).zoom - app::kPadZoomStep) < 1e-9);  // a long frame: no jump
    CHECK(std::abs(pad.frame(100, 720).zoom - 1.0) < 1e-9);
    (void)pad.trigger(false, 0.0, KeyContext::General, 0);
    CHECK(pad.frame(16, 720).zoom == 0.0);
}

TEST_CASE("gamepad: in a window RB and LB tapped turn the tabs, unless RB clicks") {
    using app::PadPlace;
    app::GamepadMapper pad;
    auto out = pad.button(PadButton::RightShoulder, true, KeyContext::General, 0, PadPlace::Window);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::Tab);
    CHECK(out[0].direction == PadDirection::Right);
    CHECK(pad.button(PadButton::RightShoulder, false, KeyContext::General, 0, PadPlace::Window).empty());
    (void)pad.button(PadButton::LeftShoulder, true, KeyContext::General, 0, PadPlace::Window);
    out = pad.button(PadButton::LeftShoulder, false, KeyContext::General, 100, PadPlace::Window);
    REQUIRE(out.size() == 2);
    CHECK(out[1].kind == PadOutput::Kind::Tab);
    CHECK(out[1].direction == PadDirection::Left);

    std::vector<app::PadBinding> own = app::default_pad_bindings();
    (void)app::pad_bind(own, app::PadBinding{PadButton::RightShoulder, app::PadDoes::LeftClick});
    pad.set_bindings(own);
    out = pad.button(PadButton::RightShoulder, true, KeyContext::General, 0, PadPlace::Window);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::MouseDown);
}

TEST_CASE("gamepad: in a window a zoom button turns to its next value, over the map it zooms") {
    using app::PadPlace;
    app::GamepadMapper pad;
    auto out = pad.trigger(true, 1.0, KeyContext::General, 0, PadPlace::Window);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::Turn);
    CHECK(out[0].direction == PadDirection::Right);
    CHECK(pad.frame(100, 1000, PadPlace::Window).zoom == 0.0);
    CHECK(pad.trigger(true, 0.0, KeyContext::General, 50, PadPlace::Window).empty());
    out = pad.trigger(false, 1.0, KeyContext::General, 100, PadPlace::Window);
    REQUIRE(out.size() == 1);
    CHECK(out[0].direction == PadDirection::Left);
    (void)pad.trigger(false, 0.0, KeyContext::General, 150, PadPlace::Window);
    CHECK(pad.trigger(true, 1.0, KeyContext::General, 200).empty());
    CHECK(pad.frame(100, 1000).zoom < 0.0);
}

TEST_CASE("gamepad: a form's tabs, the next and the one before round at the ends") {
    ui::Form form;
    const auto lay_out = [&](ui::Form::Id shown) {
        form.clear();
        form.tab(1, ui::Rect{0, 0, 20, 10}, "One", shown == 1);
        form.tab(2, ui::Rect{20, 0, 20, 10}, "Two", shown == 2);
        form.tab(3, ui::Rect{40, 0, 20, 10}, "Off", false, false);  // disabled: passed over
        form.button(4, ui::Rect{0, 20, 20, 10}, "Close");
        ui::begin_pointer_targets(105, 205);
        (void)form.mouse(5, 5, false);
    };
    using At = std::pair<std::int32_t, std::int32_t>;
    lay_out(1);
    CHECK(ui::pointer_targets().size() == 3);
    CHECK((ui::next_pointer_tab(true) == At{130, 205}));
    CHECK((ui::next_pointer_tab(false) == At{130, 205}));
    lay_out(2);
    CHECK((ui::next_pointer_tab(true) == At{110, 205}));
    ui::begin_pointer_targets(0, 0);
    CHECK(!ui::next_pointer_tab(true));
}

TEST_CASE("gamepad: in the quick build menu's pop-up the left stick steps from icon to icon") {
    using app::PadPlace;
    app::GamepadMapper pad;
    // Still tilted from choosing the category: it comes back to the middle first.
    pad.stick(false, 1.0, 0.0);
    CHECK(pad.frame(16, 720).pointer_dx != 0);
    app::PadMotion m = pad.frame(16, 720, PadPlace::Popup);
    CHECK(!m.step);
    CHECK(m.pointer_dx == 0);
    pad.stick(false, 0.0, 0.0);
    CHECK(!pad.frame(16, 720, PadPlace::Popup).step);
    pad.stick(false, 0.2, -1.0);
    CHECK(pad.frame(16, 720, PadPlace::Popup).step == PadDirection::Up);
    CHECK(!pad.frame(app::kStickRepeatFirstMs - 1, 720, PadPlace::Popup).step);
    CHECK(pad.frame(1, 720, PadPlace::Popup).step == PadDirection::Up);
    CHECK(!pad.frame(app::kStickRepeatMs - 1, 720, PadPlace::Popup).step);
    pad.stick(false, 1.0, 0.0);
    CHECK(pad.frame(16, 720, PadPlace::Popup).step == PadDirection::Right);  // another way: at once
    // The D-pad steps too, and the quick build menu's button picks as A does.
    const auto out = pad.button(PadButton::DpadLeft, true, KeyContext::Building, 0, PadPlace::Popup);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::Navigate);
    const auto pick = pad.button(PadButton::Y, true, KeyContext::Building, 0, PadPlace::Popup);
    REQUIRE(pick.size() == 2);
    CHECK(pick[0].kind == PadOutput::Kind::MouseDown);
    CHECK(pick[1].kind == PadOutput::Kind::MouseUp);
    CHECK(!pad.frame(app::kQuickBuildHoldMs, 720, PadPlace::Map).quick_build);
    CHECK(pad.button(PadButton::Y, false, KeyContext::Building, 0, PadPlace::Map).empty());
}

TEST_CASE("gamepad: Y opens the quick build menu at once; held it picks when let go, tapped it stays open") {
    using app::PadPlace;
    app::GamepadMapper pad;
    // Held, the stick points, let go: picked.
    CHECK(pad.button(PadButton::Y, true, KeyContext::General, 0).empty());
    CHECK(pad.frame(16, 720).quick_build);
    CHECK(!pad.frame(16, 720, PadPlace::Ring).quick_build);  // once
    pad.stick(false, 1.0, 0.0);
    app::PadMotion m = pad.frame(16, 720, PadPlace::Ring);
    CHECK(m.aiming);
    CHECK(m.pointer_dx == 0);
    auto out = pad.button(PadButton::Y, false, KeyContext::General, 0, PadPlace::Ring);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::QuickBuildUp);

    // Tapped with the stick at rest: open until A picks; what the stick pointed at stays.
    pad.stick(false, 0.0, 0.0);
    (void)pad.button(PadButton::Y, true, KeyContext::General, 0);
    CHECK(pad.frame(16, 720).quick_build);
    CHECK(pad.button(PadButton::Y, false, KeyContext::General, 0, PadPlace::Ring).empty());
    pad.stick(false, 0.0, -1.0);
    CHECK(pad.frame(16, 720, PadPlace::Ring).aiming);
    pad.stick(false, 0.0, 0.0);
    m = pad.frame(16, 720, PadPlace::Ring);
    CHECK(!m.aiming);
    CHECK(m.pointer_dy == 0);
    CHECK(pad.button(PadButton::DpadUp, true, KeyContext::General, 0, PadPlace::Ring).empty());
    out = pad.button(PadButton::A, true, KeyContext::General, 0, PadPlace::Ring);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::QuickBuildUp);
    CHECK(pad.button(PadButton::A, false, KeyContext::Building, 0, PadPlace::Popup).empty());
    // Its button picks as well.
    out = pad.button(PadButton::Y, true, KeyContext::General, 0, PadPlace::Ring);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::QuickBuildUp);
    CHECK(pad.button(PadButton::Y, false, KeyContext::General, 0).empty());

    // Down and up within a frame: it opens all the same.
    CHECK(pad.button(PadButton::Y, true, KeyContext::General, 0).empty());
    out = pad.button(PadButton::Y, false, KeyContext::General, 0);
    REQUIRE(out.size() == 1);
    CHECK(out[0].action == KeyAction::QuickBuild);
}

TEST_CASE("gamepad: in a window the left stick steps, with A held it moves the pointer") {
    using app::PadPlace;
    app::GamepadMapper pad;
    (void)pad.frame(16, 720, PadPlace::Window);
    pad.stick(false, 1.0, 0.0);
    app::PadMotion m = pad.frame(16, 720, PadPlace::Window);
    CHECK(m.step == PadDirection::Right);
    CHECK(m.pointer_dx == 0);
    (void)pad.button(PadButton::A, true, KeyContext::General, 0, PadPlace::Window);
    m = pad.frame(16, 720, PadPlace::Window);
    CHECK(!m.step);
    CHECK(m.pointer_dx > 0);
    (void)pad.button(PadButton::A, false, KeyContext::General, 0, PadPlace::Window);
    CHECK(!pad.frame(16, 720, PadPlace::Window).step);  // the stick comes back to the middle first
}

TEST_CASE("gamepad: while building the D-pad steps over the map, again while held") {
    app::GamepadMapper pad;
    CHECK(pad.button(PadButton::DpadLeft, true, KeyContext::Building, 0).empty());
    CHECK(pad.frame(16, 720).tile_step == PadDirection::Left);
    CHECK(!pad.frame(app::kStickRepeatFirstMs - 1, 720).tile_step);
    CHECK(pad.frame(1, 720).tile_step == PadDirection::Left);
    CHECK(pad.frame(app::kStickRepeatMs, 720).tile_step == PadDirection::Left);
    (void)pad.button(PadButton::DpadLeft, false, KeyContext::Building, 0);
    CHECK(!pad.frame(1000, 720).tile_step);
    // Let go before the frame: still one step.
    (void)pad.button(PadButton::DpadUp, true, KeyContext::Building, 0);
    (void)pad.button(PadButton::DpadUp, false, KeyContext::Building, 0);
    CHECK(pad.frame(16, 720).tile_step == PadDirection::Up);
    CHECK(!pad.frame(16, 720).tile_step);
}

TEST_CASE("gamepad: a slider's knob is what the D-pad and the stick go to") {
    ui::Form form;
    form.slider(1, ui::Rect{0, 0, 114, 10}, 1.0);
    ui::begin_pointer_targets(200, 100);
    (void)form.mouse(200, 100, false);
    REQUIRE(ui::pointer_targets().size() == 1);
    CHECK((ui::pointer_targets()[0] == ui::Rect{100, 0, 14, 10}));
}

TEST_CASE("gamepad: left and right move a slider to its next value, and not past its end") {
    ui::Form form;
    form.slider(1, ui::Rect{10, 20, 114, 10}, 0.9, true, 0.1);
    form.button(2, ui::Rect{10, 40, 114, 10}, "");
    // The form's region lies at (300, 200) on the screen.
    ui::begin_pointer_targets(301, 201);
    (void)form.mouse(1, 1, false);
    CHECK((ui::pointer_step_at(407, 225, true) == std::pair{417, 225}));
    CHECK((ui::pointer_step_at(407, 225, false) == std::pair{397, 225}));
    CHECK(!ui::pointer_step_at(320, 245, true));  // a button
    // Dragged there, it is let go a step on.
    (void)form.mouse(107, 25, true);
    CHECK(form.mouse(117, 25, false) == 1);
    CHECK(form.slid_to() == 1.0);
    form.clear();
    form.slider(1, ui::Rect{10, 20, 114, 10}, 1.0, true, 0.1);
    ui::begin_pointer_targets(301, 201);
    (void)form.mouse(1, 1, false);
    CHECK((ui::pointer_step_at(417, 225, true) == std::pair{417, 225}));
    // Left between two steps by the mouse: to the next whole one either way.
    form.clear();
    form.slider(1, ui::Rect{10, 20, 114, 10}, 0.84, true, 0.1);
    ui::begin_pointer_targets(301, 201);
    (void)form.mouse(1, 1, false);
    CHECK((ui::pointer_step_at(401, 225, true) == std::pair{407, 225}));
    CHECK((ui::pointer_step_at(401, 225, false) == std::pair{397, 225}));
}

TEST_CASE("gamepad: down a menu's buttons, not into the list beside them") {
    // The start of a single game: continue, below it a gap and the main menu, on the right the list.
    const std::vector<ui::Rect> menu{
        {120, 422, 329, 57}, {120, 478, 329, 71}, {120, 565, 329, 71}, {508, 517, 430, 25}, {508, 542, 430, 25}};
    CHECK((app::pad_navigate(284, 513, PadDirection::Down, menu) == std::pair{284, 600}));
    CHECK((app::pad_navigate(284, 600, PadDirection::Up, menu) == std::pair{284, 513}));
}

TEST_CASE("gamepad: up and down stay out of a list beside the last button") {
    // The main menu's button is the last; right of it a list and its arrows, both going on further down.
    const std::vector<ui::Rect> menu{{120, 478, 329, 71}, {120, 565, 329, 71}, {508, 592, 430, 25}, {508, 617, 430, 25},
                                     {508, 642, 430, 25}, {956, 600, 50, 54},  {956, 670, 50, 54}};
    CHECK(!app::pad_navigate(284, 600, PadDirection::Down, menu));
    CHECK((app::pad_navigate(284, 600, PadDirection::Right, menu) == std::pair{723, 604}));
    CHECK((app::pad_navigate(723, 629, PadDirection::Down, menu) == std::pair{723, 654}));
    // The list at its top has only the arrow down, which lies beside its rows.
    std::vector<ui::Rect> top = menu;
    top.erase(top.begin() + 5);
    top.push_back({508, 667, 430, 25});
    CHECK(!app::pad_navigate(284, 600, PadDirection::Down, top));
    // A button near the one above it, before the column beside them both: down goes to it.
    const std::vector<ui::Rect> near{{300, 100, 100, 30}, {410, 140, 30, 30}, {600, 90, 200, 30}, {600, 140, 200, 30}};
    CHECK((app::pad_navigate(350, 115, PadDirection::Down, near) == std::pair{425, 155}));
    // Where left and right turn a page, down is the only way there.
    CHECK(app::pad_navigate(284, 600, PadDirection::Down, menu, false));
    // A grid whose last row is shorter: down to its last button.
    const std::vector<ui::Rect> grid{{0, 0, 40, 20}, {50, 0, 40, 20}, {0, 30, 40, 20}};
    CHECK((app::pad_navigate(70, 10, PadDirection::Down, grid) == std::pair{20, 40}));
}

TEST_CASE("gamepad: in a window the D-pad held steps on") {
    app::GamepadMapper pad;
    // The press itself steps by its event, the frames after a while.
    CHECK(pad.button(PadButton::DpadRight, true, KeyContext::General, 0, app::PadPlace::Window).size() == 1);
    CHECK(!pad.frame(100, 720, app::PadPlace::Window).step);
    CHECK(pad.frame(app::kStickRepeatFirstMs, 720, app::PadPlace::Window).step == PadDirection::Right);
    CHECK(!pad.frame(16, 720, app::PadPlace::Window).step);
    CHECK(pad.frame(app::kStickRepeatMs, 720, app::PadPlace::Window).step == PadDirection::Right);
    (void)pad.button(PadButton::DpadRight, false, KeyContext::General, 0, app::PadPlace::Window);
    CHECK(!pad.frame(1000, 720, app::PadPlace::Window).step);
}

TEST_CASE("gamepad: a pointer whose button is gone goes to the nearest") {
    const std::vector<ui::Rect> buttons{{0, 0, 40, 20}, {100, 0, 40, 20}, {0, 100, 40, 20}};
    CHECK((app::pad_nearest(90, 30, buttons) == std::pair{120, 10}));
    CHECK((app::pad_nearest(10, 90, buttons) == std::pair{20, 110}));
    CHECK(!app::pad_nearest(10, 90, {}));
}

TEST_CASE("gamepad: a panel's page names the gadgets the controller stops at") {
    assets::GadgetLayout layout;
    for (std::int32_t k = 0; k < 2; ++k) {
        assets::Gadget g;
        g.id = 10 + k;
        g.kind = assets::GadgetKind::Graphic;
        g.pos = {50 * k, 0};
        g.size = {40, 20};
        layout.gadgets.push_back(g);
    }
    ui::Panel panel(layout, 1.0);
    ui::begin_pointer_targets(0, 100);
    (void)panel.mouse(0, 100, false, [](std::int32_t id) { return id == 11; });
    REQUIRE(ui::pointer_targets().size() == 1);
    CHECK((ui::pointer_targets()[0] == ui::Rect{50, 0, 40, 20}));
    // The mouse still takes both.
    (void)panel.mouse(10, 10, true, [](std::int32_t id) { return id == 11; });
    CHECK(!panel.mouse(10, 10, false).empty());
}

TEST_CASE("gamepad: LB tapped is \"lb\" in pad.cfg") {
    using app::PadBinding;
    using app::PadDoes;
    std::vector<PadBinding> pad = app::default_pad_bindings();
    app::pad_unbind(pad, PadBinding{PadButton::A, PadDoes::Key, KeyAction::RotateViewLeft});
    (void)app::pad_bind(pad,
                        PadBinding{PadButton::LeftShoulder, PadDoes::Key, KeyAction::Pause, KeyContext::General, true});
    const std::string text = app::write_pad_changes(pad, app::default_pad_bindings());
    CHECK(text.find("general pause = back, lb\n") != std::string::npos);
    CHECK(text.find("general rotate_view_left = none\n") != std::string::npos);
    std::vector<PadBinding> read = app::default_pad_bindings();
    CHECK(app::read_pad_text(text, read).empty());
    CHECK(app::write_pad_changes(read, app::default_pad_bindings()) == text);
}

TEST_CASE("gamepad: the build menu's button let go at once opens the build menu, held the quick build menu") {
    std::vector<app::PadBinding> own = app::default_pad_bindings();
    (void)app::pad_bind(own, app::PadBinding{PadButton::Y, app::PadDoes::Key, KeyAction::ModeBuild});
    app::GamepadMapper pad(own);
    // Tapped: nothing at the press, the key at the release.
    CHECK(pad.button(PadButton::Y, true, KeyContext::General, 0).empty());
    (void)pad.frame(100, 720);
    auto out = pad.button(PadButton::Y, false, KeyContext::General, 0);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::Key);
    CHECK(out[0].action == KeyAction::ModeBuild);

    // Held: the quick build menu opens once; the left stick aims and the pointer stays.
    CHECK(pad.button(PadButton::Y, true, KeyContext::General, 0).empty());
    pad.stick(false, 1.0, 0.0);
    app::PadMotion m = pad.frame(app::kQuickBuildHoldMs - 1, 720);
    CHECK(!m.quick_build);
    CHECK(m.pointer_dx != 0);  // not yet: the pointer still moves
    m = pad.frame(1, 720);
    CHECK(m.quick_build);
    CHECK(m.aiming);
    CHECK(m.aim_x == 1.0);
    CHECK(m.pointer_dx == 0);
    m = pad.frame(16, 720);
    CHECK(!m.quick_build);  // only once
    CHECK(m.aiming);
    out = pad.button(PadButton::Y, false, KeyContext::General, 0);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::QuickBuildUp);
    m = pad.frame(16, 720);
    CHECK(!m.aiming);
    CHECK(m.pointer_dx != 0);

    // In a menu the button is a plain key at once.
    out = pad.button(PadButton::Y, true, KeyContext::General, 0, app::PadPlace::Window);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::Key);
    CHECK(pad.button(PadButton::Y, false, KeyContext::General, 0).empty());
}

TEST_CASE("gamepad: as a mouse the left stick moves the pointer in a window too, the D-pad still steps") {
    app::GamepadMapper pad;
    pad.set_mouse(true);
    pad.stick(false, 0.0, 0.0);
    (void)pad.frame(16, 720, app::PadPlace::Window);
    pad.stick(false, 1.0, 0.0);
    const app::PadMotion m = pad.frame(100, 720, app::PadPlace::Window);
    CHECK(!m.step);
    CHECK(m.pointer_dx > 0);
    pad.stick(false, 0.0, 0.0);
    const auto out = pad.button(PadButton::DpadDown, true, KeyContext::General, 0, app::PadPlace::Window);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::Navigate);
    CHECK(pad.frame(app::kStickRepeatFirstMs, 720, app::PadPlace::Window).step == PadDirection::Down);
    pad.set_mouse(false);  // back: the stick steps again
    (void)pad.frame(16, 720, app::PadPlace::Window);
    pad.stick(false, 1.0, 0.0);
    CHECK(pad.frame(16, 720, app::PadPlace::Window).step == PadDirection::Right);
}

TEST_CASE("gamepad: as a mouse the quick build menu's button is its key, the stick keeps the pointer") {
    app::GamepadMapper pad;
    pad.set_mouse(true);
    const auto out = pad.button(PadButton::Y, true, KeyContext::General, 0);
    REQUIRE(out.size() == 1);
    CHECK(out[0].kind == PadOutput::Kind::Key);
    CHECK(out[0].action == KeyAction::QuickBuild);
    pad.stick(false, 0.0, 1.0);
    const app::PadMotion m = pad.frame(100, 720);
    CHECK(!m.quick_build);
    CHECK(!m.aiming);
    CHECK(m.pointer_dy > 0);
    CHECK(pad.button(PadButton::Y, false, KeyContext::General, 100).empty());
}

TEST_CASE("gamepad: LB and Start switch between the controls of its own and the mouse") {
    app::GamepadMapper pad;
    (void)pad.button(PadButton::LeftShoulder, true, KeyContext::General, 0);
    const auto out = pad.button(PadButton::Start, true, KeyContext::General, 10);
    REQUIRE(out.size() == 1);
    CHECK(out[0].action == KeyAction::PadMouse);
}
