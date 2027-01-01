// SPDX-License-Identifier: GPL-3.0-or-later
//
// The building tasks of the computer players: each runs its site
// search step by step and builds the best site through the normal build order; roads, fields,
// the survey of a city (task 8) and the maintenance sweep.
#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <vector>

#include "ai_engine.hpp"
#include "ai_tables.hpp"
#include "ai_view.hpp"

#include "o1602/sim/construction.hpp"
#include "o1602/sim/growth.hpp"
#include "o1602/sim/houses.hpp"
#include "o1602/sim/logistics.hpp"

namespace o1602::sim::ai {

namespace {

namespace hs = house_service;

constexpr std::array<std::array<std::int32_t, 2>, 4> kStep{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}};
constexpr std::uint32_t kTowerRings = 12;  // improved computers: rings a tower search goes out

bool is_workshop_task(std::uint8_t task) {
    switch (task) {
        case kBakery:
        case kMill:
        case kWeaving:
        case kButcher:
        case kTobaccoGoods:
        case kSmelter:
        case kToolsmith:
        case kTailor:
        case kRum:
        case kSwords:
        case kMuskets:
        case kGoldsmith:
            return true;
        default:
            return false;
    }
}

bool is_farm_task(std::uint8_t task) {
    switch (task) {
        case kCotton:
        case kWine:
        case kSpices:
        case kCocoa:
        case kCattle:
        case kTobacco:
        case kSheep:
        case kSugar:
            return true;
        default:
            return false;
    }
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Slot bookkeeping

void Engine::slot_built(AiPlayer& p, std::uint8_t slot) {
    if (CityPlan* r = current_plan(p)) {
        ++r->slots[slot].count;
    }
    p.present[slot] = true;
}

void Engine::slot_ok(AiPlayer& p, std::uint8_t slot) {
    if (CityPlan* r = current_plan(p)) {
        r->slots[slot].attempts = 0;
        r->slots[slot].fail_level = 0;
    }
}

std::uint16_t Engine::slot_fail(AiPlayer& p, std::uint8_t slot) {
    CityPlan* r = current_plan(p);
    if (r == nullptr) {
        return 2;
    }
    SlotState& s = r->slots[slot];
    ++s.attempts;
    if (s.attempts >= 2 && s.fail_level < kNoSiteLevel) {
        ++s.fail_level;
        s.attempts = 0;
        if (s.fail_level >= kNoSiteLevel) {
            log(p, "city %u/%u: no site for slot %u after repeated tries", r->island, r->city, unsigned{slot});
        }
    }
    return s.fail_level >= kNoSiteLevel ? s.fail_level : 0;
}

std::int32_t Engine::slot_present(const AiPlayer& p, std::uint8_t slot) const {
    if (p.surveyed < p.cities) {
        return -1;  // not every city surveyed since the init: counts as present
    }
    return p.present[slot] ? 1 : 0;
}

// ---------------------------------------------------------------------------------------------
// Building through the build order

std::size_t Engine::build(AiPlayer& p, std::vector<BuildItem> items, bool orient) {
    if (items.empty()) {
        return 0;
    }
    BuildOrder order;
    order.player = p.player;
    order.island = p.island;
    order.items = std::move(items);
    order.orient_to_road = orient;
    const CommandResult r = execute(order);
    return r.build ? r.build->placed : 0;
}

std::size_t Engine::demolish_tile(AiPlayer& p, std::int32_t x, std::int32_t y) {
    log(p, "demolish %d,%d id %u", x, y, tile(p.island, x, y).valid() ? tile(p.island, x, y).type->id : 0U);
    DemolishOrder order;
    order.player = p.player;
    order.island = p.island;
    order.from = TilePos{x, y};
    order.to = TilePos{x, y};
    return execute(order).demolished;
}

std::int32_t Engine::road_line(AiPlayer& p, std::int32_t x, std::int32_t y, std::int32_t len, std::uint8_t dir,
                               bool force) {
    // A straight dirt road with wooden bridges, at most 13 tiles (the original makes
    // 6 of a longer one). A line that runs into a road ends there.
    (void)force;
    len = std::clamp(len, 0, 13);
    const assets::BuildingType* dirt = by_id(id::kRoadDirt);
    const assets::BuildingType* bridge = by_id(id::kBridgeWood);
    if (dirt == nullptr || len == 0) {
        return 0;
    }
    const auto& d = kStep[dir & 3U];
    std::vector<BuildItem> items;
    std::int32_t cx = x;
    std::int32_t cy = y;
    for (std::int32_t i = 0; i < len; ++i, cx += d[0], cy += d[1]) {
        const Tile t = tile(p.island, cx, cy);
        if (!t.valid() || (t.city != p.city)) {
            break;
        }
        if (t.kind == kind::kRoad || t.kind == kind::kBridge) {
            if (!items.empty()) {
                break;
            }
            continue;
        }
        if (t.kind == kind::kForest || t.kind == kind::kGround || t.kind == kind::kRuin) {
            items.push_back(BuildItem{dirt->id, cx, cy, 0, 0});
            continue;
        }
        if (t.kind == kind::kRiver && bridge != nullptr) {
            items.push_back(BuildItem{bridge->id, cx, cy, static_cast<std::uint8_t>(dir & 1U), 0});
            continue;
        }
        break;
    }
    if (items.empty()) {
        return 0;
    }
    // One more tile to reach a road beside the end.
    const Tile after = tile(p.island, cx, cy);
    if (after.valid() && after.city == p.city && after.kind != kind::kRoad &&
        (after.kind == kind::kForest || after.kind == kind::kGround || after.kind == kind::kRuin)) {
        bool next_to_road = false;
        for (const auto& n : kStep) {
            const Tile o = tile(p.island, cx + n[0], cy + n[1]);
            next_to_road =
                next_to_road || (o.valid() && o.city == p.city && (o.kind == kind::kRoad || o.kind == kind::kBridge));
        }
        if (next_to_road) {
            items.push_back(BuildItem{dirt->id, cx, cy, 0, 0});
        }
    }
    return static_cast<std::int32_t>(build(p, std::move(items), false));
}

std::int32_t Engine::road_three(AiPlayer& p, std::int32_t x, std::int32_t y, std::uint8_t dir, std::int32_t right,
                                std::int32_t left, std::int32_t back, bool force) {
    // Three straight roads from one point; seven or more tiles open new sites.
    std::int32_t placed = road_line(p, x, y, back, static_cast<std::uint8_t>((dir + 2U) & 3U), true);
    placed += road_line(p, x, y, right, static_cast<std::uint8_t>((dir + 1U) & 3U), force);
    placed += road_line(p, x, y, left, static_cast<std::uint8_t>((dir + 3U) & 3U), force);
    roads_laid(p, placed);
    return placed;
}

void Engine::roads_laid(AiPlayer& p, std::int32_t placed) {
    if (placed >= kOpeningRoad) {
        if (CityPlan* r = current_plan(p)) {
            for (std::size_t i = 0; i < r->slots.size(); ++i) {
                if (road_resets(i == kSlotKapelle ? settling_district(p, *r) : !classic(), i, r->slots[i].fail_level)) {
                    r->slots[i].attempts = 0;
                }
            }
            r->flags &= ~city_flag::kMarket;
        }
        push(p, kLayout, true);
    }
}

std::int32_t Engine::pave_plot(AiPlayer& p, const ServicePlot& plot, const ServiceArea* site) {
    const auto road = [&](std::int32_t x, std::int32_t y) {
        const Tile t = tile(p.island, x, y);
        return t.valid() && t.city == p.city && (t.kind == kind::kRoad || t.kind == kind::kBridge);
    };
    const auto ground = [&](std::int32_t x, std::int32_t y) {
        const Tile t = tile(p.island, x, y);
        return t.valid() && t.city == p.city &&
               (t.kind == kind::kGround || t.kind == kind::kForest || t.kind == kind::kRuin);
    };
    std::int32_t placed = 0;
    for (const ServiceArea& line : plot_lines(plot)) {
        if (site != nullptr && !line.overlaps(site->x0 - 1, site->y0 - 1, site->x1 + 1, site->y1 + 1)) {
            continue;
        }
        // Along the line both ways, from every tile that meets a road up to what stands in the way.
        const std::int32_t dx = line.x1 > line.x0 ? 1 : 0;
        const std::int32_t dy = 1 - dx;
        const std::int32_t n = std::max(line.x1 - line.x0, line.y1 - line.y0) + 1;
        std::vector<std::uint8_t> joined(static_cast<std::size_t>(n));
        const auto walk = [&](std::int32_t from, std::int32_t to, std::int32_t step) {
            bool on = false;
            for (std::int32_t i = from; i != to; i += step) {
                const std::int32_t x = line.x0 + dx * i;
                const std::int32_t y = line.y0 + dy * i;
                on = road(x, y) ||
                     (ground(x, y) &&
                      (on || std::ranges::any_of(kStep, [&](const auto& d) { return road(x + d[0], y + d[1]); })));
                joined[static_cast<std::size_t>(i)] |= on ? 1 : 0;
            }
        };
        walk(0, n, 1);
        walk(n - 1, -1, -1);
        std::vector<BuildItem> items;
        for (std::int32_t i = 0; i < n; ++i) {
            const std::int32_t x = line.x0 + dx * i;
            const std::int32_t y = line.y0 + dy * i;
            if (joined[static_cast<std::size_t>(i)] != 0 && !road(x, y)) {
                items.push_back(BuildItem{id::kRoadDirt, x, y, 0, 0});
            }
        }
        placed += static_cast<std::int32_t>(build(p, std::move(items), false));
        if (site == nullptr && placed >= kOpeningRoad) {
            break;
        }
    }
    return placed;
}

void Engine::plaza_ring(AiPlayer& p) {
    // A square around the Kontor.
    const City* c = current_city(p);
    const assets::BuildingType* square = by_id(id::kSquare);
    if (c == nullptr || square == nullptr || !c->warehouse_x || !c->warehouse_y) {
        return;
    }
    const Tile k = tile(p.island, *c->warehouse_x, *c->warehouse_y);
    if (!k.valid()) {
        return;
    }
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    rotated_size(*k.type, island_of(p.island).map.top(*c->warehouse_x, *c->warehouse_y).rotation, w, h);
    const std::int32_t x0 = *c->warehouse_x - 1;
    const std::int32_t y0 = *c->warehouse_y - 1;
    const std::int32_t x1 = *c->warehouse_x + static_cast<std::int32_t>(w);
    const std::int32_t y1 = *c->warehouse_y + static_cast<std::int32_t>(h);
    std::vector<BuildItem> items;
    for (std::int32_t y = y0; y <= y1; ++y) {
        for (std::int32_t x = x0; x <= x1; ++x) {
            if (x != x0 && x != x1 && y != y0 && y != y1) {
                continue;
            }
            const Tile t = tile(p.island, x, y);
            if (t.valid() && t.city == p.city &&
                (t.kind == kind::kForest || t.kind == kind::kGround || t.kind == kind::kRuin)) {
                items.push_back(BuildItem{square->id, x, y, 0, 0});
            }
        }
    }
    build(p, std::move(items), false);
}

bool in_wood_reach(const std::vector<WoodReach>& reaches, std::int32_t x, std::int32_t y) {
    return std::any_of(reaches.begin(), reaches.end(), [&](const WoodReach& w) {
        const std::int32_t dx = std::max({w.x0 - x, 0, x - w.x1});
        const std::int32_t dy = std::max({w.y0 - y, 0, y - w.y1});
        const std::vector<std::uint8_t>& circle = circle_table(w.radius);
        return dy <= w.radius && static_cast<std::size_t>(dy) < circle.size() &&
               dx <= circle[static_cast<std::size_t>(dy)];
    });
}

std::vector<WoodReach> Engine::woodcutters_near(AiPlayer& p, std::int32_t x0, std::int32_t y0, std::int32_t x1,
                                                std::int32_t y1, std::int32_t n) {
    std::vector<WoodReach> reaches;
    const IslandMap& map = island_of(p.island).map;
    rings(p, RingFilter::Own, x0, y0, x1, y1, n + kWoodcutterReach,
          [&](const Tile& t, std::int32_t, std::int32_t, std::int32_t) {
              if (!t.origin || t.raw != ware::kTree || t.ware != ware::kWood || t.owner != p.player) {
                  return;
              }
              std::uint32_t w = 0;
              std::uint32_t h = 0;
              rotated_size(*t.type,
                           map.top(static_cast<std::uint32_t>(t.ox), static_cast<std::uint32_t>(t.oy)).rotation, w, h);
              reaches.push_back(WoodReach{t.ox, t.oy, t.ox + static_cast<std::int32_t>(w) - 1,
                                          t.oy + static_cast<std::int32_t>(h) - 1, t.type->radius});
          });
    return reaches;
}

std::vector<PastureSpare> Engine::pastures_near(AiPlayer& p, std::int32_t x0, std::int32_t y0, std::int32_t x1,
                                                std::int32_t y1, std::int32_t n) {
    // Open1602 (feedback 21): the player's pastures near the rings and the grass each has beyond
    // what the sweep wants (as the sweep counts it); a woodcutter takes no more of their meadow
    // than that (Merlin, 2026-12-07).
    std::vector<WoodReach> reaches;
    const IslandMap& map = island_of(p.island).map;
    rings(p, RingFilter::Own, x0, y0, x1, y1, n + kWoodcutterReach,
          [&](const Tile& t, std::int32_t, std::int32_t, std::int32_t) {
              if (!t.origin || t.raw != ware::kGrass || t.type->radius == 0 || t.owner != p.player) {
                  return;
              }
              std::uint32_t w = 0;
              std::uint32_t h = 0;
              rotated_size(*t.type,
                           map.top(static_cast<std::uint32_t>(t.ox), static_cast<std::uint32_t>(t.oy)).rotation, w, h);
              reaches.push_back(WoodReach{t.ox, t.oy, t.ox + static_cast<std::int32_t>(w) - 1,
                                          t.oy + static_cast<std::int32_t>(h) - 1, t.type->radius});
          });
    std::vector<PastureSpare> pastures;
    for (const WoodReach& r : reaches) {
        const Tile farm = tile(p.island, r.x0, r.y0);
        if (!farm.valid()) {
            continue;
        }
        std::int32_t grass = 0;
        rings(
            p, RingFilter::Own, r.x0, r.y0, r.x1, r.y1, r.radius,
            [&](const Tile& o, std::int32_t, std::int32_t, std::int32_t) { grass += o.ware == ware::kGrass ? 1 : 0; });
        pastures.push_back(PastureSpare{r, grass - fields_needed(*farm.type)});
    }
    return pastures;
}

bool Engine::bare_ground_planted(bool improved, std::int32_t tile_kind, std::uint8_t ware, bool bears) noexcept {
    return improved && tile_kind == kind::kGround && ware == 0 && bears;
}

bool Engine::bare_ground_planted(const AiPlayer& p, const Tile& t, std::int32_t x, std::int32_t y,
                                 std::uint8_t field_ware) const {
    // Only with "Fertile" (Rules::fertile_fields), where such ground bears in full; else it bears
    // a quarter at most and the field takes the town's land for little. Only the dry ground among
    // the fields, whose Randwachs is below the full (growth 32 of 32): bare ground at the full
    // Randwachs is the meadow cattle grazed, which grows back, and the land of the town's houses
    // (with it the second computer of the arena built 80 houses in the hour instead of 119).
    const bool improved = !classic() && m_world.fertile_fields();
    const bool bare = improved && t.kind == kind::kGround && t.ware == 0 && t.growth < 32;
    return bare_ground_planted(improved, t.kind, t.ware, bare && field_bears(p, field_ware, x, y));
}

bool Engine::field_bears(const AiPlayer& p, std::uint8_t field_ware, std::int32_t x, std::int32_t y) const {
    // Only a crop withers (the table's withered record) on poor ground; trees and the herds' grass
    // grow on every tile, the desert too (issue 949: the woodcutters left the desert in reach bare).
    const assets::BuildingType* ripe = producer(field_ware, 0);
    const bool crop = ripe != nullptr && withered_record(m_buildings, *ripe) != nullptr;
    return !crop || tile_fertile_at(m_world, m_buildings, p.island, field_ware, x, y, 0);
}

bool Engine::mark_spot(const AiPlayer& p, const Tile& t, std::int32_t x, std::int32_t y,
                       const assets::BuildingType& field, std::uint8_t field_ware) const {
    // Open1602: the improved computer plants on the ground's marks (swamp, desert and landscape
    // marks: ground without a product kind or ware) where a player may place the field and the
    // crop grows (feedback 19); the original takes only ruins, meadow and trees.
    return !classic() && t.kind == kind::kGround && t.prod == 0 && t.ware == 0 && can_place(p, field, x, y, 1, 1) &&
           field_bears(p, field_ware, x, y);
}

std::int32_t Engine::fields_needed(const assets::BuildingType& farm) noexcept {
    // The fields the maintenance sweep wants a farm to have (S-100), grain farms half.
    return farm.ware == ware::kGrain ? 7 : 14;
}

bool Engine::gaps_affordable(const AiPlayer& p, std::uint8_t field_ware, std::int32_t fields) const {
    // The budget's room for a farm's worth of fields, as any build: their gold now, nothing a minute.
    const assets::BuildingType* ripe = producer(field_ware, 0);
    Commitment plan;
    plan.cost = ripe != nullptr ? std::int64_t{ripe->build_cost.money} * fields : 0;
    return ripe != nullptr && can_commit(p, plan, Spend::Building);
}

void Engine::fill_fields(AiPlayer& p, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1,
                         std::int32_t rings_n, std::uint8_t field_ware, std::uint8_t radius, std::int32_t fell) {
    // Fields in rings around the farm, inside its reach, on ruins, meadows and trees.
    // Fix S-122: other crops leave the trees in reach of the city's own woodcutters standing; the
    // original plants over them, and the woodcutter replants and is torn down in turn. Open1602: the
    // improved computer still takes up to `fell` of them, the fields its farm lacks, nearest first:
    // trees amid the fields keep the farmer from the fields behind them (feedback 19).
    // Only what grows on land: a fisher's raw material is the sea itself.
    if (field_ware < ware::kCornField || field_ware > ware::kTree) {
        return;
    }
    const assets::BuildingType* ripe = producer(field_ware, 0);
    if (ripe == nullptr) {
        return;
    }
    const assets::BuildingType* growing = growing_record(m_buildings, *ripe);
    const assets::BuildingType* base = growing != nullptr ? growing : ripe;
    const std::vector<std::uint8_t> circle = circle_half_widths(radius);
    // Open1602 (feedback 21, K1): an improved computer's pasture clears the trees of its whole
    // catchment as the key "Plant all farm fields" does (clear_pasture), not only those of the rings
    // where the island grows grass of its own.
    const bool pasture = field_ware == ware::kGrass && !classic();
    std::vector<WoodReach> woods;
    if (field_ware != ware::kTree) {
        woods = woodcutters_near(p, x0, y0, x1, y1, pasture ? std::max<std::int32_t>(rings_n, radius) : rings_n);
    }
    // Open1602 (feedback 22): an improved computer's crop fells a tree in a woodcutter's reach only
    // while each woodcutter that reaches it keeps the trees it needs (fields_needed), as a
    // woodcutter takes only the meadow a pasture spares; new farms felled the whole forest of a
    // woodcutter, which then stood amid fields with nothing to cut.
    std::vector<std::int32_t> wood_spare;
    for (const WoodReach& r : classic() ? std::vector<WoodReach>{} : woods) {
        std::int32_t trees = 0;
        rings(p, RingFilter::Own, r.x0, r.y0, r.x1, r.y1, r.radius,
              [&](const Tile& o, std::int32_t, std::int32_t, std::int32_t) { trees += o.ware == ware::kTree ? 1 : 0; });
        const Tile cutter = tile(p.island, r.x0, r.y0);
        wood_spare.push_back(cutter.valid() ? trees - fields_needed(*cutter.type) : 0);
    }
    const auto woods_spare = [&](std::int32_t x, std::int32_t y) {
        bool spare = true;
        for (std::size_t i = 0; i < wood_spare.size(); ++i) {
            spare = spare && (wood_spare[i] > 0 || !in_wood_reach({woods[i]}, x, y));
        }
        for (std::size_t i = 0; spare && i < wood_spare.size(); ++i) {
            wood_spare[i] -= in_wood_reach({woods[i]}, x, y) ? 1 : 0;
        }
        return spare;
    };
    // Open1602 (feedback 21): an improved woodcutter plants nothing a pasture of its city would
    // fell; a pasture left short felled the trees again in the same sweep, round after round, the
    // woodcutter paying for each tree.
    std::vector<PastureSpare> pastures;
    if (field_ware == ware::kTree && !classic()) {
        pastures = pastures_near(p, x0, y0, x1, y1, rings_n);
    }
    // A tree goes in a pasture's reach only where the pasture keeps the grass it needs: on its
    // meadow only while it has grass to spare (each such tree takes one), elsewhere only while it
    // lacks none, as a short pasture fells whatever stands in its reach.
    // The sweep counts a pasture's grass in the square rings about it (rings), so do its shares.
    const auto counted = [](const WoodReach& r, std::int32_t x, std::int32_t y) {
        return std::max({r.x0 - x, 0, x - r.x1}) <= r.radius && std::max({r.y0 - y, 0, y - r.y1}) <= r.radius;
    };
    const auto pastures_allow = [&](std::int32_t x, std::int32_t y, bool grass) {
        const std::int32_t least = grass ? 1 : 0;
        bool allow = true;
        for (const PastureSpare& g : pastures) {
            allow = allow && (g.spare >= least || !counted(g.reach, x, y));
        }
        if (allow && grass) {
            for (PastureSpare& g : pastures) {
                g.spare -= counted(g.reach, x, y) ? 1 : 0;
            }
        }
        return allow;
    };
    std::vector<BuildItem> items;
    std::int32_t felled = 0;  // for the log: trees in a woodcutter's reach taken, ground marks
    std::int32_t marks = 0;
    for (std::int32_t r = 1; r <= rings_n; ++r) {
        const std::int32_t l = x0 - r;
        const std::int32_t rt = x1 + r;
        const std::int32_t t = y0 - r;
        const std::int32_t b = y1 + r;
        std::vector<std::pair<std::int32_t, std::int32_t>> ring;
        for (std::int32_t x = l; x <= rt; ++x) {
            ring.emplace_back(x, t);
        }
        for (std::int32_t y = t + 1; y < b; ++y) {
            ring.emplace_back(l, y);
            ring.emplace_back(rt, y);
        }
        for (std::int32_t x = l; x <= rt; ++x) {
            ring.emplace_back(x, b);
        }
        for (const auto& [x, y] : ring) {
            const Tile tl = tile(p.island, x, y);
            if (!tl.valid() || tl.city != p.city || tl.ware == field_ware || !tl.origin ||
                (pasture && tl.ware == ware::kTree)) {
                continue;
            }
            const std::int32_t dx = std::max({x0 - x, 0, x - x1});
            const std::int32_t dy = std::max({y0 - y, 0, y - y1});
            if (dy > radius || dx > circle[static_cast<std::size_t>(dy)]) {
                continue;
            }
            if (!((tl.ware == 0 && tl.kind == kind::kRuin) || tl.ware == ware::kGrass || tl.ware == ware::kTree) &&
                !bare_ground_planted(p, tl, x, y, field_ware) && !mark_spot(p, tl, x, y, *base, field_ware)) {
                continue;
            }
            if (!pastures.empty() && !pastures_allow(x, y, tl.ware == ware::kGrass)) {
                continue;
            }
            if (tl.ware == ware::kTree && in_wood_reach(woods, x, y)) {
                if (classic() || fell <= 0 || !woods_spare(x, y)) {
                    continue;
                }
                --fell;
                ++felled;
            }
            if (tl.kind == kind::kGround && tl.prod == 0 && tl.ware == 0) {
                ++marks;  // only mark_spot lets such ground through
            }
            // Open1602 (feedback 19, K2): a pasture's grass is the grass of the island's ground there
            // (under ruins and trees too), so that desert stays desert; the meadow record made green
            // squares in the desert. Where that ground grows no grass of its own, none.
            const assets::BuildingType* planted = base;
            if (field_ware == ware::kGrass && !classic()) {
                const MapCell& under =
                    island_of(p.island).map.ground(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
                const assets::BuildingType* ground = under.empty() ? nullptr : m_buildings.by_sprite(under.sprite);
                planted = ground != nullptr ? own_grass(m_buildings, *ground) : nullptr;
                if (planted == nullptr) {
                    continue;
                }
            } else {
                const std::uint32_t variants = std::max<std::uint32_t>(base->rand_count, 1);
                const std::uint32_t pick = rng().below(variants);
                if (const assets::BuildingType* v = m_buildings.by_record(base->record + pick * base->rand_add)) {
                    planted = v;
                }
            }
            items.push_back(BuildItem{planted->id, x, y, 0, 0});
            if (items.size() >= 64) {
                break;
            }
        }
    }
    const std::int32_t cleared = pasture ? clear_pasture(p, x0, y0, woods, fell, felled) : 0;
    const std::size_t want = items.size();
    const std::int64_t before = player(p).money;
    const std::size_t placed = build(p, std::move(items), false);
    // Only what was placed: the sweep repeats the attempts that place nothing.
    if (!classic() && (placed != 0 || cleared != 0)) {
        log(p,
            "fields at %d,%d ware %u: %zu of %zu placed, %d trees cleared, %d trees in a woodcutter's reach, %d on "
            "ground marks, gold %lld",
            x0, y0, unsigned{field_ware}, placed, want, cleared, felled, marks,
            static_cast<long long>(before - player(p).money));
    }
}

std::int32_t Engine::clear_pasture(AiPlayer& p, std::int32_t x, std::int32_t y, const std::vector<WoodReach>& woods,
                                   std::int32_t& fell, std::int32_t& felled) {
    // What the key "Plant all farm fields" at the pasture does (pasture_clearing) to trees: every one of
    // its catchment, young ones too, nearest first, demolished as a click of the player's would,
    // so the ground comes back as after any felling. Trees in reach of the city's own woodcutters
    // stay, as fill_fields leaves them, but for the `fell` the pasture lacks.
    // ai-view: eigen: the trees of its own pasture's catchment
    const std::vector<TilePos> trees = pasture_clearing(m_world, m_buildings, p.player, p.island, TilePos{x, y});
    std::int32_t cleared = 0;
    for (const TilePos& at : trees) {
        const Tile tl = tile(p.island, at.x, at.y);
        if (tl.city != p.city || tl.kind == kind::kRuin) {
            continue;  // fill_fields lays grass over the ruins
        }
        if (in_wood_reach(woods, at.x, at.y)) {
            if (fell <= 0) {
                continue;
            }
            --fell;
            ++felled;
        }
        DemolishOrder order;
        order.player = p.player;
        order.island = p.island;
        order.from = at;
        order.to = at;
        cleared += execute(order).demolished != 0 ? 1 : 0;
    }
    return cleared;
}

// ---------------------------------------------------------------------------------------------
// The building tasks

void Engine::task_building(AiPlayer& p, std::uint8_t task) {
    if (task == kWoodcutter || task == kGrainFarm || is_farm_task(task)) {
        task_farm(p, task);
        return;
    }
    if (is_workshop_task(task) || task == kStonemason || task == kCannonFoundry || task == kHunter) {
        task_workshop(p);
        return;
    }
    if (public_task(slots(), task)) {
        task_public(p, task);
        return;
    }
    switch (task) {
        case kHouses:
            task_houses(p);
            return;
        case kMarket:
            task_market(p);
            return;
        case kQuarry:
        case kIronMine:
        case kGoldMine:
            task_mine(p);
            return;
        case kFisher:
            task_fisher(p);
            return;
        case kShipyard:
            task_shipyard(p);
            return;
        case kShipyardUpgrade:
            task_shipyard_upgrade(p);
            return;
        case kCastle:
            task_military(p);
            return;
        case kDenkmal:
            task_denkmal(p);
            return;
        default:
            pop(p);
            return;
    }
}

void Engine::task_farm(AiPlayer& p, std::uint8_t task) {
    const bool done = task == kGrainFarm ? search_grain(p) : search_farm(p, task == kWoodcutter);
    if (!done) {
        return;
    }
    pop(p);
    refund(p);
    Search s = p.search;
    const assets::BuildingType* b = by_id(s.building);
    if (b == nullptr) {
        return;
    }
    p.search.move_x = -1;
    p.search.move_y = -1;
    if (s.move_x >= 0) {
        // Open1602: a farm with too little room moves to the site found (relocate_farm).
        if (s.best > 0) {
            if (s.stub_x >= 0) {
                build(p, {BuildItem{id::kRoadDirt, s.stub_x, s.stub_y, 0, 0}}, false);
            }
            MoveOrder order;
            order.player = p.player;
            order.island = p.island;
            order.from = TilePos{s.move_x, s.move_y};
            order.x = s.best_x0;
            order.y = s.best_y0;
            if (execute(order).accepted) {
                log(p, "moved farm %u from %d,%d to %d,%d", b->id, s.move_x, s.move_y, s.best_x0, s.best_y0);
                std::int32_t rings_n = task == kGrainFarm ? 1 : (task == kSheep || task == kWoodcutter) ? 3 : 2;
                const std::uint8_t field = task == kWoodcutter ? ware::kTree : b->raw_ware;
                fill_fields(p, s.best_x0, s.best_y0, s.best_x1, s.best_y1, rings_n, field, b->radius,
                            fields_needed(*b));
                slot_ok(p, s.slot);
                return;
            }
        }
        // No site it can move to: pulled down as without moving (sweep), its slot builds a new one.
        demolish_tile(p, s.move_x, s.move_y);
        return;
    }
    // Open1602: a hungry rival's pasture or grain farm with no site beside its roads takes one off
    // them, with a road to it (farm_by_path).
    if (s.best <= 0 && rivals() && !p.pirates && (s.slot == kSlotCattle || s.slot == kSlotGrain)) {
        if (const City* here = city(p.island, p.city);
            here != nullptr && food_behind(*here) && farm_by_path(p, *b, task == kGrainFarm)) {
            s = p.search;
        }
    }
    if (s.best > 0) {
        std::vector<BuildItem> items;
        if (s.stub_x >= 0) {
            items.push_back(BuildItem{id::kRoadDirt, s.stub_x, s.stub_y, 0, 0});
        }
        items.push_back(BuildItem{b->id, s.best_x0, s.best_y0, 0, 0});
        build(p, std::move(items), true);
        const Tile t = tile(p.island, s.best_x0, s.best_y0);
        if (t.valid() && t.type != nullptr && t.type->id == b->id && t.origin) {
            std::int32_t rings_n = 2;
            if (task == kGrainFarm) {
                rings_n = 1;
            } else if (task == kSheep || task == kWoodcutter) {
                rings_n = 3;
            }
            const std::uint8_t field = task == kWoodcutter ? ware::kTree : b->raw_ware;
            fill_fields(p, s.best_x0, s.best_y0, s.best_x1, s.best_y1, rings_n, field, b->radius, fields_needed(*b));
            slot_built(p, s.slot);
            if (task == kWine || task == kSugar) {
                p.present[kSlotAlcohol] = true;
            }
            slot_ok(p, s.slot);
            slot_ok(p, kSlotMarket);
            expand_frontier(p, s, *b, field);
            return;
        }
        // The build failed. The original counts no failure and searches the same site again at
        // once, over and over; Open1602's improved computers count it, so that the slot rests
        // after a few tries instead of holding up the city.
        if (!classic()) {
            log(p, "city %u/%u: building %u at %d,%d could not be built", p.island, p.city, b->id, s.best_x0,
                s.best_y0);
            slot_fail(p, s.slot);
        }
        return;
    }
    if (slot_fail(p, s.slot) == 0) {
        push(p, kRoads, true);
    } else if (!classic() && !p.pirates && std::ranges::find(kFieldSlots, s.slot) != kFieldSlots.end()) {
        // Open1602: with no site left in its land, an improved computer claims open land of the
        // island for its farms with a market (claim_fields).
        (void)claim_fields(p, s.slot, b->raw_ware);
    }
}

void Engine::task_workshop(AiPlayer& p) {
    const assets::BuildingType* b = by_id(p.search.building);
    if (b == nullptr) {
        pop(p);
        refund(p);
        return;
    }
    const std::uint8_t task = top(p);
    bool done = false;
    if (task == kHunter) {
        done = search_hunter(p);
    } else if (task == kStonemason) {
        done = search_stonemason(p);
    } else {
        // A package's workshop of another footprint than the original's 2 x 2 is placed by its size.
        const bool sized = p.search.slot >= kSlots && (b->size_x != 2 || b->size_y != 2);
        done = search_workshop(p, task == kCannonFoundry || sized);
    }
    if (!done) {
        return;
    }
    pop(p);
    refund(p);
    const Search s = p.search;
    if (s.best > 0) {
        const std::uint8_t rotation = (s.best_x1 - s.best_x0 + 1) != static_cast<std::int32_t>(b->size_x) ? 1 : 0;
        if (build(p, {BuildItem{b->id, s.best_x0, s.best_y0, rotation, 0}}, true) != 0) {
            slot_built(p, s.slot);
            slot_ok(p, s.slot);
            slot_ok(p, kSlotMarket);
            expand_frontier(p, s, *b, 0);
        } else if (!classic()) {
            // As for the farms: an improved computer counts a build that failed.
            log(p, "city %u/%u: building %u at %d,%d could not be built", p.island, p.city, b->id, s.best_x0,
                s.best_y0);
            slot_fail(p, s.slot);
        }
        return;
    }
    log_no_site(p, b->id);
    if (slot_fail(p, s.slot) == 0) {
        if (task != kStonemason) {
            push(p, kRoads, true);
        }
    } else if (task != kStonemason && task != kHunter && !leave_basin(p)) {
        expand_frontier(p, s, *b, 0);
    }
}

void Engine::task_houses(AiPlayer& p) {
    if (!search_houses(p)) {
        return;
    }
    pop(p);
    refund(p);
    const Search s = p.search;
    const assets::BuildingType* b = by_id(s.building);
    if (b == nullptr) {
        return;
    }
    if (s.best > 0) {
        // Other houses may have upgraded while the road search was running.
        const auto* plan = current_plan(p);
        const auto* city = current_city(p);
        if (plan && city && settling_district(p, *plan) && !keeps_upgrades(*city, b->build_cost)) {
            return;
        }
        const std::uint32_t variants = std::max<std::uint32_t>(b->rand_count, 1);
        const std::uint32_t pick = rng().below(variants);
        const assets::BuildingType* v = m_buildings.by_record(b->record + pick * b->rand_add);
        // The Industrialist's way to a house off its roads first: without it, or on ground taken since the
        // search, no house.
        if (industrialist(p)) {
            const std::int32_t w = s.best_x1 - s.best_x0 + 1;
            const std::int32_t h = s.best_y1 - s.best_y0 + 1;
            // No road for a house the town cannot pay for.
            if (city == nullptr || !affordable(p, *city, *b) || !can_place(p, *b, s.best_x0, s.best_y0, w, h)) {
                return;
            }
            // The missing side of the road around its block, with what the way to the middle takes besides.
            const ServiceArea lot{s.best_x0, s.best_y0, s.best_x1, s.best_y1, 0};
            if (auto block = house_block(p, lot);
                block && block->takes(lot) && pays_block(p, *b, block->road(lot)) && !block->ring.empty()) {
                const std::size_t want = block->ring.size();
                if (build(p, std::move(block->ring), false) != want) {
                    return;
                }
            }
            std::vector<BuildItem> way;
            const assets::BuildingType* dirt = by_id(id::kRoadDirt);
            if (!join_path(p, s.best_x0, s.best_y0, w, h, way, false, true) ||
                (dirt != nullptr &&
                 player(p).money < std::int64_t{b->build_cost.money} +
                                       std::int64_t{dirt->build_cost.money} * static_cast<std::int64_t>(way.size()))) {
                return;
            }
            if (const std::size_t want = way.size(); want != 0 && build(p, std::move(way), false) != want) {
                return;
            }
        }
        if (build(p, {BuildItem{(v != nullptr ? v : b)->id, s.best_x0, s.best_y0, 0, 0}}, true) == 0) {
            return;
        }
        slot_built(p, kSlotHouses);
        slot_ok(p, kSlotHouses);
        slot_ok(p, kSlotMarket);
        // Open1602: a founded or pioneers' city that still builds houses is still growing; the time
        // after which the computer gives it up (balance.toml [computer_stages]) counts from its
        // last new house, not from the start of the stage.
        if (CityPlan* r = current_plan(p);
            r != nullptr && !classic() && (r->stage == stage::kFounded || r->stage == stage::kPioneers)) {
            r->stage_ms = now_ms();
        }
        // What the new house lacks opens the public building again.
        if (CityPlan* r = current_plan(p)) {
            const assets::ServiceBits sv = house_services(p.island, s.best_x0, s.best_y0);
            if ((sv & (hs::kKapelle | hs::kKirche)) == 0) {
                r->flags &= ~city_flag::kKapelle;
                if (settling_district(p, *r) && m_buildings.first_house(1)) {
                    slot_ok(p, kSlotKapelle);
                }
            }
            if ((sv & (hs::kSchule | hs::kHochschule)) == 0) {
                r->flags &= ~city_flag::kSchule;
            }
            if ((sv & hs::kWirtshaus) == 0) {
                r->flags &= ~city_flag::kWirt;
            }
            if ((sv & hs::kKlinik) == 0) {
                r->flags &= ~city_flag::kKlinik;
            }
            for (const ComputerSlot& k : slots()) {
                if (k.number > kOwnPublicSlot - kMaxOwnPublic && k.kind == ComputerSlot::Kind::Public &&
                    (sv & k.service) == 0) {
                    r->flags &= ~k.flag;
                }
            }
        }
        expand_frontier(p, s, *b, 0);
        return;
    }
    log_no_site(p, s.building);
    if (slot_fail(p, kSlotHouses) == 0) {
        push(p, kRoads, true);
    } else if (!leave_basin(p)) {
        expand_frontier(p, s, *b, 0);
    }
}

void Engine::task_public(AiPlayer& p, std::uint8_t task) {
    const std::optional<PublicTask> def = public_task(slots(), task);
    CityPlan* r = current_plan(p);
    if (!def || r == nullptr) {
        pop(p);
        refund(p);
        return;
    }
    p.search.service = def->service;
    if (!search_public(p)) {
        return;
    }
    pop(p);
    refund(p);
    r->flags |= def->flag;
    Search s = p.search;
    const bool chapel = def->slot == kSlotKapelle && settling_district(p, *r) && m_buildings.first_house(1);
    bool serves_pioneers = false;
    if (chapel) {
        const auto* b = by_id(def->id);
        if (!b) {
            return;
        }
        // Even a single isolated pioneer can occupy the city's only upgrade queue.
        std::optional<BuildItem> fallback;
        for (const auto& h : m_world.houses()) {  // ai-view: eigen: pioneers of this district
            if (h.island != p.island || h.city != p.city || h.resident_class != 0 || (h.services & def->service)) {
                continue;
            }
            if (s.best > 0 && reaches(s.best_x0, s.best_y0, s.rotation ? b->size_y : b->size_x,
                                      s.rotation ? b->size_x : b->size_y, b->radius, h.x, h.y, 2, 2)) {
                serves_pioneers = true;
                break;
            }
            if (!fallback && s.extra < def->min_houses) {
                fallback = chapel_site(p, *b, h.x, h.y);
            }
        }
        if (!serves_pioneers && fallback) {
            s.best_x0 = fallback->x;
            s.best_y0 = fallback->y;
            s.rotation = fallback->rotation;
            serves_pioneers = true;
        }
    }
    if (!serves_pioneers && (s.best < 1 || s.extra < def->min_houses)) {
        if (rivals() && !p.pirates && (def->slot == kSlotKlinik || chapel) && service_swap(p, *def)) {
            return;
        }
        if (s.best == 0 && slot_fail(p, def->slot) == 0 && def->roads_on_fail) {
            push(p, kRoads, true);
        } else if (s.best != 0 && !classic()) {
            // Open1602: a site with too few houses around counts as a failure for an improved
            // computer; the original searched again at once, several times a second.
            slot_fail(p, def->slot);
        }
        return;
    }
    if (build(p, {BuildItem{def->id, s.best_x0, s.best_y0, static_cast<std::uint8_t>(s.rotation), 0}}, false) != 0) {
        slot_built(p, def->slot);
        slot_ok(p, def->slot);
        slot_ok(p, kSlotMarket);
        join_service(p, s.best_x0, s.best_y0);
    } else if (!classic()) {
        log(p, "city %u/%u: building %u at %d,%d could not be built", p.island, p.city, def->id, s.best_x0, s.best_y0);
        slot_fail(p, def->slot);
    }
}

void Engine::join_service(AiPlayer& p, std::int32_t x, std::int32_t y) {
    if (!industrialist(p)) {
        return;
    }
    const auto at = building_at(m_world, m_buildings, p.island, TilePos{x, y});
    const auto& plots = current_plan(p)->plots;
    const auto plot =
        std::ranges::find_if(plots, [&](const ServicePlot& s) { return plot_area(s).overlaps(x, y, x, y); });
    if (!at) {
        return;
    }
    const auto w = static_cast<std::int32_t>(at->width);
    const auto h = static_cast<std::int32_t>(at->height);
    std::vector<BuildItem> way;
    if (join_path(p, at->origin.x, at->origin.y, w, h, way, false, true)) {
        build(p, std::move(way), false);
    } else {
        (void)join_roads(p, at->origin.x, at->origin.y, w, h);  // further than a short way
    }
    if (plot == plots.end()) {
        return;
    }
    const ServiceArea site{at->origin.x, at->origin.y, at->origin.x + w - 1, at->origin.y + h - 1, 0};
    roads_laid(p, pave_plot(p, *plot, &site));
}

bool Engine::road_resets(bool improved, std::size_t slot, std::uint16_t fail_level) noexcept {
    // Open1602: roads open no beach for a tower; a tower given up stays given up. Nor a site at a
    // vein whose search failed through and through, nor a doctor's after a house pulled down for
    // it could not take it (t70: the road reset the slot 5 s later and a second house went).
    if (!improved) {
        return true;
    }
    if (slot == kSlotWoodTower || slot == kSlotStoneTower || slot == kSlotPirateTower) {
        return false;
    }
    return !((slot == kSlotIronMine || slot == kSlotKlinik || slot == kSlotKapelle) && fail_level >= 2);
}

bool Engine::swap_pays(std::int32_t houses, std::uint64_t covered, std::uint32_t lost,
                       std::int32_t min_houses) noexcept {
    return houses >= min_houses && covered > lost;
}

bool Engine::swap_prefers(std::int32_t houses, std::uint32_t lost, std::int32_t best_houses,
                          std::uint32_t best_lost) noexcept {
    return houses > best_houses || (houses == best_houses && lost < best_lost);
}

bool Engine::service_swap(AiPlayer& p, const PublicTask& def) {
    // A chapel can replace only a pioneer and serves by radius alone.
    // Open1602 (Merlin, 2026-11-25): with no site for a doctor that serves enough houses, an improved
    // computer pulls down one of its houses and builds the doctor in its place, where it covers the
    // most houses without one: a doctor is the size of a house, and the people lost are soon made
    // up by the plague it stops. A house counts only where the doctor can walk to one of its sides
    // (p46: houses shut in by others stayed sick under a doctor in reach), and the houses it covers
    // must hold more people than the one it replaces. Of two sites that cover as many, the one that
    // costs fewer people. In p49b, 560 doctor searches found no site and 1,201 too few houses.
    const assets::BuildingType* b = by_id(def.id);
    const City* c = current_city(p);
    // Only what it can pay now: the house is not pulled down for a service it then cannot build.
    if (b == nullptr || c == nullptr || !affordable(p, *c, *b)) {
        return false;
    }
    const IslandMap& map = island_of(p.island).map;
    const bool chapel = def.slot == kSlotKapelle;
    const auto& houses = m_world.houses();  // ai-view: eigen: only this city's houses
    const std::vector<std::uint8_t>& circle = circle_table(b->radius);
    const auto radius = static_cast<std::int32_t>(b->radius);
    const auto gap = [](std::int32_t origin, std::int32_t size, std::int32_t house) {
        const std::int32_t w = size - 1;
        const std::int32_t first = origin + w / 2;
        const std::int32_t last = first + (w & 1);
        const std::int32_t house_last = house + 1;
        if (house_last < first) {
            return first - house_last;
        }
        if (house > last) {
            return house - last;
        }
        return 0;
    };
    const auto w = static_cast<std::int32_t>(b->size_x);
    const auto h = static_cast<std::int32_t>(b->size_y);
    // The tiles the doctor walks to from a site at (x0, y0): a flood over the land figures' tiles
    // from the site's sides, within its reach.
    const std::int32_t span = 2 * (radius + 2) + std::max(w, h);
    std::vector<std::uint8_t> reached(static_cast<std::size_t>(span) * static_cast<std::size_t>(span));
    std::vector<TilePos> open;
    std::int32_t bx = 0;
    std::int32_t by = 0;
    const auto index = [&](std::int32_t x, std::int32_t y) -> std::optional<std::size_t> {
        const std::int32_t i = x - bx;
        const std::int32_t j = y - by;
        if (i < 0 || j < 0 || i >= span || j >= span) {
            return std::nullopt;
        }
        return static_cast<std::size_t>(j) * static_cast<std::size_t>(span) + static_cast<std::size_t>(i);
    };
    const auto inside = [&](std::int32_t x, std::int32_t y, std::int32_t x0, std::int32_t y0) {
        return x >= x0 && x < x0 + w && y >= y0 && y < y0 + h;
    };
    const auto flood = [&](std::int32_t x0, std::int32_t y0) {
        bx = x0 - radius - 2;
        by = y0 - radius - 2;
        std::ranges::fill(reached, std::uint8_t{0});
        open.clear();
        const auto visit = [&](std::int32_t x, std::int32_t y) {
            const auto k = index(x, y);
            if (!k || reached[*k] != 0 || inside(x, y, x0, y0) ||
                walk_tile(map, m_buildings, x, y, WalkClass::Land) == nullptr) {
                return;
            }
            reached[*k] = 1;
            open.push_back(TilePos{x, y});
        };
        for (std::int32_t y = y0; y < y0 + h; ++y) {
            for (std::int32_t x = x0; x < x0 + w; ++x) {
                for (const TilePos d : kEntrySteps) {
                    visit(x + d.x, y + d.y);
                }
            }
        }
        while (!open.empty()) {
            const TilePos t = open.back();
            open.pop_back();
            for (const TilePos d : kEntrySteps) {
                visit(t.x + d.x, t.y + d.y);
            }
        }
    };
    const auto walked_to = [&](const House& o) {
        for (std::int32_t y = o.y; y < o.y + 2; ++y) {
            for (std::int32_t x = o.x; x < o.x + 2; ++x) {
                for (const TilePos d : kEntrySteps) {
                    const auto k = index(x + d.x, y + d.y);
                    if (k && reached[*k] != 0) {
                        return true;
                    }
                }
            }
        }
        return false;
    };
    struct Best {
        std::int32_t x = -1;
        std::int32_t y = -1;
        std::int32_t houses = 0;
        std::uint32_t lost = 0;
    } best;
    for (const House& cand : houses) {
        if (cand.island != p.island || cand.city != p.city || (chapel && cand.resident_class != 0)) {
            continue;
        }
        const MapCell& cell = map.top(cand.x, cand.y);
        const assets::BuildingType* type = cell.empty() ? nullptr : m_buildings.by_sprite(cell.sprite);
        if (kept_by_disaster(m_world, m_buildings, p.player, p.island, TilePos{cand.x, cand.y})) {
            continue;
        }
        // In the house's place exactly: of the house's size.
        if (type == nullptr || type->size_x != b->size_x || type->size_y != b->size_y) {
            continue;
        }
        const std::int32_t x0 = cand.x;
        const std::int32_t y0 = cand.y;
        std::int32_t count = 0;
        std::uint64_t covered = 0;
        bool flooded = false;
        for (const House& o : houses) {
            if (&o == &cand || (chapel ? (o.island != p.island || o.city != p.city || o.resident_class != 0 ||
                                          (o.services & def.service))
                                       : !lacks_doctor(o, *c))) {
                continue;
            }
            const std::int32_t dx = gap(x0, w, o.x);
            const std::int32_t dy = gap(y0, h, o.y);
            if (dy > radius || dx > circle[static_cast<std::size_t>(dy)]) {
                continue;
            }
            if (!chapel && !flooded) {
                flood(x0, y0);
                flooded = true;
            }
            if (chapel || walked_to(o)) {
                ++count;
                covered += o.inhabitants64;
            }
        }
        const std::uint32_t lost = cand.inhabitants64;
        if (!swap_pays(count, covered, lost, def.min_houses)) {
            continue;
        }
        // Only where the doctor fits once the house is gone, tested as the build will test it
        // (t70: a soldier stood on the footprint, and the house went for no doctor).
        if ((best.x < 0 || swap_prefers(count, lost, best.houses, best.lost)) && can_replace(p, *b, x0, y0, w, h)) {
            best = Best{x0, y0, count, lost};
        }
    }
    if (best.x < 0) {
        return false;
    }
    log(p, "city %u/%u: pulls down the house at %d,%d for a %s that reaches %d houses", p.island, p.city, best.x,
        best.y, chapel ? "chapel" : "doctor", best.houses);
    // Pulling down and building are one step (the demolition clears the tiles at once): nothing
    // else spends the gold in between.
    if (demolish_tile(p, best.x, best.y) == 0) {
        return false;
    }
    if (!can_place(p, *b, best.x, best.y, w, h) || build(p, {BuildItem{def.id, best.x, best.y, 0, 0}}, false) == 0) {
        // An error, not a choice: no second house goes until the slot's searches start anew.
        log(p, "error: city %u/%u: no service at %d,%d after its house was pulled down", p.island, p.city, best.x,
            best.y);
        if (CityPlan* r = current_plan(p)) {
            r->slots[def.slot].attempts = chapel ? 3 : 2;
            r->slots[def.slot].fail_level = 2;
        }
        return true;
    }
    slot_built(p, def.slot);
    slot_ok(p, def.slot);
    return true;
}

void Engine::task_market(AiPlayer& p) {
    if (!search_market(p)) {
        return;
    }
    pop(p);
    refund(p);
    CityPlan* r = current_plan(p);
    if (r == nullptr) {
        return;
    }
    r->flags |= city_flag::kMarket;
    const Search s = p.search;
    if (s.best > 0) {
        if (build(p, {BuildItem{id::kMarket, s.best_x0, s.best_y0, static_cast<std::uint8_t>(s.rotation), 0}}, false) !=
            0) {
            slot_built(p, kSlotMarket);
            slot_ok(p, kSlotMarket);
        } else if (!classic()) {
            slot_fail(p, kSlotMarket);  // Open1602: a failed build counts, as for the farms
        }
        return;
    }
    const bool first = r->slots[kSlotMarket].count == 0;
    if (slot_fail(p, kSlotMarket) == 0 && first) {
        push(p, kRoads, true);
    }
}

void Engine::task_claim_land(AiPlayer& p) {
    if (!search_claim(p)) {
        return;
    }
    pop(p);
    refund(p);
    const Search s = p.search;
    const bool farm = std::ranges::find(kFieldSlots, s.slot) != kFieldSlots.end();
    if (s.best > 0 && build(p, {BuildItem{id::kMarket, s.best_x0, s.best_y0, static_cast<std::uint8_t>(s.rotation), 0}},
                            false) != 0) {
        slot_built(p, kSlotMarket);
        log(p, "claim market at %d,%d towards %d,%d", s.best_x0, s.best_y0, s.target_x, s.target_y);
        // A farm's slot searches its sites anew in the land the market brought in.
        if (farm) {
            if (CityPlan* r = current_plan(p)) {
                r->slots[s.slot].attempts = 0;
                r->slots[s.slot].fail_level = 0;
            }
        }
        return;
    }
    // No site on the way: the deposit is given up until land changes (land_freed) or the hourly
    // new start, rather than searched again at once.
    log(p, "no market site towards %d,%d", s.target_x, s.target_y);
    // Open land no market gets nearer to, as past a ledge too narrow for one: a farm's town crosses
    // the mountains as if they closed it in, to land its fields bear on (claim_fields).
    std::uint8_t field = 0;
    if (const auto d = need_def(slots(), s.slot, m_world.balance().computer_producers); farm && d) {
        const assets::BuildingType* b = d->fixed != 0 ? by_id(d->fixed) : producer(d->ware, d->raw);
        field = b != nullptr ? b->raw_ware : d->field;
    }
    const bool crossed = farm && s.best <= 0 && cross_range(p, field);
    if (CityPlan* r = current_plan(p)) {
        r->slots[s.slot].attempts = crossed ? 0 : 2;
        r->slots[s.slot].fail_level = crossed ? 0 : 2;
    }
}

void Engine::task_kontor_more(AiPlayer& p) {
    pop(p);
    refund(p);
    CityPlan* r = current_plan(p);
    if (r == nullptr) {
        return;
    }
    const std::optional<KontorSite> site = further_kontor_site(p);
    if (site) {
        // A build the goods or gold refused is tried again at the next plan.
        if (build(p, {BuildItem{id::kKontor1, site->x, site->y, site->rotation, 0}}, false) != 0) {
            log(p, "further Kontor at %d,%d", site->x, site->y);
        }
        return;
    }
    // As task_claim_land: given up until land changes (land_freed) or the hourly new start.
    log(p, "no site for a further Kontor");
    r->flags |= city_flag::kNoKontorSite;
}

void Engine::task_storehouse(AiPlayer& p) {
    const assets::BuildingType* b = by_id(p.search.building);
    const City* c = current_city(p);
    if (b == nullptr || c == nullptr) {
        pop(p);
        refund(p);
        return;
    }
    std::optional<BuildItem> item;
    if (b->upgrade_from != assets::BuildingType::kNoRecord) {
        const std::vector<Tile> standing = storehouses(*c);
        const auto old = std::ranges::find_if(standing, [&](const Tile& t) { return b->upgrades(*t.type); });
        if (old != standing.end()) {
            item = BuildItem{b->id, old->ox, old->oy, 0, 0};
        }
    } else {
        if (!search_workshop(p, true)) {
            return;
        }
        const Search& s = p.search;
        if (s.best > 0) {
            const bool turned = s.best_x1 - s.best_x0 + 1 != static_cast<std::int32_t>(b->size_x);
            item = BuildItem{b->id, s.best_x0, s.best_y0, static_cast<std::uint8_t>(turned ? 1 : 0), 0};
        }
    }
    pop(p);
    refund(p);
    if (item && build(p, {*item}, false) != 0) {
        log(p, "storehouse %u at %d,%d", b->id, item->x, item->y);
        if (b->upgrade_from == assets::BuildingType::kNoRecord) {
            slot_built(p, kSlotStorehouse);
        }
        slot_ok(p, kSlotStorehouse);
        return;
    }
    log_no_site(p, b->id);
    if (slot_fail(p, kSlotStorehouse) == 0 && b->upgrade_from == assets::BuildingType::kNoRecord) {
        push(p, kRoads, true);
    }
}

namespace {

/// The placements task_mine tries for a mine around the slope tile, in its order.
struct MineOffset {
    std::int32_t dx;
    std::int32_t dy;
    std::uint8_t rotation;
};
constexpr std::array kMineOffsets{MineOffset{0, 0, 0}, MineOffset{-1, 0, 1}, MineOffset{0, -1, 0},
                                  MineOffset{0, 0, 1}, MineOffset{0, -1, 1}, MineOffset{-1, 0, 0}};

}  // namespace

bool Engine::mine_reached(const AiPlayer& p, const assets::BuildingType& mine, std::int32_t x, std::int32_t y,
                          std::span<const BuildItem> road) const {
    if (mine.prod_kind == prod::kQuarry) {
        // The stonemason fetches the stone from the quarry's tiles himself (as a farmer his crop);
        // no cart ever comes for it.
        return true;
    }
    return std::ranges::any_of(
        kMineOffsets, [&](const MineOffset& o) { return mine_reached(p, mine, x + o.dx, y + o.dy, o.rotation, road); });
}

bool Engine::mine_reached(const AiPlayer& p, const assets::BuildingType& mine, std::int32_t x0, std::int32_t y0,
                          std::uint8_t rotation, std::span<const BuildItem> road) const {
    if (mine.prod_kind == prod::kQuarry) {
        return true;
    }
    std::uint32_t w = 1;
    std::uint32_t h = 1;
    rotated_size(mine, rotation, w, h);
    return cart_reaches(p, x0, y0, x0 + static_cast<std::int32_t>(w) - 1, y0 + static_cast<std::int32_t>(h) - 1, road);
}

std::vector<Catchment> Engine::mason_circles(const AiPlayer& p) const {
    return own_circles(p, [](const assets::BuildingType& b) { return b.raw_ware == ware::kStone; });
}

bool in_circle(const Catchment& a, std::int32_t x, std::int32_t y) {
    std::int32_t dx = x - a.centre.x;
    std::int32_t dy = y - a.centre.y;
    dx = dx > 0 ? dx - a.parity_x : -dx;
    dy = dy > 0 ? dy - a.parity_y : -dy;
    return dy <= a.radius && dx <= a.radius &&
           (a.radius <= 1 || dx <= circle_table(static_cast<std::uint8_t>(a.radius))[static_cast<std::size_t>(dy)]);
}

bool Engine::masons_reach(std::span<const Catchment> circles, const assets::BuildingType& quarry, std::int32_t x0,
                          std::int32_t y0, std::uint8_t rotation) const {
    std::uint32_t w = 1;
    std::uint32_t h = 1;
    rotated_size(quarry, rotation, w, h);
    for (std::int32_t y = y0; y < y0 + static_cast<std::int32_t>(h); ++y) {
        for (std::int32_t x = x0; x < x0 + static_cast<std::int32_t>(w); ++x) {
            if (std::ranges::any_of(circles, [&](const Catchment& a) { return in_circle(a, x, y); })) {
                return true;
            }
        }
    }
    return false;
}

bool Engine::masons_reach(std::span<const Catchment> circles, const assets::BuildingType& quarry, std::int32_t x,
                          std::int32_t y) const {
    return circles.empty() || std::ranges::any_of(kMineOffsets, [&](const MineOffset& o) {
               return masons_reach(circles, quarry, x + o.dx, y + o.dy, o.rotation);
           });
}

std::vector<Catchment> Engine::quarry_circles(const AiPlayer& p, std::uint8_t w) const {
    if (classic() || w != ware::kStone) {
        return {};
    }
    return mason_circles(p);
}

void Engine::task_mine(AiPlayer& p) {
    const assets::BuildingType* b = by_id(p.search.building);
    if (b == nullptr) {
        pop(p);
        refund(p);
        return;
    }
    // Let the next plan reconsider an in-flight ore or gold search from an older save.
    if (rivals() && (b->ware == ware::kOre || b->ware == ware::kGold)) {
        pop(p);
        refund(p);
        return;
    }
    if (!search_mine(p, b->ware)) {
        return;
    }
    pop(p);
    refund(p);
    const Search s = p.search;
    log(p, "mine search ware %u: best %d at %d,%d segments %zu", b->ware, s.best, s.best_x1, s.best_y1,
        p.segments.size());
    std::vector<BuildItem> path;
    // Open1602 (F3r): a quarry only where a stonemason's circle holds it, as the searches chose;
    // without such a slope one where a new mason can go (the old rule, the mason follows it).
    const std::vector<Catchment> circles = quarry_circles(p, b->ware);
    bool outside = false;
    if (s.best < 1) {
        if (classic()) {
            slot_fail(p, s.slot);
            return;
        }
        if (!mine_path(p, b->ware, path, circles)) {
            if (circles.empty() || !mine_path(p, b->ware, path)) {
                slot_fail(p, s.slot);
                return;
            }
            outside = true;
            log(p, "quarry at %d,%d: no stone slope within a stonemason's reach", p.search.best_x1, p.search.best_y1);
        }
    }
    // The mine on the slope (1 x 2, facing the rock).
    const assets::BuildingType* mine = by_id(p.search.building);
    if (mine == nullptr) {
        return;
    }
    const std::int32_t hx = p.search.best_x1;
    const std::int32_t hy = p.search.best_y1;
    // The step of a straight road from the road to the slope.
    const auto& d = kStep[static_cast<std::uint32_t>(s.rotation) & 3U];
    std::vector<BuildItem> road;
    if (rivals()) {
        // Open1602 (F13): only the carts of a Kontor or market fetch a mine's goods, so a mine
        // where none reaches it fills and idles until it is torn down as exhausted. A slope out
        // of their reach waits for a market towards it, as a deposit on free land does.
        road = path;
        if (road.empty()) {
            for (std::int32_t k = 1; k <= s.extra; ++k) {
                road.push_back(BuildItem{id::kRoadDirt, s.best_x0 + d[0] * k, s.best_y0 + d[1] * k, 0, 0});
            }
        }
        if (!mine_reached(p, *mine, hx, hy, road)) {
            log(p, "mine site at %d,%d out of the carts' reach", hx, hy);
            if (!claim_land(p, s.slot, hx, hy)) {
                slot_fail(p, s.slot);
            }
            return;
        }
    }
    if (!path.empty()) {
        log(p, "mine road of %zu tiles to %d,%d", path.size(), p.search.best_x1, p.search.best_y1);
        build(p, std::move(path), false);
    } else if (s.extra > 0) {
        // The road from the road to the slope first.
        road_line(p, s.best_x0 + d[0], s.best_y0 + d[1], s.extra, static_cast<std::uint8_t>(s.rotation), true);
    }
    std::size_t placed = 0;
    // Open1602 (F15): the placements the carts reach first. The test above takes any of them, and
    // the first that can be built may lie a tile out of their reach. Where none of those can be
    // built, the others as before: the city's markets and roads often reach them soon after.
    for (const bool reached : {true, false}) {
        if (placed != 0 || (reached && !rivals())) {
            continue;
        }
        for (const auto& o : kMineOffsets) {
            if (rivals() && mine_reached(p, *mine, hx + o.dx, hy + o.dy, o.rotation, road) != reached) {
                continue;
            }
            BuildOrder order;
            order.player = p.player;
            order.island = p.island;
            order.orient_to_road = false;
            order.items.push_back(BuildItem{mine->id, hx + o.dx, hy + o.dy, o.rotation, 0});
            if (!outside && !circles.empty() && !masons_reach(circles, *mine, hx + o.dx, hy + o.dy, o.rotation)) {
                continue;
            }
            const BuildPlan plan = plan_build(m_world, m_buildings, order);
            if (plan.items.front().ok()) {
                placed = build(p, order.items, false);
                if (placed != 0 && rivals() && !reached) {
                    log(p, "mine at %d,%d: placed at %d,%d, no cart reaches it yet", hx, hy, hx + o.dx, hy + o.dy);
                }
                break;
            }
        }
    }
    log(p, "mine at %d,%d: %s", hx, hy, placed != 0 ? "built" : "failed");
    if (placed != 0) {
        slot_built(p, s.slot);
        slot_ok(p, s.slot);
        slot_ok(p, kSlotMarket);
        p.skip_layout = false;
        // Open1602: the stonemason is next in the order and searches the segments. Those of the
        // last layout lack the quarry's new road, so it saw the town's streets alone, found no
        // site there and came much later.
        if (!classic() && b->ware == ware::kStone) {
            build_segments(p);
        }
    } else {
        slot_fail(p, s.slot);
    }
}

void Engine::task_fisher(AiPlayer& p) {
    if (!search_fisher(p)) {
        return;
    }
    pop(p);
    refund(p);
    const assets::BuildingType* b = by_id(p.search.building);
    if (b == nullptr) {
        return;
    }
    // Open1602: no road's end leads to fish (a town's first roads run inland): a road from the
    // city's roads or Kontor to the nearest beach with fish, for the city's first fishing hut. Later
    // ones wait for the roads, so that the city spends on better food than weak huts.
    const CityPlan* r = current_plan(p);
    const bool first = r != nullptr && r->slots[kSlotFisher].count == 0;
    std::vector<BuildItem> path;
    if (p.search.best <= 0 && (classic() || p.pirates || !first || !fisher_path(p, *b, path))) {
        slot_fail(p, kSlotFisher);
        return;
    }
    if (!path.empty()) {
        log(p, "fisher road of %zu tiles to %d,%d", path.size(), p.search.best_x0, p.search.best_y0);
        build(p, std::move(path), false);
    }
    const Search s = p.search;
    if (build(p, {BuildItem{b->id, s.best_x0, s.best_y0, 0, 0}}, true) == 0) {
        slot_fail(p, kSlotFisher);
        return;
    }
    if (s.extra >= 0 && static_cast<std::size_t>(s.extra) < p.segments.size()) {
        const Segment g = p.segments[static_cast<std::size_t>(s.extra)];
        const std::uint8_t out = static_cast<std::uint8_t>((g.dir + 2U) & 3U);
        std::int32_t x = g.x0;
        std::int32_t y = g.y0;
        if (s.phase != 0) {
            x += kStep[out][0];
            y += kStep[out][1];
        }
        road_three(p, x, y, g.dir, 7, 7, 7, g.length > 4);
    }
    slot_built(p, kSlotFisher);
    slot_ok(p, kSlotFisher);
    slot_ok(p, kSlotMarket);
}

void Engine::join_yard(AiPlayer& p, std::int32_t x, std::int32_t y) {
    if (classic()) {
        return;
    }
    const auto yard = building_at(m_world, m_buildings, p.island, TilePos{x, y});
    if (yard && yard->city == p.city) {
        (void)join_roads(p, yard->origin.x, yard->origin.y, static_cast<std::int32_t>(yard->width),
                         static_cast<std::int32_t>(yard->height));
    }
}

void Engine::mine_roads(AiPlayer& p, const City& c) {
    // The carts fetch a mine's goods over open ground too, only slower; a road to it is what a
    // player lays, and the mine's last piece of road could be refused when it was built. A fisher's
    // hut likewise: its stub road comes after the hut and fails on gold, and carts do not pass the
    // woods it often stands in (feedback 19); where the coast leaves no other way, the road runs
    // along the beach as pier, as a player lays it (feedback 19, K11). Not a quarry: the stonemason fetches its stone,
    // no cart comes for it.
    if (!rivals()) {
        return;
    }
    for (const Production& pr : productions_on(c.island)) {  // ai-view: eigen: the own city's mines and fishers
        const auto at = building_at(m_world, m_buildings, pr.island, TilePos{pr.x, pr.y});
        if (!at || at->city != c.index || at->type == nullptr ||
            (at->type->prod_kind != prod::kMine && at->type->prod_kind != prod::kFisher)) {
            continue;
        }
        std::vector<BuildItem> road;
        const auto w = static_cast<std::int32_t>(at->width);
        const auto h = static_cast<std::int32_t>(at->height);
        const bool fisher = at->type->prod_kind == prod::kFisher;
        if (!join_path(p, at->origin.x, at->origin.y, w, h, road, fisher) || road.empty()) {
            continue;
        }
        // From the budget, as any build: the road's gold now, nothing a minute.
        Commitment plan;
        std::ptrdiff_t piers = 0;
        for (const BuildItem& t : road) {
            if (const assets::BuildingType* b = by_id(t.building)) {
                plan.cost += b->build_cost.money;
            }
            piers += t.building == id::kPier ? 1 : 0;
        }
        if (!can_commit(p, plan, Spend::Building)) {
            return;
        }
        const std::size_t want = road.size();
        // For the log only: how much of the road runs through the town zone.
        std::ptrdiff_t in_town = 0;
        if (logging()) {
            const TownZone& zone = land_use(p).zone;
            in_town =
                std::ranges::count_if(road, [&](const BuildItem& t) { return zone.valid && in_zone(zone, t.x, t.y); });
        }
        const std::int64_t before = player(p).money;
        const std::size_t placed = build(p, std::move(road), false);
        log(p, "%s at %d,%d without road: %zu of %zu road tiles placed, %td in the town zone, %td pier, gold %lld",
            fisher ? "fisher" : "mine", at->origin.x, at->origin.y, placed, want, in_town, piers,
            static_cast<long long>(before - player(p).money));
        return;
    }
}

void Engine::task_shipyard(AiPlayer& p) {
    if (!search_shipyard(p)) {
        return;
    }
    pop(p);
    refund(p);
    const Search s = p.search;
    const assets::BuildingType* b = by_id(s.building);
    CityPlan* r = current_plan(p);
    if (p.player < m_yard_unreached.size()) {
        if (const std::uint32_t refused = std::exchange(m_yard_unreached[p.player], 0); refused != 0 && r != nullptr) {
            log(p, "city %u/%u: %u yard sites refused, no store in the carriers' reach%s", r->island, r->city, refused,
                s.best <= 0 ? ", no site left" : "");
        }
    }
    if (b == nullptr || r == nullptr) {
        return;
    }
    // Open1602: an improved computer's big yard replaces its small one, built on a site of its own
    // that the search has found. Where demolishing gives something back, the small one goes first
    // (need_shipyard counted that refund); else only once the big one stands.
    bool replaced = false;
    const auto replace_small = [&] {
        if (classic() || b->id != id::kShipyardBig || !p.yard_valid || p.yard_island != p.island || s.best <= 0 ||
            (p.yard_x == s.best_x0 && p.yard_y == s.best_y0)) {
            return;
        }
        const auto old = building_at(m_world, m_buildings, p.island, TilePos{p.yard_x, p.yard_y});
        if (old && old->city == p.city && old->type != nullptr && old->type->id == id::kShipyardSmall &&
            !kept_by_disaster(m_world, m_buildings, p.player, p.island, old->origin)) {
            log(p, "city %u/%u: big yard at %d,%d replaces the small one at %d,%d", r->island, r->city, s.best_x0,
                s.best_y0, int{p.yard_x}, int{p.yard_y});
            demolish_tile(p, p.yard_x, p.yard_y);
            replaced = true;
        }
    };
    // The small one stays while the big one cannot stand there (the site was found some steps ago).
    if (m_sim.rules().refund_share() != 0 &&
        can_place(p, *b, s.best_x0, s.best_y0, static_cast<std::int32_t>(b->size_x),
                  static_cast<std::int32_t>(b->size_y))) {
        replace_small();
    }
    if (s.best <= 0 || build(p, {BuildItem{b->id, s.best_x0, s.best_y0, 0, 0}}, false) == 0) {
        if (replaced) {
            p.yard_valid = false;
            r->slots[kSlotShipyard].count = 0;  // the small one is gone: a yard is searched anew
        }
        log(p, "city %u/%u: %s for building %u (try %u)", r->island, r->city,
            s.best <= 0 ? "no shipyard site" : "shipyard not built", unsigned{b->id},
            unsigned{r->slots[kSlotShipyard].attempts} + 1);
        slot_fail(p, kSlotShipyard);
        return;
    }
    if (s.stub_x >= 0 && s.extra > 0) {
        road_line(p, s.stub_x, s.stub_y, s.extra, static_cast<std::uint8_t>(s.rotation), true);
    }
    // Open1602: the stub can fall short (a road at its start, a deer or a soldier on its way);
    // without a road the yard's pack donkey never fetches wood and cloth.
    join_yard(p, s.best_x0, s.best_y0);
    if (!replaced) {
        replace_small();
    }
    r->slots[kSlotShipyard].count = b->id == id::kShipyardBig ? 2 : 1;
    p.present[kSlotShipyard] = true;
    p.yard_valid = true;
    p.yard_island = p.island;
    p.yard_x = static_cast<std::uint16_t>(s.best_x0);
    p.yard_y = static_cast<std::uint16_t>(s.best_y0);
    slot_ok(p, kSlotShipyard);
    slot_ok(p, kSlotMarket);
}

void Engine::task_shipyard_upgrade(AiPlayer& p) {
    // The big yard where the small one stands (it is demolished first).
    pop(p);
    refund(p);
    CityPlan* r = current_plan(p);
    const assets::BuildingType* big = by_id(id::kShipyardBig);
    if (r == nullptr || big == nullptr || !p.yard_valid || p.yard_island != p.island) {
        return;
    }
    const std::int32_t x = p.yard_x;
    const std::int32_t y = p.yard_y;
    if (kept_by_disaster(m_world, m_buildings, p.player, p.island, TilePos{x, y})) {
        return;  // asked for again later
    }
    demolish_tile(p, x, y);
    p.yard_valid = false;
    for (const auto& o : std::array<std::array<std::int32_t, 2>, 4>{{{0, 0}, {-1, 0}, {0, -1}, {-1, -1}}}) {
        if (build(p, {BuildItem{big->id, x + o[0], y + o[1], 0, 0}}, false) != 0) {
            join_yard(p, x + o[0], y + o[1]);
            r->slots[kSlotShipyard].count = 2;
            p.yard_valid = true;
            p.yard_island = p.island;
            p.yard_x = static_cast<std::uint16_t>(x + o[0]);
            p.yard_y = static_cast<std::uint16_t>(y + o[1]);
            slot_ok(p, kSlotShipyard);
            return;
        }
    }
    r->slots[kSlotShipyard].count = 0;
    slot_fail(p, kSlotShipyard);
}

void Engine::task_military(AiPlayer& p) {
    if (!search_military(p)) {
        return;
    }
    pop(p);
    refund(p);
    const Search s = p.search;
    const assets::BuildingType* b = by_id(s.building);
    if (b == nullptr) {
        return;
    }
    if (s.best > 0 &&
        build(p, {BuildItem{b->id, s.best_x0, s.best_y0, static_cast<std::uint8_t>(s.rotation), 0}}, true) != 0) {
        // A square around it, then the survey registers the castle.
        const assets::BuildingType* square = by_id(id::kSquare);
        if (square != nullptr) {
            std::vector<BuildItem> items;
            for (std::int32_t y = s.best_y0 - 1; y <= s.best_y1 + 1; ++y) {
                for (std::int32_t x = s.best_x0 - 1; x <= s.best_x1 + 1; ++x) {
                    if (x >= s.best_x0 && x <= s.best_x1 && y >= s.best_y0 && y <= s.best_y1) {
                        continue;
                    }
                    const Tile t = tile(p.island, x, y);
                    if (t.valid() && t.city == p.city &&
                        (t.kind == kind::kRuin || t.ware == ware::kGrass || t.ware == ware::kTree)) {
                        items.push_back(BuildItem{square->id, x, y, 0, 0});
                    }
                }
            }
            build(p, std::move(items), false);
        }
        if (!classic()) {
            slot_built(p, kSlotCastle);  // the original never counts it (S-098)
        }
        slot_ok(p, kSlotCastle);
        push(p, kSurvey, true);
        return;
    }
    if (s.best == 0 && slot_fail(p, kSlotCastle) == 0) {
        push(p, kRoads, true);
    }
}

void Engine::task_denkmal(AiPlayer& p) {
    if (!search_denkmal(p)) {
        return;
    }
    pop(p);
    refund(p);  // the original keeps the reservation (S-096)
    const Search s = p.search;
    if (s.best > 0 && build(p, {BuildItem{id::kDenkmal, s.best_x0, s.best_y0, 0, 0}}, true) != 0) {
        slot_built(p, kSlotDenkmal);
    }
}

void Engine::task_pirate_houses(AiPlayer& p) {
    if (!search_pirate_houses(p)) {
        return;
    }
    pop(p);
    refund(p);
    const Search s = p.search;
    if (s.best > 0 && build(p, {BuildItem{s.building, s.best_x0, s.best_y0, 0, 0}}, true) != 0) {
        slot_built(p, kSlotPirateHouses);
        slot_ok(p, kSlotPirateHouses);
    }
}

void Engine::task_kontor_upgrade(AiPlayer& p) {
    // The next Kontor in place of the old one.
    pop(p);
    refund(p);
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr || !c->warehouse_x || !c->warehouse_y) {
        return;
    }
    const std::uint32_t level = kontor_level(*c);
    if (level == 0 || level >= 4) {
        return;
    }
    if (build(p, {BuildItem{id::kontor(level + 1), *c->warehouse_x, *c->warehouse_y, 0, 0}}, true) != 0) {
        r->slots[kSlotKontor].count = static_cast<std::uint16_t>(level + 1);
        slot_ok(p, kSlotKontor);
    } else {
        slot_fail(p, kSlotKontor);
    }
}

void Engine::task_paving(AiPlayer& p) {
    // Dirt roads and wooden bridges around the Kontor become stone, ring by ring.
    pop(p);
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr || !c->warehouse_x || !c->warehouse_y) {
        return;
    }
    const IslandMap& map = island_of(p.island).map;
    const std::int32_t ring = r->paving_ring;
    const std::int32_t size = kontor_size(*c);
    const std::int32_t x0 = *c->warehouse_x - 1 - ring;
    const std::int32_t y0 = *c->warehouse_y - 1 - ring;
    const std::int32_t x1 = *c->warehouse_x + size + ring;
    const std::int32_t y1 = *c->warehouse_y + size + ring;
    std::vector<BuildItem> items;
    std::array<std::int32_t, 4> per_side{};
    for (std::int32_t y = y0; y <= y1; ++y) {
        for (std::int32_t x = x0; x <= x1; ++x) {
            const std::size_t side = y == y0 ? 0 : y == y1 ? 1 : x == x0 ? 2 : x == x1 ? 3 : 4;
            if (side == 4 || per_side[side] >= 7) {
                continue;
            }
            const Tile t = tile(p.island, x, y);
            if (!t.valid() || t.city != p.city || t.type->build_cost.bricks != 0) {
                continue;
            }
            if (t.kind == kind::kRoad) {
                items.push_back(BuildItem{id::kRoadStone, x, y, 0, 0});
                ++per_side[side];
            } else if (t.kind == kind::kBridge) {
                items.push_back(
                    BuildItem{id::kBridgeStone, x, y,
                              map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).rotation, 0});
                ++per_side[side];
            }
        }
    }
    if (items.empty()) {
        r->paving_ring = static_cast<std::uint16_t>(r->paving_ring + 1);
        if (r->paving_ring > map.width() / 2) {
            r->paving_ring = 0;
        }
        return;
    }
    build(p, std::move(items), false);
}

