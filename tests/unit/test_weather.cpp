// SPDX-License-Identifier: GPL-3.0-or-later
// Rain and snow over the map (render::precipitation, falling_drops).

#include <cmath>
#include <cstdint>
#include <utility>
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

namespace {
render::DropView screen(std::int32_t w, std::int32_t h) {
    render::DropView v;
    v.width = w;
    v.height = h;
    return v;
}
}  // namespace

TEST_CASE("weather: drops fill the screen by the shower's strength and stay on it") {
    std::vector<render::ScreenDrop> drops;
    render::falling_drops(0.0F, false, 1234, screen(1600, 900), drops);
    CHECK(drops.empty());  // dry
    render::falling_drops(1.0F, false, 1234, screen(1600, 900), drops);
    const std::size_t hard = drops.size();
    CHECK(hard > 200);
    for (const render::ScreenDrop& d : drops) {
        CHECK(d.x >= -10.0F);
        CHECK(d.x <= 1610.0F);
        CHECK(d.y >= -80.0F);
        CHECK(d.y <= 900.0F);
        CHECK(d.dy > 0.0F);  // falling down
        CHECK(d.alpha > 0.0F);
        CHECK(d.alpha <= 1.0F);
    }
    render::falling_drops(1.7F, false, 1234, screen(1600, 900), drops);
    CHECK(drops.size() > hard * 3 / 2);  // a storm pours
    render::falling_drops(0.5F, false, 1234, screen(1600, 900), drops);
    CHECK(drops.size() * 2 <= hard + 1);  // half as many in a light shower
    render::falling_drops(1.0F, false, 1234, screen(800, 450), drops);
    CHECK(drops.size() * 4 <= hard + 3);  // and on a quarter of the screen
    std::vector<render::ScreenDrop> later;
    render::DropView fallen = screen(800, 450);
    fallen.fallen = 0.07F;
    render::falling_drops(1.0F, false, 1300, fallen, later);
    CHECK(later.size() == drops.size());
    CHECK(later[0].y != drops[0].y);  // they fall
    render::falling_drops(1.0F, false, 1234, screen(800, 450), later);
    CHECK(later[0].y == drops[0].y);  // and stand while the weather's clock stands (the game paused)
    render::falling_drops(1.0F, true, 1234, screen(800, 450), drops);
    CHECK(drops[0].dy < 5.0F);  // flakes are small
}

TEST_CASE("weather: drops fall in layers, the near ones larger and moving more with the map") {
    std::vector<render::ScreenDrop> drops;
    render::falling_drops(1.0F, false, 0, screen(1600, 900), drops);
    REQUIRE(drops.size() > 3);
    CHECK(drops[0].alpha < drops[1].alpha);  // far, middle, near
    CHECK(drops[1].alpha < drops[2].alpha);
    // Scrolling the map by 10 pixels moves every drop with it, the near ones farther.
    render::DropView moved = screen(1600, 900);
    moved.scroll_x = 10.0F;
    std::vector<render::ScreenDrop> after;
    render::falling_drops(1.0F, false, 0, moved, after);
    REQUIRE(after.size() == drops.size());
    const auto shift = [&](std::size_t i) { return std::fmod(after[i].x - drops[i].x + 1600.0F, 1600.0F); };
    CHECK(std::fabs(shift(0) - 10.0F) < 0.01F);
    CHECK(shift(2) > shift(0));
    CHECK(after[0].y == drops[0].y);
}

TEST_CASE("weather: zooming leaves the drops where they are, scrolling moves them") {
    render::DropMotion motion;
    motion.advance(-5000.0, -3000.0, 1.0, 1.0F, 16);
    CHECK(motion.scroll_x == 0.0);  // the first frame only finds the map
    motion.advance(-4990.0, -3005.0, 1.0, 1.0F, 16);
    CHECK(motion.scroll_x == 10.0);
    CHECK(motion.scroll_y == -5.0);
    motion.fallen = 1800.0;  // long into a game
    const auto flakes = [&](float scale) {
        render::DropView view = screen(1600, 900);
        view.scroll_x = static_cast<float>(motion.scroll_x);
        view.scroll_y = static_cast<float>(motion.scroll_y);
        view.fallen = static_cast<float>(motion.fallen);
        view.scale = scale;
        std::vector<render::ScreenDrop> out;
        render::falling_drops(1.0F, true, 0, view, out);
        return out;
    };
    const std::vector<render::ScreenDrop> before = flakes(1.0F);
    const float zoomed = render::drop_scale(1.1, 1.0);
    motion.advance(-5600.0, -3400.0, 1.1, zoomed, 16);  // the map's corner leaps away
    const std::vector<render::ScreenDrop> after = flakes(zoomed);
    REQUIRE(after.size() > 500);
    REQUIRE(after.size() <= before.size());
    std::size_t leapt = 0;
    for (std::size_t i = 0; i < after.size(); ++i) {
        const float dx = std::fabs(after[i].x - before[i].x);
        const float dy = std::fabs(after[i].y - before[i].y);
        leapt += (dx > 3.0F && dx < 1590.0F) || (dy > 3.0F && dy < 970.0F) ? 1U : 0U;  // or came in anew
    }
    CHECK(leapt == 0);
    motion.advance(-5590.0, -3400.0, 1.1, zoomed, 0);
    CHECK(motion.scroll_x == 20.0);  // scrolling goes on at the new zoom
}

