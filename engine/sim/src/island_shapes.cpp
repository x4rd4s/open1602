// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/sim/island_shapes.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "o1602/sim/random.hpp"

namespace o1602::sim::shapes {

namespace {

// Directions 0..7: N, NE, E, SE, S, SW, W, NW; north is the top (smaller y).
constexpr std::array<int, 8> kDirX = {0, 1, 1, 1, 0, -1, -1, -1};
constexpr std::array<int, 8> kDirY = {-1, -1, 0, 1, 1, 1, 0, -1};

constexpr bool has(std::uint8_t neighbours, int dir) noexcept {
    return ((neighbours >> (dir & 7)) & 1U) != 0;
}

// Land never comes closer to the edge than this, so the surf and a tile of open sea fit around it.
constexpr int kMargin = 2;
// Attempts at a shape before the plain fallback.
constexpr std::uint32_t kAttempts = 12;
constexpr std::uint32_t kSmoothRounds = 64;

/// A grid of land (1) and sea (0); outside is sea.
class LandMap {
public:
    LandMap(int width, int height) : m_width(width), m_height(height), m_cells(cell_count(width, height), 0) {}

    [[nodiscard]] int width() const noexcept { return m_width; }
    [[nodiscard]] int height() const noexcept { return m_height; }
    [[nodiscard]] bool inside(int x, int y) const noexcept { return x >= 0 && y >= 0 && x < m_width && y < m_height; }
    [[nodiscard]] bool land(int x, int y) const noexcept { return inside(x, y) && m_cells[index(x, y)] != 0; }
    void set(int x, int y, bool land) noexcept {
        if (inside(x, y)) {
            m_cells[index(x, y)] = land ? 1 : 0;
        }
    }
    [[nodiscard]] std::uint8_t neighbours(int x, int y) const noexcept {
        std::uint8_t mask = 0;
        if (x > 0 && y > 0 && x + 1 < m_width && y + 1 < m_height) {
            // Inside, where nearly all tiles lie, without a look at the bounds for each.
            const std::uint8_t* at = &m_cells[index(x, y)];
            const std::ptrdiff_t w = m_width;
            return static_cast<std::uint8_t>(at[-w] | (at[1 - w] << 1) | (at[1] << 2) | (at[w + 1] << 3) |
                                             (at[w] << 4) | (at[w - 1] << 5) | (at[-1] << 6) | (at[-w - 1] << 7));
        }
        for (int d = 0; d < 8; ++d) {
            if (land(x + kDirX[static_cast<std::size_t>(d)], y + kDirY[static_cast<std::size_t>(d)])) {
                mask = static_cast<std::uint8_t>(mask | (1U << d));
            }
        }
        return mask;
    }
    [[nodiscard]] std::size_t land_count() const noexcept {
        return static_cast<std::size_t>(std::count(m_cells.begin(), m_cells.end(), std::uint8_t{1}));
    }

private:
    static std::size_t cell_count(int width, int height) noexcept {
        return static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    }
    [[nodiscard]] std::size_t index(int x, int y) const noexcept {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(m_width) + static_cast<std::size_t>(x);
    }

    int m_width;
    int m_height;
    std::vector<std::uint8_t> m_cells;
};

/// Value noise: random values on a coarse lattice, blended in between; 0..1023.
class Noise {
public:
    Noise(Random& random, int width, int height, int spacing)
        : m_spacing(spacing), m_columns(width / spacing + 2), m_rows(height / spacing + 2) {
        m_values.resize(static_cast<std::size_t>(m_columns) * static_cast<std::size_t>(m_rows));
        for (int& v : m_values) {
            v = static_cast<int>(random.below(1024));
        }
    }

    [[nodiscard]] int at(int x, int y) const noexcept {
        const int cx = x / m_spacing;
        const int cy = y / m_spacing;
        const int fx = x % m_spacing;
        const int fy = y % m_spacing;
        const int top = lerp(value(cx, cy), value(cx + 1, cy), fx);
        const int bottom = lerp(value(cx, cy + 1), value(cx + 1, cy + 1), fx);
        return lerp(top, bottom, fy);
    }

private:
    [[nodiscard]] int value(int cx, int cy) const noexcept {
        return m_values[static_cast<std::size_t>(cy) * static_cast<std::size_t>(m_columns) +
                        static_cast<std::size_t>(cx)];
    }
    [[nodiscard]] int lerp(int a, int b, int f) const noexcept { return a + (b - a) * f / m_spacing; }

    int m_spacing;
    int m_columns;
    int m_rows;
    std::vector<int> m_values;
};

// The sea's depth bands: land and surf, light, middle, dark.
constexpr int kShore = 0;
constexpr int kLight = 1;
constexpr int kMiddle = 2;
constexpr int kDark = 3;

/// The depth band of every tile: by its distance to the land (Chebyshev, as the templates' bands
/// run): 1 the surf, 2 light, 3 and 4 middle, from 5 dark, each border moved by a tile here and
/// there by coarse noise; never dark next to the surf.
std::vector<std::uint8_t> sea_depth(const LandMap& map, Random& random) {
    const int w = map.width();
    const int h = map.height();
    constexpr int kFar = 8;
    std::vector<std::uint8_t> distance(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), kFar);
    std::vector<std::pair<int, int>> wave;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (map.land(x, y)) {
                distance[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)] = 0;
                if (map.neighbours(x, y) != 0xFF) {
                    wave.emplace_back(x, y);  // only the coast has sea to reach
                }
            }
        }
    }
    for (int d = 1; d < kFar && !wave.empty(); ++d) {
        std::vector<std::pair<int, int>> next;
        for (const auto& [x, y] : wave) {
            for (std::size_t k = 0; k < kDirX.size(); ++k) {
                const int nx = x + kDirX[k];
                const int ny = y + kDirY[k];
                if (!map.inside(nx, ny)) {
                    continue;
                }
                auto& v =
                    distance[static_cast<std::size_t>(ny) * static_cast<std::size_t>(w) + static_cast<std::size_t>(nx)];
                if (v > d) {
                    v = static_cast<std::uint8_t>(d);
                    next.emplace_back(nx, ny);
                }
            }
        }
        wave = std::move(next);
    }
    const Noise wobble(random, w, h, 5);
    std::vector<std::uint8_t> band(distance.size(), kShore);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::size_t i =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
            const int d = distance[i];
            if (d <= 1) {
                continue;
            }
            const int v = wobble.at(x, y);
            // Towards the rectangle's edge the sea deepens, so that the bands end in the dark open
            // sea around the island and not in a straight line along the edge.
            const int rim = std::min({x, y, w - 1 - x, h - 1 - y});
            const int level = std::max(d + (v < 340 ? -1 : v > 683 ? 1 : 0), 5 - 2 * rim);
            int b = level <= 2 ? kLight : level <= 4 ? kMiddle : kDark;
            if (d == 2) {
                b = rim > 0 ? kLight : kMiddle;  // the surf's outer edge is light water
            } else if (d == 3) {
                b = std::min(b, kMiddle);  // never dark next to light water
            }
            band[i] = static_cast<std::uint8_t>(b);
        }
    }
    return band;
}

template <std::size_t N>
std::uint32_t pick(Random& random, const std::array<std::uint32_t, N>& ids) {
    return ids[random.below(static_cast<std::uint32_t>(N))];
}

/// One of `ids` drawn by its weight; 0 when all weights are 0.
std::uint32_t weighted(Random& random, std::span<const ids::WeightedId> ids) {
    std::uint32_t total = 0;
    for (const auto& w : ids) {
        total += w.weight;
    }
    if (total == 0) {
        return 0;
    }
    std::uint32_t roll = random.below(total);
    for (const auto& w : ids) {
        if (roll < w.weight) {
            return w.id;
        }
        roll -= w.weight;
    }
    return 0;
}

/// Calls `lay(k, id)` for the positions k = 0 .. count-1, the driest first, with the kinds of
/// `kinds` (from the least to the most dry) in bands from the driest kind out, each band as long
/// as its weight's share of `count`.
template <std::size_t N, class Lay>
void lay_bands(const std::array<ids::WeightedId, N>& kinds, std::size_t count, Lay&& lay) {
    std::uint64_t total = 0;
    for (const auto& g : kinds) {
        total += g.weight;
    }
    if (total == 0) {
        return;
    }
    std::size_t kind = N;       // from the driest kind
    std::uint64_t reached = 0;  // weight of the kinds laid so far, times `count`
    for (std::size_t k = 0; k < count; ++k) {
        // The next kind once this one's share is laid.
        while (kind > 1 &&
               (kinds[kind - 1].weight == 0 ||
                static_cast<std::uint64_t>(k) * total >= reached + std::uint64_t{kinds[kind - 1].weight} * count)) {
            reached += std::uint64_t{kinds[kind - 1].weight} * count;
            --kind;
        }
        lay(k, kinds[kind - 1].id);
    }
}

