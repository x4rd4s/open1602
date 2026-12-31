// SPDX-License-Identifier: GPL-3.0-or-later
// The build tool: the building list, and the orders a click or a drag gives (engine/app/menus/src/build_tool.hpp).

#include <algorithm>
#include <set>
#include <tuple>

#include "../test_framework.hpp"
#include "build_tool.hpp"

#include "o1602/assets/cod_parser.hpp"
#include "o1602/sim/ship.hpp"

using namespace o1602;

namespace {

constexpr std::uint32_t kGround = 20101;
constexpr std::uint32_t kRoad = 20401;
constexpr std::uint32_t kTree = 20202;
constexpr std::uint32_t kField = 21301;
constexpr std::uint32_t kKontor = 22001;
constexpr std::uint32_t kKontor2 = 22002;
constexpr std::uint32_t kHouse = 20899;
constexpr std::uint32_t kDwelling = 20605;
constexpr std::uint32_t kDwelling2 = 20610;
constexpr std::uint32_t kPier = 21073;
constexpr std::uint32_t kStoneWall = 22501;
constexpr std::uint32_t kMonument = 20851;
constexpr std::uint32_t kGrain = 21305;
constexpr std::uint32_t kGrainRipe = 21306;
constexpr std::uint32_t kFarm = 21401;
constexpr std::uint32_t kGrownHouse = 20606;
constexpr std::uint32_t kRoadCross = 20402;
constexpr std::uint32_t kDirtRoad = 20411;
constexpr std::uint32_t kWoodBridge = 21601;
constexpr std::uint32_t kStoneBridge = 21603;
constexpr std::uint32_t kRiver = 20105;
constexpr std::uint32_t kBeach = 21012;
constexpr std::uint32_t kBeachCorner = 21040;
constexpr std::uint32_t kBeachRuin = 21090;
constexpr std::uint32_t kBeachWall = 22541;
constexpr std::uint32_t kSea = 21201;

assets::BuildingTable make_buildings() {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: HAUS\n"
        // Ground: no cost, never in the list.
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n"
        "  @Nummer: 1\n  Id: 20401\n  Kind: 1\n  Gfx: 4\n  Baugfx: 30\n  Size: 1, 1\n  KreuzBase: 1\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 5\n  EndObj\n"
        // A tree in three variants one record apart.
        "  @Nummer: 2\n  Id: 20202\n  Kind: 10\n  Gfx: 8\n  Baugfx: 20\n  Size: 1, 1\n  RandAnz: 3\n  RandAdd: 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 5\n  EndObj\n"
        "  @Nummer: 3\n  Id: 20203\n  Kind: 10\n  Gfx: 9\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n  EndObj\n"
        "  @Nummer: 4\n  Id: 20204\n  Kind: 10\n  Gfx: 10\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n  EndObj\n"
        "  @Nummer: 5\n  Id: 21301\n  Kind: 10\n  Gfx: 41\n  Baugfx: 10\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 5\n  EndObj\n"
        "  @Nummer: 6\n  Id: 22002\n  Kind: 35\n  Gfx: 26\n  Baugfx: 41\n  Size: 2, 3\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 200\n  EndObj\n"
        "  @Nummer: 7\n  Id: 22001\n  Kind: 35\n  Gfx: 20\n  Baugfx: 40\n  Size: 2, 3\n"
        "  Objekt: HAUS_BAUKOST\n    Werkzeug: 3\n    Holz: 4\n    Money: 100\n  EndObj\n"
        // A house without a menu icon: not in the list.
        "  @Nummer: 8\n  Id: 20899\n  Kind: 14\n  Gfx: 36\n  Size: 2, 2\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 10\n  EndObj\n"
        // A dwelling (WOHNUNG) and a pier: the History Edition's „Mehrfachplatzierung“.
        "  @Nummer: 9\n  Id: 20605\n  Kind: 14\n  Gfx: 50\n  Baugfx: 50\n  Size: 2, 2\n  RandAnz: 2\n  RandAdd: 9\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Holz: 3\n    Money: 20\n  EndObj\n"
        "  @Nummer: 10\n  Id: 21073\n  Kind: 30\n  Gfx: 54\n  Baugfx: 51\n  Size: 1, 1\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 15\n  EndObj\n"
        // The stone wall: Baugfx 0 is the first icon of its set, not none.
        "  @Nummer: 11\n  Id: 22501\n  Kind: 4\n  Gfx: 56\n  Baugfx: 0\n  Size: 1, 1\n  KreuzBase: 11\n"
        "  Objekt: HAUS_BAUKOST\n    Ziegel: 2\n    Money: 18\n  EndObj\n"
        // The monument: no cost (an allowance unlocks it), but the build menu lists it.
        "  @Nummer: 12\n  Id: 20851\n  Kind: 14\n  Gfx: 60\n  Baugfx: 60\n  Size: 1, 1\n"
        // A grain field growing and ripe, and the farm that harvests it (the copy tool).
        "  @Nummer: 13\n  Id: 21305\n  Kind: 10\n  Gfx: 70\n  Baugfx: 12\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 5\n  EndObj\n"
        "  @Nummer: 14\n  Id: 21306\n  Kind: 10\n  Gfx: 71\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 45\n  EndObj\n"
        "  @Nummer: 15\n  Id: 21401\n  Kind: 14\n  Gfx: 72\n  Baugfx: 70\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Rohstoff: 45\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 50\n  EndObj\n"
        // A grown house, with an icon and costs as the game's data gives them, and a road crossing
        // (the copy tool and the pipette order the first house and the road).
        "  @Nummer: 16\n  Id: 20606\n  Kind: 14\n  Gfx: 76\n  Baugfx: 52\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 1\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Holz: 3\n    Money: 40\n  EndObj\n"
        "  @Nummer: 17\n  Id: 20402\n  Kind: 1\n  Gfx: 80\n  Size: 1, 1\n  KreuzBase: 1\n"
        // The dwelling's second look, RandAdd records on.
        "  @Nummer: 18\n  Id: 20610\n  Kind: 14\n  Gfx: 82\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Holz: 3\n    Money: 20\n  EndObj\n"
        // A dirt road, the two bridges (the stone one with a level to reach) and a river.
        "  @Nummer: 19\n  Id: 20411\n  Kind: 1\n  Gfx: 90\n  Baugfx: 31\n  Size: 1, 1\n  KreuzBase: 19\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 1\n  EndObj\n"
        "  @Nummer: 20\n  Id: 21601\n  Kind: 18\n  Gfx: 91\n  Baugfx: 32\n  Size: 1, 1\n"
        "  Objekt: HAUS_BAUKOST\n    Holz: 1\n    Money: 5\n  EndObj\n"
        "  @Nummer: 21\n  Id: 21603\n  Kind: 18\n  Gfx: 92\n  Baugfx: 33\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Bauinfra: 3\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Ziegel: 1\n    Money: 5\n  EndObj\n"
        "  @Nummer: 22\n  Id: 20105\n  Kind: 16\n  Gfx: 93\n  Size: 1, 1\n"
        // The coast: beach, its corner and a ruin on it, a wall standing there, the sea.
        "  @Nummer: 23\n  Id: 21012\n  Kind: 23\n  Gfx: 94\n  Size: 1, 1\n"
        "  @Nummer: 24\n  Id: 21040\n  Kind: 25\n  Gfx: 95\n  Size: 1, 1\n"
        "  @Nummer: 25\n  Id: 21090\n  Kind: 29\n  Gfx: 96\n  Size: 1, 1\n"
        "  @Nummer: 26\n  Id: 22541\n  Kind: 5\n  Gfx: 97\n  Size: 1, 1\n"
        "  @Nummer: 27\n  Id: 21201\n  Kind: 19\n  Gfx: 98\n  Size: 1, 1\n"
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// One island of ground at (10, 10), 20 x 20 tiles; player 0 has ships at both ends of the map.
struct Map {
    assets::BuildingTable buildings = make_buildings();
    sim::World world{100, 100};

    Map() {
        sim::IslandMap map(20, 20);
        for (std::int32_t y = 0; y < 20; ++y) {
            for (std::int32_t x = 0; x < 20; ++x) {
                REQUIRE(map.place(*buildings.by_id(kGround), x, y, 0, 0).ok());
            }
        }
        map.capture_ground();
        REQUIRE(world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 10, 10}).ok());
        world.set_players(std::vector<sim::Player>(2));
        world.add_ship(sim::make_ship("Near", 9, 9, 12, 0));
        world.add_ship(sim::make_ship("Far", 90, 90, 12, 0));
        world.add_ship(sim::make_ship("Foreign", 10, 10, 12, 1));
    }
    [[nodiscard]] std::uint32_t ship(std::size_t i) const { return world.ships()[i].id; }
};

}  // namespace