void Engine::task_towers(AiPlayer& p) {
    // Towers on the coast around the Kontor, apart from each other, near fish.
    pop(p);
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    const assets::BuildingType* b = by_id(p.search.building);
    if (c == nullptr || r == nullptr || b == nullptr || !c->warehouse_x || !c->warehouse_y) {
        refund(p);
        return;
    }
    const IslandMap& map = island_of(p.island).map;
    const std::int32_t ring = r->tower_ring;
    const std::int32_t size = kontor_size(*c);
    const std::int32_t x0 = *c->warehouse_x - 1 - ring;
    const std::int32_t y0 = *c->warehouse_y - 1 - ring;
    const std::int32_t x1 = *c->warehouse_x + size + ring;
    const std::int32_t y1 = *c->warehouse_y + size + ring;
    const bool many = r->slots[kSlotWoodTower].count > 1 || r->slots[kSlotStoneTower].count > 1 ||
                      r->slots[kSlotPirateTower].count > 1;
    const std::int32_t start = many ? 8 : 3;
    for (std::int32_t y = y0; y <= y1; ++y) {
        for (std::int32_t x = x0; x <= x1; ++x) {
            if (x != x0 && x != x1 && y != y0 && y != y1) {
                continue;
            }
            const Tile t = tile(p.island, x, y);
            if (!t.valid() || t.city != p.city) {
                continue;
            }
            if (!(t.kind == kind::kBeach || t.kind == kind::kWall || t.kind == kind::kWallBeach ||
                  t.kind == kind::kBeachOuter || t.kind == kind::kBeachInner || t.kind == kind::kBeachVariant ||
                  t.kind == kind::kBeachRuin)) {
                continue;
            }
            std::int32_t fish = 0;
            std::int32_t nearest = start;
            bool access = false;
            rings(p, RingFilter::OwnOrSea, x, y, x, y, 12,
                  [&](const Tile& o, std::int32_t, std::int32_t, std::int32_t d) {
                      if (o.ware == ware::kFish && d < 8) {
                          ++fish;
                      }
                      if (o.kind == kind::kTower || o.kind == kind::kTowerBeach) {
                          nearest = std::min(nearest, d);
                      }
                      if (d == 0 && (o.kind == kind::kRoad || o.kind == kind::kWall || o.kind == kind::kForest ||
                                     o.kind == kind::kGround || o.kind == kind::kRuin || o.kind == kind::kBuilding ||
                                     o.kind == kind::kRiver || o.kind == kind::kBridge)) {
                          access = true;
                      }
                  });
            if (nearest < start || fish <= 8 || !access) {
                continue;
            }
            if (p.pirates) {
                // The pirates get the cannons for their towers from nowhere.
                const std::uint32_t towers = r->slots[kSlotPirateTower].count + 1U;
                if (c->stock(m_buildings.materials().cannons) < towers * kTon) {
                    add_goods(*c, m_buildings.materials().cannons, kTon * towers);
                    return;
                }
            }
            refund(p);  // the original never gives the reservation back (S-096)
            if (build(p, {BuildItem{b->id, x, y, 0, 0}}, false) != 0) {
                ++r->slots[p.search.slot].count;
                p.present[p.search.slot] = true;
            } else if (!classic()) {
                slot_fail(p, p.search.slot);  // Open1602: a failed build counts, as for the farms
            }
            return;
        }
    }
    refund(p);
    r->tower_ring = static_cast<std::uint16_t>(r->tower_ring + 1);
    // Open1602: an improved computer gives a tower up after kTowerRings rings without a site; the
    // original searches ring after ring, round the island and again, every step.
    const std::uint32_t last = classic() ? map.width() : std::min<std::uint32_t>(map.width(), kTowerRings);
    if (r->tower_ring > last) {
        r->tower_ring = 0;
        if (!classic()) {
            log(p, "city %u/%u: no site for a tower", r->island, r->city);
            // Every ring was searched: another look finds nothing either, until land changes.
            SlotState& s = r->slots[p.search.slot];
            s.attempts = 2;
            s.fail_level = 2;
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Roads (task 6) and the layout of the runs (task 7)

void Engine::task_roads(AiPlayer& p) {
    pop(p);
    City* c = current_city(p);
    if (c == nullptr || !c->warehouse_x || !c->warehouse_y) {
        return;
    }
    if (p.segments.empty()) {
        const std::int32_t kx = *c->warehouse_x;
        const std::int32_t ky = *c->warehouse_y;
        const std::uint8_t rot =
            island_of(p.island).map.top(static_cast<std::uint32_t>(kx), static_cast<std::uint32_t>(ky)).rotation;
        // In front of the Kontor, on its land side.
        static constexpr std::array<std::array<std::int32_t, 2>, 4> kFront{{{-1, 1}, {1, -1}, {2, 1}, {1, 2}}};
        const std::int32_t sx = kx + kFront[rot & 3U][0];
        const std::int32_t sy = ky + kFront[rot & 3U][1];
        if (p.pirates) {
            road_three(p, sx, sy, rot, 5, 5, 6, true);
        } else {
            road_three(p, sx, sy, rot, 7, 7, 7, true);
            plaza_ring(p);
        }
        return;
    }
    // Open1602: roads of the town style's length, so that towns have blocks of different sizes.
    // The Industrialist's lie seven tiles apart: blocks of 3 x 3 houses with a road on every side.
    const std::int32_t block = classic() || plans_districts(p) ? 7 : town_style_of(p).block;
    // Its roads stop before the plots of its public buildings, from the first plot on.
    const bool planned = !service_areas(p).empty();
    const auto clear_run = [&](std::int32_t x, std::int32_t y, std::uint8_t dir) {
        std::int32_t n = free_run(p.island, p.city, x, y, dir);
        if (planned && n != 0) {
            std::int32_t i = 0;
            while (i < std::min(n, block) && !on_plot(p, x + kStep[dir][0] * i, y + kStep[dir][1] * i)) {
                ++i;
            }
            n = i >= std::min(n, block) ? n : i < 2 ? 0 : i;  // as free_run: none below two
        }
        return n;
    };
    bool fields = false;
    if (const CityPlan* r = current_plan(p); r != nullptr && !classic() && !p.pirates) {
        const SlotState& houses = r->slots[kSlotHouses];
        fields =
            houses.attempts == 0 && houses.fail_level == 0 && std::ranges::any_of(kFieldSlots, [&](std::uint8_t k) {
                return r->slots[k].attempts != 0 || r->slots[k].fail_level != 0;
            });
    }
    // The roads around its plots come before any other: a side at a time, as the town asks for roads.
    if (planned && !fields) {
        std::int32_t placed = 0;
        for (const ServicePlot& s : current_plan(p)->plots) {
            placed += placed < kOpeningRoad ? pave_plot(p, s) : 0;
        }
        roads_laid(p, placed);
        if (placed >= kOpeningRoad) {
            return;
        }
    }
    std::int32_t best = -1;
    std::size_t best_index = 0;
    std::int32_t bx = 0;
    std::int32_t by = 0;
    std::int32_t b_back = 0;
    std::int32_t b_left = 0;
    std::int32_t b_right = 0;
    for (std::size_t i = 0; i < p.segments.size(); ++i) {
        const Segment& g = p.segments[i];
        if (!g.open) {
            continue;
        }
        const std::uint8_t out = static_cast<std::uint8_t>((g.dir + 2U) & 3U);
        std::int32_t back = clear_run(g.x0 + kStep[out][0], g.y0 + kStep[out][1], out);
        std::int32_t sx = g.x0;
        std::int32_t sy = g.y0;
        if (back != 0) {
            const Tile behind = tile(p.island, g.x0 + kStep[out][0], g.y0 + kStep[out][1]);
            if (behind.kind != kind::kRiver) {
                sx += kStep[out][0];
                sy += kStep[out][1];
            }
        }
        const std::int32_t right = clear_run(sx, sy, static_cast<std::uint8_t>((g.dir + 1U) & 3U));
        const std::int32_t left = clear_run(sx, sy, static_cast<std::uint8_t>((g.dir + 3U) & 3U));
        std::int32_t score = (left + right) / 2 + 2 * back;
        // Open1602: an improved computer whose farms find no site while its houses do leads its
        // roads out where the land is open, a block ahead of the run's end. The runs alone counted
        // the roads they followed, so new roads went into the built-up core, and the farms found no
        // site on islands with a thousand free tiles.
        if (fields) {
            const std::int32_t ahead = std::min(back, block) / 2;
            score +=
                open_land(p.island, p.city, sx + kStep[out][0] * ahead, sy + kStep[out][1] * ahead, kOpenLandRange);
        }
        if (score > best) {
            best = score;
            best_index = i;
            bx = sx;
            by = sy;
            b_back = back;
            b_left = left;
            b_right = right;
        }
    }
    if (best <= 0) {
        for (Segment& g : p.segments) {
            g.open = false;
        }
        return;
    }
    const Segment g = p.segments[best_index];
    const std::int32_t placed = road_three(p, bx, by, g.dir, std::min(b_right, block), std::min(b_left, block),
                                           std::min(b_back, block), g.length > 3);
    if (placed == 0 && best_index < p.segments.size()) {
        p.segments[best_index].open = false;
        // The runs count land no city holds yet, where no road can lie: the Industrialist's town goes on
        // to its next best end. Such an end took every failed search's road, one after the other, until
        // the last search built on its plots.
        const assets::BuildingType* dirt = by_id(id::kRoadDirt);
        if (industrialist(p) && dirt != nullptr && player(p).money >= dirt->build_cost.money) {
            push(p, kRoads, true);
        }
    }
}

void Engine::task_layout(AiPlayer& p) {
    pop(p);
    build_segments(p);
    if (p.segments.empty()) {
        push(p, kRoads, false);
    }
}

// ---------------------------------------------------------------------------------------------
// Survey (task 8)

void Engine::task_survey(AiPlayer& p) {
    pop(p);
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr) {
        return;
    }
    const std::uint16_t houses_before = r->slots[kSlotHouses].count;
    const std::uint16_t markets_before = r->slots[kSlotMarket].count;
    for (SlotState& s : r->slots) {
        s.count = 0;
    }
    r->doctor.reset();
    if (p.castle_island && *p.castle_island == p.island) {
        p.castles.clear();
        p.castle_island.reset();
    }
    const bool cotton_island = view(p).fertility(p.island, ware::kCottonField).value_or(0) == 128;
    const assets::BuildingType* weberei = by_id(id::kWeberei);
    const bool weberei_ok = weberei != nullptr && unlocked(p, *weberei);
    SurveyFinds finds;
    finds.own_public = std::ranges::any_of(slots(), [](const ComputerSlot& k) {
        return k.number > kOwnPublicSlot - kMaxOwnPublic && k.kind == ComputerSlot::Kind::Public;
    });
    // Only the tiles of the city's buildings count. While no tile of the island changed, they are
    // where the last survey found them; the rest of the island is skipped (TB-11).
    const std::uint64_t revision = island_revision(p.island);
    CityScans& known = city_scans(p.island, p.city);
    if (known.survey_revision == revision) {
        for (const auto& [x, y] : known.survey_tiles) {
            survey_tile(p, *c, *r, x, y, finds);
        }
    } else {
        known.survey_revision = revision;
        known.survey_tiles.clear();
        for_city_tiles(known, [&](std::int32_t x, std::int32_t y) {
            if (survey_tile(p, *c, *r, static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), finds)) {
                known.survey_tiles.emplace_back(static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y));
            }
        });
    }
    r->slots[kSlotKontor].count = static_cast<std::uint16_t>(kontor_level(*c));
    if (rivals() && !p.pirates) {
        rebuild_lost(p, *c, *r, houses_before, markets_before);
    }
    join_town(p);
    // Cleanup: exhausted mines; sheep and small weavers where cotton grows.
    for (const auto& [x, y] : finds.starved_mines) {
        log(p, "city %u/%u: the vein of the mine at %d,%d ran out%s", r->island, r->city, x, y,
            ore_running_out(p) ? ", ore runs low" : "");
        demolish_tile(p, x, y);
    }
    // Open1602 (F15): a mine no cart of the city reaches any longer (its market pulled down or
    // destroyed, a road broken) fills and stands for good. Where the city has no other mine of its
    // kind the carts reach, a market towards it, as for a slope out of their reach (task_mine);
    // a search that finds no site gives the slot up (task_claim_land), and with it the claims.
    for (const SurveyFinds::Mine& m : finds.mines) {
        const bool other =
            std::ranges::any_of(finds.mines, [&](const SurveyFinds::Mine& o) { return o.slot == m.slot && o.fetched; });
        if (!m.fetched && !other && r->slots[m.slot].fail_level < 2) {
            if (claim_land(p, m.slot, m.x, m.y)) {
                log(p, "city %u/%u: no cart fetches from the mine at %d,%d", r->island, r->city, m.x, m.y);
            }
            break;
        }
    }
    if (cotton_island && weberei_ok) {
        std::uint32_t n = 0;
        if (r->slots[kSlotCotton].count >= 2) {
            for (const auto& [x, y] : finds.sheep) {
                if (n++ < 20) {
                    demolish_tile(p, x, y);
                }
            }
        }
        if (r->slots[kSlotWeberei].count >= 1) {
            for (const auto& [x, y] : finds.webstuben) {
                if (n++ < 20) {
                    demolish_tile(p, x, y);
                }
            }
        }
    }
    if (p.surveyed < p.cities) {
        ++p.surveyed;
    }
    r->flags |= city_flag::kSurveyed;
    go_on_crossing(p);
}

