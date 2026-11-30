// SPDX-License-Identifier: GPL-3.0-or-later
// Houses: coverage by public buildings, growth, upgrade, downgrade, ruins.

#include <array>
#include <cstdint>
#include <set>
#include <utility>
#include <vector>

#include "../../engine/sim/src/ai/ai_stage.hpp"
#include "../test_framework.hpp"

#include "o1602/assets/cod_parser.hpp"
#include "o1602/assets/own_buildings.hpp"
#include "o1602/assets/resident_classes.hpp"
#include "o1602/sim/consumption.hpp"
#include "o1602/sim/houses.hpp"
#include "o1602/sim/world.hpp"

using namespace o1602;

namespace {

constexpr std::uint32_t kGround = 20101;
constexpr std::uint32_t kRoad = 20401;
constexpr std::uint32_t kPioneerHouse = 20605;
constexpr std::uint32_t kSettlerHouse = 20621;
constexpr std::uint32_t kMarket = 20809;
constexpr std::uint32_t kChapel = 20803;
constexpr std::uint32_t kRuin = 22601;

assets::BuildingTable make_buildings() {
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
        "  @Nummer: 5\n  Id: 20803\n  Kind: 14\n  Gfx: 40\n  Size: 2, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 18\n    Radius: 8\n    Kosten: 5\n    Arbeiter: 2\n  EndObj\n"
        "  @Nummer: 6\n  Id: 22601\n  Kind: 12\n  Gfx: 50\n  Size: 1, 1\n"
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

struct Town {
    assets::BuildingTable buildings = make_buildings();
    sim::World world;
    sim::IslandMap map{40, 30};

    Town() {
        for (std::int32_t y = 0; y < 30; ++y) {
            for (std::int32_t x = 0; x < 40; ++x) {
                REQUIRE(map.place(*buildings.by_id(y == 10 ? kRoad : kGround), x, y, 0, 0, 0, 0).ok());
            }
        }
    }
    void place(std::uint32_t id, std::int32_t x, std::int32_t y) {
        REQUIRE(map.place(*buildings.by_id(id), x, y, 0, 0, 0, 0).ok());
    }
    void finish(const std::vector<std::pair<std::int32_t, std::int32_t>>& productions) {
        REQUIRE(world.add_island(sim::WorldIsland{assets::IslandHeader{}, std::move(map), 0, 0}).ok());
        sim::City city;
        city.owner = 0;
        city.capacity = 30 * 32;
        city.inhabitants = {0, 0};
        city.satisfaction = {128, 128};
        city.tax_rate = {128, 128};
        world.add_city(city);
        std::vector<sim::Player> players(1);
        players[0].role = sim::PlayerRole::Human;
        world.set_players(players);
        for (const auto& [x, y] : productions) {
            sim::Production p;
            p.x = static_cast<std::uint16_t>(x);
            p.y = static_cast<std::uint16_t>(y);
            world.set_production(p);
        }
    }
    sim::House& add_house(std::uint16_t x, std::uint16_t y, std::uint8_t cls, std::uint32_t inhabitants64) {
        sim::House h;
        h.x = x;
        h.y = y;
        h.city = 0;
        h.resident_class = cls;
        h.inhabitants64 = inhabitants64;
        world.add_house(h);
        world.city(0, 0)->inhabitants[cls] += inhabitants64 >> 6;
        return *world.house(0, x, y);
    }
    std::uint32_t id(std::int32_t x, std::int32_t y) const {
        return buildings
            .by_sprite(world.islands()[0].map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).sprite)
            ->id;
    }
    /// Runs the house clocks for `seconds` of game time.
    std::vector<sim::HouseEvent> run(std::uint32_t seconds) {
        std::vector<sim::HouseEvent> events;
        for (std::uint32_t t = 0; t < seconds * 20; ++t) {
            sim::advance_houses(world, buildings, 50, &events);
            if (t % 200 == 199) {
                world.city(0, 0)->epoch = static_cast<std::uint8_t>((world.city(0, 0)->epoch + 1) & 7U);
            }
        }
        return events;
    }
};

}  // namespace

