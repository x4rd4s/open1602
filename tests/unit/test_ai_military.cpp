// SPDX-License-Identifier: GPL-3.0-or-later
// The computers' soldiers on an island (BT-1, the island controller): at peace
// they gather at their Kontor or, without a city there, are disbanded; at war they go for the
// enemy's soldiers, or for the markets, Kontor and houses of an enemy city on the island. Every
// 6 s a colony sends the soldiers beside its Kontor to guard a market, and a city with a castle
// trains units there until its army is half again as strong as the strongest human one.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "../../engine/sim/src/ai/ai_engine.hpp"
#include "../test_framework.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/world.hpp"

using namespace o1602;

namespace {

constexpr std::uint32_t kGround = 20101;
constexpr std::uint32_t kHouse = 20103;
constexpr std::uint32_t kKontor = 20108;
constexpr std::uint32_t kMarket = 20809;
constexpr std::uint32_t kCastle = 22521;
constexpr std::uint32_t kSwordsmith = 20511;
constexpr std::uint32_t kWall = 20902;
constexpr std::uint32_t kGate = 20304;
constexpr std::uint32_t kTree = 20202;
constexpr std::uint32_t kTower = 22601;
constexpr std::uint32_t kRuin = 22602;
constexpr std::uint16_t kSword = 1;

constexpr sim::PlayerId kHuman = 0;
constexpr sim::PlayerId kComputer = 1;

assets::BuildingTable make_buildings() {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}, {"BGRUPPE", 5}};
    const auto doc = assets::cod::parse(
        "Objekt: BGRUPPE\n  Nummer: 0\n  Prozent: 0\n  Maxwohn: 8\n  Steuer: 1.4\nEndObj\n"
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n"  // open ground
        "  @Nummer: 1\n  Id: 20103\n  Kind: 14\n  Gfx: 2\n  Size: 2, 2\n  Maxenergy: 20\n  NoShotFlg: 1\n"
        "  Ruinenr: 255\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 0\n    Radius: 6\n  EndObj\n"  // a house
        "  @Nummer: 2\n  Id: 20108\n  Kind: 35\n  Gfx: 30\n  Size: 2, 2\n  Maxenergy: 20\n  NoShotFlg: 1\n"
        "  KreuzBase: 6\n  Ausbauflg: 1\n  Ruinenr: 255\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Radius: 8\n  EndObj\n"  // Kontor
        "  @Nummer: 3\n  Id: 20809\n  Kind: 14\n  Gfx: 40\n  Size: 4, 3\n  Maxenergy: 20\n  NoShotFlg: 1\n"
        "  Ruinenr: 255\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 16\n  EndObj\n"  // market
        "  @Nummer: 4\n  Id: 22521\n  Kind: 14\n  Gfx: 60\n  Size: 3, 3\n  Maxenergy: 20\n  NoShotFlg: 1\n"
        "  Ruinenr: 255\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 15\n    Maxware: 3\n    Prodmenge: 2\n  EndObj\n"  // castle
        "  @Nummer: 5\n  Id: 20511\n  Kind: 14\n  Gfx: 70\n  Size: 2, 2\n  Maxenergy: 20\n  NoShotFlg: 1\n"
        "  Ruinenr: 255\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Ware: 11\n    Rohstoff: 10\n    Radius: 4\n  EndObj\n"  // swords
        "  @Nummer: 6\n  Id: 20902\n  Kind: 4\n  Gfx: 80\n  Size: 1, 1\n  Maxenergy: 20\n  NoShotFlg: 1\n"
        "  Ruinenr: 255\n"  // a stone wall
        "  @Nummer: 7\n  Id: 20304\n  Kind: 3\n  Gfx: 81\n  Size: 1, 1\n  Maxenergy: 20\n  NoShotFlg: 1\n"
        "  Ruinenr: 255\n"  // a gate
        "  @Nummer: 8\n  Id: 20202\n  Kind: 10\n  Gfx: 90\n  Size: 1, 1\n  Maxenergy: 3\n  NoShotFlg: 1\n"
        "  Ruinenr: 255\n"  // a tree
        "  @Nummer: 9\n  Id: 22601\n  Kind: 6\n  Gfx: 100\n  Size: 1, 1\n  Maxenergy: 55\n  NoShotFlg: 1\n"
        "  Ruinenr: 255\n"                                                    // a stone tower
        "  @Nummer: 10\n  Id: 22602\n  Kind: 12\n  Gfx: 110\n  Size: 1, 1\n"  // a ruin
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

assets::FigureTable make_figures() {
    const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: FIGUR\n"
        "  Nummer: 1\n  Kind: 1\n  Gfx: 0\n  Blocknr: 1\n  Speed: 260\n  Shotradius: 0.75\n  Maxstepcnt: 1\n"
        "  Rohstoff: 11\n  Rohmenge: 3\n  Worktime: 0.8\n  Shottime: 0.6\n  Maxenergy: 20\n  Hitpoint: 1.0\n"
        "EndObj\n",
        types);
    auto table = assets::FigureTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// A world of 120 x 40 tiles with an island of open ground (80 x 20 at 10, 10) and an islet
/// (8 x 8 at 100, 10). Player 0 is human, 1 a computer without a ship.
struct Island {
    assets::BuildingTable buildings = make_buildings();
    assets::FigureTable figures = make_figures();
    sim::World world{120, 40};

    Island() {
        std::vector<sim::Player> players(2);
        players[kHuman].role = sim::PlayerRole::Human;
        players[kComputer].role = sim::PlayerRole::Computer;
        players[kComputer].money = 20000;
        world.set_players(players);
        add_island(10, 10, 80, 20);
        add_island(100, 10, 8, 8);
    }

    void add_island(std::uint32_t at_x, std::uint32_t at_y, std::int32_t width, std::int32_t height) {
        sim::IslandMap map(static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height));
        for (std::int32_t y = 0; y < height; ++y) {
            for (std::int32_t x = 0; x < width; ++x) {
                REQUIRE(map.place(*buildings.by_id(kGround), x, y, 0, 0).ok());
            }
        }
        map.capture_ground();
        REQUIRE(world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), at_x, at_y}).ok());
    }

    /// A building of city `city` of `owner` at tile (x, y) of the island, with its house or
    /// production entry; a Kontor is the city's warehouse.
    void build(std::uint32_t id, std::int32_t x, std::int32_t y, sim::PlayerId owner, std::uint8_t city,
               std::uint16_t island = 0) {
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
            world.add_house(h);
        }
        if (id == kKontor || id == kMarket || id == kCastle || id == kSwordsmith) {
            sim::Production p;
            p.island = island;
            p.x = ux;
            p.y = uy;
            world.set_production(p);
        }
        if (id == kCastle) {
            sim::CostBuilding castle;
            castle.kind = sim::CostBuilding::Kind::Castle;
            castle.island = island;
            castle.x = ux;
            castle.y = uy;
            castle.weapons = {10 * 32, 0, 0};
            world.add_cost_building(castle);
        }
        if (id == kKontor) {
            world.city(island, city)->warehouse_x = ux;
            world.city(island, city)->warehouse_y = uy;
        }
    }

    void add(sim::PlayerId owner, std::int32_t cx, std::int32_t cy, std::uint16_t island = 0) {
        sim::Soldier s;
        s.place_cell(cx, cy);
        s.figure = kSword;
        s.owner = owner;
        s.island = island;
        world.add_soldier(s);
    }

    /// Swords for `n` swordsmen in every castle (three each).
    void arm_castles(std::uint32_t n) {
        for (sim::CostBuilding& c : world.cost_buildings()) {
            if (c.kind == sim::CostBuilding::Kind::Castle) {
                c.weapons = {3 * n * 32, 0, 0};
            }
        }
    }

    /// A tree of nobody at tile (x, y) of the island.
    void tree(std::int32_t x, std::int32_t y, std::uint16_t island = 0) {
        REQUIRE(world.island(island).map.place(*buildings.by_id(kTree), x, y, 0, 0).ok());
    }

    /// Tiles x0..x1, y0..y1 of the island become land of `owner`'s city `city`.
    void claim(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, sim::PlayerId owner,
               std::uint8_t city, std::uint16_t island = 0) {
        for (std::int32_t y = y0; y <= y1; ++y) {
            for (std::int32_t x = x0; x <= x1; ++x) {
                world.island(island).map.set_city(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), city,
                                                  owner);
            }
        }
    }

    void war() { REQUIRE(world.diplomacy().set_peace(world, kHuman, kComputer, sim::Treaty::None, world.time_ms())); }

    [[nodiscard]] std::vector<const sim::Soldier*> soldiers(sim::PlayerId owner) const {
        std::vector<const sim::Soldier*> out;
        for (const sim::Soldier& s : world.soldiers()) {
            if (s.owner == owner && !s.away()) {
                out.push_back(&s);
            }
        }
        return out;
    }
};

