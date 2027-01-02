// SPDX-License-Identifier: GPL-3.0-or-later
// Building and demolishing.

#include <algorithm>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

#include "../test_framework.hpp"
#include "build_tool.hpp"
#include "catchment_view.hpp"
#include "farm_fields.hpp"
#include "order_questions.hpp"

#include "o1602/assets/cod_parser.hpp"
#include "o1602/assets/own_buildings.hpp"
#include "o1602/editor/cities.hpp"
#include "o1602/editor/objects.hpp"
#include "o1602/editor/original_check.hpp"
#include "o1602/editor/units.hpp"
#include "o1602/script/game_scripts.hpp"
#include "o1602/sim/balance.hpp"
#include "o1602/sim/blueprints.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/sim/game_data.hpp"
#include "o1602/sim/growth.hpp"
#include "o1602/sim/new_game.hpp"
#include "o1602/sim/original_limits.hpp"
#include "o1602/sim/save_game.hpp"
#include "o1602/sim/savegame_writer.hpp"
#include "o1602/sim/ships.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/validate.hpp"

using namespace o1602;

namespace {

constexpr std::uint32_t kGround = 20101;
constexpr std::uint32_t kSea = 21201;
constexpr std::uint32_t kBeach = 20501;
constexpr std::uint32_t kTree = 20202;
constexpr std::uint32_t kRoad = 20401;
constexpr std::uint32_t kRoadCurve = 20402;
constexpr std::uint32_t kRoadT = 20403;
constexpr std::uint32_t kKontor = 22001;
constexpr std::uint32_t kKontor2 = 22002;
constexpr std::uint32_t kMarket = 20701;
constexpr std::uint32_t kHouse = 20801;
constexpr std::uint32_t kField = 21301;
constexpr std::uint32_t kSapling = 21303;  // the build menu's tree
constexpr std::uint32_t kCastle = 21501;
constexpr std::uint32_t kArch = 21502;
constexpr std::uint32_t kWall = 22501;
constexpr std::uint32_t kTower = 20305;
constexpr std::uint32_t kGate = 20304;
constexpr std::uint32_t kPlantation = 20599;
constexpr std::uint32_t kForester = 20598;
constexpr std::uint32_t kSapling2 = 20213;
constexpr std::uint32_t kRiver = 21401;
constexpr std::uint32_t kWaterMill = 20509;
constexpr std::uint32_t kPasture = 20597;
constexpr std::uint32_t kMeadow = 22722;
constexpr std::uint32_t kRubble = 22601;
constexpr std::uint32_t kMarketRuin = 20823;

/// With `kontor_ruin` Kontor I falls to a ruin of its size (slot 8, a destroyed Kontor), as in the
/// original's data; without it the ground comes back.
assets::BuildingTable make_buildings(bool kontor_ruin = false) {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    std::string text =
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n  Randwachs: 100\n"
        "  @Nummer: 1\n  Id: 21201\n  Kind: 19\n  Gfx: 1\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 9\n  EndObj\n"
        "  @Nummer: 2\n  Id: 20501\n  Kind: 23\n  Gfx: 2\n  Size: 1, 1\n  Destroyflg: 1\n"
        "  @Nummer: 3\n  Id: 20202\n  Kind: 10\n  Gfx: 3\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 53\n  EndObj\n"
        // Road family: straight, curve, T, cross (KreuzBase = record 4).
        "  @Nummer: 4\n  Id: 20401\n  Kind: 1\n  Gfx: 4\n  Size: 1, 1\n  KreuzBase: 4\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 5\n  EndObj\n"
        "  @Nummer: 5\n  Id: 20402\n  Kind: 1\n  Gfx: 5\n  Size: 1, 1\n  KreuzBase: 4\n"
        "  @Nummer: 6\n  Id: 20403\n  Kind: 1\n  Gfx: 6\n  Size: 1, 1\n  KreuzBase: 4\n"
        "  @Nummer: 7\n  Id: 20404\n  Kind: 1\n  Gfx: 7\n  Size: 1, 1\n  KreuzBase: 4\n"
        // Kontor I and II (family record 8).
        "  @Nummer: 8\n  Id: 22001\n  Kind: 35\n  Gfx: 20\n  Size: 2, 3\n  Strandflg: 1\n  PlaceFlg: 1\n"
        "  KreuzBase: 8\n  Ausbauflg: 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Radius: 6\n    Maxlager: 30\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Werkzeug: 3\n    Holz: 4\n    Money: 100\n  EndObj\n"
        "  @Nummer: 9\n  Id: 22002\n  Kind: 35\n  Gfx: 26\n  Size: 2, 3\n  Strandflg: 1\n  PlaceFlg: 1\n"
        "  KreuzBase: 8\n  Ausbauflg: 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Radius: 6\n    Maxlager: 50\n    Bauinfra: 17\n"
        "    Maxware: 1, 1\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 200\n  EndObj\n"
        "  @Nummer: 10\n  Id: 20701\n  Kind: 14\n  Gfx: 32\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 5\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 50\n  EndObj\n"
        "  @Nummer: 11\n  Id: 20801\n  Kind: 14\n  Gfx: 36\n  Size: 2, 2\n  Tuerflg: 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 0\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Holz: 1\n    Money: 10\n  EndObj\n"
        "  @Nummer: 12\n  Id: 22722\n  Kind: 11\n  Gfx: 40\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 52\n  EndObj\n"
        // A crop: growing, ripe, withered.
        "  @Nummer: 13\n  Id: 21301\n  Kind: 10\n  Gfx: 41\n  Size: 1, 1\n  AnimAnz: 5\n  AnimAdd: 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n    Interval: 300\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 5\n  EndObj\n"
        "  @Nummer: 14\n  Id: 21302\n  Kind: 10\n  Gfx: 46\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 46\n  EndObj\n"
        "  @Nummer: 15\n  Id: 21304\n  Kind: 10\n  Gfx: 47\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n    Doerrflg: 1\n  EndObj\n"
        // A castle (Bauinfra 11: one per player).
        "  @Nummer: 16\n  Id: 21501\n  Kind: 14\n  Gfx: 50\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Bauinfra: 11\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 30\n  EndObj\n"
        // Walls (straight, curve, T) and their beach variants three records on.
        "  @Nummer: 17\n  Id: 22501\n  Kind: 4\n  Gfx: 60\n  Size: 1, 1\n  Rotate: 1\n  KreuzBase: 17\n  Strandoff: 3\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 18\n  EndObj\n"
        "  @Nummer: 18\n  Id: 22502\n  Kind: 4\n  Gfx: 64\n  Size: 1, 1\n  Rotate: 1\n  KreuzBase: 17\n  Strandoff: 3\n"
        "  @Nummer: 19\n  Id: 22503\n  Kind: 4\n  Gfx: 68\n  Size: 1, 1\n  Rotate: 1\n  KreuzBase: 17\n  Strandoff: 3\n"
        "  @Nummer: 20\n  Id: 22541\n  Kind: 5\n  Gfx: 72\n  Size: 1, 1\n  Rotate: 1\n  KreuzBase: 20\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 20\n  EndObj\n"
        "  @Nummer: 21\n  Id: 22542\n  Kind: 5\n  Gfx: 76\n  Size: 1, 1\n  Rotate: 1\n  KreuzBase: 20\n"
        "  @Nummer: 22\n  Id: 22543\n  Kind: 5\n  Gfx: 80\n  Size: 1, 1\n  Rotate: 1\n  KreuzBase: 20\n"
        // Tower and beach tower, a gate, the pier.
        "  @Nummer: 23\n  Id: 20305\n  Kind: 6\n  Gfx: 84\n  Size: 1, 1\n  Rotate: 1\n  Strandoff: 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 16\n    Radius: 8\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 40\n  EndObj\n"
        "  @Nummer: 24\n  Id: 20306\n  Kind: 7\n  Gfx: 88\n  Size: 1, 1\n  Rotate: 1\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 40\n  EndObj\n"
        "  @Nummer: 25\n  Id: 20304\n  Kind: 3\n  Gfx: 92\n  Size: 1, 1\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 15\n  EndObj\n"
        "  @Nummer: 26\n  Id: 21073\n  Kind: 30\n  Gfx: 96\n  Size: 1, 1\n  Rotate: 1\n"
        // A tree the player plants: growing, ripe; no withered record.
        // A second variant (RandAnz 2) eleven records on.
        "  @Nummer: 27\n  Id: 21303\n  Kind: 10\n  Gfx: 100\n  Size: 1, 1\n  AnimAnz: 5\n  AnimAdd: 1\n"
        "  RandAnz: 2\n  RandAdd: 11\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n    Interval: 900\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 5\n  EndObj\n"
        "  @Nummer: 28\n  Id: 20212\n  Kind: 10\n  Gfx: 105\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 53\n  EndObj\n"
        // A triumphal arch (Bauinfra 13: by allowance).
        "  @Nummer: 29\n  Id: 21502\n  Kind: 14\n  Gfx: 110\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Bauinfra: 13\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 30\n  EndObj\n"
        // The palisade (straight, curve, T) and its beach variants, a family of its own.
        "  @Nummer: 30\n  Id: 22521\n  Kind: 4\n  Gfx: 120\n  Size: 1, 1\n  Rotate: 1\n  KreuzBase: 30\n  Strandoff: "
        "3\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 10\n  EndObj\n"
        "  @Nummer: 31\n  Id: 22522\n  Kind: 4\n  Gfx: 124\n  Size: 1, 1\n  Rotate: 1\n  KreuzBase: 30\n  Strandoff: "
        "3\n"
        "  @Nummer: 32\n  Id: 22523\n  Kind: 4\n  Gfx: 128\n  Size: 1, 1\n  Rotate: 1\n  KreuzBase: 30\n  Strandoff: "
        "3\n"
        "  @Nummer: 33\n  Id: 22561\n  Kind: 5\n  Gfx: 132\n  Size: 1, 1\n  Rotate: 1\n  KreuzBase: 33\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 12\n  EndObj\n"
        "  @Nummer: 34\n  Id: 22562\n  Kind: 5\n  Gfx: 136\n  Size: 1, 1\n  Rotate: 1\n  KreuzBase: 33\n"
        "  @Nummer: 35\n  Id: 22563\n  Kind: 5\n  Gfx: 140\n  Size: 1, 1\n  Rotate: 1\n  KreuzBase: 33\n"
        // A plantation that harvests the crop above (ware 46) within 3 tiles.
        "  @Nummer: 36\n  Id: 20599\n  Kind: 14\n  Gfx: 144\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 6\n    Rohstoff: 46\n    Radius: 3\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 20\n  EndObj\n"
        // A forester that harvests the trees (ware 53) within 3 tiles.
        "  @Nummer: 37\n  Id: 20598\n  Kind: 14\n  Gfx: 148\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 23\n    Rohstoff: 53\n    Radius: 3\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 20\n  EndObj\n"
        // The second variant of the planted tree: growing, ripe.
        "  @Nummer: 38\n  Id: 20213\n  Kind: 10\n  Gfx: 152\n  Size: 1, 1\n  AnimAnz: 5\n  AnimAdd: 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n    Interval: 900\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 5\n  EndObj\n"
        "  @Nummer: 39\n  Id: 20214\n  Kind: 10\n  Gfx: 157\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 53\n  EndObj\n"
        // A river and the water mill that stands on it.
        "  @Nummer: 40\n  Id: 21401\n  Kind: 16\n  Gfx: 162\n  Size: 1, 1\n"
        "  @Nummer: 41\n  Id: 20509\n  Kind: 37\n  Gfx: 163\n  Size: 2, 2\n  Rotate: 4\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 100\n  EndObj\n"
        // A pasture whose animals graze the grass (ware 52) within 3 tiles.
        "  @Nummer: 42\n  Id: 20597\n  Kind: 14\n  Gfx: 167\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 4\n    Ware: 9\n    Rohstoff: 52\n    Radius: 3\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 20\n  EndObj\n"
        // Rubble, and a destroyed market: a building, not a ruin.
        "  @Nummer: 43\n  Id: 22601\n  Kind: 12\n  Gfx: 180\n  Size: 1, 1\n  Destroyflg: 1\n"
        "  @Nummer: 44\n  Id: 20823\n  Kind: 14\n  Gfx: 181\n  Size: 1, 1\n  Destroyflg: 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 5\n  EndObj\n";
    if (kontor_ruin) {
        text.insert(text.find("  KreuzBase: 8\n", text.find("  Id: 22001\n")), "  Ruinenr: 8\n");
        text +=
            "  @Nummer: 45\n  Id: 22121\n  Kind: 35\n  Gfx: 200\n  Size: 2, 3\n  Destroyflg: 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Radius: 6\n  EndObj\n";
    }
    text += "EndObj\n";
    const auto doc = assets::cod::parse(text, types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// An island of 30 x 30 tiles: sea x 0..3, beach x 4, ground beyond, a wood at x 20..24, y 5..9;
/// with `river_x` a river runs north-south along that column.
struct Island {
    assets::BuildingTable buildings;
    sim::World world{100, 100};
    std::vector<std::string> names{"Abemsberg", "Abmont"};

    explicit Island(std::uint32_t fertility = 0x2U, std::uint8_t climate = 0, std::int32_t river_x = -1,
                    bool kontor_ruin = false)
        : buildings(make_buildings(kontor_ruin)) {
        sim::IslandMap map(30, 30);
        for (std::int32_t y = 0; y < 30; ++y) {
            for (std::int32_t x = 0; x < 30; ++x) {
                std::uint32_t id = kGround;
                if (x < 4) {
                    id = kSea;
                } else if (x == 4) {
                    id = kBeach;
                } else if (x == river_x) {
                    id = kRiver;
                } else if (x >= 20 && x <= 24 && y >= 5 && y <= 9) {
                    id = kTree;
                }
                // The beach turns its sea side west (rotation 1).
                REQUIRE(map.place(*buildings.by_id(id), x, y, id == kBeach ? 1 : 0, 0).ok());
            }
        }
        map.capture_ground();
        sim::WorldIsland island{assets::IslandHeader{}, std::move(map), 10, 10};
        island.header.fertility = fertility;
        island.header.climate = climate;
        REQUIRE(world.add_island(std::move(island)).ok());
        std::vector<sim::Player> players(2);
        players[0].role = sim::PlayerRole::Human;
        players[0].money = 10000;
        players[0].infra_mask = 0xFFFFFFFFU & ~(1U << 16);  // all but level 17 (Kontor II)
        players[1].role = sim::PlayerRole::Computer;
        players[1].money = 10000;
        world.set_players(players);
        sim::Ship ship = sim::make_ship("Patria", 12, 21, 21, 0, 0);
        ship.cargo.resize(4);
        ship.cargo[0] = sim::CargoSlot{buildings.materials().tools, 10 * 32, 0};
        ship.cargo[1] = sim::CargoSlot{buildings.materials().wood, 10 * 32, 0};
        world.add_ship(ship);
    }

    sim::BuildPlan build(std::vector<sim::BuildItem> items, std::optional<std::size_t> ship = std::nullopt,
                         sim::PlayerId player = 0) {
        sim::BuildOrder order;
        order.player = player;
        order.island = 0;
        order.items = std::move(items);
        if (ship) {
            order.ship = world.ships()[*ship].id;  // tests name the ship by its place in the list
        }
        return sim::execute_build(world, buildings, order, names, &events);
    }
    std::size_t demolish(sim::TilePos a, sim::TilePos b) {
        sim::DemolishOrder order{0, 0, a, b};
        return sim::execute_demolish(world, buildings, order, &events).removed;
    }
    const assets::BuildingType* at(std::int32_t x, std::int32_t y) const {
        const auto& cell = world.islands()[0].map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
        return buildings.by_sprite(cell.sprite);
    }
    std::uint8_t city_at(std::int32_t x, std::int32_t y) const {
        return world.islands()[0].map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).city;
    }
    /// Kontor at the beach, founded from the ship.
    void found() {
        const sim::BuildPlan plan = build({{kKontor, 5, 10, 0, 0}}, 0);
        REQUIRE(plan.placed == 1);
        // The ship unloads its wood (the founding leaves the cargo on board).
        sim::City* city = world.city(0, 0);
        city->ensure_ware(buildings.materials().wood);
        city->goods[buildings.materials().wood] = 6 * 32;
    }

    std::vector<sim::ConstructionEvent> events;
};

}  // namespace

TEST_CASE("construction: a new city passes over a name a city has already") {
    Island island;
    sim::City village;  // a native village with the list's next name
    village.island = 0;
    village.index = 5;
    village.owner = 1;
    village.name = island.names[0];
    island.world.add_city(std::move(village));
    const sim::BuildPlan plan = island.build({{kKontor, 5, 10, 0, 0}}, 0);
    REQUIRE(plan.placed == 1);
    REQUIRE(island.world.city(0, 0) != nullptr);
    CHECK(island.world.city(0, 0)->name == island.names[1]);
    CHECK(island.world.city_name_index() == 0);  // after the last, the first again
}

TEST_CASE("construction: the first Kontor at the coast founds a city, paid from the ship") {
    Island island;
    CHECK(!island.world.islands()[0].discovered_by(1));
    const sim::BuildPlan plan = island.build({{kKontor, 5, 10, 0, 0}}, 0);
    REQUIRE(plan.placed == 1);
    // The city of a human or a computer shows its island to its founder; to the other
    // players as the game setting says, which the simulation applies.
    CHECK(island.world.islands()[0].discovered_by(0));
    CHECK(!island.world.islands()[0].discovered_by(1));
    // The long side faces the beach on the left.
    CHECK(plan.items[0].rotation == 2);
    REQUIRE(island.world.cities().size() == 1);
    const sim::City& city = island.world.cities()[0];
    CHECK(city.name == "Abemsberg");
    CHECK(city.owner == 0);
    CHECK(city.warehouse_x == 5);
    CHECK(city.warehouse_y == 10);
    CHECK(island.world.city_name_index() == 1);
    // Territory: radius max(6, 8) around the Kontor, never the sea.
    CHECK(island.city_at(5, 10) == city.index);
    CHECK(island.city_at(13, 11) == city.index);
    CHECK(island.city_at(16, 11) == sim::MapCell::kNoCity);
    CHECK(island.city_at(2, 11) == sim::MapCell::kNoCity);
    CHECK(island.world.production_index(0, 5, 10).has_value());
    // The ship paid the goods, the player the gold.
    CHECK(island.world.ships()[0].load(island.buildings.materials().tools) == 7 * 32);
    CHECK(island.world.ships()[0].load(island.buildings.materials().wood) == 6 * 32);
    CHECK(island.world.players()[0].money == 10000 - 100);
    // One city per player and island.
    const sim::BuildPlan again = island.build({{kKontor, 5, 20, 0, 0}}, 0);
    CHECK(again.items[0].refusal == sim::BuildRefusal::CityLimit);
}

TEST_CASE("construction: an island holds as many cities as the rules allow, beyond the original's seven") {
    Island island;
    // Nine cities of others hold the numbers 0 to 8 (their land lies elsewhere).
    for (std::uint8_t i = 0; i < 9; ++i) {
        sim::City other;
        other.island = 0;
        other.index = i;
        other.owner = 1;
        other.name = "Stadt " + std::to_string(i);
        island.world.add_city(std::move(other));
    }
    // A world no game runs keeps the original's seven.
    CHECK(island.world.cities_per_island() == sim::original::kMaxCitiesPerIsland);
    CHECK(island.build({{kKontor, 5, 10, 0, 0}}, 0).items[0].refusal == sim::BuildRefusal::CityLimit);
    // The limit counts the cities, whatever their numbers.
    island.world.set_cities_per_island(9);
    CHECK(island.build({{kKontor, 5, 10, 0, 0}}, 0).items[0].refusal == sim::BuildRefusal::CityLimit);
    // The game's rules give the island room: the city takes the first free number, 9, and its land.
    const assets::FigureTable figures;
    const sim::Simulation game(island.world, island.buildings, figures, sim::Rules{});
    CHECK(island.world.cities_per_island() == 16);
    const sim::BuildPlan plan = island.build({{kKontor, 5, 10, 0, 0}}, 0);
    REQUIRE(plan.placed == 1);
    const sim::City* city = island.world.city(0, 9);
    REQUIRE(city != nullptr);
    CHECK(city->owner == 0);
    CHECK(island.city_at(5, 10) == 9);
    CHECK(island.city_at(13, 11) == 9);
    // A road inside its land is built there: the city's bit in the masks of its land holds.
    CHECK(island.build({{kRoad, 8, 10, 0, 0}}).placed == 1);
    CHECK(island.city_at(8, 10) == 9);
    // The tile word of the original keeps three bits: the export refuses rather than cut the number.
    const auto chunks = sim::savegame_chunks(island.world, island.buildings);
    REQUIRE(!chunks.ok());
    CHECK(chunks.error().code == annokit::core::ErrorCode::LimitExceeded);
    CHECK(chunks.error().message.find("more than 7 cities") != std::string::npos);
    // Open1602's own file keeps it.
    const auto bytes = sim::write_game(island.world, island.buildings, nullptr, sim::SaveOptions{false});
    REQUIRE(bytes.ok());
    auto loaded = sim::read_game(*bytes, island.buildings);
    REQUIRE(loaded.ok());
    REQUIRE(loaded->city(0, 9) != nullptr);
    CHECK(loaded->islands()[0].map.top(5, 10).city == 9);
    // A number beyond the masks' bits is a damaged world.
    CHECK(sim::validate(*loaded).ok());
    loaded->city(0, 9)->index = sim::kCitySlotsPerIsland;
    CHECK(!sim::validate(*loaded).ok());
}

TEST_CASE("construction: a Kontor needs the coast along its long side and a ship nearby") {
    Island island;
    CHECK(island.build({{kKontor, 10, 10, 0, 0}}, 0).items[0].refusal == sim::BuildRefusal::NoCoast);
    island.world.ships()[0].x = 90;  // far away
    CHECK(island.build({{kKontor, 5, 10, 0, 0}}, 0).items[0].refusal == sim::BuildRefusal::ShipTooFar);
    // Without a ship there are no goods.
    CHECK(island.build({{kKontor, 5, 10, 0, 0}}).items[0].refusal == sim::BuildRefusal::Tools);
}

TEST_CASE("construction: roads fit to their neighbours, a drag stops when the gold runs out") {
    Island island;
    island.found();
    const sim::BuildPlan plan = island.build({{kRoad, 8, 14, 0, 0}, {kRoad, 9, 14, 0, 0}, {kRoad, 10, 14, 0, 0}});
    CHECK(plan.placed == 3);
    CHECK(plan.bill.money == 15);
    CHECK(island.at(9, 14)->id == kRoad);
    // A branch makes a T piece (mask W + E + S), its end a straight piece.
    CHECK(island.build({{kRoad, 9, 15, 0, 0}}).placed == 1);
    CHECK(island.at(9, 14)->id == kRoadT);
    CHECK(island.world.islands()[0].map.top(9, 14).rotation == 1);
    // A curve: W + S at (10, 15) after adding (10, 15) next to (9, 15) and (10, 14).
    CHECK(island.build({{kRoad, 10, 15, 0, 0}}).placed == 1);
    CHECK(island.at(10, 15)->id == kRoadCurve);
    // Gold for two roads only: the rest of the drag stays unbuilt.
    island.world.player(0)->money = 12;
    const sim::BuildPlan poor = island.build({{kRoad, 8, 17, 0, 0}, {kRoad, 9, 17, 0, 0}, {kRoad, 10, 17, 0, 0}});
    CHECK(poor.placed == 2);
    CHECK(poor.items[2].refusal == sim::BuildRefusal::Money);
    CHECK(island.world.players()[0].money == 2);
}

TEST_CASE("construction: a single road tile turns towards the buildings beside it") {
    Island island;
    island.found();
    const auto rotation = [&](std::uint32_t x, std::uint32_t y) {
        return island.world.islands()[0].map.top(x, y).rotation;
    };
    // Nothing beside it: as placed.
    CHECK(island.build({{kRoad, 10, 14, 0, 0}}).placed == 1);
    CHECK(rotation(10, 14) == 0);
    // A house to the south turns it, one to the west as well leaves it as it is.
    CHECK(island.build({{kHouse, 10, 15, 0, 0}}).placed == 1);
    CHECK(rotation(10, 14) == 1);
    CHECK(island.build({{kHouse, 8, 14, 0, 0}}).placed == 1);
    CHECK(rotation(10, 14) == 1);
    // Only the house to the west is left.
    CHECK(island.demolish({10, 15}, {10, 15}) == 1);
    CHECK(rotation(10, 14) == 0);
    // Placed between buildings it is turned at once; a road beside it counts before them.
    CHECK(island.demolish({10, 14}, {10, 14}) == 1);
    CHECK(island.build({{kRoad, 10, 14, 1, 0}}).placed == 1);
    CHECK(rotation(10, 14) == 0);
    CHECK(island.build({{kRoad, 10, 13, 0, 0}}).placed == 1);
    CHECK(rotation(10, 14) == 1);
}

TEST_CASE("construction: a building on a buried treasure gives its gold to the builder and tells") {
    Island island;
    island.found();
    assets::IslandHeader::Deposit treasure;
    treasure.ware = sim::ware::kTreasure;
    treasure.x = 9;
    treasure.y = 14;
    treasure.amount = 1000;
    island.world.island(0).header.deposits.push_back(treasure);
    const std::int64_t before = island.world.players()[0].money;
    island.events.clear();
    // A road beside it finds nothing; the next one lies on it.
    CHECK(island.build({{kRoad, 8, 14, 0, 0}}).placed == 1);
    CHECK(island.world.players()[0].money == before - 5);
    CHECK(island.world.islands()[0].header.deposits.size() == 1);
    CHECK(island.build({{kRoad, 9, 14, 0, 0}}).placed == 1);
    CHECK(island.world.players()[0].money == before - 10 + 1000);
    CHECK(island.world.islands()[0].header.deposits.empty());
    const auto found = std::find_if(island.events.begin(), island.events.end(), [](const sim::ConstructionEvent& e) {
        return e.kind == sim::ConstructionEvent::Kind::TreasureFound;
    });
    REQUIRE(found != island.events.end());
    CHECK(std::count_if(island.events.begin(), island.events.end(), [](const sim::ConstructionEvent& e) {
              return e.kind == sim::ConstructionEvent::Kind::TreasureFound;
          }) == 1);
    CHECK(found->player == 0);
    CHECK(found->x == 9);
    CHECK(found->y == 14);
    CHECK((found->treasure == sim::TilePos{9, 14}));
    CHECK(found->money == 1000);
    CHECK(found->type == island.buildings.by_id(kRoad));
    // Found once: building there again finds nothing.
    island.events.clear();
    CHECK(island.demolish({9, 14}, {9, 14}) == 1);
    CHECK(island.build({{kRoad, 9, 14, 0, 0}}).placed == 1);
    CHECK(std::none_of(island.events.begin(), island.events.end(), [](const sim::ConstructionEvent& e) {
        return e.kind == sim::ConstructionEvent::Kind::TreasureFound;
    }));
}

TEST_CASE("construction: the preview shows what an order costs, affordable or not") {
    Island island;
    island.found();
    const auto preview = [&](std::vector<sim::BuildItem> items) {
        sim::BuildOrder order;
        order.player = 0;
        order.island = 0;
        order.items = std::move(items);
        return sim::plan_build(island.world, island.buildings, order);
    };
    const auto& house = island.buildings.by_id(kHouse)->build_cost;
    // Enough of everything: what is shown is what is paid.
    const sim::BuildPlan rich = preview({{kHouse, 8, 13, 0, 0}});
    CHECK(rich.placed == 1);
    CHECK(rich.shown.money == rich.bill.money);
    CHECK(rich.shown.wood == rich.bill.wood);
    // Without wood nothing is built, but the costs are still shown.
    island.world.city(0, 0)->goods[island.buildings.materials().wood] = 0;
    const sim::BuildPlan poor = preview({{kHouse, 8, 13, 0, 0}});
    CHECK(poor.items[0].refusal == sim::BuildRefusal::Wood);
    CHECK(poor.bill.money == 0);
    CHECK(poor.shown.money == house.money);
    CHECK(poor.shown.wood == house.wood);
    // The building under the mouse shows its costs where it cannot stand, too.
    const sim::BuildPlan outside = preview({{kHouse, 14, 11, 0, 0}});
    CHECK(outside.items[0].refusal == sim::BuildRefusal::Territory);
    CHECK(outside.shown.money == house.money);
    // A drag counts every item that fits the ground, also those beyond the gold.
    island.world.player(0)->money = 7;
    const sim::BuildPlan road =
        preview({{kRoad, 8, 17, 0, 0}, {kRoad, 9, 17, 0, 0}, {kRoad, 25, 25, 0, 0}, {kRoad, 10, 17, 0, 0}});
    CHECK(road.placed == 1);
    CHECK(road.items[2].refusal == sim::BuildRefusal::Territory);
    CHECK(road.bill.money == 5);
    CHECK(road.shown.money == 15);
}

TEST_CASE("construction: buildings stay inside their city, do not overlap and need their unlock") {
    Island island;
    island.found();
    CHECK(island.build({{kRoad, 25, 25, 0, 0}}).items[0].refusal == sim::BuildRefusal::Territory);
    // S-008: half outside is refused (the original annexed it).
    CHECK(island.build({{kHouse, 14, 11, 0, 0}}).items[0].refusal == sim::BuildRefusal::Territory);
    const sim::BuildPlan two = island.build({{kHouse, 8, 13, 0, 0}, {kHouse, 9, 13, 0, 0}});
    CHECK(two.placed == 1);
    CHECK(two.items[1].refusal == sim::BuildRefusal::Overlap);
    // Kontor II: locked until level 17, then it replaces Kontor I in place.
    CHECK(island.build({{kKontor2, 5, 11, 0, 0}}).items[0].refusal == sim::BuildRefusal::Locked);
    island.world.player(0)->infra_mask = 0xFFFFFFFFU;
    island.world.productions()[*island.world.production_index(0, 5, 10)].enabled = false;
    const sim::BuildPlan up = island.build({{kKontor2, 5, 11, 0, 0}});
    REQUIRE(up.placed == 1);
    CHECK(up.items[0].upgrade);
    CHECK(up.items[0].x == 5);
    CHECK(up.items[0].y == 10);
    CHECK(island.at(5, 10)->id == kKontor2);
    // The upgrade keeps the state of the building (the original reset it).
    CHECK(!island.world.production(0, 5, 10)->enabled);
    // A second Kontor in the city is refused.
    CHECK(island.build({{kKontor, 5, 16, 0, 0}}).items[0].refusal == sim::BuildRefusal::SecondKontor);
}

TEST_CASE("construction: a storehouse's next step is built on it only, never over its neighbours") {
    for (const bool resized : {false, true}) {
        Island island;
        std::vector<assets::OwnBuilding> own;
        std::vector<std::string> warnings;
        assets::apply_own_buildings_file(
            island.buildings, own, "stores",
            "[small]\nlike = \"anno1602:20701\"\ngfx = 5000\nstorehouse = true\n"
            "[big]\nlike = \"anno1602:20701\"\ngfx = 5100\nstorehouse = true\nupgrade_of = \"stores:small\"\n",
            warnings);
        if (resized) {  // a later package makes the step wider than what it replaces
            assets::apply_own_buildings_file(island.buildings, own, "wide",
                                             "[\"stores:big\"]\ngfx = 5200\nsize_x = 3\n", warnings);
        }
        REQUIRE(warnings.empty());
        REQUIRE(own.size() == 2);
        const std::uint32_t small = own[0].number;
        const std::uint32_t big = own[1].number;
        island.found();
        CHECK(island.build({{big, 8, 13, 0, 0}}).items[0].refusal == sim::BuildRefusal::Terrain);
        REQUIRE(island.build({{small, 8, 13, 0, 0}, {kHouse, 10, 13, 0, 0}}).placed == 2);
        const sim::BuildPlan up = island.build({{big, 9, 14, 0, 0}});
        CHECK(up.placed == (resized ? 0U : 1U));
        CHECK(up.items[0].upgrade == !resized);
        CHECK(island.at(8, 13)->id == (resized ? small : big));
        CHECK(island.at(10, 13)->id == kHouse);
    }
}

TEST_CASE("construction: the editor's free order pays nothing, unlocks everything and leaves treasures") {
    Island island;
    island.world.player(0)->money = 0;
    assets::IslandHeader::Deposit treasure;
    treasure.ware = sim::ware::kTreasure;
    treasure.x = 9;
    treasure.y = 14;
    treasure.amount = 500;
    island.world.island(0).header.deposits.push_back(treasure);
    sim::BuildOrder order;
    order.player = 0;
    order.island = 0;
    order.free = true;
    order.items = {{kKontor, 5, 10, 0, 0}};  // no ship, no goods, no gold
    REQUIRE(sim::execute_build(island.world, island.buildings, order, island.names, nullptr).placed == 1);
    order.items = {{kKontor2, 5, 11, 0, 0}, {kHouse, 8, 13, 0, 0}};  // Kontor II is locked for players
    const sim::BuildPlan plan = sim::execute_build(island.world, island.buildings, order, island.names, nullptr);
    CHECK(plan.placed == 2);
    CHECK(island.at(5, 10)->id == kKontor2);
    CHECK(island.world.players()[0].money == 0);
    CHECK(island.world.islands()[0].header.deposits.size() == 1);
    // Still checked like a player's order: the city's land, the terrain.
    order.items = {{kRoad, 25, 25, 0, 0}};
    CHECK(sim::plan_build(island.world, island.buildings, order).items[0].refusal == sim::BuildRefusal::Territory);
}

TEST_CASE("construction: the editor places and takes away buildings, each a step of undo") {
    Island island;
    sim::BuildOrder order;
    order.player = 1;
    order.island = 0;
    order.items = {{kKontor, 5, 10, 0, 0}};
    editor::PlacedBuildings kontor = editor::place_buildings(island.world, island.buildings, order, island.names);
    REQUIRE(kontor.step != nullptr);
    CHECK(island.world.cities().empty());  // made, not done yet
    kontor.step->apply(island.world);
    REQUIRE(island.world.cities().size() == 1);
    CHECK(island.world.cities()[0].owner == 1);
    order.items = {{kHouse, 8, 13, 0, 0}};
    editor::PlacedBuildings house = editor::place_buildings(island.world, island.buildings, order, island.names);
    REQUIRE(house.step != nullptr);
    house.step->apply(island.world);
    CHECK(island.world.house(0, 8, 13) != nullptr);
    // Refused where a player could not build: nothing to do, the refusal told.
    order.items = {{kHouse, 25, 25, 0, 0}};
    editor::PlacedBuildings outside = editor::place_buildings(island.world, island.buildings, order, island.names);
    CHECK(outside.step == nullptr);
    CHECK(outside.plan.items[0].refusal == sim::BuildRefusal::Territory);
    // The Kontor stays while its city has other buildings; the house goes.
    CHECK(!editor::remove_building(island.world, island.buildings, 0, {5, 10}).ok());
    CHECK(!editor::remove_building(island.world, island.buildings, 0, {20, 25}).ok());
    auto gone = editor::remove_building(island.world, island.buildings, 0, {9, 14});
    REQUIRE(gone.ok());
    (*gone)->apply(island.world);
    CHECK(island.world.house(0, 8, 13) == nullptr);
    // The Kontor last, its piers with it; a road left in its city does not fall to ruins.
    REQUIRE(island.at(4, 11)->id == 21073);
    order.player = 1;
    order.items = {{kRoad, 9, 16, 0, 0}};
    editor::PlacedBuildings road = editor::place_buildings(island.world, island.buildings, order, island.names);
    REQUIRE(road.step != nullptr);
    road.step->apply(island.world);
    // A pier elsewhere on the island is none of the Kontor's.
    REQUIRE(island.world.island(0).map.place(*island.buildings.by_id(21073), 4, 25, 0, 0).ok());
    auto kontor_gone = editor::remove_building(island.world, island.buildings, 0, {5, 10});
    REQUIRE(kontor_gone.ok());
    (*kontor_gone)->apply(island.world);
    CHECK(island.world.cities().empty());
    CHECK(island.at(4, 11)->id == kBeach);
    CHECK(island.at(4, 25)->id == 21073);
    CHECK(island.at(9, 16)->id == kGround);
    CHECK(!editor::remove_building(island.world, island.buildings, 0, {4, 11}).ok());  // beach, not built
    (*kontor_gone)->revert(island.world);
    road.step->revert(island.world);
    (*gone)->revert(island.world);
    CHECK(island.world.house(0, 8, 13) != nullptr);
    house.step->revert(island.world);
    kontor.step->revert(island.world);
    CHECK(island.world.cities().empty());
    CHECK(island.at(5, 10)->id == kGround);
}

TEST_CASE("construction: houses get one inhabitant and leave nothing behind when demolished") {
    Island island;
    island.found();
    REQUIRE(island.build({{kHouse, 8, 13, 0, 0}}).placed == 1);
    const sim::House* h = island.world.house(0, 8, 13);
    REQUIRE(h != nullptr);
    CHECK(h->inhabitants() == 1);
    CHECK(island.world.cities()[0].inhabitants[0] == 1);
    // The Kontor stays while the city has other buildings.
    CHECK(island.demolish({5, 10}, {5, 10}) == 0);
    // A click removes a house.
    CHECK(island.demolish({9, 14}, {9, 14}) == 1);
    CHECK(island.world.house(0, 8, 13) == nullptr);
    CHECK(island.world.cities()[0].inhabitants[0] == 0);
    CHECK(island.at(8, 13)->id == kGround);
    CHECK(island.city_at(8, 13) == 0);
    // Now the Kontor may go, and the city with it.
    CHECK(island.demolish({5, 10}, {5, 10}) == 1);
    CHECK(island.world.cities().empty());
    CHECK(island.city_at(8, 13) == sim::MapCell::kNoCity);
}

TEST_CASE("construction: the demolish preview shows the ground of only what the order removes") {
    Island island;
    island.found();
    REQUIRE(island.build({{kHouse, 8, 13, 0, 0}}).placed == 1);
    REQUIRE(island.build({{kRoad, 10, 12, 0, 0}}).placed == 1);
    sim::IslandMap& map = island.world.island(0).map;
    map.set_sprite(10, 14, static_cast<std::uint16_t>(island.buildings.by_id(kTree)->gfx));
    app::BuildTool tool(island.buildings);
    // Shows what the order at `spot` leaves, as the map view does, and puts the map back.
    struct Shown {
        std::vector<sim::TilePos> tiles;
        std::vector<std::uint32_t> ids;  // what each tile showed meanwhile
    };
    const auto preview = [&](sim::PlayerId player, const app::BuildTool::Spot& spot) {
        Shown shown;
        const auto order = tool.demolish_order(player, spot);
        if (!order) {
            return shown;
        }
        std::vector<std::pair<sim::TilePos, sim::MapCell>> saved;
        sim::show_demolished(island.world, island.buildings, *order, [&](std::uint32_t x, std::uint32_t y) {
            saved.emplace_back(sim::TilePos{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)}, map.top(x, y));
        });
        for (const auto& [t, cell] : saved) {
            shown.tiles.push_back(t);
            shown.ids.push_back(island.at(t.x, t.y)->id);
        }
        for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
            map.set_top_cell(static_cast<std::uint32_t>(it->first.x), static_cast<std::uint32_t>(it->first.y),
                             it->second);
        }
        return shown;
    };
    const auto contains = [](const Shown& shown, std::int32_t x, std::int32_t y) {
        return std::ranges::find(shown.tiles, sim::TilePos{x, y}) != shown.tiles.end();
    };
    // Nothing unless demolishing.
    CHECK(preview(0, {0, 9, 14}).tiles.empty());
    tool.set_mode(app::BuildTool::Mode::Demolish);
    // Hovering: the whole house a click there would remove shows its ground; bare ground nothing.
    const Shown hover = preview(0, {0, 9, 14});
    CHECK(hover.tiles.size() == 4);
    CHECK(contains(hover, 8, 13));
    CHECK(contains(hover, 9, 14));
    CHECK(std::ranges::all_of(hover.ids, [](std::uint32_t id) { return id == kGround; }));
    CHECK(island.at(8, 13)->id == kHouse);  // put back
    CHECK(preview(0, {0, 20, 20}).tiles.empty());
    // Dragging: the road and the tree are gone from the picture; the rectangle leaves the house standing.
    tool.press({0, 7, 12});
    const Shown drag = preview(0, {0, 10, 15});
    REQUIRE(drag.tiles.size() == 2);
    CHECK(contains(drag, 10, 12));
    CHECK(contains(drag, 10, 14));
    CHECK(std::ranges::all_of(drag.ids, [](std::uint32_t id) { return id == kGround; }));
    CHECK(island.at(10, 12)->id == kRoad);
    CHECK(island.at(10, 14)->id == kTree);
    const auto order = tool.demolish_order(0, {0, 10, 15});
    REQUIRE(order.has_value());
    CHECK(sim::plan_demolish(island.world, island.buildings, *order).size() == 2);
    // Another player's view shows none of them gone.
    CHECK(preview(1, {0, 10, 15}).tiles.empty());
    // A rectangle with nothing but houses in it takes the houses (Open1602).
    tool.release();
    tool.press({0, 7, 13});
    const Shown houses = preview(0, {0, 9, 15});
    CHECK(houses.tiles.size() == 4);
    CHECK(contains(houses, 8, 13));
    const auto only_houses = tool.demolish_order(0, {0, 9, 15});
    REQUIRE(only_houses.has_value());
    CHECK((sim::plan_demolish(island.world, island.buildings, *only_houses) == std::vector<sim::TilePos>{{8, 13}}));
}

