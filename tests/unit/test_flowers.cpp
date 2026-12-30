// SPDX-License-Identifier: GPL-3.0-or-later
// The flowers of spring on the meadows beside forests and rivers (render::FlowerSource).

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

#include "../test_framework.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/render/animation_clock.hpp"
#include "o1602/render/flowers.hpp"
#include "o1602/render/season_fade.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/sim/world.hpp"

using namespace o1602;
using render::FlowerSource;
using render::FlowerTable;
using render::kFlowerPeriod;
using render::kFlowerSteps;
using render::Season;

namespace {

constexpr std::uint32_t kMeadow = 22702;
constexpr std::uint32_t kDry = 22707;
constexpr std::uint32_t kField = 21302;
constexpr std::uint32_t kSapling = 21303;
constexpr std::uint32_t kTree = 21304;
constexpr std::uint32_t kFirstFlower = 1000;
constexpr std::int32_t kSide = 16;

/// Open sea, a meadow, dry land, a ripe field and a forest, growing and grown.
assets::BuildingTable make_table() {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}, {"HAUS_PRODTYP", 2}};
    const auto doc = assets::cod::parse(
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 21201\n  Gfx: 10\n  Size: 1, 1\n  Kind: 19\n"
        "  @Nummer: +1\n  Id: 22702\n  Gfx: 100\n  Size: 1, 1\n  Kind: 11\n"
        "  @Nummer: +1\n  Id: 22707\n  Gfx: 110\n  Size: 1, 1\n  Kind: 11\n"
        "  @Nummer: +1\n  Id: 21302\n  Gfx: 130\n  Size: 1, 1\n  Kind: 10\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 40\n  EndObj\n"
        "  @Nummer: +1\n  Id: 21303\n  Gfx: 140\n  Size: 1, 1\n  Kind: 10\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n    Ware: 0\n  EndObj\n"
        "  @Nummer: +1\n  Id: 21304\n  Gfx: 120\n  Size: 1, 1\n  Kind: 10\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 53\n  EndObj\n"
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// An island of `ground` at (4, y), `planted` on it at (8, 8) of its tiles.
sim::World make_world(const assets::BuildingTable& table, std::uint32_t y, std::uint32_t ground,
                      std::uint32_t planted = kTree) {
    sim::World world{60, 80};
    sim::IslandMap map(kSide, kSide);
    for (std::int32_t ty = 0; ty < kSide; ++ty) {
        for (std::int32_t tx = 0; tx < kSide; ++tx) {
            REQUIRE(map.place(*table.by_id(tx == 8 && ty == 8 ? planted : ground), tx, ty, 0, 0).ok());
        }
    }
    map.capture_ground();
    REQUIRE(world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 4, y}).ok());
    return world;
}

