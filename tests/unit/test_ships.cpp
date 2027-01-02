// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <array>
#include <optional>

#include "../test_framework.hpp"

#include "annokit/core/byte_reader.hpp"
#include "annokit/core/byte_writer.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/assets/game_data.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/sim/diplomacy.hpp"
#include "o1602/sim/mission.hpp"
#include "o1602/sim/save_game.hpp"
#include "o1602/sim/sea_paths.hpp"
#include "o1602/sim/ships.hpp"
#include "o1602/sim/world.hpp"
#include "o1602/sim/world_plan.hpp"

using namespace o1602;

namespace {

constexpr std::uint8_t kWood = 23;
constexpr std::uint8_t kTools = 22;
constexpr std::uint32_t kTon = 32;

assets::BuildingTable make_buildings() {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n"  // ground
        "  @Nummer: 1\n  Id: 20102\n  Kind: 19\n  Gfx: 1\n  Size: 1, 1\n"  // sea inside the island
        "  @Nummer: 2\n  Id: 20103\n  Kind: 14\n  Gfx: 2\n  Size: 2, 2\n"  // Kontor
        "  Objekt: HAUS_PRODTYP\n    Kind: 8\n  EndObj\n"
        "  @Nummer: 3\n  Id: 20104\n  Kind: 14\n  Gfx: 6\n  Size: 3, 3\n"  // small shipyard
        "  Objekt: HAUS_PRODTYP\n    Kind: 14\n    Radius: 12\n    Interval: 4\n    Prodmenge: 1\n"
        "    Rohstoff: 23\n    Rohmenge: 1\n    Workstoff: 19\n    Workmenge: 0.25\n    Maxnorohst: 5\n  EndObj\n"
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
        "  Nummer: 21\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 4\n  Maxkanon: 6\n  Speed: 500\n"
        "  Drehtime: 0.13\n  Maxenergy: 50\n  Hitpoint: 2.0\n  Preis: 1000\n  Rohstoff: 23\n  Rohmenge: 25\n"
        "  Nummer: 29\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 6\n  Speed: 480\n  Drehtime: 0.2\n"
        "  Maxenergy: 95\n"
        "EndObj\n",
        types);
    auto table = assets::FigureTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// Open sea of 120 x 60 tiles with an island of ground (columns 40..45, rows 20..29) that has a
/// water bay at its centre column and a Kontor of player 0 on its west side.
struct Sea {
    assets::BuildingTable buildings = make_buildings();
    assets::FigureTable figures = make_figures();
    sim::World world{120, 60};
    sim::Rules rules = sim::Rules::open1602();

    explicit Sea(bool island = false) {
        std::vector<sim::Player> players(5);
        players[0].role = sim::PlayerRole::Human;
        players[0].money = 10000;
        players[1].role = sim::PlayerRole::Computer;
        players[1].money = 10000;
        sim::make_neutral(players[4], sim::faction::kTrader);
        world.set_players(players);
        if (!island) {
            return;
        }
        sim::IslandMap map(6, 10);
        for (std::int32_t y = 0; y < 10; ++y) {
            for (std::int32_t x = 0; x < 6; ++x) {
                REQUIRE(map.place(*buildings.by_id(20101), x, y, 0, 0).ok());
            }
        }
        REQUIRE(map.place(*buildings.by_id(20103), 0, 4, 0, 0, 0, 0).ok());  // Kontor at the west coast
        for (std::uint32_t y = 0; y < 10; ++y) {
            for (std::uint32_t x = 0; x < 6; ++x) {
                map.set_city(x, y, 0, 0);
            }
        }
        REQUIRE(world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 40, 20}).ok());
        sim::City city;
        city.island = 0;
        city.index = 0;
        city.owner = 0;
        city.name = "Port";
        city.warehouse_x = 0;
        city.warehouse_y = 4;
        city.capacity = 30 * kTon;
        city.ensure_ware(24);
        city.trade.resize(25);
        world.add_city(city);
    }

    sim::Ship& add(std::uint32_t x, std::uint32_t y, std::uint16_t figure = 21, sim::PlayerId owner = 0,
                   std::uint8_t direction = 2) {
        sim::Ship s = sim::make_ship("Test", x, y, figure, owner, direction);
        s.cargo.resize(figure == 21 ? 4 : 6);
        world.add_ship(s);
        return world.ships().back();
    }
};

/// Runs the fleet for `ms` of game time in ticks of 50 ms; returns the events.
std::vector<sim::ShipEvent> run(sim::Fleet& fleet, sim::World& world, std::uint32_t ms) {
    std::vector<sim::ShipEvent> events;
    for (std::uint32_t t = 0; t < ms; t += 50) {
        world.set_time_ms(world.time_ms() + 50);
        fleet.tick(50);
        for (const auto& e : fleet.take_events()) {
            events.push_back(e);
        }
    }
    return events;
}

std::size_t count(const std::vector<sim::ShipEvent>& events, sim::ShipEvent::Kind kind) {
    return static_cast<std::size_t>(
        std::count_if(events.begin(), events.end(), [&](const sim::ShipEvent& e) { return e.kind == kind; }));
}

}  // namespace

namespace o1602::sim {

struct FleetGridTest {
    static void check(Fleet& fleet, std::size_t occupied) {
        fleet.build_squares();
        std::size_t count = 0;
        std::size_t used = 0;
        for (std::size_t square = 0; square < std::size_t{fleet.m_square_cols} * fleet.m_square_rows; ++square) {
            std::vector<std::uint32_t> in;
            fleet.m_squares.any(square, [&](std::uint32_t i) {
                in.push_back(i);
                return false;
            });
            CHECK(std::is_sorted(in.begin(), in.end()));
            count += in.size();
            used += in.empty() ? 0U : 1U;
        }
        CHECK(used == occupied);
        CHECK(count == fleet.m_world->ships().size());
    }
};

TEST_CASE("ships: the lists of who is in which square keep everyone who moves") {
    SquareLists lists;
    lists.rebuild(4, 5, [](std::size_t i) { return static_cast<std::uint32_t>(i % 2); });
    const auto in = [&](std::size_t square) {
        std::vector<std::uint32_t> out;
        lists.any(square, [&](std::uint32_t i) {
            out.push_back(i);
            return false;
        });
        std::sort(out.begin(), out.end());
        return out;
    };
    lists.move(2, 3);  // from the middle of its square
    lists.move(1, 3);
    lists.move(1, 3);  // where it is already
    CHECK((in(0) == std::vector<std::uint32_t>{0, 4}));
    CHECK(in(1) == std::vector<std::uint32_t>{3});
    CHECK((in(3) == std::vector<std::uint32_t>{1, 2}));
    CHECK(lists.any(0, [](std::uint32_t) { return true; }));
    lists.rebuild(4, 1, [](std::size_t) { return 2U; });
    CHECK((in(0).empty() && in(1).empty() && in(3).empty()));
    CHECK(in(2) == std::vector<std::uint32_t>{0});
}

}  // namespace o1602::sim

TEST_CASE("ships: rebuilding the grid forgets moved and removed ships even across a resize") {
    Sea sea;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    sea.add(1, 1);
    sea.add(2, 1);
    sim::FleetGridTest::check(fleet, 1);
    sea.world.ships().front().x = 110;
    sim::FleetGridTest::check(fleet, 2);
    sea.world = sim::World{16, 16};
    sim::FleetGridTest::check(fleet, 0);
    sea.add(1, 1);
    sim::FleetGridTest::check(fleet, 1);
}

TEST_CASE("ships: a course over open sea runs in steps of one or two tiles") {
    Sea sea;
    sim::SeaMap map;
    map.rebuild(sea.world, sea.buildings);
    sim::SeaPlanner planner;
    sim::SeaPlan plan;
    plan.start_x = 10;
    plan.start_y = 10;
    plan.aim_x = 20;
    plan.aim_y = 13;
    plan.goal = [](std::int32_t x, std::int32_t y) { return x == 20 && y == 13; };
    const sim::SeaCourse course = planner.plan(map, plan);
    REQUIRE(course.reached_goal);
    std::int32_t x = 10;
    std::int32_t y = 10;
    for (const std::uint8_t code : course.path) {
        const auto tiles = static_cast<std::int32_t>(code & 0x0FU);
        CHECK(tiles >= 1);
        CHECK(tiles <= 2);
        x += sim::step_x(static_cast<std::uint8_t>(code >> 4U)) * tiles;
        y += sim::step_y(static_cast<std::uint8_t>(code >> 4U)) * tiles;
    }
    CHECK(x == 20);
    CHECK(y == 13);
}

TEST_CASE("ships: water near hostile towers is avoided when a way round costs less") {
    Sea sea;
    sim::SeaMap map;
    map.rebuild(sea.world, sea.buildings);
    sim::SeaPlanner planner;
    sim::SeaPlan plan;
    plan.start_x = 10;
    plan.start_y = 30;
    plan.aim_x = 60;
    plan.aim_y = 30;
    plan.goal = [](std::int32_t x, std::int32_t y) { return x == 60 && y == 30; };
    const auto passes = [](const sim::SeaCourse& course, std::int32_t x0, std::int32_t y0, std::int32_t x1,
                           std::int32_t y1) {
        std::int32_t x = 10;
        std::int32_t y = 30;
        bool inside = false;
        for (const std::uint8_t code : course.path) {
            for (std::uint32_t i = 0; i < (code & 0x0FU); ++i) {
                x += sim::step_x(static_cast<std::uint8_t>(code >> 4U));
                y += sim::step_y(static_cast<std::uint8_t>(code >> 4U));
                inside = inside || (x >= x0 && x <= x1 && y >= y0 && y <= y1);
            }
        }
        return inside;
    };
    // Straight through without danger.
    sim::SeaCourse course = planner.plan(map, plan);
    REQUIRE(course.reached_goal);
    CHECK(passes(course, 30, 25, 40, 35));
    // A small square of danger: the course goes round it.
    plan.danger.push_back(sim::SeaPlan::Danger{30, 25, 40, 35});
    course = planner.plan(map, plan);
    REQUIRE(course.reached_goal);
    CHECK(!passes(course, 30, 25, 40, 35));
    // A wall of danger across the whole window: there is no way round, so the ship sails through.
    plan.danger = {sim::SeaPlan::Danger{30, -100, 33, 200}};
    course = planner.plan(map, plan);
    REQUIRE(course.reached_goal);
    CHECK(passes(course, 30, -100, 33, 200));
}

TEST_CASE("ships: courses go round islands without cutting their corners, also beyond the window") {
    Sea sea(true);
    sim::SeaMap map;
    map.rebuild(sea.world, sea.buildings);
    CHECK(!map.sailable(42, 25));  // ground
    CHECK(map.sailable(39, 25));
    CHECK(!map.sailable(-1, 5));  // outside the world: blocked (S-070)
    sim::SeaPlanner planner;
    sim::SeaPlan plan;
    plan.start_x = 30;
    plan.start_y = 25;
    plan.radius = 12;  // the goal lies outside: the course is a leg to the edge of the window
    plan.aim_x = 60;
    plan.aim_y = 25;
    plan.goal = [](std::int32_t x, std::int32_t y) { return x == 60 && y == 25; };
    sim::SeaCourse course = planner.plan(map, plan);
    REQUIRE(!course.path.empty());
    CHECK(!course.reached_goal);
    CHECK(course.end_x == 42);  // the window's edge, as close to the aim as the sea allows
    // Then the full way: around the island, never over land, never between two land tiles.
    plan.radius = 80;
    course = planner.plan(map, plan);
    REQUIRE(course.reached_goal);
    std::int32_t x = 30;
    std::int32_t y = 25;
    for (const std::uint8_t code : course.path) {
        const auto dir = static_cast<std::uint8_t>(code >> 4U);
        for (std::uint32_t i = 0; i < (code & 0x0FU); ++i) {
            const std::int32_t nx = x + sim::step_x(dir);
            const std::int32_t ny = y + sim::step_y(dir);
            CHECK(map.sailable(nx, ny));
            if ((dir & 1U) != 0) {
                CHECK(map.sailable(nx, y));
                CHECK(map.sailable(x, ny));
            }
            x = nx;
            y = ny;
        }
    }
    CHECK(x == 60);
    CHECK(y == 25);
}

TEST_CASE("ships: a ship sails at Speed / 200 tiles per second and turns in place") {
    Sea sea;
    sim::Ship& ship = sea.add(10, 10);
    const std::uint32_t id = ship.id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    CHECK(sea.world.ship(id)->health == 50 * kTon);  // full health for a ship without one
    CHECK(fleet.speed_milli(*sea.world.ship(id)) == 2500);
    REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::position(20, 10)}));
    // Ten tiles at 2.5 tiles per second: 4 s.
    auto events = run(fleet, sea.world, 3500);
    CHECK(count(events, sim::ShipEvent::Kind::Arrived) == 0);
    CHECK(sea.world.ship(id)->x == 19);  // 10.5 + 3.5 s * 2.5 tiles/s = 19.25
    events = run(fleet, sea.world, 700);
    CHECK(count(events, sim::ShipEvent::Kind::Arrived) == 1);
    CHECK(sea.world.ship(id)->x == 20);
    CHECK(sea.world.ship(id)->pos_x == 20 * sim::kShipUnit + sim::kShipUnit / 2);

    // Facing east, sailing north-west: three 45 degree steps take two turn times.
    REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::position(14, 4)}));
    run(fleet, sea.world, 250);  // the decision at the end of the wait and the first step
    CHECK(sea.world.ship(id)->direction != 2);
    run(fleet, sea.world, 6000);
    CHECK(sea.world.ship(id)->direction == 7);
    CHECK(sea.world.ship(id)->x == 14);
    CHECK(sea.world.ship(id)->y == 4);
}

