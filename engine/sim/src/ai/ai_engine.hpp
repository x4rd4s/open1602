// SPDX-License-Identifier: GPL-3.0-or-later
//
// The machinery of the computer players. One Engine works on the shared State for
// the duration of a call; the methods are spread over several files by subsystem:
//   ai_core.cpp      scheduler, task stack, root task, (re)initialisation, saving
//   ai_world.cpp     what the AI reads from the world (tiles, cities, land)
//   ai_settle.cpp    finding an island and founding a city
//   ai_planner.cpp   task 5: refresh of the city, stages and the Need list
//   ai_sites.cpp     road segments and the building site searches
//   ai_build.cpp     the building tasks, roads, fields, survey and the maintenance sweep
//   ai_logistics.cpp the ships between the cities, trade
//   ai_strategy.cpp  stances, wars and what the improved computers aim for
//   ai_military.cpp  armies, recruiting and guards
//   ai_missions.cpp  the ships' missions
//   ai_landing.cpp   where and with what strength to land
//   ai_attack.cpp    whom and when to attack
//   ai_ground_war.cpp the soldiers on land
//   ai_diplomacy.cpp the treaties and the pirates' nest
// The types they work with are in ai_types.hpp.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "ai_chains.hpp"
#include "ai_crops.hpp"
#include "ai_overview.hpp"
#include "ai_sheet.hpp"
#include "ai_state.hpp"
#include "ai_types.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/assets/resident_classes.hpp"
#include "o1602/sim/computer_orders.hpp"
#include "o1602/sim/computer_slots.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/sim/game_data.hpp"
#include "o1602/sim/pathfinding.hpp"
#include "o1602/sim/ship.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/world.hpp"

// Lets GCC and Clang check the arguments of printf-style functions (index counts 'this' as 1).
#if defined(__GNUC__)
#define O1602_PRINTF_FORMAT(fmt, first) __attribute__((format(printf, fmt, first)))
#else
#define O1602_PRINTF_FORMAT(fmt, first)
#endif

namespace o1602::sim::ai {

/// The tiles of a plot of the Industrialist's town plan.
[[nodiscard]] ServiceArea plot_area(const ServicePlot& s) noexcept;
/// The four lines of the roads around it, their corners included.
[[nodiscard]] std::array<ServiceArea, 4> plot_lines(const ServicePlot& s) noexcept;
/// Tiles of new road from which a city's searches look for sites anew.
inline constexpr std::int32_t kOpeningRoad = 7;

class View;

class Engine {
public:
    Engine(Simulation& sim, State& state);
    /// The world as `p`'s seat sees it (ai_view.hpp).
    [[nodiscard]] View view(const AiPlayer& p) const;

    // ai_core.cpp
    void tick(std::uint32_t dt_ms);
    /// Whether to write this valuation, remembering the time of the last line for the same good.
    [[nodiscard]] bool record_value(PlayerId player, std::string_view kind, const City& city, std::uint8_t ware,
                                    bool full) const;
    void reset();
    void delay_first_step(std::uint32_t steps) { m_delay_steps = steps; }
    void forbid_raw_colonies(bool on) { m_no_raw_colonies = on; }
    /// The measurement's counterfactual (forbid_raw_colonies): `island` is not to be settled.
    [[nodiscard]] bool raw_colony_forbidden(const AiPlayer& p, std::uint16_t island) const;
    void init_player(AiPlayer& p);
    /// Gives every computer slot without a state one (reset() makes them for the slots of the start).
    void adopt_new_computers();
    /// Whether a state read from a save or a host's snapshot can be run on this world: every
    /// value a step uses as an index or a count is in range (HI-1).
    [[nodiscard]] bool accepts(const State& state) const;
    /// The producers of the packages' goods the computers build (ai_chains.hpp).
    [[nodiscard]] const std::vector<PackageNeed>& package_needs() const noexcept { return m_package_needs; }
    /// The economy's figures from the building table (ai_sheet.hpp).
    [[nodiscard]] const Sheet& sheet() const noexcept { return m_sheet; }

    /// How many cities a computer founds at most (Rules::computer_cities): four as in the original,
    /// or the world's islands shared among its players, by the difficulty (of `player`, none: the
    /// game's); for an `aggressor` (Open1602) up to kAggressorCityLimitMost whatever the difficulty.
    [[nodiscard]] std::uint32_t city_limit(bool aggressor = false, PlayerId player = kNoPlayer) const;
    /// Open1602: whether `p` is an improved computer with the aggressor's character; the
    /// original's computers have no character, whatever a state says (Rules::bugs.classic_ai).
    [[nodiscard]] bool aggressor(const AiPlayer& p) const;
    /// Improved computers: the industrialist.
    [[nodiscard]] bool industrialist(const AiPlayer& p) const;
    /// Open1602 (o1602-tool aggressor): gives the computer of seat `player` the `character`. A
    /// computer seat without a state yet (a person's seat in a game saved after the host left) is
    /// taken on first, as the next step would. False for the original's computers, the pirates, a
    /// seat no computer plays (built_in: also a scripted faction's) and a character that is none or
    /// above character::kIndustrialist.
    bool set_character(PlayerId player, std::uint8_t character);
    /// Whether the computer plays seat `pl`: a computer's or the pirates', not a scripted faction's
    /// (Faction::scripted). Shared by reset and adopt_new_computers.
    [[nodiscard]] bool built_in(const Player& pl) const;
    /// Whether the computer of seat `aggressor` was appeased by `by` and offers it peace
    /// (Strategy::appeased).
    [[nodiscard]] bool appeasing(PlayerId aggressor, PlayerId by) const;
    /// Whether `b` appeased `p` and its peace offer to `b` waits (Strategy::appeased).
    [[nodiscard]] bool appeased_by(const AiPlayer& p, PlayerId b) const;
    /// How many cities `p` founds at most: the city limit, for an improved computer raised to what
    /// the game's victory asks (goal_city_count).
    [[nodiscard]] std::uint32_t city_room(const AiPlayer& p) const;
    /// The cities a victory asks of a player: the islands share (`percent` of `islands`, only when
    /// computers can win) or a mission's count (`mission_min`), whichever is more.
    [[nodiscard]] static std::uint32_t goal_city_count(std::uint32_t islands, std::uint8_t percent, bool computers_win,
                                                       std::int32_t mission_min) noexcept;
    /// What an improved computer's goal asks a colony for (gold, ore), 0 for nothing (ai_settle.cpp).
    [[nodiscard]] std::uint8_t goal_crop(const AiPlayer& p) const;

    // ai_logistics.cpp
    /// Whether `p` knows of city `c`: on an island it discovered, or with sees_all().
    [[nodiscard]] bool city_known(const AiPlayer& p, const City& c) const;

    // ai_strategy.cpp
    /// Whether rival `b` has a city near `p`'s home: on its island or within four minutes at sea,
    /// only among the cities `p` knows of; `unseen` is set when an unknown one would have counted.
    [[nodiscard]] bool rival_near(const AiPlayer& p, PlayerId b, bool* unseen = nullptr);
    /// What a war on `target` has left to take, as `p` sees it: the inhabitants of its known cities
    /// and fifty for each of them.
    [[nodiscard]] std::uint32_t war_measure(const AiPlayer& p, PlayerId target) const;

    // ai_logistics.cpp
    /// Whether `p` knows partner city `c`'s Kontor, its prices and offer: on an island it discovered,
    /// or with sees_all().
    [[nodiscard]] bool kontor_known(const AiPlayer& p, const City& c) const;
    /// What `c`'s Kontor offers of `w`: below the hardest level what its window shows (stock less
    /// what it keeps and what is reserved there, nothing under a ton), else stock less what it keeps.
    [[nodiscard]] std::uint64_t kontor_offer(PlayerId viewer, const City& c, std::uint8_t w) const;
    /// Whether a city of the computer (of any computer for the original's) lies on an island that
    /// grows `crop` fully (ai_settle.cpp).
    /// The crop of field ware `field`, nullptr for ore, gold and what no plantation grows.
    [[nodiscard]] const Crop* crop_of(std::uint8_t field) const;
    [[nodiscard]] bool crop_available(const AiPlayer& p, std::uint8_t crop) const;
    /// Whether guard() sends soldier `s` near the Kontor to `post` (ai_military.cpp).
    [[nodiscard]] bool guard_takes(const Soldier& s, const Target& post) const;

    // ai_settle.cpp
    /// Rules::more_kontors: where `p`'s city builds a further Kontor (task kKontorMore), a site its
    /// markets allow on a coast at least kFurtherKontorSea tiles by sea from each of its Kontors,
    /// beside its producers, by wide water first; none where no such coast is.
    struct KontorSite {
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::uint8_t rotation = 0;
    };
    static constexpr std::int32_t kFurtherKontorSea = 40;
    [[nodiscard]] std::optional<KontorSite> further_kontor_site(const AiPlayer& p) const;
    // ai_planner.cpp
    /// Open1602 (Rules::more_kontors): an improved city's further Kontor (task kKontorMore), up to
    /// kMaxFurtherKontors, one for each Kontor level past the first.
    bool need_further_kontor(AiPlayer& p);
    static constexpr std::size_t kMaxFurtherKontors = 2;
    /// Open1602: up to `n` storehouses of packages and their steps up, once a good fills the city's room.
    bool need_storehouse(AiPlayer& p, std::uint32_t n);
    void task_storehouse(AiPlayer& p);
    /// The standing storehouses of packages in a city.
    [[nodiscard]] std::vector<Tile> storehouses(const City& c) const;

    // ai_build.cpp
    /// Open1602 (feedback 18, K6): a mine of the city (not a quarry) that no road touches gets join_roads'
    /// road, one a call, as a player lays the missing piece (not with the original's computers).
    void mine_roads(AiPlayer& p, const City& c);
    /// Whether the city may mine the deposit: a slope of its mountain lies on the city's land, on free
    /// land (the nearest to the Kontor in free_x, free_y) or neither. Kept while no tile there changes.
    [[nodiscard]] DepositAccess deposit_access(const AiPlayer& p, const assets::IslandHeader::Deposit& d,
                                               std::int32_t& free_x, std::int32_t& free_y);
    /// The city's straight pieces of road, which the site searches walk (ai_sites.cpp).
    void build_segments(AiPlayer& p);
    /// Searches the site of the quarry or mine on top of the stack and builds it with its road.
    void task_mine(AiPlayer& p);
    /// Whether a Kontor's or market's carts of `p`'s city reach a mine `mine` placed at one of
    /// task_mine's placements around slope tile (x, y), with the planned `road` laid. Always for a
    /// quarry, whose stone the stonemason fetches.
    [[nodiscard]] bool mine_reached(const AiPlayer& p, const assets::BuildingType& mine, std::int32_t x, std::int32_t y,
                                    std::span<const BuildItem> road) const;
    /// The same for the one placement with origin (x0, y0) and `rotation`.
    [[nodiscard]] bool mine_reached(const AiPlayer& p, const assets::BuildingType& mine, std::int32_t x0,
                                    std::int32_t y0, std::uint8_t rotation, std::span<const BuildItem> road) const;
    /// Open1602, improved computers: one step towards the nearest reachable ore or gold deposit, by
    /// the way over open ground from the city's roads: the mine, or a market (with its road) towards it.
    bool develop_mine(AiPlayer& p, const assets::BuildingType& mine, std::uint8_t slot);
    /// Open1602, improved computers: let the mine slots that develop_mine left waiting search again,
    /// one short of supplies only once the city can pay for the building it lacked (refresh_city).
    void rearm_mines(AiPlayer& p);
    /// Open1602 (F3r): the circles of the stonemasons of `p`'s city, which fetch the stone from the
    /// quarries' tiles inside them; empty without a mason.
    [[nodiscard]] std::vector<Catchment> mason_circles(const AiPlayer& p) const;
    /// The circles of the standing productions of `p`'s city whose type `keep` takes, with each
    /// producer's type in `types` when given.
    [[nodiscard]] std::vector<Catchment> own_circles(const AiPlayer& p,
                                                     const std::function<bool(const assets::BuildingType&)>& keep,
                                                     std::vector<std::uint32_t>* types = nullptr) const;
    /// Open1602 (PB.3): the circles of the producers of `p`'s city that work land: a production
    /// cycle, a radius and a raw material that grows on the map (a growing record of the table
    /// carries it), unless their catchment is water; their types in `types` when given.
    [[nodiscard]] std::vector<Catchment> work_circles(const AiPlayer& p,
                                                      std::vector<std::uint32_t>* types = nullptr) const;
    /// Open1602 (PB.3): the land use of `p`'s city (improved computers), taken again when the island's
    /// tiles changed. Its town zone is the one town_zone() plans, none before the player drew its
    /// town style; nothing of `p` is written. The reference stays valid until the island's tiles
    /// change and land_use() is asked again for the city (the scans themselves stay in place).
    [[nodiscard]] const LandUse& land_use(const AiPlayer& p);
    /// The town zone of land_use() for the log, with the city's scans put back as they were (LogOnly).
    [[nodiscard]] TownZone logged_zone(const AiPlayer& p);
    /// Scope of housing beyond basic stage orders in the current city. Supply: no houses, but the
    /// Industrialist's capital may order what its people lack. Deficit: its capital's houses while the
    /// taxes fall short of the costs (deficit_houses weighs the gold).
    enum class Growth { District, Frontier, ScaledOrder, Supply, Deficit };
    [[nodiscard]] bool district_growth_allowed(AiPlayer& p, Growth growth = Growth::District);
    /// Improved Industrialist: the own city that opens the iron mine for a growth capital whose
    /// island has no vein while it buys tools and its tool chain waits on ore (tool_link): the one
    /// with a vein nearest to it by sea; none while one of its cities has an iron mine.
    [[nodiscard]] const City* ore_supplier(const AiPlayer& p);
    /// New lots, including their first ascent and shared services.
    [[nodiscard]] std::uint64_t district_materials(const TownZone& zone, std::uint8_t ware,
                                                   std::uint32_t minimum_sites = 0) const;
    struct MaterialBudget {
        assets::BuildingType::BuildCost forecast{};  ///< Purchases and production, up to a batch per class.
        assets::BuildingType::BuildCost keep{};      ///< Only one imminent ascent per ware holds construction.
    };
    [[nodiscard]] MaterialBudget upgrade_materials(const City& c, std::uint32_t batch = 1) const;
    [[nodiscard]] bool keeps_upgrades(const City& c, const assets::BuildingType::BuildCost& cost) const;
    /// Add new lots and the present mix of producers to the existing houses' forecast.
    [[nodiscard]] MaterialBudget growth_materials(const City& c, const CityPlan& r, const TownZone& zone,
                                                  std::uint32_t batch) const;
    /// P2.8: a building of a raw-material colony's planned build-out, at the minute it enters.
    struct ColonyBuild {
        std::uint32_t minute = 0;
        const assets::BuildingType* type = nullptr;
    };
    /// P2.8, the computer log only: a founded colony's value with its planned build-out.
    void log_founded_value(const AiPlayer& p, const City& c, const CityPlan& r) const;
    /// P2.9: a raw-material colony (becomes_colony) of `crop` on `island` with plan `r` and goods
    /// `stock`, valued for home city `home`: the bundle's inflow with the upkeep of its planned
    /// build-out (colony_buildout) minute by minute, and the build-out's gold.
    struct RawColonyValue {
        ActionValue value;  ///< with the derived upkeep
        std::vector<ColonyBuild> builds;
        ColonyUpkeep upkeep;
        std::int64_t spent = 0;  ///< the build-out's gold
        std::int64_t cost = 0;   ///< the founding's gold and the build-out's
    };
    [[nodiscard]] RawColonyValue raw_colony_value(const AiPlayer& p, const City& home, std::uint8_t crop,
                                                  std::uint16_t island, const CityPlan& r,
                                                  std::vector<std::uint32_t> stock) const;
    /// P2.9: the island colony_rank values a colony of `crop` on: the nearest it knows to grow the
    /// crop (any it knows for none), allowed, without a city of its own; none without.
    [[nodiscard]] std::optional<std::uint16_t> colony_island(const AiPlayer& p, const City& home, std::uint8_t crop);
    /// P2.9, the computer log only: each colony candidate weighed at a new plan, a raw-material one
    /// with its gold at the budget's horizon per gold of its cost against the best home build's
    /// (home_build_rate), and the verdict the patience rule would give.
    void log_colony_rates(const AiPlayer& p, std::span<const std::uint8_t> crops);
    /// P2.8: what the colony stage (stage::kColony) of a city on `island` with plan `r` (its land,
    /// its slot counts) builds over `minutes` minutes, entry by entry in the handler's order, each at
    /// the first minute the projected gold pays for it. A candidate island takes a plan of its own.
    /// `stock` is the colony's goods at its start (a founded colony's, or a founding ship's load).
    [[nodiscard]] std::vector<ColonyBuild> colony_buildout(const AiPlayer& p, std::uint16_t island, const CityPlan& r,
                                                           std::vector<std::uint32_t> stock,
                                                           std::uint32_t minutes) const;
    /// Open1602 (P2.4): city `c` (one of `p`'s) `minutes` ahead, the inflow of each ware kept at the
    /// ledger's mean of the budget's horizon. Only its own state: the copy runs its own houses and
    /// consumption alone. `extra` adds an action's goods (P2.7); `planned` adds the workshops an
    /// action list builds with it, idle at their table rates (P2.7c). Compute only: nothing decides by it yet.
    [[nodiscard]] CityProjection project_city(const AiPlayer& p, const City& c, std::uint32_t minutes,
                                              std::span<const Inflow> extra = {},
                                              std::span<const Sheet::Producer* const> planned = {},
                                              std::span<const ServiceGrant> grants = {}) const;
    /// Open1602: how far the places about some tiles are on foot, over what a road can cross: open
    /// ground, roads and rivers of one city or of nobody. A mountain range is no way.
    /// A market or Kontor of the city with a road beside it is entered and left over its roads only.
    struct FootMap {
        /// The distance of a place no way leads to.
        static constexpr std::int32_t no_way() noexcept { return std::numeric_limits<std::int32_t>::max(); }
        TilePos origin{};
        std::int32_t width = 0;
        std::vector<std::int32_t> tiles;
        [[nodiscard]] std::int32_t at(std::int32_t x, std::int32_t y) const noexcept {
            const std::int32_t i = x - origin.x;
            const std::int32_t j = y - origin.y;
            if (i < 0 || j < 0 || i >= width || j >= static_cast<std::int32_t>(tiles.size()) / width) {
                return no_way();
            }
            return tiles[static_cast<std::size_t>(j) * static_cast<std::size_t>(width) + static_cast<std::size_t>(i)];
        }
    };
    /// The FootMap about `from`, up to kFootLimit tiles away, measured as tile_distance() does. With
    /// `over_others` other cities' land is open too, buildings and walls included: only mountains
    /// and water stop it.
    [[nodiscard]] FootMap foot_map(const AiPlayer& p, std::span<const TilePos> from, bool over_others = false) const;
    /// The middles of the current city's markets and Kontors.
    [[nodiscard]] std::vector<TilePos> market_middles(const AiPlayer& p) const;
    /// cross_range() for a town whose houses or workshops found no site, with no open land left on
    /// this side of the mountains.
    bool leave_basin(AiPlayer& p);
    /// Whether the current city has the goods and gold for one market of a crossing and its roads.
    [[nodiscard]] bool crossing_affordable(const AiPlayer& p) const;
    /// The next market of a crossing that waited for its goods or gold (CityPlan::crossing).
    void go_on_crossing(AiPlayer& p);
    /// Task kClaimLand: the market claim_land() asked for. Without a site for it a farm's town
    /// crosses the mountains (cross_range).
    void task_claim_land(AiPlayer& p);
    /// Open1602: the place of the island with the most unclaimed land fields of `field` could take
    /// about it, near the city's markets on foot (kFieldLandTiles at least); false without one. A crop's
    /// field counts only where it bears (tile_fertile_at), so dry ground claims no market (K3).
    [[nodiscard]] bool field_land(const AiPlayer& p, std::uint8_t field, std::int32_t& x, std::int32_t& y) const;
    /// Whether a quarry `quarry` placed at (x0, y0) with `rotation` has a tile in one of `circles`.
    [[nodiscard]] bool masons_reach(std::span<const Catchment> circles, const assets::BuildingType& quarry,
                                    std::int32_t x0, std::int32_t y0, std::uint8_t rotation) const;
    /// Whether one of task_mine's placements of `quarry` around slope tile (x, y) has a tile in one
    /// of `circles`; true without circles.
    [[nodiscard]] bool masons_reach(std::span<const Catchment> circles, const assets::BuildingType& quarry,
                                    std::int32_t x, std::int32_t y) const;
    /// Open1602 (issue 950): whether the tile (rx, ry) of `island` is rock of a mountain with iron
    /// ore left in it.
    [[nodiscard]] bool ore_mountain(std::uint16_t island, std::int32_t rx, std::int32_t ry) const;
    /// Open1602 (issue 950): whether the mountain of rock tile (rx, ry) of `island` keeps a place
    /// for an iron mine when a quarry takes the slope at (x, y): an iron mine stands beside it
    /// already, or two free slope tiles side by side lie beside it out of the quarry's reach.
    [[nodiscard]] bool ore_face_left(const AiPlayer& p, std::uint16_t island, std::int32_t x, std::int32_t y,
                                     std::int32_t rx, std::int32_t ry) const;
    /// A free slope beside a mountain without gold, with a second slope beside it, on an island
    /// whose resources `p` knows: room for a quarry. On an ore mountain only while an iron mine
    /// still fits beside it (ore_face_left, issue 950).
    [[nodiscard]] bool quarry_slope(const AiPlayer& p, std::uint16_t island) const;

