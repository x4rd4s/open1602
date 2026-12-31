// SPDX-License-Identifier: GPL-3.0-or-later
#include "build_tool.hpp"

#include <algorithm>
#include <cstdlib>

#include "nearest_path.hpp"

#include "o1602/sim/command_io.hpp"
#include "o1602/sim/game_data.hpp"
#include "o1602/sim/growth.hpp"
#include "o1602/sim/logistics.hpp"
#include "o1602/ui/build_menu.hpp"

namespace o1602::app {

namespace {

constexpr std::size_t kMaxItems = 512;  // at most 512 per drag, as in the original

std::optional<sim::DragLine> line_kind(const assets::BuildingType& b) noexcept {
    if (b.kind == sim::kind::kRoad) {
        return sim::DragLine::Road;
    }
    if (b.kind == sim::kind::kWall || b.kind == sim::kind::kWallBeach) {
        return sim::DragLine::Wall;
    }
    return std::nullopt;
}
bool area_kind(const assets::BuildingType& b) noexcept {
    return b.prod_kind == sim::prod::kGrowing || b.kind == sim::kind::kGround || b.kind == sim::kind::kSquare;
}
/// What the History Edition's „Mehrfachplatzierung“ lays side by side (decided for Open1602:
/// houses and piers).
bool multi_kind(const assets::BuildingType& b) noexcept {
    return b.prod_kind == sim::prod::kHouse || b.kind == sim::kind::kPier;
}

/// The bridge a dragged road gets over a river: stone for the paved road once the player may build
/// it, else wood. nullptr if the game's data has none.
const assets::BuildingType* bridge_for(const assets::BuildingTable& buildings, const assets::BuildingType& road,
                                       const sim::Player* player) noexcept {
    if (road.id == sim::id::kRoadStone) {
        const assets::BuildingType* stone = buildings.by_id(sim::id::kBridgeStone);
        if (stone != nullptr && (player == nullptr || player->unlocked(stone->infra))) {
            return stone;
        }
    }
    return buildings.by_id(sim::id::kBridgeWood);
}

/// The rotation `bridge` gets where a dragged road's step passes, nullopt where the road takes none:
/// on open straight river it lies across the road, a wooden bridge gives way to a stone one as it lies.
std::optional<std::uint8_t> bridge_rotation(const sim::IslandMap& map, const assets::BuildingTable& buildings,
                                            const assets::BuildingType& bridge, const sim::DragStep& step) {
    if (!map.contains(step.x, step.y)) {
        return std::nullopt;
    }
    const sim::MapCell& cell = map.top(static_cast<std::uint32_t>(step.x), static_cast<std::uint32_t>(step.y));
    const assets::BuildingType* on = cell.empty() ? nullptr : buildings.by_sprite(cell.sprite);
    if (on != nullptr && on->kind == sim::kind::kRiver) {
        return static_cast<std::uint8_t>((step.rotation + 1) & 3);
    }
    if (on != nullptr && on->kind == sim::kind::kBridge && on->build_cost.bricks == 0 &&
        bridge.build_cost.bricks != 0) {
        return cell.rotation;
    }
    return std::nullopt;
}

/// Every tile of the player's own land in the rectangle from `from` to `to` (any corners, clipped to
/// the island) with what stands on it.
template <typename Visit>
void each_own_tile(const sim::IslandMap& map, const assets::BuildingTable& buildings, sim::PlayerId player,
                   sim::TilePos from, sim::TilePos to, Visit&& visit) {
    const std::int32_t x1 = std::min(std::max(from.x, to.x), static_cast<std::int32_t>(map.width()) - 1);
    const std::int32_t y1 = std::min(std::max(from.y, to.y), static_cast<std::int32_t>(map.height()) - 1);
    for (std::int32_t y = std::max(std::min(from.y, to.y), 0); y <= y1; ++y) {
        for (std::int32_t x = std::max(std::min(from.x, to.x), 0); x <= x1; ++x) {
            const sim::MapCell& cell = map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
            if (cell.empty() || cell.owner != player) {
                continue;
            }
            if (const assets::BuildingType* on = buildings.by_sprite(cell.sprite)) {
                visit(x, y, cell, *on);
            }
        }
    }
}

/// By tile of the island (row by row): the water that reaches its edge, the sea and its surf. A lake
/// does not, even with a river between it and the sea.
std::vector<bool> sea_tiles(const sim::IslandMap& map, const assets::BuildingTable& buildings) {
    const auto w = static_cast<std::int32_t>(map.width());
    const auto h = static_cast<std::int32_t>(map.height());
    std::vector<bool> sea(std::size_t{map.width()} * map.height());
    std::vector<sim::TilePos> open;
    const auto reach = [&](std::int32_t x, std::int32_t y) {
        if (!map.contains(x, y)) {
            return;
        }
        const std::size_t at = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
        const sim::MapCell& cell = map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
        const assets::BuildingType* on = cell.empty() ? nullptr : buildings.by_sprite(cell.sprite);
        const bool water =
            cell.empty() || (on != nullptr && on->kind >= sim::kind::kSea && on->kind <= sim::kind::kRiverMouth);
        if (water && !sea[at]) {
            sea[at] = true;
            open.push_back({x, y});
        }
    };
    for (std::int32_t x = 0; x < w; ++x) {
        reach(x, 0);
        reach(x, h - 1);
    }
    for (std::int32_t y = 0; y < h; ++y) {
        reach(0, y);
        reach(w - 1, y);
    }
    while (!open.empty()) {
        const sim::TilePos t = open.back();
        open.pop_back();
        reach(t.x - 1, t.y);
        reach(t.x + 1, t.y);
        reach(t.x, t.y - 1);
        reach(t.x, t.y + 1);
    }
    return sea;
}

/// A well mixed number for a tile (splitmix64 finaliser): the same tile and seed always give the
/// same number, so a tree keeps its look while the drag is shown.
std::uint32_t tile_hash(std::uint32_t seed, std::uint16_t island, std::int32_t x, std::int32_t y) noexcept {
    std::uint64_t z = (std::uint64_t{seed} << 32U) ^ (std::uint64_t{island} << 24U) ^
                      (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 12U) ^
                      static_cast<std::uint32_t>(y);
    z += 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return static_cast<std::uint32_t>(z ^ (z >> 31U));
}

/// Every tile after `a` that a mouse moved straight from `a` to `b` crosses or touches: a tile
/// sideways or up and down at a time, so a slant past a corner leaves no tile out. Through a corner
/// exactly both tiles beside it count, the sideways one first, so either direction gives the same
/// tiles.
template <typename Visit>
void cross(sim::TilePos a, sim::TilePos b, Visit&& visit) {
    const std::int64_t dx = std::abs(b.x - a.x);
    const std::int64_t dy = std::abs(b.y - a.y);
    const std::int32_t sx = b.x >= a.x ? 1 : -1;
    const std::int32_t sy = b.y >= a.y ? 1 : -1;
    for (std::int64_t ix = 0, iy = 0; ix < dx || iy < dy;) {
        // Which edge the line leaves the tile by: its middle crosses x first if (ix + 1/2) / dx
        // comes before (iy + 1/2) / dy, both at once through the corner.
        const std::int64_t x_at = (2 * ix + 1) * dy;
        const std::int64_t y_at = (2 * iy + 1) * dx;
        if (x_at == y_at) {
            visit(sim::TilePos{a.x + sx, a.y});
            visit(sim::TilePos{a.x, a.y + sy});
        }
        if (x_at <= y_at) {
            ++ix;
            a.x += sx;
        }
        if (x_at >= y_at) {
            ++iy;
            a.y += sy;
        }
        visit(a);
    }
}

void add_tile(std::vector<sim::TilePos>& tiles, sim::TilePos t) {
    if (tiles.size() < kMaxItems && std::ranges::find(tiles, t) == tiles.end()) {
        tiles.push_back(t);
    }
}

/// A building drawn in one of RandAnz looks, RandAdd records apart: trees and the player's houses.
bool varies(const assets::BuildingType& b) noexcept {
    return b.rand_count > 1 && (b.kind == sim::kind::kForest || (b.prod_kind == sim::prod::kHouse && !b.native));
}

/// The look of `b` for a tile, as the original's menu draws one with rand() (the variant is part of
/// the order). The same seed and tile always give the same look, so it stays put during a drag.
std::uint32_t variant_at(const assets::BuildingTable& buildings, const assets::BuildingType& b, std::uint32_t seed,
                         std::uint16_t island, std::int32_t x, std::int32_t y) noexcept {
    if (!varies(b)) {
        return b.id;
    }
    const std::uint32_t pick = tile_hash(seed, island, x, y) % b.rand_count;
    const assets::BuildingType* v = buildings.by_record(b.record + pick * b.rand_add);
    // A look of another size or kind would be another building.
    if (v == nullptr || v->size_x != b.size_x || v->size_y != b.size_y || v->kind != b.kind ||
        v->prod_kind != b.prod_kind) {
        return b.id;
    }
    return v->id;
}

}  // namespace

std::vector<sim::BuildItem> coast_walls(const sim::IslandMap& map, const assets::BuildingTable& buildings,
                                        sim::PlayerId player, const assets::BuildingType& wall, sim::TilePos from,
                                        sim::TilePos to) {
    std::vector<sim::BuildItem> items;
    const std::vector<bool> sea = sea_tiles(map, buildings);
    // The sea beside the tile, over a corner too; past the island's edge there is only sea.
    const auto by_sea = [&](std::int32_t x, std::int32_t y) {
        for (std::int32_t ny = y - 1; ny <= y + 1; ++ny) {
            for (std::int32_t nx = x - 1; nx <= x + 1; ++nx) {
                if (!map.contains(nx, ny) ||
                    sea[static_cast<std::size_t>(ny) * map.width() + static_cast<std::size_t>(nx)]) {
                    return true;
                }
            }
        }
        return false;
    };
    // A rectangle that keeps off the coast, whoever owns it and walled or not, is meant for a lake.
    bool lakes = true;
    for (std::int32_t y = std::min(from.y, to.y); y <= std::max(from.y, to.y) && lakes; ++y) {
        for (std::int32_t x = std::min(from.x, to.x); x <= std::max(from.x, to.x) && lakes; ++x) {
            lakes = !by_sea(x, y);
        }
    }
    each_own_tile(map, buildings, player, from, to,
                  [&](std::int32_t x, std::int32_t y, const sim::MapCell&, const assets::BuildingType& on) {
                      const bool beach = (on.kind >= sim::kind::kBeach && on.kind <= sim::kind::kBeachVariant) ||
                                         on.kind == sim::kind::kBeachRuin;
                      if (beach && items.size() < sim::kMaxCommandItems && (lakes || by_sea(x, y))) {
                          items.push_back(sim::BuildItem{wall.id, x, y, 0, 0});
                      }
                  });
    return items;
}

std::uint32_t building_look(const assets::BuildingTable& buildings, const assets::BuildingType& b, std::uint32_t seed,
                            std::uint16_t island, std::int32_t x, std::int32_t y) noexcept {
    return variant_at(buildings, b, seed, island, x, y);
}

bool road_takes_pier(const sim::IslandMap& map, const assets::BuildingTable& buildings, std::int32_t x,
                     std::int32_t y) {
    if (!map.contains(x, y)) {
        return false;
    }
    const sim::MapCell& cell = map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
    const assets::BuildingType* on = cell.empty() ? nullptr : buildings.by_sprite(cell.sprite);
    return on != nullptr && on->kind != sim::kind::kPier && sim::drag_on_shore(sim::DragLine::Road, on->kind);
}

std::optional<sim::BuildItem> road_bridge(const sim::IslandMap& map, const assets::BuildingTable& buildings,
                                          const assets::BuildingType& road, std::int32_t x, std::int32_t y) {
    const assets::BuildingType* bridge = bridge_for(buildings, road, nullptr);
    if (road.kind != sim::kind::kRoad || bridge == nullptr) {
        return std::nullopt;
    }
    const std::uint8_t across = sim::river_along(map, buildings, x, y, true) ? 1 : 0;
    const auto turned = bridge_rotation(map, buildings, *bridge, sim::DragStep{x, y, across});
    return turned ? std::optional(sim::BuildItem{bridge->id, x, y, *turned, 0}) : std::nullopt;
}

BuildTool::BuildTool(const assets::BuildingTable& buildings) : m_buildings(&buildings) {
    for (const assets::BuildingType& b : buildings.types()) {
        const auto& c = b.build_cost;
        const bool listed =
            ui::build_menu().category_of(b.id) != nullptr || ui::original_build_menu().category_of(b.id) != nullptr;
        // What the build menu lists may cost nothing: the monument and the triumphal arch come
        // with an allowance, not with money.
        if (b.destroyed || (!listed && c.money == 0 && c.tools == 0 && c.wood == 0 && c.bricks == 0)) {
            continue;  // terrain, ruins and other things nobody builds
        }
        if (b.land_record != assets::BuildingType::kNoRecord || buildings.by_id(b.id) != &b) {
            continue;  // beach variants come from building the land record on the beach
        }
        if (b.build_gfx == 0 && !listed) {
            // No icon: ground and other things of the editor. Icon 0 is a real one, though: the
            // stone wall's (Baugfx 0), which the build menu lists.
            continue;
        }
        m_list.push_back(&b);
    }
    std::stable_sort(m_list.begin(), m_list.end(), [](const assets::BuildingType* a, const assets::BuildingType* b) {
        return a->build_gfx < b->build_gfx;
    });
    for (const assets::BuildingType* b : m_list) {
        if (b->prod_kind == sim::prod::kHouse && !b->native &&
            (m_first_house == nullptr || b->resident_class < m_first_house->resident_class)) {
            m_first_house = b;
        }
    }
}

void BuildTool::set_mode(Mode mode) noexcept {
    m_mode = mode;
    m_layout.reset();
    m_move.reset();
    if (mode != Mode::Build) {
        m_ship.reset();
    }
    m_drag_start.reset();
    m_stroke.clear();
}

void BuildTool::rotate(int step) noexcept {
    m_rotation = static_cast<std::uint8_t>((m_rotation + step) & 3);
    if (m_layout) {
        m_layout->rotate(step);
    }
}

void BuildTool::Layout::rotate(int step) {
    for (int turns = step & 3; turns > 0; --turns) {
        // A quarter: the tile (x, y) goes to (height - 1 - y, x), east to south as a building's
        // rotation turns its door (sim::door_tile); a footprint w x h turns into h x w.
        for (Item& item : items) {
            const std::int32_t x = item.x;
            item.x = height - item.y - item.height;
            item.y = x;
            std::swap(item.width, item.height);
            item.rotation = static_cast<std::uint8_t>((item.rotation + 1) & 3);
        }
        std::swap(width, height);
    }
}

bool BuildTool::select(std::uint32_t id) noexcept {
    for (std::size_t i = 0; i < m_list.size(); ++i) {
        if (m_list[i]->id == id) {
            m_selected = i;
            m_ship.reset();
            m_drag_start.reset();  // a drag of the building before does not go on with this one
            m_stroke.clear();
            return true;
        }
    }
    return false;
}

bool BuildTool::select_kontor(std::uint32_t ship) noexcept {
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < m_list.size(); ++i) {
        if (m_list[i]->kind == sim::kind::kHq && (!best || m_list[i]->id < m_list[*best]->id)) {
            best = i;
        }
    }
    if (!best) {
        return false;
    }
    m_selected = *best;
    m_ship = ship;
    m_drag_start.reset();
    m_stroke.clear();
    return true;
}