TEST_CASE("ships: damage and a full hold slow a ship down") {
    Sea sea;
    sim::Ship& ship = sea.add(10, 10);
    for (sim::CargoSlot& c : ship.cargo) {
        c = sim::CargoSlot{kWood, sim::kHoldCapacity, 0};
    }
    const std::uint32_t id = ship.id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    CHECK(fleet.speed_milli(*sea.world.ship(id)) == 1250);  // half speed
    sea.world.ship(id)->health = 25 * kTon;                 // half health on top: a third
    CHECK(fleet.speed_milli(*sea.world.ship(id)) == 833);
    // A ship type its load does not slow (figures.toml `load_slowdown`, the large merchant ship's
    // in Open1602) is slowed by damage only; half the slowdown is three quarters of the speed.
    sea.world.ship(id)->health = 50 * kTon;
    assets::FigureType* type = sea.figures.get(sea.world.ship(id)->figure);
    REQUIRE(type != nullptr);
    type->ship.load_slowdown = 0;
    CHECK(fleet.speed_milli(*sea.world.ship(id)) == 2500);
    type->ship.load_slowdown = 50;
    CHECK(fleet.speed_milli(*sea.world.ship(id)) == 1666);
}

TEST_CASE("ships: an order onto land ends at the coast instead of being given up") {
    Sea sea(true);
    sim::Ship& ship = sea.add(30, 25);
    const std::uint32_t id = ship.id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::position(42, 25)}));
    const auto events = run(fleet, sea.world, 20000);
    CHECK(count(events, sim::ShipEvent::Kind::GaveUp) == 0);
    CHECK(count(events, sim::ShipEvent::Kind::Arrived) == 1);
    // At the water nearest to the click, right at the coast as in the original.
    const sim::Ship* s = sea.world.ship(id);
    CHECK(s->x == 39);
    CHECK(s->y == 25);
    CHECK(s->target.empty());
}

TEST_CASE("ships: an order deep into land or onto a lake ends at the nearest water the ship can sail to (issue 1024)") {
    Sea sea;
    // Land of 40 x 30 tiles at (40, 15) with a lake of 3 x 3 tiles around (60, 28).
    sim::IslandMap map(40, 30);
    for (std::int32_t y = 0; y < 30; ++y) {
        for (std::int32_t x = 0; x < 40; ++x) {
            const bool lake = std::abs(x - 20) <= 1 && std::abs(y - 13) <= 1;
            REQUIRE(map.place(*sea.buildings.by_id(lake ? 20102 : 20101), x, y, 0, 0).ok());
        }
    }
    REQUIRE(sea.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 40, 15}).ok());
    const std::uint32_t inland = sea.add(20, 25).id;
    const std::uint32_t lake = sea.add(20, 35).id;
    const std::uint32_t patrol = sea.add(20, 45).id;
    const std::uint32_t computer = sea.add(20, 5, 21, 1).id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    CHECK(fleet.order(sim::ShipOrder{0, inland, sim::Target::position(50, 28)}));
    CHECK(fleet.order(sim::ShipOrder{0, lake, sim::Target::position(60, 28)}));
    sim::ShipCommand c;
    c.ship = patrol;
    c.op = sim::ShipCommand::Op::Patrol;
    c.x = 55;
    c.y = 40;
    CHECK(fleet.command(c));
    CHECK(sea.world.ship(patrol)->route.stops[1].target == sim::Target::position(55, 45));
    // A computer's order stays as it gave it.
    CHECK(fleet.order(sim::ShipOrder{1, computer, sim::Target::position(50, 28)}));
    CHECK(sea.world.ship(computer)->target == sim::Target::position(50, 28));
    (void)run(fleet, sea.world, 60000);
    CHECK(sea.world.ship(inland)->x == 39);
    CHECK(sea.world.ship(inland)->y == 28);
    CHECK(sea.world.ship(inland)->target.empty());
    CHECK(sea.world.ship(lake)->x == 60);
    CHECK(sea.world.ship(lake)->y == 14);  // the north coast is nearer than the south
}

TEST_CASE("ships: a ship sails at once to a place next to or on a ship lying still (issue 928)") {
    Sea sea;
    sea.add(36, 25);
    const std::uint32_t next_to = sea.add(30, 25).id;
    const std::uint32_t onto = sea.add(30, 30).id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    REQUIRE(fleet.order(sim::ShipOrder{0, next_to, sim::Target::position(35, 25)}));
    REQUIRE(fleet.order(sim::ShipOrder{0, onto, sim::Target::position(36, 25)}));
    auto events = run(fleet, sea.world, 5000);
    // There within a few seconds, without waiting in front of the other ship.
    const sim::Ship* a = sea.world.ship(next_to);
    CHECK(a->x == 35);
    CHECK(a->y == 25);
    for (const auto& e : run(fleet, sea.world, 20000)) {
        events.push_back(e);
    }
    CHECK(count(events, sim::ShipEvent::Kind::GaveUp) == 0);
    CHECK(count(events, sim::ShipEvent::Kind::Arrived) == 2);
    // The place is taken: the free water nearest to it.
    const sim::Ship* b = sea.world.ship(onto);
    CHECK(sim::sea_distance(b->x - 36, b->y - 25) == 1);
}

TEST_CASE("ships: two ships sent to the same coast both get there (issue 928)") {
    Sea sea(true);
    const std::uint32_t first = sea.add(30, 25).id;
    const std::uint32_t second = sea.add(30, 28).id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    REQUIRE(fleet.order(sim::ShipOrder{0, first, sim::Target::position(42, 25)}));
    REQUIRE(fleet.order(sim::ShipOrder{0, second, sim::Target::position(42, 25)}));
    const auto events = run(fleet, sea.world, 30000);
    CHECK(count(events, sim::ShipEvent::Kind::GaveUp) == 0);
    CHECK(count(events, sim::ShipEvent::Kind::Arrived) == 2);
    const sim::Ship* a = sea.world.ship(first);
    const sim::Ship* b = sea.world.ship(second);
    CHECK(!(a->x == b->x && a->y == b->y));
    CHECK(a->x == 39);
    CHECK(b->x == 39);
    CHECK(std::abs(a->y - b->y) <= 2);
}

TEST_CASE("ships: loading and unloading at the own Kontor in whole tons, nothing lost") {
    Sea sea(true);
    sim::Ship& ship = sea.add(38, 25);
    const std::uint32_t id = ship.id;
    sim::City& city = *sea.world.city(0, 0);
    city.goods[kWood] = 250 * kTon + 10;
    city.goods[kTools] = 20 * kTon;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    REQUIRE(sim::building_in_reach(sea.world, sea.buildings, 0, 0, 4, 38, 25));
    CHECK(!sim::building_in_reach(sea.world, sea.buildings, 0, 0, 4, 33, 25));
    // Four holds of 50 t: 200 t of wood fit, the rest stays in the Kontor.
    CHECK(fleet.transfer(sim::CargoTransfer{0, id, kWood, true, 250 * kTon}) == 200 * kTon);
    CHECK(city.goods[kWood] == 50 * kTon + 10);
    CHECK(sea.world.ship(id)->load(kWood) == 200 * kTon);
    CHECK(fleet.transfer(sim::CargoTransfer{0, id, kTools, true, 10 * kTon}) == 0);  // no room
    // Unloading: only what the warehouse has room for (30 t per ware).
    CHECK(fleet.transfer(sim::CargoTransfer{0, id, kWood, false, 50 * kTon}) == 0);  // already over
    city.goods[kWood] = 5 * kTon;
    CHECK(fleet.transfer(sim::CargoTransfer{0, id, kWood, false, 50 * kTon}) == 25 * kTon);
    CHECK(city.goods[kWood] == 30 * kTon);
    CHECK(sea.world.ship(id)->load(kWood) == 175 * kTon);
    // Somebody else's ship may not use this Kontor without a treaty.
    sim::Ship& other = sea.add(38, 26, 21, 0);
    other.owner = 2;
    CHECK(fleet.transfer(sim::CargoTransfer{2, other.id, kWood, true, 10 * kTon}) == 0);
}

TEST_CASE("ships: with two Kontors in reach the goods go to the one whose window the player uses") {
    Sea sea(true);
    // A Kontor of the computer (player 1) just south of the human's, both within the ship's reach.
    sim::IslandMap& map = sea.world.island(0).map;
    REQUIRE(map.place(*sea.buildings.by_id(20103), 0, 6, 0, 0, 1, 1).ok());
    for (std::uint32_t y = 6; y < 10; ++y) {
        for (std::uint32_t x = 0; x < 6; ++x) {
            map.set_city(x, y, 1, 1);
        }
    }
    sim::City foreign = *sea.world.city(0, 0);
    foreign.index = 1;
    foreign.owner = 1;
    foreign.name = "Colony";
    foreign.warehouse_y = 6;
    foreign.goods.assign(25, 0);
    foreign.trade[kWood].buy = true;
    foreign.trade[kWood].buy_price = 20;
    foreign.trade[kWood].limit = 30 * kTon;
    sea.world.add_city(foreign);
    sea.world.diplomacy().relation(0, 1).trade = sim::Treaty::Signed;
    sea.world.diplomacy().relation(1, 0).trade = sim::Treaty::Signed;
    sim::Ship& ship = sea.add(38, 26);
    const std::uint32_t id = ship.id;
    ship.cargo[0] = sim::CargoSlot{kWood, 20 * kTon, 0};
    REQUIRE(sim::building_in_reach(sea.world, sea.buildings, 0, 0, 4, 38, 26));
    REQUIRE(sim::building_in_reach(sea.world, sea.buildings, 0, 0, 6, 38, 26));
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    sim::CargoTransfer sell{0, id, kWood, false, 10 * kTon};
    sell.kontor_island = 0;
    sell.kontor_city = 1;
    const std::int64_t money = sea.world.player(0)->money;
    CHECK(fleet.transfer(sell) == 10 * kTon);
    CHECK(sea.world.city(0, 1)->goods[kWood] == 10 * kTon);
    CHECK(sea.world.city(0, 0)->goods[kWood] == 0);
    CHECK(sea.world.player(0)->money == money + 200);
    // Without a window the own Kontor comes first, as before.
    CHECK(fleet.transfer(sim::CargoTransfer{0, id, kWood, false, 5 * kTon}) == 5 * kTon);
    CHECK(sea.world.city(0, 0)->goods[kWood] == 5 * kTon);
}

TEST_CASE("ships: a trade route loads where it should and delivers at the next stop") {
    Sea sea(true);
    sim::City second = *sea.world.city(0, 0);
    // A second city of the same player on another island far east.
    sim::IslandMap map(4, 4);
    for (std::int32_t y = 0; y < 4; ++y) {
        for (std::int32_t x = 0; x < 4; ++x) {
            REQUIRE(map.place(*sea.buildings.by_id(20101), x, y, 0, 0).ok());
        }
    }
    REQUIRE(map.place(*sea.buildings.by_id(20103), 0, 1, 0, 0, 0, 0).ok());
    REQUIRE(sea.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 90, 30}).ok());
    second.island = 1;
    second.warehouse_x = 0;
    second.warehouse_y = 1;
    second.goods.assign(25, 0);
    sea.world.add_city(second);
    sea.world.city(0, 0)->goods[kWood] = 30 * kTon;
    sim::Ship& ship = sea.add(30, 25);
    const std::uint32_t id = ship.id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    using Op = sim::RouteEdit::Op;
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 0, 0, sim::Target::city_of(0, 0)}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetEntry, 0, 0, {}, sim::RouteEntry{kWood, false, 20 * kTon}}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 1, 0, sim::Target::city_of(1, 0)}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetEntry, 1, 0, {}, sim::RouteEntry{kWood, true, 50 * kTon}}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::Start}));
    // Goods only, and no other player's ship as a stop: goods between ships move without payment.
    CHECK(!fleet.edit_route(sim::RouteEdit{0, id, Op::SetEntry, 2, 0, {}, sim::RouteEntry{25, false, kTon}}));
    sim::Ship& stranger = sea.add(40, 25);
    stranger.owner = 1;
    const std::uint32_t stranger_id = stranger.id;
    CHECK(!fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 2, 0, sim::Target::other_ship(stranger_id)}));
    sea.world.ship(stranger_id)->owner = 0;
    CHECK(fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 2, 0, sim::Target::other_ship(stranger_id)}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::ClearStop, 2}));
    auto events = run(fleet, sea.world, 60000);
    CHECK(count(events, sim::ShipEvent::Kind::RouteWarning) == 0);
    // At the first stop it filled up to 20 t; at the second it delivered all of it.
    CHECK(sea.world.city(1, 0)->goods[kWood] >= 20 * kTon);
    CHECK(sea.world.city(0, 0)->goods[kWood] <= 10 * kTon);
    CHECK(sea.world.ship(id)->route.active);
}

TEST_CASE("ships: a trade route leaves the stock its owner set, loading by hand does not") {
    Sea sea(true);
    sim::City& city = *sea.world.city(0, 0);
    city.goods[kWood] = 60 * kTon + 5;
    city.set_route_keep(kWood, 50 * kTon);
    const std::uint32_t id = sea.add(30, 25).id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    using Op = sim::RouteEdit::Op;
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 0, 0, sim::Target::city_of(0, 0)}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetEntry, 0, 0, {}, sim::RouteEntry{kWood, false, 20 * kTon}}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::Start}));
    // Round after round it asks for 20 t and gets the 10 t above the limit, without a complaint.
    auto events = run(fleet, sea.world, 60000);
    CHECK(sea.world.city(0, 0)->goods[kWood] == 50 * kTon + 5);
    CHECK(sea.world.ship(id)->load(kWood) == 10 * kTon);
    CHECK(count(events, sim::ShipEvent::Kind::Refused) == 0);
    CHECK(count(events, sim::ShipEvent::Kind::RouteWarning) == 0);
    // By hand all of it.
    CHECK(fleet.transfer(sim::CargoTransfer{0, id, kWood, true, 5 * kTon}) == 5 * kTon);
    CHECK(sea.world.city(0, 0)->goods[kWood] == 45 * kTon + 5);
}

