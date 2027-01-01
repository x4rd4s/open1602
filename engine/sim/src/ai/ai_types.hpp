// SPDX-License-Identifier: GPL-3.0-or-later
//
// The types the machinery of the computer players works with (ai_engine.hpp).
#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "ai_overview.hpp"
#include "ai_sheet.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/sim/computer_orders.hpp"
#include "o1602/sim/game_data.hpp"
#include "o1602/sim/pathfinding.hpp"
#include "o1602/sim/ship.hpp"

namespace o1602::sim::ai {

// The ware, Kind and production numbers and the building Ids the AI refers to are in
// o1602/sim/game_data.hpp.

/// A ship that has a target or is running or turning: the AI leaves it alone.
[[nodiscard]] inline bool ship_moving(const Ship& s) noexcept {
    return !s.target.empty() || s.motion.phase == ShipMotion::Phase::Run || s.motion.phase == ShipMotion::Phase::Turn;
}

/// What a computer's stance towards one rival is made from, at one look.
struct StanceInput {
    bool allied = false;
    bool trade_partner = false;  ///< a trader with a signed trade treaty
    std::int32_t mood = 0;
    bool near = false;
    std::uint32_t own = 0;     ///< its own strength
    std::uint32_t theirs = 0;  ///< the rival's threat
    std::uint32_t press = 0;   ///< percent of the rival's threat its own strength must reach
    std::uint8_t previous = 0;
    bool team_enemy = false;  ///< of another fixed team (team_enemies): fought whatever the mood
    bool latch = false;       ///< Open1602: improved computers keep pressing a rival they do not like
};

struct StanceStep {
    std::uint8_t stance = 0;
    const char* why = "";  ///< the branch that set it
    bool held = false;     ///< kept in pressure by the latch only
};

/// The holds, free or with soldiers aboard, of a ship that takes a landing party (best_armed_ship).
inline constexpr std::uint32_t kLandingHolds = 3;
inline constexpr std::size_t kAttackTries = 3;
/// Open1602 (issue 1210): the most soldiers an improved computer lands at a time and has ashore on
/// the island of a city it attacks, by difficulty.
inline constexpr std::array<std::uint32_t, 4> kLandingMost{8, 16, 24, 40};
/// Open1602 (issue 1210): ships beyond its peacetime fleet an improved computer orders for a war, by
/// difficulty.
inline constexpr std::array<std::int32_t, 4> kWarShips{0, 1, 2, 4};
inline constexpr std::size_t kWarShipHolds = 4;  ///< the holds of the smallest ship a yard builds
inline constexpr std::size_t kLeastParty = 4;    ///< soldiers at home an attack starts with (attack_ok)
inline constexpr std::uint32_t kExpedition = 4;  ///< standing party at the boarding port
inline constexpr std::uint32_t kRaidParty = 2;   ///< enough against an exposed outpost
/// Open1602 (raid_towers): two towers at the soldiers at most, what the four cannons of the first
/// trade ship pay for.
inline constexpr std::int32_t kRaidTowers = 2;

/// What war_supplied's gold term and war_carried read.
struct WarGold {
    bool improved = false;  ///< not Rules::bugs.classic_ai
    std::int64_t money = 0;
    std::int64_t reserve = 0;  ///< kWarReserve x kWarSupplyReserve
    bool pays_upkeep = true;
    std::int32_t civil_income = 0;
    std::int32_t military_cost = 0;
    std::int32_t arming_budget = 0;
    std::int64_t floor = 0;  ///< below the reserve: the broke line and the first landing's ship
    std::int32_t net_income = 0;
    std::int64_t window = 0;         ///< Open1602: minutes of earned income counted towards the floor (the aggressor)
    std::int32_t earned_income = 0;  ///< net_income with the trade (earned_income), for the window
};

/// Whether its income carries the army at war (ai_strategy.cpp).
[[nodiscard]] bool war_carried(const WarGold& g);
/// Whether war_supplied's gold term passes: the reserve in hand, or (Open1602) an income that carries
/// the war; the original's computers pass it always, as war_supplied does.
[[nodiscard]] bool war_gold(const WarGold& g);
/// Open1602: whether the aggressor's war that could not settle what it razes gets another look:
/// fewer than kAggressorSettleFails looks without progress, its army carried, solvent now and its
/// `cash` lasting `minutes` at `net` (ai_strategy.cpp).
[[nodiscard]] bool settle_grace(bool aggressor, std::uint8_t fails, bool carried, bool broke, std::int64_t cash,
                                std::int64_t net, std::int64_t minutes) noexcept;

/// The stance towards a rival (ai_strategy.cpp).
[[nodiscard]] StanceStep stance_step(const StanceInput& in);

/// Surprise eligibility and difficulty roll, drawn from a copy of the generator.
[[nodiscard]] bool aggressor_roll(Random rng, std::uint64_t now_ms, PlayerId player, std::uint8_t level) noexcept;

struct Cheats;      // ai_tables.hpp
struct NeedDef;     // ai_tables.hpp
struct PublicTask;  // ai_tables.hpp

/// What the survey of a city (task 8) found to clear away: exhausted mines, and sheep farms and
/// small weavers for when cotton grows on the island.
struct SurveyFinds {
    /// Whether any computer slot is a package's public building of its own kind.
    bool own_public = false;
    std::vector<std::pair<std::int32_t, std::int32_t>> starved_mines;
    /// Open1602 (F15): the other mines of an improved computer, with their slot and whether a
    /// cart of the city reaches them.
    struct Mine {
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::uint8_t slot = 0;
        bool fetched = false;
    };
    std::vector<Mine> mines;
    std::vector<std::pair<std::int32_t, std::int32_t>> sheep;
    std::vector<std::pair<std::int32_t, std::int32_t>> webstuben;
};

/// One entry of the build order of a city's stage (run_stage): something the city may need, tried
/// in the order of the stage's list (computer_orders.hpp).
using StageNeed = ComputerNeed;

/// Game ms between two steps of a computer player (the original's 50 ms main timer).
inline constexpr std::int32_t kStepMs = 50;
/// Game ms between two steps of the pirates.
inline constexpr std::int32_t kPirateStepMs = 10'000;
/// Rings searched for a woodcutter whose reach covers a tile (no building reaches farther).
inline constexpr std::int32_t kWoodcutterReach = 16;
/// Pushes a city visit allows: with fewer than three cities, and with more.
inline constexpr std::int32_t kBudgetFew = 16;
inline constexpr std::int32_t kBudgetMany = 8;
inline constexpr std::int32_t visit_budget(const AiPlayer& p) noexcept {
    return p.cities < 3 ? kBudgetFew : kBudgetMany;
}
inline constexpr std::size_t kMaxStack = 256;
inline constexpr auto kTon = static_cast<std::int32_t>(kStockUnitsPerTon);

/// A tile as the AI reads it: the record of the top layer, growing crops taken as their ripe
/// record (the original's normalisation of ROHSTWACHS tiles).
/// The reach of a woodcutter (or another farm): its footprint and its radius.
struct WoodReach {
    std::int32_t x0 = 0;
    std::int32_t y0 = 0;
    std::int32_t x1 = 0;
    std::int32_t y1 = 0;
    std::uint8_t radius = 0;
};

/// A pasture's reach and the grass fields it has beyond those the sweep wants (may be negative).
struct PastureSpare {
    WoodReach reach;
    std::int32_t spare = 0;
};

/// Whether x, y lies in one of the reaches.
[[nodiscard]] bool in_wood_reach(const std::vector<WoodReach>& reaches, std::int32_t x, std::int32_t y);

struct Tile {
    const assets::BuildingType* type = nullptr;
    std::int32_t kind = -1;
    std::int32_t prod = -1;
    std::uint8_t ware = 0;
    std::uint8_t raw = 0;
    std::uint8_t city = MapCell::kNoCity;
    PlayerId owner = kNoPlayer;
    bool origin = false;  ///< the reference tile of its building
    std::int32_t ox = 0;  ///< origin of the building
    std::int32_t oy = 0;
    std::uint8_t growth = 0;  ///< Randwachs * 32 / 128
    [[nodiscard]] bool valid() const noexcept { return type != nullptr; }
};

/// Accumulator of a ring iterator callback (9 dwords in the original).
struct Acc {
    std::int32_t flags = 0;  ///< [0]
    bool market = false;     ///< [1]: a Kontor or market is near
    bool road = false;       ///< [2]
    std::int32_t value = 0;  ///< [3]: a minimum distance and the like
    std::int32_t count = 0;  ///< [4]
    std::int32_t score = 0;  ///< [5]
    std::int32_t extra = 0;  ///< [6]
};

/// Open1602: how a computer plans a town, different for each player, island and city
/// (town_style()).
struct TownStyle {
    std::int32_t room = 7;          ///< tiles of the town zone a house wants, roads and the like included
    std::int32_t shift = 0;         ///< tiles the zone's middle lies inland of the first market
    std::int32_t block = 7;         ///< length of the roads that open new blocks
    std::int32_t field_margin = 0;  ///< tiles fields keep beyond the zone
};
/// Open1602 (P3.2): a public building planned at (x, y), w by h, whose service bit (service_of)
/// the projection gives the city's houses in its reach (houses.hpp reaches) from the first minute.
struct ServiceGrant {
    assets::ServiceBits bit = 0;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint32_t w = 1;
    std::uint32_t h = 1;
    std::uint8_t radius = 0;
};
/// Open1602 (P2.4): a computer city a minute ahead, as Engine::project_city runs it.
struct ProjectedMinute {
    std::vector<std::uint32_t> stock;        ///< per ware of the city (City::goods), 1/32 t
    std::vector<std::uint8_t> ratio;         ///< per ware, its supply level (City::Supply::ratio)
    std::vector<std::uint32_t> inhabitants;  ///< per class
    std::vector<std::uint8_t> satisfaction;  ///< per class
    std::int32_t taxes = 0;                  ///< gold a minute (tax_income)
    std::int64_t trade = 0;                  ///< gold of the Kontor's sales less its purchases (P2.5)
    std::int64_t sold = 0;                   ///< gold of the Kontor's sales alone (P2.6)
};

/// Open1602 (P2.4): what a computer city does over the next minutes with what it gets now: its
/// goods' inflow of the ledger, its consumption, supply levels and satisfaction, and its houses'
/// growth, ascents and descents, with the game's own steps on a copy of its state.
struct CityProjection {
    std::vector<ProjectedMinute> minutes;  ///< minute 1, 2, ... after now
    std::int32_t running_cost = 0;         ///< gold a minute, as now
};

/// Open1602 (P2.4): adds a city's projected taxes less its running costs, with its trade (P2.5), summed up to each
/// minute, to gold[m] (gold[0] stays; minutes past the projection add its last sum).
void add_city_gold(std::vector<std::int64_t>& gold, const CityProjection& f);

/// Open1602 (P2.7): goods an action brings a city, `per_minute` (1/32 t) in minutes `from` to `until`
/// (counted from 1, both included).
struct Inflow {
    std::uint8_t ware = 0;
    std::int64_t per_minute = 0;
    std::uint32_t from = 1;
    std::uint32_t until = 0;
};

/// Open1602 (P2.7): what an action is worth to a city: the city's gold with it less without it, summed
/// up to each minute, less the action's cost and its running costs (gold[0] = -cost); the first
/// minute that sum is above zero (0: none within the projection, also for an action that costs and
/// brings nothing); and the inhabitants per
/// class with it less without it at the last minute.
struct ActionValue {
    std::vector<std::int64_t> gold;
    std::uint32_t payback = 0;
    std::vector<std::int64_t> people;
};
[[nodiscard]] ActionValue action_value(const CityProjection& with, const CityProjection& without, const Commitment& c);
/// Open1602 (P2.7): `a` with another city's share `b` of the same action added minute by minute (a
/// run between own cities: what the source loses), its payback found again; the people stay `a`'s.
[[nodiscard]] ActionValue add_value(ActionValue a, const ActionValue& b);
/// Open1602 (P2.8): a colony as the action list it is: for `good` (the good it brings, at the rate
/// the home lacks), the crop's raw material shipped home where a workshop of the table turns it into
/// the good, with that workshop planned (its gold and running costs added to `c`) when the home city
/// made none of the good (`made` over the horizon); with no such workshop, the good itself.
struct ColonyBundle {
    Inflow inflow;
    const Sheet::Producer* workshop = nullptr;  ///< planned at home, or none
};
[[nodiscard]] ColonyBundle colony_bundle(const Sheet& sheet, const Inflow& good, std::uint64_t made, Commitment& c);

/// Open1602 (P2.8): what a planned colony costs a minute from its own buildings: from the founding its
/// Kontor and the fields for the bundle's inflow, less the taxes of the fields' workers at `rate`; the
/// planned workshop at home from when its raw material comes in.
struct ColonyUpkeep {
    std::int64_t colony = 0;
    /// When not empty, the colony's own upkeep at each minute (index m - 1) in place of `colony`.
    std::vector<std::int64_t> by_minute;
    std::int64_t workshop = 0;
    std::uint32_t workshop_from = 0;
    std::uint32_t fields = 0;
    std::uint64_t workers = 0;
};
[[nodiscard]] ColonyUpkeep colony_upkeep(const Sheet& sheet, const ColonyBundle& b, std::int64_t kontor,
                                         std::uint32_t rate);
/// Open1602 (P2.8): a minute of producer `b` at its table rate on `stock`: from its raw material in
/// stock, or from its own fields where no staffed producer makes the raw material.
void produce_minute(const Sheet& sheet, const assets::BuildingType& b, std::vector<std::uint32_t>& stock);
/// Open1602 (P2.9): the colony patience rule. A raw-material colony that brings `gold` by the budget's
/// horizon for `cost` is worth founding when that is above zero and, per gold, above a home build
/// that brings `home_gold` for `home_cost` (none: home_cost 0); idle gold earns nothing.
enum class Patience : std::uint8_t { Pays, NotPositive, HomeRate };
[[nodiscard]] Patience patience(std::int64_t gold, std::int64_t cost, std::int64_t home_gold,
                                std::int64_t home_cost) noexcept;
[[nodiscard]] const char* patience_name(Patience v) noexcept;
/// `v`, weighed with `booked` gold a minute of running costs, weighed with `u`'s instead.
[[nodiscard]] ActionValue with_upkeep(ActionValue v, std::int64_t booked, const ColonyUpkeep& u);

/// Open1602 (P2.8): an action's value past the validated horizon (the projection's last minute):
/// its gold goes on at its mean slope over the last `period` minutes until it pays back, at most
/// `left` minutes from now (none: the game has no end). Too early when the action's goods begin (minute `from`) less
/// than one period before the horizon, so that the slope would still hold their run-up.
struct Extension {
    bool too_early = false;
    std::int64_t slope = 0;     ///< gold a minute past the horizon
    std::uint32_t payback = 0;  ///< the first minute the extended sum is above zero (0: none)
};
[[nodiscard]] Extension extend_value(const ActionValue& v, std::uint32_t from, std::uint32_t period,
                                     std::optional<std::uint32_t> left) noexcept;

/// Open1602: the town zone of a city (Engine::town_zone()).
struct TownZone {
    bool valid = false;
    std::int32_t cx = 0;  ///< centre of the district currently growing
    std::int32_t cy = 0;
    std::int32_t radius = 0;  ///< houses within it, fields outside
    bool district = false;
    std::uint32_t house_sites = 0;
    std::uint32_t without_chapel = 0;
    std::uint32_t without_fire = 0;
    std::vector<ServiceGrant> services{};  ///< service centres for prospective house sites
    std::vector<Catchment> fields{};       ///< productive ground to keep clear
};
/// Open1602: ground the Industrialist's capital keeps for public buildings (Engine::service_areas()).
struct ServiceArea {
    std::int32_t x0 = 0;
    std::int32_t y0 = 0;
    std::int32_t x1 = 0;
    std::int32_t y1 = 0;
    assets::ServiceBits services = 0;  ///< the service that belongs there, 0 for the ground none may take
    [[nodiscard]] bool overlaps(std::int32_t ax0, std::int32_t ay0, std::int32_t ax1, std::int32_t ay1) const noexcept {
        return ax0 <= x1 && ax1 >= x0 && ay0 <= y1 && ay1 >= y0;
    }
};
/// Open1602: the tools an improved computer's city keeps free: `base` for every district of
/// kDistrictHouses houses it has begun. What its building sites hold comes on top (buy_settings
/// counts the unreserved stock), never the ledger's construction totals, which older saves booked twice.
[[nodiscard]] std::uint32_t tool_floor(std::uint32_t base, std::uint32_t houses) noexcept;
/// Open1602: the link of the tool chain the Industrialist's growth capital adds while its tools
/// fall short of the coming ascents, from its free `iron` and `ore`: a toolsmith while iron waits,
/// a smelter while ore waits, else the ore mine.
[[nodiscard]] std::uint8_t tool_link(std::uint32_t iron, std::uint32_t ore) noexcept;
/// Open1602: the part of what a city's producers cost (`built`) that `batch` more houses need at
/// its present mix of `houses` houses.
[[nodiscard]] std::uint64_t producer_share(std::uint64_t built, std::uint32_t batch, std::uint32_t houses) noexcept;
/// Whether tile (x, y) lies in circle `a`, as the circle's workers find their goals.
[[nodiscard]] bool in_circle(const Catchment& a, std::int32_t x, std::int32_t y);
/// Open1602 (PB.3): what the tiles of a computer's city are used for, derived from the state of
/// the game alone (its town zone, its producers' work circles, what stands on each tile). Nothing
/// of it is saved; it is taken again whenever the island's tiles change.
struct LandUse {
    /// The uses a tile can have, each a bit of its byte in `bits`.
    enum class Use : std::uint8_t {
        Zone,   ///< inside the town zone
        Work,   ///< inside a work circle of one of the city's producers
        House,  ///< a house of the city
        Road,   ///< a road or bridge of the city
        Built,  ///< another building of the city
        Free,   ///< growable land: no record, ground, forest or a crop
    };
    [[nodiscard]] static constexpr std::uint8_t bit(Use use) noexcept {
        return static_cast<std::uint8_t>(1U << static_cast<unsigned>(use));
    }
    std::int32_t x0 = 0;  ///< the window: the city's tiles and its town zone, on the island
    std::int32_t y0 = 0;
    std::int32_t w = 0;
    std::int32_t h = 0;
    std::vector<std::uint8_t> bits;      ///< w * h, row by row
    std::vector<Catchment> circles;      ///< the work circles
    std::vector<std::uint32_t> workers;  ///< the building id of each circle's producer
    TownZone zone;