    // ai_military.cpp
    /// Open1602 (F5): when the cell where ship `s`'s soldiers would land at `p`'s city `c` is cut
    /// off from the city's buildings, the water nearest to the ship from which they would land on
    /// land walkable to the city; nothing when they land there now or no such water is found.
    [[nodiscard]] std::optional<Target> landing_shore(const AiPlayer& p, const Ship& s, const City& c) const;
    /// The beach tile (island coordinates) a landing against city `c` makes for: near its markets
    /// (or its Kontor), away from hostile towers, soldiers and ships; none when no beach is free.
    /// With `wall`, the hostile wall on the beach a breach shoots at, chosen the same way.
    /// With `any`, a free beach even when nothing lets the soldiers stand within the unload range.
    [[nodiscard]] std::optional<std::pair<std::int32_t, std::int32_t>> landing_beach(const AiPlayer& p, const City& c,
                                                                                     bool wall = false,
                                                                                     bool any = false) const;
    /// What a breach shoots at: a wall on the beach, else the tree or wall that seals the landing.
    /// Whether `p` would attack city `t` now (attack_ok); for tests.
    /// The strength `p` arms to (army_target); for tests.
    [[nodiscard]] std::uint32_t army_target_for(const AiPlayer& p) const { return army_target(p); }
    /// The strategy review for tests (plan_strategy).
    void plan_strategy_for(AiPlayer& p) { plan_strategy(p); }
    /// The war plan's step for tests (war_plan).
    void war_plan_for(AiPlayer& p) { war_plan(p, false); }
    [[nodiscard]] bool war_carried_for(const AiPlayer& p) const { return war_carried(p); }
    /// One recruitment step for tests.
    void recruit_for(AiPlayer& p) { recruit(p); }
    void raid_towers_for(AiPlayer& p) { raid_towers(p); }
    /// Loading a colony ship from city `c` for tests (load_colony_ship).
    void load_colony_ship_for(AiPlayer& p, City& c, Ship& ship, bool food) { load_colony_ship(p, c, ship, food, 0); }
    /// The diplomacy step for tests (diplomacy).
    void diplomacy_for(AiPlayer& p) { diplomacy(p); }
    /// The aggressor's room colony at its home city's look (the planner's early colony block); for
    /// tests: whether it wants one and want_colony took it on.
    [[nodiscard]] bool room_colony_for(AiPlayer& p) {
        return room_hold(p) == nullptr && want_colony(p, 0, false, colony_load_in_stock(p, true));
    }
    [[nodiscard]] std::int64_t colony_rank_for(const AiPlayer& p, std::uint8_t crop) { return colony_rank(p, crop); }
    [[nodiscard]] std::int64_t tax_gain_for(const AiPlayer& p, std::uint8_t good) const { return tax_gain(p, good); }
    [[nodiscard]] BuildBill colony_goods_for(const AiPlayer& p, std::uint8_t crop) const {
        return colony_goods(p, crop);
    }
    bool alcohol_first_for(AiPlayer& p) { return alcohol_first(p); }
    [[nodiscard]] bool colony_stays_small_for(const AiPlayer& p, const CityPlan& r) const {
        return colony_stays_small(p, r);
    }
    /// Industrialist: whether its tools bring gold when it has too little: it may sell them.
    [[nodiscard]] bool tools_pay(const AiPlayer& p) const;
    /// Whether iron for one toolsmith more waits: what came `in` over `minutes` and an eighth of the
    /// `stock` cover `smiths` + 1 of them at `raw_use` a minute, so that the stock lasts two hours.
    [[nodiscard]] static bool iron_waits(std::uint64_t stock, std::uint64_t in, std::uint32_t smiths,
                                         std::uint64_t raw_use, std::uint32_t minutes) noexcept {
        return raw_use != 0 && in + stock / 8 >= (std::uint64_t{smiths} + 1) * raw_use * minutes;
    }
    [[nodiscard]] static bool gain_carries_for(std::int64_t gain, std::int64_t upkeep, std::int64_t net) noexcept {
        return gain_carries(gain, upkeep, net);
    }
    [[nodiscard]] bool ship_at_city_for(const Ship& s, const City& c) const { return ship_at_city(s, c); }
    [[nodiscard]] const char* room_hold_for(const AiPlayer& p) const { return room_hold(p); }
    /// A city's order asking for a colony (want_colony) and the logistics look's loading; for tests.
    bool want_colony_for(AiPlayer& p, std::uint8_t mode, bool food) { return want_colony(p, mode, false, food); }
    void continue_colony_load_for(AiPlayer& p) { continue_colony_load(p); }
    void logistics_for(AiPlayer& p) { logistics(p); }
    /// The lines fleet_defense writes for its threats (counted with and without O1602_AI_LOG); for tests.
    [[nodiscard]] std::uint32_t fleet_lines_for() const { return m_fleet_lines; }
    void settle_site_for(AiPlayer& p) { task_settle_site(p); }
    void settle_land_for(AiPlayer& p) { task_settle_land(p); }
    void end_settlement_for(AiPlayer& p) { end_settlement(p); }
    void abandon_for(AiPlayer& p) { task_abandon(p); }
    void end_war_for(AiPlayer& p) { end_war(p, "test"); }
    void shipyard_for(AiPlayer& p) { task_shipyard(p); }
    [[nodiscard]] std::uint32_t good_per_farm_for(const AiPlayer& p, const City& c, std::uint8_t field) const {
        return good_per_farm(p, c, field);
    }
    /// stop_ship for tests.
    void stop_ship_for(AiPlayer& p, Ship& s) { stop_ship(p, s); }
    /// send_to_city for tests.
    void send_to_city_for(AiPlayer& p, Ship& s, const City& c) { send_to_city(p, s, c); }
    /// The budget's view of `p`'s gold (gold_budget); for tests.
    [[nodiscard]] Budget gold_budget_for(const AiPlayer& p) const { return gold_budget(p); }
    /// The gold the budget keeps back (reserved); for tests.
    [[nodiscard]] std::int64_t reserved_for(const AiPlayer& p) const { return reserved(p); }
    /// free_land, cached per block of the map; for tests.
    [[nodiscard]] std::uint32_t free_land_for(std::uint16_t island, std::uint8_t city, std::uint32_t* percent) const {
        return free_land(island, city, percent);
    }
    [[nodiscard]] bool conquest_ready_for(AiPlayer& p) { return conquest_ready(p); }
    [[nodiscard]] std::int64_t dominance_bonus_for(const AiPlayer& p, PlayerId b) const {
        return dominance_bonus(p, b);
    }
    [[nodiscard]] WarGold war_gold_for(const AiPlayer& p) const { return war_gold_input(p); }
    /// Whether `p`'s budget carries a colony for room now (wants_room's test); for tests.
    [[nodiscard]] bool room_colony_affordable_for(const AiPlayer& p) const {
        return can_commit(p, colony_commitment(p, 0), Spend::RoomColony, planned_colony_gold(p));
    }
    /// Whether `p`'s budget carries a colony now as its colony plan weighs it
    /// (colony_affordable); for tests.
    [[nodiscard]] bool colony_affordable_for(const AiPlayer& p) const { return colony_affordable(p, 0); }
    [[nodiscard]] bool war_colony_affordable_for(const AiPlayer& p) const { return war_colony_affordable(p); }
    [[nodiscard]] const City* attack_port_for(AiPlayer& p) { return attack_port(p); }
    [[nodiscard]] std::int32_t war_ships_wanted_for(AiPlayer& p) { return war_ships_wanted(p); }
    [[nodiscard]] bool attack_ok_for(AiPlayer& p, const City& t) {
        std::size_t convoy = 1;
        return attack_ok(p, t, convoy);
    }
    /// The ships attack_ok() would send against city `t`, 0 for no attack; for tests.
    [[nodiscard]] std::size_t attack_convoy_for(AiPlayer& p, const City& t) {
        std::size_t convoy = 1;
        return attack_ok(p, t, convoy) ? convoy : 0;
    }
    /// The Industrialist's fleet rules (fights_on, hull_to_spare, update_fleet_target, order_ship); for tests.
    [[nodiscard]] bool fights_on_for(const AiPlayer& p, const Ship& s) const { return fights_on(p, s); }
    [[nodiscard]] std::uint32_t hull_to_spare_for(const AiPlayer& p, const Ship& s) const {
        return hull_to_spare(p, s);
    }
    void update_fleet_target_for(AiPlayer& p) { update_fleet_target(p); }
    void order_ship_for(AiPlayer& p) { order_ship(p); }
    /// What keeps the Industrialist from an attack (freight_waits) and from a nest (pirate_raid_pays); for tests.
    [[nodiscard]] bool freight_waits_for(const AiPlayer& p) { return freight_waits(p); }
    /// What an attack still at home does about waiting goods; for tests.
    [[nodiscard]] bool frees_for_freight_for(AiPlayer& p, const ShipNote& n) { return frees_for_freight(p, n); }
    void fleet_defense_for(AiPlayer& p) { fleet_defense(p); }
    [[nodiscard]] bool pirate_raid_pays_for(const AiPlayer& p, std::uint16_t island, PlayerId pirates) const {
        return pirate_raid_pays(p, island, pirates);
    }
    /// Whether the warships `p` has free wreck the towers of `t` before they turn away; for tests.
    [[nodiscard]] bool fleet_wrecks_towers_for(AiPlayer& p, const City& t) {
        return plan_shelling(p, t, city_towers(p, t), attack_fleet(p), nullptr).ships != 0;
    }
    /// Sends `p`'s attack on city `t` (start_attack); for tests.
    void start_attack_for(AiPlayer& p, const City& t, std::size_t convoy = 1) { start_attack(p, t, convoy); }
    /// One step of `p`'s look for a city to attack (target_scan); for tests.
    void target_scan_for(AiPlayer& p) { target_scan(p); }
    bool attack_orders_for(AiPlayer& a, std::uint16_t island, const std::vector<PlayerId>& enemies) {
        return attack_orders(a, island, enemies);
    }
    /// The work on `p`'s ship missions, as every 10 s; for tests.
    void missions_for(AiPlayer& p) { missions(p); }
    /// `p`'s attack tries on city `t` (attack_tries) and their end on a landing; for tests.
    [[nodiscard]] std::size_t attack_tries_for(AiPlayer& p, const City& t) { return attack_tries(p, t); }
    void forget_attack_tries_for(AiPlayer& p, PlayerId owner) { forget_attack_tries(p, owner); }
    /// Open1602: whether a computer that pays upkeep adds a unit or tower, `next` its upkeep with
    /// it: below its core army while its civil income carries that, beyond it within three
    /// quarters of its army budget; never in debt, where a war's losses were refilled to the core
    /// on credit and the upkeep took half the civil income (gate f24, l3 g12-404-p3 P7).
    /// Open1602 (Merlin, 2026-11-24): whether a computer whose war lacks `lacking` soldiers for a
    /// party may raise them beyond its army budget: its gold above the broke line pays their upkeep
    /// (`unit_upkeep` each a minute) and its cities' deficit (`net` below zero) for half an hour.
    [[nodiscard]] static bool party_paid(std::int64_t money, std::uint32_t lacking, std::int32_t unit_upkeep,
                                         std::int32_t net) noexcept;
    /// party_paid for `p`'s war party (war_party_lacking).
    [[nodiscard]] bool party_paid(const AiPlayer& p) const;
    /// Open1602: a food producer for a city that makes too little food (food_short), on its own
    /// island before anything else of its order: true if one was planned.
    /// `ahead`: also for a city not yet short, which is to grow.
    bool more_food(AiPlayer& p, const City& c, const CityPlan& r, bool ahead = false);
    /// Before dispatch, mean sailing time across the available fleet.
    [[nodiscard]] std::uint32_t freight_forecast(const AiPlayer& p, const City& from, const City& to);
    /// Open1602: the minimum stocks (City::route_keep) of an improved computer's city where people live, so
    /// that a run loads nothing of what they use in kSpareKeepMinutes; none elsewhere.
    void limit_loads(const AiPlayer& p, City& c) const;
    bool home_supply_route(AiPlayer& p, Ship& s, City& home);
    /// Sends the ship on a one-way run over `stops`.
    void start_freight(AiPlayer& p, const Ship& s, std::span<const RouteStop> stops);
    /// The Industrialist: an idle trade ship takes what the home Kontor offers of tools, alcohol and
    /// bricks to the known partner's Kontor that pays most a minute for it; false when none does.
    bool selling_trip(AiPlayer& p, const City& home);
    /// Improved computers: the own city the next supply run goes to: the one that runs out of a
    /// ware soonest, the home city when none does; none of `refused` but the home city, which stays
    /// the answer when no other is left.
    City* supply_destination(AiPlayer& p, City& home, std::span<const City* const> refused = {});
    /// Improved computers: the urgency of the most urgent ware `c` lacks that no supply ship brings
    /// it yet and that it can get (kNoUrgency for none); of `only` alone when given.
    [[nodiscard]] std::uint64_t supply_need(AiPlayer& p, const City& c, std::uint8_t only = 0);
    /// The Industrialist's: whether the people of `c` run out of `ware`, which they use, within
    /// kHomeFirstMinutes. Building and raw materials never count.
    [[nodiscard]] bool cargo_critical(const AiPlayer& p, const City& c, std::uint8_t ware) const;
    /// Why a ware a city is critically short of (cargo_critical) does not reach it.
    enum class CargoWait : std::uint8_t {
        None,      ///< the city is not critically short of it
        Sailing,   ///< a run brings it
        Missing,   ///< no own city or ship holds any and no partner has a run of it to sell
        Reserved,  ///< own cities hold some, but keep it for themselves or have too little beyond that
        Booked,    ///< other runs load what is free
        Capacity,  ///< cargo is free, no ship is
        Danger,    ///< cargo and ships are free, none of these outguns a danger off the ports
        Ready,     ///< the next run can take it
        Aboard,    ///< only a ship without a run to the city has some, as one that turned from a danger
    };
    /// The Industrialist's diagnosis of `ware` for `to`; changes nothing.
    [[nodiscard]] CargoWait cargo_wait(const AiPlayer& player, const City& to, std::uint8_t ware);
    /// What a route stop still loads of a ware: its `amount` less what is `aboard`, nothing at a
    /// stop a one-way run has `passed`.
    [[nodiscard]] static std::uint32_t still_loads(std::uint32_t amount, std::uint32_t aboard, bool passed) noexcept;
    /// Whether a yard works on the ship it builds: an improved computer pauses it while it calls a
    /// damaged ship in (`calling`) and no repair runs, so that the build leaves the wood to the repair.
    [[nodiscard]] static bool yard_builds(bool improved, bool order, bool repairing, bool calling) noexcept;
    /// Whether a yard starts a repair or calls a damaged ship in: after a stall without material
    /// (`stalled`) an improved computer waits until the yard holds it or the Kontor a cart's load (`supplied`).
    [[nodiscard]] static bool repair_may_start(bool improved, bool stalled, bool supplied) noexcept;
    /// Whether a ship of `health` (of 128) is called to the yard: a damaged one that is idle, any below a
    /// quarter, and an improved computer's off its patrol too, which it sailed damaged for hours.
    [[nodiscard]] static bool yard_calls(bool improved, std::uint32_t health, bool idle, bool patrol) noexcept;
    /// Whether a city leaves a citizens' stage on gold alone (`rich`): the original's computers at
    /// once, an improved computer's once its citizens have begun to come (`risen`).
    [[nodiscard]] static bool gold_exit(bool improved, bool rich, bool risen) noexcept;
    /// Whether a city at stage citizens moves on: its citizens are there, and it holds the gold or
    /// (an improved computer) earns.
    [[nodiscard]] static bool citizens_rise(bool citizens, bool gold, bool earning) noexcept;
    [[nodiscard]] static bool may_add_unit(bool below_core, std::int64_t money, std::int32_t next, std::int32_t civil,
                                           std::int32_t budget) noexcept;
    /// content_without at tax rate `rate`.
    [[nodiscard]] static bool content_at(const City& c, const assets::ResidentClass& rc, std::size_t missing,
                                         std::uint8_t rate);
    /// Whether class `k` of `c` is fully content (satisfaction_of at its tax rate) with `missing`
    /// of its goods not supplied at all and the rest fully: a house rises only so.
    [[nodiscard]] static bool content_without(const City& c, const assets::ResidentClass& rc, std::size_t k,
                                              std::size_t missing);
    using WareSet = std::array<bool, 256>;
    /// The wares `player`'s cities sold in the last hour, by their goods statistics (GoodsLedger,
    /// the window "Warenbilanz" a player reads): a buyer takes them, so in debt they earn gold.
    [[nodiscard]] static WareSet sold_wares(const World& world, PlayerId player);
    /// Whether a producer of type `b` may be torn down in debt when its ware is not in `keep`:
    /// workshops, mines, pastures, hunters and fishers. A farm with fields only goes off
    /// (production_switches): torn down, its fields would be swept with it and cost the whole
    /// plantation again once the ware sells or is wanted (gate f25, g4-202 P1).
    [[nodiscard]] static bool may_shed(const assets::BuildingType& b, const WareSet& keep) noexcept;
    /// Whether gold `money` that changes by `net` a minute is gone within the hour a building is
    /// weighed over (worth_demolishing): from then on costs nobody needs are cut (issue 1045).
    [[nodiscard]] static bool heading_for_debt(std::int64_t money, std::int64_t net) noexcept;
    /// Whether a luxury crop is planted on an island of `fertility` (island_fertility): where it
    /// grows fully; where it grows half only as a last resort: while the computer's cities lack
    /// its good now (`lacking`, goods_short), trade does not cover it (`traded`: a partner offers
    /// it and the city has not run dry), no island that grows it fully is open for a colony
    /// (`colony`, fertile_island_open), and it can pay for the plantation now (`pays`).
    [[nodiscard]] static bool plants_on(std::uint32_t fertility, bool lacking, bool traded, bool colony,
                                        bool pays) noexcept;
    /// Whether a crop that grows here at `fertility` is planted while another crop for the same
    /// good grows here at `other` (island_fertility; 0: none): one that grows only half waits for
    /// one that grows fully, as wine at 50 % for sugar cane at 100 %, both for alcohol (feedback
    /// 17: three vineyards at half the yield and no rum).
    [[nodiscard]] static bool half_crop_planted(std::uint32_t fertility, std::uint32_t other) noexcept;
    /// Whether an improved computer plants a field on a tile that is neither meadow, tree nor
    /// ruin (fill_fields): bare ground without a ware (`tile_kind`, `ware` of its Tile), as the desert
    /// marks are, where the field would bear (`bears`, tile_fertile_at) and a player may plant too.
    /// The original's computers leave such tiles out; with "Fertile" every one of them bears, and
    /// the plantations stood with gaps (feedback 17).
    /// K3: whether an unclaimed tile counts as land for a farm (field_land): open ground a field
    /// may take, and for a crop only where it bears.
    [[nodiscard]] static bool field_open(bool crop, bool unclaimed, bool plantable, bool bears) noexcept;
    [[nodiscard]] static bool bare_ground_planted(bool improved, std::int32_t tile_kind, std::uint8_t ware,
                                                  bool bears) noexcept;
    /// The same for tile `t` at (x, y) of the computer's island and a field of `field_ware`, for an
    /// improved computer with "Fertile" only (Rules::fertile_fields), on dry ground only (a
    /// Randwachs below the full); asks tile_fertile_at only for that ground.
    [[nodiscard]] bool bare_ground_planted(const AiPlayer& p, const Tile& t, std::int32_t x, std::int32_t y,
                                           std::uint8_t field_ware) const;
    /// Whether a field of `field_ware` bears at (x, y) of the computer's island: a crop where
    /// tile_fertile_at says so, trees and grass everywhere (they never wither).
    [[nodiscard]] bool field_bears(const AiPlayer& p, std::uint8_t field_ware, std::int32_t x, std::int32_t y) const;
    /// The least size classes (island_size) a computer's first island drawn at random takes, in
    /// turn until one finds a free island: the medium and larger ones first, then any; for
    /// FirstIsland::LargeAtRandom the largest class free (`largest`) first.
    [[nodiscard]] static std::array<std::uint32_t, 2> first_island_sizes(FirstIsland choice,
                                                                         std::uint32_t largest) noexcept;
    /// Whether another player's city leaves room to found beside it: not an island the original keeps
    /// off (`kept_off`), enough free land (`room`), and the owner has two cities or more and its city
    /// no people yet, unless the improved computer chose the island as contested (`contested`).
    [[nodiscard]] static bool leaves_room(bool kept_off, bool contested, bool small_owner, bool room,
                                          bool populated) noexcept;
    /// Whether an island's `free` land leaves room to found beside another city (blocker).
    [[nodiscard]] static bool room_beside(std::uint32_t free) noexcept;
    /// The least size class of an island the search takes for a computer with `cities` cities.
    [[nodiscard]] static std::uint32_t colony_size_class(std::uint32_t cities) noexcept;
    /// Whether a computer takes an island below colony_size_class for its gold (gold_islet): an
    /// improved computer, not the pirates, with a city (`cities`) to found a colony from, and a free
    /// gold vein there it knows of (`gold`).
    [[nodiscard]] static bool islet_for_gold(bool improved, bool pirates, std::uint32_t cities,
                                             std::uint32_t size_class, bool gold) noexcept;
    /// Whether improved pirates pass over an island in their search: one they turned back from
    /// lately (`left`) or whose cities leave no room (`blocked`); the original's pirates never do.
    [[nodiscard]] static bool pirate_island_skipped(bool improved, bool left, bool blocked) noexcept;
    /// Whether a ship with `soldiers` aboard is kept out of the idle ships (improved computers).
    [[nodiscard]] static bool troops_aboard_idle(bool improved, std::uint32_t soldiers) noexcept;
    /// Improved computers: the island search may pick an island below the city limit, or above it
    /// one its war freed (`freed`: one is still free, `chosen_freed`: this one).
    [[nodiscard]] static bool beyond_limit(bool below_limit, bool freed, bool chosen_freed) noexcept;
    /// Improved computers: a war is started only when the computer could settle the island a razed
    /// city frees: `room` below its city limit and a colony its budget accepts (`affordable`).
    [[nodiscard]] static bool war_settles(bool room, bool affordable) noexcept;
    /// Whether `held` of a good (1/32 t) covers a `shortfall` (1/32 t a minute) for `minutes`.
    [[nodiscard]] static bool stock_covers(std::uint32_t shortfall, std::uint64_t held, std::uint64_t minutes) noexcept;
    /// Whether a home short `shortfall` of food a minute still feeds itself: the aggressor's from
    /// its stock `held` for `minutes`, any other's only without a shortfall.
    [[nodiscard]] static bool home_fed(bool aggressor, std::uint32_t shortfall, std::uint64_t held,
                                       std::uint64_t minutes) noexcept;
    /// Improved computers: a war for a crop island makes sense when the cities lack the crop's good
    /// (`lacking`), the computer could found the colony on the freed island (`settles`: below its
    /// city limit and the budget accepts it), and no free island grows the crop (`free`).
    [[nodiscard]] static bool crop_war_motive(bool lacking, bool settles, bool free) noexcept;
    /// Whether need_public builds the public building of slot `which` also where houses lack it:
    /// `cov` from its order, always for the chapel, the gallows and the fire brigade, and for an
    /// improved computer's doctor (p48).
    [[nodiscard]] static bool checks_coverage(bool improved, std::uint8_t which, bool cov) noexcept;
    /// Whether house `h` of city `c` is one the plague can break out in and no doctor covers (p48).
    [[nodiscard]] static bool lacks_doctor(const House& h, const City& c) noexcept;
    /// Whether `lacking` such houses open the doctor again: as many as its site must newly cover.
    [[nodiscard]] static bool doctor_gap(std::int32_t lacking, std::int32_t min_houses) noexcept;
    /// Open1602 (PB.7c): whether a coverage gap opens the slot again: not once its site search found
    /// no site that reaches the slot's houses through all its tries (fail_level 2; t7c: the gap is
    /// counted over the whole city, a site must reach min_houses of it, and the search was planned
    /// again every few seconds for an hour).
    [[nodiscard]] static bool gap_reopens(bool gap, std::uint16_t fail_level) noexcept;
    /// Whether a doctor in a house's place pays: it reaches `houses` without one, at least the
    /// `min_houses` of its site, whose people (`covered`) outnumber the house's (`lost`).
    [[nodiscard]] static bool swap_pays(std::int32_t houses, std::uint64_t covered, std::uint32_t lost,
                                        std::int32_t min_houses) noexcept;
    /// Of two such houses, the one whose doctor reaches more houses, of as many the one with fewer people.
    [[nodiscard]] static bool swap_prefers(std::int32_t houses, std::uint32_t lost, std::int32_t best_houses,
                                           std::uint32_t best_lost) noexcept;
    /// Whether a long new road (road_three) lets a slot search its sites again. Improved
    /// computers: not a tower, nor an iron mine or a doctor whose search failed through (a doctor
    /// fails through after a house pulled down for it could not take it, service_swap).
    [[nodiscard]] static bool road_resets(bool improved, std::size_t slot, std::uint16_t fail_level) noexcept;
    /// Whether the ore in store (stock, 1/32 t) holds the iron mine back: only the original's
    /// computers wait while it reaches limit.
    [[nodiscard]] static bool ore_in_store_waits(bool improved, std::uint32_t stock, std::uint32_t limit) noexcept;
    /// Improved computers: whether its cities lack a crop's good for a war: used beyond what they
    /// make (`short_of`), none of its islands grows a crop for it (`grown`, crop_available), and a
    /// city that uses it has none (`dry`).
    [[nodiscard]] static bool crop_lacking(bool short_of, bool grown, bool dry) noexcept;
    /// Improved computers' first castle (t64): a rival `near` it and not at `peace` shows a stronger
    /// army (`theirs`, as seen) than its `own`.
    [[nodiscard]] static bool outmatched_by(bool near, bool peace, std::uint32_t theirs, std::uint32_t own) noexcept;
    /// Improved computers: a ship under the white flag takes no order while a pirate is near.
    [[nodiscard]] static bool flag_keeps(bool improved, bool held, bool pirate_near) noexcept;
    /// The pause after a search that found no island before the next colony ship is loaded.
    [[nodiscard]] static std::uint64_t search_pause(bool improved) noexcept;
    /// The soldiers storm_needs asks for: of a party of n with `health` in all, against towers of
    /// `threat` (1/32 HP a second) that take `work` unit-ms, after `walk` ms under their fire.
    /// SIZE_MAX if no party is large enough.
    [[nodiscard]] static std::size_t storm_party(std::uint64_t health, std::uint64_t n, std::uint64_t work,
                                                 std::uint64_t threat, std::uint64_t walk) noexcept;
    /// Of `soldiers` for an attack without towers over the landing, how many stay at home: a third,
    /// as long as kLeastParty go.
    [[nodiscard]] static std::size_t attack_keeps(std::size_t soldiers) noexcept;
    /// The same of `p`'s; while it presses an enemy team no more than the soldiers it sees of that
    /// team, but at least kColonyGuard.
    [[nodiscard]] std::size_t attack_keeps(const AiPlayer& p, std::size_t soldiers) const;
    /// Whether a party of `party` storms towers that take `needs` (storm_needs) with a quarter to spare.
    [[nodiscard]] static bool raid_strong(std::size_t party, std::size_t needs) noexcept;
    /// Improved computers: whether a pirate ship `distance` tiles off keeps a held ship waiting:
    /// within 24 tiles, unless it lies at its own nest.
    [[nodiscard]] static bool pirate_threat(bool at_nest, std::int32_t distance) noexcept;
    /// The ships' missions of `p`, once (missions()); for tests.
    void run_missions(AiPlayer& p) { missions(p); }
    /// The orders of `a`'s soldiers on `island` against `enemies`, once (attack_orders); for tests.
    bool run_attack_orders(AiPlayer& a, std::uint16_t island, const std::vector<PlayerId>& enemies) {
        return attack_orders(a, island, enemies);
    }
    /// Open1602: the fleet attack_ok weighs the shelling of a city's towers with: the one
    /// shell_towers will have, the warships free then (free_warships) without the troop ship (the
    /// first landing ship), or the troop ship alone when none is.
    [[nodiscard]] std::vector<Ship*> attack_fleet(AiPlayer& p);
    /// Open1602: the ids of the ships a convoy may take, in the order it takes them (landing_ships).
    [[nodiscard]] std::vector<std::uint32_t> landing_ship_ids(AiPlayer& p) {
        std::vector<std::uint32_t> out;
        for (const Ship* s : landing_ships(p)) {
            out.push_back(s->id);
        }
        return out;
    }
    /// Open1602: how many hostile towers lie in the way of a party from cell (cx, cy) to city `c`
    /// (towers_over_way).
    /// Improved computers: soldiers unloaded from `s` now land where they get to a city of `owner`
    /// (lands_toward).
    [[nodiscard]] bool lands_on_target(const AiPlayer& p, const Ship& s, PlayerId owner) const;
    /// Improved computers: open water within the unload range from which soldiers land so.
    [[nodiscard]] std::optional<Target> target_landing_water(const AiPlayer& p, const Ship& s, PlayerId owner) const;
    [[nodiscard]] std::size_t towers_in_the_way(const AiPlayer& p, const City& c, std::int32_t cx,
                                                std::int32_t cy) const;
    /// Open1602 (3b): with `s`, a covering tower it can shell (shells_from_water) when a beach is free.
    [[nodiscard]] std::optional<std::pair<std::int32_t, std::int32_t>> breach_target(const AiPlayer& p, const City& c,
                                                                                     const Ship* s = nullptr) const;
    [[nodiscard]] std::optional<std::pair<std::int32_t, std::int32_t>> landing_blocker(const AiPlayer& p,
                                                                                       const City& c) const;
    void log_sealed(const AiPlayer& p, const City& c, std::uint32_t beaches) const;
    /// Open1602: a wall standing on the beach, and the ruin it leaves when shot down.
    [[nodiscard]] bool beach_wall(std::uint16_t island, std::uint32_t x, std::uint32_t y) const;
    [[nodiscard]] bool beach_gap(std::uint16_t island, std::uint32_t x, std::uint32_t y) const;
    /// Whether ship `s` sent on `mission` fights on its way (an attack move): raids, attacks and
    /// landings of improved computers, not while soldiers are aboard (TM).
    [[nodiscard]] bool attack_move_for(const Ship& s, std::uint8_t mission) const;
    /// Open1602 (BD): when no tile `soldiers` (of `p`, at city `c`) can walk to lies within boarding
    /// range of ship `s`, water the ship can sail to, near to it, from which one does; nothing when one
    /// does now or no such water is found.
    [[nodiscard]] std::optional<Target> boarding_water(const AiPlayer& p, const Ship& s, const City& c,
                                                       const std::vector<std::uint32_t>& soldiers) const;
    /// The same for soldiers on `island`, wherever they stand.
    [[nodiscard]] std::optional<Target> boarding_water(const AiPlayer& p, const Ship& s, std::uint16_t island,
                                                       const std::vector<std::uint32_t>& soldiers) const;
    /// Whether `a` can send its ship `s` on an errand to `at`: free, or empty on a supply run that is
    /// not urgent; its note, else null.
    [[nodiscard]] const ShipNote* errand_note(const AiPlayer& a, const Ship& s,
                                              std::pair<std::int32_t, std::int32_t> at) const;
    /// Open1602 (issue 1235): whether `a` takes the razed city `c` over instead of razing its houses:
    /// a ship is under way for it (kMissionTakeover), or one can be sent now.
    bool takes_over(AiPlayer& a, const City& c);
    /// What the ship of a takeover loads.
    [[nodiscard]] BuildBill takeover_goods() const;
    /// Open1602: whether a computer of a fixed team lost its last city and has not the goods aboard,
    /// or not the gold, to found another: it gives its ships up (logistics).
    [[nodiscard]] bool beaten(const AiPlayer& p);
    void give_up(AiPlayer& p);  ///< scuttles its ships
    /// The ship of a takeover (takes_over) has stopped: it loads at home or builds the Kontor.
    void takeover(AiPlayer& p, Ship& s, ShipNote& n);
    /// Open1602 (feedback 22): sends `a`'s free ship nearest to `soldiers`, stranded on `island`, to
    /// fetch them (kMissionFetch), unless one is on its way.
    void fetch_stranded(AiPlayer& a, std::uint16_t island, const std::vector<std::uint32_t>& soldiers);
    /// Whether one is on its way there, and whether `soldiers` can walk aboard `s` where it lies.
    [[nodiscard]] bool fetches(const AiPlayer& a, std::uint16_t island) const;
    [[nodiscard]] bool boards_here(const AiPlayer& p, const Ship& s, std::uint16_t island,
                                   const std::vector<std::uint32_t>& soldiers) const;
    /// Has ships fetch the garrisons of quiet colonies, but for kColonyGuard, to the attack port.
    void fetch_garrisons(AiPlayer& p);
    /// The fetch at the water off them: orders them aboard, then frees the ship.
    void fetch_aboard(AiPlayer& p, Ship& s, ShipNote& n);
    /// Open1602 (F4): whether units released from `p`'s castle `e` on `island` can walk from the
    /// cell they step out on to the city's Kontor (true too where the check does not apply).
    [[nodiscard]] bool way_out(const AiPlayer& p, std::uint16_t island, const CastleEntry& e) const;
    /// Builds a road through the trees and fields that shut that way out off.
    void open_way(AiPlayer& p, std::uint16_t island, const CastleEntry& e);

