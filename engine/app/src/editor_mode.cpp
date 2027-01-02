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
#include <memory>
#include <vector>

#include "editor_mode_parts.hpp"
#include "map_viewer.hpp"

#include "annokit/core/file.hpp"
#include "annokit/core/png_writer.hpp"

#include "o1602/assets/game_data.hpp"
#include "o1602/editor/islands.hpp"
#include "o1602/editor/map_image.hpp"
#include "o1602/editor/objects.hpp"
#include "o1602/editor/players.hpp"
#include "o1602/editor/resources.hpp"
#include "o1602/editor/units.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/ui/font.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

/// Whether the panel's page is about what is picked: the selection, or a selected island's fertility.
bool shows_pick(EditorPanel::Page page) {
    return page == EditorPanel::Page::Selection || page == EditorPanel::Page::Fertility ||
           page == EditorPanel::Page::CityName || page == EditorPanel::Page::CityGoods ||
           page == EditorPanel::Page::ShipCargo || page == EditorPanel::Page::ShipWare ||
           page == EditorPanel::Page::ShipRoute || page == EditorPanel::Page::ShipName ||
           page == EditorPanel::Page::CityTrade || page == EditorPanel::Page::CityWare;
}

}  // namespace

std::string number(std::size_t n) {
    return std::to_string(n);
}

std::string tiles(std::uint32_t x, std::uint32_t y) {
    return ui::tr("editor.prop.at", {number(x), number(y)});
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

void MapViewer::editor_notice(std::string text, bool error, std::string_view log) {
    std::fprintf(stderr, "editor: %.*s\n", static_cast<int>(log.size()), log.data());
    if (m_editor) {
        m_editor->notice = std::move(text);
        m_editor->notice_error = error;
    }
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
        case Kind::Season:
            m_editor->season = static_cast<render::Season>(request.index);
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
        case Kind::CityRouteKeep:
        case Kind::CityTradeReset:
        case Kind::CityOwner:
            editor_city_request(request);
            break;
        case Kind::ShipCargo:
        case Kind::HoldUnits:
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
            auto op = editor::set_fertility(m_editor->document.world(), request.index, request.fertility,
                                            request.swapped_crops);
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
            } else if (m_editor->object_coast && m_editor->object_from) {
                // A wall dragged along the coast: the rectangle it takes the beach of.
                const auto [fx, fy] = *m_editor->object_from;
                const bool fits = editor_object_hover(tile->x, tile->y).plan.placed > 0;
                outline(std::min<std::int64_t>(fx, tile->x), std::min<std::int64_t>(fy, tile->y),
                        static_cast<std::uint32_t>(std::abs(tile->x - fx) + 1),
                        static_cast<std::uint32_t>(std::abs(tile->y - fy) + 1),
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
    // Fields go where the game would have them. Every frame: the page "Rules", undo and the dice
    // preview change the settings or the whole world. A savegame keeps the settings it was started with.
    const std::optional<sim::Rules>& saved = m_state->world.saved_rules();
    const sim::Rules rules = m_editor->slot && saved ? *saved : editor_game_rules();
    m_state->world.set_fertile_fields(rules.fertile_fields);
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
    if (m_editor) {
        c.season = m_editor->season;
    }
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