void run(sim::Simulation& s, std::uint32_t ms) {
    for (std::uint32_t t = 0; t < ms; t += sim::Simulation::kTickMs) {
        s.tick();
    }
}

}  // namespace

TEST_CASE("ai military: at peace, soldiers on an island without a city of theirs are disbanded") {
    Island a;
    a.build(kKontor, 2, 2, kComputer, 0, 1);  // its city is on the islet
    for (std::int32_t k = 0; k < 3; ++k) {
        a.add(kComputer, 20 + 2 * k, 20);
    }
    a.add(kHuman, 140, 20);
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 60'000);
    CHECK(a.soldiers(kComputer).empty());
    CHECK(a.soldiers(kHuman).size() == 1);  // a human's units are the human's business
}

TEST_CASE("ai military: at peace, soldiers gather at their city's Kontor") {
    Island a;
    a.build(kKontor, 60, 8, kComputer, 0);
    for (std::int32_t k = 0; k < 3; ++k) {
        a.add(kComputer, 20 + 2 * k, 20);
    }
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 60'000);
    const auto mine = a.soldiers(kComputer);
    REQUIRE(mine.size() == 3);  // kept: there is a city of theirs here
    for (const sim::Soldier* soldier : mine) {
        // At the Kontor (island tile 60, 8; half tiles from the world's corner), not where they were.
        const std::int32_t cx = soldier->pos_x / (sim::kPosUnit / 2);
        const std::int32_t cy = soldier->pos_y / (sim::kPosUnit / 2);
        CHECK(std::abs(cx - 2 * (10 + 60)) <= 8);
        CHECK(std::abs(cy - 2 * (10 + 8)) <= 8);
    }
}

TEST_CASE("ai military: at war, soldiers go for the enemy's soldiers on the island, out of sight too") {
    Island a;
    a.build(kKontor, 4, 8, kComputer, 0);
    for (std::int32_t k = 0; k < 5; ++k) {
        a.add(kComputer, 30, 26 + 2 * k);
    }
    a.add(kHuman, 160, 30);
    a.add(kHuman, 160, 34);
    a.war();
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 20'000);
    std::size_t hunting = 0;
    for (const sim::Soldier* soldier : a.soldiers(kComputer)) {
        hunting += soldier->target.kind == sim::Target::Kind::Soldier ? 1U : 0U;
    }
    // Two enemies: a quarter more (rounded down) goes at each look, until all of them go.
    CHECK(hunting == 5);
    run(s, 5 * 60'000);
    CHECK(a.soldiers(kHuman).empty());
    CHECK(!a.soldiers(kComputer).empty());
}

TEST_CASE("ai military: soldiers kept out by a wall go for the wall, through an open gate for the Kontor") {
    for (const bool closed : {true, false}) {
        Island a;
        a.build(kKontor, 4, 8, kComputer, 0);
        a.build(kKontor, 70, 8, kHuman, 1);
        // A ring of wall around the human city with a gate on its west side.
        for (std::int32_t x = 62; x <= 78; ++x) {
            a.build(kWall, x, 2, kHuman, 1);
            a.build(kWall, x, 16, kHuman, 1);
        }
        for (std::int32_t y = 3; y <= 15; ++y) {
            a.build(y == 9 ? kGate : kWall, 62, y, kHuman, 1);
            a.build(kWall, 78, y, kHuman, 1);
        }
        a.world.player(kHuman)->gates_closed = closed;
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 100, 24 + 2 * k);
        }
        a.war();
        sim::Simulation s(a.world, a.buildings, a.figures);
        run(s, 20'000);
        std::size_t at_kontor = 0;
        std::size_t at_ring = 0;
        for (const sim::Soldier* soldier : a.soldiers(kComputer)) {
            if (soldier->target.kind == sim::Target::Kind::Building) {
                const bool ring = soldier->target.x == 62 || soldier->target.x == 78 || soldier->target.y == 2 ||
                                  soldier->target.y == 16;
                ++(ring ? at_ring : at_kontor);
            }
        }
        if (closed) {
            CHECK(at_kontor == 0);
            CHECK(at_ring == 6);  // a way in, not standing in front of the wall
        } else {
            CHECK(at_kontor == 6);  // through the gate, as in the original
            CHECK(at_ring == 0);
        }
    }
}

