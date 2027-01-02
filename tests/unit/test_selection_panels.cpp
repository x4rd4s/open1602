// SPDX-License-Identifier: GPL-3.0-or-later
// The windows of what the player selects (BT-2) without the original data: a folder with the files
// an installation needs and synthetic layouts with one gadget per Id the windows know, a world with
// workshops, a chapel, a house and a Kontor of the local and another player, ships and cities.

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "../test_framework.hpp"
#include "names.hpp"
#include "selection_panels.hpp"

#include "o1602/assets/cod_parser.hpp"
#include "o1602/assets/gad.hpp"
#include "o1602/assets/game_directory.hpp"
#include "o1602/assets/own_figures.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/render/banner.hpp"
#include "o1602/render/combat_effects.hpp"
#include "o1602/sim/mission.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/world.hpp"
#include "o1602/ui/localization.hpp"
#include "o1602/ui/package_icons.hpp"
#include "o1602/ui/text_caret.hpp"
#include "o1602/ui/unit_selection.hpp"

using namespace o1602;
using app::NumberPrompt;
using app::NumberWindow;
using app::PanelContext;
using app::Selection;
using app::SelectionPanel;
using app::SelectionPanels;

namespace {

constexpr std::array<const ui::Font*, ui::kFontSlots> kNoFonts = {nullptr, nullptr, nullptr};
constexpr sim::PlayerId kLocal = 0;
constexpr sim::PlayerId kOther = 1;
constexpr std::uint32_t kBakery = 20503;
constexpr std::int32_t kStop = 37009;
constexpr std::int32_t kPickup = 37010;
constexpr std::int32_t kCostValue = 37006;
constexpr std::uint32_t kChapel = 20809;  // DIVERS, second in the build menu
constexpr std::uint32_t kKontor = 22101;
constexpr std::uint32_t kHouse = 20001;
constexpr std::uint32_t kYard = 22111;
constexpr std::uint32_t kCastle = 22521;
constexpr std::int32_t kInfraIcon = 62021;

/// A layout with these gadget Ids, each a text box of its own place (`graphic` a sprite).
std::string gad(const std::vector<std::int32_t>& ids, std::int32_t graphic = 0) {
    std::string out = "Objekt: GADGET\n";
    for (std::size_t i = 0; i < ids.size(); ++i) {
        out += "  @Nummer: " + std::to_string(i) + "\n  Id: " + std::to_string(ids[i]) +
               "\n  Kind: " + (ids[i] == graphic ? "2" : "6") +
               "\n  Pos: " + std::to_string(static_cast<int>(i % 20) * 30) + ", " +
               std::to_string(100 + static_cast<int>(i / 20) * 20) + "\n  Size: 20, 10\n";
    }
    return out + "EndObj\n";
}

void write(const std::filesystem::path& file, const std::string& text) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

/// An installation with the PROD (37002..37041), SHIPLIST (61002..61063), STADTLST (63002..63063),
/// SIEDLER (36002..36100), WERFT (39002..39042), BAUSHIP (60002..60052), MILITAR (40002..40130),
/// STADT (43002..43030), KONTOR (34002..34081), LAGER (44002..44171), SKSHIP (51002..51100),
/// MKSHIP (50002..50040), SKSOLDAT (65002..65030), MKSOLDAT (52002..52040), VERTRAG (56001..56070),
/// TRIBUT (64001..64030), INFRA (62002..62021), HANDEL (53002..53100) and the ship window's (SHIP,
/// TRANSFER, TRADE, ROUTE, PIRAT, PIRATORD, TRADER) layouts and the GAME and
/// DIVERS texts the windows show. With `route_row`, ROUTE.GAD has the gadgets of all four stops
/// and MUSIK.GAD its list arrows: the route editor gets Open1602's row below the stops.
struct Game {
    std::filesystem::path root;
    std::optional<assets::GameDirectory> dir;
    assets::TextTable texts;

    explicit Game(const std::string& name, bool route_row = false) {
        root = test::temp_path(name);
        std::filesystem::remove_all(root);
        for (const char* file : {"haeuser.cod", "figuren.cod", "toolgfx/stadtfld.col", "gfx/stadtfld.bsh"}) {
            write(root / file, "");
        }
        std::vector<std::int32_t> ids;
        for (std::int32_t id = 37002; id <= 37041; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "PROD.GAD", gad(ids));
        write(root / "GADDATA" / "PLANTAGE.GAD", gad({41002}));
        ids.clear();
        for (std::int32_t id = 61002; id <= 61063; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "SHIPLIST.GAD", gad(ids));
        ids.clear();
        for (std::int32_t id = 63002; id <= 63063; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "STADTLST.GAD", gad(ids));
        ids.clear();
        for (std::int32_t id = 36002; id <= 36100; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "SIEDLER.GAD", gad(ids));
        ids.clear();
        for (std::int32_t id = 39002; id <= 39042; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "WERFT.GAD", gad(ids, 39015));  // 39015: the ship being built
        ids.clear();
        for (std::int32_t id = 60002; id <= 60052; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "BAUSHIP.GAD", gad(ids));
        ids.clear();
        for (std::int32_t id = 40002; id <= 40130; ++id) {
            ids.push_back(id);
        }
        // 40009, the train button, a picture.
        std::string militar = gad(ids, 40009);
        for (std::int32_t id = 40051; id <= 40059; ++id) {  // the units' health bars
            const std::string kind = "Id: " + std::to_string(id) + "\n  Kind: ";
            militar.replace(militar.find(kind) + kind.size(), 1, "9");
        }
        write(root / "GADDATA" / "MILITAR.GAD", militar);
        ids.clear();
        for (std::int32_t id = 43002; id <= 43030; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "STADT.GAD", gad(ids));
        ids.clear();
        for (std::int32_t id = 34002; id <= 34081; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "KONTOR.GAD", gad(ids));
        ids.clear();
        for (std::int32_t id = 44002; id <= 44171; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "LAGER.GAD", gad(ids));
        ids.clear();
        for (std::int32_t id = 51002; id <= 51100; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "SKSHIP.GAD", "GFXKAMPF = 513\n" + gad(ids));
        ids.clear();
        for (std::int32_t id = 50002; id <= 50040; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "MKSHIP.GAD", "GFXKAMPF = 513\n" + gad(ids));
        ids.clear();
        for (std::int32_t id = 65002; id <= 65030; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "SKSOLDAT.GAD", gad(ids));
        ids.clear();
        for (std::int32_t id = 52002; id <= 52040; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "MKSOLDAT.GAD", gad(ids));
        ids.clear();
        for (std::int32_t id = 56001; id <= 56070; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "VERTRAG.GAD", gad(ids));
        ids.clear();
        for (std::int32_t id = 64001; id <= 64030; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "TRIBUT.GAD", gad(ids));
        // The ship's window and its pages.
        const auto range = [&](const char* file, std::int32_t first, std::int32_t last) {
            ids.clear();
            for (std::int32_t id = first; id <= last; ++id) {
                ids.push_back(id);
            }
            write(root / "GADDATA" / file, gad(ids));
        };
        range("SHIP.GAD", 38001, 38111);
        range("TRANSFER.GAD", 45002, 45160);
        range("TRADE.GAD", 33002, 33060);
        range("ROUTE.GAD", 58001, route_row ? 58260 : 58100);
        if (route_row) {
            range("MUSIK.GAD", 49002, 49012);
        }
        range("PIRAT.GAD", 54002, 54010);
        range("PIRATORD.GAD", 55002, 55045);
        range("TRADER.GAD", 59001, 59094);
        ids.clear();
        for (std::int32_t id = 62002; id <= 62021; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "INFRA.GAD", gad(ids, kInfraIcon));
        ids.clear();
        for (std::int32_t id = 53002; id <= 53100; ++id) {
            ids.push_back(id);
        }
        write(root / "GADDATA" / "HANDEL.GAD", gad(ids));
        auto opened = assets::GameDirectory::open(root);
        REQUIRE(opened.ok());
        dir = std::move(opened).value();
        std::string game = "[GAME]\n";
        for (int i = 0; i < 60; ++i) {
            game += i == 18   ? "Betriebskosten\n"
                    : i == 48 ? "%d%%\n"
                    : i == 49 ? "%dt\n"
                              : "Text " + std::to_string(i) + "\n";
        }
        game += "[DIVERS]\n";
        for (int i = 0; i < 16; ++i) {
            game += "Divers " + std::to_string(i) + "\n";
        }
        texts = assets::TextTable::parse(game);
    }
    ~Game() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;
};

/// A bakery (HANDWERK) with running costs 25 at work and 10 at rest, a chapel with 8, a Kontor and
/// a house of the first class (tax 1.5), a small shipyard (three tiles wide, costs 30 and 12) and a
/// castle with three training places; the Kontor sells four wares and buys two.
assets::BuildingTable make_buildings() {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}, {"BGRUPPE", 5}};
    const auto doc = assets::cod::parse(
        "Objekt: BGRUPPE\n"
        "  Nummer: 0\n  Prozent: 50\n  Maxwohn: 2\n  Steuer: 1.5\n"
        "EndObj\n"
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20503\n  Gfx: 0\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Maxlager: 4\n    Ware: 10\n    Rohstoff: 5\n"
        "    Rohmenge: 1\n    Prodmenge: 1\n    Interval: 20\n    Kosten: 25, 10\n  EndObj\n"
        "EndObj\n"
        "Objekt: HAUS\n"
        "  @Nummer: 1\n  Id: 20809\n  Gfx: 100\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 18\n    Kosten: 8\n  EndObj\n"
        "EndObj\n"
        "Objekt: HAUS\n"
        "  @Nummer: 2\n  Id: 22101\n  Gfx: 200\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 8\n    Maxware: 4, 2\n  EndObj\n"
        "EndObj\n"
        "Objekt: HAUS\n"
        "  @Nummer: 3\n  Id: 20001\n  Gfx: 300\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n    BGruppe: 0\n  EndObj\n"
        "EndObj\n"
        "Objekt: HAUS\n"
        "  @Nummer: 4\n  Id: 22111\n  Gfx: 400\n  Size: 3, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 14\n    Rohstoff: 4\n    Workstoff: 9\n    Rohmenge: 2\n"
        "    Workmenge: 1\n    Kosten: 30, 12\n  EndObj\n"
        "EndObj\n"
        "Objekt: HAUS\n"
        "  @Nummer: 5\n  Id: 22521\n  Gfx: 500\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 15\n    Maxware: 3\n  EndObj\n"
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// One island with a bakery of the local player at (2, 2) and one of another player at (6, 2), a
/// chapel, a house, a shipyard, a castle and a Kontor of the local player at (9, 2), (9, 5), (1, 5),
/// (10, 6) and (4, 0) in its city 3 and a Kontor of the other at (6, 5) in its city 4 (the tests
/// add the cities they need).
struct Town {
    assets::BuildingTable buildings = make_buildings();
    assets::FigureTable figures;
    sim::World world{40, 40};

    Town() {
        sim::IslandMap map(12, 8);
        REQUIRE(map.place(*buildings.by_id(kBakery), 2, 2, 0, 0, kLocal).ok());
        REQUIRE(map.place(*buildings.by_id(kBakery), 6, 2, 0, 0, kOther).ok());
        REQUIRE(map.place(*buildings.by_id(kChapel), 9, 2, 0, 0, kLocal, 3).ok());
        REQUIRE(map.place(*buildings.by_id(kKontor), 6, 5, 0, 0, kOther, 4).ok());
        REQUIRE(map.place(*buildings.by_id(kHouse), 9, 5, 0, 0, kLocal, 3).ok());
        REQUIRE(map.place(*buildings.by_id(kYard), 1, 5, 0, 0, kLocal, 3).ok());
        REQUIRE(map.place(*buildings.by_id(kCastle), 10, 6, 0, 0, kLocal, 3).ok());
        REQUIRE(map.place(*buildings.by_id(kKontor), 4, 0, 0, 0, kLocal, 3).ok());
        sim::WorldIsland island{assets::IslandHeader{}, std::move(map), 4, 4};
        island.header.width = 12;
        island.header.height = 8;
        REQUIRE(world.add_island(std::move(island)).ok());
        world.set_players(std::vector<sim::Player>(2));
        for (const std::uint16_t x : {std::uint16_t{2}, std::uint16_t{6}}) {
            sim::Production p;
            p.island = 0;
            p.x = x;
            p.y = 2;
            p.enabled = true;
            world.set_production(p);
        }
        sim::House house;
        house.x = 9;
        house.y = 5;
        house.city = 3;
        house.inhabitants64 = 2 * 64;
        world.add_house(house);
        sim::CostBuilding yard;
        yard.x = 1;
        yard.y = 5;
        yard.wood = 3 * 32;
        yard.cloth = 32;
        world.add_cost_building(yard);
        sim::CostBuilding castle;
        castle.kind = sim::CostBuilding::Kind::Castle;
        castle.x = 10;
        castle.y = 6;
        castle.weapons = {2 * 32, 0, 32};
        world.add_cost_building(castle);
    }
};

Selection bakery_at(std::uint16_t x) {
    Selection s;
    s.kind = Selection::Kind::Building;
    s.island = 0;
    s.x = x;
    s.y = 2;
    return s;
}

std::vector<std::string> texts(SelectionPanel& panel) {
    std::vector<std::string> out;
    for (const ui::DrawItem& d : panel.panel().draw(kNoFonts)) {
        if (d.kind == ui::DrawItem::Kind::Text && !d.text.empty()) {
            out.push_back(d.text);
        }
    }
    return out;
}

/// Whether gadget `id` of the window shown answers the mouse (hidden ones do not).
bool answers(SelectionPanel& p, std::int32_t id) {
    const auto at = p.panel().position(id);
    REQUIRE(at.has_value());
    (void)p.panel().mouse((*at)[0] + 5, (*at)[1] + 5, false);
    return p.panel().hovered() == std::optional<std::int32_t>(id);
}

}  // namespace

TEST_CASE("selection panels: an own workshop opens the production window with its running cost") {
    Game g("o1602-test-selection-prod");
    Town t;
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    SelectionPanel* p = panels.panel_for(bakery_at(2), c);
    REQUIRE(p != nullptr);
    p->refresh(bakery_at(2), c);
    const auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Betriebskosten") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "25") != shown.end());
    CHECK(!p->panel().selected(kStop));
    // Another player's workshop has no window.
    CHECK(panels.panel_for(bakery_at(6), c) == nullptr);
}

