// SPDX-License-Identifier: GPL-3.0-or-later
// The editor's side panel (editor_panel.hpp): its pages and what their buttons and keys ask for.
#include <algorithm>
#include <array>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "../test_framework.hpp"
#include "editor_chrome.hpp"
#include "editor_panel.hpp"

#include "o1602/sim/climates.hpp"
#include "o1602/sim/player.hpp"
#include "o1602/ui/localization.hpp"

using namespace o1602;
using app::EditorModel;
using app::EditorNewMap;
using app::EditorPanel;
using app::EditorRequest;

namespace {

constexpr std::array<const ui::Font*, ui::kFontSlots> kNoFonts = {nullptr, nullptr, nullptr};

bool shows(const std::vector<ui::DrawItem>& items, const std::string& text) {
    for (const ui::DrawItem& d : items) {
        if (d.kind == ui::DrawItem::Kind::Text && d.text.find(text) != std::string::npos) {
            return true;
        }
    }
    return false;
}

/// Whether a widget as laid out last says `text` (whole, before it is cut to its box).
bool says(const EditorPanel& panel, const std::string& text) {
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text.find(text) != std::string::npos || w.value.find(text) != std::string::npos) {
            return true;
        }
    }
    return false;
}

/// The middle of the widget with `text` as laid out last (a button, or a list's label).
std::optional<std::array<std::int32_t, 2>> find(const EditorPanel& panel, const std::string& text) {
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == text) {
            return std::array<std::int32_t, 2>{w.rect.x + w.rect.w / 2, w.rect.y + w.rect.h / 2};
        }
    }
    return std::nullopt;
}

/// The command of the menu bar (EditorChrome) whose entry says `text`, if one does.
std::optional<app::EditorCommand> menu_command(const std::string& text) {
    for (std::size_t c = 0; c < app::kEditorCommands; ++c) {
        const auto command = static_cast<app::EditorCommand>(c);
        if (ui::tr(app::EditorChrome::command_text(command)) == text) {
            return command;
        }
    }
    return std::nullopt;
}

/// A click on the button that says `text`; where the page has none, the menu bar's entry of that
/// name (the files, undo, the pages of the whole map are there).
std::optional<EditorRequest> click(EditorPanel& panel, const EditorModel& model, const std::string& text,
                                   ui::MouseButton button = ui::MouseButton::Left) {
    panel.layout(model);
    const auto at = find(panel, text);
    if (!at) {
        const auto command = menu_command(text);
        REQUIRE(command.has_value());
        return panel.command(*command, model);
    }
    (void)panel.mouse((*at)[0], (*at)[1], true, model, button);
    return panel.mouse((*at)[0], (*at)[1], false, model, button);
}

std::optional<EditorRequest> click_id(EditorPanel& panel, const EditorModel& model, ui::Form::Id id,
                                      ui::MouseButton button = ui::MouseButton::Left) {
    panel.layout(model);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.id == id) {
            const std::int32_t x = w.rect.x + w.rect.w / 2;
            const std::int32_t y = w.rect.y + w.rect.h / 2;
            (void)panel.mouse(x, y, true, model, button);
            return panel.mouse(x, y, false, model, button);
        }
    }
    REQUIRE(false);
    return std::nullopt;
}

/// Whether the page has a button that says `text` and takes clicks.
bool find_enabled(EditorPanel& panel, const EditorModel& model, const std::string& text) {
    panel.layout(model);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == text && w.enabled && w.id != 0) {
            return true;
        }
    }
    return false;
}

EditorModel document() {
    EditorModel m;
    m.width = 500;
    m.height = 350;
    m.islands = 18;
    m.players = 4;
    return m;
}

}  // namespace

TEST_CASE("editor panel: the document's page tells what the map is and offers the files and undo") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    auto items = panel.draw(m, kNoFonts);
    CHECK(shows(items, "Untitled map"));
    CHECK(shows(items, "500 \xD7 350"));
    CHECK(shows(items, "18"));
    // Nothing to undo yet: the buttons cannot be pressed.
    CHECK(!click(panel, m, "Undo").has_value());
    m.can_undo = true;
    m.file = "Zwei Kuesten";
    m.modified = true;
    items = panel.draw(m, kNoFonts);
    CHECK(shows(items, "Zwei Kuesten *"));
    auto r = click(panel, m, "Undo");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::Undo);
    r = click(panel, m, "Save");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::Save);
    r = click(panel, m, "Leave the editor");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::Close);
    // A world plan: the islands are made when a game starts.
    m.planned_islands = 18;
    CHECK(shows(panel.draw(m, kNoFonts), "18 planned"));
    // Everything lies in the panel's room.
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y >= 200);
        CHECK(w.rect.y + w.rect.h <= 760);
        CHECK(w.rect.x >= 0);
        CHECK(w.rect.x + w.rect.w <= EditorPanel::kWidth);
    }
}

TEST_CASE("editor panel: a new map goes through its sizes, islands and players") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    const EditorModel m = document();
    CHECK(!click(panel, m, "New map").has_value());
    CHECK(panel.page() == EditorPanel::Page::New);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "500 \xD7 350 (as the original)"));
    CHECK(!click(panel, m, "500 \xD7 350 (as the original)").has_value());
    CHECK(panel.new_map().width() == 700);
    // The right button goes back, and round from the first to the last.
    (void)click(panel, m, "700 \xD7 500", ui::MouseButton::Right);
    (void)click(panel, m, "500 \xD7 350 (as the original)", ui::MouseButton::Right);
    CHECK(panel.new_map().width() == 4000);
    (void)click(panel, m, "As in the original");
    CHECK(panel.new_map().islands == EditorNewMap::Islands::Many);
    (void)click(panel, m, "4");
    CHECK(panel.new_map().players == 5);
    const std::uint64_t seed = panel.new_map().seed;
    (void)click(panel, m, "Another world");
    CHECK(panel.new_map().seed != seed);
    const auto r = click(panel, m, "Create");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::New);
    CHECK(r->map.width() == 4000);
    CHECK(r->map.height() == 4000);
    CHECK(r->map.islands == EditorNewMap::Islands::Many);
    CHECK(r->map.players == 5);
    CHECK(panel.page() == EditorPanel::Page::Document);

    // Only sea: no players to choose.
    panel.ask_new(EditorNewMap{});
    (void)click(panel, m, "As in the original");
    (void)click(panel, m, "Many");
    CHECK(panel.new_map().islands == EditorNewMap::Islands::None);
    CHECK(!click(panel, m, "4").has_value());
    CHECK(panel.new_map().players == 4);
    CHECK(panel.back());
    CHECK(panel.page() == EditorPanel::Page::Document);
    CHECK(!panel.back());
}

TEST_CASE("editor panel: the list of files opens one, in pages, with the groups' headings") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    auto r = click(panel, m, "Open");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ListFiles);
    CHECK(panel.page() == EditorPanel::Page::Open);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "There are no scenarios to open."));
    for (int i = 0; i < 3; ++i) {
        m.files.push_back(app::EditorFile{"Own " + std::to_string(i), "Own scenarios"});
    }
    for (int i = 0; i < 20; ++i) {
        m.files.push_back(app::EditorFile{"Game " + std::to_string(i) + ".szs", "Scenarios of the game"});
    }
    auto items = panel.draw(m, kNoFonts);
    CHECK(shows(items, "Own scenarios"));
    CHECK(says(panel, "Scenarios of the game"));
    CHECK(!shows(items, "Game 9.szs"));  // on the next page
    const auto more = find(panel, "More");
    REQUIRE(more.has_value());
    (void)click(panel, m, "More");
    items = panel.draw(m, kNoFonts);
    CHECK(says(panel, "Scenarios of the game"));  // the group goes on: its heading again
    CHECK(shows(items, "Game 9.szs"));
    CHECK(find(panel, "More") == more);  // the buttons where they were: no mouse to move after them
    // The last page: what is left, nothing twice, the buttons still in their place.
    (void)click(panel, m, "More");
    items = panel.draw(m, kNoFonts);
    CHECK(shows(items, "Game 19.szs"));
    CHECK(!shows(items, "Game 17.szs"));
    CHECK(find(panel, "More") == more);
    CHECK(!find_enabled(panel, m, "More"));
    (void)click(panel, m, "Back");
    items = panel.draw(m, kNoFonts);
    CHECK(shows(items, "Game 7.szs"));  // where the page before began
    CHECK(shows(items, "Game 9.szs"));
    r = click(panel, m, "Game 9.szs");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::Open);
    CHECK(r->index == 12);
    CHECK(panel.page() == EditorPanel::Page::Document);
}

TEST_CASE("editor panel: a name is typed to save under, and a taken one replaces that scenario") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.file = "Das Atoll";
    CHECK(!click(panel, m, "Save as").has_value());
    CHECK(panel.typing());
    CHECK(panel.text() == "Das Atoll");
    panel.type("Insel");  // replaces the name offered
    panel.type("n/?");    // what a file's name cannot carry goes when it is saved
    CHECK(panel.text() == "Inseln/?");
    m.own_names = {"inseln"};
    auto items = panel.draw(m, kNoFonts);
    CHECK(shows(items, "Replace"));
    CHECK(says(panel, "saving replaces that scenario"));
    (void)panel.key(8);
    (void)panel.key(8);
    (void)panel.key(8);
    CHECK(panel.text() == "Insel");
    CHECK(shows(panel.draw(m, kNoFonts), "Save"));
    const auto r = panel.key(13);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SaveAs);
    CHECK(r->name == "Insel");
    CHECK(!panel.typing());

    // Escape takes the question back; a name of nothing cannot be saved.
    panel.ask_name("x");
    CHECK(!panel.key(27).has_value());
    CHECK(panel.page() == EditorPanel::Page::Document);
    panel.ask_name(" . ");
    CHECK(panel.text().empty());
    CHECK(!panel.key(13).has_value());
    CHECK(EditorPanel::clean_name("  a<b>:c|d.  ") == "abcd");
    // The devices of Windows are no files.
    CHECK(EditorPanel::clean_name("aux") == "_aux");
    CHECK(EditorPanel::clean_name("Com1.old") == "_Com1.old");
    CHECK(EditorPanel::clean_name("Console") == "Console");
    CHECK(EditorPanel::name_taken(m, "INSELN"));
    CHECK(!EditorPanel::name_taken(m, "Insel"));
}

TEST_CASE("editor panel: a pick on the map shows its properties, Back goes to the document") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.selection = "Island 3";
    m.properties = {{"Size", "40 \xD7 30"}, {"Climate", "North"}};
    CHECK(panel.show_selection());
    CHECK(panel.page() == EditorPanel::Page::Selection);
    auto items = panel.draw(m, kNoFonts);
    CHECK(says(panel, "Island 3"));
    CHECK(says(panel, "40 \xD7 30"));
    CHECK(says(panel, "Climate"));
    CHECK(!click(panel, m, "Back to the map").has_value());
    CHECK(panel.page() == EditorPanel::Page::Document);
    // What was picked is gone: the page says so.
    m.selection.clear();
    m.properties.clear();
    CHECK(panel.show_selection());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Click an island"));
    CHECK(panel.back());
    // A click on the map does not leave a page of the files or of a new map.
    panel.ask_new(EditorNewMap{});
    CHECK(!panel.show_selection());
    CHECK(panel.page() == EditorPanel::Page::New);
}

