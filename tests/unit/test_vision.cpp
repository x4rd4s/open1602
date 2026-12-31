// SPDX-License-Identifier: GPL-3.0-or-later
// Map visibility: what the human players explored and see (sim::Vision, Rules::map_visibility).

#include <memory>

#include "../test_framework.hpp"

#include "annokit/core/byte_reader.hpp"
#include "annokit/core/byte_writer.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/assets/game_data.hpp"
#include "o1602/sim/balance.hpp"
#include "o1602/sim/save_game.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/vision.hpp"
#include "o1602/sim/world.hpp"

using namespace o1602;

namespace {

assets::BuildingTable make_buildings() {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}, {"HAUS_PRODTYP", 2}};
    const auto doc = assets::cod::parse(
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n"
        "  @Nummer: +1\n  Id: 20102\n  Kind: 11\n  Gfx: 4\n  Size: 2, 2\n"
        "  @Nummer: +1\n  Id: 20103\n  Kind: 11\n  Gfx: 8\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 6\n  EndObj\n"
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

/// Open sea of 100 x 60 with a human (0) and a computer (1), an island of 14 x 12 at (60, 20)
/// and a ship of the human at (10, 10).
struct Sea {
    assets::BuildingTable buildings = make_buildings();
    sim::World world{100, 60};

    Sea() {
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
        map.capture_ground();
        assets::IslandHeader header;
        header.width = 14;
        header.height = 12;
        REQUIRE(world.add_island(sim::WorldIsland{header, std::move(map), 60, 20}).ok());
        sim::Ship ship = sim::make_ship("Ship", 10, 10, 23, 0);
        ship.cargo.resize(4);
        world.add_ship(ship);
    }
    sim::Ship& ship() { return world.ships().front(); }
};

}  // namespace

TEST_CASE("vision: the whole map tracks nothing and shows everything") {
    Sea s;
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::All);
    CHECK(!v.active());
    CHECK(!v.tracks(0));
    CHECK(v.explored(s.world, 0, 90, 50));
    CHECK(v.visible(s.world, 0, 65, 25));
    CHECK(sim::Rules::original().map_visibility == sim::MapVisibility::All);
    CHECK(sim::Rules::open1602().map_visibility == sim::MapVisibility::All);
}

TEST_CASE("vision: unexplored, the sea around a ship is explored and stays so, an island once discovered") {
    Sea s;
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::Explored);
    CHECK(v.tracks(0));
    CHECK(!v.tracks(1));  // a computer player sees all
    CHECK(!v.tracks(sim::kNoPlayer));
    CHECK(v.explored(s.world, 1, 90, 50));
    // A circle of 10 tiles around the ship, not its corners.
    CHECK(v.explored(s.world, 0, 10, 10));
    CHECK(v.explored(s.world, 0, 20, 10));
    CHECK(v.explored(s.world, 0, 10, 0));
    CHECK(!v.explored(s.world, 0, 21, 10));
    CHECK(!v.explored(s.world, 0, 18, 18));
    CHECK(v.visible(s.world, 0, 15, 15));  // without the fog what is explored is visible
    // The ship sails on: what it saw stays explored.
    s.ship().x = 40;
    v.update(s.world);
    CHECK(v.explored(s.world, 0, 10, 10));
    CHECK(v.visible(s.world, 0, 10, 10));
    CHECK(v.explored(s.world, 0, 45, 10));
    // Of an island sailed past only what the ship saw, until the player explored it.
    s.ship().x = 58;
    s.ship().y = 22;
    s.world.island(0).discover(0);  // as a ship coming close does
    v.update(s.world);
    CHECK(v.explored(s.world, 0, 61, 22));
    CHECK(!v.explored(s.world, 0, 73, 31));
    CHECK(!v.knows(0, 0));
    const std::uint64_t before = v.revision();
    s.world.island(0).explore(0);
    v.update(s.world);
    CHECK(v.knows(0, 0));
    CHECK(v.explored(s.world, 0, 73, 31));
    CHECK(v.revision() == before + 1);  // the minimap draws the island anew
    const auto spans = v.changed_spans(before);
    REQUIRE(spans.size() == 1);
    CHECK(spans[0].first <= 20);
    CHECK(spans[0].second >= 31);
}

