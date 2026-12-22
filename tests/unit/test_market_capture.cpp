// SPDX-License-Identifier: GPL-3.0-or-later
// Taking a market, as in the original: when a city of a human or computer player loses its last
// standing market, Kontor or tower, its land within the circles of another standing city goes
// to that city with what stands on it; a market can then be built over the destroyed one there.
#include <string>
#include <vector>

#include "../test_framework.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod_parser.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/sim/world.hpp"

using namespace o1602;

namespace {

constexpr std::uint32_t kGround = 20101;
constexpr std::uint32_t kHouse = 20103;
constexpr std::uint32_t kTower = 20105;
constexpr std::uint32_t kKontor = 20108;
constexpr std::uint32_t kMarket = 20120;
constexpr std::uint32_t kKontorDestroyed = 22121;  // ruin slot 8
constexpr std::uint32_t kMarketDestroyed = 20823;  // ruin slot 14

assets::BuildingTable make_buildings() {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const std::string text =
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n"  // open ground
        "  @Nummer: 1\n  Id: 20103\n  Kind: 14\n  Gfx: 2\n  Size: 2, 2\n  Maxenergy: 20\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n  EndObj\n"  // a house
        "  @Nummer: 2\n  Id: 20108\n  Kind: 35\n  Gfx: 30\n  Size: 2, 2\n  Maxenergy: 20\n"
        "  KreuzBase: 6\n  Ausbauflg: 1\n  Ruinenr: 8\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Radius: 8\n  EndObj\n"  // Kontor
        "  @Nummer: 3\n  Id: 20120\n  Kind: 14\n  Gfx: 40\n  Size: 2, 2\n  Maxenergy: 115\n"
        "  KreuzBase: 7\n  Ausbauflg: 1\n  Ruinenr: 14\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 8\n  EndObj\n"  // market
        "  @Nummer: 4\n  Id: 20823\n  Kind: 14\n  Gfx: 50\n  Size: 2, 2\n  Destroyflg: 1\n"
        "  KreuzBase: 7\n  Ausbauflg: 1\n  Ruinenr: 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 7\n    Radius: 8\n  EndObj\n"  // destroyed market
        "  @Nummer: 5\n  Id: 22121\n  Kind: 35\n  Gfx: 60\n  Size: 2, 2\n  Destroyflg: 1\n"
        "  KreuzBase: 6\n  Ausbauflg: 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Radius: 8\n  EndObj\n"  // destroyed Kontor
        "  @Nummer: 6\n  Id: 20105\n  Kind: 6\n  Gfx: 70\n  Size: 1, 1\n  Maxenergy: 55\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 16\n  EndObj\n"                  // tower
        "  @Nummer: 7\n  Id: 22611\n  Kind: 12\n  Gfx: 80\n  Size: 1, 1\n"  // rubble of a brick house
        "EndObj\n";
    const auto doc = assets::cod::parse(text, types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// An island of 40 x 20: player 0's city 0 in the west (its Kontor at 2, 5, a market at 12, 5,
/// land up to x = 13), player 1's city 1 in the east (its Kontor at 34, 5) with a destroyed market
/// at 20, 5 and a house at 18, 9 within the circle of player 0's market.
struct Island {
    assets::BuildingTable buildings = make_buildings();
    sim::World world{80, 60};

    Island() {
        std::vector<sim::Player> players(2);
        players[0].role = sim::PlayerRole::Human;
        players[0].money = 10000;
        players[1].role = sim::PlayerRole::Computer;
        world.set_players(players);
        sim::IslandMap map(40, 20);
        for (std::int32_t y = 0; y < 20; ++y) {
            for (std::int32_t x = 0; x < 40; ++x) {
                REQUIRE(map.place(*buildings.by_id(kGround), x, y, 0, 0).ok());
            }
        }
        REQUIRE(world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 10, 10}).ok());
        for (const sim::PlayerId owner : {sim::PlayerId{0}, sim::PlayerId{1}}) {
            sim::City c;
            c.island = 0;
            c.index = static_cast<std::uint8_t>(owner);
            c.owner = owner;
            c.warehouse_x = static_cast<std::uint16_t>(owner == 0 ? 2 : 34);
            c.warehouse_y = 5;
            world.add_city(c);
        }
        sim::IslandMap& m = world.island(0).map;
        REQUIRE(m.place(*buildings.by_id(kKontor), 2, 5, 0, 0, 0, 0).ok());
        REQUIRE(m.place(*buildings.by_id(kMarket), 12, 5, 0, 0, 0, 0).ok());
        REQUIRE(m.place(*buildings.by_id(kKontor), 34, 5, 0, 0, 1, 1).ok());
        REQUIRE(m.place(*buildings.by_id(kMarketDestroyed), 20, 5, 0, 0, 1, 1).ok());
        REQUIRE(m.place(*buildings.by_id(kHouse), 18, 9, 0, 0, 1, 1).ok());
        for (std::uint32_t y = 0; y < 20; ++y) {
            for (std::uint32_t x = 0; x < 40; ++x) {
                if (x <= 13) {
                    m.set_city(x, y, 0, 0);
                } else {
                    m.set_city(x, y, 1, 1);
                }
            }
        }
    }

    [[nodiscard]] const sim::IslandMap& map() const { return world.islands()[0].map; }

    [[nodiscard]] std::uint32_t id_at(std::uint32_t x, std::uint32_t y) const {
        return buildings.by_sprite(map().top(x, y).sprite)->id;
    }

    [[nodiscard]] sim::BuildOrder market_order(std::int32_t x = 21, std::int32_t y = 6) const {
        sim::BuildOrder order;
        order.player = 0;
        order.island = 0;
        order.items = {sim::BuildItem{kMarket, x, y, 0, 0}};
        return order;
    }
};

}  // namespace

