// SPDX-License-Identifier: GPL-3.0-or-later
// Rain and snow over the map (render::precipitation, falling_drops).

#include <cmath>
#include <cstdint>
#include <vector>

#include "../test_framework.hpp"

#include "o1602/render/weather.hpp"

using namespace o1602;

TEST_CASE("weather: showers come and go with the game time, the same for everyone") {
    int dry = 0;
    int wet = 0;
    for (std::uint64_t spell = 0; spell < 200; ++spell) {
        const std::uint64_t middle = spell * render::kWeatherSpellMs + render::kWeatherSpellMs / 2;
        const float p = render::precipitation(middle);
        CHECK(p >= 0.0F);
        CHECK(p <= 1.0F);
        CHECK(p == render::precipitation(middle));  // no chance but the game time
        (p > 0.0F ? wet : dry) += 1;
    }
    CHECK(wet > 20);   // showers now and then
    CHECK(dry > wet);  // mostly dry, as in the original
}

TEST_CASE("weather: a shower sets in and stops smoothly") {
    float last = render::precipitation(0);
    for (std::uint64_t ms = 1000; ms < 50 * render::kWeatherSpellMs; ms += 1000) {
        const float p = render::precipitation(ms);
        CHECK(std::fabs(p - last) < 0.06F);  // no jump from one second to the next
        last = p;
    }
}

TEST_CASE("weather: drops fill the screen by the shower's strength and stay on it") {
    std::vector<render::ScreenDrop> drops;
    render::falling_drops(0.0F, false, 1234, 1600, 900, drops);
    CHECK(drops.empty());  // dry
    render::falling_drops(1.0F, false, 1234, 1600, 900, drops);
    const std::size_t hard = drops.size();
    CHECK(hard > 200);
    for (const render::ScreenDrop& d : drops) {
        CHECK(d.x >= -10.0F);
        CHECK(d.x <= 1610.0F);
        CHECK(d.y >= -20.0F);
        CHECK(d.y <= 920.0F);
        CHECK(d.dy > 0.0F);  // falling down
    }
    render::falling_drops(0.5F, false, 1234, 1600, 900, drops);
    CHECK(drops.size() * 2 <= hard + 1);  // half as many in a light shower
    render::falling_drops(1.0F, false, 1234, 800, 450, drops);
    CHECK(drops.size() * 4 <= hard + 3);  // and on a quarter of the screen
    std::vector<render::ScreenDrop> later;
    render::falling_drops(1.0F, false, 1300, 800, 450, later);
    CHECK(later.size() == drops.size());
    CHECK(later[0].y != drops[0].y);  // they fall
    render::falling_drops(1.0F, true, 1234, 800, 450, drops);
    CHECK(drops[0].dy < 5.0F);  // flakes are small
}