    /// The uses of tile (x, y) as bits, none outside the window.
    [[nodiscard]] std::uint8_t at(std::int32_t x, std::int32_t y) const noexcept {
        return x < x0 || y < y0 || x >= x0 + w || y >= y0 + h
                   ? 0
                   : bits[static_cast<std::size_t>(y - y0) * static_cast<std::size_t>(w) +
                          static_cast<std::size_t>(x - x0)];
    }
    [[nodiscard]] bool is(std::int32_t x, std::int32_t y, Use use) const noexcept { return (at(x, y) & bit(use)) != 0; }
};
/// Whether tile (x, y) lies in town zone `z`: as near its middle as the zone's radius, the rings
/// town_zone() counts its room in.
[[nodiscard]] bool in_zone(const TownZone& z, std::int32_t x, std::int32_t y) noexcept;
/// The free tiles of the site (x0, y0)-(x1, y1) inside one of the work circles.
[[nodiscard]] std::int32_t work_land_under(const LandUse& u, std::int32_t x0, std::int32_t y0, std::int32_t x1,
                                           std::int32_t y1);
/// How the town zone's free land and the work circles overlap: the zone's free tiles, those of them
/// in some work circle, and per producer type (building id) those in its circles, in the order of
/// the circles.
struct ZoneOverlap {
    std::int32_t zone_free = 0;
    std::int32_t zone_work = 0;
    std::vector<std::pair<std::uint32_t, std::int32_t>> by_type;
};
[[nodiscard]] ZoneOverlap zone_overlap(const LandUse& u);
/// How far the middle of a site lies outside the town zone (negative: inside, by so much).
[[nodiscard]] std::int32_t zone_excess(const TownZone& z, std::int32_t x0, std::int32_t y0, std::int32_t x1,
                                       std::int32_t y1);
[[nodiscard]] TownStyle town_style(std::uint32_t seed, std::uint16_t island, std::uint8_t city);

/// Which tiles a ring iterator visits.
enum class RingFilter : std::uint8_t {
    Own,       ///< tiles of the current city
    OwnOrSea,  ///< and open sea
    Any,       ///< everything
};

/// How a city reaches a deposit of its island (Open1602, Engine::deposit_access): a mine needs a
/// slope at the deposit's mountain in the city's land.
enum class DepositAccess : std::uint8_t {
    Own,     ///< a slope at the mountain is the city's
    Free,    ///< none is, but one lies on free land: a market can bring it in
    Closed,  ///< every slope there belongs to another city
};

/// A Need of the stage handlers: what to build and when.
enum class NeedType : std::uint8_t { A, B, C, D };

/// Summed-area table of a predicate over an island, for counts in rectangles.
class AreaCount {
public:
    template <class F>
    AreaCount(std::int32_t w, std::int32_t h, F&& f)
        : m_w(w), m_h(h), m_sum(std::size_t(w + 1) * std::size_t(h + 1), 0) {
        for (std::int32_t y = 0; y < h; ++y) {
            std::int32_t row = 0;
            for (std::int32_t x = 0; x < w; ++x) {
                row += f(x, y) ? 1 : 0;
                at(x + 1, y + 1) = at(x + 1, y) + row;
            }
        }
    }
    [[nodiscard]] std::int32_t count(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1) const {
        x0 = std::clamp(x0, 0, m_w);
        y0 = std::clamp(y0, 0, m_h);
        x1 = std::clamp(x1 + 1, 0, m_w);
        y1 = std::clamp(y1 + 1, 0, m_h);
        if (x1 <= x0 || y1 <= y0) {
            return 0;
        }
        return get(x1, y1) - get(x0, y1) - get(x1, y0) + get(x0, y0);
    }

private:
    std::int32_t& at(std::int32_t x, std::int32_t y) {
        return m_sum[std::size_t(y) * std::size_t(m_w + 1) + std::size_t(x)];
    }
    [[nodiscard]] std::int32_t get(std::int32_t x, std::int32_t y) const {
        return m_sum[std::size_t(y) * std::size_t(m_w + 1) + std::size_t(x)];
    }
    std::int32_t m_w;
    std::int32_t m_h;
    std::vector<std::int32_t> m_sum;
};

/// A ship's strength for a job against a city or another ship: health and cannons.
[[nodiscard]] inline std::uint32_t ship_strength(std::uint32_t health128, std::uint32_t cannons) {
    return health128 / 16 + 2U * cannons;
}

}  // namespace o1602::sim::ai
