// SPDX-License-Identifier: GPL-3.0-or-later
// What fingers on a touchscreen do (engine/app/src/touch_gestures.hpp).

#include <cmath>
#include <vector>

#include "../test_framework.hpp"
#include "map_gestures.hpp"
#include "touch_gestures.hpp"

using namespace o1602;
using app::TouchGestures;
using app::TouchTarget;
using Kind = app::TouchOutput::Kind;

namespace {

std::vector<Kind> kinds(const std::vector<app::TouchOutput>& outputs) {
    std::vector<Kind> out;
    for (const app::TouchOutput& o : outputs) {
        out.push_back(o.kind);
    }
    return out;
}

using Kinds = std::vector<Kind>;

}  // namespace

TEST_CASE("touch: a tap on the map clicks where the finger was put down") {
    TouchGestures t;
    CHECK(kinds(t.down(1, 100.0, 100.0, TouchTarget::Map, 0)) == Kinds{Kind::Move});
    CHECK(t.move(1, 104.0, 103.0, 50).empty());  // within the tolerance
    CHECK(t.frame(60).empty());
    const auto out = t.up(1, 104.0, 103.0, 100);
    CHECK(kinds(out) == (Kinds{Kind::LeftDown, Kind::LeftUp}));
    CHECK(out[0].x == 100.0);
    CHECK(out[0].clicks == 1);
}

TEST_CASE("touch: the second tap soon after and nearby is a double tap, the third is not") {
    TouchGestures t;
    const auto tap = [&t](double x, std::uint64_t ms) {
        (void)t.down(1, x, 100.0, TouchTarget::Map, ms);
        return t.up(1, x, 100.0, ms + 50).front().clicks;
    };
    CHECK(tap(100.0, 0) == 1);
    CHECK(tap(110.0, 200) == 2);
    CHECK(tap(110.0, 400) == 1);
    CHECK(tap(200.0, 550) == 1);   // elsewhere
    CHECK(tap(200.0, 2000) == 1);  // too late
}

TEST_CASE("touch: a drag moves the map, and none of the way is lost") {
    TouchGestures t;
    (void)t.down(1, 100.0, 100.0, TouchTarget::Map, 0);
    const auto begin = t.move(1, 120.0, 100.0, 30);
    CHECK(kinds(begin) == (Kinds{Kind::PanBegin, Kind::PanMove}));
    CHECK(begin[1].dx == 20.0);
    const auto on = t.move(1, 125.0, 90.0, 60);
    CHECK(kinds(on) == Kinds{Kind::PanMove});
    CHECK(on[0].dx == 5.0);
    CHECK(on[0].dy == -10.0);
    CHECK(kinds(t.up(1, 125.0, 90.0, 80)) == Kinds{Kind::PanEnd});
}

TEST_CASE("touch: with a tool in hand a drag draws from where it began") {
    TouchGestures t;
    (void)t.down(1, 100.0, 100.0, TouchTarget::Draw, 0);
    const auto begin = t.move(1, 150.0, 100.0, 30);
    CHECK(kinds(begin) == (Kinds{Kind::LeftDown, Kind::Move}));
    CHECK(begin[0].x == 100.0);
    CHECK(begin[1].x == 150.0);
    // A second finger does not end what is being drawn.
    CHECK(t.down(2, 300.0, 300.0, TouchTarget::Draw, 50).empty());
    CHECK(t.up(2, 300.0, 300.0, 60).empty());
    CHECK(kinds(t.up(1, 160.0, 100.0, 80)) == Kinds{Kind::LeftUp});
}

TEST_CASE("touch: held still it is a right click, moved after that a selection rectangle") {
    TouchGestures t;
    (void)t.down(1, 100.0, 100.0, TouchTarget::Map, 0);
    CHECK(kinds(t.up(1, 100.0, 100.0, TouchGestures::kHoldMs)) == Kinds{Kind::RightClick});

    (void)t.down(1, 100.0, 100.0, TouchTarget::Map, 1000);
    CHECK(kinds(t.move(1, 200.0, 200.0, 1000 + TouchGestures::kHoldMs)) == (Kinds{Kind::LeftDown, Kind::Move}));
    CHECK(kinds(t.up(1, 200.0, 200.0, 2000)) == Kinds{Kind::LeftUp});
}

