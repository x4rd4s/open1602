// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "../test_framework.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/editor/scenario_rules.hpp"
#include "o1602/editor/units.hpp"
#include "o1602/sim/diplomacy.hpp"
#include "o1602/sim/pathfinding.hpp"
#include "o1602/sim/save_game.hpp"
#include "o1602/sim/ships.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/world.hpp"

using namespace o1602;

namespace {

constexpr std::uint8_t kWood = 23;
constexpr std::uint32_t kTon = 32;
constexpr std::uint32_t kGround = 20101;  // Wegspeed 200 % for the cart (Speedtyp 2)
constexpr std::uint32_t kRoad = 20102;
constexpr std::uint32_t kKontor = 20103;
constexpr std::uint32_t kMarket = 20104;
constexpr std::uint32_t kHouse = 20105;
constexpr std::uint32_t kGate = 20106;
constexpr std::uint32_t kTower = 20107;  // WACHTURM, its KANONTURM figure 38

assets::BuildingTable make_buildings() {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n  Wegspeed: 100, 100, 200, 100\n"
        "  @Nummer: 1\n  Id: 20102\n  Kind: 1\n  Gfx: 1\n  Size: 1, 1\n"
        "  @Nummer: 2\n  Id: 20103\n  Kind: 14\n  Gfx: 2\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 8\n  EndObj\n"
        "  @Nummer: 3\n  Id: 20104\n  Kind: 14\n  Gfx: 6\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 7\n  EndObj\n"
        "  @Nummer: 4\n  Id: 20105\n  Kind: 14\n  Gfx: 10\n  Size: 1, 1\n"
        "  @Nummer: 5\n  Id: 20106\n  Kind: 3\n  Gfx: 11\n  Size: 1, 1\n"
        "  @Nummer: 6\n  Id: 20107\n  Kind: 6\n  Gfx: 12\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 16\n    Figurnr: 38\n  EndObj\n"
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
        "  Nummer: 21\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 4\n  Speed: 500\n  Maxenergy: 50\n"
        "  Nummer: 37\n  Gfx: 0\n  Blocknr: 3\n  Rotate: 1\n  Maxware: 3\n  Speed: 300\n  Speedtyp: 2\n"
        "  Maxenergy: 14\n"
        "  Nummer: 38\n  Gfx: 0\n  Blocknr: 1\n  Shotradius: 7.5\n  Worktime: 3.0\n  Shottime: 0.6\n"
        "  Maxenergy: 24\n  Hitpoint: 4.0\n"
        "EndObj\n",
        types);
    auto table = assets::FigureTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// An island of ground, 30 x 12 tiles at world (10, 10): player 0's city 0 in its west half with
/// the Kontor at island (0, 4) and a market at (12, 4), player 1's city 1 in the east half with the
/// Kontor at (27, 4). A road runs along island row 10. A second island of 4 x 4 lies at (50, 10).
/// `height` makes the island taller (rows of ground below), `count` gives more players (humans).
struct Land {
    assets::BuildingTable buildings = make_buildings();
    assets::FigureTable figures = make_figures();
    sim::World world;
    sim::Rules rules = sim::Rules::open1602();

    explicit Land(std::int32_t height = 12, std::size_t count = 3)
        : world(70, static_cast<std::uint32_t>(std::max<std::int32_t>(40, height + 20))) {
        std::vector<sim::Player> players(count);
        players[0].role = sim::PlayerRole::Human;
        players[0].money = 10000;
        players[1].role = sim::PlayerRole::Computer;
        players[1].money = 10000;
        for (std::size_t i = 2; i < count; ++i) {
            players[i].role = sim::PlayerRole::Human;
        }
        world.set_players(players);
        sim::IslandMap map(30, static_cast<std::uint32_t>(height));
        for (std::int32_t y = 0; y < height; ++y) {
            for (std::int32_t x = 0; x < 30; ++x) {
                REQUIRE(map.place(*buildings.by_id(y == 10 ? kRoad : kGround), x, y, 0, 0).ok());
                const auto half = static_cast<std::uint8_t>(x < 20 ? 0 : 1);
                map.set_city(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), half, half);
            }
        }
        REQUIRE(map.place(*buildings.by_id(kKontor), 0, 4, 0, 0, 0, 0).ok());
        REQUIRE(map.place(*buildings.by_id(kMarket), 12, 4, 0, 0, 0, 0).ok());
        REQUIRE(map.place(*buildings.by_id(kKontor), 27, 4, 0, 0, 1, 1).ok());
        REQUIRE(world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 10, 10}).ok());
        sim::IslandMap small(4, 4);
        for (std::int32_t y = 0; y < 4; ++y) {
            for (std::int32_t x = 0; x < 4; ++x) {
                REQUIRE(small.place(*buildings.by_id(kGround), x, y, 0, 0).ok());
            }
        }
        REQUIRE(world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(small), 50, 10}).ok());
        add_city(0, 0, 0, 4, "West");
        add_city(1, 1, 27, 4, "East");
    }

    void add_city(std::uint8_t index, sim::PlayerId owner, std::uint32_t x, std::uint32_t y, const char* name) {
        sim::City city;
        city.island = 0;
        city.index = index;
        city.owner = owner;
        city.name = name;
        city.warehouse_x = x;
        city.warehouse_y = y;
        city.capacity = 60 * kTon;
        city.ensure_ware(24);
        city.trade.resize(25);
        world.add_city(city);
    }

    /// A trade treaty and peace between `a` and `b`.
    void partners(sim::PlayerId a, sim::PlayerId b) {
        for (const auto& [x, y] : {std::pair{a, b}, std::pair{b, a}}) {
            sim::Relation& r = world.diplomacy().relation(x, y);
            r.trade = sim::Treaty::Signed;
            r.peace = sim::Treaty::Signed;
        }
    }

    /// No peace between `a` and `b`: their soldiers and towers attack each other's carts.
    void war(sim::PlayerId a, sim::PlayerId b) {
        world.diplomacy().relation(a, b).peace = sim::Treaty::None;
        world.diplomacy().relation(b, a).peace = sim::Treaty::None;
    }

    /// `seller` sells 50 t of wood at `price`; the computer's East has none. The island is a large
    /// one, where the computer does not mind its neighbours.
    void wood_for_sale(sim::City& seller, std::uint16_t price) {
        seller.goods[kWood] = 50 * kTon;
        seller.trade[kWood].sell = true;
        seller.trade[kWood].sell_price = price;
        world.city(0, 1)->goods[kWood] = 0;
        world.island(0).header.template_number = 1;
        world.island(0).header.template_size = 4;
    }

    /// A soldier of `owner` on island tile (x, y).
    void soldier(sim::PlayerId owner, std::int32_t x, std::int32_t y) {
        sim::Soldier s;
        s.place_cell(2 * (10 + x), 2 * (10 + y));
        s.owner = owner;
        s.island = 0;
        world.add_soldier(s);
    }

    /// City `index` of `owner` on the island's tiles from row `y0` down and column `x0` right, its
    /// Kontor at (x0 + 7, y0 + 4).
    void corner_city(std::uint8_t index, sim::PlayerId owner, std::uint32_t x0, std::uint32_t y0) {
        sim::IslandMap& map = world.island(0).map;
        for (std::uint32_t y = y0; y < map.height(); ++y) {
            for (std::uint32_t x = x0; x < map.width(); ++x) {
                map.set_city(x, y, index, owner);
            }
        }
        REQUIRE(map.place(*buildings.by_id(kKontor), static_cast<std::int32_t>(x0 + 7),
                          static_cast<std::int32_t>(y0 + 4), 0, 0, index, owner)
                    .ok());
        add_city(index, owner, x0 + 7, y0 + 4, "Corner");
    }

    /// A wall of houses across the island at island column 19, with a gate of player 1 in row 6.
    void wall() {
        sim::IslandMap& map = world.island(0).map;
        for (std::int32_t y = 0; y < 12; ++y) {
            REQUIRE(map.place(*buildings.by_id(y == 6 ? kGate : kHouse), 19, y, 0, 0, 1, 1).ok());
        }
    }
};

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

