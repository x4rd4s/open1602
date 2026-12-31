// SPDX-License-Identifier: GPL-3.0-or-later
//
// Building sites of the computer players: every search walks along
// the straight road runs of the current city (task 7), places the footprint of the building
// beside the road, checks it with the build rules and scores the surroundings ring by ring. One
// candidate that fits is scored per AI step, so a search spans many steps; the best one is built
// once the road list is exhausted.
#include <algorithm>
#include <array>
#include <cstdlib>
#include <functional>
#include <limits>
#include <optional>
#include <queue>
#include <span>
#include <tuple>
#include <vector>

#include "ai_engine.hpp"
#include "ai_tables.hpp"

#include "o1602/sim/growth.hpp"
#include "o1602/sim/houses.hpp"

namespace o1602::sim::ai {

namespace {

/// Rings of the original searches. A search whose callback only looks at d below some limit
/// passes that limit instead (TB-11): the rings past it cost `tile()` calls and change nothing.
constexpr std::int32_t kRings = 16;
/// Road positions one search step may try before it yields (TB-12). The cursor stays in
/// `p.search`, so the next step goes on where this one stopped. Without the cap a built-up city
/// with no free site walked its whole road list with up to four `plan_build` calls per position.
constexpr std::int32_t kSearchPositions = 32;
/// Open1602: the trees next to a woodcutter enough where no place has the usual 10 (search_farm).
constexpr std::int32_t kSparseWoodTrees = 4;
/// Open1602: the fields about a pasture enough where the city lacks food and no place has 19.
constexpr std::int32_t kSparseFarmFields = 12;
/// Open1602, town_zone(): houses beyond those there are that the zone has room for, and its
/// smallest and largest radius.
constexpr std::int32_t kZoneSpareHouses = 12;
constexpr std::int32_t kZoneMinRadius = 8;
constexpr std::int32_t kZoneMaxRadius = 30;
/// Open1602: the houses a city has before its town zone is planned.
constexpr std::int32_t kZoneFirstHouses = 12;
/// Open1602: added to the score of a site on the right side of the town zone, so that any such site
/// wins over any on the wrong side, which is taken only where none is left.
constexpr std::int32_t kZoneTier = 1 << 16;
/// Open1602: tiles inside the town zone's edge a workshop may stand without taking house land.
constexpr std::int32_t kZoneWorkshopDepth = 4;
/// Open1602: rings between a market in the town zone and the city's other markets and its Kontor.
constexpr std::int32_t kTownMarketSpacing = 12;
/// Open1602: unclaimed tiles about a market site from which it counts as claiming land.
constexpr std::int32_t kMarketClaim = 150;
/// Island rows the wide quarry and mine search scans per step (TB-15).
constexpr std::int32_t kMineRows = 8;

/// The coast for the scoring (Kind 5, 23, 25, 26, 27, 29).
bool coast(std::int32_t k) {
    return k == kind::kWallBeach || k == kind::kBeach || k == kind::kBeachOuter || k == kind::kBeachInner ||
           k == kind::kBeachVariant || k == kind::kBeachRuin;
}

/// Farms, plantations and woodcutters: their buildings carry these wares.
bool raw_producer(std::uint8_t w) {
    return w == ware::kWool || w == ware::kSugar || w == ware::kTobacco || w == ware::kMeat || w == ware::kSpices ||
           w == ware::kCocoa || w == ware::kAlcohol || w == ware::kWood;
}

bool plantable(const Tile& t) {
    return (t.ware == 0 && t.kind == kind::kRuin) || t.ware == ware::kGrass || t.ware == ware::kTree;
}

/// Kontor or market (ALLWARE).
bool market_or_kontor(const Tile& t) {
    return t.ware == ware::kAll && (t.prod == prod::kMarket || t.prod == prod::kKontor);
}

/// Open1602: how much a farm or field site would take from the town. Houses and public buildings
/// near it and the middle of a market's reach are where the town grows; the original's computers
/// put their fields there as readily as at the edge, so that grain grew between the houses and the
/// town had to spread over new markets. Fields are kept for the edge of the market's reach.
std::int32_t town_cost(const Tile& t, std::int32_t d) {
    if (!t.origin) {
        return 0;
    }
    if (t.prod == prod::kHouse && d < 5) {
        return (5 - d) * 24;
    }
    if (t.prod >= prod::kPublicFirst && t.prod <= prod::kPublicLast && d < 5) {
        return (5 - d) * 16;
    }
    if (t.ware == ware::kAll && t.prod == prod::kMarket && t.kind == kind::kBuilding && d < 7) {
        return (7 - d) * 24;
    }
    return 0;
}

/// A site's score less its town_cost(), but a site that scored at all still does: where no other
/// is left the farm goes into the town rather than nowhere.
std::int32_t away_from_town(std::int32_t score, std::int32_t cost) {
    return score > 0 ? std::max(score - cost, 1) : score;
}

/// The four straight neighbours of a tile.
constexpr std::array<std::array<std::int32_t, 2>, 4> kStep{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}};

/// A candidate site: a rectangle of island tiles.
struct Site {
    std::int32_t x0 = 0;
    std::int32_t y0 = 0;
    std::int32_t x1 = 0;
    std::int32_t y1 = 0;
    std::int32_t parity = 0;
    std::int32_t side = 0;
    std::int32_t stub_x = -1;
    std::int32_t stub_y = -1;
    [[nodiscard]] std::int32_t w() const { return x1 - x0 + 1; }
    [[nodiscard]] std::int32_t h() const { return y1 - y0 + 1; }
};

/// The road tile a farm's site brings (task_farm builds it with the farm), if any.
std::vector<BuildItem> stub_road(const Site& c) {
    if (c.stub_x < 0) {
        return {};
    }
    return {BuildItem{id::kRoadDirt, c.stub_x, c.stub_y, 0, 0}};
}

/// Tile of the segment frame: `along` steps in the run's direction, `perp` to its left.
void frame(const Segment& s, std::int32_t cx, std::int32_t cy, std::int32_t along, std::int32_t perp, std::int32_t& x,
           std::int32_t& y) {
    x = cx + along * s.dx - perp * s.dy;
    y = cy + along * s.dy + perp * s.dx;
}

Site frame_rect(const Segment& s, std::int32_t cx, std::int32_t cy, std::int32_t a0, std::int32_t a1, std::int32_t p0,
                std::int32_t p1) {
    std::int32_t ax = 0;
    std::int32_t ay = 0;
    std::int32_t bx = 0;
    std::int32_t by = 0;
    frame(s, cx, cy, a0, p0, ax, ay);
    frame(s, cx, cy, a1, p1, bx, by);
    Site r;
    r.x0 = std::min(ax, bx);
    r.x1 = std::max(ax, bx);
    r.y0 = std::min(ay, by);
    r.y1 = std::max(ay, by);
    return r;
}

/// A 2x2 building in one of two rows on each side of the road.
Site gen_double_row(const Segment& s, std::int32_t cx, std::int32_t cy, std::int32_t side) {
    const std::int32_t off = side == 0 ? 1 : side == 1 ? 3 : side == -1 ? -2 : -4;
    Site r = frame_rect(s, cx, cy, -1, 0, off, off + 1);
    r.side = side;
    return r;
}

/// A 2x2 farm beside the road or one row back with a road stub.
Site gen_farm(const Segment& s, std::int32_t cx, std::int32_t cy, std::int32_t side, bool grain) {
    const std::int32_t off = side == 0 ? 1 : side == 1 ? 2 : side == -1 ? -2 : -3;
    const std::int32_t a0 = grain ? -2 : -3;
    Site r = frame_rect(s, cx, cy, a0, a0 + 1, off, off + 1);
    r.side = side;
    if (side == 1 || side == -2) {
        frame(s, cx, cy, grain ? -1 : -2, side == 1 ? 1 : -1, r.stub_x, r.stub_y);
    }
    return r;
}

/// One tile beside the road.
Site gen_single(const Segment& s, std::int32_t cx, std::int32_t cy, std::int32_t side) {
    const std::int32_t off = side == 0 ? 1 : side == 1 ? 2 : side == -1 ? -1 : -2;
    Site r = frame_rect(s, cx, cy, 0, 0, off, off);
    r.side = side;
    return r;
}

/// A w x h building ending at the cursor, turned for sides -2 and 1. Empty (x0 > x1)
/// if it would reach past the start of the run.
Site gen_sized(const Segment& s, std::int32_t cx, std::int32_t cy, std::int32_t side, std::int32_t w, std::int32_t h,
               std::int32_t remaining) {
    const bool turned = side == -2 || side == 1;
    const std::int32_t along = turned ? h : w;
    const std::int32_t perp = turned ? w : h;
    Site r;
    if (along - 1 > remaining) {
        r.x0 = 1;
        r.x1 = 0;
        return r;
    }
    if (side >= 0) {
        r = frame_rect(s, cx, cy, -(along - 1), 0, 1, perp);
    } else {
        r = frame_rect(s, cx, cy, -(along - 1), 0, -perp, -1);
    }
    r.side = side;
    return r;
}

}  // namespace

namespace {

/// Open1602: a farm's or a workshop's score, raised above every site deeper in the town zone when
/// its middle lies more than `margin` tiles beyond the zone's edge (a negative margin: less than so
/// many inside it).
std::int32_t outside_zone(const TownZone* zone, std::int32_t margin, const Site& c, std::int32_t score) {
    if (zone == nullptr || score <= 0) {
        return score;
    }
    return zone_excess(*zone, c.x0, c.y0, c.x1, c.y1) > margin ? score + kZoneTier : score;
}

/// Open1602: an improved computer takes a site that scores nothing for the iron, its tools and
/// its swords, after every site that does. The scores reward company (a market, the raw material)
/// and punish the coast and the fields, so in a full town or on a small island every site left may
/// score 0 or less; the original then never builds its toolsmith or sword smith, however much room
/// there is. Houses and the other workshops keep to the sites that score: those taken anyway
/// were bad ones, away from the supply, and cost more than they brought. Without a cannon foundry
/// every ship stays unarmed, and none lands soldiers. A storehouse gives its room
/// wherever it stands, so it takes any site too.
constexpr std::int32_t kAnySiteBand = 1 << 20;

std::int32_t any_site(std::int32_t score) {
    return score > 0 ? score + kAnySiteBand : std::max(1, kAnySiteBand + score);
}

bool takes_any_site(std::uint8_t slot) {
    return slot == kSlotSmelter || slot == kSlotToolsmith || slot == kSlotSwords || slot == kSlotCannons ||
           slot == kSlotStorehouse;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Road runs (task 7)

Engine::CityScans& Engine::city_scans(std::uint16_t island, std::uint8_t city) {
    const auto it = std::find_if(m_city_scans.begin(), m_city_scans.end(),
                                 [&](const CityScans& s) { return s.island == island && s.city == city; });
    if (it != m_city_scans.end()) {
        return *it;
    }
    CityScans& s = m_city_scans.emplace_back();
    s.island = island;
    s.city = city;
    return s;
}

void Engine::build_segments(AiPlayer& p) {
    p.segments.clear();
    if (!p.has_city) {
        return;
    }
    // The segments follow from the island's tiles alone: while none changed, the last layout's
    // (before any task closed one) are the answer (TB-11).
    CityScans& known = city_scans(p.island, p.city);
    const std::uint64_t revision = island_revision(p.island);
    if (known.layout_revision == revision) {
        p.segments = known.segments;
        return;
    }
    known.layout_revision = revision;
    const std::uint16_t island = p.island;
    const IslandMap& map = island_of(island).map;
    const auto w = static_cast<std::int32_t>(map.width());
    const auto h = static_cast<std::int32_t>(map.height());
    // Road piece of the current city: 0 straight, 1 curve, 2 T, 3 cross; -1 no road.
    const auto read_piece = [&](std::int32_t x, std::int32_t y) -> std::int32_t {
        const Tile t = tile(island, x, y);
        if (!t.valid() || t.city != p.city || (t.kind != kind::kRoad && t.kind != kind::kBridge)) {
            return -1;
        }
        if (t.kind == kind::kBridge || t.type->kreuz_base <= 0) {
            return 0;
        }
        const auto v = static_cast<std::int32_t>(t.type->record) - t.type->kreuz_base;
        return v >= 0 && v <= 3 ? v : 0;
    };
    // The pieces once for both passes, and the rectangle they lie in: a line without any has no segment.
    std::vector<std::int8_t> pieces(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), -1);
    const auto at = [w](std::int32_t x, std::int32_t y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
    };
    std::int32_t x_min = w;
    std::int32_t x_max = -1;
    std::int32_t y_min = h;
    std::int32_t y_max = -1;
    for_city_tiles(known, [&](std::int32_t x, std::int32_t y) {
        const std::int32_t v = read_piece(x, y);
        if (v < 0) {
            return;
        }
        pieces[at(x, y)] = static_cast<std::int8_t>(v);
        x_min = std::min(x_min, x);
        x_max = std::max(x_max, x);
        y_min = std::min(y_min, y);
        y_max = std::max(y_max, y);
    });
    const auto piece = [&](std::int32_t x, std::int32_t y) -> std::int32_t {
        return map.contains(x, y) ? pieces[at(x, y)] : -1;
    };
    const auto add = [&](Segment s) {
        if (s.length <= 1) {
            return;
        }
        if (p.segments.size() < 256) {
            p.segments.push_back(s);
            return;
        }
        if (s.length > 3) {
            for (Segment& o : p.segments) {
                if (o.length <= 3) {
                    o = s;
                    return;
                }
            }
        }
    };
    // Rows (dir 0 / 2), then columns (dir 1 / 3).
    for (std::int32_t pass = 0; pass < 2; ++pass) {
        const bool rows = pass == 0;
        const std::int32_t outer = rows ? y_max : x_max;
        const std::int32_t inner = (rows ? x_max : y_max) + 1;
        for (std::int32_t o = rows ? y_min : x_min; o <= outer; ++o) {
            std::int32_t start = -1;
            bool open = true;
            for (std::int32_t i = rows ? x_min : y_min; i <= inner; ++i) {
                const std::int32_t x = rows ? i : o;
                const std::int32_t y = rows ? o : i;
                const std::int32_t v = i < inner ? piece(x, y) : -1;
                const auto make = [&](std::int32_t from, std::int32_t to, bool reversed, bool flag) {
                    Segment s;
                    if (rows) {
                        s.x0 = reversed ? to : from;
                        s.x1 = reversed ? from : to;
                        s.y0 = s.y1 = o;
                        s.dx = reversed ? -1 : 1;
                        s.dir = reversed ? 2 : 0;
                    } else {
                        s.y0 = reversed ? to : from;
                        s.y1 = reversed ? from : to;
                        s.x0 = s.x1 = o;
                        s.dy = reversed ? -1 : 1;
                        s.dir = reversed ? 3 : 1;
                    }
                    s.length = to - from;
                    s.open = flag;
                    add(s);
                };
                if (v < 0) {
                    if (start >= 0) {
                        make(start, i - 1, true, true);  // ends at a tile that is no road: a dead end
                    }
                    start = -1;
                    open = true;
                    continue;
                }
                if (start < 0) {
                    if (v == 0) {
                        start = i;
                    }
                    continue;
                }
                if (v == 1) {
                    make(start, i - 1, false, true);
                    start = -1;
                    open = true;
                } else if (v >= 2) {
                    // A junction ends the run when the crossing road goes on two tiles away.
                    const bool far = rows ? (piece(x, y - 2) >= 0 || piece(x, y + 2) >= 0)
                                          : (piece(x - 2, y) >= 0 || piece(x + 2, y) >= 0);
                    if (far) {
                        make(start, i - 1, false, open);
                        start = -1;
                        open = false;
                    }
                }
            }
        }
    }
    known.segments = p.segments;
}

// ---------------------------------------------------------------------------------------------
// The town zone (Open1602)

namespace {

std::int32_t isqrt32(std::int64_t v) {
    if (v <= 0) {
        return 0;
    }
    std::int64_t r = 0;
    std::int64_t bit = std::int64_t{1} << 40;
    while (bit > v) {
        bit >>= 2;
    }
    while (bit != 0) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return static_cast<std::int32_t>(r);
}

}  // namespace

TownStyle town_style(std::uint32_t seed, std::uint16_t island, std::uint8_t city) {
    // From the computer's number drawn for this game, the island and the city: two computers, and
    // two cities of one, plan their towns differently, the same computer differently in another
    // game, and the same city the same way after a game is loaded.
    std::uint64_t h = (static_cast<std::uint64_t>(seed) << 24) ^ (static_cast<std::uint64_t>(island) << 8) ^ city;
    h += 0x9E3779B97F4A7C15ULL;
    h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ULL;
    h = (h ^ (h >> 27)) * 0x94D049BB133111EBULL;
    h ^= h >> 31;
    TownStyle t;
    t.room = 6 + static_cast<std::int32_t>(h % 4);              // 6 (close) to 9 (spacious) tiles a house
    t.shift = static_cast<std::int32_t>((h >> 8) % 5);          // 0 to 4 tiles away from the Kontor
    t.block = 7 + static_cast<std::int32_t>((h >> 16) % 3);     // roads every 8 to 10 tiles
    t.field_margin = static_cast<std::int32_t>((h >> 24) % 4);  // fields 0 to 3 tiles further out
    return t;
}

TownStyle Engine::town_style_of(AiPlayer& p) {
    if (p.town_seed == 0) {
        p.town_seed = rng().below(0xFFFFFFFFU) + 1;
    }
    return town_style(p.town_seed, p.island, p.city);
}

std::int32_t zone_excess(const TownZone& z, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1) {
    const std::int64_t dx = static_cast<std::int64_t>(x0 + x1) - 2 * z.cx;
    const std::int64_t dy = static_cast<std::int64_t>(y0 + y1) - 2 * z.cy;
    return isqrt32(dx * dx + dy * dy) / 2 - z.radius;
}

const TownZone& Engine::town_zone(AiPlayer& p) {
    return plan_zone(p, &p);
}

const TownZone& Engine::plan_zone(const AiPlayer& p, AiPlayer* draw) {
    CityScans& known = city_scans(p.island, p.city);
    const std::uint64_t revision = island_revision(p.island);
    if (known.zone_revision == revision) {
        return known.zone;
    }
    known.zone_revision = revision;
    TownZone& z = known.zone;
    z = TownZone{};
    const City* c = current_city(p);
    if (c == nullptr || !c->warehouse_x || !c->warehouse_y) {
        return z;
    }
    // A new city is founded as in the original: its first houses go next to its market, which keeps
    // it on time for the settlers; the town is planned once it has outgrown them.
    std::int32_t houses = 0;
    for (const House& hs : m_world.houses()) {
        houses += hs.island == p.island && hs.city == p.city ? 1 : 0;
    }
    if (houses < kZoneFirstHouses) {
        return z;
    }
    const IslandMap& map = island_of(p.island).map;
    const auto w = static_cast<std::int32_t>(map.width());
    const auto h = static_cast<std::int32_t>(map.height());
    const std::int32_t kx = *c->warehouse_x + 1;
    const std::int32_t ky = *c->warehouse_y + 1;
    // The middle: the market nearest the Kontor, else the Kontor.
    std::int32_t mx = kx;
    std::int32_t my = ky;
    std::int64_t nearest = -1;
    for_city_tiles(known, [&](std::int32_t x, std::int32_t y) {
        const Tile t = tile(p.island, x, y);
        if (!t.origin || t.prod != prod::kMarket || t.type->destroyed) {
            return;
        }
        const std::int32_t cx = x + static_cast<std::int32_t>(t.type->size_x) / 2;
        const std::int32_t cy = y + static_cast<std::int32_t>(t.type->size_y) / 2;
        const std::int64_t d = std::int64_t{cx - kx} * (cx - kx) + std::int64_t{cy - ky} * (cy - ky);
        if (nearest < 0 || d < nearest) {
            nearest = d;
            mx = cx;
            my = cy;
        }
    });
    const TownStyle style = draw != nullptr ? town_style_of(*draw) : town_style(p.town_seed, p.island, p.city);
    // Some towns lie a little further inland from the Kontor than others.
    if (style.shift != 0 && (mx != kx || my != ky)) {
        const std::int32_t len =
            std::max(1, isqrt32(std::int64_t{mx - kx} * (mx - kx) + std::int64_t{my - ky} * (my - ky)));
        mx += (mx - kx) * style.shift / len;
        my += (my - ky) * style.shift / len;
    }
    // As large as the room of the houses there are and a dozen more.
    const std::int64_t wanted = static_cast<std::int64_t>(houses + kZoneSpareHouses) * style.room;
    std::int64_t room = 0;
    std::int32_t r = kZoneMinRadius;
    std::vector<std::int64_t> by_ring(static_cast<std::size_t>(kZoneMaxRadius) + 1, 0);
    for (std::int32_t y = std::max(0, my - kZoneMaxRadius); y <= std::min(h - 1, my + kZoneMaxRadius); ++y) {
        for (std::int32_t x = std::max(0, mx - kZoneMaxRadius); x <= std::min(w - 1, mx + kZoneMaxRadius); ++x) {
            const std::int32_t d = isqrt32(std::int64_t{x - mx} * (x - mx) + std::int64_t{y - my} * (y - my));
            if (d > kZoneMaxRadius) {
                continue;
            }
            const MapCell& cell = map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
            if (cell.city != p.city && cell.city != MapCell::kNoCity) {
                continue;
            }
            const Tile t = tile(p.island, x, y);
            const bool land =
                t.kind == kind::kGround || t.kind == kind::kForest || t.kind == kind::kRuin || t.kind == kind::kRoad ||
                t.kind == kind::kSquare ||
                (t.kind == kind::kBuilding && (t.prod == prod::kHouse || t.prod == prod::kMarket ||
                                               (t.prod >= prod::kPublicFirst && t.prod <= prod::kPublicLast)));
            if (land) {
                ++by_ring[static_cast<std::size_t>(d)];
            }
        }
    }
    for (r = 0; r <= kZoneMaxRadius; ++r) {
        room += by_ring[static_cast<std::size_t>(r)];
        if (r >= kZoneMinRadius && room >= wanted) {
            break;
        }
    }
    z.valid = true;
    z.cx = mx;
    z.cy = my;
    z.radius = std::min(r, kZoneMaxRadius);
    return z;
}

// ---------------------------------------------------------------------------------------------
// Search state and walking along the runs

void Engine::start_search(AiPlayer& p, const assets::BuildingType& b, std::uint8_t slot, bool from_start) {
    Search s;
    s.building = b.id;
    s.slot = slot;
    s.radius = b.radius;
    if (!p.segments.empty()) {
        const Segment& g = p.segments.front();
        s.x = from_start ? g.x0 : g.x1;
        s.y = from_start ? g.y0 : g.y1;
        s.ref_x = s.x;
        s.ref_y = s.y;
        s.remaining = g.length;
    }
    p.search = s;
    if (logging()) {
        site_tally(p) = SiteTally{};
    }
}

bool Engine::advance_cursor(AiPlayer& p, std::int32_t limit) {
    Search& s = p.search;
    if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
        return false;
    }
    const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
    if (s.remaining <= 0 || s.remaining < limit) {
        ++s.segment;
        if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
            return false;
        }
        const Segment& n = p.segments[static_cast<std::size_t>(s.segment)];
        s.x = n.x1;
        s.y = n.y1;
        s.ref_x = n.x1;
        s.ref_y = n.y1;
        s.remaining = n.length;
        return true;
    }
    --s.remaining;
    s.x -= g.dx;
    s.y -= g.dy;
    return true;
}

