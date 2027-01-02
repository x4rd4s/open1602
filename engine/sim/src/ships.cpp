// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/sim/ships.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "annokit/core/file.hpp"

#include "o1602/sim/construction.hpp"
#include "o1602/sim/logistics.hpp"
#include "o1602/sim/pathfinding.hpp"
#include "o1602/sim/state_io.hpp"
#include "o1602/sim/vision.hpp"

namespace o1602::sim {

namespace {

constexpr std::uint32_t kReach = 5;            // Kontor and shipyard reach
constexpr std::int32_t kShipNear = 7;          // a ship reaches another ship
constexpr std::int32_t kPlanRadius = 80;       // ordinary plan
constexpr std::int32_t kFollowRadius = 40;     // re-plan towards a moving target (0x28)
constexpr std::int32_t kDetourRadius = 9;      // way round a ship ahead
constexpr std::int32_t kObstacleRange = 5;     // other ships in the planning grid
constexpr std::int32_t kTowerReach = 8;        // half side of the expensive square round a hostile tower
constexpr std::int32_t kLookAhead = 6;         // ships ahead
constexpr std::uint32_t kIdleMs = 1000;        // an idle ship decides again after a second
constexpr std::uint32_t kNoWayMs = 2000;       // after a plan without a way
constexpr std::uint32_t kBlockedMs = 10000;    // after a plan that only other ships blocked (S-121)
constexpr std::uint32_t kAheadWaitMs = 500;    // waits instead of a detour, 1 in 16
constexpr std::uint32_t kFollowMs = 2000;      // re-plan towards a moving target at most every 2 s
constexpr std::uint32_t kKontorStopMs = 3000;  // route stop at a Kontor with something requested
constexpr std::uint32_t kShipStopMs = 2000;    // route stop at a ship
constexpr std::uint8_t kMaxFailures = 2;       // the order is given up after the third failed plan

constexpr std::uint8_t kGiveUpsToComplain = 4;  // ships giving up a Kontor before its computer complains
constexpr std::int32_t kKontorComplaint = 16;   // reach of the count round the Kontor

constexpr std::uint32_t kTon = kStockUnitsPerTon;
constexpr std::size_t kMaxSteps = 64;  // decisions of one ship in one tick (a guard)
// A tile takes 6 250 000 * divisor / Speed microseconds straight, sqrt 2 times that diagonally
// (Speed * 32 / divisor in 1/10000 tile per 20 ms).
constexpr std::uint64_t kStraightUs = 6'250'000;
constexpr std::uint64_t kDiagonalUs = 8'838'835;

/// Piecewise linear table of the original's speed factors.
std::uint32_t interpolate(std::uint32_t i, std::initializer_list<std::pair<std::uint32_t, std::uint32_t>> points) {
    auto prev = *points.begin();
    for (const auto& p : points) {
        if (i <= p.first) {
            if (p.first == prev.first) {
                return p.second;
            }
            const auto span = static_cast<std::int64_t>(p.first - prev.first);
            const auto delta = static_cast<std::int64_t>(p.second) - static_cast<std::int64_t>(prev.second);
            return static_cast<std::uint32_t>(static_cast<std::int64_t>(prev.second) +
                                              delta * static_cast<std::int64_t>(i - prev.first) / span);
        }
        prev = p;
    }
    return prev.second;
}

bool in_circle(std::int32_t dx, std::int32_t dy, std::uint32_t radius) {
    const std::int32_t ax = dx < 0 ? -dx : dx;
    const std::int32_t ay = dy < 0 ? -dy : dy;
    if (ay > static_cast<std::int32_t>(radius)) {
        return false;
    }
    // The shared table: no allocation per call (TB-3). Larger circles are not used in the tick.
    if (radius <= 0xFF) {
        return ax <= circle_table(static_cast<std::uint8_t>(radius))[static_cast<std::size_t>(ay)];
    }
    return ax <= circle_half_widths(radius)[static_cast<std::size_t>(ay)];
}

std::int32_t tile_of(std::int32_t pos) noexcept {
    return pos >= 0 ? pos / kShipUnit : -1;
}

}  // namespace

namespace {

/// The water a ship reaches a building from: a circle round the centre of its footprint.
struct ReachArea {
    std::int32_t cx = 0;  ///< world tile of the centre
    std::int32_t cy = 0;
    std::int32_t odd_w = 0;  ///< 1 when the footprint is even wide: the half tile counts to the far side
    std::int32_t odd_h = 0;

    [[nodiscard]] bool contains(std::int32_t wx, std::int32_t wy) const {
        std::int32_t dx = wx - cx;
        std::int32_t dy = wy - cy;
        if (dx > 0) {
            dx -= odd_w;
        }
        if (dy > 0) {
            dy -= odd_h;
        }
        return in_circle(dx, dy, kReach);
    }
};

std::optional<ReachArea> reach_area(const World& world, const assets::BuildingTable& buildings, std::uint16_t island,
                                    std::uint32_t bx, std::uint32_t by) {
    if (island >= world.islands().size()) {
        return std::nullopt;
    }
    const WorldIsland& isl = world.islands()[island];
    if (!isl.map.contains(static_cast<std::int32_t>(bx), static_cast<std::int32_t>(by))) {
        return std::nullopt;
    }
    const MapCell& cell = isl.map.top(bx, by);
    const assets::BuildingType* b = cell.empty() ? nullptr : buildings.by_sprite(cell.sprite);
    std::uint32_t w = 1;
    std::uint32_t h = 1;
    if (b != nullptr) {
        rotated_size(*b, cell.rotation, w, h);
    }
    // Centre of the footprint; buildings of even size count the half tile towards the far side.
    return ReachArea{static_cast<std::int32_t>(isl.x + bx + (w - 1) / 2),
                     static_cast<std::int32_t>(isl.y + by + (h - 1) / 2), static_cast<std::int32_t>((w - 1) & 1U),
                     static_cast<std::int32_t>((h - 1) & 1U)};
}

}  // namespace

bool building_in_reach(const World& world, const assets::BuildingTable& buildings, std::uint16_t island,
                       std::uint32_t bx, std::uint32_t by, std::int32_t wx, std::int32_t wy) {
    const std::optional<ReachArea> area = reach_area(world, buildings, island, bx, by);
    return area && area->contains(wx, wy);
}

namespace {

/// A standing Kontor's origin on an island and its city.
struct KontorOrigin {
    TilePos at;
    std::uint8_t city;
};

/// The standing Kontors of an island, row by row. Kept per block of the map and taken again only
/// for the blocks whose revision changed (IslandMap::block_revision()), so ships asking every tick
/// scan no tiles while the island stands still.
// shortcut: a thread's cache keyed by map address, emptied when more islands than a world's come
// together (after many loaded games); a member of the world if it ever costs time.
constexpr std::size_t kMaxKontorCaches = 512;

const std::vector<KontorOrigin>& island_kontors(const IslandMap& map, const assets::BuildingTable& buildings) {
    struct Cache {
        const assets::BuildingTable* buildings = nullptr;
        std::vector<std::uint64_t> revisions;
        std::vector<std::vector<KontorOrigin>> blocks;
        std::vector<KontorOrigin> all;
    };
    thread_local std::unordered_map<const IslandMap*, Cache> caches;
    if (caches.size() > kMaxKontorCaches && !caches.contains(&map)) {
        caches.clear();
    }
    Cache& c = caches[&map];
    const std::size_t count = std::size_t{map.blocks_x()} * map.blocks_y();
    if (c.buildings != &buildings || c.revisions.size() != count) {
        c = Cache{&buildings, std::vector<std::uint64_t>(count, 0), std::vector<std::vector<KontorOrigin>>(count), {}};
    }
    bool changed = false;
    for (std::size_t b = 0; b < count; ++b) {
        if (c.revisions[b] == map.block_revision(b)) {
            continue;
        }
        c.revisions[b] = map.block_revision(b);
        changed = true;
        std::vector<KontorOrigin>& found = c.blocks[b];
        found.clear();
        const std::uint32_t x0 = static_cast<std::uint32_t>(b % map.blocks_x()) * IslandMap::kBlockSide;
        const std::uint32_t y0 = static_cast<std::uint32_t>(b / map.blocks_x()) * IslandMap::kBlockSide;
        for (std::uint32_t y = y0; y < std::min(y0 + IslandMap::kBlockSide, map.height()); ++y) {
            for (std::uint32_t x = x0; x < std::min(x0 + IslandMap::kBlockSide, map.width()); ++x) {
                const MapCell& cell = map.top(x, y);
                const assets::BuildingType* t = cell.empty() ? nullptr : buildings.by_sprite(cell.sprite);
                if (t == nullptr || cell.city == MapCell::kNoCity || t->prod_kind != prod::kKontor || t->destroyed) {
                    continue;
                }
                const SubTile sub = map.sub_tile(buildings, x, y);
                if (sub.origin_x == static_cast<std::int32_t>(x) && sub.origin_y == static_cast<std::int32_t>(y)) {
                    found.push_back(KontorOrigin{TilePos{sub.origin_x, sub.origin_y}, cell.city});
                }
            }
        }
    }
    if (changed) {
        c.all.clear();
        for (const auto& found : c.blocks) {
            c.all.insert(c.all.end(), found.begin(), found.end());
        }
        std::ranges::sort(c.all, [](const KontorOrigin& a, const KontorOrigin& b) {
            return a.at.y != b.at.y ? a.at.y < b.at.y : a.at.x < b.at.x;
        });
    }
    return c.all;
}

}  // namespace

bool city_kontor_in_reach(const World& world, const assets::BuildingTable& buildings, const City& city, std::int32_t wx,
                          std::int32_t wy) {
    if (!city.warehouse_x || !city.warehouse_y) {
        return false;
    }
    if (building_in_reach(world, buildings, city.island, *city.warehouse_x, *city.warehouse_y, wx, wy)) {
        return true;
    }
    if (!world.more_kontors() || city.island >= world.islands().size()) {
        return false;
    }
    // Further Kontors (Rules::more_kontors), standing ones: their origins lie near the ship, within
    // the reach and a Kontor's size.
    const WorldIsland& isl = world.islands()[city.island];
    const IslandMap& map = isl.map;
    constexpr auto kSearch = static_cast<std::int32_t>(kReach) + 8;
    const std::int32_t lx = wx - static_cast<std::int32_t>(isl.x);
    const std::int32_t ly = wy - static_cast<std::int32_t>(isl.y);
    if (lx < -kSearch || ly < -kSearch || lx >= static_cast<std::int32_t>(map.width()) + kSearch ||
        ly >= static_cast<std::int32_t>(map.height()) + kSearch) {
        return false;  // far from the island: no Kontor of it in reach
    }
    for (const KontorOrigin& k : island_kontors(map, buildings)) {
        if (k.city == city.index && std::abs(k.at.x - lx) <= kSearch && std::abs(k.at.y - ly) <= kSearch &&
            building_in_reach(world, buildings, city.island, static_cast<std::uint32_t>(k.at.x),
                              static_cast<std::uint32_t>(k.at.y), wx, wy)) {
            return true;
        }
    }
    return false;
}

std::vector<TilePos> city_kontors(const World& world, const assets::BuildingTable& buildings, const City& city) {
    std::vector<TilePos> out;
    if (!city.warehouse_x || !city.warehouse_y || city.island >= world.islands().size()) {
        return out;
    }
    out.push_back(TilePos{*city.warehouse_x, *city.warehouse_y});
    if (!world.more_kontors()) {
        return out;
    }
    for (const KontorOrigin& k : island_kontors(world.islands()[city.island].map, buildings)) {
        if (k.city == city.index && (k.at.x != *city.warehouse_x || k.at.y != *city.warehouse_y)) {
            out.push_back(k.at);
        }
    }
    return out;
}

std::optional<std::pair<std::int32_t, std::int32_t>> nearest_kontor(const World& world,
                                                                    const assets::BuildingTable& buildings,
                                                                    const City& city, std::int32_t wx,
                                                                    std::int32_t wy) {
    std::optional<std::pair<std::int32_t, std::int32_t>> best;
    std::int64_t best_d = 0;
    for (const TilePos& k : city_kontors(world, buildings, city)) {
        const WorldIsland& isl = world.islands()[city.island];
        const std::int32_t kx = static_cast<std::int32_t>(isl.x) + k.x;
        const std::int32_t ky = static_cast<std::int32_t>(isl.y) + k.y;
        const std::int64_t dx = kx - wx;
        const std::int64_t dy = ky - wy;
        if (const std::int64_t d = dx * dx + dy * dy; !best || d < best_d) {
            best = std::pair{kx, ky};
            best_d = d;
        }
    }
    return best;
}

const City* city_with_further_kontors(const World& world, const assets::BuildingTable& buildings) {
    // Ruins too, which are no ports (city_kontors): without the setting a ruin holds land as the
    // city's Kontor.
    for (std::size_t i = 0; i < world.islands().size(); ++i) {
        const IslandMap& map = world.islands()[i].map;
        const auto island = static_cast<std::uint16_t>(i);
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            for (std::uint32_t x = 0; x < map.width(); ++x) {
                const MapCell& cell = map.top(x, y);
                if (cell.empty() || cell.city == MapCell::kNoCity) {
                    continue;
                }
                const TilePos at{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)};
                if (further_kontor(world, buildings, island, cell.city, at)) {
                    return world.city(island, cell.city);
                }
            }
        }
    }
    return nullptr;
}

std::optional<std::size_t> kontor_in_reach(const World& world, const assets::BuildingTable& buildings, std::int32_t wx,
                                           std::int32_t wy) {
    for (std::size_t i = 0; i < world.cities().size(); ++i) {
        if (city_kontor_in_reach(world, buildings, world.cities()[i], wx, wy)) {
            return i;
        }
    }
    return std::nullopt;
}