TEST_CASE("vision: the minimap is told only the rows explored anew; the fog moving alone counts apart") {
    Sea s;
    sim::Ship far = sim::make_ship("Far", 10, 35, 23, 0);
    s.world.add_ship(far);
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::Fog);
    const std::uint64_t explored = v.revision();
    const std::uint64_t sight = v.sight_revision();
    // Both ships sail on into the unexplored: two bands of rows, not all between them.
    s.world.ships()[0].x += 3;
    s.world.ships()[1].x += 3;
    v.update(s.world);
    CHECK(v.revision() == explored + 1);
    const auto spans = v.changed_spans(explored);
    REQUIRE(spans.size() == 2);
    CHECK(spans[0].second < spans[1].first - 1);
    CHECK(v.changed_spans(v.revision()).empty());
    // One ship sails on: a picture that missed no update gets its rows, one that missed the first both.
    s.world.ships()[0].x += 3;
    v.update(s.world);
    CHECK(v.changed_spans(explored + 1).size() == 1);
    CHECK(v.changed_spans(explored) == spans);
    s.world.ships()[0].x -= 3;
    v.update(s.world);
    // Back where they were: nothing explored anew, only the fog moved.
    s.world.ships()[0].x -= 3;
    s.world.ships()[1].x -= 3;
    v.update(s.world);
    CHECK(v.revision() == explored + 2);
    CHECK(v.sight_revision() > sight);
}

TEST_CASE(
    "vision: an island is known as a whole with a city there, when the settings show it, or with its crops known") {
    Sea s;
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::Explored);
    s.world.island(0).discover(0);
    v.update(s.world);
    CHECK(!v.knows(0, 0));
    CHECK(v.knows(1, 0));  // a computer player sees all
    sim::City c;
    c.island = 0;
    c.owner = 0;
    s.world.add_city(c);
    v.update(s.world);
    CHECK(v.knows(0, 0));

    // Discovered when the game began (shown by the settings, or saved before): known.
    sim::Vision shown;
    shown.reset(s.world, sim::MapVisibility::Explored);
    CHECK(shown.knows(0, 0));
    // The settings show a founded city's island to those who discovered it.
    Sea t;
    shown.reset(t.world, sim::MapVisibility::Explored);
    shown.reveal(t.world, 0);
    CHECK(!shown.knows(0, 0));  // not discovered: not shown
    t.world.island(0).discover(0);
    shown.reveal(t.world, 0);
    CHECK(shown.knows(0, 0));

    // With the crops known from the start there is nothing to explore: discovered is known.
    Sea u;
    sim::Vision crops;
    crops.reset(u.world, sim::MapVisibility::Explored, true);
    u.world.island(0).explore(0);
    crops.update(u.world);
    CHECK(!crops.knows(0, 0));
    u.world.island(0).discover(0);
    crops.update(u.world);
    CHECK(crops.knows(0, 0));
}

TEST_CASE("vision: with the fog of war only what the ships, units and land see now is visible") {
    Sea s;
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::Fog);
    CHECK(v.visible(s.world, 0, 10, 10));
    s.ship().x = 40;
    v.update(s.world);
    CHECK(v.explored(s.world, 0, 10, 10));
    CHECK(!v.visible(s.world, 0, 10, 10));
    CHECK(v.visible(s.world, 0, 40, 10));
    // An explored island is seen only where the player's land or units are.
    s.world.island(0).discover(0);
    s.world.island(0).explore(0);
    v.update(s.world);
    CHECK(v.explored(s.world, 0, 65, 25));
    CHECK(!v.visible(s.world, 0, 65, 25));
    s.world.add_soldier(sim::make_soldier(65, 25, 0, 0, 0));
    v.update(s.world);
    CHECK(v.visible(s.world, 0, 65, 25));
    CHECK(v.visible(s.world, 0, 71, 25));
    CHECK(!v.visible(s.world, 0, 72, 25));
    CHECK(v.visible(s.world, 1, 10, 10));  // a computer player sees all
}

TEST_CASE("vision: towers and castles see around them, the ranges are values of the balance") {
    Sea s;
    s.world.island(0).discover(0);
    sim::Tower tower;
    tower.island = 0;
    tower.x = 3;
    tower.y = 3;
    tower.owner = 0;
    s.world.towers().push_back(tower);
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::Fog);
    CHECK(v.visible(s.world, 0, 63 + 12, 23));
    CHECK(!v.visible(s.world, 0, 63 + 13, 23));
    CHECK(v.visible(s.world, 0, 10 + 10, 10));  // the ship's default range
    sim::Balance balance;
    balance.vision_ship = 4;
    balance.vision_tower = 2;
    s.world.set_balance(balance);
    v.update(s.world);
    CHECK(!v.visible(s.world, 0, 63 + 3, 23));
    CHECK(v.visible(s.world, 0, 63 + 2, 23));
    CHECK(v.visible(s.world, 0, 14, 10));
    CHECK(!v.visible(s.world, 0, 15, 10));
}

