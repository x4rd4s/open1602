// SPDX-License-Identifier: GPL-3.0-or-later
// A computer's attack from the sea (BT-1): at war, it picks an enemy city with a
// market or Kontor, sends an armed ship home for the soldiers beside its Kontor, plans a landing on
// a beach near the target's market and puts the troops ashore there.

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "../../engine/sim/src/ai/ai_archive.hpp"
#include "../../engine/sim/src/ai/ai_engine.hpp"
#include "../test_framework.hpp"

#include "annokit/core/byte_reader.hpp"
#include "annokit/core/byte_writer.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/sim/balance.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/world.hpp"

using namespace o1602;

namespace {

constexpr std::uint32_t kGround = 20101;
constexpr std::uint32_t kBeach = 20501;
constexpr std::uint32_t kWater = 21201;
constexpr std::uint32_t kKontor = 22101;
constexpr std::uint32_t kMarket = 20809;
constexpr std::uint32_t kHouse = 20605;
constexpr std::uint32_t kWall = 22501;
constexpr std::uint32_t kTree = 21304;
constexpr std::uint32_t kTower = 22601;
constexpr std::uint32_t kCastle = 22521;
constexpr std::uint32_t kPier = 21073;
constexpr std::uint32_t kKontorDestroyed = 22121;
constexpr std::uint32_t kCostly = 20899;
constexpr std::uint16_t kSword = 1;
constexpr std::uint16_t kShipFigure = 21;

constexpr sim::PlayerId kHuman = 0;
constexpr sim::PlayerId kComputer = 1;

/// A record of a building that makes `ware` of `raw`; `kind`: its HAUS_PRODTYP, 2 a farm, 3 a workshop.
std::string producer(int number, int kind, std::uint8_t ware, std::uint8_t raw) {
    return "  @Nummer: " + std::to_string(number) + "\n  Id: " + std::to_string(21600 + number) +
           "\n  Kind: 14\n  Gfx: 180\n  Size: 2, 2\n  Objekt: HAUS_PRODTYP\n    Kind: " + std::to_string(kind) +
           "\n    Ware: " + std::to_string(ware) + "\n    Rohstoff: " + std::to_string(raw) +
           "\n    Rohmenge: 1\n    Prodmenge: 1\n    Interval: 20\n    Radius: 3\n  EndObj\n";
}

/// `food`: the global Nahrung (what an inhabitant eats), none without; `woodcutter`: one to order. With
/// `kontor_cost` a Kontor takes wood and tools, and a razed one still trades, as in the game data.
assets::BuildingTable make_buildings(const std::string& food = "", bool kontor_cost = false, bool woodcutter = false,
                                     bool vineyard = false) {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}, {"BGRUPPE", 5}};
    const auto doc = assets::cod::parse(
        (food.empty() ? std::string() : "Nahrung: " + food + "\n") +
            "Objekt: BGRUPPE\n  Nummer: 0\n  Prozent: 0\n  Maxwohn: 8\n  Steuer: 1.4\nEndObj\n"
            "Objekt: HAUS\n"
            "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n  Wegspeed: 145, 120, 170, 100\n"
            "  @Nummer: +1\n  Id: 21201\n  Kind: 19\n  Gfx: 1\n  Size: 1, 1\n"
            "  @Nummer: +1\n  Id: 20501\n  Kind: 23\n  Gfx: 2\n  Size: 1, 1\n  Wegspeed: 145, 120, 170, 100\n"
            "  @Nummer: +1\n  Id: 22101\n  Kind: 35\n  Gfx: 30\n  Size: 2, 3\n  Maxenergy: 20\n  NoShotFlg: 1\n"
            "  KreuzBase: 15\n  Ausbauflg: 1\n  Ruinenr: 255\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Radius: 14\n  EndObj\n" +
            (kontor_cost ? "  Objekt: HAUS_BAUKOST\n    Werkzeug: 3\n    Holz: 6\n  EndObj\n" : "") +
            "  @Nummer: +1\n  Id: 20809\n  Kind: 14\n  Gfx: 40\n  Size: 4, 3\n  Maxenergy: 20\n  NoShotFlg: 1\n"
            "  Ruinenr: 255\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 16\n  EndObj\n"
            "  @Nummer: +1\n  Id: 20605\n  Kind: 14\n  Gfx: 190\n  Size: 2, 2\n  Maxenergy: 20\n  NoShotFlg: 1\n"
            "  Ruinenr: 255\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 0\n    Radius: 6\n  EndObj\n"
            "  @Nummer: +1\n  Id: 22501\n  Kind: 4\n  Gfx: 60\n  Size: 1, 1\n  Maxenergy: 6\n  NoShotFlg: 1\n"
            "  Ruinenr: 255\n"
            "  @Nummer: +1\n  Id: 21304\n  Kind: 10\n  Gfx: 70\n  Size: 1, 1\n  Maxenergy: 4\n  NoShotFlg: 1\n"
            "  @Nummer: +1\n  Id: 22601\n  Kind: 6\n  Gfx: 80\n  Size: 1, 1\n  Maxenergy: 55\n  NoShotFlg: 1\n"
            "  Ruinenr: 255\n"  // a stone tower
            "  Objekt: HAUS_BAUKOST\n    Money: 300\n  EndObj\n"
            "  @Nummer: +1\n  Id: 22521\n  Kind: 14\n  Gfx: 92\n  Size: 3, 3\n  Maxenergy: 20\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 15\n    Maxware: 3\n    Prodmenge: 2\n  EndObj\n"
            "  @Nummer: +1\n  Id: 21073\n  Kind: 30\n  Gfx: 120\n  Size: 1, 1\n  Wegspeed: 145, 120, 170, 100\n"
            "  @Nummer: +1\n  Id: 22121\n  Kind: 35\n  Gfx: 130\n  Size: 2, 3\n  Destroyflg: 1\n  NoShotFlg: 1\n"
            "  KreuzBase: 15\n" +
            (kontor_cost ? "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Maxlager: 20\n    Maxware: 1, 3\n    Radius: 14\n"
                           "  EndObj\n"
                         : "") +
            "  @Nummer: +1\n  Id: 20305\n  Kind: 6\n  Gfx: 140\n  Size: 1, 1\n  Maxenergy: 55\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 16\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Kanon: 2\n    Money: 300\n  EndObj\n"
            "  @Nummer: +1\n  Id: 20102\n  Kind: 11\n  Gfx: 141\n  Size: 1, 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 52\n  EndObj\n"
            "  @Nummer: +1\n  Id: 20899\n  Kind: 14\n  Gfx: 142\n  Size: 1, 1\n"  // costs 70 a minute
            "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 1\n    Kosten: 70, 70\n  EndObj\n" +
            (woodcutter ? "  @Nummer: +1\n  Id: 22001\n  Kind: 14\n  Gfx: 143\n  Size: 2, 2\n"
                          "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 23\n    Rohstoff: 53\n    Rohmenge: 1\n"
                          "    Prodmenge: 1\n    Radius: 3\n  EndObj\n"
                          "  Objekt: HAUS_BAUKOST\n    Money: 50\n  EndObj\n"
                        : "") +
            "  @Nummer: 90\n  Id: 20820\n  Kind: 14\n  Gfx: 160\n  Size: 4, 4\n"  // a large shipyard
            "  Objekt: HAUS_PRODTYP\n    Kind: 14\n    Radius: 3\n  EndObj\n"
            "  @Nummer: +1\n  Id: 20821\n  Kind: 14\n  Gfx: 176\n  Size: 2, 2\n  Maxenergy: 20\n  NoShotFlg: 1\n"
            "  Ruinenr: 255\n"  // a school
            "  Objekt: HAUS_PRODTYP\n    Kind: 23\n    Radius: 3\n  EndObj\n" +
            (vineyard ? "  @Nummer: +1\n  Id: 21517\n  Kind: 14\n  Gfx: 144\n  Size: 2, 2\n"
                        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 18\n    Rohstoff: 50\n    Rohmenge: 1\n"
                        "    Prodmenge: 1\n    Interval: 20\n    Radius: 3\n    Kosten: 35, 35\n  EndObj\n"
                        "  Objekt: HAUS_BAUKOST\n    Money: 300\n  EndObj\n"
                      : "") +
            // What each crop is for (ai_crops.hpp): spices, tobacco goods and alcohol.
            producer(110, 2, sim::ware::kSpices, sim::ware::kSpiceField) +
            producer(111, 2, sim::ware::kTobacco, sim::ware::kTobaccoField) +
            producer(112, 3, sim::ware::kTobaccoGoods, sim::ware::kTobacco) +
            producer(113, 2, sim::ware::kAlcohol, sim::ware::kWineField) + "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// With `guns` the ship fires (a range and a reload time), as a warship in the game data; with
/// `tower` a tower's figure (KANONTURM, 38) of that Hitpoint; with `slow` a second ship of the
/// same kind (22) that sails at a 25th of its speed; `upkeep` what a soldier (kind 1) costs a minute; with
/// `warship` the small warship (25) a yard sells for 1000.
assets::FigureTable make_figures(bool guns = false, const char* tower = nullptr, bool slow = false,
                                 const char* upkeep = "0", bool warship = false) {
    const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
    const auto doc = assets::cod::parse(
        std::string("Soldat: 1, ") + upkeep + "\n" +
            std::string("Objekt: FIGUR\n"
                        "  Nummer: 1\n  Kind: 1\n  Gfx: 0\n  Blocknr: 1\n  Speed: 260\n  Shotradius: 0.75\n"
                        "  Maxstepcnt: 1\n  Rohstoff: 11\n  Rohmenge: 3\n  Worktime: 0.8\n  Shottime: 0.6\n"
                        "  Maxenergy: 20\n  Hitpoint: 1.0\n"
                        "  Nummer: 21\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 4\n  Maxkanon: 6\n  Speed: 500\n"
                        "  Drehtime: 0.13\n  Maxenergy: 50\n  Hitpoint: 2.0\n  Preis: 1000\n  Rohstoff: 23\n"
                        "  Rohmenge: 25\n") +
            (guns ? "  Shotradius: 7\n  Shottime: 1.0\n  Worktime: 5.0\n" : "") +
            (slow ? std::string("  Nummer: 22\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 4\n  Maxkanon: 6\n"
                                "  Speed: 20\n  Drehtime: 0.13\n  Maxenergy: 50\n  Hitpoint: 2.0\n  Preis: 1000\n"
                                "  Rohstoff: 23\n  Rohmenge: 25\n") +
                        (guns ? "  Shotradius: 7\n  Shottime: 1.0\n  Worktime: 5.0\n" : "")
                  : std::string()) +
            (tower != nullptr ? std::string("  Nummer: 38\n  Gfx: 0\n  Blocknr: 3\n  Maxenergy: 55\n  Hitpoint: ") +
                                    tower + "\n  Worktime: 3.0\n  Shotradius: 7.5\n"
                              : std::string()) +
            (warship ? "  Nummer: 25\n  Gfx: 0\n  Blocknr: 4\n  Maxware: 4\n  Maxkanon: 6\n  Preis: 1000\n" : "") +
            "EndObj\n",
        types);
    auto table = assets::FigureTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// A world of 100 x 50 tiles of sea with two islands of 30 x 30: the computer's at (10, 10) with
/// its beach to the east (column 29), the human's at (60, 10) with its beach to the west (column 0).
struct Coast {
    assets::BuildingTable buildings = make_buildings();
    assets::FigureTable figures = make_figures();
    sim::World world{100, 50};

    /// `human_beach`: the column of the human's beach, -1 for none; `human_river`: a column of
    /// water across the human's island, -1 for none; `food`: what an inhabitant eats (make_buildings);
    /// `second_x`: where the second island begins (44 leaves a channel of four tiles).
    explicit Coast(std::int32_t human_beach = 0, std::int32_t human_river = -1, const std::string& food = "",
                   std::uint32_t second_x = 60, bool woodcutter = false)
        : buildings(make_buildings(food, false, woodcutter)) {
        std::vector<sim::Player> players(2);
        players[kHuman].role = sim::PlayerRole::Human;
        players[kComputer].role = sim::PlayerRole::Computer;
        players[kComputer].money = 20000;
        world.set_players(players);
        add_island(10, 10, 29);
        add_island(second_x, 10, human_beach, human_river);
    }

    void add_island(std::uint32_t at_x, std::uint32_t at_y, std::int32_t beach, std::int32_t river = -1) {
        sim::IslandMap map(30, 30);
        for (std::int32_t y = 0; y < 30; ++y) {
            for (std::int32_t x = 0; x < 30; ++x) {
                const std::uint32_t id = x == beach ? kBeach : x == river ? kWater : kGround;
                REQUIRE(map.place(*buildings.by_id(id), x, y, 0, 0).ok());
            }
        }
        map.capture_ground();
        sim::WorldIsland island{assets::IslandHeader{}, std::move(map), at_x, at_y};
        island.header.number = static_cast<std::uint8_t>(world.islands().size());
        island.header.width = 30;
        island.header.height = 30;
        REQUIRE(world.add_island(std::move(island)).ok());
    }

    /// `city_index`: the city's index on the island, -1 for the island's number.
    void build(std::uint32_t id, std::int32_t x, std::int32_t y, sim::PlayerId owner, std::uint16_t island,
               std::int32_t city_index = -1) {
        const auto city = static_cast<std::uint8_t>(city_index < 0 ? island : city_index);
        REQUIRE(world.island(island).map.place(*buildings.by_id(id), x, y, 0, 0, owner, city).ok());
        if (world.city(island, city) == nullptr) {
            sim::City c;
            c.island = island;
            c.index = city;
            c.owner = owner;
            world.add_city(c);
        }
        const auto ux = static_cast<std::uint16_t>(x);
        const auto uy = static_cast<std::uint16_t>(y);
        if (id == kHouse) {
            sim::House h;
            h.island = island;
            h.x = ux;
            h.y = uy;
            h.city = city;
            h.inhabitants64 = 4 * 64;
            world.add_house(h);
            // Houses without inhabitants are given up, and a city of three buildings is no target.
            auto& n = world.city(island, city)->inhabitants;
            n.resize(1, 0);
            n[0] += 4;
        } else {
            sim::Production p;
            p.island = island;
            p.x = ux;
            p.y = uy;
            world.set_production(p);
        }
        if (id == kKontor) {
            world.city(island, city)->warehouse_x = ux;
            world.city(island, city)->warehouse_y = uy;
        }
    }

    void add(sim::PlayerId owner, std::int32_t cx, std::int32_t cy, std::uint16_t island) {
        sim::Soldier s;
        s.place_cell(cx, cy);
        s.figure = kSword;
        s.owner = owner;
        s.island = island;
        world.add_soldier(s);
    }

    [[nodiscard]] std::size_t soldiers_on(sim::PlayerId owner, std::uint16_t island) const {
        std::size_t n = 0;
        for (const sim::Soldier& s : world.soldiers()) {
            n += s.owner == owner && s.island == island && !s.away() ? 1U : 0U;
        }
        return n;
    }
};

void run(sim::Simulation& s, std::uint32_t ms) {
    for (std::uint32_t t = 0; t < ms; t += sim::Simulation::kTickMs) {
        s.tick();
    }
}

}  // namespace

TEST_CASE("ai landing: at war, a computer ships the soldiers beside its Kontor to a beach of an enemy city") {
    Coast a;
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kMarket, 18, 14, kComputer, 0);
    a.build(kKontor, 0, 14, kHuman, 1);
    a.build(kMarket, 6, 6, kHuman, 1);
    for (std::int32_t k = 0; k < 4; ++k) {
        a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
    }
    for (std::int32_t k = 0; k < 6; ++k) {
        a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
    }
    sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
    ship.cargo.resize(4);
    ship.cannons = 4;
    a.world.add_ship(ship);
    REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
    // The enemy's island is known, as the original shows every new city's island to all players.
    a.world.island(1).discover(kComputer);
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 75'000);
    // Four went aboard (the ship's holds) and are ashore on the enemy's island, beside the beach
    // nearest its market (column 0); two stayed at home.
    CHECK(a.soldiers_on(kComputer, 0) == 2);
    REQUIRE(a.soldiers_on(kComputer, 1) == 4);
    for (const sim::Soldier& soldier : a.world.soldiers()) {
        if (soldier.owner == kComputer && soldier.island == 1) {
            CHECK(soldier.pos_x / sim::kPosUnit - 60 <= 12);
        }
    }
    REQUIRE(a.world.islands()[1].map.top(0, 14).owner == kHuman);
    run(s, 2 * 60'000);
    CHECK(a.world.islands()[1].map.top(0, 14).owner != kHuman);  // the Kontor has fallen
}

TEST_CASE("ai landing: a computer takes the smallest outpost of an enemy team, of others it leaves it be") {
    for (const bool teams : {true, false}) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        if (teams) {
            a.world.player(kHuman)->team = 1;
            a.world.player(kComputer)->team = 2;
        }
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        a.world.add_ship(ship);
        REQUIRE(teams ||
                a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        run(s, 4 * 60'000);
        CHECK((a.world.islands()[1].map.top(0, 14).owner != kHuman) == teams);
    }
}

TEST_CASE("ai landing: an improved computer attacks alone only with a ship that takes more than three") {
    // Probe p6: a ship alone sails on with more than kFewSoldiers aboard (missions(), case 5). The
    // strongest ship had three holds: it boarded three, called the attack off, and was taken again
    // seconds later, 14 times in a row. An improved computer takes the ship with room for more.
    Coast a;
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kMarket, 18, 14, kComputer, 0);
    a.build(kKontor, 0, 14, kHuman, 1);
    a.build(kMarket, 6, 6, kHuman, 1);
    for (std::int32_t k = 0; k < 4; ++k) {
        a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
    }
    for (std::int32_t k = 0; k < 6; ++k) {
        a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
    }
    // The stronger ship has a hold of goods: room for three.
    for (const auto& [y, goods, cannons] : {std::tuple{15, true, 6}, std::tuple{20, false, 4}}) {
        sim::Ship ship = sim::make_ship("Ship", 41, static_cast<std::uint32_t>(y), kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        if (goods) {
            ship.cargo[3].ware = 1;
            ship.cargo[3].amount = 32;
        }
        ship.cannons = static_cast<std::uint8_t>(cannons);
        a.world.add_ship(ship);
    }
    REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
    a.world.island(1).discover(kComputer);
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 75'000);
    CHECK(a.soldiers_on(kComputer, 1) == 4);  // the party of the ship with room for four
}

TEST_CASE("ai landing: an improved computer lands nobody on an island it has not discovered, the original's does") {
    const auto landed = [](bool original) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        a.world.add_ship(ship);
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        sim::Rules rules;
        rules.bugs.classic_ai = original;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        run(s, 75'000);
        return a.soldiers_on(kComputer, 1);
    };
    CHECK(landed(true) > 0);
    CHECK(landed(false) == 0);
}

TEST_CASE("ai landing: an improved computer shoots a gap into a coast walled all along and lands through it") {
    Coast a;
    a.figures = make_figures(true);
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kMarket, 18, 14, kComputer, 0);
    a.build(kKontor, 0, 14, kHuman, 1);
    a.build(kMarket, 6, 6, kHuman, 1);
    for (std::int32_t k = 0; k < 4; ++k) {
        a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
    }
    // The human's whole beach (column 0) is walled, but for the Kontor's.
    sim::IslandMap& map = a.world.island(1).map;
    for (std::int32_t y = 0; y < 30; ++y) {
        if (y < 14 || y > 16) {
            REQUIRE(map.place(*a.buildings.by_id(kWall), 0, y, 0, 0, kHuman, 1).ok());
        }
    }
    const auto walls = [&] {
        std::uint32_t n = 0;
        for (std::uint32_t y = 0; y < 30; ++y) {
            const sim::MapCell& c = a.world.islands()[1].map.top(0, y);
            n +=
                !c.empty() && a.buildings.by_sprite(c.sprite) != nullptr && a.buildings.by_sprite(c.sprite)->id == kWall
                    ? 1U
                    : 0U;
        }
        return n;
    };
    REQUIRE(walls() == 27);
    for (std::int32_t k = 0; k < 6; ++k) {
        a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
    }
    // The troop ship, and a warship lying idle.
    for (const auto& [x, y] : {std::pair{41, 15}, std::pair{42, 20}}) {
        sim::Ship ship = sim::make_ship("Ship", static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y),
                                        kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        a.world.add_ship(ship);
    }
    REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
    a.world.island(1).discover(kComputer);
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 1'000);
    const std::uint32_t standing = walls();  // those outside the city's land have fallen to ruins
    REQUIRE(standing > 20);
    for (std::uint32_t t = 0; t < 8 * 60 && a.soldiers_on(kComputer, 1) == 0; ++t) {
        run(s, 1'000);
    }
    CHECK(walls() < standing);  // a gap
    CHECK(a.soldiers_on(kComputer, 1) > 0);
}

TEST_CASE("ai landing: an improved computer shoots trees behind the beach open to land") {
    // A ring of forest behind the human's beach, wider than the unload range: the beach is free, but
    // the soldiers find no cell to stand on. A ship fells the trees nearest to the beach.
    Coast a;
    a.figures = make_figures(true);
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kMarket, 18, 14, kComputer, 0);
    a.build(kKontor, 0, 14, kHuman, 1);
    a.build(kMarket, 14, 6, kHuman, 1);
    for (std::int32_t k = 0; k < 4; ++k) {
        a.build(kHouse, 14 + 3 * k, 20, kHuman, 1);
    }
    sim::IslandMap& map = a.world.island(1).map;
    const auto is_tree = [&](std::uint32_t x, std::uint32_t y) {
        const sim::MapCell& c = a.world.islands()[1].map.top(x, y);
        return !c.empty() && a.buildings.by_sprite(c.sprite) != nullptr && a.buildings.by_sprite(c.sprite)->id == kTree;
    };
    for (std::int32_t y = 0; y < 30; ++y) {
        for (std::int32_t x = 1; x <= 10; ++x) {
            if (map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).empty() ||
                is_tree(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)) ||
                a.buildings.by_sprite(map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).sprite)
                        ->id == kGround) {
                REQUIRE(map.place(*a.buildings.by_id(kTree), x, y, 0, 0, kHuman, 1).ok());
            }
        }
    }
    const auto trees = [&] {
        std::uint32_t n = 0;
        for (std::uint32_t y = 0; y < 30; ++y) {
            for (std::uint32_t x = 1; x <= 10; ++x) {
                n += is_tree(x, y) ? 1U : 0U;
            }
        }
        return n;
    };
    const std::uint32_t planted = trees();
    REQUIRE(planted > 250);
    for (std::int32_t k = 0; k < 6; ++k) {
        a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
    }
    for (const auto& [x, y] : {std::pair{41, 15}, std::pair{42, 20}}) {
        sim::Ship ship = sim::make_ship("Ship", static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y),
                                        kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        a.world.add_ship(ship);
    }
    REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
    a.world.island(1).discover(kComputer);
    sim::Simulation s(a.world, a.buildings, a.figures);
    for (std::uint32_t t = 0; t < 8 * 60 && a.soldiers_on(kComputer, 1) == 0; ++t) {
        run(s, 1'000);
    }
    CHECK(trees() < planted);  // felled
    CHECK(a.soldiers_on(kComputer, 1) > 0);
}

TEST_CASE("ai landing: an improved computer has a warship shell the tower over the beach before it lands") {
    // Step 3b: the beach and the way inland lie within reach of the human's towers. With a warship
    // lying idle, it shells them while the troops wait aboard, when the towers' value is more than
    // the ship they would sink; with none the troop ship does. Under towers no ship can wreck the
    // computer lands only a party big enough to storm them.
    const std::vector<std::pair<std::int32_t, std::int32_t>> on_beach = {{2, 5}, {2, 22}};
    const auto play = [](bool warship, const char* tower_hit, std::uint32_t& towers_at_landing, bool& warship_whole,
                         const std::vector<std::pair<std::int32_t, std::int32_t>>& spots, std::int32_t party = 6,
                         std::uint32_t* landed = nullptr, bool slow = false, std::uint32_t aboard = 0,
                         std::uint8_t units_per_hold = 1) {
        Coast a;
        a.figures = make_figures(true, tower_hit, slow);
        a.figures.get(kShipFigure)->ship.units_per_hold = units_per_hold;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        for (const auto& [x, y] : spots) {
            REQUIRE(a.world.island(1).map.place(*a.buildings.by_id(kTower), x, y, 0, 0, kHuman, 1).ok());
            sim::Tower tw;
            tw.island = 1;
            tw.x = static_cast<std::uint16_t>(x);
            tw.y = static_cast<std::uint16_t>(y);
            tw.owner = kHuman;
            tw.figure = 38;  // KANONTURM
            a.world.towers().push_back(tw);
        }
        const auto towers = [&] {
            std::uint32_t n = 0;
            for (const auto& [x, y] : spots) {
                const sim::MapCell& c =
                    a.world.islands()[1].map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
                n += !c.empty() && a.buildings.by_sprite(c.sprite) != nullptr &&
                             a.buildings.by_sprite(c.sprite)->id == kTower
                         ? 1U
                         : 0U;
            }
            return n;
        };
        for (std::int32_t k = 0; k < party; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        std::vector<std::pair<int, int>> at{{41, 15}};
        if (warship) {
            at.emplace_back(42, 20);
        }
        for (const auto& [x, y] : at) {
            sim::Ship ship = sim::make_ship("Ship", static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y),
                                            slow && y == 20 ? 22U : kShipFigure, kComputer, 2);
            ship.cargo.resize(4);
            ship.cannons = 4;
            if (y == 15) {
                for (std::uint32_t k = 0; k < aboard; ++k) {
                    ship.cargo[k].ware = assets::unit_ware(kSword);  // back from a called-off landing
                    ship.cargo[k].amount = sim::kHoldCapacity;
                }
            }
            a.world.add_ship(ship);
        }
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        REQUIRE(towers() == spots.size());
        for (std::uint32_t t = 0; t < 12 * 60 && a.soldiers_on(kComputer, 1) == 0 && a.world.ship(1) != nullptr; ++t) {
            run(s, 1'000);
        }
        towers_at_landing = towers();
        const bool on = a.soldiers_on(kComputer, 1) > 0;
        if (landed != nullptr) {
            // The convoy's ships land one after the other.
            *landed = 0;
            for (std::uint32_t t = 0; t < 60; ++t) {
                *landed = std::max(*landed, static_cast<std::uint32_t>(a.soldiers_on(kComputer, 1)));
                run(s, 1'000);
            }
        }
        const sim::Ship* w = a.world.ship(2);
        warship_whole = w != nullptr && (w->health == 0 || w->health == 50 * 32);  // Maxenergy 50, 1/32
        return on;
    };
    std::uint32_t towers = 0;
    bool whole = false;
    CHECK(play(true, "1.0", towers, whole, on_beach));
    CHECK(towers < 2);  // shelled first
    CHECK(play(false, "1.0", towers, whole, on_beach));
    CHECK(towers < 2);  // no warship free: the troop ship shells them itself
    // Towers whose fire would drive the ships off before they fall: no ship goes in under them,
    // and the troops do not land under them either.
    CHECK(!play(true, "40.0", towers, whole, on_beach));
    CHECK(towers == 2);
    CHECK(whole);
    // A tower inland over the way to the market, beyond the ships' range from any water: no ship
    // sails up to it. A party big enough to wreck it on land lands under it and storms it.
    CHECK(play(true, "1.0", towers, whole, {{10, 10}}));
    CHECK(towers == 1);
    CHECK(whole);
    // One too strong for the soldiers a ship takes: no party lands under it.
    CHECK(!play(true, "40.0", towers, whole, {{10, 10}}));
    CHECK(towers == 1);
    CHECK(whole);
    // One that the soldiers of one ship (4 holds) are too few for, but those of two are enough:
    // both ships take soldiers from home and land them together. Twelve soldiers: a third
    // stays at home, four alone are too few, but the convoy's eight are enough, and the ships take
    // them on board without calling each other's over.
    std::uint32_t landed = 0;
    CHECK(play(true, "3.0", towers, whole, {{10, 10}}, 12, &landed));
    CHECK(landed == 8);
    CHECK(!play(true, "3.0", towers, whole, {{10, 10}}, 4));
    // The second ship of the convoy sails slowly: the first, off the beach long before it, lands
    // no party too small alone, and the convoy turns home.
    CHECK(!play(true, "3.0", towers, whole, {{10, 10}}, 12, &landed, true));
    CHECK(landed == 0);
    // With two soldiers to a hold (Rules::warship_troops) the first ship takes all eight alone.
    CHECK(play(true, "3.0", towers, whole, {{10, 10}}, 12, &landed, true, 0, 2));
    CHECK(landed == 8);
    // Four soldiers still aboard the first ship and eight at home, too few alone: the convoy counts
    // both (trace trS: soldiers aboard were left out of the party).
    CHECK(play(true, "3.0", towers, whole, {{10, 10}}, 8, &landed, false, 4));
    CHECK(landed == 8);
}

TEST_CASE("ai landing: a convoy takes an empty armed supply ship off its route, after the other ships") {
    // Trace trV: in 32 of 50 skips the landing ships were short of holds, while armed supply ships
    // lay empty between two loads. A player takes such a ship off its route; one with goods aboard
    // keeps them for the city.
    Coast a;
    a.figures = make_figures(true);
    a.build(kKontor, 28, 14, kComputer, 0);
    for (const auto& [x, y] : std::vector<std::pair<int, int>>{{41, 15}, {42, 20}, {43, 25}, {44, 30}}) {
        sim::Ship ship = sim::make_ship("Ship", static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y),
                                        kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        if (y == 25) {
            ship.cargo[0].ware = 1;  // goods for the city
            ship.cargo[0].amount = 32;
        }
        a.world.add_ship(ship);
    }
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    const auto& ships = a.world.ships();
    for (std::size_t k = 0; k < ships.size(); ++k) {
        sim::ai::ShipNote n;
        n.id = ships[k].id;
        n.supply = k == 0 || k == 2;  // the first: empty on its route; the third: with goods
        n.mission = k == 3 ? 1 : 0;   // the fourth: fetching troops
        p.ships.push_back(n);
    }
    const std::vector<std::uint32_t> want{ships[1].id, ships[0].id};
    CHECK(engine.landing_ship_ids(p) == want);
    // Its run brings tools the city lacks (supply_urgency, as the supply logic weighs it): it stays
    // on its route, so that the city's supply does not stop for the attack.
    sim::Ship* first = a.world.ship(ships[0].id);
    REQUIRE(first != nullptr);
    first->route.stops[0].target = sim::Target::city_of(0, 0);
    first->route.stops[0].entries[0] = sim::RouteEntry{a.buildings.materials().tools, true, 50 * 32};
    REQUIRE(a.world.city(0, 0)->stock(a.buildings.materials().tools) == 0);
    const std::vector<std::uint32_t> armed{ships[1].id};
    CHECK(engine.landing_ship_ids(p) == armed);
    // Against an enemy team the unarmed sail along, but none without an armed one.
    for (sim::Ship& o : a.world.ships()) {
        o.cargo[0] = {};
    }
    a.world.ship(ships[2].id)->cannons = 0;
    CHECK(engine.landing_ship_ids(p) == armed);
    a.world.player(kHuman)->team = 1;
    a.world.player(kComputer)->team = 2;
    p.strategy.stances.resize(a.world.players().size());
    p.strategy.stances[kHuman] = sim::ai::stance::kPressure;
    const std::vector<std::uint32_t> convoy{ships[1].id, ships[2].id};
    CHECK(engine.landing_ship_ids(p) == convoy);
    a.world.ship(ships[1].id)->cannons = 0;
    CHECK(engine.landing_ship_ids(p).empty());
}

TEST_CASE("ai landing: a troop ship waits for the soldiers still walking aboard") {
    // Probe p5: a ship moved to water its soldiers can reach (move_to_board) lies beyond the
    // Kontor's reach of 8 tiles; with no soldier left near the Kontor it judged the three aboard
    // too few and called the attack off while the rest walked to it, ten times in a row. An improved
    // computer waits for them, up to its tries; the original decides at once.
    for (const bool classic : {false, true}) {
        Coast a;
        a.figures = make_figures(true);
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        for (std::size_t k = 0; k < 3; ++k) {
            ship.cargo[k].ware = assets::unit_ware(kSword);
            ship.cargo[k].amount = sim::kHoldCapacity;
        }
        ship.order = sim::Target::position(41, 15);
        a.world.add_ship(ship);
        const std::uint32_t id = a.world.ships().back().id;
        a.add(kComputer, 2 * (10 + 8), 2 * (10 + 18), 0);  // 20 tiles from the Kontor
        a.world.soldiers().back().target = sim::Target::other_ship(id);
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        sim::ai::ShipNote n;
        n.id = id;
        n.mission = 5;
        n.counter = 10;
        n.param = (1U << 8) | 1U;  // city 1 on island 1
        p.ships.push_back(n);
        engine.run_missions(p);
        CHECK((p.ships.front().mission == 5) == !classic);
    }
}

TEST_CASE("ai landing: an attack weighs the shelling with the warships free for it") {
    // Gate f24: attack_ok weighed the shelling with every armed ship, those on supply runs too, and
    // shell_towers then had only the free ones: "the warships would turn away first", the landing
    // called off, and the same city attacked again 30 s later, 14 times. The fleet is now the one
    // shell_towers will have: the free warships without the troop ship, or the troop ship alone.
    Coast a;
    a.figures = make_figures(true);
    a.build(kKontor, 28, 14, kComputer, 0);
    for (const auto& [x, y] : std::vector<std::pair<int, int>>{{41, 15}, {42, 20}, {43, 25}}) {
        sim::Ship ship = sim::make_ship("Ship", static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y),
                                        kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = static_cast<std::uint8_t>(y == 15 ? 6 : 4);  // the first the strongest
        a.world.add_ship(ship);
    }
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    const auto& ships = a.world.ships();
    for (std::size_t k = 0; k < ships.size(); ++k) {
        sim::ai::ShipNote n;
        n.id = ships[k].id;
        n.supply = k == 2;  // the third on a supply run, with goods aboard
        p.ships.push_back(n);
    }
    a.world.ship(ships[2].id)->cargo[0] = sim::CargoSlot{1, 32, 0, 0};
    const auto ids = [&] {
        std::vector<std::uint32_t> out;
        for (const sim::Ship* o : engine.attack_fleet(p)) {
            out.push_back(o->id);
        }
        return out;
    };
    // The strongest takes the troops; the second shells; the supply ship stays on its run.
    const std::vector<std::uint32_t> second{ships[1].id};
    CHECK(ids() == second);
    // With the second on a mission, the troop ship shells alone.
    p.ships[1].mission = 1;
    const std::vector<std::uint32_t> alone{ships[0].id};
    CHECK(ids() == alone);
}

TEST_CASE("ai landing: a fleet shells the towers of a coast one after the other") {
    // Counted as if every tower fired until the last had fallen, the fleets refused the cities with
    // many towers, though most of those stand out of each other's reach.
    const auto refused = [](const std::vector<std::pair<std::uint16_t, std::uint16_t>>& at, std::int32_t wall_from = 0,
                            std::int32_t wall_to = 0) {
        Coast a;
        a.figures = make_figures(true, "0.5");
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        for (const auto& [x, y] : at) {
            REQUIRE(a.world.island(1).map.place(*a.buildings.by_id(kTower), x, y, 0, 0, kHuman, 1).ok());
            sim::Tower tw;
            tw.island = 1;
            tw.x = x;
            tw.y = y;
            tw.owner = kHuman;
            tw.figure = 38;  // KANONTURM
            a.world.towers().push_back(tw);
        }
        for (std::int32_t y = wall_from; y < wall_to; ++y) {
            REQUIRE(a.world.island(1).map.place(*a.buildings.by_id(kWall), 1, y, 0, 0, kHuman, 1).ok());
        }
        for (std::uint32_t k = 0; k < 2; ++k) {
            sim::Ship ship = sim::make_ship("Ship", 41, 15 + 5 * k, kShipFigure, kComputer, 2);
            ship.cannons = 4;
            a.world.add_ship(ship);
        }
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        for (const sim::Ship& o : a.world.ships()) {
            sim::ai::ShipNote n;
            n.id = o.id;
            p.ships.push_back(n);
        }
        return !engine.fleet_wrecks_towers_for(p, *a.world.city(1, 1));
    };
    CHECK(!refused({{2, 5}}));
    CHECK(!refused({{2, 5}, {2, 22}}));  // apart
    CHECK(refused({{2, 5}, {2, 7}}));    // side by side
    // No ship shoots over a wall: past its end, or not at all.
    CHECK(!refused({{2, 22}}, 22, 30));
    CHECK(refused({{2, 22}}, 18, 30));
}

TEST_CASE("ai landing: an improved computer starts no attack its landing would end at once") {
    // plan_landing ends a landing with 8 of the computer's soldiers on the island on the easiest
    // level (kLandingMost); the original's attack_ok starts one up to 10. An improved computer's
    // attack_ok holds to the 8, so that no ship sails only to turn home.
    for (const bool classic : {false, true}) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        for (std::int32_t k = 0; k < 8; ++k) {
            a.add(kComputer, 2 * (60 + 20) + k, 2 * (10 + 25), 1);  // already on the enemy's island
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        a.world.add_ship(ship);
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        auto settings = a.world.game_settings();
        settings.difficulty = 0;
        a.world.set_game_settings(settings);
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        sim::ai::ShipNote n;
        n.id = a.world.ships().back().id;
        p.ships.push_back(n);
        CHECK(engine.attack_ok_for(p, *a.world.city(1, 1)) == classic);
        // On the next level more follow the eight.
        settings.difficulty = 1;
        a.world.set_game_settings(settings);
        CHECK(engine.attack_ok_for(p, *a.world.city(1, 1)));
    }
}

TEST_CASE("ai landing: an improved computer brings as many ships as the city's guards take, together (issue 1210)") {
    // Against four swordsmen six go, half as many again: two ships of four holds, where one landed
    // four beside them before. A third of the nine at home stay. Against twelve it starts nothing.
    // Those at posts away from the Kontor are called to the port for it.
    for (const auto& [guards, posted] : {std::pair{4, 0}, std::pair{4, 7}, std::pair{12, 0}}) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        for (std::int32_t k = 0; k < 9; ++k) {
            a.add(kComputer, 2 * (10 + (k < posted ? 10 : 23)) + k % 6, 2 * (10 + 18) + k / 6, 0);
            if (k < posted) {
                sim::Soldier& u = a.world.soldiers().back();
                u.target = sim::Target::spot(static_cast<std::uint32_t>(u.pos_x / sim::kPosUnit),
                                             static_cast<std::uint32_t>(u.pos_y / sim::kPosUnit));
            }
        }
        for (std::int32_t k = 0; k < guards; ++k) {
            a.add(kHuman, 2 * (60 + 24) + k % 6, 2 * (10 + 25) + k / 6, 1);
        }
        for (const std::uint32_t y : {15U, 18U}) {
            sim::Ship ship = sim::make_ship("Ship", 41, y, kShipFigure, kComputer, 2);
            ship.cargo.resize(4);
            ship.cannons = 4;
            a.world.add_ship(ship);
        }
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        std::size_t most = 0;  // the first to set foot on the island, all in one step
        std::size_t least_home = 9;
        for (std::uint32_t t = 0; t < 4 * 60'000 && most == 0; t += sim::Simulation::kTickMs) {
            s.tick();
            most = a.soldiers_on(kComputer, 1);
            least_home = std::min(least_home, a.soldiers_on(kComputer, 0));
        }
        if (guards == 4) {
            CHECK(most == 6);
            CHECK(least_home == 3);
        } else {
            CHECK(most == 0);
            CHECK(least_home == 9);
        }
    }
}

TEST_CASE("ai landing: an attack sails from the island with the most soldiers (issue 1210)") {
    // Its castle stood on another island than its home: 40 soldiers waited there while five went.
    Coast a;
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kKontor, 0, 14, kComputer, 1);
    const auto port = [&](std::int32_t here, std::int32_t there) {
        a.world.soldiers().clear();
        for (std::int32_t k = 0; k < here; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        for (std::int32_t k = 0; k < there; ++k) {
            a.add(kComputer, 2 * (60 + 5) + k, 2 * (10 + 18), 1);
        }
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        return engine.attack_port_for(p)->island;
    };
    CHECK(port(5, 9) == 1);
    CHECK(port(5, 5) == 0);  // as many: home
}

TEST_CASE("ai landing: soldiers no way leads from to the Kontor are no party for an attack") {
    // They were counted for each attack and never came: the ships left empty, again and again.
    for (const bool river : {false, true}) {
        Coast a(0, river ? 10 : -1);
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kComputer, 1);
        for (std::int32_t k = 0; k < 5; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        for (std::int32_t k = 0; k < 9; ++k) {
            a.add(kComputer, 2 * (60 + 20) + k, 2 * (10 + 18), 1);
        }
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        CHECK(engine.attack_port_for(p)->island == (river ? 0 : 1));
    }
}

TEST_CASE("ai landing: a third of the soldiers stay at home as long as four go (issue 1210)") {
    using sim::ai::Engine;
    CHECK(Engine::attack_keeps(0) == 0);
    CHECK(Engine::attack_keeps(4) == 0);
    CHECK(Engine::attack_keeps(5) == 1);
    CHECK(Engine::attack_keeps(12) == 4);
}

TEST_CASE("ai landing: against a weak enemy team no more stay at home than it has soldiers") {
    for (const auto& [enemies, press, stay] :
         {std::tuple{6, true, 6U}, std::tuple{1, true, 4U}, std::tuple{12, true, 8U}, std::tuple{1, false, 8U}}) {
        Coast a;
        a.world.player(kHuman)->team = 1;
        a.world.player(kComputer)->team = 2;
        for (std::int32_t k = 0; k < enemies; ++k) {
            a.add(kHuman, 2 * (60 + 20) + k, 2 * (10 + 20), 1);
        }
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.strategy.stances.assign(2, 0);
        if (press) {
            p.strategy.stances[kHuman] = sim::ai::stance::kPressure;
        }
        CHECK(engine.attack_keeps(p, 24) == stay);
    }
}

TEST_CASE("ai landing: an improved computer arms against an enemy team's guards however many it takes") {
    // More than one landing's soldiers: it passed the enemy's last city over for hours, its gold unspent.
    for (const bool teams : {false, true}) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        for (std::int32_t k = 0; k < 30; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k % 6, 2 * (10 + 18) + k / 6, 0);
            a.add(kHuman, 2 * (60 + 24) + k % 6, 2 * (10 + 25) + k / 6, 1);
        }
        for (std::uint32_t k = 0; k < 20; ++k) {
            sim::Ship ship = sim::make_ship("Ship", 41, 5 + 2 * k, kShipFigure, kComputer, 2);
            ship.cargo.resize(4);
            ship.cannons = 4;
            a.world.add_ship(ship);
        }
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.player(kHuman)->team = teams ? 1 : 0;
        a.world.player(kComputer)->team = teams ? 2 : 0;
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.strategy.war_target = kHuman;
        for (const sim::Ship& ship : a.world.ships()) {
            sim::ai::ShipNote n;
            n.id = ship.id;
            p.ships.push_back(n);
        }
        CHECK(!engine.attack_ok_for(p, *a.world.city(1, 1)));
        CHECK((p.strategy.war_party != 0) == teams);
    }
}

TEST_CASE("ai landing: an improved computer at war wants the ships its soldiers lack (issue 1210)") {
    // 24 soldiers at home: 16 may go at the hardest level, a ship of four holds carries four of them.
    Coast a;
    a.figures = make_figures(false, nullptr, false, "0", true);
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kMarket, 18, 14, kComputer, 0);
    for (std::int32_t k = 0; k < 24; ++k) {
        a.add(kComputer, 2 * (10 + 23) + k % 6, 2 * (10 + 18) + k / 6, 0);
    }
    sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
    ship.cargo.resize(4);
    a.world.add_ship(ship);
    const auto wanted = [&](std::uint8_t level, bool arming, std::int32_t money, bool teams = false) {
        a.world.player(kHuman)->team = teams ? 1 : 0;
        a.world.player(kComputer)->team = teams ? 2 : 0;
        auto settings = a.world.game_settings();
        settings.difficulty = level;
        a.world.set_game_settings(settings);
        a.world.player(kComputer)->money = money;
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.strategy.war_arming = arming;
        p.strategy.war_target = teams ? kHuman : sim::kNoPlayer;
        p.yard_valid = teams;
        return engine.war_ships_wanted_for(p);
    };
    CHECK(wanted(3, true, 1000) == 3);  // 16 soldiers, 4 holds
    CHECK(wanted(2, true, 1000) == 2);  // the level's most
    CHECK(wanted(1, true, 1000) == 1);
    CHECK(wanted(0, true, 1000) == 0);
    CHECK(wanted(3, false, 1000) == 0);  // at peace
    CHECK(wanted(3, true, -1) == 0);     // in debt
    // Against an enemy team as many as its gold above the war reserve (5000) buys, a ship at 1000.
    CHECK(wanted(1, false, 50'000, true) == 3);
    CHECK(wanted(1, false, 7'000, true) == 2);
    CHECK(wanted(1, false, 1'000, true) == 1);
    CHECK(wanted(0, false, 50'000, true) == 0);
}

TEST_CASE("ai landing: an improved computer leaves a city be after attacks on it that landed none") {
    // Feedback 17, K2: a ship of cavalry sailed to a city and turned home some 50 times before it
    // landed. After kAttackTries attacks without a landing (the war's three looks without progress)
    // an improved computer leaves the city be for kAttackTriesMs (45 min, as an island it left); a
    // landing against the owner, or the time, ends that. The classic computer attacks as before.
    for (const bool classic : {false, true}) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        a.world.add_ship(ship);
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        a.world.set_time_ms(1'000'000);
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        sim::ai::ShipNote n;
        n.id = a.world.ships().back().id;
        p.ships.push_back(n);
        const sim::City& t = *a.world.city(1, 1);
        REQUIRE(engine.attack_ok_for(p, t));
        const std::uint32_t key = (std::uint32_t{t.island} << 8) | t.index;
        p.strategy.attack_tries = {{key, 900'000}, {key, 950'000}};
        CHECK(engine.attack_ok_for(p, t));  // two tries: it attacks again
        p.strategy.attack_tries.emplace_back(key, 990'000);
        CHECK(engine.attack_ok_for(p, t) == classic);
        // A landing against the owner ends the wait.
        engine.forget_attack_tries_for(p, kHuman);
        CHECK(p.strategy.attack_tries.empty());
        CHECK(engine.attack_ok_for(p, t));
        // So does the time: tries older than 45 min drop.
        p.strategy.attack_tries = {{key, 900'000}, {key, 950'000}, {key, 990'000}};
        a.world.set_time_ms(950'000 + 2'700'000);
        CHECK(engine.attack_tries_for(p, t) == 1);
        CHECK(engine.attack_ok_for(p, t));
    }
}

TEST_CASE("ai landing: an improved computer starts no attack whose shelling would not pay") {
    // attack_ok asked only whether some fleet finishes the shelling; shell_towers then refused one
    // that does not pay (a ship of 1000 sunk for a tower worth 300) and, with no party enough to
    // storm it, called the landing off, and attack_ok sent the ship again. attack_ok now weighs the
    // shelling as shell_towers will, and skips the city.
    Coast a;
    a.figures = make_figures(true, "30.0");
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kMarket, 18, 14, kComputer, 0);
    a.build(kKontor, 0, 14, kHuman, 1);
    a.build(kMarket, 6, 6, kHuman, 1);
    for (std::int32_t k = 0; k < 4; ++k) {
        a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
    }
    for (const auto& [x, y] : std::vector<std::pair<int, int>>{{2, 5}, {2, 22}}) {
        REQUIRE(a.world.island(1).map.place(*a.buildings.by_id(kTower), x, y, 0, 0, kHuman, 1).ok());
        sim::Tower tw;
        tw.island = 1;
        tw.x = static_cast<std::uint16_t>(x);
        tw.y = static_cast<std::uint16_t>(y);
        tw.owner = kHuman;
        tw.figure = 38;  // KANONTURM
        a.world.towers().push_back(tw);
    }
    for (std::int32_t k = 0; k < 6; ++k) {
        a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
    }
    for (std::uint32_t k = 0; k < 7; ++k) {  // a troop ship and six warships, which finish losing one
        sim::Ship ship = sim::make_ship("Ship", 41, 15 + 5 * k, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        a.world.add_ship(ship);
    }
    REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
    a.world.island(1).discover(kComputer);
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.home_valid = true;
    p.home_island = 0;
    p.home_city = 0;
    for (const sim::Ship& ship : a.world.ships()) {
        sim::ai::ShipNote n;
        n.id = ship.id;
        p.ships.push_back(n);
    }
    CHECK(!engine.attack_ok_for(p, *a.world.city(1, 1)));
}

TEST_CASE("ai landing: a shelling that leaves a tower the party cannot storm starts no attack") {
    // Probe p8: the ships reach the tower on the coast, not the one inland. attack_ok weighed only
    // the shelling and started the attack, the ships wrecked the coast tower, and the landing was
    // called off under the inland one, which the 7 soldiers aboard were too few to storm; four
    // times for one city. The tower left by the shelling now needs a party that storms it, at the
    // start (attack_ok) as at the landing (shell_towers). A weaker tower the six storm.
    const auto play = [](const char* hit, bool aboard, bool& ok, bool& shelled, bool& called_off) {
        Coast a;
        a.figures = make_figures(true, hit);
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        for (const auto& [x, y] : std::vector<std::pair<int, int>>{{2, 5}, {10, 9}}) {  // the coast, inland
            REQUIRE(a.world.island(1).map.place(*a.buildings.by_id(kTower), x, y, 0, 0, kHuman, 1).ok());
            sim::Tower tw;
            tw.island = 1;
            tw.x = static_cast<std::uint16_t>(x);
            tw.y = static_cast<std::uint16_t>(y);
            tw.owner = kHuman;
            tw.figure = 38;  // KANONTURM
            a.world.towers().push_back(tw);
        }
        if (!aboard) {
            for (std::int32_t k = 0; k < 12; ++k) {
                a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
            }
        }
        for (std::uint32_t k = 0; k < 8; ++k) {  // a convoy of two with eight soldiers, six warships
            sim::Ship ship = sim::make_ship("Ship", 41, 15 + 4 * k, kShipFigure, kComputer, 2);
            ship.cargo.resize(4);
            ship.cannons = 4;
            for (std::size_t h = 0; aboard && k < 2 && h < 4; ++h) {
                ship.cargo[h].ware = assets::unit_ware(kSword);
                ship.cargo[h].amount = sim::kHoldCapacity;
            }
            if (aboard && k < 2) {
                ship.order = sim::Target::position(ship.x, ship.y);  // arrived at home
            }
            a.world.add_ship(ship);
        }
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        for (const sim::Ship& ship : a.world.ships()) {
            sim::ai::ShipNote n;
            n.id = ship.id;
            p.ships.push_back(n);
        }
        ok = false;
        shelled = false;
        called_off = false;
        if (!aboard) {
            ok = engine.attack_ok_for(p, *a.world.city(1, 1));
            return;
        }
        for (std::size_t k = 0; k < 2; ++k) {
            p.ships[k].mission = 6;
            p.ships[k].counter = 10;
            p.ships[k].param = (1U << 8) | 1U;  // city 1 on island 1
        }
        engine.run_missions(p);
        shelled = std::ranges::any_of(p.ships, [](const sim::ai::ShipNote& o) { return o.mission == 11; });
        called_off = p.ships.front().mission != 6;
    };
    bool ok = false;
    bool shelled = false;
    bool called_off = false;
    play("12.0", false, ok, shelled, called_off);
    CHECK(!ok);
    play("3.0", false, ok, shelled, called_off);
    CHECK(ok);
    play("12.0", true, ok, shelled, called_off);
    CHECK(!shelled);
    CHECK(called_off);
    play("3.0", true, ok, shelled, called_off);
    CHECK(shelled);
    CHECK(!called_off);
}

TEST_CASE("ai landing: a ship that comes late lands its soldiers to join those ashore") {
    // Gate f24: a convoy's slow ship reached the city after the others had stormed it; alone it was
    // too few for the towers and turned home with its 4 soldiers. With soldiers of the computer's
    // already ashore it lands them as reinforcements; with none it calls the landing off as before.
    for (const bool ashore : {true, false}) {
        Coast a;
        a.figures = make_figures(true, "30.0");
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        for (const auto& [x, y] : std::vector<std::pair<int, int>>{{2, 5}, {2, 22}}) {
            REQUIRE(a.world.island(1).map.place(*a.buildings.by_id(kTower), x, y, 0, 0, kHuman, 1).ok());
            sim::Tower tw;
            tw.island = 1;
            tw.x = static_cast<std::uint16_t>(x);
            tw.y = static_cast<std::uint16_t>(y);
            tw.owner = kHuman;
            tw.figure = 38;  // KANONTURM
            a.world.towers().push_back(tw);
        }
        if (ashore) {
            a.add(kComputer, 2 * (60 + 20), 2 * (10 + 25), 1);
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        for (std::size_t h = 0; h < 4; ++h) {
            ship.cargo[h].ware = assets::unit_ware(kSword);
            ship.cargo[h].amount = sim::kHoldCapacity;
        }
        ship.order = sim::Target::position(41, 15);  // arrived at home
        a.world.add_ship(ship);
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        sim::ai::ShipNote n;
        n.id = a.world.ships().back().id;
        n.mission = 6;
        n.counter = 10;
        n.param = (1U << 8) | 1U;  // city 1 on island 1
        p.ships.push_back(n);
        engine.run_missions(p);
        CHECK((p.ships.front().mission == sim::ai::kMissionLanding) == ashore);
    }
}

TEST_CASE("ai landing: an improved computer sends no badly damaged ship to an attack") {
    // A ship at a quarter of its health. The yard calls such a ship in even on a mission, and an
    // attack that took it straight back kept it from both (every 10 s).
    const auto landed = [](bool damaged) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        if (damaged) {
            ship.health = 50 * 32 / 4;  // Maxenergy 50, in 1/32
        }
        a.world.add_ship(ship);
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        for (std::uint32_t t = 0; t < 3 * 60 && a.soldiers_on(kComputer, 1) == 0; ++t) {
            run(s, 1'000);
        }
        return a.soldiers_on(kComputer, 1);
    };
    CHECK(landed(true) == 0);
    CHECK(landed(false) > 0);
}

TEST_CASE("ai landing: an improved computer lands only where the soldiers can walk to the target") {
    // Feedback 18, K8: the beach lay across a river from the city; the soldiers stood there for good.
    for (const bool river : {false, true}) {
        Coast a(0, river ? 10 : -1);
        a.build(kKontor, 20, 14, kHuman, 1);
        a.build(kMarket, 20, 6, kHuman, 1);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        const sim::City* city = a.world.city(1, 1);
        REQUIRE(city != nullptr);
        CHECK(engine.landing_beach(p, *city).has_value() == !river);
    }
}

TEST_CASE("ai landing: an improved computer lands soldiers on the target's island, not an islet in front") {
    // Feedback 16, K3: the soldiers land on the walkable cell nearest the ship, which lay on an
    // islet in front of the beach; there they stood for good.
    Coast a;
    a.build(kKontor, 0, 14, kHuman, 1);
    a.build(kMarket, 6, 6, kHuman, 1);
    sim::IslandMap map(2, 2);
    for (std::int32_t y = 0; y < 2; ++y) {
        for (std::int32_t x = 0; x < 2; ++x) {
            REQUIRE(map.place(*a.buildings.by_id(kGround), x, y, 0, 0).ok());
        }
    }
    map.capture_ground();
    sim::WorldIsland islet{assets::IslandHeader{}, std::move(map), 55, 20};
    islet.header.number = 2;
    islet.header.width = 2;
    islet.header.height = 2;
    REQUIRE(a.world.add_island(std::move(islet)).ok());
    sim::Ship ship = sim::make_ship("Ship", 57, 21, kShipFigure, kComputer, 2);
    a.world.add_ship(ship);
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    const sim::Ship& at = a.world.ships().back();
    CHECK(!engine.lands_on_target(p, at, kHuman));
    const auto water = engine.target_landing_water(p, at, kHuman);
    REQUIRE(water.has_value());
    CHECK(water->x > 57);  // toward the target's beach (column 60)
}

TEST_CASE("ai landing: soldiers land only where they get to the target, not on a strip of its own island") {
    // Feedback 22: the landing cell nearest the ship lay on a strip of the target's island that
    // water closed off from the city; being on the right island was enough, and there they stood.
    for (const bool cut_off : {false, true}) {
        Coast a(0, cut_off ? 2 : -1);
        a.build(kKontor, 20, 14, kHuman, 1);
        a.build(kMarket, 20, 6, kHuman, 1);
        a.world.add_ship(sim::make_ship("Ship", 58, 25, kShipFigure, kComputer, 2));
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        const sim::Ship& at = a.world.ships().back();
        CHECK(engine.lands_on_target(p, at, kHuman) == !cut_off);
        // The water from which they land does not lie off the strip (columns 60 and 61).
        const auto water = engine.target_landing_water(p, at, kHuman);
        REQUIRE(water.has_value());
        CHECK((water->x >= 62) == cut_off);
    }
}

TEST_CASE("ai landing: soldiers cut their way through trees of nobody or the enemy, not of a third player") {
    // Feedback 22: the soldiers felled the natives' trees on their way to the enemy, and felling
    // them declared war on the natives. A third player's wood closes the way like a wall of theirs.
    for (const sim::PlayerId owner : {sim::kNoPlayer, kHuman, sim::PlayerId{2}}) {
        Coast a;
        std::vector<sim::Player> players = a.world.players();
        players.resize(3);
        sim::make_neutral(players[2], sim::faction::kNatives);
        a.world.set_players(players);
        a.build(kKontor, 20, 14, kHuman, 1);
        a.build(kMarket, 20, 6, kHuman, 1);
        for (std::int32_t y = 0; y < 30; ++y) {
            // A wood across the island behind the strip of the beach (columns 0 and 1).
            REQUIRE(a.world.island(1)
                        .map
                        .place(*a.buildings.by_id(kTree), 2, y, 0, 0, owner,
                               owner == sim::kNoPlayer ? sim::MapCell::kNoCity : 1)
                        .ok());
        }
        a.world.add_ship(sim::make_ship("Ship", 58, 25, kShipFigure, kComputer, 2));
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        CHECK(engine.lands_on_target(p, a.world.ships().back(), kHuman) == (owner != 2));
    }
}

TEST_CASE("ai landing: an improved computer arms for the party its war lacks against towers, only in its own war") {
    // Feedback 16, K5: after a city of its war's target fell, the next one stood under towers that
    // no fleet of the attacker wrecked and its six soldiers at home could not storm. It passed the
    // city over, its soldiers waited at the Kontor, and its army never grew for it, until the war
    // ended for no progress. Now it arms for the soldiers lacking, in its own war only.
    const auto play = [](bool own_war, std::uint32_t& lacking, std::uint32_t& more) {
        Coast a;
        a.figures = make_figures(true, "8.0");
        a.world.player(kHuman)->role = sim::PlayerRole::Computer;  // a second computer
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        for (const auto& [x, y] : std::vector<std::pair<int, int>>{{2, 5}, {10, 9}}) {
            REQUIRE(a.world.island(1).map.place(*a.buildings.by_id(kTower), x, y, 0, 0, kHuman, 1).ok());
            sim::Tower tw;
            tw.island = 1;
            tw.x = static_cast<std::uint16_t>(x);
            tw.y = static_cast<std::uint16_t>(y);
            tw.owner = kHuman;
            tw.figure = 38;  // KANONTURM
            a.world.towers().push_back(tw);
        }
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        for (std::uint32_t k = 0; k < 8; ++k) {  // holds for 32 soldiers
            sim::Ship ship = sim::make_ship("Ship", 41, 15 + 4 * k, kShipFigure, kComputer, 2);
            ship.cargo.resize(4);
            ship.cannons = 4;
            a.world.add_ship(ship);
        }
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.strategy.war_target = own_war ? kHuman : sim::kNoPlayer;
        for (const sim::Ship& ship : a.world.ships()) {
            sim::ai::ShipNote n;
            n.id = ship.id;
            p.ships.push_back(n);
        }
        const std::uint32_t before = engine.army_target_for(p);
        CHECK(!engine.attack_ok_for(p, *a.world.city(1, 1)));
        lacking = p.strategy.war_party;
        const std::uint32_t after = engine.army_target_for(p);
        more = after > before ? after - before : 0;
        if (own_war && lacking > 0) {
            // An attack on another city of the same target keeps the party (probe p27); one on
            // the party's own city ends it.
            const std::uint32_t key = p.strategy.war_party_city;
            p.strategy.war_party_city = key + 1;
            engine.start_attack_for(p, *a.world.city(1, 1), 2);
            CHECK(p.strategy.war_party == lacking);
            p.strategy.war_party_city = key;
            for (sim::ai::ShipNote& n : p.ships) {
                n.mission = 0;
            }
            engine.start_attack_for(p, *a.world.city(1, 1), 2);
            CHECK(p.strategy.war_party == 0);
            p.strategy.war_party = static_cast<std::uint16_t>(lacking);
        }
        if (own_war) {
            // The city falls to another: it arms for it no more.
            a.world.city(1, 1)->owner = kComputer;
            CHECK(engine.army_target_for(p) == before);
        }
    };
    std::uint32_t lacking = 0;
    std::uint32_t more = 0;
    play(true, lacking, more);
    CHECK(lacking > 0);
    CHECK(more > 0);
    play(false, lacking, more);
    CHECK(lacking == 0);
    CHECK(more == 0);
}

TEST_CASE("ai landing: an improved computer shoots a gap into a wall on a coast without beach and lands through it") {
    // Feedback 16, K4 (b): the target's coast had no beach, and the wall stood on the ground along
    // the water. A breach took only walls on the beach: the ship found nothing to shoot, waited and
    // turned home. Now it shoots the wall on that coast too and lands through the gap.
    Coast a(-1);
    a.build(kMarket, 6, 6, kHuman, 1);
    for (std::int32_t k = 0; k < 4; ++k) {
        a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
    }
    sim::IslandMap& map = a.world.island(1).map;
    for (std::int32_t y = 0; y < 30; ++y) {  // the west coast walled all along
        REQUIRE(map.place(*a.buildings.by_id(kWall), 0, y, 0, 0, kHuman, 1).ok());
    }
    REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    const sim::City& t = *a.world.city(1, 1);
    CHECK(!engine.landing_beach(p, t).has_value());  // no beach at all
    const auto wall = engine.landing_beach(p, t, true);
    REQUIRE(wall.has_value());
    CHECK(wall->first == 0);  // on the west coast
    // Shot down: the gap is the landing.
    map.restore_ground(0, static_cast<std::uint32_t>(wall->second));
    const auto gap = engine.landing_beach(p, t);
    REQUIRE(gap.has_value());
    CHECK(gap->first == 0);
    CHECK(gap->second == wall->second);
}

TEST_CASE("ai war plan: an improved computer ends its war once it could not settle what it razes") {
    // Gate f36: wars started with a colony the budget accepted razed on after the budget refused
    // it; 18 wars razed and gained nothing. The test the war started with holds at each look.
    const auto war_left = [](std::int32_t money, bool classic, bool teams = false) {
        Coast a;
        a.world.player(kComputer)->money = money;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.player(kHuman)->team = teams ? 1 : 0;
        a.world.player(kComputer)->team = teams ? 2 : 0;
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.strategy.war_target = kHuman;
        p.strategy.war_check_ms = 0;        // a look is due
        p.strategy.war_measure = 1U << 30;  // the target lost much: progress
        engine.war_plan_for(p);
        return p.strategy.war_target == kHuman;
    };
    CHECK(!war_left(0, false));       // broke for a colony: the war ends
    CHECK(war_left(0, true));         // the original's computers: as before
    CHECK(war_left(0, false, true));  // an enemy team is razed, whoever settles there
}

TEST_CASE("ai war plan: tribute ends an aggressor's war in a signed peace, not a conqueror's") {
    // `computer_target`: the target is a computer that offered peace first, which the aggressor
    // signs; a human accepts the aggressor's offer.
    const auto war_left = [](std::uint8_t character, std::uint32_t tribute, bool computer_target) {
        Coast a;
        a.world.player(kHuman)->money = 20000;
        if (computer_target) {
            a.world.player(kHuman)->role = sim::PlayerRole::Computer;
        }
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        if (tribute != 0) {
            sim::DiplomacyOrder o{kHuman, kComputer, sim::DiplomacyOrder::Kind::Tribute};
            o.gold = tribute;
            REQUIRE(sim::apply_diplomacy(a.world, o));
        }
        using Order = sim::DiplomacyOrder;
        if (computer_target) {
            REQUIRE(sim::apply_diplomacy(a.world, Order{kHuman, kComputer, Order::Kind::Peace, sim::Treaty::Offered}));
        }
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.strategy.character = character;
        p.strategy.war_target = kHuman;
        p.strategy.war_check_ms = ~std::uint64_t{0};  // no look due
        engine.war_plan_for(p);
        if (p.strategy.war_target == sim::kNoPlayer && !computer_target) {
            // It offers peace; the human accepts.
            CHECK(a.world.diplomacy().relation(kComputer, kHuman).peace == sim::Treaty::Offered);
            CHECK(sim::apply_diplomacy(a.world, Order{kHuman, kComputer, Order::Kind::Peace, sim::Treaty::Signed}));
        }
        if (p.strategy.war_target == sim::kNoPlayer) {
            CHECK(a.world.diplomacy().relation(kComputer, kHuman).peace == sim::Treaty::Signed);
            CHECK(!a.world.diplomacy().hostile(kHuman, kComputer));
        }
        return p.strategy.war_target == kHuman;
    };
    namespace character = sim::ai::character;
    for (const bool computer_target : {false, true}) {
        CHECK(war_left(character::kAggressor, 0, computer_target));
        CHECK(!war_left(character::kAggressor, 10'000, computer_target));
        CHECK(war_left(character::kConqueror, 10'000, computer_target));
    }
}

TEST_CASE("ai war plan: an appeased aggressor's own offer is signed by an angry computer, waits for a human") {
    using Order = sim::DiplomacyOrder;
    for (const bool computer_target : {false, true}) {
        Coast a;
        if (computer_target) {
            a.world.player(kHuman)->role = sim::PlayerRole::Computer;
        }
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        sim::Diplomacy& d = a.world.diplomacy();
        REQUIRE(d.set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        Order tribute{kHuman, kComputer, Order::Kind::Tribute};
        tribute.gold = 10'000;
        a.world.player(kHuman)->money = 20'000;
        REQUIRE(sim::apply_diplomacy(a.world, tribute));
        d.relation(kHuman, kComputer).damage = 400;  // the target is angry with its attacker
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        state.players.resize(2);
        sim::ai::AiPlayer& aggressor = state.players[0];
        aggressor.player = kComputer;
        aggressor.home_valid = true;
        aggressor.home_island = 0;
        aggressor.home_city = 0;
        aggressor.strategy.character = sim::ai::character::kAggressor;
        aggressor.strategy.war_target = kHuman;
        aggressor.strategy.war_check_ms = ~std::uint64_t{0};
        sim::ai::AiPlayer& target = state.players[1];
        target.player = kHuman;
        target.cities = 1;
        target.strategy.character = sim::ai::character::kSettler;
        engine.war_plan_for(aggressor);
        REQUIRE(aggressor.strategy.war_target == sim::kNoPlayer);
        REQUIRE(d.relation(kComputer, kHuman).peace == sim::Treaty::Offered);
        // Pending: no attack on the target (target_scan) until it is signed.
        CHECK(engine.appeased_by(aggressor, kHuman));
        engine.war_plan_for(aggressor);
        CHECK(engine.appeased_by(aggressor, kHuman));
        if (computer_target) {
            // Angry (mood -20 or less), it would refuse another computer's offer; the appeased
            // aggressor's it signs at its next step.
            CHECK(d.mood(a.world, kHuman, kComputer, 0, a.world.time_ms()) <= -20);
            engine.diplomacy_for(target);
        } else {
            CHECK(d.relation(kComputer, kHuman).peace == sim::Treaty::Offered);  // the human decides
            REQUIRE(sim::apply_diplomacy(a.world, Order{kHuman, kComputer, Order::Kind::Peace, sim::Treaty::Signed}));
        }
        CHECK(d.relation(kComputer, kHuman).peace == sim::Treaty::Signed);
        CHECK(!d.hostile(kHuman, kComputer));
        engine.war_plan_for(aggressor);
        CHECK(aggressor.strategy.appeased.empty());
    }
}

TEST_CASE("ai war plan: an aggressor appeased by two players waits for each one's peace on its own") {
    // A human leaves the aggressor's offer open; a later war on a computer, appeased too, keeps
    // the human's appeasement, and the computer's signed peace ends only its own.
    using Order = sim::DiplomacyOrder;
    constexpr sim::PlayerId kThird = 2;
    Coast a;
    std::vector<sim::Player> players = a.world.players();
    players.emplace_back();
    players[kThird].role = sim::PlayerRole::Computer;
    a.world.set_players(players);
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kKontor, 0, 14, kHuman, 1);
    REQUIRE(a.world.island(1).map.place(*a.buildings.by_id(kKontor), 0, 24, 0, 0, kThird, 2).ok());
    sim::City third;
    third.island = 1;
    third.index = 2;
    third.owner = kThird;
    a.world.add_city(third);
    sim::Diplomacy& d = a.world.diplomacy();
    for (const sim::PlayerId b : {kHuman, kThird}) {
        REQUIRE(d.set_peace(a.world, b, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.player(b)->money = 20'000;
        Order tribute{b, kComputer, Order::Kind::Tribute};
        tribute.gold = 10'000;
        REQUIRE(sim::apply_diplomacy(a.world, tribute));
    }
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    state.players.resize(2);
    sim::ai::AiPlayer& aggressor = state.players[0];
    aggressor.player = kComputer;
    aggressor.home_valid = true;
    aggressor.home_island = 0;
    aggressor.home_city = 0;
    aggressor.strategy.character = sim::ai::character::kAggressor;
    aggressor.strategy.war_check_ms = ~std::uint64_t{0};
    sim::ai::AiPlayer& target = state.players[1];
    target.player = kThird;
    target.cities = 1;
    target.strategy.character = sim::ai::character::kSettler;
    aggressor.strategy.war_target = kHuman;
    engine.war_plan_for(aggressor);
    REQUIRE(aggressor.strategy.war_target == sim::kNoPlayer);
    CHECK(engine.appeased_by(aggressor, kHuman));
    aggressor.strategy.war_target = kThird;
    engine.war_plan_for(aggressor);
    REQUIRE(aggressor.strategy.war_target == sim::kNoPlayer);
    CHECK(engine.appeased_by(aggressor, kHuman));
    CHECK(engine.appeased_by(aggressor, kThird));
    engine.diplomacy_for(target);  // the computer signs
    REQUIRE(d.relation(kComputer, kThird).peace == sim::Treaty::Signed);
    engine.war_plan_for(aggressor);
    CHECK(engine.appeased_by(aggressor, kHuman));  // the human's offer still waits
    CHECK(!engine.appeased_by(aggressor, kThird));
}

TEST_CASE("ai settle: an aggressor's home at the main city's second stage takes a room colony on, a settler's waits") {
    // A home that earns (no costs, gold in hand), every crop it asks for grown, the second island
    // free and known, a free ship and the colony's load in store.
    const auto room = [](std::uint8_t character) -> std::string {
        Coast a;
        a.world.player(kComputer)->money = 20'000;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;  // large enough for a first colony (size class 2)
        a.world.island(1).header.template_size = 2;
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        // After the game's start, which holds a city to what its warehouse takes.
        sim::City& home = *a.world.city(0, 0);
        const auto& m = a.buildings.materials();
        for (const std::uint8_t w : {m.wood, m.tools, m.bricks, a.buildings.food_ware()}) {
            if (home.goods.size() <= w) {
                home.goods.resize(std::size_t{w} + 1, 0);
            }
            home.goods[w] = 40 * 32;
        }
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.max_stage = sim::ai::stage::kMain2;
        p.strategy.character = character;
        if (engine.room_colony_for(p)) {
            return "taken on";
        }
        const char* hold = engine.room_hold_for(p);
        return hold != nullptr ? hold : "refused";
    };
    CHECK(room(sim::ai::character::kAggressor) == "taken on");
    CHECK(room(sim::ai::character::kSettler) == "stage");  // from the citizens on
}

TEST_CASE(
    "ai settle: an aggressor's room colony ship takes no food its home needs, and keeps the load it was called for") {
    // Review round 4: the room colony's food load emptied the home's food reserve, and a later order
    // of the home city loaded the ship it had called for food with bricks.
    struct Loaded {
        std::uint32_t food = 0;    // aboard
        std::uint32_t bricks = 0;  // aboard
        std::uint32_t food_left = 0;
    };
    // `eaters`: inhabitants of the home, which grows no food; `crop_order`: a crop colony's order of
    // the home city (bricks as its load) asks before the loading.
    const auto load = [](std::uint32_t eaters, bool crop_order) {
        Coast a(0, -1, "1.3");
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        sim::Ship ship = sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 2;
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::City& home = *a.world.city(0, 0);
        const auto& m = a.buildings.materials();
        const std::uint8_t food = a.buildings.food_ware();
        for (const std::uint8_t w : {m.wood, m.tools, m.bricks, food}) {
            if (home.goods.size() <= w) {
                home.goods.resize(std::size_t{w} + 1, 0);
            }
            home.goods[w] = 40 * 32;
        }
        home.inhabitants.assign(1, eaters);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.max_stage = sim::ai::stage::kMain2;
        p.strategy.character = sim::ai::character::kAggressor;
        p.has_city = true;  // the home city's order asks
        p.island = 0;
        p.city = 0;
        REQUIRE(engine.room_colony_for(p));  // the ship is called; it is there already
        sim::Ship& called = *a.world.ship(a.world.ships().front().id);
        called.target = {};
        called.motion = {};
        if (crop_order) {
            engine.want_colony_for(p, 3, false);
        }
        engine.continue_colony_load_for(p);
        const sim::Ship& at = a.world.ships().front();
        return Loaded{at.load(food) / 32, at.load(m.bricks) / 32, home.stock(food) / 32};
    };
    const Loaded fed = load(0, false);  // eats nothing: food as the load
    CHECK(fed.food != 0);
    CHECK(fed.bricks == 0);
    CHECK(fed.food_left == 40 - fed.food);
    const Loaded hungry = load(2000, false);  // its reserve is all it has: bricks
    CHECK(hungry.food == 0);
    CHECK(hungry.bricks != 0);
    CHECK(hungry.food_left == 40);
    const Loaded asked = load(0, true);  // called for food, food it loads
    CHECK(asked.food != 0);
    CHECK(asked.bricks == 0);
}

TEST_CASE(
    "ai settle: only the aggressor's colony ship keeps its load against a later order, and turns to bricks once its "
    "food is gone") {
    // Review round 5: the load the ship was called for holds for the aggressor only, the others
    // load what the order asking now wants, as before, in either order of the asks; and the
    // aggressor's ship called for food its home can no longer spare loads bricks instead of waiting.
    struct Loaded {
        std::uint32_t food = 0;
        std::uint32_t bricks = 0;
    };
    // `room_first`: the room colony's order (food) calls the ship, the crop order (bricks) asks
    // next; else the other way round. `hungry_later`: the home starts eating before the loading.
    const auto load = [](std::uint8_t character, bool room_first, bool hungry_later) {
        Coast a(0, -1, "1.3");
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        sim::Ship ship = sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 2;
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::City& home = *a.world.city(0, 0);
        const auto& m = a.buildings.materials();
        const std::uint8_t food = a.buildings.food_ware();
        for (const std::uint8_t w : {m.wood, m.tools, m.bricks, food}) {
            if (home.goods.size() <= w) {
                home.goods.resize(std::size_t{w} + 1, 0);
            }
            home.goods[w] = 40 * 32;
        }
        home.inhabitants.assign(1, 0);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.max_stage = sim::ai::stage::kCitizens;  // the room colony's stage for every character
        p.strategy.character = character;
        p.has_city = true;  // the home city's order asks
        p.island = 0;
        p.city = 0;
        sim::Ship& called = *a.world.ship(a.world.ships().front().id);
        const auto arrive = [&] {
            called.target = {};
            called.motion = {};
        };
        REQUIRE(engine.want_colony_for(p, room_first ? 0 : 3, room_first));
        arrive();
        if (hungry_later) {
            home.inhabitants.assign(1, 2000);  // the logistics look loads before any order asks again
        } else {
            engine.want_colony_for(p, room_first ? 3 : 0, !room_first);
        }
        engine.continue_colony_load_for(p);
        return Loaded{called.load(food) / 32, called.load(m.bricks) / 32};
    };
    namespace character = sim::ai::character;
    for (const bool room_first : {true, false}) {
        const Loaded aggressor = load(character::kAggressor, room_first, false);
        const Loaded settler = load(character::kSettler, room_first, false);
        // The aggressor: what the first ask called it for, nothing else. The settler, as before:
        // what the last ask wants too.
        CHECK((aggressor.food != 0) == room_first);
        CHECK((aggressor.bricks != 0) == !room_first);
        CHECK((room_first ? settler.bricks : settler.food) != 0);
    }
    // Called for food, its home then eats it all: bricks instead.
    const Loaded turned = load(character::kAggressor, true, true);
    CHECK(turned.food == 0);
    CHECK(turned.bricks != 0);
}

TEST_CASE("ai settle: an improved computer's colony asked for bricks takes food when its home is short of bricks") {
    // #959: the home city held wood, tools and food but never a full load of bricks; the ship was
    // kept for the colony and released again for hours, and never called home to load.
    struct Asked {
        bool called = false;
        std::uint32_t food = 0;    // aboard
        std::uint32_t bricks = 0;  // aboard
    };
    const auto ask = [](std::uint8_t character, std::uint32_t food_tons) {
        Coast a(0, -1, "1.3");
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        sim::Ship ship = sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 2;
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::City& home = *a.world.city(0, 0);
        const auto& m = a.buildings.materials();
        const std::uint8_t food = a.buildings.food_ware();
        for (const std::uint8_t w : {m.wood, m.tools, m.bricks, food}) {
            home.ensure_ware(w);
            home.goods[w] = 40 * 32;
        }
        home.goods[m.bricks] = 5 * 32;  // short of a full load
        home.goods[food] = food_tons * 32;
        home.inhabitants.assign(1, 0);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.max_stage = sim::ai::stage::kCitizens;
        p.strategy.character = character;
        p.has_city = true;  // the home city's order asks
        p.island = 0;
        p.city = 0;
        Asked r;
        r.called = engine.want_colony_for(p, 3, false);  // the citizens' colony: bricks as its load
        sim::Ship& called = *a.world.ship(a.world.ships().front().id);
        called.target = {};
        called.motion = {};
        engine.continue_colony_load_for(p);
        r.food = called.load(food) / 32;
        r.bricks = called.load(m.bricks) / 32;
        return r;
    };
    namespace character = sim::ai::character;
    for (const std::uint8_t c : {character::kSettler, character::kAggressor}) {
        const Asked fed = ask(c, 40);
        CHECK(fed.called);
        CHECK(fed.food != 0);
        CHECK(fed.bricks == 0);
        const Asked short_of_both = ask(c, 0);  // neither load in stock: the ship keeps working
        CHECK(!short_of_both.called);
        CHECK(short_of_both.food == 0);
    }
}

TEST_CASE("ai settle: a colony without people waits for its bricks, then sails with what its home has") {
    struct Asked {
        bool called = false;
        std::uint32_t food = 0;    // aboard, t
        std::uint32_t bricks = 0;  // aboard, t
    };
    const auto ask = [](bool bare, std::uint32_t bricks, std::uint32_t minutes) {
        Coast a(0, -1, "1.3");
        sim::Balance balance = a.world.balance();
        balance.ai_colony_below_land = bare ? 1'000'000 : 0;
        a.world.set_balance(balance);
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        sim::Ship ship = sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        a.world.island(1).explore(kComputer);  // its land is known
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 2;
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::City& home = *a.world.city(0, 0);
        const auto& m = a.buildings.materials();
        const std::uint8_t food = a.buildings.food_ware();
        for (const std::uint8_t w : {m.wood, m.tools, m.bricks, food}) {
            home.ensure_ware(w);
            home.goods[w] = 40 * 32;
        }
        home.goods[m.bricks] = bricks * 32;
        home.inhabitants.assign(1, 0);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = p.has_city = true;
        p.cities = 1;
        p.max_stage = sim::ai::stage::kCitizens;
        p.strategy.character = sim::ai::character::kSettler;
        Asked r;
        r.called = engine.want_colony_for(p, 3, true);  // the order asks for food
        if (!r.called) {
            const std::uint64_t planned = p.settle.plan_ms;
            REQUIRE(planned != 0);
            p.settle.plan_crop =
                p.settle.plan_crop == sim::ware::kWineField ? sim::ware::kSpiceField : sim::ware::kWineField;
            a.world.set_time_ms(a.world.time_ms() + minutes * 60'000ULL);
            r.called = engine.want_colony_for(p, 3, true);
            CHECK(p.settle.plan_ms == planned);  // though the plan took another crop
        }
        sim::Ship& called = *a.world.ship(a.world.ships().front().id);
        called.target = {};
        called.motion = {};
        engine.continue_colony_load_for(p);
        r.food = called.load(food) / 32;
        r.bricks = called.load(m.bricks) / 32;
        return r;
    };
    const Asked peopled = ask(false, 5, 0);
    CHECK(peopled.called);
    CHECK(peopled.food != 0);
    CHECK(peopled.bricks == 0);
    const Asked stocked = ask(true, 40, 0);  // bricks instead of the food asked for
    CHECK(stocked.called);
    CHECK(stocked.food == 0);
    CHECK(stocked.bricks == 20);
    CHECK(!ask(true, 5, 20).called);
    const Asked late = ask(true, 5, 31);
    CHECK(late.called);
    CHECK(late.food != 0);
    CHECK(late.bricks == 5);
}

TEST_CASE("ai budget: an aggressor whose room colony waits for gold alone keeps its gold back for it") {
    // Gap B, lever 2: its houses and workshops spent the gold as it came; the room colonies were
    // refused for the gold in hand. The saved gold is the colony's own when the colony is weighed.
    // Review round 5: only for a colony want_colony could found: an island to found it on, below
    // the city limit (an island its war freed does not do), and only while it is the aggressor.
    enum class World { Open, Blocked, Capped, CappedFreed };
    struct Saved {
        std::int64_t reserved = 0;
        bool colony = false;
        std::int64_t switched = 0;  // reserved once it is a settler again
        bool war_colony = false;
    };
    const auto saved = [](std::int32_t money, std::uint32_t taxpayers, std::uint8_t character, World world,
                          std::uint32_t horizon = 0) {
        Coast a;
        if (horizon != 0) {
            sim::Balance balance = a.world.balance();
            balance.ai_budget_horizon_minutes = horizon;
            a.world.set_balance(balance);
        }
        a.world.player(kComputer)->money = money;
        a.build(kKontor, 28, 14, kComputer, 0);
        if (world == World::Blocked) {
            a.build(kKontor, 0, 14, kHuman, 1);  // the only other island is the human's
        }
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;  // large enough for a colony
        a.world.island(1).header.template_size = 2;
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        a.world.city(0, 0)->inhabitants.assign(1, taxpayers);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = world == World::Capped || world == World::CappedFreed ? 99 : 1;
        if (world == World::CappedFreed) {
            p.strategy.freed_islands.push_back(1);
        }
        p.max_stage = sim::ai::stage::kMain2;
        p.strategy.character = character;
        Saved r{engine.reserved_for(p), engine.room_colony_affordable_for(p), 0};
        r.war_colony = engine.war_colony_affordable_for(p);
        p.strategy.character = sim::ai::character::kSettler;
        r.switched = engine.reserved_for(p);
        return r;
    };
    namespace character = sim::ai::character;
    const Saved poor = saved(1000, 400, character::kAggressor, World::Open);
    CHECK(poor.reserved > 1000);  // all it has and more is the colony's
    CHECK(!poor.colony);
    CHECK(poor.war_colony);  // the war can wait for savings, actual founding cannot
    CHECK(!saved(1000, 400, character::kAggressor, World::Open, 2).war_colony);  // delivery still fails
    CHECK(!saved(0, 40, character::kAggressor, World::Open).war_colony);
    CHECK(!saved(1000, 400, character::kSettler, World::Open).war_colony);
    CHECK(!saved(1000, 400, character::kAggressor, World::Blocked).war_colony);
    CHECK(!saved(1000, 400, character::kAggressor, World::Capped).war_colony);
    CHECK(poor.switched == 0);                                                     // a settler again: nothing kept back
    CHECK(saved(1000, 0, character::kAggressor, World::Open).reserved == 0);       // no income to save from
    CHECK(saved(1000, 400, character::kSettler, World::Open).reserved == 0);       // the others do not
    CHECK(saved(1000, 400, character::kAggressor, World::Blocked).reserved == 0);  // no island for it
    CHECK(saved(1000, 400, character::kAggressor, World::Capped).reserved == 0);   // at its city limit
    CHECK(saved(1000, 400, character::kAggressor, World::CappedFreed).reserved == 0);  // a freed island too
    const Saved rich = saved(20'000, 400, character::kAggressor, World::Open);
    CHECK(rich.reserved == poor.reserved);
    CHECK(rich.colony);  // not held back by its own savings
}

TEST_CASE("ai war plan: an aggressor in debt after a look without progress ends its war, savings or not") {
    // Review round 6: a colony its savings carried (war_colony_affordable) skipped the test of debt
    // a look without progress makes; at -100 gold the war went on.
    const auto war_left = [](std::int32_t money) {
        Coast a;
        a.world.player(kComputer)->money = money;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 4, 14, kHuman, 0, 1);  // the target beside it; the other island free
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 2;
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        a.world.city(0, 0)->inhabitants.assign(1, 2000);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.max_stage = sim::ai::stage::kMain2;
        p.strategy.character = sim::ai::character::kAggressor;
        p.strategy.war_target = kHuman;
        p.strategy.war_check_ms = 0;  // a look is due, the target as strong as before
        p.strategy.war_measure = 0;
        REQUIRE(engine.war_colony_affordable_for(p));  // its savings carry the colony
        REQUIRE(!engine.colony_affordable_for(p));     // its cash does not
        engine.war_plan_for(p);
        return p.strategy.war_target == kHuman;
    };
    CHECK(!war_left(-100));  // in debt after the look: the war ends
    CHECK(war_left(100));    // solvent: the savings carry it on
}

TEST_CASE(
    "ai settle: an aggressor's colony ship that loads nothing for ten minutes frees its plan and gold, without a fleet "
    "too") {
    // Review round 6: the timeout freed the ship, while the plan kept its ship and its gold; with
    // the scenario's kNoFleet the timeout never ran.
    const auto after_timeout = [](bool no_fleet, std::uint8_t character) {
        Coast a(0, -1, "1.3");
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        if (no_fleet) {
            a.world.player(kComputer)->scenario.flags = sim::scenario_flag::kNoFleet;
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 2;
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::City& home = *a.world.city(0, 0);
        const auto& m = a.buildings.materials();
        for (const std::uint8_t w : {m.wood, m.tools, m.bricks, a.buildings.food_ware()}) {
            if (home.goods.size() <= w) {
                home.goods.resize(std::size_t{w} + 1, 0);
            }
            home.goods[w] = 40 * 32;
        }
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.max_stage = sim::ai::stage::kCitizens;
        p.strategy.character = character;
        REQUIRE(engine.want_colony_for(p, 0, true));  // the ship is called, the plan made
        REQUIRE(p.settle.ship != 0);
        REQUIRE(p.settle.plan_crop != 0);
        p.settle.plan_ship = p.settle.ship;            // and kept for it
        a.world.set_time_ms(3'600'000 + 11 * 60'000);  // the city never gathers the load
        engine.logistics_for(p);
        return p.settle;
    };
    namespace character = sim::ai::character;
    for (const bool no_fleet : {false, true}) {
        const sim::ai::Settlement s = after_timeout(no_fleet, character::kAggressor);
        CHECK(s.ship == 0);
        CHECK(s.plan_crop == 0);
        CHECK(s.plan_ship == 0);
        CHECK(s.last_ms == 3'600'000 + 11 * 60'000);  // the pause before the next
    }
    // The others as before: the plan stays, and without a fleet nothing times out.
    CHECK(after_timeout(false, character::kSettler).plan_crop != 0);
    CHECK(after_timeout(true, character::kSettler).ship != 0);
}

TEST_CASE("ai settle: the ten minutes to load a colony's ship count from its arrival at home") {
    // They ran from the call: a ship called home from a selling trip fourteen minutes away was given
    // up at sea, with its whole load ready in town.
    Coast a(0, -1, "1.3");
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kMarket, 18, 14, kComputer, 0);
    sim::Ship far = sim::make_ship("Ship", 97, 47, kShipFigure, kComputer, 2);
    far.cargo.resize(4);
    a.world.add_ship(far);
    a.world.island(1).discover(kComputer);
    a.world.island(1).header.template_number = 1;
    a.world.island(1).header.template_size = 2;
    constexpr std::uint64_t kCalled = 3'600'000;
    constexpr std::uint64_t kLimit = 10 * 60'000;
    a.world.set_time_ms(kCalled);
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::City& home = *a.world.city(0, 0);
    const auto& m = a.buildings.materials();
    for (const std::uint8_t w : {m.wood, m.tools, m.bricks, a.buildings.food_ware()}) {
        if (home.goods.size() <= w) {
            home.goods.resize(std::size_t{w} + 1, 0);
        }
        home.goods[w] = 40 * 32;
    }
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.home_valid = true;
    p.home_island = 0;
    p.home_city = 0;
    p.cities = 1;
    p.max_stage = sim::ai::stage::kCitizens;
    p.strategy.character = sim::ai::character::kSettler;
    REQUIRE(engine.want_colony_for(p, 0, true));
    const std::uint32_t booked = p.settle.ship;
    REQUIRE(booked != 0);
    const std::uint64_t due = p.settle.load_ms;
    CHECK(due > kCalled + 10'000);  // the voyage home comes first
    CHECK(due < kCalled + kLimit);
    const sim::ai::Settlement called = p.settle;

    // At sea when ten minutes have passed since the call: still booked.
    a.world.set_time_ms(kCalled + kLimit);
    engine.logistics_for(p);
    CHECK(p.settle.ship == booked);
    // It never arrives: given up ten minutes after it was due.
    a.world.set_time_ms(due + kLimit);
    engine.logistics_for(p);
    CHECK(p.settle.ship == 0);
    CHECK(p.settle.load_ms == 0);

    // Home before it was due: the ten minutes count from then, while the town lacks the wood.
    p.settle = called;
    home.goods[m.wood] = 0;
    sim::Ship& ship = *a.world.ship(booked);
    ship.x = 41;
    ship.y = 25;
    ship.target = {};
    ship.motion = {};
    a.world.set_time_ms(kCalled + 5'000);
    engine.continue_colony_load_for(p);
    CHECK(p.settle.ship == booked);
    CHECK(p.settle.load_ms == kCalled + 5'000);
    a.world.set_time_ms(kCalled + 60'000);
    engine.continue_colony_load_for(p);
    CHECK(p.settle.load_ms == kCalled + 5'000);  // and do not start again
}

TEST_CASE("ai settle: a colony's ship under way outlasts the hourly new start of its computer") {
    // The new start forgot the settlement: the loaded ship turned back two minutes out and unloaded.
    Coast a(0, -1, "1.3");
    a.build(kKontor, 28, 14, kComputer, 0);
    sim::Ship ship = sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2);
    a.world.add_ship(ship);
    const std::uint32_t id = a.world.ships().back().id;
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    const auto after = [&](std::uint32_t booked, bool pirates) {
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.pirates = pirates;
        p.settle.ship = booked;
        p.settle.active = true;
        p.settle.sailing = true;
        p.settle.failed = true;
        p.settle.island = 1;
        p.settle.site_x = 3;
        p.settle.plan_crop = 48;
        p.settle.plan_ship = booked;
        engine.init_player(p);
        return p.settle;
    };
    const sim::ai::Settlement kept = after(id, false);
    CHECK(kept.ship == id);
    CHECK(kept.active);
    CHECK(kept.sailing);
    CHECK(kept.island == 1);
    CHECK(kept.site_x == 3);
    CHECK(kept.plan_crop == 48);
    CHECK(kept.plan_ship == id);
    CHECK(!kept.failed);  // an earlier search's: a computer without a city gives its ships to the pirates for it
    CHECK(!after(0, false).active);  // without a ship the search starts afresh
    CHECK(!after(id, true).active);  // the pirates' as before
}

TEST_CASE("ai settle: a city order that finds the aggressor's ship lost books no other one") {
    // Review round 8: the order's ship search noticed the loss, dropped plan and gold, and booked a
    // second idle ship at once, without a plan and inside the pause.
    Coast a(0, -1, "1.3");
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kMarket, 18, 14, kComputer, 0);
    for (const std::uint32_t y : {25U, 30U}) {
        sim::Ship ship = sim::make_ship("Ship", 41, y, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
    }
    a.world.island(1).discover(kComputer);
    a.world.island(1).header.template_number = 1;
    a.world.island(1).header.template_size = 2;
    a.world.set_time_ms(3'600'000);
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::City& home = *a.world.city(0, 0);
    const auto& m = a.buildings.materials();
    for (const std::uint8_t w : {m.wood, m.tools, m.bricks, a.buildings.food_ware()}) {
        if (home.goods.size() <= w) {
            home.goods.resize(std::size_t{w} + 1, 0);
        }
        home.goods[w] = 40 * 32;
    }
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.home_valid = true;
    p.home_island = 0;
    p.home_city = 0;
    p.cities = 1;
    p.max_stage = sim::ai::stage::kCitizens;
    p.strategy.character = sim::ai::character::kAggressor;
    REQUIRE(engine.want_colony_for(p, 0, true));
    const std::uint32_t booked = p.settle.ship;
    REQUIRE(booked != 0);
    REQUIRE(p.settle.plan_crop != 0);
    a.world.ship(booked)->owner = kHuman;  // taken
    a.world.set_time_ms(3'600'000 + 60'000);
    CHECK(!engine.want_colony_for(p, 0, true));  // the order notices it
    CHECK(p.settle.ship == 0);                   // and books no other ship
    CHECK(p.settle.plan_crop == 0);
    CHECK(p.settle.last_ms == 3'600'000 + 60'000);
}

TEST_CASE("ai settle: an aggressor's colony loading lost before its timeout frees its plan and gold") {
    // Review round 7: a ship sunk or taken, or a home whose cargo ran out before any loading, ended
    // the loading without drop_colony_load, and the plan kept its ship and its gold.
    enum class Loss { kSunk, kTaken, kCargoGone };
    const auto after_loss = [](Loss loss, std::uint8_t character) {
        Coast a(0, -1, "1.3");
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        sim::Ship ship = sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 2;
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::City& home = *a.world.city(0, 0);
        const auto& m = a.buildings.materials();
        for (const std::uint8_t w : {m.wood, m.tools, m.bricks, a.buildings.food_ware()}) {
            if (home.goods.size() <= w) {
                home.goods.resize(std::size_t{w} + 1, 0);
            }
            home.goods[w] = 40 * 32;
        }
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.max_stage = sim::ai::stage::kCitizens;
        p.strategy.character = character;
        REQUIRE(engine.want_colony_for(p, 0, true));  // the ship is called, the plan made
        REQUIRE(p.settle.ship != 0);
        REQUIRE(p.settle.load_ms != 0);
        REQUIRE(p.settle.plan_crop != 0);
        p.settle.plan_ship = p.settle.ship;  // and kept for it
        sim::Ship& called = *a.world.ship(p.settle.ship);
        REQUIRE(called.load(m.wood) == 0);  // nothing aboard yet
        a.world.set_time_ms(3'600'000 + 60'000);
        if (loss == Loss::kSunk) {
            called.sinking = true;
            engine.continue_colony_load_for(p);
        } else if (loss == Loss::kTaken) {
            called.owner = kHuman;
            engine.continue_colony_load_for(p);
        } else {
            home.goods[m.wood] = 0;
            home.goods[m.tools] = 0;
            engine.want_colony_for(p, 0, true);
        }
        return p.settle;
    };
    namespace character = sim::ai::character;
    for (const Loss loss : {Loss::kSunk, Loss::kTaken, Loss::kCargoGone}) {
        const sim::ai::Settlement s = after_loss(loss, character::kAggressor);
        CHECK(s.ship == 0);
        CHECK(s.load_ms == 0);
        CHECK(s.plan_crop == 0);
        CHECK(s.plan_ship == 0);
        CHECK(s.last_ms == 3'600'000 + 60'000);  // the pause before the next
        // The others as before: the ship goes, the plan stays.
        const sim::ai::Settlement settler = after_loss(loss, character::kSettler);
        CHECK(settler.ship == 0);
        CHECK(settler.plan_crop != 0);
    }
}

TEST_CASE("ai settle: an aggressor's colony ship turning to bricks gives the food aboard back first") {
    // Review round 6: the food already aboard stayed, and a ship of three holds (wood, tools, food)
    // had none left for the bricks; a larger one sailed off with food its home could not spare.
    // Review round 7: with another own Kontor in reach too, the food went to the first in world
    // order; a ship away from home gives nothing back.
    enum class Where { kHome, kTwoPorts, kAway };
    const auto rebook = [](Where where) {
        Coast a(0, -1, "1.3");
        if (where == Where::kTwoPorts) {
            a.build(kKontor, 28, 18, kComputer, 0, 1);  // first in world order, in reach as well
        }
        a.build(kKontor, 28, 14, kComputer, 0, 0);
        a.build(kMarket, 18, 14, kComputer, 0, 0);
        sim::Ship ship = sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(3);
        a.world.add_ship(ship);
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 2;
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::City& home = *a.world.city(0, 0);
        const auto& m = a.buildings.materials();
        const std::uint8_t food = a.buildings.food_ware();
        for (const std::uint8_t w : {m.wood, m.tools, m.bricks, food}) {
            if (home.goods.size() <= w) {
                home.goods.resize(std::size_t{w} + 1, 0);
            }
            home.goods[w] = 40 * 32;
        }
        home.inhabitants.assign(1, 0);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.max_stage = sim::ai::stage::kMain2;
        p.strategy.character = sim::ai::character::kAggressor;
        REQUIRE(engine.want_colony_for(p, 0, true));  // called for food
        sim::Ship& called = *a.world.ship(a.world.ships().front().id);
        called.target = {};
        called.motion = {};
        called.cargo.resize(3);     // three holds
        home.goods[food] = 5 * 32;  // eaten meanwhile: five tons go aboard
        engine.continue_colony_load_for(p);
        REQUIRE(called.load(food) == 5 * 32);
        REQUIRE(called.load(m.bricks) == 0);
        if (where == Where::kAway) {
            called.x = 41;
            called.y = 45;
            called.target = {};
        }
        home.inhabitants.assign(1, 2000);  // now it needs all it has
        engine.continue_colony_load_for(p);
        const sim::City* other = a.world.city(0, 1);
        return std::make_tuple(called.load(food), home.stock(food), other != nullptr ? other->stock(food) : 0U,
                               called.load(m.bricks), p.settle.load_food);
    };
    for (const Where where : {Where::kHome, Where::kTwoPorts}) {
        const auto [aboard, at_home, at_other, bricks, load_food] = rebook(where);
        CHECK(aboard == 0);  // given back, to the home
        CHECK(at_home == 5 * 32);
        CHECK(at_other == 0);
        CHECK(bricks != 0);  // in the hold the food left
        CHECK(!load_food);
    }
    const auto [aboard, at_home, at_other, bricks, load_food] = rebook(Where::kAway);
    CHECK(aboard == 5 * 32);  // away from home: nothing given back yet
    CHECK(at_home == 0);
    CHECK(bricks == 0);
    CHECK(load_food);
}

TEST_CASE("ai war plan: an aggressor in debt gets no look of grace for a war that cannot settle") {
    // Review round 4: the grace weighed only the cash ahead; at -100 gold and 40 a minute it passed.
    using sim::ai::settle_grace;
    CHECK(settle_grace(true, 1, true, false, 500, 40, 10));
    CHECK(!settle_grace(true, 1, true, true, -100, 40, 10));   // broke now
    CHECK(!settle_grace(true, 1, true, false, 500, -60, 10));  // the cash runs out before the look
    CHECK(!settle_grace(true, 2, true, false, 500, 40, 10));   // the second look without progress
    CHECK(!settle_grace(true, 1, false, false, 500, 40, 10));  // its army not carried
    CHECK(!settle_grace(false, 1, true, false, 500, 40, 10));  // not the aggressor
    // The war look itself: in debt, a look without progress, no colony it could settle.
    Coast a;
    a.world.player(kComputer)->money = -100;
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kKontor, 0, 14, kHuman, 1);
    REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.home_valid = true;
    p.home_island = 0;
    p.home_city = 0;
    p.strategy.character = sim::ai::character::kAggressor;
    p.strategy.war_target = kHuman;
    p.strategy.war_check_ms = 0;  // a look is due, the target as strong as before
    p.strategy.war_measure = 0;
    engine.war_plan_for(p);
    CHECK(p.strategy.war_target == sim::kNoPlayer);
}

TEST_CASE("ai strategy: an industrialist seeks land only with gold to spare and few cities, as every computer") {
    // docs/industrialist.md: the settler takes the goal of land whenever it
    // has room for another city; the industrialist founds its colonies for its needs.
    namespace ai = sim::ai;
    const auto goal_of = [](std::uint8_t character, std::int32_t money, std::uint32_t cities) {
        Coast a;
        a.world.player(kComputer)->money = money;
        a.build(kKontor, 28, 14, kComputer, 0);
        sim::Simulation s(a.world, a.buildings, a.figures);
        ai::State state;
        ai::Engine engine(s, state);
        ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = cities;
        p.max_stage = ai::stage::kMain2;
        p.strategy.character = character;
        engine.plan_strategy_for(p);
        return p.strategy.goal;
    };
    CHECK(goal_of(ai::character::kSettler, 5000, 1) == ai::goal::kLand);
    CHECK(goal_of(ai::character::kIndustrialist, 5000, 1) == ai::goal::kEconomy);
    CHECK(goal_of(ai::character::kSettler, 8000, 2) == ai::goal::kLand);
    CHECK(goal_of(ai::character::kIndustrialist, 8000, 2) == ai::goal::kLand);
}

TEST_CASE("ai war plan: an industrialist arms against a pressed rival only for a reason, on any level") {
    // Slice A2: the settler arms from the third level on against a weaker rival it presses; the
    // industrialist only when that rival holds an island growing a crop it lacks (holds_wanted_crop),
    // on the hardest level too (docs/industrialist.md).
    namespace ai = sim::ai;
    const auto arms = [](std::uint8_t character, bool wants_spices, std::uint8_t level = 2,
                         std::uint8_t home_stage = sim::ai::stage::kMain) {
        Coast a;
        sim::World::GameSettings settings = a.world.game_settings();
        settings.difficulty = level;
        a.world.set_game_settings(settings);
        if (wants_spices) {
            assets::ResidentClass settlers;
            settlers.max_per_house = 8;
            settlers.needs.push_back({assets::ware::kSpices, 100});
            a.buildings.set_resident_classes({settlers});
        }
        a.world.island(1).header.fertility = 0xFFFFFFFFU;  // the rival's island grows every crop fully
        a.world.island(1).explore(kComputer);
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 4, 14, kHuman, 1);
        a.world.city(0, 0)->inhabitants.assign(1, 400);
        a.add(kComputer, 40, 28, 0);  // stronger than the rival, short of a war's army
        sim::Simulation s(a.world, a.buildings, a.figures);
        ai::State state;
        ai::Engine engine(s, state);
        ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.max_stage = ai::stage::kMain;
        p.plans.emplace_back().stage = home_stage;
        p.strategy.character = character;
        p.strategy.stances.resize(a.world.players().size());
        p.strategy.stances[kHuman] = ai::stance::kPressure;
        engine.war_plan_for(p);
        return p.strategy.war_arming;
    };
    CHECK(arms(ai::character::kSettler, false));
    CHECK(!arms(ai::character::kIndustrialist, false));
    CHECK(arms(ai::character::kSettler, true));
    CHECK(arms(ai::character::kIndustrialist, true));
    CHECK(arms(ai::character::kSettler, false, 3));
    CHECK(!arms(ai::character::kIndustrialist, false, 3));
    CHECK(arms(ai::character::kIndustrialist, true, 3));
    // With a new capital still to be built up after the old one fell, no revenge.
    CHECK(!arms(ai::character::kIndustrialist, true, 3, ai::stage::kSettlers));
    CHECK(arms(ai::character::kSettler, true, 3, ai::stage::kSettlers));
}

TEST_CASE("ai strategy: an industrialist counts a trade treaty as partnership, as the trader does") {
    // Slice A3: with a signed trade treaty and the mood at 0 the trader and the industrialist take
    // the other as a partner; the settler stays neutral.
    namespace ai = sim::ai;
    const auto stance = [](std::uint8_t character) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 4, 14, kHuman, 1);
        REQUIRE(a.world.diplomacy().set_trade(a.world, kComputer, kHuman, sim::Treaty::Signed, a.world.time_ms()));
        REQUIRE(a.world.diplomacy().mood(a.world, kComputer, kHuman, 0, a.world.time_ms()) == 0);
        sim::Simulation s(a.world, a.buildings, a.figures);
        ai::State state;
        ai::Engine engine(s, state);
        ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.max_stage = ai::stage::kMain;
        p.strategy.character = character;
        engine.plan_strategy_for(p);
        return p.strategy.stances[kHuman];
    };
    CHECK(stance(ai::character::kTrader) == ai::stance::kPartner);
    CHECK(stance(ai::character::kIndustrialist) == ai::stance::kPartner);
    CHECK(stance(ai::character::kSettler) == ai::stance::kNeutral);
}

TEST_CASE("ai colony plan: an industrialist at a negative net plans only a colony for a shortage it has") {
    // Slice B1 (docs/industrialist.md, "delay discretionary expeditions"): with gold above
    // the colony's but the operating income negative, the settler plans its colony as before; the
    // industrialist only one whose crop covers a good its home city lacks now.
    namespace ai = sim::ai;
    const auto plans = [](std::uint8_t character, bool short_of_alcohol, bool buys_tools = false) {
        Coast a(0, -1, "1.3");
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.figures = make_figures(false, nullptr, false, "25");  // soldiers' upkeep: the net below 0
        for (std::int32_t k = 0; k < 8; ++k) {
            a.add(kComputer, 2 * (10 + 26) + k, 2 * (10 + 20), 0);
        }
        if (short_of_alcohol) {
            assets::ResidentClass settlers;
            settlers.max_per_house = 8;
            settlers.needs.push_back({assets::ware::kAlcohol, 100});
            a.buildings.set_resident_classes({settlers});
            a.world.city(0, 0)->inhabitants.assign(1, 400);
        }
        a.world.island(1).header.fertility = 0xFFFFFFFFU;  // a free island grows every crop fully
        a.world.island(1).explore(kComputer);
        sim::Ship ship = sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 2;
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::City& home = *a.world.city(0, 0);
        const auto& m = a.buildings.materials();
        for (const std::uint8_t w : {m.wood, m.tools, m.bricks, a.buildings.food_ware()}) {
            if (home.goods.size() <= w) {
                home.goods.resize(std::size_t{w} + 1, 0);
            }
            home.goods[w] = 40 * 32;
        }
        ai::State state;
        ai::Engine engine(s, state);
        ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.max_stage = ai::stage::kCitizens;
        p.strategy.character = character;
        if (!short_of_alcohol) {
            home.inhabitants.assign(1, 100);
            home.trade.resize(m.tools + 1U);
            home.trade[m.tools].buy = buys_tools;
            p.max_stage = ai::stage::kMain;
            p.plans.emplace_back().island = 0;
            assets::IslandHeader::Deposit vein;
            vein.ware = assets::ware::kOre;
            vein.kind = 1;
            vein.amount = 80 * 32;
            a.world.island(1).header.deposits.push_back(vein);
        }
        const ai::Budget b = engine.gold_budget_for(p);
        REQUIRE(b.net < 0);
        REQUIRE(b.cash > 3000);  // above colony_money without the land goal
        engine.want_colony_for(p, 0, true);
        return p.settle.plan_crop;
    };
    CHECK(plans(ai::character::kSettler, false, true) != assets::ware::kOre);
    CHECK(plans(ai::character::kIndustrialist, false, true) == assets::ware::kOre);
    CHECK(plans(ai::character::kSettler, false) != 0);
    CHECK(plans(ai::character::kIndustrialist, false) == 0);
    const std::uint8_t settler = plans(ai::character::kSettler, true);
    const std::uint8_t industrialist = plans(ai::character::kIndustrialist, true);
    CHECK(settler != 0);
    CHECK((industrialist == sim::ware::kSugarField || industrialist == sim::ware::kWineField));
}

TEST_CASE("ai colony plan: an industrialist weighs the taxes a good adds, and founds a small colony for them") {
    // docs/industrialist.md: settlers with alcohol bear a higher rate; the player starts a
    // plantation for it with little gold, on a second island if the home grows none.
    namespace ai = sim::ai;
    struct Result {
        std::int64_t gain;
        std::uint8_t crop;
        std::uint32_t bricks;  // the colony's load
        bool small;            // founded there, it builds the plantation alone, whatever its land
        bool saves;            // the home keeps its materials for that load, for a while
        bool saves_on;         // and half an hour later
    };
    const auto weigh = [](std::uint8_t character, std::uint8_t alcohol, bool grows, bool timber = false) {
        Coast a(0, -1, "1.3");
        a.buildings = make_buildings("1.3", false, false, true);
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        assets::ResidentClass settlers;
        settlers.share = 128 * 90 / 100;
        settlers.max_per_house = 8;
        settlers.tax = 32;
        settlers.needs.push_back({assets::ware::kCloth, 100});
        settlers.needs.push_back({assets::ware::kAlcohol, 100});
        a.buildings.set_resident_classes({settlers});
        sim::City& home = *a.world.city(0, 0);
        home.inhabitants.assign(1, 400);
        home.supply.resize(256);
        home.supply[assets::ware::kCloth].ratio = 128;
        home.supply[assets::ware::kAlcohol].ratio = alcohol;
        home.supply[assets::ware::kAlcohol].demand = 1000;
        a.world.island(0).header.fertility = 0;
        a.world.island(1).header.fertility = grows ? 0xFFFFFFFFU : 0U;
        a.world.island(1).explore(kComputer);
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 1;  // too small for a usual first colony
        sim::Ship ship = sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        a.world.player(kComputer)->money = 1500;
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        ai::State state;
        ai::Engine engine(s, state);
        ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        if (timber) {  // a timber outpost beside the home is no settled city
            p.cities = 2;
            ai::CityPlan outpost;
            outpost.stage = ai::stage::kTimber;
            p.plans.push_back(outpost);
        }
        p.max_stage = ai::stage::kMain;
        p.strategy.character = character;
        const std::int64_t gain = engine.tax_gain_for(p, assets::ware::kAlcohol);
        engine.want_colony_for(p, 0, true);
        const std::uint8_t crop = p.settle.plan_crop;
        const bool saves = engine.alcohol_first_for(p);
        a.world.set_time_ms(3'600'000 + 30 * 60'000);
        const bool saves_on = engine.alcohol_first_for(p);
        const std::uint32_t bricks = engine.colony_goods_for(p, sim::ware::kWineField).bricks;
        ai::CityPlan colony;
        colony.island = 1;
        colony.land = 2000;
        ++p.cities;
        return Result{gain, crop, bricks, engine.colony_stays_small_for(p, colony), saves, saves_on};
    };
    const Result player = weigh(ai::character::kIndustrialist, 0, true);
    CHECK(player.gain > 0);
    CHECK(player.crop == sim::ware::kWineField);
    CHECK(player.bricks < 20 * sim::kStockUnitsPerTon);
    CHECK(player.small);
    CHECK(player.saves);  // alcohol before the ore mine
    CHECK(!player.saves_on);
    CHECK(weigh(ai::character::kIndustrialist, 0, true, true).crop == sim::ware::kWineField);
    CHECK(weigh(ai::character::kSettler, 0, true).gain == 0);
    CHECK(weigh(ai::character::kSettler, 0, true).crop == 0);
    const Result supplied = weigh(ai::character::kIndustrialist, 128, true);
    CHECK(supplied.gain == 0);
    CHECK(supplied.crop == 0);
    CHECK(supplied.bricks == 20 * sim::kStockUnitsPerTon);
    CHECK(!supplied.small);
    CHECK(!supplied.saves);
    CHECK(weigh(ai::character::kIndustrialist, 0, false).crop == 0);  // no island known to grow it
    CHECK(ai::Engine::gain_carries_for(60, 50, 0));
    CHECK(!ai::Engine::gain_carries_for(50, 50, 100));  // earns nothing
    CHECK(!ai::Engine::gain_carries_for(60, 50, -10));  // the balance stays at a loss
}

TEST_CASE("ai colony plan: a home short of the load's wood orders a woodcutter for a colony whose crop it wants") {
    // docs/industrialist.md: one woodcutter fed the smelter to the last ton, and a city
    // with 46,000 gold waited five hours for the 20 t of wood its cocoa colony sails with.
    namespace ai = sim::ai;
    struct Asked {
        std::uint8_t plan = 0;
        bool woodcutter = false;
        bool called = false;  // the ship goes home to load
    };
    const auto ask = [](std::int32_t money, bool wants_alcohol, std::uint32_t wood) {
        Coast a(0, -1, "1.3", 60, true);
        a.world.player(kComputer)->money = money;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        assets::ResidentClass pioneers;
        pioneers.max_per_house = 8;
        if (wants_alcohol) {
            pioneers.needs.push_back({assets::ware::kAlcohol, 100});
        }
        a.buildings.set_resident_classes({pioneers});
        a.world.city(0, 0)->inhabitants.assign(1, 400);
        a.world.island(1).header.fertility = 0xFFFFFFFFU;  // a free island grows every crop fully
        a.world.island(1).explore(kComputer);
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 2;
        sim::Ship ship = sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::City& home = *a.world.city(0, 0);
        const auto& m = a.buildings.materials();
        for (const std::uint8_t w : {m.wood, m.tools, m.bricks, a.buildings.food_ware()}) {
            home.ensure_ware(w);
            home.goods[w] = 40 * 32;
        }
        home.goods[m.wood] = wood * 32;
        ai::State state;
        ai::Engine engine(s, state);
        ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.cities = 1;
        p.max_stage = ai::stage::kMain2;
        p.strategy.character = ai::character::kIndustrialist;
        p.has_city = true;  // the home city's order asks
        p.has_plan = true;
        p.budget = 14;  // of its visit
        ai::CityPlan& r = p.plans.emplace_back();
        r.slots[ai::kSlotWoodcutter].count = 1;
        r.slots[ai::kSlotHouses].count = 30;
        engine.want_colony_for(p, 3, true);
        return Asked{p.settle.plan_crop, !p.stack.empty(), p.settle.ship != 0};
    };
    const Asked rich = ask(20'000, true, 1);
    CHECK((rich.plan == sim::ware::kSugarField || rich.plan == sim::ware::kWineField));
    CHECK(rich.woodcutter);
    CHECK(!rich.called);
    const Asked poor = ask(500, true, 1);  // its budget carries no colony
    CHECK(poor.plan == 0);
    CHECK(!poor.woodcutter);
    CHECK(!ask(20'000, false, 1).woodcutter);  // a crop nobody there uses
    const Asked stocked = ask(20'000, true, 40);
    CHECK(!stocked.woodcutter);
    CHECK(stocked.called);
}

TEST_CASE("ai colony plan: the industrialist's timber outpost becomes the colony for a crop its home needs") {
    namespace ai = sim::ai;
    struct Result {
        std::uint8_t stage = 0;
        std::uint8_t plan = 0;
        bool available = false;  // the outpost's island counted as growing the crop before
    };
    const auto ask = [](bool wants_alcohol, bool fertile, std::uint8_t character, int gold = 20000) {
        Coast a(0, -1, "1.3", 60, true);
        a.world.player(kComputer)->money = gold;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kComputer, 1);
        assets::ResidentClass settlers;
        settlers.max_per_house = 8;
        settlers.tax = 0;  // Test affordability from cash alone.
        if (wants_alcohol) {
            settlers.needs.push_back({assets::ware::kAlcohol, 100});
        }
        a.buildings.set_resident_classes({settlers});
        a.world.city(0, 0)->inhabitants.assign(1, 400);
        a.world.island(1).header.fertility = fertile ? 0xFFFFFFFFU : 0U;
        for (const std::uint16_t i : {std::uint16_t{0}, std::uint16_t{1}}) {
            a.world.island(i).explore(kComputer);
            a.world.island(i).discover(kComputer);
        }
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        ai::State state;
        ai::Engine engine(s, state);
        ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.cities = 2;
        p.max_stage = ai::stage::kMain2;
        p.strategy.character = character;
        p.plans.emplace_back();
        ai::CityPlan& outpost = p.plans.emplace_back();
        outpost.island = 1;
        outpost.city = 1;
        outpost.stage = ai::stage::kTimber;
        Result r;
        r.available = engine.crop_available(p, sim::ware::kWineField);
        engine.want_colony_for(p, 3, true);
        r.stage = p.plans[1].stage;
        r.plan = p.settle.plan_crop;
        return r;
    };
    const Result needed = ask(true, true, ai::character::kIndustrialist);
    CHECK(!needed.available);
    CHECK(needed.stage == ai::stage::kColony);
    CHECK(needed.plan == 0);
    // At low income 8,000 carries the plantations, but not another Kontor as well.
    CHECK(ask(true, true, ai::character::kIndustrialist, 8000).stage == ai::stage::kColony);
    CHECK(ask(true, true, ai::character::kIndustrialist, 500).stage == ai::stage::kTimber);
    // No need, or land that grows nothing: it goes on with its wood.
    CHECK(ask(false, true, ai::character::kIndustrialist).stage == ai::stage::kTimber);
    CHECK(ask(true, false, ai::character::kIndustrialist).stage == ai::stage::kTimber);
    CHECK(ask(true, true, ai::character::kSettler).available);
}

TEST_CASE("ai colony plan: the industrialist founds no plantation it could not run, a settler as before") {
    namespace ai = sim::ai;
    const auto plan = [](std::uint8_t character, std::int32_t money) {
        Coast a(0, -1, "1.3");
        a.world.player(kComputer)->money = money;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        assets::ResidentClass settlers;  // who pay no taxes: a net income of 0
        settlers.max_per_house = 8;
        settlers.needs.push_back({assets::ware::kAlcohol, 100});
        a.buildings.set_resident_classes({settlers});
        a.world.city(0, 0)->inhabitants.assign(1, 400);
        a.world.island(1).header.fertility = 0xFFFFFFFFU;
        a.world.island(1).explore(kComputer);
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 2;
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        ai::State state;
        ai::Engine engine(s, state);
        ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.cities = 1;
        p.max_stage = ai::stage::kMain2;
        p.strategy.character = character;
        engine.want_colony_for(p, 3, true);
        return p.settle.plan_crop;
    };
    CHECK(plan(ai::character::kSettler, 9000) != 0);
    CHECK(plan(ai::character::kIndustrialist, 9000) == 0);  // 6,000 gold left: luxury_budget plants nothing
    CHECK(plan(ai::character::kIndustrialist, 20'000) != 0);
}

TEST_CASE("ai colony plan: the industrialist's ship for a crop takes the nearest island with room, not the largest") {
    // The free land the search starts with: the settler's falls from the largest on.
    const auto start = [](std::uint8_t character) {
        Coast a(0, -1, "1.3");
        a.world.player(kComputer)->money = 50'000;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        assets::ResidentClass settlers;
        settlers.max_per_house = 8;
        settlers.needs.push_back({assets::ware::kAlcohol, 100});
        a.buildings.set_resident_classes({settlers});
        a.world.city(0, 0)->inhabitants.assign(1, 400);
        sim::Ship ship = sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        a.world.island(1).header.fertility = 0xFFFFFFFFU;
        a.world.island(1).explore(kComputer);
        a.world.island(1).discover(kComputer);
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 2;
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::City& home = *a.world.city(0, 0);
        const auto& m = a.buildings.materials();
        for (const std::uint8_t w : {m.wood, m.tools, m.bricks, a.buildings.food_ware()}) {
            home.ensure_ware(w);
            home.goods[w] = 40 * 32;
        }
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = p.has_city = true;
        p.cities = 1;
        p.max_stage = sim::ai::stage::kCitizens;
        p.strategy.character = character;
        REQUIRE(engine.want_colony_for(p, 3, true));
        sim::Ship& called = *a.world.ship(a.world.ships().front().id);
        called.target = {};
        called.motion = {};
        engine.continue_colony_load_for(p);  // loads
        engine.continue_colony_load_for(p);  // sets out
        REQUIRE(p.settle.active);
        REQUIRE(p.settle.crop != 0);
        return p.settle.need;
    };
    const std::int32_t settler = start(sim::ai::character::kSettler);
    const std::int32_t industrialist = start(sim::ai::character::kIndustrialist);
    CHECK(industrialist == static_cast<std::int32_t>(sim::Balance{}.ai_colony_below_land));
    CHECK(industrialist < settler);
}

TEST_CASE("ai colony plan: a good the industrialist's home goes without counts where an island with room grows it") {
    namespace ai = sim::ai;
    // The rank of a tobacco colony for a home city with `citizens`, who use tobacco goods.
    const auto rank = [](std::uint32_t citizens, bool grows, bool full = false,
                         std::uint8_t character = ai::character::kIndustrialist) {
        Coast a(0, -1, "1.3");
        a.build(kKontor, 28, 14, kComputer, 0);
        assets::ResidentClass pioneers;
        pioneers.max_per_house = 8;
        pioneers.tax = 1;
        assets::ResidentClass users = pioneers;
        users.tax = 3;
        users.needs.push_back({assets::ware::kTobaccoGoods, 100});
        a.buildings.set_resident_classes({pioneers, users});
        a.world.city(0, 0)->inhabitants = {0, citizens};
        a.world.island(0).header.fertility = 0;
        a.world.island(1).header.fertility = grows ? 0xFFFFFFFFU : 0U;
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 2;
        // Three cities: the computer founds beside a human with more than two, where there is room.
        for (const std::int32_t k : {1, 2, 3}) {
            a.build(kKontor, 0, 7 * k, kHuman, 1, k);
        }
        if (full) {  // the human's land leaves under 300 tiles
            sim::IslandMap& map = a.world.island(1).map;
            for (std::uint32_t y = 0; y < 30; ++y) {
                for (std::uint32_t x = 0; x < 25; ++x) {
                    map.set_city(x, y, 1, kHuman);
                }
            }
        }
        for (const std::uint16_t i : {std::uint16_t{0}, std::uint16_t{1}}) {
            a.world.island(i).explore(kComputer);
            a.world.island(i).discover(kComputer);
        }
        sim::Simulation s(a.world, a.buildings, a.figures);
        ai::State state;
        ai::Engine engine(s, state);
        ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.cities = 1;
        p.max_stage = ai::stage::kCitizens;
        p.strategy.character = character;
        return engine.colony_rank_for(p, sim::ware::kTobaccoField);
    };
    const std::int64_t none = rank(0, true);
    CHECK(rank(400, true) > none);
    CHECK(rank(800, true) > rank(400, true));
    CHECK(rank(400, false) == none);       // no island grows it
    CHECK(rank(400, true, true) == none);  // one that does has no room
    CHECK(rank(400, true, false, ai::character::kSettler) == rank(0, true, false, ai::character::kSettler));
}

TEST_CASE("ai budget: a computer whose people lack a crop's good keeps its gold back before a colony is planned") {
    namespace ai = sim::ai;
    // A plan asks for the colony's gold in hand, and until then the houses took every coin.
    struct Case {
        std::uint32_t citizens = 400;  ///< they use tobacco goods
        bool grows = true;             ///< the other island grows tobacco
        bool home_grows = false;
        bool taken = false;  ///< the human lives on the other island
        bool ship = true;
        std::uint32_t cities = 1;
    };
    const auto reserved = [](const Case& k) {
        Coast a(0, -1, "1.3");
        a.world.player(kComputer)->money = 1000;
        a.build(kKontor, 28, 14, kComputer, 0);
        if (k.taken) {
            a.build(kKontor, 0, 14, kHuman, 1);
        }
        assets::ResidentClass pioneers;
        pioneers.max_per_house = 8;
        pioneers.tax = 1;
        assets::ResidentClass users = pioneers;
        users.tax = 3;
        users.needs.push_back({assets::ware::kTobaccoGoods, 100});
        a.buildings.set_resident_classes({pioneers, users});
        a.world.city(0, 0)->inhabitants = {0, k.citizens};
        a.world.island(0).header.fertility = k.home_grows ? 0xFFFFFFFFU : 0U;
        a.world.island(1).header.fertility = k.grows ? 0xFFFFFFFFU : 0U;
        a.world.island(1).header.template_number = 1;
        a.world.island(1).header.template_size = 2;
        for (const std::uint16_t i : {std::uint16_t{0}, std::uint16_t{1}}) {
            a.world.island(i).explore(kComputer);
            a.world.island(i).discover(kComputer);
        }
        if (k.ship) {
            a.world.add_ship(sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2));
        }
        sim::Simulation s(a.world, a.buildings, a.figures);
        ai::State state;
        ai::Engine engine(s, state);
        ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.cities = k.cities;
        p.max_stage = ai::stage::kCitizens;
        p.strategy.character = ai::character::kSettler;
        return engine.reserved_for(p);
    };
    CHECK(reserved({}) > 1000);  // all it has and more is the colony's
    CHECK(reserved({.citizens = 0}) == 0);
    CHECK(reserved({.citizens = 200}) == 0);  // a small town builds first
    CHECK(reserved({.grows = false}) == 0);
    CHECK(reserved({.home_grows = true}) == 0);
    CHECK(reserved({.taken = true}) == 0);
    CHECK(reserved({.ship = false}) == 0);  // nothing to sail with: the gold would lie idle
    CHECK(reserved({.cities = 99}) == 0);   // at its city limit
}

TEST_CASE("ai war plan: an industrialist's crop war ends at the look once the rival holds no crop it lacks") {
    // Slice B2: below the hardest level the industrialist wars only for a crop (A2); once the
    // rival's island no longer grows a crop it lacks, it offers peace at the next look. The settler's
    // war goes on, and so does the industrialist's while the motive holds, or when the rival declared
    // the war on it and it took the war up (it fights when attacked).
    namespace ai = sim::ai;
    const auto war_left = [](std::uint8_t character, bool wants_spices, bool rival_declared = false,
                             bool second_city = false) {
        Coast a;
        sim::World::GameSettings settings = a.world.game_settings();
        settings.difficulty = 2;
        a.world.set_game_settings(settings);
        if (wants_spices) {
            assets::ResidentClass settlers;
            settlers.max_per_house = 8;
            settlers.needs.push_back({assets::ware::kSpices, 100});
            a.buildings.set_resident_classes({settlers});
        }
        a.world.island(1).header.fertility = 0xFFFFFFFFU;
        a.world.island(1).explore(kComputer);
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 4, 14, kHuman, 1);
        if (second_city) {
            a.world.island(1).discover(kComputer);
            a.build(kKontor, 4, 22, kHuman, 1, 2);
        }
        a.world.city(0, 0)->inhabitants.assign(1, 400);
        // set_peace(a, b, None): a declares war on b.
        const sim::PlayerId by = rival_declared ? kHuman : kComputer;
        const sim::PlayerId on = rival_declared ? kComputer : kHuman;
        REQUIRE(a.world.diplomacy().set_peace(a.world, by, on, sim::Treaty::None, a.world.time_ms()));
        sim::Simulation s(a.world, a.buildings, a.figures);
        ai::State state;
        ai::Engine engine(s, state);
        ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.max_stage = ai::stage::kMain;
        p.strategy.character = character;
        p.strategy.war_target = kHuman;
        p.strategy.war_check_ms = 0;        // a look is due
        p.strategy.war_measure = 1U << 30;  // the target lost much: progress
        engine.war_plan_for(p);
        return p.strategy.war_target == kHuman;
    };
    CHECK(war_left(ai::character::kIndustrialist, true));  // the motive holds
    CHECK(!war_left(ai::character::kIndustrialist, false));
    CHECK(war_left(ai::character::kSettler, false));
    CHECK(war_left(ai::character::kSettler, true));
    CHECK(war_left(ai::character::kIndustrialist, false, true, true));    // declared on it, taken up: goes on
    CHECK(!war_left(ai::character::kIndustrialist, false, false, true));  // its own war, no reason left
    CHECK(!war_left(ai::character::kIndustrialist, false, true));         // the rival keeps its last city
    CHECK(war_left(ai::character::kSettler, false, true));
}

namespace {

/// A computer at home on island 0 and a human on island 1, for the industrialist's treaties and wars
/// (docs/industrialist.md).
struct Treaties : Coast {
    sim::ai::AiPlayer p;

    explicit Treaties(std::uint8_t character, std::uint8_t level = 2) {
        sim::World::GameSettings settings = world.game_settings();
        settings.difficulty = level;
        world.set_game_settings(settings);
        world.island(0).discover(kComputer);
        world.island(1).discover(kComputer);
        world.island(1).explore(kComputer);
        build(kKontor, 28, 14, kComputer, 0);
        build(kKontor, 4, 14, kHuman, 1);
        world.city(0, 0)->inhabitants.assign(1, 400);
        add(kComputer, 40, 28, 0);  // stronger than the rival, short of a war's army
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.max_stage = sim::ai::stage::kMain;
        p.strategy.character = character;
        p.strategy.stances.resize(world.players().size());
        sim::ai::CityPlan plan;
        plan.island = 0;
        plan.city = 0;
        plan.stage = p.max_stage;
        p.plans.push_back(plan);
    }

    template <typename F>
    void run(F&& f) {
        sim::Simulation s(world, buildings, figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        f(engine);
    }

    void war(sim::PlayerId by, sim::PlayerId on) {
        REQUIRE(world.diplomacy().set_peace(world, by, on, sim::Treaty::None, world.time_ms()));
    }

    void trade() {
        REQUIRE(world.diplomacy().set_trade(world, kHuman, kComputer, sim::Treaty::Signed, world.time_ms()));
    }

    [[nodiscard]] const sim::Relation& towards_human() { return world.diplomacy().relation(kComputer, kHuman); }

    /// Water over the west of island 0, so that too little land is free for another city.
    void fill_home() {
        for (std::int32_t y = 0; y < 30; ++y) {
            for (std::int32_t x = 0; x < 22; ++x) {
                if (world.island(0).map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).city ==
                    sim::MapCell::kNoCity) {
                    REQUIRE(world.island(0).map.place(*buildings.by_id(kWater), x, y, 0, 0).ok());
                }
            }
        }
    }
};

}  // namespace

TEST_CASE("ai war plan: an industrialist answers a declared war, on any level, but leaves a rival its last city") {
    namespace ai = sim::ai;
    struct Case {
        std::uint8_t character = ai::character::kIndustrialist;
        sim::PlayerId by = kHuman;   // who declared the war
        std::uint32_t cities = 2;    // the rival's
        std::uint64_t ended_ms = 0;  // its last war
        std::int32_t money = 20'000;
        std::uint8_t level = 1;
    };
    const auto arms = [](const Case& c) {
        Treaties a(c.character, c.level);
        a.world.player(kComputer)->money = c.money;
        if (c.cities > 1) {
            a.build(kKontor, 4, 22, kHuman, 1, 2);
        }
        a.war(c.by, c.by == kHuman ? kComputer : kHuman);
        a.p.strategy.war_ended_ms = c.ended_ms;
        a.run([&](ai::Engine& engine) { engine.war_plan_for(a.p); });
        return a.p.strategy.war_arming;
    };
    CHECK(arms({}));
    CHECK(!arms({.character = ai::character::kSettler}));
    CHECK(!arms({.by = kComputer}));  // its own war is no attack on it
    CHECK(!arms({.cities = 1}));      // no rival is wiped out in revenge
    CHECK(!arms({.ended_ms = 1}));    // answered before: the war ended after the declaration
    CHECK(!arms({.money = 0}));       // solvent first
    CHECK(!arms({.level = 0}));       // the easiest level spares a human, as for every computer
}

TEST_CASE("ai war plan: an industrialist lets an attacker off that offers peace, however angry it is") {
    namespace ai = sim::ai;
    const auto peace = [](std::uint8_t character) {
        Treaties a(character);
        a.build(kKontor, 4, 22, kHuman, 1, 2);
        a.war(kHuman, kComputer);
        a.world.diplomacy().relation(kComputer, kHuman).damage = 400;  // a mood below -100
        a.p.strategy.war_target = kHuman;
        a.p.strategy.war_check_ms = ~std::uint64_t{0};  // no look due
        a.run([&](ai::Engine& engine) {
            engine.war_plan_for(a.p);
            CHECK(a.p.strategy.war_target == kHuman);  // no offer yet
            REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::Offered, 0));
            engine.war_plan_for(a.p);
            engine.diplomacy_for(a.p);
            engine.diplomacy_for(a.p);  // and no new war from the mood that is left
        });
        return a.towards_human().peace;
    };
    CHECK(peace(ai::character::kIndustrialist) == sim::Treaty::Signed);
    CHECK(peace(ai::character::kSettler) == sim::Treaty::Received);
}

TEST_CASE("ai war plan: an industrialist at war asks a second attacker for peace and settles with it later") {
    namespace ai = sim::ai;
    constexpr sim::PlayerId kFirst = 2;  // whom it fights when the human (or a computer) attacks it too
    constexpr std::uint64_t kMinute = 60'000;
    enum class Answer : std::uint8_t { None, Signs, SignsAndAllies, SignsAndAttacks, Asks };
    struct Case {
        std::uint8_t character = ai::character::kIndustrialist;
        sim::PlayerRole role = sim::PlayerRole::Human;  // the second attacker's
        bool declares = true;                           // it attacks, else the computer began that war
        bool before = false;                            // it attacked before the first war began
        Answer answer = Answer::None;                   // to the peace offered
        std::uint32_t cities = 2;                       // its cities
        std::int32_t money = 20'000;                    // when the rest is over
        bool wars = true;                               // Rules::computer_wars
        std::uint8_t level = 2;
        std::uint64_t rest = 31;  // minutes since the first war
    };
    struct Result {
        sim::Treaty offer;    // towards the second attacker during the first war
        bool remembered;      // after the first war
        bool fights;          // after the rest
        bool settled = true;  // forgotten once that war is over too
    };
    const auto play = [&](const Case& c) {
        Treaties a(c.character, c.level);
        std::vector<sim::Player> players = a.world.players();
        players[kHuman].role = c.role;
        players.push_back(players[kComputer]);
        a.world.set_players(players);
        a.p.strategy.stances.resize(players.size());
        sim::Balance balance = a.world.balance();
        balance.ai_war_units = 1;
        a.world.set_balance(balance);
        a.build(kKontor, 4, 26, kFirst, 1, 3);
        // A city its soldiers and a ship could take (war_target_in_reach).
        a.build(kMarket, 10, 14, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        a.world.add_ship(ship);
        if (c.cities > 1) {
            a.build(kKontor, 4, 22, kHuman, 1, 2);
        }
        sim::Rules rules;
        rules.computer_wars = c.wars;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        ai::State state;
        ai::Engine engine(s, state);
        sim::Diplomacy& d = a.world.diplomacy();
        ai::Strategy& st = a.p.strategy;
        const auto treaty = [&](sim::Treaty v) {
            REQUIRE(d.set_peace(a.world, kHuman, kComputer, v, a.world.time_ms()));
        };
        const auto second_war = [&] {
            c.declares ? a.war(kHuman, kComputer) : a.war(kComputer, kHuman);
            d.relation(kComputer, kHuman).damage = 400;  // a mood below -100
        };
        a.world.set_time_ms(60 * kMinute);
        if (c.before) {
            second_war();
        }
        a.world.set_time_ms(61 * kMinute);
        a.war(kFirst, kComputer);
        st.war_target = kFirst;
        st.war_since_ms = a.world.time_ms();
        st.war_check_ms = ~std::uint64_t{0};
        a.world.set_time_ms(62 * kMinute);
        if (!c.before) {
            second_war();
        }
        engine.diplomacy_for(a.p);
        engine.war_plan_for(a.p);
        Result r{a.towards_human().peace, false, false};
        CHECK(st.war_target == kFirst);  // one war at a time
        CHECK(d.relation(kComputer, kFirst).peace == sim::Treaty::None);
        const bool signs = c.answer != Answer::None && c.answer != Answer::Asks;
        if (signs) {
            treaty(sim::Treaty::Signed);
            engine.diplomacy_for(a.p);
            engine.war_plan_for(a.p);
            CHECK(a.towards_human().peace == sim::Treaty::Signed);  // it holds during the first war
            CHECK(st.war_target == kFirst);
        }
        a.world.set_time_ms(120 * kMinute);
        engine.end_war_for(a.p);
        r.remembered = st.grievances == std::vector<sim::PlayerId>{kHuman};
        CHECK((r.remembered || st.grievances.empty()));
        if (c.answer == Answer::Asks) {
            treaty(sim::Treaty::None);
            treaty(sim::Treaty::Offered);
        } else if (c.answer == Answer::SignsAndAllies) {
            d.relation(kComputer, kHuman).alliance = sim::Treaty::Signed;
            d.relation(kHuman, kComputer).alliance = sim::Treaty::Signed;
        } else if (c.answer == Answer::SignsAndAttacks) {
            treaty(sim::Treaty::None);
        }
        a.world.set_time_ms((120 + c.rest) * kMinute);
        a.world.player(kComputer)->money = c.money;
        engine.war_plan_for(a.p);
        r.fights = st.war_target == kHuman;
        CHECK((r.fights || (st.war_target == sim::kNoPlayer && !st.war_arming)));
        if (signs && !r.fights) {  // not ready: no word broken
            CHECK(a.towards_human().peace == sim::Treaty::Signed);
        }
        if (r.fights) {
            CHECK(a.towards_human().peace == sim::Treaty::None);
            engine.end_war_for(a.p);
            r.settled = st.grievances.empty();
            a.world.set_time_ms(a.world.time_ms() + 31 * kMinute);
            engine.war_plan_for(a.p);
            CHECK(st.war_target == sim::kNoPlayer);  // once is enough
        }
        return r;
    };
    const auto check = [&](const Case& c, sim::Treaty offer, bool remembered, bool fights) {
        const Result r = play(c);
        CHECK(r.offer == offer);
        CHECK(r.remembered == remembered);
        CHECK(r.fights == fights);
        CHECK(r.settled);
    };
    constexpr auto kOffered = sim::Treaty::Offered;
    for (const auto role : {sim::PlayerRole::Human, sim::PlayerRole::Computer}) {
        check({.role = role}, kOffered, true, true);
        check({.role = role, .before = true}, kOffered, true, true);  // two attackers from the start
        check({.character = ai::character::kSettler, .role = role}, sim::Treaty::None, false, false);
        // It asks for peace in a war it began as well, but has nothing to settle.
        check({.role = role, .declares = false}, kOffered, false, false);
        // A signed peace holds only until it is ready to fight again; an ally is left alone.
        check({.role = role, .answer = Answer::Signs}, kOffered, true, true);
        check({.role = role, .answer = Answer::Signs, .rest = 29}, kOffered, true, false);
        check({.role = role, .answer = Answer::Signs, .cities = 1}, kOffered, true, false);
        check({.role = role, .answer = Answer::Signs, .money = 0}, kOffered, true, false);
        check({.role = role, .answer = Answer::SignsAndAllies}, kOffered, true, false);
        check({.role = role, .answer = Answer::SignsAndAttacks}, kOffered, true, true);
        check({.role = role, .answer = Answer::Asks}, kOffered, true, false);  // let off
        check({.role = role, .rest = 29}, kOffered, true, false);              // no second war at once
        check({.role = role, .cities = 1}, kOffered, true, false);             // nobody loses the last city
        check({.role = role, .money = 0}, kOffered, true, false);              // solvent first
    }
    // The rule and the easiest level keep their word.
    check({.role = sim::PlayerRole::Computer, .wars = false}, kOffered, true, false);
    check({.role = sim::PlayerRole::Computer, .answer = Answer::Signs, .wars = false}, kOffered, true, false);
    check({.answer = Answer::Signs, .level = 0}, kOffered, true, false);
    check({.wars = false}, kOffered, true, true);
    check({.level = 0}, kOffered, true, false);
    check({.role = sim::PlayerRole::Computer, .level = 0}, kOffered, true, true);
}

TEST_CASE("ai diplomacy: an industrialist declares no war from its mood and keeps its trade") {
    namespace ai = sim::ai;
    const auto after = [](std::uint8_t character) {
        Treaties a(character);
        a.trade();
        a.world.diplomacy().relation(kComputer, kHuman).damage = 400;
        a.run([&](ai::Engine& engine) { engine.diplomacy_for(a.p); });
        return std::pair{a.towards_human().peace, a.towards_human().trade};
    };
    CHECK(after(ai::character::kIndustrialist) == std::pair(sim::Treaty::Signed, sim::Treaty::Signed));
    CHECK(after(ai::character::kSettler) == std::pair(sim::Treaty::None, sim::Treaty::None));
}

TEST_CASE("ai diplomacy: an industrialist reopens trade once peace is signed, not after a cancelled treaty") {
    namespace ai = sim::ai;
    enum class Ended : std::uint8_t { Never, ByWar, ByPartner };
    const auto trade = [](std::uint8_t character, Ended ended) {
        Treaties a(character);
        a.world.city(1, 1)->inhabitants.assign(1, 20);  // too small a partner for the other computers
        sim::Diplomacy& d = a.world.diplomacy();
        if (ended != Ended::Never) {
            a.trade();
        }
        if (ended == Ended::ByWar) {
            a.war(kHuman, kComputer);
            REQUIRE(d.set_peace(a.world, kHuman, kComputer, sim::Treaty::Offered, 0));
            REQUIRE(d.set_peace(a.world, kComputer, kHuman, sim::Treaty::Signed, 0));
        } else if (ended == Ended::ByPartner) {
            REQUIRE(d.set_trade(a.world, kHuman, kComputer, sim::Treaty::None, 0));
        }
        a.run([&](ai::Engine& engine) { engine.diplomacy_for(a.p); });
        return a.towards_human().trade;
    };
    CHECK(trade(ai::character::kIndustrialist, Ended::Never) == sim::Treaty::Offered);
    CHECK(trade(ai::character::kIndustrialist, Ended::ByWar) == sim::Treaty::Offered);
    CHECK(trade(ai::character::kIndustrialist, Ended::ByPartner) == sim::Treaty::None);
    CHECK(trade(ai::character::kSettler, Ended::Never) == sim::Treaty::None);
    CHECK(trade(ai::character::kSettler, Ended::ByWar) == sim::Treaty::None);
}

TEST_CASE("ai strategy: an industrialist shares its island with a trading partner while there is room") {
    namespace ai = sim::ai;
    struct Case {
        std::uint8_t character = ai::character::kIndustrialist;
        bool trade = true;
        bool full = false;
        bool attacked = false;
    };
    struct Result {
        std::uint8_t stance;
        bool arms;
        sim::DiplomacyNotice::Kind answer;
    };
    const auto look = [](const Case& c) {
        Treaties a(c.character);
        a.build(kKontor, 28, 22, kHuman, 0, 1);  // a second city on the small home island
        sim::Diplomacy& d = a.world.diplomacy();
        if (c.attacked) {
            a.war(kHuman, kComputer);
            REQUIRE(d.set_peace(a.world, kHuman, kComputer, sim::Treaty::Offered, 0));
            REQUIRE(d.set_peace(a.world, kComputer, kHuman, sim::Treaty::Signed, 0));
        }
        if (c.trade) {
            a.trade();
        }
        if (c.full) {
            a.fill_home();
        }
        sim::Simulation s(a.world, a.buildings, a.figures);
        ai::State state;
        state.players.push_back(a.p);
        ai::Engine engine(s, state);
        const std::uint64_t before = d.notices().total();
        engine.founding_query(kHuman, 0);
        const auto notices = d.notices().since(before);
        REQUIRE(notices.size() == 1);
        engine.plan_strategy_for(a.p);
        return Result{a.p.strategy.stances[kHuman], a.p.strategy.war_arming, notices.front().kind};
    };
    using Kind = sim::DiplomacyNotice::Kind;
    const Result partner = look({});
    CHECK(partner.stance == ai::stance::kPartner);
    CHECK(!partner.arms);
    CHECK(partner.answer == Kind::FoundingTolerated);
    const Result stranger = look({.trade = false});
    CHECK(stranger.stance == ai::stance::kHostile);
    CHECK(!stranger.arms);  // room is left: no reason for a war
    CHECK(stranger.answer == Kind::FoundingProtest);
    CHECK(look({.attacked = true}).answer == Kind::FoundingProtest);  // it remembers the attack
    const Result crowded = look({.full = true});
    CHECK(crowded.stance == ai::stance::kHostile);
    CHECK(crowded.arms);  // its capital needs the land
    CHECK(crowded.answer == Kind::FoundingProtest);
    const Result settler = look({.character = ai::character::kSettler});
    CHECK(settler.stance == ai::stance::kHostile);
    CHECK(settler.answer == Kind::FoundingProtest);
    CHECK(!look({.character = ai::character::kSettler, .full = true}).arms);
}

TEST_CASE("ai war plan: an ally's war neither starts nor prolongs an industrialist's, only its own reason does") {
    namespace ai = sim::ai;
    constexpr sim::PlayerId kAlly = 2;
    struct Case {
        std::uint8_t character = ai::character::kIndustrialist;
        bool reason = false;      // the human holds land on the capital's full island
        bool asked = true;        // the ally fights the human and asked for help
        bool at_war = false;      // the computer fights the human already, and a look is due
        std::uint32_t units = 1;  // what a war's army takes
    };
    const auto fights = [](const Case& c) {
        Treaties a(c.character);
        std::vector<sim::Player> players = a.world.players();
        players.push_back(players[kComputer]);
        a.world.set_players(players);
        sim::Balance balance = a.world.balance();
        balance.ai_war_units = c.units;
        a.world.set_balance(balance);
        if (c.reason) {
            a.build(kKontor, 28, 22, kHuman, 0, 1);
            a.fill_home();
        }
        sim::Diplomacy& d = a.world.diplomacy();
        d.relation(kComputer, kAlly).alliance = sim::Treaty::Signed;
        d.relation(kAlly, kComputer).alliance = sim::Treaty::Signed;
        d.relation(kComputer, kAlly).trust = sim::kTrustMax;  // an alliance without trust ends
        if (c.asked) {
            a.war(kHuman, kAlly);
            a.p.strategy.help_asks.emplace_back(std::uint32_t{kAlly} * ai::kHelpKey + kHuman, 0);
        }
        if (c.at_war) {
            a.war(kComputer, kHuman);
            a.p.strategy.war_target = kHuman;
            a.p.strategy.war_measure = 1U << 30;  // the target lost much: progress
        }
        a.run([&](ai::Engine& engine) { engine.plan_strategy_for(a.p); });
        REQUIRE(d.allied(kComputer, kAlly));
        CHECK((a.towards_human().peace == sim::Treaty::None) == (a.p.strategy.war_target == kHuman));
        return a.p.strategy.war_target == kHuman;
    };
    for (const bool at_war : {false, true}) {
        CHECK(!fights({.at_war = at_war}));
        CHECK(fights({.character = ai::character::kSettler, .at_war = at_war}));
        CHECK(fights({.character = ai::character::kConqueror, .at_war = at_war}));
        // With a reason of its own it fights, asked or not.
        CHECK(fights({.reason = true, .at_war = at_war}));
        CHECK(fights({.reason = true, .asked = false, .at_war = at_war}));
    }
    CHECK(!fights({.reason = true, .units = 20}));  // the ask does not replace its army
}

TEST_CASE("ai war plan: an industrialist counts a freed island as its war's gain only when it needs it") {
    namespace ai = sim::ai;
    const auto gains = [](std::uint8_t character, bool wants_spices) {
        Treaties a(character);
        if (wants_spices) {
            assets::ResidentClass settlers;
            settlers.max_per_house = 8;
            settlers.needs.push_back({assets::ware::kSpices, 100});
            a.buildings.set_resident_classes({settlers});
        }
        a.world.island(1).header.fertility = 0xFFFFFFFFU;
        a.add(kComputer, 2 * (60 + 15), 2 * (10 + 15), 1);  // its soldiers razed the city there
        sim::Simulation s(a.world, a.buildings, a.figures);
        ai::State state;
        state.players.push_back(a.p);
        ai::Engine engine(s, state);
        engine.land_freed(1);
        return !state.players.front().strategy.freed_islands.empty();
    };
    CHECK(!gains(ai::character::kIndustrialist, false));
    CHECK(gains(ai::character::kIndustrialist, true));
    CHECK(gains(ai::character::kSettler, false));
    CHECK(gains(ai::character::kConqueror, false));
}

TEST_CASE("ai war plan: an aggressor whose home was taken ends its war at the next look") {
    // Review round 4: without a home the food check was skipped and the war went on.
    const auto war_left = [](std::uint8_t character) {
        Coast a;
        a.world.player(kComputer)->money = 20'000;
        a.build(kKontor, 28, 14, kComputer, 0);  // the colony left
        a.build(kKontor, 0, 14, kHuman, 1);      // its home, taken
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 1;
        p.home_city = 1;
        p.strategy.character = character;
        p.strategy.war_target = kHuman;
        p.strategy.war_check_ms = 0;        // a look is due
        p.strategy.war_measure = 1U << 30;  // the target lost much: progress
        engine.war_plan_for(p);
        return p.strategy.war_target == kHuman;
    };
    CHECK(!war_left(sim::ai::character::kAggressor));
    CHECK(war_left(sim::ai::character::kConqueror));
}

TEST_CASE("ai budget: the aggressor founds a colony with less gold than a settler, its plan on the same budget") {
    // The same computer, as a settler and as an aggressor: the least gold in hand its budget
    // founds a colony for room with, and the least its colony plan (and war_settles) takes a colony
    // on with. Its soldiers' upkeep makes a cushion, which the aggressor's budget keeps thinner.
    enum class Check { Room, Plan };
    const auto least_gold = [](std::uint8_t character, Check check) {
        for (std::int32_t money = 0; money <= 20'000; money += 50) {
            Coast a;
            a.world.player(kComputer)->money = money;
            a.build(kKontor, 28, 14, kComputer, 0);
            a.figures = make_figures(false, nullptr, false, "25");
            for (std::int32_t k = 0; k < 8; ++k) {
                a.add(kComputer, 2 * (10 + 26) + k, 2 * (10 + 20), 0);
            }
            sim::Simulation s(a.world, a.buildings, a.figures);
            sim::ai::State state;
            sim::ai::Engine engine(s, state);
            sim::ai::AiPlayer p;
            p.player = kComputer;
            p.strategy.character = character;
            if (check == Check::Room ? engine.room_colony_affordable_for(p) : engine.colony_affordable_for(p)) {
                return money;
            }
        }
        return -1;
    };
    const std::int32_t settler = least_gold(sim::ai::character::kSettler, Check::Room);
    const std::int32_t aggressor = least_gold(sim::ai::character::kAggressor, Check::Room);
    CHECK(settler > 0);
    CHECK(aggressor > 0);
    CHECK(aggressor < settler);
    // It still has the colony's gold in hand and a cushion: more than the land gold. It needs less
    // than the settler by more than the two colony golds differ (3000 - 2000): a thinner cushion.
    CHECK(aggressor > static_cast<std::int32_t>(sim::Balance{}.ai_land_colony_money));
    CHECK(aggressor < settler - 1000);
    // Its colony plan weighs the colony on the same budget: it takes it on with that gold too.
    CHECK(least_gold(sim::ai::character::kAggressor, Check::Plan) == aggressor);
    CHECK(least_gold(sim::ai::character::kSettler, Check::Plan) == settler);
}

TEST_CASE("ai landing: enemy soldiers inside an improved computer's city raise the army it arms to") {
    // Feedback 19 (K7): cavalry burnt a computer's city while it recruited nothing more; the armies
    // elsewhere set its target, the intruders did not. The same soldier just outside the city, in
    // sight all the same, against one on the market.
    const auto target = [](std::int32_t y) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        for (std::int32_t k = 0; k < 4; ++k) {  // its own guard: more than the 1.5 times the human's one soldier
            a.add(kComputer, 2 * (10 + 26) + k, 2 * (10 + 20), 0);
        }
        a.add(kHuman, 2 * (10 + 18), 2 * (10 + y), 0);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        return engine.army_target_for(p);
    };
    CHECK(target(14) > target(18));  // on the market (4 x 3), two tiles below it
}

TEST_CASE("ai landing: a ship fetches soldiers stranded across a river from the enemy, and takes them home") {
    // Feedback 22: nine soldiers stood on a strip of an island across a river from the natives'
    // village they had landed for, for good; nothing fetched them.
    Coast a(0, 3);
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kMarket, 18, 14, kComputer, 0);
    a.build(kKontor, 20, 14, kHuman, 1);
    a.build(kMarket, 20, 6, kHuman, 1);
    for (std::int32_t k = 0; k < 4; ++k) {
        a.build(kHouse, 12 + 3 * k, 22, kHuman, 1);
    }
    for (std::int32_t k = 0; k < 4; ++k) {
        a.add(kComputer, 2 * (60 + 1), 2 * (10 + 10 + 2 * k), 1);  // on the strip west of the river
    }
    sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
    ship.cargo.resize(4);
    a.world.add_ship(ship);
    REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
    a.world.island(1).discover(kComputer);
    sim::Simulation s(a.world, a.buildings, a.figures);
    REQUIRE(a.soldiers_on(kComputer, 1) == 4);
    run(s, 4 * 60'000);
    CHECK(a.soldiers_on(kComputer, 1) == 0);
    CHECK(a.soldiers_on(kComputer, 0) == 4);
}

TEST_CASE("ai landing: a ship takes the soldiers of a won war home (issue 1210)") {
    // With nobody left on the island they were disbanded there, at a cost; without gold they still are.
    for (const std::int32_t money : {20'000, -1}) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.add(kComputer, 2 * (60 + 4), 2 * (10 + 10 + 2 * k), 1);
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        a.world.player(kComputer)->money = money;
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        run(s, 4 * 60'000);
        CHECK(a.soldiers_on(kComputer, 1) == 0);
        CHECK(a.soldiers_on(kComputer, 0) == (money > 0 ? 4 : 0));
    }
}

TEST_CASE("ai landing: soldiers land on no pier whose Kontor alone joins it to the target (issue 984)") {
    // The pier of a second Kontor was the walkable cell nearest the ship. The Kontor counted as a
    // way through, but razed it stays in the way, and the soldiers stood on the pier for good.
    for (const bool pier : {false, true}) {
        Coast a;
        a.build(kKontor, 20, 14, kHuman, 1);
        a.build(kMarket, 20, 6, kHuman, 1);
        if (pier) {
            a.build(kKontor, 1, 22, kHuman, 1);
            for (std::int32_t y = 22; y < 25; ++y) {
                REQUIRE(a.world.island(1).map.place(*a.buildings.by_id(kPier), 0, y, 0, 0, kHuman, 1).ok());
            }
        }
        a.world.add_ship(sim::make_ship("Ship", 58, 33, kShipFigure, kComputer, 2));
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        CHECK(engine.lands_on_target(p, a.world.ships().back(), kHuman) == !pier);
    }
}

TEST_CASE("ai landing: a ship fetches soldiers shut in on the pier of a Kontor they razed (issue 984)") {
    // The soldiers landed on the pier of a second Kontor, the walkable cell nearest the ship, and
    // razed it; the destroyed Kontor behind and the beach beside closed the pier off for good. A city
    // of their own on that island kept the ship from fetching them.
    for (const bool shared : {false, true}) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        if (shared) {
            a.build(kKontor, 27, 2, kComputer, 1, 2);
        }
        a.build(kKontor, 20, 14, kHuman, 1);
        a.build(kMarket, 20, 6, kHuman, 1);
        sim::IslandMap& map = a.world.island(1).map;
        REQUIRE(map.place(*a.buildings.by_id(kKontorDestroyed), 1, 22, 0, 0, kHuman, 1).ok());
        for (std::int32_t y = 22; y < 25; ++y) {
            REQUIRE(map.place(*a.buildings.by_id(kPier), 0, y, 0, 0, kHuman, 1).ok());
        }
        for (std::int32_t k = 0; k < 4; ++k) {
            a.add(kComputer, 2 * 60 + (k & 1), 2 * (10 + 22) + k, 1);  // on the pier
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        REQUIRE(a.soldiers_on(kComputer, 1) == 4);
        run(s, 4 * 60'000);
        CHECK(a.soldiers_on(kComputer, 1) == 0);
        CHECK(a.soldiers_on(kComputer, 0) == 4);
    }
}

TEST_CASE("ai landing: a ready expedition takes four seats before borrowing fewer") {
    const auto choose = [](unsigned ready, unsigned free_holds, unsigned scout_holds, unsigned supply_holds) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        a.world.island(1).discover(kComputer);
        auto settings = a.world.game_settings();
        settings.difficulty = 3;
        a.world.set_game_settings(settings);
        for (unsigned i = 0; i < ready; ++i) {
            a.add(kComputer, 68 + static_cast<int>(i), 56, 0);
        }
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.max_stage = sim::ai::stage::kMain;
        p.strategy.character = sim::ai::character::kAggressor;
        p.strategy.stances.resize(a.world.players().size());
        for (int i = 0; i < 3; ++i) {
            auto ship = sim::make_ship("Transport", 40, 25, kShipFigure, kComputer, 2);
            ship.cannons = i == 2 ? 4 : 0;
            a.world.add_ship(ship);
            sim::ai::ShipNote n;
            n.id = a.world.ships().back().id;
            n.supply = i == 0;
            n.mission = i == 1 ? 10 : 0;
            p.ships.push_back(n);
        }
        sim::Simulation s(a.world, a.buildings, a.figures);
        // Fleet initialization fits every hull to the fixture's four-slot figure.
        a.world.ships()[0].cargo.resize(supply_holds);
        a.world.ships()[1].cargo.resize(scout_holds);
        a.world.ships()[2].cargo.resize(free_holds);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        engine.war_plan_for(p);
        for (std::size_t i = 0; i < p.ships.size(); ++i) {
            if (p.ships[i].mission == sim::ai::kMissionStage) {
                return static_cast<int>(i);
            }
        }
        CHECK(p.ships[1].mission == 10);
        return -1;
    };
    CHECK(choose(4, 4, 4, 4) == 2);  // free warship
    CHECK(choose(4, 2, 4, 4) == 1);  // scout before supply
    CHECK(choose(4, 2, 2, 4) == 0);  // non-urgent supply before half a party
    CHECK(choose(2, 2, 4, 4) == 2);
    CHECK(choose(1, 0, 4, 4) == -1);
}

TEST_CASE("ai landing: surprise expedition against an active rival") {
    // OpenWar: the rival declared war first (on the easiest level too); Again: it ignores the peace
    // offer after the raid; Saved: the game is saved and loaded with the ship under way. Lean: little
    // gold, which still stages; Colony: the same gold kept for a colony under way, which does not.
    // Outpost: the rival's city has a Kontor and no market, nothing a raid goes for; MarketLost: its
    // market is gone before the landing, which is called off.
    enum class Change {
        None,
        Defenders,
        Tribute,
        Passive,
        Easy,
        Hidden,
        Broke,
        Alliance,
        Rival,
        Lost,
        Merchant,
        Castle,
        Tower,
        Scout,
        Supply,
        Urgent,
        Reserved,
        Defence,
        Distant,
        OpenWar,
        Again,
        Saved,
        Lean,
        Colony,
        Funded,
        Short,
        Timeout,
        Floor,
        Outpost,
        MarketLost,
        NoComputerWars
    };
    const auto expedition = [](sim::PlayerRole role, Change change) {
        Coast a;
        const bool deficit =
            change == Change::Funded || change == Change::Short || change == Change::Timeout || change == Change::Floor;
        if (deficit) {
            // Three soldiers aboard cost 75 per minute. Leave 2,000 after ten minutes.
            a.figures = make_figures(false, nullptr, false, "25");
            a.world.player(kComputer)->money = change == Change::Short ? 2749 : 2750;
        }
        const bool borrowed = change == Change::Scout || change == Change::Supply || change == Change::Distant ||
                              change == Change::Urgent || change == Change::Reserved || change == Change::Defence;
        if (change == Change::Tower) {
            a.figures = make_figures(true, "8.0");
        }
        a.world.player(kHuman)->role = role;
        a.world.player(kHuman)->money = 20000;
        if (change == Change::Rival) {
            auto players = a.world.players();
            players.emplace_back();
            players.back().role = role == sim::PlayerRole::Human ? sim::PlayerRole::Computer : sim::PlayerRole::Human;
            a.world.set_players(players);
            a.build(kKontor, 0, 24, 2, 1, 2);
            a.build(kMarket, 6, 26, 2, 1, 2);
            a.add(kHuman, 130, 50, 1);  // the other coast is less defended, whatever the roles
        }
        auto settings = a.world.game_settings();
        settings.difficulty = change == Change::Easy || change == Change::OpenWar ? 0 : 2;
        a.world.set_game_settings(settings);
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        if (change != Change::Outpost) {
            a.build(kMarket, 6, 6, kHuman, 1);
        }
        if (change != Change::Hidden) {
            a.world.island(1).discover(kComputer);
        }
        a.world.add_ship(sim::make_ship("Scout", 58, 12, kShipFigure, kHuman, 2));
        sim::ShipOrder scout;
        scout.player = kHuman;
        scout.ship = a.world.ships().back().id;
        scout.target = sim::Target::position(48, 16);
        sim::Ship ship = sim::make_ship("Transport", 40, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(3);
        if (change == Change::Castle || change == Change::Again) {
            a.build(kKontor, 0, 24, kComputer, 1, 2);
        }
        if (change == Change::Castle) {
            a.build(kCastle, 18, 12, kComputer, 0);
        }
        if (borrowed || change == Change::Merchant || change == Change::Castle) {
            a.add(kComputer, 68, 56, 0);
            a.add(kComputer, change == Change::Distant ? 22 : 69, 56, 0);
        } else {
            ship.cannons = 4;
            for (auto& hold : ship.cargo) {
                hold.ware = assets::unit_ware(kSword);
                hold.amount = sim::kHoldCapacity;
            }
        }
        a.world.add_ship(ship);
        sim::Rules rules;
        rules.computer_wars = change != Change::NoComputerWars;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        REQUIRE(s.execute(scout).accepted);
        const bool open = change == Change::OpenWar;
        if (open) {
            REQUIRE(
                s.execute(sim::DiplomacyOrder{kHuman, kComputer, sim::DiplomacyOrder::Kind::Peace, sim::Treaty::None})
                    .accepted);
        }
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        if (change == Change::Castle) {
            p.home_island = 1;
            p.home_city = 2;
            p.castle_island = 0;
            p.castles.push_back({18, 12, 28, 14});
        }
        p.max_stage = sim::ai::stage::kMain;
        p.strategy.character = sim::ai::character::kAggressor;
        p.strategy.stances.resize(a.world.players().size());
        if (change == Change::Lean || change == Change::Colony) {
            a.world.player(kComputer)->money = 1500;
            p.settle.active = change == Change::Colony;
        }
        if (borrowed) {
            sim::ai::ShipNote n;
            n.id = a.world.ships().back().id;
            n.mission = change == Change::Scout ? 10 : change == Change::Defence ? 1 : 0;
            n.supply = change == Change::Supply || change == Change::Urgent;
            if (n.supply) {
                auto& route = a.world.ships().back().route;
                route.active = true;
                route.stops[0].target = sim::Target::city_of(0, 0);
                if (change == Change::Urgent) {
                    route.stops[0].entries[0] = {a.buildings.materials().tools, true, 32};
                }
            }
            p.ships.push_back(n);
            if (change == Change::Reserved) {
                p.settle.plan_ship = n.id;
            }
        }
        p.strategy.war_arming = deficit;
        for (unsigned i = 1; i <= 30; ++i) {
            a.world.set_time_ms(i * 30'000);
            engine.war_plan_for(p);
            if (!p.ships.empty() && p.ships.front().mission == sim::ai::kMissionStage) {
                break;
            }
        }
        CHECK(a.world.diplomacy().hostile(kComputer, kHuman) == open);
        CHECK(p.strategy.war_target == sim::kNoPlayer);
        if (deficit) {
            CHECK(!p.strategy.war_arming);
            CHECK(!engine.conquest_ready_for(p));
        }
        if (change == Change::Short) {
            CHECK(p.ships.empty() || p.ships.front().mission == 0);
            CHECK(p.strategy.raid_until_ms == 0);
            return;
        }
        if (change == Change::Defence || change == Change::Reserved || change == Change::Urgent ||
            change == Change::Distant) {
            REQUIRE(!p.ships.empty());
            CHECK(p.ships.front().mission == (change == Change::Defence ? 1 : 0));
            return;
        }
        if (change == Change::Hidden || change == Change::Colony || change == Change::Outpost ||
            (change == Change::Easy && role == sim::PlayerRole::Human) ||
            (change == Change::NoComputerWars && role == sim::PlayerRole::Computer)) {
            CHECK(p.ships.empty() || p.ships.front().mission == 0);
            return;
        }
        REQUIRE(!p.ships.empty());
        REQUIRE(p.ships.front().mission == sim::ai::kMissionStage);
        if (deficit) {
            REQUIRE(p.strategy.raid_until_ms == a.world.time_ms() + 600'000);
            if (change == Change::Timeout) {
                a.world.set_time_ms(a.world.time_ms() + 240'000);
                engine.run_missions(p);
                CHECK(p.ships.front().mission == 2);
                CHECK(!a.world.diplomacy().hostile(kComputer, kHuman));
                // Once back, another relaxed order must wait, but a funded one can use the ship.
                p.ships.front().mission = 0;
                engine.war_plan_for(p);
                CHECK(p.ships.front().mission == 0);
                a.world.player(kComputer)->money = 100'000;
                for (int i = 0; i < 10 && p.ships.front().mission == 0; ++i) {
                    a.world.set_time_ms(a.world.time_ms() + 30'000);
                    engine.war_plan_for(p);
                }
                CHECK(p.ships.front().mission == sim::ai::kMissionStage);
                CHECK(p.strategy.raid_until_ms == 0);
                return;
            }
        }
        if (borrowed || change == Change::Merchant || change == Change::Castle) {
            CHECK(!p.ships.front().supply);
            CHECK(!a.world.ships().back().route.active);
            CHECK(a.world.ships().back().order == sim::Target::city_of(0, 0));
            CHECK(a.world.ships().back().cannons == 0);
            if (change == Change::Merchant) {
                // Out of boarding range, but still gathering at this port. Neither a different
                // rally nor an exhausted counter should keep the ship waiting.
                auto& transport = a.world.ships().back();
                transport.target = {};
                transport.motion = {};
                for (auto& u : a.world.soldiers()) {
                    u.place_cell(22, 56);
                    u.target = sim::Target::spot(77, 49);
                }
                auto& n = p.ships.front();
                n.counter = 2;
                engine.run_missions(p);
                REQUIRE(n.mission == sim::ai::kMissionStage);
                CHECK(n.counter == 1);
                if (role == sim::PlayerRole::Computer) {
                    engine.run_missions(p);
                    CHECK(n.counter == 0);
                } else {
                    for (auto& u : a.world.soldiers()) {
                        u.target = sim::Target::spot(23, 55);
                    }
                }
                engine.run_missions(p);
                CHECK(n.mission == 2);
                CHECK(!a.world.diplomacy().hostile(kComputer, kHuman));
            }
            return;
        }
        if (change == Change::Rival) {
            CHECK((p.ships.front().param >> 24) == 2);
            return;
        }
        if (change == Change::Lean) {
            return;
        }
        // Complete the two voyages at their ordered destinations. Unloading and diplomacy use real orders.
        auto& transport = a.world.ships().back();
        transport.target = {};
        transport.motion = {};
        engine.run_missions(p);
        REQUIRE(p.ships.front().mission == sim::ai::kMissionSurprise);
        CHECK(a.world.diplomacy().hostile(kComputer, kHuman) == open);
        if (change == Change::Saved || deficit) {
            const auto version = deficit ? sim::ai::kStateWithRaidDeadline : sim::ai::kStateWithRaid;
            state.players = {p};
            annokit::core::ByteWriter out;
            sim::ai::Saver saver(out, version);
            saver(state);
            const std::vector<std::uint8_t> bytes = out.take();
            annokit::core::ByteReader in(bytes);
            sim::StateIn reader(in);
            sim::ai::State loaded;
            sim::ai::Loader loader(reader, version);
            loader(loaded);
            REQUIRE(reader.ok());
            REQUIRE(loaded.players.size() == 1);
            REQUIRE(loaded.players[0].ships.size() == p.ships.size());
            CHECK(loaded.players[0].ships.front().mission == sim::ai::kMissionSurprise);
            CHECK(loaded.players[0].ships.front().param == p.ships.front().param);
            CHECK(loaded.players[0].strategy.raid_until_ms == p.strategy.raid_until_ms);
            p = loaded.players[0];
            state.players.clear();
        }
        transport.x = static_cast<std::uint16_t>(transport.order.x);
        transport.y = static_cast<std::uint16_t>(transport.order.y);
        transport.target = {};
        transport.motion = {};
        a.world.set_time_ms(a.world.time_ms() + 30'000);
        if (change == Change::Tower) {
            a.build(kTower, 5, 6, kHuman, 1);
            sim::Tower tower;
            tower.owner = kHuman;
            tower.island = 1;
            tower.x = 5;
            tower.y = 6;
            tower.figure = 38;
            a.world.towers().push_back(tower);
        } else if (change == Change::Lost) {
            a.world.city(1, 1)->owner = kComputer;
        } else if (change == Change::Defenders) {
            for (int i = 0; i < 3; ++i) {
                a.add(kHuman, 130 + i, 50, 1);
            }
        } else if (change == Change::Tribute) {
            sim::DiplomacyOrder o{kHuman, kComputer, sim::DiplomacyOrder::Kind::Tribute};
            o.gold = 10'000;
            REQUIRE(s.execute(o).accepted);
        } else if (change == Change::Passive) {
            a.world.player(kComputer)->scenario.flags = sim::scenario_flag::kPassive;
        } else if (change == Change::Floor) {
            a.world.player(kComputer)->money = 2749;
        } else if (change == Change::Broke) {
            a.world.player(kComputer)->money = -1;
        } else if (change == Change::MarketLost) {
            REQUIRE(a.world.remove_production(1, 6, 6).has_value());
        } else if (change == Change::Alliance) {
            using Order = sim::DiplomacyOrder;
            REQUIRE(s.execute(Order{kHuman, kComputer, Order::Kind::Alliance, sim::Treaty::Offered}).accepted);
            REQUIRE(s.execute(Order{kComputer, kHuman, Order::Kind::Alliance, sim::Treaty::Signed}).accepted);
        }
        engine.run_missions(p);
        if (change != Change::None && change != Change::Easy && change != Change::OpenWar && change != Change::Again &&
            change != Change::Saved && change != Change::Funded && change != Change::NoComputerWars) {
            CHECK(!a.world.diplomacy().hostile(kComputer, kHuman));
            CHECK(a.soldiers_on(kComputer, 1) == 0);
            CHECK(p.ships.front().mission == 2);
            return;
        }
        CHECK(a.world.diplomacy().hostile(kComputer, kHuman));
        CHECK(a.soldiers_on(kComputer, 1) == 3);
        CHECK(p.strategy.war_target == kHuman);
        CHECK(p.strategy.war_since_ms == a.world.time_ms());
        REQUIRE(p.strategy.raid);
        if (deficit) {
            CHECK(p.strategy.war_check_ms == p.strategy.raid_until_ms);
            a.world.player(kComputer)->money = 1999;
            engine.war_plan_for(p);
            CHECK(p.strategy.war_target == sim::kNoPlayer);
            CHECK(p.strategy.raid_until_ms == 0);
            return;
        }
        a.world.set_time_ms(p.strategy.war_check_ms);
        engine.war_plan_for(p);
        CHECK(p.strategy.war_target == sim::kNoPlayer);
        CHECK(a.world.diplomacy().relation(kComputer, kHuman).peace == sim::Treaty::Offered);
        if (change != Change::Again) {
            return;
        }
        // The rival never signs: once the rest is over the aggressor comes again, without a new declaration.
        transport.x = 40;
        transport.y = 25;
        transport.target = {};
        transport.motion = {};
        for (auto& hold : transport.cargo) {
            hold.ware = assets::unit_ware(kSword);
            hold.amount = sim::kHoldCapacity;
        }
        p.ships.front().mission = 0;
        const std::uint64_t ended = a.world.time_ms();
        for (unsigned i = 1; i <= 60; ++i) {
            a.world.set_time_ms(ended + i * 30'000);
            engine.war_plan_for(p);
            if (p.ships.front().mission == sim::ai::kMissionStage) {
                break;
            }
        }
        REQUIRE(p.ships.front().mission == sim::ai::kMissionStage);
        CHECK(a.world.time_ms() - ended >= 15 * 60'000);  // the rest on the third level
        CHECK((p.ships.front().param >> 24) == kHuman);
        CHECK(a.world.diplomacy().relation(kComputer, kHuman).peace == sim::Treaty::Offered);

        // The first landing is still on the shared island. With its market gone, the party left
        // after the raid goes for the rival's Kontor (issue 979), and so does a conquest.
        REQUIRE(a.world.diplomacy().hostile(kComputer, kHuman));
        REQUIRE(p.strategy.war_target == sim::kNoPlayer);
        for (auto& pr : a.world.productions()) {
            if (pr.island == 1 && pr.x == 6 && pr.y == 6) {
                pr.used = false;
            }
        }
        const auto targets_kontor = [&] {
            (void)engine.run_attack_orders(p, 1, {kHuman});
            return std::ranges::any_of(a.world.soldiers(), [](const sim::Soldier& u) {
                return u.owner == kComputer && u.island == 1 && u.target.kind == sim::Target::Kind::Building;
            });
        };
        CHECK(targets_kontor());
        p.strategy.war_target = kHuman;
        REQUIRE(!p.strategy.raid);
        CHECK(targets_kontor());
    };
    for (const auto role : {sim::PlayerRole::Human, sim::PlayerRole::Computer}) {
        for (auto change :
             {Change::None,          Change::Defenders, Change::Tribute,  Change::Passive,  Change::Easy,
              Change::Hidden,        Change::Broke,     Change::Alliance, Change::Rival,    Change::Lost,
              Change::Scout,         Change::Supply,    Change::Urgent,   Change::Reserved, Change::Defence,
              Change::Distant,       Change::Merchant,  Change::Castle,   Change::Tower,    Change::OpenWar,
              Change::Again,         Change::Saved,     Change::Lean,     Change::Colony,   Change::Funded,
              Change::Short,         Change::Timeout,   Change::Floor,    Change::Outpost,  Change::MarketLost,
              Change::NoComputerWars}) {
            expedition(role, change);
        }
    }
}

TEST_CASE("ai landing: an aggressor's conquest sends follow-up attacks, its raid does not, against either role") {
    const auto follows = [](sim::PlayerRole role, bool raid) {
        Coast a;
        a.world.player(kHuman)->role = role;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        a.world.add_ship(ship);
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        a.world.set_time_ms(1'000'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.strategy.character = sim::ai::character::kAggressor;
        p.strategy.war_target = kHuman;
        p.strategy.raid = raid;
        sim::ai::ShipNote n;
        n.id = a.world.ships().back().id;
        p.ships.push_back(n);
        REQUIRE(engine.attack_ok_for(p, *a.world.city(1, 1)));
        for (std::size_t i = 0; i < a.world.cities().size(); ++i) {
            engine.target_scan_for(p);
        }
        return p.ships.front().mission == 5;
    };
    for (const auto role : {sim::PlayerRole::Human, sim::PlayerRole::Computer}) {
        CHECK(follows(role, false));
        CHECK(!follows(role, true));
    }
}

TEST_CASE("ai landing: of an enemy team's cities the biggest it can take is attacked before an outpost") {
    // One attack runs at a time: the outposts, each in turn, left the enemy's cities be to the end.
    for (const bool teams : {false, true}) {
        Coast a;
        a.world.player(kHuman)->role = sim::PlayerRole::Computer;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        for (const std::int32_t city : {1, 2}) {
            const std::int32_t y = 16 * (city - 1);
            a.build(kKontor, 0, y + 6, kHuman, 1, city);
            a.build(kMarket, 6, y + 1, kHuman, 1, city);
            for (std::int32_t k = 0; k < 4 * city; ++k) {
                a.build(kHouse, 12 + 3 * (k % 4), y + 2 + 3 * (k / 4), kHuman, 1, city);
            }
        }
        a.world.island(1).discover(kComputer);
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        a.world.add_ship(ship);
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.player(kHuman)->team = teams ? 1 : 0;
        a.world.player(kComputer)->team = teams ? 2 : 0;
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.strategy.war_target = kHuman;
        sim::ai::ShipNote n;
        n.id = a.world.ships().back().id;
        p.ships.push_back(n);
        engine.target_scan_for(p);  // the city after the first: the outpost
        REQUIRE(p.ships.front().mission == 5);
        CHECK((p.ships.front().param & 0xFFU) == (teams ? 2U : 1U));
    }
}

TEST_CASE("ai landing: an attack that may start does, whatever ship comes home and however small the ships") {
    // It chose an unguarded city for half an hour while its one ship took three soldiers, and waited
    // for each ship on its way home.
    const auto attackers = [](std::size_t holds, std::size_t free, bool coming, bool press) {
        Coast a;
        a.figures.get(kShipFigure)->ship.cargo_slots = static_cast<std::uint8_t>(holds);
        a.world.player(kHuman)->role = sim::PlayerRole::Computer;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        for (std::int32_t k = 0; k < 9; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k % 6, 2 * (10 + 18) + k / 6, 0);
        }
        for (std::size_t k = 0; k < free + (coming ? 1U : 0U); ++k) {
            sim::Ship ship =
                sim::make_ship("Ship", 41, 15 + 4 * static_cast<std::uint32_t>(k), kShipFigure, kComputer, 2);
            ship.cargo.resize(holds);
            ship.cannons = 4;
            a.world.add_ship(ship);
        }
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.player(kHuman)->team = 1;
        a.world.player(kComputer)->team = 2;
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.strategy.war_target = kHuman;
        p.strategy.stances.assign(2, 0);
        if (press) {
            p.strategy.stances[kHuman] = sim::ai::stance::kPressure;
        }
        for (const sim::Ship& ship : a.world.ships()) {
            sim::ai::ShipNote n;
            n.id = ship.id;
            p.ships.push_back(n);
        }
        if (coming) {
            p.ships.back().mission = 2;
            a.world.ships().back().order = sim::Target::city_of(0, 0);
        }
        engine.target_scan_for(p);
        return std::ranges::count(p.ships, std::uint8_t{5}, &sim::ai::ShipNote::mission);
    };
    CHECK(attackers(4, 1, false, true) == 1);
    CHECK(attackers(4, 1, true, true) == 1);   // the other comes home
    CHECK(attackers(4, 1, true, false) == 0);  // as before without the pressure
    CHECK(attackers(3, 2, false, true) == 2);  // two small ones together
    CHECK(attackers(3, 1, false, true) == 0);
}

TEST_CASE("ai landing: an aggressor arms against the strongest rival of either role, more on harder levels") {
    const auto target = [](sim::PlayerRole role, std::uint8_t level, std::int32_t money = 20000, bool colony = false) {
        Coast a;
        a.world.player(kHuman)->role = role;
        a.world.player(kComputer)->money = money;
        auto settings = a.world.game_settings();
        settings.difficulty = level;
        a.world.set_game_settings(settings);
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        for (std::int32_t k = 0; k < 4; ++k) {  // the rival's soldiers, in sight beside its market
            a.add(kHuman, 2 * (10 + 18) + k, 2 * (10 + 18), 0);
        }
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.strategy.character = sim::ai::character::kAggressor;
        p.settle.active = colony;
        // Gold kept for a colony under way is not the army's: the same cash with the reserve above it.
        if (colony) {
            a.world.player(kComputer)->money = money + static_cast<std::int32_t>(engine.reserved_for(p));
        }
        return engine.army_target_for(p);
    };
    CHECK(target(sim::PlayerRole::Human, 0) > 0);
    CHECK(target(sim::PlayerRole::Human, 3) > target(sim::PlayerRole::Human, 0));
    CHECK(target(sim::PlayerRole::Human, 0) == target(sim::PlayerRole::Computer, 0));
    CHECK(target(sim::PlayerRole::Human, 3) == target(sim::PlayerRole::Computer, 3));
    // Below the war reserve it arms only to the rivals' share: no arms race into debt.
    CHECK(target(sim::PlayerRole::Human, 3, 500) < target(sim::PlayerRole::Human, 3));
    CHECK(target(sim::PlayerRole::Human, 3, 500) == target(sim::PlayerRole::Computer, 3, 500));
    // Colony gold on top does not make it solvent: 500 left above the reserve arms as 500 alone.
    CHECK(target(sim::PlayerRole::Human, 3, 500, true) == target(sim::PlayerRole::Human, 3, 500));
    CHECK(target(sim::PlayerRole::Human, 3, 20000, true) == target(sim::PlayerRole::Human, 3));
}

TEST_CASE("ai landing: an aggressor prefers the dominant of two open coasts, whichever role holds it") {
    // Two undefended cities on the same island, of two rivals: the one with the larger known power
    // (inhabitants and cities, war_measure) is the target, human or computer, either way round.
    // `lead`: the dominant city's inhabitants (the other has 300 or 600); `guard`: one soldier of
    // the dominant rival in sight beside its city, 100 s of sailing in the score.
    const auto target = [](sim::PlayerRole first, bool first_dominant, std::uint32_t lead = 900, bool guard = false,
                           std::uint32_t other = 300) {
        Coast a;
        a.world.player(kHuman)->role = first;
        auto players = a.world.players();
        players.emplace_back();
        players.back().role = first == sim::PlayerRole::Human ? sim::PlayerRole::Computer : sim::PlayerRole::Human;
        a.world.set_players(players);
        constexpr sim::PlayerId kOther = 2;
        auto settings = a.world.game_settings();
        settings.difficulty = 2;
        a.world.set_game_settings(settings);
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        a.build(kKontor, 0, 24, kOther, 1, 2);
        a.build(kMarket, 6, 26, kOther, 1, 2);
        a.world.city(1, 1)->inhabitants = {first_dominant ? lead : other};
        a.world.city(1, 2)->inhabitants = {first_dominant ? other : lead};
        if (guard) {
            a.add(first_dominant ? kHuman : kOther, 2 * (60 + 8), 2 * (10 + (first_dominant ? 8 : 26)), 1);
        }
        a.world.island(1).discover(kComputer);
        sim::Ship ship = sim::make_ship("Transport", 40, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(3);
        ship.cannons = 4;
        for (auto& hold : ship.cargo) {
            hold.ware = assets::unit_ware(kSword);
            hold.amount = sim::kHoldCapacity;
        }
        a.world.add_ship(ship);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.max_stage = sim::ai::stage::kMain;
        p.strategy.character = sim::ai::character::kAggressor;
        p.strategy.stances.resize(a.world.players().size());
        for (unsigned i = 1; i <= 30 && (p.ships.empty() || p.ships.front().mission == 0); ++i) {
            a.world.set_time_ms(i * 30'000);
            engine.war_plan_for(p);
        }
        REQUIRE(!p.ships.empty());
        REQUIRE(p.ships.front().mission == sim::ai::kMissionStage);
        return static_cast<sim::PlayerId>(p.ships.front().param >> 24);
    };
    for (const auto role : {sim::PlayerRole::Human, sim::PlayerRole::Computer}) {
        CHECK(target(role, true) == kHuman);
        CHECK(target(role, false) == 2);
        // A clear lead (900 against 300) outweighs a guard; a close race (610 against 600) does not:
        // the bonus follows the lead, and the unguarded coast is taken.
        CHECK(target(role, true, 900, true) == kHuman);
        CHECK(target(role, false, 900, true) == 2);
        CHECK(target(role, true, 610, true, 600) == 2);
        CHECK(target(role, false, 610, true, 600) == kHuman);
    }
}

TEST_CASE("ai landing: an aggressor's dominance bonus follows the rival's lead over the average known power") {
    const auto bonus = [](std::uint32_t first, std::uint32_t second, sim::PlayerRole role) {
        Coast a;
        a.world.player(kHuman)->role = role;
        auto players = a.world.players();
        players.emplace_back();
        players.back().role = sim::PlayerRole::Computer;
        a.world.set_players(players);
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kKontor, 0, 24, 2, 1, 2);
        a.world.city(1, 1)->inhabitants = {first};
        a.world.city(1, 2)->inhabitants = {second};
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.strategy.character = sim::ai::character::kAggressor;
        return std::pair{engine.dominance_bonus_for(p, kHuman), engine.dominance_bonus_for(p, 2)};
    };
    using Bonus = std::pair<std::int64_t, std::int64_t>;
    const auto is = [](const Bonus& got, std::int64_t first, std::int64_t second) {
        return got.first == first && got.second == second;
    };
    for (const auto role : {sim::PlayerRole::Human, sim::PlayerRole::Computer}) {
        // Powers count 50 a known city: 1050 against 350 is a lead of half the average, all of it;
        // 950 against 350 a little less.
        CHECK(is(bonus(1000, 300, role), 240, 0));
        CHECK(is(bonus(300, 1000, role), 0, 240));
        CHECK(is(bonus(900, 300, role), 221, 0));
        // 660 against 650: a few seconds; equal powers nothing.
        CHECK(bonus(610, 600, role).first <= 5);
        CHECK(bonus(610, 600, role).second == 0);
        CHECK(is(bonus(600, 600, role), 0, 0));
        // 750 against 550: in proportion, between the two.
        const auto mid = bonus(700, 500, role).first;
        CHECK(mid > 5);
        CHECK(mid < 240);
    }
}

TEST_CASE("ai landing: an aggressor's war gold and conquest leave the gold kept for a colony aside, a settler's not") {
    const auto check = [](sim::PlayerRole role, std::uint8_t character) {
        Coast a;
        a.world.player(kHuman)->role = role;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.strategy.character = character;
        p.settle.active = true;
        const auto reserve = static_cast<std::int32_t>(engine.reserved_for(p));
        REQUIRE(reserve > 0);
        p.settle.active = false;
        // The least cash with which it is ready for a conquest without a colony under way.
        std::int32_t low = 0;
        std::int32_t high = 100'000;
        a.world.player(kComputer)->money = high;
        const bool ready = engine.conquest_ready_for(p);
        while (ready && low + 1 < high) {
            const std::int32_t mid = (low + high) / 2;
            a.world.player(kComputer)->money = mid;
            (engine.conquest_ready_for(p) ? high : low) = mid;
        }
        // The same cash with a colony under way: the aggressor's war has the cash above its gold only.
        const bool aggressor = character == sim::ai::character::kAggressor;
        p.settle.active = true;
        a.world.player(kComputer)->money = high;
        CHECK(engine.war_gold_for(p).money == high - (aggressor ? reserve : 0));
        if (aggressor) {
            CHECK(!engine.conquest_ready_for(p));
        }
        a.world.player(kComputer)->money = high + reserve;
        CHECK(engine.war_gold_for(p).money == high + (aggressor ? 0 : reserve));
        if (aggressor) {
            CHECK(engine.conquest_ready_for(p));  // with the colony's gold on top it is ready again
        }
        return ready;
    };
    for (const auto role : {sim::PlayerRole::Human, sim::PlayerRole::Computer}) {
        CHECK(check(role, sim::ai::character::kAggressor));
        check(role, sim::ai::character::kSettler);
    }
}

TEST_CASE("ai landing: an aggressor's raid takes the markets first and the Kontor only once none stands") {
    // A raid (or the party left after one) goes for a city's markets, not its Kontor; with no market
    // standing it razes the Kontor too instead of sailing off (issue 979).
    const auto ordered = [](sim::PlayerRole role, bool home, sim::PlayerId raid = sim::kNoPlayer, bool market = false) {
        Coast a;
        a.world.player(kHuman)->role = role;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        const std::uint16_t island = home ? 0 : 1;
        a.build(kKontor, home ? 28 : 0, 24, kHuman, island, 1);
        if (market) {
            a.build(kMarket, 18, 24, kHuman, island, 1);
        }
        for (std::int32_t k = 0; k < 4; ++k) {
            a.add(kComputer, 2 * ((home ? 10 : 60) + 10) + k, 2 * (10 + 20), island);
        }
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.strategy.character = sim::ai::character::kAggressor;
        p.strategy.raid = raid != sim::kNoPlayer;
        p.strategy.war_target = raid;
        (void)engine.attack_orders_for(p, island, {kHuman});
        return std::ranges::count_if(a.world.soldiers(), [&](const sim::Soldier& u) {
            if (u.owner != kComputer || u.target.kind != sim::Target::Kind::Building) {
                return false;
            }
            const auto& cell = a.world.island(island).map.top(u.target.x, u.target.y);
            REQUIRE(a.buildings.by_sprite(cell.sprite) != nullptr);
            CHECK(a.buildings.by_sprite(cell.sprite)->id == (market ? kMarket : kKontor));
            return true;
        });
    };
    for (const auto role : {sim::PlayerRole::Human, sim::PlayerRole::Computer}) {
        CHECK(ordered(role, true) > 0);
        CHECK(ordered(role, false) > 0);  // the party left after a raid
        CHECK(ordered(role, false, sim::kNoPlayer, true) > 0);
        CHECK(ordered(role, true, sim::PlayerId{2}) > 0);  // raiding someone else
        CHECK(ordered(role, true, kHuman) > 0);
        CHECK(ordered(role, true, kHuman, true) > 0);
    }
}

TEST_CASE("ai settle: an improved computer loads its colony ship from the home's Kontor, not another in reach") {
    // #872: with two own Kontors in the ship's reach the transfer took the first in world order,
    // empty here, and the colony waited for wood that lay at home.
    Coast a;
    REQUIRE(a.world.island(0).map.place(*a.buildings.by_id(kKontor), 28, 18, 0, 0, kComputer, 1).ok());
    sim::City other;
    other.island = 0;
    other.index = 1;
    other.owner = kComputer;
    other.warehouse_x = 28;
    other.warehouse_y = 18;
    a.world.add_city(other);  // first in world order
    a.build(kKontor, 28, 14, kComputer, 0);
    a.world.add_ship(sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2));
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::City& home = *a.world.city(0, 0);
    const std::uint8_t wood = a.buildings.materials().wood;
    home.ensure_ware(wood);
    constexpr std::uint32_t kAtHome = 40 * 32;
    home.goods[wood] = kAtHome;
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    sim::Ship& ship = a.world.ships().front();
    REQUIRE(sim::city_kontor_in_reach(a.world, a.buildings, *a.world.city(0, 1), ship.x, ship.y));
    engine.load_colony_ship_for(p, home, ship, false);
    CHECK(ship.load(wood) != 0);
    CHECK(home.stock(wood) < kAtHome);
}

TEST_CASE("ai defense: a colony short of soldiers against a landing gets troops from home, home not stripped") {
    // Step 6 (shared tactics): two enemy soldiers land on the computer's colony island. Troops come
    // from home by an armed ship only while the colony has fewer than a quarter more than they
    // are; not on a ship that is damaged or on a supply run, and not while home is threatened too.
    struct Case {
        std::int32_t local = 0;  // own soldiers on the colony island
        bool home_threat = false;
        bool damaged = false;
        bool supply = false;
    };
    const auto sends = [](const Case& c) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 2, 14, kComputer, 1);
        a.build(kMarket, 10, 14, kComputer, 1);
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 26) + k, 2 * (10 + 20), 0);
        }
        for (std::int32_t k = 0; k < c.local; ++k) {
            a.add(kComputer, 2 * (60 + 4) + k, 2 * (10 + 20), 1);
        }
        a.add(kHuman, 2 * (60 + 20), 2 * (10 + 25), 1);
        a.add(kHuman, 2 * (60 + 21), 2 * (10 + 25), 1);
        if (c.home_threat) {
            a.add(kHuman, 2 * (10 + 5), 2 * (10 + 25), 0);
            a.add(kHuman, 2 * (10 + 6), 2 * (10 + 25), 0);
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        ship.health = c.damaged ? 50 * 32 / 4 : 50 * 32;
        a.world.add_ship(ship);
        const std::uint32_t id = a.world.ships().back().id;
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.recruit_cursor = 0;  // the next city is the colony
        p.ships.emplace_back().id = id;
        p.ships.back().supply = c.supply;
        engine.recruit_for(p);
        return std::ranges::any_of(p.ships, [](const sim::ai::ShipNote& n) { return n.mission == 1; });
    };
    CHECK(sends({}));
    CHECK(!sends({.local = 3}));  // three against two hold the colony
    CHECK(!sends({.damaged = true}));
    CHECK(!sends({.supply = true}));  // civilian supply goes on
    CHECK(!sends({.home_threat = true}));
}

TEST_CASE("ai defense: a supplier chosen as home can spend its last two tons on its first tower") {
    const auto builds = [](bool classic, int money, bool delivered = true) {
        Coast a(0, -1, "1.3");
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kComputer, 1);
        a.build(kMarket, 10, 14, kComputer, 1);
        REQUIRE(a.world.island(1).map.place(*a.buildings.by_id(20102), 9, 14, 0, 0, kComputer, 1).ok());
        auto& capital = *a.world.city(0, 0);
        auto& colony = *a.world.city(1, 1);
        capital.inhabitants = {300};
        colony.inhabitants = {120};
        const auto food = a.buildings.food_ware();
        colony.book(food, sim::GoodsFlow::ShippedOut, 320);
        capital.book(food, sim::GoodsFlow::ShippedIn, 320);
        const auto guns = a.buildings.materials().cannons;
        colony.ensure_ware(guns);
        colony.book(guns, delivered ? sim::GoodsFlow::ShippedIn : sim::GoodsFlow::Produced, 64);
        colony.ledger.close_minute(colony.goods);
        colony.goods[guns] = 64;
        a.world.player(kComputer)->money = money;
        a.world.add_ship(sim::make_ship("Rival", 56, 20, kShipFigure, kHuman, 2));
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 1;
        p.home_city = 1;
        engine.recruit_for(p);
        const bool built = a.buildings.by_sprite(a.world.island(1).map.top(9, 14).sprite)->id == 20305;
        CHECK(a.world.player(kComputer)->money == money - (built ? 300 : 0));
        CHECK(colony.stock(guns) == (built ? 0U : 64U));
        return built;
    };
    CHECK(builds(false, 20'000));
    CHECK(!builds(false, 20'000, false));
    CHECK(!builds(false, -100));
    CHECK(!builds(true, 20'000));
}

TEST_CASE("ai defense: soldiers in a city without any meet a tower paid with the trade ship's cannons") {
    struct Result {
        std::size_t towers = 0;
        std::uint32_t ship = 0;
        std::uint32_t stock = 0;
    };
    const auto after = [](bool classic, bool raid, std::uint8_t character = sim::ai::character::kNone,
                          std::uint32_t people = 300) {
        Coast a(0, -1, "1.3");
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        auto& c = *a.world.city(0, 0);
        c.inhabitants = {people};
        a.buildings.by_id(20305)->radius = 8;
        for (std::int32_t y = 5; y < 13; ++y) {  // the city's land
            for (std::int32_t x = 12; x < 25; ++x) {
                REQUIRE(a.world.island(0).map.place(*a.buildings.by_id(20102), x, y, 0, 0, kComputer, 0).ok());
            }
        }
        a.world.player(kComputer)->money = 1000;
        auto ship = sim::make_ship("Trader", 10 + 30, 10 + 14, kShipFigure, kComputer, 2);
        ship.cannons = 4;
        a.world.add_ship(ship);
        if (raid) {
            REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
            a.add(kHuman, 2 * (10 + 13), 2 * (10 + 6), 0);  // the game refuses a tower within 10 tiles
        }
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.strategy.character = character;
        engine.raid_towers_for(p);
        Result r;
        const auto& map = a.world.island(0).map;
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            for (std::uint32_t x = 0; x < map.width(); ++x) {
                const auto* b = a.buildings.by_sprite(map.top(x, y).sprite);
                r.towers += b != nullptr && b->id == 20305 ? 1U : 0U;
            }
        }
        r.ship = a.world.ships().front().cannons;
        r.stock = a.world.city(0, 0)->stock(a.buildings.materials().cannons);
        return r;
    };
    const Result calm = after(false, false);  // one tower's cannons ashore, the rest for the pirates
    CHECK(calm.towers == 0);
    CHECK(calm.ship == 2);
    CHECK(calm.stock == 64);
    const Result raid = after(false, true);
    CHECK(raid.towers == 1);
    CHECK(raid.ship == 0);
    CHECK(raid.stock == 64);  // for the second one
    CHECK(after(true, true).towers == 0);
    CHECK(after(true, true).ship == 4);
    // An outpost of a few people: the Industrialist defends it too, in calm times with cannons ashore.
    CHECK(after(false, true, sim::ai::character::kIndustrialist, 10).towers == 1);
    CHECK(after(false, false, sim::ai::character::kIndustrialist, 10).stock == 64);
    CHECK(after(false, true, sim::ai::character::kSettler, 10).towers == 0);
    CHECK(after(false, true, sim::ai::character::kSettler, 10).ship == 4);
}

TEST_CASE("ai defense: a computer in debt disbands soldiers, not a scenario's fixed army") {
    const auto left = [](bool fixed, bool arms = false, bool teams = false) {
        Coast a;
        a.figures = make_figures(false, nullptr, false, "5");
        a.build(kKontor, 28, 14, kComputer, 0);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.add(kComputer, 2 * (10 + 26) + k, 2 * (10 + 20), 0);
        }
        a.world.player(kComputer)->money = -2000;
        if (fixed) {
            a.world.player(kComputer)->scenario.flags = sim::scenario_flag::kFixedArmy;
        }
        a.world.player(kHuman)->team = teams ? 1 : 0;
        a.world.player(kComputer)->team = teams ? 2 : 0;
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.strategy.goal = arms ? sim::ai::goal::kMilitary : sim::ai::goal::kEconomy;
        engine.recruit_for(p);
        return a.soldiers_on(kComputer, 0);
    };
    CHECK(left(false) == 3);
    CHECK(left(true) == 4);
    // A stronger enemy nearby is worth a debt for a while; between fixed teams it never goes away.
    CHECK(left(false, true) == 4);
    CHECK(left(false, true, true) == 3);
}

TEST_CASE("ai defense: an army over budget shrinks before the gold is gone, but not in a war of its own") {
    struct Case {
        std::int32_t money = 5000;
        bool war = false;
        bool intruder = false;
        bool classic = false;
        bool fixed = false;
        std::int32_t inhabitants = 0;
    };
    const auto left = [](const Case& c) {
        Coast a;
        a.figures = make_figures(false, nullptr, false, "50");  // four soldiers: 200 a minute
        a.build(kKontor, 28, 14, kComputer, 0);
        a.world.city(0, 0)->inhabitants.assign(1, static_cast<std::uint32_t>(c.inhabitants));
        for (std::int32_t k = 0; k < 4; ++k) {
            a.add(kComputer, 2 * (10 + 26) + k, 2 * (10 + 20), 0);
        }
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        if (c.intruder) {
            a.add(kHuman, 2 * (10 + 28), 2 * (10 + 14), 0);
        }
        a.world.player(kComputer)->money = c.money;
        if (c.fixed) {
            a.world.player(kComputer)->scenario.flags = sim::scenario_flag::kFixedArmy;
        }
        sim::Rules rules;
        rules.bugs.classic_ai = c.classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.strategy.goal = sim::ai::goal::kMilitary;  // a threat
        if (c.war) {
            p.strategy.war_target = kHuman;
        }
        engine.recruit_for(p);
        return a.soldiers_on(kComputer, 0);
    };
    CHECK(left({}) == 3);
    CHECK(left({.money = 50'000}) == 4);  // its gold still pays for the army under threat
    CHECK(left({.money = -1'500}) == 4);  // a threat is worth a small debt, not a larger one
    CHECK(left({.money = -3'000}) == 3);
    CHECK(left({.war = true}) == 4);
    CHECK(left({.intruder = true}) == 4);
    CHECK(left({.classic = true}) == 4);
    CHECK(left({.fixed = true}) == 4);
    CHECK(left({.inhabitants = 2000}) == 4);  // half its inhabitants' army stays
}

TEST_CASE("ai debt: a colony nobody lives in is given up below a quarter of the deficit, an inhabited one not") {
    const auto given_up = [](std::uint32_t inhabitants, bool classic = false) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 4, 14, kComputer, 1);
        for (std::int32_t k = 0; k < 6; ++k) {
            a.build(kCostly, 10 + 2 * k, 10, kComputer, 0);
        }
        a.build(kCostly, 10, 10, kComputer, 1);
        a.world.city(0, 0)->inhabitants.assign(1, 20);  // the home city and the largest
        a.world.city(1, 1)->inhabitants.assign(1, inhabitants);
        a.world.player(kComputer)->money = -6000;
        a.world.set_time_ms(3'600'000);
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 2;
        for (std::uint8_t i = 0; i < 2; ++i) {
            sim::ai::CityPlan& r = p.plans.emplace_back();
            r.island = i;
            r.city = i;
        }
        engine.plan_strategy_for(p);
        CHECK((p.plans[0].flags & sim::ai::city_flag::kAbandon) == 0);
        return (p.plans[1].flags & sim::ai::city_flag::kAbandon) != 0;
    };
    CHECK(given_up(0));
    CHECK(!given_up(4));
    CHECK(!given_up(0, true));
}

TEST_CASE("ai defense: after peace a ship shelling an outpost is free for freight again") {
    // raid_outpost sends a warship against a tiny outpost's Kontor (mission 3); a peace signed
    // while it lay there left the mission on for good, so that no supply run or patrol took it.
    const auto mission_after = [](bool peace) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 1, 14, kHuman, 1);
        sim::Ship ship = sim::make_ship("Ship", 58, 24, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        ship.health = 50 * 32;
        ship.order = sim::Target::building(1, 1, 14);
        a.world.add_ship(ship);
        if (!peace) {
            REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        }
        REQUIRE(a.world.diplomacy().relation(kHuman, kComputer).peace ==
                (peace ? sim::Treaty::Signed : sim::Treaty::None));
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        sim::ai::ShipNote& n = p.ships.emplace_back();
        n.id = a.world.ships().back().id;
        n.mission = 3;
        n.param = 1U << 8 | 1U;
        n.counter = 10;
        engine.logistics_for(p);
        return p.ships.front().mission;
    };
    CHECK(mission_after(false) == 3);  // at war it shells on
    CHECK(mission_after(true) == 0);
}

namespace {

/// Fleet tasking: `own` armed ships of the computer lie at its Kontor (island 0), `enemies` armed
/// ships of the human stand off its coast, at war. Played for `ms`.
struct FleetFight {
    std::uint32_t own_lost = 0;          // computer's ships sunk
    std::uint32_t enemy_lost = 0;        // human's ships sunk
    std::uint64_t clear_ms = 0;          // when no human ship was left near island 0, 0 for never
    std::uint32_t own_damage = 0;        // hull the computer's ships lost (1/32)
    std::uint32_t first_hit_damage = 0;  // the computer's hull lost before its first hit on the enemy
};

FleetFight fleet_fight(std::uint32_t own, std::uint32_t enemies, std::uint32_t ms, bool peace_at = false) {
    Coast a;
    a.figures = make_figures(true);
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kMarket, 18, 14, kComputer, 0);
    std::vector<std::uint32_t> mine;
    std::vector<std::uint32_t> theirs;
    for (std::uint32_t k = 0; k < own; ++k) {
        sim::Ship ship = sim::make_ship("Ship", 41, 18 + 3 * k, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 6;
        ship.health = 50 * 32;
        a.world.add_ship(ship);
        mine.push_back(a.world.ships().back().id);
    }
    for (std::uint32_t k = 0; k < enemies; ++k) {
        sim::Ship ship = sim::make_ship("Enemy", 48, 34 + 2 * k, kShipFigure, kHuman, 2);
        ship.cargo.resize(4);
        ship.cannons = 6;
        ship.health = 50 * 32;
        a.world.add_ship(ship);
        theirs.push_back(a.world.ships().back().id);
    }
    REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
    sim::Simulation s(a.world, a.buildings, a.figures);
    FleetFight out;
    const auto alive = [&](std::uint32_t id) {
        const sim::Ship* sh = a.world.ship(id);
        return sh != nullptr && !sh->sinking;
    };
    const auto hull = [&](const std::vector<std::uint32_t>& ids) {
        std::uint32_t lost = 0;
        for (const std::uint32_t id : ids) {
            const sim::Ship* sh = a.world.ship(id);
            lost += sh == nullptr || sh->sinking ? 50 * 32 : 50 * 32 - std::min<std::uint32_t>(sh->health, 50 * 32);
        }
        return lost;
    };
    bool hit = false;
    for (std::uint32_t t = 0; t < ms; t += 1000) {
        run(s, 1000);
        if (!hit && hull(theirs) != 0) {
            hit = true;
            out.first_hit_damage = hull(mine);
        }
        if (peace_at && t == ms / 2) {
            REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::Signed, a.world.time_ms()));
        }
        const bool near = std::ranges::any_of(theirs, [&](std::uint32_t id) {
            const sim::Ship* sh = a.world.ship(id);
            return alive(id) && sh->x <= 55 && sh->y <= 55;
        });
        if (!near && out.clear_ms == 0) {
            out.clear_ms = t + 1000;
        }
    }
    out.own_lost =
        static_cast<std::uint32_t>(std::ranges::count_if(mine, [&](std::uint32_t id) { return !alive(id); }));
    out.enemy_lost =
        static_cast<std::uint32_t>(std::ranges::count_if(theirs, [&](std::uint32_t id) { return !alive(id); }));
    out.own_damage = hull(mine);
    return out;
}

}  // namespace

TEST_CASE("ai defense: free armed ships meet a small hostile fleet together") {
    // Before fleet_defense the three ships met the one enemy one by one on patrol: it was never
    // sunk in five minutes and they lost 1280 of 4800 hull, 128 of it before their first hit.
    const FleetFight f = fleet_fight(3, 1, 300'000);
    CHECK(f.enemy_lost == 1);
    CHECK(f.own_lost == 0);
    CHECK(f.clear_ms != 0);
    CHECK(f.clear_ms <= 60'000);  // 38 s
    CHECK(f.own_damage <= 640);
}

TEST_CASE("ai defense: against a fleet it cannot beat, the ships lie at the Kontor") {
    // Before, the patrols sailed past the stronger fleet and were sunk: one of one against three,
    // two of two against four.
    CHECK(fleet_fight(1, 3, 300'000).own_lost == 0);
    CHECK(fleet_fight(2, 4, 300'000).own_lost == 0);
}

TEST_CASE("ai defense: fleet defense keeps another island's defender and ends with the threat") {
    Coast a;
    a.figures = make_figures(true);
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kMarket, 18, 14, kComputer, 0);
    a.build(kKontor, 2, 14, kComputer, 1);
    a.build(kMarket, 10, 14, kComputer, 1);
    const auto add_ship = [&](sim::PlayerId owner, std::uint32_t x, std::uint32_t y, std::uint32_t health = 50 * 32) {
        sim::Ship ship = sim::make_ship("Ship", x, y, kShipFigure, owner, 2);
        ship.cargo.resize(4);
        ship.cannons = 6;
        ship.health = health;
        a.world.add_ship(ship);
        return a.world.ships().back().id;
    };
    const std::uint32_t near0 = add_ship(kComputer, 41, 18);
    const std::uint32_t near0b = add_ship(kComputer, 41, 21);
    const std::uint32_t guard1 = add_ship(kComputer, 75, 42);
    const std::uint32_t enemy0 = add_ship(kHuman, 42, 45);
    add_ship(kHuman, 76, 46, 50 * 16);  // off island 1 only, half sunk: weaker than its defender
    REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.home_valid = true;
    p.home_island = 0;
    p.home_city = 0;
    p.cities = 2;
    for (const std::uint32_t id : {near0, near0b, guard1}) {
        p.ships.emplace_back().id = id;
    }
    p.ships.back().mission = sim::ai::kMissionDefend;
    p.ships.back().param = 1;
    engine.logistics_for(p);
    const auto mission = [&](std::uint32_t id) {
        return std::ranges::find(p.ships, id, &sim::ai::ShipNote::id)->mission;
    };
    CHECK(mission(guard1) == sim::ai::kMissionDefend);
    CHECK(std::ranges::find(p.ships, guard1, &sim::ai::ShipNote::id)->param == 1);
    const bool meets = std::ranges::any_of(std::array{near0, near0b}, [&](std::uint32_t id) {
        return mission(id) == sim::ai::kMissionDefend && a.world.ship(id)->order == sim::Target::other_ship(enemy0);
    });
    CHECK(meets);
    REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::Signed, a.world.time_ms()));
    for (int k = 0; k <= 24; ++k) {  // the hold at the Kontor (kFleetHold), then free
        engine.logistics_for(p);
    }
    CHECK(
        std::ranges::none_of(p.ships, [](const sim::ai::ShipNote& n) { return n.mission == sim::ai::kMissionDefend; }));
}

namespace {

/// Fleet defense in one logistics pass at a time: the computer's Kontor on island 0, armed ships
/// of both players (6 cannons, whole hull) placed with own() and enemy(), then start().
struct FleetBoard {
    Coast a;
    std::unique_ptr<sim::Simulation> s;
    sim::ai::State state;
    std::unique_ptr<sim::ai::Engine> engine;
    sim::ai::AiPlayer p;

    FleetBoard() {
        a.figures = make_figures(true, "1.0");
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
    }
    std::uint32_t ship(sim::PlayerId owner, std::uint32_t x, std::uint32_t y) {
        sim::Ship sh = sim::make_ship("Ship", x, y, kShipFigure, owner, 2);
        sh.cargo.resize(4);
        sh.cannons = 6;
        sh.health = 50 * 32;
        a.world.add_ship(sh);
        const std::uint32_t id = a.world.ships().back().id;
        if (owner == kComputer) {
            p.ships.emplace_back().id = id;
        }
        return id;
    }
    void tower(std::int32_t x, std::int32_t y) {
        REQUIRE(a.world.island(0).map.place(*a.buildings.by_id(kTower), x, y, 0, 0, kComputer, 0).ok());
        sim::Tower tw;
        tw.island = 0;
        tw.x = static_cast<std::uint16_t>(x);
        tw.y = static_cast<std::uint16_t>(y);
        tw.owner = kComputer;
        tw.figure = 38;  // KANONTURM
        a.world.towers().push_back(tw);
    }
    /// `peace`: the treaty the computer holds towards the human (Offered: it offered peace after
    /// its war, as end_war does).
    void start(sim::Treaty peace = sim::Treaty::None) {
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        if (peace != sim::Treaty::None) {  // Received: the human offered it
            const bool own = peace == sim::Treaty::Offered;
            REQUIRE(a.world.diplomacy().set_peace(a.world, own ? kComputer : kHuman, own ? kHuman : kComputer,
                                                  sim::Treaty::Offered, a.world.time_ms()));
        }
        s = std::make_unique<sim::Simulation>(a.world, a.buildings, a.figures);
        engine = std::make_unique<sim::ai::Engine>(*s, state);
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
    }
    sim::ai::ShipNote& note(std::uint32_t id) { return *std::ranges::find(p.ships, id, &sim::ai::ShipNote::id); }
    void move(std::uint32_t id, std::uint32_t x, std::uint32_t y) { a.world.ship(id)->place(x, y); }
    void pass() { engine->logistics_for(p); }
};

}  // namespace

TEST_CASE("ai defense: fleet defense meets only a player at war, not a former enemy whose peace is pending") {
    // Naval bench g11: 84 % of the fleet passes came after the war ended. end_war only offers peace,
    // hostile() stays true until it is signed, and the defenders chased the former enemy's ships.
    const auto defends = [](sim::Treaty peace) {
        FleetBoard b;
        const std::uint32_t own0 = b.ship(kComputer, 41, 18);
        const std::uint32_t own1 = b.ship(kComputer, 41, 21);
        b.ship(kHuman, 48, 34);
        b.start(peace);
        b.pass();
        return b.note(own0).mission == sim::ai::kMissionDefend || b.note(own1).mission == sim::ai::kMissionDefend;
    };
    CHECK(defends(sim::Treaty::None));
    CHECK(!defends(sim::Treaty::Offered));   // its own offer after the war
    CHECK(!defends(sim::Treaty::Received));  // the former enemy's offer
}

TEST_CASE("ai defense: a defender stays while the enemy lingers just outside the ring, and is freed once it is far") {
    // Naval bench g11: a hostile ship along the 16-tile ring around an island made its defender end
    // "clear", go back to freight, and be sent again 110 to 650 s later (26 flips for one player).
    FleetBoard b;
    const std::uint32_t own = b.ship(kComputer, 41, 18);
    const std::uint32_t enemy = b.ship(kHuman, 48, 34);  // within 16 tiles of island 0 (10..39)
    b.start();
    b.pass();
    REQUIRE(b.note(own).mission == sim::ai::kMissionDefend);
    b.move(enemy, 58, 45);  // 19 tiles east of the island: outside the ring, not clearly away
    b.pass();
    CHECK(b.note(own).mission == sim::ai::kMissionDefend);
    b.move(enemy, 70, 45);           // 31 tiles away
    for (int k = 0; k <= 24; ++k) {  // the hold at the Kontor (kFleetHold), then free
        b.pass();
    }
    CHECK(b.note(own).mission != sim::ai::kMissionDefend);
    b.move(enemy, 58, 45);  // back near, still outside the ring: no new defense
    b.pass();
    CHECK(b.note(own).mission != sim::ai::kMissionDefend);
}

TEST_CASE("ai defense: after a threat clears the defenders hold at the Kontor, and recommit only after the hold") {
    // Naval bench s5/g11 (fleet fixes): freed defenders were sent again 10 to 250 s after a clear
    // (median 110 s, 20 returns), as the chased ship came back. The hold is 24 passes (240 s).
    constexpr int kHold = 24;
    const auto kontor = sim::Target::city_of(0, 0);
    {  // back inside the hold: they stay at the Kontor
        FleetBoard b;
        const std::uint32_t own = b.ship(kComputer, 41, 18);
        b.ship(kComputer, 41, 21);  // two against one: they meet it
        const std::uint32_t enemy = b.ship(kHuman, 48, 34);
        b.start();
        b.pass();
        REQUIRE(b.a.world.ship(own)->order == sim::Target::other_ship(enemy));
        b.move(enemy, 90, 45);
        b.pass();
        CHECK(b.note(own).mission == sim::ai::kMissionDefend);
        CHECK(b.a.world.ship(own)->order == kontor);
        b.move(enemy, 48, 34);
        for (int k = 0; k < kHold - 2; ++k) {
            b.pass();
            CHECK(b.note(own).mission == sim::ai::kMissionDefend);
            CHECK(b.a.world.ship(own)->order == kontor);
        }
    }
    {  // back after the hold: freed first, then sent again
        FleetBoard b;
        const std::uint32_t own = b.ship(kComputer, 41, 18);
        b.ship(kComputer, 41, 21);  // two against one: they meet it
        const std::uint32_t enemy = b.ship(kHuman, 48, 34);
        b.start();
        b.pass();
        b.move(enemy, 90, 45);
        for (int k = 0; k < kHold; ++k) {
            b.pass();
            CHECK(b.note(own).mission == sim::ai::kMissionDefend);
        }
        b.pass();
        CHECK(b.note(own).mission != sim::ai::kMissionDefend);
        b.move(enemy, 48, 34);
        b.pass();
        CHECK(b.note(own).mission == sim::ai::kMissionDefend);
        CHECK(b.a.world.ship(own)->order == sim::Target::other_ship(enemy));
    }
}

TEST_CASE("ai defense: against an equal fleet a defender engages under its Kontor or towers, elsewhere it waits") {
    // Naval bench s11: one warship against one equal one waited at the Kontor (own > strength was
    // strict), was damaged there anyway and the island fell.
    const auto engages = [](std::uint32_t x, std::uint32_t y, bool tower) {
        FleetBoard b;
        const std::uint32_t own = b.ship(kComputer, x, y);
        const std::uint32_t enemy = b.ship(kHuman, 48, 34);
        if (tower) {
            b.tower(29, 29);  // the south-east corner of the beach, world (39, 39)
        }
        b.start();
        b.pass();
        REQUIRE(b.note(own).mission == sim::ai::kMissionDefend);
        return b.a.world.ship(own)->order == sim::Target::other_ship(enemy);
    };
    CHECK(engages(41, 25, false));   // at its Kontor
    CHECK(!engages(41, 45, false));  // off the island's south, nothing of its own to cover it
    CHECK(engages(41, 45, true));    // within the tower's range
}

TEST_CASE("ai defense: a fleet with no ship to send against it is logged once, and once when it is gone") {
    // Naval bench g11: "fleet off island ... 0 ships lie at the Kontor" every 10 s, 921 lines.
    FleetBoard b;
    const std::uint32_t enemy = b.ship(kHuman, 48, 34);
    b.start();
    for (int k = 0; k < 5; ++k) {
        b.pass();
    }
    CHECK(b.engine->fleet_lines_for() == 1);
    b.move(enemy, 90, 45);
    b.pass();
    b.pass();
    CHECK(b.engine->fleet_lines_for() == 2);  // the threat's end with its passes
    b.move(enemy, 48, 34);
    b.pass();
    CHECK(b.engine->fleet_lines_for() == 3);  // a new threat
}

TEST_CASE("ai defense: troops for a colony go on the nearest well armed free ship, not the strongest far away") {
    // Step 6 (rest): best_armed_ship sent the strongest free ship, wherever it lay, while a ship
    // at the home's Kontor could take the troops at once.
    const auto sent = [](std::uint8_t near_cannons, bool enemy_ship) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 2, 14, kComputer, 1);
        a.build(kMarket, 10, 14, kComputer, 1);
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 26) + k, 2 * (10 + 20), 0);
        }
        a.add(kHuman, 2 * (60 + 20), 2 * (10 + 25), 1);
        a.add(kHuman, 2 * (60 + 21), 2 * (10 + 25), 1);
        const auto add_ship = [&](std::uint32_t x, std::uint32_t y, std::uint8_t cannons) {
            sim::Ship ship = sim::make_ship("Ship", x, y, kShipFigure, kComputer, 2);
            ship.cargo.resize(4);
            ship.cannons = cannons;
            ship.health = 50 * 32;
            a.world.add_ship(ship);
            return a.world.ships().back().id;
        };
        const std::uint32_t far = add_ship(50, 46, 6);              // the strongest, 20 tiles out
        const std::uint32_t near = add_ship(41, 25, near_cannons);  // at the home's Kontor
        if (enemy_ship) {  // off the colony, at war: 16 against the near ship's 10 and the far one's 20
            sim::Ship ship = sim::make_ship("Enemy", 75, 44, kShipFigure, kHuman, 2);
            ship.cargo.resize(4);
            ship.cannons = 4;
            ship.health = 50 * 32;
            a.world.add_ship(ship);
        }
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.recruit_cursor = 0;  // the next city is the colony
        p.ships.emplace_back().id = far;
        p.ships.emplace_back().id = near;
        engine.recruit_for(p);
        const auto mission = [&](std::uint32_t id) {
            return std::ranges::find(p.ships, id, &sim::ai::ShipNote::id)->mission;
        };
        return mission(near) == 1 ? 'n' : mission(far) == 1 ? 'f' : '-';
    };
    CHECK(sent(4, false) == 'n');
    CHECK(sent(1, false) == 'n');  // nothing on the way: any healthy armed ship will do
    CHECK(sent(1, true) == 'f');   // too weak for the enemy off the colony: the strong one goes
}

TEST_CASE("ai defense: under a fleet threat a ship bringing food home keeps on, not drafted to fight") {
    // Step 6 (rest): "protect civilian supply". With a fleet off the home island that the free
    // warship and the armed ship with food together would outgun, the ship with food is never
    // counted for the defense: it sails on, berths and its food reaches the city. `routed`: a
    // supply run on its one-way route (food relief); else a ship the logistics sent home with
    // goods aboard (send_to_city), which has no route and so no supply mark.
    const auto run_home = [](bool routed) {
        Coast a(0, -1, "1.3");
        a.figures = make_figures(true);
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        const std::uint8_t food = a.buildings.food_ware();
        const auto add_ship = [&](sim::PlayerId owner, std::uint32_t x, std::uint32_t y) {
            sim::Ship ship = sim::make_ship("Ship", x, y, kShipFigure, owner, 2);
            ship.cargo.resize(4);
            ship.cannons = 6;
            ship.health = 50 * 32;
            a.world.add_ship(ship);
            return a.world.ships().back().id;
        };
        const std::uint32_t warship = add_ship(kComputer, 41, 18);
        const std::uint32_t carrier = add_ship(kComputer, 41, 46);
        sim::Ship& c = *a.world.ship(carrier);
        c.cargo[0].ware = food;
        c.cargo[0].amount = 10 * 32;  // what the city's Kontor holds
        if (routed) {
            c.route.stops[0].target = sim::Target::city_of(0, 0);
            c.route.stops[0].entries[0] = sim::RouteEntry{food, true, 10 * 32};
            c.route.one_way = true;
            c.route.active = true;
            c.target = sim::Target::city_of(0, 0);  // as RouteEdit Start sets it
        }
        const std::uint32_t enemy = add_ship(kHuman, 48, 34);
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        REQUIRE(a.world.city(0, 0)->stock(food) == 0);
        sim::Simulation s(a.world, a.buildings, a.figures);
        // Only this test's engine plays the computer: the simulation's own leaves a human's seat alone.
        a.world.player(kComputer)->role = sim::PlayerRole::Human;
        if (!routed) {  // sent home with its goods, as send_to_city does
            sim::ShipOrder home;
            home.player = kComputer;
            home.ship = carrier;
            home.target = sim::Target::city_of(0, 0);
            REQUIRE(s.execute(home).accepted);
        }
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.ships.emplace_back().id = warship;
        p.ships.emplace_back().id = carrier;
        p.ships.back().supply = routed;
        bool drafted = false;
        bool threatened = false;
        std::uint32_t delivered_s = 0;
        for (std::uint32_t t = 0; t < 180 && delivered_s == 0; t += 10) {
            engine.logistics_for(p);
            const sim::ai::ShipNote& n = *std::ranges::find(p.ships, carrier, &sim::ai::ShipNote::id);
            // An empty ship may fight; one with the food still aboard may not.
            drafted = drafted || (n.mission == sim::ai::kMissionDefend && a.world.ship(carrier)->load(food) != 0);
            const sim::Ship* e = a.world.ship(enemy);
            threatened = threatened || (e != nullptr && !e->sinking);
            run(s, 10'000);
            if (a.world.city(0, 0)->stock(food) >= 10 * 32) {
                delivered_s = t + 10;
            }
        }
        CHECK(threatened);
        CHECK(!drafted);
        return delivered_s;
    };
    CHECK(run_home(true) != 0);
    CHECK(run_home(false) != 0);
    CHECK(run_home(false) <= 30);  // drafted, it berthed only after the fight, at 50 s
}

TEST_CASE("ai ships: a ship sails goods home past an armed enemy at war only if it outguns it") {
    // Naval bench (round 2): a warship on a supply run and an unarmed one taking soldiers home were
    // sunk on the way. A ship with goods for home and an armed enemy at war off the home Kontor: an
    // unarmed one waits, an armed one that outguns the enemy sails, and so does any once the war ends.
    const auto sent = [](std::uint8_t cannons, sim::Treaty peace) {
        FleetBoard b;
        const std::uint32_t carrier = b.ship(kComputer, 41, 46);
        sim::Ship& c = *b.a.world.ship(carrier);
        c.cannons = cannons;
        c.cargo[0].ware = b.a.buildings.food_ware();
        c.cargo[0].amount = 10 * 32;
        b.ship(kComputer, 95, 47);  // armed, far off: the computer guesses others' guns by its own
        sim::Ship& e = *b.a.world.ship(b.ship(kHuman, 48, 34));
        e.health = 50 * 16;  // half sunk
        b.start(peace);
        b.pass();
        return b.a.world.ship(carrier)->order == sim::Target::city_of(0, 0);
    };
    CHECK(!sent(0, sim::Treaty::None));
    CHECK(sent(6, sim::Treaty::None));
    CHECK(sent(0, sim::Treaty::Offered));  // the war is over: its offer of peace is pending
}

TEST_CASE("ai ships: soldiers aboard an unarmed ship wait for home while an armed enemy at war lies off it") {
    const auto sent = [](sim::Treaty peace) {
        FleetBoard b;
        const std::uint32_t ship = b.ship(kComputer, 41, 46);
        sim::Ship& s = *b.a.world.ship(ship);
        s.cannons = 0;
        for (std::size_t k = 0; k < 2; ++k) {
            s.cargo[k].ware = assets::unit_ware(kSword);
            s.cargo[k].amount = sim::kHoldCapacity;
        }
        b.ship(kComputer, 95, 47);  // armed, far off: the computer guesses others' guns by its own
        b.a.world.ship(b.ship(kHuman, 48, 34))->health = 50 * 16;
        b.start(peace);
        b.pass();
        return b.a.world.ship(ship)->order == sim::Target::city_of(0, 0);
    };
    CHECK(!sent(sim::Treaty::None));
    CHECK(sent(sim::Treaty::Offered));
}

TEST_CASE("ai ships: soldiers aboard an unarmed ship beside an armed enemy at war sail home, they do not wait there") {
    // Waiting beside the enemy sinks the ship; home, far from the enemy, is safe.
    FleetBoard b;
    const std::uint32_t ship = b.ship(kComputer, 5, 45);
    sim::Ship& s = *b.a.world.ship(ship);
    s.cannons = 0;
    for (std::size_t k = 0; k < 2; ++k) {
        s.cargo[k].ware = assets::unit_ware(kSword);
        s.cargo[k].amount = sim::kHoldCapacity;
    }
    b.ship(kComputer, 95, 47);  // armed, far off: the computer guesses others' guns by its own
    b.ship(kHuman, 5, 49);      // beside the ship, 33 tiles off the home Kontor
    b.start();
    b.pass();
    CHECK(b.a.world.ship(ship)->order == sim::Target::city_of(0, 0));
}

TEST_CASE("ai ships: a damaged ship whose job ends beside an enemy at war turns for home, it does not stop there") {
    // Naval bench (round 2): two armed trade ships ended their fleet defense damaged and sank 26 s
    // and 8 s later where they had stopped, beside the enemy, waiting for the yard to call them.
    const auto order_after = [](bool enemy_near) {
        FleetBoard b;
        const std::uint32_t own = b.ship(kComputer, 41, 25);
        b.ship(kHuman, enemy_near ? 48 : 95, enemy_near ? 34 : 47);
        b.start();
        sim::ai::ShipNote& n = b.note(own);
        n.mission = sim::ai::kMissionDefend;
        n.param = enemy_near ? 0 : 1;          // without an enemy: a defense of another island that ends
        b.a.world.ship(own)->health = 50 * 8;  // a quarter of its hull: not healthy
        b.pass();
        REQUIRE(b.note(own).mission != sim::ai::kMissionDefend);
        return b.a.world.ship(own)->order;
    };
    CHECK(order_after(true) == sim::Target::city_of(0, 0));  // no yard: the home Kontor
    CHECK(order_after(false).empty());                       // nothing near: it waits for the yard, as before
}

TEST_CASE("ai defense: troops for a colony leave home's own defence behind when they board") {
    // Six soldiers at home's Kontor and a ship with four free holds on its way to a colony
    // (mission 1). Without enemies at home four go aboard; with two enemy soldiers on home's island
    // home keeps three of them (a quarter more, plus one), so only three go.
    const auto boarding = [](bool home_threat) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 2, 14, kComputer, 1);
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 26) + k, 2 * (10 + 20), 0);
        }
        if (home_threat) {
            a.add(kHuman, 2 * (10 + 5), 2 * (10 + 25), 0);
            a.add(kHuman, 2 * (10 + 6), 2 * (10 + 25), 0);
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        ship.order = sim::Target::position(41, 15);
        a.world.add_ship(ship);
        const std::uint32_t id = a.world.ships().back().id;
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        sim::ai::ShipNote n;
        n.id = id;
        n.mission = 1;
        n.counter = 10;
        n.param = (1U << 8) | 1U;  // the colony, city 1 on island 1
        p.ships.push_back(n);
        engine.run_missions(p);
        return std::ranges::count_if(a.world.soldiers(), [&](const sim::Soldier& o) {
            return o.owner == kComputer && o.target.kind == sim::Target::Kind::Ship && o.target.ship == id;
        });
    };
    CHECK(boarding(false) == 4);
    CHECK(boarding(true) == 3);
}

namespace {

/// Ship safety: the computer's Kontor on island 0, armed ships of both players (6 cannons, whole
/// hull) placed with ship(), a war set with war(), then one logistics pass().
struct SeaBoard {
    Coast a;
    sim::ai::AiPlayer p;

    SeaBoard() {
        a.figures = make_figures(true);
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
    }
    std::uint32_t ship(sim::PlayerId owner, std::uint32_t x, std::uint32_t y) {
        sim::Ship sh = sim::make_ship("Ship", x, y, kShipFigure, owner, 2);
        sh.cargo.resize(4);
        sh.cannons = 6;
        sh.health = 50 * 32;
        a.world.add_ship(sh);
        const std::uint32_t id = a.world.ships().back().id;
        if (owner == kComputer) {
            p.ships.emplace_back().id = id;
        }
        return id;
    }
    /// `peace`: the treaty the computer holds towards the human (Offered: it offered peace after
    /// its war, as end_war does).
    void war(sim::Treaty peace = sim::Treaty::None) {
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        if (peace == sim::Treaty::Offered) {
            REQUIRE(a.world.diplomacy().set_peace(a.world, kComputer, kHuman, sim::Treaty::Offered, a.world.time_ms()));
        }
    }
    /// One logistics pass, or with `stop` only stop_ship on that ship.
    void pass(std::uint32_t stop = 0) {
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        if (stop != 0) {
            engine.stop_ship_for(p, *a.world.ship(stop));
        } else {
            engine.logistics_for(p);
        }
    }
};

}  // namespace

TEST_CASE("ai ships: an unarmed ship sent home past an enemy at war it does not outgun makes for a safe own port") {
    // send_to_city, the common way home (a new ship from the yard, a worn patrol): an armed enemy at
    // war lies off the home Kontor, none off the colony on island 1. An unarmed ship goes to the
    // colony, or stops where it is without one; an armed one that outguns the enemy goes home.
    const auto order_after = [](std::uint8_t cannons, bool colony) {
        SeaBoard b;
        if (colony) {
            b.a.build(kKontor, 2, 14, kComputer, 1);
        }
        const std::uint32_t own = b.ship(kComputer, 55, 45);
        b.a.world.ship(own)->cannons = cannons;
        b.ship(kComputer, 95, 47);  // armed, far off: the computer guesses others' guns by its own
        b.a.world.ship(b.ship(kHuman, 20, 45))->health = 50 * 16;  // 21 tiles off home, half sunk
        b.war();
        sim::Simulation s(b.a.world, b.a.buildings, b.a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        engine.send_to_city_for(b.p, *b.a.world.ship(own), *b.a.world.city(0, 0));
        return b.a.world.ship(own)->order;
    };
    CHECK(order_after(0, true) == sim::Target::city_of(1, 1));
    CHECK(order_after(0, false).empty());
    CHECK(order_after(6, true) == sim::Target::city_of(0, 0));
}

TEST_CASE("ai ships: a ship at sea turns for a safe own port when an enemy it does not outgun nears its port") {
    // Freight sinkings (naval bench): the danger is weighed when a run starts, and a war or a pirate
    // that came up after departure sank the ship on the way. A supply ship at sea on its way home
    // (route stop 1), or one taking soldiers home (mission 2), and an armed enemy at war now off the
    // home Kontor, none off the colony on island 1: an unarmed ship turns for the colony and is held
    // there; an armed one that outguns the enemy sails on.
    const auto after = [](std::uint8_t cannons, bool troops) {
        SeaBoard b;
        b.a.build(kKontor, 2, 14, kComputer, 1);
        const std::uint32_t own = b.ship(kComputer, 55, 45);
        sim::Ship& s = *b.a.world.ship(own);
        s.cannons = cannons;
        if (troops) {
            for (std::size_t k = 0; k < 2; ++k) {
                s.cargo[k].ware = assets::unit_ware(kSword);
                s.cargo[k].amount = sim::kHoldCapacity;
            }
            s.order = sim::Target::city_of(0, 0);
            s.target = s.order;
            b.p.ships.back().mission = 2;
        } else {
            s.cargo[0].ware = b.a.buildings.food_ware();
            s.cargo[0].amount = 10 * 32;
            s.route.stops[0].target = sim::Target::city_of(1, 1);
            s.route.stops[1].target = sim::Target::city_of(0, 0);
            s.route.current = 1;
            s.route.active = true;
            s.route.one_way = true;
            s.order = sim::Target::city_of(0, 0);
            s.target = s.order;
            b.p.ships.back().supply = true;
        }
        b.ship(kComputer, 95, 47);  // armed, far off: the computer guesses others' guns by its own
        b.a.world.ship(b.ship(kHuman, 20, 45))->health = 50 * 16;  // 21 tiles off home, half sunk
        b.war();
        b.pass();
        const sim::Ship& after_pass = *b.a.world.ship(own);
        return std::tuple{after_pass.order, after_pass.route.active, b.p.ships.front().cooldown != 0};
    };
    for (const bool troops : {false, true}) {
        CHECK((after(0, troops) == std::tuple{sim::Target::city_of(1, 1), false, true}));
        CHECK((after(6, troops) == std::tuple{sim::Target::city_of(0, 0), !troops, false}));
    }
}

TEST_CASE("ai ships: a supply ship with the enemy already beside it sails on, it does not turn for a port") {
    // Bench s11: eight ships that turned for a safe port with the enemy beside them sank on the way
    // there. An unarmed supply ship on its way home beside an armed enemy at war that also lies off
    // home (21 tiles), the colony on island 1 out of its reach: the ship sails on.
    SeaBoard b;
    b.a.build(kKontor, 2, 14, kComputer, 1);
    const std::uint32_t own = b.ship(kComputer, 22, 45);
    sim::Ship& s = *b.a.world.ship(own);
    s.cannons = 0;
    s.cargo[0].ware = b.a.buildings.food_ware();
    s.cargo[0].amount = 10 * 32;
    s.route.stops[0].target = sim::Target::city_of(1, 1);
    s.route.stops[1].target = sim::Target::city_of(0, 0);
    s.route.current = 1;
    s.route.active = true;
    s.route.one_way = true;
    s.order = sim::Target::city_of(0, 0);
    s.target = s.order;
    b.p.ships.back().supply = true;
    b.ship(kComputer, 95, 47);  // armed, far off: the computer guesses others' guns by its own
    b.a.world.ship(b.ship(kHuman, 20, 45))->health = 50 * 16;
    b.war();
    b.pass();
    CHECK(b.a.world.ship(own)->order == sim::Target::city_of(0, 0));
    CHECK(b.a.world.ship(own)->route.active);
}

TEST_CASE("ai ships: a ship held in port waits its full number of logistics passes, whatever the fleet") {
    // The supply pick and the patrol pick both counted the wait down, the latter once per city short of
    // patrols: 15 passes were over after 8 to 13. Other idle ships change which picks run.
    for (const std::uint32_t others : {0U, 1U, 2U}) {
        SeaBoard b;
        b.a.build(kKontor, 2, 14, kComputer, 1);
        b.p.cities = 2;
        const std::uint32_t own = b.ship(kComputer, 55, 45);
        sim::Ship& s = *b.a.world.ship(own);
        s.cargo[0].ware = b.a.buildings.food_ware();
        s.cargo[0].amount = 10 * 32;
        b.p.ships.back().cooldown = 15;
        for (std::uint32_t i = 0; i < others; ++i) {
            b.ship(kComputer, 95, 47 + 3 * i);
        }
        for (int pass = 1; pass <= 15; ++pass) {
            b.pass();
            CHECK(b.p.ships.front().cooldown == 15 - pass);
            CHECK((pass == 15 || (b.a.world.ship(own)->order.empty() && !b.a.world.ship(own)->route.active)));
        }
    }
}

TEST_CASE("ai: an improved computer buys the wood and tools for a razed Kontor and builds it again (issue 1038)") {
    // A raid razed its Kontor and markets and left. The city had no tools and bought none, whatever
    // gold it had, and a computer below its second stage never built the Kontor again.
    Coast a;
    a.buildings = make_buildings("", true);
    a.build(kKontor, 27, 14, kComputer, 0);
    for (std::int32_t k = 0; k < 4; ++k) {
        a.build(kHouse, 12 + 3 * k, 20, kComputer, 0);
    }
    REQUIRE(a.world.island(0).map.place(*a.buildings.by_id(kKontorDestroyed), 27, 14, 0, 0, kComputer, 0).ok());
    const auto& m = a.buildings.materials();
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 60'000);
    sim::City* city = a.world.city(0, 0);
    REQUIRE(city != nullptr);
    for (const std::uint8_t ware : {m.wood, m.tools}) {
        const sim::City::Trade* t = city->trade_of(ware);
        REQUIRE(t != nullptr);
        CHECK(t->buy);
        CHECK(t->limit > 0);
    }
    const auto razed = [&] { return a.buildings.by_sprite(a.world.islands()[0].map.top(27, 14).sprite)->destroyed; };
    CHECK(razed());
    // A trader brought them.
    city->ensure_ware(std::max(m.wood, m.tools));
    city->goods[m.wood] = 7 * 32;
    city->goods[m.tools] = 4 * 32;
    run(s, 60'000);
    CHECK(!razed());
}

namespace {

namespace who = sim::ai::character;

/// Swordsmen (1), musketeers (9) and cannoneers (13), a merchant ship (21), the two warships (25, 27) and a
/// tower's figure; an upkeep that pays a disbanded soldier back.
assets::FigureTable war_figures() {
    const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
    const std::string unit =
        "  Gfx: 0\n  Blocknr: 1\n  Speed: 260\n  Maxstepcnt: 1\n  Rohmenge: 3\n  Worktime: 0.8\n"
        "  Shottime: 0.6\n  Maxenergy: 20\n  Hitpoint: 1.0\n";
    const std::string ship =
        "  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Speed: 500\n  Drehtime: 0.13\n  Hitpoint: 2.0\n  Rohstoff: 23\n"
        "  Rohmenge: 25\n  Shotradius: 7\n  Shottime: 1.0\n  Worktime: 5.0\n  Maxkanon: 6\n  Maxware: 4\n";
    const auto doc = assets::cod::parse(
        "Soldat: 1, 5\nObjekt: FIGUR\n"
        "  Nummer: 1\n  Kind: 1\n  Rohstoff: 11\n  Shotradius: 0.75\n" +
            unit + "  Nummer: 9\n  Kind: 3\n  Rohstoff: 12\n  Shotradius: 5\n" + unit +
            "  Nummer: 13\n  Kind: 4\n  Rohstoff: 13\n  Shotradius: 7\n" + unit +
            "  Nummer: 21\n  Maxenergy: 50\n  Preis: 1000\n" + ship + "  Nummer: 23\n  Maxenergy: 60\n  Preis: 1200\n" +
            ship + "  Nummer: 25\n  Maxenergy: 65\n  Preis: 1500\n" + ship +
            "  Nummer: 27\n  Maxenergy: 100\n  Preis: 2500\n" + ship +
            "  Nummer: 38\n  Gfx: 0\n  Blocknr: 3\n  Maxenergy: 55\n  Hitpoint: 1.0\n  Worktime: 3.0\n"
            "  Shotradius: 7.5\nEndObj\n",
        types);
    auto table = assets::FigureTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// The computer's home city on island 0 and a city of the human's on island 1 (Kontor, market, four
/// houses), at war, with the human's island known. Ships and soldiers are placed before start().
struct WarBoard {
    Coast a;
    std::unique_ptr<sim::Simulation> s;
    sim::ai::State state;
    std::unique_ptr<sim::ai::Engine> engine;
    sim::ai::AiPlayer p;

    explicit WarBoard(std::uint8_t character, bool pirates = false) {
        a.figures = war_figures();
        if (pirates) {
            std::vector<sim::Player> players = a.world.players();
            players.push_back(sim::Player{});
            sim::make_neutral(players.back(), sim::faction::kPirates);
            a.world.set_players(players);
        }
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 10, 14, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 0;
        p.home_city = 0;
        p.cities = 1;
        p.strategy.character = character;
    }
    std::uint32_t ship(sim::PlayerId owner, std::uint32_t x, std::uint32_t y, std::uint16_t figure = kShipFigure,
                       std::uint8_t cannons = 6) {
        sim::Ship sh = sim::make_ship("Ship", x, y, figure, owner, 2);
        sh.cargo.resize(4);
        sh.cannons = cannons;
        sh.health = a.figures.get(figure)->ship.max_health;
        a.world.add_ship(sh);
        const std::uint32_t id = a.world.ships().back().id;
        if (owner == kComputer) {
            p.ships.emplace_back().id = id;
        }
        return id;
    }
    void soldiers(sim::PlayerId owner, std::uint16_t island, std::int32_t x, std::int32_t y, std::int32_t n,
                  std::uint16_t figure = kSword) {
        for (std::int32_t k = 0; k < n; ++k) {
            a.add(owner, 2 * ((island == 0 ? 10 : 60) + x) + k % 4, 2 * (10 + y) + k / 4, island);
            a.world.soldiers().back().figure = figure;
        }
    }
    void tower(std::uint16_t island, std::int32_t x, std::int32_t y, sim::PlayerId owner) {
        const auto city = static_cast<std::uint8_t>(island);
        REQUIRE(a.world.island(island).map.place(*a.buildings.by_id(kTower), x, y, 0, 0, owner, city).ok());
        sim::Tower tw;
        tw.island = island;
        tw.x = static_cast<std::uint16_t>(x);
        tw.y = static_cast<std::uint16_t>(y);
        tw.owner = owner;
        tw.figure = 38;  // KANONTURM
        a.world.towers().push_back(tw);
    }
    void start(sim::Treaty peace = sim::Treaty::None) {
        if (peace != sim::Treaty::Signed) {
            REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        }
        if (peace == sim::Treaty::Offered) {
            REQUIRE(a.world.diplomacy().set_peace(a.world, kComputer, kHuman, peace, a.world.time_ms()));
        }
        a.world.island(1).discover(kComputer);
        s = std::make_unique<sim::Simulation>(a.world, a.buildings, a.figures);
        engine = std::make_unique<sim::ai::Engine>(*s, state);
    }
    sim::ai::ShipNote& note(std::uint32_t id) { return *std::ranges::find(p.ships, id, &sim::ai::ShipNote::id); }
    [[nodiscard]] const sim::City& target() const { return *std::as_const(a.world).city(1, 1); }
};

}  // namespace

TEST_CASE("ai military: the Industrialist's ship fights until 28 % of its hull is left, and joins only healthy") {
    // docs/industrialist.md, fleet. 463 of 1600 is 37 of 128, one step above the line.
    struct Look {
        bool stays = false;  // a defender with that hull goes on
        bool joins = false;  // a free ship with that hull is sent
        std::uint32_t spare = 0;
    };
    const auto look = [](std::uint8_t character, std::uint32_t health) {
        WarBoard b(character);
        const std::uint32_t defender = b.ship(kComputer, 42, 24);
        const std::uint32_t free_ship = b.ship(kComputer, 42, 27);
        b.ship(kComputer, 42, 30);  // healthy: together they outgun the enemy
        b.ship(kHuman, 50, 40, kShipFigure, 1);
        b.a.world.ship(defender)->health = b.a.world.ship(free_ship)->health = health;
        b.start();
        b.note(defender).mission = sim::ai::kMissionDefend;
        b.engine->logistics_for(b.p);
        Look out;
        out.stays = b.note(defender).mission == sim::ai::kMissionDefend;
        out.joins = b.note(free_ship).mission == sim::ai::kMissionDefend;
        out.spare = b.engine->hull_to_spare_for(b.p, *b.a.world.ship(defender));
        CHECK(b.engine->fights_on_for(b.p, *b.a.world.ship(defender)) == out.stays);
        return out;
    };
    const Look above = look(who::kIndustrialist, 463);
    CHECK(above.stays);
    CHECK(!above.joins);  // it goes to the yard first
    CHECK(above.spare <= 1);
    const Look at = look(who::kIndustrialist, 462);
    CHECK(!at.stays);
    CHECK(at.spare == 0);
    CHECK(look(who::kIndustrialist, 1600).spare == 1600 - 462);
    CHECK(look(who::kIndustrialist, 1600).joins);
    CHECK(!look(who::kSettler, 463).stays);  // every other computer leaves at three quarters
    CHECK(look(who::kSettler, 1250).stays);
    CHECK(look(who::kSettler, 1600).spare == 1600 - 1200);
}

TEST_CASE("ai military: the Industrialist's ships fire at the biggest warship first, others at the nearest ship") {
    const auto first = [](std::uint8_t character, bool warship) {
        WarBoard b(character);
        for (std::uint32_t k = 0; k < 4; ++k) {
            b.ship(kComputer, 42, 18 + 3 * k);
        }
        const std::uint32_t near = b.ship(kHuman, 45, 30, kShipFigure, 2);
        const std::uint32_t far = b.ship(kHuman, 48, 46, warship ? 27 : kShipFigure, 2);
        b.start();
        b.engine->logistics_for(b.p);
        std::size_t at_near = 0;
        std::size_t at_far = 0;
        for (const sim::Ship& ship : b.a.world.ships()) {
            at_near += ship.owner == kComputer && ship.order == sim::Target::other_ship(near) ? 1U : 0U;
            at_far += ship.owner == kComputer && ship.order == sim::Target::other_ship(far) ? 1U : 0U;
        }
        CHECK((at_near == 0) != (at_far == 0));  // all at the same one
        CHECK(at_near + at_far >= 3);
        return at_far != 0;
    };
    CHECK(first(who::kIndustrialist, true));
    CHECK(!first(who::kIndustrialist, false));
    CHECK(!first(who::kSettler, true));
}

TEST_CASE("ai military: the Industrialist's nearest warship fires at soldiers inside its city") {
    // Which ship is sent at them: 'n'ear, 'f'ar, 'b'oth or none.
    const auto sent = [](std::uint8_t character, std::int32_t x, bool goods = false) {
        WarBoard b(character);
        const std::uint32_t far = b.ship(kComputer, 44, 45);
        const std::uint32_t near = b.ship(kComputer, 42, 28);
        if (goods) {
            b.a.world.ship(near)->cargo[0] = {assets::ware::kFood, 10 * 32};
        }
        b.soldiers(kHuman, 0, x, 14, 1);
        b.start();
        const auto raider = sim::Target::soldier(b.a.world.soldiers().front().id);
        b.engine->logistics_for(b.p);
        const auto at = [&](std::uint32_t id) {
            return b.note(id).mission == sim::ai::kMissionDefend && b.a.world.ship(id)->order == raider;
        };
        return at(near) ? at(far) ? 'b' : 'n' : at(far) ? 'f' : '-';
    };
    CHECK(sent(who::kIndustrialist, 28) == 'n');
    CHECK(sent(who::kIndustrialist, 18) == '-');        // inland, out of the cannons' reach
    CHECK(sent(who::kIndustrialist, 28, true) == 'f');  // a ship with goods keeps its trip
    CHECK(sent(who::kSettler, 28) == '-');
}

TEST_CASE("ai military: the Industrialist sinks a pirate off its coast only where it outguns it") {
    const auto meets = [](std::uint8_t character, std::uint32_t pirates, bool peace = false) {
        constexpr sim::PlayerId kPirates = 2;
        WarBoard b(character, true);
        const std::uint32_t own = b.ship(kComputer, 42, 24);
        b.ship(kComputer, 42, 27);  // it expects of others the cannons its own ships carry
        for (std::uint32_t k = 0; k < pirates; ++k) {
            b.ship(kPirates, 48, 40 + 2 * k, kShipFigure, 3);
        }
        for (const auto& [x, y] : {std::pair{kPirates, kComputer}, std::pair{kComputer, kPirates}}) {
            b.a.world.diplomacy().relation(x, y).peace = peace ? sim::Treaty::Signed : sim::Treaty::None;
        }
        b.start(sim::Treaty::Signed);
        b.engine->logistics_for(b.p);
        return b.note(own).mission == sim::ai::kMissionDefend;
    };
    CHECK(meets(who::kIndustrialist, 1));
    CHECK(!meets(who::kIndustrialist, 2));        // the white flag's rules go on
    CHECK(!meets(who::kIndustrialist, 1, true));  // paid
    CHECK(!meets(who::kSettler, 1));
}

TEST_CASE("ai military: the Industrialist leaves a pirates' nest that harmed it standing") {
    const auto raids = [](std::uint8_t character, std::uint32_t damage) {
        constexpr sim::PlayerId kPirates = 2;
        WarBoard b(character, true);
        b.a.build(kKontor, 0, 4, kPirates, 0, 1);
        b.soldiers(kComputer, 0, 12, 8, 4);
        b.a.world.diplomacy().add_damage(kComputer, kPirates, damage);
        b.start();
        return b.engine->pirate_raid_pays_for(b.p, 0, kPirates);
    };
    CHECK(raids(who::kSettler, 10'000));
    CHECK(!raids(who::kSettler, 0));
    CHECK(!raids(who::kIndustrialist, 10'000));
}

TEST_CASE("ai military: the Industrialist sizes its landing to the soldiers on the island") {
    struct Case {
        std::uint8_t character = who::kIndustrialist;
        std::int32_t own = 12;
        std::int32_t defenders = 0;
        std::uint32_t ships = 3;
    };
    const auto convoy = [](const Case& c, std::uint16_t* lacking = nullptr) {
        WarBoard b(c.character);
        b.soldiers(kComputer, 0, 24, 18, c.own);
        b.soldiers(kHuman, 1, 14, 18, c.defenders);
        for (std::uint32_t k = 0; k < c.ships; ++k) {
            b.ship(kComputer, 42, 20 + 3 * k);
        }
        b.start();
        b.p.strategy.war_target = kHuman;
        const std::size_t n = b.engine->attack_convoy_for(b.p, b.target());
        if (lacking != nullptr) {
            *lacking = b.p.strategy.war_party;
        }
        return n;
    };
    CHECK(convoy({}) == 1);  // one shipload against an undefended city
    CHECK(convoy({.defenders = 5}) >= 2);
    std::uint16_t lacking = 0;
    CHECK(convoy({.own = 4, .defenders = 6}, &lacking) == 0);
    CHECK(lacking != 0);  // its war arms for them
    CHECK(convoy({.defenders = 5, .ships = 1}) == 0);
    // Issue 1210: the other improved computers size theirs too.
    CHECK(convoy({.character = who::kSettler, .own = 4, .defenders = 6}) == 0);
}

TEST_CASE("ai military: the Industrialist's troop ships leave together, enough for the defenders") {
    // One ship has its four soldiers aboard; the other of its attack still boards, or has boarded.
    const auto mission = [](std::uint8_t character, bool boarding, std::int32_t defenders, std::int32_t ashore = 0) {
        WarBoard b(character);
        const std::uint32_t first = b.ship(kComputer, 42, 24);
        const std::uint32_t other = b.ship(kComputer, 42, 27);
        for (const std::uint32_t id : {first, other}) {
            for (std::size_t k = 0; k < (id == first || !boarding ? 4U : 0U); ++k) {
                b.a.world.ship(id)->cargo[k] = {sim::unit_ware(kSword), 1};
            }
            b.a.world.ship(id)->order = sim::Target::city_of(0, 0);
        }
        b.soldiers(kComputer, 0, 24, 18, boarding ? 4 : 0);
        b.soldiers(kHuman, 1, 14, 18, defenders);
        b.soldiers(kComputer, 1, 4, 24, ashore);
        b.start();
        for (const std::uint32_t id : {first, other}) {
            b.note(id).mission = id == first || !boarding ? 6 : 5;
            b.note(id).param = 1U << 8 | 1U;
            b.note(id).counter = 40;
        }
        b.engine->logistics_for(b.p);
        return b.note(first).mission;
    };
    CHECK(mission(who::kIndustrialist, true, 0) == 6);  // it waits
    CHECK(mission(who::kSettler, true, 0) == 6);        // as all improved computers (issue 1210)
    CHECK(mission(who::kIndustrialist, false, 3) == sim::ai::kMissionLanding);
    CHECK(mission(who::kIndustrialist, false, 12) == 2);                            // home again
    CHECK(mission(who::kIndustrialist, false, 12, 3) == sim::ai::kMissionLanding);  // to its own ashore
    CHECK(mission(who::kSettler, false, 12) == 2);
    CHECK(mission(who::kSettler, false, 12, 3) == 2);  // eleven soldiers in all are too few for twelve
}

TEST_CASE("ai military: the Industrialist's party goes home once its war is over and the peace only waits") {
    const auto after = [](std::uint8_t character, sim::Treaty peace) {
        WarBoard b(character);
        const std::uint32_t ship = b.ship(kComputer, 56, 20);
        b.soldiers(kComputer, 1, 4, 20, 4);
        b.start(peace);
        const bool ordered = b.engine->attack_orders_for(b.p, 1, {kHuman});
        return std::pair{ordered, b.note(ship).mission == sim::ai::kMissionFetch};
    };
    CHECK((after(who::kIndustrialist, sim::Treaty::Offered) == std::pair{false, true}));
    CHECK((after(who::kIndustrialist, sim::Treaty::None) == std::pair{true, false}));
    CHECK((after(who::kSettler, sim::Treaty::Offered) == std::pair{true, false}));
}

TEST_CASE("ai military: the Industrialist's cannoneers ashore stand while a defender walks up to their range") {
    // The defender `tiles` away, walking or not; whether the party gets an order `ms` into the war.
    const auto ordered = [](std::uint8_t character, std::int32_t tiles, bool walks, std::uint16_t figure = 13,
                            std::uint64_t ms = 0) {
        WarBoard b(character);
        b.soldiers(kComputer, 1, 4, 24, 4, figure);
        b.soldiers(kHuman, 1, 4 + tiles, 24, 1);
        if (walks) {
            b.a.world.soldiers().back().motion.phase = sim::SoldierMotion::Phase::Run;
        }
        b.start();
        b.a.world.set_time_ms(b.a.world.time_ms() + ms);
        return b.engine->attack_orders_for(b.p, 1, {kHuman});
    };
    CHECK(!ordered(who::kIndustrialist, 11, true));
    CHECK(!ordered(who::kIndustrialist, 11, true, 13, 59'000));
    CHECK(ordered(who::kIndustrialist, 11, true, 13, 60'000));  // one that walks on for good holds them no longer
    CHECK(ordered(who::kIndustrialist, 11, true, 13, 119'000));
    CHECK(ordered(who::kIndustrialist, 11, false));         // it stands: they go on
    CHECK(ordered(who::kIndustrialist, 20, true));          // too far to wait for
    CHECK(ordered(who::kIndustrialist, 4, true));           // inside their range already
    CHECK(ordered(who::kIndustrialist, 11, true, kSword));  // swordsmen gain nothing by standing
    CHECK(ordered(who::kSettler, 11, true));
}

TEST_CASE("ai military: after its war the Industrialist disbands what it would not raise again") {
    struct Case {
        std::uint8_t character = who::kIndustrialist;
        sim::Treaty peace = sim::Treaty::Signed;
        bool arming = false;
        std::uint32_t people = 0;
    };
    const auto left = [](const Case& c) {
        WarBoard b(c.character);
        b.a.world.city(0, 0)->inhabitants.assign(1, c.people);
        b.soldiers(kComputer, 1, 4, 24, 1);  // the only guard there, the first in the list
        b.soldiers(kComputer, 0, 24, 18, 8);
        b.a.world.player(kComputer)->money = 50'000;
        b.start(c.peace);
        b.p.strategy.war_arming = c.arming;
        b.engine->recruit_for(b.p);
        CHECK(b.a.soldiers_on(kComputer, 1) == 1);
        return b.a.soldiers_on(kComputer, 0);
    };
    CHECK(left({}) == 7);
    CHECK(left({.peace = sim::Treaty::None}) == 8);
    CHECK(left({.peace = sim::Treaty::Offered}) == 8);
    CHECK(left({.arming = true}) == 8);
    CHECK(left({.people = 5000}) == 8);  // its inhabitants call for that many
    CHECK(left({.character = who::kSettler}) == 8);
}

TEST_CASE("ai military: the Industrialist's ship shells a Kontor it reaches in its war while no party can land") {
    const auto shells = [](std::uint8_t character, bool own_war, bool tower = false, std::uint32_t health = 1600) {
        WarBoard b(character);
        const std::uint32_t ship = b.ship(kComputer, 50, 24);
        b.a.world.ship(ship)->health = health;
        if (tower) {
            b.tower(1, 2, 12, kHuman);
        }
        b.start();
        b.p.strategy.war_target = own_war ? kHuman : sim::kNoPlayer;
        b.p.target_cursor = 0;  // the next city is the human's
        b.engine->target_scan_for(b.p);
        return b.note(ship).mission == 3;
    };
    CHECK(shells(who::kIndustrialist, true));
    CHECK(!shells(who::kIndustrialist, false));
    CHECK(!shells(who::kIndustrialist, true, true));         // under a tower's fire
    CHECK(!shells(who::kIndustrialist, true, false, 1000));  // not fit for it
    CHECK(!shells(who::kSettler, true));
}

TEST_CASE("ai military: the Industrialist attacks a human or a computer only in a war of its own") {
    struct Case {
        std::uint8_t character = who::kIndustrialist;
        bool own_war = false;
        sim::Treaty peace = sim::Treaty::None;
        std::uint8_t level = 2;
        sim::PlayerRole role = sim::PlayerRole::Human;
    };
    const auto attacks = [](const Case& c) {
        WarBoard b(c.character);
        b.a.world.player(kHuman)->role = c.role;
        sim::World::GameSettings settings = b.a.world.game_settings();
        settings.difficulty = c.level;
        b.a.world.set_game_settings(settings);
        const std::uint32_t ship = b.ship(kComputer, 41, 15);
        b.soldiers(kComputer, 0, 23, 18, 6);
        b.start(c.peace);
        b.p.strategy.war_target = c.own_war ? kHuman : sim::kNoPlayer;
        b.p.target_cursor = 0;  // the next city is the other player's only one
        b.engine->target_scan_for(b.p);
        return b.note(ship).mission == 5;
    };
    for (const auto role : {sim::PlayerRole::Human, sim::PlayerRole::Computer}) {
        CHECK(attacks({.own_war = true, .role = role}));
        CHECK(!attacks({.role = role}));  // a declaration it leaves unanswered
        CHECK(!attacks({.peace = sim::Treaty::Offered, .role = role}));
        CHECK(!attacks({.level = 0, .role = role}));
    }
    for (const auto other : {who::kSettler, sim::ai::character::kTrader, sim::ai::character::kConqueror}) {
        CHECK(attacks({.character = other}));
        CHECK(attacks({.character = other, .peace = sim::Treaty::Offered}));
    }
}

TEST_CASE("ai military: the Industrialist's ships shell a city no longer than its own war on the owner") {
    // The mission left after one look, sailing up or lying there, `war` still on or the peace on offer.
    const auto left = [](std::uint8_t character, std::uint8_t mission, bool war, sim::Treaty peace, bool sails) {
        WarBoard b(character);
        const std::uint32_t ship = b.ship(kComputer, 50, 24);
        b.start(peace);
        b.p.strategy.war_target = war ? kHuman : sim::kNoPlayer;
        b.note(ship).mission = mission;
        b.note(ship).param = 1U << 8 | 1U;
        b.note(ship).counter = 40;
        b.a.world.ship(ship)->order = sim::Target::building(1, 0, 14);
        if (sails) {
            b.a.world.ship(ship)->motion.phase = sim::ShipMotion::Phase::Run;
        }
        b.engine->missions_for(b.p);
        return b.note(ship).mission;
    };
    constexpr auto kShell = sim::ai::kMissionShell;
    constexpr auto kBreach = sim::ai::kMissionBreach;
    for (const bool sails : {false, true}) {
        CHECK(left(who::kIndustrialist, kShell, true, sim::Treaty::None, sails) == kShell);
        CHECK(left(who::kIndustrialist, kShell, false, sim::Treaty::None, sails) == 0);
        CHECK(left(who::kIndustrialist, kShell, false, sim::Treaty::Offered, sails) == 0);
        CHECK(left(who::kSettler, kShell, false, sim::Treaty::Offered, sails) == kShell);
    }
    CHECK(left(who::kIndustrialist, kBreach, true, sim::Treaty::None, true) == kBreach);
    CHECK(left(who::kIndustrialist, kBreach, false, sim::Treaty::Offered, true) == 2);  // home
    CHECK(left(who::kSettler, kBreach, false, sim::Treaty::Offered, true) == kBreach);
}

TEST_CASE("ai military: the Industrialist's ship leaves a Kontor it shells for its own island in danger") {
    enum class Danger : std::uint8_t { None, Soldier, Fleet };
    const auto after = [](std::uint8_t character, Danger danger) {
        WarBoard b(character);
        const std::uint32_t ship = b.ship(kComputer, 50, 24);
        if (danger == Danger::Soldier) {
            b.soldiers(kHuman, 0, 28, 14, 1);
        } else if (danger == Danger::Fleet) {
            b.ship(kHuman, 42, 28, kShipFigure, 1);
        }
        b.start();
        b.p.strategy.war_target = kHuman;
        b.note(ship).mission = sim::ai::kMissionShell;
        b.note(ship).param = 1U << 8 | 1U;
        b.a.world.ship(ship)->order = sim::Target::building(1, 0, 14);
        b.engine->logistics_for(b.p);
        return b.note(ship).mission;
    };
    CHECK(after(who::kIndustrialist, Danger::None) == sim::ai::kMissionShell);
    CHECK(after(who::kIndustrialist, Danger::Soldier) == sim::ai::kMissionDefend);
    CHECK(after(who::kIndustrialist, Danger::Fleet) == sim::ai::kMissionDefend);
    CHECK(after(who::kSettler, Danger::Soldier) == sim::ai::kMissionShell);
    CHECK(after(who::kSettler, Danger::Fleet) == sim::ai::kMissionShell);
}

TEST_CASE("ai military: the Industrialist's landing counts only the soldiers that sail with it") {
    // Two ships with four soldiers each, the wait of the first over: the other still boards, lies at
    // the yard, or is ready with its own wait left. The missions of both after two looks.
    enum class Other : std::uint8_t { Boards, Repairs, Ready, UnderWay };
    const auto after = [](Other other, std::int32_t defenders) {
        WarBoard b(who::kIndustrialist);
        const std::uint32_t first = b.ship(kComputer, 42, 24);
        const std::uint32_t second = b.ship(kComputer, 42, 27);
        for (const std::uint32_t id : {first, second}) {
            for (std::size_t k = 0; k < 4; ++k) {
                b.a.world.ship(id)->cargo[k] = {sim::unit_ware(kSword), 1};
            }
            b.a.world.ship(id)->order = sim::Target::city_of(0, 0);
        }
        b.a.world.ship(second)->repairing = other == Other::Repairs;
        b.soldiers(kHuman, 1, 14, 18, defenders);
        b.start();
        b.p.strategy.war_target = kHuman;
        for (const std::uint32_t id : {first, second}) {
            b.note(id).mission = 6;
            b.note(id).param = 1U << 8 | 1U;
            b.note(id).counter = id == first ? 0 : 40;
        }
        if (other == Other::Boards) {
            b.note(second).mission = 5;
            b.a.world.ship(second)->motion.phase = sim::ShipMotion::Phase::Run;  // not there yet
        } else if (other == Other::UnderWay) {
            b.note(second).mission = sim::ai::kMissionLanding;
            b.note(second).param = kHuman;
            b.a.world.ship(second)->motion.phase = sim::ShipMotion::Phase::Run;
        }
        b.engine->missions_for(b.p);
        b.engine->missions_for(b.p);
        return std::pair{int{b.note(first).mission}, int{b.note(second).mission}};
    };
    constexpr int kSails = sim::ai::kMissionLanding;
    CHECK((after(Other::Ready, 5) == std::pair{kSails, kSails}));
    CHECK((after(Other::Boards, 5).first == 2));
    CHECK((after(Other::Repairs, 5) == std::pair{2, 6}));
    CHECK((after(Other::Boards, 1) == std::pair{kSails, 5}));         // enough without the other
    CHECK((after(Other::UnderWay, 5) == std::pair{kSails, kSails}));  // the other left: it joins at once
}

TEST_CASE("ai military: the Industrialist's war orders one ship when none can land its soldiers") {
    struct Case {
        std::uint8_t character = who::kIndustrialist;
        bool war = true;
        std::int32_t soldiers = 4;
        std::uint8_t cannons = 0;
        std::uint16_t figure = kShipFigure;
        std::int32_t money = 20'000;
    };
    // The target after two looks, less the ships there are.
    const auto more = [](const Case& c) {
        WarBoard b(c.character);
        b.ship(kComputer, 42, 24, c.figure, c.cannons);
        b.soldiers(kComputer, 0, 24, 18, c.soldiers);
        b.a.world.player(kComputer)->money = c.money;
        b.start();
        b.p.strategy.war_target = c.war ? kHuman : sim::kNoPlayer;
        b.engine->update_fleet_target_for(b.p);
        const std::int32_t first = b.p.fleet_target;
        b.engine->update_fleet_target_for(b.p);
        CHECK(b.p.fleet_target == first);
        // With that ship built and still unarmed the target asks for no other.
        if (first == 2) {
            b.ship(kComputer, 42, 27, 27, 0);
            b.engine->update_fleet_target_for(b.p);
            CHECK(b.p.fleet_target <= first);
        }
        return first - 1;
    };
    CHECK(more({}) == 1);
    CHECK(more({.war = false}) == 0);
    CHECK(more({.soldiers = 3}) == 0);               // nobody to land yet
    CHECK(more({.cannons = 6}) == 0);                // the ship it has takes them
    CHECK(more({.cannons = 0, .figure = 27}) == 0);  // a warship that only waits for its cannons
    CHECK(more({.money = -10}) == 0);
    CHECK(more({.character = who::kSettler}) == 0);
}

TEST_CASE("ai military: the Industrialist's large yard builds the large warship when the gold allows it") {
    const auto ordered = [](std::uint8_t character, std::int32_t money, std::uint32_t skip) {
        WarBoard b(character);
        b.a.build(20820, 24, 4, kComputer, 0);
        b.a.world.add_cost_building(sim::CostBuilding{sim::CostBuilding::Kind::Shipyard, 0, 24, 4, true});
        b.a.world.player(kComputer)->money = money;
        b.start();
        b.p.yard_valid = true;
        b.p.yard_x = 24;
        b.p.yard_y = 4;
        for (std::uint32_t k = 0; k < skip; ++k) {
            (void)b.a.world.random(sim::RandomStream::Ai).next();
        }
        b.engine->order_ship_for(b.p);
        for (const sim::CostBuilding& y : b.a.world.cost_buildings()) {
            if (y.kind == sim::CostBuilding::Kind::Shipyard) {
                return static_cast<int>(y.order);
            }
        }
        return -1;
    };
    bool merchant = false;
    for (std::uint32_t skip = 0; skip < 8; ++skip) {
        CHECK(ordered(who::kIndustrialist, 50'000, skip) == 3);
        merchant = merchant || ordered(who::kSettler, 50'000, skip) == 1;
        CHECK(ordered(who::kIndustrialist, 2'400, skip) != 3);  // less than its price
    }
    CHECK(merchant);  // the draw of every other computer
}

TEST_CASE("ai military: the Industrialist's castle trains cannoneers first for its war") {
    const auto trained = [](std::uint8_t character, bool war, std::uint32_t cannons = 10) {
        WarBoard b(character);
        b.a.build(kCastle, 8, 4, kComputer, 0);
        sim::CostBuilding castle;
        castle.kind = sim::CostBuilding::Kind::Castle;
        castle.island = 0;
        castle.x = 8;
        castle.y = 4;
        castle.weapons = {0, 320, 320};
        b.a.world.add_cost_building(castle);
        sim::City& home = *b.a.world.city(0, 0);
        home.inhabitants = {2000};
        home.ensure_ware(assets::ware::kCannons);
        home.goods[assets::ware::kMuskets] = 10 * 32;
        home.goods[assets::ware::kCannons] = cannons * 32;
        b.a.world.player(kComputer)->money = 90'000;
        b.soldiers(kHuman, 0, 28, 14, 2);  // in its city: it trains beyond the budget
        b.start();
        b.p.strategy.war_target = war ? kHuman : sim::kNoPlayer;
        b.engine->recruit_for(b.p);
        for (const sim::CostBuilding& c : b.a.world.cost_buildings()) {
            if (c.kind == sim::CostBuilding::Kind::Castle && !c.slots.empty()) {
                return static_cast<int>(c.slots.front().figure);
            }
        }
        return 0;
    };
    CHECK(trained(who::kIndustrialist, true) == 13);
    CHECK(trained(who::kIndustrialist, false) == 9);
    CHECK(trained(who::kIndustrialist, true, 3) == 9);  // the last cannons are for towers and ships
    CHECK(trained(who::kSettler, true) == 9);
}

namespace {

/// The ships of the computer sent to the enemy's island (kMissionDefend there), by what they are told.
struct Sweep {
    std::size_t at_ship = 0;
    std::size_t at_home = 0;
    std::size_t off_yard = 0;
    bool operator==(const Sweep&) const = default;
};

Sweep sweep_of(const WarBoard& b) {
    Sweep out;
    for (const sim::ai::ShipNote& n : b.p.ships) {
        if (n.mission == sim::ai::kMissionDefend && n.param == 1) {
            const sim::Target& at = std::as_const(b.a.world).ship(n.id)->order;
            out.at_ship += at.kind == sim::Target::Kind::Ship ? 1U : 0U;
            out.at_home += at.kind == sim::Target::Kind::City ? 1U : 0U;
            out.off_yard += at.kind == sim::Target::Kind::Position ? 1U : 0U;
        }
    }
    return out;
}

}  // namespace

TEST_CASE("ai military: the Industrialist's warships go together against a fleet out of its towers' reach") {
    struct Case {
        std::uint8_t character = who::kIndustrialist;
        std::uint32_t enemies = 1;
        bool tower = false;
        bool far = false;     // one of the three ships is not at home
        bool threat = false;  // a further enemy ship off its own island
        bool goods = false;   // one of the three has goods aboard
        bool war = true;
        sim::Treaty peace = sim::Treaty::None;
        bool known = true;
    };
    const auto sent = [](const Case& c) {
        WarBoard b(c.character);
        b.ship(kComputer, 42, 24);
        const std::uint32_t second = b.ship(kComputer, 42, 26);
        b.ship(kComputer, c.far ? 20 : 42, c.far ? 4 : 22);
        if (c.goods) {
            b.a.world.ship(second)->cargo[0] = {assets::ware::kFood, 10 * 32};
        }
        for (std::uint32_t k = 0; k < c.enemies; ++k) {
            b.ship(kHuman, 78 + 3 * k, 46);
        }
        if (c.threat) {
            b.ship(kHuman, 50, 40);
        }
        if (c.tower) {
            b.tower(1, 18, 28, kHuman);
        }
        b.start(c.peace);
        if (!c.known) {
            b.a.world.island(1).discovered.clear();
        }
        b.p.strategy.war_target = c.war ? kHuman : sim::kNoPlayer;
        b.engine->logistics_for(b.p);
        return sweep_of(b);
    };
    CHECK((sent({}) == Sweep{3, 0, 0}));
    CHECK((sent({.enemies = 2}) == Sweep{3, 0, 0}));
    CHECK((sent({.enemies = 3}) == Sweep{}));        // no quarter to spare
    CHECK((sent({.tower = true}) == Sweep{}));       // they would fight in its fire
    CHECK((sent({.far = true}) == Sweep{0, 3, 0}));  // they gather first
    CHECK((sent({.threat = true}) == Sweep{}));      // its own island comes first
    CHECK((sent({.goods = true}) == Sweep{2, 0, 0}));
    CHECK((sent({.war = false}) == Sweep{}));
    CHECK((sent({.peace = sim::Treaty::Offered}) == Sweep{}));
    CHECK((sent({.known = false}) == Sweep{}));
    CHECK((sent({.character = who::kSettler}) == Sweep{}));
}

TEST_CASE("ai military: the Industrialist's gathering fleet leaves without a ship that does not come") {
    WarBoard b(who::kIndustrialist);
    b.ship(kComputer, 42, 24);
    b.ship(kComputer, 42, 26);
    b.ship(kComputer, 20, 4);  // it does not move: no time passes
    b.ship(kHuman, 78, 46, kShipFigure, 1);
    b.start();
    b.p.strategy.war_target = kHuman;
    int passes = 0;
    while (sweep_of(b).at_ship == 0 && passes < 60) {
        b.engine->logistics_for(b.p);
        ++passes;
    }
    CHECK(sweep_of(b).at_ship == 2);
    CHECK(passes > 10);
    CHECK(passes < 30);
    // Under way it takes no latecomer, and the peace ends it.
    b.engine->logistics_for(b.p);
    CHECK((sweep_of(b) == Sweep{2, 0, 0}));
    REQUIRE(b.a.world.diplomacy().set_peace(b.a.world, kComputer, kHuman, sim::Treaty::Offered, b.a.world.time_ms()));
    b.engine->logistics_for(b.p);
    CHECK((sweep_of(b) == Sweep{}));
}

TEST_CASE("ai military: the Industrialist's warships lie off an enemy yard and meet what it launches") {
    const auto board = [](std::uint32_t ships, bool yard, bool tower = false,
                          std::uint8_t character = who::kIndustrialist) {
        auto b = std::make_unique<WarBoard>(character);
        for (std::uint32_t k = 0; k < ships; ++k) {
            b->ship(kComputer, 42 + 2 * (k / 3), 22 + 2 * (k % 3));  // all at the Kontor
        }
        if (yard) {
            b->a.build(20820, 24, 24, kHuman, 1);
            b->a.world.add_cost_building(sim::CostBuilding{sim::CostBuilding::Kind::Shipyard, 1, 24, 24, true});
        }
        if (tower) {
            b->tower(1, 28, 22, kHuman);
        }
        b->start();
        b->p.strategy.war_target = kHuman;
        b->engine->logistics_for(b->p);
        return b;
    };
    CHECK((sweep_of(*board(4, true)) == Sweep{0, 0, 3}));
    CHECK((sweep_of(*board(2, true)) == Sweep{0, 0, 2}));
    CHECK((sweep_of(*board(1, true)) == Sweep{}));
    CHECK((sweep_of(*board(4, false)) == Sweep{}));
    CHECK((sweep_of(*board(4, true, false, who::kSettler)) == Sweep{}));
    // Out of a tower's reach (7.5 tiles) beside the yard.
    const auto covered = board(3, true, true);
    REQUIRE((sweep_of(*covered) == Sweep{0, 0, 3}));
    const sim::Target at = covered->a.world.ship(covered->p.ships.front().id)->order;
    const auto dx = static_cast<std::int32_t>(at.x) - (60 + 28);
    const auto dy = static_cast<std::int32_t>(at.y) - (10 + 22);
    CHECK(std::max(std::abs(dx), std::abs(dy)) >= 6);
    CHECK(dx * dx + dy * dy >= 49);
    // They sail there and stay, their orders as given.
    const auto there = board(3, true);
    const sim::Rules fleet_rules = sim::Rules::open1602();
    sim::Fleet fleet(there->a.world, there->a.buildings, there->a.figures, fleet_rules);
    for (std::uint32_t ms = 0; ms < 180'000; ms += sim::Simulation::kTickMs) {
        there->a.world.set_time_ms(there->a.world.time_ms() + sim::Simulation::kTickMs);
        fleet.tick(sim::Simulation::kTickMs);
        if (ms % 10'000 == 0) {
            there->engine->logistics_for(there->p);
        }
    }
    CHECK((sweep_of(*there) == Sweep{0, 0, 3}));
    for (const sim::Ship& ship : there->a.world.ships()) {
        CHECK(std::abs(static_cast<std::int32_t>(ship.x) - static_cast<std::int32_t>(ship.order.x)) <= 3);
        CHECK(std::abs(static_cast<std::int32_t>(ship.y) - static_cast<std::int32_t>(ship.order.y)) <= 3);
    }
    // A new ship is met; the water off the yard is left for a landing.
    const auto b = board(3, true);
    b->ship(kHuman, 94, 40);
    b->engine->logistics_for(b->p);
    CHECK((sweep_of(*b) == Sweep{3, 0, 0}));
    const auto l = board(2, true);
    l->soldiers(kComputer, 0, 24, 18, 6);
    CHECK(l->engine->attack_convoy_for(l->p, l->target()) == 1);
}

TEST_CASE("ai military: the Industrialist's party razes exposed services before houses once no defender is left") {
    const auto at_school = [](std::uint8_t character, bool defender = false, bool tower = false) {
        WarBoard b(character);
        b.a.build(20821, 4, 24, kHuman, 1);
        b.soldiers(kComputer, 1, 4, 20, 12);
        if (defender) {
            b.soldiers(kHuman, 1, 26, 26, 1);
        }
        if (tower) {
            b.tower(1, 8, 28, kHuman);
        }
        b.start();
        CHECK(b.engine->attack_orders_for(b.p, 1, {kHuman}));
        std::size_t n = 0;
        for (const sim::Soldier& s : b.a.world.soldiers()) {
            n += s.owner == kComputer && s.target == sim::Target::building(1, 4, 24) ? 1U : 0U;
        }
        return n;
    };
    CHECK(at_school(who::kIndustrialist) == 2);  // the Kontor and the market come first
    CHECK(at_school(who::kIndustrialist, true) == 0);
    CHECK(at_school(who::kIndustrialist, false, true) == 0);
    CHECK(at_school(who::kSettler) == 0);
}

TEST_CASE("ai military: the Industrialist's party razes what stands far from a tower before it storms the tower") {
    // docs/industrialist.md, siege. The tower stands over the market in the west, the party
    // in the east beside the houses.
    struct Look {
        std::size_t tower = 0;
        std::size_t other = 0;
    };
    struct Setup {
        std::int32_t x = 27;  // the party
        bool house = true;    // the houses beside it are out of the tower's reach
        bool war = true;      // the war is its own
        bool defender = false;
        bool own_city = false;
    };
    const auto look = [](std::uint8_t character, const Setup& set) {
        WarBoard b(character);
        b.tower(1, 4, 10, kHuman);
        if (set.own_city) {
            b.a.build(kKontor, 27, 2, kComputer, 1, 2);
        }
        b.soldiers(kComputer, 1, set.x, 24, 12);
        if (set.defender) {
            b.soldiers(kHuman, 1, 8, 8, 1);
        }
        if (!set.house) {                       // none out of its reach
            b.a.world.towers().front().x = 14;  // the tower reaches the houses too
            REQUIRE(b.a.world.island(1).map.place(*b.a.buildings.by_id(kTower), 14, 10, 0, 0, kHuman, 1).ok());
        }
        b.start();
        b.p.strategy.war_target = set.war ? kHuman : sim::kNoPlayer;
        b.engine->attack_orders_for(b.p, 1, {kHuman});
        Look out;
        for (const sim::Soldier& s : b.a.world.soldiers()) {
            if (s.owner == kComputer && s.target.kind == sim::Target::Kind::Building) {
                (s.target.y == 10 ? out.tower : out.other) += 1U;
            }
        }
        return out;
    };
    const Look far = look(who::kIndustrialist, {});
    CHECK(far.other != 0);
    CHECK(far.tower == 0);
    const Look shared = look(who::kIndustrialist, {.own_city = true});
    CHECK(shared.other != 0);
    CHECK(shared.tower == 0);
    CHECK(look(who::kIndustrialist, {.x = 5}).tower == 12);          // it landed at the tower
    CHECK(look(who::kIndustrialist, {.house = false}).tower == 12);  // nothing out of its reach
    CHECK(look(who::kIndustrialist, {.war = false}).tower == 12);
    CHECK(look(who::kIndustrialist, {.defender = true}).tower == 12);
    CHECK(look(who::kSettler, {}).tower == 12);
}

TEST_CASE("ai military: the Industrialist's small party waits for the ship that reinforces it") {
    const auto ordered = [](std::uint8_t character, std::uint8_t mission, std::int32_t defenders) {
        WarBoard b(character);
        const std::uint32_t ship = b.ship(kComputer, 42, 24);
        b.soldiers(kComputer, 1, 4, 20, 4);
        b.soldiers(kHuman, 1, 8, 20, defenders);
        b.start();
        b.note(ship).mission = mission;
        b.note(ship).param = mission == sim::ai::kMissionLanding ? kHuman : 1U << 8 | 1U;
        return b.engine->attack_orders_for(b.p, 1, {kHuman});
    };
    CHECK(!ordered(who::kIndustrialist, 5, 6));
    CHECK(!ordered(who::kIndustrialist, sim::ai::kMissionLanding, 6));
    CHECK(!ordered(who::kIndustrialist, 4, 6));  // outnumbered even when nobody can come yet
    CHECK(!ordered(who::kIndustrialist, 5, 4));  // wait for the extra margin when a ship is coming
    CHECK(ordered(who::kIndustrialist, 4, 4));
    CHECK(ordered(who::kIndustrialist, 5, 2));  // enough of them
    CHECK(ordered(who::kSettler, 5, 6));
    // Those ashore count for the party that joins them.
    const auto convoy = [](std::int32_t ashore) {
        WarBoard b(who::kIndustrialist);
        b.ship(kComputer, 42, 24);
        b.soldiers(kComputer, 0, 24, 18, 4);
        b.soldiers(kComputer, 1, 4, 24, ashore);
        b.soldiers(kHuman, 1, 14, 18, 6);
        b.start();
        return b.engine->attack_convoy_for(b.p, b.target());
    };
    CHECK(convoy(0) == 0);
    CHECK(convoy(6) == 1);
}

TEST_CASE("ai military: the Industrialist's ship with goods aboard joins no attack") {
    const auto convoy = [](std::uint8_t character, bool goods) {
        WarBoard b(character);
        const std::uint32_t ship = b.ship(kComputer, 42, 24);
        b.soldiers(kComputer, 0, 24, 18, 6);
        if (goods) {
            b.a.world.ship(ship)->cargo[0] = {assets::ware::kFood, 10 * 32};
        }
        b.start();
        b.engine->start_attack_for(b.p, b.target(), 2);
        return b.note(ship).mission == 5;
    };
    CHECK(convoy(who::kIndustrialist, false));
    CHECK(!convoy(who::kIndustrialist, true));
    CHECK(convoy(who::kSettler, true));
}

TEST_CASE(
    "ai military: against an enemy team the Industrialist's unarmed ships sail along, but not with goods aboard") {
    const auto sails = [](std::uint8_t character, bool goods) {
        WarBoard b(character);
        b.ship(kComputer, 42, 24);
        const std::uint32_t unarmed = b.ship(kComputer, 42, 28);
        b.a.world.ship(unarmed)->cannons = 0;
        if (goods) {
            b.a.world.ship(unarmed)->cargo[0] = {assets::ware::kFood, 10 * 32};
        }
        b.start();
        b.a.world.player(kHuman)->team = 1;
        b.a.world.player(kComputer)->team = 2;
        b.p.strategy.stances.resize(b.a.world.players().size());
        b.p.strategy.stances[kHuman] = sim::ai::stance::kPressure;
        return std::ranges::count(b.engine->landing_ship_ids(b.p), unarmed) != 0;
    };
    CHECK(sails(who::kIndustrialist, false));
    CHECK(!sails(who::kIndustrialist, true));
    CHECK(sails(who::kSettler, true));
}

TEST_CASE("ai military: beside its own city the Industrialist razes only the city of its war target") {
    // Its city and four soldiers on the human's island. What they are ordered against after one look:
    // the human's city, a soldier or nothing.
    struct Look {
        std::size_t city = 0;
        std::size_t soldier = 0;
    };
    struct Setup {
        bool war = false;
        sim::Treaty peace = sim::Treaty::None;
        std::int32_t enemy_x = -1;  // an enemy soldier there
        bool razing = false;        // the four already fire at the human's market
    };
    const auto look = [](std::uint8_t character, const Setup& set) {
        WarBoard b(character);
        b.a.build(kKontor, 27, 4, kComputer, 1, 2);
        b.soldiers(kComputer, 1, 24, 5, 4);
        if (set.razing) {
            for (sim::Soldier& s : b.a.world.soldiers()) {
                s.target = sim::Target::building(1, 10, 14);
            }
        }
        if (set.enemy_x >= 0) {
            b.soldiers(kHuman, 1, set.enemy_x, 10, 1);
        }
        b.start(set.peace);
        b.p.strategy.war_target = set.war ? kHuman : sim::kNoPlayer;
        b.engine->attack_orders_for(b.p, 1, {kHuman});
        Look out;
        for (const sim::Soldier& s : b.a.world.soldiers()) {
            out.city += s.owner == kComputer && s.target.kind == sim::Target::Kind::Building ? 1U : 0U;
            out.soldier += s.owner == kComputer && s.target.kind == sim::Target::Kind::Soldier ? 1U : 0U;
        }
        return out;
    };
    constexpr auto kOffered = sim::Treaty::Offered;
    CHECK(look(who::kIndustrialist, {.war = true}).city == 4);
    CHECK(look(who::kIndustrialist, {}).city == 0);
    CHECK(look(who::kIndustrialist, {.peace = kOffered}).city == 0);
    CHECK(look(who::kIndustrialist, {.razing = true}).city == 0);  // called off
    CHECK(look(who::kIndustrialist, {.war = true, .razing = true}).city == 4);
    // A hostile soldier in the open is met still, not one whose peace is pending.
    CHECK(look(who::kIndustrialist, {.enemy_x = 22}).soldier != 0);
    CHECK(look(who::kIndustrialist, {.peace = kOffered, .enemy_x = 22}).soldier == 0);
    // The others keep to the shared rule.
    CHECK(look(who::kSettler, {}).city == 4);
    CHECK(look(who::kSettler, {.peace = kOffered}).city == 4);
    CHECK(look(who::kSettler, {.razing = true}).city == 4);
}

TEST_CASE("ai military: the Industrialist's ships shelling towers come home when the free ones are too weak") {
    struct Setup {
        std::uint32_t enemies = 0;  // ships off its island, as strong as one of its own
        bool raider = false;        // a soldier in its city
        std::uint32_t idle = 0;     // free warships at home
        bool troops = false;        // soldiers aboard those that shell
    };
    // How many of the two that shell still do after one look.
    const auto shelling = [](std::uint8_t character, const Setup& set) {
        WarBoard b(character);
        const std::array ships{b.ship(kComputer, 50, 24), b.ship(kComputer, 50, 27)};
        for (std::uint32_t k = 0; k < set.idle; ++k) {
            b.ship(kComputer, 42, 18 + 3 * k);
        }
        for (std::uint32_t k = 0; k < set.enemies; ++k) {
            b.ship(kHuman, 42, 30 + 3 * k);
        }
        if (set.raider) {
            b.soldiers(kHuman, 0, 28, 14, 1);
        }
        b.tower(1, 4, 14, kHuman);
        b.start();
        b.p.strategy.war_target = kHuman;
        for (const std::uint32_t id : ships) {
            b.note(id).mission = sim::ai::kMissionBreach;
            b.note(id).param = 1U << 8 | 1U;
            b.note(id).counter = 40;
            b.a.world.ship(id)->order = sim::Target::building(1, 4, 14);
            if (set.troops) {
                b.a.world.ship(id)->cargo[0] = {sim::unit_ware(kSword), 1};
            }
        }
        b.engine->fleet_defense_for(b.p);
        return std::ranges::count(ships, sim::ai::kMissionBreach, [&](std::uint32_t id) { return b.note(id).mission; });
    };
    CHECK(shelling(who::kIndustrialist, {}) == 2);
    CHECK(shelling(who::kIndustrialist, {.enemies = 1}) == 0);
    CHECK(shelling(who::kIndustrialist, {.enemies = 1, .idle = 2}) == 2);  // those at home are enough
    CHECK(shelling(who::kIndustrialist, {.enemies = 4}) == 2);             // too few with them too
    CHECK(shelling(who::kIndustrialist, {.raider = true}) == 1);           // one against soldiers
    CHECK(shelling(who::kIndustrialist, {.raider = true, .idle = 1}) == 2);
    CHECK(shelling(who::kIndustrialist, {.enemies = 1, .troops = true}) == 2);
    CHECK(shelling(who::kSettler, {.enemies = 1}) == 2);
    CHECK(shelling(who::kSettler, {.raider = true}) == 2);
}

TEST_CASE("ai military: the Industrialist's troops wait while its warships defend an own island") {
    // A troop ship ready to sail, a tower over the only beach, the other warship away.
    const auto mission = [](std::uint8_t character, bool defends) {
        WarBoard b(character);
        const std::uint32_t troops = b.ship(kComputer, 42, 24);
        const std::uint32_t other = b.ship(kComputer, 42, 27);
        b.a.world.ship(troops)->cargo[0] = {sim::unit_ware(kSword), 1};
        for (std::int32_t y = 2; y < 30; y += 6) {
            b.tower(1, 3, y, kHuman);
        }
        b.start();
        b.p.strategy.war_target = kHuman;
        b.note(troops).mission = 6;
        b.note(troops).param = 1U << 8 | 1U;
        b.note(troops).counter = 5;
        b.a.world.ship(troops)->order = sim::Target::city_of(0, 0);
        b.note(other).mission = defends ? sim::ai::kMissionDefend : std::uint8_t{4};
        b.engine->missions_for(b.p);
        return b.note(troops).mission;
    };
    CHECK(mission(who::kIndustrialist, true) == 6);
    CHECK(mission(who::kIndustrialist, false) != 6);
    CHECK(mission(who::kSettler, true) != 6);
}

TEST_CASE("ai military: the Industrialist's outnumbered party holds even without a reinforcement ship") {
    struct Setup {
        std::int32_t party = 4;
        std::int32_t defenders = 6;
        std::int32_t home = 0;      // soldiers at the Kontor
        std::uint32_t ship_x = 50;  // 0: no ship
        bool tower = false;         // over the water off the party
    };
    struct Look {
        bool ordered = false;
        bool fetched = false;
        std::size_t razing = 0;
    };
    const auto look = [](std::uint8_t character, const Setup& set) {
        WarBoard b(character);
        const std::uint32_t ship = set.ship_x != 0 ? b.ship(kComputer, set.ship_x, 30) : 0;
        b.soldiers(kComputer, 1, 2, 20, set.party);
        b.a.world.soldiers().back().target = sim::Target::building(1, 10, 14);
        b.soldiers(kHuman, 1, 26, 26, set.defenders);
        if (set.home != 0) {
            b.soldiers(kComputer, 0, 24, 18, set.home);
        }
        if (set.tower) {
            for (std::int32_t y = 2; y < 30; y += 6) {
                b.tower(1, 3, y, kHuman);
            }
        }
        b.start();
        b.p.strategy.war_target = kHuman;
        Look out;
        out.ordered = b.engine->attack_orders_for(b.p, 1, {kHuman});
        if (!out.ordered) {
            b.engine->attack_orders_for(b.p, 1, {kHuman});  // still holds on the next visit
        }
        out.fetched = set.ship_x != 0 && b.note(ship).mission == sim::ai::kMissionFetch;
        for (const sim::Soldier& s : b.a.world.soldiers()) {
            out.razing += s.owner == kComputer && s.target.kind == sim::Target::Kind::Building ? 1U : 0U;
        }
        return out;
    };
    for (const Setup set : {Setup{}, Setup{.ship_x = 57}, Setup{.home = 6}, Setup{.tower = true}, Setup{.ship_x = 0}}) {
        const Look held = look(who::kIndustrialist, set);
        CHECK(!held.ordered);
        CHECK(!held.fetched);
        CHECK(held.razing == 0);
    }
    CHECK(look(who::kIndustrialist, {.party = 8}).ordered);
    const Look other = look(who::kSettler, {});
    CHECK(other.ordered);
    CHECK(!other.fetched);
}

TEST_CASE("ai military: the Industrialist's party boards the ship and gets off at home after a peace offer") {
    WarBoard b(who::kIndustrialist);
    const std::uint32_t ship = b.ship(kComputer, 57, 30);
    b.soldiers(kComputer, 1, 1, 20, 4);
    b.soldiers(kHuman, 1, 26, 26, 6);
    b.start(sim::Treaty::Offered);
    b.p.strategy.war_target = sim::kNoPlayer;
    // Until all four stand on its own island: the simulation's own computer player may board them again.
    std::ptrdiff_t aboard = 0;
    std::ptrdiff_t home = 0;
    for (std::int32_t k = 0; k < 12 && home < 4; ++k) {
        b.engine->attack_orders_for(b.p, 1, {kHuman});
        b.engine->missions_for(b.p);
        for (std::uint32_t ms = 0; ms < 10'000; ms += sim::Simulation::kTickMs) {
            b.s->tick();
        }
        aboard = std::max(aboard, std::ranges::count_if(b.a.world.ship(ship)->cargo, [](const sim::CargoSlot& c) {
                              return sim::is_soldier_ware(c.ware);
                          }));
        home = std::ranges::count_if(b.a.world.soldiers(), [](const sim::Soldier& s) {
            return s.owner == kComputer && s.island == 0 && !s.away();
        });
    }
    CHECK(aboard == 4);
    CHECK(home == 4);
}

TEST_CASE("ai military: the Industrialist sizes its landing to the towers over every market") {
    // The way from the beach to the first market is free; three inland towers guard the second.
    const auto board = [](std::uint8_t character, std::int32_t soldiers, bool towers) {
        auto b = std::make_unique<WarBoard>(character);
        b->a.build(kMarket, 20, 13, kHuman, 1);
        if (towers) {
            for (std::int32_t k = 0; k < 3; ++k) {
                b->tower(1, 20 + k, 16, kHuman);
            }
        }
        for (std::uint32_t k = 0; k < 4; ++k) {
            b->ship(kComputer, 42, 18 + 3 * k);
        }
        b->soldiers(kComputer, 0, 24, 18, soldiers, 13);
        b->start();
        b->p.strategy.war_target = kHuman;
        return b;
    };
    const auto convoy = [&](std::uint8_t character, std::int32_t soldiers, bool tower) {
        const auto b = board(character, soldiers, tower);
        return b->engine->attack_convoy_for(b->p, b->target());
    };
    CHECK(convoy(who::kIndustrialist, 4, false) == 1);
    const std::size_t few = convoy(who::kIndustrialist, 4, true);
    const std::size_t many = convoy(who::kIndustrialist, 16, true);
    CHECK(few == 0);  // the war arms for the rest (note_war_party)
    CHECK(many > 1);
    CHECK(convoy(who::kSettler, 4, true) == 0);  // as all improved computers (issue 1210)
    CHECK(convoy(who::kSettler, 16, true) > 1);
    // A ship ready with too few for it does not sail either.
    const auto sails = [&](std::uint8_t character, bool tower) {
        const auto b = board(character, 0, tower);
        const std::uint32_t ship = b->p.ships[2].id;  // at the Kontor
        for (std::size_t hold = 0; hold < 2; ++hold) {
            b->a.world.ship(ship)->cargo[hold] = {sim::unit_ware(13), 1};
        }
        b->a.world.ship(ship)->order = sim::Target::city_of(0, 0);
        b->note(ship).mission = 6;
        b->note(ship).param = 1U << 8 | 1U;
        b->note(ship).counter = 5;
        b->engine->missions_for(b->p);
        return b->note(ship).mission == 7;
    };
    CHECK(sails(who::kIndustrialist, false));
    CHECK(!sails(who::kIndustrialist, true));
    CHECK(!sails(who::kSettler, true));
}

TEST_CASE("ai war plan: a war that ends calls back every ship on its way against the enemy") {
    // Ships shelling a wall, gathering and landing by surprise went on, and broke the peace.
    Coast a;
    a.build(kKontor, 28, 14, kComputer, 0);
    a.build(kKontor, 0, 14, kHuman, 1);
    const std::uint32_t city = 1U << 8U | 1U;
    const std::uint32_t surprise = std::uint32_t{kHuman} << 24U | city;
    const std::uint32_t other = 7U << 24U | city;
    const std::pair<std::uint8_t, std::uint32_t> missions[] = {{5, city},
                                                               {sim::ai::kMissionLanding, kHuman},
                                                               {8, kHuman},
                                                               {sim::ai::kMissionBreach, city},
                                                               {sim::ai::kMissionStage, surprise},
                                                               {sim::ai::kMissionSurprise, surprise},
                                                               {sim::ai::kMissionStage, other},
                                                               {1, city}};
    sim::ai::State state;
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.strategy.war_target = kHuman;
    std::uint32_t y = 12;
    for (const auto& [mission, param] : missions) {
        sim::Ship ship = sim::make_ship("Ship", 45, y++, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        sim::ai::ShipNote& n = p.ships.emplace_back();
        n.id = a.world.ships().back().id;
        n.mission = mission;
        n.param = param;
    }
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::ai::Engine engine(s, state);
    engine.end_war_for(p);
    for (std::size_t k = 0; k < p.ships.size(); ++k) {
        CHECK((p.ships[k].mission != 0) == (k >= 6));  // against another player, or no attack at all
    }
}

TEST_CASE("ai diplomacy: signing peace recalls the attacks on that player, not a ship at the island of its number") {
    // A mission's parameter is a player, a city or an island: here the player is 0, as is the computer's island.
    REQUIRE(kHuman == 0);
    const std::uint32_t city = 1U << 8U | 1U;         // the human's
    const std::uint32_t unknown = 1U << 8U | kHuman;  // no such city: its index is no player either
    const std::uint32_t surprise = std::uint32_t{kHuman} << 24U | city;
    struct Case {
        std::uint8_t mission;
        std::uint32_t param;
        bool recalled;
    };
    const Case cases[] = {{sim::ai::kMissionDefend, 0, false},
                          {sim::ai::kMissionFetch, 0, false},
                          {10, 0, false},  // a scout
                          {1, 0, false},   // troops from its own city
                          {sim::ai::kMissionBreach, unknown, false},
                          {sim::ai::kMissionLanding, kHuman + 2U, false},  // another player's
                          {sim::ai::kMissionShell, city, true},
                          {5, city, true},
                          {6, city, true},
                          {sim::ai::kMissionLanding, kHuman, true},
                          {8, kHuman, true},
                          {9, kHuman, true},
                          {sim::ai::kMissionBreach, city, true},
                          {sim::ai::kMissionStage, surprise, true},
                          {sim::ai::kMissionSurprise, surprise, true},
                          {sim::ai::kMissionTakeover, city, true}};
    Treaties a(sim::ai::character::kIndustrialist);
    std::uint32_t y = 12;
    for (const Case& c : cases) {
        a.world.add_ship(sim::make_ship("Ship", 45, y++, kShipFigure, kComputer, 2));
        sim::ai::ShipNote& n = a.p.ships.emplace_back();
        n.id = a.world.ships().back().id;
        n.mission = c.mission;
        n.param = c.param;
    }
    a.war(kHuman, kComputer);
    REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::Offered, 0));
    a.run([&](sim::ai::Engine& engine) { engine.diplomacy_for(a.p); });
    REQUIRE(a.towards_human().peace == sim::Treaty::Signed);
    for (std::size_t k = 0; k < std::size(cases); ++k) {
        const sim::ai::ShipNote& n = a.p.ships[k];
        const bool kept = n.mission == cases[k].mission && n.param == cases[k].param;
        if (kept == cases[k].recalled) {
            std::printf("mission %d, parameter %u\n", int{cases[k].mission}, cases[k].param);
        }
        CHECK(kept != cases[k].recalled);
    }
}

TEST_CASE("ai war plan: computers start no war on each other with the rule off (Rules::computer_wars)") {
    for (const bool wars : {true, false}) {
        for (const auto role : {sim::PlayerRole::Human, sim::PlayerRole::Computer}) {
            const bool fights = wars || role == sim::PlayerRole::Human;
            for (const bool ally : {false, true}) {
                Coast a;
                std::vector<sim::Player> players = a.world.players();
                players.emplace_back();
                constexpr sim::PlayerId kAlly = 2;
                a.world.set_players(players);
                a.world.player(kHuman)->role = role;
                a.world.player(kComputer)->money = 100'000;
                auto settings = a.world.game_settings();
                settings.difficulty = 2;
                a.world.set_game_settings(settings);
                a.build(kKontor, 28, 14, kComputer, 0);
                a.build(kKontor, 0, 14, kHuman, 1);
                a.add(kComputer, 68, 56, 0);
                sim::Rules rules;
                rules.computer_wars = wars;
                sim::Simulation s(a.world, a.buildings, a.figures, rules);
                sim::ai::State state;
                sim::ai::Engine engine(s, state);
                sim::ai::AiPlayer p;
                p.player = kComputer;
                p.cities = 1;
                p.home_valid = true;
                p.max_stage = sim::ai::stage::kMain;
                p.strategy.character = sim::ai::character::kConqueror;
                p.strategy.stances.resize(players.size());
                constexpr std::uint64_t kNow = 3'600'000;
                a.world.set_time_ms(kNow);
                if (ally) {
                    // An ally asked for help against the rival: it joins that war.
                    sim::Diplomacy& d = a.world.diplomacy();
                    REQUIRE(d.set_alliance(a.world, kComputer, kAlly, sim::Treaty::Offered, kNow));
                    REQUIRE(d.set_alliance(a.world, kAlly, kComputer, sim::Treaty::Signed, kNow));
                    d.relation(kComputer, kAlly).trust = sim::kTrustMax;
                    p.strategy.help_asks.emplace_back(std::uint32_t{kAlly} * sim::ai::kHelpKey + kHuman, kNow);
                    engine.plan_strategy_for(p);
                    CHECK((p.strategy.war_target == kHuman) == fights);
                    CHECK(a.world.diplomacy().hostile(kComputer, kHuman) == fights);
                } else {
                    // A war of its own on the rival it presses: first it arms.
                    p.strategy.stances[kHuman] = sim::ai::stance::kPressure;
                    engine.war_plan_for(p);
                    CHECK(p.strategy.war_arming == fights);
                }
            }
        }
    }
    CHECK(!sim::Rules::original().computer_wars);
}

TEST_CASE(
    "ai war plan: a computer of a fixed team fights the other team, whatever its character, and offers no peace") {
    for (const auto who : {sim::ai::character::kTrader, sim::ai::character::kIndustrialist}) {
        for (const bool teams : {true, false}) {
            Coast a;
            a.world.player(kHuman)->role = sim::PlayerRole::Computer;
            a.world.player(kComputer)->money = 100'000;
            if (teams) {
                a.world.player(kHuman)->team = 1;
                a.world.player(kComputer)->team = 2;
            }
            auto settings = a.world.game_settings();
            settings.difficulty = 2;
            a.world.set_game_settings(settings);
            a.build(kKontor, 28, 14, kComputer, 0);
            a.build(kKontor, 0, 14, kHuman, 1);
            a.add(kComputer, 68, 56, 0);
            sim::Rules rules;
            rules.computer_wars = false;  // asks for no war of the computer's own, but the teams are at war
            sim::Simulation s(a.world, a.buildings, a.figures, rules);
            sim::ai::State state;
            sim::ai::Engine engine(s, state);
            sim::ai::AiPlayer p;
            p.player = kComputer;
            p.cities = 1;
            p.home_valid = true;
            p.max_stage = sim::ai::stage::kMain;
            p.strategy.character = who;
            sim::ai::CityPlan& plan = p.plans.emplace_back();
            plan.stage = sim::ai::stage::kMain;
            p.strategy.stances.resize(a.world.players().size());
            p.strategy.stances[kHuman] = sim::ai::stance::kPressure;
            a.world.set_time_ms(3'600'000);
            engine.war_plan_for(p);
            CHECK(p.strategy.war_arming == teams);
            if (teams) {
                p.strategy.war_target = kHuman;
                engine.end_war_for(p);
                CHECK(a.world.diplomacy().relation(kComputer, kHuman).peace == sim::Treaty::None);
            }
        }
    }
}

TEST_CASE("ai war plan: an improved computer declares war only with a city in reach of its soldiers and ships") {
    // Half of the wars ended without an attack (issue 1210). Without a ship it arms for one, against
    // guards it cannot beat it does neither. On an enemy team it does for guards a party it can pay beats, and arms in
    // the war.
    // An aggressor plans a war on an enemy team as every character, else it raids.
    using namespace sim::ai::character;
    for (const auto& [character, guards, ships, teams, war, arms] : {std::tuple{kConqueror, 0, 1, false, true, false},
                                                                     {kAggressor, 0, 1, false, false, false},
                                                                     {kAggressor, 8, 2, true, true, false},
                                                                     {kConqueror, 0, 0, false, false, true},
                                                                     {kConqueror, 30, 2, false, false, false},
                                                                     {kConqueror, 30, 2, true, false, false},
                                                                     {kConqueror, 8, 2, false, false, false},
                                                                     {kConqueror, 8, 2, true, true, false},
                                                                     {kConqueror, 8, 0, true, false, true}}) {
        Coast a;
        a.world.player(kHuman)->team = teams ? 1 : 0;
        a.world.player(kComputer)->team = teams ? 2 : 0;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kMarket, 18, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        a.build(kMarket, 6, 6, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.build(kHouse, 12 + 3 * k, 20, kHuman, 1);
        }
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        for (std::int32_t k = 0; k < guards; ++k) {
            a.add(kHuman, 2 * (60 + 10) + k % 10, 2 * (10 + 16) + k / 10, 1);
        }
        for (std::int32_t k = 0; k < ships; ++k) {
            sim::Ship ship =
                sim::make_ship("Ship", 41, 15 + 2 * static_cast<std::uint32_t>(k), kShipFigure, kComputer, 2);
            ship.cargo.resize(4);
            ship.cannons = 4;
            a.world.add_ship(ship);
        }
        a.world.player(kHuman)->role = sim::PlayerRole::Computer;
        a.world.player(kComputer)->money = 100'000;
        a.world.island(1).discover(kComputer);
        auto settings = a.world.game_settings();
        settings.difficulty = 2;
        a.world.set_game_settings(settings);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.cities = 1;
        p.home_valid = true;
        p.max_stage = sim::ai::stage::kMain;
        p.strategy.character = character;
        p.strategy.stances.resize(a.world.players().size());
        p.strategy.stances[kHuman] = sim::ai::stance::kPressure;
        for (const sim::Ship& o : a.world.ships()) {
            sim::ai::ShipNote n;
            n.id = o.id;
            p.ships.push_back(n);
        }
        a.world.set_time_ms(3'600'000);
        engine.war_plan_for(p);
        CHECK((p.strategy.war_target == kHuman) == war);
        CHECK(p.strategy.war_arming == arms);
    }
}

TEST_CASE("ai war plan: gold carries an army against an enemy team that its income does not") {
    // Six soldiers cost more than the arming budget of 20000 gold; for a war's length the gold pays them.
    for (const auto& [teams, money] : {std::pair{false, 20'000}, {true, 20'000}, {true, 5'500}}) {
        Coast a;
        a.figures = make_figures(false, nullptr, false, "20");
        a.world.player(kHuman)->role = sim::PlayerRole::Computer;
        a.world.player(kHuman)->team = teams ? 1 : 0;
        a.world.player(kComputer)->team = teams ? 2 : 0;
        a.world.player(kComputer)->money = money;
        a.build(kKontor, 28, 14, kComputer, 0);
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
        }
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.cities = 1;
        p.home_valid = true;
        p.strategy.stances.resize(a.world.players().size());
        p.strategy.stances[kHuman] = sim::ai::stance::kPressure;
        CHECK(engine.war_carried_for(p) == (teams && money == 20'000));
    }
}

TEST_CASE("ai: a computer of a team gives its ships up once it can found no city any more") {
    for (const auto& [teams, city, goods, plan, money, gives_up] : {std::tuple{true, false, false, true, 2'000, true},
                                                                    {true, false, false, false, 20'000, true},
                                                                    {true, false, false, true, 20'000, true},
                                                                    {true, false, true, true, 2'000, false},
                                                                    {true, false, true, true, -1, true},
                                                                    {true, true, false, true, -1, false},
                                                                    {false, false, false, true, -1, false}}) {
        Coast a;
        a.buildings = make_buildings("", true);
        a.world.player(kHuman)->team = teams ? 1 : 0;
        a.world.player(kComputer)->team = teams ? 2 : 0;
        a.world.player(kComputer)->money = money;
        if (city) {
            a.build(kKontor, 28, 14, kComputer, 0);
        }
        sim::Ship ship = sim::make_ship("Ship", 41, 15, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        if (goods) {
            ship.cargo[0].ware = a.buildings.materials().wood;
            ship.cargo[0].amount = 32 * 50;
            ship.cargo[1].ware = a.buildings.materials().tools;
            ship.cargo[1].amount = 32 * 50;
        }
        a.world.add_ship(ship);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.max_stage = sim::ai::stage::kMain;
        p.has_plan = plan;
        p.home_valid = city;
        p.cities = city ? 1 : 0;
        engine.logistics_for(p);
        const bool gone = a.world.ships().empty() || a.world.ships().front().sinking;
        CHECK(gone == gives_up);
    }
}

TEST_CASE("ai alliances: an improved computer notices a war declared in the very step of its last look") {
    // Only wars younger than the time between two looks counted, so one declared right after the
    // look, or while a look was late, never had it ask its ally for help.
    for (const auto& [declared, late, asks] :
         {std::tuple{0, 0, true}, {1'000, 0, true}, {1'000, 60'000, true}, {-1'000, 0, false}}) {
        Coast a;
        std::vector<sim::Player> players = a.world.players();
        players.emplace_back();
        players.emplace_back();
        constexpr sim::PlayerId kAlly = 2;
        constexpr sim::PlayerId kEnemy = 3;
        a.world.set_players(players);
        a.build(kKontor, 28, 14, kComputer, 0);
        sim::Diplomacy& d = a.world.diplomacy();
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.cities = 1;
        p.home_valid = true;
        constexpr std::uint64_t kLook = 3'600'000;
        a.world.set_time_ms(kLook);
        REQUIRE(d.set_alliance(a.world, kComputer, kAlly, sim::Treaty::Offered, kLook));
        REQUIRE(d.set_alliance(a.world, kAlly, kComputer, sim::Treaty::Signed, kLook));
        d.relation(kComputer, kAlly).trust = sim::kTrustMax;
        engine.plan_strategy_for(p);
        REQUIRE(d.allied(kComputer, kAlly));
        REQUIRE(p.strategy.next_ms > kLook);
        REQUIRE(p.strategy.asks_made.empty());
        REQUIRE(d.set_peace(a.world, kEnemy, kComputer, sim::Treaty::None,
                            kLook + static_cast<std::uint64_t>(std::int64_t{declared})));
        a.world.set_time_ms(p.strategy.next_ms + static_cast<std::uint64_t>(late));
        engine.plan_strategy_for(p);
        CHECK(!p.strategy.asks_made.empty() == asks);
        // Once is enough.
        p.strategy.asks_made.clear();
        a.world.set_time_ms(p.strategy.next_ms);
        engine.plan_strategy_for(p);
        CHECK(p.strategy.asks_made.empty());
    }
}

TEST_CASE("ai landing: an aggressor's raid goes on to the houses once no market or Kontor stands (issue 1235)") {
    // The soldiers razed the markets and the Kontor and then stood among the houses.
    const auto houses_attacked = [](sim::PlayerId war_target, bool tower) {
        Coast a;
        a.figures = make_figures(false, "3.0");
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kHouse, 12, 22, kHuman, 1);
        a.build(kHouse, 18, 22, kHuman, 1);
        REQUIRE(a.world.island(1).map.place(*a.buildings.by_id(kKontorDestroyed), 0, 14, 0, 0, kHuman, 1).ok());
        a.world.city(1, 1)->warehouse_x = std::uint16_t{0};
        a.world.city(1, 1)->warehouse_y = std::uint16_t{14};
        if (tower) {
            REQUIRE(a.world.island(1).map.place(*a.buildings.by_id(kTower), 25, 5, 0, 0, kHuman, 1).ok());
        }
        for (std::int32_t k = 0; k < 4; ++k) {
            a.add(kComputer, 2 * (60 + 10) + k, 2 * (10 + 20), 1);
        }
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.strategy.character = sim::ai::character::kAggressor;
        p.strategy.raid = war_target != sim::kNoPlayer;
        p.strategy.war_target = war_target;
        (void)engine.attack_orders_for(p, 1, {kHuman});
        return std::ranges::count_if(a.world.soldiers(), [&](const sim::Soldier& u) {
            if (u.target.kind != sim::Target::Kind::Building) {
                return false;
            }
            const auto* b = a.buildings.by_sprite(a.world.island(1).map.top(u.target.x, u.target.y).sprite);
            return b != nullptr && b->id == kHouse;
        });
    };
    CHECK(houses_attacked(kHuman, false) == 4);
    CHECK(houses_attacked(kHuman, true) == 0);           // a tower still defends the city
    CHECK(houses_attacked(sim::kNoPlayer, false) == 0);  // the raid is over
}

TEST_CASE("ai landing: an empty supply ship fetches stranded soldiers when no other ship is free (issue 1235)") {
    // With every ship on supply runs the soldiers of a razed city stood there for good.
    const auto fetches = [](bool goods, bool second) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.add(kComputer, 2 * (60 + 4), 2 * (10 + 10 + 2 * k), 1);
        }
        for (std::uint32_t k = 0; k < (second ? 2U : 1U); ++k) {
            sim::Ship ship = sim::make_ship("Ship", 45 - 3 * k, 15 + 5 * k, kShipFigure, kComputer, 2);
            ship.cargo.resize(4);
            if (goods) {
                ship.cargo[0].ware = 1;
                ship.cargo[0].amount = 32;
            }
            a.world.add_ship(ship);
        }
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        for (const sim::Ship& o : a.world.ships()) {
            sim::ai::ShipNote n;
            n.id = o.id;
            n.supply = p.ships.empty();  // the first, nearer to the soldiers
            p.ships.push_back(n);
        }
        std::vector<std::uint32_t> soldiers;
        for (const sim::Soldier& u : a.world.soldiers()) {
            soldiers.push_back(u.id);
        }
        engine.fetch_stranded(p, 1, soldiers);
        std::vector<bool> out;
        for (const sim::ai::ShipNote& n : p.ships) {
            out.push_back(n.mission == sim::ai::kMissionFetch);
        }
        return out;
    };
    CHECK(fetches(false, false) == std::vector<bool>{true});
    CHECK(fetches(true, false) == std::vector<bool>{false});          // its goods go to the city first
    CHECK(fetches(false, true) == (std::vector<bool>{false, true}));  // the free ship before it
}

TEST_CASE("ai landing: the garrison of a quiet colony goes to a war on an enemy team, but for a guard") {
    // A third of an army stood in the colonies while the attacks wanted for soldiers.
    for (const auto& [garrison, enemy, fetched] :
         {std::tuple{12, false, 8}, std::tuple{11, false, 0}, std::tuple{12, true, 0}}) {
        Coast a;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kComputer, 1);
        for (std::int32_t k = 0; k < garrison + 1; ++k) {
            a.add(kComputer, 2 * 24, 2 * (10 + k), 0);
        }
        for (std::int32_t k = 0; k < garrison; ++k) {
            a.add(kComputer, 2 * (60 + 4), 2 * (10 + 8) + k, 1);
        }
        if (enemy) {
            a.add(kHuman, 2 * (60 + 20), 2 * (10 + 20), 1);
        }
        sim::Ship ship = sim::make_ship("Ship", 45, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(12);
        a.figures.get(kShipFigure)->ship.cargo_slots = 12;
        a.world.add_ship(ship);
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
        a.world.island(1).discover(kComputer);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        sim::ai::ShipNote n;
        n.id = a.world.ships().front().id;
        p.ships.push_back(n);
        engine.fetch_garrisons(p);
        CHECK((p.ships.front().mission == sim::ai::kMissionFetch) == (fetched != 0));
        if (fetched != 0) {
            p.ships.front().counter = 1;
            engine.fetch_aboard(p, a.world.ships().front(), p.ships.front());
        }
        CHECK(std::ranges::count_if(a.world.soldiers(), [](const sim::Soldier& u) {
                  return u.island == 1 && u.target.kind == sim::Target::Kind::Ship;
              }) == fetched);
    }
}

TEST_CASE(
    "ai landing: a razed city is taken over with a Kontor on its ruin instead of razing its houses (issue 1235)") {
    Coast a;
    a.buildings = make_buildings("", true);
    const auto& m = a.buildings.materials();
    a.build(kKontor, 28, 14, kComputer, 0);
    for (std::int32_t k = 0; k < 6; ++k) {
        a.build(kHouse, 5 + 3 * k, 20, kComputer, 0);
        a.build(kHouse, 5 + 3 * k, 22, kHuman, 1);
    }
    REQUIRE(a.world.island(1).map.place(*a.buildings.by_id(kKontorDestroyed), 0, 14, 0, 0, kHuman, 1).ok());
    a.world.city(1, 1)->warehouse_x = std::uint16_t{0};
    a.world.city(1, 1)->warehouse_y = std::uint16_t{14};
    for (std::int32_t k = 0; k < 4; ++k) {
        a.add(kComputer, 2 * (60 + 10) + k, 2 * (10 + 20), 1);
    }
    sim::Ship ship = sim::make_ship("Ship", 45, 25, kShipFigure, kComputer, 2);
    ship.cargo.resize(4);
    a.world.add_ship(ship);
    a.world.player(kComputer)->money = 200000;
    for (const std::uint8_t ware : {m.wood, m.tools}) {
        a.world.city(0, 0)->ensure_ware(ware);
        a.world.city(0, 0)->goods[ware] = 30 * 32;
    }
    REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
    a.world.island(1).discover(kComputer);

    // `gold`: whether the computer can pay for a city more; `peace`: signed while the ship is under
    // way; `tools_at`: when the tools the home city lacks come in.
    const auto taken_over = [&](bool gold, bool peace, std::uint32_t tools_at = 0) {
        sim::World world = a.world;
        if (!gold) {
            world.player(kComputer)->money = 100;
        }
        if (tools_at != 0) {
            world.city(0, 0)->goods[m.tools] = 0;
        }
        sim::Simulation s(world, a.buildings, a.figures);
        run(s, 65'000);
        if (tools_at != 0) {
            run(s, tools_at - 65'000);
            world.city(0, 0)->goods[m.tools] = 30 * 32;
        }
        if (peace) {
            REQUIRE(world.diplomacy().set_peace(world, kHuman, kComputer, sim::Treaty::Signed, world.time_ms()));
        }
        run(s, 60'000);
        const sim::City* c = world.city(1, 1);
        const bool taken = c != nullptr && c->owner == kComputer;
        const auto houses = std::ranges::count(world.houses(), std::uint16_t{1}, &sim::House::island);
        const auto guards = std::ranges::count(world.soldiers(), std::uint16_t{1}, &sim::Soldier::island);
        CHECK(!taken || (houses > 0 && guards == 4));
        return taken;
    };
    CHECK(taken_over(true, false));
    CHECK(taken_over(true, false, 100'000));  // the ship waits for them, the houses are spared
    CHECK(!taken_over(false, false));
    CHECK(!taken_over(true, true));
}
