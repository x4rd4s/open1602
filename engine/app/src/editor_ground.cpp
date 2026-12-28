// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer's editor: the brushes for ground and water, copies of it, and their strokes.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "editor_mode_parts.hpp"
#include "map_viewer.hpp"

#include "o1602/editor/islands.hpp"
#include "o1602/sim/island_shapes.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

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

}  // namespace o1602::app