TEST_CASE("vision: each ship type sees as far as the balance says, a package's ship as its type") {
    const sim::Balance b;
    const auto range = [&](std::uint16_t figure, const assets::FigureTable* figures = nullptr) {
        return sim::ship_vision(b, sim::make_ship("Ship", 0, 0, figure, 0), figures);
    };
    CHECK(range(assets::figure::kShips[0]) == 9);   // small merchant ship
    CHECK(range(assets::figure::kShips[1]) == 10);  // large merchant ship
    CHECK(range(assets::figure::kShips[2]) == 11);  // small warship
    CHECK(range(assets::figure::kShips[3]) == 12);  // large warship
    CHECK(range(assets::figure::kPirate) == b.vision_ship);
    assets::FigureTable figures;
    std::vector<assets::FigureType> pair(2);
    const auto own = figures.add_ship(pair, 3);
    REQUIRE(own.ok());
    CHECK(range(static_cast<std::uint16_t>(*own), &figures) == 12);
    CHECK(range(static_cast<std::uint16_t>(*own)) == b.vision_ship);  // without the table: unknown
}

TEST_CASE("vision: the state is saved and loaded, a state of another world is refused") {
    Sea s;
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::Fog);
    s.ship().x = 40;
    v.update(s.world);
    s.ship().x = 55;
    s.ship().y = 22;
    s.world.island(0).discover(0);  // sailed past, not explored: not known after loading either
    v.update(s.world);
    annokit::core::ByteWriter out;
    v.save(out, s.world, s.buildings);

    sim::Vision back;
    back.reset(s.world, sim::MapVisibility::Fog);  // the ship now at 55, 22: 10, 10 neither seen nor explored
    annokit::core::ByteReader in(out.data());
    REQUIRE(back.load(in, sim::Vision::kStateVersion, s.world, s.buildings).ok());
    CHECK(in.at_end());
    CHECK(!back.knows(0, 0));
    for (std::uint32_t y = 0; y < s.world.height(); ++y) {
        for (std::uint32_t x = 0; x < s.world.width(); ++x) {
            CHECK(back.explored(s.world, 0, x, y) == v.explored(s.world, 0, x, y));
            CHECK(back.visible(s.world, 0, x, y) == v.visible(s.world, 0, x, y));
        }
    }

    sim::World other(80, 60);
    other.set_players(s.world.players());
    annokit::core::ByteReader again(out.data());
    CHECK(!back.load(again, sim::Vision::kStateVersion, other, s.buildings).ok());
    const std::vector<std::uint8_t> cut(out.data().begin(), out.data().end() - 3);
    annokit::core::ByteReader short_in(cut);
    CHECK(!back.load(short_in, sim::Vision::kStateVersion, s.world, s.buildings).ok());
    annokit::core::ByteReader later(out.data());
    CHECK(!back.load(later, sim::Vision::kStateVersion + 1, s.world, s.buildings).ok());
}

TEST_CASE("vision: in the fog an island's tiles are remembered as last seen, and saved") {
    Sea s;
    s.world.island(0).discover(0);
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::Explored);
    CHECK(v.remembered(s.world, 0, 0, 5, 5) == nullptr);  // no fog of war, nothing remembered
    v.reset(s.world, sim::MapVisibility::Fog);
    REQUIRE(v.remembered(s.world, 0, 0, 5, 5) != nullptr);
    const sim::MapCell seen = *v.remembered(s.world, 0, 0, 5, 5);
    CHECK(seen.sprite == s.world.islands()[0].map.top(5, 5).sprite);
    CHECK(v.remembered(s.world, 1, 0, 5, 5) == nullptr);  // a computer player sees all
    // Torn down in the fog: still remembered as it was.
    s.world.island(0).map.set_top_cell(5, 5, sim::MapCell{});
    v.update(s.world);
    REQUIRE(v.remembered(s.world, 0, 0, 5, 5) != nullptr);
    CHECK(!v.remembered(s.world, 0, 0, 5, 5)->empty());

    // Saved and loaded: the difference to the island as it is comes back.
    annokit::core::ByteWriter out;
    v.save(out, s.world, s.buildings);
    sim::Vision back;
    back.reset(s.world, sim::MapVisibility::Fog);
    CHECK(back.remembered(s.world, 0, 0, 5, 5)->empty());
    annokit::core::ByteReader in(out.data());
    REQUIRE(back.load(in, sim::Vision::kStateVersion, s.world, s.buildings).ok());
    CHECK(in.at_end());
    CHECK(back.remembered(s.world, 0, 0, 5, 5)->sprite == seen.sprite);

    // A soldier comes by: the tile is seen as it is, and no longer remembered while seen.
    s.world.add_soldier(sim::make_soldier(65, 25, 0, 0, 0));
    v.update(s.world);
    CHECK(v.remembered(s.world, 0, 0, 5, 5) == nullptr);
    s.world.soldiers().clear();
    v.update(s.world);
    REQUIRE(v.remembered(s.world, 0, 0, 5, 5) != nullptr);
    CHECK(v.remembered(s.world, 0, 0, 5, 5)->empty());
}

