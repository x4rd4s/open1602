// SPDX-License-Identifier: GPL-3.0-or-later
// Day and night over the map (render::day_light).

#include "../test_framework.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/render/day_light.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/sim/world.hpp"

using namespace o1602;

namespace {

/// A house (WOHNUNG, 1 x 1) and a bakery (HANDWERK, 2 x 2), which has no lit windows.
assets::BuildingTable make_buildings() {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20605\n  Gfx: 0\n  Size: 1, 1\n  Einhoffs: 2.0\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n  EndObj\n"
        "  @Nummer: +1\n  Id: 20503\n  Gfx: 10\n  Size: 2, 2\n  Einhoffs: 2.5\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 1\n  EndObj\n"
        "  @Nummer: +1\n  Id: 20201\n  Kind: 10\n  Gfx: 20\n  Size: 1, 1\n"  // a tree
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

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

TEST_CASE("day light: lights of the houses on discovered islands, not of workshops") {
    const assets::BuildingTable buildings = make_buildings();
    const assets::FigureTable figures;
    sim::World world{40, 40};
    world.set_players({sim::Player{}, sim::Player{sim::PlayerRole::Computer, 1, 0, ""}});
    sim::WorldIsland seen{assets::IslandHeader{}, sim::IslandMap(8, 8), 5, 5};
    REQUIRE(seen.map.place(*buildings.by_id(20605), 1, 1, 0, 0, 0).ok());  // a house of player 0
    REQUIRE(seen.map.place(*buildings.by_id(20503), 4, 4, 0, 0, 0).ok());  // a bakery: no light
    REQUIRE(seen.map.place(*buildings.by_id(20605), 6, 1, 0, 0).ok());     // no city: no light
    seen.discover(0);
    REQUIRE(world.add_island(std::move(seen)).ok());
    sim::WorldIsland unknown{assets::IslandHeader{}, sim::IslandMap(8, 8), 20, 20};
    REQUIRE(unknown.map.place(*buildings.by_id(20605), 1, 1, 0, 0, 1).ok());  // player 1's, unseen by 0
    REQUIRE(world.add_island(std::move(unknown)).ok());

    const auto all = render::collect_building_figures(world, buildings, figures);
    const render::WorldView view = render::fit_view(render::WorldView{}, world);
    std::vector<render::NightLight> lights;
    render::night_lights(world, view, all, 0, lights);
    REQUIRE(lights.size() == 1);
    const auto [x, y] = render::text_figure_point(view, 6.5, 6.5, 1.0);  // the house's middle, half way up
    CHECK(lights[0].x == x);
    CHECK(lights[0].y == y);
    CHECK(lights[0].radius > 0);
    render::night_lights(world, view, all, sim::kNoPlayer, lights);  // a spectator sees every island
    CHECK(lights.size() == 2);
}

TEST_CASE("day light: overlapping glows share their light, a lone one shines fully") {
    std::vector<render::NightLight> lights;
    for (std::int32_t y = 0; y < 3; ++y) {
        for (std::int32_t x = 0; x < 3; ++x) {
            lights.push_back(render::NightLight{x * 20, y * 20, 30});  // a 3x3 block, overlapping
        }
    }
    lights.push_back(render::NightLight{1000, 1000, 30});  // one far away
    render::share_light(lights);
    for (const render::NightLight& l : lights) {
        CHECK(l.weight > 0.0F);
        CHECK(l.weight <= 1.0F);
    }
    CHECK(lights[9].weight == 1.0F);             // the far one shines fully
    CHECK(lights[4].weight < 0.7F);              // the block's middle one shares its light
    CHECK(lights[4].weight < lights[0].weight);  // more than a corner one
}

TEST_CASE("day light: a tree in front of a house hides its light, one behind it does not") {
    const assets::BuildingTable buildings = make_buildings();
    const assets::FigureTable figures;
    sim::World world{40, 40};
    world.set_players({sim::Player{}});
    sim::WorldIsland island{assets::IslandHeader{}, sim::IslandMap(12, 12), 5, 5};
    REQUIRE(island.map.place(*buildings.by_id(20605), 2, 2, 0, 0, 0).ok());
    REQUIRE(island.map.place(*buildings.by_id(20201), 3, 3, 0, 0).ok());  // in front (+x, +y)
    REQUIRE(island.map.place(*buildings.by_id(20605), 8, 8, 0, 0, 0).ok());
    REQUIRE(island.map.place(*buildings.by_id(20201), 7, 7, 0, 0).ok());  // behind (-x, -y)
    island.discover(0);
    REQUIRE(world.add_island(std::move(island)).ok());

    const auto all = render::collect_building_figures(world, buildings, figures);
    std::vector<render::NightLight> lights;
    render::WorldView view = render::fit_view(render::WorldView{}, world);
    render::night_lights(world, view, all, 0, lights);
    REQUIRE(lights.size() == 1);
    const auto [x, y] = render::text_figure_point(view, 5.0 + 8.5, 5.0 + 8.5, 1.0);
    CHECK(lights[0].x == x);  // the house with the tree behind it
    CHECK(lights[0].y == y);
    view.rotation = 2;  // turned round, the other tree stands in front
    render::night_lights(world, view, all, 0, lights);
    REQUIRE(lights.size() == 1);
    const auto [x2, y2] = render::text_figure_point(view, 5.0 + 2.5, 5.0 + 2.5, 1.0);
    CHECK(lights[0].x == x2);
    CHECK(lights[0].y == y2);
}