std::optional<KontorSite> kontor_site_near(const World& world, const assets::BuildingTable& buildings, std::int32_t wx,
                                           std::int32_t wy) {
    constexpr std::int32_t kRadius = 4;
    constexpr std::int32_t kSide = 2 * kRadius + 1;
    if (wx < 0 || wy < 0 || !world.contains(static_cast<std::uint32_t>(wx), static_cast<std::uint32_t>(wy))) {
        return std::nullopt;
    }
    // The ship's tile must lie in an island's rectangle, water inside it included.
    const std::uint16_t index = world.cell(static_cast<std::uint32_t>(wx), static_cast<std::uint32_t>(wy)).island;
    if (index == World::kSea || index >= world.islands().size()) {
        return std::nullopt;
    }
    const WorldIsland& isl = world.islands()[index];
    const IslandMap& map = isl.map;
    // The circles of the island's markets and Kontors, at least 8 tiles.
    std::vector<std::pair<Catchment, std::uint8_t>> circles;
    for (std::uint32_t y = 0; y < map.height(); ++y) {
        for (std::uint32_t x = 0; x < map.width(); ++x) {
            const MapCell& c = map.top(x, y);
            const assets::BuildingType* b = c.empty() ? nullptr : buildings.by_sprite(c.sprite);
            if (b == nullptr || (b->prod_kind != prod::kMarket && b->prod_kind != prod::kKontor)) {
                continue;
            }
            const SubTile sub = map.sub_tile(buildings, x, y);
            if (sub.origin_x == static_cast<std::int32_t>(x) && sub.origin_y == static_cast<std::int32_t>(y)) {
                circles.emplace_back(catchment_of(*b, c.rotation, {sub.origin_x, sub.origin_y}),
                                     std::max<std::uint8_t>(b->radius, 8));
            }
        }
    }
    const auto claimed = [&](std::int32_t x, std::int32_t y) {
        return std::any_of(circles.begin(), circles.end(), [&](const auto& circle) {
            const Catchment& a = circle.first;
            std::int32_t dx = x - a.centre.x;
            std::int32_t dy = y - a.centre.y;
            if (dx > 0) {
                dx -= a.parity_x;
            }
            if (dy > 0) {
                dy -= a.parity_y;
            }
            return in_circle(dx, dy, circle.second);
        });
    };
    // The window round the ship cut to the disc: sea, surf and beach
    // can be passed, land claimed by a city cannot, unclaimed land is the goal. Beyond the
    // island's rectangle there is only open sea.
    enum class Cell : std::uint8_t { Blocked, Water, Goal };
    std::array<Cell, kSide * kSide> grid{};
    const std::vector<std::uint8_t>& half = circle_table(kRadius);
    for (std::int32_t dy = -kRadius; dy <= kRadius; ++dy) {
        for (std::int32_t dx = -kRadius; dx <= kRadius; ++dx) {
            Cell& cell = grid[static_cast<std::size_t>((dy + kRadius) * kSide + dx + kRadius)];
            const std::int32_t x = wx + dx;
            const std::int32_t y = wy + dy;
            if (std::abs(dx) > half[static_cast<std::size_t>(std::abs(dy))] || x < 0 || y < 0 ||
                !world.contains(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y))) {
                cell = Cell::Blocked;
                continue;
            }
            const std::int32_t lx = x - static_cast<std::int32_t>(isl.x);
            const std::int32_t ly = y - static_cast<std::int32_t>(isl.y);
            if (!map.contains(lx, ly)) {
                cell = Cell::Water;
                continue;
            }
            const MapCell& c = map.top(static_cast<std::uint32_t>(lx), static_cast<std::uint32_t>(ly));
            const assets::BuildingType* b = c.empty() ? nullptr : buildings.by_sprite(c.sprite);
            const std::int32_t k = b != nullptr ? b->kind : kind::kSea;
            if ((k >= kind::kSea && k <= kind::kBeachVariant) || k == kind::kBeachRuin) {
                cell = Cell::Water;
            } else {
                cell = claimed(lx, ly) ? Cell::Blocked : Cell::Goal;
            }
        }
    }
    // A search from the ship's tile: eight neighbours, a diagonal step only between
    // two open sides; the first goal reached is the site.
    const auto open = [&](std::int32_t x, std::int32_t y) {
        return x >= 0 && y >= 0 && x < kSide && y < kSide &&
               grid[static_cast<std::size_t>(y * kSide + x)] != Cell::Blocked;
    };
    std::array<bool, kSide * kSide> seen{};
    std::array<std::pair<std::int32_t, std::int32_t>, kSide * kSide> queue{};
    std::size_t head = 0;
    std::size_t tail = 0;
    queue[tail++] = {kRadius, kRadius};
    seen[static_cast<std::size_t>(kRadius * kSide + kRadius)] = true;
    constexpr std::array<std::array<std::int32_t, 2>, 8> kSteps{
        {{0, -1}, {1, 0}, {0, 1}, {-1, 0}, {1, -1}, {1, 1}, {-1, 1}, {-1, -1}}};
    while (head < tail) {
        const auto [x, y] = queue[head++];
        if (grid[static_cast<std::size_t>(y * kSide + x)] == Cell::Goal) {
            return KontorSite{index, static_cast<std::uint32_t>(wx + x - kRadius - static_cast<std::int32_t>(isl.x)),
                              static_cast<std::uint32_t>(wy + y - kRadius - static_cast<std::int32_t>(isl.y))};
        }
        for (const auto& [sx, sy] : kSteps) {
            const std::int32_t nx = x + sx;
            const std::int32_t ny = y + sy;
            if (!open(nx, ny) || seen[static_cast<std::size_t>(ny * kSide + nx)] ||
                (sx != 0 && sy != 0 && (!open(x + sx, y) || !open(x, y + sy)))) {
                continue;
            }
            seen[static_cast<std::size_t>(ny * kSide + nx)] = true;
            queue[tail++] = {nx, ny};
        }
    }
    return std::nullopt;
}

bool kontor_open(const World& world, const assets::BuildingTable& buildings, const City& city) {
    if (!city.warehouse_x || !city.warehouse_y) {
        return false;
    }
    const auto b = building_at(world, buildings, city.island, {*city.warehouse_x, *city.warehouse_y});
    if (!b || !b->type->destroyed) {
        return true;
    }
    const Player* owner = world.player(city.owner);
    return owner != nullptr && owner->active() &&
           (owner->role == PlayerRole::Human || owner->role == PlayerRole::Computer);
}

Fleet::Fleet(World& world, const assets::BuildingTable& buildings, const assets::FigureTable& figures,
             const Rules& rules)
    : m_world(&world), m_buildings(&buildings), m_figures(&figures), m_rules(&rules) {
    m_sea.rebuild(world, buildings);
    for (Ship& s : world.ships()) {
        const assets::FigureType* type = type_of(s);
        // Older files have no health; a sinking ship has 0 on purpose and keeps it, or a game loaded
        // during a sea battle would differ from the running one until the ship is gone.
        if (type != nullptr && ((s.health == 0 && !s.sinking) || s.health > type->ship.max_health) &&
            type->ship.max_health != 0) {
            s.health = type->ship.max_health;
        }
        if (s.cargo.empty()) {
            s.cargo.resize(type != nullptr && type->ship.cargo_slots != 0 ? type->ship.cargo_slots : 1U);
        } else if (type != nullptr && type->ship.cargo_slots != 0) {
            // A file played with other holds than it was saved with (Rules::large_ship_holds).
            fit_holds(s, type->ship.cargo_slots);
        }
        if (world.simulation_state().empty()) {
            // An original savegame keeps no island for its ships; a game saved by Open1602 does.
            s.near_island = 0xFFFF;
            update_island(s);
        }
    }
    // The original starts the names at rand(); a copy of the generator, so that
    // making a Simulation does not change the game.
    Random names = world.random(RandomStream::Ships);
    m_name_index = names.next();
}

void fit_holds(Ship& ship, std::size_t holds) {
    if (ship.cargo.size() < holds) {
        ship.cargo.resize(holds);
        return;
    }
    std::size_t free = 0;
    for (std::size_t h = holds; h < ship.cargo.size(); ++h) {
        if (ship.cargo[h].ware == 0) {
            continue;
        }
        while (free < holds && ship.cargo[free].ware != 0) {
            ++free;
        }
        if (free == holds) {
            return;  // full: the goods keep their holds
        }
        ship.cargo[free] = ship.cargo[h];
        ship.cargo[h] = CargoSlot{};
    }
}

// ---- Data of ships -----------------------------------------------------------------------------

const assets::FigureType* Fleet::type_of(const Ship& ship) const {
    return m_figures->get(ship.figure);
}

std::size_t usable_holds(const Ship& ship, const assets::FigureTable& figures) {
    const assets::FigureType* t = figures.get(ship.figure);
    const std::size_t n = t != nullptr && t->ship.cargo_slots != 0 ? t->ship.cargo_slots : ship.cargo.size();
    return std::min(n, ship.cargo.size());
}

std::size_t units_per_hold(const Ship& ship, const assets::FigureTable& figures) {
    const assets::FigureType* t = figures.get(ship.figure);
    return t != nullptr && t->ship.units_per_hold > 1 ? 2 : 1;
}

std::size_t free_berths(const Ship& ship, const assets::FigureTable& figures) {
    const std::size_t per = units_per_hold(ship, figures);
    std::size_t n = 0;
    for (const CargoSlot& c : std::span<const CargoSlot>(ship.cargo.data(), usable_holds(ship, figures))) {
        n += c.ware == 0 ? per : units_in(c) == 1 ? per - 1 : 0;
    }
    return n;
}

bool stow_unit(Ship& ship, std::uint32_t figure, std::uint32_t health, const assets::FigureTable& figures) {
    const assets::FigureType* type = figures.get(figure);
    if (type == nullptr) {
        return false;
    }
    CargoSlot unit;
    unit.amount = health;
    if (assets::FigureTable::unit_variant(figure)) {
        unit.ware = unit_ware(figure);
    } else {
        // A unit of a package: the hold shows the original's unit of its kind.
        const auto kind = static_cast<std::size_t>(std::clamp(type->kind, 1, 4) - 1);
        unit.ware = unit_ware(figure::kUnitFamilies[kind]);
        unit.unit = figure;
    }
    const std::span<CargoSlot> holds(ship.cargo.data(), usable_holds(ship, figures));
    if (units_per_hold(ship, figures) > 1) {
        const auto half = std::ranges::find_if(
            holds, [&](const CargoSlot& c) { return units_in(c) == 1 && c.ware == unit.ware && c.unit == unit.unit; });
        if (half != holds.end()) {
            half->second = health;
            return true;
        }
    }
    const auto empty = std::ranges::find(holds, std::uint8_t{0}, &CargoSlot::ware);
    if (empty == holds.end()) {
        return false;
    }
    *empty = unit;
    return true;
}

std::vector<std::uint32_t> fit_aboard(const World& world, Ship ship, std::vector<std::uint32_t> soldiers,
                                      std::size_t max, const assets::FigureTable& figures) {
    max = std::min(max, free_berths(ship, figures));
    if (units_per_hold(ship, figures) < 2) {
        soldiers.resize(std::min(soldiers.size(), max));
        return soldiers;
    }
    // One a half-filled hold waits for, else one with a second of its type, else the first.
    std::vector<std::uint32_t> out;
    const auto figure = [&](std::uint32_t id) { return world.soldier(id)->figure; };
    while (!soldiers.empty() && out.size() < max) {
        auto pick = std::ranges::find_if(soldiers, [&](std::uint32_t id) {
            return std::ranges::any_of(
                ship.cargo, [&](const CargoSlot& c) { return units_in(c) == 1 && hold_unit(c) == figure(id); });
        });
        if (pick == soldiers.end()) {
            pick = std::ranges::find_if(soldiers, [&](std::uint32_t id) {
                return std::ranges::count_if(soldiers, [&](std::uint32_t o) { return figure(o) == figure(id); }) > 1;
            });
        }
        if (pick == soldiers.end()) {
            pick = soldiers.begin();
        }
        if (stow_unit(ship, figure(*pick), 1, figures)) {
            out.push_back(*pick);
        }
        soldiers.erase(pick);
    }
    return out;
}

std::size_t fullest_hold(const Ship& ship, const assets::FigureTable& figures) {
    std::size_t best = 0;
    std::uint32_t most = 0;
    for (std::size_t h = usable_holds(ship, figures); h-- > 0;) {
        const CargoSlot& slot = ship.cargo[h];
        if (slot.ware != 0 && slot.amount > most) {
            most = slot.amount;
            best = h;
        }
    }
    return best;
}

std::size_t usable_route_entries(const Ship& ship, const assets::FigureTable& figures) {
    return std::clamp(usable_holds(ship, figures), RouteStop::kOriginalEntries, RouteStop::kEntries);
}

std::size_t Fleet::holds(const Ship& ship) const {
    return usable_holds(ship, *m_figures);
}

std::uint32_t Fleet::space_for(const Ship& ship, std::uint8_t ware, std::uint8_t hold) const {
    std::uint32_t space = 0;
    const std::uint32_t capacity = hold_capacity(ship);
    const std::size_t n = holds(ship);
    for (std::size_t i = 0; i < n; ++i) {
        if (hold != 0xFF && i != hold) {
            continue;
        }
        const CargoSlot& c = ship.cargo[i];
        if (c.ware == 0) {
            space += capacity;
        } else if (c.ware == ware && c.amount < capacity) {
            space += capacity - c.amount;
        }
    }
    return space;
}

void Fleet::add_cargo(Ship& ship, std::uint8_t ware, std::uint32_t amount, std::uint16_t price) const {
    const std::size_t n = holds(ship);
    const std::uint32_t capacity = hold_capacity(ship);
    // Holds of the same ware first, then empty ones, each in order.
    for (int pass = 0; pass < 2 && amount != 0; ++pass) {
        for (std::size_t i = 0; i < n && amount != 0; ++i) {
            CargoSlot& c = ship.cargo[i];
            const bool same = pass == 0 && c.ware == ware;
            const bool empty = pass == 1 && c.ware == 0;
            if (!same && !empty) {
                continue;
            }
            const std::uint32_t room = capacity > c.amount ? capacity - c.amount : 0U;
            const std::uint32_t put = std::min(room, amount);
            if (put == 0) {
                continue;
            }
            if (empty) {
                c = CargoSlot{ware, put, price};
            } else {
                const std::uint64_t value = std::uint64_t{c.price} * c.amount + std::uint64_t{price} * put;
                c.amount += put;
                c.price = static_cast<std::uint16_t>(value / c.amount);
            }
            amount -= put;
        }
    }
}

std::uint32_t Fleet::space_in(const Ship& ship, std::uint8_t ware, std::span<const std::uint8_t> order) const {
    std::uint32_t space = 0;
    const std::uint32_t capacity = hold_capacity(ship);
    const std::size_t n = holds(ship);
    for (const std::uint8_t i : order) {
        if (i >= n) {
            continue;
        }
        const CargoSlot& c = ship.cargo[i];
        if (c.ware == 0) {
            space += capacity;
        } else if (c.ware == ware && c.amount < capacity) {
            space += capacity - c.amount;
        }
    }
    return space;
}

