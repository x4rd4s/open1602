// SPDX-License-Identifier: GPL-3.0-or-later
//
// Building and demolishing.
//
// A build order is a list of buildings a player wants to place on one island, in the order of the
// drag (a road, a field area) or a single building. Like the original, the whole
// order belongs to the city under its first item; items are checked one after the other, costs add
// up in that order, and once the money or a material runs out that item and all later ones stay
// unbuilt. Unlike the original, every peer checks the order itself (the original sent the result
// and trusted it, M-007), the unlocks are checked here and not only in the menu (S-014), and a building
// must lie completely in its city (S-008). Markets keep the rule of the original: one full edge in
// the city is enough, the rest may be free land, which the market's own circle then claims.
//
// Placing a building registers it with the lists of the simulation (production, houses, growth,
// shipyards and castles), claims territory for markets and Kontors, founds a city with the first
// Kontor on an island and pays the costs. Demolishing restores the ground, without refunds in the
// original and with the refund the game settings ask for in Open1602 (Rules::demolish_refund), and
// may shrink the territory: buildings that lose it change city or fall to ruins.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/sim/pathfinding.hpp"
#include "o1602/sim/world.hpp"

namespace o1602::sim {

/// Why an item of a build order is not built.
enum class BuildRefusal : std::uint8_t {
    None,
    UnknownBuilding,  ///< no such building type
    OutsideIsland,    ///< the footprint leaves the island
    Terrain,          ///< a tile does not take this building
    Territory,        ///< not completely inside the player's city (a market: no full edge inside)
    ForeignCity,      ///< the first item lies in another player's city
    CityLimit,        ///< the player has a city on the island already, or the island is full (World::cities_per_island)
    SecondKontor,     ///< a city has one Kontor (larger ones replace it)
    NoCoast,          ///< Kontor, shipyard: no coast in the right place
    NoDeposit,        ///< mine: no ore of its kind in the mountain
    NoRock,           ///< mine: not exactly one rock face next to it
    NoRiver,          ///< water mill: no river in the right place
    UnitInTheWay,     ///< a soldier stands on the footprint (S-015)
    Locked,           ///< the player has not unlocked it (S-014)
    Limit,            ///< castle, cathedral, monument, arch: no more allowed
    Infertile,        ///< the crop does not grow here (S-003)
    Overlap,          ///< an earlier item of the order covers a tile
    Money,            ///< not enough gold for this and the earlier items
    Tools,
    Wood,
    Bricks,
    Cannons,
    ShipTooFar,  ///< founding from a ship: the ship is more than 16 tiles away
    Immovable,   ///< moving: the building cannot be moved (movable_at)
    Neutral,     ///< the neutral buildings: no Kontor, no market
    /// A watchtower: an enemy soldier stands within its range and kTowerGraceTiles more
    /// (OriginalBugs::towers_near_enemies brings the original's way back).
    EnemyNear,
    /// Rules::more_kontors: a city is founded from a ship (a Kontor from the build menu outside
    /// the player's cities, or with another player's ship).
    FoundFromShip,
    /// Rules::more_kontors: a further Kontor of a city is built from the build menu, not from a ship.
    KontorFromMenu,
    /// Rules::more_kontors: a further Kontor lies wholly within the circles of its city's standing
    /// markets.
    MarketReach,
};

/// How far beyond a watchtower's range an enemy soldier keeps it from being built, in tiles.
inline constexpr std::int32_t kTowerGraceTiles = 2;

[[nodiscard]] const char* refusal_name(BuildRefusal refusal) noexcept;

/// Whether a player may pick a building in the build menu:
/// its level is unlocked, castle and cathedral are not built yet, monuments and arches lie within
/// their allowance. Money and goods are not asked; the order checks everything again (S-014).
[[nodiscard]] bool building_available(const Player& player, const assets::BuildingType& type) noexcept;

/// Costs of buildings: goods in 1/32 t, gold.
struct BuildBill {
    std::uint32_t tools = 0;
    std::uint32_t wood = 0;
    std::uint32_t bricks = 0;
    std::uint32_t cannons = 0;
    std::int64_t money = 0;

