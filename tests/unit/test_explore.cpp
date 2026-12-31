// SPDX-License-Identifier: GPL-3.0-or-later
// "Insel erkunden".

#include <algorithm>
#include <memory>

#include "../test_framework.hpp"

#include "annokit/core/byte_reader.hpp"
#include "annokit/core/byte_writer.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/sim/ships.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/world.hpp"

using namespace o1602;

namespace {

constexpr std::uint16_t kTrade = 21;  // HANDEL1

assets::BuildingTable make_buildings() {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n"
        "EndObj\n"
        "Objekt: HAUS\n"
        "  @Nummer: 1\n  Id: 20102\n  Kind: 19\n  Gfx: 5\n  Size: 1, 1\n"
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
        "  Nummer: 21\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 4\n  Speed: 500\n  Drehtime: 0.13\n"
        "  Maxenergy: 50\n"
        "EndObj\n",
        types);
    auto table = assets::FigureTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// Open sea with an island of 10 x 8 land tiles at (40, 20) inside a rectangle of 14 x 12 (the
/// outer ring is water, as at a real coast). Two iron deposits and three gold veins.
struct Coast {
    assets::BuildingTable buildings = make_buildings();
    assets::FigureTable figures = make_figures();
    sim::World world{100, 60};
    sim::Rules rules = sim::Rules::open1602();
    std::unique_ptr<sim::Fleet> fleet;
    std::vector<sim::ShipEvent> events;

    Coast() {
        std::vector<sim::Player> players(2);
        players[0].role = sim::PlayerRole::Human;
        players[1].role = sim::PlayerRole::Computer;
        world.set_players(players);
        sim::IslandMap map(14, 12);
        for (std::int32_t y = 2; y < 10; ++y) {
            for (std::int32_t x = 2; x < 12; ++x) {
                REQUIRE(map.place(*buildings.by_id(20101), x, y, 0, 0, 1, 0).ok());
            }
        }
        sim::WorldIsland island{assets::IslandHeader{}, std::move(map), 40, 20};
        auto deposit = [](std::uint8_t ware, std::uint8_t x, std::uint8_t y) {
            assets::IslandHeader::Deposit d;
            d.ware = ware;
            d.x = x;
            d.y = y;
            d.amount = 1000;
            return d;
        };
        island.header.deposits = {deposit(2, 3, 3), deposit(3, 5, 3), deposit(2, 7, 3), deposit(3, 9, 3),
                                  deposit(3, 3, 7)};
        REQUIRE(world.add_island(std::move(island)).ok());
        fleet = std::make_unique<sim::Fleet>(world, buildings, figures, rules);
    }

    std::uint32_t add(std::uint32_t x, std::uint32_t y, sim::PlayerId owner = 0) {
        sim::Ship s = sim::make_ship("Ship", x, y, kTrade, owner);
        s.cargo.resize(4);
        world.add_ship(s);
        return world.ships().back().id;
    }

    void run(std::uint32_t ms) {
        for (std::uint32_t t = 0; t < ms; t += 50) {
            world.set_time_ms(world.time_ms() + 50);
            fleet->tick(50);
            for (const auto& e : fleet->take_events()) {
                events.push_back(e);
            }
        }
    }

    [[nodiscard]] std::size_t count(sim::ShipEvent::Kind kind) const {
        return static_cast<std::size_t>(
            std::count_if(events.begin(), events.end(), [&](const auto& e) { return e.kind == kind; }));
    }
    [[nodiscard]] std::size_t found(std::uint8_t ware) const {
        return static_cast<std::size_t>(std::count_if(events.begin(), events.end(), [&](const auto& e) {
            return e.kind == sim::ShipEvent::Kind::DepositFound && e.ware == ware;
        }));
    }
};

}  // namespace