void Fleet::add_cargo_in(Ship& ship, std::uint8_t ware, std::uint32_t amount, std::uint16_t price,
                         std::span<const std::uint8_t> order) {
    const std::size_t n = holds(ship);
    const std::uint32_t capacity = hold_capacity(ship);
    for (const std::uint8_t i : order) {
        if (amount == 0) {
            break;
        }
        if (i >= n) {
            continue;
        }
        CargoSlot& c = ship.cargo[i];
        if (c.ware != 0 && c.ware != ware) {
            continue;
        }
        const std::uint32_t room = capacity > c.amount ? capacity - c.amount : 0U;
        const std::uint32_t put = std::min(room, amount);
        if (put == 0) {
            continue;
        }
        if (c.ware == 0) {
            c = CargoSlot{ware, put, price};
        } else {
            const std::uint64_t value = std::uint64_t{c.price} * c.amount + std::uint64_t{price} * put;
            c.amount += put;
            c.price = static_cast<std::uint16_t>(value / c.amount);
        }
        amount -= put;
    }
}

std::uint32_t Fleet::remove_cargo_in(Ship& ship, std::uint8_t ware, std::uint32_t amount,
                                     std::span<const std::uint8_t> order) {
    std::uint32_t taken = 0;
    const std::size_t n = holds(ship);
    for (const std::uint8_t i : order) {
        if (taken >= amount) {
            break;
        }
        if (i >= n || ship.cargo[i].ware != ware) {
            continue;
        }
        CargoSlot& c = ship.cargo[i];
        const std::uint32_t t = std::min(c.amount, amount - taken);
        c.amount -= t;
        taken += t;
        if (c.amount == 0) {
            c = CargoSlot{};
        }
    }
    return taken;
}

std::uint32_t Fleet::cheat_cargo(std::uint32_t id, std::uint8_t ware, std::uint32_t amount) {
    Ship* ship = m_world->ship(id);
    if (ship == nullptr) {
        return 0;
    }
    const std::uint32_t put = std::min(amount, space_for(*ship, ware));
    add_cargo(*ship, ware, put, 0);
    return put;
}

bool Fleet::cheat_cannon(std::uint32_t id) {
    Ship* ship = m_world->ship(id);
    const assets::FigureType* type = ship != nullptr ? type_of(*ship) : nullptr;
    if (type == nullptr || ship->cannons >= type->ship.max_cannons) {
        return false;
    }
    ++ship->cannons;
    return true;
}

std::uint32_t Fleet::remove_cargo(Ship& ship, std::uint8_t ware, std::uint32_t amount, std::uint8_t hold) const {
    std::uint32_t taken = 0;
    const std::size_t n = holds(ship);
    for (std::size_t i = 0; i < n && taken < amount; ++i) {
        CargoSlot& c = ship.cargo[i];
        if (c.ware != ware || (hold != 0xFF && i != hold)) {
            continue;
        }
        const std::uint32_t t = std::min(c.amount, amount - taken);
        c.amount -= t;
        taken += t;
        if (c.amount == 0) {
            c.ware = 0;
        }
    }
    return taken;
}

std::uint32_t Fleet::run_us(const Ship& ship, std::uint8_t direction, std::uint8_t tiles) const {
    if (ship.cart()) {
        return cart_run_us(ship, direction) * std::max<std::uint32_t>(1, tiles);
    }
    const assets::FigureType* t = type_of(ship);
    const std::uint32_t speed = t != nullptr && t->speed != 0 ? t->speed : 500U;
    // Speed divisor of damage and load: 32 = full speed, 96 = a third.
    std::uint32_t h = 128;
    if (t != nullptr && t->ship.max_health != 0) {
        h = std::min<std::uint32_t>(128, ship.health * 128 / t->ship.max_health);
    }
    std::uint64_t load = 0;
    const std::size_t n = holds(ship);
    for (std::size_t i = 0; i < n; ++i) {
        const CargoSlot& c = ship.cargo[i];
        if (c.ware != 0) {
            load += is_soldier_ware(c.ware) ? (c.amount + c.second) / 2 : c.amount;  // soldiers weigh half
        }
    }
    const std::uint64_t capacity = std::max<std::uint64_t>(1, n * std::uint64_t{kHoldCapacity});
    const auto l = static_cast<std::uint32_t>(std::min<std::uint64_t>(128, load * 128 / capacity));
    const std::uint32_t hf = interpolate(h, {{0, 384}, {25, 256}, {64, 192}, {96, 160}, {128, 128}});
    // A figure may be slowed less by its load (figures.toml `load_slowdown`, percent of the original's).
    const std::uint32_t slowdown = t != nullptr ? t->ship.load_slowdown : 100U;
    const std::uint32_t lf =
        128 + (interpolate(l, {{0, 128}, {38, 140}, {64, 160}, {96, 192}, {128, 256}}) - 128) * slowdown / 100;
    const std::uint32_t f = std::min<std::uint32_t>(384, hf * lf / 128);
    const std::uint32_t divisor = std::max<std::uint32_t>(1, f * 32 / 128);
    const std::uint64_t per_tile = ((direction & 1U) != 0 ? kDiagonalUs : kStraightUs) * divisor / speed;
    return static_cast<std::uint32_t>(std::max<std::uint64_t>(1, per_tile * tiles));
}

