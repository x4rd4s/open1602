// SPDX-License-Identifier: GPL-3.0-or-later
#include "nearest_path.hpp"

#include <array>
#include <cstddef>

#include "o1602/sim/game_data.hpp"

namespace o1602::app {

namespace {

/// The rounds of sim::drag_path()'s search.
constexpr std::uint32_t kMaxSteps = 257;

/// The tile closest to `to` that sim::drag_path() reaches from `from`, by the same rules.
sim::TilePos nearest_reached(const sim::IslandMap& map, const assets::BuildingTable& buildings, sim::DragLine line,
                             sim::TilePos from, sim::TilePos to) {
    const auto building = [&](std::int32_t x, std::int32_t y) -> const assets::BuildingType* {
        if (!map.contains(x, y)) {
            return nullptr;
        }
        const sim::MapCell& c = map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
        return c.empty() ? nullptr : buildings.by_sprite(c.sprite);
    };
    const auto city = map.top(static_cast<std::uint32_t>(from.x), static_cast<std::uint32_t>(from.y)).city;
    const auto passable = [&](std::int32_t x, std::int32_t y) {
        const assets::BuildingType* b = building(x, y);
        if (b == nullptr) {
            return false;
        }
        const sim::MapCell& c = map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
        return c.city == city && sim::drag_passable(line, b->kind, c.sprite == b->gfx + (b->size_x * b->size_y) / 2);
    };
    const auto water = [&](std::int32_t x, std::int32_t y) {
        const assets::BuildingType* b = building(x, y);
        return b != nullptr && (b->kind == sim::kind::kRiver || b->kind == sim::kind::kRiverCorner ||
                                b->kind == sim::kind::kRiverMouth || b->kind == sim::kind::kBridge);
    };
    // A road crosses a river only straight.
    const auto along_river = [&](std::int32_t x, std::int32_t y, bool step_x) {
        const assets::BuildingType* b = building(x, y);
        if (line != sim::DragLine::Road || b == nullptr || b->kind != sim::kind::kRiver) {
            return false;
        }
        const bool flows_x = water(x - 1, y) || water(x + 1, y);
        const bool flows_y = water(x, y - 1) || water(x, y + 1);
        return step_x ? flows_x && !flows_y : flows_y && !flows_x;
    };

    const auto w = static_cast<std::int32_t>(map.width());
    const auto h = static_cast<std::int32_t>(map.height());
    std::vector<bool> reached(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    const auto at = [w](sim::TilePos p) {
        return static_cast<std::size_t>(p.y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(p.x);
    };
    reached[at(from)] = true;
    std::vector<sim::TilePos> layer{from};
    std::vector<sim::TilePos> next;
    for (std::uint32_t round = 0; round < kMaxSteps && !layer.empty(); ++round) {
        next.clear();
        for (const sim::TilePos p : layer) {
            constexpr std::array<sim::TilePos, 4> kSteps{{{0, -1}, {0, 1}, {-1, 0}, {1, 0}}};
            for (const sim::TilePos d : kSteps) {
                const sim::TilePos q{p.x + d.x, p.y + d.y};
                if (passable(q.x, q.y) && !reached[at(q)] && !along_river(p.x, p.y, d.x != 0) &&
                    !along_river(q.x, q.y, d.x != 0)) {
                    reached[at(q)] = true;
                    next.push_back(q);
                }
            }
        }
        layer.swap(next);
    }

    const auto distance = [to](sim::TilePos p) {
        const std::int64_t dx = p.x - to.x;
        const std::int64_t dy = p.y - to.y;
        return dx * dx + dy * dy;
    };
    sim::TilePos best = from;
    for (std::int32_t y = 0; y < h; ++y) {
        for (std::int32_t x = 0; x < w; ++x) {
            if (const sim::TilePos p{x, y}; reached[at(p)] && distance(p) < distance(best)) {
                best = p;
            }
        }
    }
    return best;
}

}  // namespace

std::vector<sim::DragStep> nearest_drag_path(const sim::World& world, const assets::BuildingTable& buildings,
                                             std::uint16_t island, sim::DragLine line, sim::TilePos from,
                                             sim::TilePos to, std::uint8_t rotation) {
    std::vector<sim::DragStep> path = sim::drag_path(world, buildings, island, line, from, to, rotation);
    if (path.size() > 1 || from == to || island >= world.islands().size()) {
        return path;
    }
    const sim::IslandMap& map = world.islands()[island].map;
    if (!map.contains(from.x, from.y) || !map.contains(to.x, to.y)) {
        return path;
    }
    return sim::drag_path(world, buildings, island, line, from, nearest_reached(map, buildings, line, from, to),
                          rotation);
}

}  // namespace o1602::app
