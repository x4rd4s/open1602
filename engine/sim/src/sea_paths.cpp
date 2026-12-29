// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/sim/sea_paths.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <optional>

#include "o1602/sim/pathfinding.hpp"

namespace o1602::sim {

namespace {

constexpr std::uint8_t kBlocked = 1;
constexpr std::uint8_t kVisited = 4;
constexpr std::uint32_t kStraight = kStepStraight;  // open sea (class 0)
constexpr std::uint32_t kDiagonal = kStepDiagonal;
constexpr std::uint32_t kSoftStraight = 500;  // around a ship lying still (cost class 0x7E)
constexpr std::uint32_t kSoftDiagonal = 711;
constexpr std::uint32_t kDangerStraight = 504;  // near hostile towers (cost class 0x7F)
constexpr std::uint32_t kDangerDiagonal = 716;
constexpr std::uint8_t kClassSoft = 1;
constexpr std::uint8_t kClassDanger = 2;
constexpr std::uint32_t kInfinite = 0xFFFFFFFFU;
/// Longer than the dearest step, so that the ring of buckets never wraps onto waiting cells.
constexpr std::uint32_t kBuckets = 1024;
static_assert(kBuckets >
              std::max({kStraight, kDiagonal, kSoftStraight, kSoftDiagonal, kDangerStraight, kDangerDiagonal}));
/// A cell taken from the buckets with its cost.
struct Open {
    std::uint32_t cost;
    std::uint32_t cell;
};

// Neighbour order of the original's wavefront: the diagonals NW, NE, SW, SE first, then N, S, W, E.
constexpr std::uint8_t kOrder[8] = {7, 1, 5, 3, 0, 4, 6, 2};

}  // namespace

bool sailable_building(const assets::BuildingType& building) noexcept {
    return building.kind == building_kind::kSea;
}

void SeaMap::rebuild(const World& world, const assets::BuildingTable& buildings) {
    m_width = world.width();
    m_height = world.height();
    ++m_revision;
    m_cells.assign(std::size_t{m_width} * m_height, 0);
    for (std::uint32_t y = 0; y < m_height; ++y) {
        for (std::uint32_t x = 0; x < m_width; ++x) {
            m_cells[std::size_t{y} * m_width + x] = world.cell(x, y).island == World::kSea ? 1 : 0;
        }
    }
    for (std::size_t i = 0; i < world.islands().size(); ++i) {
        set_island_cells(world, buildings, static_cast<std::uint16_t>(i), 0, 0,
                         std::numeric_limits<std::int32_t>::max(), std::numeric_limits<std::int32_t>::max());
    }
    m_blocks_x = (m_width + kBlock - 1) / kBlock;
    m_blocks_y = (m_height + kBlock - 1) / kBlock;
    m_region.assign(m_cells.size(), 0);
    m_region_count.assign(std::size_t{m_blocks_x} * m_blocks_y, 0);
    m_region_first.assign(m_region_count.size(), 0);
    m_region_block.clear();
    if (m_blocks_x != 0 && m_blocks_y != 0) {
        label_blocks(0, 0, m_blocks_x - 1, m_blocks_y - 1);
    }
}

void SeaMap::update_island(const World& world, const assets::BuildingTable& buildings, std::uint16_t index) {
    update_island(world, buildings, index, 0, 0, std::numeric_limits<std::int32_t>::max(),
                  std::numeric_limits<std::int32_t>::max());
}

void SeaMap::update_island(const World& world, const assets::BuildingTable& buildings, std::uint16_t index,
                           std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1) {
    if (index >= world.islands().size()) {
        return;
    }
    if (!set_island_cells(world, buildings, index, x0, y0, x1, y1)) {
        return;  // what is built inland leaves the water as it was
    }
    ++m_revision;
    // The blocks the changed tiles lie in get new regions.
    const WorldIsland& island = world.islands()[index];
    const std::int64_t wx0 = std::int64_t{island.x} + std::max(x0, 0);
    const std::int64_t wy0 = std::int64_t{island.y} + std::max(y0, 0);
    const std::int64_t wx1 = std::int64_t{island.x} + std::min<std::int64_t>(x1, std::int64_t{island.map.width()} - 1);
    const std::int64_t wy1 = std::int64_t{island.y} + std::min<std::int64_t>(y1, std::int64_t{island.map.height()} - 1);
    if (wx1 < wx0 || wy1 < wy0 || wx0 >= m_width || wy0 >= m_height) {
        return;
    }
    const auto bx1 = static_cast<std::uint32_t>(std::min<std::int64_t>(wx1, m_width - 1) / kBlock);
    const auto by1 = static_cast<std::uint32_t>(std::min<std::int64_t>(wy1, m_height - 1) / kBlock);
    label_blocks(static_cast<std::uint32_t>(wx0 / kBlock), static_cast<std::uint32_t>(wy0 / kBlock), bx1, by1);
}

bool SeaMap::set_island_cells(const World& world, const assets::BuildingTable& buildings, std::uint16_t index,
                              std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1) {
    bool changed = false;
    const WorldIsland& island = world.islands()[index];
    const IslandMap& map = island.map;
    const auto from_x = static_cast<std::uint32_t>(std::max(x0, 0));
    const auto from_y = static_cast<std::uint32_t>(std::max(y0, 0));
    const std::uint32_t to_x = x1 < 0 ? 0 : std::min(map.width(), static_cast<std::uint32_t>(x1) + 1);
    const std::uint32_t to_y = y1 < 0 ? 0 : std::min(map.height(), static_cast<std::uint32_t>(y1) + 1);
    for (std::uint32_t ly = from_y; ly < to_y; ++ly) {
        for (std::uint32_t lx = from_x; lx < to_x; ++lx) {
            const std::uint32_t wx = island.x + lx;
            const std::uint32_t wy = island.y + ly;
            // A tile another island owns where the rectangles overlap is that island's.
            if (wx >= m_width || wy >= m_height || world.cell(wx, wy).island != index) {
                continue;
            }
            const MapCell& c = map.top(lx, ly);
            const assets::BuildingType* b = c.empty() ? nullptr : buildings.by_sprite(c.sprite);
            const std::uint8_t sea = b != nullptr && sailable_building(*b) ? 1 : 0;
            std::uint8_t& cell = m_cells[std::size_t{wy} * m_width + wx];
            changed = changed || cell != sea;
            cell = sea;
        }
    }
    return changed;
}

void SeaMap::label_blocks(std::uint32_t bx0, std::uint32_t by0, std::uint32_t bx1, std::uint32_t by1) {
    m_region_water.clear();
    bool renumber = false;
    for (std::uint32_t by = by0; by <= by1; ++by) {
        for (std::uint32_t bx = bx0; bx <= bx1; ++bx) {
            const std::uint32_t ox = bx * kBlock;
            const std::uint32_t oy = by * kBlock;
            const std::uint32_t w = std::min<std::uint32_t>(kBlock, m_width - ox);
            const std::uint32_t h = std::min<std::uint32_t>(kBlock, m_height - oy);
            for (std::uint32_t y = 0; y < h; ++y) {
                std::fill_n(m_region.begin() + static_cast<std::ptrdiff_t>(std::size_t{oy + y} * m_width + ox), w,
                            std::uint8_t{0});
            }
            // Four-connected flood fill in scan order: a ship never cuts a corner, so two water
            // tiles touching only diagonally are not joined by that step alone.
            std::uint8_t count = 0;
            for (std::uint32_t y = 0; y < h; ++y) {
                for (std::uint32_t x = 0; x < w; ++x) {
                    const std::size_t at = std::size_t{oy + y} * m_width + ox + x;
                    if (m_cells[at] == 0 || m_region[at] != 0) {
                        continue;
                    }
                    ++count;
                    m_region[at] = count;
                    m_label_stack.clear();
                    m_label_stack.push_back(static_cast<std::uint16_t>(y * kBlock + x));
                    while (!m_label_stack.empty()) {
                        const std::uint32_t p = m_label_stack.back();
                        m_label_stack.pop_back();
                        const std::uint32_t px = p % kBlock;
                        const std::uint32_t py = p / kBlock;
                        const auto visit = [&](std::uint32_t nx, std::uint32_t ny) {
                            const std::size_t n = std::size_t{oy + ny} * m_width + ox + nx;
                            if (m_cells[n] != 0 && m_region[n] == 0) {
                                m_region[n] = count;
                                m_label_stack.push_back(static_cast<std::uint16_t>(ny * kBlock + nx));
                            }
                        };
                        if (px > 0) {
                            visit(px - 1, py);
                        }
                        if (px + 1 < w) {
                            visit(px + 1, py);
                        }
                        if (py > 0) {
                            visit(px, py - 1);
                        }
                        if (py + 1 < h) {
                            visit(px, py + 1);
                        }
                    }
                }
            }
            std::uint8_t& stored = m_region_count[std::size_t{by} * m_blocks_x + bx];
            renumber = renumber || stored != count;
            stored = count;
        }
    }
    if (!renumber && !m_region_block.empty()) {
        return;
    }
    // Regions are numbered block by block; only a changed count moves the numbers.
    m_region_block.clear();
    for (std::uint32_t b = 0; b < m_region_count.size(); ++b) {
        m_region_first[b] = static_cast<std::uint32_t>(m_region_block.size());
        m_region_block.insert(m_region_block.end(), m_region_count[b], b);
    }
}

void SeaMap::join_regions() const {
    if (m_region_water.size() == regions()) {
        return;
    }
    m_region_water.assign(regions(), kNoRegion);
    std::vector<std::uint32_t> open;
    for (std::uint32_t first = 0; first < regions(); ++first) {
        const auto join = [&](std::int32_t x, std::int32_t y) {
            const std::uint32_t r = region(x, y);
            if (r != kNoRegion && m_region_water[r] == kNoRegion) {
                m_region_water[r] = first;
                open.push_back(r);
            }
        };
        if (m_region_water[first] != kNoRegion) {
            continue;
        }
        m_region_water[first] = first;
        open.push_back(first);
        while (!open.empty()) {
            const std::uint32_t r = open.back();
            open.pop_back();
            const std::uint32_t block = m_region_block[r];
            const auto ox = static_cast<std::int32_t>(block % m_blocks_x) * kBlock;
            const auto oy = static_cast<std::int32_t>(block / m_blocks_x) * kBlock;
            // Over the sides of the block only: a ship never cuts a corner.
            const auto across = [&](std::int32_t x, std::int32_t y, std::int32_t nx, std::int32_t ny) {
                if (region(x, y) == r) {
                    join(nx, ny);
                }
            };
            for (std::int32_t i = 0; i < kBlock; ++i) {
                across(ox + i, oy, ox + i, oy - 1);
                across(ox + i, oy + kBlock - 1, ox + i, oy + kBlock);
                across(ox, oy + i, ox - 1, oy + i);
                across(ox + kBlock - 1, oy + i, ox + kBlock, oy + i);
            }
        }
    }
}

std::uint32_t SeaMap::water_at(std::int32_t x, std::int32_t y) const {
    join_regions();
    const std::uint32_t r = region(x, y);
    return r == kNoRegion ? kNoRegion : m_region_water[r];
}

std::uint32_t SeaMap::water_of_ship(std::int32_t x, std::int32_t y) const {
    std::uint32_t own = water_at(x, y);
    // The ship's own tile can lie on land (piers): it leaves over a tile beside it.
    for (std::uint8_t dir = 0; dir < 8 && own == kNoRegion; dir += 2) {
        own = water_at(x + step_x(dir), y + step_y(dir));
    }
    return own;
}

std::optional<std::pair<std::int32_t, std::int32_t>> SeaMap::nearest_reachable(std::int32_t from_x, std::int32_t from_y,
                                                                               std::int32_t x, std::int32_t y) const {
    const std::uint32_t own = water_of_ship(from_x, from_y);
    if (own == kNoRegion) {
        return std::nullopt;
    }
    // Rings around (x, y), until no tile further out can be nearer than the best.
    std::optional<std::pair<std::int32_t, std::int32_t>> best;
    std::pair<std::int64_t, std::int64_t> best_d{};
    const auto look = [&](std::int32_t tx, std::int32_t ty) {
        if (water_at(tx, ty) != own) {
            return;
        }
        const auto square = [](std::int64_t dx, std::int64_t dy) { return dx * dx + dy * dy; };
        const std::pair d{square(tx - x, ty - y), square(tx - from_x, ty - from_y)};
        if (!best || d < best_d) {
            best = std::pair{tx, ty};
            best_d = d;
        }
    };
    const auto furthest = static_cast<std::int32_t>(std::max(m_width, m_height));
    look(x, y);
    for (std::int32_t ring = 1; ring <= furthest && (!best || std::int64_t{ring} * ring <= best_d.first); ++ring) {
        for (std::int32_t i = -ring; i <= ring; ++i) {
            look(x + i, y - ring);
            look(x + i, y + ring);
            look(x - ring, y + i);
            look(x + ring, y + i);
        }
    }
    return best;
}

SeaCourse SeaPlanner::plan(const SeaMap& sea, const SeaPlan& r) {
    SeaCourse course;
    const std::int32_t size = 2 * r.radius + 1;
    if (r.radius <= 0) {
        return course;
    }
    const std::int32_t x0 = r.start_x - r.radius + r.shift_x;
    const std::int32_t y0 = r.start_y - r.radius + r.shift_y;
    // A border of blocked cells goes round the window, so the search needs no bounds checks.
    const std::int32_t stride = size + 2;
    const auto cells = static_cast<std::size_t>(stride) * static_cast<std::size_t>(stride);
    m_cost.assign(cells, kInfinite);
    m_state.assign(cells, kBlocked);
    m_class.assign(cells, 0);
    const auto inside = [&](std::int32_t x, std::int32_t y) {
        return x >= x0 && y >= y0 && x < x0 + size && y < y0 + size;
    };
    const auto at = [&](std::int32_t x, std::int32_t y) {
        return static_cast<std::size_t>(y - y0 + 1) * static_cast<std::size_t>(stride) +
               static_cast<std::size_t>(x - x0 + 1);
    };
    const auto column = [&](std::size_t cell) {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(cell) % static_cast<std::uint32_t>(stride)) - 1 +
               x0;
    };
    const auto row = [&](std::size_t cell) {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(cell) / static_cast<std::uint32_t>(stride)) - 1 +
               y0;
    };
    if (!inside(r.start_x, r.start_y)) {
        return course;
    }
    const std::int32_t world_x1 = std::min(x0 + size, static_cast<std::int32_t>(sea.width()));
    const std::int32_t world_y1 = std::min(y0 + size, static_cast<std::int32_t>(sea.height()));
    for (std::int32_t y = std::max(y0, 0); y < world_y1; ++y) {
        const std::uint8_t* water = sea.row(static_cast<std::uint32_t>(y));
        for (std::int32_t x = std::max(x0, 0); x < world_x1; ++x) {
            m_state[at(x, y)] = water[x] != 0 ? std::uint8_t{0} : kBlocked;
        }
    }
    // Water near hostile towers first; the ships close by are marked over it.
    for (const SeaPlan::Danger& d : r.danger) {
        for (std::int32_t y = std::max(d.y0, y0); y <= std::min(d.y1, y0 + size - 1); ++y) {
            for (std::int32_t x = std::max(d.x0, x0); x <= std::min(d.x1, x0 + size - 1); ++x) {
                m_class[at(x, y)] = kClassDanger;
            }
        }
    }
    // Other ships: 3 x 3 squares, softened after a failure for ships lying still.
    for (const SeaPlan::Obstacle& o : r.ships) {
        if (o.x == r.start_x && o.y == r.start_y) {
            continue;
        }
        const bool soft = r.soft_ships && !o.moving;
        for (std::int32_t dy = -1; dy <= 1; ++dy) {
            for (std::int32_t dx = -1; dx <= 1; ++dx) {
                const std::int32_t x = o.x + dx;
                const std::int32_t y = o.y + dy;
                if (!inside(x, y)) {
                    continue;
                }
                if (!soft || (dx == 0 && dy == 0)) {
                    m_state[at(x, y)] = kBlocked;
                } else {
                    m_class[at(x, y)] = kClassSoft;
                }
            }
        }
    }
    const std::size_t start = at(r.start_x, r.start_y);
    m_state[start] = 0;  // the ship's own tile is always open
    if (r.goal && r.goal(r.start_x, r.start_y)) {
        course.reached_goal = true;
        course.end_x = r.start_x;
        course.end_y = r.start_y;
        return course;
    }

    // Dijkstra over a ring of buckets; ties in insertion order.
    m_buckets.resize(kBuckets);
    for (std::vector<std::uint32_t>& bucket : m_buckets) {
        bucket.clear();
    }
    std::uint32_t current = 0;  // cost of the bucket being emptied
    std::size_t next = 0;       // first cell of that bucket not taken yet
    std::size_t waiting = 0;    // cells in all buckets not taken yet
    const auto push = [&](std::uint32_t cost, std::size_t cell) {
        m_buckets[cost % kBuckets].push_back(static_cast<std::uint32_t>(cell));
        ++waiting;
    };
    const auto pop = [&]() {
        std::vector<std::uint32_t>* bucket = &m_buckets[current % kBuckets];
        while (next == bucket->size()) {
            bucket->clear();
            next = 0;
            ++current;
            bucket = &m_buckets[current % kBuckets];
        }
        --waiting;
        return Open{current, (*bucket)[next++]};
    };
    m_cost[start] = 0;
    push(0, start);
    std::optional<std::size_t> goal;
    std::optional<std::size_t> edge;  // best visited cell on the window edge towards the aim point
    std::int32_t edge_distance = sea_distance(r.aim_x - r.start_x, r.aim_y - r.start_y);
    const bool aim_outside = !inside(r.aim_x, r.aim_y);
    // To an aim beyond the window the leg ends on the cell furthest along the route, the cheapest one
    // of those: known beforehand how far the route gets in the window, the search ends there instead
    // of going over all the water in it.
    const bool routed = aim_outside && r.guided && plan_route(sea, r);
    std::uint32_t furthest = 1;  // the start's own region is no progress
    const auto route_step = [&](std::int32_t x, std::int32_t y) {
        const std::uint32_t region = sea.region(x, y);  // none where the ship's own tile lies on land (piers)
        return region != SeaMap::kNoRegion ? m_route_step[region] : 0U;
    };
    for (std::int32_t y = std::max(y0, 0); routed && y < world_y1; ++y) {
        for (std::int32_t x = std::max(x0, 0); x < world_x1; ++x) {
            furthest = std::max(furthest, route_step(x, y));
        }
    }
    std::optional<std::size_t> leg;
    while (waiting != 0) {
        const Open n = pop();
        if ((m_state[n.cell] & kVisited) != 0) {
            continue;
        }
        if (leg && n.cost > m_cost[*leg]) {
            break;
        }
        m_state[n.cell] |= kVisited;
        const std::int32_t cx = column(n.cell);
        const std::int32_t cy = row(n.cell);
        if (n.cell != start && r.goal && r.goal(cx, cy)) {
            goal = n.cell;
            break;
        }
        if (furthest > 1 && route_step(cx, cy) == furthest && (!leg || n.cell < *leg)) {
            leg = n.cell;
        }
        if (aim_outside && (cx == x0 || cy == y0 || cx == x0 + size - 1 || cy == y0 + size - 1)) {
            const std::int32_t d = sea_distance(r.aim_x - cx, r.aim_y - cy);
            if (d < edge_distance) {
                edge_distance = d;
                edge = n.cell;
            }
        }
        for (const std::uint8_t dir : kOrder) {
            const std::size_t nc = at(cx + step_x(dir), cy + step_y(dir));
            if ((m_state[nc] & (kBlocked | kVisited)) != 0) {
                continue;
            }
            const bool diagonal = (dir & 1U) != 0;
            if (diagonal) {
                // No cut corners: both straight neighbours must be open.
                if ((m_state[at(cx + step_x(dir), cy)] & kBlocked) != 0 ||
                    (m_state[at(cx, cy + step_y(dir))] & kBlocked) != 0) {
                    continue;
                }
            }
            // The cost is that of the tile left (as the land search).
            std::uint32_t step = diagonal ? kDiagonal : kStraight;
            if (m_class[n.cell] == kClassSoft) {
                step = diagonal ? kSoftDiagonal : kSoftStraight;
            } else if (m_class[n.cell] == kClassDanger) {
                step = diagonal ? kDangerDiagonal : kDangerStraight;
            }
            const std::uint32_t cost = n.cost + step;
            if (cost < m_cost[nc]) {
                m_cost[nc] = cost;
                m_state[nc] = static_cast<std::uint8_t>((m_state[nc] & 0x0FU) | ((dir + 1U) << 4U));
                push(cost, nc);
            }
        }
    }
    std::optional<std::size_t> end = goal ? goal : leg ? leg : edge;
    if (!goal && !leg && r.guided && (routed || plan_route(sea, r))) {
        // The leg ends on the visited cell furthest along the route, the cheapest one of those.
        std::uint32_t best_step = 1;  // the start's own region is no progress
        std::uint32_t best_cost = kInfinite;
        std::optional<std::size_t> best;
        for (std::int32_t y = y0; y < y0 + size; ++y) {
            for (std::int32_t x = x0; x < x0 + size; ++x) {
                const std::size_t c = at(x, y);
                if ((m_state[c] & kVisited) == 0) {
                    continue;
                }
                const std::uint32_t step = route_step(x, y);
                if (step > best_step || (step == best_step && step > 1 && m_cost[c] < best_cost)) {
                    best_step = step;
                    best_cost = m_cost[c];
                    best = c;
                }
            }
        }
        if (best) {
            end = best;
        }
    }
    clear_route();
    if (!end) {
        return course;
    }
    course.reached_goal = goal.has_value();
    // Walk back from the end to the start, then emit runs from the start side.
    std::vector<std::uint8_t> dirs;
    std::size_t cell = *end;
    while (cell != start) {
        const std::uint8_t from = static_cast<std::uint8_t>(m_state[cell] >> 4U);
        if (from == 0) {
            return SeaCourse{};  // cannot happen: every visited cell but the start has a parent
        }
        const auto dir = static_cast<std::uint8_t>(from - 1U);
        dirs.push_back(dir);
        cell = at(column(cell) - step_x(dir), row(cell) - step_y(dir));
    }
    std::reverse(dirs.begin(), dirs.end());
    std::int32_t x = r.start_x;
    std::int32_t y = r.start_y;
    std::size_t i = 0;
    while (i < dirs.size() && course.path.size() < kMaxRuns) {
        const std::uint8_t dir = dirs[i];
        const std::uint8_t cls = m_class[at(x, y)];
        std::uint8_t n = 0;
        // A run: same direction and cost class, at most two tiles.
        while (i < dirs.size() && dirs[i] == dir && n < kMaxRunTiles && m_class[at(x, y)] == cls) {
            x += step_x(dir);
            y += step_y(dir);
            ++n;
            ++i;
        }
        course.path.push_back(path_code(dir, n));
    }
    if (i < dirs.size()) {
        course.reached_goal = false;  // truncated: the ship plans again at the end
    }
    course.end_x = x;
    course.end_y = y;
    return course;
}