void Engine::rebuild_lost(AiPlayer& p, const City& c, CityPlan& r, std::uint16_t houses_before,
                          std::uint16_t markets_before) {
    // The house and market searches give up after two failures while the city stands full; only a
    // build or freed land of another city made them look again, so burnt sites stayed empty.
    if (r.slots[kSlotHouses].count < houses_before || r.slots[kSlotMarket].count < markets_before) {
        log(p, "city %u/%u: lost houses (%u of %u) or markets (%u of %u), searches anew", r.island, r.city,
            unsigned{r.slots[kSlotHouses].count}, unsigned{houses_before}, unsigned{r.slots[kSlotMarket].count},
            unsigned{markets_before});
        for (const std::uint8_t slot : {kSlotHouses, kSlotMarket}) {
            r.slots[slot].attempts = 0;
            r.slots[slot].fail_level = 0;
        }
    }
    // Houses stand only in a market's reach, so one without market and Kontor lost its market. One
    // claim a survey; a failed one counts against the market slot, so an unreachable house waits.
    const assets::BuildingType* market = by_id(id::kMarket);
    if (market == nullptr || r.slots[kSlotMarket].attempts >= 2 || !affordable(p, c, *market)) {
        return;
    }
    const auto& houses = m_world.houses();  // ai-view: eigen: only the own city's houses are taken
    const auto lone = std::ranges::find_if(houses, [&](const House& h) {
        return h.island == c.island && h.city == c.index && !h.market && (h.services & hs::kKontor) == 0;
    });
    if (lone == houses.end()) {
        return;
    }
    if (claim_by_path(p, lone->x, lone->y)) {
        log(p, "city %u/%u: market again for the house at %u,%u", r.island, r.city, unsigned{lone->x},
            unsigned{lone->y});
    } else {
        slot_fail(p, kSlotMarket);
    }
}

