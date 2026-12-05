// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/sim/vision.hpp"

#include <algorithm>
#include <climits>
#include <string>
#include <utility>

#include "o1602/sim/balance.hpp"
#include "o1602/sim/target.hpp"

namespace o1602::sim {

namespace {

annokit::core::Status damaged(const std::string& what) {
    return annokit::core::make_error(annokit::core::ErrorCode::InvalidFormat, "VISN: " + what);
}

/// The bits as runs of equal bits, the first one of zeros (0 long when the first bit is set).
void write_runs(annokit::core::ByteWriter& out, const std::vector<std::uint64_t>& bits, std::size_t tiles) {
    std::vector<std::uint32_t> runs;
    bool value = false;
    std::uint32_t run = 0;
    for (std::size_t i = 0; i < tiles; ++i) {
        const bool set = (bits[i / 64] >> (i % 64) & 1U) != 0;
        if (set != value) {
            runs.push_back(run);
            value = !value;
            run = 0;
        }
        ++run;
    }
    runs.push_back(run);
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

}  // namespace

void Vision::reset(const World& world, MapVisibility mode) {
    m_mode = mode;
    m_width = world.width();
    m_height = world.height();
    m_layers.clear();
    if (!active()) {
        return;
    }
    const std::size_t words = (std::size_t{m_width} * m_height + 63) / 64;
    m_layers.resize(world.players().size());
    for (std::size_t p = 0; p < m_layers.size(); ++p) {
        if (world.players()[p].role == PlayerRole::Human) {
            m_layers[p].explored.assign(words, 0);
            m_layers[p].visible.assign(words, 0);
        }
    }
    update(world);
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

void Vision::update(const World& world) {
    if (!active() || world.width() != m_width || world.height() != m_height) {
        return;
    }
    std::uint32_t first = UINT32_MAX;
    std::uint32_t last = 0;
    for (std::size_t p = 0; p < m_layers.size(); ++p) {
        Layer& layer = m_layers[p];
        if (layer.explored.empty()) {
            continue;
        }
        const auto player = static_cast<PlayerId>(p);
        std::fill(layer.visible.begin(), layer.visible.end(), 0);
        const Balance& b = world.balance();
        const auto range = [](std::uint32_t tiles) { return static_cast<std::int32_t>(tiles); };
        for (const Ship& ship : world.ships()) {
            if (ship.owner == player && !ship.sinking) {
                stamp_circle(layer.visible, ship.x, ship.y, range(b.vision_ship));
            }
        }
        for (const Soldier& s : world.soldiers()) {
            if (s.owner == player) {
                stamp_circle(layer.visible, s.pos_x / kPosUnit, s.pos_y / kPosUnit, range(b.vision_unit));
            }
        }
        for (const Tower& t : world.towers()) {
            if (t.owner == player && t.island < world.islands().size()) {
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
            if (c.x < isl.map.width() && c.y < isl.map.height() && isl.map.top(c.x, c.y).owner == player) {
                stamp_circle(layer.visible, static_cast<std::int32_t>(isl.x + c.x),
                             static_cast<std::int32_t>(isl.y + c.y), range(b.vision_castle));
            }
        }
        // The player's land, tile by tile, on the islands where they have a city.
        std::vector<bool> done(world.islands().size(), false);
        for (const City& c : world.cities()) {
            if (c.owner != player || c.island >= done.size() || done[c.island]) {
                continue;
            }
            done[c.island] = true;
            const WorldIsland& isl = world.islands()[c.island];
            for (std::uint32_t ly = 0; ly < isl.map.height(); ++ly) {
                for (std::uint32_t lx = 0; lx < isl.map.width(); ++lx) {
                    if (isl.map.top(lx, ly).owner != player && isl.map.ground(lx, ly).owner != player) {
                        continue;
                    }
                    const std::size_t i = std::size_t{isl.y + ly} * m_width + isl.x + lx;
                    if (isl.x + lx < m_width && isl.y + ly < m_height) {
                        layer.visible[i / 64] |= std::uint64_t{1} << (i % 64);
                    }
                }
            }
        }
        for (std::size_t k = 0; k < layer.visible.size(); ++k) {
            if ((layer.visible[k] & ~layer.explored[k]) == 0) {
                continue;
            }
            layer.explored[k] |= layer.visible[k];
            const auto row_first = static_cast<std::uint32_t>(k * 64 / m_width);
            const auto row_last = static_cast<std::uint32_t>(
                std::min<std::size_t>(k * 64 + 63, std::size_t{m_width} * m_height - 1) / m_width);
            first = std::min(first, row_first);
            last = std::max(last, row_last);
        }
    }
    if (first <= last) {
        ++m_revision;
        m_changed_rows = {first, last};
    }
}

bool Vision::explored(const World& world, PlayerId player, std::uint32_t x, std::uint32_t y) const {
    if (!tracks(player) || !world.contains(x, y)) {
        return true;
    }
    const std::uint16_t island = world.cell(x, y).island;
    if (island != World::kSea) {
        return world.islands()[island].discovered_by(player);
    }
    return bit(m_layers[player].explored, x, y);
}

bool Vision::visible(const World& world, PlayerId player, std::uint32_t x, std::uint32_t y) const {
    if (!explored(world, player, x, y)) {
        return false;
    }
    return m_mode != MapVisibility::Fog || !tracks(player) || bit(m_layers[player].visible, x, y);
}

void Vision::save(annokit::core::ByteWriter& out) const {
    const std::size_t tiles = std::size_t{m_width} * m_height;
    out.u32(m_width);
    out.u32(m_height);
    out.u32(static_cast<std::uint32_t>(m_layers.size()));
    for (const Layer& layer : m_layers) {
        out.boolean(!layer.explored.empty());
        if (!layer.explored.empty()) {
            write_runs(out, layer.explored, tiles);
            write_runs(out, layer.visible, tiles);
        }
    }
}

annokit::core::Status Vision::load(annokit::core::ByteReader& in, std::uint16_t version, const World& world) {
    if (version != kStateVersion) {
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
        if (*present == 1 && (!read_runs(in, layer.explored, tiles) || !read_runs(in, layer.visible, tiles))) {
            return damaged("runs cut off or too long");
        }
    }
    m_width = *width;
    m_height = *height;
    m_layers = std::move(layers);
    return annokit::core::Ok{};
}

}  // namespace o1602::sim