    friend class View;
    friend struct SupplyTest;

private:
    // ---- ai_core.cpp ----
    void step(AiPlayer& p);
    void run_task(AiPlayer& p);
    void root(AiPlayer& p);
    [[nodiscard]] std::uint8_t top(const AiPlayer& p) const;
    void pop(AiPlayer& p);
    void clear_stack(AiPlayer& p);
    bool push(AiPlayer& p, std::uint8_t task, bool force);
    bool city_valid(AiPlayer& p, bool clear);
    void check_city_loss(AiPlayer& p);
    void choose_home(AiPlayer& p);
    void take_original_jobs(AiPlayer& p);
    CommandResult execute(const Command& command);
    /// Debug trace to stderr when O1602_AI_LOG is set.
    void log(const AiPlayer& p, const char* format, ...) const O1602_PRINTF_FORMAT(3, 4);
    [[nodiscard]] static bool logging() noexcept;
    /// For the log (P1.5b): a choice that counts another player's cities as seen and would have gone
    /// the other way with all of them.
    void log_seen_cities(const AiPlayer& p, PlayerId owner, std::uint16_t island, const char* where) const;
    /// P0.2: one log line for a decision a computer takes, of `kind` (build, colony plan, found,
    /// supply), for `candidate` (a building id, a crop, a ware) in city `island`/`city` (-1: none),
    /// with what it expects: the costs and value of `c` over the budget's horizon, and `amount`
    /// (1/32 t) for a run of goods of `ware` (for a building: the good it makes), and the city `to`
    /// whose people it is for, when that is another city (a colony's: the home city colony_rank
    /// weighs it for). Each line carries an id, game ms and
    /// a count within that ms, that a later step pairs with what came of it (P0.3). Logging only: it changes nothing.
    void log_decision(const AiPlayer& p, const char* kind, std::uint32_t candidate, std::int32_t island,
                      std::int32_t city, const Commitment& c, std::uint8_t ware = 0, std::uint32_t amount = 0,
                      const City* to = nullptr) const;
    /// P0.3: every ten minutes of game time, for the log, what came of a player's decisions so far:
    /// its gold, and for each own city its people, taxes and running costs a minute and, for each
    /// good, what was made, shipped in or bought, used by its people and asked for by them in the
    /// last ten minutes, and its stock now.
    /// tools/measure/outcomes.py pairs these with the decision lines. Logging only.
    void track(const AiPlayer& p) const;
    /// P2.4: a city's goods movements of the last minutes by kind ("track flows"). Logging only.
    void log_flows(const AiPlayer& p, const City& c, std::uint32_t minutes) const;
    /// P3.1: the city's next stage (ai_stage.hpp) with its next class's goods now and at the horizon. Logging only.
    void log_next_stage(const AiPlayer& p, const City& c, const CityProjection& f) const;
    /// Open1602 (P2.4): logs project_city of each own city at every `every` minutes of the budget's horizon.
    /// `kontors` is the own cities' share of the trade balance now (P2.6).
    void log_projection(const AiPlayer& p, std::uint32_t every, std::int64_t kontors) const;
    /// P0.2: colony_commitment for the log, with the caches it may fill put back as they were, so
    /// that a later check in the same step works them out as it would have without the log.
    [[nodiscard]] Commitment logged_commitment(const AiPlayer& p, std::uint8_t crop) const;
    /// P2.7: for the log, what an action is worth to city `c`: its goods `extra` and its costs `commit`
    /// in action_value, at every ten minutes of the budget's horizon, beside the decision's line.
    /// With `source` (an own city the goods come from), its loss `taken` is added (add_value).
    /// P3.2: what public building `b` of slot `slot`, which lets houses rise into class `cls`, is
    /// worth to the city tended (`c`), placed at its town zone's middle: action_value at the budget's
    /// horizon and the colony patience rule's verdict on it. Only the log.
    void log_rise_value(AiPlayer& p, const City& c, const assets::BuildingType& b, std::uint8_t slot, std::size_t cls);
    /// Returns the value of a written line, so that the caller need not forecast it again; none for a skipped one.
    std::optional<ActionValue> log_value(const AiPlayer& p, const char* kind, const City& c,
                                         std::span<const Inflow> extra, const Commitment& commit,
                                         const City* source = nullptr, std::span<const Inflow> taken = {},
                                         std::span<const Sheet::Producer* const> planned = {},
                                         const ColonyUpkeep* derived = nullptr) const;
    /// P2.7: what a colony of `crop` brings the home city: the home's demand of the crop's good it
    /// does not get (Demand less Residents over the budget's horizon), from the colony's delivery on.
    /// The good a colony's crop opens a class with, 0 for one that opens none (ore, gold, and cotton,
    /// whose wool comes from sheep too).
    [[nodiscard]] std::uint8_t crop_good(std::uint8_t field) const;
    [[nodiscard]] Inflow colony_inflow(const City& home, std::uint8_t crop, const Commitment& c) const;
    /// Whether `crop`'s good is used in `p`'s home city beyond what it makes now.
    [[nodiscard]] bool home_short_of_crop(const AiPlayer& p, std::uint8_t crop) const;
    /// So too with what its people use once they rise to their next class (demand_ahead).
    [[nodiscard]] bool home_wants_crop(const AiPlayer& p, std::uint8_t crop) const;
    /// P2.8: colony_inflow as the action list a colony is (colony_bundle), for the home city.
    [[nodiscard]] ColonyBundle colony_bundle(const City& home, std::uint8_t crop, Commitment& c) const;
    /// The computer log only: a report of each city every half hour of game time.
    void report(AiPlayer& p);

    // ---- ai_world.cpp ----
    [[nodiscard]] Tile tile(std::uint16_t island, std::int32_t x, std::int32_t y) const;
    /// `tile` of cell `c` at (x, y), which the caller found on the map.
    [[nodiscard]] Tile tile_of(const MapCell& c, std::int32_t x, std::int32_t y) const;
    [[nodiscard]] bool inside(std::uint16_t island, std::int32_t x, std::int32_t y) const;
    [[nodiscard]] const WorldIsland& island_of(std::uint16_t island) const { return m_world.islands()[island]; }
    [[nodiscard]] City* city(std::uint16_t island, std::uint8_t index) { return m_world.city(island, index); }
    [[nodiscard]] const City* city(std::uint16_t island, std::uint8_t index) const {
        return m_world.city(island, index);
    }
    [[nodiscard]] City* current_city(AiPlayer& p);
    [[nodiscard]] const City* current_city(const AiPlayer& p) const;
    [[nodiscard]] City* home_city(AiPlayer& p);
    [[nodiscard]] CityPlan& plan_of(AiPlayer& p, std::uint16_t island, std::uint8_t city);
    [[nodiscard]] CityPlan* current_plan(AiPlayer& p);
    [[nodiscard]] Player& player(const AiPlayer& p) {
        Player* pl = m_world.player(p.player);
        return pl != nullptr ? *pl : m_nobody;
    }
    [[nodiscard]] const Player& player(const AiPlayer& p) const {
        const Player* pl = m_world.player(p.player);
        return pl != nullptr ? *pl : m_nobody;
    }
    [[nodiscard]] std::uint32_t own_city_count(PlayerId owner) const;
    /// Inhabitants of classes `from` and higher (compares with it).
    [[nodiscard]] std::uint32_t population(const City& c, std::size_t from = 0) const;
    [[nodiscard]] bool has_population(const City& c, std::size_t from, std::uint32_t n) const {
        return population(c, from) >= n;
    }
    /// Demand of a city for a consumer good, 1/32 t per minute.
    [[nodiscard]] std::uint32_t demand(const City& c, std::uint8_t ware) const;
    /// Open1602: what the producers of `ware` in a city make, 1/32 t per minute, as their
    /// statistics show (half their full rate for one that has run for less than a minute).
    [[nodiscard]] std::uint32_t supply(const City& c, std::uint8_t ware) const;
    /// Open1602: whether a city's producers make less food than its people eat and its stock lasts
    /// less than kFoodAheadMinutes at that shortfall, whatever its ships may yet bring.
    [[nodiscard]] bool food_behind(const City& c) const;
    /// Open1602: whether a city makes too little food for more inhabitants: with less than
    /// kFoodStock in stock, its own producers make less than its inhabitants eat and a margin.
    [[nodiscard]] bool food_short(const City& c) const;
    /// Open1602: whether a city has so much of `ware` that more producers of it would only fill
    /// the warehouse (kFullStock of its room).
    [[nodiscard]] bool stock_full(const City& c, std::uint8_t ware) const;
    [[nodiscard]] std::uint32_t kontor_level(const City& c) const;
    /// Tiles of the city's Kontor each way (its record's size).
    [[nodiscard]] std::int32_t kontor_size(const City& c) const;
    /// Markets and Kontors of a city (markets alone without `kontors`: a raid's goals) and all its buildings.
    [[nodiscard]] std::uint32_t market_count(const City& c, bool kontors = true) const;
    [[nodiscard]] std::uint32_t building_count(const City& c) const;
    /// Usable land of a city: the island's tiles minus those of other cities, coast, rock and
    /// rivers; `percent` out.
    [[nodiscard]] std::uint32_t free_land(std::uint16_t island, std::uint8_t city, std::uint32_t* percent) const;
    /// Civilisation level 0..4: highest of INFRA_STUFE_2D, 3C, 4B, 5A unlocked.
    [[nodiscard]] std::uint32_t civ_level(const AiPlayer& p) const;
    [[nodiscard]] bool unlocked(const AiPlayer& p, const assets::BuildingType& b) const;
    /// Money and goods of the current city cover the building.
    [[nodiscard]] bool affordable(const AiPlayer& p, const City& c, const assets::BuildingType& b) const;
    /// First producer of `ware` from `raw`: the table the original builds at AI_Init.
    [[nodiscard]] const assets::BuildingType* producer(std::uint8_t ware, std::uint8_t raw) const;
    [[nodiscard]] const assets::BuildingType* by_id(std::uint32_t id) const { return m_buildings.by_id(id); }
    /// The level `player` plays at: its own (Player::ai_level), else the game's.
    [[nodiscard]] std::uint8_t difficulty(PlayerId player) const {
        const Player* p = m_world.player(player);
        return p != nullptr && p->ai_level != 0 ? static_cast<std::uint8_t>(p->ai_level - 1)
                                                : m_world.game_settings().difficulty;
    }
    [[nodiscard]] std::uint64_t now_ms() const { return m_world.time_ms(); }
    [[nodiscard]] Random& rng() { return m_world.random(RandomStream::Ai); }
    /// Rules::bugs.classic_ai: the original's computer players with their bugs S-097 to S-099.
    [[nodiscard]] bool classic() const;
    [[nodiscard]] bool is_settler(PlayerId owner) const;
    /// Improved computers (not Rules::bugs.classic_ai) reckon with every other player, the other
    /// computers too, not only with the humans: an army by their inhabitants and their rivals'
    /// armies, castles as their home city grows (Balance's [computer_military]).
    [[nodiscard]] bool rivals() const;
    /// The money and goods the original's computers get from nowhere (cheats(), Balance's
    /// [computers]): only the original's computers (Rules::bugs.classic_ai) get them.
    [[nodiscard]] bool gifts() const;
    [[nodiscard]] std::uint32_t island_size(std::uint16_t island) const;
    /// The part of the map an island's middle lies in when the pirates aim for `nests` nests.
    [[nodiscard]] std::uint32_t island_region(std::uint16_t island, std::uint32_t nests) const;
    /// Goods into or out of a city without a trade (building costs, subsidies).
    void add_goods(City& c, std::uint8_t ware, std::uint32_t amount);
    std::uint32_t reserve_goods(const AiPlayer& p, City& c, std::uint8_t ware, std::uint32_t amount);
    /// Behind the leading human, threatened.
    [[nodiscard]] bool behind(const AiPlayer& p) const;
    [[nodiscard]] bool outmatched(const AiPlayer& p);
    [[nodiscard]] bool threatened(const AiPlayer& p) const;
    /// A scenario keeps the computer from building while it is at peace with every human;
    /// ends the switch when it is not.
    bool peaceful(AiPlayer& p);
    /// Task 5 in the tutorial: only the money.
    void tutorial_money(AiPlayer& p);
    /// The world is the tutorial (TIMERS +0xA5): its computers stay as they are.
    [[nodiscard]] bool tutorial() const noexcept { return m_world.game_settings().tutorial; }
    [[nodiscard]] std::uint32_t army_strength(PlayerId owner) const;
    [[nodiscard]] std::uint32_t total_population(PlayerId owner) const;

    // ---- ai_settle.cpp ----
    struct TimberBill {
        BuildBill goods;
        std::int64_t upkeep = 0;
        void add(const assets::BuildingType& b, std::uint32_t n = 1) {
            for (; n != 0; --n) {
                goods.add(b.build_cost);
                upkeep += b.running_cost;
            }
        }
    };
    void pick_island(AiPlayer& p);
    /// Industrialist: sends the ship that founded the home city on to found the timber outpost, with
    /// the materials of its Kontor and foresters, while the home city keeps those of its opening and
    /// the budget carries both. True once the ship is under way.
    bool start_timber_trip(AiPlayer& p, City& c, const CityPlan& r);
    /// One look of the timber trip at every look of a city's order, as want_colony gives a colony's
    /// ship; true when a task of it comes first.
    bool go_on_timber_trip(AiPlayer& p);
    /// The timber outpost's gold, materials and running costs: its Kontor and kTimberForesters.
    [[nodiscard]] TimberBill timber_bill() const;
    [[nodiscard]] Commitment timber_commitment() const;
    /// The Industrialist's next colony only replaces the ore of its capital's toolsmith (needs_ore_colony).
    [[nodiscard]] bool ore_outpost_due(const AiPlayer& p) const;
    /// The least such an outpost takes: Kontor, market and mine. The home city's goods count no gold.
    [[nodiscard]] Commitment ore_outpost_commitment() const;
    /// The gold kept for the planned colony: an ore outpost's own bill, else colony_money.
    [[nodiscard]] std::int64_t planned_money(const AiPlayer& p) const;
    /// Whether the timber outpost's ship reaches the island within kTimberSailSeconds of the home city.
    [[nodiscard]] bool timber_near(AiPlayer& p, std::uint16_t island);
    /// The home city builds no further forester: its timber outpost keeps it in wood.
    [[nodiscard]] bool timber_covers(const AiPlayer& p, const City& home, const CityPlan& r) const;
    /// The plan of the timber outpost (stage::kTimber), null without one.
    [[nodiscard]] const CityPlan* timber_outpost(const AiPlayer& p) const;
    /// The search for the timber outpost's island is under way (Settlement::crop is kTree).
    [[nodiscard]] static bool timber_trip(const AiPlayer& p) { return p.settle.active && p.settle.crop == ware::kTree; }
    /// Whether the timber outpost's island grows `crop`.
    [[nodiscard]] bool timber_grows(const AiPlayer& p, std::uint8_t crop) const;
    /// The cities of `p` without its timber outpost.
    [[nodiscard]] std::uint32_t settled_cities(const AiPlayer& p) const;
    /// Industrialist without a city: its ship looks on for a better first island than it knows.
    [[nodiscard]] bool scouts_first_site(AiPlayer& p);
    /// Industrialist: `island` still has room for a colony the search takes (colony_island_open).
    [[nodiscard]] bool supplier_room(const AiPlayer& p, std::uint16_t island, std::uint8_t crop) const;
    /// Industrialist: what the home city's people who use `good` would pay less one class down, by
    /// the share its cities lack.
    [[nodiscard]] std::int64_t shortage_value(const AiPlayer& p, const City& home, std::uint8_t good) const;
    /// Open1602: an improved Industrialist without a city founds from its ship by first_site_order.
    [[nodiscard]] bool ranks_first_site(AiPlayer& p);
    /// The largest stretch of free land without a break on `island`, in tiles.
    [[nodiscard]] std::uint32_t unbroken_land(std::uint16_t island);
    /// Whether that is room for the Industrialist's first city, at a search for `need` tiles.
    [[nodiscard]] bool first_site_room(std::uint16_t island, std::int32_t need);
    /// The islands in the order the Industrialist's first search tries them: unbroken land first,
    /// then a quarry slope and the number of ore veins as tie-breaks among those within
    /// kFirstSiteBand of the most land.
    [[nodiscard]] std::vector<std::uint16_t> first_site_order(AiPlayer& p, bool for_goal);
    /// Whether pick_island takes `island` for a colony growing `crop` (0: any) with `need` tiles of
    /// free land.
    [[nodiscard]] bool colony_island(AiPlayer& p, std::uint16_t island, std::uint8_t crop, std::int32_t need,
                                     bool for_goal);
    /// The island the scenario chose for the first city of `p` (Player::first_island), if it may
    /// still have one there; a random choice is drawn now. Nothing: the search as always.
    [[nodiscard]] std::optional<std::uint16_t> first_island_choice(AiPlayer& p);
    /// Whether another computer goes to `island` or the scenario chose it for one.
    [[nodiscard]] bool first_island_aimed(const AiPlayer& p, std::uint16_t island) const;
    /// Whether `island` is the one the scenario chose for `p`; the choice is spent then.
    bool spend_first_island(AiPlayer& p, std::uint16_t island);
    [[nodiscard]] bool knows_island(const AiPlayer& p, std::uint16_t island) const;
    /// Improved computers: the computer gave a city up on the island in the last 45 minutes.
    [[nodiscard]] bool left_lately(AiPlayer& p, std::uint16_t island);
    /// An island `p` turned back from or gave a city up on within kLeftIslandMs, with or without a
    /// home city (left_lately asks for one).
    [[nodiscard]] bool left_recently(AiPlayer& p, std::uint16_t island);
    [[nodiscard]] bool knows_crops(const AiPlayer& p, std::uint16_t island) const;
    [[nodiscard]] Ship* explorer(AiPlayer& p);
    [[nodiscard]] bool exploring(AiPlayer& p);
    bool explore_next(AiPlayer& p);
    /// Open1602 (D2): whether pick_island's search can found a colony for `crop` (0: any), on an
    /// island it takes or one it still explores.
    [[nodiscard]] bool colony_reachable(AiPlayer& p, std::uint8_t crop);
    /// colony_island's test without the islands left lately.
    [[nodiscard]] bool colony_island_open(const AiPlayer& p, std::uint16_t island, std::uint8_t crop, std::int32_t need,
                                          bool for_goal, bool below_limit) const;
    /// Whether explore_next would sail to `island` while the search looks for `crop` (0: any).
    [[nodiscard]] bool explore_candidate(const AiPlayer& p, std::uint16_t island, std::uint8_t crop) const;
    /// The open water on the rim of the island's rectangle nearest to the ship, if nearer than
    /// `best` (squared tiles, < 0: any); updates `best`.
    bool rim_goal(const Ship& ship, std::uint16_t island, std::int64_t& best, Target& goal) const;
    /// Improved computers: an idle ship sails to the nearest island nobody of theirs explored.
    void scout(AiPlayer& p);
    /// Open1602: sends an improved computer's ship without a job on patrol round its home island.
    void guard_idle_ship(AiPlayer& p, bool healthy);
    /// Open1602 (step 6): free armed ships against a hostile fleet off an own island (kMissionDefend).
    void fleet_defense(AiPlayer& p);
    /// The strength (ship_strength, the seen cannons) of the armed ships of players at war with `p`
    /// within `ring` tiles of the island, and the one nearest its middle (nullptr: none); for the
    /// Industrialist the biggest warship, the nearest of equals. With `pirates` the pirates' ships
    /// instead, but those at their nest. With `open_sea` that one only out of its towers' reach.
    [[nodiscard]] std::pair<std::uint32_t, const Ship*> hostile_fleet(const AiPlayer& p, std::uint16_t island,
                                                                      std::int32_t ring, bool pirates = false,
                                                                      bool open_sea = false) const;
    /// Whether a hostile tower on `island` reaches the half-tile cell, or comes within `beyond8` (1/8
    /// tile) of reaching it.
    [[nodiscard]] bool under_tower(const AiPlayer& p, std::uint16_t island, std::int32_t cx, std::int32_t cy,
                                   std::int32_t beyond8 = 0) const;
    /// Whether goods, not soldiers, are aboard.
    [[nodiscard]] static bool has_goods(const Ship& s);
    /// Industrialist: its warships against the enemy's fleet and yards in its own war (fleet_sweep).
    void fleet_sweep(AiPlayer& p, bool threatened);
    void sweep_order(AiPlayer& p, Ship& s, const Target& at, std::uint16_t island);
    [[nodiscard]] std::optional<Target> yard_station(const AiPlayer& p, std::uint16_t island, PlayerId foe) const;
    /// Whether the note is of a ship fleet_sweep sent, and whether that ship is free for other work: it
    /// gathers or lies off a yard, with no ship to fight.
    [[nodiscard]] bool sweeps(const AiPlayer& p, const ShipNote& n) const;
    [[nodiscard]] bool stands_by(const AiPlayer& p, const Ship& s, const ShipNote& n) const;
    /// Industrialist: whether a ship of its defends an own island (fleet_defense).
    [[nodiscard]] bool defends_home(const AiPlayer& p) const;
    /// Industrialist: whether the ship shells a settler player's city without a war of its own on it.
    [[nodiscard]] bool shelling_over(const AiPlayer& p, const ShipNote& n);
    /// Industrialist: whether an attack that has not left home yet, the shelling for it or that of a
    /// Kontor gives its ships to waiting goods.
    [[nodiscard]] bool frees_for_freight(AiPlayer& p, const ShipNote& n);
    /// Adds the public buildings of `c` its residents need that no hostile tower reaches.
    void exposed_services(const AiPlayer& a, const City& c,
                          std::vector<std::pair<std::int32_t, std::int32_t>>& goals) const;
    /// Adds the buildings of `c` that `party` gets to and razes out of the hostile towers' reach,
    /// the nearest first; none on an island without a hostile tower.
    void clear_of_towers(const AiPlayer& a, const City& c, const std::vector<std::uint32_t>& party,
                         std::vector<std::pair<std::int32_t, std::int32_t>>& goals) const;
    /// Whether `s` stays in a fight: healthy(), the Industrialist's until 28 % of its hull is left.
    [[nodiscard]] bool fights_on(const AiPlayer& p, const Ship& s) const;
    /// Industrialist: an enemy soldier inside a city of its own on `island` that the cannons of its
    /// ships reach from open water.
    [[nodiscard]] const Soldier* raider_in_reach(const AiPlayer& p, std::uint16_t island) const;
    /// Whether `s` can shell the standing Kontor of `t` from water no hostile tower reaches.
    [[nodiscard]] bool shells_kontor(const AiPlayer& p, const Ship& s, const City& t) const;
    /// Industrialist: whether goods a city runs out of wait for a ship (cargo_wait); `without_ship`:
    /// only those no free ship can take.
    [[nodiscard]] bool freight_waits(const AiPlayer& p, bool without_ship = false);
    /// Industrialist: its own war has soldiers at home and no ship, free, away on an attack or in
    /// need of repair, to land them.
    [[nodiscard]] bool landing_ship_missing(AiPlayer& p);
    /// Industrialist: the cannons a supply run takes to its colony `to`, for the towers against a
    /// raid (kRaidTowers), from what `home` holds beyond its own towers' (cannons_kept); 0: none.
    [[nodiscard]] std::uint32_t outpost_cannons(AiPlayer& p, const City& home, const City& to);
    /// Whether a pirate ship lies near `s` (an improved computer's held ship waits for it).
    [[nodiscard]] bool pirate_near(const Ship& s) const;
    /// Open1602 (ship safety): the strength (ship_strength, the seen cannons) of the pirate ships and
    /// of the armed ships of players at war with `p` within pirate_threat's reach of a place.
    [[nodiscard]] std::uint32_t danger_near(const AiPlayer& p, std::pair<std::int32_t, std::int32_t> at) const;
    /// Whether `s` outguns the danger_near its own place and `at` (none there: always).
    [[nodiscard]] bool sails_safe(const AiPlayer& p, const Ship& s, std::pair<std::int32_t, std::int32_t> at) const;
    /// Whether `s` outguns the danger_near `at` alone (none there: always).
    [[nodiscard]] bool port_safe(const AiPlayer& p, const Ship& s, std::pair<std::int32_t, std::int32_t> at) const;
    /// Open1602: the own city nearest to `s` by sea whose Kontor it outguns the danger at
    /// (port_safe), nullptr if none.
    [[nodiscard]] const City* safe_port(const AiPlayer& p, const Ship& s) const;
    [[nodiscard]] bool island_allowed(const AiPlayer& p, std::uint16_t island) const;
    /// Improved computers: an island of a small, weaker rival that has what the colony looks for.
    [[nodiscard]] bool island_contested(const AiPlayer& p, std::uint16_t island) const;
    /// Open1602: whether improved computers settle `island` beside other players' small cities: a
    /// giant one with free land for several of them.
    [[nodiscard]] bool shares_island(const AiPlayer& p, std::uint16_t island) const;
    /// Whether two cities on a giant island are no neighbours (WorldIsland::kGiantSpacing).
    [[nodiscard]] bool far_apart(const City& a, const City& b) const;
    /// Whether a Kontor at (x, y) of a shared island stands too close to another player's.
    [[nodiscard]] bool crowds_neighbour(const AiPlayer& p, std::uint16_t island, std::int32_t x, std::int32_t y) const;
    /// Improved computers with a city: an island below the colonies' size class that carries a free
    /// gold vein the computer knows of; such an island is settled for its gold.
    [[nodiscard]] bool gold_islet(const AiPlayer& p, std::uint16_t island) const;
    /// Whether the ore veins of its own islands run low while it mines iron (improved computers).
    [[nodiscard]] bool ore_running_out(const AiPlayer& p) const;
    void task_settle_area(AiPlayer& p);
    void task_settle_site(AiPlayer& p);
    void task_settle_land(AiPlayer& p);
    /// Improved computers: a failed search's ship takes its founding load home and unloads it.
    void return_colony_cargo(AiPlayer& p);
    void end_settlement(AiPlayer& p);
    [[nodiscard]] Target water_near(std::uint16_t island, std::int32_t x, std::int32_t y) const;
    /// The water tiles of `island`'s rectangle a ship reaches from outside it (by tile index).
    [[nodiscard]] const std::vector<std::uint8_t>& open_sea_joined(std::uint16_t island) const;
    /// Open1602 (feedback 22): those of them a ship reaches without a channel one tile wide.
    [[nodiscard]] const std::vector<std::uint8_t>& wide_sea_joined(std::uint16_t island) const;
    /// With `first_water`, the first water tile ahead of the Kontor's water side (island tile).
    [[nodiscard]] bool open_sea_ahead(std::uint16_t island, std::int32_t x, std::int32_t y, std::uint32_t width,
                                      std::uint32_t height, std::uint8_t rotation,
                                      std::pair<std::int32_t, std::int32_t>* first_water = nullptr) const;
    void site_unreachable(AiPlayer& p);
    void free_colony_cargo(AiPlayer& p, Ship& ship, bool computer);
    [[nodiscard]] Ship* settle_ship(AiPlayer& p);
    [[nodiscard]] std::vector<Ship*> own_ships(const AiPlayer& p);
    bool want_colony(AiPlayer& p, std::uint8_t mode, bool force, bool food);
    /// Open1602 (G4b): an improved rival's one colony decision a step. Of the crops the original's
    /// order of motives offers (colony_candidates), those its budget carries (colony_commitment, as
    /// before), the one that ranks highest by colony_rank (Settlement::plan_crop); the plan keeps
    /// its gold and a ship (plan_ship).
    void colony_plan(AiPlayer& p, bool asked);
    /// G4b: the buildings of the chain a colony for `crop` builds, with their counts.
    struct Chain {
        std::vector<std::pair<const assets::BuildingType*, std::uint32_t>> parts;
    };
    [[nodiscard]] Chain colony_chain(const AiPlayer& p, std::uint8_t crop) const;
    /// G4b: the running costs a minute of that chain.
    [[nodiscard]] std::int64_t chain_upkeep(const AiPlayer& p, std::uint8_t crop) const;
    /// The crops a colony may be founded for, in the order choose_colony_crop takes the first of.
    [[nodiscard]] std::vector<std::uint8_t> colony_candidates(AiPlayer& p);
    /// G4b: the rank of a colony for `crop` (0: any island) among the candidates, gold a minute: the
    /// taxes of the city it becomes, less its chain's running costs, plus what its good lets the
    /// home city's houses rise into. Ranks only; it refuses nothing.
    [[nodiscard]] std::int64_t colony_rank(const AiPlayer& p, std::uint8_t crop);
    /// Whether a city founded (`founded`, nullptr before the founding) with `land` free tiles and
    /// `buildings` becomes a colony without houses (stage kColony).
    [[nodiscard]] bool becomes_colony(const AiPlayer& p, const City* founded, std::uint32_t land,
                                      std::uint32_t buildings) const;
    /// Open1602 (Rules::computer_cities scaled): a computer whose cities run well wants a further
    /// island for room to grow, though every crop it asks for grows already.
    [[nodiscard]] bool wants_room(const AiPlayer& p) const;
    /// What holds wants_room back, nullptr for nothing: "not scaled", "no colonies", "stage",
    /// "settling", "pause", "city limit" or "budget".
    [[nodiscard]] const char* room_hold(const AiPlayer& p) const;
    /// room_hold's checks before the gold, nullptr once only the gold can hold the colony back.
    [[nodiscard]] const char* room_wait(const AiPlayer& p) const;
    /// Open1602: whether the aggressor keeps its gold back for a room colony that waits for it alone.
    [[nodiscard]] bool room_saving(const AiPlayer& p) const;
    /// Whether an improved computer without a colony plan keeps gold back for a crop its people lack.
    [[nodiscard]] bool crop_saving(const AiPlayer& p) const;
    /// Whether some island could take the aggressor's room colony (colony_reachable without its
    /// bookkeeping); once a step.
    [[nodiscard]] bool room_feasible(const AiPlayer& p) const;
    /// Why want_colony last refused (the aggressor's room colony log): the check that returned,
    /// such as "spacing", "no colony plan", "no ship" or "cargo not ready"; "loading" for none.
    [[nodiscard]] const char* room_blocker() const;
    /// Logs the state of the aggressor's room colony, once a game minute (logging only).
    void log_room(const AiPlayer& p, const char* what) const;
    /// Improved computers: an island its war freed has no city yet.
    [[nodiscard]] bool freed_island(const AiPlayer& p) const;
    /// The owner of another city on `island` that leaves no room to found beside it, or kNoPlayer;
    /// `room`: enough free land.
    [[nodiscard]] PlayerId blocker(const AiPlayer& p, std::uint16_t island, bool room) const;
    [[nodiscard]] std::uint8_t choose_colony_crop(AiPlayer& p);
    /// The crop of the colony plan, or for none (the original's computers) choose_colony_crop.
    [[nodiscard]] std::uint8_t planned_crop(AiPlayer& p);
    /// Improved computers: whether city `c`'s farm for `crop` found no site after repeated tries.
    [[nodiscard]] bool crop_blocked(const AiPlayer& p, const City& c, std::uint8_t crop) const;
    /// Improved computers: an island it knows grows the crop fully and has no city yet, so a
    /// colony for the crop has room there, and its budget would found that colony now.
    [[nodiscard]] bool fertile_island_open(const AiPlayer& p, std::uint8_t crop) const;
    /// Improved computers: its budget would found a colony for `crop` now.
    [[nodiscard]] bool colony_affordable(const AiPlayer& p, std::uint8_t crop) const;
    [[nodiscard]] bool war_colony_affordable(const AiPlayer& p) const;
    /// Improved computers: an island it knows grows `crop` fully and has no city yet.
    [[nodiscard]] bool fertile_island_free(const AiPlayer& p, std::uint8_t crop) const;
    /// Improved computers: `b` holds a city on an island that grows fully a crop whose good the
    /// computer's cities lack now, with no free island for it, while it could settle the island
    /// its war frees (below its city limit, budget accepts the colony): a reason to conquer.
    [[nodiscard]] bool holds_wanted_crop(const AiPlayer& p, PlayerId b) const;
    /// Whether an island of its own grows a crop that brings `good` (crop_available).
    [[nodiscard]] bool good_grown(const AiPlayer& p, std::uint8_t good) const;
    /// Whether it needs `island` itself: for the deposit its goal looks for, or for a crop whose good
    /// its cities lack and none of its islands grows.
    [[nodiscard]] bool needs_island(const AiPlayer& p, std::uint16_t island) const;
    /// Whether `x` declared war on `a` at `since` or later (up to now) and the war goes on.
    [[nodiscard]] bool war_declared_on(PlayerId a, PlayerId x, std::uint64_t since) const;
    /// Industrialist (docs/industrialist.md): its reason to fight `b`, for the
    /// log; nullptr without one. Retaliation for a war `b` declared since its own last war, land for
    /// a crop it lacks, or land `b` holds on the capital's full island.
    [[nodiscard]] const char* war_motive(const AiPlayer& p, PlayerId b) const;
    /// Whether `b` declared war on it since its last war and the war is open, or `b` did while it fought
    /// another (grievances, a signed peace or not) and does not offer peace now; and `b` has more than
    /// one city it knows of: retaliation leaves a rival its last one.
    [[nodiscard]] bool retaliates(const AiPlayer& p, PlayerId b) const;
    /// Industrialist at war: remembers every other player that declared war on it meanwhile, or whose
    /// declared war was open already (Strategy::grievances).
    void remember_attackers(AiPlayer& p);
    /// Whether an industrialist tolerates `b` on `island`: an ally or a partner in trade that did not
    /// declare war on it lately, while the island has room for another city (room_beside).
    [[nodiscard]] bool welcomes(const AiPlayer& p, PlayerId b, std::uint16_t island) const;
    /// Whether `b` ended a trade treaty with `p` lately (while its mood remembers it), other than by a
    /// declaration of war: the peace settles that.
    [[nodiscard]] bool ended_trade(const AiPlayer& p, PlayerId b) const;
    /// How `p` feels about `b` (Diplomacy::mood); the industrialist's does not mind the cities of a
    /// `b` it welcomes on every island they share.
    [[nodiscard]] std::int32_t regard(const AiPlayer& p, PlayerId b, bool tribute = true) const;
    /// The taxes a minute of `people` of class k in `city`, at its tax rate (consumption.hpp, tax_income).
    [[nodiscard]] std::int64_t class_taxes(const City& city, std::size_t k, std::uint64_t people) const;
    bool prepare_colony_ship(AiPlayer& p, std::uint8_t crop, bool food);
    /// Loads the colony ship in city `c`; true once it holds its whole load, the settlement then starts.
    bool load_colony_ship(AiPlayer& p, City& c, Ship& ship, bool food, std::uint8_t crop);
    /// Open1602: goes on loading the colony ship at home, from the logistics look.
    void continue_colony_load(AiPlayer& p);
    /// Open1602: whether the current city holds a colony ship's whole load.
    [[nodiscard]] bool colony_load_in_stock(AiPlayer& p, bool food);
    /// Improved computers: whether the planned colony will have no people (becomes_colony on the
    /// island it is valued on, colony_island).
    [[nodiscard]] bool plans_bare_colony(AiPlayer& p);
    /// Improved computers: whether the planned colony, one without people, still waits for its load
    /// of bricks, at most kColonyBricksMs from the plan on.
    [[nodiscard]] bool colony_awaits_bricks(AiPlayer& p);
    /// Open1602: the food a city can give away and still last kFoodAheadMinutes at its shortfall.
    [[nodiscard]] std::uint32_t spare_food(const City& c) const;
    /// Open1602: whether the colony ship already holds part of its load.
    [[nodiscard]] bool colony_loading(AiPlayer& p);
    /// The tons of a ware a colony ship sets out with, of the original's `tons`.
    [[nodiscard]] std::uint32_t colony_load(std::uint32_t tons) const;
    /// A full load of wood, tools or bricks (colony_load of the original's 30 t), in stock units.
    [[nodiscard]] std::uint32_t colony_full_load() const;
    [[nodiscard]] std::uint32_t colony_ship_candidate(AiPlayer& p);
    void task_abandon(AiPlayer& p);
    void unload_at(City& c, Ship& ship, bool keep_basics, bool destroy);