bool Engine::survey_tile(AiPlayer& p, const City& c, CityPlan& r, std::uint32_t x, std::uint32_t y,
                         SurveyFinds& finds) {
    const auto count = [&](std::uint8_t k) {
        ++r.slots[k].count;
        p.present[k] = true;
    };
    const auto ix = static_cast<std::int32_t>(x);
    const auto iy = static_cast<std::int32_t>(y);
    const Tile t = tile(p.island, ix, iy);
    if (!t.valid() || !t.origin || t.city != p.city || t.prod == prod::kRipe || t.prod == prod::kGrowing) {
        return false;
    }
    const std::uint8_t w = t.ware;
    const std::uint8_t raw = t.raw;
    // A public building of a kind of its own (slots.toml) before the kind of the building it copies.
    if (finds.own_public) {
        for (const ComputerSlot& k : slots()) {
            if (k.number > kOwnPublicSlot - kMaxOwnPublic && k.kind == ComputerSlot::Kind::Public &&
                k.building == t.type->id) {
                count(k.number);
                return true;
            }
        }
    }
    switch (t.prod) {
        case prod::kHouse:
            count(kSlotHouses);
            return true;
        case prod::kKapelle:
            count(kSlotKapelle);
            return true;
        case prod::kWirt:
            count(kSlotWirt);
            return true;
        case prod::kSchule:
            count(kSlotSchule);
            return true;
        case prod::kKlinik:
            count(kSlotKlinik);
            r.doctor = std::pair{static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y)};
            return true;
        case prod::kKirche:
            count(kSlotKirche);
            return true;
        case prod::kBadehaus:
            count(kSlotBadehaus);
            return true;
        case prod::kHochschule:
            count(kSlotHochschule);
            return true;
        case prod::kTheater:
            count(kSlotTheater);
            return true;
        case prod::kGalgen:
            count(kSlotGalgen);
            return true;
        case prod::kBrunnen:
            count(kSlotBrunnen);
            return true;
        case prod::kPirateHouse:
            count(kSlotPirateHouses);
            return true;
        case prod::kShipyard:
            r.slots[kSlotShipyard].count = t.type->id == id::kShipyardBig ? 2 : 1;
            p.present[kSlotShipyard] = true;
            p.yard_valid = true;
            p.yard_island = p.island;
            p.yard_x = static_cast<std::uint16_t>(x);
            p.yard_y = static_cast<std::uint16_t>(y);
            return true;
        case prod::kMilitary:
            // Open1602 (#1047): the list holds one island's castles, the home island's before
            // another's; the original's mixes them under the island surveyed last.
            if (!classic() && p.castle_island && *p.castle_island != p.island) {
                if (!p.home_valid || p.home_island != p.island) {
                    count(kSlotCastle);
                    return true;
                }
                p.castles.clear();
            }
            if (p.castles.size() < 3) {
                CastleEntry e;
                e.x = static_cast<std::uint16_t>(x);
                e.y = static_cast<std::uint16_t>(y);
                e.rally_x = c.warehouse_x.value_or(e.x);
                e.rally_y = c.warehouse_y.value_or(e.y);
                p.castles.push_back(e);
                p.castle_island = p.island;
            }
            count(kSlotCastle);
            return true;
        case prod::kMarket:
            count(kSlotMarket);
            return true;
        case prod::kHaupt:
            count(kSlotStorehouse);
            return true;
        default:
            break;
    }
    if (t.kind == kind::kTower || t.kind == kind::kTowerBeach || t.prod == prod::kTower) {
        const std::uint32_t idv = t.type->id;
        if (idv == id::kWoodTower || idv == id::kWoodTowerAlt) {
            count(kSlotWoodTower);
        } else if (idv == id::kStoneTower || idv == id::kStoneTowerAlt) {
            count(kSlotStoneTower);
        } else if (idv == id::kPirateTower || idv == id::kPirateTowerAlt) {
            count(kSlotPirateTower);
        }
        return true;
    }
    if (w <= 1 || ((t.prod < prod::kWorkshop || t.prod > prod::kFisher) && t.prod != prod::kQuarry)) {
        return true;
    }
    // Producers by ware and raw material.
    // Food and alcohol, with the goods of packages that count as such (ComputerSlot::counts_goods).
    for (const std::uint8_t counter : {std::uint8_t{kSlotFood}, std::uint8_t{kSlotAlcohol}}) {
        const ComputerSlot* k = computer_slot(slots(), counter);
        if ((counter == kSlotFood ? w == m_buildings.food_ware() : w == ware::kAlcohol) ||
            (k != nullptr && std::ranges::find(k->counts_goods, w) != k->counts_goods.end())) {
            count(counter);
        }
    }
    // A package's producer first: its building and those it counts (ComputerProducer).
    std::optional<std::uint8_t> slot = counted_slot(t.type->id, m_world.balance().computer_producers);
    if (!slot) {
        slot = producer_slot(slots(), w, raw, t.type->id);
    }
    if (!slot) {
        slot = package_slot(w);
    }
    if (!slot) {
        return true;
    }
    count(*slot);
    if (*slot == kSlotSheep) {
        finds.sheep.emplace_back(ix, iy);
    } else if (*slot == kSlotWebstube) {
        finds.webstuben.emplace_back(ix, iy);
    } else if (*slot == kSlotIronMine || *slot == kSlotGoldMine) {
        const Production* pr =
            m_world.production(p.island, static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y));
        if (pr != nullptr && t.type->max_idle_cycles != 0 && pr->idle_cycles >= t.type->max_idle_cycles) {
            finds.starved_mines.emplace_back(ix, iy);
        } else if (rivals()) {
            const bool fetched = mine_reached(p, *t.type, ix, iy, island_of(p.island).map.top(x, y).rotation, {});
            finds.mines.push_back(SurveyFinds::Mine{ix, iy, *slot, fetched});
        }
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// Maintenance sweep and the Kontor after a fire

