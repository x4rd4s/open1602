// SPDX-License-Identifier: GPL-3.0-or-later
// The build menu and the player status of the side panel (BT-2) without the original data:
// synthetic BAU and INFO layouts with one gadget per Id, a menu of two categories and two
// buildings, clicked with the mouse as the side panel does.

#include <algorithm>
#include <array>
#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../test_framework.hpp"
#include "quick_build.hpp"
#include "side_panels.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/assets/gad.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/ui/localization.hpp"

using namespace o1602;
using app::BuildPanel;
using app::InfoPanel;

namespace {

constexpr std::array<const ui::Font*, ui::kFontSlots> kNoFonts{};

constexpr std::uint32_t kBakery = 20503;
constexpr std::uint32_t kSmith = 20511;
constexpr std::int32_t kDemolishButton = 31001;
constexpr std::int32_t kWorkshops = 31002;
constexpr std::uint32_t kDirtRoad = 20000;
constexpr std::uint32_t kStoneRoad = 20001;
constexpr std::int32_t kRoads = 31003;

/// A layout of `ids`, each a 20x10 box of its own place; `extra` adds fields to a gadget.
assets::GadgetLayout layout(const std::vector<std::int32_t>& ids, const std::map<std::int32_t, std::string>& extra) {
    std::string text = "Objekt: GADGET\n";
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto n = static_cast<std::int32_t>(i);
        const auto it = extra.find(ids[i]);
        const std::string fields = it != extra.end() ? it->second : std::string("Kind: 5\n");  // text by default
        text += "  @Nummer: " + std::to_string(i) + "\n  Id: " + std::to_string(ids[i]) + "\n  " + fields +
                "  Pos: " + std::to_string(n % 8 * 30) + ", " + std::to_string(n / 8 * 20) + "\n  Size: 20, 10\n";
    }
    return assets::parse_gad(text + "EndObj\n");
}

std::vector<std::int32_t> range(std::int32_t first, std::int32_t last) {
    std::vector<std::int32_t> out;
    for (std::int32_t id = first; id <= last; ++id) {
        out.push_back(id);
    }
    return out;
}

assets::GadgetLayout bau_layout() {
    std::vector<std::int32_t> ids = range(31001, 31008);
    for (const auto& part :
         {range(31021, 31023), range(31031, 31033), range(31041, 31046), range(31051, 31056), range(31061, 31068)}) {
        ids.insert(ids.end(), part.begin(), part.end());
    }
    std::map<std::int32_t, std::string> extra;
    for (std::int32_t id = 31001; id <= 31008; ++id) {
        extra[id] = "Kind: 2\n  Gfxnr: 1\n  Menuflg: 1\n";
    }
    extra[31023] = "Kind: 2\n  Gfxnr: 2\n  Flipflg: 1\n";
    for (const std::int32_t id : {31021, 31022, 31031, 31032}) {
        extra[id] = "Kind: 2\n  Gfxnr: 3\n";
    }
    for (std::int32_t id = 31061; id <= 31068; ++id) {
        extra[id] = "Kind: 2\n  Gfxnr: 4\n";
    }
    return layout(ids, extra);
}

ui::BuildMenuDefinition menu() {
    ui::BuildMenuDefinition m;
    ui::BuildCategory demolish;
    demolish.button = kDemolishButton;
    demolish.demolish = true;
    ui::BuildCategory workshops;
    workshops.button = kWorkshops;
    workshops.names = "WERK";
    workshops.rows = {{ui::BuildButton{kBakery, 5, 0, {}, {}}, ui::BuildButton{kSmith, 6, 1, {}, {}}}};
    ui::BuildCategory roads;
    roads.button = kRoads;
    roads.names = "WEG";
    roads.rows = {{ui::BuildButton{kDirtRoad, 7, 0, {}, {}}, ui::BuildButton{kStoneRoad, 8, 1, {}, {}}}};
    m.categories = {demolish, workshops, roads};
    m.default_category = kWorkshops;
    return m;
}

assets::BuildingTable buildings() {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20503\n  Gfxnr: 0\n  Baugfx: 40\n  Rotate: 1\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Maxlager: 4\n    Ware: 10\n    Rohstoff: 5\n"
        "    Rohmenge: 1\n    Prodmenge: 1\n    Interval: 20\n    Kosten: 25, 10\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Werkzeug: 3\n    Holz: 4\n    Money: 100\n  EndObj\n"
        "EndObj\n"
        "Objekt: HAUS\n"
        "  @Nummer: 1\n  Id: 20511\n  Gfxnr: 10\n  Baugfx: 50\n  Size: 2, 2\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 1\n    Maxlager: 4\n    Ware: 11\n    Rohstoff: 7\n    Workstoff: 8\n"
        "    Rohmenge: 1\n    Prodmenge: 1\n    Interval: 20\n    Kosten: 30, 10\n  EndObj\n"
        "  Objekt: HAUS_BAUKOST\n    Ziegel: 2\n    Money: 200\n  EndObj\n"
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    return std::move(table).value();
}