namespace {

/// A coast in steps east of the Kontor: beach on (5, 13), (5, 14), (6, 14), (6, 15), (7, 15),
/// (7, 16), next to the straight beach of x = 4.
const std::vector<sim::TilePos> kStairs{{5, 13}, {5, 14}, {6, 14}, {6, 15}, {7, 15}, {7, 16}};

void lay_stairs(Island& island, const std::vector<sim::TilePos>& stairs = kStairs) {
    for (const sim::TilePos& t : stairs) {
        REQUIRE(island.world.island(0).map.place(*island.buildings.by_id(kBeach), t.x, t.y, 1, 0).ok());
    }
}

/// The pier drag's order, built: the tiles that became piers.
std::vector<sim::TilePos> piers_built(Island& island, const sim::BuildOrder& order) {
    std::vector<sim::TilePos> before;
    for (const sim::BuildItem& item : order.items) {
        if (island.at(item.x, item.y)->id == 21073) {
            before.push_back({item.x, item.y});
        }
    }
    (void)sim::execute_build(island.world, island.buildings, order, island.names, &island.events);
    std::vector<sim::TilePos> built;
    for (const sim::BuildItem& item : order.items) {
        if (island.at(item.x, item.y)->id == 21073 &&
            std::ranges::find(before, sim::TilePos{item.x, item.y}) == before.end()) {
            built.push_back({item.x, item.y});
        }
    }
    return built;
}

}  // namespace

TEST_CASE("construction: a pier drag along a coast in steps builds on every beach tile it crosses") {
    for (const bool backwards : {false, true}) {
        Island island;
        lay_stairs(island);
        island.found();
        app::BuildTool tool(island.buildings);
        tool.set_mode(app::BuildTool::Mode::Build);
        REQUIRE(tool.select(21073));
        // A quick drag: the mouse is pressed at one end and let go at the other, no tile between.
        const sim::TilePos from = backwards ? kStairs.back() : kStairs.front();
        const sim::TilePos to = backwards ? kStairs.front() : kStairs.back();
        tool.press({0, from.x, from.y});
        const auto order = tool.build_order(island.world, 0, {0, to.x, to.y});
        REQUIRE(order.has_value());
        std::vector<sim::TilePos> built = piers_built(island, *order);
        std::vector<sim::TilePos> expected = kStairs;
        if (backwards) {
            std::ranges::reverse(expected);
        }
        CHECK(built == expected);
    }
}

TEST_CASE("construction: a pier drag at 45 degrees builds on both tiles beside each corner it passes") {
    // Steps of one tile: east first, or south first (the mirror image). The line from end to end
    // goes exactly through the corners between them.
    const std::vector<std::vector<sim::TilePos>> coasts{
        {{5, 13}, {6, 13}, {6, 14}, {7, 14}, {7, 15}},
        {{5, 13}, {5, 14}, {6, 14}, {6, 15}, {7, 15}},
    };
    for (const std::vector<sim::TilePos>& coast : coasts) {
        for (const bool backwards : {false, true}) {
            Island island;
            lay_stairs(island, coast);
            island.found();
            app::BuildTool tool(island.buildings);
            tool.set_mode(app::BuildTool::Mode::Build);
            REQUIRE(tool.select(21073));
            const sim::TilePos from = backwards ? coast.back() : coast.front();
            const sim::TilePos to = backwards ? coast.front() : coast.back();
            tool.press({0, from.x, from.y});
            const auto order = tool.build_order(island.world, 0, {0, to.x, to.y});
            REQUIRE(order.has_value());
            CHECK(order->items.size() == 7);  // both tiles beside each of the two corners, once
            std::vector<sim::TilePos> built = piers_built(island, *order);
            std::vector<sim::TilePos> expected = coast;
            const auto by_place = [](const sim::TilePos& a, const sim::TilePos& b) {
                return std::tie(a.y, a.x) < std::tie(b.y, b.x);
            };
            std::ranges::sort(built, by_place);
            std::ranges::sort(expected, by_place);
            CHECK(built == expected);
        }
    }
}

TEST_CASE("construction: a pier drag that turns along the coast builds where the mouse went, not across the land") {
    Island island;
    lay_stairs(island);
    island.found();
    app::BuildTool tool(island.buildings);
    tool.set_mode(app::BuildTool::Mode::Build);
    REQUIRE(tool.select(21073));
    // Up the steps, round the corner onto the straight beach and down it.
    tool.press({0, 7, 16});
    for (const sim::TilePos t : {sim::TilePos{7, 15}, {6, 15}, {6, 14}, {5, 14}, {5, 13}, {4, 13}, {4, 14}, {4, 15}}) {
        tool.drag_to(app::BuildTool::Spot{0, t.x, t.y});
    }
    const auto order = tool.build_order(island.world, 0, {0, 4, 16});
    REQUIRE(order.has_value());
    const std::vector<sim::TilePos> expected{{7, 16}, {7, 15}, {6, 15}, {6, 14}, {5, 14},
                                             {5, 13}, {4, 13}, {4, 14}, {4, 15}, {4, 16}};
    CHECK(piers_built(island, *order) == expected);
    // The straight line from the press to the mouse ran over land: it stays land.
    CHECK(island.at(5, 16)->id == kGround);
    CHECK(island.at(6, 16)->id == kGround);
    tool.release();
}

TEST_CASE("construction: a market claims land; demolished, the land and what stands on it is lost") {
    Island island;
    island.found();
    REQUIRE(island.build({{kMarket, 11, 11, 0, 0}}).placed == 1);
    CHECK(island.city_at(16, 12) == 0);  // the market's circle (radius 5) goes further
    REQUIRE(island.build({{kRoad, 16, 12, 0, 0}}).placed == 1);
    CHECK(island.demolish({11, 11}, {11, 11}) == 1);
    CHECK(island.city_at(16, 12) == sim::MapCell::kNoCity);
    CHECK(island.at(16, 12)->id == kGround);  // no ruin record: the ground comes back
    CHECK(island.city_at(12, 11) == 0);       // the Kontor still covers this
}