TEST_CASE("carts: a city's owner gets one cart per island at the Kontor, for nothing") {
    Land land;
    sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
    fleet.set_ship_names({"Altair", "Beteigeuze"});
    // Not for a city of another player, not to the Kontor itself, not to the sea or another island.
    CHECK(fleet.request_cart(sim::CartRequest{2, 0, 0, 20, 18}) == 0);
    CHECK(fleet.request_cart(sim::CartRequest{0, 0, 0, 10, 14}) == 0);
    CHECK(fleet.request_cart(sim::CartRequest{0, 0, 0, 5, 5}) == 0);
    CHECK(fleet.request_cart(sim::CartRequest{0, 0, 0, 51, 11}) == 0);
    const std::uint32_t id = fleet.request_cart(sim::CartRequest{0, 0, 0, 20, 18});
    REQUIRE(id != 0);
    const sim::Ship* cart = land.world.ship(id);
    REQUIRE(cart != nullptr);
    CHECK(cart->cart());
    CHECK(cart->x == 11);  // the middle of the 2 x 2 Kontor at (10, 14)
    CHECK(cart->y == 15);
    CHECK(cart->owner == 0);
    CHECK(sim::usable_holds(*cart, land.figures) == 3);
    CHECK(cart->health == 14 * 32);
    CHECK(cart->target == sim::Target::position(20, 18));
    CHECK(land.world.players()[0].money == 10000);
    CHECK(fleet.cart_of(0, 0) == cart);
    // One per island; it is no ship of the fleet, and ships do not sail to it.
    CHECK(fleet.request_cart(sim::CartRequest{0, 0, 0, 22, 18}) == 0);
    CHECK(fleet.fleet_size(0) == 0);
    land.world.add_ship(sim::make_ship("Kogge", 5, 5, 21, 0));
    const std::uint32_t kogge = land.world.ships().back().id;
    CHECK(!fleet.order(sim::ShipOrder{0, kogge, sim::Target::other_ship(id)}));
    // The other player gets their own.
    CHECK(fleet.request_cart(sim::CartRequest{1, 0, 1, 25, 18}) != 0);
}

TEST_CASE("ships: a new ship's name passes over the names ships have already") {
    Land land;
    sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
    fleet.set_ship_names({"Altair", "Beteigeuze", "Capella"});
    land.world.add_ship(sim::make_ship("Altair", 5, 5, 21, 0));
    land.world.add_ship(sim::make_ship("", 6, 5, 21, 0));
    land.world.add_ship(sim::make_ship("", 7, 5, 21, 0));
    fleet.name_unnamed_ships();
    const auto& ships = land.world.ships();
    // The two new ones take the names no ship has, each its own.
    const std::string a = ships[ships.size() - 2].name;
    const std::string b = ships[ships.size() - 1].name;
    CHECK(a != "Altair");
    CHECK(b != "Altair");
    CHECK(a != b);
    CHECK((a == "Beteigeuze" || a == "Capella"));
    CHECK((b == "Beteigeuze" || b == "Capella"));
}

TEST_CASE("ships: a trader's ship a map put there gets a name at the start, as the players' do") {
    Land land;
    std::vector<sim::Player> players = land.world.players();
    players.resize(3);
    sim::make_neutral(players[2], sim::faction::kTrader);
    land.world.set_players(players);
    sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
    fleet.set_ship_names({"Altair"});
    sim::Ship trader = sim::make_ship("", 6, 5, assets::figure::kTrader, 2);
    trader.trader = true;
    land.world.add_ship(std::move(trader));
    fleet.name_unnamed_ships();
    CHECK(land.world.ships().back().name == "Altair");
}

TEST_CASE("carts: its owner dismisses a cart with its cargo; the island may ask for a new one (Open1602)") {
    Land land;
    sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
    const std::uint32_t id = fleet.request_cart(sim::CartRequest{0, 0, 0, 20, 18});
    REQUIRE(id != 0);
    sim::ShipCommand scuttle;
    scuttle.ship = id;
    scuttle.op = sim::ShipCommand::Op::Scuttle;
    scuttle.player = 1;
    CHECK(!fleet.command(scuttle));  // not someone else's
    scuttle.player = 0;
    CHECK(fleet.command(scuttle));
    const auto events = run(fleet, land.world, 10000);
    CHECK(count(events, sim::ShipEvent::Kind::Sunk) == 1);
    CHECK(land.world.ship(id) == nullptr);
    CHECK(land.world.players()[0].ships_lost == 0);  // no ship of the score
    CHECK(fleet.cart_of(0, 0) == nullptr);
    CHECK(fleet.request_cart(sim::CartRequest{0, 0, 0, 20, 18}) != 0);
}

TEST_CASE("carts: asked for in a market's window, the cart comes out of that market") {
    // The market at island (12, 4), world (22, 14): its middle is world (23, 15).
    Land land;
    sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
    const std::uint32_t id = fleet.request_cart(sim::CartRequest{0, 0, 0, 25, 18, 22, 14});
    REQUIRE(id != 0);
    const sim::Ship* cart = land.world.ship(id);
    CHECK(cart->x == 23);
    CHECK(cart->y == 15);
    CHECK(cart->target == sim::Target::position(25, 18));
    run(fleet, land.world, 1500);
    CHECK(land.world.ship(id)->y > 15);  // on its way out
}

TEST_CASE("carts: a market of another city or a tile without a market sends the cart out of the Kontor") {
    for (const auto& [fx, fy] : {std::pair{37, 14}, std::pair{15, 15}}) {
        Land land;
        sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
        const auto from_x = static_cast<std::uint16_t>(fx);
        const auto from_y = static_cast<std::uint16_t>(fy);
        const std::uint32_t id = fleet.request_cart(sim::CartRequest{0, 0, 0, 20, 18, from_x, from_y});
        REQUIRE(id != 0);
        CHECK(land.world.ship(id)->x == 11);  // the middle of the Kontor at (10, 14)
        CHECK(land.world.ship(id)->y == 15);
    }
}