/// The texts a panel draws.
std::vector<std::string> texts_of(const ui::Panel& panel) {
    std::vector<std::string> out;
    for (const ui::DrawItem& d : panel.draw(kNoFonts)) {
        if (d.kind == ui::DrawItem::Kind::Text && !d.text.empty()) {
            out.push_back(d.text);
        }
    }
    return out;
}

bool shows(const ui::Panel& panel, const std::string& text) {
    const std::vector<std::string> t = texts_of(panel);
    return std::find(t.begin(), t.end(), text) != t.end();
}

bool draws_sprite(const ui::Panel& panel, std::int32_t gfx) {
    const std::vector<ui::DrawItem> items = panel.draw(kNoFonts);
    return std::any_of(items.begin(), items.end(),
                       [&](const ui::DrawItem& d) { return d.kind == ui::DrawItem::Kind::Sprite && d.gfx == gfx; });
}

std::pair<std::int32_t, std::int32_t> centre(const ui::Panel& panel, std::int32_t id) {
    const auto at = panel.position(id);
    REQUIRE(at.has_value());
    return {(*at)[0] + 5, (*at)[1] + 5};
}

struct Build {
    assets::TextTable texts = assets::TextTable::parse("[WERK]\nBaecker\nSchmied\n[ABRISS]\nAbreissen\n");
    ui::BuildMenuDefinition definition = menu();
    assets::BuildingTable table = buildings();
    BuildPanel panel{bau_layout(), definition, &texts};
    std::vector<std::uint32_t> locked;
    BuildPanel::Available available = [this](std::uint32_t id) {
        return std::find(locked.begin(), locked.end(), id) == locked.end();
    };

    void refresh(std::uint8_t rotation = 0) {
        panel.refresh(
            table, available, rotation,
            [](std::int32_t, std::int32_t) { return std::optional<std::pair<std::int32_t, std::int32_t>>{{60, 50}}; },
            assets::Goods{});
    }
    std::optional<BuildPanel::Action> press(std::int32_t id) {
        const auto [x, y] = centre(panel.panel(), id);
        bool consumed = false;
        (void)panel.mouse(x, y, false, available, consumed);  // the mouse moves there first
        auto a = panel.mouse(x, y, true, available, consumed);
        CHECK(consumed);
        return a;
    }
    std::optional<BuildPanel::Action> click(std::int32_t id) {
        const auto [x, y] = centre(panel.panel(), id);
        bool consumed = false;
        auto a = panel.mouse(x, y, true, available, consumed);
        auto b = panel.mouse(x, y, false, available, consumed);
        return b ? b : a;
    }
    /// Lets go over icon `index` of the open pop-up.
    std::optional<BuildPanel::Action> release_on(std::size_t index) {
        REQUIRE(panel.popup() != nullptr);
        const auto [x, y] = centre(*panel.popup(), ui::kPopupSlot + static_cast<std::int32_t>(index));
        bool consumed = false;
        (void)panel.mouse(x, y, true, available, consumed);
        auto a = panel.mouse(x, y, false, available, consumed);
        CHECK(consumed);
        return a;
    }
};

}  // namespace

TEST_CASE("side panel build menu: the current building's name, costs, preview and production chain") {
    Build b;
    b.refresh(1);
    const ui::Panel& p = b.panel.panel();
    CHECK(shows(p, "Baecker"));
    for (const char* cost : {"3", "4", "100", "25"}) {
        CHECK(shows(p, cost));
    }
    // The preview turns with view and building (Rotate), centred in its 160x110 box.
    CHECK(draws_sprite(p, 41));
    const auto at = p.position(31032);
    REQUIRE(at.has_value());
    const std::vector<ui::DrawItem> items = p.draw(kNoFonts);
    CHECK(std::any_of(items.begin(), items.end(), [&](const ui::DrawItem& d) {
        return d.kind == ui::DrawItem::Kind::Sprite && d.gfx == 41 && d.x == (*at)[0] + 50 && d.y == (*at)[1] + 30;
    }));
    // A workshop with one raw material: its raw material and its product, no second input.
    CHECK(draws_sprite(p, 192 + 5));
    CHECK(draws_sprite(p, 192 + 10));
    // Frame and arrow of the input and the product's frame; the second input's group stays hidden.
    CHECK(std::count_if(items.begin(), items.end(),
                        [](const ui::DrawItem& d) { return d.kind == ui::DrawItem::Kind::Sprite && d.gfx == 4; }) == 3);
    CHECK(b.panel.current(b.available) == kBakery);
    CHECK(!b.panel.demolish());
}