    void add(const assets::BuildingType::BuildCost& c) noexcept {
        tools += c.tools;
        wood += c.wood;
        bricks += c.bricks;
        cannons += c.cannons;
        money += c.money;
    }
};

/// One building of an order. `building` is the Id of the record, already the variant the player
/// picked (the original rolls the variant and the animation phase in the interface).
struct BuildItem {
    std::uint32_t building = 0;
    std::int32_t x = 0;  ///< footprint origin (smallest corner) on the island
    std::int32_t y = 0;
    std::uint8_t rotation = 0;
    std::uint8_t anim_phase = 0;
};

struct BuildOrder {
    PlayerId player = kNoPlayer;
    std::uint16_t island = 0;  ///< index into World::islands()
    std::vector<BuildItem> items;
    /// Founding from a ship (Ship::id): its cargo pays the goods.
    std::optional<std::uint32_t> ship;
    /// Turns buildings with a door towards the nearest road within 4 tiles (the original's
    /// "Automatische Ausrichtung zur Straße").
    bool orient_to_road = true;
    /// The editor's order (ADR 0013): nothing is paid, no building is locked or limited, and a
    /// treasure under a building stays in the ground. Everything else is checked as for a player.
    bool free = false;
    /// An item the gold or goods do not reach is left out without stopping the rest of the order
    /// (otherwise everything after it stays unbuilt): copied pieces and blueprints being built.
    bool skip_unpaid = false;
    /// A copied piece of a city, or any building with the player's setting for it: the simulation
    /// places what the gold or goods did not reach as the player's blueprints (Simulation::execute).
    bool unpaid_as_blueprints = false;
};

/// The order in which a piece of many items is paid where the means may not reach all of it:
/// 0 roads and walls, 1 fields and trees (both gold only), 2 everything else.
[[nodiscard]] int build_priority(const assets::BuildingType& type) noexcept;

/// Whether only the gold or the goods are missing for an item.
[[nodiscard]] constexpr bool short_of_means(BuildRefusal refusal) noexcept {
    return refusal == BuildRefusal::Money || refusal == BuildRefusal::Tools || refusal == BuildRefusal::Wood ||
           refusal == BuildRefusal::Bricks || refusal == BuildRefusal::Cannons;
}

/// What becomes of one item.
struct PlannedBuild {
    BuildRefusal refusal = BuildRefusal::None;
    const assets::BuildingType* type = nullptr;  ///< final record (palm, upgrade...)
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint8_t rotation = 0;
    std::uint8_t anim_phase = 0;
    bool upgrade = false;  ///< replaces a building of the same family in place