TEST_CASE("selection panels: the production window's buttons stop the workshop and keep the carts away") {
    Game g("o1602-test-selection-prod-click");
    Town t;
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    SelectionPanel* p = panels.panel_for(bakery_at(2), c);
    REQUIRE(p != nullptr);
    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kStop}, bakery_at(2), c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kPickup}, bakery_at(2), c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Pressed, kStop}, bakery_at(2), c, out);  // only clicks count
    REQUIRE(out.size() == 2);
    const auto* stop = std::get_if<sim::ProductionSwitch>(&out[0]);
    REQUIRE(stop != nullptr);
    CHECK(stop->op == sim::ProductionSwitch::Op::Enable);
    CHECK(!stop->on);
    CHECK(stop->player == kLocal);
    CHECK(stop->x == 2);
    CHECK(stop->y == 2);
    const auto* pickup = std::get_if<sim::ProductionSwitch>(&out[1]);
    REQUIRE(pickup != nullptr);
    CHECK(pickup->op == sim::ProductionSwitch::Op::Pickup);
    CHECK(!pickup->on);

    // Run by the game, the window shows the stopped workshop and its cost at rest.
    simulation.execute(out[0]);
    p->refresh(bakery_at(2), c);
    CHECK(p->panel().selected(kStop));
    const auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "10") != shown.end());
    CHECK(p->help(kCostValue, bakery_at(2), c) == std::nullopt);
}

TEST_CASE("selection panels: Shift on the stop button switches all own workshops of the type on the island") {
    Game g("o1602-test-selection-prod-shift");
    Town t;
    const auto add = [&](std::uint16_t island, std::uint16_t x, std::uint16_t y, bool enabled) {
        sim::Production p;
        p.island = island;
        p.x = x;
        p.y = y;
        p.enabled = enabled;
        t.world.set_production(p);
    };
    // Beside the bakeries at (2, 2) and, another player's, (6, 2): one more own that already
    // rests, an own chapel and an own bakery on a second island.
    REQUIRE(t.world.island(0).map.place(*t.buildings.by_id(kBakery), 0, 0, 0, 0, kLocal).ok());
    sim::IslandMap map(4, 4);
    REQUIRE(map.place(*t.buildings.by_id(kBakery), 0, 0, 0, 0, kLocal).ok());
    sim::WorldIsland second{assets::IslandHeader{}, std::move(map), 24, 24};
    second.header.width = 4;
    second.header.height = 4;
    REQUIRE(t.world.add_island(std::move(second)).ok());
    add(0, 0, 0, false);
    add(0, 9, 2, true);
    add(1, 0, 0, true);
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    c.shift = true;
    SelectionPanel* p = panels.panel_for(bakery_at(2), c);
    REQUIRE(p != nullptr);
    const auto enabled = [&](std::uint16_t island, std::uint16_t x, std::uint16_t y) {
        const sim::Production* at = simulation.world().production(island, x, y);
        REQUIRE(at != nullptr);
        return at->enabled;
    };
    // The clicked one gives the direction: the first click stops all, the second, made before the
    // first was carried out, starts all, also the one that rested before.
    std::vector<sim::Command> stop;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kStop}, bakery_at(2), c, stop);
    std::vector<sim::Command> start;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kStop}, bakery_at(2), c, start);
    CHECK(stop.size() == 2);
    CHECK(start.size() == 2);
    for (const bool on : {false, true}) {
        for (const sim::Command& command : on ? start : stop) {
            simulation.execute(command);
        }
        CHECK(enabled(0, 2, 2) == on);
        CHECK(enabled(0, 0, 0) == on);
        CHECK(enabled(0, 6, 2));
        CHECK(enabled(0, 9, 2));
        CHECK(enabled(1, 0, 0));
    }
    // The carts' button stays the clicked building's alone.
    std::vector<sim::Command> pickup;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kPickup}, bakery_at(2), c, pickup);
    CHECK(pickup.size() == 1);
}

namespace {

constexpr std::int32_t kListHeading = 61002;
constexpr std::int32_t kListPageDown = 61005;
constexpr std::int32_t kListPageUp = 61006;
constexpr std::int32_t kListName = 61031;

/// Fifteen ships of the local player named "Ship 14" down to "Ship 0", one sinking, one foreign.
void add_ships(sim::World& world) {
    for (std::uint32_t k = 0; k < 15; ++k) {
        world.add_ship(sim::make_ship("Ship " + std::to_string(14 - k), 20 + k, 2, 0, kLocal, 2));
    }
    sim::Ship sinking = sim::make_ship("Sinking", 20, 30, 0, kLocal, 2);
    sinking.sinking = true;
    world.add_ship(sinking);
    world.add_ship(sim::make_ship("Foreign", 25, 30, 0, kOther, 2));
}

}  // namespace

TEST_CASE("selection panels: a farm's window plants its fields with a button, as the key does") {
    Game g("o1602-test-selection-plant");
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    // Ground, the grain field of the build menu growing and ripe, a grain farm and a hunter.
    auto table = assets::BuildingTable::from_cod(assets::cod::parse(
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Kind: 11\n  Gfx: 0\n  Size: 1, 1\n"
        "  @Nummer: 1\n  Id: 21301\n  Kind: 10\n  Gfx: 1\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n    Interval: 300\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Money: 5\n  EndObj\n"
        "  @Nummer: 2\n  Id: 21302\n  Kind: 10\n  Gfx: 9\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 9\n    Ware: 46\n  EndObj\n"
        "  @Nummer: 3\n  Id: 20599\n  Kind: 14\n  Gfx: 20\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 6\n    Rohstoff: 46\n    Radius: 1\n  EndObj\n"
        "  @Nummer: 4\n  Id: 20596\n  Kind: 14\n  Gfx: 30\n  Size: 1, 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 2\n    Ware: 11\n    Rohstoff: 54\n    Radius: 1\n  EndObj\n"
        "EndObj\n",
        types));
    REQUIRE(table.ok());
    const assets::BuildingTable buildings = std::move(table).value();
    const assets::FigureTable figures;
    sim::World world{40, 40};
    sim::IslandMap map(12, 8);
    for (std::int32_t y = 0; y < 8; ++y) {
        for (std::int32_t x = 0; x < 12; ++x) {
            const std::uint32_t id = y != 2 ? 20101U : x == 2 ? 20599U : x == 8 ? 20596U : 20101U;
            REQUIRE(map.place(*buildings.by_id(id), x, y, 0, 0, kLocal, 3).ok());
        }
    }
    sim::WorldIsland island{assets::IslandHeader{}, std::move(map), 4, 4};
    island.header.fertility = 0xFFFFFFFFU;
    REQUIRE(world.add_island(std::move(island)).ok());
    std::vector<sim::Player> players(2);
    players[kLocal].role = sim::PlayerRole::Human;
    players[kLocal].money = 1000;
    world.set_players(players);
    sim::City city;
    city.island = 0;
    city.index = 3;
    city.owner = kLocal;
    world.add_city(city);
    for (const std::uint16_t x : {std::uint16_t{2}, std::uint16_t{8}}) {
        sim::Production p;
        p.x = x;
        p.y = 2;
        world.set_production(p);
    }
    sim::Simulation simulation(world, buildings, figures);
    SelectionPanels panels(*g.dir);
    PanelContext c{simulation, buildings, figures, &g.texts, kLocal};
    c.plant_key = [] { return std::string("F"); };

    constexpr std::int32_t kPlant = 41101;
    SelectionPanel* p = panels.panel_for(bakery_at(2), c);
    REQUIRE(p != nullptr);
    p->refresh(bakery_at(2), c);
    CHECK(answers(*p, kPlant));
    const auto help = p->help(kPlant, bakery_at(2), c);
    REQUIRE(help.has_value());
    CHECK(*help == "Plant all fields (F): 8 fields, 40 gold");
    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kPlant}, bakery_at(2), c, out);
    REQUIRE(out.size() == 1);
    CHECK(std::holds_alternative<sim::BuildOrder>(out[0]));

    // All planted: once counted again the button is faded and says why; a click orders nothing.
    simulation.execute(out[0]);
    const auto faded = [&] {
        const auto items = p->panel().draw(kNoFonts);
        return std::count_if(items.begin(), items.end(), [](const ui::DrawItem& d) { return d.faded; });
    };
    CHECK(faded() == 0);
    c.now_ms = 600;
    p->refresh(bakery_at(2), c);
    CHECK(faded() == 2);  // the field and the plus on it
    CHECK(p->help(kPlant, bakery_at(2), c) == std::optional<std::string>("Plant all fields (F): no room left"));
    out.clear();
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kPlant}, bakery_at(2), c, out);
    CHECK(out.empty());

    // A hunter has no fields: no button.
    REQUIRE(panels.panel_for(bakery_at(8), c) == p);
    p->refresh(bakery_at(8), c);
    CHECK(!answers(*p, kPlant));
    CHECK(p->help(kPlant, bakery_at(8), c) == std::nullopt);
}

TEST_CASE("selection panels: the ship list shows the own ships 13 a page, ordered on a click on the heading") {
    Game g("o1602-test-selection-shiplist");
    Town t;
    add_ships(t.world);
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    Selection list;
    list.kind = Selection::Kind::ShipList;
    SelectionPanel* p = panels.panel_for(list, c);
    REQUIRE(p != nullptr);
    p->opened();
    p->refresh(list, c);
    auto shown = texts(*p);
    // The table's order: the first ship added first; neither the sinking nor the foreign ship.
    CHECK(std::find(shown.begin(), shown.end(), "Ship 14") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Ship 2") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Ship 1") == shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Sinking") == shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Foreign") == shown.end());
    CHECK(std::any_of(shown.begin(), shown.end(),
                      [](const std::string& s) { return s.find("(15)") != std::string::npos; }));

    // The next page has the last two; the wheel goes back row by row.
    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kListPageDown}, list, c, out);
    p->refresh(list, c);
    shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Ship 1") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Ship 0") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Ship 14") == shown.end());
    CHECK(p->wheel(1));
    p->refresh(list, c);
    shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Ship 2") != shown.end());
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kListPageUp}, list, c, out);

    // A click on the heading orders by name: "Ship 0" first, and a click on it selects that ship.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kListHeading}, list, c, out);
    p->refresh(list, c);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kListName}, list, c, out);
    const auto request = p->take_request();
    REQUIRE(request.has_value());
    CHECK(request->kind == SelectionPanel::Request::Kind::SelectShip);
    const sim::Ship* first = t.world.ship(request->ship);
    REQUIRE(first != nullptr);
    CHECK(first->name == "Ship 0");
    CHECK(!p->take_request().has_value());
    CHECK(out.empty());  // the list sends no commands
}

TEST_CASE("selection panels: the city list shows the own cities, not those without a trade treaty") {
    Game g("o1602-test-selection-citylist");
    Town t;
    const auto city = [&](std::uint8_t index, sim::PlayerId owner, const char* name, bool warehouse) {
        sim::City c;
        c.island = 0;
        c.index = index;
        c.owner = owner;
        c.name = name;
        if (warehouse) {
            c.warehouse_x = 3;
            c.warehouse_y = 1;
        }
        c.inhabitants = {std::string_view(name) == "Alpha" ? 50U : 10U, 5U};
        t.world.add_city(c);
    };
    city(0, kLocal, "Zeta", true);
    city(1, kLocal, "Alpha", false);
    city(2, kOther, "Other", true);
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    Selection list;
    list.kind = Selection::Kind::CityList;
    SelectionPanel* p = panels.panel_for(list, c);
    REQUIRE(p != nullptr);
    p->opened();
    p->refresh(list, c);
    const auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Zeta") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Alpha") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Other") == shown.end());
    // Each with its inhabitants, workers included, as the city window counts them.
    for (const std::uint8_t index : {std::uint8_t{0}, std::uint8_t{1}}) {
        const sim::City& own = *t.world.city(0, index);
        const std::uint32_t people = sim::city_einwohner(own, sim::city_workers(t.world, t.buildings, own));
        CHECK(std::find(shown.begin(), shown.end(), std::to_string(people)) != shown.end());
    }

    // In the table's order Zeta comes first; a click on it goes to its warehouse on the world map.
    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 63031}, list, c, out);
    auto request = p->take_request();
    REQUIRE(request.has_value());
    CHECK(request->kind == SelectionPanel::Request::Kind::Centre);
    CHECK(request->x == 4 + 3);
    CHECK(request->y == 4 + 1);
    // Ordered by name, Alpha comes first; without a warehouse it is the island's middle.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 63002}, list, c, out);
    p->refresh(list, c);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 63031}, list, c, out);
    request = p->take_request();
    REQUIRE(request.has_value());
    CHECK(request->x == 4 + 6);
    CHECK(request->y == 4 + 4);
    // Own first: both are the player's, so the table's order, Zeta first.
    const auto first_row_x = [&]() {
        p->refresh(list, c);
        p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 63031}, list, c, out);
        const auto q = p->take_request();
        REQUIRE(q.has_value());
        return q->x;
    };
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 63002}, list, c, out);
    CHECK(first_row_x() == 4 + 3);
    // Largest first: Alpha with 55 inhabitants before Zeta with 15.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 63002}, list, c, out);
    CHECK(first_row_x() == 4 + 6);
    // And back to the table's order.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 63002}, list, c, out);
    CHECK(first_row_x() == 4 + 3);
}

namespace {

void add_city(sim::World& world, std::uint8_t index, sim::PlayerId owner, const char* name) {
    sim::City c;
    c.island = 0;
    c.index = index;
    c.owner = owner;
    c.name = name;
    world.add_city(c);
}

Selection building(std::uint16_t x, std::uint16_t y) {
    Selection s = bakery_at(x);
    s.y = y;
    return s;
}

}  // namespace

TEST_CASE("selection panels: a public building shows its city, name, running cost and build menu icon") {
    Game g("o1602-test-selection-infra");
    Town t;
    add_city(t.world, 3, kLocal, "Haven");
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    const Selection chapel = building(9, 2);
    SelectionPanel* p = panels.panel_for(chapel, c);
    REQUIRE(p != nullptr);
    p->refresh(chapel, c);
    const auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Haven") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Divers 1") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Betriebskosten") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "8") != shown.end());
    // The icon: GFXBAUHAUS (81 without the constant) + the DIVERS icons from 71 + its place 1.
    const auto items = p->panel().draw(kNoFonts);
    CHECK(std::any_of(items.begin(), items.end(), [](const ui::DrawItem& d) {
        return d.kind == ui::DrawItem::Kind::Sprite && d.gfx == 81 + 71 + 1;
    }));
    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 62004}, chapel, c, out);
    CHECK(out.empty());
}