TEST_CASE("weather: drops grow with the map's zoom, but less") {
    CHECK(render::drop_scale(1.0, 1.0) == 1.0F);
    CHECK(std::fabs(render::drop_scale(1.5, 1.0) - 1.17F) < 0.02F);
    CHECK(std::fabs(render::drop_scale(2.0, 1.0) - 1.3F) < 0.02F);
    CHECK(std::fabs(render::drop_scale(4.0, 2.0) - 2.6F) < 0.04F);  // the start on a screen of pixel scale 2
    CHECK(render::drop_scale(0.2, 1.0) < 1.0F);
    CHECK(render::drop_scale(0.0, 1.0) == 1.0F);  // nonsense keeps the plain size
    std::vector<render::ScreenDrop> small;
    std::vector<render::ScreenDrop> large;
    render::DropView view = screen(1600, 900);
    render::falling_drops(1.0F, false, 0, view, small);
    view.scale = 2.0F;
    render::falling_drops(1.0F, false, 0, view, large);
    CHECK(large.size() * 4 <= small.size() + 3);  // fewer, larger drops cover the screen alike
    CHECK(large[0].dy > small[0].dy);
}

TEST_CASE("weather: what is shown eases towards what the weather wants") {
    CHECK(render::approach(0.0F, 1.0F, 0.5F, 1000) == 0.5F);
    CHECK(std::fabs(render::approach(0.8F, 0.0F, 0.5F, 1000) - 0.3F) < 1e-6F);
    CHECK(render::approach(0.9F, 1.0F, 0.5F, 1000) == 1.0F);   // never past the target
    CHECK(render::approach(0.0F, 1.0F, 0.5F, 60000) == 0.5F);  // a long frame is one second at most
    CHECK(render::approach(0.4F, 1.0F, 0.5F, 0) == 0.4F);
}

TEST_CASE("weather: the rain is heard only over a running game's map") {
    CHECK(render::rain_heard(0.7F, true, false) == 0.7F);
    CHECK(render::rain_heard(0.7F, false, false) == 0.0F);  // the main menu after leaving a game in the rain
    CHECK(render::rain_heard(0.7F, true, true) == 0.0F);    // paused
    CHECK(render::rain_heard(0.0F, true, false) == 0.0F);
    CHECK(render::rain_heard(1.5F, true, false) == 1.0F);
}

TEST_CASE("weather: thunderstorms strike now and then, the same for everyone") {
    int strikes = 0;
    std::uint64_t last = 0;
    for (std::uint64_t ms = 1000; ms < 400 * render::kWeatherSpellMs; ms += 1000) {
        const auto s = render::lightning(ms - 1000, ms);
        if (s) {
            ++strikes;
            CHECK(s->game_ms > ms - 1000);
            CHECK(s->game_ms <= ms);
            CHECK(s->game_ms > last);
            CHECK(s->distance >= 0.0F);
            CHECK(s->distance <= 1.0F);
            CHECK(render::precipitation(s->game_ms) >= 0.6F);  // only in the heart of a hard shower
            CHECK(render::thunderstorm(s->game_ms));
            last = s->game_ms;
        }
    }
    CHECK(strikes > 20);
    CHECK(strikes < 400 * 30);  // not in every slot
    CHECK(!render::lightning(5000, 5000));
    CHECK(!render::lightning(6000, 5000));
    // The cheat's storm strikes also in dry weather.
    int forced = 0;
    for (std::uint64_t ms = 8000; ms <= 800000; ms += 8000) {
        forced += render::lightning(ms - 8000, ms, true) ? 1 : 0;
    }
    CHECK(forced > 20);
}

TEST_CASE("weather: a lightning flickers, glows and is gone") {
    CHECK(render::lightning_flash(0, 0.0F) == 1.0F);
    CHECK(render::lightning_flash(100, 0.0F) < 0.5F);
    CHECK(render::lightning_flash(200, 0.0F) > 0.3F);
    CHECK(render::lightning_flash(0, 1.0F) < render::lightning_flash(0, 0.0F));  // far: fainter
    CHECK(render::lightning_flash(450, 0.0F) == 0.0F);
    CHECK(render::lightning_flash(100000, 0.0F) == 0.0F);
}

TEST_CASE("weather: the tropics' dry season has few showers, the rainy season many and more thunderstorms") {
    const auto count = [](const render::Rainfall& rainfall) {
        std::pair<int, int> out;  // showers, thunderstorms
        for (std::uint64_t spell = 0; spell < 2000; ++spell) {
            const std::uint64_t middle = spell * render::kWeatherSpellMs + render::kWeatherSpellMs / 2;
            const float p = render::precipitation(middle, rainfall);
            out.first += p > 0.0F ? 1 : 0;
            out.second += render::thunderstorm(middle, rainfall) ? 1 : 0;
            const float usual = render::precipitation(middle);
            CHECK((p == 0.0F || usual == 0.0F || p == usual));  // the same shower where both have one
        }
        return out;
    };
    const auto usual = count({});
    const auto dry = count(render::kDrySeason);
    const auto rainy = count(render::kRainySeason);
    CHECK(dry.first > 0);
    CHECK(dry.first * 2 < usual.first);
    CHECK(rainy.first * 2 > usual.first * 3);
    CHECK(dry.second < usual.second);
    CHECK(rainy.second > 2 * usual.second);
}