TEST_CASE("vision: the fog remembers the same as a whole copy of the island for each player would") {
    Sea s;
    std::vector<sim::Player> players = s.world.players();
    players.push_back(players[0]);  // a second human
    s.world.set_players(players);
    sim::Ship other = sim::make_ship("Other", 90, 50, 23, 2);
    other.cargo.resize(4);
    s.world.add_ship(other);
    s.world.island(0).discover(2);  // knows the island from the start, the first one does not
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::Fog, true);
    const auto& map = s.world.islands()[0].map;
    struct Copy {
        std::vector<sim::MapCell> cells;
        std::vector<bool> seen;
    };
    const auto sees = [&](sim::PlayerId p) {
        std::vector<bool> seen;
        for (std::uint32_t k = 0; k < 14 * 12; ++k) {
            seen.push_back(v.in_sight(p, 60 + k % 14, 20 + k / 14));
        }
        return seen;
    };
    Copy copies[3];
    for (const sim::PlayerId p : {sim::PlayerId{0}, sim::PlayerId{2}}) {
        for (std::uint32_t k = 0; k < 14 * 12; ++k) {
            copies[p].cells.push_back(map.top(k % 14, k / 14));
        }
        copies[p].seen = sees(p);
    }
    std::uint32_t noise = 7;
    const auto random = [&noise](std::uint32_t below) {
        noise = noise * 1664525U + 1013904223U;
        return (noise >> 16) % below;
    };
    std::size_t wrong = 0;
    std::size_t differ = 0;
    for (int round = 0; round < 300; ++round) {
        for (std::uint32_t n = random(4); n > 0; --n) {
            sim::MapCell cell;
            cell.sprite = static_cast<std::uint16_t>(random(3));  // often the same as before
            s.world.island(0).map.set_top_cell(random(14), random(12), cell);
        }
        for (sim::Ship& ship : s.world.ships()) {
            if (random(4) == 0) {
                ship.x = static_cast<decltype(ship.x)>(45 + random(45));
                ship.y = static_cast<decltype(ship.y)>(5 + random(45));
            }
        }
        // Saved before the update looks at the changes: loaded, the game goes on the same.
        annokit::core::ByteWriter out;
        v.save(out, s.world, s.buildings);
        sim::Vision back;
        back.expect(sim::MapVisibility::Fog, true);
        annokit::core::ByteReader in(out.data());
        REQUIRE(back.load(in, sim::Vision::kStateVersion, s.world, s.buildings).ok());
        v.update(s.world);
        back.update(s.world);
        annokit::core::ByteWriter one;
        annokit::core::ByteWriter two;
        v.save(one, s.world, s.buildings);
        back.save(two, s.world, s.buildings);
        wrong += one.data() != two.data() ? 1U : 0U;
        for (const sim::PlayerId p : {sim::PlayerId{0}, sim::PlayerId{2}}) {
            const std::vector<bool> now = sees(p);
            for (std::uint32_t k = 0; k < 14 * 12; ++k) {
                const sim::MapCell& top = map.top(k % 14, k / 14);
                sim::MapCell& cell = copies[p].cells[k];
                if (now[k] || copies[p].seen[k] || (!v.knows(p, 0) && !v.sighted(p, 60 + k % 14, 20 + k / 14))) {
                    cell = top;
                }
                differ += cell.sprite != top.sprite ? 1U : 0U;
                const sim::MapCell* seen = v.remembered(s.world, p, 0, k % 14, k / 14);
                wrong += now[k] ? seen != nullptr : seen == nullptr || seen->sprite != cell.sprite;
            }
            copies[p].seen = now;
        }
    }
    CHECK(wrong == 0);
    CHECK(differ > 1000);
}