TEST_CASE("selection panels: a foreign Kontor opens its trade lists only with a trade treaty") {
    Game g("o1602-test-selection-handel");
    Town t;
    add_city(t.world, 4, kOther, "Elsewhere");
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    const Selection kontor = building(6, 5);
    // Foreign buildings other than Kontor and market have no window, nor has the Kontor without a
    // trade treaty.
    CHECK(panels.panel_for(bakery_at(6), c) == nullptr);
    CHECK(panels.panel_for(kontor, c) == nullptr);

    t.world.diplomacy().relation(kLocal, kOther).trade = sim::Treaty::Signed;
    t.world.diplomacy().relation(kOther, kLocal).trade = sim::Treaty::Signed;
    SelectionPanel* p = panels.panel_for(kontor, c);
    REQUIRE(p != nullptr);
    p->refresh(kontor, c);
    const auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Elsewhere") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Text 35") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Text 36") != shown.end());
}

TEST_CASE("selection panels: a house shows its class and city taxes, its buttons change the tax rate") {
    Game g("o1602-test-selection-siedler");
    Town t;
    sim::City haven;
    haven.island = 0;
    haven.index = 3;
    haven.owner = kLocal;
    haven.name = "Haven";
    haven.inhabitants = {40};
    haven.tax_rate = {128};
    t.world.add_city(haven);
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    const Selection house = building(9, 5);
    SelectionPanel* p = panels.panel_for(house, c);
    REQUIRE(p != nullptr);
    p->refresh(house, c);
    const auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Haven") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Text 3") != shown.end());  // the class's name
    CHECK(std::find(shown.begin(), shown.end(), "40") != shown.end());      // its inhabitants in the city
    // Taxes per minute: trunc(1.5 * 16 / 3) = 8, 8 * 40 * 6 / 32 = 60 at the normal rate.
    CHECK(std::find(shown.begin(), shown.end(), "60") != shown.end());

    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 36006}, house, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 36005}, house, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 36013}, house, c, out);  // no button
    REQUIRE(out.size() == 2);
    const auto* up = std::get_if<sim::CityOrder>(&out[0]);
    REQUIRE(up != nullptr);
    CHECK(up->op == sim::CityOrder::Op::TaxRate);
    CHECK(up->player == kLocal);
    CHECK(up->city == 3);
    CHECK(up->resident_class == 0);
    CHECK(up->rate == 132);
    const auto* down = std::get_if<sim::CityOrder>(&out[1]);
    REQUIRE(down != nullptr);
    CHECK(down->rate == 124);

    // Run by the game, the higher rate brings more: 60 * 132 / 128.
    simulation.execute(out[0]);
    p->refresh(house, c);
    const auto after = texts(*p);
    CHECK(std::find(after.begin(), after.end(), std::to_string(60 * 132 / 128)) != after.end());
}

TEST_CASE("selection panels: the house window puts a long inhabitant count above the class name") {
    // The older layout: the count right-aligned so that it ends left of the portrait, from five
    // digits on running out of the panel. It moves onto its own line above the class name.
    const std::string older =
        "Objekt: GADGET\n"
        "  @Nummer: 0\n  Id: 36013\n  Kind: 7\n  Pos: 15, 440\n  Size: 40, 20\n"
        "  Posoffs: 35, 20\n"
        "  @Nummer: 1\n  Id: 36014\n  Kind: 5\n  Pos: 120, 440\n  Size: 100, 20\n"
        "  Posoffs: 0, 20\n"
        "EndObj\n";
    assets::GadgetLayout layout = assets::parse_gad(older);
    app::fit_class_count(layout);
    const assets::Gadget* count = layout.find(36013);
    REQUIRE(count != nullptr);
    CHECK(count->kind == assets::GadgetKind::TextLeft);
    CHECK(count->pos[0] == 120);
    CHECK(count->pos[1] == 418);
    CHECK(count->size[0] == 100);
    CHECK(count->size[1] == 20);
    CHECK(count->offset[0] == 0);
    CHECK(count->offset[1] == 20);
    const assets::Gadget* name = layout.find(36014);
    REQUIRE(name != nullptr);
    CHECK(name->pos[0] == 120);
    CHECK(name->pos[1] == 440);

    // A layout that already has the count left-aligned (or elsewhere) stays as it is.
    assets::GadgetLayout placed = layout;
    placed.gadgets[*placed.index_of(36013)].pos = {130, 410};
    app::fit_class_count(placed);
    CHECK(placed.find(36013)->pos[0] == 130);
    CHECK(placed.find(36013)->pos[1] == 410);

    // Without the class name there is nothing to line the count up with.
    assets::GadgetLayout alone = assets::parse_gad(
        "Objekt: GADGET\n  @Nummer: 0\n  Id: 36013\n  Kind: 7\n  Pos: 15, 440\n  Size: 40, 20\nEndObj\n");
    app::fit_class_count(alone);
    CHECK(alone.find(36013)->kind == assets::GadgetKind::TextRight);
    CHECK(alone.find(36013)->pos[0] == 15);
    CHECK(alone.find(36013)->pos[1] == 440);
}

TEST_CASE("selection panels: the shipyard window orders a ship of the types a small yard builds") {
    Game g("o1602-test-selection-werft");
    Town t;
    add_city(t.world, 3, kLocal, "Haven");
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    const Selection yard = building(1, 5);
    SelectionPanel* p = panels.panel_for(yard, c);
    REQUIRE(p != nullptr);
    p->refresh(yard, c);
    auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Haven") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "30") != shown.end());  // running cost at work
    CHECK(std::find(shown.begin(), shown.end(), "3t") != shown.end());  // wood in the yard
    CHECK(std::find(shown.begin(), shown.end(), "1t") != shown.end());  // cloth
    CHECK(!p->panel().selected(39018));

    // "Order" opens the type choice; a small yard has no big types: a pick of HANDEL2 falls back to
    // HANDEL1, KRIEG1 stays.
    std::vector<sim::Command> out;
    const ui::Panel* yard_page = &p->panel();
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 39016}, yard, c, out);
    CHECK(&p->panel() != yard_page);
    const auto laid_out = p->panel().layout().find(60003)->pos;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 60004}, yard, c, out);
    p->refresh(yard, c);
    CHECK(p->panel().selected(60003));
    // The small types moved to the middle: the click area with the picture.
    const auto moved = p->panel().position(60003);
    REQUIRE(moved.has_value());
    CHECK((*moved)[0] == laid_out[0] + 40);
    CHECK((*moved)[1] == laid_out[1]);
    CHECK(p->panel().layout().find(60003)->offset[0] == 0);
    CHECK(!p->panel().selected(60004));
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 60005}, yard, c, out);
    p->refresh(yard, c);
    CHECK(p->panel().selected(60005));
    shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Haven") != shown.end());
    CHECK(out.empty());
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 60022}, yard, c, out);
    REQUIRE(out.size() == 1);
    const auto* build = std::get_if<sim::ShipyardOrder>(&out[0]);
    REQUIRE(build != nullptr);
    CHECK(build->op == sim::ShipyardOrder::Op::Build);
    CHECK(build->ship_type == 2);
    CHECK(build->player == kLocal);
    CHECK(build->x == 1);
    CHECK(build->y == 5);
    CHECK(&p->panel() == yard_page);  // back on the yard's page

    // Escape leaves the type choice too; the stop button switches the yard off.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 39016}, yard, c, out);
    CHECK(p->back());
    CHECK(!p->back());
    out.clear();
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 39018}, yard, c, out);
    REQUIRE(out.size() == 1);
    const auto* stop = std::get_if<sim::ShipyardOrder>(&out[0]);
    REQUIRE(stop != nullptr);
    CHECK(stop->op == sim::ShipyardOrder::Op::Enable);
    CHECK(!stop->on);
    simulation.execute(out[0]);
    p->refresh(yard, c);
    CHECK(p->panel().selected(39018));
    shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "12") != shown.end());  // running cost at rest
}

TEST_CASE("selection panels: the shipyard centres the ship being built in its box, as the original") {
    Game g("o1602-test-selection-werft-centre");
    Town t;
    add_city(t.world, 3, kLocal, "Haven");
    t.world.cost_buildings()[0].order = 3;  // the large warship, wider and higher than the box
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    c.sprite_size = [](std::int32_t, std::int32_t gfx) {
        return gfx == 3 ? std::optional(std::make_pair(224, 163)) : std::nullopt;
    };
    const Selection yard = building(1, 5);
    SelectionPanel* p = panels.panel_for(yard, c);
    REQUIRE(p != nullptr);
    p->refresh(yard, c);
    const auto pos = p->panel().position(39015);
    REQUIRE(pos.has_value());
    const auto items = p->panel().draw(kNoFonts);
    const auto ship = std::find_if(items.begin(), items.end(), [](const ui::DrawItem& i) {
        return i.kind == ui::DrawItem::Kind::Sprite && i.gfx == 3;
    });
    REQUIRE(ship != items.end());
    // Box 20 x 10: (20 - 224) / 2 and (10 - 163) / 2, rounded towards zero.
    CHECK(ship->x == (*pos)[0] - 102);
    CHECK(ship->y == (*pos)[1] - 76);
}

TEST_CASE("selection panels: a second click on a ship type picks a ship of a package of that type") {
    Game g("o1602-test-selection-werft-cog");
    Town t;
    add_city(t.world, 3, kLocal, "Haven");
    // A cog of a package beside the small trade ship (type 0).
    assets::FigureType cog;
    cog.defined = true;
    const std::array<assets::FigureType, 2> cog_and_wreck{cog, cog};
    const auto number = t.figures.add_ship(cog_and_wreck, 0);
    REQUIRE(number.ok());
    std::vector<assets::OwnShip> ships(1);
    ships[0].id = "fleet:cog";
    ships[0].figure = *number;
    ships[0].names.push_back({"en", "Cog"});
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    c.own_ships = ships;
    const Selection yard = building(1, 5);
    SelectionPanel* p = panels.panel_for(yard, c);
    REQUIRE(p != nullptr);
    p->refresh(yard, c);

    std::vector<sim::Command> out;
    const auto order = [&](std::initializer_list<std::int32_t> types) {
        out.clear();
        p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 39016}, yard, c, out);
        for (const std::int32_t id : types) {
            p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, id}, yard, c, out);
            p->refresh(yard, c);
        }
        p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 60022}, yard, c, out);
        REQUIRE(out.size() == 1);
        const auto* build = std::get_if<sim::ShipyardOrder>(&out[0]);
        REQUIRE(build != nullptr);
        CHECK(build->op == sim::ShipyardOrder::Op::Build);
        return *build;
    };
    // The first type is picked when the choice opens: a click on it again picks the cog.
    auto build = order({60003});
    CHECK(build.ship_type == 0);
    CHECK(build.figure == *number);
    // Once more: after the last ship of a package the original's again.
    build = order({60003, 60003});
    CHECK(build.ship_type == 0);
    CHECK(build.figure == 0);
    // Another type forgets the cog.
    build = order({60003, 60005});
    CHECK(build.ship_type == 2);
    CHECK(build.figure == 0);
}

TEST_CASE("selection panels: the castle window recruits, shows the training and sends the unit out") {
    Game g("o1602-test-selection-militar");
    Town t;
    add_city(t.world, 3, kLocal, "Haven");
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    const Selection castle = building(10, 6);
    SelectionPanel* p = panels.panel_for(castle, c);
    REQUIRE(p != nullptr);
    p->refresh(castle, c);
    auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Haven") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "2t") != shown.end());  // swords in store
    CHECK(std::find(shown.begin(), shown.end(), "1t") != shown.end());  // cannons

    // Recruiting: the first place, the unit of the owner's colour; nothing else sends a command.
    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 40022}, castle, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 40009}, castle, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Pressed, 40009}, castle, c, out);
    REQUIRE(out.size() == 1);
    const auto* recruit = std::get_if<sim::CastleOrder>(&out[0]);
    REQUIRE(recruit != nullptr);
    CHECK(recruit->op == sim::CastleOrder::Op::Recruit);
    CHECK(recruit->slot == 0);
    CHECK(recruit->player == kLocal);
    CHECK(recruit->x == 10);
    CHECK(recruit->y == 6);

    // A unit half trained in the second place: its progress in tenths; chosen, it can be given up
    // or sent to a spot picked on the map.
    sim::CastleSlot first;
    first.figure = recruit->figure;
    first.progress = 320;
    first.armed = true;
    sim::CastleSlot second;
    second.figure = recruit->figure;
    second.progress = 160;
    t.world.cost_buildings()[1].slots = {first, second};
    p->refresh(castle, c);
    shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "10") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "5") != shown.end());
    // The health bar is orange while the unit waits for its weapons, the layout's colour once armed.
    const auto bar_colour = [&](std::int32_t id) {
        const auto at = p->panel().position(id);
        REQUIRE(at.has_value());
        for (const ui::DrawItem& d : p->panel().draw(kNoFonts)) {
            if (d.kind == ui::DrawItem::Kind::Fill && d.x == (*at)[0] && d.w == 20) {
                return d.colour;
            }
        }
        return -1;
    };
    CHECK(bar_colour(40051) == 0);
    CHECK(bar_colour(40052) == 119);
    t.world.cost_buildings()[1].slots[1].armed = true;
    p->refresh(castle, c);
    CHECK(bar_colour(40052) == 0);
    out.clear();
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 40092}, castle, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 40003}, castle, c, out);
    REQUIRE(out.size() == 1);
    const auto* cancel = std::get_if<sim::CastleOrder>(&out[0]);
    REQUIRE(cancel != nullptr);
    CHECK(cancel->op == sim::CastleOrder::Op::Cancel);
    CHECK(cancel->slot == 1);
    out.clear();
    CHECK(!p->picking());
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 40004}, castle, c, out);
    CHECK(p->picking());
    CHECK(p->back());
    CHECK(!p->picking());
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 40004}, castle, c, out);
    p->picked(3, 4, castle, c, out);
    CHECK(!p->picking());
    REQUIRE(out.size() == 1);
    const auto* release = std::get_if<sim::CastleOrder>(&out[0]);
    REQUIRE(release != nullptr);
    CHECK(release->op == sim::CastleOrder::Op::Release);
    CHECK(release->slot == 1);
    CHECK(release->spot == sim::Target::spot(7, 9));

    // With Shift on the arrow (or at the pick) every trained unit goes (Open1602); the help says so.
    out.clear();
    PanelContext shifted = c;
    shifted.shift = true;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 40004}, castle, shifted, out);
    p->picked(3, 4, castle, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 40004}, castle, c, out);
    p->picked(3, 4, castle, shifted, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 40004}, castle, c, out);
    p->picked(3, 4, castle, c, out);
    REQUIRE(out.size() == 3);
    CHECK(std::get<sim::CastleOrder>(out[0]).op == sim::CastleOrder::Op::ReleaseAll);
    CHECK(std::get<sim::CastleOrder>(out[0]).spot == sim::Target::spot(7, 9));
    CHECK(std::get<sim::CastleOrder>(out[1]).op == sim::CastleOrder::Op::ReleaseAll);
    CHECK(std::get<sim::CastleOrder>(out[2]).op == sim::CastleOrder::Op::Release);
    const auto arrow = p->help(40004, castle, c);
    REQUIRE(arrow);
    CHECK(arrow->find("Shift+click") != std::string::npos);
}