namespace {

/// Whether a planned site takes the building: only the gold or goods may be missing.
bool placeable(const BuildPlan& plan, std::uint8_t city) {
    if (plan.city != city) {
        return false;
    }
    switch (plan.items.front().refusal) {
        case BuildRefusal::None:
        case BuildRefusal::Money:
        case BuildRefusal::Tools:
        case BuildRefusal::Wood:
        case BuildRefusal::Bricks:
        case BuildRefusal::Cannons:
            return true;
        default:
            return false;
    }
}

}  // namespace

bool Engine::can_place(const AiPlayer& p, const assets::BuildingType& b, std::int32_t x, std::int32_t y, std::int32_t w,
                       std::int32_t h) const {
    if (!inside(p.island, x, y) || !inside(p.island, x + w - 1, y + h - 1)) {
        return false;
    }
    // Kept between calls: the site searches test thousands of sites a minute (TB-9).
    BuildOrder& order = m_place_order;
    BuildPlan& plan = m_place_plan;
    order.player = p.player;
    order.island = p.island;
    order.orient_to_road = false;
    const std::uint8_t rotation = (static_cast<std::uint32_t>(w) != b.size_x) ? 1 : 0;
    order.items.assign(1, BuildItem{b.id, x, y, rotation, 0});
    plan_build(m_world, m_buildings, order, plan);
    return placeable(plan, p.city);
}

bool Engine::can_replace(const AiPlayer& p, const assets::BuildingType& b, std::int32_t x, std::int32_t y,
                         std::int32_t w, std::int32_t h) {
    if (!inside(p.island, x, y) || !inside(p.island, x + w - 1, y + h - 1)) {
        return false;
    }
    BuildOrder order;
    order.player = p.player;
    order.island = p.island;
    order.orient_to_road = false;
    const std::uint8_t rotation = (static_cast<std::uint32_t>(w) != b.size_x) ? 1 : 0;
    order.items.assign(1, BuildItem{b.id, x, y, rotation, 0});
    return placeable(plan_replace(m_world, m_buildings, order, TilePos{x, y}), p.city);
}

// ---------------------------------------------------------------------------------------------
// Site families

namespace {

/// The parity penalty: two-wide buildings line up on every second road tile.
std::int32_t parity_penalty(std::int32_t score, std::int32_t parity, std::int32_t divisor) {
    return (parity & 1) != 0 ? score - score / divisor : score;
}

}  // namespace

bool Engine::search_houses(AiPlayer& p) {
    const assets::BuildingType* b = by_id(p.search.building);
    Search& s = p.search;
    if (b == nullptr) {
        return true;
    }
    const TownZone* zone = classic() ? nullptr : &town_zone(p);
    if (zone != nullptr && !zone->valid) {
        zone = nullptr;
    }
    for (std::int32_t visited = 1;; ++visited) {
        if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
            return true;
        }
        const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
        bool any = false;
        for (const std::int32_t side : {0, 1, -1, -2}) {
            Site c = gen_double_row(g, s.x, s.y, side);
            if (!can_place(p, *b, c.x0, c.y0, c.w(), c.h())) {
                continue;
            }
            any = true;
            Acc acc;
            rings(p, RingFilter::Own, c.x0, c.y0, c.x1, c.y1, 14,
                  [&](const Tile& t, std::int32_t, std::int32_t, std::int32_t d) {
                      if (coast(t.kind) && d < 8) {
                          acc.score += d - 8;
                      }
                      if (t.kind == kind::kRock && d < 2) {
                          acc.score -= 16 << (2 - d);
                      }
                      if (t.prod == prod::kShipyard && d <= 1) {
                          acc.score -= 1000;
                      }
                      if (t.origin) {
                          switch (t.prod) {
                              case prod::kHouse:
                                  if (d < 5) {
                                      acc.score += (4 - d) * 8;
                                  }
                                  break;
                              case prod::kWirt:
                                  if (d < 9) {
                                      acc.score += (8 - d) * 4;
                                  }
                                  break;
                              case prod::kKapelle:
                              case prod::kKirche:
                                  if (d < 8) {
                                      acc.score += (7 - d) * 8;
                                  }
                                  break;
                              case prod::kBadehaus:
                              case prod::kTheater:
                              case prod::kHochschule:
                                  if (d < 13) {
                                      acc.score += (12 - d) * 8;
                                  }
                                  break;
                              case prod::kKlinik:
                              case prod::kSchule:
                                  if (d < 13) {
                                      acc.score += (12 - d) * 4;
                                  }
                                  break;
                              case prod::kGalgen:
                                  if (d < 14) {
                                      acc.score += (7 - d) * 8;
                                  }
                                  break;
                              case prod::kBrunnen:
                                  if (d < 12) {
                                      acc.score += (7 - d) * 8;
                                  }
                                  break;
                              default:
                                  break;
                          }
                          if (t.ware == ware::kAll && t.kind == kind::kBuilding && d < 13) {
                              acc.market = true;  // a market place, the Kontor does not count
                              acc.score += (12 - d) * 8;
                          }
                      }
                      if (raw_producer(t.ware) && d < 2) {
                          acc.score -= 8 << (2 - d);
                      }
                      if (t.ware == ware::kGrain && d == 0) {
                          acc.score -= 64;
                      }
                  });
            const std::int32_t parity = std::abs(s.x - s.ref_x) + std::abs(s.y - s.ref_y);
            std::int32_t score = parity_penalty(acc.score, parity, 8);
            if (zone != nullptr && score > 0) {
                // Open1602: houses in the town zone first, the nearer its middle the better.
                const std::int32_t out = zone_excess(*zone, c.x0, c.y0, c.x1, c.y1);
                score = out <= 0 ? score + kZoneTier - 4 * (out + zone->radius) : std::max(1, score / (1 + out));
            }
            tally_site(p, true, acc.market, score);
            if (acc.market && score > s.best) {
                s.best = score;
                s.best_x0 = c.x0;
                s.best_y0 = c.y0;
                s.best_x1 = c.x1;
                s.best_y1 = c.y1;
            }
        }
        if (!advance_cursor(p, 2)) {
            return true;
        }
        if (any || visited >= kSearchPositions) {
            return false;
        }
    }
}

bool Engine::search_workshop(AiPlayer& p, bool cannons) {
    const assets::BuildingType* b = by_id(p.search.building);
    Search& s = p.search;
    if (b == nullptr) {
        return true;
    }
    const std::uint8_t raw = b->raw_ware;
    const TownZone* zone = !classic() && town_zone(p).valid ? &town_zone(p) : nullptr;
    for (std::int32_t visited = 1;; ++visited) {
        if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
            return true;
        }
        const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
        bool any = false;
        for (const std::int32_t side : {0, -1}) {
            Site c = cannons ? gen_sized(g, s.x, s.y, side, static_cast<std::int32_t>(b->size_x),
                                         static_cast<std::int32_t>(b->size_y), s.remaining)
                             : gen_double_row(g, s.x, s.y, side);
            if (c.x0 > c.x1 || !can_place(p, *b, c.x0, c.y0, c.w(), c.h())) {
                continue;
            }
            any = true;
            Acc acc;
            rings(p, RingFilter::Own, c.x0, c.y0, c.x1, c.y1, 9,
                  [&](const Tile& t, std::int32_t, std::int32_t, std::int32_t d) {
                      if (d == 0 && (t.kind == kind::kRoad || t.kind == kind::kBridge)) {
                          acc.road = true;
                      }
                      if (coast(t.kind) && d < 8) {
                          acc.score -= 2 << (8 - d);
                      }
                      if (t.origin && raw != 0 && t.ware == raw && t.prod != prod::kRipe && d < 9) {
                          acc.score += (12 - d) * 32;
                      }
                      if (t.prod == prod::kShipyard && d < 2) {
                          acc.score -= 1000;
                      }
                      if (t.origin && market_or_kontor(t) && d < 9) {
                          acc.market = true;
                          acc.score += (8 - d) * 32;
                          if (d == 0) {
                              acc.score -= 64;
                          }
                      }
                      if (t.ware == ware::kGrain && d == 0) {
                          acc.score -= 64;
                      }
                      if (raw_producer(t.ware) && d < 2) {
                          acc.score -= 32 << (2 - d);
                      }
                  });
            const std::int32_t parity = std::abs(s.x - s.ref_x) + std::abs(s.y - s.ref_y);
            std::int32_t score = cannons ? acc.score : parity_penalty(acc.score, parity, 4);
            // Open1602: workshops at the edge of the town zone or outside, not on its house land.
            score = outside_zone(zone, -kZoneWorkshopDepth, c, score);
            if (!classic() && takes_any_site(s.slot)) {
                score = any_site(score);
            }
            tally_site(p, acc.road, acc.market, score);
            if (acc.market && acc.road && score > s.best) {
                s.best = score;
                s.best_x0 = c.x0;
                s.best_y0 = c.y0;
                s.best_x1 = c.x1;
                s.best_y1 = c.y1;
            }
        }
        if (!advance_cursor(p, cannons ? 0 : 2)) {
            return true;
        }
        if (any || visited >= kSearchPositions) {
            return false;
        }
    }
}

bool Engine::search_stonemason(AiPlayer& p) {
    const assets::BuildingType* b = by_id(p.search.building);
    Search& s = p.search;
    if (b == nullptr) {
        return true;
    }
    for (std::int32_t visited = 1;; ++visited) {
        if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
            return true;
        }
        const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
        bool any = false;
        for (const std::int32_t side : {0, -1}) {
            Site c = gen_double_row(g, s.x, s.y, side);
            if (!can_place(p, *b, c.x0, c.y0, c.w(), c.h())) {
                continue;
            }
            any = true;
            Acc acc;
            rings(p, RingFilter::Own, c.x0, c.y0, c.x1, c.y1, 13,
                  [&](const Tile& t, std::int32_t, std::int32_t, std::int32_t d) {
                      if (d == 0 && (t.kind == kind::kRoad || t.kind == kind::kBridge)) {
                          acc.road = true;
                      }
                      if (t.origin && market_or_kontor(t) && d < 13) {
                          acc.market = true;
                      }
                      if (t.ware == ware::kStone && d < 5) {
                          acc.score += 8 << (5 - d);
                      }
                  });
            const std::int32_t parity = std::abs(s.x - s.ref_x) + std::abs(s.y - s.ref_y);
            const std::int32_t score = parity_penalty(acc.score, parity, 4);
            tally_site(p, acc.road, acc.market, score);
            if (acc.market && acc.road && score > s.best) {
                s.best = score;
                s.best_x0 = c.x0;
                s.best_y0 = c.y0;
                s.best_x1 = c.x1;
                s.best_y1 = c.y1;
            }
        }
        if (!advance_cursor(p, 2)) {
            return true;
        }
        if (any || visited >= kSearchPositions) {
            return false;
        }
    }
}