TEST_CASE("side panel build menu: a category's pop-up picks a building, an unavailable one is not picked") {
    Build b;
    CHECK(!b.press(kWorkshops).has_value());
    REQUIRE(b.panel.popup_open());
    CHECK(b.panel.popup_category() == kWorkshops);
    auto a = b.release_on(1);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Pick);
    CHECK(a->building == kSmith);
    CHECK(!b.panel.popup_open());
    CHECK(b.panel.current(b.available) == kSmith);
    b.refresh();
    CHECK(shows(b.panel.panel(), "Schmied"));
    CHECK(shows(b.panel.panel(), "2"));              // bricks
    CHECK(draws_sprite(b.panel.panel(), 192 + 8));   // second input
    CHECK(draws_sprite(b.panel.panel(), 192 + 7));   // input
    CHECK(draws_sprite(b.panel.panel(), 192 + 11));  // product

    // The smith is locked: its icon picks nothing, and the menu falls back to the bakery.
    b.locked = {kSmith};
    (void)b.press(kWorkshops);
    CHECK(!b.release_on(1).has_value());
    CHECK(b.panel.current(b.available) == kBakery);
}

TEST_CASE("side panel build menu: another category puts its building in hand when pressed") {
    Build b;
    (void)b.press(kWorkshops);
    REQUIRE(b.release_on(1).has_value());  // the smith in hand
    // The roads' category: the panel shows its remembered road, so the map builds that one too,
    // whether an icon is picked, the pop-up closes beside the icons, or the map is clicked.
    auto a = b.press(kRoads);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Pick);
    CHECK(a->building == kDirtRoad);
    CHECK(b.panel.popup_open());
    CHECK(b.panel.current(b.available) == kDirtRoad);
    bool consumed = false;
    (void)b.panel.mouse(600, 600, false, b.available, consumed);  // the mouse moves beside the icons
    (void)b.panel.mouse(600, 600, true, b.available, consumed);
    CHECK(!b.panel.popup_open());
    CHECK(b.panel.current(b.available) == kDirtRoad);
    // The same category again changes nothing in hand; its pop-up picks as before.
    CHECK(!b.press(kRoads).has_value());
    a = b.release_on(1);
    REQUIRE(a.has_value());
    CHECK(a->building == kStoneRoad);
    // Back to the workshops: the smith remembered there is in hand again.
    a = b.press(kWorkshops);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Pick);
    CHECK(a->building == kSmith);
    REQUIRE(b.release_on(1).has_value());  // the smith again, the pop-up closes
    // Nothing of a category available: the tool is put away.
    b.locked = {kDirtRoad, kStoneRoad};
    a = b.press(kRoads);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Off);
}

TEST_CASE("side panel build menu: with a pop-up open, one press opens another category") {
    Build b;
    // A press and release on the workshops' button, the mouse not moving in between: the pop-up
    // takes the release, the button is let go of all the same.
    const auto [wx, wy] = centre(b.panel.panel(), kWorkshops);
    bool consumed = false;
    (void)b.panel.mouse(wx, wy, true, b.available, consumed);
    (void)b.panel.mouse(wx, wy, false, b.available, consumed);
    REQUIRE(b.panel.popup_open());
    REQUIRE(b.panel.popup_category() == kWorkshops);
    // The next press on the roads (no move first, the pop-up had the mouse) opens them at once.
    const auto [rx, ry] = centre(b.panel.panel(), kRoads);
    const auto a = b.panel.mouse(rx, ry, true, b.available, consumed);
    CHECK(consumed);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Pick);
    CHECK(a->building == kDirtRoad);
    CHECK(b.panel.popup_open());
    CHECK(b.panel.popup_category() == kRoads);
}

TEST_CASE("side panel build menu: a pop-up stands above all category buttons") {
    // Two rows of buttons as in the game: the roads below the workshops.
    assets::GadgetLayout bau = bau_layout();
    for (assets::Gadget& g : bau.gadgets) {
        if (g.id == kRoads) {
            g.pos[1] = 200;
        } else if (g.id >= 31001 && g.id <= 31008) {
            g.pos[1] = 130;
        }
    }
    const assets::TextTable texts = assets::TextTable::parse("[WERK]\nBaecker\nSchmied\n");
    const ui::BuildMenuDefinition definition = menu();
    BuildPanel panel{bau, definition, &texts};
    const BuildPanel::Available all = [](std::uint32_t) { return true; };
    const auto [x, y] = centre(panel.panel(), kRoads);
    bool consumed = false;
    (void)panel.mouse(x, y, true, all, consumed);
    REQUIRE(panel.popup() != nullptr);
    // The pop-up of the lower row ends above the upper row's buttons, which stay free to click.
    const std::vector<ui::DrawItem> drawn = panel.popup()->draw(kNoFonts);
    for (const ui::DrawItem& d : drawn) {
        if (d.kind == ui::DrawItem::Kind::Sprite) {
            CHECK(d.y <= 135);  // the bottom strip and its shadow touch the buttons, as in the original
        }
    }
    (void)panel.mouse(x, y, false, all, consumed);
    const auto [wx, wy] = centre(panel.panel(), kWorkshops);
    const auto a = panel.mouse(wx, wy, true, all, consumed);
    REQUIRE(a.has_value());
    CHECK(a->building == kBakery);
    CHECK(panel.popup_category() == kWorkshops);
}