bool Engine::demolish_surplus(AiPlayer& p, const City& c, CityPlan& r, const Tile& t, std::int32_t x, std::int32_t y) {
    if (t.prod < prod::kWorkshop || t.prod > prod::kFisher || t.ware == 0 || t.ware == m_buildings.materials().wood) {
        return false;
    }
    const Production* pr = m_world.production(p.island, static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y));
    if (pr == nullptr) {
        return false;
    }
    std::optional<std::uint8_t> slot = counted_slot(t.type->id, m_world.balance().computer_producers);
    if (!slot) {
        slot = producer_slot(slots(), t.ware, t.raw, t.type->id);
    }
    if (!slot) {
        slot = package_slot(t.ware);
    }
    if (!slot || *slot >= r.slots.size()) {
        return false;
    }
    SlotState& s = r.slots[*slot];
    const bool idle = !pr->enabled || (t.type->max_idle_cycles != 0 && pr->idle_cycles >= t.type->max_idle_cycles);
    if (!idle) {
        return false;
    }
    bool spare = false;
    bool far = false;
    // A workshop beyond what the producers of its raw material keep busy, with none of it in store.
    if (const ComputerSlot* k = computer_slot(slots(), *slot);
        k != nullptr && k->process_from != kNoProducer && (t.raw == 0 || c.stock(t.raw) == 0)) {
        const std::uint32_t fed = processors_fed(c, r, *k);
        // One more than that stays: the next producers of the raw material keep it busy. Not when
        // the gold runs out and no city makes the raw material: a butcher without cattle (issue 1045).
        const bool dead = heading_for_debt(p) && std::ranges::none_of(view(p).own_cities(), [&](const City* o) {
                              return supply(*o, t.raw) != 0;
                          });
        spare = s.count > fed + (dead ? 0U : 1U);
        far = s.count > 2 * fed + 2;
    }
    // Open1602: not a producer switched off while its good fills the warehouse. The city asks
    // for it again as soon as the stock goes down, and more of it as it grows: it stays switched
    // off.
    if (!spare ||
        !worth_demolishing(t.type->idle_cost, build_value(t.type->build_cost), m_sim.rules().refund_share(), far)) {
        return false;
    }
    log(p, "city %u/%u: surplus building %u of slot %u (%u of them)", r.island, r.city, t.type->id, *slot, s.count);
    if (demolish_tile(p, x, y) == 0) {
        return false;
    }
    if (s.count != 0) {
        --s.count;
    }
    return true;
}