/// The ground on the tiles `open` (indexes into `cover`, a map `width` tiles wide): the meadows
/// of the climate mixed tile by tile as its templates mix them, and dry land in patches about the
/// size of the forest's (`patch`), as much of it as the climate's templates have. A patch is
/// drier towards its heart, its bands frayed tile by tile; in the south its heart is desert. The
/// marks (cacti, stones, rocks, bones) lie on the dry land as single tiles.
void lay_ground(std::vector<std::uint32_t>& cover, std::span<const std::size_t> open, int width, int height,
                std::uint8_t climate, int patch, Random& random) {
    const ids::DryLand& dry = ids::dry_land(climate);
    const Noise noise(random, width, height, patch);
    const Noise fray(random, width, height, std::max(2, patch / 3));
    // Every tile of ground by its dryness, the driest first.
    std::vector<std::pair<int, std::size_t>> tiles;
    tiles.reserve(open.size());
    for (const std::size_t i : open) {
        const int x = static_cast<int>(i % static_cast<std::size_t>(width));
        const int y = static_cast<int>(i / static_cast<std::size_t>(width));
        tiles.emplace_back((2 * noise.at(x, y) + fray.at(x, y)) / 3, i);
    }
    const auto driest_first = [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    };
    std::sort(tiles.begin(), tiles.end(), driest_first);
    // Meadow beyond the dry land, which the driest `dry_count` tiles are (before the shift below,
    // so that its share stays the templates').
    const std::size_t dry_count = tiles.size() * dry.share / 1000;
    // A random shift of a few steps of the noise frays the edges of the heart and of the bands of
    // dry grass about it, so that the kinds mix where they meet, as on the templates.
    constexpr int kJitter = 64;
    const auto dry_end = tiles.begin() + static_cast<std::ptrdiff_t>(dry_count);
    for (auto it = tiles.begin(); it != dry_end; ++it) {
        it->first += static_cast<int>(random.below(2 * kJitter + 1)) - kJitter;
    }
    std::sort(tiles.begin(), dry_end, driest_first);
    const bool has_floor = std::any_of(dry.floor.begin(), dry.floor.end(), [](const auto& f) { return f.weight > 0; });
    const std::size_t heart = has_floor ? dry_count * dry.heart / 1000 : 0;
    // The heart: desert floor, the driest kind innermost; one tile in three keeps the driest grass,
    // so that the heart is ragged and never a block of sand.
    const auto driest_grass = dry.grass.back().id;
    lay_bands(dry.floor, heart, [&](std::size_t k, std::uint32_t id) {
        cover[tiles[k].second] = random.below(3) == 0 ? driest_grass : id;
    });
    // The dry grass about it, the driest kinds nearest the heart, and the marks on it.
    lay_bands(dry.grass, dry_count - heart, [&](std::size_t k, std::uint32_t id) {
        const std::uint32_t mark = random.below(1000) < dry.marks ? weighted(random, dry.scattered) : 0;
        cover[tiles[heart + k].second] = mark != 0 ? mark : id;
    });
    // Meadow everywhere else.
    const std::span<const ids::WeightedId> meadow = ids::meadow(climate);
    for (auto it = dry_end; it != tiles.end(); ++it) {
        cover[it->second] = weighted(random, meadow);
    }
}

/// Keeps the largest piece of land (connected through the four sides) and fills the lakes.
void one_island(LandMap& map) {
    const int w = map.width();
    const int h = map.height();
    std::vector<int> piece(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), -1);
    const auto at = [w](int x, int y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
    };
    // Flood fill of everything of one kind from a tile; returns the tiles.
    const auto flood = [&](int sx, int sy, bool land, int label) {
        std::vector<std::pair<int, int>> stack{{sx, sy}};
        std::size_t count = 0;
        piece[at(sx, sy)] = label;
        while (!stack.empty()) {
            const auto [x, y] = stack.back();
            stack.pop_back();
            ++count;
            for (int d = 0; d < 8; d += 2) {
                const int nx = x + kDirX[static_cast<std::size_t>(d)];
                const int ny = y + kDirY[static_cast<std::size_t>(d)];
                if (map.inside(nx, ny) && piece[at(nx, ny)] == -1 && map.land(nx, ny) == land) {
                    piece[at(nx, ny)] = label;
                    stack.emplace_back(nx, ny);
                }
            }
        }
        return count;
    };
    int best = -1;
    std::size_t best_count = 0;
    int label = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (map.land(x, y) && piece[at(x, y)] == -1) {
                const std::size_t count = flood(x, y, true, label);
                if (count > best_count) {
                    best_count = count;
                    best = label;
                }
                ++label;
            }
        }
    }
    // The sea reaching the edge stays sea, every other water and land but the best piece flips.
    const int sea = label;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if ((x == 0 || y == 0 || x == w - 1 || y == h - 1) && !map.land(x, y) && piece[at(x, y)] == -1) {
                flood(x, y, false, sea);
            }
        }
    }
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            map.set(x, y, piece[at(x, y)] != sea && (piece[at(x, y)] == best || !map.land(x, y)));
        }
    }
}

/// Blocks of land sticking out alone become sea, notches of one block in the coast land.
void round_off(LandMap& blocks) {
    for (std::uint32_t round = 0; round < 8; ++round) {
        std::vector<std::pair<int, int>> flip;
        for (int y = 0; y < blocks.height(); ++y) {
            for (int x = 0; x < blocks.width(); ++x) {
                int sides = 0;
                for (int d = 0; d < 8; d += 2) {
                    sides += blocks.land(x + kDirX[static_cast<std::size_t>(d)], y + kDirY[static_cast<std::size_t>(d)])
                                 ? 1
                                 : 0;
                }
                if (blocks.land(x, y) ? sides <= 1 : sides >= 3) {
                    flip.emplace_back(x, y);
                }
            }
        }
        if (flip.empty()) {
            return;
        }
        for (const auto& [x, y] : flip) {
            blocks.set(x, y, !blocks.land(x, y));
        }
    }
}

/// Land touching other land only at a corner of a block, filled in.
void close_corners(LandMap& blocks) {
    for (bool changed = true; changed;) {
        changed = false;
        for (int y = 0; y + 1 < blocks.height(); ++y) {
            for (int x = 0; x + 1 < blocks.width(); ++x) {
                const bool a = blocks.land(x, y);
                const bool b = blocks.land(x + 1, y);
                const bool c = blocks.land(x, y + 1);
                const bool d = blocks.land(x + 1, y + 1);
                if (a == d && b == c && a != b) {
                    blocks.set(x, y, true);
                    blocks.set(x + 1, y, true);
                    blocks.set(x, y + 1, true);
                    blocks.set(x + 1, y + 1, true);
                    changed = true;
                }
            }
        }
    }
}

/// A rectangle of tiles: x0 <= x < x1, y0 <= y < y1.
struct Area {
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;

    [[nodiscard]] bool empty() const noexcept { return x0 >= x1 || y0 >= y1; }
    /// Grown by `by` tiles on every side, within the map.
    [[nodiscard]] Area grown(int by, const LandMap& map) const noexcept {
        return Area{std::max(0, x0 - by), std::max(0, y0 - by), std::min(map.width(), x1 + by),
                    std::min(map.height(), y1 + by)};
    }
    void add(int x, int y) noexcept {
        if (empty()) {
            *this = Area{x, y, x + 1, y + 1};
            return;
        }
        x0 = std::min(x0, x);
        y0 = std::min(y0, y);
        x1 = std::max(x1, x + 1);
        y1 = std::max(y1, y + 1);
    }
};

/// The tiles of a LandMap that changed: to undo them, and where they lie.
struct Changes {
    std::vector<std::pair<int, int>> tiles;  ///< each one changed: undone by turning it back
    Area area;                               ///< around all of them

    void set(LandMap& map, int x, int y, bool land) {
        if (map.inside(x, y) && map.land(x, y) != land) {
            map.set(x, y, land);
            tiles.emplace_back(x, y);
            area.add(x, y);
        }
    }
    /// The map as before the first change.
    void undo(LandMap& map) {
        for (auto it = tiles.rbegin(); it != tiles.rend(); ++it) {
            map.set(it->first, it->second, !map.land(it->first, it->second));
        }
        clear();
    }
    void clear() {
        tiles.clear();
        area = Area{};
    }
};

/// What a round of smooth() changes about the tile at (x, y). It depends on the tile and its eight
/// neighbours alone; `to_land` gets only sea tiles, `to_sea` only land tiles.
void smooth_tile(const LandMap& map, int x, int y, std::vector<std::pair<int, int>>& to_land,
                 std::vector<std::pair<int, int>>& to_sea) {
    const bool land = map.land(x, y);
    const bool edge = x < kMargin || y < kMargin || x >= map.width() - kMargin || y >= map.height() - kMargin;
    if (land && edge) {
        to_sea.emplace_back(x, y);
        return;
    }
    const std::uint8_t n = map.neighbours(x, y);
    if (coast_tile(land, n)) {
        return;
    }
    if (!land) {
        to_land.emplace_back(x, y);
    } else if (has(n, 0) && has(n, 2) && has(n, 4) && has(n, 6)) {
        for (int d = 1; d < 8; d += 2) {
            if (!has(n, d)) {
                to_land.emplace_back(x + kDirX[static_cast<std::size_t>(d)], y + kDirY[static_cast<std::size_t>(d)]);
            }
        }
    } else {
        to_sea.emplace_back(x, y);
    }
}

/// Changes land and sea until every tile has a coast tile: water the templates have no tile for is
/// filled, land too thin for the beach becomes sea, land touching land only at a corner is joined.
///
/// With `changes` the map was smooth already (smooth_everywhere) except where `changes` changed it:
/// a round then only looks at the tiles next to those the last one changed, since the others' result
/// cannot differ from the round before (smooth_tile), and records what it changes. The map comes
/// out the same as when every round looks at the whole map, only much faster on large islands.
bool smooth(LandMap& map, Changes* changes = nullptr) {
    std::vector<std::pair<int, int>> to_land;
    std::vector<std::pair<int, int>> to_sea;
    Area area{0, 0, map.width(), map.height()};
    if (changes != nullptr) {
        area = changes->area.grown(1, map);
    }
    for (std::uint32_t round = 0; round < kSmoothRounds; ++round) {
        to_land.clear();
        to_sea.clear();
        for (int y = area.y0; y < area.y1; ++y) {
            for (int x = area.x0; x < area.x1; ++x) {
                smooth_tile(map, x, y, to_land, to_sea);
            }
        }
        if (to_land.empty() && to_sea.empty()) {
            return true;
        }
        if (changes == nullptr) {
            for (const auto& [x, y] : to_sea) {
                map.set(x, y, false);
            }
            for (const auto& [x, y] : to_land) {
                map.set(x, y, true);
            }
            continue;
        }
        // The two lists never hold the same tile, so the order of their changes does not matter.
        Area changed;
        for (const auto& [x, y] : to_sea) {
            changes->set(map, x, y, false);
            changed.add(x, y);
        }
        for (const auto& [x, y] : to_land) {
            if (map.inside(x, y)) {
                changes->set(map, x, y, true);
                changed.add(x, y);
            }
        }
        area = changed.grown(1, map);
    }
    return false;
}