TEST_CASE("market capture: no market over the destroyed market of a city that still stands") {
    Island f;
    const sim::BuildPlan plan = sim::plan_build(f.world, f.buildings, f.market_order());
    CHECK(plan.placed == 0);
    CHECK(plan.items[0].refusal == sim::BuildRefusal::ForeignCity);
    // Nothing changes hands while the city has its Kontor.
    CHECK(f.map().top(20, 5).city == 1);
    CHECK(f.map().top(18, 9).city == 1);
}

TEST_CASE("market capture: a city that loses its last Kontor gives the land in another city's circle") {
    Island f;
    REQUIRE(sim::destroy_building(f.world, f.buildings, 0, {34, 5}, nullptr));
    const sim::IslandMap& m = f.map();
    CHECK(f.id_at(34, 5) == kKontorDestroyed);
    // The land within the circle of player 0's market goes to its city, with what stands on it.
    CHECK(m.top(20, 5).city == 0);
    CHECK(m.top(20, 5).owner == 0);
    CHECK(f.id_at(20, 5) == kMarketDestroyed);
    CHECK(m.top(18, 9).city == 0);
    CHECK(m.top(18, 9).owner == 0);
    CHECK(f.id_at(18, 9) == kHouse);
    // The rest, with the destroyed Kontor, stays with the city, which goes on.
    CHECK(m.top(30, 5).city == 1);
    CHECK(m.top(30, 5).owner == 1);
    CHECK(m.top(34, 5).city == 1);
    REQUIRE(f.world.city(0, 1) != nullptr);
    CHECK(f.world.city(0, 1)->owner == 1);

    // Now the destroyed market stands on player 0's land: a market replaces it.
    const sim::BuildPlan plan = sim::execute_build(f.world, f.buildings, f.market_order(20, 5), {}, nullptr);
    REQUIRE(plan.placed == 1);
    CHECK(plan.city == 0);
    CHECK(plan.items[0].x == 20);
    CHECK(plan.items[0].y == 5);
    CHECK(f.id_at(20, 5) == kMarket);
    CHECK(m.top(20, 5).city == 0);
}