TEST_CASE("editor panel: music and sound change the game's volumes from the editor") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.music_volume = EditorModel::kVolumeRange / 2;
    m.effect_volume = EditorModel::kVolumeRange;
    // The menu "View" opens the page.
    CHECK(!click(panel, m, "Music and sound ...").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Sound);
    panel.layout(m);
    CHECK(says(panel, "Music and sound"));
    CHECK(says(panel, "50 %"));
    CHECK(says(panel, "100 %"));
    // The switches.
    auto r = click(panel, m, "Music");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SoundSwitch);
    CHECK(r->index == 0);
    CHECK(r->amount == 0);  // on now: off
    m.effects = false;
    r = click(panel, m, "Effects");
    REQUIRE(r.has_value());
    CHECK(r->index == 1);
    CHECK(r->amount == 1);
    // Effects off: their volume and the test sound cannot be changed.
    CHECK(!find_enabled(panel, m, "Test sound"));
    m.effects = true;
    r = click(panel, m, "Test sound");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SoundTest);
    // "-" and "+": the first pair is the music's; the effects are at their loudest already.
    std::vector<std::array<std::int32_t, 2>> minus;
    std::vector<std::array<std::int32_t, 2>> plus;
    std::vector<ui::Rect> sliders;
    panel.layout(m);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        const std::array<std::int32_t, 2> at{w.rect.x + w.rect.w / 2, w.rect.y + w.rect.h / 2};
        if (w.kind == ui::Form::Widget::Kind::Button && w.text == "-") {
            minus.push_back(at);
        } else if (w.kind == ui::Form::Widget::Kind::Button && w.text == "+") {
            plus.push_back(at);
            if (plus.size() == 2) {
                CHECK(!w.enabled);
            }
        } else if (w.kind == ui::Form::Widget::Kind::Slider) {
            sliders.push_back(w.rect);
        }
    }
    REQUIRE(minus.size() == 2);
    REQUIRE(plus.size() == 2);
    REQUIRE(sliders.size() == 2);
    (void)panel.mouse(plus[0][0], plus[0][1], true, m);
    r = panel.mouse(plus[0][0], plus[0][1], false, m);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SoundVolume);
    CHECK(r->index == 0);
    CHECK(r->amount > m.music_volume);
    CHECK(!r->held);
    (void)panel.mouse(minus[1][0], minus[1][1], true, m);
    r = panel.mouse(minus[1][0], minus[1][1], false, m);
    REQUIRE(r.has_value());
    CHECK(r->index == 1);
    CHECK(r->amount < m.effect_volume);
    // The music's slider dragged to its left end: heard while held, saved when let go.
    const ui::Rect s = sliders[0];
    const std::int32_t sy = s.y + s.h / 2;
    (void)panel.mouse(s.x + s.w / 2, sy, true, m);
    r = panel.mouse(s.x - 40, sy, true, m);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SoundVolume);
    CHECK(r->amount == 0);
    CHECK(r->held);
    panel.layout(m);
    CHECK(find(panel, "0 %").has_value());  // the value the knob would give
    r = panel.mouse(s.x - 40, sy, false, m);
    REQUIRE(r.has_value());
    CHECK(r->amount == 0);
    CHECK(!r->held);
    CHECK(panel.back());
    CHECK(panel.page() == EditorPanel::Page::Document);
}

TEST_CASE("editor panel: the overlays go on and off, the check list goes through its pages") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    CHECK(!click(panel, m, "Overlays").has_value());
    CHECK(panel.page() == EditorPanel::Page::View);
    auto r = click(panel, m, "Island numbers");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::Overlay);
    CHECK(r->index == static_cast<std::size_t>(app::EditorOverlay::IslandNumbers));
    CHECK(panel.back());

    r = click(panel, m, "Check");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::Check);
    CHECK(panel.page() == EditorPanel::Page::Check);
    using Line = app::EditorCheckLine;
    m.check.push_back(Line{"For saving", Line::Kind::Heading});
    m.check.push_back(Line{"All right.", Line::Kind::Fine});
    m.check.push_back(Line{"The original's limits (not asked for)", Line::Kind::Heading});
    for (int i = 0; i < 15; ++i) {
        m.check.push_back(Line{"Island " + std::to_string(i + 1) + " has 3 ore deposits", Line::Kind::Note,
                               Line::Target::Island, static_cast<std::size_t>(i)});
    }
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "All right."));
    CHECK(!says(panel, "Island 15 has"));
    CHECK(!click(panel, m, "More").has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Island 15 has"));
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
    }
    // Back leads to the first page as it was, the heading on top.
    CHECK(!click(panel, m, "Back").has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "For saving"));
    CHECK(!find_enabled(panel, m, "Back"));
    CHECK(!click(panel, m, "More").has_value());
    (void)panel.draw(m, kNoFonts);
    // A line that leads somewhere: the island on the map, the mission in the goals dialog.
    r = click(panel, m, "Island 15 has 3 ore deposits");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ShowIsland);
    CHECK(r->index == 14);
    m.check.push_back(Line{"Mission 2 has no goal", Line::Kind::Warning, Line::Target::Goals, 1});
    (void)panel.draw(m, kNoFonts);
    CHECK(!click(panel, m, "Mission 2 has no goal").has_value());
    CHECK(panel.page() == EditorPanel::Page::Goals);
    CHECK(panel.back());
    (void)click(panel, m, "Check");
    (void)panel.draw(m, kNoFonts);
    CHECK(!click(panel, m, "All right.").has_value());  // leads nowhere
    CHECK(panel.page() == EditorPanel::Page::Check);
    CHECK(!click(panel, m, "Back to the map").has_value());
    CHECK(panel.page() == EditorPanel::Page::Document);
}

TEST_CASE("editor panel: new islands are set up and placed, a selected island moves, turns, copies, goes") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    CHECK(!click(panel, m, "Edit islands").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Islands);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Original template"));
    CHECK(says(panel, "Medium (50 \xD7 52)"));
    CHECK(!click(panel, m, "Original template").has_value());
    CHECK(panel.new_island().own_shape);
    CHECK(!click(panel, m, "North").has_value());
    CHECK(panel.new_island().climate == 1);
    CHECK(!click(panel, m, "Medium (50 \xD7 52)").has_value());
    CHECK(panel.new_island().size == 3);
    CHECK(!click(panel, m, "Large (70 \xD7 60)", ui::MouseButton::Right).has_value());
    CHECK(panel.new_island().size == 2);
    // Everything in the room, the button back last.
    panel.set_room(200, 400);
    (void)panel.draw(m, kNoFonts);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 600);
    }
    CHECK(says(panel, "Back"));
    panel.set_room(200, 560);
    const auto seed = panel.new_island().seed;
    CHECK(!click(panel, m, "Another one").has_value());
    CHECK(panel.new_island().seed != seed);
    auto r = click(panel, m, "Place");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::PlaceIsland);
    CHECK(r->island == panel.new_island());
    // While it is placed: a note and a way back.
    m.placing = true;
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "right click cancels"));
    r = click(panel, m, "Cancel");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::StopPlacing);
    m.placing = false;
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
    }

    // An island picked on the map: its buttons, those that need a free island only for one.
    m.selection = "Island 3";
    m.properties = {{"Size", "40 \xD7 30"}, {"Climate", "North"}};
    m.island = 2;
    m.island_free = false;
    CHECK(panel.show_selection());
    CHECK(!click(panel, m, "Turn").has_value());
    CHECK(!click(panel, m, "Delete").has_value());
    r = click(panel, m, "Move");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::MoveIsland);
    CHECK(r->index == 2);
    m.island_free = true;
    r = click(panel, m, "Turn");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::RotateIsland);
    r = click(panel, m, "Copy");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::CopyIsland);
    r = click(panel, m, "Delete");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::RemoveIsland);
    CHECK(r->index == 2);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
    }
}

TEST_CASE("editor panel: the map size page grows and cuts the map, not below what it holds") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.width = 500;
    m.height = 350;
    m.used_width = 112;
    m.used_height = 330;
    CHECK(!click(panel, m, "Change map size").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::WorldSize);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "500 \xD7 350"));
    CHECK(!click(panel, m, "Apply").has_value());  // nothing changed yet
    // Width and height have a pair of buttons each: the first pair is the width's.
    std::vector<ui::Form::Id> more;
    std::vector<ui::Form::Id> less;
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == "+ 50") {
            more.push_back(w.id);
        } else if (w.text == "- 50") {
            less.push_back(w.id);
        }
    }
    REQUIRE(more.size() == 2);
    REQUIRE(less.size() == 2);
    CHECK(!click_id(panel, m, more[0]).has_value());
    CHECK(!click_id(panel, m, less[1]).has_value());
    CHECK(!click_id(panel, m, less[1]).has_value());  // not below 330
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "550 \xD7 330"));
    auto r = click(panel, m, "Apply");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ResizeWorld);
    CHECK(r->width == 550);
    CHECK(r->height == 330);
    CHECK(!click(panel, m, "Fit to content").has_value());
    r = click(panel, m, "Apply");
    REQUIRE(r.has_value());
    CHECK(r->width == 120);
    CHECK(r->height == 340);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
    }
    CHECK(!click(panel, m, "Cancel").has_value());
    CHECK(panel.page() == EditorPanel::Page::Document);
}

TEST_CASE("editor panel: an island's crops are ticked, it is saved, and saved islands are loaded") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.selection = "Island 2";
    m.island = 1;
    m.island_free = true;
    m.island_climate = 0;
    m.island_crops = sim::original_climate_crops(0);
    m.island_fertility = 1U << 2U;  // spices
    CHECK(panel.show_selection());
    auto r = click(panel, m, "Save");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SaveIsland);
    CHECK(r->index == 1);
    CHECK(!click(panel, m, "Crops").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Fertility);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Tobacco: 50 %"));  // a crop of the north
    CHECK(says(panel, "Cotton: 0 %"));
    // Fully, half (swapped: no crop of the north), not at all, fully.
    r = click(panel, m, "Spices: 100 %");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SetFertility);
    CHECK(r->fertility == 0);
    CHECK(r->swapped_crops == 1U << 2U);
    m.island_fertility = r->fertility;
    m.island_swapped_crops = r->swapped_crops;
    r = click(panel, m, "Spices: 50 %");
    REQUIRE(r.has_value());
    CHECK(r->fertility == 0);
    CHECK(r->swapped_crops == 0);
    r = click(panel, m, "Wine: 50 %");
    REQUIRE(r.has_value());
    CHECK(r->fertility == 0);
    CHECK(r->swapped_crops == (1U << 2U | 1U << 5U));
    m.island_swapped_crops = r->swapped_crops;
    r = click(panel, m, "Wine: 0 %");
    REQUIRE(r.has_value());
    CHECK(r->fertility == 1U << 5U);
    CHECK(r->swapped_crops == 1U << 2U);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
    }
    CHECK(!click(panel, m, "Back to the selection").has_value());
    CHECK(panel.page() == EditorPanel::Page::Selection);

    m.selection.clear();
    m.island.reset();
    panel.show_document();
    CHECK(!click(panel, m, "Edit islands").has_value());
    r = click(panel, m, "Load island");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ListIslandFiles);
    REQUIRE(panel.page() == EditorPanel::Page::IslandFiles);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "No islands saved yet"));
    m.files = {app::EditorFile{"Island 1", "Own islands"}, app::EditorFile{"Reef", "Own islands"}};
    r = click(panel, m, "Reef");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::LoadIsland);
    CHECK(r->index == 1);
    CHECK(panel.page() == EditorPanel::Page::Islands);
}

TEST_CASE("editor panel: placeholders are set with a plan, and a selected one moves, changes, goes") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    CHECK(!click(panel, m, "Edit islands").has_value());
    CHECK(!click(panel, m, "Original template").has_value());
    CHECK(!click(panel, m, "Own shape").has_value());
    CHECK(!panel.new_island().placeholder);  // no plan: back to the templates
    m.has_plan = true;
    CHECK(!click(panel, m, "Original template").has_value());
    CHECK(!click(panel, m, "Own shape").has_value());
    CHECK(panel.new_island().placeholder);
    (void)panel.draw(m, kNoFonts);
    auto r = click(panel, m, "Place");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::PlaceIsland);
    CHECK(r->island.placeholder);

    m.selection = "Placeholder 3";
    m.placeholder = 2;
    m.placeholder_climate = 1;
    m.placeholder_size = 4;
    CHECK(panel.show_selection());
    r = click(panel, m, "Move");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::MovePlaceholder);
    CHECK(r->index == 2);
    r = click(panel, m, "South");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ChangePlaceholder);
    CHECK(r->island.climate == 2);
    CHECK(r->island.size == 4);
    r = click(panel, m, "Huge (100 \xD7 90)");
    REQUIRE(r.has_value());
    CHECK(r->island.size == 0);
    r = click(panel, m, "Delete");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::RemovePlaceholder);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
    }
}