namespace {

/// What a farm's site needs about it (search_farm, search_grain, farm_by_path): the rings scored
/// and the plantable tiles (pasture: within two rings; grain: the fields' own tiles).
struct FarmRule {
    std::int32_t rings = 0;
    std::int32_t fields = 0;
};
FarmRule farm_rule(bool grain) {
    return {13, grain ? 9 : 19};
}

void farm_tile(Acc& acc, const Tile& t, std::int32_t d, std::uint8_t own, bool improved) {
    // A tile in ring d about a farm's site (search_farm, farm_by_path); the road is counted apart.
    if (t.origin && t.prod == prod::kHouse && d < 2) {
        acc.score -= 32 << (2 - d);
    }
    if (improved) {
        acc.extra += town_cost(t, d);
    }
    if (t.prod == prod::kShipyard && d <= 3) {
        acc.score -= 1000;
    }
    if (t.ware == own && t.prod != prod::kRipe && d > 2 && d < 10) {
        acc.score += (10 - d) * 8;
    }
    if (plantable(t) && d < 2) {
        ++acc.count;
        acc.score += t.growth;
    }
    if (t.origin && market_or_kontor(t) && d < 13) {
        acc.market = true;
        if (t.kind == kind::kBuilding) {
            acc.score += 12 - d;
        } else if (d < 5) {
            acc.score -= 128;
        }
    }
    if (t.ware == ware::kGrain && d == 0) {
        acc.score -= 64;
    }
    // Open1602: an improved computer keeps its farms apart only where their
    // fields would overlap (three rings); five left no site in a grown town
    // with a thousand free tiles, and its people starved.
    if (raw_producer(t.ware) && d < (improved ? 3 : 5)) {
        acc.score -= 32 << (5 - d);
    }
}

void grain_tile(Acc& acc, const Tile& t, std::int32_t d, bool improved) {
    // A tile in ring d about a grain farm's site (search_grain, farm_by_path); the road apart.
    if (t.prod == prod::kShipyard && d <= 3) {
        acc.score -= 500;
    }
    if (d == 0 && plantable(t)) {
        ++acc.count;
        acc.score += t.growth;
    }
    if (t.origin && market_or_kontor(t) && d < 13) {
        acc.market = true;
    }
    if (raw_producer(t.ware) && d < 3) {
        acc.score -= 32 << (3 - d);
    }
    if (t.origin && t.ware == ware::kGrain && t.prod != prod::kRipe && d > 1 && d < 9) {
        acc.score += (8 - d) * 4;
    }
    if (improved) {
        acc.extra += town_cost(t, d);
    }
}

}  // namespace

bool Engine::search_farm(AiPlayer& p, bool woodcutter) {
    const assets::BuildingType* b = by_id(p.search.building);
    Search& s = p.search;
    if (b == nullptr) {
        return true;
    }
    const std::uint8_t own = b->ware;
    // Open1602: a woodcutter wants 10 trees about it. Where no place along the roads has them (an
    // island with little forest), a second round takes a place with a few, whose woodcutter the
    // trees planted about it (task_farm) feed; the original's computer built none and ran out of wood.
    const bool sparse = woodcutter && s.phase == 1;
    const bool improved = !woodcutter && !classic();
    // Open1602: so too an improved rival's pasture where the city makes less food than it eats: a
    // second round takes a place with kSparseFarmFields fields. Its towns' leftover land had no
    // place with the usual 19 along the roads, and their people starved with gold in hand.
    const City* here = city(p.island, p.city);
    const bool hungry = rivals() && !woodcutter && s.slot == kSlotCattle && here != nullptr && food_behind(*here);
    const bool sparse_farm = hungry && s.phase == 1;
    const TownZone* zone = improved && town_zone(p).valid ? &town_zone(p) : nullptr;
    const std::int32_t margin = improved ? town_style_of(p).field_margin : 0;
    const auto finished = [&] {
        if ((woodcutter || hungry) && s.best == 0 && s.phase == 0 && !classic()) {
            const std::int32_t move_x = s.move_x;  // a farm that is to move still is (relocate_farm)
            const std::int32_t move_y = s.move_y;
            start_search(p, *b, s.slot, false);
            p.search.phase = 1;
            p.search.move_x = move_x;
            p.search.move_y = move_y;
            return false;
        }
        return true;
    };
    for (std::int32_t visited = 1;; ++visited) {
        if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
            return finished();
        }
        const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
        bool any = false;
        if (woodcutter || g.length > 4) {
            for (const std::int32_t side : {0, 1, -1, -2}) {
                Site c = gen_farm(g, s.x, s.y, side, false);
                if (!can_place(p, *b, c.x0, c.y0, c.w(), c.h())) {
                    continue;
                }
                if (c.stub_x >= 0) {
                    const Tile st = tile(p.island, c.stub_x, c.stub_y);
                    if (!st.valid() || st.city != p.city ||
                        !(st.kind == kind::kForest || st.kind == kind::kGround || st.kind == kind::kRuin ||
                          st.kind == kind::kRoad)) {
                        continue;
                    }
                }
                any = true;
                Acc acc;
                if (!woodcutter) {
                    acc.score = 2 * s.remaining;
                }
                rings(p, RingFilter::Own, c.x0, c.y0, c.x1, c.y1, 13,
                      [&](const Tile& t, std::int32_t, std::int32_t, std::int32_t d) {
                          if (d <= 1 && (t.kind == kind::kRoad || t.kind == kind::kBridge)) {
                              acc.road = true;
                          }
                          if (woodcutter) {
                              if (t.prod == prod::kShipyard && d <= 3) {
                                  acc.score -= 500;
                              }
                              if (market_or_kontor(t) && d < 13) {
                                  acc.market = true;
                              }
                              if (raw_producer(t.ware) && d < 4) {
                                  acc.score -= 64 << (4 - d);
                              }
                              // The trees next to the hut (the original's); Open1602 counts all
                              // in the woodcutter's reach, so that it does not stand in a clearing
                              // with a few trees beside a wood.
                              if (t.ware == ware::kTree && d < (classic() ? 2 : 4)) {
                                  ++acc.count;
                                  acc.score += t.growth;
                              }
                              return;
                          }
                          farm_tile(acc, t, d, own, improved);
                      });
                if (side == 1 || side == -2) {
                    acc.score += 32;
                }
                const std::int32_t parity = std::abs(s.x - s.ref_x) + std::abs(s.y - s.ref_y);
                const std::int32_t score =
                    outside_zone(zone, margin, c, away_from_town(parity_penalty(acc.score, parity, 4), acc.extra));
                const bool enough = woodcutter
                                        ? acc.count >= (sparse ? kSparseWoodTrees : 10)
                                        : acc.count >= (sparse_farm ? kSparseFarmFields : farm_rule(false).fields);
                if (enough && acc.road && acc.market && score > s.best &&
                    (!rivals() || cart_reaches(p, c.x0, c.y0, c.x1, c.y1, stub_road(c))) &&
                    farm_room(p, *b, c.x0, c.y0, c.x1, c.y1)) {
                    s.best = score;
                    s.best_x0 = c.x0;
                    s.best_y0 = c.y0;
                    s.best_x1 = c.x1;
                    s.best_y1 = c.y1;
                    s.stub_x = c.stub_x;
                    s.stub_y = c.stub_y;
                }
            }
        }
        if (!advance_cursor(p, 6)) {
            return finished();
        }
        if (any || visited >= kSearchPositions) {
            return false;
        }
    }
}

bool Engine::search_grain(AiPlayer& p) {
    const assets::BuildingType* b = by_id(p.search.building);
    Search& s = p.search;
    if (b == nullptr) {
        return true;
    }
    const bool improved = !classic();
    const TownZone* zone = improved && town_zone(p).valid ? &town_zone(p) : nullptr;
    const std::int32_t margin = improved ? town_style_of(p).field_margin : 0;
    for (std::int32_t visited = 1;; ++visited) {
        if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
            return true;
        }
        const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
        bool any = false;
        for (const std::int32_t side : {0, 1, -1, -2}) {
            Site c = gen_farm(g, s.x, s.y, side, true);
            if (!can_place(p, *b, c.x0, c.y0, c.w(), c.h())) {
                continue;
            }
            if (c.stub_x >= 0) {
                const Tile st = tile(p.island, c.stub_x, c.stub_y);
                if (!st.valid() || st.city != p.city ||
                    !(st.kind == kind::kForest || st.kind == kind::kGround || st.kind == kind::kRuin ||
                      st.kind == kind::kRoad)) {
                    continue;
                }
            }
            any = true;
            Acc acc;
            rings(p, RingFilter::Own, c.x0, c.y0, c.x1, c.y1, farm_rule(true).rings,
                  [&](const Tile& t, std::int32_t, std::int32_t, std::int32_t d) {
                      if (d <= 1 && (t.kind == kind::kRoad || t.kind == kind::kBridge)) {
                          acc.road = true;
                      }
                      grain_tile(acc, t, d, improved);
                  });
            const std::int32_t parity = std::abs(s.x - s.ref_x) + std::abs(s.y - s.ref_y);
            const std::int32_t score = outside_zone(
                zone, margin, c, away_from_town((parity & 1) != 0 ? acc.score - 32 : acc.score, acc.extra));
            if (acc.count >= farm_rule(true).fields && acc.road && acc.market && score > s.best &&
                (!rivals() || cart_reaches(p, c.x0, c.y0, c.x1, c.y1, stub_road(c))) &&
                farm_room(p, *b, c.x0, c.y0, c.x1, c.y1)) {
                s.best = score;
                s.best_x0 = c.x0;
                s.best_y0 = c.y0;
                s.best_x1 = c.x1;
                s.best_y1 = c.y1;
                s.stub_x = c.stub_x;
                s.stub_y = c.stub_y;
            }
        }
        if (!advance_cursor(p, 4)) {
            return true;
        }
        if (any || visited >= kSearchPositions) {
            return false;
        }
    }
}

bool Engine::search_hunter(AiPlayer& p) {
    // One road position per call.
    const assets::BuildingType* b = by_id(p.search.building);
    Search& s = p.search;
    if (b == nullptr || s.segment >= static_cast<std::int32_t>(p.segments.size())) {
        return true;
    }
    static const std::vector<std::uint8_t> kCircle8 = circle_half_widths(8);
    const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
    const auto& spots = island_of(p.island).deer_spots;
    for (const std::int32_t side : {0, -1}) {
        Site c = gen_single(g, s.x, s.y, side);
        if (!can_place(p, *b, c.x0, c.y0, 1, 1)) {
            continue;
        }
        Acc acc;
        std::int32_t min_dx = 8;
        rings(p, RingFilter::Own, c.x0, c.y0, c.x1, c.y1, kRings,
              [&](const Tile& t, std::int32_t x, std::int32_t y, std::int32_t d) {
                  for (const DeerSpot& spot : spots) {
                      if (!spot.used) {
                          continue;
                      }
                      const std::int32_t dx = std::abs(x - spot.x);
                      const std::int32_t dy = std::abs(y - spot.y);
                      if (dy < 8 && dx <= kCircle8[static_cast<std::size_t>(dy)]) {
                          min_dx = std::min(min_dx, dx);
                      }
                  }
                  if (d == 0 && (t.kind == kind::kRoad || t.kind == kind::kBridge)) {
                      acc.road = true;
                  }
                  if (market_or_kontor(t) && d < 12) {
                      acc.market = true;
                  }
                  if ((t.ware == ware::kGrain || t.ware == ware::kFood) && d == 0) {
                      acc.score -= 10;
                  }
                  if (t.ware == ware::kWood && d < 3) {
                      acc.score -= 16 << (3 - d);
                  }
                  if (t.ware == ware::kGrass && d < 4) {
                      acc.score += (4 - d) * 8;
                  }
              });
        const std::int32_t score = acc.score + 8 * (8 - min_dx);
        if (min_dx < 8 && acc.market && acc.road && score >= s.best) {
            s.best = std::max(score, 1);
            s.best_x0 = s.best_x1 = c.x0;
            s.best_y0 = s.best_y1 = c.y0;
        }
    }
    return !advance_cursor(p, 6);
}

bool Engine::search_market(AiPlayer& p) {
    // As far from the other markets as their reach allows,
    // where most unclaimed land lies.
    const assets::BuildingType* b = by_id(p.search.building);
    Search& s = p.search;
    const CityPlan* r = current_plan(p);
    if (b == nullptr || r == nullptr) {
        return true;
    }
    const std::int32_t min_dist = r->slots[kSlotMarket].count == 0 ? 5 : 8;
    // Open1602: in the town zone, where a market serves houses rather than claims land, markets keep
    // 12 rings apart, three quarters of their reach; the original's 8 gave a town of a hundred houses
    // a dozen markets on its house land.
    const TownZone* zone = !classic() && town_zone(p).valid ? &town_zone(p) : nullptr;
    for (std::int32_t visited = 1;; ++visited) {
        if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
            return true;
        }
        const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
        bool any = false;
        for (const std::int32_t side : {0, 1, -1, -2}) {
            Site c = gen_sized(g, s.x, s.y, side, 4, 3, s.remaining);
            if (c.x0 > c.x1 || !can_place(p, *b, c.x0, c.y0, c.w(), c.h())) {
                continue;
            }
            any = true;
            Acc acc;
            std::int32_t nearest = 32;
            std::int32_t free = 0;
            rings(p, RingFilter::Any, c.x0, c.y0, c.x1, c.y1, kRings,
                  [&](const Tile& t, std::int32_t, std::int32_t, std::int32_t d) {
                      if (d == 0 && (t.kind == kind::kRoad || t.kind == kind::kBridge) && t.city == p.city) {
                          acc.road = true;
                      }
                      if (t.city == MapCell::kNoCity &&
                          (t.kind == kind::kForest || t.kind == kind::kGround || t.kind == kind::kRuin ||
                           t.kind == kind::kRock || t.kind == kind::kRiver || t.kind == kind::kSlope)) {
                          ++free;
                      }
                      if (t.origin && market_or_kontor(t)) {
                          acc.market = true;
                          nearest = std::min(nearest, d);
                      }
                      if (raw_producer(t.ware) && d < 3) {
                          acc.score -= 64 << (3 - d);
                      }
                      if (t.ware == ware::kGrain && d == 0) {
                          acc.score -= 64;
                      }
                  });
            std::int32_t score = acc.score + 32 * nearest + 4 * free;
            if (c.w() == static_cast<std::int32_t>(b->size_x)) {
                score += 16;
            }
            const std::int32_t spacing = min_dist == 8 && zone != nullptr && free < kMarketClaim &&
                                                 zone_excess(*zone, c.x0, c.y0, c.x1, c.y1) <= 0
                                             ? kTownMarketSpacing
                                             : min_dist;
            if (acc.market && acc.road && nearest > spacing && free > 40 && nearest >= s.extra && score >= s.best) {
                s.best = std::max(score, 1);
                s.extra = nearest;
                s.best_x0 = c.x0;
                s.best_y0 = c.y0;
                s.best_x1 = c.x1;
                s.best_y1 = c.y1;
                s.rotation = c.w() == static_cast<std::int32_t>(b->size_x) ? 0 : 1;
            }
        }
        if (!advance_cursor(p, 0)) {
            return true;
        }
        if (any || visited >= kSearchPositions) {
            return false;
        }
    }
}

namespace {

/// A distance in tiles without a square root: the longer leg and half the shorter.
std::int32_t tile_distance(std::int32_t dx, std::int32_t dy) {
    const std::int32_t ax = std::abs(dx);
    const std::int32_t ay = std::abs(dy);
    return std::max(ax, ay) + std::min(ax, ay) / 2;
}

/// Tiles a claim market must come nearer to its target than the city's nearest market or Kontor.
constexpr std::int32_t kClaimStep = 3;

constexpr std::int32_t kMountain = 24;  // larger than any mountain

}  // namespace

DepositAccess Engine::deposit_access(const AiPlayer& p, const assets::IslandHeader::Deposit& d, std::int32_t& free_x,
                                     std::int32_t& free_y) {
    // A giant island has hundreds of deposits, and each look at the needs asks for all of them.
    const City* c = m_world.city(p.island, p.city);
    const std::int32_t kx = c != nullptr && c->warehouse_x ? *c->warehouse_x : d.x;
    const std::int32_t ky = c != nullptr && c->warehouse_y ? *c->warehouse_y : d.y;
    // The tiles find_deposit_access reads: the mountain's and those beside them.
    const IslandMap& map = island_of(p.island).map;
    const std::uint32_t left = (d.x == 0 ? 0U : d.x - 1U) / IslandMap::kBlockSide;
    const std::uint32_t top = (d.y == 0 ? 0U : d.y - 1U) / IslandMap::kBlockSide;
    const std::uint32_t right = std::min((d.x + std::uint32_t{kMountain}) / IslandMap::kBlockSide + 1U, map.blocks_x());
    const std::uint32_t bottom =
        std::min((d.y + std::uint32_t{kMountain}) / IslandMap::kBlockSide + 1U, map.blocks_y());
    std::uint64_t revision = 0;
    for (std::uint32_t by = top; by < bottom; ++by) {
        for (std::uint32_t bx = left; bx < right; ++bx) {
            revision = std::max(revision, map.block_revision(std::size_t{by} * map.blocks_x() + bx));
        }
    }
    DepositFound& found = m_deposits[{p.island, p.city, d.x, d.y}];
    if (found.revision != revision || found.kx != kx || found.ky != ky) {
        found = {revision, kx, ky, DepositAccess::Closed, free_x, free_y};
        found.access = find_deposit_access(p, d, kx, ky, found.x, found.y);
    }
    if (found.access == DepositAccess::Free) {
        free_x = found.x;
        free_y = found.y;
    }
    return found.access;
}