TEST_CASE("side panel build menu: a right click in the pop-up picks an icon, elsewhere it only closes it") {
    Build b;
    (void)b.press(kWorkshops);
    REQUIRE(b.release_on(1).has_value());  // the smith in hand
    (void)b.press(kWorkshops);
    REQUIRE(b.panel.popup_open());
    // On an icon: picked as by the left button, the pop-up closes.
    const auto [ix, iy] = centre(*b.panel.popup(), ui::kPopupSlot);
    const auto a = b.panel.right_click(ix, iy, b.available);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Pick);
    CHECK(a->building == kBakery);
    CHECK(!b.panel.popup_open());
    CHECK(b.panel.current(b.available) == kBakery);
    // On the category button: the pop-up closes, the category and its building stay.
    (void)b.press(kWorkshops);
    REQUIRE(b.panel.popup_open());
    const auto [cx, cy] = centre(b.panel.panel(), kWorkshops);
    CHECK(!b.panel.right_click(cx, cy, b.available).has_value());
    CHECK(!b.panel.popup_open());
    CHECK(b.panel.panel().selected(kWorkshops));
    CHECK(b.panel.current(b.available) == kBakery);
    // An unavailable icon is not picked, the pop-up closes all the same.
    b.locked.push_back(kSmith);
    (void)b.press(kWorkshops);
    REQUIRE(b.panel.popup_open());
    const auto [lx, ly] = centre(*b.panel.popup(), ui::kPopupSlot + 1);
    CHECK(!b.panel.right_click(lx, ly, b.available).has_value());
    CHECK(!b.panel.popup_open());
    CHECK(b.panel.current(b.available) == kBakery);
    // No pop-up: nothing to do.
    CHECK(!b.panel.right_click(cx, cy, b.available).has_value());
}

TEST_CASE("side panel build menu: the blueprint switch goes back to the building in hand and names it") {
    Build b;
    (void)b.press(kWorkshops);
    REQUIRE(b.release_on(1).has_value());  // the smith
    (void)b.press(kDemolishButton);
    REQUIRE(b.panel.popup_open());
    const auto a = b.release_on(2);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Blueprint);
    CHECK(!b.panel.popup_open());
    CHECK(!b.panel.demolish());
    CHECK(b.panel.current(b.available) == kSmith);
    b.panel.set_blueprint(true);
    b.refresh();
    CHECK(shows(b.panel.panel(), "Blueprint: Schmied"));
    b.panel.set_blueprint(false);
    b.refresh();
    CHECK(!shows(b.panel.panel(), "Blueprint: Schmied"));
    // With the copy tool in hand the menu stays at the tools.
    (void)b.press(kDemolishButton);
    REQUIRE(b.release_on(1).has_value());
    (void)b.press(kDemolishButton);
    REQUIRE(b.release_on(2).has_value());
    CHECK(b.panel.copy());
}

TEST_CASE("side panel build menu: the move tool is the fourth tool, offered where the game allows it") {
    Build b;
    (void)b.press(kDemolishButton);
    REQUIRE(b.panel.popup_open());
    const auto a = b.release_on(3);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Move);
    CHECK(b.panel.moving());
    CHECK(!b.panel.copy());
    b.refresh();
    CHECK(shows(b.panel.panel(), "Move buildings"));
    // Off in the game's settings: the icon picks nothing, demolish stays in hand.
    b.panel.set_moving(false);
    (void)b.press(kDemolishButton);
    CHECK(!b.release_on(3).has_value());
    CHECK(b.panel.demolish());
}

TEST_CASE("side panel build menu: the templates are the fifth tool and take the copy tool") {
    Build b;
    (void)b.press(kDemolishButton);
    REQUIRE(b.panel.popup_open());
    // The row of two icons has the middle of its picture covered; the full row needs no patch.
    CHECK(!b.panel.popup()->position(ui::kPopupPatch).has_value());
    REQUIRE(b.panel.popup()->position(ui::kPopupPatch + 1).has_value());
    const std::vector<ui::DrawItem> drawn = b.panel.popup()->draw(kNoFonts);
    CHECK(std::any_of(drawn.begin(), drawn.end(), [](const ui::DrawItem& d) {
        return d.first_col == ui::kPopupPatchFrom && d.cols == ui::kPopupPatchWidth;
    }));
    const auto a = b.release_on(4);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Templates);
    CHECK(!b.panel.popup_open());
    CHECK(b.panel.copy());
    const ui::BuildCategory tools = b.panel.tools_category(0);
    REQUIRE(tools.rows.size() == 2);  // four icons a row
    REQUIRE(tools.rows[1].size() == 2);
    CHECK(tools.rows[1][0].picture == "open1602:templates");
    CHECK(tools.rows[1][0].name == "Templates");
}