TEST_CASE("vision: a save between updates keeps hidden edits across blocks in row order") {
    Sea s;
    assets::IslandHeader header;
    header.width = 19;
    header.height = 17;
    REQUIRE(s.world.add_island(sim::WorldIsland{header, sim::IslandMap(19, 17), 49, 39}).ok());
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::MapFog);
    auto& map = s.world.island(1).map;
    REQUIRE(map.place(*s.buildings.by_id(20101), 1, 5, 0, 0, 1, 0).ok());
    v.update(s.world);
    REQUIRE(map.place(*s.buildings.by_id(20101), 18, 2, 0, 0, 1, 0).ok());
    REQUIRE(map.place(*s.buildings.by_id(20101), 18, 16, 0, 0, 1, 0).ok());
    annokit::core::ByteWriter out;
    v.save(out, s.world, s.buildings);
    sim::Vision back;
    back.reset(s.world, sim::MapVisibility::MapFog);
    annokit::core::ByteReader in(out.data());
    REQUIRE(back.load(in, sim::Vision::kStateVersion, s.world, s.buildings).ok());
    REQUIRE(in.at_end());
    for (const auto& [x, y] : {std::pair{1U, 5U}, std::pair{18U, 2U}, std::pair{18U, 16U}}) {
        const auto* memory = back.remembered(s.world, 0, 1, x, y);
        REQUIRE(memory != nullptr);
        CHECK(memory->empty());
    }
    v.update(s.world);
    annokit::core::ByteWriter again;
    v.save(again, s.world, s.buildings);
    CHECK(again.data() == out.data());
}

TEST_CASE("vision: in the fog what was never seen of an island shows as it is once the island is known") {
    Sea s;
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::Fog);
    s.ship().x = 55;
    s.ship().y = 22;
    s.world.island(0).discover(0);
    v.update(s.world);
    CHECK(v.explored(s.world, 0, 61, 22));
    CHECK(!v.explored(s.world, 0, 71, 29));
    s.ship().x = 10;
    s.ship().y = 10;
    v.update(s.world);
    s.world.island(0).map.set_top_cell(11, 9, sim::MapCell{});  // torn down where no one saw it
    s.world.island(0).map.set_top_cell(2, 2, sim::MapCell{});   // and where the ship saw it
    s.world.island(0).explore(0);
    v.update(s.world);
    REQUIRE(v.remembered(s.world, 0, 0, 11, 9) != nullptr);
    CHECK(v.remembered(s.world, 0, 0, 11, 9)->empty());
    REQUIRE(v.remembered(s.world, 0, 0, 2, 2) != nullptr);
    CHECK(!v.remembered(s.world, 0, 0, 2, 2)->empty());  // as last seen
}

TEST_CASE("vision: allies share what they see and explored, until the alliance ends") {
    for (const sim::PlayerRole role : {sim::PlayerRole::Human, sim::PlayerRole::Computer}) {
        Sea s;
        auto players = s.world.players();
        players[1].role = role;
        s.world.set_players(players);
        s.world.add_ship(sim::make_ship("Theirs", 40, 45, 23, 1));
        const assets::FigureTable figures = make_figures();
        sim::Rules rules = sim::Rules::open1602();
        rules.map_visibility = sim::MapVisibility::Fog;
        sim::Simulation simulation(s.world, s.buildings, figures, rules);
        const sim::Vision& v = simulation.vision();
        const auto half_second = [&] {
            for (int t = 0; t < 10; ++t) {
                simulation.tick();
            }
        };
        s.world.ships()[1].x = 85;  // away from where it was: explored by them, in their fog
        s.world.island(0).discover(1);
        s.world.island(0).explore(1);
        half_second();
        CHECK(!v.explored(s.world, 0, 85, 45));
        CHECK(!v.explored(s.world, 0, 40, 45));
        CHECK(!v.knows(0, 0));
        CHECK(!s.world.islands()[0].discovered_by(0));

        using Order = sim::DiplomacyOrder;
        s.world.diplomacy().set_peace(s.world, 0, 1, sim::Treaty::Signed, 0);
        REQUIRE(simulation.execute(Order{0, 1, Order::Kind::Alliance, sim::Treaty::Offered}).accepted);
        half_second();
        CHECK(!v.explored(s.world, 0, 85, 45));  // an offer shares nothing
        REQUIRE(simulation.execute(Order{1, 0, Order::Kind::Alliance, sim::Treaty::Signed}).accepted);
        half_second();
        CHECK(v.visible(s.world, 0, 85, 45));
        CHECK(v.knows(0, 0));
        CHECK(s.world.islands()[0].discovered_by(0));
        CHECK(!s.world.islands()[0].explored_by(0));  // its crops stay with who explored them
        if (role == sim::PlayerRole::Human) {
            CHECK(v.explored(s.world, 0, 40, 45));  // explored before the alliance
            CHECK(!v.visible(s.world, 0, 40, 45));
            CHECK(v.visible(s.world, 1, 10, 10));
        }

        REQUIRE(simulation.execute(Order{0, 1, Order::Kind::Alliance, sim::Treaty::None}).accepted);
        half_second();
        CHECK(v.explored(s.world, 0, 85, 45));
        CHECK(!v.visible(s.world, 0, 85, 45));
        CHECK(v.knows(0, 0));
    }
}