TEST_CASE("carts: with Shift a player gets another cart, one per Kontor and market on the island (Open1602)") {
    for (const bool more : {true, false}) {
        Land land;
        land.rules.more_carts = more;
        // Player 0's Kontor and market, player 1's Kontor.
        for (const auto& [x, y] : {std::pair{0, 4}, std::pair{12, 4}, std::pair{27, 4}}) {
            sim::Production p;
            p.x = static_cast<std::uint16_t>(x);
            p.y = static_cast<std::uint16_t>(y);
            land.world.productions().push_back(p);
        }
        CHECK(sim::cart_places(land.world, land.buildings, 0, 0) == 2);
        CHECK(sim::cart_places(land.world, land.buildings, 1, 0) == 1);
        sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
        CHECK(fleet.request_cart(sim::CartRequest{0, 0, 0, 20, 18}) != 0);
        sim::CartRequest another{0, 0, 0, 21, 18, 22, 14};
        CHECK(fleet.request_cart(sim::CartRequest{0, 0, 0, 21, 18}) == 0);  // without Shift: one
        another.another = true;
        CHECK((fleet.request_cart(another) != 0) == more);
        CHECK(sim::trade_carts_of(land.world, 0, 0).size() == (more ? 2U : 1U));
        CHECK(fleet.request_cart(another) == 0);  // no third: a Kontor and a market
        sim::CartRequest east{1, 0, 1, 25, 18};
        CHECK(fleet.request_cart(east) != 0);
        east.another = true;
        CHECK(fleet.request_cart(east) == 0);  // a Kontor only
    }
}

TEST_CASE("carts: the rule for more carts is kept in the savegame, off only under its own key") {
    const assets::BuildingTable buildings = make_buildings();
    for (const bool more : {false, true}) {
        sim::World world(60, 40);
        sim::Rules rules;
        rules.more_carts = more;
        world.set_saved_rules(rules);
        auto bytes = sim::write_game(world, buildings);
        REQUIRE(bytes.ok());
        auto loaded = sim::read_game(*bytes, buildings);
        REQUIRE(loaded.ok());
        REQUIRE(loaded->saved_rules().has_value());
        CHECK(loaded->saved_rules()->more_carts == more);
    }
    CHECK(!sim::Rules::original().more_carts);
}

TEST_CASE("rules: the wars among computers are kept in the savegame, off only under their own key") {
    const assets::BuildingTable buildings = make_buildings();
    for (const bool wars : {false, true}) {
        sim::World world(60, 40);
        sim::Rules rules;
        rules.computer_wars = wars;
        world.set_saved_rules(rules);
        auto bytes = sim::write_game(world, buildings);
        REQUIRE(bytes.ok());
        auto loaded = sim::read_game(*bytes, buildings);
        REQUIRE(loaded.ok());
        REQUIRE(loaded->saved_rules().has_value());
        CHECK(loaded->saved_rules()->computer_wars == wars);
    }
}

TEST_CASE("carts: a new cart leaves the Kontor from its middle even where houses close one side") {
    // The Kontor at island (0, 4) on the west coast; houses on its east and south side leave only
    // the way north, which the middle tile (1, 5) reaches through the Kontor itself.
    Land land;
    sim::IslandMap& map = land.world.island(0).map;
    for (const auto& [x, y] : {std::pair{2, 4}, std::pair{2, 5}, std::pair{2, 6}, std::pair{0, 6}, std::pair{1, 6}}) {
        REQUIRE(map.place(*land.buildings.by_id(kHouse), x, y, 0, 0, 0, 0).ok());
    }
    sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
    const std::uint32_t id = fleet.request_cart(sim::CartRequest{0, 0, 0, 15, 11});
    REQUIRE(id != 0);
    const auto events = run(fleet, land.world, 1500);
    CHECK(count(events, sim::ShipEvent::Kind::GaveUp) == 0);
    const sim::Ship* cart = land.world.ship(id);
    CHECK(cart->y < 14);  // out of the Kontor (island rows 4 and 5) to the north within 1.5 s
    CHECK(cart->target == sim::Target::position(15, 11));
}

TEST_CASE("carts: a cart drives over land to the clicked tile, faster on roads") {
    Land land;
    sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
    const std::uint32_t id = fleet.request_cart(sim::CartRequest{0, 0, 0, 18, 15});
    REQUIRE(id != 0);
    // From the Kontor's middle one tile at the cost of a building (40) and six tiles of open
    // ground (Wegspeed 64, 6.25 s * 64 / 300 = 1.3 s a tile straight): about 8.8 s.
    auto events = run(fleet, land.world, 8000);
    CHECK(count(events, sim::ShipEvent::Kind::Arrived) == 0);
    events = run(fleet, land.world, 8000);
    CHECK(count(events, sim::ShipEvent::Kind::Arrived) == 1);
    const sim::Ship* cart = land.world.ship(id);
    CHECK(cart->x == 18);
    CHECK(cart->y == 15);
    CHECK(cart->target.empty());
    // Along the road (Wegspeed 32): ten tiles in under 7 s.
    REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::position(18, 20)}));
    run(fleet, land.world, 9000);
    REQUIRE(land.world.ship(id)->y == 20);
    REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::position(28, 20)}));
    events = run(fleet, land.world, 7500);
    CHECK(count(events, sim::ShipEvent::Kind::Arrived) == 1);
    CHECK(land.world.ship(id)->x == 28);
    // A house is reached next to it; the sea, another island, attacking and patrols are refused.
    REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::position(23, 15)}));
    CHECK(!fleet.order(sim::ShipOrder{0, id, sim::Target::position(5, 5)}));
    CHECK(!fleet.order(sim::ShipOrder{0, id, sim::Target::position(51, 11)}));
    sim::ShipOrder attack{0, id, sim::Target::position(24, 15)};
    attack.attack = true;
    CHECK(!fleet.order(attack));
    sim::ShipCommand patrol;
    patrol.player = 0;
    patrol.ship = id;
    patrol.op = sim::ShipCommand::Op::Patrol;
    patrol.x = 24;
    patrol.y = 15;
    CHECK(!fleet.command(patrol));
}

TEST_CASE("carts: a cart finds its way on an island of more than 510 tiles too") {
    Land land(540);
    sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
    const std::uint32_t id = fleet.request_cart(sim::CartRequest{0, 0, 0, 18, 15});
    REQUIRE(id != 0);
    run(fleet, land.world, 16000);
    REQUIRE(land.world.ship(id)->y == 15);
    REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::position(18, 540)}));
    run(fleet, land.world, 20000);
    CHECK(land.world.ship(id)->y > 25);
}