TEST_CASE("explore: crops after 3 s, an ore deposit at 7.5 s and 10.5 s, the gold veins at 15 s") {
    Coast c;
    const std::uint32_t id = c.add(41, 21);  // in the water ring, inside the island's rectangle
    const sim::Ship& ship = *c.world.ship(id);
    CHECK(c.fleet->explore_state(ship, 0) == sim::ExploreState::Possible);
    CHECK(c.fleet->explore_state(ship, 1) == sim::ExploreState::NotAllowed);
    CHECK(!c.fleet->explore(sim::ExploreOrder{1, id}));
    REQUIRE(c.fleet->explore(sim::ExploreOrder{0, id}));
    CHECK(c.fleet->explore_state(ship, 0) == sim::ExploreState::Running);
    CHECK(!c.fleet->explore(sim::ExploreOrder{0, id}));  // U-012: no second timer
    c.run(2'950);
    CHECK(c.count(sim::ShipEvent::Kind::CropsExplored) == 0);
    c.run(100);
    REQUIRE(c.count(sim::ShipEvent::Kind::CropsExplored) == 1);
    CHECK(c.world.islands()[0].explored_by(0));
    CHECK(!c.world.islands()[0].explored_by(1));
    c.run(4'500);  // 7.5 s
    CHECK(c.found(2) == 1);
    c.run(3'000);  // 10.5 s
    CHECK(c.found(2) == 2);
    CHECK(c.found(3) == 0);
    c.run(4'500);  // 15 s: every gold vein in one go, the third too
    CHECK(c.found(3) == 3);
    CHECK(c.count(sim::ShipEvent::Kind::ExploreFinished) == 0);
    c.run(1'500);  // 16.5 s
    CHECK(c.count(sim::ShipEvent::Kind::ExploreFinished) == 1);
    CHECK(ship.explore_steps == 0);
    const auto& deposits = c.world.islands()[0].header.deposits;
    for (const auto& d : deposits) {
        CHECK(sim::deposit_known(d, 0));
    }
    CHECK(c.fleet->explore_state(ship, 0) == sim::ExploreState::Done);
}

TEST_CASE("explore: between two islands whose rectangles overlap, the one with the nearer land") {
    Coast c;
    // The second island's land ends at x 39; the first one's starts at 42. Its two columns of
    // water at the right lie in the first one's rectangle.
    sim::IslandMap map(14, 12);
    for (std::int32_t y = 0; y < 12; ++y) {
        for (std::int32_t x = 0; x < 14; ++x) {
            const bool land = x >= 2 && x < 12 && y >= 2 && y < 10;
            REQUIRE(map.place(*c.buildings.by_id(land ? 20101 : 20102), x, y, 0, 0, 1, 0).ok());
        }
    }
    REQUIRE(c.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 28, 20}, &c.buildings).ok());
    const std::uint32_t id = c.add(40, 25);
    const sim::Ship& ship = *c.world.ship(id);
    CHECK(c.fleet->island_at_ship(ship) == 1);
    c.world.ships().back().place(41, 25);  // land at 42 on the first island, 39 on the second
    CHECK(c.fleet->island_at_ship(*c.world.ship(id)) == 0);
}

TEST_CASE("explore: a ship between two islands whose rectangles overlap discovers the one with the nearer land") {
    Coast c;
    // As above: the second island's land ends at x 39, the first one's starts at 42.
    sim::IslandMap map(14, 12);
    for (std::int32_t y = 0; y < 12; ++y) {
        for (std::int32_t x = 0; x < 14; ++x) {
            const bool land = x >= 2 && x < 12 && y >= 2 && y < 10;
            REQUIRE(map.place(*c.buildings.by_id(land ? 20101 : 20102), x, y, 0, 0, 1, 0).ok());
        }
    }
    REQUIRE(c.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 28, 20}, &c.buildings).ok());
    const std::uint32_t id = c.add(40, 25);  // land at 39 on the second island, 42 on the first
    c.run(50);
    CHECK(c.world.ship(id)->near_island == 1);
    CHECK(c.world.islands()[1].discovered_by(0));
    CHECK(!c.world.islands()[0].discovered_by(0));
    CHECK(c.count(sim::ShipEvent::Kind::IslandDiscovered) == 1);
}

TEST_CASE("explore: with an unexplored map an island is discovered, and can be explored, once a ship sees its land") {
    for (const auto mode :
         {sim::MapVisibility::All, sim::MapVisibility::Explored, sim::MapVisibility::Fog, sim::MapVisibility::MapFog}) {
        const bool by_sight = mode == sim::MapVisibility::Explored || mode == sim::MapVisibility::Fog;
        Coast c;
        c.rules.map_visibility = mode;
        std::vector<sim::Player> players = c.world.players();
        sim::make_neutral(players.emplace_back(), sim::faction::kNatives);
        c.world.set_players(players);
        // A second island at (0, 20): a rectangle of 40 x 30 with land only at its far corner, and a village there.
        sim::IslandMap map(40, 30);
        for (std::int32_t y = 0; y < 30; ++y) {
            for (std::int32_t x = 0; x < 40; ++x) {
                REQUIRE(map.place(*c.buildings.by_id(x < 5 && y >= 25 ? 20101 : 20102), x, y, 0, 0, 1, 0).ok());
            }
        }
        REQUIRE(c.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 0, 20}, &c.buildings).ok());
        sim::City village;
        village.owner = 2;
        village.island = 1;
        c.world.add_city(village);

        const std::uint32_t id = c.add(20, 30);  // inside the rectangle, its land out of sight
        const std::uint32_t computers = c.add(20, 33, 1);
        const auto look = [&] {
            c.run(1'000);
            c.fleet->discover_seen();
            c.run(50);
        };
        look();
        CHECK(c.world.ship(id)->near_island == 1);
        CHECK(c.world.islands()[1].discovered_by(0) == !by_sight);
        CHECK(c.count(sim::ShipEvent::Kind::NativesFound) == (by_sight ? 1U : 2U));  // the computer's ship in any case
        CHECK((c.fleet->explore_state(*c.world.ship(id), 0) == sim::ExploreState::Possible) == !by_sight);
        CHECK(c.fleet->explore_state(*c.world.ship(computers), 1) == sim::ExploreState::Possible);
        if (by_sight) {
            CHECK(!c.fleet->explore(sim::ExploreOrder{0, id}));
        }

        c.world.ship(id)->place(12, 42);  // 9 tiles from the land's corner at (4, 45)
        look();
        CHECK(c.world.islands()[1].discovered_by(0));
        CHECK(c.count(sim::ShipEvent::Kind::NativesFound) == 2);
        CHECK(c.fleet->explore_state(*c.world.ship(id), 0) == sim::ExploreState::Possible);
    }
}