TEST_CASE("selection panels: the own Kontor shows the city, edits its trade list and opens the stock") {
    Game g("o1602-test-selection-stadt");
    Town t;
    constexpr std::uint8_t kSold = sim::ware::kFirstTrade + 3;
    constexpr std::uint8_t kAdded = sim::ware::kFirstTrade + 1;
    sim::City haven;
    haven.island = 0;
    haven.index = 3;
    haven.owner = kLocal;
    haven.name = "Haven";
    haven.warehouse_x = 4;
    haven.warehouse_y = 0;
    haven.capacity = 30 * 32;
    haven.trade.resize(sim::ware::kLastTrade + 1);
    haven.trade[kSold].sell = true;
    haven.trade[kSold].sell_price = sim::base_price(kSold) / 2;
    t.world.add_city(haven);
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    Selection kontor = building(4, 0);
    kontor.serial = 1;
    SelectionPanel* p = panels.panel_for(kontor, c);
    REQUIRE(p != nullptr);
    p->refresh(kontor, c);
    auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Haven") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Text 15") != shown.end());  // inhabitants

    // The material lock is a command; the sell list a page of its own.
    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 43025}, kontor, c, out);
    REQUIRE(out.size() == 1);
    const auto* lock = std::get_if<sim::CityOrder>(&out[0]);
    REQUIRE(lock != nullptr);
    CHECK(lock->op == sim::CityOrder::Op::MaterialLock);
    CHECK(lock->on);
    CHECK(lock->city == 3);
    out.clear();
    const ui::Panel* city_page = &p->panel();
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 43003}, kontor, c, out);
    CHECK(&p->panel() != city_page);
    p->refresh(kontor, c);
    shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), std::to_string(sim::base_price(kSold) / 2)) != shown.end());

    // The price buttons and the stop button change the chosen ware.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 34023}, kontor, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 34016}, kontor, c, out);
    REQUIRE(out.size() == 2);
    const auto* up = std::get_if<sim::TradeSetting>(&out[0]);
    REQUIRE(up != nullptr);
    CHECK(up->ware == kSold);
    CHECK(up->mode == sim::TradeSetting::Mode::Sell);
    CHECK(up->price == std::optional<std::uint16_t>(static_cast<std::uint16_t>(sim::base_price(kSold) / 2 + 1)));
    const auto* stop = std::get_if<sim::TradeSetting>(&out[1]);
    REQUIRE(stop != nullptr);
    CHECK(stop->mode == sim::TradeSetting::Mode::None);
    out.clear();

    // The controller steps between the places of the list; LB and RB set the price of the ware chosen, by
    // a twentieth of its range, the triggers its limit by 5 t.
    CHECK(p->pad_page() != 0);
    CHECK(p->pad_target(p->pad_start()));
    CHECK(!p->pad_target(34002));  // the name
    CHECK(!p->pad_target(34005));  // the limit's slider
    (void)p->pad_turn_group(true, kontor, c, out);
    REQUIRE(t.world.city(0, 3) != nullptr);
    t.world.city(0, 3)->capacity = 30 * 32;
    t.world.city(0, 3)->trade[kSold].keep = 0;
    p->pad_turn(true, kontor, c, out);
    p->pad_turn(false, kontor, c, out);  // none already
    REQUIRE(out.size() == 2);
    const auto* dearer = std::get_if<sim::TradeSetting>(&out[0]);
    REQUIRE(dearer != nullptr);
    CHECK(dearer->ware == kSold);
    REQUIRE(dearer->price.has_value());
    CHECK(*dearer->price > sim::base_price(kSold) / 2);
    CHECK(*dearer->price <= sim::base_price(kSold));
    const auto* keep = std::get_if<sim::TradeSetting>(&out[1]);
    REQUIRE(keep != nullptr);
    CHECK(keep->amount == std::optional<std::uint32_t>(5 * 32));
    out.clear();

    // The limit as a number: a click asks for it.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 34902}, kontor, c, out);
    const auto number = p->take_request();
    REQUIRE((number.has_value() && number->number.has_value()));
    CHECK(number->number->most == 30);
    const sim::Command typed = number->number->order(7);
    REQUIRE(std::get_if<sim::TradeSetting>(&typed) != nullptr);
    CHECK(std::get<sim::TradeSetting>(typed).amount == std::optional<std::uint32_t>(7 * 32));
    CHECK(std::get<sim::TradeSetting>(typed).mode == sim::TradeSetting::Mode::Sell);

    // So does the price, which stays between the slider's ends.
    CHECK(p->pad_target(34013));
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 34013}, kontor, c, out);
    const auto price = p->take_request();
    REQUIRE((price.has_value() && price->number.has_value()));
    CHECK(price->number->most == sim::base_price(kSold));
    CHECK(p->pad_return() == 34013);  // the controller comes back to it
    CHECK(price->number->least == sim::base_price(kSold) * 300U >> 10U);
    const sim::Command paid = price->number->order(price->number->most);
    REQUIRE(std::get_if<sim::TradeSetting>(&paid) != nullptr);
    CHECK(std::get<sim::TradeSetting>(paid).price == std::optional<std::uint16_t>(sim::base_price(kSold)));
    CHECK(std::get<sim::TradeSetting>(paid).mode == sim::TradeSetting::Mode::Sell);

    // An empty place opens the ware picker; a ware goes into the list, the picker closes.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 34072}, kontor, c, out);
    const ui::Panel* kontor_page = &p->panel();
    p->refresh(kontor, c);
    const std::uint32_t picker = p->pad_page();
    CHECK(p->pad_start() == 44079 + sim::ware::kFirstTrade);
    CHECK(p->pad_target(44079 + kAdded));
    CHECK(p->pad_target(44104));  // no ware
    CHECK(!p->pad_target(44002));
    CHECK(p->pad_back());  // B: to the list, and back in
    CHECK(p->pad_page() != picker);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 34072}, kontor, c, out);
    p->refresh(kontor, c);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 44079 + kAdded}, kontor, c, out);
    REQUIRE(out.size() == 1);
    const auto* added = std::get_if<sim::TradeSetting>(&out[0]);
    REQUIRE(added != nullptr);
    CHECK(added->ware == kAdded);
    CHECK(p->pad_return() == 34071);  // the new ware comes before the other
    CHECK(added->mode == sim::TradeSetting::Mode::Sell);
    CHECK(&p->panel() != kontor_page);
    out.clear();

    // The Kontor clicked again shows the stock; a good there opens its page of the goods balance.
    kontor.again = 1;
    p->refresh(kontor, c);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 44079 + kSold}, kontor, c, out);
    const auto request = p->take_request();
    REQUIRE(request.has_value());
    CHECK(request->kind == SelectionPanel::Request::Kind::Goods);
    CHECK(request->ware == kSold);
    CHECK(request->island == 0);
    CHECK(out.empty());
    CHECK(!p->pad_target(44104));  // the picker's
    CHECK(p->pad_back());
    CHECK(p->pad_page() == 0);  // the city
    CHECK(!p->pad_back());
}

TEST_CASE("selection panels: the goods of packages scroll at the Kontor; minimum stocks for trade routes") {
    Game g("o1602-test-selection-route-keep");
    Town t;
    constexpr std::int32_t kFrame = 44079;
    constexpr std::uint8_t kFirst = sim::ware::kFirstTrade;
    assets::Goods goods;
    for (int n = 0; n < 6; ++n) {  // 29 goods: eight rows, six of them shown
        assets::OwnGood good;
        good.id = "test:good" + std::to_string(n);
        good.price = 10;
        good.icon = 5;
        REQUIRE(goods.add(good).ok());
    }
    const std::vector<std::uint8_t> all = goods.trade_wares();
    REQUIRE(all.size() == 29);
    t.world.set_goods(goods);
    sim::City haven;
    haven.island = 0;
    haven.index = 3;
    haven.owner = kLocal;
    haven.warehouse_x = 4;
    haven.warehouse_y = 0;
    haven.capacity = 100 * 32;
    t.world.add_city(haven);
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    Selection kontor = building(4, 0);
    kontor.serial = 1;
    SelectionPanel* p = panels.panel_for(kontor, c);
    REQUIRE(p != nullptr);
    p->refresh(kontor, c);
    std::vector<sim::Command> out;
    const auto click = [&](std::int32_t id) {
        p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, id}, kontor, c, out);
        p->refresh(kontor, c);
    };
    const auto point = [&](std::int32_t id) {
        const auto r = p->panel().rect_of(id);
        REQUIRE(r.has_value());
        (void)p->panel().mouse(r->x + 1, r->y + 1, false);
        REQUIRE(p->panel().hovered() == id);
    };
    const auto opened = [&](std::int32_t place) {  // the good whose page a click opens
        click(kFrame + place);
        const auto request = p->take_request();
        return request ? request->ware : std::uint8_t{0};
    };

    // The stock: the wheel scrolls by rows and stops at the ends; no stop where there is no good.
    click(43006);
    CHECK(opened(kFirst) == all[0]);
    CHECK(p->wheel(1));
    CHECK(opened(kFirst) == all[0]);
    CHECK(p->wheel(-1));
    CHECK(opened(kFirst) == all[4]);
    CHECK(p->wheel(-5));
    CHECK(opened(kFirst) == all[8]);
    CHECK(opened(kFirst + 20) == all[28]);
    CHECK(p->pad_target(kFrame + kFirst + 20));
    CHECK(!p->pad_target(kFrame + kFirst + 21));
    // The controller: the D-pad scrolls only at the grid's edge, the shoulder buttons by a screen; the
    // pointer goes to the last good where the list ends before its place.
    point(kFrame + kFirst);
    CHECK(!p->pad_step(true));
    CHECK(p->pad_step(false) == kFrame + kFirst);
    CHECK(opened(kFirst) == all[4]);
    CHECK(p->pad_turn_group(false, kontor, c, out) == kFrame + kFirst);
    CHECK(!p->pad_step(false));
    CHECK(opened(kFirst) == all[0]);
    point(kFrame + kFirst + 23);
    CHECK(p->pad_step(true) == kFrame + kFirst + 23);
    CHECK(p->pad_step(true) == kFrame + kFirst + 20);
    CHECK(p->pad_back());

    // The minimum stocks: the button beside the stock's, a good chosen, - and +, the bin.
    click(43005);
    CHECK(p->pad_page() != 0);
    constexpr std::uint8_t kGood = kFirst + 2;
    click(kFrame + kGood);
    REQUIRE(out.empty());
    sim::City& city = *t.world.city(0, 3);
    city.capacity = 100 * 32;
    const auto ordered = [&]() -> std::optional<std::uint32_t> {
        if (out.size() != 1) {
            return std::nullopt;
        }
        const auto* o = std::get_if<sim::CityOrder>(&out[0]);
        if (o == nullptr || o->op != sim::CityOrder::Op::RouteKeep || o->ware != kGood || o->city != 3) {
            return std::nullopt;
        }
        const std::uint32_t amount = o->amount;
        out.clear();
        city.set_route_keep(kGood, amount);
        p->refresh(kontor, c);
        return amount;
    };
    click(34022);  // less than none
    CHECK(out.empty());
    click(34023);
    CHECK(ordered() == 32U);
    p->pad_turn(true, kontor, c, out);
    CHECK(ordered() == 5U * 32);
    click(34022);
    CHECK(ordered() == 4U * 32);
    auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "4") != shown.end());  // on the good's icon
    click(34016);
    CHECK(ordered() == 0U);
    shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "no limit") != shown.end());

    // A click on the number asks for it in a window of its own, up to the stock's room.
    click(34015);
    const auto asked = p->take_request();
    REQUIRE(asked.has_value());
    CHECK(asked->kind == SelectionPanel::Request::Kind::Number);
    REQUIRE(asked->number.has_value());
    CHECK(asked->number->value == 0);
    CHECK(asked->number->most == 100);
    out.push_back(asked->number->order(50));
    CHECK(ordered() == 50U * 32);
}

TEST_CASE("number window: typing replaces the number, only digits count, Enter gives the order") {
    NumberWindow w;
    const auto ask = [&] {
        w.open(NumberPrompt{"Silk", 84, 100, [](std::uint32_t tons) {
                                sim::CityOrder o;
                                o.amount = tons;
                                return sim::Command(o);
                            }});
    };
    const auto amount = [](const std::optional<sim::Command>& c) -> std::optional<std::uint32_t> {
        const auto* o = c ? std::get_if<sim::CityOrder>(&*c) : nullptr;
        return o != nullptr ? std::optional(o->amount) : std::nullopt;
    };
    ask();
    CHECK(w.text() == "84");
    w.type("-");  // no digit: the old number stays selected
    w.type("5");
    w.type("0t");
    CHECK(w.text() == "50");
    CHECK(amount(w.key(ui::kKeyEnter)) == 50U);
    CHECK(!w.is_open());
    ask();
    w.type("99999999999");
    CHECK(amount(w.key(ui::kKeyEnter)) == 100U);  // what there is room for
    ask();
    w.type("7");
    CHECK(!w.key(ui::kKeyEscape));
    CHECK(!w.is_open());
    ask();
    (void)w.key(ui::kKeyBackspace);
    CHECK(w.text().empty());
    CHECK(!w.key(ui::kKeyEnter));  // nothing typed changes nothing
    CHECK(!w.is_open());
    // "OK" with the mouse: pressed and released on it.
    ask();
    CHECK(!w.mouse(100, NumberWindow::kHeight - 40, true));
    CHECK(amount(w.mouse(100, NumberWindow::kHeight - 40, false)) == 84U);
    CHECK(!w.is_open());
    w.open(NumberPrompt{"Price", 20, 26,
                        [](std::uint32_t gold) {
                            sim::CityOrder o;
                            o.amount = gold;
                            return sim::Command(o);
                        },
                        7, "number.price_range"});
    w.type("2");
    CHECK(amount(w.key(ui::kKeyEnter)) == 7U);  // the lowest price
}