TEST_CASE("build tool: the list holds what the build menu offers, in its order") {
    const assets::BuildingTable buildings = make_buildings();
    app::BuildTool tool(buildings);
    CHECK(tool.mode() == app::BuildTool::Mode::Off);
    CHECK(tool.selected()->id == kStoneWall);
    std::vector<std::uint32_t> order;
    for (const assets::BuildingType* b : tool.buildings()) {
        order.push_back(b->id);
    }
    // By menu icon; ground, tree variants and the house without an icon are left out.
    // The monument costs nothing but is in the menu (#7: picking it kept the building before).
    const std::vector<std::uint32_t> expected{kStoneWall, kField,      kGrain,       kTree,     kRoad,
                                              kDirtRoad,  kWoodBridge, kStoneBridge, kKontor,   kKontor2,
                                              kDwelling,  kPier,       kGrownHouse,  kMonument, kFarm};
    CHECK(order == expected);
    CHECK(tool.select(kMonument));
    CHECK(tool.selected()->id == kMonument);
    CHECK(tool.select(kRoad));
    CHECK(tool.selected()->id == kRoad);
    CHECK(!tool.select(kHouse));
    CHECK(!tool.select(kGround));
    tool.rotate(-1);
    CHECK(tool.rotation() == 3);
    tool.rotate(2);
    CHECK(tool.rotation() == 1);
}

TEST_CASE("build tool: no order unless the matching mode is on") {
    const Map m;
    app::BuildTool tool(m.buildings);
    const app::BuildTool::Spot spot{0, 3, 4};
    CHECK(!tool.build_order(m.world, 0, spot).has_value());
    CHECK(!tool.demolish_order(0, spot).has_value());
    tool.set_mode(app::BuildTool::Mode::Demolish);
    CHECK(!tool.build_order(m.world, 0, spot).has_value());
    tool.press({0, 1, 8});
    const auto demolish = tool.demolish_order(0, spot);
    REQUIRE(demolish.has_value());
    CHECK(demolish->from.x == 1);
    CHECK(demolish->from.y == 8);
    CHECK(demolish->to.x == 3);
    CHECK(demolish->to.y == 4);
    // Changing the mode ends the drag.
    tool.set_mode(app::BuildTool::Mode::Build);
    CHECK(!tool.dragging());
}

TEST_CASE("build tool: blueprint mode orders the same buildings as blueprints, and outlives a change of tool") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kField));
    CHECK(!tool.blueprint());
    tool.set_blueprint(true);
    tool.press({0, 7, 2});
    const auto build = tool.build_order(m.world, 0, {0, 5, 4});
    const auto blueprints = tool.blueprint_order(m.world, 0, {0, 5, 4});
    REQUIRE(build.has_value());
    REQUIRE(blueprints.has_value());
    CHECK(blueprints->kind == sim::BlueprintOrder::Kind::Place);
    CHECK(blueprints->island == build->island);
    REQUIRE(blueprints->items.size() == build->items.size());
    CHECK(blueprints->items.back().x == build->items.back().x);
    tool.set_mode(app::BuildTool::Mode::Copy);
    CHECK(tool.blueprint());
}

TEST_CASE("build tool: with the setting on, what cannot be paid becomes a blueprint, but never a Kontor") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    for (const bool on : {false, true}) {
        tool.set_unpaid_blueprints(on);
        for (const std::uint32_t id : {kRoad, kField, kDwelling, kKontor}) {
            REQUIRE(tool.select(id));
            const auto order = tool.build_order(m.world, 0, {0, 5, 4});
            REQUIRE(order.has_value());
            CHECK(order->skip_unpaid == (on && id != kKontor));
            CHECK(order->unpaid_as_blueprints == (on && id != kKontor));
        }
    }
}

TEST_CASE("build tool: a field is dragged over a rectangle, a click places one") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kField));
    auto click = tool.build_order(m.world, 0, {0, 5, 5});
    REQUIRE(click.has_value());
    REQUIRE(click->items.size() == 1);
    CHECK(click->items[0].x == 5);
    tool.press({0, 7, 2});
    CHECK(tool.hatched_drag());
    const auto drag = tool.build_order(m.world, 0, {0, 5, 4});
    REQUIRE(drag.has_value());
    CHECK(drag->items.size() == 9);  // x 5..7, y 2..4
    CHECK(drag->player == 0);
    CHECK(!drag->ship.has_value());
    tool.release();
    CHECK(!tool.dragging());
}