void BuildTool::press(const Spot& spot) {
    m_drag_start = spot;
    m_anchored = false;
    m_held.reset();
    m_stroke.assign(1, sim::TilePos{spot.x, spot.y});
    m_stroke_end = m_stroke.front();
}

void BuildTool::release() noexcept {
    m_drag_start.reset();
    m_held.reset();
    m_stroke.clear();
    ++m_variant_seed;
}

void BuildTool::drag_to(const std::optional<Spot>& spot) {
    const assets::BuildingType* b = selected();
    if (!multi_drag() || b->kind != sim::kind::kPier) {
        return;
    }
    if (!spot || spot->island != m_drag_start->island) {
        m_stroke_end.reset();  // off the island: what comes next is not joined to what was
        return;
    }
    const sim::TilePos to{spot->x, spot->y};
    if (m_stroke_end) {
        cross(*m_stroke_end, to, [&](sim::TilePos t) { add_tile(m_stroke, t); });
    } else {
        add_tile(m_stroke, to);
    }
    m_stroke_end = to;
}

const assets::BuildingType* BuildTool::selected() const noexcept {
    return m_list.empty() ? nullptr : m_list[m_selected];
}

bool BuildTool::anchor(const Spot& spot) noexcept {
    const assets::BuildingType* b = selected();
    if (m_mode != Mode::Build || m_anchored || !m_drag_start || b == nullptr || !line_kind(*b) ||
        m_drag_start->island != spot.island || m_drag_start->x != spot.x || m_drag_start->y != spot.y) {
        return false;
    }
    m_anchored = true;
    return true;
}