    [[nodiscard]] bool ok() const noexcept { return refusal == BuildRefusal::None; }
};

struct BuildPlan {
    std::vector<PlannedBuild> items;
    BuildBill bill;                        ///< costs of the items that are built
    std::uint8_t city = MapCell::kNoCity;  ///< city of the order; kNoCity founds one
    std::size_t placed = 0;                ///< items that are built
    /// Costs the resource bar shows in brackets while building:
    /// every item that could be placed, affordable or not; a single item (the building under
    /// the mouse) also where it cannot be placed.
    BuildBill shown;
    /// A Kontor built over the destroyed Kontor of a defenceless city of another player: the city
    /// changes hands (build_effects 4.3).
    bool takeover = false;
    /// The order's ship pays the goods: only when the order founds a city or takes one over, and
    /// only a seagoing ship of the ordering player (BuildOrder::ship). Otherwise the city pays.
    bool from_ship = false;
};

/// Checks an order without changing anything (the preview of the build tool).
[[nodiscard]] BuildPlan plan_build(const World& world, const assets::BuildingTable& buildings, const BuildOrder& order);
/// The same into `plan`, whose item list keeps its memory (the computers test thousands of
/// single sites per minute, TB-9).
void plan_build(const World& world, const assets::BuildingTable& buildings, const BuildOrder& order, BuildPlan& plan);

/// plan_build() as if gold and goods were plenty: where blueprints may go (sim/blueprints.hpp).
void plan_blueprint(const World& world, const assets::BuildingTable& buildings, const BuildOrder& order,
                    BuildPlan& plan);

/// What the construction changed, for the logistics, the renderer and the messages.
struct ConstructionEvent {
    enum class Kind : std::uint8_t {
        Placed,          ///< a building was placed (x, y origin)
        Removed,         ///< a building was removed; `production` is its former production entry
        CityFounded,     ///< a city was founded (city)
        CityDissolved,   ///< a city lost its Kontor and was dissolved
        StorageChanged,  ///< markets or Kontors of the city changed: warehouse room
        CityTaken,       ///< the city (city) went over to a new owner
        TreasureFound,   ///< the building at x, y (type) lies on a buried treasure at `treasure`
    };
    Kind kind = Kind::Placed;
    std::uint16_t island = 0;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint8_t city = MapCell::kNoCity;
    std::optional<std::uint32_t> production;
    const assets::BuildingType* type = nullptr;
    PlayerId player = kNoPlayer;  ///< TreasureFound: who built, and got the gold
    TilePos treasure;             ///< TreasureFound: the treasure's tile on the island
    std::uint32_t money = 0;      ///< TreasureFound: the gold
};

/// Rules::more_kontors: whether a Kontor with its origin at `origin` in city `city`, standing or
/// planned, would be another than the city's first (City::warehouse_x/y). Asks nothing of what
/// stands there now; always false without the setting.
[[nodiscard]] bool besides_first_kontor(const World& world, const assets::BuildingTable& buildings,
                                        std::uint16_t island, std::uint8_t city, TilePos origin);

/// Rules::more_kontors: whether a Kontor or a Kontor's ruin stands with its origin at `origin` and
/// is one of city `city` other than its first. False for any other building there, and always
/// without the setting.
[[nodiscard]] bool further_kontor(const World& world, const assets::BuildingTable& buildings, std::uint16_t island,
                                  std::uint8_t city, TilePos origin);

/// Whether a city can be taken over: no market or Kontor standing (a destroyed Kontor
/// does not count) and no tower in it.
[[nodiscard]] bool city_defenceless(const World& world, const assets::BuildingTable& buildings, std::uint16_t island,
                                    std::uint8_t city);

/// Whether the native village `city` is gone (Open1602): defenceless (city_defenceless) and no
/// hut of it standing; the ruins left over do not count.
[[nodiscard]] bool native_village_gone(const World& world, const assets::BuildingTable& buildings, std::uint16_t island,
                                       std::uint8_t city);

/// Whether a computer player gives up its city `city` (Open1602): defenceless (city_defenceless)
/// and no house of it standing. Nobody lives there to take over, and its Kontor's ruin would hold
/// the land for ever.
[[nodiscard]] bool computer_city_gone(const World& world, const assets::BuildingTable& buildings, std::uint16_t island,
                                      std::uint8_t city);

/// Dissolves every city a computer player has given up (computer_city_gone) and every pirates' nest
/// left without Kontor, tower and houses (native_village_gone), its land going to the
/// cities that cover it or becoming free (destroy_building); nothing with OriginalBugs::native_land. Checked with the
/// cities every 10 s, so that a city razed in a savegame goes too. Returns how many went.
std::size_t give_up_razed_cities(World& world, const assets::BuildingTable& buildings,
                                 std::vector<ConstructionEvent>* events);

/// Builds what plan_build() accepts and pays for it. New cities take the next name of
/// `city_names` (round robin, World::city_name_index()).
BuildPlan execute_build(World& world, const assets::BuildingTable& buildings, const BuildOrder& order,
                        const std::vector<std::string>& city_names, std::vector<ConstructionEvent>* events);

/// Demolishing a rectangle (the corners in any order).
struct DemolishOrder {
    PlayerId player = kNoPlayer;
    std::uint16_t island = 0;
    TilePos from;
    TilePos to;
};

/// Origins of the buildings an order removes: only the player's own, no Kontor while
/// its city has other buildings; a rectangle larger than one tile leaves real buildings (houses,
/// workshops, towers, mines, Kontors, shipyards, mills) standing and only clears roads, walls,
/// fields, trees and ruins. None that a disaster keeps (kept_by_disaster).
[[nodiscard]] std::vector<TilePos> plan_demolish(const World& world, const assets::BuildingTable& buildings,
                                                 const DemolishOrder& order);

/// Whether the building with origin `origin` cannot be demolished now because it burns or has the
/// plague (Rules::stricken_stay) and its owner `player` has unlocked what ends that: the fire
/// brigade for a fire, the doctor for a plague.
[[nodiscard]] bool kept_by_disaster(const World& world, const assets::BuildingTable& buildings, PlayerId player,
                                    std::uint16_t island, TilePos origin);

/// Shows on the map what a demolition would leave, for a preview while the order is still being
/// dragged: the ground comes back where execute_demolish would lay it, nothing else changes.
/// `keep` gets every tile before it changes, so that the caller can put the cells back.
void show_demolished(World& world, const assets::BuildingTable& buildings, const DemolishOrder& order,
                     const std::function<void(std::uint32_t x, std::uint32_t y)>& keep);

/// What a demolition costs beyond its buildings (S-035): a market, Kontor or tower whose land
/// nothing else of its owner covers takes the buildings on it down to ruins with it.
struct DemolishLoss {
    std::size_t houses = 0;     ///< houses that would fall to ruins
    std::size_t buildings = 0;  ///< other real buildings (workshops, farms, mines, towers, ...)

