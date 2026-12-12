// SPDX-License-Identifier: GPL-3.0-or-later
// A computer's attack from the sea (BT-1): at war, it picks an enemy city with a
// market or Kontor, sends an armed ship home for the soldiers beside its Kontor, plans a landing on
// a beach near the target's market and puts the troops ashore there.

#include <cstdint>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "../../engine/sim/src/ai/ai_engine.hpp"
#include "../test_framework.hpp"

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
constexpr std::uint16_t kSword = 1;
constexpr std::uint16_t kShipFigure = 21;

constexpr sim::PlayerId kHuman = 0;
constexpr sim::PlayerId kComputer = 1;

/// `food`: the global Nahrung (what an inhabitant eats), none without.
assets::BuildingTable make_buildings(const std::string& food = "") {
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
            "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Radius: 14\n  EndObj\n"
            "  @Nummer: +1\n  Id: 20809\n  Kind: 14\n  Gfx: 40\n  Size: 4, 3\n  Maxenergy: 20\n  NoShotFlg: 1\n"
            "  Ruinenr: 255\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 16\n  EndObj\n"
            "  @Nummer: +1\n  Id: 20605\n  Kind: 14\n  Gfx: 50\n  Size: 2, 2\n  Maxenergy: 20\n  NoShotFlg: 1\n"
            "  Ruinenr: 255\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 0\n    Radius: 6\n  EndObj\n"
            "  @Nummer: +1\n  Id: 22501\n  Kind: 4\n  Gfx: 60\n  Size: 1, 1\n  Maxenergy: 6\n  NoShotFlg: 1\n"
            "  Ruinenr: 255\n"
            "  @Nummer: +1\n  Id: 21304\n  Kind: 10\n  Gfx: 70\n  Size: 1, 1\n  Maxenergy: 4\n  NoShotFlg: 1\n"
            "  @Nummer: +1\n  Id: 22601\n  Kind: 6\n  Gfx: 80\n  Size: 1, 1\n  Maxenergy: 55\n  NoShotFlg: 1\n"
            "  Ruinenr: 255\n"  // a stone tower
            "  Objekt: HAUS_BAUKOST\n    Money: 300\n  EndObj\n"
            "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// With `guns` the ship fires (a range and a reload time), as a warship in the game data; with
/// `tower` a tower's figure (KANONTURM, 38) of that Hitpoint; with `slow` a second ship of the
/// same kind (22) that sails at a 25th of its speed; `upkeep` what a soldier (kind 1) costs a minute.
assets::FigureTable make_figures(bool guns = false, const char* tower = nullptr, bool slow = false,
                                 const char* upkeep = "0") {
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
                   std::uint32_t second_x = 60)
        : buildings(make_buildings(food)) {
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
                         std::uint32_t* landed = nullptr, bool slow = false, std::uint32_t aboard = 0) {
        Coast a;
        a.figures = make_figures(true, tower_hit, slow);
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
    // both ships take soldiers from home and land them together. Six soldiers: the second ship
    // takes two, too few alone, but the convoy's six are enough, and the ships take them on board
    // without calling each other's over.
    std::uint32_t landed = 0;
    CHECK(play(true, "6.0", towers, whole, {{10, 10}}, 6, &landed));
    CHECK(landed == 6);
    CHECK(!play(true, "6.0", towers, whole, {{10, 10}}, 4));
    // The second ship of the convoy sails slowly: the first, off the beach long before it, lands
    // no party too small alone, and the convoy turns home.
    CHECK(!play(true, "6.0", towers, whole, {{10, 10}}, 6, &landed, true));
    CHECK(landed == 0);
    // Four soldiers still aboard the first ship and four at home, too few alone: the convoy counts
    // both (trace trS: soldiers aboard were left out of the party).
    CHECK(play(true, "6.0", towers, whole, {{10, 10}}, 4, &landed, false, 4));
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

TEST_CASE("ai landing: an improved computer starts no attack its landing would end at once") {
    // plan_landing ends a landing with 8 of the computer's soldiers on the island; the original's
    // attack_ok starts one up to 10. An improved computer's attack_ok holds to the 8, so that no
    // ship sails only to turn home.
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
    }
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
            for (std::int32_t k = 0; k < 6; ++k) {
                a.add(kComputer, 2 * (10 + 23) + k, 2 * (10 + 18), 0);
            }
        }
        for (std::uint32_t k = 0; k < 8; ++k) {  // a convoy of two with six soldiers, six warships
            sim::Ship ship = sim::make_ship("Ship", 41, 15 + 4 * k, kShipFigure, kComputer, 2);
            ship.cargo.resize(4);
            ship.cannons = 4;
            for (std::size_t h = 0; aboard && k < 2 && h < (k == 0 ? 4U : 2U); ++h) {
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
    play("8.0", false, ok, shelled, called_off);
    CHECK(!ok);
    play("6.0", false, ok, shelled, called_off);
    CHECK(ok);
    play("8.0", true, ok, shelled, called_off);
    CHECK(!shelled);
    CHECK(called_off);
    play("6.0", true, ok, shelled, called_off);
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
    const auto war_left = [](std::int32_t money, bool classic) {
        Coast a;
        a.world.player(kComputer)->money = money;
        a.build(kKontor, 28, 14, kComputer, 0);
        a.build(kKontor, 0, 14, kHuman, 1);
        REQUIRE(a.world.diplomacy().set_peace(a.world, kHuman, kComputer, sim::Treaty::None, a.world.time_ms()));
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
    CHECK(!war_left(0, false));  // broke for a colony: the war ends
    CHECK(war_left(0, true));    // the original's computers: as before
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

TEST_CASE("ai settle: only the aggressor loads its colony ship from its home Kontor with another own one in reach") {
    // Review round 8: the home Kontor named for every improved computer changed the others; they
    // keep the first own Kontor in reach (Fleet::transfer), the aggressor loads from home.
    const auto wood_aboard = [](std::uint8_t character) {
        Coast a(0, -1, "1.3", 44);                 // a channel of four tiles between the islands
        a.build(kKontor, 1, 14, kComputer, 1, 1);  // first in world order, empty, in reach across it
        a.build(kKontor, 28, 14, kComputer, 0, 0);
        a.build(kMarket, 18, 14, kComputer, 0, 0);
        sim::Ship ship = sim::make_ship("Ship", 41, 25, kShipFigure, kComputer, 2);
        ship.cargo.resize(4);
        a.world.add_ship(ship);
        a.world.set_time_ms(3'600'000);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::City& home = *a.world.city(0, 0);
        const auto& m = a.buildings.materials();
        for (const std::uint8_t w : {m.wood, m.tools, m.bricks}) {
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
        p.cities = 2;
        p.max_stage = sim::ai::stage::kCitizens;
        p.strategy.character = character;
        p.settle.ship = a.world.ships().front().id;  // booked and at home
        p.settle.load_ms = 3'600'000;
        p.settle.load_food = false;
        engine.continue_colony_load_for(p);
        return a.world.ship(p.settle.ship)->load(m.wood);
    };
    CHECK(wood_aboard(sim::ai::character::kSettler) == 0);  // as before: the empty first Kontor
    CHECK(wood_aboard(sim::ai::character::kAggressor) != 0);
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