    // ---- ai_planner.cpp ----
    void task_develop(AiPlayer& p);
    void refresh_city(AiPlayer& p);
    /// Whether the current city may take the refresh that is due (improved computers: each city once
    /// a round), and notes that it did.
    bool refresh_turn(AiPlayer& p);
    /// Logs the fires and plagues of the city when they change (only the log).
    void log_disasters(const AiPlayer& p, const City& c);
    /// Open1602 (p48): opens the doctor again while a house the plague can break out in lacks one.
    void doctor_gaps(AiPlayer& p, const City& c, CityPlan& r);
    /// Opens the Industrialist's fire station again while as many houses as its site must newly cover
    /// lack one. The order's stage and the costs still decide whether it is built (need_public).
    void fire_gaps(AiPlayer& p, const City& c, CityPlan& r);
    std::uint32_t tool_stock(const AiPlayer& p, const City& c, const CityPlan& r) const;
    void buy_settings(AiPlayer& p, City& c, CityPlan& r, const MaterialBudget& materials);
    struct Want {
        std::uint8_t ware;
        std::uint32_t limit;
        bool urgent = false;  ///< offered at the full price
    };
    /// Asks for a woodcutter where a city has neither one nor the wood for a market or, razed, its
    /// Kontor; whether the city's order waits for it or for that Kontor.
    bool wood_first(AiPlayer& p, const City& c, const CityPlan& r);
    /// The goods a razed Kontor needs to be built again, on its trade list.
    void buy_for_kontor(AiPlayer& p, const City& c);
    /// The trade list buys `wanted` and nothing else.
    void set_buying(AiPlayer& p, const City& c, std::span<const Want> wanted);
    /// Whether the computer builds a razed Kontor again at any stage, with goods it buys.
    [[nodiscard]] bool restores_kontor(const AiPlayer& p) const;
    void sell_settings(AiPlayer& p, City& c, const assets::BuildingType::BuildCost& materials);
    /// What a Kontor that sells `w`, a good of its residents, keeps of it for them, no loads counted.
    [[nodiscard]] std::uint32_t resident_floor(const AiPlayer& p, const City& c, std::uint8_t w) const;
    /// resident_floor; where keeps_booked holds, plus what own ships have still to load there, or for a
    /// good its people do not use now the higher of the floor and those loads plus supply_reserve.
    [[nodiscard]] std::uint32_t resident_keep(AiPlayer& p, const City& c, std::uint8_t w);
    void production_switches(AiPlayer& p, City& c);
    /// By World::productions: which producers of its cities, running or idle, `p` needs now, down each
    /// chain (production_switches): for what its people use, building material, weapons in war, and
    /// exports that sell steadily and pay for themselves. Not what the stores still cover. `upkeep`:
    /// what starting the idle ones among them costs a minute beyond standing idle.
    [[nodiscard]] std::vector<bool> wanted_producers(const AiPlayer& p, std::int64_t& upkeep) const;
    /// heading_for_debt with the gold and net income of `p`.
    [[nodiscard]] bool heading_for_debt(const AiPlayer& p) const;
    /// Heading for debt: tears down the city's producers of wares none of the computer's cities needs.
    void shed_producers(AiPlayer& p, City& c);
    /// The Industrialist (docs/industrialist.md): in lasting losses, one switched-off
    /// plantation or workshop a minute that its cities' needs of the good leave over, never a city's
    /// last chain.
    void shed_crops(AiPlayer& p, City& c);
    /// Whether the cities lost gold, trade and army counted, in each half of the last half hour.
    [[nodiscard]] bool losing_gold(const AiPlayer& p) const;
    /// Whether the gold was below kLeanMoney within the last hour and came back, as far as the cities'
    /// books show it (docs/industrialist.md).
    [[nodiscard]] bool sold_out_of_debt(const AiPlayer& p) const;
    void shed_public(AiPlayer& p, City& c);
    /// With `sales` also the wares its cities sold in the last hour (sold_wares): kept standing in
    /// debt (shed_producers), not kept running (production_switches).
    [[nodiscard]] WareSet needed_wares(const AiPlayer& p, bool soon, bool sales) const;
    /// Whether it switches off what it does not need: heading for debt, or for its army's upkeep.
    [[nodiscard]] bool saving_costs(const AiPlayer& p) const;
    void tax_rates(AiPlayer& p, City& c);
    /// Whether `p` is in debt and losing money, so that tax_rates taxes up to just content.
    [[nodiscard]] bool tax_broke(const AiPlayer& p) const;
    /// The rate tax_rates sets for class `k` of city `c` (an improved computer's), with `money` gold;
    /// with `given` (a ware the class wants) as if that ware were fully supplied.
    [[nodiscard]] std::uint8_t chosen_tax(const City& c, std::size_t k, bool broke, std::int64_t money,
                                          std::uint8_t given = 0) const;
    /// Open1602: an improved computer keeps its houses from rising while the city lacks food or a
    /// good its upper classes want, as a player would.
    void material_lock(AiPlayer& p, City& c);
    void set_material_lock(AiPlayer& p, City& c, bool on);
    /// Whether the Industrialist's capital is a few houses short of the people that unlock the deep ore
    /// mine its toolsmith needs or the big shipyard: they rise although goods are short.
    [[nodiscard]] bool rises_for_milestone(const AiPlayer& p, const City& c) const;
    /// An Industrialist city whose top class lacks an imported good (material_lock), or whose next
    /// rise would run out of food or a good (rise_unsupplied).
    [[nodiscard]] bool supply_hold(const AiPlayer& p, const City& c) const;
    /// How many classes' goods the next rise of the city's houses needs: those living there, and the
    /// one above while a full supply is all that keeps a house from it.
    [[nodiscard]] std::size_t rising_classes(const City& c) const;
    /// What the city uses of `w` (1/32 t a minute) once half of each class rose, the risen houses
    /// filled up: unlike demand_ahead also the food and goods of the people who move in.
    [[nodiscard]] std::uint32_t rise_use(const City& c, std::uint8_t w) const;
    /// demand_ahead, for an Industrialist's city from the citizens on at least rise_use.
    [[nodiscard]] std::uint32_t planned_use(const AiPlayer& p, const City& c, std::uint8_t w) const;
    /// What ships and traders reliably bring of `w`, 1/32 t a minute (the lower of two averages).
    [[nodiscard]] static std::uint64_t reliable_imports(const City& c, std::uint8_t w);
    /// The stock of `w` the city's rise waits for while production, reliable imports and the stock do
    /// not carry the next one; 0 when they do.
    [[nodiscard]] std::uint32_t rise_gap(const City& c, std::uint8_t w) const;
    /// The wares with a rise_gap that hold the rise: food, and goods a class is not content without.
    [[nodiscard]] std::vector<std::uint8_t> rise_lacks(const City& c) const;
    /// What ships and bids fill an Industrialist's paused city up to with `w` while it holds the rise
    /// and the gold lasts (heading_for_debt), else 0: at most half the Kontor.
    [[nodiscard]] std::uint32_t pause_stock(const AiPlayer& p, const City& c, std::uint8_t w) const;
    /// Whether own production, reliable imports and the stock do not carry the city's next rise.
    [[nodiscard]] bool rise_unsupplied(const AiPlayer& p, const City& c) const;
    /// Whether an Industrialist's solvent city must make more food for its next rise.
    [[nodiscard]] bool rise_food_behind(const AiPlayer& p, const City& c) const;
    /// Bricks and tools, and what is worked into them, that an Industrialist whose gold runs out can
    /// stop making; not those it sold in the last hour.
    [[nodiscard]] WareSet spare_materials(const AiPlayer& p) const;
    /// Whether an Industrialist without inhabitants anywhere makes this colony its new capital.
    [[nodiscard]] bool resettles(AiPlayer& p, const City& c, const CityPlan& r);
    /// Whether this is all an Industrialist that once had a town has left to live from.
    [[nodiscard]] bool last_town(AiPlayer& p, const City& c, const CityPlan& r);
    [[nodiscard]] std::int64_t stage_gold(std::uint32_t gold) const;
    void subsidy(AiPlayer& p, std::int32_t m);
    void set_stage(AiPlayer& p, CityPlan& r, std::uint8_t s);
    void nothing_to_do(AiPlayer& p);
    void run_stage(AiPlayer& p, City& c, CityPlan& r);
    /// Open1602: `n` grown with the free land of a city past the settlers (kGrowLand), so that a
    /// computer fills a large island; `n` itself for the original's computers and smaller cities.
    /// `any_stage`: for a colony too (its caps on fields and farms).
    [[nodiscard]] std::uint32_t grown(const CityPlan& r, std::uint32_t n, bool any_stage = false) const;
    /// Open1602: the houses of an order, `grown` only while at most an eighth of the city's houses
    /// hold pioneers, so that a city grows tall before it grows wide. `home`: the home city of an
    /// improved computer that earns, grown from kGrowLand tiles of land on.
    [[nodiscard]] std::uint32_t houses_wanted(const City& c, const CityPlan& r, std::uint32_t n,
                                              bool home = false) const;
    /// Industrialist (docs/industrialist.md): the houses of a merchants' or later order
    /// of `n` while the taxes fall short of the costs: up to a district more for a supplied growth
    /// capital whose gold carries the loss, else `n`.
    [[nodiscard]] std::uint32_t deficit_houses(AiPlayer& p, const City& c, const CityPlan& r, std::uint32_t n);
    /// `grow`: with the numbers `grown` by the city's land (houses: `houses_wanted`).
    bool first_need(AiPlayer& p, const City& c, const CityPlan& r, std::int32_t money, std::span<const StageNeed> needs,
                    bool grow = false);
    void unload_ship(AiPlayer& p, City& c);
    bool colony_luxury(AiPlayer& p, const City& c, const CityPlan& r, std::uint32_t tiles_per_field);
    /// The luxury fields a colony plants by the highest stage the player reached (colony_luxury,
    /// colony_chain).
    [[nodiscard]] static std::uint32_t colony_fields(std::uint8_t max_stage) noexcept;
    bool farm_animals(AiPlayer& p, const CityPlan& r);
    bool need(AiPlayer& p, std::uint8_t which, std::uint32_t n, bool cov = false);
    /// The gold a need's fields cost besides its building (64 fields' worth, as need() reserves).
    [[nodiscard]] std::int64_t fields_money(const NeedDef& d) const;
    /// Whether need() would pay for building `b` of need `d` now (affordable, and the fields).
    [[nodiscard]] bool slot_affordable(const AiPlayer& p, const City& c, const NeedDef& d,
                                       const assets::BuildingType& b) const;
    /// slot_affordable for the building of slot `which` in the current city.
    [[nodiscard]] bool slot_affordable_now(const AiPlayer& p, std::uint8_t which) const;
    /// Open1602: how many workshops of slot `k` the producers of their raw material in a city keep
    /// busy (no limit for a slot without such producers).
    [[nodiscard]] std::uint32_t processors_fed(const City& c, const CityPlan& r, const ComputerSlot& k) const;
    /// Open1602: whether a city's own food comes in with a quarter to spare.
    [[nodiscard]] bool food_ahead(const City& c) const;
    /// Open1602: food_ahead, and every class living in the city is content and has its goods.
    [[nodiscard]] bool supplies_growth(const City& c) const;
    /// Open1602: more food or cloth for a home city whose supply falls short (`growing`: with a
    /// quarter of food to spare); true when a producer was planned.
    bool supply_ahead(AiPlayer& p, const City& c, const CityPlan& r, bool growing);
    /// Open1602: whether a discontent class living in the city (any, with `content_too`) lacks one
    /// of its goods (not food).
    [[nodiscard]] bool goods_lacking(const City& c, bool content_too = false) const;
    /// Open1602: how long a good's stock lasts its people (stock * 256 / demand), the most for one
    /// they do not use or that the city makes enough of.
    [[nodiscard]] std::uint64_t stock_lasts(const City& c, std::uint8_t w) const;
    /// Open1602: how much alcohol or cloth all of an owner's cities use beyond what they make,
    /// 1/32 t a minute; 0 for other goods.
    [[nodiscard]] std::uint32_t critical_short(PlayerId owner, std::uint8_t w) const;
    /// What all of the owner's cities use of `w` beyond what they make, 1/32 t a minute.
    [[nodiscard]] std::uint32_t goods_short(PlayerId owner, std::uint8_t w) const;
    /// Open1602: the good goods_lacking finds, 0 none; with `content_too` only goods the city makes.
    [[nodiscard]] std::uint8_t lacking_ware(const City& c, bool content_too) const;
    /// Open1602: the gold an improved computer keeps for its first yard, 0 none.
    [[nodiscard]] std::int64_t yard_savings(AiPlayer& p);
    /// Improved computers: the gold kept for a colony whose crop its people want and none of its
    /// islands grows, else 0.
    [[nodiscard]] std::int64_t colony_savings(AiPlayer& p);
    /// Improved computers: its supply and gold carry a war it would start or join.
    [[nodiscard]] bool war_supplied(AiPlayer& p);
    /// What holds war_supplied back, nullptr for nothing: "home missing", "alcohol runway", "cloth
    /// runway", "home food" or "landing gold" (the aggressor's log of its surprise wars).
    [[nodiscard]] const char* war_supply_gap(AiPlayer& p, bool raid = false);
    /// Whether the home city grows the food it eats; Open1602: the aggressor's while its stock
    /// covers the shortfall for `minutes` (kAggressorFoodRunwayMinutes).
    [[nodiscard]] bool home_food_lasts(const AiPlayer& p, const City& home, std::uint64_t minutes) const;
    /// Whether `p` has room to settle an island its war frees (war_settles' `room`).
    [[nodiscard]] bool settle_room(const AiPlayer& p) const;
    /// Open1602: whether its income carries the army at war (civil income, upkeep within arming_budget).
    [[nodiscard]] bool war_carried(const AiPlayer& p) const;
    /// Whether its gold above the war reserve pays the army and what its cities lose for the span of
    /// a war without progress (kPartyRunwayMinutes).
    [[nodiscard]] bool war_chest(const AiPlayer& p) const;
    [[nodiscard]] WarGold war_gold_input(const AiPlayer& p) const;
    /// What the first landing's ship costs: 0 with an idle armed ship, the yard's warship's price,
    /// -1 without a yard (ai_strategy.cpp).
    [[nodiscard]] std::int64_t landing_ship_cost(const AiPlayer& p) const;
    /// The price of the warship its yard builds, -1 without a yard.
    [[nodiscard]] std::int64_t warship_price(const AiPlayer& p) const;
    /// Whether `s` can take a landing party now: armed, room for one, and free (ai_military.cpp).
    [[nodiscard]] bool takes_landing(const AiPlayer& p, const Ship& s, const ShipNote& n) const;
    /// Whether the computer's yard builds the small ships (ai_logistics.cpp).
    [[nodiscard]] bool small_yard(const AiPlayer& p) const;
    /// Improved computers: settlers in the home city want a good whose crop none of the computer's
    /// islands grows, and it may found a colony for it.
    [[nodiscard]] bool colony_crop_missing(AiPlayer& p);
    /// Open1602: what an improved rival's home city lacks of food (with a quarter to spare) or cloth
    /// a minute that its island has no site left to make and its other cities do not make beyond
    /// their own use, 1/32 t a minute; 0 otherwise.
    [[nodiscard]] std::uint32_t home_shortfall(AiPlayer& p, std::uint8_t w);
    /// Open1602: a colony of an improved rival builds food or sheep farms for its home city's
    /// shortfall (home_shortfall).
    [[nodiscard]] bool grow_for_home(AiPlayer& p, const City& c, const CityPlan& r);
    static constexpr std::uint64_t kColonyBricksMs = 30ULL * 60 * 1000;  ///< colony_awaits_bricks
    static constexpr std::uint32_t kColonySaveFrom = 300;                ///< inhabitants of the home city
    static constexpr std::uint32_t kSpareKeepMinutes = 10;
    static constexpr std::uint32_t kSpareFloor = 20 * kTon;  ///< own_spare leaves where people live
    static constexpr std::uint32_t kHomeFirstMinutes = 10;   ///< supply_destination
    /// Open1602: what class `k` of the city would use more of `w` once half the class below rose
    /// into it, 1/32 t a minute (an improved rival plans its goods ahead of the rise).
    [[nodiscard]] std::uint32_t ascent_extra(const City& c, std::size_t k, std::uint8_t w) const;
    /// demand with ascent_extra of every class the city's houses can rise into next.
    [[nodiscard]] std::uint32_t demand_ahead(const City& c, std::uint8_t w) const;
    /// goods_short with demand_ahead: what the owner's cities will use beyond what they make.
    [[nodiscard]] std::uint32_t goods_ahead(PlayerId owner, std::uint8_t w) const;
    /// Whether the goods of class `k` are made and in store for the houses to rise into it.
    [[nodiscard]] bool ascent_ready(AiPlayer& p, const City& c, std::size_t k);
    /// A good of class `k` without an own source: none made and little in store (0 for none).
    [[nodiscard]] std::uint8_t source_missing(AiPlayer& p, const City& c, std::size_t k);
    /// Improved computers: a workshop for `w` in the current city where it has the workshop's raw
    /// material in store and none yet; whether one was planned.
    bool workshop_for(AiPlayer& p, const City& c, std::uint8_t w);
    /// The lowest class from `from` on that needs the public building of slot `def` (0: none).
    [[nodiscard]] std::size_t gate_class(const ComputerSlot& def, std::size_t from = 2) const;
    /// The lowest class that has any use of the public building of slot `def`: one that needs it,
    /// and the citizens for the gallows (0: every class).
    [[nodiscard]] std::size_t user_class(const ComputerSlot& def) const;
    /// Whether a house of `c` has all its class needs, but not without the building of slot `def`.
    [[nodiscard]] bool houses_depend(const City& c, const ComputerSlot& def) const;
    /// Whether anybody of class `k` or above lives in `c`.
    [[nodiscard]] static bool lives_from(const City& c, std::size_t k) noexcept;
    static constexpr std::uint32_t kAscentStockMinutes = 5;
    /// What a farm of `field` in city c gives of the good its people ask for, 1/32 t a minute: its
    /// harvest, or what the workshop makes of it. 0 if either cannot be built.
    [[nodiscard]] std::uint32_t good_per_farm(const AiPlayer& p, const City& c, std::uint8_t field) const;
    /// Open1602: what one producer of `b` makes in a city, 1/32 t a minute (made_per_minute).
    [[nodiscard]] std::uint32_t made_per_minute(const City& c, const assets::BuildingType& b) const;
    /// What a producer of `b` makes at full speed, with its workers' way, 1/32 t a minute.
    [[nodiscard]] std::uint64_t full_speed(const assets::BuildingType& b) const;
    /// How much of their full speed, in 1/128, the city's producers of `ware` reached in the last
    /// quarter of an hour while the store had room; 0 if it always had, or for the original's computers.
    [[nodiscard]] std::uint32_t roomy_share(const City& c, std::uint8_t ware) const;
    /// Whether producer `pr` has run a minute of its statistics window.
    [[nodiscard]] static bool has_window(const Production& pr) noexcept;
    /// What producer `pr` made a minute in its statistics window, 1/32 t; half `full` before it has
    /// run a minute (made_per_minute's rule for one producer).
    [[nodiscard]] static std::uint64_t made_rate(const Production& pr, std::uint64_t full) noexcept;
    /// The producers of the packages' goods the city lacks (ai_chains.hpp): true if one was planned.
    bool package_chains(AiPlayer& p, const City& c, const CityPlan& r);
    bool package_need(AiPlayer& p, const City& c, const CityPlan& r, const PackageNeed& n, std::uint32_t wanted);
    /// An order's entry for the package's good `w`: `wanted` producers, if the computers build any.
    bool package_order(AiPlayer& p, const City& c, const CityPlan& r, std::uint8_t w, std::uint32_t wanted);
    /// The money and goods the computers get from nowhere, from the game's balance.
    [[nodiscard]] Cheats cheats() const;
    /// The slots of the game's city records (Balance::computer_slots, else the original's).
    [[nodiscard]] const std::vector<ComputerSlot>& slots() const {
        return computer_slots_of(m_world.balance().computer_slots);
    }
    /// The slot of the package's Need that makes `w`, if any.
    [[nodiscard]] std::optional<std::uint8_t> package_slot(std::uint8_t w) const;
    /// Orders one more woodcutter for `who` (the log), one for every four houses; whether it did.
    bool another_woodcutter(AiPlayer& p, const CityPlan& r, const char* who);
    bool need_houses(AiPlayer& p, std::uint32_t n);
    bool need_market(AiPlayer& p, std::uint32_t n);
    bool need_kontor(AiPlayer& p, std::uint32_t level);
    /// Open1602: a colony's Kontor follows the computer's best one when that is of use (kColonyKontorMoney).
    bool colony_kontor(AiPlayer& p, const City& c);
    bool need_stone_roads(AiPlayer& p);
    bool need_shipyard(AiPlayer& p);
    /// Whether pirates without peace with `p` did it harm lately (Relation::damage, which decays) or
    /// have an armed ship off an own island (hostile_fleet).
    [[nodiscard]] bool pirates_press(const AiPlayer& p) const;
    /// Industrialist: the big yard in place of the city's small one ahead of its houses while
    /// pirates_press; true once the search for its site started.
    bool yard_against_pirates(AiPlayer& p, const City& c, const CityPlan& r);
    bool need_tower(AiPlayer& p, std::uint8_t type, std::uint32_t n);
    bool need_denkmal(AiPlayer& p);
    bool need_castle(AiPlayer& p, bool priority = false);
    bool need_iron_mine(AiPlayer& p, std::uint32_t n);
    bool need_gold_mine(AiPlayer& p);
    /// Whether deposit `d` gives ware `w` to a mine `p` may build (deep ore once unlocked).
    [[nodiscard]] bool mineable(const AiPlayer& p, const assets::IslandHeader::Deposit& d, std::uint8_t w) const;
    bool claim_land(AiPlayer& p, std::uint8_t slot, std::int32_t x, std::int32_t y);
    /// Open1602 (PB.7c): whether at least the slot's min_houses of the city's houses lack its
    /// service while their class or the next one needs it.
    [[nodiscard]] bool service_gap(const City& c, const ComputerSlot& def) const;
    std::uint32_t pioneer_houses(const City& c) const;
    static std::int64_t stock_change(const City& c, std::uint8_t ware, std::uint32_t minutes);
    bool tool_capacity_short(const City& c, const CityPlan& r, std::uint8_t link, std::uint32_t target) const;
    const assets::BuildingType* additional_smith(AiPlayer& p, const City& c, const CityPlan& r);
    bool saving_for_smith(AiPlayer& p, const City& c, const CityPlan& r);
    /// Industrialist: another toolsmith for the iron its smiths leave over (iron_waits), in a city of any
    /// size: what it builds itself needs no purchase, and what is left sells. Else nullptr.
    const assets::BuildingType* smith_for_iron(const AiPlayer& p, const City& c, const CityPlan& r) const;
    /// Industrialist: the growth capital keeps its materials for its first ore mine while the mine
    /// waits for supplies and neither iron nor ore waits (tool_link); so does ore_supplier's city.
    /// Only while the mine comes within_reach.
    [[nodiscard]] bool saving_for_mine(const AiPlayer& p, const City& c, const CityPlan& r);
    /// Whether the city pays `cost` within kToolWaitMinutes at the rate gold and materials come in.
    [[nodiscard]] bool within_reach(const AiPlayer& p, const City& c, const CityPlan& r,
                                    const assets::BuildingType::BuildCost& cost) const;
    /// Industrialist: the growth capital's ore mine, smelter and toolsmith before the rest of its
    /// stage's list; true while the visit is theirs. Food comes first, houses and chapel go on. A city
    /// without a stonemason gets its quarry and stonemason first when the chain lacks bricks and
    /// rock lies in its land.
    bool tools_first(AiPlayer& p, const City& c, const CityPlan& r, ComputerList order);
    bool residents_ready(const City& c) const;
    bool district_services(AiPlayer& p, const City& c, const CityPlan& r);
    bool develop_district(AiPlayer& p, const City& c, const CityPlan& r);
    [[nodiscard]] const City* growth_capital(const AiPlayer& p) const;
    /// Whether a mountain slope beside rock, where a quarry goes, lies in the city's land.
    [[nodiscard]] bool owns_rock_slope(const City& c) const;
    [[nodiscard]] bool has_ore_vein(const AiPlayer& p, const City& c) const;
    [[nodiscard]] const City* capital_needing_ore(const AiPlayer& p) const;
    [[nodiscard]] bool has_iron_mine(const AiPlayer& p) const;
    /// The capital's toolsmith stands and no own city mines ore any longer.
    [[nodiscard]] bool smith_without_mine(const AiPlayer& p, const City& capital) const;
    [[nodiscard]] bool needs_ore_colony(const AiPlayer& p) const;
    bool settling_district(const AiPlayer& p, const CityPlan& r) const;
    bool need_public(AiPlayer& p, std::uint8_t which, std::uint32_t n, bool cov);
    bool processing(AiPlayer& p);
    /// Improved computers: a tailor where the cloth store is full and the people (or the next rise) wear clothes.
    bool tailor_for_cloth(AiPlayer& p, const City& c, const CityPlan& r);
    bool iron_tools(AiPlayer& p);
    bool weapons(AiPlayer& p);
    bool luxury(AiPlayer& p, std::uint32_t n, bool exclusive);
    /// A luxury crop of luxury(): its slot, field ware, the good the home city must lack, the running
    /// costs of its producers and whether the player may plant it.
    struct LuxuryCrop {
        std::uint8_t slot;
        std::uint8_t field;
        std::uint8_t good;
        std::int64_t upkeep;
        bool eligible;
    };
    [[nodiscard]] std::vector<LuxuryCrop> luxury_crops(const AiPlayer& p) const;
    /// What the plantations for `good` in all own cities can make of it, 1/32 t a minute; `worked`:
    /// no more than each city's workshops work up. One switched off or without room counts in full,
    /// one that works with what it makes while there is room (roomy_share). `without` is left out. With `only`, in that
    /// city alone.
    [[nodiscard]] std::uint64_t crop_capacity(const AiPlayer& p, std::uint8_t good, bool worked,
                                              const Production* without = nullptr, const City* only = nullptr) const;
    /// What all own cities need of `good`, 1/32 t a minute: planned_use, the workshops that work it
    /// up and what they sell again and again for more than it costs to make.
    [[nodiscard]] std::uint64_t crop_need(const AiPlayer& p, std::uint8_t good, const City* only = nullptr) const;
    /// Whether another plantation (or, `worked`, workshop) for `good` would make it for nobody: no
    /// need of it, an hour's in the own stores, or capacity for it.
    [[nodiscard]] bool crop_covered(const AiPlayer& p, std::uint8_t good, bool worked) const;
    /// Whether `b` is one more farm for wool, or weaver, than the cloth of the city and of all own
    /// cities needs, with half as much to spare. Two farms and a weaver always count as needed.
    [[nodiscard]] bool cloth_covered(const AiPlayer& p, const City& c, const CityPlan& r,
                                     const assets::BuildingType& b) const;
    [[nodiscard]] static std::optional<std::int64_t> luxury_budget(const AiPlayer& p, std::int64_t net,
                                                                   std::int64_t money) noexcept;
    bool roads_if_mason(AiPlayer& p);
    [[nodiscard]] std::uint32_t luxury_in_stock(const AiPlayer& p, const City& c, const CityPlan& r,
                                                std::uint32_t level) const;
    /// Per minute: taxes less running costs, less the army's upkeep where it pays one.
    [[nodiscard]] std::int32_t net_income(const AiPlayer& p) const;
    /// net_income with the trade balance (sales less purchases).
    [[nodiscard]] std::int32_t earned_income(const AiPlayer& p) const;
    /// Taxes less the running costs of the cities, without the army.
    [[nodiscard]] std::int32_t civil_income(const AiPlayer& p) const;
    /// The army's upkeep per minute (military_upkeep), 0 for the original's computers.
    [[nodiscard]] std::int32_t military_cost(const AiPlayer& p) const;
    /// The upkeep a minute the computer allows its army (war economy): a share of its civil
    /// income in peace; at war or under threat also what its gold can carry for a while.
    [[nodiscard]] std::int32_t army_budget(const AiPlayer& p) const;
    /// army_budget while it arms for a war of its own.
    [[nodiscard]] std::int32_t arming_budget(const AiPlayer& p) const;
    /// What one more soldier would cost it a minute.
    [[nodiscard]] std::int32_t unit_upkeep_estimate(const AiPlayer& p) const;
    /// Whether a war it wages or fears allows a deficit for a while.
    [[nodiscard]] bool war_economy(const AiPlayer& p) const;
    /// Improved computers: whether an attack on a known city of `b` could start now (attack_ok).
    [[nodiscard]] bool war_target_in_reach(AiPlayer& p, PlayerId b);
    /// In debt, or losing gold with little left; a war that gets somewhere allows more (war_economy).
    [[nodiscard]] bool short_of_gold(const AiPlayer& p) const;
    [[nodiscard]] bool incomes_ok(const AiPlayer& p, std::int32_t minimum) const;
    [[nodiscard]] std::int32_t land_rank(const AiPlayer& p) const;
    bool plan_building(AiPlayer& p, std::uint8_t task, const assets::BuildingType& b, std::uint8_t slot, bool force,
                       bool from_start = false);
    void reserve(AiPlayer& p, const assets::BuildingType& b, std::int64_t extra_money = 0);
    void refund(AiPlayer& p);