    [[nodiscard]] bool any() const noexcept { return houses + buildings != 0; }
};
[[nodiscard]] DemolishLoss demolish_loss(const World& world, const assets::BuildingTable& buildings,
                                         const DemolishOrder& order);

struct DemolishResult {
    std::size_t removed = 0;  ///< buildings removed
    BuildBill refund;         ///< what the player got back (Rules::demolish_refund)
};

/// Removes them and restores the ground (forest becomes meadow). The original gives nothing back;
/// with `refund_percent` > 0 the player gets that share of each building's costs: the gold, and
/// the goods into the warehouse of the building's city as far as there is room.
DemolishResult execute_demolish(World& world, const assets::BuildingTable& buildings, const DemolishOrder& order,
                                std::vector<ConstructionEvent>* events, std::uint32_t refund_percent = 0);

/// Moving a building (Open1602, as in later Anno games; Rules::moving): the player's building at
/// `from` goes to `x`, `y`, turned to `rotation`, on the same island and in the same city.
struct MoveOrder {
    PlayerId player = kNoPlayer;
    std::uint16_t island = 0;
    TilePos from;        ///< any tile of the building
    std::int32_t x = 0;  ///< the new footprint origin
    std::int32_t y = 0;
    std::uint8_t rotation = 0;
    bool orient_to_road = true;  ///< as BuildOrder::orient_to_road
};

/// Why a building cannot be moved at all, wherever it would go.
enum class MoveRefusal : std::uint8_t {
    None,
    Nothing,     ///< no building of the player there
    Holds,       ///< Kontor, market, tower or castle: it holds land or soldiers
    NoBuilding,  ///< ruins, roads, walls, fields, trees and terrain
    Busy,        ///< a shipyard building or repairing a ship
    Disaster,    ///< burning or struck by the plague
};

/// The building a player would pick up to move: its origin, record, rotation and city.
struct MovablePiece {
    MoveRefusal refusal = MoveRefusal::Nothing;
    const assets::BuildingType* type = nullptr;
    TilePos origin;
    std::uint8_t rotation = 0;
    std::uint8_t anim_phase = 0;
    std::uint8_t city = MapCell::kNoCity;
    std::uint32_t width = 1;  ///< footprint as turned
    std::uint32_t height = 1;