/// Whether smooth() would change nothing: every tile has a coast tile, no land on the margin.
bool smooth_everywhere(const LandMap& map) {
    std::vector<std::pair<int, int>> to_land;
    std::vector<std::pair<int, int>> to_sea;
    for (int y = 0; y < map.height(); ++y) {
        for (int x = 0; x < map.width(); ++x) {
            smooth_tile(map, x, y, to_land, to_sea);
            if (!to_land.empty() || !to_sea.empty()) {
                return false;
            }
        }
    }
    return true;
}

/// Noise of several sizes at once on a grid, row by row: features of `spacing` down to those of two
/// cells, each half as large with `keep` percent of the weight of the one before; -512..511.
std::vector<int> octaves(Random& random, int width, int height, int spacing, int keep) {
    constexpr int kPart = 1024;
    std::vector<int> grid(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
    std::vector<int> lattice;
    std::vector<int> line;  // the lattice's values along a row of the grid
    int total = 0;
    int weight = kPart;
    for (int s = std::max(2, spacing); s >= 2 && weight > 0; s /= 2) {
        const auto columns = static_cast<std::size_t>(width / s + 2);
        lattice.resize(columns * static_cast<std::size_t>(height / s + 2));
        for (int& v : lattice) {
            v = static_cast<int>(random.below(1024)) * weight;
        }
        line.resize(columns);
        auto cell = grid.begin();
        for (int y = 0; y < height; ++y) {
            const auto top = static_cast<std::size_t>(y / s) * columns;
            for (std::size_t c = 0; c < columns; ++c) {
                line[c] = lattice[top + c] + (lattice[top + columns + c] - lattice[top + c]) / s * (y % s);
            }
            for (int x = 0; x < width;) {
                const auto c = static_cast<std::size_t>(x / s);
                const int step = (line[c + 1] - line[c]) / s;
                int value = line[c];
                for (const int end = std::min(width, x + s); x < end; ++x, ++cell, value += step) {
                    *cell += value / kPart;
                }
            }
        }
        total += weight;
        weight = weight * keep / 100;
    }
    for (int& v : grid) {
        v = static_cast<int>(std::int64_t{v} * kPart / total) - 512;
    }
    return grid;
}

struct Point {
    int x = 0;
    int y = 0;
};

// The skeleton is measured in eighths of a cell of the Outline.
constexpr int kStep = 8;

/// A round piece of land, or of sea (a bay) when `height` is negative: `height` in its centre,
/// fading to nothing at `reach`.
struct Lobe {
    Point centre;
    int reach = 1;
    int height = 0;

    [[nodiscard]] int at(int x, int y) const noexcept {
        const int dx = x - centre.x;
        const int dy = y - centre.y;
        const int rest = reach * reach - dx * dx - dy * dy;
        if (rest <= 0) {
            return 0;
        }
        const int near = rest * 1024 / (reach * reach);
        return near * near / 1024 * height / 1024;
    }
};

/// What an island is grown around: lobes of land along a bent spine that is thicker at one end, some
/// capes beside it and bays cut into it; a branched island has several thin spines from one hub.
/// `width` and `height` of the drawing in kStep, `giant` more capes and bays of smaller sizes.
std::vector<Lobe> skeleton(Random& random, int width, int height, Form form, int giant) {
    const int side = std::min(width, height);
    const int longest = std::max(width, height);
    // Of a square either way is the long one.
    const bool lying = width == height          ? random.below(2) == 0
                       : 4 * width > 5 * height ? true
                       : 4 * height > 5 * width ? false
                                                : random.below(2) == 0;
    const auto between = [&random](int low, int high) {
        return low + static_cast<int>(random.below(static_cast<std::uint32_t>(high - low + 1)));
    };
    // A point by percents of the way along and across the island.
    const auto place = [&](int along, int across) {
        return lying ? Point{width * along / 100, height * across / 100}
                     : Point{width * across / 100, height * along / 100};
    };
    // One anywhere between those percents, drawn one after the other: C++ leaves the order of arguments open.
    const auto within = [&](int along0, int along1, int across0, int across1) {
        const int along = between(along0, along1);
        const int across = between(across0, across1);
        return place(along, across);
    };
    std::vector<Lobe> lobes;
    // Lobes along the curve from `a` to `b` that `bend` pulls to its side, from reach `ra` to `rb`.
    // `first`: 1 leaves the lobe at `a` out.
    const auto spine = [&](Point a, Point bend, Point b, int ra, int rb, int count, int first) {
        for (int i = first; i < count; ++i) {
            const int t = 1024 * i / (count - 1);
            const auto mix = [t](int p, int q) { return p + static_cast<int>(std::int64_t{q - p} * t / 1024); };
            const Point on{mix(mix(a.x, bend.x), mix(bend.x, b.x)), mix(mix(a.y, bend.y), mix(bend.y, b.y))};
            const int reach = std::max(kStep, mix(ra, rb) * between(75, 125) / 100);
            const int jitter = reach / 5;
            const int jx = between(-jitter, jitter);
            const int jy = between(-jitter, jitter);
            const Point centre{on.x + jx, on.y + jy};
            lobes.push_back({centre, reach, 1024});
            if (form == Form::Compact) {
                // Shallows around it, for an island that needs more land than its lobes have.
                lobes.push_back({centre, 3 * reach, 200});
            }
        }
    };
    if (form == Form::Branched) {
        // The point `way` thousandths around the rectangle, a little inside it.
        const auto around = [&](int way) {
            const int k = way % 250 * 2 / 5;
            switch (way / 250 % 4) {
                case 0:
                    return place(k, 8);
                case 1:
                    return place(92, k);
                case 2:
                    return place(100 - k, 92);
                default:
                    return place(8, 100 - k);
            }
        };
        const Point hub = within(35, 65, 35, 65);
        const int arms = between(4, 6);
        const int apart = 1000 / arms;
        const int turn = between(0, 999);
        const int pull = side * 3 / 10;
        std::vector<Lobe> bays;
        for (int i = 0; i < arms; ++i) {
            const int way = turn + apart * i + between(0, apart / 3);
            const Point end = around(way);
            const int bx = between(-pull, pull);
            const int by = between(-pull, pull);
            const Point bend{(hub.x + end.x) / 2 + bx, (hub.y + end.y) / 2 + by};
            const int thick = side * between(20, 30) / 100;
            const int thin = side * between(14, 24) / 100;
            spine(hub, bend, end, thick, thin, 4 + longest / side, i == 0 ? 0 : 1);
            // The sea reaches in between this arm and the next.
            const int reach = side * between(30, 55) / 100;
            bays.push_back({around(way + apart / 2), reach, -between(2000, 4500)});
        }
        lobes.insert(lobes.end(), bays.begin(), bays.end());
        return lobes;
    }
    const Point a = within(8, 28, 12, 88);
    const Point b = within(72, 92, 12, 88);
    const Point bend = within(25, 75, -40, 140);
    const int ra = side * between(25, 62) / 100;
    const int rb = side * between(25, 62) / 100;
    spine(a, bend, b, ra, rb, 3 + 2 * longest / side, 0);
    const int more = longest / side + giant;
    const auto size = [&](int i, int low, int high) { return side * between(low, high) / 100 * 4 / (4 + i); };
    for (int i = 0, capes = between(1, 3) + more; i < capes; ++i) {
        const Point tip = within(8, 92, 8, 92);
        const int reach = size(i, 20, 40);
        lobes.push_back({tip, reach, between(500, 1100)});
    }
    for (int i = 0, bays = between(1, 3) + more; i < bays; ++i) {
        // On one of the long sides, or anywhere near an end.
        const int across = between(0, 1) == 0 ? between(-5, 30) : between(70, 105);
        const Point mouth = place(between(0, 100), across);
        const int reach = size(i, 25, 60);
        lobes.push_back({mouth, reach, -between(1200, 3200)});
    }
    return lobes;
}

/// The island's outline drawn on a small canvas, the same for every size: the skeleton seen through
/// a warp, so that nothing of it stays round or straight, and the box the island fills on it.
class Outline {
public:
    Outline(Random& random, int blocks_x, int blocks_y, Form form, std::uint32_t share) {
        const int side = std::min(blocks_x, blocks_y);
        const int cells = std::clamp(side * 2 / 3, 12, 40);
        constexpr int kLongest = 8;  // times the shorter side: beyond it the outline is stretched
        const int w = cells * std::min(blocks_x, kLongest * side) / side;
        const int h = cells * std::min(blocks_y, kLongest * side) / side;
        // Room around the drawing for what the warp moves out of it.
        const int room = cells / 3;
        m_width = w + 2 * room;
        m_height = h + 2 * room;
        // A giant is not one round body.
        const std::vector<Lobe> lobes = skeleton(random, w * kStep, h * kStep, form, side / 40);
        const std::vector<int> warp_x = octaves(random, m_width, m_height, cells / 2, 50);
        const std::vector<int> warp_y = octaves(random, m_width, m_height, cells / 2, 50);
        const int warp = cells * kStep / 3;
        m_scores.reserve(static_cast<std::size_t>(m_width) * static_cast<std::size_t>(m_height));
        for (int y = 0; y < m_height; ++y) {
            for (int x = 0; x < m_width; ++x) {
                const Point from{(x - room) * kStep + warp_x[m_scores.size()] * warp / 512,
                                 (y - room) * kStep + warp_y[m_scores.size()] * warp / 512};
                int score = 0;
                for (const Lobe& lobe : lobes) {
                    score += lobe.at(from.x, from.y);
                }
                m_scores.push_back(score);
            }
        }
        // Framed for more land than is asked for, the coast stays clear of most of the edge.
        frame(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), share * 5 / 4);
    }

    /// The score at (x, y), blended between the cells, of an island of `width` x `height` blocks
    /// that fills its box.
    [[nodiscard]] int at(int x, int y, int width, int height) const noexcept {
        constexpr int kPart = 256;
        const int u = m_box.x0 * kPart + (m_box.x1 - 1 - m_box.x0) * kPart * x / (width - 1);
        const int v = m_box.y0 * kPart + (m_box.y1 - 1 - m_box.y0) * kPart * y / (height - 1);
        const auto mix = [](int a, int b, int part) { return a + (b - a) * part / kPart; };
        const int cx = u / kPart;
        const int cy = v / kPart;
        const int right = std::min(cx + 1, m_width - 1);
        const int below = std::min(cy + 1, m_height - 1);
        return mix(mix(cell(cx, cy), cell(right, cy), u % kPart), mix(cell(cx, below), cell(right, below), u % kPart),
                   v % kPart);
    }

private:
    [[nodiscard]] int cell(int x, int y) const noexcept {
        return m_scores[static_cast<std::size_t>(y) * static_cast<std::size_t>(m_width) + static_cast<std::size_t>(x)];
    }

    /// Finds the box: the sea falls from the highest cell until the land is `share` per mille of
    /// the box around it. So the sides of the island's rectangle hardly cut anything off.
    void frame(std::size_t drawing, std::uint32_t share) {
        std::vector<std::uint64_t> order;  // score and cell in one number: sorts faster than a pair
        order.reserve(m_scores.size());
        for (std::size_t i = 0; i < m_scores.size(); ++i) {
            if (m_scores[i] > 0) {
                order.push_back(static_cast<std::uint64_t>(m_scores[i]) << 32 | i);
            }
        }
        std::sort(order.begin(), order.end(), std::greater<>());
        const std::size_t least = drawing * share / 2000;
        std::size_t best = 0;  // the largest share of a box so far
        Area box;
        for (std::size_t i = 0; i < order.size(); ++i) {
            const auto cell = static_cast<int>(order[i] & 0xFFFFFFFFU);
            box.add(cell % m_width, cell / m_width);
            const std::size_t full =
                (i + 1) * 1000 /
                (static_cast<std::size_t>(box.x1 - box.x0) * static_cast<std::size_t>(box.y1 - box.y0));
            if (i < least) {
                m_box = box;
            } else if (full > best) {
                best = full;
                m_box = box;
                if (full >= share) {
                    break;
                }
            }
        }
    }

    int m_width = 0;
    int m_height = 0;
    std::vector<int> m_scores;
    Area m_box;
};