std::uint32_t Fleet::speed_milli(const Ship& ship) const {
    const std::uint32_t us = run_us(ship, 0, 1);
    return us != 0 ? static_cast<std::uint32_t>(1'000'000'000ULL / us) : 0;
}

std::uint32_t Fleet::fleet_size(PlayerId player) const {
    std::uint32_t n = 0;
    for (const Ship& s : m_world->ships()) {
        n += s.owner == player && !s.cart() ? 1U : 0U;  // a cart is no ship of the fleet's limit
    }
    for (const CostBuilding& y : m_world->cost_buildings()) {
        if (y.kind != CostBuilding::Kind::Shipyard || y.order == CostBuilding::kNoOrder ||
            y.island >= m_world->islands().size()) {
            continue;
        }
        const WorldIsland& isl = m_world->islands()[y.island];
        if (isl.map.contains(y.x, y.y) && isl.map.top(y.x, y.y).owner == player) {
            ++n;
        }
    }
    return n;
}

// ---- Targets -----------------------------------------------------------------------------------

bool Fleet::target_valid(const Target& t) const {
    switch (t.kind) {
        case Target::Kind::None:
            return false;
        case Target::Kind::Position:
            return m_world->contains(t.x, t.y);
        case Target::Kind::City: {
            const City* c = m_world->city(t.island, t.city);
            return c != nullptr && c->warehouse_x && c->warehouse_y;
        }
        case Target::Kind::Ship: {
            const Ship* s = m_world->ship(t.ship);
            return s != nullptr && !s->cart();  // ships do not sail to a cart on land
        }
        case Target::Kind::Soldier:
            return m_world->soldier(t.ship) != nullptr;
        case Target::Kind::Spot:
            return m_world->contains(t.x / 2, t.y / 2);
        case Target::Kind::Building:
            return t.island < m_world->islands().size() &&
                   m_world->islands()[t.island].map.contains(static_cast<std::int32_t>(t.x),
                                                             static_cast<std::int32_t>(t.y)) &&
                   !m_world->islands()[t.island].map.top(t.x, t.y).empty();
    }
    return false;
}

std::optional<std::pair<std::int32_t, std::int32_t>> Fleet::target_point(const Ship& ship, const Target& t) const {
    switch (t.kind) {
        case Target::Kind::Position:
            return std::pair{static_cast<std::int32_t>(t.x), static_cast<std::int32_t>(t.y)};
        case Target::Kind::City: {
            const City* c = m_world->city(t.island, t.city);
            if (c == nullptr) {
                return std::nullopt;
            }
            // The course search docks at the Kontor nearest by the way once one is in its window
            // (goal_of); until then it heads for the nearest in a straight line, the first on a tie.
            return nearest_kontor(*m_world, *m_buildings, *c, ship.x, ship.y);
        }
        case Target::Kind::Ship:
            if (const Ship* s = m_world->ship(t.ship)) {
                return std::pair{static_cast<std::int32_t>(s->x), static_cast<std::int32_t>(s->y)};
            }
            return std::nullopt;
        case Target::Kind::Soldier:
            if (const Soldier* s = m_world->soldier(t.ship)) {
                return std::pair{s->pos_x / kPosUnit, s->pos_y / kPosUnit};
            }
            return std::nullopt;
        case Target::Kind::Spot:
            return std::pair{static_cast<std::int32_t>(t.x / 2), static_cast<std::int32_t>(t.y / 2)};
        case Target::Kind::Building: {
            if (t.island >= m_world->islands().size()) {
                return std::nullopt;
            }
            const WorldIsland& isl = m_world->islands()[t.island];
            return std::pair{static_cast<std::int32_t>(isl.x + t.x), static_cast<std::int32_t>(isl.y + t.y)};
        }
        case Target::Kind::None:
            break;
    }
    return std::nullopt;
}

namespace {

/// Whether a ship on tile (x, y) has reached the target. The planner aims at the same tiles, so a
/// course ends where this holds. A position on land is reached at the water nearest to it within
/// the Kontor reach, where the original's ship stops too, up to the beach; the original then never
/// arrives (exactly the tile) and gives the order up (S-071). Without water there, anywhere in
/// the reach.
/// A position as a goal: the tile itself when it is water, otherwise the water tiles nearest to it
/// within reach (all of them when there is none).
struct PositionGoal {
    std::int32_t tx = 0;
    std::int32_t ty = 0;
    bool water = false;
    std::int32_t nearest = -1;  ///< squared distance of the nearest water within reach, -1 none

    static PositionGoal of(const SeaMap& sea, const Target& t) {
        PositionGoal g;
        g.tx = static_cast<std::int32_t>(t.x);
        g.ty = static_cast<std::int32_t>(t.y);
        g.water = sea.sailable(g.tx, g.ty);
        if (g.water) {
            return g;
        }
        constexpr auto r = static_cast<std::int32_t>(kReach);
        for (std::int32_t dy = -r; dy <= r; ++dy) {
            for (std::int32_t dx = -r; dx <= r; ++dx) {
                const std::int32_t d = dx * dx + dy * dy;
                if ((g.nearest < 0 || d < g.nearest) && in_circle(dx, dy, kReach) &&
                    sea.sailable(g.tx + dx, g.ty + dy)) {
                    g.nearest = d;
                }
            }
        }
        return g;
    }

    bool operator()(std::int32_t x, std::int32_t y) const {
        if (water) {
            return x == tx && y == ty;
        }
        if (!in_circle(x - tx, y - ty, kReach)) {
            return false;
        }
        const std::int32_t d = (x - tx) * (x - tx) + (y - ty) * (y - ty);
        return nearest < 0 || d <= nearest;
    }
};

bool reached(const World& world, const assets::BuildingTable& buildings, const SeaMap& sea, const Target& t,
             std::int32_t x, std::int32_t y) {
    switch (t.kind) {
        case Target::Kind::Position: {
            const auto tx = static_cast<std::int32_t>(t.x);
            const auto ty = static_cast<std::int32_t>(t.y);
            if (!sea.sailable(tx, ty) && !in_circle(x - tx, y - ty, kReach)) {
                return false;  // spares looking for the nearest water
            }
            return PositionGoal::of(sea, t)(x, y);
        }
        case Target::Kind::City: {
            const City* c = world.city(t.island, t.city);
            return c != nullptr && city_kontor_in_reach(world, buildings, *c, x, y);
        }
        case Target::Kind::Ship: {
            const Ship* s = world.ship(t.ship);
            return s != nullptr && sea_distance(s->x - x, s->y - y) < kShipNear;
        }
        case Target::Kind::Soldier: {
            const Soldier* s = world.soldier(t.ship);
            return s != nullptr && sea_distance(s->pos_x / kPosUnit - x, s->pos_y / kPosUnit - y) < kShipNear;
        }
        case Target::Kind::Spot:
            return in_circle(x - static_cast<std::int32_t>(t.x / 2), y - static_cast<std::int32_t>(t.y / 2), kReach);
        case Target::Kind::Building:
            return building_in_reach(world, buildings, t.island, t.x, t.y, x, y);
        case Target::Kind::None:
            break;
    }
    return false;
}

/// `reached` for one target as a test of many tiles: what does not depend on the tile is looked
/// up once (the course search asks for every tile it visits). The world must not change while
/// the test is in use.
std::function<bool(std::int32_t, std::int32_t)> goal_of(const World& world, const assets::BuildingTable& buildings,
                                                        const SeaMap& sea, const Target& t) {
    const auto none = [](std::int32_t, std::int32_t) { return false; };
    switch (t.kind) {
        case Target::Kind::Position:
            return PositionGoal::of(sea, t);
        case Target::Kind::City: {
            const City* c = world.city(t.island, t.city);
            if (c == nullptr || !c->warehouse_x || !c->warehouse_y) {
                return none;
            }
            // The water of any of its Kontors (more than the first with Rules::more_kontors): the
            // course search takes the cheapest goal first, so a ship docks at the Kontor nearest by
            // its way.
            std::vector<ReachArea> areas;
            for (const TilePos& k : city_kontors(world, buildings, *c)) {
                if (const std::optional<ReachArea> area = reach_area(
                        world, buildings, t.island, static_cast<std::uint32_t>(k.x), static_cast<std::uint32_t>(k.y))) {
                    areas.push_back(*area);
                }
            }
            if (areas.empty()) {
                return none;
            }
            return [areas = std::move(areas)](std::int32_t x, std::int32_t y) {
                return std::any_of(areas.begin(), areas.end(), [&](const ReachArea& a) { return a.contains(x, y); });
            };
        }
        case Target::Kind::Building: {
            const std::optional<ReachArea> area = reach_area(world, buildings, t.island, t.x, t.y);
            if (!area) {
                return none;
            }
            return [a = *area](std::int32_t x, std::int32_t y) { return a.contains(x, y); };
        }
        case Target::Kind::Ship: {
            const Ship* s = world.ship(t.ship);
            if (s == nullptr) {
                return none;
            }
            return [sx = s->x, sy = s->y](std::int32_t x, std::int32_t y) {
                return sea_distance(sx - x, sy - y) < kShipNear;
            };
        }
        case Target::Kind::Soldier: {
            const Soldier* s = world.soldier(t.ship);
            if (s == nullptr) {
                return none;
            }
            return [sx = s->pos_x / kPosUnit, sy = s->pos_y / kPosUnit](std::int32_t x, std::int32_t y) {
                return sea_distance(sx - x, sy - y) < kShipNear;
            };
        }
        case Target::Kind::Spot:
            return [cx = static_cast<std::int32_t>(t.x / 2), cy = static_cast<std::int32_t>(t.y / 2)](
                       std::int32_t x, std::int32_t y) { return in_circle(x - cx, y - cy, kReach); };
        case Target::Kind::None:
            break;
    }
    return none;
}

}  // namespace

bool Fleet::at_target(const Ship& ship, const Target& target) const {
    if (ship.cart()) {
        return cart_at(ship, target);
    }
    return reached(*m_world, *m_buildings, m_sea, target, ship.x, ship.y);
}

// ---- Ships nearby (TB-4) ------------------------------------------------------------------------

void Fleet::build_squares() {
    const std::vector<Ship>& ships = m_world->ships();
    m_square_cols = (m_world->width() + kSquareTiles - 1) / kSquareTiles + 1;
    m_square_rows = (m_world->height() + kSquareTiles - 1) / kSquareTiles + 1;
    m_squares.rebuild(std::size_t{m_square_cols} * m_square_rows, ships.size(), [&](std::size_t i) {
        const std::uint32_t col = std::min<std::uint32_t>(ships[i].x / kSquareTiles, m_square_cols - 1);
        const std::uint32_t row = std::min<std::uint32_t>(ships[i].y / kSquareTiles, m_square_rows - 1);
        return row * m_square_cols + col;
    });
    m_squares_valid = true;
}

template <class Visit>
void Fleet::near_ships(std::int32_t x, std::int32_t y, std::int32_t range, Visit&& visit) const {
    const std::vector<Ship>& ships = m_world->ships();
    // Trade carts drive on land: no ship meets them.
    if (!m_squares_valid) {
        for (const Ship& o : ships) {
            if (!o.cart() && visit(o)) {
                return;
            }
        }
        return;
    }
    const auto clamp = [](std::int32_t v, std::uint32_t n) {
        return static_cast<std::uint32_t>(std::clamp<std::int32_t>(v, 0, static_cast<std::int32_t>(n) - 1));
    };
    const std::int32_t reach = range + kSquareSlack;
    const std::uint32_t c0 = clamp((x - reach) / kSquareTiles - ((x - reach) < 0 ? 1 : 0), m_square_cols);
    const std::uint32_t c1 = clamp((x + reach) / kSquareTiles, m_square_cols);
    const std::uint32_t r0 = clamp((y - reach) / kSquareTiles - ((y - reach) < 0 ? 1 : 0), m_square_rows);
    const std::uint32_t r1 = clamp((y + reach) / kSquareTiles, m_square_rows);
    m_near.clear();
    for (std::uint32_t row = r0; row <= r1; ++row) {
        for (std::uint32_t col = c0; col <= c1; ++col) {
            m_squares.any(std::size_t{row} * m_square_cols + col, [&](std::uint32_t i) {
                m_near.push_back(i);
                return false;
            });
        }
    }
    // In the order of the ship list, as the scans over all ships were.
    std::sort(m_near.begin(), m_near.end());
    for (const std::uint32_t i : m_near) {
        if (i < ships.size() && !ships[i].cart() && visit(ships[i])) {
            return;
        }
    }
    for (std::size_t i = m_squares.size(); i < ships.size(); ++i) {
        if (!ships[i].cart() && visit(ships[i])) {
            return;
        }
    }
}

// ---- Movement ----------------------------------------------------------------------------------

void Fleet::tick(std::uint32_t dt_ms) {
    const std::uint32_t budget = dt_ms * 1000U;
    m_plans_left = kPlansPerTick;
    m_tick_ms = dt_ms;
    build_squares();
    // By id, so that a ship added on the way could not break the loop.
    m_ids.clear();
    for (const Ship& s : m_world->ships()) {
        m_ids.push_back(s.id);
    }
    for (const std::uint32_t id : m_ids) {
        if (Ship* s = m_world->ship(id)) {
            advance(*s, budget);
        }
    }
    m_squares_valid = false;
    // Sunk ships are gone with their cargo. The wreck the original leaves
    // for about 22 s is only a picture (render::CombatEffects).
    m_world->erase_ships([](const Ship& s) { return s.sinking && s.owner == kNoPlayer; });
    trader_tick(dt_ms);
    yards_tick(dt_ms);
    pirates_tick(dt_ms);
    explore_tick();
}

void Fleet::hit(std::uint32_t id, std::uint32_t damage, PlayerId attacker, bool by_pirates) {
    Ship* ship = m_world->ship(id);
    if (ship == nullptr || ship->sinking) {
        return;
    }
    const assets::FigureType* t = type_of(*ship);
    const std::uint32_t max = t != nullptr && t->ship.max_health != 0 ? t->ship.max_health : 1U;
    const std::uint32_t health = ship->health != 0 ? std::min(ship->health, max) : max;
    if (health <= damage) {
        ship->health = 0;  // the original keeps the old value until the sink command (M-015)
        sink(*ship, attacker);
        return;
    }
    ship->health = health - damage;
    m_events.push_back(ShipEvent{ShipEvent::Kind::Attacked, ship->id, ship->owner, 0, attacker, 0, by_pirates ? 1 : 0});
    const Player* owner = m_world->player(ship->owner);
    // Open1602: an improved computer's ship (Rules::bugs.classic_ai off) fights back, as a player's
    // can, where it is a match for the pirates near it: as many cannons as the strongest of them
    // and half its health left. Weaker, it shows the white flag: fighting with a cannon or two it
    // lost the ship instead of the load (311 ships sunk against 21 pirates in ten games).
    bool fights_back = by_pirates && ship->cannons != 0 && owner != nullptr && owner->role == PlayerRole::Computer &&
                       m_world->behaviour(*owner) == FactionBehaviour::Settlers && m_rules != nullptr &&
                       !m_rules->bugs.classic_ai && ship->health * 2 >= max;
    if (fights_back) {
        constexpr std::int32_t kNear = 12;  // tiles
        for (const Ship& o : m_world->ships()) {
            if (o.owner == attacker && !o.sinking && std::abs(o.x - ship->x) <= kNear &&
                std::abs(o.y - ship->y) <= kNear && o.cannons > ship->cannons) {
                fights_back = false;
                break;
            }
        }
    }
    if (by_pirates && !ship->held && !fights_back && owner != nullptr && owner->role != PlayerRole::Human &&
        m_world->behaviour(*owner) != FactionBehaviour::Pirates) {
        // A computer's, the trader's or the natives' ship surrenders at once.
        ship->held = true;
        ship->plundered = false;
        ship->motion.path.clear();
        ship->motion.path_index = 0;
        m_events.push_back(ShipEvent{ShipEvent::Kind::WhiteFlag, ship->id, ship->owner});
    }
}

void Fleet::sink(Ship& ship, PlayerId attacker) {
    if (ship.sinking) {
        return;
    }
    // The computers' trace (O1602_AI_LOG) names each ship that goes down, what it was ordered to and
    // who sank it; it only writes.
    static const bool logging = annokit::core::environment_variable("O1602_AI_LOG").has_value();
    if (logging) {
        std::fprintf(
            stderr, "[ai %u %llus] ship %u sinks: figure %u, %u cannons, at %u,%u, order %u/%u, by player %u\n",
            ship.owner, static_cast<unsigned long long>(m_world->time_ms() / 1000), ship.id, ship.figure,
            unsigned{ship.cannons}, ship.x, ship.y, static_cast<unsigned>(ship.order.kind), ship.order.ship, attacker);
    }
    // The ship stops, turns to the nearest odd heading and goes down.
    ship.sinking = true;
    ship.held = false;
    trader_leave(ship);
    ship.queue.clear();
    ship.route.active = false;
    ship.repairing = false;
    ship.explore_steps = 0;
    leave_yard(ship);
    ShipMotion& m = ship.motion;
    m.path.clear();
    m.path_index = 0;
    ship.place(ship.x, ship.y);
    const auto heading = static_cast<std::uint8_t>((ship.direction & ~1U) + 1U);
    const assets::FigureType* t = type_of(ship);
    const std::uint32_t turn = t != nullptr ? t->ship.turn_ms : 0U;
    const std::uint32_t sink_ms = t != nullptr && t->ship.sink_ms != 0 ? t->ship.sink_ms : 3000U;
    const std::uint32_t steps = (heading - ship.direction) & 7U;
    ship.direction = static_cast<std::uint8_t>(heading & 7U);
    m.phase = ShipMotion::Phase::Sinking;
    m.elapsed_us = 0;
    m.duration_us = (steps * turn + sink_ms) * 1000U;
    // The score's counters: the soldiers aboard go down with the ship.
    std::uint32_t soldiers = 0;
    for (const CargoSlot& c : ship.cargo) {
        soldiers += units_in(c);
    }
    if (ship.cart()) {
        // A destroyed trade cart is no lost or sunk ship of the score.
        m_events.push_back(ShipEvent{ShipEvent::Kind::Sunk, ship.id, ship.owner, 0, attacker});
        return;
    }
    if (Player* owner = m_world->player(ship.owner)) {
        add_count(owner->ships_lost, 1);
        add_count(owner->soldiers_lost, soldiers);
    }
    Player* by = m_world->player(attacker);
    if (by != nullptr && (by->role == PlayerRole::Human || by->role == PlayerRole::Computer)) {
        add_count(by->ships_sunk, 1);
        add_count(by->soldiers_killed, soldiers);
    }
    m_events.push_back(ShipEvent{ShipEvent::Kind::Sunk, ship.id, ship.owner, 0, attacker});
}

void Fleet::island_changed(std::uint16_t island) {
    m_sea.update_island(*m_world, *m_buildings, island);
}

void Fleet::island_changed(std::uint16_t island, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1) {
    m_sea.update_island(*m_world, *m_buildings, island, x0, y0, x1, y1);
}

void Fleet::advance(Ship& ship, std::uint32_t budget_us) {
    for (std::size_t step = 0; step < kMaxSteps; ++step) {
        ShipMotion& m = ship.motion;
        if (m.phase == ShipMotion::Phase::Idle) {
            decide(ship);
            if (m.phase == ShipMotion::Phase::Idle) {
                start_wait(ship, kIdleMs);
            }
            continue;
        }
        const std::uint32_t left = m.duration_us > m.elapsed_us ? m.duration_us - m.elapsed_us : 0U;
        const bool done = budget_us >= left;
        m.elapsed_us = done ? m.duration_us : m.elapsed_us + budget_us;
        budget_us = done ? budget_us - left : 0U;
        if (m.phase == ShipMotion::Phase::Run) {
            const std::int32_t way = static_cast<std::int32_t>(m.count) * kShipUnit;
            const auto part =
                static_cast<std::int32_t>(std::int64_t{way} * m.elapsed_us / std::max<std::uint32_t>(1, m.duration_us));
            ship.pos_x = m.from_x + step_x(ship.direction) * part;
            ship.pos_y = m.from_y + step_y(ship.direction) * part;
            ship.x = static_cast<std::uint16_t>(std::max(0, tile_of(ship.pos_x)));
            ship.y = static_cast<std::uint16_t>(std::max(0, tile_of(ship.pos_y)));
        }
        if (!done) {
            return;
        }
        if (m.phase == ShipMotion::Phase::Sinking) {
            ship.owner = kNoPlayer;  // gone at the end of the tick
            return;
        }
        m.phase = ShipMotion::Phase::Idle;
        decide(ship);
        if (m.phase == ShipMotion::Phase::Idle) {
            start_wait(ship, kIdleMs);
        }
        if (budget_us == 0) {
            return;
        }
    }
}

void Fleet::start_wait(Ship& ship, std::uint32_t ms) {
    ShipMotion& m = ship.motion;
    m.phase = ShipMotion::Phase::Wait;
    m.elapsed_us = 0;
    m.duration_us = std::max<std::uint32_t>(1, ms * 1000U);
}

bool Fleet::start_next_run(Ship& ship) {
    ShipMotion& m = ship.motion;
    if (m.path_index >= m.path.size()) {
        return false;
    }
    const std::uint8_t code = m.path[m.path_index];
    const auto dir = static_cast<std::uint8_t>((code >> 4U) & 7U);
    const auto tiles = static_cast<std::uint8_t>(code & 0x0FU);
    const assets::FigureType* t = type_of(ship);
    if (dir != ship.direction && t != nullptr && t->ship.turn_ms != 0) {
        // Turn in place, one 45 degree step at once and one per Drehtime.
        const std::uint8_t right = static_cast<std::uint8_t>((dir - ship.direction) & 7U);
        const std::uint8_t left = static_cast<std::uint8_t>((ship.direction - dir) & 7U);
        ship.direction = static_cast<std::uint8_t>((ship.direction + (right < left ? 1U : 7U)) & 7U);
        if (ship.direction != dir) {
            m.phase = ShipMotion::Phase::Turn;
            m.turn_to = dir;
            m.elapsed_us = 0;
            m.duration_us = t->ship.turn_ms * 1000U;
            return true;
        }
    }
    ship.direction = dir;
    // A run starts on a tile centre.
    ship.pos_x = static_cast<std::int32_t>(ship.x) * kShipUnit + kShipUnit / 2;
    ship.pos_y = static_cast<std::int32_t>(ship.y) * kShipUnit + kShipUnit / 2;
    m.phase = ShipMotion::Phase::Run;
    m.count = tiles;
    m.from_x = ship.pos_x;
    m.from_y = ship.pos_y;
    m.elapsed_us = 0;
    m.duration_us = run_us(ship, dir, tiles);
    m.turn_to = 0xFF;
    ++m.path_index;
    return true;
}

SeaCourse Fleet::probe_course(const Ship& ship, const Target& target) const {
    const auto aim = target_point(ship, target);
    if (!aim) {
        return {};
    }
    // Both callers require a complete local course. A distant city only yields a partial leg.
    if (target.kind == Target::Kind::City &&
        (std::abs(aim->first - ship.x) > kPlanRadius || std::abs(aim->second - ship.y) > kPlanRadius)) {
        return {};
    }
    SeaPlan r;
    r.start_x = ship.x;
    r.start_y = ship.y;
    r.radius = kPlanRadius;
    r.aim_x = aim->first;
    r.aim_y = aim->second;
    // For open water only the exact tile counts. A leg to the window edge never reaches it.
    if (target.kind == Target::Kind::Position && m_sea.sailable(r.aim_x, r.aim_y) &&
        (std::abs(r.aim_x - r.start_x) > r.radius || std::abs(r.aim_y - r.start_y) > r.radius)) {
        return {};
    }
    r.goal = goal_of(*m_world, *m_buildings, m_sea, target);
    return m_probe.plan(m_sea, r);
}

std::optional<std::uint32_t> Fleet::freight_seconds(Ship ship, std::span<const RouteStop> stops) const {
    std::uint64_t us = 0;
    for (const auto& stop : stops) {
        const auto course = probe_course(ship, stop.target);
        if (!course.reached_goal) {
            return std::nullopt;
        }
        for (const auto code : course.path) {
            us += run_us(ship, code >> 4U, code & 0x0FU);
        }
        ship.place(static_cast<std::uint32_t>(course.end_x), static_cast<std::uint32_t>(course.end_y));
        if (&stop == &stops.back()) {
            break;
        }
        us += kKontorStopMs * 1000U;
        for (const auto& entry : stop.entries) {
            if (entry.ware == 0) {
                continue;
            }
            if (entry.unload) {
                remove_cargo(ship, entry.ware, entry.amount, 0xFF);
            } else if (const auto have = ship.load(entry.ware); have < entry.amount) {
                add_cargo(ship, entry.ware, entry.amount - have, 0);
            }
        }
    }
    return static_cast<std::uint32_t>((us + 999999) / 1000000);
}

Fleet::Planned Fleet::plan(Ship& ship, std::int32_t radius) {
    ShipMotion& m = ship.motion;
    m.path.clear();
    m.path_index = 0;
    if (ship.target.kind == Target::Kind::Position) {
        free_position(ship);
    }
    const auto aim = target_point(ship, ship.target);
    if (!aim) {
        return Planned::NoWay;
    }
    SeaPlan r;
    r.start_x = ship.x;
    r.start_y = ship.y;
    r.radius = radius;
    r.aim_x = aim->first;
    r.aim_y = aim->second;
    r.guided = true;  // around islands wider than the window
    if (m.failures != 0) {
        // After a failure the window moves off-centre.
        const std::uint32_t k = m_world->random(RandomStream::Ships).next() & 3U;
        r.shift_x = (k & 1U) != 0 ? radius / 2 : -radius / 2;
        r.shift_y = (k & 2U) != 0 ? radius / 2 : -radius / 2;
        r.soft_ships = true;
    }
    near_ships(ship.x, ship.y, kObstacleRange, [&](const Ship& o) {
        if (o.id == ship.id || std::abs(o.x - ship.x) >= kObstacleRange || std::abs(o.y - ship.y) >= kObstacleRange) {
            return false;
        }
        if (ship.target.kind == Target::Kind::Ship && o.id == ship.target.ship) {
            return false;  // the ship it sails to is no obstacle
        }
        r.ships.push_back(SeaPlan::Obstacle{o.x, o.y, o.motion.phase == ShipMotion::Phase::Run});
        return false;
    });
    // Water near the cannon towers of players at war with the ship's owner:
    // a square of 16 tiles around each. The original raises the cost around every
    // tower of an island with a hostile city, also the towers of allies; Open1602 only around
    // hostile ones (S-103).
    for (const Tower& t : m_world->towers()) {
        if (t.island >= m_world->islands().size() || !m_world->diplomacy().hostile(t.owner, ship.owner)) {
            continue;
        }
        const WorldIsland& island = m_world->islands()[t.island];
        const std::int32_t tx = static_cast<std::int32_t>(island.x) + t.x;
        const std::int32_t ty = static_cast<std::int32_t>(island.y) + t.y;
        if (std::abs(tx - ship.x) > radius + kTowerReach + 1 || std::abs(ty - ship.y) > radius + kTowerReach + 1) {
            continue;
        }
        r.danger.push_back(
            SeaPlan::Danger{tx - kTowerReach + 1, ty - kTowerReach + 1, tx + kTowerReach, ty + kTowerReach});
    }
    r.goal = goal_of(*m_world, *m_buildings, m_sea, ship.target);
    // Every search counts against the tick's, also the ones that ask why there is no way.
    const auto search = [&] {
        m_plans_left -= std::min(m_plans_left, 1U);
        return m_planner.plan(m_sea, r);
    };
    SeaCourse course = search();
    if (course.path.empty() && !course.reached_goal && !r.ships.empty() && !r.soft_ships) {
        // Ships lying still close the way, e.g. next to the goal: plan past them at once, as the
        // original does only after a failed plan and a pause (issue 928).
        r.soft_ships = true;
        course = search();
    }
    if (course.path.empty() && !course.reached_goal && !r.ships.empty()) {
        // No way: whether only ships under way close it; they pass in a moment.
        if (std::erase_if(r.ships, [](const SeaPlan::Obstacle& o) { return o.moving; }) != 0) {
            const SeaCourse lying = search();
            if (!lying.path.empty() || lying.reached_goal) {
                return Planned::ShipsPassing;
            }
        }
        // Whether only the ships nearby close it, e.g. one lying in a narrow inlet (S-121).
        r.ships.clear();
        const SeaCourse free = search();
        return !free.path.empty() || free.reached_goal ? Planned::ShipsInWay : Planned::NoWay;
    }
    if (course.path.empty()) {
        return course.reached_goal ? Planned::Way : Planned::NoWay;
    }
    m.path = std::move(course.path);
    return Planned::Way;
}

void Fleet::free_position(Ship& ship) {
    // Ships sent close together or to the same stretch of coast would otherwise wait for the one
    // lying on their place until they give up (issue 928).
    const PositionGoal goal = PositionGoal::of(m_sea, ship.target);
    constexpr auto r = static_cast<std::int32_t>(kReach);
    std::vector<std::pair<std::int32_t, std::int32_t>> lying;
    near_ships(goal.tx, goal.ty, r, [&](const Ship& o) {
        if (o.id != ship.id && o.motion.phase != ShipMotion::Phase::Run && std::abs(o.x - goal.tx) <= r &&
            std::abs(o.y - goal.ty) <= r) {
            lying.emplace_back(o.x, o.y);
        }
        return false;
    });
    if (lying.empty()) {
        return;
    }
    const auto taken = [&](std::int32_t x, std::int32_t y) {
        return std::find(lying.begin(), lying.end(), std::pair{x, y}) != lying.end();
    };
    std::optional<std::pair<std::int32_t, std::int32_t>> best;
    std::int32_t best_d = 0;
    for (std::int32_t dy = -r; dy <= r; ++dy) {
        for (std::int32_t dx = -r; dx <= r; ++dx) {
            const std::int32_t x = goal.tx + dx;
            const std::int32_t y = goal.ty + dy;
            if (!in_circle(dx, dy, kReach) || !m_sea.sailable(x, y) || taken(x, y)) {
                continue;
            }
            if (goal(x, y)) {
                return;  // a place of the goal is free
            }
            if (const std::int32_t d = dx * dx + dy * dy; !best || d < best_d) {
                best = std::pair{x, y};
                best_d = d;
            }
        }
    }
    if (best) {
        ship.target =
            Target::position(static_cast<std::uint32_t>(best->first), static_cast<std::uint32_t>(best->second));
    }
}

bool Fleet::local_detour(Ship& ship) {
    // Walk the remaining course until 9 tiles away; plan a way to that point around the ship
    // ahead and keep the rest of the course (the original loses the rest, S-072).
    ShipMotion& m = ship.motion;
    std::int32_t x = ship.x;
    std::int32_t y = ship.y;
    std::size_t i = m.path_index;
    while (i < m.path.size()) {
        const auto dir = static_cast<std::uint8_t>((m.path[i] >> 4U) & 7U);
        const auto n = static_cast<std::int32_t>(m.path[i] & 0x0FU);
        x += step_x(dir) * n;
        y += step_y(dir) * n;
        ++i;
        if (std::max(std::abs(x - ship.x), std::abs(y - ship.y)) >= kDetourRadius) {
            break;
        }
    }
    if (std::max(std::abs(x - ship.x), std::abs(y - ship.y)) <= 2) {
        return false;
    }
    SeaPlan r;
    r.start_x = ship.x;
    r.start_y = ship.y;
    r.radius = kDetourRadius;
    r.aim_x = x;
    r.aim_y = y;
    const std::int32_t gx = x;
    const std::int32_t gy = y;
    r.goal = [gx, gy](std::int32_t cx, std::int32_t cy) { return cx == gx && cy == gy; };
    near_ships(ship.x, ship.y, kObstacleRange, [&](const Ship& o) {
        if (o.id != ship.id && std::abs(o.x - ship.x) < kObstacleRange && std::abs(o.y - ship.y) < kObstacleRange) {
            r.ships.push_back(SeaPlan::Obstacle{o.x, o.y, o.motion.phase == ShipMotion::Phase::Run});
        }
        return false;
    });
    SeaCourse course = m_planner.plan(m_sea, r);
    if (!course.reached_goal || course.path.empty()) {
        return false;
    }
    std::vector<std::uint8_t> rest(m.path.begin() + static_cast<std::ptrdiff_t>(i), m.path.end());
    m.path = std::move(course.path);
    for (const std::uint8_t c : rest) {
        if (m.path.size() >= SeaPlanner::kMaxRuns) {
            break;
        }
        m.path.push_back(c);
    }
    m.path_index = 0;
    return true;
}

void Fleet::update_island(Ship& ship) {
    // The island whose rectangle grown by 5 tiles holds the ship.
    const auto near = island_near(static_cast<std::int32_t>(ship.x), static_cast<std::int32_t>(ship.y), 5);
    const std::uint16_t found = near ? *near : 0xFFFF;
    if (found == ship.near_island) {
        return;
    }
    ship.near_island = found;
    if (found == 0xFFFF) {
        return;
    }
    const Player* owner = m_world->player(ship.owner);
    if (owner == nullptr || (owner->role != PlayerRole::Human && owner->role != PlayerRole::Computer)) {
        return;
    }
    if (!discovers_by_sight(ship.owner)) {
        discover_island(ship, found);
    }
}

bool Fleet::discovers_by_sight(PlayerId player) const {
    const Player* p = m_world->player(player);
    return p != nullptr && p->role == PlayerRole::Human &&
           (m_rules->map_visibility == MapVisibility::Explored || m_rules->map_visibility == MapVisibility::Fog);
}

void Fleet::discover_seen() {
    for (const Ship& ship : m_world->ships()) {
        if (ship.sinking || ship.cart() || !discovers_by_sight(ship.owner)) {
            continue;
        }
        const auto range = static_cast<std::int32_t>(ship_vision(m_world->balance(), ship, m_figures));
        const auto sx = static_cast<std::int32_t>(ship.x);
        const auto sy = static_cast<std::int32_t>(ship.y);
        const std::int32_t x1 = std::min(sx + range, static_cast<std::int32_t>(m_world->width()) - 1);
        const std::int32_t y1 = std::min(sy + range, static_cast<std::int32_t>(m_world->height()) - 1);
        for (std::int32_t y = std::max(sy - range, 0); y <= y1; ++y) {
            for (std::int32_t x = std::max(sx - range, 0); x <= x1; ++x) {
                const World::Cell cell = m_world->cell(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
                if (cell.island == World::kSea || (x - sx) * (x - sx) + (y - sy) * (y - sy) > range * range) {
                    continue;
                }
                const WorldIsland& isl = m_world->islands()[cell.island];
                if (isl.discovered_by(ship.owner)) {
                    continue;
                }
                const MapCell& c = isl.map.top(cell.local_x, cell.local_y);
                const assets::BuildingType* b = c.empty() ? nullptr : m_buildings->by_sprite(c.sprite);
                if (b != nullptr && (b->kind < assets::kind::kSea || b->kind >= assets::kind::kBeach)) {
                    discover_island(ship, cell.island);
                }
            }
        }
    }
}

void Fleet::discover_island(const Ship& ship, std::uint16_t found) {
    WorldIsland& isl = m_world->island(found);
    if (isl.discovered_by(ship.owner)) {
        return;
    }
    isl.discover(ship.owner);
    m_events.push_back(ShipEvent{ShipEvent::Kind::IslandDiscovered, ship.id, ship.owner, found});
    for (const City& c : m_world->cities()) {
        if (c.island != found) {
            continue;
        }
        const Player* p = m_world->player(c.owner);
        if (p != nullptr && m_world->behaviour(*p) == FactionBehaviour::Natives) {
            m_events.push_back(ShipEvent{ShipEvent::Kind::NativesFound, ship.id, ship.owner, found, c.index});
        } else if (p != nullptr && m_world->behaviour(*p) == FactionBehaviour::Pirates) {
            m_events.push_back(ShipEvent{ShipEvent::Kind::PiratesFound, ship.id, ship.owner, found, c.index});
        }
    }
}

void Fleet::gave_up_city(const Target& target) {
    // Every ship that gives up its way to a Kontor counts, whoever owns it; the fourth
    // makes a computer owner look for the culprits (with 1).
    City* city = m_world->city(target.island, target.city);
    if (city == nullptr || !city->warehouse_x || !city->warehouse_y || ++city->ships_gave_up < kGiveUpsToComplain) {
        return;
    }
    city->ships_gave_up = 0;
    const WorldIsland& isl = m_world->islands()[city->island];
    complain_of_ships(city->owner, static_cast<std::int32_t>(isl.x + *city->warehouse_x),
                      static_cast<std::int32_t>(isl.y + *city->warehouse_y), kKontorComplaint);
}

void Fleet::complain_of_ships(PlayerId owner, std::int32_t x, std::int32_t y, std::int32_t reach) {
    // Only a computer complains. It counts the other players' ships whose
    // distance max + 0.33 * min (in tiles, from the ship's centre) is at most `reach`, then blames the
    // first human with ships there that it is at peace with: event 10, -100 on its mood.
    const Player* complainer = m_world->player(owner);
    if (complainer == nullptr || complainer->role != PlayerRole::Computer) {
        return;
    }
    const std::int64_t cx = std::int64_t{x} * kShipUnit;
    const std::int64_t cy = std::int64_t{y} * kShipUnit;
    const std::int64_t limit = std::int64_t{reach} * kShipUnit * 100;
    std::vector<bool> near(m_world->players().size(), false);
    for (const Ship& s : m_world->ships()) {
        if (s.owner == owner || s.owner >= near.size() || s.cart()) {
            continue;
        }
        const std::int64_t dx = std::abs(std::int64_t{s.pos_x} - cx);
        const std::int64_t dy = std::abs(std::int64_t{s.pos_y} - cy);
        if (std::max(dx, dy) * 100 + std::min(dx, dy) * 33 <= limit) {
            near[s.owner] = true;
        }
    }
    Diplomacy& d = m_world->diplomacy();
    for (std::size_t p = 0; p < near.size(); ++p) {
        const auto b = static_cast<PlayerId>(p);
        if (near[p] && m_world->players()[p].role == PlayerRole::Human &&
            d.relation(owner, b).peace == Treaty::Signed) {
            d.add_event(owner, b, DiplomacyEventType::ShipsNearby, m_world->time_ms());
            return;
        }
    }
}

void Fleet::finish_order(Ship& ship) {
    trader_leave(ship);
    ship.previous = ship.target;
    ship.target = {};
    ship.motion.failures = 0;
    // The next order waiting (Shift + right click) that still makes sense.
    while (!ship.queue.empty() && ship.target.empty() && !ship.route.active) {
        const Target t = ship.queue.front();
        ship.queue.erase(ship.queue.begin());
        if (target_valid(t)) {
            ship.target = t;
            ship.order = t;
        }
    }
}

std::optional<std::uint32_t> Fleet::arrive_at_target(Ship& ship) {
    // What a ship does where it was going; how long it then stays.
    std::optional<std::uint32_t> wait;
    const Target arrived = ship.target;
    m_events.push_back(ShipEvent{ShipEvent::Kind::Arrived, ship.id, ship.owner});
    if (!ship.route.active && arrived.kind == Target::Kind::City && ship.owner == pirates() &&
        ship.owner != kNoPlayer) {
        // A pirate at its base unloads everything at price 0 and stays 8 s.
        if (City* c = m_world->city(arrived.island, arrived.city); c != nullptr && c->owner == ship.owner) {
            for (CargoSlot& slot : ship.cargo) {
                if (m_world->goods().is_trade(slot.ware)) {
                    c->ensure_ware(slot.ware);
                    const std::uint32_t n = std::min(slot.amount, c->free_space(slot.ware));
                    c->goods[slot.ware] += n;
                    c->book(slot.ware, GoodsFlow::ShippedIn, n);
                    slot.amount -= n;
                    if (slot.amount == 0) {
                        slot = CargoSlot{};
                    }
                }
            }
            wait = 8000;
        }
    } else if (ship.trader && arrived.kind == Target::Kind::City && !ship.route.active) {
        if (City* c = m_world->city(arrived.island, arrived.city)) {
            c->trader_inbound = false;
            if (trader_trade(ship, *c)) {
                wait = 8000;  // the trader stays 8 s after trading
            }
        }
    } else if (ship.route.active) {
        const RouteStop& stop = ship.route.stops[ship.route.current % TradeRoute::kStops];
        if (stop.target == arrived) {
            if (arrived.kind == Target::Kind::City) {
                if (route_city_stop(ship, stop)) {
                    wait = kKontorStopMs;
                }
            } else if (arrived.kind == Target::Kind::Ship) {
                if (route_ship_stop(ship, stop)) {
                    wait = kShipStopMs;
                }
            }
        }
        if (ship.route.one_way) {
            bool later = false;
            for (std::size_t s = ship.route.current + 1U; s < TradeRoute::kStops; ++s) {
                later = later || !ship.route.stops[s].target.empty();
            }
            if (!later) {
                ship.route.active = false;
                ship.order = arrived;
            }
        }
    }
    finish_order(ship);
    return wait;
}

void Fleet::choose_next_target(Ship& ship) {
    // A ship without an order sails on by its route, as the free trader or as a pirate.
    if (ship.route.active) {
        route_next_stop(ship);
    } else if (ship.trader) {
        trader_choose(ship);
    } else if (ship.owner == pirates() && ship.owner != kNoPlayer && !(m_directed && m_directed(ship.id))) {
        pirate_choose(ship);
    }
}

bool Fleet::ship_ahead(const Ship& ship) const {
    // Another ship within kLookAhead in the direction the ship sails.
    bool ahead = false;
    near_ships(ship.x, ship.y, kLookAhead, [&](const Ship& o) {
        if (o.id == ship.id) {
            return false;
        }
        const std::int32_t dx = o.x - ship.x;
        const std::int32_t dy = o.y - ship.y;
        if (std::abs(dx) >= kLookAhead || std::abs(dy) >= kLookAhead || (dx == 0 && dy == 0)) {
            return false;
        }
        const std::int32_t sx = step_x(ship.direction);
        const std::int32_t sy = step_y(ship.direction);
        ahead = (sx != 0 && dx * sx > 0) || (sy != 0 && dy * sy > 0);
        return ahead;
    });
    return ahead;
}

void Fleet::decide(Ship& ship) {
    if (ship.cart()) {
        decide_cart(ship);
        return;
    }
    ShipMotion& m = ship.motion;
    if (ship.sinking) {
        return;
    }
    // A turn in place continues with the run it was for.
    update_island(ship);
    const bool path_done = m.path_index >= m.path.size();
    if (ship.held) {
        if (path_done || !start_next_run(ship)) {
            start_wait(ship, kIdleMs);
        }
        return;
    }
    if (!ship.target.empty() && !target_valid(ship.target)) {
        finish_order(ship);
    }
    if (naval_combat(ship)) {
        return;  // turning to the broadside or standing after a shot
    }
    std::optional<std::uint32_t> wait;
    bool want_plan = false;
    std::int32_t radius = kPlanRadius;
    if (path_done) {
        if (!ship.target.empty() && at_target(ship, ship.target)) {
            wait = arrive_at_target(ship);
        }
        if (ship.target.empty() && !wait) {
            choose_next_target(ship);
        }
        if (!ship.target.empty() && !wait && !at_target(ship, ship.target)) {
            want_plan = true;
        }
    } else if (ship.target.kind == Target::Kind::Ship) {
        // Following a moving ship: a new course at most every 2 s.
        const std::uint64_t now = m_world->time_ms() * 1000ULL;
        if (now >= m.next_follow_us && m_plans_left != 0 && !at_target(ship, ship.target)) {
            m.next_follow_us = now + kFollowMs * 1000ULL;
            want_plan = true;
            radius = kFollowRadius;
        }
    } else if (ship_ahead(ship)) {
        // Another ship ahead: wait a moment (1 in 16) or sail round it. Without a way round, e.g.
        // when the ship lies at the end of the course, a new plan sees it instead of sailing onto it.
        if ((m_world->random(RandomStream::Ships).next() & 15U) == 0) {
            wait = kAheadWaitMs;
        } else if (!local_detour(ship)) {
            want_plan = true;
        }
    }
    if (want_plan && m_plans_left == 0) {
        // No search left in this tick: the ship tries again in the next one.
        start_wait(ship, std::max<std::uint32_t>(1, m_tick_ms));
        return;
    }
    if (want_plan) {
        const Planned planned = plan(ship, radius);
        if (planned == Planned::ShipsPassing) {
            start_wait(ship, kAheadWaitMs);  // not a failure: the way opens in a moment (issue 928)
            return;
        }
        if (planned != Planned::Way) {
            ++m.failures;
            if (m.failures > kMaxFailures) {
                m_events.push_back(ShipEvent{ShipEvent::Kind::GaveUp, ship.id, ship.owner});
                if (ship.target.kind == Target::Kind::City) {
                    gave_up_city(ship.target);
                }
                if (ship.route.active) {
                    route_next_stop(ship);  // the next stop instead of trying forever
                } else {
                    finish_order(ship);
                }
            }
            // Ships in the way move on: waiting longer for them keeps a ship from giving up behind
            // one that trades in a narrow inlet; a lasting blockade is still given up (S-121).
            start_wait(ship, planned == Planned::ShipsInWay ? kBlockedMs : kNoWayMs);
            return;
        }
        m.radius = static_cast<std::uint8_t>(radius);
    }
    if (wait) {
        m.path.clear();
        m.path_index = 0;
        start_wait(ship, *wait);
        return;
    }
    if (!start_next_run(ship)) {
        start_wait(ship, kIdleMs);
    }
}

// ---- Orders ------------------------------------------------------------------------------------

Target Fleet::sail_target(const Ship& ship, const Target& target) {
    const Player* owner = m_world->player(ship.owner);
    if (target.kind != Target::Kind::Position || ship.cart() || owner == nullptr || owner->role != PlayerRole::Human) {
        return target;  // a computer counts on its ship giving up a place it cannot get to
    }
    const auto water = m_sea.nearest_reachable(ship.x, ship.y, static_cast<std::int32_t>(target.x),
                                               static_cast<std::int32_t>(target.y));
    return water ? Target::position(static_cast<std::uint32_t>(water->first), static_cast<std::uint32_t>(water->second))
                 : target;
}

bool Fleet::order(const ShipOrder& o) {
    Ship* ship = m_world->ship(o.ship);
    if (ship == nullptr || ship->sinking || (o.player != kNoPlayer && ship->owner != o.player)) {
        return false;
    }
    if (!o.target.empty() && !target_valid(o.target)) {
        return false;
    }
    if (ship->cart() && (o.attack || o.attack_move || (!o.target.empty() && !cart_target_allowed(*ship, o.target)))) {
        return false;  // a cart only drives to places and cities on its island; it does not fight
    }
    const Target target = sail_target(*ship, o.target);
    if (o.queue && !o.target.empty() && !ship->route.active && !ship->held &&
        (!ship->target.empty() || !ship->queue.empty())) {
        if (ship->queue.size() >= kMaxQueuedOrders) {
            return false;
        }
        ship->queue.push_back(target);
        return true;
    }
    ship->queue.clear();
    ship->attack_move = o.attack_move && !o.target.empty();
    ship->hold = false;
    ShipMotion& m = ship->motion;
    // The running run (at most two tiles) ends; then the ship plans.
    m.path.clear();
    m.path_index = 0;
    m.failures = 0;
    if (m.phase == ShipMotion::Phase::Wait) {
        m.elapsed_us = m.duration_us;
    }
    ship->held = false;
    if (ship->repairing) {
        ship->repairing = false;
    }
    stop_exploring(*ship);  // every order ends the exploring
    ship->route.active = false;
    ship->previous = Target::position(ship->x, ship->y);
    ship->target = target;
    ship->order = target;
    return true;
}

bool Fleet::edit_route(const RouteEdit& e) {
    Ship* ship = m_world->ship(e.ship);
    if (ship == nullptr || (e.player != kNoPlayer && ship->owner != e.player)) {
        return false;
    }
    TradeRoute& route = ship->route;
    switch (e.op) {
        case RouteEdit::Op::SetStop:
            if (e.stop >= TradeRoute::kStops || (!e.target.empty() && !target_valid(e.target))) {
                return false;
            }
            if (ship->cart() &&
                (e.stop >= kCartStops || (!e.target.empty() && (e.target.kind != Target::Kind::City ||
                                                                !cart_target_allowed(*ship, e.target))))) {
                return false;  // a cart's four stops are the cities of its island (0x36 references)
            }
            if (e.player != kNoPlayer && e.target.kind == Target::Kind::Ship) {
                // Goods between two ships move without payment: a player's route reaches only
                // their own ships (the pirates' plunder routes are set by the simulation).
                const Ship* other = m_world->ship(e.target.ship);
                if (other == nullptr || other->owner != e.player) {
                    return false;
                }
            }
            route.stops[e.stop] = RouteStop{e.target, {}};
            route.current = 0;  // the original starts the route anew (UI)
            return true;
        case RouteEdit::Op::ClearStop:
            if (e.stop == 0xFF) {
                route.stops = {};
            } else if (e.stop < TradeRoute::kStops) {
                route.stops[e.stop] = {};
            } else {
                return false;
            }
            return true;
        case RouteEdit::Op::SetEntry:
            if (e.stop >= TradeRoute::kStops || e.entry >= RouteStop::kEntries ||
                (e.value.ware != 0 && !m_world->goods().is_trade(e.value.ware))) {
                return false;  // routes carry goods; soldiers board and land by their own orders
            }
            route.stops[e.stop].entries[e.entry] = e.value;
            return true;
        case RouteEdit::Op::Start: {
            if (!route.has_stops()) {
                return false;
            }
            // From the current stop, white flag and repair cancelled, a fresh course.
            ship->previous = Target::position(ship->x, ship->y);
            ship->held = false;
            ship->repairing = false;
            stop_exploring(*ship);
            ship->motion.path.clear();
            ship->motion.path_index = 0;
            ship->motion.failures = 0;
            if (ship->motion.phase == ShipMotion::Phase::Wait) {
                ship->motion.elapsed_us = ship->motion.duration_us;
            }
            route.active = true;
            route.problem_rounds = 0;
            ship->queue.clear();
            const RouteStop& stop = route.stops[route.current % TradeRoute::kStops];
            ship->target = target_valid(stop.target) ? stop.target : Target{};
            return true;
        }
        case RouteEdit::Op::Stop:
            route.active = false;
            return true;
        case RouteEdit::Op::OneWay:
            route.one_way = e.on;
            return true;
        case RouteEdit::Op::CopyFrom: {
            // Open1602: the stops of another ship of the same owner, cities only (no patrol points,
            // no ship to meet), from the first stop on.
            const Ship* source = e.target.kind == Target::Kind::Ship ? m_world->ship(e.target.ship) : nullptr;
            if (source == nullptr || source == ship || source->owner != ship->owner || source->cart() != ship->cart()) {
                return false;
            }
            if (ship->cart()) {
                for (const RouteStop& from : source->route.stops) {
                    if (from.target.kind == Target::Kind::City && !cart_target_allowed(*ship, from.target)) {
                        return false;  // the stops of a cart on another island
                    }
                }
            }
            std::array<RouteStop, TradeRoute::kStops> stops{};
            bool any = false;
            for (std::size_t s = 0; s < TradeRoute::kStops; ++s) {
                const RouteStop& from = source->route.stops[s];
                if (from.target.kind == Target::Kind::City && target_valid(from.target)) {
                    stops[s] = from;
                    any = true;
                }
            }
            if (!any) {
                return false;
            }
            route.stops = stops;
            route.current = 0;
            while (route.stops[route.current].target.empty()) {
                ++route.current;
            }
            route.problem = false;
            route.problem_rounds = 0;
            if (route.active) {
                // A running route sails to its new first stop at once.
                ship->target = route.stops[route.current].target;
                ship->motion.path.clear();
                ship->motion.path_index = 0;
                ship->motion.failures = 0;
            }
            return true;
        }
    }
    return false;
}

// ---- Trade at Kontors --------------------------------------------------------------------------

bool Fleet::may_trade(PlayerId ship_owner, PlayerId city_owner) const {
    if (ship_owner == city_owner) {
        return true;
    }
    const Player* city = m_world->player(city_owner);
    const Player* ship = m_world->player(ship_owner);
    if (city == nullptr || ship == nullptr) {
        return false;
    }
    // A trade treaty of the ship's owner with the Kontor's; the free trader trades
    // everywhere.
    return m_world->behaviour(*ship) == FactionBehaviour::Trader ||
           m_world->diplomacy().may_trade(ship_owner, city_owner);
}

bool Fleet::trades_at(const Ship& ship, PlayerId city_owner) const {
    if (may_trade(ship.owner, city_owner)) {
        return true;
    }
    const Player* owner = m_world->player(ship.owner);
    return ship.cart() && owner != nullptr && m_world->behaviour(*owner) == FactionBehaviour::Pirates &&
           m_world->player(city_owner) != nullptr && !m_world->diplomacy().hostile(ship.owner, city_owner);
}

std::uint32_t Fleet::move_goods(Ship& ship, City& city, std::uint8_t ware, bool to_ship, std::uint32_t amount,
                                std::uint8_t hold, bool limits, std::uint16_t price,
                                std::span<const std::uint8_t> order) {
    const bool ordered = !order.empty();
    // The city side and the ship side in one step: the ship's room is
    // checked before anything leaves the Kontor, so no goods are lost and nobody pays for what does
    // not fit (S-073).
    city.ensure_ware(ware);
    const City::Trade* trade = city.trade_of(ware);
    const Player* owner = m_world->player(city.owner);
    const bool natives = owner != nullptr && m_world->behaviour(*owner) == FactionBehaviour::Natives;
    std::uint32_t n = 0;
    if (to_ship) {
        std::uint32_t avail = city.stock(ware);
        if (limits) {
            if (trade == nullptr || !trade->sell) {
                return 0;
            }
            const std::uint32_t keep = trade->keep + city.reserved_of(ware);
            avail = avail > keep ? avail - keep : 0;
        }
        n = std::min({avail, amount, ordered ? space_in(ship, ware, order) : space_for(ship, ware, hold)});
        if (natives && limits) {
            // Natives give goods for goodwill: a ton costs about a third of the base price. A
            // player without goodwill there gets nothing.
            const std::uint64_t goodwill = ship.owner < city.goodwill.size() ? city.goodwill[ship.owner] : 0U;
            const std::uint64_t per_ton = std::max<std::uint32_t>(1, m_world->goods().price(ware) * 42U / 128U);
            n = static_cast<std::uint32_t>(std::min<std::uint64_t>(n, goodwill * kTon / per_ton));
        }
        n -= n % kTon;  // whole tons
        if (n == 0) {
            return 0;
        }
        if (price != 0) {
            Player* buyer = m_world->player(ship.owner);
            if (buyer != nullptr && ship.owner != city.owner) {
                // Routes check the money too (the original only in the window, S-074).
                const std::int64_t money = trade_money(*buyer);
                const auto affordable = static_cast<std::uint32_t>(std::min<std::int64_t>(n, money * kTon / price));
                n = affordable - affordable % kTon;
                if (n == 0) {
                    return 0;
                }
                const std::int64_t value = std::int64_t{price} * n / kTon;
                pay_for_trade(*buyer, value);
                if (Player* seller = m_world->player(city.owner); seller != nullptr && !natives) {
                    earn_from_trade(*seller, value);
                    city.sales += 32 * value;
                    city.book(ware, GoodsFlow::SoldValue, static_cast<std::uint32_t>(value));
                }
            }
        }
        if (natives && limits && ship.owner < city.goodwill.size()) {
            const std::uint64_t per_ton = std::max<std::uint32_t>(1, m_world->goods().price(ware) * 42U / 128U);
            const auto used = static_cast<std::uint32_t>(per_ton * n / kTon);
            city.goodwill[ship.owner] = city.goodwill[ship.owner] > used ? city.goodwill[ship.owner] - used : 0;
        }
        city.goods[ware] -= n;
        city.book(ware, ship.owner == city.owner ? GoodsFlow::ShippedOut : GoodsFlow::Sold, n);
        if (ordered) {
            add_cargo_in(ship, ware, n, price, order);
        } else {
            add_cargo(ship, ware, n, price);
        }
    } else {
        const std::uint32_t have = [&] {
            std::uint32_t h = 0;
            const std::size_t holds_n = holds(ship);
            for (std::size_t i = 0; i < holds_n; ++i) {
                const bool listed = ordered ? std::ranges::find(order, static_cast<std::uint8_t>(i)) != order.end()
                                            : hold == 0xFF || i == hold;
                if (ship.cargo[i].ware == ware && listed) {
                    h += ship.cargo[i].amount;
                }
            }
            return h;
        }();
        std::uint32_t accept = 0;
        if (limits) {
            if (trade == nullptr || !trade->buy) {
                return 0;
            }
            const std::uint32_t stock = city.stock(ware);
            const std::uint32_t limit = trade->limit + city.reserved_of(ware);
            accept = limit > stock ? limit - stock : 0;
            accept = std::min(accept, city.free_space(ware));  // never above the room (S-075)
        } else {
            accept = city.free_space(ware);
        }
        n = std::min({accept, amount, have});
        if (accept < kTon) {
            n = 0;
        }
        n -= n % kTon;
        if (n == 0) {
            return 0;
        }
        if (price != 0 && ship.owner != city.owner) {
            Player* buyer = m_world->player(city.owner);
            if (buyer != nullptr && !natives) {
                const std::int64_t money = std::max<std::int64_t>(0, buyer->money);
                const auto affordable = static_cast<std::uint32_t>(std::min<std::int64_t>(n, money * kTon / price));
                n = affordable - affordable % kTon;
                if (n == 0) {
                    return 0;
                }
                const std::int64_t value = std::int64_t{price} * n / kTon;
                pay_for_trade(*buyer, value);
                city.purchases += 32 * value;
                city.book(ware, GoodsFlow::BoughtValue, static_cast<std::uint32_t>(value));
            }
            if (Player* seller = m_world->player(ship.owner); seller != nullptr && !ship.trader) {
                earn_from_trade(*seller, std::int64_t{price} * n / kTon);
            }
        }
        if (natives && limits && ship.owner < city.goodwill.size()) {
            const std::uint64_t raised =
                city.goodwill[ship.owner] + std::uint64_t{m_world->goods().price(ware)} * n / kTon;
            city.goodwill[ship.owner] = static_cast<std::uint32_t>(std::min<std::uint64_t>(raised, kMaxNativeGoodwill));
        }
        if (ordered) {
            remove_cargo_in(ship, ware, n, order);
        } else {
            remove_cargo(ship, ware, n, hold);
        }
        city.goods[ware] += n;
        city.book(ware, ship.owner == city.owner ? GoodsFlow::ShippedIn : GoodsFlow::Bought, n);
    }
    if (price != 0 && ship.owner != city.owner && !natives) {
        // Trade makes friends: the Kontor's owner by half the value, the
        // ship's owner by a third.
        const auto value = static_cast<std::uint32_t>(std::uint64_t{price} * n / kTon);
        m_world->diplomacy().add_trade(city.owner, ship.owner, value / 2);
        m_world->diplomacy().add_trade(ship.owner, city.owner, value * 85 / 128 / 2);
    }
    m_events.push_back(ShipEvent{ShipEvent::Kind::Traded, ship.id, ship.owner, city.island, city.index, ware,
                                 to_ship ? std::int64_t{n} : -std::int64_t{n}, std::int64_t{price} * n / kTon});
    return n;
}

std::uint32_t Fleet::transfer(const CargoTransfer& t) {
    Ship* ship = m_world->ship(t.ship);
    if (ship == nullptr || (t.player != kNoPlayer && ship->owner != t.player) || !m_world->goods().is_trade(t.ware)) {
        return 0;
    }
    // The Kontor the ship lies at: the player's own first, else one it may trade with.
    std::optional<std::size_t> found;
    if (ship->cart()) {
        // A cart next to a market or Kontor of its own city exchanges goods, at a foreign one it
        // trades with a trade treaty (TRADER.GAD 59004 and 59003).
        for (const std::size_t i : cities_near_cart(*m_world, *m_buildings, ship->x, ship->y, kCartHandReach)) {
            const City& c = m_world->cities()[i];
            if (c.owner == ship->owner) {
                found = i;
                break;
            }
            if (!found && trades_at(*ship, c.owner)) {
                found = i;
            }
        }
    }
    for (std::size_t i = 0; i < m_world->cities().size() && !ship->cart(); ++i) {
        const City& c = m_world->cities()[i];
        if (!city_kontor_in_reach(*m_world, *m_buildings, c, ship->x, ship->y) ||
            !kontor_open(*m_world, *m_buildings, c)) {
            continue;
        }
        // The Kontor whose window sent the order comes first: with several in reach the goods go
        // to the one the player trades with, not to another one nearby.
        const bool window = t.kontor_island && c.island == *t.kontor_island && c.index == t.kontor_city;
        if (window && (c.owner == ship->owner || may_trade(ship->owner, c.owner))) {
            found = i;
            break;
        }
        if (c.owner == ship->owner) {
            found = i;
            if (!t.kontor_island) {
                break;
            }
            continue;
        }
        if (!found && may_trade(ship->owner, c.owner)) {
            found = i;
        }
    }
    // S-012 brought back (OriginalBugs::remote_trade): the Kontor of the window, wherever the ship is.
    if (!found && t.kontor_island && m_world->original_bugs().remote_trade && !ship->cart()) {
        for (std::size_t i = 0; i < m_world->cities().size(); ++i) {
            const City& c = m_world->cities()[i];
            if (c.island == *t.kontor_island && c.index == t.kontor_city && c.warehouse_x && c.warehouse_y &&
                (c.owner == ship->owner || may_trade(ship->owner, c.owner))) {
                found = i;
                break;
            }
        }
    }
    if (!found) {
        return 0;
    }
    const City& found_city = m_world->cities()[*found];
    City& city = *m_world->city(found_city.island, found_city.index);
    const bool own = city.owner == ship->owner;
    std::uint16_t price = 0;
    if (!own) {
        const City::Trade* trade = city.trade_of(t.ware);
        price = trade == nullptr ? 0 : (t.to_ship ? trade->sell_price : trade->buy_price);
    }
    const std::uint32_t n = move_goods(*ship, city, t.ware, t.to_ship, t.amount, t.hold, !own, price);
    if (n == 0) {
        m_events.push_back(ShipEvent{ShipEvent::Kind::Refused, ship->id, ship->owner, city.island, city.index, t.ware});
    }
    return n;
}

bool Fleet::set_trade(const TradeSetting& s) {
    City* city = m_world->city(s.island, s.city);
    if (city == nullptr || (s.player != kNoPlayer && city->owner != s.player)) {
        return false;
    }
    return apply_trade_setting(*m_world, *m_buildings, *city, s, city->capacity);
}

TradePriceRange trade_price_range(const World& world, std::uint8_t ware) noexcept {
    // Prices range from 300/1024 of the base price to the base price, as in the original.
    const std::uint16_t base = world.goods().price(ware);
    return TradePriceRange{static_cast<std::uint16_t>(base * 300U / 1024U), base};
}

TradeSlots trade_slots(const World& world, const assets::BuildingTable& buildings, const City& city) {
    TradeSlots slots;
    for (const City::Trade& t : city.trade) {
        slots.sells += t.sell ? 1U : 0U;
        slots.buys += t.buy ? 1U : 0U;
    }
    // A Kontor trades in at most Maxware wares to sell and its second value to buy, and the limit
    // holds for a human's or a computer's only; data without Maxware (both 0) sets no limit.
    const Player* owner = world.player(city.owner);
    if (owner != nullptr && (owner->role == PlayerRole::Human || owner->role == PlayerRole::Computer)) {
        if (const assets::BuildingType* kontor = kontor_of(world, buildings, city);
            kontor != nullptr && (kontor->max_wares != 0 || kontor->max_wares2 != 0)) {
            slots.max_sells = kontor->max_wares;
            slots.max_buys = kontor->max_wares2;
        }
    }
    return slots;
}

bool apply_trade_setting(const World& world, const assets::BuildingTable& buildings, City& city, const TradeSetting& s,
                         std::uint32_t room) {
    if (!world.goods().is_trade(s.ware)) {
        return false;
    }
    if (city.trade.size() <= s.ware) {
        city.trade.resize(std::size_t{s.ware} + 1);
    }
    const TradeSlots slots = trade_slots(world, buildings, city);
    City::Trade& t = city.trade[s.ware];
    // The original's window allows no more wares than the Kontor's slots; Open1602's command checks it.
    if (slots.limited() && ((s.mode == TradeSetting::Mode::Sell && !t.sell && slots.sells >= slots.max_sells) ||
                            (s.mode == TradeSetting::Mode::Buy && !t.buy && slots.buys >= slots.max_buys))) {
        return false;
    }
    const bool natives = world.acts_as(city.owner, FactionBehaviour::Natives);
    const std::uint16_t base = world.goods().price(s.ware);
    const TradePriceRange range = trade_price_range(world, s.ware);
    const auto clamp_price = [&](std::uint16_t p) { return std::clamp(p, range.min, range.max); };
    switch (s.mode) {
        case TradeSetting::Mode::None:
            t.sell = false;
            t.buy = false;
            return true;
        case TradeSetting::Mode::Sell:
            if (!t.sell) {  // switching on: keep nothing, half the base price
                t.keep = 0;
                t.sell_price = natives ? 0 : static_cast<std::uint16_t>(base * 64U / 128U);
            }
            t.sell = true;
            t.buy = false;
            if (s.price && !natives) {
                t.sell_price = clamp_price(*s.price);
            }
            if (s.amount) {
                t.keep = *s.amount;
            }
            return true;
        case TradeSetting::Mode::Buy:
            if (!t.buy) {  // up to the room, three quarters of the base price
                t.limit = room;
                t.buy_price = natives ? 0 : static_cast<std::uint16_t>(base * 96U / 128U);
            }
            t.buy = true;
            t.sell = false;
            if (s.price && !natives) {
                t.buy_price = clamp_price(*s.price);
            }
            if (s.amount) {
                t.limit = *s.amount;
            }
            return true;
    }
    return false;
}

std::uint32_t kontor_buys(const World& world, const City& city, std::uint8_t ware) {
    const City::Trade* t = city.trade_of(ware);
    if (t == nullptr || !t->buy) {
        return 0;
    }
    // Up to the limit and never above the storage room, as Fleet::move_goods takes it.
    std::int64_t n = std::min<std::int64_t>(std::int64_t{t->limit} - city.stock(ware) + city.reserved_of(ware),
                                            city.free_space(ware));
    const Player* owner = world.player(city.owner);
    if (owner != nullptr && t->buy_price != 0 && world.behaviour(*owner) != FactionBehaviour::Natives) {
        n = std::min<std::int64_t>(n, std::max<std::int64_t>(0, owner->money) * kTon / t->buy_price);
    }
    return n < kTon ? 0 : static_cast<std::uint32_t>(n - n % kTon);  // whole tons
}

void native_village_offer(const World& world, const WorldIsland& island, City& village) {
    // A native village sells tobacco goods (north) or spices (south) and buys alcohol and cloth
    // up to 10 t, all for goodwill instead of gold; everything else is off.
    constexpr std::uint32_t kBuyLimit = 10 * 32;
    if (village.trade.size() < world.goods().end()) {
        village.trade.resize(world.goods().end());
    }
    for (City::Trade& t : village.trade) {
        t = City::Trade{};
    }
    const bool south = (island.header.climate & 1U) != 0;
    const std::uint8_t sold = south ? ware::kSpices : ware::kTobaccoGoods;
    if (sold < village.trade.size()) {
        village.trade[sold].sell = true;
    }
    for (const std::uint8_t w : {ware::kAlcohol, ware::kCloth}) {
        if (w < village.trade.size()) {
            village.trade[w].buy = true;
            village.trade[w].limit = kBuyLimit;
        }
    }
}

// ---- Trade routes ------------------------------------------------------------------------------

void Fleet::route_next_stop(Ship& ship) {
    // The next stop with a target, wrapping round; three rounds with refused transfers
    // warn the player.
    TradeRoute& route = ship.route;
    std::size_t next = route.current;
    for (std::size_t attempt = 0; attempt < TradeRoute::kStops; ++attempt) {
        ++next;
        if (next >= TradeRoute::kStops) {
            if (route.problem) {
                ++route.problem_rounds;
                if (route.problem_rounds >= 3) {
                    m_events.push_back(ShipEvent{ShipEvent::Kind::RouteWarning, ship.id, ship.owner});
                    route.problem_rounds = 1;
                }
                route.problem = false;
            } else {
                route.problem_rounds = 0;
            }
            if (route.one_way) {
                route.active = false;
                return;
            }
            next = 0;
        }
        if (!route.stops[next].target.empty()) {
            break;
        }
    }
    route.current = static_cast<std::uint8_t>(next % TradeRoute::kStops);
    const RouteStop& stop = route.stops[route.current];
    ship.target = target_valid(stop.target) ? stop.target : Target{};
    ship.held = false;
    ship.motion.path.clear();
    ship.motion.path_index = 0;
    ship.motion.failures = 0;
}

// A route's entry k is its stop's ware for hold k (the editor shows one entry per hold). The goods
// keep to those holds, so that a part load or a part delivery never pushes one ware into the hold
// of another: once set up, a route keeps its holds round after round, and holds that got mixed up
// before sort themselves out as they empty.

namespace {

/// The ware the stop loads into hold `h` (0 = none).
std::uint8_t loads_into(const RouteStop& stop, std::size_t h, std::size_t entries) {
    return h < entries && !stop.entries[h].unload ? stop.entries[h].ware : 0;
}

/// Whether any stop of the route loads `ware` (`same`) or another ware (`!same`) into hold `h`.
bool route_loads_into(const TradeRoute& route, std::size_t h, std::size_t entries, std::uint8_t ware, bool same) {
    return std::ranges::any_of(route.stops, [&](const RouteStop& s) {
        const std::uint8_t w = s.target.empty() ? 0 : loads_into(s, h, entries);
        return w != 0 && (w == ware) == same;
    });
}

}  // namespace

std::vector<std::uint8_t> Fleet::route_load_order(const Ship& ship, const RouteStop& stop, std::uint8_t ware) const {
    const std::size_t n = std::min<std::size_t>(holds(ship), 0xFF);
    const std::size_t entries = std::min(n, usable_route_entries(ship, *m_figures));
    const std::uint32_t capacity = hold_capacity(ship);
    // Best first: the ware's own holds with room, its free own holds at this stop, then at other
    // stops, other holds of the ware this stop names for nothing, free holds no stop names, and last
    // free holds other stops name for other wares (a computer's cart loads more than one hold of a
    // ware). Holds this stop names for another ware are left to that ware.
    constexpr std::size_t kRanks = 6;
    std::array<std::vector<std::uint8_t>, kRanks> ranks;
    for (std::size_t h = 0; h < n; ++h) {
        const CargoSlot& c = ship.cargo[h];
        const std::uint8_t here = loads_into(stop, h, entries);
        std::size_t rank = kRanks;
        if (c.ware == ware && c.amount < capacity) {
            if (here == ware || (here == 0 && route_loads_into(ship.route, h, entries, ware, true))) {
                rank = 0;
            } else if (here == 0) {
                rank = 3;
            }  // else not topped up: the hold empties at a delivery and goes back to its own ware
        } else if (c.ware == 0) {
            if (here == ware) {
                rank = 1;
            } else if (here != 0) {
                rank = kRanks;  // kept free for the ware this stop loads into it
            } else if (route_loads_into(ship.route, h, entries, ware, true)) {
                rank = 2;
            } else if (!route_loads_into(ship.route, h, entries, ware, false)) {
                rank = 4;
            } else {
                rank = 5;
            }
        }
        if (rank < kRanks) {
            ranks[rank].push_back(static_cast<std::uint8_t>(h));
        }
    }
    std::vector<std::uint8_t> order;
    for (const auto& r : ranks) {
        order.insert(order.end(), r.begin(), r.end());
    }
    return order;
}

std::vector<std::uint8_t> Fleet::route_unload_order(const Ship& ship, std::uint8_t ware) const {
    const std::size_t n = std::min<std::size_t>(holds(ship), 0xFF);
    const std::size_t entries = std::min(n, usable_route_entries(ship, *m_figures));
    // Holds the ware does not belong in empty first, so that its own keep what stays on board.
    std::vector<std::uint8_t> misplaced;
    std::vector<std::uint8_t> own;
    for (std::size_t h = 0; h < n; ++h) {
        if (ship.cargo[h].ware == ware) {
            (route_loads_into(ship.route, h, entries, ware, true) ? own : misplaced)
                .push_back(static_cast<std::uint8_t>(h));
        }
    }
    misplaced.insert(misplaced.end(), own.begin(), own.end());
    return misplaced;
}

bool Fleet::route_city_stop(Ship& ship, const RouteStop& stop) {
    City* city = m_world->city(stop.target.island, stop.target.city);
    if (city == nullptr || !trades_at(ship, city->owner)) {
        return false;  // no treaty: skipped without a warning, like the original
    }
    city->ships_gave_up = 0;  // a ship got through
    const bool foreign = city->owner != ship.owner;
    bool requested = false;
    const std::size_t entries = usable_route_entries(ship, *m_figures);
    // Unloads first, then loads; entries of the same ware add up.
    for (int pass = 0; pass < 2; ++pass) {
        const bool unload = pass == 0;
        std::array<bool, RouteStop::kEntries> done{};
        for (std::size_t e = 0; e < entries; ++e) {
            const RouteEntry& entry = stop.entries[e];
            if (done[e] || entry.ware == 0 || entry.unload != unload) {
                continue;
            }
            std::uint32_t amount = 0;
            for (std::size_t k = e; k < entries; ++k) {
                if (stop.entries[k].ware == entry.ware && stop.entries[k].unload == unload) {
                    amount += stop.entries[k].amount;
                    done[k] = true;
                }
            }
            const std::uint32_t have = ship.load(entry.ware);
            const std::vector<std::uint8_t> order =
                unload ? route_unload_order(ship, entry.ware) : route_load_order(ship, stop, entry.ware);
            std::uint32_t request = 0;
            if (unload) {
                request = std::min(amount, have);  // deliver up to the amount
            } else {
                request = amount > have ? std::min(amount - have, space_in(ship, entry.ware, order)) : 0U;  // fill up
                if (const std::uint32_t keep = foreign ? 0 : city->route_keep_of(entry.ware); keep != 0) {
                    // Nothing above the limit is no problem of the route either: the player wants it so.
                    const std::uint32_t stock = city->stock(entry.ware);
                    request = std::min(request, stock > keep ? stock - keep : 0U);
                }
            }
            if (request < kTon) {
                // Already full or empty enough: not a problem of the route (the original warns, S-076).
                continue;
            }
            requested = true;
            const City::Trade* trade = city->trade_of(entry.ware);
            std::uint16_t price = 0;
            if (foreign) {
                price = trade == nullptr ? 0 : (unload ? trade->buy_price : trade->sell_price);
            }
            const std::uint32_t moved =
                move_goods(ship, *city, entry.ware, !unload, request, 0xFF, foreign, price, order);
            if (moved == 0) {
                ship.route.problem = true;
                m_events.push_back(
                    ShipEvent{ShipEvent::Kind::Refused, ship.id, ship.owner, city->island, city->index, entry.ware});
            }
        }
    }
    return requested;
}

bool Fleet::route_ship_stop(Ship& ship, const RouteStop& stop) {
    Ship* other = m_world->ship(stop.target.ship);
    // Only between ships of one owner, or the pirates' plunder (Fleet::plunder).
    const bool pirate = ship.owner == pirates() && ship.owner != kNoPlayer;
    if (other == nullptr || other == &ship || (other->owner != ship.owner && !pirate)) {
        return false;
    }
    // Goods between the two ships, no money (pirates plunder this way).
    bool moved_any = false;
    const std::size_t entries = usable_route_entries(ship, *m_figures);
    for (std::size_t k = 0; k < entries; ++k) {
        const RouteEntry& e = stop.entries[k];
        if (e.ware == 0) {
            continue;
        }
        Ship& from = e.unload ? ship : *other;
        Ship& to = e.unload ? *other : ship;
        const std::uint32_t n = std::min({e.amount, from.load(e.ware), space_for(to, e.ware)});
        if (n == 0) {
            continue;
        }
        remove_cargo(from, e.ware, n, 0xFF);
        add_cargo(to, e.ware, n, 0);
        moved_any = true;
        if (ship.owner == pirates() && ship.owner != kNoPlayer) {
            m_world->diplomacy().add_trade(ship.owner, other->owner, n / 2);  // plunder pleases the pirates
        }
    }
    return moved_any;
}

}  // namespace o1602::sim

namespace o1602::sim {

std::uint16_t Fleet::state_version() const noexcept {
    return m_trader_choices != 0 || !m_trader_chosen.empty() ? 5 : 4;
}

void Fleet::save(annokit::core::ByteWriter& out) const {
    const bool trader_choices = state_version() == 5;
    out.u32(m_trader_ms);
    out.u32(m_yard_ms);
    out.u32(m_tools_given);
    out.u32(m_tools_quota);
    out.u32(m_name_index);
    out.u32(m_pirate_ms);
    out.u32(m_pirate_spawn_ms);
    out.boolean(m_pirate_armed);
    // Version 3: running explorations (the original loses them when saving, Open1602 keeps them).
    std::uint32_t exploring = 0;
    for (const Ship& s : m_world->ships()) {
        exploring += s.explore_steps != 0 ? 1U : 0U;
    }
    out.u32(exploring);
    for (const Ship& s : m_world->ships()) {
        if (s.explore_steps != 0) {
            out.u32(s.id);
            out.u8(s.explore_steps);
            out.u64(s.explore_next_ms);
        }
    }
    // Version 4: the market statistics of the last pass, which set the free trader's prices until
    // the next one (a loaded game must trade as the running one did).
    out.u32(static_cast<std::uint32_t>(m_market.size()));
    for (const Market& m : m_market) {
        out.u64(m.demand);
        out.u64(m.demand_value);
        out.u64(m.offer);
        out.u64(m.offer_value);
    }
    // Version 5: the free traders' choices under Rules::trader_reach.
    if (trader_choices) {
        out.u32(m_trader_choices);
        out.u32(static_cast<std::uint32_t>(m_trader_chosen.size()));
        for (const auto& [kontor, choice] : m_trader_chosen) {
            out.u32(kontor);
            out.u32(choice);
        }
    }
}

annokit::core::Status Fleet::load(annokit::core::ByteReader& reader, std::uint16_t version) {
    if (version < 1 || version > kMaxStateVersion) {
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported,
                                         "FLET: version " + std::to_string(version));
    }
    StateIn in(reader);
    const std::uint32_t trader = in.u32();
    const std::uint32_t yard = in.u32();
    const std::uint32_t tools = in.u32();
    const std::uint32_t quota = in.u32();
    const std::uint32_t name = in.u32();
    // Read whole first, then taken over: a failed load changes neither the fleet nor the ships.
    std::uint32_t pirate_ms = m_pirate_ms;
    std::uint32_t pirate_spawn_ms = m_pirate_spawn_ms;
    bool pirate_armed = m_pirate_armed;
    if (version >= 2) {
        pirate_ms = in.u32() % 10'000U;
        pirate_spawn_ms = in.u32();
        pirate_armed = in.boolean();
    }
    struct Exploring {
        std::uint32_t id;
        std::uint8_t steps;
        std::uint64_t next;
    };
    std::vector<Exploring> exploring;
    if (version >= 3) {
        in.list(exploring, 13, [&](Exploring& e) {
            e.id = in.u32();
            e.steps = in.u8();
            e.next = in.u64();
        });
    }
    std::vector<Market> market;
    if (version >= 4) {
        in.list(market, 32, [&](Market& m) {
            m.demand = in.u64();
            m.demand_value = in.u64();
            m.offer = in.u64();
            m.offer_value = in.u64();
        });
    }
    std::uint32_t trader_choices = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> trader_chosen;
    if (version >= 5) {
        trader_choices = in.u32();
        in.list(trader_chosen, 8, [&](std::pair<std::uint32_t, std::uint32_t>& c) {
            c.first = in.u32();
            c.second = in.u32();
        });
    }
    if (!in.ok()) {
        return annokit::core::make_error(annokit::core::ErrorCode::InvalidFormat, "FLET: cut off");
    }
    m_pirate_ms = pirate_ms;
    m_pirate_spawn_ms = pirate_spawn_ms;
    m_pirate_armed = pirate_armed;
    for (const Exploring& e : exploring) {
        if (Ship* s = m_world->ship(e.id)) {
            s->explore_steps = e.steps;
            s->explore_next_ms = e.next;
        }
    }
    m_market = std::move(market);
    m_trader_choices = trader_choices;
    m_trader_chosen.clear();
    for (const auto& [kontor, choice] : trader_chosen) {
        m_trader_chosen[kontor] = choice;
    }
    // Within their periods (trader check 10 s, shipyard second), like the pirates' clock: a larger
    // value would make the first tick catch up millions of shipyard seconds.
    m_trader_ms = trader % 10'000U;
    m_yard_ms = yard % 1000U;
    m_tools_given = tools;
    m_tools_quota = quota;
    m_name_index = name;
    return annokit::core::Ok{};
}

}  // namespace o1602::sim