TEST_CASE("ships: a route keeps each ware in the holds its entries name, round after round") {
    // A ship of six holds: holds 1+2 spices, 3+4 cocoa, 5+6 cloth, loaded at one city and delivered
    // at another. Part loads (little spice) and part deliveries (a small store) must never push a
    // ware into another's hold, and the route must not warn.
    using assets::ware::kCloth;
    using assets::ware::kCocoa;
    using assets::ware::kSpices;
    Sea sea(true);
    sim::City second = *sea.world.city(0, 0);
    sim::IslandMap map(4, 4);
    for (std::int32_t y = 0; y < 4; ++y) {
        for (std::int32_t x = 0; x < 4; ++x) {
            REQUIRE(map.place(*sea.buildings.by_id(20101), x, y, 0, 0).ok());
        }
    }
    REQUIRE(map.place(*sea.buildings.by_id(20103), 0, 1, 0, 0, 0, 0).ok());
    REQUIRE(sea.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 90, 30}).ok());
    second.island = 1;
    second.warehouse_x = 0;
    second.warehouse_y = 1;
    second.goods.assign(25, 0);
    second.capacity = 40 * kTon;  // takes less than a full hold of each ware per visit
    sea.world.add_city(second);
    sea.world.city(0, 0)->capacity = 400 * kTon;
    const std::uint32_t id = sea.add(30, 25, 29).id;
    REQUIRE(sea.world.ship(id)->cargo.size() == 6);
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    using Op = sim::RouteEdit::Op;
    const std::array<std::uint8_t, 6> wares{kSpices, kSpices, kCocoa, kCocoa, kCloth, kCloth};
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 0, 0, sim::Target::city_of(0, 0)}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 1, 0, sim::Target::city_of(1, 0)}));
    for (std::uint8_t h = 0; h < 6; ++h) {
        REQUIRE(fleet.edit_route(
            sim::RouteEdit{0, id, Op::SetEntry, 0, h, {}, sim::RouteEntry{wares[h], false, 50 * kTon}}));
        REQUIRE(fleet.edit_route(
            sim::RouteEdit{0, id, Op::SetEntry, 1, h, {}, sim::RouteEntry{wares[h], true, 50 * kTon}}));
    }
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::Start}));
    std::vector<sim::ShipEvent> events;
    std::uint32_t delivered = 0;
    bool mixed = false;
    for (std::uint32_t t = 0; t < 600000; t += 50) {
        // The first city makes a little spice and plenty of the rest; the second uses up all.
        sim::City& home = *sea.world.city(0, 0);
        home.goods[kSpices] = std::max(home.goods[kSpices], 30 * kTon);
        home.goods[kCocoa] = 200 * kTon;
        home.goods[kCloth] = 200 * kTon;
        sim::City& market = *sea.world.city(1, 0);
        for (const std::uint8_t w : {kSpices, kCocoa, kCloth}) {
            delivered += market.goods[w];
            market.goods[w] = 0;
        }
        sea.world.set_time_ms(sea.world.time_ms() + 50);
        fleet.tick(50);
        for (const auto& e : fleet.take_events()) {
            events.push_back(e);
        }
        const sim::Ship& ship = *sea.world.ship(id);
        for (std::size_t h = 0; h < 6; ++h) {
            mixed = mixed || (ship.cargo[h].ware != 0 && ship.cargo[h].ware != wares[h]);
        }
    }
    CHECK(!mixed);
    CHECK(count(events, sim::ShipEvent::Kind::RouteWarning) == 0);
    CHECK(delivered > 500 * kTon);  // it kept going
    CHECK(sea.world.ship(id)->route.active);
}

TEST_CASE("ships: a route sorts holds that got mixed up back into place as they empty") {
    using assets::ware::kCocoa;
    using assets::ware::kSpices;
    Sea sea(true);
    sim::City& city = *sea.world.city(0, 0);
    city.capacity = 400 * kTon;
    city.goods[kSpices] = 200 * kTon;
    city.goods[kCocoa] = 200 * kTon;
    sim::Ship& ship = sea.add(38, 25);
    const std::uint32_t id = ship.id;
    // Holds 1+2 cocoa, 3+4 spices by the route; from earlier, cocoa also lies in hold 3.
    ship.cargo[0] = sim::CargoSlot{kCocoa, 30 * kTon, 0};
    ship.cargo[2] = sim::CargoSlot{kCocoa, 20 * kTon, 0};
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    using Op = sim::RouteEdit::Op;
    const std::array<std::uint8_t, 4> wares{kCocoa, kCocoa, kSpices, kSpices};
    // First 20 t of cocoa ashore, which empties the hold it does not belong in; then all loaded.
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 0, 0, sim::Target::city_of(0, 0)}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetEntry, 0, 0, {}, sim::RouteEntry{kCocoa, true, 20 * kTon}}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 1, 0, sim::Target::city_of(0, 0)}));
    for (std::uint8_t h = 0; h < 4; ++h) {
        REQUIRE(fleet.edit_route(
            sim::RouteEdit{0, id, Op::SetEntry, 1, h, {}, sim::RouteEntry{wares[h], false, 50 * kTon}}));
    }
    sim::RouteEdit one_way{0, id, Op::OneWay};
    one_way.on = true;
    REQUIRE(fleet.edit_route(one_way));  // ends after the loading stop
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::Start}));
    (void)run(fleet, sea.world, 30000);
    CHECK(!sea.world.ship(id)->route.active);
    const sim::Ship& after = *sea.world.ship(id);
    for (std::size_t h = 0; h < 4; ++h) {
        CHECK(after.cargo[h].ware == wares[h]);
        CHECK(after.cargo[h].amount == 50 * kTon);
    }
}

TEST_CASE("ships: a route uses all eight stops, and another ship of the owner can take its stops") {
    Sea sea(true);
    sim::City second = *sea.world.city(0, 0);
    sim::IslandMap map(4, 4);
    for (std::int32_t y = 0; y < 4; ++y) {
        for (std::int32_t x = 0; x < 4; ++x) {
            REQUIRE(map.place(*sea.buildings.by_id(20101), x, y, 0, 0).ok());
        }
    }
    REQUIRE(map.place(*sea.buildings.by_id(20103), 0, 1, 0, 0, 0, 0).ok());
    REQUIRE(sea.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 90, 30}).ok());
    second.island = 1;
    second.warehouse_x = 0;
    second.warehouse_y = 1;
    second.goods.assign(25, 0);
    sea.world.add_city(second);
    sea.world.city(0, 0)->goods[kWood] = 30 * kTon;
    const std::uint32_t id = sea.add(30, 25).id;
    const std::uint32_t copy_id = sea.add(32, 25).id;
    sim::Ship& stranger = sea.add(34, 25);
    stranger.owner = 1;
    const std::uint32_t stranger_id = stranger.id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    using Op = sim::RouteEdit::Op;
    // The first stop and the last of eight; the six between stay empty.
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 0, 0, sim::Target::city_of(0, 0)}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetEntry, 0, 0, {}, sim::RouteEntry{kWood, false, 20 * kTon}}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 7, 0, sim::Target::city_of(1, 0)}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetEntry, 7, 1, {}, sim::RouteEntry{kWood, true, 50 * kTon}}));
    CHECK(!fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 8, 0, sim::Target::city_of(1, 0)}));
    CHECK(sea.world.ship(id)->route.beyond_original());
    // Taking the stops: only from a ship of the same owner, never from itself or a stranger.
    const auto copy = [&](sim::PlayerId player, std::uint32_t to, std::uint32_t from) {
        sim::RouteEdit e{player, to, Op::CopyFrom};
        e.target = sim::Target::other_ship(from);
        return fleet.edit_route(e);
    };
    CHECK(!copy(0, copy_id, copy_id));
    CHECK(!copy(0, copy_id, stranger_id));
    CHECK(!copy(1, stranger_id, id));
    CHECK(!copy(0, id, copy_id));  // nothing to take: no city on its route
    REQUIRE(copy(0, copy_id, id));
    CHECK(sea.world.ship(copy_id)->route.stops == sea.world.ship(id)->route.stops);
    CHECK(!sea.world.ship(copy_id)->route.active);
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::Start}));
    auto events = run(fleet, sea.world, 60000);
    CHECK(count(events, sim::ShipEvent::Kind::RouteWarning) == 0);
    // It loaded at the first stop and delivered at the eighth.
    CHECK(sea.world.city(1, 0)->goods[kWood] >= 20 * kTon);
    CHECK(sea.world.city(0, 0)->goods[kWood] <= 10 * kTon);
    // A running route takes the new stops at once and sails to the first of them.
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, copy_id, Op::SetStop, 2, 0, sim::Target::city_of(1, 0)}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, copy_id, Op::ClearStop, 0}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, copy_id, Op::ClearStop, 7}));
    REQUIRE(copy(0, id, copy_id));
    const sim::Ship& running = *sea.world.ship(id);
    CHECK(running.route.active);
    CHECK(running.route.current == 2);
    CHECK(running.target == sim::Target::city_of(1, 0));
}

TEST_CASE("ships: a stop takes as many wares as the ship has holds, beyond the original's three") {
    // Wares 16..21 at the first city, each loaded there and delivered at the second.
    constexpr std::uint8_t kFirst = 16;
    constexpr std::size_t kWares = 6;
    for (const std::uint16_t figure : {std::uint16_t{21}, std::uint16_t{29}}) {  // four and six holds
        Sea sea(true);
        sim::City second = *sea.world.city(0, 0);
        sim::IslandMap map(4, 4);
        for (std::int32_t y = 0; y < 4; ++y) {
            for (std::int32_t x = 0; x < 4; ++x) {
                REQUIRE(map.place(*sea.buildings.by_id(20101), x, y, 0, 0).ok());
            }
        }
        REQUIRE(map.place(*sea.buildings.by_id(20103), 0, 1, 0, 0, 0, 0).ok());
        REQUIRE(sea.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 90, 30}).ok());
        second.island = 1;
        second.warehouse_x = 0;
        second.warehouse_y = 1;
        second.goods.assign(25, 0);
        sea.world.add_city(second);
        for (std::size_t w = 0; w < kWares; ++w) {
            sea.world.city(0, 0)->goods[kFirst + w] = 20 * kTon;
        }
        const std::uint32_t id = sea.add(30, 25, figure).id;
        sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
        const std::size_t holds = sim::usable_holds(*sea.world.ship(id), sea.figures);
        REQUIRE(sim::usable_route_entries(*sea.world.ship(id), sea.figures) == holds);
        using Op = sim::RouteEdit::Op;
        REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 0, 0, sim::Target::city_of(0, 0)}));
        REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 1, 0, sim::Target::city_of(1, 0)}));
        for (std::uint8_t w = 0; w < kWares; ++w) {
            const auto ware = static_cast<std::uint8_t>(kFirst + w);
            REQUIRE(fleet.edit_route(
                sim::RouteEdit{0, id, Op::SetEntry, 0, w, {}, sim::RouteEntry{ware, false, 10 * kTon}}));
            REQUIRE(fleet.edit_route(
                sim::RouteEdit{0, id, Op::SetEntry, 1, w, {}, sim::RouteEntry{ware, true, 50 * kTon}}));
        }
        CHECK(!fleet.edit_route(sim::RouteEdit{0, id, Op::SetEntry, 0, 8, {}, sim::RouteEntry{kWood, false, kTon}}));
        CHECK(sea.world.ship(id)->route.beyond_original_entries());
        CHECK(!sea.world.ship(id)->route.beyond_original_stops());
        REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::Start}));
        const auto events = run(fleet, sea.world, 60000);
        CHECK(count(events, sim::ShipEvent::Kind::RouteWarning) == 0);
        // One ware per hold arrived; the ones beyond stay stored but unused.
        for (std::size_t w = 0; w < kWares; ++w) {
            CHECK((sea.world.city(1, 0)->goods[kFirst + w] >= 10 * kTon) == (w < holds));
            CHECK(sea.world.ship(id)->route.stops[0].entries[w].ware == kFirst + w);
        }
    }
}

TEST_CASE("ships: the free trader buys cheap goods and comes back with tools") {
    Sea sea(true);
    sim::City& city = *sea.world.city(0, 0);
    city.goods[kWood] = 30 * kTon;
    city.trade[kWood] = sim::City::Trade{true, false, 10, 0, 5 * kTon, 0};     // sells wood at 10, keeps 5 t
    city.trade[kTools] = sim::City::Trade{false, true, 0, 120, 0, 20 * kTon};  // buys tools at 120
    // The only Kontor: after his visit he has nowhere else to go, so his goods do not age further.
    sim::Ship& trader = sea.add(30, 25, 29, 4);
    trader.trader = true;
    trader.trader_goods.resize(25);
    trader.trader_goods[kTools] = sim::TraderGood{70, 0, 4 * kTon};
    const std::uint32_t id = trader.id;
    sea.rules.trader_reach = sim::TraderReach::Original;  // Open1602 sends him away and back again
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    const std::int32_t money = sea.world.players()[0].money;
    const auto events = run(fleet, sea.world, 30000);
    CHECK(count(events, sim::ShipEvent::Kind::Traded) >= 2);
    // He took 10 t of wood (at most 10 t a visit) and sold 4 t of tools.
    CHECK(sea.world.ship(id)->trader_goods[kWood].amount == 10 * kTon);
    CHECK(sea.world.ship(id)->trader_goods[kTools].amount == 0);
    CHECK(city.goods[kWood] == 20 * kTon);
    CHECK(city.goods[kTools] == 4 * kTon);
    CHECK(sea.world.players()[0].money == money + 10 * 10 - 4 * 120);
    CHECK(sea.world.players()[4].money == 0);  // his own money never changes
}