TEST_CASE("selection panels: the trade cart button asks where a cart goes, then jumps to it; its window") {
    Game g("o1602-test-selection-cart");
    Town t;
    sim::City haven;
    haven.island = 0;
    haven.index = 3;
    haven.owner = kLocal;
    haven.name = "Haven";
    haven.warehouse_x = 4;
    haven.warehouse_y = 0;
    haven.capacity = 30 * 32;
    haven.trade.resize(sim::ware::kLastTrade + 1);
    t.world.add_city(haven);
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    Selection kontor = building(4, 0);
    kontor.serial = 1;
    SelectionPanel* p = panels.panel_for(kontor, c);
    REQUIRE(p != nullptr);
    p->refresh(kontor, c);
    // No cart yet: the button waits for a click on the map, which sends one out there.
    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 43026}, kontor, c, out);
    CHECK(out.empty());
    CHECK(p->picking());
    p->picked(12, 7, kontor, c, out);
    CHECK(!p->picking());
    REQUIRE(out.size() == 1);
    const auto* request = std::get_if<sim::CartRequest>(&out[0]);
    REQUIRE(request != nullptr);
    CHECK(request->player == kLocal);
    CHECK(request->island == 0);
    CHECK(request->city == 3);
    CHECK(request->x == 12);
    CHECK(request->y == 7);
    CHECK(request->from_x == t.world.islands()[0].x + 4);  // out of the building of this window
    CHECK(request->from_y == t.world.islands()[0].y + 0);
    out.clear();
    // With a cart on the island it selects the cart and looks at it (on a tile touching the Kontor).
    sim::Ship cart = sim::make_ship("Altair", 9, 6, sim::figure::kTradeCart, kLocal);
    cart.cargo.resize(3);
    t.world.add_ship(cart);
    const std::uint32_t id = t.world.ships().back().id;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 43026}, kontor, c, out);
    CHECK(out.empty());
    CHECK(!p->picking());
    const auto jump = p->take_request();
    REQUIRE(jump.has_value());
    CHECK(jump->kind == SelectionPanel::Request::Kind::SelectShip);
    CHECK(jump->ship == id);
    CHECK(jump->x == 9.0);  // where the cart is, not the map's corner
    CHECK(jump->y == 6.0);

    // Open1602: with Shift another cart while the player has more Kontors and markets than carts
    // there (two places here: the Kontor counted twice).
    for (int i = 0; i < 2; ++i) {
        sim::Production place;
        place.x = 4;
        t.world.productions().push_back(place);
    }
    PanelContext shift = c;
    shift.shift = true;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 43026}, kontor, shift, out);
    CHECK(p->picking());
    p->picked(14, 7, kontor, shift, out);
    REQUIRE(out.size() == 1);
    CHECK(std::get<sim::CartRequest>(out[0]).another);
    out.clear();
    // With two carts each click jumps to the next, the nearest to the Kontor first.
    sim::Ship second = sim::make_ship("Beteigeuze", 8, 6, sim::figure::kTradeCart, kLocal);
    second.cargo.resize(3);
    t.world.add_ship(second);
    const std::uint32_t near = t.world.ships().back().id;
    std::vector<std::uint32_t> jumps;
    for (int i = 0; i < 3; ++i) {
        p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 43026}, kontor, c, out);
        const auto to = p->take_request();
        REQUIRE(to.has_value());
        jumps.push_back(to->ship);
    }
    CHECK((jumps == std::vector<std::uint32_t>{near, id, near}));
    // No third place: Shift jumps too.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 43026}, kontor, shift, out);
    CHECK(!p->picking());
    CHECK(p->take_request().has_value());
    CHECK(out.empty());

    // The cart's window (TRADER.GAD): standing next to the own Kontor, the exchange opens the
    // ship's transfer page; the route button switches the route like the ship's.
    Selection selected;
    selected.kind = Selection::Kind::Ship;
    selected.ship = id;
    selected.serial = 2;
    SelectionPanel* w = panels.panel_for(selected, c);
    REQUIRE(w != nullptr);
    w->refresh(selected, c);
    const ui::Panel* root = &w->panel();
    CHECK(root->layout().find(59004) != nullptr);
    w->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 59006}, selected, c, out);
    REQUIRE(out.size() == 1);
    const auto* route = std::get_if<sim::RouteEdit>(&out[0]);
    REQUIRE(route != nullptr);
    CHECK(route->op == sim::RouteEdit::Op::Start);
    out.clear();
    CHECK(!w->steps_back());
    w->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 59004}, selected, c, out);
    w->refresh(selected, c);
    CHECK(&w->panel() != root);
    CHECK(w->panel().layout().find(45002) != nullptr);
    // 10 t and the first ware are selected to start with: a click on the arrow loads that much.
    CHECK(w->panel().selected(45005));
    out.clear();
    w->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 45001}, selected, c, out);
    REQUIRE(out.size() == 1);
    const auto* load = std::get_if<sim::CargoTransfer>(&out[0]);
    REQUIRE(load != nullptr);
    CHECK(load->ware == 22);
    CHECK(load->amount == 10 * 32);
    // A right click on the exchange goes back to the cart's page, the cart stays selected.
    CHECK(w->steps_back());

    // The controller's way there: a press on a good loads it at once, the amount and the group of
    // goods have buttons of their own. Only with the Kontor the cart is at.
    CHECK(w->pad_page() != 0);
    CHECK(w->back());
    CHECK(w->pad_page() == 0);
    CHECK(!w->open_exchange(selected, c, SelectionPanel::CityKey{0, 5}));
    CHECK(w->open_exchange(selected, c, SelectionPanel::CityKey{0, 3}));
    w->refresh(selected, c);
    CHECK(w->pad_page() != 0);
    PanelContext quick = c;
    quick.quick = true;
    w->pad_turn(true, selected, c, out);
    w->pad_turn(true, selected, c, out);  // 50 t is the most
    CHECK(w->panel().selected(45006));
    // It stops at the goods and the holds, not at what these buttons do, nor at the names.
    for (const std::int32_t gadget : {45031, 45034, 45071, 45078}) {
        CHECK(w->pad_target(gadget));
    }
    for (const std::int32_t gadget : {45001, 45003, 45007, 45122, 45124, 45141}) {
        CHECK(!w->pad_target(gadget));
    }
    out.clear();
    w->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 45032}, selected, c, out);
    CHECK(out.empty());  // the mouse only chooses it
    w->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 45032}, selected, quick, out);
    REQUIRE(out.size() == 1);
    load = std::get_if<sim::CargoTransfer>(&out[0]);
    REQUIRE(load != nullptr);
    CHECK(load->to_ship);
    CHECK(load->ware == 23);
    CHECK(load->amount == 50 * 32);
    (void)w->pad_turn_group(false, selected, c, out);  // round: from the first to the last
    CHECK(w->panel().selected(45144));
    (void)w->pad_turn_group(true, selected, c, out);
    CHECK(w->panel().selected(45141));
    out.clear();
    w->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 45071}, selected, quick, out);
    CHECK(out.empty());  // an empty hold
    t.world.ship(id)->cargo[0] = sim::CargoSlot{22, 4 * 32};
    w->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 45071}, selected, quick, out);
    REQUIRE(out.size() == 1);
    load = std::get_if<sim::CargoTransfer>(&out[0]);
    REQUIRE(load != nullptr);
    CHECK(!load->to_ship);
    CHECK(load->amount == 4 * 32);
    t.world.ship(id)->cargo[0] = {};

    // "Set route": the stops are clicked on the map one after another, from the first free one;
    // a click beside a city or Escape ends it.
    selected.serial = 3;
    w->refresh(selected, c);
    out.clear();
    w->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 59005}, selected, c, out);
    CHECK(w->picking());
    out.clear();                         // the editor drops stops that are no city (none here)
    w->picked(8, 4, selected, c, out);   // Haven's Kontor
    w->picked(13, 9, selected, c, out);  // a house of Haven
    CHECK(w->picking());
    REQUIRE(out.size() == 2);
    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto* stop = std::get_if<sim::RouteEdit>(&out[i]);
        REQUIRE(stop != nullptr);
        CHECK(stop->op == sim::RouteEdit::Op::SetStop);
        CHECK(stop->ship == id);
        CHECK(stop->stop == i);
        CHECK(stop->target == sim::Target::city_of(0, 3));
    }
    CHECK(w->back());
    CHECK(!w->picking());
    w->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 59005}, selected, c, out);
    w->picked(0, 0, selected, c, out);  // the sea: no stop, the end
    CHECK(!w->picking());
}

TEST_CASE("selection panels: the military windows of one ship and of a fleet give their orders") {
    Game g("o1602-test-selection-skship");
    Town t;
    sim::Ship avenger = sim::make_ship("Avenger", 20, 30, 0, kLocal);
    avenger.cannons = 2;
    avenger.cargo = {sim::CargoSlot{sim::ware::kCannons, 2 * 32}, sim::CargoSlot{}};
    t.world.add_ship(avenger);
    t.world.add_ship(sim::make_ship("Escort", 22, 30, 0, kLocal));
    t.world.add_ship(sim::make_ship("Raider", 25, 30, 0, kOther));
    const std::uint32_t own = t.world.ships()[0].id;
    const std::uint32_t escort = t.world.ships()[1].id;
    const std::uint32_t foreign = t.world.ships()[2].id;
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    ui::UnitSelection units;
    PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    CHECK(panels.military_panel_for(c) == nullptr);  // nothing selected
    c.units = &units;
    CHECK(panels.military_panel_for(c) == nullptr);
    units.select(t.world, ui::UnitRef{ui::UnitRef::Kind::Ship, own});
    const Selection none;
    SelectionPanel* p = panels.military_panel_for(c);
    REQUIRE(p != nullptr);
    p->refresh(none, c);
    const auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Avenger") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "2") != shown.end());  // mounted cannons

    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 51023}, none, c, out);  // white flag
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 51011}, none, c, out);  // a cannon off
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 51091}, none, c, out);  // the cannons' hold
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 51092}, none, c, out);  // an empty hold
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 51024}, none, c, out);  // overboard
    REQUIRE(out.size() == 4);
    const auto op = [&](std::size_t i) {
        const auto* o = std::get_if<sim::ShipCommand>(&out[i]);
        REQUIRE(o != nullptr);
        CHECK(o->ship == own);
        CHECK(o->player == kLocal);
        return o->op;
    };
    CHECK(op(0) == sim::ShipCommand::Op::WhiteFlag);
    CHECK(std::get_if<sim::ShipCommand>(&out[0])->on);
    CHECK(op(1) == sim::ShipCommand::Op::UnmountCannon);
    CHECK(op(2) == sim::ShipCommand::Op::MountCannon);
    CHECK(std::get_if<sim::ShipCommand>(&out[2])->hold == 0);
    CHECK(op(3) == sim::ShipCommand::Op::Dump);
    out.clear();

    // Shift + click on the cannons: one command that fills every free place from any hold.
    c.shift = true;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 51091}, none, c, out);
    c.shift = false;
    REQUIRE(out.size() == 1);
    CHECK(op(0) == sim::ShipCommand::Op::MountCannon);
    CHECK(std::get_if<sim::ShipCommand>(&out[0])->count == sim::ShipCommand::kAllCannons);
    CHECK(std::get_if<sim::ShipCommand>(&out[0])->hold == 0xFF);
    out.clear();

    // Shift + click on the mounted cannons or the button that takes one off: all of them come off;
    // a plain click on the mounted cannons does nothing.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 51012}, none, c, out);
    CHECK(out.empty());
    c.shift = true;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 51012}, none, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 51011}, none, c, out);
    c.shift = false;
    REQUIRE(out.size() == 2);
    for (std::size_t i = 0; i < out.size(); ++i) {
        CHECK(op(i) == sim::ShipCommand::Op::UnmountCannon);
        CHECK(std::get_if<sim::ShipCommand>(&out[i])->count == sim::ShipCommand::kAllCannons);
    }
    out.clear();

    // Patrol: the far end is the next click on the map.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 51022}, none, c, out);
    CHECK(p->picking());
    p->picked(12, 9, none, c, out);
    CHECK(!p->picking());
    REQUIRE(out.size() == 1);
    const auto* patrol = std::get_if<sim::ShipCommand>(&out[0]);
    REQUIRE(patrol != nullptr);
    CHECK(patrol->op == sim::ShipCommand::Op::Patrol);
    CHECK(patrol->x == 12);
    CHECK(patrol->y == 9);
    out.clear();

    // Another player's ship: the window shows it, its buttons do nothing.
    units.select(t.world, ui::UnitRef{ui::UnitRef::Kind::Ship, foreign});
    p = panels.military_panel_for(c);
    REQUIRE(p != nullptr);
    p->refresh(none, c);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 51023}, none, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 51024}, none, c, out);
    CHECK(out.empty());

    // A fleet: the white flag for every ship.
    units.select(t.world, ui::UnitRef{ui::UnitRef::Kind::Ship, own});
    units.toggle(t.world, ui::UnitRef{ui::UnitRef::Kind::Ship, escort});
    REQUIRE(units.size() == 2);
    SelectionPanel* fleet = panels.military_panel_for(c);
    REQUIRE(fleet != nullptr);
    CHECK(fleet != p);
    fleet->refresh(none, c);
    fleet->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 50022}, none, c, out);
    REQUIRE(out.size() == 2);
    for (const sim::Command& o : out) {
        const auto* flag = std::get_if<sim::ShipCommand>(&o);
        REQUIRE(flag != nullptr);
        CHECK(flag->op == sim::ShipCommand::Op::WhiteFlag);
        CHECK(flag->on);
    }
}

TEST_CASE("selection panels: the windows of one ship and of a fleet land all soldiers with one button") {
    Game g("o1602-test-selection-troops");
    Town t;
    const auto ship = [&](const char* name, std::uint32_t x, sim::PlayerId player, int soldiers) {
        sim::Ship s = sim::make_ship(name, x, 30, 0, player);
        s.cargo.assign(4, sim::CargoSlot{});
        for (int i = 0; i < soldiers; ++i) {
            s.cargo[static_cast<std::size_t>(i)] = sim::CargoSlot{sim::unit_ware(1), 32};
        }
        t.world.add_ship(s);
        return t.world.ships().back().id;
    };
    const std::uint32_t full = ship("Full", 20, kLocal, 2);
    const std::uint32_t half = ship("Half", 22, kLocal, 1);
    const std::uint32_t empty = ship("Empty", 24, kLocal, 0);
    const std::uint32_t foreign = ship("Raider", 25, kOther, 1);
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    ui::UnitSelection units;
    PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    c.units = &units;
    const Selection none;
    std::vector<sim::Command> out;
    const auto window = [&](std::vector<std::uint32_t> ids) {
        units.select(t.world, ui::UnitRef{ui::UnitRef::Kind::Ship, ids.front()});
        for (std::size_t i = 1; i < ids.size(); ++i) {
            units.toggle(t.world, ui::UnitRef{ui::UnitRef::Kind::Ship, ids[i]});
        }
        SelectionPanel* p = panels.military_panel_for(c);
        REQUIRE(p != nullptr);
        p->refresh(none, c);
        return p;
    };
    const auto shows = [&](SelectionPanel* p, const std::string& text) {
        const auto shown = texts(*p);
        return std::ranges::find(shown, text) != shown.end();
    };

    SelectionPanel* p = window({full});
    CHECK(shows(p, "2/4"));
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 51101}, none, c, out);
    REQUIRE(out.size() == 1);
    const auto* one = std::get_if<sim::UnloadOrder>(&out[0]);
    REQUIRE(one != nullptr);
    CHECK(one->ship == full);
    CHECK(one->hold == 0xFF);
    out.clear();

    p = window({full, half, empty});
    CHECK(shows(p, "3/12"));
    CHECK(shows(p, ui::tr("units.group.ships", {"3"})));
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 50041}, none, c, out);
    REQUIRE(out.size() == 2);  // none for the ship without soldiers
    CHECK(std::get<sim::UnloadOrder>(out[0]).ship == full);
    CHECK(std::get<sim::UnloadOrder>(out[1]).ship == half);
    out.clear();

    p = window({foreign});  // another player's soldiers stay unknown
    CHECK(!shows(p, "1/4"));
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 51101}, none, c, out);
    CHECK(out.empty());
}