TEST_CASE("carts: at its own market it exchanges goods, three holds of 10 t") {
    Land land;
    sim::City& west = *land.world.city(0, 0);
    west.goods[kWood] = 50 * kTon;
    sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
    const std::uint32_t id = fleet.request_cart(sim::CartRequest{0, 0, 0, 20, 15});
    REQUIRE(id != 0);
    REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::city_of(0, 0)}));
    // At the Kontor already; the market is in reach from two tiles away.
    CHECK(fleet.transfer(sim::CargoTransfer{0, id, kWood, true, 50 * kTon}) == 30 * kTon);
    CHECK(land.world.ship(id)->load(kWood) == 30 * kTon);
    CHECK(west.goods[kWood] == 20 * kTon);
    // Two tiles from the market: a route stop reaches it, the exchange by hand only from a tile
    // that touches it, as in the original.
    REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::position(25, 14)}));
    run(fleet, land.world, 20000);
    CHECK(sim::cities_near_cart(land.world, land.buildings, land.world.ship(id)->x, land.world.ship(id)->y) ==
          std::vector<std::size_t>{0});
    CHECK(sim::cities_near_cart(land.world, land.buildings, 25, 14, sim::kCartHandReach).empty());
    CHECK(fleet.transfer(sim::CargoTransfer{0, id, kWood, false, 10 * kTon}) == 0);
    REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::position(24, 14)}));
    run(fleet, land.world, 20000);
    REQUIRE(land.world.ship(id)->x == 24);
    CHECK(fleet.transfer(sim::CargoTransfer{0, id, kWood, false, 10 * kTon}) == 10 * kTon);
    CHECK(west.goods[kWood] == 30 * kTon);
    // Away from both: nothing.
    REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::position(17, 20)}));
    run(fleet, land.world, 20000);
    CHECK(sim::cities_near_cart(land.world, land.buildings, 17, 20).empty());
    CHECK(fleet.transfer(sim::CargoTransfer{0, id, kWood, false, 10 * kTon}) == 0);
}

TEST_CASE("carts: a foreign Kontor trades only with a trade treaty, at its prices") {
    Land land;
    sim::City& east = *land.world.city(0, 1);
    east.goods[kWood] = 40 * kTon;
    east.trade[kWood].sell = true;
    east.trade[kWood].sell_price = 10;
    sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
    const std::uint32_t id = fleet.request_cart(sim::CartRequest{0, 0, 0, 20, 15});
    REQUIRE(id != 0);
    REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::city_of(0, 1)}));
    const auto events = run(fleet, land.world, 40000);
    CHECK(count(events, sim::ShipEvent::Kind::Arrived) == 1);
    // Sent to the city, it stops beside the Kontor, where the window offers the trade.
    CHECK(sim::cities_near_cart(land.world, land.buildings, land.world.ship(id)->x, land.world.ship(id)->y,
                                sim::kCartHandReach) == std::vector<std::size_t>{1});
    CHECK(fleet.transfer(sim::CargoTransfer{0, id, kWood, true, 10 * kTon}) == 0);
    land.world.diplomacy().relation(0, 1).trade = sim::Treaty::Signed;
    land.world.diplomacy().relation(1, 0).trade = sim::Treaty::Signed;
    CHECK(fleet.transfer(sim::CargoTransfer{0, id, kWood, true, 10 * kTon}) == 10 * kTon);
    CHECK(land.world.players()[0].money == 10000 - 100);
    CHECK(east.goods[kWood] == 30 * kTon);
}

TEST_CASE("carts: a trade route between the cities of its island") {
    Land land;
    sim::City& west = *land.world.city(0, 0);
    sim::City& east = *land.world.city(0, 1);
    west.goods[kWood] = 60 * kTon;
    east.trade[kWood].buy = true;
    east.trade[kWood].buy_price = 10;
    east.trade[kWood].limit = 60 * kTon;
    land.world.diplomacy().relation(0, 1).trade = sim::Treaty::Signed;
    land.world.diplomacy().relation(1, 0).trade = sim::Treaty::Signed;
    sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
    const std::uint32_t id = fleet.request_cart(sim::CartRequest{0, 0, 0, 20, 15});
    REQUIRE(id != 0);
    using Op = sim::RouteEdit::Op;
    sim::RouteEdit e{0, id, Op::SetStop, 0, 0, sim::Target::city_of(0, 0)};
    REQUIRE(fleet.edit_route(e));
    e.op = Op::SetEntry;
    e.value = sim::RouteEntry{kWood, false, 30 * kTon};
    REQUIRE(fleet.edit_route(e));
    e = sim::RouteEdit{0, id, Op::SetStop, 1, 0, sim::Target::city_of(0, 1)};
    REQUIRE(fleet.edit_route(e));
    e.op = Op::SetEntry;
    e.value = sim::RouteEntry{kWood, true, 30 * kTon};
    REQUIRE(fleet.edit_route(e));
    // Only cities of its island are stops.
    CHECK(!fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 2, 0, sim::Target::position(20, 15)}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::Start}));
    run(fleet, land.world, 60000);
    CHECK(east.goods[kWood] >= 30 * kTon);
    CHECK(west.goods[kWood] <= 30 * kTon);
    CHECK(land.world.players()[0].money >= 10000 + 300);
}

TEST_CASE("carts: the closed gates of another player stop a cart") {
    Land land;
    land.wall();
    land.world.player(1)->gates_closed = true;
    sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
    const std::uint32_t id = fleet.request_cart(sim::CartRequest{0, 0, 0, 34, 15});
    REQUIRE(id != 0);
    auto events = run(fleet, land.world, 20000);
    CHECK(count(events, sim::ShipEvent::Kind::GaveUp) == 1);
    CHECK(land.world.ship(id)->x < 29);
    land.world.player(1)->gates_closed = false;
    REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::position(34, 15)}));
    events = run(fleet, land.world, 60000);
    CHECK(count(events, sim::ShipEvent::Kind::Arrived) == 1);
    CHECK(land.world.ship(id)->x == 34);
}

TEST_CASE("carts: whether a cart gets to a city is what the search for its way finds") {
    // Random houses between the cities of player 0 and 1, from few to too many.
    std::uint32_t random = 1;
    int open = 0;
    for (std::uint32_t round = 0; round < 200; ++round) {
        Land land;
        sim::IslandMap& map = land.world.island(0).map;
        for (std::int32_t y = 0; y < 12; ++y) {
            for (std::int32_t x = 0; x < 30; ++x) {
                random = random * 1664525U + 1013904223U;
                const bool kontor = (x < 2 || x > 26) && y >= 4 && y < 6;
                if (!kontor && (random >> 16U) % 100 < 20 + round / 8) {
                    REQUIRE(map.place(*land.buildings.by_id(kHouse), x, y, 0, 0).ok());
                }
            }
        }
        sim::PathFinder finder;
        sim::Catchment all;
        all.centre = {15, 6};
        all.radius = 16;
        finder.begin(map, land.buildings, all, sim::WalkClass::Land, 2, false);
        finder.open_footprint({0, 4}, 2, 2);
        bool goals = false;
        for (std::int32_t reach = sim::kCartHandReach; reach <= sim::kCartReach && !goals; ++reach) {
            for (std::int32_t y = 4 - reach; y < 6 + reach; ++y) {
                for (std::int32_t x = 27 - reach; x < 29 + reach; ++x) {
                    if (finder.cell({x, y}) == sim::PathFinder::Cell::Walkable) {
                        finder.set({x, y}, sim::PathFinder::Cell::Goal);
                        goals = true;
                    }
                }
            }
        }
        const bool way =
            finder.search({0, 4}, [](sim::TilePos) { return sim::PathFinder::Answer::Accept; }).has_value();
        sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
        const sim::Target east = sim::Target::city_of(0, 1);
        CHECK(fleet.cart_gets_to(0, 10, 14, east) == way);
        CHECK(fleet.cart_way(0, 10, 14, east) == way);
        open += way ? 1 : 0;
    }
    CHECK(open > 20);
    CHECK(open < 180);
}