/// The flowers' pictures drawn for the whole world, sorted.
std::vector<std::uint32_t> drawn(const sim::World& world, const assets::BuildingTable& table,
                                 const FlowerTable* flowers, float progress = 1.0F, std::uint8_t rotation = 0,
                                 const render::SpriteTints* placing = nullptr, const FlowerTable* tropical = nullptr) {
    const render::AnimationClock clock(table);
    render::WorldView view;
    view.zoom = render::Zoom::Large;
    view.world_width = world.width();
    view.world_height = world.height();
    view.rotation = rotation;
    render::Viewport all;
    render::world_pixel_size(view, all.width, all.height);
    render::WorldLayers layers;
    layers.extent = render::SpriteExtent{64, 32};
    layers.flowers = flowers;
    layers.tropical_flowers = tropical;
    layers.season_progress = progress;
    layers.sprite_checker = placing;
    std::vector<render::DrawCommand> commands;
    render::build_world_draw_list(world, table, clock, view, all, layers, commands);
    std::vector<std::uint32_t> out;
    for (const render::DrawCommand& c : commands) {
        if (c.sprite >= kFirstFlower && !c.overlay()) {
            out.push_back(c.sprite - kFirstFlower);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace

TEST_CASE("flowers: pictures at every zoom level, opaque and close to their tile") {
    for (const render::Zoom zoom : {render::Zoom::Large, render::Zoom::Medium, render::Zoom::Small}) {
        const FlowerSource source(zoom, true);
        const FlowerTable table = source.table(kFirstFlower, Season::Spring);
        REQUIRE(source.count() == kFlowerPeriod * kFlowerPeriod * render::kFlowerPictures);
        std::size_t flowery = 0;
        for (std::uint32_t i = 0; i < source.count(); ++i) {
            std::uint32_t w = 0;
            std::uint32_t h = 0;
            source.size(i, w, h);
            std::vector<std::uint8_t> rgba;
            CHECK(source.pixels(i, rgba) == (w != 0));
            CHECK(table.drawn[i] == (w != 0));
            CHECK(rgba.size() == std::size_t{w} * h * 4);
            for (std::size_t p = 3; p < rgba.size(); p += 4) {
                CHECK((rgba[p] == 0 || rgba[p] == 255));
            }
            if (w != 0) {
                ++flowery;
                const std::int32_t left = table.offsets[i].x;
                CHECK(left >= -4);
                CHECK(left + static_cast<std::int32_t>(w) <= render::tile_width(zoom) + 4);
                CHECK(table.offsets[i].y <= 4);
                CHECK(table.offsets[i].y - static_cast<std::int32_t>(h) >= -render::tile_height(zoom) - 4);
            }
        }
        CHECK(flowery > source.count() / 4);
        CHECK(flowery < source.count());
    }
}

TEST_CASE("flowers: outside a change of season only full bloom is made") {
    const FlowerSource still(render::Zoom::Large, false);
    const FlowerSource changing(render::Zoom::Large, true);
    std::vector<std::uint8_t> a;
    std::vector<std::uint8_t> b;
    for (std::uint32_t i = 0; i < still.count(); ++i) {
        const std::uint32_t step = i % render::kFlowerPictures + 1;
        const bool made = still.pixels(i, a);
        if (step < kFlowerSteps) {
            CHECK(!made);
        } else {
            CHECK(made == changing.pixels(i, b));
            CHECK((!made || a == b));
        }
    }
}

TEST_CASE("flowers: they come up after the snow and wither into summer, each tile in its own time") {
    std::vector<bool> seen(kFlowerSteps + 1, false);
    for (std::uint32_t place = 0; place < 300; ++place) {
        const std::uint32_t x = place * 7 % 500;
        const std::uint32_t y = place;
        CHECK(render::flower_step(Season::Spring, 0.0F, x, y) == 0);
        CHECK(render::flower_step(Season::Spring, 1.0F, x, y) == kFlowerSteps);
        CHECK(render::flower_step(Season::Summer, 0.0F, x, y) == kFlowerSteps);
        CHECK(render::flower_step(Season::Summer, 1.0F, x, y) == 0);
        CHECK(render::flower_step(Season::Autumn, 0.5F, x, y) == 0);
        std::uint32_t up = 0;
        std::uint32_t left = kFlowerSteps;
        for (int p = 0; p <= 50; ++p) {
            const float progress = static_cast<float>(p) / 50.0F;
            const std::uint32_t spring = render::flower_step(Season::Spring, progress, x, y);
            const std::uint32_t summer = render::flower_step(Season::Summer, progress, x, y);
            CHECK(spring >= up);
            CHECK(summer <= left);
            if (spring > 0) {
                CHECK(render::season_share(render::SeasonTurn::Patches, progress, x + 0.5, y + 0.5) == 1.0F);
            }
            up = spring;
            left = summer;
        }
        seen[render::flower_step(Season::Summer, 0.55F, x, y)] = true;
    }
    CHECK(std::count(seen.begin(), seen.end(), true) > 1);
}

TEST_CASE("flowers: the tropics' blossoms come up into the rainy season and wither into autumn") {
    for (std::uint32_t place = 0; place < 300; ++place) {
        const std::uint32_t x = place * 7 % 500;
        const auto step = [&](Season season, float progress) {
            return render::flower_step(season, progress, x, place, true);
        };
        CHECK(step(Season::Summer, 0.0F) == 0);
        CHECK(step(Season::Summer, 0.4F) == 0);  // the grass is still dry
        CHECK(step(Season::Summer, 1.0F) == kFlowerSteps);
        CHECK(step(Season::Autumn, 0.0F) == kFlowerSteps);
        CHECK(step(Season::Autumn, 1.0F) == 0);
        CHECK(step(Season::Winter, 1.0F) == 0);
        CHECK(step(Season::Spring, 1.0F) == 0);
    }
    CHECK(FlowerSource(render::Zoom::Large, false, true).table(kFirstFlower, Season::Summer).tropical);
}

TEST_CASE("flowers: blossoms on the southern islands of a southern climate only") {
    const auto table = make_table();
    const FlowerTable spring = FlowerSource(render::Zoom::Large, true).table(kFirstFlower, Season::Spring);
    const FlowerTable blossoms = FlowerSource(render::Zoom::Large, true, true).table(kFirstFlower, Season::Summer);
    for (const bool south : {false, true}) {
        for (const std::uint8_t climate : {assets::climate::kNorth, assets::climate::kSouth}) {
            sim::World world = make_world(table, south ? 60 : 4, kMeadow);
            world.island(0).header.climate = climate;
            CHECK(drawn(world, table, &spring).empty() == south);
            CHECK(drawn(world, table, nullptr, 1.0F, 0, nullptr, &blossoms).empty() ==
                  !(south && climate == assets::climate::kSouth));
        }
    }
}

TEST_CASE("flowers: on the meadow beside a forest, thin a tile further, none beyond") {
    const auto table = make_table();
    const FlowerSource source(render::Zoom::Large, true);
    const FlowerTable flowers = source.table(kFirstFlower, Season::Spring);
    const sim::World world = make_world(table, 4, kMeadow);
    std::vector<std::uint32_t> expected;
    for (std::int32_t dy = -2; dy <= 2; ++dy) {
        for (std::int32_t dx = -2; dx <= 2; ++dx) {
            const int far = std::max(std::abs(dx), std::abs(dy));
            const std::uint32_t picture = FlowerTable::picture(
                static_cast<std::uint32_t>(12 + dx), static_cast<std::uint32_t>(12 + dy), kFlowerSteps, far == 2);
            if (far != 0 && flowers.drawn[picture]) {
                expected.push_back(picture);
            }
        }
    }
    std::sort(expected.begin(), expected.end());
    REQUIRE(!expected.empty());
    for (std::uint8_t rotation = 0; rotation < 4; ++rotation) {
        CHECK(drawn(world, table, &flowers, 1.0F, rotation) == expected);
    }
    CHECK(drawn(world, table, &flowers, 0.0F).empty());  // still under the snow
    CHECK(drawn(world, table, nullptr).empty());
    const FlowerTable none;
    CHECK(drawn(world, table, &none).empty());
}

TEST_CASE("flowers: none on dry land nor on the southern islands, which know no snow") {
    const auto table = make_table();
    const FlowerSource source(render::Zoom::Large, false);
    const FlowerTable flowers = source.table(kFirstFlower, Season::Spring);
    CHECK(drawn(make_world(table, 4, kDry), table, &flowers).empty());
    CHECK(!drawn(make_world(table, 20, kMeadow), table, &flowers).empty());
    CHECK(drawn(make_world(table, 52, kMeadow), table, &flowers).empty());
}

TEST_CASE("flowers: beside trees young and old, not beside fields nor trees only being placed") {
    const auto table = make_table();
    const FlowerSource source(render::Zoom::Large, false);
    const FlowerTable flowers = source.table(kFirstFlower, Season::Spring);
    const sim::World trees = make_world(table, 4, kMeadow, kTree);
    CHECK(!drawn(trees, table, &flowers).empty());
    CHECK(!drawn(make_world(table, 4, kMeadow, kSapling), table, &flowers).empty());
    CHECK(drawn(make_world(table, 4, kMeadow, kField), table, &flowers).empty());
    render::SpriteTints placing;
    placing.tiles = {{12, 12}};
    CHECK(drawn(trees, table, &flowers, 1.0F, 0, &placing).empty());
}
