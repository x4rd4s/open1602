// SPDX-License-Identifier: GPL-3.0-or-later
//
// "Plant all farm fields": what the key and the button in a farm's window order, and what the
// button shows of it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/sim/simulation.hpp"

namespace o1602::app {

/// The orders for the building at (x, y) of `island`: a farm's, plantation's or forester's field on
/// the open ground it reaches, a pasture's trees and ruins taken down. Empty for any other building, one that
/// is not `player`'s and where nothing is left to do.
[[nodiscard]] std::vector<sim::Command> farm_orders(const sim::World& world, const assets::BuildingTable& buildings,
                                                    sim::PlayerId player, std::uint16_t island, std::int32_t x,
                                                    std::int32_t y);

/// What farm_orders() would do now, for the button.
struct FarmWork {
    std::uint32_t sprite = 0;    ///< the ripe field, a tree for a forester or a pasture (STADTFLD or a package's)
    bool trees = false;          ///< trees instead of fields
    bool fells = false;          ///< a pasture: trees and ruins are taken down, nothing is planted
    std::size_t count = 0;       ///< fields or trees, as far as the gold goes; tiles for a pasture
    std::int64_t cost = 0;       ///< what they cost
    bool short_of_gold = false;  ///< there is room, but no gold for a single one
};
/// Nothing for a building the orders do not apply to.
[[nodiscard]] std::optional<FarmWork> farm_work(const sim::World& world, const assets::BuildingTable& buildings,
                                                sim::PlayerId player, std::uint16_t island, std::int32_t x,
                                                std::int32_t y);

}  // namespace o1602::app