TEST_CASE("build tool: houses are dragged out side by side, piers along a line, as in the History Edition") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kDwelling));
    tool.press({0, 6, 3});
    CHECK(tool.multi_drag());
    CHECK(!tool.hatched_drag());
    // From (6, 3) up and left to (1, 0): 2 x 2 houses in steps of their size, row by row from the start.
    const auto block = tool.build_order(m.world, 0, {0, 1, 0});
    REQUIRE(block.has_value());
    std::vector<std::pair<std::int32_t, std::int32_t>> at;
    for (const sim::BuildItem& item : block->items) {
        CHECK((item.building == kDwelling || item.building == kDwelling2));
        at.emplace_back(item.x, item.y);
    }
    const std::vector<std::pair<std::int32_t, std::int32_t>> expected{{6, 3}, {4, 3}, {2, 3}, {6, 1}, {4, 1}, {2, 1}};
    CHECK(at == expected);
    // A row of piers, one per tile.
    tool.release();
    REQUIRE(tool.select(kPier));
    tool.press({0, 2, 7});
    const auto row = tool.build_order(m.world, 0, {0, 5, 7});
    REQUIRE(row.has_value());
    CHECK(row->items.size() == 4);
    // Piers go along the straight line to the mouse, not over a rectangle (History Edition), on
    // every tile it crosses: no diagonal step past a corner.
    const auto slant = tool.build_order(m.world, 0, {0, 6, 9});
    REQUIRE(slant.has_value());
    at.clear();
    for (const sim::BuildItem& item : slant->items) {
        at.emplace_back(item.x, item.y);
    }
    const std::vector<std::pair<std::int32_t, std::int32_t>> line{{2, 7}, {3, 7}, {3, 8}, {4, 8},
                                                                  {5, 8}, {5, 9}, {6, 9}};
    CHECK(at == line);
}

namespace {

std::vector<std::pair<std::int32_t, std::int32_t>> tiles_of(const std::optional<sim::BuildOrder>& order) {
    std::vector<std::pair<std::int32_t, std::int32_t>> at;
    if (order) {
        for (const sim::BuildItem& item : order->items) {
            at.emplace_back(item.x, item.y);
        }
    }
    return at;
}

}  // namespace

TEST_CASE("build tool: a pier drag keeps every tile the mouse went over, not only the line to it") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kPier));
    // Down, then right, then back up: the corner the mouse turned at stays in the drag.
    tool.press({0, 2, 2});
    tool.drag_to(app::BuildTool::Spot{0, 2, 4});
    tool.drag_to(app::BuildTool::Spot{0, 4, 4});
    tool.drag_to(app::BuildTool::Spot{0, 4, 4});  // the same tile again adds nothing
    const std::vector<std::pair<std::int32_t, std::int32_t>> hook{{2, 2}, {2, 3}, {2, 4}, {3, 4},
                                                                  {4, 4}, {4, 3}, {4, 2}};
    CHECK(tiles_of(tool.build_order(m.world, 0, {0, 4, 2})) == hook);
    // The order is what the preview shows, in blueprints too.
    const auto blueprints = tool.blueprint_order(m.world, 0, {0, 4, 2});
    REQUIRE(blueprints.has_value());
    REQUIRE(blueprints->items.size() == hook.size());
    CHECK(blueprints->items.back().x == 4);
    CHECK(blueprints->items.back().y == 2);
    // Back over the way it came: no tile twice.
    tool.drag_to(app::BuildTool::Spot{0, 4, 2});
    tool.drag_to(app::BuildTool::Spot{0, 4, 4});
    CHECK(tiles_of(tool.build_order(m.world, 0, {0, 2, 4})) == hook);

    // Off the island (the sea, the panel or another island) and back: the two parts stay apart,
    // nothing is laid over what the mouse did not cross.
    tool.release();
    CHECK(!tool.dragging());
    tool.press({0, 1, 1});
    tool.drag_to(app::BuildTool::Spot{0, 2, 1});
    tool.drag_to(std::nullopt);
    tool.drag_to(app::BuildTool::Spot{1, 5, 5});
    tool.drag_to(app::BuildTool::Spot{0, 6, 1});
    const std::vector<std::pair<std::int32_t, std::int32_t>> apart{{1, 1}, {2, 1}, {6, 1}, {7, 1}};
    CHECK(tiles_of(tool.build_order(m.world, 0, {0, 7, 1})) == apart);

    // Letting go, or another mode, forgets the way: the next drag starts anew.
    tool.release();
    tool.press({0, 9, 9});
    CHECK(tiles_of(tool.build_order(m.world, 0, {0, 9, 10})) ==
          (std::vector<std::pair<std::int32_t, std::int32_t>>{{9, 9}, {9, 10}}));
    tool.drag_to(app::BuildTool::Spot{0, 12, 9});
    tool.set_mode(app::BuildTool::Mode::Build);
    CHECK(tiles_of(tool.build_order(m.world, 0, {0, 9, 10})) ==
          (std::vector<std::pair<std::int32_t, std::int32_t>>{{9, 10}}));

    // At most 512 tiles, as the original's drag list: a long drag to and fro over 30 x 30 tiles.
    tool.press({0, 0, 0});
    for (std::int32_t lap = 0; lap < 2; ++lap) {
        for (std::int32_t y = 0; y < 30; ++y) {
            tool.drag_to(app::BuildTool::Spot{0, y % 2 == 0 ? 29 : 0, y});
            tool.drag_to(app::BuildTool::Spot{0, y % 2 == 0 ? 0 : 29, y});
        }
    }
    const auto full = tool.build_order(m.world, 0, {0, 29, 29});
    REQUIRE(full.has_value());
    CHECK(full->items.size() == 512);
    CHECK(full->items.front().x == 0);
    CHECK(full->items.front().y == 0);
}

TEST_CASE("build tool: a pier drag through a corner takes both tiles beside it, whichever way it goes") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kPier));
    tool.press({0, 0, 0});
    const std::vector<std::pair<std::int32_t, std::int32_t>> down{{0, 0}, {1, 0}, {0, 1}, {1, 1},
                                                                  {2, 1}, {1, 2}, {2, 2}};
    CHECK(tiles_of(tool.build_order(m.world, 0, {0, 2, 2})) == down);
    tool.release();
    tool.press({0, 2, 2});
    auto up = tiles_of(tool.build_order(m.world, 0, {0, 0, 0}));
    auto sorted_down = down;
    std::ranges::sort(up);
    std::ranges::sort(sorted_down);
    CHECK(up == sorted_down);
    tool.release();
    // The other diagonal, through motion as well.
    tool.press({0, 2, 0});
    tool.drag_to(app::BuildTool::Spot{0, 1, 1});
    const std::vector<std::pair<std::int32_t, std::int32_t>> slant{{2, 0}, {1, 0}, {2, 1}, {1, 1},
                                                                   {0, 1}, {1, 2}, {0, 2}};
    CHECK(tiles_of(tool.build_order(m.world, 0, {0, 0, 2})) == slant);

    // Picking another building drops the drag: its tiles do not come back with the pier.
    REQUIRE(tool.select(kDwelling));
    CHECK(!tool.dragging());
    REQUIRE(tool.select(kPier));
    CHECK(tiles_of(tool.build_order(m.world, 0, {0, 0, 2})) ==
          (std::vector<std::pair<std::int32_t, std::int32_t>>{{0, 2}}));
}