TEST_CASE("ships: the free trader leaves an improved computer gold for the players' sales") {
    const auto tools_bought = [](sim::PlayerRole role, bool classic, std::int32_t money) {
        Sea sea(true);
        sim::Player& player = *sea.world.player(0);
        player.role = role;
        player.money = money;
        sea.rules.bugs.classic_ai = classic;
        sim::City& city = *sea.world.city(0, 0);
        city.trade[kTools] = sim::City::Trade{false, true, 0, 120, 0, 20 * kTon};  // buys tools at 120
        sim::Ship& trader = sea.add(30, 25, 29, 4);
        trader.trader = true;
        trader.trader_goods.resize(25);
        trader.trader_goods[kTools] = sim::TraderGood{70, 0, 4 * kTon};
        sea.rules.trader_reach = sim::TraderReach::Original;
        sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
        run(fleet, sea.world, 30000);
        return city.goods[kTools] / kTon;
    };
    const auto money = static_cast<std::int32_t>(sim::kComputerTradeReserve) + 2 * 120;
    CHECK(tools_bought(sim::PlayerRole::Computer, false, money) == 2);  // keeps the reserve
    CHECK(tools_bought(sim::PlayerRole::Computer, true, money) == 4);   // the original's computers do not
    CHECK(tools_bought(sim::PlayerRole::Human, false, 4 * 120) == 4);   // nor do humans
}

TEST_CASE("ships: at the only Kontor of the world the free trader sails out and comes back") {
    Sea sea(true);
    sim::City& city = *sea.world.city(0, 0);
    city.goods[kWood] = 30 * kTon;
    city.trade[kWood] = sim::City::Trade{true, false, 10, 0, 5 * kTon, 0};
    sim::Ship& trader = sea.add(30, 25, 29, 4);
    trader.trader = true;
    trader.trader_goods.resize(25);
    const std::uint32_t id = trader.id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    REQUIRE(sea.rules.trader_reach == sim::TraderReach::Scaled);
    const auto first = run(fleet, sea.world, 30000);
    REQUIRE(count(first, sim::ShipEvent::Kind::Traded) >= 1);
    CHECK(city.goods[kWood] == 20 * kTon);
    // After his visit he heads for the map edge, then comes back for more.
    const sim::Ship& s = *sea.world.ship(id);
    CHECK(s.target.kind == sim::Target::Kind::Position);
    CHECK((s.target.x == 0 || s.target.y == 0 || s.target.x == 119 || s.target.y == 59));
    run(fleet, sea.world, 900000);
    CHECK(city.goods[kWood] < 20 * kTon);
    CHECK(sea.world.ships().size() == 1);  // still the one trader, no second one for a single Kontor
}

TEST_CASE("ships: a trader that gives up or sinks is no longer on its way to the city (S-119)") {
    for (const bool sinks : {false, true}) {
        Sea sea(true);
        sim::City& city = *sea.world.city(0, 0);
        sim::Ship& trader = sea.add(100, 50, 29, 4);
        trader.trader = true;
        trader.trader_goods.resize(25);
        const std::uint32_t id = trader.id;
        sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
        run(fleet, sea.world, 1000);
        REQUIRE(sea.world.ship(id)->target.kind == sim::Target::Kind::City);
        CHECK(city.trader_inbound);
        if (sinks) {
            fleet.sink(*sea.world.ship(id), sim::kNoPlayer);
        } else {
            city.warehouse_x.reset();  // the Kontor is gone: the order ends on the way
            run(fleet, sea.world, 1000);
            CHECK(sea.world.ship(id)->target.empty());
        }
        CHECK(!city.trader_inbound);
    }
}

/// An island of 20 x 12 tiles at (40, 20) with a lake inside it (local columns 10..15, rows 3..8)
/// and a Kontor of `owner` on its west coast; ships in the lake cannot reach the Kontor.
void add_lake_island(Sea& sea, sim::PlayerId owner) {
    sim::IslandMap map(20, 12);
    for (std::int32_t y = 0; y < 12; ++y) {
        for (std::int32_t x = 0; x < 20; ++x) {
            const bool lake = x >= 10 && x <= 15 && y >= 3 && y <= 8;
            REQUIRE(map.place(*sea.buildings.by_id(lake ? 20102 : 20101), x, y, 0, 0).ok());
        }
    }
    REQUIRE(map.place(*sea.buildings.by_id(20103), 0, 4, 0, owner, 0, 0).ok());
    for (std::uint32_t y = 0; y < 12; ++y) {
        for (std::uint32_t x = 0; x < 20; ++x) {
            map.set_city(x, y, 0, owner);
        }
    }
    REQUIRE(sea.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 40, 20}).ok());
    sim::City city;
    city.island = 0;
    city.index = 0;
    city.owner = owner;
    city.name = "Port";
    city.warehouse_x = 0;
    city.warehouse_y = 4;
    city.capacity = 30 * kTon;
    city.ensure_ware(24);
    city.trade.resize(25);
    sea.world.add_city(city);
}

/// Sends `n` ships of the human from the lake to the Kontor, 12 tiles away; each gives up.
/// Returns the events.
std::vector<sim::ShipEvent> give_up(Sea& sea, sim::Fleet& fleet, std::uint32_t n) {
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint32_t id = sea.add(52, 23 + i).id;
        REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::city_of(0, 0)}));
    }
    return run(fleet, sea.world, 20000);
}

std::size_t blamed(const sim::World& world, sim::PlayerId by, sim::PlayerId whom) {
    const auto& events = world.diplomacy().events(by);
    return static_cast<std::size_t>(std::count_if(events.begin(), events.end(), [&](const sim::DiplomacyEvent& e) {
        return e.type == sim::DiplomacyEventType::ShipsNearby && e.partner == whom;
    }));
}

TEST_CASE("ships: four ships that give up a computer's Kontor make it blame the human ships near it") {
    Sea sea;
    add_lake_island(sea, 1);
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    REQUIRE(count(give_up(sea, fleet, 3), sim::ShipEvent::Kind::GaveUp) == 3);
    CHECK(sea.world.city(0, 0)->ships_gave_up == 3);
    CHECK(blamed(sea.world, 1, 0) == 0);
    REQUIRE(count(give_up(sea, fleet, 1), sim::ShipEvent::Kind::GaveUp) == 1);
    CHECK(sea.world.city(0, 0)->ships_gave_up == 0);
    CHECK(blamed(sea.world, 1, 0) == 1);

    // Not at peace, or a human's Kontor: nobody is blamed.
    Sea war;
    add_lake_island(war, 1);
    war.world.diplomacy().relation(1, 0).peace = sim::Treaty::None;
    sim::Fleet war_fleet(war.world, war.buildings, war.figures, war.rules);
    give_up(war, war_fleet, 4);
    CHECK(blamed(war.world, 1, 0) == 0);
    Sea own;
    add_lake_island(own, 0);
    sim::Fleet own_fleet(own.world, own.buildings, own.figures, own.rules);
    give_up(own, own_fleet, 4);
    CHECK(own.world.city(0, 0)->ships_gave_up == 0);
}

/// An island of 15 x 13 tiles at (40, 18) with a Kontor of the human in its middle; the only water
/// in its reach lies in an inlet one tile wide (row 24, columns 50..54) open to the east.
void add_inlet_island(Sea& sea) {
    sim::IslandMap map(15, 13);
    for (std::int32_t y = 0; y < 13; ++y) {
        for (std::int32_t x = 0; x < 15; ++x) {
            const bool inlet = y == 6 && x >= 10;
            REQUIRE(map.place(*sea.buildings.by_id(inlet ? 20102 : 20101), x, y, 0, 0).ok());
        }
    }
    REQUIRE(map.place(*sea.buildings.by_id(20103), 6, 5, 0, 0, 0, 0).ok());
    for (std::uint32_t y = 0; y < 13; ++y) {
        for (std::uint32_t x = 0; x < 15; ++x) {
            map.set_city(x, y, 0, 0);
        }
    }
    REQUIRE(sea.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 40, 18}).ok());
    sim::City city;
    city.island = 0;
    city.index = 0;
    city.owner = 0;
    city.name = "Port";
    city.warehouse_x = 6;
    city.warehouse_y = 5;
    city.capacity = 30 * kTon;
    city.ensure_ware(24);
    city.trade.resize(25);
    sea.world.add_city(city);
}

TEST_CASE("ships: a ship waits for another one to leave a narrow inlet instead of giving up (S-121)") {
    // Found in game03.gam: a free trader gave up a Kontor because another one lay in its inlet.
    Sea sea;
    add_inlet_island(sea);
    const std::uint32_t lying = sea.add(54, 24).id;  // in the inlet's mouth
    const std::uint32_t coming = sea.add(57, 22).id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    REQUIRE(fleet.order(sim::ShipOrder{0, coming, sim::Target::city_of(0, 0)}));
    auto events = run(fleet, sea.world, 5000);
    REQUIRE(fleet.order(sim::ShipOrder{0, lying, sim::Target::position(75, 40)}));
    for (const auto& e : run(fleet, sea.world, 30000)) {
        events.push_back(e);
    }
    CHECK(count(events, sim::ShipEvent::Kind::GaveUp) == 0);
    CHECK(sea.world.ship(coming)->target.empty());
    CHECK(sea.world.ship(coming)->x >= 50);
    CHECK(sea.world.ship(coming)->x <= 52);
    CHECK(sea.world.ship(coming)->y == 24);

    // A ship that stays in the way is still given up, later: the Kontor counts it.
    Sea blocked;
    add_inlet_island(blocked);
    blocked.add(54, 24);
    const std::uint32_t waiting = blocked.add(57, 22).id;
    sim::Fleet blocked_fleet(blocked.world, blocked.buildings, blocked.figures, blocked.rules);
    REQUIRE(blocked_fleet.order(sim::ShipOrder{0, waiting, sim::Target::city_of(0, 0)}));
    CHECK(count(run(blocked_fleet, blocked.world, 15000), sim::ShipEvent::Kind::GaveUp) == 0);
    CHECK(count(run(blocked_fleet, blocked.world, 20000), sim::ShipEvent::Kind::GaveUp) == 1);
    CHECK(blocked.world.city(0, 0)->ships_gave_up == 1);
}

TEST_CASE("ships: a computer's shipyard that cannot launch its ship 100 times blames the human ships near it") {
    Sea sea;
    // An island of ground only, 40 x 40: the yard in its middle finds no water within its Radius.
    sim::IslandMap map(40, 40);
    for (std::int32_t y = 0; y < 40; ++y) {
        for (std::int32_t x = 0; x < 40; ++x) {
            REQUIRE(map.place(*sea.buildings.by_id(20101), x, y, 0, 0).ok());
        }
    }
    REQUIRE(map.place(*sea.buildings.by_id(20104), 18, 18, 0, 1, 0, 0).ok());
    for (std::uint32_t y = 0; y < 40; ++y) {
        for (std::uint32_t x = 0; x < 40; ++x) {
            map.set_city(x, y, 0, 1);  // the computer's land
        }
    }
    REQUIRE(sea.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 40, 10}).ok());
    sim::CostBuilding yard{sim::CostBuilding::Kind::Shipyard, 0, 18, 18, true};
    yard.order = 0;
    yard.progress = 1000 * kTon;  // finished long ago
    sea.world.add_cost_building(yard);
    sea.add(60, 30);  // a ship of the human 4 tiles from the yard
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    run(fleet, sea.world, 1080 * 1000);  // 99 tries, 11 s apart
    CHECK(sea.world.cost_buildings()[0].failed_launches == 99);
    CHECK(blamed(sea.world, 1, 0) == 0);
    run(fleet, sea.world, 11 * 1000);
    CHECK(sea.world.cost_buildings()[0].failed_launches == 0);
    CHECK(blamed(sea.world, 1, 0) == 1);
    CHECK(sea.world.ships().size() == 1);  // still no new ship
}

/// A 40 x 40 island of ground at (40, 10) with a finished order in the human's small shipyard at
/// (18, 18) (Radius 12, centre 19, 19) and one sea tile at `water` (island tiles).
sim::Fleet& blocked_yard(Sea& sea, std::pair<std::int32_t, std::int32_t> water, std::optional<sim::Fleet>& fleet) {
    sim::IslandMap map(40, 40);
    for (std::int32_t y = 0; y < 40; ++y) {
        for (std::int32_t x = 0; x < 40; ++x) {
            const bool sea_tile = x == water.first && y == water.second;
            REQUIRE(map.place(*sea.buildings.by_id(sea_tile ? 20102 : 20101), x, y, 0, 0).ok());
        }
    }
    REQUIRE(map.place(*sea.buildings.by_id(20104), 18, 18, 0, 0, 0, 0).ok());
    REQUIRE(sea.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 40, 10}).ok());
    sim::CostBuilding yard{sim::CostBuilding::Kind::Shipyard, 0, 18, 18, true};
    yard.order = 0;
    yard.progress = 25 * kTon - 1;  // one cycle short
    yard.wood = 10 * kTon;
    yard.cloth = 10 * kTon;
    sea.world.add_cost_building(yard);
    fleet.emplace(sea.world, sea.buildings, sea.figures, sea.rules);
    return *fleet;
}