TEST_CASE("construction: a market needs one full edge in the city, like the original") {
    Island island;
    island.found();
    // The Kontor's circle ends between x 14 and 15 on rows 11 and 12: the left edge is inside.
    REQUIRE(island.city_at(14, 11) == 0);
    REQUIRE(island.city_at(14, 12) == 0);
    REQUIRE(island.city_at(15, 11) == sim::MapCell::kNoCity);
    REQUIRE(island.city_at(15, 12) == sim::MapCell::kNoCity);
    // A house there is refused (S-008), the market stands and claims its circle.
    CHECK(island.build({{kHouse, 14, 11, 0, 0}}).items[0].refusal == sim::BuildRefusal::Territory);
    REQUIRE(island.build({{kMarket, 14, 11, 0, 0}}).placed == 1);
    CHECK(island.city_at(15, 11) == 0);
    CHECK(island.city_at(15, 12) == 0);
    // Demolished, it leaves only what the Kontor covers.
    CHECK(island.demolish({14, 11}, {14, 11}) == 1);
    CHECK(island.city_at(15, 11) == sim::MapCell::kNoCity);
    CHECK(island.city_at(14, 11) == 0);
    // Only a corner inside is not enough.
    REQUIRE(island.city_at(12, 16) == 0);
    REQUIRE(island.city_at(13, 16) == sim::MapCell::kNoCity);
    REQUIRE(island.city_at(12, 17) == sim::MapCell::kNoCity);
    CHECK(island.build({{kMarket, 12, 16, 0, 0}}).items[0].refusal == sim::BuildRefusal::Territory);
}

TEST_CASE("construction: with S-008 brought back every building needs only one edge in the city") {
    Island island;
    sim::OriginalBugs bugs;
    bugs.building_radius = true;
    island.world.set_original_bugs(bugs);
    island.found();
    REQUIRE(island.city_at(15, 11) == sim::MapCell::kNoCity);
    REQUIRE(island.build({{kHouse, 14, 11, 0, 0}}).placed == 1);
    CHECK(island.city_at(15, 11) == 0);  // the free land under it joins the city
    CHECK(island.city_at(15, 12) == 0);
    // A corner alone is still not enough.
    CHECK(island.build({{kHouse, 12, 16, 0, 0}}).items[0].refusal == sim::BuildRefusal::Territory);
}

TEST_CASE("construction: before a market goes, what would lose its land is counted (S-035)") {
    Island island;
    island.found();
    REQUIRE(island.build({{kMarket, 11, 11, 0, 0}}).placed == 1);
    REQUIRE(island.build({{kRoad, 16, 12, 0, 0}}).placed == 1);
    const sim::DemolishOrder market{0, 0, {11, 11}, {11, 11}};
    // Roads alone fall without asking: nothing worth a warning.
    CHECK(!sim::demolish_loss(island.world, island.buildings, market).any());
    REQUIRE(island.build({{kHouse, 15, 13, 0, 0}}).placed == 1);
    CHECK(island.city_at(16, 14) == 0);
    const sim::DemolishLoss loss = sim::demolish_loss(island.world, island.buildings, market);
    CHECK(loss.houses == 1);
    CHECK(loss.buildings == 0);
    CHECK(loss.any());
    // Demolishing the house itself takes no land from anything.
    CHECK(!sim::demolish_loss(island.world, island.buildings, sim::DemolishOrder{0, 0, {15, 13}, {15, 13}}).any());
    // Inside the Kontor's circle, nothing is lost with the market.
    island.demolish({15, 13}, {15, 13});
    REQUIRE(island.build({{kHouse, 8, 13, 0, 0}}).placed == 1);
    CHECK(!sim::demolish_loss(island.world, island.buildings, market).any());
}

TEST_CASE("construction: fields grow where the island is fertile, forest becomes meadow") {
    Island fertile;  // fertile for ware 46, ground Randwachs 100: every tile carries
    fertile.found();
    const sim::BuildPlan plan = fertile.build({{kField, 9, 12, 0, 0}});
    REQUIRE(plan.placed == 1);
    bool entry = false;
    for (const auto& g : fertile.world.growth().entries) {
        entry |= g.x == 9 && g.y == 12 && g.stage == 0;
    }
    CHECK(entry);
    // Demolished, the field gives back its ground.
    CHECK(fertile.demolish({9, 12}, {9, 12}) == 1);
    CHECK(fertile.at(9, 12)->id == kGround);

    // S-003: on an island where the crop does not grow, it cannot be planted.
    Island barren(0, 1);
    barren.found();
    std::size_t refused = 0;
    for (std::int32_t x = 7; x <= 12; ++x) {
        const sim::BuildPlan p = barren.build({{kField, x, 13, 0, 0}});
        refused += p.items[0].refusal == sim::BuildRefusal::Infertile ? 1U : 0U;
    }
    CHECK(refused == 4);  // pattern 0: 2 of 32 tiles carry (here x = 8 and 12)

    // With S-003 brought back they are planted withered and paid for, as the original does.
    Island original(0, 1);
    sim::OriginalBugs bugs;
    bugs.infertile_fields = true;
    original.world.set_original_bugs(bugs);
    original.found();
    const std::int32_t before = original.world.players()[0].money;
    const sim::BuildPlan withered = original.build({{kField, 7, 13, 0, 0}});
    REQUIRE(withered.placed == 1);
    CHECK(original.at(7, 13)->id != kField);
    CHECK(original.world.players()[0].money < before);
}

TEST_CASE("construction: with barren patches fertile every tile has the island's fertility") {
    // Poor ground, Randwachs 70 of 100: as in the original, it takes a share of the island's
    // fertility, so a crop the island grows fully still leaves tiles barren.
    const std::uint8_t tobacco = sim::ware::kTobaccoField;
    const auto barren = [&](bool even, std::uint32_t fertility, std::uint8_t climate, std::uint8_t drought) {
        Island island(fertility, climate);
        island.buildings.by_id(kGround)->edge_growth = 70 * 128 / 100;
        island.world.set_fertile_fields(even);
        std::size_t n = 0;
        for (std::int32_t y = 10; y < 18; ++y) {
            for (std::int32_t x = 6; x < 18; ++x) {
                n += sim::tile_fertile_at(island.world, island.buildings, 0, tobacco, x, y, drought) ? 0U : 1U;
            }
        }
        return n;
    };
    const std::uint32_t full = 1U << (tobacco - sim::ware::kCornField);
    CHECK(barren(false, full, 0, 0) > 0);
    CHECK(barren(true, full, 0, 0) == 0);
    // Tobacco in the north without its bit grows half: about half the tiles stay barren with the
    // setting too.
    const std::size_t half = barren(true, 0x0U, 0, 0);
    CHECK(half > 96 / 4);
    CHECK(half < 96 * 3 / 4);
    // An island that does not grow the crop still does not (but for the original's two tiles in 32).
    CHECK(barren(true, 0x0U, 1, 0) >= 96 * 28 / 32);
    // Droughts still take their share.
    CHECK(barren(true, full, 0, 0x60) > 0);
}

TEST_CASE("construction: the editor's crops grow otherwise than the climate has them, but for full ones") {
    const std::uint8_t tobacco = sim::ware::kTobaccoField;
    const std::uint32_t bit = 1U << (tobacco - sim::ware::kCornField);
    const auto fertility = [&](std::uint32_t full, std::uint8_t climate, std::uint32_t swapped) {
        Island island(full, climate);
        island.world.island(0).swapped_crops = swapped;
        return sim::island_fertility(island.world, island.world.islands()[0], tobacco);
    };
    CHECK(fertility(0, 0, 0) == 64);  // a crop of the north
    CHECK(fertility(0, 0, bit) == 0);
    CHECK(fertility(0, 1, 0) == 0);
    CHECK(fertility(0, 1, bit) == 64);
    CHECK(fertility(bit, 0, bit) == 128);
}

TEST_CASE("construction: with barren patches fertile the editor places a field on every tile") {
    Island island;  // fertile for ware 46
    island.found();
    island.buildings.by_id(kGround)->edge_growth = 70 * 128 / 100;
    sim::BuildOrder order;
    order.player = 0;
    order.island = 0;
    for (std::int32_t x = 6; x < 14; ++x) {
        order.items.push_back({kField, x, 13, 0, 0});
    }
    const auto placed = [&](bool even) {
        island.world.set_fertile_fields(even);
        return editor::place_buildings(island.world, island.buildings, order, island.names).plan.placed;
    };
    CHECK(placed(false) < order.items.size());
    CHECK(placed(true) == order.items.size());
}

TEST_CASE("construction: the rule for fertile fields is kept in the savegame") {
    const assets::BuildingTable buildings = make_buildings();
    for (const bool all : {false, true}) {
        sim::World world(60, 40);
        sim::Rules rules;
        rules.fertile_fields = all;
        rules.climate_crops = all;
        rules.big_ore_veins = all;
        rules.fire_over_at_towers = all;
        rules.stricken_stay = all;
        rules.reveal_resources = all;
        rules.map_visibility = all ? sim::MapVisibility::Fog : sim::MapVisibility::All;
        world.set_saved_rules(rules);
        auto bytes = sim::write_game(world, buildings);
        REQUIRE(bytes.ok());
        auto loaded = sim::read_game(*bytes, buildings);
        REQUIRE(loaded.ok());
        REQUIRE(loaded->saved_rules().has_value());
        CHECK(loaded->saved_rules()->fertile_fields == all);
        CHECK(loaded->saved_rules()->climate_crops == all);
        CHECK(loaded->saved_rules()->big_ore_veins == all);
        CHECK(loaded->saved_rules()->fire_over_at_towers == all);
        CHECK(loaded->saved_rules()->stricken_stay == all);
        CHECK(loaded->saved_rules()->reveal_resources == all);
        CHECK(loaded->saved_rules()->map_visibility == (all ? sim::MapVisibility::Fog : sim::MapVisibility::All));
    }
    CHECK(!sim::Rules::original().climate_crops);
    CHECK(!sim::Rules::original().big_ore_veins);
    CHECK(!sim::Rules::original().fertile_fields);
    CHECK(!sim::Rules::open1602().fertile_fields);
}

TEST_CASE("construction: a saved world started anew takes the chosen rules, a loaded game its own") {
    // A scenario written from a game keeps that game's RULE; its start (the scenario list, the
    // editor's test game) takes the rules chosen for it, a game that continues its own.
    const assets::BuildingTable buildings = make_buildings();
    const assets::FigureTable figures;
    sim::World world(60, 40);
    sim::Rules earlier;
    earlier.fertile_fields = false;
    world.set_saved_rules(earlier);
    const auto bytes = sim::write_game(world, buildings);
    REQUIRE(bytes.ok());
    sim::Rules chosen;
    chosen.fertile_fields = true;

    auto loaded = sim::read_game(*bytes, buildings);
    REQUIRE(loaded.ok());
    const sim::Simulation continued(*loaded, buildings, figures, chosen.started());
    CHECK(!continued.rules().industrialists);
    CHECK(!continued.rules().fertile_fields);
    CHECK(!loaded->fertile_fields());

    auto started = sim::read_game(*bytes, buildings);
    REQUIRE(started.ok());
    sim::begin_new_start(*started, 7);
    CHECK(!started->saved_rules().has_value());
    const sim::Simulation fresh(*started, buildings, figures, chosen.started());
    CHECK(fresh.rules().industrialists);
    CHECK(fresh.rules().fertile_fields);
    CHECK(started->fertile_fields());
    // The game saved of it keeps the rules it was started with.
    const auto saved = sim::write_game(*started, buildings, &fresh);
    REQUIRE(saved.ok());
    const auto again = sim::read_game(*saved, buildings);
    REQUIRE(again.ok());
    REQUIRE(again->saved_rules().has_value());
    CHECK(again->saved_rules()->fertile_fields);
    CHECK(again->saved_rules()->industrialists);
}

TEST_CASE("construction: a saved world started anew drops the balance values of its earlier rules") {
    // The values a rule brought were saved with the world's balance; a new start whose rules switch
    // that rule off must not keep them. Values of the packages stay.
    sim::Rules earlier;
    earlier.revised_bread = true;
    earlier.large_ship_holds = true;
    const std::vector<sim::BuildingValue> rule_buildings = sim::rule_building_values(earlier);
    const std::vector<sim::FigureValue> rule_figures = sim::rule_figure_values(earlier);
    REQUIRE(!rule_buildings.empty());
    REQUIRE(!rule_figures.empty());

    sim::World world(60, 40);
    sim::Balance balance;
    const sim::BuildingValue own{9999, sim::BuildingField::Produce, 3};  // a package's value
    sim::set_building_value(balance, own);
    sim::add_building_values(balance, rule_buildings);
    sim::add_figure_values(balance, rule_figures);
    world.set_balance(balance);
    world.set_saved_rules(earlier);

    sim::World resumed = world;
    sim::begin_new_start(world, 7);
    CHECK(world.balance().buildings == std::vector<sim::BuildingValue>{own});
    CHECK(world.balance().figures.empty());
    // A game that continues keeps them.
    CHECK(resumed.balance() == balance);
}

TEST_CASE("construction: forest is planted on every tile, fertile or not") {
    // The fertility check of S-003 is for crops that wither. Trees have no withered record; the
    // original plants them everywhere and the forester harvests them everywhere.
    for (const std::uint32_t fertility : {0x0U, 0x2U, 1U << (53 - 45)}) {
        Island island(fertility);
        island.found();
        for (std::int32_t x = 7; x <= 12; ++x) {
            const sim::BuildPlan p = island.build({{kSapling, x, 13, 0, 0}});
            CHECK(p.items[0].refusal == sim::BuildRefusal::None);
            CHECK(island.at(x, 13)->id == kSapling);
        }
    }
    // During a drought too, the tree is planted as a growing tree, not as anything withered.
    Island dry(0x0U);
    dry.found();
    dry.world.island(0).drought.strength = 0x40;
    REQUIRE(dry.build({{kSapling, 9, 14, 0, 0}}).placed == 1);
    CHECK(dry.at(9, 14)->id == kSapling);
}

TEST_CASE("construction: building and demolishing are commands of the simulation") {
    Island island;
    assets::FigureTable figures;
    sim::Simulation simulation(island.world, island.buildings, figures);
    simulation.set_city_names(island.names);
    sim::BuildOrder order;
    order.player = 0;
    order.island = 0;
    order.items = {{kKontor, 5, 10, 0, 0}};
    order.ship = island.world.ships()[0].id;
    const std::uint64_t seq = simulation.submit(order);
    CHECK(island.world.cities().empty());  // applied at the next tick
    simulation.tick();
    REQUIRE(island.world.cities().size() == 1);
    auto results = simulation.take_command_results();
    REQUIRE(results.size() == 1);
    CHECK(results[0].sequence == seq);
    REQUIRE(results[0].build.has_value());
    CHECK(results[0].build->placed == 1);
    bool founded = false;
    for (const auto& e : simulation.take_construction_events()) {
        founded |= e.kind == sim::ConstructionEvent::Kind::CityFounded;
    }
    CHECK(founded);
    // While paused, commands still apply.
    simulation.set_speed(0);
    simulation.submit(sim::DemolishOrder{0, 0, {5, 10}, {5, 10}});
    simulation.advance(100);
    CHECK(island.world.cities().empty());
}

TEST_CASE("construction: a new city shows its island to the other players as the game setting says") {
    const auto founded_seen_by_other = [](sim::Reveal reveal) {
        Island island;
        assets::FigureTable figures;
        sim::Rules rules;
        rules.reveal = reveal;
        sim::Simulation simulation(island.world, island.buildings, figures, rules);
        simulation.set_city_names(island.names);
        sim::BuildOrder order;
        order.player = 0;
        order.island = 0;
        order.items = {{kKontor, 5, 10, 0, 0}};
        order.ship = island.world.ships()[0].id;
        simulation.submit(order);
        simulation.tick();
        REQUIRE(island.world.cities().size() == 1);
        CHECK(island.world.islands()[0].discovered_by(0));  // the founder always
        return island.world.islands()[0].discovered_by(1);
    };
    // As the original and with all settlements shown: at once.
    CHECK(founded_seen_by_other(sim::Reveal::Original));
    CHECK(founded_seen_by_other(sim::Reveal::All));
    // Nothing: the others find the island by ship.
    CHECK(!founded_seen_by_other(sim::Reveal::None));
}

TEST_CASE("construction: the game setting decides what a demolition gives back") {
    const auto house_back = [](sim::Refund mode, std::uint8_t percent) {
        Island island;
        island.found();
        sim::Rules rules;
        rules.demolish_refund = mode;
        rules.refund_percent = percent;
        REQUIRE(island.build({{kHouse, 8, 13, 0, 0}}).placed == 1);  // 10 gold, 1 t wood
        const std::int32_t money = island.world.players()[0].money;
        const std::uint32_t wood = island.world.cities()[0].stock(island.buildings.materials().wood);
        sim::DemolishOrder order{0, 0, {8, 13}, {8, 13}};
        const sim::DemolishResult r =
            sim::execute_demolish(island.world, island.buildings, order, nullptr, rules.refund_share());
        CHECK(r.removed == 1);
        CHECK(island.world.players()[0].money == money + r.refund.money);
        CHECK(island.world.cities()[0].stock(island.buildings.materials().wood) == wood + r.refund.wood);
        return r.refund;
    };
    // Original: nothing.
    const sim::BuildBill none = house_back(sim::Refund::None, 50);
    CHECK(none.money == 0);
    CHECK(none.wood == 0);
    // Full: everything.
    const sim::BuildBill full = house_back(sim::Refund::Full, 50);
    CHECK(full.money == 10);
    CHECK(full.wood == 32);
    // Partial: the share, rounded down (1/32 t for goods).
    const sim::BuildBill half = house_back(sim::Refund::Partial, 50);
    CHECK(half.money == 5);
    CHECK(half.wood == 16);
    const sim::BuildBill quarter = house_back(sim::Refund::Partial, 25);
    CHECK(quarter.money == 2);
    CHECK(quarter.wood == 8);
    CHECK(sim::Rules::original().refund_share() == 0);
}

TEST_CASE("construction: refunded goods only fill the free room of the warehouse") {
    Island island;
    island.found();
    REQUIRE(island.build({{kHouse, 8, 13, 0, 0}}).placed == 1);
    sim::City* city = island.world.city(0, 0);
    city->capacity = 30 * 32;
    city->goods[island.buildings.materials().wood] = 30 * 32;  // full
    sim::DemolishOrder order{0, 0, {8, 13}, {8, 13}};
    const sim::DemolishResult r = sim::execute_demolish(island.world, island.buildings, order, nullptr, 100);
    CHECK(r.refund.wood == 0);
    CHECK(r.refund.money == 10);
    CHECK(city->stock(island.buildings.materials().wood) == 30 * 32);
}

TEST_CASE("construction: a castle makes its city proud, once per player") {
    Island island;
    island.found();
    island.world.player(0)->infra_mask = 0xFFFFFFFFU;
    REQUIRE(island.build({{kCastle, 10, 12, 0, 0}}).placed == 1);
    CHECK(island.world.city(0, 0)->satisfaction_bonus == 800);
    CHECK(island.world.players()[0].castles_built == 1);
    const sim::BuildPlan again = island.build({{kCastle, 10, 15, 0, 0}});
    CHECK(again.placed == 0);
    CHECK(again.items[0].refusal == sim::BuildRefusal::Limit);
    CHECK(island.world.city(0, 0)->satisfaction_bonus == 800);
}

TEST_CASE("construction: the last allowed triumphal arch locks its level again") {
    Island island;
    island.found();
    sim::Player& p = *island.world.player(0);
    p.infra_mask = 0xFFFFFFFFU;
    p.set_unlocked(13, false);
    p.arches_allowed = 2;
    p.arches_built = 1;                                        // one allowance used up without an arch
    CHECK(island.build({{kArch, 10, 12, 0, 0}}).placed == 0);  // the level is missing
    p.set_unlocked(13, true);
    REQUIRE(island.build({{kArch, 10, 12, 0, 0}}).placed == 1);
    CHECK(p.arches_built == 2);
    CHECK(!p.unlocked(13));
    CHECK(island.build({{kArch, 10, 15, 0, 0}}).placed == 0);
}

TEST_CASE("construction: the castle limit holds anywhere in an order, not only for its first item") {
    Island island;
    island.found();
    island.world.player(0)->infra_mask = 0xFFFFFFFFU;
    const sim::BuildPlan plan = island.build({{kRoad, 9, 11, 0, 0}, {kCastle, 10, 12, 0, 0}, {kCastle, 10, 15, 0, 0}});
    CHECK(plan.items[0].refusal == sim::BuildRefusal::None);
    CHECK(plan.items[1].refusal == sim::BuildRefusal::None);
    CHECK(plan.items[2].refusal == sim::BuildRefusal::Limit);
    CHECK(island.world.players()[0].castles_built == 1);
}

TEST_CASE("construction: the build preview knows the piers a new Kontor lays, not an upgraded one's") {
    Island island;
    const assets::BuildingType* kontor = island.buildings.by_id(kKontor);
    REQUIRE(kontor != nullptr);
    // Turned to the beach on its left (rotation 2), as founding turns it.
    const std::vector<sim::TilePos> piers =
        sim::kontor_pier_tiles(island.world, island.buildings, 0, *kontor, 5, 10, 2, sim::MapCell::kNoCity);
    CHECK(piers == std::vector<sim::TilePos>({{4, 10}, {4, 11}, {4, 12}}));
    island.found();
    for (const sim::TilePos& t : piers) {
        CHECK(island.at(t.x, t.y)->id == 21073);
    }
    // Where a Kontor stands already, building it again (a step up) lays none.
    CHECK(sim::kontor_pier_tiles(island.world, island.buildings, 0, *kontor, 5, 10, 2, island.city_at(5, 10)).empty());
}

TEST_CASE("construction: walls and towers on the beach, piers in front of a new Kontor") {
    Island island;
    island.found();
    // The Kontor at (5, 10), turned to the beach on its left, lays piers along x 4.
    for (std::int32_t y = 10; y < 13; ++y) {
        const sim::MapCell& c = island.world.islands()[0].map.top(4, static_cast<std::uint32_t>(y));
        REQUIRE(island.at(4, y) != nullptr);
        CHECK(island.at(4, y)->kind == 30);
        CHECK(c.rotation == 2);
        CHECK(c.city == island.city_at(5, 10));
    }
    // A wall on the beach becomes the beach wall, turned like the beach; it costs the land wall.
    const std::int32_t money = island.world.players()[0].money;
    REQUIRE(island.build({{kWall, 4, 15, 0, 0}}).placed == 1);
    REQUIRE(island.at(4, 15) != nullptr);
    CHECK(island.at(4, 15)->id == 22541);
    CHECK(island.world.islands()[0].map.top(4, 15).rotation == 1);
    CHECK(island.world.players()[0].money == money - 18);
    // A second one below joins it: straight north-south, the sea still west.
    REQUIRE(island.build({{kWall, 4, 16, 0, 0}}).placed == 1);
    CHECK(island.at(4, 16)->id == 22541);
    CHECK(island.world.islands()[0].map.top(4, 16).rotation == 1);
    CHECK(island.world.islands()[0].map.top(4, 15).rotation == 1);
    // A land wall next to it on the ground stays a land wall; the beach wall turns into a curve.
    REQUIRE(island.build({{kWall, 5, 15, 0, 0}}).placed == 1);
    CHECK(island.at(5, 15)->kind == 4);
    CHECK(island.at(4, 15)->id == 22542);
    // A tower on the beach is the beach tower; a gate does not stand on the beach.
    REQUIRE(island.build({{kTower, 4, 18, 0, 0}}).placed == 1);
    CHECK(island.at(4, 18)->kind == 7);
    const sim::BuildPlan gate = island.build({{kGate, 4, 13, 0, 0}});
    CHECK(gate.placed == 0);
    CHECK(gate.items[0].refusal == sim::BuildRefusal::Terrain);
    // Demolished, the beach comes back.
    CHECK(island.demolish({4, 18}, {4, 18}) == 1);
    CHECK(island.at(4, 18)->id == kBeach);
}