TEST_CASE("vision: a saved game continues with what was explored, the same on every computer") {
    Sea s;
    const assets::FigureTable figures = make_figures();
    sim::Rules rules = sim::Rules::open1602();
    rules.map_visibility = sim::MapVisibility::Fog;
    s.world.set_saved_rules(rules);
    sim::Simulation simulation(s.world, s.buildings, figures, rules);
    REQUIRE(simulation.vision().tracks(0));
    s.ship().x = 40;
    for (int t = 0; t < 10; ++t) {
        simulation.tick();  // one update at 500 ms
    }
    CHECK(simulation.vision().explored(s.world, 0, 10, 10));
    CHECK(!simulation.vision().visible(s.world, 0, 10, 10));

    auto bytes = sim::write_game(s.world, s.buildings, &simulation, sim::SaveOptions{false});
    REQUIRE(bytes.ok());
    auto loaded = sim::read_game(*bytes, s.buildings, nullptr, &figures);
    REQUIRE(loaded.ok());
    sim::Simulation continued(*loaded, s.buildings, figures, sim::Rules::open1602());
    CHECK(!continued.state_damaged());
    CHECK(continued.rules().map_visibility == sim::MapVisibility::Fog);
    CHECK(continued.vision().explored(*loaded, 0, 10, 10));
    CHECK(!continued.vision().visible(*loaded, 0, 10, 10));
    CHECK(continued.vision().visible(*loaded, 0, 40, 10));
    CHECK(!continued.vision().explored(*loaded, 0, 90, 50));
    CHECK(continued.state_hash() == simulation.state_hash());
}

TEST_CASE("vision: in a running game an island is discovered when its land comes into sight, not by its rectangle") {
    Sea s;
    const assets::FigureTable figures = make_figures();
    sim::Rules rules = sim::Rules::open1602();
    rules.map_visibility = sim::MapVisibility::Explored;
    s.world.set_saved_rules(rules);  // a scenario's own setting counts from the start
    sim::Balance balance = s.world.balance();
    balance.vision_ship = 3;
    s.world.set_balance(balance);
    s.ship().place(58, 25);  // within 5 tiles of the rectangle, 4 from the land at (62, 25)
    sim::Simulation simulation(s.world, s.buildings, figures, sim::Rules::open1602());
    const auto half_second = [&] {
        for (int t = 0; t < 10; ++t) {
            simulation.tick();
        }
    };
    half_second();
    CHECK(!s.world.islands()[0].discovered_by(0));
    s.ship().place(59, 25);
    half_second();
    CHECK(s.world.islands()[0].discovered_by(0));
    CHECK(!simulation.vision().knows(0, 0));
}

TEST_CASE("vision: a building is seen whole or not at all, never cut at the edge of sight") {
    Sea s;
    // A 2 x 2 building on the island's corner, world tiles (60..61, 20..21).
    REQUIRE(s.world.island(0).map.place(*s.buildings.by_id(20102), 0, 0, 0, 0, 1, 0).ok());
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::Fog, false, nullptr, &s.buildings);
    s.ship().y = 20;
    bool seen = false;
    for (std::uint16_t x = 40; x <= 60; ++x) {
        s.ship().x = x;
        v.update(s.world, nullptr, &s.buildings);
        const bool corner = v.visible(s.world, 0, 60, 20);
        seen |= corner;
        CHECK(v.visible(s.world, 0, 61, 20) == corner);
        CHECK(v.visible(s.world, 0, 60, 21) == corner);
        CHECK(v.visible(s.world, 0, 61, 21) == corner);
        CHECK(v.explored(s.world, 0, 61, 21) == v.explored(s.world, 0, 60, 20));
    }
    CHECK(seen);
}