TEST_CASE("build tool: only a pier drag follows the mouse; houses, fields and roads keep their shapes") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kField));
    tool.press({0, 2, 2});
    tool.drag_to(app::BuildTool::Spot{0, 9, 9});
    CHECK(tool.build_order(m.world, 0, {0, 3, 3})->items.size() == 4);
    tool.release();
    REQUIRE(tool.select(kDwelling));
    tool.press({0, 2, 2});
    tool.drag_to(app::BuildTool::Spot{0, 9, 9});
    CHECK(tool.build_order(m.world, 0, {0, 3, 3})->items.size() == 1);
    tool.release();
    REQUIRE(tool.select(kRoad));
    tool.press({0, 2, 2});
    tool.drag_to(app::BuildTool::Spot{0, 2, 9});
    CHECK(tiles_of(tool.build_order(m.world, 0, {0, 4, 2})) ==
          (std::vector<std::pair<std::int32_t, std::int32_t>>{{2, 2}, {3, 2}, {4, 2}}));
    tool.release();
    // A click with a pier: one.
    REQUIRE(tool.select(kPier));
    CHECK(tiles_of(tool.build_order(m.world, 0, {0, 5, 5})) ==
          (std::vector<std::pair<std::int32_t, std::int32_t>>{{5, 5}}));
}

TEST_CASE("build tool: a road with two clicks keeps its start after the first") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kRoad));
    tool.press({0, 2, 2});
    CHECK(!tool.anchor({0, 4, 2}));  // a drag: built as before
    CHECK(tool.anchor({0, 2, 2}));   // a click: the start stays
    CHECK(tool.anchored());
    CHECK(!tool.anchor({0, 2, 2}));  // the second click builds
    CHECK(tiles_of(tool.build_order(m.world, 0, {0, 4, 2})) ==
          (std::vector<std::pair<std::int32_t, std::int32_t>>{{2, 2}, {3, 2}, {4, 2}}));
    tool.release();
    CHECK(!tool.anchored());
    tool.press({0, 2, 2});
    CHECK(!tool.anchored());  // a new press starts a new road
    tool.release();
    // Only roads and walls: a field's click places it.
    REQUIRE(tool.select(kField));
    tool.press({0, 2, 2});
    CHECK(!tool.anchor({0, 2, 2}));
    tool.release();
}

TEST_CASE("build tool: a road laid on a river without a drag becomes a bridge across it") {
    Map m;
    auto& map = m.world.island(0).map;
    for (std::int32_t i = 0; i < 20; ++i) {
        REQUIRE(map.place(*m.buildings.by_id(kRiver), 5, i, 0, 0).ok());  // north to south
    }
    for (std::int32_t i = 10; i < 20; ++i) {
        REQUIRE(map.place(*m.buildings.by_id(kRiver), i, 15, 0, 0).ok());  // west to east
    }
    const assets::BuildingType& dirt = *m.buildings.by_id(kDirtRoad);
    const assets::BuildingType& paved = *m.buildings.by_id(kRoad);
    const auto down = app::road_bridge(map, m.buildings, dirt, 5, 3);
    REQUIRE(down.has_value());
    CHECK((down->building == kWoodBridge && down->x == 5 && down->y == 3 && down->rotation % 2 == 1));
    const auto across = app::road_bridge(map, m.buildings, paved, 14, 15);
    REQUIRE(across.has_value());
    CHECK((across->building == kStoneBridge && across->rotation % 2 == 0));
    CHECK(sim::river_along(map, m.buildings, 5, 3, false));
    CHECK(!sim::river_along(map, m.buildings, 5, 3, true));
    CHECK(sim::river_along(map, m.buildings, 14, 15, true));
    CHECK(!sim::river_along(map, m.buildings, 4, 3, false));  // land
    // Not on land, not for a wall; the paved road replaces a wooden bridge, which keeps its rotation.
    CHECK(!app::road_bridge(map, m.buildings, dirt, 4, 3));
    CHECK(!app::road_bridge(map, m.buildings, *m.buildings.by_id(kStoneWall), 5, 3));
    REQUIRE(map.place(*m.buildings.by_id(kWoodBridge), 5, 3, 3, 0).ok());
    CHECK(!app::road_bridge(map, m.buildings, dirt, 5, 3));
    const auto stone = app::road_bridge(map, m.buildings, paved, 5, 3);
    REQUIRE(stone.has_value());
    CHECK((stone->building == kStoneBridge && stone->rotation == 3));
}

TEST_CASE("build tool: a dragged road gets piers over the shore") {
    // Columns: land to x 4, beach at 5, sea from 6 on.
    Map m;
    auto& map = m.world.island(0).map;
    for (std::int32_t y = 0; y < 20; ++y) {
        REQUIRE(map.place(*m.buildings.by_id(kBeach), 5, y, 0, 0).ok());
        for (std::int32_t x = 6; x < 20; ++x) {
            REQUIRE(map.place(*m.buildings.by_id(kSea), x, y, 0, 0).ok());
        }
    }
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    const auto drag = [&](std::uint32_t building, app::BuildTool::Spot from, app::BuildTool::Spot to) {
        REQUIRE(tool.select(building));
        tool.press(from);
        auto order = tool.build_order(m.world, 0, to);
        tool.release();
        REQUIRE(order.has_value());
        return order->items;
    };
    for (const std::uint32_t road : {kDirtRoad, kRoad}) {
        const auto items = drag(road, {0, 3, 3}, {0, 5, 3});
        REQUIRE(items.size() == 3);
        CHECK(items[0].building == road);
        CHECK(items[1].building == road);
        CHECK((items[2].building == kPier && items[2].x == 5 && items[2].rotation == 0));  // the sea lies east
    }
    // A pier that stands is not built again.
    REQUIRE(map.place(*m.buildings.by_id(kPier), 5, 3, 0, 0).ok());
    CHECK(drag(kDirtRoad, {0, 4, 3}, {0, 5, 3})[1].building == kDirtRoad);  // refused there
    // A click stays a road, and a wall gets no pier.
    CHECK(drag(kDirtRoad, {0, 5, 7}, {0, 5, 7})[0].building == kDirtRoad);
    for (const sim::BuildItem& item : drag(kStoneWall, {0, 4, 7}, {0, 5, 7})) {
        CHECK(item.building == kStoneWall);
    }
}