DepositAccess Engine::find_deposit_access(const AiPlayer& p, const assets::IslandHeader::Deposit& d, std::int32_t kx,
                                          std::int32_t ky, std::int32_t& free_x, std::int32_t& free_y) {
    // The mountain's rock tiles carry the deposit's origin; a mine stands on a slope next to them.
    bool free = false;
    std::int32_t best = 0;
    for (std::int32_t y = d.y; y < d.y + kMountain; ++y) {
        for (std::int32_t x = d.x; x < d.x + kMountain; ++x) {
            // The kind first: decoding the many tiles that are no rock cost most of this search.
            if (!inside(p.island, x, y)) {
                continue;
            }
            const MapCell& cell =
                island_of(p.island).map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
            const assets::BuildingType* type = cell.empty() ? nullptr : m_buildings.by_sprite(cell.sprite);
            if (type == nullptr || type->kind != kind::kRock) {
                continue;
            }
            const Tile rock = tile_of(cell, x, y);
            if (!rock.valid() || rock.kind != kind::kRock || rock.ox != d.x || rock.oy != d.y) {
                continue;
            }
            for (const auto& [dx, dy] : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
                const Tile slope = tile(p.island, x + dx, y + dy);
                if (!slope.valid() || slope.kind != kind::kSlope) {
                    continue;
                }
                if (slope.city == p.city) {
                    return DepositAccess::Own;
                }
                if (slope.city != MapCell::kNoCity) {
                    continue;
                }
                const std::int32_t dist = tile_distance(x + dx - kx, y + dy - ky);
                if (!free || dist < best) {
                    free = true;
                    best = dist;
                    free_x = x + dx;
                    free_y = y + dy;
                }
            }
        }
    }
    return free ? DepositAccess::Free : DepositAccess::Closed;
}

std::int32_t Engine::market_distance(const AiPlayer& p, std::int32_t x, std::int32_t y) {
    // From the middle of the city's nearest market or Kontor to (x, y).
    const IslandMap& map = m_world.islands()[p.island].map;
    std::int32_t best = 1 << 15;
    for (std::uint32_t ty = 0; ty < map.height(); ++ty) {
        for (std::uint32_t tx = 0; tx < map.width(); ++tx) {
            if (map.top(tx, ty).city != p.city) {
                continue;
            }
            const Tile t = tile(p.island, static_cast<std::int32_t>(tx), static_cast<std::int32_t>(ty));
            if (!t.origin || !market_or_kontor(t) || t.type->destroyed) {
                continue;
            }
            const std::int32_t mx = static_cast<std::int32_t>(tx) + static_cast<std::int32_t>(t.type->size_x) / 2;
            const std::int32_t my = static_cast<std::int32_t>(ty) + static_cast<std::int32_t>(t.type->size_y) / 2;
            best = std::min(best, tile_distance(mx - x, my - y));
        }
    }
    return best;
}

bool Engine::search_claim(AiPlayer& p) {
    // Open1602 (task kClaimLand): along the road runs like search_market, the market site whose
    // reach takes in the target tile; failing that, the one nearest to it that comes at least
    // kClaimStep tiles nearer than the city's markets so far (`extra`), a step on the way there.
    const assets::BuildingType* b = by_id(p.search.building);
    Search& s = p.search;
    if (b == nullptr || s.target_x < 0) {
        return true;
    }
    const std::vector<std::uint8_t>& circle = circle_table(b->radius);
    const auto radius = static_cast<std::int32_t>(b->radius);
    for (std::int32_t visited = 1;; ++visited) {
        if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
            return true;
        }
        const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
        bool any = false;
        for (const std::int32_t side : {0, 1, -1, -2}) {
            Site c = gen_sized(g, s.x, s.y, side, 4, 3, s.remaining);
            if (c.x0 > c.x1 || !can_place(p, *b, c.x0, c.y0, c.w(), c.h())) {
                continue;
            }
            any = true;
            const std::int32_t dx = std::max({c.x0 - s.target_x, 0, s.target_x - c.x1});
            const std::int32_t dy = std::max({c.y0 - s.target_y, 0, s.target_y - c.y1});
            const bool reaches = dy <= radius && dx <= circle[static_cast<std::size_t>(dy)];
            const std::int32_t dist = tile_distance((c.x0 + c.x1) / 2 - s.target_x, (c.y0 + c.y1) / 2 - s.target_y);
            if (!reaches && dist + kClaimStep > s.extra) {
                continue;
            }
            bool road = false;
            rings(p, RingFilter::Own, c.x0, c.y0, c.x1, c.y1, 1,
                  [&](const Tile& t, std::int32_t, std::int32_t, std::int32_t) {
                      road = road || t.kind == kind::kRoad || t.kind == kind::kBridge;
                  });
            if (!road) {
                continue;
            }
            const std::int32_t score = (reaches ? 1 << 14 : 0) + std::max(1, 4096 - 16 * dist);
            if (score > s.best) {
                s.best = score;
                s.best_x0 = c.x0;
                s.best_y0 = c.y0;
                s.best_x1 = c.x1;
                s.best_y1 = c.y1;
                s.rotation = c.w() == static_cast<std::int32_t>(b->size_x) ? 0 : 1;
            }
        }
        if (!advance_cursor(p, 0)) {
            return true;
        }
        if (any || visited >= kSearchPositions) {
            return false;
        }
    }
}

const Engine::CartReach& Engine::cart_reach(const AiPlayer& p) const {
    // The carts' own search (Logistics::send_cart): from the market's middle over the roads inside
    // its circle. Taken again when a tile of the island changed.
    const IslandMap& map = m_world.islands()[p.island].map;
    const std::uint64_t revisions = island_revision(p.island);
    CartReach& r = m_cart_reach[{p.island, p.city}];
    if (r.taken && r.revisions == revisions) {
        return r;
    }
    r.revisions = revisions;
    r.taken = true;
    r.areas.clear();
    for (const Production& pr : productions_on(p.island)) {
        if (!map.contains(pr.x, pr.y)) {
            continue;
        }
        const MapCell& cell = map.top(pr.x, pr.y);
        const assets::BuildingType* b = cell.empty() ? nullptr : m_buildings.by_sprite(cell.sprite);
        // A razed Kontor still sends its cart; a razed market soon falls to rubble.
        if (cell.city != p.city || b == nullptr || b->ware != ware::kAll ||
            (b->prod_kind != prod::kKontor && (b->prod_kind != prod::kMarket || b->destroyed))) {
            continue;
        }
        const TilePos origin{pr.x, pr.y};
        std::uint32_t w = 1;
        std::uint32_t h = 1;
        rotated_size(*b, cell.rotation, w, h);
        const Catchment area = catchment_of(*b, cell.rotation, origin);
        m_reach_finder.begin(map, m_buildings, area, WalkClass::Roads, 0);
        m_reach_finder.open_footprint(origin, w, h);
        m_reach_finder.search(area.centre, [](TilePos) { return PathFinder::Answer::Reject; });
        CartArea& out = r.areas.emplace_back();
        out.min = m_reach_finder.window_min();
        out.width = static_cast<std::int32_t>(m_reach_finder.window_width());
        out.height = static_cast<std::int32_t>(m_reach_finder.window_height());
        out.tiles.assign(std::size_t{m_reach_finder.window_width()} * m_reach_finder.window_height(), 0);
        for (std::int32_t j = 0; j < out.height; ++j) {
            for (std::int32_t i = 0; i < out.width; ++i) {
                const TilePos t{out.min.x + i, out.min.y + j};
                if (!map.contains(t.x, t.y) || !m_reach_finder.inside(t)) {
                    continue;
                }
                out.tiles[static_cast<std::size_t>(j) * static_cast<std::size_t>(out.width) +
                          static_cast<std::size_t>(i)] =
                    m_reach_finder.reached(t) ? kCartInside | kCartReached : kCartInside;
            }
        }
    }
    return r;
}

