// SPDX-License-Identifier: GPL-3.0-or-later
#include "editor_panel.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <tuple>

#include "editor_panel_parts.hpp"

#include "o1602/assets/package_scenarios.hpp"
#include "o1602/sim/limits.hpp"
#include "o1602/sim/scenario_data.hpp"
#include "o1602/sim/ships.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/world.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

constexpr std::size_t kMaxMissionText = 1000;  ///< the longest text of a mission, as the editor's

/// A click on "-" or "+" beside a volume: a twentieth of the slider.
constexpr std::uint32_t kVolumeStep = EditorModel::kVolumeRange / 20;

/// The dialogs' widths at most: wide for tables, narrow for the other pages.
constexpr std::int32_t kWideDialog = 980;
constexpr std::int32_t kNarrowDialog = 560;
/// Below this width the dialogs keep the column's forms.
constexpr std::int32_t kWideForm = 600;

constexpr std::array<const char*, kEditorOverlays> kOverlayTexts = {"editor.view.owners", "editor.view.island_numbers",
                                                                    "editor.view.coordinates"};

constexpr std::array<const char*, 4> kIslandTexts = {"editor.new.islands.none", "editor.new.islands.few",
                                                     "editor.new.islands.normal", "editor.new.islands.many"};

/// Whether a page goes back and on by the rows it shows (else by kRows).
bool paged_by_rows(EditorPanel::Page page) noexcept {
    using P = EditorPanel::Page;
    return page == P::Check || page == P::CityGoods || page == P::CityTrade || page == P::Rules || page == P::Random ||
           page == P::Goals || page == P::Open || page == P::IslandFiles || page == P::ScriptFiles ||
           page == P::Players || page == P::Relations || page == P::Neutrals || page == P::Attitude;
}

/// The lines a list of files takes: a line each, and one for each group's heading.
std::size_t file_lines(const std::vector<EditorFile>& files) {
    std::size_t lines = 0;
    const std::string* group = nullptr;
    for (const EditorFile& file : files) {
        if (group == nullptr || file.group != *group) {
            group = &file.group;
            ++lines;
        }
        ++lines;
    }
    return lines;
}

constexpr std::array<std::pair<EditorTool, EditorTerrain::Tool>, 10> kTerrainTools = {{
    {EditorTool::Land, EditorTerrain::Tool::Land},
    {EditorTool::Water, EditorTerrain::Tool::Water},
    {EditorTool::Coast, EditorTerrain::Tool::Coast},
    {EditorTool::Brush, EditorTerrain::Tool::Brush},
    {EditorTool::Random, EditorTerrain::Tool::Random},
    {EditorTool::Fill, EditorTerrain::Tool::Fill},
    {EditorTool::Replace, EditorTerrain::Tool::Replace},
    {EditorTool::Pipette, EditorTerrain::Tool::Pipette},
    {EditorTool::Area, EditorTerrain::Tool::Select},
    {EditorTool::Paste, EditorTerrain::Tool::Paste},
}};

constexpr std::array<std::pair<EditorTool, EditorObjects::Tool>, 7> kObjectTools = {{
    {EditorTool::Build, EditorObjects::Tool::Build},
    {EditorTool::Template, EditorObjects::Tool::Template},
    {EditorTool::Ship, EditorObjects::Tool::Ship},
    {EditorTool::Unit, EditorObjects::Tool::Unit},
    {EditorTool::Resource, EditorObjects::Tool::Resource},
    {EditorTool::Remove, EditorObjects::Tool::Remove},
    {EditorTool::Territory, EditorObjects::Tool::Territory},
}};

/// The slider's place for a volume, and the volume for a place of the knob.
double volume_position(std::uint32_t volume) noexcept {
    return std::clamp(static_cast<double>(volume) / EditorModel::kVolumeRange, 0.0, 1.0);
}
std::uint32_t volume_at(double position) noexcept {
    return static_cast<std::uint32_t>(std::lround(std::clamp(position, 0.0, 1.0) * EditorModel::kVolumeRange));
}

}  // namespace

std::uint64_t next_seed(std::uint64_t seed) {
    return seed * 6364136223846793005ULL + 1442695040888963407ULL;
}

std::string count(std::size_t n) {
    return std::to_string(n);
}

std::size_t step(std::size_t value, std::size_t n, bool forward) {
    return forward ? (value + 1) % n : (value + n - 1) % n;
}

std::string EditorPanel::clean_name(std::string_view name) {
    std::string out;
    for (const char c : name) {
        const auto u = static_cast<unsigned char>(c);
        // What Windows refuses in a file's name, and the control characters.
        if (u < 0x20 || u == 0x7F || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos) {
            continue;
        }
        out.push_back(c);
    }
    const auto first = out.find_first_not_of(" .");
    if (first == std::string::npos) {
        return {};
    }
    const auto last = out.find_last_not_of(" .");
    out = out.substr(first, last - first + 1);
    // The names of Windows' devices, whatever follows a dot, open the device and no file.
    std::string stem = out.substr(0, out.find('.'));
    std::transform(stem.begin(), stem.end(), stem.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    const bool numbered =
        stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) && stem[3] >= '1' && stem[3] <= '9';
    if (numbered || stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL") {
        out.insert(out.begin(), '_');
    }
    if (out.size() > kMaxName) {
        out.resize(kMaxName);
    }
    return out;
}