/// How likely every block is land: the outline and noise whose strength changes along the coast,
/// calm here and broken there. The blocks at the rectangle's edge are never land.
std::vector<int> land_scores(Random& random, int blocks_x, int blocks_y, Roughness roughness, Form form,
                             std::uint32_t share) {
    const int side = std::min(blocks_x, blocks_y);
    constexpr std::array<int, 3> kKeep = {30, 50, 75};  // Smooth, Natural, Rugged
    constexpr std::array<int, 3> kStrength = {200, 1000, 2600};
    const auto rough = static_cast<std::size_t>(roughness);
    const Outline outline(random, blocks_x, blocks_y, form, share);
    const std::vector<int> noise = octaves(random, blocks_x, blocks_y, side / 4, kKeep[rough]);
    const std::vector<int> character = octaves(random, blocks_x, blocks_y, side / 4, 50);
    const int strength = kStrength[rough] * (side + 200) / 200;
    // The fuller or smaller the island, the nearer to the edge its coast may run.
    const int widest = std::max(0, side - 16) * kStep * static_cast<int>(1000 - share) / 2400;
    // What the island has to fill: a small one loses more of its rectangle to the sea at the edge.
    const auto full = static_cast<int>(share) * blocks_x * blocks_y / ((blocks_x - 2) * (blocks_y - 2));
    // The sea takes a bite of its own size out of each corner, larger ones where the island would else
    // fill up to a box.
    const int bite = std::min(std::clamp(full - 550, 60, 150) * static_cast<int>(1000 - share) / 350, 150);
    std::vector<Lobe> corners;
    for (const Point corner : {Point{0, 0}, Point{blocks_x, 0}, Point{0, blocks_y}, Point{blocks_x, blocks_y}}) {
        const int percent = 15 + static_cast<int>(random.below(85));
        corners.push_back({corner, std::max(1, side * percent / 100 * bite / 150), -5000});
    }
    std::vector<int> scores(static_cast<std::size_t>(blocks_x) * static_cast<std::size_t>(blocks_y),
                            std::numeric_limits<int>::min());
    for (int by = 1; by + 1 < blocks_y; ++by) {
        for (int bx = 1; bx + 1 < blocks_x; ++bx) {
            const std::size_t i =
                static_cast<std::size_t>(by) * static_cast<std::size_t>(blocks_x) + static_cast<std::size_t>(bx);
            int score = outline.at(bx, by, blocks_x, blocks_y);
            score += noise[i] * strength / 512 * std::max(0, 512 + 3 * character[i] / 2) / 512;
            for (const Lobe& corner : corners) {
                score += corner.at(bx, by);
            }
            // Towards the edge the land ends, sooner here and later there, never along a line.
            const int rim = std::min({bx, by, blocks_x - 1 - bx, blocks_y - 1 - by}) * kStep;
            // Frayed where that is narrow: the coast touches the edge, it does not run along it.
            const int wander = std::min(std::abs(512 + 5 * character[i] / 2), 1024);
            // The noise folded to teeth frays it, so that a full island's coast is not straight there.
            const int fray = std::abs(noise[i] * 16 % 1024);
            const int inset = kStep + widest * wander / 1024 + side * fray / 3000;
            if (rim < inset) {
                score = (score > 0 ? score * rim / inset : score) - 8000 * (inset - rim) / inset;
            }
            scores[i] = score;
        }
    }
    return scores;
}

/// Drops the land that hangs on the largest body only by a strip of less than 2 * `neck` + 1 blocks,
/// but for capes a few blocks long: every part of the island can be reached and built on.
void drop_loose_ends(LandMap& blocks, int neck) {
    const int w = blocks.width();
    const int h = blocks.height();
    const auto at = [w](int x, int y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
    };
    // How deep inland each block lies: the sea 0, the coast 1 (a pass from each end).
    std::vector<int> depth(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
    const auto deepen = [&](int x, int y, std::size_t first_dir) {
        if (!blocks.land(x, y)) {
            return;
        }
        int least = first_dir == 0 ? w + h : depth[at(x, y)];
        for (const std::size_t d :
             first_dir == 0 ? std::array<std::size_t, 4>{6, 7, 0, 1} : std::array<std::size_t, 4>{2, 3, 4, 5}) {
            const int nx = x + kDirX[d];
            const int ny = y + kDirY[d];
            least = std::min(least, blocks.inside(nx, ny) ? depth[at(nx, ny)] + 1 : 1);
        }
        depth[at(x, y)] = least;
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            deepen(x, y, 0);
        }
    }
    for (int y = h - 1; y >= 0; --y) {
        for (int x = w - 1; x >= 0; --x) {
            deepen(x, y, 1);
        }
    }
    // The largest body of blocks deeper than `neck`, then everything within reach of it.
    std::vector<std::uint8_t> seen(depth.size(), 0);
    std::vector<std::pair<int, int>> best;
    std::vector<std::pair<int, int>> body;
    const auto spread = [&](std::size_t from, int deeper) {
        for (std::size_t i = from; i < body.size(); ++i) {
            const auto [x, y] = body[i];
            for (std::size_t d = 0; d < 8; d += 2) {
                const int nx = x + kDirX[d];
                const int ny = y + kDirY[d];
                if (blocks.land(nx, ny) && depth[at(nx, ny)] > deeper && seen[at(nx, ny)] == 0) {
                    seen[at(nx, ny)] = 1;
                    body.emplace_back(nx, ny);
                }
            }
        }
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (depth[at(x, y)] > neck && seen[at(x, y)] == 0) {
                seen[at(x, y)] = 1;
                body.assign(1, {x, y});
                spread(0, neck);
                if (body.size() > best.size()) {
                    std::swap(best, body);
                }
            }
        }
    }
    if (best.empty()) {
        return;  // all of it is narrow: one_island() keeps its largest piece
    }
    std::fill(seen.begin(), seen.end(), std::uint8_t{0});
    for (const auto& [x, y] : best) {
        seen[at(x, y)] = 1;
    }
    constexpr int kCape = 3;
    for (int step = 0; step < neck + kCape; ++step) {
        body.clear();
        for (const auto& [x, y] : best) {
            for (std::size_t d = 0; d < 8; d += 2) {
                const int nx = x + kDirX[d];
                const int ny = y + kDirY[d];
                if (blocks.land(nx, ny) && seen[at(nx, ny)] == 0) {
                    seen[at(nx, ny)] = 1;
                    body.emplace_back(nx, ny);
                }
            }
        }
        std::swap(best, body);
    }
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            blocks.set(x, y, seen[at(x, y)] != 0);
        }
    }
}

/// The island's land in blocks of 2 x 2 tiles: the blocks of the highest scores, as many that the
/// one body they leave is about `share` per mille of the blocks inside the edge.
LandMap block_land(const std::vector<int>& scores, int blocks_x, int blocks_y, std::uint32_t share) {
    const std::size_t inner = static_cast<std::size_t>(blocks_x - 2) * static_cast<std::size_t>(blocks_y - 2);
    const std::size_t wanted = std::max<std::size_t>(1, inner * share / 1000);
    std::vector<int> sorted = scores;
    // Land lost with loose pieces is made up for by a lower shoreline, which often joins them;
    // land won because a bay closed to a lake (filled) by a higher one, which opens it again.
    constexpr int kTries = 4;
    std::size_t count = wanted;
    LandMap best(blocks_x, blocks_y);
    std::size_t best_off = std::numeric_limits<std::size_t>::max();
    LandMap blocks(blocks_x, blocks_y);
    const int neck = std::min(blocks_x, blocks_y) >= 100 ? 2 : 1;
    for (int t = 0; t < kTries; ++t) {
        const auto line = sorted.begin() + static_cast<std::ptrdiff_t>(count - 1);
        std::nth_element(sorted.begin(), line, sorted.end(), std::greater<>());
        const int shoreline = *line;
        for (int by = 0; by < blocks_y; ++by) {
            for (int bx = 0; bx < blocks_x; ++bx) {
                blocks.set(bx, by,
                           scores[static_cast<std::size_t>(by) * static_cast<std::size_t>(blocks_x) +
                                  static_cast<std::size_t>(bx)] >= shoreline);
            }
        }
        round_off(blocks);
        close_corners(blocks);
        drop_loose_ends(blocks, neck);
        one_island(blocks);
        close_corners(blocks);
        const std::size_t land = blocks.land_count();
        const std::size_t off = land > wanted ? land - wanted : wanted - land;
        if (off < best_off) {
            best_off = off;
            best = blocks;
        }
        if (off * 100 <= wanted * 7) {
            break;
        }
        count = land > wanted ? std::max(count, off + 1) - off : std::min(inner, count + off);
    }
    return best;
}