bool Engine::cart_reaches(const AiPlayer& p, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1,
                          std::span<const BuildItem> road) const {
    const CartReach& r = cart_reach(p);
    const auto on_road = [&](std::int32_t x, std::int32_t y) {
        return std::ranges::any_of(road, [&](const BuildItem& i) { return i.x == x && i.y == y; });
    };
    for (const CartArea& a : r.areas) {
        // Only a market whose window holds a tile of the building can answer.
        if (x1 < a.min.x || y1 < a.min.y || x0 >= a.min.x + a.width || y0 >= a.min.y + a.height) {
            continue;
        }
        // Whether its circle holds the whole new road and its carts reach a tile beside it.
        bool by_road = !road.empty();
        bool joined = false;
        for (const BuildItem& i : road) {
            by_road = by_road && (a.at(i.x, i.y) & kCartInside) != 0;
            for (const auto& step : kStep) {
                joined = joined || (a.at(i.x + step[0], i.y + step[1]) & kCartReached) != 0;
            }
        }
        by_road = by_road && joined;
        // A tile of the building in the circle beside a road the carts reach, or beside the new road.
        for (std::int32_t y = y0; y <= y1; ++y) {
            for (std::int32_t x = x0; x <= x1; ++x) {
                if ((a.at(x, y) & kCartInside) == 0) {
                    continue;
                }
                for (const auto& step : kStep) {
                    const std::int32_t nx = x + step[0];
                    const std::int32_t ny = y + step[1];
                    if (nx >= x0 && nx <= x1 && ny >= y0 && ny <= y1) {
                        continue;
                    }
                    if ((a.at(nx, ny) & kCartReached) != 0 || (by_road && on_road(nx, ny))) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

bool Engine::farm_room(AiPlayer& p, const assets::BuildingType& b, std::int32_t x0, std::int32_t y0, std::int32_t x1,
                       std::int32_t y1) {
    // Room for the fields the maintenance sweep wants to see later (14, grain 7): the original
    // places farms where the sweep tears them down again, and builds them anew (see sweep()).
    // Trees in reach of the city's own woodcutters are no room for other crops (S-122); the
    // improved computer's fill_fields takes as many of them as the farm lacks fields.
    std::int32_t n = 0;
    const std::uint8_t raw = b.raw_ware;
    const assets::BuildingType* ripe = producer(raw, 0);
    const assets::BuildingType* growing = ripe != nullptr ? growing_record(m_buildings, *ripe) : nullptr;
    const assets::BuildingType* field = growing != nullptr ? growing : ripe;
    std::vector<WoodReach> woods;
    if (raw != ware::kTree) {
        woods = woodcutters_near(p, x0, y0, x1, y1, b.radius);
    }
    rings(p, RingFilter::Own, x0, y0, x1, y1, b.radius,
          [&](const Tile& t, std::int32_t x, std::int32_t y, std::int32_t) {
              if (t.ware == raw || (t.ware == 0 && t.kind == kind::kRuin) || t.ware == ware::kGrass ||
                  (field != nullptr && mark_spot(p, t, x, y, *field, raw)) ||
                  (t.ware == ware::kTree && (!classic() || !in_wood_reach(woods, x, y)))) {
                  ++n;
              }
          });
    return n >= fields_needed(b);
}

assets::ServiceBits Engine::house_services(std::uint16_t island, std::int32_t x, std::int32_t y) const {
    const House* h = m_world.house(island, static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y));
    return h != nullptr ? h->services : 0;
}

bool Engine::search_public(AiPlayer& p) {
    // The site that reaches the most houses without the service. Open1602 measures
    // from the building's centre over its whole reach (the original measures from a corner and
    // only 16 rings, S-099).
    const assets::BuildingType* b = by_id(p.search.building);
    Search& s = p.search;
    if (b == nullptr) {
        return true;
    }
    const auto& houses = m_world.houses();
    const std::vector<std::uint8_t>& circle = circle_table(b->radius);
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
    for (std::int32_t visited = 1;; ++visited) {
        if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
            return true;
        }
        const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
        bool any = false;
        for (const std::int32_t side : {0, 1, -1, -2}) {
            Site c = gen_sized(g, s.x, s.y, side, static_cast<std::int32_t>(b->size_x),
                               static_cast<std::int32_t>(b->size_y), s.remaining);
            if (c.x0 > c.x1 || !can_place(p, *b, c.x0, c.y0, c.w(), c.h())) {
                continue;
            }
            any = true;
            std::int32_t count = 0;
            std::int32_t reached = 0;
            for (const House& h : houses) {
                if (h.island != p.island || h.city != p.city) {
                    continue;
                }
                const std::int32_t dx = gap(c.x0, c.w(), h.x);
                const std::int32_t dy = gap(c.y0, c.h(), h.y);
                if (dy <= b->radius && dx <= circle[static_cast<std::size_t>(dy)]) {
                    ++reached;
                    count += (h.services & s.service) == 0 ? 1 : 0;
                }
            }
            std::int32_t score = 32 * count;
            if (!classic() && count != 0) {
                // Open1602: of two sites that serve as many houses, the one amid more of them, where
                // the town grows on around it; and a little chance, so that not every town looks
                // alike.
                score += 4 * (reached - count) + static_cast<std::int32_t>(rng().below(24));
            }
            if (score > s.best) {
                s.best = score;
                s.extra = count;
                s.best_x0 = c.x0;
                s.best_y0 = c.y0;
                s.best_x1 = c.x1;
                s.best_y1 = c.y1;
                s.rotation = c.w() == static_cast<std::int32_t>(b->size_x) ? 0 : 1;
            }
        }
        if (!advance_cursor(p, 0)) {
            return true;
        }
        if (any || visited >= kSearchPositions) {
            return false;
        }
    }
}

bool Engine::search_military(AiPlayer& p) {
    const assets::BuildingType* b = by_id(p.search.building);
    Search& s = p.search;
    if (b == nullptr) {
        return true;
    }
    for (std::int32_t visited = 1;; ++visited) {
        if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
            return true;
        }
        const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
        bool any = false;
        for (const std::int32_t side : {0, 1, -1, -2}) {
            Site c = gen_sized(g, s.x, s.y, side, static_cast<std::int32_t>(b->size_x),
                               static_cast<std::int32_t>(b->size_y), s.remaining);
            if (c.x0 > c.x1 || !can_place(p, *b, c.x0, c.y0, c.w(), c.h())) {
                continue;
            }
            any = true;
            Acc acc;
            acc.score = 1000;
            rings(p, RingFilter::Own, c.x0, c.y0, c.x1, c.y1, 9,
                  [&](const Tile& t, std::int32_t, std::int32_t, std::int32_t d) {
                      if (d == 0 && (t.kind == kind::kRoad || t.kind == kind::kBridge)) {
                          acc.road = true;
                      }
                      if (coast(t.kind) && d < 4) {
                          acc.score -= 1 << (4 - d);
                      }
                      if (t.origin && market_or_kontor(t) && d < 9) {
                          acc.market = true;
                          acc.score += (9 - d) * 64;
                      }
                      if (t.ware == ware::kGrain && d == 0) {
                          acc.score -= 32;
                      }
                      if (raw_producer(t.ware) && d < 2) {
                          acc.score -= 2 << (2 - d);
                      }
                  });
            if (acc.road && acc.market && acc.score > s.best) {
                s.best = acc.score;
                s.best_x0 = c.x0;
                s.best_y0 = c.y0;
                s.best_x1 = c.x1;
                s.best_y1 = c.y1;
                s.rotation = c.w() == static_cast<std::int32_t>(b->size_x) ? 0 : 1;
            }
        }
        if (!advance_cursor(p, 0)) {
            return true;
        }
        if (any || visited >= kSearchPositions) {
            return false;
        }
    }
}

bool Engine::search_denkmal(AiPlayer& p) {
    // Next to a road, where most house tiles lie within 8 rings.
    const assets::BuildingType* b = by_id(p.search.building);
    Search& s = p.search;
    if (b == nullptr) {
        return true;
    }
    for (std::int32_t visited = 1;; ++visited) {
        if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
            return true;
        }
        const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
        bool any = false;
        for (const std::int32_t side : {0, -1}) {
            Site c = gen_single(g, s.x, s.y, side);
            if (!can_place(p, *b, c.x0, c.y0, static_cast<std::int32_t>(b->size_x),
                           static_cast<std::int32_t>(b->size_y))) {
                continue;
            }
            any = true;
            std::int32_t count = 0;
            rings(p, RingFilter::Own, c.x0, c.y0, c.x1, c.y1, 8,
                  [&](const Tile& t, std::int32_t, std::int32_t, std::int32_t) {
                      count += t.prod == prod::kHouse ? 1 : 0;
                  });
            if (count > s.best) {
                s.best = count;
                s.best_x0 = s.best_x1 = c.x0;
                s.best_y0 = s.best_y1 = c.y0;
            }
        }
        if (!advance_cursor(p, 2)) {
            return true;
        }
        if (any || visited >= kSearchPositions) {
            return false;
        }
    }
}

bool Engine::search_pirate_houses(AiPlayer& p) {
    const assets::BuildingType* b = by_id(p.search.building);
    Search& s = p.search;
    if (b == nullptr) {
        return true;
    }
    for (std::int32_t visited = 1;; ++visited) {
        if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
            return true;
        }
        const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
        bool any = false;
        for (const std::int32_t side : {0, 1, -1, -2}) {
            Site c = gen_double_row(g, s.x, s.y, side);
            if (!can_place(p, *b, c.x0, c.y0, c.w(), c.h())) {
                continue;
            }
            any = true;
            std::int32_t score = 4000;
            rings(p, RingFilter::Own, c.x0, c.y0, c.x1, c.y1, 6,
                  [&](const Tile& t, std::int32_t, std::int32_t, std::int32_t d) {
                      if (coast(t.kind) && d < 6) {
                          score -= 4 << (6 - d);
                      }
                  });
            const std::int32_t parity = std::abs(s.x - s.ref_x) + std::abs(s.y - s.ref_y);
            score = parity_penalty(score, parity, 8);
            if (score > s.best) {
                s.best = score;
                s.best_x0 = c.x0;
                s.best_y0 = c.y0;
                s.best_x1 = c.x1;
                s.best_y1 = c.y1;
            }
        }
        if (!advance_cursor(p, 2)) {
            return true;
        }
        if (any || visited >= kSearchPositions) {
            return false;
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Coast and mountain walks

std::int32_t Engine::coast_walk(AiPlayer& p, std::int32_t x, std::int32_t y, std::uint8_t dir, std::int32_t* cx,
                                std::int32_t* cy, bool water) {
    // Over own forest, ground and ruins (roads only at the start) to the first beach tile.
    std::int32_t count = 1;
    const auto& d = kStep[dir & 3U];
    for (std::int32_t i = 0; i < 16; ++i) {
        const Tile t = tile(p.island, x, y);
        if (!t.valid() || t.city != p.city) {
            return -1;
        }
        if (t.kind == kind::kBeach || t.kind == kind::kWallBeach || t.kind == kind::kBeachOuter ||
            t.kind == kind::kBeachVariant || t.kind == kind::kBeachRuin) {
            if (water) {
                const Tile w1 = tile(p.island, x + d[0], y + d[1]);
                const Tile w2 = tile(p.island, x + 2 * d[0], y + 2 * d[1]);
                const auto wet = [](const Tile& w) {
                    return w.valid() && (w.kind == kind::kSea || w.kind == kind::kSurf || w.kind == kind::kSurfCorner ||
                                         w.kind == kind::kRiverMouth);
                };
                if (!wet(w1) && !wet(w2)) {
                    return -1;
                }
            }
            *cx = x;
            *cy = y;
            return count;
        }
        if (t.kind == kind::kForest || t.kind == kind::kGround || t.kind == kind::kRuin) {
            ++count;
        } else if (!((t.kind == kind::kRoad || t.kind == kind::kBridge) && count <= 2)) {
            return -1;
        }
        x += d[0];
        y += d[1];
    }
    return -1;
}

std::int32_t Engine::mountain_walk(AiPlayer& p, std::int32_t x, std::int32_t y, std::uint8_t dir, std::uint8_t w,
                                   std::int32_t* ox, std::int32_t* oy, std::int32_t max_steps, bool bind, bool commit) {
    const auto& d = kStep[dir & 3U];
    for (std::int32_t steps = 0; steps < 16; ++steps) {
        const Tile t = tile(p.island, x, y);
        if (!t.valid() || t.city != p.city) {
            return -1;
        }
        if (t.kind == kind::kRoad || t.kind == kind::kForest || t.kind == kind::kGround || t.kind == kind::kRuin ||
            t.kind == kind::kRiver) {
            x += d[0];
            y += d[1];
            continue;
        }
        if (t.kind != kind::kSlope || steps >= max_steps) {
            return -1;
        }
        const Tile rock = tile(p.island, x + d[0], y + d[1]);
        if (!rock.valid() || rock.kind != kind::kRock) {
            return -1;
        }
        bool next = false;
        for (const auto& n : kStep) {
            const Tile o = tile(p.island, x + n[0], y + n[1]);
            next = next || (o.valid() && o.kind == kind::kSlope);
        }
        if (!next) {
            return -1;
        }
        // Open1602 (feedback 22): an improved computer's quarry leaves a mountain with gold in it to
        // the gold mine; its quarry took the face of a gold mountain, and no gold mine was built.
        // Issue 950: an ore mountain stays open to quarries, as islands often have no other (the
        // searches take it after every other mountain), but never its last place for the iron mine.
        if (w == ware::kStone && !classic() &&
            (std::ranges::any_of(island_of(p.island).header.deposits,
                                 [&](const assets::IslandHeader::Deposit& dep) {
                                     return dep.ware == ware::kGold && dep.x == rock.ox && dep.y == rock.oy &&
                                            dep.amount > 0;
                                 }) ||
             (ore_mountain(p, x + d[0], y + d[1]) && !ore_face_left(p, x, y, x + d[0], y + d[1])))) {
            return -1;
        }
        *ox = x;
        *oy = y;
        if (w == ware::kStone || !bind) {
            return steps;
        }
        // Ore and gold: only a deposit that lies in this mountain (the original moves the largest
        // unexplored deposit of the island here, S-093).
        WorldIsland& isl = m_world.island(p.island);
        for (auto& dep : isl.header.deposits) {
            if (dep.ware == w && dep.x == rock.ox && dep.y == rock.oy && dep.amount > 0) {
                if (!commit) {
                    return steps;
                }
                dep.mask.insert(p.player);
                if (w == ware::kOre) {
                    const assets::BuildingType* deep = by_id(id::kOreMineDeep);
                    p.search.building =
                        deep != nullptr && unlocked(p, *deep) && dep.kind == 0 ? id::kOreMineDeep : id::kOreMine;
                }
                return steps;
            }
        }
        return -1;
    }
    return -1;
}

bool Engine::ore_mountain(const AiPlayer& p, std::int32_t rx, std::int32_t ry) const {
    const Tile rock = tile(p.island, rx, ry);
    return rock.valid() && rock.kind == kind::kRock &&
           std::ranges::any_of(island_of(p.island).header.deposits, [&](const assets::IslandHeader::Deposit& dep) {
               return dep.ware == ware::kOre && dep.x == rock.ox && dep.y == rock.oy && dep.amount > 0;
           });
}

bool Engine::ore_face_left(const AiPlayer& p, std::int32_t x, std::int32_t y, std::int32_t rx, std::int32_t ry) const {
    const Tile rock = tile(p.island, rx, ry);
    if (!rock.valid()) {
        return false;
    }
    // A quarry around the slope at x, y covers tiles at most one step from it (kMineOffsets).
    const auto clear = [&](std::int32_t tx, std::int32_t ty) {
        return std::max(std::abs(tx - x), std::abs(ty - y)) > 1;
    };
    const auto of_rock = [&](std::int32_t tx, std::int32_t ty) {
        const Tile r = tile(p.island, tx, ty);
        return r.valid() && r.kind == kind::kRock && r.ox == rock.ox && r.oy == rock.oy;
    };
    const auto beside = [&](std::int32_t tx, std::int32_t ty) {
        return std::ranges::any_of(kStep, [&](const auto& n) { return of_rock(tx + n[0], ty + n[1]); });
    };
    const auto face = [&](std::int32_t tx, std::int32_t ty) {
        const Tile s = tile(p.island, tx, ty);
        return s.valid() && s.kind == kind::kSlope && clear(tx, ty) &&
               (s.city == p.city || s.city == MapCell::kNoCity) && beside(tx, ty);
    };
    // The rock's footprint either way round, and the slopes about it.
    const auto reach = static_cast<std::int32_t>(std::max(rock.type->size_x, rock.type->size_y));
    for (std::int32_t ty = rock.oy - 1; ty <= rock.oy + reach; ++ty) {
        for (std::int32_t tx = rock.ox - 1; tx <= rock.ox + reach; ++tx) {
            const Tile t = tile(p.island, tx, ty);
            if (t.valid() && (t.type->id == id::kOreMine || t.type->id == id::kOreMineDeep) && beside(tx, ty)) {
                return true;
            }
            if (face(tx, ty) && std::ranges::any_of(kStep, [&](const auto& n) { return face(tx + n[0], ty + n[1]); })) {
                return true;
            }
        }
    }
    return false;
}

std::int32_t Engine::free_run(std::uint16_t island, std::uint8_t own, std::int32_t x, std::int32_t y,
                              std::uint8_t dir) const {
    // Straight tiles of the city or of nobody that a road can take (single river
    // tiles may be bridged); 0 below two.
    const auto& d = kStep[dir & 3U];
    std::int32_t n = 0;
    bool river = false;
    for (std::int32_t i = 0; i < 64; ++i) {
        const Tile t = tile(island, x + d[0] * i, y + d[1] * i);
        if (!t.valid() || (t.city != own && t.city != MapCell::kNoCity)) {
            break;
        }
        if (t.kind == kind::kRiver) {
            if (river) {
                break;
            }
            river = true;
            ++n;
            continue;
        }
        river = false;
        if (t.kind == kind::kRoad || t.kind == kind::kWall || t.kind == kind::kForest || t.kind == kind::kGround ||
            t.kind == kind::kRuin || t.kind == kind::kBridge) {
            ++n;
            continue;
        }
        break;
    }
    return n < 2 ? 0 : n;
}

std::int32_t Engine::open_land(std::uint16_t island, std::uint8_t own, std::int32_t x, std::int32_t y,
                               std::int32_t r) const {
    std::int32_t n = 0;
    for (std::int32_t ty = y - r; ty <= y + r; ++ty) {
        for (std::int32_t tx = x - r; tx <= x + r; ++tx) {
            const Tile t = tile(island, tx, ty);
            if (t.valid() && (t.city == own || t.city == MapCell::kNoCity) && plantable(t)) {
                ++n;
            }
        }
    }
    return n;
}

bool Engine::field_open(bool crop, bool unclaimed, bool plantable, bool bears) noexcept {
    return unclaimed && plantable && (!crop || bears);
}

std::vector<TilePos> Engine::market_middles(const AiPlayer& p) const {
    const IslandMap& map = island_of(p.island).map;
    std::vector<TilePos> middles;
    for (std::uint32_t ty = 0; ty < map.height(); ++ty) {
        for (std::uint32_t tx = 0; tx < map.width(); ++tx) {
            if (map.top(tx, ty).city != p.city) {
                continue;
            }
            const Tile t = tile(p.island, static_cast<std::int32_t>(tx), static_cast<std::int32_t>(ty));
            if (t.origin && market_or_kontor(t) && !t.type->destroyed) {
                middles.push_back({static_cast<std::int32_t>(tx) + static_cast<std::int32_t>(t.type->size_x) / 2,
                                   static_cast<std::int32_t>(ty) + static_cast<std::int32_t>(t.type->size_y) / 2});
            }
        }
    }
    return middles;
}

Engine::FootMap Engine::foot_map(const AiPlayer& p, std::span<const TilePos> from, bool over_others) const {
    FootMap foot;
    if (from.empty()) {
        return foot;
    }
    const IslandMap& map = island_of(p.island).map;
    TilePos low = from.front();
    TilePos high = low;
    for (const TilePos& t : from) {
        low = {std::min(low.x, t.x), std::min(low.y, t.y)};
        high = {std::max(high.x, t.x), std::max(high.y, t.y)};
    }
    foot.origin = {std::max(low.x - kFootLimit, 0), std::max(low.y - kFootLimit, 0)};
    foot.width = std::min(high.x + kFootLimit + 1, static_cast<std::int32_t>(map.width())) - foot.origin.x;
    const std::int32_t height =
        std::min(high.y + kFootLimit + 1, static_cast<std::int32_t>(map.height())) - foot.origin.y;
    foot.tiles.assign(static_cast<std::size_t>(foot.width) * static_cast<std::size_t>(height), FootMap::no_way());
    const auto index = [&](std::int32_t x, std::int32_t y) {
        return static_cast<std::size_t>(y - foot.origin.y) * static_cast<std::size_t>(foot.width) +
               static_cast<std::size_t>(x - foot.origin.x);
    };
    const auto open = [&](std::int32_t x, std::int32_t y) {
        if (x < foot.origin.x || y < foot.origin.y || x >= foot.origin.x + foot.width || y >= foot.origin.y + height) {
            return false;
        }
        const Tile t = tile(p.island, x, y);
        if (t.valid() && t.city != p.city && t.city != MapCell::kNoCity) {
            return over_others && (t.kind < kind::kRock || t.kind == kind::kRiver || t.kind == kind::kBridge);
        }
        return t.valid() &&
               (t.kind == kind::kGround || t.kind == kind::kForest || t.kind == kind::kRuin || t.kind == kind::kRoad ||
                t.kind == kind::kBridge || t.kind == kind::kSquare || t.kind == kind::kGate || t.kind == kind::kRiver ||
                (t.city == p.city && market_or_kontor(t)));
    };
    // In half tiles: two for a step along the grid, three for one across it (tile_distance). One
    // bucket for each cost, nearest first.
    std::vector<std::vector<TilePos>> buckets(static_cast<std::size_t>(2 * kFootLimit) + 1);
    for (const TilePos& t : from) {
        foot.tiles[index(t.x, t.y)] = 0;
        buckets.front().push_back(t);
    }
    for (std::size_t cost = 0; cost < buckets.size(); ++cost) {
        for (std::size_t k = 0; k < buckets[cost].size(); ++k) {
            const TilePos at = buckets[cost][k];
            if (foot.tiles[index(at.x, at.y)] != static_cast<std::int32_t>(cost)) {
                continue;
            }
            for (std::int32_t dy = -1; dy <= 1; ++dy) {
                for (std::int32_t dx = -1; dx <= 1; ++dx) {
                    const std::int32_t next = static_cast<std::int32_t>(cost) + 1 + std::abs(dx) + std::abs(dy);
                    const TilePos to{at.x + dx, at.y + dy};
                    // Not between two corners of rock: a road takes one of the two tiles beside.
                    if ((dx == 0 && dy == 0) || next > 2 * kFootLimit || !open(to.x, to.y) ||
                        next >= foot.tiles[index(to.x, to.y)] ||
                        (dx != 0 && dy != 0 && !open(to.x, at.y) && !open(at.x, to.y))) {
                        continue;
                    }
                    foot.tiles[index(to.x, to.y)] = next;
                    buckets[static_cast<std::size_t>(next)].push_back(to);
                }
            }
        }
    }
    for (std::int32_t& t : foot.tiles) {
        t = t == FootMap::no_way() ? t : t / 2;
    }
    return foot;
}

bool Engine::field_land(const AiPlayer& p, std::uint8_t field, std::int32_t& best_x, std::int32_t& best_y) const {
    if (p.island >= m_world.islands().size()) {
        return false;
    }
    const std::vector<TilePos> markets = market_middles(p);
    if (markets.empty()) {
        return false;
    }
    // On foot: the land just behind a mountain range lies near in a straight line, but no road leads
    // there, and a market built towards it stood at the foot of the range for nothing.
    const FootMap foot = foot_map(p, markets);
    // A crop withers (the table's withered record); the herds' grass and the trees do not.
    const assets::BuildingType* ripe = producer(field, 0);
    const bool crop = ripe != nullptr && withered_record(m_buildings, *ripe) != nullptr;
    const auto open_at = [&](const Tile& t, std::int32_t x, std::int32_t y) {
        return t.valid() && field_open(crop, t.city == MapCell::kNoCity, plantable(t),
                                       !crop || tile_fertile_at(m_world, m_buildings, p.island, field, x, y, 0));
    };
    std::int32_t best = 0;
    // The same places of the island as ever, whichever part of it the map covers.
    const auto first = [](std::int32_t v) { return (v + kFieldLandStep - 1) / kFieldLandStep * kFieldLandStep; };
    const std::int32_t bottom = foot.origin.y + static_cast<std::int32_t>(foot.tiles.size()) / foot.width;
    for (std::int32_t y = first(foot.origin.y); y < bottom; y += kFieldLandStep) {
        for (std::int32_t x = first(foot.origin.x); x < foot.origin.x + foot.width; x += kFieldLandStep) {
            const std::int32_t near = foot.at(x, y);
            if (near == FootMap::no_way() || !open_at(tile(p.island, x, y), x, y)) {
                continue;
            }
            std::int32_t open = 0;
            for (std::int32_t ty = y - kOpenLandRange; ty <= y + kOpenLandRange; ++ty) {
                for (std::int32_t tx = x - kOpenLandRange; tx <= x + kOpenLandRange; ++tx) {
                    open += open_at(tile(p.island, tx, ty), tx, ty) ? 1 : 0;
                }
            }
            if (open < kFieldLandTiles) {
                continue;
            }
            // Open land counts, and so does staying near: a market reaches some twenty tiles.
            const std::int32_t score = 4 * open - 8 * near;
            if (score > best) {
                best = score;
                best_x = x;
                best_y = y;
            }
        }
    }
    return best > 0;
}

Acc Engine::fisher_site(AiPlayer& p, std::int32_t cx, std::int32_t cy) {
    // The fish a hut on (cx, cy) reaches, a market or Kontor near, and no other hut close by.
    Acc acc;
    rings(p, RingFilter::OwnOrSea, cx, cy, cx, cy, 13, [&](const Tile& t, std::int32_t, std::int32_t, std::int32_t d) {
        if (t.origin && market_or_kontor(t) && d < 13) {
            acc.market = true;
        }
        if (t.prod == prod::kFisher && d < 8) {
            acc.count = -100000;
            acc.score -= 0x8000;
        }
        if (t.ware == ware::kFish && d < 6) {
            ++acc.count;
            acc.score += 2 * t.growth;
        }
    });
    return acc;
}

bool Engine::fisher_path(AiPlayer& p, const assets::BuildingType& hut, std::vector<BuildItem>& road) {
    constexpr std::int32_t kFisherPath = 12;
    const IslandMap& map = m_world.islands()[p.island].map;
    const auto width = static_cast<std::int32_t>(map.width());
    const auto height = static_cast<std::int32_t>(map.height());
    if (width <= 0 || height <= 0) {
        return false;
    }
    // From the city's roads and its Kontor (a road beside it joins it).
    std::vector<std::int32_t> prev(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), -2);
    std::vector<std::int32_t> dist(prev.size(), 0);
    std::vector<std::int32_t> queue;
    for (std::int32_t y = 0; y < height; ++y) {
        for (std::int32_t x = 0; x < width; ++x) {
            const Tile t = tile(p.island, x, y);
            if (t.city == p.city && (t.kind == kind::kRoad || t.kind == kind::kBridge || t.prod == prod::kKontor)) {
                prev[static_cast<std::size_t>(y * width + x)] = -1;
                queue.push_back(y * width + x);
            }
        }
    }
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const std::int32_t i = queue[head];
        const std::int32_t x = i % width;
        const std::int32_t y = i / width;
        for (std::uint8_t dir = 0; dir < 4; ++dir) {
            const std::int32_t nx = x + kStep[dir][0];
            const std::int32_t ny = y + kStep[dir][1];
            const Tile t = tile(p.island, nx, ny);
            if (!t.valid() || t.city != p.city) {
                continue;
            }
            const auto n = static_cast<std::size_t>(ny * width + nx);
            if (prev[n] != -2) {
                continue;
            }
            if (t.kind == kind::kBeach || t.kind == kind::kBeachOuter || t.kind == kind::kBeachVariant ||
                t.kind == kind::kBeachRuin) {
                prev[n] = -3;  // tried
                if (!can_place(p, hut, nx, ny, 1, 1)) {
                    continue;
                }
                const Acc acc = fisher_site(p, nx, ny);
                if (acc.count <= 13 || !acc.market) {
                    continue;
                }
                for (std::int32_t k = i; prev[static_cast<std::size_t>(k)] >= 0;
                     k = prev[static_cast<std::size_t>(k)]) {
                    road.push_back(BuildItem{id::kRoadDirt, k % width, k / width, 0, 0});
                }
                std::reverse(road.begin(), road.end());
                Search& s = p.search;
                s.best = acc.score > 0 ? acc.score : 1;
                s.best_x0 = s.best_x1 = nx;
                s.best_y0 = s.best_y1 = ny;
                s.extra = -1;
                return true;
            }
            if (dist[static_cast<std::size_t>(i)] >= kFisherPath ||
                !(t.kind == kind::kGround || t.kind == kind::kForest || t.kind == kind::kRuin)) {
                continue;
            }
            prev[n] = i;
            dist[n] = dist[static_cast<std::size_t>(i)] + 1;
            queue.push_back(ny * width + nx);
        }
    }
    return false;
}

bool Engine::search_fisher(AiPlayer& p) {
    // From the dead ends of the road to the beach, where fish are and no other fisher.
    const assets::BuildingType* b = by_id(p.search.building);
    Search& s = p.search;
    if (b == nullptr) {
        return true;
    }
    while (s.segment < static_cast<std::int32_t>(p.segments.size())) {
        const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
        const std::int32_t index = s.segment;
        ++s.segment;
        if (!g.open) {
            continue;
        }
        const std::uint8_t out = static_cast<std::uint8_t>((g.dir + 2U) & 3U);
        std::int32_t sx = g.x0;
        std::int32_t sy = g.y0;
        bool extend = false;
        {
            const Tile beyond = tile(p.island, sx + kStep[out][0], sy + kStep[out][1]);
            if (beyond.valid() && (beyond.kind == kind::kRoad || beyond.kind == kind::kForest ||
                                   beyond.kind == kind::kGround || beyond.kind == kind::kRuin)) {
                sx += kStep[out][0];
                sy += kStep[out][1];
                extend = true;
            }
        }
        // Outwards and both sides (the original never tries the third direction, S-099).
        const std::array<std::uint8_t, 3> dirs = {out, static_cast<std::uint8_t>((g.dir + 3U) & 3U),
                                                  static_cast<std::uint8_t>((g.dir + 1U) & 3U)};
        for (const std::uint8_t dir : std::span(dirs).first(classic() ? 2 : 3)) {
            std::int32_t cx = 0;
            std::int32_t cy = 0;
            const std::int32_t dist = coast_walk(p, sx, sy, dir, &cx, &cy, false);
            if (dist < 0 || dist >= 7) {
                continue;
            }
            if (!can_place(p, *b, cx, cy, 1, 1)) {
                continue;
            }
            const Acc acc = fisher_site(p, cx, cy);
            if ((acc.count > 13 || p.pirates) && acc.market && acc.score > s.best) {
                s.best = acc.score;
                s.best_x0 = s.best_x1 = cx;
                s.best_y0 = s.best_y1 = cy;
                s.extra = dist < 2 ? -1 : index;
                s.phase = extend ? 1 : 0;
            }
        }
        return false;  // one road end per step
    }
    return true;
}

bool Engine::yard_reaches(const AiPlayer& p, const assets::BuildingType& b, std::int32_t x, std::int32_t y,
                          std::uint8_t rotation) const {
    const assets::FigureTable* figures = m_sim.figures();
    const assets::FigureType* fig = figures == nullptr ? nullptr : figures->get(b.worker_figure);
    if (fig == nullptr) {
        return false;
    }
    BuildingAt yard{&b, TilePos{x, y}, rotation, 1, 1, p.city};
    rotated_size(b, rotation, yard.width, yard.height);
    return yard_reaches_store(m_reach_finder, m_world, m_buildings, p.island, yard, fig->speed_type);
}

bool Engine::covers_road(const AiPlayer& p, std::int32_t x0, std::int32_t y0, std::int32_t w, std::int32_t h) const {
    for (std::int32_t y = y0; y < y0 + h; ++y) {
        for (std::int32_t x = x0; x < x0 + w; ++x) {
            const Tile t = tile(p.island, x, y);
            if (t.valid() && t.city == p.city && (t.kind == kind::kRoad || t.kind == kind::kBridge)) {
                return true;
            }
        }
    }
    return false;
}

bool Engine::search_shipyard(AiPlayer& p) {
    // The coast nearest to a road, with room for the yard; in Open1602 only at the open
    // sea.
    const assets::BuildingType* b = by_id(p.search.building);
    Search& s = p.search;
    if (b == nullptr) {
        return true;
    }
    for (std::int32_t visited = 1;; ++visited) {
        if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
            return true;
        }
        const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
        bool any = false;
        std::vector<std::uint8_t> dirs{static_cast<std::uint8_t>((g.dir + 1U) & 3U),
                                       static_cast<std::uint8_t>((g.dir + 3U) & 3U)};
        if (s.remaining == g.length) {
            dirs.push_back(static_cast<std::uint8_t>((g.dir + 2U) & 3U));
        }
        for (const std::uint8_t dir : dirs) {
            std::int32_t cx = 0;
            std::int32_t cy = 0;
            const std::int32_t dist = coast_walk(p, s.x + kStep[dir][0], s.y + kStep[dir][1], dir, &cx, &cy, true);
            if (dist < 0 || dist > 6) {
                continue;
            }
            // A yard whose water side lies on this beach tile.
            const auto w = static_cast<std::int32_t>(std::max(b->size_x, b->size_y));
            for (std::int32_t oy = cy - w + 1; oy <= cy; ++oy) {
                for (std::int32_t ox = cx - w + 1; ox <= cx; ++ox) {
                    if (!inside(p.island, ox, oy)) {
                        continue;
                    }
                    BuildOrder order;
                    order.player = p.player;
                    order.island = p.island;
                    order.items.push_back(BuildItem{b->id, ox, oy, 0, 0});
                    const BuildPlan plan = plan_build(m_world, m_buildings, order);
                    const PlannedBuild& item = plan.items.front();
                    const BuildRefusal rf = item.refusal;
                    if (plan.city != p.city ||
                        !(rf == BuildRefusal::None || rf == BuildRefusal::Money || rf == BuildRefusal::Tools ||
                          rf == BuildRefusal::Wood || rf == BuildRefusal::Bricks)) {
                        continue;
                    }
                    // Open1602: the open sea in front of the yard, as for the Kontor. The
                    // original takes any coast, also the shore of a lake inside the island, where the
                    // yard builds ships that never reach the sea.
                    if (!classic()) {
                        std::uint32_t fw = 0;
                        std::uint32_t fh = 0;
                        rotated_size(*b, item.rotation, fw, fh);
                        if (!open_sea_ahead(p.island, item.x, item.y, fw, fh, item.rotation)) {
                            continue;
                        }
                        // Open1602: the yard keeps off the city's roads; the original also takes sites
                        // over them and can cut the only road to a mine or a farm.
                        if (covers_road(p, item.x, item.y, static_cast<std::int32_t>(fw),
                                        static_cast<std::int32_t>(fh))) {
                            continue;
                        }
                    }
                    any = true;
                    const std::int32_t score = 7 - dist;
                    // Open1602: the yard's carriers reach a market or the Kontor of the city; the
                    // original also places a yard none of them reaches, which never gets the
                    // material of the ships it is ordered.
                    if (score > s.best && rivals() && !yard_reaches(p, *b, item.x, item.y, item.rotation)) {
                        if (logging()) {
                            m_yard_unreached.resize(std::max<std::size_t>(m_yard_unreached.size(), p.player + 1U), 0);
                            ++m_yard_unreached[p.player];
                        }
                        continue;
                    }
                    if (score > s.best) {
                        s.best = score;
                        s.best_x0 = ox;
                        s.best_y0 = oy;
                        s.best_x1 = ox;
                        s.best_y1 = oy;
                        s.rotation = dir;
                        s.stub_x = s.x + kStep[dir][0];
                        s.stub_y = s.y + kStep[dir][1];
                        s.extra = dist;
                    }
                }
            }
        }
        if (!advance_cursor(p, 0)) {
            return true;
        }
        if (any || visited >= kSearchPositions) {
            return false;
        }
    }
}

