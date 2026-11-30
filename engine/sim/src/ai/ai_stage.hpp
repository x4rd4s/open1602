// SPDX-License-Identifier: GPL-3.0-or-later
//
// The next stage of a computer's city (P3.1): the class above its highest one and what a house of
// that highest class lacks to rise to it, read from the same inputs the houses' own ascent checks
// (houses.hpp, rises): the city's food, the next class's satisfaction, the next class's public
// buildings in reach of a full house, the material lock and the next house's build cost in stock.
// Only the computer's own city and the game's tables; a package's classes count by their place.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/sim/world.hpp"

namespace o1602::sim::ai {

struct NextStage {
    std::uint8_t cls = 0;           ///< the city's highest class with inhabitants
    bool top = true;                ///< the table lists no class above it
    std::uint32_t houses = 0;       ///< the city's houses of that class
    std::uint32_t full = 0;         ///< of them, those at their room (the ones that try to rise)
    std::uint8_t food = 0;          ///< the city's food supply (0..128)
    std::uint8_t satisfaction = 0;  ///< the next class's satisfaction (0..128)
    bool services = false;          ///< a full house has every public building the next class needs
    /// The next class's needs (class_needs, one set of choices each) that the full house closest to
    /// them lacks, or-ed: what a public building would have to add (0 with `services`).
    assets::ServiceBits lacks = 0;
    /// P3.2: per need of the next class (class_needs, in its order), the full houses in reach of one
    /// of its public buildings (out of `full`).
    std::vector<std::uint32_t> reached;
    bool lock = false;       ///< City::material_lock
    bool materials = false;  ///< the city holds the next class's house's build cost

    /// The parts of the ascent that fail: full house, food, satisfaction, services, lock, materials.
    [[nodiscard]] std::uint32_t missing() const noexcept;
};

/// The next stage of `city`, of `houses` those of this city (the world's, which the caller reads as
/// the computer's own).
/// P3.3: with `from`, the stage of that class's houses instead of the highest class's.
[[nodiscard]] NextStage next_stage(std::span<const House> houses, const assets::BuildingTable& buildings,
                                   const City& city, std::optional<std::uint8_t> from = std::nullopt);

}  // namespace o1602::sim::ai