TEST_CASE("side panel build menu: the templates' button opens a pop-up of them above the categories") {
    Build b;
    constexpr std::int32_t kButton = BuildPanel::kTemplatesButton;
    CHECK(!b.click(kButton).has_value());  // no templates: no button
    CHECK(!b.panel.popup_open());

    std::vector<BuildPanel::TemplateIcon> templates{{"Haeuser", kBakery}, {"Strasse", kDirtRoad}, {"Leer", 0}};
    b.panel.set_templates(templates);
    CHECK(!b.click(kButton).has_value());
    REQUIRE(b.panel.popup_open());
    CHECK(b.panel.popup_category() == kButton);
    CHECK(draws_sprite(*b.panel.popup(), 81 + 5));  // the bakery's icon
    // The pop-up ends at the categories, as theirs do.
    const auto slot = b.panel.popup()->position(ui::kPopupSlot);
    const auto category = b.panel.panel().position(kWorkshops);
    REQUIRE(slot.has_value());
    REQUIRE(category.has_value());
    CHECK((*slot)[1] == (*category)[1] - ui::kPopupRowStep + 5);
    // The name under the mouse; a click takes the template and leaves the menu to the viewer.
    const auto [x, y] = centre(*b.panel.popup(), ui::kPopupSlot + 1);
    bool consumed = false;
    (void)b.panel.mouse(x, y, false, b.available, consumed);
    CHECK(b.panel.help({}) == "Strasse");
    const auto a = b.release_on(1);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Template);
    CHECK(a->index == 1);
    CHECK(!b.panel.popup_open());

    // No more than the pop-up holds; a change closes it, none left takes the button away.
    templates.resize(30, {"Mehr", kSmith});
    b.panel.set_templates(templates);
    (void)b.click(kButton);
    REQUIRE(b.panel.popup_open());
    CHECK(b.panel.popup()->position(ui::kPopupSlot + 23).has_value());
    CHECK(!b.panel.popup()->position(ui::kPopupSlot + 24).has_value());
    b.panel.set_templates({});
    CHECK(!b.panel.popup_open());
    CHECK(!b.click(kButton).has_value());
    CHECK(!b.panel.popup_open());
}

TEST_CASE("side panel build menu: the pipette is the sixth tool and gives way to the building it takes") {
    Build b;
    (void)b.press(kDemolishButton);
    REQUIRE(b.panel.popup_open());
    const auto a = b.release_on(5);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Pipette);
    CHECK(!b.panel.popup_open());
    CHECK(b.panel.pipette());
    CHECK(!b.panel.demolish());
    b.refresh();
    CHECK(shows(b.panel.panel(), "Pipette"));
    CHECK(b.panel.tools_category(0).rows[1][1].picture == "open1602:pipette");
    REQUIRE(b.panel.show(kSmith));  // the building clicked on the map
    CHECK(!b.panel.pipette());
    CHECK(b.panel.current(b.available) == kSmith);
}

TEST_CASE("side panel build menu: demolish, rotate and orient to the road") {
    Build b;
    // The demolish button opens the tools' pop-up (Open1602): demolish and copy. Demolish is in
    // hand at once.
    auto a = b.press(kDemolishButton);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Demolish);
    CHECK(b.panel.popup_open());
    a = b.release_on(1);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Copy);
    CHECK(b.panel.copy());
    CHECK(!b.panel.demolish());
    // Pressed again, the button is the demolish button again, not the tool picked last.
    a = b.press(kDemolishButton);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Demolish);
    CHECK(b.panel.demolish());
    a = b.release_on(0);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Demolish);
    CHECK(b.panel.demolish());
    CHECK(!b.panel.copy());
    // A key starts a tool: the menu shows it.
    (void)b.press(kWorkshops);
    b.panel.show_tool(BuildPanel::Tool::Copy);
    CHECK(!b.panel.popup_open());
    CHECK(b.panel.copy());
    b.panel.show_tool(BuildPanel::Tool::Demolish);
    CHECK(b.panel.demolish());
    CHECK(!b.panel.current(b.available).has_value());
    bool consumed = false;
    (void)b.panel.mouse(0, 0, false, b.available, consumed);
    b.refresh();
    CHECK(shows(b.panel.panel(), "Abreissen"));
    CHECK(!shows(b.panel.panel(), "100"));  // no costs

    a = b.click(31021);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Rotate);
    CHECK(a->step == -1);
    a = b.click(31022);
    REQUIRE(a.has_value());
    CHECK(a->step == 1);
    a = b.click(31023);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::OrientToRoad);
    CHECK(a->step == 1);
    a = b.click(31023);
    REQUIRE(a.has_value());
    CHECK(a->step == 0);
}