TEST_CASE("editor panel: the terrain tools go through their tools, kinds, pieces, turns and brushes") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.terrain_pieces = 3;
    m.terrain_id = 22722;
    (void)panel.choose_tool(app::EditorTool::Brush, m);  // the tool bar's brush
    REQUIRE(panel.page() == EditorPanel::Page::Terrain);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "22722 (1/3)"));
    CHECK(says(panel, "The left button paints"));

    // The tool bar's tool is the page's heading.
    CHECK(says(panel, "Brush for terrain pieces"));
    auto r = panel.choose_tool(app::EditorTool::Land, m);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::Terrain);
    CHECK(r->terrain.tool == app::EditorTerrain::Tool::Land);

    // Selecting and pasting: the copy's buttons in the place of the settings.
    m.terrain.tool = app::EditorTerrain::Tool::Select;
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Nothing copied yet"));
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
        if (w.text == "Copy" || w.text == "Turn copy" || w.text == "Mirror copy") {
            CHECK(!w.enabled);
        }
    }
    m.terrain_selected = true;
    m.clip_width = 12;
    m.clip_height = 9;
    r = click(panel, m, "Copy");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::TerrainCopy);
    r = click(panel, m, "Turn copy");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::TerrainTurn);
    r = click(panel, m, "Mirror copy");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::TerrainMirror);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Copy: 12 \xD7 9 tiles"));
    m.terrain.tool = app::EditorTerrain::Tool::Brush;

    m.terrain.piece = 2;
    m.terrain.rotation = 1;
    r = click(panel, m, "Ground");
    REQUIRE(r.has_value());
    CHECK(r->terrain.group == 1);
    CHECK(r->terrain.piece == 0);  // a new kind starts at its first piece
    CHECK(r->terrain.rotation == 0);

    m.terrain = app::EditorTerrain{};
    r = click(panel, m, "22722 (1/3)", ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->terrain.piece == 2);

    // The turn only for a piece that turns.
    panel.layout(m);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == "0\xB0") {
            CHECK(!w.enabled);
        }
    }
    m.terrain_turns = true;
    r = click(panel, m, "0\xB0");
    REQUIRE(r.has_value());
    CHECK(r->terrain.rotation == 1);

    // The brush: a size bigger and smaller, and its shape.
    r = click(panel, m, "+");
    REQUIRE(r.has_value());
    CHECK(r->terrain.brush == 1);
    CHECK(!find_enabled(panel, m, "-"));  // the smallest already
    m.terrain.brush = 7;
    CHECK(!find_enabled(panel, m, "+"));  // the biggest already
    r = click(panel, m, "-");
    REQUIRE(r.has_value());
    CHECK(r->terrain.brush == 6);
    m.terrain.brush = 0;
    r = click(panel, m, "Round");
    REQUIRE(r.has_value());
    CHECK(r->terrain.shape == 2);
    r = click(panel, m, "Round", ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->terrain.shape == 0);

    // Land and water: only the brush, no kind, piece or turn.
    m.terrain.tool = app::EditorTerrain::Tool::Land;
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Draw land"));
    CHECK(says(panel, "Round"));
    CHECK(!says(panel, "Ground"));
    CHECK(!says(panel, "22722 (1/3)"));
    m.terrain.tool = app::EditorTerrain::Tool::Brush;

    // A piece of several tiles: no brush size, a note of its size.
    m.terrain_width = 4;
    m.terrain_height = 4;
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "A piece of 4 \xD7 4 tiles"));
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
        if (w.text == "+" || w.text == "Round") {
            CHECK(!w.enabled);
        }
    }
    CHECK(!click(panel, m, "Back to the map").has_value());
    CHECK(panel.page() == EditorPanel::Page::Document);
}

TEST_CASE("editor panel: the buildings' tools go through their tools, groups, buildings, turns and owners") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.object_groups = 7;
    m.object_pieces = 4;
    m.object_group = "Farms";
    m.object_name = "Cattle farm";
    m.object_owner = "Merchant";
    m.object_owners = 6;                                 // four players, the natives and the pirates
    (void)panel.choose_tool(app::EditorTool::Build, m);  // the tool bar's buildings
    REQUIRE(panel.page() == EditorPanel::Page::Objects);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Cattle farm"));
    CHECK(says(panel, "Building (1/4)"));  // the number above, the name alone on its button
    CHECK(says(panel, "builds for the owner without costs"));
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
    }

    CHECK(says(panel, "Place buildings"));  // the tool bar's tool is the heading
    auto r = panel.choose_tool(app::EditorTool::Template, m);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::Objects);
    CHECK(r->objects.tool == app::EditorObjects::Tool::Template);

    m.objects.piece = 2;
    m.objects.rotation = 3;
    r = click(panel, m, "Farms");
    REQUIRE(r.has_value());
    CHECK(r->objects.group == 1);
    CHECK(r->objects.piece == 0);  // a new group starts at its first building
    CHECK(r->objects.rotation == 0);
    r = click(panel, m, "Cattle farm", ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->objects.piece == 1);
    m.objects = app::EditorObjects{};

    // The turn only for a building that turns.
    panel.layout(m);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == "0\xB0") {
            CHECK(!w.enabled);
        }
    }
    m.object_turns = true;
    r = click(panel, m, "0\xB0");
    REQUIRE(r.has_value());
    CHECK(r->objects.rotation == 1);

    r = click(panel, m, "Merchant", ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->objects.owner == 5);  // back from the first of six owners, the pirates and natives last

    // Removing needs none of the building's settings.
    m.objects.tool = app::EditorObjects::Tool::Remove;
    panel.layout(m);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == "Farms" || w.text == "Merchant") {
            CHECK(!w.enabled);
        }
    }
    // A map without players has nobody to build for.
    m.objects.tool = app::EditorObjects::Tool::Build;
    m.players = 0;
    m.object_owners = 0;
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "no players to build for"));
    CHECK(!click(panel, m, "Back to the map").has_value());
    CHECK(panel.page() == EditorPanel::Page::Document);
}

TEST_CASE("editor panel: the objects placed lately are offered again, for the owner chosen now") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.object_groups = 7;
    m.object_pieces = 4;
    m.object_group = "Farms";
    m.object_name = "Cattle farm";
    m.object_owner = "Merchant";
    m.object_owners = 4;
    m.objects.owner = 2;
    (void)panel.choose_tool(app::EditorTool::Build, m);
    panel.layout(m);
    CHECK(!says(panel, "Placed lately"));  // nothing placed yet

    app::EditorObjects ship;
    ship.tool = app::EditorObjects::Tool::Ship;
    ship.ship = 3;
    ship.owner = 0;
    m.recent_objects.push_back({ship, "Large warship"});
    app::EditorObjects farm;
    farm.group = 1;
    farm.piece = 2;
    m.recent_objects.push_back({farm, "Sheep farm"});
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Placed lately"));
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
    }
    CHECK(find(panel, "Back to the map").has_value());
    const auto r = click(panel, m, "Large warship");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::Objects);
    CHECK(r->objects.tool == app::EditorObjects::Tool::Ship);
    CHECK(r->objects.ship == 3);
    CHECK(r->objects.owner == 2);  // the owner chosen now, not the one it was placed for
    CHECK(panel.page() == EditorPanel::Page::Objects);
}

TEST_CASE("editor panel: Paint territory chooses the brush, the owner and which way the left button paints") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.object_owner = "Merchant";
    m.object_owners = 4;
    m.objects.tool = app::EditorObjects::Tool::Territory;
    m.object_pieces = 5;
    m.object_name = "5 x 5";
    (void)panel.choose_tool(app::EditorTool::Territory, m);
    REQUIRE(panel.page() == EditorPanel::Page::Objects);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Left button"));
    CHECK(says(panel, "Paints land"));
    CHECK(says(panel, "the right button paints the other way"));
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
    }
    // The left button takes land back, and gives it again.
    auto r = click(panel, m, "Paints land");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::Objects);
    CHECK(r->objects.take_land);
    CHECK(r->objects.tool == app::EditorObjects::Tool::Territory);
    m.objects = r->objects;
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Takes land back"));
    r = click(panel, m, "Takes land back", ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(!r->objects.take_land);
    // Without players there is no city to paint for.
    m.object_owners = 0;
    panel.layout(m);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == "Takes land back") {
            CHECK(!w.enabled);
        }
    }
    // The other tools have no such setting.
    m.object_owners = 4;
    m.objects.tool = app::EditorObjects::Tool::Build;
    (void)panel.draw(m, kNoFonts);
    CHECK(!says(panel, "Left button"));
}

TEST_CASE("editor panel: the tools Ship and Unit choose their type, the way they face and the owner") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.object_groups = 7;
    m.object_group = "Farms";
    m.object_owner = "Merchant";
    m.objects.tool = app::EditorObjects::Tool::Ship;
    m.objects.piece = 2;
    m.objects.ship = 1;
    m.object_pieces = 5;
    m.object_name = "Large trading ship";
    m.object_turns = true;
    m.object_owners = 4;
    (void)panel.choose_tool(app::EditorTool::Build, m);  // the tool bar's buildings
    REQUIRE(panel.page() == EditorPanel::Page::Objects);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Large trading ship"));
    CHECK(says(panel, "Ship (2/5)"));  // the number above, the long name alone on its button
    CHECK(says(panel, "new, empty ship"));
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == "Farms") {
            CHECK(!w.enabled);  // no groups for ships
        }
        CHECK(w.rect.y + w.rect.h <= 760);
    }
    // The type steps the ship, not the building, and keeps the way it faces.
    m.objects.rotation = 2;
    auto r = click(panel, m, "Large trading ship");
    REQUIRE(r.has_value());
    CHECK(r->objects.ship == 2);
    CHECK(r->objects.piece == 2);
    CHECK(r->objects.rotation == 2);
    r = click(panel, m, "180\xB0");
    REQUIRE(r.has_value());
    CHECK(r->objects.rotation == 3);
    r = click(panel, m, "Merchant");
    REQUIRE(r.has_value());
    CHECK(r->objects.owner == 1);

    m.objects.tool = app::EditorObjects::Tool::Unit;
    m.objects.unit = 0;
    m.object_pieces = 4;
    m.object_name = "Musketeer";
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "land unit of the owner"));
    CHECK(says(panel, "Unit (1/4)"));
    r = click(panel, m, "Musketeer", ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->objects.unit == 3);
    CHECK(r->objects.ship == 1);

    // Resources: no owner, no turn.
    m.objects.tool = app::EditorObjects::Tool::Resource;
    m.objects.resource = 3;
    m.object_pieces = 5;
    m.object_name = "Treasure";
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Resource (4/5)"));
    CHECK(says(panel, "a treasure under open ground"));
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == "Merchant" || w.text == "0\xB0") {
            CHECK(!w.enabled);
        }
        CHECK(w.rect.y + w.rect.h <= 760);
    }
    r = click(panel, m, "Treasure");
    REQUIRE(r.has_value());
    CHECK(r->objects.resource == 4);
    CHECK(r->objects.unit == 0);

    // Templates: the user's saved pieces, turned and for an owner.
    m.objects.tool = app::EditorObjects::Tool::Template;
    m.objects.stamp = 0;
    m.object_pieces = 2;
    m.object_name = "Weavers' quarter";
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Template (1/2)"));
    CHECK(says(panel, "builds the template"));
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == "Merchant" || w.text == "0\xB0") {
            CHECK(w.enabled);
        }
        if (w.text == "Farms") {
            CHECK(!w.enabled);
        }
        CHECK(w.rect.y + w.rect.h <= 760);
    }
    r = click(panel, m, "Weavers' quarter");
    REQUIRE(r.has_value());
    CHECK(r->objects.stamp == 1);
    CHECK(r->objects.resource == 3);
    // None saved: where they come from.
    m.object_pieces = 0;
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "No templates. In a game"));
}

TEST_CASE("editor panel: the kind of islands of a new map and the packages' climates") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.landscapes = {"Original", "Varied", "Atolls"};
    CHECK(!click(panel, m, "New map").has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Kind of islands"));
    CHECK(!click(panel, m, "Original").has_value());
    CHECK(!click(panel, m, "Varied").has_value());
    CHECK(panel.new_map().landscape == 2);
    CHECK(!click(panel, m, "Atolls").has_value());
    CHECK(panel.new_map().landscape == 0);
    (void)click(panel, m, "Original", ui::MouseButton::Right);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
    }
    // In a small window the buttons come before the note, which is left out.
    panel.set_room(200, 400);
    (void)panel.draw(m, kNoFonts);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 600);
    }
    CHECK(says(panel, "Create"));
    panel.set_room(200, 560);
    auto r = click(panel, m, "Create");
    REQUIRE(r.has_value());
    CHECK(r->map.landscape == 2);

    // North, south, then the packages' climates; a placeholder only north or south.
    m.climates = {"Tundra"};
    m.has_plan = true;
    m.island_template = "Template 1/51";
    CHECK(!click(panel, m, "Edit islands").has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Template 1/51"));
    // Everything in the room, the button back last.
    panel.set_room(200, 400);
    (void)panel.draw(m, kNoFonts);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 600);
    }
    CHECK(says(panel, "Back"));
    panel.set_room(200, 560);
    const auto seed = panel.new_island().seed;
    CHECK(!click(panel, m, "Another one").has_value());
    CHECK(panel.new_island().seed == seed + 1);  // the next template in turn
    CHECK(!click(panel, m, "North").has_value());
    CHECK(!click(panel, m, "South").has_value());
    CHECK(panel.new_island().climate == 2);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Tundra"));
    r = click(panel, m, "Place");
    REQUIRE(r.has_value());
    CHECK(r->island.climate == 2);
    (void)click(panel, m, "Original template", ui::MouseButton::Right);  // a placeholder
    (void)panel.draw(m, kNoFonts);
    CHECK(panel.new_island().climate == 0);
    CHECK(!says(panel, "Tundra"));
    CHECK(!click(panel, m, "North").has_value());
    CHECK(!click(panel, m, "South").has_value());
    CHECK(!click(panel, m, "By its place").has_value());
    CHECK(panel.new_island().climate == 0);
}