TEST_CASE("build tool: a dragged road gets bridges over a river") {
    Map m;
    for (std::int32_t y = 0; y < 20; ++y) {
        REQUIRE(m.world.island(0).map.place(*m.buildings.by_id(kRiver), 5, y, 0, 0).ok());
    }
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    const auto over = [&](std::uint32_t road) {
        REQUIRE(tool.select(road));
        tool.press({0, 4, 3});
        const auto order = tool.build_order(m.world, 0, {0, 6, 3});
        tool.release();
        REQUIRE(order.has_value());
        REQUIRE(order->items.size() == 3);
        CHECK(order->items[0].building == road);
        CHECK(order->items[2].building == road);
        CHECK(order->items[1].x == 5);
        if (order->items[1].building != road) {
            CHECK(order->items[1].rotation % 2 == 1);  // the river runs north to south
        }
        return order->items[1].building;
    };
    CHECK(over(kDirtRoad) == kWoodBridge);
    CHECK(over(kRoad) == kWoodBridge);  // stone not unlocked yet
    m.world.player(0)->infra_mask = 1U << 2U;
    CHECK(over(kRoad) == kStoneBridge);
    CHECK(over(kDirtRoad) == kWoodBridge);

    // The paved road replaces a wooden bridge, which keeps its rotation; no other road replaces one.
    auto& map = m.world.island(0).map;
    REQUIRE(map.place(*m.buildings.by_id(kWoodBridge), 5, 3, 3, 0).ok());
    CHECK(over(kRoad) == kStoneBridge);
    CHECK(over(kDirtRoad) == kDirtRoad);  // refused there: the bridge stays
    m.world.player(0)->infra_mask = 0;
    CHECK(over(kRoad) == kRoad);  // no stone bridge yet
    m.world.player(0)->infra_mask = 1U << 2U;
    REQUIRE(map.place(*m.buildings.by_id(kStoneBridge), 5, 3, 3, 0).ok());
    CHECK(over(kRoad) == kRoad);
    CHECK(over(kDirtRoad) == kDirtRoad);
    REQUIRE(map.place(*m.buildings.by_id(kRiver), 5, 3, 0, 0).ok());

    // A click on the river stays a road, and a wall gets no bridge.
    REQUIRE(tool.select(kDirtRoad));
    tool.press({0, 5, 3});
    CHECK(tool.build_order(m.world, 0, {0, 5, 3})->items[0].building == kDirtRoad);
    tool.release();
    REQUIRE(tool.select(kStoneWall));
    tool.press({0, 4, 3});
    const auto wall = tool.build_order(m.world, 0, {0, 6, 3});
    REQUIRE(wall.has_value());
    for (const sim::BuildItem& item : wall->items) {
        CHECK(item.building == kStoneWall);
    }
}

TEST_CASE("build tool: the paved road dragged with Shift paves only the own dirt roads in the rectangle") {
    Map m;
    auto& map = m.world.island(0).map;
    const auto put = [&](std::uint32_t id, std::int32_t x, std::int32_t y, std::uint8_t rotation, sim::PlayerId owner) {
        REQUIRE(map.place(*m.buildings.by_id(id), x, y, rotation, 0, owner).ok());
    };
    put(kDirtRoad, 3, 3, 0, 0);
    put(kDirtRoad, 6, 5, 1, 0);
    put(kDirtRoad, 4, 4, 0, 1);  // another player's
    put(kRoad, 5, 3, 0, 0);      // paved already, the crossing too
    put(kRoadCross, 5, 4, 0, 0);
    put(kStoneWall, 3, 5, 0, 0);
    put(kWoodBridge, 4, 5, 3, 0);
    put(kStoneBridge, 5, 5, 1, 0);
    put(kDirtRoad, 9, 9, 0, 0);  // outside
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kRoad));
    tool.set_pave_area(true);
    const auto drag = [&](app::BuildTool::Spot from, app::BuildTool::Spot to) {
        tool.press(from);
        auto order = tool.build_order(m.world, 0, to);
        tool.release();
        return order;
    };
    // From any corner the same; the wooden bridge stays while the stone one is locked.
    auto order = drag({0, 7, 6}, {0, 2, 2});
    REQUIRE(order.has_value());
    REQUIRE(order->items.size() == 2);
    CHECK((order->items[0].building == kRoad && order->items[0].x == 3 && order->items[0].y == 3));
    CHECK((order->items[1].building == kRoad && order->items[1].x == 6 && order->items[1].y == 5));
    m.world.player(0)->infra_mask = 1U << 2U;
    order = drag({0, 2, 2}, {0, 7, 6});
    REQUIRE(order.has_value());
    REQUIRE(order->items.size() == 3);
    CHECK((order->items[1].building == kStoneBridge && order->items[1].x == 4 && order->items[1].rotation == 3));
    tool.press({0, 2, 2});
    CHECK(tool.blueprint_order(m.world, 0, {0, 7, 6})->items.size() == 3);
    tool.release();
    // Nothing to pave: no order. A click and the dirt road work as without Shift.
    CHECK(!drag({0, 12, 12}, {0, 15, 15}).has_value());
    CHECK(drag({0, 12, 12}, {0, 12, 12})->items.size() == 1);
    REQUIRE(tool.select(kDirtRoad));
    CHECK(drag({0, 12, 12}, {0, 15, 12})->items.size() == 4);
}

TEST_CASE("build tool: a wall dragged with Shift goes on the own beach tiles in the rectangle only") {
    Map m;
    auto& map = m.world.island(0).map;
    const auto put = [&](std::uint32_t id, std::int32_t x, std::int32_t y, sim::PlayerId owner) {
        REQUIRE(map.place(*m.buildings.by_id(id), x, y, 0, 0, owner).ok());
    };
    put(kGround, 4, 3, 0);  // own land behind the beach
    put(kBeach, 3, 3, 0);
    put(kBeachCorner, 3, 4, 0);
    put(kBeachRuin, 4, 4, 0);
    put(kPier, 5, 4, 0);
    put(kBeachWall, 6, 4, 0);
    put(kBeach, 7, 4, 1);  // another player's
    put(kBeach, 8, 4, sim::kNoPlayer);
    for (std::int32_t x = 3; x < 9; ++x) {
        put(kSea, x, 5, sim::kNoPlayer);
    }
    for (std::int32_t y = 0; y < 5; ++y) {  // the sea goes on to the island's edge
        put(kSea, 2, y, sim::kNoPlayer);
    }
    put(kSea, 2, 5, sim::kNoPlayer);
    put(kBeach, 0, 19, 0);  // outside the first drag
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kStoneWall));
    tool.set_pave_area(true);
    const auto drag = [&](app::BuildTool::Spot from, app::BuildTool::Spot to) {
        tool.press(from);
        auto order = tool.build_order(m.world, 0, to);
        tool.release();
        return order;
    };
    // From any corner the same.
    for (const auto& order : {drag({0, 9, 6}, {0, 2, 2}), drag({0, 2, 2}, {0, 9, 6})}) {
        REQUIRE(order.has_value());
        REQUIRE(order->items.size() == 3);
        CHECK((order->items[0].x == 3 && order->items[0].y == 3 && order->items[0].building == kStoneWall));
        CHECK((order->items[1].x == 3 && order->items[1].y == 4 && order->items[1].building == kStoneWall));
        CHECK((order->items[2].x == 4 && order->items[2].y == 4 && order->items[2].building == kStoneWall));
    }
    tool.press({0, 2, 2});
    CHECK(tool.blueprint_order(m.world, 0, {0, 9, 6})->items.size() == 3);
    tool.release();
    // Corners off the island are clipped to it (the editor's drag may end in the sea).
    CHECK(app::coast_walls(map, m.buildings, 0, *m.buildings.by_id(kStoneWall), {-5, 30}, {2, 18}).size() == 1);
    // The shore of a lake is walled only by a rectangle that keeps off the coast, also with a river
    // from the lake to the sea.
    for (std::int32_t y = 9; y <= 11; ++y) {
        for (std::int32_t x = 9; x <= 11; ++x) {
            put(x == 10 && y == 10 ? kSea : kBeach, x, y, 0);
        }
    }
    CHECK(drag({0, 8, 8}, {0, 12, 12})->items.size() == 8);
    CHECK(drag({0, 2, 2}, {0, 12, 12})->items.size() == 3);
    for (std::int32_t y = 6; y <= 9; ++y) {
        put(kRiver, 10, y, 0);
    }
    CHECK(drag({0, 8, 8}, {0, 12, 12})->items.size() == 7);
    CHECK(drag({0, 2, 2}, {0, 12, 12})->items.size() == 3);
    // Nor by a second drag, once the coast in the rectangle is walled.
    for (const auto& [x, y] : {std::pair{3, 3}, std::pair{3, 4}, std::pair{4, 4}}) {
        put(kBeachWall, x, y, 0);
    }
    CHECK(!drag({0, 2, 2}, {0, 12, 12}).has_value());
    // No beach: no order. A click, and a drag without Shift, as before.
    CHECK(!drag({0, 12, 12}, {0, 15, 15}).has_value());
    CHECK(drag({0, 12, 12}, {0, 12, 12})->items.size() == 1);
    tool.set_pave_area(false);
    CHECK(drag({0, 12, 12}, {0, 15, 12})->items.size() == 4);
}