bool EditorPanel::name_taken(const EditorModel& model, std::string_view name) {
    const auto lower = [](std::string_view s) {
        std::string out(s);
        std::transform(out.begin(), out.end(), out.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    };
    const std::string wanted = lower(name);
    return std::any_of(model.own_names.begin(), model.own_names.end(),
                       [&](const std::string& n) { return lower(n) == wanted; });
}

void EditorPanel::show_document() noexcept {
    m_page = Page::Document;
    m_form.set_focus(std::nullopt);
}

void EditorPanel::ask_name(std::string_view name) {
    m_page = Page::SaveAs;
    m_text = clean_name(name);
    m_form.set_focus(kField);
    m_form.select_all();  // what is typed replaces the name offered
}

bool EditorPanel::show_selection() noexcept {
    if (m_page == Page::New || m_page == Page::Open || m_page == Page::SaveAs || m_page == Page::CityName ||
        m_page == Page::ShipName || m_page == Page::PlayerName || m_page == Page::PlayerMoney ||
        m_page == Page::GoalText || m_page == Page::ScenarioText || m_page == Page::Markers ||
        m_page == Page::MarkerName) {
        return false;
    }
    m_page = Page::Selection;
    m_form.set_focus(std::nullopt);
    return true;
}

void EditorPanel::ask_new(const EditorNewMap& map) {
    m_page = Page::New;
    m_new = map;
    m_new.players = std::clamp<std::uint8_t>(m_new.players, 1, static_cast<std::uint8_t>(sim::kMaxPlayers));
    m_form.set_focus(std::nullopt);
}

bool EditorPanel::back() noexcept {
    if (m_page == Page::Document) {
        return false;
    }
    show_document();
    return true;
}

std::optional<EditorRequest> EditorPanel::command(EditorCommand command, const EditorModel& model) {
    m_form.set_focus(std::nullopt);
    switch (command) {
        case EditorCommand::New:
            return press(kNew, model, true);
        case EditorCommand::Open:
            return press(kOpen, model, true);
        case EditorCommand::Save:
            return press(kSave, model, true);
        case EditorCommand::SaveAs:
            return press(kSaveAs, model, true);
        case EditorCommand::Close:
            return press(kClose, model, true);
        case EditorCommand::Undo:
            return model.can_undo ? press(kUndo, model, true) : std::nullopt;
        case EditorCommand::Redo:
            return model.can_redo ? press(kRedo, model, true) : std::nullopt;
        case EditorCommand::View:
            return press(kView, model, true);
        case EditorCommand::Islands:
            m_island.placeholder = false;
            return press(kIslandPage, model, true);
        case EditorCommand::WorldSize:
            return press(kWorldSizePage, model, true);
        case EditorCommand::Random:
            return press(kRandomPage, model, true);
        case EditorCommand::Preview:
            if (!model.has_plan && !model.previewing) {
                return std::nullopt;
            }
            m_page = Page::Random;
            m_first = 0;
            return EditorRequest{EditorRequest::Kind::RandomRoll};
        case EditorCommand::Players:
            return press(kPlayersPage, model, true);
        case EditorCommand::Rules:
            return press(kRulesPage, model, true);
        case EditorCommand::Goals:
            return press(kGoalsPage, model, true);
        case EditorCommand::Scenario:
            return press(kScenarioPage, model, true);
        case EditorCommand::Check:
            return press(kCheck, model, true);
        case EditorCommand::TestPlay:
            // With more than one player, the test asks whom it is played as.
            if (model.players > 1) {
                m_page = Page::TestAs;
                return std::nullopt;
            }
            return EditorRequest{EditorRequest::Kind::TestPlay};
        case EditorCommand::ExportImage:
            return EditorRequest{EditorRequest::Kind::ExportImage};
        case EditorCommand::Find:
            m_page = Page::Find;
            m_first = 0;
            m_text.clear();
            m_form.set_focus(kField);
            return std::nullopt;
        case EditorCommand::Script:
            m_page = Page::Script;
            return std::nullopt;
        case EditorCommand::SavePackage:
            return press(kPackageSavePage, model, true);
        case EditorCommand::Campaign:
            m_page = Page::Campaign;
            m_campaign = 0;
            m_new_campaign = model.campaigns.empty();
            m_text.clear();
            m_form.set_focus(m_new_campaign ? std::optional<Id>(kField) : std::nullopt);
            return std::nullopt;
        case EditorCommand::Keys:
            return EditorRequest{EditorRequest::Kind::ShowKeys};
        case EditorCommand::Sound:
            m_page = Page::Sound;
            return std::nullopt;
    }
    return std::nullopt;
}

std::optional<EditorRequest> EditorPanel::choose_tool(EditorTool tool, const EditorModel& model) {
    m_form.set_focus(std::nullopt);
    switch (tool) {
        case EditorTool::Select:
            m_page = Page::Selection;
            return std::nullopt;
        case EditorTool::Island:
            m_page = Page::Islands;
            m_island.placeholder = false;
            return std::nullopt;
        case EditorTool::Placeholder:
            if (model.has_plan) {
                m_page = Page::Islands;
                m_island.placeholder = true;
            }
            return std::nullopt;
        case EditorTool::Marker:
            m_page = Page::Markers;
            m_first = 0;
            return std::nullopt;
        default:
            break;
    }
    for (const auto& [t, terrain] : kTerrainTools) {
        if (t == tool) {
            m_page = Page::Terrain;
            EditorRequest r{EditorRequest::Kind::Terrain};
            r.terrain = model.terrain;
            r.terrain.tool = terrain;
            return r;
        }
    }
    for (const auto& [t, objects] : kObjectTools) {
        if (t == tool) {
            m_page = Page::Objects;
            EditorRequest r{EditorRequest::Kind::Objects};
            r.objects = model.objects;
            r.objects.tool = objects;
            return r;
        }
    }
    return std::nullopt;
}

std::optional<EditorTool> EditorPanel::active_tool(const EditorModel& model) const noexcept {
    switch (m_page) {
        case Page::Selection:
        case Page::CityName:
        case Page::CityGoods:
        case Page::CityTrade:
        case Page::CityWare:
        case Page::ShipCargo:
        case Page::ShipWare:
        case Page::ShipName:
        case Page::ShipRoute:
        case Page::Fertility:
            return EditorTool::Select;
        case Page::Markers:
        case Page::MarkerName:
            return EditorTool::Marker;
        case Page::Islands:
        case Page::IslandFiles:
            return m_island.placeholder && model.has_plan ? EditorTool::Placeholder : EditorTool::Island;
        case Page::Terrain:
            for (const auto& [t, terrain] : kTerrainTools) {
                if (terrain == model.terrain.tool) {
                    return t;
                }
            }
            return std::nullopt;
        case Page::Objects:
            for (const auto& [t, objects] : kObjectTools) {
                if (objects == model.objects.tool) {
                    return t;
                }
            }
            return std::nullopt;
        default:
            return std::nullopt;
    }
}

bool EditorPanel::dialog() const noexcept {
    using P = Page;
    return m_screen_w > 0 && !m_previewing &&
           (m_page == P::Players || m_page == P::PlayerName || m_page == P::PlayerMoney || m_page == P::Relations ||
            m_page == P::Neutrals || m_page == P::Attitude || m_page == P::Rules || m_page == P::Random ||
            m_page == P::WorldSize || m_page == P::Check || m_page == P::Goals || m_page == P::GoalText ||
            m_page == P::Scenario || m_page == P::ScenarioText || m_page == P::Script || m_page == P::ScriptFiles ||
            m_page == P::Packages || m_page == P::PackageSave || m_page == P::Campaign);
}

ui::Rect EditorPanel::dialog_area() const noexcept {
    if (!dialog()) {
        return {};
    }
    Rect r = dialog_rect();
    r.x += m_column_x;
    return r;
}

ui::Rect EditorPanel::dialog_rect() const noexcept {
    using P = Page;
    const bool wide = m_page == P::Players || m_page == P::Relations || m_page == P::Neutrals ||
                      m_page == P::Attitude || m_page == P::Rules || m_page == P::Random || m_page == P::Goals;
    // Right of the tool bar, between the menu bar and the status line; as tall as the page needs.
    constexpr std::int32_t kToolBar = 42;
    constexpr std::int32_t kBars = 26 + 24;
    const std::int32_t room_w = m_screen_w - kToolBar - 16;
    const std::int32_t room_h = m_screen_h - kBars - 16;
    const std::int32_t want = m_page == P::PlayerName || m_page == P::PlayerMoney  ? 230
                              : m_page == P::GoalText || m_page == P::ScenarioText ? 330
                              : m_page == P::Scenario                              ? 580
                              : m_page == P::Script                                ? 400
                              : m_page == P::ScriptFiles                           ? m_files_h
                              : m_page == P::Packages                              ? m_packages_h
                              : m_page == P::PackageSave                           ? 360
                              : m_page == P::Campaign                              ? m_campaign_h
                              : m_page == P::WorldSize                             ? 440
                              : m_page == P::Check                                 ? m_check_h
                              : wide                                               ? 620
                                                                                   : 580;
    const std::int32_t w = std::max(kWidth, std::min(room_w, wide ? kWideDialog : kNarrowDialog));
    const std::int32_t h = std::max(200, std::min(room_h, want));
    return Rect{kToolBar + 8 + (room_w - w) / 2 - m_column_x, 26 + 8 + (room_h - h) / 2, w, h};
}

void EditorPanel::offer_tip(Rect area, std::string_view text) {
    if (!text.empty() && m_mouse && area.contains((*m_mouse)[0], (*m_mouse)[1])) {
        m_tip_offered = std::string(text);
        m_tip_area = area;
    }
}

void EditorPanel::show_tip() {
    const auto now = std::chrono::steady_clock::now();
    if (m_tip_offered != m_tip) {
        m_tip = m_tip_offered;
        m_tip_since = now;
        m_tip_dismissed = false;
    }
    if (!m_tip.empty() && !m_tip_dismissed && now - m_tip_since >= kTipDelay) {
        m_form.tooltip(m_tip_area, m_tip);
    }
}

void EditorPanel::layout(const EditorModel& model) {
    m_form.clear();
    m_tip_offered.clear();
    // The column starts m_column_x into the window: the dialogs left of it, and their tooltips,
    // are kept within the window, not within a screen from the column's edge.
    if (m_screen_w > 0) {
        m_form.set_bounds(Rect{-m_column_x, 0, m_screen_w, m_screen_h});
    }
    if (m_page != m_laid_page) {
        // Another page: a button held on the last one is not this one's.
        m_form.cancel_press();
        m_laid_page = m_page;
    }
    m_previewing = model.previewing;
    if (model.previewing) {
        // The plan waits: nothing but another roll or the way back to it.
        m_form.panel(Rect{m_x - 6, m_top, kWidth - 2 * (m_x - 6), m_height});
        layout_preview(model);
        show_tip();
        return;
    }
    if (m_page == Page::Check) {
        // The check list's dialog as tall as its lines (up to its room; then it has pages).
        std::int32_t h = 16 + 6 + 32 + (kButtonH + kGap) + 6 + 8;
        const std::int32_t text_w = dialog_rect().w - 36 - 8;
        for (const EditorCheckLine& line : model.check) {
            h += check_line_h(line, text_w);
        }
        m_check_h = h;
    }
    if (m_page == Page::ScriptFiles) {
        // The list of scripts as tall as its lines (as tall as a page, where it has more than
        // one), the buttons right below.
        const std::size_t n = model.files.size();
        const auto rows = static_cast<std::int32_t>(std::min(file_lines(model.files), kRows));
        m_files_h = 16 + 6 + 32 + (n == 0 ? 84 : rows * kRowH + 4 + kButtonH + kGap) + kButtonH + 8;
    }
    if (m_page == Page::Campaign) {
        // Without a package's scenario the dialog holds a note only.
        // Else room for the name field and every part, the same in every state, so that the
        // choice stays under the mouse while it goes round.
        m_campaign_h = model.package_scenario.empty()
                           ? 16 + 6 + 34 + 4 * 20 + kGap + kButtonH + 8
                           : 16 + 6 + 34 + kLine + kButtonH + kGap + kLine + 38 + kLine +
                                 static_cast<std::int32_t>(assets::kMaxCampaignParts) * kLine + 4 + 3 * 20 + kGap +
                                 kButtonH + 8;
    }
    if (m_page == Page::Packages) {
        // The list of packages as tall as its lines, the button right below.
        const auto rows = static_cast<std::int32_t>(std::min(model.packages.size(), kRows));
        m_packages_h = 16 + 6 + 32 + 4 * 20 + 4 + std::max(1, rows) * kLine + kGap + kButtonH + 8;
    }
    if (dialog()) {
        // A page of the whole map: a dialog in the window's middle, laid out inside its frame.
        const Rect d = dialog_rect();
        m_form.panel(d);
        const std::array<std::int32_t, 4> column = {m_x, m_w, m_top, m_height};
        m_x = d.x + 18;
        m_w = d.w - 36;
        m_top = d.y + 8;
        m_height = d.h - 16;
        layout_page(model);
        m_x = column[0];
        m_w = column[1];
        m_top = column[2];
        m_height = column[3];
        show_tip();
        return;
    }
    m_form.panel(Rect{m_x - 6, m_top, kWidth - 2 * (m_x - 6), m_height});
    layout_page(model);
    show_tip();
}

void EditorPanel::layout_page(const EditorModel& model) {
    const bool wide = m_w >= kWideForm;
    switch (m_page) {
        case Page::Document:
            layout_document(model);
            break;
        case Page::New:
            layout_new(model);
            break;
        case Page::Open:
            layout_open(model);
            break;
        case Page::SaveAs:
            layout_save(model);
            break;
        case Page::Selection:
            layout_selection(model);
            break;
        case Page::View:
            layout_view(model);
            break;
        case Page::Sound:
            layout_sound(model);
            break;
        case Page::TestAs:
            layout_test_as(model);
            break;
        case Page::Check:
            layout_check(model);
            break;
        case Page::Islands:
            layout_islands(model);
            break;
        case Page::WorldSize:
            layout_world_size(model);
            break;
        case Page::Fertility:
            layout_fertility(model);
            break;
        case Page::Terrain:
            layout_terrain(model);
            break;
        case Page::Objects:
            layout_objects(model);
            break;
        case Page::IslandFiles:
            layout_open(model);
            break;
        case Page::CityName:
            layout_city_name(model);
            break;
        case Page::CityGoods:
            layout_city_goods(model);
            break;
        case Page::CityTrade:
            layout_city_trade(model);
            break;
        case Page::CityWare:
            layout_city_ware(model);
            break;
        case Page::ShipCargo:
            layout_ship_cargo(model);
            break;
        case Page::ShipName:
            layout_ship_name(model);
            break;
        case Page::ShipWare:
            layout_ship_ware(model);
            break;
        case Page::ShipRoute:
            layout_ship_route(model);
            break;
        case Page::Players:
            wide ? layout_players_table(model) : layout_players(model);
            break;
        case Page::PlayerName:
            layout_player_name(model);
            break;
        case Page::PlayerMoney:
            layout_player_money(model);
            break;
        case Page::Attitude:
            wide ? layout_attitude_table(model) : layout_attitude(model);
            break;
        case Page::Relations:
            wide ? layout_relations_table(model) : layout_relations(model);
            break;
        case Page::Neutrals:
            wide ? layout_neutrals_table(model) : layout_neutrals(model);
            break;
        case Page::Rules:
            wide ? layout_settings_grid(model, true) : layout_rules(model);
            break;
        case Page::Random:
            wide ? layout_settings_grid(model, false) : layout_random(model);
            break;
        case Page::Goals:
            layout_goals(model);
            break;
        case Page::GoalText:
        case Page::ScenarioText:
            layout_goal_text(model);
            break;
        case Page::Scenario:
            layout_scenario(model);
            break;
        case Page::Find:
            layout_find(model);
            break;
        case Page::Markers:
            layout_markers(model);
            break;
        case Page::MarkerName:
            layout_marker_name(model);
            break;
        case Page::Script:
            layout_script(model);
            break;
        case Page::ScriptFiles:
            layout_open(model);
            break;
        case Page::Packages:
            layout_packages(model);
            break;
        case Page::PackageSave:
            layout_package_save(model);
            break;
        case Page::Campaign:
            layout_campaign(model);
            break;
    }
}

void EditorPanel::layout_find(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 4;
    f.label(Rect{m_x, y, m_w, 24}, ui::tr("editor.find.title"), Align::Left, Tone::Heading);
    y += 28;
    f.field(kField, Rect{m_x, y, m_w, 28}, m_text);
    y += 34;
    const std::int32_t bottom = m_top + m_height - kButtonH - 8;
    if (m_text.empty()) {
        f.paragraph(Rect{m_x, y, m_w, bottom - y}, ui::tr("editor.find.note"), Tone::Dim, 20);
    } else if (model.found.empty()) {
        f.paragraph(Rect{m_x, y, m_w, bottom - y}, ui::tr("editor.find.none"), Tone::Dim, 20);
    }
    constexpr std::int32_t kRow = kButtonH + 2;
    const auto fit = static_cast<std::size_t>(std::max(0, (bottom - y) / kRow));
    // What does not fit: a line that says how much more there is (typing more narrows it).
    const std::size_t shown =
        std::min<std::size_t>(model.found.size() > fit ? (fit > 0 ? fit - 1 : 0) : model.found.size(), 20);
    for (std::size_t i = 0; i < shown; ++i) {
        f.button(kFirstRow + static_cast<Id>(i), Rect{m_x, y, m_w, kButtonH}, model.found[i]);
        y += kRow;
    }
    if (shown < model.found.size()) {
        f.label(Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.find.more", {std::to_string(model.found.size() - shown)}),
                Align::Left, Tone::Dim);
    }
    f.button(kBack, Rect{m_x, bottom + 4, m_w, kButtonH}, ui::tr("editor.back"));
}

void EditorPanel::layout_document(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 4;
    f.label(Rect{m_x, y, m_w, 24}, ui::tr("editor.title"), Align::Left, Tone::Heading);
    y += 26;
    std::string file = model.file.empty() ? ui::tr("editor.untitled") : model.file;
    if (model.modified) {
        file += " *";
    }
    f.label(Rect{m_x, y, m_w, kLine}, file);
    y += kLine;
    f.entry(Rect{m_x, y, m_w, kLine}, ui::tr("editor.map_size"),
            ui::tr("editor.size", {count(model.width), count(model.height)}), Tone::Dim);
    y += kLine;
    if (model.planned_islands > 0) {
        f.entry(Rect{m_x, y, m_w, kLine}, ui::tr("editor.islands"),
                ui::tr("editor.islands_planned", {count(model.planned_islands)}), Tone::Dim);
    } else {
        f.entry(Rect{m_x, y, m_w, kLine}, ui::tr("editor.islands"), count(model.islands), Tone::Dim);
    }
    y += kLine;
    f.entry(Rect{m_x, y, m_w, kLine}, ui::tr("editor.players"), count(model.players), Tone::Dim);
    y += kLine + 4;
    if (model.savegame) {
        // Saved, the game is marked as changed: it enters no list of best results.
        f.paragraph(Rect{m_x, y, m_w, 4 * 20}, ui::tr("editor.document.savegame"), Tone::Normal, 20);
        y += 4 * 20 + 4;
    }
    // What the files, the pages of the whole map and the tools are: the menu bar above the map and
    // the tool bar left of it (EditorChrome) have them, and each its key.
    const std::int32_t bottom = m_top + m_height - 4;
    f.paragraph(Rect{m_x, y, m_w, std::max(0, std::min(5 * 20, bottom - y))}, ui::tr("editor.document.hint"), Tone::Dim,
                20, ui::tr("editor.document.hint_short"));
    y += 5 * 20 + kGap;
    if (!model.notice.empty() && bottom - y - 2 >= 2 * 20) {
        f.paragraph(Rect{m_x, y + 2, m_w, std::max(0, bottom - y - 2)}, model.notice,
                    model.notice_is_error ? Tone::Warning : Tone::Dim, 20);
    }
}

void EditorPanel::layout_new(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.new.title"), Align::Left, Tone::Heading);
    y += 28;
    const auto value = [&](Id id, const char* label, std::string text, bool enabled = true) {
        f.label(Rect{m_x, y, m_w, kLine}, ui::tr(label), Align::Left, enabled ? Tone::Normal : Tone::Dim);
        y += kLine;
        f.cycle_button(id, Rect{m_x, y, m_w, kButtonH}, std::move(text), enabled);
        y += kButtonH + kGap;
    };
    std::string size = ui::tr("editor.size", {count(m_new.width()), count(m_new.height())});
    if (m_new.size == 0) {
        size = ui::tr("editor.new.size_original", {size});
    }
    value(kSize, "editor.new.size", std::move(size));
    value(kIslands, "editor.new.islands", ui::tr(kIslandTexts[static_cast<std::size_t>(m_new.islands)]));
    const bool islands = m_new.islands != EditorNewMap::Islands::None;
    if (!model.landscapes.empty()) {
        m_new.landscape = std::min(m_new.landscape, model.landscapes.size() - 1);
        value(kLandscape, "editor.new.landscape", model.landscapes[m_new.landscape], islands);
    }
    value(kPlayers, "editor.new.players", count(m_new.players), islands);
    f.entry(Rect{m_x, y, m_w, kLine}, ui::tr("editor.new.seed"), std::to_string(m_new.seed),
            islands ? Tone::Normal : Tone::Dim, Tone::Dim);
    y += kLine + 2;
    f.button(kReroll, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.new.reroll"), islands);
    y += kButtonH + kGap + 4;
    const std::int32_t half = (m_w - kGap) / 2;
    f.button(kCreate, Rect{m_x, y, half, kButtonH}, ui::tr("editor.new.create"));
    f.button(kCancel, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.cancel"));
    y += kButtonH + kGap;
    // The note where it fits: in a small window the settings and the buttons take the room.
    const std::int32_t room = std::min(kNote, m_top + m_height - 4 - y);
    if (room >= 2 * 20) {
        f.paragraph(Rect{m_x, y, m_w, room}, ui::tr(islands ? "editor.new.note_islands" : "editor.new.note_sea"),
                    Tone::Dim, 20);
    }
}

void EditorPanel::layout_open(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    const bool islands = m_page == Page::IslandFiles;
    const bool scripts = m_page == Page::ScriptFiles;
    f.label(Rect{m_x, y, m_w, 28},
            ui::tr(islands   ? "editor.islands.load_title"
                   : scripts ? "editor.script.load_title"
                             : "editor.open.title"),
            Align::Left, Tone::Heading);
    y += 32;
    if (model.files.empty()) {
        f.paragraph(Rect{m_x, y, m_w, 80},
                    ui::tr(islands   ? "editor.islands.no_files"
                           : scripts ? "editor.script.no_files"
                                     : "editor.open.empty"),
                    Tone::Dim, 20);
        y += 84;
    } else {
        const std::size_t n = model.files.size();
        m_first = std::min(m_first, n - 1);
        // Pages of kRows lines, a group's heading one of them; a list of more than one page as
        // tall as a page, so that the buttons below stay where they are from page to page.
        const bool paged = file_lines(model.files) > kRows;
        const std::int32_t top = y;
        std::string group;  // every page begins with the heading of its first file's group
        std::size_t lines = 0;
        std::size_t i = m_first;
        for (; i < n; ++i) {
            const EditorFile& file = model.files[i];
            const bool heading = i == m_first || file.group != group;
            // A heading goes to the next page with its first file.
            if (lines + (heading ? 2 : 1) > kRows) {
                break;
            }
            if (heading) {
                group = file.group;
                f.label(Rect{m_x, y, m_w, kRowH}, group, Align::Left, Tone::Heading);
                y += kRowH;
                ++lines;
            }
            const auto row = static_cast<Id>(i - m_first);
            f.row(kFirstRow + row, Rect{m_x, y, m_w, kRowH - 2}, false);
            f.label(Rect{m_x + 4, y, m_w - 8, kRowH - 2}, file.name);
            y += kRowH;
            ++lines;
        }
        m_page_rows = std::max<std::size_t>(1, i - m_first);
        if (paged) {
            y = top + static_cast<std::int32_t>(kRows) * kRowH;
        }
        y += 4;
        const std::int32_t half = (m_w - kGap) / 2;
        f.button(kPrevious, Rect{m_x, y, half, kButtonH}, ui::tr("editor.previous"), m_first > 0);
        f.button(kNext, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.next"), i < n);
        y += kButtonH + kGap;
    }
    f.button(islands   ? kIslandPage
             : scripts ? kScriptBack
                       : kCancel,
             Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.cancel"));
}

void EditorPanel::layout_save(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.save.title"), Align::Left, Tone::Heading);
    y += 34;
    f.label(Rect{m_x, y, m_w, kLine}, ui::tr("editor.save.name"));
    y += kLine;
    f.field(kField, Rect{m_x, y, m_w, 32}, m_text);
    y += 38;
    const std::string name = clean_name(m_text);
    const bool taken = !name.empty() && name_taken(model, name);
    f.paragraph(Rect{m_x, y, m_w, kNote}, ui::tr(taken ? "editor.save.taken" : "editor.save.where"),
                taken ? Tone::Warning : Tone::Dim, 20);
    y += kNote + 4;
    const std::int32_t half = (m_w - kGap) / 2;
    f.button(kStore, Rect{m_x, y, half, kButtonH}, ui::tr(taken ? "editor.save.replace" : "editor.save"),
             !name.empty());
    f.button(kCancel, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.cancel"));
}

void EditorPanel::note_and_back(const EditorModel& model, std::int32_t y, const char* note_key, const char* short_key,
                                Id back, const char* back_key) {
    // The way back stays at the foot of the panel; the note takes the lines that fit above it.
    ui::Form& f = m_form;
    const std::int32_t foot = std::max(y, m_top + m_height - 4 - kButtonH);
    const std::int32_t lines = std::clamp((foot - 4 - y) / 20, 0, 4);
    if (lines > 0) {
        // Where the whole note does not fit, its first sentence alone: none is cut off.
        const bool notice = !model.notice.empty();
        const std::string note = notice ? model.notice : ui::tr(note_key);
        f.paragraph(Rect{m_x, y, m_w, lines * 20}, note, notice && model.notice_is_error ? Tone::Warning : Tone::Dim,
                    20, notice ? std::string() : ui::tr(short_key));
    }
    f.button(back, Rect{m_x, foot, m_w, kButtonH}, ui::tr(back_key));
}

void EditorPanel::layout_view(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.view.title"), Align::Left, Tone::Heading);
    y += 34;
    for (std::size_t i = 0; i < kEditorOverlays; ++i) {
        f.check(kFirstOverlay + static_cast<Id>(i), Rect{m_x, y, m_w, kButtonH}, ui::tr(kOverlayTexts[i]),
                model.overlays[i]);
        y += kButtonH + kGap;
    }
    y += kGap;
    f.button(kBack, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.back"));
}

void EditorPanel::layout_sound(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.sound.title"), Align::Left, Tone::Heading);
    y += 34;
    // Each part: its switch, then its volume as the brush's size on the page "Terrain" has it
    // ("-", the slider, "+"), the value above the slider's right end.
    const auto part = [&](Id on_off, const char* name, bool on, Id less, Id slider, Id more, std::uint32_t volume) {
        f.check(on_off, Rect{m_x, y, m_w, kButtonH}, ui::tr(name), on);
        y += kButtonH + kGap;
        const Tone tone = on ? Tone::Normal : Tone::Dim;
        const std::uint32_t shown = f.sliding(slider) ? volume_at(*f.sliding(slider)) : volume;
        f.label(Rect{m_x, y, m_w, 18}, ui::tr("editor.sound.volume"), Align::Left, tone);
        f.label(Rect{m_x, y, m_w, 18},
                ui::tr("editor.sound.percent",
                       {count((shown * 100 + EditorModel::kVolumeRange / 2) / EditorModel::kVolumeRange)}),
                Align::Right, tone);
        y += 18;
        constexpr std::int32_t kStep = 30;
        f.button(less, Rect{m_x, y, kStep, kButtonH}, "-", on && volume > 0);
        f.slider(slider, Rect{m_x + kStep + 6, y, m_w - 2 * (kStep + 6), kButtonH}, volume_position(volume), on);
        f.button(more, Rect{m_x + m_w - kStep, y, kStep, kButtonH}, "+", on && volume < EditorModel::kVolumeRange);
        y += kButtonH + 2 * kGap;
    };
    part(kSoundMusic, "editor.sound.music", model.music, kMusicLess, kMusicSlider, kMusicMore, model.music_volume);
    part(kSoundEffects, "editor.sound.effects", model.effects, kEffectsLess, kEffectsSlider, kEffectsMore,
         model.effect_volume);
    f.button(kSoundTest, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.sound.test"), model.effects);
    y += kButtonH + 2 * kGap;
    f.button(kBack, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.back"));
}

void EditorPanel::layout_test_as(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.test_as.title"), Align::Left, Tone::Heading);
    y += 32;
    f.paragraph(Rect{m_x, y, m_w, 100}, ui::tr("editor.test_as.note"), Tone::Dim, 20);
    y += 104;
    // One button for each player, as the page "Players" lists them; the scenario stays as it is.
    const std::int32_t bottom = m_top + m_height - kButtonH - 2 * kGap;
    // Closer together where they would not all fit.
    const auto players = static_cast<std::int32_t>(std::max<std::size_t>(model.player_slots.size(), 1));
    const std::int32_t step_h = std::clamp((bottom - y) / players, 20, kButtonH + kGap);
    for (std::size_t i = 0; i < model.player_slots.size() && i < 20; ++i) {
        const EditorPlayer& p = model.player_slots[i];
        f.button(kFirstRow + static_cast<Id>(i), Rect{m_x, y, m_w, std::min(kButtonH, step_h - 1)},
                 p.name + " (" + ui::tr(p.human ? "editor.players.human" : "editor.players.computer") + ")");
        y += step_h;
    }
    f.button(kBack, Rect{m_x, bottom + kGap, m_w, kButtonH}, ui::tr("editor.back"));
}

std::int32_t EditorPanel::check_line_h(const EditorCheckLine& line, std::int32_t width) const {
    if (line.kind == EditorCheckLine::Kind::Heading) {
        return 2 * 20 + 2;
    }
    // As many lines as the text needs, wrapped as the paragraph wraps it, and the same gap below
    // every line of the list.
    constexpr std::int32_t kCheckRow = 20;
    constexpr std::int32_t kSpace = 10;
    std::size_t lines = 0;
    if (m_font != nullptr) {
        const double room = std::max(0.0, (width - 2.0 * ui::kTextPadding) * m_font->design_scale());
        lines = ui::wrap_text(*m_font, line.text, static_cast<std::uint32_t>(room)).size();
    } else {
        const auto per_line = static_cast<std::size_t>(std::max(20, width / 8));
        lines = (line.text.size() + per_line - 1) / per_line;
    }
    return std::clamp<std::int32_t>(static_cast<std::int32_t>(lines), 1, 8) * kCheckRow + kSpace;
}

void EditorPanel::layout_check(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.check.title"), Align::Left, Tone::Heading);
    y += 32;
    // Each line gets three lines of text, a heading two; as many as the room holds above the
    // buttons, the rest on the next pages.
    constexpr std::int32_t kHeading = 2 * 20 + 2;
    const std::int32_t text_w = m_w - 8;
    const std::size_t n = model.check.size();
    m_first = std::min(m_first, n == 0 ? 0 : n - 1);
    using Kind = EditorCheckLine::Kind;
    // Room for the pages' buttons only where the lines left do not fit without them.
    std::int32_t rest = 0;
    for (std::size_t k = m_first; k < n; ++k) {
        rest += check_line_h(model.check[k], text_w);
    }
    const std::int32_t one_row = m_top + m_height - (kButtonH + kGap) - 6;
    const bool paged = m_first > 0 || y + rest > one_row;
    const std::int32_t bottom = paged ? one_row - (kButtonH + kGap) : one_row;
    std::size_t i = m_first;
    for (; i < n; ++i) {
        const EditorCheckLine& line = model.check[i];
        const std::int32_t h = check_line_h(line, text_w);
        // A heading goes to the next page with its first line.
        const std::int32_t needs =
            line.kind == Kind::Heading && i + 1 < n ? h + check_line_h(model.check[i + 1], text_w) : h;
        if (y + needs > bottom && i > m_first) {
            break;
        }
        if (line.kind == Kind::Heading) {
            f.paragraph(Rect{m_x, y, m_w, kHeading - 2}, line.text, Tone::Heading, 20);
        } else {
            const Tone tone = line.kind == Kind::Error || line.kind == Kind::Warning ? Tone::Warning
                              : line.kind == Kind::Fine                              ? Tone::Normal
                                                                                     : Tone::Dim;
            if (line.target != EditorCheckLine::Target::None) {
                f.row(kCheckLine + static_cast<Id>(i), Rect{m_x, y, m_w, h - 4}, false);
            }
            f.paragraph(Rect{m_x + 8, y, m_w - 8, h}, line.text, tone, 20);
        }
        y += h;
    }
    m_page_rows = std::max<std::size_t>(1, i - m_first);
    // The buttons at the foot, at the same place on every page.
    y = one_row + 4;
    if (paged) {
        const std::int32_t half = (m_w - kGap) / 2;
        const std::int32_t row = y - (kButtonH + kGap);
        f.button(kPrevious, Rect{m_x, row, half, kButtonH}, ui::tr("editor.previous"), m_first > 0);
        f.button(kNext, Rect{m_x + half + kGap, row, half, kButtonH}, ui::tr("editor.next"), i < n);
    }
    f.button(kBack, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.back"));
}

std::vector<ui::DrawItem> EditorPanel::draw(const EditorModel& model,
                                            const std::array<const ui::Font*, ui::kFontSlots>& fonts) {
    m_font = m_form.font(fonts);
    layout(model);
    return m_form.draw(fonts);
}

std::optional<EditorRequest> EditorPanel::commit_name() {
    if (m_page == Page::Campaign) {
        if (!m_new_campaign || !sim::valid_marker_name(m_text)) {
            return std::nullopt;
        }
        m_form.set_focus(std::nullopt);
        m_new_campaign = false;
        m_campaign_pick = m_text;  // shown once it is written and listed
        EditorRequest r{EditorRequest::Kind::CampaignAdd};
        r.name = m_text;
        return r;
    }
    if (m_page == Page::PackageSave) {
        if (!sim::valid_marker_name(m_text)) {
            return std::nullopt;
        }
        m_page = Page::Scenario;
        m_form.set_focus(std::nullopt);
        EditorRequest r{EditorRequest::Kind::SavePackage, m_package};
        r.name = m_text;
        return r;
    }
    if (m_page == Page::Find) {
        return m_text.empty() ? std::nullopt : std::optional{EditorRequest{EditorRequest::Kind::FindGo, 0}};
    }
    if (m_page == Page::ScenarioText) {
        m_page = Page::Scenario;
        m_form.set_focus(std::nullopt);
        EditorRequest r{EditorRequest::Kind::ScenarioText, m_scenario_row};
        r.name = m_text;
        return r;
    }
    if (m_page == Page::GoalText) {
        m_page = Page::Goals;
        m_form.set_focus(std::nullopt);
        EditorRequest r{EditorRequest::Kind::MissionText, m_mission};
        r.name = m_text;
        return r;
    }
    if (m_page == Page::PlayerMoney) {
        if (!typed_money(m_text)) {
            return std::nullopt;
        }
        m_page = Page::Players;
        m_form.set_focus(std::nullopt);
        EditorRequest r{EditorRequest::Kind::SetPlayer};
        r.index = 6;  // the money alone, as typed: the viewer takes the slot's other values
        r.name = m_text;
        return r;
    }
    if (m_page == Page::PlayerName) {
        if (!m_text.empty() && !sim::valid_name(m_text, sim::CityOrder::kMaxNameLength)) {
            return std::nullopt;
        }
        m_page = Page::Players;
        m_form.set_focus(std::nullopt);
        EditorRequest r{EditorRequest::Kind::SetPlayer};
        r.index = 3;  // the name alone: the viewer takes the slot's other values
        r.name = m_text;
        return r;
    }
    if (m_page == Page::MarkerName) {
        if (!sim::valid_marker_name(m_text)) {
            return std::nullopt;
        }
        m_page = Page::Markers;
        m_form.set_focus(std::nullopt);
        EditorRequest r{EditorRequest::Kind::MarkerRename, m_marker};
        r.name = m_text;
        return r;
    }
    if (m_page == Page::CityName) {
        if (!sim::valid_name(m_text, sim::CityOrder::kMaxNameLength)) {
            return std::nullopt;
        }
        m_page = Page::Selection;
        m_form.set_focus(std::nullopt);
        EditorRequest r{EditorRequest::Kind::RenameCity};
        r.name = m_text;
        return r;
    }
    if (m_page == Page::ShipName) {
        if (!sim::valid_name(m_text, sim::ShipCommand::kMaxNameLength)) {
            return std::nullopt;
        }
        m_page = Page::Selection;
        m_form.set_focus(std::nullopt);
        EditorRequest r{EditorRequest::Kind::ShipName};
        r.name = m_text;
        return r;
    }
    std::string name = clean_name(m_text);
    if (name.empty()) {
        return std::nullopt;
    }
    show_document();
    EditorRequest r{EditorRequest::Kind::SaveAs};
    r.name = std::move(name);
    return r;
}

std::optional<EditorRequest> EditorPanel::mouse(std::int32_t x, std::int32_t y, bool down, const EditorModel& model,
                                                ui::MouseButton button) {
    const double scale = m_form.scale() > 0.0 ? m_form.scale() : 1.0;
    m_mouse = std::array<std::int32_t, 2>{static_cast<std::int32_t>(std::floor(x / scale)),
                                          static_cast<std::int32_t>(std::floor(y / scale))};
    if (down) {
        m_tip_dismissed = true;  // a click hides the tooltip, as in the start dialog
    }
    layout(model);
    const auto id = m_form.mouse(x, y, down, button);
    if (!id) {
        if (m_page == Page::Sound) {
            // A volume slider held: heard as it is dragged, saved when it is let go.
            for (const auto& [slider, index, now] : {std::tuple{kMusicSlider, 0U, model.music_volume},
                                                     std::tuple{kEffectsSlider, 1U, model.effect_volume}}) {
                if (const auto at = m_form.sliding(slider); at && volume_at(*at) != now) {
                    EditorRequest r{EditorRequest::Kind::SoundVolume};
                    r.index = index;
                    r.amount = volume_at(*at);
                    r.held = true;
                    return r;
                }
            }
        }
        return std::nullopt;
    }
    return press(*id, model, m_form.clicked_with() == ui::MouseButton::Left);
}

std::optional<EditorRequest> EditorPanel::press(Id id, const EditorModel& model, bool forward) {
    // Each group of pages takes the buttons it knows; the document's comes last, as its lists of
    // files take every id left.
    for (const auto part : {&EditorPanel::press_map, &EditorPanel::press_units, &EditorPanel::press_players,
                            &EditorPanel::press_scenario, &EditorPanel::press_document}) {
        bool known = true;
        const std::optional<EditorRequest> r = (this->*part)(id, model, forward, known);
        if (known) {
            return r;
        }
    }
    return std::nullopt;
}

std::optional<EditorRequest> EditorPanel::press_document(Id id, const EditorModel& model, bool forward, bool& known) {
    switch (id) {
        case kNew:
            ask_new(m_new);
            return std::nullopt;
        case kOpen:
            m_page = Page::Open;
            m_first = 0;
            return EditorRequest{EditorRequest::Kind::ListFiles};
        case kSave:
            return EditorRequest{EditorRequest::Kind::Save};
        case kSaveAs:
            ask_name(model.file);
            return std::nullopt;
        case kUndo:
            return EditorRequest{EditorRequest::Kind::Undo};
        case kRedo:
            return EditorRequest{EditorRequest::Kind::Redo};
        case kClose:
            return EditorRequest{EditorRequest::Kind::Close};
        case kView:
            m_page = Page::View;
            return std::nullopt;
        case kCheck:
            m_page = Page::Check;
            m_first = 0;
            return EditorRequest{EditorRequest::Kind::Check};
        case kBack:
            show_document();
            return std::nullopt;
        case kSoundMusic:
        case kSoundEffects: {
            EditorRequest r{EditorRequest::Kind::SoundSwitch};
            r.index = id == kSoundMusic ? 0 : 1;
            r.amount = (id == kSoundMusic ? model.music : model.effects) ? 0 : 1;
            return r;
        }
        case kMusicLess:
        case kMusicMore:
        case kMusicSlider:
        case kEffectsLess:
        case kEffectsMore:
        case kEffectsSlider: {
            const bool music = id == kMusicLess || id == kMusicMore || id == kMusicSlider;
            const std::uint32_t now = music ? model.music_volume : model.effect_volume;
            EditorRequest r{EditorRequest::Kind::SoundVolume};
            r.index = music ? 0 : 1;
            if (id == kMusicSlider || id == kEffectsSlider) {
                r.amount = volume_at(m_form.slid_to());  // let go: saved
            } else if (id == kMusicMore || id == kEffectsMore) {
                r.amount = std::min(now + kVolumeStep, EditorModel::kVolumeRange);
            } else {
                r.amount = now > kVolumeStep ? now - kVolumeStep : 0;
            }
            return r;
        }
        case kSoundTest:
            return EditorRequest{EditorRequest::Kind::SoundTest};
        case kCancel:
            show_document();
            return std::nullopt;
        case kSize:
            m_new.size = step(m_new.size, EditorNewMap::kSizes.size(), forward);
            return std::nullopt;
        case kIslands:
            m_new.islands = static_cast<EditorNewMap::Islands>(
                step(static_cast<std::size_t>(m_new.islands), kIslandTexts.size(), forward));
            return std::nullopt;
        case kLandscape:
            m_new.landscape = step(m_new.landscape, std::max<std::size_t>(model.landscapes.size(), 1), forward);
            return std::nullopt;
        case kPlayers:
            m_new.players = static_cast<std::uint8_t>(step(m_new.players - 1U, sim::kMaxPlayers, forward) + 1U);
            return std::nullopt;
        case kReroll:
            m_new.seed = next_seed(m_new.seed);
            return std::nullopt;
        case kCreate: {
            show_document();
            EditorRequest r{EditorRequest::Kind::New};
            r.map = m_new;
            return r;
        }
        case kStore:
            return commit_name();
        case kPrevious: {
            // The check list and the stock go back to where the page before began.
            while (!m_page_starts.empty() && m_page_starts.back() >= m_first) {
                m_page_starts.pop_back();  // of another list
            }
            if (paged_by_rows(m_page) && !m_page_starts.empty()) {
                m_first = m_page_starts.back();
                m_page_starts.pop_back();
                return std::nullopt;
            }
            const std::size_t rows = paged_by_rows(m_page) ? m_page_rows : kRows;
            m_first = m_first > rows ? m_first - rows : 0;
            return std::nullopt;
        }
        case kNext:
            if (paged_by_rows(m_page)) {
                while (!m_page_starts.empty() && m_page_starts.back() >= m_first) {
                    m_page_starts.pop_back();
                }
                m_page_starts.push_back(m_first);
            }
            m_first += paged_by_rows(m_page) ? m_page_rows : kRows;
            return std::nullopt;
        default:
            break;
    }
    if (id >= kFirstOverlay && id < kFirstOverlay + static_cast<Id>(kEditorOverlays)) {
        EditorRequest r{EditorRequest::Kind::Overlay};
        r.index = static_cast<std::size_t>(id - kFirstOverlay);
        return r;
    }
    if (id >= kCheckLine && id < kCheckLine + static_cast<Id>(model.check.size()) && m_page == Page::Check) {
        const EditorCheckLine& line = model.check[static_cast<std::size_t>(id - kCheckLine)];
        using Target = EditorCheckLine::Target;
        switch (line.target) {
            case Target::None:
                return std::nullopt;
            case Target::Island:
                return EditorRequest{EditorRequest::Kind::ShowIsland, line.index};
            case Target::Goals:
                m_mission = line.index;
                m_page = Page::Goals;
                m_first = 0;
                return std::nullopt;
            case Target::Scenario:
                return press(kScenarioPage, model, true);
            case Target::Players:
                return press(kPlayersPage, model, true);
            case Target::WorldSize:
                return press(kWorldSizePage, model, true);
        }
        return std::nullopt;
    }
    if (id >= kFirstRow && id < kFirstRow + 20 && m_page == Page::TestAs) {
        const auto row = static_cast<std::size_t>(id - kFirstRow);
        if (row < model.player_slots.size()) {
            show_document();
            return EditorRequest{EditorRequest::Kind::TestPlay, std::size_t{model.player_slots[row].slot} + 1};
        }
        return std::nullopt;
    }
    if (id >= kFirstRow && id < kFirstRow + 20 && m_page == Page::Find) {
        const auto row = static_cast<std::size_t>(id - kFirstRow);
        if (row < model.found.size()) {
            return EditorRequest{EditorRequest::Kind::FindGo, row};
        }
        return std::nullopt;
    }
    if (id >= kFirstRow && m_page == Page::ScriptFiles) {
        const std::size_t index = m_first + static_cast<std::size_t>(id - kFirstRow);
        if (index < model.files.size()) {
            m_page = Page::Script;
            return EditorRequest{EditorRequest::Kind::ScriptLoad, index};
        }
    }
    if (id >= kFirstRow && m_page == Page::IslandFiles) {
        const std::size_t index = m_first + static_cast<std::size_t>(id - kFirstRow);
        if (index < model.files.size()) {
            m_page = Page::Islands;
            EditorRequest r{EditorRequest::Kind::LoadIsland, index};
            r.island = m_island;  // its climate, for an island file of the original
            return r;
        }
    }
    if (id >= kFirstRow && m_page == Page::Open) {
        const std::size_t index = m_first + static_cast<std::size_t>(id - kFirstRow);
        if (index < model.files.size()) {
            show_document();
            EditorRequest r{EditorRequest::Kind::Open};
            r.index = index;
            return r;
        }
    }
    known = false;
    return std::nullopt;
}

void EditorPanel::type(std::string_view text) {
    if (!typing()) {
        return;
    }
    const std::size_t most = m_page == Page::PlayerMoney ? 9
                             : m_page == Page::GoalText  ? kMaxMissionText
                             : m_page == Page::ScenarioText
                                 ? scenario_row_length(static_cast<EditorScenarioRow>(m_scenario_row))
                             : m_page == Page::CityName || m_page == Page::PlayerName ? sim::CityOrder::kMaxNameLength
                             : m_page == Page::ShipName                               ? sim::ShipCommand::kMaxNameLength
                                                                                      : kMaxName;
    const auto [first, last] = m_form.selection(m_text);
    std::string typed;
    for (const char c : text) {
        if (m_page == Page::PlayerMoney) {
            // Digits, and a minus in front for a debt.
            const bool front = first == 0 && typed.empty() && (last >= m_text.size() || m_text[last] != '-');
            if ((c >= '0' && c <= '9') || (c == '-' && front)) {
                typed.push_back(c);
            }
        } else if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7F) {
            typed.push_back(c);
        }
    }
    m_form.insert(m_text, typed, most);
}

std::optional<EditorRequest> EditorPanel::key(int key) {
    if (!typing()) {
        if (key == 27) {
            (void)back();
        }
        return std::nullopt;
    }
    if (m_form.edit(m_text, key)) {
        return std::nullopt;
    }
    switch (key) {
        case 10:  // Shift+Enter: a line break where the text may have lines, else Enter
            if (const bool lines = m_page == Page::GoalText ||
                                   (m_page == Page::ScenarioText &&
                                    (m_scenario_row == static_cast<std::size_t>(EditorScenarioRow::BriefingDe) ||
                                     m_scenario_row == static_cast<std::size_t>(EditorScenarioRow::BriefingEn)));
                !lines) {
                return commit_name();
            }
            m_form.insert(m_text, "\n",
                          m_page == Page::GoalText
                              ? kMaxMissionText
                              : scenario_row_length(static_cast<EditorScenarioRow>(m_scenario_row)));
            return std::nullopt;
        case 13:
            return commit_name();
        case 27:
            if (m_page == Page::CityName || m_page == Page::ShipName) {
                m_page = Page::Selection;
                m_form.set_focus(std::nullopt);
            } else if (m_page == Page::MarkerName) {
                m_page = Page::Markers;
                m_form.set_focus(std::nullopt);
            } else if (m_page == Page::PlayerName || m_page == Page::PlayerMoney) {
                m_page = Page::Players;
                m_form.set_focus(std::nullopt);
            } else if (m_page == Page::GoalText || m_page == Page::ScenarioText || m_page == Page::PackageSave) {
                m_page = m_page == Page::GoalText ? Page::Goals : Page::Scenario;
                m_form.set_focus(std::nullopt);
            } else {
                show_document();
            }
            return std::nullopt;
        default:
            return std::nullopt;
    }
}

}  // namespace o1602::app