TEST_CASE("houses: coverage by market, chapel and their radius") {
    Town town;
    town.place(kMarket, 10, 11);  // 4 x 3: centre columns 11..12, row 12
    town.place(kChapel, 20, 11);  // 2 x 1, radius 8
    town.place(kPioneerHouse, 14, 13);
    town.place(kPioneerHouse, 30, 20);  // 18 columns from the market: outside
    town.finish({{10, 11}, {20, 11}});
    town.add_house(14, 13, 0, 64);
    town.add_house(30, 20, 0, 64);
    sim::update_services(town.world, town.buildings);
    const sim::House& near = *town.world.house(0, 14, 13);
    const sim::House& far = *town.world.house(0, 30, 20);
    CHECK(near.market);
    // Gaps 2 (columns 12 -> 14) and 1 (row 12 -> 13): round(0.375 * sqrt 5) = 1.
    CHECK(near.market_distance == 1);
    CHECK((near.services & sim::house_service::kKapelle) != 0);
    CHECK(near.services_complete);  // pioneers: a market is enough
    CHECK(!far.market);
    CHECK(far.market_distance == 6);
    CHECK((far.services & sim::house_service::kKapelle) == 0);
    CHECK(!far.services_complete);
    CHECK(sim::has_services(near, 1));  // market and chapel: settlers can live here
    CHECK(!sim::has_services(near, 2));
    // The house panel shows neither the market nor the chapel as missing.
    CHECK(sim::panel_services(near) == (sim::panel_service::kMarkt | sim::panel_service::kKapelle));
}

TEST_CASE("houses: the panel's icons translate the coverage bits") {
    namespace ps = sim::panel_service;
    namespace hs = sim::house_service;
    sim::House h;
    CHECK(sim::panel_services(h) == 0);
    // The settler house of the report: market and chapel in reach, nothing else.
    h.market = true;
    h.services = hs::kKapelle;
    CHECK(sim::panel_services(h) == (ps::kMarkt | ps::kKapelle));
    // A church stands in for a chapel, a college for a school.
    h.market = false;
    h.services = hs::kKirche | hs::kHochschule;
    CHECK(sim::panel_services(h) == (ps::kKirche | ps::kKapelle | ps::kHochschule | ps::kSchule));
    h.services = hs::kWirtshaus | hs::kSchule | hs::kBadehaus | hs::kTheater;
    CHECK(sim::panel_services(h) == (ps::kWirtshaus | ps::kSchule | ps::kBadehaus | ps::kTheater));
    // Plague, fire and the Kontor have no icon; a Kontor is no market.
    h.services = hs::kDisasterMask | hs::kKontor;
    CHECK(sim::panel_services(h) == 0);
    h.services = hs::kKlinik | hs::kGalgen | hs::kBrunnen;
    CHECK(sim::panel_services(h) == (ps::kKlinik | ps::kGalgen | ps::kBrunnen));
}

TEST_CASE("houses: growth rates like the original's tables") {
    sim::City city;
    city.satisfaction = {128, 128};
    city.food_ratio = 128;
    sim::House h;
    h.market = true;
    h.services_complete = true;
    h.market_distance = 0;
    CHECK(sim::growth_rate(city, h) == 160);  // T2[0]
    h.market_distance = 6;
    CHECK(sim::growth_rate(city, h) == 115);
    city.food_ratio = 100;  // nearly fed: stays
    CHECK(sim::growth_rate(city, h) == 0);
    // No market: settlers see satisfaction 0 and services missing.
    city.food_ratio = 128;
    h.resident_class = 1;
    h.market = false;
    h.services_complete = false;
    h.services = sim::house_service::kKontor;  // the Kontor still brings food
    CHECK(sim::growth_rate(city, h) == -226);  // 11 % per visit
    h.services = 0;                            // nothing at all
    CHECK(sim::growth_rate(city, h) == -514);
}

TEST_CASE("houses: services recomputed for some cities leave the others alone") {
    Town town;
    town.place(kMarket, 10, 11);
    town.place(kPioneerHouse, 14, 13);
    town.place(kPioneerHouse, 18, 13);
    town.finish({{10, 11}});
    town.add_house(14, 13, 0, 64);
    town.add_house(18, 13, 0, 64);
    town.world.house(0, 18, 13)->city = 1;  // a house the cells call city 0, kept apart
    sim::update_services(town.world, town.buildings, 0, std::set<std::uint8_t>{1});
    CHECK(!town.world.house(0, 14, 13)->market);  // city 0 not asked for: untouched
    CHECK(!town.world.house(0, 18, 13)->market);  // city 1 has no market
    sim::update_services(town.world, town.buildings, 0, std::set<std::uint8_t>{0});
    CHECK(town.world.house(0, 14, 13)->market);
    CHECK(town.world.house(0, 14, 13)->services_complete);
    CHECK(!town.world.house(0, 18, 13)->market);
    // The same as the whole island for the city asked for.
    sim::update_services(town.world, town.buildings, 0);
    CHECK(town.world.house(0, 14, 13)->market_distance == 1);
}