bool BuildTool::hold(const Spot& spot) noexcept {
    if (!m_drag_start || !(places() || m_mode == Mode::Demolish || (m_mode == Mode::Move && m_move))) {
        return false;
    }
    m_held = spot;
    m_anchored = false;
    m_carry = false;
    return true;
}

void BuildTool::grab_held() noexcept {
    const assets::BuildingType* b = selected();
    m_carry = held() && m_mode == Mode::Build && b != nullptr && multi_kind(*b) && m_stroke.size() <= 1 &&
              m_drag_start->island == m_held->island && m_drag_start->x == m_held->x && m_drag_start->y == m_held->y;
}

void BuildTool::move_held(const Spot& spot) {
    if (!held()) {
        return;
    }
    if (m_carry) {
        m_drag_start = spot;
        m_stroke.assign(1, sim::TilePos{spot.x, spot.y});
        m_stroke_end = m_stroke.front();
    } else {
        drag_to(spot);
    }
    m_held = spot;
}

bool BuildTool::held_at(std::uint16_t island, std::int32_t x, std::int32_t y, std::int32_t margin) const noexcept {
    const auto end = held();
    if (!end || end->island != island) {
        return false;
    }
    std::int32_t left = end->x;
    std::int32_t top = end->y;
    std::uint32_t w = 1;
    std::uint32_t h = 1;
    if (m_mode == Mode::Copy && m_layout) {
        left -= (m_layout->width - 1) / 2;  // it hangs at the mouse by its middle
        top -= (m_layout->height - 1) / 2;
        w = static_cast<std::uint32_t>(std::max(1, m_layout->width));
        h = static_cast<std::uint32_t>(std::max(1, m_layout->height));
    } else if (m_mode == Mode::Move && m_move && m_move->type != nullptr) {
        sim::rotated_size(*m_move->type, m_rotation, w, h);
        left -= (static_cast<std::int32_t>(w) - 1) / 2;
        top -= (static_cast<std::int32_t>(h) - 1) / 2;
    } else if (const assets::BuildingType* b = selected(); m_mode == Mode::Build && b != nullptr) {
        sim::rotated_size(*b, m_rotation, w, h);
    }
    return x >= left - margin && y >= top - margin && x < left + static_cast<std::int32_t>(w) + margin &&
           y < top + static_cast<std::int32_t>(h) + margin;
}