TEST_CASE("side panel build menu: show() opens a building's category, help names gadgets and icons") {
    Build b;
    (void)b.press(kDemolishButton);
    bool consumed = false;
    (void)b.panel.mouse(0, 0, false, b.available, consumed);
    CHECK(b.panel.show(kSmith));
    CHECK(b.panel.current(b.available) == kSmith);
    CHECK(!b.panel.show(99999));

    std::vector<std::string> leiste(30);
    for (std::size_t i = 0; i < leiste.size(); ++i) {
        leiste[i] = "line " + std::to_string(i);
    }
    const auto [x, y] = centre(b.panel.panel(), 31021);
    (void)b.panel.mouse(x, y, false, b.available, consumed);
    CHECK(b.panel.help(leiste) == "line 13");
    const auto [cx, cy] = centre(b.panel.panel(), kWorkshops);
    (void)b.panel.mouse(cx, cy, false, b.available, consumed);
    CHECK(b.panel.help(leiste) == "line 24");
    // Over an icon of the open pop-up: the building's name.
    (void)b.panel.mouse(cx, cy, true, b.available, consumed);
    REQUIRE(b.panel.popup() != nullptr);
    const auto [ix, iy] = centre(*b.panel.popup(), ui::kPopupSlot);
    (void)b.panel.mouse(ix, iy, true, b.available, consumed);
    CHECK(b.panel.help(leiste) == "Baecker");
}

namespace {

struct Info {
    assets::TextTable texts = assets::TextTable::parse("[GAME]\n" + [] {
        std::string s;
        for (int i = 0; i < 90; ++i) {
            s += "game " + std::to_string(i) + "\n";
        }
        return s;
    }());
    InfoPanel panel{layout(range(57001, 57033), {{57003, "Kind: 2\n  Gfxnr: 60\n"},
                                                 {57004, "Kind: 2\n  Gfxnr: 60\n"},
                                                 {57025, "Kind: 2\n  Gfxnr: 70\n"},
                                                 {57028, "Kind: 2\n  Gfxnr: 3\n"},
                                                 {57031, "Kind: 2\n  Gfxnr: 3\n"},
                                                 {57032, "Kind: 2\n  Gfxnr: 3\n"},
                                                 {57033, "Kind: 2\n  Gfxnr: 3\n"}}),
                    &texts};

    void click(std::int32_t id, std::optional<app::Selection::Kind>* list = nullptr) {
        const auto [x, y] = centre(panel.panel(), id);
        (void)panel.mouse(x, y, true);
        const auto l = panel.mouse(x, y, false);
        if (list != nullptr) {
            *list = l;
        }
    }
};

}  // namespace

TEST_CASE("side panel player status: the figures, the balance icon and the labels") {
    Info i;
    sim::PlayerFigures f;
    f.inhabitants = 1234;
    f.taxes = 56;
    f.running_costs = 78;
    f.balance = -9;
    i.panel.refresh(f, nullptr);
    const ui::Panel& p = i.panel.panel();
    CHECK(shows(p, "game 38"));  // the title
    CHECK(shows(p, "game 15"));  // Einwohner
    CHECK(shows(p, "1234"));
    CHECK(shows(p, "56"));
    CHECK(shows(p, "78"));
    CHECK(shows(p, "-9"));
    CHECK(draws_sprite(p, 71));  // red: the balance is negative
    f.balance = 9;
    i.panel.refresh(f, nullptr);
    CHECK(draws_sprite(i.panel.panel(), 70));
    i.panel.set_points(4321, true);
    CHECK(shows(i.panel.panel(), "4321"));
}

TEST_CASE("side panel player status: the list buttons, the rating and the goods balance button") {
    Info i;
    std::optional<app::Selection::Kind> list;
    i.click(57031, &list);
    CHECK(list == app::Selection::Kind::Diplomacy);
    i.click(57032, &list);
    CHECK(list == app::Selection::Kind::ShipList);
    i.click(57033, &list);
    CHECK(list == app::Selection::Kind::CityList);
    i.panel.set_points(0, true);
    i.click(57028);
    CHECK(i.panel.take_rating());
    CHECK(!i.panel.take_rating());
    i.click(57040);  // Open1602's own crate button
    CHECK(i.panel.take_goods());

    std::vector<std::string> leiste(220);
    leiste[216] = "diplomacy help";
    const auto [x, y] = centre(i.panel.panel(), 57031);
    (void)i.panel.mouse(x, y, false);
    CHECK(i.panel.help(leiste) == "diplomacy help");

    // The question mark over the goods balance's crate lights up with it while it is held.
    const auto [gx, gy] = centre(i.panel.panel(), 57040);
    (void)i.panel.mouse(gx, gy, false);
    CHECK(i.panel.help(leiste) == ui::tr("stats.open_help"));
    CHECK(!i.panel.panel().selected(57041));
    (void)i.panel.mouse(gx, gy, true);
    CHECK(i.panel.panel().selected(57041));
    (void)i.panel.mouse(gx, gy, false);
    CHECK(!i.panel.panel().selected(57041));
}