TEST_CASE("houses: a full house rises to the next class with building material") {
    Town town;
    town.place(kMarket, 10, 11);
    town.place(kChapel, 16, 11);
    town.place(kPioneerHouse, 14, 13);
    town.finish({{10, 11}, {16, 11}});
    sim::City& city = *town.world.city(0, 0);
    city.ensure_ware(24);
    city.goods[22] = 32;      // tools
    city.goods[23] = 3 * 32;  // wood
    town.add_house(14, 13, 0, 64);
    sim::update_services(town.world, town.buildings);
    const auto events = town.run(600);
    const sim::House& h = *town.world.house(0, 14, 13);
    CHECK(h.resident_class == 1);
    CHECK(town.id(14, 13) == kSettlerHouse);
    CHECK(h.inhabitants() >= 3);
    CHECK(city.inhabitants[0] == 0);
    CHECK(city.inhabitants[1] == h.inhabitants());
    CHECK(city.goods[22] == 0);  // paid
    CHECK(city.goods[23] == 0);
    REQUIRE(!events.empty());
    CHECK(events.front().kind == sim::HouseEvent::Kind::Upgraded);
}

TEST_CASE("houses: without material the house stays, without food it is abandoned") {
    Town town;
    town.place(kMarket, 10, 11);
    town.place(kChapel, 16, 11);
    town.place(kPioneerHouse, 14, 13);
    town.finish({{10, 11}, {16, 11}});
    town.add_house(14, 13, 0, 64);
    sim::update_services(town.world, town.buildings);
    town.run(600);
    CHECK(town.world.house(0, 14, 13)->resident_class == 0);
    CHECK(town.world.house(0, 14, 13)->inhabitants() == 2);  // full, clamped
    // Hunger: the house shrinks to nothing and turns into ruins.
    town.world.city(0, 0)->food_ratio = 0;
    const auto events = town.run(900);
    CHECK(town.world.house(0, 14, 13) == nullptr);
    CHECK(town.id(14, 13) == kRuin);
    CHECK(town.id(15, 14) == kRuin);
    CHECK(town.world.city(0, 0)->inhabitants[0] == 0);
    REQUIRE(!events.empty());
    CHECK(events.back().kind == sim::HouseEvent::Kind::Abandoned);
}

TEST_CASE("houses: settlers without a chapel fall back to pioneers") {
    Town town;
    town.place(kMarket, 10, 11);
    town.place(kSettlerHouse, 14, 13);
    town.finish({{10, 11}});
    town.add_house(14, 13, 1, 6 * 64);
    sim::update_services(town.world, town.buildings);
    const auto events = town.run(900);
    const sim::House* h = town.world.house(0, 14, 13);
    REQUIRE(h != nullptr);
    CHECK(h->resident_class == 0);
    CHECK(town.id(14, 13) == kPioneerHouse);
    bool downgraded = false;
    for (const auto& e : events) {
        downgraded |= e.kind == sim::HouseEvent::Kind::Downgraded;
    }
    CHECK(downgraded);
}

TEST_CASE("einwohner: residents plus the workers of the city's buildings, for one city as for all") {
    // The top bar counted the residents only and showed 150 where the player status, the city
    // window and the population message counted 210 (calls the same).
    Town town;
    town.place(kMarket, 10, 11);
    town.place(kChapel, 16, 11);
    town.finish({{10, 11}, {16, 11}});
    sim::City other;
    other.index = 1;
    other.owner = 0;
    town.world.add_city(other);
    sim::City& city = *town.world.city(0, 0);
    city.inhabitants = {100, 50};
    const std::vector<std::uint32_t> all = sim::city_workers(town.world, town.buildings);
    REQUIRE(all.size() == 2);
    CHECK(all[0] == 6);
    CHECK(all[1] == 0);
    CHECK(sim::city_workers(town.world, town.buildings, city) == 6);
    CHECK(sim::city_workers(town.world, town.buildings, *town.world.city(0, 1)) == 0);
    CHECK(sim::city_einwohner(city, sim::city_workers(town.world, town.buildings, city)) == 156);
    // A switched-off building keeps its workers.
    town.world.productions()[0].enabled = false;
    CHECK(sim::city_workers(town.world, town.buildings, city) == 6);
}

TEST_CASE("money: taxes and running costs") {
    Town town;
    town.place(kMarket, 10, 11);
    town.place(kChapel, 16, 11);
    town.finish({{10, 11}, {16, 11}});
    sim::City& city = *town.world.city(0, 0);
    city.inhabitants = {10, 20};
    // K = trunc(1.4 * 16 / 3) = 7, trunc(1.6 * 16 / 3) = 8: 7 * 10 * 6 / 32 + 8 * 20 * 6 / 32 = 13 + 30.
    CHECK(sim::tax_income(city, town.buildings) == 43);
    city.tax_rate = {64, 192};
    CHECK(sim::tax_income(city, town.buildings) == 13 * 64 / 128 + 30 * 192 / 128);
    // Market 10 and chapel 5 while switched on; the market switched off costs 5.
    CHECK(sim::running_costs(town.world, town.buildings)[0] == 15);
    town.world.productions()[0].enabled = false;
    CHECK(sim::running_costs(town.world, town.buildings)[0] == 10);
    // One city alone, as the Kontor page asks (FB-4), gives the same figure.
    CHECK(sim::running_cost(town.world, town.buildings, city) == 10);
    const sim::City stranger = city;
    CHECK(sim::running_cost(town.world, town.buildings, stranger) == 0);
}