bool BuildTool::held_line(std::uint16_t island) const noexcept {
    const assets::BuildingType* b = selected();
    return held() && m_mode == Mode::Build && b != nullptr && line_kind(*b) && m_drag_start->island == island;
}

bool BuildTool::nearest_line() const noexcept {
    const assets::BuildingType* b = selected();
    return m_nearest && m_drag_start && m_mode == Mode::Build && b != nullptr && line_kind(*b).has_value();
}

std::vector<BuildTool::Spot> BuildTool::next_spots(const Spot& placed, const std::optional<Spot>& before) const {
    const assets::BuildingType* b = selected();
    if (m_mode != Mode::Build || b == nullptr || line_kind(*b) || area_kind(*b) || b->kind == sim::kind::kHq) {
        return {};
    }
    if (multi_drag() && (m_stroke.size() > 1 || m_drag_start->x != placed.x || m_drag_start->y != placed.y)) {
        return {};  // a whole row or block was dragged out
    }
    std::uint32_t w = 1;
    std::uint32_t h = 1;
    sim::rotated_size(*b, m_rotation, w, h);
    const auto dx = static_cast<std::int32_t>(w);
    const auto dy = static_cast<std::int32_t>(h);
    std::vector<Spot> spots{{placed.island, placed.x + dx, placed.y},
                            {placed.island, placed.x, placed.y + dy},
                            {placed.island, placed.x - dx, placed.y},
                            {placed.island, placed.x, placed.y - dy}};
    if (before && before->island == placed.island) {
        const auto ahead = std::ranges::find_if(spots, [&](const Spot& s) {
            return s.x - placed.x == placed.x - before->x && s.y - placed.y == placed.y - before->y;
        });
        if (ahead != spots.end()) {
            std::rotate(spots.begin(), ahead, ahead + 1);
        }
    }
    return spots;
}

bool BuildTool::carries() const noexcept {
    const assets::BuildingType* b = selected();
    switch (m_mode) {
        case Mode::Copy:
            return m_layout.has_value();
        case Mode::Move:
            return m_move.has_value();
        case Mode::Build:
            return b != nullptr && !line_kind(*b) && !multi_kind(*b) && !area_kind(*b);
        case Mode::Off:
        case Mode::Demolish:
        case Mode::Pipette:
            break;
    }
    return false;
}

bool BuildTool::multi_drag() const noexcept {
    const assets::BuildingType* b = selected();
    return m_mode == Mode::Build && m_drag_start && b != nullptr && multi_kind(*b);
}

bool BuildTool::hatched_drag() const noexcept {
    const assets::BuildingType* b = selected();
    return m_mode == Mode::Build && m_drag_start && b != nullptr && b->prod_kind == sim::prod::kGrowing;
}

