// SPDX-License-Identifier: GPL-3.0-or-later
// What several of the files on the computers' wars share.
#pragma once

#include <cstdint>

#include "o1602/sim/ship.hpp"
#include "o1602/sim/world.hpp"

namespace o1602::sim::ai {

inline Target port_rally(const WorldIsland& island, const City& port) {
    return Target::spot(2 * (island.x + *port.warehouse_x) + 1, 2 * (island.y + *port.warehouse_y) + 1);
}

inline std::uint32_t city_param(const City& c) {
    return std::uint32_t{c.island} << 8 | c.index;
}

/// The tiles around an island's rectangle within which a ship lies off it (near_island).
inline constexpr std::int32_t kNearIsland = 16;

/// Whether a ship lies within `ring` (16) tiles of the island's rectangle: farther out it reaches no
/// beach tile of it (landing_beach's danger, and the ships off the island the landing log follows).
inline bool near_island(const WorldIsland& isl, const Ship& o, std::int32_t ring = kNearIsland) {
    const auto ix0 = static_cast<std::int32_t>(isl.x);
    const auto iy0 = static_cast<std::int32_t>(isl.y);
    const auto ix1 = ix0 + static_cast<std::int32_t>(isl.map.width()) - 1;
    const auto iy1 = iy0 + static_cast<std::int32_t>(isl.map.height()) - 1;
    return o.x >= ix0 - ring && o.x <= ix1 + ring && o.y >= iy0 - ring && o.y <= iy1 + ring;
}

}  // namespace o1602::sim::ai