TEST_CASE("world: cities are found by island and number after adding, removing and replacing (TB-21)") {
    sim::World world;
    for (const auto& [island, index] : {std::pair{3, 1}, std::pair{0, 2}, std::pair{3, 0}, std::pair{1, 0}}) {
        sim::City c;
        c.island = static_cast<std::uint16_t>(island);
        c.index = static_cast<std::uint8_t>(index);
        c.owner = static_cast<sim::PlayerId>(island);
        world.add_city(c);
    }
    const auto found = [&](std::uint16_t island, std::uint8_t index) {
        const sim::City* c = std::as_const(world).city(island, index);
        return c != nullptr && c->island == island && c->index == index;
    };
    CHECK(found(3, 1));
    CHECK(found(0, 2));
    CHECK(found(3, 0));
    CHECK(found(1, 0));
    CHECK(!found(3, 2));
    CHECK(!found(2, 0));
    world.remove_city(3, 1);
    CHECK(!found(3, 1));
    CHECK(found(3, 0));
    CHECK(found(1, 0));
    CHECK(world.city(1, 0) == &world.cities()[2]);
    std::vector<sim::City> loaded(1);
    loaded[0].island = 7;
    loaded[0].index = 4;
    world.set_cities(loaded);
    CHECK(found(7, 4));
    CHECK(!found(0, 2));
}

TEST_CASE("houses: the panel's required buildings come from the needs of each class (MD-2)") {
    // The original of the original.
    constexpr std::array<std::uint32_t, 5> kOriginal{0x01, 0x03, 0x0F, 0x3D, 0xF9};
    static_assert(kOriginal.size() == sim::kResidentClasses);
    for (std::uint8_t c = 0; c < kOriginal.size(); ++c) {
        CHECK(sim::required_panel_services(c) == kOriginal[c]);
    }
    CHECK(sim::required_panel_services(5) == 0);
}

TEST_CASE("game data: ware groups and unlock levels are tables (MD-3, MD-8)") {
    CHECK(sim::ware_group(sim::ware::kNone) == sim::WareGroup::None);
    CHECK(sim::ware_group(sim::ware::kAll) == sim::WareGroup::None);
    CHECK(sim::ware_group(sim::ware::kOre) == sim::WareGroup::Trade);
    CHECK(sim::ware_group(sim::ware::kBricks) == sim::WareGroup::Trade);
    CHECK(sim::ware_group(sim::ware::kFirstSoldier) == sim::WareGroup::Soldier);
    CHECK(sim::ware_group(sim::ware::kLastSoldier) == sim::WareGroup::Soldier);
    CHECK(sim::ware_group(sim::ware::kCornField) == sim::WareGroup::Field);
    CHECK(sim::ware_group(sim::ware::kTreasure) == sim::WareGroup::Field);
    CHECK(sim::ware_group(59) == sim::WareGroup::None);
    CHECK(sim::ware_group(1000) == sim::WareGroup::None);

    // Levels by bit n - 1; the fleets grow at 2D, 3C, 4B and 5A as in the original.
    sim::Player p;
    CHECK(p.unlocked(sim::infra::kNone));
    CHECK(!p.unlocked(sim::infra::kLevel2A));
    CHECK(p.ship_step() == 0);
    p.infra_mask = 1U << (sim::infra::kLevel2D - 1);
    CHECK(p.ship_step() == 1);
    p.infra_mask |= 1U << (sim::infra::kLevel4B - 1);
    CHECK(p.ship_step() == 3);
    p.infra_mask = 1U << (sim::infra::kLevel5B - 1);
    CHECK(p.unlocked(sim::infra::kLevel5B));
    CHECK(!p.unlocked(sim::infra::kMaxLevel + 1));
    CHECK(sim::infra::ware_level(sim::ware::kJewellery) == sim::infra::kLevel4A);
    CHECK(sim::infra::ware_level(sim::ware::kCloth) == sim::infra::kNone);
}