TEST_CASE("build tool: trees keep their variants during a drag") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kTree));
    tool.press({0, 0, 0});
    const auto first = tool.build_order(m.world, 0, {0, 9, 9});
    const auto again = tool.build_order(m.world, 0, {0, 9, 9});
    REQUIRE(first.has_value());
    REQUIRE(again.has_value());
    REQUIRE(first->items.size() == 100);
    std::set<std::uint32_t> ids;
    for (std::size_t i = 0; i < first->items.size(); ++i) {
        CHECK(first->items[i].building == again->items[i].building);
        ids.insert(first->items[i].building);
    }
    // A hundred tiles show all three variants.
    const std::set<std::uint32_t> variants{20202, 20203, 20204};
    CHECK(ids == variants);
}

TEST_CASE("build tool: houses are placed in their different looks, as blueprints and copies too") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kDwelling));
    // A row of houses shows both looks, and keeps them while the drag is shown.
    tool.press({0, 0, 0});
    const auto first = tool.build_order(m.world, 0, {0, 19, 1});
    const auto again = tool.build_order(m.world, 0, {0, 19, 1});
    REQUIRE(first.has_value());
    REQUIRE(again.has_value());
    REQUIRE(first->items.size() == 10);
    std::set<std::uint32_t> ids;
    for (std::size_t i = 0; i < first->items.size(); ++i) {
        CHECK(first->items[i].building == again->items[i].building);
        ids.insert(first->items[i].building);
    }
    CHECK((ids == std::set<std::uint32_t>{kDwelling, kDwelling2}));
    tool.release();
    // Single clicks: each new house may take another look.
    ids.clear();
    for (int i = 0; i < 32; ++i) {
        const auto click = tool.build_order(m.world, 0, {0, 4, 4});
        REQUIRE(click.has_value());
        REQUIRE(click->items.size() == 1);
        ids.insert(click->items[0].building);
        tool.release();
    }
    CHECK((ids == std::set<std::uint32_t>{kDwelling, kDwelling2}));
    // Blueprints too.
    ids.clear();
    for (int i = 0; i < 32; ++i) {
        const auto plan = tool.blueprint_order(m.world, 0, {0, 4, 4});
        REQUIRE(plan.has_value());
        REQUIRE(plan->items.size() == 1);
        ids.insert(plan->items[0].building);
        tool.release();
    }
    CHECK((ids == std::set<std::uint32_t>{kDwelling, kDwelling2}));
}

TEST_CASE("build tool: a Kontor is paid from the nearest own ship, or the one chosen") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kKontor));
    const auto nearest = tool.build_order(m.world, 0, {0, 2, 2});
    REQUIRE(nearest.has_value());
    REQUIRE(nearest->ship.has_value());
    CHECK(*nearest->ship == m.ship(0));  // the foreign ship is nearer still
    // The ship window's button: the first Kontor, paid by that ship.
    REQUIRE(tool.select(kKontor2));  // another building first
    REQUIRE(tool.select_kontor(m.ship(1)));
    CHECK(tool.selected()->id == kKontor);
    const auto chosen = tool.build_order(m.world, 0, {0, 2, 2});
    REQUIRE(chosen.has_value());
    REQUIRE(chosen->ship.has_value());
    CHECK(*chosen->ship == m.ship(1));
    // Another player's order ignores a ship that is not theirs.
    const auto other = tool.build_order(m.world, 1, {0, 2, 2});
    REQUIRE(other.has_value());
    REQUIRE(other->ship.has_value());
    CHECK(*other->ship == m.ship(2));
    // Leaving build mode forgets the chosen ship.
    tool.set_mode(app::BuildTool::Mode::Off);
    tool.set_mode(app::BuildTool::Mode::Build);
    const auto after = tool.build_order(m.world, 0, {0, 2, 2});
    REQUIRE(after.has_value());
    CHECK(*after->ship == m.ship(0));
}

TEST_CASE("build tool: with further Kontors the menu's Kontor founds no city with the nearest ship") {
    Map m;
    m.world.set_more_kontors(true);
    // Player 0's city on the island's west half, player 1's on its east half.
    for (const sim::PlayerId owner : {sim::PlayerId{0}, sim::PlayerId{1}}) {
        sim::City city;
        city.island = 0;
        city.index = static_cast<std::uint8_t>(owner);
        city.owner = owner;
        m.world.add_city(std::move(city));
    }
    sim::IslandMap& map = m.world.island(0).map;
    for (std::uint32_t y = 10; y < 20; ++y) {
        for (std::uint32_t x = 0; x < 20; ++x) {
            map.set_city(x, y, x < 10 ? 0 : 1, x < 10 ? 0 : 1);
        }
    }
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kKontor));
    // Free land: no ship pays, the simulation refuses (sim::BuildRefusal::FoundFromShip).
    const auto free_land = tool.build_order(m.world, 0, {0, 2, 2});
    REQUIRE(free_land.has_value());
    CHECK(!free_land->ship.has_value());
    // The own city: a further Kontor from the warehouse.
    const auto own = tool.build_order(m.world, 0, {0, 2, 12});
    REQUIRE(own.has_value());
    CHECK(!own->ship.has_value());
    // Another player's city: the nearest ship, which may take over a defenceless city.
    const auto foreign = tool.build_order(m.world, 0, {0, 12, 12});
    REQUIRE(foreign.has_value());
    REQUIRE(foreign->ship.has_value());
    CHECK(*foreign->ship == m.ship(0));
    // The ship window's button founds with its ship; in the own city the ship stays on the order,
    // which the simulation refuses (sim::BuildRefusal::KontorFromMenu).
    REQUIRE(tool.select_kontor(m.ship(1)));
    const auto founding = tool.build_order(m.world, 0, {0, 2, 2});
    REQUIRE(founding.has_value());
    REQUIRE(founding->ship.has_value());
    CHECK(*founding->ship == m.ship(1));
    const auto from_ship = tool.build_order(m.world, 0, {0, 2, 12});
    REQUIRE(from_ship.has_value());
    REQUIRE(from_ship->ship.has_value());
    CHECK(*from_ship->ship == m.ship(1));
    // Without the setting the menu's Kontor is paid by the nearest ship, in the own city by none.
    m.world.set_more_kontors(false);
    REQUIRE(tool.select(kKontor));
    const auto original = tool.build_order(m.world, 0, {0, 2, 2});
    REQUIRE(original.has_value());
    REQUIRE(original->ship.has_value());
    CHECK(*original->ship == m.ship(0));
    const auto upgrade = tool.build_order(m.world, 0, {0, 2, 12});
    REQUIRE(upgrade.has_value());
    CHECK(!upgrade->ship.has_value());
}