bool Engine::spares_service(const House& h, assets::ServiceBits bit) const {
    if (bit == house_service::kBrunnen) {
        // Reopening the house search can put pioneers on the station's own plot.
        return m_sim.rules().fires == Outbreaks::Off;
    }
    // In every class's needs that name the service another building it accepts is there.
    bool asked = false;
    for (std::size_t k = 0; k < m_buildings.resident_classes().size(); ++k) {
        for (const assets::ServiceBits n : class_needs(m_buildings, static_cast<std::uint8_t>(k))) {
            if ((n & bit) == 0) {
                continue;
            }
            asked = true;
            if ((n & ~bit & h.services) == 0) {
                return false;
            }
        }
    }
    return asked;
}

bool Engine::service_replaced(const AiPlayer& p, const City& c, assets::ServiceBits bit) const {
    if (!industrialist(p) || bit == 0) {
        return false;
    }
    bool any = false;
    for (const House& h : m_world.houses()) {  // ai-view: eigen: its own city's houses
        if (h.island != c.island || h.city != c.index) {
            continue;
        }
        any = true;
        if (!spares_service(h, bit)) {
            return false;
        }
    }
    return any;
}

bool Engine::drop_replaced_service(AiPlayer& p, const City& c, CityPlan& r, const Tile& t, std::int32_t x,
                                   std::int32_t y) {
    if (!industrialist(p) || t.prod < prod::kPublicFirst || t.prod > prod::kPublicLast || t.type->destroyed) {
        return false;
    }
    const assets::ServiceBits bit = service_of(*t.type);
    if (bit == 0) {
        return false;
    }
    // A chapel or school can go once every house in its own reach has the better building.
    if (!service_replaced(p, c, bit)) {
        if (bit == house_service::kBrunnen) {
            return false;
        }
        std::uint32_t w = 0;
        std::uint32_t h = 0;
        rotated_size(*t.type,
                     island_of(p.island).map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).rotation,
                     w, h);
        bool serves = false;
        for (const House& o : m_world.houses()) {  // ai-view: eigen: its own city's houses
            if (o.island != c.island || o.city != c.index || !reaches(x, y, w, h, t.type->radius, o.x, o.y, 2, 2)) {
                continue;
            }
            serves = true;
            if (!spares_service(o, bit)) {
                return false;
            }
        }
        if (!serves) {
            return false;
        }
    }
    if (demolish_tile(p, x, y) == 0) {
        return false;
    }
    log(p, "city %u/%u: public building %u at %d,%d replaced, its plot is house land", r.island, r.city, t.type->id, x,
        y);
    for (const ComputerSlot& k : slots()) {
        if (k.kind == ComputerSlot::Kind::Public && k.building == t.type->id && r.slots[k.number].count != 0) {
            --r.slots[k.number].count;
        }
    }
    slot_ok(p, kSlotHouses);
    return true;
}

