// SPDX-License-Identifier: GPL-3.0-or-later
// Day and night over the map (render::day_light).

#include "../test_framework.hpp"

#include "o1602/render/day_light.hpp"

using namespace o1602;

namespace {

bool same(const assets::Rgba& a, const assets::Rgba& b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

int step(const assets::Rgba& a, const assets::Rgba& b) {
    const auto d = [](int x, int y) { return x > y ? x - y : y - x; };
    return d(a.r, b.r) + d(a.g, b.g) + d(a.b, b.b);
}

}  // namespace

TEST_CASE("day light: morning bluish, day white, evening orange, night dark blue") {
    const std::uint64_t day = render::kDayLengthMs;
    const assets::Rgba morning = render::day_light(0);
    CHECK(morning.b > morning.r);
    CHECK(same(render::day_light(day / 4), assets::Rgba{255, 255, 255, 255}));
    const assets::Rgba evening = render::day_light(day * 600 / 1000);
    CHECK(evening.r == 255);
    CHECK(evening.b < evening.g);
    const assets::Rgba night = render::day_light(day * 800 / 1000);
    CHECK(night.b > night.r);
    CHECK(night.r >= 100);  // still playable
    CHECK(night.a == 255);
}

TEST_CASE("day light: repeats every day and changes smoothly, also across midnight") {
    const std::uint64_t day = render::kDayLengthMs;
    CHECK(same(render::day_light(123'456), render::day_light(123'456 + 3 * day)));
    assets::Rgba last = render::day_light(0);
    for (std::uint64_t t = 1000; t <= 2 * day; t += 1000) {
        const assets::Rgba now = render::day_light(t);
        CHECK(step(last, now) <= 5);  // a second of game time barely changes the light
        last = now;
    }
}

TEST_CASE("day light: the windows shine at night, half at the orange hour, not by day") {
    const std::uint64_t day = render::kDayLengthMs;
    CHECK(render::night_glow(day / 4) == 0);
    CHECK(render::night_glow(day * 800 / 1000) == 255);
    const std::uint8_t evening = render::night_glow(day * 600 / 1000);
    CHECK(evening > 64);
    CHECK(evening < 192);
}