TEST_CASE("houses: a public building of a kind of its own gives its service, which a class may need") {
    Town town;
    std::vector<std::string> warnings;
    const std::string_view file =
        "[court]\nlike = \"anno1602:20803\"\ngfx = 500\nservice = true\n"
        "[shrine]\nlike = \"anno1602:20803\"\n";
    std::vector<std::string> services;
    assets::own_services(services, "rome", file, warnings);
    REQUIRE(services == std::vector<std::string>{"rome:court"});
    std::vector<assets::OwnBuilding> own;
    assets::apply_own_buildings_file(town.buildings, own, "rome", file, warnings, {}, {}, {}, {}, nullptr, {}, {},
                                     services);
    REQUIRE(warnings.empty());
    REQUIRE(own.size() == 2);
    const assets::BuildingType& court = *town.buildings.by_id(own[0].number);
    CHECK(court.own_service == assets::public_building::own(0));
    CHECK(town.buildings.by_id(own[1].number)->own_service == 0);  // a chapel as the original's

    // Settlers need a market and the court.
    std::vector<assets::ResidentClass> classes = town.buildings.resident_classes();
    REQUIRE(assets::apply_classes_file(classes, "rome", "[\"anno1602:settlers\"]\npublic = \"market, rome:court\"\n",
                                       warnings, {}, services));
    REQUIRE(warnings.empty());
    const std::vector<assets::ServiceBits> needs = {assets::public_building::kMarket, assets::public_building::own(0)};
    CHECK(classes[1].public_needs == needs);
    town.buildings.set_resident_classes(classes);

    town.place(kMarket, 10, 11);
    town.place(own[0].number, 20, 11);
    town.place(kPioneerHouse, 14, 13);
    town.place(kPioneerHouse, 30, 25);  // out of the court's reach
    town.finish({{10, 11}, {20, 11}});
    town.add_house(14, 13, 0, 64);
    town.add_house(30, 25, 0, 64);
    sim::update_services(town.world, town.buildings);
    const sim::House& near = *town.world.house(0, 14, 13);
    const sim::House& far = *town.world.house(0, 30, 25);
    CHECK((near.services & assets::public_building::own(0)) != 0);
    CHECK((near.services & sim::house_service::kKapelle) == 0);  // its own kind, not the chapel's
    CHECK(sim::has_services(near, town.buildings, 1));
    CHECK(!sim::has_services(far, town.buildings, 1));

    // Fifty kinds of their own fit a game, one more does not.
    std::vector<std::string> more;
    for (std::size_t i = 1; i < assets::kMaxOwnServices; ++i) {
        more.push_back("p:kind" + std::to_string(i));
    }
    assets::own_services(more, "rome", file, warnings);
    CHECK(more.size() == assets::kMaxOwnServices);
    CHECK(warnings.empty());
    more.push_back("p:kind0");
    assets::own_services(more, "other", "[temple]\nlike = \"anno1602:chapel\"\nservice = true\n", warnings);
    CHECK(more.size() == assets::kMaxOwnServices + 1);
    CHECK(warnings.size() == 1);
}

