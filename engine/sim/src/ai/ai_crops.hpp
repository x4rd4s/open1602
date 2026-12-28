// SPDX-License-Identifier: GPL-3.0-or-later
//
// The crops of the plantations for the computer players: what the building table makes of each. The
// crops themselves are the game's (what an island can grow, game_data.hpp); which farm harvests one,
// which workshop works the harvest and which good comes out are the table's, so a package that
// changes a plantation or a workshop changes what the computers grow the crop for.
#pragma once

#include <cstdint>
#include <vector>

#include "o1602/assets/building_table.hpp"

namespace o1602::sim::ai {

struct Crop {
    std::uint8_t field = 0;    ///< the ware of its fields, the crop an island must grow
    std::uint8_t slot = 0;     ///< the slot of its farm (ai_tables.hpp)
    std::uint8_t harvest = 0;  ///< what the farm makes; 0: no farm of the table grows it
    std::uint8_t good = 0;     ///< the inhabitants' good it is grown for: the harvest or what a workshop makes of it
    bool only_source = false;  ///< no producer makes the harvest without a crop (wool comes from sheep too)
};

/// A good of the inhabitants that only crops bring, and the crops that do, best first.
struct CropGood {
    std::uint8_t good = 0;
    std::vector<std::uint8_t> fields;
};

/// Every crop of the plantations, in the order the original's computers plant them.
[[nodiscard]] std::vector<Crop> crops_of(const assets::BuildingTable& table);

/// The goods of `crops` that have no other source (Crop::only_source), what the lower classes ask for first.
[[nodiscard]] std::vector<CropGood> crop_goods(const std::vector<Crop>& crops);

}  // namespace o1602::sim::ai
