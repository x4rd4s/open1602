// SPDX-License-Identifier: GPL-3.0-or-later
//
// The editor's ships, land units and trade carts (ADR 0013): put down for a player where the game
// lets them be, and taken away again, each on a copy of the world given back as a WorldEdit for
// undo, like the buildings'.
#pragma once

#include <cstdint>
#include <memory>
#include <string_view>

#include "annokit/core/result.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/editor/operation.hpp"
#include "o1602/sim/rules.hpp"
#include "o1602/sim/ships.hpp"
#include "o1602/sim/world.hpp"

namespace o1602::editor {

/// Why a ship, a land unit or a trade cart cannot go on a tile.
enum class UnitRefusal : std::uint8_t {
    None,
    Outside,    ///< not on the map
    NoWater,    ///< a ship on land or on water it cannot sail
    NoGround,   ///< a land unit on the sea, or on ground soldiers do not walk on
    Taken,      ///< another ship next to it, another unit or cart on the same tile
    NoOwner,    ///< not a human or computer player, nor the natives or pirates
    NoType,     ///< no ship or land unit of the figure tables
    NoRoad,     ///< a trade cart off the ground carts drive on
    NoMarket,   ///< a trade cart out of reach of a Kontor or market of its owner
    CartLimit,  ///< a trade cart more than its owner may have on the island
};

/// Whether a ship can go on world tile (x, y): water ships sail on, no other ship within a tile
/// (`moving`: the id of the ship that is to go there, which does not stand in its own way; 0: none).
[[nodiscard]] UnitRefusal ship_fits(const sim::World& world, const assets::BuildingTable& buildings, std::int64_t x,
                                    std::int64_t y, std::uint32_t moving = 0);
/// Whether a land unit can go on world tile (x, y): an island's ground soldiers walk on, no other
/// unit on the tile.
[[nodiscard]] UnitRefusal unit_fits(const sim::World& world, const assets::BuildingTable& buildings, std::int64_t x,
                                    std::int64_t y);

/// Whether a trade cart of `owner` can go on world tile (x, y): a human or computer player's, on
/// ground carts drive on, on the land of one of its cities, no other cart on
/// the tile, and no more carts on the island than the game gives the owner there (one, or with
/// Rules::more_carts of the scenario's settings one for each of its Kontors and markets).
[[nodiscard]] UnitRefusal cart_fits(const sim::World& world, const assets::BuildingTable& buildings,
                                    sim::PlayerId owner, std::int64_t x, std::int64_t y);

/// A trade cart for `owner` on world tile (x, y), facing `direction` (0..7), empty and idle, at
/// home in the nearest of the owner's cities it reaches, as the city's button sends it out; out
/// of every city's reach, in the owner's city of the island whose Kontor lies nearest.
/// Fails (InvalidFormat) with the refusal's name where it cannot go.
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> place_cart(const sim::World& world,
                                                                           const assets::BuildingTable& buildings,
                                                                           const assets::FigureTable& figures,
                                                                           sim::PlayerId owner, std::int64_t x,
                                                                           std::int64_t y, std::uint8_t direction);

/// A ship of `figure` (one of the shipyards' or a package's ship, or the pirates' ship) for `owner` on world tile (x,
/// y), facing `direction` (0..7), new and empty as a shipyard launches it; unnamed, so the game names it when it
/// starts. Fails (InvalidFormat) with the refusal's name where it cannot go.
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> place_ship(
    const sim::World& world, const assets::BuildingTable& buildings, const assets::FigureTable& figures,
    sim::PlayerId owner, std::uint16_t figure, std::int64_t x, std::int64_t y, std::uint8_t direction);

/// Ship `id` (no trade cart) on world tile (x, y) instead. A running route begins there. Fails
/// (NotFound) without the ship, (Unsupported) for a cart, (InvalidFormat) with the refusal's name
/// where it cannot go.
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> move_ship(const sim::World& world,
                                                                          const assets::BuildingTable& buildings,
                                                                          std::uint32_t id, std::int64_t x,
                                                                          std::int64_t y);
/// Another ship as `id` is set up (owner, type, cargo, cannons, offer, route) on world tile (x, y),
/// unnamed, so the game names it when it starts. Fails as move_ship does.
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> copy_ship(const sim::World& world,
                                                                          const assets::BuildingTable& buildings,
                                                                          std::uint32_t id, std::int64_t x,
                                                                          std::int64_t y);
/// Whether ship `id` can go to another owner: no trade cart, which belongs to its city, and not the
/// free trader's ship, which stays his.
[[nodiscard]] bool ship_transferable(const sim::World& world, std::uint32_t id);
/// Ship `id` with all on board given to `owner`: a human, a computer, the natives or the pirates.
/// Orders of others that name it end. Fails (NotFound) without the ship, (Unsupported) where it
/// cannot change its owner or `owner` has it already, (InvalidFormat) for an owner who keeps no ships.
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> set_ship_owner(const sim::World& world,
                                                                               std::uint32_t id, sim::PlayerId owner);

/// A land unit of the family `family` (its first figure, FigureTable::unit_families) for `owner`
/// on world tile (x, y), facing `direction` (0..7), at full health.
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> place_unit(
    const sim::World& world, const assets::BuildingTable& buildings, const assets::FigureTable& figures,
    sim::PlayerId owner, std::uint16_t family, std::int64_t x, std::int64_t y, std::uint8_t direction);

/// The holds a ship of `figure` has in a game started with `rules` (Rules::large_ship_holds: the
/// large merchant ship 8 instead of 6, the large warship 6 instead of 8): those of `figures` (the
/// map's own values, a package's applied), or the rule's where the map's balance leaves them, as
/// MapViewer::make_state adds the rule's values under the packages'. The game fits a ship to them
/// when it starts (sim::fit_holds).
[[nodiscard]] std::size_t game_holds(const sim::World& world, const assets::FigureTable& figures,
                                     const sim::Rules& rules, std::uint16_t figure);
/// The land units of one type a hold of a ship of `figure` takes in that game, 1 or 2
/// (Rules::warship_troops), by the same rules.
[[nodiscard]] std::size_t game_units_per_hold(const sim::World& world, const assets::FigureTable& figures,
                                              const sim::Rules& rules, std::uint16_t figure);

/// The hold `slot` of ship `id` loaded with `amount` (1/32 t, at most sim::hold_capacity) of the
/// trade ware `ware`; 0 tons or ware 0: empty. A ship (not a trade cart) also takes a land unit
/// (a soldier ware, sim::unit_ware of its figure) at full health, whatever `amount` says, as
/// boarding puts it there. `holds` (game_holds), when not 0, is the number of holds the ship has
/// in the game: a hold up to it the ship lacks is added, one beyond it only emptied (the game
/// would drop what it held). Fails (NotFound) without the ship or the hold, (OutOfRange) for a
/// ware that is no trade ware or unit, too much, or a load beyond `holds`.
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> set_ship_cargo(const sim::World& world,
                                                                               std::uint32_t id, std::size_t slot,
                                                                               std::uint8_t ware, std::uint32_t amount,
                                                                               std::size_t holds = 0);
/// The hold `slot` of ship `id`, which carries a land unit, with `units` of its type: 1, or 2 where a
/// hold takes them (`per_hold`, game_units_per_hold). The second comes aboard at full health; the
/// first stays as it is. Fails (NotFound) without the ship or a unit in the hold, (OutOfRange) for
/// another number.
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> set_hold_units(const sim::World& world,
                                                                               std::uint32_t id, std::size_t slot,
                                                                               std::uint32_t units,
                                                                               std::size_t per_hold);

/// Ship or trade cart `id` named `name` (1 to sim::ShipCommand::kMaxNameLength bytes, Windows-1252),
/// as its owner renames it in the game. Fails (NotFound) without it, (InvalidFormat) for a name the
/// game refuses.
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> rename_ship(const sim::World& world, std::uint32_t id,
                                                                            std::string_view name);

/// Ship `id` with `cannons` mounted cannons, at most the ship type's (Maxkanon). Fails (NotFound)
/// without the ship, (Unsupported) for a trade cart, (OutOfRange) for more than the type takes.
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> set_ship_cannons(const sim::World& world,
                                                                                 const assets::FigureTable& figures,
                                                                                 std::uint32_t id,
                                                                                 std::uint32_t cannons);

/// Whether ships of `owner` may be offered for sale: a human's, a computer's, the pirates' and the
/// natives' (bought only at peace with them), not the free trader's.
[[nodiscard]] bool ship_sellable(const sim::World& world, sim::PlayerId owner);

/// Ship `id` offered for sale from the game's start at its price · `factor` / 128 (0 to
/// sim::ShipCommand::kMaxSaleFactor), or no longer (`on` false), as its owner offers it in the
/// game. Fails (NotFound) without the ship, (Unsupported) for a trade cart or a ship of nobody
/// who sells ships (ship_sellable), (OutOfRange) for a factor beyond the game's.
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> set_ship_for_sale(const sim::World& world,
                                                                                  std::uint32_t id, bool on,
                                                                                  std::uint16_t factor = 128);

/// The trade route of ship or trade cart `id` changed as `edit` says (its `ship` is `id`, its
/// `player` passed over), as the owner changes it in the game (sim::Fleet::edit_route): a stop's
/// city (a ship's any city with a Kontor, a cart's those of its island), a ware a stop loads or
/// unloads, the route switched on or off. A route switched on runs from the game's start; changed
/// while on, it starts again from its first stop, and without stops it is off. Fails (NotFound)
/// without the ship, (Unsupported) where the game refuses the change.
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> edit_route(const sim::World& world,
                                                                           const assets::BuildingTable& buildings,
                                                                           const assets::FigureTable& figures,
                                                                           std::uint32_t id, sim::RouteEdit edit);

/// The ship or trade cart `id` taken away, with every order of others that names it. Fails (NotFound).
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> remove_ship(const sim::World& world, std::uint32_t id);
/// The land unit `id` taken away, with every order of others that names it. Fails (NotFound).
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> remove_unit(const sim::World& world, std::uint32_t id);

/// Land unit `id` patrols from where it stands to world tile (x, y) and back, from the game's start,
/// as the game's patrol order sends it (its two waypoints, back and forth). The tile must be ground
/// a unit walks on, of the island the unit stands on, and the unit must find a way there as the
/// game's land paths do. Fails (NotFound) without the unit, (InvalidFormat) with the refusal's
/// name where the tile does not do, (Unsupported) where the unit finds no way there.
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> set_patrol(const sim::World& world,
                                                                           const assets::BuildingTable& buildings,
                                                                           std::uint32_t id, std::int64_t x,
                                                                           std::int64_t y);
/// Land unit `id` patrols no more: it stands where it is. Fails (NotFound) without the unit or its patrol.
[[nodiscard]] annokit::core::Result<std::unique_ptr<Operation>> stop_patrol(const sim::World& world, std::uint32_t id);

/// The name of a refusal for messages and logs.
[[nodiscard]] const char* refusal_name(UnitRefusal refusal) noexcept;

}  // namespace o1602::editor