TEST_CASE("carts: on a tall island a closed gate far away stops a cart, an open one does not") {
    // A wall across the island, once near the cart and once beyond the land it looks at first.
    for (const std::int32_t row : {60, 200}) {
        Land land(540);
        for (std::int32_t x = 0; x < 30; ++x) {
            REQUIRE(land.world.island(0)
                        .map.place(*land.buildings.by_id(x == 6 ? kGate : kHouse), x, row, 0, 0, 1, 1)
                        .ok());
        }
        land.world.player(1)->gates_closed = true;
        sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
        const auto beyond = static_cast<std::uint16_t>(10 + row + 5);
        const std::uint32_t id = fleet.request_cart(sim::CartRequest{0, 0, 0, 18, beyond});
        REQUIRE(id != 0);
        auto events = run(fleet, land.world, 20000);
        CHECK(count(events, sim::ShipEvent::Kind::GaveUp) == 1);
        CHECK(land.world.ship(id)->y < 25);
        land.world.player(1)->gates_closed = false;
        REQUIRE(fleet.order(sim::ShipOrder{0, id, sim::Target::position(18, beyond)}));
        events = run(fleet, land.world, 400'000);
        CHECK(count(events, sim::ShipEvent::Kind::Arrived) == 1);
        CHECK(land.world.ship(id)->y == beyond);
    }
}

TEST_CASE("carts: a game saved while a cart drives and gates are closed runs on the same after loading") {
    // What a computer joining a multiplayer game gets (ADR 0011 point 6): the game must go on there
    // exactly as on the host, so everything of a cart and of the gates has to be in the savegame.
    Land land;
    land.wall();
    for (std::uint16_t i = 0; i < land.world.islands().size(); ++i) {
        sim::WorldIsland& isl = land.world.island(i);
        isl.header.number = i;  // a savegame needs them as a real map has them
        isl.header.width = static_cast<std::uint16_t>(isl.map.width());
        isl.header.height = static_cast<std::uint16_t>(isl.map.height());
        isl.header.pos_x = static_cast<std::uint16_t>(isl.x);
        isl.header.pos_y = static_cast<std::uint16_t>(isl.y);
    }
    sim::City& west = *land.world.city(0, 0);
    sim::City& east = *land.world.city(0, 1);
    west.goods[kWood] = 60 * kTon;
    east.trade[kWood].buy = true;
    east.trade[kWood].buy_price = 10;
    east.trade[kWood].limit = 60 * kTon;
    land.world.diplomacy().relation(0, 1).trade = sim::Treaty::Signed;
    land.world.diplomacy().relation(1, 0).trade = sim::Treaty::Signed;
    sim::Simulation host(land.world, land.buildings, land.figures);
    host.submit(sim::CartRequest{0, 0, 0, 20, 15});
    host.submit(sim::CartRequest{1, 0, 1, 25, 18});
    host.tick();
    const sim::Ship* cart = land.world.ships().empty() ? nullptr : &land.world.ships().front();
    REQUIRE(cart != nullptr);
    REQUIRE(cart->cart());
    const std::uint32_t id = cart->id;
    using Op = sim::RouteEdit::Op;
    host.submit(sim::RouteEdit{0, id, Op::SetStop, 0, 0, sim::Target::city_of(0, 0)});
    host.submit(sim::RouteEdit{0, id, Op::SetEntry, 0, 0, {}, sim::RouteEntry{kWood, false, 30 * kTon}});
    host.submit(sim::RouteEdit{0, id, Op::SetStop, 1, 0, sim::Target::city_of(0, 1)});
    host.submit(sim::RouteEdit{0, id, Op::SetEntry, 1, 0, {}, sim::RouteEntry{kWood, true, 30 * kTon}});
    host.submit(sim::RouteEdit{0, id, Op::Start});
    host.submit(sim::GateOrder{1, true});
    host.tick();  // the commands are applied: queued ones are not part of a savegame
    bool crossed = false;
    for (int step = 0; step < 12; ++step) {
        if (step == 6) {
            host.submit(sim::GateOrder{1, false});
            host.tick();
        }
        auto bytes = sim::write_game(land.world, land.buildings, &host, sim::SaveOptions{false});
        REQUIRE(bytes.ok());
        auto loaded = sim::read_game(*bytes, land.buildings, nullptr, &land.figures);
        REQUIRE(loaded.ok());
        sim::World world = std::move(loaded).value();
        sim::Simulation joined(world, land.buildings, land.figures);
        CHECK(!joined.state_damaged());
        CHECK(joined.state_hash() == host.state_hash());
        for (int t = 0; t < 211; ++t) {
            host.tick();
            joined.tick();
        }
        CHECK(joined.state_hash() == host.state_hash());
        crossed = crossed || land.world.ship(id)->x > 29;  // east of the wall, through the opened gate
    }
    CHECK(crossed);
}

TEST_CASE("carts: an improved computer fetches what its city lacks from a partner on its island by cart") {
    // The human's city sells wood, the computer's has none; both have trade treaties and peace, and
    // the island is a large one, where the computer does not mind its neighbour.
    const auto run_game = [](bool classic, std::uint32_t& west_wood) {
        Land land;
        sim::City& west = *land.world.city(0, 0);
        west.goods[kWood] = 50 * kTon;
        west.trade[kWood].sell = true;
        west.trade[kWood].sell_price = 10;
        land.world.city(0, 1)->goods[kWood] = 0;
        land.world.island(0).header.template_number = 1;
        land.world.island(0).header.template_size = 4;
        for (const auto& [a, b] : {std::pair{0, 1}, std::pair{1, 0}}) {
            sim::Relation& r =
                land.world.diplomacy().relation(static_cast<sim::PlayerId>(a), static_cast<sim::PlayerId>(b));
            r.trade = sim::Treaty::Signed;
            r.peace = sim::Treaty::Signed;
        }
        land.rules.bugs.classic_ai = classic;
        sim::Simulation s(land.world, land.buildings, land.figures, land.rules);
        std::optional<sim::TradeRoute> route;
        for (std::uint32_t t = 0; t < 120'000 && west.goods[kWood] == 50 * kTon; t += sim::Simulation::kTickMs) {
            s.tick();
            if (const sim::Ship* cart = sim::trade_cart_of(land.world, 1, 0); cart != nullptr && !route) {
                route = cart->route;
            }
        }
        west_wood = west.goods[kWood];
        return route;
    };
    std::uint32_t wood = 0;
    const auto route = run_game(false, wood);
    // A cart of its own, on a one-way run: wood loaded at the partner's city, unloaded at home.
    REQUIRE(route.has_value());
    CHECK(route->one_way);
    CHECK(route->stops[0].target == sim::Target::city_of(0, 0));
    CHECK(route->stops[0].entries[0].ware == kWood);
    CHECK(!route->stops[0].entries[0].unload);
    CHECK(route->stops[1].target == sim::Target::city_of(0, 1));
    CHECK(route->stops[1].entries[0].ware == kWood);
    CHECK(route->stops[1].entries[0].unload);
    CHECK(wood < 50 * kTon);  // bought at the partner's Kontor
    // The original's computers never send a cart out.
    CHECK(!run_game(true, wood).has_value());
    CHECK(wood == 50 * kTon);
}

TEST_CASE("carts: an improved computer sends no cart to a partner it cannot drive to") {
    // As before, but a closed row of houses without a gate parts the two cities.
    Land land;
    sim::City& west = *land.world.city(0, 0);
    west.goods[kWood] = 50 * kTon;
    west.trade[kWood].sell = true;
    west.trade[kWood].sell_price = 10;
    land.world.city(0, 1)->goods[kWood] = 0;
    land.world.island(0).header.template_number = 1;
    land.world.island(0).header.template_size = 4;
    for (const auto& [a, b] : {std::pair{0, 1}, std::pair{1, 0}}) {
        sim::Relation& r =
            land.world.diplomacy().relation(static_cast<sim::PlayerId>(a), static_cast<sim::PlayerId>(b));
        r.trade = sim::Treaty::Signed;
        r.peace = sim::Treaty::Signed;
    }
    for (std::int32_t y = 0; y < 12; ++y) {
        REQUIRE(land.world.island(0).map.place(*land.buildings.by_id(kHouse), 19, y, 0, 0, 1, 1).ok());
    }
    land.rules.bugs.classic_ai = false;
    sim::Simulation s(land.world, land.buildings, land.figures, land.rules);
    for (std::uint32_t t = 0; t < 120'000; t += sim::Simulation::kTickMs) {
        s.tick();
    }
    CHECK(sim::trade_cart_of(land.world, 1, 0) == nullptr);
    CHECK(west.goods[kWood] == 50 * kTon);
}

namespace {

/// Runs the game for `ms` and gives the first trade route the computer's cart on the island had.
std::optional<sim::TradeRoute> cart_route(Land& land, std::uint32_t ms) {
    land.rules.bugs.classic_ai = false;
    sim::Simulation s(land.world, land.buildings, land.figures, land.rules);
    for (std::uint32_t t = 0; t < ms; t += sim::Simulation::kTickMs) {
        s.tick();
        if (const sim::Ship* cart = sim::trade_cart_of(land.world, 1, 0); cart != nullptr && cart->route.active) {
            return cart->route;
        }
    }
    return std::nullopt;
}

}  // namespace

TEST_CASE("carts: an improved computer's cart goes past an enemy soldier far from its road") {
    // A tall island: a soldier of the human player 2, with whom the computer has no peace, stands at
    // its southern end, 30 rows from the way between the Kontors. Soldiers and towers attack a cart
    // of a player without peace with them, but this one does not reach the road.
    Land land(40);
    land.partners(0, 1);
    land.wood_for_sale(*land.world.city(0, 0), 10);
    land.war(1, 2);
    land.soldier(2, 24, 38);
    const auto route = cart_route(land, 120'000);
    REQUIRE(route.has_value());
    CHECK(route->stops[0].target == sim::Target::city_of(0, 0));
}

TEST_CASE("carts: an improved computer's cart waits while an enemy soldier stands beside its road") {
    // As before, but the soldier stands beside the road between the Kontors: no cart goes.
    Land land(40);
    land.partners(0, 1);
    sim::City& west = *land.world.city(0, 0);
    land.wood_for_sale(west, 10);
    land.war(1, 2);
    land.soldier(2, 14, 7);
    CHECK(!cart_route(land, 120'000).has_value());
    CHECK(sim::trade_cart_of(land.world, 1, 0) == nullptr);
    CHECK(west.goods[kWood] == 50 * kTon);
}

TEST_CASE("carts: an improved computer's cart waits while an enemy tower covers its road") {
    // Player 2, without peace with the computer, has a city in the island's south from row 12 on
    // and a tower (KANONTURM, 7.5 tiles) in row 12, two rows below the road between the Kontors.
    Land land(40);
    land.partners(0, 1);
    land.wood_for_sale(*land.world.city(0, 0), 10);
    land.war(1, 2);
    land.corner_city(2, 2, 0, 12);
    REQUIRE(land.world.island(0).map.place(*land.buildings.by_id(kTower), 14, 12, 0, 0, 2, 2).ok());
    sim::Tower tw;
    tw.island = 0;
    tw.x = 14;
    tw.y = 12;
    tw.owner = 2;
    tw.figure = 38;
    land.world.towers().push_back(tw);
    CHECK(!cart_route(land, 120'000).has_value());
}

TEST_CASE("carts: an improved computer's cart goes to another partner when an enemy stands by the cheaper one's road") {
    // Two partners sell wood: the West (player 0) for 10, player 2's city in the south-east for 20.
    // A soldier of player 3, without peace with the computer, stands by the road to the West only.
    Land land(40, 4);
    land.partners(0, 1);
    land.partners(2, 1);
    land.corner_city(2, 2, 20, 25);
    land.wood_for_sale(*land.world.city(0, 0), 10);
    sim::City& south = *land.world.city(0, 2);
    south.goods[kWood] = 50 * kTon;
    south.trade[kWood].sell = true;
    south.trade[kWood].sell_price = 20;
    land.war(1, 3);
    land.soldier(3, 2, 7);
    const auto route = cart_route(land, 120'000);
    REQUIRE(route.has_value());
    CHECK(route->stops[0].target == sim::Target::city_of(0, 2));
}

TEST_CASE("carts: an improved computer's cart turns home when an enemy comes near its road, and waits there") {
    // The cart sets off for the West; on its way a soldier of player 2 (no peace) appears beside the
    // rest of its road. It turns home. The soldier is gone again at once, but the cart does not go
    // out again before its hold (kCartHold passes of 10 s) has passed at home.
    Land land(40);
    land.partners(0, 1);
    land.wood_for_sale(*land.world.city(0, 0), 10);
    land.war(1, 2);
    land.rules.bugs.classic_ai = false;
    sim::Simulation s(land.world, land.buildings, land.figures, land.rules);
    const sim::Target home = sim::Target::city_of(0, 1);
    bool placed = false;
    std::optional<std::uint64_t> turned;
    std::optional<std::uint64_t> arrived;
    std::optional<std::uint64_t> again;
    for (std::uint32_t t = 0; t < 600'000 && !again; t += sim::Simulation::kTickMs) {
        s.tick();
        const sim::Ship* cart = sim::trade_cart_of(land.world, 1, 0);
        if (cart == nullptr) {
            continue;
        }
        if (!placed && cart->route.active) {
            land.soldier(2, 8, 7);  // ahead of it, by the West's market, where it trades
            placed = true;
        }
        if (placed && !turned && !cart->route.active && cart->target == home) {
            turned = land.world.time_ms();
            land.world.erase_soldiers([](const sim::Soldier&) { return true; });
        }
        if (turned && !arrived && cart->x >= 10 + 25) {
            arrived = land.world.time_ms();
        }
        if (arrived && cart->route.active) {
            again = land.world.time_ms();
        }
    }
    REQUIRE(placed);
    REQUIRE(turned.has_value());
    REQUIRE(arrived.has_value());
    REQUIRE(again.has_value());
    CHECK(*again - *arrived >= 14 * 10'000);  // kCartHold (15) passes; the first may be cut short
}

TEST_CASE("carts: an improved computer's cart drives on when the enemy near its road stands by its home too") {
    // As before, but the soldier appears by the computer's own Kontor, near the rest of the cart's
    // road and its road home alike: turning home would bring it to the soldier, so it drives on.
    Land land(40);
    land.partners(0, 1);
    land.wood_for_sale(*land.world.city(0, 0), 10);
    land.war(1, 2);
    land.rules.bugs.classic_ai = false;
    sim::Simulation s(land.world, land.buildings, land.figures, land.rules);
    bool placed = false;
    bool turned = false;
    bool traded = false;
    for (std::uint32_t t = 0; t < 120'000 && !traded; t += sim::Simulation::kTickMs) {
        s.tick();
        const sim::Ship* cart = sim::trade_cart_of(land.world, 1, 0);
        if (cart == nullptr) {
            continue;
        }
        if (!placed && cart->route.active) {
            land.soldier(2, 29, 4);  // behind it, by its own Kontor
            placed = true;
        }
        turned = turned || (placed && !traded && !cart->route.active);  // an order home ends the route
        traded = traded || (cart->route.active && cart->route.current == 1);
    }
    REQUIRE(placed);
    CHECK(!turned);
    CHECK(traded);  // on to the West, and home with the load
}

TEST_CASE("carts: an improved computer's gift the natives do not take comes back into its city") {
    // The natives sell wood and take a single ton of cloth; the computer's city has plenty of cloth
    // and no wood, and it has no goodwill with the natives.
    constexpr std::uint8_t kCloth = 19;
    Land land;
    sim::make_neutral(*land.world.player(0), sim::faction::kNatives);
    sim::City& natives = *land.world.city(0, 0);
    natives.goods[kWood] = 50 * kTon;
    natives.trade[kWood].sell = true;
    natives.trade[kWood].sell_price = 10;
    natives.trade[kCloth].buy = true;
    natives.trade[kCloth].limit = kTon;
    sim::City& home = *land.world.city(0, 1);
    home.goods[kWood] = 0;
    home.goods[kCloth] = 30 * kTon;
    land.world.island(0).header.template_number = 1;
    land.world.island(0).header.template_size = 4;
    for (const auto& [a, b] : {std::pair{0, 1}, std::pair{1, 0}}) {
        sim::Relation& r =
            land.world.diplomacy().relation(static_cast<sim::PlayerId>(a), static_cast<sim::PlayerId>(b));
        r.trade = sim::Treaty::Signed;
        r.peace = sim::Treaty::Signed;
    }
    land.rules.bugs.classic_ai = false;
    sim::Simulation s(land.world, land.buildings, land.figures, land.rules);
    REQUIRE(natives.goodwill.size() > 1);
    natives.goodwill[1] = 0;
    bool gift_run = false;
    bool home_again = false;
    for (std::uint32_t t = 0; t < 600'000 && !home_again; t += sim::Simulation::kTickMs) {
        // These Kontors have no storage value of their own, which the simulation would count.
        natives.capacity = 60 * kTon;
        home.capacity = 60 * kTon;
        s.tick();
        const sim::Ship* cart = sim::trade_cart_of(land.world, 1, 0);
        gift_run = gift_run || (cart != nullptr && cart->route.active && cart->load(kCloth) != 0);
        home_again = gift_run && !cart->route.active;
    }
    REQUIRE(gift_run);
    REQUIRE(home_again);
    CHECK(natives.goods[kCloth] != 0);  // the gift was given
    CHECK(sim::trade_cart_of(land.world, 1, 0)->load(kCloth) == 0);
    CHECK(home.goods[kCloth] == 29 * kTon);  // all but the one ton they took
}

TEST_CASE("carts: the editor puts a player's cart on a road of its own land, one per island") {
    Land land;
    using editor::UnitRefusal;
    const sim::World before = land.world;
    // Beside player 0's Kontor at world (10, 14) and its market at (22, 14); player 1's Kontor at (37, 14).
    CHECK(editor::cart_fits(land.world, land.buildings, 0, 12, 14) == UnitRefusal::None);
    CHECK(editor::cart_fits(land.world, land.buildings, 0, 24, 16) == UnitRefusal::None);
    CHECK(editor::cart_fits(land.world, land.buildings, 0, 3, 3) == UnitRefusal::NoRoad);      // the sea
    CHECK(editor::cart_fits(land.world, land.buildings, 0, 10, 14) == UnitRefusal::NoRoad);    // the Kontor
    CHECK(editor::cart_fits(land.world, land.buildings, 0, 30, 20) == UnitRefusal::NoMarket);  // player 1's land
    CHECK(editor::cart_fits(land.world, land.buildings, 0, 36, 14) == UnitRefusal::NoMarket);  // a foreign Kontor
    // Far from its Kontor and market, on its own road: at home in the city whose Kontor is nearest.
    CHECK(editor::cart_fits(land.world, land.buildings, 0, 15, 20) == UnitRefusal::None);
    {
        auto far = editor::place_cart(land.world, land.buildings, land.figures, 0, 15, 20, 0);
        REQUIRE(far.ok());
        sim::World w = land.world;
        (*far)->apply(w);
        CHECK(w.ships().back().previous.kind == sim::Target::Kind::City);
        CHECK(w.ships().back().previous.city == 0);
    }
    CHECK(editor::cart_fits(land.world, land.buildings, 1, 36, 14) == UnitRefusal::None);
    CHECK(editor::cart_fits(land.world, land.buildings, 5, 12, 14) == UnitRefusal::NoOwner);
    CHECK(editor::cart_fits(land.world, land.buildings, 0, -1, 14) == UnitRefusal::Outside);

    auto cart = editor::place_cart(land.world, land.buildings, land.figures, 0, 12, 14, 2);
    REQUIRE(cart.ok());
    (*cart)->apply(land.world);
    const sim::Ship& placed = land.world.ships().back();
    CHECK(placed.cart());
    CHECK(placed.owner == 0);
    CHECK(placed.x == 12);
    CHECK(placed.y == 14);
    CHECK(placed.direction == 2);
    CHECK(placed.health == land.figures.get(assets::figure::kTradeCart)->ship.max_health);
    CHECK(placed.cargo.size() == 3);
    CHECK(placed.target.empty());
    CHECK(placed.previous.kind == sim::Target::Kind::City);
    CHECK(placed.previous.city == 0);
    CHECK(sim::trade_cart_of(land.world, 0, 0) == &placed);

    // Not a second on the tile, nor on the island beyond what the game gives; player 1 has its own.
    CHECK(editor::cart_fits(land.world, land.buildings, 0, 12, 14) == UnitRefusal::Taken);
    CHECK(editor::cart_fits(land.world, land.buildings, 0, 24, 16) == UnitRefusal::CartLimit);
    CHECK(!editor::place_cart(land.world, land.buildings, land.figures, 0, 24, 16, 0).ok());
    CHECK(editor::cart_fits(land.world, land.buildings, 1, 36, 14) == UnitRefusal::None);

    // Named when the game starts, as the players' ships.
    {
        sim::World game = land.world;
        sim::Fleet fleet(game, land.buildings, land.figures, land.rules);
        fleet.set_ship_names({"Altair"});
        fleet.name_unnamed_ships();
        CHECK(game.ships().back().name == "Altair");
    }

    // Taken away as a ship is, and undone.
    auto gone = editor::remove_ship(land.world, placed.id);
    REQUIRE(gone.ok());
    (*gone)->apply(land.world);
    CHECK(sim::trade_cart_of(land.world, 0, 0) == nullptr);
    (*gone)->revert(land.world);
    (*cart)->revert(land.world);
    CHECK(land.world.ships().size() == before.ships().size());
}

TEST_CASE("carts: with the scenario's rule for more carts the editor gives one for each Kontor and market") {
    for (const bool more : {true, false}) {
        Land land;
        for (const auto& [x, y] : {std::pair{0, 4}, std::pair{12, 4}}) {
            sim::Production p;
            p.x = static_cast<std::uint16_t>(x);
            p.y = static_cast<std::uint16_t>(y);
            land.world.productions().push_back(p);
        }
        sim::Rules rules = sim::Rules::open1602();
        rules.more_carts = more;
        editor::set_scenario_rules(land.world, rules)->apply(land.world);
        auto first = editor::place_cart(land.world, land.buildings, land.figures, 0, 12, 14, 0);
        REQUIRE(first.ok());
        (*first)->apply(land.world);
        CHECK(editor::place_cart(land.world, land.buildings, land.figures, 0, 24, 16, 0).ok() == more);
    }
}

TEST_CASE("carts: the editor places no cart without the cart in the figure tables") {
    Land land;
    const assets::CodPredefinedSymbol types[] = {{"FIGUR", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: FIGUR\n"
        "  Nummer: 21\n  Gfx: 0\n  Blocknr: 2\n  Rotate: 1\n  Maxware: 4\n  Speed: 500\n  Maxenergy: 50\n"
        "EndObj\n",
        types);
    auto figures = assets::FigureTable::from_cod(doc);
    REQUIRE(figures.ok());
    CHECK(!editor::place_cart(land.world, land.buildings, *figures, 0, 12, 14, 0).ok());
}

TEST_CASE("carts: a route stop without a way warns the player after three rounds (Open1602)") {
    Land land;
    land.wall();
    land.world.player(1)->gates_closed = true;
    land.world.diplomacy().relation(0, 1).trade = sim::Treaty::Signed;
    land.world.diplomacy().relation(1, 0).trade = sim::Treaty::Signed;
    sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
    const std::uint32_t id = fleet.request_cart(sim::CartRequest{0, 0, 0, 20, 15});
    REQUIRE(id != 0);
    using Op = sim::RouteEdit::Op;
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 0, 0, sim::Target::city_of(0, 0)}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::SetStop, 1, 0, sim::Target::city_of(0, 1)}));
    REQUIRE(fleet.edit_route(sim::RouteEdit{0, id, Op::Start}));
    const auto events = run(fleet, land.world, 120000);
    CHECK(count(events, sim::ShipEvent::Kind::GaveUp) >= 3);
    CHECK(count(events, sim::ShipEvent::Kind::RouteWarning) >= 1);
    CHECK(land.world.ship(id)->x < 29);
}

TEST_CASE("carts: the editor refuses a route stop the cart finds no way to") {
    Land land;
    land.wall();
    land.world.player(1)->gates_closed = true;
    auto placed = editor::place_cart(land.world, land.buildings, land.figures, 0, 12, 14, 2);
    REQUIRE(placed.ok());
    (*placed)->apply(land.world);
    const std::uint32_t id = land.world.ships().back().id;
    using Op = sim::RouteEdit::Op;
    CHECK(editor::edit_route(land.world, land.buildings, land.figures, id,
                             sim::RouteEdit{sim::kNoPlayer, id, Op::SetStop, 0, 0, sim::Target::city_of(0, 0)})
              .ok());
    const auto refused =
        editor::edit_route(land.world, land.buildings, land.figures, id,
                           sim::RouteEdit{sim::kNoPlayer, id, Op::SetStop, 1, 0, sim::Target::city_of(0, 1)});
    REQUIRE(!refused.ok());
    CHECK(refused.error().code == annokit::core::ErrorCode::OutOfRange);
    land.world.player(1)->gates_closed = false;
    CHECK(editor::edit_route(land.world, land.buildings, land.figures, id,
                             sim::RouteEdit{sim::kNoPlayer, id, Op::SetStop, 1, 0, sim::Target::city_of(0, 1)})
              .ok());
}

TEST_CASE("carts: a map's cart of the pirates trades from their nest at peace only (Open1602)") {
    Land land;
    std::vector<sim::Player> players = land.world.players();
    sim::make_neutral(players[0], sim::faction::kPirates);  // the west city is their nest
    players[0].money = 10000;
    land.world.set_players(players);
    land.world.diplomacy().reset(players, land.world.factions());
    // The editor puts it down beside the nest's Kontor, as a player's.
    REQUIRE(editor::cart_fits(land.world, land.buildings, 0, 12, 14) == editor::UnitRefusal::None);
    auto placed = editor::place_cart(land.world, land.buildings, land.figures, 0, 12, 14, 0);
    REQUIRE(placed.ok());
    (*placed)->apply(land.world);
    sim::City& west = *land.world.city(0, 0);
    sim::City& east = *land.world.city(0, 1);
    west.goods[kWood] = 60 * kTon;
    east.trade[kWood].buy = true;
    east.trade[kWood].buy_price = 10;
    east.trade[kWood].limit = 60 * kTon;
    const std::uint32_t id = land.world.ships().back().id;
    sim::Fleet fleet(land.world, land.buildings, land.figures, land.rules);
    using Op = sim::RouteEdit::Op;
    sim::RouteEdit e{sim::kNoPlayer, id, Op::SetStop, 0, 0, sim::Target::city_of(0, 0)};
    REQUIRE(fleet.edit_route(e));
    e.op = Op::SetEntry;
    e.value = sim::RouteEntry{kWood, false, 30 * kTon};
    REQUIRE(fleet.edit_route(e));
    e = sim::RouteEdit{sim::kNoPlayer, id, Op::SetStop, 1, 0, sim::Target::city_of(0, 1)};
    REQUIRE(fleet.edit_route(e));
    e.op = Op::SetEntry;
    e.value = sim::RouteEntry{kWood, true, 30 * kTon};
    REQUIRE(fleet.edit_route(e));
    REQUIRE(fleet.edit_route(sim::RouteEdit{sim::kNoPlayer, id, Op::Start}));
    // At war with the computer (as every game starts): the cart loads at the nest, sells nothing.
    REQUIRE(land.world.diplomacy().hostile(0, 1));
    run(fleet, land.world, 60000);
    CHECK(east.goods[kWood] == 0);
    CHECK(land.world.players()[0].money == 10000);
    // At peace it sells at the computer's Kontor, though the pirates have no trade treaty.
    CHECK(!land.world.diplomacy().may_trade(0, 1));
    land.world.diplomacy().relation(0, 1).peace = sim::Treaty::Signed;
    land.world.diplomacy().relation(1, 0).peace = sim::Treaty::Signed;
    run(fleet, land.world, 60000);
    CHECK(east.goods[kWood] >= 30 * kTon);
    CHECK(land.world.players()[0].money >= 10000 + 300);
    // A cart takes no cannons, whatever the pirates' ships get.
    CHECK(land.world.ship(id)->cannons == 0);
}