    // ---- ai_sites.cpp ----
    void start_search(AiPlayer& p, const assets::BuildingType& b, std::uint8_t slot, bool from_start);
    template <class F>
    void rings(AiPlayer& p, RingFilter filter, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1,
               std::int32_t n, F&& f);
    bool advance_cursor(AiPlayer& p, std::int32_t limit);
    [[nodiscard]] bool can_place(const AiPlayer& p, const assets::BuildingType& b, std::int32_t x, std::int32_t y,
                                 std::int32_t w, std::int32_t h) const;
    /// can_place() as if the building with its origin at (x, y) were pulled down first.
    [[nodiscard]] bool can_replace(const AiPlayer& p, const assets::BuildingType& b, std::int32_t x, std::int32_t y,
                                   std::int32_t w, std::int32_t h);
    bool search_houses(AiPlayer& p);
    bool search_workshop(AiPlayer& p, bool cannons);
    bool search_stonemason(AiPlayer& p);
    bool search_farm(AiPlayer& p, bool woodcutter);
    bool search_grain(AiPlayer& p);
    bool search_hunter(AiPlayer& p);
    bool search_market(AiPlayer& p);
    bool search_claim(AiPlayer& p);
    /// `circles`: only a slope where a quarry reaches one of them (masons_reach).
    bool mine_path(AiPlayer& p, std::uint8_t ware, std::vector<BuildItem>& road,
                   std::span<const Catchment> circles = {});
    /// Open1602: when no road's end leads to a fishing hut's site (search_fisher), the shortest way
    /// over the city's open ground from its roads or its Kontor to a beach tile with fish, up to
    /// kFisherPath tiles; the road along it goes to `road`, the site to the search.
    bool fisher_path(AiPlayer& p, const assets::BuildingType& hut, std::vector<BuildItem>& road);
    /// Open1602: the road that joins a building of the city at x, y (w x h tiles) to the city's
    /// roads, when none touches it yet: the shortest way over the city's open ground from any of
    /// its roads to a tile beside the building, up to kJoinPath tiles, goes to `road`. False when
    /// no such way exists; true with `road` empty when a road touches the building already. With
    /// `piers`, the way may also run along the beach as pier, as a player lays it to a fisher's hut.
    /// With `town`, only town_roads() count: a road apart from them is ground the way may lead over,
    /// and it is no longer than kOpeningRoad tiles.
    bool join_path(AiPlayer& p, std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h,
                   std::vector<BuildItem>& road, bool piers = false, bool town = false);
    /// The current city's road tiles, row by row over the island's map: 1 where one gets there from a
    /// market or the Kontor along roads, side by side. All of them while none reaches either.
    const std::vector<std::uint8_t>& town_roads(const AiPlayer& p);
    /// Lays the missing road to every house and public building of the Industrialist's town that a short
    /// way still reaches: the fire crew walks on roads alone, and into a building over its sides. Then the
    /// roads by which the crew and the doctor get to the houses in their circle (response_road).
    void join_town(AiPlayer& p);
    /// The fire stations or doctors of an Industrialist's town, by their circle and ground, and the houses in
    /// a circle that no figure of theirs gets to without leaving it.
    struct Responses {
        std::uint64_t revision = 0;
        std::vector<std::pair<Catchment, ServiceArea>> stations;
        std::vector<TilePos> cut_off;
    };
    /// Of the city of `p`, taken again when a tile of its island changed; empty for any other service or computer.
    const Responses& responses(const AiPlayer& p, assets::ServiceBits bit);
    /// Searches the ways of the figure of a fire station or doctor on `station`, standing or planned, to
    /// every house of the city; response_reaches() then tells for the house at x, y.
    void find_responses(const AiPlayer& p, const Catchment& area, const ServiceArea& station, assets::ServiceBits bit);
    [[nodiscard]] bool response_reaches(std::int32_t x, std::int32_t y) const;
    /// The fewest road tiles, at most kOpeningRoad, that bring a station's figure to one more house in its
    /// circle. They lie in the circle, off the plots; none where the houses are reached or shut off.
    std::vector<BuildItem> response_road(AiPlayer& p, assets::ServiceBits bit);
    /// Open1602: lays join_path's road for a building of the city; whether a road touches it then.
    bool join_roads(AiPlayer& p, std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h);
    /// Open1602: join_roads for the shipyard just built at x, y (not with the original's computers).
    void join_yard(AiPlayer& p, std::int32_t x, std::int32_t y);
    [[nodiscard]] DepositAccess find_deposit_access(const AiPlayer& p, const assets::IslandHeader::Deposit& d,
                                                    std::int32_t kx, std::int32_t ky, std::int32_t& free_x,
                                                    std::int32_t& free_y);
    [[nodiscard]] std::int32_t market_distance(const AiPlayer& p, std::int32_t x, std::int32_t y);
    bool search_public(AiPlayer& p);
    bool search_military(AiPlayer& p);
    bool search_denkmal(AiPlayer& p);
    bool search_pirate_houses(AiPlayer& p);
    bool search_fisher(AiPlayer& p);
    /// The shoals, markets and other huts around a fishing hut's site (search_fisher).
    [[nodiscard]] Acc fisher_site(AiPlayer& p, std::int32_t cx, std::int32_t cy);
    /// Whether the rectangle covers a road or bridge of the player's city.
    [[nodiscard]] bool covers_road(const AiPlayer& p, std::int32_t x0, std::int32_t y0, std::int32_t w,
                                   std::int32_t h) const;
    bool search_shipyard(AiPlayer& p);
    bool search_mine(AiPlayer& p, std::uint8_t ware);
    bool search_mine_wide(AiPlayer& p, std::uint8_t ware);
    /// Open1602 (F3r): the stonemasons' circles a quarry of the current search must reach (empty
    /// for other mines, a classic computer or a city without a mason).
    [[nodiscard]] std::vector<Catchment> quarry_circles(const AiPlayer& p, std::uint8_t ware) const;
    std::int32_t coast_walk(AiPlayer& p, std::int32_t x, std::int32_t y, std::uint8_t dir, std::int32_t* cx,
                            std::int32_t* cy, bool water);
    std::int32_t mountain_walk(AiPlayer& p, std::int32_t x, std::int32_t y, std::uint8_t dir, std::uint8_t ware,
                               std::int32_t* ox, std::int32_t* oy, std::int32_t max_steps = 7, bool bind = true,
                               bool commit = true);
    [[nodiscard]] std::int32_t free_run(std::uint16_t island, std::uint8_t city, std::int32_t x, std::int32_t y,
                                        std::uint8_t dir) const;
    /// Open1602: an improved computer claims open land for a farm's slot with a market (field_land).
    /// Open1602: a market at the edge of the city's land towards (x, y), with a road to it.
    /// With `foot` (the ways from there) the way counts instead of the straight line.
    bool claim_by_path(AiPlayer& p, std::int32_t x, std::int32_t y, const FootMap* foot = nullptr, bool local = false);
    /// Open1602: takes the city past a mountain range no road leads round. A market needs one full
    /// edge on the city's land and no road, so one goes up on the far side where a market's circle
    /// already took land there, with the first roads of a new part of the town; without such land,
    /// a market at the foot of the range whose circle reaches over it. Only where the land behind
    /// is worth it (kGrowLand; with `field`, land that field bears on). While the city cannot pay for
    /// the next market, CityPlan::crossing is set.
    bool cross_range(AiPlayer& p, std::uint8_t field = 0);
    void expand_frontier(AiPlayer& p, const Search& built, const assets::BuildingType& b, std::uint8_t field);
    /// Open1602: a walk over the city's open ground from its roads (walk_ground), for claim_by_path
    /// and farm_by_path.
    struct GroundWalk {
        TilePos origin{};
        std::int32_t width = 0;
        std::int32_t limit = 0;          ///< stop expanding after this many steps (0: no limit)
        bool own_only = false;           ///< through_free: the city's own ground only after all
        std::vector<std::int32_t> prev;  ///< the tile before on the way, by y * width + x; -1 a road, -2 not reached
        std::vector<std::int32_t> dist;  ///< tiles from the nearest road
        /// Whether the way to `end` crosses the rectangle (x0, y0, w, h).
        [[nodiscard]] bool crosses(std::int32_t end, std::int32_t x0, std::int32_t y0, std::int32_t w,
                                   std::int32_t h) const;
        /// The road along the way to `end`, from the city's road on.
        [[nodiscard]] std::vector<BuildItem> road_to(std::int32_t end) const;
    };
    /// With `through_free` also over land of nobody (a step there costs two) and past kClaimPath,
    /// up to GroundWalk::limit (develop_mine).
    bool walk_ground(AiPlayer& p, GroundWalk& walk,
                     const std::function<void(std::int32_t i, std::int32_t x, std::int32_t y)>& visit,
                     bool through_free = false, std::optional<TilePos> target = std::nullopt);
    bool farm_by_path(AiPlayer& p, const assets::BuildingType& b, bool grain);
    bool claim_fields(AiPlayer& p, std::uint8_t slot, std::uint8_t field);
    /// Open1602: tiles of the city or of nobody within `r` of (x, y) that fields could take.
    [[nodiscard]] std::int32_t open_land(std::uint16_t island, std::uint8_t city, std::int32_t x, std::int32_t y,
                                         std::int32_t r) const;
    /// RC1: for each of a city's markets and Kontors (any number), the tiles of its search window
    /// its carts reach on roads (kCartReached) and its circle holds (kCartInside).
    struct CartArea {
        TilePos min;  ///< the window's corner on the island
        std::int32_t width = 0;
        std::int32_t height = 0;
        std::vector<std::uint8_t> tiles;  ///< kCartInside | kCartReached, row by row
        /// The tile's bits; 0 outside the window.
        [[nodiscard]] std::uint8_t at(std::int32_t x, std::int32_t y) const {
            const std::int32_t i = x - min.x;
            const std::int32_t j = y - min.y;
            return i >= 0 && j >= 0 && i < width && j < height
                       ? tiles[static_cast<std::size_t>(j) * static_cast<std::size_t>(width) +
                               static_cast<std::size_t>(i)]
                       : 0;
        }
    };
    static constexpr std::uint8_t kCartInside = 1;
    static constexpr std::uint8_t kCartReached = 2;
    struct CartReach {
        std::uint64_t revisions = 0;  ///< island_revision() it was taken at
        bool taken = false;
        std::vector<CartArea> areas;
    };
    /// The used productions of an island, in the order of World::productions.
    [[nodiscard]] auto productions_on(std::uint16_t island) const {
        return m_world.island_productions(island) |
               std::views::transform(
                   [&list = std::as_const(m_world).productions()](std::uint64_t slot) -> const Production& {
                       return list[static_cast<std::uint32_t>(slot)];
                   });
    }
    [[nodiscard]] const CartReach& cart_reach(const AiPlayer& p) const;
    /// Whether the carriers of a shipyard `b` placed at (x, y) with `rotation` reach a market or
    /// the Kontor of p's city (Logistics::send_yard_carrier's search).
    [[nodiscard]] bool yard_reaches(const AiPlayer& p, const assets::BuildingType& b, std::int32_t x, std::int32_t y,
                                    std::uint8_t rotation) const;
    /// Logs what each improved rival's ships brought its cities (only the log).
    void log_supply();
    /// Buildings of one id: how many, and what one is worth in gold (only the log).
    struct BuildingCount {
        std::uint32_t id = 0;
        std::uint32_t count = 0;
        std::uint64_t value = 0;
    };
    /// A landing party the log follows, from its landing to its end (only the log).
    struct LandingWatch {
        PlayerId player = kNoPlayer;
        PlayerId owner = kNoPlayer;  ///< the target city's owner at the landing
        std::uint16_t island = 0;
        std::uint32_t city = 0;  ///< index into World::cities()
        std::uint32_t ship = 0;
        std::uint64_t landed_ms = 0;
        std::uint64_t next_ms = 0;
        std::uint32_t first_id = 0;  ///< the party: soldiers with an id from first_id to last_id
        std::uint32_t last_id = 0;
        std::uint32_t towers = 0;  ///< hostile towers on the island at the landing
        /// The hostile soldiers on the island at the landing (Soldier::id), to tell the defenders who
        /// come later by where they come from.
        std::vector<std::uint32_t> foes;
        /// The attacker's ships off the island at the landing: the carrier and its escort.
        std::vector<std::uint32_t> ships;
        /// The defender's buildings on the island at the landing.
        std::vector<BuildingCount> buildings;
    };
    /// The buildings of `owner` on `island` by building id, with their count and build value in
    /// gold (build_value; only the log).
    [[nodiscard]] std::vector<BuildingCount> buildings_of(std::uint16_t island, PlayerId owner) const;
    /// The attacker's ships within reach of `island` (as landing_beach counts the hostile ones).
    [[nodiscard]] std::vector<std::uint32_t> ships_off(std::uint16_t island, PlayerId player) const;
    /// Logs what a landing meets: the party by type, the towers and soldiers of the defence.
    void log_landing(const AiPlayer& p, const Ship& s, std::uint32_t first_id, PlayerId owner);
    /// Each minute, how the landing parties fare; once the party is gone, its end.
    void watch_landings();
    /// RC1: whether a cart of the city's markets or Kontor would fetch from a building at (x0, y0,
    /// x1, y1) with `road` (new road tiles from the city's roads to it) built: the market's circle
    /// holds the new road and a tile of the building, and its carts reach them on roads.
    [[nodiscard]] bool cart_reaches(const AiPlayer& p, std::int32_t x0, std::int32_t y0, std::int32_t x1,
                                    std::int32_t y1, std::span<const BuildItem> road = {}) const;
    bool farm_room(AiPlayer& p, const assets::BuildingType& b, std::int32_t x0, std::int32_t y0, std::int32_t x1,
                   std::int32_t y1);
    [[nodiscard]] assets::ServiceBits house_services(std::uint16_t island, std::int32_t x, std::int32_t y) const;