TEST_CASE("construction: the water mill turns its wheel to the river") {
    // The river west of the mill: rotation 0; east of it: 2 (the shipyard's sides the other way round).
    for (const auto& [x, rotation] : {std::pair<std::int32_t, std::uint8_t>{9, 0}, {8, 2}}) {
        Island island(0x2U, 0, 9);
        island.found();
        const sim::BuildPlan plan = island.build({{kWaterMill, x, 9, 1, 0}});
        REQUIRE(plan.placed == 1);
        CHECK(plan.items[0].rotation == rotation);
        CHECK(island.world.islands()[0].map.top(static_cast<std::uint32_t>(x), 9).rotation == rotation);
    }
    // Away from the river it does not stand.
    Island island(0x2U, 0, 9);
    island.found();
    const sim::BuildPlan plan = island.build({{kWaterMill, 6, 14, 0, 0}});
    CHECK(plan.placed == 0);
    CHECK(plan.items[0].refusal == sim::BuildRefusal::NoRiver);
}

TEST_CASE("construction: no build order lays sea or beach into the land") {
    // Water and beach are landscape: neither a player nor a computer builds them on open ground,
    // even when an order names them (a computer once planted a fisher's sea as fields).
    Island island;
    island.found();
    for (const std::uint32_t terrain : {kSea, kBeach}) {
        const sim::BuildPlan plan = island.build({{terrain, 6, 14, 0, 0}});
        CHECK(plan.placed == 0);
        CHECK(plan.items[0].refusal == sim::BuildRefusal::Terrain);
    }
    CHECK(island.build({{kField, 6, 14, 0, 0}}).placed == 1);  // a field on the same tile is fine
}

TEST_CASE("construction: a stone wall replaces a palisade, never the other way round") {
    Island island;
    island.found();
    // A palisade of three pieces, the first on the beach.
    REQUIRE(island.build({{22521, 4, 15, 0, 0}, {22521, 5, 15, 0, 0}, {22521, 6, 15, 0, 0}}).placed == 3);
    CHECK(island.at(4, 15)->kreuz_base == 33);
    CHECK(island.at(5, 15)->kreuz_base == 30);
    // The stone wall is built over it, piece by piece, and joins as the palisade did.
    REQUIRE(island.build({{kWall, 4, 15, 0, 0}, {kWall, 5, 15, 0, 0}, {kWall, 6, 15, 0, 0}}).placed == 3);
    CHECK(island.at(4, 15)->kreuz_base == 20);
    CHECK(island.at(5, 15)->kreuz_base == 17);
    CHECK(island.at(6, 15)->kreuz_base == 17);
    // Not back: a palisade does not replace a stone wall, on land or on the beach.
    for (const std::int32_t x : {4, 6}) {
        const sim::BuildPlan back = island.build({{22521, x, 15, 0, 0}});
        CHECK(back.placed == 0);
        CHECK(back.items[0].refusal == sim::BuildRefusal::Terrain);
    }
    CHECK(island.at(6, 15)->kreuz_base == 17);
}

TEST_CASE("construction: what the build menu offers") {
    sim::Player p;
    assets::BuildingType house;
    CHECK(sim::building_available(p, house));  // level 0: always
    assets::BuildingType school;
    school.infra = 3;
    CHECK(!sim::building_available(p, school));
    p.infra_mask = 1U << 2U;
    CHECK(sim::building_available(p, school));
    // Castle and cathedral once, monument and arch by allowance; the level is needed as well.
    assets::BuildingType castle;
    castle.infra = 11;
    p.infra_mask |= 1U << 10U;
    CHECK(sim::building_available(p, castle));
    p.castles_built = 1;
    CHECK(!sim::building_available(p, castle));
    assets::BuildingType arch;
    arch.infra = 13;
    p.infra_mask |= 1U << 12U;
    CHECK(!sim::building_available(p, arch));
    p.arches_allowed = 1;
    CHECK(sim::building_available(p, arch));
    p.arches_built = 1;
    CHECK(!sim::building_available(p, arch));
    assets::BuildingType monument;
    monument.infra = 14;
    p.monuments_allowed = 2;
    CHECK(!sim::building_available(p, monument));  // level 14 not unlocked
    p.infra_mask |= 1U << 13U;
    CHECK(sim::building_available(p, monument));
}

TEST_CASE("construction: buildings of mods may use sprites from 8192 on (review point 30)") {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 8\n  Size: 1, 1\n"
        "  @Nummer: 1\n  Id: 20702\n  Kind: 1\n  Gfx: 8200\n  Size: 2, 2\n"
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    const assets::BuildingType* mod = table->by_id(20702);
    REQUIRE(mod != nullptr);
    sim::IslandMap map(4, 4);
    REQUIRE(map.place(*mod, 1, 1, 0, 0).ok());
    // The masked sprite of the original's grid (8200 & 0x1FFF = 8) would be the ground.
    CHECK(map.top(1, 1).sprite >= 8200);
    const sim::SubTile tile = map.sub_tile(*table, 2, 2);
    CHECK(tile.building == mod);
    CHECK(tile.origin_x == 1);
    CHECK(tile.origin_y == 1);

    // Sprites must stay below the empty tile's 0xFFFF.
    const auto too_far = assets::cod::parse(
        "Objekt: HAUS\n  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 65534\n  Size: 1, 2\nEndObj\n", types);
    CHECK(!assets::BuildingTable::from_cod(too_far).ok());
}

TEST_CASE(
    "buildings: a modded haeuser.cod is refused where a number names something, saturated where it counts (HI-10, "
    "HI-17)") {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto load = [&](const std::string& lines) {
        const auto doc = assets::cod::parse(
            "Objekt: HAUS\n  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 8\n" + lines + "EndObj\n", types);
        return assets::BuildingTable::from_cod(doc);
    };
    const auto prodtyp = [&](const std::string& line) {
        return load("  Objekt: HAUS_PRODTYP\n    Kind: 9\n    " + line + "\n  EndObj\n");
    };
    REQUIRE(load("").ok());
    // Names of wares, figures, groups, ore mountains and ruins: beyond their range they would name
    // another one after a cast.
    CHECK(prodtyp("Ware: 255").ok());
    CHECK(!prodtyp("Ware: 258").ok());
    CHECK(!prodtyp("Rohstoff: 300").ok());
    CHECK(!prodtyp("Workstoff: 256").ok());
    CHECK(!prodtyp("Figurnr: 70000").ok());
    CHECK(!prodtyp("BGruppe: 256").ok());
    CHECK(!prodtyp("Erzbergnr: 256").ok());
    CHECK(!load("  Ruinenr: 300\n").ok());
    // A negative cost would pay for building.
    CHECK(!load("  Objekt: HAUS_BAUKOST\n    Money: -5\n  EndObj\n").ok());
    // Amounts saturate instead of wrapping.
    auto big = prodtyp("Maxlager: 200000000");
    REQUIRE(big.ok());
    CHECK(big->by_id(20101)->max_stock == 0xFFFF'FFFFU);
    auto counts = load("  RandAnz: -1\n  RandAdd: 70000\n");
    REQUIRE(counts.ok());
    CHECK(counts->by_id(20101)->rand_count == 0);
    CHECK(counts->by_id(20101)->rand_add == 0xFFFF);
    // Clamped before the product: no signed overflow (UBSan reports one), the largest values.
    auto fast = load("  Wegspeed: 100000000\n  Randwachs: 20000000\n");
    REQUIRE(fast.ok());
    CHECK(fast->by_id(20101)->walk_speed[0] == 126);
    CHECK(fast->by_id(20101)->edge_growth == 255);
    auto slow = load("  Wegspeed: -100000000\n  Randwachs: -20000000\n");
    REQUIRE(slow.ok());
    CHECK(slow->by_id(20101)->walk_speed[0] == 1);
    CHECK(slow->by_id(20101)->edge_growth == 0);
}

TEST_CASE("construction: sand floor among the meadows counts as poor ground unless the file rates it") {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto table = [&](const char* sand_extra) {
        return assets::BuildingTable::from_cod(
            assets::cod::parse(std::string("Objekt: HAUS\n"
                                           "  @Nummer: 0\n  Id: 22702\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n"
                                           "  @Nummer: 1\n  Id: 22708\n  Kind: 11\n  Gfx: 1\n  Size: 1, 1\n") +
                                   sand_extra +
                                   "  @Nummer: 2\n  Id: 20122\n  Kind: 11\n  Gfx: 2\n  Size: 1, 1\n"
                                   "  @Nummer: 3\n  Id: 20124\n  Kind: 11\n  Gfx: 3\n  Size: 1, 1\n"
                                   "EndObj\n",
                               types));
    };
    auto plain = table("");
    REQUIRE(plain.ok());
    CHECK(plain->by_id(22702)->edge_growth == 128);  // grass keeps the full Randwachs
    CHECK(plain->by_id(22708)->edge_growth == 32);   // bare sand like the desert floor, 25 %
    CHECK(plain->by_id(20122)->edge_growth == 64);   // half sand, 50 %
    CHECK(plain->by_id(20124)->edge_growth == 96);   // mostly grass, 75 %
    // A file (a mod) that gives the sand a Randwachs of its own keeps it.
    auto rated = table("  Randwachs: 100\n");
    REQUIRE(rated.ok());
    CHECK(rated->by_id(22708)->edge_growth == 128);
}

TEST_CASE("construction: \"plant all farm fields\" at a forester mixes the trees' variants like the build tool") {
    Island island;
    island.found();
    REQUIRE(island.build({{kForester, 9, 12, 0, 0}}).placed == 1);
    std::size_t first = 0;
    std::size_t second = 0;
    for (const std::uint32_t seed : {1U, 2U}) {
        const auto order = sim::plant_fields_order(island.world, island.buildings, 0, 0, {9, 12}, kSapling, seed);
        REQUIRE(order);
        REQUIRE(order->items.size() > 8);
        for (const sim::BuildItem& item : order->items) {
            first += item.building == kSapling ? 1U : 0U;
            second += item.building == kSapling2 ? 1U : 0U;
        }
        // The same seed gives the same trees, so the order is the same on every computer.
        const auto again = sim::plant_fields_order(island.world, island.buildings, 0, 0, {9, 12}, kSapling, seed);
        REQUIRE(again);
        for (std::size_t i = 0; i < order->items.size(); ++i) {
            CHECK(again->items[i].building == order->items[i].building);
        }
    }
    CHECK(first > 0);
    CHECK(second > 0);
    CHECK(first + second > 16);
}

TEST_CASE("construction: a soldier on the footprint stops a building, one beside it does not (TB-7)") {
    Island island;
    island.found();
    const auto unit = [&](std::int32_t tx, std::int32_t ty) {
        sim::Soldier s;
        s.place_cell(2 * (10 + tx), 2 * (10 + ty));  // the island lies at world tile (10, 10)
        s.owner = 1;
        island.world.add_soldier(s);
    };
    unit(9, 14);   // on the house at (8, 13), 2 x 2
    unit(16, 13);  // two tiles right of the house at (12, 13)
    const sim::BuildPlan plan = island.build({{kHouse, 8, 13, 0, 0}, {kHouse, 12, 13, 0, 0}});
    CHECK(plan.items[0].refusal == sim::BuildRefusal::UnitInTheWay);
    CHECK(plan.items[1].refusal == sim::BuildRefusal::None);
    CHECK(plan.placed == 1);
}

TEST_CASE("construction: a building planned in another's place sees its ground, and the map stays as it was") {
    // t70: a house was pulled down for a doctor a soldier then stood in the way of.
    Island island;
    island.found();
    REQUIRE(island.build({{kHouse, 8, 13, 0, 0}}).placed == 1);
    const assets::BuildingType* house = island.at(8, 13);
    sim::BuildOrder order;
    order.player = 0;
    order.island = 0;
    order.items.assign(1, sim::BuildItem{kHouse, 8, 13, 0, 0});
    CHECK(sim::plan_build(island.world, island.buildings, order).items[0].refusal == sim::BuildRefusal::Terrain);
    CHECK(sim::plan_replace(island.world, island.buildings, order, {8, 13}).items[0].refusal ==
          sim::BuildRefusal::None);
    CHECK(island.at(8, 13) == house);
    CHECK(island.at(9, 14) == house);
    sim::Soldier s;
    s.place_cell(2 * (10 + 9), 2 * (10 + 14));  // the island lies at world tile (10, 10)
    s.owner = 1;
    island.world.add_soldier(s);
    CHECK(sim::plan_replace(island.world, island.buildings, order, {8, 13}).items[0].refusal ==
          sim::BuildRefusal::UnitInTheWay);
    CHECK(island.at(8, 13) == house);
    // No building there: as plan_build.
    order.items[0].x = 12;
    CHECK(sim::plan_replace(island.world, island.buildings, order, {12, 13}).items[0].refusal ==
          sim::BuildRefusal::None);
}

TEST_CASE("construction: no watchtower within its range and two tiles of an enemy soldier") {
    Island island;
    island.found();
    const auto soldier = [&](std::int32_t tx, std::int32_t ty) {
        sim::Soldier s;
        s.place_cell(2 * (10 + tx), 2 * (10 + ty));  // the island lies at world tile (10, 10)
        s.owner = 1;
        s.island = 0;
        island.world.add_soldier(s);
    };
    soldier(8, 20);  // 10 tiles below the tower at (8, 10): its range of 8 and 2 more
    sim::Relation& war = island.world.diplomacy().relation(0, 1);
    war.peace = sim::Treaty::None;
    island.world.diplomacy().relation(1, 0).peace = sim::Treaty::None;
    REQUIRE(island.world.diplomacy().hostile(0, 1));
    CHECK(island.build({{kTower, 8, 10, 0, 0}}).items[0].refusal == sim::BuildRefusal::EnemyNear);
    // At peace, or as in the original: it may be built.
    sim::OriginalBugs bugs;
    bugs.towers_near_enemies = true;
    island.world.set_original_bugs(bugs);
    CHECK(island.build({{kTower, 8, 10, 0, 0}}).placed == 1);
    island.world.set_original_bugs(sim::OriginalBugs{});
    // Beyond the range and the two tiles it may be built.
    CHECK(island.build({{kTower, 8, 7, 0, 0}}).items[0].refusal == sim::BuildRefusal::None);
}

TEST_CASE("construction: the key \"plant all farm fields\" plants the farm's open ground, the nearest first") {
    Island island(1U << (46 - 45));  // fertile for the crop
    island.found();
    REQUIRE(island.build({{kPlantation, 9, 12, 0, 0}}).placed == 1);
    REQUIRE(island.build({{kField, 11, 14, 0, 0}}).placed == 1);  // a field it has already
    REQUIRE(island.build({{kRoad, 12, 11, 0, 0}}).placed == 1);
    island.world.island(0).map.set_sprite(8, 11, static_cast<std::uint16_t>(island.buildings.by_id(kTree)->gfx));
    const auto order = sim::plant_fields_order(island.world, island.buildings, 0, 0, {9, 12}, kField);
    REQUIRE(order);
    REQUIRE(!order->items.empty());
    CHECK(order->player == 0);
    bool over_tree = false;
    for (const sim::BuildItem& item : order->items) {
        CHECK(item.building == kField);
        // Not on the plantation, the field, the road or the Kontor (x 5..6, y 10..12).
        CHECK(!(item.x >= 9 && item.x <= 10 && item.y >= 12 && item.y <= 13));
        CHECK(!(item.x == 11 && item.y == 14));
        CHECK(!(item.x == 12 && item.y == 11));
        CHECK(!(item.x >= 5 && item.x <= 6 && item.y >= 10 && item.y <= 12));
        over_tree |= item.x == 8 && item.y == 11;
    }
    // The forest is cleared for the crop.
    CHECK(over_tree);
    // The nearest first: a tile next to the plantation.
    const sim::BuildItem& first = order->items.front();
    CHECK(first.x >= 8);
    CHECK(first.x <= 11);
    CHECK(first.y >= 11);
    CHECK(first.y <= 14);
    // As much as the money pays for: 12 gold, two fields of 5.
    island.world.player(0)->money = 12;
    sim::BuildOrder o = *order;
    CHECK(sim::execute_build(island.world, island.buildings, o, island.names, nullptr).placed == 2);
    CHECK(island.at(first.x, first.y)->id == kField);
    // Nothing for another building, another player's farm or a field that is not its own.
    CHECK(!sim::plant_fields_order(island.world, island.buildings, 0, 0, {5, 10}, kField));
    CHECK(!sim::plant_fields_order(island.world, island.buildings, 1, 0, {9, 12}, kField));
    CHECK(!sim::plant_fields_order(island.world, island.buildings, 0, 0, {9, 12}, kSapling));
    // With money for all of it the tree gives way to a field and the road stays.
    island.world.player(0)->money = 100000;
    sim::BuildOrder all = *order;
    CHECK(sim::execute_build(island.world, island.buildings, all, island.names, nullptr).placed > 2);
    CHECK(island.at(8, 11)->id == kField);
    CHECK(island.at(12, 11)->kind == assets::kind::kRoad);
}

TEST_CASE("construction: \"plant all farm fields\" plants withered fields anew where the crop grows") {
    const auto wither = [](Island& island, std::int32_t x, std::int32_t y) {
        island.world.island(0).map.set_sprite(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y),
                                              static_cast<std::uint16_t>(island.buildings.by_id(21304)->gfx));
    };
    const auto ordered = [](const Island& island, std::uint32_t field, std::int32_t x, std::int32_t y) {
        const auto order = sim::plant_fields_order(island.world, island.buildings, 0, 0, {9, 12}, field);
        REQUIRE(order);
        return std::ranges::any_of(order->items, [&](const sim::BuildItem& i) { return i.x == x && i.y == y; });
    };
    Island island;  // the crop grows on every tile
    island.found();
    REQUIRE(island.build({{kPlantation, 9, 12, 0, 0}}).placed == 1);
    wither(island, 11, 14);
    CHECK(ordered(island, kField, 11, 14));
    sim::BuildOrder order = *sim::plant_fields_order(island.world, island.buildings, 0, 0, {9, 12}, kField);
    CHECK(sim::execute_build(island.world, island.buildings, order, island.names, nullptr).placed > 0);
    CHECK(island.at(11, 14)->id == kField);

    // Where the crop does not grow the withered field stays: planting it would only cost money.
    Island barren(0, 1);
    barren.found();
    REQUIRE(barren.build({{kPlantation, 9, 12, 0, 0}}).placed == 1);
    std::size_t planted = 0;
    for (std::int32_t x = 7; x <= 12; ++x) {
        wither(barren, x, 14);
        const bool grows = sim::tile_fertile(barren.world, barren.buildings, 0, 46, x, 14);
        CHECK(ordered(barren, kField, x, 14) == grows);
        planted += grows ? 1U : 0U;
    }
    CHECK(planted < 6);

    // Another crop's withered field: left alone while the drought it comes back from lasts.
    Island other;
    other.found();
    REQUIRE(other.build({{kForester, 9, 12, 0, 0}}).placed == 1);
    wither(other, 11, 14);
    CHECK(ordered(other, kSapling, 11, 14));
    other.world.island(0).drought.strength = 64;
    CHECK(!ordered(other, kSapling, 11, 14));
}

TEST_CASE("construction: \"plant all farm fields\" at a forester leaves the standing forest") {
    Island island;
    island.found();
    REQUIRE(island.build({{kForester, 9, 12, 0, 0}}).placed == 1);
    island.world.island(0).map.set_sprite(8, 11, static_cast<std::uint16_t>(island.buildings.by_id(kTree)->gfx));
    const auto order = sim::plant_fields_order(island.world, island.buildings, 0, 0, {9, 12}, kSapling);
    REQUIRE(order);
    REQUIRE(!order->items.empty());
    for (const sim::BuildItem& item : order->items) {
        CHECK(!(item.x == 8 && item.y == 11));
    }
}

TEST_CASE("construction: \"plant all farm fields\" at a pasture demolishes its trees as the player would by hand") {
    // Two islands alike: on the one the key's trees are taken down, on the other the same trees
    // by hand, click by click; both end the same.
    Island key;
    Island hand;
    for (Island* island : {&key, &hand}) {
        island->found();
        REQUIRE(island->build({{kPasture, 9, 12, 0, 0}}).placed == 1);
        sim::IslandMap& map = island->world.island(0).map;
        const auto gfx = [&](std::uint32_t id) { return static_cast<std::uint16_t>(island->buildings.by_id(id)->gfx); };
        // A planted tree on meadow, a young one on bare ground, and a tree of the island's own wood,
        // whose ground is the tree itself.
        map.set_sprite(8, 11, gfx(kTree));
        sim::MapCell meadow = map.ground(8, 11);
        meadow.sprite = gfx(kMeadow);
        map.set_ground_cell(8, 11, meadow);
        map.set_sprite(11, 14, gfx(kSapling));
        map.set_sprite(7, 13, gfx(kTree));
        sim::MapCell wood = map.ground(7, 13);
        wood.sprite = gfx(kTree);
        map.set_ground_cell(7, 13, wood);
        map.set_sprite(12, 12, gfx(kMeadow));
    }
    // The pasture has no field order: the key only clears.
    CHECK(!sim::plant_fields_order(key.world, key.buildings, 0, 0, {9, 12}, kMeadow));
    CHECK(sim::pasture_clearing(key.world, key.buildings, 1, 0, {9, 12}).empty());  // not that player's
    const std::vector<sim::TilePos> trees = sim::pasture_clearing(key.world, key.buildings, 0, 0, {9, 12});
    REQUIRE(trees.size() == 3);
    for (const sim::TilePos& at : trees) {
        CHECK(key.demolish(at, at) == 1);
    }
    for (const sim::TilePos at : {sim::TilePos{8, 11}, sim::TilePos{11, 14}, sim::TilePos{7, 13}}) {
        CHECK(hand.demolish(at, at) == 1);
    }
    for (std::int32_t y = 0; y < 30; ++y) {
        for (std::int32_t x = 0; x < 30; ++x) {
            const assets::BuildingType* a = key.at(x, y);
            const assets::BuildingType* b = hand.at(x, y);
            CHECK((a == nullptr ? 0U : a->id) == (b == nullptr ? 0U : b->id));
        }
    }
    // Felled, the forest gives way to meadow, bare ground stays bare, and the meadow stays.
    CHECK(key.at(8, 11)->id == kMeadow);
    CHECK(key.at(7, 13)->id == kMeadow);
    CHECK(key.at(11, 14)->id == kGround);
    CHECK(key.at(12, 12)->id == kMeadow);
    // Outside the catchment the wood stands.
    CHECK(key.at(20, 5)->id == kTree);
}

TEST_CASE("construction: \"plant all farm fields\" plants over ruins and clears them off a pasture (issue #1220)") {
    struct Case {
        std::uint32_t farm;
        std::uint32_t field;  // 0: a pasture
    };
    for (const Case c : {Case{kPlantation, kField}, Case{kForester, kSapling}, Case{kPasture, 0}}) {
        Island island;
        island.found();
        REQUIRE(island.build({{c.farm, 9, 12, 0, 0}}).placed == 1);
        sim::IslandMap& map = island.world.island(0).map;
        map.set_sprite(8, 11, static_cast<std::uint16_t>(island.buildings.by_id(kRubble)->gfx));
        map.set_sprite(11, 14, static_cast<std::uint16_t>(island.buildings.by_id(kMarketRuin)->gfx));
        if (c.field == 0) {
            const std::vector<sim::TilePos> cleared =
                sim::pasture_clearing(island.world, island.buildings, 0, 0, {9, 12});
            REQUIRE(cleared.size() == 1);
            CHECK(island.demolish(cleared[0], cleared[0]) == 1);
            CHECK(island.at(8, 11)->id == kGround);
        } else {
            auto order = sim::plant_fields_order(island.world, island.buildings, 0, 0, {9, 12}, c.field);
            REQUIRE(order);
            CHECK(sim::execute_build(island.world, island.buildings, *order, island.names, nullptr).placed > 0);
            CHECK(island.at(8, 11)->prod_kind == sim::prod::kGrowing);
        }
        // A destroyed market holds its land until it collapses: it stays.
        CHECK(island.at(11, 14)->id == kMarketRuin);
    }
}