TEST_CASE("editor panel: a building's city is renamed, its stock filled and its owner changed") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.selection = "Kontor";
    app::EditorCity city;
    city.name = "Abemsberg";
    city.owner = "Blue";
    city.room = 30 * 32;
    for (std::uint8_t w = 0; w < 30; ++w) {
        city.goods.push_back(app::EditorGood{w, "Good " + std::to_string(w), w == 3 ? 25U * 32U : 0U});
    }
    m.city = city;
    CHECK(panel.show_selection());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Owner: Blue"));

    // The owner: forward with the left button, back with the right.
    auto r = click(panel, m, "Owner: Blue");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::CityOwner);
    CHECK(r->index == 1);
    r = click(panel, m, "Owner: Blue", ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->index == 0);

    // The name, typed over the old one; Enter renames, back on the selection.
    CHECK(!click(panel, m, "Name").has_value());
    CHECK(panel.page() == EditorPanel::Page::CityName);
    CHECK(panel.typing());
    CHECK(!panel.show_selection());  // a click on the map keeps the name being typed
    panel.type("Neustadt");
    r = panel.key(13);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::RenameCity);
    CHECK(r->name == "Neustadt");
    CHECK(panel.page() == EditorPanel::Page::Selection);

    // The stock: 10 t a click, 1 t a right click, within the room; the rows page.
    CHECK(!click(panel, m, "Stock").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::CityGoods);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Stock of Abemsberg"));
    CHECK(says(panel, "25"));
    // Room for "9999" in the widest font, about 12 units a digit (amounts from 100 t were cut).
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == "25") {
            CHECK(w.rect.w - 2 * ui::kTextPadding >= 4 * 12);
        }
    }
    std::vector<ui::Rect> more;
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
        if (w.text == "+") {
            more.push_back(w.rect);
        }
    }
    REQUIRE(more.size() > 3);
    const auto press = [&](const ui::Rect& at, ui::MouseButton button) {
        const std::int32_t x = at.x + at.w / 2;
        const std::int32_t y = at.y + at.h / 2;
        (void)panel.mouse(x, y, true, m, button);
        return panel.mouse(x, y, false, m, button);
    };
    r = press(more[3], ui::MouseButton::Left);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::CityGoods);
    CHECK(r->index == 3);
    CHECK(r->amount == 30U * 32U);  // 25 t + 10 t, at most the room
    r = press(more[0], ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->index == 0);
    CHECK(r->amount == 32U);
    for (int page = 0; page < 5 && !says(panel, "Good 29"); ++page) {
        CHECK(!click(panel, m, "More").has_value());
        (void)panel.draw(m, kNoFonts);
    }
    CHECK(says(panel, "Good 29"));
    CHECK(!click(panel, m, "Back to the selection").has_value());
    CHECK(panel.page() == EditorPanel::Page::Selection);
}

TEST_CASE("editor panel: a hold of a warship takes a second land unit") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.selection = "Ship";
    const std::uint8_t infantry = assets::unit_ware(assets::figure::kUnitFamilies[0]);
    app::EditorShip ship;
    ship.name = "Elise";
    ship.room = 50 * 32;
    ship.units_per_hold = 2;
    ship.holds = {app::EditorGood{infantry, "Infantry", 50U * 32U, 0, 1}};
    ship.wares = {app::EditorGood{3, "Wood", 0}};
    ship.units = {app::EditorGood{infantry, "Infantry", 0}};
    m.ship = ship;
    CHECK(panel.show_selection());
    (void)panel.draw(m, kNoFonts);
    CHECK(!click(panel, m, "Cargo").has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "1x"));
    CHECK(!click(panel, m, "-").has_value());
    auto r = click(panel, m, "+");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::HoldUnits);
    CHECK(r->index == 0);
    CHECK(r->amount == 2);
    // Full, also where the rule is off by now: only one fewer.
    m.ship->holds[0].units = 2;
    m.ship->units_per_hold = 1;
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "2x"));
    CHECK(!click(panel, m, "+").has_value());
    r = click(panel, m, "-");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::HoldUnits);
    CHECK(r->amount == 1);
}

TEST_CASE("editor panel: a ship's holds are loaded on the page Cargo") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.selection = "Ship";
    app::EditorShip ship;
    ship.name = "Elise";
    ship.room = 50 * 32;
    ship.holds = {app::EditorGood{0, "", 0}, app::EditorGood{5, "Cloth", 20U * 32U}};
    ship.wares = {app::EditorGood{3, "Wood", 0}, app::EditorGood{5, "Cloth", 0}};
    ship.units = {app::EditorGood{assets::unit_ware(assets::figure::kUnitFamilies[0]), "Infantry", 0}};
    m.ship = ship;
    CHECK(panel.show_selection());
    (void)panel.draw(m, kNoFonts);
    CHECK(!click(panel, m, "Cargo").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::ShipCargo);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Cargo of Elise"));
    CHECK(says(panel, "Cloth"));
    // A hold clicked shows the icons of what it can take; the one clicked fills it.
    const auto pick_icon = [&](std::size_t n) {
        std::vector<ui::Rect> icons;
        for (const ui::Form::Widget& w : panel.form().widgets()) {
            if (w.kind == ui::Form::Widget::Kind::Icon) {
                icons.push_back(w.rect);
            }
        }
        REQUIRE(icons.size() == 3);
        (void)panel.mouse(icons[n].x + 2, icons[n].y + 2, true, m, ui::MouseButton::Left);
        return panel.mouse(icons[n].x + 2, icons[n].y + 2, false, m, ui::MouseButton::Left);
    };
    CHECK(!click(panel, m, "Empty").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::ShipWare);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Hold 1: ware"));
    auto r = pick_icon(0);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ShipCargo);
    CHECK(r->index == 0);
    CHECK(r->ware == 3);
    CHECK(r->amount == 50U * 32U);
    REQUIRE(panel.page() == EditorPanel::Page::ShipCargo);
    (void)panel.draw(m, kNoFonts);
    // The right button steps back as before: from empty to the last, the land unit.
    r = click(panel, m, "Empty", ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->ware == assets::unit_ware(assets::figure::kUnitFamilies[0]));
    // Another ware keeps the tons; a land unit fills the hold; "Empty" empties it.
    CHECK(!click(panel, m, "Cloth").has_value());
    (void)panel.draw(m, kNoFonts);
    r = pick_icon(0);
    REQUIRE(r.has_value());
    CHECK(r->index == 1);
    CHECK(r->amount == 20U * 32U);
    (void)panel.draw(m, kNoFonts);
    CHECK(!click(panel, m, "Cloth").has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(!click(panel, m, "Back to the cargo").has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(!click(panel, m, "Cloth").has_value());
    (void)panel.draw(m, kNoFonts);
    r = click(panel, m, "Empty");
    REQUIRE(r.has_value());
    CHECK(r->index == 1);
    CHECK(r->ware == 0);
    CHECK(r->amount == 0);
    (void)panel.draw(m, kNoFonts);
    // Its tons: 10 t more with the left button, within the room.
    std::vector<ui::Rect> more;
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == "+") {
            more.push_back(w.rect);
        }
    }
    REQUIRE(more.size() == 2);
    (void)panel.mouse(more[1].x + 2, more[1].y + 2, true, m, ui::MouseButton::Left);
    r = panel.mouse(more[1].x + 2, more[1].y + 2, false, m, ui::MouseButton::Left);
    REQUIRE(r.has_value());
    CHECK(r->index == 1);
    CHECK(r->ware == 5);
    CHECK(r->amount == 30U * 32U);
    CHECK(!click(panel, m, "Back to the selection").has_value());
    CHECK(panel.page() == EditorPanel::Page::Selection);
}

TEST_CASE("editor panel: a ship is moved, copied and given to another owner; a cart is not") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.selection = "Ship";
    app::EditorShip ship;
    ship.name = "Elise";
    ship.owner = "Red";
    ship.can_change_owner = true;
    m.ship = ship;
    CHECK(panel.show_selection());
    (void)panel.draw(m, kNoFonts);
    auto r = click(panel, m, "Move");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::MoveShip);
    r = click(panel, m, "Copy");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::CopyShip);
    r = click(panel, m, "Owner: Red");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ShipOwner);
    CHECK(r->index == 1);
    r = click(panel, m, "Owner: Red", ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->index == 0);
    // In hand: only putting it back.
    m.placing = true;
    (void)panel.draw(m, kNoFonts);
    CHECK(!says(panel, "Move"));
    r = click(panel, m, "Cancel");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::StopPlacing);
    m.placing = false;
    m.ship->cart = true;
    m.ship->can_change_owner = false;
    (void)panel.draw(m, kNoFonts);
    for (const char* text : {"Move", "Copy", "Owner: Red"}) {
        CHECK(!click(panel, m, text).has_value());
    }
}

TEST_CASE("editor panel: a placeholder by its place, and another like the one selected") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.has_plan = true;
    m.climates = {"Desert"};
    (void)panel.choose_tool(app::EditorTool::Placeholder, m);
    REQUIRE(panel.page() == EditorPanel::Page::Islands);
    (void)panel.draw(m, kNoFonts);
    CHECK(!click(panel, m, "North", ui::MouseButton::Right).has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "By its place"));
    auto r = click(panel, m, "Place");
    REQUIRE(r.has_value());
    CHECK(r->island.placeholder);
    CHECK(r->island.climate == 2);
    // Another shape: not the package's climate of the same number.
    CHECK(!click(panel, m, "Placeholder").has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "North"));

    m.selection = "Placeholder 1";
    m.placeholder = 0;
    m.placeholder_climate = 2;
    m.placeholder_size = 3;
    CHECK(panel.show_selection());
    (void)panel.draw(m, kNoFonts);
    r = click(panel, m, "Place another");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::PlaceIsland);
    CHECK(r->island.placeholder);
    CHECK(r->island.climate == 2);
    CHECK(r->island.size == 3);
}

TEST_CASE("editor panel: a ship offered for sale gets its price in steps of 10 percent") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.selection = "Ship";
    app::EditorShip ship;
    ship.name = "Elise";
    ship.can_sell = true;
    m.ship = ship;
    CHECK(panel.show_selection());
    (void)panel.draw(m, kNoFonts);
    CHECK(!says(panel, "100 %: 0 gold"));  // no price while it is not for sale
    auto r = click(panel, m, "For sale");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ShipSale);
    CHECK(r->index == 1);
    CHECK(r->amount == 128U);
    m.ship->for_sale = true;
    m.ship->sale_factor = 128;
    m.ship->sale_price = 2000;
    (void)panel.draw(m, kNoFonts);
    REQUIRE(says(panel, "100 %: 2000 gold"));
    std::vector<ui::Rect> less;
    std::vector<ui::Rect> more;
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == "-") {
            less.push_back(w.rect);
        } else if (w.text == "+") {
            more.push_back(w.rect);
        }
    }
    REQUIRE(less.size() == 1);
    REQUIRE(more.size() == 1);
    const auto press = [&](const ui::Rect& at, ui::MouseButton button) {
        (void)panel.mouse(at.x + 2, at.y + 2, true, m, button);
        return panel.mouse(at.x + 2, at.y + 2, false, m, button);
    };
    r = press(more[0], ui::MouseButton::Left);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ShipSale);
    CHECK(r->index == 1);
    CHECK(r->amount == 140U);
    r = press(less[0], ui::MouseButton::Left);
    REQUIRE(r.has_value());
    CHECK(r->amount == 116U);
    // The right button: the type's own price again (nothing to do at it).
    CHECK(!press(less[0], ui::MouseButton::Right).has_value());
    m.ship->sale_factor = 200;
    (void)panel.draw(m, kNoFonts);
    r = press(more[0], ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->amount == 128U);
    // Switched off: no longer for sale.
    r = click(panel, m, "For sale");
    REQUIRE(r.has_value());
    CHECK(r->index == 0);
}