std::vector<sim::BuildItem> BuildTool::paving(const sim::World& world, sim::PlayerId player,
                                              const assets::BuildingType& road, const Spot& from,
                                              const Spot& to) const {
    std::vector<sim::BuildItem> items;
    const sim::IslandMap& map = world.islands()[from.island].map;
    const assets::BuildingType* bridge = bridge_for(*m_buildings, road, world.player(player));
    each_own_tile(map, *m_buildings, player, {from.x, from.y}, {to.x, to.y},
                  [&](std::int32_t x, std::int32_t y, const sim::MapCell& cell, const assets::BuildingType& on) {
                      if (items.size() >= sim::kMaxCommandItems) {
                          return;
                      }
                      if (on.kind == sim::kind::kRoad) {
                          // A crossing or curve counts as its straight piece.
                          if (const assets::BuildingType* piece = orderable(on);
                              piece != nullptr && piece->id == sim::id::kRoadDirt) {
                              items.push_back(sim::BuildItem{road.id, x, y, cell.rotation, 0});
                          }
                      } else if (on.kind == sim::kind::kBridge && bridge != nullptr) {
                          if (const auto turned =
                                  bridge_rotation(map, *m_buildings, *bridge, sim::DragStep{x, y, cell.rotation})) {
                              items.push_back(sim::BuildItem{bridge->id, x, y, *turned, 0});
                          }
                      }
                  });
    return items;
}