TEST_CASE("market capture: a tower keeps the city's land") {
    Island f;
    sim::IslandMap& m = f.world.island(0).map;
    REQUIRE(m.place(*f.buildings.by_id(kTower), 28, 15, 0, 0, 1, 1).ok());
    REQUIRE(sim::destroy_building(f.world, f.buildings, 0, {34, 5}, nullptr));
    CHECK(m.top(20, 5).city == 1);
    CHECK(m.top(18, 9).city == 1);
    const sim::BuildPlan plan = sim::plan_build(f.world, f.buildings, f.market_order());
    CHECK(plan.placed == 0);
}

TEST_CASE("market capture: an already defenceless city keeps its land until something falls") {
    // As in the original, a city found defenceless (a loaded game) gives nothing by itself.
    Island f;
    sim::IslandMap& m = f.world.island(0).map;
    REQUIRE(m.place(*f.buildings.by_id(kKontorDestroyed), 34, 5, 0, 0, 1, 1).ok());
    CHECK(sim::city_defenceless(f.world, f.buildings, 0, 1));
    CHECK(m.top(20, 5).city == 1);
    CHECK(sim::plan_build(f.world, f.buildings, f.market_order()).placed == 0);
}

TEST_CASE("market capture: a destroyed market collapses after a while, its land with it; a destroyed Kontor stays") {
    Island f;
    sim::IslandMap& m = f.world.island(0).map;
    REQUIRE(m.place(*f.buildings.by_id(kKontorDestroyed), 34, 5, 0, 0, 1, 1).ok());
    REQUIRE(m.place(*f.buildings.by_id(kHouse), 24, 9, 0, 0, 1, 1).ok());
    CHECK(m.top(24, 5).city == 1);
    // Each epoch it falls with a chance; a few hundred of them bring it down.
    std::size_t epochs = 0;
    while (f.id_at(20, 5) == kMarketDestroyed && epochs < 400) {
        (void)sim::collapse_market_ruins(f.world, f.buildings, nullptr);
        ++epochs;
    }
    CHECK(epochs > 0);
    REQUIRE(epochs < 400);
    // Rubble on each of its tiles.
    for (const auto& [x, y] : {std::pair{20U, 5U}, std::pair{21U, 5U}, std::pair{20U, 6U}, std::pair{21U, 6U}}) {
        CHECK(f.id_at(x, y) == 22611);
    }
    // The land only it held is lost, the house on it falls; the destroyed Kontor keeps its circle.
    CHECK(m.top(24, 5).city == sim::MapCell::kNoCity);
    CHECK(f.id_at(24, 9) != kHouse);
    CHECK(f.id_at(34, 5) == kKontorDestroyed);
    CHECK(m.top(34, 5).city == 1);
    CHECK(m.top(30, 5).city == 1);
    // Nothing more falls.
    for (int i = 0; i < 200; ++i) {
        CHECK(sim::collapse_market_ruins(f.world, f.buildings, nullptr) == 0);
    }
    CHECK(f.id_at(34, 5) == kKontorDestroyed);
}

