// SPDX-License-Identifier: GPL-3.0-or-later
// The path of a road or wall dragged by a finger. It lies here and not beside sim::drag_path(): the
// files of engine/sim are part of net::simulation_build(), and only computers with the same play together.
#pragma once

#include <cstdint>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/sim/drag_path.hpp"
#include "o1602/sim/world.hpp"

namespace o1602::app {

/// sim::drag_path(), but to a tile it cannot reach (past the city's border, onto a building) the path
/// ends on the tile it reaches that lies closest to it; at least the start.
[[nodiscard]] std::vector<sim::DragStep> nearest_drag_path(const sim::World& world,
                                                           const assets::BuildingTable& buildings, std::uint16_t island,
                                                           sim::DragLine line, sim::TilePos from, sim::TilePos to,
                                                           std::uint8_t rotation);

}  // namespace o1602::app