TEST_CASE("vision: sight returning across a word boundary refreshes a hidden change without another edit") {
    Sea s;
    assets::IslandHeader header;
    header.width = 18;
    header.height = 13;
    REQUIRE(s.world.add_island(sim::WorldIsland{header, sim::IslandMap(18, 13), 61, 46}).ok());
    sim::City city;
    city.island = 1;
    city.owner = 0;
    city.index = 1;
    s.world.add_city(city);
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::MapFog, false, nullptr, &s.buildings);
    auto& map = s.world.island(1).map;
    // The building spans world columns 63 and 64 on row 48, in two different visibility words.
    REQUIRE(map.place(*s.buildings.by_id(20102), 2, 2, 0, 0, 1, 0).ok());
    v.update(s.world, nullptr, &s.buildings);
    REQUIRE(v.remembered(s.world, 0, 1, 3, 2) != nullptr);
    CHECK(v.remembered(s.world, 0, 1, 3, 2)->empty());
    s.ship().x = 74;
    s.ship().y = 48;
    v.update(s.world, nullptr, &s.buildings);
    CHECK(v.visible(s.world, 0, 63, 49));
    s.ship().x = 10;
    v.update(s.world, nullptr, &s.buildings);
    REQUIRE(v.remembered(s.world, 0, 1, 3, 2) != nullptr);
    CHECK(!v.remembered(s.world, 0, 1, 3, 2)->empty());
    // The partial last block was unowned until now.
    CHECK(!v.visible(s.world, 0, 78, 58));
    REQUIRE(map.place(*s.buildings.by_id(20101), 17, 12, 0, 0, 0, 1).ok());
    v.update(s.world, nullptr, &s.buildings);
    CHECK(v.visible(s.world, 0, 78, 58));
}

TEST_CASE("vision: a market place sees as far as it reaches, into others' land and onto the water") {
    Sea s;
    // The island's land is the computer's; the human's market of radius 6 at world (60..61, 24..25).
    REQUIRE(s.world.island(0).map.place(*s.buildings.by_id(20103), 0, 4, 0, 0, 0, 1).ok());
    sim::City c;
    c.island = 0;
    c.owner = 0;
    c.index = 1;
    s.world.add_city(c);
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::Fog, false, nullptr, &s.buildings);
    CHECK(v.visible(s.world, 0, 65, 25));  // the computer's land
    CHECK(v.visible(s.world, 0, 56, 25));  // the water before it
    CHECK(!v.visible(s.world, 0, 50, 25));
    sim::Vision blind;  // without the building table: only the land
    blind.reset(s.world, sim::MapVisibility::Fog);
    CHECK(!blind.visible(s.world, 0, 65, 25));
    CHECK(blind.visible(s.world, 0, 60, 24));
}

TEST_CASE("vision: a market place that falls is remembered as fallen, though its sight goes with it (issue 1097)") {
    Sea s;
    // An ally's market at world (64..65, 24..25), the only thing that sees it; around it a stranger's land.
    auto players = s.world.players();
    players.push_back(players[1]);
    s.world.set_players(players);
    REQUIRE(s.world.island(0).map.place(*s.buildings.by_id(20103), 4, 4, 0, 0, 2, 1).ok());
    sim::City c;
    c.island = 0;
    c.owner = 2;
    c.index = 1;
    s.world.add_city(c);
    s.world.diplomacy().set_peace(s.world, 0, 2, sim::Treaty::Signed, 0);
    s.world.diplomacy().set_alliance(s.world, 0, 2, sim::Treaty::Signed, 0);
    REQUIRE(s.world.diplomacy().allied(0, 2));
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::Fog, false, nullptr, &s.buildings);
    REQUIRE(v.visible(s.world, 0, 64, 24));
    // It falls, and its land with it.
    const sim::MapCell fallen = s.world.islands()[0].map.top(3, 3);
    for (std::uint32_t y = 4; y < 6; ++y) {
        for (std::uint32_t x = 4; x < 6; ++x) {
            s.world.island(0).map.set_top_cell(x, y, fallen);
            s.world.island(0).map.set_ground_cell(x, y, fallen);
        }
    }
    v.update(s.world, nullptr, &s.buildings);
    CHECK(!v.visible(s.world, 0, 64, 24));
    for (std::uint32_t y = 4; y < 6; ++y) {
        for (std::uint32_t x = 4; x < 6; ++x) {
            const sim::MapCell* seen = v.remembered(s.world, 0, 0, x, y);
            REQUIRE(seen != nullptr);
            CHECK(seen->sprite == fallen.sprite);
        }
    }
}

