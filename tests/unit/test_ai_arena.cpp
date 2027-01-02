// SPDX-License-Identifier: GPL-3.0-or-later
// The computer players over the first half hour of a game, without the original data (BT-1): a
// synthetic table with the buildings of the founding and pioneer stages (market, houses, woodcutter,
// fishing hut, chapel), two computers on two islands. They found their cities and build them up
// through site search, build orders and roads, run the same every time and through a savegame.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "../../engine/sim/src/ai/ai_archive.hpp"
#include "../../engine/sim/src/ai/ai_engine.hpp"
#include "../test_framework.hpp"
#include "golden.hpp"

#include "annokit/core/byte_reader.hpp"
#include "annokit/core/byte_writer.hpp"
#include "annokit/core/file.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/editor/players.hpp"
#include "o1602/sim/ai.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/sim/faction.hpp"
#include "o1602/sim/logistics.hpp"
#include "o1602/sim/save_game.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/state_io.hpp"

using namespace o1602;

namespace {

constexpr std::uint32_t kGround = 20101;
constexpr std::uint32_t kSea = 21201;
constexpr std::uint32_t kShoal = 21212;
constexpr std::uint32_t kBeach = 20501;
constexpr std::uint32_t kTree = 20202;
constexpr std::uint32_t kKontor = 22101;
constexpr std::uint32_t kMarket = 20809;
constexpr std::uint32_t kWoodcutter = 20701;
constexpr std::uint32_t kFisher = 20711;
constexpr std::uint32_t kChapel = 20803;
constexpr std::uint32_t kRoadDirt = 20411;
constexpr std::uint32_t kWebstube = 20507;
constexpr std::uint32_t kYard = 22115;
constexpr std::uint16_t kShipFigure = 21;

constexpr sim::PlayerId kFirst = 0;
constexpr sim::PlayerId kSecond = 1;
constexpr sim::PlayerId kTrader = 2;
constexpr sim::PlayerId kNatives = 3;

/// With `yard`, a weaving hut and the small shipyard too, so that a computer wants a yard; the
/// yard's carriers walk `yard_radius` tiles.
assets::BuildingTable make_buildings(bool yard = false, int yard_radius = 10) {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}, {"BGRUPPE", 5}, {"BGRUPPE_WARE", 6}};
    const std::string yard_records =
        "  @Nummer: +1\n  Id: 20507\n  Kind: 14\n  Gfx: 90\n  Size: 2, 2\n  Wegspeed: 120, 120, 120, 100\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Ware: 19\n    Rohstoff: 4\n    Rohmenge: 1\n    Prodmenge: 1\n"
        "    Maxlager: 4\n    Interval: 20\n    Kosten: 5, 2\n    Arbeiter: 2\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 50\n  EndObj\n"
        "  @Nummer: +1\n  Id: 22115\n  Kind: 36\n  Gfx: 100\n  Size: 2, 3\n  Wegspeed: 120, 120, 120, 100\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 14\n    Rohstoff: 23\n    Rohmenge: 2\n    Figurnr: 80\n    Radius: " +
        std::to_string(yard_radius) +
        "\n"
        "    Kosten: 30, 12\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 200\n  EndObj\n";
    const auto doc = assets::cod::parse(
        "Nahrung: 1.3\n"
        "Objekt: BGRUPPE\n"
        "  Nummer: 0\n  Prozent: 0\n  Maxwohn: 2\n  Steuer: 1.4\n"
        "  Objekt: BGRUPPE_WARE\n    Ware: 14, 0.6\n  EndObj\n"
        "  Nummer: 1\n  Prozent: 47\n  Maxwohn: 6\n  Steuer: 1.6\n"
        "  Objekt: BGRUPPE_WARE\n    Ware: 14, 0.6\n  EndObj\n"
        "EndObj\n"
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n  Wegspeed: 145, 120, 170, 100\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n  EndObj\n"  // growing ground, as the game's
        "  @Nummer: +1\n  Id: 21201\n  Kind: 19\n  Gfx: 1\n  Size: 1, 1\n"
        "  @Nummer: +1\n  Id: 20501\n  Kind: 23\n  Gfx: 2\n  Size: 1, 1\n  Destroyflg: 1\n"
        // A tree: growing, then ripe for the woodcutter.
        "  @Nummer: +1\n  Id: 20201\n  Kind: 10\n  Gfx: 3\n  Size: 1, 1\n  AnimAnz: 4\n  AnimAdd: 1\n"
        "  Wegspeed: 145, 120, 170, 100\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n    Interval: 160\n  EndObj\n"
        "  @Nummer: +1\n  Id: 20202\n  Kind: 10\n  Gfx: 7\n  Size: 1, 1\n  Wegspeed: 145, 120, 170, 100\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 53\n  EndObj\n"
        // Fish shoals in the sea: growing, then ripe for the fishing hut.
        "  @Nummer: +1\n  Id: 21211\n  Kind: 19\n  Gfx: 8\n  Size: 1, 1\n  AnimAnz: 6\n  AnimAdd: 1\n"
        "  AnimTime: 130\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n    Interval: 450\n  EndObj\n"
        "  @Nummer: +1\n  Id: 21212\n  Kind: 19\n  Gfx: 14\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 57\n  EndObj\n"
        // Roads: stone and dirt, each a family of straight, curve, T and cross.
        "  @Nummer: +1\n  Id: 20401\n  Kind: 1\n  Gfx: 15\n  Size: 1, 1\n  KreuzBase: 7\n"
        "  Wegspeed: 100, 100, 100, 100\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 5\n  EndObj\n"
        "  @Nummer: +1\n  Id: 20402\n  Kind: 1\n  Gfx: 16\n  Size: 1, 1\n  KreuzBase: 7\n  Wegspeed: 100, 100, 100, "
        "100\n"
        "  @Nummer: +1\n  Id: 20403\n  Kind: 1\n  Gfx: 17\n  Size: 1, 1\n  KreuzBase: 7\n  Wegspeed: 100, 100, 100, "
        "100\n"
        "  @Nummer: +1\n  Id: 20404\n  Kind: 1\n  Gfx: 18\n  Size: 1, 1\n  KreuzBase: 7\n  Wegspeed: 100, 100, 100, "
        "100\n"
        "  @Nummer: +1\n  Id: 20411\n  Kind: 1\n  Gfx: 19\n  Size: 1, 1\n  KreuzBase: 11\n"
        "  Wegspeed: 100, 100, 100, 100\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 2\n  EndObj\n"
        "  @Nummer: +1\n  Id: 20412\n  Kind: 1\n  Gfx: 20\n  Size: 1, 1\n  KreuzBase: 11\n  Wegspeed: 100, 100, 100, "
        "100\n"
        "  @Nummer: +1\n  Id: 20413\n  Kind: 1\n  Gfx: 21\n  Size: 1, 1\n  KreuzBase: 11\n  Wegspeed: 100, 100, 100, "
        "100\n"
        "  @Nummer: +1\n  Id: 20414\n  Kind: 1\n  Gfx: 22\n  Size: 1, 1\n  KreuzBase: 11\n  Wegspeed: 100, 100, 100, "
        "100\n"
        // Kontor I at the beach.
        "  @Nummer: +1\n  Id: 22101\n  Kind: 35\n  Gfx: 30\n  Size: 2, 3\n  Wegspeed: 120, 120, 120, 100\n  Strandflg: "
        "1\n  PlaceFlg: 1\n"
        "  KreuzBase: 15\n  Ausbauflg: 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Ware: 1\n    Rohstoff: 1\n    Rohmenge: 1\n    Radius: 14\n    "
        "Maxlager: 30\n    Figurnr: 82\n    Figuranz: 1\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Werkzeug: 3\n    Holz: 4\n    Money: 100\n  EndObj\n"
        // Market, pioneers' house, chapel.
        "  @Nummer: +1\n  Id: 20809\n  Kind: 14\n  Gfx: 40\n  Size: 4, 3\n  Wegspeed: 120, 120, 120, 100\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Ware: 1\n    Rohstoff: 1\n    Rohmenge: 1\n    Radius: 16\n    "
        "Maxlager: 30\n    Figurnr: 82\n    Figuranz: 2\n    Kosten: 10, 5\n"
        "    Arbeiter: 4\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Holz: 4\n    Money: 200\n  EndObj\n"
        "  @Nummer: +1\n  Id: 20605\n  Kind: 14\n  Gfx: 50\n  Size: 2, 2\n  Wegspeed: 120, 120, 120, 100\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 0\n    Radius: 6\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 20\n  EndObj\n"
        "  @Nummer: +1\n  Id: 20803\n  Kind: 14\n  Gfx: 60\n  Size: 2, 1\n  Wegspeed: 120, 120, 120, 100\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 18\n    Radius: 8\n    Kosten: 5\n    Arbeiter: 2\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Holz: 2\n    Money: 100\n  EndObj\n"
        // Woodcutter (wood from trees) and fishing hut (food from fish).
        "  @Nummer: +1\n  Id: 20701\n  Kind: 14\n  Gfx: 70\n  Size: 2, 2\n  Wegspeed: 120, 120, 120, 100\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 23\n    Rohstoff: 53\n    Rohmenge: 1\n    Prodmenge: 1\n    "
        "Maxlager: 4\n"
        "    Interval: 20\n    Figurnr: 75\n    Radius: 5\n    Kosten: 5, 2\n    Arbeiter: 2\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 50\n  EndObj\n"
        "  @Nummer: +1\n  Id: 20711\n  Kind: 28\n  Gfx: 80\n  Size: 1, 1\n  Wegspeed: 120, 120, 120, 100\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 6\n    Ware: 14\n    Rohstoff: 57\n    Rohmenge: 1\n    Prodmenge: 1\n    "
        "Maxlager: 4\n"
        "    Interval: 20\n    Figurnr: 86\n    Radius: 6\n    Kosten: 5, 2\n    Arbeiter: 2\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Holz: 2\n    Money: 100\n  EndObj\n" +
            (yard ? yard_records : std::string()) + "EndObj\n",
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
        "  Nummer: 80\n  Blocknr: 3\n  Speed: 220\n  Rotate: 8\n  Gfx: 0\n  Maxtrag: 4\n"
        "  Objekt: ANIM\n"
        "    Nummer: 0\n    Kind: 1\n    AnimOffs: 0\n    AnimAdd: 1\n    AnimAnz: 8\n    AnimSpeed: 85\n"
        "    Nummer: 1\n    Kind: 1\n    AnimOffs: 64\n    AnimAdd: 1\n    AnimAnz: 8\n    AnimSpeed: 85\n"
        "  EndObj\n"
        "  Nummer: 82\n  Blocknr: 3\n  Speed: 300\n  Speedtyp: 2\n  Rotate: 8\n  Gfx: 496\n  Maxtrag: 6\n"
        "  Objekt: ANIM\n"
        "    Nummer: 0\n    Kind: 1\n    AnimOffs: 0\n    AnimAdd: 1\n    AnimAnz: 8\n    AnimSpeed: 60\n"
        "    Nummer: 1\n    Kind: 1\n    AnimOffs: 64\n    AnimAdd: 1\n    AnimAnz: 8\n    AnimSpeed: 60\n"
        "  EndObj\n"
        "  Nummer: 75\n  Blocknr: 4\n  Speed: 220\n  Rotate: 8\n  Worktime: 8\n  Gfx: 0\n"
        "  Nummer: 86\n  Blocknr: 4\n  Speed: 320\n  Rotate: 8\n  Worktime: 14.5\n  Maxtrag: 3\n  Gfx: 0\n"
        "EndObj\n",
        types);
    auto table = assets::FigureTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// A world of 150 x 80 tiles of sea with two islands of 50 x 50 tiles, at (10, 15) and (90, 15):
