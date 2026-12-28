// SPDX-License-Identifier: GPL-3.0-or-later
// What the mouse and the keys mean on the map before anything is ordered
// (engine/app/menus/src/map_gestures.hpp).

#include <vector>

#include "../test_framework.hpp"
#include "map_gestures.hpp"

using namespace o1602;

TEST_CASE("map gestures: a left press becomes a selection rectangle after 5 pixels") {
    app::LeftPress press;
    CHECK(!press.at());
    press.move(50.0, 50.0);  // not pressed on the map: nothing
    CHECK(!press.rubber_band());

    press.press(100.0, 100.0);
    REQUIRE(press.at().has_value());
    press.move(103.0, 103.0);  // 4.2 px
    CHECK(!press.rubber_band());
    press.move(103.0, 104.0);  // 5 px
    CHECK(press.rubber_band());
    press.move(100.0, 100.0);  // back: it stays a rectangle
    CHECK(press.rubber_band());

    press.reset();
    CHECK(!press.at());
    CHECK(!press.rubber_band());
}

TEST_CASE("map gestures: the right button drags the map, almost in place it is a click") {
    app::MapDrag drag;
    CHECK(!drag.move(10.0, 10.0));  // no button: the map stays
    drag.press(8.0);
    for (int i = 0; i < 10; ++i) {  // a trembling hand: a long way, but never far from the start
        CHECK(!drag.move(4.0, -4.0));
        CHECK(!drag.move(-4.0, 4.0));
    }
    CHECK(!drag.move(0.0, 7.9));  // the map stays
    CHECK(drag.dragging());
    CHECK(drag.release());  // a click
    CHECK(!drag.dragging());

    drag.press(8.0);
    CHECK(!drag.move(5.0, 0.0));
    CHECK(drag.move(3.0, 0.0));   // 8 px: the map follows
    CHECK(drag.move(-8.0, 0.0));  // back at the start: still a drag
    CHECK(!drag.release());

    drag.press(0.0);  // the middle button: at once
    CHECK(drag.move(1.0, 0.0));
    CHECK(!drag.release());
    // Pressed on the panel (a right click on the minimap), released anywhere: no click on the map.
    CHECK(!drag.release());
    drag.press(8.0);
    CHECK(drag.release());
    CHECK(!drag.release());
}

TEST_CASE("map gestures: the right button held still opens the quick build menu once, and is no click then") {
    app::MapDrag drag;
    CHECK(!drag.held(500, 250));  // not pressed
    drag.press(8.0);
    CHECK(!drag.held(200, 250));
    CHECK(!drag.move(1.0, 1.0));  // a little wobble does not count
    CHECK(drag.held(50, 250));
    CHECK(!drag.dragging());
    CHECK(!drag.held(50, 250));    // once
    CHECK(!drag.move(10.0, 0.0));  // the map no longer follows
    CHECK(!drag.release());        // and no click
    drag.press(8.0);
    CHECK(drag.move(9.0, 0.0));  // a drag
    CHECK(!drag.held(500, 250));
    CHECK(drag.dragging());
}

TEST_CASE("map gestures: a group key twice within half a second") {
    app::GroupKey key;
    CHECK(!key.press(1, 1000));
    CHECK(key.press(1, 1400));
    CHECK(!key.press(2, 1500));  // another group
    CHECK(!key.press(2, 2100));  // too late
    key.reset();
    CHECK(!key.press(2, 2200));
}

TEST_CASE("map gestures: the next idle unit after the one selected") {
    using Ref = ui::UnitRef;
    const std::vector<Ref> idle = {{Ref::Kind::Ship, 4}, {Ref::Kind::Ship, 7}, {Ref::Kind::Ship, 9}};
    CHECK(!app::next_idle({}, std::nullopt).has_value());
    CHECK(app::next_idle(idle, std::nullopt) == std::optional<std::size_t>(0));
    CHECK(app::next_idle(idle, Ref{Ref::Kind::Ship, 7}) == std::optional<std::size_t>(2));
    CHECK(app::next_idle(idle, Ref{Ref::Kind::Ship, 9}) == std::optional<std::size_t>(0));  // round again
    CHECK(app::next_idle(idle, Ref{Ref::Kind::Ship, 5}) == std::optional<std::size_t>(0));  // a busy one
}

TEST_CASE("map gestures: the next city after the one the key went to last (History Edition)") {
    const std::vector<std::size_t> cities = {1, 4, 6};  // the player's cities among World::cities()
    CHECK(!app::next_in_cycle({}, std::nullopt).has_value());
    CHECK(!app::next_in_cycle({}, std::size_t{4}).has_value());
    CHECK(app::next_in_cycle(cities, std::nullopt) == std::optional<std::size_t>(0));
    CHECK(app::next_in_cycle(cities, std::size_t{1}) == std::optional<std::size_t>(1));
    CHECK(app::next_in_cycle(cities, std::size_t{6}) == std::optional<std::size_t>(0));  // round again
    CHECK(app::next_in_cycle(cities, std::size_t{5}) == std::optional<std::size_t>(0));  // a city lost since
}

TEST_CASE("map gestures: the mouse at the screen's edge scrolls towards it") {
    using app::EdgeScroll;
    // 1920 x 1080 pixels, 2 pixels from each edge.
    CHECK(app::edge_scroll_at(960.0, 540.0, 1920, 1080, 2.0) == (EdgeScroll{0, 0}));
    CHECK(app::edge_scroll_at(0.0, 540.0, 1920, 1080, 2.0) == (EdgeScroll{-1, 0}));
    CHECK(app::edge_scroll_at(1.5, 540.0, 1920, 1080, 2.0) == (EdgeScroll{-1, 0}));
    CHECK(app::edge_scroll_at(2.0, 540.0, 1920, 1080, 2.0) == (EdgeScroll{0, 0}));
    CHECK(app::edge_scroll_at(1919.0, 540.0, 1920, 1080, 2.0) == (EdgeScroll{1, 0}));
    CHECK(app::edge_scroll_at(1917.0, 540.0, 1920, 1080, 2.0) == (EdgeScroll{0, 0}));
    CHECK(app::edge_scroll_at(960.0, 0.0, 1920, 1080, 2.0) == (EdgeScroll{0, -1}));
    CHECK(app::edge_scroll_at(960.0, 1079.0, 1920, 1080, 2.0) == (EdgeScroll{0, 1}));
    // A corner scrolls both ways.
    CHECK(app::edge_scroll_at(0.0, 1079.0, 1920, 1080, 2.0) == (EdgeScroll{-1, 1}));
    CHECK(app::edge_scroll_at(1919.5, 0.0, 1920, 1080, 2.0) == (EdgeScroll{1, -1}));
    // No screen yet: nothing.
    CHECK(app::edge_scroll_at(0.0, 0.0, 0, 0, 2.0) == (EdgeScroll{0, 0}));
}
