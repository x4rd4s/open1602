// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/sim/vision.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <optional>
#include <string>
#include <utility>

#include "o1602/assets/game_data.hpp"
#include "o1602/sim/balance.hpp"
#include "o1602/sim/game_data.hpp"
#include "o1602/sim/target.hpp"

namespace o1602::sim {

namespace {

annokit::core::Error damaged(const std::string& what) {
    return annokit::core::make_error(annokit::core::ErrorCode::InvalidFormat, "VISN: " + what);
}

/// The bits as runs of equal bits, the first one of zeros (0 long when the first bit is set).
void write_runs(annokit::core::ByteWriter& out, const std::vector<std::uint64_t>& bits, std::size_t tiles) {
    std::vector<std::uint32_t> runs;
    bool value = false;
    std::size_t start = 0;
    for (std::size_t i = 0; i < tiles;) {
        // The bits from i on in this word, those of the run as zeros.
        const std::uint64_t rest = (value ? ~bits[i / 64] : bits[i / 64]) >> (i % 64);
        if (rest == 0) {
            i = (i / 64 + 1) * 64;
            continue;
        }
        i += static_cast<std::size_t>(std::countr_zero(rest));
        if (i >= tiles) {
            break;
        }
        runs.push_back(static_cast<std::uint32_t>(i - start));
        value = !value;
        start = i;
    }
    runs.push_back(static_cast<std::uint32_t>(tiles - start));
    out.u32(static_cast<std::uint32_t>(runs.size()));
    out.u32s(runs);
}

bool read_runs(annokit::core::ByteReader& in, std::vector<std::uint64_t>& bits, std::size_t tiles) {
    const auto count = in.u32();
    if (!count || *count == 0 || *count > tiles + 1 || !in.has(std::size_t{*count} * 4)) {
        return false;
    }
    bits.assign((tiles + 63) / 64, 0);
    std::size_t i = 0;
    for (std::uint32_t r = 0; r < *count; ++r) {
        const auto run = in.u32();
        if (!run || *run > tiles - i) {
            return false;
        }
        if (r % 2 == 1) {
            for (std::size_t k = i; k < i + *run; ++k) {
                bits[k / 64] |= std::uint64_t{1} << (k % 64);
            }
        }
        i += *run;
    }
    return i == tiles;
}

/// A tile as savegames keep it: the building and its part, not the sprite.
void write_cell(annokit::core::ByteWriter& out, const MapCell& c, const assets::BuildingTable& buildings) {
    const assets::BuildingType* b = c.empty() ? nullptr : buildings.by_sprite(c.sprite);
    out.u32(b != nullptr ? b->id : 0);
    out.u16(b != nullptr ? static_cast<std::uint16_t>(c.sprite - b->gfx) : 0);
    out.u8(c.rotation);
    out.u8(c.anim_phase);
    out.u8(c.owner);
    out.u8(c.city);
    out.u8(c.random);
}

bool read_cell(annokit::core::ByteReader& in, MapCell& c, const assets::BuildingTable& buildings, std::size_t players) {
    const auto id = in.u32();
    const auto sub = in.u16();
    const auto rotation = in.u8();
    const auto anim = in.u8();
    const auto owner = in.u8();
    const auto city = in.u8();
    const auto random = in.u8();
    if (!id || !sub || !rotation || !anim || !owner || !city || !random || *rotation > 3 || *anim > 15 ||
        (*owner != kNoPlayer && *owner >= players)) {
        return false;
    }
    c = MapCell{};
    if (*id != 0) {
        const assets::BuildingType* b = buildings.by_id(*id);
        if (b == nullptr || *sub >= b->tile_count()) {
            return false;  // the game's data changed, or the part lies outside the building
        }
        c.sprite = static_cast<std::uint16_t>(b->gfx + *sub);
    }
    c.rotation = *rotation;
    c.anim_phase = *anim;
    c.owner = *owner;
    c.city = *city;
    c.random = *random;
    return true;
}

bool same_cell(const MapCell& a, const MapCell& b) noexcept {
    return a.sprite == b.sprite && a.rotation == b.rotation && a.anim_phase == b.anim_phase && a.owner == b.owner &&
           a.city == b.city && a.random == b.random;
}

std::vector<MapCell> top_cells(const IslandMap& map) {
    std::vector<MapCell> cells;
    cells.reserve(std::size_t{map.width()} * map.height());
    for (std::uint32_t ly = 0; ly < map.height(); ++ly) {
        for (std::uint32_t lx = 0; lx < map.width(); ++lx) {
            cells.push_back(map.top(lx, ly));
        }
    }
    return cells;
}

}  // namespace

std::uint32_t ship_vision(const Balance& balance, const Ship& ship, const assets::FigureTable* figures) noexcept {
    std::optional<std::uint8_t> type;
    if (figures != nullptr) {
        type = figures->ship_type_of(ship.figure);
    } else if (const auto it = std::find(assets::figure::kShips.begin(), assets::figure::kShips.end(), ship.figure);
               it != assets::figure::kShips.end()) {
        type = static_cast<std::uint8_t>(it - assets::figure::kShips.begin());
    }
    switch (type.value_or(1)) {
        case 0:
            return balance.vision_small_merchant;
        case 2:
            return balance.vision_small_warship;
        case 3:
            return balance.vision_large_warship;
        default:
            return balance.vision_ship;
    }
}

void Vision::reset(const World& world, MapVisibility mode, bool crops_known, const assets::FigureTable* figures,
                   const assets::BuildingTable* buildings) {
    m_mode = mode;
    m_crops_known = crops_known;
    m_width = world.width();
    m_height = world.height();
    m_layers.clear();
    m_last.clear();
    m_check_all = false;
    m_unowned.clear();
    m_shore.clear();
    if (!active()) {
        return;
    }
    map_shores(world, buildings);
    const std::size_t words = (std::size_t{m_width} * m_height + 63) / 64;
    m_layers.resize(world.players().size());
    for (std::size_t p = 0; p < m_layers.size(); ++p) {
        if (world.players()[p].role == PlayerRole::Human) {
            const bool all = mode == MapVisibility::MapFog;  // the whole map explored from the start
            m_layers[p].explored.assign(words, all ? ~std::uint64_t{0} : 0);
            m_layers[p].visible.assign(words, 0);
            m_layers[p].known.resize(world.islands().size());
            for (std::size_t i = 0; i < world.islands().size(); ++i) {
                m_layers[p].known[i] = all || world.islands()[i].discovered_by(static_cast<PlayerId>(p));
            }
        }
    }
    update(world, figures, buildings);
}

void Vision::learn(const World& world, Layer& layer, const std::vector<PlayerId>& party,
                   std::vector<bool>& rows) const {
    const std::size_t n = world.islands().size();
    layer.known.resize(n);
    std::vector<bool> settled(n, false);
    for (const City& c : world.cities()) {
        if (c.island < n && std::find(party.begin(), party.end(), c.owner) != party.end()) {
            settled[c.island] = true;
        }
    }
    const auto knows_whole = [&](PlayerId p, std::size_t i) {
        const WorldIsland& isl = world.islands()[i];
        return (m_crops_known ? isl.discovered_by(p) : isl.explored_by(p)) ||
               (tracks(p) && knows(p, static_cast<std::uint16_t>(i)));
    };
    for (std::size_t i = 0; i < n; ++i) {
        const WorldIsland& isl = world.islands()[i];
        if (layer.known[i] ||
            !(settled[i] || std::any_of(party.begin(), party.end(), [&](PlayerId p) { return knows_whole(p, i); }))) {
            continue;
        }
        layer.known[i] = true;
        const auto [first, last] = island_rows(isl);
        for (std::uint32_t y = first; y <= last; ++y) {
            rows[y] = true;
        }
    }
}

namespace {

/// Smooth noise over squares of `cell` tiles, 0 to 1023: the same on every computer, integers only.
std::int32_t shore_noise(std::uint32_t x, std::uint32_t y, std::uint32_t cell) {
    const auto corner = [cell](std::uint32_t cx, std::uint32_t cy) {
        std::uint32_t h = cx * 0x9E3779B1U ^ cy * 0x85EBCA77U ^ cell * 0xC2B2AE3DU;
        h ^= h >> 15;
        h *= 0x2C1B3C6DU;
        h ^= h >> 12;
        return static_cast<std::int32_t>(h & 1023U);
    };
    const auto smooth = [cell](std::uint32_t at) {  // 0 to 1024, flat at the corners
        const auto t = static_cast<std::int32_t>(at % cell * 1024 / cell);
        return t * t / 1024 * (3 * 1024 - 2 * t) / 1024;
    };
    const std::uint32_t cx = x / cell;
    const std::uint32_t cy = y / cell;
    const std::int32_t sx = smooth(x);
    const std::int32_t sy = smooth(y);
    const std::int32_t top = corner(cx, cy) + (corner(cx + 1, cy) - corner(cx, cy)) * sx / 1024;
    const std::int32_t bottom = corner(cx, cy + 1) + (corner(cx + 1, cy + 1) - corner(cx, cy + 1)) * sx / 1024;
    return top + (bottom - top) * sy / 1024;
}

}  // namespace

void Vision::map_shores(const World& world, const assets::BuildingTable* buildings) {
    m_shore.clear();
    if (buildings == nullptr) {
        return;
    }
    // Distance to the nearest land of an island in thirds of a tile (3 straight, 4 diagonal), and that island.
    const std::size_t tiles = std::size_t{m_width} * m_height;
    constexpr std::uint16_t kFar = 0xFFFF;
    std::vector<std::uint16_t> dist(tiles, kFar);
    m_shore.assign(tiles, World::kSea);
    for (std::size_t i = 0; i < world.islands().size(); ++i) {
        const WorldIsland& isl = world.islands()[i];
        for (std::uint32_t ly = 0; ly < isl.map.height(); ++ly) {
            for (std::uint32_t lx = 0; lx < isl.map.width(); ++lx) {
                const MapCell& c = isl.map.top(lx, ly);
                const assets::BuildingType* b = c.empty() ? nullptr : buildings->by_sprite(c.sprite);
                const std::uint32_t x = isl.x + lx;
                const std::uint32_t y = isl.y + ly;
                // Where two rectangles overlap the land belongs to one of them (World::add_island).
                if (b != nullptr && b->kind != assets::kind::kSea && world.cell(x, y).island == i) {
                    const std::size_t k = std::size_t{y} * m_width + x;
                    dist[k] = 0;
                    m_shore[k] = static_cast<std::uint16_t>(i);
                }
            }
        }
    }
    const auto w = static_cast<std::int64_t>(m_width);
    const auto h = static_cast<std::int64_t>(m_height);
    const auto relax = [&](std::int64_t x, std::int64_t y, std::int64_t dx, std::int64_t dy, std::uint16_t cost) {
        if (x + dx < 0 || y + dy < 0 || x + dx >= w || y + dy >= h) {
            return;
        }
        const auto to = static_cast<std::size_t>(y * w + x);
        const auto from = static_cast<std::size_t>((y + dy) * w + x + dx);
        if (dist[from] != kFar && dist[from] + cost < dist[to]) {
            dist[to] = static_cast<std::uint16_t>(dist[from] + cost);
            m_shore[to] = m_shore[from];
        }
    };
    for (std::int64_t y = 0; y < h; ++y) {
        for (std::int64_t x = 0; x < w; ++x) {
            relax(x, y, -1, 0, 3);
            relax(x, y, -1, -1, 4);
            relax(x, y, 0, -1, 3);
            relax(x, y, 1, -1, 4);
        }
    }
    for (std::int64_t y = h - 1; y >= 0; --y) {
        for (std::int64_t x = w - 1; x >= 0; --x) {
            relax(x, y, 1, 0, 3);
            relax(x, y, 1, 1, 4);
            relax(x, y, 0, 1, 3);
            relax(x, y, -1, 1, 4);
        }
    }
    // The strip is 2 to kShoreMax tiles wide: a broad wobble along the coast and a finer one on top.
    constexpr std::int32_t kMin = 2 * 3;
    constexpr std::int32_t kSpan = static_cast<std::int32_t>(kShoreMax) * 3 - kMin;
    for (std::uint32_t y = 0; y < m_height; ++y) {
        for (std::uint32_t x = 0; x < m_width; ++x) {
            const std::size_t k = std::size_t{y} * m_width + x;
            if (dist[k] <= kMin) {
                continue;
            }
            if (dist[k] > kMin + kSpan) {
                m_shore[k] = World::kSea;
                continue;
            }
            const std::int32_t wide = kMin + (shore_noise(x, y, 9) * 3 + shore_noise(x, y, 3)) * kSpan / (4 * 1023);
            if (dist[k] > wide) {
                m_shore[k] = World::kSea;
            }
        }
    }
}

std::pair<std::uint32_t, std::uint32_t> Vision::island_rows(const WorldIsland& island) const noexcept {
    const std::uint32_t first = island.y > kShoreMax ? island.y - kShoreMax : 0;
    const std::uint32_t last = std::min(island.y + island.map.height() + kShoreMax, m_height) - 1;
    return {first, last};
}

void Vision::reveal(const World& world, std::uint16_t island) {
    if (!active() || island >= world.islands().size()) {
        return;
    }
    const WorldIsland& isl = world.islands()[island];
    bool changed = false;
    for (std::size_t p = 0; p < m_layers.size(); ++p) {
        Layer& layer = m_layers[p];
        if (layer.explored.empty() || !isl.discovered_by(static_cast<PlayerId>(p))) {
            continue;
        }
        layer.known.resize(world.islands().size());
        changed |= !layer.known[island];
        layer.known[island] = true;
    }
    if (changed) {
        ++m_revision;
        m_row_revision.resize(m_height);
        const auto [first, last] = island_rows(isl);
        std::fill(m_row_revision.begin() + first, m_row_revision.begin() + last + 1, m_revision);
    }
}

void Vision::stamp_circle(Bits& bits, std::int32_t cx, std::int32_t cy, std::int32_t radius) const {
    const auto w = static_cast<std::int32_t>(m_width);
    const auto h = static_cast<std::int32_t>(m_height);
    std::int32_t dx = radius;
    for (std::int32_t dy = 0; dy <= radius; ++dy) {
        while (dx * dx + dy * dy > radius * radius) {
            --dx;
        }
        for (const std::int32_t y : {cy - dy, cy + dy}) {
            if (y < 0 || y >= h) {
                continue;
            }
            const std::int32_t x0 = std::max(cx - dx, 0);
            const std::int32_t x1 = std::min(cx + dx, w - 1);
            for (std::int32_t x = x0; x <= x1; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * m_width + static_cast<std::size_t>(x);
                bits[i / 64] |= std::uint64_t{1} << (i % 64);
            }
        }
    }
}

void Vision::update(const World& world, const assets::FigureTable* figures, const assets::BuildingTable* buildings) {
    if (!active() || world.width() != m_width || world.height() != m_height) {
        return;
    }
    m_unowned.resize(world.islands().size());
    std::vector<bool> rows(m_height, false);  // where anyone explored more
    bool sight = false;                       // what anyone sees now changed (the fog of war)
    for (std::size_t p = 0; p < m_layers.size(); ++p) {
        Layer& layer = m_layers[p];
        if (layer.explored.empty()) {
            continue;
        }
        const auto player = static_cast<PlayerId>(p);
        // The player and their allies, who share what they see.
        std::vector<PlayerId> party{player};
        std::array<bool, 256> ours{};
        ours[player] = true;
        for (std::size_t q = 0; q < world.players().size(); ++q) {
            if (world.diplomacy().allied(player, static_cast<PlayerId>(q))) {
                party.push_back(static_cast<PlayerId>(q));
                ours[q] = true;
            }
        }
        const bool fog = this->fog();
        if (fog) {
            m_before.swap(layer.visible);
        }
        layer.visible.assign(layer.explored.size(), 0);
        const Balance& b = world.balance();
        const auto range = [](std::uint32_t tiles) { return static_cast<std::int32_t>(tiles); };
        for (const Ship& ship : world.ships()) {
            if (ours[ship.owner] && !ship.sinking) {
                stamp_circle(layer.visible, ship.x, ship.y, range(ship_vision(b, ship, figures)));
            }
        }
        for (const Soldier& s : world.soldiers()) {
            if (ours[s.owner]) {
                stamp_circle(layer.visible, s.pos_x / kPosUnit, s.pos_y / kPosUnit, range(b.vision_unit));
            }
        }
        for (const Tower& t : world.towers()) {
            if (ours[t.owner] && t.island < world.islands().size()) {
                const WorldIsland& isl = world.islands()[t.island];
                stamp_circle(layer.visible, static_cast<std::int32_t>(isl.x + t.x),
                             static_cast<std::int32_t>(isl.y + t.y), range(b.vision_tower));
            }
        }
        for (const CostBuilding& c : world.cost_buildings()) {
            if (c.kind != CostBuilding::Kind::Castle || c.island >= world.islands().size()) {
                continue;
            }
            const WorldIsland& isl = world.islands()[c.island];
            if (c.x < isl.map.width() && c.y < isl.map.height() && ours[isl.map.top(c.x, c.y).owner]) {
                stamp_circle(layer.visible, static_cast<std::int32_t>(isl.x + c.x),
                             static_cast<std::int32_t>(isl.y + c.y), range(b.vision_castle));
            }
        }
        // Their land, tile by tile, on the islands where they have a city.
        std::vector<bool> done(world.islands().size(), false);
        for (const City& c : world.cities()) {
            if (!ours[c.owner] || c.island >= done.size() || done[c.island]) {
                continue;
            }
            done[c.island] = true;
            const WorldIsland& isl = world.islands()[c.island];
            const auto& map = isl.map;
            auto& empty = m_unowned[c.island];
            empty.resize(std::size_t{map.blocks_x()} * map.blocks_y());
            constexpr auto side = IslandMap::kBlockSide;
            for (std::size_t k = 0; k < empty.size(); ++k) {
                if (empty[k] == map.block_revision(k)) {
                    continue;
                }
                const auto x0 = static_cast<std::uint32_t>(k % map.blocks_x()) * side;
                const auto y0 = static_cast<std::uint32_t>(k / map.blocks_x()) * side;
                bool unowned = true;
                for (auto y = y0; y < std::min(map.height(), y0 + side); ++y) {
                    for (auto x = x0; x < std::min(map.width(), x0 + side); ++x) {
                        const MapCell& top = map.top(x, y);
                        const PlayerId ground = map.ground(x, y).owner;
                        if (top.owner == kNoPlayer && ground == kNoPlayer) {
                            continue;
                        }
                        unowned = false;
                        if (!ours[top.owner] && !ours[ground]) {
                            continue;
                        }
                        if (buildings != nullptr && ours[top.owner] && !top.empty()) {
                            market_sight(isl, *buildings, layer.visible, x, y);
                        }
                        const std::size_t i = std::size_t{isl.y + y} * m_width + isl.x + x;
                        if (isl.x + x < m_width && isl.y + y < m_height) {
                            layer.visible[i / 64] |= std::uint64_t{1} << (i % 64);
                        }
                    }
                }
                if (unowned) {
                    empty[k] = map.block_revision(k);
                }
            }
        }
        if (buildings != nullptr) {
            whole_buildings(world, *buildings, layer.visible);
        }
        std::vector<const Bits*> allies;
        for (const PlayerId ally : party) {
            if (ally != player && tracks(ally)) {
                allies.push_back(&m_layers[ally].explored);
            }
        }
        constexpr auto side = IslandMap::kBlockSide;
        static_assert(kMaxWorldSide <= 64 * 64);
        if (fog) {
            m_gained.assign((m_height + side - 1) / side, 0);
        }
        for (std::size_t k = 0; k < layer.visible.size(); ++k) {
            const auto visible = layer.visible[k];
            std::uint64_t seen = visible;
            for (const Bits* ally : allies) {
                seen |= (*ally)[k];
            }
            const bool grows = (seen & ~layer.explored[k]) != 0;
            if (fog && visible != m_before[k]) {
                sight = true;
                for (auto gain = visible & ~m_before[k]; gain != 0; gain &= gain - 1) {
                    const auto tile = k * 64 + static_cast<std::size_t>(std::countr_zero(gain));
                    m_gained[tile / m_width / side] |= std::uint64_t{1} << (tile % m_width / 64);
                }
            }
            if (!grows) {
                continue;
            }
            layer.explored[k] |= seen;
            const std::size_t end = std::min<std::size_t>(k * 64 + 63, std::size_t{m_width} * m_height - 1) / m_width;
            for (std::size_t y = k * 64 / m_width; y <= end; ++y) {
                rows[y] = true;
            }
        }
        if (fog) {
            remember(world, layer, m_before, buildings);
        }
        learn(world, layer, party, rows);
    }
    if (fog()) {
        keep_islands(world);
    }
    if (std::find(rows.begin(), rows.end(), true) != rows.end()) {
        ++m_revision;
        m_row_revision.resize(m_height);
        for (std::uint32_t y = 0; y < m_height; ++y) {
            if (rows[y]) {
                m_row_revision[y] = m_revision;
            }
        }
    }
    if (sight) {
        ++m_sight_revision;
    }
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> Vision::changed_spans(std::uint64_t revision) const {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> spans;
    for (std::uint32_t y = 0; y < m_row_revision.size(); ++y) {
        // One counted higher than this vision: a picture of another one, all of which changed.
        if (revision <= m_revision && m_row_revision[y] <= revision) {
            continue;
        }
        if (!spans.empty() && spans.back().second + 1 == y) {
            spans.back().second = y;
        } else {
            spans.emplace_back(y, y);
        }
    }
    return spans;
}

void Vision::market_sight(const WorldIsland& isl, const assets::BuildingTable& buildings, Bits& bits, std::uint32_t lx,
                          std::uint32_t ly) const {
    // A market place or Kontor sees as far as it reaches: into the land of others and onto the water.
    const MapCell& c = isl.map.top(lx, ly);
    const assets::BuildingType* b = buildings.by_sprite(c.sprite);
    if (b == nullptr || b->destroyed || (b->prod_kind != prod::kMarket && b->prod_kind != prod::kKontor)) {
        return;
    }
    const SubTile sub = isl.map.sub_tile(buildings, lx, ly);
    if (sub.origin_x != static_cast<std::int32_t>(lx) || sub.origin_y != static_cast<std::int32_t>(ly)) {
        return;  // once per building, from its origin tile
    }
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    rotated_size(*b, c.rotation, w, h);
    stamp_circle(bits, static_cast<std::int32_t>(isl.x + lx + w / 2), static_cast<std::int32_t>(isl.y + ly + h / 2),
                 static_cast<std::int32_t>(b->radius));
}

void Vision::whole_buildings(const World& world, const assets::BuildingTable& buildings, Bits& bits) const {
    // A building is seen as a whole when any of its tiles is: no house cut in half at the edge.
    for (const WorldIsland& isl : world.islands()) {
        const IslandMap& map = isl.map;
        for (std::uint32_t ly = 0; ly < map.height(); ++ly) {
            const std::uint32_t row = isl.y + ly;
            if (row >= m_height || isl.x >= m_width) {
                break;
            }
            const auto width = std::min(map.width(), m_width - isl.x);
            const std::size_t first = std::size_t{row} * m_width + isl.x;
            for (std::uint32_t lx = 0; lx < width; ++lx) {
                // A building can reveal the next tile, so read the word again after each visible tile.
                const std::size_t at = first + lx;
                const auto visible = bits[at / 64] >> (at % 64);
                if (visible == 0) {
                    lx += 63U - static_cast<std::uint32_t>(at % 64);
                    continue;
                }
                lx += static_cast<std::uint32_t>(std::countr_zero(visible));
                if (lx >= width) {
                    break;
                }
                const MapCell& c = map.top(lx, ly);
                const assets::BuildingType* b = c.empty() ? nullptr : buildings.by_sprite(c.sprite);
                if (b == nullptr || b->tile_count() <= 1) {
                    continue;
                }
                const SubTile sub = map.sub_tile(buildings, lx, ly);
                std::uint32_t w = 0;
                std::uint32_t h = 0;
                rotated_size(*b, c.rotation, w, h);
                const auto ox = static_cast<std::uint32_t>(std::max(sub.origin_x, 0));
                const auto oy = static_cast<std::uint32_t>(std::max(sub.origin_y, 0));
                for (std::uint32_t y = oy; y < oy + h && y < map.height(); ++y) {
                    for (std::uint32_t x = ox; x < ox + w && x < map.width(); ++x) {
                        const std::uint32_t wx = isl.x + x;
                        const std::uint32_t wy = isl.y + y;
                        if (wx < m_width && wy < m_height) {
                            const std::size_t i = std::size_t{wy} * m_width + wx;
                            bits[i / 64] |= std::uint64_t{1} << (i % 64);
                        }
                    }
                }
            }
        }
    }
}

namespace {

/// Whether every tile of the building remembered at (x, y) of `map` is still there; true for a single tile. `seen`:
/// the remembered tiles that differ from the map.
bool remembered_whole(const std::map<std::uint32_t, MapCell>& seen, const IslandMap& map,
                      const assets::BuildingTable& buildings, std::uint32_t x, std::uint32_t y) {
    const auto at = [&](std::uint32_t tx, std::uint32_t ty) -> const MapCell& {
        const auto it = seen.find(ty * map.width() + tx);
        return it != seen.end() ? it->second : map.top(tx, ty);
    };
    const MapCell& cell = at(x, y);
    const SubTile sub = IslandMap::sub_tile_of(cell, buildings, x, y);
    if (sub.building == nullptr || sub.building->tile_count() <= 1) {
        return true;
    }
    if (sub.origin_x < 0 || sub.origin_y < 0) {
        return false;
    }
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    rotated_size(*sub.building, cell.rotation, w, h);
    const auto ox = static_cast<std::uint32_t>(sub.origin_x);
    const auto oy = static_cast<std::uint32_t>(sub.origin_y);
    if (ox + w > map.width() || oy + h > map.height()) {
        return false;
    }
    for (std::uint32_t ty = oy; ty < oy + h; ++ty) {
        for (std::uint32_t tx = ox; tx < ox + w; ++tx) {
            const SubTile other = IslandMap::sub_tile_of(at(tx, ty), buildings, tx, ty);
            if (other.building != sub.building || other.origin_x != sub.origin_x || other.origin_y != sub.origin_y) {
                return false;
            }
        }
    }
    return true;
}

}  // namespace

void Vision::keep_islands(const World& world) {
    m_last.resize(world.islands().size());
    for (std::size_t i = 0; i < m_last.size(); ++i) {
        const IslandMap& map = world.islands()[i].map;
        Island& last = m_last[i];
        const std::size_t blocks = std::size_t{map.blocks_x()} * map.blocks_y();
        if (last.revisions.size() != blocks) {
            last.top = top_cells(map);
            last.revisions.assign(blocks, 0);
        }
        constexpr auto side = IslandMap::kBlockSide;
        for (std::size_t k = 0; k < blocks; ++k) {
            if (std::exchange(last.revisions[k], map.block_revision(k)) == map.block_revision(k)) {
                continue;
            }
            const auto x0 = static_cast<std::uint32_t>(k % map.blocks_x()) * side;
            const auto y0 = static_cast<std::uint32_t>(k / map.blocks_x()) * side;
            for (auto y = y0; y < std::min(map.height(), y0 + side); ++y) {
                for (auto x = x0; x < std::min(map.width(), x0 + side); ++x) {
                    last.top[std::size_t{y} * map.width() + x] = map.top(x, y);
                }
            }
        }
    }
    m_check_all = false;
}

void Vision::remember(const World& world, Layer& layer, const Bits& before,
                      const assets::BuildingTable* buildings) const {
    layer.seen.resize(world.islands().size());
    for (std::size_t i = 0; i < world.islands().size(); ++i) {
        const WorldIsland& isl = world.islands()[i];
        const IslandMap& map = isl.map;
        Seen& seen = layer.seen[i];
        seen.blocks.resize(std::size_t{map.blocks_x()} * map.blocks_y());
        if (i >= m_last.size()) {
            continue;  // the first update: remembered as it is
        }
        const Island& last = m_last[i];
        // What the player never saw of an island they do not know yet stays as it is: so it
        // shows as it is once they come to know the island.
        const bool known = i < layer.known.size() && layer.known[i];
        constexpr auto side = IslandMap::kBlockSide;
        bool checked = false;
        std::size_t k = 0;
        for (std::uint32_t y0 = 0; y0 < map.height(); y0 += side) {
            for (std::uint32_t x0 = 0; x0 < map.width(); x0 += side, ++k) {
                const bool changed = last.revisions[k] != map.block_revision(k);
                if (!changed && !m_check_all) {
                    // Exploration and knowledge only grow. An unchanged block can need a new copy
                    // only where sight returned. The block may straddle two bands in each direction.
                    const auto y = isl.y + y0;
                    const auto last_y = std::min(y + side, m_height) - 1;
                    const auto gained = m_gained[y / side] | m_gained[last_y / side];
                    const auto x = isl.x + x0;
                    const auto last_x = std::min(x + side, m_width) - 1;
                    if (((gained >> (x / 64) | gained >> (last_x / 64)) & 1U) == 0) {
                        continue;
                    }
                }
                checked = true;
                if (!changed && seen.blocks[k] == 0) {
                    continue;  // remembered as it is
                }
                for (auto y = y0; y < std::min(map.height(), y0 + side); ++y) {
                    for (auto x = x0; x < std::min(map.width(), x0 + side); ++x) {
                        const auto at = y * map.width() + x;
                        const MapCell& top = map.top(x, y);
                        const auto it = seen.blocks[k] != 0 ? seen.tiles.find(at) : seen.tiles.end();
                        const MapCell& memory = it != seen.tiles.end() ? it->second : last.top[at];
                        if (same_cell(memory, top) || bit(layer.visible, isl.x + x, isl.y + y) ||
                            bit(before, isl.x + x, isl.y + y) ||
                            (!known && !bit(layer.explored, isl.x + x, isl.y + y))) {
                            if (it != seen.tiles.end()) {
                                seen.tiles.erase(it);
                                --seen.blocks[k];
                            }
                        } else if (it == seen.tiles.end()) {
                            seen.tiles.emplace(at, memory);
                            ++seen.blocks[k];
                        }
                    }
                }
            }
        }
        if (buildings == nullptr || !checked) {
            continue;
        }
        // No half of a building stays in the fog when the player saw the other half gone.
        for (auto it = seen.tiles.begin(); it != seen.tiles.end();) {
            const std::uint32_t lx = it->first % map.width();
            const std::uint32_t ly = it->first / map.width();
            if (remembered_whole(seen.tiles, map, *buildings, lx, ly)) {
                ++it;
            } else {
                --seen.blocks[std::size_t{ly / side} * map.blocks_x() + lx / side];
                it = seen.tiles.erase(it);
            }
        }
    }
}

const MapCell* Vision::remembered(const World& world, PlayerId player, std::uint16_t island, std::uint32_t lx,
                                  std::uint32_t ly) const {
    if (!fog() || !tracks(player) || island >= m_last.size() || island >= m_layers[player].seen.size() ||
        island >= world.islands().size()) {
        return nullptr;
    }
    const WorldIsland& isl = world.islands()[island];
    const std::uint32_t w = isl.map.width();
    const std::vector<MapCell>& last = m_last[island].top;
    if (lx >= w || ly >= isl.map.height() || last.size() != std::size_t{w} * isl.map.height() ||
        bit(m_layers[player].visible, isl.x + lx, isl.y + ly)) {
        return nullptr;
    }
    const Seen& seen = m_layers[player].seen[island];
    constexpr auto side = IslandMap::kBlockSide;
    if (seen.blocks[std::size_t{ly / side} * isl.map.blocks_x() + lx / side] != 0) {  // every tile of a frame asks
        if (const auto it = seen.tiles.find(ly * w + lx); it != seen.tiles.end()) {
            return &it->second;
        }
    }
    return &last[std::size_t{ly} * w + lx];
}

bool Vision::explored(const World& world, PlayerId player, std::uint32_t x, std::uint32_t y) const {
    if (!tracks(player) || !world.contains(x, y)) {
        return true;
    }
    const std::uint16_t island = shore_island(world, x, y);
    return (island != World::kSea && knows(player, island)) || bit(m_layers[player].explored, x, y);
}

bool Vision::visible(const World& world, PlayerId player, std::uint32_t x, std::uint32_t y) const {
    return explored(world, player, x, y) && in_sight(player, x, y);
}

void Vision::save(annokit::core::ByteWriter& out, const World& world, const assets::BuildingTable& buildings) const {
    const std::size_t tiles = std::size_t{m_width} * m_height;
    out.u32(m_width);
    out.u32(m_height);
    out.u32(static_cast<std::uint32_t>(m_layers.size()));
    for (const Layer& layer : m_layers) {
        out.boolean(!layer.explored.empty());
        if (!layer.explored.empty()) {
            write_runs(out, layer.explored, tiles);
            write_runs(out, layer.visible, tiles);
            // The remembered tiles where they differ from the island as it is.
            out.u32(static_cast<std::uint32_t>(layer.seen.size()));
            for (std::size_t i = 0; i < layer.seen.size(); ++i) {
                out.boolean(true);  // the island is remembered
                const IslandMap& map = world.islands()[i].map;
                const std::map<std::uint32_t, MapCell>& seen = layer.seen[i].tiles;
                std::vector<std::pair<std::uint32_t, const MapCell*>> differ;
                const auto add = [&](std::uint32_t k, const MapCell& cell) {
                    if (!same_cell(cell, map.top(k % map.width(), k / map.width()))) {
                        differ.emplace_back(k, &cell);
                    }
                };
                for (const auto& [k, cell] : seen) {
                    add(k, cell);
                }
                // What changed since the last update nobody has looked at yet.
                constexpr auto side = IslandMap::kBlockSide;
                for (std::size_t block = 0; block < m_last[i].revisions.size(); ++block) {
                    if (m_last[i].revisions[block] == map.block_revision(block)) {
                        continue;
                    }
                    const auto x0 = static_cast<std::uint32_t>(block % map.blocks_x()) * side;
                    const auto y0 = static_cast<std::uint32_t>(block / map.blocks_x()) * side;
                    for (auto y = y0; y < std::min(map.height(), y0 + side); ++y) {
                        for (auto x = x0; x < std::min(map.width(), x0 + side); ++x) {
                            const std::uint32_t k = y * map.width() + x;
                            if (!seen.contains(k)) {
                                add(k, m_last[i].top[k]);
                            }
                        }
                    }
                }
                std::sort(differ.begin(), differ.end());
                out.u32(static_cast<std::uint32_t>(differ.size()));
                for (const auto& [k, cell] : differ) {
                    out.u32(k);
                    write_cell(out, *cell, buildings);
                }
            }
            out.u32(static_cast<std::uint32_t>(layer.known.size()));
            for (const bool k : layer.known) {
                out.boolean(k);
            }
        }
    }
}

annokit::core::Result<std::vector<Vision::Layer>> Vision::read_layers(annokit::core::ByteReader& in,
                                                                      std::uint16_t version, const World& world,
                                                                      const assets::BuildingTable& buildings) {
    if (version < 1 || version > kStateVersion) {
        return damaged("version " + std::to_string(version));
    }
    const auto width = in.u32();
    const auto height = in.u32();
    const auto count = in.u32();
    if (!width || !height || !count || *width != world.width() || *height != world.height() ||
        *count > world.players().size()) {
        return damaged("does not fit the world");
    }
    const std::size_t tiles = std::size_t{*width} * *height;
    std::vector<Layer> layers(*count);
    for (Layer& layer : layers) {
        const auto present = in.u8();
        if (!present || *present > 1) {
            return damaged("cut off");
        }
        if (*present == 0) {
            continue;
        }
        if (!read_runs(in, layer.explored, tiles) || !read_runs(in, layer.visible, tiles)) {
            return damaged("runs cut off or too long");
        }
        const auto islands = version >= 2 ? in.u32() : std::optional<std::uint32_t>{0};
        if (!islands || (*islands != 0 && *islands != world.islands().size())) {
            return damaged("remembered islands do not fit the world");
        }
        layer.seen.resize(*islands);
        for (std::size_t i = 0; i < layer.seen.size(); ++i) {
            const auto seeded = in.u8();
            if (!seeded || *seeded > 1) {
                return damaged("cut off");
            }
            if (*seeded == 0) {
                continue;
            }
            const IslandMap& map = world.islands()[i].map;
            const std::uint32_t size = map.width() * map.height();
            Seen& seen = layer.seen[i];
            seen.blocks.assign(std::size_t{map.blocks_x()} * map.blocks_y(), 0);
            const auto differ = in.u32();
            if (!differ || *differ > size) {
                return damaged("remembered tiles cut off");
            }
            for (std::uint32_t d = 0; d < *differ; ++d) {
                const auto k = in.u32();
                MapCell cell;
                if (!k || *k >= size || !read_cell(in, cell, buildings, world.players().size())) {
                    return damaged("remembered tile damaged");
                }
                constexpr auto side = IslandMap::kBlockSide;
                if (seen.tiles.insert_or_assign(*k, cell).second) {
                    ++seen.blocks[std::size_t{*k / map.width() / side} * map.blocks_x() + *k % map.width() / side];
                }
            }
        }
        if (version >= 3) {
            const auto known = in.u32();
            if (!known || (*known != 0 && *known != world.islands().size())) {
                return damaged("known islands do not fit the world");
            }
            layer.known.resize(*known);
            for (std::size_t i = 0; i < layer.known.size(); ++i) {
                const auto k = in.u8();
                if (!k || *k > 1) {
                    return damaged("cut off");
                }
                layer.known[i] = *k != 0;
            }
        } else {
            // Saved before: every discovered island was known as a whole.
            const auto player = static_cast<PlayerId>(&layer - layers.data());
            layer.known.resize(world.islands().size());
            for (std::size_t i = 0; i < layer.known.size(); ++i) {
                layer.known[i] = world.islands()[i].discovered_by(player);
            }
        }
    }
    return layers;
}

annokit::core::Status Vision::readable(annokit::core::ByteReader& in, std::uint16_t version, const World& world,
                                       const assets::BuildingTable& buildings) {
    auto layers = read_layers(in, version, world, buildings);
    if (!layers) {
        return layers.error();
    }
    return annokit::core::Ok{};
}

annokit::core::Status Vision::load(annokit::core::ByteReader& in, std::uint16_t version, const World& world,
                                   const assets::BuildingTable& buildings) {
    auto layers = read_layers(in, version, world, buildings);
    if (!layers) {
        return layers.error();
    }
    m_width = world.width();
    m_height = world.height();
    m_layers = std::move(layers).value();
    map_shores(world, &buildings);
    m_last.clear();
    if (fog()) {
        keep_islands(world);
        m_check_all = true;  // the next update looks for half buildings everywhere
        // A savegame without remembered tiles (version 1): the discovered islands as they are.
        for (std::size_t p = 0; p < m_layers.size(); ++p) {
            if (!m_layers[p].explored.empty()) {
                remember(world, m_layers[p], m_layers[p].visible, nullptr);
            }
        }
    } else {
        for (Layer& layer : m_layers) {
            layer.seen.clear();  // only the fog of war remembers
        }
    }
    return annokit::core::Ok{};
}

}  // namespace o1602::sim