TEST_CASE("touch: two fingers move and zoom the map and click nothing") {
    TouchGestures t;
    (void)t.down(1, 100.0, 100.0, TouchTarget::Draw, 0);
    CHECK(kinds(t.down(2, 200.0, 100.0, TouchTarget::Draw, 20)) == Kinds{Kind::PanBegin});
    // Twice as far apart: a level nearer, around the middle between them.
    const auto out = t.move(2, 300.0, 100.0, 40);
    CHECK(kinds(out) == (Kinds{Kind::PanMove, Kind::Zoom}));
    CHECK(out[0].dx == 50.0);
    CHECK(std::abs(out[1].amount - TouchGestures::kZoomPerDoubling) < 1e-9);
    CHECK(out[1].x == 200.0);
    CHECK(kinds(t.up(1, 100.0, 100.0, 60)) == Kinds{Kind::PanEnd});
    // The finger left over moves nothing; once it is up the next touch counts again.
    CHECK(t.move(2, 400.0, 100.0, 70).empty());
    CHECK(t.up(2, 400.0, 100.0, 80).empty());
    CHECK(kinds(t.down(3, 10.0, 10.0, TouchTarget::Map, 100)) == Kinds{Kind::Move});
}

TEST_CASE("touch: fingers on each other do not zoom out of bounds") {
    TouchGestures t;
    (void)t.down(1, 100.0, 100.0, TouchTarget::Map, 0);
    (void)t.down(2, 100.0, 100.0, TouchTarget::Map, 10);
    for (const app::TouchOutput& o : t.move(2, 101.0, 100.0, 20)) {
        CHECK(std::isfinite(o.amount));
        CHECK(o.kind != Kind::Zoom);
    }
}

TEST_CASE("touch: on a window the button is held as soon as no second finger comes") {
    TouchGestures t;
    (void)t.down(1, 100.0, 100.0, TouchTarget::Window, 0);
    CHECK(t.frame(TouchGestures::kSecondFingerMs - 1).empty());
    CHECK(kinds(t.frame(TouchGestures::kSecondFingerMs)) == Kinds{Kind::LeftDown});
    CHECK(t.frame(200).empty());                                      // once
    CHECK(kinds(t.move(1, 130.0, 100.0, 210)) == Kinds{Kind::Move});  // a slider
    CHECK(kinds(t.up(1, 130.0, 100.0, 1000)) == Kinds{Kind::LeftUp});
}

TEST_CASE("touch: two fingers on a window scroll it") {
    TouchGestures t;
    t.set_tolerance(10.0);
    (void)t.down(1, 100.0, 100.0, TouchTarget::Window, 0);
    CHECK(t.down(2, 150.0, 100.0, TouchTarget::Window, 30).empty());
    CHECK(t.frame(500).empty());                    // no click any more
    const auto out = t.move(1, 100.0, 160.0, 510);  // the middle between them 30 down
    CHECK(kinds(out) == Kinds{Kind::Wheel});
    CHECK(std::abs(out[0].amount - 2.0) < 1e-9);
    CHECK(t.up(1, 100.0, 160.0, 520).empty());
    CHECK(t.up(2, 150.0, 100.0, 530).empty());
}

TEST_CASE("touch: when the system takes the fingers away nothing stays held") {
    TouchGestures t;
    (void)t.down(1, 100.0, 100.0, TouchTarget::Draw, 0);
    (void)t.move(1, 200.0, 100.0, 10);
    CHECK(kinds(t.cancel()) == Kinds{Kind::LeftUp});
    CHECK(t.cancel().empty());
    CHECK(t.up(1, 200.0, 100.0, 20).empty());
    (void)t.down(1, 100.0, 100.0, TouchTarget::Map, 100);
    (void)t.move(1, 200.0, 100.0, 110);
    CHECK(kinds(t.cancel()) == Kinds{Kind::PanEnd});
}

TEST_CASE("touch: a third finger is ignored until all are up") {
    TouchGestures t;
    (void)t.down(1, 100.0, 100.0, TouchTarget::Map, 0);
    (void)t.down(2, 200.0, 100.0, TouchTarget::Map, 10);
    CHECK(t.down(3, 300.0, 100.0, TouchTarget::Map, 20).empty());
    CHECK(kinds(t.up(1, 100.0, 100.0, 30)) == Kinds{Kind::PanEnd});
    CHECK(t.up(2, 200.0, 100.0, 40).empty());
    CHECK(t.down(4, 100.0, 100.0, TouchTarget::Map, 50).empty());  // the third is still down
    CHECK(t.up(3, 300.0, 100.0, 60).empty());
    CHECK(t.up(4, 100.0, 100.0, 70).empty());
    CHECK(kinds(t.down(5, 100.0, 100.0, TouchTarget::Map, 80)) == Kinds{Kind::Move});
}