namespace {

/// The scan of collapse_market_ruins as it was before it skipped blocks of tiles: every tile asks
/// by_sprite(). The faster scan must find the same ruins and draw the same numbers.
std::size_t collapse_market_ruins_reference(sim::World& world, const assets::BuildingTable& buildings) {
    std::size_t collapsed = 0;
    for (std::size_t i = 0; i < world.islands().size(); ++i) {
        const auto island = static_cast<std::uint16_t>(i);
        std::vector<sim::TilePos> ruins;
        const sim::IslandMap& map = world.islands()[i].map;
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            for (std::uint32_t x = 0; x < map.width(); ++x) {
                const sim::MapCell& c = map.top(x, y);
                const assets::BuildingType* t = c.empty() ? nullptr : buildings.by_sprite(c.sprite);
                if (t == nullptr || !t->destroyed || t->prod_kind != assets::prod::kMarket ||
                    c.city == sim::MapCell::kNoCity) {
                    continue;
                }
                const sim::SubTile sub = map.sub_tile(buildings, x, y);
                if (sub.origin_x == static_cast<std::int32_t>(x) && sub.origin_y == static_cast<std::int32_t>(y)) {
                    ruins.push_back(sim::TilePos{sub.origin_x, sub.origin_y});
                }
            }
        }
        for (const sim::TilePos& at : ruins) {
            if (world.random(sim::RandomStream::Construction).below(sim::kMarketRuinCollapseOdds) == 0 &&
                sim::destroy_building(world, buildings, island, at, nullptr)) {
                ++collapsed;
            }
        }
    }
    return collapsed;
}

}  // namespace

TEST_CASE("market capture: destroyed markets on two islands collapse as with the full tile scan") {
    Island f;
    sim::IslandMap& m = f.world.island(0).map;
    // A turned one, one without a city (it stays) and a destroyed Kontor among them.
    REQUIRE(m.place(*f.buildings.by_id(kMarketDestroyed), 26, 12, 1, 0, 1, 1).ok());
    REQUIRE(m.place(*f.buildings.by_id(kMarketDestroyed), 16, 15, 0, 0).ok());
    REQUIRE(m.place(*f.buildings.by_id(kKontorDestroyed), 30, 15, 0, 0, 1, 1).ok());
    for (std::uint32_t y = 15; y < 17; ++y) {
        for (std::uint32_t x = 16; x < 18; ++x) {
            m.set_city(x, y, sim::MapCell::kNoCity, sim::kNoPlayer);
        }
    }
    sim::IslandMap second = m;
    REQUIRE(second.place(*f.buildings.by_id(kMarketDestroyed), 4, 14, 2, 0, 0, 0).ok());
    REQUIRE(f.world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(second), 10, 35}).ok());
    for (const sim::PlayerId owner : {sim::PlayerId{0}, sim::PlayerId{1}}) {
        sim::City c;
        c.island = 1;
        c.index = static_cast<std::uint8_t>(owner);
        c.owner = owner;
        c.warehouse_x = static_cast<std::uint16_t>(owner == 0 ? 2 : 34);
        c.warehouse_y = 5;
        f.world.add_city(c);
    }

    sim::World reference = f.world;
    std::vector<std::vector<std::uint64_t>> clean_blocks;  // as the simulation keeps it
    std::size_t total = 0;
    for (int epoch = 0; epoch < 200; ++epoch) {
        if (epoch == 100) {
            // A market destroyed later, in a block found clean before.
            for (sim::World* w : {&f.world, &reference}) {
                REQUIRE(w->island(1).map.place(*f.buildings.by_id(kMarketDestroyed), 24, 1, 3, 0, 1, 1).ok());
            }
        }
        const std::size_t n = sim::collapse_market_ruins(f.world, f.buildings, nullptr, &clean_blocks);
        REQUIRE(n == collapse_market_ruins_reference(reference, f.buildings));
        total += n;
        for (std::size_t i = 0; i < 2; ++i) {
            const sim::IslandMap& a = f.world.islands()[i].map;
            const sim::IslandMap& b = reference.islands()[i].map;
            for (std::uint32_t y = 0; y < a.height(); ++y) {
                for (std::uint32_t x = 0; x < a.width(); ++x) {
                    REQUIRE(a.top(x, y).sprite == b.top(x, y).sprite);
                    REQUIRE(a.top(x, y).city == b.top(x, y).city);
                }
            }
        }
    }
    CHECK(total >= 3);  // ruins on both islands and the later one; the one without a city stays
    CHECK(f.world.random(sim::RandomStream::Construction).below(1U << 30) ==
          reference.random(sim::RandomStream::Construction).below(1U << 30));
}