TEST_CASE("editor panel: a ship's trade route is set on the page Route") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 700);
    EditorModel m = document();
    m.selection = "Ship";
    app::EditorShip ship;
    ship.name = "Elise";
    ship.room = 50 * 32;
    ship.holds = {app::EditorGood{0, "", 0}, app::EditorGood{0, "", 0}};
    ship.wares = {app::EditorGood{3, "Wood", 0}, app::EditorGood{5, "Cloth", 0}};
    ship.route_targets = {"No stop", "Abemsberg", "Abmont"};
    ship.stops.resize(8);
    for (app::EditorRouteStop& s : ship.stops) {
        s.entries.resize(2);
    }
    m.ship = ship;
    CHECK(panel.show_selection());
    (void)panel.draw(m, kNoFonts);
    CHECK(!click(panel, m, "Route").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::ShipRoute);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Trade route of Elise"));
    CHECK(says(panel, "Stop 1 of 8"));
    // The second stop to the first city.
    CHECK(!click(panel, m, "Stop 1 of 8").has_value());
    (void)panel.draw(m, kNoFonts);
    REQUIRE(says(panel, "Stop 2 of 8"));
    auto r = click(panel, m, "No stop");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ShipRoute);
    CHECK(r->route.what == EditorRequest::Route::What::Target);
    CHECK(r->route.stop == 1);
    CHECK(r->route.target == 1);
    // With the city: a ware, loaded at first, a full hold.
    m.ship->stops[1].target = 2;
    (void)panel.draw(m, kNoFonts);
    r = click(panel, m, "No ware");
    REQUIRE(r.has_value());
    CHECK(r->route.what == EditorRequest::Route::What::Entry);
    CHECK(r->route.entry == 0);
    CHECK(r->route.value.ware == 3);
    CHECK(!r->route.value.unload);
    CHECK(r->route.value.amount == 50U * 32U);
    m.ship->stops[1].entries[0] = app::EditorRouteEntry{3, "Wood", false, 20U * 32U};
    (void)panel.draw(m, kNoFonts);
    r = click(panel, m, "Loads");
    REQUIRE(r.has_value());
    CHECK(r->route.value.unload);
    // Switched on.
    r = click(panel, m, "Runs from the start: no");
    REQUIRE(r.has_value());
    CHECK(r->route.what == EditorRequest::Route::What::Active);
    CHECK(r->route.on);
    CHECK(!click(panel, m, "Back to the selection").has_value());
    CHECK(panel.page() == EditorPanel::Page::Selection);
}

TEST_CASE("editor panel: a city's Kontor sells and buys goods at prices of its own") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.selection = "Kontor";
    app::EditorCity city;
    city.name = "Abemsberg";
    city.owner = "Blue";
    city.room = 50 * 32;
    for (std::uint8_t w = 0; w < 30; ++w) {
        city.goods.push_back(app::EditorGood{w, "Good " + std::to_string(w), 0});
        app::EditorTrade t;
        t.ware = w;
        t.name = "Good " + std::to_string(w);
        t.min_price = 20;
        t.max_price = 70;
        if (w == 2) {
            t.mode = app::EditorTradeMode::Sell;
            t.price = 35;
            t.amount = 5 * 32;
        }
        city.trade.push_back(t);
    }
    city.room = 100 * 32;
    city.sells = 1;
    city.max_sells = 4;
    city.max_buys = 4;
    m.city = city;
    CHECK(panel.show_selection());
    (void)panel.draw(m, kNoFonts);

    // The list: each good with what the Kontor does with it, and the slots it has.
    CHECK(!click(panel, m, "Trade").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::CityTrade);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Trade of Abemsberg"));
    CHECK(says(panel, "sells for 35"));
    CHECK(says(panel, "Sells 1 of 4, buys 0 of 4."));
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
    }

    // A good: sell or buy it; the price 10 a click, 1 a right click, within its range.
    CHECK(!click(panel, m, "Good 2").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::CityWare);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "35 gold"));
    CHECK(says(panel, "Keeps at least"));
    std::vector<ui::Rect> more;
    std::vector<ui::Rect> less;
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == "+") {
            more.push_back(w.rect);
        } else if (w.text == "-") {
            less.push_back(w.rect);
        }
    }
    REQUIRE(more.size() == 3);
    REQUIRE(less.size() == 3);
    const auto press = [&](const ui::Rect& at, ui::MouseButton button) {
        const std::int32_t x = at.x + at.w / 2;
        const std::int32_t y = at.y + at.h / 2;
        (void)panel.mouse(x, y, true, m, button);
        return panel.mouse(x, y, false, m, button);
    };
    auto r = press(more[0], ui::MouseButton::Left);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::CityTrade);
    CHECK(r->index == 2);
    CHECK(r->trade.mode == app::EditorTradeMode::Sell);
    REQUIRE(r->trade.price.has_value());
    CHECK(*r->trade.price == 40);
    CHECK(!r->trade.amount.has_value());
    r = press(less[0], ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(*r->trade.price == 34);
    r = press(more[1], ui::MouseButton::Left);
    REQUIRE(r.has_value());
    REQUIRE(r->trade.amount.has_value());
    CHECK(*r->trade.amount == 10U * 32U);
    r = press(less[1], ui::MouseButton::Left);
    REQUIRE(r.has_value());
    CHECK(*r->trade.amount == 0U);
    // What trade routes leave in store.
    r = press(more[2], ui::MouseButton::Left);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::CityRouteKeep);
    CHECK(r->index == 2);
    CHECK(r->amount == 10U * 32U);

    // Sell again stops the trade, Buy switches to buying.
    r = click(panel, m, "Sell");
    REQUIRE(r.has_value());
    CHECK(r->trade.mode == app::EditorTradeMode::None);
    r = click(panel, m, "Buy");
    REQUIRE(r.has_value());
    CHECK(r->trade.mode == app::EditorTradeMode::Buy);
    CHECK(!r->trade.price.has_value());

    // Back to the list, set back, and back to the selection.
    CHECK(!click(panel, m, "Back to the goods").has_value());
    CHECK(panel.page() == EditorPanel::Page::CityTrade);
    (void)panel.draw(m, kNoFonts);
    r = click(panel, m, "Trade nothing");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::CityTradeReset);
    CHECK(!click(panel, m, "Back to the selection").has_value());
    CHECK(panel.page() == EditorPanel::Page::Selection);

    // A native village: no prices, its village goods to set back to.
    m.city->natives = true;
    m.city->max_sells = 0;
    m.city->max_buys = 0;
    (void)panel.draw(m, kNoFonts);
    CHECK(!click(panel, m, "Trade").has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Village goods"));
    CHECK(!says(panel, "sells for 35"));
    CHECK(says(panel, "sells"));
    CHECK(!click(panel, m, "Good 2").has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(!says(panel, "35 gold"));
    CHECK(says(panel, "Keeps at least"));
}

TEST_CASE("editor panel: the page Players goes through the slots and changes what each is") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    for (std::uint8_t i = 0; i < 4; ++i) {
        app::EditorPlayer p;
        p.slot = i;
        p.name = i == 0 ? "Merlin" : "Computer " + std::to_string(i);
        p.own_name = i == 0 ? "Merlin" : "";
        p.human = i == 0;
        p.banner = i;
        p.money = 20000;
        p.colour = "Blue";
        m.player_slots.push_back(p);
    }
    m.can_add_player = true;
    CHECK(!panel.command(app::EditorCommand::Players, m).has_value());  // the menu bar's "Players"
    REQUIRE(panel.page() == EditorPanel::Page::Players);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Player (1/4)"));
    CHECK(says(panel, "Merlin"));
    CHECK(says(panel, "Human"));
    CHECK(says(panel, "20000 gold"));
    CHECK(find(panel, "Back to the map").has_value());  // at the foot, the note above it
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
        if (w.text == "Remove") {
            CHECK(!w.enabled);  // the first four stay
        }
    }
    // The slot steps on the page alone.
    CHECK(!click(panel, m, "Merlin").has_value());
    CHECK(panel.chosen_player() == 1);
    auto r = click(panel, m, "Computer");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SetPlayer);
    CHECK(r->player.slot == 1);
    CHECK(r->player.human);
    r = click(panel, m, "20000 gold");
    REQUIRE(r.has_value());
    CHECK(r->player.money == 21000);
    r = click(panel, m, "20000 gold", ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->player.money == 19000);
    r = click_id(panel, m, ui::Form::Id{95});  // monuments
    REQUIRE(r.has_value());
    CHECK(r->player.monuments_allowed == 1);
    r = click(panel, m, "Blue");
    REQUIRE(r.has_value());
    CHECK(r->index == 1);  // the next colour
    r = click(panel, m, "Add");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::AddPlayer);

    // A name typed: the slot the page shows; empty is the colour's name.
    panel.layout(m);
    CHECK(!click(panel, m, "Name").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::PlayerName);
    CHECK(panel.typing());
    panel.type("Ada");
    r = panel.key(13);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SetPlayer);
    CHECK(r->index == 3);
    CHECK(r->name == "Ada");
    CHECK(panel.page() == EditorPanel::Page::Players);
    CHECK(!click(panel, m, "Back to the map").has_value());
    CHECK(panel.page() == EditorPanel::Page::Document);
}

TEST_CASE("editor panel: the page Relations sets how two players stand at the start") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    for (std::uint8_t i = 0; i < 3; ++i) {
        app::EditorPlayer p;
        p.slot = i == 2 ? std::uint8_t{7} : i;
        p.name = "Player " + std::to_string(i);
        p.relations.assign(3, app::EditorPlayer::Standing{});
        m.player_slots.push_back(p);
    }
    m.player_slots[0].relations[1].peace = false;  // 0 and 1 at war
    m.player_slots[1].relations[0].peace = false;
    CHECK(!panel.command(app::EditorCommand::Players, m).has_value());
    CHECK(!click(panel, m, "Diplomacy").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Relations);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Player 1"));  // the first other
    CHECK(says(panel, "War"));
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
        if (w.text == "No") {
            CHECK(!w.enabled);  // no trade at war
        }
    }
    auto r = click(panel, m, "War");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SetRelations);
    CHECK(r->player.slot == 0);
    CHECK(r->index == 1);
    REQUIRE(r->player.relations.size() == 1);
    CHECK(r->player.relations[0].peace);
    CHECK(!r->player.relations[0].trade);

    // The next other is slot 7, at peace: a trade treaty.
    CHECK(!click(panel, m, "Player 1").has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Player 2"));
    r = click(panel, m, "No");
    REQUIRE(r.has_value());
    CHECK(r->index == 7);
    CHECK(r->player.relations[0].trade);
    r = click_id(panel, m, ui::Form::Id{189});
    REQUIRE(r.has_value());
    CHECK(r->player.relations[0].alliance);
    // Around past itself to slot 1 again.
    CHECK(!click(panel, m, "Player 2").has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "War"));
    CHECK(!click_id(panel, m, ui::Form::Id{160}).has_value());  // back
    CHECK(panel.page() == EditorPanel::Page::Players);
}

TEST_CASE("editor panel: the page Rules sets the scenario's own settings, page by page") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    for (int i = 0; i < 30; ++i) {
        m.rules.push_back(app::EditorRule{"Setting " + std::to_string(i), "Value " + std::to_string(i), i != 3});
    }
    CHECK(!click(panel, m, "Rules").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Rules);
    // The player's settings: the values are shown, not changed.
    auto r = click(panel, m, "The player's rules");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::RulesPreset);
    CHECK(r->index == 3);
    CHECK(!click(panel, m, "Value 0").has_value());
    m.rules_own = true;
    r = click(panel, m, "Original");
    REQUIRE(r.has_value());
    CHECK(r->index == 1);
    r = click(panel, m, "Value 1", ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::RuleStep);
    CHECK(r->index == 1);
    CHECK(r->amount == 0);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
        if (w.text == "Value 3") {
            CHECK(!w.enabled);
        }
    }
    // The next page goes on where this one ended.
    panel.layout(m);
    int rows = 0;
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        rows += w.text.rfind("Value ", 0) == 0 ? 1 : 0;
    }
    REQUIRE(rows > 0);
    CHECK(!find(panel, "Value 29").has_value());
    for (int page = 0; page < 10 && !find(panel, "Value 29").has_value(); ++page) {
        CHECK(!click(panel, m, "More").has_value());
    }
    // The last page shows what is left, nothing of the page before again.
    CHECK(!find(panel, "Value 0").has_value());
    int lowest = 99;
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text.rfind("Value ", 0) == 0) {
            lowest = std::min(lowest, std::stoi(w.text.substr(6)));
        }
    }
    CHECK(lowest % rows == 0);  // where a page of whole rows begins
    r = click(panel, m, "Value 29");
    REQUIRE(r.has_value());
    CHECK(r->index == 29);
    r = click(panel, m, "The map's own rules");
    REQUIRE(r.has_value());
    CHECK(r->index == 0);  // back to the player's
    CHECK(!click(panel, m, "Back to the map").has_value());
    CHECK(panel.page() == EditorPanel::Page::Document);
}