std::optional<sim::BuildOrder> BuildTool::build_order(const sim::World& world, sim::PlayerId player,
                                                      const Spot& spot) const {
    if (m_mode == Mode::Copy) {
        if (!m_layout || m_layout->items.empty()) {
            return std::nullopt;
        }
        // The layout hangs at the mouse by its middle; it keeps its own rotations (no turning
        // towards a road). What does not fit stays unbuilt; what cannot be paid becomes a blueprint
        // and the rest is still built.
        sim::BuildOrder order;
        order.player = player;
        order.island = spot.island;
        order.orient_to_road = false;
        order.skip_unpaid = true;
        order.unpaid_as_blueprints = true;
        const std::int32_t ox = spot.x - (m_layout->width - 1) / 2;
        const std::int32_t oy = spot.y - (m_layout->height - 1) / 2;
        order.items.reserve(m_layout->items.size());
        for (const Layout::Item& item : m_layout->items) {
            // Houses come in their looks again; a tree keeps the one it was copied with.
            std::uint32_t id = item.building;
            if (const assets::BuildingType* t = m_buildings->by_id(id); t != nullptr && t->kind != sim::kind::kForest) {
                id = variant_at(*m_buildings, *t, m_variant_seed, spot.island, item.x, item.y);
            }
            order.items.push_back(sim::BuildItem{id, ox + item.x, oy + item.y, item.rotation, 0});
        }
        return order;
    }
    const assets::BuildingType* b = selected();
    if (m_mode != Mode::Build || b == nullptr) {
        return std::nullopt;
    }
    sim::BuildOrder order;
    order.orient_to_road = m_orient_to_road;
    // Never a Kontor: it cannot be a blueprint.
    order.skip_unpaid = order.unpaid_as_blueprints = m_unpaid_blueprints && b->kind != sim::kind::kHq;
    order.player = player;
    order.island = spot.island;
    const Spot start = m_drag_start && m_drag_start->island == spot.island ? *m_drag_start : spot;
    const auto add = [&](std::int32_t x, std::int32_t y) {
        if (order.items.size() < kMaxItems) {
            order.items.push_back(
                sim::BuildItem{variant_at(*m_buildings, *b, m_variant_seed, spot.island, x, y), x, y, m_rotation, 0});
        }
    };
    if (m_pave_area && b->id == sim::id::kRoadStone && (start.x != spot.x || start.y != spot.y)) {
        order.items = paving(world, player, *b, start, spot);
        if (order.items.empty()) {
            return std::nullopt;
        }
    } else if (m_pave_area && b->kind == sim::kind::kWall && (start.x != spot.x || start.y != spot.y)) {
        order.items = coast_walls(world.islands()[spot.island].map, *m_buildings, player, *b, {start.x, start.y},
                                  {spot.x, spot.y});
        if (order.items.empty()) {
            return std::nullopt;
        }
    } else if (const auto line = line_kind(*b); m_drag_start && line) {
        // The original's path search from the drag start to the cursor.
        const std::vector<sim::DragStep> path = (m_nearest ? nearest_drag_path : sim::drag_path)(
            world, *m_buildings, spot.island, *line, {start.x, start.y}, {spot.x, spot.y}, m_rotation);
        // Open1602: a dragged road gets bridges over rivers. A click has no direction to lay one in.
        const assets::BuildingType* bridge = *line == sim::DragLine::Road && path.size() > 1
                                                 ? bridge_for(*m_buildings, *b, world.player(player))
                                                 : nullptr;
        const sim::IslandMap& island_map = world.islands()[spot.island].map;
        // And piers over the shore, turned to the sea; where none lies beside one, like the one before.
        const assets::BuildingType* pier = path.size() > 1 ? m_buildings->by_id(sim::id::kPier) : nullptr;
        std::uint8_t sea = m_rotation;
        for (const sim::DragStep& step : path) {
            if (order.items.size() >= kMaxItems) {
                break;
            }
            const auto turned =
                bridge != nullptr ? bridge_rotation(island_map, *m_buildings, *bridge, step) : std::nullopt;
            if (turned) {
                order.items.push_back(sim::BuildItem{bridge->id, step.x, step.y, *turned, 0});
            } else if (pier != nullptr && *line == sim::DragLine::Road &&
                       road_takes_pier(island_map, *m_buildings, step.x, step.y)) {
                sea = sim::pier_rotation(island_map, *m_buildings, step.x, step.y).value_or(sea);
                order.items.push_back(sim::BuildItem{pier->id, step.x, step.y, sea, 0});
            } else {
                order.items.push_back(sim::BuildItem{b->id, step.x, step.y, step.rotation, 0});
            }
        }
    } else if (m_drag_start && area_kind(*b)) {
        for (std::int32_t y = std::min(start.y, spot.y); y <= std::max(start.y, spot.y); ++y) {
            for (std::int32_t x = std::min(start.x, spot.x); x <= std::max(start.x, spot.x); ++x) {
                add(x, y);
            }
        }
    } else if (multi_drag() && m_drag_start->island == spot.island && b->kind == sim::kind::kPier) {
        // Piers on every tile the mouse went over since the press, and on to
        // where it is now; along a coast a row of them, the tiles off the coast left out.
        std::vector<sim::TilePos> tiles = m_stroke;
        const sim::TilePos to{spot.x, spot.y};
        if (m_stroke_end) {
            cross(*m_stroke_end, to, [&](sim::TilePos t) { add_tile(tiles, t); });
        }
        add_tile(tiles, to);
        for (const sim::TilePos& t : tiles) {
            add(t.x, t.y);
        }
    } else if (multi_drag() && m_drag_start->island == spot.island) {
        // Side by side in steps of the footprint, row by row from the start towards the mouse,
        // as far as the mouse reaches (History Edition: rows and blocks).
        std::uint32_t w = 1;
        std::uint32_t h = 1;
        sim::rotated_size(*b, m_rotation, w, h);
        const std::int32_t sx = spot.x >= start.x ? 1 : -1;
        const std::int32_t sy = spot.y >= start.y ? 1 : -1;
        const std::int32_t columns = std::abs(spot.x - start.x) / static_cast<std::int32_t>(w) + 1;
        const std::int32_t rows = std::abs(spot.y - start.y) / static_cast<std::int32_t>(h) + 1;
        for (std::int32_t j = 0; j < rows; ++j) {
            for (std::int32_t i = 0; i < columns; ++i) {
                add(start.x + sx * i * static_cast<std::int32_t>(w), start.y + sy * j * static_cast<std::int32_t>(h));
            }
        }
    } else {
        add(spot.x, spot.y);
    }
    // A Kontor outside every city is built from the player's nearest ship.
    if (b->kind == sim::kind::kHq) {
        const sim::WorldIsland& island = world.islands()[spot.island];
        const std::int64_t wx = static_cast<std::int64_t>(island.x) + spot.x;
        const std::int64_t wy = static_cast<std::int64_t>(island.y) + spot.y;
        const sim::MapCell& cell =
            island.map.contains(spot.x, spot.y)
                ? island.map.top(static_cast<std::uint32_t>(spot.x), static_cast<std::uint32_t>(spot.y))
                : sim::MapCell{};
        const sim::City* city = world.city(spot.island, cell.city);
        const bool own_city = city != nullptr && city->owner == player;
        // Rules::more_kontors: the build menu's Kontor founds no city with the nearest ship; that is
        // the ship window's button (select_kontor). In the own city it is a further Kontor or an
        // upgrade, paid from the warehouse; over another player's ruin it takes the city over.
        const bool more = world.more_kontors();
        std::int64_t best = -1;
        const sim::Ship* chosen = m_ship ? world.ship(*m_ship) : nullptr;
        if (chosen != nullptr && chosen->owner != player) {
            chosen = nullptr;  // sunk and reused, or taken: the nearest one pays
        }
        if (chosen != nullptr) {
            order.ship = chosen->id;
            best = 0;
        }
        const bool nearest = !more || (city != nullptr && !own_city);
        for (std::size_t i = 0; i < world.ships().size() && chosen == nullptr && nearest; ++i) {
            const sim::Ship& s = world.ships()[i];
            if (s.owner != player) {
                continue;
            }
            const std::int64_t d = std::abs(s.x - wx) + std::abs(s.y - wy);
            if (best < 0 || d < best) {
                best = d;
                order.ship = s.id;
            }
        }
        // An upgrade in the own city pays from the warehouse. With Rules::more_kontors the ship
        // chosen in its window keeps a fresh Kontor there its own, which the simulation refuses
        // (a further Kontor comes from the build menu).
        const auto at = sim::building_at(world, *m_buildings, spot.island, {spot.x, spot.y});
        if (own_city && (!more || chosen == nullptr || (at && at->type->prod_kind == sim::prod::kKontor))) {
            order.ship.reset();
        }
        // A Kontor over another player's destroyed Kontor takes the city over: the ship pays.
    }
    return order;
}

std::optional<sim::BlueprintOrder> BuildTool::blueprint_order(const sim::World& world, sim::PlayerId player,
                                                              const Spot& spot) const {
    auto order = build_order(world, player, spot);
    if (!order || order->ship) {
        return std::nullopt;
    }
    if (order->orient_to_road) {
        // Blueprints keep the rotation they are ordered with: the one turned towards the road.
        const sim::BuildPlan plan = sim::plan_blueprints(world, *m_buildings, *order);
        for (std::size_t i = 0; i < order->items.size(); ++i) {
            order->items[i].rotation = plan.items[i].rotation;
        }
    }
    sim::BlueprintOrder blueprints;
    blueprints.player = player;
    blueprints.kind = sim::BlueprintOrder::Kind::Place;
    blueprints.island = order->island;
    blueprints.items = std::move(order->items);
    return blueprints;
}

std::optional<sim::DemolishOrder> BuildTool::demolish_order(sim::PlayerId player, const Spot& spot) const {
    if (m_mode != Mode::Demolish) {
        return std::nullopt;
    }
    const Spot start = m_drag_start && m_drag_start->island == spot.island ? *m_drag_start : spot;
    return sim::DemolishOrder{player, spot.island, {start.x, start.y}, {spot.x, spot.y}};
}