    // ---- ai_logistics.cpp ----
    void logistics(AiPlayer& p);
    /// Open1602: frees a colony ship that waited too long for its load.
    void colony_load_timeout(AiPlayer& p);
    /// Gives a colony ship's loading up: the ship back to work, the pause before the next, and the
    /// aggressor's plan with its kept ship and gold.
    void drop_colony_load(AiPlayer& p, const char* why);
    /// A pending loading given up before its timeout: the aggressor's through drop_colony_load,
    /// every other computer's ship only let go (and its timer cleared with `clear_timer`).
    void cancel_colony_load(AiPlayer& p, const char* why, bool clear_timer);
    ShipNote& note(AiPlayer& p, std::uint32_t ship);
    void forget_ships(AiPlayer& p);
    [[nodiscard]] const assets::FigureType* ship_type(const Ship& s) const;
    /// Health of a ship, 128 = undamaged.
    [[nodiscard]] std::uint32_t health128(const Ship& s) const;
    /// Open1602 (3b): the hull (1/32) a ship can lose before it leaves a fight (fights_on).
    [[nodiscard]] std::uint32_t hull_to_spare(const AiPlayer& p, const Ship& s) const;
    /// Whether the ship is healthy enough for a job (kHealthy, as the logistics picks ships).
    [[nodiscard]] bool healthy(const Ship& s) const;
    [[nodiscard]] bool ship_at_city(const Ship& s, const City& c) const;
    bool ship_idle(AiPlayer& p, const Ship& s);
    /// Sends the ship to the city's Kontor, its route and job ended. Open1602: an improved
    /// computer's ship that does not outgun a danger off it (port_safe) makes for safe_port instead,
    /// or stops where it is safe.
    void send_to_city(AiPlayer& p, Ship& s, const City& c);
    /// Whether `s` is on patrol and refuses orders for its white flag (execute): its patrol is not to be
    /// forgotten then, or it sails the route on for good.
    [[nodiscard]] bool patrols_under_flag(AiPlayer& p, const Ship& s);
    /// Stops the ship where it is, its route and job ended.
    void stop_ship(AiPlayer& p, Ship& s);
    void arm_one(AiPlayer& p, City& c, Ship& s);
    /// Open1602: the cannons a city keeps for a stone tower or castle it may still build.
    [[nodiscard]] std::uint32_t cannons_kept(AiPlayer& p, const City& c);
    /// Open1602: cannons onto every warship that lies at one of the computer's Kontors.
    void arm_at_kontors(AiPlayer& p);
    mutable std::vector<std::pair<std::uint32_t, bool>> m_cannon_holds;  ///< arm_one's log only
    bool yard_service(AiPlayer& p);
    Ship* pick_logistics_ship(AiPlayer& p, bool healthy);
    Ship* pick_patrol_ship(AiPlayer& p, bool healthy);
    std::uint32_t patrols(AiPlayer& p, std::uint16_t island);
    void patrol_route(AiPlayer& p, Ship& s, std::uint16_t island);
    /// For an immediate pickup, report and require unbooked stock. Fleet and ascent forecasts
    /// still count an own supplier whose current surplus is already on order. A pickup of tools a
    /// city is out of (tools_critical), and the Industrialist's of what a city's people run out of
    /// (cargo_critical), falls back to runs of `min_run` = kEmergencyRun.
    std::optional<std::size_t> supply_source(AiPlayer& p, const City& to, std::uint8_t ware,
                                             std::uint32_t* pickup = nullptr, const Ship* ship = nullptr,
                                             const City* previous = nullptr, std::uint32_t min_run = kMinSupplyRun,
                                             std::int64_t committed = 0);
    /// Improved computers: whether `c` is a colony without people, without a farm yet and without the
    /// bricks for one (kStarterRun). A supply ship brings it some, from own cities only.
    [[nodiscard]] bool awaits_first_farm(const AiPlayer& p, const City& c) const;
    /// What own ships under way bring a city of a ware: `total` with what they still load.
    struct Inbound {
        std::uint32_t aboard = 0;
        std::uint32_t total = 0;
    };
    [[nodiscard]] Inbound inbound(const AiPlayer& p, const City& to, std::uint8_t ware);
    /// The Industrialist: whether own ships bring `c` a good its people use `use` of a minute before
    /// it runs out, and own cities can fill its store up to `wanted`, so that it needs no bid. Not for good: a stock
    /// below what the runs fill up to for a quarter of an hour counts as not served.
    [[nodiscard]] bool own_freight_covers(AiPlayer& p, const City& c, std::uint8_t ware, std::uint32_t use,
                                          std::uint32_t wanted);
    /// The Industrialist's colony without people and without a toolsmith: the tools it would bid for
    /// (buy_settings), less what own ships bring. Ships fetch them from own cities only.
    [[nodiscard]] std::uint32_t colony_tools_short(const AiPlayer& p, const City& c);
    /// The tools `from` keeps from sale for such colonies a ship can reach.
    [[nodiscard]] std::uint32_t tools_for_colonies(const AiPlayer& p, const City& from);
    /// How much a city that wants `target` of a ware buys: a quarter more.
    [[nodiscard]] static std::uint32_t buy_limit(std::uint32_t target) noexcept;
    /// Improved computers: whether `c` holds less of tools `ware` than a full supply run brings.
    [[nodiscard]] bool tools_critical(const City& c, std::uint8_t ware) const;
    /// Improved computers: how soon a city runs out of a ware a supply ship brings, the lower the
    /// sooner (stock_lasts); building materials under half the kept stock count as out.
    /// kNoUrgency for a ware it makes enough of or does not use.
    [[nodiscard]] std::uint64_t supply_urgency(const City& c, std::uint8_t ware, std::uint32_t target) const;
    /// supply_urgency, for the runs: also what holds an Industrialist city's rise (pause_stock).
    [[nodiscard]] std::uint64_t run_urgency(const AiPlayer& p, const City& c, std::uint8_t w,
                                            std::uint32_t target) const;
    /// Improved computers: whether one of the computer's cities runs out of food within
    /// kHomeFirstMinutes and a ship could bring it some (supply_need).
    [[nodiscard]] bool food_runs_out(AiPlayer& p);
    /// The wares the computer's other supply ships (not `ship`) and the trade cart bring to `to`;
    /// for the original's computers to any city.
    [[nodiscard]] std::vector<std::uint8_t> routed_wares(AiPlayer& p, std::uint32_t ship, const City& to);
    /// Improved computers: what an own city can give of `w` to another own city (0 for nothing).
    /// Improved computers: the budget every plan of theirs that costs gold goes by (ai_budget.cpp):
    /// their gold, what plans under way set aside (reserved), what it does a minute and the cushion.
    [[nodiscard]] Budget gold_budget(const AiPlayer& p) const;
    /// What the computer pays out a minute: running costs, upkeep and the inhabitants' goods bought.
    [[nodiscard]] std::int64_t outflow(const AiPlayer& p) const;
    /// The taxes it can count on: those of its cities whose inhabitants have their food.
    [[nodiscard]] std::int64_t reliable_income(const AiPlayer& p) const;
    /// Whether a city's statistics do not yet cover the budget's horizon.
    [[nodiscard]] bool young_colony(const City& c) const;
    /// What the young colonies will cost a minute beyond what they cost now.
    [[nodiscard]] std::int64_t young_colonies_gap(const AiPlayer& p) const;
    /// The gold a plan under way keeps: a founding's while its ship loads or sails; 0 for the
    /// original's computers and the pirates.
    [[nodiscard]] std::int64_t reserved(const AiPlayer& p) const;
    /// Whether the budget allows the plan (Budget::allows); a refusal is logged as `what`. `own` is
    /// gold that reserved() keeps for this very plan, not counted twice.
    [[nodiscard]] bool can_commit(const AiPlayer& p, const Commitment& c, Spend what, std::int64_t own = 0) const;
    /// The budget a plan of `what` is weighed with, `own` its gold that reserved() keeps: the
    /// aggressor's colonies on a thinner cushion. Shared by can_commit, colony_affordable and
    /// colony_plan, so that what one of them carries the others do.
    [[nodiscard]] Budget spend_budget(const AiPlayer& p, Spend what, std::int64_t own) const;
    /// The gold reserved() keeps for the colony plan (colony_plan), which a colony's budget test
    /// counts as its own.
    [[nodiscard]] std::int64_t planned_colony_gold(const AiPlayer& p) const;
    /// What `amount` (1/32 t) of `w` costs bought, at the price the computer's cities paid lately.
    [[nodiscard]] std::int64_t price_paid(const AiPlayer& p, std::uint8_t w, std::uint64_t amount) const;
    /// What the home city gains a minute once it has `good`: the taxes of the inhabitants it lets
    /// rise, less the other goods they then buy.
    [[nodiscard]] std::int64_t gate_value(const AiPlayer& p, std::uint8_t good) const;
    /// Industrialist: what the home city's people pay more a minute once `good`, which they want, is
    /// fully supplied: content with more goods they bear a higher rate (chosen_tax). 0 for the others.
    [[nodiscard]] std::int64_t tax_gain(const AiPlayer& p, std::uint8_t good) const;
    /// Whether a producer or colony of that upkeep pays for itself by tax_gain and leaves the balance
    /// `net` above zero.
    [[nodiscard]] static bool gain_carries(std::int64_t gain, std::int64_t upkeep, std::int64_t net) noexcept;
    /// What the first fields for `crop`, and the workshop for their harvest, still cost with `fields`
    /// and `shops` of them standing: one field, or the two a workshop takes.
    [[nodiscard]] std::optional<Commitment> first_chain(const AiPlayer& p, std::uint8_t crop, std::uint32_t fields,
                                                        std::uint32_t shops) const;
    /// Industrialist: its second city, small, for a crop its home island does not grow and whose good
    /// pays for it by tax_gain: the Kontor and first_chain. Nothing without a known island for it.
    [[nodiscard]] std::optional<Commitment> gain_colony(const AiPlayer& p, std::uint8_t crop) const;
    /// The wood, tools and bricks an improved computer's ship founds a colony for `crop` with.
    [[nodiscard]] BuildBill colony_goods(const AiPlayer& p, std::uint8_t crop) const;
    /// Industrialist: with one city and less gold than a usual colony takes, only gain_colony founds one:
    /// for its crop alone, and on an island of any size.
    [[nodiscard]] bool early_colony(const AiPlayer& p) const;
    /// Industrialist: its second city `r`, without people, grows a crop for tax_gain with gain_crop's few
    /// buildings alone and waits with the rest of its order until there is the gold a usual colony takes.
    [[nodiscard]] bool colony_stays_small(const AiPlayer& p, const CityPlan& r) const;
    /// Industrialist: asks for gain_colony's alcohol at every look of the home city, ahead of its order.
    /// True while that is under way or the city saves the materials for it.
    bool alcohol_first(AiPlayer& p);
    /// Industrialist: the first fields and workshop, in the current city, for a good none of its
    /// cities makes and that pays for itself by tax_gain, ahead of the stage's order.
    bool gain_crop(AiPlayer& p);
    /// A colony for `crop` as a plan of the budget (0: for room or ore, it opens no class).
    [[nodiscard]] Commitment colony_commitment(const AiPlayer& p, std::uint8_t crop) const;
    /// Improved computers: what one of their cities beyond the home city costs a minute beyond its
    /// taxes, on average over those that cost more than they pay, uninhabited ones included
    /// (want_colony).
    [[nodiscard]] std::int64_t colony_deficit(const AiPlayer& p) const;
    /// Improved computers: their cities as the statistics windows show them, for each island and
    /// all of them (ai_overview.hpp). Taken from the cities' last closed minutes, so it is built
    /// once a game minute (and when the computer's cities change) and read from m_overviews.
    [[nodiscard]] const Overview& overview(const AiPlayer& p) const;
    [[nodiscard]] Overview build_overview(const AiPlayer& p) const;
    /// One good of the computer's cities (of one island, or all) over the last `minutes` as the
    /// window "Warenbilanz" shows it.
    [[nodiscard]] WareView ware_view(const AiPlayer& p, std::uint8_t ware, std::uint32_t minutes,
                                     std::optional<std::uint16_t> island = std::nullopt) const;
    /// Below kMinSupplyRun a donor gives only tools it is not drawing down, beyond 20 t.
    [[nodiscard]] std::uint32_t own_spare(const City& c, std::uint8_t w, std::uint32_t reserve, bool home,
                                          std::uint32_t min_run = kMinSupplyRun) const;
    /// own_spare, for an improved computer's wood, tools and bricks less what the city needs itself.
    [[nodiscard]] std::uint32_t city_spare(AiPlayer& p, const City& c, std::uint8_t w, std::uint32_t reserve,
                                           std::uint32_t min_run);
    /// The Industrialist's: what an own city gives another that is critically short of consumer ware
    /// `w` (cargo_critical): all beyond twice kSpareKeepMinutes of its own people's use, from
    /// kEmergencyRun on; a home city that makes too little for itself gives nothing. `added`: with
    /// that much more in its store.
    [[nodiscard]] std::uint32_t relief_spare(const City& c, std::uint8_t w, bool home, std::uint32_t added = 0) const;
    /// The Industrialist's strongest free ship, or guard with no danger by it, that outguns the
    /// dangers by it and off `to` and is stronger than `than`; null for none.
    [[nodiscard]] Ship* relief_ship(AiPlayer& p, const Ship& than, const City& to);
    /// The Industrialist's: a supply run to `to` by `s`, or for a critical ware by a relief_ship.
    bool relief_route(AiPlayer& p, Ship& s, City& to);
    /// The Industrialist's: a supply ship that turned for a safe port (ships_midroute) hands what its
    /// destination is critically short of to a relief_ship there.
    void relay_cargo(AiPlayer& p);
    /// relay_cargo's transfer: the `onward` cargo of `s` into `port`'s store as far as the run of
    /// `relief` to `to` needs it there beside other runs' loads and the port's own reserve
    /// (relief_spare); the rest, and all other cargo, stays aboard.
    void hand_over(AiPlayer& p, Ship& s, City& port, Ship& relief, City& to,
                   const std::function<bool(const CargoSlot&)>& onward);
    /// Only the log: the changes of cargo_wait for each city with people.
    void cargo_wait_logged(const AiPlayer& p);
    /// Improved computers: the building materials ship `s` takes from `from` to `colony` on its way
    /// to fetch goods there, as entries to load; none for a colony with people, which gets its own runs.
    [[nodiscard]] std::vector<RouteEntry> colony_freight(AiPlayer& p, const Ship& s, const City& from,
                                                         const City& colony);
    /// Whether `c` is the computer's home city.
    [[nodiscard]] bool is_home(const AiPlayer& p, const City& c) const {
        return p.home_valid && c.owner == p.player && c.island == p.home_island && c.index == p.home_city;
    }
    /// Improved computers: what is left to buy of `w` at a partner's city `c` (0 for nothing).
    [[nodiscard]] std::uint32_t partner_spare(AiPlayer& p, const City& c, std::uint8_t w,
                                              std::uint32_t min_run = kMinSupplyRun);
    /// `spare` less what ships have still to load of it. `offered`: it is part of the Kontor's offer,
    /// which may leave out the owner's own bookings already (keeps_booked).
    [[nodiscard]] std::uint32_t unbooked(AiPlayer& p, const City& c, std::uint8_t w, std::uint64_t spare,
                                         std::uint32_t min_run = kMinSupplyRun, bool offered = false);
    /// What the ships whose routes `p` sees have still to load of `w` at `c`; `offered` as for unbooked.
    [[nodiscard]] std::uint64_t booked(AiPlayer& p, const City& c, std::uint8_t w, bool offered = false);
    /// Whether `c` is an Industrialist's town with people and `w` a good of residents, theirs or a
    /// higher class's: its Kontor does not offer what own ships have booked there.
    [[nodiscard]] bool keeps_booked(const AiPlayer& owner, const City& c, std::uint8_t w) const;
    /// Improved computers: what one supply run brings of a ware, by the computer's ships.
    [[nodiscard]] std::uint32_t supply_load(AiPlayer& p);
    /// Improved computers: how many supply runs bring ware `w` to `to` at a time from city `src`,
    /// `seconds` away, so that the city does not run short while they sail.
    [[nodiscard]] std::uint32_t supply_ships_for(AiPlayer& p, const City& to, std::uint8_t w, std::size_t src,
                                                 std::uint32_t seconds);
    /// What a donor keeps of `w` whatever its people use: kMaterialReserve, 5 t of other goods.
    [[nodiscard]] std::uint32_t supply_reserve(std::uint8_t w) const;
    static constexpr std::uint32_t kMaxRunsPerWare = 4;
    static constexpr std::uint32_t kMaxSupplyShips = 8;
    static constexpr std::uint32_t kMaterialReserve = 28 * kTon;  ///< wood, tools and bricks a donor keeps
    static constexpr std::uint32_t kMinSupplyRun = 10 * kTon;     ///< the least a supply run loads
    static constexpr std::uint32_t kEmergencyRun = 3 * kTon;      ///< the least a run for tools_critical loads
    static constexpr std::uint32_t kGainDelay = 5;  ///< minutes from the founding to the first crop (gain_colony)
    static constexpr std::uint32_t kStarterRun = 8 * kTon;  ///< a plantation's bricks (awaits_first_farm)
    static constexpr std::uint64_t kNoUrgency = std::numeric_limits<std::uint64_t>::max();
    /// The wares a supply run brings to `home`, and how much of each it keeps (`target`).
    [[nodiscard]] std::vector<std::uint8_t> supply_wares(const AiPlayer& p, const City& home,
                                                         std::uint32_t* target) const;
    /// Improved computers: each city's trade cart fetches a ware the city lacks from a partner's
    /// city on its island.
    void cart_supply(AiPlayer& p);
    /// Whether a trade cart can drive from the Kontor of `home` to the city `to` on the same island.
    [[nodiscard]] bool cart_gets_through(const AiPlayer& p, const City& home, const City& to);
    /// cart_supply's wait for an enemy near the roads, logged when it starts and ends (only the log).
    void cart_wait_logged(const AiPlayer& p, const City& home, bool waits);
    /// Improved computers: a supply ship at sea, or one taking soldiers home, that no longer outguns
    /// the danger off its port, with none beside it (port_safe), turns for safe_port and is held there.
    void ships_midroute(AiPlayer& p);
    void update_fleet_target(AiPlayer& p);
    /// Improved computers (issue 1210): the ships of four holds a war or the arming for one lacks to
    /// carry the soldiers that would go at once (attack_keeps, landing_most), at most kWarShips.
    [[nodiscard]] std::int32_t war_ships_wanted(AiPlayer& p);
    /// kWarShips of this difficulty; in a war on an enemy team as many as its gold buys.
    [[nodiscard]] std::int32_t war_ships_most(const AiPlayer& p) const;
    /// Improved computers (issue 1210): the soldiers an attack may take: those at the home Kontor first, then
    /// those at guard posts or without an order elsewhere on its island.
    [[nodiscard]] std::vector<Soldier*> muster(const AiPlayer& p, const City& home);
    /// The city whose port an attack sails from (issue 1210): of an improved computer's the one with the
    /// most soldiers on its island (muster), home when as many; its castle may stand on another island.
    [[nodiscard]] City* attack_port(AiPlayer& p);
    /// The own city with a Kontor on the island nearest to `s`, the port it takes soldiers on board at.
    [[nodiscard]] City* port_of(AiPlayer& p, const Ship& s);
    /// Those of `soldiers` on `island` who can walk to where they board `s`, the nearest first.
    [[nodiscard]] std::vector<std::uint32_t> reaching(const AiPlayer& p, const Ship& s, std::uint16_t island,
                                                      std::vector<std::uint32_t> soldiers) const;
    /// How many of `owner`'s soldiers are still on their way to the port of `home` (port_rally).
    [[nodiscard]] std::size_t walking_to_port(PlayerId owner, const City& home);
    /// How many of `home` soldiers at home go when `ships` with some aboard already attack (attack_keeps).
    [[nodiscard]] std::size_t attack_goes(const AiPlayer& p, std::size_t home, const std::vector<Ship*>& ships) const;
    /// The most soldiers ashore for an attack on `t`: landing_most, as many as it takes against towers
    /// or an enemy team.
    [[nodiscard]] std::size_t attack_most(const AiPlayer& p, const City& t) const;
    /// Improved computers: where a city lies on the map, its Kontor (else its island's middle).
    [[nodiscard]] std::pair<std::int32_t, std::int32_t> city_point(const City& c) const;
    /// The middle of an island, in world tiles.
    [[nodiscard]] static std::pair<std::int32_t, std::int32_t> island_point(const WorldIsland& isl) noexcept;
    /// Improved computers: the seconds a ship of the computer takes from (x0, y0) to (x1, y1), an
    /// estimate from the distance and the assigned ship's speed (first ship for forecasts).
    [[nodiscard]] std::uint32_t sail_seconds(const AiPlayer& p, std::pair<std::int32_t, std::int32_t> from,
                                             std::pair<std::int32_t, std::int32_t> to, const Ship* ship = nullptr);
    /// Food already aboard for this port that should arrive before its stores run out.
    [[nodiscard]] std::uint64_t food_inbound(const AiPlayer& p, const City& to);
    /// Improved computers: the stock a city keeps of a ware that a ship brings `seconds` away: the
    /// further, the more, so that it lasts until the ship is back.
    [[nodiscard]] static std::uint32_t supply_buffer(std::uint32_t target, std::uint32_t seconds);
    /// Improved computers: the ships the home city's supply takes, by the wares it lacks and how
    /// far they come from.
    [[nodiscard]] std::int32_t supply_ships_wanted(AiPlayer& p, const City& home);
    void order_ship(AiPlayer& p);
    /// The original's: the cheapest offered ship, for a computer without ships or yard.
    void buy_first_ship(AiPlayer& p);
    /// Open1602: a ship another player offers, bought when it is worth it (Rules::computers_buy_ships).
    bool buy_ship(AiPlayer& p);

