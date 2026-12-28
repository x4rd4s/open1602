// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer's editor: islands and placeholders placed, moved, turned and taken away.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <tuple>
#include <vector>

#include "editor_mode_parts.hpp"
#include "map_viewer.hpp"

#include "o1602/editor/islands.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

std::pair<std::uint8_t, std::uint8_t> new_island_climate(const sim::World& world, std::uint8_t choice) {
    const auto& climates = world.balance().climates;
    if (choice >= 2 && choice - 2U < climates.size()) {
        return {static_cast<std::uint8_t>(climates[choice - 2U].like & 1U), static_cast<std::uint8_t>(choice - 1U)};
    }
    return {static_cast<std::uint8_t>(choice & 1U), std::uint8_t{0}};
}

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

}  // namespace o1602::app