TEST_CASE("selection panels: the military windows of one land unit and of a group give their orders") {
    Game g("o1602-test-selection-sksoldat");
    Town t;
    t.world.add_soldier(sim::make_soldier(20, 30, 0, kLocal));
    t.world.add_soldier(sim::make_soldier(21, 30, 0, kLocal));
    t.world.add_soldier(sim::make_soldier(25, 30, 0, kOther));
    const std::uint32_t own = t.world.soldiers()[0].id;
    const std::uint32_t second = t.world.soldiers()[1].id;
    const std::uint32_t foreign = t.world.soldiers()[2].id;
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    ui::UnitSelection units;
    PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    c.units = &units;
    const Selection none;
    units.select(t.world, ui::UnitRef{ui::UnitRef::Kind::Soldier, own});
    SelectionPanel* p = panels.military_panel_for(c);
    REQUIRE(p != nullptr);
    p->refresh(none, c);

    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 65021}, none, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 65023}, none, c, out);
    REQUIRE(out.size() == 2);
    const auto* stop = std::get_if<sim::SoldierCommand>(&out[0]);
    REQUIRE(stop != nullptr);
    CHECK(stop->op == sim::SoldierCommand::Op::Stop);
    CHECK(stop->soldier == own);
    const auto* disband = std::get_if<sim::SoldierCommand>(&out[1]);
    REQUIRE(disband != nullptr);
    CHECK(disband->op == sim::SoldierCommand::Op::Disband);
    out.clear();

    // Patrol between where it stands and the tile clicked on the map.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 65022}, none, c, out);
    CHECK(p->picking());
    CHECK(p->back());
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 65022}, none, c, out);
    p->picked(12, 9, none, c, out);
    CHECK(!p->picking());
    REQUIRE(out.size() == 3);
    const auto* from = std::get_if<sim::SoldierCommand>(&out[0]);
    const auto* to = std::get_if<sim::SoldierCommand>(&out[1]);
    const auto* go = std::get_if<sim::SoldierCommand>(&out[2]);
    REQUIRE(from != nullptr);
    REQUIRE(to != nullptr);
    REQUIRE(go != nullptr);
    CHECK(from->op == sim::SoldierCommand::Op::SetWaypoint);
    CHECK(from->index == 0);
    CHECK(from->point == sim::Target::spot(40, 60));
    CHECK(to->index == 1);
    CHECK(to->point == sim::Target::tile_spot(12, 9));
    CHECK(go->op == sim::SoldierCommand::Op::Patrol);
    CHECK(go->on);
    out.clear();

    // One's own unit: the heading without an owner.
    CHECK(!p->help(65002 + 902, none, c).has_value());

    // Another player's unit takes no orders; its heading shows the owner's coat of arms, whose
    // help line names the owner.
    units.select(t.world, ui::UnitRef{ui::UnitRef::Kind::Soldier, foreign});
    p = panels.military_panel_for(c);
    REQUIRE(p != nullptr);
    p->refresh(none, c);
    REQUIRE(p->panel().layout().find(65002 + 902) != nullptr);
    const std::optional<std::string> owner = p->help(65002 + 902, none, c);
    REQUIRE(owner.has_value());
    CHECK(*owner == app::player_name(t.world.players()[kOther]));
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 65023}, none, c, out);
    CHECK(out.empty());

    // A group: "stop all" stops each unit.
    units.select(t.world, ui::UnitRef{ui::UnitRef::Kind::Soldier, own});
    units.toggle(t.world, ui::UnitRef{ui::UnitRef::Kind::Soldier, second});
    REQUIRE(units.size() == 2);
    SelectionPanel* group = panels.military_panel_for(c);
    REQUIRE(group != nullptr);
    CHECK(group != p);
    group->refresh(none, c);
    group->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 52021}, none, c, out);
    CHECK(out.size() == 2);

    // Somebody else's group (double-click on a foreign unit, or a spectator's): the group window
    // without formation buttons; a click where one would be does nothing.
    const auto clickable = [&](std::int32_t id) {
        const auto at = group->panel().position(id);
        REQUIRE(at.has_value());
        group->panel().mouse((*at)[0] + 1, (*at)[1] + 1, true);
        const std::vector<ui::PanelEvent> events = group->panel().mouse((*at)[0] + 1, (*at)[1] + 1, false);
        return std::any_of(events.begin(), events.end(), [&](const ui::PanelEvent& e) { return e.id == id; });
    };
    group->refresh(none, c);
    CHECK(clickable(52011));
    t.world.add_soldier(sim::make_soldier(26, 30, 0, kOther));
    units.select(t.world, ui::UnitRef{ui::UnitRef::Kind::Soldier, foreign});
    units.toggle(t.world, ui::UnitRef{ui::UnitRef::Kind::Soldier, t.world.soldiers()[3].id});
    REQUIRE(units.size() == 2);
    REQUIRE(panels.military_panel_for(c) == group);
    group->refresh(none, c);
    for (const std::int32_t id : {52011, 52012, 52013, 52014}) {
        CHECK(!clickable(id));
    }
    c.local = sim::kNoPlayer;  // a spectator
    group->refresh(none, c);
    CHECK(!clickable(52011));
}

TEST_CASE("selection panels: the diplomacy window offers and accepts treaties and pays a tribute") {
    Game g("o1602-test-selection-vertrag");
    Town t;
    std::vector<sim::Player> players(3);
    players[0].money = 150;
    players[1].role = sim::PlayerRole::Computer;
    players[1].name = "Rival";
    players[2].name = "Friend";
    t.world.set_players(players);
    t.world.diplomacy().relation(kLocal, 2).peace = sim::Treaty::Received;
    t.world.diplomacy().relation(2, kLocal).peace = sim::Treaty::Offered;
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    Selection window;
    window.kind = Selection::Kind::Diplomacy;
    SelectionPanel* p = panels.panel_for(window, c);
    REQUIRE(p != nullptr);
    p->opened();
    p->refresh(window, c);
    auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Rival") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "Friend") != shown.end());

    // A row per partner: no trade treaty with the computer yet (offer one), the human's peace
    // offer (accept it).
    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 56041}, window, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 56052}, window, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 56043}, window, c, out);  // no third partner
    REQUIRE(out.size() == 2);
    const auto* offer = std::get_if<sim::DiplomacyOrder>(&out[0]);
    REQUIRE(offer != nullptr);
    CHECK(offer->kind == sim::DiplomacyOrder::Kind::Trade);
    CHECK(offer->partner == 1);
    CHECK(offer->value == sim::Treaty::Offered);
    const auto* accept = std::get_if<sim::DiplomacyOrder>(&out[1]);
    REQUIRE(accept != nullptr);
    CHECK(accept->kind == sim::DiplomacyOrder::Kind::Peace);
    CHECK(accept->partner == 2);
    CHECK(accept->value == sim::Treaty::Signed);
    out.clear();

    // The hand opens the tribute page; 200 gold are more than the player has, so paying waits.
    const ui::Panel* treaties = &p->panel();
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 56061}, window, c, out);
    CHECK(&p->panel() != treaties);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 64023}, window, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 64023}, window, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 64023}, window, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 64022}, window, c, out);
    p->refresh(window, c);
    shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Rival") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "200") != shown.end());
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 64008}, window, c, out);
    CHECK(out.empty());
    t.world.player(kLocal)->money = 1000;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 64008}, window, c, out);
    REQUIRE(out.size() == 1);
    const auto* tribute = std::get_if<sim::DiplomacyOrder>(&out[0]);
    REQUIRE(tribute != nullptr);
    CHECK(tribute->kind == sim::DiplomacyOrder::Kind::Tribute);
    CHECK(tribute->partner == 1);
    CHECK(tribute->gold == 200);
    p->refresh(window, c);
    shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "0") != shown.end());  // the amount starts again

    // The controller: the tribute with the triggers, LB and RB to the other partner and round.
    CHECK(p->pad_target(64005));
    CHECK(!p->pad_target(64024));  // the slider
    p->pad_turn(true, window, c, out);
    p->refresh(window, c);
    shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "100") != shown.end());
    CHECK(!p->pad_turn_group(true, window, c, out));
    p->refresh(window, c);
    shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Friend") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "100") == shown.end());

    // Escape goes back to the treaties, and no further.
    CHECK(p->back());
    CHECK(&p->panel() == treaties);
    CHECK(!p->back());
    CHECK(p->pad_target(56052));
    CHECK(!p->pad_target(56053));                             // no third partner
    CHECK(p->pad_turn_group(true, window, c, out) == 56041);  // on none: the first treaty
}

TEST_CASE("selection panels: the alliance is a treaty of its own beside the other two on the tribute page") {
    constexpr std::int32_t kAlliance = 64097;
    Game g("o1602-test-selection-alliance");
    ui::set_package_icons(ui::builtin_icons());
    Town t;
    std::vector<sim::Player> players(2);
    players[1].role = sim::PlayerRole::Computer;
    players[1].name = "Rival";
    t.world.set_players(players);
    const auto relate = [&](sim::Treaty peace, sim::Treaty alliance) {
        t.world.diplomacy().relation(kLocal, 1).peace = peace;
        t.world.diplomacy().relation(kLocal, 1).alliance = alliance;
    };
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    Selection window;
    window.kind = Selection::Kind::Diplomacy;
    SelectionPanel* p = panels.panel_for(window, c);
    REQUIRE(p != nullptr);
    p->opened();
    p->refresh(window, c);
    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 56061}, window, c, out);  // the hand
    const auto original = p->panel().position(64007);
    // How many of Open1602's icons the page draws, and whether `name` is one of them.
    const auto icons = [&](const char* name) {
        p->refresh(window, c);
        const auto sprite = ui::package_icon_sprite(std::string("open1602:alliance_") + name);
        REQUIRE(sprite.has_value());
        std::pair<int, bool> found{0, false};
        for (const ui::DrawItem& item : p->panel().draw(kNoFonts)) {
            if (item.kind == ui::DrawItem::Kind::Sprite && item.gfx >= assets::kFirstPackageIcon) {
                ++found.first;
                found.second = found.second || item.gfx == *sprite;
            }
        }
        return found;
    };
    relate(sim::Treaty::None, sim::Treaty::None);
    CHECK((icons("none") == std::pair{0, false}));  // at war
    // The rolled treaty with the two coats of arms, by its state; a click takes the next step.
    using Step = std::tuple<sim::Treaty, const char*, int, sim::Treaty>;
    for (const auto& [now, name, count, next] : {Step{sim::Treaty::None, "none", 3, sim::Treaty::Offered},
                                                 Step{sim::Treaty::Offered, "offered", 3, sim::Treaty::None},
                                                 Step{sim::Treaty::Received, "received", 3, sim::Treaty::Signed},
                                                 Step{sim::Treaty::Signed, "signed_en", 1, sim::Treaty::None}}) {
        relate(sim::Treaty::Signed, now);
        CHECK((icons(name) == std::pair{count, true}));
        out.clear();
        p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kAlliance}, window, c, out);
        REQUIRE(out.size() == 1);
        const auto* order = std::get_if<sim::DiplomacyOrder>(&out[0]);
        REQUIRE(order != nullptr);
        CHECK(order->kind == sim::DiplomacyOrder::Kind::Alliance);
        CHECK(order->partner == 1);
        CHECK(order->value == next);
    }
    CHECK(p->help(kAlliance, window, c)->starts_with(ui::tr("diplomacy.alliance.end")));
    // The coats of arms: the partner's behind the own one, each in its player's pattern and colour.
    const render::BannerTable banners = render::BannerTable::original();
    PanelContext coloured{simulation, t.buildings, t.figures, &g.texts, kLocal};
    coloured.banners = &banners;
    t.world.player(kLocal)->banner = 0;
    t.world.player(1)->banner = 1;
    relate(sim::Treaty::Signed, sim::Treaty::None);
    p->refresh(window, coloured);
    std::vector<std::pair<std::int32_t, assets::Rgba>> arms;
    for (const ui::DrawItem& item : p->panel().draw(kNoFonts)) {
        if (item.kind == ui::DrawItem::Kind::Sprite && item.gfx >= assets::kFirstPackageIcon && item.tint) {
            arms.emplace_back(item.gfx, item.tint->colour);
        }
    }
    CHECK((arms == std::vector<std::pair<std::int32_t, assets::Rgba>>{
                       {*ui::package_icon_sprite("open1602:alliance_arms_1"), assets::Rgba{24, 110, 180, 255}},
                       {*ui::package_icon_sprite("open1602:alliance_arms_0"), assets::Rgba{200, 60, 18, 255}}}));
    // Without alliances (the original's computers) the original's three gadgets keep their places.
    const auto hand = p->panel().position(64007);
    sim::Rules rules = simulation.rules();
    rules.bugs.classic_ai = true;
    sim::Simulation classic(t.world, t.buildings, t.figures, rules);
    relate(sim::Treaty::Signed, sim::Treaty::None);
    p->refresh(window, PanelContext{classic, t.buildings, t.figures, &g.texts, kLocal});
    CHECK(std::ranges::none_of(p->panel().draw(kNoFonts), [](const ui::DrawItem& item) {
        return item.kind == ui::DrawItem::Kind::Sprite && item.gfx >= assets::kFirstPackageIcon;
    }));
    CHECK(p->panel().position(64007) == original);
    CHECK(hand != original);
    ui::set_package_icons({});
}