TEST_CASE("build tool: the copy tool takes a piece of the own city and builds it again elsewhere") {
    Map m;
    sim::IslandMap& map = m.world.island(0).map;
    const auto put = [&](std::uint32_t id, std::int32_t x, std::int32_t y, sim::PlayerId owner) {
        REQUIRE(map.build(*m.buildings.by_id(id), x, y, 0, 0, owner, 0).ok());
    };
    put(kFarm, 2, 2, 0);
    put(kGrainRipe, 4, 2, 0);
    put(kGrainRipe, 4, 3, 0);
    put(kRoadCross, 2, 4, 0);
    put(kRoad, 3, 4, 0);
    put(kGrownHouse, 6, 6, 0);
    put(kTree + 1, 5, 5, 0);     // wild forest: no woodcutter in the piece
    put(kDwelling, 2, 6, 1);     // another player's
    put(kStoneWall, 12, 12, 0);  // outside the drag

    app::BuildTool tool(m.buildings);
    CHECK(tool.orderable(*m.buildings.by_id(kRoadCross))->id == kRoad);
    CHECK(tool.orderable(*m.buildings.by_id(kGrainRipe))->id == kGrain);
    CHECK(tool.orderable(*m.buildings.by_id(kGrownHouse))->id == kDwelling);
    CHECK(tool.orderable(*m.buildings.by_id(kTree + 2))->id == kTree + 2);  // a variant keeps its look
    CHECK(tool.orderable(*m.buildings.by_id(kGround)) == nullptr);
    CHECK(tool.orderable(*m.buildings.by_id(kKontor)) == nullptr);

    tool.set_mode(app::BuildTool::Mode::Copy);
    CHECK(tool.copy_selecting());
    CHECK(!tool.places());
    CHECK(!tool.build_order(m.world, 0, {0, 3, 3}).has_value());
    tool.press({0, 2, 2});
    CHECK(!tool.copy_preview(m.world, 0, {0, 7, 7}).empty());
    REQUIRE(tool.take_layout(m.world, 0, {0, 7, 7}));
    CHECK(!tool.dragging());
    CHECK(tool.places());
    REQUIRE(tool.layout().has_value());
    const app::BuildTool::Layout& layout = *tool.layout();
    CHECK(layout.width == 6);
    CHECK(layout.height == 6);
    std::vector<std::tuple<std::uint32_t, std::int32_t, std::int32_t>> items;
    for (const auto& item : layout.items) {
        items.emplace_back(item.building, item.x, item.y);
    }
    // Roads first, then fields (gold only), then buildings; the house as the first one; no tree,
    // nothing foreign.
    const std::vector<std::tuple<std::uint32_t, std::int32_t, std::int32_t>> expected{
        {kRoad, 0, 2}, {kRoad, 1, 2}, {kGrain, 2, 0}, {kGrain, 2, 1}, {kFarm, 0, 0}, {kDwelling, 4, 4}};
    CHECK(items == expected);

    // Hung at the mouse by its middle.
    const auto order = tool.build_order(m.world, 0, {0, 12, 3});
    REQUIRE(order.has_value());
    REQUIRE(order->items.size() == 6);
    CHECK(!order->orient_to_road);
    CHECK(order->skip_unpaid);  // what cannot be paid is skipped and planned instead
    CHECK(order->unpaid_as_blueprints);
    CHECK(order->items[4].building == kFarm);
    CHECK(order->items[4].x == 10);
    CHECK(order->items[4].y == 1);

    // A quarter turn takes east to south: the farm's corner (0, 0) goes to the far side.
    tool.rotate(1);
    const app::BuildTool::Layout& turned = *tool.layout();
    CHECK(turned.width == 6);
    CHECK(turned.items[4].x == 4);
    CHECK(turned.items[4].y == 0);
    CHECK(turned.items[4].rotation == 1);
    CHECK(turned.items[2].x == 5);  // the field (2, 0) goes to (6 - 1 - 0, 2)
    CHECK(turned.items[2].y == 2);
    tool.rotate(3);
    CHECK(tool.layout()->items[4].x == 0);
    CHECK(tool.layout()->items[4].rotation == 0);

    // Putting the piece away keeps the tool; a drag over nothing of the own leaves the hand empty.
    tool.drop_layout();
    CHECK(tool.copy_selecting());
    tool.press({0, 14, 14});
    CHECK(!tool.take_layout(m.world, 0, {0, 18, 18}));
    CHECK(tool.copy_selecting());
}

TEST_CASE("build tool: the move tool picks up an own building and hangs it at the mouse by its middle") {
    Map m;
    sim::City city;
    city.island = 0;
    city.index = 0;
    city.owner = 0;
    m.world.add_city(std::move(city));
    sim::IslandMap& map = m.world.island(0).map;
    REQUIRE(map.build(*m.buildings.by_id(kFarm), 4, 4, 1, 0, 0, 0).ok());
    REQUIRE(map.build(*m.buildings.by_id(kRoad), 9, 9, 0, 0, 0, 0).ok());

    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Move);
    CHECK(tool.move_selecting());
    CHECK(!tool.move_order(0, {0, 10, 10}).has_value());
    // A road is no building to move, another player's farm not the player's.
    CHECK(tool.take_move(m.world, m.buildings, 0, {0, 9, 9}) == sim::MoveRefusal::NoBuilding);
    CHECK(tool.take_move(m.world, m.buildings, 1, {0, 5, 5}) == sim::MoveRefusal::Nothing);
    CHECK(tool.move_selecting());
    REQUIRE(tool.take_move(m.world, m.buildings, 0, {0, 5, 5}) == sim::MoveRefusal::None);
    REQUIRE(tool.move_hand().has_value());
    CHECK((tool.move_hand()->origin == sim::TilePos{4, 4}));
    CHECK(tool.rotation() == 1);  // it keeps its rotation
    const auto order = tool.move_order(0, {0, 12, 12});
    REQUIRE(order.has_value());
    CHECK((order->from == sim::TilePos{4, 4}));
    CHECK(order->x == 12);  // a 2 x 2 building: the mouse on its upper left middle tile
    CHECK(order->y == 12);
    CHECK(order->rotation == 1);
    CHECK(!tool.move_order(0, {1, 12, 12}).has_value());  // not onto another island
    tool.drop_move();
    CHECK(tool.move_selecting());
    tool.set_mode(app::BuildTool::Mode::Build);
    CHECK(!tool.move_hand().has_value());
}