TEST_CASE("touch: a held finger is told once, and stays held") {
    TouchGestures t;
    (void)t.down(1, 100.0, 100.0, TouchTarget::Map, 0);
    CHECK(t.frame(TouchGestures::kHoldMs - 1).empty());
    const auto out = t.frame(TouchGestures::kHoldMs);
    CHECK(kinds(out) == Kinds{Kind::Hold});
    CHECK(out[0].x == 100.0);
    CHECK(t.frame(TouchGestures::kHoldMs + 16).empty());
    CHECK(kinds(t.up(1, 101.0, 100.0, 500)) == Kinds{Kind::RightClick});
    // The next finger is told again, with a tool in hand as well; on a window nothing is held.
    (void)t.down(1, 100.0, 100.0, TouchTarget::Draw, 1000);
    CHECK(kinds(t.frame(1000 + TouchGestures::kHoldMs)) == Kinds{Kind::Hold});
    (void)t.up(1, 100.0, 100.0, 1500);
    (void)t.down(1, 100.0, 100.0, TouchTarget::Window, 2000);
    CHECK(kinds(t.frame(2000 + TouchGestures::kHoldMs)) == Kinds{Kind::LeftDown});
    CHECK(t.frame(2100 + TouchGestures::kHoldMs).empty());
}

TEST_CASE("touch: one finger scrolls a window, a tap still clicks and a rest presses") {
    TouchGestures t;  // tolerance 10: a notch every 15
    (void)t.down(1, 100.0, 100.0, TouchTarget::Scroll, 0);
    CHECK(t.frame(100).empty());
    const auto begin = t.move(1, 100.0, 70.0, 110);
    CHECK(kinds(begin) == Kinds{Kind::Wheel});
    CHECK(begin[0].amount == -2.0);  // none of the way is lost; the finger goes up, the list too
    CHECK(begin[0].y == 100.0);      // over what the finger was put on
    CHECK(t.move(1, 100.0, 55.0, 150)[0].amount == -1.0);
    const auto end = t.up(1, 100.0, 55.0, 155);
    CHECK(kinds(end) == Kinds{Kind::WheelEnd});
    CHECK(end[0].amount < 0.0);  // goes on the same way
    (void)t.down(1, 100.0, 100.0, TouchTarget::Scroll, 1000);
    CHECK(kinds(t.up(1, 100.0, 100.0, 1050)) == (Kinds{Kind::LeftDown, Kind::LeftUp}));
    (void)t.down(1, 100.0, 100.0, TouchTarget::Scroll, 2000);
    CHECK(kinds(t.frame(2000 + TouchGestures::kPressMs)) == Kinds{Kind::LeftDown});
    CHECK(kinds(t.up(1, 100.0, 100.0, 2900)) == Kinds{Kind::LeftUp});  // however long: no right click
    // Two fingers scroll as well.
    (void)t.down(1, 100.0, 100.0, TouchTarget::Scroll, 3000);
    (void)t.down(2, 200.0, 100.0, TouchTarget::Scroll, 3010);
    CHECK(kinds(t.move(1, 100.0, 40.0, 3050)) == Kinds{Kind::Wheel});
}

TEST_CASE("touch: a map let go in motion has the finger's last speed, at rest or by two fingers none") {
    TouchGestures t;
    const auto drag = [&t](std::uint64_t ms, std::uint64_t rest) {
        (void)t.down(1, 100.0, 100.0, TouchTarget::Map, ms);
        for (int i = 1; i <= 5; ++i) {
            (void)t.move(1, 100.0 + 20.0 * i, 100.0, ms + static_cast<std::uint64_t>(10 * i));
        }
        return t.up(1, 200.0, 100.0, ms + 50 + rest).back();
    };
    const auto flick = drag(0, 5);
    CHECK(flick.kind == Kind::PanEnd);
    CHECK(flick.dx == 2.0);
    CHECK(flick.dy == 0.0);
    CHECK(drag(1000, 200).dx == 0.0);
    (void)t.down(1, 100.0, 100.0, TouchTarget::Map, 2000);
    (void)t.down(2, 200.0, 100.0, TouchTarget::Map, 2005);
    (void)t.move(1, 150.0, 100.0, 2020);
    CHECK(t.up(1, 150.0, 100.0, 2025).back().dx == 0.0);
}

TEST_CASE("map gestures: a dragging finger pulls the map near its edges, the more the closer") {
    CHECK(app::finger_pull(500.0, 0.0, 1000.0, 100.0) == 0.0);
    CHECK(app::finger_pull(100.0, 0.0, 1000.0, 100.0) == 0.0);
    CHECK(app::finger_pull(50.0, 0.0, 1000.0, 100.0) == -0.5);
    CHECK(app::finger_pull(-20.0, 0.0, 1000.0, 100.0) == -1.0);
    CHECK(app::finger_pull(975.0, 0.0, 1000.0, 100.0) == 0.75);
    CHECK(app::finger_pull(10.0, 0.0, 200.0, 100.0) == 0.0);  // too small for it
    app::LeftPress press;
    press.shift(5.0, 5.0);
    CHECK(!press.at());
    press.press(10.0, 10.0);
    press.shift(-20.0, 5.0);
    CHECK((*press.at() == std::pair{-10.0, 15.0}));
}