TEST_CASE("selection panels: the ship window gives the orders of a ship at sea and near a free island") {
    Game g("o1602-test-selection-ship");
    Town t;
    sim::Ship own = sim::make_ship("Pioneer", 30, 30, 0, kLocal);
    own.cannons = 1;
    own.cargo = {sim::CargoSlot{sim::ware::kCannons, 32}, sim::CargoSlot{}};
    t.world.add_ship(own);
    t.world.add_ship(sim::make_ship("Coaster", 17, 8, 0, kLocal));  // 2 tiles off the island
    sim::Ship offered = sim::make_ship("Bargain", 33, 30, 0, kOther);
    offered.for_sale = true;
    t.world.add_ship(offered);
    t.world.add_ship(sim::make_ship("Stranger", 35, 30, 0, kOther));
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    const auto ship = [&](std::size_t i) {
        Selection s;
        s.kind = Selection::Kind::Ship;
        s.ship = t.world.ships()[i].id;
        s.serial = static_cast<std::uint32_t>(i + 1);
        return s;
    };
    const Selection pioneer = ship(0);
    SelectionPanel* p = panels.panel_for(pioneer, c);
    REQUIRE(p != nullptr);
    p->refresh(pioneer, c);
    const auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Pioneer") != shown.end());

    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38004}, pioneer, c, out);  // offer for sale
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38006}, pioneer, c, out);  // a cannon off
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38091}, pioneer, c, out);  // the cannon's hold
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38025}, pioneer, c, out);  // scuttle
    REQUIRE(out.size() == 4);
    const auto op = [&](std::size_t i) {
        const auto* o = std::get_if<sim::ShipCommand>(&out[i]);
        REQUIRE(o != nullptr);
        CHECK(o->ship == pioneer.ship);
        return o->op;
    };
    CHECK(op(0) == sim::ShipCommand::Op::OfferForSale);
    CHECK(op(1) == sim::ShipCommand::Op::UnmountCannon);
    CHECK(op(2) == sim::ShipCommand::Op::MountCannon);
    CHECK(op(3) == sim::ShipCommand::Op::Scuttle);
    out.clear();

    // Shift + click on the mounted cannons: all of them come off in one command.
    PanelContext shifted = c;
    shifted.shift = true;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38007}, pioneer, shifted, out);
    REQUIRE(out.size() == 1);
    CHECK(op(0) == sim::ShipCommand::Op::UnmountCannon);
    CHECK(std::get_if<sim::ShipCommand>(&out[0])->count == sim::ShipCommand::kAllCannons);
    out.clear();

    // The route editor is a page of its own; Escape and a right click come back.
    const ui::Panel* root = &p->panel();
    CHECK(!p->wheel(-1));     // the ship's page has no list
    CHECK(!p->steps_back());  // a right click there goes out to the player status
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38021}, pioneer, c, out);
    CHECK(&p->panel() != root);
    p->refresh(pioneer, c);
    CHECK(!p->wheel(-1));  // four stops without Open1602's row (ROUTE.GAD lacks the stops' arrows here)
    CHECK(p->steps_back());
    // Choosing a stop on the map ends first, the editor stays.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 58041}, pioneer, c, out);  // the first stop's symbol
    REQUIRE(p->picking());
    CHECK(p->back());
    CHECK(!p->picking());
    CHECK(&p->panel() != root);
    CHECK(p->steps_back());
    CHECK(p->back());
    CHECK(&p->panel() == root);
    CHECK(!p->steps_back());
    CHECK(!p->back());
    CHECK(out.empty());

    // Close to an island without an own city: "found a Kontor" asks the building tool for one.
    const Selection coaster = ship(1);
    REQUIRE(panels.panel_for(coaster, c) == p);
    p->refresh(coaster, c);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38017}, coaster, c, out);
    const auto request = p->take_request();
    REQUIRE(request.has_value());
    CHECK(request->kind == SelectionPanel::Request::Kind::FoundKontor);
    CHECK(request->ship == coaster.ship);
    // ... and asks the island whether a computer there tolerates it.
    REQUIRE(out.size() == 1);
    const auto* ask = std::get_if<sim::DiplomacyOrder>(&out[0]);
    REQUIRE(ask != nullptr);
    CHECK(ask->kind == sim::DiplomacyOrder::Kind::AskFounding);
    CHECK(ask->ship == coaster.ship);
    out.clear();

    // Another player's ship: bought if it is offered, otherwise nothing.
    const Selection bargain = ship(2);
    p->refresh(bargain, c);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38025}, bargain, c, out);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38004}, bargain, c, out);
    const Selection stranger = ship(3);
    p->refresh(stranger, c);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38004}, stranger, c, out);
    REQUIRE(out.size() == 1);
    const auto* buy = std::get_if<sim::ShipCommand>(&out[0]);
    REQUIRE(buy != nullptr);
    CHECK(buy->op == sim::ShipCommand::Op::Buy);
    CHECK(buy->ship == bargain.ship);
    CHECK(buy->player == kLocal);
}

TEST_CASE("selection panels: the wreck of a sunk ship shows its window to read, only its route") {
    // History Edition: the debris can be clicked while it lies on the water; the window shows the
    // lost ship, and only the trade route button answers, so the player sees which route is gone.
    Game g("o1602-test-selection-wreck", true);
    Town t;
    sim::Ship own = sim::make_ship("Mephisto", 30, 30, 0, kLocal);
    own.cargo = {sim::CargoSlot{sim::ware::kMeat, 64}, sim::CargoSlot{}};
    own.route.stops[0].target = sim::Target::city_of(0, 3);
    own.sinking = true;
    t.world.add_ship(own);
    const std::uint32_t id = t.world.ships().back().id;
    // The wreck as the picture makes it: the ship goes down, then leaves the world.
    const assets::CodPredefinedSymbol kinds[] = {{"FIGUR", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: FIGUR\n  Nummer: 67\n  Gfx: 32\n  Rotate: 0\n  Worktime: 1.12\n"
        "  Objekt: ANIM\n    Nummer: 0\n    AnimOffs: 0\n    AnimAdd: 1\n    AnimAnz: 8\n    AnimSpeed: 140\n"
        "  EndObj\nEndObj\n",
        kinds);
    auto wreck_figures = assets::FigureTable::from_cod(doc);
    REQUIRE(wreck_figures.ok());
    render::CombatEffects effects;
    effects.frame(t.world, *wreck_figures);
    t.world.erase_ships([](const sim::Ship&) { return true; });
    t.world.set_time_ms(100);
    effects.frame(t.world, *wreck_figures);
    REQUIRE(effects.wreck(id) != nullptr);

    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    c.wrecks = &effects;
    Selection s;
    s.kind = Selection::Kind::Ship;
    s.ship = id;
    s.serial = 1;
    SelectionPanel* p = panels.panel_for(s, c);
    REQUIRE(p != nullptr);
    p->refresh(s, c);
    const auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Mephisto") != shown.end());

    // No order comes from any of its buttons, not even the ones a living ship answers.
    std::vector<sim::Command> out;
    const ui::Panel* root = &p->panel();
    for (const std::int32_t id_clicked : {38004, 38006, 38025, 38015, 38003}) {  // sale, cannon, scuttle, route, stop
        p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, id_clicked}, s, c, out);
        p->refresh(s, c);
    }
    CHECK(out.empty());
    CHECK(&p->panel() == root);

    // The route editor opens and turns its pages; a stop cannot be chosen or cleared.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38021}, s, c, out);
    p->refresh(s, c);
    CHECK(&p->panel() != root);
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 58041}, s, c, out);  // the first stop's symbol
    p->refresh(s, c);
    CHECK(!p->picking());
    CHECK(out.empty());
    CHECK(&p->panel() != root);
    // Its own button leads back to the ship's page, as with a living ship.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 58304}, s, c, out);
    p->refresh(s, c);
    CHECK(&p->panel() == root);
    CHECK(out.empty());

    // Once the wreck is gone the window has nothing to show.
    t.world.set_time_ms(100 + 2000);
    effects.frame(t.world, *wreck_figures);
    CHECK(effects.wreck(id) == nullptr);
    CHECK(panels.panel_for(s, c) == nullptr);
}

TEST_CASE("selection panels: the route editor's ship button and a right click lead back to the ship") {
    Game g("o1602-test-selection-route-back", true);
    Town t;
    t.world.add_ship(sim::make_ship("Pioneer", 30, 30, 0, kLocal));
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    Selection s;
    s.kind = Selection::Kind::Ship;
    s.ship = t.world.ships().back().id;
    s.serial = 1;
    SelectionPanel* p = panels.panel_for(s, c);
    REQUIRE(p != nullptr);
    p->refresh(s, c);
    const ui::Panel* root = &p->panel();
    std::vector<sim::Command> out;
    const auto click = [&](std::int32_t id) {
        p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, id}, s, c, out);
        p->refresh(s, c);
    };
    constexpr std::int32_t kRouteEditor = 38021;
    constexpr std::int32_t kShipButton = 58304;
    click(kRouteEditor);
    REQUIRE(&p->panel() != root);
    REQUIRE(p->panel().layout().find(kShipButton) != nullptr);
    CHECK(p->help(kShipButton, s, c).has_value());
    // The button: straight back to the ship's page, also while choosing a stop.
    click(58041);  // the first stop's symbol: choosing its city on the map
    REQUIRE(p->picking());
    click(kShipButton);
    CHECK(&p->panel() == root);
    CHECK(!p->picking());
    CHECK(!p->steps_back());
    // A right click: one step at a time, the choice of a stop first.
    click(kRouteEditor);
    click(58041);
    REQUIRE(p->picking());
    REQUIRE(p->steps_back());
    CHECK(p->back());
    CHECK(!p->picking());
    CHECK(&p->panel() != root);
    REQUIRE(p->steps_back());
    CHECK(p->back());
    CHECK(&p->panel() == root);
    CHECK(out.empty());
}

TEST_CASE("selection panels: a route stop's ware without a ware or trade rights fades and takes no clicks") {
    // As in the original: amount and direction need a ware; at another's city without a trade
    // treaty the ware itself cannot be chosen either, and the direction never at another's city.
    Game g("o1602-test-selection-route-faded", true);
    Town t;
    for (const auto& [index, owner] : {std::pair{3, kLocal}, std::pair{4, kOther}}) {
        sim::City city;
        city.island = 0;
        city.index = static_cast<std::uint8_t>(index);
        city.owner = owner;
        t.world.add_city(city);
    }
    sim::Ship ship = sim::make_ship("Pioneer", 30, 30, 0, kLocal);
    ship.route.stops[0].target = sim::Target::city_of(0, 3);  // own, no ware
    ship.route.stops[1].target = sim::Target::city_of(0, 3);
    ship.route.stops[1].entries[0].ware = sim::ware::kMeat;   // own, with a ware
    ship.route.stops[2].target = sim::Target::city_of(0, 4);  // another's, no treaty
    ship.route.stops[2].entries[0].ware = sim::ware::kMeat;
    t.world.add_ship(ship);
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    Selection s;
    s.kind = Selection::Kind::Ship;
    s.ship = t.world.ships().back().id;
    s.serial = 1;
    SelectionPanel* p = panels.panel_for(s, c);
    REQUIRE(p != nullptr);
    p->refresh(s, c);
    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38021}, s, c, out);  // the route editor
    p->refresh(s, c);
    // The amount of a ware as a number on its icon: a click asks for it.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 59101}, s, c, out);
    CHECK(!p->take_request());  // no ware
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 59102}, s, c, out);
    const auto asked = p->take_request();
    REQUIRE((asked.has_value() && asked->number.has_value()));
    const sim::Command typed = asked->number->order(3);
    REQUIRE(std::get_if<sim::RouteEdit>(&typed) != nullptr);
    CHECK(std::get<sim::RouteEdit>(typed).stop == 1);
    CHECK(std::get<sim::RouteEdit>(typed).value.ware == sim::ware::kMeat);
    CHECK(std::get<sim::RouteEdit>(typed).value.amount == 3 * 32);
    constexpr std::int32_t kFrame = 58131;
    constexpr std::int32_t kSlider = 58141;
    constexpr std::int32_t kArrow = 58151;
    CHECK(answers(*p, kFrame));
    CHECK(!answers(*p, kSlider));
    CHECK(!answers(*p, kArrow));
    CHECK(answers(*p, kFrame + 1));
    CHECK(answers(*p, kSlider + 1));
    CHECK(answers(*p, kArrow + 1));
    CHECK(!answers(*p, kFrame + 2));
    CHECK(!answers(*p, kSlider + 2));
    CHECK(!answers(*p, kArrow + 2));
}

TEST_CASE("selection panels: copy route gives the selected ship's stops to the ship clicked on") {
    Game g("o1602-test-selection-route-copy", true);
    Town t;
    sim::Ship trader = sim::make_ship("Coaster", 30, 30, 0, kLocal);
    trader.route.stops[0].target = sim::Target::city_of(0, 0);
    t.world.add_ship(trader);
    t.world.add_ship(sim::make_ship("Warship", 40, 30, 0, kLocal));  // an empty route
    t.world.add_ship(sim::make_ship("Stranger", 50, 30, 0, kOther));
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    const auto select = [&](std::size_t i) {
        Selection s;
        s.kind = Selection::Kind::Ship;
        s.ship = t.world.ships()[i].id;
        s.serial = static_cast<std::uint32_t>(i + 1);
        return s;
    };
    constexpr std::int32_t kRouteEditor = 38021;
    constexpr std::int32_t kRouteCopy = 58301;
    std::vector<sim::Command> out;
    const Selection s = select(0);
    SelectionPanel* p = panels.panel_for(s, c);
    REQUIRE(p != nullptr);
    p->refresh(s, c);
    const auto click = [&](const Selection& on, std::int32_t id) {
        p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, id}, on, c, out);
        p->refresh(on, c);
    };
    click(s, kRouteEditor);
    REQUIRE(p->panel().layout().find(kRouteCopy) != nullptr);
    click(s, kRouteCopy);
    REQUIRE(p->picking());
    // A click on the sea or on a stranger's ship gives the route to nobody.
    p->picked(50, 30, s, c, out);
    CHECK(!p->picking());
    CHECK(out.empty());
    // A click on the own warship with its empty route: it takes the trader's stops.
    click(s, kRouteCopy);
    p->picked(41, 31, s, c, out);
    REQUIRE(out.size() == 1);
    const auto* copy = std::get_if<sim::RouteEdit>(&out[0]);
    REQUIRE(copy != nullptr);
    CHECK(copy->op == sim::RouteEdit::Op::CopyFrom);
    CHECK(copy->ship == t.world.ships()[1].id);
    CHECK(copy->target == sim::Target::other_ship(t.world.ships()[0].id));
    // A ship without a city on its route has nothing to copy: the button does not wait for a click.
    out.clear();
    const Selection w = select(1);
    p = panels.panel_for(w, c);
    REQUIRE(p != nullptr);
    p->refresh(w, c);
    click(w, kRouteEditor);
    click(w, kRouteCopy);
    CHECK(!p->picking());
    CHECK(out.empty());
}