TEST_CASE("build tool: a template goes into the copy tool's hand, without buildings the game does not know") {
    Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Demolish);
    app::BuildTool::Layout layout;
    layout.width = 4;
    layout.height = 3;
    layout.items = {{kRoad, 0, 2, 0, 1, 1}, {kFarm, 0, 0, 0, 2, 2}, {99999, 2, 0, 0, 1, 1}};
    REQUIRE(tool.hold_layout(layout));
    CHECK(tool.mode() == app::BuildTool::Mode::Copy);
    CHECK(tool.places());
    REQUIRE(tool.layout().has_value());
    CHECK(tool.layout()->items.size() == 2);  // the unknown one left out
    CHECK(tool.layout()->width == 4);
    const auto order = tool.build_order(m.world, 0, {0, 10, 10});
    REQUIRE(order.has_value());
    CHECK(order->items.size() == 2);

    // Nothing the game knows: the copy tool waits for a piece.
    layout.items = {{99999, 0, 0, 0, 1, 1}};
    CHECK(!tool.hold_layout(layout));
    CHECK(tool.copy_selecting());
}

TEST_CASE("build tool: what a finger leaves is held until it is confirmed or dropped") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kKontor2));
    CHECK(!tool.hold({0, 3, 4}));  // nothing pressed
    CHECK(tool.carries());
    tool.press({0, 3, 4});
    CHECK(!tool.held());
    REQUIRE(tool.hold({0, 5, 6}));
    REQUIRE(tool.held().has_value());
    CHECK(tool.held()->x == 5);
    // Its footprint (2 x 3) and a tile around it take the finger.
    CHECK(tool.held_at(0, 6, 8, 0));
    CHECK(!tool.held_at(0, 7, 8, 0));
    CHECK(tool.held_at(0, 7, 8, 1));
    CHECK(!tool.held_at(1, 5, 6, 1));
    CHECK(!tool.held_line(0));
    tool.grab_held();
    tool.move_held({0, 8, 6});
    tool.rotate(1);
    const auto order = tool.build_order(m.world, 0, *tool.held());
    REQUIRE(order.has_value());
    REQUIRE(order->items.size() == 1);
    CHECK(order->items[0].x == 8);
    CHECK(order->items[0].rotation == 1);
    tool.release();
    CHECK(!tool.held());
    // Another building, tool or press drops it as well.
    tool.press({0, 3, 4});
    REQUIRE(tool.hold({0, 3, 4}));
    REQUIRE(tool.select(kFarm));
    CHECK(!tool.held());
    tool.press({0, 3, 4});
    REQUIRE(tool.hold({0, 3, 4}));
    tool.press({0, 9, 9});
    CHECK(!tool.held());
    REQUIRE(tool.hold({0, 9, 9}));
    tool.set_mode(app::BuildTool::Mode::Off);
    CHECK(!tool.held());
}

TEST_CASE("build tool: a held road moves its end, a held house goes as a whole until it is a row") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kRoad));
    CHECK(!tool.carries());
    tool.press({0, 2, 2});
    REQUIRE(tool.hold({0, 2, 2}));
    CHECK(tool.held_line(0));
    CHECK(!tool.held_line(1));
    tool.grab_held();
    tool.move_held({0, 6, 2});
    CHECK(tool.build_order(m.world, 0, *tool.held())->items.size() == 5);
    REQUIRE(tool.select(kDwelling));  // 2 x 2
    tool.press({0, 2, 2});
    REQUIRE(tool.hold({0, 2, 2}));
    tool.grab_held();
    tool.move_held({0, 8, 8});
    auto order = tool.build_order(m.world, 0, *tool.held());
    REQUIRE(order->items.size() == 1);
    CHECK(order->items[0].x == 8);
    CHECK(order->items[0].y == 8);
    tool.press({0, 2, 2});
    REQUIRE(tool.hold({0, 4, 2}));  // dragged out: two side by side
    CHECK(tool.build_order(m.world, 0, *tool.held())->items.size() == 2);
    tool.grab_held();
    tool.move_held({0, 6, 2});
    CHECK(tool.build_order(m.world, 0, *tool.held())->items.size() == 3);
}

TEST_CASE("build tool: demolishing is held, picking something up is not") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Demolish);
    tool.press({0, 1, 1});
    REQUIRE(tool.hold({0, 4, 3}));
    const auto order = tool.demolish_order(0, *tool.held());
    REQUIRE(order.has_value());
    CHECK(order->from.x == 1);
    CHECK(order->to.x == 4);
    for (const auto mode : {app::BuildTool::Mode::Pipette, app::BuildTool::Mode::Copy, app::BuildTool::Mode::Move}) {
        tool.set_mode(mode);
        tool.press({0, 1, 1});
        CHECK(!tool.hold({0, 1, 1}));
        CHECK(!tool.held());
    }
}

TEST_CASE("build tool: after a single building the next one goes on beside it") {
    const Map m;
    app::BuildTool tool(m.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(kFarm));  // 2 x 2
    using Spot = app::BuildTool::Spot;
    const auto first = [&](const Spot& placed, const std::optional<Spot>& before) {
        const auto spots = tool.next_spots(placed, before);
        REQUIRE(spots.size() == 4);
        return std::pair{spots[0].x, spots[0].y};
    };
    CHECK((first({0, 6, 6}, std::nullopt) == std::pair{8, 6}));
    CHECK((first({0, 6, 6}, Spot{0, 6, 8}) == std::pair{6, 4}));  // on in the row's direction
    CHECK((first({0, 6, 6}, Spot{0, 8, 6}) == std::pair{4, 6}));
    CHECK((first({0, 6, 6}, Spot{0, 1, 1}) == std::pair{8, 6}));  // no row
    CHECK((first({0, 6, 6}, Spot{1, 6, 8}) == std::pair{8, 6}));  // another island
    // A house put alone has a next one, a row of them dragged out has not.
    REQUIRE(tool.select(kDwelling));
    tool.press({0, 3, 3});
    CHECK(tool.next_spots({0, 3, 3}, std::nullopt).size() == 4);
    CHECK(tool.next_spots({0, 9, 3}, std::nullopt).empty());
    tool.release();
    for (const std::uint32_t id : {kRoad, kField, kKontor}) {
        REQUIRE(tool.select(id));
        CHECK(tool.next_spots({0, 3, 3}, std::nullopt).empty());
    }
    tool.set_mode(app::BuildTool::Mode::Demolish);
    CHECK(tool.next_spots({0, 3, 3}, std::nullopt).empty());
}
