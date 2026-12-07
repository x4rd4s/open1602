// SPDX-License-Identifier: GPL-3.0-or-later
// The darkness over the unexplored map (render::MapVeil, Rules::map_visibility).

#include <algorithm>
#include <array>

#include "../test_framework.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/render/animation_clock.hpp"
#include "o1602/render/map_veil.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/sim/vision.hpp"
#include "o1602/sim/world.hpp"

using namespace o1602;

namespace {

/// Open sea (Kind 19) and a land tile.
assets::BuildingTable make_table() {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}, {"HAUS_PRODTYP", 2}};
    const auto doc = assets::cod::parse(
        "Objekt: HAUS\n"
        "  @Nummer: 0\n"
        "  Id: 21201\n  Gfx: 10\n  Size: 1, 1\n  Kind: 19\n"
        "  AnimAnz: 4\n  AnimAdd: 1\n  AnimTime: 100\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 9\n  EndObj\n"
        "  @Nummer: +1\n"
        "  Id: 20101\n  Gfx: 100\n  Size: 1, 1\n  Kind: 11\n"
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// Sea of 60 x 40, a human (0) with a ship at (10, 10), an island of land 6 x 4 at (30, 20).
struct Map {
    assets::BuildingTable table = make_table();
    sim::World world{60, 40};
    sim::Vision vision;

    Map() {
        std::vector<sim::Player> players(2);
        players[0].role = sim::PlayerRole::Human;
        players[1].role = sim::PlayerRole::Computer;
        world.set_players(players);
        sim::IslandMap map(6, 4);
        for (std::int32_t y = 0; y < 4; ++y) {
            for (std::int32_t x = 0; x < 6; ++x) {
                REQUIRE(map.place(*table.by_id(20101), x, y, 0, 0).ok());
            }
        }
        map.capture_ground();
        REQUIRE(world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 30, 20}).ok());
        world.add_ship(sim::make_ship("Ship", 10, 10, 23, 0));
        vision.reset(world, sim::MapVisibility::Explored);
    }
};

}  // namespace

TEST_CASE("map veil: unexplored black, explored as it is") {
    Map m;
    render::MapVeil veil;
    CHECK(veil.brightness(m.world, 50, 30) == 255);  // follows nothing: nothing veiled
    veil.set(&m.vision, 0);
    veil.update(m.world, 0);
    CHECK(veil.active(m.world));
    CHECK(veil.brightness(m.world, 10, 10) == 255);
    CHECK(veil.brightness(m.world, 50, 30) == 0);
    CHECK(!veil.explored(m.world, 50, 30));
    CHECK(veil.brightness(m.world, 20, 10) == 255);  // the circle's last tile
    CHECK(veil.brightness(m.world, 21, 10) == 0);    // the first beyond it
    CHECK(veil.brightness(m.world, 32, 21) == 0);    // an island not discovered
    // A computer player and a spectator see all.
    veil.set(&m.vision, 1);
    CHECK(!veil.active(m.world));
    CHECK(veil.brightness(m.world, 50, 30) == 255);
    veil.set(&m.vision, sim::kNoPlayer);
    CHECK(veil.explored(m.world, 50, 30));
}

TEST_CASE("map veil: an explored island is revealed by a wave from the ship, the islands known at the start at once") {
    Map m;
    render::MapVeil veil;
    veil.set(&m.vision, 0);
    veil.update(m.world, 1000);
    m.world.island(0).explore(0);
    m.vision.update(m.world);
    veil.update(m.world, 2000);
    CHECK(veil.explored(m.world, 32, 21));
    // At first only a faint light, the side near the ship before the far side.
    CHECK(veil.brightness(m.world, 30, 20) == render::MapVeil::kWaveDark);
    veil.update(m.world, 3500);  // the ship lies far off: the wave reaches the island late
    const std::uint8_t near = veil.brightness(m.world, 30, 20);
    const std::uint8_t far = veil.brightness(m.world, 35, 23);
    CHECK(near > far);
    veil.update(m.world, 2000 + render::MapVeil::kWaveMs + render::MapVeil::kFadeMs);
    CHECK(veil.brightness(m.world, 30, 20) == 255);
    CHECK(veil.brightness(m.world, 35, 23) == 255);

    // A game shown anew: what is discovered then shows at once.
    render::MapVeil fresh;
    fresh.set(&m.vision, 0);
    fresh.update(m.world, 0);
    CHECK(fresh.brightness(m.world, 32, 21) == 255);
}

TEST_CASE("map veil: of an island sailed past only what the ship saw shows, the wave leaves it bright") {
    Map m;
    render::MapVeil veil;
    veil.set(&m.vision, 0);
    veil.update(m.world, 1000);
    m.world.ships().front().x = 25;
    m.world.ships().front().y = 21;
    m.world.island(0).discover(0);  // as a ship coming close does
    m.vision.update(m.world);
    veil.update(m.world, 2000);
    CHECK(veil.brightness(m.world, 31, 21) == 255);
    CHECK(veil.brightness(m.world, 35, 23) == 0);
    m.world.island(0).explore(0);
    m.vision.update(m.world);
    veil.update(m.world, 3000);
    CHECK(veil.brightness(m.world, 31, 21) == 255);  // seen before: no flicker
    CHECK(veil.brightness(m.world, 35, 23) == render::MapVeil::kWaveDark);
}