TEST_CASE("construction: scripts build, demolish and destroy as the game would, and steer ships") {
    Island island;
    island.found();
    assets::FigureTable figures;
    sim::Simulation simulation(island.world, island.buildings, figures);
    simulation.set_city_names(island.names);
    std::vector<script::PackageScript> sources;
    sources.push_back(script::PackageScript{
        "builder",
        "function on_start()\n"
        "  print(game.build(0, 0, 'anno1602:20401', 7, 10), game.build(0, 0, 20401, 7, 10))\n"
        "  print(game.build(1, 0, 20401, 8, 10), game.demolish(0, 0, 7, 10), game.demolish(0, 0, 7, 10))\n"
        "  print(game.build(0, 0, 20401, 8, 12), game.destroy(0, 8, 12), game.destroy(0, 9, 12))\n"
        "  local ship = game.ships(0)[1]\n"
        "  print(game.move_ship(ship.id, 60, 61), game.move_ship(999, 60, 61))\n"
        "  game.build(0, 0, 'nothing', 1, 1)\n"
        "end\n",
        {}});
    script::GameScripts scripts(std::move(sources), island.world);
    simulation.set_scripts(&scripts);
    const std::int32_t money = island.world.players()[0].money;
    simulation.tick();
    simulation.set_scripts(nullptr);
    const auto notes = scripts.take_notes();
    REQUIRE(notes.size() == 5);
    CHECK(notes[0].text.starts_with("true\t"));
    CHECK(notes[0].text != "true\ttrue");       // the tile is taken now
    CHECK(!notes[1].text.starts_with("true"));  // not in another player's city
    CHECK(notes[1].text.ends_with("\t1\t0"));
    CHECK(notes[2].text == "true\ttrue\tfalse");
    CHECK(notes[3].text == "true\tfalse");
    CHECK(notes[4].error);
    CHECK(notes[4].text.find("game.build: no such building") != std::string::npos);
    CHECK(island.world.players()[0].money == money - 10);  // two roads, paid as the player builds
    const sim::Ship& ship = island.world.ships()[0];
    CHECK(ship.order.kind == sim::Target::Kind::Position);
    CHECK(ship.order.x == 60);
    CHECK(ship.order.y == 61);
}

namespace {

sim::BlueprintOrder blueprint_order(sim::BlueprintOrder::Kind kind, std::vector<sim::BuildItem> items = {}) {
    sim::BlueprintOrder order;
    order.player = 0;
    order.kind = kind;
    order.island = 0;
    order.items = std::move(items);
    return order;
}

}  // namespace

TEST_CASE("blueprints: placed for free, only in an own city, never a Kontor; a newer one replaces an older") {
    Island island;
    island.found();
    const std::int32_t money = island.world.players()[0].money;
    auto place = blueprint_order(sim::BlueprintOrder::Kind::Place,
                                 {{kHouse, 8, 13, 0, 0}, {kRoad, 9, 15, 0, 0}, {kHouse, 25, 25, 0, 0}});
    CHECK(sim::execute_blueprints(island.world, island.buildings, place, island.names, &island.events) == 2);
    CHECK(island.world.players()[0].money == money);
    CHECK(island.at(8, 13)->id == kGround);  // nothing is built
    REQUIRE(island.world.blueprints().size() == 2);
    CHECK(sim::blueprint_city(island.world, island.world.blueprints()[0]) == 0);
    CHECK(sim::blueprint_at(island.world, island.buildings, 0, 0, {8, 13}) == std::size_t{0});
    CHECK(!sim::blueprint_at(island.world, island.buildings, 1, 0, {8, 13}));  // only its owner's
    // Outside the city and Kontors are refused.
    sim::BuildOrder check;
    check.items = {{kHouse, 25, 25, 0, 0}, {kKontor, 5, 20, 0, 0}};
    const sim::BuildPlan plan = sim::plan_blueprints(island.world, island.buildings, check);
    CHECK(plan.items[0].refusal == sim::BuildRefusal::Territory);
    CHECK(plan.items[1].refusal != sim::BuildRefusal::None);
    // Costs count as for building.
    const sim::BuildBill bill = sim::blueprint_costs(island.world, island.buildings, 0, 0, 0);
    CHECK(bill.money == 15);
    // A road over the house's blueprint replaces it.
    place.items = {{kRoad, 8, 13, 0, 0}};
    CHECK(sim::execute_blueprints(island.world, island.buildings, place, island.names, &island.events) == 1);
    REQUIRE(island.world.blueprints().size() == 2);
    CHECK(island.world.blueprints()[1].building == kRoad);
    CHECK(island.world.blueprints()[1].x == 8);
    // Remove takes a rectangle.
    auto remove = blueprint_order(sim::BlueprintOrder::Kind::Remove);
    remove.from = {9, 16};
    remove.to = {9, 15};
    CHECK(sim::execute_blueprints(island.world, island.buildings, remove, island.names, &island.events) == 1);
    CHECK(island.world.blueprints().size() == 1);
}

TEST_CASE("blueprints: built in their order as the means reach; what is built over one takes its place") {
    Island island;
    island.found();
    auto place = blueprint_order(sim::BlueprintOrder::Kind::Place,
                                 {{kRoad, 8, 14, 0, 0}, {kRoad, 9, 14, 0, 0}, {kRoad, 10, 14, 0, 0}});
    REQUIRE(sim::execute_blueprints(island.world, island.buildings, place, island.names, &island.events) == 3);
    island.world.player(0)->money = 12;  // two roads
    auto build = blueprint_order(sim::BlueprintOrder::Kind::Build);
    build.city = 0;
    CHECK(sim::execute_blueprints(island.world, island.buildings, build, island.names, &island.events) == 2);
    CHECK(island.at(8, 14)->id == kRoad);
    CHECK(island.at(9, 14)->id == kRoad);
    REQUIRE(island.world.blueprints().size() == 1);
    CHECK(island.world.blueprints()[0].x == 10);
    // Building by hand over a blueprint drops it as well.
    island.world.player(0)->money = 1000;
    const std::size_t first = island.events.size();
    REQUIRE(island.build({{kRoad, 10, 14, 0, 0}}).placed == 1);
    sim::drop_covered_blueprints(island.world, island.buildings, std::span(island.events).subspan(first));
    CHECK(island.world.blueprints().empty());
    // One the means do not reach waits, and later ones are still built; roads first.
    place.items = {{kMarket, 11, 11, 0, 0}, {kHouse, 8, 11, 0, 0}, {kRoad, 12, 14, 0, 0}};
    REQUIRE(sim::execute_blueprints(island.world, island.buildings, place, island.names, &island.events) == 3);
    island.world.player(0)->money = 16;  // the road (5) and the house (10), not the market (50)
    CHECK(sim::execute_blueprints(island.world, island.buildings, build, island.names, &island.events) == 2);
    CHECK(island.at(12, 14)->id != kGround);
    CHECK(island.at(8, 11)->id == kHouse);
    CHECK(island.world.players()[0].money == 1);
    REQUIRE(island.world.blueprints().size() == 1);
    CHECK(island.world.blueprints()[0].building == kMarket);
}

TEST_CASE("blueprints: a copied piece builds what the means reach and plans the rest as blueprints") {
    Island island;
    island.found();
    assets::FigureTable figures;
    sim::Simulation simulation(island.world, island.buildings, figures);
    simulation.set_city_names(island.names);
    island.world.player(0)->money = 12;  // two roads, not the house between them
    sim::BuildOrder order;
    order.player = 0;
    order.island = 0;
    order.orient_to_road = false;
    order.items = {{kRoad, 8, 15, 0, 0}, {kHouse, 8, 13, 0, 0}, {kRoad, 9, 15, 0, 0}};
    // A plain order stops at the house: the second road stays unbuilt.
    const sim::BuildPlan plain = sim::plan_build(island.world, island.buildings, order);
    CHECK(plain.placed == 1);
    CHECK(plain.items[2].refusal == sim::BuildRefusal::Money);
    // A copied piece goes on after it, and the house becomes a blueprint.
    order.skip_unpaid = true;
    order.unpaid_as_blueprints = true;
    const sim::BuildPlan copied = sim::plan_build(island.world, island.buildings, order);
    CHECK(copied.placed == 2);
    CHECK(copied.items[1].refusal == sim::BuildRefusal::Money);
    CHECK(copied.items[2].ok());
    simulation.submit(order);
    simulation.tick();
    CHECK(island.at(8, 15)->id == kRoad);
    CHECK(island.at(9, 15)->id != kGround);
    CHECK(island.at(8, 13)->id == kGround);
    CHECK(island.world.players()[0].money == 2);
    REQUIRE(island.world.blueprints().size() == 1);
    CHECK(island.world.blueprints()[0].building == kHouse);
    CHECK(island.world.blueprints()[0].x == 8);
    CHECK(island.world.blueprints()[0].y == 13);
    // Only what lacks the means is planned: a piece on the sea is left out.
    island.world.player(0)->money = 0;
    order.items = {{kRoad, 1, 15, 0, 0}};
    simulation.submit(order);
    simulation.tick();
    CHECK(island.world.blueprints().size() == 1);
}

TEST_CASE("blueprints: a single building short of gold is planned as it would have been built") {
    // Built beside a road, and planned there without gold: both turned towards the road.
    const auto rotation = [](std::int32_t money) {
        Island island;
        island.found();
        assets::FigureTable figures;
        sim::Simulation simulation(island.world, island.buildings, figures);
        simulation.set_city_names(island.names);
        CHECK(island.build({{kRoad, 7, 13, 0, 0}}).placed == 1);
        island.world.player(0)->money = money;
        sim::BuildOrder order;
        order.player = 0;
        order.island = 0;
        order.items = {{kHouse, 8, 13, 3, 0}};
        order.skip_unpaid = true;
        order.unpaid_as_blueprints = true;
        const std::uint8_t turned = sim::plan_build(island.world, island.buildings, order).items[0].rotation;
        CHECK(turned != 3);
        simulation.submit(order);
        simulation.tick();
        if (money != 0) {
            CHECK(island.world.blueprints().empty());
            CHECK(island.at(8, 13)->id == kHouse);
            return turned;
        }
        CHECK(island.at(8, 13)->id == kGround);
        REQUIRE(island.world.blueprints().size() == 1);
        CHECK(island.world.blueprints()[0].rotation == turned);
        return island.world.blueprints()[0].rotation;
    };
    CHECK(rotation(1000) == rotation(0));
}

TEST_CASE("blueprints: a city builds them by itself, demolishing clears them, the game keeps them") {
    Island island;
    island.found();
    assets::FigureTable figures;
    sim::Simulation simulation(island.world, island.buildings, figures);
    simulation.set_city_names(island.names);
    simulation.submit(
        blueprint_order(sim::BlueprintOrder::Kind::Place, {{kHouse, 8, 13, 0, 0}, {kRoad, 12, 15, 0, 0}}));
    auto on = blueprint_order(sim::BlueprintOrder::Kind::Auto);
    on.city = 0;
    on.on = true;
    simulation.submit(on);
    simulation.tick();
    REQUIRE(island.world.blueprints().size() == 2);
    CHECK(sim::blueprint_auto(island.world, 0, 0, 0));
    CHECK(island.at(8, 13)->id == kGround);
    // Kept in the savegame, and part of the game's fingerprint.
    const std::uint64_t hash = simulation.state_hash();
    {
        auto bytes = sim::write_game(island.world, island.buildings);
        REQUIRE(bytes.ok());
        auto loaded = sim::read_game(*bytes, island.buildings);
        REQUIRE(loaded.ok());
        CHECK(loaded->blueprints() == island.world.blueprints());
        CHECK(loaded->blueprint_auto() == island.world.blueprint_auto());
    }
    // The demolish tool clears the road's blueprint.
    simulation.submit(sim::DemolishOrder{0, 0, {12, 15}, {12, 15}});
    simulation.tick();
    REQUIRE(island.world.blueprints().size() == 1);
    CHECK(simulation.state_hash() != hash);
    // Within 5 s of game time the city builds the house.
    for (std::uint32_t t = 0; t < sim::kBlueprintAutoMs / sim::Simulation::kTickMs; ++t) {
        simulation.tick();
    }
    CHECK(island.at(8, 13)->id == kHouse);
    CHECK(island.world.blueprints().empty());
    // Not for another player's city.
    auto foreign = on;
    foreign.player = 1;
    simulation.submit(foreign);
    simulation.tick();
    CHECK(!sim::blueprint_auto(island.world, 1, 0, 0));
}

namespace {

sim::MoveOrder move_order(sim::TilePos from, std::int32_t x, std::int32_t y, std::uint8_t rotation = 0) {
    sim::MoveOrder order;
    order.player = 0;
    order.island = 0;
    order.from = from;
    order.x = x;
    order.y = y;
    order.rotation = rotation;
    order.orient_to_road = false;
    return order;
}

}  // namespace

TEST_CASE("moving: a house takes its inhabitants along, also onto its own old place") {
    Island island;
    island.found();
    REQUIRE(island.build({{kHouse, 8, 13, 0, 0}}).placed == 1);
    sim::House* house = island.world.house(0, 8, 13);
    REQUIRE(house != nullptr);
    house->inhabitants64 = 5 * 64;
    island.world.city(0, 0)->inhabitants[0] = 5;
    const std::int32_t money = island.world.players()[0].money;
    // Free: one tile to the east, over half of where it stands.
    CHECK(sim::movable_at(island.world, island.buildings, 0, 0, {9, 14}).ok());
    const sim::MoveResult moved =
        sim::execute_move(island.world, island.buildings, move_order({9, 14}, 9, 13), false, 0, &island.events);
    CHECK(moved.moved);
    CHECK(island.world.players()[0].money == money);
    CHECK(island.at(8, 13)->id == kGround);
    CHECK(island.at(9, 13)->id == kHouse);
    CHECK(island.world.house(0, 8, 13) == nullptr);
    REQUIRE(island.world.house(0, 9, 13) != nullptr);
    CHECK(island.world.house(0, 9, 13)->inhabitants() == 5);
    CHECK(island.world.city(0, 0)->inhabitants[0] == 5);
    CHECK(island.world.houses().size() == 1);
}

TEST_CASE("moving: Kontors and markets stay, nothing leaves its city, the world is kept while planning") {
    Island island;
    island.found();
    REQUIRE(island.build({{kMarket, 8, 13, 0, 0}, {kHouse, 8, 16, 0, 0}}).placed == 2);
    CHECK(sim::movable_at(island.world, island.buildings, 0, 0, {5, 10}).refusal == sim::MoveRefusal::Holds);
    CHECK(sim::movable_at(island.world, island.buildings, 0, 0, {8, 13}).refusal == sim::MoveRefusal::Holds);
    CHECK(sim::movable_at(island.world, island.buildings, 0, 0, {12, 12}).refusal == sim::MoveRefusal::NoBuilding);
    CHECK(sim::movable_at(island.world, island.buildings, 1, 0, {8, 16}).refusal == sim::MoveRefusal::Nothing);
    // Out of the city, onto the market: refused, and the map is as it was.
    CHECK(sim::plan_move(island.world, island.buildings, move_order({8, 16}, 26, 26), false).items[0].refusal ==
          sim::BuildRefusal::Territory);
    CHECK(sim::plan_move(island.world, island.buildings, move_order({8, 16}, 8, 14), false).items[0].refusal ==
          sim::BuildRefusal::Terrain);
    CHECK(sim::plan_move(island.world, island.buildings, move_order({5, 10}, 12, 12), false).items[0].refusal ==
          sim::BuildRefusal::Immovable);
    CHECK(island.at(8, 16)->id == kHouse);
    CHECK(island.world.house(0, 8, 16) != nullptr);
    CHECK(
        !sim::execute_move(island.world, island.buildings, move_order({8, 16}, 8, 14), false, 0, &island.events).moved);
    CHECK(island.at(8, 16)->id == kHouse);
}

TEST_CASE("moving: as if built anew, the costs at the new place and the demolish refund for the old") {
    Island island;
    island.found();
    REQUIRE(island.build({{kPlantation, 8, 13, 0, 0}}).placed == 1);
    const auto index = island.world.production_index(0, 8, 13);
    REQUIRE(index);
    island.world.productions()[*index].stock = 3 * 32;
    island.world.productions()[*index].raw = 32;
    const std::int32_t money = island.world.players()[0].money;
    const sim::MoveResult moved =
        sim::execute_move(island.world, island.buildings, move_order({8, 13}, 12, 13), true, 50, &island.events);
    REQUIRE(moved.moved);
    CHECK(moved.paid.money == 20);
    CHECK(moved.refund.money == 10);
    CHECK(island.world.players()[0].money == money - 10);
    // The stock and the raw material went along.
    const sim::Production* p = island.world.production(0, 12, 13);
    REQUIRE(p != nullptr);
    CHECK(p->stock == 3 * 32);
    CHECK(p->raw == 32);
    CHECK(island.world.production(0, 8, 13) == nullptr);
}

TEST_CASE("moving: the game setting, the command and the savegame") {
    Island island;
    island.found();
    REQUIRE(island.build({{kHouse, 8, 13, 0, 0}}).placed == 1);
    CHECK(sim::Rules::open1602().moving == sim::Moving::Free);
    CHECK(sim::Rules::original().moving == sim::Moving::Off);
    assets::FigureTable figures;
    sim::Rules off;
    off.moving = sim::Moving::Off;
    {
        sim::World copy = island.world;
        sim::Simulation simulation(copy, island.buildings, figures, off);
        simulation.submit(move_order({8, 13}, 12, 13));
        simulation.tick();
        CHECK(copy.house(0, 8, 13) != nullptr);  // not with the setting off
    }
    sim::Simulation simulation(island.world, island.buildings, figures);
    simulation.submit(move_order({8, 13}, 12, 13));
    simulation.tick();
    CHECK(island.world.house(0, 12, 13) != nullptr);
    for (const sim::Moving moving : {sim::Moving::Free, sim::Moving::Rebuild, sim::Moving::Off}) {
        sim::World world(60, 40);
        sim::Rules rules;
        rules.moving = moving;
        world.set_saved_rules(rules);
        auto bytes = sim::write_game(world, island.buildings);
        REQUIRE(bytes.ok());
        auto loaded = sim::read_game(*bytes, island.buildings);
        REQUIRE(loaded.ok());
        REQUIRE(loaded->saved_rules().has_value());
        CHECK(loaded->saved_rules()->moving == moving);
    }
}

TEST_CASE("construction: the editor renames a city, fills its stock and gives it to another player") {
    Island island;
    sim::BuildOrder order;
    order.player = 0;
    order.island = 0;
    order.items = {{kKontor, 5, 10, 0, 0}};
    editor::PlacedBuildings kontor = editor::place_buildings(island.world, island.buildings, order, island.names);
    REQUIRE(kontor.step != nullptr);
    kontor.step->apply(island.world);
    REQUIRE(island.world.cities().size() == 1);
    const std::uint8_t city = island.world.cities()[0].index;

    auto renamed = editor::rename_city(island.world, 0, city, "Neustadt");
    REQUIRE(renamed.ok());
    (*renamed)->apply(island.world);
    CHECK(island.world.city(0, city)->name == "Neustadt");
    (*renamed)->revert(island.world);
    CHECK(island.world.city(0, city)->name == "Abemsberg");
    CHECK(!editor::rename_city(island.world, 0, city, "").ok());
    CHECK(!editor::rename_city(island.world, 0, city, std::string(41, 'a')).ok());
    CHECK(!editor::rename_city(island.world, 0, 7, "Nirgends").ok());

    // The stock up to the room the Kontor gives, as the game keeps it.
    const std::uint32_t room = editor::city_room(island.world, island.buildings, 0, city);
    REQUIRE(room > 0);
    const std::uint8_t wood = island.buildings.materials().wood;
    auto filled = editor::set_city_goods(island.world, island.buildings, 0, city, wood, room + 1000);
    REQUIRE(filled.ok());
    (*filled)->apply(island.world);
    CHECK(island.world.city(0, city)->goods[wood] == room);
    auto emptied = editor::set_city_goods(island.world, island.buildings, 0, city, wood, 0);
    REQUIRE(emptied.ok());
    (*emptied)->apply(island.world);
    CHECK(island.world.city(0, city)->goods[wood] == 0);

    // The city and its land to the computer; not to the same owner again.
    auto taken = editor::change_city_owner(island.world, 0, city, 1);
    REQUIRE(taken.ok());
    (*taken)->apply(island.world);
    CHECK(island.world.city(0, city)->owner == 1);
    CHECK(island.world.islands()[0].map.top(5, 10).owner == 1);
    CHECK(!editor::change_city_owner(island.world, 0, city, 1).ok());
    CHECK(!editor::change_city_owner(island.world, 0, city, 9).ok());
    (*taken)->revert(island.world);
    CHECK(island.world.city(0, city)->owner == 0);
    // To the natives and to the pirates as well, not to the free trader.
    {
        sim::World world = island.world;
        std::vector<sim::Player> players = world.players();
        players.resize(5);
        sim::make_neutral(players[2], sim::faction::kNatives);
        sim::make_neutral(players[3], sim::faction::kPirates);
        sim::make_neutral(players[4], sim::faction::kTrader);
        world.set_players(players);
        auto natives = editor::change_city_owner(world, 0, city, 2);
        REQUIRE(natives.ok());
        (*natives)->apply(world);
        CHECK(world.city(0, city)->owner == 2);
        CHECK(world.islands()[0].map.top(5, 10).owner == 2);
        auto pirates = editor::change_city_owner(world, 0, city, 3);
        REQUIRE(pirates.ok());
        (*pirates)->apply(world);
        CHECK(world.city(0, city)->owner == 3);
        CHECK(!editor::change_city_owner(world, 0, city, 4).ok());
    }
    CHECK(island.world.islands()[0].map.top(5, 10).owner == 0);
}