bool Engine::walk_ground(AiPlayer& p, GroundWalk& walk,
                         const std::function<void(std::int32_t i, std::int32_t x, std::int32_t y)>& visit) {
    // Open1602: from every road of the city, nearest first, over its open ground (ground, forest,
    // ruins) up to kClaimPath tiles; `visit` sees each tile reached, the roads first.
    if (p.island >= m_world.islands().size()) {
        return false;
    }
    const IslandMap& map = m_world.islands()[p.island].map;
    const auto width = static_cast<std::int32_t>(map.width());
    const auto height = static_cast<std::int32_t>(map.height());
    if (width <= 0 || height <= 0) {
        return false;
    }
    walk.width = width;
    walk.prev.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), -2);
    walk.dist.assign(walk.prev.size(), 0);
    std::vector<std::int32_t> queue;
    for (std::int32_t y = 0; y < height; ++y) {
        for (std::int32_t x = 0; x < width; ++x) {
            const Tile t = tile(p.island, x, y);
            if (t.city == p.city && (t.kind == kind::kRoad || t.kind == kind::kBridge)) {
                walk.prev[static_cast<std::size_t>(y * width + x)] = -1;
                queue.push_back(y * width + x);
            }
        }
    }
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const std::int32_t i = queue[head];
        const std::int32_t x = i % width;
        const std::int32_t y = i / width;
        visit(i, x, y);
        if (walk.dist[static_cast<std::size_t>(i)] >= kClaimPath) {
            continue;
        }
        for (const auto& step : kStep) {
            const std::int32_t nx = x + step[0];
            const std::int32_t ny = y + step[1];
            if (nx < 0 || ny < 0 || nx >= width || ny >= height) {
                continue;
            }
            const auto n = static_cast<std::size_t>(ny * width + nx);
            const Tile t = tile(p.island, nx, ny);
            if (walk.prev[n] != -2 || !t.valid() || t.city != p.city ||
                !(t.kind == kind::kGround || t.kind == kind::kForest || t.kind == kind::kRuin)) {
                continue;
            }
            walk.prev[n] = i;
            walk.dist[n] = walk.dist[static_cast<std::size_t>(i)] + 1;
            queue.push_back(ny * width + nx);
        }
    }
    return true;
}

bool Engine::GroundWalk::crosses(std::int32_t end, std::int32_t x0, std::int32_t y0, std::int32_t w,
                                 std::int32_t h) const {
    for (std::int32_t k = end; k >= 0; k = prev[static_cast<std::size_t>(k)]) {
        const std::int32_t kx = k % width;
        const std::int32_t ky = k / width;
        if (kx >= x0 && kx < x0 + w && ky >= y0 && ky < y0 + h) {
            return true;
        }
    }
    return false;
}

std::vector<BuildItem> Engine::GroundWalk::road_to(std::int32_t end) const {
    std::vector<BuildItem> road;
    for (std::int32_t k = end; prev[static_cast<std::size_t>(k)] != -1; k = prev[static_cast<std::size_t>(k)]) {
        road.push_back(BuildItem{id::kRoadDirt, k % width, k / width, 0, 0});
    }
    std::reverse(road.begin(), road.end());
    return road;
}

namespace {

/// The sites of a w x h building beside the tile (x, y): east, west, south and north of it.
std::array<std::pair<std::int32_t, std::int32_t>, 4> sites_beside(std::int32_t x, std::int32_t y, std::int32_t w,
                                                                  std::int32_t h) {
    return {std::pair{x + 1, y - h / 2}, std::pair{x - w, y - h / 2}, std::pair{x - w / 2, y + 1},
            std::pair{x - w / 2, y - h}};
}

}  // namespace

bool Engine::crossing_affordable(const AiPlayer& p) const {
    const City* c = current_city(p);
    const auto* market = by_id(id::kMarket);
    const auto* road = by_id(id::kRoadDirt);
    if (c == nullptr || market == nullptr || road == nullptr || !affordable(p, *c, *market)) {
        return false;
    }
    Commitment plan;
    plan.cost = std::int64_t{market->build_cost.money} + std::int64_t{kClaimPath} * road->build_cost.money;
    plan.upkeep = market->running_cost;
    return gold_budget(p).allows(plan);
}

void Engine::go_on_crossing(AiPlayer& p) {
    CityPlan* r = current_plan(p);
    if (r != nullptr && r->crossing && crossing_affordable(p)) {
        r->crossing = false;  // set again where the next market has to wait
        (void)cross_range(p);
    }
}

void Engine::leave_basin(AiPlayer& p) {
    std::int32_t x = -1;
    std::int32_t y = -1;
    if (!classic() && !p.pirates && !field_land(p, ware::kTree, x, y)) {
        (void)cross_range(p);
    }
}