bool SeaPlanner::plan_route(const SeaMap& sea, const SeaPlan& r) {
    const std::uint32_t start = sea.region(r.start_x, r.start_y);
    const std::uint32_t total = sea.regions();
    if (start == SeaMap::kNoRegion || sea.blocks_x() == 0 || sea.blocks_y() == 0) {
        return false;
    }
    if (m_route_cost.size() != total) {
        m_route_cost.assign(total, 0);
        m_route_from.assign(total, 0);
        m_route_stamp.assign(total, 0);
        m_route_goal.assign(total, 0);
        m_route_step.assign(total, 0);
        m_route_search = 0;
    }
    if (++m_route_search == 0) {
        std::fill(m_route_stamp.begin(), m_route_stamp.end(), 0U);
        std::fill(m_route_goal.begin(), m_route_goal.end(), 0U);
        m_route_search = 1;
    }
    const std::uint32_t search = m_route_search;
    constexpr std::int32_t kB = SeaMap::kBlock;
    const auto bxs = static_cast<std::int32_t>(sea.blocks_x());
    const auto bys = static_cast<std::int32_t>(sea.blocks_y());
    const auto block_of = [](std::int32_t v) { return v >= 0 ? v / kB : -((-v + kB - 1) / kB); };
    const std::int32_t aim_bx = block_of(r.aim_x);
    const std::int32_t aim_by = block_of(r.aim_y);

    // Goals: the regions of the blocks around the aim point holding a goal tile; if none does,
    // all regions there (the target may need a closer look once it is in the window).
    bool any_goal = false;
    for (int pass = 0; pass < 2 && !any_goal; ++pass) {
        for (std::int32_t by = std::max(aim_by - 1, 0); by <= std::min(aim_by + 1, bys - 1); ++by) {
            for (std::int32_t bx = std::max(aim_bx - 1, 0); bx <= std::min(aim_bx + 1, bxs - 1); ++bx) {
                for (std::int32_t y = by * kB; y < (by + 1) * kB; ++y) {
                    for (std::int32_t x = bx * kB; x < (bx + 1) * kB; ++x) {
                        const std::uint32_t region = sea.region(x, y);
                        if (region == SeaMap::kNoRegion || m_route_goal[region] == search) {
                            continue;
                        }
                        if (pass == 1 || (r.goal && r.goal(x, y))) {
                            m_route_goal[region] = search;
                            any_goal = true;
                        }
                    }
                }
            }
        }
    }
    if (!any_goal) {
        return false;
    }

    // A* over the regions; a step to a neighbouring block costs as much as 16 tiles of open sea
    // that way, the estimate is the same distance to the aim's block. Ties in insertion order.
    const auto estimate = [&](std::uint32_t block) {
        const std::int32_t dx = std::abs(static_cast<std::int32_t>(block % sea.blocks_x()) - aim_bx);
        const std::int32_t dy = std::abs(static_cast<std::int32_t>(block / sea.blocks_x()) - aim_by);
        const auto lo = static_cast<std::uint32_t>(std::min(dx, dy));
        const auto hi = static_cast<std::uint32_t>(std::max(dx, dy));
        return static_cast<std::uint32_t>(kB) * (kStraight * (hi - lo) + kDiagonal * lo);
    };
    const auto later = [](const Node& a, const Node& b) { return a.cost != b.cost ? a.cost > b.cost : a.seq > b.seq; };
    m_route_heap.clear();
    std::uint32_t seq = 0;
    const auto reach = [&](std::uint32_t region, std::uint32_t from, std::uint32_t cost) {
        if (m_route_stamp[region] == search && m_route_cost[region] <= cost) {
            return;
        }
        m_route_stamp[region] = search;
        m_route_cost[region] = cost;
        m_route_from[region] = from;
        m_route_heap.push_back(Node{cost + estimate(sea.region_block(region)), seq++, region});
        std::push_heap(m_route_heap.begin(), m_route_heap.end(), later);
    };
    reach(start, start, 0);
    std::optional<std::uint32_t> found;
    while (!m_route_heap.empty()) {
        std::pop_heap(m_route_heap.begin(), m_route_heap.end(), later);
        const Node n = m_route_heap.back();
        m_route_heap.pop_back();
        const std::uint32_t region = n.cell;
        const std::uint32_t g = m_route_cost[region];
        if (n.cost != g + estimate(sea.region_block(region))) {
            continue;  // a cheaper way was found after this entry
        }
        if (m_route_goal[region] == search) {
            found = region;
            break;
        }
        const std::uint32_t block = sea.region_block(region);
        const auto bx = static_cast<std::int32_t>(block % sea.blocks_x());
        const auto by = static_cast<std::int32_t>(block / sea.blocks_x());
        const std::int32_t ox = bx * kB;
        const std::int32_t oy = by * kB;
        const std::int32_t ex = std::min(ox + kB, static_cast<std::int32_t>(sea.width())) - 1;  // last tile
        const std::int32_t ey = std::min(oy + kB, static_cast<std::int32_t>(sea.height())) - 1;
        const std::uint32_t straight = g + static_cast<std::uint32_t>(kB) * kStraight;
        const std::uint32_t diagonal = g + static_cast<std::uint32_t>(kB) * kDiagonal;
        // Across the four sides: a tile of this region next to water of the neighbouring block.
        const auto across = [&](std::int32_t x, std::int32_t y, std::int32_t nx, std::int32_t ny) {
            if (sea.region(x, y) == region) {
                const std::uint32_t next = sea.region(nx, ny);
                if (next != SeaMap::kNoRegion) {
                    reach(next, region, straight);
                }
            }
        };
        for (std::int32_t x = ox; x <= ex; ++x) {
            across(x, oy, x, oy - 1);
            across(x, ey, x, ey + 1);
        }
        for (std::int32_t y = oy; y <= ey; ++y) {
            across(ox, y, ox - 1, y);
            across(ex, y, ex + 1, y);
        }
        // Over the four corners, without cutting one.
        const std::int32_t cx[2] = {ox, ex};
        const std::int32_t cy[2] = {oy, ey};
        for (int i = 0; i < 4; ++i) {
            const std::int32_t x = cx[i & 1];
            const std::int32_t y = cy[i >> 1];
            const std::int32_t dx = (i & 1) != 0 ? 1 : -1;
            const std::int32_t dy = (i >> 1) != 0 ? 1 : -1;
            if (sea.region(x, y) != region || !sea.sailable(x + dx, y) || !sea.sailable(x, y + dy)) {
                continue;
            }
            const std::uint32_t next = sea.region(x + dx, y + dy);
            if (next != SeaMap::kNoRegion) {
                reach(next, region, diagonal);
            }
        }
    }
    if (!found) {
        return false;
    }
    m_route.clear();
    for (std::uint32_t region = *found;; region = m_route_from[region]) {
        m_route.push_back(region);
        if (region == start) {
            break;
        }
    }
    std::reverse(m_route.begin(), m_route.end());
    for (std::size_t i = 0; i < m_route.size(); ++i) {
        m_route_step[m_route[i]] = static_cast<std::uint32_t>(i + 1);
    }
    return true;
}

void SeaPlanner::clear_route() {
    for (const std::uint32_t region : m_route) {
        m_route_step[region] = 0;
    }
    m_route.clear();
}

}  // namespace o1602::sim