/// open ground, a wood (columns 28..37), a beach facing east (column 46) and sea with fish (columns
/// 47..49). Players 0 and 1 are computers, each with a ship east of its island; 2 the trader, 3 the
/// natives. With `yard`, the buildings of make_buildings(true) and on each island a lake (columns
/// 38..40, rows 18..32) behind the coast, closer to the city's roads than the sea, with a beach on
/// its east shore (column 41). Without `fish`, the sea has no fish for a fishing hut; fish_from:
/// the first row with fish.
struct Arena {
    bool yard = false;
    bool fish = true;
    std::int32_t fish_from = 0;
    assets::BuildingTable buildings;
    assets::FigureTable figures = make_figures();
    sim::World world{150, 80};

    explicit Arena(bool with_yard = false, bool with_fish = true, std::int32_t fish_from_row = 0, int yard_radius = 10)
        : yard(with_yard),
          fish(with_fish),
          fish_from(fish_from_row),
          buildings(make_buildings(with_yard, yard_radius)) {
        add_island(10, 15);
        add_island(90, 15);
        std::vector<sim::Player> players(4);
        for (const sim::PlayerId p : {kFirst, kSecond}) {
            players[p].role = sim::PlayerRole::Computer;
            players[p].money = 20000;
        }
        sim::make_neutral(players[kTrader], sim::faction::kTrader);
        sim::make_neutral(players[kNatives], sim::faction::kNatives);
        world.set_players(players);
        add_ship(kFirst, 66, 40);
        add_ship(kSecond, 146, 40);
    }

    void add_island(std::uint32_t at_x, std::uint32_t at_y) {
        sim::IslandMap map(50, 50);
        for (std::int32_t y = 0; y < 50; ++y) {
            for (std::int32_t x = 0; x < 50; ++x) {
                std::uint32_t id = kGround;
                const bool lake_row = yard && y >= 18 && y <= 32;
                if (lake_row && x >= 38 && x <= 40) {
                    id = kSea;
                } else if (lake_row && x == 41) {
                    id = kBeach;
                } else if (x > 46) {
                    id = fish && y >= fish_from && x >= 48 && y % 2 == 0 ? kShoal : kSea;
                } else if (x == 46) {
                    id = kBeach;
                } else if (x >= 28 && x <= 37) {
                    id = kTree;
                }
                REQUIRE(map.place(*buildings.by_id(id), x, y, id == kBeach ? 3 : 0, 0).ok());
            }
        }
        map.capture_ground();
        sim::WorldIsland island{assets::IslandHeader{}, std::move(map), at_x, at_y};
        island.header.number = static_cast<std::uint8_t>(world.islands().size());
        island.header.width = 50;
        island.header.height = 50;
        island.header.fertility = 0xFFFFFFFFU;
        REQUIRE(world.add_island(std::move(island)).ok());
    }

    void add_ship(sim::PlayerId owner, std::uint32_t x, std::uint32_t y) {
        sim::Ship s = sim::make_ship("Ship", x, y, kShipFigure, owner, 2);
        s.cargo.resize(4);
        world.add_ship(s);
    }

    /// Buildings of `owner` by Id, each counted once at its origin.
    [[nodiscard]] std::map<std::uint32_t, std::size_t> built(sim::PlayerId owner) const {
        std::map<std::uint32_t, std::size_t> n;
        for (std::uint16_t i = 0; i < world.islands().size(); ++i) {
            const sim::IslandMap& map = world.islands()[i].map;
            for (std::uint32_t y = 0; y < map.height(); ++y) {
                for (std::uint32_t x = 0; x < map.width(); ++x) {
                    const sim::TilePos at{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)};
                    const auto b = sim::building_at(world, buildings, i, at);
                    if (b && b->origin.x == at.x && b->origin.y == at.y && map.top(x, y).owner == owner) {
                        ++n[b->type->id];
                    }
                }
            }
        }
        return n;
    }

    [[nodiscard]] std::size_t houses(sim::PlayerId owner) const {
        return static_cast<std::size_t>(
            std::count_if(world.houses().begin(), world.houses().end(), [&](const sim::House& h) {
                const sim::City* c = world.city(h.island, h.city);
                return c != nullptr && c->owner == owner;
            }));
    }

    [[nodiscard]] std::uint64_t inhabitants(sim::PlayerId owner) const {
        std::uint64_t n = 0;
        for (const sim::City& c : world.cities()) {
            if (c.owner == owner) {
                for (const std::uint32_t k : c.inhabitants) {
                    n += k;
                }
            }
        }
        return n;
    }

    [[nodiscard]] std::size_t cities_of(sim::PlayerId owner) const {
        return static_cast<std::size_t>(std::count_if(world.cities().begin(), world.cities().end(),
                                                      [&](const sim::City& c) { return c.owner == owner; }));
    }
};

void run(sim::Simulation& s, std::uint32_t ms) {
    for (std::uint32_t t = 0; t < ms; t += sim::Simulation::kTickMs) {
        s.tick();
    }
}

/// Runs the first computer of `a` until it founds its city, gives the city a weaving hut and takes
/// its ships away, so that it wants a yard; then up to `minutes` minutes for the yard. Returns the
/// yard it built.
std::optional<sim::BuildingAt> wanted_yard(Arena& a, sim::Simulation& s, int minutes) {
    for (int minute = 0; minute < 10 && a.cities_of(kFirst) == 0; ++minute) {
        run(s, 60'000);
    }
    REQUIRE(a.cities_of(kFirst) == 1);
    run(s, 60'000);
    std::uint16_t island = 0;
    std::uint8_t index = 0;
    for (const sim::City& c : a.world.cities()) {
        if (c.owner == kFirst) {
            island = c.island;
            index = c.index;
        }
    }
    bool weaving = false;
    for (std::int32_t y = 0; y < 50 && !weaving; ++y) {
        for (std::int32_t x = 0; x < 50 && !weaving; ++x) {
            sim::BuildOrder order;
            order.player = kFirst;
            order.island = island;
            order.items.push_back(sim::BuildItem{kWebstube, x, y, 0, 0});
            const sim::BuildPlan plan = sim::plan_build(a.world, a.buildings, order);
            if (plan.city == index && plan.items.front().ok()) {
                weaving = sim::execute_build(a.world, a.buildings, order, {}, nullptr).items.front().ok();
            }
        }
    }
    REQUIRE(weaving);
    a.world.erase_ships([](const sim::Ship& ship) { return ship.owner == kFirst; });
    for (int minute = 0; minute < minutes; ++minute) {
        run(s, 60'000);
        const sim::IslandMap& map = a.world.islands()[island].map;
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            for (std::uint32_t x = 0; x < map.width(); ++x) {
                const sim::TilePos at{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)};
                const auto b = sim::building_at(a.world, a.buildings, island, at);
                if (b && b->type->id == kYard && b->origin == at) {
                    return b;
                }
            }
        }
    }
    return std::nullopt;
}

std::vector<std::uint8_t> saved(const sim::ComputerPlayers& ai) {
    annokit::core::ByteWriter out;
    ai.save(out);
    return out.take();
}

}  // namespace

