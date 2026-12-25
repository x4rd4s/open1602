// SPDX-License-Identifier: GPL-3.0-or-later
//
// Which catchment circles a clicked building lights. One click lights the circle of the building
// itself, as in the original. Clicked a second time (Open1602's own, for planning a city), it lights
// the circles of all the player's buildings of the same type on its island together: every chapel,
// tavern or fire station, so that the gaps between them show. Another owner's Kontor or market whose trade
// window opens (a trade treaty, the natives' village by default) lights the water its trading ships
// come to, as in the original. While a public building is placed, the circles of the player's others of
// its type show too (Open1602's own). Pure logic, so that the tests have it.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/sim/pathfinding.hpp"
#include "o1602/sim/world.hpp"

namespace o1602::app {

/// The circles a clicked building lights, in island tiles.
struct CatchmentCircles {
    const assets::BuildingType* type = nullptr;  ///< the clicked building's type
    /// The clicked building's own circle first; none for a further Kontor (Rules::more_kontors),
    /// which holds no land.
    std::vector<sim::Catchment> circles;
    std::vector<sim::TilePos> origins;     ///< the buildings' origins, the clicked one first
    sim::PlayerId owner = sim::kNoPlayer;  ///< whose land inside the circles stays lit
};

/// Whether a building of `type` shows a catchment circle when clicked: production and public
/// buildings, not houses (their radius is only how far they look for a market).
[[nodiscard]] bool shows_catchment(const assets::BuildingType& type) noexcept;

/// Rules::more_kontors: whether a Kontor of `type` placed with the mouse at `at` on `island` would
/// be a further Kontor of the city there (it holds no land, so its placement shows no circle). Not
/// outside the cities (a Kontor founding one) nor over the city's first Kontor (a step up or down).
[[nodiscard]] bool planned_further_kontor(const sim::World& world, const assets::BuildingTable& buildings,
                                          std::uint16_t island, const assets::BuildingType& type, sim::TilePos at);

/// The circles lit for the building of `player` with its origin at (x, y) on `island`: its own, and
/// with `same_type` those of all the player's other buildings of its type on the island. Nothing
/// when there is no such building of the player there or it shows no circle. A spectator
/// (`player` is kNoPlayer) sees every player's circles as their owner does: those of the clicked
/// building's owner.
[[nodiscard]] std::optional<CatchmentCircles> catchment_circles(const sim::World& world,
                                                                const assets::BuildingTable& buildings,
                                                                sim::PlayerId player, std::uint16_t island,
                                                                std::uint16_t x, std::uint16_t y, bool same_type);

/// The circles of all public buildings (tavern, chapel, doctor, ...) of `type` that `player` has on
/// `island`, shown while another one is placed there, or one of them is moved: its old place
/// `moved_from` is left out. None for other types.
[[nodiscard]] std::vector<sim::Catchment> public_coverage(const sim::World& world,
                                                          const assets::BuildingTable& buildings, sim::PlayerId player,
                                                          std::uint16_t island, const assets::BuildingType& type,
                                                          std::optional<sim::TilePos> moved_from = std::nullopt);

/// Another owner's Kontor or market place at (x, y) on `island` (any tile of it) whose trade window
/// opens for `player` (a trade treaty with its owner, as with the natives from the start): the
/// origins of its city's Kontors, where `player`'s ships trade (sim::city_kontors: the first one,
/// with Rules::more_kontors the further ones too). Clicked, it lights only the water within their
/// reach. Nothing for `player`'s own buildings, other buildings, or without a treaty.
[[nodiscard]] std::vector<sim::TilePos> foreign_trade_kontors(const sim::World& world,
                                                              const assets::BuildingTable& buildings,
                                                              sim::PlayerId player, std::uint16_t island,
                                                              std::uint16_t x, std::uint16_t y);

}  // namespace o1602::app