TEST_CASE("vision: a building remembered in the fog goes as a whole once a part is seen gone (issue 1097)") {
    Sea s;
    // The computer's 2 x 2 building at world (60..61, 20..21), seen by the ship, which then leaves.
    REQUIRE(s.world.island(0).map.place(*s.buildings.by_id(20102), 0, 0, 0, 0, 1, 0).ok());
    sim::Vision v;
    s.ship().x = 58;
    s.ship().y = 20;
    v.reset(s.world, sim::MapVisibility::Fog, false, nullptr, &s.buildings);
    REQUIRE(v.visible(s.world, 0, 61, 21));
    s.ship().x = 10;
    v.update(s.world, nullptr, &s.buildings);
    v.update(s.world, nullptr, &s.buildings);
    for (std::int32_t y = 0; y < 2; ++y) {
        for (std::int32_t x = 0; x < 2; ++x) {
            REQUIRE(s.world.island(0).map.place(*s.buildings.by_id(20101), x, y, 0, 0, 1, 0).ok());
        }
    }
    const std::uint32_t building = s.buildings.by_id(20102)->gfx;
    const std::uint32_t ground = s.buildings.by_id(20101)->gfx;
    v.update(s.world, nullptr, &s.buildings);
    REQUIRE(v.remembered(s.world, 0, 0, 0, 0) != nullptr);
    CHECK(v.remembered(s.world, 0, 0, 0, 0)->sprite == building);  // unseen: as last seen, whole
    // Up to where the ship sees one column of it.
    while (!v.visible(s.world, 0, 60, 20)) {
        REQUIRE(++s.ship().x < 60);
        v.update(s.world, nullptr, &s.buildings);
    }
    REQUIRE(!v.visible(s.world, 0, 61, 21));
    CHECK(v.remembered(s.world, 0, 0, 1, 1)->sprite == ground);
}

TEST_CASE("vision: explored + fog of war knows the whole map from the start, sees only near") {
    Sea s;
    sim::Vision v;
    v.reset(s.world, sim::MapVisibility::MapFog);
    CHECK(v.fog());
    CHECK(v.explored(s.world, 0, 90, 50));
    CHECK(v.knows(0, 0));
    CHECK(v.visible(s.world, 0, 10, 10));
    CHECK(!v.visible(s.world, 0, 90, 50));
}

TEST_CASE("vision: knowing an island reveals its land and a wobbling strip of sea along the coast, not its rectangle") {
    // An island of 40 x 30 at (30, 15) with land only in its corner: (32..34, 17..19).
    assets::BuildingTable buildings = make_buildings();
    sim::World world{100, 60};
    std::vector<sim::Player> players(1);
    players[0].role = sim::PlayerRole::Human;
    world.set_players(players);
    sim::IslandMap map(40, 30);
    for (std::int32_t y = 2; y < 5; ++y) {
        for (std::int32_t x = 2; x < 5; ++x) {
            REQUIRE(map.place(*buildings.by_id(20101), x, y, 0, 0, 1, 0).ok());
        }
    }
    map.capture_ground();
    assets::IslandHeader header;
    header.width = 40;
    header.height = 30;
    REQUIRE(world.add_island(sim::WorldIsland{header, std::move(map), 30, 15}).ok());
    world.island(0).discover(0);
    world.island(0).explore(0);

    sim::Vision v;
    v.reset(world, sim::MapVisibility::Explored, false, nullptr, &buildings);
    REQUIRE(v.knows(0, 0));
    CHECK(v.explored(world, 0, 33, 18));  // land
    // At least 2 tiles of sea all around, also outside the rectangle.
    for (const auto& [x, y] : {std::pair{30, 18}, std::pair{36, 18}, std::pair{33, 15}, std::pair{33, 21},
                               std::pair{29, 18}, std::pair{33, 14}, std::pair{30, 15}}) {
        CHECK(v.explored(world, 0, static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)));
        CHECK(v.shore_island(world, static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)) == 0);
    }
    // Nothing farther than 8 tiles from the coast, though inside the rectangle.
    for (std::uint32_t y = 15; y < 45; ++y) {
        for (std::uint32_t x = 30; x < 70; ++x) {
            if (x > 34 + 8 || y > 19 + 8) {
                CHECK(!v.explored(world, 0, x, y));
            }
        }
    }
    CHECK(!v.explored(world, 0, 20, 18));  // open sea far west
    // The strip's width varies along the coast and is the same for a second vision of the same world.
    sim::Vision again;
    again.reset(world, sim::MapVisibility::Explored, false, nullptr, &buildings);
    std::uint32_t revealed = 0;
    for (std::uint32_t y = 0; y < 60; ++y) {
        for (std::uint32_t x = 0; x < 100; ++x) {
            CHECK(v.explored(world, 0, x, y) == again.explored(world, 0, x, y));
            revealed += v.explored(world, 0, x, y) ? 1U : 0U;
        }
    }
    CHECK(revealed > 7 * 7);    // more than a fixed ring of 2
    CHECK(revealed < 19 * 19);  // less than a fixed square ring of 8
}