TEST_CASE("ai military: at war, soldiers go for the Kontor and the houses of an enemy city") {
    Island a;
    a.build(kKontor, 4, 8, kComputer, 0);
    a.build(kKontor, 70, 8, kHuman, 1);
    a.build(kHouse, 66, 4, kHuman, 1);
    a.build(kHouse, 66, 12, kHuman, 1);
    for (std::int32_t k = 0; k < 8; ++k) {
        a.add(kComputer, 30, 22 + 2 * k);
    }
    a.war();
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 20'000);
    std::size_t at_kontor = 0;
    std::size_t at_houses = 0;
    for (const sim::Soldier* soldier : a.soldiers(kComputer)) {
        if (soldier->target.kind == sim::Target::Kind::Building) {
            ++(soldier->target.x == 70 ? at_kontor : at_houses);
        }
    }
    CHECK(at_kontor == 4);  // the first goal gets four, each further one two
    CHECK(at_houses == 4);
    const sim::IslandMap& map = a.world.islands()[0].map;
    REQUIRE(map.top(70, 8).owner == kHuman);
    run(s, 5 * 60'000);
    CHECK(map.top(70, 8).empty() || map.top(70, 8).owner != kHuman);  // the Kontor has fallen
}

TEST_CASE("ai military: at war with another computer, improved soldiers take its city, the original's leave it") {
    const auto taken = [](bool classic) {
        Island a;
        a.world.player(kHuman)->role = sim::PlayerRole::Computer;  // a second computer
        a.build(kKontor, 4, 8, kComputer, 0);
        a.build(kKontor, 70, 8, kHuman, 1);
        a.build(kHouse, 66, 4, kHuman, 1);
        a.build(kHouse, 66, 12, kHuman, 1);
        for (std::int32_t k = 0; k < 8; ++k) {
            a.add(kComputer, 30, 22 + 2 * k);
        }
        a.war();
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        run(s, 5 * 60'000);
        const sim::IslandMap& map = a.world.islands()[0].map;
        return map.top(70, 8).empty() || map.top(70, 8).owner != kHuman;
    };
    CHECK(taken(false));
    CHECK(!taken(true));
}

TEST_CASE("ai military: at peace, soldiers beside the Kontor of a colony are sent to guard its market") {
    Island a;
    a.build(kKontor, 10, 8, kComputer, 0);
    a.build(kMarket, 50, 8, kComputer, 0);
    for (std::int32_t k = 0; k < 4; ++k) {
        a.add(kComputer, 2 * (10 + 10) + k, 2 * (10 + 10));
    }
    a.add(kHuman, 2 * (100 + 4), 2 * (10 + 4), 1);  // an army to measure against, on the islet
    a.world.island(1).discover(kComputer);          // where the computer sees it
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 10'000);  // the first 6-s look at the city
    const auto mine = a.soldiers(kComputer);
    REQUIRE(mine.size() == 4);
    const sim::Target post = sim::Target::spot(2 * (10 + 50) + 1, 2 * (10 + 8) + 1);
    std::size_t guarding = 0;
    for (const sim::Soldier* soldier : mine) {
        guarding += soldier->target == post ? 1U : 0U;
    }
    CHECK(guarding == 4);  // a colony keeps no reserve at its Kontor
}

TEST_CASE("ai military: a computer with a castle and a sword smith trains swordsmen and sends them to its Kontor") {
    Island a;
    a.build(kKontor, 10, 8, kComputer, 0);
    a.build(kMarket, 30, 8, kComputer, 0);  // recruiting starts from a guard post
    a.build(kCastle, 40, 8, kComputer, 0);  // found by the survey
    a.build(kSwordsmith, 46, 8, kComputer, 0);
    a.world.city(0, 0)->inhabitants = {48};         // room for 48 / 16 = 3 units
    a.add(kHuman, 2 * (100 + 4), 2 * (10 + 4), 1);  // the army to outdo: one swordsman
    sim::Simulation s(a.world, a.buildings, a.figures);
    const auto castle = [&]() -> const sim::CostBuilding* {
        for (const sim::CostBuilding& c : a.world.cost_buildings()) {
            if (c.kind == sim::CostBuilding::Kind::Castle) {
                return &c;
            }
        }
        return nullptr;
    };
    run(s, 30'000);
    REQUIRE(castle() != nullptr);
    REQUIRE(castle()->slots.size() == 1);
    CHECK(castle()->slots[0].figure == kSword);
    CHECK(castle()->weapons[0] < 10 * 32);  // paid with the castle's swords
    run(s, 4 * 60'000);
    REQUIRE(castle() != nullptr);
    CHECK(castle()->slots.empty());
    // One and a half times the human army: the second swordsman is enough.
    const auto mine = a.soldiers(kComputer);
    REQUIRE(mine.size() == 2);
    for (const sim::Soldier* soldier : mine) {
        CHECK(soldier->figure == kSword);
        CHECK(soldier->home == sim::Target::building(0, 40, 8));
        // Beside the Kontor (half tiles 40..43, 36..39), where the castle sends them.
        const std::int32_t cx = soldier->pos_x / (sim::kPosUnit / 2);
        const std::int32_t cy = soldier->pos_y / (sim::kPosUnit / 2);
        CHECK(std::abs(cx - 41) <= 4);
        CHECK(std::abs(cy - 37) <= 4);
    }
}

TEST_CASE("ai military: a castle on an island shared with an enemy recruits from the city's stock") {
    // #1047: only the castles of one island recruited, and only in a city with a smithy.
    Island a;
    a.build(kKontor, 10, 8, kComputer, 0);
    a.build(kMarket, 30, 8, kComputer, 0);
    a.build(kCastle, 40, 8, kComputer, 0);
    a.build(kSwordsmith, 46, 8, kComputer, 0);
    a.world.city(0, 0)->inhabitants = {160};  // the home city, on an island of its own
    a.add_island(10, 32, 60, 8);
    a.build(kKontor, 2, 2, kComputer, 0, 2);  // no market: no guard post
    a.build(kCastle, 10, 2, kComputer, 0, 2);
    a.build(kKontor, 50, 2, kHuman, 1, 2);
    a.world.city(2, 0)->inhabitants = {16};
    a.world.city(2, 0)->goods.assign(48, 0);
    a.world.city(2, 0)->goods[11] = 3 * 32;  // swords for one swordsman
    for (std::int32_t k = 0; k < 2; ++k) {
        a.add(kHuman, 2 * (100 + 2 + k), 2 * (10 + 4), 1);  // the army to outdo
    }
    a.war();
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 4 * 60'000);
    std::size_t home = 0;
    std::size_t front = 0;
    for (const sim::Soldier& soldier : a.world.soldiers()) {
        home += soldier.home == sim::Target::building(0, 40, 8) ? 1U : 0U;
        front += soldier.home == sim::Target::building(2, 10, 2) ? 1U : 0U;
    }
    for (const sim::CostBuilding& c : a.world.cost_buildings()) {
        if (c.island == 2) {
            CHECK(std::ranges::all_of(c.slots, [](const sim::CastleSlot& k) { return k.armed; }));
        }
    }
    CHECK(front >= 1);
    CHECK(home >= 1);  // without weapons left at the front, home goes on
}

TEST_CASE("ai military: an improved computer in debt adds no unit, by its budget neither") {
    // Gate f24: P7 refilled its army after a lost landing, ten units, the first at gold -686 by its
    // army budget, and slid into debt with its upkeep at half its civil income.
    using sim::ai::Engine;
    CHECK(Engine::may_add_unit(true, 100, 50, 60, 0));     // the core, carried by the civil income
    CHECK(!Engine::may_add_unit(true, 100, 70, 60, 0));    // not carried
    CHECK(Engine::may_add_unit(false, 100, 270, 0, 366));  // within the budget
    CHECK(!Engine::may_add_unit(false, 100, 280, 0, 366));
    CHECK(!Engine::may_add_unit(false, -686, 270, 0, 366));  // in debt
    CHECK(!Engine::may_add_unit(true, 0, 50, 60, 0));
}

TEST_CASE("ai military: an improved computer raises a war party beyond its budget while its gold pays for it") {
    // Feedback 16, K5 (probe p30): the party its war lacked against towers was raised at the
    // budget's pace, one unit at a time, and the war ended before it was there. Its gold above the
    // broke line (2000) now pays for the party's upkeep and its cities' deficit for half an hour.
    using sim::ai::Engine;
    CHECK(Engine::party_paid(3800, 10, 5, 0));     // 10 x 5 x 30 = 1500 of 1800 spare
    CHECK(!Engine::party_paid(3200, 10, 5, 0));    // 1500 of 1200
    CHECK(!Engine::party_paid(3800, 10, 5, -20));  // with a deficit of 20 a minute: 2100 of 1800
    CHECK(Engine::party_paid(4200, 10, 5, -20));
    CHECK(Engine::party_paid(3800, 10, 5, 50));  // an income does not add to it
    CHECK(!Engine::party_paid(3800, 0, 5, 0));   // no party
    CHECK(!Engine::party_paid(1900, 1, 0, 0));   // below the broke line
}

TEST_CASE("ai military: a computer trains soldiers of a package of the kind it wants too") {
    Island a;
    // Pikemen of a package: swordsmen by their kind, with more health.
    assets::FigureType pike = *a.figures.get(kSword);
    pike.combat.max_health += 32;
    const auto family = a.figures.add_unit_family(std::vector<assets::FigureType>(4, pike));
    REQUIRE(family.ok());
    a.build(kKontor, 10, 8, kComputer, 0);
    a.build(kMarket, 30, 8, kComputer, 0);
    a.build(kCastle, 40, 8, kComputer, 0);
    a.build(kSwordsmith, 46, 8, kComputer, 0);
    a.world.city(0, 0)->inhabitants = {160};  // room for 10 units
    for (int i = 0; i < 4; ++i) {
        a.add(kHuman, 2 * (100 + 1 + i), 2 * (10 + 4), 1);  // four swordsmen to outdo
    }
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 6 * 60'000);
    const auto mine = a.soldiers(kComputer);
    REQUIRE(mine.size() >= 2);
    std::size_t pikemen = 0;
    for (const sim::Soldier* soldier : mine) {
        CHECK((soldier->figure == kSword || soldier->figure == *family));
        pikemen += soldier->figure == *family ? 1U : 0U;
    }
    CHECK(pikemen > 0);
    CHECK(pikemen < mine.size());
    // Counted as swordsmen: the army stops at one and a half times the human one.
    CHECK(mine.size() <= 7);
}

TEST_CASE("ai military: soldiers pass over an enemy city with nothing left to attack for the next one") {
    // The first city of the enemy on the island has nothing to attack any more (its Kontor was
    // destroyed and kept the city, its houses are gone). The original takes it and its soldiers
    // stand; Open1602 takes the next city of the enemy (Windows feedback #8).
    Island a;
    a.build(kKontor, 4, 8, kComputer, 0);
    sim::City empty;
    empty.island = 0;
    empty.index = 1;
    empty.owner = kHuman;
    a.world.add_city(empty);
    a.build(kKontor, 70, 8, kHuman, 2);
    a.build(kHouse, 66, 4, kHuman, 2);
    a.build(kHouse, 66, 12, kHuman, 2);
    for (std::int32_t k = 0; k < 8; ++k) {
        a.add(kComputer, 30, 22 + 2 * k);
    }
    a.war();
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 20'000);
    std::size_t with_target = 0;
    for (const sim::Soldier* soldier : a.soldiers(kComputer)) {
        with_target += soldier->target.kind == sim::Target::Kind::Building ? 1U : 0U;
    }
    CHECK(with_target == 8);
}

TEST_CASE("ai military: soldiers kept out by a forest cut their way in and take the Kontor") {
    // A band of trees of nobody, three deep, closes the human city off from the computer's
    // soldiers. The original sends them to the Kontor all the same, where they cannot walk, and
    // they stand; Open1602 has them fell the tree in the way first.
    Island a;
    a.build(kKontor, 4, 8, kComputer, 0);
    a.build(kKontor, 70, 8, kHuman, 1);
    for (std::int32_t y = 0; y < 20; ++y) {
        for (std::int32_t x = 60; x <= 62; ++x) {
            a.tree(x, y);
        }
    }
    for (std::int32_t k = 0; k < 6; ++k) {
        a.add(kComputer, 100, 24 + 2 * k);
    }
    a.war();
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 20'000);
    std::size_t at_trees = 0;
    for (const sim::Soldier* soldier : a.soldiers(kComputer)) {
        if (soldier->target.kind == sim::Target::Kind::Building) {
            at_trees += soldier->target.x == 60 ? 1U : 0U;  // the first tree on the way
        }
    }
    CHECK(at_trees >= 4);
    const sim::IslandMap& map = a.world.islands()[0].map;
    REQUIRE(map.top(70, 8).owner == kHuman);
    run(s, 8 * 60'000);
    CHECK(map.top(70, 8).empty() || map.top(70, 8).owner != kHuman);  // through the forest, the Kontor has fallen
}

TEST_CASE("ai military: soldiers kept out by the computer's own forest get a way cut by demolishing it") {
    // Feedback after 0.9.1: soldiers do not fell their own trees, and a band of them counted as a
    // wall, so the attack stood. The computer demolishes its own trees in the way, as a player does.
    Island a;
    a.build(kKontor, 4, 8, kComputer, 0);
    a.build(kKontor, 70, 8, kHuman, 1);
    a.claim(56, 0, 64, 19, kComputer, 0);
    sim::IslandMap& map = a.world.island(0).map;
    for (std::int32_t y = 0; y < 20; ++y) {
        for (std::int32_t x = 60; x <= 62; ++x) {
            REQUIRE(map.place(*a.buildings.by_id(kTree), x, y, 0, 0, kComputer, 0).ok());
        }
    }
    const std::uint16_t tree = map.top(60, 0).sprite;
    for (std::int32_t k = 0; k < 6; ++k) {
        a.add(kComputer, 100, 24 + 2 * k);
    }
    a.war();
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 20'000);
    std::size_t felled = 0;
    for (std::uint32_t y = 0; y < 20; ++y) {
        for (std::uint32_t x = 60; x <= 62; ++x) {
            felled += map.top(x, y).sprite != tree ? 1U : 0U;
        }
    }
    CHECK(felled >= 1);
    REQUIRE(map.top(70, 8).owner == kHuman);
    run(s, 8 * 60'000);
    CHECK(map.top(70, 8).empty() || map.top(70, 8).owner != kHuman);  // through the forest, the Kontor has fallen
}

TEST_CASE("ai military: soldiers shut in by the computer's own wall get a gate built into it") {
    // Issue 874: a computer that walled its city in all round stood at war with its soldiers inside
    // for good. It builds a gate into its own wall, as a player would, and they march out.
    Island a;
    a.build(kKontor, 20, 8, kComputer, 0);
    a.build(kKontor, 70, 8, kHuman, 1);
    a.claim(12, 2, 28, 16, kComputer, 0);  // the wall runs along the city's border
    for (std::int32_t x = 12; x <= 28; ++x) {
        a.build(kWall, x, 2, kComputer, 0);
        a.build(kWall, x, 16, kComputer, 0);
    }
    for (std::int32_t y = 3; y <= 15; ++y) {
        a.build(kWall, 12, y, kComputer, 0);
        a.build(kWall, 28, y, kComputer, 0);
    }
    for (std::int32_t k = 0; k < 6; ++k) {
        a.add(kComputer, 2 * (10 + 16), 2 * (10 + 12) + 2 * k);
    }
    a.war();
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 60'000);
    const sim::IslandMap& map = a.world.islands()[0].map;
    std::size_t gates = 0;
    for (std::uint32_t y = 2; y <= 16; ++y) {
        for (std::uint32_t x = 12; x <= 28; ++x) {
            const auto* b = map.top(x, y).empty() ? nullptr : a.buildings.by_sprite(map.top(x, y).sprite);
            gates += b != nullptr && b->id == kGate ? 1U : 0U;
        }
    }
    CHECK(gates == 1);
    std::size_t at_kontor = 0;  // out through the gate
    for (const sim::Soldier* soldier : a.soldiers(kComputer)) {
        at_kontor += soldier->target.kind == sim::Target::Kind::Building && soldier->target.x == 70 ? 1U : 0U;
    }
    CHECK(at_kontor == 6);
}

TEST_CASE("ai military: with an enemy city's markets and Kontor gone, improved soldiers cut their way to its tower") {
    // Feedback 15: a city of a house and a tower behind a forest, its markets and Kontor
    // destroyed. A city with a tower is not defenceless and cannot be taken over. The original's
    // soldiers find nothing to attack and stand; Open1602's go for the tower, through the trees.
    const auto play = [](bool classic, std::size_t& at_trees) {
        Island a;
        a.build(kKontor, 4, 8, kComputer, 0);
        a.build(kTower, 70, 8, kHuman, 1);
        a.build(kHouse, 40, 4, kHuman, 1);  // within reach, before the forest
        for (std::int32_t y = 0; y < 20; ++y) {
            for (std::int32_t x = 60; x <= 62; ++x) {
                a.tree(x, y);
            }
        }
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 100, 24 + 2 * k);
        }
        a.war();
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        run(s, 20'000);
        at_trees = 0;
        for (const sim::Soldier* soldier : a.soldiers(kComputer)) {
            if (soldier->target.kind == sim::Target::Kind::Building) {
                at_trees += soldier->target.x == 60 ? 1U : 0U;  // the first tree on the way
            }
        }
        const sim::IslandMap& map = a.world.islands()[0].map;
        REQUIRE(map.top(70, 8).owner == kHuman);
        // Five minutes: after about seven, the lone tower's tile ends up without owner in both arms,
        // with no soldier at it.
        run(s, 5 * 60'000);
        return map.top(70, 8).empty() || map.top(70, 8).owner != kHuman ||
               a.buildings.by_sprite(map.top(70, 8).sprite)->destroyed;  // the tower has fallen
    };
    std::size_t at_trees = 0;
    CHECK(play(false, at_trees));
    CHECK(at_trees >= 4);
    CHECK(!play(true, at_trees));
    CHECK(at_trees == 0);
}

TEST_CASE("ai military: improved soldiers cutting their way to a tower do not wait on felled trees") {
    // Trace trW: a party cut a forest ring under a tower's fire, four of seven at a time, and those
    // whose tree was down stood with it as their target until the island's next order passed them
    // by. All take the next tree, the moment theirs is felled.
    Island a;
    a.build(kKontor, 4, 8, kComputer, 0);
    a.build(kTower, 70, 8, kHuman, 1);
    for (std::int32_t y = 0; y < 20; ++y) {
        for (std::int32_t x = 60; x <= 62; ++x) {
            a.tree(x, y);
        }
    }
    for (std::int32_t k = 0; k < 6; ++k) {
        a.add(kComputer, 100, 24 + 2 * k);
    }
    a.war();
    sim::Simulation s(a.world, a.buildings, a.figures);
    const sim::IslandMap& map = a.world.islands()[0].map;
    std::size_t idle = 0;  // soldier-seconds with a felled tree as the target
    std::size_t cutting = 0;
    for (std::uint32_t t = 0; t < 180; ++t) {
        run(s, 1'000);
        for (const sim::Soldier* soldier : a.soldiers(kComputer)) {
            if (soldier->target.kind != sim::Target::Kind::Building || soldier->target.x < 60 ||
                soldier->target.x > 62) {
                continue;
            }
            const sim::MapCell& c = map.top(soldier->target.x, soldier->target.y);
            const auto* b = c.empty() ? nullptr : a.buildings.by_sprite(c.sprite);
            if (b == nullptr || b->id != kTree) {  // no tree there any more
                ++idle;
            } else {
                ++cutting;
            }
        }
    }
    std::printf("felled-tree targets: idle %zu, cutting %zu\n", idle, cutting);
    CHECK(cutting > 0);
    CHECK(idle * 10 <= cutting);
}

TEST_CASE("ai military: an improved computer stops a soldier whose target is gone and gets no order") {
    // Gate f24: a soldier whose target no longer stood was listed for the next order, but one
    // enemy soldier takes one of ours, and the order went to an idle one: the soldier kept its
    // gone target and was "re-ordered" every pass, every 16 s for 3 hours. Those no order takes
    // now stop, as a player stops them.
    Island a;
    a.build(kKontor, 4, 8, kComputer, 0);
    a.add(kComputer, 100, 24);  // idle
    a.add(kComputer, 100, 26);  // its house wrecked
    REQUIRE(a.world.island(0).map.place(*a.buildings.by_id(kRuin), 60, 5, 0, 0).ok());
    a.world.soldiers().back().target = sim::Target::building(0, 60, 5);
    const std::uint32_t id = a.world.soldiers().back().id;
    a.add(kHuman, 150, 50);
    a.war();
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    CHECK(engine.run_attack_orders(p, 0, {kHuman}));
    const sim::Soldier* u = a.world.soldier(id);
    REQUIRE(u != nullptr);
    CHECK(u->target.empty());
}

TEST_CASE("ai military: an improved computer counts every tower of a city with no market or Kontor as in the way") {
    // The F15 city: a house and a tower behind a forest, no market, no Kontor. Its soldiers go for
    // the tower wherever they stand, so a landing is sized against it (towers_over_way), though
    // it covers neither the beach nor a way. In a game a city comes to this when an earlier attack
    // destroyed its markets and Kontor and left the tower.
    const auto towers = [](bool classic) {
        Island a;
        const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
        auto figures = assets::FigureTable::from_cod(assets::cod::parse(
            "Objekt: FIGUR\n"
            "  Nummer: 1\n  Kind: 1\n  Gfx: 0\n  Blocknr: 1\n  Speed: 260\n  Shotradius: 0.75\n  Maxstepcnt: 1\n"
            "  Rohstoff: 11\n  Rohmenge: 3\n  Worktime: 0.8\n  Shottime: 0.6\n  Maxenergy: 20\n  Hitpoint: 1.0\n"
            "  Nummer: 38\n  Gfx: 0\n  Blocknr: 3\n  Maxenergy: 55\n  Hitpoint: 1.0\n  Worktime: 3.0\n"
            "  Shotradius: 7.5\n"
            "EndObj\n",
            types));
        REQUIRE(figures.ok());
        a.figures = std::move(figures).value();
        a.build(kKontor, 4, 8, kComputer, 0);
        a.build(kTower, 70, 8, kHuman, 1);
        sim::Tower tw;
        tw.island = 0;
        tw.x = 70;
        tw.y = 8;
        tw.owner = kHuman;
        tw.figure = 38;  // KANONTURM
        a.world.towers().push_back(tw);
        a.build(kHouse, 40, 4, kHuman, 1);
        for (std::int32_t y = 0; y < 20; ++y) {
            for (std::int32_t x = 60; x <= 62; ++x) {
                a.tree(x, y);
            }
        }
        a.war();
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        // From the far side of the island, out of the tower's reach.
        return engine.towers_in_the_way(p, *a.world.city(0, 1), 2 * (10 + 20), 2 * (10 + 18));
    };
    CHECK(towers(false) == 1);
    CHECK(towers(true) == 0);
}

TEST_CASE("ai military: improved soldiers go first for the tower that covers their way to the market") {
    // A tower stands between the soldiers and the human's market, its fire over their way. The
    // original's soldiers walk on to the market under it; Open1602's take the tower first.
    const auto play = [](bool classic) {
        Island a;
        const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
        auto figures = assets::FigureTable::from_cod(assets::cod::parse(
            "Objekt: FIGUR\n"
            "  Nummer: 1\n  Kind: 1\n  Gfx: 0\n  Blocknr: 1\n  Speed: 260\n  Shotradius: 0.75\n  Maxstepcnt: 1\n"
            "  Rohstoff: 11\n  Rohmenge: 3\n  Worktime: 0.8\n  Shottime: 0.6\n  Maxenergy: 20\n  Hitpoint: 1.0\n"
            "  Nummer: 38\n  Gfx: 0\n  Blocknr: 3\n  Maxenergy: 55\n  Hitpoint: 1.0\n  Worktime: 3.0\n"
            "  Shotradius: 7.5\n"
            "EndObj\n",
            types));
        REQUIRE(figures.ok());
        a.figures = std::move(figures).value();
        a.build(kKontor, 4, 8, kComputer, 0);
        a.build(kMarket, 20, 8, kHuman, 1);
        a.build(kTower, 45, 10, kHuman, 1);
        sim::Tower tw;
        tw.island = 0;
        tw.x = 45;
        tw.y = 10;
        tw.owner = kHuman;
        tw.figure = 38;  // KANONTURM
        a.world.towers().push_back(tw);
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 75), 2 * (10 + 4) + 2 * k);
        }
        a.war();
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        run(s, 20'000);
        std::size_t at_tower = 0;
        for (const sim::Soldier* soldier : a.soldiers(kComputer)) {
            at_tower += soldier->target.kind == sim::Target::Kind::Building && soldier->target.x == 45 ? 1U : 0U;
        }
        return at_tower;
    };
    CHECK(play(false) >= 4);
    CHECK(play(true) == 0);
}

/// `soldiers` of the computer by its city (with `own_city`), a human's market under a tower's fire
/// 40 tiles on, both at war.
static void neighbour_tower(Island& a, int soldiers, bool own_city) {
    const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
    auto figures = assets::FigureTable::from_cod(assets::cod::parse(
        "Objekt: FIGUR\n"
        "  Nummer: 1\n  Kind: 1\n  Gfx: 0\n  Blocknr: 1\n  Speed: 260\n  Shotradius: 0.75\n  Maxstepcnt: 1\n"
        "  Rohstoff: 11\n  Rohmenge: 3\n  Worktime: 0.8\n  Shottime: 0.6\n  Maxenergy: 20\n  Hitpoint: 1.0\n"
        "  Nummer: 38\n  Gfx: 0\n  Blocknr: 3\n  Maxenergy: 55\n  Hitpoint: 4.0\n  Worktime: 3.0\n"
        "  Shotradius: 7.5\n"
        "EndObj\n",
        types));
    REQUIRE(figures.ok());
    a.figures = std::move(figures).value();
    if (own_city) {
        a.build(kKontor, 4, 8, kComputer, 0);
    }
    a.build(kMarket, 60, 8, kHuman, 1);
    a.build(kTower, 55, 10, kHuman, 1);
    sim::Tower tw;
    tw.island = 0;
    tw.x = 55;
    tw.y = 10;
    tw.owner = kHuman;
    tw.figure = 38;  // KANONTURM
    a.world.towers().push_back(tw);
    for (std::int32_t k = 0; k < soldiers; ++k) {
        a.add(kComputer, 2 * (10 + 12) + k / 8, 2 * (10 + 4) + 2 * (k % 8));
    }
    a.war();
}

TEST_CASE("ai military: beside its own city an improved computer gathers a party before it storms a tower") {
    // Issue 1032: each recruit went alone for the neighbour's tower and fell to it.
    const auto at_tower = [](int soldiers, bool own_city, bool classic) {
        Island a;
        neighbour_tower(a, soldiers, own_city);
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        a.world.set_saved_rules(rules);
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.strategy.war_target = kHuman;
        (void)engine.run_attack_orders(p, 0, {kHuman});
        std::size_t n = 0;
        for (const sim::Soldier* u : a.soldiers(kComputer)) {
            n += u->target.kind == sim::Target::Kind::Building ? 1U : 0U;
        }
        // While it gathers, the war arms for those it lacks.
        CHECK((p.strategy.war_party != 0) == (n == 0));
        return n;
    };
    CHECK(at_tower(1, true, false) == 0);
    CHECK(at_tower(24, true, false) == 24);
    CHECK(at_tower(1, false, false) == 1);  // no city to go back to: a landed party fights on
    CHECK(at_tower(1, true, true) == 1);    // the original's go one by one
}

TEST_CASE("ai military: a recruit alone lives on at home, a party razes the neighbour's tower") {
    // Issue 1032, played on.
    for (const int soldiers : {1, 24}) {
        Island a;
        neighbour_tower(a, soldiers, true);
        sim::Simulation s(a.world, a.buildings, a.figures);
        run(s, 5 * 60'000);
        CHECK(a.world.towers().size() == (soldiers == 1 ? 1U : 0U));
        CHECK(!a.soldiers(kComputer).empty());
    }
}

TEST_CASE("ai military: improved soldiers go first for a tower beside another market they attack") {
    // Feedback 16, K1: the party attacks every market, but only a tower over the way to the first
    // market counted; a tower beside the second market shot the soldiers attacking it.
    const auto play = [](bool classic) {
        Island a;
        const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
        auto figures = assets::FigureTable::from_cod(assets::cod::parse(
            "Objekt: FIGUR\n"
            "  Nummer: 1\n  Kind: 1\n  Gfx: 0\n  Blocknr: 1\n  Speed: 260\n  Shotradius: 0.75\n  Maxstepcnt: 1\n"
            "  Rohstoff: 11\n  Rohmenge: 3\n  Worktime: 0.8\n  Shottime: 0.6\n  Maxenergy: 20\n  Hitpoint: 1.0\n"
            "  Nummer: 38\n  Gfx: 0\n  Blocknr: 3\n  Maxenergy: 55\n  Hitpoint: 1.0\n  Worktime: 3.0\n"
            "  Shotradius: 7.5\n"
            "EndObj\n",
            types));
        REQUIRE(figures.ok());
        a.figures = std::move(figures).value();
        a.build(kKontor, 4, 8, kComputer, 0);
        a.build(kMarket, 20, 8, kHuman, 1);
        a.build(kMarket, 60, 14, kHuman, 1);
        a.build(kTower, 64, 14, kHuman, 1);
        sim::Tower tw;
        tw.island = 0;
        tw.x = 64;
        tw.y = 14;
        tw.owner = kHuman;
        tw.figure = 38;  // KANONTURM
        a.world.towers().push_back(tw);
        for (std::int32_t k = 0; k < 6; ++k) {
            a.add(kComputer, 2 * (10 + 40), 2 * (10 + 4) + 2 * k);
        }
        a.war();
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        run(s, 20'000);
        std::size_t at_tower = 0;
        for (const sim::Soldier* soldier : a.soldiers(kComputer)) {
            at_tower += soldier->target.kind == sim::Target::Kind::Building && soldier->target.x == 64 ? 1U : 0U;
        }
        return at_tower;
    };
    CHECK(play(false) >= 4);
    CHECK(play(true) == 0);
}

TEST_CASE("ai military: soldiers defend their own city before they go for an enemy city") {
    // The human has a city on the island too and sends two soldiers into the computer's city. The
    // original goes for the human city first; Open1602 meets the intruders.
    Island a;
    a.build(kKontor, 10, 8, kComputer, 0);
    a.claim(0, 0, 30, 19, kComputer, 0);
    a.build(kKontor, 70, 8, kHuman, 1);
    for (std::int32_t k = 0; k < 6; ++k) {
        a.add(kComputer, 2 * (10 + 40), 2 * (10 + 4) + 2 * k);  // halfway between the cities
    }
    a.add(kHuman, 2 * (10 + 20), 2 * (10 + 16));
    a.add(kHuman, 2 * (10 + 21), 2 * (10 + 16));
    a.war();
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 20'000);
    std::size_t hunting = 0;
    for (const sim::Soldier* soldier : a.soldiers(kComputer)) {
        hunting += soldier->target.kind == sim::Target::Kind::Soldier ? 1U : 0U;
    }
    CHECK(hunting == 6);  // every one of them, not a quarter more than the enemy has
    run(s, 3 * 60'000);
    CHECK(a.soldiers(kHuman).empty());
}

TEST_CASE("ai military: routine guards leave four at a boarding port without a castle") {
    Island a;
    a.build(kKontor, 10, 8, kComputer, 0);
    a.claim(0, 0, 30, 19, kComputer, 0);
    a.build(kMarket, 24, 5, kComputer, 0);
    a.world.city(0, 0)->inhabitants = {200};
    for (int i = 0; i < 6; ++i) {
        a.add(kComputer, 40 + i, 40);
        a.world.soldiers().back().target = sim::Target::spot(41, 37);
    }
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.home_valid = true;
    p.max_stage = sim::ai::stage::kMain;
    p.strategy.character = sim::ai::character::kAggressor;
    p.plans.emplace_back();
    p.plans.front().slots[sim::ai::kSlotMarket].count = 1;
    p.ships.emplace_back();
    p.ships.front().mission = sim::ai::kMissionStage;
    const auto at_post = [&] {
        engine.recruit_for(p);
        return std::ranges::count(a.world.soldiers(), sim::Target::spot(69, 31), &sim::Soldier::target);
    };
    CHECK(at_post() == 2);
    p.ships.front().mission = 0;
    CHECK(at_post() == 6);
}

TEST_CASE("ai military: an aggressor replaces its fourth soldier without a target or ship") {
    Island a;
    a.build(kKontor, 10, 8, kComputer, 0);
    a.claim(0, 0, 30, 19, kComputer, 0);
    a.build(kMarket, 3, 5, kComputer, 0);
    a.build(kCastle, 20, 8, kComputer, 0);
    a.world.city(0, 0)->inhabitants = {96};
    for (int i = 0; i < 4; ++i) {
        a.add(kComputer, 40 + i, 40);
    }
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.home_valid = true;
    p.max_stage = sim::ai::stage::kMain;
    p.castle_island = 0;
    p.castles.push_back({20, 8, 10, 8});
    p.plans.emplace_back();
    p.plans.front().slots[sim::ai::kSlotSwords].count = 1;
    p.plans.front().slots[sim::ai::kSlotMarket].count = 1;
    p.strategy.character = sim::ai::character::kAggressor;
    engine.war_plan_for(p);
    CHECK(!p.strategy.war_arming);

    // One deployed elsewhere still counts towards the ordinary army target.
    a.world.soldiers().back().island = 1;
    a.world.player(kComputer)->scenario.flags = sim::scenario_flag::kPassive;
    engine.war_plan_for(p);
    CHECK(!p.strategy.war_arming);
    a.world.player(kComputer)->scenario.flags = 0;
    a.world.player(kComputer)->money = 500;
    engine.war_plan_for(p);
    CHECK(!p.strategy.war_arming);
    p.settle.active = true;
    a.world.player(kComputer)->money = static_cast<std::int32_t>(engine.reserved_for(p)) + 500;
    engine.war_plan_for(p);
    CHECK(!p.strategy.war_arming);
    p.settle.active = false;
    a.world.player(kComputer)->money = 20000;
    a.world.set_time_ms(60'000);
    p.strategy.war_ended_ms = 1;
    engine.war_plan_for(p);
    REQUIRE(p.strategy.war_arming);
    const auto recruit = [&] {
        p.castle_cursor = 2;
        engine.recruit_for(p);
    };
    p.ships.emplace_back().mission = sim::ai::kMissionStage;
    engine.war_plan_for(p);
    CHECK(!p.strategy.war_arming);
    recruit();
    CHECK(a.world.cost_buildings().front().slots.empty());
    p.ships.clear();
    engine.war_plan_for(p);
    REQUIRE(p.strategy.war_arming);
    recruit();
    auto& slots = a.world.cost_buildings().front().slots;
    REQUIRE(slots.size() == 1);
    CHECK(slots.front().training);
    engine.war_plan_for(p);
    CHECK(!p.strategy.war_arming);
    slots.front().training = false;
    a.world.city(0, 0)->inhabitants = {80};  // the trained fourth has filled the population cap
    recruit();
    CHECK(slots.empty());
    REQUIRE(a.world.soldiers().size() == 5);
    a.world.city(0, 0)->inhabitants = {96};
    engine.war_plan_for(p);
    CHECK(!p.strategy.war_arming);  // still walking to the port
    recruit();
    CHECK(slots.empty());
}

TEST_CASE("ai military: trained units leave the castle at once to meet intruders in the city") {
    // Feedback 19 (K6): with its army at its cap the recruiting kept the trained units inside, and
    // the defence used only soldiers already out, while enemy cavalry burnt the city.
    Island a;
    a.build(kKontor, 10, 8, kComputer, 0);
    a.claim(0, 0, 30, 19, kComputer, 0);
    a.build(kCastle, 20, 8, kComputer, 0);
    a.world.city(0, 0)->inhabitants = {0};  // no room for an army: the recruiting releases nobody
    for (sim::CostBuilding& c : a.world.cost_buildings()) {
        for (int k = 0; k < 2; ++k) {
            sim::CastleSlot slot;
            slot.figure = kSword;
            slot.armed = true;
            slot.health = 20 * 32;
            c.slots.push_back(slot);
        }
    }
    a.add(kHuman, 2 * (10 + 25), 2 * (10 + 16));
    a.war();
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 10'000);
    for (const sim::CostBuilding& c : a.world.cost_buildings()) {
        CHECK(c.slots.empty());
    }
    std::size_t hunting = 0;
    for (const sim::Soldier* soldier : a.soldiers(kComputer)) {
        hunting += soldier->target.kind == sim::Target::Kind::Soldier ? 1U : 0U;
    }
    CHECK(hunting == 2);
}

TEST_CASE("ai military: a computer keeps an army by its inhabitants with nobody armed, the original's none") {
    // 160 inhabitants: four swordsmen's strength at one per 40 ([computer_military]), room for 10.
    const auto trained = [](bool rivals) {
        Island a;
        a.build(kKontor, 10, 8, kComputer, 0);
        a.build(kMarket, 30, 8, kComputer, 0);
        a.build(kCastle, 40, 8, kComputer, 0);
        a.build(kSwordsmith, 46, 8, kComputer, 0);
        a.world.city(0, 0)->inhabitants = {160};
        a.arm_castles(20);
        sim::Rules rules;
        rules.bugs.classic_ai = !rivals;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        run(s, 8 * 60'000);
        return a.soldiers(kComputer).size();
    };
    const std::size_t rivals = trained(true);
    CHECK(rivals >= 4);
    CHECK(rivals <= 6);
    CHECK(trained(false) == 0);
}

TEST_CASE("ai military: a computer arms against the army of another computer at peace, short of its whole strength") {
    // Without the aggressor among the characters (Rules::aggressors): it is dealt to this computer.
    const auto trained = [](bool rivals, bool seen = true, bool aggressors = false) {
        Island a;
        std::vector<sim::Player> players = a.world.players();
        players.push_back(players[kComputer]);  // a second computer, its army on the islet
        a.world.set_players(players);
        const auto other = static_cast<sim::PlayerId>(players.size() - 1);
        a.build(kKontor, 10, 8, kComputer, 0);
        a.build(kMarket, 30, 8, kComputer, 0);
        a.build(kCastle, 40, 8, kComputer, 0);
        a.build(kSwordsmith, 46, 8, kComputer, 0);
        a.world.city(0, 0)->inhabitants = {320};  // eight swordsmen by its own inhabitants, room for 20
        a.arm_castles(20);
        a.build(kKontor, 0, 0, other, 0, 1);  // its city there keeps its soldiers
        for (int i = 0; i < 16; ++i) {
            a.add(other, 2 * (100 + 1 + i % 6), 2 * (10 + 1 + i / 6), 1);
        }
        if (seen) {
            a.world.island(1).discover(kComputer);  // a human there would see them
        }
        sim::Balance balance = a.world.balance();
        balance.ai_conqueror_army_percent = 100;  // the same for every character
        balance.ai_trader_army_percent = 100;
        a.world.set_balance(balance);
        sim::Rules rules;
        rules.bugs.classic_ai = !rivals;
        rules.aggressors = aggressors;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        run(s, 15 * 60'000);
        return a.soldiers(kComputer).size();
    };
    // Three quarters of the other's 16 swordsmen: 12 and one more, not the 16 to outbid it.
    const std::size_t rivals = trained(true);
    CHECK(rivals >= 12);
    CHECK(rivals <= 14);
    CHECK(trained(false) == 0);
    // An army on an island it has not discovered is not seen: only its inhabitants' army.
    const std::size_t unseen = trained(true, false);
    CHECK(unseen < rivals);
    CHECK(unseen >= 8);
    // The aggressor arms beyond it: 1.5 times the strongest rival's army of either role, by level.
    CHECK(trained(true, true, true) > rivals);
}

TEST_CASE("ai military: soldiers ashore go for the enemy city they stand by before a natives' village") {
    // Feedback 22: a computer landed by a Kontor of the enemy it came for, at war with the natives
    // on the same island too, and left the Kontor alone: the village came first in the world's list.
    for (const bool classic : {false, true}) {
        Island a;
        constexpr sim::PlayerId kNatives = 2;
        std::vector<sim::Player> players(3);
        players[kHuman].role = sim::PlayerRole::Human;
        players[kComputer].role = sim::PlayerRole::Computer;
        players[kComputer].money = 20000;
        sim::make_neutral(players[kNatives], sim::faction::kNatives);
        a.world.set_players(players);
        a.build(kMarket, 60, 10, kNatives, 2);  // the village, first in the list
        a.build(kKontor, 10, 10, kHuman, 1);
        for (std::int32_t k = 0; k < 4; ++k) {
            a.add(kComputer, 2 * (10 + 13) + k, 2 * (10 + 10));
        }
        a.war();
        REQUIRE(a.world.diplomacy().set_peace(a.world, kNatives, kComputer, sim::Treaty::None, a.world.time_ms()));
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        a.world.set_saved_rules(rules);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        CHECK(engine.run_attack_orders(p, 0, {kNatives, kHuman}));
        const sim::Soldier* u = a.soldiers(kComputer).front();
        CHECK((u->target.kind == sim::Target::Kind::Building && u->target.x == 10 && u->target.y == 10) == !classic);
    }
}