const assets::BuildingType* BuildTool::orderable(const assets::BuildingType& placed) const noexcept {
    const auto listed = [&](const assets::BuildingType* t) {
        return t != nullptr && std::find(m_list.begin(), m_list.end(), t) != m_list.end();
    };
    // A tree variant of a forest in the list: the order carries the variant (build_order).
    const auto variant_of_listed = [&](const assets::BuildingType* t) -> const assets::BuildingType* {
        if (t == nullptr) {
            return nullptr;
        }
        for (const assets::BuildingType* b : m_list) {
            if (b->kind == sim::kind::kForest && b->rand_count > 1 && b->rand_add > 0 && t->record >= b->record &&
                (t->record - b->record) % b->rand_add == 0 && (t->record - b->record) / b->rand_add < b->rand_count) {
                return t;
            }
        }
        return nullptr;
    };
    const assets::BuildingType* t = &placed;
    if (t->land_record != assets::BuildingType::kNoRecord) {
        t = m_buildings->by_record(t->land_record);  // a wall or tower on the beach
        if (t == nullptr) {
            return nullptr;
        }
    }
    if (t->kreuz_base > 0 && (t->kind == sim::kind::kRoad || t->kind == sim::kind::kWall)) {
        // A crossing, curve or end of a road or wall: its straight piece.
        if (const assets::BuildingType* base = m_buildings->by_record(static_cast<std::uint32_t>(t->kreuz_base));
            base != nullptr && base->kind == t->kind) {
            t = base;
        }
    }
    // A crop as it was sown: a ripe one's growing record, a withered one's too.
    if (const assets::BuildingType* ripe = sim::ripe_of_withered(*m_buildings, *t)) {
        t = ripe;
    }
    if (const assets::BuildingType* growing = sim::growing_record(*m_buildings, *t)) {
        t = growing;
    }
    if (t->destroyed || t->kind == sim::kind::kHq || t->kind == sim::kind::kRuin || t->native) {
        return nullptr;
    }
    if (t->prod_kind == sim::prod::kHouse) {
        // Houses grow up by themselves: a grown one is ordered as the first house, even where the
        // building table gives the higher ones a menu icon and costs.
        return m_first_house;
    }
    if (listed(t)) {
        return t;
    }
    return variant_of_listed(t);
}

BuildTool::Layout BuildTool::copy_layout(const sim::World& world, sim::PlayerId player, const Spot& spot) const {
    Layout layout;
    if (spot.island >= world.islands().size()) {
        return layout;
    }
    const Spot start = m_drag_start && m_drag_start->island == spot.island ? *m_drag_start : spot;
    const sim::IslandMap& map = world.islands()[spot.island].map;
    const std::int32_t x0 = std::max(std::min(start.x, spot.x), 0);
    const std::int32_t y0 = std::max(std::min(start.y, spot.y), 0);
    const std::int32_t x1 = std::min(std::max(start.x, spot.x), static_cast<std::int32_t>(map.width()) - 1);
    const std::int32_t y1 = std::min(std::max(start.y, spot.y), static_cast<std::int32_t>(map.height()) - 1);
    struct Found {
        const assets::BuildingType* order = nullptr;
        sim::BuildingAt at;
        int group = 0;  // 0 roads and walls, 1 fields and trees, 2 buildings
    };
    std::vector<Found> found;
    std::vector<bool> seen(std::size_t{map.width()} * map.height());  // by origin
    for (std::int32_t y = y0; y <= y1; ++y) {
        for (std::int32_t x = x0; x <= x1; ++x) {
            const auto at = sim::building_at(world, *m_buildings, spot.island, {x, y});
            if (!at || at->type == nullptr) {
                continue;
            }
            // A big building is met on each of its tiles: once is enough.
            if (at->width * at->height > 1) {
                const std::size_t origin =
                    static_cast<std::size_t>(at->origin.y) * map.width() + static_cast<std::size_t>(at->origin.x);
                if (seen[origin]) {
                    continue;
                }
                seen[origin] = true;
            }
            const sim::MapCell& cell =
                map.top(static_cast<std::uint32_t>(at->origin.x), static_cast<std::uint32_t>(at->origin.y));
            if (cell.owner != player) {
                continue;
            }
            const assets::BuildingType* order = orderable(*at->type);
            if (order == nullptr) {
                continue;
            }
            found.push_back(Found{order, *at, sim::build_priority(*order)});
        }
    }
    // Fields and trees only for a building of the piece that harvests them.
    const auto harvested = [&](const assets::BuildingType& crop) {
        const std::uint8_t ware = sim::crop_ware(*m_buildings, crop);
        return ware != 0 &&
               std::ranges::any_of(found, [&](const Found& f) { return f.group == 2 && f.at.type->raw_ware == ware; });
    };
    std::erase_if(found, [&](const Found& f) { return f.group == 1 && !harvested(*f.order); });
    // Roads and walls first, then fields and trees (these cost gold only, so a lack of goods does
    // not leave the buildings without them), then the buildings. What the means do not reach is
    // left out and the rest still built; the simulation plans the left out as blueprints.
    std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.group < b.group; });
    if (found.size() > sim::kMaxCommandItems) {
        found.resize(sim::kMaxCommandItems);
    }
    if (found.empty()) {
        return layout;
    }
    std::int32_t min_x = found.front().at.origin.x;
    std::int32_t min_y = found.front().at.origin.y;
    std::int32_t max_x = min_x;
    std::int32_t max_y = min_y;
    for (const Found& f : found) {
        min_x = std::min(min_x, f.at.origin.x);
        min_y = std::min(min_y, f.at.origin.y);
        max_x = std::max(max_x, f.at.origin.x + static_cast<std::int32_t>(f.at.width) - 1);
        max_y = std::max(max_y, f.at.origin.y + static_cast<std::int32_t>(f.at.height) - 1);
    }
    layout.from = {min_x, min_y};
    layout.width = max_x - min_x + 1;
    layout.height = max_y - min_y + 1;
    layout.items.reserve(found.size());
    for (const Found& f : found) {
        // A copied house starts as the first house, whose footprint may differ: it keeps the
        // corner of the one it stood for.
        std::uint32_t w = 1;
        std::uint32_t h = 1;
        sim::rotated_size(*f.order, f.at.rotation, w, h);
        layout.items.push_back(Layout::Item{f.order->id, f.at.origin.x - min_x, f.at.origin.y - min_y, f.at.rotation,
                                            static_cast<std::int32_t>(w), static_cast<std::int32_t>(h)});
    }
    return layout;
}