    // ---- ai_military.cpp, ai_missions.cpp, ai_landing.cpp, ai_attack.cpp, ai_ground_war.cpp, ai_diplomacy.cpp ----
    [[nodiscard]] std::array<std::uint32_t, 4> army_counts(PlayerId owner) const;
    [[nodiscard]] std::array<std::uint32_t, 4> unit_weights() const;
    [[nodiscard]] std::uint32_t weighted_army(PlayerId owner) const;
    /// With `whole`, from the whole census whatever the computer sees (only the log compares it).
    [[nodiscard]] std::uint32_t army_target(const AiPlayer& p, bool whole = false) const;
    /// Open1602 (rivals): the army a computer keeps whoever else is armed, by its inhabitants, and
    /// the share of the strongest army of another computer, at peace with it or not.
    [[nodiscard]] std::uint32_t rival_army_target(const AiPlayer& p, bool whole = false) const;
    /// Open1602 (feedback 16, K5): the soldiers the war lacks for its next city (Strategy::war_party)
    /// while that city still stands and is the target's; 0 otherwise.
    [[nodiscard]] std::uint32_t war_party_lacking(const AiPlayer& p) const;
    /// Whether castle `b` on `island` is `owner`'s and holds a trained unit.
    [[nodiscard]] bool trained_in(const CostBuilding& b, PlayerId owner, std::uint16_t island) const;
    /// Whether one of `owner`'s castles on `island` holds a trained unit.
    [[nodiscard]] bool castle_ready(PlayerId owner, std::uint16_t island) const;
    /// Whether soldier `s` stands on a tile of one of `owner`'s cities.
    [[nodiscard]] bool in_city_of(PlayerId owner, const Soldier& s) const;
    /// Open1602 (feedback 19, K7, rivals): the weighted strength of the hostile soldiers that stand in
    /// p's cities; 0 for the original's computers.
    [[nodiscard]] std::uint32_t intruder_strength(const AiPlayer& p) const;
    /// Whether p sees b at least as strong as itself: View::strength of both.
    [[nodiscard]] bool stronger(const AiPlayer& p, PlayerId b) const;
    /// The original's computers and an improved one on the hardest level count every unit of
    /// another player; an improved one on the other levels only what a human in its place sees.
    [[nodiscard]] bool sees_all(PlayerId viewer) const;
    /// The weighted army of `owner` as `viewer` sees it: its own whole, of another player with
    /// sees_all() the whole, else the soldiers on islands the viewer discovered (not those in holds
    /// or castles).
    [[nodiscard]] std::uint32_t seen_army(PlayerId viewer, PlayerId owner) const;
    /// Whether a ship of `figure` is of a warship type (also a package's), as its hull shows.
    [[nodiscard]] bool warship(std::uint32_t figure) const;
    /// The cannons of `owner`'s ships afloat as `viewer` sees them: mounted ones of its own or with
    /// sees_all(), else what it can tell of each ship's (guessed_cannons; a ship's window shows no
    /// cannons, its hull its type).
    [[nodiscard]] std::uint32_t seen_cannons(PlayerId viewer, PlayerId owner) const;
    /// Open1602 (G5/B): what fights at sea show of ships' cannons (State::sightings).
    void watch_fights();
    /// The cannons `viewer` takes a foreign ship `s` of type `t` to carry: what a fight showed,
    /// else its type's maximum times the share of their maximum the viewer's own ships of its class
    /// (warships or merchant ships) carry.
    [[nodiscard]] std::uint32_t guessed_cannons(const Ship& s, const assets::FigureType& t, std::uint32_t mounted,
                                                std::uint32_t most) const;
    /// The cannons on `player`'s own warships (`warships`) or merchant ships and their types' maximum.
    void own_cannons(PlayerId player, bool warships, std::uint32_t& mounted, std::uint32_t& most) const;
    /// A ship that can carry cannons: not a cart, of a type with places for them.
    [[nodiscard]] const assets::FigureType* armable(const Ship& s) const;
    [[nodiscard]] std::uint32_t soldiers_on_island(PlayerId owner, std::uint16_t island) const;
    std::vector<Soldier*> soldiers_near(PlayerId owner, const City& c, std::int32_t range, std::size_t max);
    [[nodiscard]] std::uint32_t soldiers_aboard(const Ship& s) const;
    /// Improved computers: a ship without a mission and with soldiers aboard takes them home.
    void troops_home(AiPlayer& p, ShipNote& n);
    /// The holds without cargo, for goods.
    [[nodiscard]] std::uint32_t free_holds(const Ship& s) const;
    /// The units that still fit aboard (sim::free_berths).
    [[nodiscard]] std::uint32_t free_berths(const Ship& s) const;
    /// sim::fit_aboard.
    [[nodiscard]] std::vector<std::uint32_t> fitting(const Ship& s, std::vector<std::uint32_t> soldiers,
                                                     std::size_t max) const;
    /// The castles standing in city `c` of its owner.
    [[nodiscard]] std::vector<const CostBuilding*> castles_in(const City& c) const;
    /// Whether city `c` holds the weapons of one unit of `family`.
    [[nodiscard]] bool arms_in_stock(const City& c, std::uint32_t family) const;
    /// Open1602 (#1047): whether `p` has an empty castle with weapons on an island shared with an
    /// enemy, while `c`'s island has none: that castle recruits first.
    [[nodiscard]] bool front_recruits(const AiPlayer& p, const City& c) const;
    bool queue_unit(AiPlayer& p, const CostBuilding& castle, std::uint32_t family);
    bool guard_post(AiPlayer& p, City& c, CityPlan& r, std::int32_t& x, std::int32_t& y, bool& at_yard);
    void guard(AiPlayer& p, City& c, std::int32_t x, std::int32_t y, std::uint32_t n, bool castle_island);
    bool market_tower(AiPlayer& p, City& c, std::int32_t mx, std::int32_t my);
    /// Open1602: towers against enemy soldiers inside its cities, as a player builds them on the spot.
    void raid_towers(AiPlayer& p);
    /// Takes `want` (1/32 t) of cannons for `c` from the ships that lie at its Kontor; each keeps `leave`.
    void unload_cannons(AiPlayer& p, City& c, std::uint32_t want, std::uint8_t leave);
    void recruit(AiPlayer& p);
    void buy_pirate_peace(AiPlayer& p);
    void ship_send(AiPlayer& p, Ship& s, const Target& t, std::uint8_t mission, std::uint32_t param);
    /// The city a mission's parameter names (island << 8 | city).
    [[nodiscard]] City* param_city(std::uint32_t param);
    void mission_end(AiPlayer& p, Ship& s, ShipNote& n, const char* why = nullptr);
    /// The soldiers board() orders aboard at `at`: those near its Kontor not headed into a building.
    [[nodiscard]] std::vector<std::uint32_t> boarders(const AiPlayer& p, const City& at);
    std::size_t board(AiPlayer& p, Ship& s, const City& at, std::uint32_t max);
    /// Open1602 (BD): sends ship `s` to boarding_water() for the soldiers board() would order at
    /// `home`, if any; whether it did.
    bool move_to_board(AiPlayer& p, Ship& s, ShipNote& n, const City& home);
    void missions(AiPlayer& p);
    void plan_landing(AiPlayer& p, Ship& s, ShipNote& n);
    /// Open1602: a warship (or the troop ship itself) shoots a gap into a walled coast.
    void breach(AiPlayer& p, Ship& s, ShipNote& n, const City& t);
    /// Open1602 (3b): a hostile tower over a landing, as covering_towers() sees it.
    struct TowerCover {
        std::uint16_t x = 0;
        std::uint16_t y = 0;
        std::uint32_t health = 0;  ///< what is left of the building
        std::uint32_t threat = 0;  ///< its fire, 1/32 HP per second
        std::uint64_t value = 0;   ///< its build value, gold
        bool city_rule = false;    ///< counted only as its city has no market or Kontor (F15), logged
    };
    /// Open1602: how many of `towers` count only by the no-market-or-Kontor rule, for the logs.
    [[nodiscard]] static std::size_t by_city_rule(const std::vector<TowerCover>& towers);
    /// Open1602: the straight way of cells from (cx, cy) to the market or Kontor of `c`.
    [[nodiscard]] std::vector<std::pair<std::int32_t, std::int32_t>> way_to(const City& c, std::int32_t cx,
                                                                            std::int32_t cy) const;
    /// Open1602 (3b): the hostile towers whose reach covers the landing at `beach` or the way
    /// from it to the city, the nearest first.
    /// Open1602: covering_towers() for the way from cell (cx, cy); with `goals`, also the towers
    /// covering any standing market or Kontor of the city, which a party attacks all at once.
    [[nodiscard]] std::vector<TowerCover> towers_over_way(const AiPlayer& p, const City& c, std::int32_t cx,
                                                          std::int32_t cy, bool goals = false) const;
    [[nodiscard]] std::vector<TowerCover> covering_towers(const AiPlayer& p, const City& c,
                                                          std::pair<std::int32_t, std::int32_t> beach) const;
    /// Open1602 (3b): enough free warships shell `towers` while troop ship `s` waits, when that
    /// pays in gold; false when the troops land at once.
    /// Open1602 (3b): what shelling `towers` of `t` with `fleet` (the strongest first) would take.
    struct Shelling {
        std::vector<TowerCover> targets;  ///< those the ships reach from the water
        std::size_t ships = 0;            ///< the first ships of the fleet it takes; 0: none suffices
        std::uint64_t loss = 0;           ///< gold, the ships sunk
        std::uint64_t gain = 0;           ///< gold, the towers and the soldiers aboard `troops`
        const char* refusal = nullptr;    ///< why not, or none
    };
    /// The towers of `towers` that `plan` leaves standing: those out of the ships' reach.
    [[nodiscard]] static std::vector<TowerCover> unshelled(const std::vector<TowerCover>& towers, const Shelling& plan);
    [[nodiscard]] Shelling plan_shelling(const AiPlayer& p, const City& t, const std::vector<TowerCover>& towers,
                                         const std::vector<Ship*>& fleet, const Ship* troops) const;
    /// Open1602 (3b): shells `towers` while troop ship `s` waits, waits for a warship, or calls the
    /// landing off; always handles the landing.
    void shell_towers(AiPlayer& p, Ship& s, ShipNote& n, const City& t, const std::vector<TowerCover>& towers,
                      std::pair<std::int32_t, std::int32_t> beach);
    /// Open1602: how many of a party (red figure, health, 0 full) it takes to wreck `towers` of
    /// city `c` on land, against their fire and that of the hostile soldiers on the island: the
    /// party loses a unit to that fire every unit's health in turn, and fires till then, after its
    /// walk from cell `from` (the beach) through their reach. SIZE_MAX when the party does no harm.
    [[nodiscard]] std::size_t storm_needs(const AiPlayer& p, const City& c, const std::vector<TowerCover>& towers,
                                          const std::vector<std::pair<std::uint32_t, std::uint32_t>>& units,
                                          std::pair<std::int32_t, std::int32_t> from, std::size_t* plain = nullptr,
                                          const std::vector<TowerCover>& later = {}) const;
    /// Improved computers (issue 1210): storm_needs for an attack on a city as a whole: after `towers` its
    /// party goes for the city's others but `shelled`, those the ships wreck before; twice as many as needed.
    [[nodiscard]] std::size_t attack_needs(const AiPlayer& p, const City& c, const std::vector<TowerCover>& towers,
                                           const std::vector<std::pair<std::uint32_t, std::uint32_t>>& units,
                                           std::pair<std::int32_t, std::int32_t> from, std::size_t* plain = nullptr,
                                           const std::vector<TowerCover>& shelled = {}) const;
    /// Whether an attack of `p` on city `c` meets `owner` as an enemy.
    [[nodiscard]] bool fought_at(const AiPlayer& p, const City& c, PlayerId owner) const;
    /// The hostile towers standing in the city `c`.
    [[nodiscard]] std::vector<TowerCover> city_towers(const AiPlayer& p, const City& c) const;
    /// Open1602: the half-tile cells (tile centres) of the soldiers' walk from cell `from` to the
    /// nearest tile within `reach8` of `f`; empty when no walk leads there.
    [[nodiscard]] std::vector<std::pair<std::int32_t, std::int32_t>> walk_path(
        const AiPlayer& p, std::uint16_t island, std::pair<std::int32_t, std::int32_t> from, const Fighter& f,
        std::int32_t reach8) const;
    /// The water nearest to the building at (x, y) of `island` from which ship `s` can shoot it: one
    /// it can sail to, within its Shotradius, no wall in between. Nothing without any.
    [[nodiscard]] std::optional<Target> shelling_water(const Ship& s, std::uint16_t island, std::uint32_t x,
                                                       std::uint32_t y) const;
    /// Sends `s` to shoot the building `at` (kMissionBreach), by the water it can shoot it from.
    void shell(AiPlayer& p, Ship& s, const Target& at, std::uint32_t param);
    /// Open1602 (3b): whether ship `s` can shell that building (shelling_water).
    [[nodiscard]] bool shells_from_water(const Ship& s, std::uint16_t island, std::uint32_t x, std::uint32_t y) const;
    /// Open1602: the healthy armed ships without a mission or troops, the strongest first.
    /// With `shelling` also the Industrialist's that shell a Kontor (raid_outpost), for the defence.
    std::vector<Ship*> free_warships(AiPlayer& p, bool shelling = false);
    /// The Industrialist's warships that shell towers or a wall for a landing, for the defence of an
    /// own island the free ones are too weak for.
    std::vector<Ship*> shelling_ships(AiPlayer& p);
    /// Open1602: the first of free_warships() (breach).
    Ship* free_warship(AiPlayer& p);
    /// The strongest free armed ship that takes a party; with `near_city` (step 6: troops for a
    /// colony) the one nearest that city's Kontor among those well armed enough.
    Ship* best_armed_ship(AiPlayer& p, const Target& ref, std::uint32_t max_same, const City* near_city = nullptr,
                          std::uint32_t at_least = 0);
    /// `convoy`: how many ships take the party (more than 1 where towers no fleet wrecks are stormed
    /// or soldiers guard the island).
    /// Open1602 (feedback 17, K2): the attacks `p` started on city `t` within kAttackTriesMs that
    /// landed no soldier since (Strategy::attack_tries), older ones dropped.
    std::size_t attack_tries(AiPlayer& p, const City& t);
    /// Drops `p`'s attack tries on the cities of `owner` (and of cities gone): it landed against them.
    void forget_attack_tries(AiPlayer& p, PlayerId owner);
    bool attack_ok(AiPlayer& p, const City& t, std::size_t& convoy);
    void start_attack(AiPlayer& p, const City& t, std::size_t convoy, Ship* staging = nullptr);
    /// Open1602: the ships that take a party, as best_armed_ship picks one (takes_landing, well
    /// armed), the strongest first; pressing an enemy team, after them the unarmed (carries_party).
    [[nodiscard]] std::vector<Ship*> landing_ships(AiPlayer& p);
    /// Whether `s`, whatever its cannons, is free to carry a party: idle or empty on a supply run.
    [[nodiscard]] bool carries_party(const AiPlayer& p, const Ship& s) const;
    /// Open1602: whether a ware a supply ship's route brings to a city of the computer's runs out
    /// there within kHomeFirstMinutes (supply_urgency), so that the ship stays on it.
    [[nodiscard]] bool supply_run_urgent(const AiPlayer& p, const Ship& s) const;
    /// Open1602: whether the soldiers aboard `s`, off an island of `owner`, are enough alone, with
    /// those ashore, against the towers over their way to a city there and its guards (storm_needs).
    [[nodiscard]] bool storms_alone(const AiPlayer& p, const Ship& s, PlayerId owner);
    /// Open1602: the fewest of `ships`, the first first, whose holds take a party from `home` big
    /// enough to storm `towers` of `t` (storm_needs); `ships` 0 when none is, with the last needs
    /// and party size.
    struct Convoy {
        std::size_t ships = 0;
        std::size_t needs = SIZE_MAX;
        std::size_t has = 0;
        std::size_t plain = SIZE_MAX;  ///< `needs` without the walk under fire (logged)
    };
    /// Open1602 (feedback 16, K5): what attack_ok's convoy `cv` for city `t` lacks, kept as
    /// Strategy::war_party while `t` is of the war's target.
    void note_war_party(AiPlayer& p, const City& t, const Convoy& cv);
    [[nodiscard]] Convoy plan_convoy(const AiPlayer& p, const City& t, const City& home,
                                     const std::vector<TowerCover>& towers, const std::vector<Ship*>& ships,
                                     std::pair<std::int32_t, std::int32_t> from,
                                     const std::vector<TowerCover>& shelled);
    /// Open1602 (issue 1210): the fewest of `ships` that take a party from `home` big enough for the
    /// enemy soldiers on the island of `t` (storm_needs), its soldiers already ashore there counted;
    /// 1 where nobody guards it.
    [[nodiscard]] Convoy plan_garrison(AiPlayer& p, const City& t, const City& home, const std::vector<Ship*>& ships,
                                       std::pair<std::int32_t, std::int32_t> from,
                                       const std::vector<TowerCover>& shelled);
    /// Its soldiers standing on `island` as storm_needs takes a party: figure and health.
    [[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> party_ashore(const AiPlayer& p,
                                                                                    std::uint16_t island) const;
    /// The most soldiers a computer has ashore for an attack (kLandingMost; the original's: 8).
    [[nodiscard]] std::uint32_t landing_most(const AiPlayer& p) const;
    /// How many soldiers beside `home`'s Kontor may still board `s` for the attack on `param`.
    [[nodiscard]] std::uint32_t attack_room(AiPlayer& p, const Ship& s, const City& home, std::uint32_t param);
    /// The ships of the attack on `t` that have boarded sail to `beach` together once none boards any
    /// more, or call the attack off when the guards have become too many.
    void convoy_sails(AiPlayer& p, Ship& s, ShipNote& n, const City& t, std::pair<std::int32_t, std::int32_t> beach);
    void raid_outpost(AiPlayer& p, const City& t);
    void target_scan(AiPlayer& p);
    [[nodiscard]] std::vector<PlayerId> island_enemies(const AiPlayer& a, std::uint16_t island) const;
    /// Open1602: the enemy soldiers (island_enemies) standing on `island`.
    [[nodiscard]] std::uint32_t island_threat(const AiPlayer& p, std::uint16_t island) const;
    /// Open1602: the soldiers home keeps at its Kontor against the enemies on its own island when
    /// it sends troops to a colony: a quarter more than they are, plus one.
    [[nodiscard]] std::uint32_t home_keeps(const AiPlayer& p, const City& home) const;
    /// Open1602 (issue 1032): how many soldiers `a` lacks on the island of `c` to storm the towers over
    /// the way of the soldiers `ready` (never empty) with a quarter to spare (storm_needs); 0 with no
    /// tower there, SIZE_MAX when its soldiers do the towers no harm.
    [[nodiscard]] std::size_t storm_lacking(const AiPlayer& a, const City& c,
                                            const std::vector<std::uint32_t>& ready) const;
    /// Open1602: whether one of `soldiers` can walk to a city of `a`'s own on `island`.
    [[nodiscard]] bool walks_home(const AiPlayer& a, std::uint16_t island,
                                  const std::vector<std::uint32_t>& soldiers) const;
    /// Open1602 (issue 1032): the war arms for the `lacking` soldiers (Strategy::war_party, 0: no
    /// more) while `c` is of its target.
    void arm_for_storm(AiPlayer& a, const City& c, std::size_t lacking);
    void peacetime_orders(AiPlayer& a, std::uint16_t island);
    /// Industrialist: whether a ship brings more soldiers to its party on `island`.
    [[nodiscard]] bool reinforced(const AiPlayer& a, std::uint16_t island, const std::vector<PlayerId>& enemies);
    /// Industrialist: whether its `party` ashore, half of it cannoneers or more, stands for an enemy
    /// soldier walking towards its range.
    [[nodiscard]] bool awaits_defenders(std::uint16_t island, const std::vector<std::uint32_t>& party,
                                        const std::vector<PlayerId>& enemies) const;
    /// Industrialist: at peace with every settler, whether its army is larger than it would raise again.
    [[nodiscard]] bool army_excess(const AiPlayer& p) const;
    bool attack_orders(AiPlayer& a, std::uint16_t island, const std::vector<PlayerId>& enemies);
    /// Open1602: the island tiles the soldiers can walk to from where they stand (closed gates of
    /// others count as walls), one flag per tile of the island map.
    /// Open1602 (feedback 18, D1): whether `a` storms the nest of `pirates` on `island`: it has a
    /// city there, the pirates harmed it lately, and its soldiers there suffice (raid_strong).
    [[nodiscard]] bool pirate_raid_pays(const AiPlayer& a, std::uint16_t island, PlayerId pirates) const;
    /// What a landing on `c` goes for: its markets, or its Kontor's tiles when it has none.
    [[nodiscard]] std::vector<std::pair<std::int32_t, std::int32_t>> attack_targets(const City& c) const;
    /// Open1602: the tiles of `island` from which `p`'s soldiers get to the tiles `from` as way_in
    /// takes them (open land, trees, `owner`'s buildings and walls), one flag per tile.
    [[nodiscard]] std::vector<std::uint8_t> attack_reach(
        const AiPlayer& p, std::uint16_t island, PlayerId owner,
        const std::vector<std::pair<std::int32_t, std::int32_t>>& from) const;
    /// The tiles of an island from which soldiers get to a city's attack_targets.
    struct AttackReach {
        std::uint16_t island = 0;
        std::vector<std::uint8_t> reach;
    };
    /// attack_reach for every city of `owner` with something to attack.
    [[nodiscard]] std::vector<AttackReach> attack_reaches(const AiPlayer& p, PlayerId owner) const;
    /// Whether soldiers unloaded at world tile (x, y) stand where they get to a target of `reaches`.
    [[nodiscard]] bool lands_toward(const AiPlayer& p, std::int32_t x, std::int32_t y,
                                    const std::vector<AttackReach>& reaches) const;
    [[nodiscard]] std::vector<std::uint8_t> land_reach(PlayerId owner, std::uint16_t island,
                                                       const std::vector<std::uint32_t>& soldiers) const;
    /// Open1602: marks in `reach` the tiles `owner`'s soldiers can walk to from the tiles in `open`.
    void walk_flood(PlayerId owner, std::uint16_t island, std::vector<std::uint8_t>& reach,
                    std::vector<std::pair<std::int32_t, std::int32_t>> open) const;
    /// Open1602: the tiles of `c`'s island from which `p`'s soldiers can walk up to the city's
    /// buildings, or with `kontor` to its Kontor, one flag per tile.
    [[nodiscard]] std::vector<std::uint8_t> walk_reach_to(const AiPlayer& p, const City& c, bool kontor) const;
    /// Open1602 (F15): adds the towers of `hostile` to `goals`, the nearest to the middle of
    /// `soldiers` first.
    void tower_goals(std::uint16_t island, const City& hostile, const std::vector<std::uint32_t>& soldiers,
                     std::vector<std::pair<std::int32_t, std::int32_t>>& goals) const;
    /// Open1602: keeps the goals of an attack the soldiers can walk up to; with none of them, the
    /// first obstacle on the cheapest way to one (`way_in`). False, and `goals` as they were, when
    /// neither is found.
    bool reachable_goals(const AiPlayer& a, std::uint16_t island, const City& hostile,
                         const std::vector<std::uint32_t>& soldiers,
                         std::vector<std::pair<std::int32_t, std::int32_t>>& goals) const;
    /// Open1602 (issue 874): the rotation of a gate in place of `a`'s own wall at (x, y) of
    /// `island` where it runs straight, so that its soldiers walled in get out; none elsewhere.
    [[nodiscard]] std::optional<std::uint8_t> own_gate(const AiPlayer& a, std::uint16_t island, std::int32_t x,
                                                       std::int32_t y) const;
    /// Open1602: the tree, field, wall, gate or building of `hostile`'s owner (or a wall of `a`'s
    /// own, own_gate) that stands first on
    /// the cheapest way from the tiles in `reach` to a tile with a goal (`goal_at` >= 0), by its
    /// origin; none if no way leads there.
    [[nodiscard]] std::optional<std::pair<std::int32_t, std::int32_t>> way_in(
        const AiPlayer& a, std::uint16_t island, const City& hostile, const std::vector<std::uint8_t>& reach,
        const std::vector<std::int16_t>& goal_at) const;
    /// Open1602: sends the soldiers on `island` against the soldiers of `enemies` that stand in
    /// one of its cities there; whether it gave an order.
    bool defend(AiPlayer& a, std::uint16_t island, const std::vector<PlayerId>& enemies);
    /// The island the soldier controller looks at next (the original: simply the next one).
    [[nodiscard]] std::optional<std::uint16_t> next_watched_island();
    void island_controller();
    void diplomacy(AiPlayer& p);
    // Strategy (ai_strategy.cpp), improved computers only.
    /// Draws the character once, then looks at every rival: the stances and the goal.
    void plan_strategy(AiPlayer& p);
    /// Draws the character of a computer without one.
    void deal_character(AiPlayer& p);
    /// The war plan: starts a war on a rival it presses, looks every ten minutes whether it gets
    /// anywhere and makes peace when it does not.
    void war_plan(AiPlayer& p, bool broke);
    void stage_attack(AiPlayer& p);
    [[nodiscard]] std::uint32_t expedition_size(const AiPlayer& p, const City& port, bool include_incoming);
    [[nodiscard]] bool reinforce_port(AiPlayer& p, const City& port);
    [[nodiscard]] Ship* raid_transport(AiPlayer& p, std::uint32_t ready);
    [[nodiscard]] City* staging_city(AiPlayer& p);
    [[nodiscard]] std::optional<Target> surprise_beach(const AiPlayer& p, const City& t) const;
    /// Whether the rules keep the computers from starting a war on `b`, another computer
    /// (Rules::computer_wars off).
    [[nodiscard]] bool spares(const AiPlayer& p, PlayerId b) const;
    /// Whether it presses a player of another fixed team (Player::team).
    [[nodiscard]] bool presses_team_enemy(const AiPlayer& p) const;
    [[nodiscard]] bool surprise_target(const AiPlayer& p, PlayerId b) const;
    /// The peace after a war before the next: kWarRestMs, the aggressor's by level (kAggressorRestMinutes).
    [[nodiscard]] std::uint64_t war_rest_ms(const AiPlayer& p) const;
    /// Once under way, a raid still withdraws for passivity or a cash emergency.
    [[nodiscard]] const char* raid_stop(const AiPlayer& p, bool staging = false) const;
    /// Whether the aggressor's cash above the gold kept for a colony is above the war reserve and
    /// its income does not fall: only then it arms beyond the rivals' share (army_target).
    [[nodiscard]] bool aggressor_solvent(const AiPlayer& p) const;
    /// The gold its army budgets count on: the aggressor's without the gold kept for a colony (reserved).
    [[nodiscard]] std::int64_t army_cash(const AiPlayer& p) const;
    /// What `p` sees of `b`'s power (war_measure: known inhabitants and known cities), and the
    /// bounded preference in sailing seconds (at most kNearSeconds) stage_attack gives a rival above the average.
    [[nodiscard]] std::int64_t dominance_bonus(const AiPlayer& p, PlayerId b) const;
    [[nodiscard]] bool conquest_ready(AiPlayer& p);
    /// Declares war on `target` with a war plan (its checks and its end).
    void start_war(AiPlayer& p, PlayerId target);
    /// Alliances: offers, answers and ends them; asks allies for help and helps them.
    void alliances(AiPlayer& p, std::uint64_t last_look_ms, bool broke);
    /// Deep in debt: gives up the city that loses most (not the home city).
    void restructure(AiPlayer& p);
    /// For the log: the events a remembers of b.
    [[nodiscard]] std::string event_text(PlayerId a, PlayerId b) const;
    void end_war(AiPlayer& p, const char* why);
    /// The army and the fleet's cannons of `owner` as `viewer` sees them, weighted as stronger() does.
    [[nodiscard]] std::uint32_t strength(PlayerId viewer, PlayerId owner) const;
    /// strength(), a human's raised on the harder levels (Balance::ai_human_threat_percent).
    [[nodiscard]] std::uint32_t threat_of(PlayerId viewer, PlayerId owner) const;
    [[nodiscard]] std::uint8_t stance_of(const AiPlayer& p, PlayerId other) const;
    /// The gold in hand an improved computer founds a colony with: less while it is after land.
    /// For the colony planned (plan_crop), or for one for `crop`.
    [[nodiscard]] std::int32_t colony_money(const AiPlayer& p) const;
    [[nodiscard]] std::int32_t colony_money(const AiPlayer& p, std::uint8_t crop) const;
    /// The share in percent of the army target the character and the goal ask for.
    [[nodiscard]] std::uint32_t army_percent(const AiPlayer& p) const;
    void pirate_step(AiPlayer& p);
    void pirate_develop(AiPlayer& p);

public:
    [[nodiscard]] bool directs(std::uint32_t ship) const;
    void city_founded(std::uint16_t island, std::uint8_t city);
    void land_freed(std::uint16_t island);
    void founding_query(PlayerId asker, std::uint16_t island);
    void help_asked(PlayerId asker, PlayerId ally, PlayerId enemy);

private:
    // ---- ai_build.cpp ----
    void task_building(AiPlayer& p, std::uint8_t task);
    void task_farm(AiPlayer& p, std::uint8_t task);
    void task_workshop(AiPlayer& p);
    void task_houses(AiPlayer& p);
    void task_public(AiPlayer& p, std::uint8_t task);
    void task_market(AiPlayer& p);
    void task_kontor_more(AiPlayer& p);
    void task_fisher(AiPlayer& p);
    void task_shipyard(AiPlayer& p);
    void task_shipyard_upgrade(AiPlayer& p);
    void task_kontor_upgrade(AiPlayer& p);
    void task_paving(AiPlayer& p);
    void task_towers(AiPlayer& p);
    void task_military(AiPlayer& p);
    void task_denkmal(AiPlayer& p);
    void task_pirate_houses(AiPlayer& p);
    void task_roads(AiPlayer& p);
    void task_layout(AiPlayer& p);
    void task_survey(AiPlayer& p);
    /// Open1602: the survey found fewer houses or markets than the last one (a fire, a demolition):
    /// their searches look anew, and a house left without market and Kontor gets a market again.
    void rebuild_lost(AiPlayer& p, const City& c, CityPlan& r, std::uint16_t houses_before,
                      std::uint16_t markets_before);
    /// False for a tile that is no building origin of the city (the survey has nothing there).
    bool survey_tile(AiPlayer& p, const City& c, CityPlan& r, std::uint32_t x, std::uint32_t y, SurveyFinds& finds);
    void sweep(AiPlayer& p);
    /// Open1602: pulls down the producer at (x, y) if the city has no use for it (more workshops
    /// than their raw material keeps busy, or one switched off while its good fills the warehouse)
    /// and that pays by the game's refund rule (worth_demolishing); true if it did.
    bool demolish_surplus(AiPlayer& p, const City& c, CityPlan& r, const Tile& t, std::int32_t x, std::int32_t y);
    /// Open1602: notes the farm at (x, y), which has too little room for its fields, to be moved
    /// (Rules::moving) when the city plans its next building; true if it stays for that.
    bool move_farm_later(AiPlayer& p, const City& c, CityPlan& r, const Tile& t, std::int32_t x, std::int32_t y);
    /// Open1602: plans the search for a site to move the farm noted by move_farm_later to; true if
    /// it was planned.
    bool relocate_farm(AiPlayer& p, const City& c, CityPlan& r);
    /// Some human still in the game (or, for `role` Computer, another computer that settles) has no
    /// peace treaty with the computer.
    [[nodiscard]] bool at_war_with(const AiPlayer& p, PlayerRole role) const;
    /// Whether the sweep builds walls: at `war` with a human, or at peace from the citizens' level on.
    /// Open1602: an improved computer at peace only while its budget, on its taxes without its sales,
    /// carries them, or while another computer's war, an attack or enemy soldiers threaten it.
    [[nodiscard]] bool builds_walls(AiPlayer& p, bool war);
    /// The wall or gate the sweep puts on tile (x, y) of the current city, if any. At war: walls
    /// on the border away from other cities and on the coast. At peace: walls on the border
    /// towards other cities and on the coast, gates where a wall crosses a road. A road under a
    /// new wall is demolished at once.
    std::optional<BuildItem> wall_item(AiPlayer& p, const City& c, const Tile& t, std::int32_t x, std::int32_t y,
                                       bool war);
    /// A wall of the city with no coast within two tiles and no neighbour outside the city.
    [[nodiscard]] bool inner_wall(AiPlayer& p, std::int32_t x, std::int32_t y);
    void kontor_restore(AiPlayer& p);
    std::size_t build(AiPlayer& p, std::vector<BuildItem> items, bool orient);
    std::int32_t road_line(AiPlayer& p, std::int32_t x, std::int32_t y, std::int32_t len, std::uint8_t dir, bool force);
    std::int32_t road_three(AiPlayer& p, std::int32_t x, std::int32_t y, std::uint8_t dir, std::int32_t right,
                            std::int32_t left, std::int32_t back, bool force);
    void plaza_ring(AiPlayer& p);
    /// The city's own woodcutters whose reach may cover a tile within `n` rings of the rectangle.
    [[nodiscard]] std::vector<WoodReach> woodcutters_near(AiPlayer& p, std::int32_t x0, std::int32_t y0,
                                                          std::int32_t x1, std::int32_t y1, std::int32_t n);
    /// The player's pastures near the rings around x0..x1, y0..y1, each with the grass fields it has
    /// beyond those the sweep wants.
    [[nodiscard]] std::vector<PastureSpare> pastures_near(AiPlayer& p, std::int32_t x0, std::int32_t y0,
                                                          std::int32_t x1, std::int32_t y1, std::int32_t n);
    /// Whether a ground mark (swamp, desert, landscape) is a spot the improved computer plants on.
    [[nodiscard]] bool mark_spot(const AiPlayer& p, const Tile& t, std::int32_t x, std::int32_t y,
                                 const assets::BuildingType& field, std::uint8_t field_ware) const;
    /// Whether the budget allows `fields` fields of `field_ware` (the sweep's refill of a full farm).
    [[nodiscard]] bool gaps_affordable(const AiPlayer& p, std::uint8_t field_ware, std::int32_t fields) const;
    /// Open1602 (feedback 21, K1): demolishes the trees of the pasture at (`x`, `y`) as the key
    /// "Plant all farm fields" does, the city's own woodcutters' trees only up to `fell` (counted
    /// down, and up in `felled`); the number taken down.
    std::int32_t clear_pasture(AiPlayer& p, std::int32_t x, std::int32_t y, const std::vector<WoodReach>& woods,
                               std::int32_t& fell, std::int32_t& felled);
    void fill_fields(AiPlayer& p, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1,
                     std::int32_t rings_n, std::uint8_t field_ware, std::uint8_t radius, std::int32_t fell);
    /// The fields the maintenance sweep wants a farm to have.
    [[nodiscard]] static std::int32_t fields_needed(const assets::BuildingType& farm) noexcept;
    void slot_built(AiPlayer& p, std::uint8_t slot);
    void slot_ok(AiPlayer& p, std::uint8_t slot);
    std::uint16_t slot_fail(AiPlayer& p, std::uint8_t slot);
    [[nodiscard]] std::int32_t slot_present(const AiPlayer& p, std::uint8_t slot) const;
    std::size_t demolish_tile(AiPlayer& p, std::int32_t x, std::int32_t y);  ///< buildings removed
    std::optional<BuildItem> chapel_site(AiPlayer& p, const assets::BuildingType& chapel, std::int32_t hx,
                                         std::int32_t hy);
    /// Last resort for a doctor or chapel: replace one house if the service reaches enough others.
    bool service_swap(AiPlayer& p, const PublicTask& def);

    Simulation& m_sim;
    World& m_world;
    const assets::BuildingTable& m_buildings;
    /// The economy's figures from the building table (P2.1), read once.
    Sheet m_sheet;
    std::vector<Crop> m_crops;           ///< what the table makes of each crop
    std::vector<CropGood> m_crop_goods;  ///< and the goods only they bring
    State& m_state;
    Player m_nobody;  ///< stands in for a player slot that is gone
    /// Producers by ware: up to four records per ware, in file order.
    std::vector<std::vector<const assets::BuildingType*>> m_producers;
    /// The producers of the packages' goods, slots kSlots and up (ai_chains.hpp).
    std::vector<PackageNeed> m_package_needs;

    /// Soldiers and ships counted once per AI tick (TB-9): the computers ask for them per island
    /// and per player many times a tick. Used only inside tick(), where the units change only
    /// through execute(), which drops it; elsewhere the queries walk the lists as before.
    struct Census {
        bool valid = false;
        std::size_t players = 0;
        std::size_t islands = 0;
        std::vector<std::uint32_t> on_island;               ///< [owner * islands + island], not away
        std::vector<std::array<std::uint32_t, 4>> army;     ///< [owner] by family: living soldiers
        std::vector<std::array<std::uint32_t, 4>> aboard;   ///< [owner] by family: soldiers in holds
        std::vector<std::uint32_t> cannons;                 ///< [owner]: cannons of ships afloat
        std::vector<std::vector<std::uint32_t>> own_ships;  ///< [owner]: slots of own_ships()
    };
    [[nodiscard]] const Census* census() const;
    mutable Census m_census;
    /// upgrade_materials' eligible ascents by class, counted once per city within an Improved tick
    /// and dropped with the census.
    struct UpgradeReady {
        std::uint16_t island = 0;
        std::uint8_t city = 0;
        std::array<std::uint32_t, assets::kMaxResidentClasses> ready{};
    };
    mutable std::vector<UpgradeReady> m_upgrade_ready;
    struct Supply {
        std::uint16_t island;
        std::uint8_t city;
        std::uint8_t ware;
        std::uint32_t rate;
    };
    /// Cleared at tick entry and before every forwarded command, even if rejected. Production
    /// statistics advance outside the AI step. Only commands can change a producer or its
    /// city during an Improved tick. Classic and out-of-tick queries always rescan.
    mutable std::vector<Supply> m_supply;
    /// overview() by player: built from the cities' closed minutes only, for the minutes closed
    /// before `minute` and the cities in `cities`, so a saved game rebuilds the same one.
    struct OverviewCache {
        bool valid = false;
        std::uint64_t minute = 0;
        std::vector<std::uint32_t> cities;  ///< the indices of the computer's cities
        Overview view;
    };
    mutable std::vector<OverviewCache> m_overviews;
    /// gold_budget's flows per player, worked out once per game time step: the running costs and the
    /// goods bought are summed over every city and minute.
    struct BudgetCache {
        bool valid = false;
        std::uint64_t ms = 0;
        std::int64_t net = 0;
        std::int64_t outflow = 0;
        std::int64_t reliable = 0;
    };
    mutable std::vector<BudgetCache> m_budgets;
    /// What every city's buildings and every player's army cost a minute (running_costs,
    /// military_upkeep), summed once a step for all computers until a command changes something.
    struct Flows {
        bool valid = false;
        std::vector<std::int32_t> costs;    ///< by city, as World::cities
        std::vector<std::uint32_t> upkeep;  ///< by player
    };
    [[nodiscard]] const Flows& flows() const;
    mutable Flows m_flows;
    /// free_land's count per island and city, by block of the map: the block's revision and the
    /// land its tiles take (revision 0: not counted yet; revisions start at 1).
    struct FreeLandBlock {
        std::uint64_t revision = 0;
        std::int64_t lost = 0;
    };
    mutable std::map<std::pair<std::uint16_t, std::uint8_t>, std::vector<FreeLandBlock>> m_free_land;
    /// deposit_access by island, city and the mountain's origin: the newest block revision around the
    /// mountain (0: not looked at yet) and the city's Kontor it was found with.
    struct DepositFound {
        std::uint64_t revision = 0;
        std::int32_t kx = 0;
        std::int32_t ky = 0;
        DepositAccess access{};
        std::int32_t x = 0;
        std::int32_t y = 0;
    };
    std::map<std::tuple<std::uint16_t, std::uint8_t, std::uint32_t, std::uint32_t>, DepositFound> m_deposits;
    /// cart_gets_through() by island and the two cities: the island's revision (0: not looked at yet)
    /// and the players' closed gates it was found with.
    struct CartWay {
        std::uint64_t revision = 0;
        std::uint64_t gates = 0;
        bool open = false;
    };
    std::map<std::tuple<std::uint16_t, std::uint8_t, std::uint8_t>, CartWay> m_cart_ways;
    /// cart_reach() by island and city, and its finder.
    mutable std::map<std::pair<std::uint16_t, std::uint8_t>, CartReach> m_cart_reach;
    mutable PathFinder m_reach_finder;
    /// The step colony_plan last ran in, per player.
    std::vector<std::uint64_t> m_colony_plan_ms;
    /// P2.9, only the log: a home build's gold at the budget's horizon and its cost (plan_building).
    struct HomeBuildValue {
        std::uint64_t ms = 0;
        std::int64_t gold = 0;
        std::int64_t cost = 0;
    };
    /// The home builds planned within the last budget horizon, per player (only the log).
    std::vector<std::vector<HomeBuildValue>> m_home_builds;
    /// Of `p`'s home builds of the last horizon, the one with the most gold per gold (none: 0/0).
    [[nodiscard]] HomeBuildValue best_home_build(const AiPlayer& p) const;
    /// The game minute of the last refusal logged, per player and kind of plan (only the log).
    mutable std::vector<std::array<std::uint64_t, kSpends>> m_refusals_logged;
    mutable std::vector<std::uint64_t> m_room_logged;  ///< by player, the game minute of log_room's line
    const char* m_colony_refusal = "loading";          ///< want_colony's last refusal (only the log)
    /// room_feasible's answer per player, worked out once a step.
    struct RoomFeasible {
        bool valid = false;
        std::uint64_t ms = 0;
        bool value = false;
    };
    mutable std::vector<RoomFeasible> m_room_feasible;
    /// Puts the caches the decisions read back as they were: what only the log asks for in between must
    /// not fill them earlier than a decision would, or a game played with the log takes another course.
    class LogOnly {
    public:
        explicit LogOnly(const Engine& engine)
            : m_engine(engine),
              m_census(std::move(engine.m_census)),
              m_upgrade_ready(std::move(engine.m_upgrade_ready)),
              m_supply(std::move(engine.m_supply)),
              m_overviews(std::move(engine.m_overviews)),
              m_budgets(std::move(engine.m_budgets)),
              m_flows(std::move(engine.m_flows)),
              m_room_feasible(std::move(engine.m_room_feasible)) {
            // The log works on copies: a reference a decision holds into a cache stays valid.
            engine.m_census = m_census;
            engine.m_upgrade_ready = m_upgrade_ready;
            engine.m_supply = m_supply;
            engine.m_overviews = m_overviews;
            engine.m_budgets = m_budgets;
            engine.m_flows = m_flows;
            engine.m_room_feasible = m_room_feasible;
        }
        ~LogOnly() {
            m_engine.m_census = std::move(m_census);
            m_engine.m_upgrade_ready = std::move(m_upgrade_ready);
            m_engine.m_supply = std::move(m_supply);
            m_engine.m_overviews = std::move(m_overviews);
            m_engine.m_budgets = std::move(m_budgets);
            m_engine.m_flows = std::move(m_flows);
            m_engine.m_room_feasible = std::move(m_room_feasible);
        }
        LogOnly(const LogOnly&) = delete;
        LogOnly& operator=(const LogOnly&) = delete;

    private:
        const Engine& m_engine;
        Census m_census;
        std::vector<UpgradeReady> m_upgrade_ready;
        std::vector<Supply> m_supply;
        std::vector<OverviewCache> m_overviews;
        std::vector<BudgetCache> m_budgets;
        Flows m_flows;
        std::vector<RoomFeasible> m_room_feasible;
    };
    /// Why need_shipyard() builds no yard: the last reason logged per player (only the log).
    enum class YardWait : std::uint8_t {
        Unlogged,
        None,
        NoHome,
        Enough,
        Idle,
        Bought,
        Missing,
        Money,
        Pending,
        Waiting,
        Survey,
        Away,
        Elsewhere,
        Unsurveyed,
        Weaving,
        Attempts,
        Locked,
        Afford
    };
    mutable std::vector<YardWait> m_yard_logged;
    /// cart_supply's cities whose cart waits for an enemy near the roads, as last logged (only the log).
    struct CartLogged {
        PlayerId player = 0;
        std::uint16_t island = 0;
        std::uint8_t city = 0;
        std::uint32_t passes = 0;
    };
    std::vector<CartLogged> m_cart_logged;
    /// cargo_wait of the Industrialist's cities as last logged (only the log).
    struct CargoLogged {
        PlayerId player = 0;
        std::uint16_t island = 0;
        std::uint8_t city = 0;
        std::uint8_t ware = 0;
        CargoWait wait = CargoWait::None;
    };
    std::vector<CargoLogged> m_cargo_logged;
    /// Player and city whose sealed beaches were logged (only the log).
    mutable std::vector<std::pair<PlayerId, std::uint32_t>> m_sealed_logged;
    /// fleet_defense's threats as last logged, per player and island (only the log): a line when the
    /// ships sent or the choice to meet change, and one with the passes when the threat is gone.
    struct FleetLogged {
        PlayerId player = 0;
        std::uint16_t island = 0;
        std::size_t ships = 0;
        bool meet = false;
        PlayerId nearest = 0;  ///< the owner of the hostile ship nearest the island
        std::uint32_t passes = 0;
        std::uint32_t idle = 0;  ///< passes with no ship to send
    };
    std::vector<FleetLogged> m_fleet_logged;
    std::uint32_t m_fleet_lines = 0;
    /// The answers of open_sea_joined and wide_sea_joined for an island, at SeaMap::revision().
    struct OpenSea {
        std::uint64_t revision = 0;
        std::vector<std::uint8_t> tiles;
    };
    mutable std::map<std::uint16_t, OpenSea> m_open_sea;
    mutable std::map<std::uint16_t, OpenSea> m_wide_sea;
    /// Forgets what is kept of cities that are gone.
    void drop_lost_cities();
    std::size_t m_cities_kept = 0;  ///< the cities at the last drop_lost_cities
    /// need_public's last held line by island, city and slot: the gate and its ware (only the log).
    mutable std::map<std::tuple<std::uint16_t, std::uint8_t, std::uint8_t>, std::pair<const char*, unsigned>>
        m_held_logged;
    /// Player and city attack_ok passes over for towers out of the fleet's reach (only the log).
    mutable std::vector<std::pair<PlayerId, std::uint32_t>> m_skips_logged;
    /// The same for a city whose guards outnumber the party (only the log).
    mutable std::vector<std::pair<PlayerId, std::uint32_t>> m_guards_logged;
    /// log_seen_cities' lines written, as viewer, owner, island, place and counts (only the log): a
    /// search asks the same islands again and again, the log says each verdict once.
    mutable std::vector<std::tuple<PlayerId, PlayerId, std::uint16_t, char, std::uint32_t, std::uint32_t>>
        m_seen_logged;
    /// log_decision's id: the game time of the last decision logged and how many were logged at
    /// it (only the log).
    mutable std::uint64_t m_decision_ms = 0;
    mutable std::uint32_t m_decision_seq = 0;
    /// log_value only: last line by player, island, city, ware and supply vs build, and this tick's baselines.
    mutable std::map<std::tuple<PlayerId, std::uint16_t, std::uint8_t, std::uint8_t, bool>, std::uint64_t> m_value_ms;
    mutable std::map<std::tuple<PlayerId, std::uint16_t, std::uint8_t>, CityProjection> m_value_baselines;
    /// Per player: the game time of track's next lines (only the log).
    mutable std::vector<std::uint64_t> m_track_ms;
    /// P2.9, only the log: what each own city's stage handler did in the track window (track idle).
    struct CityVisits {
        std::uint16_t island = 0;
        std::uint8_t city = 0;
        std::uint8_t stage = 0;
        std::uint32_t visits = 0;
        std::uint32_t done = 0;      ///< visits that ended with nothing to do (nothing_to_do)
        std::uint8_t hold_kind = 0;  ///< the last order entry that held the visit (StageNeed::Kind + 1)
        std::uint8_t hold_slot = 0;
    };
    struct IdleWindow {
        std::uint32_t decisions = 0;
        std::vector<CityVisits> cities;
    };
    mutable std::vector<IdleWindow> m_idle;
    /// The window's entry of city `c` of `p` (only the log).
    CityVisits& visits_of(const AiPlayer& p, const City& c) const;
    /// Per player: war_supplied's gold held back by the floor alone at the last look (only the log).
    std::vector<bool> m_floor_logged;
    /// Per player: why its war on a rival it presses waited at the last look (war_plan; only the log).
    std::vector<std::string_view> m_war_held_logged;
    /// Per island and city: the fires and plagues logged at the last look (only the log).
    struct DisasterLog {
        std::uint16_t island = 0;
        std::uint8_t city = 0;
        std::uint32_t fires = 0;
        std::uint32_t plagues = 0;
    };
    std::vector<DisasterLog> m_disaster_logged;
    /// Per player, the yard sites of the running search refused because the yard's carriers would
    /// reach no store (only the log).
    std::vector<std::uint32_t> m_yard_unreached;
    void log_yard(const AiPlayer& p, YardWait why) const;
    /// The castles way_out() keeps units in, as player, island, x, y (only the log: a castle is
    /// logged when its way out closes, not at every recruit pass).
    mutable std::vector<std::tuple<PlayerId, std::uint16_t, std::uint16_t, std::uint16_t>> m_castles_kept;
    /// The landing parties log_landing() follows (only the log).
    std::vector<LandingWatch> m_landings;
    /// Per city, the minutes of statistics log_supply() last wrote at (only the log).
    std::vector<std::uint32_t> m_supply_logged;
    /// Free land from which `grown` grows a stage's orders, during the grow pass of `run_stage`.
    std::uint32_t m_grow_from = 0;  ///< 0: kGrowFrom
    /// The order and plan of can_place(), reused so that a site test allocates nothing.
    mutable BuildOrder m_place_order;
    mutable BuildPlan m_place_plan;
    /// Free green land and trees of an island whose Kontor site is sought (task 3), kept per
    /// island while its tiles stay the same: each region and each computer asks again (TB-13).
    struct SiteCounts {
        std::uint64_t revision = 0;  ///< the newest block revision of the island's map
        AreaCount green;
        AreaCount trees;
        AreaCount fish;     ///< fish shoals, growing or ripe
        AreaCount fishers;  ///< fishing huts of anyone
    };
    const SiteCounts& site_counts(std::uint16_t island);
    /// Open1602: whether a fishing hut on the beach tile (x, y) finds as many shoals and no other
    /// hut as search_fisher wants; fisher_room: whether such a tile lies near a Kontor at (cx, cy).
    [[nodiscard]] static bool fisher_spot(const SiteCounts& counts, std::int32_t x, std::int32_t y);
    [[nodiscard]] bool fisher_room(std::uint16_t island, const SiteCounts& counts, std::int32_t cx, std::int32_t cy);
    std::vector<std::optional<SiteCounts>> m_site_counts;
    /// The free land regions of an island (task 2) and its free beach tiles (task 3), kept per
    /// island while its tiles stay the same: every pass of the island search tests the islands
    /// again (TB-13).
    struct AreaScan {
        std::uint64_t revision = 0;  ///< 0: none yet
        std::vector<Region> regions;
        std::int32_t total = 0;
        std::vector<std::pair<std::int32_t, std::int32_t>> beach;  ///< row by row, left to right
    };
    const AreaScan& area_scan(std::uint16_t island);
    /// The regions of free settling ground of an island (runs of 5 both ways, connected), their
    /// total area and the beach tiles of no city.
    void scan_area(std::uint16_t island, AreaScan& out) const;
    std::vector<AreaScan> m_area_scans;
    /// Whether the water tile (x, y) of an island joins the sea around it (Open1602): false on a
    /// lake inside the island, and on land. Water stays where it is during a game, so each
    /// island's map of it is made once, at the first question.
    [[nodiscard]] bool open_water(std::uint16_t island, std::int32_t x, std::int32_t y);
    std::vector<std::vector<std::uint8_t>> m_open_water;  ///< per island, row by row: 1 open water
    /// The newest block revision of an island's map: equal while none of its tiles changed.
    [[nodiscard]] std::uint64_t island_revision(std::uint16_t island) const;
    /// city_defenceless, from one scan of the island per revision for all its cities (TB-9).
    struct Defences {
        bool valid = false;
        std::uint64_t revision = 0;
        std::array<bool, 256> defended{};  ///< by city number
    };
    [[nodiscard]] bool defenceless(std::uint16_t island, std::uint8_t city);
    std::vector<Defences> m_defences;  ///< by island
    /// Open1602: where a city's houses go. A disc about the market nearest the Kontor, as large as
    /// the room its houses and the next ones need (with roads and public buildings), on the island's
    /// free and town land; kept while the island's tiles stay the same, and found again from them
    /// alone after a game is loaded.
    const TownZone& town_zone(AiPlayer& p);
    void choose_district(const AiPlayer& p, TownZone& z) const;
    /// Open1602: whether the current town grows by the Industrialist's plan (shuts_in, roads seven
    /// tiles apart, extend_district): from its first full district on. A young town stays close about
    /// its market; only the plots of its public buildings are kept from the first market on.
    [[nodiscard]] bool plans_districts(const AiPlayer& p) const;
    /// Open1602 (docs/industrialist.md): the ground the Industrialist's capital keeps on the
    /// plots of its town plan (CityPlan::plots), which its first market brings (plan_district): the
    /// places of the services still to come, the room beside the first church for a cathedral, and the
    /// lines of the roads around each plot. A place another building stands on, or whose service the
    /// plot has already, is free for houses. Only a preference of the searches: where the land allows
    /// no plot there is none, and a house takes reserved ground once no other is left. Kept while the
    /// island's tiles and the plots stay the same, and found again from them after a game is loaded.
    const std::vector<ServiceArea>& service_areas(AiPlayer& p);
    /// The land about a tile that plots are fitted to.
    struct PlotGround;
    [[nodiscard]] PlotGround plot_ground(const AiPlayer& p, TilePos middle) const;
    /// The first plots of a town about `market`: a centre of 8 x 6 tiles for church, bath house and
    /// theatre, and across each of its four road crossings a block of 5 x 6 with a place for every
    /// small service, each either way round, as far as they fit. None on cramped land.
    void plan_district(const AiPlayer& p, CityPlan& r, TilePos market) const;
    /// Another plot for the public building searched for, where one whose place reaches enough houses
    /// without it finds room: a block, or a centre for church, bath house or theatre. From the first
    /// full district on, and never for a chapel, whose reach is too short to lay a town out by.
    bool extend_district(AiPlayer& p, const assets::BuildingType& b, std::int32_t least);
    /// Whether a tile lies on a plot of the town, where no road goes.
    [[nodiscard]] bool on_plot(AiPlayer& p, std::int32_t x, std::int32_t y);
    /// Whether the search's best site stands on reserved ground and these tiles do not: they replace it,
    /// whatever both score.
    [[nodiscard]] bool frees_plot(AiPlayer& p, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1);
    /// Lays the roads around a plot side by side, those beside `site` alone if given, each from where
    /// it meets the city's roads, until enough tiles for new sites (kOpeningRoad) lie; how many it laid.
    std::int32_t pave_plot(AiPlayer& p, const ServicePlot& plot, const ServiceArea* site = nullptr);
    /// Joins the Industrialist's public building at (x, y) to its town's roads, along the plot it
    /// stands on if any.
    void join_service(AiPlayer& p, std::int32_t x, std::int32_t y);
    /// The new roads open the city's searches again when there are enough of them.
    void roads_laid(AiPlayer& p, std::int32_t placed);
    [[nodiscard]] bool on_service_land(AiPlayer& p, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1);
    /// Whether no other building may stand on these tiles yet: they are reserved, and more roads may
    /// still open the search's slot another site. Its last search before it is given up may take them,
    /// if it has found no other site. So too the opening of a block of houses (spoils_block).
    [[nodiscard]] bool keeps_for_services(AiPlayer& p, std::int32_t x0, std::int32_t y0, std::int32_t x1,
                                          std::int32_t y1);
    /// Whether the search's slot gets another search, with more roads, should this one find nothing.
    [[nodiscard]] bool searches_again(AiPlayer& p);
    /// The score of a house, workshop or farm site: nothing where keeps_for_services() holds, also for
    /// the ground a farm's `reach` takes for its fields, and the least of all on reserved ground otherwise.
    [[nodiscard]] std::int32_t spare_service_land(AiPlayer& p, std::int32_t score, std::int32_t x0, std::int32_t y0,
                                                  std::int32_t x1, std::int32_t y1, std::int32_t reach = 0);
    /// Whether a house (or a workshop of its size) at (x, y) would shut itself, a house beside it or a
    /// free lot beside it off from every tile people walk on: the middle of a block of 3 x 3 lots
    /// keeps one side open.
    [[nodiscard]] bool shuts_in(const AiPlayer& p, std::int32_t x, std::int32_t y) const;
    /// A block of 3 x 3 lots the Industrialist's town has begun: at least one house stands on a lot, and the
    /// road around it lies but for one side at most (kOpeningRoad), which can still be laid.
    struct HouseBlock {
        std::int32_t x = 0;  ///< its first lot's tile
        std::int32_t y = 0;
        std::int32_t homes = 0;
        std::vector<BuildItem> ring;    ///< the missing road around it
        std::vector<ServiceArea> ways;  ///< the ways through a side lot to a middle lot without a road, two tiles each
        std::vector<ServiceArea> lots;  ///< open for houses
        std::int32_t spur = 0;          ///< tiles of road missing on the shortest of the ways
        [[nodiscard]] ServiceArea middle() const { return {x + 2, y + 2, x + 3, y + 3, 0}; }
        /// Whether a building here leaves the middle lot no way.
        [[nodiscard]] bool shuts(const ServiceArea& a) const {
            return !ways.empty() &&
                   std::ranges::all_of(ways, [&](const ServiceArea& w) { return w.overlaps(a.x0, a.y0, a.x1, a.y1); });
        }
        [[nodiscard]] bool takes(const ServiceArea& a) const {
            return std::ranges::any_of(lots, [&](const ServiceArea& l) { return l.x0 == a.x0 && l.y0 == a.y0; });
        }
        /// Whether a house here stands on one of the nine lots, not across them or the road around them.
        [[nodiscard]] bool fits(const ServiceArea& a) const {
            return a.x0 >= x && a.y0 >= y && a.x1 <= x + kOpeningRoad - 2 && a.y1 <= y + kOpeningRoad - 2 &&
                   (a.x0 - x) % 2 == 0 && (a.y0 - y) % 2 == 0;
        }
        /// The road tiles a house on this lot brings: the missing side, and the way to the middle.
        [[nodiscard]] std::size_t road(const ServiceArea& a) const {
            return ring.size() + (a.x0 == x + 2 && a.y0 == y + 2 ? static_cast<std::size_t>(spur) : 0U);
        }
    };
    /// The fullest block still to complete on whose lots or missing road these tiles lie. Read from the
    /// tiles about them alone. None for other computers.
    [[nodiscard]] std::optional<HouseBlock> house_block(AiPlayer& p, const ServiceArea& at);
    /// Whether the gold pays `tiles` of road and the house after them, and what houses leave in hand (need_houses).
    [[nodiscard]] bool pays_block(const AiPlayer& p, const assets::BuildingType& house, std::size_t tiles) const;
    /// Whether a building other than a house would take the middle lot of such a block, its missing road or its
    /// last opening.
    [[nodiscard]] bool spoils_block(AiPlayer& p, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1);
    /// Whether house `h` does without service `bit`: another building in reach stands in for it (a
    /// church for a chapel, a college for a school), or fires are disabled.
    [[nodiscard]] bool spares_service(const House& h, assets::ServiceBits bit) const;
    /// spares_service for every house of the Industrialist's city `c` (false for a city without any).
    [[nodiscard]] bool service_replaced(const AiPlayer& p, const City& c, assets::ServiceBits bit) const;
    /// The sweep's look at a public building: pulled down once every house it serves spares it.
    bool drop_replaced_service(AiPlayer& p, const City& c, CityPlan& r, const Tile& t, std::int32_t x, std::int32_t y);
    /// Whether the Industrialist's other cities make enough of consumer good `ware` beyond their own
    /// use for its capital `c`, `c` has kFoodAheadMinutes of its use in store, and by its goods
    /// ledger own ships kept landing all it uses through the last hour.
    [[nodiscard]] bool made_elsewhere(const AiPlayer& p, const City& c, std::uint8_t ware) const;
    /// The sweep's look at a producer on the capital's house land: pulled down for houses once no
    /// other site is left and the good demonstrably comes from the other cities.
    bool reclaim_industry(AiPlayer& p, const City& c, CityPlan& r, const Tile& t, std::int32_t x, std::int32_t y);
    /// The same; the town style is drawn into `draw` when it has none yet, and with no `draw` taken
    /// from p.town_seed as it is (land_use(), which asks only once it is drawn). A city's zone is
    /// kept for it whoever asks: its seed is the player's and does not change once drawn.
    const TownZone& plan_zone(const AiPlayer& p, AiPlayer* draw);
    /// The town style of the current city, drawing the computer's AiPlayer::town_seed first if it
    /// has none yet.
    TownStyle town_style_of(AiPlayer& p);
    /// What the whole-island scans of a city found, kept while the island's tiles stay the same
    /// (TB-11): the building origins of the last survey (the next one visits only them, in the
    /// same order) and the road segments of the last layout.
    struct CityScans {
        std::uint16_t island = 0;
        std::uint8_t city = 0;
        std::uint64_t survey_revision = 0;  ///< 0: none yet; revisions start at 1
        std::vector<std::pair<std::uint16_t, std::uint16_t>> survey_tiles;
        std::uint64_t layout_revision = 0;
        std::vector<Segment> segments;
        std::uint64_t zone_revision = 0;
        TownZone zone;
        std::uint64_t land_revision = 0;
        bool land_seeded = false;
        LandUse land;
        std::uint64_t areas_revision = 0;
        std::uint64_t roads_revision = 0;
        std::vector<std::uint8_t> roads;     ///< town_roads()
        std::uint64_t joined_revision = 0;   ///< join_town() found nothing to join then
        std::array<Responses, 2> responses;  ///< responses(): the fire stations', the doctors'
        std::size_t areas_plots = 0;         ///< how many plots the city had then
        std::vector<ServiceArea> areas;
        /// for_city_tiles(): per block its revision when looked through and whether it holds a tile
        /// of the city.
        std::vector<std::uint64_t> block_revisions;
        std::vector<std::uint8_t> block_holds;
    };
    CityScans& city_scans(std::uint16_t island, std::uint8_t city);
    /// Calls `visit(x, y)` for every tile of the city on its island, row by row. Only the blocks of
    /// 16 x 16 tiles that hold one are walked; a block is looked through again after it changed.
    template <typename Visit>
    void for_city_tiles(CityScans& scans, Visit&& visit) {
        const IslandMap& map = island_of(scans.island).map;
        const std::uint32_t across = map.blocks_x();
        const std::size_t blocks = std::size_t{across} * map.blocks_y();
        const std::uint32_t side = IslandMap::kBlockSide;
        if (scans.block_revisions.size() != blocks) {
            scans.block_revisions.assign(blocks, 0);
            scans.block_holds.assign(blocks, 0);
        }
        for (std::size_t b = 0; b < blocks; ++b) {
            if (scans.block_revisions[b] == map.block_revision(b)) {
                continue;
            }
            scans.block_revisions[b] = map.block_revision(b);
            const auto x0 = static_cast<std::uint32_t>(b % across) * side;
            const auto y0 = static_cast<std::uint32_t>(b / across) * side;
            bool holds = false;
            for (std::uint32_t y = y0; y < std::min(y0 + side, map.height()) && !holds; ++y) {
                for (std::uint32_t x = x0; x < std::min(x0 + side, map.width()) && !holds; ++x) {
                    holds = map.top(x, y).city == scans.city;
                }
            }
            scans.block_holds[b] = holds ? 1 : 0;
        }
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            const std::size_t first = std::size_t{y / side} * across;
            for (std::uint32_t b = 0; b < across; ++b) {
                if (scans.block_holds[first + b] == 0) {
                    continue;
                }
                for (std::uint32_t x = b * side; x < std::min((b + 1) * side, map.width()); ++x) {
                    if (map.top(x, y).city == scans.city) {
                        visit(static_cast<std::int32_t>(x), static_cast<std::int32_t>(y));
                    }
                }
            }
        }
    }
    /// A deque: the references town_zone() and land_use() hand out stay valid when another city's
    /// scans are added.
    std::deque<CityScans> m_city_scans;
    bool m_in_tick = false;
    /// The computer log only (not saved): what a player's last site search saw, and when its cities
    /// were last reported.
    struct SiteTally {
        std::int32_t sites = 0;   ///< free sites looked at
        std::int32_t road = 0;    ///< of them by a road
        std::int32_t market = 0;  ///< in reach of a market or the Kontor
        std::int32_t both = 0;
        std::int32_t best = std::numeric_limits<std::int32_t>::min();  ///< best score of those with both
    };
    SiteTally& site_tally(const AiPlayer& p);
    void tally_site(const AiPlayer& p, bool road, bool market, std::int32_t score);
    void log_no_site(const AiPlayer& p, std::uint32_t building);
    std::vector<SiteTally> m_site_tally;
    std::vector<std::uint64_t> m_report_ms;
    /// The computer log only: the stage order's entry a player's last look stopped at.
    std::vector<std::int32_t> m_last_need;
    /// A measurement's delay of each computer's first step (delay_first_step), and whom it reached.
    std::uint32_t m_delay_steps = 0;
    /// A measurement's counterfactual (forbid_raw_colonies): no city founded that becomes a colony.
    bool m_no_raw_colonies = false;
    std::vector<bool> m_delayed;
};

/// Ring iterator: ring d (Chebyshev distance d + 1) around the
/// rectangle, top row, then the sides top to bottom, then the bottom row.
template <class F>
void Engine::rings(AiPlayer& p, RingFilter filter, std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1,
                   std::int32_t n, F&& f) {
    if (p.island >= m_world.islands().size()) {
        return;
    }
    const IslandMap& map = m_world.islands()[p.island].map;
    const auto visit = [&](std::int32_t x, std::int32_t y, std::int32_t d) {
        if (!map.contains(x, y)) {
            return;
        }
        const MapCell& c = map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
        // The city comes from the cell alone: tiles of other cities skip the building lookup.
        if (filter == RingFilter::Own && c.city != p.city) {
            return;
        }
        const Tile t = tile_of(c, x, y);
        switch (filter) {
            case RingFilter::Own:
                break;
            case RingFilter::OwnOrSea:
                if (t.city != p.city && t.kind != kind::kSea) {
                    return;
                }
                break;
            case RingFilter::Any:
                break;
        }
        f(t, x, y, d);
    };
    for (std::int32_t d = 0; d < n; ++d) {
        const std::int32_t l = x0 - d - 1;
        const std::int32_t r = x1 + d + 1;
        const std::int32_t t = y0 - d - 1;
        const std::int32_t b = y1 + d + 1;
        for (std::int32_t x = l; x <= r; ++x) {
            visit(x, t, d);
        }
        for (std::int32_t y = t + 1; y < b; ++y) {
            visit(l, y, d);
            visit(r, y, d);
        }
        for (std::int32_t x = l; x <= r; ++x) {
            visit(x, b, d);
        }
    }
}

}  // namespace o1602::sim::ai