TEST_CASE("editor panel: the page Random elements counts the plan's entries up and down") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    CHECK(!click(panel, m, "Rules").has_value());
    panel.layout(m);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == "Random elements") {
            CHECK(!w.enabled);  // a world without a plan has none
        }
    }
    m.has_plan = true;
    m.randoms = {{"Villages in the north", 2, 1}, {"Gold", 0, 3}};
    CHECK(!click(panel, m, "Random elements").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Random);
    auto r = click(panel, m, "0 at random, 3 fixed");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::RandomStep);
    CHECK(r->index == 1);
    CHECK(r->amount == 1);
    r = click(panel, m, "2 at random, 1 fixed", ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->index == 0);
    CHECK(r->amount == 0);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
    }
    CHECK(!click(panel, m, "Back to the rules").has_value());
    CHECK(panel.page() == EditorPanel::Page::Rules);
}

TEST_CASE("editor panel: the dice preview shows a roll and only leads back to the plan") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = document();
    m.has_plan = true;
    m.randoms = {{"Gold", 2, 0}};
    CHECK(!click(panel, m, "Rules").has_value());
    CHECK(!click(panel, m, "Random elements").has_value());
    auto r = click(panel, m, "Dice preview");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::RandomRoll);
    // The viewer rolled: the plan waits, the panel shows the roll and nothing else to edit.
    m.previewing = true;
    m.has_plan = false;
    m.preview_roll = 1;
    m.preview_islands = 23;
    panel.layout(m);
    bool roll_shown = false;
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        roll_shown = roll_shown || w.text == "Roll 1, islands: 23";
        CHECK(w.text != "Back to the rules");
        CHECK(w.rect.y + w.rect.h <= 760);
    }
    CHECK(roll_shown);
    r = click(panel, m, "Roll again");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::RandomRoll);
    r = click(panel, m, "Back to the plan");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::RandomPreviewEnd);
    m.previewing = false;
    m.has_plan = true;
    panel.layout(m);
    CHECK(panel.page() == EditorPanel::Page::Random);
}

namespace {

/// A world of four slots, the first human, all at peace without trade.
EditorModel four_players() {
    EditorModel m = document();
    for (std::uint8_t i = 0; i < 4; ++i) {
        app::EditorPlayer p;
        p.slot = i;
        p.name = i == 0 ? "Merlin" : "Computer " + std::to_string(i);
        p.own_name = i == 0 ? "Merlin" : "";
        p.human = i == 0;
        p.banner = i;
        p.money = 20000 + i;
        p.colour = "Colour " + std::to_string(i);
        p.relations.resize(4);
        m.player_slots.push_back(p);
    }
    m.can_add_player = true;
    return m;
}

/// The middle of the n-th widget that says `text`, counted from 0.
std::optional<std::array<std::int32_t, 2>> find_nth(const EditorPanel& panel, const std::string& text, std::size_t n) {
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == text && n-- == 0) {
            return std::array<std::int32_t, 2>{w.rect.x + w.rect.w / 2, w.rect.y + w.rect.h / 2};
        }
    }
    return std::nullopt;
}

std::optional<EditorRequest> click_nth(EditorPanel& panel, const EditorModel& m, const std::string& text, std::size_t n,
                                       ui::MouseButton button = ui::MouseButton::Left) {
    panel.layout(m);
    const auto at = find_nth(panel, text, n);
    REQUIRE(at.has_value());
    (void)panel.mouse((*at)[0], (*at)[1], true, m, button);
    return panel.mouse((*at)[0], (*at)[1], false, m, button);
}

}  // namespace

TEST_CASE("editor panel: the whole map's pages open as dialogs in the window's middle") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(184, 564);
    EditorModel m = four_players();
    // Without the window's size they stay in the column.
    (void)panel.command(app::EditorCommand::Players, m);
    CHECK(!panel.dialog());
    panel.set_screen(1024, 768, 1024 - EditorPanel::kWidth);
    CHECK(panel.dialog());
    const ui::Rect d = panel.dialog_rect();
    CHECK(d.x < 0);  // over the map, left of the column
    // Right of the tool bar, between the menu bar and the status line.
    CHECK(d.x + (1024 - EditorPanel::kWidth) >= 42);
    CHECK(d.x + (1024 - EditorPanel::kWidth) + d.w <= 1024);
    CHECK(d.y >= 26);
    CHECK(d.y + d.h <= 768 - 24);
    for (const auto command : {app::EditorCommand::Players, app::EditorCommand::Rules, app::EditorCommand::WorldSize,
                               app::EditorCommand::Check}) {
        (void)panel.command(command, m);
        CHECK(panel.dialog());
        (void)panel.draw(m, kNoFonts);
        const ui::Rect r = panel.dialog_rect();
        for (const ui::Form::Widget& w : panel.form().widgets()) {
            CHECK(w.rect.x >= r.x);
            CHECK(w.rect.y >= r.y);
            CHECK(w.rect.x + w.rect.w <= r.x + r.w);
            CHECK(w.rect.y + w.rect.h <= r.y + r.h);
        }
    }
    // Back to the map: the column again.
    CHECK(panel.back());
    CHECK(!panel.dialog());
    // A tool's page stays in the column.
    (void)panel.choose_tool(app::EditorTool::Land, m);
    CHECK(!panel.dialog());
}

TEST_CASE("editor panel: the players dialog shows every player in a row and the diplomacy as a table") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(184, 564);
    panel.set_screen(1024, 768, 1024 - EditorPanel::kWidth);
    EditorModel m = four_players();
    (void)panel.command(app::EditorCommand::Players, m);
    (void)panel.draw(m, kNoFonts);
    // Every slot at once, each value on its own button.
    for (const char* text : {"Merlin", "Computer 1", "Computer 2", "Computer 3", "Colour 2", "20003"}) {
        CHECK(find(panel, text).has_value());
    }
    // The third row's kind: its slot changes, not the one chosen before.
    auto r = click_nth(panel, m, "Computer", 1);  // rows 1 to 3 are computers
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SetPlayer);
    CHECK(r->player.slot == 2);
    CHECK(r->player.human);
    CHECK(panel.chosen_player() == 2);
    r = click(panel, m, "20001");
    REQUIRE(r.has_value());
    CHECK(r->player.slot == 1);
    CHECK(r->player.money == 21001);
    // A click on a name renames that player.
    CHECK(!click(panel, m, "Computer 3").has_value());
    CHECK(panel.page() == EditorPanel::Page::PlayerName);
    CHECK(panel.chosen_player() == 3);
    CHECK(panel.dialog());
    CHECK(!click(panel, m, "Cancel").has_value());
    CHECK(panel.page() == EditorPanel::Page::Players);
    r = click(panel, m, "Add");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::AddPlayer);

    // The diplomacy: a cell steps peace, trade, war.
    CHECK(!click(panel, m, "Diplomacy").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Relations);
    (void)panel.draw(m, kNoFonts);
    std::size_t cells = 0;
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        cells += w.text == "Peace" ? 1U : 0U;
    }
    CHECK(cells == 12);                   // four by four, the diagonal left out
    r = click_nth(panel, m, "Peace", 0);  // row 1, column 2
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SetRelations);
    CHECK(r->player.slot == 0);
    CHECK(r->index == 1);
    REQUIRE(r->player.relations.size() == 1);
    CHECK(r->player.relations[0].peace);
    CHECK(r->player.relations[0].trade);
    r = click_nth(panel, m, "Peace", 0, ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(!r->player.relations[0].peace);
    CHECK(!r->player.relations[0].trade);
    m.player_slots[0].relations[1] = {true, true};
    m.player_slots[1].relations[0] = {true, true};
    (void)panel.draw(m, kNoFonts);
    CHECK(find(panel, "Trade").has_value());
    r = click(panel, m, "Trade");
    REQUIRE(r.has_value());
    CHECK(r->player.relations[0].alliance);
    CHECK(r->player.relations[0].trade);
    m.player_slots[0].relations[1] = {true, true, true};
    (void)panel.draw(m, kNoFonts);
    r = click(panel, m, "Alliance");
    REQUIRE(r.has_value());
    CHECK(!r->player.relations[0].peace);
    CHECK(!r->player.relations[0].alliance);
    CHECK(!click(panel, m, "Players").has_value());
    CHECK(panel.page() == EditorPanel::Page::Players);
    CHECK(!click(panel, m, "Close").has_value());
    CHECK(!panel.dialog());
}

TEST_CASE("editor panel: every line of a check list of hundreds leads to its own place") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(0, 760);
    EditorModel m = document();
    CHECK(click(panel, m, "Check").has_value());
    using Line = app::EditorCheckLine;
    for (std::size_t i = 0; i < 320; ++i) {
        m.check.push_back(Line{"Line " + std::to_string(i) + " tells", Line::Kind::Note, Line::Target::Island, i});
    }
    std::size_t reached = 0;
    for (std::size_t i = 0; i < m.check.size(); ++i) {
        (void)panel.draw(m, kNoFonts);
        if (!says(panel, m.check[i].text)) {
            CHECK(!click(panel, m, "More").has_value());
        }
        const auto r = click(panel, m, m.check[i].text);
        REQUIRE(r.has_value());
        CHECK(r->kind == EditorRequest::Kind::ShowIsland);
        reached += r->index == i ? 1U : 0U;
        REQUIRE(panel.page() == EditorPanel::Page::Check);
    }
    CHECK(reached == m.check.size());
}

TEST_CASE("editor panel: the tab Others sets how the players start towards natives, pirates and trader") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(184, 564);
    panel.set_screen(1024, 768, 1024 - EditorPanel::kWidth);
    EditorModel m = four_players();
    m.neutrals = {app::EditorNeutral::Natives, app::EditorNeutral::Pirates, app::EditorNeutral::Trader};
    m.native_villages = true;
    for (app::EditorPlayer& p : m.player_slots) {
        p.towards = {{true, true, 200}, {false, true, 200}, {true, true, 200}};
    }
    (void)panel.command(app::EditorCommand::Players, m);
    CHECK(!click(panel, m, "Others").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Neutrals);
    CHECK(panel.dialog());
    (void)panel.draw(m, kNoFonts);
    for (const char* text : {"Natives", "Goodwill", "Pirates", "Trade at nests", "Trader calls", "Merlin"}) {
        CHECK(find(panel, text).has_value());
    }
    const ui::Rect d = panel.dialog_rect();
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.x + w.rect.w <= d.x + d.w);
        CHECK(w.rect.y + w.rect.h <= d.y + d.h);
    }
    // The natives: trade, war, peace, round; the right button back.
    auto r = click_nth(panel, m, "Trade", 1);  // the second row
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SetNeutral);
    CHECK(r->player.slot == 1);
    CHECK(r->index == static_cast<std::size_t>(app::EditorNeutral::Natives));
    REQUIRE(r->player.towards.size() == 1);
    CHECK(!r->player.towards[0].peace);
    CHECK(!r->player.towards[0].trade);
    r = click_nth(panel, m, "Trade", 0, ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->player.slot == 0);
    CHECK(r->player.towards[0].peace);
    CHECK(!r->player.towards[0].trade);
    // The goodwill steps on; one between the steps goes to the next.
    r = click_nth(panel, m, "200", 0);
    REQUIRE(r.has_value());
    CHECK(r->player.towards[0].goodwill == 500);
    m.player_slots[0].towards[0].goodwill = 300;
    r = click_nth(panel, m, "300", 0, ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->player.towards[0].goodwill == 200);
    // The pirates: war to peace; their nests' trade.
    r = click_nth(panel, m, "War", 2);
    REQUIRE(r.has_value());
    CHECK(r->index == static_cast<std::size_t>(app::EditorNeutral::Pirates));
    CHECK(r->player.slot == 2);
    CHECK(r->player.towards[0].peace);
    CHECK(r->player.towards[0].trade);
    m.player_slots[2].towards[1].peace = true;  // at peace: on to a lasting peace
    r = click_nth(panel, m, "Peace", 0);
    REQUIRE(r.has_value());
    CHECK(r->player.slot == 2);
    CHECK(r->player.towards[0].peace);
    CHECK(r->player.towards[0].lasting);
    m.player_slots[2].towards[1].lasting = true;
    (void)panel.draw(m, kNoFonts);
    CHECK(find(panel, "Lasting peace").has_value());
    r = click_nth(panel, m, "Lasting peace", 0);
    REQUIRE(r.has_value());
    CHECK(!r->player.towards[0].peace);
    CHECK(!r->player.towards[0].lasting);
    r = click_nth(panel, m, "Yes", 0);  // the first row's trade at the nests
    REQUIRE(r.has_value());
    CHECK(r->index == static_cast<std::size_t>(app::EditorNeutral::Pirates));
    CHECK(!r->player.towards[0].trade);
    // The trader stays away from a player.
    r = click_nth(panel, m, "Yes", 1);
    REQUIRE(r.has_value());
    CHECK(r->index == static_cast<std::size_t>(app::EditorNeutral::Trader));
    CHECK(r->player.towards[0].peace);
    CHECK(!r->player.towards[0].trade);

    // Natives without villages have no goodwill to set; a world without pirates has no columns of them.
    m.native_villages = false;
    m.neutrals = {app::EditorNeutral::Natives, app::EditorNeutral::Trader};
    for (app::EditorPlayer& p : m.player_slots) {
        p.towards = {{true, true, 200}, {true, true, 200}};
    }
    (void)panel.draw(m, kNoFonts);
    CHECK(!find(panel, "Pirates").has_value());
    CHECK(!find(panel, "200").has_value());
    r = click_nth(panel, m, "Yes", 0);
    REQUIRE(r.has_value());
    CHECK(r->index == static_cast<std::size_t>(app::EditorNeutral::Trader));
    // Without any of them the tab cannot be chosen.
    m.neutrals.clear();
    panel.layout(m);
    CHECK(panel.page() == EditorPanel::Page::Players);
    CHECK(!click(panel, m, "Close").has_value());
    CHECK(!panel.dialog());
}

