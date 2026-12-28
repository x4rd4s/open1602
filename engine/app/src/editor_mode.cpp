// SPDX-License-Identifier: GPL-3.0-or-later
//
// The editor as a mode of the game (ADR 0013): the viewer shows the document's world with the
// game's renderer and frame, the simulation never runs on it, and the side panel below the head is
// the editor's (editor_panel.hpp). The document is always saved as an Open1602 scenario.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <future>
#include <limits>
#include <memory>
#include <random>
#include <tuple>
#include <vector>

#include "endless_setup.hpp"
#include "map_viewer.hpp"
#include "names.hpp"

#include "annokit/core/file.hpp"
#include "annokit/core/png_writer.hpp"
#include "annokit/core/text.hpp"

#include "o1602/assets/game_data.hpp"
#include "o1602/assets/resident_classes.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/editor/fairness.hpp"
#include "o1602/editor/goals.hpp"
#include "o1602/editor/islands.hpp"
#include "o1602/editor/map_image.hpp"
#include "o1602/editor/objects.hpp"
#include "o1602/editor/original_check.hpp"
#include "o1602/editor/players.hpp"
#include "o1602/editor/resources.hpp"
#include "o1602/editor/units.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/sim/growth.hpp"
#include "o1602/sim/island_shapes.hpp"
#include "o1602/sim/island_templates.hpp"
#include "o1602/sim/random.hpp"
#include "o1602/sim/save_game.hpp"
#include "o1602/sim/start_places.hpp"
#include "o1602/sim/validate.hpp"
#include "o1602/ui/build_menu.hpp"
#include "o1602/ui/font.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

/// The original's climate and the package's (WorldIsland::climate, 0 none) of the choice `choice`
/// of EditorNewIsland::climate: 0 north, 1 south, from 2 the world's package climates.
std::pair<std::uint8_t, std::uint8_t> new_island_climate(const sim::World& world, std::uint8_t choice) {
    const auto& climates = world.balance().climates;
    if (choice >= 2 && choice - 2U < climates.size()) {
        return {static_cast<std::uint8_t>(climates[choice - 2U].like & 1U), static_cast<std::uint8_t>(choice - 1U)};
    }
    return {static_cast<std::uint8_t>(choice & 1U), std::uint8_t{0}};
}

constexpr std::string_view kScenarioEnding = ".o1602";
/// The folder of own islands (the editor's "Save island"), in the data folder.
constexpr std::string_view kOwnIslandsFolder = "islands";

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool own_file(const std::filesystem::path& path) {
    return lower(annokit::core::path_to_utf8(path.extension())) == kScenarioEnding;
}

/// The name a document shows for its file (Windows-1252): the file's name without its ending.
std::string shown_name(const std::filesystem::path& path) {
    return ui::from_utf8(annokit::core::path_to_utf8(path.stem()));
}

/// The files with one of `endings` (lower case) in `folder`, sorted by name.
std::vector<std::filesystem::path> files_in(const std::filesystem::path& folder,
                                            std::initializer_list<std::string_view> endings) {
    std::vector<std::filesystem::path> out;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) {
            continue;
        }
        const std::string ending = lower(annokit::core::path_to_utf8(it->path().extension()));
        if (std::find(endings.begin(), endings.end(), ending) != endings.end()) {
            out.push_back(it->path());
        }
    }
    std::sort(out.begin(), out.end(), [](const std::filesystem::path& a, const std::filesystem::path& b) {
        return lower(annokit::core::path_to_utf8(a.filename())) < lower(annokit::core::path_to_utf8(b.filename()));
    });
    return out;
}

std::string number(std::size_t n) {
    return std::to_string(n);
}

std::string tiles(std::uint32_t x, std::uint32_t y) {
    return ui::tr("editor.prop.at", {number(x), number(y)});
}

/// The name of a building as the build menu calls it, else by its number. A field in another
/// stage of growth than the one the build menu offers is named as that one.
std::string building_name(const assets::BuildingType& b, const assets::BuildingTable& buildings,
                          const assets::TextTable* texts) {
    if (texts != nullptr && b.prod_kind == assets::prod::kHouse && b.id != assets::id::kHouse) {
        // A house of another stage or class than the build menu's: the build menu's name and the
        // class of its inhabitants.
        if (const assets::BuildingType* house = buildings.by_id(assets::id::kHouse)) {
            const auto& classes = buildings.resident_classes();
            const std::size_t k = b.resident_class;
            std::string people = k < classes.size() ? assets::class_name(classes[k], ui::current_language()) : "";
            if (people.empty()) {
                const std::vector<std::string>& game = texts->section("GAME");
                people = k < assets::kResidentClasses && 3 + k < game.size() ? game[3 + k] : number(k + 1);
            }
            return ui::tr("editor.prop.house", {building_name(*house, buildings, texts), people});
        }
    }
    if (texts != nullptr) {
        // A beach or river mouth variant is named as the building on land it stands for.
        const assets::BuildingType* land =
            b.land_record != assets::BuildingType::kNoRecord ? buildings.by_record(b.land_record) : nullptr;
        for (const assets::BuildingType* t :
             {&b, sim::growing_record(buildings, b), sim::ripe_record(buildings, b), land}) {
            const ui::BuildCategory* cat = t != nullptr ? ui::build_menu().category_of(t->id) : nullptr;
            if (cat == nullptr) {
                continue;
            }
            std::string name = cat->name(cat->index_of(t->id).value_or(0), texts->section(cat->names));
            if (!name.empty()) {
                return name;
            }
        }
    }
    // Not in the build menu: what kind of thing it is, and its number to tell it apart.
    const char* what = nullptr;
    switch (b.kind) {
        case assets::kind::kRuin:
        case assets::kind::kBeachRuin:
            what = "editor.prop.kind.ruin";
            break;
        case assets::kind::kRock:
            what = "editor.prop.kind.rock";
            break;
        case assets::kind::kForest:
            what = "editor.prop.kind.forest";
            break;
        case assets::kind::kWall:
        case assets::kind::kWallBeach:
        case assets::kind::kTower:
        case assets::kind::kTowerBeach:
        case assets::kind::kGate:
            what = "editor.prop.kind.wall";
            break;
        case assets::kind::kRoad:
        case assets::kind::kBridge:
        case assets::kind::kSquare:
            what = "editor.prop.kind.road";
            break;
        case assets::kind::kPier:
        case assets::kind::kHarbour:
            what = "editor.prop.kind.pier";
            break;
        case assets::kind::kGround:
            what = "editor.prop.kind.ground";
            break;
        case assets::kind::kBeach:
        case assets::kind::kBeachMouth:
        case assets::kind::kBeachOuter:
        case assets::kind::kBeachInner:
        case assets::kind::kBeachVariant:
            what = "editor.prop.kind.beach";
            break;
        case assets::kind::kSea:
        case assets::kind::kSurf:
        case assets::kind::kSurfCorner:
            what = "editor.prop.kind.sea";
            break;
        case assets::kind::kRiver:
        case assets::kind::kRiverCorner:
        case assets::kind::kRiverMouth:
            what = "editor.prop.kind.river";
            break;
        case assets::kind::kSlope:
        case assets::kind::kSlopeCorner:
        case assets::kind::kSlopeSpring:
            what = "editor.prop.kind.slope";
            break;
        default:
            what = b.prod_kind == assets::prod::kPirateHouse ? "editor.prop.kind.pirates"
                   : b.destroyed                             ? "editor.prop.kind.ruin"
                                                             : nullptr;
            break;
    }
    if (what != nullptr) {
        return ui::tr("editor.prop.building_kind", {ui::tr(what), number(b.id)});
    }
    return ui::tr("editor.prop.building_number", {number(b.id)});
}

/// The check list's line of a problem with the original's limits, in the player's language.
std::string limit_text(const editor::LimitProblem& p) {
    using Kind = editor::LimitProblem::Kind;
    const std::string island = number(p.island + 1);
    switch (p.kind) {
        case Kind::MapSize:
            return ui::tr("editor.limit.map_size", {number(p.width), number(p.height)});
        case Kind::Islands:
            return ui::tr("editor.limit.islands", {number(p.count), number(p.limit)});
        case Kind::Cities:
            return ui::tr("editor.limit.cities", {number(p.count), number(p.limit)});
        case Kind::Ships:
            return ui::tr("editor.limit.ships", {number(p.count), number(p.limit)});
        case Kind::Soldiers:
            return ui::tr("editor.limit.soldiers", {number(p.count), number(p.limit)});
        case Kind::Towers:
            return ui::tr("editor.limit.towers", {number(p.count), number(p.limit)});
        case Kind::Players:
            return ui::tr("editor.limit.players", {number(p.count), number(p.limit)});
        case Kind::IslandSize:
            return ui::tr("editor.limit.island_size", {island, number(p.width), number(p.height), number(p.limit)});
        case Kind::Deposits:
            return ui::tr("editor.limit.deposits", {island, number(p.count), number(p.limit)});
        case Kind::IslandCities:
            return ui::tr("editor.limit.island_cities", {island, number(p.count), number(p.limit)});
        case Kind::PackageContent:
            return ui::tr("editor.limit.package_content");
        case Kind::PackageClasses:
            return ui::tr("editor.limit.package_classes");
        case Kind::PackageFactions:
            return ui::tr("editor.limit.package_factions");
        case Kind::Balance:
            return ui::tr("editor.limit.balance");
        case Kind::Script:
            return ui::tr("editor.limit.script");
        case Kind::PiratePeace:
            return ui::tr("editor.limit.pirate_peace");
        case Kind::FirstIsland:
            return ui::tr("editor.limit.first_island");
        case Kind::StartPlaces:
            return ui::tr("editor.limit.start_places");
    }
    return {};
}

}  // namespace

std::string MapViewer::editor_building_name(const assets::BuildingType& b, const assets::BuildingTable& buildings,
                                            const assets::TextTable* texts) {
    return building_name(b, buildings, texts);
}

sim::World MapViewer::sea_world(std::uint32_t width, std::uint32_t height, const SharedMods& mods) const {
    sim::World world(width, height);
    give_mod_content(world, mods);
    // A plan of its own, so that placeholders and random elements work on a new map too.
    world.set_planned_islands(sim::blank_plan(m_game));
    return world;
}

annokit::core::Status MapViewer::editor_sea(std::uint32_t width, std::uint32_t height) {
    auto mods = installed_mods();
    if (!mods) {
        return mods.error();
    }
    sim::World sea = sea_world(width, height, *mods);
    return enter_editor(std::move(sea), {}, std::nullopt, std::move(mods).value());
}

annokit::core::Status MapViewer::enter_editor(sim::World world, const std::filesystem::path& file,
                                              std::optional<std::size_t> slot, const SharedMods& mods) {
    if (m_session) {
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported,
                                         "no editor while a multiplayer game runs");
    }
    // Towers whose building is gone (older maps, the original's scenarios) would hold their island.
    (void)editor::forget_fallen_towers(world, mods ? mods->buildings : m_buildings);
    // A map saved without the free trader (open sea, before he came with its first player) gets
    // him, as every new game has him.
    (void)editor::add_missing_trader(world);
    std::unique_ptr<GameState> next;
    try {
        if (mods) {
            swap_mods(*mods);
        }
        next = make_state(std::move(world), m_options.rules, true);
    } catch (const std::bad_alloc&) {
        // The old world's tables and building values back, as replace_world does.
        if (mods) {
            swap_mods(*mods);
        }
        if (m_state) {
            apply_world_values(m_state->world);
        }
        return annokit::core::make_error(annokit::core::ErrorCode::PlatformError, "not enough memory for the map");
    }
    finish_save();  // the old game's, before its world goes
    finish_editor_recovery(true);
    // The old document edits the old world: it goes first, and an editor waiting for its test game.
    m_editor.reset();
    m_test_play.reset();
    m_editor_recovery_written = false;
    m_editor_recovery_ms = 0;
    m_editor_pending.reset();
    adopt_state(std::move(next), file, mods.get());
    // What the editor saves is a scenario: one with a description from the start, so that saving
    // a map that had none (a new one, a savegame) is not a step of its own to undo. A savegame
    // opened as such stays one.
    if (!m_state->world.scenario_info() && !slot) {
        m_state->world.set_scenario_info(sim::ScenarioInfo{});
    }
    std::string name = file.empty() ? std::string() : shown_name(file);
    if (slot && *slot < m_slots.size() && !m_slots.names[*slot].empty()) {
        name = m_slots.names[*slot];
    }
    m_editor.emplace(EditorSession{editor::Document::edit(m_state->world),
                                   own_file(file) && !slot ? file : std::filesystem::path(),
                                   std::move(name),
                                   {},
                                   false,
                                   {},
                                   {}});
    m_editor->slot = slot;
    if (auto package = editor_package_of(file); package && !slot) {
        m_editor->package = package->first;
        m_editor->package_scenario = package->second;
    }
    editor_find_script_file();
    m_input->set_editor(true);
    if (m_hud) {
        m_hud->close_menu();
        m_hud->set_editing(true);
        lay_out();  // the editor's frame: the map's room is another
    }
    if (slot) {
        // A saved game opens where its player is (the editor has no player of its own).
        const sim::World& w = m_state->world;
        const sim::PlayerId human = sim::first_human_player(w);
        for (const sim::City& c : w.cities()) {
            if (c.owner == human && c.warehouse_x && c.warehouse_y && c.island < w.islands().size()) {
                m_camera.center_on(render::TilePos{w.islands()[c.island].x + *c.warehouse_x,
                                                   w.islands()[c.island].y + *c.warehouse_y});
                break;
            }
        }
    }
    std::fprintf(stderr, "editor: %s, %ux%u, %zu islands\n",
                 file.empty() ? "new map" : annokit::core::path_to_utf8(file).c_str(), m_state->world.width(),
                 m_state->world.height(), m_state->world.islands().size());
    return annokit::core::Ok{};
}

void MapViewer::start_editor() {
    if (!m_options.editor_file.empty()) {
        if (auto opened = editor_open(m_options.editor_file, editor_slot_of(m_options.editor_file)); opened) {
            return;
        } else {
            std::fprintf(stderr, "error: --editor %s: %s\n", annokit::core::path_to_utf8(m_options.editor_file).c_str(),
                         opened.error().message.c_str());
        }
    }
    if (auto status = editor_sea(sim::World::kOriginalWidth, sim::World::kOriginalHeight); !status) {
        std::fprintf(stderr, "error: editor: %s\n", status.error().message.c_str());
    }
}

annokit::core::Status MapViewer::editor_open(const std::filesystem::path& file, std::optional<std::size_t> slot) {
    auto bytes = annokit::core::read_file(file);
    if (!bytes) {
        return bytes.error();
    }
    std::vector<std::string> warnings;
    annokit::core::Result<sim::World> world = annokit::core::make_error(annokit::core::ErrorCode::NotFound, "no map");
    SharedMods mods;
    if (sim::is_open1602_save(*bytes)) {
        auto loaded = read_saved(*bytes, warnings, GamePackages::Installed);
        if (!loaded) {
            return loaded.error();
        }
        world = std::move(loaded->world);
        mods = std::move(loaded->mods);
    } else {
        auto own = installed_mods();
        if (!own) {
            return own.error();
        }
        mods = std::move(own).value();
        const ModContent& with = mods ? *mods : m_mods;
        world = editor::Document::read(*bytes, with.buildings, &m_game, &warnings, &with.figures);
        if (!world) {
            return world.error();
        }
        give_mod_content(*world, mods);  // the original's files have none of their own
    }
    // A map saved into its package names the package as it was before the map was written into
    // it: the package it is in is the one installed.
    if (const auto package = editor_package_of(file); package && world->packages()) {
        std::vector<assets::ContentPackage> packages = *world->packages();
        for (assets::ContentPackage& p : packages) {
            const auto it = std::find_if(m_packages.begin(), m_packages.end(),
                                         [&](const assets::ModPackage& m) { return m.id == p.id; });
            if (p.id == package->first && it != m_packages.end()) {
                p = it->content();
            }
        }
        world->set_packages(std::move(packages));
    }
    for (const std::string& w : warnings) {
        std::fprintf(stderr, "warning: %s\n", w.c_str());
    }
    auto entered = enter_editor(std::move(world).value(), file, slot, std::move(mods));
    if (entered && !warnings.empty()) {
        editor_notice(ui::tr("notice.load_problems", {std::to_string(warnings.size())}), false,
                      std::to_string(warnings.size()) + " warnings while opening");
    }
    return entered;
}

annokit::core::Status MapViewer::editor_new(const EditorNewMap& map) {
    if (map.islands == EditorNewMap::Islands::None) {
        return editor_sea(map.width(), map.height());
    }
    auto texts = assets::TextTable::load(m_game);
    if (!texts) {
        return texts.error();
    }
    sim::NewGameOptions o;
    o.world = m_options.world;
    o.world.seed = map.seed;
    o.layout = sim::layout_for_seed(map.seed);
    o.name = m_app_settings.player_name.empty() ? ui::tr("menu.default_name") : m_app_settings.player_name;
    sim::WorldSettings custom;
    custom.width = map.width();
    custom.height = map.height();
    custom.players = std::clamp<std::uint8_t>(map.players, 1, static_cast<std::uint8_t>(sim::kMaxPlayers));
    custom.islands = map.islands == EditorNewMap::Islands::Few    ? sim::WorldSettings::Amount::Few
                     : map.islands == EditorNewMap::Islands::Many ? sim::WorldSettings::Amount::Many
                                                                  : sim::WorldSettings::Amount::Normal;
    custom.seed = map.seed;
    apply_landscape_choice(custom, map.landscape);
    o.custom = sim::fit_landscape(custom);
    std::vector<std::string> notes;
    auto mods = installed_mods();
    if (!mods) {
        return mods.error();
    }
    auto world = sim::start_new_game(m_game, *mods ? (*mods)->buildings : m_buildings, *texts, o, &notes);
    if (!world) {
        return world.error();
    }
    give_mod_content(*world, *mods);
    name_more_players(*world);
    if (!world->planned_islands()) {
        world->set_planned_islands(sim::blank_plan(m_game));
    }
    log_world_notes(notes);
    return enter_editor(std::move(world).value(), {}, std::nullopt, std::move(mods).value());
}

void MapViewer::editor_notice(std::string text, bool error, std::string_view log) {
    std::fprintf(stderr, "editor: %.*s\n", static_cast<int>(log.size()), log.data());
    if (m_editor) {
        m_editor->notice = std::move(text);
        m_editor->notice_error = error;
    }
}

