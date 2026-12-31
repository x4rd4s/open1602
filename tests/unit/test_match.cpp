// SPDX-License-Identifier: GPL-3.0-or-later
// "A fight to the death" (sim/match.hpp): what the chosen teams, money, open buildings and closed
// seats make of a new game.

#include <algorithm>
#include <vector>

#include "../test_framework.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod_parser.hpp"
#include "o1602/sim/match.hpp"
#include "o1602/sim/save_game.hpp"
#include "o1602/sim/ships.hpp"
#include "o1602/sim/world.hpp"

using namespace o1602;

namespace {

/// A human, a computer, the natives, a computer with a city and an empty slot; the first two sail.
sim::World make_world() {
    sim::World world{100, 100};
    std::vector<sim::Player> players(5);
    players[0].role = sim::PlayerRole::Human;
    players[1].role = sim::PlayerRole::Computer;
    sim::make_neutral(players[2], sim::faction::kNatives);
    players[3].role = sim::PlayerRole::Computer;
    players[4].status = sim::PlayerStatus::Absent;
    for (sim::Player& p : players) {
        p.money = 700;
        p.mission = 0;
    }
    world.set_players(std::move(players));
    for (const sim::PlayerId owner : {sim::PlayerId{0}, sim::PlayerId{1}}) {
        sim::Ship ship;
        ship.owner = owner;
        world.add_ship(ship);
    }
    sim::City city;
    city.owner = 3;
    world.add_city(city);
    return world;
}

/// A level per class: 2D, 3C, 4B and 5A, the steps of the pirates' fleet, and the monument's.
std::vector<assets::InfraLevel> make_levels() {
    std::vector<assets::InfraLevel> levels(33);
    const auto set = [&](std::uint8_t level, std::uint8_t resident_class) {
        levels[level].resident_class = resident_class;
        levels[level].min_inhabitants = 1;
    };
    for (std::size_t n = 0; n < levels.size(); ++n) {
        set(static_cast<std::uint8_t>(n), 0);
    }
    set(sim::infra::kLevel2D, 1);
    set(sim::infra::kLevel3C, 2);
    set(sim::infra::kLevel4B, 3);
    set(sim::infra::kLevel5A, 4);
    return levels;
}

}  // namespace

TEST_CASE("match: off it changes nothing") {
    sim::World world = make_world();
    sim::MatchSetup setup;
    setup.money = 5;
    setup.seats[1].closed = true;
    sim::apply_match(world, setup, make_levels());
    CHECK(world.players()[0].money == 700);
    CHECK(world.players()[0].team == 0);
    CHECK(world.players()[0].mission == 0);
    CHECK(world.players()[1].active());
}

TEST_CASE("match: the seats are the humans and computers in the order of their slots") {
    sim::World world = make_world();
    CHECK((sim::match_seats(world) == std::vector<sim::PlayerId>{0, 1, 3}));
    sim::MatchSetup setup;
    setup.on = true;
    setup.money = 20'000;
    setup.seats[2] = {5, 4, false};
    sim::apply_match(world, setup, make_levels());
    CHECK(world.players()[0].team == 1);
    CHECK(world.players()[1].team == 2);
    CHECK(world.players()[2].team == 0);  // the natives
    CHECK(world.players()[2].money == 700);
    CHECK(world.players()[3].team == 5);
    CHECK(world.players()[3].ai_level == 4);
    for (const std::size_t i : {0U, 1U, 3U}) {
        CHECK(world.players()[i].money == 20'000);
        CHECK(world.players()[i].mission == sim::kNoMission);
        CHECK(world.players()[i].infra_mask == 0);  // as the game has them
    }
}

TEST_CASE("match: a closed seat has nobody and no ship, but a human's or a city's stays") {
    sim::World world = make_world();
    sim::MatchSetup setup;
    setup.on = true;
    for (sim::MatchSetup::Seat& seat : setup.seats) {
        seat.closed = true;
    }
    sim::apply_match(world, setup, make_levels());
    CHECK(world.players()[0].active());
    CHECK(world.players()[1].status == sim::PlayerStatus::Absent);
    CHECK(world.players()[3].active());
    REQUIRE(world.ships().size() == 1);
    CHECK(world.ships()[0].owner == 0);
    CHECK(!sim::close_player(world, 2));  // the natives
    CHECK(!sim::close_player(world, 9));
}

TEST_CASE("match: buildings given at the start let nobody's fleets grow until a city reaches them") {
    sim::World world = make_world();
    const std::vector<assets::InfraLevel> levels = make_levels();
    sim::MatchSetup setup;
    setup.on = true;
    setup.unlock = 3;  // up to the citizens
    sim::apply_match(world, setup, levels);
    CHECK(world.players()[0].unlocked(sim::infra::kLevel3C));
    CHECK(!world.players()[0].unlocked(sim::infra::kLevel4B));
    CHECK(!world.players()[0].unlocked(sim::infra::kMonument));  // by allowance only
    CHECK(sim::unlock_stage(world.players()[0], levels) == 3);
    CHECK(sim::pirate_max_ships(world) == 0);

    world = make_world();
    setup.unlock = sim::kMaxUnlockStage;
    sim::apply_match(world, setup, levels);
    CHECK(world.players()[0].unlocked(sim::infra::kLevel5A));
    sim::Player& p = *world.player(0);
    p.infra_given &= ~(1U << (sim::infra::kLevel2D - 1));  // a city has got there
    CHECK(sim::pirate_max_ships(world) == 1);
}

TEST_CASE("match: strengths and given levels stay with the savegame") {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    auto buildings = assets::BuildingTable::from_cod(assets::cod::parse(
        "Objekt: HAUS\n  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\nEndObj\n", types));
    REQUIRE(buildings.ok());
    sim::World world{100, 100};
    std::vector<sim::Player> players(2);
    players[0].role = sim::PlayerRole::Human;
    players[1].role = sim::PlayerRole::Computer;
    players[1].ai_level = 3;
    players[1].infra_mask = 7;
    players[1].infra_given = 5;
    world.set_players(std::move(players));
    const auto bytes = sim::write_game(world, *buildings, nullptr);
    REQUIRE(bytes.ok());
    const auto back = sim::read_game(*bytes, *buildings);
    REQUIRE(back.ok());
    CHECK(back->players()[1].ai_level == 3);
    CHECK(back->players()[1].infra_given == 5);
    CHECK(back->players()[0].ai_level == 0);
}