TEST_CASE("editor panel: the starting money is typed to the gold, a debt with a minus") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = four_players();
    CHECK(!panel.command(app::EditorCommand::Players, m).has_value());
    CHECK(!click(panel, m, "Type amount").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::PlayerMoney);
    CHECK(panel.typing());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "20000"));
    panel.type("12a34-5");  // replaces the money shown; a minus only in front
    auto r = panel.key(13);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SetPlayer);
    CHECK(r->index == 6);
    CHECK(r->name == "12345");
    CHECK(panel.page() == EditorPanel::Page::Players);

    CHECK(!click(panel, m, "Type amount").has_value());
    panel.type("-500");
    r = panel.key(13);
    REQUIRE(r.has_value());
    CHECK(r->name == "-500");
    // Esc goes back unchanged.
    CHECK(!click(panel, m, "Type amount").has_value());
    CHECK(!panel.key(27).has_value());
    CHECK(panel.page() == EditorPanel::Page::Players);
}

TEST_CASE("editor panel: the page Computers steps when a computer grows cross, off between") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = four_players();
    CHECK(!panel.command(app::EditorCommand::Players, m).has_value());
    CHECK(!click(panel, m, "Computers").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Attitude);
    (void)panel.draw(m, kNoFonts);
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
        if (w.text == "Human") {
            CHECK(!w.enabled);  // a human's attitude: nothing reads it
        }
    }
    CHECK(!click(panel, m, "Merlin").has_value());  // the next slot, a computer
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Computer 1"));
    CHECK(says(panel, "off"));
    auto r = click_id(panel, m, ui::Form::Id{1140});  // itself below a level: on at the first
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SetPlayer);
    CHECK(r->index == 5);
    CHECK(r->player.slot == 1);
    CHECK(r->player.attitude_flags == 0x100);
    CHECK(r->player.own_development == 0);

    m.player_slots[1].attitude_flags = 0x100 | 0x10;
    m.player_slots[1].own_development = 70;  // between two steps: on to the next
    m.player_slots[1].rival_inhabitants = 10000;
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Citizens +18 %"));
    CHECK(says(panel, "10000 inhabitants"));
    r = click_id(panel, m, ui::Form::Id{1140});
    REQUIRE(r.has_value());
    CHECK(r->player.own_development == 80);
    r = click_id(panel, m, ui::Form::Id{1143});  // past the last step: off
    REQUIRE(r.has_value());
    CHECK(r->player.attitude_flags == 0x100);

    // The first island: as the original, at random, each island of the map, round.
    m.islands = 2;
    CHECK(says(panel, "original"));
    r = click_id(panel, m, ui::Form::Id{1144});
    REQUIRE(r.has_value());
    CHECK(r->index == 8);
    CHECK(r->player.first_island == static_cast<std::uint8_t>(sim::FirstIsland::AtRandom));
    m.player_slots[1].first_island = static_cast<std::uint8_t>(sim::FirstIsland::AtRandom);
    (void)panel.draw(m, kNoFonts);
    r = click_id(panel, m, ui::Form::Id{1144});  // then large at random (feedback 17)
    REQUIRE(r.has_value());
    CHECK(r->player.first_island == static_cast<std::uint8_t>(sim::FirstIsland::LargeAtRandom));
    m.player_slots[1].first_island = static_cast<std::uint8_t>(sim::FirstIsland::LargeAtRandom);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "large at random"));
    r = click_id(panel, m, ui::Form::Id{1144});  // then the first island
    REQUIRE(r.has_value());
    CHECK(r->player.first_island == static_cast<std::uint8_t>(sim::FirstIsland::Fixed));
    CHECK(r->player.first_island_index == 0);
    m.player_slots[1].first_island = static_cast<std::uint8_t>(sim::FirstIsland::Fixed);
    m.player_slots[1].first_island_index = 1;
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Island 2"));
    r = click_id(panel, m, ui::Form::Id{1144});  // after the last island: as the original again
    REQUIRE(r.has_value());
    CHECK(r->player.first_island == static_cast<std::uint8_t>(sim::FirstIsland::Original));
    r = click_id(panel, m, ui::Form::Id{1144}, ui::MouseButton::Right);  // back: the first island
    REQUIRE(r.has_value());
    CHECK(r->player.first_island == static_cast<std::uint8_t>(sim::FirstIsland::Fixed));
    CHECK(r->player.first_island_index == 0);
}

TEST_CASE("editor panel: in the column, the page Others shows the slot of the page Players") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(200, 560);
    EditorModel m = four_players();
    m.neutrals = {app::EditorNeutral::Natives, app::EditorNeutral::Pirates, app::EditorNeutral::Trader};
    for (app::EditorPlayer& p : m.player_slots) {
        p.towards = {{true, true, 200}, {false, true, 200}, {true, true, 200}};
    }
    CHECK(!panel.command(app::EditorCommand::Players, m).has_value());
    CHECK(!click(panel, m, "Other parties").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Neutrals);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Merlin"));
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        CHECK(w.rect.y + w.rect.h <= 760);
        if (w.text == "-") {
            CHECK(!w.enabled);  // no villages: no goodwill
        }
    }
    auto r = click(panel, m, "War");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SetNeutral);
    CHECK(r->player.slot == 0);
    CHECK(r->index == static_cast<std::size_t>(app::EditorNeutral::Pirates));
    CHECK(r->player.towards[0].peace);
    // The next slot.
    CHECK(!click(panel, m, "Merlin").has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Computer 1"));
    r = click(panel, m, "Trade");
    REQUIRE(r.has_value());
    CHECK(r->player.slot == 1);
    CHECK(r->index == static_cast<std::size_t>(app::EditorNeutral::Natives));
    CHECK(!r->player.towards[0].peace);
    CHECK(!click_id(panel, m, ui::Form::Id{160}).has_value());  // back
    CHECK(panel.page() == EditorPanel::Page::Players);
}

TEST_CASE("editor panel: the rules dialog shows its settings in two columns") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(184, 564);
    panel.set_screen(1024, 768, 1024 - EditorPanel::kWidth);
    EditorModel m = document();
    m.rules_own = true;
    for (int i = 0; i < 14; ++i) {
        m.rules.push_back(app::EditorRule{"Setting " + std::to_string(i), "Value " + std::to_string(i), true});
    }
    (void)panel.command(app::EditorCommand::Rules, m);
    (void)panel.draw(m, kNoFonts);
    // All fourteen on one page, half of them in the right column.
    std::set<std::int32_t> columns;
    for (int i = 0; i < 14; ++i) {
        const auto at = find(panel, "Value " + std::to_string(i));
        REQUIRE(at.has_value());
        columns.insert((*at)[0]);
    }
    CHECK(columns.size() == 2);
    const auto r = click(panel, m, "Value 9");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::RuleStep);
    CHECK(r->index == 9);
}

TEST_CASE("editor panel: the goals dialog shows a mission's holders and goals, and its text is typed") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(184, 564);
    panel.set_screen(1024, 768, 1024 - EditorPanel::kWidth);
    EditorModel m = document();
    m.max_missions = 16;
    for (int i = 0; i < 4; ++i) {
        app::EditorPlayer p;
        p.slot = static_cast<std::uint8_t>(i);
        p.colour = "Player " + std::to_string(i + 1);
        p.name = p.colour;  // the model names a nameless player by its colour
        m.player_slots.push_back(p);
    }
    (void)panel.command(app::EditorCommand::Goals, m);
    REQUIRE(panel.page() == EditorPanel::Page::Goals);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "no mission yet"));
    auto r = click(panel, m, "+");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::MissionAdd);

    for (int k = 0; k < 2; ++k) {
        app::EditorMission mission;
        mission.text = k == 0 ? "Build three cities." : "";
        for (int i = 0; i < 32; ++i) {
            mission.goals.push_back(app::EditorRule{"Goal " + std::to_string(i),
                                                    "Value " + std::to_string(k) + "." + std::to_string(i), i != 3});
        }
        mission.holders = {k == 0, k == 1, k == 1, k == 1};
        m.missions.push_back(mission);
    }
    r = click(panel, m, "Mission 1");
    CHECK(!r.has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Build three cities."));
    for (const ui::Form::Widget& w : panel.form().widgets()) {
        if (w.text == "Player 1") {
            CHECK(w.on);
        }
        if (w.text == "Player 2") {
            CHECK(!w.on);
        }
    }
    r = click(panel, m, "Player 2");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::MissionHolder);
    CHECK(r->index == 0);
    CHECK(r->amount == 1);

    // The goals in pages, each a step of its value.
    r = click(panel, m, "Value 0.5", ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::GoalStep);
    CHECK(r->index == 0);
    CHECK(r->goal == 5);
    CHECK(r->amount == 0);
    CHECK(!find_enabled(panel, m, "Value 0.3"));
    CHECK(click(panel, m, ">").has_value() == false);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Value 0.31"));

    // The second mission, then its text typed.
    (void)click(panel, m, "Mission 2");
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "No mission text yet"));
    (void)click(panel, m, "Change text");
    REQUIRE(panel.page() == EditorPanel::Page::GoalText);
    CHECK(panel.typing());
    panel.type("Defeat the pirates.");
    r = panel.key(13);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::MissionText);
    CHECK(r->index == 1);
    CHECK(r->name == "Defeat the pirates.");
    CHECK(panel.page() == EditorPanel::Page::Goals);

    r = click(panel, m, "-");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::MissionRemove);
    CHECK(r->index == 1);
}