std::optional<std::size_t> MapViewer::editor_slot_of(const std::filesystem::path& file) const {
    if (file.empty()) {
        return std::nullopt;
    }
    std::error_code ec;
    for (std::size_t slot = 0; slot < m_slots.size(); ++slot) {
        if (slot == kLastGameSlot || m_slots.names[slot].empty()) {
            continue;  // the last game is never saved into by hand
        }
        if (std::filesystem::equivalent(slot_file(save_folder(), slot), file, ec)) {
            return slot;
        }
    }
    return std::nullopt;
}

void MapViewer::editor_save_game() {
    if (!m_editor || !m_editor->slot) {
        return;
    }
    const std::size_t slot = *m_editor->slot;
    const auto target = prepare_save(slot_file(save_folder(), slot));
    if (!target) {
        editor_notice(ui::tr("editor.save_failed", {ui::error_text(target.error(), "editor")}), true,
                      target.error().message);
        return;
    }
    auto bytes = m_editor->document.save_game(m_buildings);
    if (!bytes) {
        editor_notice(ui::tr("editor.save_failed", {ui::error_text(bytes.error(), "editor")}), true,
                      bytes.error().message);
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(target->parent_path(), ec);
    if (auto written = annokit::core::write_file_atomic(*target, *bytes); !written) {
        editor_notice(ui::tr("editor.save_failed", {ui::error_text(written.error(), "editor")}), true,
                      written.error().message);
        return;
    }
    remember_slot(slot, m_editor->source_name, human_players());
    drop_editor_recovery();
    editor_notice(ui::tr("editor.saved_game", {m_editor->source_name}), false,
                  "saved the game " + annokit::core::path_to_utf8(*target));
}

bool MapViewer::editor_save(const std::filesystem::path& file) {
    if (!m_editor) {
        return false;
    }
    const auto target = prepare_save(file);
    if (!target) {
        editor_notice(ui::tr("editor.save_failed", {ui::error_text(target.error(), "editor")}), true,
                      target.error().message);
        return false;
    }
    editor_keep_script_file();
    auto bytes = m_editor->document.save(m_buildings);
    if (!bytes) {
        editor_notice(ui::tr("editor.save_failed", {ui::error_text(bytes.error(), "editor")}), true,
                      bytes.error().message);
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(target->parent_path(), ec);
    if (auto written = annokit::core::write_file_atomic(*target, *bytes); !written) {
        editor_notice(ui::tr("editor.save_failed", {ui::error_text(written.error(), "editor")}), true,
                      written.error().message);
        return false;
    }
    m_editor->file = *target;
    m_editor->source_name = shown_name(*target);
    m_editor->slot.reset();  // a savegame saved as a scenario: Save writes the scenario now
    editor_notice(ui::tr("editor.saved", {shown_name(*target)}), false,
                  "saved " + annokit::core::path_to_utf8(*target));
    return true;
}

void MapViewer::leave_editor() {
    if (m_editor && m_editor->preview_plan) {
        editor_end_preview();
    }
    drop_editor_recovery();  // saved, or its changes discarded on the way out
    m_editor.reset();
    m_editor_pending.reset();
    m_input->set_editor(false);
    if (m_hud) {
        m_hud->set_editing(false);
        lay_out();
        m_hud->open_menu();
    } else {
        m_running = false;
    }
    std::fprintf(stderr, "editor: left\n");
}

namespace {

/// How long after a change the editor's recovery is written (real time).
constexpr std::uint64_t kRecoveryMs = 60'000;

std::filesystem::path recovery_note(const std::filesystem::path& file) {
    std::filesystem::path note = file;
    note.replace_extension(".txt");
    return note;
}

/// The path (UTF-8) and the name (Windows-1252) of the document the recovery holds, one a line.
std::pair<std::string, std::string> read_recovery_note(const std::filesystem::path& file) {
    auto bytes = annokit::core::read_file(recovery_note(file));
    if (!bytes) {
        return {};
    }
    const std::string text(bytes->begin(), bytes->end());
    const std::size_t line = text.find('\n');
    if (line == std::string::npos) {
        return {text, {}};
    }
    std::string name = text.substr(line + 1);
    if (!name.empty() && name.back() == '\n') {
        name.pop_back();
    }
    return {text.substr(0, line), name};
}

}  // namespace

std::filesystem::path MapViewer::editor_recovery_file() {
    return data_folder() / "editor-recovery.o1602";
}

void MapViewer::finish_editor_recovery(bool wait) {
    if (!m_editor_recovery_job.valid() ||
        (!wait && m_editor_recovery_job.wait_for(std::chrono::seconds(0)) != std::future_status::ready)) {
        return;
    }
    std::string error;
    try {
        if (const auto written = m_editor_recovery_job.get(); !written) {
            error = written.error().message;
        }
    } catch (const std::exception& e) {
        error = e.what();
    }
    if (!error.empty()) {
        std::fprintf(stderr, "editor: no recovery: %s\n", error.c_str());
        m_editor_recovery_state = std::numeric_limits<std::uint64_t>::max();  // tried again in a minute
    }
}

void MapViewer::drop_editor_recovery() {
    finish_editor_recovery(true);  // else it lands after the removal
    std::error_code ec;
    const std::filesystem::path file = editor_recovery_file();
    if (std::filesystem::remove(file, ec)) {
        std::fprintf(stderr, "editor: recovery removed\n");
    }
    std::filesystem::remove(recovery_note(file), ec);
    m_editor_recovery_written = false;
}

void MapViewer::editor_keep_recovery(bool now_or_never) {
    finish_editor_recovery(now_or_never);
    const editor::Document& doc = m_editor->document;
    if (!doc.modified()) {
        if (m_editor_recovery_written) {
            drop_editor_recovery();  // saved, or undone back to the file
        }
        m_editor_recovery_ms = 0;
        return;
    }
    if (m_editor_recovery_written && doc.history().state() == m_editor_recovery_state) {
        return;
    }
    const std::uint64_t now = annokit::platform::real_ticks_ms();
    if (m_editor_recovery_job.valid() || m_editor->stroke || m_editor->preview_plan) {
        return;  // not while a stroke is drawn or the map shows a roll of the dice
    }
    if (!now_or_never) {
        if (m_editor_recovery_ms == 0) {
            m_editor_recovery_ms = now;  // the first change: a minute from now
            return;
        }
        if (now - m_editor_recovery_ms < kRecoveryMs) {
            return;
        }
    }
    m_editor_recovery_ms = now;
    m_editor_recovery_state = doc.history().state();
    // The file it came from: a savegame's, so that it is recovered as that savegame.
    const std::filesystem::path from = m_editor->slot ? slot_file(save_folder(), *m_editor->slot) : m_editor->file;
    std::string note = annokit::core::path_to_utf8(from) + "\n" + m_editor->source_name + "\n";
    try {
        // In the frame only the map as it is now; packing and writing it on a thread of their own.
        auto sections = sim::encode_game(m_state->world, m_buildings);
        if (!sections) {
            std::fprintf(stderr, "editor: no recovery: %s\n", sections.error().message.c_str());
            return;
        }
        m_editor_recovery_job =
            std::async(std::launch::async,
                       [file = editor_recovery_file(), bytes = std::move(sections).value(),
                        note = std::move(note)]() -> annokit::core::Status {
                           const auto packed = sim::pack_game(bytes, sim::SaveOptions{.compress = true, .fast = true});
                           if (!packed) {
                               return packed.error();
                           }
                           std::error_code ec;
                           std::filesystem::create_directories(file.parent_path(), ec);
                           if (auto written = annokit::core::write_file_atomic(file, *packed); !written) {
                               return written;
                           }
                           const auto* data = reinterpret_cast<const std::uint8_t*>(note.data());
                           return annokit::core::write_file_atomic(recovery_note(file),
                                                                   std::span<const std::uint8_t>(data, note.size()));
                       });
    } catch (const std::exception& e) {  // no memory or no thread
        std::fprintf(stderr, "editor: no recovery: %s\n", e.what());
        return;
    }
    m_editor_recovery_written = true;
    finish_editor_recovery(now_or_never);
}

void MapViewer::editor_offer_recovery() {
    std::error_code ec;
    const std::filesystem::path file = editor_recovery_file();
    if (!m_editor || !m_hud || !std::filesystem::exists(file, ec)) {
        return;
    }
    const auto [path, name] = read_recovery_note(file);
    m_editor_pending = EditorRequest{EditorRequest::Kind::Recover};
    m_hud->ask(ui::tr("editor.recover.ask", {name.empty() ? ui::tr("editor.recover.new_map") : name}));
}

void MapViewer::editor_recover() {
    const std::filesystem::path file = editor_recovery_file();
    const auto [path, name] = read_recovery_note(file);
    const std::filesystem::path source = annokit::core::path_from_utf8(path);
    const std::optional<std::size_t> slot = editor_slot_of(source);
    if (auto opened = editor_open(file, slot); !opened) {
        editor_notice(ui::tr("editor.open_failed", {ui::error_text(opened.error(), "editor")}), true,
                      opened.error().message);
        return;
    }
    m_editor->file = own_file(source) && !slot ? source : std::filesystem::path();
    m_editor->source_name = name;
    if (auto package = editor_package_of(source); package && !slot) {
        m_editor->package = package->first;
        m_editor->package_scenario = package->second;
    }
    m_editor->document.set_unsaved();
    m_editor_recovery_written = true;  // it stays until the map is saved or discarded
    editor_notice(ui::tr("editor.recover.done"), false,
                  "recovered " + (path.empty() ? std::string("a new map") : path));
}

void MapViewer::apply_world_values(const sim::World& world) {
    sim::apply_building_values(m_buildings, m_mods.buildings, world.balance());
    sim::apply_resident_classes(m_buildings, m_mods.buildings, world.resident_classes());
    sim::apply_infra_levels(m_buildings, m_mods.buildings, world.infra_levels());
    sim::apply_figure_values(m_figures, m_mods.figures, world.balance());
}

void MapViewer::editor_test_play(std::optional<sim::PlayerId> as) {
    if (!m_editor || !m_state || m_session) {
        return;
    }
    // A human of the page "Players": not a slot that only holds a place, whose role is a human's too;
    // or the player chosen to test as, whatever it is.
    const sim::World& edited = m_state->world;
    const std::vector<sim::PlayerId> slots = editor::player_slots(edited);
    if (as && std::find(slots.begin(), slots.end(), *as) == slots.end()) {
        as.reset();
    }
    if (!as && std::none_of(slots.begin(), slots.end(),
                            [&](sim::PlayerId s) { return edited.players()[s].role == sim::PlayerRole::Human; })) {
        editor_notice(ui::tr("editor.test_play.no_human"), true, "no human player to test with");
        return;
    }
    // The game starts from the bytes a save would write, as the scenario list would start it:
    // what the test shows is what the file gives.
    const auto failed = [&](const annokit::core::Error& e) {
        editor_notice(ui::tr("editor.test_play.failed", {ui::error_text(e, "editor")}), true, e.message);
    };
    auto bytes = sim::write_game(m_state->world, m_buildings);
    if (!bytes) {
        failed(bytes.error());
        return;
    }
    std::vector<std::string> warnings;
    std::vector<std::string> notes;
    auto world = sim::read_game(*bytes, m_buildings, &warnings, &m_figures);
    if (world) {
        // Each test draws its numbers anew and takes the scenario's settings, as each start from the
        // scenario list does: not those of a game the document was once saved from.
        sim::WorldStart start = m_options.world;
        start.seed = start_seed();
        sim::begin_new_start(*world, start.seed);
        world = sim::start_scenario(std::move(world).value(), m_game, m_buildings, start, &notes);
    }
    if (!world) {
        failed(world.error());
        return;
    }
    for (const std::string& w : warnings) {
        std::fprintf(stderr, "warning: %s\n", w.c_str());
    }
    log_world_notes(notes);
    if (as) {
        editor::test_as(*world, *as);
    }
    // A test game is a game: what it does is not the editor's, but should it end the program, the
    // changes are kept.
    editor_keep_recovery(true);
    const auto& info = m_state->world.scenario_info();
    const sim::Rules rules = info && info->rules ? *info->rules : m_options.rules;
    // The editor aside: its world stays where its document edits it.
    TestPlay parked{std::move(m_state), std::move(*m_editor), m_camera, m_options.scenario, m_mods.packages};
    m_editor.reset();
    m_editor_pending.reset();
    if (auto started = replace_world(std::move(world).value(), {}, &rules); !started) {
        m_state = std::move(parked.state);
        m_editor.emplace(std::move(parked.editor));
        apply_world_values(m_state->world);
        failed(started.error());
        return;
    }
    m_test_play.emplace(std::move(parked));
    m_test_play->running = true;
    m_input->set_editor(false);
    if (m_hud) {
        m_hud->set_editing(false);
        lay_out();
    }
    const std::string key = m_input->key_of(ui::KeyAction::QuickSave);
    m_events.notify(ui::tr("notice.test_play", {key.empty() ? std::string("F5") : key}), "notice.test_play",
                    annokit::platform::ticks_ms());
    std::fprintf(stderr, "editor: test game started\n");
}

void MapViewer::editor_end_test_play() {
    if (!m_test_play) {
        return;
    }
    TestPlay parked = std::move(*m_test_play);
    m_test_play.reset();
    finish_save();
    // A game played since the test game may have had other packages than the editor's world.
    SharedMods mods;
    if (auto of_editor = mods_for(parked.packages)) {
        mods = std::move(of_editor).value();
    } else {
        std::fprintf(stderr, "editor: %s\n", of_editor.error().message.c_str());
    }
    if (mods) {
        swap_mods(*mods);
    }
    apply_world_values(parked.state->world);
    adopt_state(std::move(parked.state), parked.source, mods.get());
    m_editor.emplace(std::move(parked.editor));
    m_input->set_editor(true);
    // The editor's Ctrl+F finds: a frame rate switched on in the test game would stay for good.
    m_show_fps = false;
    if (m_hud) {
        m_hud->close_menu();
        m_hud->set_editing(true);
    }
    m_camera = parked.camera;
    if (m_hud) {
        lay_out();
    }
    editor_islands_changed();
    editor_notice(ui::tr("editor.test_play.back"), false, "back from the test game");
}

void MapViewer::list_editor_files() {
    m_editor_files.clear();
    m_editor_file_rows.clear();
    const std::string own = ui::tr("editor.open.own");
    for (const std::filesystem::path& p : files_in(own_scenario_folder(), {kScenarioEnding})) {
        m_editor_files.push_back(p);
        m_editor_file_rows.push_back(EditorFile{shown_name(p), own});
    }
    // The savegames as the panel DISK names them (not the last game: it is never saved into by hand).
    const std::string games = ui::tr("editor.open.games");
    for (std::size_t slot = 0; slot < m_slots.size(); ++slot) {
        std::error_code ec;
        const std::filesystem::path p = slot_file(save_folder(), slot);
        if (slot != kLastGameSlot && !m_slots.names[slot].empty() && std::filesystem::is_regular_file(p, ec)) {
            m_editor_files.push_back(p);
            m_editor_file_rows.push_back(EditorFile{m_slots.names[slot], games});
        }
    }
    // The maps of the packages that are folders (an archive's are not written back).
    for (const assets::ModPackage& package : m_packages) {
        if (!package.archive.empty()) {
            continue;
        }
        const std::string group = ui::tr("editor.open.package", {ui::from_utf8(package.id)});
        for (const std::filesystem::path& p : files_in(package.folder / "maps", {kScenarioEnding, ".szs", ".szm"})) {
            m_editor_files.push_back(p);
            m_editor_file_rows.push_back(EditorFile{ui::from_utf8(annokit::core::path_to_utf8(p.filename())), group});
        }
    }
    if (const auto folder = m_game.resolve("Szenes")) {
        const std::string original = ui::tr("editor.open.original");
        for (const std::filesystem::path& p : files_in(*folder, {".szs", ".szm"})) {
            m_editor_files.push_back(p);
            m_editor_file_rows.push_back(
                EditorFile{ui::from_utf8(annokit::core::path_to_utf8(p.filename())), original});
        }
    }
}

std::vector<MapViewer::Found> MapViewer::editor_find(const std::string& text) const {
    std::vector<Found> out;
    if (!m_editor || text.empty()) {
        return out;
    }
    const auto low = [](std::string s) {
        for (char& c : s) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return s;
    };
    const std::string wanted = low(text);
    const auto holds = [&](const std::string& name) { return low(name).find(wanted) != std::string::npos; };
    const sim::World& world = m_editor->document.world();
    for (std::size_t i = 0; i < world.islands().size(); ++i) {
        const std::string name = ui::tr("editor.find.island", {number(i + 1)});
        if (number(i + 1).find(text) != std::string::npos) {  // by the number only: the word would match every island
            const sim::WorldIsland& island = world.islands()[i];
            out.push_back(
                Found{name, EditorPick{EditorPick::Kind::Island, static_cast<std::uint16_t>(i), island.x, island.y},
                      render::TilePos{island.x + island.map.width() / 2, island.y + island.map.height() / 2}});
        }
    }
    for (const sim::City& c : world.cities()) {
        if (!holds(c.name) || c.island >= world.islands().size() || !c.warehouse_x || !c.warehouse_y) {
            continue;
        }
        const sim::WorldIsland& island = world.islands()[c.island];
        const std::uint32_t x = island.x + *c.warehouse_x;
        const std::uint32_t y = island.y + *c.warehouse_y;
        out.push_back(Found{ui::tr("editor.find.city", {c.name}), EditorPick{EditorPick::Kind::Island, c.island, x, y},
                            render::TilePos{x, y}});
    }
    for (const sim::Ship& s : world.ships()) {
        // A ship or trade cart placed in the editor has no name of its own yet: by its number.
        const std::string name = ship_name(s);
        if (holds(name)) {
            const sim::Player* owner = world.player(s.owner);
            out.push_back(Found{
                ui::tr(s.name.empty() ? "editor.find.unnamed" : (s.cart() ? "editor.find.cart" : "editor.find.ship"),
                       {name, owner != nullptr ? editor_player_label(*owner) : std::string("-")}),
                EditorPick{EditorPick::Kind::Ship, 0, s.x, s.y, s.id}, render::TilePos{s.x, s.y}});
        }
    }
    return out;
}

EditorModel MapViewer::editor_model() const {
    EditorModel m;
    if (!m_editor) {
        return m;
    }
    {
        const audio::AudioSettings& a = m_app_settings.audio;
        const auto shown = [](std::int32_t volume) {
            return static_cast<std::uint32_t>(std::clamp(volume, audio::kMinVolume, 0) - audio::kMinVolume) *
                   EditorModel::kVolumeRange / static_cast<std::uint32_t>(-audio::kMinVolume);
        };
        m.music = a.music;
        m.effects = a.effects;
        m.music_volume = shown(a.music_volume);
        m.effect_volume = shown(a.effect_volume);
    }
    const editor::Document& doc = m_editor->document;
    const sim::World& world = doc.world();
    // What only some pages show is made while one of them is open.
    using Page = EditorPanel::Page;
    const EditorPanel* panel = m_hud ? m_hud->editor_panel() : nullptr;
    const auto on = [panel](std::initializer_list<Page> pages) {
        return panel != nullptr && std::find(pages.begin(), pages.end(), panel->page()) != pages.end();
    };
    if (on({Page::Find})) {
        for (const Found& f : editor_find(m_hud->editor_panel()->find_text())) {
            m.found.push_back(f.label);
        }
    }
    m.file = m_editor->file.empty() ? m_editor->source_name : shown_name(m_editor->file);
    m.modified = doc.modified();
    m.savegame = m_editor->slot.has_value();
    if (on({Page::Markers, Page::MarkerName})) {
        editor_markers_model(m);
    }
    if (on({Page::Script})) {
        editor_script_model(m);
    }
    editor_packages_model(m);
    m.width = world.width();
    m.height = world.height();
    m.islands = world.islands().size();
    if (const auto& planned = world.planned_islands()) {
        m.planned_islands = planned->plan.islands.size();
    }
    m.players =
        static_cast<std::size_t>(std::count_if(world.players().begin(), world.players().end(), [](const auto& p) {
            return (p.role == sim::PlayerRole::Human || p.role == sim::PlayerRole::Computer) &&
                   p.status != sim::PlayerStatus::Absent;  // not a slot that only holds a place
        }));
    m.can_undo = doc.history().can_undo();
    m.can_redo = doc.history().can_redo();
    m.notice = m_editor->notice;
    m.notice_is_error = m_editor->notice_error;
    if (on({Page::Open, Page::IslandFiles, Page::ScriptFiles})) {
        m.files = m_editor_file_rows;
    }
    editor_properties(m);
    m.overlays = {m_show_owners, m_show_island_numbers, m_show_coordinates};
    if (on({Page::Check})) {
        m.check = m_editor->check;
    }
    if (m_editor->pick.kind == EditorPick::Kind::Island && m_editor->pick.island < world.islands().size()) {
        m.island = m_editor->pick.island;
        m.island_free = world.island_use(m_editor->pick.island) == sim::World::IslandUse::None;
        m.island_fertility = world.islands()[m_editor->pick.island].header.fertility;
        m.island_climate = world.islands()[m_editor->pick.island].header.climate;
        m.island_random_fertility = world.islands()[m_editor->pick.island].random_fertility;
        m.island_crops = sim::climate_crops(world.balance().climates, world.islands()[m_editor->pick.island]);
    }
    m.placing = m_editor->placing.has_value();
    if (on({Page::New})) {
        for (std::size_t i = 0; i < landscape_choices(); ++i) {
            m.landscapes.push_back(landscape_choice_name(i));
        }
    }
    for (const sim::Climate& c : world.balance().climates) {
        m.climates.push_back(c.name(ui::current_language()));
    }
    if (on({Page::Islands})) {
        const EditorNewIsland& wanted = panel->new_island();
        const std::uint8_t climate = new_island_climate(world, wanted.climate).first;
        const std::uint8_t size = std::min<std::uint8_t>(wanted.size, sim::templates::kSizeClasses - 1);
        const auto& packaged = m_options.world.package_islands;
        std::uint16_t count = sim::templates::kTemplateCount[climate][size];
        for (const sim::PackageIsland& p : packaged) {
            count = static_cast<std::uint16_t>(count + (p.climate == climate && p.size == size ? 1 : 0));
        }
        const auto chosen = static_cast<std::uint16_t>(wanted.seed % std::max<std::uint16_t>(count, 1));
        const sim::PackageIsland* p = sim::package_template(packaged, climate, size, chosen);
        m.island_template = p != nullptr ? ui::tr("editor.islands.template_package",
                                                  {p->name(ui::current_language()), number(chosen + 1U), number(count)})
                                         : ui::tr("editor.islands.template", {number(chosen + 1U), number(count)});
    }
    m.has_plan = world.planned_islands().has_value();
    if (m_editor->pick.kind == EditorPick::Kind::Placeholder &&
        editor::placeholder_open(world, m_editor->pick.island)) {
        const assets::ScenarioPlan::Island& e = world.planned_islands()->plan.islands[m_editor->pick.island];
        m.placeholder = m_editor->pick.island;
        m.placeholder_climate = e.climate;
        m.placeholder_size = e.size;
    }
    m.terrain = m_editor->terrain;
    if (on({Page::Terrain})) {
        const auto pieces =
            editor::terrain_pieces(m_buildings, static_cast<editor::TerrainGroup>(m_editor->terrain.group));
        m.terrain_pieces = pieces.size();
        if (const assets::BuildingType* b = editor_terrain_piece()) {
            m.terrain_id = b->id;
            // Its kind without the number (the pieces of a group are told apart by their place).
            m.terrain_name = editor_building_name(*b, m_buildings, m_hud ? m_hud->texts() : nullptr);
            const std::string own = " (" + std::to_string(b->id) + ")";
            if (m.terrain_name.ends_with(own)) {
                m.terrain_name.resize(m.terrain_name.size() - own.size());
            }
            // Ground: how much of an island's fertility it leaves a field. The map keeps the picture,
            // so a piece is worth what the first piece of that picture is.
            if (b->kind == assets::kind::kGround) {
                const assets::BuildingType* laid = m_buildings.by_sprite(b->gfx);
                const std::uint32_t edge = (laid != nullptr ? laid : b)->edge_growth;
                m.terrain_name =
                    ui::tr("editor.terrain.fertility", {m.terrain_name, std::to_string((edge * 100U + 64U) / 128U)});
            }
            m.terrain_width = b->size_x;
            m.terrain_height = b->size_y;
            m.terrain_turns = b->rotate > 0;
        }
    }
    m.objects = m_editor->objects;
    if (on({Page::Objects})) {
        editor_object_model(m);
    }
    if (m_input) {
        const auto mx = static_cast<std::int32_t>(m_input->mouse_x());
        const auto my = static_cast<std::int32_t>(m_input->mouse_y());
        if (const auto tile = m_hud && m_hud->covers(mx, my) ? std::nullopt : m_input->tile_at_mouse()) {
            m.object_hover = editor_hover_refusal(tile->x, tile->y);
        }
    }
    editor_city_model(m);
    editor_ship_model(m);
    editor_unit_model(m);
    if (on({Page::Players, Page::PlayerName, Page::PlayerMoney, Page::Attitude, Page::Relations, Page::Neutrals,
            Page::Goals, Page::TestAs})) {
        editor_players_model(m);
    }
    if (on({Page::Rules, Page::Random})) {
        editor_rules_model(m);
    }
    m.previewing = m_editor->preview_plan.has_value();
    m.preview_roll = m_editor->preview_rolls;
    m.preview_islands = m.previewing ? m_state->world.islands().size() : 0;
    if (on({Page::Goals, Page::GoalText})) {
        editor_goals_model(m);
    }
    if (on({Page::Scenario, Page::ScenarioText})) {
        editor_scenario_model(m);
    }
    m.terrain_selected = m_editor->selection.has_value();
    m.clip_width = m_editor->clip.width;
    m.clip_height = m_editor->clip.height;
    if (on({Page::WorldSize})) {
        const auto [w, h] = editor::used_size(world);
        m.used_width = w;
        m.used_height = h;
    }
    if (on({Page::SaveAs})) {
        m.own_names = m_editor_disk.own_names;
    }
    return m;
}

void MapViewer::editor_request(const EditorRequest& request, bool confirmed) {
    if (!m_editor) {
        return;
    }
    using Kind = EditorRequest::Kind;
    if (request.kind == Kind::SoundSwitch || request.kind == Kind::SoundVolume || request.kind == Kind::SoundTest) {
        editor_sound_request(request);  // the game's settings, not the map: at any time
        return;
    }
    if (m_editor->stroke) {
        editor_end_stroke();  // a key while the button is held (undo, save)
    }
    if (m_editor->preview_plan) {
        // The dice preview shows a roll, not the document: the plan back before anything else.
        if (request.kind == Kind::RandomRoll || request.kind == Kind::RandomPreviewEnd) {
            editor_rules_request(request);
            return;
        }
        if (request.kind == Kind::ShowKeys) {
            if (m_input) {
                m_input->show_key_help();
            }
            return;
        }
        if (request.kind != Kind::New && request.kind != Kind::Open && request.kind != Kind::Close) {
            editor_notice(ui::tr("editor.preview.busy"), true, "the dice preview shows a roll");
            return;
        }
        editor_end_preview();
    }
    const bool loses = request.kind == Kind::New || request.kind == Kind::Open || request.kind == Kind::Close;
    if (loses && !confirmed && m_editor->document.modified() && m_hud) {
        m_editor_pending = request;
        m_hud->ask(ui::tr("editor.discard"));
        return;
    }
    if (loses && m_editor->document.modified()) {
        drop_editor_recovery();  // its changes discarded
    }
    switch (request.kind) {
        case Kind::New: {
            m_editor_new = request.map;
            if (auto made = editor_new(request.map); !made) {
                editor_notice(ui::tr("editor.new_failed", {ui::error_text(made.error(), "editor")}), true,
                              made.error().message);
            }
            break;
        }
        case Kind::Open:
            if (request.index < m_editor_files.size()) {
                const std::filesystem::path file = m_editor_files[request.index];
                if (auto opened = editor_open(file, editor_slot_of(file)); !opened) {
                    editor_notice(ui::tr("editor.open_failed", {ui::error_text(opened.error(), "editor")}), true,
                                  opened.error().message);
                }
            }
            break;
        case Kind::Save:
            if (m_editor->slot) {
                editor_save_game();
            } else if (!m_editor->package.empty()) {
                editor_save_to_package(m_editor->package, m_editor->package_scenario);
            } else if (m_editor->file.empty()) {
                if (EditorPanel* panel = m_hud ? m_hud->editor_panel() : nullptr) {
                    panel->ask_name(m_editor->source_name);
                }
            } else {
                editor_save(m_editor->file);
            }
            break;
        case Kind::SaveAs: {
            const std::string name = EditorPanel::clean_name(request.name);
            if (!name.empty() &&
                editor_save(own_scenario_folder() /
                            annokit::core::path_from_utf8(ui::to_utf8(name) + std::string(kScenarioEnding)))) {
                m_editor->package.clear();  // an own scenario now: Save writes it there
                m_editor->package_scenario.clear();
            }
            break;
        }
        case Kind::CampaignOrder:
            editor_campaign_order(request.name, request.index != 0);
            break;
        case Kind::CampaignAdd:
        case Kind::CampaignRemove:
            editor_campaign(request.name, request.kind == Kind::CampaignAdd);
            break;
        case Kind::SavePackage: {
            // The packages as the dialog lists them: the folders (editor_packages_model).
            std::vector<std::string> folders;
            for (const assets::ModPackage& p : m_packages) {
                if (p.archive.empty()) {
                    folders.push_back(p.id);
                }
            }
            if (request.index < folders.size()) {
                editor_save_to_package(folders[request.index], request.name);
            }
            break;
        }
        case Kind::Undo: {
            const std::string what = ui::tr("editor.step." + std::string(m_editor->document.history().next_undo()));
            const std::vector<sim::ScenarioMarker> markers = m_editor->document.world().markers();
            if (m_editor->document.undo()) {
                editor_islands_changed();
                editor_markers_stepped(markers);
                editor_notice(ui::tr("editor.undone", {what}), false, "undo");
            }
            break;
        }
        case Kind::Redo: {
            const std::string what = ui::tr("editor.step." + std::string(m_editor->document.history().next_redo()));
            const std::vector<sim::ScenarioMarker> markers = m_editor->document.world().markers();
            if (m_editor->document.redo()) {
                editor_islands_changed();
                editor_markers_stepped(markers);
                editor_notice(ui::tr("editor.redone", {what}), false, "redo");
            }
            break;
        }
        case Kind::Close:
            leave_editor();
            break;
        case Kind::ListFiles:
            list_editor_files();
            break;
        case Kind::Overlay:
            switch (static_cast<EditorOverlay>(request.index)) {
                case EditorOverlay::Owners:
                    m_show_owners = !m_show_owners;
                    break;
                case EditorOverlay::IslandNumbers:
                    m_show_island_numbers = !m_show_island_numbers;
                    break;
                case EditorOverlay::Coordinates:
                    m_show_coordinates = !m_show_coordinates;
                    break;
            }
            break;
        case Kind::Check:
            m_editor->check = editor_check();
            break;
        case Kind::PlaceIsland:
        case Kind::MoveIsland:
        case Kind::RotateIsland:
        case Kind::CopyIsland:
        case Kind::RemoveIsland:
        case Kind::StopPlacing:
            editor_island_request(request);
            break;
        case Kind::SaveIsland:
            editor_save_island(request.index);
            break;
        case Kind::Terrain:
            editor_terrain_request(request);
            break;
        case Kind::Objects:
            editor_objects_request(request);
            break;
        case Kind::RenameCity:
        case Kind::CityGoods:
        case Kind::CityTrade:
        case Kind::CityTradeReset:
        case Kind::CityOwner:
            editor_city_request(request);
            break;
        case Kind::ShipCargo:
        case Kind::ShipName:
        case Kind::ShipCannons:
        case Kind::ShipSale:
        case Kind::ShipRoute:
        case Kind::MoveShip:
        case Kind::CopyShip:
        case Kind::ShipOwner:
            editor_ship_request(request);
            break;
        case Kind::UnitPatrol:
        case Kind::UnitPatrolOff:
            editor_unit_request(request);
            break;
        case Kind::SetPlayer:
        case Kind::AddPlayer:
        case Kind::RemovePlayer:
        case Kind::SetRelations:
        case Kind::SetNeutral:
            editor_players_request(request);
            break;
        case Kind::RulesPreset:
        case Kind::RuleStep:
        case Kind::RandomStep:
        case Kind::RandomRoll:
        case Kind::RandomPreviewEnd:
            editor_rules_request(request);
            break;
        case Kind::MissionAdd:
        case Kind::MissionRemove:
        case Kind::MissionHolder:
        case Kind::GoalStep:
        case Kind::MissionText:
            editor_goals_request(request);
            break;
        case Kind::ScenarioStep:
        case Kind::ScenarioText:
            editor_scenario_request(request);
            break;
        case Kind::MarkerSelect:
        case Kind::MarkerRename:
        case Kind::MarkerRemove:
        case Kind::MarkerShipStart:
        case Kind::ListScripts:
        case Kind::ScriptLoad:
        case Kind::ScriptReload:
        case Kind::ScriptRemove:
            editor_markers_request(request);
            break;
        case Kind::TerrainCopy: {
            const auto& sel = m_editor->selection;
            if (!sel) {
                editor_notice(ui::tr("editor.terrain.refused.no_copy"), true, "nothing selected");
                break;
            }
            m_editor->clip =
                editor::copy_terrain(m_state->world, m_buildings, sel->island, sel->x0, sel->y0, sel->x1, sel->y1);
            editor_notice(
                ui::tr("editor.terrain.copied", {number(m_editor->clip.width), number(m_editor->clip.height)}), false,
                "terrain copied");
            break;
        }
        case Kind::TerrainTurn:
            m_editor->clip = editor::turned(m_editor->clip, m_buildings);
            break;
        case Kind::TerrainMirror:
            m_editor->clip = editor::mirrored(m_editor->clip, m_buildings);
            break;
        case Kind::MovePlaceholder:
        case Kind::RemovePlaceholder:
        case Kind::ChangePlaceholder:
            editor_placeholder_request(request);
            break;
        case Kind::ShowKeys:
            if (m_input) {
                m_input->show_key_help();
            }
            break;
        case Kind::SoundSwitch:
        case Kind::SoundVolume:
        case Kind::SoundTest:
            break;  // taken above (editor_sound_request)
        case Kind::TestPlay:
            editor_test_play(request.index > 0
                                 ? std::optional<sim::PlayerId>(static_cast<sim::PlayerId>(request.index - 1))
                                 : std::nullopt);
            return;  // the editor stands aside: nothing of it to do now
        case Kind::Recover:
            editor_recover();
            break;
        case Kind::ExportImage: {
            editor::MapImage image;
            try {
                image = editor::map_image(m_editor->document.world(), m_buildings);
            } catch (const std::bad_alloc&) {
                const auto error =
                    annokit::core::make_error(annokit::core::ErrorCode::PlatformError, "not enough memory");
                editor_notice(ui::tr("editor.export_image.failed", {ui::error_text(error, "editor")}), true,
                              error.message);
                break;
            }
            const std::filesystem::path path = next_screenshot_path("map");
            std::error_code ec;
            std::filesystem::create_directories(path.parent_path(), ec);
            if (auto written = annokit::core::write_png_rgba(path, image.width, image.height, image.rgba); !written) {
                editor_notice(ui::tr("editor.export_image.failed", {ui::error_text(written.error(), "editor")}), true,
                              written.error().message);
            } else {
                editor_notice(
                    ui::tr("editor.export_image.done", {ui::from_utf8(annokit::core::path_to_utf8(path.filename()))}),
                    false, "map picture " + annokit::core::path_to_utf8(path));
            }
            break;
        }
        case Kind::FindGo: {
            const auto found = editor_find(
                m_hud && m_hud->editor_panel() != nullptr ? m_hud->editor_panel()->find_text() : std::string());
            if (request.index < found.size()) {
                m_camera.center_on(found[request.index].tile);
                editor_pick(found[request.index].pick);
            }
            break;
        }
        case Kind::ShowIsland:
            if (request.index < m_editor->document.world().islands().size()) {
                const sim::WorldIsland& island = m_editor->document.world().islands()[request.index];
                m_camera.center_on(
                    render::TilePos{island.x + island.map.width() / 2, island.y + island.map.height() / 2});
                EditorPick pick{EditorPick::Kind::Island, static_cast<std::uint16_t>(request.index), island.x,
                                island.y};
                editor_pick(pick);
            }
            break;
        case Kind::ListIslandFiles:
            m_editor_files.clear();
            m_editor_file_rows.clear();
            for (const std::filesystem::path& p : files_in(own_island_folder(), {kScenarioEnding, ".scp"})) {
                m_editor_files.push_back(p);
                m_editor_file_rows.push_back(EditorFile{shown_name(p), ui::tr("editor.islands.own_files")});
            }
            break;
        case Kind::LoadIsland:
            if (request.index < m_editor_files.size()) {
                editor_load_island(m_editor_files[request.index],
                                   new_island_climate(m_editor->document.world(), request.island.climate).first);
            }
            break;
        case Kind::SetFertility: {
            auto op = editor::set_fertility(m_editor->document.world(), request.index, request.fertility);
            if (op) {
                m_editor->document.perform(std::move(op).value());
            }
            break;
        }
        case Kind::SetRandomFertility: {
            auto op = editor::set_random_fertility(m_editor->document.world(), request.index, request.fertility != 0);
            if (op) {
                m_editor->document.perform(std::move(op).value());
            }
            break;
        }
        case Kind::ResizeWorld: {
            const sim::World& world = m_editor->document.world();
            if (!world.simulation_state().empty()) {
                editor_notice(ui::tr("editor.islands.in_use.game"), true, "the map of a running game");
                break;
            }
            auto op = editor::resize_world(world, request.width, request.height, m_buildings);
            if (!op) {
                editor_notice(ui::tr("editor.world_size.failed"), true, op.error().message);
                break;
            }
            m_editor->document.perform(std::move(op).value());
            editor_islands_changed();
            editor_notice(ui::tr("editor.world_size.done", {number(request.width), number(request.height)}), false,
                          "map size changed");
            break;
        }
    }
}

namespace {

/// Whether the panel's page is about what is picked: the selection, or a selected island's fertility.
bool shows_pick(EditorPanel::Page page) {
    return page == EditorPanel::Page::Selection || page == EditorPanel::Page::Fertility ||
           page == EditorPanel::Page::CityName || page == EditorPanel::Page::CityGoods ||
           page == EditorPanel::Page::ShipCargo || page == EditorPanel::Page::ShipWare ||
           page == EditorPanel::Page::ShipRoute || page == EditorPanel::Page::ShipName ||
           page == EditorPanel::Page::CityTrade || page == EditorPanel::Page::CityWare;
}

/// The note of why an island cannot be turned, copied or taken out; empty if it can.
std::string use_note(sim::World::IslandUse use) {
    using Use = sim::World::IslandUse;
    switch (use) {
        case Use::None:
            return {};
        case Use::Cities:
            return ui::tr("editor.islands.in_use.cities");
        case Use::Buildings:
            return ui::tr("editor.islands.in_use.buildings");
        case Use::Units:
            return ui::tr("editor.islands.in_use.units");
        case Use::RunningGame:
            return ui::tr("editor.islands.in_use.game");
    }
    return {};
}

}  // namespace

void MapViewer::editor_island_request(const EditorRequest& request) {
    using Kind = EditorRequest::Kind;
    using Placing = EditorSession::Placing;
    const sim::World& world = m_editor->document.world();
    if (request.kind == Kind::StopPlacing) {
        if (m_editor->placing) {
            (void)editor_cancel_place();
        }
        return;
    }
    if (request.kind == Kind::PlaceIsland && request.island.placeholder) {
        Placing p;
        p.kind = Placing::Kind::NewPlaceholder;
        p.placeholder.climate = std::min(request.island.climate, assets::ScenarioPlan::kClimateByPosition);
        p.placeholder.size = request.island.size;
        std::tie(p.width, p.height) = editor::placeholder_size(p.placeholder);
        // The page of new islands, or the selection's "Place another".
        const EditorPanel* panel = m_hud ? m_hud->editor_panel() : nullptr;
        p.page = panel != nullptr ? panel->page() : EditorPanel::Page::Islands;
        m_editor->placing = std::move(p);
        editor_notice(ui::tr("editor.placeholder.placing"), false, "placing a placeholder");
        return;
    }
    if (request.kind == Kind::PlaceIsland) {
        const auto number = world.free_island_number();
        editor::NewIsland wanted;
        wanted.shape = request.island.own_shape ? editor::NewIsland::Shape::Own : editor::NewIsland::Shape::Template;
        std::tie(wanted.climate, wanted.own_climate) = new_island_climate(world, request.island.climate);
        wanted.size = request.island.size;
        wanted.seed = request.island.seed;
        wanted.package_islands = m_options.world.package_islands;
        std::vector<std::string> warnings;
        auto made = number ? editor::make_island(wanted, *number, m_buildings, &m_game, &warnings)
                           : annokit::core::Result<sim::WorldIsland>(annokit::core::make_error(
                                 annokit::core::ErrorCode::LimitExceeded, "no island number is free"));
        for (const std::string& w : warnings) {
            std::fprintf(stderr, "warning: %s\n", w.c_str());
        }
        if (!made) {
            editor_notice(ui::tr("editor.islands.failed", {ui::error_text(made.error(), "editor")}), true,
                          made.error().message);
            return;
        }
        Placing p;
        p.kind = Placing::Kind::New;
        p.width = made->map.width();
        p.height = made->map.height();
        p.island = std::move(made).value();
        p.page = EditorPanel::Page::Islands;
        m_editor->placing = std::move(p);
        editor_notice(ui::tr("editor.islands.placing"), false, "placing a new island");
        return;
    }
    if (request.index >= world.islands().size()) {
        return;
    }
    const std::string name = number(request.index + 1);
    const sim::World::IslandUse use = world.island_use(request.index);
    const bool moving = request.kind == Kind::MoveIsland;
    if (use != sim::World::IslandUse::None &&
        !(moving && use != sim::World::IslandUse::Units && use != sim::World::IslandUse::RunningGame)) {
        editor_notice(use_note(use), true, "the island is in use");
        return;
    }
    switch (request.kind) {
        case Kind::MoveIsland:
        case Kind::CopyIsland: {
            const sim::WorldIsland& island = world.islands()[request.index];
            Placing p;
            p.kind = moving ? Placing::Kind::Move : Placing::Kind::Copy;
            p.index = request.index;
            p.width = island.map.width();
            p.height = island.map.height();
            p.page = EditorPanel::Page::Selection;
            m_editor->placing = std::move(p);
            editor_notice(ui::tr("editor.islands.placing"), false, "placing an island");
            return;
        }
        case Kind::RotateIsland:
            if (editor_perform(editor::rotate_island(world, request.index, m_buildings))) {
                editor_notice(ui::tr("editor.islands.rotated", {name}), false, "island turned");
            }
            return;
        case Kind::RemoveIsland:
            if (editor_perform(editor::remove_island(world, request.index, m_buildings))) {
                m_editor->pick = EditorPick{};
                if (m_hud && m_hud->editor_panel() != nullptr) {
                    m_hud->editor_panel()->show_document();
                }
                editor_notice(ui::tr("editor.islands.removed", {name}), false, "island deleted");
            }
            return;
        default:
            return;
    }
}

void MapViewer::editor_placeholder_request(const EditorRequest& request) {
    using Kind = EditorRequest::Kind;
    const sim::World& world = m_editor->document.world();
    if (!editor::placeholder_open(world, request.index)) {
        return;
    }
    const assets::ScenarioPlan::Island& now = world.planned_islands()->plan.islands[request.index];
    const std::string name = number(request.index + 1);
    switch (request.kind) {
        case Kind::MovePlaceholder: {
            EditorSession::Placing p;
            p.kind = EditorSession::Placing::Kind::MovePlaceholder;
            p.index = request.index;
            p.placeholder = now;
            std::tie(p.width, p.height) = editor::placeholder_size(now);
            p.page = EditorPanel::Page::Selection;
            m_editor->placing = std::move(p);
            editor_notice(ui::tr("editor.placeholder.placing"), false, "placing a placeholder");
            return;
        }
        case Kind::RemovePlaceholder:
            if (editor_perform(editor::remove_placeholder(world, request.index))) {
                m_editor->pick = EditorPick{};
                if (m_hud && m_hud->editor_panel() != nullptr) {
                    m_hud->editor_panel()->show_document();
                }
                editor_notice(ui::tr("editor.placeholder.removed", {name}), false, "placeholder deleted");
            }
            return;
        case Kind::ChangePlaceholder: {
            assets::ScenarioPlan::Island changed = now;
            changed.climate = request.island.climate;
            changed.size = request.island.size;
            auto op = editor::change_placeholder(world, request.index, changed);
            // A size class without room is passed over, in the direction the button went.
            const bool forward = (request.island.size + 5 - now.size) % 5 == 1;
            for (int tries = 0; !op && request.island.size != now.size && tries < 3; ++tries) {
                changed.size = static_cast<std::uint8_t>((changed.size + (forward ? 1 : 4)) % 5);
                if (changed.size == now.size) {
                    break;
                }
                op = editor::change_placeholder(world, request.index, changed);
            }
            if (!op) {
                editor_notice(ui::tr("editor.placeholder.no_room"), true, op.error().message);
                return;
            }
            m_editor->document.perform(std::move(op).value());
            return;
        }
        default:
            return;
    }
}

std::filesystem::path MapViewer::own_island_folder() {
    const std::filesystem::path folder = data_folder() / kOwnIslandsFolder;
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    return folder;
}

void MapViewer::editor_save_island(std::size_t index) {
    const sim::World& world = m_editor->document.world();
    if (index >= world.islands().size()) {
        return;
    }
    if (const sim::World::IslandUse use = world.island_use(index); use != sim::World::IslandUse::None) {
        editor_notice(use_note(use), true, "the island is in use");
        return;
    }
    auto bytes = editor::save_island(world, index, m_buildings);
    if (!bytes) {
        editor_notice(ui::tr("editor.save_failed", {ui::error_text(bytes.error(), "editor")}), true,
                      bytes.error().message);
        return;
    }
    // The first free name of "island 1", "island 2", ...
    const std::filesystem::path folder = own_island_folder();
    std::filesystem::path file;
    for (std::size_t n = 1;; ++n) {
        file = folder / (ui::tr("editor.islands.file_name", {number(n)}) + std::string(kScenarioEnding));
        std::error_code ec;
        if (!std::filesystem::exists(file, ec) || n > 9999) {
            break;
        }
    }
    if (auto written = annokit::core::write_file_atomic(file, *bytes); !written) {
        editor_notice(ui::tr("editor.save_failed", {ui::error_text(written.error(), "editor")}), true,
                      written.error().message);
        return;
    }
    editor_notice(ui::tr("editor.islands.saved", {shown_name(file)}), false,
                  "island saved " + annokit::core::path_to_utf8(file));
}

void MapViewer::editor_load_island(const std::filesystem::path& file, std::uint8_t climate) {
    auto bytes = annokit::core::read_file(file);
    std::vector<std::string> warnings;
    auto island = bytes ? editor::load_island(*bytes, m_buildings, &m_game, &warnings, climate)
                        : annokit::core::Result<sim::WorldIsland>(bytes.error());
    for (const std::string& w : warnings) {
        std::fprintf(stderr, "warning: %s\n", w.c_str());
    }
    if (!island) {
        editor_notice(ui::tr("editor.islands.failed", {ui::error_text(island.error(), "editor")}), true,
                      island.error().message);
        return;
    }
    EditorSession::Placing p;
    p.kind = EditorSession::Placing::Kind::New;
    p.width = island->map.width();
    p.height = island->map.height();
    p.island = std::move(island).value();
    p.page = EditorPanel::Page::Islands;
    m_editor->placing = std::move(p);
    editor_notice(ui::tr("editor.islands.placing"), false,
                  "placing an island from " + annokit::core::path_to_utf8(file));
}

bool MapViewer::editor_perform(annokit::core::Result<std::unique_ptr<editor::Operation>> op) {
    if (!op) {
        editor_notice(ui::tr("editor.islands.no_room"), true, op.error().message);
        return false;
    }
    m_editor->document.perform(std::move(op).value());
    editor_islands_changed();
    return true;
}

void MapViewer::editor_islands_changed() {
    if (!m_editor) {
        return;
    }
    m_building_figures = render::collect_building_figures(m_state->world, m_buildings, m_figures);
    // The land units as they stand now: the editor's world does not run, so nothing else draws
    // or finds a unit placed, taken away or brought back by undo.
    m_soldiers.reset(m_state->world, m_buildings, m_figures);
    m_camera.set_world_size(m_state->world.width(), m_state->world.height());
    if (m_hud) {
        m_hud->rebuild_minimap();
    }
    const std::size_t islands = m_state->world.islands().size();
    EditorPick& pick = m_editor->pick;
    if ((pick.kind == EditorPick::Kind::Island || pick.kind == EditorPick::Kind::Building) && pick.island >= islands) {
        pick = EditorPick{};
    }
    if (pick.kind == EditorPick::Kind::Placeholder && !editor::placeholder_open(m_state->world, pick.island)) {
        pick = EditorPick{};
    }
    if (m_editor->placing) {
        using Kind = EditorSession::Placing::Kind;
        const EditorSession::Placing& p = *m_editor->placing;
        if (((p.kind == Kind::Move || p.kind == Kind::Copy) && p.index >= islands) ||
            (p.kind == Kind::MovePlaceholder && !editor::placeholder_open(m_state->world, p.index))) {
            m_editor->placing.reset();
        }
    }
    if (const auto& s = m_editor->selection;
        s && (s->island >= islands || s->x1 >= m_state->world.islands()[s->island].map.width() ||
              s->y1 >= m_state->world.islands()[s->island].map.height())) {
        m_editor->selection.reset();
    }
}

std::pair<std::int64_t, std::int64_t> MapViewer::editor_place_origin(const render::TilePos& tile) const {
    const auto& p = *m_editor->placing;
    return {std::int64_t{tile.x} - p.width / 2, std::int64_t{tile.y} - p.height / 2};
}

bool MapViewer::editor_place(const render::TilePos& tile) {
    if (m_editor && m_editor->patrol_for && !m_editor->preview_plan) {
        editor_set_patrol(tile);
        return true;
    }
    if (!m_editor || !m_editor->placing || m_editor->preview_plan) {
        return false;
    }
    using Kind = EditorSession::Placing::Kind;
    const EditorSession::Placing& p = *m_editor->placing;
    const sim::World& world = m_editor->document.world();
    if (p.of_ship()) {
        editor_place_ship(tile);
        return true;
    }
    const auto [x, y] = editor_place_origin(tile);
    if (p.kind == Kind::NewPlaceholder || p.kind == Kind::MovePlaceholder) {
        const bool moving = p.kind == Kind::MovePlaceholder;
        const std::optional<std::size_t> own = moving ? std::optional<std::size_t>(p.index) : std::nullopt;
        if (!editor::free_for_placeholder(world, x, y, p.width, p.height, own)) {
            editor_notice(ui::tr("editor.placeholder.no_room"), true, "no room for the placeholder");
            return true;
        }
        const auto ux = static_cast<std::uint32_t>(x);
        const auto uy = static_cast<std::uint32_t>(y);
        const std::size_t index = moving ? p.index : world.planned_islands()->plan.islands.size();
        assets::ScenarioPlan::Island moved = p.placeholder;
        moved.x = ux;
        moved.y = uy;
        if (!editor_perform(moving
                                ? editor::change_placeholder(world, p.index, moved)
                                : editor::add_placeholder(world, p.placeholder.climate, p.placeholder.size, ux, uy))) {
            return true;
        }
        m_editor->placing.reset();
        EditorPick pick;
        pick.kind = EditorPick::Kind::Placeholder;
        pick.island = static_cast<std::uint16_t>(index);
        pick.x = tile.x;
        pick.y = tile.y;
        if (m_hud && m_hud->editor_panel() != nullptr && m_hud->editor_panel()->show_selection()) {
            m_editor->pick = pick;
        }
        editor_notice(ui::tr(moving ? "editor.placeholder.moved" : "editor.placeholder.placed", {number(index + 1)}),
                      false, moving ? "placeholder moved" : "placeholder placed");
        return true;
    }
    const std::optional<std::size_t> except = p.kind == Kind::Move ? std::optional<std::size_t>(p.index) : std::nullopt;
    if (!editor::free_place(world, x, y, p.width, p.height, except)) {
        editor_notice(ui::tr("editor.islands.no_room"), true, "no room for the island");
        return true;
    }
    if (editor::ship_in_way(world, x, y, p.width, p.height, except)) {
        editor_notice(ui::tr("editor.islands.ship"), true, "a ship is in the way");
        return true;
    }
    const auto ux = static_cast<std::uint32_t>(x);
    const auto uy = static_cast<std::uint32_t>(y);
    const std::size_t index = p.kind == Kind::Move ? p.index : world.islands().size();
    const bool moved = p.kind == Kind::Move;
    bool done = false;
    switch (p.kind) {
        case Kind::New:
            done = editor_perform(editor::add_island(world, *p.island, ux, uy, m_buildings));
            break;
        case Kind::Move:
            done = editor_perform(editor::move_island(world, p.index, ux, uy, m_buildings));
            break;
        case Kind::Copy:
            done = editor_perform(editor::copy_island(world, p.index, ux, uy, m_buildings));
            break;
        case Kind::NewPlaceholder:
        case Kind::MovePlaceholder:
        case Kind::MoveShip:
        case Kind::CopyShip:
            break;  // above
    }
    if (!done) {
        return true;  // still in hand: another place may do
    }
    m_editor->placing.reset();
    // The island put down is the one the panel shows.
    EditorPick pick;
    pick.kind = EditorPick::Kind::Island;
    pick.island = static_cast<std::uint16_t>(index);
    pick.x = tile.x;
    pick.y = tile.y;
    if (m_hud && m_hud->editor_panel() != nullptr && m_hud->editor_panel()->show_selection()) {
        m_editor->pick = pick;
    }
    editor_notice(ui::tr(moved ? "editor.islands.moved" : "editor.islands.placed", {number(index + 1)}), false,
                  moved ? "island moved" : "island placed");
    return true;
}

bool MapViewer::editor_cancel_place() {
    if (!m_editor) {
        return false;
    }
    if (m_editor->patrol_for) {
        m_editor->patrol_for.reset();
        m_editor->notice.clear();
        return true;
    }
    if (!m_editor->placing) {
        // Nothing being placed: an object in hand (the page "Objects") is put away, the tool
        // "Select" takes over.
        const EditorPanel* panel = m_hud ? m_hud->editor_panel() : nullptr;
        if (panel == nullptr || panel->page() != EditorPanel::Page::Objects || m_editor->object_drag) {
            return false;
        }
        m_hud->editor_tool(EditorTool::Select);
        m_editor->notice.clear();
        return true;
    }
    m_editor->placing.reset();
    m_editor->notice.clear();
    return true;
}

void MapViewer::editor_pick(const EditorPick& pick) {
    if (!m_editor || m_editor->preview_plan || !m_hud || m_hud->editor_panel() == nullptr) {
        return;
    }
    if (m_hud->editor_panel()->show_selection()) {
        m_editor->pick = pick;
        // Open sea in a placeholder's rectangle: the placeholder.
        if (pick.kind == EditorPick::Kind::Sea) {
            if (const auto placeholder = editor::placeholder_at(m_editor->document.world(), pick.x, pick.y)) {
                m_editor->pick.kind = EditorPick::Kind::Placeholder;
                m_editor->pick.island = static_cast<std::uint16_t>(*placeholder);
            }
        }
    }
}

void MapViewer::editor_properties(EditorModel& m) const {
    const sim::World& world = m_editor->document.world();
    const EditorPick& pick = m_editor->pick;
    const auto add = [&](const char* label, std::string value) {
        m.properties.push_back(EditorProperty{ui::tr(label), std::move(value)});
    };
    using Kind = EditorPick::Kind;
    switch (pick.kind) {
        case Kind::None:
            return;
        case Kind::Placeholder: {
            if (!editor::placeholder_open(world, pick.island)) {
                return;
            }
            const assets::ScenarioPlan::Island& e = world.planned_islands()->plan.islands[pick.island];
            const auto [w, h] = editor::placeholder_size(e);
            m.selection = ui::tr("editor.placeholder.name", {number(pick.island + 1U)});
            add("editor.prop.position", tiles(e.x, e.y));
            add("editor.prop.size", ui::tr("editor.size", {number(w), number(h)}));
            add("editor.prop.climate", ui::tr(e.climate == 0   ? "editor.prop.north"
                                              : e.climate == 1 ? "editor.prop.south"
                                                               : "editor.placeholder.by_place"));
            add("editor.placeholder.template", e.template_number == assets::ScenarioPlan::kRandomTemplate
                                                   ? ui::tr("editor.placeholder.random")
                                                   : number(e.template_number));
            return;
        }
        case Kind::Sea:
            if (pick.x >= world.width() || pick.y >= world.height()) {
                return;
            }
            m.selection = ui::tr("editor.prop.sea");
            add("editor.prop.position", tiles(pick.x, pick.y));
            return;
        case Kind::Island:
        case Kind::Building: {
            if (pick.island >= world.islands().size()) {
                return;
            }
            const sim::WorldIsland& island = world.islands()[pick.island];
            if (pick.kind == Kind::Island) {
                m.selection = ui::tr("editor.prop.island", {number(pick.island + 1U)});
                add("editor.prop.position", tiles(island.x, island.y));
                add("editor.prop.size",
                    ui::tr("editor.size", {number(island.map.width()), number(island.map.height())}));
                const sim::Climate* own = sim::island_climate(world.balance().climates, island);
                add("editor.prop.climate", own != nullptr                   ? own->name(ui::current_language())
                                           : island.header.climate % 2 == 0 ? ui::tr("editor.prop.north")
                                                                            : ui::tr("editor.prop.south"));
                add("editor.prop.deposits", number(island.header.deposits.size()));
                std::size_t cities = 0;
                for (const sim::City& c : world.cities()) {
                    cities += c.island == pick.island ? 1U : 0U;
                }
                add("editor.prop.cities", number(cities));
                return;
            }
            if (pick.x >= island.map.width() || pick.y >= island.map.height()) {
                return;
            }
            const sim::SubTile t = island.map.sub_tile(m_buildings, pick.x, pick.y);
            if (t.building == nullptr || t.origin_x != static_cast<std::int32_t>(pick.x) ||
                t.origin_y != static_cast<std::int32_t>(pick.y)) {
                return;  // gone
            }
            m.selection = building_name(*t.building, m_buildings, m_hud ? m_hud->texts() : nullptr);
            add("editor.prop.island_number", number(pick.island + 1U));
            add("editor.prop.position", tiles(island.x + pick.x, island.y + pick.y));
            const std::uint8_t city = island.map.top(pick.x, pick.y).city;
            for (const sim::City& c : world.cities()) {
                if (c.island == pick.island && c.index == city) {
                    add("editor.prop.city", city_name(c));
                    add("editor.prop.owner", editor_owner_label(world, c.owner));
                    break;
                }
            }
            return;
        }
        case Kind::Ship: {
            const sim::Ship* ship = world.ship(pick.id);
            if (ship == nullptr) {
                return;
            }
            m.selection = ship_name(*ship);
            add("editor.prop.owner", editor_owner_label(world, ship->owner));
            add("editor.prop.position", tiles(ship->x, ship->y));
            add("editor.prop.cannons", number(ship->cannons));
            std::uint64_t load = 0;
            for (const sim::CargoSlot& slot : ship->cargo) {
                load += slot.ware != 0 ? slot.amount : 0U;
            }
            add("editor.prop.cargo", ui::tr("editor.prop.tons", {number(static_cast<std::size_t>(load / 32U))}));
            return;
        }
        case Kind::Soldier: {
            const sim::Soldier* soldier = world.soldier(pick.id);
            if (soldier == nullptr) {
                return;
            }
            if (soldier->figure == assets::figure::kSpearman) {
                m.selection = ui::tr("editor.objects.unit.spearman");
            } else if (std::string name = editor_unit_name(soldier->figure); !name.empty()) {
                m.selection = std::move(name);
            } else {
                m.selection = ui::tr("editor.prop.unit");
            }
            add("editor.prop.owner", editor_owner_label(world, soldier->owner));
            add("editor.prop.position", tiles(static_cast<std::uint32_t>(std::max(0, soldier->pos_x / 4096)),
                                              static_cast<std::uint32_t>(std::max(0, soldier->pos_y / 4096))));
            if (soldier->patrol.active) {
                const sim::Target& to = soldier->patrol.points[1];
                add("editor.prop.patrol", ui::tr("editor.prop.patrol_to", {number(to.x / 2), number(to.y / 2)}));
            }
            return;
        }
    }
}

namespace {

/// A line of the check list for a problem of the missions.
std::string goal_problem_text(const sim::World& world, const editor::GoalProblem& p) {
    using Kind = editor::GoalProblem::Kind;
    const std::string mission = std::to_string(p.mission + 1);
    const sim::Player* player = world.player(p.player);
    const std::string who = player != nullptr ? MapViewer::editor_player_label(*player)
                                              : ui::tr("editor.goals.slot", {std::to_string(p.player + 1)});
    switch (p.kind) {
        case Kind::NobodyHolds:
            return ui::tr("editor.check.goal.nobody_holds", {mission});
        case Kind::NoGoals:
            return ui::tr("editor.check.goal.no_goals", {mission});
        case Kind::HumanWithout:
            return ui::tr("editor.check.goal.human_without", {who});
        case Kind::NoIsland:
            return ui::tr("editor.check.goal.no_island", {mission, std::to_string(p.detail + 1)});
        case Kind::UnknownGood:
            return ui::tr("editor.check.goal.unknown_good", {mission, std::to_string(p.detail + 1)});
        case Kind::NoPlayer:
            return ui::tr("editor.check.goal.no_player", {mission, who});
        case Kind::DefeatSelf:
            return ui::tr("editor.check.goal.defeat_self", {mission, who});
        case Kind::TooFewOpponents:
            return ui::tr("editor.check.goal.few_opponents", {mission, std::to_string(p.detail)});
        case Kind::TargetNoCity:
            return ui::tr("editor.check.goal.target_no_city", {mission});
    }
    return {};
}

}  // namespace

std::vector<EditorCheckLine> MapViewer::editor_check() const {
    using Line = EditorCheckLine;
    std::vector<Line> lines;
    const editor::Document& doc = m_editor->document;
    const sim::World& world = doc.world();
    // What keeps the scenario from being saved: the world must hold together, its own parts be right.
    lines.push_back(Line{ui::tr("editor.check.saving"), Line::Kind::Heading});
    const std::size_t first = lines.size();
    if (auto valid = sim::validate(world); !valid) {
        lines.push_back(Line{ui::tr("editor.check.world", {ui::from_utf8(valid.error().message)}), Line::Kind::Error});
    }
    for (const std::string& p : doc.check_scenario()) {
        lines.push_back(
            Line{ui::tr("editor.check.scenario", {ui::from_utf8(p)}), Line::Kind::Error, Line::Target::Scenario});
    }
    // Packages the scenario needs that are not installed: what they bring is missing in the game.
    if (const auto& needed = world.packages()) {
        for (const assets::ContentPackage& p : *needed) {
            if (std::none_of(m_packages.begin(), m_packages.end(),
                             [&](const assets::ModPackage& q) { return q.id == p.id; })) {
                lines.push_back(Line{ui::tr("editor.check.package_missing", {ui::from_utf8(assets::package_label(p))}),
                                     Line::Kind::Warning, Line::Target::Scenario});
            }
        }
    }
    // Start places at random need two places at least, else every player starts where it is.
    if (const auto& info = world.scenario_info(); info && info->shuffle_starts && sim::start_places(world).size() < 2) {
        lines.push_back(Line{ui::tr("editor.check.start_places"), Line::Kind::Warning, Line::Target::Scenario});
    }
    if (lines.size() == first) {
        lines.push_back(Line{ui::tr("editor.check.fine"), Line::Kind::Fine});
    }
    // What the missions cannot meet, meet at once or leave out: worth knowing, not a fault.
    lines.push_back(Line{ui::tr("editor.check.goals"), Line::Kind::Heading});
    const auto goal_problems = editor::goal_problems(world);
    for (const editor::GoalProblem& p : goal_problems) {
        lines.push_back(Line{goal_problem_text(world, p), Line::Kind::Warning, Line::Target::Goals, p.mission});
    }
    if (goal_problems.empty()) {
        const bool any_goals = std::any_of(world.missions().begin(), world.missions().end(), [](const sim::Mission& m) {
            return (m.goals & ~sim::goal::kComputers) != 0;
        });
        lines.push_back(
            Line{ui::tr(any_goals ? "editor.check.goals_fine" : "editor.check.no_missions"), Line::Kind::Fine});
    }
    // What each player finds around its start, and what is uneven between them.
    const auto areas = editor::start_areas(world, m_buildings);
    if (areas.size() >= 2) {
        lines.push_back(Line{ui::tr("editor.check.starts"), Line::Kind::Heading});
        static constexpr std::array<const char*, editor::kStartCrops> kCrops = {
            "editor.crop.tobacco", "editor.crop.spices", "editor.crop.sugar",
            "editor.crop.cotton",  "editor.crop.wine",   "editor.crop.cocoa"};
        const auto who = [&](sim::PlayerId id) {
            const sim::Player* p = world.player(id);
            return p != nullptr ? editor_player_label(*p) : ui::tr("editor.goals.slot", {number(id + 1U)});
        };
        for (const editor::StartArea& a : areas) {
            std::string crops;
            for (std::size_t c = 0; c < editor::kStartCrops; ++c) {
                if (a.crops[c] != 0) {
                    crops += (crops.empty() ? "" : ", ") + ui::tr(kCrops[c]);
                }
            }
            if (a.random_crops != 0) {
                crops +=
                    (crops.empty() ? "" : ", ") + ui::tr("editor.check.start_random_crops", {number(a.random_crops)});
            }
            if (a.islands == 0) {
                lines.push_back(
                    Line{ui::tr("editor.check.start_sea", {who(a.player), number(a.rival)}), Line::Kind::Note});
                continue;
            }
            lines.push_back(Line{ui::tr("editor.check.start",
                                        {who(a.player),
                                         a.islands == 1 ? ui::tr("editor.check.start_islands.one")
                                                        : ui::tr("editor.check.start_islands", {number(a.islands)}),
                                         number(a.land), crops.empty() ? ui::tr("editor.check.start_no_crops") : crops,
                                         number(a.ore), number(a.gold), number(a.rival)}),
                                 Line::Kind::Note});
        }
        const auto uneven = editor::unfairness(areas);
        for (const editor::Unfairness& u : uneven) {
            using UK = editor::Unfairness::Kind;
            const std::string text = u.kind == UK::Land  ? ui::tr("editor.check.unfair.land", {who(u.player)})
                                     : u.kind == UK::Ore ? ui::tr("editor.check.unfair.ore", {who(u.player)})
                                     : u.kind == UK::Gold
                                         ? ui::tr("editor.check.unfair.gold", {who(u.player)})
                                         : ui::tr("editor.check.unfair.crop", {who(u.player), ui::tr(kCrops[u.crop])});
            lines.push_back(Line{text, Line::Kind::Warning});
        }
        if (uneven.empty()) {
            lines.push_back(Line{ui::tr("editor.check.fair"), Line::Kind::Fine});
        }
    }
    // What the original cannot have: a fault only while the scenario is to keep to its limits.
    const auto& info = world.scenario_info();
    const bool keep = info && info->original_limits;
    lines.push_back(Line{ui::tr(keep ? "editor.check.limits_kept" : "editor.check.limits"), Line::Kind::Heading});
    const auto problems = editor::original_limit_problems(world);
    for (const editor::LimitProblem& p : problems) {
        using LK = editor::LimitProblem::Kind;
        const bool on_island = p.kind == LK::IslandSize || p.kind == LK::Deposits || p.kind == LK::IslandCities;
        const bool of_players = p.kind == LK::Players || p.kind == LK::PiratePeace || p.kind == LK::FirstIsland;
        const Line::Target target = on_island                   ? Line::Target::Island
                                    : p.kind == LK::MapSize     ? Line::Target::WorldSize
                                    : of_players                ? Line::Target::Players
                                    : p.kind == LK::StartPlaces ? Line::Target::Scenario
                                                                : Line::Target::None;
        lines.push_back(Line{limit_text(p), keep ? Line::Kind::Warning : Line::Kind::Note, target, p.island});
    }
    if (problems.empty()) {
        lines.push_back(Line{ui::tr("editor.check.fits"), Line::Kind::Fine});
    }
    return lines;
}

void MapViewer::draw_editor_marks() {
    if (!m_editor || m_hud == nullptr) {
        return;
    }
    const sim::World& world = m_state->world;
    const render::WorldView view = render::fit_view(m_camera.view(), world);
    const ui::Rect& v = m_hud->game_view();
    std::vector<ui::DrawItem> items;
    const auto text_at = [&](double x, double y, std::string text) {
        const auto [px, py] = render::text_figure_point(view, x, y, 0.0);
        double sx = 0.0;
        double sy = 0.0;
        m_camera.world_to_screen(px, py, sx, sy);
        const auto ix = static_cast<std::int32_t>(std::floor(sx));
        const auto iy = static_cast<std::int32_t>(std::floor(sy));
        if (ix < v.x || ix > v.x + v.w || iy < v.y || iy > v.y + v.h) {
            return;
        }
        ui::DrawItem d;
        d.kind = ui::DrawItem::Kind::Text;
        d.block = 0;  // the normal font: larger than the small one of the corner's lines
        d.colour = 0;
        d.align = ui::Align::Centre;
        d.x = ix;
        d.y = iy;
        d.text = std::move(text);
        items.push_back(std::move(d));
    };
    if (m_show_island_numbers) {
        for (std::size_t i = 0; i < world.islands().size(); ++i) {
            const sim::WorldIsland& island = world.islands()[i];
            text_at(island.x + island.map.width() / 2.0, island.y + island.map.height() / 2.0,
                    ui::tr("editor.prop.island", {number(i + 1)}));
        }
    }
    const auto screen = [&](double x, double y) {
        const auto [px, py] = render::text_figure_point(view, x, y, 0.0);
        double sx = 0.0;
        double sy = 0.0;
        m_camera.world_to_screen(px, py, sx, sy);
        return std::pair<double, double>{sx, sy};
    };
    // A rectangle of the map as a dotted line: a dot of 3 x 3 pixels every 6.
    // A dotted line between two points of the map (in tiles).
    const auto segment = [&](double wx0, double wy0, double wx1, double wy1, std::int32_t ink) {
        const auto [ax, ay] = screen(wx0, wy0);
        const auto [bx, by] = screen(wx1, wy1);
        const double length = std::hypot(bx - ax, by - ay);
        if (std::max(ax, bx) < v.x || std::max(ay, by) < v.y || std::min(ax, bx) > v.x + v.w ||
            std::min(ay, by) > v.y + v.h) {
            return;  // beside the view
        }
        const auto dots = static_cast<std::int32_t>(std::min(4000.0, length / 6.0));
        for (std::int32_t d = 0; d <= dots; ++d) {
            const double t = dots == 0 ? 0.0 : static_cast<double>(d) / dots;
            const auto dx = static_cast<std::int32_t>(std::floor(ax + (bx - ax) * t)) - 1;
            const auto dy = static_cast<std::int32_t>(std::floor(ay + (by - ay) * t)) - 1;
            if (dx < v.x || dy < v.y || dx + 3 > v.x + v.w || dy + 3 > v.y + v.h) {
                continue;
            }
            ui::DrawItem dot;
            dot.kind = ui::DrawItem::Kind::Fill;
            dot.x = dx;
            dot.y = dy;
            dot.w = 3;
            dot.h = 3;
            dot.colour = ink;
            items.push_back(std::move(dot));
        }
    };
    const auto outline = [&](std::int64_t x0, std::int64_t y0, double w, double h, std::int32_t ink) {
        const auto x = static_cast<double>(x0);
        const auto y = static_cast<double>(y0);
        segment(x, y, x + w, y, ink);
        segment(x + w, y, x + w, y + h, ink);
        segment(x + w, y + h, x, y + h, ink);
        segment(x, y + h, x, y, ink);
    };
    // The rim of a set of tiles: each side of a tile whose neighbour is not in the set.
    const auto rim = [&](const std::vector<std::pair<std::uint32_t, std::uint32_t>>& tiles, std::int32_t ink) {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> sorted = tiles;
        std::sort(sorted.begin(), sorted.end());
        const auto in = [&](std::int64_t x, std::int64_t y) {
            return x >= 0 && y >= 0 &&
                   std::binary_search(sorted.begin(), sorted.end(),
                                      std::pair{static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)});
        };
        for (const auto& [tx, ty] : tiles) {
            const auto x = static_cast<double>(tx);
            const auto y = static_cast<double>(ty);
            if (!in(std::int64_t{tx}, std::int64_t{ty} - 1)) {
                segment(x, y, x + 1, y, ink);
            }
            if (!in(std::int64_t{tx} + 1, std::int64_t{ty})) {
                segment(x + 1, y, x + 1, y + 1, ink);
            }
            if (!in(std::int64_t{tx}, std::int64_t{ty} + 1)) {
                segment(x + 1, y + 1, x, y + 1, ink);
            }
            if (!in(std::int64_t{tx} - 1, std::int64_t{ty})) {
                segment(x, y + 1, x, y, ink);
            }
        }
    };
    // The scenario's markers while their page is open: points and areas in light blue, the one
    // selected in white, a new one being dragged in green.
    if (const EditorPanel* panel = m_hud->editor_panel();
        panel != nullptr &&
        (panel->page() == EditorPanel::Page::Markers || panel->page() == EditorPanel::Page::MarkerName)) {
        const std::int32_t ink = ui::rgb_ink(assets::Rgba{120, 200, 250, 255});
        const std::int32_t chosen = ui::rgb_ink(assets::Rgba{250, 250, 250, 255});
        const auto& markers = m_editor->document.world().markers();
        for (std::size_t i = 0; i < markers.size(); ++i) {
            const sim::ScenarioMarker& mk = markers[i];
            outline(mk.x, mk.y, mk.width, mk.height, m_editor->marker == i ? chosen : ink);
            text_at(mk.x + mk.width / 2.0, mk.y + mk.height / 2.0, ui::from_utf8(mk.name));
        }
        if (m_editor->marker_from && m_editor->marker_to) {
            const auto [ax, ay] = *m_editor->marker_from;
            const auto [bx, by] = *m_editor->marker_to;
            outline(std::min(ax, bx), std::min(ay, by), static_cast<double>(std::abs(bx - ax) + 1),
                    static_cast<double>(std::abs(by - ay) + 1), ui::rgb_ink(assets::Rgba{90, 220, 90, 255}));
        }
    }
    // The placeholders of the world plan: islands made when a game starts, in yellow.
    using PlacingKind = EditorSession::Placing::Kind;
    if (const auto& planned = world.planned_islands()) {
        const std::int32_t ink = ui::rgb_ink(assets::Rgba{240, 210, 70, 255});
        for (std::size_t i = 0; i < planned->plan.islands.size(); ++i) {
            const bool in_hand = m_editor->placing && m_editor->placing->kind == PlacingKind::MovePlaceholder &&
                                 m_editor->placing->index == i;
            if (in_hand || !editor::placeholder_open(world, i)) {
                continue;
            }
            const assets::ScenarioPlan::Island& e = planned->plan.islands[i];
            const auto [w, h] = editor::placeholder_size(e);
            outline(e.x, e.y, w, h, ink);
            text_at(e.x + w / 2.0, e.y + h / 2.0, ui::tr("editor.placeholder.name", {number(i + 1)}));
        }
    }
    // The island being placed: its outline under the mouse, green where it fits, red where not.
    if (m_editor->placing) {
        if (const auto tile = m_input->tile_at_mouse()) {
            const EditorSession::Placing& p = *m_editor->placing;
            const auto [x0, y0] = editor_place_origin(*tile);
            bool fits = false;
            if (p.of_ship()) {
                fits = editor::ship_fits(world, m_buildings, x0, y0, p.kind == PlacingKind::MoveShip ? p.ship : 0U) ==
                       editor::UnitRefusal::None;
            } else if (p.kind == PlacingKind::NewPlaceholder || p.kind == PlacingKind::MovePlaceholder) {
                const std::optional<std::size_t> own =
                    p.kind == PlacingKind::MovePlaceholder ? std::optional<std::size_t>(p.index) : std::nullopt;
                fits = editor::free_for_placeholder(world, x0, y0, p.width, p.height, own);
            } else {
                const std::optional<std::size_t> except =
                    p.kind == PlacingKind::Move ? std::optional<std::size_t>(p.index) : std::nullopt;
                fits = editor::free_place(world, x0, y0, p.width, p.height, except) &&
                       !editor::ship_in_way(world, x0, y0, p.width, p.height, except);
            }
            outline(x0, y0, p.width, p.height,
                    ui::rgb_ink(fits ? assets::Rgba{90, 230, 90, 255} : assets::Rgba{235, 70, 60, 255}));
        }
    }
    // The terrain tool under the mouse: the tiles it lays, or the tile it starts from.
    const EditorPanel* panel = m_hud->editor_panel();
    if (panel != nullptr && panel->page() == EditorPanel::Page::Terrain && !m_editor->placing &&
        !m_hud->covers(static_cast<std::int32_t>(m_input->mouse_x()), static_cast<std::int32_t>(m_input->mouse_y()))) {
        if (const auto tile = m_input->tile_at_mouse()) {
            using Tool = EditorTerrain::Tool;
            const EditorTerrain& t = m_editor->terrain;
            std::uint32_t w = 1;
            std::uint32_t h = 1;
            const assets::BuildingType* b = editor_terrain_piece();
            if (t.tool == Tool::Paste && !m_editor->clip.empty()) {
                w = m_editor->clip.width;
                h = m_editor->clip.height;
            } else if (t.tool == Tool::Random || t.tool == Tool::Land || t.tool == Tool::Water ||
                       t.tool == Tool::Coast ||
                       (t.tool == Tool::Brush && b != nullptr && b->size_x == 1 && b->size_y == 1)) {
                // The brush in its shape; erasing (the right button) in red.
                const std::uint32_t side = editor::kBrushSizes[t.brush % editor::kBrushSizes.size()];
                const auto shape = static_cast<editor::BrushShape>(t.shape % editor::kBrushShapes);
                const bool erasing = m_input->right_stroke();
                rim(editor::brush_tiles(tile->x, tile->y, side, world.width(), world.height(), shape),
                    ui::rgb_ink(erasing ? assets::Rgba{235, 120, 80, 255} : assets::Rgba{250, 250, 250, 255}));
                w = 0;
            } else if (t.tool == Tool::Brush && b != nullptr) {
                sim::rotated_size(*b, t.rotation, w, h);
            }
            const std::int64_t x0 = std::int64_t{tile->x} - (std::int64_t{w} - 1) / 2;
            const std::int64_t y0 = std::int64_t{tile->y} - (std::int64_t{h} - 1) / 2;
            if (t.tool != Tool::Select && w > 0) {
                // A copy that cannot go where the mouse is: its frame in red, the map unchanged.
                const bool refused = t.tool == Tool::Paste && m_editor->paste_refused;
                outline(x0, y0, w, h,
                        ui::rgb_ink(refused ? assets::Rgba{230, 60, 60, 255} : assets::Rgba{250, 250, 250, 255}));
            }
        }
    }
    // The building under the mouse on the page "Buildings": green where it can stand, red where
    // not; the tile to take away in white.
    if (panel != nullptr && panel->page() == EditorPanel::Page::Objects && !m_editor->placing &&
        !m_hud->covers(static_cast<std::int32_t>(m_input->mouse_x()), static_cast<std::int32_t>(m_input->mouse_y()))) {
        if (const auto tile = m_input->tile_at_mouse()) {
            const assets::BuildingType* b = editor_object_piece();
            const EditorObjects::Tool tool = m_editor->objects.tool;
            if (tool == EditorObjects::Tool::Ship || tool == EditorObjects::Tool::Unit) {
                // A ship, unit or trade cart: its tile, green where it can go.
                const bool fits = editor_figure_fits(tile->x, tile->y) == editor::UnitRefusal::None;
                outline(tile->x, tile->y, 1, 1,
                        ui::rgb_ink(fits ? assets::Rgba{90, 230, 90, 255} : assets::Rgba{230, 60, 60, 255}));
            } else if (tool == EditorObjects::Tool::Template) {
                // A template: each of its buildings where a click puts it, green where it can stand,
                // red where not.
                if (const auto order = editor_template_order(tile->x, tile->y)) {
                    sim::BuildPlan plan = sim::plan_build(world, m_buildings, *order);
                    (void)editor::refuse_second_city(world, *order, plan);
                    const sim::WorldIsland& isl = world.islands()[order->island];
                    for (std::size_t i = 0; i < order->items.size() && i < plan.items.size(); ++i) {
                        const sim::BuildItem& item = order->items[i];
                        std::uint32_t w = 1;
                        std::uint32_t h = 1;
                        if (const assets::BuildingType* t = m_buildings.by_id(item.building)) {
                            sim::rotated_size(*t, item.rotation, w, h);
                        }
                        outline(std::int64_t{isl.x} + item.x, std::int64_t{isl.y} + item.y, w, h,
                                ui::rgb_ink(plan.items[i].ok() ? assets::Rgba{90, 230, 90, 255}
                                                               : assets::Rgba{230, 60, 60, 255}));
                    }
                } else {
                    outline(tile->x, tile->y, 1, 1, ui::rgb_ink(assets::Rgba{230, 60, 60, 255}));
                }
            } else if (tool == EditorObjects::Tool::Resource) {
                // A vein, treasure or deer: its tile, green where it can go.
                bool fits = false;
                if (world.contains(static_cast<std::uint32_t>(tile->x), static_cast<std::uint32_t>(tile->y))) {
                    const sim::World::Cell& c =
                        world.cell(static_cast<std::uint32_t>(tile->x), static_cast<std::uint32_t>(tile->y));
                    fits =
                        c.island != sim::World::kSea &&
                        editor::resource_fits(
                            world, m_buildings, c.island,
                            {static_cast<std::int32_t>(c.local_x), static_cast<std::int32_t>(c.local_y)},
                            static_cast<editor::Resource>(std::min(
                                m_editor->objects.resource, editor::kResources - 1))) == editor::ResourceRefusal::None;
                }
                outline(tile->x, tile->y, 1, 1,
                        ui::rgb_ink(fits ? assets::Rgba{90, 230, 90, 255} : assets::Rgba{230, 60, 60, 255}));
            } else if (tool == EditorObjects::Tool::Territory) {
                // The brush in its shape: white where it gives, orange where it takes back (the
                // right button paints the other way than the left), red where the owner has no city
                // on the island.
                const std::uint32_t side =
                    editor::kBrushSizes[std::min(m_editor->objects.brush, editor::kBrushSizes.size() - 1)];
                const auto shape = static_cast<editor::BrushShape>(m_editor->terrain.shape % editor::kBrushShapes);
                const bool taking = m_input->right_stroke() != m_editor->objects.take_land;
                const bool city = editor_claim_city(tile->x, tile->y).has_value();
                rim(editor::brush_tiles(tile->x, tile->y, side, world.width(), world.height(), shape),
                    ui::rgb_ink(!city    ? assets::Rgba{230, 60, 60, 255}
                                : taking ? assets::Rgba{235, 120, 80, 255}
                                         : assets::Rgba{250, 250, 250, 255}));
            } else if (tool == EditorObjects::Tool::Remove || b == nullptr) {
                outline(tile->x, tile->y, 1, 1, ui::rgb_ink(assets::Rgba{250, 250, 250, 255}));
            } else if (editor_special_piece()) {
                // A special object: its footprint about the mouse, green where it can stand.
                std::uint32_t w = 1;
                std::uint32_t h = 1;
                sim::rotated_size(*b, m_editor->objects.rotation, w, h);
                const bool fits = editor_special_fits(tile->x, tile->y) == editor::SpecialRefusal::None;
                outline(std::int64_t{tile->x} - (std::int64_t{w} - 1) / 2,
                        std::int64_t{tile->y} - (std::int64_t{h} - 1) / 2, w, h,
                        ui::rgb_ink(fits ? assets::Rgba{90, 230, 90, 255} : assets::Rgba{230, 60, 60, 255}));
            } else {
                std::uint32_t w = 1;
                std::uint32_t h = 1;
                sim::rotated_size(*b, m_editor->objects.rotation, w, h);
                std::int64_t x0 = std::int64_t{tile->x} - (std::int64_t{w} - 1) / 2;
                std::int64_t y0 = std::int64_t{tile->y} - (std::int64_t{h} - 1) / 2;
                bool fits = false;
                if (const auto& [at, order, plan] = editor_object_hover(tile->x, tile->y); order) {
                    // Where a click would put it: a Kontor finds its coast near the mouse.
                    fits = plan.placed > 0;
                    const sim::PlannedBuild& p = plan.items.front();
                    if (fits && p.type != nullptr) {
                        const sim::WorldIsland& isl = world.islands()[order->island];
                        sim::rotated_size(*p.type, p.rotation, w, h);
                        x0 = std::int64_t{isl.x} + p.x;
                        y0 = std::int64_t{isl.y} + p.y;
                    }
                }
                outline(x0, y0, w, h,
                        ui::rgb_ink(fits ? assets::Rgba{90, 230, 90, 255} : assets::Rgba{230, 60, 60, 255}));
            }
        }
    }
    // The terrain selected, in light blue, while the terrain page is open.
    if (panel != nullptr && panel->page() == EditorPanel::Page::Terrain && m_editor->selection &&
        m_editor->selection->island < world.islands().size()) {
        const auto& sel = *m_editor->selection;
        const sim::WorldIsland& isl = world.islands()[sel.island];
        outline(std::int64_t{isl.x} + sel.x0, std::int64_t{isl.y} + sel.y0, sel.x1 - sel.x0 + 1.0,
                sel.y1 - sel.y0 + 1.0, ui::rgb_ink(assets::Rgba{120, 200, 255, 255}));
    }
    // The riches of the islands on the page "Objects": veins, treasures and deer by name, which the
    // map shows nowhere else.
    if (panel != nullptr && panel->page() == EditorPanel::Page::Objects) {
        for (const sim::WorldIsland& island : world.islands()) {
            for (const assets::IslandHeader::Deposit& d : island.header.deposits) {
                const char* key = d.ware == assets::ware::kGold       ? "editor.objects.mark.gold"
                                  : d.ware == assets::ware::kTreasure ? "editor.objects.mark.treasure"
                                  : d.kind == 0                       ? "editor.objects.mark.ore_big"
                                                                      : "editor.objects.mark.ore_small";
                // A vein lies at its mountain's origin: the mark goes a tile into the mountain.
                const double inside = d.ware == assets::ware::kTreasure ? 0.5 : 1.5;
                text_at(island.x + d.x + inside, island.y + d.y + inside, ui::tr(key));
            }
            for (const sim::DeerSpot& spot : island.deer_spots) {
                if (spot.used) {
                    text_at(island.x + spot.x + 0.5, island.y + spot.y + 0.5, ui::tr("editor.objects.mark.deer"));
                }
            }
        }
    }
    // The mark of what the panel shows: a cross on the tile, or over the ship, unit or building.
    const EditorPick& pick = m_editor->pick;
    const bool shown = m_hud->editor_panel() != nullptr && shows_pick(m_hud->editor_panel()->page());
    if (shown) {
        using Kind = EditorPick::Kind;
        const std::string mark = "\xD7";
        switch (pick.kind) {
            case Kind::None:
                break;
            case Kind::Sea:
            case Kind::Island:
            case Kind::Placeholder:
                text_at(pick.x + 0.5, pick.y + 0.5, mark);
                break;
            case Kind::Building:
                if (pick.island < world.islands().size()) {
                    const sim::WorldIsland& island = world.islands()[pick.island];
                    text_at(island.x + pick.x + 0.5, island.y + pick.y + 0.5, mark);
                }
                break;
            case Kind::Ship:
                if (const sim::Ship* ship = world.ship(pick.id)) {
                    text_at(ship->pos_x / 4096.0, ship->pos_y / 4096.0, mark);
                }
                break;
            case Kind::Soldier:
                if (const sim::Soldier* soldier = world.soldier(pick.id)) {
                    text_at(soldier->pos_x / 4096.0, soldier->pos_y / 4096.0, mark);
                    // Where its patrol goes to and back.
                    if (soldier->patrol.active) {
                        for (const sim::Target& p : soldier->patrol.points) {
                            if (p.kind == sim::Target::Kind::Spot) {
                                text_at(p.x / 2.0 + 0.25, p.y / 2.0 + 0.25, ui::tr("editor.objects.mark.patrol"));
                            }
                        }
                    }
                }
                break;
        }
    }
    if (!items.empty()) {
        m_hud->draw_over_map(items);
    }
}

void MapViewer::editor_look_at_disk() {
    using Page = EditorPanel::Page;
    const EditorPanel* panel = m_hud->editor_panel();
    const std::optional<Page> page = panel != nullptr ? std::optional(panel->page()) : std::nullopt;
    const std::uint64_t now = annokit::platform::real_ticks_ms();
    constexpr std::uint64_t kAgainMs = 1000;
    if (page == m_editor_disk.page && now - m_editor_disk.at_ms < kAgainMs) {
        return;
    }
    m_editor_disk.page = page;
    m_editor_disk.at_ms = now;
    if (page == Page::SaveAs) {
        m_editor_disk.own_names.clear();
        for (const std::filesystem::path& p : files_in(data_folder() / kOwnScenariosFolder, {kScenarioEnding})) {
            m_editor_disk.own_names.push_back(shown_name(p));
        }
    }
    m_editor_disk.package_maps.clear();
    if (page == Page::PackageSave) {
        for (const assets::ModPackage& p : m_packages) {
            if (p.archive.empty()) {
                for (const std::filesystem::path& map : files_in(p.folder / "maps", {kScenarioEnding})) {
                    m_editor_disk.package_maps.push_back(p.id + ":" + annokit::core::path_to_utf8(map.stem()));
                }
            }
        }
    }
    if (page == Page::Script) {
        std::error_code ec;
        m_editor_disk.script_there =
            !m_editor->script_file.empty() && std::filesystem::is_regular_file(m_editor->script_file, ec);
    }
}

void MapViewer::apply_editor() {
    if (!m_editor || !m_hud) {
        return;
    }
    for (const EditorRequest& r : m_hud->take_editor_requests()) {
        editor_request(r);
        if (!m_editor) {
            return;  // left the editor: the rest went with it
        }
    }
    // The page of the selection left (Escape, Back, another page): nothing is picked any more.
    if (m_hud->editor_panel() != nullptr && !shows_pick(m_hud->editor_panel()->page())) {
        m_editor->pick = EditorPick{};
    }
    // The unit whose patrol the next click sets no longer selected: no click sets it.
    if (m_editor->patrol_for &&
        (m_editor->pick.kind != EditorPick::Kind::Soldier || m_editor->pick.id != *m_editor->patrol_for)) {
        m_editor->patrol_for.reset();
    }
    // The ship in hand no longer selected, or gone by undo.
    if (m_editor->placing && m_editor->placing->of_ship() &&
        (m_editor->pick.kind != EditorPick::Kind::Ship || m_editor->pick.id != m_editor->placing->ship ||
         m_editor->document.world().ship(m_editor->placing->ship) == nullptr)) {
        m_editor->placing.reset();
    }
    // The page an island is placed from left: it goes back.
    if (m_editor->placing &&
        (m_hud->editor_panel() == nullptr || m_hud->editor_panel()->page() != m_editor->placing->page)) {
        m_editor->placing.reset();
    }
    editor_keep_recovery();
    editor_look_at_disk();
    m_editor_hover.reset();
    m_hud->set_editor_model(editor_model());
    m_hud->set_editor_chrome(editor_chrome());
}

void MapViewer::editor_sound_request(const EditorRequest& request) {
    using Kind = EditorRequest::Kind;
    if (request.kind == Kind::SoundTest) {
        if (m_sound) {
            m_sound->test_effects();
        }
        return;
    }
    // The same settings as the game's page "Music and effects" changes (OptionsEvent::Audio).
    audio::AudioSettings& a = m_app_settings.audio;
    const bool music = request.index == 0;
    if (request.kind == Kind::SoundSwitch) {
        (music ? a.music : a.effects) = request.amount != 0;
    } else {
        const std::uint32_t at = std::min(request.amount, EditorModel::kVolumeRange);
        const std::int32_t volume =
            audio::kMinVolume +
            static_cast<std::int32_t>(at * static_cast<std::uint32_t>(-audio::kMinVolume) / EditorModel::kVolumeRange);
        (music ? a.music_volume : a.effect_volume) = volume;
    }
    if (m_sound) {
        m_sound->set_settings(a);
    }
    if (!request.held) {
        save_settings();  // a slider still held is heard now, saved when it is let go
    }
}

EditorChromeModel MapViewer::editor_chrome() const {
    EditorChromeModel c;
    if (m_input) {
        const auto first = static_cast<int>(ui::KeyAction::EditorToolSelect);
        for (std::size_t t = 0; t < kEditorTools; ++t) {
            c.tool_keys[t] = m_input->editor_keys(static_cast<ui::KeyAction>(first + static_cast<int>(t)));
        }
        const auto key = [&](EditorCommand command, ui::KeyAction action) {
            c.command_keys[static_cast<std::size_t>(command)] = m_input->editor_keys(action);
        };
        key(EditorCommand::New, ui::KeyAction::EditorNew);
        key(EditorCommand::Open, ui::KeyAction::EditorOpen);
        key(EditorCommand::Save, ui::KeyAction::EditorSave);
        key(EditorCommand::SaveAs, ui::KeyAction::EditorSaveAs);
        key(EditorCommand::Undo, ui::KeyAction::EditorUndo);
        key(EditorCommand::Redo, ui::KeyAction::EditorRedo);
        key(EditorCommand::TestPlay, ui::KeyAction::EditorTestPlay);
        key(EditorCommand::Find, ui::KeyAction::EditorFind);
        c.command_keys[static_cast<std::size_t>(EditorCommand::Keys)] = "F1";
        // Where the mouse is: the world tile, and the island's number and its own tile there.
        const auto mx = static_cast<std::int32_t>(m_input->mouse_x());
        const auto my = static_cast<std::int32_t>(m_input->mouse_y());
        const auto tile = m_hud && m_hud->covers(mx, my) ? std::nullopt : m_input->tile_at_mouse();
        if (tile && tile->x < m_state->world.width() && tile->y < m_state->world.height()) {
            const sim::World& world = m_state->world;
            const sim::World::Cell& cell = world.cell(tile->x, tile->y);
            c.place = cell.island == sim::World::kSea
                          ? ui::tr("editor.status.sea", {std::to_string(tile->x), std::to_string(tile->y)})
                          : ui::tr("editor.status.island",
                                   {std::to_string(tile->x), std::to_string(tile->y), std::to_string(cell.island + 1)});
        }
        if (tile) {
            c.hover = editor_hover_refusal(tile->x, tile->y);
        }
    }
    return c;
}

namespace {

static_assert(kTerrainBrushes == editor::kBrushSizes, "the panel's brushes are the editor's");

/// The note of why a terrain tool changed nothing.
std::string terrain_refusal(editor::TerrainStroke::Refusal refusal) {
    using Refusal = editor::TerrainStroke::Refusal;
    switch (refusal) {
        case Refusal::Free:
            return ui::tr("editor.terrain.unchanged");
        case Refusal::NoIsland:
            return ui::tr("editor.terrain.refused.no_island");
        case Refusal::NotTerrain:
            return ui::tr("editor.terrain.refused.building");
        case Refusal::City:
            return ui::tr("editor.terrain.refused.city");
        case Refusal::Unit:
            return ui::tr("editor.terrain.refused.unit");
        case Refusal::RunningGame:
            return ui::tr("editor.islands.in_use.game");
        case Refusal::Edge:
            return ui::tr("editor.terrain.refused.edge");
        case Refusal::Level:
            return ui::tr("editor.terrain.refused.level");
        case Refusal::Shape:
            return ui::tr("editor.terrain.refused.shape");
    }
    return {};
}

/// A number for a tile of a stroke: the random fill's pieces.
std::uint64_t tile_seed(std::uint64_t stroke, std::int64_t x, std::int64_t y) noexcept {
    return stroke * 0x9E3779B97F4A7C15ULL ^ static_cast<std::uint64_t>(x) << 32 ^ static_cast<std::uint64_t>(y);
}

}  // namespace

const assets::BuildingType* MapViewer::editor_terrain_piece() const {
    if (!m_editor) {
        return nullptr;
    }
    const auto pieces = editor::terrain_pieces(m_buildings, static_cast<editor::TerrainGroup>(m_editor->terrain.group));
    if (pieces.empty()) {
        return nullptr;
    }
    return pieces[std::min(m_editor->terrain.piece, pieces.size() - 1)];
}

void MapViewer::editor_terrain_request(const EditorRequest& request) {
    EditorTerrain t = request.terrain;
    t.group = static_cast<std::uint8_t>(t.group % editor::kTerrainGroups);
    t.rotation &= 3U;
    t.brush = static_cast<std::uint8_t>(t.brush % editor::kBrushSizes.size());
    t.shape = static_cast<std::uint8_t>(t.shape % editor::kBrushShapes);
    const auto pieces = editor::terrain_pieces(m_buildings, static_cast<editor::TerrainGroup>(t.group));
    t.piece = pieces.empty() ? 0 : std::min(t.piece, pieces.size() - 1);
    if (!pieces.empty() && pieces[t.piece]->rotate == 0) {
        t.rotation = 0;
    }
    m_editor->terrain = t;
    m_editor->notice.clear();  // the note of the tool chosen shows again
}

void MapViewer::editor_pipette(std::uint32_t x, std::uint32_t y) {
    // A building: the page "Objects" takes it in hand, turned and for its owner, as it stands.
    if (const auto picked = editor_object_at(x, y); picked && m_hud) {
        m_hud->editor_tool(EditorTool::Build, &*picked);
        editor_notice(ui::tr("editor.objects.picked"), false, "building picked");
        return;
    }
    const auto piece = editor::terrain_at(m_state->world, m_buildings, x, y);
    const assets::BuildingType* b = piece ? m_buildings.by_id(piece->id) : nullptr;
    const auto group = b != nullptr ? editor::terrain_group(m_buildings, *b) : std::nullopt;
    if (!group) {
        editor_notice(ui::tr("editor.terrain.pipette_none"), true, "no terrain there");
        return;
    }
    const auto pieces = editor::terrain_pieces(m_buildings, *group);
    const auto it = std::find(pieces.begin(), pieces.end(), b);
    EditorTerrain& t = m_editor->terrain;
    t.group = static_cast<std::uint8_t>(*group);
    t.piece = static_cast<std::size_t>(it - pieces.begin());
    t.rotation = b->rotate > 0 ? piece->rotation : 0;
    t.tool = EditorTerrain::Tool::Brush;
    editor_notice(ui::tr("editor.terrain.picked", {number(b->id)}), false, "terrain picked");
}

void MapViewer::editor_paint(editor::TerrainStroke& stroke, std::int64_t x, std::int64_t y, bool going_on) {
    EditorTerrain t = m_editor->terrain;
    if (m_editor->stroke_erases && &stroke == m_editor->stroke.get()) {
        // The right button: water where the tool lays land or pieces, land where it lays water.
        t.tool = t.tool == EditorTerrain::Tool::Water ? EditorTerrain::Tool::Land : EditorTerrain::Tool::Water;
    }
    const std::uint32_t side = editor::kBrushSizes[t.brush % editor::kBrushSizes.size()];
    const auto shape = static_cast<editor::BrushShape>(t.shape % editor::kBrushShapes);
    const sim::World& world = m_state->world;
    if (t.tool == EditorTerrain::Tool::Coast) {
        // The coast under the brush laid anew, island by island.
        std::vector<std::pair<std::uint16_t, std::vector<std::pair<std::uint32_t, std::uint32_t>>>> by_island;
        for (const auto& [tx, ty] : editor::brush_tiles(x, y, side, world.width(), world.height(), shape)) {
            const sim::World::Cell& c = world.cell(tx, ty);
            if (c.island == sim::World::kSea) {
                continue;
            }
            auto it =
                std::find_if(by_island.begin(), by_island.end(), [&](const auto& e) { return e.first == c.island; });
            if (it == by_island.end()) {
                by_island.emplace_back(c.island, std::vector<std::pair<std::uint32_t, std::uint32_t>>{});
                it = by_island.end() - 1;
            }
            it->second.emplace_back(c.local_x, c.local_y);
        }
        if (by_island.empty()) {
            stroke.note(editor::TerrainStroke::Refusal::NoIsland);
        }
        for (const auto& [island, tiles] : by_island) {
            (void)stroke.tidy_coast(island, tiles, tile_seed(m_editor->strokes, x, y));
        }
        return;
    }
    if (t.tool == EditorTerrain::Tool::Land || t.tool == EditorTerrain::Tool::Water) {
        auto brush = editor::brush_tiles(x, y, side, world.width(), world.height(), shape);
        if (t.tool == EditorTerrain::Tool::Land && t.open_edge) {
            // Land that runs on beyond the map: a brush one tile short of the map's edge takes the
            // edge too, so that no strip of beach and water one tile wide is left there.
            const std::uint32_t W = world.width();
            const std::uint32_t H = world.height();
            std::vector<std::pair<std::uint32_t, std::uint32_t>> more;
            for (const auto& [tx, ty] : brush) {
                const std::uint32_t ex = tx == 1 ? 0 : (W > 2 && tx == W - 2 ? W - 1 : tx);
                const std::uint32_t ey = ty == 1 ? 0 : (H > 2 && ty == H - 2 ? H - 1 : ty);
                for (const auto& p : {std::pair{ex, ty}, std::pair{tx, ey}, std::pair{ex, ey}}) {
                    if (p != std::pair{tx, ty}) {
                        more.push_back(p);
                    }
                }
            }
            brush.insert(brush.end(), more.begin(), more.end());
            std::sort(brush.begin(), brush.end());
            brush.erase(std::unique(brush.begin(), brush.end()), brush.end());
        }
        if (brush.empty()) {
            return;
        }
        // The stroke drawn (not the preview's): land may first need room, which ends it and starts
        // another.
        const bool live = &stroke == m_editor->stroke.get();
        if (t.tool == EditorTerrain::Tool::Land && live) {
            const std::int64_t half = (std::int64_t{side} - 1) / 2;
            editor_make_room(x - half, y - half, x - half + side - 1, y - half + side - 1);
            if (!m_editor->stroke) {
                return;
            }
        }
        editor::TerrainStroke& into = live ? *m_editor->stroke : stroke;
        // Land close to another island's land: the two were not joined (one has cities or
        // buildings), so the brush stops short of it and open sea stays between them.
        constexpr std::int64_t kApart = 4;               // dark sea between the two surfs
        std::vector<bool> free(world.islands().size());  // asked for at every tile about the brush
        for (std::size_t i = 0; i < free.size(); ++i) {
            free[i] = world.island_use(i) == sim::World::IslandUse::None;
        }
        const auto by_other = [&](std::uint32_t tx, std::uint32_t ty, std::uint16_t own) {
            const std::int64_t W = world.width();
            const std::int64_t H = world.height();
            for (std::int64_t ny = std::max<std::int64_t>(0, std::int64_t{ty} - kApart);
                 ny <= std::min<std::int64_t>(H - 1, std::int64_t{ty} + kApart); ++ny) {
                for (std::int64_t nx = std::max<std::int64_t>(0, std::int64_t{tx} - kApart);
                     nx <= std::min<std::int64_t>(W - 1, std::int64_t{tx} + kApart); ++nx) {
                    const sim::World::Cell& at =
                        world.cell(static_cast<std::uint32_t>(nx), static_cast<std::uint32_t>(ny));
                    if (at.island == sim::World::kSea || at.island == own || (free[at.island] && free[own])) {
                        continue;  // two islands without cities are joined instead
                    }
                    const sim::MapCell& top = world.islands()[at.island].map.top(at.local_x, at.local_y);
                    const assets::BuildingType* b = top.empty() ? nullptr : m_buildings.by_sprite(top.sprite);
                    if (b != nullptr && editor::terrain_level(*b) > 0) {
                        return true;
                    }
                }
            }
            return false;
        };
        // The brush's tiles by island; the coast about them is laid anew.
        std::vector<std::pair<std::uint16_t, std::vector<std::pair<std::uint32_t, std::uint32_t>>>> by_island;
        bool kept_apart = false;
        for (const auto& [tx, ty] : brush) {
            const sim::World::Cell& c = world.cell(tx, ty);
            if (c.island == sim::World::kSea) {
                continue;
            }
            if (t.tool == EditorTerrain::Tool::Land && by_other(tx, ty, c.island)) {
                kept_apart = true;
                continue;
            }
            auto it =
                std::find_if(by_island.begin(), by_island.end(), [&](const auto& e) { return e.first == c.island; });
            if (it == by_island.end()) {
                by_island.emplace_back(c.island, std::vector<std::pair<std::uint32_t, std::uint32_t>>{});
                it = by_island.end() - 1;
            }
            it->second.emplace_back(c.local_x, c.local_y);
        }
        if (by_island.empty() && !kept_apart) {
            into.note(editor::TerrainStroke::Refusal::NoIsland);
        }
        into.set_open_edge(t.tool == EditorTerrain::Tool::Land && t.open_edge);
        for (const auto& [island, tiles] : by_island) {
            (void)into.shape(island, tiles, t.tool == EditorTerrain::Tool::Land, tile_seed(m_editor->strokes, x, y));
        }
        return;
    }
    if (t.tool == EditorTerrain::Tool::Random) {
        for (const auto& [tx, ty] : editor::brush_tiles(x, y, side, world.width(), world.height(), shape)) {
            const sim::World::Cell& c = world.cell(tx, ty);
            const std::uint8_t climate = c.island != sim::World::kSea ? world.islands()[c.island].header.climate : 0;
            const auto piece = editor::random_piece(m_buildings, static_cast<editor::TerrainGroup>(t.group), climate,
                                                    tile_seed(m_editor->strokes, tx, ty));
            if (const assets::BuildingType* b = piece ? m_buildings.by_id(piece->id) : nullptr) {
                (void)stroke.stamp_world(tx, ty, *b, piece->rotation);
            }
        }
        return;
    }
    const assets::BuildingType* b = editor_terrain_piece();
    if (b == nullptr) {
        return;
    }
    if (b->size_x == 1 && b->size_y == 1) {
        for (const auto& [tx, ty] : editor::brush_tiles(x, y, side, world.width(), world.height(), shape)) {
            (void)stroke.stamp_world(tx, ty, *b, t.rotation);
        }
        return;
    }
    // A piece of several tiles about the mouse; dragged, the next one where it no longer covers the last.
    std::uint32_t fw = 0;
    std::uint32_t fh = 0;
    sim::rotated_size(*b, t.rotation, fw, fh);
    const std::int64_t ox = x - (std::int64_t{fw} - 1) / 2;
    const std::int64_t oy = y - (std::int64_t{fh} - 1) / 2;
    if (going_on && m_editor->stroke_large && std::abs(ox - m_editor->stroke_large->first) < fw &&
        std::abs(oy - m_editor->stroke_large->second) < fh) {
        return;
    }
    if (stroke.stamp_world(ox, oy, *b, t.rotation) && &stroke == m_editor->stroke.get()) {
        m_editor->stroke_large = {ox, oy};
    }
}

void MapViewer::editor_make_room(std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1) {
    const sim::World& world = m_state->world;
    const auto W = static_cast<std::int64_t>(world.width());
    const auto H = static_cast<std::int64_t>(world.height());
    constexpr std::int64_t kRoom = 2;   // a tile of surf and one of water beyond the land
    constexpr std::int64_t kMore = 12;  // grown further, so that a stroke does not grow it at every tile
    constexpr std::int64_t kNear = 6;   // land painted this close to an island's land grows it
    const std::int64_t nx0 = std::max<std::int64_t>(0, x0 - kRoom);
    const std::int64_t ny0 = std::max<std::int64_t>(0, y0 - kRoom);
    const std::int64_t nx1 = std::min<std::int64_t>(W - 1, x1 + kRoom);
    const std::int64_t ny1 = std::min<std::int64_t>(H - 1, y1 + kRoom);
    if (nx0 > nx1 || ny0 > ny1) {
        return;
    }
    const std::int64_t cx = std::clamp<std::int64_t>((x0 + x1) / 2, 0, W - 1);
    const std::int64_t cy = std::clamp<std::int64_t>((y0 + y1) / 2, 0, H - 1);
    std::optional<std::size_t> island;
    if (const sim::World::Cell& c = world.cell(static_cast<std::uint32_t>(cx), static_cast<std::uint32_t>(cy));
        c.island != sim::World::kSea) {
        island = c.island;
    } else {
        // The island whose land is nearest, within kNear tiles of the brush (not of its rectangle,
        // whose sea may reach far out).
        std::int64_t best = kNear + 1;
        for (std::int64_t y = std::max<std::int64_t>(0, cy - kNear); y <= std::min(H - 1, cy + kNear); ++y) {
            for (std::int64_t x = std::max<std::int64_t>(0, cx - kNear); x <= std::min(W - 1, cx + kNear); ++x) {
                const sim::World::Cell& at = world.cell(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
                if (at.island == sim::World::kSea) {
                    continue;
                }
                const sim::MapCell& top = world.islands()[at.island].map.top(at.local_x, at.local_y);
                const assets::BuildingType* b = top.empty() ? nullptr : m_buildings.by_sprite(top.sprite);
                if (b == nullptr || editor::terrain_level(*b) == 0) {
                    continue;  // water
                }
                const std::int64_t d = std::max(std::abs(x - cx), std::abs(y - cy));
                if (d < best) {
                    best = d;
                    island = at.island;
                }
            }
        }
    }
    const auto restart = [&](std::unique_ptr<editor::Operation> room) {
        // The stroke so far and the room are done already; the stroke's end keeps them as one step.
        if (std::unique_ptr<editor::Operation> drawn = m_editor->stroke->finish("terrain")) {
            editor::add_done_step(m_editor->stroke_steps, std::move(drawn));
        }
        room->apply(m_state->world);
        editor::add_done_step(m_editor->stroke_steps, std::move(room));
        editor_islands_changed();
        m_editor->stroke = std::make_unique<editor::TerrainStroke>(m_state->world, m_buildings);
    };
    // Set when land of another island lies close to the brush but one of the two has cities or
    // buildings: such islands keep their shape, so they are not joined, and the notice says so.
    std::optional<std::size_t> unjoined;
    if (island) {
        // Land of another island close to the brush: both become one island first, so that the
        // coast between them is laid as one.
        constexpr std::int64_t kJoin = 3;
        const bool free = world.island_use(*island) == sim::World::IslandUse::None;
        std::optional<std::size_t> other;
        for (std::int64_t y = std::max<std::int64_t>(0, y0 - kJoin); y <= std::min(H - 1, y1 + kJoin) && !other; ++y) {
            for (std::int64_t x = std::max<std::int64_t>(0, x0 - kJoin); x <= std::min(W - 1, x1 + kJoin); ++x) {
                const sim::World::Cell& at = world.cell(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
                if (at.island == sim::World::kSea || at.island == *island) {
                    continue;
                }
                const sim::MapCell& top = world.islands()[at.island].map.top(at.local_x, at.local_y);
                const assets::BuildingType* b = top.empty() ? nullptr : m_buildings.by_sprite(top.sprite);
                if (b == nullptr || editor::terrain_level(*b) == 0) {
                    continue;
                }
                if (free && world.island_use(at.island) == sim::World::IslandUse::None) {
                    other = at.island;
                    break;
                }
                if (!unjoined) {
                    unjoined = at.island;
                }
            }
        }
        if (other) {
            auto op = editor::merge_islands(m_editor->document.world(), *island, *other, m_buildings);
            if (op) {
                const std::size_t kept = *island > *other ? *island - 1 : *island;
                restart(std::move(op).value());
                editor_make_room(x0, y0, x1, y1);  // the joined island may still need room
                if (!m_editor->stroke) {
                    return;
                }
                editor_notice(ui::tr("editor.terrain.joined", {number(kept + 1)}), false, "islands joined");
                return;
            }
            std::fprintf(stderr, "editor: islands not joined: %s\n", op.error().message.c_str());
        }
    }
    if (island) {
        const sim::WorldIsland& isl = world.islands()[*island];
        const std::int64_t ix0 = isl.x;
        const std::int64_t iy0 = isl.y;
        const std::int64_t ix1 = ix0 + isl.map.width() - 1;
        const std::int64_t iy1 = iy0 + isl.map.height() - 1;
        const auto refuse_join = [&] {
            if (unjoined) {
                const std::size_t built =
                    world.island_use(*island) != sim::World::IslandUse::None ? *island : *unjoined;
                std::string text = ui::tr("editor.terrain.refused.join", {number(built + 1)});
                if (m_editor->notice != text) {  // a stroke asks again at every step
                    editor_notice(std::move(text), true, "islands not joined");
                }
            }
        };
        if (nx0 >= ix0 && ny0 >= iy0 && nx1 <= ix1 && ny1 <= iy1) {
            refuse_join();
            return;  // room enough
        }
        if (world.island_use(*island) != sim::World::IslandUse::None) {
            refuse_join();
            return;  // an island with cities keeps its size; the brush stops at its edge
        }
        const auto grow = [&](std::int64_t more) {
            const auto side = [](std::int64_t need, std::int64_t room) {
                return static_cast<std::uint32_t>(std::clamp<std::int64_t>(need, 0, room));
            };
            const std::uint32_t left = nx0 < ix0 ? side(ix0 - nx0 + more, ix0) : 0;
            const std::uint32_t top = ny0 < iy0 ? side(iy0 - ny0 + more, iy0) : 0;
            const std::uint32_t right = nx1 > ix1 ? side(nx1 - ix1 + more, W - 1 - ix1) : 0;
            const std::uint32_t bottom = ny1 > iy1 ? side(ny1 - iy1 + more, H - 1 - iy1) : 0;
            return editor::grow_island(m_editor->document.world(), *island, left, top, right, bottom, m_buildings);
        };
        auto op = grow(kMore);
        if (!op) {
            op = grow(0);
        }
        if (!op) {
            editor_notice(ui::tr("editor.terrain.no_growth"), true, op.error().message);
            return;
        }
        restart(std::move(op).value());
        if (unjoined) {
            refuse_join();
        } else {
            editor_notice(ui::tr("editor.terrain.grown", {number(*island + 1)}), false, "island grown");
        }
        return;
    }
    // Open sea: a new island about the brush, as large as the smallest the editor makes.
    constexpr std::int64_t kSide = sim::shapes::kMinSide;
    std::int64_t sx0 = nx0 - kMore;
    std::int64_t sy0 = ny0 - kMore;
    std::int64_t sx1 = std::max(nx1 + kMore, sx0 + kSide - 1);
    std::int64_t sy1 = std::max(ny1 + kMore, sy0 + kSide - 1);
    sx0 = std::max<std::int64_t>(0, sx0);
    sy0 = std::max<std::int64_t>(0, sy0);
    sx1 = std::min<std::int64_t>(W - 1, sx1);
    sy1 = std::min<std::int64_t>(H - 1, sy1);
    const std::uint8_t climate = 0;
    auto op = editor::add_sea_island(m_editor->document.world(), static_cast<std::uint32_t>(sx0),
                                     static_cast<std::uint32_t>(sy0), static_cast<std::uint32_t>(sx1 - sx0 + 1),
                                     static_cast<std::uint32_t>(sy1 - sy0 + 1), climate, m_buildings);
    if (!op) {
        editor_notice(ui::tr("editor.terrain.no_growth"), true, op.error().message);
        return;
    }
    restart(std::move(op).value());
    editor_notice(ui::tr("editor.terrain.new_island", {number(m_state->world.islands().size())}), false, "island made");
}

void MapViewer::editor_end_stroke() {
    if (!m_editor || !m_editor->stroke) {
        return;
    }
    const editor::TerrainStroke::Refusal refused = m_editor->stroke->first_refusal();
    std::unique_ptr<editor::Operation> op =
        m_editor->stroke->finish(m_editor->terrain.tool == EditorTerrain::Tool::Coast ? "terrain_coast" : "terrain");
    m_editor->stroke.reset();
    m_editor->stroke_at.reset();
    m_editor->stroke_large.reset();
    m_editor->stroke_erases = false;
    if (!m_editor->stroke_steps.empty()) {
        if (op) {
            editor::add_done_step(m_editor->stroke_steps, std::move(op));
        }
        m_editor->document.record(std::make_unique<editor::Steps>(std::move(m_editor->stroke_steps), "terrain"));
        m_editor->stroke_steps.clear();
    } else if (op) {
        m_editor->document.perform(std::move(op));
        m_editor->notice.clear();
    } else if (refused != editor::TerrainStroke::Refusal::Free) {
        editor_notice(terrain_refusal(refused), true, "terrain refused");
    }
}

bool MapViewer::editor_select(std::int64_t x, std::int64_t y) {
    const sim::World& world = m_state->world;
    if (!m_editor->select_from) {
        return false;
    }
    const auto [fx, fy] = *m_editor->select_from;
    const auto inside = [&](std::int64_t tx, std::int64_t ty) {
        return tx >= 0 && ty >= 0 && tx < world.width() && ty < world.height();
    };
    if (!inside(fx, fy) || !inside(x, y)) {
        m_editor->selection.reset();
        return false;
    }
    const sim::World::Cell& a = world.cell(static_cast<std::uint32_t>(fx), static_cast<std::uint32_t>(fy));
    const sim::World::Cell& b = world.cell(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
    if (a.island == sim::World::kSea || a.island != b.island) {
        m_editor->selection.reset();
        return false;
    }
    m_editor->selection = EditorSession::TerrainSelection{
        a.island, std::min<std::uint32_t>(a.local_x, b.local_x), std::min<std::uint32_t>(a.local_y, b.local_y),
        std::max<std::uint32_t>(a.local_x, b.local_x), std::max<std::uint32_t>(a.local_y, b.local_y)};
    return true;
}

void MapViewer::editor_paste(std::int64_t x, std::int64_t y) {
    const editor::TerrainClip& clip = m_editor->clip;
    if (clip.empty()) {
        editor_notice(ui::tr("editor.terrain.refused.no_copy"), true, "nothing copied");
        return;
    }
    const sim::World& world = m_state->world;
    if (x < 0 || y < 0 || x >= world.width() || y >= world.height()) {
        return;
    }
    const sim::World::Cell& c = world.cell(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
    if (c.island == sim::World::kSea) {
        editor_notice(ui::tr("editor.terrain.refused.no_island"), true, "paste on the open sea");
        return;
    }
    // The copy's middle under the mouse, on the island there.
    const std::int64_t lx = std::int64_t{c.local_x} - (std::int64_t{clip.width} - 1) / 2;
    const std::int64_t ly = std::int64_t{c.local_y} - (std::int64_t{clip.height} - 1) / 2;
    ++m_editor->strokes;
    editor::TerrainStroke stroke(m_state->world, m_buildings);
    const bool laid =
        stroke.paste(c.island, lx, ly, clip, tile_seed(m_editor->strokes, x, y), m_editor->terrain.paste_water);
    const editor::TerrainStroke::Refusal refused = stroke.first_refusal();
    if (!laid) {
        stroke.cancel();
        editor_notice(terrain_refusal(refused), true, "paste refused");
        return;
    }
    if (std::unique_ptr<editor::Operation> op = stroke.finish("terrain_paste")) {
        m_editor->document.perform(std::move(op));
        m_editor->notice.clear();
    }
}

bool MapViewer::editor_stroke(std::optional<render::TilePos> tile, Stroke phase, bool erase) {
    if (!m_editor || m_editor->preview_plan) {
        return false;
    }
    const EditorPanel* panel = m_hud ? m_hud->editor_panel() : nullptr;
    if (panel != nullptr && panel->page() == EditorPanel::Page::Objects && !m_editor->placing) {
        editor_end_stroke();
        if (m_editor->objects.tool == EditorObjects::Tool::Territory) {
            if (phase == Stroke::Begin) {
                // The right button paints the other way than the left (EditorObjects::take_land).
                m_editor->claim_take = erase != m_editor->objects.take_land;
            }
            return editor_objects_stroke(tile, phase);
        }
        if (erase) {
            return false;  // the right button drags the map, it never builds
        }
        return editor_objects_stroke(tile, phase);
    }
    editor_end_objects();  // the page left while the button was held
    if (panel != nullptr && panel->page() == EditorPanel::Page::Markers && !m_editor->placing) {
        editor_end_stroke();
        if (erase) {
            return false;  // the right button drags the map
        }
        return editor_marker_stroke(tile, phase);
    }
    m_editor->marker_from.reset();  // the page left while the button was held
    if (panel == nullptr || panel->page() != EditorPanel::Page::Terrain || m_editor->placing) {
        editor_end_stroke();  // the page left while the button was held
        return false;
    }
    using Tool = EditorTerrain::Tool;
    const Tool tool = m_editor->terrain.tool;
    switch (phase) {
        case Stroke::Begin: {
            editor_end_stroke();
            if (erase && tool != Tool::Land && tool != Tool::Water && tool != Tool::Brush && tool != Tool::Random) {
                return false;  // the right button drags the map
            }
            if (!tile) {
                return !erase;
            }
            const auto x = static_cast<std::uint32_t>(tile->x);
            const auto y = static_cast<std::uint32_t>(tile->y);
            if (tool == Tool::Pipette) {
                editor_pipette(x, y);
                return true;
            }
            if (tool == Tool::Select) {
                m_editor->select_from = {tile->x, tile->y};
                m_editor->selection.reset();
                (void)editor_select(tile->x, tile->y);
                return true;
            }
            if (tool == Tool::Paste) {
                editor_paste(tile->x, tile->y);
                return true;
            }
            if (tool == Tool::Fill || tool == Tool::Replace) {
                const assets::BuildingType* b = editor_terrain_piece();
                if (b == nullptr) {
                    return true;
                }
                const editor::TerrainPiece piece{b->id, m_editor->terrain.rotation};
                if (const auto clicked = editor::terrain_at(m_state->world, m_buildings, x, y)) {
                    const assets::BuildingType* there = m_buildings.by_id(clicked->id);
                    if (there != nullptr && editor::terrain_level(*there) != editor::terrain_level(*b)) {
                        editor_notice(ui::tr("editor.terrain.refused.level"), true, "terrain of another level");
                        return true;
                    }
                }
                auto op = tool == Tool::Fill ? editor::fill_terrain(m_state->world, m_buildings, x, y, piece)
                                             : editor::replace_terrain(m_state->world, m_buildings, x, y, piece);
                if (op) {
                    m_editor->document.perform(std::move(op).value());
                    m_editor->notice.clear();
                } else {
                    const char* why =
                        op.error().code == annokit::core::ErrorCode::Unsupported && (b->size_x != 1 || b->size_y != 1)
                            ? "editor.terrain.refused.large"
                        : op.error().code == annokit::core::ErrorCode::NotFound    ? "editor.terrain.refused.no_island"
                        : op.error().code == annokit::core::ErrorCode::Unsupported ? "editor.terrain.refused.tiles"
                                                                                   : "editor.terrain.unchanged";
                    editor_notice(ui::tr(why), true, op.error().message);
                }
                return true;
            }
            ++m_editor->strokes;
            m_editor->stroke_erases = erase;
            m_editor->stroke = std::make_unique<editor::TerrainStroke>(m_state->world, m_buildings);
            m_editor->stroke_at = {tile->x, tile->y};
            editor_paint(*m_editor->stroke, tile->x, tile->y, false);
            return true;
        }
        case Stroke::Continue: {
            if (tool == Tool::Select && m_editor->select_from) {
                if (tile) {
                    (void)editor_select(tile->x, tile->y);
                }
                return true;
            }
            if (!m_editor->stroke || !tile || !m_editor->stroke_at) {
                return m_editor->stroke != nullptr;
            }
            const auto [lx, ly] = *m_editor->stroke_at;
            if (lx == tile->x && ly == tile->y) {
                return true;
            }
            const auto line = editor::line_tiles(lx, ly, tile->x, tile->y);
            for (std::size_t i = 1; i < line.size(); ++i) {
                editor_paint(*m_editor->stroke, line[i].first, line[i].second, true);
            }
            m_editor->stroke_at = {tile->x, tile->y};
            return true;
        }
        case Stroke::End:
            if (tool == Tool::Select && m_editor->select_from) {
                m_editor->select_from.reset();
                if (const auto& sel = m_editor->selection) {
                    editor_notice(ui::tr("editor.terrain.selected",
                                         {number(sel->x1 - sel->x0 + 1), number(sel->y1 - sel->y0 + 1)}),
                                  false, "terrain selected");
                } else {
                    editor_notice(ui::tr("editor.terrain.refused.select"), true, "selection not on one island");
                }
                return true;
            }
            editor_end_stroke();
            return true;
    }
    return false;
}

void MapViewer::editor_rotate_tool() {
    const EditorPanel* panel = m_hud ? m_hud->editor_panel() : nullptr;
    if (!m_editor || panel == nullptr) {
        return;
    }
    if (panel->page() == EditorPanel::Page::Objects) {
        EditorRequest r{EditorRequest::Kind::Objects};
        r.objects = m_editor->objects;
        r.objects.rotation = static_cast<std::uint8_t>((r.objects.rotation + 1U) & 3U);
        editor_request(r);
    } else if (panel->page() == EditorPanel::Page::Terrain) {
        if (m_editor->terrain.tool == EditorTerrain::Tool::Paste) {
            editor_request(EditorRequest{EditorRequest::Kind::TerrainTurn});
            return;
        }
        EditorRequest r{EditorRequest::Kind::Terrain};
        r.terrain = m_editor->terrain;
        r.terrain.rotation = static_cast<std::uint8_t>((r.terrain.rotation + 1U) & 3U);
        editor_request(r);
    }
}

void MapViewer::editor_key(ui::KeyAction action, std::uint8_t param) {
    switch (action) {
        case ui::KeyAction::EditorUndo:
            editor_request(EditorRequest{EditorRequest::Kind::Undo});
            break;
        case ui::KeyAction::EditorRedo:
            editor_request(EditorRequest{EditorRequest::Kind::Redo});
            break;
        case ui::KeyAction::EditorSave:
            editor_request(EditorRequest{EditorRequest::Kind::Save});
            break;
        case ui::KeyAction::EditorNew:
            if (m_hud) {
                m_hud->editor_command(EditorCommand::New);
            }
            break;
        case ui::KeyAction::EditorOpen:
            if (m_hud) {
                m_hud->editor_command(EditorCommand::Open);
            }
            break;
        case ui::KeyAction::EditorSaveAs:
            if (m_hud) {
                m_hud->editor_command(EditorCommand::SaveAs);
            }
            break;
        case ui::KeyAction::EditorRotate:
            editor_rotate_tool();
            break;
        case ui::KeyAction::EditorTestPlay:
            // As the menu's entry: with more than one player, the page asks whom it is played as.
            if (m_hud) {
                m_hud->editor_command(EditorCommand::TestPlay);
            } else {
                editor_request(EditorRequest{EditorRequest::Kind::TestPlay});
            }
            break;
        case ui::KeyAction::EditorFind:
            if (m_hud) {
                m_hud->editor_command(EditorCommand::Find);
            }
            break;
        case ui::KeyAction::EditorBookmarkSet:
            if (param < m_editor->bookmarks.size()) {
                m_editor->bookmarks[param] = m_camera;
                editor_notice(ui::tr("editor.bookmark.set", {number((param + 1U) % 10U)}), false, "bookmark kept");
            }
            break;
        case ui::KeyAction::EditorBookmarkGo:
            if (param < m_editor->bookmarks.size()) {
                if (const auto& mark = m_editor->bookmarks[param]) {
                    m_camera = *mark;
                    lay_out();  // the window may have another size since
                } else {
                    editor_notice(ui::tr("editor.bookmark.none", {number((param + 1U) % 10U)}), true, "no bookmark");
                }
            }
            break;
        case ui::KeyAction::EditorBrushBigger:
        case ui::KeyAction::EditorBrushSmaller: {
            EditorRequest r{EditorRequest::Kind::Terrain};
            r.terrain = m_editor->terrain;
            const bool bigger = action == ui::KeyAction::EditorBrushBigger;
            const auto last = static_cast<std::uint8_t>(kTerrainBrushes.size() - 1);
            r.terrain.brush = bigger ? std::min<std::uint8_t>(last, r.terrain.brush + 1)
                                     : static_cast<std::uint8_t>(r.terrain.brush > 0 ? r.terrain.brush - 1 : 0);
            editor_request(r);
            break;
        }
        default: {
            const auto first = static_cast<int>(ui::KeyAction::EditorToolSelect);
            const auto a = static_cast<int>(action);
            if (m_hud && a >= first && a < first + static_cast<int>(kEditorTools)) {
                m_hud->editor_tool(static_cast<EditorTool>(a - first));
            }
            break;
        }
    }
}

}  // namespace o1602::app