TEST_CASE("ships: a finished ship appears only within its shipyard's catchment circle") {
    // Inside the square around the centre but outside the circle (row 11 of a radius of 12 is
    // 5 tiles wide): the ship waits, and its owner is told once.
    Sea corner;
    std::optional<sim::Fleet> corner_fleet;
    sim::Fleet& f = blocked_yard(corner, {19 + 11, 19 + 11}, corner_fleet);
    const auto events = run(f, corner.world, 60 * 1000);
    CHECK(count(events, sim::ShipEvent::Kind::ShipLaunched) == 0);
    CHECK(count(events, sim::ShipEvent::Kind::LaunchBlocked) == 1);
    CHECK(corner.world.ships().empty());
    CHECK(corner.world.cost_buildings()[0].order == 0);

    // The same row, within the circle: launched there.
    Sea inside;
    std::optional<sim::Fleet> inside_fleet;
    sim::Fleet& g = blocked_yard(inside, {19 + 5, 19 + 11}, inside_fleet);
    const auto launched = run(g, inside.world, 60 * 1000);
    CHECK(count(launched, sim::ShipEvent::Kind::ShipLaunched) == 1);
    CHECK(count(launched, sim::ShipEvent::Kind::LaunchBlocked) == 0);
    REQUIRE(inside.world.ships().size() == 1);
    CHECK(inside.world.ships()[0].x == 40 + 24);
    CHECK(inside.world.ships()[0].y == 10 + 30);
}

TEST_CASE("ships: a scenario can keep the free trader away from a player") {
    Sea sea(true);
    sea.world.player(0)->scenario.flags = sim::scenario_flag::kNoTrader;
    sim::City& city = *sea.world.city(0, 0);
    city.goods[kWood] = 30 * kTon;
    city.trade[kWood] = sim::City::Trade{true, false, 10, 0, 5 * kTon, 0};
    sim::Ship& trader = sea.add(30, 25, 29, 4);
    trader.trader = true;
    trader.trader_goods.resize(25);
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    const std::int32_t money = sea.world.players()[0].money;
    const auto events = run(fleet, sea.world, 30000);
    CHECK(count(events, sim::ShipEvent::Kind::Traded) == 0);
    CHECK(city.goods[kWood] == 30 * kTon);
    CHECK(sea.world.players()[0].money == money);
}

TEST_CASE("ships: with more than four players the free trader looks only as far as in a four-player game") {
    Sea sea;
    sim::Rules original = sim::Rules::original();
    CHECK(original.trader_reach == sim::TraderReach::Original);
    CHECK(sea.rules.trader_reach == sim::TraderReach::Scaled);
    // Four players (slots 0 to 3): the original's 12 nearest Kontors, whatever the rule.
    CHECK(sim::trader_reach_players(sea.world, sea.rules) == 0);
    CHECK(sim::trader_candidates(sea.world, sea.rules, 24) == 12);
    // Twelve players (slots 5 to 12 computers as well): the share of Kontors four of them would
    // have, at least 3 and at most 12.
    std::vector<sim::Player> players = sea.world.players();
    players.resize(13);
    for (std::size_t i = 5; i < players.size(); ++i) {
        players[i].role = sim::PlayerRole::Computer;
    }
    sea.world.set_players(players);
    CHECK(sim::trader_reach_players(sea.world, sea.rules) == 12);
    CHECK(sim::trader_candidates(sea.world, sea.rules, 12) == 4);
    CHECK(sim::trader_candidates(sea.world, sea.rules, 25) == 9);
    CHECK(sim::trader_candidates(sea.world, sea.rules, 2) == 3);
    CHECK(sim::trader_candidates(sea.world, sea.rules, 60) == 12);
    // Slots blocked in a multiplayer lobby: nobody plays them, the world is still the twelve's.
    for (std::size_t i = 5; i < players.size(); ++i) {
        players[i].status = sim::PlayerStatus::Absent;
    }
    sea.world.set_players(players);
    CHECK(sim::trader_reach_players(sea.world, sea.rules) == 12);
    CHECK(sim::trader_reach_players(sea.world, original) == 0);
    CHECK(sim::trader_candidates(sea.world, original, 12) == 12);
}

TEST_CASE("ships: on a world larger than usual for its players more free traders sail") {
    const auto world_of = [](std::uint32_t width, std::uint32_t height, std::size_t players) {
        sim::World w{width, height};
        std::vector<sim::Player> list(players);
        for (sim::Player& p : list) {
            p.role = sim::PlayerRole::Computer;
        }
        w.set_players(list);
        return w;
    };
    const sim::Rules scaled = sim::Rules::open1602();
    const sim::Rules original = sim::Rules::original();
    REQUIRE(scaled.trader_reach == sim::TraderReach::Scaled);
    // The usual world of four players (500 x 350) and a smaller one: the original's count.
    CHECK(sim::trader_count(world_of(500, 350, 4), scaled, 3) == 3);
    CHECK(sim::trader_count(world_of(300, 200, 4), scaled, 3) == 3);
    // Four times the area: four times the traders; rounded up in between.
    CHECK(sim::trader_count(world_of(1000, 700, 4), scaled, 3) == 12);
    CHECK(sim::trader_count(world_of(600, 400, 4), scaled, 2) == 3);
    CHECK(sim::trader_count(world_of(1000, 700, 4), scaled, 0) == 0);
    // The usual world of twelve players is larger: there it is the original's count again.
    const sim::WorldSettings twelve = sim::settings_for_players(12);
    CHECK(sim::trader_count(world_of(twelve.width, twelve.height, 12), scaled, 5) == 5);
    // The original's rule never scales.
    CHECK(sim::trader_count(world_of(1000, 700, 4), original, 3) == 3);
}

TEST_CASE("ships: with more than four players a trader without profit goes where no one went for longest") {
    Sea sea;
    // Nine players (slots 0 to 3 and 5 to 9), three Kontors in a row on islands of their own, none of them trading.
    std::vector<sim::Player> players = sea.world.players();
    players.resize(10);
    for (std::size_t i = 5; i < players.size(); ++i) {
        players[i].role = sim::PlayerRole::Computer;
    }
    sea.world.set_players(players);
    for (const std::uint32_t x : {15U, 55U, 95U}) {
        sim::IslandMap map(6, 10);
        for (std::int32_t y = 0; y < 10; ++y) {
            for (std::int32_t col = 0; col < 6; ++col) {
                REQUIRE(map.place(*sea.buildings.by_id(20101), col, y, 0, 0).ok());
            }
        }
        REQUIRE(map.place(*sea.buildings.by_id(20103), 0, 4, 0, 0, 0, 0).ok());
        for (std::uint32_t y = 0; y < 10; ++y) {
            for (std::uint32_t col = 0; col < 6; ++col) {
                map.set_city(col, y, 0, 0);
            }
        }
        const auto island = static_cast<std::uint16_t>(sea.world.islands().size());
        REQUIRE(sea.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), x, 20}).ok());
        sim::City city;
        city.island = island;
        city.owner = static_cast<sim::PlayerId>(island == 0 ? 0 : 4 + island);
        city.warehouse_x = 0;
        city.warehouse_y = 4;
        city.capacity = 30 * kTon;
        city.trade.resize(25);
        sea.world.add_city(city);
    }
    sim::Ship& trader = sea.add(60, 45, 29, 4);
    trader.trader = true;
    trader.trader_goods.resize(25);
    const std::uint32_t id = trader.id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    // His destinations in order: each Kontor once before any of them again.
    std::vector<std::uint16_t> chosen;
    for (std::uint32_t t = 0; t < 1'200'000 && chosen.size() < 6; t += 50) {
        sea.world.set_time_ms(sea.world.time_ms() + 50);
        fleet.tick(50);
        (void)fleet.take_events();
        const sim::Target& target = sea.world.ship(id)->target;
        if (target.kind == sim::Target::Kind::City && (chosen.empty() || chosen.back() != target.island)) {
            chosen.push_back(target.island);
        }
    }
    REQUIRE(chosen.size() == 6);
    for (std::size_t i = 3; i < chosen.size(); ++i) {
        CHECK(chosen[i] == chosen[i - 3]);
    }
    CHECK(chosen[0] != chosen[1]);
    CHECK(chosen[1] != chosen[2]);
    CHECK(chosen[0] != chosen[2]);
    // The choices are part of the savegame: a loaded fleet writes the same.
    annokit::core::ByteWriter out;
    fleet.save(out);
    const std::vector<std::uint8_t> bytes = out.take();
    sim::Fleet loaded(sea.world, sea.buildings, sea.figures, sea.rules);
    annokit::core::ByteReader in(bytes);
    REQUIRE(loaded.load(in, fleet.state_version()));
    CHECK(fleet.state_version() == 5);  // with the choices
    annokit::core::ByteWriter again;
    loaded.save(again);
    CHECK(again.take() == bytes);
}

TEST_CASE("ships: with more than four players a trader also comes to a Kontor far from all others (feedback 22)") {
    // Five Kontors close together and one far east. Each of the five sees only its three nearest
    // others, so the traders kept among them and never came to the far one.
    Sea sea;
    std::vector<sim::Player> players = sea.world.players();
    players.resize(10);
    for (std::size_t i = 5; i < players.size(); ++i) {
        players[i].role = sim::PlayerRole::Computer;
    }
    sea.world.set_players(players);
    for (const std::uint32_t x : {5U, 15U, 25U, 35U, 45U, 105U}) {
        sim::IslandMap map(6, 10);
        for (std::int32_t y = 0; y < 10; ++y) {
            for (std::int32_t col = 0; col < 6; ++col) {
                REQUIRE(map.place(*sea.buildings.by_id(20101), col, y, 0, 0).ok());
            }
        }
        REQUIRE(map.place(*sea.buildings.by_id(20103), 0, 4, 0, 0, 0, 0).ok());
        for (std::uint32_t y = 0; y < 10; ++y) {
            for (std::uint32_t col = 0; col < 6; ++col) {
                map.set_city(col, y, 0, 0);
            }
        }
        const auto island = static_cast<std::uint16_t>(sea.world.islands().size());
        REQUIRE(sea.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), x, 20}).ok());
        sim::City city;
        city.island = island;
        city.owner = static_cast<sim::PlayerId>(island < 4 ? island : island + 1);
        city.warehouse_x = 0;
        city.warehouse_y = 4;
        city.capacity = 30 * kTon;
        city.trade.resize(25);
        sea.world.add_city(city);
    }
    REQUIRE(sim::trader_candidates(sea.world, sea.rules, 6) == 3);
    sim::World::GameSettings one = sea.world.game_settings();
    one.flags |= sim::World::GameSettings::kNoTrader;  // the one trader below and no other
    sea.world.set_game_settings(one);
    sim::Ship& trader = sea.add(30, 45, 29, 4);
    trader.trader = true;
    trader.trader_goods.resize(25);
    const std::uint32_t id = trader.id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    // Within two rounds of choices (twice as many as there are Kontors) he sails to the far one.
    std::size_t choices = 0;
    bool far = false;
    sim::Target last;
    for (std::uint32_t t = 0; t < 4'000'000 && !far && choices <= 20; t += 50) {
        sea.world.set_time_ms(sea.world.time_ms() + 50);
        fleet.tick(50);
        (void)fleet.take_events();
        const sim::Target& target = sea.world.ship(id)->target;
        if (target.kind == sim::Target::Kind::City && !(target == last)) {
            ++choices;
            far = target.island == 5;
        }
        last = target;
    }
    CHECK(far);
    CHECK(choices <= 14);
}

TEST_CASE("ships: the free trader counts the way to a city's nearest Kontor (Rules::more_kontors)") {
    // Three cities in a row and a long one east of them, whose first Kontor is at its far end and a
    // further one at the near end. None trades, so he goes to the nearest first.
    for (const bool more : {false, true}) {
        Sea sea;
        sea.world.set_more_kontors(more);
        std::vector<sim::Player> players = sea.world.players();
        players.resize(10);
        for (std::size_t i = 5; i < players.size(); ++i) {
            players[i].role = sim::PlayerRole::Computer;
        }
        sea.world.set_players(players);
        for (const std::uint32_t x : {5U, 15U, 25U, 40U}) {
            const std::uint32_t width = x == 40 ? 70 : 6;
            sim::IslandMap map(width, 10);
            for (std::int32_t y = 0; y < 10; ++y) {
                for (std::int32_t col = 0; col < static_cast<std::int32_t>(width); ++col) {
                    REQUIRE(map.place(*sea.buildings.by_id(20101), col, y, 0, 0).ok());
                }
            }
            const std::uint32_t first = x == 40 ? width - 6 : 0;
            REQUIRE(map.place(*sea.buildings.by_id(20103), 0, 4, 0, 0, 0, 0).ok());
            if (first != 0) {
                REQUIRE(map.place(*sea.buildings.by_id(20103), static_cast<std::int32_t>(first), 4, 0, 0, 0, 0).ok());
            }
            for (std::uint32_t y = 0; y < 10; ++y) {
                for (std::uint32_t col = 0; col < width; ++col) {
                    map.set_city(col, y, 0, 0);
                }
            }
            const auto island = static_cast<std::uint16_t>(sea.world.islands().size());
            REQUIRE(sea.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), x, 20}).ok());
            sim::City city;
            city.island = island;
            city.owner = static_cast<sim::PlayerId>(island);
            city.warehouse_x = static_cast<std::uint16_t>(first);
            city.warehouse_y = 4;
            city.capacity = 30 * kTon;
            city.trade.resize(25);
            sea.world.add_city(city);
        }
        for (std::size_t i = 2; i < 4; ++i) {
            sea.world.player(static_cast<sim::PlayerId>(i))->role = sim::PlayerRole::Computer;
        }
        sim::Ship& trader = sea.add(38, 45, 29, 4);
        trader.trader = true;
        trader.trader_goods.resize(25);
        const std::uint32_t id = trader.id;
        sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
        (void)run(fleet, sea.world, 1000);
        const sim::Target& target = sea.world.ship(id)->target;
        REQUIRE(target.kind == sim::Target::Kind::City);
        CHECK(target.island == (more ? 3 : 2));
    }
}