TEST_CASE("selection panels: at the pirates' Kontor a ship trades and deals with the pirates") {
    Game g("o1602-test-selection-pirates");
    Town t;
    std::vector<sim::Player> players = t.world.players();
    sim::make_neutral(players[kOther], sim::faction::kPirates);
    t.world.set_players(players);
    add_city(t.world, 4, kOther, "Nest");
    t.world.city(0, 4)->warehouse_x = 6;
    t.world.city(0, 4)->warehouse_y = 5;
    t.world.add_ship(sim::make_ship("Pioneer", 11, 12, 0, kLocal));  // below the Kontor at world (10, 9)
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    Selection s;
    s.kind = Selection::Kind::Ship;
    s.ship = t.world.ships().back().id;
    s.serial = 1;
    SelectionPanel* p = panels.panel_for(s, c);
    REQUIRE(p != nullptr);
    p->refresh(s, c);
    const ui::Panel* root = &p->panel();
    std::vector<sim::Command> out;
    // With the trade treaty players start with, the trade page opens and stays open.
    t.world.diplomacy().relation(kLocal, kOther).trade = sim::Treaty::Signed;
    t.world.diplomacy().relation(kOther, kLocal).trade = sim::Treaty::Signed;
    // A right click on the trade page goes back to the ship's page, not out of the selection.
    CHECK(!p->steps_back());
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38005}, s, c, out);
    p->refresh(s, c);
    CHECK(&p->panel() != root);
    CHECK(p->panel().selected(33005));  // 10 t to start with
    CHECK(p->steps_back());
    CHECK(p->back());
    CHECK(&p->panel() == root);
    CHECK(!p->steps_back());
    // The pirates' own page too.
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38019}, s, c, out);
    p->refresh(s, c);
    const ui::Panel* pirates = &p->panel();
    CHECK(pirates != root);
    CHECK(p->steps_back());
    CHECK(p->back());
    CHECK(&p->panel() == root);
    // Without a treaty, no trade.
    t.world.diplomacy().relation(kLocal, kOther).trade = sim::Treaty::None;
    t.world.diplomacy().relation(kOther, kLocal).trade = sim::Treaty::None;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 38005}, s, c, out);
    p->refresh(s, c);
    CHECK(&p->panel() == root);
    CHECK(out.empty());
}

TEST_CASE("selection panels: the city list shows a pirates' nest once its island is discovered") {
    Game g("o1602-test-selection-citylist-pirates");
    Town t;
    std::vector<sim::Player> players = t.world.players();
    sim::make_neutral(players[kOther], sim::faction::kPirates);
    t.world.set_players(players);
    add_city(t.world, 4, kOther, "Nest");
    t.world.city(0, 4)->warehouse_x = 6;
    t.world.city(0, 4)->warehouse_y = 5;
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    Selection list;
    list.kind = Selection::Kind::CityList;
    SelectionPanel* p = panels.panel_for(list, c);
    REQUIRE(p != nullptr);
    const auto listed = [&] {
        p->opened();
        p->refresh(list, c);
        const auto shown = texts(*p);
        return std::find(shown.begin(), shown.end(), "Nest") != shown.end();
    };
    CHECK(!listed());  // not found yet
    t.world.island(0).discover(kLocal);
    CHECK(listed());
    // Without a number of inhabitants.
    const auto rows = texts(*p);
    CHECK(std::find(rows.begin(), rows.end(), "0") == rows.end());
    // A click on it goes to the nest's Kontor.
    std::vector<sim::Command> out;
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, 63031}, list, c, out);
    const auto request = p->take_request();
    REQUIRE(request.has_value());
    CHECK(request->x == 4 + 6);
    CHECK(request->y == 4 + 5);
    // Another player who discovered it does not make it known to the local one.
    t.world.island(0).discovered.assign(t.world.players().size(), false);
    t.world.island(0).discover(kOther);
    CHECK(!listed());
}

TEST_CASE("selection panels: a spectator reads the holds of every ship and cart, its clicks give no orders") {
    Game g("o1602-test-selection-spectator");
    Town t;
    sim::Ship ship = sim::make_ship("Stranger", 35, 30, 0, kOther);
    ship.cargo = {sim::CargoSlot{sim::ware::kCannons, 32}, sim::CargoSlot{sim::ware::kTools, 5 * 32}};
    t.world.add_ship(ship);
    sim::Ship cart = sim::make_ship("Altair", 9, 6, sim::figure::kTradeCart, kOther);
    cart.cargo = {sim::CargoSlot{sim::ware::kTools, 2 * 32}, sim::CargoSlot{}, sim::CargoSlot{}};
    t.world.add_ship(cart);
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext player{simulation, t.buildings, t.figures, &g.texts, kLocal};
    const PanelContext spectator{simulation, t.buildings, t.figures, &g.texts, sim::kNoPlayer};
    const auto select = [&](std::size_t i) {
        Selection s;
        s.kind = Selection::Kind::Ship;
        s.ship = t.world.ships()[i].id;
        s.serial = static_cast<std::uint32_t>(i + 1);
        return s;
    };
    const auto click = [](SelectionPanel& p, std::int32_t id, const Selection& s, const PanelContext& c) {
        std::vector<sim::Command> out;
        p.clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, id}, s, c, out);
        return out;
    };

    // Another player's ship: a player does not see its holds, a spectator sees both.
    const Selection stranger = select(0);
    SelectionPanel* p = panels.panel_for(stranger, player);
    REQUIRE(p != nullptr);
    p->refresh(stranger, player);
    CHECK(!answers(*p, 38091));
    REQUIRE(panels.panel_for(stranger, spectator) == p);
    p->refresh(stranger, spectator);
    CHECK(answers(*p, 38091));
    CHECK(answers(*p, 38092));
    CHECK(!answers(*p, 38093));  // two holds only
    const auto line = p->help(38092, stranger, spectator);
    REQUIRE(line.has_value());
    CHECK(!line->empty());
    // The owner's coat of arms in the heading, for the player and the spectator alike.
    p->refresh(stranger, player);
    CHECK(answers(*p, 38002 + 902));
    p->refresh(stranger, spectator);
    CHECK(answers(*p, 38002 + 902));
    CHECK(!answers(*p, 38002));
    const auto ship_owner = p->help(38002 + 902, stranger, spectator);
    REQUIRE(ship_owner.has_value());
    CHECK(*ship_owner == app::player_name(t.world.players()[kOther]));
    // Nothing to order: no cannons mounted from the hold, no route, no transfer or trade.
    CHECK(!answers(*p, 38021));
    CHECK(click(*p, 38091, stranger, spectator).empty());

    // A trade cart the same.
    const Selection altair = select(1);
    SelectionPanel* w = panels.panel_for(altair, player);
    REQUIRE(w != nullptr);
    w->refresh(altair, player);
    CHECK(!answers(*w, 59091));
    CHECK(answers(*w, 59002 + 902));  // the owner's coat of arms, as on a ship
    CHECK(!answers(*w, 59002));
    const auto cart_owner = w->help(59002 + 902, altair, player);
    REQUIRE(cart_owner.has_value());
    CHECK(*cart_owner == app::player_name(t.world.players()[kOther]));
    w->refresh(altair, spectator);
    CHECK(answers(*w, 59002 + 902));
    CHECK(answers(*w, 59091));
    CHECK(!answers(*w, 59006));  // the route switch
    CHECK(click(*w, 59091, altair, spectator).empty());
}

TEST_CASE("selection panels: a spectator's ship list has every player's ships, also ordered by owner") {
    Game g("o1602-test-selection-shiplist-spectator");
    Town t;
    add_ships(t.world);
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, sim::kNoPlayer};
    Selection list;
    list.kind = Selection::Kind::ShipList;
    SelectionPanel* p = panels.panel_for(list, c);
    REQUIRE(p != nullptr);
    p->opened();
    p->refresh(list, c);
    // Fifteen ships of one player and the other's; not the sinking one.
    auto shown = texts(*p);
    CHECK(std::any_of(shown.begin(), shown.end(),
                      [](const std::string& s) { return s.find("(16)") != std::string::npos; }));
    CHECK(std::find(shown.begin(), shown.end(), "Sinking") == shown.end());
    // The icon of a row: the owner's name above the ship's state.
    const auto icon = p->help(kListName + 20, list, c);  // the first row's icon
    REQUIRE(icon.has_value());
    CHECK(icon->find('\n') != std::string::npos);

    // By name: "Foreign" first; then by owner: the first player's ships first.
    std::vector<sim::Command> out;
    const auto first_row = [&] {
        p->refresh(list, c);
        p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kListName}, list, c, out);
        const auto request = p->take_request();
        REQUIRE(request.has_value());
        const sim::Ship* ship = t.world.ship(request->ship);
        REQUIRE(ship != nullptr);
        return ship->name;
    };
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kListHeading}, list, c, out);
    CHECK(first_row() == "Foreign");
    p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, kListHeading}, list, c, out);
    CHECK(first_row() == "Ship 14");
    CHECK(out.empty());
}

TEST_CASE("selection panels: a spectator sees what a castle trains and a shipyard builds, without its orders") {
    Game g("o1602-test-selection-spectator-buildings");
    Town t;
    add_city(t.world, 3, kLocal, "Haven");
    sim::CastleSlot slot;
    slot.figure = sim::figure::unit_figure(0, 0);
    slot.progress = 320;
    slot.training = true;
    t.world.cost_buildings()[1].slots = {slot};
    t.world.cost_buildings()[0].order = 2;
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext player{simulation, t.buildings, t.figures, &g.texts, kLocal};
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, sim::kNoPlayer};
    std::vector<sim::Command> out;

    // The castle: the training place and its progress; no recruiting, cancelling or sending out.
    const Selection castle = building(10, 6);
    SelectionPanel* p = panels.panel_for(castle, c);
    REQUIRE(p != nullptr);
    p->refresh(castle, player);
    CHECK(answers(*p, 40009));
    p->refresh(castle, c);
    auto shown = texts(*p);
    CHECK(std::find(shown.begin(), shown.end(), "Haven") != shown.end());
    CHECK(std::find(shown.begin(), shown.end(), "10") != shown.end());
    CHECK(answers(*p, 40091));  // the place can be looked at
    for (const std::int32_t id : {40009, 40003, 40004}) {
        CHECK(!answers(*p, id));
        p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, id}, castle, c, out);
    }
    CHECK(!p->picking());
    CHECK(out.empty());

    // The shipyard: the ship on the stocks; no order, cancel or switch.
    const Selection yard = building(1, 5);
    SelectionPanel* w = panels.panel_for(yard, c);
    REQUIRE(w != nullptr);
    w->refresh(yard, player);
    CHECK(answers(*w, 39017));
    w->refresh(yard, c);
    CHECK(answers(*w, 39014));  // the ship being built
    CHECK(!answers(*w, 39016));
    CHECK(!answers(*w, 39017));
    const ui::Panel* page = &w->panel();
    for (const std::int32_t id : {39016, 39017, 39018}) {
        w->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, id}, yard, c, out);
    }
    w->refresh(yard, c);
    CHECK(&w->panel() == page);
    CHECK(!w->panel().selected(39018));
    CHECK(out.empty());

    // A natives' warrior hut opens no window: its warriors have no icons (feedback 22).
    std::vector<sim::Player> players = t.world.players();
    players.resize(std::max<std::size_t>(players.size(), 7));
    sim::make_neutral(players[6], sim::faction::kNatives);
    t.world.set_players(players);
    t.world.city(0, 3)->owner = 6;
    CHECK(panels.panel_for(castle, c) == nullptr);
}

TEST_CASE("selection panels: a full castle fades its train button, a paused shipyard its ship and progress") {
    Game g("o1602-test-selection-faded");
    Town t;
    add_city(t.world, 3, kLocal, "Haven");
    t.world.cost_buildings()[0].order = 2;
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    const auto faded = [](SelectionPanel& p) {
        const auto items = p.panel().draw(kNoFonts);
        return std::count_if(items.begin(), items.end(), [](const ui::DrawItem& d) { return d.faded; });
    };

    // The castle: the train button answers while a place is free; full, it is faded and ignores the mouse.
    const Selection castle = building(10, 6);
    SelectionPanel* p = panels.panel_for(castle, c);
    REQUIRE(p != nullptr);
    p->refresh(castle, c);
    CHECK(answers(*p, 40009));
    const auto free_faded = faded(*p);
    sim::CastleSlot slot;
    slot.figure = sim::figure::unit_figure(0, 0);
    t.world.cost_buildings()[1].slots.assign(9, slot);
    p->refresh(castle, c);
    CHECK(!answers(*p, 40009));
    CHECK(faded(*p) > free_faded);

    // The shipyard: the ship on the stocks and its progress are faded while the yard is paused.
    const Selection yard = building(1, 5);
    SelectionPanel* w = panels.panel_for(yard, c);
    REQUIRE(w != nullptr);
    w->refresh(yard, c);
    CHECK(faded(*w) == 0);
    CHECK(answers(*w, 39014));  // the ship's shadow
    t.world.cost_buildings()[0].enabled = false;
    w->refresh(yard, c);
    CHECK(faded(*w) == 1);       // 39015, the one picture of the test layout
    CHECK(!answers(*w, 39014));  // as in the original: no shadow under the faded ship (#832)
}

TEST_CASE("selection panels: a partner's name and shield in the diplomacy window open all players' relations") {
    Game g("o1602-test-selection-relations");
    Town t;
    sim::Simulation simulation(t.world, t.buildings, t.figures);
    SelectionPanels panels(*g.dir);
    const PanelContext c{simulation, t.buildings, t.figures, &g.texts, kLocal};
    Selection diplomacy;
    diplomacy.kind = Selection::Kind::Diplomacy;
    SelectionPanel* p = panels.panel_for(diplomacy, c);
    REQUIRE(p != nullptr);
    p->opened();
    p->refresh(diplomacy, c);
    std::vector<sim::Command> out;
    for (const std::int32_t id : {56001, 56011, 56031}) {  // the bar, the name, the shield
        p->clicked(ui::PanelEvent{ui::PanelEvent::Kind::Clicked, id}, diplomacy, c, out);
        const auto request = p->take_request();
        REQUIRE(request.has_value());
        CHECK(request->kind == SelectionPanel::Request::Kind::Relations);
        CHECK(!p->take_request().has_value());  // once
    }
    CHECK(out.empty());
    CHECK(p->help(56011, diplomacy, c) == ui::tr("relations.open_help"));
}