TEST_CASE("info panel: the crate \"Warenbilanz\" stands between the ships and diplomacy and leaves them their clicks") {
    // The three list buttons where INFO.GAD has them.
    const assets::GadgetLayout gad = assets::parse_gad(
        "GFXINFO = 500\nGFXSHIP = 400\nObjekt: GADGET\n"
        "  @Nummer: 0\n  Id: 57031\n  Kind: 2\n  Gfxnr: 3\n  Pos: 175, 674\n  Size: 67, 85\n"
        "  @Nummer: 1\n  Id: 57032\n  Kind: 2\n  Gfxnr: 4\n  Pos: 99, 675\n  Size: 67, 66\n"
        "  @Nummer: 2\n  Id: 57033\n  Kind: 2\n  Gfxnr: 5\n  Pos: 30, 681\n  Size: 63, 61\nEndObj\n");
    InfoPanel panel{gad, nullptr};
    CHECK(draws_sprite(panel.panel(), 416));  // the crate
    CHECK(draws_sprite(panel.panel(), 503));  // its question mark
    const auto click = [&](std::int32_t x) {
        (void)panel.mouse(x, 710, true);
        const auto list = panel.mouse(x, 710, false);
        return std::make_pair(panel.take_goods(), list);
    };
    CHECK(click(30).second == app::Selection::Kind::CityList);
    CHECK(click(95).second == app::Selection::Kind::ShipList);
    for (const std::int32_t x : {123, 150, 182}) {  // the question mark and the crate
        const auto [goods, list] = click(x);
        CHECK(goods);
        CHECK(!list);
    }
    const auto [goods, list] = click(184);
    CHECK(!goods);
    CHECK(list == app::Selection::Kind::Diplomacy);
}

TEST_CASE("side panel build menu: the quick build menu opens a category's pop-up where it was, inside the map") {
    Build b;
    b.panel.set_scale(1.0);
    // The map lies left of the side panel: (-800, 0) .. (0, 600) relative to it.
    const BuildPanel::Floating at{-400, 300, ui::Rect{-800, 0, 800, 600}};
    const auto a = b.panel.open_category(kRoads, at.x, at.y, b.available, at);
    REQUIRE(a.has_value());  // another category: its remembered building in hand at once
    CHECK(a->kind == BuildPanel::Action::Kind::Pick);
    CHECK(a->building == kDirtRoad);
    REQUIRE(b.panel.popup() != nullptr);
    CHECK(b.panel.popup_floating());
    const auto slot = b.panel.popup()->position(ui::kPopupSlot + 1);
    REQUIRE(slot.has_value());
    CHECK((*slot)[0] < 0);  // over the map, not over the panel
    CHECK(std::abs((*slot)[0] + 400) < 150);
    CHECK(std::abs((*slot)[1] - 300) < 100);
    // Picking from it works as from the panel's pop-up.
    const auto picked = b.release_on(1);
    REQUIRE(picked.has_value());
    CHECK(picked->building == kStoneRoad);
    CHECK(b.panel.popup() == nullptr);

    // Near the map's corner the pop-up stays inside it.
    (void)b.panel.open_category(kWorkshops, -790, 590, b.available, BuildPanel::Floating{-790, 590, at.bounds});
    REQUIRE(b.panel.popup() != nullptr);
    for (const assets::Gadget& g : b.panel.popup()->layout().gadgets) {
        if (g.id != ui::kPopupBackdrop) {
            CHECK(g.pos[0] >= -800);
            CHECK(g.pos[1] + g.size[1] <= 600);
        }
    }
    // A press beside it, anywhere on the map, only closes it.
    bool consumed = false;
    CHECK(!b.panel.mouse(-100, 50, true, b.available, consumed).has_value());
    CHECK(b.panel.popup() == nullptr);
}

TEST_CASE("side panel build menu: the click that opened a pop-up over the map picks nothing in it") {
    Build b;
    b.panel.set_scale(1.0);
    const BuildPanel::Floating at{-400, 300, ui::Rect{-800, 0, 800, 600}};
    (void)b.panel.open_category(kDemolishButton, at.x, at.y, b.available, at);
    REQUIRE(b.panel.popup() != nullptr);
    // MapInput keeps that press to itself: the mouse moves over an icon as if no button were down,
    // and the release does nothing.
    const auto [x, y] = centre(*b.panel.popup(), ui::kPopupSlot + 4);
    bool consumed = false;
    CHECK(!b.panel.mouse(x, y, false, b.available, consumed).has_value());
    CHECK(!b.panel.mouse(x, y, false, b.available, consumed).has_value());
    CHECK(b.panel.popup_open());
    CHECK(b.panel.demolish());
    // The next click picks it.
    const auto a = b.release_on(4);
    REQUIRE(a.has_value());
    CHECK(a->kind == BuildPanel::Action::Kind::Templates);
}