TEST_CASE("construction: the editor gives a city land without a building, and takes it back") {
    Island island;
    island.found();
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> far{{25, 25}, {26, 25}, {2, 2}, {25, 25}};
    CHECK(island.city_at(25, 25) == sim::MapCell::kNoCity);
    CHECK(!editor::claim_land(island.world, island.buildings, 0, 5, far, false).ok());  // no such city
    auto given = editor::claim_land(island.world, island.buildings, 0, 0, far, false);
    REQUIRE(given.ok());
    (*given)->apply(island.world);
    CHECK(island.city_at(25, 25) == 0);
    CHECK(island.city_at(26, 25) == 0);
    CHECK(island.city_at(2, 2) == sim::MapCell::kNoCity);  // never the sea
    CHECK(island.world.islands()[0].map.top(25, 25).owner == 0);
    CHECK(island.world.islands()[0].claimed_city(25, 25) == 0);
    // Given already: nothing changes.
    CHECK(!editor::claim_land(island.world, island.buildings, 0, 0, far, false).ok());
    // The city builds there, and its land stays when a market's circle goes.
    REQUIRE(island.build({{kRoad, 25, 25, 0, 0}}).placed == 1);
    REQUIRE(island.build({{kMarket, 11, 11, 0, 0}}).placed == 1);
    CHECK(island.demolish({11, 11}, {11, 11}) == 1);
    CHECK(island.city_at(26, 25) == 0);
    CHECK(island.at(25, 25)->id == kRoad);
    // The savegame keeps it.
    {
        auto bytes = sim::write_game(island.world, island.buildings);
        REQUIRE(bytes.ok());
        auto loaded = sim::read_game(*bytes, island.buildings);
        REQUIRE(loaded.ok());
        CHECK(loaded->islands()[0].claimed_city(26, 25) == 0);
        CHECK(loaded->islands()[0].claimed_city(20, 20) == sim::MapCell::kNoCity);
    }
    // Taken back: open land goes, the road stays the city's, as does land the Kontor covers.
    auto kontor_land = editor::claim_land(island.world, island.buildings, 0, 0, {{8, 10}}, false);
    REQUIRE(kontor_land.ok());
    (*kontor_land)->apply(island.world);
    auto taken = editor::claim_land(island.world, island.buildings, 0, 0, {{25, 25}, {26, 25}, {8, 10}}, true);
    REQUIRE(taken.ok());
    (*taken)->apply(island.world);
    CHECK(island.city_at(26, 25) == sim::MapCell::kNoCity);
    CHECK(island.world.islands()[0].map.top(26, 25).owner == sim::kNoPlayer);
    CHECK(island.city_at(25, 25) == 0);
    CHECK(island.city_at(8, 10) == 0);
    CHECK(island.world.islands()[0].claimed.empty());  // no claim left
    (*taken)->revert(island.world);
    CHECK(island.city_at(26, 25) == 0);
    CHECK(island.world.islands()[0].claimed_city(26, 25) == 0);
}

TEST_CASE("construction: the editor gives a ship a trade route that runs from the start") {
    Island island;
    island.found();
    const assets::FigureTable figures;
    const std::uint32_t id = island.world.ships()[0].id;
    using Op = sim::RouteEdit::Op;
    const auto edit = [&](sim::RouteEdit e) {
        auto op = editor::edit_route(island.world, island.buildings, figures, id, e);
        if (op.ok()) {
            (*op)->apply(island.world);
        }
        return op.ok();
    };
    const sim::Target city = sim::Target::city_of(0, 0);
    // Nothing to start yet; a stop only at a city.
    CHECK(!edit(sim::RouteEdit{sim::kNoPlayer, id, Op::Start}));
    CHECK(!edit(sim::RouteEdit{sim::kNoPlayer, id, Op::SetStop, 0, 0, sim::Target::position(30, 30)}));
    CHECK(!edit(sim::RouteEdit{sim::kNoPlayer, id, Op::SetStop, 0, 0, sim::Target::city_of(0, 4)}));
    CHECK(!editor::edit_route(island.world, island.buildings, figures, 999, sim::RouteEdit{}).ok());
    REQUIRE(edit(sim::RouteEdit{sim::kNoPlayer, id, Op::SetStop, 1, 0, city}));
    sim::RouteEdit wood{sim::kNoPlayer, id, Op::SetEntry, 1, 0};
    wood.value = sim::RouteEntry{island.buildings.materials().wood, true, 5 * 32};
    REQUIRE(edit(wood));
    REQUIRE(edit(sim::RouteEdit{sim::kNoPlayer, id, Op::Start}));
    const sim::Ship* ship = island.world.ship(id);
    CHECK(ship->route.active);
    CHECK(ship->route.current == 1);  // the first stop that is set
    CHECK(ship->target == city);
    CHECK(ship->route.stops[1].entries[0].unload);
    // The scenario keeps it, running.
    {
        auto bytes = sim::write_game(island.world, island.buildings);
        REQUIRE(bytes.ok());
        auto loaded = sim::read_game(*bytes, island.buildings);
        REQUIRE(loaded.ok());
        const sim::Ship& kept = loaded->ships()[0];
        CHECK(kept.route.active);
        CHECK(kept.target == city);
        CHECK(kept.route.stops[1].entries[0].amount == 5 * 32);
    }
    // Without stops it stops; switched off, the ship waits where it is.
    REQUIRE(edit(sim::RouteEdit{sim::kNoPlayer, id, Op::ClearStop, 1}));
    CHECK(!island.world.ship(id)->route.active);
    CHECK(island.world.ship(id)->target.empty());
    REQUIRE(edit(sim::RouteEdit{sim::kNoPlayer, id, Op::SetStop, 0, 0, city}));
    REQUIRE(edit(sim::RouteEdit{sim::kNoPlayer, id, Op::Start}));
    REQUIRE(edit(sim::RouteEdit{sim::kNoPlayer, id, Op::Stop}));
    CHECK(!island.world.ship(id)->route.active);
    CHECK(island.world.ship(id)->target.empty());
}

TEST_CASE("construction: the editor sets what a Kontor sells and buys, and a village trades its goods") {
    Island island;
    sim::BuildOrder order;
    order.player = 0;
    order.island = 0;
    order.items = {{kKontor, 5, 10, 0, 0}};
    editor::PlacedBuildings kontor = editor::place_buildings(island.world, island.buildings, order, island.names);
    REQUIRE(kontor.step != nullptr);
    kontor.step->apply(island.world);
    const std::uint8_t city = island.world.cities()[0].index;
    const std::uint32_t room = editor::city_room(island.world, island.buildings, 0, city);
    REQUIRE(room > 0);
    const std::uint8_t wood = island.buildings.materials().wood;
    const std::uint8_t tools = island.buildings.materials().tools;
    const std::uint16_t base = island.world.goods().price(wood);
    REQUIRE(base > 0);
    const sim::TradePriceRange range = sim::trade_price_range(island.world, wood);
    CHECK(range.max == base);
    CHECK(range.min == base * 300 / 1024);

    // Selling switched on: half the base price, nothing kept; then a price and an amount of its own,
    // the price within its range and the amount within the room.
    sim::TradeSetting s;
    s.ware = wood;
    s.mode = sim::TradeSetting::Mode::Sell;
    auto sell = editor::set_city_trade(island.world, island.buildings, 0, city, s);
    REQUIRE(sell.ok());
    (*sell)->apply(island.world);
    const sim::City::Trade* t = island.world.city(0, city)->trade_of(wood);
    REQUIRE(t != nullptr);
    CHECK(t->sell);
    CHECK(!t->buy);
    CHECK(t->sell_price == base * 64 / 128);
    CHECK(t->keep == 0);
    s.price = 9999;
    s.amount = room + 5000;
    auto priced = editor::set_city_trade(island.world, island.buildings, 0, city, s);
    REQUIRE(priced.ok());
    (*priced)->apply(island.world);
    t = island.world.city(0, city)->trade_of(wood);
    CHECK(t->sell_price == range.max);
    CHECK(t->keep == room);
    s.price = 0;
    auto cheap = editor::set_city_trade(island.world, island.buildings, 0, city, s);
    REQUIRE(cheap.ok());
    (*cheap)->apply(island.world);
    CHECK(island.world.city(0, city)->trade_of(wood)->sell_price == range.min);
    CHECK(!editor::set_city_trade(island.world, island.buildings, 0, city, s).ok());  // nothing changes

    // Buying instead: up to the room at three quarters of the base price; undo goes back.
    sim::TradeSetting b;
    b.ware = tools;
    b.mode = sim::TradeSetting::Mode::Buy;
    auto buy = editor::set_city_trade(island.world, island.buildings, 0, city, b);
    REQUIRE(buy.ok());
    (*buy)->apply(island.world);
    t = island.world.city(0, city)->trade_of(tools);
    CHECK(t->buy);
    CHECK(t->limit == room);
    CHECK(t->buy_price == island.world.goods().price(tools) * 96 / 128);
    (*buy)->revert(island.world);
    CHECK(!island.world.city(0, city)->trade_of(tools)->buy);

    // What the owner's trade routes leave, at most the room.
    auto leave = editor::set_route_keep(island.world, island.buildings, 0, city, tools, room + 5000);
    REQUIRE(leave.ok());
    (*leave)->apply(island.world);
    CHECK(island.world.city(0, city)->route_keep_of(tools) == room);
    CHECK(!editor::set_route_keep(island.world, island.buildings, 0, city, 0, 32).ok());

    // The scenario keeps it.
    auto bytes = sim::write_game(island.world, island.buildings);
    REQUIRE(bytes.ok());
    auto loaded = sim::read_game(*bytes, island.buildings);
    REQUIRE(loaded.ok());
    REQUIRE(loaded->city(0, city) != nullptr);
    const sim::City::Trade* kept = loaded->city(0, city)->trade_of(wood);
    REQUIRE(kept != nullptr);
    CHECK(*kept == *island.world.city(0, city)->trade_of(wood));
    CHECK(loaded->city(0, city)->route_keep == island.world.city(0, city)->route_keep);

    // Wrong goods, cities without a Kontor; no more wares than the Kontor's slots.
    sim::TradeSetting wrong = s;
    wrong.ware = 0;
    CHECK(!editor::set_city_trade(island.world, island.buildings, 0, city, wrong).ok());
    CHECK(!editor::set_city_trade(island.world, island.buildings, 0, 7, s).ok());
    const sim::TradeSlots slots = sim::trade_slots(island.world, island.buildings, *island.world.city(0, city));
    CHECK(slots.sells == 1);
    if (slots.limited()) {
        std::size_t sold = slots.sells;
        for (const std::uint8_t w : island.world.goods().trade_wares()) {
            if (sold >= slots.max_sells) {
                sim::TradeSetting more;
                more.ware = w;
                more.mode = sim::TradeSetting::Mode::Sell;
                CHECK(!editor::set_city_trade(island.world, island.buildings, 0, city, more).ok());
                break;
            }
            if (w == wood) {
                continue;
            }
            sim::TradeSetting more;
            more.ware = w;
            more.mode = sim::TradeSetting::Mode::Sell;
            auto op = editor::set_city_trade(island.world, island.buildings, 0, city, more);
            REQUIRE(op.ok());
            (*op)->apply(island.world);
            ++sold;
        }
    }

    // Set back: a player's city trades nothing.
    auto reset = editor::reset_city_trade(island.world, 0, city);
    REQUIRE(reset.ok());
    (*reset)->apply(island.world);
    CHECK(island.world.city(0, city)->route_keep_of(tools) == 0);
    for (const sim::City::Trade& each : island.world.city(0, city)->trade) {
        CHECK(!each.sell);
        CHECK(!each.buy);
    }

    // A native village founded in the editor trades as a new game's villages do: tobacco goods
    // in the north, alcohol and cloth bought up to 10 t, all for goodwill.
    std::vector<sim::Player> players = island.world.players();
    sim::Player natives;
    sim::make_neutral(natives, sim::faction::kNatives);
    players.push_back(natives);
    island.world.set_players(players);
    const auto village_owner = static_cast<sim::PlayerId>(players.size() - 1);
    sim::BuildOrder hut;
    hut.player = village_owner;
    hut.island = 0;
    hut.items = {{kKontor, 5, 22, 0, 0}};
    editor::PlacedBuildings founded = editor::place_buildings(island.world, island.buildings, hut, island.names);
    REQUIRE(founded.step != nullptr);
    founded.step->apply(island.world);
    REQUIRE(island.world.cities().size() == 2);
    const std::uint8_t vi = island.world.cities()[1].index;
    const sim::City& v = *island.world.city(0, vi);
    CHECK(v.owner == village_owner);
    REQUIRE(v.trade_of(assets::ware::kTobaccoGoods) != nullptr);
    CHECK(v.trade_of(assets::ware::kTobaccoGoods)->sell);
    CHECK(v.trade_of(assets::ware::kTobaccoGoods)->sell_price == 0);
    CHECK(!v.trade_of(assets::ware::kSpices)->sell);
    CHECK(v.trade_of(assets::ware::kAlcohol)->buy);
    CHECK(v.trade_of(assets::ware::kCloth)->limit == 10 * 32);
    CHECK(v.trade_of(assets::ware::kCloth)->buy_price == 0);
    // Set back after a change; in the south: spices.
    island.world.island(0).header.climate = 1;
    auto offer = editor::reset_city_trade(island.world, 0, vi);
    REQUIRE(offer.ok());
    (*offer)->apply(island.world);
    sim::City& south = *island.world.city(0, vi);
    CHECK(south.trade_of(assets::ware::kSpices)->sell);
    CHECK(!south.trade_of(assets::ware::kTobaccoGoods)->sell);

    // A village given to a player trades nothing (it would sell for nothing); the player's city
    // given to the natives gets a village's offer.
    auto taken = editor::change_city_owner(island.world, 0, vi, 1);
    REQUIRE(taken.ok());
    (*taken)->apply(island.world);
    for (const sim::City::Trade& each : island.world.city(0, vi)->trade) {
        CHECK(!each.sell);
        CHECK(!each.buy);
    }
    auto native = editor::change_city_owner(island.world, 0, city, village_owner);
    (*taken)->revert(island.world);
    REQUIRE(native.ok());
    (*native)->apply(island.world);
    CHECK(island.world.city(0, city)->trade_of(assets::ware::kSpices)->sell);
    CHECK(island.world.city(0, city)->trade_of(assets::ware::kAlcohol)->buy);
}

TEST_CASE("construction: the editor counts the holds a ship has in the game by its rules") {
    const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: FIGUR\n"
        "  Nummer: 23\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 6\n  Speed: 500\n  Maxenergy: 50\n"
        "  Nummer: 27\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 8\n  Speed: 500\n  Maxenergy: 50\n"
        "EndObj\n",
        types);
    auto figures = assets::FigureTable::from_cod(doc);
    REQUIRE(figures.ok());
    sim::World world;
    sim::Rules original = sim::Rules::original();
    sim::Rules swapped = original;
    swapped.large_ship_holds = true;
    // The large merchant ship (23) gets 8 with the rule "Large ships", the large warship (27) 6.
    CHECK(editor::game_holds(world, *figures, original, 23) == 6);
    CHECK(editor::game_holds(world, *figures, swapped, 23) == 8);
    CHECK(editor::game_holds(world, *figures, original, 27) == 8);
    CHECK(editor::game_holds(world, *figures, swapped, 27) == 6);
    // Two units to a hold of a warship with the rule "Troops on warships", never of a merchant ship.
    sim::Rules pairs = original;
    pairs.warship_troops = true;
    CHECK(editor::game_units_per_hold(world, *figures, original, 27) == 1);
    CHECK(editor::game_units_per_hold(world, *figures, pairs, 27) == 2);
    CHECK(editor::game_units_per_hold(world, *figures, pairs, 23) == 1);
    // A package's value for the map wins over the rule's.
    sim::Balance balance;
    balance.figures.push_back(sim::FigureValue{23, sim::FigureField::Holds, 5});
    world.set_balance(balance);
    CHECK(editor::game_holds(world, *figures, swapped, 23) == 6);  // the table holds the map's values
    CHECK(editor::game_holds(world, *figures, swapped, 27) == 6);
}

TEST_CASE("construction: the editor puts ships on the water and units on land, and takes them away") {
    Island island;
    const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: FIGUR\n"
        "  Nummer: 1\n  Kind: 1\n  Gfx: 0\n  Blocknr: 1\n  Speed: 260\n  Maxenergy: 20\n"
        "  Nummer: 21\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 4\n  Speed: 500\n  Maxenergy: 50\n  Maxkanon: "
        "6\n"
        "EndObj\n",
        types);
    auto figures = assets::FigureTable::from_cod(doc);
    REQUIRE(figures.ok());
    const sim::World before = island.world;
    using editor::UnitRefusal;

    // A ship on the open sea and on the sea inside the island's rectangle; not on land, not next
    // to the ship that is there, not for nobody.
    CHECK(editor::ship_fits(island.world, island.buildings, 3, 3) == UnitRefusal::None);
    CHECK(editor::ship_fits(island.world, island.buildings, 11, 15) == UnitRefusal::None);
    CHECK(editor::ship_fits(island.world, island.buildings, 20, 20) == UnitRefusal::NoWater);
    CHECK(editor::ship_fits(island.world, island.buildings, 13, 21) == UnitRefusal::Taken);
    CHECK(editor::ship_fits(island.world, island.buildings, -1, 3) == UnitRefusal::Outside);
    CHECK(!editor::place_ship(island.world, island.buildings, *figures, 0, 21, 20, 20, 0).ok());
    CHECK(!editor::place_ship(island.world, island.buildings, *figures, 5, 21, 3, 3, 0).ok());
    CHECK(!editor::place_ship(island.world, island.buildings, *figures, 0, 1, 3, 3, 0).ok());  // a unit
    auto ship = editor::place_ship(island.world, island.buildings, *figures, 1, 21, 3, 3, 6);
    REQUIRE(ship.ok());
    (*ship)->apply(island.world);
    REQUIRE(island.world.ships().size() == 2);
    const sim::Ship& placed = island.world.ships().back();
    CHECK(placed.owner == 1);
    CHECK(placed.x == 3);
    CHECK(placed.y == 3);
    CHECK(placed.direction == 6);
    CHECK(placed.health == figures->get(21)->ship.max_health);
    CHECK(placed.health > 0);
    CHECK(placed.cargo.size() == 4);
    CHECK(placed.name.empty());  // the game names it

    // Moved: also a tile beside where it lay, not onto land or another ship. Copied as it is set
    // up, unnamed. Given away, once, and not to nobody.
    {
        sim::World world = island.world;
        const std::uint32_t id = world.ships().back().id;
        CHECK(!editor::move_ship(world, island.buildings, id, 20, 20).ok());
        CHECK(!editor::move_ship(world, island.buildings, id, 13, 21).ok());
        auto moved = editor::move_ship(world, island.buildings, id, 4, 3);
        REQUIRE(moved.ok());
        (*moved)->apply(world);
        CHECK(world.ships().size() == 2);
        CHECK(world.ship(id)->x == 4);
        CHECK(world.ship(id)->pos_x / sim::kShipUnit == 4);
        world.ship(id)->name = "Elise";
        world.ship(id)->cargo[1] = sim::CargoSlot{3, 32};
        world.ship(id)->for_sale = true;
        world.ship(id)->sale_factor = 64;
        CHECK(!editor::copy_ship(world, island.buildings, id, 4, 4).ok());  // beside itself
        auto copied = editor::copy_ship(world, island.buildings, id, 4, 6);
        REQUIRE(copied.ok());
        (*copied)->apply(world);
        REQUIRE(world.ships().size() == 3);
        const sim::Ship& copy = world.ships().back();
        CHECK(copy.id != id);
        CHECK(copy.y == 6);
        CHECK(copy.owner == 1);
        CHECK(copy.name.empty());
        CHECK(copy.cargo[1].ware == 3);
        CHECK(copy.sale_factor == 64);
        CHECK(world.ship(id)->name == "Elise");
        CHECK(!editor::set_ship_owner(world, id, 1).ok());
        CHECK(!editor::set_ship_owner(world, id, 5).ok());
        auto given = editor::set_ship_owner(world, id, 0);
        REQUIRE(given.ok());
        (*given)->apply(world);
        CHECK(world.ship(id)->owner == 0);
        CHECK(world.ship(id)->cargo[1].ware == 3);
        (*given)->revert(world);
        CHECK(world.ship(id)->owner == 1);
    }

    // A unit on the island's ground; not on the sea, not on a tree, not on another.
    CHECK(editor::unit_fits(island.world, island.buildings, 20, 20) == UnitRefusal::None);
    CHECK(editor::unit_fits(island.world, island.buildings, 3, 3) == UnitRefusal::NoGround);
    CHECK(editor::unit_fits(island.world, island.buildings, 31, 16) == UnitRefusal::NoGround);
    CHECK(!editor::place_unit(island.world, island.buildings, *figures, 0, 21, 20, 20, 0).ok());  // a ship
    auto unit = editor::place_unit(island.world, island.buildings, *figures, 0, 1, 20, 20, 2);
    REQUIRE(unit.ok());
    (*unit)->apply(island.world);
    REQUIRE(island.world.soldiers().size() == 1);
    const sim::Soldier soldier = island.world.soldiers().back();
    CHECK(soldier.owner == 0);
    CHECK(soldier.island == 0);
    CHECK(soldier.health == figures->get(1)->combat.max_health);
    CHECK(soldier.health > 0);
    CHECK(soldier.direction == 2);
    CHECK(soldier.pos_x / sim::kPosUnit == 20);
    CHECK(editor::unit_fits(island.world, island.buildings, 20, 20) == UnitRefusal::Taken);

    // A patrol from where it stands to a tile of its island and back, from the start; not to the
    // sea, a tree or its own tile; ended again.
    CHECK(!editor::set_patrol(island.world, island.buildings, soldier.id, 3, 3).ok());
    CHECK(!editor::set_patrol(island.world, island.buildings, soldier.id, 31, 16).ok());
    CHECK(!editor::set_patrol(island.world, island.buildings, soldier.id, 20, 20).ok());
    CHECK(!editor::set_patrol(island.world, island.buildings, soldier.id + 100, 24, 20).ok());
    CHECK(!editor::stop_patrol(island.world, soldier.id).ok());  // none yet
    {
        // A clearing of one tile in the forest (world 32, 17): a unit may stand there, but no
        // patrol leads there, the unit would find no way in.
        sim::World walled = island.world;
        REQUIRE(walled.island(0).map.place(*island.buildings.by_id(kGround), 22, 7, 0, 0).ok());
        CHECK(editor::unit_fits(walled, island.buildings, 32, 17) == UnitRefusal::None);
        CHECK(editor::place_unit(walled, island.buildings, *figures, 0, 1, 32, 17, 0).ok());
        auto no_way = editor::set_patrol(walled, island.buildings, soldier.id, 32, 17);
        REQUIRE(!no_way.ok());
        CHECK(no_way.error().code == annokit::core::ErrorCode::Unsupported);
        // Two tiles that touch only at a corner are no way either: the game cuts no corner.
        REQUIRE(walled.island(0).map.place(*island.buildings.by_id(kGround), 23, 8, 0, 0).ok());
        REQUIRE(walled.island(0).map.place(*island.buildings.by_id(kGround), 23, 7, 0, 0).ok());
        CHECK(editor::unit_fits(walled, island.buildings, 32, 17) == UnitRefusal::None);
        CHECK(!editor::set_patrol(walled, island.buildings, soldier.id, 32, 17).ok());  // still shut in the forest
        // Around the forest it goes.
        CHECK(editor::set_patrol(walled, island.buildings, soldier.id, 36, 17).ok());
    }
    {
        auto patrol = editor::set_patrol(island.world, island.buildings, soldier.id, 24, 20);
        REQUIRE(patrol.ok());
        (*patrol)->apply(island.world);
        const sim::Soldier& s = *island.world.soldier(soldier.id);
        CHECK(s.patrol.active);
        CHECK(!s.patrol.one_way);
        CHECK(s.patrol.points[0] ==
              sim::Target::spot(static_cast<std::uint32_t>(s.cell_x()), static_cast<std::uint32_t>(s.cell_y())));
        CHECK(s.patrol.points[1] == sim::Target::tile_spot(24, 20));
        CHECK(s.target == s.patrol.points[0]);
        // The scenario keeps it.
        auto bytes = sim::write_game(island.world, island.buildings);
        REQUIRE(bytes.ok());
        auto loaded = sim::read_game(*bytes, island.buildings);
        REQUIRE(loaded.ok());
        REQUIRE(loaded->soldier(soldier.id) != nullptr);
        CHECK(loaded->soldier(soldier.id)->patrol == s.patrol);
        auto ended = editor::stop_patrol(island.world, soldier.id);
        REQUIRE(ended.ok());
        (*ended)->apply(island.world);
        CHECK(!island.world.soldier(soldier.id)->patrol.active);
        CHECK(island.world.soldier(soldier.id)->target.empty());
        (*ended)->revert(island.world);
        CHECK(island.world.soldier(soldier.id)->patrol.active);
        (*ended)->apply(island.world);
    }

    // Its holds loaded: a trade ware up to a hold's room, emptied with 0 t.
    {
        const std::uint32_t id = island.world.ships().back().id;
        REQUIRE(!island.world.goods().trade_wares().empty());
        const std::uint8_t ware = island.world.goods().trade_wares().front();
        CHECK(!editor::set_ship_cargo(island.world, id, 9, ware, 32).ok());
        CHECK(!editor::set_ship_cargo(island.world, id, 0, ware, sim::kHoldCapacity + 1).ok());
        CHECK(!editor::set_ship_cargo(island.world, id + 100, 0, ware, 32).ok());
        auto loaded = editor::set_ship_cargo(island.world, id, 1, ware, 30 * 32);
        REQUIRE(loaded.ok());
        (*loaded)->apply(island.world);
        CHECK(island.world.ship(id)->cargo[1].ware == ware);
        CHECK(island.world.ship(id)->cargo[1].amount == 30U * 32U);
        auto emptied = editor::set_ship_cargo(island.world, id, 1, ware, 0);
        REQUIRE(emptied.ok());
        (*emptied)->apply(island.world);
        CHECK(island.world.ship(id)->cargo[1].ware == 0);
        (*emptied)->revert(island.world);
        (*loaded)->revert(island.world);
        CHECK(island.world.ship(id)->cargo[1].ware == 0);

        // The holds the ship has in the game (editor::game_holds): those it lacks are added, one
        // beyond them only emptied.
        const std::size_t own = island.world.ship(id)->cargo.size();
        CHECK(!editor::set_ship_cargo(island.world, id, own + 2, ware, 32, own + 2).ok());
        auto more = editor::set_ship_cargo(island.world, id, own + 1, ware, 32, own + 2);
        REQUIRE(more.ok());
        (*more)->apply(island.world);
        CHECK(island.world.ship(id)->cargo.size() == own + 2);
        CHECK(island.world.ship(id)->cargo[own + 1].ware == ware);
        (*more)->revert(island.world);
        CHECK(island.world.ship(id)->cargo.size() == own);
        CHECK(!editor::set_ship_cargo(island.world, id, own - 1, ware, 32, own - 1).ok());
        CHECK(editor::set_ship_cargo(island.world, id, own - 1, 0, 0, own - 1).ok());
    }

    // A land unit on board, at full health whatever the amount; a name, cannons and a sale.
    {
        const std::uint32_t id = island.world.ships().back().id;
        const std::uint8_t soldiers = sim::unit_ware(assets::figure::kUnitFamilies[0]);
        REQUIRE(sim::is_soldier_ware(soldiers));
        auto boarded = editor::set_ship_cargo(island.world, id, 2, soldiers, 32);
        REQUIRE(boarded.ok());
        (*boarded)->apply(island.world);
        CHECK(island.world.ship(id)->cargo[2].ware == soldiers);
        CHECK(island.world.ship(id)->cargo[2].amount == sim::kHoldCapacity);
        // A second one of its type where a hold takes two; the first keeps its health.
        CHECK(!editor::set_hold_units(island.world, id, 2, 2, 1).ok());
        CHECK(!editor::set_hold_units(island.world, id, 2, 3, 2).ok());
        CHECK(!editor::set_hold_units(island.world, id, 2, 0, 2).ok());
        CHECK(!editor::set_hold_units(island.world, id, 1, 2, 2).ok());  // no unit there
        CHECK(!editor::set_hold_units(island.world, id + 100, 2, 2, 2).ok());
        island.world.ship(id)->cargo[2].amount = 700;
        auto pair = editor::set_hold_units(island.world, id, 2, 2, 2);
        REQUIRE(pair.ok());
        (*pair)->apply(island.world);
        CHECK(sim::units_in(island.world.ship(id)->cargo[2]) == 2);
        CHECK(island.world.ship(id)->cargo[2].amount == 700);
        CHECK(island.world.ship(id)->cargo[2].second == sim::kHoldCapacity);
        const auto problems = editor::original_limit_problems(island.world);
        CHECK(std::any_of(problems.begin(), problems.end(), [](const editor::LimitProblem& p) {
            return p.kind == editor::LimitProblem::Kind::HoldPairs && p.count == 1;
        }));
        // One again, also where the rule is off by now.
        auto single = editor::set_hold_units(island.world, id, 2, 1, 1);
        REQUIRE(single.ok());
        (*single)->apply(island.world);
        CHECK(sim::units_in(island.world.ship(id)->cargo[2]) == 1);
        (*single)->revert(island.world);
        (*pair)->revert(island.world);
        CHECK(sim::units_in(island.world.ship(id)->cargo[2]) == 1);
        (*boarded)->revert(island.world);

        CHECK(!editor::rename_ship(island.world, id, "").ok());
        CHECK(!editor::rename_ship(island.world, id, std::string(41, 'a')).ok());
        CHECK(!editor::rename_ship(island.world, id + 100, "Seestern").ok());
        auto named = editor::rename_ship(island.world, id, "Seestern");
        REQUIRE(named.ok());
        (*named)->apply(island.world);
        CHECK(island.world.ship(id)->name == "Seestern");
        (*named)->revert(island.world);
        CHECK(island.world.ship(id)->name.empty());

        CHECK(!editor::set_ship_cannons(island.world, *figures, id, 7).ok());
        auto armed = editor::set_ship_cannons(island.world, *figures, id, 6);
        REQUIRE(armed.ok());
        (*armed)->apply(island.world);
        CHECK(island.world.ship(id)->cannons == 6);
        (*armed)->revert(island.world);
        CHECK(island.world.ship(id)->cannons == 0);

        CHECK(!editor::set_ship_for_sale(island.world, id, true, sim::ShipCommand::kMaxSaleFactor + 1).ok());
        CHECK(editor::ship_sellable(island.world, island.world.ship(id)->owner));
        auto sale = editor::set_ship_for_sale(island.world, id, true, 192);
        REQUIRE(sale.ok());
        (*sale)->apply(island.world);
        CHECK(island.world.ship(id)->for_sale);
        CHECK(island.world.ship(id)->sale_factor == 192);
        // The scenario keeps all of it (each edit holds the world it makes: one after the other).
        auto both = editor::rename_ship(island.world, id, "Seestern");
        REQUIRE(both.ok());
        (*both)->apply(island.world);
        auto all = editor::set_ship_cannons(island.world, *figures, id, 6);
        REQUIRE(all.ok());
        (*all)->apply(island.world);
        auto bytes = sim::write_game(island.world, island.buildings);
        REQUIRE(bytes.ok());
        auto read = sim::read_game(*bytes, island.buildings);
        REQUIRE(read.ok());
        REQUIRE(read->ship(id) != nullptr);
        CHECK(read->ship(id)->name == "Seestern");
        CHECK(read->ship(id)->cannons == 6);
        CHECK(read->ship(id)->for_sale);
        CHECK(read->ship(id)->sale_factor == 192);
        (*all)->revert(island.world);
        (*both)->revert(island.world);
        (*sale)->revert(island.world);
        CHECK(!island.world.ship(id)->for_sale);
    }

    // Taken away, with the orders that name them.
    const std::uint32_t ship_id = island.world.ships().back().id;
    island.world.ships().front().target = sim::Target{sim::Target::Kind::Ship, 0, 0, 0, 0, ship_id, 0};
    auto gone = editor::remove_ship(island.world, ship_id);
    REQUIRE(gone.ok());
    (*gone)->apply(island.world);
    CHECK(island.world.ship(ship_id) == nullptr);
    CHECK(island.world.ships().front().target.kind == sim::Target::Kind::None);
    CHECK(!editor::remove_ship(island.world, ship_id).ok());
    auto away = editor::remove_unit(island.world, soldier.id);
    REQUIRE(away.ok());
    (*away)->apply(island.world);
    CHECK(island.world.soldiers().empty());
    CHECK(!editor::remove_unit(island.world, soldier.id).ok());

    // Undone, all of it.
    (*away)->revert(island.world);
    (*gone)->revert(island.world);
    (*unit)->revert(island.world);
    (*ship)->revert(island.world);
    CHECK(island.world.ships().size() == before.ships().size());
    CHECK(island.world.soldiers().empty());
}