/// How much of a side of the box around the land its coast runs along, per mille: the most of the
/// four sides.
int along_box(const LandMap& blocks) {
    Area box;
    for (int y = 0; y < blocks.height(); ++y) {
        for (int x = 0; x < blocks.width(); ++x) {
            if (blocks.land(x, y)) {
                box.add(x, y);
            }
        }
    }
    if (box.empty()) {
        return 1000;
    }
    int north = 0;
    int south = 0;
    int west = 0;
    int east = 0;
    for (int x = box.x0; x < box.x1; ++x) {
        north += blocks.land(x, box.y0) || blocks.land(x, box.y0 + 1) ? 1 : 0;
        south += blocks.land(x, box.y1 - 1) || blocks.land(x, box.y1 - 2) ? 1 : 0;
    }
    for (int y = box.y0; y < box.y1; ++y) {
        west += blocks.land(box.x0, y) || blocks.land(box.x0 + 1, y) ? 1 : 0;
        east += blocks.land(box.x1 - 1, y) || blocks.land(box.x1 - 2, y) ? 1 : 0;
    }
    return std::max(1000 * std::max(north, south) / (box.x1 - box.x0), 1000 * std::max(west, east) / (box.y1 - box.y0));
}

/// How the coast is broken up tile by tile, by the roughness.
struct Weathering {
    int calm;               ///< a straight stretch up to this long stays
    int shortest;           ///< the pieces a longer one is broken into: from
    int longest;            ///< to this long
    std::uint32_t kept;     ///< percent of the longer ones left as they are, for beaches
    std::uint32_t corners;  ///< percent of the corners moved by a tile
};
constexpr std::array<Weathering, 3> kWeathering = {{{12, 5, 12, 20, 20}, {6, 3, 8, 10, 25}, {4, 2, 6, 0, 45}}};

/// Turns the tiles `flip` if the coast has a tile for each of them and their neighbours then.
bool turn(LandMap& map, std::span<const std::pair<int, int>> flip) {
    Changes changes;
    for (const auto& [x, y] : flip) {
        if (x < kMargin || y < kMargin || x >= map.width() - kMargin || y >= map.height() - kMargin) {
            changes.undo(map);
            return false;
        }
        changes.set(map, x, y, !map.land(x, y));
    }
    const Area around = changes.area.grown(1, map);
    for (int y = around.y0; y < around.y1; ++y) {
        for (int x = around.x0; x < around.x1; ++x) {
            if (!coast_tile(map.land(x, y), map.neighbours(x, y))) {
                changes.undo(map);
                return false;
            }
        }
    }
    return true;
}

/// Breaks the straight stretches of the coast into short pieces a tile or two further out or in, and
/// moves some of its corners by a tile, so that the blocks the land was grown in do not show. Since
/// the coast keeps a tile for everything, no strip of land or water is closed or cut through.
void weather(LandMap& map, Random& random, Roughness roughness) {
    const Weathering& w = kWeathering[static_cast<std::size_t>(roughness)];
    struct Stretch {
        int x, y;    ///< its first tile of land
        int side;    ///< the direction of its sea
        int length;  ///< to the east (sea north or south) or to the south
    };
    const auto step = [](int side, int k) {
        const auto d = static_cast<std::size_t>(side);
        return std::pair{kDirX[d] * k, kDirY[d] * k};
    };
    const auto coast = [&](int x, int y, int side) {
        const auto [dx, dy] = step(side, 1);
        return map.land(x, y) && !map.land(x + dx, y + dy);
    };
    std::vector<Stretch> stretches;
    std::vector<std::pair<int, int>> flip;
    // Twice: what is still long after the first time is broken once more.
    for (int pass = 0; pass < 2; ++pass) {
        stretches.clear();
        for (int y = 0; y < map.height(); ++y) {
            for (int x = 0; x < map.width(); ++x) {
                if (!map.land(x, y)) {
                    continue;
                }
                for (int side = 0; side < 8; side += 2) {
                    const int ax = side % 4 == 0 ? 1 : 0;
                    const int ay = 1 - ax;
                    if (!coast(x, y, side) || coast(x - ax, y - ay, side)) {
                        continue;
                    }
                    int length = 1;
                    while (coast(x + ax * length, y + ay * length, side)) {
                        ++length;
                    }
                    if (length > w.calm) {
                        stretches.push_back({x, y, side, length});
                    }
                }
            }
        }
        for (const Stretch& s : stretches) {
            if (random.below(100) < w.kept) {
                continue;
            }
            const int ax = s.side % 4 == 0 ? 1 : 0;
            const int ay = 1 - ax;
            int moved = 0;  // the piece before: how far out (in: negative)
            for (int from = 0; from < s.length;) {
                const int piece =
                    w.shortest + static_cast<int>(random.below(static_cast<std::uint32_t>(w.longest - w.shortest + 1)));
                const int to = std::min(from + piece, s.length);
                // Another place than the piece before, two tiles off only on a long stretch.
                const int reach = s.length > 2 * w.longest ? 2 : 1;
                int out = static_cast<int>(random.below(static_cast<std::uint32_t>(2 * reach))) - reach;
                out += out >= moved ? 1 : 0;
                flip.clear();
                for (int i = from; i < to; ++i) {
                    for (int k = std::min(out, 0) + 1; k <= std::max(out, 0); ++k) {
                        const auto [dx, dy] = step(s.side, k);
                        flip.emplace_back(s.x + ax * i + dx, s.y + ay * i + dy);
                    }
                }
                moved = !flip.empty() && turn(map, flip) ? out : 0;
                from = to;
            }
        }
    }
    for (int y = kMargin; y < map.height() - kMargin; ++y) {
        for (int x = kMargin; x < map.width() - kMargin; ++x) {
            const auto tile = coast_tile(map.land(x, y), map.neighbours(x, y));
            if (tile && (tile->coast == Coast::OuterCorner || tile->coast == Coast::SurfBay) &&
                random.below(100) < w.corners) {
                const std::array<std::pair<int, int>, 1> corner{{{x, y}}};
                turn(map, corner);
            }
        }
    }
}

/// A land mask that only needs coast tiles of the templates, or nothing.
std::optional<LandMap> land_mask(Random& random, int width, int height, Roughness roughness, Form form,
                                 std::uint16_t land) {
    const int blocks_x = width / 2;
    const int blocks_y = height / 2;
    // The templates are 40..60 % land; branched islands less, their arms reach as far.
    const std::uint32_t low =
        land == 0 ? (form == Form::Branched ? 380U : 480U) : std::clamp<std::uint32_t>(land, 380, 800) - 80U;
    const std::uint32_t share = low + random.below(160);
    // The draw whose coast runs least along the rectangle: a small or full island fits it closely and
    // would else often look like a box. Large ones hardly ever need a second.
    constexpr int kDraws = 6;
    constexpr int kStraight = 400;  // per mille of a side, good enough
    LandMap blocks(blocks_x, blocks_y);
    int straightest = std::numeric_limits<int>::max();
    for (int draw = 0; draw < kDraws && straightest > kStraight; ++draw) {
        const std::vector<int> scores = land_scores(random, blocks_x, blocks_y, roughness, form, share);
        LandMap drawn = block_land(scores, blocks_x, blocks_y, share);
        if (const int straight = along_box(drawn); straight < straightest) {
            straightest = straight;
            blocks = std::move(drawn);
        }
    }
    LandMap map(width, height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            map.set(x, y, blocks.land(x / 2, y / 2));
        }
    }
    for (std::uint32_t pass = 0; pass < 4; ++pass) {
        if (!smooth(map)) {
            return std::nullopt;
        }
        const std::size_t before = map.land_count();
        one_island(map);
        if (map.land_count() == before) {
            break;
        }
    }
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (!coast_tile(map.land(x, y), map.neighbours(x, y))) {
                return std::nullopt;
            }
        }
    }
    // Land on at least a quarter of the island.
    if (map.land_count() * 4 < static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
        return std::nullopt;
    }
    return map;
}

/// A lake: where it lies, for the rivers.
struct Lake {
    int x = 0;  ///< its centre
    int y = 0;
};