bool Engine::made_elsewhere(const AiPlayer& p, const City& c, std::uint8_t ware) const {
    // Not food: a capital that lives on its ships alone starves with them.
    if (ware == 0 || ware == m_buildings.food_ware() || !industrialist(p) || &c != growth_capital(p)) {
        return false;
    }
    const std::uint32_t use = demand(c, ware);
    if (use == 0 || c.stock(ware) < std::uint64_t{use} * kFoodAheadMinutes) {
        return false;
    }
    std::uint64_t spare = 0;
    for (const City* o : view(p).own_cities()) {
        if (o != &c) {
            const std::uint32_t made = supply(*o, ware);
            const std::uint32_t used = demand_ahead(*o, ware);
            spare += made > used ? made - used : 0U;
        }
    }
    if (spare < demand_ahead(c, ware)) {
        return false;
    }
    // A full store and a surplus overseas prove no route: the stock may be old and the ships gone.
    // Over the last hour own ships must have landed all the inhabitants asked for, less what they
    // took away, with a landing in each half of it so that one big load does not pass for a route.
    const FlowTotals hour = c.ledger.totals(ware, GoodsLedger::kMinutes);
    const FlowTotals half = c.ledger.totals(ware, GoodsLedger::kMinutes / 2);
    const std::uint64_t landed = hour.of(GoodsFlow::ShippedIn);
    const std::uint64_t lately = half.of(GoodsFlow::ShippedIn);
    return hour.minutes == GoodsLedger::kMinutes && lately != 0 && landed > lately &&
           landed >= hour.of(GoodsFlow::ShippedOut) +
                         std::max<std::uint64_t>(hour.of(GoodsFlow::Demand), std::uint64_t{use} * hour.minutes);
}

bool Engine::reclaim_industry(AiPlayer& p, const City& c, CityPlan& r, const Tile& t, std::int32_t x, std::int32_t y) {
    if (t.prod < prod::kWorkshop || t.prod > prod::kFisher || !industrialist(p) || !settling_district(p, r) ||
        r.slots[kSlotHouses].fail_level < kNoSiteLevel || heading_for_debt(p) || !made_elsewhere(p, c, t.ware)) {
        return false;
    }
    // The store stays full although the city itself makes less than it uses: the ships bring the rest.
    if (!stock_full(c, t.ware) || supply(c, t.ware) >= demand(c, t.ware) || !in_zone(town_zone(p), x, y)) {
        return false;
    }
    if (demolish_tile(p, x, y) == 0) {
        return false;
    }
    log(p, "city %u/%u: building %u at %d,%d makes room for houses, ware %u comes from the other cities", r.island,
        r.city, t.type->id, x, y, unsigned{t.ware});
    std::optional<std::uint8_t> slot = counted_slot(t.type->id, m_world.balance().computer_producers);
    if (!slot) {
        slot = producer_slot(slots(), t.ware, t.raw, t.type->id);
    }
    if (slot && *slot < r.slots.size() && r.slots[*slot].count != 0) {
        --r.slots[*slot].count;
    }
    slot_ok(p, kSlotHouses);
    return true;
}

bool Engine::move_farm_later(AiPlayer& p, const City& c, CityPlan& r, const Tile& t, std::int32_t x, std::int32_t y) {
    const Moving moving = m_sim.rules().moving;
    if (moving == Moving::Off || (moving == Moving::Rebuild && !affordable(p, c, *t.type))) {
        return false;
    }
    if (t.raw == ware::kTree) {
        return false;  // a woodcutter: pulled down, as the original's (trees grow anywhere again)
    }
    if ((r.move_x == x && r.move_y == y) || (p.search.move_x == x && p.search.move_y == y)) {
        return true;  // still waiting for the city's next plan, or for the site
    }
    if (r.move_x >= 0) {
        return false;
    }
    std::optional<std::uint8_t> slot = counted_slot(t.type->id, m_world.balance().computer_producers);
    if (!slot) {
        slot = producer_slot(slots(), t.ware, t.raw, t.type->id);
    }
    if (!slot || *slot >= kSlots || !need_def(slots(), *slot, m_world.balance().computer_producers)) {
        return false;
    }
    r.move_x = x;
    r.move_y = y;
    log(p, "city %u/%u: farm %u at %d,%d lacks room, to be moved", r.island, r.city, t.type->id, x, y);
    return true;
}

bool Engine::relocate_farm(AiPlayer& p, const City& c, CityPlan& r) {
    const std::int32_t x = r.move_x;
    const std::int32_t y = r.move_y;
    r.move_x = -1;
    r.move_y = -1;
    const Tile t = tile(p.island, x, y);
    if (!t.valid() || t.type == nullptr || !t.origin) {
        return false;
    }
    std::optional<std::uint8_t> slot = counted_slot(t.type->id, m_world.balance().computer_producers);
    if (!slot) {
        slot = producer_slot(slots(), t.ware, t.raw, t.type->id);
    }
    if (!slot || *slot >= kSlots) {
        return false;
    }
    const auto d = need_def(slots(), *slot, m_world.balance().computer_producers);
    const Moving moving = m_sim.rules().moving;
    if (!d || moving == Moving::Off || (moving == Moving::Rebuild && !affordable(p, c, *t.type))) {
        return false;
    }
    if (!plan_building(p, d->task, *t.type, *slot, false, d->from_start)) {
        return false;
    }
    p.search.move_x = x;
    p.search.move_y = y;
    log(p, "city %u/%u: searching a site to move farm %u from %d,%d", r.island, r.city, t.type->id, x, y);
    return true;
}

namespace {

/// The walls and gates one sweep orders at most.
constexpr std::uint32_t kSweepWalls = 5;

}  // namespace