TEST_CASE("construction: the editor gives the pirates a ship of theirs") {
    Island island;
    std::vector<sim::Player> players = island.world.players();
    players.resize(3);
    sim::make_neutral(players[2], sim::faction::kPirates);
    island.world.set_players(players);
    const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: FIGUR\n"
        "  Nummer: 31\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 2\n  Speed: 500\n  Maxenergy: 60\n"
        "EndObj\n",
        types);
    auto figures = assets::FigureTable::from_cod(doc);
    REQUIRE(figures.ok());
    auto ship = editor::place_ship(island.world, island.buildings, *figures, 2, assets::figure::kPirate, 3, 3, 0);
    REQUIRE(ship.ok());
    (*ship)->apply(island.world);
    CHECK(island.world.ships().back().owner == 2);
    CHECK(island.world.ships().back().figure == assets::figure::kPirate);
    // Not for the free trader.
    players.resize(4);
    sim::make_neutral(players[3], sim::faction::kTrader);
    island.world.set_players(players);
    CHECK(!editor::place_ship(island.world, island.buildings, *figures, 3, assets::figure::kPirate, 6, 6, 0).ok());
}

TEST_CASE("construction: the editor gives the natives their spearmen, and the players too") {
    Island island;
    std::vector<sim::Player> players = island.world.players();
    players.resize(4);
    sim::make_neutral(players[2], sim::faction::kNatives);
    sim::make_neutral(players[3], sim::faction::kPirates);
    island.world.set_players(players);
    const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
    const auto doc = assets::cod::parse(
        "Soldat: 1, 5, 80\n"
        "Objekt: FIGUR\n"
        "  Nummer: 1\n  Kind: 1\n  Gfx: 0\n  Blocknr: 1\n  Speed: 260\n  Maxenergy: 20\n"
        "  Nummer: 33\n  Kind: 1\n  Gfx: 0\n  Blocknr: 1\n  Speed: 260\n  Maxenergy: 15\n"
        "EndObj\n",
        types);
    auto figures = assets::FigureTable::from_cod(doc);
    REQUIRE(figures.ok());
    // Disbanding him costs nothing, though his Kind is a swordsman's.
    CHECK(figures->disband_cost(1) == 80);
    CHECK(figures->disband_cost(assets::figure::kSpearman) == 0);
    // Not the pirates'; a player's from the map, and the natives'.
    CHECK(!editor::place_unit(island.world, island.buildings, *figures, 3, assets::figure::kSpearman, 20, 20, 0).ok());
    auto own = editor::place_unit(island.world, island.buildings, *figures, 0, assets::figure::kSpearman, 22, 20, 0);
    REQUIRE(own.ok());
    auto unit = editor::place_unit(island.world, island.buildings, *figures, 2, assets::figure::kSpearman, 20, 20, 0);
    REQUIRE(unit.ok());
    (*unit)->apply(island.world);
    REQUIRE(island.world.soldiers().size() == 1);
    CHECK(island.world.soldiers().back().owner == 2);
    CHECK(island.world.soldiers().back().figure == assets::figure::kSpearman);
    CHECK(island.world.soldiers().back().health == figures->get(assets::figure::kSpearman)->combat.max_health);
}

TEST_CASE("construction: the editor gives the free trader his ship, and him alone") {
    Island island;
    std::vector<sim::Player> players = island.world.players();
    players.resize(3);
    sim::make_neutral(players[2], sim::faction::kTrader);
    island.world.set_players(players);
    const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: FIGUR\n"
        "  Nummer: 29\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 2\n  Speed: 500\n  Maxenergy: 60\n"
        "EndObj\n",
        types);
    auto figures = assets::FigureTable::from_cod(doc);
    REQUIRE(figures.ok());
    auto ship = editor::place_ship(island.world, island.buildings, *figures, 2, assets::figure::kTrader, 3, 3, 0);
    REQUIRE(ship.ok());
    (*ship)->apply(island.world);
    const sim::Ship& placed = island.world.ships().back();
    CHECK(placed.owner == 2);
    CHECK(placed.trader);
    CHECK(placed.trader_goods.size() == island.world.goods().end());
    // It stays his.
    CHECK(!editor::ship_transferable(island.world, placed.id));
    CHECK(!editor::set_ship_owner(island.world, placed.id, 0).ok());
    // Not his ship for a player, and no other ship for him.
    CHECK(!editor::place_ship(island.world, island.buildings, *figures, 0, assets::figure::kTrader, 6, 6, 0).ok());
}

TEST_CASE("construction: the editor names the pirates' nest and gives them one city on an island") {
    Island island;
    std::vector<sim::Player> players = island.world.players();
    players.resize(3);
    sim::make_neutral(players[2], sim::faction::kPirates);
    island.world.set_players(players);
    island.world.set_city_name_index(1);
    sim::BuildOrder order;
    order.player = 2;
    order.island = 0;
    order.items = {{kKontor, 5, 10, 0, 0}};
    editor::PlacedBuildings nest =
        editor::place_buildings(island.world, island.buildings, order, island.names, "Piratennest");
    REQUIRE(nest.step != nullptr);
    nest.step->apply(island.world);
    REQUIRE(island.world.cities().size() == 1);
    CHECK(island.world.cities()[0].owner == 2);
    CHECK(island.world.cities()[0].name == "Piratennest");
    CHECK(island.world.city_name_index() == 1);  // the settlers' list keeps its turn
    // A second city of theirs on the island is refused, as a player's.
    order.items = {{kKontor, 5, 20, 0, 0}};
    editor::PlacedBuildings second =
        editor::place_buildings(island.world, island.buildings, order, island.names, "Piratennest");
    CHECK(second.step == nullptr);
    REQUIRE(!second.plan.items.empty());
    CHECK(second.plan.items[0].refusal == sim::BuildRefusal::CityLimit);
    // Another nest elsewhere takes the next number.
    CHECK(editor::numbered_name(island.world, "Piratennest") == "Piratennest 2");
    CHECK(editor::numbered_name(island.world, "Eingeborenendorf") == "Eingeborenendorf");
}

TEST_CASE("construction: water under grass comes back as meadow, beside the beach too (F18)") {
    // The ground layer can hold water where the island shows grass (an island template's water
    // under a city's grass). Demolishing a house there showed the water amid land, with no shore;
    // beside the beach a road torn down left a strip of open water in the island.
    Island island;
    island.found();
    sim::IslandMap& map = island.world.island(0).map;
    const sim::MapCell sea{static_cast<std::uint16_t>(island.buildings.by_id(kSea)->gfx), 0, 0};
    for (std::uint32_t y = 13; y <= 14; ++y) {
        for (std::uint32_t x = 8; x <= 9; ++x) {
            map.set_ground_cell(x, y, sea);
        }
        map.set_ground_cell(5, y + 3, sea);
        map.set_ground_cell(6, y + 3, sea);
    }
    for (std::uint32_t y = 18; y <= 19; ++y) {
        map.set_ground_cell(5, y, sea);
    }
    REQUIRE(island.build({{kHouse, 8, 13, 0, 0}}).placed == 1);
    REQUIRE(island.build({{kHouse, 5, 16, 0, 0}}).placed == 1);
    REQUIRE(island.build({{kRoad, 5, 18, 0, 0}, {kRoad, 5, 19, 0, 0}}).placed == 2);
    CHECK(island.demolish({9, 14}, {9, 14}) == 1);
    CHECK(island.demolish({6, 17}, {6, 17}) == 1);
    CHECK(island.demolish({5, 18}, {5, 19}) == 2);
    for (std::int32_t y = 13; y <= 14; ++y) {
        for (std::int32_t x = 8; x <= 9; ++x) {
            CHECK(island.at(x, y)->id == sim::id::kMeadow);
            CHECK(island.city_at(x, y) == 0);
        }
        // Beside the beach as well: a house or road stood on land, and land comes back.
        CHECK(island.at(5, y + 3)->id == sim::id::kMeadow);
        CHECK(island.at(6, y + 3)->id == sim::id::kMeadow);
    }
    for (std::int32_t y = 18; y <= 19; ++y) {
        CHECK(island.at(5, y)->id == sim::id::kMeadow);
    }
}

namespace {

/// Rules::more_kontors on the island: the city founded from the ship at (5, 10), with goods to build.
struct KontorCity : Island {
    explicit KontorCity(bool kontor_ruin = false) : Island(0x2U, 0, -1, kontor_ruin) {
        world.set_more_kontors(true);
        found();
        sim::City* city = world.city(0, 0);
        for (const std::uint8_t ware : {buildings.materials().tools, buildings.materials().wood}) {
            city->ensure_ware(ware);
            city->goods[ware] = 20 * 32;
        }
    }
    std::size_t city_tiles() const {
        std::size_t n = 0;
        const sim::IslandMap& map = world.islands()[0].map;
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            for (std::uint32_t x = 0; x < map.width(); ++x) {
                n += map.top(x, y).city == 0 ? 1U : 0U;
            }
        }
        return n;
    }
};

}  // namespace

TEST_CASE("more Kontors: without the setting a city has one Kontor, as in the original") {
    Island island;
    island.found();
    sim::City* city = island.world.city(0, 0);
    city->ensure_ware(island.buildings.materials().tools);
    city->goods[island.buildings.materials().tools] = 20 * 32;
    REQUIRE(island.build({{kMarket, 7, 15, 0, 0}}).placed == 1);
    CHECK(island.build({{kKontor, 5, 15, 0, 0}}).items[0].refusal == sim::BuildRefusal::SecondKontor);
    CHECK(island.build({{kKontor, 5, 15, 0, 0}}, 0).items[0].refusal == sim::BuildRefusal::SecondKontor);
    // Founding without a ship stays what it was: no goods.
    CHECK(island.build({{kKontor, 5, 24, 0, 0}}, std::nullopt, 1).items[0].refusal == sim::BuildRefusal::Tools);
    CHECK(!sim::further_kontor(island.world, island.buildings, 0, 0, {5, 15}));
    // A founding order of several Kontors from a ship places them all, as before the setting.
    Island row;
    CHECK(row.build({{kKontor, 5, 10, 0, 0}, {kKontor, 5, 14, 0, 0}}, 0).placed == 2);
    CHECK(row.world.cities().size() == 1);
}

TEST_CASE("more Kontors: a further Kontor from the build menu, within the city's markets, sharing its warehouse") {
    KontorCity k;
    // The first Kontor's land alone is not enough, nor a market that covers part of the footprint.
    CHECK(k.build({{kKontor, 5, 15, 0, 0}}).items[0].refusal == sim::BuildRefusal::MarketReach);
    REQUIRE(k.build({{kMarket, 7, 7, 0, 0}}).placed == 1);  // reaches rows 15 and 16, not 17
    CHECK(k.build({{kKontor, 5, 15, 0, 0}}).items[0].refusal == sim::BuildRefusal::MarketReach);
    REQUIRE(k.build({{kMarket, 7, 15, 0, 0}}).placed == 1);
    // A ship founds no further Kontor; another player builds none in the city; the coast is needed.
    CHECK(k.build({{kKontor, 5, 15, 0, 0}}, 0).items[0].refusal == sim::BuildRefusal::KontorFromMenu);
    CHECK(k.build({{kKontor, 5, 15, 0, 0}}, std::nullopt, 1).items[0].refusal == sim::BuildRefusal::ForeignCity);
    CHECK(k.build({{kKontor, 9, 15, 0, 0}}).items[0].refusal == sim::BuildRefusal::NoCoast);
    // The preview and the order plan the same.
    sim::BuildOrder order;
    order.player = 0;
    order.island = 0;
    order.items = {{kKontor, 5, 15, 0, 0}};
    CHECK(sim::plan_build(k.world, k.buildings, order).items[0].ok());

    const std::size_t tiles = k.city_tiles();
    const std::int64_t money = k.world.players()[0].money;
    CHECK(sim::city_with_further_kontors(k.world, k.buildings) == nullptr);
    const sim::BuildPlan plan = k.build({{kKontor, 5, 15, 0, 0}});
    REQUIRE(plan.placed == 1);
    // The city the tool names when the setting is to be switched off under it.
    CHECK(sim::city_with_further_kontors(k.world, k.buildings) == k.world.city(0, 0));
    CHECK(plan.city == 0);
    CHECK(plan.items[0].rotation == 2);  // its long side at the beach
    CHECK(k.world.cities().size() == 1);
    // The city paid: its goods and the player's gold; the ship nothing.
    const sim::City& city = *k.world.city(0, 0);
    CHECK(city.goods[k.buildings.materials().tools] == 17 * 32);
    CHECK(city.goods[k.buildings.materials().wood] == 16 * 32);
    CHECK(k.world.players()[0].money == money - 100);
    CHECK(k.world.ships()[0].load(k.buildings.materials().tools) == 7 * 32);
    // The first Kontor stays the city's, the further one claims no land of its own.
    CHECK(city.warehouse_x == 5);
    CHECK(city.warehouse_y == 10);
    CHECK(k.city_tiles() == tiles);
    CHECK(k.city_at(5, 15) == 0);
    CHECK(sim::further_kontor(k.world, k.buildings, 0, 0, {5, 15}));
    CHECK(!sim::further_kontor(k.world, k.buildings, 0, 0, {5, 10}));
    CHECK(k.world.production_index(0, 5, 15).has_value());
    // Its piers are laid, as a new Kontor's.
    CHECK(k.at(4, 16)->kind == sim::kind::kPier);
    // It is a port of the one warehouse: a ship there loads the city's goods.
    sim::Ship& ship = k.world.ships()[0];
    ship.place(12, 27);
    const auto port = sim::kontor_in_reach(k.world, k.buildings, ship.x, ship.y);
    REQUIRE(port.has_value());
    CHECK(*port == 0);
    k.world.set_more_kontors(false);
    CHECK(!sim::kontor_in_reach(k.world, k.buildings, ship.x, ship.y).has_value());
    k.world.set_more_kontors(true);
    const assets::FigureTable figures;
    const sim::Rules rules;
    sim::Fleet fleet(k.world, k.buildings, figures, rules);
    const auto wood = static_cast<std::uint8_t>(k.buildings.materials().wood);
    CHECK(fleet.transfer(sim::CargoTransfer{0, ship.id, wood, true, 2 * 32}) == 2 * 32);
    CHECK(k.world.city(0, 0)->goods[wood] == 14 * 32);
    CHECK(k.world.ships()[0].load(wood) == 8 * 32);  // 10 t less the 4 t of the founding, and 2 t
}

TEST_CASE("more Kontors: a ship's right click on any port of a city sails to the city") {
    KontorCity k;
    REQUIRE(k.build({{kMarket, 7, 15, 0, 0}}).placed == 1);
    REQUIRE(k.build({{kKontor, 5, 15, 0, 0}}).placed == 1);
    const sim::City* city = k.world.city(0, 0);
    // Both Kontors name the city (the order Target::city_of docks at the nearer); the market none.
    CHECK(app::kontor_city(k.world, k.buildings, 0, {5, 10}) == city);
    CHECK(app::kontor_city(k.world, k.buildings, 0, {5, 15}) == city);
    CHECK(app::kontor_city(k.world, k.buildings, 0, {7, 15}) == nullptr);
    // Another player's click: a visit with a trade treaty, an attack on that very port without one
    // or with F (map_input), as for the first Kontor.
    k.world.diplomacy().relation(1, 0).trade = sim::Treaty::Signed;
    k.world.diplomacy().relation(0, 1).trade = sim::Treaty::Signed;
    CHECK(!app::ship_attacks_kontor(k.world, 1, city->owner, false));
    CHECK(app::ship_attacks_kontor(k.world, 1, city->owner, true));
    // Without the setting only the first Kontor is a port, as before.
    k.world.set_more_kontors(false);
    CHECK(app::kontor_city(k.world, k.buildings, 0, {5, 10}) == city);
    CHECK(app::kontor_city(k.world, k.buildings, 0, {5, 15}) == nullptr);
}