/// Lakes inland: water ringed by beach and surf as the sea's coast, far from the sea, so that
/// they never join it. Each is a blob of 2 x 2 blocks; one that the coast's rules would not keep
/// is left out.
std::vector<Lake> carve_lakes(LandMap& map, Random& random, std::uint8_t count) {
    std::vector<Lake> lakes;
    const int w = map.width();
    const int h = map.height();
    if (count == 0) {
        return lakes;
    }
    constexpr int kFar = 255;
    constexpr std::uint32_t kTries = 40;  // places tried per lake
    const auto at = [w](int x, int y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
    };
    // A map that is smooth already is only looked at where a lake changes it (smooth()).
    const bool local = smooth_everywhere(map);
    // How far each land tile is from water (sea and the lakes so far), up to kFar.
    std::vector<std::uint8_t> dry(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
    std::vector<std::pair<int, int>> wave;
    std::vector<std::pair<int, int>> next;
    const auto spread = [&](int from) {
        for (int d = from; d < kFar && !wave.empty(); ++d) {
            next.clear();
            for (const auto& [x, y] : wave) {
                for (std::size_t k = 0; k < kDirX.size(); ++k) {
                    const int nx = x + kDirX[k];
                    const int ny = y + kDirY[k];
                    if (map.inside(nx, ny) && dry[at(nx, ny)] > d) {
                        dry[at(nx, ny)] = static_cast<std::uint8_t>(d);
                        next.emplace_back(nx, ny);
                    }
                }
            }
            std::swap(wave, next);
        }
    };
    const auto measure = [&] {
        wave.clear();
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (map.land(x, y)) {
                    dry[at(x, y)] = kFar;
                } else {
                    dry[at(x, y)] = 0;
                    wave.emplace_back(x, y);
                }
            }
        }
        spread(1);
    };
    measure();
    Changes changes;
    for (std::uint8_t n = 0; n < count; ++n) {
        if (n > 0) {
            // Only new water: the distances only shrink, outwards from it. Water that became land
            // can make them grow again: then all of them anew.
            const auto& changed = changes.tiles;
            if (local && std::all_of(changed.begin(), changed.end(),
                                     [&](const auto& t) { return !map.land(t.first, t.second); })) {
                wave.clear();
                for (const auto& [x, y] : changed) {
                    dry[at(x, y)] = 0;
                    wave.emplace_back(x, y);
                }
                spread(1);
            } else {
                measure();
            }
        }
        changes.clear();
        for (std::uint32_t t = 0; t < kTries; ++t) {
            // Half sides of 3..7 tiles, in blocks; at least 10 tiles of land to other water.
            const int rx = 3 + static_cast<int>(random.below(5));
            const int ry = 3 + static_cast<int>(random.below(5));
            const int cx = 2 * static_cast<int>(random.below(static_cast<std::uint32_t>(w / 2)));
            const int cy = 2 * static_cast<int>(random.below(static_cast<std::uint32_t>(h / 2)));
            if (!map.inside(cx, cy) || dry[at(cx, cy)] < std::max(rx, ry) + 10) {
                continue;
            }
            std::optional<LandMap> before;
            if (!local) {
                before = map;
            }
            for (int by = -ry / 2 - 1; by <= ry / 2 + 1; ++by) {
                for (int bx = -rx / 2 - 1; bx <= rx / 2 + 1; ++bx) {
                    // The blocks within the ellipse, its rim frayed by chance.
                    const int ex = 2 * bx + 1;
                    const int ey = 2 * by + 1;
                    const int inside = ex * ex * 1024 / (rx * rx) + ey * ey * 1024 / (ry * ry);
                    if (inside > 1024 || (inside > 600 && random.below(3) == 0)) {
                        continue;
                    }
                    for (int dy = 0; dy < 2; ++dy) {
                        for (int dx = 0; dx < 2; ++dx) {
                            changes.set(map, cx + 2 * bx + dx, cy + 2 * by + dy, false);
                        }
                    }
                }
            }
            bool fits = local ? smooth(map, &changes) : smooth(map);
            // Every tile keeps a coast tile: where nothing changed it still has the one it had.
            const Area check = local ? changes.area.grown(1, map) : Area{0, 0, w, h};
            for (int y = check.y0; y < check.y1 && fits; ++y) {
                for (int x = check.x0; x < check.x1; ++x) {
                    if (!coast_tile(map.land(x, y), map.neighbours(x, y))) {
                        fits = false;
                        break;
                    }
                }
            }
            std::size_t water = 0;
            for (int y = std::max(0, cy - ry - 2); y <= std::min(h - 1, cy + ry + 2) && fits; ++y) {
                for (int x = std::max(0, cx - rx - 2); x <= std::min(w - 1, cx + rx + 2); ++x) {
                    water += map.land(x, y) ? 0U : 1U;
                }
            }
            if (!fits || water < 12) {
                if (local) {
                    changes.undo(map);
                } else {
                    map = std::move(*before);
                    changes.clear();
                }
                continue;
            }
            lakes.push_back(Lake{cx, cy});
            break;
        }
    }
    return lakes;
}

/// The fallback: a rectangle of land inside the margin.
LandMap rectangle(int width, int height) {
    LandMap map(width, height);
    for (int y = kMargin; y < height - kMargin; ++y) {
        for (int x = kMargin; x < width - kMargin; ++x) {
            map.set(x, y, true);
        }
    }
    return map;
}

std::uint32_t tile_bits(std::uint8_t rotation, std::uint8_t anim_phase, std::uint8_t number, std::uint8_t random) {
    constexpr std::uint32_t kNoOne = assets::IslandTile::kNoCity;  // no city, no owner
    return (std::uint32_t{rotation} & 3U) | ((std::uint32_t{anim_phase} & 0xFU) << 2) | (std::uint32_t{number} << 6) |
           (kNoOne << 14) | ((std::uint32_t{random} & 0x1FU) << 17) | (kNoOne << 22);
}

}  // namespace

std::optional<CoastTile> coast_tile(bool land, std::uint8_t n) {
    if (n == (land ? 0xFF : 0)) {
        return CoastTile{land ? Coast::Inland : Coast::OpenSea, 0};  // most tiles
    }
    int orthogonal = 0;  // land (or, on land, sea) on the four sides
    int first = -1;      // the side of it; of two neighbouring sides the one before the other clockwise
    for (int d = 0; d < 8; d += 2) {
        if (has(n, d) == land) {
            continue;
        }
        ++orthogonal;
    }
    const auto other = [&](int d) { return has(n, d) != land; };  // the other kind than the tile
    if (orthogonal == 1 || orthogonal == 2) {
        for (int d = 0; d < 8; d += 2) {
            if (other(d) && (orthogonal == 1 || other(d + 2))) {
                first = d;
                break;
            }
        }
        if (first < 0) {
            return std::nullopt;  // two opposite sides
        }
    }
    const auto rot = [](int r) { return static_cast<std::uint8_t>(r & 3); };
    if (land) {
        if (orthogonal == 0) {
            int sea = -1;
            for (int d = 1; d < 8; d += 2) {
                if (!has(n, d)) {
                    if (sea >= 0) {
                        return std::nullopt;  // the sea on two diagonals
                    }
                    sea = d;
                }
            }
            return sea < 0 ? CoastTile{Coast::Inland, 0} : CoastTile{Coast::InnerCorner, rot((sea - 1) / 2)};
        }
        if (orthogonal == 1) {
            // The land behind the beach is land; of the two corners towards the sea one may be land.
            if (!has(n, first + 3) || !has(n, first + 5) || (has(n, first + 1) && has(n, first + 7))) {
                return std::nullopt;
            }
            return CoastTile{Coast::Beach, rot(first / 2 + 2)};
        }
        if (orthogonal == 2) {
            // Sea on `first` and `first + 2`: the corner between them is sea, the one opposite land,
            // of the two others at most one land.
            if (has(n, first + 1) || !has(n, first + 5) || (has(n, first + 3) && has(n, first + 7))) {
                return std::nullopt;
            }
            return CoastTile{Coast::OuterCorner, rot(first / 2 + 2)};
        }
        return std::nullopt;
    }
    if (orthogonal == 0) {
        int shore = -1;
        for (int d = 1; d < 8; d += 2) {
            if (has(n, d)) {
                if (shore >= 0) {
                    return std::nullopt;  // water between two corners of land
                }
                shore = d;
            }
        }
        return shore < 0 ? CoastTile{Coast::OpenSea, 0} : CoastTile{Coast::SurfCorner, rot((shore - 1) / 2)};
    }
    if (orthogonal == 1) {
        // Land on one side: the corners on the far side are water.
        if (has(n, first + 3) || has(n, first + 5)) {
            return std::nullopt;
        }
        return CoastTile{Coast::Surf, rot(first / 2 + 1)};
    }
    if (orthogonal == 2) {
        // Land on `first` and `first + 2`: the corner between them is land, the one opposite water.
        if (!has(n, first + 1) || has(n, first + 5)) {
            return std::nullopt;
        }
        return CoastTile{Coast::SurfBay, rot(first / 2)};
    }
    return std::nullopt;
}