TEST_CASE("side panel build menu: the building picked last is the quick build menu's middle") {
    Build b;
    b.panel.set_scale(1.0);
    CHECK(!b.panel.last_building(b.available).has_value());  // nothing shown yet in this game
    b.refresh();  // the build menu opened: the category it opens with shows its building
    auto shown = b.panel.last_building(b.available);
    REQUIRE(shown.has_value());
    CHECK(shown->id == kBakery);
    (void)b.press(kWorkshops);
    (void)b.release_on(1);
    auto last = b.panel.last_building(b.available);
    REQUIRE(last.has_value());
    CHECK(last->id == kSmith);
    CHECK(last->name == "Schmied");
    (void)b.press(kDemolishButton);  // a tool: the last building stays
    last = b.panel.last_building(b.available);
    REQUIRE(last.has_value());
    CHECK(last->id == kSmith);
    b.locked = {kSmith};  // no longer available: none
    CHECK(!b.panel.last_building(b.available).has_value());
}

TEST_CASE("quick build menu: the part under the mouse or the stick") {
    using app::QuickBuildRing;
    CHECK(QuickBuildRing::part_at(0.0, 0.0, 1.0) == QuickBuildRing::kMiddle);
    CHECK(QuickBuildRing::part_at(0.0, -30.0, 1.0) == QuickBuildRing::kMiddle);  // within the middle
    CHECK(QuickBuildRing::part_at(0.0, -60.0, 1.0) == 0);                        // up
    CHECK(QuickBuildRing::part_at(60.0, -60.0, 1.0) == 1);
    CHECK(QuickBuildRing::part_at(60.0, 0.0, 1.0) == 2);  // right
    CHECK(QuickBuildRing::part_at(0.0, 60.0, 1.0) == 4);  // down
    CHECK(QuickBuildRing::part_at(-60.0, 0.0, 1.0) == 6);
    CHECK(QuickBuildRing::part_at(-60.0, -60.0, 1.0) == 7);
    CHECK(QuickBuildRing::part_at(-5.0, -500.0, 1.0) == 0);                      // beyond the ring still counts
    CHECK(QuickBuildRing::part_at(0.0, -60.0, 2.0) == QuickBuildRing::kMiddle);  // a larger interface
    CHECK(QuickBuildRing::part_of_stick(0.1, 0.2) == QuickBuildRing::kMiddle);
    CHECK(QuickBuildRing::part_of_stick(0.0, -1.0) == 0);
    CHECK(QuickBuildRing::part_of_stick(0.7, 0.7) == 3);
}

TEST_CASE("quick build menu: opens inside the map, aims and remembers that the middle was left") {
    app::QuickBuildRing ring;
    ring.open(5, 5, ui::Rect{0, 0, 800, 600}, 1.0, bau_layout(), 42, 81);
    REQUIRE(ring.is_open());
    CHECK(ring.x() >= app::QuickBuildRing::kRadius);  // moved in from the corner
    CHECK(ring.y() >= app::QuickBuildRing::kRadius);
    CHECK(ring.aimed() == app::QuickBuildRing::kMiddle);
    CHECK(!ring.aimed_category().has_value());
    CHECK(ring.has_middle());
    CHECK(!ring.left_middle());
    ring.aim_at(ring.x() + 100, ring.y());
    CHECK(ring.aimed_category() == app::QuickBuildRing::kOrder[2]);
    CHECK(ring.left_middle());
    ring.aim_at(ring.x(), ring.y());
    CHECK(ring.left_middle());  // stays: a release then picks the middle
    ring.set_label("Wege");
    const std::vector<ui::DrawItem> items = ring.draw(kNoFonts);
    CHECK(std::any_of(items.begin(), items.end(), [](const ui::DrawItem& d) { return d.gfx == 42; }));
    // The categories' buttons without the shadows they cast on the panel; the middle's icon as drawn.
    CHECK(std::any_of(items.begin(), items.end(),
                      [](const ui::DrawItem& d) { return d.kind == ui::DrawItem::Kind::Sprite && d.unshadowed; }));
    CHECK(std::none_of(items.begin(), items.end(), [](const ui::DrawItem& d) { return d.gfx == 42 && d.unshadowed; }));
    ring.close();
    CHECK(!ring.is_open());
    CHECK(ring.draw(kNoFonts).empty());
}