TEST_CASE("houses: the growth rate from its inputs is the house's own, whatever city and house give") {
    sim::City city;
    city.satisfaction = {128, 128};
    sim::House h;
    for (const std::uint8_t cls : {std::uint8_t{0}, std::uint8_t{1}}) {
        for (const bool market : {false, true}) {
            for (const std::uint16_t services :
                 {std::uint16_t{0}, sim::house_service::kKontor, std::uint16_t{1}, std::uint16_t{2}}) {
                for (const std::uint8_t food :
                     {std::uint8_t{0}, std::uint8_t{60}, std::uint8_t{88}, std::uint8_t{127}, std::uint8_t{128}}) {
                    for (const std::uint8_t sat :
                         {std::uint8_t{0}, std::uint8_t{50}, std::uint8_t{108}, std::uint8_t{128}}) {
                        for (const std::uint8_t dist : {std::uint8_t{0}, std::uint8_t{3}, std::uint8_t{6}}) {
                            for (const std::uint8_t fires : {std::uint8_t{0}, std::uint8_t{1}}) {
                                h.resident_class = cls;
                                h.market = market;
                                h.services = services;
                                h.services_complete = market;
                                h.market_distance = dist;
                                city.food_ratio = food;
                                city.satisfaction[cls] = sat;
                                city.disasters = fires;
                                // The inputs as a human reads them in the city's and the house's window.
                                sim::GrowthInputs in;
                                in.satisfaction = market || cls == 0 ? sat : 0;
                                in.food = market || (services & sim::house_service::kKontor) != 0 ? food : 0;
                                in.market_distance = dist;
                                in.services_complete = market;
                                in.disaster = static_cast<std::uint8_t>(services & sim::house_service::kDisasterMask);
                                in.city_disasters = fires != 0;
                                CHECK(sim::growth_rate(in) == sim::growth_rate(city, h));
                            }
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("houses: a house's projection is where its visits take it, growing and shrinking") {
    Town town;
    town.place(kMarket, 10, 11);
    town.place(kChapel, 16, 11);
    town.place(kSettlerHouse, 14, 13);
    town.finish({{10, 11}, {16, 11}});
    town.world.city(0, 0)->food_ratio = 128;
    town.add_house(14, 13, 1, 64);
    sim::update_services(town.world, town.buildings);
    const std::uint32_t cap = town.buildings.resident_classes()[1].max_per_house * 64;
    const auto project = [&](std::uint64_t ms) {
        const sim::House& h = *town.world.house(0, 14, 13);
        const std::size_t g = h.timer_group % sim::HouseClocks::kGroups;
        return sim::project_house(sim::growth_inputs(*town.world.city(0, 0), h), h.inhabitants64, cap,
                                  static_cast<std::uint32_t>(g), town.world.house_clocks().time_ms[g], ms);
    };
    REQUIRE(sim::growth_rate(*town.world.city(0, 0), *town.world.house(0, 14, 13)) > 0);
    // Growing: 10 minutes, then 30 more, up to the room of the class (settlers: no class above).
    for (const std::uint32_t minutes : {10U, 30U}) {
        const std::uint32_t expected = project(minutes * 60'000ULL);
        town.run(minutes * 60);
        CHECK(town.world.house(0, 14, 13)->inhabitants64 == expected);
    }
    CHECK(town.world.house(0, 14, 13)->inhabitants64 == cap);
    // Shrinking without enough food, for a few minutes while the house stays a settlers' one.
    town.world.city(0, 0)->food_ratio = 80;
    REQUIRE(sim::growth_rate(*town.world.city(0, 0), *town.world.house(0, 14, 13)) < 0);
    const std::uint32_t expected = project(60'000);
    town.run(60);
    REQUIRE(town.world.house(0, 14, 13) != nullptr);
    CHECK(town.world.house(0, 14, 13)->inhabitants64 == expected);
    CHECK(expected < cap);
}

TEST_CASE("houses: the visits of a timer group are those its clock ticks") {
    CHECK(sim::house_visits(0, sim::house_group_period_ms(0), 60'000) == 4);
    CHECK(sim::house_visits(14'999, sim::house_group_period_ms(0), 1) == 1);
    CHECK(sim::house_visits(0, sim::house_group_period_ms(15), 60'000) == 3);  // 15.96 s
    CHECK(sim::house_visits(0, sim::house_group_period_ms(0), 14'999) == 0);
    // A house at rate 0 keeps its people, an empty one stays empty.
    sim::GrowthInputs still;
    still.food = 100;
    still.satisfaction = 128;
    still.services_complete = true;
    CHECK(sim::growth_rate(still) == 0);
    CHECK(sim::project_house(still, 100, 384, 0, 0, 600'000) == 100);
    CHECK(sim::grown_inhabitants64(63, -10, 384) == 0);
    CHECK(sim::grown_inhabitants64(63, 0, 384) == 63);
}

TEST_CASE("houses: reaches() says which houses a building's radius covers, as update_services does") {
    Town town;
    town.place(kChapel, 16, 11);
    std::vector<std::pair<std::uint16_t, std::uint16_t>> spots;
    for (std::uint16_t y = 0; y + 1 < 30; y += 2) {
        for (std::uint16_t x = 0; x + 1 < 40; x += 2) {
            if (y != 10) {  // rows 10 and 11 hold the road and the chapel
                spots.emplace_back(x, y);
            }
        }
    }
    for (const auto& [x, y] : spots) {
        town.place(kPioneerHouse, x, y);
    }
    town.finish({{16, 11}});
    for (const auto& [x, y] : spots) {
        town.add_house(x, y, 0, 64);
    }
    sim::update_services(town.world, town.buildings);
    const assets::BuildingType& chapel = *town.buildings.by_id(kChapel);
    std::size_t in_reach = 0;
    for (const auto& [x, y] : spots) {
        const bool reached = sim::reaches(16, 11, chapel.size_x, chapel.size_y, chapel.radius, x, y, 2, 2);
        CHECK(((town.world.house(0, x, y)->services & sim::house_service::kKapelle) != 0) == reached);
        in_reach += reached ? 1U : 0U;
    }
    CHECK(in_reach > 0);
    CHECK(in_reach < spots.size());
    CHECK(sim::service_of(chapel) == sim::house_service::kKapelle);
    CHECK(sim::service_of(*town.buildings.by_id(kMarket)) == 0);  // sets House::market instead
}

TEST_CASE("houses: a full house rises exactly when rises() says, over every input of its ascent") {
    const assets::BuildingTable table = make_buildings();
    const auto& classes = table.resident_classes();
    for (std::size_t c = 0; c + 1 < classes.size(); ++c) {
        const auto cls = static_cast<std::uint8_t>(c);
        const auto next = static_cast<std::uint8_t>(c + 1);
        std::uint32_t risen = 0;
        for (std::uint32_t combo = 0; combo < 32; ++combo) {
            const bool food = (combo & 1U) != 0;
            const bool satisfied = (combo & 2U) != 0;
            const bool chapel = (combo & 4U) != 0;
            const bool materials = (combo & 8U) != 0;
            const bool lock = (combo & 16U) != 0;
            Town town;
            const assets::BuildingType& house = *town.buildings.first_house(cls);
            const assets::BuildingType& target = *town.buildings.first_house(next);
            town.place(kMarket, 10, 11);
            if (chapel) {
                town.place(kChapel, 16, 11);
            }
            town.place(house.id, 14, 13);
            std::vector<std::pair<std::int32_t, std::int32_t>> productions{{10, 11}};
            if (chapel) {
                productions.emplace_back(16, 11);
            }
            town.finish(productions);
            sim::City& city = *town.world.city(0, 0);
            city.food_ratio = food ? assets::kFullSupply : assets::kFullSupply - 1;
            city.satisfaction[next] = satisfied ? assets::kFullSupply : assets::kFullSupply - 1;
            city.material_lock = lock;
            for (const auto& [ware, amount] : town.buildings.ware_costs(target)) {
                city.ensure_ware(ware);
                city.goods[ware] = materials ? amount : 0;
            }
            const std::uint32_t room = town.buildings.resident_classes()[cls].max_per_house * 64U;
            sim::House& h = town.add_house(14, 13, cls, room);
            sim::update_services(town.world, town.buildings);
            CHECK(sim::materials_available(city, town.buildings, target) == materials);
            const bool grows = sim::growth_rate(city, h) > 0;
            const bool expected = sim::rises(
                sim::AscentInputs{grows ? room + 1 : room, room, true, city.food_ratio, city.satisfaction[next],
                                  sim::has_services(h, town.buildings, next), lock, materials});
            town.run(120);
            CHECK((town.world.house(0, 14, 13)->resident_class == next) == expected);
            risen += expected ? 1U : 0U;
        }
        CHECK(risen == 1);  // all inputs given, and only then
    }
}

TEST_CASE("houses: the computer's next stage misses nothing exactly when rises() lets a full house rise (P3.1)") {
    const assets::BuildingTable table = make_buildings();
    const auto& classes = table.resident_classes();
    for (std::size_t c = 0; c + 1 < classes.size(); ++c) {
        const auto cls = static_cast<std::uint8_t>(c);
        const auto next = static_cast<std::uint8_t>(c + 1);
        for (std::uint32_t combo = 0; combo < 32; ++combo) {
            const bool food = (combo & 1U) != 0;
            const bool satisfied = (combo & 2U) != 0;
            const bool chapel = (combo & 4U) != 0;
            const bool materials = (combo & 8U) != 0;
            const bool lock = (combo & 16U) != 0;
            Town town;
            const assets::BuildingType& house = *town.buildings.first_house(cls);
            const assets::BuildingType& target = *town.buildings.first_house(next);
            town.place(kMarket, 10, 11);
            if (chapel) {
                town.place(kChapel, 16, 11);
            }
            town.place(house.id, 14, 13);
            std::vector<std::pair<std::int32_t, std::int32_t>> productions{{10, 11}};
            if (chapel) {
                productions.emplace_back(16, 11);
            }
            town.finish(productions);
            sim::City& city = *town.world.city(0, 0);
            city.food_ratio = food ? assets::kFullSupply : assets::kFullSupply - 1;
            city.satisfaction[next] = satisfied ? assets::kFullSupply : assets::kFullSupply - 1;
            city.material_lock = lock;
            for (const auto& [ware, amount] : town.buildings.ware_costs(target)) {
                city.ensure_ware(ware);
                city.goods[ware] = materials ? amount : 0;
            }
            const std::uint32_t room = classes[cls].max_per_house * 64U;
            sim::House& h = town.add_house(14, 13, cls, room);
            sim::update_services(town.world, town.buildings);
            const sim::ai::NextStage s = sim::ai::next_stage(town.world.houses(), town.buildings, city);
            CHECK(s.cls == cls);
            CHECK(!s.top);
            CHECK(s.full == 1);
            // P3.3: asked for a class explicitly, the stage of that class's houses: none of a class
            // the city has no houses of.
            CHECK(sim::ai::next_stage(town.world.houses(), town.buildings, city, cls).full == 1);
            if (cls != 0) {
                const auto under = static_cast<std::uint8_t>(cls - 1);
                const sim::ai::NextStage u = sim::ai::next_stage(town.world.houses(), town.buildings, city, under);
                CHECK(u.cls == under);
                CHECK(u.houses == 0);
            }
            const bool rises =
                sim::rises(sim::AscentInputs{room + 1, room, true, city.food_ratio, city.satisfaction[next],
                                             sim::has_services(h, town.buildings, next), lock, materials});
            CHECK((s.missing() == 0) == rises);
            CHECK((s.lacks == 0) == s.services);
            const auto needs = sim::class_needs(town.buildings, next);
            REQUIRE(s.reached.size() == needs.size());
            for (std::size_t i = 0; i < needs.size(); ++i) {
                // The market reaches the house, the chapel when it was placed, nothing else.
                const bool in_reach = needs[i] == 0 || (needs[i] & assets::public_building::kMarket) != 0 ||
                                      (chapel && (needs[i] & sim::house_service::kKapelle) != 0);
                CHECK(s.reached[i] == (in_reach ? 1U : 0U));
            }
        }
    }
}

TEST_CASE("houses: a shrinking house falls exactly when falls() says, over every input of its descent") {
    const assets::BuildingTable table = make_buildings();
    const auto& classes = table.resident_classes();
    for (std::size_t c = 1; c < classes.size(); ++c) {
        const auto cls = static_cast<std::uint8_t>(c);
        const auto below = static_cast<std::uint8_t>(c - 1);
        std::uint32_t fallen = 0;
        for (std::uint32_t combo = 0; combo < 8; ++combo) {
            const bool chapel = (combo & 1U) != 0;
            const bool content = (combo & 2U) != 0;
            const bool few = (combo & 4U) != 0;
            Town town;
            town.place(kMarket, 10, 11);
            if (chapel) {
                town.place(kChapel, 16, 11);
            }
            town.place(town.buildings.first_house(cls)->id, 14, 13);
            std::vector<std::pair<std::int32_t, std::int32_t>> productions{{10, 11}};
            if (chapel) {
                productions.emplace_back(16, 11);
            }
            town.finish(productions);
            sim::City& city = *town.world.city(0, 0);
            city.food_ratio = 0;  // shrinking
            city.satisfaction[cls] = content ? sim::kContentSatisfaction : sim::kContentSatisfaction - 1;
            const std::uint32_t room = town.buildings.resident_classes()[cls].max_per_house * 64U;
            const std::uint32_t room_below = town.buildings.resident_classes()[below].max_per_house * 64U;
            const std::uint32_t start = few ? room_below : room;
            sim::House& h = town.add_house(14, 13, cls, start);
            sim::update_services(town.world, town.buildings);
            const std::int32_t rate = sim::growth_rate(city, h);
            REQUIRE(rate < 0);
            const std::uint32_t after = sim::grown_inhabitants64(start, rate, room);
            const bool expected =
                sim::falls(sim::DescentInputs{cls, after, room_below, h.services_complete, city.satisfaction[cls]});
            // Up to the first visit: the house shrinks once, and falls or stays.
            for (std::uint32_t t = 0; t < 20 * 60; ++t) {
                sim::advance_houses(town.world, town.buildings, 50, nullptr);
                const sim::House* now = town.world.house(0, 14, 13);
                if (now == nullptr || now->inhabitants64 != start || now->resident_class != cls) {
                    break;
                }
            }
            const sim::House* now = town.world.house(0, 14, 13);
            REQUIRE(now != nullptr);
            CHECK(now->inhabitants64 == after);
            CHECK((now->resident_class == below) == expected);
            fallen += expected ? 1U : 0U;
        }
        CHECK(fallen == 3);  // few enough, and without the chapel or contentment
    }
}

TEST_CASE("houses: the materials of an ascent are the build cost the table lists, ware by ware") {
    Town town;
    town.finish({});
    sim::City& city = *town.world.city(0, 0);
    const assets::BuildingType& target = *town.buildings.first_house(1);
    for (const auto& [ware, amount] : town.buildings.ware_costs(target)) {
        city.ensure_ware(ware);
        city.goods[ware] = amount;
    }
    CHECK(sim::materials_available(city, town.buildings, target));
    for (const auto& [ware, amount] : town.buildings.ware_costs(target)) {
        if (amount == 0) {
            continue;
        }
        city.goods[ware] = amount - 1;
        CHECK(!sim::materials_available(city, town.buildings, target));
        city.goods[ware] = amount;
    }
}