TEST_CASE("more Kontors: a ship sent to the city docks at the Kontor nearest by its way") {
    // A ship from the south, sent to the city: with the setting at the further Kontor (5, 15),
    // without it at the first (5, 10).
    const auto dock = [](bool more) {
        KontorCity k;
        REQUIRE(k.build({{kMarket, 7, 15, 0, 0}}).placed == 1);
        REQUIRE(k.build({{kKontor, 5, 15, 0, 0}}).placed == 1);
        k.world.set_more_kontors(more);
        const assets::FigureTable figures;
        const sim::Rules rules;
        sim::Fleet fleet(k.world, k.buildings, figures, rules);
        const std::uint32_t id = k.world.ships()[0].id;
        k.world.ships()[0].place(12, 60);
        REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::city_of(0, 0)}));
        for (int i = 0; i < 1200; ++i) {
            fleet.tick(100);
        }
        const sim::Ship& ship = *k.world.ship(id);
        return std::pair{sim::building_in_reach(k.world, k.buildings, 0, 5, 10, ship.x, ship.y),
                         sim::building_in_reach(k.world, k.buildings, 0, 5, 15, ship.x, ship.y)};
    };
    const auto [first, further] = dock(true);
    CHECK(!first);
    CHECK(further);
    CHECK(dock(false).first);
}

TEST_CASE("more Kontors: a further Kontor that loses its market falls, it never passes to another player") {
    // Without a ruin record the ground comes back; with one (the original's data) the ruin stays
    // and goes with its tiles.
    for (const bool ruin : {false, true}) {
        KontorCity k(ruin);
        REQUIRE(k.build({{kMarket, 7, 15, 0, 0}}).placed == 1);
        REQUIRE(k.build({{kMarket, 7, 20, 0, 0}}).placed == 1);
        REQUIRE(k.build({{kKontor, 5, 20, 0, 0}}).placed == 1);
        REQUIRE(sim::further_kontor(k.world, k.buildings, 0, 0, {5, 20}));
        // Player 1 founds south of it from its own ship; its circle reaches over the further Kontor.
        sim::Ship ship = sim::make_ship("Other", 12, 40, 21, 1, 0);
        ship.cargo.resize(2);
        ship.cargo[0] = sim::CargoSlot{k.buildings.materials().tools, 10 * 32, 0};
        ship.cargo[1] = sim::CargoSlot{k.buildings.materials().wood, 10 * 32, 0};
        k.world.add_ship(ship);
        const sim::BuildPlan other = k.build({{kKontor, 5, 27, 0, 0}}, 1, 1);
        REQUIRE(other.placed == 1);
        const std::uint8_t city1 = k.city_at(5, 27);
        REQUIRE(k.world.city(0, city1) != nullptr);
        REQUIRE(city1 != 0);
        CHECK(k.city_at(5, 20) == 0);
        // The markets fall: the land only they held goes to player 1's city, the further Kontor does not.
        REQUIRE(sim::destroy_building(k.world, k.buildings, 0, {7, 15}, &k.events));
        REQUIRE(sim::destroy_building(k.world, k.buildings, 0, {7, 20}, &k.events));
        CHECK(k.city_at(5, 20) == city1);
        const auto there = sim::building_at(k.world, k.buildings, 0, {5, 20});
        if (ruin) {
            REQUIRE(there.has_value());
            CHECK(there->type->destroyed);
            CHECK(there->city == city1);
        } else {
            CHECK((!there || there->type->prod_kind != sim::prod::kKontor));
        }
        // Around the old footprint no standing Kontor, and no standing building split over two cities.
        for (std::int32_t y = 17; y < 25; ++y) {
            for (std::int32_t x = 4; x < 12; ++x) {
                const auto b = sim::building_at(k.world, k.buildings, 0, {x, y});
                if (!b || b->type->destroyed) {
                    continue;
                }
                CHECK(b->type->prod_kind != sim::prod::kKontor);
                for (std::uint32_t j = 0; j < b->height; ++j) {
                    for (std::uint32_t i = 0; i < b->width; ++i) {
                        CHECK(k.city_at(b->origin.x + static_cast<std::int32_t>(i),
                                        b->origin.y + static_cast<std::int32_t>(j)) == b->city);
                    }
                }
            }
        }
        CHECK(k.world.city(0, city1)->warehouse_y == 27);
        CHECK(k.world.city(0, 0)->warehouse_y == 10);
    }
}

TEST_CASE("more Kontors: a city of a high number loses a further Kontor with its markets' land too") {
    // City numbers 0 .. 8 taken while the city is founded, so it gets number 9 (the territory
    // passes once skipped cities from 8 on).
    Island k;
    k.world.set_more_kontors(true);
    k.world.set_cities_per_island(16);
    for (std::uint8_t i = 0; i < 9; ++i) {
        sim::City placeholder;
        placeholder.island = 0;
        placeholder.index = i;
        placeholder.owner = 1;
        k.world.add_city(std::move(placeholder));
    }
    REQUIRE(k.build({{kKontor, 5, 10, 0, 0}}, 0).placed == 1);
    const std::uint8_t index = k.city_at(5, 10);
    REQUIRE(index == 9);
    sim::City* city = k.world.city(0, index);
    REQUIRE(city != nullptr);
    for (const std::uint8_t ware : {k.buildings.materials().tools, k.buildings.materials().wood}) {
        city->ensure_ware(ware);
        city->goods[ware] = 20 * 32;
    }
    REQUIRE(k.build({{kMarket, 7, 15, 0, 0}}).placed == 1);
    REQUIRE(k.build({{kMarket, 7, 20, 0, 0}}).placed == 1);
    REQUIRE(k.build({{kKontor, 5, 20, 0, 0}}).placed == 1);
    REQUIRE(sim::further_kontor(k.world, k.buildings, 0, index, {5, 20}));
    // The northern market gone, the southern one still holds the port's land.
    REQUIRE(sim::destroy_building(k.world, k.buildings, 0, {7, 15}, &k.events));
    REQUIRE(sim::further_kontor(k.world, k.buildings, 0, index, {5, 20}));
    // The demolition preview of the southern one counts the port among what falls with it.
    CHECK(sim::demolish_loss(k.world, k.buildings, sim::DemolishOrder{0, 0, {7, 20}, {7, 20}}).buildings > 0);
    // Both markets gone: the land only they held is the city's no more, and no Kontor stands on it.
    REQUIRE(sim::destroy_building(k.world, k.buildings, 0, {7, 20}, &k.events));
    CHECK(k.city_at(5, 21) != index);
    const auto there = sim::building_at(k.world, k.buildings, 0, {5, 20});
    CHECK((!there || there->type->destroyed || there->type->prod_kind != sim::prod::kKontor));
    REQUIRE(k.world.city(0, index) != nullptr);
    CHECK(k.world.city(0, index)->warehouse_y == 10);
}

TEST_CASE("more Kontors: the first Kontor on an island is founded from a ship only, one per order") {
    Island island;
    island.world.set_more_kontors(true);
    // The build menu's Kontor founds no city; nor does another player's ship.
    CHECK(island.build({{kKontor, 5, 10, 0, 0}}).items[0].refusal == sim::BuildRefusal::FoundFromShip);
    CHECK(island.build({{kKontor, 5, 10, 0, 0}}, 0, 1).items[0].refusal == sim::BuildRefusal::FoundFromShip);
    // The ship founds as in the original, its range and the city limit kept.
    island.world.ships()[0].x = 90;
    CHECK(island.build({{kKontor, 5, 10, 0, 0}}, 0).items[0].refusal == sim::BuildRefusal::ShipTooFar);
    island.world.ships()[0].x = 12;
    // One order founds one city with one Kontor, however many it holds: the others would be further
    // Kontors, which come from the build menu.
    const sim::BuildPlan plan = island.build({{kKontor, 5, 10, 0, 0}, {kKontor, 5, 14, 0, 0}}, 0);
    CHECK(plan.placed == 1);
    CHECK(plan.items[1].refusal == sim::BuildRefusal::KontorFromMenu);
    CHECK(island.world.cities().size() == 1);
    CHECK(island.build({{kKontor, 5, 24, 0, 0}}, 0).items[0].refusal == sim::BuildRefusal::CityLimit);
}

TEST_CASE("more Kontors: demolishing, upgrading and losing the first Kontor keep one city and its goods") {
    KontorCity k;
    REQUIRE(k.build({{kMarket, 7, 15, 0, 0}}).placed == 1);
    REQUIRE(k.build({{kKontor, 5, 15, 0, 0}}).placed == 1);
    // The first Kontor stays while the further one stands; the further one goes like a market.
    CHECK(k.demolish({5, 10}, {5, 10}) == 0);
    CHECK(k.demolish({5, 15}, {5, 15}) == 1);
    CHECK(k.world.city(0, 0)->warehouse_x == 5);
    CHECK(k.world.city(0, 0)->warehouse_y == 10);
    REQUIRE(k.build({{kKontor, 5, 15, 0, 0}}).placed == 1);
    // An upgrade in place of the further Kontor keeps it a further one.
    k.world.player(0)->infra_mask = 0xFFFFFFFFU;
    const sim::BuildPlan up = k.build({{kKontor2, 5, 15, 0, 0}});
    REQUIRE(up.placed == 1);
    CHECK(up.items[0].upgrade);
    CHECK(sim::further_kontor(k.world, k.buildings, 0, 0, {5, 15}));
    CHECK(k.world.city(0, 0)->warehouse_y == 10);
    sim::City* city = k.world.city(0, 0);
    // The further Kontor II (one ware each way) leaves the first Kontor's trade settings alone.
    for (const std::uint8_t ware : {k.buildings.materials().tools, k.buildings.materials().wood}) {
        if (ware >= city->trade.size()) {
            city->trade.resize(std::size_t{ware} + 1);
        }
        city->trade[ware].sell = true;
    }
    // The first Kontor gone without a ruin (this data has none): the further one becomes the city's
    // first, and the city keeps its goods; the trade settings fit its limit, as on loading.
    const std::uint32_t tools = city->goods[k.buildings.materials().tools];
    REQUIRE(sim::destroy_building(k.world, k.buildings, 0, {5, 10}, &k.events));
    REQUIRE(k.world.city(0, 0) != nullptr);
    CHECK(k.world.cities().size() == 1);
    CHECK(k.world.city(0, 0)->warehouse_x == 5);
    CHECK(k.world.city(0, 0)->warehouse_y == 15);
    CHECK(k.world.city(0, 0)->goods[k.buildings.materials().tools] == tools);
    CHECK(!k.world.city(0, 0)->trade_of(k.buildings.materials().tools)->sell);
    CHECK(!k.world.city(0, 0)->trade_of(k.buildings.materials().wood)->sell);
    CHECK(!sim::further_kontor(k.world, k.buildings, 0, 0, {5, 15}));
    // Without the setting the city goes with its only Kontor, as in the original.
    KontorCity off;
    off.world.set_more_kontors(false);
    REQUIRE(sim::destroy_building(off.world, off.buildings, 0, {5, 10}, &off.events));
    CHECK(off.world.city(0, 0) == nullptr);
}

TEST_CASE("more Kontors: the setting is kept in the savegame, older files have one Kontor per city") {
    const assets::BuildingTable buildings = make_buildings();
    const assets::FigureTable figures;
    for (const bool more : {false, true}) {
        sim::World world(60, 40);
        sim::Rules rules;
        rules.more_kontors = more;
        world.set_saved_rules(rules);
        auto bytes = sim::write_game(world, buildings);
        REQUIRE(bytes.ok());
        auto loaded = sim::read_game(*bytes, buildings);
        REQUIRE(loaded.ok());
        REQUIRE(loaded->saved_rules().has_value());
        CHECK(loaded->saved_rules()->more_kontors == more);
        const sim::Simulation game(*loaded, buildings, figures, sim::Rules{});
        CHECK(game.rules().more_kontors == more);
        CHECK(loaded->more_kontors() == more);
    }
    CHECK(!sim::Rules::original().more_kontors);
    CHECK(!sim::Rules::open1602().more_kontors);

    // A city with a further Kontor comes back from its file with the same first one.
    KontorCity k;
    REQUIRE(k.build({{kMarket, 7, 15, 0, 0}}).placed == 1);
    REQUIRE(k.build({{kKontor, 5, 15, 0, 0}}).placed == 1);
    sim::Rules rules;
    rules.more_kontors = true;
    k.world.set_saved_rules(rules);
    const auto bytes = sim::write_game(k.world, k.buildings);
    REQUIRE(bytes.ok());
    auto loaded = sim::read_game(*bytes, k.buildings);
    REQUIRE(loaded.ok());
    const sim::Simulation game(*loaded, k.buildings, figures, sim::Rules{});
    REQUIRE(loaded->city(0, 0) != nullptr);
    CHECK(loaded->city(0, 0)->warehouse_x == 5);
    CHECK(loaded->city(0, 0)->warehouse_y == 10);
    CHECK(sim::further_kontor(*loaded, k.buildings, 0, 0, {5, 15}));
}

TEST_CASE("more Kontors: a Kontor order from a ship is paid by the player's own ship, never a cart or another's") {
    // A trade cart founds nothing, its goods stay on it.
    for (const bool more : {false, true}) {
        Island cart;
        cart.world.set_more_kontors(more);
        cart.world.ships()[0].figure = assets::figure::kTradeCart;
        const std::uint32_t load = cart.world.ships()[0].load(cart.buildings.materials().tools);
        CHECK(cart.build({{kKontor, 5, 10, 0, 0}}, 0).placed == 0);
        CHECK(cart.world.cities().empty());
        CHECK(cart.world.ships()[0].load(cart.buildings.materials().tools) == load);
        // Another player's ship pays for no one else's Kontor.
        Island foreign;
        foreign.world.set_more_kontors(more);
        const std::uint32_t before = foreign.world.ships()[0].load(foreign.buildings.materials().tools);
        CHECK(foreign.build({{kKontor, 5, 10, 0, 0}}, 0, 1).placed == 0);
        CHECK(foreign.world.cities().empty());
        CHECK(foreign.world.ships()[0].load(foreign.buildings.materials().tools) == before);
    }
    // The upgrade of a city's Kontor is the city's, whichever ship the order names.
    KontorCity k;
    k.world.player(0)->infra_mask = 0xFFFFFFFFU;
    const std::uint8_t ware = k.buildings.materials().tools;
    const std::uint32_t on_ship = k.world.ships()[0].load(ware);
    const std::uint32_t in_city = k.world.city(0, 0)->goods[ware];
    const sim::BuildPlan up = k.build({{kKontor2, 5, 10, 0, 0}}, 0);
    REQUIRE(up.placed == 1);
    CHECK(up.items[0].upgrade);
    CHECK(k.world.ships()[0].load(ware) == on_ship);
    // Back to Kontor I (tools and wood in this data): the city pays, the ship nothing.
    const sim::BuildPlan down = k.build({{kKontor, 5, 10, 0, 0}}, 0);
    REQUIRE(down.placed == 1);
    CHECK(k.world.ships()[0].load(ware) == on_ship);
    CHECK(k.world.city(0, 0)->goods[ware] == in_city - 3 * 32);
}

TEST_CASE("more Kontors: a further Kontor annexes no free land, the original's edge rule notwithstanding") {
    KontorCity k;
    sim::OriginalBugs bugs;
    bugs.building_radius = true;
    k.world.set_original_bugs(bugs);
    REQUIRE(k.build({{kMarket, 7, 15, 0, 0}}).placed == 1);
    k.world.island(0).map.set_city(5, 15, sim::MapCell::kNoCity, sim::kNoPlayer);
    CHECK(k.build({{kKontor, 5, 15, 0, 0}}).items[0].refusal == sim::BuildRefusal::Territory);
    CHECK(k.city_at(5, 15) == sim::MapCell::kNoCity);
}

TEST_CASE("more Kontors: a further Kontor built over a tree takes no land either") {
    for (const bool tree : {false, true}) {
        KontorCity k;
        REQUIRE(k.build({{kMarket, 7, 13, 0, 0}}).placed == 1);
        if (tree) {
            REQUIRE(k.world.island(0).map.place(*k.buildings.by_id(kTree), 5, 15, 0, 0, 0, 0).ok());
            REQUIRE(k.at(5, 15)->id == kTree);
            CHECK(!sim::further_kontor(k.world, k.buildings, 0, 0, {5, 15}));  // a tree is no Kontor
        }
        // The placement shows no circle there, over the tree or not; the first Kontor's step up does.
        CHECK(app::planned_further_kontor(k.world, k.buildings, 0, *k.buildings.by_id(kKontor), {5, 15}));
        CHECK(!app::planned_further_kontor(k.world, k.buildings, 0, *k.buildings.by_id(kKontor2), {5, 11}));
        REQUIRE(k.city_at(5, 28) == sim::MapCell::kNoCity);  // founding there shows its circle
        CHECK(!app::planned_further_kontor(k.world, k.buildings, 0, *k.buildings.by_id(kKontor), {5, 28}));
        CHECK(!app::planned_further_kontor(k.world, k.buildings, 0, *k.buildings.by_id(kMarket), {5, 15}));
        const std::size_t tiles = k.city_tiles();
        const sim::BuildPlan plan = k.build({{kKontor, 5, 15, 0, 0}});
        REQUIRE(plan.placed == 1);
        CHECK(sim::further_kontor(k.world, k.buildings, 0, 0, {5, 15}));
        CHECK(k.city_tiles() == tiles);
    }
}

TEST_CASE("more Kontors: the city of a Kontor order lies under the footprint it is turned to") {
    // At (5, 15) the Kontor turns its long side to the beach (2 x 3). Turned the other way (3 x 2)
    // it would cover (7, 15), another player's: that tile decides nothing, whichever way the order
    // came.
    for (const std::uint8_t rotation : {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{3}}) {
        KontorCity k;
        REQUIRE(k.build({{kMarket, 7, 13, 0, 0}}).placed == 1);
        sim::City other;
        other.island = 0;
        other.index = 1;
        other.owner = 1;
        k.world.add_city(std::move(other));
        k.world.island(0).map.set_city(7, 15, 1, 1);
        sim::BuildOrder order;
        order.player = 0;
        order.island = 0;
        order.items = {{kKontor, 5, 15, rotation, 0}};
        const sim::BuildPlan plan = sim::plan_build(k.world, k.buildings, order);
        CHECK(plan.city == 0);
        CHECK(plan.items[0].ok());
        CHECK(plan.items[0].rotation == 2);
    }
}

TEST_CASE("more Kontors: a further Kontor's step up lies where it stands, its piers off other cities' beach") {
    for (const std::uint8_t rotation : {std::uint8_t{0}, std::uint8_t{1}}) {
        KontorCity k;
        k.world.player(0)->infra_mask = 0xFFFFFFFFU;
        REQUIRE(k.build({{kMarket, 7, 13, 0, 0}}).placed == 1);
        sim::City other;
        other.island = 0;
        other.index = 1;
        other.owner = 1;
        k.world.add_city(std::move(other));
        // A beach tile of another city in front of the further Kontor: no pier there.
        k.world.island(0).map.set_city(4, 16, 1, 1);
        const auto beach = k.at(4, 16)->id;
        REQUIRE(k.build({{kKontor, 5, 15, rotation, 0}}).placed == 1);
        CHECK(k.at(4, 15)->kind == sim::kind::kPier);
        CHECK(k.at(4, 17)->kind == sim::kind::kPier);
        CHECK(k.at(4, 16)->id == beach);
        // Another city's tile beside it, outside its footprint but inside the footprint the order
        // came with (3 x 2): the step up in place is the same whichever way it came.
        k.world.island(0).map.set_city(7, 15, 1, 1);
        const sim::BuildPlan up = k.build({{kKontor2, 5, 15, rotation, 0}});
        CHECK(up.placed == 1);
        CHECK(up.items[0].upgrade);
        CHECK(up.items[0].rotation == 2);
    }
}

TEST_CASE("farm fields: the button's picture, count and cost are those of the order the key gives") {
    Island island(0x2U, 1);
    island.found();
    REQUIRE(island.build({{kPlantation, 9, 12, 0, 0}, {kForester, 9, 8, 0, 0}, {kPasture, 6, 15, 0, 0}}).placed == 3);
    const auto orders = [&](std::int32_t x, std::int32_t y, sim::PlayerId player = 0) {
        return app::farm_orders(island.world, island.buildings, player, 0, x, y);
    };
    const auto work = [&](std::int32_t x, std::int32_t y, sim::PlayerId player = 0) {
        return app::farm_work(island.world, island.buildings, player, 0, x, y);
    };

    // A planted tree in the pasture's reach.
    sim::IslandMap& map = island.world.island(0).map;
    map.set_sprite(5, 16, static_cast<std::uint16_t>(island.buildings.by_id(kTree)->gfx));

    // The plantation: its ripe crop, five gold a field.
    const auto fields = work(9, 12);
    REQUIRE(fields.has_value());
    CHECK(fields->sprite == 46);
    CHECK(!fields->trees);
    CHECK(!fields->fells);
    CHECK(fields->count > 0);
    CHECK(fields->cost == 5 * static_cast<std::int64_t>(fields->count));
    const auto plant = orders(9, 12);
    REQUIRE(plant.size() == 1);
    const auto* order = std::get_if<sim::BuildOrder>(&plant[0]);
    REQUIRE(order != nullptr);
    CHECK(sim::execute_build(island.world, island.buildings, *order, island.names, nullptr).placed == fields->count);
    // Everything planted: the button stays, with nothing to do.
    REQUIRE(work(9, 12).has_value());
    CHECK(work(9, 12)->count == 0);
    CHECK(!work(9, 12)->short_of_gold);
    CHECK(orders(9, 12).empty());

    // The forester plants trees.
    const auto trees = work(9, 8);
    REQUIRE(trees.has_value());
    CHECK(trees->sprite == 105);
    CHECK(trees->trees);
    CHECK(!trees->fells);

    // The pasture has the trees in its reach taken down, for nothing.
    const auto fell = work(6, 15);
    REQUIRE(fell.has_value());
    CHECK(fell->fells);
    CHECK(fell->count > 0);
    CHECK(fell->cost == 0);
    CHECK(orders(6, 15).size() == fell->count);
    CHECK(std::holds_alternative<sim::DemolishOrder>(orders(6, 15)[0]));

    // Not for the other player, not for a building without fields, not off the island.
    for (const auto& [x, y, player] :
         {std::tuple{9, 12, 1}, std::tuple{5, 10, 0}, std::tuple{12, 25, 0}, std::tuple{-1, 99, 0}}) {
        CHECK(!work(x, y, static_cast<sim::PlayerId>(player)).has_value());
        CHECK(orders(x, y, static_cast<sim::PlayerId>(player)).empty());
    }

    // No gold: room, but not a single tree.
    std::vector<sim::Player> players = island.world.players();
    players[0].money = 0;
    island.world.set_players(players);
    REQUIRE(work(9, 8).has_value());
    CHECK(work(9, 8)->count == 0);
    CHECK(work(9, 8)->short_of_gold);
}

TEST_CASE("moving: a damaged building stays damaged, and leaves none of it behind") {
    Island island;
    island.found();
    REQUIRE(island.build({{kHouse, 8, 13, 0, 0}}).placed == 1);
    island.world.building_damage().push_back(sim::BuildingDamage{0, 8, 13, 7});
    REQUIRE(
        sim::execute_move(island.world, island.buildings, move_order({8, 13}, 11, 13), false, 0, &island.events).moved);
    REQUIRE(island.world.building_damage().size() == 1);
    CHECK(island.world.building_damage()[0].x == 11);
    CHECK(island.world.building_damage()[0].y == 13);
    CHECK(island.world.building_damage()[0].damage == 7);
    // Demolished, it takes its damage along: what is built there next is whole.
    REQUIRE(sim::destroy_building(island.world, island.buildings, 0, {11, 13}, &island.events));
    CHECK(island.world.building_damage().empty());
}
