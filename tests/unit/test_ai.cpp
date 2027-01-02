// SPDX-License-Identifier: GPL-3.0-or-later
// The computer players on a small synthetic world, without the original data: they
// found a city with their ship through the same orders a player gives, run the same on every
// computer, keep their state through a savegame and ignore the players that are not theirs.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "../../engine/sim/src/ai/ai_archive.hpp"
#include "../../engine/sim/src/ai/ai_engine.hpp"
#include "../../engine/sim/src/ai/ai_tables.hpp"
#include "../../engine/sim/src/ai/ai_view.hpp"
#include "../test_framework.hpp"

#include "annokit/core/byte_reader.hpp"
#include "annokit/core/byte_writer.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/assets/game_data.hpp"
#include "o1602/assets/goods.hpp"
#include "o1602/assets/own_buildings.hpp"
#include "o1602/assets/resident_classes.hpp"
#include "o1602/sim/ai.hpp"
#include "o1602/sim/balance.hpp"
#include "o1602/sim/computer_orders.hpp"
#include "o1602/sim/computer_slots.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/sim/consumption.hpp"
#include "o1602/sim/goods_statistics.hpp"
#include "o1602/sim/houses.hpp"
#include "o1602/sim/new_game.hpp"
#include "o1602/sim/pathfinding.hpp"
#include "o1602/sim/save_game.hpp"
#include "o1602/sim/simulation.hpp"

using namespace o1602;

namespace {

constexpr std::uint32_t kGround = 20101;
constexpr std::uint32_t kSea = 21201;
constexpr std::uint32_t kBeach = 20501;
constexpr std::uint32_t kTree = 20202;
constexpr std::uint32_t kKontor = 22101;  // the Id the computer players build as their first Kontor
constexpr std::uint16_t kShipFigure = 21;

constexpr sim::PlayerId kHuman = 0;
constexpr sim::PlayerId kComputer = 1;
constexpr sim::PlayerId kTrader = 2;
constexpr sim::PlayerId kNatives = 3;

/// `extra` are further HAUS records, numbered on from the Kontor; `kontor` further lines of the
/// Kontor's HAUS_PRODTYP.
assets::BuildingTable make_buildings(const std::string& extra = {}, const std::string& kontor = "    Maxlager: 30\n",
                                     const std::string& globals = {}) {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}, {"BGRUPPE", 5}};
    const auto doc = assets::cod::parse(
        globals + "Objekt: HAUS\n" +
            "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n"  // ground, growing as the game's
            "  Objekt: HAUS_PRODTYP\n    Kind: 10\n  EndObj\n"
            "  @Nummer: 1\n  Id: 21201\n  Kind: 19\n  Gfx: 1\n  Size: 1, 1\n"                   // sea
            "  @Nummer: 2\n  Id: 20501\n  Kind: 23\n  Gfx: 2\n  Size: 1, 1\n  Destroyflg: 1\n"  // beach
            "  @Nummer: 3\n  Id: 20202\n  Kind: 10\n  Gfx: 3\n  Size: 1, 1\n"                   // a tree
            "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 53\n  EndObj\n"
            // Roads: stone and dirt, each a family of straight, curve, T and cross.
            "  @Nummer: 4\n  Id: 20401\n  Kind: 1\n  Gfx: 4\n  Size: 1, 1\n  KreuzBase: 4\n"
            "  Objekt: HAUS_BAUKOST\n    Money: 5\n  EndObj\n"
            "  @Nummer: 5\n  Id: 20402\n  Kind: 1\n  Gfx: 5\n  Size: 1, 1\n  KreuzBase: 4\n"
            "  @Nummer: 6\n  Id: 20403\n  Kind: 1\n  Gfx: 6\n  Size: 1, 1\n  KreuzBase: 4\n"
            "  @Nummer: 7\n  Id: 20404\n  Kind: 1\n  Gfx: 7\n  Size: 1, 1\n  KreuzBase: 4\n"
            "  @Nummer: 8\n  Id: 20411\n  Kind: 1\n  Gfx: 8\n  Size: 1, 1\n  KreuzBase: 8\n"
            "  Objekt: HAUS_BAUKOST\n    Money: 2\n  EndObj\n"
            "  @Nummer: 9\n  Id: 20412\n  Kind: 1\n  Gfx: 9\n  Size: 1, 1\n  KreuzBase: 8\n"
            "  @Nummer: 10\n  Id: 20413\n  Kind: 1\n  Gfx: 10\n  Size: 1, 1\n  KreuzBase: 8\n"
            "  @Nummer: 11\n  Id: 20414\n  Kind: 1\n  Gfx: 11\n  Size: 1, 1\n  KreuzBase: 8\n"
            // Kontor I at the beach.
            "  @Nummer: 12\n  Id: 22101\n  Kind: 35\n  Gfx: 20\n  Size: 2, 3\n  Strandflg: 1\n  PlaceFlg: 1\n"
            "  KreuzBase: 12\n  Ausbauflg: 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Radius: 8\n" +
            kontor +
            "  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Werkzeug: 3\n    Holz: 4\n    Money: 100\n  EndObj\n" +
            extra + "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// The computer's ship, and `extra` figures.
assets::FigureTable make_figures(const std::string& extra = {}) {
    const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
    const auto doc = assets::cod::parse(
        std::string(
            "Objekt: FIGUR\n"
            "  Nummer: 21\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 4\n  Maxkanon: 6\n  Speed: 500\n"
            "  Drehtime: 0.13\n  Maxenergy: 50\n  Hitpoint: 2.0\n  Preis: 1000\n  Rohstoff: 23\n  Rohmenge: 25\n") +
            extra + "EndObj\n",
        types);
    auto table = assets::FigureTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// A world of 90 x 90 tiles of sea with one island of 50 x 50 tiles at (30, 20): open ground, a
/// wood (columns 32..43), a beach facing east (column 46) and sea (columns 47..49). Every crop grows
/// there fully. Player 0 is human, 1 a computer with a ship east of the island, 2 the trader, 3 the
/// natives. With `lake`, a lake inside the island (columns 26..30, rows 18..32) with a beach facing
/// it (column 25) and a second wood (columns 2..12): the lake has more green around it than the
/// coast, but ships cannot reach it from the sea.
struct Game {
    assets::BuildingTable buildings = make_buildings();
    assets::FigureTable figures = make_figures();
    sim::World world;

    /// With `lake` a lake of 5 x 15 tiles from column `lake_x` on, a beach left of it.
    explicit Game(bool computer_ship = true, std::int32_t computer_money = 10000, bool lake = false,
                  std::int32_t lake_x = 26, std::uint32_t world_width = 90)
        : world(world_width, 90) {
        add_islet(2, 2);
        sim::IslandMap map(50, 50);
        for (std::int32_t y = 0; y < 50; ++y) {
            for (std::int32_t x = 0; x < 50; ++x) {
                std::uint32_t id = kGround;
                const bool lake_row = lake && y >= 18 && y <= 32;
                if (lake_row && x >= lake_x && x < lake_x + 5) {
                    id = kSea;
                } else if (lake_row && x == lake_x - 1) {
                    id = kBeach;
                } else if (x > 46) {
                    id = kSea;
                } else if (x == 46) {
                    id = kBeach;
                } else if ((x >= 32 && x <= 43) || (lake && x >= 2 && x <= 12)) {
                    id = kTree;
                }
                REQUIRE(map.place(*buildings.by_id(id), x, y, id == kBeach ? 3 : 0, 0).ok());
            }
        }
        map.capture_ground();
        sim::WorldIsland island{assets::IslandHeader{}, std::move(map), 30, 20};
        island.header.number = static_cast<std::uint8_t>(world.islands().size());
        island.header.width = 50;
        island.header.height = 50;
        island.header.fertility = 0xFFFFFFFFU;
        REQUIRE(world.add_island(std::move(island)).ok());

        std::vector<sim::Player> players(4);
        players[kHuman].role = sim::PlayerRole::Human;
        players[kHuman].money = 10000;
        players[kComputer].role = sim::PlayerRole::Computer;
        players[kComputer].money = computer_money;
        sim::make_neutral(players[kTrader], sim::faction::kTrader);
        sim::make_neutral(players[kNatives], sim::faction::kNatives);
        world.set_players(players);
        if (computer_ship) {
            add_ship(kComputer, 86, 45);
        }
    }

    /// A rock of 5 x 5 tiles of ground, too small for a colony.
    void add_islet(std::uint32_t x, std::uint32_t y) {
        sim::IslandMap map(5, 5);
        for (std::int32_t ty = 0; ty < 5; ++ty) {
            for (std::int32_t tx = 0; tx < 5; ++tx) {
                REQUIRE(map.place(*buildings.by_id(kGround), tx, ty, 0, 0).ok());
            }
        }
        map.capture_ground();
        sim::WorldIsland islet{assets::IslandHeader{}, std::move(map), x, y};
        islet.header.number = static_cast<std::uint8_t>(world.islands().size());
        islet.header.width = 5;
        islet.header.height = 5;
        REQUIRE(world.add_island(std::move(islet)).ok());
    }

    /// An island of `w` x `h` tiles at (x, y): ground with a forest, a beach at its east and sea
    /// beyond it, as the large one; its index.
    std::uint16_t add_coast_island(std::uint32_t x, std::uint32_t y, std::int32_t w, std::int32_t h) {
        sim::IslandMap map(static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h));
        for (std::int32_t ty = 0; ty < h; ++ty) {
            for (std::int32_t tx = 0; tx < w; ++tx) {
                const std::uint32_t id = tx > w - 4                     ? kSea
                                         : tx == w - 4                  ? kBeach
                                         : tx >= w - 24 && tx <= w - 10 ? kTree
                                                                        : kGround;
                REQUIRE(map.place(*buildings.by_id(id), tx, ty, id == kBeach ? 3 : 0, 0).ok());
            }
        }
        map.capture_ground();
        sim::WorldIsland island{assets::IslandHeader{}, std::move(map), x, y};
        const auto index = static_cast<std::uint16_t>(world.islands().size());
        island.header.number = static_cast<std::uint8_t>(index);
        island.header.width = static_cast<std::uint8_t>(w);
        island.header.height = static_cast<std::uint8_t>(h);
        island.header.fertility = 0xFFFFFFFFU;
        REQUIRE(world.add_island(std::move(island)).ok());
        return index;
    }

    void food_port(std::uint16_t island, std::uint16_t x, unsigned residents) {
        sim::City c;
        c.owner = kComputer;
        c.island = island;
        c.index = 0;
        c.warehouse_x = x;
        c.warehouse_y = 10;
        c.inhabitants = {residents};
        c.ensure_ware(assets::ware::kFood);
        world.add_city(c);
        REQUIRE(world.island(island).map.place(*buildings.by_id(kKontor), x, 10, 0, 0, kComputer, 0).ok());
    }

    sim::Ship& add_ship(sim::PlayerId owner, std::uint32_t x, std::uint32_t y) {
        sim::Ship s = sim::make_ship("Ship", x, y, kShipFigure, owner, 2);
        s.cargo.resize(4);
        world.add_ship(s);
        return world.ships().back();
    }

    [[nodiscard]] std::size_t cities_of(sim::PlayerId owner) const {
        return static_cast<std::size_t>(std::count_if(world.cities().begin(), world.cities().end(),
                                                      [&](const sim::City& c) { return c.owner == owner; }));
    }
};

/// Ticks until `done` holds or `ms` of game time have passed; whether `done` held.
template <class F>
bool run_until(sim::Simulation& s, std::uint32_t ms, F&& done) {
    for (std::uint32_t t = 0; t < ms; t += sim::Simulation::kTickMs) {
        s.tick();
        if (done()) {
            return true;
        }
    }
    return false;
}

void run(sim::Simulation& s, std::uint32_t ms) {
    for (std::uint32_t t = 0; t < ms; t += sim::Simulation::kTickMs) {
        s.tick();
    }
}

bool same(const std::vector<sim::ComputerPlayers::View>& a, const std::vector<sim::ComputerPlayers::View>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto& x = a[i];
        const auto& y = b[i];
        if (x.player != y.player || x.cities != y.cities || x.max_stage != y.max_stage || x.score != y.score ||
            x.settling != y.settling || x.settle_failed != y.settle_failed || x.stack != y.stack ||
            x.plans.size() != y.plans.size()) {
            return false;
        }
        for (std::size_t k = 0; k < x.plans.size(); ++k) {
            const auto& p = x.plans[k];
            const auto& q = y.plans[k];
            if (p.island != q.island || p.city != q.city || p.stage != q.stage || p.flags != q.flags ||
                p.slots != q.slots) {
                return false;
            }
        }
    }
    return true;
}

/// A pirate slot behind the natives (slot 4).
void add_pirates(Game& g) {
    std::vector<sim::Player> players = g.world.players();
    players.push_back(sim::Player{});
    sim::make_neutral(players.back(), sim::faction::kPirates);
    g.world.set_players(players);
}

/// Runs until the computer has founded its city, then `ms` more.
void found_city(Game& g, sim::Simulation& s, std::uint32_t ms = 1'000) {
    REQUIRE(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
    run(s, ms);
}

bool remembers(const sim::World& world, sim::PlayerId who, sim::DiplomacyEventType type, sim::PlayerId partner) {
    const auto& events = world.diplomacy().events(who);
    return std::any_of(events.begin(), events.end(),
                       [&](const sim::DiplomacyEvent& e) { return e.type == type && e.partner == partner; });
}

std::vector<std::uint8_t> saved(const sim::ComputerPlayers& ai) {
    annokit::core::ByteWriter out;
    ai.save(out);
    return out.take();
}

}  // namespace

TEST_CASE("ai: a computer with a ship founds a city through a build order") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    const std::uint32_t ship = g.world.ships().front().id;
    bool directed = false;
    const bool founded = run_until(s, 600'000, [&] {
        directed = directed || s.computers().directs(ship);
        return g.cities_of(kComputer) != 0;
    });
    REQUIRE(founded);
    CHECK(directed);  // the ship sailed under the computer's command
    CHECK(!s.computers().directs(ship));
    const sim::City* city = nullptr;
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            city = &c;
        }
    }
    REQUIRE(city != nullptr);
    CHECK(city->island == 1);
    REQUIRE(city->warehouse_x.has_value());
    REQUIRE(city->warehouse_y.has_value());
    // A Kontor at the coast, its warehouse.
    const sim::MapCell& at = g.world.islands()[1].map.top(*city->warehouse_x, *city->warehouse_y);
    const assets::BuildingType* kontor = g.buildings.by_sprite(at.sprite);
    REQUIRE(kontor != nullptr);
    CHECK(kontor->id == kKontor);
    CHECK(at.owner == kComputer);
    // Built like a player's Kontor: the game reports the new city.
    bool reported = false;
    for (const auto& e : s.take_construction_events()) {
        reported = reported || (e.kind == sim::ConstructionEvent::Kind::CityFounded && e.island == 1);
    }
    CHECK(reported);
    const auto view = s.computers().view();
    REQUIRE(view.size() == 1);
    CHECK(view[0].player == kComputer);
    CHECK(view[0].cities == 1);
    CHECK(!view[0].settling);
}

TEST_CASE("ai: an improved computer upgrades its shipyard after its home city changes") {
    for (const bool classic : {false, true}) {
        for (const bool has_yard : {false, true}) {
            for (const bool home_at_yard : {false, true}) {
                Game g;
                g.buildings = make_buildings(
                    "  @Nummer: 13\n  Id: 22115\n  Kind: 36\n  Gfx: 40\n  Size: 3, 2\n"
                    "  Objekt: HAUS_PRODTYP\n    Kind: 14\n  EndObj\n"
                    "  @Nummer: 14\n  Id: 22111\n  Kind: 36\n  Gfx: 50\n  Size: 4, 3\n"
                    "  Objekt: HAUS_PRODTYP\n    Kind: 14\n  EndObj\n"
                    "  Objekt: HAUS_BAUKOST\n    Money: 2800\n  EndObj\n");
                for (std::uint16_t island : {std::uint16_t{0}, std::uint16_t{1}}) {
                    sim::City c;
                    c.island = island;
                    c.owner = kComputer;
                    g.world.add_city(c);
                }
                if (has_yard) {
                    REQUIRE(g.world.island(1).map.place(*g.buildings.by_id(22115), 20, 20, 0, 0, kComputer, 0).ok());
                }
                sim::Balance balance = g.world.balance();
                balance.computer_orders = {{sim::ComputerList::Aristocrats2, {{sim::ComputerNeed::Kind::Shipyard}}}};
                g.world.set_balance(balance);
                sim::Rules rules;
                rules.bugs.classic_ai = classic;
                sim::Simulation s(g.world, g.buildings, g.figures, rules);
                sim::ai::State state;
                state.initialised = true;
                sim::ai::AiPlayer p;
                p.player = kComputer;
                p.cities = p.surveyed = 2;
                p.has_city = true;
                p.island = 1;
                p.home_valid = true;
                p.home_island = home_at_yard ? 1 : 0;
                p.yard_valid = has_yard;
                p.yard_island = 1;
                p.yard_x = p.yard_y = 20;
                p.present[sim::ai::kSlotShipyard] = has_yard;
                p.stack = {sim::ai::kDevelop};
                p.budget = 1;
                sim::ai::CityPlan plan;
                plan.island = 1;
                plan.stage = sim::ai::stage::kAristocrats2;
                plan.slots[sim::ai::kSlotWebstube].count = 1;
                plan.slots[sim::ai::kSlotShipyard].count = has_yard ? 1 : 0;
                p.plans.push_back(plan);
                state.players.push_back(p);
                sim::ai::Engine engine(s, state);
                engine.tick(50);
                const auto& after = state.players.front();
                const bool should_build = home_at_yard || (has_yard && !classic);
                const std::uint8_t task = has_yard && classic ? sim::ai::kShipyardUpgrade : sim::ai::kShipyard;
                CHECK((std::find(after.stack.begin(), after.stack.end(), task) != after.stack.end()) == should_build);
                if (should_build) {
                    CHECK(after.search.building == 22111);
                    CHECK(after.reserved.island == 1);
                    CHECK(after.reserved.money == 2800);
                }
                CHECK(after.home_island == p.home_island);
                if (has_yard) {
                    const auto yard = sim::building_at(g.world, g.buildings, 1, {20, 20});
                    REQUIRE(yard.has_value());
                    CHECK(yard->type->id == 22115);
                }
            }
        }
    }
}

TEST_CASE("ai: an improved computer's shipyard keeps off its roads, the original's builds over them") {
    for (const bool classic : {false, true}) {
        struct {
            assets::BuildingTable buildings;
            assets::FigureTable figures = make_figures();
            sim::World world{120, 150};
        } g;
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 22115\n  Kind: 36\n  Gfx: 40\n  Size: 2, 3\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 14\n    Radius: 60\n    Figurnr: 80\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Money: 100\n  EndObj\n");
        g.figures = make_figures("  Nummer: 80\n  Blocknr: 3\n  Speed: 300\n  Speedtyp: 2\n  Rotate: 8\n  Gfx: 496\n");
        // An island 40 x 60: ground, a beach facing east (column 36), sea beyond; all of it the
        // computer's city. A road along the beach (column 35, rows 8..40), the only way to a mine,
        // and a spur ending two tiles short of the beach (row 50).
        sim::IslandMap map(40, 60);
        for (std::int32_t y = 0; y < 60; ++y) {
            for (std::int32_t x = 0; x < 40; ++x) {
                const std::uint32_t id = x > 36 ? kSea : x == 36 ? kBeach : kGround;
                REQUIRE(map.place(*g.buildings.by_id(id), x, y, id == kBeach ? 3 : 0, 0).ok());
            }
        }
        map.capture_ground();
        for (std::uint32_t y = 0; y < 60; ++y) {
            for (std::uint32_t x = 0; x < 40; ++x) {
                map.set_city(x, y, 0, kComputer);
            }
        }
        std::vector<std::pair<std::int32_t, std::int32_t>> road;
        for (std::int32_t y = 8; y <= 40; ++y) {
            road.emplace_back(35, y);
        }
        for (std::int32_t x = 20; x <= 33; ++x) {
            road.emplace_back(x, 50);
        }
        for (const auto& [x, y] : road) {
            REQUIRE(map.place(*g.buildings.by_id(20401), x, y, 0, 0, kComputer, 0).ok());
        }
        sim::WorldIsland island{assets::IslandHeader{}, std::move(map), 30, 20};
        island.header.width = 40;
        island.header.height = 60;
        REQUIRE(g.world.add_island(std::move(island)).ok());
        std::vector<sim::Player> players(4);
        players[kHuman].role = sim::PlayerRole::Human;
        players[kComputer].role = sim::PlayerRole::Computer;
        players[kComputer].money = 10000;
        sim::make_neutral(players[kTrader], sim::faction::kTrader);
        sim::make_neutral(players[kNatives], sim::faction::kNatives);
        g.world.set_players(players);
        sim::City c;
        c.island = 0;
        c.owner = kComputer;
        g.world.add_city(c);
        REQUIRE(g.world.island(0).map.place(*g.buildings.by_id(kKontor), 35, 2, 3, 0, kComputer, 0).ok());
        g.world.city(0, 0)->warehouse_x = 35;
        g.world.city(0, 0)->warehouse_y = 2;
        sim::Balance balance = g.world.balance();
        balance.computer_orders = {{sim::ComputerList::Aristocrats2, {{sim::ComputerNeed::Kind::Shipyard}}}};
        g.world.set_balance(balance);
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::ai::State state;
        state.initialised = true;
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.cities = p.surveyed = 1;
        p.has_city = true;
        p.home_valid = true;
        p.stack = {sim::ai::kDevelop, sim::ai::kLayout};
        p.budget = 1;
        sim::ai::CityPlan plan;
        plan.stage = sim::ai::stage::kAristocrats2;
        plan.slots[sim::ai::kSlotWebstube].count = 1;
        p.plans.push_back(plan);
        state.players.push_back(p);
        sim::ai::Engine engine(s, state);
        for (std::uint32_t t = 0; t < 2000 && !state.players.front().yard_valid; t += 10) {
            engine.tick(10);
        }
        const auto& after = state.players.front();
        REQUIRE(after.yard_valid);
        std::size_t lost = 0;
        for (const auto& [x, y] : road) {
            const auto t = sim::building_at(g.world, g.buildings, 0, {x, y});
            lost += !t || t->type == nullptr || t->type->kind != assets::kind::kRoad ? 1U : 0U;
        }
        CHECK((lost != 0) == classic);
    }
}

TEST_CASE("ai: a computer founds its first city on the island the scenario chose, the search passes it over") {
    // A small island of some 800 tiles of land: the search wants 1800 and takes the large one;
    // chosen by the scenario, the computer founds on it. The choice is spent then.
    for (const bool improved : {false, true}) {
        for (const bool chosen : {false, true}) {
            Game g;
            const std::uint16_t small = g.add_coast_island(40, 72, 50, 17);
            if (chosen) {
                g.world.player(kComputer)->first_island = sim::FirstIsland::Fixed;
                g.world.player(kComputer)->first_island_number = g.world.islands()[small].header.number;
            }
            sim::Rules rules;
            rules.bugs.classic_ai = !improved;
            rules.reveal_resources = true;
            sim::Simulation s(g.world, g.buildings, g.figures, rules);
            REQUIRE(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
            for (const sim::City& c : g.world.cities()) {
                if (c.owner == kComputer) {
                    CHECK(c.island == (chosen ? small : 1));
                }
            }
            CHECK(g.world.players()[kComputer].first_island == sim::FirstIsland::Original);
        }
    }
}

TEST_CASE("ai: a first island chosen that cannot take a city, or drawn at random, still ends in a city") {
    // The islet (25 tiles) is too small even for the least the search ends with: the computer
    // searches as always. At random it draws among the islands free for a first city.
    for (const sim::FirstIsland choice :
         {sim::FirstIsland::Fixed, sim::FirstIsland::AtRandom, sim::FirstIsland::LargeAtRandom}) {
        Game g;
        g.world.player(kComputer)->first_island = choice;
        g.world.player(kComputer)->first_island_number = g.world.islands()[0].header.number;
        sim::Simulation s(g.world, g.buildings, g.figures);
        REQUIRE(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
        for (const sim::City& c : g.world.cities()) {
            if (c.owner == kComputer) {
                CHECK(c.island == 1);
            }
        }
        CHECK(g.world.players()[kComputer].first_island == sim::FirstIsland::Original);
    }
}

namespace {

/// A new game nobody gave its computer a character in, and what it was dealt before its first city.
struct FreshStart {
    std::uint64_t seed = 0;
    bool industrialists = true;
    std::uint8_t dealt = 0;
    bool reloads = false;  // its state goes through a save with the character, before the city
};

enum class CapitalCrop { BothFertile, OnlyFirstFertile, RequireSpice };

/// The island the computer of `character` founds its first city on from its ship, in a world of
/// 200 x 120 tiles of sea with two coast islands 100 rows high at (10, 10) and (100, 10), `widths`
/// wide. Each has two mountains (3 x 3 rock, three slopes south of it) a quarry takes; `ore` puts
/// an ore vein into the first mountain of the island with that index.
/// With `fresh` the game deals the character itself.
std::uint16_t first_city_island(std::uint8_t character, std::array<std::int32_t, 2> widths, std::uint16_t ore,
                                FreshStart* fresh = nullptr, CapitalCrop crop = CapitalCrop::BothFertile) {
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 22201\n  Kind: 15\n  Gfx: 40\n  Size: 3, 3\n"
        "  @Nummer: 14\n  Id: 22302\n  Kind: 31\n  Gfx: 50\n  Size: 1, 1\n");
    const std::vector<sim::Player> players = g.world.players();
    g.world = sim::World{200, 120};
    g.world.set_players(players);
    g.add_ship(kComputer, 195, 60);
    for (const std::uint32_t x : {10U, 100U}) {
        const std::uint16_t i = g.add_coast_island(x, 10, widths[x == 10 ? 0 : 1], 100);
        sim::IslandMap& map = g.world.island(i).map;
        for (const std::int32_t my : {10, 30}) {
            REQUIRE(map.place(*g.buildings.by_id(22201), 0, my, 0, 0).ok());
            for (std::int32_t sx = 0; sx <= 2; ++sx) {
                REQUIRE(map.place(*g.buildings.by_id(22302), sx, my + 3, 0, 0).ok());
            }
        }
        if (i == ore) {
            assets::IslandHeader::Deposit vein;
            vein.ware = assets::ware::kOre;
            vein.x = 0;
            vein.y = 10;
            vein.amount = 100;
            g.world.island(i).header.deposits.push_back(vein);
        }
    }
    if (crop != CapitalCrop::BothFertile) {
        g.world.island(1).header.fertility = 0;
    }
    if (crop == CapitalCrop::RequireSpice) {
        auto balance = g.world.balance();
        const auto first = sim::default_order(sim::ComputerList::FirstCrops);
        balance.computer_orders = {{sim::ComputerList::FirstCrops, {first[kComputer]}}};
        g.world.set_balance(balance);
    }
    sim::Rules rules;
    rules.bugs.classic_ai = false;
    rules.reveal_resources = true;
    if (fresh != nullptr) {
        rules.industrialists = fresh->industrialists;
        g.world.reseed(fresh->seed);
    }
    sim::Simulation s(g.world, g.buildings, g.figures, rules);
    const auto dealt = [&] {
        for (const auto& v : s.computers().view()) {
            if (v.player == kComputer) {
                return v.character;
            }
        }
        return std::uint8_t{0};
    };
    if (fresh == nullptr) {
        REQUIRE(s.computers().set_character(kComputer, character));
    } else if (run_until(s, 600'000, [&] { return dealt() != 0 || g.cities_of(kComputer) != 0; }) &&
               g.cities_of(kComputer) == 0) {
        fresh->dealt = dealt();
        annokit::core::ByteWriter w;
        s.computers().save(w);
        const std::vector<std::uint8_t> bytes = w.take();
        sim::ComputerPlayers copy(s);
        annokit::core::ByteReader in(bytes);
        REQUIRE(copy.load(in, s.computers().state_version()).ok());
        annokit::core::ByteWriter again;
        copy.save(again);
        fresh->reloads = again.take() == bytes;
    }
    REQUIRE(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
    if (fresh != nullptr && fresh->dealt != 0) {
        CHECK(dealt() == fresh->dealt);  // dealt once
    }
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            return c.island;
        }
    }
    return sim::World::kSea;
}

}  // namespace

TEST_CASE(
    "ai: the industrialist's first city from a ship takes the ore island among equal land, the settler as before") {
    // Equal land; the search's order reaches island 0 first, the vein lies on island 1.
    CHECK(first_city_island(sim::ai::character::kSettler, {30, 30}, 1) == 0);
    CHECK(first_city_island(sim::ai::character::kIndustrialist, {30, 30}, 1) == 1);
}

TEST_CASE("ai: the industrialist's first city from a ship leaves a much smaller ore island for more land") {
    // The ore island (26 columns of land) has about 76 % of the other's (34 columns), below the band;
    // the search's order reaches it first.
    CHECK(first_city_island(sim::ai::character::kSettler, {30, 38}, 0) == 0);
    CHECK(first_city_island(sim::ai::character::kIndustrialist, {30, 38}, 0) == 1);
}

TEST_CASE("ai: the Industrialist prefers capital land over its default crop but respects explicit orders") {
    using namespace sim::ai;
    CHECK(first_city_island(character::kIndustrialist, {30, 38}, 1, nullptr, CapitalCrop::OnlyFirstFertile) == 1);
    CHECK(first_city_island(character::kSettler, {30, 38}, 1, nullptr, CapitalCrop::OnlyFirstFertile) == 0);
    CHECK(first_city_island(character::kIndustrialist, {30, 38}, 1, nullptr, CapitalCrop::RequireSpice) == 0);
}

TEST_CASE("ai: a new game deals the characters before the first island, so the industrialist ranks it") {
    using namespace sim::ai;
    // Equal land, the vein on island 1, which only the industrialist's ranking puts first.
    unsigned industrialists = 0;
    unsigned others = 0;
    for (std::uint64_t seed = 1; seed <= 24; ++seed) {
        FreshStart fresh{seed};
        const std::uint16_t island = first_city_island(character::kNone, {30, 30}, 1, &fresh);
        REQUIRE(fresh.dealt != character::kNone);
        CHECK(fresh.reloads);
        FreshStart again{seed};
        CHECK(first_city_island(character::kNone, {30, 30}, 1, &again) == island);
        CHECK(again.dealt == fresh.dealt);
        if (fresh.dealt == character::kIndustrialist) {
            ++industrialists;
            CHECK(island == 1);
            CHECK(first_city_island(character::kIndustrialist, {30, 30}, 1) == island);
        } else {
            ++others;
        }
        // Without Industrialists in the game the character comes with the first strategy, as before.
        FreshStart without{seed, false};
        (void)first_city_island(character::kNone, {30, 30}, 1, &without);
        CHECK(without.dealt == character::kNone);
    }
    CHECK(industrialists != 0);
    CHECK(others != 0);
}

namespace {

struct TimberStart {
    std::uint8_t character = sim::ai::character::kIndustrialist;
    std::uint32_t forester_tools = 2;
    std::int32_t money = 10'000;
    std::uint32_t second_x = 100;
    bool forbidden = false;
};

struct TimberResult {
    std::size_t cities = 0;
    std::uint32_t home = 0;     // foresters
    std::uint32_t outpost = 0;  // of the other island
    std::uint16_t version = 0;
    bool reloads = false;
    bool reloads_older = false;
};

/// The first ten minutes of a computer with one ship and two wooded islands.
TimberResult timber_start(const TimberStart& start) {
    Game g{false, start.money};
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 22001\n  Kind: 14\n  Gfx: 40\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 23\n    Rohstoff: 53\n    Rohmenge: 1\n    Prodmenge: 1\n"
        "    Interval: 20\n    Radius: 3\n    Kosten: 5, 5\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Werkzeug: " +
            std::to_string(start.forester_tools) +
            "\n    Money: 50\n  EndObj\n"
            "  @Nummer: 14\n  Id: 20605\n  Kind: 14\n  Gfx: 50\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 0\n    Radius: 6\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Holz: 3\n  EndObj\n",
        "    Maxlager: 100\n");
    g.buildings.by_id(kKontor)->ware = sim::ware::kAll;
    const std::vector<sim::Player> players = g.world.players();
    g.world = sim::World{500, 120};
    g.world.set_players(players);
    if (start.forbidden) {
        g.world.player(kComputer)->scenario.flags |= sim::scenario_flag::kNoColonies;
    }
    g.add_ship(kComputer, 60, 60);
    g.add_coast_island(10, 10, 40, 100);
    g.add_coast_island(start.second_x, 10, 36, 100);  // the smaller one: the home is island 0
    sim::Rules rules;
    rules.bugs.classic_ai = false;
    rules.reveal_resources = true;
    sim::Simulation s(g.world, g.buildings, g.figures, rules);
    REQUIRE(s.computers().set_character(kComputer, start.character));
    REQUIRE(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
    const std::uint16_t home = g.world.cities().front().island;
    TimberResult out;
    run(s, 480'000);
    const auto foresters = [&](std::uint16_t island) {
        const sim::IslandMap& map = g.world.island(island).map;
        std::uint32_t tiles = 0;
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            for (std::uint32_t x = 0; x < map.width(); ++x) {
                const assets::BuildingType* b = g.buildings.by_sprite(map.top(x, y).sprite);
                tiles += b != nullptr && b->id == 22001 ? 1U : 0U;
            }
        }
        return tiles / 4;  // 2 x 2 tiles each
    };
    out.cities = g.cities_of(kComputer);
    out.home = foresters(home);
    out.outpost = foresters(static_cast<std::uint16_t>(1 - home));
    out.version = s.computers().state_version();
    annokit::core::ByteWriter w;
    s.computers().save(w);
    const std::vector<std::uint8_t> bytes = w.take();
    const auto loads = [&](std::uint16_t version) {
        sim::ComputerPlayers copy(s);
        annokit::core::ByteReader in(bytes);
        if (!copy.load(in, version).ok()) {
            return false;
        }
        annokit::core::ByteWriter again;
        copy.save(again);
        return again.take() == bytes;
    };
    out.reloads = loads(out.version);
    out.reloads_older = loads(27);
    return out;
}

}  // namespace

TEST_CASE("ai: the industrialist's first ship goes on to found a timber outpost, the settler's does not") {
    const TimberResult r = timber_start({});
    CHECK(r.cities == 2);
    CHECK(r.outpost > 1);  // as many as this small island has sites for
    CHECK(r.outpost <= sim::ai::kTimberForesters);
    CHECK(r.home <= 1);  // one of its own at most while the outpost's wood is on its way
    // The stage no older version knows goes through a save, and none of theirs holds it.
    CHECK(r.version == sim::ai::kStateWithTimber);
    CHECK(r.reloads);
    CHECK(!r.reloads_older);
    for (const std::uint8_t other : {sim::ai::character::kSettler, sim::ai::character::kTrader}) {
        TimberStart start;
        start.character = other;
        const TimberResult o = timber_start(start);
        CHECK(o.cities == 1);
        CHECK(o.home != 0);
        CHECK(o.version < 27);
        CHECK(o.reloads);
    }
}

TEST_CASE("ai: an industrialist without the means for two cities, or no island near, keeps its home") {
    TimberStart scarce;
    scarce.forester_tools = 12;  // five take more than the ship brought
    TimberStart poor;
    poor.money = 1000;  // the running costs of the budget's 30 minutes take more
    TimberStart far;
    far.second_x = 400;
    TimberStart forbidden;
    forbidden.forbidden = true;
    for (const TimberStart& start : {scarce, poor, far, forbidden}) {
        const TimberResult r = timber_start(start);
        CHECK(r.cities == 1);
        CHECK(r.home != 0);
        CHECK(r.version == sim::ai::kStateWithIndustrialist);
    }
}

TEST_CASE("ai: an improved computer sails out to explore before it founds, the original's knows every island") {
    // Nothing is discovered at the start. The improved computer's ship sails into the rectangle of
    // an island, discovers it and explores its crops (the first city wants one); the original's
    // computer picks its island from the whole map.
    for (const bool original : {true, false}) {
        Game g;
        sim::Rules rules;
        rules.bugs.classic_ai = original;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        for (const sim::WorldIsland& isl : g.world.islands()) {
            REQUIRE(!isl.discovered_by(kComputer));
        }
        REQUIRE(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
        const sim::City* city = nullptr;
        for (const sim::City& c : g.world.cities()) {
            if (c.owner == kComputer) {
                city = &c;
            }
        }
        REQUIRE(city != nullptr);
        if (!original) {
            CHECK(g.world.islands()[city->island].discovered_by(kComputer));
            CHECK(g.world.islands()[city->island].explored_by(kComputer));
        }
    }
}

TEST_CASE("ai: with every island's resources known an improved computer founds as the original's, no trip first") {
    // The setting explores every island for every player from the start: the improved computer
    // knows what the original's knows and picks the same island without a trip first.
    std::uint64_t when[2] = {0, 0};
    std::uint16_t where[2] = {0, 0};
    for (const bool original : {true, false}) {
        Game g;
        sim::Rules rules;
        rules.bugs.classic_ai = original;
        rules.reveal_resources = true;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        REQUIRE(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
        for (const sim::City& c : g.world.cities()) {
            if (c.owner == kComputer) {
                where[original ? 0 : 1] = c.island;
            }
        }
        when[original ? 0 : 1] = g.world.time_ms();
    }
    CHECK(where[0] == where[1]);
    // The improved computer's own gold rules may cost it a moment, an exploring trip would cost a minute.
    CHECK(when[1] < when[0] + 5'000);
}

TEST_CASE("ai: a ship whose goods do not fit into the full home warehouse does not lie there for good") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s, 30'000);
    sim::City* home = nullptr;
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            home = g.world.city(c.island, c.index);
        }
    }
    REQUIRE(home != nullptr);
    sim::Ship& ship = g.world.ships().front();
    REQUIRE(ship.owner == kComputer);
    // At the Kontor: on the first sea tile east of it (the island lies at 30, 20; sea from x 47).
    const sim::WorldIsland& isl = g.world.islands()[home->island];
    ship.place(isl.x + 48, isl.y + *home->warehouse_y);
    REQUIRE(sim::building_in_reach(g.world, g.buildings, home->island, *home->warehouse_x, *home->warehouse_y, ship.x,
                                   ship.y));
    // Nothing else to do but this: a hold of a ware the warehouse is full of (S-097: it stays on board).
    const std::uint8_t ware = g.buildings.materials().tools;
    home->ensure_ware(ware);
    home->goods[ware] = home->capacity;
    ship.route = sim::TradeRoute{};
    ship.target = sim::Target{};
    for (sim::CargoSlot& slot : ship.cargo) {
        slot = sim::CargoSlot{};
    }
    ship.cargo[0] = sim::CargoSlot{ware, 10 * 32, 0};
    const std::uint32_t id = ship.id;
    // Every 10 s the computer looks at its ships; before, it tried to unload on every look.
    const bool sails = run_until(s, 60'000, [&] {
        const sim::Ship* now = g.world.ship(id);
        return now != nullptr && (now->route.active || !now->target.empty());
    });
    CHECK(sails);
    CHECK(g.world.ship(id)->load(ware) == 10 * 32);  // nothing thrown away
}

TEST_CASE("ai: a ship home at a further Kontor of its city unloads there (Rules::more_kontors)") {
    // A computer's city with a second Kontor (a human's city a computer took over, the seat left):
    // the order home arrives at either port, and the supply unloads at either into the one warehouse.
    Game g;
    sim::Rules rules;
    rules.more_kontors = true;
    sim::Simulation s(g.world, g.buildings, g.figures, rules);
    found_city(g, s, 30'000);
    sim::City* home = nullptr;
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            home = g.world.city(c.island, c.index);
        }
    }
    REQUIRE(home != nullptr);
    sim::IslandMap& map = g.world.island(home->island).map;
    const sim::MapCell first = map.top(*home->warehouse_x, *home->warehouse_y);
    const assets::BuildingType* kontor = g.buildings.by_sprite(first.sprite);
    REQUIRE(kontor != nullptr);
    // The further Kontor on the same coast, 6 rows south, in the city.
    const std::uint32_t fx = *home->warehouse_x;
    const std::uint32_t fy = *home->warehouse_y + 6U;
    REQUIRE(map.top(fx, fy).city == home->index);
    REQUIRE(map.place(*kontor, static_cast<std::int32_t>(fx), static_cast<std::int32_t>(fy), first.rotation, 0,
                      kComputer, home->index)
                .ok());
    REQUIRE(sim::city_kontors(g.world, g.buildings, *home).size() == 2);
    // A loaded ship in reach of the further Kontor only.
    sim::Ship& ship = g.world.ships().front();
    REQUIRE(ship.owner == kComputer);
    const sim::WorldIsland& isl = g.world.islands()[home->island];
    ship.place(isl.x + 48, isl.y + fy + 3);
    REQUIRE(sim::building_in_reach(g.world, g.buildings, home->island, fx, fy, ship.x, ship.y));
    REQUIRE(!sim::building_in_reach(g.world, g.buildings, home->island, *home->warehouse_x, *home->warehouse_y, ship.x,
                                    ship.y));
    const std::uint8_t ware = g.buildings.materials().tools;
    home->ensure_ware(ware);
    home->goods[ware] = 0;
    ship.route = sim::TradeRoute{};
    ship.target = sim::Target{};
    ship.motion = sim::ShipMotion{};  // lying there, not on the way somewhere
    for (sim::CargoSlot& slot : ship.cargo) {
        slot = sim::CargoSlot{};
    }
    ship.cargo[0] = sim::CargoSlot{ware, 10 * 32, 0};
    const std::uint32_t id = ship.id;
    // Unloaded where it lies: it never sails on to the first Kontor for it.
    bool at_first = false;
    CHECK(run_until(s, 60'000, [&] {
        const sim::Ship& now = *g.world.ship(id);
        at_first = at_first || sim::building_in_reach(g.world, g.buildings, home->island, *home->warehouse_x,
                                                      *home->warehouse_y, now.x, now.y);
        return now.load(ware) == 0;
    }));
    CHECK(!at_first);
    CHECK(g.world.city(home->island, home->index)->goods[ware] >= 10 * 32);
}

TEST_CASE("ai: a computer's ship under the white flag gets its next job, which strikes the flag") {
    // A ship a pirate plundered keeps its white flag; the original's pickers do not look at the flag
    // (the original tests the wrong bit), so the next job sails it on.
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s, 30'000);
    sim::City* home = nullptr;
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            home = g.world.city(c.island, c.index);
        }
    }
    REQUIRE(home != nullptr);
    sim::Ship& ship = g.world.ships().front();
    REQUIRE(ship.owner == kComputer);
    const sim::WorldIsland& isl = g.world.islands()[home->island];
    ship.place(isl.x + 48, isl.y + *home->warehouse_y);
    const std::uint8_t ware = g.buildings.materials().tools;
    home->ensure_ware(ware);
    home->goods[ware] = home->capacity;
    ship.route = sim::TradeRoute{};
    ship.target = sim::Target{};
    for (sim::CargoSlot& slot : ship.cargo) {
        slot = sim::CargoSlot{};
    }
    ship.cargo[0] = sim::CargoSlot{ware, 10 * 32, 0};
    ship.held = true;
    const std::uint32_t id = ship.id;
    const bool sails = run_until(s, 60'000, [&] {
        const sim::Ship* now = g.world.ship(id);
        return now != nullptr && (now->route.active || !now->target.empty());
    });
    CHECK(sails);
    CHECK(!g.world.ship(id)->held);
}

TEST_CASE("ai: an improved computer's ship that surrendered and was never plundered strikes its flag and sails on") {
    // Feedback 19 (K10): the surrender stops the ship but keeps its order's target; without a plunder
    // the ship looked under way to every picker and kept its white flag for good.
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s, 30'000);
    sim::City* home = nullptr;
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            home = g.world.city(c.island, c.index);
        }
    }
    REQUIRE(home != nullptr);
    sim::Ship& ship = g.world.ships().front();
    REQUIRE(ship.owner == kComputer);
    const sim::WorldIsland& isl = g.world.islands()[home->island];
    ship.place(isl.x + 48, isl.y + *home->warehouse_y);
    ship.route = sim::TradeRoute{};
    ship.target = sim::Target::city_of(home->island, home->index);
    ship.motion.path.clear();
    ship.motion.path_index = 0;
    ship.held = true;
    const std::uint32_t id = ship.id;
    CHECK(run_until(s, 60'000, [&] {
        const sim::Ship* now = g.world.ship(id);
        return now != nullptr && !now->held;
    }));
}

TEST_CASE("ai: the original's computer players (Rules::bugs.classic_ai) found their city too") {
    Game g;
    sim::Rules rules;
    rules.bugs.classic_ai = true;
    sim::Simulation s(g.world, g.buildings, g.figures, rules);
    CHECK(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
}

TEST_CASE("ai: with further Kontors (Rules::more_kontors) a computer founds its city from its ship") {
    // The site search takes the sites the build menu refuses (FoundFromShip): the ship founds there.
    Game g;
    sim::Rules rules;
    rules.more_kontors = true;
    sim::Simulation s(g.world, g.buildings, g.figures, rules);
    REQUIRE(g.world.more_kontors());
    REQUIRE(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
    const sim::City* city = nullptr;
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            city = &c;
        }
    }
    REQUIRE(city != nullptr);
    REQUIRE(city->warehouse_x.has_value());
    const sim::MapCell& at = g.world.islands()[city->island].map.top(*city->warehouse_x, *city->warehouse_y);
    const assets::BuildingType* kontor = g.buildings.by_sprite(at.sprite);
    REQUIRE(kontor != nullptr);
    CHECK(kontor->id == kKontor);
}

namespace {

/// Rules::more_kontors: a computer's city on a long island of 40 x 110 tiles, its land the whole
/// island, the beach at column 36 facing east, its Kontor (level `level`) at the north end, a market
/// and a producer from row `row` on (by default at the south end, far by sea from the Kontor).
struct LongCity {
    assets::BuildingTable buildings = make_buildings(
        "  @Nummer: 13\n  Id: 22103\n  Kind: 35\n  Gfx: 30\n  Size: 2, 3\n  Strandflg: 1\n  PlaceFlg: 1\n"
        "  KreuzBase: 13\n  Ausbauflg: 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Radius: 8\n    Maxlager: 30\n  EndObj\n"
        "  @Nummer: 14\n  Id: 20809\n  Kind: 14\n  Gfx: 40\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 8\n  EndObj\n"
        "  @Nummer: 15\n  Id: 20990\n  Kind: 14\n  Gfx: 50\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Ware: 53\n  EndObj\n"
        "  @Nummer: 16\n  Id: 20803\n  Kind: 14\n  Gfx: 60\n  Size: 2, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 18\n    Radius: 8\n  EndObj\n"
        "  @Nummer: 17\n  Id: 20605\n  Kind: 14\n  Gfx: 70\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 0\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Holz: 2\n  EndObj\n"
        "  @Nummer: 18\n  Id: 20621\n  Kind: 14\n  Gfx: 80\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 1\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Holz: 3\n    Werkzeug: 1\n  EndObj\n"
        "  @Nummer: 19\n  Id: 20701\n  Kind: 14\n  Gfx: 90\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 23\n    Rohstoff: 53\n    Rohmenge: 1\n"
        "    Prodmenge: 1\n    Maxlager: 4\n    Interval: 20\n    Radius: 5\n  EndObj\n"
        "  @Nummer: 20\n  Id: 20805\n  Kind: 14\n  Gfx: 400\n  Size: 4, 3\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 19\n    Radius: 21\n  EndObj\n"
        "  @Nummer: 21\n  Id: 20807\n  Kind: 14\n  Gfx: 1000\n  Size: 2, 3\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 17\n    Radius: 12\n  EndObj\n"
        "  @Nummer: 22\n  Id: 20821\n  Kind: 14\n  Gfx: 1100\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 23\n    Radius: 12\n  EndObj\n"
        "  @Nummer: 23\n  Id: 20817\n  Kind: 14\n  Gfx: 1200\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 22\n    Radius: 16\n  EndObj\n"
        "  @Nummer: 24\n  Id: 20811\n  Kind: 14\n  Gfx: 1300\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 26\n    Radius: 15\n  EndObj\n"
        "  @Nummer: 25\n  Id: 20819\n  Kind: 14\n  Gfx: 1400\n  Size: 3, 3\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 24\n    Radius: 15\n  EndObj\n"
        "  @Nummer: 26\n  Id: 20841\n  Kind: 14\n  Gfx: 1500\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 25\n    Radius: 16\n  EndObj\n"
        "  @Nummer: 27\n  Id: 20813\n  Kind: 14\n  Gfx: 1600\n  Size: 4, 3\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 20\n    Radius: 20\n  EndObj\n"
        "  @Nummer: 28\n  Id: 20815\n  Kind: 14\n  Gfx: 1700\n  Size: 3, 3\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 21\n    Radius: 20\n  EndObj\n"
        "  @Nummer: 29\n  Id: 20801\n  Kind: 14\n  Gfx: 1800\n  Size: 6, 4\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 19\n    Radius: 24\n  EndObj\n"
        // Corn, ripe and withered: a crop, which not every ground bears.
        "  @Nummer: 30\n  Id: 20652\n  Kind: 10\n  Gfx: 2000\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 45\n  EndObj\n"
        "  @Nummer: 31\n  Id: 20653\n  Kind: 10\n  Gfx: 2001\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n    Doerrflg: 1\n  EndObj\n");
    assets::FigureTable figures = make_figures();
    sim::World world{120, 150};

    explicit LongCity(std::uint32_t level = 2, std::int32_t row = 88) {
        sim::IslandMap map(40, 110);
        for (std::int32_t y = 0; y < 110; ++y) {
            for (std::int32_t x = 0; x < 40; ++x) {
                const std::uint32_t id = x > 36 ? kSea : x == 36 ? kBeach : kGround;
                REQUIRE(map.place(*buildings.by_id(id), x, y, id == kBeach ? 3 : 0, 0).ok());
            }
        }
        map.capture_ground();
        for (std::uint32_t y = 0; y < 110; ++y) {
            for (std::uint32_t x = 0; x <= 36; ++x) {
                map.set_city(x, y, 0, kComputer);
            }
        }
        sim::WorldIsland island{assets::IslandHeader{}, std::move(map), 30, 20};
        island.header.width = 40;
        island.header.height = 110;
        REQUIRE(world.add_island(std::move(island)).ok());
        std::vector<sim::Player> players(4);
        players[kHuman].role = sim::PlayerRole::Human;
        players[kComputer].role = sim::PlayerRole::Computer;
        players[kComputer].money = 10000;
        sim::make_neutral(players[kTrader], sim::faction::kTrader);
        sim::make_neutral(players[kNatives], sim::faction::kNatives);
        world.set_players(players);
        world.set_more_kontors(true);
        sim::City c;
        c.island = 0;
        c.index = 0;
        c.owner = kComputer;
        world.add_city(c);
        place(level >= 2 ? 22103U : kKontor, 35, 2, 3);
        world.city(0, 0)->warehouse_x = 35;
        world.city(0, 0)->warehouse_y = 2;
        for (const std::uint8_t ware : {buildings.materials().tools, buildings.materials().wood}) {
            world.city(0, 0)->ensure_ware(ware);
            world.city(0, 0)->goods[ware] = 20 * 32;
        }
        place(20809, 32, row);
        place(20990, 30, row + 6);
    }
    void place(std::uint32_t id, std::int32_t x, std::int32_t y, std::uint8_t rotation = 0) {
        REQUIRE(world.island(0).map.place(*buildings.by_id(id), x, y, rotation, 0, kComputer, 0).ok());
    }
    void prepare_district(unsigned houses = sim::ai::kDistrictHouses) {
        for (int x = 16; x <= 34; ++x) {
            place(20411, x, 82);
            place(20411, x, 87);
        }
        sim::Production market;
        market.x = 32;
        market.y = 88;
        world.set_production(market);
        for (std::uint16_t i = 0; i < houses; ++i) {
            sim::House h;
            h.x = 2 * (i % 8);
            h.y = static_cast<std::uint16_t>(20 + 2 * (i / 8));
            h.city = 0;
            place(20605, h.x, h.y);
            world.add_house(h);
        }
    }
    sim::ai::AiPlayer player() const {
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.island = 0;
        p.city = 0;
        p.has_city = true;
        p.budget = 10;
        return p;
    }
};

}  // namespace

namespace o1602::sim::ai {

struct SupplyTest {
    static bool search_public(Engine& engine, AiPlayer& p) { return engine.search_public(p); }
    static bool need(Engine& engine, AiPlayer& p, std::uint8_t slot, std::uint32_t n) {
        return engine.need(p, slot, n);
    }
    static bool timber_covers(const Engine& engine, const AiPlayer& p, const City& home) {
        return engine.timber_covers(p, home, p.plans.front());
    }
    static void check(Engine& engine, World& world, std::uint8_t ware) {
        const auto rate = [&] { return engine.supply(*world.city(0, 0), ware); };
        engine.m_in_tick = true;
        CHECK(rate() == 5);
        CHECK(rate() == 5);
        CHECK(engine.m_supply.size() == 1);
        // Even a rejected command must discard the previous reading.
        (void)engine.execute(ShipOrder{});
        CHECK(engine.m_supply.empty());
        world.productions().back().produced = 7;
        CHECK(rate() == 7);
        engine.m_in_tick = false;
        world.productions().back().produced = 9;
        CHECK(rate() == 9);
        engine.tick(50);
        CHECK(engine.m_supply.empty());
    }
    static bool saving_for_mine(Engine& engine, const AiPlayer& p, const City& c, const CityPlan& r) {
        return engine.saving_for_mine(p, c, r);
    }
    static void material_lock(Engine& engine, AiPlayer& p, City& c) { engine.material_lock(p, c); }
    static bool tools_first(Engine& engine, AiPlayer& p, const City& c, const CityPlan& r) {
        return engine.tools_first(p, c, r, ComputerList::Main);
    }
    static Commitment colony_bill(const Engine& engine, const AiPlayer& p, std::uint8_t crop) {
        return engine.colony_commitment(p, crop);
    }
    static bool plants(Engine& engine, AiPlayer& p) { return engine.luxury(p, 1, false); }
    static bool develop_district(Engine& engine, AiPlayer& p, const City& c, const CityPlan& r) {
        return engine.develop_district(p, c, r);
    }
    static bool need_station(Engine& engine, AiPlayer& p, std::uint8_t slot) {
        return engine.need_public(p, slot, 1, true);
    }
    static bool need_chapel(Engine& engine, AiPlayer& p) { return engine.need_public(p, kSlotKapelle, 0, true); }
    static const City* growth_capital(const Engine& engine, const AiPlayer& p) { return engine.growth_capital(p); }
    static std::vector<ServiceArea> areas(Engine& engine, AiPlayer& p) { return engine.service_areas(p); }
    /// The plots of the current city's town plan: the centre first, then its blocks.
    static std::vector<ServiceArea> plots(Engine& engine, AiPlayer& p) {
        std::vector<ServiceArea> out;
        if (!engine.service_areas(p).empty()) {
            std::ranges::transform(engine.current_plan(p)->plots, std::back_inserter(out), plot_area);
        }
        return out;
    }
    static void only_block(Engine& engine, AiPlayer& p, std::uint16_t x, std::uint16_t y, bool turned) {
        engine.current_plan(p)->plots = {{x, y, false, turned}};
    }
    static void join_town(Engine& engine, AiPlayer& p) { engine.join_town(p); }
    static std::uint32_t building(const Engine& engine, std::uint8_t slot) {
        return computer_slot(engine.slots(), slot)->building;
    }
    static std::uint8_t task(const Engine& engine, std::uint8_t slot) {
        return computer_slot(engine.slots(), slot)->task;
    }
    static bool shuts_in(const Engine& engine, const AiPlayer& p, std::int32_t x, std::int32_t y) {
        return engine.shuts_in(p, x, y);
    }
    static bool drop_service(Engine& engine, AiPlayer& p, std::int32_t x, std::int32_t y) {
        return engine.drop_replaced_service(p, *engine.current_city(p), *engine.current_plan(p),
                                            engine.tile(p.island, x, y), x, y);
    }
    static bool reclaim(Engine& engine, AiPlayer& p, std::int32_t x, std::int32_t y) {
        return engine.reclaim_industry(p, *engine.current_city(p), *engine.current_plan(p), engine.tile(p.island, x, y),
                                       x, y);
    }
    static bool made_elsewhere(const Engine& engine, const AiPlayer& p, std::uint8_t ware) {
        return engine.made_elsewhere(p, *engine.city(p.island, p.city), ware);
    }
    static std::uint32_t rise_use(const Engine& engine, const City& c, std::uint8_t w) { return engine.rise_use(c, w); }
    static std::uint32_t demand(const Engine& engine, const City& c, std::uint8_t w) { return engine.demand(c, w); }
    static std::uint32_t planned_use(const Engine& engine, const AiPlayer& p, const City& c, std::uint8_t w) {
        return engine.planned_use(p, c, w);
    }
    static std::uint32_t demand_ahead(const Engine& engine, const City& c, std::uint8_t w) {
        return engine.demand_ahead(c, w);
    }
    static bool rise_food_behind(const Engine& engine, const AiPlayer& p, const City& c) {
        return engine.rise_food_behind(p, c);
    }
    static void buy_settings(Engine& engine, AiPlayer& p, City& c, CityPlan& r, std::uint32_t materials = 0,
                             std::uint32_t next_tools = 0) {
        Engine::MaterialBudget budget;
        budget.keep.tools = next_tools;
        budget.forecast.tools = budget.forecast.bricks = materials;
        engine.buy_settings(p, c, r, budget);
    }
    static std::uint32_t partner_spare(Engine& engine, AiPlayer& p, const City& c, std::uint8_t w) {
        return engine.partner_spare(p, c, w);
    }
    static void sell_tools(Engine& engine, AiPlayer& p, City& c, std::uint32_t tools) {
        assets::BuildingType::BuildCost forecast;
        forecast.tools = tools;
        engine.sell_settings(p, c, forecast);
    }
    static std::int32_t net_income(const Engine& engine, const AiPlayer& p) { return engine.net_income(p); }
    static void production_switches(Engine& engine, AiPlayer& p, City& c) { engine.production_switches(p, c); }
    /// The tiles of the current city the sweep would put a wall or gate on now.
    static std::size_t wall_sites(Engine& engine, AiPlayer& p) {
        const City& c = *engine.current_city(p);
        const IslandMap& map = engine.island_of(p.island).map;
        const bool war = engine.at_war_with(p, PlayerRole::Human);
        if (!engine.builds_walls(p, war)) {
            return 0;
        }
        std::size_t n = 0;
        for (std::int32_t y = 0; y < static_cast<std::int32_t>(map.height()); ++y) {
            for (std::int32_t x = 0; x < static_cast<std::int32_t>(map.width()); ++x) {
                const Tile t = engine.tile(p.island, x, y);
                n += t.city == p.city && t.origin && engine.wall_item(p, c, t, x, y, war) ? 1U : 0U;
            }
        }
        return n;
    }
    static void refresh_city(Engine& engine, AiPlayer& p) { engine.refresh_city(p); }
    static void shed_producers(Engine& engine, AiPlayer& p, City& c) { engine.shed_producers(p, c); }
    static bool processing(Engine& engine, AiPlayer& p) { return engine.processing(p); }
    static bool colony_luxury(Engine& engine, AiPlayer& p, const City& c, const CityPlan& r) {
        return engine.colony_luxury(p, c, r, 128);
    }
    static void run_stage(Engine& engine, AiPlayer& p, City& c, CityPlan& r) { engine.run_stage(p, c, r); }
    /// The visit's second pass over an order that asks for `houses` houses.
    static bool grow_houses(Engine& engine, AiPlayer& p, const City& c, const CityPlan& r, std::uint16_t houses) {
        const std::array<StageNeed, 1> order{{{StageNeed::Kind::Houses, 0, houses}}};
        return engine.first_need(p, c, r, engine.player(p).money, order, true);
    }
    static const char* war_supply_gap(Engine& engine, AiPlayer& p) { return engine.war_supply_gap(p); }
    static bool ships_ore(const Engine& engine, const AiPlayer& p, const City& to) {
        std::uint32_t target = 0;
        return std::ranges::count(engine.supply_wares(p, to, &target), assets::ware::kOre) != 0;
    }
    static std::vector<std::uint16_t> first_sites(Engine& engine, AiPlayer& p) {
        return engine.first_site_order(p, false);
    }
    /// What `from` gives the supply runs of `w`, and whether a run brings it to `to` from there.
    static std::uint32_t spare(Engine& engine, AiPlayer& p, const City& from, std::uint8_t w) {
        return engine.city_spare(p, from, w, Engine::kMaterialReserve, Engine::kMinSupplyRun);
    }
    static std::optional<std::size_t> source(Engine& engine, AiPlayer& p, const City& to, std::uint8_t w,
                                             const Ship* ship = nullptr) {
        std::uint32_t pickup = 0;
        return engine.supply_source(p, to, w, &pickup, ship);
    }
    static std::int32_t fleet(Engine& engine, AiPlayer& p) {
        p.fleet_target = 0;
        engine.update_fleet_target(p);
        return p.fleet_target;
    }
    static bool scouts(Engine& engine, AiPlayer& p) { return engine.scouts_first_site(p); }
    static bool takes(Engine& engine, AiPlayer& p, std::uint16_t island, std::uint8_t crop) {
        return engine.colony_island(p, island, crop, kColonyFloor, false);
    }
};

}  // namespace o1602::sim::ai

TEST_CASE("ai: supply expires before a forwarded command and on the next tick") {
    LongCity g;
    g.world.player(kComputer)->role = sim::PlayerRole::Human;
    g.place(20701, 20, 20);
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::Production shop;
    shop.x = shop.y = 20;
    shop.elapsed = 60;
    shop.produced = 5;
    g.world.set_production(shop);
    sim::ai::State state;
    state.initialised = true;
    sim::ai::Engine engine(s, state);
    sim::ai::SupplyTest::check(engine, g.world, g.buildings.materials().wood);
}

TEST_CASE("ai: an Industrialist capital without a vein gets its iron mine from an own city with one") {
    using namespace sim::ai;
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 22401\n  Kind: 34\n  Gfx: 42\n  Size: 1, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 2\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Werkzeug: 10\n  EndObj\n");
    const std::uint16_t capital = 1;
    const auto colony = g.add_coast_island(40, 72, 50, 17);
    g.food_port(capital, 45, 200);
    g.food_port(colony, 45, 100);
    assets::IslandHeader::Deposit vein;
    vein.ware = assets::ware::kOre;
    vein.x = 10;
    vein.y = 5;
    vein.kind = 1;
    vein.amount = 200 * kTon;
    g.world.island(colony).header.deposits.push_back(vein);
    const auto tools = g.buildings.materials().tools;
    auto& home = *g.world.city(capital, 0);
    home.ensure_ware(assets::ware::kOre);
    home.trade.resize(tools + 1U);
    home.trade[tools].buy = true;  // its growth wants tools (buy_settings)
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    AiPlayer p;
    p.player = kComputer;
    for (const auto island : {capital, colony}) {
        auto& plan = p.plans.emplace_back();
        plan.island = island;
        plan.land = engine.free_land_for(island, 0, nullptr);
        plan.stage = stage::kColony;
    }
    const sim::City* ore_city = g.world.city(colony, 0);
    // The Settler, as before: no mine in the colony for the capital.
    p.strategy.character = character::kSettler;
    CHECK(engine.ore_supplier(p) == nullptr);

    p.strategy.character = character::kIndustrialist;
    CHECK(engine.ore_supplier(p) == ore_city);
    home.trade[tools].buy = false;
    CHECK(engine.ore_supplier(p) == nullptr);
    home.trade[tools].buy = true;
    // Ore waiting in the capital goes to its smelter (tool_link) first.
    home.goods[assets::ware::kOre] = 20 * kTon;
    CHECK(engine.ore_supplier(p) == nullptr);
    home.goods[assets::ware::kOre] = 0;
    // While the colony's mine waits for supplies (develop_mine), the colony keeps its materials for
    // it; the capital, without a mine to wait for, does not. The Settler saves for none.
    const auto saving = [&](std::size_t plan) {
        return SupplyTest::saving_for_mine(engine, p, *g.world.city(p.plans[plan].island, 0), p.plans[plan]);
    };
    CHECK(!saving(1));
    p.plans[1].slots[kSlotIronMine].attempts = 22401;
    CHECK(saving(1));
    CHECK(!saving(0));
    // New at its stage the colony has had no time to get anything. Later it saves only while what
    // it lacks comes in: nothing did, so the mine is out of reach.
    p.plans[1].stage_ms = 0;
    g.world.set_time_ms(kToolWaitMinutes * 60'000 - 1);
    CHECK(saving(1));
    g.world.set_time_ms(kToolWaitMinutes * 60'000);
    CHECK(!saving(1));
    auto& site = *g.world.city(colony, 0);
    const auto tons = [&](std::uint32_t in) {
        for (std::size_t i = 0; i < sim::GoodsLedger::kQuarterMinutes; ++i) {
            site.ledger.add(tools, sim::GoodsFlow::Bought, i == 0 ? in * kTon : 0);
            site.ledger.close_minute(site.goods);
        }
    };
    site.ensure_ware(tools);
    site.goods[tools] = 0;
    tons(7);  // 10 t take 21 minutes at 7 t a quarter
    site.inhabitants = {1};
    CHECK(!saving(1));
    tons(8);
    CHECK(saving(1));
    // Without people it waits as long as anything it lacks still comes in.
    site.inhabitants.clear();
    tons(1);
    CHECK(saving(1));
    p.strategy.character = character::kSettler;
    CHECK(!saving(1));
    p.strategy.character = character::kIndustrialist;
    // Nor does an unpeopled city's lock outlast its hold.
    p.island = colony;
    p.has_city = true;
    SupplyTest::material_lock(engine, p, site);
    CHECK(site.material_lock);
    tons(0);
    SupplyTest::material_lock(engine, p, site);
    CHECK(!site.material_lock);
    // As a timber outpost it buys and gets nothing: it becomes a colony once the gold pays the mine.
    p.home_valid = true;
    p.home_island = capital;
    auto outpost = p.plans[1];
    outpost.stage = stage::kTimber;
    std::swap(p.plans[1], outpost);
    auto& gold = g.world.player(kComputer)->money;
    const auto purse = std::exchange(gold, -1);
    SupplyTest::run_stage(engine, p, site, p.plans[1]);
    CHECK(p.plans[1].stage == stage::kTimber);
    gold = purse;
    SupplyTest::run_stage(engine, p, site, p.plans[1]);
    CHECK(p.plans[1].stage == stage::kColony);
    std::swap(p.plans[1], outpost);
    p.stack.clear();
    g.world.set_time_ms(0);
    p.strategy.character = character::kSettler;
    CHECK(!saving(1));
    p.strategy.character = character::kIndustrialist;
    p.plans[1].slots[kSlotIronMine].attempts = 0;
    // One mine is enough; the supply runs bring its ore, before the capital's stage lists ore too.
    CHECK(!SupplyTest::ships_ore(engine, p, home));
    p.plans[1].slots[kSlotIronMine].count = 1;
    CHECK(engine.ore_supplier(p) == nullptr);
    CHECK(SupplyTest::ships_ore(engine, p, home));
    CHECK(!SupplyTest::ships_ore(engine, p, *ore_city));
    p.strategy.character = character::kSettler;
    CHECK(!SupplyTest::ships_ore(engine, p, home));
    p.strategy.character = character::kIndustrialist;
    p.plans[1].slots[kSlotIronMine].count = 0;
    // A vein of its own: the capital's tool chain opens its own mine, as before.
    g.world.island(capital).header.deposits.push_back(vein);
    CHECK(engine.ore_supplier(p) == nullptr);
    g.world.island(capital).header.deposits.clear();
    // Before Citizens the Industrialist asks for a colony only once no own city can supply ore.
    p.max_stage = stage::kMain;
    CHECK(engine.goal_crop(p) != assets::ware::kOre);
    g.world.island(colony).header.deposits.clear();
    CHECK(engine.ore_supplier(p) == nullptr);
    CHECK(engine.goal_crop(p) == assets::ware::kOre);
    p.strategy.character = character::kSettler;
    CHECK(engine.goal_crop(p) != assets::ware::kOre);
    p.strategy.character = character::kIndustrialist;
    g.world.player(kComputer)->money = 0;
    CHECK(engine.goal_crop(p) == 0);
}

TEST_CASE("ai: an Industrialist's worked-out ore vein is replaced while the iron in store lasts") {
    using namespace sim::ai;
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 22401\n  Kind: 34\n  Gfx: 42\n  Size: 1, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 2\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Werkzeug: 10\n  EndObj\n"
        "  @Nummer: 14\n  Id: 20605\n  Kind: 14\n  Gfx: 50\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 0\n  EndObj\n",
        "    Maxlager: 30\n", "Nahrung: 1.3\n");
    assets::ResidentClass payers;
    payers.max_per_house = 4;
    payers.tax = 160;
    g.buildings.set_resident_classes({payers, payers});
    const std::uint16_t capital = 1;
    const auto colony = g.add_coast_island(40, 72, 50, 17);
    g.food_port(capital, 45, 200);
    g.food_port(colony, 45, 100);
    assets::IslandHeader::Deposit vein;
    vein.ware = assets::ware::kOre;
    vein.x = 10;
    vein.y = 5;
    vein.kind = 1;
    vein.amount = 200 * kTon;
    auto& own_veins = g.world.island(capital).header.deposits;
    auto& colony_veins = g.world.island(colony).header.deposits;
    own_veins.push_back(vein);
    colony_veins.push_back(vein);
    const auto tools = g.buildings.materials().tools;
    auto& home = *g.world.city(capital, 0);
    home.inhabitants = {0, 120};
    home.ensure_ware(tools);
    home.goods[g.buildings.food_ware()] = 60 * kTon;
    home.goods[assets::ware::kIron] = 30 * kTon;
    home.trade.resize(tools + 1U);
    home.trade[tools].buy = false;  // the smith covers its needs (buy_settings)
    sim::Simulation s(g.world, g.buildings, g.figures);
    g.world.player(kComputer)->money = 100'000;
    State state;
    Engine engine(s, state);
    AiPlayer p;
    p.player = kComputer;
    p.island = p.home_island = capital;
    p.has_city = p.home_valid = true;
    p.budget = 10;
    p.max_stage = stage::kMain;
    p.strategy.character = character::kIndustrialist;
    for (const auto island : {capital, colony}) {
        auto& plan = p.plans.emplace_back();
        plan.island = island;
        plan.land = 3000;
        plan.stage = island == capital ? stage::kCitizens : stage::kTimber;
    }
    auto& main = p.plans[0];
    auto& outpost = p.plans[1];
    main.slots[kSlotHouses].count = kDistrictHouses;
    main.slots[kSlotSmelter].count = main.slots[kSlotToolsmith].count = 1;
    const sim::City* ore_city = g.world.city(colony, 0);

    // The capital's mine still works its vein.
    main.slots[kSlotIronMine].count = 1;
    CHECK(engine.ore_supplier(p) == nullptr);
    // Mine and vein are gone: the outpost becomes the source, with 30 t of iron left and no tool bid.
    own_veins.clear();
    main.slots[kSlotIronMine].count = 0;
    CHECK(engine.ore_supplier(p) == ore_city);
    // Without a toolsmith the iron needs no replacement.
    main.slots[kSlotToolsmith].count = 0;
    CHECK(engine.ore_supplier(p) == nullptr);
    main.slots[kSlotToolsmith].count = 1;
    for (const auto other : {character::kTrader, character::kConqueror, character::kSettler, character::kAggressor}) {
        p.strategy.character = other;
        CHECK(engine.ore_supplier(p) == nullptr);
        CHECK(engine.goal_crop(p) != assets::ware::kOre);
    }
    p.strategy.character = character::kIndustrialist;
    // The vein in the outpost is enough: no further colony. Without it one is wanted.
    CHECK(engine.goal_crop(p) != assets::ware::kOre);
    colony_veins.clear();
    CHECK(engine.ore_supplier(p) == nullptr);
    CHECK(engine.goal_crop(p) == assets::ware::kOre);
    colony_veins.push_back(vein);
    p.island = colony;
    SupplyTest::run_stage(engine, p, *g.world.city(colony, 0), outpost);
    CHECK(outpost.stage == stage::kColony);
    // Its mine stands: nothing more is asked for.
    outpost.slots[kSlotIronMine].count = 1;
    CHECK(engine.ore_supplier(p) == nullptr);
    CHECK(engine.goal_crop(p) != assets::ware::kOre);
    outpost.slots[kSlotIronMine].count = 0;

    // A second vein of the capital comes first: its mine waits for the tools it lacks.
    own_veins.push_back(vein);
    p.island = capital;
    CHECK(engine.ore_supplier(p) == nullptr);
    const auto asks = [&](std::uint8_t character, bool mined) {
        p.strategy.character = character;
        p.stack.clear();
        p.budget = 10;
        main.slots[kSlotIronMine] = {};
        outpost.slots[kSlotIronMine].count = mined ? 1 : 0;
        (void)SupplyTest::develop_district(engine, p, home, main);
        return main.slots[kSlotIronMine].attempts != 0;
    };
    CHECK(asks(character::kIndustrialist, false));
    CHECK(!asks(character::kIndustrialist, true));  // the colony's mine supplies it
    CHECK(!asks(character::kAggressor, false));
}

TEST_CASE("ai: an Industrialist's ore outpost is weighed with its own bill, not an average colony's") {
    using namespace sim::ai;
    constexpr std::uint8_t kPlantation = 14;
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 22401\n  Kind: 34\n  Gfx: 42\n  Size: 1, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 2\n    Kosten: 60, 20\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 1000\n  EndObj\n"
        "  @Nummer: 14\n  Id: 21507\n  Kind: 14\n  Gfx: 50\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: " +
            std::to_string(assets::ware::kSpices) + "\n    Rohstoff: " + std::to_string(assets::ware::kSpiceField) +
            "\n    Kosten: 1, 1\n    Radius: 5\n    Interval: 30\n    Prodmenge: 1\n    Rohmenge: 1\n  EndObj\n",
        "    Maxlager: 30\n", "Nahrung: 1.3\n");
    REQUIRE(g.buildings.by_id(21507)->kind == kPlantation);
    const std::uint16_t capital = 1;
    const auto colony = g.add_coast_island(40, 72, 50, 17);
    g.food_port(capital, 45, 200);
    g.food_port(colony, 45, 100);
    g.world.island(colony).header.fertility = 0xFFFFFFFFU;
    g.world.island(colony).explore(kComputer);
    g.world.island(colony).discover(kComputer);
    auto& home = *g.world.city(capital, 0);
    home.inhabitants = {0, 120};
    home.ensure_ware(assets::ware::kSpices);
    home.ensure_ware(assets::ware::kIron);
    home.goods[g.buildings.food_ware()] = 60 * kTon;
    home.goods[assets::ware::kIron] = 30 * kTon;
    assets::ResidentClass payers;
    payers.max_per_house = 4;
    payers.tax = 1600;
    payers.needs.push_back({assets::ware::kSpices, 100});  // somebody the plantation is for
    g.buildings.set_resident_classes({payers, payers});
    sim::Simulation s(g.world, g.buildings, g.figures);
    home.capacity = 80 * kTon;  // the simulation recounts it from production records
    State state;
    Engine engine(s, state);
    AiPlayer p;
    p.player = kComputer;
    p.home_island = capital;
    p.has_city = p.home_valid = true;
    p.budget = 10;
    p.cities = 2;
    p.max_stage = stage::kMain;
    p.strategy.character = character::kIndustrialist;
    for (const auto island : {capital, colony}) {
        auto& plan = p.plans.emplace_back();
        plan.island = island;
        plan.land = 3000;
        plan.stage = island == capital ? stage::kMain : stage::kColony;
    }
    auto& smith = p.plans.front().slots[kSlotToolsmith].count;
    smith = 1;
    const auto& table = g.buildings;
    std::int64_t gold = 0;
    std::int64_t upkeep = 0;
    for (const std::uint32_t id : {assets::id::kKontor1, assets::id::kMarket, 22401U}) {
        if (const auto* b = table.by_id(id)) {
            gold += b->build_cost.money;
            upkeep += b->running_cost;
        }
    }
    REQUIRE(gold >= 1000);
    REQUIRE(upkeep >= 60);
    const auto bill = [&](std::uint8_t crop) { return SupplyTest::colony_bill(engine, p, crop); };
    CHECK(bill(assets::ware::kOre).cost == gold);
    CHECK(bill(assets::ware::kOre).upkeep == upkeep);
    CHECK(bill(assets::ware::kOre).value == 0);  // no sale assumed
    CHECK(bill(assets::ware::kSpiceField).cost == 3000);
    // The first chain, a mine at work and the other characters keep the average colony's.
    smith = 0;
    CHECK(bill(assets::ware::kOre).cost == 3000);
    smith = 1;
    p.plans.back().slots[kSlotIronMine].count = 1;
    CHECK(bill(assets::ware::kOre).cost == 3000);
    p.plans.back().slots[kSlotIronMine].count = 0;
    for (const auto other : {character::kTrader, character::kConqueror, character::kSettler, character::kAggressor}) {
        p.strategy.character = other;
        CHECK(bill(assets::ware::kOre).cost == bill(assets::ware::kSpiceField).cost);
    }
    p.strategy.character = character::kIndustrialist;

    // Wanted with the gold for that bill, not below it.
    auto& money = g.world.player(kComputer)->money;
    money = static_cast<std::int32_t>(gold + 500);
    CHECK(engine.goal_crop(p) == assets::ware::kOre);
    p.strategy.goal = goal::kGold;
    CHECK(engine.goal_crop(p) == assets::ware::kOre);
    smith = 0;
    CHECK(engine.goal_crop(p) == 0);
    smith = 1;
    p.strategy.goal = goal::kEconomy;
    money = static_cast<std::int32_t>(gold - 1);
    CHECK(engine.goal_crop(p) == 0);
    // Its ship under way keeps its crop, however low the purse is meanwhile.
    p.settle.active = true;
    p.settle.crop = assets::ware::kOre;
    CHECK(engine.goal_crop(p) == assets::ware::kOre);
    p.strategy.character = character::kSettler;
    CHECK(engine.goal_crop(p) == 0);
    p.strategy.character = character::kIndustrialist;
    p.settle.active = false;

    // The planned colony's own gold is set aside, and no plantation takes it.
    p.settle.plan_crop = assets::ware::kOre;
    CHECK(engine.gold_budget_for(p).reserved == gold);
    p.settle.plan_crop = assets::ware::kSpiceField;
    CHECK(engine.gold_budget_for(p).reserved == 3000);
    money = 100'000;
    p.island = colony;
    CHECK(SupplyTest::plants(engine, p));
    p.stack.clear();
    p.settle.plan_crop = assets::ware::kOre;
    CHECK(!SupplyTest::plants(engine, p));
    p.strategy.character = character::kSettler;
    CHECK(SupplyTest::plants(engine, p));
}

TEST_CASE("ai: the industrialist's first site counts the largest unbroken land, not land cut up by a river") {
    using namespace sim::ai;
    // Island 0 has a few more free tiles than island 1, in two halves.
    Game g;
    const std::vector<sim::Player> players = g.world.players();
    g.world = sim::World{200, 120};
    g.world.set_players(players);
    const auto split = g.add_coast_island(10, 10, 48, 100);
    const auto whole = g.add_coast_island(100, 10, 42, 100);
    for (std::int32_t x = 0; x <= 43; ++x) {
        REQUIRE(g.world.island(split).map.place(*g.buildings.by_id(kSea), x, 50, 0, 0).ok());
    }
    g.add_ship(kComputer, 195, 60);
    sim::Rules rules;
    rules.reveal_resources = true;
    sim::Simulation s(g.world, g.buildings, g.figures, rules);
    State state;
    Engine engine(s, state);
    AiPlayer p;
    p.player = kComputer;
    p.settle.need = kColonyNeed;
    p.strategy.character = character::kIndustrialist;
    for (const std::uint16_t i : {split, whole}) {
        g.world.island(i).explore(kComputer);
        g.world.island(i).discover(kComputer);
    }
    REQUIRE(engine.free_land_for(split, sim::MapCell::kNoCity, nullptr) >
            engine.free_land_for(whole, sim::MapCell::kNoCity, nullptr));
    CHECK(SupplyTest::first_sites(engine, p).front() == whole);
}

TEST_CASE("ai: the industrialist's first site prefers more ore veins, then more land, and scouts past cut up land") {
    // docs/industrialist.md, founding: flat land, two veins rather than one.
    using namespace sim::ai;
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 22201\n  Kind: 15\n  Gfx: 40\n  Size: 3, 3\n"
        "  @Nummer: 14\n  Id: 22302\n  Kind: 31\n  Gfx: 50\n  Size: 1, 1\n");
    const std::vector<sim::Player> players = g.world.players();
    g.world = sim::World{260, 120};
    g.world.set_players(players);
    const auto add = [&](std::uint32_t x, std::int32_t width, int veins) {
        const std::uint16_t i = g.add_coast_island(x, 10, width, 100);
        for (const std::int32_t my : {10, 30, 50}) {  // two for the veins, one for the quarry
            REQUIRE(g.world.island(i).map.place(*g.buildings.by_id(22201), 0, my, 0, 0).ok());
            for (std::int32_t sx = 0; sx <= 2; ++sx) {
                REQUIRE(g.world.island(i).map.place(*g.buildings.by_id(22302), sx, my + 3, 0, 0).ok());
            }
        }
        for (int v = 0; v < veins; ++v) {
            assets::IslandHeader::Deposit vein;
            vein.ware = assets::ware::kOre;
            vein.x = 0;
            vein.y = static_cast<std::uint16_t>(10 + 20 * v);
            vein.amount = 100;
            g.world.island(i).header.deposits.push_back(vein);
        }
        return i;
    };
    const auto far = add(5, 42, 2);
    const auto one = add(60, 44, 1);
    const auto near = add(120, 40, 2);
    const auto small = add(180, 26, 2);
    g.add_ship(kComputer, 170, 60);
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    AiPlayer p;
    p.player = kComputer;
    p.settle.need = kColonyNeed;
    p.strategy.character = character::kIndustrialist;
    const auto know = [&](std::uint16_t i) {
        g.world.island(i).explore(kComputer);
        g.world.island(i).discover(kComputer);
    };
    for (const std::uint16_t i : {far, one, near, small}) {
        know(i);
    }
    CHECK((SupplyTest::first_sites(engine, p) == std::vector<std::uint16_t>{far, near, one, small}));
    CHECK(!SupplyTest::scouts(engine, p));

    // Three rivers leave no part of 1,440 tiles: more land than it asks for, but not in one piece.
    for (const std::uint16_t i : {far, one, near, small}) {
        for (const std::int32_t y : {28, 56, 84}) {
            for (std::int32_t x = 0; x < static_cast<std::int32_t>(g.world.island(i).map.width()) - 4; ++x) {
                REQUIRE(g.world.island(i).map.place(*g.buildings.by_id(kSea), x, y, 0, 0).ok());
            }
        }
    }
    Engine again(s, state);
    CHECK(again.free_land_for(one, sim::MapCell::kNoCity, nullptr) > static_cast<std::uint32_t>(kColonyNeed));
    CHECK(SupplyTest::scouts(again, p));
}

TEST_CASE("ai: the industrialist's search without a crop takes only land for a town, unless its home lacks cloth") {
    using namespace sim::ai;
    const auto takes = [](std::uint8_t character, bool town, bool bare) {
        Game g;
        const std::uint16_t capital = 1;
        const auto other = g.add_coast_island(40, 72, 50, 17);
        g.food_port(capital, 45, 200);
        assets::ResidentClass pioneers;
        pioneers.max_per_house = 2;
        pioneers.needs.push_back({assets::ware::kCloth, 100});
        g.buildings.set_resident_classes({pioneers});
        g.world.city(capital, 0)->inhabitants.assign(1, 400);
        sim::Balance balance = g.world.balance();
        balance.ai_colony_below_land = town ? 0 : 1'000'000;
        g.world.set_balance(balance);
        g.world.island(other).explore(kComputer);
        g.world.island(other).discover(kComputer);
        g.world.island(other).header.template_number = 1;
        g.world.island(other).header.template_size = 2;
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        Engine engine(s, state);
        AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = capital;
        p.cities = 1;
        p.strategy.character = character;
        CityPlan& home = p.plans.emplace_back();
        home.island = capital;
        home.slots[kSlotSheep].fail_level = bare ? 2 : 0;  // no pasture has a site left
        return SupplyTest::takes(engine, p, other, 0);
    };
    CHECK(takes(character::kSettler, false, false));
    CHECK(!takes(character::kIndustrialist, false, false));
    CHECK(takes(character::kIndustrialist, true, false));
    CHECK(takes(character::kIndustrialist, false, true));
}

TEST_CASE("ai: a timber outpost must deliver to keep the capital from ordering foresters") {
    using namespace sim::ai;
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 14\n  Id: 20605\n  Kind: 14\n  Gfx: 50\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 0\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Holz: 3\n  EndObj\n");
    const auto wooded = g.add_coast_island(40, 72, 50, 17);
    g.food_port(1, 45, 200);
    g.food_port(wooded, 45, 0);
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    AiPlayer p;
    p.player = kComputer;
    p.strategy.character = character::kIndustrialist;
    p.plans.emplace_back().island = 1;
    auto& outpost = p.plans.emplace_back();
    outpost.island = wooded;
    outpost.stage = stage::kTimber;
    auto& home = *g.world.city(1, 0);
    const auto wood = g.buildings.materials().wood;
    home.ensure_ware(wood);
    home.goods[wood] = 4 * kTon;
    CHECK(SupplyTest::timber_covers(engine, p, home));
    home.reserved.resize(wood + 1U);
    home.reserved[wood] = 4 * kTon;
    CHECK(!SupplyTest::timber_covers(engine, p, home));
    home.reserved.clear();
    g.world.set_time_ms(kTimberMinutes * 60'000);
    CHECK(!SupplyTest::timber_covers(engine, p, home));
    home.book(wood, sim::GoodsFlow::ShippedIn, 10 * kTon);
    home.ledger.close_minute(home.goods);
    CHECK(SupplyTest::timber_covers(engine, p, home));
    for (std::size_t i = 0; i < kTimberMinutes; ++i) {
        home.ledger.close_minute(home.goods);
    }
    CHECK(!SupplyTest::timber_covers(engine, p, home));
}

TEST_CASE("ai: a supply run counts the way to the nearest Kontor of a city (Rules::more_kontors)") {
    using namespace sim::ai;
    // Two colonies with wood, each farther than a course search looks: the long one's first Kontor at
    // its far end, its further one nearer than the other colony.
    for (const bool more : {false, true}) {
        Game g(true, 10000, false, 26, 420);
        const std::uint16_t capital = 1;
        const auto lengthy = g.add_coast_island(180, 15, 200, 30);
        const auto other = g.add_coast_island(210, 60, 50, 17);
        g.food_port(capital, 45, 200);
        g.food_port(lengthy, 195, 0);
        g.food_port(other, 45, 0);
        for (std::uint32_t y = 0; y < 30; ++y) {
            for (std::uint32_t x = 0; x < 197; ++x) {
                g.world.island(lengthy).map.set_city(x, y, 0, kComputer);
            }
        }
        REQUIRE(g.world.island(lengthy).map.place(*g.buildings.by_id(kKontor), 2, 10, 0, 0, kComputer, 0).ok());
        const auto wood = g.buildings.materials().wood;
        for (const auto island : {lengthy, other}) {
            g.world.city(island, 0)->ensure_ware(wood);
            g.world.city(island, 0)->goods[wood] = 200 * kTon;
        }
        sim::Rules rules;
        rules.more_kontors = more;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        State state;
        Engine engine(s, state);
        AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = capital;
        p.cities = 3;
        p.strategy.character = character::kIndustrialist;
        for (const auto island : {capital, lengthy, other}) {
            p.plans.emplace_back().island = island;
            p.plans.back().stage = island == capital ? stage::kFounded : stage::kColony;
        }
        const auto source = SupplyTest::source(engine, p, *g.world.city(capital, 0), wood, &g.world.ships().front());
        REQUIRE(source);
        CHECK(g.world.cities()[*source].island == (more ? lengthy : other));
    }
}

TEST_CASE("ai: the supply runs take a timber outpost's wood down to nothing, a colony's only beyond its reserve") {
    using namespace sim::ai;
    Game g;
    const std::uint16_t capital = 1;
    const auto wooded = g.add_coast_island(40, 72, 50, 17);
    g.food_port(capital, 45, 200);
    g.food_port(wooded, 45, 0);
    const auto wood = g.buildings.materials().wood;
    const auto tools = g.buildings.materials().tools;
    sim::City& outpost = *g.world.city(wooded, 0);
    for (const std::uint8_t w : {wood, tools}) {
        outpost.ensure_ware(w);
        outpost.goods[w] = 12 * kTon;
    }
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    AiPlayer p;
    p.player = kComputer;
    p.home_valid = true;
    p.home_island = capital;
    p.cities = 2;
    p.strategy.character = character::kIndustrialist;
    for (const auto island : {capital, wooded}) {
        p.plans.emplace_back().island = island;
    }
    const sim::City& home = *g.world.city(capital, 0);
    const auto is_outpost = [&](std::optional<std::size_t> i) { return i && &g.world.cities()[*i] == &outpost; };

    p.plans[1].stage = stage::kColony;
    const std::int32_t guarded = SupplyTest::fleet(engine, p);
    CHECK(SupplyTest::spare(engine, p, outpost, wood) == 0);
    CHECK(!SupplyTest::source(engine, p, home, wood));

    p.plans[1].stage = stage::kTimber;
    CHECK(SupplyTest::fleet(engine, p) == guarded);  // no guard for it, but a ship for its wood
    CHECK(SupplyTest::spare(engine, p, outpost, wood) == 12 * kTon);
    CHECK(is_outpost(SupplyTest::source(engine, p, home, wood)));
    CHECK(SupplyTest::spare(engine, p, outpost, tools) == 0);  // its tools as any city's
    outpost.goods[wood] = 9 * kTon;                            // less than the least run
    CHECK(SupplyTest::spare(engine, p, outpost, wood) == 0);
    outpost.goods[wood] = 12 * kTon;
    outpost.reserved.resize(wood + 1U);
    outpost.reserved[wood] = 11 * kTon;  // committed
    CHECK(SupplyTest::spare(engine, p, outpost, wood) == kTon);
    outpost.reserved.clear();
    p.strategy.character = character::kSettler;
    CHECK(SupplyTest::spare(engine, p, outpost, wood) == 0);
    p.strategy.character = character::kIndustrialist;
    p.plans[1].stage = stage::kColony;  // it took a crop: the reserve again
    CHECK(SupplyTest::spare(engine, p, outpost, wood) == 0);
    outpost.goods[wood] = 40 * kTon;
    CHECK(SupplyTest::spare(engine, p, outpost, wood) == 12 * kTon);
}

TEST_CASE("ai: only the industrialist's first ship looks on while no island it knows has ore and a quarry") {
    using namespace sim::ai;
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    AiPlayer p;
    p.player = kComputer;
    p.strategy.character = character::kSettler;
    CHECK(!SupplyTest::scouts(engine, p));
    p.strategy.character = character::kIndustrialist;
    CHECK(SupplyTest::scouts(engine, p));
    p.settle.last_ms = 1;  // it had a city: it founds where it can at once
    CHECK(!SupplyTest::scouts(engine, p));
    p.settle.last_ms = 0;
    g.world.player(kComputer)->money = 0;
    CHECK(!SupplyTest::scouts(engine, p));
    g.world.player(kComputer)->money = 1000;
    g.world.set_time_ms(kFirstScoutMinutes * 60'000);
    CHECK(!SupplyTest::scouts(engine, p));
}

TEST_CASE("ai: a road edit across a block boundary changes the next layout") {
    LongCity g;
    for (int x = 12; x <= 20; ++x) {
        g.place(20401, x, 80);
    }
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    state.initialised = true;
    auto& p = state.players.emplace_back(g.player());
    p.cities = p.surveyed = 1;
    sim::ai::Engine engine(s, state);
    const auto layout = [&] {
        p.stack = {sim::ai::kLayout};
        engine.tick(50);
    };
    layout();
    REQUIRE(p.segments.size() == 1);
    CHECK(p.segments.front().length == 8);
    p.segments.front().open = false;
    g.place(20605, 14, 82);
    layout();
    REQUIRE(p.segments.size() == 1);
    CHECK(p.segments.front().open);
    g.world.island(0).map.restore_ground(16, 80);
    layout();
    REQUIRE(p.segments.size() == 2);
    CHECK(p.segments[0].length == 3);
    CHECK(p.segments[1].length == 3);
}

TEST_CASE("ai: a district can cover an isolated pioneer after the chapel road search fails") {
    for (const auto character : {sim::ai::character::kTrader, sim::ai::character::kAggressor}) {
        for (const bool classic : {false, true}) {
            LongCity g;
            g.place(20605, 26, 88);
            sim::House home;
            home.x = 26;
            home.y = 88;
            home.city = 0;
            home.inhabitants64 = 128;
            g.world.add_house(home);
            g.world.city(0, 0)->inhabitants = {2, 6};
            sim::Rules rules;
            rules.bugs.classic_ai = classic;
            sim::Simulation s(g.world, g.buildings, g.figures, rules);
            sim::ai::State state;
            state.initialised = true;
            auto& p = state.players.emplace_back(g.player());
            p.strategy.character = character;
            p.cities = p.surveyed = 1;
            auto& plan = p.plans.emplace_back();
            plan.stage = sim::ai::stage::kCitizens;
            plan.slots[sim::ai::kSlotHouses].count = 48;
            p.stack = {sim::ai::kKapelle};
            p.search.slot = sim::ai::kSlotKapelle;
            p.search.building = 20803;
            sim::ai::Engine engine(s, state);
            engine.tick(50);
            sim::update_services(g.world, g.buildings);
            const auto* h = g.world.house(0, 26, 88);
            REQUIRE(h != nullptr);
            CHECK(((h->services & sim::house_service::kKapelle) != 0) == !classic);
            CHECK(plan.slots[sim::ai::kSlotKapelle].count == (classic ? 0 : 1));
        }
    }
}

TEST_CASE("ai: an Industrialist city holds ascents while its class's imported cloth runs short") {
    using namespace sim::ai;
    Game g;
    const std::uint16_t capital = 1;
    g.food_port(capital, 45, 0);
    const auto colony = g.add_coast_island(40, 72, 50, 17);
    g.food_port(colony, 45, 10);
    const auto food = g.buildings.food_ware();
    const auto cloth = assets::ware::kCloth;
    assets::ResidentClass pioneers;
    assets::ResidentClass citizens;
    citizens.needs.push_back({food, 100});
    citizens.needs.push_back({cloth, 100});
    g.buildings.set_resident_classes({pioneers, citizens, citizens});
    auto& c = *g.world.city(capital, 0);
    c.inhabitants = {0, 50, 100};
    c.goods[food] = 60 * kTon;
    c.ensure_ware(cloth);
    c.supply.resize(cloth + 1U);
    // A quarter of cloth that ships brought, a third of it missing; the city makes a little.
    for (std::size_t i = 0; i < sim::GoodsLedger::kQuarterMinutes; ++i) {
        c.book(cloth, sim::GoodsFlow::Demand, 3 * kTon);
        c.book(cloth, sim::GoodsFlow::Residents, 2 * kTon);
        c.book(cloth, sim::GoodsFlow::ShippedIn, 2 * kTon);
        c.book(cloth, sim::GoodsFlow::Produced, kTon / 2);
        c.ledger.close_minute(c.goods);
    }
    c.supply[cloth].ratio = 85;
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    AiPlayer p;
    p.player = kComputer;
    auto& plan = p.plans.emplace_back();
    plan.island = capital;
    plan.stage = stage::kCitizens;
    // A colony with more land is the growth capital; the home with the short cloth holds still.
    auto& far = p.plans.emplace_back();
    far.island = colony;
    far.land = 4000;
    REQUIRE(SupplyTest::growth_capital(engine, p) == g.world.city(colony, 0));
    REQUIRE(g.world.player(kComputer)->money >= 3000);  // profitable: no debt lock

    p.strategy.character = character::kSettler;
    SupplyTest::material_lock(engine, p, c);
    CHECK(!c.material_lock);
    p.strategy.character = character::kIndustrialist;
    SupplyTest::material_lock(engine, p, c);
    CHECK(c.material_lock);
    // Settlers on top: their ascents build the first workshops, no hold.
    c.inhabitants = {0, 150, 0};
    SupplyTest::material_lock(engine, p, c);
    CHECK(!c.material_lock);
    c.inhabitants = {0, 50, 100};
    SupplyTest::material_lock(engine, p, c);
    CHECK(c.material_lock);
    // One delivery that fills the ratio for a moment frees nothing; a quarter of full
    // deliveries clears the lock.
    c.supply[cloth].ratio = 128;
    SupplyTest::material_lock(engine, p, c);
    CHECK(c.material_lock);
    for (std::size_t i = 0; i < sim::GoodsLedger::kQuarterMinutes; ++i) {
        c.book(cloth, sim::GoodsFlow::Demand, 3 * kTon);
        c.book(cloth, sim::GoodsFlow::Residents, 3 * kTon);
        c.book(cloth, sim::GoodsFlow::ShippedIn, 3 * kTon);
        c.ledger.close_minute(c.goods);
    }
    SupplyTest::material_lock(engine, p, c);
    CHECK(!c.material_lock);
    // Cloth its own weavers make is no hold, short or not.
    c.supply[cloth].ratio = 85;
    for (std::size_t i = 0; i < sim::GoodsLedger::kQuarterMinutes; ++i) {
        c.book(cloth, sim::GoodsFlow::Demand, 3 * kTon);
        c.book(cloth, sim::GoodsFlow::Residents, 2 * kTon);
        c.book(cloth, sim::GoodsFlow::Produced, 4 * kTon);
        c.ledger.close_minute(c.goods);
    }
    SupplyTest::material_lock(engine, p, c);
    CHECK(!c.material_lock);
    // Nor is cloth that nothing brings.
    for (std::size_t i = 0; i < sim::GoodsLedger::kQuarterMinutes; ++i) {
        c.book(cloth, sim::GoodsFlow::Demand, 3 * kTon);
        c.ledger.close_minute(c.goods);
    }
    SupplyTest::material_lock(engine, p, c);
    CHECK(!c.material_lock);
}

namespace {

/// A city of `kComputer` on the large island whose settlers can rise to citizens and, once a house
/// has its bath, citizens to merchants, who also want cocoa.
struct RiseCity {
    static constexpr std::uint32_t kTon = assets::kStockUnitsPerTon;
    static constexpr std::uint16_t kIsland = 1;
    static constexpr std::uint8_t kCocoa = assets::ware::kCocoa;
    Game g;
    sim::ai::AiPlayer p;

    explicit RiseCity(const std::string& extra = {}) {
        g.buildings = make_buildings(extra, "    Maxlager: 1000\n    Maxware: 4, 4\n", "Nahrung: 1.3\n");
        g.food_port(kIsland, 45, 0);
        assets::ResidentClass k;
        k.public_needs.emplace();
        k.share = 90;  // content with three of four goods, as the original's citizens
        std::vector<assets::ResidentClass> classes;
        for (const std::uint32_t people : {2U, 6U, 15U, 25U}) {
            k.max_per_house = people;
            classes.push_back(k);
        }
        classes[3].needs.push_back({kCocoa, 200});
        classes[3].public_needs->push_back(sim::house_service::kBadehaus);
        g.buildings.set_resident_classes(std::move(classes));
        auto& c = city();
        c.inhabitants = {0, 120, 600, 0};
        c.satisfaction = {128, 128, 128, 128};
        c.ensure_ware(kCocoa);
        sim::House h;
        h.island = kIsland;
        h.city = 0;
        h.resident_class = 2;
        h.inhabitants64 = 15 * 64;
        g.world.add_house(h);
        p.player = kComputer;
        p.island = kIsland;
        p.has_city = p.home_valid = true;
        p.home_island = kIsland;
        p.strategy.character = sim::ai::character::kIndustrialist;
        auto& plan = p.plans.emplace_back();
        plan.island = kIsland;
        plan.stage = sim::ai::stage::kCitizens;
    }
    sim::City& city() { return *g.world.city(kIsland, 0); }
    [[nodiscard]] std::uint8_t food() const { return g.buildings.food_ware(); }
    /// `n` game minutes, in each of them `amount` of `ware` brought by ship.
    void minutes(std::size_t n, std::uint8_t ware = 0, std::uint32_t amount = 0) {
        for (std::size_t i = 0; i < n; ++i) {
            if (amount != 0) {
                city().book(ware, sim::GoodsFlow::ShippedIn, amount);
            }
            city().ledger.close_minute(city().goods);
        }
    }
};

}  // namespace

TEST_CASE("ai: an Industrialist city pauses its rise before the food runs out and goes on with a surplus") {
    using namespace sim::ai;
    RiseCity t;
    auto& c = t.city();
    sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
    State state;
    Engine engine(s, state);
    c.capacity = 1000 * RiseCity::kTon;  // the simulation set it from the Kontor's
    const auto food = t.food();
    const auto locked = [&] {
        SupplyTest::material_lock(engine, t.p, c);
        return c.material_lock;
    };
    // Sixty settlers rising fill 25 houses' worth of citizens: 150 people where 60 were.
    const auto now = SupplyTest::demand(engine, c, food);
    const auto use = SupplyTest::rise_use(engine, c, food);
    REQUIRE(now > 0);
    CHECK(use > now);
    CHECK(use < 2 * now);
    // Nothing is known of a city younger than a quarter of an hour.
    CHECK(!locked());
    // Nobody goes short yet: a stock for less than a quarter of an hour stops the rise.
    c.goods[food] = use * 14;
    t.minutes(15);
    t.p.strategy.character = character::kSettler;
    CHECK(!locked());
    t.p.strategy.character = character::kIndustrialist;
    CHECK(locked());
    // On again only with stock for half an hour.
    c.goods[food] = use * 29;
    CHECK(locked());
    c.goods[food] = use * 30;
    CHECK(!locked());
    // Or with a quarter of an hour's, once the stock grows: the city makes more than it eats.
    c.goods[food] = use * 14;
    CHECK(locked());
    t.minutes(1);
    c.goods[food] = use * 16;
    t.minutes(1, food, 1);
    CHECK(!locked());
    t.minutes(16);
    // A stock between the two starts no pause, and neither does a small one that grows.
    c.goods[food] = use * 16;
    CHECK(!locked());
    c.goods[food] = use * 2;
    t.minutes(16, food, 1);
    c.goods[food] = use * 5;
    t.minutes(1);
    CHECK(!locked());
    // A quarter of a small Kontor is enough to go on rising, half of it to start again.
    c.capacity = 100 * RiseCity::kTon;
    c.goods[food] = 25 * RiseCity::kTon;
    t.minutes(16);
    CHECK(!locked());
    c.goods[food] = 24 * RiseCity::kTon;
    CHECK(locked());
    c.goods[food] = 49 * RiseCity::kTon;
    CHECK(locked());
    c.goods[food] = 50 * RiseCity::kTon;
    CHECK(!locked());
    // Settlers on top: their rise builds the first workshops, no pause.
    c.goods[food] = 0;
    t.minutes(16);
    CHECK(locked());
    c.inhabitants = {0, 720, 0, 0};
    CHECK(!locked());
}

TEST_CASE("ai: the Industrialist's capital lets a few houses rise for the deep ore mine and the big shipyard") {
    // docs/industrialist.md: short of cloth it holds its ascents, but not the last houses to a milestone.
    using namespace sim::ai;
    struct Setup {
        std::uint8_t character = character::kIndustrialist;
        std::uint32_t citizens = 27;  // houses of 15
        std::uint32_t merchants = 0;  // houses of 25
        bool smith = true;
        bool mine = false;
        std::uint8_t vein = 0;  // 1: a small one, mined without the deep mine
        std::uint16_t yard = 0;
        std::int64_t money = 1000;
        bool fed = true;
        bool unlocked = false;
    };
    const auto locked = [](const Setup& set) {
        RiseCity t(
            "  @Nummer: 13\n  Id: 22403\n  Kind: 34\n  Gfx: 42\n  Size: 1, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 2\n    Bauinfra: 28\n  EndObj\n"
            "  @Nummer: 14\n  Id: 22111\n  Kind: 14\n  Gfx: 44\n  Size: 1, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 14\n    Bauinfra: 31\n  EndObj\n");
        auto& c = t.city();
        const std::uint8_t cloth = assets::ware::kCloth;
        auto classes = t.g.buildings.resident_classes();
        classes[2].needs.push_back({cloth, 100});
        classes[3].needs.push_back({cloth, 100});
        t.g.buildings.set_resident_classes(std::move(classes));
        std::vector<assets::InfraLevel> levels(33);
        levels[28] = {2, 450, {}, {}};
        levels[31] = {3, 500, {}, {}};
        t.g.buildings.set_infra_levels(std::move(levels));
        for (std::uint32_t k = 1; k < set.citizens + set.merchants; ++k) {  // the fixture has the first
            sim::House h;
            h.island = RiseCity::kIsland;
            h.city = 0;
            h.x = static_cast<std::uint16_t>(k);
            h.resident_class = k < set.citizens ? 2 : 3;
            t.g.world.add_house(h);
        }
        c.inhabitants = {0, 120, set.citizens * 15, set.merchants * 25};
        c.ensure_ware(cloth);
        c.supply.resize(cloth + 1U);
        c.supply[cloth].ratio = 40;
        assets::IslandHeader::Deposit vein;
        vein.ware = assets::ware::kOre;
        vein.kind = set.vein;
        vein.amount = 100 * kTon;
        t.g.world.island(RiseCity::kIsland).header.deposits.push_back(vein);
        sim::Player& owner = *t.g.world.player(kComputer);
        owner.money = static_cast<decltype(owner.money)>(set.money);
        owner.set_unlocked(28, set.unlocked);
        owner.set_unlocked(31, false);
        t.p.strategy.character = set.character;
        auto& plan = t.p.plans.front();
        plan.slots[kSlotToolsmith].count = set.smith ? 1 : 0;
        plan.slots[kSlotIronMine].count = set.mine ? 1 : 0;
        plan.slots[kSlotShipyard].count = set.yard;
        sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
        State state;
        Engine engine(s, state);
        c.capacity = 1000 * RiseCity::kTon;
        c.goods[t.food()] = set.fed ? 900 * RiseCity::kTon : 0;
        for (std::size_t i = 0; i < sim::GoodsLedger::kQuarterMinutes; ++i) {
            c.book(cloth, sim::GoodsFlow::Demand, 3 * kTon);
            c.book(cloth, sim::GoodsFlow::Residents, kTon);
            c.book(cloth, sim::GoodsFlow::ShippedIn, kTon);
            c.ledger.close_minute(c.goods);
        }
        c.material_lock = true;
        SupplyTest::material_lock(engine, t.p, c);
        return c.material_lock;
    };
    CHECK(!locked({}));                                               // 405 of 450 citizens housed: three houses more
    CHECK(locked({.citizens = 30}));                                  // enough houses, they only have to fill
    CHECK(locked({.citizens = 20}));                                  // 300: still far off
    CHECK(locked({.unlocked = true}));                                // the mine is there to build
    CHECK(locked({.smith = false}));                                  // no toolsmith to feed
    CHECK(locked({.mine = true}));                                    // one still works
    CHECK(locked({.vein = 1}));                                       // a vein to mine without it
    CHECK(locked({.money = -1}));                                     // in debt
    CHECK(locked({.fed = false}));                                    // no food for more people
    CHECK(locked({.citizens = 5, .merchants = 18, .smith = false}));  // 450 of 500 merchants, no yard
    CHECK(!locked({.citizens = 5, .merchants = 18, .smith = false, .yard = 1}));  // the small yard
    CHECK(locked({.citizens = 5, .merchants = 18, .smith = false, .yard = 2}));   // the big one stands
    CHECK(locked({.citizens = 5, .merchants = 20, .smith = false, .yard = 1}));   // enough houses
}

TEST_CASE("ai: the Industrialist builds the big shipyard ahead of its list while pirates press") {
    // docs/industrialist.md: "The big shipyard becomes urgent when pirates do."
    using namespace sim::ai;
    constexpr sim::PlayerId kPirates = 4;
    constexpr std::uint32_t kPrice = 2800;
    enum class Sea { Quiet, Ship, FarShip, NestShip, Harm };
    struct Setup {
        Sea sea = Sea::Ship;
        std::uint8_t character = character::kIndustrialist;
        std::uint16_t yard = 1;
        sim::Treaty peace = sim::Treaty::None;
        bool unlocked = true;
        std::int32_t money = 50'000;
        std::uint32_t wood = 40;  // t
        bool fed = true;
        bool mine_waits = false;
        std::uint16_t attempts = 0;
    };
    // The building searched first at a visit whose list asks for a hunter before the yard.
    const auto first = [&](const Setup& set) -> std::uint32_t {
        RiseCity t(
            "  @Nummer: 13\n  Id: 22403\n  Kind: 34\n  Gfx: 42\n  Size: 1, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 2\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Werkzeug: 60\n  EndObj\n"
            "  @Nummer: 14\n  Id: 22111\n  Kind: 36\n  Gfx: 50\n  Size: 4, 3\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 14\n    Bauinfra: 31\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Holz: 20\n    Money: " +
            std::to_string(kPrice) +
            "\n  EndObj\n"
            "  @Nummer: 15\n  Id: 22990\n  Kind: 35\n  Gfx: 120\n  Size: 2, 3\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Radius: 8\n    Maxware: 6\n    Maxlager: 30\n  EndObj\n"
            "  @Nummer: 16\n  Id: 22003\n  Kind: 14\n  Gfx: 130\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 24\n  EndObj\n");
        auto& world = t.g.world;
        add_pirates(t.g);
        if (set.sea == Sea::Ship || set.sea == Sea::FarShip || set.sea == Sea::NestShip) {
            // Off the east beach of the island, whose columns are 30 to 79, or more than sixteen tiles away.
            t.g.add_ship(kPirates, set.sea == Sea::FarShip ? 2 : 78, 45).cannons = 6;
        }
        if (set.sea == Sea::NestShip) {
            REQUIRE(world.island(1).map.build(*t.g.buildings.by_id(22990), 44, 25, 0, 0, kPirates, 1).ok());
            sim::City nest;
            nest.island = 1;
            nest.index = 1;
            nest.owner = kPirates;
            nest.warehouse_x = 44;
            nest.warehouse_y = 25;
            world.add_city(nest);
        }
        if (set.sea == Sea::Harm) {
            world.diplomacy().add_damage(kComputer, kPirates, 1000);
        }
        world.diplomacy().relation(kComputer, kPirates).peace = set.peace;
        world.diplomacy().relation(kPirates, kComputer).peace = set.peace;
        for (sim::Ship& s : world.ships()) {
            s.cannons = 6;  // it expects of others the cannons its own ships carry
        }
        sim::Balance balance = world.balance();
        balance.computer_orders = {
            {sim::ComputerList::Merchants,
             {{sim::ComputerNeed::Kind::Building, kSlotHunter, 1}, {sim::ComputerNeed::Kind::Shipyard}}}};
        world.set_balance(balance);
        sim::Player& owner = *world.player(kComputer);
        owner.money = set.money;
        owner.set_unlocked(31, set.unlocked);
        sim::Simulation s(world, t.g.buildings, t.g.figures);
        State state;
        Engine engine(s, state);
        auto& c = t.city();
        c.capacity = 1000 * RiseCity::kTon;
        c.goods[t.food()] = set.fed ? 900 * RiseCity::kTon : 0;
        const auto& m = t.g.buildings.materials();
        c.ensure_ware(m.wood);
        c.ensure_ware(m.tools);
        c.goods[m.wood] = set.wood * RiseCity::kTon;
        c.goods[m.tools] = 40 * RiseCity::kTon;
        t.p.cities = t.p.surveyed = 1;
        t.p.budget = 10;
        t.p.strategy.character = set.character;
        auto& plan = t.p.plans.front();
        plan.stage = stage::kMerchants;
        plan.slots[kSlotWebstube].count = 1;
        plan.slots[kSlotShipyard].count = set.yard;
        plan.slots[kSlotShipyard].attempts = set.attempts;
        if (set.mine_waits) {
            plan.slots[kSlotIronMine].attempts = 22403;  // the building its slot waits for
        }
        SupplyTest::run_stage(engine, t.p, c, plan);
        if (std::ranges::find(t.p.stack, kShipyard) != t.p.stack.end()) {
            CHECK(t.p.search.building == 22111);
            CHECK(t.p.reserved.money == kPrice);
            CHECK(owner.money == set.money - static_cast<std::int32_t>(kPrice));
        }
        return t.p.stack.empty() ? 0 : t.p.search.building;
    };
    const auto urgent = [&](const Setup& set) { return first(set) == 22111; };
    CHECK(urgent({}));                  // a pirate off its coast
    CHECK(urgent({.sea = Sea::Harm}));  // harm done lately, wherever the ship is now
    CHECK(!urgent({.sea = Sea::Quiet}));
    CHECK(!urgent({.sea = Sea::FarShip}));
    CHECK(!urgent({.sea = Sea::NestShip}));  // it hunts nobody
    CHECK(!urgent({.peace = sim::Treaty::Signed}));
    CHECK(!urgent({.sea = Sea::Harm, .peace = sim::Treaty::Signed}));  // paid
    for (const std::uint8_t other :
         {character::kSettler, character::kTrader, character::kConqueror, character::kAggressor}) {
        CHECK(!urgent({.character = other}));
        CHECK(!urgent({.sea = Sea::Harm, .character = other}));
    }
    CHECK(!urgent({.unlocked = false}));
    CHECK(!urgent({.money = 2000}));
    CHECK(!urgent({.wood = 10}));
    CHECK(!urgent({.yard = 0}));  // the first yard keeps its own rules
    CHECK(!urgent({.yard = 2}));  // it stands
    CHECK(!urgent({.attempts = 4}));
    CHECK(!urgent({.fed = false}));
    CHECK(!urgent({.mine_waits = true}));
    // Where the yard cannot be built the visit goes on with the list.
    const std::uint32_t listed = first({.sea = Sea::Quiet});
    CHECK(listed == 22003);
    CHECK(first({.unlocked = false}) == listed);
}

TEST_CASE("ai: an Industrialist city counts on imports only while they are reliable") {
    using namespace sim::ai;
    const auto held = [](std::size_t steady, std::uint32_t last_tons_of_use, std::size_t silent) {
        RiseCity t;
        auto& c = t.city();
        sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
        State state;
        Engine engine(s, state);
        c.capacity = 1000 * RiseCity::kTon;  // the simulation set it from the Kontor's
        const auto use = SupplyTest::rise_use(engine, c, t.food());
        t.minutes(60 - steady - silent);
        t.minutes(steady, t.food(), use);
        if (last_tons_of_use != 0) {
            t.minutes(1, t.food(), use * last_tons_of_use);
        }
        t.minutes(silent);
        SupplyTest::material_lock(engine, t.p, c);
        return c.material_lock;
    };
    CHECK(!held(60, 0, 0));  // an hour of full deliveries, nothing in store: no pause
    CHECK(held(0, 30, 0));   // one large delivery in the hour
    CHECK(held(30, 0, 30));  // the seller stopped half an hour ago
    CHECK(held(0, 0, 0));
}

TEST_CASE("ai: an Industrialist city holds the next class back for its goods once its buildings stand") {
    using namespace sim::ai;
    RiseCity t;
    auto& c = t.city();
    sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
    State state;
    Engine engine(s, state);
    c.capacity = 1000 * RiseCity::kTon;  // the simulation set it from the Kontor's
    c.goods[t.food()] = 1000 * kTon;
    const auto locked = [&] {
        SupplyTest::material_lock(engine, t.p, c);
        return c.material_lock;
    };
    t.minutes(15);
    auto& house = t.g.world.houses().back();
    CHECK(SupplyTest::rise_use(engine, c, RiseCity::kCocoa) == 0);
    house.services = sim::house_service::kBadehaus;
    const auto use = SupplyTest::rise_use(engine, c, RiseCity::kCocoa);
    CHECK(use > 0);
    // Nothing ever brought cocoa: no supply to protect (ascent_ready asks before the bath house).
    CHECK(!locked());
    // A little arrived within the hour, too little for the rise.
    t.minutes(1, RiseCity::kCocoa, 1);
    CHECK(locked());
    house.services = 0;  // no house can rise so far: the goods in place do
    CHECK(!locked());
    house.services = sim::house_service::kBadehaus;
    CHECK(locked());
    c.goods[RiseCity::kCocoa] = 15 * use;  // nobody drinks it yet: no more to go on than to start
    CHECK(!locked());
    // Merchants content with three goods of four rise without the fourth, not without two.
    auto classes = t.g.buildings.resident_classes();
    classes[3].needs = {{RiseCity::kCocoa, 200}, {200, 0}, {201, 0}, {202, 0}};
    c.goods[RiseCity::kCocoa] = 0;
    t.g.buildings.set_resident_classes(classes);
    {
        Engine four(s, state);
        SupplyTest::material_lock(four, t.p, c);
        CHECK(!c.material_lock);
        classes[3].needs[1] = {assets::ware::kSpices, 200};
        t.g.buildings.set_resident_classes(classes);
        t.minutes(1, assets::ware::kSpices, 1);
        Engine two(s, state);
        SupplyTest::material_lock(two, t.p, c);
        CHECK(c.material_lock);
        classes[3].needs = {{RiseCity::kCocoa, 200}};
        t.g.buildings.set_resident_classes(classes);
        c.material_lock = false;
    }
    // An hour after the last delivery the hold ends, however empty the store.
    c.goods[RiseCity::kCocoa] = 0;
    t.minutes(16);
    CHECK(locked());
    t.minutes(60);
    CHECK(!locked());
}

TEST_CASE("ai: an Industrialist plans, buys and keeps food and goods for its next rise") {
    using namespace sim::ai;
    RiseCity t;
    auto& c = t.city();
    sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
    State state;
    Engine engine(s, state);
    const auto food = t.food();
    const auto now = SupplyTest::demand(engine, c, food);
    const auto use = SupplyTest::rise_use(engine, c, food);
    // The food the city bids for (a quarter above its target), as `character`, with `money`.
    const auto bids = [&](std::uint8_t character, std::int32_t money) {
        t.p.strategy.character = character;
        t.g.world.player(kComputer)->money = money;
        c.goods[food] = 0;
        c.trade.clear();
        SupplyTest::buy_settings(engine, t.p, c, t.p.plans.front());
        const auto* trade = c.trade_of(food);
        REQUIRE(trade != nullptr);
        REQUIRE(trade->buy);
        return trade->limit;
    };
    REQUIRE(8 * now > 8 * kTon);
    const auto limit = [](std::uint32_t target) { return target + target / 4; };
    CHECK(bids(character::kSettler, 10000) == limit(8 * now));
    CHECK(bids(character::kIndustrialist, 10000) == limit(8 * use));
    // What it keeps from sale and plans its farms by.
    CHECK(SupplyTest::planned_use(engine, t.p, c, food) == use);
    t.p.strategy.character = character::kSettler;
    CHECK(SupplyTest::planned_use(engine, t.p, c, food) == SupplyTest::demand_ahead(engine, c, food));
    // Before the citizens it plans as every character.
    t.p.strategy.character = character::kIndustrialist;
    c.inhabitants = {0, 720, 0, 0};
    CHECK(SupplyTest::planned_use(engine, t.p, c, food) == SupplyTest::demand_ahead(engine, c, food));
}

TEST_CASE("ai: an Industrialist makes food for its next rise while its gold lasts") {
    using namespace sim::ai;
    RiseCity t;
    auto& c = t.city();
    auto classes = t.g.buildings.resident_classes();
    for (auto& k : classes) {
        k.tax = 160;
    }
    t.g.buildings.set_resident_classes(std::move(classes));
    sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
    State state;
    Engine engine(s, state);
    const auto use = SupplyTest::rise_use(engine, c, t.food());
    const auto behind = [&] { return SupplyTest::rise_food_behind(engine, t.p, c); };
    c.goods[t.food()] = 29 * use;
    CHECK(behind());
    c.goods[t.food()] = 30 * use;
    CHECK(!behind());
    c.goods[t.food()] = 0;
    t.g.world.player(kComputer)->money = -1;
    CHECK(!behind());
    t.g.world.player(kComputer)->money = 10000;
    t.p.strategy.character = character::kSettler;
    CHECK(!behind());
}

TEST_CASE("ai: a food pause orders farms from an Industrialist's gold, not only from its income") {
    using namespace sim::ai;
    RiseCity t;
    t.g.buildings.by_id(kKontor)->running_cost = 50;
    sim::Production port;
    port.island = RiseCity::kIsland;
    port.x = 45;
    port.y = 10;
    port.enabled = true;
    t.g.world.set_production(port);
    auto& c = t.city();
    sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
    State state;
    Engine engine(s, state);
    c.capacity = 1000 * kTon;
    c.goods[t.food()] = 14 * SupplyTest::rise_use(engine, c, t.food());
    t.minutes(15);
    REQUIRE(SupplyTest::net_income(engine, t.p) == -50);
    const auto orders = [&](std::int32_t money) {
        t.g.world.player(kComputer)->money = money;
        SupplyTest::material_lock(engine, t.p, c);
        CHECK(c.material_lock);  // the pause holds the houses that would pay the taxes
        return SupplyTest::rise_food_behind(engine, t.p, c);
    };
    CHECK(orders(50000));
    CHECK(orders(3000));
    CHECK(!orders(2999));  // gone within the hour: only what its people eat now
    CHECK(!orders(-1));
}

TEST_CASE("ai: an Industrialist buys what holds its rise up to the stock that ends the pause") {
    using namespace sim::ai;
    RiseCity t;
    auto& c = t.city();
    sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
    State state;
    Engine engine(s, state);
    c.capacity = 1000 * kTon;
    const auto food = t.food();
    const auto use = SupplyTest::rise_use(engine, c, food);
    t.minutes(16);
    // The highest stock of `ware` the city bids for, 0 for no bid.
    const auto bid = [&](std::uint8_t ware, std::uint32_t stock) {
        c.goods[ware] = stock;
        c.trade.clear();
        SupplyTest::buy_settings(engine, t.p, c, t.p.plans.front());
        const auto* trade = c.trade_of(ware);
        return trade != nullptr && trade->buy ? trade->limit : 0U;
    };
    c.goods[food] = 0;
    SupplyTest::material_lock(engine, t.p, c);
    REQUIRE(c.material_lock);
    CHECK(bid(food, 12 * use) >= 30 * use);
    CHECK(bid(food, 29 * use) >= 30 * use);
    CHECK(bid(food, 30 * use) == 0);
    SupplyTest::material_lock(engine, t.p, c);
    CHECK(!c.material_lock);  // the bid's level is the pause's
    // A good of the next class that no other rule asks for.
    c.goods[food] = 0;
    auto classes = t.g.buildings.resident_classes();
    classes[3].needs = {{assets::ware::kJewellery, 200}};
    t.g.buildings.set_resident_classes(std::move(classes));
    c.ensure_ware(assets::ware::kJewellery);
    t.g.buildings.by_id(kKontor)->max_wares2 = 8;
    t.g.world.houses().back().services = sim::house_service::kBadehaus;
    Engine next(s, state);
    const auto jewellery = [&](bool paused) {
        c.material_lock = paused;
        c.trade.clear();
        SupplyTest::buy_settings(next, t.p, c, t.p.plans.front());
        const auto* trade = c.trade_of(assets::ware::kJewellery);
        return trade != nullptr && trade->buy;
    };
    CHECK(!jewellery(true));  // nothing ever brought it: no pause for it
    t.minutes(1, assets::ware::kJewellery, 1);
    CHECK(jewellery(true));
    CHECK(!jewellery(false));
    t.g.world.houses().back().services = 0;
    // No pause, another character or gold that runs out: the usual ten minutes at most.
    c.material_lock = false;
    CHECK(bid(food, 12 * use) == 0);
    c.material_lock = true;
    t.p.strategy.character = character::kSettler;
    CHECK(bid(food, 12 * use) == 0);
    t.p.strategy.character = character::kIndustrialist;
    t.g.world.player(kComputer)->money = 1000;
    t.g.buildings.by_id(kKontor)->running_cost = 50;
    sim::Production port;
    port.island = RiseCity::kIsland;
    port.x = 45;
    port.y = 10;
    port.enabled = true;
    t.g.world.set_production(port);
    REQUIRE(SupplyTest::net_income(engine, t.p) == -50);
    CHECK(bid(food, 12 * use) == 0);
}

TEST_CASE("ai: an Industrialist whose gold runs out stops its full tool and brick makers, unless they sell") {
    using namespace sim::ai;
    LongCity g;
    const auto tools = g.buildings.materials().tools;
    const auto bricks = g.buildings.materials().bricks;
    auto* shop = g.buildings.by_id(20701);
    shop->ware = tools;
    shop->raw_ware = assets::ware::kIron;
    shop->max_idle_cycles = 5;
    g.place(20701, 20, 20);
    // Its market costs 100 gold a minute, whatever it switches off.
    g.buildings.by_id(20809)->running_cost = 100;
    sim::Production market;
    market.x = 32;
    market.y = 88;
    market.enabled = true;
    g.world.set_production(market);
    sim::Production made;
    made.x = made.y = 20;
    made.enabled = true;
    g.world.set_production(made);
    auto& c = *g.world.city(0, 0);
    c.capacity = 50 * kTon;
    c.ensure_ware(std::max({tools, bricks, assets::ware::kIron}));
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    auto p = g.player();
    const auto runs = [&](std::uint8_t character, std::int32_t money, std::uint32_t tons, bool on = true) {
        p.strategy.character = character;
        g.world.player(kComputer)->money = money;
        c.goods[tools] = tons * kTon;
        c.goods[assets::ware::kIron] = 10 * kTon;
        const auto at = std::ranges::find_if(g.world.productions(),
                                             [](const sim::Production& pr) { return pr.used && pr.y == 20; });
        const auto index = static_cast<std::size_t>(at - g.world.productions().begin());
        sim::Production pr = *at;
        pr.enabled = on;
        g.world.set_production(pr);
        SupplyTest::production_switches(engine, p, c);
        return g.world.productions()[index].enabled;
    };
    // 100 gold a minute: gone within the hour below 6,000, but not in debt.
    CHECK(!runs(character::kIndustrialist, 3000, 10));
    CHECK(runs(character::kSettler, 3000, 10));
    CHECK(runs(character::kIndustrialist, 10000, 10));  // it can afford them
    CHECK(runs(character::kIndustrialist, 3000, 9));    // its own building needs them
    // Once off until the stock is down to 4 t.
    CHECK(!runs(character::kIndustrialist, 3000, 4, false));
    CHECK(runs(character::kIndustrialist, 3000, 3, false));
    // Allowed to sell them, it keeps them running, in debt too; another character's stop all the same.
    g.world.player(kComputer)->set_unlocked(assets::infra::kLevel2C, true);
    CHECK(runs(character::kIndustrialist, 3000, 10));
    CHECK(runs(character::kIndustrialist, -3000, 10));
    CHECK(!runs(character::kSettler, -3000, 10));
    g.world.player(kComputer)->set_unlocked(assets::infra::kLevel2C, false);
    // Tools that sell bring the gold it lacks.
    c.book(tools, sim::GoodsFlow::Sold, kTon);
    c.ledger.close_minute(c.goods);
    CHECK(runs(character::kIndustrialist, 3000, 10));
}

TEST_CASE("ai: the Industrialist stops buying tools while its smith can cover the gap") {
    using namespace sim::ai;
    LongCity g;
    g.buildings.by_id(22103)->max_wares2 = 4;
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    auto p = g.player();
    p.strategy.character = character::kIndustrialist;
    CityPlan plan;
    plan.slots[kSlotToolsmith].count = 1;
    auto& c = *g.world.city(0, 0);
    const auto tools = g.buildings.materials().tools;
    c.capacity = 100 * kTon;
    const auto buys = [&](unsigned tons) {
        c.goods[tools] = tons * kTon;
        SupplyTest::buy_settings(engine, p, c, plan, 20 * kTon);
        const auto* trade = c.trade_of(tools);
        return trade && trade->buy;
    };
    c.ledger.add(tools, sim::GoodsFlow::Bought, 12 * kTon);
    c.ledger.close_minute(c.goods);
    CHECK(buys(15));
    c.ledger.add(tools, sim::GoodsFlow::Produced, 12 * kTon);
    c.ledger.add(tools, sim::GoodsFlow::Construction, 4 * kTon);
    c.ledger.add(tools, sim::GoodsFlow::ShippedOut, 3 * kTon);
    c.ledger.close_minute(c.goods);
    CHECK(buys(15));  // no ore or iron left to keep making tools
    c.goods[assets::ware::kIron] = 20 * kTon;
    CHECK(!buys(15));
    CHECK(buys(14));
    p.strategy.character = character::kSettler;
    CHECK(buys(15));
    p.strategy.character = character::kIndustrialist;
    c.ledger.add(tools, sim::GoodsFlow::Produced, 20 * kTon);
    c.ledger.close_minute(c.goods);
    CHECK(buys(2));
    CHECK(!buys(15));
    for (unsigned i = 0; i < sim::GoodsLedger::kQuarterMinutes; ++i) {
        c.ledger.close_minute(c.goods);
    }
    CHECK(buys(15));
}

TEST_CASE("ai: the Industrialist adds a toolsmith for the iron its smiths leave over") {
    // One smith left 80 to 150 t of iron lying for hours. A quarter's use of a smith here: 15 t.
    using sim::ai::Engine;
    constexpr std::uint32_t minutes = sim::GoodsLedger::kQuarterMinutes;
    constexpr std::uint32_t kTon = RiseCity::kTon;
    CHECK(Engine::iron_waits(120 * kTon, 15 * kTon, 1, kTon, minutes));
    CHECK(!Engine::iron_waits(120 * kTon, 15 * kTon, 2, kTon, minutes));  // the mine feeds no third
    CHECK(!Engine::iron_waits(100 * kTon, 0, 1, kTon, minutes));          // a stock alone runs out
    CHECK(!Engine::iron_waits(20 * kTon, 15 * kTon, 1, kTon, minutes));
    CHECK(!Engine::iron_waits(120 * kTon, 15 * kTon, 1, 0, minutes));
}

TEST_CASE("ai: the Industrialist's smelter leaves the last wood to its buildings while it has tools") {
    using namespace sim::ai;
    LongCity g;
    const auto wood = g.buildings.materials().wood;
    const auto tools = g.buildings.materials().tools;
    auto* smelter = g.buildings.by_id(20701);
    smelter->ware = assets::ware::kIron;
    smelter->raw_ware = assets::ware::kOre;
    smelter->raw2_ware = wood;
    smelter->max_idle_cycles = 5;
    g.place(20701, 20, 20);
    sim::Production made;
    made.x = made.y = 20;
    made.enabled = true;
    g.world.set_production(made);
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    auto p = g.player();
    auto& c = *g.world.city(0, 0);
    c.capacity = 100 * kTon;
    c.ensure_ware(std::max({wood, tools, assets::ware::kIron, assets::ware::kOre}));
    c.goods[assets::ware::kOre] = 20 * kTon;
    const auto runs = [&](std::uint8_t character, std::uint32_t wood_tons, std::uint32_t tool_tons) {
        p.strategy.character = character;
        c.goods[wood] = wood_tons * kTon;
        c.goods[tools] = tool_tons * kTon;
        SupplyTest::production_switches(engine, p, c);
        return g.world.productions().back().enabled;
    };
    CHECK(runs(character::kIndustrialist, 9, 39));  // it needs the tools more
    CHECK(!runs(character::kIndustrialist, 9, 40));
    CHECK(!runs(character::kIndustrialist, 9, 60));  // it stays off
    CHECK(runs(character::kIndustrialist, 10, 60));
    CHECK(runs(character::kSettler, 0, 60));
}

TEST_CASE("ai: the Industrialist makes surplus tools above the reserve and protects booked freight") {
    using namespace sim::ai;
    LongCity g;
    g.buildings.by_id(22103)->max_wares = 4;
    auto* shop = g.buildings.by_id(20701);
    shop->ware = g.buildings.materials().tools;
    shop->raw_ware = assets::ware::kIron;
    shop->max_idle_cycles = 5;
    g.place(20701, 20, 20);
    sim::Production smith;
    smith.x = smith.y = 20;
    smith.enabled = true;
    g.world.set_production(smith);
    auto* player = g.world.player(kComputer);
    player->set_unlocked(assets::infra::kLevel2C, true);
    player->set_unlocked(assets::infra::kLevel3C, true);
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    auto p = g.player();
    p.present[kSlotToolsmith] = true;
    p.strategy.character = character::kIndustrialist;
    auto& c = *g.world.city(0, 0);
    const auto tools = g.buildings.materials().tools;
    c.capacity = 100 * kTon;
    c.goods[tools] = 40 * kTon;
    const auto keep = [&](unsigned forecast) {
        SupplyTest::sell_tools(engine, p, c, forecast * kTon);
        const auto* trade = c.trade_of(tools);
        return trade && trade->sell ? trade->keep : 0U;
    };
    c.goods[assets::ware::kIron] = 20 * kTon;
    SupplyTest::production_switches(engine, p, c);
    CHECK(g.world.productions().back().enabled);
    c.goods[tools] = 55 * kTon;
    SupplyTest::production_switches(engine, p, c);
    CHECK(g.world.productions().back().enabled);
    CHECK(keep(10) == 0);
    c.ledger.add(tools, sim::GoodsFlow::Produced, 12 * kTon);
    c.ledger.close_minute(c.goods);
    CHECK(keep(10) == 45 * kTon);
    CHECK(keep(46) == 46 * kTon);
    CHECK(keep(50) == 0);
    auto ship = sim::make_ship("Supply", 40, 45, kShipFigure, kComputer, 2);
    ship.route.active = true;
    ship.route.stops[0].target = sim::Target::city_of(0, 0);
    ship.route.stops[0].entries[0] = {tools, false, 3 * kTon};
    g.world.add_ship(ship);
    CHECK(keep(10) == 0);
    c.goods[tools] = 60 * kTon;
    CHECK(keep(10) == 48 * kTon);
    p.strategy.character = character::kSettler;
    CHECK(keep(10) == 45 * kTon);
    SupplyTest::production_switches(engine, p, c);
    CHECK(!g.world.productions().back().enabled);
}

TEST_CASE("ai: the Industrialist offers its surplus from the start, above the reserve") {
    using namespace sim::ai;
    LongCity g;
    g.buildings.by_id(22103)->max_wares = 4;
    auto* player = g.world.player(kComputer);
    player->set_unlocked(assets::infra::kLevel2C, false);
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    auto p = g.player();
    p.strategy.character = character::kIndustrialist;
    auto& c = *g.world.city(0, 0);
    c.capacity = 100 * kTon;
    const std::uint8_t wood = g.buildings.materials().wood;
    const auto kept = [&] {
        SupplyTest::sell_tools(engine, p, c, 0);
        const auto* trade = c.trade_of(wood);
        return trade && trade->sell ? trade->keep : 0U;
    };
    // Little gold or much, only what lies above the reserve is for sale.
    for (const std::int32_t gold : {500, 5000}) {
        player->money = gold;
        c.goods[wood] = 60 * kTon;
        const auto reserve = kept();
        CHECK(reserve >= 15 * kTon);
        c.goods[wood] = reserve;
        CHECK(kept() == 0);
    }
    c.goods[wood] = 60 * kTon;
    p.strategy.character = character::kSettler;
    CHECK(kept() == 0);
    player->set_unlocked(assets::infra::kLevel2C, true);
    CHECK(kept() != 0);
}

namespace {

/// LongCity with 54 plantations and 27
/// workshops for tobacco, all switched off, and people who smoke little. Running costs 30 and 20 a
/// minute, idle 15 and 10: all of them started cost 1,080 more.
struct RestartCity : LongCity {
    static constexpr std::uint32_t kTon = assets::kStockUnitsPerTon;
    static constexpr std::uint8_t kLeaves = assets::ware::kTobacco;
    static constexpr std::uint8_t kGoods = assets::ware::kTobaccoGoods;
    static constexpr std::uint32_t kPlantation = 20711;
    static constexpr std::uint32_t kWorkshop = 20712;
    static constexpr std::uint32_t kFisher = 20713;
    static constexpr std::uint32_t kForester = 20714;
    static constexpr std::uint32_t kSmith = 20715;
    static constexpr std::uint32_t kSmelter = 20716;
    static constexpr std::uint32_t kMine = 20717;
    int placed = 0;

    explicit RestartCity(bool shared = false, int tobacco = 81) {
        std::string extra =
            "  @Nummer: 13\n  Id: 22103\n  Kind: 35\n  Gfx: 30\n  Size: 2, 3\n  Strandflg: 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Radius: 8\n    Maxlager: 30\n  EndObj\n"
            "  @Nummer: 14\n  Id: 20809\n  Kind: 14\n  Gfx: 40\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 8\n  EndObj\n"
            "  @Nummer: 15\n  Id: 20990\n  Kind: 14\n  Gfx: 50\n  Size: 2, 2\n";
        for (std::uint32_t i = 0; i < 7; ++i) {
            extra +=
                "  @Nummer: " + std::to_string(16 + i) + "\n  Id: " + std::to_string(kPlantation + i) +
                "\n  Kind: 14\n  Gfx: " + std::to_string(100 + 10 * i) +
                "\n  Size: 2, 2\n  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Interval: 60\n    Maxlager: 4\n  EndObj\n";
        }
        buildings = make_buildings(extra, "    Maxlager: 30\n", "Nahrung: 1.3\n");
        const auto& m = buildings.materials();
        const auto type = [&](std::uint32_t id, std::int32_t kind, std::uint8_t ware, std::uint8_t raw,
                              std::uint32_t running, std::uint32_t idle) {
            auto* b = buildings.by_id(id);
            b->prod_kind = kind;
            b->ware = ware;
            b->raw_ware = raw;
            b->produce_amount = b->raw_amount = kTon;
            b->max_idle_cycles = 5;
            b->running_cost = running;
            b->idle_cost = idle;
        };
        namespace pk = assets::prod;
        type(kPlantation, pk::kFarm, kLeaves, assets::ware::kTobaccoField, 30, 15);
        type(kWorkshop, pk::kWorkshop, kGoods, kLeaves, 20, 10);
        type(kFisher, pk::kFisher, buildings.food_ware(), assets::ware::kFish, 5, 0);
        type(kForester, pk::kFarm, m.wood, assets::ware::kTree, 5, 0);
        type(kSmith, pk::kWorkshop, m.tools, assets::ware::kIron, 25, 10);
        type(kSmelter, pk::kWorkshop, assets::ware::kIron, assets::ware::kOre, 25, 10);
        buildings.by_id(kSmelter)->raw2_ware = m.wood;
        buildings.by_id(kSmelter)->raw2_amount = kTon;
        type(kMine, pk::kMine, assets::ware::kOre, assets::ware::kOreMountain, 60, 20);
        assets::ResidentClass smokers;
        smokers.share = 128;
        smokers.max_per_house = 2;
        smokers.needs = {{kGoods, 50}};
        assets::ResidentClass payers = smokers;
        payers.needs.clear();
        payers.tax = 16;  // 3 gold a minute each
        buildings.set_resident_classes({smokers, payers});
        if (shared) {  // a second city on the island's lower half
            for (std::uint32_t y = 55; y < 75; ++y) {
                for (std::uint32_t x = 0; x <= 36; ++x) {
                    world.island(0).map.set_city(x, y, 1, kComputer);
                }
            }
            sim::City c = *world.city(0, 0);
            c.index = 1;
            world.add_city(c);
        }
        for (std::uint8_t i = 0; i < (shared ? 2 : 1); ++i) {
            auto& c = *world.city(0, i);
            c.inhabitants = {40, 0};
            c.satisfaction = {128, 128};
            c.tax_rate = {128, 128};
            c.ensure_ware(assets::ware::kBricks);
            for (const std::uint8_t w :
                 {buildings.food_ware(), m.tools, m.wood, assets::ware::kIron, assets::ware::kOre, kLeaves, kGoods}) {
                c.goods[w] = 50 * kTon;
            }
        }
        // The market's costs stand for all the others of the empire.
        sim::Production market;
        market.x = 32;
        market.y = 88;
        market.enabled = true;
        world.set_production(market);
        for (int i = 0; i < tobacco; ++i) {
            add(i % 3 == 2 ? kWorkshop : kPlantation, shared && i % 2 == 1);
        }
    }
    void add(std::uint32_t id, bool second = false) {
        const int x = 2 * (placed % 17);
        const int y = 2 * (placed / 17) + (second ? 56 : 20);
        ++placed;
        REQUIRE(world.island(0).map.place(*buildings.by_id(id), x, y, 0, 0, kComputer, second ? 1 : 0).ok());
        sim::Production pr;
        pr.x = static_cast<std::uint16_t>(x);
        pr.y = static_cast<std::uint16_t>(y);
        pr.enabled = false;
        world.set_production(pr);
    }
    /// The game minute's books: taxes, running costs, wood built with, and what a sale of `gold` just
    /// now adds to the trade statistics, which then fade as the simulation has them.
    void minute(std::int32_t taxes, std::int32_t costs, std::uint32_t built = 0) {
        auto& c = *world.city(0, 0);
        auto& pl = *world.player(kComputer);
        for (int i = 0; i < 12; ++i) {
            pl.sales = pl.sales * 179 / 180;
        }
        for (int i = 0; i < 6; ++i) {
            c.sales = c.sales * 89 / 90;
        }
        sim::CitySample s;
        s.set(sim::CityFigure::Taxes, taxes);
        s.set(sim::CityFigure::RunningCosts, costs);
        s.set(sim::CityFigure::Sales, c.sales / 480);
        c.ledger.add(buildings.materials().wood, sim::GoodsFlow::Construction, built);
        c.ledger.close_minute(c.goods);
        c.history.close_minute(s);
        pl.money += taxes - costs;
    }
    void sell(std::int32_t gold, bool ship = false) {
        world.player(kComputer)->money += gold;
        world.player(kComputer)->sales += 32 * std::int64_t{gold};
        if (!ship) {
            world.city(0, 0)->sales += 32 * std::int64_t{gold};
        }
    }
    /// Books in which only a sale lifted a computer with little gold out of debt.
    void after_debt() {
        minute(0, 1080);
        sell(10'000);
    }
    /// How many producers of record `id` run; of all but the market for 0.
    std::uint32_t running(std::uint32_t id = 0) const {
        std::uint32_t n = 0;
        for (const sim::Production& pr : world.productions()) {
            const auto* b = buildings.by_sprite(world.islands()[0].map.top(pr.x, pr.y).sprite);
            n += pr.used && pr.enabled && b != nullptr && b->id != 20809 && (id == 0 || b->id == id) ? 1U : 0U;
        }
        return n;
    }
};

}  // namespace

TEST_CASE("ai restarts: gold back out of debt does not start all of an Industrialist's idle producers") {
    using namespace sim::ai;
    for (const auto character : {character::kIndustrialist, character::kSettler}) {
        RestartCity g;
        g.buildings.by_id(20809)->running_cost = 0;
        auto& c = *g.world.city(0, 0);
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        Engine engine(s, state);
        c.capacity = 145 * kTon;
        auto p = g.player();
        p.strategy.character = character;
        const bool industrialist = character == character::kIndustrialist;
        REQUIRE(SupplyTest::demand(engine, c, RestartCity::kGoods) > 0);
        REQUIRE(SupplyTest::net_income(engine, p) == -1080);
        g.after_debt();
        const auto visit = [&](std::int32_t money) {
            g.world.player(kComputer)->money = money;
            SupplyTest::production_switches(engine, p, c);
            return g.running();
        };
        // A sale takes the gold past -1,000 and past 0. The store covers the city.
        CHECK(visit(-3000) == 0);
        CHECK(visit(-900) == (industrialist ? 0U : 81U));
        for (int i = 0; i < 6; ++i) {
            CHECK(visit(i % 2 == 0 ? 600 : -900) == (industrialist ? 0U : 81U));
        }
        // Used up, the goods are made again, by no more than the city needs, and no later visit
        // adds to them or stops them, whichever side of the limits the gold is on.
        c.goods[RestartCity::kGoods] = c.goods[RestartCity::kLeaves] = 2 * kTon;
        const auto needed = visit(600);
        if (industrialist) {
            CHECK(g.running(RestartCity::kPlantation) > 0);
            CHECK(g.running(RestartCity::kWorkshop) > 0);
            CHECK(needed == 6);
            for (const std::int32_t money : {-900, 600, -3000, -3000, 600, -900}) {
                CHECK(visit(money) == needed);
            }
            CHECK(SupplyTest::net_income(engine, p) == -1080 - 3 * 15 - 3 * 10);
        }
        // Gold for hours carries all of them.
        c.goods[RestartCity::kLeaves] = 50 * kTon;
        CHECK(visit(1'000'000) == 81);
    }
}

TEST_CASE("ai restarts: an Industrialist starts for exports only what steady sales pay for") {
    using namespace sim::ai;
    enum class Sales { None, Once, Cheap, Steady };
    for (const auto sales : {Sales::None, Sales::Once, Sales::Cheap, Sales::Steady}) {
        RestartCity g;
        auto& c = *g.world.city(0, 0);
        c.inhabitants = {0, 0};
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        Engine engine(s, state);
        c.capacity = 145 * kTon;
        c.goods[RestartCity::kGoods] = 5 * kTon;
        auto p = g.player();
        p.strategy.character = character::kIndustrialist;
        const auto sell = [&](std::uint32_t tons, std::uint32_t gold) {
            c.ledger.add(RestartCity::kGoods, sim::GoodsFlow::Sold, tons * kTon);
            c.ledger.add(RestartCity::kGoods, sim::GoodsFlow::SoldValue, gold);
        };
        for (int minute = 0; minute < 60; ++minute) {
            if (sales == Sales::Once && minute == 58) {
                sell(52, 6208);
            } else if (sales == Sales::Cheap || sales == Sales::Steady) {
                sell(1, sales == Sales::Cheap ? 10 : 100);
            }
            c.ledger.close_minute(c.goods);
        }
        g.after_debt();
        const auto before = SupplyTest::net_income(engine, p);
        const auto visit = [&](std::int32_t money) {
            g.world.player(kComputer)->money = money;
            SupplyTest::production_switches(engine, p, c);
            return g.running();
        };
        const auto started = visit(600);
        CHECK((started != 0) == (sales == Sales::Steady));
        CHECK(before - SupplyTest::net_income(engine, p) <= (sales == Sales::Steady ? 100 : 0));
        // They earn their keep in debt too.
        CHECK(visit(-3000) == started);
        CHECK(visit(600) == started);
    }
}

TEST_CASE("ai restarts: an Industrialist out of debt starts what its income carries, over all visits and cities") {
    using namespace sim::ai;
    RestartCity g(true);
    g.buildings.by_id(20809)->running_cost = 0;
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    for (std::uint8_t i = 0; i < 2; ++i) {
        g.world.city(0, i)->capacity = 145 * kTon;
    }
    g.world.city(0, 0)->inhabitants[1] = 427;  // taxes for 1,281
    auto p = g.player();
    p.strategy.character = character::kIndustrialist;
    const auto income = SupplyTest::net_income(engine, p);
    REQUIRE(income > 100);
    REQUIRE(income < 300);
    g.after_debt();
    const auto round = [&](std::int32_t money) {
        for (std::uint8_t i = 0; i < 2; ++i) {
            g.world.player(kComputer)->money = money;
            SupplyTest::production_switches(engine, p, *g.world.city(0, i));
        }
        return g.running();
    };
    CHECK(round(-900) == 0);  // the surplus pays the debt first
    const auto started = round(600);
    CHECK(started > 0);
    CHECK(SupplyTest::net_income(engine, p) >= 0);
    CHECK(SupplyTest::net_income(engine, p) < 15);
    for (int i = 0; i < 5; ++i) {
        CHECK(round(600) == started);
    }
    // Better taxes start more of them.
    g.world.city(0, 0)->inhabitants[1] += 100;
    CHECK(round(600) > started);
    CHECK(SupplyTest::net_income(engine, p) >= 0);
}

TEST_CASE("ai restarts: food, wood and the tools' whole chain start in debt") {
    using namespace sim::ai;
    for (const std::int32_t money : {-3000, -900, 600}) {
        RestartCity g;
        for (const auto id : {RestartCity::kFisher, RestartCity::kForester, RestartCity::kSmith, RestartCity::kSmelter,
                              RestartCity::kMine}) {
            g.add(id);
        }
        auto& c = *g.world.city(0, 0);
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        Engine engine(s, state);
        c.capacity = 145 * kTon;
        auto p = g.player();
        p.strategy.character = character::kIndustrialist;
        g.after_debt();
        g.world.player(kComputer)->money = money;
        const auto visit = [&] { SupplyTest::production_switches(engine, p, c); };
        const auto& m = g.buildings.materials();
        visit();
        CHECK(g.running() == 0);  // the stores are full
        for (const std::uint8_t w :
             {g.buildings.food_ware(), m.wood, m.tools, assets::ware::kIron, assets::ware::kOre}) {
            c.goods[w] = 0;
        }
        visit();
        CHECK(g.running(RestartCity::kFisher) == 1);
        CHECK(g.running(RestartCity::kForester) == 1);
        CHECK(g.running(RestartCity::kMine) == 1);
        CHECK(g.running(RestartCity::kSmelter) == 0);  // nothing to smelt yet
        // Each link starts as its raw material arrives.
        c.goods[assets::ware::kOre] = c.goods[m.wood] = 2 * kTon;
        visit();
        CHECK(g.running(RestartCity::kSmelter) == 1);
        c.goods[assets::ware::kIron] = 2 * kTon;
        visit();
        CHECK(g.running(RestartCity::kSmith) == 1);
        CHECK(g.running() == 5);  // and none of the tobacco
    }
}

TEST_CASE("ai restarts: a stopped weaving mill starts in debt once its city has no cloth") {
    using namespace sim::ai;
    for (const bool shipped : {false, true}) {
        for (const std::int32_t money : {-20000, -3000, -900, 600}) {
            RestartCity g;
            auto* mill = g.buildings.by_id(RestartCity::kWorkshop);
            mill->ware = assets::ware::kCloth;
            mill->raw_ware = assets::ware::kWool;
            auto classes = g.buildings.resident_classes();
            classes[0].needs = {{assets::ware::kCloth, 15}};
            g.buildings.set_resident_classes(std::move(classes));
            // Off, a mill keeps the statistics of its last good minutes.
            for (sim::Production& pr : g.world.productions()) {
                if (!pr.enabled) {
                    pr.elapsed = 120;
                    pr.produced = 2 * kTon;
                }
            }
            auto& c = *g.world.city(0, 0);
            c.ensure_ware(assets::ware::kCloth);
            c.ensure_ware(assets::ware::kWool);
            c.goods[assets::ware::kCloth] = 0;
            c.goods[assets::ware::kWool] = 114 * kTon;
            // What ships landed before is gone too.
            for (int minute = 0; minute < 60; ++minute) {
                c.ledger.add(assets::ware::kCloth, sim::GoodsFlow::ShippedIn, shipped ? kTon : 0);
                c.ledger.close_minute(c.goods);
            }
            sim::Simulation s(g.world, g.buildings, g.figures);
            State state;
            Engine engine(s, state);
            c.capacity = 145 * kTon;
            auto p = g.player();
            p.strategy.character = character::kIndustrialist;
            g.after_debt();
            g.world.player(kComputer)->money = money;
            for (int visit = 0; visit < 3; ++visit) {
                SupplyTest::production_switches(engine, p, c);
                CHECK(g.running(RestartCity::kWorkshop) == 1);
                CHECK(g.running() == 1);
            }
        }
    }
}

TEST_CASE("ai restarts: a solvent new town starts its foresters and food as before") {
    using namespace sim::ai;
    // Seeds 3, 18 and 19 of docs/industrialist.md: costs above the taxes, gold in
    // hand that would not last an hour, room in the stores.
    enum class Books { None, Losses, Growth, Sales };
    for (const auto books : {Books::None, Books::Losses, Books::Growth, Books::Sales}) {
        RestartCity g(false, 0);
        for (int i = 0; i < 4; ++i) {
            g.add(RestartCity::kForester);
        }
        g.add(RestartCity::kFisher);
        g.buildings.by_id(20809)->running_cost = 15;
        auto& c = *g.world.city(0, 0);
        c.goods[g.buildings.materials().wood] = c.goods[g.buildings.food_ware()] = 10 * kTon;
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        Engine engine(s, state);
        c.capacity = 145 * kTon;
        auto p = g.player();
        p.strategy.character = character::kIndustrialist;
        for (int k = 0; k < 40 && books != Books::None; ++k) {
            // Growth: more came in than it has left, and went into houses.
            g.minute(books == Books::Growth ? 100 : 0, 50, books == Books::Growth && k % 5 == 0 ? 3 * kTon : 0);
            if (books == Books::Sales && k == 35) {
                g.sell(1500);
            }
        }
        g.world.player(kComputer)->money = 769;
        REQUIRE(SupplyTest::net_income(engine, p) == -15);
        SupplyTest::production_switches(engine, p, c);
        CHECK(g.running(RestartCity::kForester) == 4);
        CHECK(g.running(RestartCity::kFisher) == 1);
    }
}

TEST_CASE("ai restarts: a sale that lifts the Grez case out of debt starts no more than its income carries") {
    using namespace sim::ai;
    // docs/industrialist.md, minutes 255 to 280: -2,605 gold, a loss of about 270 a minute with
    // every plantation off, one sale of 6,208. It builds with the gold at once.
    for (const std::uint32_t payers : {270U, 370U}) {  // 370: the taxes pay the idle costs
        for (const bool ship : {false, true}) {
            RestartCity g;
            g.buildings.by_id(20809)->running_cost = 0;
            auto& c = *g.world.city(0, 0);
            c.inhabitants[1] = payers;
            sim::Simulation s(g.world, g.buildings, g.figures);
            State state;
            Engine engine(s, state);
            c.capacity = 145 * kTon;
            auto p = g.player();
            p.strategy.character = character::kIndustrialist;
            const auto taxes = static_cast<std::int32_t>(3 * payers);
            REQUIRE(SupplyTest::net_income(engine, p) == taxes - 1080);
            auto& money = g.world.player(kComputer)->money;
            money = -2605 - 20 * (taxes - 1080);
            for (int k = 0; k < 20; ++k) {
                g.minute(taxes, 1080);
            }
            REQUIRE(money == -2605);
            g.sell(6208, ship);
            // Seconds later, before the minute's books are closed, and after each further minute.
            SupplyTest::production_switches(engine, p, c);
            // An income of 30 pays for three workshops.
            const std::uint32_t most = payers == 270 ? 0 : 3;
            CHECK(g.running() <= most);
            // The books hold the Kontors' sales for an hour, those of ships only while the average does.
            for (int k = 0; k < (ship ? 6 : 38); ++k) {
                g.minute(taxes, taxes - SupplyTest::net_income(engine, p), k == 0 && payers == 270 ? 3 * kTon : 0);
                SupplyTest::production_switches(engine, p, c);
                CHECK(g.running() <= most);
            }
        }
    }
}

TEST_CASE("ai: an Industrialist near debt makes the tools and bricks it would else buy") {
    using namespace sim::ai;
    for (const bool brick : {false, true}) {
        LongCity g;
        const auto& m = g.buildings.materials();
        const auto ware = brick ? m.bricks : m.tools;
        auto* shop = g.buildings.by_id(20701);
        shop->ware = ware;
        shop->raw_ware = assets::ware::kIron;
        shop->max_idle_cycles = 5;
        g.place(20701, 20, 20);
        g.buildings.by_id(20809)->running_cost = 100;
        g.buildings.by_id(22103)->max_wares2 = 4;
        for (const auto& [x, y] : {std::pair{32, 88}, std::pair{20, 20}}) {
            sim::Production pr;
            pr.x = static_cast<std::uint16_t>(x);
            pr.y = static_cast<std::uint16_t>(y);
            pr.enabled = true;
            g.world.set_production(pr);
        }
        auto& c = *g.world.city(0, 0);
        c.inhabitants = {100};
        c.ensure_ware(std::max({ware, m.bricks, assets::ware::kFood, assets::ware::kIron}));
        g.world.player(kComputer)->money = 3000;
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        Engine engine(s, state);
        c.capacity = 100 * kTon;
        auto p = g.player();
        p.strategy.character = character::kIndustrialist;
        CityPlan plan;
        plan.stage = stage::kSettlers;
        plan.slots[brick ? kSlotStonemason : kSlotToolsmith].count = 1;
        // The city's own target, set as refresh_city does, then the switches: 0 off, 1 bids, 2 works, 3 both.
        const auto refresh = [&](std::uint32_t tons) {
            c.goods[ware] = tons * kTon;
            c.goods[assets::ware::kIron] = 10 * kTon;
            SupplyTest::buy_settings(engine, p, c, plan, 20 * kTon);
            SupplyTest::production_switches(engine, p, c);
            const auto at = std::ranges::find_if(g.world.productions(),
                                                 [](const sim::Production& pr) { return pr.used && pr.y == 20; });
            const auto* trade = c.trade_of(ware);
            return (trade != nullptr && trade->buy ? 1 : 0) + (at->enabled ? 2 : 0);
        };
        CHECK(refresh(10) == 3);
        CHECK(refresh(19) == 3);
        CHECK(refresh(20) == 0);  // enough for its own use: the costs go
        CHECK(refresh(19) == 3);  // and on again before it pays for them
    }
}

TEST_CASE("ai: an Industrialist that lost its capital picks the best city left before it goes to war again") {
    using namespace sim::ai;
    for (const auto character : {character::kIndustrialist, character::kSettler}) {
        Game g;
        const std::uint16_t town = 1;
        const auto colony = g.add_coast_island(40, 72, 50, 17);
        g.food_port(town, 45, 60);
        g.food_port(colony, 45, 0);
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        Engine engine(s, state);
        AiPlayer p;
        p.player = kComputer;
        p.strategy.character = character;
        p.has_city = p.home_valid = true;
        p.island = colony;
        p.home_island = 0;  // razed
        for (const auto island : {colony, town}) {
            auto& plan = p.plans.emplace_back();
            plan.island = island;
            plan.land = 1000;
            plan.stage = island == town ? stage::kSettlers : stage::kColony;
        }
        SupplyTest::refresh_city(engine, p);
        const bool industrialist = character == character::kIndustrialist;
        CHECK((p.home_island == town) == industrialist);
        p.home_island = town;
        const auto rebuilt = [&] {
            const char* gap = SupplyTest::war_supply_gap(engine, p);
            return gap == nullptr || std::string_view(gap) != "home not rebuilt";
        };
        CHECK(rebuilt() != industrialist);
        p.plans[1].stage = stage::kMain;
        CHECK(rebuilt());
    }
}

TEST_CASE("ai: the Industrialist's main city builds its tool chain before the rest of its list") {
    using namespace sim::ai;
    enum class Case {
        Smelter,   // ore comes from its colony: the smelter now
        Smith,     // a smelter stands
        Wait,      // no tools yet, but they come in
        Dry,       // no tools and none come in
        Fresh,     // the same, new at its stage
        Mine,      // tools for the mine, not for its workshops: it waits for those
        Hungry,    // food short
        Poor,      // running costs beyond its income, long at its stage
        Growing,   // the same, new at its stage
        Locked,    // toolsmith not unlocked
        NoOre,     // neither ore nor a vein anywhere
        Done,      // the whole chain stands
        District,  // a mature city plans its chain in develop_district
    };
    const auto decide = [](std::uint8_t character, Case scenario, bool classic = false) {
        Game g;
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 22401\n  Kind: 34\n  Gfx: 42\n  Size: 1, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 2\n    Kosten: 60, 20\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Werkzeug: 10\n    Money: 1000\n  EndObj\n"
            "  @Nummer: 14\n  Id: 20521\n  Kind: 14\n  Gfx: 50\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Ware: 10\n    Rohstoff: 2\n    Kosten: 25, 10\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Werkzeug: 3\n    Money: 200\n  EndObj\n"
            "  @Nummer: 15\n  Id: 20515\n  Kind: 14\n  Gfx: 60\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Ware: 22\n    Rohstoff: 10\n    Kosten: 25, 10\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Werkzeug: 3\n    Money: 150\n  EndObj\n",
            "    Maxlager: 30\n", "Nahrung: 1.3\n");
        REQUIRE(g.buildings.by_id(20521)->ware == assets::ware::kIron);
        REQUIRE(g.buildings.by_id(20521)->raw_ware == assets::ware::kOre);
        const std::uint16_t home = 1;
        const auto colony = g.add_coast_island(40, 72, 50, 17);
        g.food_port(home, 45, scenario == Case::Hungry ? 0 : 100);
        g.food_port(colony, 45, 0);
        auto& c = *g.world.city(home, 0);
        c.inhabitants = {0, 120};
        const auto tools = g.buildings.materials().tools;
        c.ensure_ware(tools);
        c.goods[g.buildings.food_ware()] = scenario == Case::Hungry ? 0 : 60 * kTon;
        c.goods[tools] = (scenario == Case::Mine                                                       ? 12U
                          : scenario == Case::Wait || scenario == Case::Dry || scenario == Case::Fresh ? 0U
                                                                                                       : 20U) *
                         kTon;
        for (std::size_t i = 0; i < sim::GoodsLedger::kQuarterMinutes; ++i) {
            const bool comes = scenario == Case::Wait || scenario == Case::Mine;
            c.ledger.add(tools, sim::GoodsFlow::Bought, comes ? kTon : 0);
            c.ledger.close_minute(c.goods);
        }
        if (scenario == Case::Locked) {
            g.buildings.by_id(20515)->infra = 20;
        }
        if (scenario == Case::Mine) {
            assets::IslandHeader::Deposit vein;
            vein.ware = assets::ware::kOre;
            vein.x = 10;
            vein.y = 5;
            vein.kind = 1;
            vein.amount = 200 * kTon;
            g.world.island(home).header.deposits.push_back(vein);
        }
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        g.world.player(kComputer)->money = scenario == Case::Poor || scenario == Case::Growing ? 400 : 100'000;
        const bool fresh = scenario == Case::Fresh || scenario == Case::Growing;
        g.world.set_time_ms(fresh ? 60'000 : kToolGrowthMinutes * 60'000);
        State state;
        Engine engine(s, state);
        AiPlayer p;
        p.player = kComputer;
        p.island = home;
        p.has_city = p.home_valid = true;
        p.home_island = home;
        p.budget = 10;
        p.strategy.character = character;
        for (const auto island : {home, colony}) {
            CityPlan plan;
            plan.island = island;
            plan.land = 1000;
            plan.stage = island == home ? stage::kMain : stage::kColony;
            const bool mined = scenario != Case::Mine && scenario != Case::NoOre;
            plan.slots[kSlotIronMine].count = island == colony && mined ? 1 : 0;
            p.plans.push_back(plan);
        }
        auto& plan = p.plans.front();
        plan.slots[kSlotSmelter].count = scenario == Case::Smith || scenario == Case::Done ? 1 : 0;
        plan.slots[kSlotToolsmith].count = scenario == Case::Done ? 1 : 0;
        if (scenario == Case::District) {
            plan.stage = stage::kCitizens;
            plan.slots[kSlotHouses].count = kDistrictHouses;
        }
        const bool held = SupplyTest::tools_first(engine, p, c, plan);
        CHECK(held || p.stack.empty());
        return std::pair{held, p.stack.empty() ? std::uint8_t{0} : p.search.slot};
    };
    const auto check = [&](Case scenario, bool held, std::uint8_t slot = 0) {
        const auto [holds, builds] = decide(character::kIndustrialist, scenario);
        CHECK(holds == held);
        CHECK(builds == slot);
    };
    check(Case::Smelter, true, kSlotSmelter);
    check(Case::Smith, true, kSlotToolsmith);
    check(Case::Wait, true);
    check(Case::Dry, false);
    check(Case::Fresh, true);
    check(Case::Mine, true);
    check(Case::Hungry, false);
    check(Case::Poor, false);
    check(Case::Growing, true);
    check(Case::Locked, false);
    check(Case::NoOre, false);
    check(Case::Done, false);
    check(Case::District, false);
    for (const auto other : {character::kTrader, character::kConqueror, character::kSettler, character::kAggressor}) {
        CHECK(!decide(other, Case::Smelter).first);
    }
    CHECK(!decide(character::kIndustrialist, Case::Smelter, true).first);  // the original's computers
}

TEST_CASE("ai: the Industrialist's main city gets a stonemason when its tool chain lacks bricks") {
    // A rich city skips the order with the quarry and the next one asks for none.
    using namespace sim::ai;
    struct Town {
        std::uint16_t quarries = 0;
        std::uint16_t masons = 0;
        std::uint32_t bricks = 0;       // tons
        std::uint32_t tools = 20;       // tons
        std::uint8_t quarry_tries = 0;  // searches that found no rock
        std::uint8_t mason_tries = 0;
        bool rock = true;  // a slope beside rock in its land
        std::int32_t money = 20'000;
        std::uint8_t locked = 0;  // 1 the quarry, 2 the toolsmith
        std::uint8_t stage = stage::kMain2;
    };
    const auto decide = [](const Town& t, std::uint8_t character = character::kIndustrialist, bool classic = false) {
        Game g;
        const auto works = [](int n, int id, int kind, const char* size, const char* prod, const char* cost) {
            return "  @Nummer: " + std::to_string(n) + "\n  Id: " + std::to_string(id) +
                   "\n  Kind: " + std::to_string(kind) + "\n  Gfx: " + std::to_string(10 * n) + "\n  Size: " + size +
                   "\n  Objekt: HAUS_PRODTYP\n" + prod + "  EndObj\n  Objekt: HAUS_BAUKOST\n" + cost + "  EndObj\n";
        };
        g.buildings = make_buildings(
            works(13, 22401, 34, "1, 2", "    Kind: 3\n    Ware: 2\n    Kosten: 60, 20\n",
                  "    Werkzeug: 10\n    Ziegel: 5\n    Money: 1000\n") +
                works(14, 20521, 14, "2, 2", "    Kind: 1\n    Ware: 10\n    Rohstoff: 2\n    Kosten: 25, 10\n",
                      "    Werkzeug: 3\n    Ziegel: 4\n    Money: 200\n") +
                works(15, 20515, 14, "2, 2", "    Kind: 1\n    Ware: 22\n    Rohstoff: 10\n    Kosten: 25, 10\n",
                      "    Werkzeug: 3\n    Ziegel: 5\n    Money: 150\n") +
                works(16, 22407, 34, "1, 2", "    Kind: 11\n    Ware: 54\n", "    Werkzeug: 6\n    Money: 150\n") +
                works(17, 20513, 14, "2, 2", "    Kind: 1\n    Ware: 24\n    Rohstoff: 54\n",
                      "    Werkzeug: 5\n    Money: 100\n") +
                "  @Nummer: 18\n  Id: 22201\n  Kind: 15\n  Gfx: 180\n  Size: 3, 3\n"
                "  @Nummer: 19\n  Id: 22302\n  Kind: 31\n  Gfx: 190\n  Size: 1, 1\n",
            "    Maxlager: 30\n", "Nahrung: 1.3\n");
        if (t.locked != 0) {
            g.buildings.by_id(t.locked == 1 ? 22407 : 20515)->infra = 20;
        }
        const std::uint16_t home = 1;
        g.food_port(home, 45, 0);
        auto& c = *g.world.city(home, 0);
        c.inhabitants = {0, 120};
        const auto& m = g.buildings.materials();
        for (const auto& [ware, tons] : std::initializer_list<std::pair<std::uint8_t, std::uint32_t>>{
                 {g.buildings.food_ware(), 60U}, {m.tools, t.tools}, {m.wood, 30U}, {m.bricks, t.bricks}}) {
            c.ensure_ware(ware);
            c.goods[ware] = tons * kTon;
        }
        // A mountain; its slope is in the town's land or just outside.
        auto& map = g.world.island(home).map;
        REQUIRE(map.place(*g.buildings.by_id(22201), 30, 20, 0, 0).ok());
        REQUIRE(map.place(*g.buildings.by_id(22302), 33, 21, 0, 0).ok());
        map.set_city(33, 21, t.rock ? c.index : sim::MapCell::kNoCity, kComputer);
        assets::IslandHeader::Deposit vein;
        vein.ware = assets::ware::kOre;
        vein.x = 10;
        vein.y = 5;
        vein.kind = 1;
        vein.amount = 200 * kTon;
        g.world.island(home).header.deposits.push_back(vein);
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        g.world.player(kComputer)->money = t.money;
        g.world.set_time_ms(kToolGrowthMinutes * 60'000);
        State state;
        Engine engine(s, state);
        AiPlayer p;
        p.player = kComputer;
        p.island = home;
        p.has_city = p.home_valid = true;
        p.home_island = home;
        p.budget = 10;
        p.strategy.character = character;
        auto& plan = p.plans.emplace_back();
        plan.island = home;
        plan.land = 1000;
        plan.stage = t.stage;
        plan.slots[kSlotQuarry].count = t.quarries;
        plan.slots[kSlotQuarry].attempts = t.quarry_tries;
        plan.slots[kSlotStonemason].count = t.masons;
        plan.slots[kSlotStonemason].attempts = t.mason_tries;
        const bool held = SupplyTest::tools_first(engine, p, c, plan);
        CHECK(held == !p.stack.empty());  // it never holds the list without an order
        return p.stack.empty() ? kNoSlot : p.search.slot;
    };
    CHECK(decide({}) == kSlotQuarry);
    CHECK(decide({.stage = stage::kMain}) == kSlotQuarry);
    CHECK(decide({.stage = stage::kCitizens}) == kSlotQuarry);
    CHECK(decide({.quarries = 1}) == kSlotStonemason);
    // Controls: nothing is ordered, and the list goes on.
    CHECK(decide({.quarries = 1, .masons = 1}) == kNoSlot);
    CHECK(decide({.quarry_tries = 1}) == kNoSlot);
    CHECK(decide({.rock = false}) == kNoSlot);  // the one search waits for the rock
    CHECK(decide({.quarries = 1, .mason_tries = 1}) == kNoSlot);
    CHECK(decide({.tools = 5}) == kNoSlot);                 // the quarry takes 6 t
    CHECK(decide({.quarries = 1, .tools = 4}) == kNoSlot);  // the stonemason 5 t
    CHECK(decide({.money = 100}) == kNoSlot);
    CHECK(decide({.locked = 1}) == kNoSlot);
    CHECK(decide({.locked = 2}) == kNoSlot);
    CHECK(decide({.bricks = 14}) == kNoSlot);  // enough for the whole chain (the mine has no site here)
    CHECK(decide({.bricks = 13}) == kSlotQuarry);
    for (const auto other : {character::kTrader, character::kConqueror, character::kSettler, character::kAggressor}) {
        CHECK(decide({}, other) == kNoSlot);
    }
    CHECK(decide({}, character::kIndustrialist, true) == kNoSlot);  // the original's computers
}

TEST_CASE("ai: an Industrialist left with colonies alone settles its home colony") {
    using namespace sim::ai;
    Game g;
    const std::uint16_t home = 1;
    const auto other = g.add_coast_island(40, 72, 50, 17);
    g.food_port(home, 45, 0);
    g.food_port(other, 45, 0);
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    AiPlayer p;
    p.player = kComputer;
    p.island = home;
    p.has_city = p.home_valid = true;
    p.home_island = home;
    const auto stage_after = [&](std::uint8_t character, std::uint32_t land, bool at_home = true,
                                 std::uint8_t initial = stage::kColony) {
        p.strategy.character = character;
        p.home_island = at_home ? home : other;
        p.stack.clear();
        p.budget = 10;
        p.plans.clear();
        CityPlan plan;
        plan.island = home;
        plan.land = land;
        plan.stage = initial;
        p.plans.push_back(plan);
        SupplyTest::run_stage(engine, p, *g.world.city(home, 0), p.plans.front());
        return p.plans.front().stage;
    };
    const auto land = g.world.balance().ai_colony_below_land;
    CHECK(stage_after(character::kIndustrialist, land) == stage::kPioneers);
    CHECK(stage_after(character::kIndustrialist, land, true, stage::kTimber) == stage::kFounded);
    CHECK(stage_after(character::kIndustrialist, land - 1) == stage::kColony);  // too small to live on
    CHECK(stage_after(character::kIndustrialist, land, false) == stage::kColony);
    CHECK(stage_after(character::kSettler, land) == stage::kColony);
    g.world.city(other, 0)->inhabitants = {30};  // people elsewhere: it stays a colony
    CHECK(stage_after(character::kIndustrialist, land) == stage::kColony);
}

TEST_CASE("ai: an Industrialist never gives up the last colony it settles, other towns as before") {
    using namespace sim::ai;
    Game g;
    const std::uint16_t home = 1;
    const auto other = g.add_coast_island(40, 72, 50, 17);
    g.food_port(home, 45, 0);
    g.food_port(other, 45, 0);
    g.world.set_time_ms(std::uint64_t{g.world.balance().ai_pioneers_abandon_seconds} * 1000);
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    // Whether the home, empty and without a new house since time 0, is given up.
    const auto left = [&](std::uint8_t character, std::uint8_t reached, std::uint16_t farms,
                          std::uint8_t at = stage::kPioneers, unsigned elsewhere = 0) {
        AiPlayer p;
        p.player = kComputer;
        p.island = home;
        p.has_city = p.home_valid = true;
        p.home_island = home;
        p.budget = 10;
        p.max_stage = reached;
        p.strategy.character = character;
        g.world.city(other, 0)->inhabitants = {elsewhere};
        CityPlan plan;
        plan.island = home;
        plan.stage = at;
        plan.land = g.world.balance().ai_colony_below_land;
        plan.slots[kSlotSheep].count = farms;
        p.plans.push_back(plan);
        SupplyTest::run_stage(engine, p, *g.world.city(home, 0), p.plans.front());
        return (p.plans.front().flags & city_flag::kAbandon) != 0;
    };
    CHECK(!left(character::kIndustrialist, stage::kCitizens, 1));
    CHECK(left(character::kSettler, stage::kCitizens, 1));
    CHECK(left(character::kIndustrialist, stage::kPioneers, 1));  // its first town, on a poor site
    CHECK(left(character::kIndustrialist, stage::kCitizens, 0));  // nothing but a Kontor to lose
    CHECK(left(character::kIndustrialist, stage::kCitizens, 1, stage::kPioneers, 30));  // people elsewhere
}

TEST_CASE("ai: Industrialist growth follows land and coverage independently of the saved home") {
    using namespace sim::ai;
    Game g;
    const std::uint16_t large = 1;
    const auto small = g.add_coast_island(40, 72, 50, 17);
    g.food_port(large, 45, 200);
    g.food_port(small, 45, 100);
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    AiPlayer p;
    p.player = kComputer;
    p.strategy.character = character::kIndustrialist;
    p.has_city = p.home_valid = true;
    p.home_island = small;
    for (const auto island : {small, large}) {
        auto& plan = p.plans.emplace_back();
        plan.island = island;
        plan.land = engine.free_land_for(island, 0, nullptr);
        plan.stage = stage::kCitizens;
        plan.slots[kSlotHouses].count = kDistrictHouses;
        g.world.city(island, 0)->goods[g.buildings.food_ware()] = 60 * 32;
    }
    const auto allowed = [&](std::uint16_t island) {
        p.island = island;
        return engine.district_growth_allowed(p);
    };
    CHECK(!allowed(small));
    CHECK(allowed(large));
    g.world.city(small, 0)->food_ratio = 127;
    CHECK(allowed(large));
    g.world.city(small, 0)->food_ratio = 128;
    g.world.city(large, 0)->food_ratio = 127;
    CHECK(!allowed(large));
    CHECK(!allowed(small));
    g.world.city(large, 0)->food_ratio = 128;

    // A few disputed tiles either way and a different visit order must not move growth.
    p.plans[0].land = p.plans[1].land + 1;
    CHECK(allowed(large));
    CHECK(!allowed(small));
    std::swap(p.plans[0], p.plans[1]);
    p.plans[1].land -= 2;
    CHECK(!allowed(small));
    CHECK(allowed(large));
    p.plans[1].slots[kSlotHouses].count += 2 * kDistrictHouses;
    CHECK(allowed(small));
    CHECK(!allowed(large));
    CHECK(p.home_island == small);
    CHECK(p.home_city == 0);
}

TEST_CASE("ai: Industrialist concentrates districts until the capital runs out of sites") {
    using namespace sim::ai;
    LongCity g;
    auto p = g.player();
    p.home_valid = true;
    p.home_island = p.island;
    p.home_city = p.city;
    const auto food = g.buildings.food_ware();
    auto& home = *g.world.city(0, 0);
    home.inhabitants = {2};
    home.ensure_ware(food);
    home.goods[food] = 60 * 32;
    auto colony = home;
    for (std::uint8_t i = 0; i < 3; ++i) {
        if (i) {
            colony.index = i;
            g.world.add_city(colony);
        }
        auto& plan = p.plans.emplace_back();
        plan.city = i;
        plan.land = kGrowFrom;
        plan.stage = stage::kCitizens;
        plan.slots[kSlotHouses].count = kDistrictHouses;
    }
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    const auto allowed = [&](std::uint8_t city) {
        p.city = city;
        return engine.district_growth_allowed(p);
    };
    p.strategy.character = character::kSettler;
    CHECK(allowed(0));
    CHECK(allowed(1));
    CHECK(allowed(2));
    p.strategy.character = character::kIndustrialist;
    CHECK(allowed(0));
    CHECK(engine.district_growth_allowed(p, Engine::Growth::Frontier));
    CHECK(!allowed(1));
    CHECK(!engine.district_growth_allowed(p, Engine::Growth::Frontier));
    CHECK(!engine.district_growth_allowed(p, Engine::Growth::ScaledOrder));
    p.plans.front().slots[kSlotHouses].fail_level = kNoSiteLevel;
    CHECK(!allowed(1));
    auto ship = sim::make_ship("Spare", 40, 45, kShipFigure, kComputer, 2);
    ship.cargo.resize(4);
    g.world.add_ship(ship);
    CHECK(allowed(1));
    CHECK(engine.district_growth_allowed(p, Engine::Growth::Frontier));
    CHECK(!allowed(2));
    g.world.ships().back().route.active = true;
    CHECK(!allowed(1));
    g.world.ships().back().route.active = false;
    const auto wood = g.buildings.materials().wood;
    g.world.city(0, 1)->goods[wood] = 0;
    CHECK(!allowed(1));
    g.world.city(0, 1)->goods[wood] = 20 * 32;
    CHECK(allowed(1));
    g.world.city(0, 1)->goods[food] = 0;
    CHECK(!allowed(1));
    g.world.city(0, 1)->goods[food] = 60 * 32;
    g.world.city(0, 0)->food_ratio = 127;
    CHECK(!allowed(1));
    g.world.city(0, 0)->food_ratio = 128;
    sim::Production workshop;
    workshop.x = 30;
    workshop.y = 94;
    workshop.enabled = true;
    g.world.set_production(workshop);
    g.buildings.by_id(20990)->running_cost = 100;
    CHECK(!allowed(1));
    // A good its people lack holds the capital's houses, not the producers of that good.
    const auto supply = [&](std::uint8_t city) {
        p.city = city;
        return engine.district_growth_allowed(p, Engine::Growth::Supply);
    };
    g.buildings.by_id(20990)->running_cost = 0;
    CHECK(allowed(0));
    std::vector<assets::ResidentClass> classes(1);
    classes[0].needs = {{assets::ware::kCloth, 100}};
    g.buildings.set_resident_classes(std::move(classes));
    CHECK(!allowed(0));
    CHECK(supply(0));
    CHECK(!supply(1));
    p.strategy.character = character::kSettler;
    CHECK(!supply(0));
}

TEST_CASE("ai: an Industrialist's order grows its settlers' houses before their luxuries come") {
    using namespace sim::ai;
    LongCity g;
    auto p = g.player();
    p.home_valid = true;
    p.home_island = p.island;
    p.home_city = p.city;
    const auto food = g.buildings.food_ware();
    std::vector<assets::ResidentClass> classes(3);
    classes[1].needs = {{assets::ware::kAlcohol, 100}};
    classes[2].needs = {{assets::ware::kAlcohol, 100}};
    g.buildings.set_resident_classes(std::move(classes));
    auto& home = *g.world.city(0, 0);
    home.inhabitants = {1, 2};
    home.ensure_ware(food);
    home.goods[food] = 60 * 32;
    auto& plan = p.plans.emplace_back();
    plan.city = p.city;
    plan.land = kGrowFrom;
    plan.stage = stage::kMain;
    plan.slots[kSlotHouses].count = 32;
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    using Growth = Engine::Growth;
    p.strategy.character = character::kIndustrialist;
    CHECK(engine.district_growth_allowed(p, Growth::ScaledOrder));
    CHECK(!engine.district_growth_allowed(p));  // rolling districts still wait for every good
    CHECK(!engine.district_growth_allowed(p, Growth::Frontier));
    // With ore at hand the toolsmith comes first (tools_first).
    assets::IslandHeader::Deposit vein;
    vein.ware = assets::ware::kOre;
    vein.kind = 1;
    vein.amount = 200 * kTon;
    g.world.island(0).header.deposits.push_back(vein);
    CHECK(!engine.district_growth_allowed(p, Growth::ScaledOrder));
    p.plans.front().slots[kSlotToolsmith].count = 1;
    CHECK(engine.district_growth_allowed(p, Growth::ScaledOrder));
    // Food and income hold the order as before.
    g.world.city(0, 0)->food_ratio = 127;
    CHECK(!engine.district_growth_allowed(p, Growth::ScaledOrder));
    g.world.city(0, 0)->food_ratio = 128;
    sim::Production workshop;
    workshop.x = 30;
    workshop.y = 94;
    workshop.enabled = true;
    g.world.set_production(workshop);
    g.buildings.by_id(20990)->running_cost = 100;
    CHECK(!engine.district_growth_allowed(p, Growth::ScaledOrder));
    g.buildings.by_id(20990)->running_cost = 0;
    CHECK(engine.district_growth_allowed(p, Growth::ScaledOrder));
    // Citizens leave without their goods.
    g.world.city(0, 0)->inhabitants = {1, 2, 1};
    CHECK(!engine.district_growth_allowed(p, Growth::ScaledOrder));
    for (const auto other : {character::kTrader, character::kConqueror, character::kSettler, character::kAggressor}) {
        p.strategy.character = other;
        CHECK(engine.district_growth_allowed(p, Growth::ScaledOrder));
        g.world.city(0, 0)->inhabitants = {1, 2};
        CHECK(engine.district_growth_allowed(p, Growth::ScaledOrder));
        CHECK(engine.district_growth_allowed(p) == false);
        g.world.city(0, 0)->inhabitants = {1, 2, 1};
    }
}

TEST_CASE("ai: a rich, supplied Industrialist capital adds a bounded district of houses during a deficit") {
    // docs/industrialist.md: Grez stood at the merchants' 40 houses with 40,127 gold and -846 a minute.
    using namespace sim::ai;
    struct Setup {
        std::uint8_t character = character::kIndustrialist;
        std::uint8_t at = stage::kMerchants;
        std::uint32_t houses = 40;
        std::uint32_t land = 8000;  // eight times the order: 320 houses
        std::uint32_t pioneers = 0;
        std::int32_t money = 40'127;
        std::int32_t loss = 846;
        std::uint32_t tax = 32;
        std::uint8_t food_ratio = 128;
        std::uint32_t food = 60 * kTon;
        std::uint32_t cloth = 25 * kTon;
        std::uint32_t wood = 20 * kTon;
        std::uint8_t content = 128;
        bool served = true;
        bool vein = false;
        bool mine_waits = false;
        bool founding = false;
        bool larger_city = false;
    };
    const auto builds = [](const Setup& set) {
        LongCity g;
        std::vector<assets::ResidentClass> classes(2);
        classes[1].max_per_house = 6;
        classes[1].tax = set.tax;
        classes[1].needs = {{assets::ware::kCloth, 4}};
        classes[1].public_needs = std::vector<assets::ServiceBits>{sim::house_service::kKapelle};
        g.buildings.set_resident_classes(std::move(classes));
        if (set.vein) {
            assets::IslandHeader::Deposit vein;
            vein.ware = assets::ware::kOre;
            vein.kind = 1;
            vein.amount = 200 * kTon;
            g.world.island(0).header.deposits.push_back(vein);
        }
        auto& c = *g.world.city(0, 0);
        c.inhabitants = {0, 160};
        c.satisfaction = {128, set.content};
        c.food_ratio = set.food_ratio;
        c.supply.resize(256);
        c.supply[assets::ware::kCloth].ratio = 128;
        c.ensure_ware(assets::ware::kCloth);
        c.ensure_ware(g.buildings.food_ware());
        c.goods[g.buildings.food_ware()] = set.food;
        c.goods[assets::ware::kCloth] = set.cloth;
        c.goods[g.buildings.materials().wood] = set.wood;
        sim::Production workshop;
        workshop.x = 30;
        workshop.y = 94;
        workshop.enabled = true;
        g.world.set_production(workshop);
        g.buildings.by_id(20990)->running_cost = static_cast<std::uint16_t>(sim::tax_income(c, g.buildings) + set.loss);
        auto p = g.player();
        p.home_valid = true;
        p.home_island = p.island;
        p.home_city = p.city;
        p.strategy.character = set.character;
        p.settle.active = set.founding;
        if (set.larger_city) {
            auto other = c;
            other.index = 1;
            g.world.add_city(other);
            auto& plan = p.plans.emplace_back();
            plan.city = 1;
            plan.land = 2 * set.land;
            plan.stage = stage::kMerchants;
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        g.world.player(kComputer)->money = set.money;
        // The simulation takes the services anew from the map, which has none.
        for (std::uint32_t i = 0; i < set.houses; ++i) {
            sim::House h;
            h.x = static_cast<std::uint16_t>(2 * (i % 8));
            h.y = static_cast<std::uint16_t>(20 + 2 * (i / 8));
            h.city = 0;
            h.resident_class = i < set.pioneers ? 0 : 1;
            h.market = true;
            h.inhabitants64 = 4 * 64;
            h.services = set.served ? sim::house_service::kKapelle : assets::ServiceBits{};
            g.world.add_house(h);
        }
        State state;
        Engine engine(s, state);
        CityPlan plan;
        plan.stage = set.at;
        plan.land = set.land;
        plan.slots[kSlotHouses].count = static_cast<std::uint16_t>(set.houses);
        plan.slots[kSlotIronMine].attempts = set.mine_waits ? 20990 : 0;  // any building's id
        p.plans.insert(p.plans.begin(), plan);
        if (!set.larger_city) {
            CHECK(SupplyTest::net_income(engine, p) == -set.loss);
        }
        (void)SupplyTest::grow_houses(engine, p, *g.world.city(0, 0), p.plans.front(), 40);
        CHECK(p.stack.size() <= 1);  // one house a visit
        return !p.stack.empty() && p.search.slot == kSlotHouses;
    };
    CHECK(builds({}));
    // A district past the order, not the 320 houses of the land; a small island adds none.
    CHECK(builds({.houses = 40 + kDistrictHouses - 1}));
    CHECK(!builds({.houses = 40 + kDistrictHouses}));
    CHECK(!builds({.land = kGrowFrom}));
    // The next houses once the last ones rose.
    CHECK(builds({.pioneers = 3}));
    CHECK(!builds({.pioneers = 4}));
    // The gold lasts half an hour with the cushion, without what a founding keeps.
    CHECK(builds({.money = 30'000}));
    CHECK(!builds({.money = 29'000}));
    CHECK(!builds({.money = 1000}));
    CHECK(!builds({.money = 30'000, .founding = true}));
    CHECK(!builds({.loss = 1300}));
    // Food, cloth, content, services and houses that pay.
    CHECK(!builds({.food_ratio = 127}));
    CHECK(!builds({.food = 0}));
    CHECK(!builds({.cloth = 0}));
    // Half an hour's cloth for the people here is 14 t, with the newcomers 16 t.
    CHECK(!builds({.cloth = 15 * kTon}));
    CHECK(builds({.cloth = 17 * kTon}));
    CHECK(!builds({.content = 0}));
    CHECK(!builds({.served = false}));
    CHECK(!builds({.tax = 0}));
    // Materials, the mine and the toolsmith come first.
    CHECK(!builds({.wood = 0}));
    CHECK(!builds({.mine_waits = true}));
    CHECK(!builds({.vein = true}));
    // The merchants' and later orders of the growth capital only.
    CHECK(builds({.at = stage::kAristocrats}));
    CHECK(!builds({.at = stage::kCitizens2}));
    CHECK(!builds({.larger_city = true}));
    // With an income the land's own number holds as before.
    CHECK(builds({.houses = 40 + kDistrictHouses, .loss = -100}));
    // The other characters never waited for the income, and still do not.
    for (const auto other : {character::kTrader, character::kConqueror, character::kSettler, character::kAggressor}) {
        CHECK(builds({.character = other}));
        CHECK(builds({.character = other, .houses = 40 + kDistrictHouses, .money = 1000}));
    }
}

TEST_CASE("ai: district growth pauses for lost capital coverage and excludes other characters") {
    LongCity g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    auto p = g.player();
    p.home_valid = true;
    p.home_island = p.island;
    p.home_city = p.city;
    p.strategy.character = sim::ai::character::kSettler;
    auto& home = *g.world.city(0, 0);
    home.inhabitants = {2};
    home.ensure_ware(g.buildings.food_ware());
    home.goods[g.buildings.food_ware()] = 60 * 32;
    REQUIRE(engine.district_growth_allowed(p));
    sim::House h;
    h.city = 0;
    h.inhabitants64 = 2 * 64;
    h.resident_class = 1;
    h.market = true;
    g.world.add_house(h);
    CHECK(!engine.district_growth_allowed(p));
    g.world.houses().back().services = sim::house_service::kKapelle;
    REQUIRE(engine.district_growth_allowed(p));
    sim::Production workshop;
    workshop.x = 30;
    workshop.y = 94;
    workshop.enabled = true;
    g.world.set_production(workshop);
    g.buildings.by_id(20990)->running_cost = 100;
    CHECK(!engine.district_growth_allowed(p));
    g.buildings.by_id(20990)->running_cost = 0;
    REQUIRE(engine.district_growth_allowed(p));
    home.food_ratio = 127;
    CHECK(!engine.district_growth_allowed(p));
    home.food_ratio = 128;
    p.strategy.character = sim::ai::character::kTrader;
    CHECK(!engine.district_growth_allowed(p));
    p.strategy.character = sim::ai::character::kSettler;
    p.pirates = true;
    CHECK(!engine.district_growth_allowed(p));
    p.pirates = false;
    CHECK(engine.district_growth_allowed(p));
}

namespace {

void upgrade_classes(assets::BuildingTable& buildings, std::size_t count) {
    std::vector<assets::ResidentClass> classes(count);
    for (auto& tier : classes) {
        tier.max_per_house = 4;
        tier.public_needs = std::vector<assets::ServiceBits>{sim::house_service::kKapelle};
    }
    buildings.set_resident_classes(std::move(classes));
}

sim::House ready_house(std::uint8_t tier, std::uint16_t x = 4) {
    sim::House h;
    h.x = x;
    h.y = 20;
    h.city = 0;
    h.resident_class = tier;
    h.market = h.services_complete = true;
    h.market_distance = 1;
    h.services = sim::house_service::kKapelle;
    h.inhabitants64 = 4 * 64;
    return h;
}

}  // namespace

TEST_CASE("ai: a chapel for pioneers without one waits for no citizens' goods with the Industrialist") {
    using namespace sim::ai;
    const auto builds = [](std::uint8_t character, bool served) {
        LongCity g;
        upgrade_classes(g.buildings, 3);
        auto classes = g.buildings.resident_classes();
        // As in the original a church serves settlers too, so only citizens cannot do without a chapel.
        classes[1].public_needs = std::vector<assets::ServiceBits>{
            static_cast<assets::ServiceBits>(sim::house_service::kKapelle | sim::house_service::kKirche)};
        classes[2].needs.push_back({assets::ware::kAlcohol, 1000});
        classes[2].share = 128;
        g.buildings.set_resident_classes(std::move(classes));
        auto& c = *g.world.city(0, 0);
        c.inhabitants = {20, 100};
        c.ensure_ware(g.buildings.food_ware());
        c.goods[g.buildings.food_ware()] = 60 * 32;
        sim::Simulation s(g.world, g.buildings, g.figures);
        c.capacity = 80 * 32;  // recounted from production records, which this map omits
        auto pioneer = ready_house(0);
        if (!served) {
            pioneer.services = 0;
        }
        g.world.add_house(pioneer);
        State state;
        Engine engine(s, state);
        auto p = g.player();
        p.strategy.character = character;
        auto& plan = p.plans.emplace_back();
        plan.stage = stage::kMain;
        plan.slots[kSlotHouses].count = 24;
        plan.slots[kSlotKapelle].count = 1;
        (void)SupplyTest::need_chapel(engine, p);
        return !p.stack.empty() && p.search.slot == kSlotKapelle;
    };
    CHECK(builds(character::kIndustrialist, false));
    CHECK(!builds(character::kIndustrialist, true));  // served: it would only lift citizens
    CHECK(!builds(character::kSettler, false));
}

TEST_CASE("ai: upgrade budget uses each destination's costs and protects one rise per ware") {
    using namespace sim::ai;
    LongCity g;
    // Include a package's sixth class, and a seventh without a house type.
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 20621\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 1\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Holz: 5\n  EndObj\n"
        "  @Nummer: 14\n  Id: 20641\n  Kind: 14\n  Gfx: 40\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 2\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Werkzeug: 1\n  EndObj\n"
        "  @Nummer: 15\n  Id: 20661\n  Kind: 14\n  Gfx: 50\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 3\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Holz: 3\n    Werkzeug: 4\n    Ziegel: 2\n  EndObj\n"
        "  @Nummer: 16\n  Id: 20681\n  Kind: 14\n  Gfx: 60\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 4\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Ziegel: 6\n  EndObj\n"
        "  @Nummer: 17\n  Id: 20990\n  Kind: 14\n  Gfx: 70\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 5\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Kanon: 1\n  EndObj\n");
    upgrade_classes(g.buildings, 7);
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    auto& c = *g.world.city(0, 0);
    c.capacity = 100 * kTon;
    c.satisfaction.assign(7, 128);
    for (std::uint8_t k = 0; k < 7; ++k) {
        g.world.add_house(ready_house(k, 2 * k));
    }
    g.world.add_house(ready_house(2, 16));
    g.world.add_house(ready_house(2, 18));
    const auto budget = engine.upgrade_materials(c, 2);
    CHECK(budget.forecast.wood == (5 + 2 * 3) * kTon);
    CHECK(budget.forecast.tools == (1 + 2 * 4) * kTon);
    CHECK(budget.forecast.bricks == (6 + 2 * 2) * kTon);
    CHECK(budget.forecast.cannons == kTon);
    CHECK(engine.upgrade_materials(c, 0).forecast.tools == (1 + 4) * kTon);
    CHECK(budget.keep.wood == 5 * kTon);
    CHECK(budget.keep.tools == 4 * kTon);
    CHECK(budget.keep.bricks == 6 * kTon);
    CHECK(budget.keep.cannons == kTon);
    const auto& m = g.buildings.materials();
    const auto check = [&](std::uint8_t w, auto field, std::uint32_t tons) {
        assets::BuildingType::BuildCost spend{};
        spend.*field = kTon;
        c.ensure_ware(w);
        c.goods[w] = (tons + 1) * kTon - 1;
        CHECK(!engine.keeps_upgrades(c, spend));
        ++c.goods[w];
        CHECK(engine.keeps_upgrades(c, spend));
        c.goods[w] = 0;
    };
    using Cost = assets::BuildingType::BuildCost;
    check(m.wood, &Cost::wood, 5);
    check(m.tools, &Cost::tools, 4);
    check(m.bricks, &Cost::bricks, 6);
    check(m.cannons, &Cost::cannons, 1);
    c.capacity = 7 * kTon;
    CHECK(engine.upgrade_materials(c, 2).forecast.wood == c.capacity);
}

TEST_CASE("ai: upgrade budget releases stock as soon as the house cannot rise") {
    LongCity g;
    upgrade_classes(g.buildings, 2);
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    auto& c = *g.world.city(0, 0);
    c.capacity = 100 * 32;
    c.satisfaction = {128, 128};
    g.world.add_house(ready_house(0));
    auto& h = g.world.houses().back();
    const auto held = [&] { return engine.upgrade_materials(c).keep.wood; };
    REQUIRE(held() == 3 * 32);
    h.services = 0;
    CHECK(held() == 0);
    h.services = sim::house_service::kKapelle;
    --h.inhabitants64;
    CHECK(held() == 0);
    ++h.inhabitants64;
    c.satisfaction[1] = 127;
    CHECK(held() == 0);
    c.satisfaction[1] = 128;
    c.food_ratio = 127;
    CHECK(held() == 0);
    c.food_ratio = 128;
    c.material_lock = true;
    CHECK(held() == 0);
    c.material_lock = false;
    h.services_complete = false;
    CHECK(held() == 0);
    h.services_complete = true;
    CHECK(held() == 3 * 32);
    c.capacity = 2 * 32;
    CHECK(held() == 0);
    c.capacity = 100 * 32;
    h.resident_class = 1;
    CHECK(held() == 0);
}

TEST_CASE("ai: a district keeps one upgrade in stock and reopens chapel placement for a new pioneer") {
    for (const auto character : {sim::ai::character::kTrader, sim::ai::character::kAggressor}) {
        for (const auto& [wood, tools] : {std::pair{4U, 1U}, std::pair{5U, 0U}, std::pair{5U, 1U}}) {
            LongCity g;
            upgrade_classes(g.buildings, 2);
            auto& city = *g.world.city(0, 0);
            city.inhabitants = {20, 6};
            const auto& m = g.buildings.materials();
            city.goods[m.wood] = wood * 32;
            city.goods[m.tools] = tools * 32;
            sim::Simulation s(g.world, g.buildings, g.figures);
            city.capacity = 80 * 32;
            g.world.add_house(ready_house(0));
            sim::ai::State state;
            state.initialised = true;
            auto& p = state.players.emplace_back(g.player());
            p.strategy.character = character;
            p.cities = p.surveyed = 1;
            auto& plan = p.plans.emplace_back();
            plan.stage = sim::ai::stage::kCitizens;
            plan.slots[sim::ai::kSlotHouses].count = 48;
            auto& chapel = plan.slots[sim::ai::kSlotKapelle];
            chapel.fail_level = 2;
            chapel.attempts = 2;
            p.stack = {sim::ai::kHouses};
            p.search.slot = sim::ai::kSlotHouses;
            p.search.building = 20605;
            p.search.best = 1;
            p.search.best_x0 = 26;
            p.search.best_y0 = 88;
            sim::ai::Engine engine(s, state);
            engine.tick(50);
            const bool built = wood == 5;
            CHECK((g.world.house(0, 26, 88) != nullptr) == built);
            CHECK(chapel.fail_level == (built ? 0 : 2));
            CHECK(chapel.attempts == (built ? 0 : 2));
            CHECK(city.stock(m.wood) == (built ? 3 : wood) * 32);
            CHECK(city.stock(m.tools) == tools * 32);
        }
    }
}

TEST_CASE("ai: a busy district saves for a second toolsmith and spends the last upgrade reserve") {
    enum class Case { Save, Early, Stocked, Covered, Exports, Idle, Iron, NoSite, Poor, Timeout, Classic, Flat };
    const auto check_smith = [](auto character, Case scenario) {
        LongCity g;
        upgrade_classes(g.buildings, 2);
        auto& city = *g.world.city(0, 0);
        const auto& m = g.buildings.materials();
        auto& smith = *g.buildings.by_id(20990);
        smith.ware = m.tools;
        smith.raw_ware = assets::ware::kIron;
        smith.interval = 60;
        smith.raw_amount = smith.produce_amount = 32;
        smith.build_cost.tools = 3 * 32;
        smith.build_cost.money = 500;
        // One busy smith makes 15 t a quarter. Vary only the ready ascent's tool bill.
        const auto bill = scenario == Case::Stocked ? 1U : scenario == Case::Covered ? 16U : 30U;
        g.buildings.by_id(20621)->build_cost.tools = bill * 32;
        city.inhabitants = {20, 6};
        city.ensure_ware(smith.raw_ware);
        city.goods[smith.raw_ware] = 45 * 32;
        city.goods[m.tools] = (scenario == Case::Save || scenario == Case::Timeout ? 2 : 3) * 32;
        city.ensure_ware(g.buildings.food_ware());
        city.goods[g.buildings.food_ware()] = 60 * 32;
        sim::Rules rules;
        const bool save = scenario == Case::Save;
        const bool build = save || scenario == Case::Early;
        // stock_change needs a closed minute before the quarter.
        const auto minutes = scenario == Case::Timeout ? 25U : 16U;
        // A smith only while the stock falls; a flat low stock is a city spending on upgrades.
        const bool falls = scenario != Case::Flat;
        const auto output = scenario == Case::Idle ? 8U : 32U;
        const auto iron_draw = scenario == Case::Iron ? 3U * 32 : 32U;
        const bool use = scenario != Case::Exports;
        rules.bugs.classic_ai = scenario == Case::Classic;
        city.material_lock = scenario == Case::NoSite || scenario == Case::Poor || scenario == Case::Timeout;
        if (scenario == Case::Early || scenario == Case::Flat || scenario == Case::Stocked ||
            scenario == Case::Covered) {
            city.goods[m.tools] = 8 * 32;
        }
        if (falls) {
            city.goods[m.tools] += minutes;
        }
        if (scenario == Case::Poor) {
            g.world.player(kComputer)->money = 100;
        }
        for (unsigned i = 0; i < minutes; ++i) {
            city.goods[m.tools] -= falls ? 1 : 0;
            city.ledger.add(m.tools, sim::GoodsFlow::Produced, output);
            city.ledger.add(m.tools, use ? sim::GoodsFlow::Construction : sim::GoodsFlow::Sold, 32);
            city.ledger.add(smith.raw_ware, sim::GoodsFlow::Workshops, iron_draw);
            city.ledger.close_minute(city.goods);
        }
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        // Simulation recounts storage from production records, which this map fixture omits.
        city.capacity = 80 * 32;
        g.world.add_house(ready_house(0));
        sim::ai::State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character;
        p.cities = p.surveyed = 1;
        p.stack = {sim::ai::kDevelop};
        auto& plan = p.plans.emplace_back();
        plan.stage = sim::ai::stage::kCitizens;
        plan.land = 3000;
        plan.slots[sim::ai::kSlotHouses].count = 48;
        plan.slots[sim::ai::kSlotToolsmith].count = 1;
        plan.slots[sim::ai::kSlotToolsmith].fail_level = scenario == Case::NoSite ? 2 : 0;
        sim::ai::Engine engine(s, state);
        g.world.set_time_ms(6000);
        engine.tick(50);
        CHECK(!city.material_lock);
        if (save) {
            engine.tick(50);
            CHECK(p.reserved.empty());
            city.goods[m.tools] += 32;
            p.stack = {sim::ai::kDevelop};
        }
        engine.tick(50);
        CHECK((p.search.slot == sim::ai::kSlotToolsmith) == build);
        if (build) {
            CHECK(p.reserved.tools == 3 * 32);
            CHECK(city.stock(m.tools) == (save ? 0U : 5U * 32));
        }
    };
    for (const auto character :
         {sim::ai::character::kTrader, sim::ai::character::kAggressor, sim::ai::character::kIndustrialist}) {
        for (const auto scenario : {Case::Save, Case::Early, Case::Stocked, Case::Covered, Case::Exports, Case::Idle,
                                    Case::Iron, Case::NoSite, Case::Poor, Case::Timeout, Case::Classic, Case::Flat}) {
            check_smith(character, scenario);
        }
    }
}

TEST_CASE("ai: a mature city opens a district at the market with road frontage") {
    LongCity g;
    g.prepare_district();
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    auto p = g.player();
    p.town_seed = 1;
    const auto& zone = engine.land_use(p).zone;
    REQUIRE(zone.district);
    CHECK(zone.cy == 88);
    CHECK(zone.cx == 32);
    // Two road runs, six sites per side, with the market blocking the last two on one side.
    CHECK(zone.house_sites == 22);

    auto bytes = sim::write_game(g.world, g.buildings, &s);
    REQUIRE(bytes.ok());
    auto loaded = sim::read_game(*bytes, g.buildings);
    REQUIRE(loaded.ok());
    sim::Simulation resumed(*loaded, g.buildings, g.figures);
    sim::ai::State fresh;
    sim::ai::Engine after(resumed, fresh);
    const auto& restored = after.land_use(p).zone;
    REQUIRE(restored.district);
    CHECK(restored.cx == zone.cx);
    CHECK(restored.cy == zone.cy);
    CHECK(restored.radius == zone.radius);
    CHECK(restored.house_sites == zone.house_sites);
    CHECK(restored.without_chapel == zone.without_chapel);
    CHECK(restored.without_fire == zone.without_fire);
}

TEST_CASE("ai: below the district threshold the original town zone stays in use") {
    LongCity g;
    g.prepare_district(sim::ai::kDistrictHouses - 1);
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    auto p = g.player();
    p.town_seed = 1;
    const auto& zone = engine.land_use(p).zone;
    REQUIRE(zone.valid);
    CHECK(!zone.district);
    CHECK(zone.house_sites == 0);
}

TEST_CASE("ai: a district favours homes and services over industry at competing markets") {
    for (bool west : {false, true}) {
        LongCity g;
        g.prepare_district();
        g.place(20809, 16, 88);
        sim::Production market;
        market.x = 16;
        market.y = 88;
        g.world.set_production(market);
        const auto town = west ? 16 : 32;
        const auto industry = west ? 32 : 16;
        g.place(20605, town, 91);
        g.place(20803, town, 96);
        g.place(20990, industry, 91);
        g.place(20990, industry, 96);
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        auto p = g.player();
        p.town_seed = 1;
        const auto& zone = engine.land_use(p).zone;
        REQUIRE(zone.district);
        CHECK(zone.cx == town);
    }
}

TEST_CASE("ai: a distant market with road frontage cannot move the town zone") {
    LongCity g;
    g.prepare_district();
    g.place(20809, 28, 12);
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    auto p = g.player();
    p.town_seed = 1;
    const auto& zone = engine.land_use(p).zone;
    REQUIRE(zone.valid);
    CHECK(!zone.district);
    CHECK(zone.cy < 20);
}

TEST_CASE("ai: a district swaps only a pioneer for an affordable chapel") {
    for (bool affordable : {false, true}) {
        LongCity g;
        g.buildings.by_id(20803)->size_y = 2;  // of a house's size
        auto& city = *g.world.city(0, 0);
        city.inhabitants = {8, 1};
        g.buildings.by_id(20803)->build_cost.wood = 32;
        if (!affordable) {
            city.goods[g.buildings.materials().wood] = 0;
        }
        // No empty plot. The settler would cover four pioneers, any pioneer only three.
        for (int x = 6; x <= 34; ++x) {
            for (int y = 48; y <= 72; ++y) {
                if (x < 16 || x >= 26 || y < 60 || y >= 62) {
                    g.place(20411, x, y);
                }
            }
        }
        for (std::uint16_t x = 16; x < 26; x += 2) {
            sim::House home;
            home.x = x;
            home.y = 60;
            home.city = 0;
            home.resident_class = x == 20 ? 1 : 0;
            home.inhabitants64 = x == 20 ? 64 : 128;
            g.place(x == 20 ? 20621 : 20605, x, 60);
            g.world.add_house(home);
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.cities = p.surveyed = 1;
        auto& plan = p.plans.emplace_back();
        plan.stage = sim::ai::stage::kCitizens;
        plan.slots[sim::ai::kSlotHouses].count = sim::ai::kDistrictHouses;
        p.stack = {sim::ai::kKapelle};
        p.search.slot = sim::ai::kSlotKapelle;
        p.search.building = 20803;
        sim::ai::Engine engine(s, state);
        engine.tick(50);
        CHECK(g.world.house(0, 20, 60) != nullptr);
        CHECK(g.world.houses().size() == (affordable ? 4 : 5));
        CHECK(plan.slots[sim::ai::kSlotKapelle].count == (affordable ? 1 : 0));
    }
}

TEST_CASE("ai: a district house needs room for a chapel and reopens its search") {
    for (bool room : {false, true}) {
        LongCity g;
        g.prepare_district();
        g.buildings.by_id(20809)->ware = 1;
        g.buildings.by_id(20803)->radius = room ? 8 : 0;
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.town_seed = 1;
        p.cities = p.surveyed = 1;
        auto& plan = p.plans.emplace_back();
        plan.stage = sim::ai::stage::kCitizens;
        plan.slots[sim::ai::kSlotHouses].count = sim::ai::kDistrictHouses;
        auto& chapel = plan.slots[sim::ai::kSlotKapelle];
        chapel.attempts = chapel.fail_level = 2;
        p.stack = {sim::ai::kHouses};
        p.segments = {{28, 87, 29, 87, 1, 0, 0, 1, false}};
        p.search.slot = sim::ai::kSlotHouses;
        p.search.building = 20605;
        p.search.x = p.search.ref_x = 29;
        p.search.y = p.search.ref_y = 87;
        sim::ai::Engine engine(s, state);
        engine.tick(50);
        CHECK(g.world.houses().size() == sim::ai::kDistrictHouses + unsigned(room));
        CHECK(chapel.fail_level == (room ? 0 : 2));
        CHECK(chapel.attempts == (room ? 0 : 2));
    }
}

TEST_CASE("ai: a workshop prefers clear ground but can use the last plot in a work circle") {
    for (bool alternative : {false, true}) {
        LongCity g;
        g.prepare_district();
        g.buildings.by_id(20809)->ware = 1;
        g.place(20701, 24, 85);
        sim::Production worker;
        worker.x = 24;
        worker.y = 85;
        g.world.set_production(worker);
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.town_seed = 1;
        p.cities = p.surveyed = 1;
        p.plans.emplace_back();
        p.stack = {sim::ai::kToolsmith};
        p.segments = {{26, 87, 27, 87, 1, 0, 0, 1, false}};
        if (alternative) {
            p.segments.push_back({31, 87, 32, 87, 1, 0, 0, 1, false});
        }
        p.search.slot = sim::ai::kSlotToolsmith;
        p.search.building = 20990;
        p.search.x = p.search.ref_x = 27;
        p.search.y = p.search.ref_y = 87;
        sim::ai::Engine engine(s, state);
        REQUIRE(engine.land_use(p).zone.fields.size() == 1);
        engine.tick(50);
        REQUIRE(p.search.best > 0);
        CHECK(p.search.best_x0 == 26);
        if (alternative) {
            const auto overlap = p.search.best;
            engine.tick(50);
            CHECK(p.search.best > overlap);
            CHECK(p.search.best_x0 == 31);
        }
    }
}

TEST_CASE("ai: a small Industrialist town keeps houses and services off its farms' ground") {
    using namespace sim::ai;
    const auto best_site = [](std::uint8_t who, bool chapel, bool alternative, bool last = true) {
        LongCity g;
        g.prepare_district(24);
        g.buildings.by_id(20803)->size_y = 2;
        g.buildings.by_id(20809)->ware = 1;
        g.place(20701, 28, 85);
        sim::Production worker;
        worker.x = 28;
        worker.y = 85;
        g.world.set_production(worker);
        for (const std::uint16_t y : {std::uint16_t{78}, std::uint16_t{80}}) {
            sim::House h;
            h.x = 24;
            h.y = y;
            h.city = 0;
            g.place(20605, h.x, h.y);
            g.world.add_house(h);
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = who;
        p.town_seed = 1;
        p.cities = p.surveyed = 1;
        auto& slot = p.plans.emplace_back().slots[chapel ? kSlotKapelle : kSlotHouses];
        slot.fail_level = slot.attempts = last ? 1 : 0;
        p.plans.back().plots = {{2, 20, false, false}};  // its town plan lies elsewhere
        p.stack = {chapel ? kKapelle : kHouses};
        p.segments = {{31, 87, 32, 87, 1, 0, 0, 1, false}};
        if (alternative) {
            p.segments.push_back({21, 87, 22, 87, 1, 0, 0, 1, false});
        }
        p.search.slot = chapel ? kSlotKapelle : kSlotHouses;
        p.search.building = chapel ? 20803 : 20605;
        p.search.remaining = 1;
        p.search.service = chapel ? sim::service_of(*g.buildings.by_id(20803)) : assets::ServiceBits{0};
        p.search.x = p.search.ref_x = 32;
        p.search.y = p.search.ref_y = 87;
        Engine engine(s, state);
        CHECK(engine.land_use(p).zone.fields.size() == (who == character::kIndustrialist ? 1 : 0));
        for (int step = 0; step < 6 && p.stack.size() == 1 && p.search.segment < static_cast<int>(p.segments.size());
             ++step) {
            engine.tick(50);
        }
        return p.search.best > 0 ? p.search.best_x0 : -1;
    };
    // Beside the market on the farm's ground, or further off on ground no farm works.
    CHECK(best_site(character::kTrader, false, true) > 25);
    CHECK(best_site(character::kIndustrialist, false, true) == 21);
    CHECK(best_site(character::kIndustrialist, true, true) == 21);
    // Roads past farms alone: a house waits for new ones first, then the last plot is still used.
    CHECK(best_site(character::kIndustrialist, false, false, false) == -1);
    CHECK(best_site(character::kIndustrialist, false, false) > 25);
    CHECK(best_site(character::kIndustrialist, true, false) > 25);
}

TEST_CASE("ai: a district budgets shared buildings once and drops them as coverage arrives") {
    LongCity g;
    g.buildings.by_id(20809)->build_cost.bricks = 4 * 32;
    g.buildings.by_id(20803)->build_cost.bricks = 3 * 32;
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    const auto bricks = g.buildings.materials().bricks;
    sim::ai::TownZone zone;
    zone.house_sites = zone.without_chapel = 12;
    CHECK(engine.district_materials(zone, bricks, 0) == 7 * 32);
    zone.district = true;
    CHECK(engine.district_materials(zone, bricks, 0) == 3 * 32);
    zone.without_chapel = 0;
    CHECK(engine.district_materials(zone, bricks, 0) == 0);
}

TEST_CASE("ai: a district woodcutter needs trees outside existing working land") {
    for (const auto character : {sim::ai::character::kTrader, sim::ai::character::kAggressor}) {
        LongCity g;
        g.buildings.by_id(20809)->ware = 1;
        g.buildings.by_id(20809)->radius = 16;
        g.place(20809, 32, 12);
        g.place(20701, 22, 82);
        for (const auto& [x, y] : {std::pair{32, 12}, std::pair{32, 88}, std::pair{22, 82}}) {
            sim::Production prod;
            prod.x = static_cast<std::uint16_t>(x);
            prod.y = static_cast<std::uint16_t>(y);
            g.world.set_production(prod);
        }
        for (const int road : {87, 11}) {
            for (int x = 22; x <= 33; ++x) {
                g.place(20411, x, road);
            }
            for (int x = 24; x <= 27; ++x) {
                for (int y = road - 5; y < road - 1; ++y) {
                    g.place(kTree, x, y);
                }
            }
        }
        for (std::uint16_t i = 0; i < 48; ++i) {
            sim::House h;
            h.x = 2 * (i % 8);
            h.y = static_cast<std::uint16_t>(30 + 2 * (i / 8));
            h.city = 0;
            g.world.add_house(h);
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character;
        p.town_seed = 1;
        p.cities = p.surveyed = 1;
        auto& plan = p.plans.emplace_back();
        plan.slots[sim::ai::kSlotHouses].count = 48;
        plan.slots[sim::ai::kSlotWoodcutter].count = 1;
        p.stack = {sim::ai::kWoodcutter};
        p.segments = {{22, 87, 25, 87, 1, 0, 0, 3, false}, {22, 11, 25, 11, 1, 0, 0, 3, false}};
        p.search.slot = sim::ai::kSlotWoodcutter;
        p.search.building = 20701;
        p.search.x = p.search.ref_x = 25;
        p.search.y = p.search.ref_y = 87;
        p.search.remaining = 3;
        sim::ai::Engine engine(s, state);
        REQUIRE(engine.land_use(p).zone.fields.size() == 1);
        engine.tick(50);
        CHECK(p.search.best == 0);
        engine.tick(50);
        REQUIRE(p.search.best > 0);
        CHECK(p.search.best_y0 < 20);
    }
}

TEST_CASE("ai: both rival characters prefer an existing chapel over an unserved district centre") {
    for (const auto character : {sim::ai::character::kTrader, sim::ai::character::kAggressor}) {
        LongCity g;
        g.buildings.by_id(20809)->ware = 1;
        g.buildings.by_id(20809)->radius = 16;
        g.place(20803, 23, 81);
        for (const auto& [x, y] : {std::pair{32, 88}, std::pair{23, 81}}) {
            sim::Production prod;
            prod.x = static_cast<std::uint16_t>(x);
            prod.y = static_cast<std::uint16_t>(y);
            g.world.set_production(prod);
        }
        for (int x = 16; x <= 34; ++x) {
            g.place(20411, x, 87);
        }
        for (int x = 25; x <= 28; ++x) {
            g.place(20411, x, 83);
        }
        for (std::uint16_t i = 0; i < 48; ++i) {
            sim::House h;
            h.x = 2 * (i % 8);
            h.y = static_cast<std::uint16_t>(30 + 2 * (i / 8));
            h.city = 0;
            g.world.add_house(h);
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character;
        p.town_seed = 1;
        p.cities = p.surveyed = 1;
        auto& plan = p.plans.emplace_back();
        plan.stage = sim::ai::stage::kCitizens;
        plan.slots[sim::ai::kSlotHouses].count = 48;
        p.stack = {sim::ai::kHouses};
        p.segments = {{28, 87, 31, 87, 1, 0, 0, 3, false}, {25, 83, 28, 83, 1, 0, 0, 3, false}};
        p.search.slot = sim::ai::kSlotHouses;
        p.search.building = 20605;
        p.search.x = p.search.ref_x = 31;
        p.search.y = p.search.ref_y = 87;
        p.search.remaining = 3;
        sim::ai::Engine engine(s, state);
        REQUIRE(engine.land_use(p).zone.cy == 88);
        for (int i = 0; i < 10 && !p.stack.empty(); ++i) {
            engine.tick(50);
        }
        REQUIRE(g.world.houses().size() == 49);
        sim::update_services(g.world, g.buildings);
        const auto& home = g.world.houses().back();
        CHECK(home.y < 85);
        CHECK(sim::has_services(home, g.buildings, 1));
    }
}

namespace {

/// A building of the city with its production record, which the work and service circles read.
void place_working(LongCity& g, std::uint32_t id, std::uint16_t x, std::uint16_t y) {
    g.place(id, x, y);
    sim::Production pr;
    pr.x = x;
    pr.y = y;
    g.world.set_production(pr);
}

/// A plan of the city past its first full district, whose capital grows by the Industrialist's plan.
void mature(LongCity& g, sim::ai::AiPlayer& p) {
    g.world.city(0, 0)->inhabitants = {100};
    auto& plan = p.plans.emplace_back();
    plan.stage = sim::ai::stage::kCitizens;
    plan.slots[sim::ai::kSlotHouses].count = sim::ai::kDistrictHouses;
}

}  // namespace

namespace {

/// The capital of a computer about its first market at (17, 60), on open land but for `land`'s doing.
struct PlannedTown {
    LongCity g;
    sim::ai::State state;
    std::unique_ptr<sim::Simulation> s;
    std::unique_ptr<sim::ai::Engine> engine;

    explicit PlannedTown(std::uint8_t character = sim::ai::character::kIndustrialist,
                         const std::function<void(LongCity&)>& land = {},
                         const sim::Rules& rules = sim::Rules::open1602()) {
        g.world.player(kComputer)->money = 100000;
        if (land) {
            land(g);
        }
        place_working(g, 20809, 17, 60);
        g.world.city(0, 0)->inhabitants = {10};
        s = std::make_unique<sim::Simulation>(g.world, g.buildings, g.figures, rules);
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character;
        p.cities = p.surveyed = 1;
        p.town_seed = 1;
        p.plans.emplace_back();
        engine = std::make_unique<sim::ai::Engine>(*s, state);
    }
    sim::ai::AiPlayer& p() { return state.players.front(); }
    std::vector<sim::ai::ServiceArea> plots() { return sim::ai::SupplyTest::plots(*engine, p()); }
    std::vector<sim::ai::ServiceArea> areas() { return sim::ai::SupplyTest::areas(*engine, p()); }
    /// The places kept for a service, 0 for the cathedral's room and the roads around the plots.
    std::vector<sim::ai::ServiceArea> places(assets::ServiceBits service) {
        auto out = areas();
        std::erase_if(out, [&](const sim::ai::ServiceArea& a) { return a.services != service; });
        return out;
    }
    void mature() {
        g.world.city(0, 0)->inhabitants = {100};
        p().plans[0].stage = sim::ai::stage::kCitizens;
        p().plans[0].slots[sim::ai::kSlotHouses].count = sim::ai::kDistrictHouses;
    }
    void house(std::int32_t x, std::int32_t y) {
        sim::House h;
        h.x = static_cast<std::uint16_t>(x);
        h.y = static_cast<std::uint16_t>(y);
        h.city = 0;
        g.place(20605, x, y);
        g.world.add_house(h);
        sim::update_services(g.world, g.buildings);
    }
    void run(std::uint8_t task) {
        p().stack = {task};
        for (int i = 0; i < 200 && !p().stack.empty() && p().stack.back() == task; ++i) {
            for (const std::uint8_t ware : {g.buildings.materials().tools, g.buildings.materials().wood}) {
                g.world.city(0, 0)->goods[ware] = 20 * 32;
            }
            engine->tick(50);
        }
    }
    /// The computer's task for the public building of a slot; the ground it was built on, if any.
    std::optional<sim::ai::ServiceArea> build(std::uint8_t slot) {
        const auto id = sim::ai::SupplyTest::building(*engine, slot);
        const std::size_t before = standing(id).size();
        p().segments.clear();
        p().search = {};
        p().search.slot = slot;
        p().search.building = id;
        run(sim::ai::SupplyTest::task(*engine, slot));
        sim::update_services(g.world, g.buildings);
        if (standing(id).size() == before) {
            return std::nullopt;
        }
        const auto& f = p().search;
        return sim::ai::ServiceArea{f.best_x0, f.best_y0, f.best_x1, f.best_y1, 0};
    }
    std::uint32_t id_at(std::int32_t x, std::int32_t y) {
        const auto* b = g.buildings.by_sprite(
            g.world.island(0).map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).sprite);
        return b != nullptr ? b->id : 0;
    }
    bool road(std::int32_t x, std::int32_t y) { return id_at(x, y) / 100 == 204; }
    std::vector<sim::TilePos> standing(std::uint32_t id) {
        std::vector<sim::TilePos> out;
        for (const sim::Production& pr : g.world.productions()) {
            if (pr.used && id_at(pr.x, pr.y) == id) {
                out.push_back({pr.x, pr.y});
            }
        }
        return out;
    }
};

/// Water about the town but for the island's columns `west` to `east` and rows `north` to `south`.
std::function<void(LongCity&)> strip(std::int32_t west, std::int32_t east, std::int32_t north = 30,
                                     std::int32_t south = 95) {
    return [=](LongCity& g) {
        for (std::int32_t y = 30; y < 95; ++y) {
            for (std::int32_t x = 0; x < 36; ++x) {
                if (x < west || x > east || y < north || y > south) {
                    (void)g.world.island(0).map.place(*g.buildings.by_id(kSea), x, y, 0, 0);
                }
            }
        }
    };
}

int width(const sim::ai::ServiceArea& a) {
    return a.x1 - a.x0 + 1;
}
int height(const sim::ai::ServiceArea& a) {
    return a.y1 - a.y0 + 1;
}
bool within(const sim::ai::ServiceArea& a, const sim::ai::ServiceArea& plot) {
    return a.x0 >= plot.x0 && a.x1 <= plot.x1 && a.y0 >= plot.y0 && a.y1 <= plot.y1;
}
bool same_ground(const std::vector<sim::ai::ServiceArea>& a, const std::vector<sim::ai::ServiceArea>& b) {
    return std::ranges::equal(a, b, [](const auto& m, const auto& n) {
        return m.x0 == n.x0 && m.y0 == n.y0 && m.x1 == n.x1 && m.y1 == n.y1;
    });
}

}  // namespace

TEST_CASE("ai: the Industrialist plans its first district at its first market, before any house or chapel") {
    using namespace sim::ai;
    namespace hs = sim::house_service;
    struct Land {
        std::int32_t west, east, north, south;
        bool turned;
        std::size_t blocks;
    };
    // Strips that take the layout only with its centre one way round, and one too narrow for all of it.
    for (const auto& [west, east, north, south, turned, blocks] :
         {Land{0, 35, 45, 64, false, 4}, Land{8, 27, 30, 95, true, 4}, Land{8, 21, 30, 95, true, 2}}) {
        PlannedTown t(character::kIndustrialist, strip(west, east, north, south));
        const auto plots = t.plots();
        REQUIRE(plots.size() == 1 + blocks);
        CHECK(width(plots[0]) == (turned ? 6 : 8));
        CHECK(height(plots[0]) == (turned ? 8 : 6));
        for (std::size_t i = 1; i < plots.size(); ++i) {
            CHECK(std::min(width(plots[i]), height(plots[i])) == 5);
            CHECK(std::max(width(plots[i]), height(plots[i])) == 6);
            // Across a crossing: one road between them and the centre both ways.
            CHECK((plots[i].x0 == plots[0].x1 + 2 || plots[i].x1 == plots[0].x0 - 2));
            CHECK((plots[i].y0 == plots[0].y1 + 2 || plots[i].y1 == plots[0].y0 - 2));
            for (std::size_t j = 0; j < i; ++j) {
                CHECK(!plots[i].overlaps(plots[j].x0, plots[j].y0, plots[j].x1, plots[j].y1));
            }
        }
        for (const ServiceArea& a : plots) {
            CHECK(!a.overlaps(16, 59, 19, 62));  // the market and the roads beside it
        }
        for (const auto bit :
             {hs::kKapelle, hs::kWirtshaus, hs::kHochschule, hs::kSchule, hs::kKlinik, hs::kBrunnen, hs::kGalgen}) {
            CHECK(t.places(bit).size() == blocks);
        }
        for (const auto bit : {hs::kKirche, hs::kBadehaus, hs::kTheater}) {
            CHECK(t.places(bit).size() == 1);
        }
    }
    for (const auto other : {character::kSettler, character::kTrader, character::kAggressor, character::kConqueror}) {
        PlannedTown t(other);
        CHECK(t.areas().empty());
        CHECK(t.p().plans[0].plots.empty());
    }
}

TEST_CASE("ai: one block of the Industrialist holds all seven small buildings in any order, each beside its road") {
    using namespace sim::ai;
    namespace hs = sim::house_service;
    std::array<std::uint8_t, 7> order{kSlotGalgen, kSlotKapelle, kSlotBrunnen,   kSlotWirt,
                                      kSlotSchule, kSlotKlinik,  kSlotHochschule};
    for (const bool turned : {false, true}) {
        // Each building goes first once and last twice.
        for (std::size_t turn = 0; turn < 2 * order.size(); ++turn) {
            if (turn == order.size()) {
                std::ranges::reverse(order);
            }
            std::ranges::rotate(order, order.begin() + 1);
            PlannedTown t;
            for (int i = 0; i < 20; ++i) {
                t.house(2 + 2 * (i % 10), i < 10 ? 72 : 75);
            }
            // The town asks for nothing its houses cannot reach yet: all in reach of the block.
            SupplyTest::only_block(*t.engine, t.p(), 8, 65, turned);
            const ServiceArea block = t.plots().front();
            for (const std::uint8_t slot : order) {
                auto site = t.build(slot);
                if (!site && slot == kSlotSchule && !t.standing(20819).empty()) {
                    // The college teaches the children too. The school's place is there all the same.
                    site = t.places(hs::kSchule).front();
                    CHECK((width(*site) == 2 && height(*site) == 2));
                }
                REQUIRE(site.has_value());
                CHECK(within(*site, block));
                CHECK((site->x0 == block.x0 || site->y0 == block.y0 || site->x1 == block.x1 || site->y1 == block.y1));
            }
            CHECK(t.p().plans[0].plots.size() == 1);
        }
    }
}

TEST_CASE("ai: the Industrialist's plots stay where they are, whatever is built on them, also through a save") {
    using namespace sim::ai;
    namespace hs = sim::house_service;
    PlannedTown t;
    const auto plots = t.plots();
    REQUIRE(plots.size() == 5);
    const auto colleges = t.places(hs::kHochschule);
    const auto taverns = t.places(hs::kWirtshaus);
    // A house on one block's tavern place, a gallows on another's, roads past the centre and houses all about.
    t.house(taverns[0].x0, taverns[0].y0);
    t.g.place(20841, taverns[1].x0, taverns[1].y0);
    CHECK(t.places(hs::kWirtshaus).size() == taverns.size() - 2);
    CHECK(same_ground(t.places(hs::kHochschule), colleges));
    int homes = 1;
    for (int y = 26; y < 108 && homes < 60; y += 2) {
        for (int x = 0; x < 36 && homes < 60; x += 2) {
            const bool free = t.id_at(x, y) == kGround && t.id_at(x + 1, y + 1) == kGround &&
                              t.id_at(x + 1, y) == kGround && t.id_at(x, y + 1) == kGround;
            const auto areas = t.areas();
            if (free && !std::ranges::any_of(areas, [&](const auto& a) { return a.overlaps(x, y, x + 1, y + 1); })) {
                t.house(x, y);
                ++homes;
            }
        }
    }
    t.mature();
    CHECK(same_ground(t.plots(), plots));
    CHECK(same_ground(t.places(hs::kHochschule), colleges));
    // The gallows goes, and its place is the tavern's again.
    REQUIRE(t.g.world.island(0)
                .map.place(*t.g.buildings.by_id(kGround), taverns[1].x0, taverns[1].y0, 0, 0, kComputer, 0)
                .ok());
    CHECK(t.places(hs::kWirtshaus).size() == taverns.size() - 1);

    const auto areas = t.areas();
    const auto saved_as = [&](std::uint32_t version) {
        annokit::core::ByteWriter out;
        Saver saver(out, version);
        saver(t.state);
        return out.take();
    };
    const auto loaded = [&](const std::vector<std::uint8_t>& bytes, std::uint32_t version) {
        annokit::core::ByteReader in(bytes);
        sim::StateIn reader(in);
        State state;
        Loader loader(reader, version);
        loader(state);
        REQUIRE(reader.ok());
        return state;
    };
    State now = loaded(saved_as(kStateVersion), kStateVersion);
    Engine after(*t.s, now);
    CHECK(now.players[0].plans[0].plots == t.p().plans[0].plots);
    CHECK(same_ground(SupplyTest::areas(after, now.players[0]), areas));
    // A save of before has no plots: the town plans on the ground it finds, and every computer the same.
    const auto old_bytes = saved_as(kStateWithRefreshRound);
    State old = loaded(old_bytes, kStateWithRefreshRound);
    CHECK(old.players[0].plans[0].plots.empty());
    Engine older(*t.s, old);
    State twin = loaded(old_bytes, kStateWithRefreshRound);
    Engine other(*t.s, twin);
    const auto found = SupplyTest::plots(older, old.players[0]);
    CHECK(same_ground(found, SupplyTest::plots(other, twin.players[0])));
    for (const ServiceArea& a : found) {
        for (const sim::House& h : t.g.world.houses()) {
            CHECK(!a.overlaps(h.x, h.y, h.x + 1, h.y + 1));
        }
    }
}

TEST_CASE("ai: an improved computer keeps its town style over the hourly new start") {
    using namespace sim::ai;
    for (const std::uint8_t character : {character::kIndustrialist, character::kAggressor, character::kSettler}) {
        PlannedTown t(character);
        t.p().town_seed = 7;
        for (int hour = 0; hour < 3; ++hour) {
            t.engine->init_player(t.p());
            CHECK(t.p().town_seed == 7);
        }
    }
}

TEST_CASE("ai: the Industrialist's plots outlast the hourly new start of its computer, not the loss of the town") {
    using namespace sim::ai;
    PlannedTown t;
    REQUIRE(t.plots().size() == 5);
    t.p().plans[0].plots.push_back({2, 90, false, true});  // a block the town added later
    const auto plan = t.p().plans[0].plots;
    // What stands about the town by now would make for another plan.
    place_working(t.g, 20809, 30, 30);
    const auto kept = t.plots();
    t.p().plans[0].slots[kSlotWoodcutter].fail_level = kNoSiteLevel;
    for (int hour = 0; hour < 3; ++hour) {
        t.engine->init_player(t.p());
        REQUIRE(t.p().plans.size() == 1);
        CHECK(t.p().plans[0].plots == plan);
        CHECK(t.p().plans[0].slots[kSlotWoodcutter].fail_level == 0);  // the failed searches are forgotten
        t.p().has_city = true;                                         // its next visit
        CHECK(same_ground(t.plots(), kept));
    }
    // Another player's by now, and then its own again.
    t.g.world.city(0, 0)->owner = kHuman;
    t.engine->init_player(t.p());
    CHECK(t.p().plans.empty());
    t.g.world.city(0, 0)->owner = kComputer;
    t.engine->init_player(t.p());
    REQUIRE(t.p().plans.size() == 1);
    CHECK(t.p().plans[0].plots.empty());
    // Destroyed, and another town of the same number elsewhere on the island.
    t.p().plans[0].plots = plan;
    const sim::City again = *t.g.world.city(0, 0);
    t.g.world.remove_city(0, 0);
    t.engine->init_player(t.p());
    CHECK(t.p().plans.empty());
    t.g.world.add_city(again);
    t.engine->init_player(t.p());
    REQUIRE(t.p().plans.size() == 1);
    CHECK(t.p().plans[0].plots.empty());
}

TEST_CASE("ai: the Industrialist's town goes on to its next road where the best one leads off its land") {
    using namespace sim::ai;
    // The road's west end looks over the longest open run, which no city holds yet: no road can lie there.
    const auto laid = [](std::uint8_t character, std::int32_t gold) {
        PlannedTown t(character, [](LongCity& g) {
            strip(0, 30, 30, 75)(g);
            for (std::uint32_t y = 0; y < 110; ++y) {
                for (std::uint32_t x = 0; x < 10; ++x) {
                    g.world.island(0).map.set_city(x, y, sim::MapCell::kNoCity, sim::kNoPlayer);
                }
            }
            for (int x = 10; x <= 24; ++x) {
                g.place(20411, x, 59);
            }
            for (int y = 60; y <= 66; ++y) {
                g.place(20411, 24, y);  // its south end has less open land before it
            }
        });
        if (character == character::kIndustrialist) {
            t.p().plans[0].plots = {{12, 20, true, false}};  // no road leads there
        }
        const auto roads = [&] {
            int n = 0;
            for (int y = 0; y < 110; ++y) {
                for (int x = 0; x < 36; ++x) {
                    n += t.road(x, y) ? 1 : 0;
                }
            }
            return n;
        };
        const int before = roads();
        t.g.world.player(kComputer)->money = gold;
        // Open at its west end, and the other at its south end.
        t.p().segments = {{10, 59, 24, 59, 1, 0, 0, 14, true}, {24, 66, 24, 59, 0, -1, 3, 7, true}};
        t.run(kRoads);
        return roads() - before;
    };
    CHECK(laid(character::kIndustrialist, 100000) >= kOpeningRoad);
    CHECK(laid(character::kIndustrialist, 0) == 0);  // no gold: nothing to try
    CHECK(laid(character::kSettler, 100000) == 0);
}

TEST_CASE("ai: the Industrialist keeps room for a cathedral beside its first church and builds nothing twice") {
    using namespace sim::ai;
    namespace hs = sim::house_service;
    for (const bool turned : {false, true}) {
        PlannedTown t(character::kIndustrialist, turned ? strip(8, 27) : strip(0, 35, 45, 64));
        REQUIRE(t.plots().size() == 5);
        const ServiceArea centre = t.plots().front();
        CHECK((width(centre) == 6) == turned);
        int homes = 0;
        const auto areas = t.areas();
        for (int y = 40; y < 80 && homes < 20; y += 2) {
            for (int x = 8; x < 27 && homes < 20; x += 2) {
                if (t.id_at(x, y) == kGround && t.id_at(x + 1, y + 1) == kGround && t.id_at(x + 1, y) == kGround &&
                    t.id_at(x, y + 1) == kGround &&
                    !std::ranges::any_of(areas, [&](const auto& a) { return a.overlaps(x, y, x + 1, y + 1); })) {
                    t.house(x, y);
                    ++homes;
                }
            }
        }
        const auto church = t.build(kSlotKirche);
        const auto bath = t.build(kSlotBadehaus);
        const auto theatre = t.build(kSlotTheater);
        REQUIRE((church && bath && theatre));
        CHECK(within(*church, centre));
        CHECK(within(*bath, centre));
        CHECK(within(*theatre, centre));
        t.mature();
        CHECK(t.places(hs::kKirche).empty());
        CHECK(t.places(hs::kBadehaus).empty());
        // The church's half stays clear of houses, and a cathedral fits once the church is gone.
        const auto room = t.places(0);
        const auto beside = std::ranges::find_if(room, [&](const ServiceArea& a) { return within(a, centre); });
        REQUIRE(beside != room.end());
        const ServiceArea half{std::min(church->x0, beside->x0), std::min(church->y0, beside->y0),
                               std::max(church->x1, beside->x1), std::max(church->y1, beside->y1), 0};
        CHECK(std::min(width(half), height(half)) == 4);
        CHECK(std::max(width(half), height(half)) == 6);
        // All houses have the services: no other centre or block.
        CHECK(t.build(kSlotKirche) == std::nullopt);
        CHECK(t.build(kSlotTheater) == std::nullopt);
        CHECK(t.p().plans[0].plots.size() == 5);
    }
}

TEST_CASE("ai: the Industrialist adds a block or a centre for houses its plots do not reach") {
    using namespace sim::ai;
    namespace hs = sim::house_service;
    // A first district whose theatre is still to come, and a second one 30 tiles south of it.
    const auto town = [](std::uint8_t character, int far_houses) {
        auto t = std::make_unique<PlannedTown>(character);
        (void)t->plots();
        for (int i = 0; i < 20; ++i) {
            t->house(12 + 2 * (i % 5), 63 + 2 * (i / 5));
        }
        place_working(t->g, 20809, 17, 96);
        for (int i = 0; i < far_houses; ++i) {
            t->house(12 + 2 * (i % 6), 100 + 2 * (i / 6));
        }
        t->mature();
        return t;
    };
    {
        auto t = town(character::kIndustrialist, 18);
        const auto first = t->plots();
        REQUIRE(first.size() == 5);
        REQUIRE(t->build(kSlotKirche).has_value());  // in the first centre, for the first district
        CHECK(same_ground(t->plots(), first));
        const auto church = t->build(kSlotKirche);
        REQUIRE(church.has_value());
        const auto plots = t->plots();
        REQUIRE(plots.size() == 6);
        CHECK(same_ground({plots.begin(), plots.begin() + 5}, first));
        CHECK(std::max(width(plots[5]), height(plots[5])) == 8);
        CHECK(within(*church, plots[5]));
        // Beside the second church houses may stand; the first keeps its room.
        const auto room = t->places(0);
        CHECK(std::ranges::none_of(room, [&](const auto& a) { return within(a, plots[5]); }));
        CHECK(std::ranges::any_of(room, [&](const auto& a) { return within(a, plots[0]); }));
        CHECK(!t->places(hs::kTheater).empty());
        // A tavern: one block, not a centre; the services after it use its places.
        REQUIRE(t->build(kSlotWirt).has_value());
        REQUIRE(t->build(kSlotWirt).has_value());
        const auto more = t->plots();
        REQUIRE(more.size() == 7);
        CHECK(std::max(width(more[6]), height(more[6])) == 6);
        CHECK(t->standing(20807).size() == 2);
        REQUIRE(t->build(kSlotBrunnen).has_value());
        REQUIRE(t->build(kSlotBrunnen).has_value());
        CHECK(t->plots().size() == 7);
        CHECK(t->build(kSlotWirt) == std::nullopt);
        CHECK(t->plots().size() == 7);
    }
    {
        // Too few houses for either.
        auto t = town(character::kIndustrialist, 5);
        (void)t->build(kSlotKirche);
        (void)t->build(kSlotKirche);
        (void)t->build(kSlotWirt);
        (void)t->build(kSlotWirt);
        CHECK(t->plots().size() == 5);
    }
    {
        auto t = town(character::kSettler, 18);
        CHECK(t->build(kSlotWirt) == std::nullopt);  // no road, no site
        CHECK(t->p().plans[0].plots.empty());
    }
}

TEST_CASE("ai: the Industrialist lays the roads round its plots a side at a time and never across them") {
    using namespace sim::ai;
    PlannedTown t(character::kIndustrialist, [](LongCity& g) {
        for (int x = 10; x <= 24; ++x) {
            g.place(20411, x, 59);
        }
    });
    const auto plots = t.plots();
    REQUIRE(plots.size() == 5);
    const auto count = [&](bool on_plots) {
        int n = 0;
        for (int y = 0; y < 110; ++y) {
            for (int x = 0; x < 36; ++x) {
                const bool inside = std::ranges::any_of(plots, [&](const auto& a) { return a.overlaps(x, y, x, y); });
                const bool ring = !inside && std::ranges::any_of(plots, [&](const auto& a) {
                    return a.overlaps(x - 1, y - 1, x + 1, y + 1);
                });
                n += t.road(x, y) && (on_plots ? inside : ring) ? 1 : 0;
            }
        }
        return n;
    };
    const int start = count(false);
    for (int i = 0; i < 6; ++i) {
        t.house(24 + 2 * (i % 3), 62 + 2 * (i / 3));
    }
    // Planning costs nothing, and a building lays the sides it stands at alone.
    CHECK(count(false) == start);
    const auto station = t.build(kSlotBrunnen);
    REQUIRE(station.has_value());
    const int beside = count(false);
    CHECK(beside > start);
    CHECK(beside < start + 24);
    bool touched = false;
    for (int x = station->x0; x <= station->x1; ++x) {
        touched |= t.road(x, station->y0 - 1) || t.road(x, station->y1 + 1);
    }
    for (int y = station->y0; y <= station->y1; ++y) {
        touched |= t.road(station->x0 - 1, y) || t.road(station->x1 + 1, y);
    }
    CHECK(touched);
    int before = beside;
    for (int i = 0; i < 30; ++i) {
        t.run(kLayout);
        t.run(kRoads);
        CHECK(count(true) == 0);
        CHECK(count(false) <= before + 20);
        before = count(false);
    }
    // In the end every side of the centre lies.
    for (int x = plots[0].x0 - 1; x <= plots[0].x1 + 1; ++x) {
        CHECK(t.road(x, plots[0].y0 - 1));
        CHECK(t.road(x, plots[0].y1 + 1));
    }
    for (int y = plots[0].y0; y <= plots[0].y1; ++y) {
        CHECK(t.road(plots[0].x0 - 1, y));
        CHECK(t.road(plots[0].x1 + 1, y));
    }
}

namespace {

/// Whether a figure of the building at `from` finds its way into the house at (x, y), as
/// Logistics::find_disaster looks for it: the fire crew on roads alone, the doctor over open ground too.
bool responds(PlannedTown& t, sim::TilePos from, std::int32_t x, std::int32_t y, sim::WalkClass walk) {
    const auto at = sim::building_at(t.g.world, t.g.buildings, 0, from);
    REQUIRE(at.has_value());
    sim::PathFinder finder;
    finder.begin(t.g.world.island(0).map, t.g.buildings, sim::catchment_of(*at->type, at->rotation, at->origin), walk,
                 0);
    finder.open_footprint(at->origin, at->width, at->height);
    for (std::int32_t i = 0; i < 4; ++i) {
        finder.set({x + i % 2, y + i / 2}, sim::PathFinder::Cell::Goal, 32);
    }
    return finder.search(at->origin, [](sim::TilePos) { return sim::PathFinder::Answer::Accept; }).has_value();
}

/// The roads one can walk to from the road tile (x, y), side by side.
std::set<std::pair<std::int32_t, std::int32_t>> network(PlannedTown& t, std::int32_t x, std::int32_t y) {
    std::set<std::pair<std::int32_t, std::int32_t>> seen;
    std::vector<std::pair<std::int32_t, std::int32_t>> open{{x, y}};
    while (!open.empty()) {
        const auto [ox, oy] = open.back();
        open.pop_back();
        if (ox < 0 || oy < 0 || ox > 35 || oy > 109 || !t.road(ox, oy) || !seen.insert({ox, oy}).second) {
            continue;
        }
        for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
            open.emplace_back(ox + dx, oy + dy);
        }
    }
    return seen;
}

bool has_edge(const std::set<std::pair<std::int32_t, std::int32_t>>& roads, std::int32_t x, std::int32_t y) {
    for (std::int32_t i = 0; i < 2; ++i) {
        if (roads.contains({x + i, y - 1}) || roads.contains({x + i, y + 2}) || roads.contains({x - 1, y + i}) ||
            roads.contains({x + 2, y + i})) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("ai: the Industrialist completes the road through a block's opening to the house in its middle") {
    using namespace sim::ai;
    enum class Gap { OneShort, Whole, Built, Isolated };
    // A block of 3 x 3 lots inside its roads at (24, 66) to (31, 73), one side lot open, a fire station and a
    // doctor across the road. True: the crew and the doctor get to the middle house.
    const auto joined = [](std::uint8_t character, Gap gap, bool turned) {
        PlannedTown t(character);
        t.p().plans[0].plots = {{2, 20, true, false}};  // the town plan lies elsewhere
        for (int i = 0; i < 8; ++i) {
            for (const auto& [x, y] :
                 {std::pair{24 + i, 66}, std::pair{24 + i, 73}, std::pair{24, 66 + i}, std::pair{31, 66 + i}}) {
                if (!t.road(x, y)) {
                    t.g.place(20411, x, y);
                }
            }
        }
        for (int x = 19; x < 24; ++x) {
            t.g.place(20411, x, 66);
        }
        for (int y = 60; y < 66; ++y) {
            t.g.place(20411, 19, y);  // to the market
        }
        const auto across = [&](int along, int deep) {
            return turned ? std::pair{25 + along, 67 + deep} : std::pair{25 + deep, 67 + along};
        };
        for (int i = 0; i < 9; ++i) {
            // The opening is the lot beyond the middle one.
            const auto [x, y] = across(2 * (i % 3), 2 * (i / 3));
            if (i != 7) {
                t.house(x, y);
            }
        }
        const auto near = across(2, 4);
        const auto far = across(2, 5);
        if (gap == Gap::OneShort) {
            t.g.place(20411, far.first, far.second);
        } else if (gap == Gap::Isolated) {
            t.g.place(20411, near.first, near.second);  // beside the house, but not joined to the road
        } else if (gap == Gap::Built) {
            const auto lot = across(2, 4);
            t.house(lot.first, lot.second);
        }
        place_working(t.g, 20811, 22, 67);
        place_working(t.g, 20817, 22, 70);
        const auto homes = t.g.world.houses().size();
        CHECK(!responds(t, {22, 67}, 27, 69, sim::WalkClass::Roads));
        for (int look = 0; look < 3; ++look) {
            SupplyTest::join_town(*t.engine, t.p());
        }
        CHECK(t.g.world.houses().size() == homes);
        for (const sim::House& h : t.g.world.houses()) {
            if (h.x != 27 || h.y != 69) {
                CHECK(has_edge(network(t, 24, 66), h.x, h.y));
                CHECK(responds(t, {22, 67}, h.x, h.y, sim::WalkClass::Roads));
            }
        }
        const bool edge = has_edge(network(t, 24, 66), 27, 69);
        CHECK(responds(t, {22, 67}, 27, 69, sim::WalkClass::Roads) == edge);
        CHECK(responds(t, {22, 70}, 27, 69, sim::WalkClass::Land) == (gap != Gap::Built));
        return edge;
    };
    for (const bool turned : {false, true}) {
        CHECK(joined(character::kIndustrialist, Gap::OneShort, turned));
        CHECK(joined(character::kIndustrialist, Gap::Whole, turned));
        CHECK(joined(character::kIndustrialist, Gap::Isolated, turned));
        // Shut in on every side: it stays as it is, and no house is pulled down for it.
        CHECK(!joined(character::kIndustrialist, Gap::Built, turned));
        CHECK(!joined(character::kSettler, Gap::OneShort, turned));
    }
}

TEST_CASE("ai: every house the Industrialist builds stands at a road of its town's network") {
    using namespace sim::ai;
    // The town's houses without a road side, and how many it built.
    const auto grown = [](std::uint8_t character, bool settled, bool cramped) {
        PlannedTown t(character, [&](LongCity& g) {
            g.buildings.by_id(20809)->ware = 1;
            g.buildings.by_id(20809)->radius = 16;
            if (cramped) {
                strip(10, 26, 50, 72)(g);
            }
            for (int x = 12; x <= 24; ++x) {
                g.place(20411, x, 59);
            }
        });
        if (settled) {
            t.mature();
        }
        std::size_t homes = 0;
        for (int tries = 0; tries < 200 && homes < 40; ++tries) {
            t.run(kLayout);
            if (t.p().segments.empty()) {
                continue;
            }
            const Segment& g = t.p().segments.front();
            t.p().search = {};
            t.p().search.slot = kSlotHouses;
            t.p().search.building = 20605;
            t.p().search.x = t.p().search.ref_x = g.x1;
            t.p().search.y = t.p().search.ref_y = g.y1;
            t.p().search.remaining = g.length;
            t.p().stack = {kHouses};
            for (int i = 0; i < 400 && !t.p().stack.empty(); ++i) {
                for (const std::uint8_t ware : {t.g.buildings.materials().tools, t.g.buildings.materials().wood}) {
                    t.g.world.city(0, 0)->goods[ware] = 20 * 32;
                }
                t.engine->tick(50);
            }
            homes = t.g.world.houses().size();
        }
        const auto roads = network(t, 17, 59);
        std::size_t without = 0;
        for (const sim::House& h : t.g.world.houses()) {
            without += has_edge(roads, h.x, h.y) ? 0U : 1U;
        }
        return std::pair{without, homes};
    };
    for (const bool settled : {false, true}) {
        const auto [without, homes] = grown(character::kIndustrialist, settled, false);
        CHECK(without == 0);
        CHECK(homes == 40);
    }
    // Cramped land: no house without a road, and nearly as many as a town that does not mind.
    const auto [without, homes] = grown(character::kIndustrialist, false, true);
    const auto [others, control] = grown(character::kSettler, false, true);
    CHECK(without == 0);
    CHECK(others != 0);
    CHECK(homes * 4 >= control * 3);
}

namespace {

/// A town below 48 houses with a block of 3 x 3 lots inside its roads at (24, 66) to (31, 73): the road along
/// one side is missing, the lot in the middle of that side is open, and the middle lot is free. The street by
/// the market has room for any number of other houses.
struct BlockTown {
    PlannedTown t;
    int open;  ///< the side without its road: 0 east, 1 south, 2 west, 3 north

    /// The tile `along` the open side and `deep` tiles in from the road across from it, both 0 to 7.
    [[nodiscard]] std::pair<int, int> at(int along, int deep) const {
        switch (open) {
            case 0:
                return {24 + deep, 66 + along};
            case 1:
                return {24 + along, 66 + deep};
            case 2:
                return {31 - deep, 73 - along};
            default:
                return {31 - along, 73 - deep};
        }
    }
    /// The lot in this column and row of the block, counted the same way.
    [[nodiscard]] std::pair<int, int> lot(int column, int row) const {
        const auto a = at(1 + 2 * column, 1 + 2 * row);
        const auto b = at(2 + 2 * column, 2 + 2 * row);
        return {std::min(a.first, b.first), std::min(a.second, b.second)};
    }

    BlockTown(std::uint8_t character, int side, int homes, bool closed = false)
        : t(character,
            [](LongCity& g) {
                g.buildings.by_id(20809)->ware = 1;
                g.buildings.by_id(20809)->radius = 16;
                for (int x = 4; x <= 19; ++x) {
                    g.place(20411, x, 59);
                }
            }),
          open(side) {
        t.p().plans[0].plots = {{2, 20, true, false}};  // the town plan lies elsewhere
        const auto pave = [&](int x, int y) {
            if (!t.road(x, y)) {
                t.g.place(20411, x, y);
            }
        };
        for (int i = 0; i < 8; ++i) {
            for (const auto& [x, y] : {at(i, 0), at(0, i), at(7, i)}) {
                pave(x, y);
            }
            if (closed) {
                pave(at(i, 7).first, at(i, 7).second);
            }
        }
        for (int y = 60; y <= 66; ++y) {
            pave(19, y);
        }
        for (int x = 19; x <= 24; ++x) {
            pave(x, 66);  // from the market
        }
        const std::array<std::pair<int, int>, 7> lots{{{0, 0}, {1, 0}, {2, 0}, {0, 1}, {2, 1}, {0, 2}, {2, 2}}};
        for (int i = 0; i < homes; ++i) {
            const auto [x, y] = lot(lots[static_cast<std::size_t>(i)].first, lots[static_cast<std::size_t>(i)].second);
            t.house(x, y);
        }
        place_working(t.g, 20811, 22, 67);
        place_working(t.g, 20817, 22, 70);
        t.p().plans[0].slots[sim::ai::kSlotHouses].count = static_cast<std::uint16_t>(homes);
    }
    /// One search for a house over all roads, with `wood` in store.
    void settle(std::uint32_t wood = 20 * 32) {
        t.run(sim::ai::kLayout);
        REQUIRE(!t.p().segments.empty());
        const auto& g = t.p().segments.front();
        t.p().search = {};
        t.p().search.slot = sim::ai::kSlotHouses;
        t.p().search.building = 20605;
        t.p().search.x = t.p().search.ref_x = g.x1;
        t.p().search.y = t.p().search.ref_y = g.y1;
        t.p().search.remaining = g.length;
        t.p().stack = {sim::ai::kHouses};
        for (int i = 0; i < 400 && !t.p().stack.empty() && t.p().stack.back() == sim::ai::kHouses; ++i) {
            t.g.world.city(0, 0)->goods[t.g.buildings.materials().tools] = 20 * 32;
            t.g.world.city(0, 0)->goods[t.g.buildings.materials().wood] = wood;
            t.engine->tick(50);
        }
    }
    bool home(std::pair<int, int> a) {
        return t.g.world.house(0, static_cast<std::uint16_t>(a.first), static_cast<std::uint16_t>(a.second)) != nullptr;
    }
    int roads() {
        int n = 0;
        for (int y = 0; y < 110; ++y) {
            for (int x = 0; x < 36; ++x) {
                n += t.road(x, y) ? 1 : 0;
            }
        }
        return n;
    }
    bool closed() {
        bool all = true;
        for (int i = 0; i < 8; ++i) {
            all = all && t.road(at(i, 7).first, at(i, 7).second);
        }
        return all;
    }
};

}  // namespace

TEST_CASE("ai: a small Industrialist town completes its block of houses before it builds elsewhere") {
    using namespace sim::ai;
    // A block of a town with 39 houses: seven stand, the middle one and a road are missing.
    for (int side = 0; side < 4; ++side) {
        BlockTown b(character::kIndustrialist, side, 7);
        const int before = b.roads();
        b.settle();
        CHECK(b.t.g.world.houses().size() == 8);
        CHECK(b.home(b.lot(1, 1)));
        CHECK(b.closed());
        CHECK(b.roads() - before == 8);  // six for the side, two through the opening
        for (const sim::House& h : b.t.g.world.houses()) {
            CHECK(has_edge(network(b.t, 24, 66), h.x, h.y));
            CHECK(responds(b.t, {22, 67}, h.x, h.y, sim::WalkClass::Roads));
            CHECK(responds(b.t, {22, 70}, h.x, h.y, sim::WalkClass::Land));
        }
        // It is full then: the next house stands elsewhere.
        b.settle();
        CHECK(b.t.g.world.houses().size() == 9);
        CHECK(!b.home(b.lot(1, 2)));
    }
}

TEST_CASE("ai: the Industrialist fills a block it has begun to eight houses, each at a road") {
    using namespace sim::ai;
    for (int side = 0; side < 4; ++side) {
        BlockTown b(character::kIndustrialist, side, 1);
        for (int i = 0; i < 7; ++i) {
            b.settle();
        }
        REQUIRE(b.t.g.world.houses().size() == 8);
        for (const sim::House& h : b.t.g.world.houses()) {
            CHECK((h.x >= 25 && h.x <= 29 && h.y >= 67 && h.y <= 71));
            CHECK(has_edge(network(b.t, 24, 66), h.x, h.y));
            CHECK(responds(b.t, {22, 67}, h.x, h.y, sim::WalkClass::Roads));
        }
        CHECK(b.home(b.lot(1, 1)));
        CHECK(b.closed());
    }
}

TEST_CASE("ai: the Industrialist lays no road for a block it cannot complete and builds elsewhere") {
    using namespace sim::ai;
    // The houses, and the new road tiles, after one search.
    const auto after = [](BlockTown& b, std::uint32_t wood = 20 * 32) {
        const int before = b.roads();
        b.settle(wood);
        CHECK(!b.home(b.lot(1, 1)));
        return std::pair{b.t.g.world.houses().size(), b.roads() - before};
    };
    {
        BlockTown b(character::kIndustrialist, 1, 7);
        CHECK((after(b, 32) == std::pair{std::size_t{7}, 0}));  // a ton of wood is no house
    }
    {
        BlockTown b(character::kIndustrialist, 1, 7);
        b.t.g.world.player(kComputer)->money = 200;
        CHECK((after(b) == std::pair{std::size_t{8}, 0}));
        for (int more = 0; more < 12; ++more) {
            b.settle();
        }
        // Nor does a house take the ground the block still needs.
        for (const sim::House& h : b.t.g.world.houses()) {
            CHECK((h.y + 1 < 73 || h.y > 73 || h.x > 30 || h.x + 1 < 25));
        }
        CHECK(!b.home(b.lot(1, 2)));
    }
    for (const std::uint32_t id : {kSea, 20990U}) {
        BlockTown b(character::kIndustrialist, 1, 7);
        b.t.g.place(id, 27, 73);
        CHECK((after(b) == std::pair{std::size_t{8}, 0}));
    }
    {
        BlockTown b(character::kIndustrialist, 1, 7);
        b.t.p().plans[0].plots.push_back({26, 73, false, false});
        CHECK((after(b) == std::pair{std::size_t{8}, 0}));
    }
    {
        BlockTown b(character::kIndustrialist, 1, 7);
        for (int i = 0; i < 12; ++i) {
            b.t.house(2 + 2 * i, 90);  // a town keeps its farms' ground from its first dozen houses on
        }
        place_working(b.t.g, 20701, 27, 77);  // works the ground of the missing road
        CHECK((after(b) == std::pair{std::size_t{20}, 0}));
    }
    for (const auto other : {character::kSettler, character::kTrader, character::kAggressor, character::kConqueror}) {
        BlockTown b(other, 1, 7);
        const int before = b.roads();
        b.settle();
        CHECK(b.t.g.world.houses().size() == 8);
        CHECK(b.roads() == before);
    }
}

TEST_CASE("ai: a small Industrialist town keeps the opening of its block free") {
    using namespace sim::ai;
    // Whether a building of a search along the open side alone went into the opening.
    const auto taken = [](std::uint8_t character, std::uint8_t slot, std::uint32_t id, std::uint8_t task,
                          bool last = false) {
        BlockTown b(character, 1, 7, true);
        if (last) {
            b.t.p().plans[0].slots[slot].fail_level = kNoSiteLevel - 1;
            b.t.p().plans[0].slots[slot].attempts = 1;
        }
        place_working(b.t.g, 20809, 32, 67);  // a workshop wants one nearer
        auto& p = b.t.p();
        p.segments = {{25, 73, 30, 73, 1, 0, 0, 5, false}};
        // What stands across the road leaves the opening as the only place.
        for (int x = 23; x <= 32; ++x) {
            for (int y = 74; y <= 77; ++y) {
                b.t.g.place(kSea, x, y);
            }
        }
        p.search = {};
        p.search.slot = slot;
        p.search.building = id;
        p.search.service = 0;
        p.search.x = p.search.ref_x = 30;
        p.search.y = p.search.ref_y = 73;
        p.search.remaining = 5;
        b.t.run(task);
        const auto lot = b.lot(1, 2);
        return p.search.best > 0 && p.search.best_x0 == lot.first && p.search.best_y0 == lot.second;
    };
    CHECK(!taken(character::kIndustrialist, kSlotTobaccoGoods, 20701, kTobaccoGoods));
    CHECK(taken(character::kSettler, kSlotTobaccoGoods, 20701, kTobaccoGoods));
    CHECK(taken(character::kIndustrialist, kSlotTobaccoGoods, 20701, kTobaccoGoods, true));  // before it gives up
    CHECK(!taken(character::kIndustrialist, kSlotBrunnen, 20811, kBrunnen));
    CHECK(!taken(character::kIndustrialist, kSlotHouses, 20605, kHouses));
}

TEST_CASE("ai: the Industrialist orders another fire station once enough houses lack one, on small land too") {
    using namespace sim::ai;
    struct Town {
        std::uint8_t character = character::kIndustrialist;
        int outside = 6;  ///< houses out of the first station's reach
        sim::Outbreaks fires = sim::Outbreaks::Original;
        std::uint16_t fail_level = 0;
        std::int32_t gold = 100000;
        bool classic = false;
    };
    // Whether a visit's refresh opens the slot, the citizens' order asks for a station, and how many stand then.
    const auto ordered = [](const Town& town) {
        sim::Rules rules = sim::Rules::open1602();
        rules.fires = town.fires;
        rules.bugs.classic_ai = town.classic;
        const auto land = [](LongCity& g) {
            g.buildings.by_id(20811)->build_cost.money = 150;
            for (int x = 1; x <= 30; ++x) {
                g.place(20411, x, 62);
                g.place(20411, x, 92);
            }
            for (int y = 63; y < 92; ++y) {
                g.place(20411, 30, y);
            }
        };
        PlannedTown t(town.character, land, rules);
        t.mature();
        CityPlan& r = t.p().plans[0];
        r.land = 1763;                     // below kGrowFrom, so that develop_district() stays out of it
        r.plots = {{2, 20, true, false}};  // the town plan lies elsewhere
        r.slots[kSlotHouses].count = kDistrictHouses - 11;
        place_working(t.g, 20811, 12, 63);
        for (int i = 0; i < 6; ++i) {
            t.house(2 + 2 * i, 60);
        }
        for (int i = 0; i < town.outside; ++i) {
            t.house(4 + 2 * i, 90);
        }
        t.g.world.player(kComputer)->money = town.gold;
        r.flags |= city_flag::kBrunnen;  // as task_public() leaves it once it has built the first
        r.slots[kSlotBrunnen].count = 1;
        r.slots[kSlotBrunnen].fail_level = town.fail_level;
        SupplyTest::refresh_city(*t.engine, t.p());
        const bool open = (t.p().plans[0].flags & city_flag::kBrunnen) == 0;
        t.p().stack.clear();
        t.run(kLayout);
        const bool asked = SupplyTest::need_station(*t.engine, t.p(), kSlotBrunnen);
        if (asked) {
            t.run(t.p().stack.back());
            sim::update_services(t.g.world, t.g.buildings);
            CHECK((t.p().plans[0].flags & city_flag::kBrunnen) != 0);
            SupplyTest::refresh_city(*t.engine, t.p());
            CHECK((t.p().plans[0].flags & city_flag::kBrunnen) != 0);  // no third one
        }
        return std::tuple{open, asked, t.standing(20811).size()};
    };
    CHECK((ordered({}) == std::tuple{true, true, 2U}));
    CHECK((ordered({.outside = 5}) == std::tuple{false, false, 1U}));
    CHECK((ordered({.fires = sim::Outbreaks::Rare}) == std::tuple{true, true, 2U}));
    CHECK((ordered({.fires = sim::Outbreaks::Off}) == std::tuple{false, false, 1U}));
    CHECK((ordered({.fail_level = kNoSiteLevel}) == std::tuple{false, false, 1U}));
    CHECK((ordered({.gold = 0}) == std::tuple{true, false, 1U}));
    for (const auto other : {character::kSettler, character::kTrader, character::kAggressor, character::kConqueror}) {
        CHECK((ordered({.character = other}) == std::tuple{false, false, 1U}));
    }
    CHECK((ordered({.classic = true}) == std::tuple{false, false, 1U}));
}

TEST_CASE("ai: the Industrialist lays the short road by which its fire crew and doctor get to a house in their reach") {
    using namespace sim::ai;
    enum class Gap { Trees, Open, Laid, Sea, Plot };
    struct Town {
        std::uint8_t character = character::kIndustrialist;
        Gap gap = Gap::Trees;
        std::int32_t gold = 100000;
    };
    // As the houses at 440,66 of the game: a house at the rim of the stations' circles, its road just outside them
    // and one tile between it and the street inside. The new road tiles, and whether the crew and the doctor come.
    const auto laid = [](const Town& town) {
        PlannedTown t(town.character);
        t.p().plans[0].plots = {{2, 20, true, false}};  // the town plan lies elsewhere
        for (int x = 1; x <= 29; ++x) {
            t.g.place(20411, x, 62);
        }
        for (int y = 63; y <= 66; ++y) {
            t.g.place(20411, 29, y);
        }
        place_working(t.g, 20811, 12, 60);
        place_working(t.g, 20817, 11, 63);
        t.house(27, 64);
        t.house(5, 63);  // beside the street
        const std::uint32_t around = town.gap == Gap::Open ? kGround : town.gap == Gap::Sea ? kSea : kTree;
        for (const auto& [x, y] : {std::pair{25, 63},
                                   {26, 63},
                                   {27, 63},
                                   {28, 63},
                                   {25, 64},
                                   {26, 64},
                                   {25, 65},
                                   {26, 65},
                                   {25, 66},
                                   {26, 66},
                                   {27, 66},
                                   {28, 66}}) {
            t.g.place(around, x, y);
        }
        if (town.gap == Gap::Laid) {
            t.g.place(20411, 27, 63);
        } else if (town.gap == Gap::Plot) {
            t.p().plans[0].plots.push_back({26, 63, false, false});
        }
        const auto roads = [&] {
            int n = 0;
            for (int y = 0; y < 110; ++y) {
                for (int x = 0; x < 36; ++x) {
                    n += t.road(x, y) ? 1 : 0;
                }
            }
            return n;
        };
        const int before = roads();
        CHECK(has_edge(network(t, 17, 62), 27, 64));  // on the town's roads all the same
        CHECK(responds(t, {12, 60}, 27, 64, sim::WalkClass::Roads) == (town.gap == Gap::Laid));
        CHECK(responds(t, {11, 63}, 27, 64, sim::WalkClass::Land) == (town.gap == Gap::Laid || town.gap == Gap::Open));
        t.g.world.player(kComputer)->money = town.gold;
        for (int look = 0; look < 4; ++look) {
            SupplyTest::join_town(*t.engine, t.p());
        }
        CHECK(responds(t, {12, 60}, 5, 63, sim::WalkClass::Roads));
        return std::tuple{roads() - before, responds(t, {12, 60}, 27, 64, sim::WalkClass::Roads),
                          responds(t, {11, 63}, 27, 64, sim::WalkClass::Land)};
    };
    CHECK((laid({}) == std::tuple{1, true, true}));  // one tile for both, and none after it
    CHECK((laid({.gap = Gap::Open}) == std::tuple{1, true, true}));
    CHECK((laid({.gap = Gap::Laid}) == std::tuple{0, true, true}));
    CHECK((laid({.gap = Gap::Sea}) == std::tuple{0, false, false}));
    CHECK((laid({.gap = Gap::Plot}) == std::tuple{0, false, false}));
    CHECK((laid({.gold = 0}) == std::tuple{0, false, false}));
    for (const auto other : {character::kSettler, character::kTrader, character::kAggressor, character::kConqueror}) {
        CHECK((laid({.character = other}) == std::tuple{0, false, false}));
    }
}

TEST_CASE("ai: the Industrialist counts a house its crew cannot get to as one without a station") {
    using namespace sim::ai;
    struct Town {
        std::uint8_t character = character::kIndustrialist;
        std::uint8_t slot = kSlotBrunnen;
        int houses = 6;
        std::uint8_t resident_class = 1;
        bool bridge = false;  ///< a way over the water inside the station's circle
        bool room = true;     ///< ground for a station on the houses' side
    };
    // Houses in the circle of a station across water; the road round it leaves the circle. Whether the slot opens,
    // how many stations stand in the end, and how many houses one of them gets to.
    const auto planned = [](const Town& town) {
        const bool fire = town.slot == kSlotBrunnen;
        const std::uint32_t id = fire ? 20811 : 20817;
        const auto walk = fire ? sim::WalkClass::Roads : sim::WalkClass::Land;
        PlannedTown t(town.character, [&](LongCity& g) {
            for (int x = 0; x < 36; ++x) {
                if (x != 33 && (x != 10 || !town.bridge)) {
                    g.place(kSea, x, 70);
                }
                for (int y = 72; y < 74; ++y) {
                    if (x > 32 || !town.room) {
                        g.place(kSea, x, y);
                    }
                }
                g.place(kSea, x, 74);
            }
            for (int x = 0; x <= 33; ++x) {
                g.place(20411, x, 62);
                g.place(20411, x, 71);
            }
            for (int y = 63; y < 71; ++y) {
                g.place(20411, 33, y);
                if (town.bridge) {
                    g.place(20411, 10, y);
                }
            }
        });
        t.mature();
        CityPlan& r = t.p().plans[0];
        r.plots = {{2, 20, true, false}};  // the town plan lies elsewhere
        r.slots[kSlotHouses].count = static_cast<std::uint16_t>(town.houses);
        place_working(t.g, id, 8, 60);
        for (int i = 0; i < town.houses; ++i) {
            const int x = 2 + 2 * i;
            if (!town.room) {
                for (int k = 0; k < 4; ++k) {
                    t.g.place(kGround, x + k % 2, 72 + k / 2);
                }
            }
            t.house(x, 72);
            t.g.world.house(0, static_cast<std::uint16_t>(x), 72)->resident_class = town.resident_class;
        }
        const auto answered = [&] {
            int n = 0;
            for (int i = 0; i < town.houses; ++i) {
                n += std::ranges::any_of(t.standing(id),
                                         [&](const sim::TilePos& at) { return responds(t, at, 2 + 2 * i, 72, walk); });
            }
            return n;
        };
        const auto bit = fire ? sim::house_service::kBrunnen : sim::house_service::kKlinik;
        const auto flag = fire ? city_flag::kBrunnen : city_flag::kKlinik;
        for (const sim::House& h : t.g.world.houses()) {
            CHECK((h.services & bit) != 0);  // all in its circle
        }
        CHECK(answered() == (town.bridge ? town.houses : 0));
        const auto refresh = [&] {
            SupplyTest::join_town(*t.engine, t.p());
            t.p().plans[0].flags |= flag;
            SupplyTest::refresh_city(*t.engine, t.p());
            t.p().stack.clear();
            return (t.p().plans[0].flags & flag) == 0;
        };
        const bool open = refresh();
        for (int visit = 0; visit < 6 && refresh(); ++visit) {
            t.run(kLayout);
            if (SupplyTest::need_station(*t.engine, t.p(), town.slot) && !t.p().stack.empty()) {
                t.run(t.p().stack.back());
                sim::update_services(t.g.world, t.g.buildings);
            }
        }
        return std::tuple{open, t.standing(id).size(), answered()};
    };
    CHECK((planned({}) == std::tuple{true, 2U, 6}));
    CHECK((planned({.houses = 5}) == std::tuple{false, 1U, 0}));
    CHECK((planned({.bridge = true}) == std::tuple{false, 1U, 6}));
    CHECK((planned({.room = false}) == std::tuple{true, 1U, 0}));  // none where the crew gets to them no better
    CHECK((planned({.character = character::kSettler}) == std::tuple{false, 1U, 0}));
    // The doctor's rule stays: eight houses the plague can break out in.
    CHECK((planned({.slot = kSlotKlinik, .houses = 8, .resident_class = 2}) == std::tuple{true, 2U, 8}));
    CHECK((planned({.slot = kSlotKlinik, .houses = 7, .resident_class = 2}) == std::tuple{false, 1U, 0}));
    CHECK((planned({.slot = kSlotKlinik, .houses = 8, .resident_class = 1}) == std::tuple{false, 1U, 0}));
    CHECK((planned({.character = character::kSettler, .slot = kSlotKlinik, .houses = 8, .resident_class = 2}) ==
           std::tuple{false, 1U, 0}));
}

TEST_CASE("ai: the middle house of the Industrialist's block counts as served only where the crew gets through") {
    using namespace sim::ai;
    // A block of 3 x 3 lots inside its roads, its east side lot open for the way to the middle house. The road
    // past the opening lies in the circle of a station nearby, but beyond that of one three tiles further off. Five
    // more houses lack a station: with the middle one they are as many as one more must cover.
    const auto opens = [](std::uint16_t station) {
        PlannedTown t;
        t.mature();
        t.p().plans[0].plots = {{2, 20, true, false}};  // the town plan lies elsewhere
        t.p().plans[0].slots[kSlotHouses].count = 13;
        for (int i = 0; i < 8; ++i) {
            for (const auto& [x, y] :
                 {std::pair{24 + i, 66}, std::pair{24 + i, 73}, std::pair{24, 66 + i}, std::pair{31, 66 + i}}) {
                if (!t.road(x, y)) {
                    t.g.place(20411, x, y);
                }
            }
        }
        for (int x = 12; x < 24; ++x) {
            t.g.place(20411, x, 66);
        }
        for (int y = 60; y < 66; ++y) {
            t.g.place(20411, 19, y);  // to the market
        }
        for (int i = 0; i < 9; ++i) {
            if (i != 5) {
                t.house(25 + 2 * (i % 3), 67 + 2 * (i / 3));
            }
        }
        place_working(t.g, 20811, station, 67);
        for (int x = 1; x <= 12; ++x) {
            t.g.place(20411, x, 92);
        }
        for (int i = 0; i < 5; ++i) {
            t.house(2 + 2 * i, 90);
        }
        for (int look = 0; look < 6; ++look) {
            SupplyTest::join_town(*t.engine, t.p());
        }
        CHECK(has_edge(network(t, 24, 66), 27, 69));  // its road lies
        CHECK(responds(t, {station, 67}, 27, 69, sim::WalkClass::Roads) == (station == 16));
        CHECK((t.g.world.house(0, 27, 69)->services & sim::house_service::kBrunnen) != 0);
        t.p().plans[0].flags |= city_flag::kBrunnen;
        SupplyTest::refresh_city(*t.engine, t.p());
        return (t.p().plans[0].flags & city_flag::kBrunnen) == 0;
    };
    CHECK(opens(13));
    CHECK(!opens(16));
}

TEST_CASE("ai: the Industrialist's capital keeps a centre and corners for its public buildings") {
    using namespace sim::ai;
    namespace hs = sim::house_service;
    const auto plots = [](std::uint8_t character, bool crowded, bool served, sim::Outbreaks fires) {
        LongCity g;
        place_working(g, 20809, 17, 60);
        if (crowded) {
            // Roads every four tiles leave no room for any plot.
            for (int y = 30; y < 88; ++y) {
                for (int x = 0; x < 36; ++x) {
                    if ((x % 4 == 0 || y % 4 == 0) && (x < 17 || x > 18 || y < 60 || y > 61)) {
                        g.place(20411, x, y);
                    }
                }
            }
        }
        if (served) {
            for (const auto& [id, prod, x] :
                 {std::tuple{20803U, assets::prod::kKirche, 14}, std::tuple{20990U, assets::prod::kBadehaus, 20},
                  std::tuple{20701U, assets::prod::kTheater, 23}}) {
                g.buildings.by_id(id)->prod_kind = prod;
                g.buildings.by_id(id)->ware = g.buildings.by_id(id)->raw_ware = 0;
                g.buildings.by_id(id)->radius = 40;
                place_working(g, id, static_cast<std::uint16_t>(x), 60);
            }
        }
        sim::Rules rules;
        rules.fires = fires;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        State state;
        Engine engine(s, state);
        auto p = g.player();
        p.strategy.character = character;
        mature(g, p);
        const auto areas = SupplyTest::areas(engine, p);
        // The same map gives the same plots to a computer that starts afresh, as after loading.
        State again;
        Engine fresh(s, again);
        p.plans[0].plots.clear();
        const auto second = SupplyTest::areas(fresh, p);
        REQUIRE(second.size() == areas.size());
        for (std::size_t i = 0; i < areas.size(); ++i) {
            CHECK(second[i].x0 == areas[i].x0);
            CHECK(second[i].y0 == areas[i].y0);
        }
        return areas;
    };
    const auto areas = plots(character::kIndustrialist, false, false, sim::Outbreaks::Original);
    const auto kept = [](const std::vector<ServiceArea>& from, assets::ServiceBits service) {
        return std::ranges::count(from, service, &ServiceArea::services);
    };
    for (const auto bit : {hs::kKapelle, hs::kWirtshaus, hs::kHochschule, hs::kKlinik, hs::kBrunnen}) {
        CHECK(kept(areas, bit) == 4);
    }
    CHECK(kept(areas, hs::kKirche) == 1);
    // Without fires no place for a station; the other services keep theirs.
    const auto calm = plots(character::kIndustrialist, false, false, sim::Outbreaks::Off);
    CHECK(kept(calm, hs::kBrunnen) == 0);
    CHECK(kept(calm, hs::kWirtshaus) == 4);
    // No room: no plot.
    CHECK(plots(character::kIndustrialist, true, false, sim::Outbreaks::Original).empty());
    // A served town keeps no place for what its plots have.
    const auto left = plots(character::kIndustrialist, false, true, sim::Outbreaks::Off);
    for (const auto bit : {hs::kKirche, hs::kBadehaus, hs::kTheater}) {
        CHECK(kept(left, bit) == 0);
    }
    CHECK(kept(left, hs::kWirtshaus) != 0);
    for (const auto other : {character::kSettler, character::kTrader, character::kAggressor, character::kConqueror}) {
        CHECK(plots(other, false, false, sim::Outbreaks::Original).empty());
    }
}

TEST_CASE("ai: the Industrialist's roads, houses and chapel respect the reserved plots") {
    using namespace sim::ai;
    for (const auto character : {character::kIndustrialist, character::kSettler}) {
        LongCity g;
        g.buildings.by_id(20809)->ware = 1;
        g.buildings.by_id(20809)->radius = 16;
        g.world.player(kComputer)->money = 30000;
        place_working(g, 20809, 17, 60);
        // A road past the market on its way through the best place for the centre.
        for (int x = 10; x <= 20; ++x) {
            g.place(20411, x, 59);
        }
        for (const int x : {4, 6, 8, 10}) {
            sim::House h;
            h.x = static_cast<std::uint16_t>(x);
            h.y = 62;
            h.city = 0;
            g.place(20605, x, 62);
            g.world.add_house(h);
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character;
        p.cities = p.surveyed = 1;
        mature(g, p);
        Engine engine(s, state);
        State plan_state;
        Engine planner(s, plan_state);
        auto twin = g.player();
        twin.strategy.character = character::kIndustrialist;
        mature(g, twin);
        const auto areas = SupplyTest::plots(planner, twin);
        REQUIRE(areas.size() == 5);
        const auto reserved = [&](std::int32_t x, std::int32_t y) {
            return std::ranges::any_of(areas, [&](const ServiceArea& a) { return a.overlaps(x, y, x, y); });
        };
        const auto run = [&](std::uint8_t task) {
            p.stack = {task};
            for (int i = 0; i < 60 && !p.stack.empty() && p.stack.back() == task; ++i) {
                engine.tick(50);
            }
        };
        const auto roads_inside = [&] {
            std::size_t n = 0;
            for (std::uint32_t y = 0; y < 110; ++y) {
                for (std::uint32_t x = 0; x < 36; ++x) {
                    const auto* b = g.buildings.by_sprite(g.world.island(0).map.top(x, y).sprite);
                    n += b != nullptr && b->kind == 1 &&
                                 reserved(static_cast<std::int32_t>(x), static_cast<std::int32_t>(y))
                             ? 1U
                             : 0U;
                }
            }
            return n;
        };
        // The chapel first.
        p.segments = {{10, 59, 20, 59, 1, 0, 0, 10, true}};
        p.search.slot = kSlotKapelle;
        p.search.building = 20803;
        p.search.x = p.search.ref_x = 20;
        p.search.y = p.search.ref_y = 59;
        p.search.remaining = 10;
        run(kKapelle);
        const auto& prods = g.world.productions();
        const auto chapel = std::ranges::find_if(prods, [&](const sim::Production& pr) {
            return pr.used && g.buildings.by_sprite(g.world.island(0).map.top(pr.x, pr.y).sprite)->id == 20803;
        });
        REQUIRE(chapel != prods.end());
        if (character == character::kIndustrialist) {
            // At a place of its own, or by the road off every plot where it reaches more houses there.
            const auto kept = SupplyTest::areas(planner, twin);
            CHECK((!reserved(chapel->x, chapel->y) || std::ranges::any_of(kept, [&](const ServiceArea& a) {
                return a.services == sim::house_service::kKapelle && a.x0 == chapel->x && a.y0 == chapel->y;
            })));
        }
        // Then roads: the Industrialist's stop before the plots its centre has now.
        const auto now = SupplyTest::areas(engine, p);
        CHECK(now.empty() == (character != character::kIndustrialist));
        for (int i = 0; i < 4; ++i) {
            run(kRoads);
            run(kLayout);
        }
        if (character == character::kIndustrialist) {
            CHECK(roads_inside() == 0);
        }
    }
}

TEST_CASE("ai: the Industrialist's young capital grows round its plots and builds its church there") {
    using namespace sim::ai;
    struct Town {
        std::size_t homes = 0;
        std::size_t on_plot = 0;    ///< houses and roads on the centre's tiles as first reserved
        std::int32_t distance = 0;  ///< of the first 24 houses from the market, in tenths of a tile
        bool moved = false;         ///< the plot changed while the houses went up
        bool church_on_plot = false;
        std::size_t plots = 0;
        int searches = 0;  ///< for the houses
    };
    const auto grow = [](std::uint8_t character, std::int32_t west, std::int32_t north, std::int32_t south,
                         int wanted) {
        LongCity g;
        g.buildings.by_id(20809)->ware = 1;
        g.buildings.by_id(20809)->radius = 16;
        g.world.player(kComputer)->money = 30000;
        auto& map = g.world.island(0).map;
        for (std::uint32_t y = 0; y < 110; ++y) {
            for (std::uint32_t x = 0; x < 36; ++x) {
                const auto ix = static_cast<std::int32_t>(x);
                const auto iy = static_cast<std::int32_t>(y);
                if (iy > 12 && (ix < west || iy < north || iy > south)) {
                    map.set_city(x, y, sim::MapCell::kNoCity, sim::kNoPlayer);
                }
            }
        }
        place_working(g, 20809, 17, 60);
        for (int x = 12; x <= 24; ++x) {
            g.place(20411, x, 59);
        }
        place_working(g, 20803, 20, 60);
        g.world.city(0, 0)->inhabitants = {10};
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character;
        p.cities = p.surveyed = 1;
        p.town_seed = 1;
        p.plans.emplace_back();
        Engine engine(s, state);
        const auto first = SupplyTest::plots(engine, p);
        Town town;
        town.plots = first.size();
        const auto run = [&] {
            for (int i = 0; i < 400 && !p.stack.empty(); ++i) {
                g.world.city(0, 0)->goods[g.buildings.materials().wood] = 20 * 32;
                g.world.city(0, 0)->goods[g.buildings.materials().tools] = 20 * 32;
                engine.tick(50);
            }
        };
        const auto search = [&](std::uint8_t task, std::uint8_t slot, std::uint32_t building) {
            p.stack = {kLayout};
            run();
            if (p.segments.empty()) {
                return;
            }
            p.stack = {task};
            p.search = {};
            p.search.slot = slot;
            p.search.building = building;
            p.search.x = p.search.ref_x = p.segments[0].x1;
            p.search.y = p.search.ref_y = p.segments[0].y1;
            p.search.remaining = p.segments[0].length;
            run();
        };
        std::int32_t sum = 0;
        for (int tries = 0; tries < 160 && town.homes < static_cast<std::size_t>(wanted); ++tries) {
            search(kHouses, kSlotHouses, 20605);
            ++town.searches;
            if (g.world.houses().size() > town.homes) {
                town.homes = g.world.houses().size();
                const sim::House& h = g.world.houses().back();
                if (town.homes <= 24) {
                    sum += std::abs(h.x - 17) + std::abs(h.y - 60);
                }
            }
            const auto now = SupplyTest::plots(engine, p);
            town.moved |= now.size() != first.size() ||
                          !std::ranges::equal(now, first, [](const ServiceArea& a, const ServiceArea& b) {
                              return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1;
                          });
        }
        town.distance =
            town.homes == 0 ? 0 : sum * 10 / static_cast<std::int32_t>(std::min<std::size_t>(town.homes, 24));
        for (const ServiceArea& a : first) {
            for (std::int32_t y = a.y0; y <= a.y1; ++y) {
                for (std::int32_t x = a.x0; x <= a.x1; ++x) {
                    const auto* b = g.buildings.by_sprite(
                        map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).sprite);
                    town.on_plot += b != nullptr && b->id != kGround && b->id != 20803 ? 1U : 0U;
                }
            }
        }
        if (west == 0 && character == character::kIndustrialist) {
            // A market built later and nearer the Kontor leaves the plot where it is, and so do the
            // corners that join it once the first district is full.
            const auto same = [&](const std::vector<ServiceArea>& now) {
                return now.size() >= 2 && now[0].x0 == first[0].x0 && now[0].y0 == first[0].y0 &&
                       now[1].x0 == first[1].x0 && now[1].y0 == first[1].y0;
            };
            place_working(g, 20809, 30, 30);
            town.moved |= !same(SupplyTest::plots(engine, p));
            const auto stage = p.plans[0].stage;
            g.world.city(0, 0)->inhabitants = {100};
            p.plans[0].stage = stage::kCitizens;
            p.plans[0].slots[kSlotHouses].count = kDistrictHouses;
            const auto grown = SupplyTest::plots(engine, p);
            CHECK(grown.size() > 2);
            town.moved |= !same(grown);
            p.plans[0].stage = stage;
            g.world.city(0, 0)->inhabitants = {10};
        }
        // The use: the search for a church.
        search(kKirche, kSlotKirche, 20805);
        for (const sim::Production& pr : g.world.productions()) {
            const auto* b = pr.used ? g.buildings.by_sprite(map.top(pr.x, pr.y).sprite) : nullptr;
            town.church_on_plot |=
                b != nullptr && b->id == 20805 && !first.empty() && first[0].overlaps(pr.x, pr.y, pr.x + 1, pr.y + 1);
        }
        return town;
    };
    // Open land: 40 houses go up and the plots stay the ground first reserved.
    const Town open = grow(character::kIndustrialist, 0, 13, 110, 40);
    CHECK(open.plots == 5);
    CHECK(open.homes == 40);
    CHECK(open.searches <= 45);  // 50 while a lot off the roads waited for the last search
    CHECK(open.on_plot == 0);
    CHECK(!open.moved);
    CHECK(open.church_on_plot);
    // Its first houses stand further from the market than those of a town that reserves nothing, but
    // in its carts' reach.
    const Town control = grow(character::kSettler, 0, 13, 110, 40);
    CHECK(control.plots == 0);
    CHECK(control.homes == 40);
    CHECK(open.distance > control.distance);
    CHECK(open.distance < 160);
    // Cramped land that still takes the plot: the houses use it once roads open no other site.
    const Town cramped = grow(character::kIndustrialist, 10, 53, 68, 60);
    const Town cramped_control = grow(character::kSettler, 10, 53, 68, 60);
    CHECK(cramped.plots == 2);
    CHECK(cramped.on_plot != 0);
    CHECK(cramped.homes + 4 >= cramped_control.homes);
    // No room for it at all: no plot, and the control's town but for the ground the ways to its houses take.
    const Town narrow = grow(character::kIndustrialist, 14, 57, 63, 60);
    const Town narrow_control = grow(character::kSettler, 14, 57, 63, 60);
    CHECK(narrow.plots == 0);
    CHECK(narrow.homes + 2 >= narrow_control.homes);
    CHECK(narrow.distance == narrow_control.distance);
}

TEST_CASE("ai: farms and markets leave the Industrialist's reserved centre alone while they find other ground") {
    using namespace sim::ai;
    enum class What { Farm, Market, Forester, ForesterBeside };
    // The best site of one search along a road right below the centre's plot, and one further off.
    const auto taken = [](std::uint8_t character, What what, bool other_road, bool last_try) {
        LongCity g;
        auto& farm = *g.buildings.by_id(20990);
        farm.prod_kind = assets::prod::kFarm;
        farm.ware = assets::ware::kTobacco;
        farm.raw_ware = assets::ware::kTobaccoField;
        farm.radius = 2;
        g.buildings.by_id(20809)->ware = 1;
        g.buildings.by_id(20809)->radius = 16;
        g.buildings.by_id(kGround)->ware = assets::ware::kGrass;
        place_working(g, 20809, 17, 60);
        auto& map = g.world.island(0).map;
        for (std::uint32_t y = 12; y < 48; ++y) {
            for (std::uint32_t x = 0; x < 36; ++x) {
                map.set_city(x, y, sim::MapCell::kNoCity, sim::kNoPlayer);  // for a market to claim
            }
        }
        for (int x = 1; x <= 19; ++x) {
            g.place(20411, x, 54);
        }
        for (int y = 55; y <= 61; ++y) {
            g.place(20411, 16, y);  // the market's carts reach both ends
        }
        const bool beside = what == What::ForesterBeside;  // its hut off the plot, the trees on it
        if (what == What::Forester || beside) {
            g.buildings.by_id(20701)->radius = 3;
            for (int y = 48; y <= 53; ++y) {
                for (int x = 13; x <= 20; ++x) {
                    g.place(kTree, x, y);  // the only wood; the rest is open ground
                }
            }
        }
        place_working(g, 20803, 20, 60);
        g.world.city(0, 0)->inhabitants = {10};
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character;
        p.cities = p.surveyed = 1;
        p.town_seed = 1;
        p.plans.emplace_back();
        Engine engine(s, state);
        const std::uint8_t slot = what == What::Farm     ? kSlotTobacco
                                  : what == What::Market ? kSlotMarket
                                                         : kSlotWoodcutter;
        const std::uint8_t task = what == What::Farm ? kTobacco : what == What::Market ? kMarket : kWoodcutter;
        if (last_try) {
            p.plans[0].slots[slot].fail_level = kNoSiteLevel - 1;
            p.plans[0].slots[slot].attempts = 1;
        }
        if (character == character::kIndustrialist) {
            p.plans[0].plots = {{13, 48, true, false}};
        }
        const std::int32_t road = beside ? 57 : 54;
        if (beside) {
            for (int x = 10; x <= 19; ++x) {
                g.place(20411, x, road);
                if (x != 16) {
                    g.place(kTree, x, road - 1);
                }
            }
        }
        const std::int32_t end = beside ? 17 : 19;  // clear of the road to the market
        p.segments = {{end - 5, road, end, road, 1, 0, 0, 5, false}};
        if (other_road) {
            p.segments.push_back({1, 54, 6, 54, 1, 0, 0, 5, false});
        }
        p.stack = {task};
        p.search.slot = slot;
        p.search.building = what == What::Farm ? 20990 : what == What::Market ? 20809 : 20701;
        p.search.x = p.search.ref_x = end;
        p.search.y = p.search.ref_y = road;
        p.search.remaining = 5;
        for (int i = 0; i < 80 && !p.stack.empty() && p.stack.back() == task; ++i) {
            engine.tick(50);
        }
        const Search& f = p.search;
        // A farm's fields count too.
        const std::int32_t reach = what == What::Farm ? 2 : what == What::Market ? 0 : 3;
        return f.best <= 0                                                                                        ? -1
               : f.best_x0 - reach <= 20 && f.best_x1 + reach >= 13 && f.best_y0 - reach <= 53 && f.best_y1 >= 48 ? 1
                                                                                                                  : 0;
    };
    constexpr auto kInd = character::kIndustrialist;
    constexpr auto kSettler = character::kSettler;
    CHECK(taken(kInd, What::Farm, true, false) == 0);
    CHECK(taken(kSettler, What::Farm, false, false) == 1);
    CHECK(taken(kInd, What::Farm, false, false) != 1);
    CHECK(taken(kInd, What::Farm, false, true) == 1);  // before the slot is given up
    CHECK(taken(kInd, What::Market, false, false) != 1);
    CHECK(taken(kSettler, What::Market, false, false) == 1);
    CHECK(taken(kInd, What::Market, false, true) == 1);
    // Even the last search takes other ground first: a forester plants its trees on open land.
    CHECK(taken(kInd, What::Farm, true, true) == 0);
    CHECK(taken(kInd, What::Market, true, true) == 0);
    CHECK(taken(kInd, What::Forester, false, false) == -1);
    CHECK(taken(kInd, What::Forester, true, false) == -1);  // more roads first
    CHECK(taken(kInd, What::Forester, true, true) == 0);
    CHECK(taken(kInd, What::Forester, false, true) == 1);
    CHECK(taken(kSettler, What::Forester, true, true) == 1);
    // Trees may stand on the plot until something is built there: a hut beside it needs no last search.
    CHECK(taken(kInd, What::ForesterBeside, false, false) == 1);
}

TEST_CASE("ai: a workshop's last search takes a poor site before the Industrialist's reserved centre") {
    using namespace sim::ai;
    // The road below the plot, and with `poor_road` one between two shipyards, where every site scores below 0.
    const auto on_plot = [](std::uint8_t character, bool poor_road, bool last_try) {
        LongCity g;
        auto& yard = *g.buildings.by_id(20990);
        yard.prod_kind = assets::prod::kShipyard;
        g.buildings.by_id(20809)->ware = 1;
        place_working(g, 20809, 17, 60);
        for (int x = 14; x <= 27; ++x) {
            g.place(20411, x, 54);
        }
        place_working(g, 20990, 24, 50);
        place_working(g, 20990, 24, 57);
        place_working(g, 20803, 20, 60);
        g.world.city(0, 0)->inhabitants = {10};
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character;
        p.cities = p.surveyed = 1;
        p.town_seed = 1;
        p.plans.emplace_back();
        Engine engine(s, state);
        if (last_try) {
            p.plans[0].slots[kSlotTobaccoGoods].fail_level = kNoSiteLevel - 1;
            p.plans[0].slots[kSlotTobaccoGoods].attempts = 1;
        }
        if (character == character::kIndustrialist) {
            p.plans[0].plots = {{13, 48, true, false}};
        }
        // Only the side above the first road is free: the market's own side would score.
        for (int x = 13; x <= 20; ++x) {
            g.place(20411, x, 55);
        }
        p.segments = {{14, 54, 19, 54, 1, 0, 0, 5, false}};
        if (poor_road) {
            p.segments.push_back({23, 54, 26, 54, 1, 0, 0, 3, false});
        }
        p.stack = {kTobaccoGoods};
        p.search.slot = kSlotTobaccoGoods;
        p.search.building = 20701;
        p.search.x = p.search.ref_x = 19;
        p.search.y = p.search.ref_y = 54;
        p.search.remaining = 5;
        for (int i = 0; i < 80 && !p.stack.empty() && p.stack.back() == kTobaccoGoods; ++i) {
            engine.tick(50);
        }
        const Search& f = p.search;
        return f.best <= 0 ? -1 : f.best_x0 <= 20 && f.best_x1 >= 13 && f.best_y0 <= 53 && f.best_y1 >= 48 ? 1 : 0;
    };
    constexpr auto kInd = character::kIndustrialist;
    CHECK(on_plot(kInd, true, false) == -1);  // roads first
    CHECK(on_plot(kInd, true, true) == 0);
    CHECK(on_plot(kInd, false, true) == 1);  // no other site: before the slot is given up
    CHECK(on_plot(character::kSettler, true, true) == 1);
}

TEST_CASE("ai: the Industrialist's monument stays off the ground kept for the church") {
    using namespace sim::ai;
    // One road below the plot with most houses in reach, one further off.
    const auto on_plot = [](std::uint8_t character) {
        LongCity g;
        g.buildings.by_id(20809)->ware = 1;
        place_working(g, 20809, 17, 60);
        for (int x = 14; x <= 27; ++x) {
            g.place(20411, x, 54);
        }
        place_working(g, 20803, 20, 60);
        g.place(20605, 14, 57);
        g.place(20605, 20, 57);
        g.buildings.by_id(20990)->size_x = g.buildings.by_id(20990)->size_y = 1;  // the monument
        g.world.city(0, 0)->inhabitants = {10};
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character;
        p.cities = p.surveyed = 1;
        p.town_seed = 1;
        p.plans.emplace_back();
        Engine engine(s, state);
        if (character == character::kIndustrialist) {
            p.plans[0].plots = {{13, 48, true, false}};
        }
        for (int x = 13; x <= 20; ++x) {
            g.place(20411, x, 55);
        }
        p.segments = {{14, 54, 19, 54, 1, 0, 0, 5, false}, {23, 54, 26, 54, 1, 0, 0, 3, false}};
        p.stack = {kDenkmal};
        p.search.slot = kSlotDenkmal;
        p.search.building = 20990;
        p.search.x = p.search.ref_x = 19;
        p.search.y = p.search.ref_y = 54;
        p.search.remaining = 5;
        for (int i = 0; i < 80 && !p.stack.empty() && p.stack.back() == kDenkmal; ++i) {
            engine.tick(50);
        }
        const Search& f = p.search;
        REQUIRE(f.best > 0);
        return f.best_x0 >= 13 && f.best_x0 <= 20 && f.best_y0 >= 48 && f.best_y0 <= 53;
    };
    CHECK(on_plot(character::kSettler));
    CHECK(!on_plot(character::kIndustrialist));
}

TEST_CASE("ai: the Industrialist leaves one side of a block of houses open") {
    using namespace sim::ai;
    for (const auto character : {character::kIndustrialist, character::kSettler}) {
        LongCity g;
        g.buildings.by_id(20809)->ware = 1;
        auto& map = g.world.island(0).map;
        // Only the block of 6 x 6 tiles, the roads around it and a market belong to the city.
        for (std::uint32_t y = 12; y < 110; ++y) {
            for (std::uint32_t x = 0; x < 36; ++x) {
                if (x < 15 || x > 22 || y < 59 || y > 66) {
                    map.set_city(x, y, sim::MapCell::kNoCity, sim::kNoPlayer);
                }
            }
        }
        for (int i = 0; i < 8; ++i) {
            for (const auto& [x, y] :
                 {std::pair{15 + i, 59}, std::pair{15 + i, 66}, std::pair{15, 59 + i}, std::pair{22, 59 + i}}) {
                if (g.buildings.by_sprite(map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).sprite)
                        ->kind != 1) {
                    g.place(20411, x, y);
                }
            }
        }
        place_working(g, 20809, 23, 60);
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character;
        p.cities = p.surveyed = 1;
        mature(g, p);
        Engine engine(s, state);
        for (int house = 0; house < 10; ++house) {
            p.segments = {{16, 59, 21, 59, 1, 0, 0, 5, false}, {16, 66, 21, 66, 1, 0, 0, 5, false}};
            p.stack = {kHouses};
            p.search = {};
            p.search.slot = kSlotHouses;
            p.search.building = 20605;
            p.search.x = p.search.ref_x = 21;
            p.search.y = p.search.ref_y = 59;
            p.search.remaining = 5;
            p.plans[0].slots[kSlotHouses] = {};
            p.plans[0].slots[kSlotHouses].count = kDistrictHouses;
            // The last search before the slot is given up: no roads can be laid here first.
            p.plans[0].slots[kSlotHouses].attempts = 1;
            p.plans[0].slots[kSlotHouses].fail_level = kNoSiteLevel - 1;
            for (int i = 0; i < 40 && !p.stack.empty() && p.stack.back() == kHouses; ++i) {
                engine.tick(50);
            }
        }
        std::size_t homes = 0;
        for (const sim::House& h : g.world.houses()) {
            homes += h.x >= 16 && h.x <= 21 && h.y >= 60 && h.y <= 65 ? 1U : 0U;
        }
        CHECK(homes == (character == character::kIndustrialist ? 8U : 9U));
    }
    // The last side of the ring, with a house or a free lot in the middle; a corner shuts nobody in.
    for (const bool centre : {false, true}) {
        LongCity g;
        for (const auto& [x, y] : {std::pair{16, 60}, std::pair{18, 60}, std::pair{20, 60}, std::pair{16, 62},
                                   std::pair{16, 64}, std::pair{18, 64}}) {
            g.place(20605, x, y);
        }
        if (centre) {
            g.place(20605, 18, 62);
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        Engine engine(s, state);
        const auto p = g.player();
        CHECK(SupplyTest::shuts_in(engine, p, 20, 62));
        CHECK(!SupplyTest::shuts_in(engine, p, 20, 64));
        CHECK(!SupplyTest::shuts_in(engine, p, 26, 62));
    }
}

TEST_CASE("ai: a farm's fields reach into the Industrialist's reserved centre only on the last search or a move") {
    using namespace sim::ai;
    enum class Try { First, Last, Move };
    // The score of the best site along a road whose farms stand off the plot and work into it, and
    // with `other_road` along one further off too.
    const auto best = [](std::uint8_t character, Try which, bool other_road) {
        LongCity g;
        auto& farm = *g.buildings.by_id(20990);
        farm.prod_kind = assets::prod::kFarm;
        farm.ware = assets::ware::kTobacco;
        farm.raw_ware = assets::ware::kTobaccoField;
        farm.radius = 3;
        g.buildings.by_id(20809)->ware = 1;
        g.buildings.by_id(20809)->radius = 16;
        g.buildings.by_id(kGround)->ware = assets::ware::kGrass;
        place_working(g, 20809, 17, 60);
        for (int y = 57; y <= 59; ++y) {
            for (int x = 2; x <= 30; ++x) {
                g.place(20411, x, y);
            }
        }
        place_working(g, 20803, 20, 60);
        g.world.city(0, 0)->inhabitants = {10};
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character;
        p.cities = p.surveyed = 1;
        p.town_seed = 1;
        p.plans.emplace_back();
        Engine engine(s, state);
        if (which == Try::Last) {
            p.plans[0].slots[kSlotTobacco].fail_level = kNoSiteLevel - 1;
            p.plans[0].slots[kSlotTobacco].attempts = 1;
        }
        if (character == character::kIndustrialist) {
            p.plans[0].plots = {{13, 48, true, false}};
        }
        p.segments = {{14, 57, 19, 57, 1, 0, 0, 5, false}};
        if (other_road) {
            p.segments.push_back({2, 57, 7, 57, 1, 0, 0, 5, false});
        }
        p.stack = {kTobacco};
        p.search.slot = kSlotTobacco;
        p.search.building = 20990;
        p.search.x = p.search.ref_x = 19;
        p.search.y = p.search.ref_y = 57;
        p.search.remaining = 5;
        if (which == Try::Move) {
            p.search.move_x = p.search.move_y = 100;
        }
        for (int i = 0; i < 80 && !p.stack.empty() && p.stack.back() == kTobacco; ++i) {
            engine.tick(50);
        }
        return p.search.best;
    };
    constexpr auto kInd = character::kIndustrialist;
    CHECK(best(kInd, Try::First, false) == 0);  // more roads first
    CHECK(best(kInd, Try::First, true) > 1);
    CHECK(best(kInd, Try::Last, false) == 1);  // before the slot is given up
    CHECK(best(kInd, Try::Move, false) == 1);  // without a site the farm would be pulled down
    CHECK(best(character::kSettler, Try::First, false) > 1);
}

TEST_CASE("ai: a workshop takes the opening of the Industrialist's block only on its last search") {
    using namespace sim::ai;
    // Eight houses about the lot at 18,60; the ground across the road is another's.
    const auto best = [](std::uint8_t character, bool last_try) {
        LongCity g;
        g.buildings.by_id(20809)->ware = 1;
        auto& map = g.world.island(0).map;
        for (std::uint32_t y = 12; y < 110; ++y) {
            for (std::uint32_t x = 0; x < 36; ++x) {
                if (x < 15 || x > 24 || y < 59 || y > 66) {
                    map.set_city(x, y, sim::MapCell::kNoCity, sim::kNoPlayer);
                }
            }
        }
        for (int x = 15; x <= 22; ++x) {
            g.place(20411, x, 59);
        }
        for (const auto& [x, y] : {std::pair{16, 60}, std::pair{20, 60}, std::pair{16, 62}, std::pair{18, 62},
                                   std::pair{20, 62}, std::pair{16, 64}, std::pair{18, 64}, std::pair{20, 64}}) {
            g.place(20605, x, y);
        }
        place_working(g, 20809, 23, 60);
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character;
        p.cities = p.surveyed = 1;
        mature(g, p);
        Engine engine(s, state);
        if (last_try) {
            p.plans[0].slots[kSlotTobaccoGoods].fail_level = kNoSiteLevel - 1;
            p.plans[0].slots[kSlotTobaccoGoods].attempts = 1;
        }
        p.segments = {{16, 59, 21, 59, 1, 0, 0, 5, false}};
        p.stack = {kTobaccoGoods};
        p.search.slot = kSlotTobaccoGoods;
        p.search.building = 20701;
        p.search.x = p.search.ref_x = 21;
        p.search.y = p.search.ref_y = 59;
        p.search.remaining = 5;
        for (int i = 0; i < 80 && !p.stack.empty() && p.stack.back() == kTobaccoGoods; ++i) {
            engine.tick(50);
        }
        if (p.search.best > 0) {
            CHECK(p.search.best_x0 == 18);
            CHECK(p.search.best_y0 == 60);
        }
        return p.search.best;
    };
    CHECK(best(character::kIndustrialist, false) == 0);  // more roads first
    CHECK(best(character::kIndustrialist, true) == 1);   // before the slot is given up
    CHECK(best(character::kSettler, false) > 0);
}

TEST_CASE("ai: the Industrialist's last search puts a church at a bend of the road") {
    using namespace sim::ai;
    enum class Road { Bend, CornerOnly };
    // Runs of two tiles: no side of a church lies along one.
    const auto built = [](std::uint8_t character, bool last_try, int houses, Road road) {
        LongCity g;
        g.place(20411, 20, 59);
        if (road == Road::Bend) {
            g.place(20411, 21, 59);
            g.place(20411, 21, 60);
        } else {
            // Water on the road's four sides: a church fits only corner to corner with it.
            for (const auto& [x, y] : {std::pair{19, 59}, {21, 59}, {20, 58}, {20, 60}}) {
                REQUIRE(g.world.island(0).map.place(*g.buildings.by_id(kSea), x, y, 0, 0).ok());
            }
        }
        for (int i = 0; i < houses; ++i) {
            sim::House h;
            h.x = static_cast<std::uint16_t>(12 + 2 * (i % 9));
            h.y = static_cast<std::uint16_t>(66 + 2 * (i / 9));
            h.city = 0;
            g.place(20605, h.x, h.y);
            g.world.add_house(h);
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character;
        p.cities = p.surveyed = 1;
        p.plans.emplace_back();
        Engine engine(s, state);
        if (last_try) {
            p.plans[0].slots[kSlotKirche].fail_level = kNoSiteLevel - 1;
            p.plans[0].slots[kSlotKirche].attempts = 1;
        }
        if (road == Road::Bend) {
            p.segments = {{20, 59, 21, 59, 1, 0, 0, 1, false}, {21, 59, 21, 60, 0, 1, 1, 1, false}};
        }
        p.stack = {kKirche};
        p.search.slot = kSlotKirche;
        p.search.building = 20805;
        p.search.x = p.search.ref_x = 21;
        p.search.y = p.search.ref_y = 59;
        p.search.remaining = road == Road::Bend ? 1 : 0;
        for (int i = 0; i < 80 && !p.stack.empty() && p.stack.back() == kKirche; ++i) {
            engine.tick(50);
        }
        CHECK((p.stack.empty() || p.stack.back() != kKirche));
        const auto& map = g.world.island(0).map;
        const auto& prods = g.world.productions();
        const auto church = std::ranges::find_if(prods, [&](const sim::Production& pr) {
            return pr.used && g.buildings.by_sprite(map.top(pr.x, pr.y).sprite)->id == 20805;
        });
        if (church != prods.end()) {
            // A side of it touches a road tile, not only a corner.
            const Search& c = p.search;
            const auto touches = [&](int x, int y) {
                const bool column = x >= c.best_x0 && x <= c.best_x1;
                const bool row = y >= c.best_y0 && y <= c.best_y1;
                return (column && (y == c.best_y0 - 1 || y == c.best_y1 + 1)) ||
                       (row && (x == c.best_x0 - 1 || x == c.best_x1 + 1));
            };
            CHECK((touches(20, 59) || touches(21, 59) || touches(21, 60)));
        }
        return church != prods.end();
    };
    CHECK(!built(character::kIndustrialist, false, 18, Road::Bend));  // more roads first
    CHECK(built(character::kIndustrialist, true, 18, Road::Bend));
    CHECK(!built(character::kIndustrialist, true, 15, Road::Bend));  // too few houses for a church
    CHECK(!built(character::kSettler, true, 18, Road::Bend));
    CHECK(!built(character::kIndustrialist, true, 18, Road::CornerOnly));
}

TEST_CASE("ai: the church's search beside the roads goes a few tiles a step and ends without a site") {
    using namespace sim::ai;
    // Steps beside the roads until the search ends; `most` tiles were passed in the longest one.
    const auto search = [](int houses, int& steps, int& most) {
        LongCity g;
        for (int y = 15; y < 80; ++y) {
            g.place(20411, 20, y);
        }
        // Two groups too far apart for one church.
        for (int i = 0; i < houses; ++i) {
            sim::House h;
            h.x = static_cast<std::uint16_t>(2 * (i / 2));
            h.y = static_cast<std::uint16_t>(i % 2 == 0 ? 10 : 90);
            h.city = 0;
            g.place(20605, h.x, h.y);
            g.world.add_house(h);
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character::kIndustrialist;
        p.cities = p.surveyed = 1;
        p.plans.emplace_back();
        p.plans[0].slots[kSlotKirche].fail_level = kNoSiteLevel;
        Engine engine(s, state);
        p.search.slot = kSlotKirche;
        p.search.building = 20805;
        steps = most = 0;
        REQUIRE(!SupplyTest::search_public(engine, p));  // no runs: on to the roads' sides
        REQUIRE(p.search.phase == 1);
        const int width = static_cast<int>(g.world.island(0).map.width());
        for (bool done = false; !done && steps < 1000; ++steps) {
            const int from = (p.search.phase - 1) * width + p.search.x;
            done = SupplyTest::search_public(engine, p);
            most = std::max(most, (p.search.phase - 1) * width + p.search.x - from);
        }
        CHECK(p.search.best == 0);
    };
    int steps = 0;
    int most = 0;
    search(18, steps, most);
    CHECK(steps > 4);
    CHECK(steps < 1000);
    CHECK(most <= 1024 + 40);  // the columns past the city's reach count too
    search(15, steps, most);   // no place can reach 16: nothing is looked at
    CHECK(steps == 1);
    CHECK(most == 0);
}

TEST_CASE("ai: the Industrialist's farm prefers ground of its own and a processor in reach") {
    using namespace sim::ai;
    enum class Better { None, Processor, OwnGround };
    const auto row = [](std::uint8_t character, Better better) {
        LongCity g(2, 100);
        auto& farm = *g.buildings.by_id(20990);
        farm.prod_kind = assets::prod::kFarm;
        farm.ware = assets::ware::kTobacco;
        farm.raw_ware = assets::ware::kTobaccoField;
        farm.radius = 2;
        auto& shop = *g.buildings.by_id(20621);
        shop.prod_kind = assets::prod::kWorkshop;
        shop.ware = assets::ware::kTobaccoGoods;
        shop.raw_ware = assets::ware::kTobacco;
        shop.radius = 8;
        g.buildings.by_id(20809)->ware = 1;
        g.buildings.by_id(20809)->radius = 16;
        g.buildings.by_id(kGround)->ware = assets::ware::kGrass;
        // Two like roads, each with a market; the search looks along the northern one first.
        for (const int y : {30, 70}) {
            for (int x = 10; x <= 24; ++x) {
                g.place(20411, x, y);
            }
            place_working(g, 20809, 25, static_cast<std::uint16_t>(y));
        }
        if (better == Better::Processor) {
            place_working(g, 20621, 14, 76);
        } else if (better == Better::OwnGround) {
            // A woodcutter's circle over the northern sites.
            g.buildings.by_id(20701)->radius = 12;
            place_working(g, 20701, 16, 40);
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.player());
        p.strategy.character = character;
        p.cities = p.surveyed = 1;
        p.plans.emplace_back();
        p.segments = {{10, 30, 24, 30, 1, 0, 0, 14, false}, {10, 70, 24, 70, 1, 0, 0, 14, false}};
        p.stack = {kTobacco};
        p.search.slot = kSlotTobacco;
        p.search.building = 20990;
        p.search.x = p.search.ref_x = 24;
        p.search.y = p.search.ref_y = 30;
        p.search.remaining = 14;
        Engine engine(s, state);
        for (int i = 0; i < 80 && !p.stack.empty() && p.stack.back() == kTobacco; ++i) {
            engine.tick(50);
        }
        REQUIRE(p.search.best > 0);
        return p.search.best_y0;
    };
    CHECK(row(character::kIndustrialist, Better::None) < 50);
    CHECK(row(character::kIndustrialist, Better::Processor) > 50);
    CHECK(row(character::kIndustrialist, Better::OwnGround) > 50);
    for (const auto other : {character::kSettler, character::kTrader}) {
        CHECK(row(other, Better::Processor) < 50);
        CHECK(row(other, Better::OwnGround) < 50);
    }
}

TEST_CASE("ai: the Industrialist clears a chapel, a school or a fire station its houses no longer need") {
    using namespace sim::ai;
    namespace hs = sim::house_service;
    const auto drops = [](std::uint8_t character, std::int32_t prod, assets::ServiceBits first,
                          assets::ServiceBits second, std::uint8_t tier, sim::Outbreaks fires) {
        LongCity g;
        std::vector<assets::ResidentClass> classes(5);  // with the original's needs
        for (std::size_t k = 0; k < classes.size(); ++k) {
            classes[k].look = static_cast<std::uint8_t>(k);
        }
        g.buildings.set_resident_classes(std::move(classes));
        g.buildings.by_id(20803)->prod_kind = prod;
        place_working(g, 20803, 16, 60);
        for (const auto& [x, y, services] :
             {std::tuple{12, 60, first}, std::tuple{20, 60, second}, std::tuple{20, 30, assets::ServiceBits{0}}}) {
            sim::House h;
            h.x = static_cast<std::uint16_t>(x);
            h.y = static_cast<std::uint16_t>(y);
            h.city = 0;
            // The third house, out of reach, lacks everything; only a fire station looks so far.
            h.resident_class = y == 30 ? std::uint8_t{2} : tier;
            h.services = services;
            g.place(20605, x, y);
            g.world.add_house(h);
        }
        sim::Rules rules;
        rules.fires = fires;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        // The simulation takes the services from the buildings as it starts; these stand for others' reach.
        for (const auto& [x, services] : {std::pair{12, first}, std::pair{20, second}}) {
            g.world.house(0, static_cast<std::uint16_t>(x), 60)->services = services;
        }
        State state;
        Engine engine(s, state);
        auto p = g.player();
        p.strategy.character = character;
        p.plans.emplace_back().slots[kSlotHouses].fail_level = kNoSiteLevel;
        const bool dropped = SupplyTest::drop_service(engine, p, 16, 60);
        const auto* left = g.buildings.by_sprite(g.world.island(0).map.top(16, 60).sprite);
        CHECK((left != nullptr && left->id == 20803) == !dropped);
        CHECK(p.plans[0].slots[kSlotHouses].fail_level == (dropped ? 0 : kNoSiteLevel));
        return dropped;
    };
    constexpr auto kInd = character::kIndustrialist;
    constexpr auto kFires = sim::Outbreaks::Original;
    const auto both = [](std::uint32_t a, std::uint32_t b) { return static_cast<assets::ServiceBits>(a | b); };
    const auto church = both(hs::kKapelle, hs::kKirche);
    CHECK(drops(kInd, assets::prod::kKapelle, church, church, 1, kFires));
    CHECK(!drops(kInd, assets::prod::kKapelle, church, hs::kKapelle, 1, kFires));  // one house has no church
    const auto college = both(hs::kSchule, hs::kHochschule);
    CHECK(drops(kInd, assets::prod::kSchule, college, college, 2, kFires));
    CHECK(!drops(kInd, assets::prod::kSchule, hs::kSchule, college, 2, kFires));
    // Nothing stands in for a tavern, nor for the church where merchants may live.
    CHECK(!drops(kInd, assets::prod::kWirt, church, church, 2, kFires));
    CHECK(!drops(kInd, assets::prod::kKirche, church, church, 2, kFires));
    // Fires start with pioneers and settlers.
    CHECK(!drops(kInd, assets::prod::kBrunnen, hs::kBrunnen, hs::kBrunnen, 2, kFires));
    CHECK(!drops(kInd, assets::prod::kBrunnen, hs::kBrunnen, hs::kBrunnen, 1, kFires));
    CHECK(drops(kInd, assets::prod::kBrunnen, hs::kBrunnen, hs::kBrunnen, 1, sim::Outbreaks::Off));
    for (const auto other : {character::kSettler, character::kTrader, character::kAggressor, character::kConqueror}) {
        CHECK(!drops(other, assets::prod::kKapelle, church, church, 1, kFires));
        CHECK(!drops(other, assets::prod::kBrunnen, hs::kBrunnen, hs::kBrunnen, 2, kFires));
    }
}

TEST_CASE("ai: the Industrialist's capital gives up a workshop for houses only once its good arrives from elsewhere") {
    using namespace sim::ai;
    struct Case {
        std::uint8_t character = character::kIndustrialist;
        std::uint16_t outside = 60;         ///< made in the other city, 1/32 t a minute
        std::uint32_t stock = 50 * 32;      ///< in the capital's store of 50 t
        std::uint16_t fail = kNoSiteLevel;  ///< the capital's search for house sites
        std::int32_t money = 30000;
        std::vector<std::uint32_t> landed{10, 25, 40, 55};  ///< minutes ago own ships unloaded, within the last hour
        std::uint32_t load = 10 * 32;                       ///< each time
        std::uint32_t minutes = 60;                         ///< the ledger has
        std::uint32_t taken = 0;                            ///< by own ships in that time
        bool supplied = true;                               ///< whether that counts as supplied (made_elsewhere)
    };
    const auto reclaims = [](const Case& k) {
        LongCity g;
        auto& shop = *g.buildings.by_id(20990);
        shop.prod_kind = assets::prod::kWorkshop;
        shop.ware = assets::ware::kCloth;
        shop.interval = 10;
        g.world.player(kComputer)->money = k.money;
        std::vector<assets::ResidentClass> classes(5);
        classes[0].needs = {{assets::ware::kCloth, 2}};
        g.buildings.set_resident_classes(std::move(classes));
        sim::City other;
        other.island = 0;
        other.index = 1;
        other.owner = kComputer;
        g.world.add_city(other);
        auto& capital = *g.world.city(0, 0);
        capital.inhabitants = {400};
        capital.ensure_ware(assets::ware::kCloth);
        capital.goods[assets::ware::kCloth] = k.stock;
        for (std::uint32_t ago = k.minutes; ago > 0; --ago) {
            if (std::ranges::find(k.landed, ago) != k.landed.end()) {
                capital.book(assets::ware::kCloth, sim::GoodsFlow::ShippedIn, k.load);
            }
            if (ago == 1 && k.taken != 0) {
                capital.book(assets::ware::kCloth, sim::GoodsFlow::ShippedOut, k.taken);
            }
            capital.ledger.close_minute(capital.goods);
        }
        g.prepare_district();
        // A district about the market, a weaver in it that makes little, and the other city's.
        const auto weaver = [&](std::uint16_t x, std::uint16_t y, std::uint8_t city, std::uint16_t made) {
            REQUIRE(g.world.island(0).map.place(shop, x, y, 0, 0, kComputer, city).ok());
            sim::Production pr;
            pr.x = x;
            pr.y = y;
            pr.elapsed = 60;
            pr.produced = made;
            g.world.set_production(pr);
        };
        weaver(27, 90, 0, 1);
        weaver(10, 8, 1, k.outside);
        sim::Simulation s(g.world, g.buildings, g.figures);
        capital.capacity = 50 * 32;  // taken from the Kontor as the simulation starts
        State state;
        Engine engine(s, state);
        auto p = g.player();
        p.strategy.character = k.character;
        p.town_seed = 1;
        auto& plan = p.plans.emplace_back();
        plan.stage = stage::kCitizens;
        plan.land = 3000;
        plan.slots[kSlotHouses].count = kDistrictHouses;
        plan.slots[kSlotHouses].fail_level = k.fail;
        // While that holds the planner asks for no new weaver either (need).
        CHECK(SupplyTest::made_elsewhere(engine, p, assets::ware::kCloth) == k.supplied);
        CHECK(!SupplyTest::made_elsewhere(engine, p, g.buildings.food_ware()));
        const bool gone = SupplyTest::reclaim(engine, p, 27, 90);
        CHECK((g.world.production(0, 27, 90) == nullptr) == gone);
        CHECK(g.world.production(0, 10, 8) != nullptr);
        return gone;
    };
    CHECK(reclaims({}));
    CHECK(!reclaims({.outside = 1, .supplied = false}));     // the other city makes too little
    CHECK(!reclaims({.stock = 5 * 32, .supplied = false}));  // the store is not full
    CHECK(!reclaims({.fail = 0}));                           // houses still find sites
    // Stranded: a full store here and a surplus there, but no ship brought anything.
    CHECK(!reclaims({.landed = {}, .supplied = false}));
    CHECK(!reclaims({.landed = {40, 55}, .supplied = false}));            // the route stopped half an hour ago
    CHECK(!reclaims({.landed = {10}, .load = 1280, .supplied = false}));  // one big load is no route
    CHECK(!reclaims({.load = 32, .supplied = false}));                    // less than the inhabitants use
    CHECK(!reclaims({.taken = 40 * 32, .supplied = false}));              // the ships took it away again
    CHECK(!reclaims({.minutes = 59, .supplied = false}));                 // too short a record
    CHECK(!reclaims({.character = character::kSettler, .supplied = false}));
    CHECK(!reclaims({.character = character::kTrader, .supplied = false}));
}

TEST_CASE("ai: only mature cities take extra search steps on long roads, bounded by the visit budget") {
    for (const auto houses : {sim::ai::kDistrictHouses - 1, sim::ai::kDistrictHouses}) {
        for (const int segments : {11, 12, 120}) {
            LongCity g;
            g.prepare_district(houses);
            g.buildings.by_id(20809)->ware = 1;
            sim::Simulation s(g.world, g.buildings, g.figures);
            sim::ai::State state;
            state.initialised = true;
            auto& p = state.players.emplace_back(g.player());
            p.cities = p.surveyed = 1;
            p.plans.emplace_back().slots[sim::ai::kSlotHouses].count = static_cast<std::uint16_t>(houses);
            p.stack = {sim::ai::kToolsmith};
            p.segments.assign(static_cast<std::size_t>(segments), {26, 87, 27, 87, 1, 0, 0, 1, false});
            p.search.slot = sim::ai::kSlotToolsmith;
            p.search.building = 20990;
            p.search.x = p.search.ref_x = 27;
            p.search.y = p.search.ref_y = 87;
            sim::ai::Engine engine(s, state);
            engine.tick(50);
            REQUIRE(p.search.best > 0);
            const int expected = houses < sim::ai::kDistrictHouses || segments == 11 ? 1 : segments == 12 ? 2 : 8;
            CHECK(p.search.segment == expected);
        }
    }
}

TEST_CASE("ai: new workshops open connected land on opposite frontiers without chaining markets") {
    for (const auto character : {sim::ai::character::kSettler, sim::ai::character::kTrader,
                                 sim::ai::character::kAggressor, sim::ai::character::kConqueror}) {
        LongCity g(2, 54);
        auto& map = g.world.island(0).map;
        g.world.player(kComputer)->money = 30000;
        g.world.player(kComputer)->sales = 100 * 480;
        g.buildings.by_id(20809)->radius = 16;
        // Two unclaimed woods, one on either side of the town's east-west road.
        for (const int row : {36, 71}) {
            for (int y = row - 6; y <= row + 6; ++y) {
                for (int x = 12; x <= 35; ++x) {
                    REQUIRE(map.place(*g.buildings.by_id(kTree), x, y, 0, 0).ok());
                    map.set_city(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), sim::MapCell::kNoCity,
                                 sim::kNoPlayer);
                }
            }
        }
        for (int x = 22; x <= 31; ++x) {
            g.place(20411, x, 54);
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        state.initialised = true;
        state.players.push_back(g.player());
        auto& p = state.players.front();
        p.strategy.character = character;
        p.cities = p.surveyed = 1;
        auto& plan = p.plans.emplace_back();
        plan.stage = sim::ai::stage::kMain;
        plan.land = 3600;
        plan.slots[sim::ai::kSlotHouses].count = 40;
        plan.slots[sim::ai::kSlotMarket].count = 1;
        sim::ai::Engine engine(s, state);
        for (const int y : {52, 55}) {
            // Resume the workshop search at its winning site. The normal task performs the build.
            p.stack = {sim::ai::kToolsmith};
            p.segments.clear();
            p.search = {};
            p.search.slot = sim::ai::kSlotToolsmith;
            p.search.building = 20990;
            p.search.best = 1;
            p.search.best_x0 = 27;
            p.search.best_x1 = 28;
            p.search.best_y0 = y;
            p.search.best_y1 = y + 1;
            const auto target = y == 52 ? 36U : 71U;
            REQUIRE(map.top(27, target).city == sim::MapCell::kNoCity);
            engine.tick(50);
            if (character != sim::ai::character::kSettler) {
                CHECK(map.top(27, target).city == sim::MapCell::kNoCity);
                CHECK(plan.slots[sim::ai::kSlotMarket].count == 1);
                continue;
            }
            REQUIRE(map.top(27, target).city == p.city);
            const auto markets = y == 52 ? 2 : 3;
            CHECK(plan.slots[sim::ai::kSlotMarket].count == markets);
            // A new road branches from the old road on this side of the town.
            bool connected = false;
            for (std::uint32_t x = 22; x <= 31; ++x) {
                const auto* tile = g.buildings.by_sprite(map.top(x, y == 52 ? 53U : 55U).sprite);
                connected = connected || (tile != nullptr && tile->kind == 1);
            }
            CHECK(connected);
            REQUIRE(p.stack.size() == 1);
            CHECK(p.stack.back() == sim::ai::kLayout);
            engine.tick(50);
            CHECK(p.stack.empty());
            CHECK(plan.slots[sim::ai::kSlotMarket].count == markets);
        }
    }
}

TEST_CASE("ai: an improved computer builds a further Kontor at a coast far from its first (Rules::more_kontors)") {
    LongCity g;
    sim::Rules rules;
    rules.more_kontors = true;
    sim::Simulation s(g.world, g.buildings, g.figures, rules);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p = g.player();
    const auto site = engine.further_kontor_site(p);
    REQUIRE(site.has_value());
    // At the beach by the market, where the build rules take it.
    CHECK(site->x >= 33);
    CHECK(site->y >= 80);
    CHECK(site->y <= 96);
    sim::BuildOrder order;
    order.player = kComputer;
    order.island = 0;
    order.items = {{kKontor, site->x, site->y, site->rotation, 0}};
    const sim::BuildPlan plan = sim::plan_build(g.world, g.buildings, order);
    CHECK(plan.items[0].ok());
    CHECK(plan.city == 0);
    // The planner queues it once the city has its market.
    p.plans.push_back(sim::ai::CityPlan{});
    p.plans.back().slots[sim::ai::kSlotMarket].count = 1;
    CHECK(engine.need_further_kontor(p));
    CHECK(p.stack.back() == sim::ai::kKontorMore);
    // Approach from the southern market's coast, within a single course search of both ports.
    auto ship = sim::make_ship("Merchant", 75, 96, kShipFigure, kComputer, 2);
    ship.cargo.resize(4);
    const sim::RouteStop destination[] = {{sim::Target::city_of(0, 0), {}}};
    const auto before = s.fleet().freight_seconds(ship, destination);
    // With it built, the coast is near a Kontor: no further site.
    g.place(kKontor, site->x, site->y, site->rotation);
    CHECK(sim::city_kontors(g.world, g.buildings, *g.world.city(0, 0)).size() == 2);
    CHECK(!engine.further_kontor_site(p).has_value());
    const auto after = s.fleet().freight_seconds(ship, destination);
    REQUIRE(before && after);
    CHECK(*after < *before);
    std::printf("extra Kontor estimate before=%u after=%u seconds\n", *before, *after);
}

TEST_CASE("ai: a computer builds a package's storehouse once its room fills, then its next step") {
    LongCity g;
    std::vector<assets::OwnBuilding> own;
    std::vector<std::string> warnings;
    assets::apply_own_buildings_file(
        g.buildings, own, "stores",
        "[small]\nlike = \"anno1602:20809\"\ngfx = 420\nstorehouse = true\n"
        "[big]\nlike = \"anno1602:20809\"\ngfx = 430\nstorehouse = true\nupgrade_of = \"stores:small\"\n",
        warnings);
    REQUIRE(warnings.empty());
    const std::uint32_t small = own[0].number;
    const std::uint32_t big = own[1].number;
    // A market with a dirt road, away from the coast.
    g.buildings.by_id(20809)->ware = sim::ware::kAll;
    g.place(20809, 16, 88);
    for (std::int32_t y = 80; y < 100; ++y) {
        g.place(20411, 20, y);
    }
    sim::Rules rules;
    rules.bugs.classic_ai = true;  // no budget: only the gold and goods in hand count
    sim::Simulation s(g.world, g.buildings, g.figures, rules);
    sim::ai::State state;
    state.players.push_back(g.player());
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer& p = state.players.back();
    p.plans.push_back(sim::ai::CityPlan{});
    sim::City& c = *g.world.city(0, 0);
    c.capacity = 100 * 32;
    CHECK(!engine.need_storehouse(p, 1));  // 20 t of 100
    c.capacity = 24 * 32;
    CHECK(!engine.need_storehouse(p, 0));
    const auto build = [&] {
        engine.build_segments(p);
        REQUIRE(engine.need_storehouse(p, 1));
        REQUIRE(p.stack.back() == sim::ai::kStorehouse);
        for (int i = 0; i < 1000 && !p.stack.empty() && p.stack.back() == sim::ai::kStorehouse; ++i) {
            engine.task_storehouse(p);
        }
        return engine.storehouses(c);
    };
    const auto first = build();
    REQUIRE(first.size() == 1);
    CHECK(first[0].type->id == small);
    // The buildings placed by hand have no production entry: the storehouse's 10 t are all the room.
    CHECK(c.capacity == 10 * 32);
    const auto second = build();
    REQUIRE(second.size() == 1);
    CHECK(second[0].type->id == big);
    CHECK(second[0].ox == first[0].ox);
    CHECK(second[0].oy == first[0].oy);
    CHECK(!engine.need_storehouse(p, 1));  // no further step, and one stands
}

TEST_CASE("ai: free_land counted per block equals a full count after every change of the island") {
    LongCity g;
    sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules{});
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    const auto same_as_full_count = [&] {
        sim::ai::State fresh_state;
        const sim::ai::Engine fresh(s, fresh_state);  // nothing cached: counts every tile
        for (const std::uint8_t own : {sim::MapCell::kNoCity, std::uint8_t{0}, std::uint8_t{1}}) {
            std::uint32_t percent = 0;
            std::uint32_t fresh_percent = 0;
            CHECK(engine.free_land_for(0, own, &percent) == fresh.free_land_for(0, own, &fresh_percent));
            CHECK(percent == fresh_percent);
        }
    };
    same_as_full_count();
    sim::IslandMap& map = g.world.island(0).map;
    const std::uint32_t before = engine.free_land_for(0, 0, nullptr);
    // Another city claims land.
    for (std::uint32_t y = 0; y < 20; ++y) {
        for (std::uint32_t x = 0; x < 10; ++x) {
            map.set_city(x, y, 1, kHuman);
        }
    }
    same_as_full_count();
    CHECK(engine.free_land_for(0, 0, nullptr) == before - 200);
    // A tile changes its picture in place, as a field growing does (here to the beach's).
    map.set_sprite(5, 50, map.top(36, 50).sprite);
    same_as_full_count();
    // A building placed across blocks, then demolished.
    g.place(kKontor, 15, 63);
    same_as_full_count();
    for (std::uint32_t y = 63; y < 66; ++y) {
        for (std::uint32_t x = 15; x < 18; ++x) {
            map.restore_ground(x, y);
        }
    }
    same_as_full_count();
    // A reload: the island's map replaced by another one, of the same size and of another.
    for (const auto& [w, h] : {std::pair{40U, 110U}, std::pair{50U, 30U}}) {
        sim::IslandMap other(w, h);
        for (std::uint32_t y = 0; y < h; ++y) {
            for (std::uint32_t x = 0; x < w; ++x) {
                const assets::BuildingType& b = *g.buildings.by_id(x % 3 == 0 ? kBeach : kGround);
                REQUIRE(other.place(b, static_cast<std::int32_t>(x), static_cast<std::int32_t>(y), 3, 0).ok());
            }
        }
        map = std::move(other);
        same_as_full_count();
    }
}

TEST_CASE("ai: no further Kontor near the first, without a market or the setting, or below Kontor II") {
    const auto wants = [](LongCity& g, bool classic, std::uint16_t markets) {
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        rules.more_kontors = g.world.more_kontors();
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p = g.player();
        p.plans.push_back(sim::ai::CityPlan{});
        p.plans.back().slots[sim::ai::kSlotMarket].count = markets;
        return engine.need_further_kontor(p);
    };
    {
        LongCity g;
        CHECK(wants(g, false, 1));
    }
    {
        LongCity g;
        CHECK(!wants(g, true, 1));  // the original's computers
        CHECK(!wants(g, false, 0));
    }
    {
        LongCity g(1);
        CHECK(!wants(g, false, 1));
    }
    {
        // Kontor II: one further Kontor, already built.
        LongCity g;
        g.place(kKontor, 35, 60, 3);
        CHECK(!wants(g, false, 1));
    }
    {
        LongCity g;
        g.world.set_more_kontors(false);
        CHECK(!wants(g, false, 1));
    }
    {
        // The market and producer by the first Kontor: no coast far from it in the city's markets.
        LongCity g(2, 10);
        sim::Rules rules;
        rules.more_kontors = true;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        CHECK(!engine.further_kontor_site(g.player()).has_value());
    }
}

TEST_CASE("ai: computer opponents switched off found nothing, by the rule or by the game's settings") {
    {
        Game g;
        sim::Rules rules;
        rules.computer_players = sim::Computers::Off;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        CHECK(!run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
    }
    {
        // Bit 1 of the settings word (TIMERS +0xA8): the original skips its AI tick.
        Game g;
        sim::World::GameSettings settings = g.world.game_settings();
        settings.flags |= sim::World::GameSettings::kNoComputers;
        g.world.set_game_settings(settings);
        sim::Simulation s(g.world, g.buildings, g.figures);
        CHECK(!run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
    }
    {
        // Switched on, they play whatever the game says.
        Game g;
        sim::World::GameSettings settings = g.world.game_settings();
        settings.flags |= sim::World::GameSettings::kNoComputers;
        g.world.set_game_settings(settings);
        sim::Rules rules;
        rules.computer_players = sim::Computers::On;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        CHECK(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
    }
}

TEST_CASE("ai: a computer founds its city at the open sea, not at a lake its ship cannot reach") {
    Game g(true, 10000, true);
    sim::Simulation s(g.world, g.buildings, g.figures);
    REQUIRE(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
    const sim::City* city = nullptr;
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            city = &c;
        }
    }
    REQUIRE(city != nullptr);
    REQUIRE(city->warehouse_x.has_value());
    CHECK(*city->warehouse_x >= 40);  // at the beach of column 46, not at the lake (column 25)
}

TEST_CASE("ai: a computer founds its city behind a spit whose water joins the open sea") {
    // Feedback 18, V1: land ahead of the beach inside the island's rectangle (here a spit along
    // column 48) shut every site off, though the channel between joins the sea at both ends.
    Game g;
    sim::IslandMap& map = g.world.island(1).map;
    for (std::int32_t y = 0; y < 50; ++y) {
        REQUIRE(map.place(*g.buildings.by_id(kGround), 48, y, 0, 0).ok());
    }
    sim::Simulation s(g.world, g.buildings, g.figures);
    CHECK(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
}

TEST_CASE("ai: a computer founds its city where ships reach it without a channel one tile wide") {
    // Feedback 22: a computer's Kontor stood in a bay that ships reached only through a channel one
    // or two tiles wide; its ships and the traders blocked each other there, and after 19 hours the
    // city had 243 inhabitants. Here a spit (column 48) leaves the northern half of the beach a
    // channel one tile wide, the southern half lies at the open sea.
    Game g;
    sim::IslandMap& map = g.world.island(1).map;
    for (std::int32_t y = 0; y < 25; ++y) {
        REQUIRE(map.place(*g.buildings.by_id(kGround), 48, y, 0, 0).ok());
    }
    sim::Simulation s(g.world, g.buildings, g.figures);
    REQUIRE(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
    const sim::City* city = nullptr;
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            city = &c;
        }
    }
    REQUIRE(city != nullptr);
    REQUIRE(city->warehouse_y.has_value());
    // Its middle row, which faces the water, at the southern half (before: row 17, in the channel).
    CHECK(*city->warehouse_y + 1 >= 25);
}

TEST_CASE("ai: a person who takes a seat over finds its ships standing") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    const std::uint32_t id = g.world.ships().front().id;
    // The computer sends its ship off to found a city; a person takes the seat over on the way.
    REQUIRE(run_until(s, 600'000, [&] { return !g.world.ship(id)->target.empty(); }));
    s.submit(sim::PlayerControl{kComputer, false});
    run(s, 1'000);
    const sim::Ship* ship = g.world.ship(id);
    REQUIRE(ship != nullptr);
    CHECK(ship->target.empty());
    const std::int32_t x = ship->x;
    const std::int32_t y = ship->y;
    run(s, 60'000);
    CHECK(g.world.ship(id)->x == x);
    CHECK(g.world.ship(id)->y == y);
    CHECK(g.cities_of(kComputer) == 0);
}

TEST_CASE("ai: the new city gets roads from the computer's own build orders") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    REQUIRE(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
    const std::int32_t after_founding = g.world.players()[kComputer].money;
    run(s, 60'000);
    std::size_t roads = 0;
    const sim::IslandMap& map = g.world.islands()[1].map;
    for (std::uint32_t y = 0; y < map.height(); ++y) {
        for (std::uint32_t x = 0; x < map.width(); ++x) {
            const sim::MapCell& c = map.top(x, y);
            const assets::BuildingType* b = c.empty() ? nullptr : g.buildings.by_sprite(c.sprite);
            roads += b != nullptr && b->kind == 1 && c.owner == kComputer ? 1U : 0U;
        }
    }
    CHECK(roads > 0);
    // Paid like any player's buildings, and never into debt.
    CHECK(g.world.players()[kComputer].money < after_founding);
    CHECK(g.world.players()[kComputer].money > 0);
}

TEST_CASE("ai: two runs of the same game stay the same, tick by tick") {
    Game a;
    Game b;
    sim::Simulation sa(a.world, a.buildings, a.figures);
    sim::Simulation sb(b.world, b.buildings, b.figures);
    // Through the voyage, the founding and the first roads.
    for (int step = 0; step < 12; ++step) {
        run(sa, 5'000);
        run(sb, 5'000);
        const auto ha = sa.state_hash();
        CHECK(ha == sb.state_hash());
        CHECK(same(sa.computers().view(), sb.computers().view()));
        CHECK(saved(sa.computers()) == saved(sb.computers()));
    }
    CHECK(a.cities_of(kComputer) == 1);
}

// Lockstep needs the same game on every machine (ADR 0004). This hash is checked on every build of
// CI (GCC, Clang, MSVC, Apple Clang), so a difference between compilers or standard libraries shows
// here. A change that alters the game on purpose updates the number, and says why in its PR.
TEST_CASE("ai: a computer's first minutes give the same state on every platform") {
    // Rules::aggressors off: the three characters of the games saved before the aggressor.
    for (const bool aggressors : {false, true}) {
        sim::Rules rules;
        rules.aggressors = aggressors;
        Game g;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        run(s, 90'000);
        const std::uint64_t hash = s.state_hash();
        // Names left empty without Text.cod (MD-10); SIMU in parts (DS-3); tiles by blocks (TB-26); a ship
        // whose goods do not fit at home is free again; the computers' state version 4 (a search's target);
        // the revised bread chain by default; the computers' state version 5 (the slots counted).
        // The wider hunter's hut by default. The military's state version 4 (the unit that goes first).
        // Up to 16 cities on an island by default (only the rules' bytes); improved computers without
        // the original's gifts, setting their own taxes, seeing only what their ships saw; the
        // computers' state version 9 (fleet target hold, left islands). Improved computers' cities
        // keep the figures of the statistics windows (their overview). With
        // Rules::aggressors (its key in the rules) the aggressor dealt out among the characters.
        const std::uint64_t kExpected = aggressors ? 0x36d499338366c6b7ULL : 0x3ad996b1abdabe1fULL;
        if (hash != kExpected) {
            std::printf("  state hash after 90 s: 0x%016llx\n", static_cast<unsigned long long>(hash));
        }
        CHECK(hash == kExpected);
        CHECK(g.cities_of(kComputer) == 1);
    }
}

TEST_CASE("ai: the fingerprint with the blocks' hashes kept is the one taken anew while the computer builds (TB-26)") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    for (int k = 0; k < 18; ++k) {
        run(s, 5'000);
        CHECK(s.state_hash() == s.state_hash_anew());
    }
    CHECK(g.cities_of(kComputer) == 1);
    // A tile changed behind the game's back changes the fingerprint at once.
    const std::uint64_t hash = s.state_hash();
    sim::IslandMap& map = g.world.island(0).map;
    map.set_anim_phase(0, map.height() - 1, static_cast<std::uint8_t>(map.top(0, map.height() - 1).anim_phase ^ 1U));
    CHECK(s.state_hash() != hash);
    CHECK(s.state_hash() == s.state_hash_anew());
}

TEST_CASE("ai: a game saved while the computer is under way goes on as if never saved") {
    // Saved before, during and after the voyage of the founding ship.
    bool under_way = false;
    for (const std::uint32_t at : {4'000U, 8'000U, 15'000U, 40'000U}) {
        Game a;
        sim::Simulation sa(a.world, a.buildings, a.figures);
        run(sa, at);
        const std::uint32_t ship = a.world.ships().front().id;
        under_way = under_way || (sa.computers().view().front().settling && sa.computers().directs(ship));
        const auto bytes = sim::write_game(a.world, a.buildings, &sa, sim::SaveOptions{false});
        REQUIRE(bytes.ok());
        auto loaded = sim::read_game(*bytes, a.buildings, nullptr, &a.figures);
        REQUIRE(loaded.ok());
        sim::World world = std::move(loaded).value();
        sim::Simulation sb(world, a.buildings, a.figures);
        CHECK(!sb.state_damaged());
        CHECK(same(sa.computers().view(), sb.computers().view()));
        CHECK(saved(sa.computers()) == saved(sb.computers()));
        CHECK(sa.state_hash() == sb.state_hash());
        CHECK(sa.computers().directs(ship) == sb.computers().directs(ship));
        run(sa, 30'000);
        run(sb, 30'000);
        CHECK(same(sa.computers().view(), sb.computers().view()));
        CHECK(sa.state_hash() == sb.state_hash());
        CHECK(a.cities_of(kComputer) == 1);
    }
    CHECK(under_way);
}

TEST_CASE("ai: a saved state with values out of range is refused, not run") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    run(s, 8'000);
    const std::vector<std::uint8_t> bytes = saved(s.computers());
    sim::ai::State good;
    {
        annokit::core::ByteReader in(bytes);
        sim::StateIn reader(in);
        sim::ai::Loader loader(reader, s.computers().state_version());
        loader(good);
        REQUIRE(reader.ok());
        REQUIRE(!good.players.empty());
    }
    const auto loads = [&](sim::ai::State state) {
        annokit::core::ByteWriter out;
        sim::ai::Saver saver(out);
        saver(state);
        const std::vector<std::uint8_t> data = out.take();
        annokit::core::ByteReader in(data);
        sim::ComputerPlayers computers(s);
        return computers.load(in, sim::ComputerPlayers::max_state_version());
    };
    CHECK(loads(good));
    sim::ai::State bad = good;
    bad.players[0].search.segment = -2'000'000'000;  // crashed the first step after loading
    CHECK(!loads(bad));
    bad = good;
    bad.players[0].search.slot = 0xFF;
    CHECK(!loads(bad));
    bad = good;
    bad.players.push_back(bad.players[0]);  // one computer acting twice a tick
    CHECK(!loads(bad));
    bad = good;
    bad.players[0].player = 200;
    CHECK(!loads(bad));
    bad = good;
    bad.players[0].stack = {sim::ai::kDevelop, sim::ai::kDevelop};
    CHECK(!loads(bad));
    bad = good;
    bad.players[0].stack = {0xEE};
    CHECK(!loads(bad));
    // Islands the world does not have, and a cursor that would take for ever to reach the map.
    using sim::ai::AiPlayer;
    const std::function<void(AiPlayer&)> damages[] = {
        [](AiPlayer& p) { p.island = 200; },
        [](AiPlayer& p) { p.home_island = 200; },
        [](AiPlayer& p) { p.yard_island = 200; },
        [](AiPlayer& p) { p.castle_island = std::uint16_t{200}; },
        [](AiPlayer& p) { p.settle.island = 200; },
        [](AiPlayer& p) { p.settle.island = -2; },
        [](AiPlayer& p) { p.plans.emplace_back().island = 200; },
        [](AiPlayer& p) { p.left_islands.emplace_back(std::uint16_t{200}, 1U); },
        [](AiPlayer& p) { p.strategy.freed_islands.push_back(200); },
        [](AiPlayer& p) { p.ships.emplace_back().patrol_island = 200; },
        [](AiPlayer& p) { p.search.phase = std::numeric_limits<std::int32_t>::min(); },
    };
    for (const auto& damage : damages) {
        bad = good;
        damage(bad.players[0]);
        CHECK(!loads(bad));
    }
}

TEST_CASE("ai: a state of version 1 loads and goes on as the same state") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    run(s, 8'000);
    const std::vector<std::uint8_t> now = saved(s.computers());
    sim::ai::State state;
    {
        annokit::core::ByteReader in(now);
        sim::StateIn reader(in);
        sim::ai::Loader loader(reader, s.computers().state_version());
        loader(state);
        REQUIRE(reader.ok());
    }
    // As version 1 wrote it: with an (empty) list of attack plans and a state byte per island.
    annokit::core::ByteWriter old;
    sim::ai::Saver saver(old, 1);
    saver(state);
    const std::vector<std::uint8_t> v1 = old.take();
    CHECK(v1 != now);
    annokit::core::ByteReader in(v1);
    sim::ComputerPlayers computers(s);
    REQUIRE(computers.load(in, 1));
    CHECK(saved(computers) == now);
}

TEST_CASE("ai: a state of version 2 loads without a yard request") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    run(s, 8'000);
    sim::ai::State state;
    {
        const std::vector<std::uint8_t> now = saved(s.computers());
        annokit::core::ByteReader in(now);
        sim::StateIn reader(in);
        sim::ai::Loader loader(reader, s.computers().state_version());
        loader(state);
        REQUIRE(reader.ok());
    }
    REQUIRE(!state.players.empty());
    for (sim::ai::AiPlayer& p : state.players) {
        p.yard_wanted = true;  // version 2 has no room for it
    }
    annokit::core::ByteWriter old;
    sim::ai::Saver saver(old, 2);
    saver(state);
    const std::vector<std::uint8_t> v2 = old.take();
    annokit::core::ByteReader in(v2);
    sim::ComputerPlayers computers(s);
    REQUIRE(computers.load(in, 2));
    // Saved again as the newest version: one byte more per computer, and no request (version 3),
    // the search's target (version 4) and the number of slots of each computer and city (version 5).
    const std::vector<std::uint8_t> again = saved(computers);
    std::size_t plans = 0;
    for (const sim::ai::AiPlayer& p : state.players) {
        plans += p.plans.size();
    }
    CHECK(again.size() == v2.size() + state.players.size() * (1 + 2 * sizeof(std::int32_t) + sizeof(std::uint32_t)) +
                              plans * sizeof(std::uint32_t));
    annokit::core::ByteReader back(again);
    sim::StateIn reader(back);
    sim::ai::State loaded;
    sim::ai::Loader loader(reader, computers.state_version());
    loader(loaded);
    REQUIRE(reader.ok());
    for (const sim::ai::AiPlayer& p : loaded.players) {
        CHECK(!p.yard_wanted);
    }
}

TEST_CASE("ai: a computer arming for a war still arms after the game is loaded (version 13)") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    run(s, 8'000);
    sim::ai::State state;
    {
        const std::vector<std::uint8_t> now = saved(s.computers());
        annokit::core::ByteReader in(now);
        sim::StateIn reader(in);
        sim::ai::Loader loader(reader, s.computers().state_version());
        loader(state);
        REQUIRE(reader.ok());
    }
    REQUIRE(!state.players.empty());
    state.players[0].strategy.war_arming = true;
    annokit::core::ByteWriter out;
    sim::ai::Saver saver(out, sim::ai::kStateWithArming);
    saver(state);
    const std::vector<std::uint8_t> bytes = out.take();
    annokit::core::ByteReader in(bytes);
    sim::ComputerPlayers computers(s);
    REQUIRE(computers.load(in, sim::ai::kStateWithArming));
    CHECK(computers.state_version() == sim::ai::kStateWithArming);
    // Saved again, it reads back with the flag.
    const std::vector<std::uint8_t> again = saved(computers);
    CHECK(again == bytes);
    annokit::core::ByteReader back(again);
    sim::StateIn reader(back);
    sim::ai::State loaded;
    sim::ai::Loader loader(reader, computers.state_version());
    loader(loaded);
    REQUIRE(reader.ok());
    CHECK(loaded.players[0].strategy.war_arming);
    // Without a computer arming, the state keeps its earlier version and bytes.
    CHECK(s.computers().state_version() < sim::ai::kStateWithArming);
}

TEST_CASE("ai: an aggressor's raid survives saving (version 23), a game without one keeps its version") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    run(s, 8'000);
    CHECK(s.computers().state_version() < sim::ai::kStateWithRaid);
    sim::ai::State state;
    {
        const std::vector<std::uint8_t> now = saved(s.computers());
        annokit::core::ByteReader in(now);
        sim::StateIn reader(in);
        sim::ai::Loader loader(reader, s.computers().state_version());
        loader(state);
        REQUIRE(reader.ok());
    }
    REQUIRE(!state.players.empty());
    state.players[0].strategy.raid = true;
    annokit::core::ByteWriter out;
    sim::ai::Saver saver(out, sim::ai::kStateWithRaid);
    saver(state);
    const std::vector<std::uint8_t> bytes = out.take();
    annokit::core::ByteReader in(bytes);
    sim::ComputerPlayers computers(s);
    REQUIRE(computers.load(in, sim::ai::kStateWithRaid));
    CHECK(computers.state_version() == sim::ai::kStateWithRaid);
    const std::vector<std::uint8_t> again = saved(computers);
    CHECK(again == bytes);
    annokit::core::ByteReader back(again);
    sim::StateIn reader(back);
    sim::ai::State loaded;
    sim::ai::Loader loader(reader, computers.state_version());
    loader(loaded);
    REQUIRE(reader.ok());
    CHECK(loaded.players[0].strategy.raid);
    CHECK(loaded.players[0].strategy.raid_until_ms == 0);
    loaded.players[0].strategy.raid_until_ms = 610'000;
    annokit::core::ByteWriter timed;
    sim::ai::Saver timed_saver(timed, sim::ai::kStateWithRaidDeadline);
    timed_saver(loaded);
    const auto timed_bytes = timed.take();
    annokit::core::ByteReader timed_in(timed_bytes);
    REQUIRE(computers.load(timed_in, sim::ai::kStateWithRaidDeadline));
    CHECK(computers.state_version() == sim::ai::kStateWithRaidDeadline);
    CHECK(saved(computers) == timed_bytes);
}

TEST_CASE("ai: a guard post cursor past 255 survives saving (version 25), a smaller one keeps the version") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    run(s, 8'000);
    CHECK(s.computers().state_version() < sim::ai::kStateWithWidePostCursor);
    sim::ai::State state;
    {
        const std::vector<std::uint8_t> now = saved(s.computers());
        annokit::core::ByteReader in(now);
        sim::StateIn reader(in);
        sim::ai::Loader loader(reader, s.computers().state_version());
        loader(state);
        REQUIRE(reader.ok());
    }
    REQUIRE(!state.players.empty());
    if (state.players[0].plans.empty()) {
        state.players[0].plans.emplace_back();
    }
    // An improved computer keeps a post for each of its markets: more than 255 on a large island.
    state.players[0].plans[0].posts.assign(300, sim::ai::GuardPost{});
    state.players[0].plans[0].post_cursor = 299;
    annokit::core::ByteWriter out;
    sim::ai::Saver saver(out, sim::ai::kStateWithWidePostCursor);
    saver(state);
    const std::vector<std::uint8_t> bytes = out.take();
    annokit::core::ByteReader in(bytes);
    sim::ComputerPlayers computers(s);
    REQUIRE(computers.load(in, sim::ai::kStateWithWidePostCursor));
    CHECK(computers.state_version() == sim::ai::kStateWithWidePostCursor);
    const std::vector<std::uint8_t> again = saved(computers);
    CHECK(again == bytes);
    annokit::core::ByteReader back(again);
    sim::StateIn reader(back);
    sim::ai::State loaded;
    sim::ai::Loader loader(reader, computers.state_version());
    loader(loaded);
    REQUIRE(reader.ok());
    CHECK(loaded.players[0].plans[0].posts.size() == 300);
    CHECK(loaded.players[0].plans[0].post_cursor == 299);
}

TEST_CASE("ai: a computer's attacks without a landing survive saving (version 18), older states load") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    run(s, 8'000);
    sim::ai::State state;
    {
        const std::vector<std::uint8_t> now = saved(s.computers());
        annokit::core::ByteReader in(now);
        sim::StateIn reader(in);
        sim::ai::Loader loader(reader, s.computers().state_version());
        loader(state);
        REQUIRE(reader.ok());
    }
    REQUIRE(!state.players.empty());
    // Without tries the state keeps its earlier version, so a version 17 reader reads it.
    CHECK(s.computers().state_version() < sim::ai::kStateWithAttackTries);
    state.players[0].strategy.attack_tries = {{0x0101, 5'000}, {0x0101, 6'000}};
    annokit::core::ByteWriter out;
    sim::ai::Saver saver(out, sim::ai::kStateWithAttackTries);
    saver(state);
    const std::vector<std::uint8_t> bytes = out.take();
    annokit::core::ByteReader in(bytes);
    sim::ComputerPlayers computers(s);
    REQUIRE(computers.load(in, sim::ai::kStateWithAttackTries));
    CHECK(computers.state_version() == sim::ai::kStateWithAttackTries);
    const std::vector<std::uint8_t> again = saved(computers);
    CHECK(again == bytes);
    annokit::core::ByteReader back(again);
    sim::StateIn reader(back);
    sim::ai::State loaded;
    sim::ai::Loader loader(reader, computers.state_version());
    loader(loaded);
    REQUIRE(reader.ok());
    CHECK(loaded.players[0].strategy.attack_tries == state.players[0].strategy.attack_tries);
    // A version 17 state loads with none.
    annokit::core::ByteWriter old;
    sim::ai::Saver old_saver(old, sim::ai::kStateWithWarParty);
    old_saver(state);
    const std::vector<std::uint8_t> v17 = old.take();
    annokit::core::ByteReader old_in(v17);
    sim::ComputerPlayers older(s);
    REQUIRE(older.load(old_in, sim::ai::kStateWithWarParty));
    CHECK(older.state_version() < sim::ai::kStateWithAttackTries);
}

TEST_CASE("ai: land freed on its island lets a computer's city search its sites anew, not the original's") {
    for (const bool classic : {false, true}) {
        Game g;
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s);
        // Every search of the city given up.
        sim::ai::State state;
        {
            const std::vector<std::uint8_t> now = saved(s.computers());
            annokit::core::ByteReader in(now);
            sim::StateIn reader(in);
            sim::ai::Loader loader(reader, s.computers().state_version());
            loader(state);
            REQUIRE(reader.ok());
        }
        std::optional<std::uint16_t> island;
        for (sim::ai::AiPlayer& p : state.players) {
            for (sim::ai::CityPlan& r : p.plans) {
                island = r.island;
                r.flags |= sim::ai::city_flag::kMarket;
                for (sim::ai::SlotState& slot : r.slots) {
                    slot.attempts = 2;
                    slot.fail_level = 2;
                }
            }
        }
        REQUIRE(island.has_value());
        annokit::core::ByteWriter out;
        sim::ai::Saver saver(out);
        saver(state);
        const std::vector<std::uint8_t> bytes = out.take();
        annokit::core::ByteReader in(bytes);
        sim::ComputerPlayers computers(s);
        REQUIRE(computers.load(in, sim::ComputerPlayers::max_state_version()));
        const auto given_up = [&](bool expected) {
            for (const auto& v : computers.view()) {
                for (const auto& c : v.plans) {
                    CHECK(((c.flags & sim::ai::city_flag::kMarket) != 0) == expected);
                    for (const auto& slot : c.slots) {
                        CHECK((slot[1] == 2 && slot[2] == 2) == expected);
                    }
                }
            }
        };
        computers.land_freed(static_cast<std::uint16_t>(*island + 1));  // another island
        given_up(true);
        computers.land_freed(*island);
        given_up(classic);  // the original waits for its hourly new start
    }
}

TEST_CASE("ai: at its hourly new start an improved computer keeps its cities' stages, the original's starts over") {
    for (const bool classic : {false, true}) {
        Game g;
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s);
        const auto state_of = [](const sim::ComputerPlayers& ai) {
            sim::ai::State state;
            const std::vector<std::uint8_t> now = saved(ai);
            annokit::core::ByteReader in(now);
            sim::StateIn reader(in);
            sim::ai::Loader loader(reader, ai.state_version());
            loader(state);
            REQUIRE(reader.ok());
            return state;
        };
        // The city has reached the main city's stage, and the hour is up.
        sim::ai::State state = state_of(s.computers());
        bool found = false;
        for (sim::ai::AiPlayer& p : state.players) {
            for (sim::ai::CityPlan& r : p.plans) {
                r.stage = sim::ai::stage::kMain;
                p.max_stage = sim::ai::stage::kMain;
                found = true;
            }
            p.init_ms = g.world.time_ms() + 1;
        }
        REQUIRE(found);
        annokit::core::ByteWriter out;
        sim::ai::Saver saver(out);
        saver(state);
        const std::vector<std::uint8_t> bytes = out.take();
        annokit::core::ByteReader in(bytes);
        sim::ComputerPlayers computers(s);
        REQUIRE(computers.load(in, sim::ComputerPlayers::max_state_version()));
        for (int i = 0; i < 30; ++i) {
            computers.tick(500);
        }
        bool started_over = false;
        for (const sim::ai::AiPlayer& p : state_of(computers).players) {
            started_over = started_over || p.init_ms <= g.world.time_ms();
        }
        CHECK(started_over);
        for (const auto& v : computers.view()) {
            for (const auto& c : v.plans) {
                CHECK((c.stage >= sim::ai::stage::kMain) == !classic);
            }
        }
    }
}

TEST_CASE("ai: the names for new cities and ships travel with the saved game") {
    Game a;
    sim::Simulation sa(a.world, a.buildings, a.figures);
    sa.offer_names({"Neustadt", "Altdorf"}, {"Seeadler"});
    sa.offer_names({"Newtown"}, {"Sea eagle"});  // the game has names already
    const std::vector<std::string> german{"Neustadt", "Altdorf"};
    CHECK(sa.city_names() == german);
    run(sa, 40'000);
    const auto bytes = sim::write_game(a.world, a.buildings, &sa, sim::SaveOptions{false});
    REQUIRE(bytes.ok());
    auto loaded = sim::read_game(*bytes, a.buildings, nullptr, &a.figures);
    REQUIRE(loaded.ok());
    sim::World world = std::move(loaded).value();
    sim::Simulation sb(world, a.buildings, a.figures);
    CHECK(!sb.state_damaged());
    // An installation in another language keeps the game's names, and the computers stay alike.
    sb.offer_names({"Newtown"}, {"Sea eagle"});
    CHECK(sb.city_names() == sa.city_names());
    CHECK(sa.state_hash() == sb.state_hash());
    CHECK(a.cities_of(kComputer) == 1);
    CHECK(a.world.cities().front().name == "Neustadt");
}

TEST_CASE("ai: the players' ships without a name get names of their own from the list") {
    // The start ships of the players five on are copies of a level's ship and come without a name.
    Game a;
    a.add_ship(kComputer, 80, 60).name.clear();
    a.add_ship(kHuman, 82, 60).name.clear();
    sim::Ship trader = sim::make_ship("", 84, 60, kShipFigure, kTrader, 2);
    a.world.add_ship(trader);
    sim::Simulation sa(a.world, a.buildings, a.figures);
    sa.offer_names({"Neustadt"}, {"Seeadler", "Gull", "Albatros"});
    const auto& ships = a.world.ships();
    CHECK(ships[0].name == "Ship");  // a named ship keeps its name
    REQUIRE(!ships[1].name.empty());
    REQUIRE(!ships[2].name.empty());
    CHECK(ships[1].name != ships[2].name);
    CHECK(ships[3].name.empty());  // only the players' ships
}

TEST_CASE("ai: the state of the computers goes to bytes and back whole") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    run(s, 20'000);
    const auto bytes = saved(s.computers());
    sim::ComputerPlayers copy(s);
    annokit::core::ByteReader in(bytes);
    REQUIRE(copy.load(in, s.computers().state_version()));
    CHECK(in.at_end());
    CHECK(same(copy.view(), s.computers().view()));
    CHECK(saved(copy) == bytes);
}

TEST_CASE("ai: damaged state is refused and leaves the computers as they were") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    run(s, 20'000);
    const auto bytes = saved(s.computers());
    REQUIRE(bytes.size() > 4);

    // A copy that knows a different moment: the state before the founding.
    Game h;
    sim::Simulation t(h.world, h.buildings, h.figures);
    run(t, 2'000);
    sim::ComputerPlayers copy(s);
    {
        const auto earlier = saved(t.computers());
        annokit::core::ByteReader in(earlier);
        REQUIRE(copy.load(in, t.computers().state_version()));
    }
    const auto before = saved(copy);
    REQUIRE(before != bytes);

    // Every truncation of the good state.
    std::size_t accepted = 0;
    for (std::size_t n = 0; n < bytes.size(); ++n) {
        annokit::core::ByteReader in(std::span(bytes.data(), n));
        accepted += copy.load(in, s.computers().state_version()) ? 1U : 0U;
    }
    CHECK(accepted == 0);
    CHECK(saved(copy) == before);

    // An unknown version, and garbage after the right one.
    {
        annokit::core::ByteReader in(bytes);
        CHECK(!copy.load(in, 0x63));
    }
    for (const std::uint8_t fill : {std::uint8_t{0xFF}, std::uint8_t{0x7F}, std::uint8_t{0x01}}) {
        std::vector<std::uint8_t> garbage(4096, fill);
        std::copy_n(bytes.begin(), 4, garbage.begin());
        annokit::core::ByteReader in(garbage);
        CHECK(!copy.load(in, s.computers().state_version()));
    }
    CHECK(saved(copy) == before);
}

TEST_CASE("ai: reset takes the computers from the world, and only them") {
    Game g;
    // A pirate slot too: the pirates are run by the same machinery.
    std::vector<sim::Player> players = g.world.players();
    players.push_back(sim::Player{});
    sim::make_neutral(players.back(), sim::faction::kPirates);
    g.world.set_players(players);
    sim::Simulation s(g.world, g.buildings, g.figures);
    REQUIRE(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
    run(s, 5'000);

    sim::ComputerPlayers fresh(s);
    fresh.reset();
    const auto view = fresh.view();
    REQUIRE(view.size() == 2);
    CHECK(view[0].player == kComputer);
    CHECK(view[1].player == 4);
    for (const auto& v : view) {
        CHECK(v.player != kHuman);
        CHECK(v.player != kTrader);
        CHECK(v.player != kNatives);
    }
    // The computer's city is known again, nothing is half done.
    CHECK(view[0].cities == 1);
    REQUIRE(view[0].plans.size() == 1);
    CHECK(view[0].plans[0].island == 1);
    CHECK(!view[0].settling);
    CHECK(view[0].stack.empty());
    CHECK(view[1].cities == 0);
}

TEST_CASE("ai: humans, the trader and the natives are left alone") {
    Game g(false);
    // The computer's slot is played by a human now; a human with a ship and money too.
    g.world.player(kComputer)->role = sim::PlayerRole::Human;
    sim::Ship& ship = g.add_ship(kHuman, 86, 45);
    const std::uint32_t id = ship.id;
    const std::uint32_t x = ship.x;
    const std::uint32_t y = ship.y;
    const std::vector<sim::Player> before = g.world.players();
    sim::Simulation s(g.world, g.buildings, g.figures);
    CHECK(s.computers().view().empty());
    run(s, 120'000);
    CHECK(s.computers().view().empty());
    CHECK(g.world.cities().empty());
    CHECK(!s.computers().directs(id));
    const sim::Ship* after = g.world.ship(id);
    REQUIRE(after != nullptr);
    CHECK(after->x == x);
    CHECK(after->y == y);
    for (std::size_t p = 0; p < before.size(); ++p) {
        CHECK(g.world.players()[p].money == before[p].money);
    }
}

TEST_CASE("ai: a seat the computer did not hold before is taken on when it becomes the computer's") {
    // A game saved after the host left gives the other people's seats to the computer.
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    run(s, 5'000);
    REQUIRE(s.computers().view().size() == 1);
    g.world.player(kHuman)->role = sim::PlayerRole::Computer;
    run(s, 1'000);
    const auto view = s.computers().view();
    REQUIRE(view.size() == 2);
    CHECK(view[0].player == kComputer);
    CHECK(view[1].player == kHuman);
}

TEST_CASE("ai: a computer without a ship founds nothing and harms nobody") {
    Game g(false);
    sim::Simulation s(g.world, g.buildings, g.figures);
    const std::int32_t money = g.world.players()[kComputer].money;
    run(s, 60'000);
    CHECK(g.world.cities().empty());
    CHECK(g.world.ships().empty());
    CHECK(g.world.players()[kComputer].money == money);
    CHECK(g.world.players()[kHuman].money == 10000);
    const auto view = s.computers().view();
    REQUIRE(view.size() == 1);
    CHECK(view[0].cities == 0);
    CHECK(!view[0].settling);
    CHECK(!s.computers().directs(0));
    CHECK(!s.computers().directs(12345));
}

TEST_CASE("ai: a computer a scenario keeps quiet stays so until a human breaks the peace") {
    Game g;
    g.add_ship(kHuman, 86, 10);  // a human still in the game
    g.world.player(kComputer)->scenario.flags = sim::scenario_flag::kPassive | sim::scenario_flag::kNoTrader;
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s);
    run(s, 120'000);
    CHECK(g.world.players()[kComputer].scenario.has(sim::scenario_flag::kPassive));
    // War with the human ends the switch for good; the others stay.
    auto& d = g.world.diplomacy();
    REQUIRE(d.set_peace(g.world, kHuman, kComputer, sim::Treaty::None, g.world.time_ms()));
    CHECK(run_until(s, 600'000,
                    [&] { return !g.world.players()[kComputer].scenario.has(sim::scenario_flag::kPassive); }));
    CHECK(g.world.players()[kComputer].scenario.flags == sim::scenario_flag::kNoTrader);
}

TEST_CASE("ai: a computer the scenario forbids colonies founds its first city, wants no second") {
    Game g;
    g.world.player(kComputer)->scenario.flags = sim::scenario_flag::kNoColonies;
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s);
    run(s, 600'000);
    CHECK(g.cities_of(kComputer) == 1);
    const auto view = s.computers().view();
    REQUIRE(view.size() == 1);
    CHECK(!view[0].settling);
}

TEST_CASE("ai: the original's computer without money founds its city all the same, an improved one cannot") {
    // The original gives a computer short of money its founding money (task 4); an improved
    // computer gets nothing from nowhere and cannot pay for the Kontor, as a player could not.
    const auto founds = [](bool original) {
        Game g(true, 0);
        sim::Rules rules;
        rules.bugs.classic_ai = original;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        const bool founded = run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; });
        run(s, 30'000);
        CHECK(g.world.players()[kComputer].money >= 0);
        CHECK(g.world.players()[kHuman].money == 10000);
        return founded;
    };
    CHECK(founds(true));
    CHECK(!founds(false));
}

TEST_CASE("ai: a computer founds beside a small city on a giant island, well away from it (Open1602)") {
    // One island, a human's only city at its northern end, the computer's ship beside that. On 80 x 200
    // tiles the computer leaves the island to the human, on 80 x 330 (a giant) it settles its south.
    for (const std::int32_t height : {200, 330}) {
        Game g;
        const std::vector<sim::Player> players = g.world.players();
        g.world = sim::World{120, 350};
        g.world.set_players(players);
        const auto island = g.add_coast_island(10, 10, 80, height);
        REQUIRE(g.world.islands()[island].giant() == (height == 330));
        sim::City c;
        c.island = island;
        c.owner = kHuman;
        c.inhabitants = {100};
        c.warehouse_x = 74;
        c.warehouse_y = 30;
        g.world.add_city(c);
        g.add_ship(kComputer, 100, 40);
        sim::Simulation s(g.world, g.buildings, g.figures);
        CHECK(run_until(s, 900'000, [&] { return g.cities_of(kComputer) != 0; }) == (height == 330));
        for (const sim::City& own : g.world.cities()) {
            if (own.owner == kComputer) {
                REQUIRE(own.warehouse_y);
                CHECK(*own.warehouse_y >= 30 + sim::WorldIsland::kGiantSpacing);
            }
        }
    }
}

TEST_CASE("ai: a computer founds beside a small city on a giant island, well away from it (Open1602)") {
    // One island, a human's only city at its northern end, the computer's ship beside that. On 80 x 200
    // tiles the computer leaves the island to the human, on 80 x 330 (a giant) it settles its south.
    for (const std::int32_t height : {200, 330}) {
        Game g;
        const std::vector<sim::Player> players = g.world.players();
        g.world = sim::World{120, 350};
        g.world.set_players(players);
        const auto island = g.add_coast_island(10, 10, 80, height);
        REQUIRE(g.world.islands()[island].giant() == (height == 330));
        sim::City c;
        c.island = island;
        c.owner = kHuman;
        c.inhabitants = {100};
        c.warehouse_x = 74;
        c.warehouse_y = 30;
        g.world.add_city(c);
        g.add_ship(kComputer, 100, 40);
        sim::Simulation s(g.world, g.buildings, g.figures);
        CHECK(run_until(s, 900'000, [&] { return g.cities_of(kComputer) != 0; }) == (height == 330));
        for (const sim::City& own : g.world.cities()) {
            if (own.owner == kComputer) {
                REQUIRE(own.warehouse_y);
                CHECK(*own.warehouse_y >= 30 + sim::WorldIsland::kGiantSpacing);
            }
        }
    }
}

TEST_CASE("ai: computers that draw a large first island share a giant one (Open1602)") {
    // A giant beside an ordinary island: both computers draw the giant, though one already goes there.
    // Without room for two (80 x 200) the second takes the ordinary island.
    for (const std::int32_t height : {200, 330}) {
        Game g;
        std::vector<sim::Player> players = g.world.players();
        players[kComputer].first_island = sim::FirstIsland::LargeAtRandom;
        players.push_back(players[kComputer]);
        const auto second = static_cast<sim::PlayerId>(players.size() - 1);
        g.world = sim::World{250, 350};
        g.world.set_players(players);
        const auto large = g.add_coast_island(10, 10, 80, height);
        g.add_coast_island(150, 10, 60, 60);
        g.add_ship(kComputer, 100, 40);
        g.add_ship(second, 100, 300);
        sim::Simulation s(g.world, g.buildings, g.figures);
        REQUIRE(run_until(s, 900'000, [&] { return g.cities_of(kComputer) != 0 && g.cities_of(second) != 0; }));
        const auto on_large = std::ranges::count_if(g.world.cities(), [&](const auto& c) { return c.island == large; });
        CHECK(on_large == (height == 330 ? 2 : 1));
    }
}

TEST_CASE("ai: a city founded next to a young colony is remembered against the founder") {
    struct Case {
        sim::PlayerId founder = kHuman;
        std::uint16_t island = 0;  ///< where the new city lies
        bool colony = true;        ///< the computer has a colony on the islet
        std::uint32_t people = 0;  ///< its inhabitants (two classes)
        bool war = false;
    };
    // The computer's home city on the big island (island 1), a colony on the islet (island 0); then
    // somebody founds a city.
    const auto remembered = [](const Case& k) {
        Game g(false);
        const auto add_city = [&](std::uint16_t island, std::uint8_t index, sim::PlayerId owner, std::uint32_t people) {
            sim::City c;
            c.island = island;
            c.index = index;
            c.owner = owner;
            c.inhabitants = {people - people / 2, people / 2};
            g.world.add_city(c);
        };
        add_city(1, 0, kComputer, 0);
        if (k.colony) {
            add_city(0, 0, kComputer, k.people);
        }
        if (k.war) {
            g.world.diplomacy().relation(kComputer, kHuman).peace = sim::Treaty::None;
        }
        add_city(k.island, 1, k.founder, 0);
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ComputerPlayers ai(s);
        ai.reset();
        ai.city_founded(k.island, 1);
        const auto& events = g.world.diplomacy().events(kComputer);
        return std::any_of(events.begin(), events.end(), [&](const sim::DiplomacyEvent& e) {
            return e.type == sim::DiplomacyEventType::Settled && e.partner == k.founder;
        });
    };

    const auto with = [](auto&& change) {
        Case k;
        change(k);
        return k;
    };
    CHECK(remembered(Case{}));                                         // at peace with the founder
    CHECK(remembered(with([](Case& k) { k.people = 9; })));            // nine are still a young colony
    CHECK(!remembered(with([](Case& k) { k.people = 10; })));          // ten are not
    CHECK(!remembered(with([](Case& k) { k.war = true; })));           // at war: nothing more to hold against him
    CHECK(!remembered(with([](Case& k) { k.island = 1; })));           // on the island of the home city
    CHECK(!remembered(with([](Case& k) { k.founder = kComputer; })));  // its own second city there
    CHECK(!remembered(with([](Case& k) { k.colony = false; })));       // no colony of the computer there
}

TEST_CASE("ai: a computer answers a ship that is about to found a city on its island") {
    using Kind = sim::DiplomacyNotice::Kind;
    struct Case {
        sim::PlayerId asker = kHuman;
        std::uint16_t island = 0;  ///< where the ship wants to found
        std::uint32_t people = 9;  ///< inhabitants of the computer's colony on the islet
        std::uint8_t max_stage = 0x29;
        bool home = true;  ///< the computer's home city is known (on the big island)
        bool war = false;
        std::uint16_t size = 0;  ///< template size of the islet
    };
    // The computer's home city on the big island (island 1), a colony on the islet (island 0).
    const auto answer = [](const Case& k) -> std::optional<sim::DiplomacyNotice> {
        Game g(false);
        const auto add_city = [&](std::uint16_t island, sim::PlayerId owner, std::uint32_t people) {
            sim::City c;
            c.island = island;
            c.owner = owner;
            c.inhabitants = {people - people / 2, people / 2};
            g.world.add_city(c);
        };
        add_city(1, kComputer, 400);
        add_city(0, kComputer, k.people);
        g.world.island(0).header.template_size = k.size;
        if (k.war) {
            g.world.diplomacy().relation(kComputer, kHuman).peace = sim::Treaty::None;
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ComputerPlayers ai(s);
        ai.reset();
        sim::ai::State state;
        {
            const std::vector<std::uint8_t> now = saved(ai);
            annokit::core::ByteReader in(now);
            sim::StateIn reader(in);
            sim::ai::Loader loader(reader, ai.state_version());
            loader(state);
            REQUIRE(reader.ok());
        }
        for (sim::ai::AiPlayer& p : state.players) {
            p.max_stage = k.max_stage;
            p.home_valid = k.home;
            p.home_island = 1;
        }
        annokit::core::ByteWriter out;
        sim::ai::Saver saver(out, sim::ComputerPlayers::max_state_version());
        saver(state);
        const std::vector<std::uint8_t> bytes = out.take();
        annokit::core::ByteReader in(bytes);
        REQUIRE(ai.load(in, sim::ComputerPlayers::max_state_version()));
        (void)g.world.diplomacy().take_notices();
        ai.founding_query(k.asker, k.island);
        const auto notices = g.world.diplomacy().take_notices();
        if (notices.empty()) {
            return std::nullopt;
        }
        REQUIRE(notices.size() == 1);
        CHECK(notices[0].to == k.asker);
        CHECK(notices[0].from == kComputer);
        CHECK(notices[0].island == k.island);  // its city there
        return notices[0];
    };
    const auto kind = [&](const Case& k) { return answer(k).value().kind; };
    const auto with = [](auto&& change) {
        Case k;
        change(k);
        return k;
    };
    // A young colony of a computer that has reached the merchants: it would tolerate it.
    CHECK(kind(Case{}) == Kind::FoundingTolerated);
    CHECK(kind(with([](Case& k) { k.people = 10; })) == Kind::FoundingRefused);       // a colony of ten is not young
    CHECK(kind(with([](Case& k) { k.max_stage = 0x28; })) == Kind::FoundingRefused);  // not that far yet
    // On the island of its home city, or with no home city known: a protest under threat of war.
    CHECK(kind(with([](Case& k) { k.island = 1; })) == Kind::FoundingProtest);
    CHECK(kind(with([](Case& k) { k.home = false; })) == Kind::FoundingProtest);
    // No answer at war, on a large island, to itself, or where it has no city.
    CHECK(!answer(with([](Case& k) { k.war = true; })));
    CHECK(!answer(with([](Case& k) { k.size = 4; })));
    CHECK(answer(with([](Case& k) { k.size = 3; })));
    CHECK(!answer(with([](Case& k) { k.asker = kComputer; })));
    CHECK(!answer(with([](Case& k) { k.island = 7; })));
}

TEST_CASE("ai: a computer's colony plan and the ship kept for it survive a save") {
    Game g(false);
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ComputerPlayers ai(s);
    ai.reset();
    const std::uint32_t before = ai.state_version();
    CHECK(before < sim::ai::kStateWithColonyPlan);  // no plan: the older version suffices
    sim::ai::State state;
    {
        const std::vector<std::uint8_t> now = saved(ai);
        annokit::core::ByteReader in(now);
        sim::StateIn reader(in);
        sim::ai::Loader loader(reader, before);
        loader(state);
        REQUIRE(reader.ok());
    }
    REQUIRE(!state.players.empty());
    state.players[0].settle.plan_crop = sim::ware::kTobaccoField;
    state.players[0].settle.plan_ms = 123'456;
    state.players[0].settle.plan_ship = 7;
    annokit::core::ByteWriter out;
    sim::ai::Saver saver(out, sim::ComputerPlayers::max_state_version());
    saver(state);
    const std::vector<std::uint8_t> bytes = out.take();
    annokit::core::ByteReader in(bytes);
    REQUIRE(ai.load(in, sim::ComputerPlayers::max_state_version()));
    CHECK(ai.state_version() == sim::ai::kStateWithColonyPlan);
    const std::vector<std::uint8_t> again = saved(ai);
    annokit::core::ByteReader in2(again);
    sim::StateIn reader(in2);
    sim::ai::State copy;
    sim::ai::Loader loader(reader, sim::ai::kStateWithColonyPlan);
    loader(copy);
    REQUIRE(reader.ok());
    REQUIRE(!copy.players.empty());
    CHECK(copy.players[0].settle.plan_crop == sim::ware::kTobaccoField);
    CHECK(copy.players[0].settle.plan_ms == 123'456);
    CHECK(copy.players[0].settle.plan_ship == 7);
    // A game saved before (version 12, a ship being loaded) loads and saves the same bytes again.
    state.players[0].settle.plan_crop = 0;
    state.players[0].settle.plan_ms = 0;
    state.players[0].settle.plan_ship = 0;
    state.players[0].settle.load_ms = 7'000;
    annokit::core::ByteWriter older;
    sim::ai::Saver old_saver(older, sim::ai::kStateWithColonyLoad);
    old_saver(state);
    const std::vector<std::uint8_t> v12 = older.take();
    annokit::core::ByteReader in3(v12);
    REQUIRE(ai.load(in3, sim::ai::kStateWithColonyLoad));
    CHECK(ai.state_version() == sim::ai::kStateWithColonyLoad);
    CHECK(saved(ai) == v12);
}

TEST_CASE("ai: a founding the computers do not know of is ignored") {
    Game g(false);
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ComputerPlayers ai(s);
    ai.reset();
    const auto before = saved(ai);
    ai.city_founded(1, 0);   // no such city
    ai.city_founded(99, 7);  // no such island
    CHECK(saved(ai) == before);
    for (const auto& e : g.world.diplomacy().events(kComputer)) {
        CHECK(e.type == sim::DiplomacyEventType::None);
    }
}

TEST_CASE("ai: computers sign trade treaties with each other and leave their peace alone") {
    Game g;
    // Slot 0 is a computer with a city on the islet.
    g.world.player(kHuman)->role = sim::PlayerRole::Computer;
    sim::City c;
    c.island = 0;
    c.owner = kHuman;
    g.world.add_city(c);
    sim::Simulation s(g.world, g.buildings, g.figures);
    const auto& d = g.world.diplomacy();
    REQUIRE(d.relation(kComputer, kHuman).trade == sim::Treaty::None);
    const sim::Treaty with_trader = d.relation(kComputer, kTrader).trade;
    const bool signed_both = run_until(s, 600'000, [&] {
        return d.relation(kComputer, kHuman).trade == sim::Treaty::Signed &&
               d.relation(kHuman, kComputer).trade == sim::Treaty::Signed;
    });
    CHECK(signed_both);
    CHECK(g.cities_of(kComputer) == 1);
    CHECK(d.relation(kComputer, kHuman).peace == sim::Treaty::Signed);
    CHECK(d.relation(kHuman, kComputer).peace == sim::Treaty::Signed);
    CHECK(d.relation(kComputer, kTrader).trade == with_trader);
}

TEST_CASE("ai: a computer's colony plan counts its own gold once") {
    // With its goal gold, a computer that has no gold vein wants a colony for it once its budget
    // carries one. Its colony plan keeps the colony's 2000 gold; holding 3000, the goal's colony is
    // still carried by that kept gold and is not refused as if it cost the gold a second time.
    Game g;
    assets::ResidentClass pioneers;
    pioneers.max_per_house = 2;
    pioneers.tax = 1;
    g.buildings.set_resident_classes({pioneers});
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s);
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            g.world.city(c.island, c.index)->inhabitants = {400};
        }
    }
    g.world.player(kComputer)->money = 3000;
    const std::vector<std::uint8_t> bytes = saved(s.computers());
    annokit::core::ByteReader in(bytes);
    sim::StateIn reader(in);
    sim::ai::State state;
    sim::ai::Loader loader(reader, s.computers().state_version());
    loader(state);
    REQUIRE(reader.ok());
    sim::ai::AiPlayer* p = nullptr;
    for (sim::ai::AiPlayer& k : state.players) {
        if (k.player == kComputer) {
            p = &k;
        }
    }
    REQUIRE(p != nullptr);
    p->strategy.goal = sim::ai::goal::kGold;
    p->settle.active = false;
    p->settle.ship = 0;
    sim::ai::Engine engine(s, state);
    p->settle.plan_crop = 0;
    CHECK(engine.goal_crop(*p) == assets::ware::kGold);
    // The plan holds its gold: the goal's colony is the same one, carried by the same gold.
    p->settle.plan_crop = assets::ware::kGold;
    CHECK(engine.goal_crop(*p) == assets::ware::kGold);
}

TEST_CASE("ai: below the hardest level a rival is near only by cities on islands the computer discovered") {
    // A player knows of another's city only once their ships have discovered its island. Here the
    // rival's city stands on the computer's home island, which the test leaves undiscovered; the
    // hardest level sees every city.
    for (const std::uint8_t difficulty : {std::uint8_t{2}, std::uint8_t{3}}) {
        Game g;
        sim::World::GameSettings settings = g.world.game_settings();
        settings.difficulty = difficulty;
        g.world.set_game_settings(settings);
        sim::City own;
        own.island = 1;
        own.owner = kComputer;
        g.world.add_city(own);
        sim::City theirs;
        theirs.island = 1;
        theirs.owner = kHuman;
        g.world.add_city(theirs);
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.home_valid = true;
        p.home_island = 1;
        p.home_city = 0;
        const bool hardest = difficulty == 3;
        REQUIRE(!g.world.islands()[1].discovered_by(kComputer));
        bool unseen = false;
        CHECK(engine.rival_near(p, kHuman, &unseen) == hardest);
        CHECK(unseen == !hardest);
        g.world.island(1).discover(kComputer);
        unseen = false;
        CHECK(engine.rival_near(p, kHuman, &unseen));
        CHECK(!unseen);
        // A player without a city there is not near.
        CHECK(!engine.rival_near(p, sim::PlayerId{2}));
    }
}

TEST_CASE("ai: below the hardest level a war is measured by the target's cities the computer knows of") {
    // A player reads the inhabitants of a city on the map, but only of cities on islands they have
    // discovered. The measure counts each known city's inhabitants and fifty for the city; the
    // hardest level counts every city.
    for (const std::uint8_t difficulty : {std::uint8_t{2}, std::uint8_t{3}}) {
        Game g;
        sim::World::GameSettings settings = g.world.game_settings();
        settings.difficulty = difficulty;
        g.world.set_game_settings(settings);
        for (const std::uint16_t island : {std::uint16_t{0}, std::uint16_t{1}}) {
            sim::City c;
            c.island = island;
            c.owner = kHuman;
            c.inhabitants = {100, 20};
            g.world.add_city(c);
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        const bool hardest = difficulty == 3;
        REQUIRE(!g.world.islands()[0].discovered_by(kComputer));
        REQUIRE(!g.world.islands()[1].discovered_by(kComputer));
        CHECK(engine.war_measure(p, kHuman) == (hardest ? 2U * 170U : 0U));
        g.world.island(1).discover(kComputer);
        CHECK(engine.war_measure(p, kHuman) == (hardest ? 2U : 1U) * 170U);
        g.world.island(0).discover(kComputer);
        CHECK(engine.war_measure(p, kHuman) == 2U * 170U);
    }
}

TEST_CASE("ai: below the hardest level a computer knows a partner's Kontor as a human would") {
    // A human opens a partner's Kontor window on an island they have discovered and see there its
    // offer: stock less what it keeps and what carriers have reserved, nothing under a ton. The
    // hardest level sees every Kontor and its stock less what it keeps.
    constexpr std::uint8_t kWare = assets::ware::kCloth;
    constexpr std::uint32_t kTon = 32;
    for (const std::uint8_t difficulty : {std::uint8_t{2}, std::uint8_t{3}}) {
        Game g;
        sim::World::GameSettings settings = g.world.game_settings();
        settings.difficulty = difficulty;
        g.world.set_game_settings(settings);
        sim::City c;
        c.island = 1;
        c.owner = kHuman;
        g.world.add_city(c);
        sim::City* city = g.world.city(1, 0);
        REQUIRE(city != nullptr);
        city->ensure_ware(kWare);
        city->trade.resize(std::size_t{kWare} + 1);
        city->trade[kWare].sell = true;
        city->trade[kWare].keep = 10 * kTon;
        city->goods[kWare] = 30 * kTon;
        city->reserved[kWare] = 4 * kTon;
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        const bool hardest = difficulty == 3;
        REQUIRE(!g.world.islands()[1].discovered_by(kComputer));
        CHECK(engine.kontor_known(p, *city) == hardest);
        g.world.island(1).discover(kComputer);
        CHECK(engine.kontor_known(p, *city));
        CHECK(engine.kontor_offer(kComputer, *city, kWare) == (hardest ? 20U : 16U) * kTon);
        // Less than a ton the window does not offer.
        city->reserved[kWare] = 20 * kTon - kTon / 2;
        CHECK(engine.kontor_offer(kComputer, *city, kWare) == (hardest ? 20U * kTon : 0U));
        // What it does not sell it offers nowhere.
        city->trade[kWare].sell = false;
        CHECK(engine.kontor_offer(kComputer, *city, kWare) == 0U);
    }
}

TEST_CASE("ai: a crop counts as grown by a computer only where its farm finds a site") {
    // The computer's island grows tobacco fully. Once its tobacco farm found no site there after
    // repeated tries, an improved computer no longer counts the crop as its own and may found a
    // colony for it; the original's computers count the island's crops as before.
    for (const bool original : {true, false}) {
        Game g;
        sim::Rules rules;
        rules.bugs.classic_ai = original;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s);
        const std::vector<std::uint8_t> bytes = saved(s.computers());
        annokit::core::ByteReader in(bytes);
        sim::StateIn reader(in);
        sim::ai::State state;
        sim::ai::Loader loader(reader, s.computers().state_version());
        loader(state);
        REQUIRE(reader.ok());
        sim::ai::AiPlayer* p = nullptr;
        for (sim::ai::AiPlayer& k : state.players) {
            if (k.player == kComputer) {
                p = &k;
            }
        }
        REQUIRE(p != nullptr);
        REQUIRE(!p->plans.empty());
        sim::ai::Engine engine(s, state);
        CHECK(engine.crop_available(*p, assets::ware::kTobaccoField));
        p->plans.front().slots[sim::ai::kSlotTobacco].fail_level = 2;
        CHECK(engine.crop_available(*p, assets::ware::kTobaccoField) == original);
        // Another crop of the island still counts.
        CHECK(engine.crop_available(*p, assets::ware::kSpiceField));
    }
}

TEST_CASE("ai: a computer at war takes a human's peace offer, unless it is still angry") {
    for (const bool angry : {false, true}) {
        Game g;
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s);
        auto& d = g.world.diplomacy();
        d.relation(kComputer, kHuman).peace = sim::Treaty::None;
        d.relation(kHuman, kComputer).peace = sim::Treaty::None;
        if (angry) {
            d.relation(kComputer, kHuman).damage = 400;  // a mood of -100
        }
        REQUIRE(d.set_peace(g.world, kHuman, kComputer, sim::Treaty::Offered, g.world.time_ms()));
        REQUIRE(d.relation(kComputer, kHuman).peace == sim::Treaty::Received);
        // A changed treaty is answered at once.
        run(s, 1'000);
        CHECK(d.relation(kComputer, kHuman).peace == (angry ? sim::Treaty::Received : sim::Treaty::Signed));
        CHECK(d.relation(kHuman, kComputer).peace == (angry ? sim::Treaty::Offered : sim::Treaty::Signed));
    }
}

TEST_CASE("ai: a computer a human has hurt declares war if it is as strong, else pays the pirates against him") {
    for (const bool human_fleet : {false, true}) {
        Game g;
        add_pirates(g);
        constexpr sim::PlayerId kPirates = 4;
        // The cannoneer's damage weighs the cannons of a fleet.
        const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
        auto figures = assets::FigureTable::from_cod(assets::cod::parse(
            "Objekt: FIGUR\n"
            "  Nummer: 21\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 4\n  Maxkanon: 6\n  Speed: 500\n"
            "  Drehtime: 0.13\n  Maxenergy: 50\n  Hitpoint: 2.0\n  Preis: 1000\n  Rohstoff: 23\n  Rohmenge: 25\n"
            "  Nummer: 25\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 3\n  Maxkanon: 8\n  Speed: 550\n"
            "  Drehtime: 0.13\n  Maxenergy: 65\n  Hitpoint: 2.0\n  Preis: 1500\n  Rohstoff: 23\n  Rohmenge: 32\n"
            "  Nummer: 13\n  Gfx: 0\n  Hitpoint: 50.0\n  Worktime: 1.0\n"
            "EndObj\n",
            types));
        REQUIRE(figures.ok());
        g.figures = std::move(figures).value();
        if (human_fleet) {
            // A warship (KRIEG1): a merchant ship's cannons are not seen below the hardest level.
            sim::Ship& warship = g.add_ship(kHuman, 5, 80);
            warship.figure = assets::figure::ship_figure(assets::figure::kFirstWarship);
            warship.cannons = 20;
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s);
        auto& d = g.world.diplomacy();
        REQUIRE(d.relation(kComputer, kHuman).peace == sim::Treaty::Signed);
        d.relation(kComputer, kHuman).damage = 400;
        // Rich enough to bribe the pirates, with 9000 to spare.
        g.world.player(kComputer)->money = 30'000;
        const std::int32_t before = g.world.players()[kComputer].money;
        // The computer looks at its relations every 30 s.
        run(s, 31'000);
        if (!human_fleet) {
            CHECK(d.relation(kComputer, kHuman).peace == sim::Treaty::None);
            CHECK(d.relation(kHuman, kComputer).peace == sim::Treaty::None);
            CHECK(!remembers(g.world, kPirates, sim::DiplomacyEventType::BribedBy, kComputer));
        } else {
            CHECK(d.relation(kComputer, kHuman).peace == sim::Treaty::Signed);
            CHECK(remembers(g.world, kPirates, sim::DiplomacyEventType::BribedBy, kComputer));
            CHECK(remembers(g.world, kPirates, sim::DiplomacyEventType::BribedAgainst, kHuman));
            CHECK(g.world.players()[kComputer].money < before);
        }
    }
}

TEST_CASE("ai: a fight at sea shows an improved computer a warship's cannons, not more") {
    for (const bool held : {false, true}) {
        Game g;
        const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
        auto figures = assets::FigureTable::from_cod(assets::cod::parse(
            "Objekt: FIGUR\n"
            "  Nummer: 21\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 4\n  Maxkanon: 6\n  Speed: 500\n"
            "  Drehtime: 0.13\n  Maxenergy: 50\n  Hitpoint: 2.0\n  Preis: 1000\n  Rohstoff: 23\n  Rohmenge: 25\n"
            "  Nummer: 25\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 3\n  Maxkanon: 8\n  Speed: 550\n"
            "  Drehtime: 0.13\n  Maxenergy: 65\n  Hitpoint: 2.0\n  Shotradius: 7\n  Shottime: 1.0\n  Worktime: 5.0\n"
            "  Stirbtime: 4.0\n"
            "EndObj\n",
            types));
        REQUIRE(figures.ok());
        g.figures = std::move(figures).value();
        // At war, a computer's warship with 8 cannons and a human's without any, 4 tiles apart.
        const std::uint16_t warship = assets::figure::ship_figure(assets::figure::kFirstWarship);
        sim::Ship& own = g.add_ship(kComputer, 78, 45);
        own.figure = warship;
        own.cannons = 8;
        const std::uint32_t shooter = own.id;
        sim::Ship& other = g.add_ship(kHuman, 82, 45);  // `own` may be moved by now
        other.figure = warship;
        other.cannons = 0;
        other.held = held;  // under the white flag it is kept from firing back
        const std::uint32_t target = other.id;
        sim::Simulation s(g.world, g.buildings, g.figures);
        auto& d = g.world.diplomacy();
        d.relation(kComputer, kHuman).peace = sim::Treaty::None;
        d.relation(kHuman, kComputer).peace = sim::Treaty::None;
        REQUIRE(d.hostile(kComputer, kHuman));
        const auto state = [&] {
            const std::vector<std::uint8_t> bytes = saved(s.computers());
            annokit::core::ByteReader in(bytes);
            sim::StateIn reader(in);
            sim::ai::State out;
            sim::ai::Loader loader(reader, s.computers().state_version());
            loader(out);
            REQUIRE(reader.ok());
            return out;
        };
        const auto sighting = [](const sim::ai::State& st, std::uint32_t ship) -> const sim::ai::Sighting* {
            const auto it = std::ranges::find(st.sightings, ship, &sim::ai::Sighting::ship);
            return it != st.sightings.end() ? &*it : nullptr;
        };
        // Before the first shot nothing is seen, and the state keeps its earlier version.
        CHECK(s.computers().state_version() < sim::ai::kStateWithSightings);
        // A shot of 8 cannons does twice a single cannon's damage (cannon_factor 2): three at least.
        bool fired = false;
        bool unarmed = false;
        for (std::uint32_t t = 0; t < 30'000 && !unarmed; t += 500) {
            run(s, 500);
            const sim::ai::State st = state();
            if (const sim::ai::Sighting* r = sighting(st, shooter)) {
                CHECK(r->armed == 3);
                fired = true;
            }
            if (const sim::ai::Sighting* r = sighting(st, target)) {
                unarmed = r->unarmed;
            }
        }
        CHECK(fired);
        // The human's ship did not fire back within a reload: it has no cannons. Under the white flag
        // that tells nothing.
        CHECK(unarmed == !held);
        // The sightings travel with the saved game.
        REQUIRE(s.computers().state_version() == sim::ai::kStateWithSightings);
        const std::vector<std::uint8_t> bytes = saved(s.computers());
        annokit::core::ByteReader in(bytes);
        sim::ComputerPlayers computers(s);
        REQUIRE(computers.load(in, sim::ai::kStateWithSightings));
        CHECK(saved(computers) == bytes);
    }
}

TEST_CASE("ai: a computer a human has hurt guesses the human's merchant ships armed as its own are") {
    // Merchant ships carry cannons too, and a ship's window shows none: the computer takes another
    // player's merchant ships to carry the share of their most that its own carry.
    for (const bool armed : {false, true}) {
        Game g;
        add_pirates(g);
        constexpr sim::PlayerId kPirates = 4;
        const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
        auto figures = assets::FigureTable::from_cod(assets::cod::parse(
            "Objekt: FIGUR\n"
            "  Nummer: 21\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 4\n  Maxkanon: 6\n  Speed: 500\n"
            "  Drehtime: 0.13\n  Maxenergy: 50\n  Hitpoint: 2.0\n  Preis: 1000\n  Rohstoff: 23\n  Rohmenge: 25\n"
            "  Nummer: 25\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 3\n  Maxkanon: 8\n  Speed: 550\n"
            "  Drehtime: 0.13\n  Maxenergy: 65\n  Hitpoint: 2.0\n  Preis: 1500\n  Rohstoff: 23\n  Rohmenge: 32\n"
            "  Nummer: 13\n  Gfx: 0\n  Hitpoint: 50.0\n  Worktime: 1.0\n"
            "EndObj\n",
            types));
        REQUIRE(figures.ok());
        g.figures = std::move(figures).value();
        // Four merchant ships of the human's with all their cannons, far off.
        for (std::uint32_t k = 0; k < 4; ++k) {
            g.add_ship(kHuman, 5 + 4 * k, 80).cannons = 6;
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s);
        // The computer's own merchant ship: unarmed, or with all its cannons.
        for (sim::Ship& ship : g.world.ships()) {
            if (ship.owner == kComputer) {
                ship.cannons = armed ? 6 : 0;
            }
        }
        auto& d = g.world.diplomacy();
        REQUIRE(d.relation(kComputer, kHuman).peace == sim::Treaty::Signed);
        d.relation(kComputer, kHuman).damage = 400;
        g.world.player(kComputer)->money = 30'000;
        run(s, 31'000);
        // Unarmed itself it takes the human's merchant ships for unarmed and declares war; armed, it
        // takes them for armed as well, is the weaker and pays the pirates.
        CHECK((d.relation(kComputer, kHuman).peace == sim::Treaty::None) == !armed);
        CHECK(remembers(g.world, kPirates, sim::DiplomacyEventType::BribedBy, kComputer) == armed);
    }
}

TEST_CASE("ai: an improved computer arms a warship at its Kontor with all the cannons it has, the original's one") {
    for (const auto& [classic, tower] : {std::pair{false, false}, std::pair{true, false}, std::pair{false, true}}) {
        Game g;
        if (tower) {
            // A stone tower the city may still build: its 2 t of cannons stay in store.
            g.buildings = make_buildings(
                "  @Nummer: 13\n  Id: 20305\n  Kind: 4\n  Gfx: 30\n  Size: 1, 1\n"
                "  Objekt: HAUS_BAUKOST\n    Kanon: 2\n    Money: 100\n  EndObj\n");
        }
        const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
        auto figures = assets::FigureTable::from_cod(assets::cod::parse(
            "Objekt: FIGUR\n"
            "  Nummer: 21\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 4\n  Maxkanon: 6\n  Speed: 500\n"
            "  Drehtime: 0.13\n  Maxenergy: 50\n  Hitpoint: 2.0\n  Preis: 1000\n  Rohstoff: 23\n  Rohmenge: 25\n"
            "  Nummer: 25\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 3\n  Maxkanon: 8\n  Speed: 550\n"
            "  Drehtime: 0.13\n  Maxenergy: 65\n  Hitpoint: 2.0\n  Preis: 1500\n  Rohstoff: 23\n  Rohmenge: 32\n"
            "EndObj\n",
            types));
        REQUIRE(figures.ok());
        g.figures = std::move(figures).value();
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s, 30'000);
        sim::City* home = nullptr;
        for (const sim::City& c : g.world.cities()) {
            if (c.owner == kComputer) {
                home = g.world.city(c.island, c.index);
            }
        }
        REQUIRE(home != nullptr);
        // An unarmed warship at the Kontor, and 10 t of cannons in store.
        const sim::WorldIsland& isl = g.world.islands()[home->island];
        sim::Ship warship = sim::make_ship("Ship", isl.x + 48, isl.y + *home->warehouse_y,
                                           assets::figure::ship_figure(assets::figure::kFirstWarship), kComputer, 2);
        warship.cargo.resize(3);
        g.world.add_ship(warship);
        const std::uint32_t id = g.world.ships().back().id;
        const sim::Ship& ship = g.world.ships().back();
        REQUIRE(sim::building_in_reach(g.world, g.buildings, home->island, *home->warehouse_x, *home->warehouse_y,
                                       ship.x, ship.y));
        const std::uint8_t cannons = g.buildings.materials().cannons;
        home->ensure_ware(cannons);
        home->goods[cannons] = 10 * 32;
        // The computer looks at its ships every 10 s.
        run(s, 11'000);
        const sim::Ship* armed = g.world.ship(id);
        REQUIRE(armed != nullptr);
        if (tower) {
            CHECK(armed->cannons == 7);  // down to the tower's 2 t and the ton the original keeps
            CHECK(home->stock(cannons) == 3 * 32);
        } else if (!classic) {
            CHECK(armed->cannons == 8);  // the type's most, from 10 t
            CHECK(home->stock(cannons) == 2 * 32);
        } else {
            CHECK(armed->cannons <= 1);
        }
    }
}

TEST_CASE("ai: a rich computer buys peace from the pirates, a poor one does not") {
    for (const std::int32_t money : {9'000, 100'000}) {
        Game g;
        add_pirates(g);
        constexpr sim::PlayerId kPirates = 4;
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s);
        g.world.player(kComputer)->money = money;
        run(s, 7'000);  // the 6-second recruiting phase
        const bool bought = remembers(g.world, kPirates, sim::DiplomacyEventType::PeaceBought, kComputer);
        CHECK(bought == (money > 10'000));
        CHECK((g.world.players()[kComputer].money < money) == bought);
    }
}

TEST_CASE("ai: an improved computer pays the pirates once, not at peace; the original's pays every time") {
    const auto paid = [](bool classic, bool peace) {
        Game g;
        add_pirates(g);
        constexpr sim::PlayerId kPirates = 4;
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s);
        std::uint32_t times = 0;
        for (std::uint32_t k = 0; k < 5; ++k) {
            sim::Relation& r = g.world.diplomacy().relation(kPirates, kComputer);
            r.damage = peace ? 0 : 1'000;  // angry again
            r.tribute = peace ? 500 : 0;   // a mood of about 30: they keep the peace, and it has a price
            r.peace = peace ? sim::Treaty::Signed : sim::Treaty::None;
            g.world.player(kComputer)->money = 100'000;
            // A payment is above 1,000 gold; nothing else costs that much here.
            times += run_until(s, 6'500, [&] { return g.world.player(kComputer)->money < 99'000; }) ? 1U : 0U;
        }
        return times;
    };
    CHECK(paid(false, false) == 1);
    CHECK(paid(true, false) > 1);
    CHECK(paid(false, true) == 0);
    CHECK(paid(true, true) > 0);
}

namespace {

struct FreightGame : Game {
    std::uint16_t west;
    std::uint16_t south;
    sim::ai::AiPlayer p;

    FreightGame(unsigned home, unsigned colony, bool ship = true) : Game(ship) {
        buildings = make_buildings({}, "    Maxlager: 100\n",
                                   "Nahrung: 1.3\nObjekt: BGRUPPE\n  Nummer: 0\n  Maxwohn: 2\nEndObj\n");
        REQUIRE(buildings.resident_classes().size() == 1);
        west = add_coast_island(1, 30, 26, 26);
        south = add_coast_island(1, 60, 26, 26);
        food_port(1, 45, 0);
        food_port(west, 21, home);
        food_port(south, 21, colony);
        p.player = kComputer;
        p.home_valid = p.has_city = true;
        p.home_island = p.island = west;
        p.home_city = p.city = 0;
        p.budget = 10;
    }

    sim::Rules merchant_rules(bool large) {
        auto rules = sim::Rules::open1602();
        rules.large_ship_holds = large;
        // Mirror the merchant balance table in this data-free fixture.
        auto& type = figures.get(kShipFigure)->ship;
        type.cargo_slots = large ? 8 : 6;
        type.load_slowdown = large ? 0 : 100;
        for (auto& ship : world.ships()) {
            ship.cargo.resize(type.cargo_slots);
            ship.health = type.max_health;
        }
        return rules;
    }

    void sail(sim::Fleet& fleet, const sim::Ship& ship) {
        constexpr auto step = sim::Simulation::kTickMs;
        while (ship.route.active && world.time_ms() < 300000) {
            world.set_time_ms(world.time_ms() + step);
            fleet.tick(step);
        }
        REQUIRE(!ship.route.active);
    }
};

}  // namespace

TEST_CASE("ai: an Industrialist budgets both foreign pickups above its trade reserve") {
    using namespace sim::ai;
    const auto planned = [](std::uint8_t character, int extra, bool own = false) {
        FreightGame g(100, 0);
        g.p.strategy.character = character;
        g.world.player(kComputer)->money = static_cast<int>(sim::kComputerTradeReserve) + extra;
        auto& from = *g.world.city(1, 0);
        if (!own) {
            from.owner = kHuman;
            g.world.island(1).discover(kComputer);
            g.world.diplomacy().relation(kComputer, kHuman).trade = sim::Treaty::Signed;
        }
        for (const auto w : {g.buildings.materials().tools, g.buildings.materials().bricks}) {
            from.ensure_ware(w);
            from.goods[w] = 60 * kTon;
            from.trade.resize(std::max(from.trade.size(), std::size_t{w} + 1));
            from.trade[w].sell = true;
            from.trade[w].sell_price = 10;
        }
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        State state;
        Engine engine(s, state);
        auto& ship = g.world.ships().front();
        g.world.city(g.west, 0)->capacity = 100 * kTon;
        std::uint32_t tons = 0;
        if (engine.home_supply_route(g.p, ship, *g.world.city(g.west, 0))) {
            for (const auto& stop : ship.route.stops) {
                for (const auto& entry : stop.entries) {
                    if (!entry.unload) {
                        tons += entry.amount / kTon;
                    }
                }
            }
        }
        return tons;
    };
    CHECK(planned(character::kIndustrialist, 0) == 0);
    CHECK(planned(character::kIndustrialist, 159) == 15);
    CHECK(planned(character::kIndustrialist, 310) == 31);
    CHECK(planned(character::kIndustrialist, 0, true) > 0);
    CHECK(planned(character::kSettler, 0) > 0);
}

TEST_CASE("ai: the Industrialist's idle ship takes its surplus to a Kontor that asks for it") {
    using namespace sim::ai;
    struct Sale {
        std::uint32_t stock = 40;  // t in store at home, 15 t of them kept
        std::uint16_t pays = 50;   // the partner's price; the home Kontor asks 40
        bool treaty = true;
        bool known = true;
    };
    const auto sold = [](const Sale& sale) {
        FreightGame g(100, 0);
        const auto rules = sim::Rules::open1602();
        const auto tools = g.buildings.materials().tools;
        g.p.strategy.character = character::kIndustrialist;
        auto& home = *g.world.city(g.west, 0);
        auto& partner = *g.world.city(1, 0);
        partner.owner = kHuman;
        if (sale.known) {
            g.world.island(1).discover(kComputer);
        }
        if (sale.treaty) {
            g.world.diplomacy().relation(kComputer, kHuman).trade = sim::Treaty::Signed;
        }
        g.world.player(kHuman)->money = 10000;
        for (sim::City* c : {&home, &partner}) {
            c->ensure_ware(tools);
            c->trade.resize(std::max(c->trade.size(), std::size_t{tools} + 1));
        }
        home.goods[tools] = sale.stock * kTon;
        home.trade[tools].sell = true;
        home.trade[tools].sell_price = 40;
        home.trade[tools].keep = 15 * kTon;
        partner.trade[tools].buy = true;
        partner.trade[tools].buy_price = sale.pays;
        partner.trade[tools].limit = 20 * kTon;
        for (auto& hold : g.world.ships().front().cargo) {
            hold = {};  // the goods it came to found with
        }
        const auto gold = g.world.player(kComputer)->money;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::Fleet fleet(g.world, g.buildings, g.figures, rules);
        State state;
        Engine engine(s, state);
        home.capacity = partner.capacity = 100 * kTon;  // the simulation sets them by the Kontors
        if (!engine.selling_trip(g.p, home)) {
            return std::pair{0U, 0};
        }
        CHECK(!engine.selling_trip(g.p, home));  // its only ship is under way
        g.sail(fleet, g.world.ships().front());
        CHECK(home.stock(tools) == (sale.stock - partner.stock(tools) / kTon) * kTon);
        return std::pair{partner.stock(tools) / kTon, g.world.player(kComputer)->money - gold};
    };
    CHECK((sold({}) == std::pair{20U, 1000}));            // up to what the Kontor asks for
    CHECK((sold({.stock = 27}) == std::pair{12U, 600}));  // what the home city keeps stays
    CHECK(sold({.stock = 20}).first == 0);                // too little for a run
    CHECK(sold({.pays = 39}).first == 0);                 // the free trader at home pays more
    CHECK(sold({.treaty = false}).first == 0);
    CHECK(sold({.known = false}).first == 0);
}

TEST_CASE("ai: freight benchmark compares a second pickup with combining at the first port") {
    using namespace sim::ai;
    unsigned combined = 0;
    for (const bool detour : {false, true}) {
        FreightGame g(100, 0);
        const auto rules = sim::Rules::open1602();
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::Fleet fleet(g.world, g.buildings, g.figures, rules);
        State state;
        Engine engine(s, state);
        auto& home = *g.world.city(g.west, 0);
        home.capacity = 100 * kTon;
        auto& ship = g.world.ships().front();
        const auto tools = g.buildings.materials().tools;
        const auto bricks = g.buildings.materials().bricks;
        auto& first = *g.world.city(1, 0);
        auto& second = *g.world.city(detour ? g.south : 1, 0);
        first.ensure_ware(tools);
        second.ensure_ware(bricks);
        first.goods[tools] = second.goods[bricks] = 48 * kTon;
        REQUIRE(engine.home_supply_route(g.p, ship, home));
        CHECK(ship.route.stops[detour ? 2 : 1].target == sim::Target::city_of(g.west, 0));
        g.sail(fleet, ship);
        CHECK(home.stock(tools) == 20 * kTon);
        CHECK(home.stock(bricks) == 20 * kTon);
        const auto elapsed = unsigned(g.world.time_ms());
        if (detour) {
            CHECK(elapsed > combined);
        } else {
            combined = elapsed;
        }
        std::printf("second pickup detour=%d elapsed_ms=%u\n", detour, elapsed);
    }
}

TEST_CASE("ai: freight benchmark replaces a lost ship without displacing an active delivery") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    FreightGame g(100, 0);
    g.add_ship(kComputer, 29, 72);
    const auto rules = sim::Rules::open1602();
    sim::Simulation s(g.world, g.buildings, g.figures, rules);
    sim::Fleet fleet(g.world, g.buildings, g.figures, rules);
    State state;
    Engine engine(s, state);
    auto& home = *g.world.city(g.west, 0);
    home.capacity = 100 * kTon;
    auto& supplier = *g.world.city(1, 0);
    supplier.goods[food] = 29 * kTon;
    auto& lost = g.world.ships().front();
    auto& spare = g.world.ships().back();
    REQUIRE(engine.home_supply_route(g.p, lost, home));
    const auto order = lost.route;
    CHECK(!engine.home_supply_route(g.p, spare, home));
    CHECK(lost.route.stops == order.stops);
    lost.sinking = true;
    REQUIRE(engine.home_supply_route(g.p, spare, home));
    constexpr auto step = sim::Simulation::kTickMs;
    for (unsigned ms = 0; ms < 300000 && !home.stock(food); ms += step) {
        g.world.set_time_ms(ms + step);
        fleet.tick(step);
    }
    CHECK(home.stock(food) == 24 * kTon);
    CHECK(supplier.stock(food) == 5 * kTon);
}

TEST_CASE("ai: a second ware loaded near the first port is bought only when the city lacks it") {
    using namespace sim::ai;
    // Bricks at the eastern port, the southern one (nearer home) or both; tools at the eastern one.
    // Returns whether a run was planned and whether it loads bricks.
    const auto plan = [&](bool east, bool south, bool tools, std::uint32_t stock) {
        FreightGame g(100, 0, false);
        g.add_ship(kComputer, 29, 72);
        const auto rules = sim::Rules::open1602();
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        State state;
        Engine engine(s, state);
        const auto bricks = g.buildings.materials().bricks;
        auto& home = *g.world.city(g.west, 0);
        home.capacity = 100 * kTon;
        home.ensure_ware(bricks);
        home.goods[bricks] = stock;
        for (const auto& [island, offer] : {std::pair{std::uint16_t{1}, east}, std::pair{g.south, south}}) {
            g.world.city(island, 0)->ensure_ware(bricks);
            g.world.city(island, 0)->goods[bricks] = offer ? 48 * kTon : 0;
        }
        if (tools) {
            const auto ware = g.buildings.materials().tools;
            g.world.city(1, 0)->ensure_ware(ware);
            g.world.city(1, 0)->goods[ware] = 48 * kTon;
        }
        auto& ship = g.world.ships().front();
        const bool planned = engine.home_supply_route(g.p, ship, home);
        bool loads = false;
        for (const auto& stop : ship.route.stops) {
            for (const auto& entry : stop.entries) {
                loads = loads || (planned && entry.ware == bricks && !entry.unload);
            }
        }
        return std::pair{planned, loads};
    };
    // The least stock at which the city sends no ship for bricks from there alone.
    const auto enough = [&](bool east) {
        std::uint32_t lo = 0;
        std::uint32_t hi = 100 * kTon;
        while (lo < hi) {
            const auto mid = (lo + hi) / 2;
            if (plan(east, !east, false, mid).first) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        return lo;
    };
    const auto south = enough(false);
    REQUIRE(south < enough(true));
    // The ship loads tools in the east, where bricks are also on offer: the city has enough of them.
    const auto [planned, loads] = plan(true, true, true, south);
    CHECK(planned);
    CHECK(!loads);
    // Short of bricks, the run still takes them as a second ware.
    CHECK(plan(true, true, true, 0).second);
}

TEST_CASE("ai: freight benchmark keeps urgent food direct and shares spare holds") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    for (const bool same_port : {false, true}) {
        for (const int occupied : {0, 3}) {
            FreightGame g(800, 0);
            const auto rules = sim::Rules::open1602();
            sim::Simulation s(g.world, g.buildings, g.figures, rules);
            sim::Fleet fleet(g.world, g.buildings, g.figures, rules);
            State state;
            Engine engine(s, state);
            auto& p = g.p;
            auto& ship = g.world.ships().front();
            for (std::size_t i = 0; i < static_cast<std::size_t>(occupied); ++i) {
                ship.cargo[i] = {assets::ware::kWood, 50 * kTon};
            }
            auto& home = *g.world.city(g.west, 0);
            home.capacity = 200 * kTon;
            auto& supplier = *g.world.city(1, 0);
            supplier.goods[food] = 85 * kTon;
            const auto tools = g.buildings.materials().tools;
            auto& store = *g.world.city(same_port ? 1 : g.south, 0);
            store.ensure_ware(tools);
            store.goods[tools] = 48 * kTon;
            REQUIRE(engine.home_supply_route(p, ship, home));
            const auto amount = occupied ? 50U : 80U;
            CHECK(ship.route.stops[0].entries[1].amount == amount * kTon);
            CHECK(ship.route.stops[1].target == sim::Target::city_of(g.west, 0));
            g.sail(fleet, ship);
            CHECK(home.stock(food) == amount * kTon);
            CHECK(ship.load(food) == 0);
            CHECK(home.stock(tools) == (same_port && !occupied ? 20U : 0U) * kTon);
            CHECK(ship.load(assets::ware::kWood) == unsigned(occupied) * 50 * kTon);
            std::printf("direct same_port=%d occupied=%d food=%u tools=%u ms=%u\n", same_port, occupied,
                        home.stock(food) / kTon, home.stock(tools) / kTon, unsigned(g.world.time_ms()));
        }
    }
}

TEST_CASE("ai: a run leaves a city where people live what they use in ten minutes") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    // What the donor holds once the run has loaded, planned at 85 t, of which 15 t are left by then.
    const auto left = [](unsigned people, std::uint32_t* keep) {
        FreightGame g(800, 0);
        const auto rules = sim::Rules::open1602();
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::Fleet fleet(g.world, g.buildings, g.figures, rules);
        State state;
        Engine engine(s, state);
        g.world.city(g.west, 0)->capacity = 200 * kTon;
        auto& donor = *g.world.city(1, 0);
        donor.inhabitants[0] = people;
        donor.goods[food] = 85 * kTon;
        donor.set_route_keep(assets::ware::kWood, 50 * kTon);  // of the person who had the seat before
        auto& ship = g.world.ships().front();
        REQUIRE(engine.home_supply_route(g.p, ship, *g.world.city(g.west, 0)));
        engine.limit_loads(g.p, donor);
        CHECK(donor.route_keep_of(assets::ware::kWood) == 0);
        *keep = donor.route_keep_of(food);
        donor.goods[food] = 15 * kTon;
        g.sail(fleet, ship);
        return donor.goods[food];
    };
    std::uint32_t keep = 0;
    const auto loaded = left(100, &keep);
    CHECK((loaded >= keep && loaded < keep + kTon));  // whole tons are loaded
    CHECK((keep > kTon && keep < 15 * kTon));
    CHECK(left(0, &keep) == 0);  // nobody lives there: all of it
    CHECK(keep == 0);
}

TEST_CASE("ai: a city out of tools gets a small run from donors just over their reserve") {
    using namespace sim::ai;
    // Both donors hold `stock` of `ware` against a 20 t floor; the home city has none. Returns the
    // tonnes a first run loads (0 for no run) and, sailed, what arrives.
    const auto run = [&](std::uint8_t ware, std::uint32_t stock, bool drawn) {
        FreightGame g(100, 0);
        g.add_ship(kComputer, 29, 72);
        const auto rules = sim::Rules::open1602();
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::Fleet fleet(g.world, g.buildings, g.figures, rules);
        State state;
        Engine engine(s, state);
        auto& home = *g.world.city(g.west, 0);
        home.capacity = 100 * kTon;
        for (const auto island : {std::uint16_t{1}, g.south}) {
            auto& donor = *g.world.city(island, 0);
            donor.ensure_ware(ware);
            // A donor that drew its stock down 10 t over the last ten minutes.
            for (std::uint32_t minute = 0; drawn && minute <= 10; ++minute) {
                std::vector<std::uint32_t> closed(ware + 1U, 0);
                closed[ware] = stock + (10 - minute) * kTon;
                donor.ledger.close_minute(closed);
            }
            donor.goods[ware] = stock;
        }
        auto& ship = g.world.ships().front();
        if (!engine.home_supply_route(g.p, ship, home)) {
            return std::pair{0U, 0U};
        }
        const auto loads = ship.route.stops[0].entries[1].amount / kTon;
        // A second ship finds the first run already bringing tools.
        CHECK(!engine.home_supply_route(g.p, g.world.ships().back(), home));
        g.sail(fleet, ship);
        return std::pair{loads, home.stock(ware) / kTon};
    };
    const auto materials = make_buildings().materials();
    const auto tools = materials.tools;
    const auto bricks = materials.bricks;
    CHECK((run(tools, 23 * kTon, false) == std::pair{3U, 3U}));
    CHECK((run(tools, 22 * kTon, false) == std::pair{0U, 0U}));   // 2 t spare: below kEmergencyRun
    CHECK((run(bricks, 23 * kTon, false) == std::pair{0U, 0U}));  // other goods keep the full run
    CHECK((run(tools, 23 * kTon, true) == std::pair{0U, 0U}));    // a donor drawing its tools down
    CHECK((run(tools, 48 * kTon, true) == std::pair{20U, 20U}));  // still gives a full run
}

TEST_CASE("ai: Industrialist prioritises scarce tools for a capital ascent after urgent food") {
    using namespace sim::ai;
    FreightGame g(100, 100);
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 20621\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 1\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Werkzeug: 2\n  EndObj\n",
        "    Maxlager: 100\n", "Nahrung: 1.3\n");
    upgrade_classes(g.buildings, 2);
    sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
    State state;
    Engine engine(s, state);
    auto& home = *g.world.city(g.west, 0);
    auto& capital = *g.world.city(g.south, 0);
    auto& donor = *g.world.city(1, 0);
    const auto tools = g.buildings.materials().tools;
    const auto food = g.buildings.food_ware();
    auto& plan = g.p.plans.emplace_back();
    plan.island = capital.island;
    auto h = ready_house(0);
    h.island = capital.island;
    g.world.add_house(h);
    for (auto* c : {&home, &capital, &donor}) {
        c->capacity = 100 * kTon;
        c->ensure_ware(tools);
        c->goods[food] = 80 * kTon;
    }
    donor.goods[tools] = 26 * kTon;
    g.p.strategy.character = character::kSettler;
    CHECK(engine.supply_destination(g.p, home) == &home);
    g.p.strategy.character = character::kIndustrialist;
    CHECK(engine.supply_destination(g.p, home) == &capital);
    capital.goods[tools] = 2 * kTon;
    CHECK(engine.supply_destination(g.p, home) == &home);
    capital.goods[tools] = 0;
    home.goods[food] = 0;
    CHECK(engine.supply_destination(g.p, home) == &home);
}

TEST_CASE("ai: a ship that fetches a colony's goods brings it building materials on the way out") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    struct Trip {
        std::uint32_t bricks = 0;  // in the colony once the ship is back, t
        std::uint32_t left = 0;    // in the home city
        std::uint32_t food = 0;    // brought home
    };
    const auto trip = [](unsigned people, std::uint32_t held, std::uint32_t spare, bool at_home) {
        FreightGame g(800, people);
        const auto rules = sim::Rules::open1602();
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::Fleet fleet(g.world, g.buildings, g.figures, rules);
        State state;
        Engine engine(s, state);
        const auto& m = g.buildings.materials();
        auto& home = *g.world.city(g.west, 0);
        auto& colony = *g.world.city(g.south, 0);
        for (auto* c : {&home, &colony}) {
            c->capacity = 200 * kTon;
            for (const auto w : {m.tools, m.bricks, m.wood}) {
                c->ensure_ware(w);
                c->goods[w] = 30 * kTon;
            }
        }
        home.goods[m.bricks] = spare * kTon;
        colony.goods[m.bricks] = held * kTon;
        colony.goods[food] = 185 * kTon;
        auto& ship = g.world.ships().front();
        if (at_home) {
            engine.send_to_city_for(g.p, ship, home);
            for (int i = 0; i < 20'000 && !engine.ship_at_city_for(ship, home); ++i) {
                g.world.set_time_ms(g.world.time_ms() + sim::Simulation::kTickMs);
                fleet.tick(sim::Simulation::kTickMs);
            }
            REQUIRE(engine.ship_at_city_for(ship, home));
        }
        REQUIRE(engine.home_supply_route(g.p, ship, home));
        for (int i = 0; i < 40'000 && ship.route.active; ++i) {
            g.world.set_time_ms(g.world.time_ms() + sim::Simulation::kTickMs);
            fleet.tick(sim::Simulation::kTickMs);
        }
        REQUIRE(!ship.route.active);
        return Trip{colony.stock(m.bricks) / kTon, home.stock(m.bricks) / kTon, home.stock(food) / kTon};
    };
    const Trip out = trip(0, 1, 60, true);
    CHECK(out.bricks == 21);
    CHECK(out.left == 40);
    CHECK(out.food != 0);
    CHECK(trip(0, 15, 60, true).bricks == 15);  // it has enough
    CHECK(trip(0, 1, 37, true).left == 37);     // the home city keeps its reserve
    CHECK(trip(0, 1, 60, false).bricks == 1);   // no way back home first
}

TEST_CASE("ai: a colony without a farm gets the bricks for its first one") {
    using namespace sim::ai;
    FreightGame g(800, 0);
    sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
    State state;
    Engine engine(s, state);
    const auto& m = g.buildings.materials();
    auto& home = *g.world.city(g.west, 0);
    auto& colony = *g.world.city(g.south, 0);
    for (auto* c : {&home, &colony, g.world.city(1, 0)}) {
        c->capacity = 200 * kTon;
        for (const auto w : {m.tools, m.bricks, m.wood}) {
            c->ensure_ware(w);
            c->goods[w] = 20 * kTon;
        }
    }
    home.goods[g.buildings.food_ware()] = 190 * kTon;
    home.goods[m.bricks] = 29 * kTon;  // less than a usual run's reserve
    colony.goods[m.bricks] = 7 * kTon;
    auto& plan = g.p.plans.emplace_back();
    plan.island = g.south;
    plan.city = 0;
    plan.stage = stage::kColony;
    CHECK(engine.supply_destination(g.p, home) == &colony);
    plan.slots[kSlotTobacco].count = 1;  // ships that fetch its goods bring the rest
    CHECK(engine.supply_destination(g.p, home) == &home);
    plan.slots[kSlotTobacco].count = 0;
    colony.goods[m.bricks] = 8 * kTon;  // enough for the farm
    CHECK(engine.supply_destination(g.p, home) == &home);
    colony.goods[m.bricks] = 0;
    home.goods[m.bricks] = 27 * kTon;  // the home city keeps 20 t
    CHECK(engine.supply_destination(g.p, home) == &home);
    home.goods[m.bricks] = 80 * kTon;
    REQUIRE(engine.supply_destination(g.p, home) == &colony);
    auto& ship = g.world.ships().front();
    REQUIRE(engine.home_supply_route(g.p, ship, colony));
    CHECK(ship.route.stops[0].target == sim::Target::city_of(g.west, 0));
    CHECK(ship.route.stops[0].entries[1].ware == m.bricks);
    CHECK(ship.route.stops[0].entries[1].amount == 20 * kTon);
    CHECK(engine.supply_destination(g.p, home) == &home);  // under way: no second one
}

TEST_CASE("ai: normal and emergency exports respect a donor's upgrade even before its survey") {
    using namespace sim::ai;
    FreightGame g(100, 0);
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 20621\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 1\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Werkzeug: 39\n  EndObj\n",
        "    Maxlager: 100\n", "Nahrung: 1.3\n");
    upgrade_classes(g.buildings, 2);
    sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
    State state;
    Engine engine(s, state);
    auto& home = *g.world.city(g.west, 0);
    auto& donor = *g.world.city(1, 0);
    home.capacity = donor.capacity = 100 * kTon;
    const auto tools = g.buildings.materials().tools;
    donor.ensure_ware(tools);
    donor.goods[tools] = 40 * kTon;
    donor.inhabitants = {4};
    auto h = ready_house(0);
    h.island = donor.island;
    g.world.add_house(h);
    CHECK(engine.supply_need(g.p, home, tools) != 0);
    donor.material_lock = true;
    CHECK(engine.supply_need(g.p, home, tools) == 0);
}

TEST_CASE("ai: a small tool run leaves a mature donor its own tool floor") {
    using namespace sim::ai;
    FreightGame g(100, 0);
    sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
    State state;
    Engine engine(s, state);
    auto& home = *g.world.city(g.west, 0);
    auto& donor = *g.world.city(1, 0);
    home.capacity = donor.capacity = 100 * kTon;
    const auto tools = g.buildings.materials().tools;
    donor.ensure_ware(tools);
    donor.goods[tools] = 26 * kTon;
    donor.inhabitants = {2};
    auto& plan = g.p.plans.emplace_back();
    plan.island = donor.island;
    plan.city = donor.index;
    plan.slots[kSlotHouses].count = kDistrictHouses;
    auto& ship = g.world.ships().front();
    CHECK(!engine.home_supply_route(g.p, ship, home));
    plan.slots[kSlotHouses].count = 0;
    REQUIRE(engine.home_supply_route(g.p, ship, home));
    CHECK(ship.route.stops[0].entries[1].amount == 6 * kTon);
}

TEST_CASE("ai: a small tool run books its cargo and leaves urgent food first") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    {
        // Home and colony both out of tools; the donor spares 6 t beyond its 20 t floor.
        FreightGame g(100, 100);
        g.add_ship(kComputer, 29, 72);
        const auto rules = sim::Rules::open1602();
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        State state;
        Engine engine(s, state);
        const auto tools = g.buildings.materials().tools;
        auto& home = *g.world.city(g.west, 0);
        auto& colony = *g.world.city(g.south, 0);
        home.capacity = colony.capacity = 100 * kTon;
        auto& donor = *g.world.city(1, 0);
        donor.ensure_ware(tools);
        donor.goods[tools] = 26 * kTon;
        auto& first = g.world.ships().front();
        auto& other = g.world.ships().back();
        REQUIRE(engine.home_supply_route(g.p, first, colony));
        CHECK(first.route.stops[0].entries[1].amount == 6 * kTon);
        CHECK(engine.supply_need(g.p, home, tools) != 0);
        CHECK(!engine.home_supply_route(g.p, other, home));
        // Cancelling the colony's run frees the 6 t for home.
        first.route.active = false;
        CHECK(engine.supply_need(g.p, home, tools) == 0);
        REQUIRE(engine.home_supply_route(g.p, other, home));
        CHECK(other.route.stops[0].entries[1].amount == 6 * kTon);
    }
    for (const bool same_port : {false, true}) {
        // Home is hungry and out of tools: the food comes first, the tools only from the same port.
        FreightGame g(800, 0);
        const auto rules = sim::Rules::open1602();
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        State state;
        Engine engine(s, state);
        const auto tools = g.buildings.materials().tools;
        auto& home = *g.world.city(g.west, 0);
        home.capacity = 200 * kTon;
        g.world.city(1, 0)->goods[food] = 85 * kTon;
        auto& store = *g.world.city(same_port ? 1 : g.south, 0);
        store.ensure_ware(tools);
        store.goods[tools] = 23 * kTon;
        auto& ship = g.world.ships().front();
        REQUIRE(engine.home_supply_route(g.p, ship, home));
        const auto& load = ship.route.stops[0];
        CHECK(load.target == sim::Target::city_of(1, 0));
        CHECK(load.entries[1].ware == food);
        CHECK(load.entries[1].amount == 80 * kTon);
        CHECK(load.entries[2].ware == (same_port ? tools : 0));
        CHECK(load.entries[2].amount == (same_port ? 3U : 0U) * kTon);
        CHECK(ship.route.stops[1].target == sim::Target::city_of(g.west, 0));
    }
}

TEST_CASE("ai: freight benchmark compares direct service with a staffed relay") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    for (const bool large : {false, true}) {
        unsigned direct = 0;
        for (const bool relay : {false, true}) {
            FreightGame g(100, 100);
            if (relay) {
                g.add_ship(kComputer, 28, 40);
            }
            const auto rules = g.merchant_rules(large);
            sim::Fleet fleet(g.world, g.buildings, g.figures, rules);
            auto& source = *g.world.city(1, 0);
            auto& hub = *g.world.city(g.west, 0);
            auto& end = *g.world.city(g.south, 0);
            hub.capacity = end.capacity = source.capacity = 100 * kTon;
            source.goods[food] = 29 * kTon;
            hub.goods[food] = 8 * kTon;
            const auto dispatch = [&](sim::Ship& ship, const sim::City& from, const sim::City& to) {
                auto& route = ship.route;
                route.one_way = true;
                route.stops[0].target = sim::Target::city_of(from.island, 0);
                route.stops[0].entries[0] = {food, false, 24 * kTon};
                route.stops[1].target = sim::Target::city_of(to.island, 0);
                route.stops[1].entries[0] = {food, true, 24 * kTon};
                sim::RouteEdit start;
                start.player = kComputer;
                start.ship = ship.id;
                start.op = sim::RouteEdit::Op::Start;
                REQUIRE(fleet.edit_route(start));
            };
            dispatch(g.world.ships().front(), source, relay ? hub : end);
            constexpr auto step = sim::Simulation::kTickMs;
            unsigned transfer = 0;
            while (!end.stock(food) && g.world.time_ms() < 300000) {
                if (g.world.time_ms() % sim::kCityTickMs == 0) {
                    sim::consume(hub, g.buildings, nullptr);
                    // A second ship may collect only after unloading and covering the hub's reserve.
                    if (relay && !transfer && hub.stock(food) >= 29 * kTon) {
                        transfer = unsigned(g.world.time_ms());
                        dispatch(g.world.ships().back(), hub, end);
                    }
                }
                g.world.set_time_ms(g.world.time_ms() + step);
                fleet.tick(step);
            }
            CHECK(source.stock(food) == 5 * kTon);
            CHECK(end.stock(food) == 24 * kTon);
            CHECK(hub.stock(food) < 8 * kTon);
            CHECK(hub.stock(food) >= 5 * kTon);
            const auto elapsed = unsigned(g.world.time_ms());
            if (!relay) {
                direct = elapsed;
            } else {
                CHECK(transfer > 0);
                CHECK(elapsed > direct);
            }
            std::printf("relay=%d holds=%u transfer_ms=%u elapsed_ms=%u\n", relay,
                        unsigned(g.world.ships().front().cargo.size()), transfer, elapsed);
        }
    }
}

TEST_CASE("ai: freight benchmark chooses the quickest pickup for the assigned ship") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    for (const bool first : {false, true}) {
        for (const bool loaded : {false, true}) {
            FreightGame g(100, 0, false);
            g.add_ship(kComputer, first ? 86 : 29, first ? 45 : 72);
            g.add_ship(kComputer, first ? 29 : 86, first ? 72 : 45);
            auto& ship = g.world.ships()[first ? 0 : 1];
            ship.health = g.figures.get(kShipFigure)->ship.max_health / 2;
            if (loaded) {
                ship.cargo[0] = {assets::ware::kWood, 50 * kTon};
                ship.cargo[1] = ship.cargo[0];
            }
            const auto rules = sim::Rules::open1602();
            sim::Simulation s(g.world, g.buildings, g.figures, rules);
            sim::Fleet fleet(g.world, g.buildings, g.figures, rules);
            State state;
            Engine engine(s, state);
            auto& p = g.p;
            auto& home = *g.world.city(g.west, 0);
            home.capacity = 100 * kTon;
            auto& source = *g.world.city(1, 0);
            auto& other = g.world.ships()[first ? 1 : 0];
            other.health = g.figures.get(kShipFigure)->ship.max_health;
            const auto forecast = engine.freight_forecast(p, source, home);
            std::swap(ship.health, other.health);
            std::swap(ship.cargo, other.cargo);
            CHECK(engine.freight_forecast(p, source, home) == forecast);
            std::swap(ship.health, other.health);
            std::swap(ship.cargo, other.cargo);
            source.goods[food] = 29 * kTon;
            g.world.city(g.south, 0)->goods[food] = 29 * kTon;
            REQUIRE(engine.home_supply_route(p, ship, home));
            const auto eta = fleet.freight_seconds(ship, std::span(ship.route.stops).first(2));
            REQUIRE(eta.has_value());
            // The southern port is closer to home. The assigned ship starts beside the eastern one.
            CHECK(ship.route.stops[0].target == sim::Target::city_of(1, 0));
            g.sail(fleet, ship);
            CHECK(home.stock(food) == 24 * kTon);
            CHECK(*eta * 1000 <= g.world.time_ms() + 2000);
            CHECK(g.world.time_ms() <= *eta * 1000 + 2000);
            std::printf("pickup first=%d loaded=%d elapsed_ms=%u\n", first, loaded, unsigned(g.world.time_ms()));
        }
    }
}

TEST_CASE("ai: freight benchmark with competing ports and recurring shortages") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    for (const bool large : {false, true}) {
        for (const auto& [ships, split, late] :
             {std::tuple{1, false, false}, {2, false, false}, {1, true, false}, {2, true, false}, {2, true, true}}) {
            FreightGame g(100, 100);
            auto& supplier = *g.world.city(1, 0);
            auto& home = *g.world.city(g.west, 0);
            auto& colony = *g.world.city(g.south, 0);
            if (ships == 2) {
                g.add_ship(kComputer, 29, 72);
            }
            const auto rules = g.merchant_rules(large);
            sim::Simulation s(g.world, g.buildings, g.figures, rules);
            sim::Fleet fleet(g.world, g.buildings, g.figures, rules);
            State state;
            Engine engine(s, state);
            auto& p = g.p;
            p.cities = 3;
            home.capacity = colony.capacity = supplier.capacity = 100 * kTon;
            supplier.goods[food] = 5 * kTon;
            unsigned short_ticks[2]{}, episodes = 0, deliveries = 0, delivered = 0, longest = 0;
            unsigned last[2]{};
            bool hungry[2]{};
            sim::City* ports[] = {&home, &colony};
            constexpr unsigned duration = 60 * 60 * 1000;
            constexpr auto step = sim::Simulation::kTickMs;
            for (unsigned ms = 0; ms < duration; ms += step) {
                // The second batch arrives while the first ship is still sailing.
                const auto phase = ms % (12 * 60 * 1000);
                if (phase == 0 || (split && phase == 30000)) {
                    supplier.goods[food] += (split ? 12 : 24) * kTon;
                }
                if (ms % sim::kCityTickMs == 0) {
                    for (int i = 0; i < 2; ++i) {
                        auto& city = *ports[i];
                        sim::consume(city, g.buildings, nullptr);
                        const auto& need = city.supply[food];
                        const bool short_now = need.ratio < sim::kFullSupply;
                        short_ticks[i] += short_now;
                        episodes += short_now && !hungry[i];
                        hungry[i] = short_now;
                    }
                    p.budget = 10;
                    // Control: keep only the second ship unavailable until the first unloads.
                    if (late && ms <= 50000) {
                        g.world.ships().back().repairing = ms < 50000;
                    }
                    engine.logistics_for(p);
                }
                const unsigned before[] = {home.stock(food), colony.stock(food)};
                g.world.set_time_ms(ms + step);
                fleet.tick(step);
                if ((ms + step) % 60000 == 0) {
                    for (auto* port : ports) {
                        port->ledger.close_minute(port->goods);
                    }
                }
                for (int i = 0; i < 2; ++i) {
                    if (ports[i]->stock(food) > before[i]) {
                        delivered += ports[i]->stock(food) - before[i];
                        ++deliveries;
                        longest = std::max(longest, ms + step - last[i]);
                        last[i] = ms + step;
                    }
                }
            }
            longest = std::max(longest, duration - std::min(last[0], last[1]));
            for (int i = 0; i < 2; ++i) {
                const auto totals = ports[i]->ledger.totals(food, 60);
                const auto consumed = totals.of(sim::GoodsFlow::Residents);
                const auto received = totals.of(sim::GoodsFlow::ShippedIn);
                CHECK(received == consumed + ports[i]->stock(food));
                std::printf("port=%d received=%u consumed=%u short=%u unfilled=%u ", i, unsigned(received),
                            unsigned(consumed), short_ticks[i], unsigned(totals.of(sim::GoodsFlow::Demand) - consumed));
            }
            std::printf(
                "freight holds=%u ships=%d split=%d late=%d deliveries=%u units=%u longest_ms=%u short_ticks=%u "
                "episodes=%u\n",
                unsigned(g.world.ships().front().cargo.size()), ships, split, late, deliveries, delivered, longest,
                short_ticks[0] + short_ticks[1], episodes);
            CHECK(last[0] && last[1]);
            CHECK(episodes > 2);
            if (split) {
                const auto home_tons = ships == 2 && !late ? 60U : 72U;
                CHECK(home.ledger.totals(food, 60).of(sim::GoodsFlow::ShippedIn) == home_tons * kTon);
            }
            CHECK(deliveries == (split ? 10U : 5U));
            CHECK(supplier.stock(food) == 5 * kTon);
            CHECK(delivered == 120 * kTon);
        }
    }
}

TEST_CASE("ai: food shortage with booked surplus or loaded ships due") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    for (const bool revised : {false, true}) {
        Game g;
        const std::string amount = revised ? "2" : "1";
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 21503\n  Kind: 14\n  Gfx: 100\n  Size: 1, 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 8\n    Rohstoff: 45\n    Rohmenge: 1\n"
            "    Prodmenge: " +
                amount +
                "\n    Interval: 20\n  EndObj\n"
                "  @Nummer: 14\n  Id: 20502\n  Kind: 14\n  Gfx: 101\n  Size: 1, 1\n"
                "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Ware: 9\n    Rohstoff: 8\n"
                "    Rohmenge: 1\n    Prodmenge: 1\n    Interval: 20\n  EndObj\n"
                "  @Nummer: 15\n  Id: 20503\n  Kind: 14\n  Gfx: 102\n  Size: 1, 1\n"
                "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Ware: 14\n    Rohstoff: 9\n"
                "    Rohmenge: 2\n    Prodmenge: " +
                amount + "\n    Interval: 20\n  EndObj\n",
            "    Maxlager: 100\n", "Nahrung: 1.3\n");
        const auto source = g.add_coast_island(1, 30, 26, 26);
        const auto colony = g.add_coast_island(1, 60, 26, 26);
        const auto port = [&](std::uint16_t island, std::uint16_t x) {
            sim::City c;
            c.owner = kComputer;
            c.island = island;
            c.index = 0;
            c.warehouse_x = x;
            c.warehouse_y = 10;
            c.ensure_ware(food);
            g.world.add_city(c);
            REQUIRE(g.world.island(island).map.place(*g.buildings.by_id(kKontor), x, 10, 0, 0, kComputer, 0).ok());
        };
        port(1, 45);
        port(source, 21);
        port(colony, 21);
        auto rules = sim::Rules::open1602();
        rules.revised_bread = revised;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        State state;
        Engine engine(s, state);
        AiPlayer p;
        p.player = kComputer;
        p.home_valid = p.has_city = true;
        p.home_island = p.island = 1;
        p.home_city = p.city = 0;
        p.budget = 10;
        CityPlan& plan = p.plans.emplace_back();
        plan.island = 1;
        plan.city = 0;
        auto& home = *g.world.city(1, 0);
        home.capacity = 100 * kTon;
        home.inhabitants = {100};
        auto& supplier = *g.world.city(source, 0);
        auto& second = *g.world.city(colony, 0);
        second.capacity = 100 * kTon;
        second.inhabitants = {100};
        // Empty food store and no external supply.
        CHECK(!engine.home_supply_route(p, g.world.ships().front(), home));
        // A second settlement's pickup already claims all 20 exportable tons.
        supplier.goods[food] = 25 * kTon;
        auto& other = g.add_ship(kComputer, 29, 72);
        REQUIRE(engine.home_supply_route(p, other, second));
        REQUIRE(other.route.active);
        const auto& pickup = other.route.stops[0];
        REQUIRE(pickup.entries[1].amount == 20 * kTon);
        auto& free_ship = g.world.ships().front();
        CHECK(!engine.home_supply_route(p, free_ship, home));
        CHECK(engine.supply_need(p, home, food) != 0);
        other.route.active = false;
        CHECK(engine.supply_need(p, home, food) == 0);
        other.route.active = true;
        // Another 10 t becomes available. Send only the uncommitted surplus.
        supplier.goods[food] += 10 * kTon;
        CHECK(engine.supply_need(p, home, food) == 0);
        REQUIRE(engine.home_supply_route(p, free_ship, home));
        REQUIRE(free_ship.route.active);
        CHECK(free_ship.route.stops[0].target == pickup.target);
        CHECK(free_ship.route.stops[0].entries[1].ware == food);
        CHECK(free_ship.route.stops[0].entries[1].amount == 10 * kTon);
        CHECK(free_ship.route.stops[1].target == sim::Target::city_of(1, 0));
        CHECK(free_ship.route.stops[1].entries[0].unload);
        // Even with more surplus, this destination already has its run.
        supplier.goods[food] += 20 * kTon;
        CHECK(engine.supply_need(p, home, food) != 0);
        // The pickup failed. An empty ship heading home cannot relieve the shortage.
        free_ship.route.current = 1;
        CHECK(engine.supply_need(p, home, food) == 0);
        free_ship.cargo[0] = {food, kTon};
        CHECK(engine.supply_need(p, home, food) == 0);
        free_ship.cargo[0] = {food, 50 * kTon};
        CHECK(engine.more_food(p, home, plan));  // too late for an empty store
        p.stack.clear();
        home.goods[food] = kTon;
        CHECK(!engine.more_food(p, home, plan));
        free_ship.sinking = true;
        home.goods[food] = 0;
        CHECK(engine.supply_need(p, home, food) == 0);
        CHECK(engine.more_food(p, home, plan));
        // Restore the two orders and sail them without other AI decisions or consumption.
        free_ship.sinking = false;
        free_ship.cargo[0] = {};
        free_ship.route.current = 0;
        supplier.goods[food] = 35 * kTon;
        sim::Fleet fleet(g.world, g.buildings, g.figures, rules);
        for (int tick = 0; tick < 6000 && (free_ship.route.active || other.route.active); ++tick) {
            g.world.set_time_ms(g.world.time_ms() + sim::Simulation::kTickMs);
            fleet.tick(sim::Simulation::kTickMs);
        }
        CHECK(home.stock(food) == 10 * kTon);
        CHECK(second.stock(food) == 20 * kTon);
        CHECK(supplier.stock(food) == 5 * kTon);
    }
}

namespace {

/// A hungry capital in the south, the empty home in the west, food at the eastern port: the least a
/// donor of nobody's food gives is 10 t beyond 5 t for every computer but the Industrialist.
struct ReliefGame : FreightGame {
    explicit ReliefGame(std::uint8_t character, unsigned home = 0, unsigned capital = 800)
        : FreightGame(home, capital) {
        p.strategy.character = character;
        p.cities = 3;
    }

    /// Room for 400 t in every city; the simulation sets the Kontors' own when it starts.
    void enlarge() {
        for (const auto island : {std::uint16_t{1}, west, south}) {
            at(island).capacity = 400 * sim::ai::kTon;
        }
    }

    sim::City& at(std::uint16_t island) { return *world.city(island, 0); }

    /// Armed ships of a player at war off the capital, out of reach of the other ports. One is
    /// weaker than a healthy ship with 6 cannons, two are as strong.
    void enemies_off_capital(unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            add_ship(kHuman, 28, 74 + i).cannons = 6;
            world.ships().back().health = figures.get(kShipFigure)->ship.max_health / 2;
        }
        auto& diplomacy = world.diplomacy();
        for (const auto& [a, b] : {std::pair{kHuman, kComputer}, std::pair{kComputer, kHuman}}) {
            diplomacy.relation(a, b).peace = sim::Treaty::None;
        }
        REQUIRE(diplomacy.hostile(kComputer, kHuman));
    }
};

/// Every city's people drink alcohol, or without `all` only the capital's, two classes above the others'. The
/// Industrialist's Kontors may sell it, and it has a treaty with the human.
void use_alcohol(ReliefGame& g, bool all = true) {
    constexpr auto alcohol = assets::ware::kAlcohol;
    assets::ResidentClass residents;
    residents.max_per_house = 6;
    const auto simple = residents;
    residents.needs.push_back({alcohol, 14});
    if (all) {
        g.buildings.set_resident_classes({residents});
    } else {
        g.buildings.set_resident_classes({simple, simple, residents});
        g.at(g.south).inhabitants = {0, 0, 800};
    }
    g.buildings.by_id(kKontor)->max_wares = 8;
    g.p.max_stage = 50;
    g.p.present[sim::ai::kSlotAlcohol] = true;
    g.world.player(kComputer)->set_unlocked(assets::infra::kLevel2C, true);
    for (const auto island : {std::uint16_t{1}, g.west, g.south}) {
        g.at(island).ensure_ware(alcohol);
    }
    for (const auto& [a, b] : {std::pair{kHuman, kComputer}, std::pair{kComputer, kHuman}}) {
        g.world.diplomacy().relation(a, b).trade = sim::Treaty::Signed;
    }
}

}  // namespace

TEST_CASE("ai: an Industrialist's hungry city gets the last free tons, other characters' wait for a full run") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    // Tonnes the first run loads at the eastern port, 0 for none.
    const auto loads = [&](std::uint8_t who, unsigned people, std::uint32_t stock, std::uint32_t held) {
        ReliefGame g(who);
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        State state;
        Engine engine(s, state);
        auto& donor = g.at(1);
        donor.inhabitants = {people};
        donor.goods[food] = stock * kTon;
        g.at(g.south).goods[food] = held * kTon;
        auto& ship = g.world.ships().front();
        if (!engine.home_supply_route(g.p, ship, g.at(g.south))) {
            return 0U;
        }
        return ship.route.stops[0].entries[1].amount / kTon;
    };
    CHECK(loads(character::kIndustrialist, 0, 9, 0) == 4);
    CHECK(loads(character::kIndustrialist, 0, 7, 0) == 0);    // 2 t beyond the reserve are no run
    CHECK(loads(character::kIndustrialist, 0, 9, 200) == 0);  // the city is well supplied
    for (const auto other : {character::kSettler, character::kTrader, character::kAggressor}) {
        CHECK(loads(other, 0, 9, 0) == 0);
        CHECK(loads(other, 20, 25, 0) == 0);
    }
    // A small town keeps what it eats, not a flat 20 t; a larger one keeps all it has.
    const auto small = loads(character::kIndustrialist, 20, 25, 0);
    CHECK(small >= 15);
    CHECK(small <= 20);
    CHECK(loads(character::kIndustrialist, 400, 25, 0) == 0);
}

TEST_CASE("ai: a run booked before a sale leaves a small town the goods its people need") {
    // Seed 19, minutes 277 and 291: a colony of 50 to 100 people held 42 and 48 t of alcohol, the Industrialist's
    // run booked all but 20 t of it, buyers took 19 and 20 t within the Kontor's limits before the
    // run called, and the run loaded the rest.
    using namespace sim::ai;
    constexpr auto alcohol = assets::ware::kAlcohol;
    struct Case {
        std::uint8_t who = character::kIndustrialist;
        unsigned people = 50;
        std::uint32_t stock = 42;
        bool buyer = true;       // a foreign ship at the donor's port is about to load 19 t
        bool refreshed = false;  // the town looks at its offers again between the booking and the first call
        bool used = true;        // the donor's people drink it, not only the capital's
    };
    struct Result {  // in tons
        std::uint32_t planned = 0;
        std::uint32_t sold = 0;
        std::uint32_t loaded = 0;
        std::uint32_t left = 0;
        bool operator==(const Result&) const = default;
    };
    const auto trip = [&](const Case& test) {
        ReliefGame g(test.who);
        use_alcohol(g, test.used);
        const auto rules = sim::Rules::open1602();
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::Fleet fleet(g.world, g.buildings, g.figures, rules);
        g.enlarge();
        State state;
        Engine engine(s, state);
        auto& donor = g.at(1);
        auto& capital = g.at(g.south);
        donor.inhabitants = {test.people};
        donor.goods[alcohol] = test.stock * kTon;
        SupplyTest::sell_tools(engine, g.p, donor, 0);
        const auto* trade = donor.trade_of(alcohol);
        REQUIRE(trade != nullptr);
        REQUIRE(trade->sell);
        CHECK(trade->keep == 17 * kTon);
        g.add_ship(kHuman, 86, 45);
        auto& ship = g.world.ships().front();
        auto& other = g.world.ships().back();
        ship.x = 40;  // off the capital: it calls after the buyer
        ship.y = 70;
        if (test.buyer) {
            other.route.stops[0].target = sim::Target::city_of(1, 0);
            other.route.stops[0].entries[0] = {alcohol, false, 19 * kTon};
            other.route.active = other.route.one_way = true;
            other.target = other.route.stops[0].target;
        }
        REQUIRE(engine.home_supply_route(g.p, ship, capital));
        if (test.refreshed) {
            SupplyTest::sell_tools(engine, g.p, donor, 0);
        }
        REQUIRE(ship.route.stops[0].target == sim::Target::city_of(1, 0));
        Result r;
        r.planned = ship.route.stops[0].entries[1].amount / kTon;
        g.sail(fleet, ship);
        r.sold = other.load(alcohol) / kTon;
        r.loaded = capital.stock(alcohol) / kTon;
        r.left = donor.stock(alcohol) / kTon;
        CHECK(ship.load(alcohol) == 0);
        CHECK(r.sold + r.loaded + r.left == test.stock);
        return r;
    };
    // The buyer gets at most what lies beyond the booking and the town's own 17 t. At the refresh
    // the 3 t left of that are too few to offer.
    CHECK((trip({}) == Result{22, 3, 22, 17}));
    CHECK((trip({.refreshed = true}) == Result{22, 0, 22, 20}));
    CHECK((trip({.buyer = false}) == Result{22, 0, 22, 20}));
    CHECK((trip({.buyer = false, .refreshed = true}) == Result{22, 0, 22, 20}));
    // Enough for both.
    CHECK((trip({.stock = 120}) == Result{50, 19, 50, 51}));
    CHECK((trip({.stock = 120, .refreshed = true}) == Result{50, 19, 50, 51}));
    // An emergency run leaves 10 t, less than the 17 t: it still loads all it was sent for, nothing is sold beside it.
    CHECK((trip({.stock = 28}) == Result{18, 0, 18, 10}));
    CHECK((trip({.stock = 28, .refreshed = true}) == Result{18, 0, 18, 10}));
    // Nobody lives there: sale and run share the store as before.
    CHECK((trip({.people = 0}) == Result{37, 19, 23, 0}));
    CHECK((trip({.people = 0, .refreshed = true}) == Result{37, 19, 23, 0}));
    // So they do in the other characters' towns.
    CHECK((trip({.who = character::kTrader}) == Result{22, 19, 22, 1}));
    CHECK((trip({.who = character::kTrader, .refreshed = true}) == Result{22, 19, 22, 1}));
    // Seed 19, minute 294: a run left a town 5 t of a good its people did not use yet, and a buyer
    // took 10 t of the load 0.65 s after the booking.
    CHECK((trip({.stock = 27, .used = false}) == Result{22, 0, 22, 5}));
    CHECK((trip({.stock = 27, .refreshed = true, .used = false}) == Result{22, 0, 22, 5}));
    CHECK((trip({.stock = 27, .buyer = false, .used = false}) == Result{22, 0, 22, 5}));
    CHECK((trip({.stock = 120, .used = false}) == Result{50, 19, 50, 51}));
    CHECK((trip({.stock = 120, .refreshed = true, .used = false}) == Result{50, 19, 50, 51}));
    CHECK((trip({.people = 0, .stock = 27, .used = false}) == Result{22, 10, 17, 0}));
    CHECK((trip({.who = character::kTrader, .stock = 27, .used = false}) == Result{22, 10, 17, 0}));
}

TEST_CASE("ai: an Industrialist's town keeps each own booking from sale once, until it is loaded or called off") {
    using namespace sim::ai;
    constexpr auto alcohol = assets::ware::kAlcohol;
    ReliefGame g(character::kIndustrialist);
    use_alcohol(g);
    g.add_ship(kComputer, 40, 70);
    g.add_ship(kComputer, 40, 71);
    sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
    g.enlarge();
    State state;
    Engine engine(s, state);
    auto& town = g.at(1);
    town.inhabitants = {50};
    town.goods[alcohol] = 120 * kTon;
    const auto refresh = [&] { SupplyTest::sell_tools(engine, g.p, town, 0); };
    const auto offers = [&] {
        return static_cast<std::uint32_t>(engine.kontor_offer(kComputer, town, alcohol)) / kTon;
    };
    auto& first = g.world.ships().front();
    auto& second = g.world.ships()[1];
    const auto send = [&](const sim::Ship& ship, std::uint32_t tons) {
        std::array<sim::RouteStop, 2> stops{sim::RouteStop{sim::Target::city_of(1, 0), {}},
                                            sim::RouteStop{sim::Target::city_of(g.south, 0), {}}};
        stops[0].entries[1] = {alcohol, false, tons * kTon};
        stops[1].entries[0] = {alcohol, true, tons * kTon};
        engine.start_freight(g.p, ship, stops);
        REQUIRE(ship.route.active);
    };
    refresh();
    CHECK(offers() == 103);
    send(first, 30);
    CHECK(offers() == 73);
    send(second, 20);
    CHECK(offers() == 53);
    refresh();
    CHECK(offers() == 53);
    // A new order in place of the old one books only its own load, before the refresh and after it.
    send(first, 10);
    CHECK(offers() == 73);
    send(first, 40);
    CHECK(offers() == 43);
    refresh();
    CHECK(offers() == 43);
    // What a ship has aboard has left the store.
    first.cargo[0] = {alcohol, 15 * kTon};
    town.goods[alcohol] -= 15 * kTon;
    refresh();
    CHECK(offers() == 43);
    first.route.current = 1;  // past the stop with a part of its load
    refresh();
    CHECK(offers() == 68);
    second.route.active = false;  // called off: free at the refresh
    CHECK(offers() == 68);
    refresh();
    CHECK(offers() == 88);
    // The next booking does not add to one that ended since the refresh.
    send(second, 20);
    second.route.active = false;
    first.cargo[0] = {};
    send(first, 30);
    CHECK(offers() == 58);
    first.route.active = false;
    // Booked down to less than the town keeps: nothing is offered.
    send(second, 90);
    CHECK(offers() == 0);
    refresh();
    CHECK(offers() == 0);
    // However much is booked, the sum does not wrap round to a small one, here or in the ship's call.
    town.goods[alcohol] = 100 * kTon;
    second.route.active = false;
    refresh();
    REQUIRE(offers() == 83);
    send(first, 30);
    send(second, 30);
    for (auto* ship : {&first, &second}) {
        ship->route.stops[0].entries[1].amount = std::numeric_limits<std::uint32_t>::max();
    }
    // The next dispatch counts all of them.
    send(g.world.ships().back(), 1);
    CHECK(offers() == 0);
    CHECK(town.trade_of(alcohol)->keep + kTon > town.stock(alcohol));
    refresh();
    CHECK(offers() == 0);
}

TEST_CASE("ai: an Industrialist's town sells a good its people do not use yet beyond own loads and 5 t") {
    using namespace sim::ai;
    constexpr auto alcohol = assets::ware::kAlcohol;
    constexpr auto ore = assets::ware::kOre;
    // The keeps, in tons, of 60 t with `tons` booked: when the run is sent, and at the next refresh.
    const auto keeps = [](std::uint8_t ware, std::uint32_t tons) {
        ReliefGame g(character::kIndustrialist);
        use_alcohol(g, false);
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        State state;
        Engine engine(s, state);
        auto& town = g.at(1);
        town.inhabitants = {50};
        town.ensure_ware(ware);
        town.goods[ware] = 60 * kTon;
        SupplyTest::sell_tools(engine, g.p, town, 0);
        const auto* trade = town.trade_of(ware);
        REQUIRE(trade != nullptr);
        REQUIRE(trade->sell);
        const auto usual = trade->keep / kTon;
        std::array<sim::RouteStop, 2> stops{sim::RouteStop{sim::Target::city_of(1, 0), {}},
                                            sim::RouteStop{sim::Target::city_of(g.south, 0), {}}};
        stops[0].entries[1] = {ware, false, tons * kTon};
        stops[1].entries[0] = {ware, true, tons * kTon};
        auto& ship = g.world.ships().front();
        engine.start_freight(g.p, ship, stops);
        const auto booked = trade->keep / kTon;
        SupplyTest::sell_tools(engine, g.p, town, 0);
        CHECK(trade->sell);
        CHECK(trade->keep / kTon == booked);
        // More than 32 bits hold does not wrap round to a small keep.
        ship.route.stops[0].entries[1].amount = std::numeric_limits<std::uint32_t>::max();
        SupplyTest::sell_tools(engine, g.p, town, 0);
        CHECK(trade->sell == (ware != alcohol));
        return std::pair{usual, booked};
    };
    CHECK((keeps(alcohol, 10) == std::pair{17U, 17U}));  // the usual keep covers the load and 5 t
    CHECK((keeps(alcohol, 12) == std::pair{17U, 17U}));
    CHECK((keeps(alcohol, 13) == std::pair{17U, 18U}));
    CHECK((keeps(alcohol, 30) == std::pair{17U, 35U}));
    const auto material = keeps(ore, 30);  // no good of any residents
    CHECK(material.first == material.second);
}

TEST_CASE("ai: a booking an Industrialist's Kontor keeps from sale is not taken off its offer again") {
    using namespace sim::ai;
    constexpr auto alcohol = assets::ware::kAlcohol;
    const auto sells = [&](bool used, std::uint32_t offered, std::uint32_t after) {
        // The home city holds 80 t, a run to the south has 20 t of them booked. In tons, for a good its
        // people use or do not use yet: what the Kontor offers beside that, before a selling trip and after it.
        ReliefGame g(character::kIndustrialist, 50);
        sim::World::GameSettings settings = g.world.game_settings();
        settings.difficulty = 3;
        g.world.set_game_settings(settings);
        use_alcohol(g, used);
        g.add_ship(kComputer, 30, 40);
        for (auto& ship : g.world.ships()) {
            for (auto& hold : ship.cargo) {
                hold = {};
            }
        }
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        State state;
        state.players.push_back(g.p);
        Engine engine(s, state);
        auto& home = g.at(g.west);
        home.goods[alcohol] = 80 * kTon;
        SupplyTest::sell_tools(engine, g.p, home, 0);
        std::array<sim::RouteStop, 2> stops{sim::RouteStop{sim::Target::city_of(g.west, 0), {}},
                                            sim::RouteStop{sim::Target::city_of(g.south, 0), {}}};
        stops[0].entries[1] = {alcohol, false, 20 * kTon};
        stops[1].entries[0] = {alcohol, true, 20 * kTon};
        engine.start_freight(g.p, g.world.ships().back(), stops);
        CHECK(engine.kontor_offer(kComputer, home, alcohol) == offered * kTon);
        // Another computer that sees every ship's route, at the hardest level, buys all of it beyond the usual 5 t.
        REQUIRE(engine.view(g.p).omniscient_level());
        AiPlayer buyer;
        buyer.player = kHuman;
        g.world.island(g.west).discover(kHuman);
        CHECK(SupplyTest::partner_spare(engine, buyer, home, alcohol) == (offered - 5) * kTon);
        // The Industrialist's own idle ship takes to a partner what lies beyond that load and the usual 17 t.
        auto& partner = g.at(1);
        partner.owner = kHuman;
        g.world.island(1).discover(kComputer);
        g.world.player(kHuman)->money = 10000;
        partner.trade.resize(std::max(partner.trade.size(), std::size_t{alcohol} + 1));
        partner.trade[alcohol].buy = true;
        partner.trade[alcohol].buy_price = 100;
        partner.trade[alcohol].limit = 100 * kTon;
        REQUIRE(engine.selling_trip(g.p, home));
        const auto& trip = g.world.ships().front().route;
        CHECK(trip.stops[0].entries[0].ware == alcohol);
        CHECK(trip.stops[0].entries[0].amount == 43 * kTon);
        CHECK(engine.kontor_offer(kComputer, home, alcohol) == after * kTon);
    };
    sells(true, 43, 0);
    sells(false, 55, 12);  // 5 t stay beside the loads
}

TEST_CASE("ai: an Industrialist's selling trip takes the Kontor's offer though the town's use rose since") {
    using namespace sim::ai;
    constexpr auto alcohol = assets::ware::kAlcohol;
    // The Kontor offers 10 t beside `booked` t for a run to the south, then `more` people move in. Tons the
    // trip loads, for a good the home city's people use, or one only the class above them will.
    const auto loads = [](bool used, std::uint32_t booked, std::uint32_t more) {
        ReliefGame g(character::kIndustrialist, 50);
        use_alcohol(g, used);
        g.add_ship(kComputer, 30, 40);
        for (auto& ship : g.world.ships()) {
            for (auto& hold : ship.cargo) {
                hold = {};
            }
        }
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        State state;
        Engine engine(s, state);
        auto& home = g.at(g.west);
        home.inhabitants = used ? std::vector<std::uint32_t>{800} : std::vector<std::uint32_t>{0, 800};
        home.goods[alcohol] = 200 * kTon;
        SupplyTest::sell_tools(engine, g.p, home, 0);
        const auto* trade = home.trade_of(alcohol);
        REQUIRE(trade != nullptr);
        REQUIRE(trade->sell);
        const auto usual = trade->keep;
        CHECK(usual > 17 * kTon);  // 15 minutes of use
        if (booked != 0) {
            std::array<sim::RouteStop, 2> stops{sim::RouteStop{sim::Target::city_of(g.west, 0), {}},
                                                sim::RouteStop{sim::Target::city_of(g.south, 0), {}}};
            stops[0].entries[1] = {alcohol, false, booked * kTon};
            stops[1].entries[0] = {alcohol, true, booked * kTon};
            engine.start_freight(g.p, g.world.ships().back(), stops);
        }
        CHECK(trade->keep == usual + booked * kTon);
        home.goods[alcohol] = trade->keep + 10 * kTon;
        home.inhabitants.back() += more;
        auto& partner = g.at(1);
        partner.owner = kHuman;
        g.world.island(1).discover(kComputer);
        g.world.player(kHuman)->money = 10000;
        partner.trade.resize(std::max(partner.trade.size(), std::size_t{alcohol} + 1));
        partner.trade[alcohol].buy = true;
        partner.trade[alcohol].buy_price = 100;
        partner.trade[alcohol].limit = 100 * kTon;
        const auto& trip = g.world.ships().front().route;
        const auto tons = engine.selling_trip(g.p, home) ? trip.stops[0].entries[0].amount / kTon : 0U;
        // The next refresh keeps what the new people use as well.
        if (more != 0) {
            g.world.ships().front().route.active = false;
            SupplyTest::sell_tools(engine, g.p, home, 0);
            CHECK(engine.kontor_offer(kComputer, home, alcohol) < 10 * kTon);
        }
        return tons;
    };
    for (const std::uint32_t more : {0U, 20U}) {
        CHECK(loads(true, 0, more) == 10);
        CHECK(loads(true, 20, more) == 10);
        CHECK(loads(false, 0, more) == 10);
    }
}

TEST_CASE("ai: an Industrialist's supply run takes the cannons of two towers to an outpost, home keeps its own") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    constexpr auto cannons = assets::ware::kCannons;
    // Tonnes of cannons loaded at home and unloaded at the outpost.
    const auto takes = [&](std::uint8_t who, std::uint32_t held, std::uint32_t there = 0) {
        ReliefGame g(who, 800, 0);
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 20305\n  Kind: 4\n  Gfx: 30\n  Size: 1, 1\n"
            "  Objekt: HAUS_BAUKOST\n    Kanon: 2\n    Money: 100\n  EndObj\n",
            "    Maxlager: 100\n", "Nahrung: 1.3\nObjekt: BGRUPPE\n  Nummer: 0\n  Maxwohn: 2\nEndObj\n");
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        State state;
        Engine engine(s, state);
        auto& home = g.at(g.west);
        auto& outpost = g.at(1);
        for (auto* c : {&home, &outpost}) {
            c->ensure_ware(cannons);
        }
        outpost.goods[food] = 60 * kTon;
        home.goods[cannons] = held * kTon;
        outpost.goods[cannons] = there * kTon;
        auto& ship = g.world.ships().front();
        const auto [x, y] = std::pair{*home.warehouse_x, *home.warehouse_y};
        const auto& isl = g.world.islands()[g.west];
        ship.place(isl.x + 24, isl.y + y);
        REQUIRE(sim::building_in_reach(g.world, g.buildings, g.west, x, y, ship.x, ship.y));
        REQUIRE(engine.home_supply_route(g.p, ship, home));
        std::uint32_t loads = 0;
        std::uint32_t unloads = 0;
        for (const sim::RouteStop& stop : ship.route.stops) {
            for (const sim::RouteEntry& e : stop.entries) {
                if (e.ware == cannons) {
                    (e.unload ? unloads : loads) += e.amount / kTon;
                }
            }
        }
        CHECK(loads == unloads);
        return loads;
    };
    CHECK(takes(character::kIndustrialist, 10) == 4);
    CHECK(takes(character::kIndustrialist, 6) == 4);      // 2 t stay for home's tower
    CHECK(takes(character::kIndustrialist, 5) == 2);      // 3 t to spare pay for one
    CHECK(takes(character::kIndustrialist, 10, 2) == 2);  // the second tower's
    CHECK(takes(character::kIndustrialist, 3, 2) == 0);
    CHECK(takes(character::kIndustrialist, 10, 4) == 0);
    CHECK(takes(character::kIndustrialist, 2) == 0);
    CHECK(takes(character::kIndustrialist, 3) == 2);  // the first tower's, as every computer sends
    CHECK(takes(character::kSettler, 10) == 2);
    CHECK(takes(character::kSettler, 10, 2) == 0);
}

TEST_CASE("ai: an Industrialist's emergency run fills the ship unless another city is short too") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    const auto loads = [&](std::uint8_t who, unsigned home) {
        ReliefGame g(who, home, 1500);
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        State state;
        Engine engine(s, state);
        g.at(1).goods[food] = 300 * kTon;
        auto& ship = g.world.ships().front();
        REQUIRE(ship.cargo.size() == 4);
        REQUIRE(engine.home_supply_route(g.p, ship, g.at(g.south)));
        return ship.route.stops[0].entries[1].amount / kTon;
    };
    CHECK(loads(character::kSettler, 0) == 100);  // half of the holds
    CHECK(loads(character::kIndustrialist, 0) > 150);
    CHECK(loads(character::kIndustrialist, 100) == 100);  // home is hungry as well
}

TEST_CASE("ai: supply runs fill an Industrialist city up to the stock that ends its pause") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    struct Case {
        std::uint8_t character = character::kIndustrialist;
        bool paused = true;
        std::uint32_t donor = 300;
        std::uint32_t minutes = 12;  ///< the city's stock, in minutes of its next rise's use
        std::int32_t net = 0;
        std::uint32_t made = 0;  ///< percent of what its people eat now
    };
    // Tonnes the run loads at the eastern port, 0 for none.
    const auto loads = [&](const Case& k) {
        ReliefGame g(k.character, 0, 0);
        assets::ResidentClass type;
        std::vector<assets::ResidentClass> classes;
        for (const std::uint32_t people : {2U, 6U, 15U, 25U}) {
            type.max_per_house = people;
            classes.push_back(type);
        }
        g.buildings.set_resident_classes(std::move(classes));
        auto& c = g.at(g.south);
        c.inhabitants = {0, 600, 120, 0};
        auto& farm = *g.buildings.by_id(20401);
        farm.prod_kind = sim::prod::kWorkshop;
        farm.ware = food;
        farm.interval = 10;
        for (const auto island : {std::uint16_t{1}, g.south}) {
            REQUIRE(g.world.island(island).map.place(farm, 8, 10, 0, 0, kComputer, 0).ok());
        }
        g.buildings.by_id(kKontor)->running_cost = static_cast<std::uint32_t>(-k.net);
        sim::Production port;
        port.island = g.south;
        port.x = 21;
        port.y = 10;
        port.enabled = true;
        g.world.set_production(port);
        g.world.player(kComputer)->money = 1000;
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        for (std::size_t i = 0; i < 16; ++i) {
            c.ledger.close_minute(c.goods);
        }
        State state;
        Engine engine(s, state);
        sim::Production grown;
        grown.island = g.south;
        grown.x = 8;
        grown.y = 10;
        grown.elapsed = 60;
        grown.produced = static_cast<std::uint16_t>(SupplyTest::demand(engine, c, food) * k.made / 100);
        g.world.set_production(grown);
        grown.island = 1;  // the donor makes more than it uses, or it is no source for a city that does
        grown.produced = 100;
        g.world.set_production(grown);
        REQUIRE(SupplyTest::net_income(engine, g.p) == k.net);
        c.goods[food] = k.minutes * SupplyTest::rise_use(engine, c, food);
        c.material_lock = k.paused;
        g.at(1).goods[food] = k.donor * kTon;
        auto& ship = g.world.ships().front();
        return engine.home_supply_route(g.p, ship, c) ? ship.route.stops[0].entries[1].amount / kTon : 0U;
    };
    CHECK(loads({}) >= 20);
    CHECK(loads({.minutes = 13}) >= 5);  // half of the Kontor's 400 t ends the pause
    CHECK(loads({.minutes = 14}) == 0);
    CHECK(loads({.paused = false}) == 0);
    // Its farms feed the people it has, but not those of the next rise.
    CHECK(loads({.minutes = 4, .made = 130}) >= 10);
    CHECK(loads({.paused = false, .minutes = 4, .made = 130}) == 0);
    CHECK(loads({.character = character::kSettler}) == 0);
    CHECK(loads({.donor = 7}) == 0);  // the donor keeps its reserve
    CHECK(loads({.net = -50}) == 0);  // gold gone within the hour
}

TEST_CASE("ai: the Industrialist tells cargo that waits from goods nobody makes") {
    using namespace sim::ai;
    using Wait = Engine::CargoWait;
    constexpr auto food = assets::ware::kFood;
    ReliefGame g(character::kIndustrialist);
    g.add_ship(kComputer, 29, 40).cannons = 6;
    sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
    g.enlarge();
    State state;
    Engine engine(s, state);
    auto& capital = g.at(g.south);
    auto& donor = g.at(1);
    const auto wait = [&] { return engine.cargo_wait(g.p, capital, food); };
    CHECK(wait() == Wait::Missing);
    for (const auto stock : {1U, 4U, 5U, 7U}) {  // below the 8 t of a small run beyond the reserve
        donor.goods[food] = stock * kTon;
        CHECK(wait() == Wait::Reserved);
    }
    donor.goods[food] = 8 * kTon;
    CHECK(wait() == Wait::Ready);
    donor.goods[food] = 25 * kTon;
    CHECK(wait() == Wait::Ready);
    for (auto& ship : g.world.ships()) {
        ship.repairing = true;
    }
    CHECK(wait() == Wait::Capacity);
    for (auto& ship : g.world.ships()) {
        ship.repairing = false;
    }
    REQUIRE(engine.home_supply_route(g.p, g.world.ships().front(), capital));
    CHECK(wait() == Wait::Sailing);
    // The same run for the home city books what the capital waits for.
    auto& route = g.world.ships().front().route;
    route.stops[1].target = sim::Target::city_of(g.west, 0);
    CHECK(wait() == Wait::Booked);
    donor.goods[food] = 8 * kTon;
    CHECK(wait() == Wait::Booked);  // a small run's worth too
    donor.goods[food] = 25 * kTon;
    route.active = false;
    for (auto& ship : g.world.ships()) {
        ship.health = g.figures.get(kShipFigure)->ship.max_health;
    }
    g.enemies_off_capital(2);
    CHECK(wait() == Wait::Danger);
    donor.goods[food] = 4 * kTon;
    g.world.ships().front().cargo[0] = {food, 20 * kTon};
    CHECK(wait() == Wait::Aboard);
    capital.goods[food] = 300 * kTon;
    CHECK(wait() == Wait::None);
    capital.goods[food] = 0;
    g.p.strategy.character = character::kSettler;
    CHECK(wait() == Wait::None);
}

TEST_CASE("ai: an Industrialist's armed ship carries the food past a danger an unarmed one waits for") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    // Which ships sail for the capital after one look: the unarmed, the armed one.
    const auto sails = [&](std::uint8_t who, unsigned enemies, bool hungry) {
        ReliefGame g(who);
        g.add_ship(kComputer, 88, 40).cannons = 6;
        for (auto& ship : g.world.ships()) {
            ship.health = g.figures.get(kShipFigure)->ship.max_health;
        }
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        State state;
        Engine engine(s, state);
        g.at(1).goods[food] = 85 * kTon;
        g.at(g.south).goods[food] = (hungry ? 0U : 390U) * kTon;
        if (enemies != 0) {
            g.enemies_off_capital(enemies);
        }
        engine.logistics_for(g.p);
        const auto bound = [&](const sim::Ship& ship) {
            return ship.route.active && ship.route.stops[1].target == sim::Target::city_of(g.south, 0);
        };
        return std::pair{bound(g.world.ships()[0]), bound(g.world.ships()[1])};
    };
    CHECK((sails(character::kIndustrialist, 1, true) == std::pair{false, true}));
    CHECK((sails(character::kIndustrialist, 0, true) == std::pair{true, false}));    // no danger
    CHECK((sails(character::kIndustrialist, 2, true) == std::pair{false, false}));   // outgunned
    CHECK((sails(character::kIndustrialist, 1, false) == std::pair{false, false}));  // not short
    CHECK((sails(character::kSettler, 1, true) == std::pair{true, false}));          // sails and turns
}

TEST_CASE("ai: an Industrialist's ship that turned from a danger hands its cargo to an armed one") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    struct Result {
        std::uint32_t aboard = 0;  // still on the first ship, t
        std::uint32_t stored = 0;  // at the port it lies at
        bool onward = false;       // an armed ship loads it there for the capital
        bool operator==(const Result&) const = default;
    };
    const auto relay = [&](std::uint8_t who, unsigned enemies, unsigned people, bool elsewhere = false) {
        ReliefGame g(who, people);
        const bool beside = !elsewhere;
        g.add_ship(kComputer, beside ? 29 : 88, beside ? 38 : 40).cannons = 6;
        constexpr auto wood = assets::ware::kWood;
        for (auto& ship : g.world.ships()) {
            ship.health = g.figures.get(kShipFigure)->ship.max_health;
        }
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        State state;
        Engine engine(s, state);
        // As ships_midroute leaves it: at the western port, its run to the capital off, held there.
        auto& turned = g.world.ships()[0];
        turned.x = 25;
        turned.y = 40;
        REQUIRE(engine.ship_at_city_for(turned, g.at(g.west)));
        turned.cargo[0] = {food, 30 * kTon};
        turned.cargo[1] = {wood, 12 * kTon};
        // The armed ship lies beside this food and loads it instead.
        g.at(1).goods[food] = (elsewhere ? 85U : 0U) * kTon;
        turned.route.stops[0].target = sim::Target::city_of(1, 0);
        turned.route.stops[0].entries[1] = {food, false, 30 * kTon};
        turned.route.stops[1].target = sim::Target::city_of(g.south, 0);
        turned.route.stops[1].entries[0] = {food, true, 50 * kTon};
        g.p.ships.emplace_back();
        g.p.ships.back().id = turned.id;
        g.p.ships.back().cooldown = 10;
        if (enemies != 0) {
            g.enemies_off_capital(enemies);
        }
        engine.logistics_for(g.p);
        const auto& strong = g.world.ships()[1].route;
        CHECK(g.world.ships()[0].load(wood) == 12 * kTon);  // not what the capital waits for
        CHECK(g.at(g.west).stock(wood) == 0);
        // The port's books show what it got, nothing for cargo that stayed aboard.
        g.at(g.west).ledger.close_minute(g.at(g.west).goods);
        CHECK(g.at(g.west).ledger.totals(food, 1).of(sim::GoodsFlow::ShippedIn) == g.at(g.west).stock(food));
        if (elsewhere) {
            CHECK(strong.active);
            CHECK(strong.stops[0].target == sim::Target::city_of(1, 0));
        }
        return Result{g.world.ships()[0].load(food) / kTon, g.at(g.west).stock(food) / kTon,
                      strong.active && strong.stops[0].target == sim::Target::city_of(g.west, 0) &&
                          strong.stops[1].target == sim::Target::city_of(g.south, 0) &&
                          strong.stops[0].entries[1].amount == 25 * kTon};
    };
    CHECK((relay(character::kIndustrialist, 1, 0) == Result{0, 30, true}));
    CHECK((relay(character::kIndustrialist, 2, 0) == Result{30, 0, false}));        // nobody can go on
    CHECK((relay(character::kIndustrialist, 0, 0) == Result{30, 0, false}));        // the way is clear
    CHECK((relay(character::kIndustrialist, 1, 800) == Result{30, 0, false}));      // the port would eat it
    CHECK((relay(character::kIndustrialist, 1, 0, true) == Result{30, 0, false}));  // it loads elsewhere
    CHECK((relay(character::kSettler, 1, 0) == Result{30, 0, false}));
}

TEST_CASE("ai: an Industrialist's relay leaves only what runs load there and the port keeps") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    // Tonnes still aboard after 95 t in two holds met an armed ship with one hold.
    const auto aboard = [&](std::uint32_t held, std::uint32_t booked) {
        ReliefGame g(character::kIndustrialist);
        g.add_ship(kComputer, 29, 38).cannons = 6;
        g.add_ship(kComputer, 88, 40);
        for (auto& ship : g.world.ships()) {
            ship.health = g.figures.get(kShipFigure)->ship.max_health;
        }
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        State state;
        Engine engine(s, state);
        auto& port = g.at(g.west);
        port.goods[food] = held * kTon;
        auto& turned = g.world.ships()[0];
        turned.x = 25;
        turned.y = 40;
        turned.cargo[0] = {food, 50 * kTon};
        turned.cargo[1] = {food, 45 * kTon};
        turned.route.stops[1].target = sim::Target::city_of(g.south, 0);
        turned.route.stops[1].entries[0] = {food, true, 50 * kTon};
        g.p.ships.emplace_back();
        g.p.ships.back().id = turned.id;
        g.p.ships.back().cooldown = 10;
        g.world.ships()[1].cargo.resize(1);
        if (booked != 0) {  // another run that loads there
            auto& route = g.world.ships()[2].route;
            route.stops[0].target = sim::Target::city_of(g.west, 0);
            route.stops[0].entries[0] = {food, false, booked * kTon};
            route.stops[1].target = sim::Target::city_of(1, 0);
            route.stops[1].entries[0] = {food, true, booked * kTon};
            route.active = route.one_way = true;
        }
        g.enemies_off_capital(1);
        engine.logistics_for(g.p);
        const auto& first = g.world.ships()[0];
        const auto& strong = g.world.ships()[1];
        REQUIRE(strong.route.active);
        REQUIRE(strong.route.stops[0].target == sim::Target::city_of(g.west, 0));
        CHECK(strong.route.stops[0].entries[1].amount == 50 * kTon);
        CHECK(first.load(food) + port.stock(food) == (95 + held) * kTon);
        CHECK(port.stock(food) >= (50 + booked + 5) * kTon);  // both runs and the reserve
        port.ledger.close_minute(port.goods);
        CHECK(port.ledger.totals(food, 1).of(sim::GoodsFlow::ShippedIn) == port.stock(food) - held * kTon);
        const auto left = first.load(food) / kTon;
        // The armed ship finds all it booked.
        const sim::Rules fleet_rules = sim::Rules::open1602();
        sim::Fleet fleet(g.world, g.buildings, g.figures, fleet_rules);
        g.world.ships()[2].route.active = false;
        for (unsigned ms = 0; ms < 60000 && g.world.ships()[1].load(food) == 0; ms += sim::Simulation::kTickMs) {
            g.world.set_time_ms(ms + sim::Simulation::kTickMs);
            fleet.tick(sim::Simulation::kTickMs);
        }
        CHECK(g.world.ships()[1].load(food) == 50 * kTon);
        return left;
    };
    CHECK(aboard(0, 0) == 40);    // 50 t for the run, 5 t for the port
    CHECK(aboard(2, 0) == 42);    // the port has part of its reserve
    CHECK(aboard(0, 10) == 30);   // another run's 10 t
    CHECK(aboard(70, 10) == 95);  // the port could fill both without it
}

TEST_CASE("ai: an Industrialist's ship serves the next needy city when the most urgent one is closed off") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    enum class To { None, Home, Capital, Colony };
    // Where the unarmed ship sails after one look; the capital is always the hungriest.
    const auto sails = [&](std::uint8_t who, bool capital_closed, bool colony_closed, bool hungry) {
        ReliefGame g(who);
        const auto colony = g.add_coast_island(1, 8, 26, 21);
        g.food_port(colony, 21, 400);
        g.p.cities = 4;
        // Its cannons are what the computer judges the enemy's by; too weak for two of them.
        g.add_ship(kComputer, 88, 40).cannons = 6;
        for (auto& ship : g.world.ships()) {
            ship.health = g.figures.get(kShipFigure)->ship.max_health;
        }
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        g.at(colony).capacity = 400 * kTon;
        State state;
        Engine engine(s, state);
        g.at(1).goods[food] = 85 * kTon;
        g.at(colony).goods[food] = (hungry ? 1U : 390U) * kTon;
        const auto tools = g.buildings.materials().tools;
        g.at(1).ensure_ware(tools);
        g.at(1).goods[tools] = 60 * kTon;  // the home city takes some when nobody is in need
        if (capital_closed) {
            g.enemies_off_capital(2);
        }
        if (colony_closed) {
            for (const auto x : {28U, 27U}) {
                g.add_ship(kHuman, x, 9).cannons = 6;
            }
        }
        for (const auto island : {g.south, colony}) {
            g.at(island).ensure_ware(tools);
            g.at(island).goods[tools] = 100 * kTon;
        }
        engine.logistics_for(g.p);
        const auto& route = g.world.ships().front().route;
        if (!route.active) {
            return To::None;
        }
        const auto to = route.stops[1].target;
        return to == sim::Target::city_of(colony, 0)    ? To::Colony
               : to == sim::Target::city_of(g.south, 0) ? To::Capital
               : to == sim::Target::city_of(g.west, 0)  ? To::Home
                                                        : To::None;
    };
    CHECK(sails(character::kIndustrialist, false, false, true) == To::Capital);
    CHECK(sails(character::kIndustrialist, true, false, true) == To::Colony);
    CHECK(sails(character::kIndustrialist, true, false, false) == To::Home);  // the colony lacks nothing
    CHECK(sails(character::kIndustrialist, true, true, true) == To::Home);    // both closed off
    CHECK(sails(character::kSettler, true, false, true) == To::Capital);      // sails and turns
}

TEST_CASE("ai: an Industrialist's attack still at home gives its ship to food that finds no other") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    struct Case {
        std::uint8_t who = character::kIndustrialist;
        std::uint8_t mission = 5;
        std::uint32_t held = 25;
        bool ashore = false;
        bool second = false;  // a free ship lies idle
    };
    const auto after = [&](const Case& c) {
        ReliefGame g(c.who, 100);
        if (c.second) {
            g.add_ship(kComputer, 29, 40);
        }
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        State state;
        Engine engine(s, state);
        g.at(1).goods[food] = c.held * kTon;
        // The attack is on a human's city beside its own.
        sim::City target;
        target.owner = kHuman;
        target.island = 1;
        target.index = 1;
        g.world.add_city(target);
        for (const auto& [a, b] : {std::pair{kHuman, kComputer}, std::pair{kComputer, kHuman}}) {
            g.world.diplomacy().relation(a, b).peace = sim::Treaty::None;
        }
        g.p.strategy.war_target = kHuman;
        if (c.ashore) {
            sim::Soldier u;
            u.figure = 1;
            u.owner = kComputer;
            u.island = 1;
            g.world.add_soldier(u);
        }
        // On its way home to board: only a call back changes its mission.
        sim::Ship& ship = g.world.ships().front();
        ship.order = sim::Target::city_of(g.west, 0);
        ship.motion.phase = sim::ShipMotion::Phase::Run;
        const std::uint32_t id = ship.id;
        ShipNote& n = g.p.ships.emplace_back();
        n.id = id;
        n.mission = c.mission;
        n.param = 1U << 8 | 1U;
        n.counter = 40;
        CHECK(engine.frees_for_freight_for(g.p, n) == (c.who == character::kIndustrialist && c.held != 0 &&
                                                       (!c.ashore || c.mission == kMissionShell) && !c.second));
        engine.missions_for(g.p);
        return g.p.ships.front().mission;
    };
    CHECK(after({}) == 2);              // home, free for the food after that
    CHECK(after({.mission = 6}) == 2);  // aboard, not sailed yet
    CHECK(after({.held = 0}) == 5);     // nothing to carry
    CHECK(after({.second = true}) == 5);
    CHECK(after({.ashore = true}) == 5);  // its party waits for it
    CHECK(after({.who = character::kSettler}) == 5);
    // The shelling of a Kontor supports no party; that of towers goes on for one ashore.
    CHECK(after({.mission = kMissionShell}) == 0);
    CHECK(after({.mission = kMissionShell, .ashore = true}) == 0);
    CHECK(after({.mission = kMissionShell, .held = 0}) == kMissionShell);
    CHECK(after({.mission = kMissionShell, .second = true}) == kMissionShell);
    CHECK(after({.who = character::kSettler, .mission = kMissionShell}) == kMissionShell);
    CHECK(after({.mission = kMissionBreach}) == 2);
    CHECK(after({.mission = kMissionBreach, .ashore = true}) == kMissionBreach);
    CHECK(after({.who = character::kSettler, .mission = kMissionBreach}) == kMissionBreach);
}

TEST_CASE("ai: the diagnosis of waiting cargo leaves the game as it is") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    ReliefGame g(character::kIndustrialist, 100);
    g.add_ship(kComputer, 29, 40).cannons = 6;
    sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
    g.enlarge();
    State state;
    Engine engine(s, state);
    const auto plan = [&] {
        annokit::core::ByteWriter out;
        Saver saver(out);
        io(saver, g.p);
        return out.take();
    };
    CHECK(!engine.freight_waits_for(g.p));  // nothing to carry: its war may go on
    g.at(1).goods[food] = 25 * kTon;
    CHECK(engine.freight_waits_for(g.p));
    REQUIRE(g.p.ships.empty());  // no note yet: the queries of a run would add one per ship
    const auto before = plan();
    const auto hash = s.state_hash();
    CHECK(engine.cargo_wait(g.p, g.at(g.south), food) == Engine::CargoWait::Ready);
    CHECK(g.p.ships.empty());
    CHECK(plan() == before);
    CHECK(s.state_hash() == hash);
    // Half an hour of supply; the line must be the same with and without O1602_AI_LOG.
    const sim::Rules fleet_rules = sim::Rules::open1602();
    sim::Fleet fleet(g.world, g.buildings, g.figures, fleet_rules);
    constexpr auto step = sim::Simulation::kTickMs;
    for (unsigned ms = 0; ms < 30 * 60 * 1000; ms += step) {
        if (ms % sim::kCityTickMs == 0) {
            for (const auto island : {std::uint16_t{1}, g.west, g.south}) {
                sim::consume(g.at(island), g.buildings, nullptr);
            }
            g.at(1).goods[food] += kTon;
            engine.logistics_for(g.p);
        }
        g.world.set_time_ms(ms + step);
        fleet.tick(step);
    }
    std::uint64_t sum = s.state_hash();
    for (const auto byte : plan()) {
        sum = sum * 31 + static_cast<std::uint8_t>(byte);
    }
    std::printf("cargo diagnosis state=%016llx\n", static_cast<unsigned long long>(sum));
}

namespace {

/// The home city in the west makes tools; the colony in the south has nobody and no toolsmith.
struct ToolColony : ReliefGame {
    std::uint8_t tools = buildings.materials().tools;

    explicit ToolColony(std::uint8_t character) : ReliefGame(character, 100, 0) {
        buildings.by_id(kKontor)->max_wares = 8;
        buildings.by_id(kKontor)->max_wares2 = 8;
        world.player(kComputer)->set_unlocked(assets::infra::kLevel2C, true);
        auto& plan = p.plans.emplace_back();
        plan.island = south;
        plan.stage = sim::ai::stage::kColony;
        p.present[sim::ai::kSlotToolsmith] = true;
        for (const auto island : {std::uint16_t{1}, west, south}) {
            for (const auto w : {tools, buildings.materials().wood, buildings.materials().bricks}) {
                at(island).ensure_ware(w);
                at(island).goods[w] = (w == tools ? 0U : 20U) * sim::ai::kTon;
            }
        }
        at(west).goods[assets::ware::kFood] = 90 * sim::ai::kTon;
        at(west).goods[tools] = 60 * sim::ai::kTon;
        at(west).ledger.add(tools, sim::GoodsFlow::Produced, 12 * sim::ai::kTon);
        at(west).ledger.close_minute(at(west).goods);
        for (auto& ship : world.ships()) {
            ship.health = figures.get(kShipFigure)->ship.max_health;
        }
    }
};

}  // namespace

TEST_CASE("ai: an Industrialist's colony without people gets tools an own city has over") {
    using namespace sim::ai;
    ToolColony g(character::kIndustrialist);
    sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
    g.enlarge();
    State state;
    Engine engine(s, state);
    auto& home = g.at(g.west);
    auto& colony = g.at(g.south);
    const auto to_colony = [&] { return engine.supply_destination(g.p, home) == &colony; };
    CHECK(to_colony());
    colony.goods[g.tools] = 9 * kTon;
    CHECK(to_colony());
    colony.goods[g.tools] = 10 * kTon;
    CHECK(!to_colony());  // what it would bid for is in store
    colony.goods[g.tools] = 0;
    home.goods[g.tools] = 22 * kTon;
    CHECK(!to_colony());  // the home city keeps its 20 t
    home.goods[g.tools] = 30 * kTon;
    CHECK(to_colony());
    home.goods[g.buildings.food_ware()] = 0;
    g.at(1).goods[g.buildings.food_ware()] = 85 * kTon;
    CHECK(!to_colony());  // people run out of food
    home.goods[g.buildings.food_ware()] = 90 * kTon;
    auto& plan = g.p.plans.front();
    plan.stage = stage::kTimber;
    CHECK(!to_colony());
    plan.stage = stage::kColony;
    plan.slots[kSlotToolsmith].count = 1;
    CHECK(!to_colony());
    plan.slots[kSlotToolsmith].count = 0;
    g.p.strategy.character = character::kSettler;
    CHECK(!to_colony());
    g.p.strategy.character = character::kIndustrialist;
    auto& ship = g.world.ships().front();
    REQUIRE(engine.home_supply_route(g.p, ship, colony));
    CHECK(ship.route.stops[0].target == sim::Target::city_of(g.west, 0));
    CHECK(ship.route.stops[0].entries[1].ware == g.tools);
    CHECK(ship.route.stops[0].entries[1].amount == 10 * kTon);
    CHECK(ship.route.stops[0].entries[2].ware == 0);
    CHECK(ship.route.stops[1].target == sim::Target::city_of(g.south, 0));
    ship.route.active = false;
    home.goods[g.tools] = 60 * kTon;
    REQUIRE(engine.home_supply_route(g.p, ship, colony));
    CHECK(ship.route.stops[0].entries[1].amount == 12 * kTon + kTon / 2);  // no more than it would bid for
    CHECK(!to_colony());                                                   // under way: no second one
}

TEST_CASE("ai: an Industrialist's ship leaves the timber for no distant food while its home city makes its own") {
    using namespace sim::ai;
    constexpr auto food = assets::ware::kFood;
    constexpr std::uint32_t kNear = 50;  // there and back in under ten minutes
    struct Home {
        std::uint8_t who = character::kIndustrialist;
        std::uint32_t stock = 30;  // t of food in store
        std::uint16_t made = 90;   // 1/32 t a minute; 100 people eat 39
        std::uint32_t wood = 12;   // t in store, not yet urgent
        bool classic = false;
        std::uint32_t speed = 5;  // of the ship: the partner's Kontor is far away
        unsigned people = 100;
    };
    struct Run {
        std::uint32_t food = 0;  // t loaded
        std::uint32_t wood = 0;
        bool operator==(const Run&) const = default;
    };
    const auto run = [&](const Home& at) {
        FreightGame g(at.people, 0);
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 20503\n  Kind: 14\n  Gfx: 102\n  Size: 1, 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Ware: 14\n    Rohstoff: 9\n"
            "    Rohmenge: 1\n    Prodmenge: 1\n    Interval: 20\n  EndObj\n",
            "    Maxlager: 100\n", "Nahrung: 1.3\n");
        g.p.strategy.character = at.who;
        g.figures.get(kShipFigure)->speed = at.speed;
        auto& home = *g.world.city(g.west, 0);
        auto& partner = *g.world.city(1, 0);
        auto& timber = *g.world.city(g.south, 0);
        const auto wood = g.buildings.materials().wood;
        partner.owner = kHuman;
        g.world.island(1).discover(kComputer);
        g.world.diplomacy().relation(kComputer, kHuman).trade = sim::Treaty::Signed;
        partner.goods[food] = 90 * kTon;
        partner.trade.resize(food + 1);
        partner.trade[food].sell = true;
        partner.trade[food].sell_price = 13;
        partner.trade[food].keep = 17 * kTon;
        home.ensure_ware(wood);
        timber.ensure_ware(wood);
        home.goods[food] = at.stock * kTon;
        home.goods[wood] = at.wood * kTon;
        timber.goods[wood] = 90 * kTon;
        REQUIRE(g.world.island(g.west).map.place(*g.buildings.by_id(20503), 12, 12, 0, 0, kComputer, 0).ok());
        sim::Production farm;
        farm.island = g.west;
        farm.x = 12;
        farm.y = 12;
        farm.elapsed = 60;
        farm.produced = at.made;
        g.world.set_production(farm);
        auto rules = sim::Rules::open1602();
        rules.bugs.classic_ai = at.classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        home.capacity = partner.capacity = timber.capacity = 100 * kTon;
        State state;
        Engine engine(s, state);
        REQUIRE((at.people != 100 || SupplyTest::demand(engine, home, food) == 39));
        auto& ship = g.world.ships().front();
        Run loads;
        if (engine.home_supply_route(g.p, ship, home)) {
            for (const auto& stop : ship.route.stops) {
                for (const auto& e : stop.entries) {
                    if (!e.unload && e.ware == food) {
                        loads.food += e.amount / kTon;
                    } else if (!e.unload && e.ware == wood) {
                        loads.wood += e.amount / kTon;
                    }
                }
            }
        }
        return loads;
    };
    // The food would be the first ware and the timber only the second one on the way.
    const Run timber = run({});
    CHECK(timber.food == 0);
    CHECK(timber.wood != 0);
    CHECK((run({.wood = 90}) == Run{}));  // nothing to fetch: the ship stays free
    // A run that is back within ten minutes goes on, for the stock its way asks for.
    CHECK(run({.stock = 14, .wood = 90, .speed = kNear}).food != 0);
    CHECK(run({.stock = 30, .wood = 90, .speed = kNear}).food == 0);
    // Whatever really runs out is still fetched, near or far.
    CHECK(run({.stock = 0, .wood = 90}).food != 0);
    CHECK(run({.stock = 0, .wood = 90, .speed = kNear}).food != 0);
    CHECK(run({.stock = 12, .wood = 90}).food != 0);  // less than ten minutes of use
    CHECK(run({.stock = 14, .wood = 90}).food == 0);
    CHECK(run({.stock = 8, .wood = 90, .people = 50}).food != 0);  // enough for them, but below the usual 10 t
    CHECK(run({.made = 0, .wood = 90}).food != 0);                 // it lives on its store
    CHECK(run({.made = 48, .wood = 90}).food != 0);                // the farms' best is hardly its use
    CHECK(run({.made = 49, .wood = 90}).food == 0);
    // The other improved characters and the original's computers go on as before.
    for (const auto who : {character::kTrader, character::kConqueror, character::kSettler, character::kAggressor}) {
        CHECK(run({.who = who, .wood = 90}).food != 0);
    }
    CHECK(run({.stock = 9, .wood = 90, .classic = true}).food != 0);
}

TEST_CASE("ai: an Industrialist keeps a colony's tools from sale while a ship can bring them") {
    using namespace sim::ai;
    // What the home city keeps of 60 t, in 1/32 t.
    const auto keeps = [](std::uint8_t who, std::uint32_t held, bool closed, unsigned short_minutes, bool booked) {
        ToolColony g(who);
        if (closed) {
            g.add_ship(kComputer, 88, 40).cannons = 6;  // what the enemy's cannons are judged by
            for (auto& ship : g.world.ships()) {
                ship.health = g.figures.get(kShipFigure)->ship.max_health;
            }
            g.enemies_off_capital(2);
        }
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        State state;
        Engine engine(s, state);
        auto& colony = g.at(g.south);
        colony.goods[g.tools] = held * kTon;
        colony.ledger.add(g.tools, sim::GoodsFlow::Bought, kTon);
        for (unsigned i = 0; i < short_minutes; ++i) {
            colony.ledger.close_minute(colony.goods);
        }
        if (booked) {
            REQUIRE(engine.home_supply_route(g.p, g.world.ships().front(), colony));
        }
        SupplyTest::sell_tools(engine, g.p, g.at(g.west), 0);
        const auto* trade = g.at(g.west).trade_of(g.tools);
        return trade != nullptr && trade->sell ? trade->keep : 0U;
    };
    const auto usual = keeps(character::kSettler, 0, false, 0, false);
    REQUIRE(usual != 0);
    constexpr auto lacks = 12 * kTon + kTon / 2;
    CHECK(keeps(character::kIndustrialist, 0, false, 0, false) == usual + lacks);
    CHECK(keeps(character::kIndustrialist, 0, false, 0, true) == usual + lacks);  // booked: counted once
    CHECK(keeps(character::kIndustrialist, 10, false, 0, false) == usual);        // it lacks none
    CHECK(keeps(character::kIndustrialist, 0, true, 0, false) == usual);          // no ship gets there
    CHECK(keeps(character::kIndustrialist, 0, false, 14, false) == usual + lacks);
    CHECK(keeps(character::kIndustrialist, 0, false, 15, false) == usual);  // no ship has come for it
}

TEST_CASE("ai: an Industrialist's colony buys no tools while an own ship brings enough") {
    using namespace sim::ai;
    ToolColony g(character::kIndustrialist);
    sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
    g.enlarge();
    State state;
    Engine engine(s, state);
    auto& colony = g.at(g.south);
    const auto buys = [&](std::uint32_t next = 0) {  // the tools the next building takes
        SupplyTest::buy_settings(engine, g.p, colony, g.p.plans.front(), 10 * kTon, next);
        const auto* trade = colony.trade_of(g.tools);
        return trade != nullptr && trade->buy;
    };
    colony.goods[g.tools] = 5 * kTon;
    CHECK(buys());
    auto& ship = g.world.ships().front();
    REQUIRE(engine.home_supply_route(g.p, ship, colony));
    CHECK(!buys());
    CHECK(!buys(5 * kTon));
    CHECK(buys(6 * kTon));  // the next building waits, and the ship has not loaded yet
    colony.goods[g.tools] = 0;
    ship.route.stops[0].entries[1].amount = 12 * kTon;
    ship.cargo[0] = {g.tools, 12 * kTon};
    CHECK(!buys(6 * kTon));
    ship.cargo[0].amount = 4 * kTon;
    ship.route.current = 1;
    CHECK(buys());  // a partial load does not cover it
    ship.cargo[0].amount = 12 * kTon;
    CHECK(!buys());
    auto& delivery = ship.route.stops[1].entries[0];
    REQUIRE(delivery.unload && delivery.ware == g.tools);
    delivery.amount = 4 * kTon;
    CHECK(buys());  // the other eight tonnes stay aboard
    delivery.amount = 12 * kTon;
    CHECK(!buys());
    ship.route.active = false;  // it turned from a danger
    CHECK(buys());
    ship.route.active = true;
    g.p.strategy.character = character::kSettler;
    CHECK(buys());
}

namespace {

/// A capital in the south uses 7 t of tobacco
/// goods and 8 t of alcohol a minute, a colony in the east holds 199 t of each, and one ship is idle.
struct GoodsTown : ReliefGame {
    static constexpr std::array<std::uint8_t, 2> kGoods{assets::ware::kTobaccoGoods, assets::ware::kAlcohol};

    explicit GoodsTown(std::uint8_t character = sim::ai::character::kIndustrialist, bool settlers = true)
        : ReliefGame(character, 0, 0) {
        buildings.by_id(kKontor)->max_wares = 8;
        buildings.by_id(kKontor)->max_wares2 = 8;
        assets::ResidentClass people;
        people.max_per_house = 6;
        people.needs.push_back({kGoods[0], 12});
        people.needs.push_back({kGoods[1], 14});
        buildings.set_resident_classes({people, people});
        for (const auto island : {std::uint16_t{1}, west, south}) {
            for (const auto w : kGoods) {
                at(island).ensure_ware(w);
            }
        }
        town().inhabitants = settlers ? std::vector<std::uint32_t>{0, 800} : std::vector<std::uint32_t>{800, 0};
        p.home_island = south;
        p.max_stage = 50;
        p.plans.emplace_back().island = south;
        p.plans.front().stage = sim::ai::stage::kMerchants;
        for (auto& ship : world.ships()) {
            ship.health = figures.get(kShipFigure)->ship.max_health;
        }
        hold(60, 199);
    }

    sim::City& town() { return at(south); }
    sim::City& colony() { return at(1); }

    /// Tonnes of each of the goods in the town and in the colony.
    void hold(std::uint32_t here, std::uint32_t there) {
        for (const auto w : kGoods) {
            town().goods[w] = here * sim::ai::kTon;
            colony().goods[w] = there * sim::ai::kTon;
        }
    }

    /// How many of the two goods the town asks the free trader for.
    unsigned bids(sim::ai::Engine& engine) {
        // Twice: a bid that takes another ware's place at the full Kontor opens a refresh later.
        for (int i = 0; i < 2; ++i) {
            sim::ai::SupplyTest::buy_settings(engine, p, town(), p.plans.front());
        }
        return static_cast<unsigned>(std::ranges::count_if(kGoods, [&](std::uint8_t w) {
            const auto* trade = town().trade_of(w);
            return trade != nullptr && trade->buy;
        }));
    }
};

/// The bids of a town with `here` t whose colony holds `there` t, after `change`.
template <class F>
unsigned goods_bids(GoodsTown g, std::uint32_t here, std::uint32_t there, F&& change) {
    sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
    g.enlarge();
    g.hold(here, there);
    change(g);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    return g.bids(engine);
}

unsigned goods_bids(GoodsTown g, std::uint32_t here, std::uint32_t there) {
    return goods_bids(std::move(g), here, there, [](GoodsTown&) {});
}

}  // namespace

TEST_CASE("ai: an Industrialist's town buys no goods its own colony can bring in time") {
    using namespace sim::ai;
    // Above the stock where own runs stop and below it, by the need of its pioneers and, once more,
    // by the rule for 170 settlers.
    for (const bool settlers : {false, true}) {
        CHECK(goods_bids(GoodsTown(character::kIndustrialist, settlers), 60, 199) == 0);
        CHECK(goods_bids(GoodsTown(character::kIndustrialist, settlers), 42, 199) == 0);
    }
    // It runs out before a ship is back, or the colony keeps what it has.
    CHECK(goods_bids(GoodsTown(), 8, 199) == 2);
    CHECK(goods_bids(GoodsTown(), 60, 14) == 2);
    CHECK(goods_bids(GoodsTown(), 60, 0) == 2);
    // A colony that has a run to spare, but less than the bid asks for, does not replace the trader.
    CHECK(goods_bids(GoodsTown(), 42, 25) == 2);
    for (const auto other : {character::kSettler, character::kTrader, character::kAggressor}) {
        CHECK(goods_bids(GoodsTown(other), 60, 199) == 2);
    }
    // Twice the people: the next rise asks for more in store than own runs fill up to.
    CHECK(goods_bids(GoodsTown(), 90, 199, [](GoodsTown& g) { g.town().inhabitants = {0, 1600}; }) == 2);
    // Another player's goods are no own supply.
    CHECK(goods_bids(GoodsTown(), 60, 199, [](GoodsTown& g) { g.colony().owner = kHuman; }) == 2);
}

TEST_CASE("ai: an Industrialist's town buys the goods no own ship can fetch") {
    using namespace sim::ai;
    const auto bids = [](std::uint32_t here, auto&& change) { return goods_bids(GoodsTown(), here, 199, change); };
    const auto busy = [](GoodsTown& g) {
        auto& route = g.world.ships().front().route;
        route.stops[0].target = sim::Target::city_of(g.west, 0);
        route.stops[1].target = sim::Target::city_of(1, 0);
        route.active = true;
    };
    CHECK(bids(60, [](GoodsTown& g) { g.world.ships().front().sinking = true; }) == 2);
    CHECK(bids(60, [](GoodsTown& g) { g.world.ships().front().held = true; }) == 2);
    CHECK(bids(60, [](GoodsTown& g) { g.world.ships().front().owner = kHuman; }) == 2);
    CHECK(bids(60, [](GoodsTown& g) {
              g.world.ships().front().cannons = 6;  // so it reckons that others carry some too
              g.enemies_off_capital(2);
          }) == 2);
    // A busy ship is no reason to buy before the town wants a run, but it is one after.
    CHECK(bids(60, busy) == 0);
    CHECK(bids(42, busy) == 2);
}

TEST_CASE("ai: an Industrialist's town waits a quarter of an hour at most for own goods") {
    const auto after = [](unsigned minutes, std::uint32_t before) {
        return goods_bids(GoodsTown(), 36, 199, [&](GoodsTown& g) {
            auto& c = g.town();
            for (const auto w : GoodsTown::kGoods) {
                c.ledger.add(w, sim::GoodsFlow::Bought, sim::ai::kTon);
                c.goods[w] = before * sim::ai::kTon;
            }
            c.ledger.close_minute(c.goods);
            g.hold(36, 199);
            for (unsigned i = 1; i < minutes; ++i) {
                c.ledger.close_minute(c.goods);
            }
        });
    };
    CHECK(after(14, 36) == 0);
    CHECK(after(15, 36) == 2);
    CHECK(after(15, 90) == 0);  // supplied within the quarter
    CHECK(after(16, 90) == 2);
}

TEST_CASE("ai: an Industrialist's town counts the own goods already under way") {
    using namespace sim::ai;
    GoodsTown g;
    sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
    g.enlarge();
    State state;
    Engine engine(s, state);
    g.hold(42, 199);
    auto& ship = g.world.ships().front();
    REQUIRE(engine.home_supply_route(g.p, ship, g.town()));
    CHECK(g.bids(engine) == 0);
    // Loaded and close, it is in time for a stock that does not last a whole round.
    ship.route.current = 1;
    REQUIRE(ship.route.stops[1].target == sim::Target::city_of(g.south, 0));
    ship.cargo[0] = {GoodsTown::kGoods[0], 40 * kTon};
    ship.cargo[1] = {GoodsTown::kGoods[1], 40 * kTon};
    ship.x = 30;
    ship.y = 70;
    g.hold(14, 199);
    CHECK(g.bids(engine) == 0);
    g.hold(14, 0);
    CHECK(g.bids(engine) == 2);  // the load alone does not fill the store
    g.hold(2, 199);
    CHECK(g.bids(engine) == 2);
    g.hold(14, 199);
    ship.cargo[1].amount = 4 * kTon;
    CHECK(g.bids(engine) == 1);  // a few tonnes do not last until the next run
    ship.cargo[1] = {};
    CHECK(g.bids(engine) == 1);  // it comes without the alcohol
    ship.route.active = false;
    CHECK(g.bids(engine) == 2);
}

TEST_CASE("ai: an Industrialist's town counts only what its runs can still bring") {
    // A run for 40 t of each good sails to the colony (stop 0) and home (stop 1); the town's 42 t last until
    // it is back. Bids after `change` to it, with `there` t left in the colony.
    using namespace sim::ai;
    const auto bids = [](std::uint32_t there, auto&& change) {
        return goods_bids(GoodsTown(), 42, there, [&](GoodsTown& g) {
            auto& route = g.world.ships().front().route;
            route.stops[0].target = sim::Target::city_of(1, 0);
            route.stops[1].target = sim::Target::city_of(g.south, 0);
            for (std::size_t i = 0; i < GoodsTown::kGoods.size(); ++i) {
                route.stops[0].entries[i] = {GoodsTown::kGoods[i], false, 40 * kTon};
                route.stops[1].entries[i] = {GoodsTown::kGoods[i], true, 40 * kTon};
            }
            route.active = route.one_way = true;
            change(g, g.world.ships().front());
        });
    };
    const auto nothing = [](GoodsTown&, sim::Ship&) {};
    const auto aboard = [](GoodsTown&, sim::Ship& ship) {
        ship.cargo[0] = {GoodsTown::kGoods[0], 40 * kTon};
        ship.cargo[1] = {GoodsTown::kGoods[1], 40 * kTon};
    };
    CHECK(bids(40, nothing) == 0);  // all that is left, booked for this run
    CHECK(bids(12, nothing) == 2);  // less than the bid asks for
    CHECK(bids(4, nothing) == 2);   // sold or used up since the run was planned
    CHECK(bids(0, nothing) == 2);
    CHECK(bids(0, aboard) == 0);
    // The colony is lost, or its port closed to the ship; what is aboard still comes.
    const auto lost = [](GoodsTown& g, sim::Ship&) { g.colony().owner = kHuman; };
    CHECK(bids(40, lost) == 2);
    CHECK(bids(40, [&](GoodsTown& g, sim::Ship& ship) {
              aboard(g, ship);
              lost(g, ship);
          }) == 0);
    CHECK(bids(40, [](GoodsTown& g, sim::Ship& ship) {
              ship.cannons = 6;
              g.enemies_off_capital(2);
              for (auto& enemy : g.world.ships()) {
                  if (enemy.owner == kHuman) {  // off the colony instead
                      enemy.x = 88;
                      enemy.y = 9;
                  }
              }
          }) == 2);
    // Another run takes the rest of the colony's goods.
    CHECK(bids(45, [](GoodsTown& g, sim::Ship& ship) {
              const auto route = ship.route;
              auto& other = g.add_ship(kComputer, 80, 45);
              other.route = route;
              other.route.stops[1].target = sim::Target::city_of(g.west, 0);
          }) == 2);
    // Unloaded on the way: no planned run does so, but the ship would arrive with the rest only.
    const auto calls = [&](std::uint32_t tons) {
        return bids(199, [&](GoodsTown& g, sim::Ship& ship) {
            aboard(g, ship);
            ship.route.stops[0].target = sim::Target::city_of(g.west, 0);
            for (std::size_t i = 0; i < GoodsTown::kGoods.size(); ++i) {
                ship.route.stops[0].entries[i] = {GoodsTown::kGoods[i], true, tons * kTon};
            }
        });
    };
    CHECK(calls(40) == 2);
    CHECK(calls(35) == 2);
    CHECK(calls(20) == 0);
}

TEST_CASE("ai: an Industrialist's town lives on its colony's goods without the free trader") {
    // That town in small: the residents use up their goods, the idle ship runs, and a free
    // trader fills every open bid each fourth minute.
    using namespace sim::ai;
    GoodsTown g;
    g.add_ship(kComputer, 40, 70).health = g.figures.get(kShipFigure)->ship.max_health;
    sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
    g.enlarge();
    g.hold(60, 199);
    State state;
    Engine engine(s, state);
    const sim::Rules fleet_rules = sim::Rules::open1602();
    sim::Fleet fleet(g.world, g.buildings, g.figures, fleet_rules);
    std::uint32_t bought = 0;
    std::uint32_t least = 60 * kTon;
    constexpr auto step = sim::Simulation::kTickMs;
    for (std::uint32_t ms = step; ms <= 40U * 60000U; ms += step) {
        g.world.set_time_ms(ms);
        fleet.tick(step);
        if (ms % 1000 == 0) {
            for (const auto w : GoodsTown::kGoods) {
                const std::uint32_t use = SupplyTest::demand(engine, g.town(), w);
                const std::uint32_t second = ms / 1000;
                const std::uint32_t now = use * second / 60 - use * (second - 1) / 60;
                g.town().goods[w] -= std::min<std::uint32_t>(g.town().goods[w], now);
                g.colony().goods[w] = std::min<std::uint32_t>(g.colony().goods[w] + now, 200 * kTon);
                least = std::min(least, g.town().goods[w]);
            }
        }
        if (ms % 5000 == 0) {
            g.bids(engine);
            for (auto& ship : g.world.ships()) {
                if (!ship.route.active) {
                    engine.home_supply_route(g.p, ship, g.town());
                    break;
                }
            }
        }
        if (ms % 240000 == 0) {
            for (const auto w : GoodsTown::kGoods) {
                const auto* trade = g.town().trade_of(w);
                if (trade != nullptr && trade->buy && trade->limit > g.town().goods[w]) {
                    bought += trade->limit - g.town().goods[w];
                    g.town().goods[w] = trade->limit;
                }
            }
        }
        if (ms % 60000 == 0) {
            g.town().ledger.close_minute(g.town().goods);
        }
    }
    std::printf("own goods: bought %u t, least in store %u t\n", bought / kTon, least / kTon);
    CHECK(bought == 0);
    CHECK(least > 0);
}

TEST_CASE("ai: an Industrialist's town bids for what a small load on its way leaves short") {
    // 10 t of each good come in time; the bid waits for the rest only as it would without them.
    using namespace sim::ai;
    const auto bids = [](std::uint32_t here, auto&& change) {
        return goods_bids(GoodsTown(), here, 199, [&](GoodsTown& g) {
            auto& ship = g.world.ships().front();
            ship.place(30, 70);
            ship.route.stops[0].target = sim::Target::city_of(g.south, 0);
            for (std::size_t i = 0; i < GoodsTown::kGoods.size(); ++i) {
                ship.route.stops[0].entries[i] = {GoodsTown::kGoods[i], true, 40 * kTon};
                ship.cargo[i] = {GoodsTown::kGoods[i], 10 * kTon};
            }
            ship.route.active = ship.route.one_way = true;
            change(g);
        });
    };
    const auto slow = [](GoodsTown& g) { g.figures.get(kShipFigure)->speed /= 8; };
    CHECK(bids(30, [](GoodsTown&) {}) == 0);  // it lands, turns round and is back before the store is empty
    CHECK(bids(30, slow) == 2);               // too far for that
    CHECK(bids(75, slow) == 0);               // the load alone fills the store
    // A second ship brings the rest, unless the yard calls it.
    const auto second = [&](std::uint32_t health128, bool yard) {
        return bids(40, [&](GoodsTown& g) {
            g.world.ships().front().health /= 2;  // the first is due at the yard after this run
            g.p.yard_valid = yard;
            g.add_ship(kComputer, 80, 45).health = g.figures.get(kShipFigure)->ship.max_health * health128 / 128;
        });
    };
    CHECK(second(128, true) == 0);
    CHECK(second(64, true) == 2);
    CHECK(second(64, false) == 0);
    // Nobody can call at the colony.
    CHECK(bids(40, [](GoodsTown& g) {
              g.world.ships().front().cannons = 6;
              g.enemies_off_capital(2);
              for (auto& enemy : g.world.ships()) {
                  if (enemy.owner == kHuman) {
                      enemy.place(88, 9);
                  }
              }
          }) == 2);
    // The next rise asks for more in store than own runs fill up to.
    CHECK(bids(90, [](GoodsTown& g) { g.town().inhabitants = {0, 1600}; }) == 2);
}

TEST_CASE("ai: an Industrialist's town does not wait for a ship the yard repairs or calls") {
    using namespace sim::ai;
    const auto bids = [](std::uint32_t here, std::uint32_t health128, bool yard, auto&& change) {
        return goods_bids(GoodsTown(), here, 199, [&](GoodsTown& g) {
            g.p.yard_valid = yard;
            auto& ship = g.world.ships().front();
            ship.health = g.figures.get(kShipFigure)->ship.max_health * health128 / 128;
            change(g, ship);
        });
    };
    const auto idle = [](GoodsTown&, sim::Ship&) {};
    const auto repairing = [](GoodsTown&, sim::Ship& ship) { ship.repairing = true; };
    const auto busy = [](GoodsTown& g, sim::Ship& ship) {
        ship.route.stops[0].target = sim::Target::city_of(g.west, 0);
        ship.route.stops[1].target = sim::Target::city_of(1, 0);
        ship.route.active = true;
    };
    const auto loaded = [](GoodsTown& g, sim::Ship& ship) {
        ship.place(30, 70);
        ship.route.stops[0].target = sim::Target::city_of(g.south, 0);
        for (std::size_t i = 0; i < GoodsTown::kGoods.size(); ++i) {
            ship.route.stops[0].entries[i] = {GoodsTown::kGoods[i], true, 40 * kTon};
            ship.cargo[i] = {GoodsTown::kGoods[i], 40 * kTon};
        }
        ship.route.active = ship.route.one_way = true;
    };
    for (const bool yard : {false, true}) {
        CHECK(bids(60, 128, yard, idle) == 0);
        CHECK(bids(60, 128, yard, busy) == 0);
        CHECK(bids(60, 128, yard, repairing) == 2);
        // Without a yard damaged ships carry the freight, as pick_logistics_ship sends them.
        CHECK(bids(60, 95, yard, idle) == (yard ? 2U : 0U));
        CHECK(bids(60, 95, yard, busy) == (yard ? 2U : 0U));
        // Under way with all the store needs, it lands first; the yard calls only a wreck off its route.
        CHECK(bids(45, 64, yard, loaded) == 0);
        CHECK(bids(45, 20, yard, loaded) == (yard ? 2U : 0U));
    }
}

TEST_CASE("ai: an Industrialist's town does not run dry behind a bid closed for a small load") {
    // The near western city spares 10 t of each good, the far colony `far` less its reserve. The only ship is slow and
    // sent for the 10 t. Free traders call after `first` seconds and at the tenth minute.
    using namespace sim::ai;
    struct Result {
        unsigned bids = 0;      ///< when the first trader calls
        std::uint32_t dry = 0;  ///< seconds in which one of the goods ran out
    };
    const auto play = [](std::uint32_t far, std::uint32_t first) {
        GoodsTown g;
        g.figures.get(kShipFigure)->speed /= 8;
        auto& ship = g.world.ships().front();
        ship.place(30, 70);
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        g.hold(50, far);
        for (const auto w : GoodsTown::kGoods) {
            g.at(g.west).goods[w] = 15 * kTon;
        }
        State state;
        Engine engine(s, state);
        const sim::Rules fleet_rules = sim::Rules::open1602();
        sim::Fleet fleet(g.world, g.buildings, g.figures, fleet_rules);
        REQUIRE(engine.home_supply_route(g.p, ship, g.town()));
        Result r;
        std::uint32_t loaded = 0;
        constexpr auto step = sim::Simulation::kTickMs;
        for (std::uint32_t ms = step; ms <= 15U * 60000U; ms += step) {
            g.world.set_time_ms(ms);
            fleet.tick(step);
            if (ms % 1000 != 0) {
                continue;
            }
            const std::uint32_t t = ms / 1000;
            if (t <= 120) {
                loaded = std::max(loaded, ship.load(GoodsTown::kGoods[0]));
                REQUIRE((t < 120 || ship.route.active));  // still on its way
            }
            bool empty = false;
            for (const auto w : GoodsTown::kGoods) {
                const std::uint32_t use = SupplyTest::demand(engine, g.town(), w);
                const std::uint32_t now = use * t / 60 - use * (t - 1) / 60;
                empty = empty || g.town().goods[w] < now;
                g.town().goods[w] -= std::min<std::uint32_t>(g.town().goods[w], now);
            }
            r.dry += empty ? 1U : 0U;
            if (t % 5 == 0) {
                const unsigned open = g.bids(engine);
                r.bids = t == first ? open : r.bids;
                if (!ship.route.active) {
                    engine.home_supply_route(g.p, ship, g.town());
                }
            }
            if (t == first || t == 600) {
                for (const auto w : GoodsTown::kGoods) {
                    const auto* trade = g.town().trade_of(w);
                    if (trade != nullptr && trade->buy) {
                        g.town().goods[w] = std::max(g.town().goods[w], trade->limit);
                    }
                }
            }
        }
        CHECK(loaded == 10 * kTon);
        return r;
    };
    const auto call = play(199, 120);
    CHECK(call.bids == 2);
    CHECK(call.dry == 0);
    CHECK(play(199, 600).dry != 0);   // the town lives on that call
    const auto poor = play(14, 120);  // nothing to spare in the colony: never a reason to wait
    CHECK(poor.bids == 2);
    CHECK(poor.dry == 0);
}

TEST_CASE("ai: an Industrialist's urgent cloth sails direct, and an empty ship brings none") {
    using namespace sim::ai;
    constexpr auto cloth = assets::ware::kCloth;
    const auto game = [&](std::uint8_t who) {
        ReliefGame g(who, 0, 100);
        assets::ResidentClass people;
        people.needs.push_back({cloth, 20});
        g.buildings.set_resident_classes({people});
        for (const auto island : {std::uint16_t{1}, g.west, g.south}) {
            g.at(island).ensure_ware(cloth);
            g.at(island).ensure_ware(g.buildings.materials().tools);
        }
        g.at(1).goods[cloth] = 45 * kTon;
        return g;
    };
    // Whether the run for the capital's cloth also calls at the western port for tools.
    const auto detour = [&](std::uint8_t who, std::uint32_t held) {
        auto g = game(who);
        g.p.home_island = g.south;
        g.at(g.west).goods[g.buildings.materials().tools] = 60 * kTon;
        g.at(g.south).goods[g.buildings.materials().tools] = 9 * kTon;
        g.at(g.south).goods[cloth] = held * kTon;
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        State state;
        Engine engine(s, state);
        auto& ship = g.world.ships().front();
        REQUIRE(engine.home_supply_route(g.p, ship, g.at(g.south)));
        REQUIRE(ship.route.stops[0].entries[1].ware == cloth);
        return ship.route.stops[1].target == sim::Target::city_of(g.west, 0);
    };
    CHECK(detour(character::kSettler, 0));
    CHECK(!detour(character::kIndustrialist, 0));
    CHECK(detour(character::kIndustrialist, 9));  // lasts through the way round

    // A ship whose pickup failed heads for the capital with nothing aboard.
    for (const auto who : {character::kIndustrialist, character::kSettler}) {
        auto g = game(who);
        g.add_ship(kComputer, 88, 40);
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules::open1602());
        g.enlarge();
        State state;
        Engine engine(s, state);
        auto& empty = g.world.ships().front();
        REQUIRE(engine.home_supply_route(g.p, empty, g.at(g.south)));
        CHECK(engine.supply_need(g.p, g.at(g.south), cloth) != 0);
        empty.route.current = 1;
        CHECK((engine.supply_need(g.p, g.at(g.south), cloth) == 0) == (who == character::kIndustrialist));
        empty.cargo[0] = {cloth, 20 * kTon};
        CHECK(engine.supply_need(g.p, g.at(g.south), cloth) != 0);
    }
}

TEST_CASE("ai: the computer switches its workshops by their switch first, as the original") {
    // A toolsmith and a weaving mill, both out of raw material for five cycles (Maxnorohst 5).
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 20990\n  Gfx: 100\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Maxlager: 4\n    Maxnorohst: 5\n    Ware: 22\n    Rohstoff: 10\n"
        "    Rohmenge: 1\n    Prodmenge: 1\n    Interval: 20\n  EndObj\n"
        "  @Nummer: 14\n  Id: 20991\n  Gfx: 101\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Maxlager: 4\n    Maxnorohst: 5\n    Ware: 19\n    Rohstoff: 4\n"
        "    Rohmenge: 1\n    Prodmenge: 1\n    Interval: 20\n  EndObj\n");
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s);
    sim::City* city = nullptr;
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            city = g.world.city(c.island, c.index);
        }
    }
    REQUIRE(city != nullptr);
    sim::IslandMap& map = g.world.island(city->island).map;
    // Two free tiles of the city's ground.
    std::vector<std::pair<std::int32_t, std::int32_t>> free;
    for (std::uint32_t y = 0; y < 50 && free.size() < 2; ++y) {
        for (std::uint32_t x = 0; x < 46 && free.size() < 2; ++x) {
            const sim::MapCell& cell = map.top(x, y);
            if (cell.city == city->index && cell.owner == kComputer &&
                g.buildings.by_sprite(cell.sprite) == g.buildings.by_id(kGround)) {
                free.emplace_back(static_cast<std::int32_t>(x), static_cast<std::int32_t>(y));
            }
        }
    }
    REQUIRE(free.size() == 2);
    const auto put = [&](std::uint32_t id, std::pair<std::int32_t, std::int32_t> at, bool enabled) {
        REQUIRE(map.build(*g.buildings.by_id(id), at.first, at.second, 0, 0, kComputer, city->index).ok());
        sim::Production p;
        p.island = city->island;
        p.x = static_cast<std::uint16_t>(at.first);
        p.y = static_cast<std::uint16_t>(at.second);
        p.enabled = enabled;
        p.idle_cycles = 5;
        g.world.set_production(p);
        return *g.world.production_index(p.island, p.x, p.y);
    };
    const std::uint32_t smith = put(20990, free[0], false);  // switched off while it was starved
    const std::uint32_t mill = put(20991, free[1], true);    // still on
    constexpr std::uint32_t kTon = sim::kStockUnitsPerTon;
    city->goods.resize(std::max<std::size_t>(city->goods.size(), 25));
    city->goods[10] = 5 * kTon;  // iron
    city->goods[22] = 0;         // tools
    city->goods[4] = 10 * kTon;  // wool

    // The off toolsmith comes on: its idle count belongs to the time it was on. The starved mill
    // goes off although it has wool, and on again at a later refresh, which clears its count.
    bool smith_on = false;
    bool mill_off = false;
    bool mill_back = false;
    run_until(s, 60'000, [&] {
        city->goods[10] = 5 * kTon;
        city->goods[22] = 0;
        city->goods[4] = 10 * kTon;
        const auto& prods = g.world.productions();
        smith_on = smith_on || prods[smith].enabled;
        mill_off = mill_off || !prods[mill].enabled;
        mill_back = mill_back || (mill_off && prods[mill].enabled);
        return smith_on && mill_back;
    });
    CHECK(smith_on);
    CHECK(mill_off);
    CHECK(mill_back);

    // At 40 t of tools the toolsmith goes off, starved or not, and stays off.
    bool smith_off = false;
    run_until(s, 60'000, [&] {
        city->goods[22] = 40 * kTon;
        smith_off = !g.world.productions()[smith].enabled;
        return smith_off;
    });
    CHECK(smith_off);
    run(s, 20'000);
    CHECK(!g.world.productions()[smith].enabled);
}

TEST_CASE("ai: a computer's Kontor never asks visiting ships for more than its storage room") {
    // A Kontor of 8 t room that buys four wares: the bricks the computer wants (10 t, plus a
    // quarter) would not fit. Ships may not sell beyond the room, so the limit stays at it.
    Game g;
    g.buildings = make_buildings({}, "    Maxlager: 8\n    Maxware: 4, 4\n");
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s);
    sim::City* city = nullptr;
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            city = g.world.city(c.island, c.index);
        }
    }
    REQUIRE(city != nullptr);
    const std::uint8_t bricks = g.buildings.materials().bricks;
    REQUIRE(g.world.goods().is_trade(bricks));
    constexpr std::uint32_t kTon = sim::kStockUnitsPerTon;
    REQUIRE(run_until(s, 120'000, [&] {
        const sim::City::Trade* t = city->trade_of(bricks);
        return city->capacity != 0 && t != nullptr && t->buy;
    }));
    CHECK(city->capacity == 8 * kTon);
    CHECK(city->trade_of(bricks)->limit == city->capacity);
}

TEST_CASE("ai: a colony moves its Kontor up to the computer's best one when that is of use") {
    // The computer's city on the big island is made a colony (balance: too little land for more);
    // its other city on the islet has a Kontor II. The colony's Kontor follows when a good fills its
    // warehouse or the computer is rich; the original's computers move up only the main city's.
    struct Case {
        std::int32_t money = 10'000;
        bool full = false;     ///< a good fills the colony's warehouse
        bool other_ii = true;  ///< the other city has a Kontor II (else a Kontor I)
        bool classic = false;
    };
    static constexpr std::uint32_t kKontor2 = 22103;
    const auto moved_up = [](const Case& k) {
        Game g;
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 22103\n  Kind: 35\n  Gfx: 30\n  Size: 2, 3\n  Strandflg: 1\n  PlaceFlg: 1\n"
            "  KreuzBase: 12\n  Ausbauflg: 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Radius: 8\n    Maxlager: 50\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Werkzeug: 2\n    Holz: 6\n    Money: 300\n  EndObj\n");
        sim::Balance balance;
        balance.ai_colony_below_land = 1'000'000;
        g.world.set_balance(balance);
        sim::Rules rules;
        rules.bugs.classic_ai = k.classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s);
        sim::City* colony = nullptr;
        for (const sim::City& c : g.world.cities()) {
            if (c.owner == kComputer) {
                colony = g.world.city(c.island, c.index);
            }
        }
        REQUIRE(colony != nullptr);
        REQUIRE(colony->warehouse_x.has_value());
        const std::uint16_t colony_island = colony->island;
        const std::uint8_t colony_index = colony->index;
        const std::uint32_t kx = *colony->warehouse_x;
        const std::uint32_t ky = *colony->warehouse_y;

        // The other city: a Kontor on the islet (island 0).
        const std::uint32_t other_kontor = k.other_ii ? kKontor2 : kKontor;
        REQUIRE(g.world.island(0).map.place(*g.buildings.by_id(other_kontor), 0, 0, 0, 0, kComputer, 0).ok());
        sim::City other;
        other.island = 0;
        other.index = 0;
        other.owner = kComputer;
        other.warehouse_x = 0;
        other.warehouse_y = 0;
        g.world.add_city(other);

        // The colony has the materials; the computer has `money`.
        colony = g.world.city(colony_island, colony_index);
        const auto& m = g.buildings.materials();
        constexpr std::uint32_t kTon = sim::kStockUnitsPerTon;
        for (const std::uint8_t w : {m.tools, m.wood}) {
            colony->ensure_ware(w);
            colony->goods[w] = 10 * kTon;
        }
        g.world.player(kComputer)->money = k.money;
        const auto level = [&] {
            const sim::City* c = g.world.city(colony_island, colony_index);
            const assets::BuildingType* b = g.buildings.by_sprite(g.world.island(c->island).map.top(kx, ky).sprite);
            return b != nullptr ? b->id : 0U;
        };
        // Held before every tick: the computer's own goods would fill the warehouse too.
        const auto hold = [&] {
            sim::City* c = g.world.city(colony_island, colony_index);
            for (std::uint32_t& stock : c->goods) {
                stock = std::min(stock, c->capacity / 2);  // room enough for every good
            }
            if (k.full) {
                c->goods[m.wood] = c->capacity;  // the woodcutters fill the warehouse
            }
            g.world.player(kComputer)->money = k.money;
        };
        hold();
        return run_until(s, 180'000, [&] {
            hold();
            return level() == kKontor2;
        });
    };
    const auto with = [](auto&& change) {
        Case k;
        change(k);
        return k;
    };
    CHECK(moved_up(Case{}));                                                 // a rich computer
    CHECK(!moved_up(with([](Case& k) { k.money = 5'000; })));                // not so rich, room enough
    CHECK(moved_up(with([](Case& k) { k.money = 5'000, k.full = true; })));  // not so rich, the warehouse full
    CHECK(!moved_up(with([](Case& k) { k.other_ii = false; })));             // no better Kontor to follow
    CHECK(!moved_up(with([](Case& k) { k.classic = true; })));               // the original's computers
}

TEST_CASE("ai: a city without wood and woodcutter builds a woodcutter before what waits for wood (issue 1044)") {
    // Its Kontor razed, no market and no wood left, and no trader sells any: the ruin's cart still
    // fetches, so a woodcutter, which takes tools only, brings the wood for the new Kontor. The
    // fisher, which waits for wood, stands before the woodcutter in a founded city's order.
    const auto woodcutters = [](bool razed, std::uint32_t wood, std::uint32_t tools) {
        Game g;
        g.buildings = make_buildings(
            // Woodcutter, market, fisher, the razed Kontor.
            "  @Nummer: 13\n  Id: 20701\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 23\n    Rohstoff: 53\n    Rohmenge: 1\n"
            "    Prodmenge: 1\n    Maxlager: 4\n    Interval: 20\n    Radius: 3\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Werkzeug: 2\n    Money: 50\n  EndObj\n"
            "  @Nummer: 14\n  Id: 20809\n  Kind: 14\n  Gfx: 40\n  Size: 4, 3\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 16\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Werkzeug: 4\n    Holz: 10\n    Money: 200\n  EndObj\n"
            "  @Nummer: 15\n  Id: 21051\n  Kind: 14\n  Gfx: 60\n  Size: 1, 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 4\n    Ware: 14\n    Rohstoff: 57\n    Radius: 5\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Werkzeug: 3\n    Holz: 5\n    Money: 100\n  EndObj\n"
            "  @Nummer: 16\n  Id: 22121\n  Kind: 35\n  Gfx: 70\n  Size: 2, 3\n  Strandflg: 1\n  PlaceFlg: 1\n"
            "  KreuzBase: 12\n  Destroyflg: 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Radius: 8\n    Maxlager: 20\n    Maxware: 1, 3\n  EndObj\n"
            "  @Nummer: 17\n  Id: 20605\n  Kind: 14\n  Gfx: 80\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 0\n    Radius: 6\n  EndObj\n");
        for (const std::uint32_t id : {kKontor, std::uint32_t{22121}, std::uint32_t{20809}}) {
            g.buildings.by_id(id)->ware = sim::ware::kAll;
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s, 0);
        sim::City* city = nullptr;
        for (const sim::City& c : g.world.cities()) {
            city = c.owner == kComputer ? g.world.city(c.island, c.index) : city;
        }
        REQUIRE(city != nullptr);
        const auto& m = g.buildings.materials();
        city->ensure_ware(std::max(m.wood, m.tools));
        city->goods[m.tools] = 0;  // only its first roads
        run(s, 10'000);
        sim::IslandMap& map = g.world.island(1).map;
        if (razed) {
            const sim::MapCell k = map.top(*city->warehouse_x, *city->warehouse_y);
            REQUIRE(map.place(*g.buildings.by_id(22121), *city->warehouse_x, *city->warehouse_y, k.rotation, 0,
                              kComputer, city->index)
                        .ok());
            // Somebody still lives there, so the razed city is not given up.
            REQUIRE(map.place(*g.buildings.by_id(20605), 30, 22, 0, 0, kComputer, city->index).ok());
            sim::House home;
            home.island = 1;
            home.x = 30;
            home.y = 22;
            home.city = city->index;
            home.inhabitants64 = 4 * 64;
            g.world.add_house(home);
        }
        const auto count = [&] {
            std::size_t n = 0;
            for (const sim::Production& p : g.world.productions()) {
                const assets::BuildingType* b =
                    p.used && p.island == 1 ? g.buildings.by_sprite(map.top(p.x, p.y).sprite) : nullptr;
                n += b != nullptr && b->id == 20701 ? 1 : 0;
            }
            return n;
        };
        REQUIRE(count() == 0);
        (void)run_until(s, 180'000, [&] {
            city->goods[m.wood] = wood * 32;  // no trader brings any
            city->goods[m.tools] = tools * 32;
            return count() != 0;
        });
        return count();
    };
    CHECK(woodcutters(true, 0, 3) == 1);
    CHECK(woodcutters(false, 0, 3) == 1);
    // With wood enough for the new Kontor its last tools are kept for it.
    CHECK(woodcutters(true, 5, 2) == 0);
}

TEST_CASE("ai: a farm leaves the trees of the city's woodcutter standing (S-122)") {
    // A woodcutter in the wood west of the Kontor and a tobacco plantation next to it, both on the
    // road the computer lays from its Kontor. The original plants the tobacco over the woodcutter's
    // trees; the woodcutter then lacks trees and its fields go round. Pastures do the same with
    // their grass. Open1602's improved computer still fells as many of them as the plantation lacks
    // fields (14), nearest first: trees amid the fields keep the farmer from the fields behind them
    // (feedback 19).
    // Feedback 22: no more than the woodcutter spares of the 14 trees it needs; with a few trees
    // only, the new fields felled them all and the woodcutter stood amid fields.
    const auto fields_in_reach = [](bool sparse, std::size_t& trees) {
        Game g;
        g.buildings = make_buildings(
            // Woodcutter, tobacco plantation, a tobacco field growing and ripe.
            "  @Nummer: 13\n  Id: 20701\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 23\n    Rohstoff: 53\n    Rohmenge: 1\n"
            "    Prodmenge: 1\n    Maxlager: 4\n    Interval: 20\n    Radius: 5\n  EndObj\n"
            "  @Nummer: 14\n  Id: 20702\n  Kind: 14\n  Gfx: 40\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 6\n    Rohstoff: 46\n    Rohmenge: 1\n"
            "    Prodmenge: 1\n    Maxlager: 4\n    Interval: 20\n    Radius: 4\n  EndObj\n"
            "  @Nummer: 15\n  Id: 20703\n  Kind: 10\n  Gfx: 50\n  Size: 1, 1\n  AnimAnz: 4\n  AnimAdd: 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 10\n    Interval: 160\n  EndObj\n"
            "  @Nummer: 16\n  Id: 20704\n  Kind: 10\n  Gfx: 54\n  Size: 1, 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 46\n  EndObj\n");
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s, 5'000);  // the Kontor at 44,16, a road west along row 17
        if (sparse) {
            // 24 trees left in the wood, in reach of both: three rows north of the road.
            sim::IslandMap& m = g.world.island(1).map;
            for (std::uint32_t y = 0; y < 50; ++y) {
                for (std::uint32_t x = 32; x <= 43; ++x) {
                    const sim::MapCell c = m.top(x, y);
                    const assets::BuildingType* b = c.empty() ? nullptr : g.buildings.by_sprite(c.sprite);
                    if (b != nullptr && b->id == kTree && !(x >= 36 && y >= 14 && y <= 16)) {
                        REQUIRE(m.place(*g.buildings.by_id(kGround), static_cast<std::int32_t>(x),
                                        static_cast<std::int32_t>(y), 0, 0, c.owner, c.city)
                                    .ok());
                    }
                }
            }
        }
        sim::BuildOrder order;
        order.player = kComputer;
        order.island = 1;
        order.items = {{20701, 37, 18, 0, 0}, {20702, 40, 18, 0, 0}};
        const sim::BuildPlan plan = sim::execute_build(g.world, g.buildings, order, {}, nullptr);
        REQUIRE(plan.placed == 2);
        run(s, 30'000);
        const sim::IslandMap& map = g.world.islands()[1].map;
        const std::vector<std::uint8_t>& circle = sim::circle_table(5);
        std::size_t fields = 0;
        for (std::int32_t y = 18 - 5; y <= 19 + 5; ++y) {
            for (std::int32_t x = 37 - 5; x <= 38 + 5; ++x) {
                const std::int32_t dx = std::max({37 - x, 0, x - 38});
                const std::int32_t dy = std::max({18 - y, 0, y - 19});
                const sim::MapCell& c = map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
                const assets::BuildingType* b = c.empty() ? nullptr : g.buildings.by_sprite(c.sprite);
                if (dx <= circle[static_cast<std::size_t>(dy)] && b != nullptr && (b->id == 20703 || b->id == 20704)) {
                    ++fields;
                }
                if (dx <= circle[static_cast<std::size_t>(dy)] && b != nullptr && b->id == kTree) {
                    ++trees;
                }
            }
        }
        return fields;
    };
    std::size_t trees = 0;
    const std::size_t fields = fields_in_reach(false, trees);
    CHECK(fields > 0);
    CHECK(fields <= 14);  // the original plants 39 of them at once
    trees = 0;
    (void)fields_in_reach(true, trees);
    CHECK(trees >= 14);
}

TEST_CASE("ai: a pasture demolishes the trees of its catchment as the key \"plant all farm fields\" does") {
    // Feedback 21, K1: the computers' sheep and cattle farms stood in the wood. Since feedback 19
    // their grass only went where the island's ground beneath grows grass, and the island's own
    // forest has none beneath it (its loader puts the forest in the ground layer), so the trees
    // stayed and the animals had nothing to graze; the original's computers plant meadow over them.
    // Improved computers now demolish them as the key F does, as a player would by hand (the felled
    // forest leaves meadow), the trees of the city's own woodcutter only as far as the pasture lacks
    // grass.
    const auto trees_left = [](bool woodcutter, sim::Rules rules) {
        Game g;
        g.buildings = make_buildings(
            // A cattle farm grazing grass (52) within 3 tiles, a woodcutter, and the meadow.
            "  @Nummer: 13\n  Id: 20597\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 4\n    Ware: 9\n    Rohstoff: 52\n    Rohmenge: 1\n"
            "    Prodmenge: 1\n    Maxlager: 4\n    Interval: 20\n    Radius: 3\n  EndObj\n"
            "  @Nummer: 14\n  Id: 20701\n  Kind: 14\n  Gfx: 40\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 23\n    Rohstoff: 53\n    Rohmenge: 1\n"
            "    Prodmenge: 1\n    Maxlager: 4\n    Interval: 20\n    Radius: 5\n  EndObj\n"
            "  @Nummer: 15\n  Id: 22722\n  Kind: 11\n  Gfx: 50\n  Size: 1, 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 52\n  EndObj\n");
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s, 5'000);  // the Kontor at 44,16, a road west along row 17
        sim::BuildOrder order;
        order.player = kComputer;
        order.island = 1;
        order.items = {{20597, 40, 18, 0, 0}};
        if (woodcutter) {
            order.items.push_back({20701, 37, 18, 0, 0});
        }
        REQUIRE(sim::execute_build(g.world, g.buildings, order, {}, nullptr).placed == order.items.size());
        run(s, 60'000);
        const sim::IslandMap& map = g.world.islands()[1].map;
        const sim::Catchment area = sim::catchment_of(*g.buildings.by_id(20597), 0, {40, 18});
        const std::vector<std::uint8_t>& half = sim::circle_table(static_cast<std::uint8_t>(area.radius));
        std::size_t trees = 0;
        for (std::int32_t y = area.min().y; y < area.min().y + static_cast<std::int32_t>(area.height()); ++y) {
            for (std::int32_t x = area.min().x; x < area.min().x + static_cast<std::int32_t>(area.width()); ++x) {
                std::int32_t dx = x - area.centre.x;
                std::int32_t dy = y - area.centre.y;
                dx = dx > 0 ? dx - area.parity_x : -dx;
                dy = dy > 0 ? dy - area.parity_y : -dy;
                if (dy > area.radius || dx > half[static_cast<std::size_t>(dy)]) {
                    continue;
                }
                const sim::MapCell& c = map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
                const assets::BuildingType* b = c.empty() ? nullptr : g.buildings.by_sprite(c.sprite);
                if (b != nullptr && b->id == kTree) {
                    ++trees;
                }
            }
        }
        return trees;
    };
    CHECK(trees_left(false, sim::Rules{}) == 0);
    // Beside a woodcutter it fells no more of the woodcutter's trees than it lacks grass (14).
    CHECK(trees_left(true, sim::Rules{}) > 0);
}

TEST_CASE("ai: a woodcutter takes no meadow a pasture of its city needs") {
    // Feedback 21: a woodcutter and a pasture of one city sharing ground, both short of fields,
    // played ping-pong: each sweep the woodcutter planted trees on the pasture's meadow and the
    // pasture felled them again, the woodcutter paying for every tree. The woodcutter yields
    // (Merlin, 2026-12-07): it plants on the pasture's meadow only what the pasture has to spare.
    // Returns the trees planted and the trees felled in the pasture's reach; with `strip` the
    // pasture's reach is bare but for a strip of meadow too small for it, else all meadow.
    struct Count {
        std::size_t planted = 0;
        std::size_t felled = 0;
    };
    const auto play = [](bool strip_only) {
        Game g;
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 20597\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 4\n    Ware: 9\n    Rohstoff: 52\n    Rohmenge: 1\n"
            "    Prodmenge: 1\n    Maxlager: 4\n    Interval: 20\n    Radius: 3\n  EndObj\n"
            "  @Nummer: 14\n  Id: 20701\n  Kind: 14\n  Gfx: 40\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 23\n    Rohstoff: 53\n    Rohmenge: 1\n"
            "    Prodmenge: 1\n    Maxlager: 4\n    Interval: 20\n    Radius: 5\n  EndObj\n"
            "  @Nummer: 15\n  Id: 22722\n  Kind: 11\n  Gfx: 50\n  Size: 1, 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 52\n  EndObj\n");
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules{});
        found_city(g, s, 5'000);  // the Kontor at 44,16, a road west along row 17
        sim::BuildOrder order;
        order.player = kComputer;
        order.island = 1;
        order.items = {{20597, 40, 18, 0, 0}, {20701, 37, 18, 0, 0}};
        REQUIRE(sim::execute_build(g.world, g.buildings, order, {}, nullptr).placed == 2);
        sim::BuildOrder road;
        road.player = kComputer;
        road.island = 1;
        for (std::int32_t x = 36; x <= 43; ++x) {
            road.items.push_back({20411, x, 17, 0, 0});
        }
        (void)sim::execute_build(g.world, g.buildings, road, {}, nullptr);
        (void)s.take_construction_events();
        const sim::Catchment area = sim::catchment_of(*g.buildings.by_id(20597), 0, {40, 18});
        const std::vector<std::uint8_t>& half = sim::circle_table(static_cast<std::uint8_t>(area.radius));
        const auto grazed = [&](std::int32_t x, std::int32_t y) {
            std::int32_t dx = x - area.centre.x;
            std::int32_t dy = y - area.centre.y;
            dx = dx > 0 ? dx - area.parity_x : -dx;
            dy = dy > 0 ? dy - area.parity_y : -dy;
            return dy <= area.radius && dx <= half[static_cast<std::size_t>(dy)];
        };
        // The wood is cut down to meadow: no tree for the woodcutter.
        sim::IslandMap& map = g.world.island(1).map;
        const auto gfx = [&](std::uint32_t id) { return static_cast<std::uint16_t>(g.buildings.by_id(id)->gfx); };
        for (std::uint32_t y = 0; y < 50; ++y) {
            for (std::uint32_t x = 25; x <= 45; ++x) {
                const assets::BuildingType* b = g.buildings.by_sprite(map.top(x, y).sprite);
                if (b != nullptr && b->id == kTree) {
                    const bool strip =
                        !strip_only || ((x == 38 || x == 39) && (y <= 16 || y >= 20) && y >= 14 && y <= 22);
                    const auto at = static_cast<std::int32_t>(x);
                    const auto row = static_cast<std::int32_t>(y);
                    map.set_sprite(x, y, gfx(strip || !grazed(at, row) ? 22722 : kGround));
                }
            }
        }
        Count count;
        for (int i = 0; i < 12; ++i) {
            run(s, 10'000);
            for (const auto& e : s.take_construction_events()) {
                if (e.island != 1 || e.type == nullptr || e.type->kind != sim::kind::kForest || !grazed(e.x, e.y)) {
                    continue;
                }
                count.planted += e.kind == sim::ConstructionEvent::Kind::Placed ? 1 : 0;
                count.felled += e.kind == sim::ConstructionEvent::Kind::Removed ? 1 : 0;
            }
        }
        return count;
    };
    // Too little meadow: the woodcutter plants none of it.
    CHECK(play(true).planted == 0);
    // Meadow to spare: the woodcutter takes some, never so much that the pasture fells it again.
    const Count spare = play(false);
    CHECK(spare.planted > 0);
    CHECK(spare.felled == 0);
}

TEST_CASE("ai: a farm without room for its fields moves where moving is allowed (Rules::moving)") {
    // A tobacco plantation by the Kontor's road, the wood in its reach flooded: the sweep finds no
    // room for its fields, the wood north of the road has it. Improved computers move it to a site of their farm task;
    // where moving is off they pull it down as the original's do.
    const auto plantations = [](sim::Moving moving) {
        Game g;
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 20702\n  Kind: 14\n  Gfx: 40\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 6\n    Rohstoff: 46\n    Rohmenge: 1\n"
            "    Prodmenge: 1\n    Maxlager: 4\n    Interval: 20\n    Radius: 4\n  EndObj\n"
            "  @Nummer: 14\n  Id: 20703\n  Kind: 10\n  Gfx: 50\n  Size: 1, 1\n  AnimAnz: 4\n  AnimAdd: 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 10\n    Interval: 160\n  EndObj\n"
            "  @Nummer: 15\n  Id: 20704\n  Kind: 10\n  Gfx: 54\n  Size: 1, 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 46\n  EndObj\n");
        g.buildings.by_id(kKontor)->ware = sim::kAllWares;  // farms are placed near a market or Kontor
        sim::Rules rules;
        rules.moving = moving;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s, 5'000);  // the Kontor at 44,16, a road west along row 17
        sim::BuildOrder order;
        order.player = kComputer;
        order.island = 1;
        order.items = {{20702, 41, 18, 0, 0}};
        REQUIRE(sim::execute_build(g.world, g.buildings, order, {}, nullptr).placed == 1);
        sim::IslandMap& map = g.world.island(1).map;
        for (std::uint32_t y = 16; y <= 23; ++y) {
            for (std::uint32_t x = 37; x <= 45; ++x) {
                const assets::BuildingType* b = g.buildings.by_sprite(map.top(x, y).sprite);
                if (b == g.buildings.by_id(kTree)) {
                    map.set_sprite(x, y, static_cast<std::uint16_t>(g.buildings.by_id(kSea)->gfx));
                }
            }
        }
        std::vector<sim::TilePos> found;
        run_until(s, 600'000, [&] {
            found.clear();
            for (std::uint32_t y = 0; y < map.height(); ++y) {
                for (std::uint32_t x = 0; x < map.width(); ++x) {
                    const sim::TilePos at{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)};
                    const auto b = sim::building_at(g.world, g.buildings, 1, at);
                    if (b && b->type->id == 20702 && b->origin.x == at.x && b->origin.y == at.y) {
                        found.push_back(at);
                    }
                }
            }
            return found.size() != 1 || found.front().x != 41 || found.front().y != 18;
        });
        return found;
    };
    const std::vector<sim::TilePos> moved = plantations(sim::Moving::Free);
    REQUIRE(moved.size() == 1);
    CHECK(moved.front().y < 16);  // in the wood north of the road
    CHECK(plantations(sim::Moving::Off).empty());
}

TEST_CASE("ai: a computer that finds no island for its city gives its ship to the pirates and leaves") {
    // The big island under water: only the rock is left, too small for a colony (root task
    // Ship op 5 with value 5, then the players' check retires the computer).
    Game g;
    add_pirates(g);
    constexpr sim::PlayerId kPirates = 4;
    sim::IslandMap& map = g.world.island(1).map;
    for (std::uint32_t y = 0; y < map.height(); ++y) {
        for (std::uint32_t x = 0; x < map.width(); ++x) {
            map.set_sprite(x, y, static_cast<std::uint16_t>(g.buildings.by_id(kSea)->gfx));
        }
    }
    sim::Simulation s(g.world, g.buildings, g.figures);
    const std::uint32_t ship = g.world.ships().front().id;
    REQUIRE(run_until(s, 3'600'000, [&] { return g.world.ship(ship)->owner != kComputer; }));
    CHECK(g.world.ship(ship)->owner == kPirates);
    CHECK(g.cities_of(kComputer) == 0);
    run(s, 6'000);  // the players' check every 5 s
    CHECK(!g.world.players()[kComputer].active());
}

TEST_CASE("ai: the pirates' nest offers its goods every 42 s without any food (task 5)") {
    // A nest with a pirate Kontor of 6 wares, loot but no food, and a pirate ship at sea.
    Game g(false);
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 22990\n  Kind: 35\n  Gfx: 120\n  Size: 2, 3\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Maxware: 6\n    Maxlager: 30\n  EndObj\n");
    add_pirates(g);
    constexpr sim::PlayerId kPirates = 4;
    g.world.player(kHuman)->infra_mask |= 1U << 24;  // citizens: the pirates may sail
    REQUIRE(g.world.island(1).map.build(*g.buildings.by_id(22990), 44, 10, 0, 0, kPirates, 0).ok());
    sim::City nest;
    nest.island = 1;
    nest.index = 0;
    nest.owner = kPirates;
    nest.warehouse_x = 44;
    nest.warehouse_y = 10;
    nest.capacity = 30 * 32;
    nest.ensure_ware(24);
    nest.trade.resize(25);
    nest.goods[assets::ware::kJewellery] = 5 * 32;
    nest.goods[assets::ware::kTools] = 10 * 32;
    g.world.add_city(nest);
    g.add_ship(kPirates, 86, 45);
    sim::Simulation s(g.world, g.buildings, g.figures);
    const auto offered = [&] {
        const sim::City* c = g.world.city(1, 0);
        return c->trade[assets::ware::kJewellery].sell && c->trade[assets::ware::kTools].sell;
    };
    run(s, 30'000);
    CHECK(!offered());  // not before 42 s
    REQUIRE(run_until(s, 60'000, offered));
    CHECK(g.world.city(1, 0)->trade[assets::ware::kJewellery].sell_price == 358);
    // Sold out, the next offer drops the ware.
    g.world.city(1, 0)->goods[assets::ware::kJewellery] = 0;
    REQUIRE(run_until(s, 60'000, [&] { return !g.world.city(1, 0)->trade[assets::ware::kJewellery].sell; }));
    CHECK(g.world.city(1, 0)->trade[assets::ware::kTools].sell);
}

TEST_CASE("ships: only a computer's ship can be given to the pirates") {
    Game g(false);
    add_pirates(g);
    const sim::Ship& mine = g.add_ship(kHuman, 80, 40);
    const std::uint32_t human_ship = mine.id;
    const std::uint32_t computer_ship = g.add_ship(kComputer, 86, 45).id;
    sim::Simulation s(g.world, g.buildings, g.figures);
    const auto give = [&](sim::PlayerId player, std::uint32_t ship) {
        sim::ShipCommand c;
        c.player = player;
        c.ship = ship;
        c.op = sim::ShipCommand::Op::ToPirates;
        return s.execute(c).accepted;
    };
    CHECK(!give(kHuman, human_ship));
    CHECK(!give(kHuman, computer_ship));  // not his
    CHECK(give(kComputer, computer_ship));
    CHECK(g.world.ship(computer_ship)->owner == 4);
}

TEST_CASE("ai: a computer short of ships buys one a player at peace offers (Rules::computers_buy_ships)") {
    // Open1602 (the History Edition's computers buy ships too): a ship at no more than its yard
    // price, if half the money is left. Not with the rule off (the original's), not from an enemy,
    // not at a price above the yard's.
    struct Case {
        bool rule = true;
        bool war = false;
        std::uint16_t factor = 96;
        bool bought = true;
    };
    for (const Case c :
         {Case{}, Case{false, false, 96, false}, Case{true, true, 96, false}, Case{true, false, 200, false}}) {
        Game g;
        sim::Rules rules;
        rules.computers_buy_ships = c.rule;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s);
        // The computer's only ship goes (to the human): with its city it wants one again.
        g.world.ships().front().owner = kHuman;
        sim::Ship& offered = g.add_ship(kHuman, 10, 80);
        offered.for_sale = true;
        offered.sale_factor = c.factor;
        const std::uint32_t id = offered.id;
        if (c.war) {
            g.world.diplomacy().relation(kHuman, kComputer).peace = sim::Treaty::None;
            g.world.diplomacy().relation(kComputer, kHuman).peace = sim::Treaty::None;
        }
        const std::int32_t human_money = g.world.player(kHuman)->money;
        const bool bought = run_until(s, 120'000, [&] { return g.world.ship(id)->owner == kComputer; });
        CHECK(bought == c.bought);
        if (bought) {
            CHECK(g.world.player(kHuman)->money == human_money + 1000 * c.factor / 128);
            CHECK(!g.world.ship(id)->for_sale);
        }
    }
    CHECK(!sim::Rules::original().computers_buy_ships);
}

TEST_CASE("ai: how many cities a computer founds, four as in the original or scaled to the world") {
    // Scaled (Open1602's default): the islands of more than the smallest size for each player who
    // plays, at least four, at most 6, 8, 10 or 12 by the difficulty.
    const auto limit = [](std::uint32_t islands, std::uint8_t difficulty, const sim::Rules& rules) {
        Game g(false);  // a big island and a rock: one island counts
        for (std::uint32_t i = 1; i < islands; ++i) {
            // The size counts by the header's 31 x 31 (961 tiles: more than the smallest size);
            // the tiles themselves lie in the open sea.
            sim::IslandMap map(1, 1);
            sim::WorldIsland island{assets::IslandHeader{}, std::move(map), i, 85};
            island.header.number = static_cast<std::uint8_t>(g.world.islands().size());
            island.header.width = 31;
            island.header.height = 31;
            REQUIRE(g.world.add_island(std::move(island)).ok());
        }
        sim::World::GameSettings settings = g.world.game_settings();
        settings.difficulty = difficulty;
        g.world.set_game_settings(settings);
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        return s.computers().city_limit();
    };
    const sim::Rules scaled;
    CHECK(scaled.computer_cities == sim::ComputerCities::Scaled);
    CHECK(limit(1, 3, scaled) == 4);   // few islands: as many as the original's
    CHECK(limit(10, 1, scaled) == 5);  // ten islands for two players
    CHECK(limit(30, 0, scaled) == 6);  // easy: six at most
    CHECK(limit(30, 1, scaled) == 8);
    CHECK(limit(30, 2, scaled) == 10);
    CHECK(limit(30, 3, scaled) == 12);  // hard: twelve
    CHECK(limit(20, 3, scaled) == 10);
    CHECK(sim::Rules::original().computer_cities == sim::ComputerCities::Original);
    CHECK(limit(30, 3, sim::Rules::original()) == 4);
}

TEST_CASE("ai: the aggressor founds up to 25 cities whatever the difficulty, still by the islands share") {
    const auto limit = [](std::uint32_t islands, std::uint8_t difficulty) {
        Game g(false);  // a big island and a rock: one island counts; two players
        for (std::uint32_t i = 1; i < islands; ++i) {
            sim::IslandMap map(1, 1);
            sim::WorldIsland island{assets::IslandHeader{}, std::move(map), i, 85};
            island.header.number = static_cast<std::uint8_t>(g.world.islands().size());
            island.header.width = 31;
            island.header.height = 31;
            REQUIRE(g.world.add_island(std::move(island)).ok());
        }
        sim::World::GameSettings settings = g.world.game_settings();
        settings.difficulty = difficulty;
        g.world.set_game_settings(settings);
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        const std::uint32_t others = engine.city_limit();
        return std::pair{engine.city_limit(true), others};
    };
    CHECK((limit(60, 0) == std::pair{25U, 6U}));  // 30 islands each: 25 on the easiest level too
    CHECK((limit(60, 3) == std::pair{25U, 12U}));
    CHECK((limit(40, 0) == std::pair{20U, 6U}));  // the islands share
    CHECK((limit(10, 1) == std::pair{5U, 5U}));
    CHECK((limit(1, 3) == std::pair{4U, 4U}));  // few islands: four
}

namespace {

/// Stone walls (a family of straight, curve, T and cross) and a gate, numbered on from the Kontor.
const std::string kWallRecords =
    "  @Nummer: 13\n  Id: 22501\n  Kind: 4\n  Gfx: 30\n  Size: 1, 1\n  KreuzBase: 13\n"
    "  Objekt: HAUS_BAUKOST\n    Money: 10\n    Ziegel: 1\n  EndObj\n"
    "  @Nummer: 14\n  Id: 22502\n  Kind: 4\n  Gfx: 31\n  Size: 1, 1\n  KreuzBase: 13\n"
    "  @Nummer: 15\n  Id: 22503\n  Kind: 4\n  Gfx: 32\n  Size: 1, 1\n  KreuzBase: 13\n"
    "  @Nummer: 16\n  Id: 22504\n  Kind: 4\n  Gfx: 33\n  Size: 1, 1\n  KreuzBase: 13\n"
    "  @Nummer: 17\n  Id: 20304\n  Kind: 3\n  Gfx: 34\n  Size: 1, 1\n"
    "  Objekt: HAUS_BAUKOST\n    Money: 20\n    Ziegel: 2\n  EndObj\n";

struct WallCount {
    std::size_t walls = 0;
    std::size_t gates = 0;
    std::size_t inner = 0;  ///< walls with all eight neighbours in the city
};

WallCount walls_of(const Game& g, const sim::City& city) {
    WallCount n;
    const sim::IslandMap& map = g.world.islands()[city.island].map;
    for (std::uint32_t y = 0; y < map.height(); ++y) {
        for (std::uint32_t x = 0; x < map.width(); ++x) {
            const sim::MapCell& c = map.top(x, y);
            const assets::BuildingType* b = c.empty() ? nullptr : g.buildings.by_sprite(c.sprite);
            if (b == nullptr || c.city != city.index) {
                continue;
            }
            if (b->kind == 3) {
                ++n.gates;
            }
            if (b->kind != 4) {
                continue;
            }
            ++n.walls;
            bool inside = true;
            for (std::int32_t dy = -1; dy <= 1; ++dy) {
                for (std::int32_t dx = -1; dx <= 1; ++dx) {
                    const auto nx = static_cast<std::int32_t>(x) + dx;
                    const auto ny = static_cast<std::int32_t>(y) + dy;
                    inside = inside && map.contains(nx, ny) &&
                             map.top(static_cast<std::uint32_t>(nx), static_cast<std::uint32_t>(ny)).city == city.index;
                }
            }
            n.inner += inside ? 1U : 0U;
        }
    }
    return n;
}

sim::City* computer_city(Game& g) {
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            return g.world.city(c.island, c.index);
        }
    }
    return nullptr;
}

}  // namespace

TEST_CASE("ai: a computer at war with the human walls in its city once it has the bricks and gold") {
    Game g(true, 50'000);
    g.buildings = make_buildings(kWallRecords);
    sim::Simulation s(g.world, g.buildings, g.figures);
    g.add_ship(kHuman, 5, 80);  // still in the game
    g.world.diplomacy().relation(kComputer, kHuman).peace = sim::Treaty::None;
    g.world.diplomacy().relation(kHuman, kComputer).peace = sim::Treaty::None;
    found_city(g, s);
    sim::City* city = computer_city(g);
    REQUIRE(city != nullptr);
    // No walls while the bricks are short: below 16 t at war.
    const std::uint8_t bricks = g.buildings.materials().bricks;
    city->ensure_ware(bricks);
    city->goods[bricks] = 15 * sim::kStockUnitsPerTon;
    run(s, 60'000);
    CHECK(walls_of(g, *city).walls == 0);
    // With enough of them the border goes up, a wall on every side of the city but none inside.
    g.world.player(kComputer)->money = 50'000;
    REQUIRE(run_until(s, 120'000, [&] {
        city->goods[bricks] = city->capacity;
        return walls_of(g, *city).walls >= 20;
    }));
    CHECK(walls_of(g, *city).inner == 0);
    CHECK(walls_of(g, *city).gates == 0);  // never at war
}

/// Whether the city has a wall at (x, y).
bool wall_at(const Game& g, const sim::City& city, std::uint32_t x, std::uint32_t y) {
    const sim::MapCell& c = g.world.islands()[city.island].map.top(x, y);
    const assets::BuildingType* b = c.empty() ? nullptr : g.buildings.by_sprite(c.sprite);
    return b != nullptr && b->kind == 4 && c.city == city.index;
}

TEST_CASE("ai: a computer at peace walls its coast and the border by free beach, not the inland border") {
    Game g(true, 50'000);
    g.buildings = make_buildings(kWallRecords);
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s);
    sim::City* city = computer_city(g);
    REQUIRE(city != nullptr);
    const std::uint8_t bricks = g.buildings.materials().bricks;
    city->ensure_ware(bricks);
    // Below the citizens nothing, whatever the bricks.
    city->goods[bricks] = 60 * sim::kStockUnitsPerTon;
    run(s, 30'000);
    CHECK(walls_of(g, *city).walls == 0);
    // With them, and more than 40 t of bricks.
    g.world.player(kComputer)->set_unlocked(25, true);
    run_until(s, 120'000, [&] {
        city->goods[bricks] = 60 * sim::kStockUnitsPerTon;
        return false;
    });
    CHECK(walls_of(g, *city).walls > 0);
    CHECK(wall_at(g, *city, 46, 12));  // the beach
    // The border inland (column 36) faces neither another city nor free beach.
    for (std::uint32_t y = 0; y < 50; ++y) {
        CHECK(!wall_at(g, *city, 36, y));
    }
}

namespace {

/// A coastal town at the citizens' level with 60 t of bricks, and what decides on its walls.
struct WallTown {
    std::int32_t gold = 13'000;
    std::int32_t costs = 0;  ///< running costs a minute, with no taxes against them
    std::int32_t sales = 0;  ///< gold a minute the trade figures show after a sale
    bool classic = false;
    std::function<void(Game&, sim::ai::AiPlayer&)> with = {};
};

/// How many walls and gates the town would order now.
std::size_t walls_wanted(const WallTown& town) {
    using namespace sim::ai;
    Game g(true, 50'000);
    g.buildings = make_buildings(kWallRecords);
    sim::Rules rules;
    rules.bugs.classic_ai = town.classic;
    sim::Simulation s(g.world, g.buildings, g.figures, rules);
    found_city(g, s);
    sim::City* city = computer_city(g);
    REQUIRE(city != nullptr);
    const std::uint8_t bricks = g.buildings.materials().bricks;
    city->ensure_ware(bricks);
    city->goods[bricks] = 60 * sim::kStockUnitsPerTon;
    g.buildings.by_id(kKontor)->running_cost = static_cast<std::uint32_t>(town.costs);
    sim::Player& pl = *g.world.player(kComputer);
    pl.set_unlocked(25, true);
    pl.money = town.gold;
    pl.sales = std::int64_t{480} * town.sales;
    pl.purchases = 0;
    State state;
    Engine engine(s, state);
    AiPlayer p;
    p.player = kComputer;
    p.has_city = true;
    p.island = city->island;
    p.city = city->index;
    if (town.with) {
        town.with(g, p);
    }
    REQUIRE(SupplyTest::net_income(engine, p) == -town.costs);
    return SupplyTest::wall_sites(engine, p);
}

}  // namespace

TEST_CASE("ai walls: at peace a computer that loses gold builds none, a single sale does not change it") {
    // A computer that put up 56 walls from one large sale was back in
    // debt five minutes later (docs/industrialist.md).
    CHECK(walls_wanted({.costs = 500}) == 0);
    CHECK(walls_wanted({.costs = 500, .sales = 600}) == 0);
    // An income that carries them, or gold for the whole horizon: walls.
    CHECK(walls_wanted({}) > 0);
    CHECK(walls_wanted({.gold = 50'000, .costs = 500}) > 0);
    // Purchases still count against the income.
    CHECK(walls_wanted({.sales = -500}) == 0);
    // Every improved computer, whatever its character.
    for (const auto c : {sim::ai::character::kTrader, sim::ai::character::kConqueror, sim::ai::character::kSettler,
                         sim::ai::character::kIndustrialist, sim::ai::character::kAggressor}) {
        const auto as = [c](Game&, sim::ai::AiPlayer& p) { p.strategy.character = c; };
        CHECK(walls_wanted({.costs = 500, .sales = 600, .with = as}) == 0);
        CHECK(walls_wanted({.with = as}) > 0);
    }
}

TEST_CASE("ai walls: at war or under attack the budget holds no wall back") {
    const auto losing = [](std::function<void(Game&, sim::ai::AiPlayer&)> with) {
        return walls_wanted({.costs = 500, .with = std::move(with)});
    };
    const auto war = [](Game& g, sim::PlayerId with) {
        g.world.diplomacy().relation(kComputer, with).peace = sim::Treaty::None;
        g.world.diplomacy().relation(with, kComputer).peace = sim::Treaty::None;
    };
    CHECK(losing([&](Game& g, auto&) {
              g.world.player(kHuman)->status = sim::PlayerStatus::Playing;  // it has no ship here
              war(g, kHuman);
          }) > 0);
    // Another computer, as long as it plays.
    for (const auto status : {sim::PlayerStatus::Playing, sim::PlayerStatus::Defeated}) {
        CHECK((losing([&](Game& g, auto&) {
                   sim::Player& other = *g.world.player(kTrader);
                   other = *g.world.player(kComputer);
                   other.status = status;
                   war(g, kTrader);
               }) > 0) == (status == sim::PlayerStatus::Playing));
    }
    // Pirates at war with everyone are no reason, an attack on the city is.
    const auto pirates = [&](Game& g) {
        sim::make_neutral(*g.world.player(kTrader), sim::faction::kPirates);
        war(g, kTrader);
    };
    CHECK(losing([&](Game& g, auto&) { pirates(g); }) == 0);
    CHECK(losing([&](Game& g, auto&) {
              pirates(g);
              computer_city(g)->last_attacked_ms = g.world.time_ms();
          }) > 0);
}

TEST_CASE("ai walls: a founding under way keeps its gold from them") {
    // 40 a minute over the 30 minutes and the cushion of five: 1,400. The colony keeps 3,000.
    const auto founding = [](Game&, sim::ai::AiPlayer& p) { p.settle.active = true; };
    CHECK(walls_wanted({.gold = 4'300, .costs = 40}) > 0);
    CHECK(walls_wanted({.gold = 4'300, .costs = 40, .with = founding}) == 0);
    // One wall (10) would fit, not all that a sweep may order at once.
    CHECK(walls_wanted({.gold = 4'420, .costs = 40, .with = founding}) == 0);
    CHECK(walls_wanted({.gold = 4'500, .costs = 40, .with = founding}) > 0);
}

TEST_CASE("ai walls: the original's computers and the pirates wall as before") {
    CHECK(walls_wanted({.costs = 500, .classic = true}) > 0);
    CHECK(walls_wanted({.costs = 500, .with = [](Game&, sim::ai::AiPlayer& p) { p.pirates = true; }}) > 0);
}

TEST_CASE("ai: a computer walls the sea's shore, not a lake's inside its island, the original's both") {
    for (const bool classic : {false, true}) {
        Game g(true, 50'000, true, 37);  // the lake's beach in column 36, in the city
        g.buildings = make_buildings(kWallRecords);
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s);
        sim::City* city = computer_city(g);
        REQUIRE(city != nullptr);
        const std::uint8_t bricks = g.buildings.materials().bricks;
        city->ensure_ware(bricks);
        g.world.player(kComputer)->set_unlocked(25, true);
        run_until(s, 240'000, [&] {
            city->goods[bricks] = 60 * sim::kStockUnitsPerTon;
            g.world.player(kComputer)->money = 50'000;
            return false;
        });
        CHECK(wall_at(g, *city, 46, 12));  // the sea's beach
        // The lake's beach inside the city, as the sea's is.
        const sim::IslandMap& map = g.world.islands()[city->island].map;
        std::uint32_t owned = 0;
        for (std::uint32_t y = 18; y <= 32; ++y) {
            owned += map.top(36, y).city == city->index ? 1U : 0U;
        }
        REQUIRE(owned > 0);
        std::uint32_t lake = 0;
        for (std::uint32_t y = 18; y <= 32; ++y) {
            lake += wall_at(g, *city, 36, y) ? 1U : 0U;
        }
        CHECK((lake > 0) == classic);
    }
}

TEST_CASE("ai: gallows nobody uses go before the gold runs out, not while there is plenty (issue 1045)") {
    // Its citizens gone after a raid, a computer kept paying for buildings until it was 10000 gold
    // in debt. The robbers a gallows keeps away come only to citizens and better.
    const auto stands = [](std::int32_t money, bool citizens, bool classic) {
        Game g(true, 50'000);
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 20841\n  Kind: 14\n  Gfx: 100\n  Size: 1, 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 25\n    Radius: 16\n    Kosten: 40, 40\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Money: 100\n  EndObj\n");
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s);
        sim::City* city = computer_city(g);
        REQUIRE(city != nullptr);
        sim::BuildOrder order;
        order.player = kComputer;
        order.island = city->island;
        order.items = {{20841, 40, 18, 0, 0}};
        REQUIRE(sim::execute_build(g.world, g.buildings, order, {}, nullptr).placed == 1);
        g.world.player(kComputer)->money = money;
        for (int k = 0; k < 6; ++k) {
            city->inhabitants = citizens ? std::vector<std::uint32_t>{0, 0, 10} : std::vector<std::uint32_t>{10};
            run(s, 10'000);
        }
        return g.buildings.by_sprite(g.world.islands()[city->island].map.top(40, 18).sprite)->id == 20841;
    };
    CHECK(!stands(1'000, false, false));  // gone within the hour at 40 a minute
    CHECK(stands(20'000, false, false));  // no hurry
    CHECK(stands(1'000, true, false));    // citizens live there
    CHECK(stands(1'000, false, true));    // the original's computers: as before
}

TEST_CASE("ai: an ore mine without a smelter yet and a ware that sells stay while the gold runs out") {
    // A growing city's ore mine was torn down before its smelter came, up to eight times a game, and
    // the tobacco it sold went off: neither had a use the computer saw.
    const auto producer = [](const char* ware, std::int32_t money, bool sold) {
        Game g(true, 50'000);
        g.buildings = make_buildings(std::string("  @Nummer: 13\n  Id: 20999\n  Kind: 14\n  Gfx: 100\n  Size: 1, 1\n"
                                                 "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Ware: ") +
                                     ware +
                                     "\n    Kosten: 40, 40\n  EndObj\n"
                                     "  Objekt: HAUS_BAUKOST\n    Money: 100\n  EndObj\n");
        sim::Simulation s(g.world, g.buildings, g.figures, sim::Rules{});
        found_city(g, s);
        sim::City* city = computer_city(g);
        REQUIRE(city != nullptr);
        sim::BuildOrder order;
        order.player = kComputer;
        order.island = city->island;
        order.items = {{20999, 40, 18, 0, 0}};
        REQUIRE(sim::execute_build(g.world, g.buildings, order, {}, nullptr).placed == 1);
        const sim::Production* made = g.world.production(city->island, 40, 18);
        REQUIRE(made != nullptr);
        const std::uint8_t w = g.buildings.by_id(20999)->ware;
        g.world.player(kComputer)->money = money;
        if (sold) {
            city->ledger.add(w, sim::GoodsFlow::Sold, 32);
            city->ledger.close_minute(city->goods);
        }
        bool on = true;
        for (int k = 0; k < 6; ++k) {
            city->inhabitants = {10};
            run(s, 10'000);
            made = g.world.production(city->island, 40, 18);
            on = on && made != nullptr && made->enabled;
        }
        return on;
    };
    CHECK(producer("2", 1'000, false));    // ore: the smelter comes later
    CHECK(!producer("17", 1'000, false));  // cocoa: nobody needs it
    CHECK(producer("17", 1'000, true));    // it earns gold
    CHECK(!producer("17", -1'500, true));  // in debt it goes off all the same
}

TEST_CASE("ai: no cannon foundry that would be torn down again while the gold runs out (issue 1117)") {
    // The city's order built a foundry, and in peace the computer tore it down minutes later, up to
    // 217 times a game.
    const auto built = [](std::int32_t money, bool sold, bool classic) {
        static constexpr std::uint32_t kSmelter = 20998;
        static constexpr std::uint32_t kFoundry = 20999;
        Game g(true, 50'000);
        const auto workshop = [](const std::string& head, const std::string& wares) {
            return "  @Nummer: " + head + "\n  Size: 1, 1\n  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Radius: 22\n    " +
                   wares + "\n    Kosten: 40, 40\n  EndObj\n  Objekt: HAUS_BAUKOST\n    Money: 100\n  EndObj\n";
        };
        g.buildings = make_buildings(workshop("13\n  Id: 20998\n  Kind: 14\n  Gfx: 100", "Ware: 10\n    Rohstoff: 2") +
                                     workshop("14\n  Id: 20999\n  Kind: 14\n  Gfx: 101", "Ware: 13\n    Rohstoff: 10"));
        g.buildings.by_id(kKontor)->ware = sim::ware::kAll;
        sim::Balance balance;
        for (const sim::ComputerList list : {sim::ComputerList::Founded, sim::ComputerList::Pioneers}) {
            balance.computer_orders.push_back({list, {sim::ComputerNeed{sim::ComputerNeed::Kind::Weapons}}});
        }
        REQUIRE(sim::valid(balance));
        g.world.set_balance(balance);
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s);
        sim::City* city = computer_city(g);
        REQUIRE(city != nullptr);
        sim::BuildOrder order;
        order.player = kComputer;
        order.island = city->island;
        order.items = {{kSmelter, 40, 18, 0, 0}};
        REQUIRE(sim::execute_build(g.world, g.buildings, order, {}, nullptr).placed == 1);
        g.world.player(kComputer)->money = money;
        if (sold) {
            city->ledger.add(sim::ware::kCannons, sim::GoodsFlow::Sold, 32);
            city->ledger.close_minute(city->goods);
        }
        const sim::IslandMap& map = g.world.islands()[city->island].map;
        bool foundry = false;
        for (int k = 0; k < 30; ++k) {
            city->inhabitants = {10};
            city->ensure_ware(sim::ware::kOre);
            city->goods[sim::ware::kOre] = 320;  // the smelter has work
            run(s, 10'000);
            for (std::uint32_t y = 0; y < map.height(); ++y) {
                for (std::uint32_t x = 0; x < map.width(); ++x) {
                    const assets::BuildingType* b = g.buildings.by_sprite(map.top(x, y).sprite);
                    foundry = foundry || (b != nullptr && b->id == kFoundry);
                }
            }
        }
        CHECK(g.buildings.by_sprite(map.top(40, 18).sprite)->id == kSmelter);
        return foundry;
    };
    CHECK(!built(2'000, false, false));  // it would go again
    CHECK(built(20'000, false, false));  // it can afford one
    CHECK(built(2'000, true, false));    // cannons earn gold
    CHECK(built(2'000, false, true));    // the original's computers: as before
}

TEST_CASE("ai: a wall the city grew past is demolished") {
    Game g(true, 50'000);
    g.buildings = make_buildings(kWallRecords);
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s);
    sim::City* city = computer_city(g);
    REQUIRE(city != nullptr);
    sim::IslandMap& map = g.world.island(city->island).map;
    // A wall on free ground in the middle of the city, away from the coast.
    std::optional<std::pair<std::int32_t, std::int32_t>> at;
    for (std::int32_t y = 3; y < 47 && !at; ++y) {
        for (std::int32_t x = 3; x < 43 && !at; ++x) {
            bool inside = true;
            for (std::int32_t dy = -3; dy <= 3; ++dy) {
                for (std::int32_t dx = -3; dx <= 3; ++dx) {
                    const sim::MapCell& n =
                        map.top(static_cast<std::uint32_t>(x + dx), static_cast<std::uint32_t>(y + dy));
                    inside = inside && n.city == city->index;
                }
            }
            const sim::MapCell& cell = map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
            const std::int32_t k = g.buildings.by_sprite(cell.sprite)->kind;
            if (inside && (k == 10 || k == 11)) {
                at.emplace(x, y);
            }
        }
    }
    REQUIRE(at.has_value());
    REQUIRE(map.build(*g.buildings.by_id(22501), at->first, at->second, 0, 0, kComputer, city->index).ok());
    REQUIRE(wall_at(g, *city, static_cast<std::uint32_t>(at->first), static_cast<std::uint32_t>(at->second)));
    CHECK(run_until(s, 120'000, [&] {
        return !wall_at(g, *city, static_cast<std::uint32_t>(at->first), static_cast<std::uint32_t>(at->second));
    }));
}

TEST_CASE("ai: a computer builds the producer of a package's good its inhabitants need (MD-4)") {
    // A workshop of a package (2 x 2) makes ware 59 out of nothing; the city's class needs it.
    Game g;
    constexpr std::uint32_t kPepperMill = 20992;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 20992\n  Kind: 14\n  Gfx: 100\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Maxlager: 4\n    Ware: 59\n"
        "    Prodmenge: 1\n    Interval: 20\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 50\n  EndObj\n");
    assets::ResidentClass settlers;
    settlers.max_per_house = 10;
    settlers.needs.push_back({59, 100});
    g.buildings.set_resident_classes({settlers});
    g.buildings.by_id(kKontor)->ware = sim::ware::kAll;  // the Kontor holds every good: workshops go near it
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s, 60'000);  // and its first roads
    sim::City* city = nullptr;
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            city = g.world.city(c.island, c.index);
        }
    }
    REQUIRE(city != nullptr);
    // 100 inhabitants use 7.3 t a minute of it; a workshop makes 3 t: the city wants three.
    city->inhabitants.assign(1, 100);
    const sim::IslandMap& map = g.world.island(city->island).map;
    const auto mills = [&] {
        std::size_t n = 0;
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            for (std::uint32_t x = 0; x < map.width(); ++x) {
                const sim::MapCell& cell = map.top(x, y);
                const assets::BuildingType* b = g.buildings.by_sprite(cell.sprite);
                n += b != nullptr && b->id == kPepperMill && cell.owner == kComputer ? 1U : 0U;
            }
        }
        return n / 4;  // four tiles each
    };
    CHECK(run_until(s, 600'000, [&] {
        city->inhabitants.assign(1, 100);
        return mills() != 0;
    }));
    // The survey counts it in the first slot after the original's.
    run(s, 60'000);
    const auto view = s.computers().view();
    REQUIRE(view[0].plans.size() >= 1);
    REQUIRE(view[0].plans[0].slots.size() == sim::ai::kSlots + 1);
    CHECK(view[0].plans[0].slots[sim::ai::kSlots][0] == mills());
    CHECK(mills() >= 1);
}

TEST_CASE("ai: a computer builds a package's farm that makes its good from nothing (raw = \"\")") {
    // A plantation of a package (2 x 2) without fields makes ware 59; the city's class needs it.
    Game g;
    constexpr std::uint32_t kPepperFarm = 20992;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 20992\n  Kind: 14\n  Gfx: 100\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Maxlager: 4\n    Ware: 59\n"
        "    Prodmenge: 1\n    Interval: 20\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 50\n  EndObj\n");
    assets::ResidentClass settlers;
    settlers.max_per_house = 10;
    settlers.needs.push_back({59, 100});
    g.buildings.set_resident_classes({settlers});
    g.buildings.by_id(kKontor)->ware = sim::ware::kAll;
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s, 60'000);
    sim::City* city = nullptr;
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            city = g.world.city(c.island, c.index);
        }
    }
    REQUIRE(city != nullptr);
    const sim::IslandMap& map = g.world.island(city->island).map;
    const auto farms = [&] {
        std::size_t n = 0;
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            for (std::uint32_t x = 0; x < map.width(); ++x) {
                const sim::MapCell& cell = map.top(x, y);
                const assets::BuildingType* b = g.buildings.by_sprite(cell.sprite);
                n += b != nullptr && b->id == kPepperFarm && cell.owner == kComputer ? 1U : 0U;
            }
        }
        return n / 4;
    };
    CHECK(run_until(s, 600'000, [&] {
        city->inhabitants.assign(1, 100);
        return farms() != 0;
    }));
}

TEST_CASE("ai: the computers' cheats come from the game's balance (balance.toml [computers])") {
    // A poor computer gets money for its founding: the original's 799, or what the balance gives.
    // Only the original's computers (Rules::bugs.classic_ai) get them: improved ones get nothing.
    const auto money_after_founding = [](std::uint32_t founding_money, bool original) {
        Game g(true, 300);
        sim::Balance balance;
        balance.ai_founding_money = founding_money;
        g.world.set_balance(balance);
        sim::Rules rules;
        rules.bugs.classic_ai = original;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        REQUIRE(run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; }));
        return g.world.players()[kComputer].money;
    };
    const std::int32_t original = money_after_founding(799, true);
    CHECK(money_after_founding(5799, true) == original + 5000);
    CHECK(money_after_founding(0, true) == original - 799);
    const std::int32_t improved = money_after_founding(799, false);
    CHECK(money_after_founding(5799, false) == improved);
    CHECK(improved == original - 799);
}

TEST_CASE("ai: a stage's build order from the game's balance (computers.toml) is what the city builds (MD-4)") {
    // The pioneers' order of a package asks for two workshops of a package's good, where the
    // inhabitants alone want one.
    const auto mills_built = [](bool with_order) {
        Game g;
        static constexpr std::uint32_t kPepperMill = 20992;
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 20992\n  Kind: 14\n  Gfx: 100\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Maxlager: 4\n    Ware: 59\n"
            "    Prodmenge: 1\n    Interval: 20\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Money: 50\n  EndObj\n");
        assets::ResidentClass settlers;
        settlers.max_per_house = 10;
        settlers.needs.push_back({59, 100});
        g.buildings.set_resident_classes({settlers});
        g.buildings.by_id(kKontor)->ware = sim::ware::kAll;
        if (with_order) {
            sim::Balance balance;
            balance.computer_orders.push_back(
                {sim::ComputerList::Pioneers, {sim::ComputerNeed{sim::ComputerNeed::Kind::Package, 59, 2}}});
            REQUIRE(sim::valid(balance));
            g.world.set_balance(balance);
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s, 60'000);
        sim::City* city = nullptr;
        for (const sim::City& c : g.world.cities()) {
            if (c.owner == kComputer) {
                city = g.world.city(c.island, c.index);
            }
        }
        REQUIRE(city != nullptr);
        const sim::IslandMap& map = g.world.island(city->island).map;
        const auto mills = [&] {
            std::size_t n = 0;
            for (std::uint32_t y = 0; y < map.height(); ++y) {
                for (std::uint32_t x = 0; x < map.width(); ++x) {
                    const sim::MapCell& cell = map.top(x, y);
                    const assets::BuildingType* b = g.buildings.by_sprite(cell.sprite);
                    n += b != nullptr && b->id == kPepperMill && cell.owner == kComputer ? 1U : 0U;
                }
            }
            return n / 4;
        };
        // Ten inhabitants use 0.7 t a minute: one workshop is enough for them.
        for (std::uint32_t t = 0; t < 600'000; t += 10'000) {
            city->inhabitants.assign(1, 10);
            run(s, 10'000);
        }
        return mills();
    };
    CHECK(mills_built(false) == 1);
    CHECK(mills_built(true) == 2);
}

TEST_CASE("ai: a package's building replaces a producer of the original's ([producer.<name>], MD-4)") {
    // The founded city's order of a package asks for a bakery; a package names its own workshop as
    // the bakery, without the mill first. Without the change the game has no bakery to build.
    const auto workshops_built = [](bool with_change) {
        Game g;
        static constexpr std::uint32_t kSmokehouse = 20992;
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 20992\n  Kind: 14\n  Gfx: 100\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Maxlager: 4\n    Ware: 59\n"
            "    Prodmenge: 1\n    Interval: 20\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Money: 50\n  EndObj\n");
        g.buildings.by_id(kKontor)->ware = sim::ware::kAll;
        sim::Balance balance;
        balance.computer_orders.push_back(
            {sim::ComputerList::Founded,
             {sim::ComputerNeed{sim::ComputerNeed::Kind::Market, 0, 1},
              sim::ComputerNeed{sim::ComputerNeed::Kind::Building, sim::ai::kSlotBakery, 1},
              sim::ComputerNeed{sim::ComputerNeed::Kind::Houses, 0, 8}}});
        if (with_change) {
            sim::ComputerProducer bakery;
            bakery.slot = sim::ai::kSlotBakery;
            bakery.building = kSmokehouse;
            bakery.after = sim::kNoProducer;
            balance.computer_producers.push_back(bakery);
        }
        REQUIRE(sim::valid(balance));
        g.world.set_balance(balance);
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s, 120'000);
        std::size_t n = 0;
        for (const sim::City& c : g.world.cities()) {
            if (c.owner != kComputer) {
                continue;
            }
            const sim::IslandMap& map = g.world.island(c.island).map;
            for (std::uint32_t y = 0; y < map.height(); ++y) {
                for (std::uint32_t x = 0; x < map.width(); ++x) {
                    const sim::MapCell& cell = map.top(x, y);
                    const assets::BuildingType* b = g.buildings.by_sprite(cell.sprite);
                    n += b != nullptr && b->id == kSmokehouse && cell.owner == kComputer ? 1U : 0U;
                }
            }
        }
        if (with_change) {
            // The survey counts it as the city's bakery, so the order's one is enough.
            const auto view = s.computers().view();
            REQUIRE(!view.empty());
            REQUIRE(!view[0].plans.empty());
            CHECK(view[0].plans[0].slots[sim::ai::kSlotBakery][0] == n / 4);
        }
        return n / 4;  // four tiles each
    };
    CHECK(workshops_built(false) == 0);
    CHECK(workshops_built(true) == 1);
}

TEST_CASE("ai: a package's slots count its good as food and remove a producer (slots.toml)") {
    // As above, the package's workshop is the bakery. Counted as food, the survey finds it on the
    // city's food counter; with the bakery removed the order asks for nothing.
    struct Built {
        std::size_t workshops = 0;
        std::uint32_t food = 0;
    };
    const auto built = [](std::string_view slots_toml) {
        Game g;
        static constexpr std::uint32_t kSmokehouse = 20992;
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 20992\n  Kind: 14\n  Gfx: 100\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Maxlager: 4\n    Ware: 59\n"
            "    Prodmenge: 1\n    Interval: 20\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Money: 50\n  EndObj\n");
        g.buildings.by_id(kKontor)->ware = sim::ware::kAll;
        sim::Balance balance;
        balance.computer_orders.push_back(
            {sim::ComputerList::Founded,
             {sim::ComputerNeed{sim::ComputerNeed::Kind::Market, 0, 1},
              sim::ComputerNeed{sim::ComputerNeed::Kind::Building, sim::ai::kSlotBakery, 1},
              sim::ComputerNeed{sim::ComputerNeed::Kind::Houses, 0, 8}}});
        sim::ComputerProducer bakery;
        bakery.slot = sim::ai::kSlotBakery;
        bakery.building = kSmokehouse;
        bakery.after = sim::kNoProducer;
        balance.computer_producers.push_back(bakery);
        assets::Goods goods;
        assets::OwnGood fish;
        fish.id = "smoke:fish";
        fish.price = 10;
        fish.icon = assets::ware::kFirstTrade;
        REQUIRE(goods.add(fish).ok());
        REQUIRE(goods.own("smoke:fish")->number == 59);
        std::vector<std::string> warnings;
        sim::apply_slots_file(balance.computer_slots, "smoke", slots_toml, warnings, goods);
        REQUIRE(warnings.empty());
        REQUIRE(sim::valid(balance));
        g.world.set_balance(balance);
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s, 120'000);
        Built out;
        for (const sim::City& c : g.world.cities()) {
            if (c.owner != kComputer) {
                continue;
            }
            const sim::IslandMap& map = g.world.island(c.island).map;
            for (std::uint32_t y = 0; y < map.height(); ++y) {
                for (std::uint32_t x = 0; x < map.width(); ++x) {
                    const sim::MapCell& cell = map.top(x, y);
                    const assets::BuildingType* b = g.buildings.by_sprite(cell.sprite);
                    out.workshops += b != nullptr && b->id == kSmokehouse && cell.owner == kComputer ? 1U : 0U;
                }
            }
        }
        out.workshops /= 4;  // four tiles each
        const auto view = s.computers().view();
        REQUIRE(!view.empty());
        REQUIRE(!view[0].plans.empty());
        out.food = view[0].plans[0].slots[sim::ai::kSlotFood][0];
        return out;
    };
    const Built plain = built("");
    CHECK(plain.workshops == 1);
    CHECK(plain.food == 0);
    const Built food = built("[food]\ncounts = \"smoke:fish\"\n");
    CHECK(food.workshops == 1);
    CHECK(food.food == 1);
    CHECK(built("[bakery]\nremove = true\n").workshops == 0);
}

TEST_CASE("ai: a package's public building of a kind of its own is planned by the computers (slots.toml)") {
    // A court of its own kind: the founded city's order asks for one. The test world has no houses
    // for it to serve, so the computer plans it (its "covered" flag) and finds no site. `ahead`
    // public buildings of a kind of their own come before it, so its flag and service may lie
    // beyond 32 bits, and the computers' state needs version 6 to keep them.
    struct Planned {
        std::uint64_t flags = 0;
        std::uint16_t version = 0;
        bool kept = false;
    };
    const auto planned = [](bool with_slot, std::size_t ahead) {
        Game g;
        static constexpr std::uint32_t kCourt = 20992;
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 20992\n  Kind: 14\n  Gfx: 100\n  Size: 2, 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 18\n    Radius: 12\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Money: 50\n  EndObj\n");
        g.buildings.by_id(kKontor)->ware = sim::ware::kAll;
        g.buildings.by_id(kCourt)->own_service = assets::public_building::own(ahead);
        const std::vector<assets::OwnBuilding> own = {{"rome:court", kCourt}};
        sim::Balance balance;
        std::vector<std::string> warnings;
        if (with_slot && ahead == 0) {
            sim::apply_slots_file(balance.computer_slots, "rome",
                                  "[court]\nkind = \"public\"\nbuilding = \"rome:court\"\n", warnings, {}, own,
                                  &g.buildings);
        } else if (with_slot) {
            balance.computer_slots = sim::original_computer_slots();
            for (std::size_t i = 0; i < ahead; ++i) {
                balance.computer_slots.push_back(
                    sim::own_public_slot(i, "other_" + std::to_string(i), kCourt, assets::public_building::own(i)));
            }
            balance.computer_slots.push_back(
                sim::own_public_slot(ahead, "court", kCourt, assets::public_building::own(ahead)));
        }
        sim::apply_computers_file(balance.computer_orders, "rome", "[founded]\norder = \"market 1, court 1\"\n",
                                  warnings, {}, nullptr, own, &balance.computer_slots);
        REQUIRE(warnings.size() == (with_slot ? 0U : 1U));
        REQUIRE(sim::valid(balance));
        g.world.set_balance(balance);
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s, 60'000);
        const auto view = s.computers().view();
        REQUIRE(!view.empty());
        REQUIRE(!view[0].plans.empty());
        Planned out{view[0].plans[0].flags, s.computers().state_version()};
        const auto bytes = saved(s.computers());
        sim::ComputerPlayers copy(s);
        annokit::core::ByteReader in(bytes);
        out.kept = copy.load(in, out.version) && in.at_end() && same(copy.view(), view);
        return out;
    };
    using sim::ai::city_flag::own_public;
    CHECK((planned(false, 0).flags & own_public(0)) == 0);
    const Planned first = planned(true, 0);
    CHECK((first.flags & own_public(0)) != 0);
    // Within 32 bits the flags are the bytes of version 5; the computer's town seed, drawn with its
    // first town plan, asks for version 8 here all the same.
    CHECK(first.version >= sim::ai::kStateWithTownSeed);
    CHECK(first.kept);
    const Planned far = planned(true, 30);
    CHECK(own_public(30) > 0xFFFF'FFFFU);
    CHECK((far.flags & own_public(30)) != 0);
    CHECK(far.version >= sim::ai::kStateWithWideFlags);
    CHECK(far.kept);
}

TEST_CASE("ai: when a city moves on to the next stage comes from the game's balance ([computer_stages])") {
    // A city founded moves on to the pioneers with two inhabitants, by default; a package may ask
    // for more.
    const auto max_stage = [](std::uint32_t pioneers_at) {
        Game g;
        sim::Balance balance;
        balance.ai_pioneers_inhabitants = pioneers_at;
        g.world.set_balance(balance);
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s);
        sim::City* city = nullptr;
        for (const sim::City& c : g.world.cities()) {
            if (c.owner == kComputer) {
                city = g.world.city(c.island, c.index);
            }
        }
        REQUIRE(city != nullptr);
        for (std::uint32_t t = 0; t < 120'000; t += 10'000) {
            city->inhabitants.assign(1, 10);
            run(s, 10'000);
        }
        const auto view = s.computers().view();
        REQUIRE(!view.empty());
        return view.front().max_stage;
    };
    CHECK(max_stage(2) >= 0x14);  // the pioneers (stage 0x14) or later
    CHECK(max_stage(11) == 0);    // ten inhabitants are not enough: still a city just founded
}

TEST_CASE("ai: improved computers settle on a large island another computer holds, the original's do not") {
    // The big island counts as one of the largest (a template of size class 4); a second computer
    // has a young city there (fewer than 50 inhabitants) and two more on islets, so that the island
    // is open to others. An improved computer counts only the cities it knows of (P1.5b): with the
    // islets undiscovered the other looks like a small player, whose island it leaves alone.
    constexpr sim::PlayerId kOther = 4;
    const auto founded = [&](bool classic, sim::PlayerRole other = sim::PlayerRole::Computer, bool known = true) {
        Game g;
        g.add_islet(2, 80);
        g.world.island(1).header.template_number = 1;
        g.world.island(1).header.template_size = 4;
        std::vector<sim::Player> players = g.world.players();
        players.push_back(sim::Player{});
        players.back().role = other;
        g.world.set_players(players);
        const auto add_city = [&](std::uint16_t island, sim::PlayerId owner, std::uint32_t people) {
            sim::City c;
            c.island = island;
            c.owner = owner;
            c.inhabitants = {people};
            g.world.add_city(c);
        };
        add_city(1, kOther, 20);
        add_city(0, kOther, 20);
        add_city(2, kOther, 20);
        if (known) {
            g.world.island(0).discover(kComputer);
            g.world.island(2).discover(kComputer);
        }
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        return run_until(s, 600'000, [&] { return g.cities_of(kComputer) != 0; });
    };
    CHECK(founded(false));
    CHECK(!founded(false, sim::PlayerRole::Computer, false));
    CHECK(!founded(true));
    // A human's city there the original's computers settle beside.
    CHECK(founded(true, sim::PlayerRole::Human));
}

TEST_CASE("ai: town styles differ by the number drawn for the game, and the same number gives the same style") {
    using sim::ai::town_style;
    std::set<std::tuple<std::int32_t, std::int32_t, std::int32_t, std::int32_t>> seen;
    for (std::uint32_t seed = 1; seed <= 32; ++seed) {
        const sim::ai::TownStyle a = town_style(seed * 2654435761U, 7, 0);
        const sim::ai::TownStyle b = town_style(seed * 2654435761U, 7, 0);
        CHECK(a.room == b.room);
        CHECK(a.shift == b.shift);
        CHECK(a.block == b.block);
        CHECK(a.field_margin == b.field_margin);
        CHECK(a.room >= 6);
        CHECK(a.room <= 9);
        CHECK(a.block >= 7);
        CHECK(a.block <= 9);
        CHECK(a.shift >= 0);
        CHECK(a.shift <= 4);
        seen.emplace(a.room, a.shift, a.block, a.field_margin);
    }
    CHECK(seen.size() >= 16);
    // Two cities of one computer plan differently too.
    int differ = 0;
    for (std::uint8_t city = 1; city <= 8; ++city) {
        const sim::ai::TownStyle a = town_style(12345, 3, 0);
        const sim::ai::TownStyle b = town_style(12345, 3, city);
        differ += a.room != b.room || a.block != b.block || a.shift != b.shift ? 1 : 0;
    }
    CHECK(differ >= 4);
}

TEST_CASE("ai: a site's distance from the town zone") {
    sim::ai::TownZone z;
    z.valid = true;
    z.cx = 20;
    z.cy = 20;
    z.radius = 10;
    CHECK(sim::ai::zone_excess(z, 19, 19, 20, 20) < 0);   // at the middle
    CHECK(sim::ai::zone_excess(z, 30, 20, 31, 21) == 0);  // at the edge
    CHECK(sim::ai::zone_excess(z, 40, 20, 41, 21) == 10);
    CHECK(sim::ai::zone_excess(z, 20, 0, 21, 1) == 9);
}

TEST_CASE("ai: a computer's growing home city builds a castle, the original's only behind a human") {
    // The settlers' order asks for a castle alone; nobody is armed and the human has no city, so
    // the original's computer, which builds one only while it trails the leading human, never does.
    enum class Castle { Normal, Fallback, Reserved, Disabled, Upkeep, Failed };
    const auto castles_built = [](bool rivals, Castle mode = Castle::Normal) {
        const bool priority = mode != Castle::Normal;
        Game g(true, 30000);
        std::string buildings =
            "  @Nummer: 13\n  Id: 20311\n  Kind: 14\n  Gfx: 100\n  Size: 3, 3\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 15\n    Maxware: 3\n  EndObj\n"
            "  Objekt: HAUS_BAUKOST\n    Money: 500\n  EndObj\n";
        if (priority && mode != Castle::Failed) {
            buildings +=
                "  @Nummer: 14\n  Id: 20313\n  Kind: 14\n  Gfx: 110\n  Size: 3, 3\n"
                "  Objekt: HAUS_PRODTYP\n    Kind: 15\n    Maxware: 3\n  EndObj\n"
                "  Objekt: HAUS_BAUKOST\n    Money: 60000\n  EndObj\n";
        }
        g.buildings = make_buildings(buildings);
        if (mode == Castle::Upkeep) {
            g.buildings.by_id(20311)->running_cost = 100;
        }
        g.buildings.by_id(kKontor)->ware = sim::ware::kAll;  // the castle goes near a Kontor or market
        sim::Balance balance;
        if (mode == Castle::Disabled) {
            balance.ai_castle_inhabitants = 0;
        } else if (mode == Castle::Reserved) {
            balance.ai_castle_reserve = 100000;
        }
        balance.computer_orders.push_back(
            {sim::ComputerList::Settlers, {sim::ComputerNeed{sim::ComputerNeed::Kind::Castle}}});
        REQUIRE(sim::valid(balance));
        g.world.set_balance(balance);
        // Room for the castle by the Kontor: the wood cleared but for its first columns.
        sim::IslandMap& ground = g.world.island(1).map;
        for (std::int32_t y = 0; y < 50; ++y) {
            for (std::int32_t x = 36; x <= 43; ++x) {
                REQUIRE(ground.place(*g.buildings.by_id(kGround), x, y, 0, 0).ok());
            }
        }
        sim::Rules rules;
        rules.bugs.classic_ai = !rivals;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s, 60'000);
        if (priority) {
            // No threat, and the ordinary first castle in the order is too expensive.
            sim::ai::State state;
            const auto bytes = saved(s.computers());
            annokit::core::ByteReader in(bytes);
            sim::StateIn reader(in);
            sim::ai::Loader loader(reader, s.computers().state_version());
            loader(state);
            REQUIRE(reader.ok());
            for (auto& player : state.players) {
                player.strategy.character = sim::ai::character::kAggressor;
                if (mode == Castle::Failed) {
                    REQUIRE(!player.plans.empty());
                    player.plans.front().slots[sim::ai::kSlotCastle].attempts = 1;
                }
            }
            annokit::core::ByteWriter out;
            sim::ai::Saver saver(out);
            saver(state);
            const auto changed = out.take();
            annokit::core::ByteReader updated(changed);
            REQUIRE(s.computers().load(updated, sim::ComputerPlayers::max_state_version()));
        }
        sim::City* city = nullptr;
        for (const sim::City& c : g.world.cities()) {
            if (c.owner == kComputer) {
                city = g.world.city(c.island, c.index);
            }
        }
        REQUIRE(city != nullptr);
        const sim::IslandMap& map = g.world.island(city->island).map;
        const auto castles = [&] {
            std::size_t n = 0;
            for (std::uint32_t y = 0; y < map.height(); ++y) {
                for (std::uint32_t x = 0; x < map.width(); ++x) {
                    const sim::MapCell& cell = map.top(x, y);
                    const assets::BuildingType* b = g.buildings.by_sprite(cell.sprite);
                    n += b != nullptr && b->id == 20311 && cell.owner == kComputer ? 1U : 0U;
                }
            }
            return n / 9;
        };
        for (std::uint32_t t = 0; t < 900'000; t += 10'000) {
            // The pioneers' roads first, then past [computer_military] castle_inhabitants.
            if (t == 540'000 && priority) {
                CHECK(castles() == (mode == Castle::Fallback ? 1U : 0U));
                if (mode == Castle::Upkeep) {
                    g.buildings.by_id(20311)->running_cost = 0;
                }
            }
            city->inhabitants.assign(1, t < 240'000 ? 10 : t < 540'000 ? 300 : 400);
            run(s, 10'000);
        }
        return castles();
    };
    CHECK(castles_built(true) == 1);  // a second castle only from 700 inhabitants
    CHECK(castles_built(false) == 0);
    CHECK(castles_built(true, Castle::Fallback) == 1);
    CHECK(castles_built(true, Castle::Reserved) == 0);
    CHECK(castles_built(true, Castle::Disabled) == 0);
    CHECK(castles_built(true, Castle::Upkeep) == 1);
    CHECK(castles_built(true, Castle::Failed) == 1);
}

TEST_CASE("ai: an improved computer raises the taxes its content inhabitants bear, the original's never") {
    // A class that asks for half of a good the city has plenty of stays content far above the
    // normal rate: the improved computer raises it as far as the class stays fully content, as a
    // player does while the face smiles (no step to spare); the original's computers keep the normal rate.
    const auto rate = [](bool original) {
        Game g;
        assets::ResidentClass settlers;
        settlers.max_per_house = 10;
        settlers.share = 64;  // 50 %
        settlers.needs.push_back({59, 100});
        g.buildings.set_resident_classes({settlers});
        sim::Rules rules;
        rules.bugs.classic_ai = original;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s);
        sim::City* city = nullptr;
        for (const sim::City& c : g.world.cities()) {
            if (c.owner == kComputer) {
                city = g.world.city(c.island, c.index);
            }
        }
        REQUIRE(city != nullptr);
        std::uint8_t highest = 0;
        run_until(s, 120'000, [&] {
            city->inhabitants.assign(1, 100);
            city->ensure_ware(59);
            city->goods[59] = 50 * sim::kStockUnitsPerTon;
            if (!city->tax_rate.empty()) {
                highest = std::max(highest, city->tax_rate[0]);
            }
            return highest > 128;
        });
        // Fully content at the raised rate, still supplied.
        run_until(s, 10'000, [&] {
            city->inhabitants.assign(1, 100);
            city->goods[59] = 50 * sim::kStockUnitsPerTon;
            return false;
        });
        CHECK(city->satisfaction[0] == sim::kFullSupply);
        // The player's next step (+4) would leave the class less than fully content.
        if (!original && highest + 4 <= sim::CityOrder::kMaxTax) {
            CHECK(sim::satisfaction_of(*city, g.buildings.resident_classes()[0],
                                       static_cast<std::uint8_t>(highest + 4)) < sim::kFullSupply);
        }
        return highest;
    };
    CHECK(rate(true) == 128);
    const std::uint8_t improved = rate(false);
    CHECK(improved > 128);
    CHECK(improved <= sim::CityOrder::kMaxTax);
}

TEST_CASE("ai: an improved computer builds a mine only where the carts of its Kontor or markets reach it") {
    // Only a Kontor's or market's carts fetch a mine's goods: a mine out of their reach fills, idles
    // and is torn down as exhausted. Beside the city's roads a mine is reached, far inland it is not,
    // and a planned road to the roads brings a site in the Kontor's circle within reach.
    Game g;
    g.buildings = make_buildings("  @Nummer: 13\n  Id: 20601\n  Kind: 11\n  Gfx: 13\n  Size: 1, 2\n",
                                 "    Ware: 1\n    Maxlager: 30\n");
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s, 300'000);
    const sim::City* city = computer_city(g);
    REQUIRE(city != nullptr);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.island = city->island;
    p.city = city->index;
    const assets::BuildingType& mine = *g.buildings.by_id(20601);
    const sim::IslandMap& map = g.world.islands()[city->island].map;
    const auto road = [&](std::uint32_t x, std::uint32_t y) {
        const sim::MapCell& c = map.top(x, y);
        const assets::BuildingType* b = c.empty() ? nullptr : g.buildings.by_sprite(c.sprite);
        return b != nullptr && b->id >= 20401 && b->id <= 20414;
    };
    // The Kontor's road north and south (column 43), as the city laid it.
    REQUIRE(road(43, 12));
    REQUIRE(road(43, 20));
    REQUIRE(!road(42, 20));
    REQUIRE(!road(41, 20));
    CHECK(engine.mine_reached(p, mine, 42, 12, {}));
    CHECK(!engine.mine_reached(p, mine, 25, 30, {}));
    CHECK(!engine.mine_reached(p, mine, 40, 20, {}));
    const std::vector<sim::BuildItem> planned{sim::BuildItem{20411, 42, 20, 0, 0}, sim::BuildItem{20411, 41, 20, 0, 0}};
    CHECK(engine.mine_reached(p, mine, 40, 20, planned));
    // Feedback 15: of the placements around the slope tile, the one beside the road is reached,
    // the one a tile west of it not; task_mine builds only the first.
    CHECK(engine.mine_reached(p, mine, 42, 12, 0, {}));
    CHECK(!engine.mine_reached(p, mine, 41, 12, 0, {}));
}

TEST_CASE("ai: an improved computer does not wait for carts at a quarry") {
    // The stonemason fetches the stone from the quarry's tiles; no cart comes for it, so a quarry
    // site far from the Kontor's carts is as good as one beside them.
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 22407\n  Kind: 11\n  Gfx: 13\n  Size: 1, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 11\n    Ware: 54\n  EndObj\n");
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s, 300'000);
    const sim::City* city = computer_city(g);
    REQUIRE(city != nullptr);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.island = city->island;
    p.city = city->index;
    const assets::BuildingType& quarry = *g.buildings.by_id(22407);
    REQUIRE(quarry.prod_kind == assets::prod::kQuarry);
    CHECK(engine.mine_reached(p, quarry, 25, 30, {}));
}

TEST_CASE("ai: an improved computer lays the missing road to a mine no road touches (feedback 18)") {
    // The carts reach a mine over open ground too, only slower; a player lays the last piece of
    // road, and so does an improved computer. The original's computers leave it, and a quarry stays
    // without one: its stonemason fetches the stone, no cart.
    // The table's kind of building tells a mine (3) from a quarry (11).
    for (const auto& run : {std::pair{true, 3U}, std::pair{false, 3U}, std::pair{false, 11U}}) {
        const bool original = run.first;
        const std::uint32_t kind = run.second;
        Game g;
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 22401\n  Kind: 11\n  Gfx: 13\n  Size: 1, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: " +
            std::to_string(kind) + "\n    Ware: 54\n  EndObj\n");
        sim::Rules rules;
        rules.bugs.classic_ai = original;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s, 300'000);
        const sim::City* city = computer_city(g);
        REQUIRE(city != nullptr);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.island = city->island;
        p.city = city->index;
        sim::IslandMap& map = g.world.island(city->island).map;
        const auto road = [&](std::uint32_t x, std::uint32_t y) {
            const sim::MapCell& c = map.top(x, y);
            const assets::BuildingType* b = c.empty() ? nullptr : g.buildings.by_sprite(c.sprite);
            return b != nullptr && b->id >= 20401 && b->id <= 20414;
        };
        // The Kontor's road down column 43; the mine or quarry two tiles west of it.
        REQUIRE(road(43, 20));
        REQUIRE(!road(42, 20));
        REQUIRE(!road(41, 20));
        REQUIRE(map.place(*g.buildings.by_id(22401), 40, 20, 0, 0, kComputer, city->index).ok());
        sim::Production mine;
        mine.island = city->island;
        mine.x = 40;
        mine.y = 20;
        g.world.set_production(mine);
        engine.mine_roads(p, *city);
        // A road beside the mine's 1 x 2 tiles (40, 20..21) now, for the improved computer's mine only.
        const bool touched =
            road(41, 20) || road(41, 21) || road(39, 20) || road(39, 21) || road(40, 19) || road(40, 22);
        CHECK(touched == (!original && kind == 3U));
    }
}

TEST_CASE("ai: the missing road to a mine is found far from the corner of a large island too") {
    using namespace sim::ai;
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 22401\n  Kind: 11\n  Gfx: 13\n  Size: 1, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 54\n  EndObj\n");
    const std::vector<sim::Player> players = g.world.players();
    g.world = sim::World{200, 140};
    g.world.set_players(players);
    const auto island = g.add_coast_island(10, 10, 160, 120);
    sim::City c;
    c.island = island;
    c.owner = kComputer;
    c.inhabitants = {100};
    g.world.add_city(c);
    sim::IslandMap& map = g.world.island(island).map;
    for (std::uint32_t y = 80; y <= 100; ++y) {
        for (std::uint32_t x = 90; x <= 130; ++x) {
            map.set_city(x, y, 0, kComputer);
        }
    }
    for (std::int32_t y = 85; y <= 95; ++y) {
        REQUIRE(map.place(*g.buildings.by_id(20411), 100, y, 0, 0, kComputer, 0).ok());
    }
    REQUIRE(map.place(*g.buildings.by_id(22401), 110, 90, 0, 0, kComputer, 0).ok());
    sim::Production mine;
    mine.island = island;
    mine.x = 110;
    mine.y = 90;
    g.world.set_production(mine);
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    AiPlayer p;
    p.player = kComputer;
    p.island = island;
    engine.mine_roads(p, *g.world.city(island, 0));
    // Nine tiles of road between column 100 and the mine, in its upper row.
    for (std::uint32_t x = 101; x <= 109; ++x) {
        const assets::BuildingType* b = g.buildings.by_sprite(map.top(x, 90).sprite);
        CHECK((b != nullptr && b->kind == sim::kind::kRoad));
    }
}

TEST_CASE("ai: a deposit's mountain is looked at anew once a city takes its slopes") {
    using namespace sim::ai;
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 22201\n  Kind: 15\n  Gfx: 40\n  Size: 3, 3\n"
        "  @Nummer: 14\n  Id: 22302\n  Kind: 31\n  Gfx: 50\n  Size: 1, 1\n");
    const std::vector<sim::Player> players = g.world.players();
    g.world = sim::World{200, 140};
    g.world.set_players(players);
    const auto island = g.add_coast_island(10, 10, 160, 120);
    sim::IslandMap& map = g.world.island(island).map;
    // At a block's corner, so that the slopes lie in another block of the map than the rock.
    REQUIRE(map.place(*g.buildings.by_id(22201), 61, 61, 0, 0).ok());
    for (std::int32_t x = 61; x <= 63; ++x) {
        REQUIRE(map.place(*g.buildings.by_id(22302), x, 64, 0, 0).ok());
    }
    assets::IslandHeader::Deposit vein;
    vein.ware = assets::ware::kOre;
    vein.x = 61;
    vein.y = 61;
    vein.amount = 100;
    sim::Simulation s(g.world, g.buildings, g.figures);
    State state;
    Engine engine(s, state);
    AiPlayer p;
    p.player = kComputer;
    p.island = island;
    p.city = 0;
    std::int32_t x = -1;
    std::int32_t y = -1;
    const auto access = [&] { return engine.deposit_access(p, vein, x, y); };
    CHECK(access() == DepositAccess::Free);
    CHECK(y == 64);
    x = y = -1;
    CHECK(access() == DepositAccess::Free);  // the answer it kept, with its slope
    CHECK(y == 64);
    for (std::uint32_t sx = 61; sx <= 63; ++sx) {
        map.set_city(sx, 64, 1, kHuman);
    }
    CHECK(access() == DepositAccess::Closed);
    map.set_city(62, 64, 0, kComputer);
    CHECK(access() == DepositAccess::Own);
}

TEST_CASE("ai: a ship buys from a partner on the same island where no trade cart gets through") {
    constexpr std::uint8_t kWare = assets::ware::kCloth;
    constexpr std::uint32_t kTon = 32;
    Game g;
    const std::vector<sim::Player> players = g.world.players();
    g.world = sim::World{200, 140};
    g.world.set_players(players);
    const auto island = g.add_coast_island(10, 10, 160, 120);
    sim::IslandMap& map = g.world.island(island).map;
    std::uint8_t index = 0;
    for (const auto& [owner, y] : {std::pair{kComputer, 20}, std::pair{kHuman, 100}}) {
        REQUIRE(map.place(*g.buildings.by_id(kKontor), 100, y, 0, 0, owner, index).ok());
        sim::City c;
        c.island = island;
        c.index = index++;
        c.owner = owner;
        c.warehouse_x = std::uint16_t{100};
        c.warehouse_y = static_cast<std::uint16_t>(y);
        g.world.add_city(c);
    }
    sim::City* partner = g.world.city(island, 1);
    REQUIRE(partner != nullptr);
    partner->ensure_ware(kWare);
    partner->trade.resize(std::size_t{kWare} + 1);
    partner->trade[kWare].sell = true;
    partner->trade[kWare].sell_price = 42;
    partner->goods[kWare] = 40 * kTon;
    g.world.island(island).discover(kComputer);
    REQUIRE(g.world.diplomacy().set_trade(g.world, kComputer, kHuman, sim::Treaty::Signed, 0));
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.island = island;
    const auto source = [&] { return sim::ai::SupplyTest::source(engine, p, *g.world.city(island, 0), kWare); };
    CHECK(!source().has_value());  // open ground between them: the cart's
    for (std::int32_t x = 0; x < 160; ++x) {
        REQUIRE(map.place(*g.buildings.by_id(kTree), x, 60, 0, 0).ok());
    }
    CHECK(source() == std::optional<std::size_t>{1});  // a wood across the island: a ship's
    REQUIRE(map.place(*g.buildings.by_id(kGround), 50, 60, 0, 0).ok());
    CHECK(!source().has_value());  // a gap in it
}

TEST_CASE("ai: an improved computer lays a fisher's missing road along the beach as pier (feedback 19)") {
    // Rocks across the island south of the Kontor leave the fisher's hut no way over land; a player
    // lays the last piece as pier along the beach, and so does an improved computer.
    for (const bool original : {false, true}) {
        Game g;
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 21073\n  Kind: 30\n  Gfx: 60\n  Size: 1, 1\n"
            "  Objekt: HAUS_BAUKOST\n    Money: 5\n  EndObj\n"
            "  @Nummer: 14\n  Id: 21101\n  Kind: 15\n  Gfx: 61\n  Size: 1, 1\n"
            "  @Nummer: 15\n  Id: 21075\n  Kind: 14\n  Gfx: 62\n  Size: 1, 1\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 6\n    Ware: 57\n    Maxlager: 8\n  EndObj\n"
            "  @Nummer: 16\n  Id: 20421\n  Kind: 13\n  Gfx: 63\n  Size: 1, 1\n",
            "    Ware: 1\n    Rohstoff: 1\n    Rohmenge: 1\n    Maxlager: 30\n    Figurnr: 82\n    Figuranz: 1\n");
        g.buildings.by_id(kKontor)->radius = 14;  // the hut in its circle
        g.figures = make_figures(
            "  Nummer: 82\n  Blocknr: 3\n  Speed: 300\n  Speedtyp: 2\n  Rotate: 8\n  Gfx: 496\n  Maxtrag: 6\n");
        sim::Rules rules;
        rules.bugs.classic_ai = original;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s, 300'000);
        const sim::City* city = computer_city(g);
        REQUIRE(city != nullptr);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.island = city->island;
        p.city = city->index;
        sim::IslandMap& map = g.world.island(city->island).map;
        const auto kind_at = [&](std::uint32_t x, std::uint32_t y) {
            const sim::MapCell& c = map.top(x, y);
            const assets::BuildingType* b = c.empty() ? nullptr : g.buildings.by_sprite(c.sprite);
            return b != nullptr ? b->kind : -1;
        };
        for (std::uint32_t y = 16; y <= 27; ++y) {
            for (std::uint32_t x = 30; x <= 46; ++x) {
                map.set_city(x, y, city->index, kComputer);  // the whole way lies in the town
            }
        }
        for (std::uint32_t x = 0; x <= 45; ++x) {
            map.set_sprite(x, 24, 61);
        }
        REQUIRE(map.place(*g.buildings.by_id(21075), 45, 26, 0, 0, kComputer, city->index).ok());
        sim::Production fisher;
        fisher.island = city->island;
        fisher.x = 45;
        fisher.y = 26;
        g.world.set_production(fisher);
        // A road that leads on to a square only.
        REQUIRE(map.place(*g.buildings.by_id(20421), 30, 20, 0, 0, kComputer, city->index).ok());
        REQUIRE(map.place(*g.buildings.by_id(assets::id::kRoadDirt), 31, 20, 0, 0, kComputer, city->index).ok());
        engine.mine_roads(p, *city);
        CHECK((kind_at(46, 24) == sim::kind::kPier) == !original);  // the rocks end at the beach
        // Road where road goes: piers only from the tile north of the rocks to the one south.
        std::int32_t piers = 0;
        for (std::uint32_t y = 19; y <= 27; ++y) {
            piers += kind_at(46, y) == sim::kind::kPier ? 1 : 0;
        }
        CHECK(piers == (original ? 0 : 3));
        // The Kontor's cart fetches the full hut's catch over the pier.
        const auto full = static_cast<std::uint16_t>(g.buildings.by_id(21075)->max_stock);
        const std::uint32_t hut = g.world.production_index(city->island, 45, 26).value();
        g.world.productions()[hut].stock = full;
        run(s, 120'000);
        CHECK((g.world.productions()[hut].stock < full) == !original);
        // The road between pier and hut stays: the sweep sees it joined (it pulled it down and
        // laid it again every few seconds).
        CHECK((kind_at(45, 25) == sim::kind::kRoad) == !original);
        CHECK((kind_at(31, 20) == sim::kind::kRoad) == !original);
    }
}

TEST_CASE("ai: an improved computer places a quarry where a stonemason's circle holds it") {
    // The stonemason fetches the stone from the quarry's tiles inside its circle; a quarry beyond it
    // stays full and idle. Without a mason every site counts.
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 22407\n  Kind: 11\n  Gfx: 13\n  Size: 1, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 11\n    Ware: 54\n  EndObj\n"
        "  @Nummer: 14\n  Id: 20901\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 9\n    Rohstoff: 54\n    Maxlager: 4\n    Radius: 4\n"
        "  EndObj\n");
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s, 5'000);  // the Kontor at 44,16, a road west along row 17
    const sim::City* city = computer_city(g);
    REQUIRE(city != nullptr);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.island = city->island;
    p.city = city->index;
    const assets::BuildingType& quarry = *g.buildings.by_id(22407);
    CHECK(engine.mason_circles(p).empty());
    CHECK(engine.masons_reach({}, quarry, 25, 30));
    sim::BuildOrder order;
    order.player = kComputer;
    order.island = city->island;
    order.items = {{20901, 37, 18, 0, 0}};
    REQUIRE(sim::execute_build(g.world, g.buildings, order, {}, nullptr).placed == 1);
    const std::vector<sim::Catchment> circles = engine.mason_circles(p);
    REQUIRE(circles.size() == 1);
    // The circle of radius 4 about the mason's 2 x 2 tiles (37..38, 18..19): rows 14..23.
    CHECK(engine.masons_reach(circles, quarry, 38, 23, 0));   // rows 23 and 24
    CHECK(!engine.masons_reach(circles, quarry, 38, 24, 0));  // rows 24 and 25
    CHECK(engine.masons_reach(circles, quarry, 33, 18, 0));   // 4 left of column 37
    CHECK(!engine.masons_reach(circles, quarry, 32, 18, 0));
    CHECK(!engine.masons_reach(circles, quarry, 44, 18, 1));  // 1 x 2 turned: 44..45, beyond 42
    CHECK(engine.masons_reach(circles, quarry, 37, 24));      // slope in row 24: the placement a row up
    CHECK(!engine.masons_reach(circles, quarry, 25, 30));
}

TEST_CASE("ai: an improved computer's stonemason knows the road that came with the quarry") {
    // The stonemason is next in the order and searches the segments of the last layout, which lack
    // the quarry's own road: in a town full of houses it found no site for a long time. The
    // original's computers wait for the next layout.
    for (const bool original : {false, true}) {
        Game g;
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 22407\n  Kind: 34\n  Gfx: 100\n  Size: 1, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 11\n    Ware: 54\n  EndObj\n"
            "  @Nummer: 14\n  Id: 22201\n  Kind: 15\n  Gfx: 120\n  Size: 3, 3\n"
            "  @Nummer: 15\n  Id: 22302\n  Kind: 31\n  Gfx: 140\n  Size: 1, 1\n");
        sim::Rules rules;
        rules.bugs.classic_ai = original;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s, 5'000);
        const sim::City* city = computer_city(g);
        REQUIRE(city != nullptr);
        sim::IslandMap& map = g.world.island(city->island).map;
        // A mountain west of the Kontor's road down column 43, four tiles of new road away.
        REQUIRE(map.place(*g.buildings.by_id(22201), 35, 18, 0, 0).ok());
        for (std::int32_t y = 18; y <= 20; ++y) {
            REQUIRE(map.place(*g.buildings.by_id(22302), 38, y, 0, 0).ok());
        }
        for (std::uint32_t y = 10; y <= 30; ++y) {
            for (std::uint32_t x = 30; x <= 45; ++x) {
                map.set_city(x, y, city->index, kComputer);
            }
        }
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.has_city = true;
        p.island = city->island;
        p.city = city->index;
        engine.build_segments(p);
        const std::vector<sim::ai::Segment> before = p.segments;
        REQUIRE(!before.empty());
        p.search.building = 22407;
        p.search.x = before.front().x0;
        p.search.y = before.front().y0;
        p.search.remaining = before.front().length;
        p.stack.push_back(sim::ai::kQuarry);
        for (std::int32_t k = 0; k < 200 && !p.stack.empty(); ++k) {
            engine.task_mine(p);
        }
        bool quarry = false;
        for (std::uint32_t y = 16; y <= 22; ++y) {
            const sim::MapCell& c = map.top(38, y);
            const assets::BuildingType* b = c.empty() ? nullptr : g.buildings.by_sprite(c.sprite);
            quarry = quarry || (b != nullptr && b->id == 22407);
        }
        REQUIRE(quarry);
        const bool found = std::any_of(p.segments.begin(), p.segments.end(), [](const sim::ai::Segment& seg) {
            return seg.dy == 0 && seg.y0 >= 18 && seg.y0 <= 20 && std::min(seg.x0, seg.x1) <= 40;
        });
        CHECK(found == !original);
    }
}

TEST_CASE("ai: an improved computer's quarry leaves an ore mountain a place for its iron mine (issue 950)") {
    // A mountain of 3 x 3 rock tiles (10..12, 10..12) with iron ore, slopes along its south side
    // (row 13). A quarry on the middle slope leaves no two free slope tiles side by side.
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 22201\n  Kind: 15\n  Gfx: 40\n  Size: 3, 3\n"
        "  @Nummer: 14\n  Id: 22302\n  Kind: 31\n  Gfx: 50\n  Size: 1, 1\n"
        "  @Nummer: 15\n  Id: 22401\n  Kind: 11\n  Gfx: 52\n  Size: 1, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 54\n  EndObj\n");
    sim::IslandMap& map = g.world.island(1).map;
    REQUIRE(map.place(*g.buildings.by_id(22201), 10, 10, 0, 0).ok());
    for (std::int32_t x = 10; x <= 12; ++x) {
        REQUIRE(map.place(*g.buildings.by_id(22302), x, 13, 0, 0).ok());
    }
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.island = 1;
    CHECK(!engine.ore_mountain(p.island, 11, 12));  // no deposit yet
    assets::IslandHeader::Deposit vein;
    vein.ware = assets::ware::kOre;
    vein.x = 10;
    vein.y = 10;
    vein.amount = 100;
    g.world.island(1).header.deposits.push_back(vein);
    CHECK(engine.ore_mountain(p.island, 11, 12));
    CHECK(!engine.ore_mountain(p.island, 11, 13));  // a slope, not the rock
    CHECK(!engine.ore_face_left(p, p.island, 11, 13, 11, 12));
    CHECK(!engine.ore_face_left(p, p.island, 10, 13, 10, 12));
    // The first site (ship-only start) takes the same rule: no quarry slope while the quarry would
    // take the mine's last face.
    g.world.island(1).explore(kComputer);
    CHECK(!engine.quarry_slope(p, 1));
    // Slopes along the east side too (column 13): two of them out of the quarry's reach.
    for (std::int32_t y = 10; y <= 12; ++y) {
        REQUIRE(map.place(*g.buildings.by_id(22302), 13, y, 0, 0).ok());
    }
    CHECK(engine.ore_face_left(p, p.island, 11, 13, 11, 12));
    CHECK(engine.quarry_slope(p, 1));  // room for a quarry and a mine face
    // Built over (13,10..11), only 13,12 is left there: no place for the mine.
    REQUIRE(map.place(*g.buildings.by_id(kTree), 13, 10, 0, 0).ok());
    REQUIRE(map.place(*g.buildings.by_id(kTree), 13, 11, 0, 0).ok());
    CHECK(!engine.ore_face_left(p, p.island, 11, 13, 11, 12));
    CHECK(!engine.quarry_slope(p, 1));
    // An iron mine there instead: the deposit has its mine, quarries may take the rest.
    REQUIRE(map.place(*g.buildings.by_id(22401), 13, 10, 0, 0).ok());
    CHECK(engine.ore_face_left(p, p.island, 11, 13, 11, 12));
    g.world.island(1).header.deposits.back().amount = 0;
    CHECK(!engine.ore_mountain(p.island, 11, 12));  // a spent vein needs no mine
}

TEST_CASE("ai: an improved computer's guard leaves soldiers on their way aboard a ship") {
    // Attack ships board the soldiers at the home Kontor; the guard sent them back to its post every
    // few seconds, so the ships sailed empty. The original's guard takes them as before.
    for (const bool original : {true, false}) {
        Game g;
        sim::Rules rules;
        rules.bugs.classic_ai = original;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        const sim::Target post = sim::Target::spot(41, 41);
        sim::Soldier soldier;
        soldier.owner = kComputer;
        CHECK(engine.guard_takes(soldier, post));
        soldier.target = post;
        CHECK(!engine.guard_takes(soldier, post));
        soldier.target = sim::Target::building(1, 4, 4);
        CHECK(!engine.guard_takes(soldier, post));
        soldier.target = sim::Target::other_ship(7);
        CHECK(engine.guard_takes(soldier, post) == original);
    }
}

TEST_CASE("ai: an improved computer lands soldiers at its city where they can walk into the city") {
    // At a Kontor walled in by the city's own wall the nearest cell to land on can be a pocket cut
    // off from the city: the computer sails to water off the city's walkable land instead. Without
    // the wall it lands where it is.
    for (const bool walled : {false, true}) {
        Game g;
        g.buildings =
            make_buildings(kWallRecords + "  @Nummer: 18\n  Id: 20701\n  Kind: 14\n  Gfx: 35\n  Size: 2, 2\n");
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s);
        const sim::City* city = computer_city(g);
        REQUIRE(city != nullptr);
        REQUIRE(city->warehouse_x.has_value());
        REQUIRE(city->warehouse_y.has_value());
        sim::IslandMap& map = g.world.island(city->island).map;
        // The Kontor (2 x 3) on the beach's land side, the city's road along its west side.
        const std::int32_t kx = *city->warehouse_x;
        const std::int32_t ky = *city->warehouse_y;
        REQUIRE(map.place(*g.buildings.by_id(20701), kx - 6, ky + 1, 0, 0, kComputer, city->index).ok());
        const std::int32_t below = ky + 3;  // the row below the Kontor
        if (walled) {
            // A pocket of the two tiles below the Kontor, between the wall and the beach.
            for (const auto& [x, y] :
                 {std::pair{kx - 1, below}, std::pair{kx, below + 1}, std::pair{kx + 1, below + 1}}) {
                REQUIRE(map.place(*g.buildings.by_id(22501), x, y, 0, 0, kComputer, city->index).ok());
            }
        }
        sim::Ship& ship = g.world.ships().front();
        const sim::WorldIsland& isl = g.world.islands()[city->island];
        ship.x = static_cast<std::uint16_t>(static_cast<std::int32_t>(isl.x) + kx + 3);
        ship.y = static_cast<std::uint16_t>(static_cast<std::int32_t>(isl.y) + below);
        const auto cell = s.military().landing_cell(ship);
        REQUIRE(cell.has_value());
        REQUIRE(cell->first / 2 - static_cast<std::int32_t>(isl.x) == kx + 1);
        REQUIRE(cell->second / 2 - static_cast<std::int32_t>(isl.y) == below);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        const auto shore = engine.landing_shore(p, ship, *city);
        CHECK(shore.has_value() == walled);
        if (shore) {
            // From there the soldiers land outside the pocket.
            sim::Ship there = ship;
            there.x = static_cast<std::uint16_t>(shore->x);
            there.y = static_cast<std::uint16_t>(shore->y);
            const auto landed = s.military().landing_cell(there);
            REQUIRE(landed.has_value());
            const std::int32_t ly = landed->second / 2 - static_cast<std::int32_t>(isl.y);
            CHECK((ly < ky || ly > below + 1));
        }
    }
}

TEST_CASE("ai: a landing finds no beach on a coast walled all along") {
    // The beach is where soldiers land against a city; a wall on a beach tile takes it, so a city
    // whose whole coast is walled leaves the attacker no beach, and plan_landing ends the mission.
    for (const bool walled : {false, true}) {
        Game g;
        g.buildings = make_buildings(kWallRecords);
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s);
        const sim::City* city = computer_city(g);
        REQUIRE(city != nullptr);
        sim::IslandMap& map = g.world.island(city->island).map;
        std::uint32_t walls = 0;
        if (walled) {
            for (std::int32_t y = 0; y < 50; ++y) {
                walls += map.place(*g.buildings.by_id(22501), 46, y, 0, 0, kComputer, city->index).ok() ? 1U : 0U;
            }
            REQUIRE(walls > 40);
        }
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kHuman;  // the attacker
        CHECK(engine.landing_beach(p, *city).has_value() == !walled);
    }
}

TEST_CASE("ai: an improved computer moves its ship to where the soldiers at the Kontor can board it") {
    // Soldiers go on board only within the engine's boarding range of the ship. The ship lies off
    // the quay strip below the Kontor; walls close that strip off from the land behind the Kontor,
    // where the soldiers stand, so the Kontor itself separates them. The computer moves the ship to
    // water off the soldiers' walkable shore. Without the walls the soldiers reach the ship where it is.
    for (const bool walled : {false, true}) {
        Game g;
        g.buildings = make_buildings(kWallRecords);
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s);
        const sim::City* city = computer_city(g);
        REQUIRE(city != nullptr);
        REQUIRE(city->warehouse_x.has_value());
        REQUIRE(city->warehouse_y.has_value());
        sim::IslandMap& map = g.world.island(city->island).map;
        const std::int32_t kx = *city->warehouse_x;
        const std::int32_t ky = *city->warehouse_y;
        const std::int32_t quay = ky + 3;  // the first row below the Kontor (2 x 3)
        if (walled) {
            // The strip below the Kontor, closed on the west and two rows further down.
            for (const auto& [x, y] : {std::pair{kx - 1, quay}, std::pair{kx - 1, quay + 2}, std::pair{kx, quay + 2},
                                       std::pair{kx + 1, quay + 2}}) {
                REQUIRE(map.place(*g.buildings.by_id(22501), x, y, 0, 0, kComputer, city->index).ok());
            }
        }
        const sim::WorldIsland& isl = g.world.islands()[city->island];
        sim::Soldier soldier;  // above the Kontor
        soldier.place_cell(2 * (static_cast<std::int32_t>(isl.x) + kx),
                           2 * (static_cast<std::int32_t>(isl.y) + ky - 3));
        soldier.owner = kComputer;
        soldier.island = city->island;
        g.world.add_soldier(soldier);
        const std::vector<std::uint32_t> soldiers{g.world.soldiers().back().id};
        sim::Ship& ship = g.world.ships().front();
        ship.x = static_cast<std::uint16_t>(static_cast<std::int32_t>(isl.x) + kx + 3);
        ship.y = static_cast<std::uint16_t>(static_cast<std::int32_t>(isl.y) + quay + 4);
        // A tile of the strip, touching the Kontor, is within boarding range of the ship: within
        // the 7 cells a soldier's way to it ends at, not only the 9 it boards from (trace trX: a ship
        // 8 cells from the soldiers' shore waited 80 tries, nobody walked to it).
        REQUIRE(sim::Military::boards_from(ship, 2 * (static_cast<std::int32_t>(isl.x) + kx + 1),
                                           2 * (static_cast<std::int32_t>(isl.y) + quay + 1)));
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        const auto water = engine.boarding_water(p, ship, *city, soldiers);
        CHECK(water.has_value() == walled);
        if (water) {
            // From there a tile above the strip, where the soldier can walk, is within boarding range.
            sim::Ship there = ship;
            there.x = static_cast<std::uint16_t>(water->x);
            there.y = static_cast<std::uint16_t>(water->y);
            CHECK(static_cast<std::int32_t>(there.y) - static_cast<std::int32_t>(isl.y) < quay);
            bool boards = false;
            for (std::int32_t y = ky - 4; y < quay; ++y) {
                for (std::int32_t x = kx - 1; x < kx + 2; ++x) {
                    boards = boards || sim::Military::boards_from(there, 2 * (static_cast<std::int32_t>(isl.x) + x),
                                                                  2 * (static_cast<std::int32_t>(isl.y) + y));
                }
            }
            CHECK(boards);
        }
    }
}

TEST_CASE("ai: soldiers behind a computer's walled coast board from behind the wall") {
    // Feedback 18, K3: the whole coast walled, the quay below the Kontor closed off; the soldiers
    // above the Kontor reach no beach. The ship moves to water off the wall they can walk up to.
    Game g;
    g.buildings = make_buildings(kWallRecords);
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s);
    const sim::City* city = computer_city(g);
    REQUIRE(city != nullptr);
    REQUIRE(city->warehouse_x.has_value());
    REQUIRE(city->warehouse_y.has_value());
    sim::IslandMap& map = g.world.island(city->island).map;
    const std::int32_t kx = *city->warehouse_x;
    const std::int32_t ky = *city->warehouse_y;
    const std::int32_t quay = ky + 3;
    for (std::int32_t y = 0; y < 50; ++y) {
        if (y < ky || y > ky + 2) {
            (void)map.place(*g.buildings.by_id(22501), 46, y, 0, 0, kComputer, city->index);
        }
    }
    for (const auto& [x, y] :
         {std::pair{kx - 1, quay}, std::pair{kx - 1, quay + 2}, std::pair{kx, quay + 2}, std::pair{kx + 1, quay + 2}}) {
        (void)map.place(*g.buildings.by_id(22501), x, y, 0, 0, kComputer, city->index);
    }
    const sim::WorldIsland& isl = g.world.islands()[city->island];
    sim::Soldier soldier;  // above the Kontor
    soldier.place_cell(2 * (static_cast<std::int32_t>(isl.x) + kx), 2 * (static_cast<std::int32_t>(isl.y) + ky - 3));
    soldier.owner = kComputer;
    soldier.island = city->island;
    g.world.add_soldier(soldier);
    const std::vector<std::uint32_t> soldiers{g.world.soldiers().back().id};
    sim::Ship& ship = g.world.ships().front();
    ship.x = static_cast<std::uint16_t>(static_cast<std::int32_t>(isl.x) + kx + 3);
    ship.y = static_cast<std::uint16_t>(static_cast<std::int32_t>(isl.y) + quay + 4);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    const auto water = engine.boarding_water(p, ship, *city, soldiers);
    REQUIRE(water.has_value());
    // Off the wall, east of column 46, not at the closed quay below the Kontor.
    CHECK(static_cast<std::int32_t>(water->x) - static_cast<std::int32_t>(isl.x) > 46);
    CHECK(static_cast<std::int32_t>(water->y) - static_cast<std::int32_t>(isl.y) < quay);
}

TEST_CASE("ai: a soldier's way on board ends within 7 cells of the ship, so the computer counts no farther") {
    // Trace trX: a ship lay 8 cells from the nearest cell its soldiers could walk to. They board
    // from up to 9 cells (arrived()), but their way to the ship ends within kFriendlyGoal, 7, and
    // no way ended there: each order failed, 80 tries long. boards_from, which boarding_water
    // asks, holds to the way's end.
    sim::Ship ship = sim::make_ship("Ship", 50, 50, 21, kComputer, 2);
    CHECK(sim::Military::boards_from(ship, 2 * 50 + 1, 2 * 50 + 1 + 7));
    CHECK(!sim::Military::boards_from(ship, 2 * 50 + 1, 2 * 50 + 1 + 8));
    CHECK(!sim::Military::boards_from(ship, 2 * 50 - 8, 2 * 50));
}

TEST_CASE("ai: an improved computer's troop ship sails on to land its soldiers instead of chasing ships") {
    // Raids, attacks and landings fight on the way by an attack move. With soldiers aboard the ship
    // sails on to land them by a plain move, as a player steers a troop ship.
    std::uint8_t soldier = 0;
    for (std::uint32_t w = 1; w < 256 && soldier == 0; ++w) {
        soldier = assets::is_soldier_ware(w) ? static_cast<std::uint8_t>(w) : std::uint8_t{0};
    }
    REQUIRE(soldier != 0);
    for (const bool classic : {false, true}) {
        Game g;
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::Ship& ship = g.world.ships().front();
        for (sim::CargoSlot& c : ship.cargo) {
            c = sim::CargoSlot{};
        }
        CHECK(engine.attack_move_for(ship, 7) == !classic);
        CHECK(engine.attack_move_for(ship, 5) == !classic);
        CHECK(!engine.attack_move_for(ship, 2));
        REQUIRE(!ship.cargo.empty());
        ship.cargo.front().ware = soldier;
        ship.cargo.front().amount = 1;
        CHECK(!engine.attack_move_for(ship, 7));
        CHECK(!engine.attack_move_for(ship, 3));
    }
}

TEST_CASE("ai: a computer finds no way for its ship to water cut off from the sea") {
    // A lake on the island is water a ship cannot sail to from the sea.
    Game g(true, 10000, true);
    sim::Simulation s(g.world, g.buildings, g.figures);
    const sim::Ship& ship = g.world.ships().front();
    const sim::WorldIsland& isl = g.world.islands().back();
    const auto x = static_cast<std::int32_t>(isl.x);
    const auto y = static_cast<std::int32_t>(isl.y);
    const sim::SeaMap& sea = s.fleet().sea();
    const std::uint32_t own = sea.water_of_ship(ship.x, ship.y);
    REQUIRE(own != sim::SeaMap::kNoRegion);
    REQUIRE(sea.sailable(x + 28, y + 25));
    CHECK(sea.water_at(x + 28, y + 25) != own);
    CHECK(sea.water_at(x + 48, y + 25) == own);
    CHECK(sea.water_at(x + 20, y + 25) == sim::SeaMap::kNoRegion);
}

TEST_CASE("ai: a ship finds the water to fetch soldiers from however far away it is") {
    // Issue 1235: a ship more than 80 tiles off found no water and never came. The soldiers stand on
    // a strip behind trees, with the sea in boarding range but no beach beside them.
    for (const std::uint16_t ship_x : {std::uint16_t{86}, std::uint16_t{280}}) {
        Game g(true, 10000, false, 26, 300);
        sim::IslandMap& map = g.world.island(static_cast<std::uint16_t>(g.world.islands().size() - 1)).map;
        for (std::int32_t y = 0; y < 50; ++y) {
            REQUIRE(map.place(*g.buildings.by_id(kTree), 45, y, 0, 0).ok());
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        const sim::WorldIsland& isl = g.world.islands().back();
        sim::Soldier soldier;
        soldier.place_cell(2 * (static_cast<std::int32_t>(isl.x) + 44), 2 * (static_cast<std::int32_t>(isl.y) + 25));
        soldier.owner = kComputer;
        soldier.island = static_cast<std::uint16_t>(g.world.islands().size() - 1);
        g.world.add_soldier(soldier);
        sim::Ship& ship = g.world.ships().front();
        ship.x = ship_x;
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        const auto water = engine.boarding_water(p, ship, soldier.island, {g.world.soldiers().back().id});
        REQUIRE(water.has_value());
        CHECK(water->x == isl.x + 47);
    }
}

TEST_CASE("ai: an improved computer keeps units in a castle whose way out is cut off from the Kontor") {
    // Released units step out next to the castle and walk to the Kontor. A castle behind the wood
    // with no road through it lets them out where they could not leave: they stay inside.
    for (const bool thin : {false, true}) {
        Game g;
        g.buildings = make_buildings("  @Nummer: 13\n  Id: 20701\n  Kind: 14\n  Gfx: 35\n  Size: 2, 2\n");
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s);
        const sim::City* city = computer_city(g);
        REQUIRE(city != nullptr);
        REQUIRE(city->warehouse_x.has_value());
        REQUIRE(city->warehouse_y.has_value());
        sim::IslandMap& map = g.world.island(city->island).map;
        const auto kx = static_cast<std::uint16_t>(*city->warehouse_x);
        const auto ky = static_cast<std::uint16_t>(*city->warehouse_y);
        // One by the Kontor, one west of the wood (columns 32..43), both in the city's land.
        const std::array<std::pair<std::uint16_t, std::uint16_t>, 2> castles{
            {{kx, static_cast<std::uint16_t>(ky + 5)}, {20, ky}}};
        // A wood of one row of trees too.
        const assets::BuildingType* ground = g.buildings.by_sprite(map.top(31, ky).sprite);
        REQUIRE(ground != nullptr);
        for (std::uint32_t ty = 0; thin && ty < map.height(); ++ty) {
            for (std::uint32_t tx = 33; tx < 44; ++tx) {
                const assets::BuildingType* tree = g.buildings.by_sprite(map.top(tx, ty).sprite);
                if (tree != nullptr && tree->kind == sim::kind::kForest) {
                    REQUIRE(map.place(*ground, static_cast<std::int32_t>(tx), static_cast<std::int32_t>(ty), 0, 0,
                                      sim::kNoPlayer, map.top(tx, ty).city)
                                .ok());
                }
            }
        }
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        for (std::size_t i = 0; i < castles.size(); ++i) {
            const auto [x, y] = castles[i];
            for (std::uint32_t ty = y; ty < y + 2U; ++ty) {
                for (std::uint32_t tx = x; tx < x + 2U; ++tx) {
                    map.set_city(tx, ty, city->index, kComputer);
                }
            }
            REQUIRE(map.place(*g.buildings.by_id(20701), x, y, 0, 0, kComputer, city->index).ok());
            sim::ai::CastleEntry e;
            e.x = x;
            e.y = y;
            CHECK(engine.way_out(p, city->island, e) == (i == 0));
            // A road through the city's wood lets them out.
            for (std::uint32_t tx = 22; tx < 44; ++tx) {
                map.set_city(tx, ky, city->index, kComputer);
            }
            engine.open_way(p, city->island, e);
            CHECK(engine.way_out(p, city->island, e));
            // Never as a lone piece of road, which the sweep would tear down.
            const auto road = [&](std::uint32_t tx, std::uint32_t ty) {
                const assets::BuildingType* b = g.buildings.by_sprite(map.top(tx, ty).sprite);
                return b != nullptr && b->kind == sim::kind::kRoad;
            };
            for (std::uint32_t ty = 1; ty + 1 < map.height(); ++ty) {
                for (std::uint32_t tx = 1; tx + 1 < map.width(); ++tx) {
                    CHECK((!road(tx, ty) || road(tx - 1, ty) || road(tx + 1, ty) || road(tx, ty - 1) ||
                           road(tx, ty + 1)));
                }
            }
        }
    }
}

TEST_CASE("ai: an improved computer tells its warships from its trade ships by type, not by cannons") {
    // An armed trade ship and an unarmed warship lie idle at sea. The improved computer sends the
    // warship on patrol and keeps the trade ship for the supply; the original's sends the ship with
    // the most cannons, here the trade ship.
    for (const bool original : {true, false}) {
        Game g;
        const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
        auto figures = assets::FigureTable::from_cod(assets::cod::parse(
            "Objekt: FIGUR\n"
            "  Nummer: 21\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 4\n  Maxkanon: 6\n  Speed: 500\n"
            "  Drehtime: 0.13\n  Maxenergy: 50\n  Hitpoint: 2.0\n  Preis: 1000\n  Rohstoff: 23\n  Rohmenge: 25\n"
            "  Nummer: 25\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 3\n  Maxkanon: 8\n  Speed: 550\n"
            "  Drehtime: 0.13\n  Maxenergy: 65\n  Hitpoint: 2.0\n  Shotradius: 7\n  Shottime: 1.0\n  Worktime: 5.0\n"
            "  Stirbtime: 4.0\n"
            "EndObj\n",
            types));
        REQUIRE(figures.ok());
        g.figures = std::move(figures).value();
        sim::Rules rules;
        rules.bugs.classic_ai = original;
        rules.reveal_resources = true;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        found_city(g, s);
        g.world.erase_ships([](const sim::Ship& ship) { return ship.owner == kComputer; });
        sim::Ship& trader = g.add_ship(kComputer, 70, 80);
        trader.cannons = 6;
        const std::uint32_t merchant = trader.id;
        sim::Ship& war = g.add_ship(kComputer, 76, 80);
        war.figure = assets::figure::ship_figure(assets::figure::kFirstWarship);
        war.cannons = 0;
        const std::uint32_t warship = war.id;
        std::uint32_t first = 0;
        REQUIRE(run_until(s, 120'000, [&] {
            for (const std::uint32_t id : {merchant, warship}) {
                const sim::Ship* ship = g.world.ship(id);
                if (first == 0 && ship != nullptr && ship->route.active) {
                    first = id;
                }
            }
            return first != 0;
        }));
        CHECK(first == (original ? merchant : warship));
        if (!original) {
            // The trade ship is not made a guard of the home island while it waits for a supply run.
            run(s, 120'000);
            const sim::Ship* ship = g.world.ship(merchant);
            REQUIRE(ship != nullptr);
            CHECK(!ship->route.active);
        }
    }
}

TEST_CASE("ai: an enemy team is pressed by whoever is no weaker, whatever the mood (Open1602)") {
    namespace stance = sim::ai::stance;
    sim::ai::StanceInput in;
    in.team_enemy = true;
    in.near = true;
    in.own = 50;
    in.press = 150;
    for (const std::int32_t mood : {-100, 0, 100}) {
        in.mood = mood;
        in.theirs = 0;  // unarmed
        CHECK(sim::ai::stance_step(in).stance == stance::kPressure);
        in.theirs = 20;
        CHECK(sim::ai::stance_step(in).stance == stance::kPressure);
        in.theirs = 50;
        CHECK(sim::ai::stance_step(in).stance == stance::kPressure);
        in.theirs = 51;
        CHECK(sim::ai::stance_step(in).stance == stance::kHostile);
    }
    in.theirs = 0;
    in.own = 0;
    CHECK(sim::ai::stance_step(in).stance == stance::kHostile);
    in.own = 50;
    in.near = false;
    CHECK(sim::ai::stance_step(in).stance == stance::kHostile);
}

TEST_CASE("ai: an improved computer keeps pressing a rival until it likes it, the original's presses only at mood 0") {
    // A sale at the rival's Kontor lifts the mood a little above 0; the original's pressure ended
    // with it and came back as the mood fell, so a war plan rarely saw it.
    namespace stance = sim::ai::stance;
    sim::ai::StanceInput in;
    in.near = true;
    in.own = 50;
    in.theirs = 20;
    in.press = 150;
    for (const bool improved : {false, true}) {
        in.latch = improved;
        // Enter: only at mood 0 or below, from any stance.
        in.previous = stance::kNeutral;
        in.mood = 0;
        CHECK(sim::ai::stance_step(in).stance == stance::kPressure);
        CHECK(!sim::ai::stance_step(in).held);
        in.mood = 1;
        CHECK(sim::ai::stance_step(in).stance == stance::kNeutral);
        // Hold: from pressure, while the mood stays up to a partner's.
        in.previous = stance::kPressure;
        for (const std::int32_t mood : {1, 10, 20}) {
            in.mood = mood;
            const sim::ai::StanceStep step = sim::ai::stance_step(in);
            CHECK(step.stance == (improved ? stance::kPressure : stance::kNeutral));
            CHECK(step.held == improved);
        }
        // Leave: a partner's mood, an alliance, a rival no longer near or no longer weaker.
        in.mood = 21;
        CHECK(sim::ai::stance_step(in).stance == stance::kPartner);
        in.mood = 5;
        in.allied = true;
        CHECK(sim::ai::stance_step(in).stance == stance::kPartner);
        in.allied = false;
        in.near = false;
        CHECK(sim::ai::stance_step(in).stance == stance::kNeutral);
        in.near = true;
        in.theirs = 40;
        CHECK(sim::ai::stance_step(in).stance == stance::kNeutral);
        in.theirs = 20;
    }
}

TEST_CASE("ai: the aggressor rolls more often on higher difficulty") {
    // The war comes at one look of many, more often on harder levels, the same for the same game.
    const auto wars = [](std::uint8_t level) {
        std::uint32_t n = 0;
        for (std::uint64_t t = 0; t < 8000; ++t) {
            n += sim::ai::aggressor_roll(sim::Random(1602, 8), t * 30'000, 1, level) ? 1U : 0U;
        }
        return n;
    };
    const std::uint32_t easy = wars(0);
    const std::uint32_t hard = wars(3);
    CHECK(easy > 1700);  // one in four
    CHECK(easy < 2300);
    CHECK(easy < wars(1));
    CHECK(wars(1) < wars(2));
    CHECK(wars(2) < hard);
    CHECK(hard == 8000);
    CHECK(wars(3) == hard);
}

TEST_CASE("ai: an improved computer goes to war below its gold reserve only on an income that carries the war") {
    // war_supplied's gold term: the reserve in hand, or an income that carries the army's upkeep at
    // war, the test war_plan makes before it declares, with gold for the first landing. The original's computers pass
    // it always.
    sim::ai::WarGold g;
    g.money = 3500;
    g.reserve = 5000;
    g.floor = 3500;  // the broke line and the first landing's ship
    g.pays_upkeep = true;
    g.civil_income = 40;
    g.military_cost = 20;
    g.arming_budget = 30;
    g.net_income = 20;
    for (const bool improved : {false, true}) {
        g.improved = improved;
        // Carried: income above 0 and the upkeep within the arming budget.
        CHECK(sim::ai::war_carried(g));
        CHECK(sim::ai::war_gold(g));
        // Not carried: the upkeep beyond the budget, or the cities losing gold.
        g.military_cost = 31;
        CHECK(!sim::ai::war_carried(g));
        CHECK(sim::ai::war_gold(g) == !improved);
        g.military_cost = 20;
        g.civil_income = -1;
        CHECK(!sim::ai::war_carried(g));
        CHECK(sim::ai::war_gold(g) == !improved);
        // The reserve in hand passes whatever the income.
        g.money = 5000;
        CHECK(sim::ai::war_gold(g));
        // Below the floor an income does not do: the first landing would end the war.
        g.civil_income = 40;
        g.money = 3499;
        CHECK(sim::ai::war_carried(g));
        CHECK(sim::ai::war_gold(g) == !improved);
        g.money = 3500;
        // Nor an income that falls: the broke test would end the war under the line.
        g.net_income = -1;
        CHECK(sim::ai::war_carried(g));
        CHECK(sim::ai::war_gold(g) == !improved);
        g.net_income = 20;
        // Without upkeep (Rules) the income test does not apply.
        g.pays_upkeep = false;
        g.military_cost = 99;
        CHECK(sim::ai::war_carried(g));
        g.pays_upkeep = true;
        g.military_cost = 20;
    }
}

TEST_CASE("ai: the aggressor counts its landing's income towards the floor, never a falling one") {
    // Gap A, lever 1: nine in ten of its surprise wars were held back with the floor out of reach in
    // hand alone, the army carried and the income positive.
    sim::ai::WarGold g;
    g.improved = true;
    g.money = 300;
    g.reserve = 5000;
    g.floor = 3300;
    g.civil_income = 150;
    g.arming_budget = 30;
    g.net_income = 150;
    g.earned_income = 150;
    CHECK(!sim::ai::war_gold(g));  // the others: cash alone
    g.window = 20;
    CHECK(sim::ai::war_gold(g));  // 300 + 20 x 150 = 3300
    g.money = 299;
    CHECK(!sim::ai::war_gold(g));
    g.money = 300;
    g.earned_income = -1;  // review round 5: purchases beyond the taxes, the gold falls
    CHECK(!sim::ai::war_gold(g));
    g.earned_income = 100;  // the window counts the income with the trade
    CHECK(!sim::ai::war_gold(g));
    g.money = 1300;
    CHECK(sim::ai::war_gold(g));
    g.money = 300;
    g.earned_income = 150;
    g.net_income = -1;  // a falling income counts for nothing, and holds the war back
    CHECK(!sim::ai::war_gold(g));
    g.net_income = 150;
    g.military_cost = 31;  // nor without the army carried
    CHECK(!sim::ai::war_gold(g));
}

TEST_CASE("ai view: own cities, and the others' only on islands the viewer discovered") {
    Game g;
    sim::City own;
    own.island = 1;
    own.owner = kComputer;
    own.inhabitants = {40};
    g.world.add_city(own);
    sim::City other;
    other.island = 0;
    other.owner = kHuman;
    other.inhabitants = {90};
    g.world.add_city(other);
    sim::House h;
    h.island = 0;
    h.city = 0;
    g.world.add_house(h);
    h.x = 2;
    g.world.add_house(h);
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    const sim::ai::View v = engine.view(p);
    CHECK(v.own_city_count() == 1);
    CHECK(v.own_population() == 40);
    REQUIRE(v.own_cities().size() == 1);
    CHECK(v.own_cities().front()->island == 1);
    // The human's city stands on an island the computer has not discovered.
    CHECK(v.seen_city_count(kHuman) == 0);
    CHECK(v.seen_houses(kHuman) == 0);
    g.world.island(0).discover(kComputer);
    CHECK(v.seen_city_count(kHuman) == 1);
    CHECK(v.seen_houses(kHuman) == 2);
    // Its own cities it always sees.
    CHECK(v.seen_city_count(kComputer) == 1);
    // What a foreign city makes is not the viewer's statistics.
    CHECK(v.own_supply(*g.world.city(0, 0), assets::ware::kCloth) == 0);
}

TEST_CASE("ai view: an island's crops once explored, its outline always") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    const sim::ai::View v = engine.view(p);
    CHECK(!v.knows_island(1));
    CHECK(!v.fertility(1, assets::ware::kSpiceField).has_value());
    const std::uint32_t size = v.island_size(1);
    g.world.island(1).discover(kComputer);
    CHECK(v.island_size(1) == size);
    CHECK(v.knows_island(1));
    CHECK(!v.knows_crops(1));
    CHECK(!v.fertility(1, assets::ware::kSpiceField).has_value());
    g.world.island(1).explore(kComputer);
    REQUIRE(v.fertility(1, assets::ware::kSpiceField).has_value());
    CHECK(*v.fertility(1, assets::ware::kSpiceField) == 128);  // every crop grows there fully
    CHECK(!v.fertility(99, assets::ware::kSpiceField).has_value());
}

TEST_CASE("ai view: what an island grows and its free veins only once its crops are known") {
    Game g;
    assets::IslandHeader::Deposit vein;
    vein.ware = assets::ware::kGold;
    vein.x = 20;
    vein.y = 20;
    vein.amount = 100;
    g.world.island(1).header.deposits.push_back(vein);
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    const sim::ai::View v = engine.view(p);
    g.world.island(1).discover(kComputer);  // seen, not explored: the crops are still unknown
    CHECK(!v.grows(1, assets::ware::kSpiceField));
    CHECK(!v.grows(1, assets::ware::kGold));
    CHECK(v.full_crops(1) == 0);
    CHECK(!v.free_deposit(1, assets::ware::kGold));
    g.world.island(1).explore(kComputer);
    CHECK(v.grows(1, assets::ware::kSpiceField));
    CHECK(v.grows(1, assets::ware::kGold));  // a big vein
    CHECK(!v.grows(1, assets::ware::kOre));  // no ore vein
    CHECK(v.full_crops(1) == 6);             // every crop grows there fully
    CHECK(v.free_deposit(1, assets::ware::kGold));
    CHECK(!v.free_deposit(1, assets::ware::kOre));
    CHECK(!v.free_deposit(99, assets::ware::kGold));
}

TEST_CASE("ai view: another player's soldiers count only on an island the viewer discovered") {
    // Below the hardest level a computer sees the soldiers ashore on islands it discovered, not those
    // elsewhere (P1.5); the hardest level and the owner itself see all of them.
    for (const std::uint8_t difficulty : {std::uint8_t{2}, std::uint8_t{3}}) {
        Game g;
        sim::World::GameSettings settings = g.world.game_settings();
        settings.difficulty = difficulty;
        g.world.set_game_settings(settings);
        g.world.add_soldier(
            sim::make_soldier(40, 30, static_cast<std::uint16_t>(assets::FigureTable::kUnitFamilies[0]), kHuman, 1));
        g.world.add_soldier(
            sim::make_soldier(41, 30, static_cast<std::uint16_t>(assets::FigureTable::kUnitFamilies[0]), kHuman, 1));
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        sim::ai::AiPlayer h;
        h.player = kHuman;
        const sim::ai::View v = engine.view(p);
        const sim::ai::View self = engine.view(h);
        const bool hardest = difficulty == 3;
        REQUIRE(!g.world.islands()[1].discovered_by(kComputer));
        CHECK(v.omniscient_level() == hardest);
        CHECK(self.seen_soldiers_on(kHuman, 1) == 2);
        CHECK(v.seen_soldiers_on(kHuman, 1) == (hardest ? 2U : 0U));
        CHECK(v.seen_army(kHuman) == (hardest ? self.seen_army(kHuman) : 0U));
        CHECK(v.strength(kHuman) <= self.strength(kHuman));
        g.world.island(1).discover(kComputer);
        CHECK(v.seen_soldiers_on(kHuman, 1) == 2);
        CHECK(v.seen_army(kHuman) == self.seen_army(kHuman));
        CHECK(v.seen_soldiers_on(kHuman, 99) == 0);
    }
}

TEST_CASE("ai view: soldiers on an island with a city of the viewer's own count, discovered or not") {
    // A computer's own city island need not carry the discovered flag; a human sees the soldiers
    // there all the same (P1.5b: seen_army by knows_island, as seen_soldiers_on).
    Game g;
    sim::World::GameSettings settings = g.world.game_settings();
    settings.difficulty = 2;
    g.world.set_game_settings(settings);
    sim::City own;
    own.island = 1;
    own.owner = kComputer;
    g.world.add_city(own);
    g.world.add_soldier(
        sim::make_soldier(40, 30, static_cast<std::uint16_t>(assets::FigureTable::kUnitFamilies[0]), kHuman, 1));
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    sim::ai::AiPlayer h;
    h.player = kHuman;
    REQUIRE(!g.world.islands()[1].discovered_by(kComputer));
    REQUIRE(!engine.view(p).omniscient_level());
    CHECK(engine.view(p).seen_soldiers_on(kHuman, 1) == 1);
    CHECK(engine.view(p).seen_army(kHuman) == engine.view(h).seen_army(kHuman));
}

TEST_CASE("ai view: a partner's Kontor offer only while known, and the hardest level is the one that sees all") {
    constexpr std::uint8_t kWare = assets::ware::kCloth;
    constexpr std::uint32_t kTon = 32;
    for (const std::uint8_t difficulty : {std::uint8_t{2}, std::uint8_t{3}}) {
        Game g;
        sim::World::GameSettings settings = g.world.game_settings();
        settings.difficulty = difficulty;
        g.world.set_game_settings(settings);
        sim::City c;
        c.island = 1;
        c.owner = kHuman;
        g.world.add_city(c);
        sim::City* city = g.world.city(1, 0);
        REQUIRE(city != nullptr);
        city->ensure_ware(kWare);
        city->trade.resize(std::size_t{kWare} + 1);
        city->trade[kWare].sell = true;
        city->trade[kWare].sell_price = 42;
        city->trade[kWare].keep = 10 * kTon;
        city->goods[kWare] = 30 * kTon;
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        const sim::ai::View v = engine.view(p);
        const bool hardest = difficulty == 3;
        CHECK(v.omniscient_level() == hardest);
        CHECK(v.kontor_offer(*city, kWare).has_value() == hardest);
        g.world.island(1).discover(kComputer);
        const auto offer = v.kontor_offer(*city, kWare);
        REQUIRE(offer.has_value());
        CHECK(offer->price == 42);
        CHECK(offer->offered == 20U * kTon);
        // What it does not sell, and an own Kontor, offer nothing here.
        CHECK(!v.kontor_offer(*city, assets::ware::kTools).has_value());
        city->owner = kComputer;
        CHECK(!v.kontor_offer(*city, kWare).has_value());
    }
}

TEST_CASE("ai view: only the hardest level and the original's computers see what a human does not (P1.7)") {
    // One human city, two soldiers and nothing else on an island the computer has not discovered:
    // every level below the hardest sees none of it, the hardest and the original's computers all.
    for (const bool classic : {false, true}) {
        for (std::uint8_t difficulty = 0; difficulty < sim::NewGameOptions::kDifficulties; ++difficulty) {
            Game g;
            sim::World::GameSettings settings = g.world.game_settings();
            settings.difficulty = difficulty;
            g.world.set_game_settings(settings);
            sim::City c;
            c.island = 1;
            c.owner = kHuman;
            c.inhabitants = {40};
            g.world.add_city(c);
            for (const std::uint32_t x : {40U, 41U}) {
                g.world.add_soldier(sim::make_soldier(
                    x, 30, static_cast<std::uint16_t>(assets::FigureTable::kUnitFamilies[0]), kHuman, 1));
            }
            sim::Rules rules;
            rules.bugs.classic_ai = classic;
            sim::Simulation s(g.world, g.buildings, g.figures, rules);
            sim::ai::State state;
            sim::ai::Engine engine(s, state);
            sim::ai::AiPlayer p;
            p.player = kComputer;
            sim::ai::AiPlayer h;
            h.player = kHuman;
            const sim::ai::View v = engine.view(p);
            const sim::ai::View self = engine.view(h);
            const bool all = classic || difficulty + 1 == sim::NewGameOptions::kDifficulties;
            REQUIRE(!g.world.islands()[1].discovered_by(kComputer));
            CHECK(v.omniscient_level() == all);
            CHECK(v.seen_city_count(kHuman) == (all ? 1U : 0U));
            CHECK(v.seen_soldiers_on(kHuman, 1) == (all ? 2U : 0U));
            CHECK(v.seen_army(kHuman) == (all ? self.seen_army(kHuman) : 0U));
            CHECK(v.knows_crops(1) == classic);  // crops: every island for the original's, by exploring else
            // The human itself sees all of its own on every level.
            CHECK(self.seen_city_count(kHuman) == 1);
            CHECK(self.seen_soldiers_on(kHuman, 1) == 2);
        }
    }
}

TEST_CASE("ai: a computer city's land use follows its tiles and its producers' work circles (PB.3)") {
    // A woodcutter's circle holds the trees it fells: work land. A stonemason fetches stone that
    // does not grow: its circle is none. Ruins are no land until cleared; a tile's picture changing
    // (as a field ripens) is taken again as well.
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 22407\n  Kind: 11\n  Gfx: 13\n  Size: 1, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 11\n    Ware: 54\n  EndObj\n"
        "  @Nummer: 14\n  Id: 20901\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 9\n    Rohstoff: 54\n    Interval: 20\n    Radius: 4\n"
        "  EndObj\n"
        "  @Nummer: 15\n  Id: 20903\n  Kind: 14\n  Gfx: 34\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 23\n    Rohstoff: 53\n    Interval: 20\n    Radius: 4\n"
        "  EndObj\n"
        "  @Nummer: 16\n  Id: 22601\n  Kind: 12\n  Gfx: 40\n  Size: 1, 1\n");
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s, 5'000);  // the Kontor at 44,16, a road west along row 17
    const sim::City* city = computer_city(g);
    REQUIRE(city != nullptr);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.island = city->island;
    p.city = city->index;
    sim::IslandMap& map = g.world.island(city->island).map;
    CHECK(engine.land_use(p).circles.empty());
    sim::BuildOrder order;
    order.player = kComputer;
    order.island = city->island;
    order.items = {{20901, 37, 18, 0, 0}};
    REQUIRE(sim::execute_build(g.world, g.buildings, order, {}, nullptr).placed == 1);
    CHECK(engine.land_use(p).circles.empty());  // the mason's stone grows nowhere
    order.items = {{20903, 40, 18, 0, 0}};
    REQUIRE(sim::execute_build(g.world, g.buildings, order, {}, nullptr).placed == 1);
    {
        const sim::ai::LandUse& u = engine.land_use(p);
        REQUIRE(u.circles.size() == 1);
        CHECK(u.workers == std::vector<std::uint32_t>{20903});
        CHECK(!u.zone.valid);  // no town style drawn: no zone, and none is drawn for it
        CHECK(p.town_seed == 0);
        using sim::ai::LandUse;
        CHECK(u.at(40, 22) == (LandUse::bit(LandUse::Use::Work) | LandUse::bit(LandUse::Use::Free)));
        CHECK(u.at(40, 25) == LandUse::bit(LandUse::Use::Free));
        CHECK(u.at(40, 24) == LandUse::bit(LandUse::Use::Road));
        CHECK(u.at(40, 18) == (LandUse::bit(LandUse::Use::Work) | LandUse::bit(LandUse::Use::Built)));
        CHECK((u.at(40, 17) & LandUse::bit(LandUse::Use::Road)) != 0);
        // The circle of radius 4 about the woodcutter's 2 x 2 tiles (40..41, 18..19): rows 14..23.
        CHECK(sim::ai::work_land_under(u, 40, 22, 41, 23) == 4);
        CHECK(sim::ai::work_land_under(u, 40, 23, 41, 24) == 2);
        CHECK(sim::ai::work_land_under(u, 40, 26, 41, 27) == 0);
    }
    // Ruins on the work land are no land; cleared, the tile is free again (it shows its ground).
    REQUIRE(map.place(*g.buildings.by_id(22601), 40, 22, 0, 0, kComputer, city->index).ok());
    CHECK(sim::ai::work_land_under(engine.land_use(p), 40, 22, 41, 23) == 3);
    map.restore_ground(40, 22);
    CHECK(sim::ai::work_land_under(engine.land_use(p), 40, 22, 41, 23) == 4);
    // A tile's picture changing in place, as a field ripens or a tree grows, counts at once.
    const auto ground = map.top(40, 23).sprite;
    map.set_sprite(40, 23, static_cast<std::uint16_t>(g.buildings.by_id(20401)->gfx));
    CHECK(sim::ai::work_land_under(engine.land_use(p), 40, 22, 41, 23) == 3);
    map.set_sprite(40, 23, ground);
    CHECK(sim::ai::work_land_under(engine.land_use(p), 40, 22, 41, 23) == 4);
    // Another city's ground is no free land of this one; unclaimed ground is.
    const std::uint8_t own = map.top(40, 25).city;
    const sim::PlayerId owner = map.top(40, 25).owner;
    map.set_city(40, 25, static_cast<std::uint8_t>(city->index + 1), kHuman);
    CHECK(engine.land_use(p).at(40, 25) == 0);
    map.set_city(40, 25, sim::MapCell::kNoCity, sim::kNoPlayer);
    CHECK(engine.land_use(p).is(40, 25, sim::ai::LandUse::Use::Free));
    map.set_city(40, 25, own, owner);
    // The zone's overlap with the work land: its free tiles, those in a circle, per producer type.
    sim::ai::LandUse zoned = engine.land_use(p);
    for (std::int32_t y = 22; y <= 25; ++y) {  // two rows of work land, a road, a row without
        for (std::int32_t x = 40; x <= 41; ++x) {
            zoned.bits[static_cast<std::size_t>(y - zoned.y0) * static_cast<std::size_t>(zoned.w) +
                       static_cast<std::size_t>(x - zoned.x0)] |= sim::ai::LandUse::bit(sim::ai::LandUse::Use::Zone);
        }
    }
    const sim::ai::ZoneOverlap o = sim::ai::zone_overlap(zoned);
    CHECK(o.zone_free == 6);
    CHECK(o.zone_work == 4);
    REQUIRE(o.by_type.size() == 1);
    CHECK(o.by_type.front().first == 20903);
    CHECK(o.by_type.front().second == 4);
    // A zone tile: as near the zone's middle as its radius.
    const sim::ai::TownZone z{true, 10, 10, 3};
    CHECK(sim::ai::in_zone(z, 13, 10));
    CHECK(sim::ai::in_zone(z, 12, 12));
    CHECK(!sim::ai::in_zone(z, 13, 13));
    CHECK(!sim::ai::in_zone(sim::ai::TownZone{}, 10, 10));
}

namespace {

// A town of its own (a human player's, so that no computer builds in it): two pioneer houses and a
// settler house by a market, no chapel, a little food (P2.4, P2.7).
assets::BuildingTable hungry_town_table() {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}, {"BGRUPPE", 5}, {"BGRUPPE_WARE", 6}};
    const auto doc = assets::cod::parse(
        "Nahrung: 1.3\n"
        "Objekt: BGRUPPE\n"
        "  Nummer: 0\n  Prozent: 0\n  Maxwohn: 2\n  Steuer: 1.4\n"
        "  Nummer: 1\n  Prozent: 47\n  Maxwohn: 6\n  Steuer: 1.6\n"
        "  Objekt: BGRUPPE_WARE\n    Ware: 19, 0.6\n  EndObj\n"
        "EndObj\n"
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n"
        "  @Nummer: 1\n  Id: 20401\n  Kind: 1\n  Gfx: 1\n  Size: 1, 1\n"
        "  @Nummer: 2\n  Id: 20605\n  Kind: 14\n  Gfx: 10\n  Size: 2, 2\n  Ruinenr: 0\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 0\n    Radius: 6\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Holz: 3\n  EndObj\n"
        "  @Nummer: 3\n  Id: 20621\n  Kind: 14\n  Gfx: 14\n  Size: 2, 2\n  Ruinenr: 0\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 1\n    Radius: 6\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Werkzeug: 1\n    Holz: 3\n  EndObj\n"
        "  @Nummer: 4\n  Id: 20809\n  Kind: 14\n  Gfx: 20\n  Size: 4, 3\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 16\n    Kosten: 10, 5\n    Arbeiter: 4\n  EndObj\n"
        "  @Nummer: 5\n  Id: 22601\n  Kind: 12\n  Gfx: 50\n  Size: 1, 1\n"
        // A workshop of ware 19 from raw material 6, not built in the town (P2.7 places it).
        "  @Nummer: 6\n  Id: 20702\n  Kind: 14\n  Gfx: 60\n  Size: 2, 2\n  Objekt: HAUS_PRODTYP\n    Kind: 3\n"
        "    Ware: 19\n    Rohstoff: 6\n    Prodmenge: 1\n    Rohmenge: 2\n    Interval: 40\n    Kosten: 5, 2\n"
        "    Arbeiter: 2\n  EndObj\n"
        // A field of ware 5, which employs nobody, and a plantation of raw material 6 from it, neither
        // built in the town (P2.8 plans the plantation for a colony).
        "  @Nummer: 8\n  Id: 20705\n  Kind: 14\n  Gfx: 90\n  Size: 1, 1\n  Objekt: HAUS_PRODTYP\n    Kind: 3\n"
        "    Ware: 5\n    Prodmenge: 1\n    Interval: 40\n  EndObj\n"
        "  @Nummer: 9\n  Id: 20704\n  Kind: 14\n  Gfx: 80\n  Size: 2, 2\n  Objekt: HAUS_PRODTYP\n    Kind: 3\n"
        "    Ware: 6\n    Rohstoff: 5\n    Prodmenge: 1\n    Rohmenge: 1\n    Interval: 40\n    Kosten: 4, 1\n"
        "    Arbeiter: 3\n  EndObj\n"
        // A sheep farm (wool from grass) and its grass field, neither built in the town (P2.8's
        // colony build-out plans them: the farm waits for its fields' gold and its wood).
        "  @Nummer: 10\n  Id: 20706\n  Kind: 14\n  Gfx: 100\n  Size: 2, 2\n  Objekt: HAUS_PRODTYP\n    Kind: 3\n"
        "    Ware: 4\n    Rohstoff: 52\n    Prodmenge: 1\n    Rohmenge: 1\n    Interval: 40\n    Kosten: 5, 1\n"
        "    Arbeiter: 2\n  EndObj\n  Objekt: HAUS_BAUKOST\n    Holz: 2\n    Money: 100\n  EndObj\n"
        "  @Nummer: 11\n  Id: 20707\n  Kind: 14\n  Gfx: 110\n  Size: 1, 1\n  Objekt: HAUS_PRODTYP\n    Kind: 3\n"
        "    Ware: 52\n    Prodmenge: 1\n    Interval: 40\n  EndObj\n  Objekt: HAUS_BAUKOST\n    Money: 1\n  EndObj\n"
        // A chapel, not built in the town but where a test places it (P2.8).
        "  @Nummer: 7\n  Id: 20803\n  Kind: 14\n  Gfx: 70\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 18\n    Radius: 16\n    Kosten: 5, 2\n  EndObj\n"
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

void build_hungry_town(sim::World& world, const assets::BuildingTable& buildings, std::uint32_t workshop = 0) {
    sim::IslandMap map{40, 30};
    for (std::int32_t y = 0; y < 30; ++y) {
        for (std::int32_t x = 0; x < 40; ++x) {
            REQUIRE(map.place(*buildings.by_id(y == 10 ? 20401 : 20101), x, y, 0, 0, 0, 0).ok());
        }
    }
    REQUIRE(map.place(*buildings.by_id(20809), 10, 11, 0, 0, 0, 0).ok());
    REQUIRE(map.place(*buildings.by_id(20605), 14, 13, 0, 0, 0, 0).ok());
    REQUIRE(map.place(*buildings.by_id(20605), 17, 13, 0, 0, 0, 0).ok());
    REQUIRE(map.place(*buildings.by_id(20621), 20, 13, 0, 0, 0, 0).ok());
    if (workshop != 0) {
        REQUIRE(map.place(*buildings.by_id(workshop), 26, 13, 0, 0, 0, 0).ok());
    }
    REQUIRE(world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 0, 0}).ok());
    sim::City town;
    town.owner = kHuman;
    town.capacity = 30 * 32;
    town.inhabitants = {0, 0};
    town.satisfaction = {128, 128};
    town.tax_rate = {128, 128};
    world.add_city(town);
    std::vector<sim::Player> players(1);
    players[0].role = sim::PlayerRole::Human;
    players[0].money = 1000;
    world.set_players(players);
    sim::Production market;
    market.x = 10;
    market.y = 11;
    world.set_production(market);
    sim::City& city = *world.city(0, 0);
    city.ensure_ware(24);
    city.goods[buildings.food_ware()] = 32;
    const auto add = [&](std::uint16_t x, std::uint8_t cls, std::uint32_t inhabitants64) {
        sim::House h;
        h.x = x;
        h.y = 13;
        h.city = 0;
        h.resident_class = cls;
        h.inhabitants64 = inhabitants64;
        h.timer_group = static_cast<std::uint8_t>(x % 16);
        world.add_house(h);
        city.inhabitants[cls] += inhabitants64 >> 6;
    };
    add(14, 0, 64);
    add(17, 0, 64 + 32);
    add(20, 1, 6 * 64);
    sim::update_services(world, buildings);
}

}  // namespace

TEST_CASE("ai: a public building granted to a city's projection keeps its houses' class there (P3.2)") {
    // The hungry town's settler house lacks a chapel, so the game lets it fall back to pioneers. With
    // a chapel granted in its reach the projection's own steps keep it: the settlers stay longer.
    const assets::BuildingTable buildings = hungry_town_table();
    const assets::FigureTable figures = make_figures();
    sim::World world{60, 60};
    build_hungry_town(world, buildings);
    sim::Simulation s(world, buildings, figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kHuman;
    const assets::BuildingType& chapel = *buildings.by_id(20803);
    const sim::ai::ServiceGrant grant[] = {{sim::service_of(chapel), 16, 11, 2, 2, chapel.radius}};
    const sim::ai::CityProjection with = engine.project_city(p, *world.city(0, 0), 20, {}, {}, grant);
    const sim::ai::CityProjection without = engine.project_city(p, *world.city(0, 0), 20);
    REQUIRE(with.minutes.size() == 20);
    REQUIRE(without.minutes.size() == 20);
    std::uint32_t kept = 0;
    for (std::size_t m = 0; m < 20; ++m) {
        const auto settlers = [&](const sim::ai::CityProjection& f) {
            return f.minutes[m].inhabitants.size() > 1 ? f.minutes[m].inhabitants[1] : 0U;
        };
        CHECK(settlers(with) >= settlers(without));
        kept += settlers(with) > settlers(without) ? 1U : 0U;
    }
    CHECK(kept > 0);
    // A bit no class needs changes nothing.
    const sim::ai::ServiceGrant none[] = {{sim::house_service::kGalgen, 16, 11, 2, 2, chapel.radius}};
    const sim::ai::CityProjection idle = engine.project_city(p, *world.city(0, 0), 20, {}, {}, none);
    for (std::size_t m = 0; m < 20; ++m) {
        CHECK(idle.minutes[m].inhabitants == without.minutes[m].inhabitants);
    }
}

TEST_CASE("ai: the value log skips repeats for ten game minutes unless full") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::City city;
    CHECK(engine.record_value(kComputer, "build", city, 1, false));
    g.world.set_time_ms(10 * sim::kGoodsMinuteMs - 1);
    CHECK(!engine.record_value(kComputer, "build", city, 1, false));
    CHECK(engine.record_value(kComputer, "build", city, 1, true));
    CHECK(engine.record_value(kComputer, "supply", city, 1, false));
    CHECK(engine.record_value(kComputer, "build", city, 2, false));
    CHECK(engine.record_value(kHuman, "build", city, 1, false));
    ++city.index;
    CHECK(engine.record_value(kComputer, "build", city, 1, false));
    --city.index;
    g.world.set_time_ms(10 * sim::kGoodsMinuteMs);
    CHECK(engine.record_value(kComputer, "build", city, 1, false));
}

TEST_CASE("ai: a city's projection is the game's own, minute by minute: stock, supply, growth and descents (P2.4)") {
    // A town of its own (a human player's, so that no computer builds in it): two pioneer houses
    // and a settler house by a market, no chapel, a little food. The game runs it for 20 minutes and
    // the projection taken at the start says each minute what the game then shows: the food runs out,
    // the houses grow and shrink, the settlers fall back to pioneers.
    const assets::BuildingTable buildings = hungry_town_table();
    const assets::FigureTable figures = make_figures();
    sim::World world{60, 60};
    build_hungry_town(world, buildings);
    sim::Simulation s(world, buildings, figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kHuman;
    const sim::ai::CityProjection f = engine.project_city(p, *world.city(0, 0), 20);
    REQUIRE(f.minutes.size() == 20);
    // The market's running costs as the city's books show them (civil_income's figure).
    CHECK(f.running_cost == sim::running_costs(world, buildings)[0]);
    CHECK(f.running_cost > 0);
    bool hungry = false;
    bool fell = false;
    for (const sim::ai::ProjectedMinute& m : f.minutes) {
        run(s, 60'000);
        const sim::City& c = *world.city(0, 0);
        CHECK(m.stock == c.goods);
        std::vector<std::uint8_t> ratio;
        for (const sim::City::Supply& k : c.supply) {
            ratio.push_back(k.ratio);
        }
        CHECK(m.ratio == ratio);
        CHECK(m.inhabitants == c.inhabitants);
        CHECK(m.satisfaction == c.satisfaction);
        CHECK(m.taxes == sim::tax_income(c, buildings));
        hungry = hungry || c.food_ratio < 128;
        const sim::House* settler = world.house(0, 20, 13);
        fell = fell || (settler != nullptr && settler->resident_class == 0);
    }
    CHECK(hungry);
    CHECK(fell);
}

TEST_CASE(
    "ai: a computer's projected city sets its taxes as the computer would where it tends; a person's keeps them "
    "(P2.8)") {
    const assets::BuildingTable buildings = hungry_town_table();
    const assets::FigureTable figures = make_figures();
    sim::World world{60, 60};
    build_hungry_town(world, buildings);
    sim::Simulation s(world, buildings, figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kHuman;
    const sim::City& town = *world.city(0, 0);
    const sim::ai::CityProjection person = engine.project_city(p, town, 1);
    world.player(kHuman)->role = sim::PlayerRole::Computer;
    const sim::ai::CityProjection elsewhere = engine.project_city(p, town, 1);  // a city it does not tend now
    p.has_city = true;
    p.island = town.island;
    p.city = town.index;
    const sim::ai::CityProjection computer = engine.project_city(p, town, 1);
    // At the start the town's classes stay content above the normal rate: the computer taxes them more.
    REQUIRE(!person.minutes.empty());
    REQUIRE(!computer.minutes.empty());
    CHECK(computer.minutes.front().taxes > person.minutes.front().taxes);
    CHECK(elsewhere.minutes.front().taxes == person.minutes.front().taxes);
}

TEST_CASE("ai: a good the next class needs raises a projected house to that class's room (P2.8)") {
    // Houses hold people by their class's Maxwohn: a good counts for room only through the ascent it
    // opens. Full pioneer houses with food, wood and tools at hand: with the settlers' good coming in
    // they rise and hold the settlers' Maxwohn, without it they stay at the pioneers'.
    const assets::BuildingTable buildings = hungry_town_table();
    const assets::FigureTable figures = make_figures();
    sim::World world{60, 60};
    build_hungry_town(world, buildings, 20803);
    sim::Production chapel;
    chapel.x = 26;
    chapel.y = 13;
    world.set_production(chapel);
    sim::update_services(world, buildings);
    sim::City& town = *world.city(0, 0);
    town.goods[buildings.food_ware()] = 30 * 32;
    town.goods[22] = 10 * 32;  // tools
    town.goods[23] = 20 * 32;  // wood
    sim::Simulation s(world, buildings, figures);
    town.capacity = 30 * 32;  // room for what comes (the town has no Kontor)
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kHuman;
    constexpr std::uint32_t kMinutes = 30;
    const sim::ai::Inflow good[] = {sim::ai::Inflow{19, 4 * 32, 1, kMinutes}};
    const sim::ai::CityProjection with = engine.project_city(p, town, kMinutes, good);
    const sim::ai::CityProjection without = engine.project_city(p, town, kMinutes);
    REQUIRE(with.minutes.size() == kMinutes);
    REQUIRE(without.minutes.size() == kMinutes);
    const std::vector<std::uint32_t>& a = with.minutes.back().inhabitants;
    const std::vector<std::uint32_t>& b = without.minutes.back().inhabitants;
    const auto room = [&](std::size_t k) { return buildings.resident_classes()[k].max_per_house; };
    const std::uint32_t houses = 3;
    CHECK(a[0] + a[1] == houses * room(1));
    CHECK(b[0] + b[1] == houses * room(0));  // the settler house falls back too, without its good
}

TEST_CASE("ai: a city's projection adds each ware's inflow of the ledger, minute by minute (P2.4)") {
    // A city with no inhabitants: what its ledger shows coming in a minute (made and shipped in,
    // less what went out but to the inhabitants) comes in each projected minute, a sixth each city
    // tick, up to the warehouse's room.
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto doc = assets::cod::parse(
        "Nahrung: 1.3\nObjekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n"
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    const assets::BuildingTable buildings = std::move(table).value();
    const assets::FigureTable figures = make_figures();
    sim::World world{30, 30};
    sim::IslandMap map{10, 10};
    for (std::int32_t y = 0; y < 10; ++y) {
        for (std::int32_t x = 0; x < 10; ++x) {
            REQUIRE(map.place(*buildings.by_id(20101), x, y, 0, 0, 0, 0).ok());
        }
    }
    REQUIRE(world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 0, 0}).ok());
    sim::City town;
    town.owner = kHuman;
    town.capacity = 100 * 32;
    world.add_city(town);
    std::vector<sim::Player> players(1);
    players[0].role = sim::PlayerRole::Human;
    world.set_players(players);
    sim::City& city = *world.city(0, 0);
    city.ensure_ware(24);
    constexpr std::uint8_t kTools = 22;
    constexpr std::uint8_t kWood = 23;
    city.goods[kWood] = 10 * 32;
    for (int minute = 0; minute < 5; ++minute) {
        city.book(kTools, sim::GoodsFlow::Produced, 40);     // 40 a minute made
        city.book(kWood, sim::GoodsFlow::ShippedIn, 50);     // 50 in,
        city.book(kWood, sim::GoodsFlow::Construction, 20);  // 20 out to a building site
        sim::close_goods_minute(world, buildings, nullptr);
    }
    sim::Simulation s(world, buildings, figures);
    world.city(0, 0)->capacity = 100 * 32;  // the room of a Kontor it does not have
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kHuman;
    const sim::ai::CityProjection f = engine.project_city(p, *world.city(0, 0), 100);
    REQUIRE(f.minutes.size() == 100);
    for (std::uint32_t m = 1; m <= 100; ++m) {
        CHECK(f.minutes[m - 1].stock[kTools] == std::min<std::uint32_t>(40 * m, 100 * 32));
        // Building is a decision of its own, left out: the ships' 50 a minute come in.
        CHECK(f.minutes[m - 1].stock[kWood] == std::min<std::uint32_t>(10 * 32 + 50 * m, 100 * 32));
    }
    CHECK(world.city(0, 0)->goods[kTools] == 0);  // the game's city is left as it was
}

TEST_CASE("ai: a city's projection trades at the ledger's rates as far as stock and room go (P2.6)") {
    // The ledger shows 30 a minute sold at 3 gold and 20 bought at 2 gold. The projection goes on
    // trading at those rates and prices; the Kontor's keep and limit as now do not cut it, the
    // stock and the room do.
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto doc = assets::cod::parse(
        "Nahrung: 1.3\nObjekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n"
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    const assets::BuildingTable buildings = std::move(table).value();
    const assets::FigureTable figures = make_figures();
    sim::World world{30, 30};
    sim::IslandMap map{10, 10};
    for (std::int32_t y = 0; y < 10; ++y) {
        for (std::int32_t x = 0; x < 10; ++x) {
            REQUIRE(map.place(*buildings.by_id(20101), x, y, 0, 0, 0, 0).ok());
        }
    }
    REQUIRE(world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 0, 0}).ok());
    sim::City town;
    town.owner = kHuman;
    world.add_city(town);
    std::vector<sim::Player> players(1);
    players[0].role = sim::PlayerRole::Human;
    world.set_players(players);
    sim::City& city = *world.city(0, 0);
    city.ensure_ware(24);
    constexpr std::uint8_t kSold = 22;
    constexpr std::uint8_t kBought = 23;
    city.trade.resize(24);
    city.trade[kSold].sell = true;
    city.trade[kSold].keep = 200;
    city.trade[kBought].buy = true;
    city.trade[kBought].limit = 400;
    city.goods[kSold] = 320;
    for (int minute = 0; minute < 5; ++minute) {
        city.book(kSold, sim::GoodsFlow::Sold, 30);
        city.book(kSold, sim::GoodsFlow::SoldValue, 90);
        city.book(kBought, sim::GoodsFlow::Bought, 20);
        city.book(kBought, sim::GoodsFlow::BoughtValue, 40);
        sim::close_goods_minute(world, buildings, nullptr);
    }
    sim::Simulation s(world, buildings, figures);
    world.city(0, 0)->capacity = 100 * 32;
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kHuman;
    const sim::ai::CityProjection f = engine.project_city(p, *world.city(0, 0), 30);
    REQUIRE(f.minutes.size() == 30);
    for (std::uint32_t m = 1; m <= 30; ++m) {
        const sim::ai::ProjectedMinute& pm = f.minutes[m - 1];
        CHECK(pm.stock[kSold] == 320 - std::min<std::uint32_t>(320, 30 * m));
        CHECK(pm.stock[kBought] == 20 * m);
        const std::int64_t sold = m <= 10 ? 30 : m == 11 ? 20 : 0;
        const std::int64_t bought = 20;
        CHECK(pm.trade == 3 * sold - 2 * bought);
    }
}

TEST_CASE("ai: an action's value is the city's gold with it less without it, less its cost and running costs (P2.7)") {
    sim::ai::CityProjection with;
    sim::ai::CityProjection without;
    with.running_cost = 5;
    without.running_cost = 5;
    for (int m = 0; m < 3; ++m) {
        sim::ai::ProjectedMinute a;
        a.taxes = 20;
        a.inhabitants = {3, 1};
        with.minutes.push_back(a);
        sim::ai::ProjectedMinute b;
        b.taxes = 10;
        b.inhabitants = {2, 1};
        without.minutes.push_back(b);
    }
    sim::ai::Commitment c;
    c.cost = 15;
    c.upkeep = 2;
    const sim::ai::ActionValue v = sim::ai::action_value(with, without, c);
    CHECK((v.gold == std::vector<std::int64_t>{-15, -7, 1, 9}));
    CHECK(v.payback == 2);
    CHECK((v.people == std::vector<std::int64_t>{1, 0}));
    // An action that costs nothing and brings nothing never pays back.
    const sim::ai::ActionValue none = sim::ai::action_value(without, without, sim::ai::Commitment{});
    CHECK((none.gold == std::vector<std::int64_t>{0, 0, 0, 0}));
    CHECK(none.payback == 0);
    // A run between own cities: what the source loses is added, and the payback found again.
    sim::ai::ActionValue loss;
    loss.gold = {0, -4, -8, -12};
    const sim::ai::ActionValue both = sim::ai::add_value(v, loss);
    CHECK((both.gold == std::vector<std::int64_t>{-15, -11, -7, -3}));
    CHECK(both.payback == 0);
    CHECK((both.people == v.people));
}

TEST_CASE("ai: a colony brings its raw material home and plans the workshop the home lacks (P2.8)") {
    const assets::BuildingTable buildings = hungry_town_table();
    const sim::ai::Sheet sheet(buildings);
    const sim::ai::Sheet::Producer* shop = sheet.producer(20702);  // ware 19 from raw 6
    REQUIRE(shop != nullptr);
    const sim::ai::Inflow good{19, 30, 11, 30};
    {  // the home makes none of the good: the raw material at the workshop's rate, the workshop planned
        sim::ai::Commitment c;
        c.upkeep = 3;
        const sim::ai::ColonyBundle b = sim::ai::colony_bundle(sheet, good, 0, c);
        CHECK(b.workshop == shop);
        CHECK(b.inflow.ware == 6);
        CHECK(b.inflow.per_minute == 30 * static_cast<std::int64_t>(shop->raw_use / shop->output));
        CHECK(b.inflow.from == 11);
        CHECK(c.upkeep == 3 + std::int64_t{shop->running_cost});
        CHECK(c.cost == std::int64_t{shop->build_cost.money});
    }
    {  // it makes the good already: its own workshops take the raw material, none planned
        sim::ai::Commitment c;
        const sim::ai::ColonyBundle b = sim::ai::colony_bundle(sheet, good, 1, c);
        CHECK(b.workshop == nullptr);
        CHECK(b.inflow.ware == 6);
        CHECK(c.upkeep == 0);
    }
    {  // a plantation's ware comes as it is: the plantation is the colony's, its field ware employs nobody
        sim::ai::Commitment c;
        const sim::ai::ColonyBundle b = sim::ai::colony_bundle(sheet, sim::ai::Inflow{6, 30, 11, 30}, 0, c);
        CHECK(b.workshop == nullptr);
        CHECK(b.inflow.ware == 6);
        CHECK(c.upkeep == 0);
    }
    {  // a good no workshop makes comes as it is
        sim::ai::Commitment c;
        const sim::ai::ColonyBundle b = sim::ai::colony_bundle(sheet, sim::ai::Inflow{22, 30, 11, 30}, 0, c);
        CHECK(b.workshop == nullptr);
        CHECK(b.inflow.ware == 22);
        CHECK(b.inflow.per_minute == 30);
    }
}

TEST_CASE(
    "ai: a planned colony's upkeep is its own buildings' less its workers' taxes, its workshop's from its raw (P2.8)") {
    const assets::BuildingTable buildings = hungry_town_table();
    const sim::ai::Sheet sheet(buildings);
    const sim::ai::Sheet::Producer* field = sheet.producer(20704);  // raw 6 from its field ware 5
    const sim::ai::Sheet::Producer* shop = sheet.producer(20702);   // ware 19 from raw 6
    REQUIRE(field != nullptr);
    REQUIRE(shop != nullptr);
    REQUIRE(field->output != 0);
    sim::ai::ColonyBundle b;
    b.inflow = sim::ai::Inflow{6, static_cast<std::int64_t>(field->output) * 2 + 1, 11, 30};  // two fields and a bit
    b.workshop = shop;
    constexpr std::int64_t kKontorCost = 15;
    constexpr std::uint32_t kRate = 128;
    const sim::ai::ColonyUpkeep u = sim::ai::colony_upkeep(sheet, b, kKontorCost, kRate);
    CHECK(u.fields == 3);
    CHECK(u.workers == 3 * std::uint64_t{field->workers});
    CHECK(u.colony == kKontorCost + 3 * std::int64_t{field->running_cost} - sheet.tax(0, u.workers, kRate));
    CHECK(u.workshop == std::int64_t{shop->running_cost});
    CHECK(u.workshop_from == 11);
    // Weighed with it instead of a booked 100 a minute: the colony's own each minute, the workshop's from minute 11.
    sim::ai::ActionValue v;
    v.gold.assign(21, -1000);
    v.payback = 0;
    const sim::ai::ActionValue d = sim::ai::with_upkeep(v, 100, u);
    CHECK(d.gold[0] == -1000);
    CHECK(d.gold[10] == -1000 + 10 * (100 - u.colony));
    CHECK(d.gold[20] == -1000 + 20 * (100 - u.colony) - 10 * u.workshop);
}

TEST_CASE("ai: a raw-material colony's build-out follows its stage handler, slot by slot (P2.8)") {
    // The town as a colony of a computer with no crops seen on its island: its order's market first,
    // once; the animals and materials its table has no building for are passed over.
    const assets::BuildingTable buildings = hungry_town_table();
    const assets::FigureTable figures = make_figures();
    sim::World world{60, 60};
    build_hungry_town(world, buildings);
    world.player(kHuman)->role = sim::PlayerRole::Computer;
    sim::Simulation s(world, buildings, figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kHuman;
    sim::ai::CityPlan r;
    r.land = 240;
    const sim::City& town = *world.city(0, 0);
    const std::vector<sim::ai::Engine::ColonyBuild> fresh = engine.colony_buildout(p, town.island, r, town.goods, 30);
    REQUIRE(fresh.size() == 1);
    CHECK(fresh.front().minute == 1);
    CHECK(fresh.front().type == buildings.by_id(20809));
    r.slots[sim::ai::kSlotMarket].count = 1;  // its market stands
    CHECK(engine.colony_buildout(p, town.island, r, town.goods, 30).empty());
}

TEST_CASE("ai: a colony's farm waits for its fields' gold and its materials, as need() waits (P2.8)") {
    // No crops seen on the island: the colony asks for sheep, one farm per 120 tiles. Its market
    // stands. The farm (NeedType B) waits while the gold does not cover it and its 64 fields, or
    // while the colony lacks its wood.
    const assets::BuildingTable buildings = hungry_town_table();
    const assets::FigureTable figures = make_figures();
    sim::World world{60, 60};
    build_hungry_town(world, buildings);
    world.player(kHuman)->role = sim::PlayerRole::Computer;
    sim::Simulation s(world, buildings, figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kHuman;
    sim::ai::CityPlan r;
    r.land = 240;
    r.slots[sim::ai::kSlotMarket].count = 1;
    const assets::BuildingType* farm = buildings.by_id(20706);
    REQUIRE(farm != nullptr);
    const std::uint8_t wood = buildings.materials().wood;
    std::vector<std::uint32_t> stock = world.city(0, 0)->goods;
    stock.resize(std::max<std::size_t>(stock.size(), wood + 1U), 0);
    {  // no wood: the farm waits, and so does all after it
        stock[wood] = 0;
        world.player(kHuman)->money = 100'000;
        CHECK(engine.colony_buildout(p, 0, r, stock, 30).empty());
    }
    {  // gold for the farm but not for its fields: it waits
        stock[wood] = 100 * 32;
        // The minute's gold: what the player has and the town's taxes less its running costs.
        const std::int64_t net =
            sim::tax_income(*world.city(0, 0), buildings) - std::int64_t{sim::running_costs(world, buildings)[0]};
        const std::int64_t fields = 64;  // 64 grass fields at 1 gold
        world.player(kHuman)->money = static_cast<std::int32_t>(farm->build_cost.money + fields - net);
        CHECK(engine.colony_buildout(p, 0, r, stock, 1).empty());
        world.player(kHuman)->money = static_cast<std::int32_t>(farm->build_cost.money + fields + 1 - net);
        const std::vector<sim::ai::Engine::ColonyBuild> one = engine.colony_buildout(p, 0, r, stock, 1);
        REQUIRE(one.size() == 1);
        CHECK(one.front().type == farm);
    }
    {  // both: two farms (240 tiles), one a minute
        world.player(kHuman)->money = 100'000;
        const std::vector<sim::ai::Engine::ColonyBuild> b = engine.colony_buildout(p, 0, r, stock, 30);
        REQUIRE(b.size() >= 2);
        CHECK(b[0].type == farm);
        CHECK(b[0].minute == 1);
        CHECK(b[1].type == farm);
        CHECK(b[1].minute == 2);
    }
}

TEST_CASE("ai: a colony's producer makes its ware from its own fields or from its raw material in stock (P2.8)") {
    const assets::BuildingTable buildings = hungry_town_table();
    const sim::ai::Sheet sheet(buildings);
    const sim::ai::Sheet::Producer* sheep = sheet.producer(20706);  // wool 4 from its grass 52, nobody makes grass
    const sim::ai::Sheet::Producer* shop = sheet.producer(20702);   // ware 19 from raw 6, which a plantation makes
    REQUIRE(sheep != nullptr);
    REQUIRE(shop != nullptr);
    std::vector<std::uint32_t> stock(53, 0);
    sim::ai::produce_minute(sheet, *buildings.by_id(20706), stock);
    CHECK(stock[4] == sheep->output);
    sim::ai::produce_minute(sheet, *buildings.by_id(20702), stock);  // no raw 6 in stock
    CHECK(stock[19] == 0);
    stock[6] = static_cast<std::uint32_t>(shop->raw_use);
    sim::ai::produce_minute(sheet, *buildings.by_id(20702), stock);
    CHECK(stock[19] == shop->output);
    CHECK(stock[6] == 0);
}

TEST_CASE("ai: a colony's upkeep minute by minute takes the place of its flat one (P2.8)") {
    sim::ai::ColonyUpkeep u;
    u.by_minute = {10, 10, 30, 30};
    sim::ai::ActionValue v;
    v.gold.assign(5, -100);
    const sim::ai::ActionValue d = sim::ai::with_upkeep(v, 20, u);
    CHECK(d.gold[1] == -100 + 10);
    CHECK(d.gold[2] == -100 + 20);
    CHECK(d.gold[4] == -100 + 20 - 20);
}

TEST_CASE(
    "ai: a raw-material colony pays when its gold at the horizon beats idle gold and the best home build (P2.9)") {
    using sim::ai::Patience;
    using sim::ai::patience;
    // Not above zero by the horizon: refused whatever home does.
    CHECK(patience(0, 3000, 0, 0) == Patience::NotPositive);
    CHECK(patience(-500, 3000, 100, 1000) == Patience::NotPositive);
    // No home build, or one that does not pay: idle gold is the bar.
    CHECK(patience(1, 3000, 0, 0) == Patience::Pays);
    CHECK(patience(1, 3000, -200, 1000) == Patience::Pays);
    // Per gold against the home build: 300/3000 is 100/1000, so the colony does not beat it.
    CHECK(patience(300, 3000, 100, 1000) == Patience::HomeRate);
    CHECK(patience(301, 3000, 100, 1000) == Patience::Pays);
    CHECK(sim::ai::patience_name(Patience::HomeRate) == std::string{"refused: home rate"});
}

TEST_CASE("ai: past the validated horizon an action goes on at its last period's slope until it pays back (P2.8)") {
    sim::ai::ActionValue v;
    v.gold = {-100, -90, -80, -70, -60, -50, -40};  // six minutes, +10 a minute
    {
        const sim::ai::Extension e = sim::ai::extend_value(v, 1, 3, std::nullopt);
        CHECK(!e.too_early);
        CHECK(e.slope == 10);
        CHECK(e.payback == 6 + 5);  // -40 + 5 * 10 = +10
    }
    // Its goods began too late: the slope would hold their run-up.
    CHECK(sim::ai::extend_value(v, 4, 3, std::nullopt).too_early);
    // The game ends first.
    CHECK(sim::ai::extend_value(v, 1, 3, std::uint32_t{10}).payback == 0);
    CHECK(sim::ai::extend_value(v, 1, 3, std::uint32_t{11}).payback == 11);
    // Falling or flat: no payback.
    sim::ai::ActionValue flat;
    flat.gold = {-100, -100, -100, -100};
    CHECK(sim::ai::extend_value(flat, 1, 2, std::nullopt).payback == 0);
    // Paid back within the horizon: that minute.
    sim::ai::ActionValue early;
    early.gold = {-10, 5, 20};
    early.payback = 1;
    CHECK(sim::ai::extend_value(early, 1, 1, std::nullopt).payback == 1);
}

TEST_CASE("ai: a town's idle workshop turns a plantation's raw material into its good, up to its rate (P2.7)") {
    const assets::BuildingTable buildings = hungry_town_table();
    const assets::FigureTable figures = make_figures();
    sim::World world{60, 60};
    build_hungry_town(world, buildings, 20702);
    sim::Production shop;
    shop.x = 26;
    shop.y = 13;
    shop.elapsed = 120;  // a statistics window run, nothing made in it: all of its rate is spare
    world.set_production(shop);
    sim::Simulation s(world, buildings, figures);
    world.city(0, 0)->capacity = 30 * 32;
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kHuman;
    const sim::ai::Sheet::Producer* r = engine.sheet().producer(20702);
    REQUIRE(r != nullptr);
    const auto raw_rate = static_cast<std::int64_t>(r->raw_use);  // what the workshop can take a minute
    REQUIRE(raw_rate > 0);
    // Twice what the workshop takes, for as long as the rest fits the town's room.
    constexpr std::uint32_t kMinutes = 8;
    constexpr std::uint8_t kRaw = 6;
    constexpr std::uint8_t kGood = 19;
    REQUIRE(raw_rate * kMinutes < 30 * 32);
    const sim::ai::Inflow crop[] = {{kRaw, 2 * raw_rate, 1, kMinutes}};
    const sim::ai::CityProjection without = engine.project_city(p, *world.city(0, 0), kMinutes);
    const sim::ai::CityProjection with = engine.project_city(p, *world.city(0, 0), kMinutes, crop);
    for (std::uint32_t m = 1; m <= kMinutes; ++m) {
        const std::int64_t left = std::int64_t{with.minutes[m - 1].stock[kRaw]} - without.minutes[m - 1].stock[kRaw];
        const std::int64_t used = 2 * raw_rate * m - left;
        // The workshop takes what its rate allows, a tick's rounding aside, and no more.
        CHECK(used <= raw_rate * m);
        CHECK(used + raw_rate >= raw_rate * m);
    }
    CHECK(with.minutes.back().stock[kGood] + 0 >= without.minutes.back().stock[kGood]);
    std::int64_t made = 0;
    for (const sim::ai::ProjectedMinute& pm : with.minutes) {
        made = std::max<std::int64_t>(made, pm.stock[kGood]);
    }
    CHECK(made > 0);
    // The settlers take the good, and pay more taxes for it.
    CHECK(with.minutes.back().taxes > without.minutes.back().taxes);
    {  // a full store: the room cuts off what the action brings, and the town's own raw material stays its own
        sim::City& town = *world.city(0, 0);
        town.ensure_ware(kRaw);
        town.goods[kRaw] = town.capacity;
        const sim::ai::CityProjection full_without = engine.project_city(p, town, kMinutes);
        const sim::ai::CityProjection full_with = engine.project_city(p, town, kMinutes, crop);
        CHECK(full_with.minutes.back().stock[kGood] == full_without.minutes.back().stock[kGood]);
        CHECK(full_with.minutes.back().stock[kRaw] == full_without.minutes.back().stock[kRaw]);
    }
}

TEST_CASE(
    "ai: a colony's raw material with a workshop planned along is valued with its goods, taxes and running cost "
    "(P2.7c)") {
    const assets::BuildingTable buildings = hungry_town_table();
    const assets::FigureTable figures = make_figures();
    sim::World world{60, 60};
    build_hungry_town(world, buildings);  // no workshop for the raw material at home
    sim::Simulation s(world, buildings, figures);
    world.city(0, 0)->capacity = 30 * 32;
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kHuman;
    const sim::ai::Sheet::Producer* shop = engine.sheet().producer(20702);
    REQUIRE(shop != nullptr);
    constexpr std::uint32_t kMinutes = 8;
    constexpr std::uint8_t kRaw = 6;
    constexpr std::uint8_t kGood = 19;
    const auto raw_rate = static_cast<std::int64_t>(shop->raw_use);
    REQUIRE(raw_rate * kMinutes < 30 * 32);
    const sim::ai::Inflow crop[] = {{kRaw, raw_rate, 1, kMinutes}};
    const sim::ai::CityProjection without = engine.project_city(p, *world.city(0, 0), kMinutes);
    const sim::ai::CityProjection alone = engine.project_city(p, *world.city(0, 0), kMinutes, crop);
    const sim::ai::Sheet::Producer* const plan[] = {shop};
    const sim::ai::CityProjection bundle = engine.project_city(p, *world.city(0, 0), kMinutes, crop, plan);
    // Alone, the raw material only fills the store; with the workshop it becomes the good the settlers pay for.
    CHECK(alone.minutes.back().stock[kGood] == without.minutes.back().stock[kGood]);
    CHECK(alone.minutes.back().taxes == without.minutes.back().taxes);
    CHECK(bundle.minutes.back().stock[kRaw] < alone.minutes.back().stock[kRaw]);
    CHECK(bundle.minutes.back().taxes > without.minutes.back().taxes);
    // Before its running cost the bundle's gold is above the raw material's alone; the value takes that cost off a
    // minute.
    sim::ai::Commitment c;
    const sim::ai::ActionValue v_alone = sim::ai::action_value(alone, without, c);
    sim::ai::Commitment with_shop;
    with_shop.upkeep = shop->running_cost;
    const sim::ai::ActionValue v_bundle = sim::ai::action_value(bundle, without, with_shop);
    const sim::ai::ActionValue v_gross = sim::ai::action_value(bundle, without, c);
    CHECK(v_alone.gold.back() <= 0);
    CHECK(v_gross.gold.back() > v_alone.gold.back());
    CHECK(v_bundle.gold.back() == v_gross.gold.back() - std::int64_t{shop->running_cost} * kMinutes);
}

TEST_CASE("ai: the value of a supply run, a colony and a plantation, projected with and without it (P2.7)") {
    const assets::BuildingTable buildings = hungry_town_table();
    const assets::FigureTable figures = make_figures();
    sim::World world{60, 60};
    build_hungry_town(world, buildings);
    sim::Simulation s(world, buildings, figures);
    world.city(0, 0)->capacity = 30 * 32;  // room for what comes (the town has no Kontor)
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kHuman;
    constexpr std::uint32_t kMinutes = 20;
    const std::uint8_t food = buildings.food_ware();
    const sim::ai::CityProjection without = engine.project_city(p, *world.city(0, 0), kMinutes);
    REQUIRE(without.minutes.size() == kMinutes);
    sim::ai::Commitment free;

    {
        // a supply run's food, landed at once, keeps inhabitants the town loses without it.
        const sim::ai::Inflow load[] = {{food, 20 * 32, 1, 1}};
        const sim::ai::CityProjection with = engine.project_city(p, *world.city(0, 0), kMinutes, load);
        const sim::ai::ActionValue v = sim::ai::action_value(with, without, free);
        CHECK(v.people[0] > 0);  // the pioneers stay; the settlers still lack their ware 19
        CHECK(v.gold.back() > 0);
    }
    {
        // the same load taken from the town as an own source: its stock falls, and it is worth no gain to it.
        sim::City& town = *world.city(0, 0);
        town.ensure_ware(food);
        const std::uint32_t had = town.goods[food];
        town.goods[food] = 20 * 32;
        const sim::ai::Inflow taken[] = {{food, -20 * 32, 1, 1}};
        const sim::ai::CityProjection kept = engine.project_city(p, town, kMinutes);
        const sim::ai::CityProjection lost = engine.project_city(p, town, kMinutes, taken);
        const sim::ai::ActionValue v = sim::ai::action_value(lost, kept, free);
        CHECK(lost.minutes.front().stock[food] < kept.minutes.front().stock[food]);
        CHECK(v.gold.back() <= 0);
        CHECK(v.people[0] <= 0);
        town.goods[food] = had;
    }
    {
        // a colony's food from its delivery minute on: nothing changes before, its costs count from now.
        constexpr std::uint32_t kDelivery = 10;
        const sim::ai::Inflow ship[] = {{food, 32, kDelivery, kMinutes}};
        const sim::ai::CityProjection with = engine.project_city(p, *world.city(0, 0), kMinutes, ship);
        sim::ai::Commitment c;
        c.cost = 100;
        c.upkeep = 3;
        const sim::ai::ActionValue v = sim::ai::action_value(with, without, c);
        for (std::uint32_t m = 1; m < kDelivery; ++m) {
            CHECK(with.minutes[m - 1].stock == without.minutes[m - 1].stock);
            CHECK(v.gold[m] == -100 - 3 * std::int64_t{m});
        }
        CHECK(with.minutes[kDelivery - 1].stock[food] > without.minutes[kDelivery - 1].stock[food]);
    }
    {
        // a plantation whose ware nobody works or needs is worth no more than its costs.
        constexpr std::uint8_t kRaw = 22;
        const sim::ai::Inflow crop[] = {{kRaw, 32, 1, kMinutes}};
        const sim::ai::CityProjection with = engine.project_city(p, *world.city(0, 0), kMinutes, crop);
        sim::ai::Commitment c;
        c.cost = 100;
        c.upkeep = 3;
        const sim::ai::ActionValue v = sim::ai::action_value(with, without, c);
        for (std::uint32_t m = 1; m <= kMinutes; ++m) {
            CHECK(with.minutes[m - 1].stock[kRaw] == without.minutes[m - 1].stock[kRaw] + 32 * m);
        }
        CHECK(v.gold.back() == -100 - 3 * std::int64_t{kMinutes});
        CHECK(v.payback == 0);
    }
}
TEST_CASE("ai: the projected gold adds every city's taxes less its running costs (P2.4)") {
    sim::ai::CityProjection a;
    a.running_cost = 5;
    a.minutes.resize(3);
    for (auto& m : a.minutes) {
        m.taxes = 15;
    }
    sim::ai::CityProjection b;
    b.running_cost = 1;
    b.minutes.resize(2);
    b.minutes[0].taxes = 3;
    b.minutes[1].taxes = 2;
    b.minutes[1].trade = 2;
    std::vector<std::int64_t> gold(4, 0);
    sim::ai::add_city_gold(gold, a);
    sim::ai::add_city_gold(gold, b);
    // a: 10, 20, 30; b: 2, 5, and 5 past its last minute.
    CHECK(gold[0] == 0);
    CHECK(gold[1] == 12);
    CHECK(gold[2] == 25);
    CHECK(gold[3] == 35);
}

namespace {

/// A town south of a mountain range right across its island (rows 40 to 45), in woods. `gap`: a pass
/// at the west coast; `room`: rows of ground behind the range, more rock beyond them.
struct Basin : LongCity {
    explicit Basin(bool gap = false, std::int32_t room = 40) : LongCity(2, 54) {
        buildings.by_id(20809)->ware = assets::ware::kAll;
        buildings.by_id(20809)->radius = 16;
        buildings.by_id(20990)->kind = assets::kind::kRock;
        world.island(0).header.fertility = 0xFFFF;  // every crop, where the ground is rich
        world.player(kComputer)->money = 30000;
        world.player(kComputer)->sales = 100 * 480;
        auto& map = world.island(0).map;
        for (std::int32_t y = 4; y < 46; ++y) {
            for (std::int32_t x = 0; x < 36; ++x) {
                const auto tx = static_cast<std::uint32_t>(x);
                const auto ty = static_cast<std::uint32_t>(y);
                const bool rock = (y >= 40 && !(gap && x < 4)) || y < 40 - room;
                if (rock && x % 2 == 0 && y % 2 == 0) {
                    REQUIRE(map.place(*buildings.by_id(20990), x, y, 0, 0).ok());
                } else if (!rock) {
                    REQUIRE(map.place(*buildings.by_id(kTree), x, y, 0, 0).ok());
                }
                map.set_city(tx, ty, sim::MapCell::kNoCity, sim::kNoPlayer);
            }
        }
        for (std::int32_t x = 22; x <= 31; ++x) {
            place(20411, x, 54);
        }
    }
    sim::ai::AiPlayer town() {
        sim::ai::AiPlayer p = player();
        auto& plan = p.plans.emplace_back();
        plan.stage = sim::ai::stage::kMain;
        plan.land = 3600;
        plan.slots[sim::ai::kSlotMarket].count = 1;
        return p;
    }
    /// Roads of the city north of the range.
    int roads_behind() {
        int n = 0;
        for (std::uint32_t y = 4; y < 40; ++y) {
            for (std::uint32_t x = 0; x < 36; ++x) {
                const auto& cell = world.island(0).map.top(x, y);
                const auto* b = buildings.by_sprite(cell.sprite);
                n += cell.city == 0 && b != nullptr && b->kind == assets::kind::kRoad ? 1 : 0;
            }
        }
        return n;
    }
};

}  // namespace

TEST_CASE("ai: open land for a farm lies near on foot, not behind a mountain range") {
    std::int32_t x = -1;
    std::int32_t y = -1;
    {
        // Woods right behind the range, and no way there.
        Basin g;
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        CHECK(!engine.field_land(g.town(), assets::ware::kTree, x, y));
    }
    // Through the pass in the west the same woods count, nearest to it.
    Basin g(true);
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    REQUIRE(engine.field_land(g.town(), assets::ware::kTree, x, y));
    CHECK(y < 46);
    CHECK(x < 18);
}

TEST_CASE("ai: a market that fills the only pass is a way through it only over its roads") {
    // A town whose Kontor stood in the pass, its road on the near side, counted the land behind as
    // reachable; no road got there, and the town never crossed the mountains.
    for (const bool both_sides : {false, true}) {
        Basin g(true);
        auto& market = *g.buildings.by_id(20809);
        REQUIRE(market.size_x == 2);
        for (const std::int32_t x : {0, 2}) {
            g.place(20809, x, 42);
        }
        for (std::int32_t x = 0; x < 4; ++x) {
            g.place(20411, x, 44);
            if (both_sides) {
                g.place(20411, x, 41);
            }
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        auto p = g.town();
        std::int32_t x = -1;
        std::int32_t y = -1;
        CHECK(engine.field_land(p, assets::ware::kTree, x, y) == both_sides);
        engine.leave_basin(p);
        CHECK((p.plans.front().slots[sim::ai::kSlotMarket].count == 1) == both_sides);
    }
}

TEST_CASE("ai: a market without a road yet is left on every side") {
    std::int32_t x = -1;
    std::int32_t y = -1;
    {
        // A fresh town: its market stands, its first road does not.
        Basin g(true);
        for (std::int32_t rx = 22; rx <= 31; ++rx) {
            g.place(kGround, rx, 54);
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        CHECK(engine.field_land(g.town(), assets::ware::kTree, x, y));
    }
    // A new market behind the mountains, before its first road.
    Basin g;
    g.place(20809, 18, 20);
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    REQUIRE(engine.field_land(g.town(), assets::ware::kTree, x, y));
    CHECK(y < 40);
}

TEST_CASE("ai: a town walled in by mountains crosses them with two markets and starts roads there") {
    for (const auto who : {sim::ai::character::kSettler, sim::ai::character::kIndustrialist}) {
        Basin g;
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        auto p = g.town();
        p.strategy.character = who;
        REQUIRE(g.roads_behind() == 0);
        engine.leave_basin(p);
        // One at the foot of the range, one behind it, and roads for the sites of the new part.
        CHECK(p.plans.front().slots[sim::ai::kSlotMarket].count == 3);
        CHECK(g.roads_behind() >= 5);
        REQUIRE(!p.stack.empty());
        CHECK(p.stack.back() == sim::ai::kLayout);
        // The new part is on foot from its own market now: nothing is left to cross.
        engine.leave_basin(p);
        CHECK(p.plans.front().slots[sim::ai::kSlotMarket].count == 3);
    }
}

TEST_CASE("ai: a walled-in town short of gold or tools waits, then crosses the mountains at a later survey") {
    for (const bool tools : {false, true}) {
        Basin g;
        const std::uint8_t ware = g.buildings.materials().tools;
        g.buildings.by_id(20809)->build_cost.tools = 4 * 32;
        if (tools) {
            g.world.city(0, 0)->goods[ware] = 0;
        } else {
            g.world.player(kComputer)->money = 0;
        }
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        auto p = g.town();
        const auto& plan = p.plans.front();
        engine.leave_basin(p);
        CHECK(plan.crossing);
        engine.go_on_crossing(p);
        CHECK(plan.crossing);
        CHECK(plan.slots[sim::ai::kSlotMarket].count == 1);
        // The goods for one market are enough for the first; the second waits again.
        g.world.player(kComputer)->money = 30000;
        g.world.city(0, 0)->goods[ware] = 4 * 32;
        engine.go_on_crossing(p);
        CHECK(plan.crossing);
        CHECK(plan.slots[sim::ai::kSlotMarket].count == 2);
        CHECK(g.roads_behind() == 0);
        g.world.city(0, 0)->goods[ware] = 4 * 32;
        engine.go_on_crossing(p);
        CHECK(!plan.crossing);
        CHECK(plan.slots[sim::ai::kSlotMarket].count == 3);
        CHECK(g.roads_behind() >= 5);
    }
}

TEST_CASE("ai: a farm's town crosses the mountains when no market gets nearer to open land it can walk to") {
    // Open land past a ledge too narrow for a market counted as a way out, and the town stayed small.
    struct Case {
        std::uint8_t slot;
        bool gap;
        bool crosses;
    };
    for (const Case& c : {Case{sim::ai::kSlotGrain, false, true}, Case{sim::ai::kSlotGrain, true, false},
                          Case{sim::ai::kSlotIronMine, false, false}}) {
        Basin g(c.gap);
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        auto p = g.town();
        auto& plan = p.plans.front();
        // The claim's search has no road run to put a market on.
        p.stack = {sim::ai::kClaimLand};
        p.search.building = 20809;
        p.search.slot = c.slot;
        p.search.target_x = 1;
        p.search.target_y = 47;
        engine.task_claim_land(p);
        CHECK((plan.slots[sim::ai::kSlotMarket].count == 3) == c.crosses);
        CHECK((g.roads_behind() > 0) == c.crosses);
        // The farm searches anew in the new land; without a crossing its slot rests.
        CHECK(plan.slots[c.slot].attempts == (c.crosses ? 0 : 2));
        CHECK(plan.slots[c.slot].fail_level == (c.crosses ? 0 : 2));
    }
}

TEST_CASE("ai: a farm's town crosses the mountains only to land its crop bears on, with fertile fields to any") {
    struct Case {
        std::uint8_t growth;  // of the ground, 128 rich
        bool fertile_fields;
        bool crosses;
    };
    for (const Case& c : {Case{128, false, true}, Case{0, false, false}, Case{0, true, true}}) {
        Basin g;
        g.buildings.by_id(kGround)->edge_growth = c.growth;
        sim::Rules rules;
        rules.fertile_fields = c.fertile_fields;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        auto p = g.town();
        const auto& plan = p.plans.front();
        p.stack = {sim::ai::kClaimLand};
        p.search.building = 20809;
        p.search.slot = sim::ai::kSlotGrain;
        p.search.target_x = 1;
        p.search.target_y = 47;
        engine.task_claim_land(p);
        CHECK((plan.slots[sim::ai::kSlotMarket].count == 3) == c.crosses);
        CHECK((g.roads_behind() > 0) == c.crosses);
        CHECK(plan.slots[sim::ai::kSlotGrain].attempts == (c.crosses ? 0 : 2));
    }
}

TEST_CASE("ai: another city's land in the way is no mountain range to cross") {
    Basin g(true);
    auto& map = g.world.island(0).map;
    for (std::int32_t y = 40; y < 46; ++y) {
        for (std::int32_t x = 0; x < 36; ++x) {
            REQUIRE(map.place(*g.buildings.by_id(kGround), x, y, 0, 0).ok());
            map.set_city(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), 1, kHuman);
        }
    }
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    auto p = g.town();
    engine.leave_basin(p);
    CHECK(p.plans.front().slots[sim::ai::kSlotMarket].count == 1);
    CHECK(!p.plans.front().crossing);
}

TEST_CASE("ai: a crossing that waits survives saving (version 27), without one the version stays") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    run(s, 8'000);
    CHECK(s.computers().state_version() < sim::ai::kStateWithCrossing);
    sim::ai::State state;
    {
        const std::vector<std::uint8_t> now = saved(s.computers());
        annokit::core::ByteReader in(now);
        sim::StateIn reader(in);
        sim::ai::Loader loader(reader, s.computers().state_version());
        loader(state);
        REQUIRE(reader.ok());
    }
    REQUIRE(!state.players.empty());
    if (state.players[0].plans.empty()) {
        state.players[0].plans.emplace_back();
    }
    state.players[0].plans[0].crossing = true;
    annokit::core::ByteWriter out;
    sim::ai::Saver saver(out, sim::ai::kStateWithCrossing);
    saver(state);
    const std::vector<std::uint8_t> bytes = out.take();
    annokit::core::ByteReader in(bytes);
    sim::ComputerPlayers computers(s);
    REQUIRE(computers.load(in, sim::ai::kStateWithCrossing));
    CHECK(computers.state_version() == sim::ai::kStateWithCrossing);
    CHECK(saved(computers) == bytes);
}

TEST_CASE("ai: no market crosses mountains with a pass, for a small valley or for the original's computers") {
    for (const int variant : {0, 1, 2}) {
        Basin g(variant == 0, variant == 1 ? 10 : 40);
        sim::Rules rules;
        rules.bugs.classic_ai = variant == 2;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        auto p = g.town();
        engine.leave_basin(p);
        CHECK(p.plans.front().slots[sim::ai::kSlotMarket].count == 1);
        CHECK(!p.plans.front().crossing);
        CHECK(g.roads_behind() == 0);
    }
}

TEST_CASE("ai: open land for a farm counts a crop's field only where it bears (K3)") {
    using sim::ai::Engine;
    // A plantation claims no market for desert grass its crop would not bear on.
    CHECK(Engine::field_open(true, true, true, true));
    CHECK(!Engine::field_open(true, true, true, false));
    // A herd's meadow is open wherever grass grows.
    CHECK(Engine::field_open(false, true, true, false));
    // Claimed or built-on land never counts.
    CHECK(!Engine::field_open(true, false, true, true));
    CHECK(!Engine::field_open(false, true, false, true));
}

namespace {

/// K3: the corn records (growing, ripe, withered) and a desert wood: trees on dry ground whose
/// Randwachs is a quarter, as the player's desert grass.
const std::string kCornAndDesert =
    "  @Nummer: 13\n  Id: 20651\n  Kind: 10\n  Gfx: 100\n  Size: 1, 1\n"
    "  Objekt: HAUS_PRODTYP\n    Kind: 10\n  EndObj\n"
    "  @Nummer: 14\n  Id: 20652\n  Kind: 10\n  Gfx: 101\n  Size: 1, 1\n"
    "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 45\n  EndObj\n"
    "  @Nummer: 15\n  Id: 20653\n  Kind: 10\n  Gfx: 102\n  Size: 1, 1\n"
    "  Objekt: HAUS_PRODTYP\n    Kind: 10\n    Doerrflg: 1\n  EndObj\n"
    "  @Nummer: 16\n  Id: 20203\n  Kind: 10\n  Gfx: 103\n  Size: 1, 1\n  Randwachs: 25\n"
    "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 53\n  EndObj\n";

/// Calls `ask(engine, p)` for the computer's city on the island whose wood's rows from
/// `desert_from` on stand on dry ground (50: none).
template <typename Ask>
auto with_desert_city(std::int32_t desert_from, bool corn_island, Ask ask) {
    Game g;
    g.buildings = make_buildings(kCornAndDesert);
    g.buildings.by_id(kKontor)->ware = sim::ware::kAll;
    sim::IslandMap& map = g.world.island(1).map;
    for (std::int32_t y = desert_from; y < 50; ++y) {
        for (std::int32_t x = 32; x <= 43; ++x) {
            REQUIRE(map.place(*g.buildings.by_id(20203), x, y, 0, 0).ok());
        }
    }
    map.capture_ground();
    if (!corn_island) {
        g.world.island(1).header.fertility = 0;
    }
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s);
    const sim::City* city = nullptr;
    for (const sim::City& c : g.world.cities()) {
        if (c.owner == kComputer) {
            city = &c;
        }
    }
    REQUIRE(city != nullptr);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.island = city->island;
    p.city = city->index;
    return ask(engine, p);
}

/// field_land of the computer's city for corn and for a meadow, with the wood's rows from
/// `desert_from` on dry ground (50: none).
std::pair<bool, bool> corn_and_meadow_land(std::int32_t desert_from, bool corn_island = true) {
    return with_desert_city(desert_from, corn_island, [](sim::ai::Engine& engine, const sim::ai::AiPlayer& p) {
        std::int32_t x = -1;
        std::int32_t y = -1;
        const bool corn = engine.field_land(p, assets::ware::kCornField, x, y);
        return std::pair{corn, engine.field_land(p, assets::ware::kWool, x, y)};
    });
}

}  // namespace

TEST_CASE("ai: an improved computer claims no open land for corn on desert ground (K3)") {
    // The island grows corn; its wood stands on ground that bears it fully: open land for corn.
    CHECK((corn_and_meadow_land(50) == std::pair{true, true}));
    // The whole wood on desert ground, a quarter's Randwachs: corn bears too little there for a
    // farm, no land is claimed for it; the herds' meadow still counts.
    CHECK((corn_and_meadow_land(0) == std::pair{false, true}));
    // Desert on the wood's lower half only: the upper half is land for corn.
    CHECK((corn_and_meadow_land(25) == std::pair{true, true}));
    // An island without corn at all.
    CHECK((corn_and_meadow_land(50, false) == std::pair{false, true}));
}

TEST_CASE("ai: trees bear on every desert tile, corn only on some (issue 949)") {
    // The woodcutters of the improved computer left the desert in their reach bare: the planting
    // asked the crops' fertility of the trees too, which never wither.
    const auto [corn, trees] = with_desert_city(0, true, [](const sim::ai::Engine& engine, const sim::ai::AiPlayer& p) {
        std::int32_t c = 0;
        std::int32_t t = 0;
        for (std::int32_t y = 0; y < 50; ++y) {
            for (std::int32_t x = 32; x <= 43; ++x) {
                c += engine.field_bears(p, assets::ware::kCornField, x, y) ? 1 : 0;
                t += engine.field_bears(p, assets::ware::kTree, x, y) ? 1 : 0;
            }
        }
        return std::pair{c, t};
    });
    CHECK(corn > 0);
    CHECK(corn < 50 * 12);
    CHECK(trees == 50 * 12);
}

TEST_CASE("ai: ore and gold follow a road around a barrier through successive markets") {
    for (const bool gold : {false, true}) {
        Game g;
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 20809\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 8\n    Ware: 1\n    Maxlager: 30\n  EndObj\n"
            "  @Nummer: 14\n  Id: 22302\n  Kind: 31\n  Gfx: 40\n  Size: 1, 1\n"
            "  @Nummer: 15\n  Id: 22301\n  Kind: 15\n  Gfx: 41\n  Size: 1, 1\n"
            "  @Nummer: 16\n  Id: 22401\n  Kind: 34\n  Gfx: 42\n  Size: 1, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 2\n  EndObj\n"
            "  @Nummer: 17\n  Id: 22405\n  Kind: 34\n  Gfx: 50\n  Size: 1, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 3\n  EndObj\n",
            "    Ware: 1\n    Maxlager: 30\n");
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s, 300'000);
        const auto* city = computer_city(g);
        REQUIRE(city != nullptr);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.has_city = true;
        p.island = city->island;
        p.city = city->index;
        auto& island = g.world.island(p.island);
        auto& map = island.map;
        const auto& mine = *g.buildings.by_id(gold ? 22405 : 22401);
        const auto deposit = [&](int x, int y, bool owned) {
            assets::IslandHeader::Deposit d;
            d.ware = mine.ware;
            d.x = static_cast<std::uint16_t>(x);
            d.y = static_cast<std::uint16_t>(y);
            d.kind = 1;
            d.amount = 500;
            island.header.deposits.push_back(d);
            REQUIRE(map.place(*g.buildings.by_id(22301), x, y, 0, 0).ok());
            if (owned) {
                // A slope in town, without room for the second half of a mine.
                REQUIRE(map.place(*g.buildings.by_id(22302), x + 1, y, 0, 0, kComputer, p.city).ok());
            } else {
                REQUIRE(map.place(*g.buildings.by_id(22302), x + 1, y, 0, 0).ok());
                REQUIRE(map.place(*g.buildings.by_id(22302), x + 1, y + 1, 0, 0).ok());
            }
        };
        deposit(39, 20, true);
        // The closest complete slope pair has no cart stop.
        deposit(33, 17, false);
        for (const auto& [x, y] :
             {std::pair{33, 18}, std::pair{34, 16}, std::pair{34, 19}, std::pair{35, 17}, std::pair{35, 18}}) {
            REQUIRE(map.place(*g.buildings.by_id(kSea), x, y, 0, 0).ok());
        }
        deposit(2, 40, false);
        // The build removes this treasure before the computer marks the vein as known.
        assets::IslandHeader::Deposit treasure;
        treasure.ware = assets::ware::kTreasure;
        treasure.x = 15;
        treasure.y = 17;
        island.header.deposits.push_back(treasure);
        deposit(14, 17, false);
        const auto before = island.header.deposits.size();
        for (int y = 0; y < 25; ++y) {
            REQUIRE(map.place(*g.buildings.by_id(kSea), 30, y, 0, 0).ok());
        }
        int steps = 0;
        while (steps < 12 && map.top(15, 17).sprite != mine.gfx) {
            REQUIRE(engine.develop_mine(p, mine, gold ? sim::ai::kSlotGoldMine : sim::ai::kSlotIronMine));
            ++steps;
        }
        CHECK(steps >= 3);
        REQUIRE(map.top(15, 17).sprite == mine.gfx);
        CHECK(engine.mine_reached(p, mine, 15, 17, 0, {}));
        REQUIRE(island.header.deposits.size() + 1 == before);
        CHECK(island.header.deposits.back().mask.contains(kComputer));
        CHECK(!island.header.deposits.front().mask.contains(kComputer));
        CHECK(!island.header.deposits[1].mask.contains(kComputer));
    }
}

TEST_CASE("ai: a mine search that floods all ground in vain gives the slot up until re-armed") {
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 20809\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 8\n    Ware: 1\n    Maxlager: 30\n  EndObj\n"
        "  @Nummer: 14\n  Id: 22302\n  Kind: 31\n  Gfx: 40\n  Size: 1, 1\n"
        "  @Nummer: 15\n  Id: 22301\n  Kind: 15\n  Gfx: 41\n  Size: 1, 1\n"
        "  @Nummer: 16\n  Id: 22401\n  Kind: 34\n  Gfx: 42\n  Size: 1, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 2\n  EndObj\n",
        "    Ware: 1\n    Maxlager: 30\n");
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s, 300'000);
    const auto* city = computer_city(g);
    REQUIRE(city != nullptr);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.has_city = true;
    p.island = city->island;
    p.city = city->index;
    auto& island = g.world.island(p.island);
    auto& map = island.map;
    const auto& mine = *g.buildings.by_id(22401);
    assets::IslandHeader::Deposit d;
    d.ware = mine.ware;
    d.x = 10;
    d.y = 40;
    d.kind = 1;
    d.amount = 500;
    island.header.deposits.push_back(d);
    REQUIRE(map.place(*g.buildings.by_id(22301), 10, 40, 0, 0).ok());
    REQUIRE(map.place(*g.buildings.by_id(22302), 11, 40, 0, 0).ok());
    REQUIRE(map.place(*g.buildings.by_id(22302), 11, 41, 0, 0).ok());
    // Water all around the vein: no road of the city reaches it.
    for (int i = 7; i <= 14; ++i) {
        for (const auto& [x, y] : {std::pair{i, 37}, std::pair{i, 44}, std::pair{7, i + 30}, std::pair{14, i + 30}}) {
            REQUIRE(map.place(*g.buildings.by_id(kSea), x, y, 0, 0).ok());
        }
    }
    CHECK(!engine.develop_mine(p, mine, sim::ai::kSlotIronMine));
    auto& slot = p.plans.front().slots[sim::ai::kSlotIronMine];
    CHECK(slot.fail_level == 2);
    CHECK(slot.attempts == 255);  // past the attempts of any computer order
    // Given up even at the widest search and with the vein in reach now: no further search.
    REQUIRE(map.place(*g.buildings.by_id(kGround), 14, 40, 0, 0).ok());
    slot.attempts = 0;
    CHECK(!engine.develop_mine(p, mine, sim::ai::kSlotIronMine));
    CHECK(slot.fail_level == 2);
    // The widest search no longer falls back to the near one.
    slot.fail_level = 1;
    REQUIRE(map.place(*g.buildings.by_id(kSea), 14, 40, 0, 0).ok());
    CHECK(!engine.develop_mine(p, mine, sim::ai::kSlotIronMine));
    CHECK(slot.fail_level == 2);
    // Re-armed (slot_ok, land_freed, the hourly new start), it searches and claims towards the vein.
    REQUIRE(map.place(*g.buildings.by_id(kGround), 14, 40, 0, 0).ok());
    slot.fail_level = 0;
    slot.attempts = 0;
    CHECK(engine.develop_mine(p, mine, sim::ai::kSlotIronMine));
}

TEST_CASE("ai: a mine search that reaches the vein but finds no market spot widens once, then gives up") {
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 20809\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 8\n    Ware: 1\n    Maxlager: 30\n  EndObj\n"
        "  @Nummer: 14\n  Id: 22302\n  Kind: 31\n  Gfx: 40\n  Size: 1, 1\n"
        "  @Nummer: 15\n  Id: 22301\n  Kind: 15\n  Gfx: 41\n  Size: 1, 1\n"
        "  @Nummer: 16\n  Id: 22401\n  Kind: 34\n  Gfx: 42\n  Size: 1, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 2\n  EndObj\n",
        "    Ware: 1\n    Maxlager: 30\n");
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s, 300'000);
    const auto* city = computer_city(g);
    REQUIRE(city != nullptr);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.has_city = true;
    p.island = city->island;
    p.city = city->index;
    auto& island = g.world.island(p.island);
    auto& map = island.map;
    const auto& mine = *g.buildings.by_id(22401);
    assets::IslandHeader::Deposit d;
    d.ware = mine.ware;
    d.x = 10;
    d.y = 40;
    d.kind = 1;
    d.amount = 500;
    island.header.deposits.push_back(d);
    REQUIRE(map.place(*g.buildings.by_id(22301), 10, 40, 0, 0).ok());
    REQUIRE(map.place(*g.buildings.by_id(22302), 11, 40, 0, 0).ok());
    REQUIRE(map.place(*g.buildings.by_id(22302), 11, 41, 0, 0).ok());
    // The vein lies open, but a market of no radius collects only its own ground: no spot on the
    // city's land reaches the first free tile of the way.
    auto& market = *g.buildings.by_id(20809);
    market.radius = 0;
    CHECK(!engine.develop_mine(p, mine, sim::ai::kSlotIronMine));
    auto& slot = p.plans.front().slots[sim::ai::kSlotIronMine];
    CHECK(slot.fail_level == 1);  // the near search reached it: next the whole ground
    slot.attempts = 0;
    CHECK(!engine.develop_mine(p, mine, sim::ai::kSlotIronMine));
    CHECK(slot.fail_level == 2);  // the whole ground in vain: given up
    // Given up: not searched again, although a market would reach the vein now.
    market.radius = 8;
    slot.attempts = 0;
    CHECK(!engine.develop_mine(p, mine, sim::ai::kSlotIronMine));
    CHECK(slot.fail_level == 2);
    CHECK(slot.attempts == 255);
    slot.fail_level = 0;
    slot.attempts = 0;
    CHECK(engine.develop_mine(p, mine, sim::ai::kSlotIronMine));
}

TEST_CASE("ai: a mine search without a market to claim with and no slope in town waits for supplies") {
    for (const bool with_market : {true, false}) {
        Game g;
        g.buildings =
            make_buildings(std::string(with_market ? "  @Nummer: 13\n  Id: 20809\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
                                                     "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 8\n    Ware: 1\n"
                                                     "    Maxlager: 30\n  EndObj\n"
                                                   : "") +
                               "  @Nummer: 14\n  Id: 22302\n  Kind: 31\n  Gfx: 40\n  Size: 1, 1\n"
                               "  @Nummer: 15\n  Id: 22301\n  Kind: 15\n  Gfx: 41\n  Size: 1, 1\n"
                               "  @Nummer: 16\n  Id: 22401\n  Kind: 34\n  Gfx: 42\n  Size: 1, 2\n"
                               "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 2\n  EndObj\n",
                           "    Ware: 1\n    Maxlager: 30\n");
        sim::Simulation s(g.world, g.buildings, g.figures);
        found_city(g, s, 300'000);
        const auto* city = computer_city(g);
        REQUIRE(city != nullptr);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.has_city = true;
        p.island = city->island;
        p.city = city->index;
        auto& island = g.world.island(p.island);
        auto& map = island.map;
        const auto& mine = *g.buildings.by_id(22401);
        assets::IslandHeader::Deposit d;
        d.ware = mine.ware;
        d.x = 10;
        d.y = 40;
        d.kind = 1;
        d.amount = 500;
        island.header.deposits.push_back(d);
        // The vein lies open on free land: only a market would bring it in.
        REQUIRE(map.place(*g.buildings.by_id(22301), 10, 40, 0, 0).ok());
        REQUIRE(map.place(*g.buildings.by_id(22302), 11, 40, 0, 0).ok());
        REQUIRE(map.place(*g.buildings.by_id(22302), 11, 41, 0, 0).ok());
        auto& slot = p.plans.emplace_back().slots[sim::ai::kSlotIronMine];
        p.plans.back().island = p.island;
        p.plans.back().city = p.city;
        slot.fail_level = 1;
        if (!with_market) {
            // No market building at all: given up at once.
            CHECK(!engine.develop_mine(p, mine, sim::ai::kSlotIronMine));
            CHECK(slot.fail_level == 2);
            CHECK(slot.attempts == 255);
            continue;
        }
        // A market the city cannot pay for: a matter of supplies, the search stays as wide as it was
        // and the slot waits for the market's bricks.
        auto& market = *g.buildings.by_id(20809);
        const auto bricks = g.buildings.materials().bricks;
        auto* town = computer_city(g);
        town->goods.resize(std::max<std::size_t>(town->goods.size(), std::size_t{bricks} + 1));
        town->goods[bricks] = 0;
        market.build_cost.bricks = sim::kStockUnitsPerTon;
        CHECK(!engine.develop_mine(p, mine, sim::ai::kSlotIronMine));
        CHECK(slot.fail_level == 1);
        CHECK(slot.attempts == 20809);
        // The market's id above 255 survives a save and load of the computers' state.
        {
            sim::ai::State kept;
            kept.players.push_back(p);
            annokit::core::ByteWriter out;
            sim::ai::Saver saver(out);
            saver(kept);
            const std::vector<std::uint8_t> bytes = out.take();
            annokit::core::ByteReader in(bytes);
            sim::StateIn reader(in);
            sim::ai::Loader loader(reader);
            sim::ai::State back;
            loader(back);
            REQUIRE(reader.ok());
            REQUIRE(back.players.size() == 1);
            p = back.players.front();
        }
        auto& loaded = p.plans.back().slots[sim::ai::kSlotIronMine];
        CHECK(loaded.fail_level == 1);
        CHECK(loaded.attempts == 20809);
        // The next refresh with the stocks unchanged leaves it waiting: no search.
        engine.rearm_mines(p);
        CHECK(loaded.attempts == 20809);
        // With the bricks in store the next refresh searches again and claims towards the vein.
        town->goods[bricks] = sim::kStockUnitsPerTon;
        engine.rearm_mines(p);
        CHECK(loaded.attempts == 0);
        CHECK(engine.develop_mine(p, mine, sim::ai::kSlotIronMine));
    }
}

TEST_CASE("ai: a mine search goes to the vein nearest the city's roads, not the first in the island's list") {
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 20809\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 8\n    Ware: 1\n    Maxlager: 30\n  EndObj\n"
        "  @Nummer: 14\n  Id: 22302\n  Kind: 31\n  Gfx: 40\n  Size: 1, 1\n"
        "  @Nummer: 15\n  Id: 22301\n  Kind: 15\n  Gfx: 41\n  Size: 1, 1\n"
        "  @Nummer: 16\n  Id: 22401\n  Kind: 34\n  Gfx: 42\n  Size: 1, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 2\n  EndObj\n",
        "    Ware: 1\n    Maxlager: 30\n");
    sim::Simulation s(g.world, g.buildings, g.figures);
    found_city(g, s, 300'000);
    const auto* city = computer_city(g);
    REQUIRE(city != nullptr);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.has_city = true;
    p.island = city->island;
    p.city = city->index;
    auto& island = g.world.island(p.island);
    auto& map = island.map;
    const auto& mine = *g.buildings.by_id(22401);
    const auto deposit = [&](int x, int y) {
        assets::IslandHeader::Deposit d;
        d.ware = mine.ware;
        d.x = static_cast<std::uint16_t>(x);
        d.y = static_cast<std::uint16_t>(y);
        d.kind = 1;
        d.amount = 500;
        island.header.deposits.push_back(d);
        REQUIRE(map.place(*g.buildings.by_id(22301), x, y, 0, 0).ok());
        REQUIRE(map.place(*g.buildings.by_id(22302), x + 1, y, 0, 0).ok());
        REQUIRE(map.place(*g.buildings.by_id(22302), x + 1, y + 1, 0, 0).ok());
    };
    // Both on free land; the far one comes first in the island's list.
    deposit(2, 40);
    deposit(20, 17);
    int steps = 0;
    while (steps < 12 && map.top(21, 17).sprite != mine.gfx && map.top(3, 40).sprite != mine.gfx) {
        REQUIRE(engine.develop_mine(p, mine, sim::ai::kSlotIronMine));
        ++steps;
    }
    CHECK(map.top(21, 17).sprite == mine.gfx);
    CHECK(map.top(3, 40).sprite != mine.gfx);
    CHECK(island.header.deposits[1].mask.contains(kComputer));
    CHECK(!island.header.deposits[0].mask.contains(kComputer));
}

namespace {

struct MineGame : Game {
    sim::ai::AiPlayer p;
    int road = 0;
    int row = 0;

    MineGame() {
        buildings = make_buildings(
            "  @Nummer: 13\n  Id: 20809\n  Kind: 14\n  Gfx: 30\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 8\n    Ware: 1\n    Maxlager: 30\n  EndObj\n"
            "  @Nummer: 14\n  Id: 22302\n  Kind: 31\n  Gfx: 40\n  Size: 1, 1\n"
            "  @Nummer: 15\n  Id: 22301\n  Kind: 15\n  Gfx: 41\n  Size: 1, 1\n"
            "  @Nummer: 16\n  Id: 22401\n  Kind: 34\n  Gfx: 42\n  Size: 1, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 2\n  EndObj\n"
            "  @Nummer: 17\n  Id: 22403\n  Kind: 34\n  Gfx: 50\n  Size: 1, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 2\n  EndObj\n",
            "    Ware: 1\n    Maxlager: 30\n");
    }

    void start(sim::Simulation& s) {
        found_city(*this, s, 300'000);
        const auto* city = computer_city(*this);
        REQUIRE(city != nullptr);
        p.player = kComputer;
        p.has_city = true;
        p.island = city->island;
        p.city = city->index;
        auto& map = world.island(p.island).map;
        for (const auto& pr : world.productions()) {
            if (pr.used && pr.island == p.island && map.top(pr.x, pr.y).sprite == buildings.by_id(kKontor)->gfx) {
                road = pr.x - 1;
                row = pr.y + 1;
                break;
            }
        }
        // Isolate the approaches west of the Kontor's road, inside its cart circle.
        REQUIRE(road >= 8);
        for (int y = -5; y <= 5; ++y) {
            if (y >= -2 && y <= 2) {
                REQUIRE(cell(0, y).city == p.city);
                REQUIRE(buildings.by_sprite(cell(0, y).sprite)->kind == assets::kind::kRoad);
            }
            for (int x = 1; x <= 8; ++x) {
                put(kSea, x, y, false);
            }
        }
    }

    const sim::MapCell& cell(int west, int south) const {
        return world.islands()[p.island].map.top(static_cast<std::uint32_t>(road - west),
                                                 static_cast<std::uint32_t>(row + south));
    }

    void put(std::uint32_t id, int west, int south, bool owned = true) {
        auto& map = world.island(p.island).map;
        REQUIRE(map.place(*buildings.by_id(id), road - west, row + south, 0, 0, owned ? kComputer : sim::kNoPlayer,
                          owned ? p.city : sim::MapCell::kNoCity)
                    .ok());
    }

    void vein(int west, int south, bool owned = true, bool deep = false) {
        auto& d = world.island(p.island).header.deposits.emplace_back();
        d.x = static_cast<std::uint16_t>(road - west - 1);
        d.y = static_cast<std::uint16_t>(row + south);
        d.ware = assets::ware::kOre;
        d.kind = deep ? 0 : 1;
        d.amount = 120 * sim::kStockUnitsPerTon;
        put(22301, west + 1, south, false);
        put(22302, west, south, owned);
        put(22302, west, south + 1, owned);
    }
};

}  // namespace

TEST_CASE("ai: a mine search takes the cheaper owned detour to the same cart stop") {
    MineGame g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    g.start(s);
    g.vein(5, 0);
    // Four steps straight across three free tiles cost seven. Five owned steps cost five.
    for (int x = 1; x <= 4; ++x) {
        g.put(kGround, x, 0, x == 4);
        g.put(kGround, x, -1);
    }
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    const auto& mine = *g.buildings.by_id(22401);
    REQUIRE(engine.develop_mine(g.p, mine, sim::ai::kSlotIronMine));
    CHECK(g.cell(5, 0).sprite == mine.gfx);
    CHECK(g.cell(2, 0).city == sim::MapCell::kNoCity);
    CHECK(g.buildings.by_sprite(g.cell(2, -1).sprite)->kind == assets::kind::kRoad);
}

TEST_CASE("ai: a mine search does not cross another city's land, nor take its slopes") {
    for (const bool foreign : {false, true}) {
        MineGame g;
        sim::Simulation s(g.world, g.buildings, g.figures);
        g.start(s);
        g.vein(5, -2, false);
        // The only way to the vein crosses a tile of another city; room for a market in town.
        for (int x = 1; x <= 4; ++x) {
            g.put(kGround, x, -2, false);
        }
        for (int x : {1, 2}) {
            g.put(kGround, x, -4);
            g.put(kGround, x, -3);
        }
        auto& map = g.world.island(g.p.island).map;
        const std::uint8_t other = g.p.city + 1;
        if (foreign) {
            REQUIRE(map.place(*g.buildings.by_id(kGround), g.road - 2, g.row - 2, 0, 0, kComputer, other).ok());
        }
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        const auto& mine = *g.buildings.by_id(22401);
        CHECK(engine.develop_mine(g.p, mine, sim::ai::kSlotIronMine) == !foreign);
        CHECK((g.cell(1, -2).city == g.p.city) == !foreign);  // a market claimed towards the vein
        if (foreign) {
            CHECK(g.p.plans.front().slots[sim::ai::kSlotIronMine].fail_level == 2);
        }
    }
    // A vein whose slopes all belong to another city has no site for a mine: given up.
    MineGame g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    g.start(s);
    g.vein(1, 0, false);
    auto& map = g.world.island(g.p.island).map;
    const std::uint8_t other = g.p.city + 1;
    for (int south : {0, 1}) {
        REQUIRE(map.place(*g.buildings.by_id(22302), g.road - 1, g.row + south, 0, 0, kComputer, other).ok());
    }
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    CHECK(!engine.develop_mine(g.p, *g.buildings.by_id(22401), sim::ai::kSlotIronMine));
    CHECK(g.p.plans.front().slots[sim::ai::kSlotIronMine].fail_level == 2);
    CHECK(g.p.plans.front().slots[sim::ai::kSlotIronMine].attempts == 255);
}

TEST_CASE("ai: a mine search prefers a cheaper claim to a ready mine when it can buy the market") {
    for (const bool funded : {false, true}) {
        MineGame g;
        sim::Simulation s(g.world, g.buildings, g.figures);
        g.start(s);
        g.vein(4, 2);
        for (int x = 1; x <= 3; ++x) {
            g.put(kGround, x, 2);
        }
        g.vein(2, -2, false);
        g.put(kGround, 1, -2);
        for (int x : {1, 2}) {
            g.put(kGround, x, -4);
            g.put(kGround, x, -3);
        }
        if (!funded) {
            g.buildings.by_id(20809)->build_cost.money = 100'000;
        }
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        const auto& mine = *g.buildings.by_id(22401);
        REQUIRE(engine.develop_mine(g.p, mine, sim::ai::kSlotIronMine));
        CHECK((g.cell(4, 2).sprite == mine.gfx) == !funded);
        CHECK((g.cell(2, -2).city == g.p.city) == funded);
    }
}

TEST_CASE("ai: a mine search tries a shallow mine when the nearer deep mine is unaffordable") {
    for (const bool funded : {false, true}) {
        MineGame g;
        sim::Simulation s(g.world, g.buildings, g.figures);
        g.start(s);
        g.vein(1, -2, true, true);
        g.vein(2, 2);
        g.put(kGround, 1, 2);
        auto& deep = *g.buildings.by_id(22403);
        if (!funded) {
            deep.build_cost.money = 100'000;
        }
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        const auto& mine = *g.buildings.by_id(22401);
        REQUIRE(engine.develop_mine(g.p, mine, sim::ai::kSlotIronMine));
        CHECK((g.cell(1, -2).sprite == deep.gfx) == funded);
        CHECK((g.cell(2, 2).sprite == mine.gfx) == !funded);
    }
}

TEST_CASE("ai: improved computers re-arm and develop mines in the planner, the original's computers not") {
    using namespace sim::ai;
    for (const auto& [who, classic] : {std::pair{character::kAggressor, false}, std::pair{character::kTrader, false},
                                       std::pair{character::kSettler, false}, std::pair{character::kTrader, true}}) {
        MineGame g;
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        g.start(s);
        g.vein(1, 0);
        g.world.player(kComputer)->money = 100'000;
        auto balance = g.world.balance();
        balance.computer_orders = {
            {sim::ComputerList::Aristocrats2, {{sim::ComputerNeed::Kind::Building, kSlotIronMine, 1}}}};
        g.world.set_balance(balance);
        State state;
        state.initialised = true;
        auto& p = state.players.emplace_back(g.p);
        p.cities = p.surveyed = 1;
        p.home_valid = true;
        p.home_island = p.island;
        p.home_city = p.city;
        p.strategy.character = who;
        p.stack = {kDevelop};
        p.budget = 1;
        auto& plan = p.plans.emplace_back();
        plan.island = p.island;
        plan.city = p.city;
        plan.stage = stage::kAristocrats2;
        plan.slots[kSlotGoldMine].attempts = 255;
        Engine engine(s, state);
        engine.tick(50);  // refresh the city
        REQUIRE(p.refresh_ms == g.world.time_ms());
        CHECK(plan.slots[kSlotGoldMine].attempts == (classic ? 255 : 0));
        engine.tick(50);  // run the stage's single order
        // Improved computers build the mine at once; the original's computers search for it (task_mine).
        CHECK((g.cell(1, 0).sprite == g.buildings.by_id(22401)->gfx) == !classic);
        CHECK((std::find(p.stack.begin(), p.stack.end(), kIronMine) != p.stack.end()) == classic);
    }
}

TEST_CASE("ai: a ship on fleet defense survives saving, a game without one keeps its version") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    run(s, 8'000);
    const std::uint16_t before = s.computers().state_version();
    CHECK(before < sim::ai::kStateWithFleetDefense);
    sim::ai::State state;
    {
        const std::vector<std::uint8_t> now = saved(s.computers());
        annokit::core::ByteReader in(now);
        sim::StateIn reader(in);
        sim::ai::Loader loader(reader, before);
        loader(state);
        REQUIRE(reader.ok());
    }
    REQUIRE(!state.players.empty());
    sim::ai::ShipNote& n = state.players[0].ships.emplace_back();
    n.id = 7;
    n.mission = sim::ai::kMissionDefend;
    n.param = 3;
    annokit::core::ByteWriter out;
    sim::ai::Saver saver(out, sim::ai::kStateWithFleetDefense);
    saver(state);
    const std::vector<std::uint8_t> bytes = out.take();
    annokit::core::ByteReader in(bytes);
    sim::ComputerPlayers computers(s);
    REQUIRE(computers.load(in, sim::ai::kStateWithFleetDefense));
    CHECK(computers.state_version() == sim::ai::kStateWithFleetDefense);
    CHECK(saved(computers) == bytes);
    annokit::core::ByteReader back(bytes);
    sim::StateIn reader(back);
    sim::ai::State loaded;
    sim::ai::Loader loader(reader, sim::ai::kStateWithFleetDefense);
    loader(loaded);
    REQUIRE(reader.ok());
    CHECK(loaded.players[0].ships.back().mission == sim::ai::kMissionDefend);
    CHECK(loaded.players[0].ships.back().param == 3);
    // The defense over, the state falls back to the version it had.
    loaded.players[0].ships.back().mission = 0;
    annokit::core::ByteWriter plain;
    sim::ai::Saver plain_saver(plain, before);
    plain_saver(loaded);
    const auto plain_bytes = plain.take();
    annokit::core::ByteReader plain_in(plain_bytes);
    REQUIRE(computers.load(plain_in, before));
    CHECK(computers.state_version() == before);
    CHECK(saved(computers) == plain_bytes);
}

TEST_CASE("ai settle: only an improved computer's first city is founded with goods it was given") {
    // Every colony ship had wood, tools and food put aboard from nowhere, also after its own load.
    for (const auto& [classic, colony] : {std::pair{false, false}, {false, true}, {true, true}}) {
        Game g;
        if (colony) {
            sim::City home;
            home.owner = kComputer;
            g.world.add_city(home);
        }
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.settle.active = true;
        p.settle.island = 1;
        p.settle.ship = g.world.ships().front().id;
        p.settle.regions = {{0, 0, 49, 49, 2000}};
        engine.settle_site_for(p);
        REQUIRE(p.settle.sailing);
        const bool given = g.world.ships().front().load(g.buildings.materials().wood) != 0;
        CHECK(given == (classic || !colony));
    }
}

TEST_CASE("ai settle: a colony ship that pirates robbed of its tools goes home instead of trying on") {
    for (const bool robbed : {false, true}) {
        Game g;
        sim::City home;
        home.owner = kComputer;
        home.warehouse_x = 2;
        home.warehouse_y = 2;
        g.world.add_city(home);
        g.buildings.by_id(kKontor)->build_cost.tools = 3 * 32;
        sim::Simulation s(g.world, g.buildings, g.figures);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.cities = 1;
        p.home_valid = true;
        p.settle.active = true;
        p.settle.crop = 44;
        p.settle.island = 1;
        sim::Ship& ship = g.world.ships().front();
        p.settle.ship = ship.id;
        p.settle.regions = {{0, 0, 49, 49, 2000}};
        engine.settle_site_for(p);
        REQUIRE(p.settle.sailing);
        // It lies at the site.
        ship.place(static_cast<std::uint32_t>(30 + p.settle.site_x), static_cast<std::uint32_t>(20 + p.settle.site_y));
        ship.target = {};
        ship.motion = {};
        const auto& m = g.buildings.materials();
        ship.cargo = {sim::CargoSlot{m.wood, 20 * 32}};
        if (!robbed) {
            ship.cargo.push_back(sim::CargoSlot{m.tools, 20 * 32});
        }
        const std::size_t cities = g.world.cities().size();
        p.stack.clear();
        engine.settle_land_for(p);
        CHECK(g.world.cities().size() == cities + (robbed ? 0U : 1U));
        CHECK(!p.settle.active);
        CHECK(p.settle.ship == 0);
        if (robbed) {
            CHECK(p.settle.previous_crop == 0);
            CHECK(p.stack.empty());
            CHECK(!ship.target.empty());  // on its way home
        }
    }
}

TEST_CASE("ai settle: a settlement that ends lets its colony plan go") {
    Game g;
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.settle.plan_crop = 44;
    p.settle.plan_ms = 1;
    p.settle.plan_ship = g.world.ships().front().id;
    engine.end_settlement_for(p);
    CHECK(p.settle.plan_crop == 0);  // its gold is free again
    CHECK(p.settle.plan_ms == 0);
    CHECK(p.settle.plan_ship == 0);
}

TEST_CASE("ai: a city given up leaves none of its Kontors behind (Rules::more_kontors)") {
    Game g;
    g.world.set_more_kontors(true);
    sim::City c;
    c.island = 1;
    c.owner = kComputer;
    c.warehouse_x = 44;
    c.warehouse_y = 10;
    g.world.add_city(c);
    sim::IslandMap& map = g.world.island(1).map;
    for (const std::int32_t y : {5, 10, 30}) {  // one before and one behind the first in the order of the map
        REQUIRE(map.place(*g.buildings.by_id(kKontor), 44, y, 0, 0, kComputer, 0).ok());
        sim::Production pr;
        pr.island = 1;
        pr.x = 44;
        pr.y = static_cast<std::uint16_t>(y);
        g.world.set_production(pr);
    }
    sim::Rules rules;
    rules.more_kontors = true;
    sim::Simulation s(g.world, g.buildings, g.figures, rules);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    p.has_city = true;
    p.island = 1;
    p.cities = 1;
    sim::ai::CityPlan plan;
    plan.island = 1;
    p.plans.push_back(plan);
    for (int step = 0; step < 5 && p.has_city; ++step) {
        engine.abandon_for(p);
    }
    CHECK(!p.has_city);
    for (const std::uint32_t y : {5U, 10U, 30U}) {
        CHECK(g.buildings.by_sprite(map.top(44, y).sprite) != g.buildings.by_id(kKontor));
    }
}

TEST_CASE("ai: the small shipyard stays when the site found for the big one is taken by then") {
    for (const bool taken : {false, true}) {
        Game g;
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 22115\n  Kind: 36\n  Gfx: 40\n  Size: 3, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 14\n  EndObj\n"
            "  @Nummer: 14\n  Id: 22111\n  Kind: 36\n  Gfx: 50\n  Size: 4, 3\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 14\n  EndObj\n");
        sim::City c;
        c.island = 1;
        c.owner = kComputer;
        g.world.add_city(c);
        sim::IslandMap& map = g.world.island(1).map;
        for (std::int32_t y = 5; y < 30; ++y) {  // the city's land, with a beach

            for (std::int32_t x = 5; x < 30; ++x) {
                REQUIRE(map.place(*g.buildings.by_id(x == 12 ? kBeach : kGround), x, y, 0, 0, kComputer, 0).ok());
            }
        }
        REQUIRE(map.place(*g.buildings.by_id(22115), 20, 20, 0, 0, kComputer, 0).ok());
        if (taken) {
            REQUIRE(map.place(*g.buildings.by_id(22115), 10, 10, 0, 0, kHuman, 1).ok());
        }
        sim::Rules rules;
        rules.demolish_refund = sim::Refund::Full;
        sim::Simulation s(g.world, g.buildings, g.figures, rules);
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kComputer;
        p.has_city = true;
        p.island = 1;
        p.yard_valid = true;
        p.yard_island = 1;
        p.yard_x = p.yard_y = 20;
        sim::ai::CityPlan plan;
        plan.island = 1;
        p.plans.push_back(plan);
        p.search.building = 22111;
        p.search.best = 1;
        p.search.best_x0 = p.search.best_y0 = 10;
        p.search.phase = 9;
        engine.shipyard_for(p);
        const auto old = sim::building_at(g.world, g.buildings, 1, {20, 20});
        const bool stands = old && old->type != nullptr && old->type->id == 22115;
        CHECK(stands == taken);
        CHECK(p.yard_x == (taken ? 20 : 10));
    }
}

TEST_CASE("ai: a tobacco farm counts as the tobacco goods its workshop makes of the harvest") {
    // The good of tobacco, sugar and cotton is made by no farm, so the improved computers counted
    // none and never planted ahead of their people.
    Game g;
    g.buildings = make_buildings(
        "  @Nummer: 13\n  Id: 20702\n  Kind: 14\n  Gfx: 40\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 6\n    Rohstoff: 46\n    Rohmenge: 1\n"
        "    Prodmenge: 1\n    Maxlager: 4\n    Interval: 20\n    Radius: 4\n  EndObj\n"
        "  @Nummer: 14\n  Id: 20703\n  Kind: 14\n  Gfx: 50\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 3\n    Ware: 15\n    Rohstoff: 6\n    Rohmenge: 2\n"
        "    Prodmenge: 1\n    Interval: 20\n  EndObj\n");
    sim::City c;
    c.island = 1;
    c.owner = kComputer;
    g.world.add_city(c);
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    const sim::ai::Engine engine(s, state);
    sim::ai::AiPlayer p;
    p.player = kComputer;
    const std::uint32_t half = engine.good_per_farm_for(p, g.world.cities().front(), assets::ware::kTobaccoField);
    const sim::ai::Sheet sheet(g.buildings);
    CHECK(half == sheet.producer(20702)->output / 4);  // half the full rate while none stands, two for one
    CHECK(engine.good_per_farm_for(p, g.world.cities().front(), assets::ware::kSugarField) == 0);  // no farm for it
}

TEST_CASE("ai: the soldiers a storm needs are found in whole numbers and never overflow") {
    using sim::ai::Engine;
    // The least k with a (k (k + 1) / 2 - m (m + 1) / 2) - b (k - m) >= c, counted up one by one.
    const auto counted = [](std::uint64_t health, std::uint64_t n, std::uint64_t work, std::uint64_t threat,
                            std::uint64_t walk) {
        const auto a = static_cast<std::int64_t>(health * 1000);
        const auto b = static_cast<std::int64_t>(n * walk * threat);
        const auto c = static_cast<std::int64_t>(n * work * threat);
        const std::int64_t m = b / a;
        std::int64_t k = m + 1;
        while (a * (k * (k + 1) / 2 - m * (m + 1) / 2) - b * (k - m) < c) {
            ++k;
        }
        return static_cast<std::size_t>(k);
    };
    for (const std::uint64_t n : {1U, 7U, 40U}) {
        for (const std::uint64_t work : {0U, 5'000U, 300'000U}) {
            for (const std::uint64_t threat : {1U, 90U, 4'000U}) {
                for (const std::uint64_t walk : {0U, 900U, 20'000U}) {
                    CHECK(Engine::storm_party(n * 640, n, work, threat, walk) ==
                          counted(n * 640, n, work, threat, walk));
                }
            }
        }
    }
    constexpr std::uint64_t kHuge = std::uint64_t{1} << 40U;
    CHECK(Engine::storm_party(640, 100, kHuge, kHuge, 0) == SIZE_MAX);
    CHECK(Engine::storm_party(640, 100, 1, kHuge, kHuge) == SIZE_MAX);
    CHECK(Engine::storm_party(kHuge * kHuge / 2 + 640, 1, 1, 1, 1) != 0);
    CHECK(Engine::storm_party(0, 1, 1, 1, 1) == SIZE_MAX);
}

namespace {

/// A capital whose settlers smoke and a colony with `farms` tobacco plantations and `shops` workshops
/// (docs/industrialist.md). A plantation makes 60 of the harvest a minute, a workshop 60
/// of the good from 120 of it.
struct TobaccoColony {
    static constexpr std::uint16_t kCapital = 1;
    static constexpr std::uint32_t kFarm = 20990;
    static constexpr std::uint32_t kShop = 20991;
    static constexpr std::uint8_t kGood = assets::ware::kTobaccoGoods;
    static constexpr std::uint8_t kLeaf = assets::ware::kTobacco;
    static constexpr std::uint16_t kY = 2;
    Game g;
    std::uint16_t island = 0;
    sim::ai::AiPlayer p;

    TobaccoColony(std::uint32_t people, std::uint16_t farms, std::uint16_t shops) {
        g.buildings = make_buildings(
            "  @Nummer: 13\n  Id: 20990\n  Kind: 14\n  Gfx: 40\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 1\n  EndObj\n"
            "  @Nummer: 14\n  Id: 20991\n  Kind: 14\n  Gfx: 50\n  Size: 2, 2\n"
            "  Objekt: HAUS_PRODTYP\n    Kind: 1\n  EndObj\n",
            "    Maxlager: 30\n", "Nahrung: 1.3\n");
        const auto define = [&](std::uint32_t id, std::int32_t kind, std::uint8_t ware, std::uint8_t raw,
                                std::uint32_t uses, std::uint32_t cost, std::uint32_t idle) {
            auto& b = *g.buildings.by_id(id);
            b.prod_kind = kind;
            b.ware = ware;
            b.raw_ware = raw;
            b.raw_amount = uses;
            b.produce_amount = 32;
            b.interval = 32;
            b.max_stock = 128;
            b.running_cost = cost;
            b.idle_cost = idle;
            b.build_cost.money = 300;
        };
        define(kFarm, assets::prod::kFarm, kLeaf, assets::ware::kTobaccoField, 32, 35, 15);
        define(kShop, assets::prod::kWorkshop, kGood, kLeaf, 64, 60, 10);
        assets::ResidentClass smokers;
        smokers.max_per_house = 6;
        smokers.needs.push_back({kGood, 6});
        g.buildings.set_resident_classes({smokers});
        island = g.add_coast_island(40, 72, 50, 17);
        g.food_port(kCapital, 45, people);
        g.food_port(island, 45, 0);
        for (const auto at : {kCapital, island}) {
            g.world.island(at).explore(kComputer);
            g.world.island(at).discover(kComputer);
            g.world.city(at, 0)->ensure_ware(kGood);
            g.world.city(at, 0)->ensure_ware(kLeaf);
            auto& plan = p.plans.emplace_back();
            plan.island = at;
            plan.land = 3000;
            plan.stage = at == kCapital ? sim::ai::stage::kMerchants : sim::ai::stage::kColony;
        }
        for (std::uint16_t k = 0; k < farms; ++k) {
            place(kFarm, static_cast<std::uint16_t>(2 * k), kY, true);
        }
        for (std::uint16_t k = 0; k < shops; ++k) {
            place(kShop, static_cast<std::uint16_t>(2 * k), kY + 3, true);
        }
        plan().slots[sim::ai::kSlotTobacco].count = farms;
        plan().slots[sim::ai::kSlotTobaccoGoods].count = shops;
        p.player = kComputer;
        p.island = island;
        p.home_island = kCapital;
        p.has_city = p.home_valid = true;
        p.budget = 10;
        p.cities = 2;
        p.max_stage = sim::ai::stage::kMerchants;
        p.strategy.character = sim::ai::character::kIndustrialist;
        money(100'000);
    }
    sim::ai::CityPlan& plan() { return p.plans.back(); }
    sim::City& home() { return *g.world.city(kCapital, 0); }
    sim::City& colony() { return *g.world.city(island, 0); }
    void money(std::int32_t gold) { g.world.player(kComputer)->money = gold; }
    void place(std::uint32_t id, std::uint16_t x, std::uint16_t y, bool on) {
        REQUIRE(g.world.island(island).map.place(*g.buildings.by_id(id), x, y, 0, 0, kComputer, 0).ok());
        sim::Production pr;
        pr.island = island;
        pr.x = x;
        pr.y = y;
        pr.enabled = on;
        g.world.set_production(pr);
    }
    /// Each producer on or off, with `made` in the last minute.
    void work(bool on, std::uint32_t made = 0) {
        for (sim::Production pr : std::vector<sim::Production>(g.world.productions())) {
            pr.enabled = on;
            pr.elapsed = 60;
            pr.produced = static_cast<std::uint16_t>(made);
            g.world.set_production(pr);
        }
    }
    void store() {  // the simulation recounts it from production records
        home().capacity = colony().capacity = 145 * assets::kStockUnitsPerTon;
    }
    [[nodiscard]] std::uint32_t standing(std::uint32_t id) const {
        std::uint32_t n = 0;
        const auto& map = g.world.islands()[island].map;
        for (const sim::Production& pr : g.world.productions()) {
            const auto* b =
                pr.used && pr.island == island ? g.buildings.by_sprite(map.top(pr.x, pr.y).sprite) : nullptr;
            n += b != nullptr && b->id == id ? 1U : 0U;
        }
        return n;
    }
    /// `n` game minutes of the capital's books, a loss of `loss` gold in each.
    void minutes(std::uint32_t n, std::int32_t loss = 0, std::uint32_t sold = 0, std::uint32_t price = 0) {
        for (std::uint32_t k = 0; k < n; ++k) {
            home().ledger.add(kGood, sim::GoodsFlow::Sold, sold);
            home().ledger.add(kGood, sim::GoodsFlow::SoldValue, price);
            home().ledger.close_minute(home().goods);
            sim::CitySample s;
            s.set(sim::CityFigure::RunningCosts, loss);
            home().history.close_minute(s);
        }
    }
    /// What the colony asks for of `slot` (its fields or its workshop).
    bool asks(sim::ai::Engine& engine, bool shop) {
        p.stack.clear();
        plan().slots[sim::ai::kSlotTobacco].attempts = plan().slots[sim::ai::kSlotTobaccoGoods].attempts = 0;
        if (shop) {
            (void)sim::ai::SupplyTest::processing(engine, p);
        } else {
            (void)sim::ai::SupplyTest::colony_luxury(engine, p, colony(), plan());
        }
        return !p.stack.empty();
    }
    /// The colony's look at its producers, `n` times a game minute apart.
    void shed(sim::ai::Engine& engine, std::uint32_t n) {
        for (std::uint32_t k = 0; k < n; ++k) {
            g.world.set_time_ms(g.world.time_ms() + 60'000);
            sim::ai::SupplyTest::shed_producers(engine, p, colony());
            p.refresh_ms = g.world.time_ms();
        }
    }
};

}  // namespace

TEST_CASE("ai crop capacity: the Industrialist's colony plants for what its cities use, not for its land") {
    using namespace sim::ai;
    TobaccoColony t(600, 4, 2);
    sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
    State state;
    Engine engine(s, state);
    t.store();
    const std::uint32_t used = SupplyTest::demand(engine, t.home(), t.kGood);
    REQUIRE(used > 60);
    REQUIRE(used <= 120);  // two of the four plantations' harvest make one workshop's 60
    t.work(true, 60);
    // Every plantation at full speed covers the people's use.
    CHECK(!t.asks(engine, false));
    t.p.strategy.character = character::kSettler;
    CHECK(t.asks(engine, false));  // another character goes by the land
    t.p.strategy.character = character::kIndustrialist;
    // Switched off they still count; at a third of the speed they do not cover it.
    t.work(false);
    CHECK(!t.asks(engine, false));
    t.work(true, 20);
    CHECK(t.asks(engine, false));
    // An hour's use in the colony's store, which no ship has fetched, comes first.
    t.colony().goods[t.kGood] = 60 * used;
    CHECK(!t.asks(engine, false));
    t.colony().goods[t.kGood] = 60 * used - 1;
    CHECK(t.asks(engine, false));
    // Nobody wants the good.
    t.home().inhabitants = {0};
    t.colony().goods[t.kGood] = 0;
    CHECK(!t.asks(engine, false));
}

TEST_CASE("ai crop capacity: repeated sales order the Industrialist's plantations, one bulk sale does not") {
    using namespace sim::ai;
    const auto asks = [](std::uint32_t minutes, std::uint32_t sold, std::uint32_t price) {
        TobaccoColony t(0, 2, 1);
        sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
        State state;
        Engine engine(s, state);
        t.store();
        t.work(true, 60);
        t.minutes(60);
        t.minutes(minutes, 0, sold, price);
        t.minutes(60 - minutes);
        return t.asks(engine, false);
    };
    CHECK(asks(60, 200, 600));
    CHECK(!asks(1, 12'000, 36'000));  // as much, to one ship
    CHECK(!asks(60, 200, 20));        // below what it costs to make
    CHECK(!asks(60, 20, 60));         // what stands makes that much
}

TEST_CASE("ai crop capacity: the Industrialist adds a workshop only for what its cities need") {
    using namespace sim::ai;
    TobaccoColony t(300, 8, 1);
    sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
    State state;
    Engine engine(s, state);
    t.store();
    t.work(true, 60);
    REQUIRE(SupplyTest::demand(engine, t.home(), t.kGood) <= 60);
    CHECK(!t.asks(engine, true));
    t.p.strategy.character = character::kSettler;
    CHECK(t.asks(engine, true));
    t.p.strategy.character = character::kIndustrialist;
    t.home().inhabitants = {600};
    CHECK(t.asks(engine, true));
    // The first one always, while somebody wants the good.
    t.home().inhabitants = {10};
    t.plan().slots[kSlotTobaccoGoods].count = 0;
    CHECK(t.asks(engine, true));
    t.home().inhabitants = {0};
    CHECK(!t.asks(engine, true));
}

TEST_CASE("ai crop capacity: a town plants cotton for the cloth its people use, not for its land") {
    using namespace sim::ai;
    constexpr std::uint8_t kWool = assets::ware::kWool;
    constexpr std::uint8_t kCloth = assets::ware::kCloth;
    for (const std::uint8_t who : {character::kSettler, character::kIndustrialist}) {
        // The plantations of the fixture grow cotton, and its people live in the town beside them.
        TobaccoColony t(0, 8, 4);
        auto& farm = *t.g.buildings.by_id(t.kFarm);
        farm.ware = kWool;
        farm.raw_ware = assets::ware::kCottonField;
        auto& shop = *t.g.buildings.by_id(t.kShop);
        shop.ware = kCloth;
        shop.raw_ware = kWool;
        assets::ResidentClass dressed;
        dressed.max_per_house = 6;
        dressed.needs.push_back({kCloth, 6});
        t.g.buildings.set_resident_classes({dressed});
        t.g.world.island(t.island).header.fertility = 0xFFFF;
        t.colony().inhabitants = {600};
        t.colony().ensure_ware(kCloth);
        t.colony().ensure_ware(kWool);
        t.p.strategy.character = who;
        auto& cotton = t.plan().slots[kSlotCotton];
        cotton.count = 8;
        t.plan().slots[kSlotWeberei].count = 4;
        sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
        State state;
        Engine engine(s, state);
        t.store();
        const auto asks = [&] {
            t.p.stack.clear();
            cotton.attempts = 0;
            return SupplyTest::need(engine, t.p, kSlotCotton, 11);
        };
        const std::uint32_t used = SupplyTest::demand(engine, t.colony(), kCloth);
        REQUIRE(used > 60);
        REQUIRE(used <= 120);
        // At full speed eight make twice what the town uses: the order's other three only cost.
        t.work(true, 60);
        CHECK(!asks());
        // At a third of the speed they do not cover it, whatever lies in store.
        t.work(true, 20);
        t.colony().goods[kCloth] = 60 * used;
        CHECK(asks());
        // Nor with too little to spare: new fields take long to yield.
        t.work(true, 30);
        CHECK(asks());
        // The second farm comes ahead of the need.
        t.work(true, 60);
        cotton.count = 1;
        CHECK(asks());
    }
}

TEST_CASE("ai crop capacity: producers a full store had stopped are not slow once a ship makes room") {
    using namespace sim::ai;
    TobaccoColony t(600, 4, 2);
    sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
    State state;
    Engine engine(s, state);
    t.store();
    const std::uint32_t used = SupplyTest::demand(engine, t.home(), t.kGood);
    REQUIRE(used > 60);
    REQUIRE(used <= 120);
    // Minutes of the colony's books: what the plantations and the workshops made and withheld.
    const auto books = [&](std::uint32_t n, std::uint32_t made, std::uint32_t withheld) {
        for (std::uint32_t k = 0; k < n; ++k) {
            for (const auto& [ware, makers] : {std::pair{t.kLeaf, 4U}, std::pair{t.kGood, 2U}}) {
                t.colony().ledger.add(ware, sim::GoodsFlow::Produced, makers * made);
                t.colony().ledger.add(ware, sim::GoodsFlow::Withheld, makers * withheld);
            }
            t.colony().ledger.close_minute(t.colony().goods);
        }
    };
    const auto asks = [&] { return std::pair{t.asks(engine, false), t.asks(engine, true)}; };
    t.plan().slots[kSlotTobaccoGoods].count = 1;  // so that the order has one more to give
    t.work(true, 5);
    // Full for a quarter of an hour, and a ship has just taken a load: their windows show nearly nothing.
    books(15, 0, 60);
    CHECK(asks() == std::pair(false, false));
    // Still so after some minutes at work.
    books(5, 60, 0);
    t.work(true, 40);
    CHECK(asks() == std::pair(false, false));
    books(5, 60, 0);
    CHECK(asks() == std::pair(false, false));
    // Slow ones are slow whether their store was full for a while or not: for want of raw material,
    // for a long way or poor fields they make a third with all the room they need.
    t.work(true, 20);
    books(5, 0, 60);
    books(10, 20, 0);
    CHECK(asks() == std::pair(true, true));
    books(15, 20, 0);
    CHECK(asks() == std::pair(true, true));
}

TEST_CASE("ai crop capacity: an Industrialist in lasting losses sheds its idle plantations down to the need") {
    using namespace sim::ai;
    // A full store, 16 plantations and 8 workshops, all off.
    TobaccoColony t(600, 16, 8);
    sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
    State state;
    Engine engine(s, state);
    t.store();
    t.colony().goods[t.kGood] = 145 * kTon;
    t.work(false);
    t.money(-3000);
    REQUIRE(SupplyTest::net_income(engine, t.p) < 0);
    // Not before the books show half an hour of losses, nor for another character.
    t.minutes(29, 300);
    t.shed(engine, 1);
    CHECK(t.standing(t.kFarm) == 16);
    t.minutes(1, 300);
    t.p.strategy.character = character::kSettler;
    t.shed(engine, 1);
    CHECK(t.standing(t.kFarm) == 16);
    t.p.strategy.character = character::kIndustrialist;
    // One a minute, however often it looks.
    t.shed(engine, 1);
    SupplyTest::shed_producers(engine, t.p, t.colony());
    SupplyTest::shed_producers(engine, t.p, t.colony());
    CHECK(t.standing(t.kFarm) + t.standing(t.kShop) == 23);
    t.shed(engine, 40);
    const std::uint32_t farms = t.standing(t.kFarm);
    const std::uint32_t shops = t.standing(t.kShop);
    const std::uint32_t used = SupplyTest::demand(engine, t.home(), t.kGood);
    CHECK(farms * 30 * 4 >= used * 5);
    CHECK(shops * 60 * 4 >= used * 5);
    CHECK((farms - 1) * 30 * 4 < used * 5);
    CHECK((shops - 1) * 60 * 4 < used * 5);
    CHECK(t.plan().slots[kSlotTobacco].count == farms);
    CHECK(t.plan().slots[kSlotTobaccoGoods].count == shops);
    // It stays so: nothing more goes, and with gold and an empty store nothing is built again.
    t.shed(engine, 5);
    CHECK(t.standing(t.kFarm) == farms);
    t.colony().goods[t.kGood] = 0;
    t.money(100'000);
    CHECK(!t.asks(engine, false));
    CHECK(!t.asks(engine, true));
}

TEST_CASE("ai crop capacity: a full colony sheds idle surplus after restart decisions and keeps a working chain") {
    using namespace sim::ai;
    TobaccoColony t(600, 16, 8);
    sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
    State state;
    Engine engine(s, state);
    t.store();
    t.home().goods[t.kGood] = t.colony().goods[t.kGood] = 145 * kTon;
    t.work(false);
    t.money(-3000);
    t.minutes(30, 300);
    for (int visit = 0; visit < 40; ++visit) {
        SupplyTest::production_switches(engine, t.p, t.colony());
        t.shed(engine, 1);
    }
    CHECK(t.standing(t.kFarm) == 4);
    CHECK(t.standing(t.kShop) == 2);
    const auto active_farm = [&] {
        return std::ranges::any_of(t.g.world.productions(), [&](const sim::Production& pr) {
            return pr.used && pr.island == t.island && pr.y == t.kY && pr.enabled;
        });
    };
    CHECK(!active_farm());
    t.home().goods[t.kGood] = t.colony().goods[t.kGood] = 0;
    SupplyTest::production_switches(engine, t.p, t.colony());
    CHECK(active_farm());
}

TEST_CASE("ai crop capacity: the Industrialist keeps running producers, its last chain and what it sells") {
    using namespace sim::ai;
    const auto left = [](std::uint32_t people, bool on, std::uint32_t sold, std::int32_t gold = -3000) {
        TobaccoColony t(people, 6, 3);
        sim::Simulation s(t.g.world, t.g.buildings, t.g.figures);
        State state;
        Engine engine(s, state);
        t.store();
        t.work(on, 60);
        t.money(gold);
        t.minutes(120, 300, sold, 3 * sold);
        t.shed(engine, 20);
        return std::pair{t.standing(t.kFarm), t.standing(t.kShop)};
    };
    CHECK(left(10, false, 0) == std::pair(2U, 1U));
    CHECK(left(0, false, 0) == std::pair(2U, 1U));           // nobody wants it now: the last chain stays
    CHECK(left(0, false, 0, -20'000) == std::pair(0U, 0U));  // deep in debt nothing is kept for later
    CHECK(left(10, false, 0, -20'000) == std::pair(2U, 1U));
    CHECK(left(10, true, 0) == std::pair(6U, 3U));    // at work
    CHECK(left(0, false, 170) == std::pair(6U, 3U));  // sold every minute
    CHECK(left(10, false, 0, 100'000) == std::pair(6U, 3U));
}

namespace {

/// Three towns with nothing to build: two whose visits end at once and one that takes all the calls of
/// its visit. The refresh interval ends at the same town each time.
struct QuietTowns {
    static constexpr std::uint64_t kStep = 50;
    Game g{false, 1000, false, 26, 160};
    std::array<std::uint16_t, 3> islands{};
    sim::Simulation s;
    sim::ai::State state;
    std::unique_ptr<sim::ai::Engine> engine;

    explicit QuietTowns(bool classic = false) : s(g.world, g.buildings, g.figures, rules(classic)) {
        islands = {1, g.add_coast_island(40, 72, 50, 17), g.add_coast_island(100, 72, 50, 17)};
        auto balance = g.world.balance();
        balance.computer_orders.clear();
        for (const auto list : {sim::ComputerList::Colony, sim::ComputerList::ColonyMaterials, sim::ComputerList::Main,
                                sim::ComputerList::MainRich}) {
            balance.computer_orders.push_back({list, {}});
        }
        g.world.set_balance(balance);
        state.initialised = true;
        auto& p = state.players.emplace_back();
        for (const std::uint16_t at : islands) {
            g.food_port(at, 45, 0);
            auto& plan = p.plans.emplace_back();
            plan.island = at;
            plan.stage = at == islands[1] ? sim::ai::stage::kMain : sim::ai::stage::kColony;
        }
        p.player = kComputer;
        p.cities = p.surveyed = 3;
        p.home_valid = true;
        p.home_island = islands[0];
        p.strategy.character = sim::ai::character::kIndustrialist;
        p.strategy.next_ms = std::numeric_limits<std::uint64_t>::max();
        engine = std::make_unique<sim::ai::Engine>(s, state);
    }
    static sim::Rules rules(bool classic) {
        sim::Rules r;
        r.bugs.classic_ai = classic;
        return r;
    }
    sim::ai::AiPlayer& p() { return state.players[0]; }
    sim::ai::CityPlan& plan(std::size_t k) { return p().plans[k]; }
    std::size_t marked() {
        return static_cast<std::size_t>(std::ranges::count(p().plans, true, &sim::ai::CityPlan::refreshed));
    }
    /// Plays on until a round has begun, one town refreshed; that town's place in `islands`.
    std::size_t begin_round() {
        for (int n = 0; n < 2000 && marked() != 1; ++n) {
            (void)step();
        }
        REQUIRE(marked() == 1);
        return static_cast<std::size_t>(std::ranges::find(p().plans, true, &sim::ai::CityPlan::refreshed) -
                                        p().plans.begin());
    }
    std::vector<std::uint8_t> save(std::uint32_t version) {
        annokit::core::ByteWriter out;
        sim::ai::Saver saver(out, version);
        saver(state);
        return out.take();
    }
    void load(const std::vector<std::uint8_t>& bytes, std::uint32_t version) {
        annokit::core::ByteReader in(bytes);
        sim::StateIn reader(in);
        sim::ai::Loader loader(reader, version);
        engine.reset();
        state = {};
        loader(state);
        REQUIRE(reader.ok());
        engine = std::make_unique<sim::ai::Engine>(s, state);
    }
    /// One step of the planner; the island whose town it refreshed.
    std::optional<std::uint16_t> step() {
        g.world.set_time_ms(g.world.time_ms() + kStep);
        engine->tick(static_cast<std::uint32_t>(kStep));
        return p().refresh_ms == g.world.time_ms() ? std::optional{p().island} : std::nullopt;
    }
    /// The refreshes of the next `ms`: when and which town.
    std::vector<std::pair<std::uint64_t, std::uint16_t>> play(std::uint64_t ms) {
        std::vector<std::pair<std::uint64_t, std::uint16_t>> out;
        for (std::uint64_t t = 0; t < ms; t += kStep) {
            if (const auto town = step()) {
                out.emplace_back(g.world.time_ms(), *town);
            }
        }
        return out;
    }
    /// The longest time `island` went without a refresh in the next `ms`.
    std::uint64_t longest_wait(std::uint16_t island, std::uint64_t ms) {
        std::uint64_t last = g.world.time_ms();
        std::uint64_t longest = 0;
        for (const auto& [at, town] : play(ms)) {
            if (town == island) {
                longest = std::max(longest, at - last);
                last = at;
            }
        }
        return std::max(longest, g.world.time_ms() - last);
    }
};

}  // namespace

TEST_CASE("ai refresh: every town of an improved computer gets its turn, whatever steps the visits take") {
    QuietTowns t;
    std::array<std::size_t, 3> refreshes{};
    const auto seen = t.play(1'200'000);
    for (const auto& [at, town] : seen) {
        ++refreshes[static_cast<std::size_t>(std::ranges::find(t.islands, town) - t.islands.begin())];
    }
    CHECK(std::ranges::min(refreshes) + 1 >= std::ranges::max(refreshes));
    for (const std::uint16_t island : t.islands) {
        CHECK(t.longest_wait(island, 1'200'000) < 40'000);
    }
}

TEST_CASE("ai refresh: the original's computers and a computer's only town keep the plain clock") {
    QuietTowns original(true);
    std::size_t due = 0;
    for (int n = 0; n < 12'000; ++n) {
        const auto& p = original.p();
        const bool develops = !p.stack.empty() && p.stack.back() == sim::ai::kDevelop &&
                              original.g.world.time_ms() + QuietTowns::kStep - p.refresh_ms >= 5100;
        due += develops ? 1U : 0U;
        CHECK(original.step().has_value() == develops);  // whichever town is visited then
        CHECK(original.marked() == 0);
    }
    CHECK(due > 100);
    QuietTowns one;
    for (const std::uint16_t lost : {one.islands[1], one.islands[2]}) {
        one.g.world.city(lost, 0)->owner = kHuman;
    }
    one.p().cities = 1;
    std::size_t refreshes = 0;
    for (int n = 0; n < 12'000; ++n) {
        const auto town = one.step();
        refreshes += town ? 1U : 0U;
        CHECK((!town || *town == one.islands[0]));
        CHECK(one.marked() == 0);
    }
    CHECK(refreshes > 100);
}

TEST_CASE("ai refresh: a town lost or given up in the middle of a round does not hold the others up") {
    enum class End : std::uint8_t { Lost, Destroyed, GivenUp, Both };
    for (const End end : {End::Lost, End::Destroyed, End::GivenUp, End::Both}) {
        for (const bool waiting : {true, false}) {  // a town that still waits, or the one that had its turn
            QuietTowns t;
            const std::size_t first = t.begin_round();
            const std::size_t gone = waiting ? (first + 1) % 3 : first;
            const auto drop = [&](std::size_t k, End how) {
                sim::City& c = *t.g.world.city(t.islands[k], 0);
                if (how == End::Lost) {
                    c.owner = kHuman;
                } else if (how == End::Destroyed) {
                    t.g.world.remove_city(t.islands[k], 0);
                } else {
                    t.plan(k).flags |= sim::ai::city_flag::kAbandon;
                }
            };
            drop(gone, end == End::Both ? End::Lost : end);
            if (end == End::Both) {
                drop((gone + 1) % 3, End::GivenUp);
            }
            const std::size_t last = (gone + 2) % 3;
            CHECK(t.longest_wait(t.islands[last], 120'000) < 40'000);
            if (end != End::Both) {
                CHECK(t.longest_wait(t.islands[(gone + 1) % 3], 120'000) < 40'000);
            }
        }
    }
}

TEST_CASE("ai refresh: a new town joins the round, the hourly new start begins one") {
    QuietTowns founded;
    founded.p().plans.pop_back();  // not visited yet
    CHECK(founded.longest_wait(founded.islands[2], 120'000) < 40'000);
    CHECK(founded.p().plans.size() == 3);
    QuietTowns t;
    (void)t.begin_round();
    t.g.world.set_time_ms(t.g.world.time_ms() + 4'000'000);
    const std::uint64_t before = t.p().init_ms;
    for (int n = 0; n < 100 && t.p().init_ms == before; ++n) {
        (void)t.step();
    }
    REQUIRE(t.p().init_ms != before);
    CHECK(t.marked() == 0);
    for (const std::uint16_t island : t.islands) {
        CHECK(t.longest_wait(island, 120'000) < 40'000);
    }
}

TEST_CASE("ai refresh: a game saved in the middle of a round goes on as the unsaved one") {
    using sim::ai::kStateWithRefreshRound;
    QuietTowns on;
    QuietTowns back;
    REQUIRE(on.begin_round() == back.begin_round());
    const std::vector<std::uint8_t> bytes = on.save(kStateWithRefreshRound);
    REQUIRE(back.save(kStateWithRefreshRound) == bytes);
    back.load(bytes, kStateWithRefreshRound);
    CHECK(back.marked() == 1);
    CHECK(back.play(600'000) == on.play(600'000));
    CHECK(back.save(kStateWithRefreshRound) == on.save(kStateWithRefreshRound));

    // The game writes the version only in a round, and an older save begins a new one.
    const auto version = [&](const std::vector<std::uint8_t>& state, std::uint32_t written) {
        annokit::core::ByteReader in(state);
        sim::ComputerPlayers computers(back.s);
        REQUIRE(computers.load(in, static_cast<std::uint16_t>(written)).ok());
        const std::uint16_t now = computers.state_version();
        CHECK((now != written || saved(computers) == state));
        return now;
    };
    CHECK(version(bytes, kStateWithRefreshRound) == kStateWithRefreshRound);
    (void)back.begin_round();
    const std::vector<std::uint8_t> older = back.save(sim::ai::kStateWithIndustrialist);
    CHECK(version(older, sim::ai::kStateWithIndustrialist) == sim::ai::kStateWithIndustrialist);
    back.load(older, sim::ai::kStateWithIndustrialist);
    CHECK(back.marked() == 0);
    for (const std::uint16_t island : back.islands) {
        CHECK(back.longest_wait(island, 120'000) < 40'000);
    }
}

TEST_CASE("ai: a computer with a strength of its own plays at that level, the others at the game's") {
    Game g;
    sim::World::GameSettings settings = g.world.game_settings();
    settings.difficulty = 3;
    g.world.set_game_settings(settings);
    sim::Simulation s(g.world, g.buildings, g.figures);
    sim::ai::State state;
    sim::ai::Engine engine(s, state);
    // Only the hardest level knows the whole map.
    const auto level = [&](sim::PlayerId id) {
        sim::ai::AiPlayer p;
        p.player = id;
        return engine.view(p).omniscient_level();
    };
    CHECK(level(kComputer));
    g.world.player(kComputer)->ai_level = 1;
    CHECK(!level(kComputer));
    CHECK(level(kHuman));
}