bool BuildTool::take_layout(const sim::World& world, sim::PlayerId player, const Spot& spot) {
    if (m_mode != Mode::Copy) {
        return false;
    }
    Layout layout = copy_layout(world, player, spot);
    m_drag_start.reset();
    if (layout.items.empty()) {
        return false;
    }
    m_layout = std::move(layout);
    return true;
}

bool BuildTool::hold_layout(Layout layout) {
    set_mode(Mode::Copy);
    std::erase_if(layout.items, [&](const Layout::Item& item) {
        return m_buildings == nullptr || m_buildings->by_id(item.building) == nullptr;
    });
    if (layout.items.empty() || layout.width <= 0 || layout.height <= 0) {
        return false;
    }
    m_layout = std::move(layout);
    return true;
}

std::vector<sim::TilePos> BuildTool::copy_preview(const sim::World& world, sim::PlayerId player,
                                                  const Spot& spot) const {
    std::vector<sim::TilePos> tiles;
    if (!copy_selecting() || spot.island >= world.islands().size()) {
        return tiles;
    }
    const sim::IslandMap& map = world.islands()[spot.island].map;
    const Layout layout = copy_layout(world, player, spot);
    if (layout.items.empty()) {
        return tiles;
    }
    for (const Layout::Item& item : layout.items) {
        for (std::int32_t j = 0; j < item.height; ++j) {
            for (std::int32_t i = 0; i < item.width; ++i) {
                const std::int32_t x = layout.from.x + item.x + i;
                const std::int32_t y = layout.from.y + item.y + j;
                if (map.contains(x, y)) {
                    tiles.push_back({x, y});
                }
            }
        }
    }
    return tiles;
}

sim::MoveRefusal BuildTool::take_move(const sim::World& world, const assets::BuildingTable& buildings,
                                      sim::PlayerId player, const Spot& spot) {
    m_drag_start.reset();
    if (m_mode != Mode::Move) {
        return sim::MoveRefusal::Nothing;
    }
    const sim::MovablePiece piece = sim::movable_at(world, buildings, player, spot.island, {spot.x, spot.y});
    if (piece.ok()) {
        m_move = MoveHand{spot.island, piece.origin, piece.type};
        m_rotation = piece.rotation;
    }
    return piece.refusal;
}

std::optional<sim::MoveOrder> BuildTool::move_order(sim::PlayerId player, const Spot& spot) const {
    if (m_mode != Mode::Move || !m_move || m_move->type == nullptr || spot.island != m_move->island) {
        return std::nullopt;
    }
    std::uint32_t w = 1;
    std::uint32_t h = 1;
    sim::rotated_size(*m_move->type, m_rotation, w, h);
    sim::MoveOrder order;
    order.player = player;
    order.island = m_move->island;
    order.from = m_move->origin;
    order.x = spot.x - (static_cast<std::int32_t>(w) - 1) / 2;
    order.y = spot.y - (static_cast<std::int32_t>(h) - 1) / 2;
    order.rotation = m_rotation;
    order.orient_to_road = m_orient_to_road;
    return order;
}

std::string BuildTool::describe() const {
    if (m_mode == Mode::Pipette) {
        return "pipette (click a building)";
    }
    if (m_mode == Mode::Move) {
        return m_move ? "move (building " + std::to_string(m_move->type != nullptr ? m_move->type->id : 0) +
                            " in hand, rotation " + std::to_string(m_rotation) + ")"
                      : "move (click a building of your own)";
    }
    if (m_mode == Mode::Copy) {
        return m_layout ? "copy (" + std::to_string(m_layout->items.size()) + " buildings in hand)"
                        : "copy (drag over a piece of the city)";
    }
    if (m_mode == Mode::Demolish) {
        return "demolish (drag: roads, fields, trees; click: buildings)";
    }
    const assets::BuildingType* b = selected();
    if (m_mode != Mode::Build || b == nullptr) {
        return {};
    }
    const auto& c = b->build_cost;
    std::string s = "build " + std::to_string(b->id) + " (" + std::to_string(m_selected + 1) + "/" +
                    std::to_string(m_list.size()) + ", rotation " + std::to_string(m_rotation) + ") " +
                    std::to_string(c.money) + " gold";
    const auto goods = [&](std::uint32_t amount, const char* name) {
        if (amount != 0) {
            s += ", " + std::to_string(amount / 32) + " " + name;
        }
    };
    goods(c.tools, "tools");
    goods(c.wood, "wood");
    goods(c.bricks, "bricks");
    goods(c.cannons, "cannons");
    return s;
}

}  // namespace o1602::app