TEST_CASE("editor panel: the description dialog steps the stars and types the texts") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(184, 564);
    panel.set_screen(1024, 768, 1024 - EditorPanel::kWidth);
    EditorModel m = document();
    const std::vector<std::string> values = {"Two Coasts",
                                             "Zwei Kuesten",
                                             "Found a city.",
                                             "(none)",
                                             "3 of 5 stars",
                                             "Merlin",
                                             "1.0",
                                             "No",
                                             "Peaceful, taken by land",
                                             "No",
                                             "Yes, 3 places for 2 players"};
    for (std::size_t i = 0; i < app::kEditorScenarioRows; ++i) {
        m.scenario_rows.push_back(app::EditorRule{"Row " + std::to_string(i), values[i], true});
        m.scenario_texts.push_back(app::scenario_row_is_text(static_cast<app::EditorScenarioRow>(i)) ? values[i] : "");
    }
    (void)panel.command(app::EditorCommand::Scenario, m);
    REQUIRE(panel.page() == EditorPanel::Page::Scenario);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Row 0"));

    // The stars go a step on each click.
    auto r = click(panel, m, "3 of 5 stars");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ScenarioStep);
    CHECK(r->index == static_cast<std::size_t>(app::EditorScenarioRow::Stars));
    CHECK(r->amount == 1);
    // So do the neutral buildings, hostile or peaceful.
    r = click(panel, m, "Peaceful, taken by land");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ScenarioStep);
    CHECK(r->index == static_cast<std::size_t>(app::EditorScenarioRow::NeutralPeace));
    // And the start places at random.
    r = click(panel, m, "Yes, 3 places for 2 players");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ScenarioStep);
    CHECK(r->index == static_cast<std::size_t>(app::EditorScenarioRow::ShuffleStarts));

    // A text opens the field with the text as it is; Esc leaves it unchanged.
    r = click(panel, m, "Merlin");
    CHECK(!r.has_value());
    REQUIRE(panel.page() == EditorPanel::Page::ScenarioText);
    CHECK(panel.typing());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Row 5"));
    panel.type(" and friends");
    r = panel.key(13);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ScenarioText);
    CHECK(r->index == static_cast<std::size_t>(app::EditorScenarioRow::Author));
    CHECK(r->name == "Merlin and friends");
    CHECK(panel.page() == EditorPanel::Page::Scenario);

    // Shift+Enter breaks a line in an introduction; in a name it stores, as Enter.
    (void)click(panel, m, "Found a city.");
    REQUIRE(panel.page() == EditorPanel::Page::ScenarioText);
    CHECK(!panel.key(10).has_value());
    panel.type("Keep it fed.");
    r = panel.key(13);
    REQUIRE(r.has_value());
    CHECK(r->index == static_cast<std::size_t>(app::EditorScenarioRow::BriefingDe));
    CHECK(r->name == "Found a city.\nKeep it fed.");
    // The caret goes back into the text: what is typed and the line break go in there.
    m.scenario_texts[static_cast<std::size_t>(app::EditorScenarioRow::BriefingDe)] = "Found a city.";
    (void)click(panel, m, "Found a city.");
    REQUIRE(panel.page() == EditorPanel::Page::ScenarioText);
    for (int i = 0; i < 5; ++i) {
        CHECK(!panel.key(ui::kKeyLeft).has_value());
    }
    panel.type("new ");
    CHECK(!panel.key(ui::kKeyEnd + ui::kKeyShift).has_value());
    CHECK(!panel.key(10).has_value());  // in place of the selected "city."
    panel.type("town.");
    r = panel.key(13);
    REQUIRE(r.has_value());
    CHECK(r->name == "Found a new \ntown.");
    (void)click(panel, m, "Two Coasts");
    REQUIRE(panel.page() == EditorPanel::Page::ScenarioText);
    r = panel.key(10);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ScenarioText);
    CHECK(r->name == "Two Coasts");
}

TEST_CASE("editor panel: the page Find lists what holds the text and goes there") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(184, 564);
    EditorModel m = document();
    CHECK(!panel.command(app::EditorCommand::Find, m).has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Find);
    CHECK(panel.typing());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Type the name"));
    CHECK(!panel.key(13).has_value());  // nothing typed: nowhere to go
    panel.type("Hav");
    CHECK(panel.find_text() == "Hav");
    m.found = {"City Havn (island 3)", "Ship Havfrue"};
    (void)panel.draw(m, kNoFonts);
    auto r = click(panel, m, "Ship Havfrue");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::FindGo);
    CHECK(r->index == 1);
    r = panel.key(13);
    REQUIRE(r.has_value());
    CHECK(r->index == 0);
    CHECK(!panel.key(27).has_value());
    CHECK(panel.page() == EditorPanel::Page::Document);
    CHECK(panel.find_text().empty());
}

TEST_CASE("editor panel: the page Markers lists the markers, renames and deletes the one selected") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(184, 564);
    EditorModel m = document();
    CHECK(!panel.choose_tool(app::EditorTool::Marker, m).has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Markers);
    CHECK(panel.active_tool(m) == app::EditorTool::Marker);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "No markers yet."));
    m.markers = {{"harbour", "point 41, 32", true}, {"coast", "area 40, 30, 8 \xd7 6"}};
    (void)panel.draw(m, kNoFonts);
    auto r = click(panel, m, "coast");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::MarkerSelect);
    CHECK(r->index == 1);
    m.marker = 1;
    (void)panel.draw(m, kNoFonts);
    r = click(panel, m, "Delete");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::MarkerRemove);
    CHECK(r->index == 1);
    // Only a point can be a start place of ships; one that is shows so.
    CHECK(!click(panel, m, "Make ship start place").has_value());
    m.marker = 0;
    r = click(panel, m, "Make ship start place");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::MarkerShipStart);
    CHECK(r->index == 0);
    m.markers[0].ship_start = true;
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Ship start place"));
    m.marker = 1;
    CHECK(!click(panel, m, "Rename").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::MarkerName);
    CHECK(panel.typing());
    panel.type("Bad Name");             // typed over the name offered
    CHECK(!panel.key(13).has_value());  // not a marker's name
    (void)panel.key(1);
    panel.type("east_coast");
    r = panel.key(13);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::MarkerRename);
    CHECK(r->index == 1);
    CHECK(r->name == "east_coast");
    CHECK(panel.page() == EditorPanel::Page::Markers);
}

TEST_CASE("editor panel: the dialog Script loads, reloads and removes the scenario's script") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(184, 564);
    EditorModel m = document();
    CHECK(!panel.command(app::EditorCommand::Script, m).has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Script);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "no script"));
    CHECK(!click(panel, m, "Remove").has_value());  // nothing to remove
    m.script_bytes = 2048;
    m.script_lines = 70;
    m.script_file = "quest.lua";
    m.script_reload = true;
    m.script_problem = "scenario:3: 'then' expected";
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "70 lines, 2 KB"));
    CHECK(says(panel, "Error in the script: scenario:3: 'then' expected"));
    auto r = click(panel, m, "Reload");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ScriptReload);
    r = click(panel, m, "Remove");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ScriptRemove);
    r = click(panel, m, "Load");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ListScripts);
    REQUIRE(panel.page() == EditorPanel::Page::ScriptFiles);
    m.files = {{"quest.lua", "Own scripts"}};
    (void)panel.draw(m, kNoFonts);
    r = click(panel, m, "quest.lua");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::ScriptLoad);
    CHECK(r->index == 0);
    CHECK(panel.page() == EditorPanel::Page::Script);
}

TEST_CASE("editor panel: a slot's faction goes round the packages' factions, in the column and the table") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(184, 564);
    EditorModel m = four_players();
    for (app::EditorPlayer& p : m.player_slots) {
        p.faction_name = "Settlers";
    }
    CHECK(!panel.command(app::EditorCommand::Players, m).has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(!says(panel, "Faction"));  // the settlers alone: no choice
    m.slot_factions = {0, 4, 5};
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Faction"));
    auto r = click(panel, m, "Settlers");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SetPlayer);
    CHECK(r->index == 4);
    CHECK(r->player.faction == 4);
    r = click(panel, m, "Settlers", ui::MouseButton::Right);
    REQUIRE(r.has_value());
    CHECK(r->player.faction == 5);  // back round to the last

    // The table has a column of them: the third row's cell.
    panel.set_screen(1024, 768, 1024 - EditorPanel::kWidth);
    (void)panel.draw(m, kNoFonts);
    r = click_nth(panel, m, "Settlers", 2);
    REQUIRE(r.has_value());
    CHECK(r->index == 4);
    CHECK(r->player.slot == 2);
    CHECK(r->player.faction == 4);
}

TEST_CASE("editor panel: the scenario's packages listed, and the scenario saved into a package") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(184, 564);
    EditorModel m = document();
    m.packages = {{"hansa 1.2", "installed", true}, {"spice", "missing", false}};
    CHECK(!panel.command(app::EditorCommand::Scenario, m).has_value());
    CHECK(!click(panel, m, "Packages (2)").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Packages);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "hansa 1.2"));
    CHECK(says(panel, "missing"));
    CHECK(!click(panel, m, "Back").has_value());
    CHECK(panel.page() == EditorPanel::Page::Scenario);

    // No package as a folder: nothing to save into.
    CHECK(!click(panel, m, "Save to a package \x85").has_value());
    REQUIRE(panel.page() == EditorPanel::Page::PackageSave);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "No package is installed as a folder."));
    CHECK(!click(panel, m, "Cancel").has_value());
    CHECK(panel.page() == EditorPanel::Page::Scenario);

    m.package_folders = {"hansa", "north"};
    m.package_folder = 0;
    m.package_name = "harbour";
    m.package_scenarios = {"north:islands"};
    CHECK(!panel.command(app::EditorCommand::SavePackage, m).has_value());
    REQUIRE(panel.page() == EditorPanel::Page::PackageSave);
    CHECK(panel.typing());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "hansa"));
    CHECK(!click(panel, m, "hansa").has_value());  // the next package
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "north"));
    panel.type("Islands!");
    CHECK(!panel.key(13).has_value());  // not a scenario's name
    (void)panel.key(1);
    panel.type("islands");
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "Replace"));  // the package has it already
    auto r = panel.key(13);
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::SavePackage);
    CHECK(r->index == 1);
    CHECK(r->name == "islands");
    CHECK(panel.page() == EditorPanel::Page::Scenario);
}

TEST_CASE("editor panel: the dialog Campaign adds the scenario to a campaign of its package") {
    ui::set_language("en");
    EditorPanel panel;
    panel.set_room(184, 564);
    EditorModel m = document();
    CHECK(!panel.command(app::EditorCommand::Campaign, m).has_value());
    REQUIRE(panel.page() == EditorPanel::Page::Campaign);
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "First save the map as a package's scenario"));

    // A new campaign: its name typed.
    m.package_scenario = "hansa:north";
    CHECK(!panel.command(app::EditorCommand::Campaign, m).has_value());
    CHECK(panel.typing());
    panel.type("Frost!");
    (void)panel.draw(m, kNoFonts);
    CHECK(!find_enabled(panel, m, "Add as part 1"));
    (void)panel.key(1);
    panel.type("frost");
    auto r = click(panel, m, "Add as part 1");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::CampaignAdd);
    CHECK(r->name == "frost");

    // The campaign listed now: the map is its part 2 and can be taken out again.
    m.campaigns = {{"frost", {"hansa:south", "hansa:north"}}};
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "2. north (this map)"));
    CHECK(!find_enabled(panel, m, "Add as part 3"));
    r = click(panel, m, "Take out");
    REQUIRE(r.has_value());
    CHECK(r->kind == EditorRequest::Kind::CampaignRemove);
    CHECK(r->name == "frost");
    // The next choice is a new campaign again.
    CHECK(!click(panel, m, "frost").has_value());
    (void)panel.draw(m, kNoFonts);
    CHECK(says(panel, "New campaign"));
}

TEST_CASE("editor panel: a team on the page Diplomacy, a strength on the page Computers") {
    ui::set_language("en");
    EditorModel m = four_players();
    for (app::EditorPlayer& p : m.player_slots) {
        p.level_name = "As in the game";
    }
    for (const bool wide : {false, true}) {
        EditorPanel panel;
        panel.set_room(200, 560);
        if (wide) {
            panel.set_screen(1024, 768, 1024 - EditorPanel::kWidth);
        }
        CHECK(!panel.command(app::EditorCommand::Players, m).has_value());
        CHECK(!click(panel, m, "Diplomacy").has_value());
        REQUIRE(panel.page() == EditorPanel::Page::Relations);
        (void)panel.draw(m, kNoFonts);
        auto r = click_nth(panel, m, "None", 0);
        REQUIRE(r.has_value());
        CHECK(r->kind == EditorRequest::Kind::SetPlayer);
        CHECK(r->index == 10);
        CHECK(r->player.slot == 0);
        CHECK(r->player.team == 1);
        r = click_nth(panel, m, "None", 0, ui::MouseButton::Right);
        REQUIRE(r.has_value());
        CHECK(r->player.team == 4);  // as many teams as players
        // Teams fix how their players stand.
        EditorModel bound = m;
        bound.player_slots[0].relations[1] = {false, false, false, true};
        bound.player_slots[1].relations[0] = {false, false, false, true};
        (void)panel.draw(bound, kNoFonts);
        CHECK(!click(panel, bound, "War").has_value());
    }
    EditorPanel panel;
    panel.set_room(200, 560);
    CHECK(!panel.command(app::EditorCommand::Players, m).has_value());
    CHECK(!click(panel, m, "Computers").has_value());
    CHECK(!click(panel, m, "Merlin").has_value());
    auto r = click(panel, m, "As in the game");
    REQUIRE(r.has_value());
    CHECK(r->index == 9);
    CHECK(r->player.slot == 1);
    CHECK(r->player.ai_level == 1);
}