TEST_CASE("ships: a shipyard moved while its pack donkey is on its way asks for another one at its new place") {
    Sea sea(true);
    REQUIRE(sea.world.island(0).map.place(*sea.buildings.by_id(20104), 3, 0, 0, 0, 0, 0).ok());
    sea.world.add_cost_building(sim::CostBuilding{sim::CostBuilding::Kind::Shipyard, 0, 3, 0, true});
    sea.world.cost_buildings()[0].fetching = true;
    sim::MoveOrder order;
    order.player = 0;
    order.island = 0;
    order.from = {3, 0};
    order.x = 3;
    order.y = 6;
    order.orient_to_road = false;
    std::vector<sim::ConstructionEvent> events;
    REQUIRE(sim::execute_move(sea.world, sea.buildings, order, false, 0, &events).moved);
    REQUIRE(sea.world.cost_buildings().size() == 1);
    CHECK(sea.world.cost_buildings()[0].y == 6);
    CHECK(sea.world.cost_buildings()[0].enabled);
    CHECK(!sea.world.cost_buildings()[0].fetching);  // the donkey brings nothing to the old place
}

TEST_CASE("ships: a shipyard builds a ship from wood and cloth and repairs one lying in reach") {
    Sea sea(true);
    sim::World::GameSettings quiet = sea.world.game_settings();
    quiet.flags |= sim::World::GameSettings::kNoTrader;  // no free trader for the single Kontor
    sea.world.set_game_settings(quiet);
    // The small shipyard on the east coast of the island (tiles 3..5, 0..2).
    sim::WorldIsland& isl = sea.world.island(0);
    REQUIRE(isl.map.place(*sea.buildings.by_id(20104), 3, 0, 0, 0, 0, 0).ok());
    sim::CostBuilding yard{sim::CostBuilding::Kind::Shipyard, 0, 3, 0, false};
    sea.world.add_cost_building(yard);
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    using Op = sim::ShipyardOrder::Op;
    // The small yard builds no big ships (S-005); the small trade ship it does.
    CHECK(!fleet.shipyard(sim::ShipyardOrder{0, 0, 3, 0, Op::Build, 1}));
    REQUIRE(fleet.shipyard(sim::ShipyardOrder{0, 0, 3, 0, Op::Build, 0}));
    CHECK(sea.world.cost_buildings()[0].enabled);  // an order switches the yard on
    CHECK(fleet.fleet_size(0) == 1);
    // The pack donkey would bring the material; here it comes straight away, as much as needed.
    std::size_t asked = 0;
    for (int second = 0; second < 140 && sea.world.ships().empty(); ++second) {
        run(fleet, sea.world, 1000);
        for (const auto& r : fleet.take_fetch_requests()) {
            ++asked;
            fleet.yard_delivery(r.island, r.x, r.y, r.ware, 6 * kTon);
        }
    }
    CHECK(asked > 0);
    REQUIRE(sea.world.ships().size() == 1);
    const sim::Ship& ship = sea.world.ships().front();
    CHECK(ship.figure == 21);
    CHECK(ship.owner == 0);
    CHECK(sea.world.cost_buildings()[0].order == sim::CostBuilding::kNoOrder);
    CHECK(!sea.world.cost_buildings()[0].enabled);  // done: switched off again
    CHECK(fleet.sea().sailable(ship.x, ship.y));
    CHECK(sea.world.ship(ship.id)->health == 50 * kTon);

    // Repair: 1.5 * Maxenergy / Rohmenge = 3 health per full cycle of 4 s.
    const std::uint32_t id = ship.id;
    sea.world.ship(id)->health = 20 * kTon;
    if (!sim::building_in_reach(sea.world, sea.buildings, 0, 3, 0, ship.x, ship.y)) {
        sea.world.ship(id)->place(47, 1);
    }
    // Not at another player's yard: it would pay with its own material.
    sea.world.ship(id)->owner = 1;
    CHECK(!fleet.shipyard(sim::ShipyardOrder{1, 0, 3, 0, Op::Repair, 0, true, id}));
    sea.world.ship(id)->owner = 0;
    REQUIRE(fleet.shipyard(sim::ShipyardOrder{0, 0, 3, 0, Op::Repair, 0, true, id}));
    std::size_t repaired = 0;
    for (int second = 0; second < 60; ++second) {
        for (const auto& e : run(fleet, sea.world, 1000)) {
            repaired += e.kind == sim::ShipEvent::Kind::ShipRepaired ? 1U : 0U;
        }
        for (const auto& r : fleet.take_fetch_requests()) {
            fleet.yard_delivery(r.island, r.x, r.y, r.ware, 6 * kTon);
        }
        if (second == 20) {
            // About five cycles: 15 more.
            CHECK(sea.world.ship(id)->health >= 32 * kTon);
            CHECK(sea.world.ship(id)->health <= 38 * kTon);
            CHECK(sea.world.ship(id)->repairing);
        }
    }
    CHECK(sea.world.ship(id)->health == 50 * kTon);
    CHECK(!sea.world.ship(id)->repairing);
    CHECK(repaired == 1);
    // Sold while it is repaired, it leaves the yard: that works on nothing of another player's.
    sea.world.ship(id)->health = 20 * kTon;
    REQUIRE(fleet.shipyard(sim::ShipyardOrder{0, 0, 3, 0, Op::Repair, 0, true, id}));
    REQUIRE(sea.world.cost_buildings()[0].repair_ship == id);
    sea.world.player(1)->money = 10000;
    sim::ShipCommand sale;
    sale.ship = id;
    sale.player = 0;
    sale.op = sim::ShipCommand::Op::OfferForSale;
    REQUIRE(fleet.command(sale));
    sale.player = 1;
    sale.op = sim::ShipCommand::Op::Buy;
    REQUIRE(fleet.command(sale));
    CHECK(sea.world.cost_buildings()[0].repair_ship == 0);
}

TEST_CASE("ships: a shipyard builds a package's ship beside the original's of its type, a savegame keeps the order") {
    Sea sea(true);
    sim::World::GameSettings quiet = sea.world.game_settings();
    quiet.flags |= sim::World::GameSettings::kNoTrader;  // no free trader for the single Kontor
    sea.world.set_game_settings(quiet);
    // A cog of a package beside the small trade ship (type 0), with more health; its wreck follows.
    assets::FigureType cog = *sea.figures.get(21);
    cog.ship.max_health = 60 * kTon;
    const std::array<assets::FigureType, 2> cog_and_wreck{cog, *sea.figures.get(21)};
    const auto number = sea.figures.add_ship(cog_and_wreck, 0);
    REQUIRE(number.ok());
    CHECK(*number == assets::kMaxFigures - 2);
    CHECK(sea.figures.ship_type_of(*number) == std::optional<std::uint8_t>{0});
    CHECK(sea.figures.ship_type_of(21) == std::optional<std::uint8_t>{0});
    CHECK(!sea.figures.ship_type_of(29).has_value());  // the free trader's: no shipyard builds it
    CHECK(sea.figures.package_ships().size() == 1);
    CHECK(!sea.figures.add_ship(cog_and_wreck, 4).ok());                      // no such type
    CHECK(!sea.figures.add_ship(std::span(cog_and_wreck).first(1), 0).ok());  // no wreck

    sim::WorldIsland& isl = sea.world.island(0);
    REQUIRE(isl.map.place(*sea.buildings.by_id(20104), 3, 0, 0, 0, 0, 0).ok());
    sea.world.add_cost_building(sim::CostBuilding{sim::CostBuilding::Kind::Shipyard, 0, 3, 0, false});
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    using Op = sim::ShipyardOrder::Op;
    // A ship of another type, or one no shipyard builds, is refused.
    CHECK(!fleet.shipyard(sim::ShipyardOrder{0, 0, 3, 0, Op::Build, 0, true, 0, 29}));
    CHECK(!fleet.shipyard(sim::ShipyardOrder{0, 0, 3, 0, Op::Build, 1, true, 0, *number}));
    REQUIRE(fleet.shipyard(sim::ShipyardOrder{0, 0, 3, 0, Op::Build, 0, true, 0, *number}));
    CHECK(sea.world.cost_buildings()[0].order_figure == *number);
    CHECK(sim::yard_ship(sea.world.cost_buildings()[0]) == *number);

    // The savegame keeps it (FLEE version 7).
    const auto bytes = sim::write_game(sea.world, sea.buildings);
    REQUIRE(bytes.ok());
    auto read = sim::read_game(*bytes, sea.buildings, nullptr, &sea.figures);
    REQUIRE(read.ok());
    REQUIRE(read->cost_buildings().size() == 1);
    CHECK(read->cost_buildings()[0].order == 0);
    CHECK(read->cost_buildings()[0].order_figure == *number);

    // Cancelled, the yard forgets it; ordered again, it launches the cog.
    REQUIRE(fleet.shipyard(sim::ShipyardOrder{0, 0, 3, 0, Op::Cancel}));
    CHECK(sea.world.cost_buildings()[0].order_figure == 0);
    CHECK(sim::yard_ship(sea.world.cost_buildings()[0]) == 0);
    REQUIRE(fleet.shipyard(sim::ShipyardOrder{0, 0, 3, 0, Op::Build, 0, true, 0, *number}));
    for (int second = 0; second < 140 && sea.world.ships().empty(); ++second) {
        run(fleet, sea.world, 1000);
        for (const auto& r : fleet.take_fetch_requests()) {
            fleet.yard_delivery(r.island, r.x, r.y, r.ware, 6 * kTon);
        }
    }
    REQUIRE(sea.world.ships().size() == 1);
    CHECK(sea.world.ships().front().figure == *number);
    CHECK(sea.world.ships().front().health == 60 * kTon);
    CHECK(sea.world.cost_buildings()[0].order == sim::CostBuilding::kNoOrder);
    CHECK(sea.world.cost_buildings()[0].order_figure == 0);
}

TEST_CASE("ships: a fire in a shipyard discards the running cycle, and the yard goes on when it is out") {
    Sea sea(true);
    sim::WorldIsland& isl = sea.world.island(0);
    REQUIRE(isl.map.place(*sea.buildings.by_id(20104), 3, 0, 0, 0, 0, 0).ok());
    sea.world.add_cost_building(sim::CostBuilding{sim::CostBuilding::Kind::Shipyard, 0, 3, 0, false});
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    REQUIRE(fleet.shipyard(sim::ShipyardOrder{0, 0, 3, 0, sim::ShipyardOrder::Op::Build, 0}));
    const sim::CostBuilding& yard = sea.world.cost_buildings()[0];
    auto deliver = [&] {
        for (const auto& r : fleet.take_fetch_requests()) {
            fleet.yard_delivery(r.island, r.x, r.y, r.ware, 6 * kTon);
        }
    };
    // Until a cycle has built something and the next one is running.
    for (int second = 0; second < 60 && (yard.progress == 0 || yard.rate == 0); ++second) {
        run(fleet, sea.world, 1000);
        deliver();
    }
    REQUIRE(yard.progress != 0);
    REQUIRE(yard.rate != 0);
    const std::uint32_t progress = yard.progress;
    const std::uint32_t wood = yard.wood;
    const std::uint32_t cloth = yard.cloth;
    sea.world.disasters().push_back(sim::Disaster{sim::Disaster::Kind::Fire, 0, 3, 0, 0, 20, 0});
    for (int second = 0; second < 30; ++second) {
        run(fleet, sea.world, 1000);
        deliver();
    }
    // Neither the running cycle nor any later one built anything or used material.
    CHECK(yard.progress == progress);
    CHECK(yard.wood == wood);
    CHECK(yard.cloth == cloth);
    CHECK(yard.rate == 0);
    // Put out: the yard goes on with its old progress and the ship comes out.
    sea.world.disasters().clear();
    for (int second = 0; second < 200 && sea.world.ships().empty(); ++second) {
        run(fleet, sea.world, 1000);
        deliver();
    }
    CHECK(sea.world.ships().size() == 1);
}

sim::ShipCommand cmd(sim::PlayerId player, std::uint32_t ship, sim::ShipCommand::Op op, std::uint8_t hold = 0xFF) {
    sim::ShipCommand c;
    c.player = player;
    c.ship = ship;
    c.op = op;
    c.hold = hold;
    return c;
}

TEST_CASE("ships: cannons go on and off board, goods overboard, a new name") {
    Sea sea;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    sim::Ship& ship = sea.add(10, 10);
    const std::uint32_t id = ship.id;
    ship.cargo[0] = sim::CargoSlot{13, 7 * kTon + 5, 100};  // 7 t of cannons and a bit
    ship.cargo[1] = sim::CargoSlot{kWood, 20 * kTon, 0};
    using Op = sim::ShipCommand::Op;
    // Six cannons at most (Maxkanon 6); each takes a ton from the hold.
    for (int i = 0; i < 6; ++i) {
        CHECK(fleet.command(cmd(0, id, Op::MountCannon)));
    }
    CHECK(!fleet.command(cmd(0, id, Op::MountCannon)));
    CHECK(sea.world.ship(id)->cannons == 6);
    CHECK(sea.world.ship(id)->cargo[0].amount == kTon + 5);
    // Not someone else's ship.
    CHECK(!fleet.command(cmd(1, id, Op::UnmountCannon)));
    CHECK(fleet.command(cmd(0, id, Op::UnmountCannon)));
    CHECK(sea.world.ship(id)->cannons == 5);
    CHECK(sea.world.ship(id)->cargo[0].amount == 2 * kTon + 5);
    // Overboard: one hold, then everything.
    CHECK(fleet.command(cmd(0, id, Op::Dump, 1)));
    CHECK(sea.world.ship(id)->cargo[1].ware == 0);
    CHECK(fleet.command(cmd(0, id, Op::Dump)));
    CHECK(sea.world.ship(id)->cargo[0].ware == 0);
    CHECK(!fleet.command(cmd(0, id, Op::Dump)));  // nothing left
    // Without cannons in a hold none can be mounted; taking one off needs a free hold.
    CHECK(!fleet.command(cmd(0, id, Op::MountCannon)));
    for (auto& slot : sea.world.ship(id)->cargo) {
        slot = sim::CargoSlot{kWood, kTon, 0};
    }
    CHECK(!fleet.command(cmd(0, id, Op::UnmountCannon)));
    sim::ShipCommand rename = cmd(0, id, Op::Rename);
    rename.name = "Seeadler";
    CHECK(fleet.command(rename));
    CHECK(sea.world.ship(id)->name == "Seeadler");
    rename.name.clear();
    CHECK(!fleet.command(rename));
}