TEST_CASE("explore: an island with many deposits is explored in one go") {
    Coast c;
    auto& deposits = c.world.island(0).header.deposits;
    for (std::uint8_t i = 0; i < 5; ++i) {
        assets::IslandHeader::Deposit d;
        d.ware = 2;
        d.x = static_cast<std::uint8_t>(3 + i);
        d.y = 5;
        d.amount = 1000;
        deposits.push_back(d);
    }
    // Seven ore deposits: four at the first ore step, three at the second.
    const std::uint32_t id = c.add(41, 21);
    REQUIRE(c.fleet->explore(sim::ExploreOrder{0, id}));
    c.run(7'500);
    CHECK(c.found(2) == 4);
    c.run(3'000);
    CHECK(c.found(2) == 7);
    c.run(6'000);
    CHECK(c.found(3) == 3);
    CHECK(c.fleet->explore_state(*c.world.ship(id), 0) == sim::ExploreState::Done);
}

TEST_CASE("explore: only in the island's rectangle; an order ends it") {
    Coast c;
    // Within 5 tiles of the rectangle (discovering) but not in it: no exploring.
    const std::uint32_t outside = c.add(38, 21);
    CHECK(c.fleet->explore_state(*c.world.ship(outside), 0) == sim::ExploreState::NoIsland);
    CHECK(!c.fleet->explore(sim::ExploreOrder{0, outside}));
    c.run(100);
    CHECK(c.world.islands()[0].discovered_by(0));

    const std::uint32_t id = c.add(41, 21);
    REQUIRE(c.fleet->explore(sim::ExploreOrder{0, id}));
    c.run(2'000);
    REQUIRE(c.fleet->order(sim::ShipOrder{0, id, sim::Target::position(30, 30)}));
    CHECK(c.world.ship(id)->explore_steps == 0);
    c.run(500);
    CHECK(c.count(sim::ShipEvent::Kind::ExploreFinished) == 1);
    CHECK(c.fleet->explore_state(*c.world.ship(id), 0) != sim::ExploreState::Running);
    c.run(3'000);
    CHECK(c.count(sim::ShipEvent::Kind::CropsExplored) == 0);
}

TEST_CASE("explore: a running exploration is saved with the fleet (S-092)") {
    Coast c;
    const std::uint32_t id = c.add(41, 21);
    REQUIRE(c.fleet->explore(sim::ExploreOrder{0, id}));
    c.run(4'000);
    annokit::core::ByteWriter out;
    c.fleet->save(out);
    const std::uint8_t steps = c.world.ship(id)->explore_steps;
    const std::uint64_t next = c.world.ship(id)->explore_next_ms;
    c.world.ship(id)->explore_steps = 0;
    sim::Fleet loaded(c.world, c.buildings, c.figures, c.rules);
    annokit::core::ByteReader in(out.data());
    REQUIRE(loaded.load(in, c.fleet->state_version()));
    CHECK(c.world.ship(id)->explore_steps == steps);
    CHECK(c.world.ship(id)->explore_next_ms == next);
}

TEST_CASE("explore: with the island resources known from the start every island is explored by everyone") {
    Coast c;
    CHECK(!c.world.islands()[0].explored_by(0));
    CHECK(!sim::deposit_known(c.world.islands()[0].header.deposits[0], 1));
    c.world.explore_islands();
    const sim::WorldIsland& isl = c.world.islands()[0];
    for (const sim::PlayerId p : {sim::PlayerId{0}, sim::PlayerId{1}}) {
        CHECK(isl.explored_by(p));
        for (const auto& d : isl.header.deposits) {
            CHECK(sim::deposit_known(d, p));
        }
    }
    CHECK(!isl.discovered_by(0));  // which towns are known is the other setting (Rules::reveal)
    // Nothing is left to explore, and no ship reports anything.
    const std::uint32_t id = c.add(41, 21);
    CHECK(c.fleet->explore_state(*c.world.ship(id), 0) == sim::ExploreState::Done);
    CHECK(c.events.empty());
}

TEST_CASE("explore: a game with the island resources known starts with them explored, the original's way not") {
    for (const bool known : {false, true}) {
        Coast c;
        sim::Rules rules = sim::Rules::open1602();
        rules.reveal_resources = known;
        const sim::Simulation s(c.world, c.buildings, c.figures, rules);
        CHECK(c.world.islands()[0].explored_by(1) == known);
        CHECK(sim::deposit_known(c.world.islands()[0].header.deposits.back(), 0) == known);
    }
    CHECK(!sim::Rules::open1602().reveal_resources);
    CHECK(!sim::Rules::original().reveal_resources);
}