bool Engine::cross_range(AiPlayer& p, std::uint8_t field) {
    const auto* market = by_id(id::kMarket);
    const auto* road = by_id(id::kRoadDirt);
    const City* c = current_city(p);
    if (market == nullptr || road == nullptr || c == nullptr) {
        return false;
    }
    const std::int32_t block = town_style_of(p).block;
    const std::vector<TilePos> markets = market_middles(p);
    if (markets.empty()) {
        return false;
    }
    const auto bw = static_cast<std::int32_t>(market->size_x);
    const auto bh = static_cast<std::int32_t>(market->size_y);
    const std::array<std::pair<std::int32_t, std::int32_t>, 2> shapes{{{bw, bh}, {bh, bw}}};
    const auto ground = [&](std::int32_t x, std::int32_t y) {
        const Tile t = tile(p.island, x, y);
        return t.valid() && (t.city == p.city || t.city == MapCell::kNoCity) &&
               (t.kind == kind::kGround || t.kind == kind::kForest || t.kind == kind::kRuin);
    };
    const auto own = [&](std::int32_t x, std::int32_t y) { return tile(p.island, x, y).city == p.city; };
    const assets::BuildingType* ripe = field != 0 ? producer(field, 0) : nullptr;
    const bool crop = ripe != nullptr && withered_record(m_buildings, *ripe) != nullptr;
    const auto of_use = [&](std::int32_t x, std::int32_t y) {
        return ground(x, y) && (!crop || tile_fertile_at(m_world, m_buildings, p.island, field, x, y, 0));
    };

    // The ground near the markets (as far as one more market at the edge of the land reaches) that
    // is not near on foot, where it has room for a new part of the town. Half of kFootLimit at most:
    // land in the open lies within the map of the ways then, and what the map misses is walled off.
    const std::int32_t around = std::min(2 * std::int32_t{market->radius} + std::max(bw, bh), kFootLimit / 2);
    // Land another city lies before is no land behind mountains.
    const FootMap foot = foot_map(p, markets, true);
    const std::int32_t width = foot.width;
    const auto height = static_cast<std::int32_t>(foot.tiles.size()) / width;
    enum : std::uint8_t { kNear, kUnseen, kSmall, kFar };
    std::vector<std::uint8_t> part(foot.tiles.size(), kNear);
    const auto part_at = [&](std::int32_t x, std::int32_t y) -> std::uint8_t {
        const std::int32_t i = x - foot.origin.x;
        const std::int32_t j = y - foot.origin.y;
        return i < 0 || j < 0 || i >= width || j >= height
                   ? std::uint8_t{kNear}
                   : part[static_cast<std::size_t>(j) * static_cast<std::size_t>(width) + static_cast<std::size_t>(i)];
    };
    const auto place_of = [&](std::size_t i) {
        return TilePos{foot.origin.x + static_cast<std::int32_t>(i) % width,
                       foot.origin.y + static_cast<std::int32_t>(i) / width};
    };
    for (std::size_t i = 0; i < part.size(); ++i) {
        const TilePos t = place_of(i);
        if (foot.tiles[i] == FootMap::no_way() && ground(t.x, t.y) &&
            std::ranges::any_of(markets,
                                [&](const TilePos& m) { return tile_distance(m.x - t.x, m.y - t.y) <= around; })) {
            part[i] = kUnseen;
        }
    }
    bool any = false;
    for (std::size_t i = 0; i < part.size(); ++i) {
        if (part[i] != kUnseen) {
            continue;
        }
        const TilePos here = place_of(i);
        const FootMap behind = foot_map(p, {&here, 1});
        std::uint32_t room = 0;
        for (std::size_t k = 0; k < behind.tiles.size(); ++k) {
            room += behind.tiles[k] != FootMap::no_way() &&
                            of_use(behind.origin.x + static_cast<std::int32_t>(k) % behind.width,
                                   behind.origin.y + static_cast<std::int32_t>(k) / behind.width)
                        ? 1U
                        : 0U;
        }
        const std::uint8_t mark = room >= kGrowLand ? kFar : kSmall;
        any = any || mark == kFar;
        for (std::size_t k = i; k < part.size(); ++k) {
            const TilePos t = place_of(k);
            if (part[k] == kUnseen && behind.at(t.x, t.y) != FootMap::no_way()) {
                part[k] = mark;
            }
        }
    }
    if (!any) {
        return false;
    }
    // One market at a time: a city seldom holds the tools for two, and the second waits for the
    // next survey as the first does (CityPlan::crossing).
    if (!crossing_affordable(p)) {
        if (CityPlan* r = current_plan(p); r != nullptr && !r->crossing) {
            r->crossing = true;
            log(p, "range: city %u/%u waits for the means to cross it", p.island, p.city);
        }
        return false;
    }

    // Where the new part's first roads start beside a market at (x0, y0), and the way out from it.
    struct Start {
        TilePos at{};
        std::uint8_t out = 0;
        std::int32_t right = 0;  // the runs as road_three() takes them, the way out last
        std::int32_t left = 0;
        std::int32_t back = 0;
    };
    const auto start_of = [&](std::int32_t x0, std::int32_t y0, std::int32_t w, std::int32_t h) {
        std::optional<Start> best;
        std::int32_t most = block - 1;  // fewer tiles open no site (road_three)
        for (std::uint8_t out = 0; out < kStep.size(); ++out) {
            const auto& d = kStep[out];
            Start s;
            s.at = {d[0] == 0  ? x0 + w / 2
                    : d[0] > 0 ? x0 + w
                               : x0 - 1,
                    d[1] == 0  ? y0 + h / 2
                    : d[1] > 0 ? y0 + h
                               : y0 - 1};
            s.out = out;
            if (part_at(s.at.x, s.at.y) != kFar) {
                continue;
            }
            const auto run = [&](unsigned dir) {
                return std::min(block, free_run(p.island, p.city, s.at.x, s.at.y, static_cast<std::uint8_t>(dir & 3U)));
            };
            s.right = run(out + 3U);
            s.left = run(out + 1U);
            s.back = run(out);
            if (const std::int32_t sum = s.right + s.left + s.back; sum > most) {
                most = sum;
                best = s;
            }
        }
        return best;
    };
    const auto all_far = [&](std::int32_t x0, std::int32_t y0, std::int32_t w, std::int32_t h) {
        for (std::int32_t y = y0; y < y0 + h; ++y) {
            for (std::int32_t x = x0; x < x0 + w; ++x) {
                if (part_at(x, y) != kFar) {
                    return false;
                }
            }
        }
        return true;
    };
    // Whether `in` holds for a whole edge of the rectangle, as the build rules want it of the city.
    const auto full_edge = [&](std::int32_t x0, std::int32_t y0, std::int32_t w, std::int32_t h, const auto& in) {
        const auto line = [&](std::int32_t x, std::int32_t y, std::int32_t n, bool across) {
            for (std::int32_t k = 0; k < n; ++k) {
                if (!in(across ? x + k : x, across ? y : y + k)) {
                    return false;
                }
            }
            return true;
        };
        return line(x0, y0, w, true) || line(x0, y0 + h - 1, w, true) || line(x0, y0, h, false) ||
               line(x0 + w - 1, y0, h, false);
    };
    // The land behind the range a market at (x0, y0) adds to the city.
    const auto gain_of = [&](const Catchment& area) {
        std::int32_t gain = 0;
        const std::int32_t r = market->radius;
        for (std::int32_t y = area.centre.y - r; y <= area.centre.y + area.parity_y + r; ++y) {
            for (std::int32_t x = area.centre.x - r; x <= area.centre.x + area.parity_x + r; ++x) {
                gain += part_at(x, y) == kFar && in_circle(area, x, y) && !own(x, y) ? 1 : 0;
            }
        }
        return gain;
    };
    const auto area_of = [&](std::int32_t x0, std::int32_t y0, std::int32_t w) {
        return catchment_of(*market, w == bw ? 0 : 1, {x0, y0});
    };

    // On the far side: a market on the land the city holds there already.
    const auto land_across = [&] {
        std::int32_t best = 0;
        Site site;
        std::optional<Start> start;
        for (std::size_t i = 0; i < part.size(); ++i) {
            if (part[i] != kFar) {
                continue;
            }
            const TilePos t = place_of(i);
            for (const auto& [w, h] : shapes) {
                if (!all_far(t.x, t.y, w, h) || !full_edge(t.x, t.y, w, h, own)) {
                    continue;
                }
                const std::int32_t gain = gain_of(area_of(t.x, t.y, w));
                if (gain <= best || !can_place(p, *market, t.x, t.y, w, h)) {
                    continue;
                }
                if (const auto s = start_of(t.x, t.y, w, h)) {
                    best = gain;
                    site.x0 = t.x;
                    site.y0 = t.y;
                    site.x1 = t.x + w - 1;
                    site.y1 = t.y + h - 1;
                    start = s;
                }
            }
        }
        if (!start ||
            build(p, {BuildItem{market->id, site.x0, site.y0, static_cast<std::uint8_t>(site.w() == bw ? 0 : 1), 0}},
                  false) == 0) {
            return false;
        }
        slot_built(p, kSlotMarket);
        const std::int32_t placed =
            road_three(p, start->at.x, start->at.y, static_cast<std::uint8_t>((start->out + 2U) & 3U), start->right,
                       start->left, start->back, true);
        push(p, kLayout, true);
        log(p, "range: city %u/%u crosses to %d,%d, %d tiles of new land, %d road tiles", p.island, p.city, site.x0,
            site.y0, best, placed);
        return true;
    };
    if (land_across()) {
        return true;
    }

    // At the foot of the range: a market whose circle takes a site for the next one behind it.
    // How many tiles behind the range lie in a rectangle, to pass over the sites far from any.
    std::vector<std::int32_t> sums((static_cast<std::size_t>(width) + 1) * (static_cast<std::size_t>(height) + 1), 0);
    const auto sum_at = [&](std::int32_t i, std::int32_t j) -> std::int32_t& {
        return sums[static_cast<std::size_t>(std::clamp(j, 0, height)) * (static_cast<std::size_t>(width) + 1) +
                    static_cast<std::size_t>(std::clamp(i, 0, width))];
    };
    for (std::int32_t j = 0; j < height; ++j) {
        for (std::int32_t i = 0; i < width; ++i) {
            sum_at(i + 1, j + 1) = sum_at(i, j + 1) + sum_at(i + 1, j) - sum_at(i, j) +
                                   (part_at(foot.origin.x + i, foot.origin.y + j) == kFar ? 1 : 0);
        }
    }
    const auto reaches = [&](const Catchment& area) {
        const std::int32_t r = market->radius;
        const std::int32_t i0 = area.centre.x - r - foot.origin.x;
        const std::int32_t j0 = area.centre.y - r - foot.origin.y;
        const std::int32_t i1 = area.centre.x + area.parity_x + r + 1 - foot.origin.x;
        const std::int32_t j1 = area.centre.y + area.parity_y + r + 1 - foot.origin.y;
        return sum_at(i1, j1) - sum_at(i0, j1) - sum_at(i1, j0) + sum_at(i0, j0) >= bw * bh;
    };
    const auto next_site = [&](const Catchment& area) {
        const auto in = [&](std::int32_t x, std::int32_t y) { return in_circle(area, x, y); };
        const std::int32_t r = market->radius;
        for (std::int32_t y = area.centre.y - r - bw; y <= area.centre.y + area.parity_y + r; ++y) {
            for (std::int32_t x = area.centre.x - r - bw; x <= area.centre.x + area.parity_x + r; ++x) {
                for (const auto& [w, h] : shapes) {
                    // A place the city holds already was no site above.
                    if (part_at(x, y) == kFar && all_far(x, y, w, h) && full_edge(x, y, w, h, in) &&
                        !full_edge(x, y, w, h, own) && start_of(x, y, w, h)) {
                        return true;
                    }
                }
            }
        }
        return false;
    };
    std::int32_t best = 0;
    std::int32_t best_end = -1;
    Site site;
    GroundWalk walk;
    const bool walked = walk_ground(p, walk, [&](std::int32_t i, std::int32_t x, std::int32_t y) {
        for (const auto& [w, h] : shapes) {
            for (const auto& [x0, y0] : sites_beside(x, y, w, h)) {
                const Catchment area = area_of(x0, y0, w);
                if (!reaches(area)) {
                    continue;
                }
                const std::int32_t gain = gain_of(area);
                if (gain <= best || !can_place(p, *market, x0, y0, w, h) || walk.crosses(i, x0, y0, w, h) ||
                    !next_site(area)) {
                    continue;
                }
                best = gain;
                best_end = i;
                site.x0 = x0;
                site.y0 = y0;
                site.x1 = x0 + w - 1;
                site.y1 = y0 + h - 1;
            }
        }
    });
    if (!walked || best_end < 0) {
        return false;
    }
    BuildOrder order;
    order.player = p.player;
    order.island = p.island;
    order.orient_to_road = false;
    order.items = walk.road_to(best_end);
    order.items.push_back(
        BuildItem{market->id, site.x0, site.y0, static_cast<std::uint8_t>(site.w() == bw ? 0 : 1), 0});
    const std::size_t want = order.items.size();
    const auto plan = plan_build(m_world, m_buildings, order);
    if (plan.city != p.city || plan.placed != want || build(p, std::move(order.items), false) != want) {
        return false;
    }
    slot_built(p, kSlotMarket);
    push(p, kLayout, true);
    log(p, "range: city %u/%u builds a market at %d,%d to reach %d tiles behind it", p.island, p.city, site.x0, site.y0,
        best);
    if (!crossing_affordable(p)) {
        if (CityPlan* r = current_plan(p)) {
            r->crossing = true;
        }
        return true;
    }
    (void)land_across();
    return true;
}

bool Engine::claim_by_path(AiPlayer& p, std::int32_t target_x, std::int32_t target_y, const FootMap* foot) {
    // Open1602: a market at the edge of the city's land towards (target_x, target_y), with a road
    // to it over the city's open ground from any of its roads (up to kClaimPath tiles). The search
    // along the road runs found no site for it in nine of ten tries: the runs end in the built-up
    // town, away from the open land.
    const assets::BuildingType* b = by_id(id::kMarket);
    if (b == nullptr) {
        return false;
    }
    std::int32_t start = market_distance(p, target_x, target_y);
    if (foot != nullptr) {
        start = FootMap::no_way();
        for (const TilePos& m : market_middles(p)) {
            start = std::min(start, foot->at(m.x, m.y));
        }
        if (start == FootMap::no_way()) {
            return false;
        }
    }
    std::int32_t best = start - kClaimStep;
    std::int32_t best_end = -1;
    std::array<std::int32_t, 4> site{};
    const auto bw = static_cast<std::int32_t>(b->size_x);
    const auto bh = static_cast<std::int32_t>(b->size_y);
    GroundWalk walk;
    const bool walked = walk_ground(p, walk, [&](std::int32_t i, std::int32_t x, std::int32_t y) {
        // Market sites beside this tile, both ways round.
        for (const auto& [w, h] : {std::pair{bw, bh}, std::pair{bh, bw}}) {
            for (const auto& [x0, y0] : sites_beside(x, y, w, h)) {
                const std::int32_t d = foot != nullptr ? foot->at(x0 + w / 2, y0 + h / 2)
                                                       : tile_distance(x0 + w / 2 - target_x, y0 + h / 2 - target_y);
                if (d >= best || !can_place(p, *b, x0, y0, w, h) || walk.crosses(i, x0, y0, w, h)) {
                    continue;
                }
                best = d;
                best_end = i;
                site = {x0, y0, w, h};
            }
        }
    });
    if (!walked || best_end < 0) {
        return false;
    }
    std::vector<BuildItem> road = walk.road_to(best_end);
    const std::size_t want = road.size();
    if (want != 0 && build(p, std::move(road), false) != want) {
        log(p, "fields: road to the market site at %d,%d not built", site[0], site[1]);
        return false;
    }
    const std::uint8_t rotation = site[2] == bw ? 0 : 1;
    if (build(p, {BuildItem{b->id, site[0], site[1], rotation, 0}}, false) == 0) {
        log(p, "fields: market at %d,%d not built", site[0], site[1]);
        return false;
    }
    slot_built(p, kSlotMarket);
    log(p, "fields: market at %d,%d with %zu road tiles, %d from the open land at %d,%d (was %d)", site[0], site[1],
        want, best, target_x, target_y, start);
    push(p, kLayout, true);
    return true;
}

bool Engine::farm_by_path(AiPlayer& p, const assets::BuildingType& b, bool grain) {
    // Open1602: a hungry rival's pasture or grain farm away from its roads, where none beside them
    // scores: a site beside a road over the city's open ground from any of its roads (up to
    // kClaimPath tiles, as claim_by_path), scored as along the roads, with the road it brings. The
    // road is built here; task_farm builds the farm at p.search's best site. At the food gap of
    // ten hungry home cities a player found dozens of sites each with fields and a market in reach
    // and no farm within three rings, most of them off the roads (the search's only ground).
    const bool improved = !classic();
    const TownZone* zone = improved && town_zone(p).valid ? &town_zone(p) : nullptr;
    const std::int32_t margin = improved ? town_style_of(p).field_margin : 0;
    const FarmRule rule = farm_rule(grain);
    const auto w = static_cast<std::int32_t>(b.size_x);
    const auto h = static_cast<std::int32_t>(b.size_y);
    std::int32_t best = 0;
    std::int32_t best_end = -1;
    Site site;
    GroundWalk walk;
    const bool walked = walk_ground(p, walk, [&](std::int32_t i, std::int32_t x, std::int32_t y) {
        // Beside the roads the search along them looked already; here only beside the new road.
        if (walk.dist[static_cast<std::size_t>(i)] == 0) {
            return;
        }
        for (const auto& [x0, y0] : sites_beside(x, y, w, h)) {
            if (!can_place(p, b, x0, y0, w, h) || walk.crosses(i, x0, y0, w, h)) {
                continue;
            }
            Site c;
            c.x0 = x0;
            c.y0 = y0;
            c.x1 = x0 + w - 1;
            c.y1 = y0 + h - 1;
            Acc acc;
            rings(p, RingFilter::Own, c.x0, c.y0, c.x1, c.y1, rule.rings,
                  [&](const Tile& t, std::int32_t, std::int32_t, std::int32_t d) {
                      if (grain) {
                          grain_tile(acc, t, d, improved);
                      } else {
                          farm_tile(acc, t, d, b.ware, improved);
                      }
                  });
            const std::int32_t score = outside_zone(zone, margin, c, away_from_town(acc.score, acc.extra));
            if (acc.count >= rule.fields && acc.market && score > best &&
                (!rivals() || cart_reaches(p, c.x0, c.y0, c.x1, c.y1, walk.road_to(i))) &&
                farm_room(p, b, c.x0, c.y0, c.x1, c.y1)) {
                best = score;
                best_end = i;
                site = c;
            }
        }
    });
    if (!walked || best_end < 0) {
        return false;
    }
    std::vector<BuildItem> road = walk.road_to(best_end);
    const std::size_t want = road.size();
    if (build(p, std::move(road), false) != want) {
        log(p, "fields: road to the farm site at %d,%d not built", site.x0, site.y0);
        return false;
    }
    Search& s = p.search;
    s.best = best;
    s.best_x0 = site.x0;
    s.best_y0 = site.y0;
    s.best_x1 = site.x1;
    s.best_y1 = site.y1;
    s.stub_x = -1;
    s.stub_y = -1;
    log(p, "fields: farm %u at %d,%d with %zu road tiles (score %d)", b.id, site.x0, site.y0, want, best);
    return true;
}