assets::Island make_island(const ShapeRequest& request) {
    const int width = std::clamp<int>(request.width, kMinSide, kMaxSide);
    const int height = std::clamp<int>(request.height, kMinSide, kMaxSide);
    Random random(request.seed, 0x1602'15'1AULL + request.number);

    std::optional<LandMap> mask;
    for (std::uint32_t attempt = 0; attempt < kAttempts && !mask; ++attempt) {
        mask = land_mask(random, width, height, request.roughness, request.form, request.land);
    }
    LandMap map = mask ? std::move(*mask) : rectangle(width, height);
    const std::vector<Lake> lakes = mask ? carve_lakes(map, random, request.lakes) : std::vector<Lake>{};
    weather(map, random, request.roughness);

    assets::Island island;
    assets::IslandHeader& h = island.header;
    h.chunk_name = "INSEL5";
    h.number = request.number;
    h.width = static_cast<std::uint16_t>(width);
    h.height = static_cast<std::uint16_t>(height);
    h.template_number = assets::IslandHeader::kNoTemplate;
    h.template_size = std::min<std::uint8_t>(request.size, 4);
    h.climate = request.climate & 1U;
    h.stored_complete = true;

    // What lies where: 0 free inland, 1 taken (coast, mountain).
    std::vector<std::uint8_t> taken(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
    const auto at = [width](int x, int y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
    };
    std::vector<assets::IslandTile> tiles;
    tiles.reserve(taken.size());
    std::vector<std::int32_t> tile_index(taken.size(), -1);  // the tile laid on a tile, for rivers
    const auto lay = [&](std::uint32_t id, int x, int y, std::uint8_t rotation, std::uint8_t anim) {
        tile_index[at(x, y)] = static_cast<std::int32_t>(tiles.size());
        assets::IslandTile t;
        t.id = static_cast<std::uint16_t>(id - assets::IslandTile::kCodIdOffset);
        t.x = static_cast<std::uint16_t>(x);
        t.y = static_cast<std::uint16_t>(y);
        t.bits = tile_bits(rotation, anim, request.number, static_cast<std::uint8_t>(random.below(32)));
        tiles.push_back(t);
    };

    const auto id_at = [&](int x, int y) -> std::uint32_t {
        const std::int32_t i = x < 0 || y < 0 || x >= width || y >= height ? -1 : tile_index[at(x, y)];
        return i < 0 ? 0 : tiles[static_cast<std::size_t>(i)].cod_id();
    };
    // One of `kinds` that neither the tile west nor the one north has, so that a straight coast does
    // not repeat itself, as on the templates.
    const auto pick_new = [&](const auto& kinds, int x, int y) {
        std::uint32_t id = pick(random, kinds);
        while (id == id_at(x - 1, y) || id == id_at(x, y - 1)) {
            id = pick(random, kinds);
        }
        return id;
    };

    // The depth of the sea, as the templates have it: past the surf light water, then middle, then
    // dark (the open sea) from about five tiles out; the bands' edges wander by a tile.
    const std::vector<std::uint8_t> depth = sea_depth(map, random);
    const auto depth_at = [&](int x, int y) -> int {
        return x < 0 || y < 0 || x >= width || y >= height ? kDark : depth[at(x, y)];
    };
    // The edge of a band: the lighter water on two sides next to each other, turned towards them
    // (0 south and west, 1 north and west, 2 north and east, 3 east and south); else none.
    const auto edge = [&](int x, int y, int band) -> std::optional<std::uint8_t> {
        const bool n = depth_at(x, y - 1) < band;
        const bool e = depth_at(x + 1, y) < band;
        const bool s = depth_at(x, y + 1) < band;
        const bool w = depth_at(x - 1, y) < band;
        if (s && w && !n && !e) {
            return std::uint8_t{0};
        }
        if (n && w && !s && !e) {
            return std::uint8_t{1};
        }
        if (n && e && !s && !w) {
            return std::uint8_t{2};
        }
        if (e && s && !n && !w) {
            return std::uint8_t{3};
        }
        return std::nullopt;
    };

    // The coast and the sea.
    constexpr std::uint32_t kSeaPhases = 6;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const bool land = map.land(x, y);
            const CoastTile c = coast_tile(land, map.neighbours(x, y)).value_or(CoastTile{});
            const auto phase = static_cast<std::uint8_t>(random.below(kSeaPhases));
            switch (c.coast) {
                case Coast::Inland:
                    continue;
                case Coast::Beach:
                    lay(pick_new(ids::kBeach, x, y), x, y, c.rotation, 0);
                    break;
                case Coast::OuterCorner:
                    lay(pick(random, ids::kOuterCorner), x, y, c.rotation, 0);
                    break;
                case Coast::InnerCorner:
                    lay(pick(random, ids::kInnerCorner), x, y, c.rotation, 0);
                    break;
                case Coast::OpenSea: {
                    const int band = depth_at(x, y);
                    const auto turn = static_cast<std::uint8_t>(random.below(4));
                    if (band == kLight) {
                        lay(ids::kLightSea, x, y, 0, phase);
                    } else if (const auto r = edge(x, y, band)) {
                        lay(band == kMiddle ? ids::kLightEdge : ids::kDarkEdge, x, y, *r, phase);
                    } else if (band == kMiddle) {
                        lay(ids::kMiddleSea, x, y, turn, phase);
                    } else {
                        // The open sea as the world's around the island: never turned, so that its
                        // waves run on across the island's edge (its phase is the world's,
                        // set where the island is placed).
                        lay(ids::kDarkSea, x, y, 0, phase);
                    }
                    break;
                }
                case Coast::Surf:
                    lay(pick_new(ids::kSurf, x, y), x, y, c.rotation, phase);
                    break;
                case Coast::SurfCorner:
                    lay(pick(random, ids::kSurfCorner), x, y, c.rotation, phase);
                    break;
                case Coast::SurfBay:
                    lay(pick(random, ids::kSurfBay), x, y, c.rotation, phase);
                    break;
            }
            taken[at(x, y)] = 1;
        }
    }

    // Another tile of the coast or of a mountain's ring in the place of the one laid.
    const auto relay = [&](int x, int y, std::uint32_t id, std::uint8_t rotation) {
        assets::IslandTile& t = tiles[static_cast<std::size_t>(tile_index[at(x, y)])];
        t.id = static_cast<std::uint16_t>(id - assets::IslandTile::kCodIdOffset);
        t.bits = tile_bits(rotation, t.anim_phase(), request.number, static_cast<std::uint8_t>(random.below(32)));
    };

    // A river from the ring of the mountain at (x0, y0): its spring on one side of the ring
    // (rotation 3 north, 0 east, 1 south, 2 west, as the slope it replaces), straight pieces and
    // bends out to a beach whose sea lies the river's last way, the beach a river mouth and its surf
    // the mouth's surf (both turned as the beach). As in the templates a river runs 3 tiles and
    // more, bends now and then (a bend right after the spring, else after a straight piece) and
    // never touches itself. The way is planned first, a few times over; only a way that reaches a
    // fitting beach is laid.
    // `prefer`: the way out (north 0, east 1, south 2, west 3) tried first, towards a lake; -1 none.
    const auto river = [&](int x0, int y0, int size, int prefer) {
        constexpr std::array<int, 4> kDx = {0, 1, 0, -1};  // the way out: north, east, south, west
        constexpr std::array<int, 4> kDy = {-1, 0, 1, 0};
        constexpr int kMinLength = 3;
        constexpr int kRiverAttempts = 10;
        const auto dir = [](int d) { return static_cast<std::size_t>(d); };
        const auto inside = [&](int x, int y) { return x >= 0 && y >= 0 && x < width && y < height; };
        const auto free = [&](int x, int y) { return map.land(x, y) && taken[at(x, y)] == 0; };
        struct Piece {
            int x = 0;  // the straight tile, or the bend's north-west tile
            int y = 0;
            std::uint8_t rotation = 0;
            bool bend = false;
        };
        // The tiles of the planned way, by the number of their piece (from 1); 0 elsewhere.
        std::vector<std::int32_t> owner(taken.size(), 0);
        std::vector<std::size_t> marked;
        for (int attempt = 0; attempt < kRiverAttempts; ++attempt) {
            for (const std::size_t i : marked) {
                owner[i] = 0;
            }
            marked.clear();
            const auto way = prefer >= 0 && attempt < kRiverAttempts / 2 ? prefer : static_cast<int>(random.below(4));
            const int along = 1 + static_cast<int>(random.below(static_cast<std::uint32_t>(std::max(1, size - 2))));
            const int sx = way == 1 ? x0 + size : way == 3 ? x0 - 1 : x0 + along;
            const int sy = way == 0 ? y0 - 1 : way == 2 ? y0 + size : y0 + along;
            std::vector<Piece> pieces;
            // A new piece may touch only the piece before it (pieces are numbered from 1).
            const auto apart = [&](int x, int y) {
                for (int side = 0; side < 4; ++side) {
                    const int nx = x + kDx[dir(side)];
                    const int ny = y + kDy[dir(side)];
                    if (inside(nx, ny) && owner[at(nx, ny)] != 0 &&
                        owner[at(nx, ny)] < static_cast<std::int32_t>(pieces.size())) {
                        return false;
                    }
                }
                return true;
            };
            const auto mark = [&](int x, int y) {
                owner[at(x, y)] = static_cast<std::int32_t>(pieces.size());
                marked.push_back(at(x, y));
            };
            int d = way;
            int x = sx + kDx[dir(way)];
            int y = sy + kDy[dir(way)];
            int length = 0;
            const int longest = width + height;
            bool bend_allowed = true;  // right after the spring, else after a straight piece
            while (free(x, y) && length < longest) {
                if (bend_allowed && random.below(3) == 0) {
                    const int turn = (d + (random.below(2) == 0 ? 1 : 3)) % 4;
                    const int ex = x + kDx[dir(d)] + kDx[dir(turn)];  // the tile the river leaves by
                    const int ey = y + kDy[dir(d)] + kDy[dir(turn)];
                    const int bx = std::min(x, ex);
                    const int by = std::min(y, ey);
                    bool fits = true;
                    for (int ty = by; ty <= by + 1 && fits; ++ty) {
                        for (int tx = bx; tx <= bx + 1 && fits; ++tx) {
                            fits = free(tx, ty) && owner[at(tx, ty)] == 0 && apart(tx, ty);
                        }
                    }
                    if (fits) {
                        // A bend at rotation r joins its sides r and r + 1 (north 0, east 1, south 2,
                        // west 3): here the side the river comes in by and the side it leaves by.
                        const int in = (d + 2) % 4;
                        pieces.push_back({bx, by, static_cast<std::uint8_t>((in + 1) % 4 == turn ? in : turn), true});
                        for (int ty = by; ty <= by + 1; ++ty) {
                            for (int tx = bx; tx <= bx + 1; ++tx) {
                                mark(tx, ty);
                            }
                        }
                        d = turn;
                        x = ex + kDx[dir(d)];
                        y = ey + kDy[dir(d)];
                        length += 2;
                        bend_allowed = false;
                        continue;
                    }
                }
                if (owner[at(x, y)] != 0 || !apart(x, y)) {
                    pieces.clear();
                    break;
                }
                pieces.push_back({x, y, 0, false});
                pieces.back().rotation = static_cast<std::uint8_t>((d + 3) % 4);  // the water runs to the sea
                mark(x, y);
                x += kDx[dir(d)];
                y += kDy[dir(d)];
                ++length;
                bend_allowed = true;
            }
            if (pieces.empty() || length < kMinLength || !inside(x, y) || !map.land(x, y) || !apart(x, y)) {
                continue;
            }
            // The beach must face the river's way (its rotation is the side of its sea: 0 south,
            // 1 west, 2 north, 3 east) and the sea before it be plain surf.
            const auto beach = coast_tile(true, map.neighbours(x, y));
            const int sea_side = beach ? (beach->rotation + 2) % 4 : -1;  // north 0, east 1, south 2, west 3
            const int sea_x = x + kDx[dir(d)];
            const int sea_y = y + kDy[dir(d)];
            const auto surf = coast_tile(false, map.neighbours(sea_x, sea_y));
            if (!beach || beach->coast != Coast::Beach || sea_side != d || !surf || surf->coast != Coast::Surf ||
                tile_index[at(x, y)] < 0 || !inside(sea_x, sea_y) || tile_index[at(sea_x, sea_y)] < 0) {
                continue;
            }
            relay(sx, sy, ids::kSpring, static_cast<std::uint8_t>((way + 3) % 4));
            for (const Piece& p : pieces) {
                lay(pick(random, p.bend ? ids::kRiverBend : ids::kRiver), p.x, p.y, p.rotation, 0);
                const int span = p.bend ? int{ids::kRiverBendSize} : 1;
                for (int ty = p.y; ty < p.y + span; ++ty) {
                    for (int tx = p.x; tx < p.x + span; ++tx) {
                        taken[at(tx, ty)] = 1;
                    }
                }
            }
            relay(x, y, ids::kRiverMouth, beach->rotation);
            relay(sea_x, sea_y, ids::kMouthSurf, beach->rotation);
            return;
        }
    };

    // Ore mountains on inland, in rock ringed by slopes as in the templates (the mines stand on
    // the slopes), with a tile of room around the ring so that roads reach them.
    // The way from a mountain at (x0, y0) to the nearest lake within `reach` tiles; -1 none.
    const auto towards_lake = [&](int x0, int y0, int size, int reach) {
        int best = -1;
        int best_distance = reach + 1;
        for (const Lake& l : lakes) {
            const int dx = l.x - (x0 + size / 2);
            const int dy = l.y - (y0 + size / 2);
            const int distance = std::max(std::abs(dx), std::abs(dy));
            if (distance < best_distance) {
                best_distance = distance;
                best = std::abs(dx) > std::abs(dy) ? (dx > 0 ? 1 : 3) : (dy > 0 ? 2 : 0);
            }
        }
        return best;
    };
    // `lake`: the mountains beside it (a river into it from each), else anywhere.
    const auto place_mountains = [&](std::uint8_t count, std::uint8_t size, std::span<const std::uint32_t> kinds,
                                     bool rivers, const Lake* lake) {
        const std::uint32_t tries = 400 + 40 * std::uint32_t{count};  // many on a large island
        const int outer = size + 4;                                   // room, slope, mountain, slope, room
        constexpr int kLakeNear = 9;                                  // from a lake's centre: past its shore
        constexpr int kLakeFar = 22;
        std::uint8_t placed = 0;
        for (std::uint32_t t = 0; t < tries && placed < count && width > outer && height > outer; ++t) {
            int x0 = 2 + static_cast<int>(random.below(static_cast<std::uint32_t>(width - outer)));
            int y0 = 2 + static_cast<int>(random.below(static_cast<std::uint32_t>(height - outer)));
            if (lake != nullptr) {
                x0 = lake->x - kLakeFar + static_cast<int>(random.below(2 * kLakeFar + 1));
                y0 = lake->y - kLakeFar + static_cast<int>(random.below(2 * kLakeFar + 1));
                if (std::max(std::abs(x0 + size / 2 - lake->x), std::abs(y0 + size / 2 - lake->y)) < kLakeNear ||
                    x0 < 2 || y0 < 2 || x0 + outer - 2 >= width || y0 + outer - 2 >= height) {
                    continue;
                }
            }
            bool free = true;
            for (int y = y0 - 2; y <= y0 + size + 1 && free; ++y) {
                for (int x = x0 - 2; x <= x0 + size + 1 && free; ++x) {
                    free = map.land(x, y) && taken[at(x, y)] == 0;
                }
            }
            if (!free) {
                continue;
            }
            const std::uint32_t id = kinds[random.below(static_cast<std::uint32_t>(kinds.size()))];
            lay(id, x0, y0, static_cast<std::uint8_t>(random.below(4)), 0);
            // The ring: slopes turned to the mountain (rotation 3 north of it, 0 east, 1 south,
            // 2 west), corners with the mountain on their diagonal.
            const int x1 = x0 + size;  // the ring's east and south column and row
            const int y1 = y0 + size;
            for (int y = y0 - 1; y <= y1; ++y) {
                for (int x = x0 - 1; x <= x1; ++x) {
                    const bool west = x == x0 - 1;
                    const bool east = x == x1;
                    const bool north = y == y0 - 1;
                    const bool south = y == y1;
                    if (west || east || north || south) {
                        if ((west || east) && (north || south)) {
                            const std::uint8_t r = north ? (west ? 2 : 3) : (east ? 0 : 1);
                            lay(ids::kSlopeCorner, x, y, r, 0);
                        } else {
                            const std::uint8_t r = north ? 3 : east ? 0 : south ? 1 : 2;
                            lay(pick(random, ids::kSlope), x, y, r, 0);
                        }
                    }
                    taken[at(x, y)] = 1;
                }
            }
            // A river from a spring on the ring out to the beach, as most templates have one;
            // none where no way meets a beach facing it.
            // Mountains beside a lake always try one into it; others run to a lake nearby first.
            if (lake != nullptr) {
                river(x0, y0, size, towards_lake(x0, y0, size, 2 * kLakeFar));
            } else if (rivers && random.below(3) != 0) {
                river(x0, y0, size, towards_lake(x0, y0, size, 40));
            }
            ++placed;
        }
    };
    // The volcano first, so that it finds room: a big ore mountain in its ring of slopes, without
    // a river.
    if (request.volcano) {
        const std::array<std::uint32_t, 1> volcano{ids::kVolcanoMountain};
        place_mountains(1, ids::kBigMountainSize, volcano, false, nullptr);
    }
    // A small mountain beside each lake (the first lake_mountains of them), its river running
    // into the lake.
    for (std::size_t i = 0; i < lakes.size() && i < request.lake_mountains; ++i) {
        place_mountains(1, ids::kSmallMountainSize, ids::kSmallMountain, true, &lakes[i]);
    }
    place_mountains(request.big_mountains, ids::kBigMountainSize, ids::kBigMountain, true, nullptr);
    place_mountains(request.small_mountains, ids::kSmallMountainSize, ids::kSmallMountain, true, nullptr);

    // Cliffs of three beaches along the straight coast, after the river mouths took theirs.
    constexpr std::uint32_t kCliffEvery = 10;  // about as many as the templates have
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (std::find(ids::kBeach.begin(), ids::kBeach.end(), id_at(x, y)) == ids::kBeach.end() ||
                random.below(kCliffEvery) != 0) {
                continue;
            }
            const std::uint8_t r = tiles[static_cast<std::size_t>(tile_index[at(x, y)])].rotation();
            const auto along = static_cast<std::size_t>(((r + 1) % 4) * 2);  // east at rotation 0
            const auto beach = [&](int k) {
                const int bx = x + k * kDirX[along];
                const int by = y + k * kDirY[along];
                return std::find(ids::kBeach.begin(), ids::kBeach.end(), id_at(bx, by)) != ids::kBeach.end() &&
                       tiles[static_cast<std::size_t>(tile_index[at(bx, by)])].rotation() == r;
            };
            if (beach(1) && beach(2)) {
                for (int k = 0; k < 3; ++k) {
                    relay(x + k * kDirX[along], y + k * kDirY[along], ids::kBeachCliff[static_cast<std::size_t>(k)], r);
                }
            }
        }
    }

    // Forest in patches (the north has more of it, as its templates), ground elsewhere.
    // Patches of about a template's (a fifth of a big template's side, at most 24 tiles across on
    // large islands), their edges frayed by a finer noise.
    const int patch = std::clamp(std::min(width, height) / 5, 4, 24);
    const Noise forest(random, width, height, patch);
    const Noise fray(random, width, height, std::max(2, patch / 3));
    // One tile in kClearing of a forest stays ground, as the templates' forests have gaps: deer graze
    // within 6 tiles of their place, and in a closed forest they would starve.
    constexpr std::uint32_t kClearing = 20;
    constexpr std::array<int, 3> kForestShift = {130, 0, -130};  // Little, Normal, Much
    const int forest_line = (request.climate == 0 ? 470 : 580) + kForestShift[static_cast<std::size_t>(request.forest)];
    const auto& trees = request.climate == 0 ? ids::kForestNorth : ids::kForestSouth;
    // What every free tile of land gets: forest, or ground (0 until it is drawn).
    std::vector<std::uint32_t> cover(taken.size(), 0);
    std::vector<std::size_t> open;                      // the tiles of ground, row by row
    std::vector<std::uint8_t> ground(taken.size(), 0);  // 1: the tile is ground
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (taken[at(x, y)] != 0 || !map.land(x, y)) {
                continue;
            }
            if ((2 * forest.at(x, y) + fray.at(x, y)) / 3 >= forest_line && random.below(kClearing) != 0) {
                cover[at(x, y)] = request.trees.empty()
                                      ? pick(random, trees)
                                      : request.trees[random.below(static_cast<std::uint32_t>(request.trees.size()))];
            } else {
                open.push_back(at(x, y));
                ground[at(x, y)] = 1;
            }
        }
    }
    if (!request.ground.empty()) {
        // A climate of a package: its kinds of ground, each as often.
        for (const std::size_t i : open) {
            cover[i] = request.ground[random.below(static_cast<std::uint32_t>(request.ground.size()))];
        }
    } else {
        lay_ground(cover, open, width, height, request.climate & 1U, patch, random);
    }
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::uint32_t id = cover[at(x, y)];
            if (id == 0) {
                continue;
            }
            // Meadow and dry land in any rotation, as the templates; the forest as it grows.
            lay(id, x, y, ground[at(x, y)] != 0 ? static_cast<std::uint8_t>(random.below(4)) : std::uint8_t{0}, 0);
        }
    }
    island.layers.push_back(std::move(tiles));
    return island;
}

}  // namespace o1602::sim::shapes