void Engine::sweep(AiPlayer& p) {
    CityPlan* r = current_plan(p);
    City* c = current_city(p);
    if (r == nullptr || c == nullptr || (r->flags & city_flag::kSurveyed) == 0) {
        return;
    }
    const IslandMap& map = island_of(p.island).map;
    if (r->sweep_y >= map.height()) {
        r->sweep_y = 0;
    }
    std::int32_t seen = 0;
    std::int32_t cleared = 0;
    std::vector<BuildItem> rebuild;
    // Walls: at war with a human, or at peace from the citizens' level on.
    const bool war = at_war_with(p, PlayerRole::Human);
    const bool walls = builds_walls(p, war);
    const auto y = static_cast<std::int32_t>(r->sweep_y);
    while (r->sweep_x < map.width() && seen < 16 && cleared < 20) {
        const auto x = static_cast<std::int32_t>(r->sweep_x);
        ++r->sweep_x;
        const Tile t = tile(p.island, x, y);
        if (!t.valid() || t.city != p.city || !t.origin) {
            continue;
        }
        ++seen;
        if (t.kind == kind::kRuin) {
            if (t.owner == p.player) {
                demolish_tile(p, x, y);
                ++cleared;
            }
            continue;
        }
        if (walls && rebuild.size() < kSweepWalls) {
            if (std::optional<BuildItem> wall = wall_item(p, *c, t, x, y, war)) {
                rebuild.push_back(*wall);
                if (t.kind == kind::kRoad) {
                    continue;  // the road is gone
                }
            }
        }
        if (t.kind == kind::kWall && inner_wall(p, x, y)) {
            demolish_tile(p, x, y);  // the city grew past it
            ++cleared;
            continue;
        }
        if (t.kind == kind::kRoad) {
            bool joined = false;
            for (const auto& n : kStep) {
                const Tile o = tile(p.island, x + n[0], y + n[1]);
                // Open1602 (K11): an improved computer's road on to a pier is joined too; the carts
                // drive over it. So is one beside a square, as the way out of a castle (open_way).
                joined = joined || (o.valid() && (o.kind == kind::kRoad || o.kind == kind::kBridge ||
                                                  o.kind == kind::kGate || o.prod == prod::kKontor ||
                                                  (!classic() && (o.kind == kind::kPier || o.kind == kind::kSquare))));
            }
            if (!joined) {
                demolish_tile(p, x, y);  // an isolated piece of road
                ++cleared;
            }
            continue;
        }
        if (t.ware == ware::kAll && t.type->destroyed && rebuild.size() < 7) {
            // A burnt-out market or Kontor is built again.
            const std::uint32_t level = r->slots[kSlotKontor].count;
            const std::uint32_t target = t.kind == kind::kBuilding ? id::kMarket : id::kontor(level);
            if (const assets::BuildingType* b = by_id(target); b != nullptr && affordable(p, *c, *b)) {
                rebuild.push_back(BuildItem{
                    target, x, y, map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).rotation, 0});
            }
            continue;
        }
        if (!classic() && (demolish_surplus(p, *c, *r, t, x, y) || drop_replaced_service(p, *c, *r, t, x, y) ||
                           reclaim_industry(p, *c, *r, t, x, y))) {
            ++cleared;
            continue;
        }
        // Farms need their fields and a road. The stonemason takes its stone like a farm (from the
        // quarry), but it has no fields.
        const bool farm = (t.prod == prod::kFarm || t.prod == prod::kPasture ||
                           (t.prod == prod::kWorkshop && t.ware == ware::kWood)) &&
                          t.raw >= ware::kCornField && t.raw <= ware::kTree;
        if (farm) {
            std::uint32_t w = 0;
            std::uint32_t h = 0;
            rotated_size(*t.type, map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).rotation, w, h);
            std::int32_t fields = 0;
            bool road = false;
            rings(p, RingFilter::Own, x, y, x + static_cast<std::int32_t>(w) - 1, y + static_cast<std::int32_t>(h) - 1,
                  t.type->radius, [&](const Tile& o, std::int32_t, std::int32_t, std::int32_t d) {
                      if (o.ware == t.raw) {
                          ++fields;
                      }
                      if (d == 0 && (o.kind == kind::kRoad || o.kind == kind::kBridge)) {
                          road = true;
                      }
                  });
            const std::int32_t need = fields_needed(*t.type);
            const std::int32_t x1 = x + static_cast<std::int32_t>(w) - 1;
            const std::int32_t y1 = y + static_cast<std::int32_t>(h) - 1;
            if (road && fields < need && farm_room(p, *t.type, x, y, x1, y1)) {
                // Fix S-100: plant the missing fields where there is room instead of tearing the
                // farm down; the original demolishes it and its farm task builds the same farm
                // there again (a woodcutter whose trees were felled went round every 11 seconds).
                fill_fields(p, x, y, x1, y1, t.type->radius, t.raw, t.type->radius, need - fields);
            } else if (road && fields < need && !classic() && move_farm_later(p, *c, *r, t, x, y)) {
                // Open1602: moved to a site with room when the city plans its next building,
                // keeping what it has (Rules::moving).
            } else if (fields < need || !road) {
                demolish_tile(p, x, y);
                ++cleared;
            } else if (rivals() && t.raw != ware::kTree && gaps_affordable(p, t.raw, need)) {
                // Open1602: the improved computer plants the gaps a full farm still has once its
                // budget allows, not only below 14 fields (feedback 19: fields first planted as far
                // as the gold went stayed half empty). Not a woodcutter, whose trees take meadow.
                fill_fields(p, x, y, x1, y1, t.type->radius, t.raw, t.type->radius, 0);
            }
            continue;
        }
        // Fields of a crop without a farm of that crop within three rings.
        if (t.prod == prod::kRipe && t.ware >= ware::kCornField && t.ware <= ware::kCocoaField) {
            bool farm_near = false;
            rings(p, RingFilter::Own, x, y, x, y, 3, [&](const Tile& o, std::int32_t, std::int32_t, std::int32_t) {
                farm_near = farm_near || (o.raw == t.ware && o.prod != prod::kRipe);
            });
            if (!farm_near) {
                demolish_tile(p, x, y);
                ++cleared;
            }
        }
    }
    if (r->sweep_x >= map.width()) {
        r->sweep_x = 0;
        r->sweep_y = static_cast<std::uint16_t>((r->sweep_y + 1U) % std::max<std::uint32_t>(map.height(), 1));
    }
    if (!rebuild.empty()) {
        build(p, std::move(rebuild), false);
    }
}

namespace {

/// Land a wall goes on: road, forest, ground, ruin.
bool wall_land(std::int32_t k) {
    return k == kind::kRoad || k == kind::kForest || k == kind::kGround || k == kind::kRuin;
}

bool wall_beach(std::int32_t k) {
    return k == kind::kBeach || k == kind::kBeachOuter || k == kind::kBeachInner || k == kind::kBeachVariant ||
           k == kind::kBeachRuin;
}

/// What the rings around a tile of the city's border hold.
struct Border {
    std::int32_t flags = 0;  ///< 1: a neighbour lies outside the city; 2: another city is near
    std::int32_t land = 0;   ///< land neighbours
    std::int32_t sea = 0;    ///< sea tiles within two rings
};

}  // namespace

bool Engine::at_war_with(const AiPlayer& p, PlayerRole role) const {
    const Diplomacy& d = m_world.diplomacy();
    for (std::size_t h = 0; h < m_world.players().size(); ++h) {
        const Player& other = m_world.players()[h];
        if (h != p.player && other.role == role && other.status == PlayerStatus::Playing &&
            (role == PlayerRole::Human || m_world.behaviour(other) == FactionBehaviour::Settlers) &&
            d.relation(p.player, static_cast<PlayerId>(h)).peace != Treaty::Signed) {
            return true;
        }
    }
    return false;
}

bool Engine::builds_walls(AiPlayer& p, bool war) {
    if (war || civ_level(p) <= 1) {
        return war;
    }
    const assets::BuildingType* wall = by_id(id::kWall);
    if (!rivals() || p.pirates || wall == nullptr) {
        return true;
    }
    // Without a sale's gold in the income: one large sale paid for 56 walls of a computer that was
    // back in debt five minutes later (docs/industrialist.md).
    Budget budget = gold_budget(p);
    budget.reserved += yard_savings(p);
    budget.net = std::min<std::int64_t>(budget.net, net_income(p));
    // All that the sweep may order: its walls and gates are paid together at its end.
    const assets::BuildingType* gate = by_id(id::kGate);
    const std::int64_t each = std::max(wall->build_cost.money, gate != nullptr ? gate->build_cost.money : 0);
    const Commitment plan{std::int64_t{kSweepWalls} * each, std::int64_t{kSweepWalls} * wall->running_cost};
    // Defence does not wait for the budget. The pirates' war alone, which they have with everyone who
    // does not pay, is no reason.
    return budget.allows(plan) || at_war_with(p, PlayerRole::Computer) || threatened(p) || intruder_strength(p) != 0;
}

std::optional<BuildItem> Engine::wall_item(AiPlayer& p, const City& c, const Tile& t, std::int32_t x, std::int32_t y,
                                           bool war) {
    // As in the original: enough gold, and 16 t of bricks at war or more than 40 t at peace.
    const std::uint32_t bricks = c.stock(m_buildings.materials().bricks);
    if (player(p).money <= 4000 || (war ? bricks < 16U * kTon : bricks <= 40U * kTon)) {
        return std::nullopt;
    }
    const auto scan = [&](std::int32_t n) {
        Border b;
        rings(p, RingFilter::Any, x, y, x, y, n, [&](const Tile& o, std::int32_t, std::int32_t, std::int32_t d) {
            if (d == 0 && o.city != p.city) {
                b.flags |= 1;
            }
            if (o.city != MapCell::kNoCity && o.city != p.city) {
                // A wall of another city next to the tile starts the flags over.
                if (d == 0 && o.kind == kind::kWall) {
                    b.flags = 0;
                } else {
                    b.flags |= 2;
                }
            }
            if (wall_land(o.kind) || o.kind == kind::kBuilding) {
                b.land += d == 0 ? 1 : 0;
            } else if (o.kind == kind::kSea || o.kind == kind::kSurf || o.kind == kind::kSurfCorner) {
                b.sea += d < 2 ? 1 : 0;
            } else if (wall_beach(o.kind) && o.city != p.city) {
                b.flags |= 2;  // free beach too
            }
        });
        return b;
    };
    const assets::BuildingType* wall = by_id(id::kWall);
    if (wall == nullptr) {
        return std::nullopt;
    }
    // A gate on (x, y) where a road crosses it straight, along x or along y, unless a gate is
    // beside it already; its rotation follows the road.
    const auto gate_item = [&]() -> std::optional<BuildItem> {
        const std::array<std::int32_t, 4> k{tile(p.island, x + 1, y).kind, tile(p.island, x - 1, y).kind,
                                            tile(p.island, x, y + 1).kind, tile(p.island, x, y - 1).kind};
        if (std::find(k.begin(), k.end(), kind::kGate) != k.end()) {
            return std::nullopt;
        }
        std::uint32_t roads = 0;
        for (std::size_t i = 0; i < k.size(); ++i) {
            roads |= k[i] == kind::kRoad ? 1U << i : 0U;
        }
        // Roads on both sides along x, or along y, and none on the other two.
        const bool across_x = roads == 0b0011U;
        const bool across_y = roads == 0b1100U;
        const assets::BuildingType* gate = by_id(id::kGate);
        if (gate == nullptr || (!across_x && !across_y)) {
            return std::nullopt;
        }
        return BuildItem{gate->id, x, y, static_cast<std::uint8_t>(across_x ? 2 : 1), 0};
    };
    if (wall_land(t.kind)) {
        // Only the border: without a neighbour outside the city the flags cannot come out right,
        // so the wide scan is skipped.
        bool border = false;
        rings(p, RingFilter::Any, x, y, x, y, 1,
              [&](const Tile& o, std::int32_t, std::int32_t, std::int32_t) { border = border || o.city != p.city; });
        if (!border) {
            return std::nullopt;
        }
        // At war the border away from other cities, at peace the border towards them.
        if (scan(war ? 9 : 6).flags != (war ? 1 : 3)) {
            return std::nullopt;
        }
        if (t.kind == kind::kRoad) {
            if (!classic()) {
                // Open1602: the road stays open, the carts' way with it: a gate where it runs
                // straight, else a gap in the wall (the original walled it off, at war for good).
                return gate_item();
            }
            demolish_tile(p, x, y);  // at once, whether the wall can be paid or not
        }
        return BuildItem{wall->id, x, y, 0, 0};
    }
    if (wall_beach(t.kind)) {
        // The coast: beach with land beside it and sea close by (only the first two rings count).
        const Border b = scan(2);
        if (b.land == 0 || b.sea == 0) {
            return std::nullopt;
        }
        if (!classic()) {
            // Open1602: only the shore of the sea. No ship lands on a lake inside the island, so
            // the original's wall along its shore was bricks for nothing.
            bool sea = false;
            rings(p, RingFilter::Any, x, y, x, y, 2, [&](const Tile&, std::int32_t ox, std::int32_t oy, std::int32_t) {
                sea = sea || open_water(p.island, ox, oy);
            });
            if (!sea) {
                return std::nullopt;
            }
        }
        return BuildItem{wall->id, x, y, 0, 0};
    }
    if ((!war || !classic()) && t.kind == kind::kWall) {
        // A gate where the wall crosses a straight road (Open1602: at war too, so that a wall built
        // across a road earlier opens again).
        return gate_item();
    }
    return std::nullopt;
}

bool Engine::open_water(std::uint16_t island, std::int32_t x, std::int32_t y) {
    if (m_open_water.size() < m_world.islands().size()) {
        m_open_water.resize(m_world.islands().size());
    }
    const IslandMap& map = island_of(island).map;
    const auto w = static_cast<std::int32_t>(map.width());
    const auto h = static_cast<std::int32_t>(map.height());
    if (x < 0 || y < 0 || x >= w || y >= h) {
        return false;
    }
    std::vector<std::uint8_t>& open = m_open_water[island];
    if (open.size() != static_cast<std::size_t>(w) * static_cast<std::size_t>(h)) {
        // The water reached from the edge of the island's rectangle through sea, surf and piers;
        // a river does not count, it runs into a lake as well as into the sea.
        const auto water = [&](std::int32_t tx, std::int32_t ty) {
            const std::int32_t k = tile(island, tx, ty).kind;
            return k == kind::kSea || k == kind::kSurf || k == kind::kSurfCorner || k == kind::kPier;
        };
        open.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
        std::vector<std::pair<std::int32_t, std::int32_t>> todo;
        const auto reach = [&](std::int32_t tx, std::int32_t ty) {
            if (tx < 0 || ty < 0 || tx >= w || ty >= h) {
                return;
            }
            std::uint8_t& o =
                open[static_cast<std::size_t>(ty) * static_cast<std::size_t>(w) + static_cast<std::size_t>(tx)];
            if (o == 0 && water(tx, ty)) {
                o = 1;
                todo.emplace_back(tx, ty);
            }
        };
        for (std::int32_t i = 0; i < w; ++i) {
            reach(i, 0);
            reach(i, h - 1);
        }
        for (std::int32_t i = 0; i < h; ++i) {
            reach(0, i);
            reach(w - 1, i);
        }
        while (!todo.empty()) {
            const auto [tx, ty] = todo.back();
            todo.pop_back();
            for (const auto& n : kStep) {
                reach(tx + n[0], ty + n[1]);
            }
        }
    }
    return open[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)] != 0;
}

bool Engine::inner_wall(AiPlayer& p, std::int32_t x, std::int32_t y) {
    bool coast = false;
    bool outside = false;
    rings(p, RingFilter::Any, x, y, x, y, 2, [&](const Tile& o, std::int32_t, std::int32_t, std::int32_t d) {
        coast = coast || wall_beach(o.kind);
        outside = outside || (d == 0 && o.city != p.city);
    });
    return !coast && !outside;
}

void Engine::kontor_restore(AiPlayer& p) {
    // A destroyed Kontor is built again at its level (the original always builds
    // Kontor I, because it compares the intact Ids).
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr || !c->warehouse_x || !c->warehouse_y || (p.score <= 1 && !restores_kontor(p))) {
        return;
    }
    const Tile t = tile(p.island, *c->warehouse_x, *c->warehouse_y);
    if (!t.valid() || !t.type->destroyed || t.prod != prod::kKontor) {
        return;
    }
    const std::uint32_t level = std::clamp<std::uint32_t>(r->slots[kSlotKontor].count, 1, 4);
    const assets::BuildingType* b = by_id(id::kontor(level));
    if (b == nullptr || !affordable(p, *c, *b)) {
        return;
    }
    if (build(p, {BuildItem{b->id, *c->warehouse_x, *c->warehouse_y, 0, 0}}, false) != 0) {
        r->slots[kSlotKontor].count = static_cast<std::uint16_t>(level);
        slot_ok(p, kSlotKontor);
    }
}

}  // namespace o1602::sim::ai