bool Engine::mine_path(AiPlayer& p, std::uint8_t w, std::vector<BuildItem>& road, std::span<const Catchment> circles) {
    // Open1602: when no straight road reaches a slope (search_mine, search_mine_wide), the
    // shortest way over the city's open ground from any of its roads to a slope with the deposit's
    // rock behind it, up to kMinePath tiles; the road along it goes to `road`, the slope and the
    // mine's building to the search as search_mine would leave them.
    constexpr std::int32_t kMinePath = 24;
    const IslandMap& map = m_world.islands()[p.island].map;
    const auto width = static_cast<std::int32_t>(map.width());
    const auto height = static_cast<std::int32_t>(map.height());
    if (width <= 0 || height <= 0) {
        return false;
    }
    std::vector<std::int32_t> prev(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), -2);
    std::vector<std::int32_t> dist(prev.size(), 0);
    std::vector<std::int32_t> queue;
    for (std::int32_t y = 0; y < height; ++y) {
        for (std::int32_t x = 0; x < width; ++x) {
            const Tile t = tile(p.island, x, y);
            if (t.city == p.city && (t.kind == kind::kRoad || t.kind == kind::kBridge)) {
                prev[static_cast<std::size_t>(y * width + x)] = -1;
                queue.push_back(y * width + x);
            }
        }
    }
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const std::int32_t i = queue[head];
        if (dist[static_cast<std::size_t>(i)] >= kMinePath) {
            continue;
        }
        const std::int32_t x = i % width;
        const std::int32_t y = i / width;
        for (std::uint8_t dir = 0; dir < 4; ++dir) {
            const std::int32_t nx = x + kStep[dir][0];
            const std::int32_t ny = y + kStep[dir][1];
            const Tile t = tile(p.island, nx, ny);
            if (!t.valid() || t.city != p.city) {
                continue;
            }
            std::int32_t ox = 0;
            std::int32_t oy = 0;
            if (t.kind == kind::kSlope) {
                if (mountain_walk(p, nx, ny, dir, w, &ox, &oy, 1, true, false) != 0) {
                    continue;
                }
                if (const assets::BuildingType* quarry = by_id(p.search.building);
                    quarry != nullptr && !masons_reach(circles, *quarry, ox, oy)) {
                    continue;
                }
                // Found: bind the deposit as search_mine does, and lay the road back to the roads.
                mountain_walk(p, nx, ny, dir, w, &ox, &oy, 1, true, true);
                for (std::int32_t k = i; prev[static_cast<std::size_t>(k)] != -1;
                     k = prev[static_cast<std::size_t>(k)]) {
                    road.push_back(BuildItem{id::kRoadDirt, k % width, k / width, 0, 0});
                }
                std::reverse(road.begin(), road.end());
                Search& s = p.search;
                s.best = 1;
                s.best_x1 = ox;
                s.best_y1 = oy;
                s.rotation = dir;
                s.extra = 0;
                return true;
            }
            const auto n = static_cast<std::size_t>(ny * width + nx);
            if (prev[n] != -2 || !(t.kind == kind::kGround || t.kind == kind::kForest || t.kind == kind::kRuin)) {
                continue;
            }
            prev[n] = i;
            dist[n] = dist[static_cast<std::size_t>(i)] + 1;
            queue.push_back(ny * width + nx);
        }
    }
    return false;
}

bool Engine::join_path(AiPlayer& p, std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h,
                       std::vector<BuildItem>& road, bool piers) {
    constexpr std::int32_t kJoinPath = 24;
    road.clear();
    const IslandMap& map = m_world.islands()[p.island].map;
    // Only the land a way can use: it ends beside the building, so it and any other way that meets it
    // start within twice kJoinPath tiles of there. On a giant island the whole map takes far longer.
    constexpr std::int32_t kAround = 2 * kJoinPath + 1;
    const std::int32_t left = std::max(x - kAround, 0);
    const std::int32_t top = std::max(y - kAround, 0);
    const std::int32_t width = std::min(x + w + kAround, static_cast<std::int32_t>(map.width())) - left;
    const std::int32_t height = std::min(y + h + kAround, static_cast<std::int32_t>(map.height())) - top;
    if (width <= 0 || height <= 0 || w <= 0 || h <= 0) {
        return false;
    }
    const auto own_road = [&](std::int32_t tx, std::int32_t ty) {
        const Tile t = tile(p.island, tx, ty);
        return t.valid() && t.city == p.city &&
               (t.kind == kind::kRoad || t.kind == kind::kBridge || (piers && t.kind == kind::kPier));
    };
    // A pier goes where the build rules place one; it faces the side the sea lies on.
    const assets::BuildingType* pier = piers ? by_id(id::kPier) : nullptr;
    const assets::BuildingType* dirt = by_id(id::kRoadDirt);
    const auto pier_fits = [&](std::int32_t tx, std::int32_t ty) {
        return pier != nullptr && can_place(p, *pier, tx, ty, 1, 1);
    };
    const auto sea_side = [&](std::int32_t tx, std::int32_t ty) {
        for (std::uint8_t dir = 0; dir < kStep.size(); ++dir) {
            const Tile o = tile(p.island, tx + kStep[dir][0], ty + kStep[dir][1]);
            if (o.valid() && (o.kind == kind::kSea || o.kind == kind::kSurf || o.kind == kind::kSurfCorner)) {
                return dir;
            }
        }
        return std::uint8_t{0};
    };
    // The tiles beside the building (not its corners), where a road reaches its door.
    const auto beside = [&](std::int32_t tx, std::int32_t ty) {
        const bool row = tx >= x && tx < x + w && (ty == y - 1 || ty == y + h);
        const bool column = ty >= y && ty < y + h && (tx == x - 1 || tx == x + w);
        return row || column;
    };
    for (std::int32_t i = 0; i < w; ++i) {
        if (own_road(x + i, y - 1) || own_road(x + i, y + h)) {
            return true;
        }
    }
    for (std::int32_t j = 0; j < h; ++j) {
        if (own_road(x - 1, y + j) || own_road(x + w, y + j)) {
            return true;
        }
    }
    // The cheapest way by the build costs of road and pier, the shorter one of two as cheap; with
    // road alone (all tiles cost the same) this is the breadth-first search, ties in its order.
    const std::int64_t road_cost = dirt != nullptr ? dirt->build_cost.money : 0;
    const std::int64_t pier_cost = pier != nullptr ? pier->build_cost.money : 0;
    struct Step {
        std::int64_t cost;
        std::int32_t tiles;
        std::int64_t seq;
        std::int32_t at;
        bool operator>(const Step& o) const { return std::tie(cost, tiles, seq) > std::tie(o.cost, o.tiles, o.seq); }
    };
    const std::size_t cells = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    std::vector<std::int32_t> prev(cells, -2);
    std::vector<std::int64_t> cost(cells, 0);
    std::vector<std::int32_t> dist(cells, 0);
    std::vector<std::uint8_t> on_pier(cells, 0);
    std::vector<std::uint8_t> done(cells, 0);
    std::priority_queue<Step, std::vector<Step>, std::greater<>> queue;
    std::int64_t seq = 0;
    for (std::int32_t ty = 0; ty < height; ++ty) {
        for (std::int32_t tx = 0; tx < width; ++tx) {
            if (own_road(left + tx, top + ty)) {
                prev[static_cast<std::size_t>(ty * width + tx)] = -1;
                queue.push(Step{0, 0, seq++, ty * width + tx});
            }
        }
    }
    while (!queue.empty()) {
        const Step at = queue.top();
        queue.pop();
        const auto i = static_cast<std::size_t>(at.at);
        if (done[i] != 0) {
            continue;
        }
        done[i] = 1;
        if (prev[i] != -1 && beside(left + at.at % width, top + at.at / width)) {
            for (auto k = at.at; prev[static_cast<std::size_t>(k)] != -1; k = prev[static_cast<std::size_t>(k)]) {
                const std::int32_t kx = left + k % width;
                const std::int32_t ky = top + k / width;
                road.push_back(on_pier[static_cast<std::size_t>(k)] != 0
                                   ? BuildItem{id::kPier, kx, ky, sea_side(kx, ky), 0}
                                   : BuildItem{id::kRoadDirt, kx, ky, 0, 0});
            }
            std::reverse(road.begin(), road.end());
            return true;
        }
        if (at.tiles >= kJoinPath) {
            continue;
        }
        for (std::uint8_t dir = 0; dir < kStep.size(); ++dir) {
            const std::int32_t nx = at.at % width + kStep[dir][0];
            const std::int32_t ny = at.at / width + kStep[dir][1];
            if (nx < 0 || ny < 0 || nx >= width || ny >= height) {
                continue;
            }
            const auto n = static_cast<std::size_t>(ny * width + nx);
            const Tile t = tile(p.island, left + nx, top + ny);
            if (prev[n] == -1 || done[n] != 0 || !t.valid() || t.city != p.city) {
                continue;
            }
            const bool land = t.kind == kind::kGround || t.kind == kind::kForest || t.kind == kind::kRuin;
            if (!land && !(piers && pier_fits(left + nx, top + ny))) {
                continue;
            }
            const std::int64_t c = at.cost + (land ? road_cost : pier_cost);
            const std::int32_t tiles = at.tiles + 1;
            if (prev[n] != -2 && std::tie(c, tiles) >= std::tie(cost[n], dist[n])) {
                continue;
            }
            prev[n] = at.at;
            cost[n] = c;
            dist[n] = tiles;
            on_pier[n] = land ? 0 : 1;
            queue.push(Step{c, tiles, seq++, ny * width + nx});
        }
    }
    return false;
}

bool Engine::join_roads(AiPlayer& p, std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) {
    std::vector<BuildItem> road;
    if (!join_path(p, x, y, w, h, road)) {
        log(p, "no road reaches the building at %d,%d", x, y);
        return false;
    }
    if (road.empty()) {
        return true;
    }
    const std::size_t want = road.size();
    const std::size_t placed = build(p, std::move(road), false);
    log(p, "road of %zu tiles to the building at %d,%d: %zu placed", want, x, y, placed);
    return placed == want;
}

bool Engine::search_mine(AiPlayer& p, std::uint8_t w) {
    // One road tile per call from the start of the runs; the first mountain reached
    // within seven tiles ends the search.
    Search& s = p.search;
    // Open1602 (F3r): an improved computer's quarry only where a stonemason fetches its stone.
    std::optional<std::vector<Catchment>> circles;
    const auto reached = [&](std::int32_t x, std::int32_t y) {
        if (!circles) {
            circles = quarry_circles(p, w);
        }
        const assets::BuildingType* quarry = by_id(s.building);
        return quarry == nullptr || masons_reach(*circles, *quarry, x, y);
    };
    // Open1602 (issue 950): an improved computer's quarry takes an ore mountain only after every
    // other mountain, so the walk from the runs leaves it to the wide search, which ranks it last.
    const auto ore_quarry = [&](std::int32_t x, std::int32_t y, std::uint8_t dir) {
        return w == ware::kStone && !classic() && ore_mountain(p, x + kStep[dir][0], y + kStep[dir][1]);
    };
    for (std::int32_t k = 0; k < 4; ++k) {
        if (s.segment >= static_cast<std::int32_t>(p.segments.size())) {
            return classic() || search_mine_wide(p, w);
        }
        const Segment& g = p.segments[static_cast<std::size_t>(s.segment)];
        for (const std::uint8_t dir :
             {static_cast<std::uint8_t>((g.dir + 2U) & 3U), static_cast<std::uint8_t>((g.dir + 1U) & 3U),
              static_cast<std::uint8_t>((g.dir + 3U) & 3U)}) {
            std::int32_t ox = 0;
            std::int32_t oy = 0;
            const std::int32_t steps = mountain_walk(p, s.x + kStep[dir][0], s.y + kStep[dir][1], dir, w, &ox, &oy);
            if (steps >= 0 && steps < 8 && reached(ox, oy) && !ore_quarry(ox, oy, dir)) {
                s.best = (8 - steps) * 16;
                s.best_x0 = s.x;
                s.best_y0 = s.y;
                s.best_x1 = ox;
                s.best_y1 = oy;
                s.rotation = dir;
                s.extra = steps;
                return true;
            }
        }
        // Forwards along the run.
        if (s.remaining <= 0) {
            ++s.segment;
            if (s.segment < static_cast<std::int32_t>(p.segments.size())) {
                const Segment& n = p.segments[static_cast<std::size_t>(s.segment)];
                s.x = n.x0;
                s.y = n.y0;
                s.remaining = n.length;
            }
        } else {
            --s.remaining;
            s.x += g.dx;
            s.y += g.dy;
        }
    }
    return false;
}

bool Engine::search_mine_wide(AiPlayer& p, std::uint8_t w) {
    // Open1602 (S-099): the original only walks from the road runs and only up to seven tiles, so a
    // market in front of the hill or a river at its foot leaves many cities without a quarry (and
    // therefore without bricks) for good. When that walk found nothing, every road tile of the city
    // is tried in all four directions with up to twelve tiles of new road; the shortest road wins,
    // the first in row order among equals.
    //
    // A few rows per step (TB-15): `phase` is the next row and `extra` the steps of the best road
    // so far (`best` > 0 once there is one). The deposit is only bound once the scan is done.
    Search& s = p.search;
    const IslandMap& map = m_world.islands()[p.island].map;
    const std::int32_t height = static_cast<std::int32_t>(map.height());
    const std::int32_t end = std::min(height, s.phase + kMineRows);
    std::optional<std::vector<Catchment>> circles;
    const auto reached = [&](std::int32_t x, std::int32_t y) {
        if (!circles) {
            circles = quarry_circles(p, w);
        }
        const assets::BuildingType* quarry = by_id(s.building);
        return quarry == nullptr || masons_reach(*circles, *quarry, x, y);
    };
    for (std::int32_t y = s.phase; y < end; ++y) {
        for (std::int32_t x = 0; x < static_cast<std::int32_t>(map.width()); ++x) {
            const Tile t = tile(p.island, x, y);
            if (t.city != p.city || (t.kind != kind::kRoad && t.kind != kind::kBridge)) {
                continue;
            }
            for (std::uint8_t dir = 0; dir < 4; ++dir) {
                std::int32_t ox = 0;
                std::int32_t oy = 0;
                const std::int32_t steps =
                    mountain_walk(p, x + kStep[dir][0], y + kStep[dir][1], dir, w, &ox, &oy, 13, true, false);
                if (steps < 0) {
                    continue;
                }
                // Open1602 (issue 950): a quarry's slope on an ore mountain ranks below any other
                // (scores 1 to 7 against 8 and more), the shortest road first among those.
                const bool ore =
                    w == ware::kStone && !classic() && ore_mountain(p, ox + kStep[dir][0], oy + kStep[dir][1]);
                const std::int32_t road = 14 - steps;
                const std::int32_t score = std::max(1, ore ? road >> 1 : road * 8);  // halved: 1 to 7
                if (score > s.best && reached(ox, oy)) {
                    s.best = score;
                    s.best_x0 = x;
                    s.best_y0 = y;
                    s.best_x1 = ox;
                    s.best_y1 = oy;
                    s.rotation = dir;
                    s.extra = steps;
                }
            }
        }
    }
    s.phase = end;
    if (end < height) {
        return false;
    }
    if (s.best > 0) {
        // The world may have changed since the row was scanned: walk once more and bind the deposit.
        const auto dir = static_cast<std::uint8_t>(s.rotation & 3);
        std::int32_t ox = 0;
        std::int32_t oy = 0;
        const std::int32_t steps =
            mountain_walk(p, s.best_x0 + kStep[dir][0], s.best_y0 + kStep[dir][1], dir, w, &ox, &oy, 13, true);
        if (steps < 0 || !reached(ox, oy)) {
            s.best = 0;
        } else {
            s.best = std::max<std::int32_t>(1, (14 - steps) * 8);
            s.best_x1 = ox;
            s.best_y1 = oy;
            s.extra = steps;
        }
    }
    return true;
}

}  // namespace o1602::sim::ai