TEST_CASE("ships: Shift fills every free cannon place at once, as far as the cannons on board go") {
    Sea sea;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    sim::Ship& ship = sea.add(10, 10);
    const std::uint32_t id = ship.id;
    using Op = sim::ShipCommand::Op;
    sim::ShipCommand all = cmd(0, id, Op::MountCannon);
    all.count = sim::ShipCommand::kAllCannons;
    // 2 t and a bit in one hold, 1 t in another: three cannons, the bit stays.
    ship.cargo[0] = sim::CargoSlot{13, 2 * kTon + 5, 100};
    ship.cargo[1] = sim::CargoSlot{kWood, 20 * kTon, 0};
    ship.cargo[2] = sim::CargoSlot{13, kTon, 100};
    CHECK(fleet.command(all));
    CHECK(sea.world.ship(id)->cannons == 3);
    CHECK(sea.world.ship(id)->cargo[0].amount == 5);
    CHECK(sea.world.ship(id)->cargo[1].amount == 20 * kTon);
    CHECK(sea.world.ship(id)->cargo[2].ware == 0);
    CHECK(!fleet.command(all));  // no whole ton left
    // More cannons than places: the ship is full at Maxkanon 6, the rest stays in the hold.
    sea.world.ship(id)->cargo[0] = sim::CargoSlot{13, 10 * kTon, 100};
    CHECK(fleet.command(all));
    CHECK(sea.world.ship(id)->cannons == 6);
    CHECK(sea.world.ship(id)->cargo[0].amount == 7 * kTon);
    CHECK(!fleet.command(all));
    // A count of two mounts two; not on someone else's ship.
    CHECK(fleet.command(cmd(0, id, Op::UnmountCannon)));
    CHECK(fleet.command(cmd(0, id, Op::UnmountCannon)));
    CHECK(fleet.command(cmd(0, id, Op::UnmountCannon)));
    sim::ShipCommand two = cmd(0, id, Op::MountCannon);
    two.count = 2;
    CHECK(fleet.command(two));
    CHECK(sea.world.ship(id)->cannons == 5);
    all.player = 1;
    CHECK(!fleet.command(all));
    CHECK(sea.world.ship(id)->cannons == 5);
}

TEST_CASE("ships: Shift takes every mounted cannon off, as far as the holds have room") {
    Sea sea;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    sim::Ship& ship = sea.add(10, 10);
    const std::uint32_t id = ship.id;
    using Op = sim::ShipCommand::Op;
    sim::ShipCommand all = cmd(0, id, Op::UnmountCannon);
    all.count = sim::ShipCommand::kAllCannons;
    // Cannons in a hold are topped up first, then an empty hold takes the rest.
    ship.cannons = 6;
    ship.cargo[0] = sim::CargoSlot{kWood, 20 * kTon, 0};
    ship.cargo[1] = sim::CargoSlot{13, sim::kHoldCapacity - 2 * kTon, 100};
    CHECK(fleet.command(all));
    CHECK(sea.world.ship(id)->cannons == 0);
    CHECK(sea.world.ship(id)->cargo[1].amount == sim::kHoldCapacity);
    CHECK(sea.world.ship(id)->cargo[2].ware == 13);
    CHECK(sea.world.ship(id)->cargo[2].amount == 4 * kTon);
    CHECK(!fleet.command(all));  // nothing left to take off
    // Not someone else's ship.
    sea.world.ship(id)->cannons = 3;
    all.player = 1;
    CHECK(!fleet.command(all));
    CHECK(sea.world.ship(id)->cannons == 3);
    all.player = 0;
    // Holds full of other goods but one ton of room for cannons: one comes off, two stay.
    for (auto& slot : sea.world.ship(id)->cargo) {
        slot = sim::CargoSlot{kWood, kTon, 0};
    }
    sea.world.ship(id)->cargo[0] = sim::CargoSlot{13, sim::kHoldCapacity - kTon, 100};
    CHECK(fleet.command(all));
    CHECK(sea.world.ship(id)->cannons == 2);
    CHECK(sea.world.ship(id)->cargo[0].amount == sim::kHoldCapacity);
    CHECK(!fleet.command(all));
    CHECK(sea.world.ship(id)->cannons == 2);
    // A count of one takes one, as the button without Shift.
    sea.world.ship(id)->cargo[1] = sim::CargoSlot{};
    CHECK(fleet.command(cmd(0, id, Op::UnmountCannon)));
    CHECK(sea.world.ship(id)->cannons == 1);
}

TEST_CASE("ships: a ship offered for sale changes hands for its price") {
    Sea sea;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    sim::Ship& ship = sea.add(10, 10);
    const std::uint32_t id = ship.id;
    using Op = sim::ShipCommand::Op;
    // Not for sale yet; then at three quarters of its price (Preis 1000).
    CHECK(!fleet.command(cmd(1, id, Op::Buy)));
    sim::ShipCommand offer = cmd(0, id, Op::OfferForSale);
    offer.factor = 96;
    CHECK(fleet.command(offer));
    CHECK(fleet.sale_price(*sea.world.ship(id)) == 750);
    // Too poor to buy it.
    sea.world.player(1)->money = 700;
    CHECK(!fleet.command(cmd(1, id, Op::Buy)));
    sea.world.player(1)->money = 10000;
    // Not with soldiers on board.
    sea.world.ship(id)->cargo[0] = sim::CargoSlot{25, kTon, 0};
    CHECK(!fleet.command(cmd(1, id, Op::Buy)));
    sea.world.ship(id)->cargo[0] = sim::CargoSlot{};
    // The owner cannot buy his own ship; another player can.
    CHECK(!fleet.command(cmd(0, id, Op::Buy)));
    const std::int32_t seller = sea.world.player(0)->money;
    CHECK(fleet.command(cmd(1, id, Op::Buy)));
    CHECK(sea.world.ship(id)->owner == 1);
    CHECK(!sea.world.ship(id)->for_sale);
    CHECK(sea.world.player(1)->money == 10000 - 750);
    CHECK(sea.world.player(0)->money == seller + 750);
    const auto events = fleet.take_events();
    CHECK(std::any_of(events.begin(), events.end(),
                      [](const sim::ShipEvent& e) { return e.kind == sim::ShipEvent::Kind::Sold && e.money == 750; }));
    // Withdrawing an offer.
    CHECK(fleet.command(cmd(1, id, Op::OfferForSale)));
    CHECK(fleet.command(cmd(1, id, Op::WithdrawSale)));
    CHECK(!fleet.command(cmd(0, id, Op::Buy)));
}

TEST_CASE("ships: a ship of the pirates for sale (a map's) is bought at peace with them only") {
    Sea sea;
    std::vector<sim::Player> players = sea.world.players();
    players.resize(7);
    sim::make_neutral(players[5], sim::faction::kPirates);
    sim::make_neutral(players[6], sim::faction::kNatives);
    sea.world.set_players(players);
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    using Op = sim::ShipCommand::Op;
    sim::Ship& ship = sea.add(10, 10, 29, 5);
    const std::uint32_t id = ship.id;
    ship.for_sale = true;
    // A ship that no shipyard builds and that has no price is worth the dearest of theirs.
    CHECK(sea.figures.ship_value(29) == 1000);
    CHECK(fleet.sale_price(ship) == 1000);
    // At war with the pirates (as every game starts): no sale.
    REQUIRE(sea.world.diplomacy().hostile(0, 5));
    CHECK(!fleet.command(cmd(0, id, Op::Buy)));
    sea.world.diplomacy().relation(0, 5).peace = sim::Treaty::Signed;
    CHECK(fleet.command(cmd(0, id, Op::Buy)));
    CHECK(sea.world.ship(id)->owner == 0);
    CHECK(sea.world.player(5)->money == 1000);
    // The natives' ship goes the same way; they are at peace from the start.
    sim::Ship& canoe = sea.add(12, 10, 21, 6);
    canoe.for_sale = true;
    const std::uint32_t canoe_id = canoe.id;
    REQUIRE(!sea.world.diplomacy().hostile(1, 6));
    CHECK(fleet.command(cmd(1, canoe_id, Op::Buy)));
    CHECK(sea.world.ship(canoe_id)->owner == 1);
}

TEST_CASE("ships: an offer for sale is announced once, price changes stay quiet") {
    Sea sea;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    const std::uint32_t id = sea.add(10, 10).id;
    using Op = sim::ShipCommand::Op;
    const auto offers = [&fleet] {
        const auto events = fleet.take_events();
        return std::count_if(events.begin(), events.end(),
                             [](const sim::ShipEvent& e) { return e.kind == sim::ShipEvent::Kind::OfferedForSale; });
    };
    sim::ShipCommand offer = cmd(0, id, Op::OfferForSale);
    CHECK(fleet.command(offer));
    CHECK(offers() == 1);
    // Dragging the price slider: many price changes, no new announcement.
    for (std::uint16_t factor = 64; factor <= 256; factor += 8) {
        offer.factor = factor;
        CHECK(fleet.command(offer));
    }
    CHECK(offers() == 0);
    CHECK(sea.world.ship(id)->sale_factor == 256);
    // Withdrawn and offered again: a new offer, announced again.
    CHECK(fleet.command(cmd(0, id, Op::WithdrawSale)));
    CHECK(fleet.command(offer));
    CHECK(offers() == 1);
}

TEST_CASE("ships: white flag, scuttling and patrols") {
    Sea sea;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    const std::uint32_t id = sea.add(10, 10).id;
    using Op = sim::ShipCommand::Op;
    // The white flag stops the ship and holds it; only the owner raises it.
    CHECK(fleet.order(sim::ShipOrder{0, id, sim::Target::position(30, 10)}));
    CHECK(!fleet.command(cmd(1, id, Op::WhiteFlag)));
    CHECK(fleet.command(cmd(0, id, Op::WhiteFlag)));
    CHECK(sea.world.ship(id)->held);
    CHECK(sea.world.ship(id)->target.empty());
    CHECK(count(fleet.take_events(), sim::ShipEvent::Kind::WhiteFlag) == 1);
    sim::ShipCommand lower = cmd(0, id, Op::WhiteFlag);
    lower.on = false;
    CHECK(fleet.command(lower));
    CHECK(!sea.world.ship(id)->held);
    // A patrol: from here to the point and back, the route on.
    sim::ShipCommand patrol = cmd(0, id, Op::Patrol);
    patrol.x = 20;
    patrol.y = 10;
    CHECK(fleet.command(patrol));
    const sim::Ship& s = *sea.world.ship(id);
    CHECK(s.route.patrol());
    CHECK(s.route.stops[0].target == sim::Target::position(10, 10));
    CHECK(s.route.stops[1].target == sim::Target::position(20, 10));
    run(fleet, sea.world, 20000);
    CHECK(sea.world.ship(id)->x > 10);
    // The white flag stops a ship on a route but keeps the route; striking it sails on (#923).
    CHECK(fleet.command(cmd(0, id, Op::WhiteFlag)));
    CHECK(s.held);
    CHECK(s.route.active);
    run(fleet, sea.world, 2000);  // the running run ends
    const std::int32_t stopped_x = s.x;
    run(fleet, sea.world, 20000);
    CHECK(s.x == stopped_x);
    CHECK(fleet.command(lower));
    CHECK(!s.held);
    CHECK(s.route.active);
    CHECK(!s.target.empty());
    run(fleet, sea.world, 20000);
    CHECK(s.x != stopped_x);
    patrol.x = 60000;  // outside the world
    CHECK(!fleet.command(patrol));
    // Scuttled: it sinks and is gone after the sinking time.
    CHECK(!fleet.command(cmd(1, id, Op::Scuttle)));
    CHECK(fleet.command(cmd(0, id, Op::Scuttle)));
    CHECK(sea.world.ship(id)->sinking);
    CHECK(!sea.world.ship(id)->route.active);
    run(fleet, sea.world, 20000);
    CHECK(sea.world.ship(id) == nullptr);
}

TEST_CASE("ships: a Kontor trades in no more wares than its Maxware allows") {
    Sea sea(true);
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    // The test Kontor has no Maxware: no limit.
    for (std::uint8_t w = 2; w <= 10; ++w) {
        CHECK(fleet.set_trade(sim::TradeSetting{0, 0, 0, w, sim::TradeSetting::Mode::Sell, {}, {}}));
    }
    // A Kontor I (3 to sell, 4 to buy).
    assets::BuildingType kontor = *sea.buildings.by_id(20103);
    kontor.max_wares = 3;
    kontor.max_wares2 = 4;
    sim::City& city = *sea.world.city(0, 0);
    CHECK(sim::trim_trade_settings(city, kontor));  // nine wares on sale: all off
    CHECK(std::none_of(city.trade.begin(), city.trade.end(), [](const sim::City::Trade& t) { return t.sell; }));
    for (std::uint8_t w = 2; w <= 4; ++w) {
        city.trade[w].sell = true;
    }
    CHECK(!sim::trim_trade_settings(city, kontor));  // three are allowed
    CHECK(city.trade[2].sell);
}