TEST_CASE("map veil: the world renderer draws the unexplored black, the edge shaded softly") {
    Map m;
    render::MapVeil veil;
    veil.set(&m.vision, 0);
    veil.update(m.world, 0);
    const render::AnimationClock clock(m.table);
    render::WorldView view;
    view.zoom = render::Zoom::Small;
    render::Viewport all;
    render::world_pixel_size(view, all.width, all.height);
    render::WorldLayers layers;
    layers.extent = render::SpriteExtent{16, 8};
    layers.local_player = 0;
    std::size_t soft = 0;
    std::size_t even = 0;
    const auto drawn = [&](const render::MapVeil* v) {
        layers.veil = v;
        std::vector<render::DrawCommand> commands;
        render::build_world_draw_list(m.world, m.table, clock, view, all, layers, commands);
        std::size_t black = 0;
        soft = 0;
        even = 0;
        for (const auto& c : commands) {
            const auto [lo, hi] = std::minmax_element(c.shade.begin(), c.shade.end());
            black += *hi == 0 ? 1 : 0;
            soft += *hi > *lo ? 1 : 0;                // a corner lighter than another: the soft edge
            even += *hi == *lo && *hi < 255 ? 1 : 0;  // darkened evenly
        }
        CHECK(black == 0);  // all black on the black ground: left out
        return commands.size();
    };
    const std::size_t whole = drawn(nullptr);
    CHECK(whole >= std::size_t{60} * 40);
    CHECK(soft == 0);
    const std::size_t veiled = drawn(&veil);
    CHECK(veiled < whole / 2);  // most of the map is black, not drawn
    CHECK(veiled > 20);         // the ship's circle
    CHECK(soft > 20);           // the circle's edge, all round
    CHECK(even == 0);           // unexplored or seen, nothing between
}

TEST_CASE("map veil: in the fog of war the explored is half dark, its tiles as last seen") {
    Map m;
    m.world.island(0).discover(0);
    m.vision.reset(m.world, sim::MapVisibility::Fog);
    render::MapVeil veil;
    veil.set(&m.vision, 0);
    veil.update(m.world, 0);
    CHECK(veil.brightness(m.world, 10, 10) == 255);
    CHECK(veil.visible(m.world, 10, 10));
    CHECK(!veil.visible(m.world, 32, 21));
    CHECK(veil.brightness(m.world, 33, 22) == render::MapVeil::kFog);  // a discovered island not seen now
    // The ship sails on: its old place lies in the fog.
    m.world.ships().front().x = 15;
    m.vision.update(m.world);
    CHECK(veil.brightness(m.world, 4, 10) == render::MapVeil::kFog);
    CHECK(veil.brightness(m.world, 5, 10) == 255);

    // A building torn down in the fog is still drawn; another player's ship there is not.
    const render::AnimationClock clock(m.table);
    render::WorldView view;
    view.zoom = render::Zoom::Small;
    render::Viewport all;
    render::world_pixel_size(view, all.width, all.height);
    render::WorldLayers layers;
    layers.extent = render::SpriteExtent{16, 8};
    layers.local_player = 0;
    layers.veil = &veil;
    m.world.island(0).map.set_top_cell(2, 1, sim::MapCell{});
    const auto land = [&] {
        std::vector<render::DrawCommand> commands;
        render::build_world_draw_list(m.world, m.table, clock, view, all, layers, commands);
        std::size_t n = 0;
        for (const auto& c : commands) {
            n += c.sprite == 100 ? 1 : 0;
        }
        return n;
    };
    CHECK(land() == 6 * 4);
    {
        // Where the ship was: half dark, the sprites of tiles amid it evenly.
        std::vector<render::DrawCommand> commands;
        render::build_world_draw_list(m.world, m.table, clock, view, all, layers, commands);
        const auto even_fog = std::count_if(commands.begin(), commands.end(), [](const render::DrawCommand& c) {
            return c.shade == std::array<std::uint8_t, 4>{render::MapVeil::kFog, render::MapVeil::kFog,
                                                          render::MapVeil::kFog, render::MapVeil::kFog};
        });
        CHECK(even_fog > 0);
    }
    {
        // A preview's tiles show the map as it is now, even in the fog.
        render::SpriteTints preview;
        preview.tiles = {{32, 21}};
        layers.sprite_checker = &preview;
        CHECK(land() == 6 * 4 - 1);
        layers.sprite_checker = nullptr;
        layers.sprite_tints = &preview;
        CHECK(land() == 6 * 4 - 1);
        layers.sprite_tints = nullptr;
    }
    m.world.ships().front().x = 32;  // sails there: sees it as it is
    m.world.ships().front().y = 21;
    m.vision.update(m.world);
    CHECK(land() == 6 * 4 - 1);
}
