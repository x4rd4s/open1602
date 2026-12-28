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

/// A ship's strength for a job against a city: health and cannons.
inline std::uint32_t ship_strength(std::uint32_t health128, std::uint32_t cannons) {
    return health128 / 16 + 2U * cannons;
}

}  // namespace o1602::sim::ai
