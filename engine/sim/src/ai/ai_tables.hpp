// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the computer players know of the game's buildings, in one place (MD-4): which slot of a city
// record counts a producer, the Needs that build them, the public buildings and their thresholds,
// the crop of the first colony and the original's cheat amounts. The stage orders that ask the
// Needs are tables in ai_planner.cpp. Builders of a Need pick the record by ware and raw material
// from the building table (`Engine::producer`), so a mod's replacement of a producer is built and
// counted without a change here.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "ai_engine.hpp"

#include "o1602/sim/balance.hpp"
#include "o1602/sim/computer_orders.hpp"
#include "o1602/sim/computer_slots.hpp"
#include "o1602/sim/houses.hpp"

namespace o1602::sim::ai {

/// The slot a producer of ware `w` from `raw` (record `building_id`) counts for in the survey: the
/// first slot of `slots` (a game's, computer_slots.hpp) that counts it, those that name a raw
/// material or a record before those that name only the ware.
inline std::optional<std::uint8_t> producer_slot(std::span<const ComputerSlot> slots, std::uint8_t w, std::uint8_t raw,
                                                 std::uint32_t building_id) noexcept {
    for (const bool specific : {true, false}) {
        for (const ComputerSlot& c : slots) {
            if (c.count_ware != 0 && c.count_ware == w && (c.count_raw != 0 || c.count_building != 0) == specific &&
                (c.count_raw == 0 || c.count_raw == raw) &&
                (c.count_building == 0 || c.count_building == building_id)) {
                return c.number;
            }
        }
    }
    return std::nullopt;
}

/// A Need of the production table (table of the Needs).
struct NeedDef {
    std::uint8_t slot;
    std::uint8_t task;
    std::uint8_t ware;    ///< producer of this ware ...
    std::uint8_t raw;     ///< ... from this raw material
    std::uint32_t fixed;  ///< or this building
    std::uint8_t field;   ///< crop of the fields (farm money rule), 0 = none
    NeedType type;
    std::uint8_t attempts;  ///< tried while attempts < this
    std::uint8_t fertile;   ///< the island must grow this crop (0 = no test)
    bool from_start;        ///< mines: the search starts at the first point of segment 0
    /// The producer of its raw material the city must have first, kNoProducer for none.
    std::uint8_t after = kNoProducer;
};

/// The Need of slot `slot` of `slots` (computer_slots.hpp: a producer or a tower); nothing for a
/// slot without one.
inline std::optional<NeedDef> need_def(std::span<const ComputerSlot> slots, std::uint8_t slot) {
    const ComputerSlot* c = computer_slot(slots, slot);
    if (c == nullptr || (c->kind != ComputerSlot::Kind::Producer && c->kind != ComputerSlot::Kind::Tower)) {
        return std::nullopt;
    }
    return NeedDef{
        c->number,   c->task,    c->ware,       c->raw,  c->building, c->field, static_cast<NeedType>(c->wait),
        c->attempts, c->fertile, c->from_start, c->after};
}

static_assert(static_cast<std::uint8_t>(NeedType::D) == static_cast<std::uint8_t>(ProducerWait::Placed) &&
              static_cast<std::uint8_t>(NeedType::C) == static_cast<std::uint8_t>(ProducerWait::Unlock) &&
              static_cast<std::uint8_t>(NeedType::B) == static_cast<std::uint8_t>(ProducerWait::Money));

/// The Need of `slot` with the changes of the packages (Balance::computer_producers): their
/// building, attempts, crop, producer first and wait over the original's. Nothing for no Need.
inline std::optional<NeedDef> need_def(std::span<const ComputerSlot> slots, std::uint8_t slot,
                                       const std::vector<ComputerProducer>& changes) {
    const std::optional<NeedDef> d = need_def(slots, slot);
    if (!d) {
        return std::nullopt;
    }
    NeedDef out = *d;
    if (const ComputerProducer* c = producer_change(changes, slot)) {
        if (c->building) {
            out.fixed = *c->building;
        }
        out.attempts = c->attempts.value_or(out.attempts);
        out.fertile = c->fertile.value_or(out.fertile);
        out.after = c->after.value_or(out.after);
        if (c->wait) {
            out.type = static_cast<NeedType>(*c->wait);  // A to D in the same order
        }
    }
    return out;
}

/// The slot the packages count building `id` for: a producer's changed building or one it counts
/// besides its own (ComputerProducer::counts).
inline std::optional<std::uint8_t> counted_slot(std::uint32_t id, const std::vector<ComputerProducer>& changes) {
    for (const ComputerProducer& c : changes) {
        if (c.building == id || std::find(c.counts.begin(), c.counts.end(), id) != c.counts.end()) {
            return c.slot;
        }
    }
    return std::nullopt;
}

/// A public building task: its building, slot, flag, the service its houses lack and how many
/// such houses a site must reach.
struct PublicTask {
    std::uint8_t task;
    std::uint32_t id;
    std::uint8_t slot;
    std::uint64_t flag;
    assets::ServiceBits service;
    std::int32_t min_houses;
    bool roads_on_fail;
};

/// The public building task `task` of `slots` (computer_slots.hpp), nothing for another task or
/// a removed slot.
inline std::optional<PublicTask> public_task(std::span<const ComputerSlot> slots, std::uint8_t task) {
    for (const ComputerSlot& c : slots) {
        if (c.kind == ComputerSlot::Kind::Public && c.task == task) {
            return PublicTask{c.task, c.building, c.number, c.flag, c.service, c.min_houses, c.roads_on_fail};
        }
    }
    return std::nullopt;
}

/// Open1602: once its stage's orders are done, a city past the settlers with more than kGrowFrom
/// tiles of free land builds its stage's houses, producers, public buildings, luxury fields and
/// towers again, as many times more as it has kGrowLand tiles, up to kGrowMax times. The original's
/// orders were made for its islands (none of its cities has 2000 free tiles) and stop at about 44
/// houses however large the island is.
inline constexpr std::uint32_t kGrowFrom = 2000;
inline constexpr std::uint32_t kGrowLand = 1000;
inline constexpr std::uint32_t kGrowMax = 8;
/// A city at the aristocrats' last stage grows from kGrowLand tiles of free land (the original's
/// large islands) while the computer earns at least this much gold a minute more than it pays.
inline constexpr std::int32_t kGrowIncome = 50;

/// Cities of a computer (Rules::computer_cities): the original's at most four. Scaled, the world's
/// islands of more than the smallest size shared among the players who play, at least four and at
/// most kCityLimitMost by the difficulty (easy .. hard).
inline constexpr std::uint32_t kOriginalCityLimit = 4;
inline constexpr std::array<std::uint32_t, 4> kCityLimitMost{6, 8, 10, 12};
/// Scaled, a computer founds a city for room to grow (wants_room) once one of its cities reached
/// the citizens, with kRoomMoney gold and kRoomIncome gold a minute per city above what it pays,
/// kRoomPauseMs after its last settlement event; an improved computer once its budget carries the
/// colony (gold_budget) instead of the gold and income.
inline constexpr std::int32_t kRoomMoney = 20'000;
inline constexpr std::int32_t kRoomIncome = 100;
inline constexpr std::uint64_t kRoomPauseMs = 600'000;

/// Open1602, the aggressor (character::kAggressor): it settles on to kAggressorCityLimitMost cities
/// whatever the difficulty (still the world's islands shared among the players, at least four),
/// kAggressorRoomPauseMs after its last settlement event instead of kRoomPauseMs and with
/// kAggressorColonySpacingMs between two foundings instead of twenty minutes.
inline constexpr std::uint32_t kAggressorCityLimitMost = 25;
inline constexpr std::uint64_t kAggressorRoomPauseMs = 240'000;
inline constexpr std::uint64_t kAggressorColonySpacingMs = 10 * 60'000;
/// Its budget (spend_budget) keeps a cushion of Balance::ai_budget_cushion_minutes divided by this
/// for a colony, and it founds one with Balance::ai_land_colony_money in hand whatever its goal
/// (colony_money).
inline constexpr std::uint32_t kAggressorCushionDivisor = 2;
/// Surprise expeditions rest longer on easier levels. Tribute and gifts count, trade alone does not.
inline constexpr std::array<std::uint64_t, 4> kAggressorRestMinutes{30, 20, 15, 10};
inline constexpr std::uint32_t kAggressorWarOdds = 4;
inline constexpr std::int32_t kAggressorWarMood = 30;
inline constexpr std::int32_t kAggressorPeaceMood = 40;
/// Its wars need no home food production of its own: a home stock that covers the shortfall for
/// kAggressorFoodRunwayMinutes passes (home_food_lasts), and at each look of a war (every ten
/// minutes) the stock must still cover the next look's. At a look that finds the colony
/// unaffordable (war_settles) it goes on while its army is carried and its cash lasts to the next
/// look, until kAggressorSettleFails looks in a row without progress.
inline constexpr std::uint64_t kAggressorFoodRunwayMinutes = 20;
inline constexpr std::uint8_t kAggressorSettleFails = 2;
/// Its surprise war's gold (war_gold) counts cash and the net income of this many minutes, two of
/// its war looks, towards the floor of its first landing.
inline constexpr std::uint64_t kAggressorLandingMinutes = 20;

/// The free land a colony's island must have (tiles): the search starts at kColonyNeed and lowers
/// it down to kColonyFloor.
inline constexpr std::int32_t kColonyNeed = 1800;
inline constexpr std::int32_t kColonyFloor = 300;
/// The fail level at which a slot's site search gave up (slot_fail: "no site after repeated tries").
inline constexpr std::uint16_t kNoSiteLevel = 2;

/// Once the city has a substantial core, another market can anchor a neighbourhood.
inline constexpr std::uint32_t kDistrictHouses = 48;

/// Open1602: a city's economy follows what its inhabitants need. Food: with less than kFoodStock
/// tons in stock, a city whose producers make less than its inhabitants eat and kFoodMargin
/// sixteenths more (for the next inhabitants) builds food producers first and no new houses.
inline constexpr std::uint32_t kFoodStock = 20;
inline constexpr std::uint32_t kFoodMargin = 2;
/// A city short of food with no way to more food (no site for a fisher, its farms not yet open to
/// it) builds houses all the same while its stock feeds its inhabitants for kFoodMinutes minutes.
inline constexpr std::uint32_t kFoodMinutes = 15;
/// Open1602: an improved rival's home grows beyond its order with three quarters of its food its
/// own while the stock feeds its inhabitants for kFoodAheadMinutes minutes (supplies_growth).
inline constexpr std::uint32_t kFoodAheadMinutes = 30;
/// Keep an emergency reserve and cover thirty minutes of the projected deficit.
/// Thirty minutes of gross consumption can exceed the entire warehouse.
inline constexpr bool feeds_batch(std::uint64_t made, std::uint64_t used, std::uint64_t stock) noexcept {
    return made >= used ||
           (made * 4 >= used * 3 && stock >= kFoodStock * kStockUnitsPerTon + (used - made) * kFoodAheadMinutes);
}
/// Open1602: how far about a road's end an improved computer counts the open land its new roads
/// lead to (Engine::task_roads).
inline constexpr std::int32_t kOpenLandRange = 6;
/// Open1602: unclaimed land an improved computer claims for its farms (Engine::field_land): at
/// least kFieldLandTiles tiles fields can take within kOpenLandRange of a place, looked at every
/// kFieldLandStep tiles.
inline constexpr std::int32_t kFieldLandTiles = 60;
inline constexpr std::int32_t kFieldLandStep = 3;
/// The longest road an improved computer lays over its open ground to a market that claims land for
/// its farms (Engine::claim_by_path).
inline constexpr std::int32_t kClaimPath = 40;
/// The farthest place on foot field_land() takes: its score, four for each open tile less eight for
/// each tile of the way, is spent there even with every tile about the place open.
inline constexpr std::int32_t kFootLimit = (2 * kOpenLandRange + 1) * (2 * kOpenLandRange + 1) / 2;
/// The slots of the farms and plantations, whose fields want open land.
inline constexpr std::array<std::uint8_t, 9> kFieldSlots{kSlotGrain,  kSlotCotton,  kSlotWine,  kSlotSpices, kSlotCocoa,
                                                         kSlotCattle, kSlotTobacco, kSlotSheep, kSlotSugar};
/// Open1602: gold from which a public building counts as costly (a church, a bath, a college): an
/// improved computer builds it only while its people have their goods (Engine::goods_lacking).
inline constexpr std::int64_t kCostlyPublic = 1000;
/// Open1602: the contentment (128 = content) every class of the home city must have for it to grow
/// beyond its order, and below which a class that lacks a good holds costly public buildings back.
inline constexpr std::uint8_t kContentForGrowth = 100;
/// Open1602: a city whose houses wait for wood builds woodcutters up to one for every four houses,
/// at most kMostWoodcutters that way.
inline constexpr std::uint32_t kMostWoodcutters = 4;
/// Open1602 (Industrialist, docs/industrialist.md): the foresters of its timber outpost, the
/// longest way there one way, and the minutes the search for its island may take and the home city
/// then waits for the first wood.
inline constexpr std::uint32_t kTimberForesters = 5;
inline constexpr std::uint32_t kTimberSailSeconds = 90;
inline constexpr std::uint64_t kTimberMinutes = 10;
/// Open1602 (Industrialist): how long its first ship looks for a better capital than it knows. The
/// player's capital on seed 20 stood between minutes 6 and 11 (docs/industrialist.md).
inline constexpr std::uint64_t kFirstScoutMinutes = 10;
/// A producer is not built while its good fills kFullStock sixteenths of the city's room, and an
/// order's producers grow with the land only while the city has less than kGrowStock tons of it.
inline constexpr std::uint32_t kFullStock = 12;
inline constexpr std::uint32_t kGrowStock = 20;
/// The Industrialist holds other buildings for its first tool chain only while the missing gold and
/// materials come within this time (within_reach), and at most kToolGrowthMinutes of a stage while
/// the mine is locked or its running costs are not earned yet (tools_first).
inline constexpr std::uint64_t kToolWaitMinutes = 20;
inline constexpr std::uint64_t kToolGrowthMinutes = 40;
/// Open1602: a colony moves its Kontor up to the level of the computer's best Kontor once a good
/// fills kFullStock sixteenths of its room, or once the computer has kColonyKontorMoney gold, and
/// keeps kColonyKontorReserve gold after paying for it. The original moves up only the Kontor of
/// its main city: its colonies keep the small storage and the short trade list of the first one.
inline constexpr std::int32_t kColonyKontorMoney = 8000;
inline constexpr std::int32_t kColonyKontorReserve = 2000;

/// Whether a city with `stock` of food (1/32 t) whose producers make `supply` makes too little for
/// inhabitants who eat `demand` (both 1/32 t per minute).
inline constexpr bool short_of_food(std::uint32_t stock, std::uint32_t supply, std::uint32_t demand) noexcept {
    return stock < kFoodStock * kStockUnitsPerTon &&
           std::uint64_t{supply} * 16 < std::uint64_t{demand} * (16 + kFoodMargin);
}

/// Whether a city's `stock` of food (1/32 t) feeds inhabitants who eat `demand` (1/32 t per minute)
/// for kFoodMinutes minutes more.
inline constexpr bool food_lasts(std::uint32_t stock, std::uint32_t demand) noexcept {
    return std::uint64_t{stock} >= std::uint64_t{demand} * kFoodMinutes;
}

/// Whether `stock` of a good (1/32 t) fills a city's room `capacity` so far that more producers of
/// it would make it for nobody.
inline constexpr bool full_stock(std::uint32_t stock, std::uint32_t capacity) noexcept {
    return capacity != 0 && std::uint64_t{stock} * 16 >= std::uint64_t{capacity} * kFullStock;
}

/// How good a way to more food is: what it adds a minute (`food`) for the gold a minute it costs to
/// run (`cost`), counting for less the more of its kind a city already has (`have`), so that its
/// cities do not build one kind only.
inline constexpr std::uint64_t food_way_score(std::uint64_t food, std::uint64_t cost, std::uint32_t have) noexcept {
    return food * 4096 / (cost + 1) * 4 / (4 + std::uint64_t{have});
}

/// Whether pulling down a building the city has no use for pays: what it saves in idle running costs
/// over kDemolishMinutes and gets back (`refund_percent` of its value, Rules::demolish_refund)
/// against what building it again would cost, weighed by how likely that is: half its value while
/// the city may need it again, a quarter where it has far more than it can use (`far_surplus`).
/// Without any refund, so, only what costs much to keep or is far too much goes.
inline constexpr std::uint32_t kDemolishMinutes = 60;
inline constexpr bool worth_demolishing(std::uint64_t idle_cost, std::uint64_t value, std::uint32_t refund_percent,
                                        bool far_surplus) noexcept {
    const std::uint64_t gain = idle_cost * kDemolishMinutes + value * refund_percent / 100;
    return gain * (far_surplus ? 4 : 2) >= value;
}

/// The value of a building's costs in gold: its gold and its materials at about what the trader asks
/// for them per ton (the costs hold the materials in 1/32 t, kStockUnitsPerTon).
inline constexpr std::uint64_t build_value(const assets::BuildingType::BuildCost& c) noexcept {
    const std::uint64_t materials = std::uint64_t{c.wood} * 40 + std::uint64_t{c.bricks} * 50 +
                                    std::uint64_t{c.tools} * 90 + std::uint64_t{c.cannons} * 150;
    return static_cast<std::uint64_t>(std::max<std::int32_t>(c.money, 0)) + materials / assets::kStockUnitsPerTon;
}

/// How many workshops `raw_producers` producers of their raw material keep busy: one for every
/// `per` of them, rounded up, or `max` for each where that is set; one more while `raw_in_stock`
/// (the raw material comes from elsewhere too).
inline constexpr std::uint32_t workshops_fed(std::uint32_t raw_producers, std::uint32_t per, std::uint32_t max,
                                             bool raw_in_stock) noexcept {
    const std::uint32_t fed = max != 0   ? max * raw_producers
                              : per == 0 ? raw_producers
                                         : (raw_producers + per - 1) / per;
    return fed + (raw_in_stock ? 1U : 0U);
}

/// `n` of an order grown for a city with more than `from` tiles of free land (else `n`), in
/// sixteenths so that a little more land already adds a little; rounded up, at most kMaxOrderCount.
inline constexpr std::uint32_t grown_count(std::uint32_t land, std::uint32_t n,
                                           std::uint32_t from = kGrowFrom) noexcept {
    if (land <= from || n == 0) {
        return n;
    }
    const std::uint64_t f = std::min<std::uint64_t>(std::uint64_t{land} * 16 / kGrowLand, 16 * kGrowMax);
    return static_cast<std::uint32_t>(std::min<std::uint64_t>((n * f + 15) / 16, kMaxOrderCount));
}

/// The original's cheats: money and goods the computers get on every difficulty. The defaults are
/// the original's; a game takes them from its balance (`cheats_of`, balance.toml's [computers]).
struct Cheats {
    std::int32_t steady_below = 3791;   ///< task 5: money below this ...
    std::int32_t steady_money = 379;    ///< ... gets this much
    std::int32_t founding_below = 500;  ///< a founding with less money than this ...
    std::int32_t founding_money = 799;  ///< ... gets this much
    std::uint32_t founding_bricks = 8;  ///< tons into a new city
    /// Task 5's subsidy of a computer that is behind, per step: money below the
    /// first number gets the second, below the third (from settlers on) the fourth.
    std::int32_t subsidy_poor_below = 4733, subsidy_poor = 797;
    std::int32_t subsidy_below = 9376, subsidy = 1793;
    /// Tons of wood and tools while the stock is below as much.
    std::uint32_t subsidy_wood = 7, subsidy_tools = 3;
    /// The colony subsidy: one ware per call into a city that is behind, while its stock (tons)
    /// is below the first number, in this order; food before the second inhabited city, bricks after.
    std::uint32_t wood_below = 19, wood = 13;
    std::uint32_t tools_below = 15, tools = 9;
    std::uint32_t food_below = 19, food = 9;
    std::uint32_t bricks_below = 19, bricks = 9;
};

/// The cheats of a game's balance.
inline Cheats cheats_of(const Balance& b) {
    const auto money = [](std::uint32_t v) { return static_cast<std::int32_t>(v); };  // at most 10^6
    Cheats c;
    c.steady_below = money(b.ai_steady_below);
    c.steady_money = money(b.ai_steady_money);
    c.founding_below = money(b.ai_founding_below);
    c.founding_money = money(b.ai_founding_money);
    c.founding_bricks = b.ai_founding_bricks;
    c.subsidy_poor_below = money(b.ai_subsidy_poor_below);
    c.subsidy_poor = money(b.ai_subsidy_poor_money);
    c.subsidy_below = money(b.ai_subsidy_below);
    c.subsidy = money(b.ai_subsidy_money);
    c.subsidy_wood = b.ai_subsidy_wood;
    c.subsidy_tools = b.ai_subsidy_tools;
    c.wood_below = b.ai_colony_wood_below;
    c.wood = b.ai_colony_wood;
    c.tools_below = b.ai_colony_tools_below;
    c.tools = b.ai_colony_tools;
    c.food_below = b.ai_colony_food_below;
    c.food = b.ai_colony_food;
    c.bricks_below = b.ai_colony_bricks_below;
    c.bricks = b.ai_colony_bricks;
    return c;
}

}  // namespace o1602::sim::ai