TEST_CASE("ships: queued orders are sailed one after another; any other order clears them") {
    Sea sea;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    const std::uint32_t id = sea.add(10, 10).id;
    CHECK(fleet.order(sim::ShipOrder{0, id, sim::Target::position(16, 10)}));
    sim::ShipOrder next{0, id, sim::Target::position(16, 16)};
    next.queue = true;
    CHECK(fleet.order(next));
    next.target = sim::Target::position(10, 16);
    CHECK(fleet.order(next));
    CHECK(sea.world.ship(id)->queue.size() == 2);
    run(fleet, sea.world, 60000);
    const sim::Ship& s = *sea.world.ship(id);
    CHECK(s.queue.empty());
    CHECK(s.x == 10);
    CHECK(s.y == 16);
    // A queued order to an idle ship is taken at once; a plain one clears the queue.
    CHECK(fleet.order(next));
    CHECK(sea.world.ship(id)->queue.empty());
    next.target = sim::Target::position(20, 20);
    CHECK(fleet.order(next));
    CHECK(sea.world.ship(id)->queue.size() == 1);
    CHECK(fleet.order(sim::ShipOrder{0, id, sim::Target::position(12, 12)}));
    CHECK(sea.world.ship(id)->queue.empty());
}

TEST_CASE("ships: at most a fixed number of course searches per tick, the others follow in order (TB-1)") {
    Sea sea;
    std::vector<std::uint32_t> ids;
    for (std::uint32_t i = 0; i < 20; ++i) {
        ids.push_back(sea.add(10, 5 + 2 * i).id);
    }
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    for (std::size_t i = 0; i < ids.size(); ++i) {
        REQUIRE(
            fleet.order(sim::ShipOrder{0, ids[i], sim::Target::position(100, 5 + 2 * static_cast<std::uint32_t>(i))}));
    }
    const auto planned = [&] {
        std::size_t n = 0;
        for (const std::uint32_t id : ids) {
            n += sea.world.ship(id)->motion.path.empty() ? 0U : 1U;
        }
        return n;
    };
    run(fleet, sea.world, 50);
    CHECK(planned() == sim::Fleet::kPlansPerTick);
    // The first ships of the list got their courses.
    for (std::size_t i = 0; i < sim::Fleet::kPlansPerTick; ++i) {
        CHECK(!sea.world.ship(ids[i])->motion.path.empty());
    }
    run(fleet, sea.world, 50);
    CHECK(planned() == 2 * sim::Fleet::kPlansPerTick);
    run(fleet, sea.world, 50);
    CHECK(planned() == ids.size());
    // All arrive.
    const auto events = run(fleet, sea.world, 60000);
    CHECK(count(events, sim::ShipEvent::Kind::Arrived) == ids.size());
}

TEST_CASE("ships: a Kontor can be founded only from within an island's rectangle, at land no city claims") {
    // An island of 24 x 12 tiles at (40, 20): two tiles of sea round land.
    Sea sea;
    sim::IslandMap map(24, 12);
    for (std::int32_t y = 0; y < 12; ++y) {
        for (std::int32_t x = 0; x < 24; ++x) {
            const bool land = x >= 2 && x < 22 && y >= 2 && y < 10;
            REQUIRE(map.place(*sea.buildings.by_id(land ? 20101 : 20102), x, y, 0, 0).ok());
        }
    }
    REQUIRE(map.place(*sea.buildings.by_id(20103), 2, 4, 0, 0, 0, 0).ok());  // a Kontor on the west coast
    REQUIRE(sea.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 40, 20}).ok());

    // Outside the rectangle nothing is offered, though land lies three tiles away.
    CHECK(!sim::kontor_site_near(sea.world, sea.buildings, 39, 25));
    // Inside it, the west coast is the Kontor's land (radius 8 at least): nothing either.
    CHECK(!sim::kontor_site_near(sea.world, sea.buildings, 40, 25));
    // The east coast is free; the search stops at its first land tile.
    const auto site = sim::kontor_site_near(sea.world, sea.buildings, 63, 25);
    REQUIRE(site);
    CHECK(site->island == 0);
    CHECK(site->x == 21);
    CHECK(site->y == 5);
}

TEST_CASE("ships: original settings for the shipyard: warships at the small yard (S-005), repair at sea (S-013)") {
    for (const bool original : {false, true}) {
        Sea sea(true);
        sim::OriginalBugs bugs;
        bugs.small_yard_warships = original;
        bugs.remote_repair = original;
        sea.world.set_original_bugs(bugs);
        sim::WorldIsland& isl = sea.world.island(0);
        REQUIRE(isl.map.place(*sea.buildings.by_id(20104), 3, 0, 0, 0, 0, 0).ok());
        sea.world.add_cost_building(sim::CostBuilding{sim::CostBuilding::Kind::Shipyard, 0, 3, 0, false});
        sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
        using Op = sim::ShipyardOrder::Op;
        CHECK(fleet.shipyard(sim::ShipyardOrder{0, 0, 3, 0, Op::Build, 1}) == original);

        // A ship whose repair began at the yard and which then sails off.
        sea.world.cost_buildings()[0].order = sim::CostBuilding::kNoOrder;
        std::int32_t near_x = 0;
        std::int32_t near_y = 0;
        for (std::int32_t y = 0; y < 60 && near_x == 0; ++y) {
            for (std::int32_t x = 1; x < 60 && near_x == 0; ++x) {
                if (fleet.sea().sailable(x, y) && sim::building_in_reach(sea.world, sea.buildings, 0, 3, 0, x, y)) {
                    near_x = x;
                    near_y = y;
                }
            }
        }
        REQUIRE(near_x != 0);
        sim::Ship& ship = sea.add(static_cast<std::uint32_t>(near_x), static_cast<std::uint32_t>(near_y));
        const std::uint32_t id = ship.id;
        ship.health = 20 * kTon;
        REQUIRE(fleet.shipyard(sim::ShipyardOrder{0, 0, 3, 0, Op::Repair, 0, true, id}));
        sea.world.ship(id)->place(38, 25);
        REQUIRE(!sim::building_in_reach(sea.world, sea.buildings, 0, 3, 0, 38, 25));
        for (int second = 0; second < 30; ++second) {
            run(fleet, sea.world, 1000);
            for (const auto& r : fleet.take_fetch_requests()) {
                fleet.yard_delivery(r.island, r.x, r.y, r.ware, 6 * kTon);
            }
        }
        if (original) {
            CHECK(sea.world.ship(id)->health > 20 * kTon);
        } else {
            CHECK(sea.world.ship(id)->health == 20 * kTon);
            CHECK(!sea.world.ship(id)->repairing);
        }
    }
}

TEST_CASE("ships: with S-012 brought back the Kontor's window trades with a ship that has sailed away") {
    for (const bool original : {false, true}) {
        Sea sea(true);
        sim::OriginalBugs bugs;
        bugs.remote_trade = original;
        sea.world.set_original_bugs(bugs);
        sim::Ship& ship = sea.add(33, 25);
        const std::uint32_t id = ship.id;
        sim::City& city = *sea.world.city(0, 0);
        city.goods[kWood] = 20 * kTon;
        sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
        REQUIRE(!sim::building_in_reach(sea.world, sea.buildings, 0, 0, 4, 33, 25));
        sim::CargoTransfer load{0, id, kWood, true, 10 * kTon};
        load.kontor_island = 0;
        load.kontor_city = 0;
        CHECK(fleet.transfer(load) == (original ? 10U * kTon : 0U));
        // Without the Kontor's window behind it nothing changes.
        CHECK(fleet.transfer(sim::CargoTransfer{0, id, kWood, true, 10 * kTon}) == 0);
    }
}

TEST_CASE("ships: the goods exchange starts at the fullest hold, an empty ship at the first") {
    Sea sea;
    sim::Ship& ship = sea.add(30, 25);
    ship.cargo.resize(8);  // as the original keeps them; the type's holds come first
    const std::size_t holds = sim::usable_holds(ship, sea.figures);
    REQUIRE(holds >= 3);
    CHECK(sim::fullest_hold(ship, sea.figures) == 0);
    ship.cargo[1] = sim::CargoSlot{kWood, 5 * kTon, 0};
    CHECK(sim::fullest_hold(ship, sea.figures) == 1);
    ship.cargo[2] = sim::CargoSlot{kTools, 7 * kTon, 0};
    CHECK(sim::fullest_hold(ship, sea.figures) == 2);
    // Equally full holds: the last of them, as in the original.
    ship.cargo[0] = sim::CargoSlot{kWood, 7 * kTon, 0};
    CHECK(sim::fullest_hold(ship, sea.figures) == 2);
    // Holds beyond the type's are not looked at, nor amounts without a ware.
    ship.cargo[holds] = sim::CargoSlot{kWood, 50 * kTon, 0};
    ship.cargo[1] = sim::CargoSlot{0, 60 * kTon, 0};
    CHECK(sim::fullest_hold(ship, sea.figures) == 2);
}

TEST_CASE("military upkeep: humans and the improved computers pay it, the original's computers do not") {
    Sea sea;
    const auto& players = sea.world.players();
    CHECK(sim::pays_upkeep(sea.world, players[0]));   // human
    CHECK(sim::pays_upkeep(sea.world, players[1]));   // improved computer
    CHECK(!sim::pays_upkeep(sea.world, players[4]));  // the free trader
    sim::OriginalBugs bugs = sea.world.original_bugs();
    bugs.classic_ai = true;
    sea.world.set_original_bugs(bugs);
    CHECK(sim::pays_upkeep(sea.world, players[0]));
    CHECK(!sim::pays_upkeep(sea.world, players[1]));  // as in the original
}

TEST_CASE("ships: on a map whose edge is land but for a bay the trader comes in through the bay") {
    Sea sea;
    // Land over the whole map (a continent running off it) but a bay of 3 x 4 tiles at the top.
    sim::IslandMap map(120, 60);
    for (std::int32_t y = 0; y < 60; ++y) {
        for (std::int32_t x = 0; x < 120; ++x) {
            const bool bay = x >= 70 && x <= 72 && y <= 3;
            REQUIRE(map.place(*sea.buildings.by_id(bay ? 20102 : 20101), x, y, 0, 0).ok());
        }
    }
    REQUIRE(sea.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 0, 0}).ok());
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    const auto edge = fleet.sailable_edge();
    REQUIRE(edge.size() == 3);
    for (int i = 0; i < 5; ++i) {
        const auto at = fleet.edge_water();
        REQUIRE(at.has_value());
        CHECK(at->second == 0);
        CHECK(at->first >= 70);
        CHECK(at->first <= 72);
    }
}

TEST_CASE("ships: a ship arriving at a Kontor does not stop on a tile another ship lies on") {
    Sea sea(true);
    // The Kontor's water crowded with ships, all out of sight when the course is planned.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> lying;
    for (std::uint32_t y = 19; y <= 30; y += 2) {
        for (std::uint32_t x = 35; x <= 39; x += 2) {
            lying.emplace_back(x, y);
        }
    }
    for (const auto& [x, y] : lying) {
        sea.add(x, y);
    }
    const std::uint32_t coming = sea.add(5, 25).id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    REQUIRE(fleet.order(sim::ShipOrder{0, coming, sim::Target::city_of(0, 0)}));
    run(fleet, sea.world, 60000);
    const sim::Ship* s = sea.world.ship(coming);
    for (const auto& [x, y] : lying) {
        CHECK(!(s->x == x && s->y == y));
    }
}

TEST_CASE("ships: a ship sent onto the tile of another one does not stop on top of it") {
    Sea sea;
    sea.add(60, 30);
    const std::uint32_t coming = sea.add(10, 30).id;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    REQUIRE(fleet.order(sim::ShipOrder{0, coming, sim::Target::position(60, 30)}));
    run(fleet, sea.world, 60000);
    const sim::Ship* s = sea.world.ship(coming);
    CHECK(!(s->x == 60 && s->y == 30));
}

TEST_CASE("ships: a foreign Kontor takes only what its owner can pay; the sell arrow shows it") {
    Sea sea(true);
    sim::City& city = *sea.world.city(0, 0);
    city.owner = 1;  // the computer's Kontor
    sea.world.diplomacy().relation(0, 1).trade = sim::Treaty::Signed;
    sea.world.diplomacy().relation(1, 0).trade = sim::Treaty::Signed;
    sim::Fleet fleet(sea.world, sea.buildings, sea.figures, sea.rules);
    REQUIRE(
        fleet.set_trade(sim::TradeSetting{1, 0, 0, kWood, sim::TradeSetting::Mode::Buy, std::uint16_t{20}, 10 * kTon}));
    sim::Ship& ship = sea.add(38, 25);
    const std::uint32_t id = ship.id;
    ship.cargo[0] = sim::CargoSlot{kWood, 10 * kTon, 0};
    sim::Player& computer = *sea.world.player(1);

    computer.money = 19;  // not even 1 t at 20 gold
    CHECK(sim::kontor_buys(sea.world, city, kWood) == 0);
    CHECK(fleet.transfer(sim::CargoTransfer{0, id, kWood, false, 10 * kTon}) == 0);
    computer.money = -500;
    CHECK(sim::kontor_buys(sea.world, city, kWood) == 0);

    computer.money = 70;  // 3 t
    CHECK(sim::kontor_buys(sea.world, city, kWood) == 3 * kTon);
    CHECK(fleet.transfer(sim::CargoTransfer{0, id, kWood, false, 10 * kTon}) == 3 * kTon);
    CHECK(computer.money == 10);

    computer.money = 10000;  // then the limit counts
    CHECK(sim::kontor_buys(sea.world, city, kWood) == 7 * kTon);
}