TEST_CASE("ai arena: only successful construction charges the city wood ledger") {
    Arena a;
    sim::Simulation s(a.world, a.buildings, a.figures);
    std::uint64_t cost = 0;
    for (int minute = 0; minute < 10; ++minute) {
        run(s, 60'000);
        for (const auto& event : s.take_construction_events()) {
            // The founding ship pays for the Kontor.
            if (event.kind == sim::ConstructionEvent::Kind::Placed && event.type && event.type->id != kKontor) {
                cost += event.type->build_cost.wood;
            }
        }
    }
    const auto wood = a.buildings.materials().wood;
    std::uint64_t booked = 0;
    for (const auto& city : a.world.cities()) {
        auto ledger = city.ledger;
        ledger.close_minute(city.goods);
        booked += ledger.totals(wood, 11).of(sim::GoodsFlow::Construction);
    }
    REQUIRE(cost > 0);
    CHECK(booked == cost);
}

TEST_CASE("ai arena: two computers found their cities and build them up over half an hour") {
    Arena a;
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 30 * 60'000);
    for (const sim::PlayerId p : {kFirst, kSecond}) {
        CHECK(a.cities_of(p) == 1);
        auto built = a.built(p);
        CHECK(built[kKontor] == 1);
        CHECK(built[kMarket] >= 1);
        CHECK(built[kWoodcutter] >= 1);
        CHECK(built[kFisher] >= 1);
        CHECK(built[kChapel] >= 1);
        CHECK(a.houses(p) >= 8);
        CHECK(built[kRoadDirt] >= 20);
        CHECK(a.inhabitants(p) >= 50);
        CHECK(a.world.players()[p].money > 0);
        if (a.houses(p) < 8 || a.inhabitants(p) < 50) {
            std::printf("  player %u: %llu inhabitants, money %d:", static_cast<unsigned>(p),
                        static_cast<unsigned long long>(a.inhabitants(p)), a.world.players()[p].money);
            for (const auto& [id, n] : built) {
                std::printf(" %u x%zu", id, n);
            }
            std::printf("\n");
        }
    }
}

TEST_CASE("ai arena: a new city without a site for its fishing hut builds its houses while its food lasts") {
    // No fish in the sea and no other food producer in the tables: the city's own producers never
    // feed it. It builds houses on what its Kontor holds instead of waiting for food with three
    // houses until the computer gives it up, but no more than that stock feeds with every house full.
    Arena a(false, false);
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 10 * 60'000);
    for (const sim::PlayerId p : {kFirst, kSecond}) {
        CHECK(a.cities_of(p) == 1);
        auto built = a.built(p);
        CHECK(built[kFisher] == 0);
        CHECK(a.houses(p) >= 8);
        CHECK(a.houses(p) <= 60);
        CHECK(a.inhabitants(p) >= 16);
        if (a.houses(p) < 8 || a.houses(p) > 60) {
            std::printf("  player %u: %zu houses, %llu inhabitants\n", static_cast<unsigned>(p), a.houses(p),
                        static_cast<unsigned long long>(a.inhabitants(p)));
        }
    }
}

TEST_CASE("ai arena: a computer sets its Kontor where a fishing hut finds fish") {
    // Fish only off the southern part of the coast (rows 24 and on, enough for a hut from row 30);
    // the computers' Kontor otherwise stands further north (row 16), out of the hut's reach.
    Arena a(false, true, 24);
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 10 * 60'000);
    for (const sim::PlayerId p : {kFirst, kSecond}) {
        REQUIRE(a.cities_of(p) == 1);
        for (const sim::City& c : a.world.cities()) {
            if (c.owner == p) {
                REQUIRE(c.warehouse_y.has_value());
                CHECK(*c.warehouse_y >= 22);
            }
        }
        CHECK(a.built(p)[kFisher] >= 1);
    }
}

TEST_CASE("ai arena: a computer builds its shipyard at the open sea, not at a lake inside the island") {
    Arena a(true);
    sim::Simulation s(a.world, a.buildings, a.figures);
    REQUIRE(a.cities_of(kFirst) == 0);
    for (int minute = 0; minute < 10 && a.cities_of(kFirst) == 0; ++minute) {
        run(s, 60'000);
    }
    REQUIRE(a.cities_of(kFirst) == 1);
    run(s, 60'000);
    // A weaving hut in the city makes the computer want a yard, the loss of its ship makes it ask.
    std::uint16_t island = 0;
    std::uint8_t index = 0;
    for (const sim::City& c : a.world.cities()) {
        if (c.owner == kFirst) {
            island = c.island;
            index = c.index;
        }
    }
    bool weaving = false;
    for (std::int32_t y = 0; y < 50 && !weaving; ++y) {
        for (std::int32_t x = 0; x < 50 && !weaving; ++x) {
            sim::BuildOrder order;
            order.player = kFirst;
            order.island = island;
            order.items.push_back(sim::BuildItem{kWebstube, x, y, 0, 0});
            const sim::BuildPlan plan = sim::plan_build(a.world, a.buildings, order);
            if (plan.city == index && plan.items.front().ok()) {
                weaving = sim::execute_build(a.world, a.buildings, order, {}, nullptr).items.front().ok();
            }
        }
    }
    REQUIRE(weaving);
    a.world.erase_ships([](const sim::Ship& ship) { return ship.owner == kFirst; });
    std::optional<sim::TilePos> yard;
    for (int minute = 0; minute < 15 && !yard; ++minute) {
        run(s, 60'000);
        const sim::IslandMap& map = a.world.islands()[island].map;
        for (std::uint32_t y = 0; y < map.height() && !yard; ++y) {
            for (std::uint32_t x = 0; x < map.width() && !yard; ++x) {
                const sim::TilePos at{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)};
                const auto b = sim::building_at(a.world, a.buildings, island, at);
                if (b && b->type->id == kYard && b->origin.x == at.x && b->origin.y == at.y) {
                    yard = at;
                }
            }
        }
    }
    REQUIRE(yard.has_value());
    CHECK(yard->x >= 43);  // its water side on the beach of column 46, not on the lake's (column 41)
    // Its carriers reach a store of the city for the wood of the ships.
    const auto at = sim::building_at(a.world, a.buildings, island, *yard);
    REQUIRE(at.has_value());
    sim::PathFinder finder;
    CHECK(sim::yard_reaches_store(finder, a.world, a.buildings, island, *at, a.figures.get(80)->speed_type));
}

TEST_CASE("ai arena: a shipyard reaches a store only within its circle, over land") {
    Arena a(true);
    sim::Simulation s(a.world, a.buildings, a.figures);
    for (int minute = 0; minute < 10 && a.cities_of(kFirst) == 0; ++minute) {
        run(s, 60'000);
    }
    REQUIRE(a.cities_of(kFirst) == 1);
    std::optional<sim::BuildingAt> kontor;
    std::uint16_t island = 0;
    for (std::uint16_t i = 0; i < a.world.islands().size() && !kontor; ++i) {
        const sim::IslandMap& map = a.world.islands()[i].map;
        for (std::uint32_t y = 0; y < map.height() && !kontor; ++y) {
            for (std::uint32_t x = 0; x < map.width() && !kontor; ++x) {
                const auto b = sim::building_at(a.world, a.buildings, i,
                                                {static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)});
                if (b && b->type->id == kKontor && map.top(x, y).owner == kFirst) {
                    kontor = b;
                    island = i;
                }
            }
        }
    }
    REQUIRE(kontor.has_value());
    const assets::BuildingType* type = a.buildings.by_id(kYard);
    REQUIRE(type != nullptr);
    const std::uint8_t speed = a.figures.get(80)->speed_type;
    sim::PathFinder finder;
    // Beside the Kontor, on the open ground of the city's west side.
    sim::BuildingAt near{type, {kontor->origin.x - 4, kontor->origin.y}, 0, 2, 3, kontor->city};
    CHECK(sim::yard_reaches_store(finder, a.world, a.buildings, island, near, speed));
    // Far up the coast: the Kontor lies outside the yard's circle.
    const std::int32_t far_y = kontor->origin.y > 25 ? 1 : 46;
    sim::BuildingAt far{type, {kontor->origin.x - 4, far_y}, 0, 2, 3, kontor->city};
    CHECK(!sim::yard_reaches_store(finder, a.world, a.buildings, island, far, speed));
    // Another city's store does not count.
    near.city = static_cast<std::uint8_t>(kontor->city + 1);
    CHECK(!sim::yard_reaches_store(finder, a.world, a.buildings, island, near, speed));
}

TEST_CASE("ai arena: a computer's shipyard builds ships of a package of the type it wants too") {
    Arena a(true);
    // A ship of a package beside each type the small yard builds.
    const assets::FigureType model = *a.figures.get(21);
    const std::array<assets::FigureType, 2> ship_and_wreck{model, model};
    const auto cog = a.figures.add_ship(ship_and_wreck, 0);
    const auto galley = a.figures.add_ship(ship_and_wreck, 2);
    REQUIRE(cog.ok());
    REQUIRE(galley.ok());
    sim::Simulation s(a.world, a.buildings, a.figures);
    REQUIRE(a.cities_of(kFirst) == 0);
    for (int minute = 0; minute < 10 && a.cities_of(kFirst) == 0; ++minute) {
        run(s, 60'000);
    }
    REQUIRE(a.cities_of(kFirst) == 1);
    run(s, 60'000);
    // A weaving hut in the city makes the computer want a yard, the loss of its ship makes it ask.
    std::uint16_t island = 0;
    std::uint8_t index = 0;
    for (const sim::City& c : a.world.cities()) {
        if (c.owner == kFirst) {
            island = c.island;
            index = c.index;
        }
    }
    bool weaving = false;
    for (std::int32_t y = 0; y < 50 && !weaving; ++y) {
        for (std::int32_t x = 0; x < 50 && !weaving; ++x) {
            sim::BuildOrder order;
            order.player = kFirst;
            order.island = island;
            order.items.push_back(sim::BuildItem{kWebstube, x, y, 0, 0});
            const sim::BuildPlan plan = sim::plan_build(a.world, a.buildings, order);
            if (plan.city == index && plan.items.front().ok()) {
                weaving = sim::execute_build(a.world, a.buildings, order, {}, nullptr).items.front().ok();
            }
        }
    }
    REQUIRE(weaving);
    a.world.erase_ships([](const sim::Ship& ship) { return ship.owner == kFirst; });
    std::optional<sim::TilePos> yard;
    for (int minute = 0; minute < 15 && !yard; ++minute) {
        run(s, 60'000);
        const sim::IslandMap& map = a.world.islands()[island].map;
        for (std::uint32_t y = 0; y < map.height() && !yard; ++y) {
            for (std::uint32_t x = 0; x < map.width() && !yard; ++x) {
                const sim::TilePos at{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)};
                const auto b = sim::building_at(a.world, a.buildings, island, at);
                if (b && b->type->id == kYard && b->origin.x == at.x && b->origin.y == at.y) {
                    yard = at;
                }
            }
        }
    }
    REQUIRE(yard.has_value());
    std::set<std::uint32_t> ordered;
    const auto package_ship = [&] { return ordered.count(*cog) + ordered.count(*galley) != 0; };
    for (int minute = 0; minute < 40 && !package_ship(); ++minute) {
        for (int k = 0; k < 6; ++k) {
            run(s, 10'000);
            for (sim::CostBuilding& b : a.world.cost_buildings()) {
                if (b.kind == sim::CostBuilding::Kind::Shipyard && b.order != sim::CostBuilding::kNoOrder) {
                    const std::uint32_t built = sim::yard_ship(b);
                    // The original's ship of the order's type or the package's beside it.
                    CHECK(a.figures.ship_type_of(built) == std::optional<std::uint8_t>{b.order});
                    ordered.insert(built);
                    // Taken back, so that the computer orders again: each order draws anew.
                    b.order = sim::CostBuilding::kNoOrder;
                }
            }
        }
        // Money for more ships.
        for (std::size_t p = 0; p < a.world.players().size(); ++p) {
            sim::Player* player = a.world.player(static_cast<sim::PlayerId>(p));
            player->money = std::max(player->money, 50'000);
        }
    }
    REQUIRE(!ordered.empty());
    // Of the orders, the dice pick the package's ship of the type now and then (the galley beside
    // KRIEG1, the cog beside HANDEL1).
    CHECK(package_ship());
}

TEST_CASE("ai arena: two runs of the same game stay the same, minute by minute") {
    Arena a;
    Arena b;
    sim::Simulation sa(a.world, a.buildings, a.figures);
    sim::Simulation sb(b.world, b.buildings, b.figures);
    for (int minute = 0; minute < 12; ++minute) {
        run(sa, 60'000);
        run(sb, 60'000);
        CHECK(sa.state_hash() == sb.state_hash());
        CHECK(saved(sa.computers()) == saved(sb.computers()));
    }
    CHECK(a.built(kFirst) == b.built(kFirst));
}

TEST_CASE("ai arena: a game with an industrialist and 0.9.8's settings stays in step, also with who joins later") {
    // As in multiplayer: each computer runs the same frames, and one that joins gets the game as a savegame.
    sim::Rules rules;
    rules.industrialists = true;
    rules.stricken_stay = true;
    rules.computer_wars = false;
    rules.warship_troops = true;
    Arena a;
    Arena b;
    sim::Simulation host(a.world, a.buildings, a.figures, rules);
    sim::Simulation peer(b.world, b.buildings, b.figures, rules);
    for (sim::Simulation* s : {&host, &peer}) {
        run(*s, 60'000);
        REQUIRE(s->computers().set_character(kSecond, sim::ai::character::kIndustrialist));
    }
    run(host, 4 * 60'000);
    run(peer, 4 * 60'000);
    const auto bytes = sim::write_game(a.world, a.buildings, &host, sim::SaveOptions{false});
    REQUIRE(bytes.ok());
    auto loaded = sim::read_game(*bytes, a.buildings, nullptr, &a.figures);
    REQUIRE(loaded.ok());
    sim::World world = std::move(loaded).value();
    REQUIRE(world.saved_rules().has_value());
    CHECK(*world.saved_rules() == rules);
    sim::Simulation joined(world, a.buildings, a.figures, *world.saved_rules());
    CHECK(!joined.state_damaged());
    for (int minute = 0; minute < 10; ++minute) {
        CHECK(peer.state_hash() == host.state_hash());
        CHECK(joined.state_hash() == host.state_hash());
        CHECK(saved(joined.computers()) == saved(host.computers()));
        for (sim::Simulation* s : {&host, &peer, &joined}) {
            run(*s, 60'000);
        }
    }
    CHECK(host.computers().state_version() >= sim::ai::kStateWithIndustrialist);
}

TEST_CASE("ai arena: a game saved while the computers build goes on as if never saved") {
    for (const std::uint32_t at : {3 * 60'000U, 7 * 60'000U}) {
        Arena a;
        sim::Simulation sa(a.world, a.buildings, a.figures);
        run(sa, at);
        const auto bytes = sim::write_game(a.world, a.buildings, &sa, sim::SaveOptions{false});
        REQUIRE(bytes.ok());
        auto loaded = sim::read_game(*bytes, a.buildings, nullptr, &a.figures);
        REQUIRE(loaded.ok());
        sim::World world = std::move(loaded).value();
        sim::Simulation sb(world, a.buildings, a.figures);
        CHECK(!sb.state_damaged());
        CHECK(sa.state_hash() == sb.state_hash());
        run(sa, 3 * 60'000);
        run(sb, 3 * 60'000);
        CHECK(sa.state_hash() == sb.state_hash());
        CHECK(saved(sa.computers()) == saved(sb.computers()));

        // The state put into a running game: nothing the computers remembered before counts.
        const auto state = saved(sa.computers());
        annokit::core::ByteReader reader(state);
        REQUIRE(sa.computers().load(reader, sa.computers().state_version()));
        run(sa, 60'000);
        run(sb, 60'000);
        CHECK(sa.state_hash() == sb.state_hash());
    }
}

// The arena for an hour, the same on every platform (golden hash, DS-2): two computers with at least 100
// houses each by then, through a savegame every ten minutes. O1602_DETERMINISM_MINUTES runs longer
// or shorter (the golden value is for 60), O1602_HASH_OUT writes the hash of every minute to a file:
// two platforms' files show the first minute they differ.
TEST_CASE("ai arena: an hour of two computers develops the same on every platform (golden hash)") {
    const auto minutes_text = annokit::core::environment_variable("O1602_DETERMINISM_MINUTES");
    const unsigned long minutes = minutes_text ? std::stoul(*minutes_text) : 60UL;
    // Rules::aggressors off: the three characters of the games saved before the aggressor.
    for (const bool aggressors : {false, true}) {
        sim::Rules rules;
        rules.aggressors = aggressors;
        Arena a;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        std::string out;
        for (unsigned long minute = 1; minute <= minutes; ++minute) {
            if (minute % 10 == 0) {
                // Half a minute, then through a savegame, then the other half on both.
                run(s, 30'000);
                const auto bytes = sim::write_game(a.world, a.buildings, &s, sim::SaveOptions{false});
                REQUIRE(bytes.ok());
                auto loaded = sim::read_game(*bytes, a.buildings, nullptr, &a.figures);
                REQUIRE(loaded.ok());
                sim::World world = std::move(loaded).value();
                sim::Simulation copy(world, a.buildings, a.figures, rules);
                run(s, 30'000);
                run(copy, 30'000);
                CHECK(copy.state_hash() == s.state_hash());
            } else {
                run(s, 60'000);
            }
            char line[64];
            std::snprintf(line, sizeof line, "%3lu %016llx\n", minute, static_cast<unsigned long long>(s.state_hash()));
            out += line;
        }
        CHECK(!s.state_damaged());
        CHECK(a.houses(kFirst) >= 100);
        CHECK(a.houses(kSecond) >= 100);
        if (minutes == 60) {
            // Without rebuilding, fire left these districts with 115 and 104 houses.
            CHECK(a.houses(kFirst) >= 165);
            CHECK(a.houses(kSecond) >= 165);
        }
        if (const auto path = annokit::core::environment_variable("O1602_HASH_OUT")) {
            std::ofstream(*path, std::ios::binary) << out;
        }
        if (minutes == 60) {
            // The computers' state version 4 (a search's target); the revised bread chain by default;
            // a woodcutter where trees are few when no place has many; public buildings amid the houses,
            // with a little chance. The military's state version 4 (the unit that goes first); chasing
            // leaves half the way searches of a tick to units with a way to go; up to 16 cities on an island
            // by default (only the rules' bytes); town zones and styles (state version 8); improved
            // computers without the original's gifts, setting their own taxes, moving on with less gold, seeing only
            // what their ships saw; saving for a colony whose crop none of their islands grows. Their cities keep the
            // figures of the statistics windows (their overview). One colony decision a step, among the original's
            // motives, with the ship kept for it; a crop only while the island search can found a colony (D2). Another
            // tavern, school or church while houses that need it lack it, until its search found no site (PB.7c). One
            // building task at a time: no second one takes over the search and reservation of the first (feedback 22).
            // With Rules::aggressors (its key in the rules) the aggressor dealt out among the characters; its
            // army against the strongest rival of either role, by level, and its staged raids.
            // Construction is charged once, when a building goes up.
            // Market districts favour fire coverage or gaps between unprotected houses.
            // Improved computers build again the houses and markets they lost, and a market for houses left without
            // one. The fingerprint holds the goods statistics of the running quarter of an hour only.
            // The Industrialist branch's changes to all improved computers (carts, roads to mines, towers against
            // raiders, supply, homes) on top of upstream's convoys, alliances and crops of the building table.
            // A need that stays open is booked once: only the goods statistics differ, not the game.
            // Improved computers keep a minimum stock for their runs in the cities where people live.
            test::check_golden(aggressors ? "arena after an hour" : "arena after an hour, three characters",
                               s.state_hash(), aggressors ? 0xf3520f7604ad228fULL : 0x1bee0971e9581b86ULL);
        }
    }
}

TEST_CASE("ai arena: taking the computers' land use draws nothing and changes nothing (PB.3)") {
    Arena a;
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 20 * 60'000);
    const std::uint64_t state = s.state_hash();
    const std::uint64_t world = test::world_hash(a.world, a.buildings);
    const auto ai_before = saved(s.computers());
    const std::vector<sim::ComputerPlayers::LandUseView> uses = s.computers().land_use();
    CHECK(s.state_hash() == state);
    CHECK(test::world_hash(a.world, a.buildings) == world);
    CHECK(saved(s.computers()) == ai_before);
    REQUIRE(!uses.empty());
    CHECK(std::ranges::any_of(uses, [](const auto& v) { return v.zone_valid && v.zone_free > 0; }));
    CHECK(std::ranges::all_of(uses, [](const auto& v) { return v.zone_work <= v.zone_free; }));
    CHECK(std::ranges::all_of(uses, [](const auto& v) { return v.house_tiles_outside_zone <= v.house_tiles; }));
}

TEST_CASE("ai arena: improved computers make peace with each other, the original's leave it as it is") {
    for (const bool classic : {false, true}) {
        Arena a;
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        a.world.diplomacy().relation(kFirst, kSecond).peace = sim::Treaty::None;
        a.world.diplomacy().relation(kSecond, kFirst).peace = sim::Treaty::None;
        run(s, 10 * 60'000);
        REQUIRE(a.cities_of(kFirst) == 1);
        REQUIRE(a.cities_of(kSecond) == 1);
        const sim::Treaty peace = a.world.diplomacy().relation(kFirst, kSecond).peace;
        CHECK((peace == sim::Treaty::Signed) == !classic);
        CHECK(a.world.diplomacy().relation(kFirst, kSecond).trade == sim::Treaty::Signed);
    }
}

TEST_CASE("ai arena: improved computers with peace only offered make no trade treaty") {
    // Feedback after 0.9.1: an offered peace still leaves them hostile (their towers fire), but it
    // counted as the end of the war, so both signed a trade treaty and a ship bought under fire.
    Arena a;
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::Diplomacy& d = a.world.diplomacy();
    d.relation(kFirst, kSecond) = sim::Relation{};
    d.relation(kSecond, kFirst) = sim::Relation{};
    d.relation(kFirst, kSecond).peace = sim::Treaty::Offered;
    d.relation(kSecond, kFirst).peace = sim::Treaty::Received;
    for (int minute = 0; minute < 5; ++minute) {
        // Damage keeps them too angry to sign the peace.
        d.relation(kFirst, kSecond).damage = 1000;
        d.relation(kSecond, kFirst).damage = 1000;
        run(s, 60'000);
        REQUIRE(d.hostile(kFirst, kSecond));
        CHECK(d.relation(kFirst, kSecond).trade == sim::Treaty::None);
        CHECK(d.relation(kSecond, kFirst).trade == sim::Treaty::None);
    }
}

TEST_CASE("ai arena: improved computers that like each other become allies, the original's never") {
    for (const bool classic : {false, true}) {
        Arena a;
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        bool allied = false;
        for (int minute = 0; minute < 10 && !allied; ++minute) {
            // Trade keeps them fond of each other.
            for (const auto& [x, y] : {std::pair{kFirst, kSecond}, std::pair{kSecond, kFirst}}) {
                a.world.diplomacy().relation(x, y).trade_mood = 20'000;
                a.world.diplomacy().relation(x, y).trust = sim::kTrustMax;
            }
            run(s, 60'000);
            allied = a.world.diplomacy().allied(kFirst, kSecond);
        }
        CHECK(allied == !classic);
    }
}

TEST_CASE("ai arena: an alliance a scenario starts with holds, but not with the original's computers") {
    for (const bool classic : {false, true}) {
        Arena a;
        auto op = editor::set_relations(a.world, kFirst, kSecond, editor::Relations{true, true, true});
        REQUIRE(op.ok());
        (*op)->apply(a.world);
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        CHECK(a.world.diplomacy().allied(kFirst, kSecond) == !classic);
        run(s, 5 * 60'000);
        CHECK(a.world.diplomacy().allied(kFirst, kSecond) == !classic);
    }
}

TEST_CASE("ai arena: an improved computer takes a trusted trader's alliance offer and refuses others with a reason") {
    struct Case {
        std::uint32_t trust;
        std::uint32_t trade;
        std::uint32_t tribute;
        std::optional<sim::AllianceRefusal> refusal;
        bool word_broken = false;
    };
    using sim::AllianceRefusal;
    for (const Case& c :
         {Case{0, 20'000, 20'000, AllianceRefusal::Trust}, Case{sim::kTrustMax, 0, 20'000, AllianceRefusal::Gold},
          Case{sim::kTrustMax, 0, 0, AllianceRefusal::Mood}, Case{sim::kTrustMax, 20'000, 0, {}},
          Case{sim::kTrustMax, 20'000, 0, AllianceRefusal::Word, true}}) {
        Arena a;
        a.world.player(kFirst)->role = sim::PlayerRole::Human;
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::Diplomacy& d = a.world.diplomacy();
        run(s, 60'000);
        sim::Relation& r = d.relation(kSecond, kFirst);
        r.trust = c.trust;
        r.trade_mood = c.trade;
        r.tribute = c.tribute;
        d.set_word_broken_ms(kFirst, c.word_broken ? a.world.time_ms() : 0);
        const std::uint64_t before = d.notices().total();
        using Order = sim::DiplomacyOrder;
        REQUIRE(s.execute(Order{kFirst, kSecond, Order::Kind::Alliance, sim::Treaty::Offered}).accepted);
        run(s, 60'000);
        CHECK(d.allied(kFirst, kSecond) == !c.refusal);
        std::optional<sim::AllianceRefusal> refusal;
        for (const sim::DiplomacyNotice& n : d.notices().since(before)) {
            if (n.kind == sim::DiplomacyNotice::Kind::AllianceRefused && n.to == kFirst && n.from == kSecond) {
                refusal = n.refusal;
            }
        }
        CHECK(refusal == c.refusal);
        if (c.refusal) {
            CHECK(d.relation(kFirst, kSecond).alliance == sim::Treaty::None);
            CHECK(d.relation(kSecond, kFirst).alliance == sim::Treaty::None);
        }
    }
}

TEST_CASE("ai arena: a ship ordered to attack an ally is refused, after the truce it is war") {
    Arena a;
    a.world.player(kFirst)->role = sim::PlayerRole::Human;
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::Diplomacy& d = a.world.diplomacy();
    const auto of = [&](sim::PlayerId owner) {
        for (const sim::Ship& ship : a.world.ships()) {
            if (ship.owner == owner) {
                return ship.id;
            }
        }
        return std::uint32_t{0};
    };
    sim::ShipOrder attack;
    attack.player = kFirst;
    attack.ship = of(kFirst);
    attack.target = sim::Target::other_ship(of(kSecond));
    attack.attack = true;
    REQUIRE(d.set_alliance(a.world, kFirst, kSecond, sim::Treaty::Offered, a.world.time_ms()));
    REQUIRE(d.set_alliance(a.world, kSecond, kFirst, sim::Treaty::Signed, a.world.time_ms()));
    CHECK(!s.execute(attack).accepted);
    CHECK(d.allied(kFirst, kSecond));
    REQUIRE(d.set_alliance(a.world, kFirst, kSecond, sim::Treaty::None, a.world.time_ms()));
    CHECK(!s.execute(attack).accepted);
    CHECK(!d.hostile(kFirst, kSecond));
    a.world.set_time_ms(a.world.time_ms() + sim::kTruceMs + 1);
    CHECK(s.execute(attack).accepted);
    CHECK(d.hostile(kFirst, kSecond));
    CHECK(d.word_broken(kFirst, a.world.time_ms()));
}

TEST_CASE("ai arena: an improved computer's alliance offer stands through a dip in the mood, not a fall") {
    // Withdrawn at half the offer's mood, a mood swinging with trade had it offered again and
    // again, with a message each time.
    Arena a;
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::Diplomacy& d = a.world.diplomacy();
    run(s, 60'000);
    REQUIRE(d.relation(kFirst, kSecond).peace == sim::Treaty::Signed);
    // Holds each one's mood for the other at `target` by the damage it remembers.
    const auto hold = [&](std::int32_t target) {
        for (const auto& [x, y] : {std::pair{kFirst, kSecond}, std::pair{kSecond, kFirst}}) {
            sim::Relation& r = d.relation(x, y);
            const std::int32_t mood = d.mood(a.world, x, y, 0, a.world.time_ms());
            const std::int64_t damage = std::int64_t{r.damage} + 4 * std::int64_t{mood - target};
            r.damage = static_cast<std::uint32_t>(std::clamp<std::int64_t>(damage, 0, 400));
        }
    };
    hold(5);
    d.relation(kFirst, kSecond).trust = sim::kTrustMax;
    REQUIRE(d.set_alliance(a.world, kFirst, kSecond, sim::Treaty::Offered, a.world.time_ms()));
    for (int step = 0; step < 18; ++step) {
        hold(5);
        run(s, 10'000);
    }
    CHECK(d.relation(kFirst, kSecond).alliance == sim::Treaty::Offered);
    for (int step = 0; step < 18; ++step) {
        hold(-30);
        run(s, 10'000);
    }
    REQUIRE(d.relation(kFirst, kSecond).alliance == sim::Treaty::None);
    // Withdrawn, it offers that partner no alliance for an hour, even when it likes it again; the
    // pause outlasts a save.
    // 21 with an aggressor among the two.
    const std::uint16_t version = s.computers().state_version();
    CHECK(version >= 20);
    const std::vector<std::uint8_t> bytes = saved(s.computers());
    annokit::core::ByteReader in(bytes);
    sim::ComputerPlayers computers(s);
    REQUIRE(computers.load(in, version).ok());
    CHECK(saved(computers) == bytes);
    const auto offered_within = [&](int minutes) {
        for (int step = 0; step < minutes * 6; ++step) {
            hold(5);  // the second offers nothing
            d.relation(kFirst, kSecond).damage = 0;
            d.relation(kFirst, kSecond).trade_mood = 20'000;
            d.relation(kFirst, kSecond).trust = sim::kTrustMax;
            run(s, 10'000);
            if (d.relation(kFirst, kSecond).alliance == sim::Treaty::Offered) {
                return true;
            }
        }
        return false;
    };
    CHECK(!offered_within(55));
    CHECK(offered_within(15));
}

TEST_CASE("ai arena: an improved computer takes its alliance offer back from one it no longer trusts") {
    enum class Lost { kNothing, kTrust, kWord };
    for (const Lost lost : {Lost::kNothing, Lost::kTrust, Lost::kWord}) {
        Arena a;
        a.world.player(kSecond)->role = sim::PlayerRole::Human;
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::Diplomacy& d = a.world.diplomacy();
        run(s, 60'000);
        REQUIRE(d.set_alliance(a.world, kFirst, kSecond, sim::Treaty::Offered, a.world.time_ms()));
        d.relation(kFirst, kSecond).trade_mood = 20'000;
        d.relation(kFirst, kSecond).trust = lost == Lost::kTrust ? 0 : sim::kTrustMax;
        d.set_word_broken_ms(kSecond, lost == Lost::kWord ? a.world.time_ms() : 0);
        run(s, 2 * 60'000);
        CHECK((d.relation(kFirst, kSecond).alliance == sim::Treaty::Offered) == (lost == Lost::kNothing));
    }
}

TEST_CASE("ai arena: an improved computer remembers an ally's ask for help through a save, the original's none") {
    // P1.8: the ask is how it learns of its ally's war (Strategy::help_asks, state 19).
    for (const bool classic : {false, true}) {
        Arena a;
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        run(s, 60'000);
        const std::uint16_t before = s.computers().state_version();
        s.computers().help_asked(kSecond, kFirst, kSecond);
        CHECK((s.computers().state_version() == 19) == !classic);
        if (!classic) {
            const std::vector<std::uint8_t> bytes = saved(s.computers());
            annokit::core::ByteReader in(bytes);
            sim::ComputerPlayers computers(s);
            REQUIRE(computers.load(in, 19).ok());
            CHECK(computers.state_version() == 19);
        } else {
            CHECK(s.computers().state_version() == before);
        }
    }
}

TEST_CASE("ai arena: an ally that answers an improved computer's ask for help gains its trust, another loses it") {
    // The enemy's offer of peace ends the matter, but help given before it counts.
    for (const auto& [helps, peace] : {std::pair{false, false}, {true, false}, {false, true}, {true, true}}) {
        Arena a;
        // The first is a person, the enemy a third settler without a city.
        a.world.player(kFirst)->role = sim::PlayerRole::Human;
        auto players = a.world.players();
        players.emplace_back();
        a.world.set_players(players);
        const auto enemy = static_cast<sim::PlayerId>(players.size() - 1);
        sim::Simulation s(a.world, a.buildings, a.figures);
        sim::Diplomacy& d = a.world.diplomacy();
        run(s, 60'000);
        REQUIRE(d.set_alliance(a.world, kFirst, kSecond, sim::Treaty::Offered, a.world.time_ms()));
        REQUIRE(d.set_alliance(a.world, kSecond, kFirst, sim::Treaty::Signed, a.world.time_ms()));
        const std::uint32_t wanted = sim::alliance_trust(a.world);
        d.relation(kSecond, kFirst).trust = wanted;
        REQUIRE(d.set_peace(a.world, enemy, kSecond, sim::Treaty::None, a.world.time_ms()));
        run(s, 60'000);
        CHECK(s.computers().state_version() == 26);  // it asked and waits
        const std::vector<std::uint8_t> bytes = saved(s.computers());
        annokit::core::ByteReader in(bytes);
        sim::ComputerPlayers computers(s);
        REQUIRE(computers.load(in, 26).ok());
        CHECK(saved(computers) == bytes);
        CHECK(d.relation(kSecond, kFirst).trust == wanted);
        if (helps) {
            REQUIRE(d.set_peace(a.world, kFirst, enemy, sim::Treaty::None, a.world.time_ms()));
        }
        if (peace) {
            REQUIRE(d.set_peace(a.world, enemy, kSecond, sim::Treaty::Offered, a.world.time_ms()));
        }
        for (int minute = 0; minute < 31; ++minute) {
            if (!peace) {  // the war goes on
                d.relation(kSecond, enemy).peace = sim::Treaty::None;
                d.relation(enemy, kSecond).peace = sim::Treaty::None;
            }
            run(s, 60'000);
        }
        CHECK(s.computers().state_version() < 26);
        if (helps) {
            CHECK(d.relation(kSecond, kFirst).trust == wanted + 20 * sim::kTrustPoint);
            CHECK(d.allied(kFirst, kSecond));
        } else {
            CHECK((d.relation(kSecond, kFirst).trust < wanted) == !peace);
        }
    }
}

TEST_CASE("ai arena: a measurement's delay of the first steps changes only when it is set") {
    // o1602-tool bench --ai-phase (tools/measure): runs of one world that differ by chance alone.
    const auto after = [](std::uint32_t delay) {
        Arena a;
        sim::Simulation s(a.world, a.buildings, a.figures);
        if (delay != ~0U) {
            s.computers().delay_first_step(delay);
        }
        run(s, 120'000);
        return s.state_hash();
    };
    const std::uint64_t plain = after(~0U);
    CHECK(after(0) == plain);
    CHECK(after(3) != plain);
}

TEST_CASE("ai arena: improved computers draw a character and keep it through a save, the original's draw none") {
    for (const bool classic : {false, true}) {
        Arena a;
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules.started());
        run(s, 5 * 60'000);
        const auto view = s.computers().view();
        REQUIRE(view.size() == 2);
        for (const auto& v : view) {
            CHECK((v.character != 0) == !classic);
            CHECK(v.character <= 5);
            CHECK(v.goal <= 3);
        }
        if (!classic) {
            CHECK(s.computers().state_version() >= 10);  // with the strategy
            const std::vector<std::uint8_t> bytes = saved(s.computers());
            annokit::core::ByteReader in(bytes);
            sim::ComputerPlayers computers(s);
            REQUIRE(computers.load(in, s.computers().state_version()).ok());
            const auto back = computers.view();
            REQUIRE(back.size() == 2);
            for (std::size_t i = 0; i < 2; ++i) {
                CHECK(back[i].character == view[i].character);
                CHECK(back[i].goal == view[i].goal);
            }
        }
    }
}

TEST_CASE("ai arena: legacy pools keep their exact draws by seed, never the industrialist") {
    // Each seed's draws of both computers, with and without the aggressor dealt, and with the
    // second computer given each character (0: none) before the first draws: digits as View::character.
    std::string drawn;
    for (const bool aggressors : {false, true}) {
        for (const std::uint64_t seed : {1U, 2U, 3U, 4U, 5U, 6U}) {
            for (std::uint8_t given = 0; given <= 4; ++given) {
                Arena a;
                a.world.reseed(seed);
                sim::Rules rules;
                rules.aggressors = aggressors;
                sim::Simulation s(a.world, a.buildings, a.figures, rules);
                if (given != 0) {
                    REQUIRE(s.computers().set_character(kSecond, given));
                }
                run(s, 5 * 60'000);
                for (const auto& v : s.computers().view()) {
                    CHECK(v.character >= 1);
                    CHECK((v.character <= (aggressors ? 4 : 3) || (v.player == kSecond && v.character == given)));
                    drawn += static_cast<char>('0' + v.character);
                }
                drawn += ' ';
            }
            drawn += '\n';
        }
    }
    // As drawn before the industrialist's id (p0mz0r/industrialist at 39416feb).
    CHECK(drawn ==
          "21 21 12 13 34 \n13 21 12 13 24 \n23 31 32 23 14 \n32 31 32 23 24 \n12 21 12 13 14 \n13 21 12 13 24 \n"
          "34 41 42 43 34 \n23 31 32 23 24 \n12 21 12 13 14 \n23 31 32 23 24 \n13 21 12 13 14 \n24 31 32 23 24 \n");
    // Beside a given industrialist the first still draws one it deals.
    for (const bool aggressors : {false, true}) {
        Arena a;
        sim::Rules rules;
        rules.aggressors = aggressors;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        REQUIRE(s.computers().set_character(kSecond, 5));
        run(s, 5 * 60'000);
        for (const auto& v : s.computers().view()) {
            CHECK((v.player == kSecond ? v.character == 5 : v.character >= 1 && v.character <= (aggressors ? 4 : 3)));
        }
    }
}

TEST_CASE("ai arena: all four character pools balance ten seats around an assigned settler") {
    for (const bool aggressors : {false, true}) {
        for (const bool industrialists : {false, true}) {
            Arena a;
            a.world.set_players(std::vector<sim::Player>(10, a.world.players()[kFirst]));
            sim::Rules rules;
            rules.aggressors = aggressors;
            rules.industrialists = industrialists;
            sim::Simulation s(a.world, a.buildings, a.figures, rules);
            sim::ai::State state;
            sim::ai::Engine engine(s, state);
            REQUIRE(engine.set_character(kSecond, 3));
            REQUIRE(state.players.size() == 10);
            std::map<std::uint8_t, unsigned> counts{{1, 0}, {2, 0}, {3, 0}};
            if (aggressors) {
                counts[4] = 0;
            }
            if (industrialists) {
                counts[5] = 0;
            }
            for (auto& seat : state.players) {
                engine.plan_strategy_for(seat);
                REQUIRE(counts.contains(seat.strategy.character));
                ++counts.at(seat.strategy.character);
            }
            CHECK(state.players[kSecond].strategy.character == 3);
            for (const auto& entry : counts) {
                CHECK(entry.second >= state.players.size() / counts.size());
                CHECK(entry.second <= (state.players.size() + counts.size() - 1) / counts.size());
            }
        }
    }
}

TEST_CASE("ai arena: all four pools draw identically across a pre-draw save and keep their seats") {
    for (const bool aggressors : {false, true}) {
        for (const bool industrialists : {false, true}) {
            Arena a;
            sim::Rules rules;
            rules.aggressors = aggressors;
            rules.industrialists = industrialists;
            sim::Simulation host(a.world, a.buildings, a.figures, rules);
            const auto bytes = sim::write_game(a.world, a.buildings, &host, sim::SaveOptions{false});
            REQUIRE(bytes.ok());
            auto loaded = sim::read_game(*bytes, a.buildings, nullptr, &a.figures);
            REQUIRE(loaded.ok());
            sim::Simulation peer(*loaded, a.buildings, a.figures, sim::Rules{}.started());
            CHECK(peer.rules() == rules);
            run(host, 5 * 60'000);
            run(peer, 5 * 60'000);
            CHECK(host.state_hash() == peer.state_hash());
            const auto seats = host.computers().view();
            REQUIRE(seats.size() == 2);
            CHECK(seats[0].character != seats[1].character);
            const auto after = sim::write_game(a.world, a.buildings, &host, sim::SaveOptions{false});
            REQUIRE(after.ok());
            auto resumed = sim::read_game(*after, a.buildings, nullptr, &a.figures);
            REQUIRE(resumed.ok());
            sim::Simulation next(*resumed, a.buildings, a.figures);
            run(next, 60'000);
            for (const auto& seat : next.computers().view()) {
                CHECK(seat.character == seats.at(seat.player).character);
            }
        }
    }
}

TEST_CASE("ai arena: an industrialist goes through a save in a version of its own only while there is one") {
    Arena a;
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 60'000);
    CHECK(!s.computers().set_character(kFirst, 0));
    CHECK(!s.computers().set_character(kFirst, 6));  // no such character
    REQUIRE(s.computers().set_character(kSecond, 3));
    const std::uint16_t before = s.computers().state_version();
    const std::vector<std::uint8_t> settler = saved(s.computers());
    CHECK(before < 21);
    // The game's computers' state, changed by `edit`, written in `version` and read into `into`.
    const auto load_edited = [&](sim::ComputerPlayers& into, std::uint32_t version, const auto& edit) {
        const std::vector<std::uint8_t> now = saved(s.computers());
        annokit::core::ByteReader in(now);
        sim::StateIn reader(in);
        sim::ai::State state;
        sim::ai::Loader loader(reader, s.computers().state_version());
        loader(state);
        REQUIRE(reader.ok());
        for (sim::ai::AiPlayer& p : state.players) {
            edit(p);
        }
        annokit::core::ByteWriter out;
        sim::ai::Saver saver(out, version);
        saver(state);
        const std::vector<std::uint8_t> written = out.take();
        annokit::core::ByteReader again(written);
        return into.load(again, static_cast<std::uint16_t>(version)).ok();
    };
    const auto second = [&] {
        sim::ai::Strategy st;
        load_edited(s.computers(), sim::ComputerPlayers::max_state_version(), [&](const sim::ai::AiPlayer& p) {
            if (p.player == kSecond) {
                st = p.strategy;
            }
        });
        return st;
    };
    // An aggressor that raids and waits on an appeasement, made an industrialist: all of it forgotten.
    REQUIRE(s.computers().set_character(kSecond, 4));
    REQUIRE(load_edited(s.computers(), sim::ComputerPlayers::max_state_version(), [](sim::ai::AiPlayer& p) {
        if (p.player == kSecond) {
            p.strategy.raid = true;
            p.strategy.raid_until_ms = 1;
            p.strategy.appeased = {kFirst};
        }
    }));
    CHECK(second().raid);
    CHECK(s.computers().state_version() == 24);  // the raid's deadline
    REQUIRE(s.computers().set_character(kSecond, 5));
    const sim::ai::Strategy industrialist = second();
    CHECK(industrialist.character == 5);
    CHECK(!industrialist.raid);
    CHECK(industrialist.raid_until_ms == 0);
    CHECK(industrialist.appeased.empty());
    CHECK(s.computers().state_version() == sim::ai::kStateWithIndustrialist);
    // Beside another computer's raid too (each newer version is checked before the older ones).
    {
        sim::ComputerPlayers mixed(s);
        REQUIRE(load_edited(mixed, sim::ai::kStateWithIndustrialist, [](sim::ai::AiPlayer& p) {
            if (p.player == kFirst) {
                p.strategy.raid = true;
                p.strategy.raid_until_ms = 1;
            }
        }));
        CHECK(mixed.state_version() == sim::ai::kStateWithIndustrialist);
    }
    // Through a whole game's save: still an industrialist, and the game plays on with it.
    const auto bytes = sim::write_game(a.world, a.buildings, &s, sim::SaveOptions{false});
    REQUIRE(bytes.ok());
    auto loaded = sim::read_game(*bytes, a.buildings, nullptr, &a.figures);
    REQUIRE(loaded.ok());
    sim::World world = std::move(loaded).value();
    sim::Simulation back(world, a.buildings, a.figures);
    CHECK(!back.state_damaged());
    run(back, 60'000);
    CHECK(back.computers().state_version() == sim::ai::kStateWithPlots);  // its first market brought its plan
    CHECK(std::ranges::any_of(back.computers().view(),
                              [](const auto& v) { return v.player == kSecond && v.character == 5; }));
    // An industrialist in an older version, or a character above it in any, is damage.
    const auto with = [&](std::uint8_t character, std::uint32_t version) {
        sim::ComputerPlayers computers(s);
        return load_edited(computers, version, [&](sim::ai::AiPlayer& p) {
            if (p.player == kSecond) {
                p.strategy.character = character;
            }
        });
    };
    CHECK(with(5, sim::ai::kStateWithIndustrialist));
    CHECK(!with(5, sim::ai::kStateWithFleetDefense));
    CHECK(!with(5, sim::ai::kStateWithAsksMade));
    CHECK(!with(5, 21));
    CHECK(with(4, 25));
    CHECK(!with(6, sim::ai::kStateWithIndustrialist));
    // A settler again: the version and the bytes from before the industrialist.
    REQUIRE(s.computers().set_character(kSecond, 3));
    CHECK(s.computers().state_version() == before);
    CHECK(saved(s.computers()) == settler);
}

TEST_CASE("ai arena: asks made, fleet defense, an industrialist and its outpost each keep their state version") {
    CHECK(sim::ai::kStateWithCrossing == 27);
    CHECK(sim::ai::kStateWithAsksMade == 26);
    CHECK(sim::ai::kStateWithFleetDefense == 28);
    CHECK(sim::ai::kStateWithIndustrialist == 29);
    CHECK(sim::ai::kStateWithTimber == 30);
    CHECK(sim::ai::kStateWithGrievances == 31);
    CHECK(sim::ai::kStateWithRefreshRound == 32);
    CHECK(sim::ai::kStateWithPlots == 33);
    CHECK(sim::ai::kMissionTakeover == 15);
    CHECK(sim::ai::kMissionDefend == 16);
    Arena a;
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 60'000);
    REQUIRE(s.computers().set_character(kSecond, 3));
    sim::ai::State state;
    {
        const std::vector<std::uint8_t> now = saved(s.computers());
        annokit::core::ByteReader in(now);
        sim::StateIn reader(in);
        sim::ai::Loader loader(reader, s.computers().state_version());
        loader(state);
        REQUIRE(reader.ok());
        REQUIRE(state.players.size() == 2);
    }
    const auto written = [&](std::uint32_t version) {
        annokit::core::ByteWriter out;
        sim::ai::Saver saver(out, version);
        saver(state);
        return out.take();
    };
    // Each kind of state on top of the ones before: its own version, and all of them come back.
    const auto keeps = [&](std::uint32_t version) {
        const std::vector<std::uint8_t> bytes = written(version);
        annokit::core::ByteReader in(bytes);
        sim::ComputerPlayers computers(s);
        REQUIRE(computers.load(in, static_cast<std::uint16_t>(version)).ok());
        CHECK(computers.state_version() == version);
        const std::vector<std::uint8_t> again = saved(computers);
        CHECK(again == bytes);
        annokit::core::ByteReader back(again);
        sim::StateIn reader(back);
        sim::ai::State loaded;
        sim::ai::Loader loader(reader, version);
        loader(loaded);
        REQUIRE(reader.ok());
        CHECK(loaded.players[0].strategy.asks_made == state.players[0].strategy.asks_made);
        CHECK(loaded.players[1].strategy.grievances == state.players[1].strategy.grievances);
        CHECK((state.players[1].plans.empty() ||
               loaded.players[1].plans.back().crossing == state.players[1].plans.back().crossing));
        CHECK((state.players[1].plans.empty() ||
               loaded.players[1].plans.back().plots == state.players[1].plans.back().plots));
    };
    // The ally the second, the enemy the first.
    state.players[0].strategy.asks_made.emplace_back(kSecond * sim::ai::kHelpKey + kFirst, 60'000);
    keeps(sim::ai::kStateWithAsksMade);
    sim::ai::ShipNote& n = state.players[0].ships.emplace_back();
    n.id = 7;
    n.mission = sim::ai::kMissionTakeover;
    keeps(sim::ai::kStateWithAsksMade);  // a takeover needs no version of its own
    n.mission = sim::ai::kMissionDefend;
    keeps(sim::ai::kStateWithFleetDefense);
    state.players[1].strategy.character = sim::ai::character::kIndustrialist;
    keeps(sim::ai::kStateWithIndustrialist);
    sim::ai::CityPlan outpost;
    outpost.stage = sim::ai::stage::kTimber;
    state.players[1].plans.push_back(outpost);
    keeps(sim::ai::kStateWithTimber);
    state.players[1].strategy.grievances = {kFirst};
    keeps(sim::ai::kStateWithGrievances);
    state.players[1].plans.back().refreshed = true;
    keeps(sim::ai::kStateWithRefreshRound);
    state.players[1].plans.back().refreshed = false;
    {
        // The industrialist's town plan: written while there is one, refused off the island, and
        // forgotten with the character.
        auto& plots = state.players[1].plans.back().plots;
        plots = {{4, 5, true, true}, {11, 14, false, false}};
        keeps(sim::ai::kStateWithPlots);
        state.players[1].plans.back().crossing = true;
        keeps(sim::ai::kStateWithPlots);
        state.players[1].plans.back().crossing = false;
        const std::vector<std::uint8_t> now = written(sim::ai::kStateWithPlots);
        annokit::core::ByteReader in(now);
        sim::ComputerPlayers changed(s);
        REQUIRE(changed.load(in, sim::ai::kStateWithPlots).ok());
        REQUIRE(changed.set_character(state.players[1].player, sim::ai::character::kSettler));
        CHECK(changed.state_version() < sim::ai::kStateWithPlots);
        plots[1].x = 60'000;
        const std::vector<std::uint8_t> bad = written(sim::ai::kStateWithPlots);
        annokit::core::ByteReader bad_in(bad);
        CHECK(!changed.load(bad_in, sim::ai::kStateWithPlots).ok());
        plots.clear();
    }
    {
        // Written for version 30, the state loads without them.
        const std::vector<std::uint8_t> bytes = written(sim::ai::kStateWithTimber);
        annokit::core::ByteReader in(bytes);
        sim::ComputerPlayers older(s);
        REQUIRE(older.load(in, sim::ai::kStateWithTimber).ok());
        CHECK(older.state_version() == sim::ai::kStateWithTimber);
        // A grievance against itself or nobody is damage.
        for (const sim::PlayerId wrong : {kSecond, sim::PlayerId{200}}) {
            sim::ai::State good = state;
            state.players[1].strategy.grievances = {wrong};
            const std::vector<std::uint8_t> bad = written(sim::ai::kStateWithGrievances);
            annokit::core::ByteReader bad_in(bad);
            sim::ComputerPlayers computers(s);
            CHECK(!computers.load(bad_in, sim::ai::kStateWithGrievances).ok());
            state = std::move(good);
        }
        // Another character forgets them.
        const std::vector<std::uint8_t> now = written(sim::ai::kStateWithGrievances);
        annokit::core::ByteReader now_in(now);
        sim::ComputerPlayers changed(s);
        REQUIRE(changed.load(now_in, sim::ai::kStateWithGrievances).ok());
        REQUIRE(changed.set_character(state.players[1].player, sim::ai::character::kIndustrialist));
        CHECK(changed.state_version() == sim::ai::kStateWithGrievances);
        REQUIRE(changed.set_character(state.players[1].player, sim::ai::character::kSettler));
        CHECK(changed.state_version() < sim::ai::kStateWithGrievances);
    }
}

TEST_CASE("ai arena: a computer made an aggressor (o1602-tool aggressor) stays one through a save") {
    Arena a;
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 60'000);
    CHECK(!s.computers().set_character(kFirst, 0));  // none is no character
    CHECK(!s.computers().set_character(kFirst, 6));  // the industrialist (5) is the last
    CHECK(!s.computers().set_character(7, 4));       // no computer
    REQUIRE(s.computers().set_character(kSecond, 4));
    // Written in a version the versions before the aggressor skip (their computers start anew).
    CHECK(s.computers().state_version() == 21);
    const auto bytes = sim::write_game(a.world, a.buildings, &s, sim::SaveOptions{false});
    REQUIRE(bytes.ok());
    auto loaded = sim::read_game(*bytes, a.buildings, nullptr, &a.figures);
    REQUIRE(loaded.ok());
    sim::World world = std::move(loaded).value();
    sim::Simulation back(world, a.buildings, a.figures);
    CHECK(!back.state_damaged());
    const auto character = [&](sim::PlayerId player) {
        for (const auto& v : back.computers().view()) {
            if (v.player == player) {
                return v.character;
            }
        }
        return std::uint8_t{0xFF};
    };
    CHECK(character(kFirst) != 4);
    CHECK(character(kSecond) == 4);
    run(back, 60'000);
    CHECK(character(kSecond) == 4);
    // The original's computers have no character.
    Arena c;
    sim::Rules classic;
    classic.bugs.classic_ai = true;
    sim::Simulation sc(c.world, c.buildings, c.figures, classic);
    run(sc, 60'000);
    CHECK(!sc.computers().set_character(kSecond, 4));
    // A scripted faction's seat is its scripts', not the computers': no state is made for it.
    Arena f;
    std::vector<sim::Faction> factions = sim::base_factions();
    sim::Faction scripted = factions[sim::faction::kSettlers];
    scripted.scripted = true;
    factions.push_back(scripted);
    f.world.set_factions(factions);
    f.world.player(kSecond)->faction = static_cast<sim::FactionId>(factions.size() - 1);
    sim::Simulation sf(f.world, f.buildings, f.figures);
    CHECK(!sf.computers().set_character(kSecond, 4));
    CHECK(sf.computers().set_character(kFirst, 4));
    CHECK(std::ranges::none_of(sf.computers().view(), [](const auto& v) { return v.player == kSecond; }));
}

TEST_CASE("ai arena: character settings leave classic unchanged and turn on in new improved games") {
    // A classic game started from the improved defaults (the setting on) keeps the bytes and the
    // hash of one from before the setting (legacy golden).
    std::uint64_t hashes[2] = {};
    for (const bool aggressors : {false, true}) {
        Arena a;
        sim::Rules rules;
        rules.bugs.classic_ai = true;
        rules.aggressors = aggressors;
        rules.industrialists = aggressors;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        run(s, 60'000);
        hashes[aggressors ? 1 : 0] = s.state_hash();
    }
    CHECK(hashes[0] == hashes[1]);
    test::check_golden("classic arena after a minute", hashes[1], 0x4403c4f195955fcbULL);
    // A new game of improved computers deals the aggressor, also from the original's preset with
    // improved computers chosen; the original's computers never.
    sim::Rules preset = sim::Rules::original();
    preset.bugs.classic_ai = false;
    CHECK(preset.started().aggressors);
    CHECK(preset.started().industrialists);
    CHECK(!sim::Rules::original().started().aggressors);
    CHECK(!sim::Rules::original().started().industrialists);
    sim::Rules classic;
    classic.bugs.classic_ai = true;
    CHECK(!classic.started().aggressors);
    CHECK(!classic.started().industrialists);
}

TEST_CASE("ai arena: the computers' state of version 21 (944a9cb1) loads and saves the same bytes") {
    // Written by the aggressor's first version, before the appeasements that wait (version 22).
    const auto bytes = annokit::core::read_file(std::filesystem::path(O1602_TEST_SAVES) / "aist-v21.bin");
    REQUIRE(bytes.ok());
    Arena a;
    sim::Simulation s(a.world, a.buildings, a.figures);
    sim::ComputerPlayers computers(s);
    annokit::core::ByteReader in(*bytes);
    REQUIRE(computers.load(in, 21).ok());
    CHECK(computers.state_version() == 21);
    CHECK(saved(computers) == *bytes);
    CHECK(std::ranges::any_of(computers.view(), [](const auto& v) { return v.player == kSecond && v.character == 4; }));
}

TEST_CASE("ai arena: an aggressor's waiting appeasements go through a save, and are forgotten with the character") {
    Arena a;
    sim::Simulation s(a.world, a.buildings, a.figures);
    run(s, 60'000);
    REQUIRE(s.computers().set_character(kSecond, 4));
    // The state, with the first computer's appeasement waiting, read back into the game.
    const auto state_of = [&] {
        const std::vector<std::uint8_t> now = saved(s.computers());  // at state_version()
        annokit::core::ByteReader in(now);
        sim::StateIn reader(in);
        sim::ai::State state;
        sim::ai::Loader loader(reader, s.computers().state_version());
        loader(state);
        REQUIRE(reader.ok());
        return state;
    };
    sim::ai::State state = state_of();
    for (sim::ai::AiPlayer& p : state.players) {
        if (p.player == kSecond) {
            p.strategy.appeased = {kFirst};
        }
    }
    annokit::core::ByteWriter out;
    sim::ai::Saver saver(out, sim::ComputerPlayers::max_state_version());
    saver(state);
    const std::vector<std::uint8_t> bytes = out.take();
    annokit::core::ByteReader in(bytes);
    REQUIRE(s.computers().load(in, sim::ComputerPlayers::max_state_version()).ok());
    const auto appeased = [&] {
        for (const sim::ai::AiPlayer& p : state_of().players) {
            if (p.player == kSecond) {
                return p.strategy.appeased;
            }
        }
        return std::vector<sim::PlayerId>{};
    };
    CHECK(s.computers().state_version() == 22);
    CHECK(appeased() == std::vector<sim::PlayerId>{kFirst});
    // A trader now: the appeasement is gone, from the game and from its save.
    REQUIRE(s.computers().set_character(kSecond, 1));
    CHECK(s.computers().state_version() < 21);
    CHECK(appeased().empty());
    REQUIRE(s.computers().set_character(kSecond, 4));
    CHECK(s.computers().state_version() == 21);  // an aggressor again, with none waiting
    // A person's seat keeps its computer state for a later takeover, but takes no character.
    a.world.player(kFirst)->role = sim::PlayerRole::Human;
    CHECK(!s.computers().set_character(kFirst, 4));
}

TEST_CASE("ai arena: a computer without ships or yard buys the cheapest ship on offer") {
    // The original's way out for a computer that lost its only ship and cannot plan a yard yet (no
    // weaving hut): the cheapest ship another player offers, while its money covers the price; at
    // war or not, and with the original's rules too.
    Arena a;
    a.world.player(kSecond)->role = sim::PlayerRole::Human;  // keeps its offers as they are
    sim::Simulation s(a.world, a.buildings, a.figures, sim::Rules::original());
    for (int minute = 0; minute < 10 && a.cities_of(kFirst) == 0; ++minute) {
        run(s, 60'000);
    }
    REQUIRE(a.cities_of(kFirst) == 1);
    a.world.erase_ships([](const sim::Ship& ship) { return ship.owner == kFirst; });
    a.add_ship(kSecond, 140, 50);
    a.add_ship(kSecond, 140, 60);
    sim::Ship& dear = a.world.ships()[a.world.ships().size() - 2];
    sim::Ship& cheap = a.world.ships().back();
    dear.for_sale = true;
    dear.sale_factor = 128;
    cheap.for_sale = true;
    cheap.sale_factor = 64;
    const std::uint32_t dear_id = dear.id;
    const std::uint32_t cheap_id = cheap.id;
    a.world.diplomacy().relation(kFirst, kSecond).peace = sim::Treaty::None;
    a.world.diplomacy().relation(kSecond, kFirst).peace = sim::Treaty::None;
    const std::int32_t money = a.world.player(kSecond)->money;
    bool bought = false;
    for (int minute = 0; minute < 15 && !bought; ++minute) {
        run(s, 60'000);
        bought = a.world.ship(cheap_id)->owner == kFirst;
    }
    CHECK(bought);
    CHECK(a.world.ship(dear_id)->owner == kSecond);
    CHECK(a.world.player(kSecond)->money == money + 500);
}

TEST_CASE("ai arena: damaged warships wait for the yard where they are, not by sailing home and out again") {
    // While the yard repairs one ship, a patrol below half its health goes off duty. Sent home, it
    // got the next patrol at once and was sent home again, so that in a long war the damaged ships
    // crowded the home Kontor. Now it stops where it is and no damaged ship gets a patrol.
    Arena a(true);
    sim::Simulation s(a.world, a.buildings, a.figures);
    for (int minute = 0; minute < 10 && a.cities_of(kFirst) == 0; ++minute) {
        run(s, 60'000);
    }
    REQUIRE(a.cities_of(kFirst) == 1);
    run(s, 60'000);
    std::uint16_t island = 0;
    std::uint8_t index = 0;
    for (const sim::City& c : a.world.cities()) {
        if (c.owner == kFirst) {
            island = c.island;
            index = c.index;
        }
    }
    bool weaving = false;
    for (std::int32_t y = 0; y < 50 && !weaving; ++y) {
        for (std::int32_t x = 0; x < 50 && !weaving; ++x) {
            sim::BuildOrder order;
            order.player = kFirst;
            order.island = island;
            order.items.push_back(sim::BuildItem{kWebstube, x, y, 0, 0});
            const sim::BuildPlan plan = sim::plan_build(a.world, a.buildings, order);
            if (plan.city == index && plan.items.front().ok()) {
                weaving = sim::execute_build(a.world, a.buildings, order, {}, nullptr).items.front().ok();
            }
        }
    }
    REQUIRE(weaving);
    a.world.erase_ships([](const sim::Ship& ship) { return ship.owner == kFirst; });
    bool yard = false;
    for (int minute = 0; minute < 15 && !yard; ++minute) {
        run(s, 60'000);
        yard = std::any_of(a.world.cost_buildings().begin(), a.world.cost_buildings().end(),
                           [&](const sim::CostBuilding& b) {
                               return b.kind == sim::CostBuilding::Kind::Shipyard && b.island == island;
                           });
    }
    REQUIRE(yard);
    // Ships of its own, armed, far out at sea: one undamaged, four at 40 % health.
    a.world.erase_ships([](const sim::Ship& ship) { return ship.owner == kFirst; });
    const std::uint32_t max_health = a.figures.get(kShipFigure)->ship.max_health;
    std::vector<std::uint32_t> damaged;
    for (std::uint32_t k = 0; k < 5; ++k) {
        sim::Ship ship = sim::make_ship("Ship", 120 + 4 * k, 70, kShipFigure, kFirst, 2);
        ship.cargo.resize(4);
        ship.cannons = 4;
        ship.health = k == 0 ? max_health : max_health * 2 / 5;
        a.world.add_ship(ship);
        if (k != 0) {
            damaged.push_back(a.world.ships().back().id);
        }
    }
    // Ten minutes: the yard calls the damaged ships one after another; none patrols, and none
    // sails to the home Kontor.
    const sim::Target home = sim::Target::city_of(island, index);
    std::set<std::uint32_t> patrolled;
    std::set<std::uint32_t> sent_home;
    // The city keeps wood in store, so that the yard, which also fetches it for the ship it builds,
    // never runs out of material for the repairs.
    sim::City* city = a.world.city(island, index);
    REQUIRE(city != nullptr);
    for (int k = 0; k < 60; ++k) {
        city->ensure_ware(assets::ware::kWood);
        city->goods[assets::ware::kWood] = city->capacity;
        run(s, 10'000);
        for (const std::uint32_t id : damaged) {
            const sim::Ship* ship = a.world.ship(id);
            REQUIRE(ship != nullptr);
            if (ship->health * 2 >= max_health) {
                continue;  // repaired far enough to take part again
            }
            if (ship->route.active) {
                patrolled.insert(id);
            }
            if (ship->order == home) {
                sent_home.insert(id);
            }
        }
    }
    CHECK(patrolled.empty());
    CHECK(sent_home.empty());
    // A yard that stood without material repairs again once the city's store holds it: without a ship
    // to build it fetches none itself, and the ships lay damaged beside it to the end.
    for (const std::uint32_t id : damaged) {
        a.world.ship(id)->health = max_health / 5;
        a.world.ship(id)->repairing = false;
    }
    bool repairs = false;
    for (int k = 0; k < 120 && !repairs; ++k) {
        for (sim::CostBuilding& b : a.world.cost_buildings()) {
            if (b.kind == sim::CostBuilding::Kind::Shipyard && b.island == island) {
                b.repair_ship = 0;
                b.order = sim::CostBuilding::kNoOrder;
                b.wood = 0;
                b.cloth = 0;
                b.idle_cycles = 20;
            }
        }
        run(s, 1'000);
        repairs = std::ranges::any_of(a.world.cost_buildings(), [&](const sim::CostBuilding& b) {
            return b.kind == sim::CostBuilding::Kind::Shipyard && b.island == island && b.repair_ship != 0;
        });
    }
    CHECK(repairs);
    // One off its patrol comes too, but not under the white flag with a pirate near: it takes no order
    // then, and its patrol was forgotten all the same, so that it sailed on for good.
    sim::Ship& patrol = *a.world.ship(damaged.front());
    for (sim::Ship& ship : a.world.ships()) {
        if (ship.owner == kFirst) {
            ship.health = ship.id == patrol.id ? max_health * 2 / 5 : max_health;
            ship.repairing = false;
        }
    }
    std::vector<sim::Player> players = a.world.players();
    const auto pirates = static_cast<sim::PlayerId>(players.size());
    players.emplace_back();
    sim::make_neutral(players.back(), sim::faction::kPirates);
    a.world.set_players(players);
    const std::uint32_t called = patrol.id;
    a.world.add_ship(
        sim::make_ship("Ship", a.world.ship(called)->x + 5U, a.world.ship(called)->y, kShipFigure, pirates, 2));
    for (const bool flag : {true, false}) {
        sim::Ship& ship = *a.world.ship(called);
        ship.held = flag;
        ship.route.active = true;
        sim::ai::State state;
        sim::ai::Engine engine(s, state);
        sim::ai::AiPlayer p;
        p.player = kFirst;
        p.home_valid = true;
        p.home_island = island;
        p.home_city = index;
        p.cities = 1;
        for (sim::CostBuilding& b : a.world.cost_buildings()) {
            if (b.kind == sim::CostBuilding::Kind::Shipyard && b.island == island) {
                b.repair_ship = 0;
                p.yard_valid = true;
                p.yard_island = b.island;
                p.yard_x = b.x;
                p.yard_y = b.y;
            }
        }
        sim::ai::ShipNote n;
        n.id = called;
        n.patrol = true;
        p.ships.push_back(n);
        engine.logistics_for(p);
        const auto after = std::ranges::find(p.ships, called, &sim::ai::ShipNote::id);
        REQUIRE(after != p.ships.end());
        CHECK(after->patrol == flag);
        for (const bool stop : {true, false}) {  // a worn patrol stops or goes home
            after->patrol = true;
            ship.held = flag;
            if (stop) {
                engine.stop_ship_for(p, ship);
            } else {
                engine.send_to_city_for(p, ship, *a.world.city(island, index));
            }
            CHECK(after->patrol == flag);
        }
    }
}

TEST_CASE("ai arena: an improved computer passes over a yard site its carriers reach no store from") {
    // With carriers that walk 10 tiles, the best site has the Kontor in reach. With 2 tiles it has
    // not: the computer takes the next site that has, and the yard gets its wood.
    const std::uint8_t speed = make_figures().get(80)->speed_type;
    Arena wide(true, true, 0, 10);
    sim::Simulation ws(wide.world, wide.buildings, wide.figures);
    const auto best = wanted_yard(wide, ws, 20);
    REQUIRE(best.has_value());
    Arena narrow(true, true, 0, 2);
    sim::Simulation ns(narrow.world, narrow.buildings, narrow.figures);
    const auto yard = wanted_yard(narrow, ns, 20);
    REQUIRE(yard.has_value());
    CHECK(yard->origin != best->origin);
    sim::PathFinder finder;
    CHECK(sim::yard_reaches_store(finder, narrow.world, narrow.buildings, 0, *yard, speed));
    sim::BuildingAt passed = *best;
    passed.type = yard->type;
    passed.city = yard->city;
    CHECK(!sim::yard_reaches_store(finder, narrow.world, narrow.buildings, 0, passed, speed));
    // Its order gets the wood of the city's store.
    sim::City* city = nullptr;
    for (const sim::City& c : narrow.world.cities()) {
        if (c.owner == kFirst) {
            city = narrow.world.city(c.island, c.index);
        }
    }
    REQUIRE(city != nullptr);
    bool supplied = false;
    for (int second = 0; second < 600 && !supplied; ++second) {
        city->ensure_ware(assets::ware::kWood);
        city->goods[assets::ware::kWood] = city->capacity;
        run(ns, 1'000);
        for (const sim::CostBuilding& b : narrow.world.cost_buildings()) {
            supplied = supplied || (b.kind == sim::CostBuilding::Kind::Shipyard &&
                                    b.order != sim::CostBuilding::kNoOrder && b.wood != 0);
        }
    }
    CHECK(supplied);
}

TEST_CASE("ai arena: without a yard site in its carriers' reach of a store an improved computer builds none") {
    // Carriers that walk no tile reach nothing. The original's computer builds the yard anyway, which
    // never gets its material.
    const std::uint8_t speed = make_figures().get(80)->speed_type;
    for (const bool classic : {false, true}) {
        Arena a(true, true, 0, 0);
        sim::Rules rules;
        rules.bugs.classic_ai = classic;
        sim::Simulation s(a.world, a.buildings, a.figures, rules);
        const auto yard = wanted_yard(a, s, 20);
        CHECK(yard.has_value() == classic);
        if (yard) {
            sim::PathFinder finder;
            CHECK(!sim::yard_reaches_store(finder, a.world, a.buildings, 0, *yard, speed));
        }
    }
}
