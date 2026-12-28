// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer's editor: the document's files, saving, recovery and the test play.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <future>
#include <limits>
#include <memory>
#include <tuple>
#include <vector>

#include "editor_mode_parts.hpp"
#include "endless_setup.hpp"
#include "map_viewer.hpp"
#include "names.hpp"

#include "annokit/core/file.hpp"

#include "o1602/assets/text_table.hpp"
#include "o1602/editor/islands.hpp"
#include "o1602/editor/players.hpp"
#include "o1602/sim/save_game.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

/// The folder of own islands (the editor's "Save island"), in the data folder.
constexpr std::string_view kOwnIslandsFolder = "islands";

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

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

bool own_file(const std::filesystem::path& path) {
    return lower(annokit::core::path_to_utf8(path.extension())) == kScenarioEnding;
}

std::string shown_name(const std::filesystem::path& path) {
    return ui::from_utf8(annokit::core::path_to_utf8(path.stem()));
}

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

}  // namespace o1602::app