    [[nodiscard]] bool ok() const noexcept { return refusal == MoveRefusal::None; }
};

/// Whether the building on `tile` is one `player` may move. Houses, workshops, farms, mines, mills,
/// public buildings and idle shipyards move; Kontors, markets, towers, castles, ruins and the pieces
/// of roads, walls and fields do not.
/// Which cities' buildings claim each tile of an island (width x height, row by row): a bit per
/// city number, from the circles of their markets and Kontors, the towers of their owner and the
/// neutral buildings' own tiles; without the land the editor gave (WorldIsland::claimed).
[[nodiscard]] std::vector<CityMask> building_coverage(const World& world, const assets::BuildingTable& buildings,
                                                      std::uint16_t island);

[[nodiscard]] MovablePiece movable_at(const World& world, const assets::BuildingTable& buildings, PlayerId player,
                                      std::uint16_t island, TilePos tile);

/// The order as a build order of the building alone: what the build tool's preview shows.
[[nodiscard]] BuildOrder move_build_order(const MovablePiece& piece, const MoveOrder& order);

/// Where the building would stand and what it would cost: plan_build() of it as if it were gone
/// from its old place, without the limits of castles, cathedrals and monuments (it is counted
/// already) and without upgrading a building there; with `pay` false gold and goods do not count.
/// The world is changed while planning and put back exactly as it was. One item; refused
/// (Territory) if the building would leave its city.
[[nodiscard]] BuildPlan plan_move(World& world, const assets::BuildingTable& buildings, const MoveOrder& order,
                                  bool pay);

/// plan_build() of an order as if the building with its origin at `gone` were pulled down first
/// (its tiles show their ground, as after a demolition): whether a building fits in its place
/// before the old one goes. The world is changed while planning and put back exactly as it was.
/// Without a building there it is plan_build().
[[nodiscard]] BuildPlan plan_replace(World& world, const assets::BuildingTable& buildings, const BuildOrder& order,
                                     TilePos gone);

struct MoveResult {
    bool moved = false;
    BuildBill paid;    ///< Moving::Rebuild: the costs at the new place
    BuildBill refund;  ///< Moving::Rebuild: what came back for the old place (Rules::demolish_refund)
};

/// Moves the building: it keeps its level, inhabitants, stock and production; figures on their way
/// to or from it end their trip, as when it is demolished. With `pay` the player pays as for a new
/// building and gets `refund_percent` of its costs back, as for a demolished one.
MoveResult execute_move(World& world, const assets::BuildingTable& buildings, const MoveOrder& order, bool pay,
                        std::uint32_t refund_percent, std::vector<ConstructionEvent>* events);

/// Writes a building onto the tiles the way the original does after its checks:
/// walls and towers on the beach become their beach variant, roads, walls and bridges fit their
/// neighbours, a new Kontor lays its piers. Nothing is checked, registered or paid; for tools and
/// tests (execute_build does all of that).
void place_tiles(World& world, const assets::BuildingTable& buildings, std::uint16_t island,
                 const assets::BuildingType& type, std::int32_t x, std::int32_t y, std::uint8_t rotation);

/// The tiles a Kontor of `type` built at (x, y) in city `city` lays its piers on, as place_tiles
/// does: none for another building or a Kontor upgraded where it stands. For the build preview.
[[nodiscard]] std::vector<TilePos> kontor_pier_tiles(const World& world, const assets::BuildingTable& buildings,
                                                     std::uint16_t island, const assets::BuildingType& type,
                                                     std::int32_t x, std::int32_t y, std::uint8_t rotation,
                                                     std::uint8_t city);

/// The rotation of a pier at (x, y): the side the sea lies on, nullopt with no sea beside the tile.
[[nodiscard]] std::optional<std::uint8_t> pier_rotation(const IslandMap& map, const assets::BuildingTable& buildings,
                                                        std::int32_t x, std::int32_t y);

/// Fits the road, wall or bridge tile at (x, y) to its neighbours, as building does; only that
/// tile changes. For the preview of a building tool (place_tiles fits the neighbours too).
void fit_connection(World& world, const assets::BuildingTable& buildings, std::uint16_t island, std::int32_t x,
                    std::int32_t y);

/// Destroys the building with origin `origin` to ruins without an order of its owner (a fire):
/// like demolishing, the territory is checked again afterwards. A native village
/// left without its chief's house, market and huts (native_village_gone), a pirates' nest left without
/// Kontor, tower and houses (the same check) and a city a computer
/// player gives up (computer_city_gone) are dissolved (not with OriginalBugs::native_land): land of
/// theirs within the land of another city of a human or computer that still stands goes to that
/// city with the ruins on it, the rest becomes free.
bool destroy_building(World& world, const assets::BuildingTable& buildings, std::uint16_t island, TilePos origin,
                      std::vector<ConstructionEvent>* events);

/// A destroyed market ("Markt zerstört") collapses after a while, as in the original: every
/// epoch of the disasters (10 s) each one falls with a chance of kMarketRuinCollapseOdds to the
/// ruins of its Ruinenr, one per tile (destroy_building), and the land that only it held is
/// lost, what stands there falling to ruins. A destroyed Kontor stays. The number collapsed.
/// `clean_blocks` (kept by the caller between calls, per island) holds the revision of each block
/// of tiles (IslandMap::block_revision()) last found without a destroyed market of a city: such a
/// block is not looked at again until it changes.
inline constexpr std::uint32_t kMarketRuinCollapseOdds = 16;
std::size_t collapse_market_ruins(World& world, const assets::BuildingTable& buildings,
                                  std::vector<ConstructionEvent>* events,
                                  std::vector<std::vector<std::uint64_t>>* clean_blocks = nullptr);

/// The neutral buildings (FactionBehaviour::Neutral): the building with origin `origin`, whose
/// health the soldiers of `taker` (a human or a computer) spent, goes over to `taker` whole with the
/// ground it stands on, into the first of the taker's cities on the island whose land (the circles
/// of its Kontor and markets, the reach of its towers) covers all of it. False, and nothing
/// changed, if no such city is there or it is no neutral building; the soldiers then destroy it.
/// A neutral city left without buildings is gone.
bool capture_neutral_building(World& world, const assets::BuildingTable& buildings, std::uint16_t island,
                              TilePos origin, PlayerId taker, std::vector<ConstructionEvent>* events);

/// Peaceful neutral buildings (scenario_flag::kNeutralPeace on their player): every one of them on
/// the island that the land of a human's or computer's city covers whole goes over to that city
/// (capture_neutral_building), as a building in the circle of a new Kontor or market. The number
/// taken; none where the neutral buildings are hostile.
std::size_t take_peaceful_neutrals(World& world, const assets::BuildingTable& buildings, std::uint16_t island,
                                   std::vector<ConstructionEvent>* events);

/// Whether crops of `ware` grow on the tile: the island's fertility for the ware
/// (0, 64 or 128), weighted with the Randwachs of the ground and lowered by a drought on the
/// island, picks one of five patterns.
[[nodiscard]] bool tile_fertile(const World& world, const assets::BuildingTable& buildings, std::uint16_t island,
                                std::uint8_t ware, std::int32_t x, std::int32_t y);
/// The same for a given drought strength (0 = none): the fertility loses strength/128 of itself
/// before the pattern is chosen, except for grass, trees and fish.
[[nodiscard]] bool tile_fertile_at(const World& world, const assets::BuildingTable& buildings, std::uint16_t island,
                                   std::uint8_t ware, std::int32_t x, std::int32_t y, std::uint8_t drought);

/// The order of the key "Plant all farm fields" (Open1602, after the History Edition's text 757,
/// which has no key and whose code is not known): the building at `origin` is a farm, plantation,
/// pasture or woodcutter of `player`, and `field` is the field it harvests; the order puts that
/// field on every tile of open ground and every ruin in its catchment, the nearest first. A crop also goes on the
/// forest there (building over it clears the trees); a woodcutter's trees only go on open ground,
/// so the forest it fells stays. Withered fields are planted anew where the farm's crop grows now,
/// but for another crop's that comes back after the drought. A pasture has no order here: its key
/// takes its trees and ruins down (pasture_clearing). Roads and buildings are never touched. Building it places what
/// fits and what the player can pay. Nothing if the building is not the player's or no farm. Trees take one of their
/// variants per tile, drawn from `seed` and the tile, as the build tool's do.
[[nodiscard]] std::optional<BuildOrder> plant_fields_order(const World& world, const assets::BuildingTable& buildings,
                                                           PlayerId player, std::uint16_t island, TilePos origin,
                                                           std::uint32_t field, std::uint32_t seed = 0);

/// The key "Plant all farm fields" at a pasture (Open1602, feedback 21): the trees, young ones
/// too, and the ruins of its catchment on the player's land, the nearest first, each to be demolished as the player
/// would by hand (a DemolishOrder on its tile), so the ground comes back as after any felling.
/// Empty if the building at `origin` is not a pasture of `player`.
[[nodiscard]] std::vector<TilePos> pasture_clearing(const World& world, const assets::BuildingTable& buildings,
                                                    PlayerId player, std::uint16_t island, TilePos origin);

/// The climate of a package an island has (WorldIsland::climate) among `climates`
/// (Balance::climates), nullptr for the original's.
[[nodiscard]] const Climate* island_climate(std::span<const Climate> climates, const WorldIsland& island) noexcept;

/// The crops an island's climate grows half without the island's bit, as fertility bits: those of
/// its package climate, else the original's of its header (original_climate_crops).
[[nodiscard]] std::uint32_t climate_crops(std::span<const Climate> climates, const WorldIsland& island) noexcept;

/// How fertile an island is for a ware: crops and resources 45..58 from the
/// fertility mask (128) or the climate's own crops (64, WorldIsland::swapped_crops the other way
/// round); ore by its deposits (big 128, small 64).
[[nodiscard]] std::uint32_t island_fertility(std::span<const Climate> climates, const WorldIsland& island,
                                             std::uint8_t ware) noexcept;
/// The same with the climates of `world`.
[[nodiscard]] inline std::uint32_t island_fertility(const World& world, const WorldIsland& island,
                                                    std::uint8_t ware) noexcept {
    return island_fertility(world.balance().climates, island, ware);
}

}  // namespace o1602::sim
