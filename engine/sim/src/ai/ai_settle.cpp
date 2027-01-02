// SPDX-License-Identifier: GPL-3.0-or-later
//
// Founding cities: the island search, the free land
// test (task 2), the Kontor site and the free cargo (task 3), the landing (task 4), later colonies
// and giving a city up (task 0x2E).
#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "ai_engine.hpp"
#include "ai_tables.hpp"
#include "ai_view.hpp"

#include "o1602/sim/goods_statistics.hpp"
#include "o1602/sim/mission.hpp"
#include "o1602/sim/ships.hpp"

namespace o1602::sim::ai {

namespace {

constexpr std::uint64_t kColonyCooldownMs = 60'000;      // 60 s between settlement events
constexpr std::uint64_t kSearchFailedMs = 15 * 60'000;   // improved computers: after a search found no island
constexpr std::uint64_t kColonySpacingMs = 20 * 60'000;  // improved computers: between two foundings
constexpr std::int32_t kNeedStep = 50;
constexpr std::uint64_t kLeftIslandMs = 2'700'000;  // improved computers: 45 min before they settle a left island again
constexpr std::uint32_t kPirateRegionPasses = 6;    // passes a further nest keeps to a part without one
constexpr std::uint8_t kLandRetries = 4;
constexpr std::uint32_t kOreLowTons = 80;  // improved computers look for new ore below this much in their veins
constexpr std::uint32_t kReach = 5;        // a ship within 5 tiles of a Kontor lies at it
constexpr std::uint32_t kLandRange = 12;   // founding: the ship within 12 tiles of the site

// The Industrialist's first site: the band of the most free land within which ore and a quarry
// slope decide (first_site_order), in percent.
constexpr std::uint32_t kFirstSiteBand = 80;

bool in_circle(std::int32_t dx, std::int32_t dy, std::uint32_t r) {
    static const std::vector<std::uint8_t> kNear = circle_half_widths(kReach);
    static const std::vector<std::uint8_t> kLand = circle_half_widths(kLandRange);
    const std::vector<std::uint8_t>& circle = r == kLandRange ? kLand : kNear;
    const std::int32_t ax = dx < 0 ? -dx : dx;
    const std::int32_t ay = dy < 0 ? -dy : dy;
    return static_cast<std::uint32_t>(ay) <= r && ax <= circle[static_cast<std::size_t>(ay)];
}

/// Land a settlement may claim (task 2): forest, ground, ruins, slopes.
bool settle_ground(std::int32_t k) {
    return k == kind::kForest || k == kind::kGround || k == kind::kRuin || k == kind::kSlope || k == kind::kSlopeCorner;
}

bool beach_kind(std::int32_t k) {
    return k == kind::kBeach || k == kind::kBeachInner || k == kind::kBeachVariant || k == kind::kBeachRuin ||
           k == kind::kPier;
}

}  // namespace

Ship* Engine::settle_ship(AiPlayer& p) {
    if (p.settle.ship == 0) {
        return nullptr;
    }
    Ship* s = m_world.ship(p.settle.ship);
    if (s == nullptr || s->owner != p.player || s->sinking) {
        cancel_colony_load(p, "ship lost", false);
        return nullptr;
    }
    return s;
}

// ---------------------------------------------------------------------------------------------
// The island search

void Engine::log_seen_cities(const AiPlayer& p, PlayerId owner, std::uint16_t island, const char* where) const {
    const std::uint32_t seen = view(p).seen_city_count(owner);
    const std::uint32_t all = own_city_count(owner);
    // One key per line text: the four places differ in their first letter.
    const auto key = std::make_tuple(p.player, owner, island, where[0], seen, all);
    const auto at = std::lower_bound(m_seen_logged.begin(), m_seen_logged.end(), key);
    if (at != m_seen_logged.end() && *at == key) {
        return;
    }
    m_seen_logged.insert(at, key);
    log(p, "seen cities: player %u has %u (all %u), %s island %u", unsigned{owner}, seen, all, where, unsigned{island});
}

bool Engine::raw_colony_forbidden(const AiPlayer& p, std::uint16_t island) const {
    // A measurement's counterfactual (forbid_raw_colonies, P2.9): an improved computer with a city
    // does not choose an island where its city would become a colony without houses, judged as the
    // colony stage will judge it, on the island's land free of other cities.
    return m_no_raw_colonies && rivals() && !p.pirates && p.home_valid &&
           becomes_colony(p, nullptr, free_land(island, MapCell::kNoCity, nullptr), 0);
}

bool Engine::island_allowed(const AiPlayer& p, std::uint16_t island) const {
    // No own city there, and no city of a human or computer with at most two cities, unless the
    // island is large enough for all of them.
    if (raw_colony_forbidden(p, island)) {
        return false;
    }
    const bool shared = shares_island(p, island);
    for (const City& c : m_world.cities()) {
        if (c.island != island) {
            continue;
        }
        if (c.owner == p.player) {
            return false;
        }
        if (!shared && is_settler(c.owner) && view(p).seen_city_count(c.owner) <= 2) {
            if (logging() && own_city_count(c.owner) > 2) {
                log_seen_cities(p, c.owner, island, "keeps off");
            }
            return false;
        }
    }
    return true;
}

bool Engine::shares_island(const AiPlayer& p, std::uint16_t island) const {
    // Open1602: the original leaves a whole island to its first small city, which fits its islands
    // of 100 x 90 tiles at most. On a giant one of 1000 x 1000 eight of nine computers sailed there
    // and turned back.
    return rivals() && !p.pirates && island_of(island).giant() &&
           free_land(island, MapCell::kNoCity, nullptr) >= WorldIsland::kGiantTiles;
}

bool Engine::crowds_neighbour(const AiPlayer& p, std::uint16_t island, std::int32_t x, std::int32_t y) const {
    for (const City& c : m_world.cities()) {  // ai-view: gesehen: only the cities it knows of (city_known)
        if (c.island == island && c.owner != p.player && is_settler(c.owner) && city_known(p, c) && c.warehouse_x &&
            c.warehouse_y &&
            std::max(std::abs(static_cast<std::int32_t>(*c.warehouse_x) - x),
                     std::abs(static_cast<std::int32_t>(*c.warehouse_y) - y)) < WorldIsland::kGiantSpacing) {
            return true;
        }
    }
    return false;
}

bool Engine::gold_islet(const AiPlayer& p, std::uint16_t island) const {
    // Open1602 (Merlin, 2026-11-26): the search leaves islands below colony_size_class alone, and
    // with them the gold that often lies there; an improved computer that has a city takes such an
    // island for a colony when it knows of a free gold vein on it.
    return islet_for_gold(!classic(), p.pirates, p.cities, island_size(island),
                          knows_crops(p, island) && view(p).free_deposit(island, ware::kGold));
}

std::uint32_t Engine::colony_size_class(std::uint32_t cities) noexcept {
    // The first city and the first colony on islands of size class 2 and up, later colonies from 1 on.
    return cities <= 1 ? 2U : 1U;
}

bool Engine::islet_for_gold(bool improved, bool pirates, std::uint32_t cities, std::uint32_t size_class,
                            bool gold) noexcept {
    return improved && !pirates && cities >= 1 && size_class < colony_size_class(cities) && gold;
}

bool Engine::island_contested(const AiPlayer& p, std::uint16_t island) const {
    // Open1602, improved computers: an island with a city of a small rival (two cities at most),
    // that the original's computers never settle, when it has a free vein of the ore or gold its
    // goal looks for. Not next to a partner or an ally, not next to a rival stronger than itself,
    // and never on an island with a city of its own.
    if (raw_colony_forbidden(p, island)) {
        return false;
    }
    const std::uint8_t crop = p.settle.crop;
    if (crop == 0 || crop != goal_crop(p) || !knows_crops(p, island) || !view(p).free_deposit(island, crop)) {
        return false;
    }
    const std::uint32_t own = view(p).strength(p.player);
    bool contested = false;
    for (const City& c : m_world.cities()) {
        if (c.island != island) {
            continue;
        }
        if (c.owner == p.player) {
            return false;
        }
        if (!is_settler(c.owner) || view(p).seen_city_count(c.owner) > 2) {
            continue;
        }
        if (logging() && own_city_count(c.owner) > 2) {
            log_seen_cities(p, c.owner, island, "contests");
        }
        if (stance_of(p, c.owner) == stance::kPartner || m_world.diplomacy().allied(p.player, c.owner) ||
            view(p).threat(c.owner) > own) {
            return false;
        }
        contested = true;
    }
    return contested;
}

void Engine::pick_island(AiPlayer& p) {
    const auto n = static_cast<std::uint16_t>(m_world.islands().size());
    if (n == 0) {
        return;
    }
    Settlement& s = p.settle;
    if (settle_ship(p) == nullptr && own_ships(p).empty()) {
        return;  // nothing to sail with: no island scans until there is a ship again (TB-13)
    }
    if (p.pirates) {
        // Pirates: the first island whose size class is at most the pass number (smallest first).
        // A further nest (Rules::pirate_nests) goes to a part of the map without one, as long as
        // the passes find such an island, and never to an island with a nest.
        const std::uint32_t nests = pirate_nests(m_world, m_sim.rules());
        std::vector<bool> region_has_nest(nests, false);
        std::vector<bool> island_has_nest(n, false);
        for (const City& c : m_world.cities()) {
            if (c.owner == p.player && c.island < n) {
                island_has_nest[c.island] = true;
                region_has_nest[island_region(c.island, nests)] = true;
            }
        }
        for (std::uint32_t k = 0; k < 2U * n; ++k) {
            s.cursor = static_cast<std::uint16_t>(s.cursor + 1);
            if (s.cursor >= n) {
                s.cursor = 0;
                ++s.pass;
                s.last_ms = now_ms();
            }
            if (island_has_nest[s.cursor] ||
                (s.pass <= kPirateRegionPasses && region_has_nest[island_region(s.cursor, nests)])) {
                continue;
            }
            // Open1602 (gate f33): improved pirates pass over an island they turned back from, as
            // the other computers do; they sailed back to it every 510 s (x3 o4-707-p1). Without a
            // nest they have no home city, which left_lately asks for, and the blocker takes the
            // free land as the landing does (task_settle_land).
            if (pirate_island_skipped(
                    rivals(), rivals() && left_recently(p, s.cursor),
                    rivals() && blocker(p, s.cursor, room_beside(free_land(s.cursor, MapCell::kNoCity, nullptr))) !=
                                    kNoPlayer)) {
                continue;
            }
            if (island_size(s.cursor) <= std::max<std::uint32_t>(s.pass, 1)) {
                s.island = s.cursor;
                push(p, kSettleArea, true);
                return;
            }
        }
        return;
    }
    // Improved computers see what a player sees: only the islands their ships have discovered, the
    // crops only of those they explored. While a ship explores, the search waits for it.
    const bool sighted = rivals();
    if (sighted && exploring(p)) {
        return;
    }
    if (scouts_first_site(p) && explore_next(p)) {
        log(p, "exploring for a better first island");
        return;
    }
    // Open1602: an improved computer with a home city looks at the islands nearest to it first, so
    // that its colonies lie within reach of its ships; the original goes by the islands' numbers.
    const bool for_goal = s.crop != 0 && s.crop == goal_crop(p);
    // Trees grow everywhere: the timber outpost takes the nearest island with a wood at its Kontor
    // (task_settle_site), whatever crops it grows.
    const bool timber = timber_trip(p);
    const std::uint8_t crop = timber ? std::uint8_t{0} : s.crop;
    std::vector<std::uint16_t> order;
    if (ranks_first_site(p)) {
        order = first_site_order(p, for_goal);
    } else if (rivals()) {
        if (const City* home = home_city(p)) {
            const auto at = city_point(*home);
            std::vector<std::pair<std::int64_t, std::uint16_t>> by_way;
            by_way.reserve(n);
            for (std::uint16_t i = 0; i < n; ++i) {
                const WorldIsland& isl = island_of(i);
                const std::int64_t dx = std::int64_t{isl.x} + isl.map.width() / 2 - at.first;
                const std::int64_t dy = std::int64_t{isl.y} + isl.map.height() / 2 - at.second;
                by_way.emplace_back(dx * dx + dy * dy, i);
            }
            std::sort(by_way.begin(), by_way.end());
            for (const auto& [d, i] : by_way) {
                order.push_back(i);
            }
        }
    }
    for (std::uint32_t k = 0; k <= n; ++k) {
        s.cursor = static_cast<std::uint16_t>(s.cursor + 1);
        if (s.cursor >= n) {
            // Before island 0, so that the next search tests it first (it was passed over).
            s.cursor = std::numeric_limits<std::uint16_t>::max();
            if (timber) {
                if (now_ms() - s.last_ms < kTimberMinutes * 60'000 && explore_next(p)) {
                    log(p, "exploring for a timber outpost");
                    return;
                }
                // The ship and its goods are needed at home: no farther search, no second trip.
                log(p, "timber outpost: no island near");
                return_colony_cargo(p);
                end_settlement(p);
                return;
            }
            // Nothing among the known islands: a ship sails to the next unknown one first; every
            // trip counts as a pass, so the search still ends.
            // The Industrialist's first ship has looked long enough (scouts_first_site): it starts
            // with the best it knows rather than look for more.
            bool starts = false;
            for (std::uint16_t i = 0; i < n && !starts && ranks_first_site(p); ++i) {
                starts = colony_island(p, i, crop, kColonyFloor, for_goal) && first_site_room(i, kColonyNeed / 2);
            }
            if (sighted && !starts && explore_next(p)) {
                log(p, "exploring for an island (need %d, crop %u)", s.need, s.crop);
            }
            if (s.need <= s.floor) {
                // Open1602: not the Industrialist's early colony (gain_colony), paid by its crop alone.
                if (s.crop != 0 && !early_colony(p)) {
                    // Drop the crop and search again from kColonyNeed tiles.
                    s.previous_crop = s.crop;
                    s.crop = 0;
                    s.need = kColonyNeed;
                    s.floor = kColonyFloor;
                    return;
                }
                s.failed = true;
                p.colony_failed = true;
                log(p, "no island found for a colony");
                s.previous_crop = 0;
                s.last_ms = now_ms();
                return;
            }
            s.need -= kNeedStep;
            return;
        }
        const std::uint16_t i = order.empty() ? s.cursor : order[s.cursor];
        if (!colony_island(p, i, crop, s.need, for_goal) || (timber && !timber_near(p, i))) {
            continue;
        }
        if (ranks_first_site(p)) {
            log(p, "first island: looks at %u, place %u of its ranking", unsigned{i}, unsigned{s.cursor} + 1U);
        }
        s.island = i;
        push(p, kSettleArea, true);
        return;
    }
}

bool Engine::ranks_first_site(AiPlayer& p) {
    return industrialist(p) && home_city(p) == nullptr;
}

std::uint32_t Engine::unbroken_land(std::uint16_t island) {
    std::uint32_t most = 0;
    for (const Region& r : area_scan(island).regions) {
        most = std::max(most, static_cast<std::uint32_t>(r.area));
    }
    return most;
}

bool Engine::first_site_room(std::uint16_t island, std::int32_t need) {
    return std::int64_t{unbroken_land(island)} * 100 >= std::int64_t{need} * kFirstSiteBand;
}

bool Engine::scouts_first_site(AiPlayer& p) {
    // docs/industrialist.md, founding: while only the ship costs, the player explores
    // before settling. Until the first event of the search (last_ms: none yet), for
    // kFirstScoutMinutes, and only while no known island has all it asks for (first_site_order). A
    // computer that lost its cities founds where it can at once.
    if (!ranks_first_site(p) || p.settle.last_ms != 0 || now_ms() >= kFirstScoutMinutes * 60'000 ||
        player(p).money <= 0) {
        return false;
    }
    const std::size_t n = m_world.islands().size();  // ai-view: Regel: the islands on the map
    for (std::size_t k = 0; k < n; ++k) {
        const auto i = static_cast<std::uint16_t>(k);
        if (colony_island(p, i, 0, kColonyNeed, false) && first_site_room(i, kColonyNeed) && quarry_slope(p, i) &&
            view(p).free_deposit(i, ware::kOre)) {
            return false;
        }
    }
    return true;
}

Engine::TimberBill Engine::timber_bill() const {
    TimberBill bill;
    const assets::BuildingType* kontor = by_id(id::kKontor1);
    const assets::BuildingType* forester = producer(m_buildings.materials().wood, ware::kTree);
    if (kontor != nullptr && forester != nullptr) {
        bill.add(*kontor);
        bill.add(*forester, kTimberForesters);
    }
    return bill;
}

Commitment Engine::timber_commitment() const {
    const TimberBill bill = timber_bill();
    Commitment c;
    c.cost = bill.goods.money;
    c.upkeep = bill.upkeep;
    return c;  // its wood spares purchases, but brings no gold the budget may count on
}

bool Engine::ore_outpost_due(const AiPlayer& p) const {
    if (!industrialist(p) || !needs_ore_colony(p)) {
        return false;
    }
    const City* capital = growth_capital(p);
    return capital != nullptr && smith_without_mine(p, *capital);
}

Commitment Engine::ore_outpost_commitment() const {
    // Open1602 (docs/industrialist.md): weighed as an average colony, the outpost was
    // charged its elder sister's plantations and workshops, four times what it costs a minute.
    TimberBill bill;
    const auto mine = need_def(slots(), kSlotIronMine, m_world.balance().computer_producers);
    for (const assets::BuildingType* b :
         {by_id(id::kKontor1), by_id(id::kMarket), mine ? by_id(mine->fixed) : nullptr}) {
        if (b != nullptr) {
            bill.add(*b);
        }
    }
    Commitment c;
    c.cost = bill.goods.money;
    c.upkeep = bill.upkeep;
    return c;  // its ore spares purchases, but brings no gold the budget may count on
}

std::int64_t Engine::planned_money(const AiPlayer& p) const {
    return p.settle.plan_crop == ware::kOre && ore_outpost_due(p) ? ore_outpost_commitment().cost
                                                                  : std::int64_t{colony_money(p)};
}

bool Engine::start_timber_trip(AiPlayer& p, City& c, const CityPlan& r) {
    // docs/industrialist.md, founding: wood from an island of its own spares the home
    // city's land. Only right after the home city's founding by ship (Settlement::last_ms is its
    // time until the next settlement event, so a failed trip is not repeated), while the city still
    // holds what the ship brought. With too little for both the home city keeps it all.
    Settlement& s = p.settle;
    if (!industrialist(p) || r.stage != stage::kFounded || !is_home(p, c) || p.cities != 1 || s.active || s.ship != 0 ||
        s.last_ms != r.stage_ms || r.slots[kSlotWoodcutter].count != 0 ||
        player(p).scenario.has(scenario_flag::kNoColonies)) {
        return false;
    }
    const auto& m = m_buildings.materials();
    const TimberBill bill = timber_bill();
    const std::vector<Ship*> ships = own_ships(p);
    const auto at = std::ranges::find_if(ships, [&](const Ship* o) { return ship_at_city(*o, c); });
    if (bill.goods.tools == 0 || at == ships.end()) {
        return false;
    }
    // The home city's opening: its first order without the foresters, one house for its people.
    TimberBill opening;
    for (const StageNeed& n : order_of(m_world.balance().computer_orders, ComputerList::Founded)) {
        const assets::BuildingType* b = nullptr;
        if (n.kind == StageNeed::Kind::Market) {
            b = by_id(id::kMarket);
        } else if (n.kind == StageNeed::Kind::Houses) {
            b = by_id(id::kHouse);
        } else if (n.kind == StageNeed::Kind::Building && n.slot != kSlotWoodcutter) {
            if (const auto d = need_def(slots(), n.slot, m_world.balance().computer_producers)) {
                b = d->fixed != 0 ? by_id(d->fixed) : producer(d->ware, d->raw);
            }
        }
        if (b != nullptr) {
            opening.add(*b);
        }
    }
    Ship& ship = **at;
    const auto lacks = [&](std::uint8_t w, std::uint32_t trip, std::uint32_t home) {
        return c.stock(w) + ship.load(w) < trip + home;
    };
    Commitment both = timber_commitment();
    both.cost += opening.goods.money;
    both.upkeep += opening.upkeep;
    if (lacks(m.wood, bill.goods.wood, opening.goods.wood) || lacks(m.tools, bill.goods.tools, opening.goods.tools) ||
        gold_budget(p).refusal(both) != Refusal::None) {
        return false;
    }
    // The guard round the home island it got since the founding ends here: its ship circled there for
    // half an hour, and the search waited for it (exploring).
    send_to_city(p, ship, c);
    for (const auto& [ware, amount] : {std::pair{m.wood, bill.goods.wood}, std::pair{m.tools, bill.goods.tools}}) {
        if (ship.load(ware) < amount) {
            CargoTransfer t;
            t.player = p.player;
            t.ship = ship.id;
            t.ware = ware;
            t.to_ship = true;
            t.amount = amount - ship.load(ware);
            t.kontor_island = c.island;
            t.kontor_city = c.index;
            execute(t);
        }
    }
    if (ship.load(m.wood) < bill.goods.wood || ship.load(m.tools) < bill.goods.tools) {
        return false;  // no hold left: unload_ship takes back what came aboard
    }
    log(p, "timber outpost: ship %u sets out with wood %u tools %u, home keeps wood %u tools %u", ship.id,
        ship.load(m.wood) / kTon, ship.load(m.tools) / kTon, c.stock(m.wood) / kTon, c.stock(m.tools) / kTon);
    s.ship = ship.id;
    s.crop = ware::kTree;
    s.need = kColonyFloor;
    s.floor = kColonyFloor;
    s.cursor = std::numeric_limits<std::uint16_t>::max();
    s.last_ms = now_ms() + 1;  // never the founding's time again, also within the same step
    s.active = true;
    return true;
}

bool Engine::go_on_timber_trip(AiPlayer& p) {
    // The root task gives the settlement its look only once a city's whole order is through, which
    // for the young home city took half an hour: the ship lay at the Kontor all that time.
    if (!timber_trip(p)) {
        return false;
    }
    const std::size_t before = p.stack.size();
    if (!p.settle.sailing) {
        pick_island(p);
    } else if (const Ship* ship = settle_ship(p); ship == nullptr) {
        end_settlement(p);
    } else if (ship->target.empty() && ship->motion.phase != ShipMotion::Phase::Run &&
               ship->motion.phase != ShipMotion::Phase::Turn) {
        push(p, kSettleLand, true);
    }
    return p.stack.size() > before;
}

bool Engine::timber_near(AiPlayer& p, std::uint16_t island) {
    const City* home = home_city(p);
    return home != nullptr &&
           sail_seconds(p, city_point(*home), island_point(island_of(island)), settle_ship(p)) <= kTimberSailSeconds;
}

const CityPlan* Engine::timber_outpost(const AiPlayer& p) const {
    if (!industrialist(p)) {
        return nullptr;
    }
    const auto plan = std::ranges::find_if(p.plans, [&](const CityPlan& r) {
        const City* c = r.stage == stage::kTimber ? city(r.island, r.city) : nullptr;
        return c != nullptr && c->owner == p.player;
    });
    return plan == p.plans.end() ? nullptr : &*plan;
}

bool Engine::timber_grows(const AiPlayer& p, std::uint8_t crop) const {
    const CityPlan* outpost = timber_outpost(p);
    return outpost != nullptr && crop != 0 && crop != kAnyCrop && view(p).grows(outpost->island, crop);
}

std::uint32_t Engine::settled_cities(const AiPlayer& p) const {
    return p.cities - (p.cities != 0 && timber_outpost(p) != nullptr ? 1U : 0U);
}

bool Engine::timber_covers(const AiPlayer& p, const City& home, const CityPlan& r) const {
    const CityPlan* outpost = timber_outpost(p);
    const assets::BuildingType* house = by_id(id::kHouse);
    if ((outpost == nullptr && !timber_trip(p)) || house == nullptr) {
        return false;
    }
    const auto wood = m_buildings.materials().wood;
    const bool starting = outpost == nullptr || now_ms() - outpost->stage_ms < kTimberMinutes * 60'000;
    if (home.available(wood) < house->build_cost.wood) {
        return starting && r.slots[kSlotWoodcutter].count != 0;
    }
    // Wood left from founding can cover a house but leave the next building waiting indefinitely.
    return starting || home.ledger.totals(wood, kTimberMinutes).of(GoodsFlow::ShippedIn) != 0;
}

std::vector<std::uint16_t> Engine::first_site_order(AiPlayer& p, bool for_goal) {
    // Open1602 (Industrialist, ship-only start): flat
    // land first, ore as tie-break. Among the islands the search takes, those within kFirstSiteBand
    // percent of the most land come first with a quarry slope, by the number of their ore veins
    // (each may be one that never runs out); then by land, wherever the ship is by now. A much
    // smaller ore island never wins: the capital needs room, a later colony brings what ore or stone
    // it lacks. The search still tries them one after another, so an island refused at the landing
    // passes to the next.
    const Settlement& s = p.settle;
    const auto n = static_cast<std::uint16_t>(m_world.islands().size());  // ai-view: Regel: the islands on the map
    // The land is the largest stretch without a break: a city's houses and fields need one, and an
    // island cut up by mountains counted as much as a plain.
    std::vector<std::uint32_t> land(n, 0);
    std::uint32_t most = 0;
    for (std::uint16_t i = 0; i < n; ++i) {
        if (colony_island(p, i, s.crop, s.need, for_goal)) {
            land[i] = unbroken_land(i);
            most = std::max(most, land[i]);
        }
    }
    std::vector<std::tuple<std::int64_t, std::int64_t, std::uint16_t>> ranked;
    ranked.reserve(n);
    for (std::uint16_t i = 0; i < n; ++i) {
        std::int64_t tier = 0;
        if (land[i] != 0 && std::uint64_t{land[i]} * 100 >= std::uint64_t{most} * kFirstSiteBand &&
            quarry_slope(p, i)) {
            tier = -1 - std::int64_t{view(p).free_deposits(i, ware::kOre)};
        }
        ranked.emplace_back(tier, -std::int64_t{land[i]}, i);
    }
    std::sort(ranked.begin(), ranked.end());
    std::vector<std::uint16_t> order;
    order.reserve(n);
    for (const auto& r : ranked) {
        order.push_back(std::get<2>(r));
    }
    return order;
}

bool Engine::quarry_slope(const AiPlayer& p, std::uint16_t island) const {
    // As mountain_walk takes a slope for a quarry: rock behind it and a second slope beside it; a
    // mountain with gold is left to its mine (feedback 22), one with ore only while an iron mine
    // still fits beside it once the quarry stands (issue 950).
    if (!knows_crops(p, island)) {
        return false;
    }
    const WorldIsland& isl = island_of(island);
    const auto gold = [&](const Tile& rock) {
        return std::ranges::any_of(isl.header.deposits, [&](const assets::IslandHeader::Deposit& d) {
            return d.ware == ware::kGold && d.amount > 0 && d.x == rock.ox && d.y == rock.oy;
        });
    };
    constexpr std::array<std::array<std::int32_t, 2>, 4> kSteps{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}};
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    for (std::int32_t y = 0; y < h; ++y) {
        for (std::int32_t x = 0; x < w; ++x) {
            const Tile t = tile(island, x, y);
            if (!t.valid() || t.kind != kind::kSlope || t.city != MapCell::kNoCity) {
                continue;
            }
            bool rock = false;
            bool next = false;
            for (const auto& [dx, dy] : kSteps) {
                const Tile o = tile(island, x + dx, y + dy);
                next = next || (o.valid() && o.kind == kind::kSlope);
                rock =
                    rock || (o.valid() && o.kind == kind::kRock && !gold(o) &&
                             (!ore_mountain(island, x + dx, y + dy) || ore_face_left(p, island, x, y, x + dx, y + dy)));
            }
            if (rock && next) {
                return true;
            }
        }
    }
    return false;
}

bool Engine::colony_island(AiPlayer& p, std::uint16_t i, std::uint8_t crop, std::int32_t need, bool for_goal) {
    // pick_island's test of one island, also asked by the colony plan (colony_reachable).
    if (!(island_allowed(p, i) || island_contested(p, i)) || !knows_island(p, i) || left_lately(p, i)) {
        return false;
    }
    // Open1602 (docs/industrialist.md): the industrialist's search without its crop takes
    // only land for a town. A colony planned for tobacco or sugar dropped it and kept sheep, which
    // cost gold and brought nothing the home city lacked; so only when that lacks food or cloth.
    if (crop == 0 && industrialist(p) && home_city(p) != nullptr && !timber_trip(p) &&
        becomes_colony(p, nullptr, free_land(i, MapCell::kNoCity, nullptr), 0) &&
        home_shortfall(p, m_buildings.food_ware()) == 0 && home_shortfall(p, ware::kCloth) == 0) {
        return false;
    }
    return colony_island_open(p, i, crop, need, for_goal, !rivals() || p.cities < city_room(p));
}

bool Engine::colony_island_open(const AiPlayer& p, std::uint16_t i, std::uint8_t crop, std::int32_t need, bool for_goal,
                                bool below_limit) const {
    // After colony_island's own tests (allowed, known, not left lately); the cheap tests first, the
    // landing's free land (blocker) last.
    // Above its city limit, only an island its war freed (Merlin, 2026-11-24).
    if (rivals() && !beyond_limit(below_limit, freed_island(p),
                                  std::ranges::find(p.strategy.freed_islands, i) != p.strategy.freed_islands.end())) {
        return false;
    }
    // A colony for the goal's ore takes a small vein too (as crop_available counts it), if it is
    // free; the rest grows fully.
    if (crop != 0 &&
        (!knows_crops(p, i) || (for_goal && crop == ware::kOre ? view(p).fertility(i, crop).value_or(0) < 64
                                                               : view(p).fertility(i, crop).value_or(0) != 128))) {
        return false;
    }
    if (for_goal && !view(p).free_deposit(i, crop)) {
        return false;  // every vein lies in someone's land already
    }
    // The free land task 2 counts never exceeds the island's rectangle (TB-13).
    const IslandMap& map = island_of(i).map;
    const bool small = island_size(i) < colony_size_class(p.cities) && !(crop != 0 && early_colony(p));
    const bool narrow = std::int64_t{map.width()} * std::int64_t{map.height()} < std::int64_t{need};
    if ((small || narrow) && !gold_islet(p, i)) {
        return false;
    }
    // Open1602 (gate f32): an improved computer picks no island whose cities would make its ship
    // turn back at landing (blocker); it came back to the same one after every pause.
    // Feedback 18, K10: with the free land the landing tests (room_beside); with room taken as
    // given, the ship sailed to an island whose landing then turned it back.
    return !rivals() || blocker(p, i, room_beside(free_land(i, MapCell::kNoCity, nullptr))) == kNoPlayer;
}

// ---------------------------------------------------------------------------------------------
// The first island a scenario chose (Open1602, Player::first_island)

bool Engine::first_island_aimed(const AiPlayer& p, std::uint16_t island) const {
    // Another computer sails to the island, or the scenario chose it for one.
    for (const AiPlayer& other : m_state.players) {
        if (other.player != p.player && other.settle.active && other.settle.island == island) {
            return true;
        }
    }
    const std::uint16_t number = island_of(island).header.number;
    for (std::size_t slot = 0; slot < m_world.players().size(); ++slot) {
        const Player& other = m_world.players()[slot];
        if (static_cast<PlayerId>(slot) != p.player && other.first_island == FirstIsland::Fixed &&
            other.first_island_number == number) {
            return true;
        }
    }
    return false;
}

std::optional<std::uint16_t> Engine::first_island_choice(AiPlayer& p) {
    Player* player = m_world.player(p.player);
    if (player == nullptr || p.pirates || player->first_island == FirstIsland::Original) {
        return std::nullopt;
    }
    const auto n = static_cast<std::uint16_t>(m_world.islands().size());
    if (player->first_island == FirstIsland::AtRandom || player->first_island == FirstIsland::LargeAtRandom) {
        // Drawn among the islands free for a first city, the medium and larger ones first, and
        // none another computer goes to, unless they share it (shares_island); it is then this
        // computer's own choice. "Large at random" draws among those of the largest size class free
        // (first_island_sizes).
        const auto takes = [&](std::uint16_t i) {
            return island_allowed(p, i) && (shares_island(p, i) || !first_island_aimed(p, i));
        };
        std::uint32_t largest = 0;
        for (std::uint16_t i = 0; i < n; ++i) {
            if (takes(i)) {
                largest = std::max(largest, island_size(i));
            }
        }
        std::vector<std::uint16_t> free;
        for (const std::uint32_t least : first_island_sizes(player->first_island, largest)) {
            for (std::uint16_t i = 0; i < n; ++i) {
                if (island_size(i) >= least && takes(i)) {
                    free.push_back(i);
                }
            }
            if (!free.empty()) {
                break;
            }
        }
        if (free.empty()) {
            player->first_island = FirstIsland::Original;
            return std::nullopt;
        }
        const std::uint16_t i = free[rng().below(static_cast<std::uint32_t>(free.size()))];
        player->first_island = FirstIsland::Fixed;
        player->first_island_number = island_of(i).header.number;
        return i;
    }
    for (std::uint16_t i = 0; i < n; ++i) {
        if (island_of(i).header.number == player->first_island_number) {
            if (island_allowed(p, i)) {
                return i;
            }
            break;
        }
    }
    player->first_island = FirstIsland::Original;  // gone, or taken already: the search as always
    return std::nullopt;
}

std::array<std::uint32_t, 2> Engine::first_island_sizes(FirstIsland choice, std::uint32_t largest) noexcept {
    return choice == FirstIsland::LargeAtRandom ? std::array<std::uint32_t, 2>{largest, 0U}
                                                : std::array<std::uint32_t, 2>{2U, 0U};
}

bool Engine::spend_first_island(AiPlayer& p, std::uint16_t island) {
    Player* player = m_world.player(p.player);
    if (player == nullptr || player->first_island != FirstIsland::Fixed ||
        player->first_island_number != island_of(island).header.number) {
        return false;
    }
    player->first_island = FirstIsland::Original;
    return true;
}

bool Engine::room_beside(std::uint32_t free) noexcept {
    // The free land at which another city leaves room to found beside it (blocker).
    return free >= 300;
}

bool Engine::pirate_island_skipped(bool improved, bool left, bool blocked) noexcept {
    return improved && (left || blocked);
}

PlayerId Engine::blocker(const AiPlayer& p, std::uint16_t island, bool room) const {
    if (shares_island(p, island)) {
        return kNoPlayer;
    }
    // The owner of another city on the island that leaves no room to found beside it (leaves_room),
    // or kNoPlayer. Open1602: an island an improved computer chose as contested (island_contested:
    // a small rival's city beside a free vein) is landed on by the same rule it was chosen by, so
    // the room is all that counts there; before, the ship turned back at every such island and the
    // search sent it to the same one again (feedback 16, K2).
    const bool contested = rivals() && island_contested(p, island);
    for (const City& c : m_world.cities()) {
        if (c.island != island || c.owner == p.player) {
            continue;
        }
        const Player* o = m_world.player(c.owner);
        if (o != nullptr && m_world.behaviour(*o) == FactionBehaviour::Natives && island_size(island) >= 4) {
            continue;
        }
        // The original's computers keep off the largest islands where another computer has a
        // city, though not where a human has one; improved, a computer's city counts as a human's.
        const bool human = o != nullptr && o->role == PlayerRole::Human;
        const bool populated = has_population(c, 0, 50);
        const bool kept_off = classic() && !human && island_size(island) > 3;
        const bool leaves = leaves_room(kept_off, contested, view(p).seen_city_count(c.owner) < 2, room, populated);
        if (logging() && leaves != leaves_room(kept_off, contested, own_city_count(c.owner) < 2, room, populated)) {
            log_seen_cities(p, c.owner, island, leaves ? "lands beside" : "turns back from");
        }
        if (!leaves) {
            return c.owner;
        }
    }
    return kNoPlayer;
}

bool Engine::leaves_room(bool kept_off, bool contested, bool small_owner, bool room, bool populated) noexcept {
    return !kept_off && room && (contested || (!small_owner && !populated));
}

bool Engine::left_lately(AiPlayer& p, std::uint16_t island) {
    // Open1602: an island an improved computer gave a city up on is passed over for 45 minutes;
    // before, it founded there again at once and gave the city up again.
    // A computer without a city founds where it can.
    return home_city(p) != nullptr && left_recently(p, island);
}

bool Engine::left_recently(AiPlayer& p, std::uint16_t island) {
    std::erase_if(p.left_islands, [&](const auto& e) { return now_ms() - e.second >= kLeftIslandMs; });
    return std::any_of(p.left_islands.begin(), p.left_islands.end(), [&](const auto& e) { return e.first == island; });
}

bool Engine::knows_island(const AiPlayer& p, std::uint16_t island) const {
    // The original's computers know every island; an improved one those its ships discovered or
    // explored (the setting that shows every island's resources explores them all from the start).
    if (!rivals() || island_of(island).discovered_by(p.player) || island_of(island).explored_by(p.player)) {
        return true;
    }
    return std::any_of(m_world.cities().begin(), m_world.cities().end(),
                       [&](const City& c) { return c.island == island && c.owner == p.player; });
}

bool Engine::knows_crops(const AiPlayer& p, std::uint16_t island) const {
    // An improved computer knows the crops of an island it explored or has a city on.
    if (!rivals() || island_of(island).explored_by(p.player)) {
        return true;
    }
    return std::any_of(m_world.cities().begin(), m_world.cities().end(),
                       [&](const City& c) { return c.island == island && c.owner == p.player; });
}

Ship* Engine::explorer(AiPlayer& p) {
    // The ship of the settlement, or the first of the computer's, which becomes it.
    if (Ship* s = settle_ship(p)) {
        return s;
    }
    const std::vector<Ship*> ships = own_ships(p);
    if (ships.empty()) {
        return nullptr;
    }
    p.settle.ship = ships.front()->id;
    return ships.front();
}

bool Engine::exploring(AiPlayer& p) {
    // The search waits while the settlement's ship sails or explores. A ship that stopped in the
    // rectangle of an island it may settle and has not explored explores it.
    Ship* ship = settle_ship(p);
    if (ship == nullptr) {
        return false;
    }
    if (ship_moving(*ship) || ship->explore_steps != 0) {
        return true;
    }
    for (std::size_t i = 0; i < m_world.islands().size(); ++i) {
        const WorldIsland& isl = m_world.islands()[i];
        if (ship->x >= isl.x && ship->x < isl.x + isl.map.width() && ship->y >= isl.y &&
            ship->y < isl.y + isl.map.height()) {
            if (isl.explored_by(p.player) || !island_allowed(p, static_cast<std::uint16_t>(i))) {
                return false;
            }
            ExploreOrder order;
            order.player = p.player;
            order.ship = ship->id;
            return execute(order).accepted;
        }
    }
    return false;
}

bool Engine::colony_reachable(AiPlayer& p, std::uint8_t crop) {
    // Open1602 (D2): whether pick_island's search can end in a colony for `crop`: an island it takes
    // at the least free land it asks for, or one explore_next still sails to. On main the plan
    // picked a crop the search then found no island for, and the ship was called home, loaded and
    // unloaded every 15 minutes (0.27 times a player-hour, 52% of x3's loads).
    const bool for_goal = crop != 0 && crop == goal_crop(p);
    const std::size_t n = m_world.islands().size();  // ai-view: Regel: the islands on the map
    for (std::size_t k = 0; k < n; ++k) {
        const auto i = static_cast<std::uint16_t>(k);
        if (colony_island(p, i, crop, kColonyFloor, for_goal) || (rivals() && explore_candidate(p, i, crop))) {
            return true;
        }
    }
    return false;
}

bool Engine::explore_candidate(const AiPlayer& p, std::uint16_t island, std::uint8_t crop) const {
    // explore_next's test of one island, also asked by the colony plan (colony_reachable).
    const bool unknown = !knows_island(p, island) || (crop != 0 && !knows_crops(p, island));
    // Its shape is on the map; who lives there only once it is discovered.
    // A small island only while gold is sought (gold_islet), with a city to found a colony from.
    const bool small_ok = !classic() && p.cities >= 1 && crop == ware::kGold;
    return unknown && (island_size(island) >= colony_size_class(p.cities) || small_ok) &&
           !(knows_island(p, island) && !island_allowed(p, island));
}

bool Engine::explore_next(AiPlayer& p) {
    // The nearest island the computer does not know (looking for a crop: also one it knows but has
    // not explored) that could take a city: the ship sails into its rectangle, which discovers it.
    Ship* ship = explorer(p);
    if (ship == nullptr) {
        return false;
    }
    // The Industrialist's first ship also looks closer at an island it has only seen: its quarry and
    // ore decide too (first_site_order).
    const std::uint8_t crop = timber_trip(p) ? std::uint8_t{0} : scouts_first_site(p) ? kAnyCrop : p.settle.crop;
    std::int64_t best = -1;
    Target goal;
    for (std::size_t i = 0; i < m_world.islands().size(); ++i) {
        const auto island = static_cast<std::uint16_t>(i);
        if (!explore_candidate(p, island, crop) || (timber_trip(p) && !timber_near(p, island))) {
            continue;
        }
        rim_goal(*ship, island, best, goal);
    }
    if (best < 0) {
        return false;
    }
    ShipOrder order;
    order.player = p.player;
    order.ship = ship->id;
    order.target = goal;
    return execute(order).accepted;
}

bool Engine::rim_goal(const Ship& ship, std::uint16_t island, std::int64_t& best, Target& goal) const {
    const SeaMap& sea = m_sim.fleet().sea();
    const WorldIsland& isl = island_of(island);
    const auto x0 = static_cast<std::int32_t>(isl.x);
    const auto y0 = static_cast<std::int32_t>(isl.y);
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    bool found = false;
    for (std::int32_t y = y0; y < y0 + h; ++y) {
        // Only the rim of the rectangle, where the sea comes in.
        const bool whole_row = y == y0 || y == y0 + h - 1;
        for (std::int32_t x = x0; x < x0 + w; x += whole_row ? 1 : std::max(w - 1, 1)) {
            if (!sea.sailable(x, y)) {
                continue;
            }
            const std::int64_t dx = x - static_cast<std::int64_t>(ship.x);
            const std::int64_t dy = y - static_cast<std::int64_t>(ship.y);
            const std::int64_t d = dx * dx + dy * dy;
            if (best < 0 || d < best) {
                best = d;
                goal = Target::position(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
                found = true;
            }
        }
    }
    return found;
}

// ---------------------------------------------------------------------------------------------
// Task 2: free land

void Engine::task_settle_area(AiPlayer& p) {
    pop(p);
    Settlement& s = p.settle;
    s.regions.clear();
    if (s.island < 0 || static_cast<std::size_t>(s.island) >= m_world.islands().size()) {
        return;
    }
    const AreaScan& scan = area_scan(static_cast<std::uint16_t>(s.island));
    s.regions = scan.regions;
    // The island the scenario chose takes a city with the least free land any search ends with.
    const bool chosen = spend_first_island(p, static_cast<std::uint16_t>(s.island));
    const bool islet = gold_islet(p, static_cast<std::uint16_t>(s.island));
    // A gold islet takes a city with any free block of the scan.
    if (islet                            ? scan.total > 0
        : ranks_first_site(p) && !chosen ? first_site_room(static_cast<std::uint16_t>(s.island), s.need)
                                         : scan.total >= (chosen ? s.floor : s.need)) {
        push(p, kSettleSite, true);
    }
}

const Engine::AreaScan& Engine::area_scan(std::uint16_t island) {
    // The scan depends on the island's tiles only: kept while none of them changed (TB-13).
    if (m_area_scans.size() < m_world.islands().size()) {
        m_area_scans.resize(m_world.islands().size());
    }
    AreaScan& scan = m_area_scans[island];
    if (const std::uint64_t revision = island_revision(island); scan.revision != revision) {
        scan_area(island, scan);
        scan.revision = revision;
    }
    return scan;
}

void Engine::scan_area(std::uint16_t island, AreaScan& out) const {
    out.regions.clear();
    out.beach.clear();
    const IslandMap& map = island_of(island).map;
    const auto w = static_cast<std::int32_t>(map.width());
    const auto h = static_cast<std::int32_t>(map.height());
    std::vector<std::uint8_t> ok(std::size_t(w) * std::size_t(h), 0);
    for (std::int32_t y = 0; y < h; ++y) {
        for (std::int32_t x = 0; x < w; ++x) {
            const Tile t = tile(island, x, y);
            ok[std::size_t(y) * std::size_t(w) + std::size_t(x)] =
                t.valid() && t.city == MapCell::kNoCity && settle_ground(t.kind) ? 1 : 0;
            if (t.valid() && beach_kind(t.kind) && t.city == MapCell::kNoCity) {
                out.beach.emplace_back(x, y);
            }
        }
    }
    // Vertical runs of at least 5 free tiles, then horizontal runs of 5 among them.
    constexpr std::int32_t kRun = 5;
    std::vector<std::uint8_t> v(ok.size(), 0);
    for (std::int32_t x = 0; x < w; ++x) {
        std::int32_t start = 0;
        for (std::int32_t y = 0; y <= h; ++y) {
            const bool free = y < h && ok[std::size_t(y) * std::size_t(w) + std::size_t(x)] != 0;
            if (!free) {
                if (y - start >= kRun) {
                    for (std::int32_t k = start; k < y; ++k) {
                        v[std::size_t(k) * std::size_t(w) + std::size_t(x)] = 1;
                    }
                }
                start = y + 1;
            }
        }
    }
    std::vector<std::uint8_t> m(ok.size(), 0);
    for (std::int32_t y = 0; y < h; ++y) {
        std::int32_t start = 0;
        for (std::int32_t x = 0; x <= w; ++x) {
            const bool free = x < w && v[std::size_t(y) * std::size_t(w) + std::size_t(x)] != 0;
            if (!free) {
                if (x - start >= kRun) {
                    for (std::int32_t k = start; k < x; ++k) {
                        m[std::size_t(y) * std::size_t(w) + std::size_t(k)] = 1;
                    }
                }
                start = x + 1;
            }
        }
    }
    // Connected regions.
    std::int32_t& total = out.total;
    total = 0;
    std::vector<std::int32_t> todo;
    for (std::int32_t y = 0; y < h; ++y) {
        for (std::int32_t x = 0; x < w; ++x) {
            if (m[std::size_t(y) * std::size_t(w) + std::size_t(x)] != 1) {
                continue;
            }
            Region r{x, y, x, y, 0};
            todo.assign(1, y * w + x);
            m[std::size_t(y) * std::size_t(w) + std::size_t(x)] = 2;
            while (!todo.empty()) {
                const std::int32_t i = todo.back();
                todo.pop_back();
                const std::int32_t cx = i % w;
                const std::int32_t cy = i / w;
                ++r.area;
                r.x0 = std::min(r.x0, cx);
                r.y0 = std::min(r.y0, cy);
                r.x1 = std::max(r.x1, cx);
                r.y1 = std::max(r.y1, cy);
                constexpr std::array<std::array<std::int32_t, 2>, 4> kN{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
                for (const auto& d : kN) {
                    const std::int32_t nx = cx + d[0];
                    const std::int32_t ny = cy + d[1];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) {
                        continue;
                    }
                    std::uint8_t& c = m[std::size_t(ny) * std::size_t(w) + std::size_t(nx)];
                    if (c == 1) {
                        c = 2;
                        todo.push_back(ny * w + nx);
                    }
                }
            }
            total += r.area;
            out.regions.push_back(r);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Task 3: the Kontor site

std::uint64_t Engine::island_revision(std::uint16_t island) const {
    const IslandMap& map = island_of(island).map;
    std::uint64_t revision = 0;
    for (std::size_t b = 0; b < std::size_t{map.blocks_x()} * map.blocks_y(); ++b) {
        revision = std::max(revision, map.block_revision(b));
    }
    return revision;
}

const Engine::SiteCounts& Engine::site_counts(std::uint16_t island) {
    // The island's tiles have not changed while no block has a newer revision: the counts of the
    // last test still hold for the next region and the next computer (TB-13).
    const IslandMap& map = island_of(island).map;
    const std::uint64_t revision = island_revision(island);
    if (m_site_counts.size() < m_world.islands().size()) {
        m_site_counts.resize(m_world.islands().size());
    }
    std::optional<SiteCounts>& cached = m_site_counts[island];
    if (cached && cached->revision == revision) {
        return *cached;
    }
    const auto w = static_cast<std::int32_t>(map.width());
    const auto h = static_cast<std::int32_t>(map.height());
    cached.reset();
    cached.emplace(SiteCounts{revision,
                              AreaCount(w, h,
                                        [&](std::int32_t x, std::int32_t y) {
                                            const Tile t = tile(island, x, y);
                                            return t.valid() && t.city == MapCell::kNoCity &&
                                                   (t.ware == ware::kTree || t.ware == ware::kGrass ||
                                                    t.kind == kind::kRuin);
                                        }),
                              AreaCount(w, h,
                                        [&](std::int32_t x, std::int32_t y) {
                                            const Tile t = tile(island, x, y);
                                            return t.valid() && t.ware == ware::kTree;
                                        }),
                              AreaCount(w, h,
                                        [&](std::int32_t x, std::int32_t y) {
                                            const Tile t = tile(island, x, y);
                                            return t.valid() && t.ware == ware::kFish;
                                        }),
                              AreaCount(w, h, [&](std::int32_t x, std::int32_t y) {
                                  const Tile t = tile(island, x, y);
                                  return t.valid() && t.prod == prod::kFisher;
                              })});
    return *cached;
}

bool Engine::fisher_spot(const SiteCounts& counts, std::int32_t x, std::int32_t y) {
    // As search_fisher: more than 13 shoals within 6 tiles, no other fishing hut within 8.
    constexpr std::int32_t kFisherShoals = 13;
    return counts.fish.count(x - 6, y - 6, x + 6, y + 6) > kFisherShoals &&
           counts.fishers.count(x - 8, y - 8, x + 8, y + 8) == 0;
}

bool Engine::fisher_room(std::uint16_t island, const SiteCounts& counts, std::int32_t cx, std::int32_t cy) {
    // The hut wants the Kontor within 13 tiles and a road's end within 7; close to the Kontor,
    // where the first roads are, the city finds the site from the start.
    constexpr std::int32_t kNear = 6;
    for (const auto& [x, y] : area_scan(island).beach) {
        if (std::abs(x - cx) <= kNear && std::abs(y - cy) <= kNear && fisher_spot(counts, x, y)) {
            return true;
        }
    }
    return false;
}

void Engine::task_settle_site(AiPlayer& p) {
    pop(p);
    Settlement& s = p.settle;
    if (s.island < 0 || static_cast<std::size_t>(s.island) >= m_world.islands().size() || s.regions.empty()) {
        return;
    }
    const auto island = static_cast<std::uint16_t>(s.island);
    bool experienced = p.cities > 1;
    for (const City& c : m_world.cities()) {
        experienced = experienced || (c.owner == p.player && population(c) >= 1200);
    }
    // The largest region left; too small ends the test of this island.
    auto best_region = std::max_element(s.regions.begin(), s.regions.end(),
                                        [](const Region& a, const Region& b) { return a.area < b.area; });
    const bool islet = gold_islet(p, island);
    // A gold islet's regions all count, down to one block (a tried region keeps an area of 1).
    if (islet ? best_region->area <= 1 : best_region->area <= s.need / 4) {
        return;
    }
    const Region region = *best_region;
    best_region->area = 1;

    const WorldIsland& isl = island_of(island);
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    const SiteCounts& counts = site_counts(island);
    const AreaCount& green = counts.green;
    const AreaCount& trees = counts.trees;
    // Open1602: on an island with fish, a city's Kontor stands where at least one fishing hut finds
    // its fish, so that the new town feeds itself from the start. Where no beach of the island has
    // fish, any site will do, as in the original.
    bool fish_first = false;
    const bool timber = timber_trip(p);  // nobody eats there, but its Kontor wants a wood
    if (!classic() && !p.pirates && !timber) {
        // Every beach tile of the island is near itself.
        for (const auto& [x, y] : area_scan(island).beach) {
            if (fisher_spot(counts, x, y)) {
                fish_first = true;
                break;
            }
        }
    }
    const assets::BuildingType* kontor = by_id(p.pirates ? id::kPirateKontor : id::kKontor1);
    if (kontor == nullptr) {
        return;
    }
    // A gold islet's Kontor stands by its gold, whatever the colony was sought for.
    const bool vein = islet || (s.crop != 0 && s.crop == goal_crop(p));
    const std::uint8_t vein_ware = islet ? ware::kGold : s.crop;
    constexpr std::int32_t kVeinReach = 24;
    constexpr std::int32_t kVeinBonus = 1 << 16;
    const auto near_vein = [&](std::int32_t cx, std::int32_t cy) {
        for (const auto& d : isl.header.deposits) {
            if (d.ware == vein_ware && d.amount > 0 && tile(island, d.x, d.y).city == MapCell::kNoCity &&
                std::max(std::abs(std::int32_t{d.x} - cx), std::abs(std::int32_t{d.y} - cy)) <= kVeinReach) {
                return true;
            }
        }
        return false;
    };
    // Candidates: Kontor sites on the beach around the region (the original walks straight beach
    // runs of at least four tiles; Open1602 lets the build rules decide what stands at the coast).
    struct Best {
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::uint8_t rotation = 0;
        std::int32_t green = -1;
        bool wide = false;  // ships reach it without a channel only one tile wide (wide_sea_joined)
    } best;
    // On a giant island the computers keep apart, and each takes a good site near its ship: the best
    // of all may lie a quarter of an hour's sail away, and every ship would go there.
    const bool shared = shares_island(p, island);
    std::vector<Best> sites;
    std::vector<std::uint8_t> tried(std::size_t(w) * std::size_t(h), 0);
    // A gold islet has little land behind any beach: room for one more building of the Kontor's size.
    const std::int32_t min_depth = islet ? static_cast<std::int32_t>(std::max(kontor->size_x, kontor->size_y))
                                   : experienced || timber ? 12
                                                           : 21;
    // The free beach tiles around the region, row by row as the island's scan keeps them.
    const std::int32_t bx0 = std::max(region.x0 - 1, 0);
    const std::int32_t by0 = std::max(region.y0 - 1, 0);
    const std::int32_t bx1 = std::min(region.x1 + 1, w - 1);
    const std::int32_t by1 = std::min(region.y1 + 1, h - 1);
    // Open1602: the window used to hold only Kontors whose top left corner lies up to two tiles left
    // of and above the beach tile; improved computers also try those beside it on every side, so
    // that their Kontors may face any side of the island.
    const std::int32_t before = classic() ? 2 : static_cast<std::int32_t>(std::max(kontor->size_x, kontor->size_y));
    const std::int32_t after = classic() ? 0 : 1;
    for (const auto& [x, y] : area_scan(island).beach) {
        if (x < bx0 || x > bx1 || y < by0 || y > by1) {
            continue;
        }
        for (std::int32_t oy = y - before; oy <= y + after; ++oy) {
            for (std::int32_t ox = x - before; ox <= x + after; ++ox) {
                if (!isl.map.contains(ox, oy) || tried[std::size_t(oy) * std::size_t(w) + std::size_t(ox)] != 0) {
                    continue;
                }
                tried[std::size_t(oy) * std::size_t(w) + std::size_t(ox)] = 1;
                if (shared && crowds_neighbour(p, island, ox, oy)) {
                    continue;
                }
                BuildOrder order;
                order.player = p.player;
                order.island = island;
                order.items.push_back(BuildItem{kontor->id, ox, oy, 0, 0});
                const BuildPlan plan = plan_build(m_world, m_buildings, order);
                const PlannedBuild& item = plan.items.front();
                switch (item.refusal) {
                    case BuildRefusal::None:
                    case BuildRefusal::Money:
                    case BuildRefusal::Tools:
                    case BuildRefusal::Wood:
                    case BuildRefusal::Bricks:
                    case BuildRefusal::FoundFromShip:  // Rules::more_kontors: the settling ship founds it
                        break;
                    default:
                        continue;
                }
                // Rules::more_kontors: a further Kontor in a city of its own is no site to settle.
                if (m_world.more_kontors() && plan.city != MapCell::kNoCity && !plan.takeover) {
                    continue;
                }
                std::uint32_t fw = 0;
                std::uint32_t fh = 0;
                rotated_size(*kontor, item.rotation, fw, fh);
                std::pair<std::int32_t, std::int32_t> water{};
                if (!open_sea_ahead(island, item.x, item.y, fw, fh, item.rotation, &water)) {
                    continue;  // e.g. the shore of a lake inside the island
                }
                // Open1602 (feedback 22): a Kontor in a bay that ships reach only through a channel
                // one tile wide comes after every other site. Its ships and the traders' wait on each
                // other there, and the city starves of its trade (a computer at 243 inhabitants
                // after 19 hours). Only where nothing else is left, as behind a spit (V1).
                const bool wide =
                    !classic() &&
                    wide_sea_joined(island)[static_cast<std::size_t>(water.second) * static_cast<std::size_t>(w) +
                                            static_cast<std::size_t>(water.first)] != 0;
                // Land behind the Kontor, away from the water side.
                const std::uint8_t inland = static_cast<std::uint8_t>((item.rotation + 2U) & 3U);
                const std::int32_t cx = item.x + static_cast<std::int32_t>(fw) / 2;
                const std::int32_t cy = item.y + static_cast<std::int32_t>(fh) / 2;
                std::int32_t sx = cx;
                std::int32_t sy = cy;
                switch (inland) {
                    case 0:
                        sx = item.x + static_cast<std::int32_t>(fw);
                        break;
                    case 1:
                        sy = item.y + static_cast<std::int32_t>(fh);
                        break;
                    case 2:
                        sx = item.x - 1;
                        break;
                    default:
                        sy = item.y - 1;
                        break;
                }
                const std::int32_t depth = free_run(island, MapCell::kNoCity, sx, sy, inland);
                if (depth <= min_depth) {
                    continue;
                }
                if ((!experienced || timber) && !islet && trees.count(cx - 12, cy - 12, cx + 12, cy + 12) <= 60) {
                    continue;
                }
                if (fish_first && !islet && !fisher_room(island, counts, cx, cy)) {
                    continue;
                }
                std::int32_t g = green.count(cx - 32, cy - 32, cx + 32, cy + 32);
                // Open1602: a colony for ore or gold stands by a free vein, so that its market can
                // take the mountain in.
                if (vein && near_vein(cx, cy)) {
                    g += kVeinBonus;
                }
                if (shared) {
                    sites.push_back({item.x, item.y, item.rotation, g, wide});
                }
                if (wide != best.wide ? wide : g > best.green) {
                    best = {item.x, item.y, item.rotation, g, wide};
                }
            }
        }
    }
    if (best.green < 0) {
        push(p, kSettleSite, true);  // the next region
        return;
    }
    Ship* ship = settle_ship(p);
    if (ship == nullptr) {
        std::vector<Ship*> ships = own_ships(p);
        if (ships.empty()) {
            return;
        }
        ship = ships.front();
        s.ship = ship->id;
    }
    // Good is a site with the green land around it that the search asks of a first island, by a vein
    // where the best one is.
    const std::int32_t enough = std::min(best.green, best.green >= kVeinBonus ? kVeinBonus + kColonyNeed : kColonyNeed);
    std::int64_t nearest = std::numeric_limits<std::int64_t>::max();
    for (const Best& site : sites) {
        const std::int64_t dx = std::int64_t{isl.x} + site.x - ship->x;
        const std::int64_t dy = std::int64_t{isl.y} + site.y - ship->y;
        if (site.wide == best.wide && site.green >= enough && dx * dx + dy * dy < nearest) {
            nearest = dx * dx + dy * dy;
            s.site_x = site.x;
            s.site_y = site.y;
            s.site_rotation = site.rotation;
        }
    }
    if (sites.empty()) {
        s.site_x = best.x;
        s.site_y = best.y;
        s.site_rotation = best.rotation;
    }
    // Open1602: only the goods of its first city are a gift, as nothing else gives a computer its
    // start; a colony gets what its ship took aboard at home. A timber outpost lives on what the home
    // city gave it, with gifts too.
    if (!timber && (gifts() || p.pirates || own_city_count(p.player) == 0)) {
        free_colony_cargo(p, *ship, !p.pirates);
    }
    ShipOrder order;
    order.player = p.player;
    order.ship = ship->id;
    order.target = water_near(island, s.site_x, s.site_y);
    execute(order);
    s.retries = kLandRetries;
    s.sailing = true;
}

void Engine::free_colony_cargo(AiPlayer& p, Ship& ship, bool computer) {
    // The AI's founding goods come from nowhere (the original sends them as raw cargo
    // messages). Wood and tools up to 50 t; computers food up to 15 t and bricks 20 t if neither
    // food nor bricks are aboard, pirates food 15 t and bricks up to 20 t.
    (void)p;
    const auto& m = m_buildings.materials();
    const std::uint8_t food = m_buildings.food_ware();
    std::size_t usable = 0;
    for (const CargoSlot& c : ship.cargo) {
        if (c.ware == 0 || c.ware == m.wood || c.ware == m.tools || c.ware == food || c.ware == m.bricks) {
            ++usable;
        }
    }
    if (usable < 2) {
        return;
    }
    const auto top_up = [&](std::uint8_t w, std::uint32_t target) {
        std::uint32_t have = ship.load(w);
        for (CargoSlot& c : ship.cargo) {
            if (have >= target) {
                return;
            }
            if (c.ware == w || c.ware == 0) {
                const std::uint32_t room = kHoldCapacity - std::min(c.amount, kHoldCapacity);
                const std::uint32_t add = std::min(room, target - have);
                if (add != 0) {
                    c.ware = w;
                    c.amount += add;
                    have += add;
                }
            }
        }
    };
    const bool food_or_bricks = ship.load(food) != 0 || ship.load(m.bricks) != 0;
    top_up(m.wood, 50 * kTon);
    top_up(m.tools, 50 * kTon);
    if (computer) {
        top_up(food, 15 * kTon);
        if (!food_or_bricks) {
            top_up(m.bricks, 20 * kTon);
        }
    } else {
        top_up(food, 15 * kTon);
        top_up(m.bricks, 20 * kTon);
    }
}

bool Engine::open_sea_ahead(std::uint16_t island, std::int32_t x, std::int32_t y, std::uint32_t width,
                            std::uint32_t height, std::uint8_t rotation,
                            std::pair<std::int32_t, std::int32_t>* first_water) const {
    // From the beach of a candidate, every tile towards the water out to the edge of
    // the island's rectangle must be sea, so that a ship can reach the site from outside. Without
    // it the computer can pick the shore of a lake inside the island, which its ship never
    // reaches. Open1602 starts at the Kontor's water side and allows a few tiles of beach or surf
    // before the water (the original skips two or three tiles).
    constexpr std::int32_t kShore = 3;
    constexpr std::array<std::array<std::int32_t, 2>, 4> kSeaward{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}};
    const WorldIsland& isl = island_of(island);
    const SeaMap& sea = m_sim.fleet().sea();
    const auto& d = kSeaward[rotation & 3U];
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    // The middle of the Kontor's water side, one tile out.
    std::int32_t tx = d[0] > 0   ? x + static_cast<std::int32_t>(width)
                      : d[0] < 0 ? x - 1
                                 : x + static_cast<std::int32_t>(width) / 2;
    std::int32_t ty = d[1] > 0   ? y + static_cast<std::int32_t>(height)
                      : d[1] < 0 ? y - 1
                                 : y + static_cast<std::int32_t>(height) / 2;
    bool water = false;
    std::int32_t shore = 0;
    std::int32_t fx = 0;  // the first water ahead
    std::int32_t fy = 0;
    for (; tx >= 0 && ty >= 0 && tx < w && ty < h; tx += d[0], ty += d[1]) {
        if (sea.sailable(static_cast<std::int32_t>(isl.x) + tx, static_cast<std::int32_t>(isl.y) + ty)) {
            if (!water) {
                fx = tx;
                fy = ty;
                if (first_water != nullptr) {
                    *first_water = {fx, fy};
                }
            }
            water = true;
        } else if (water) {
            // Open1602 (feedback 18, V1): land ahead in the island's rectangle (a ring of islets, a
            // lagoon, a bay behind a spit) does not shut the site off where its water still joins
            // the open sea; an improved computer never settled the island inside such a ring.
            return !classic() && open_sea_joined(island)[static_cast<std::size_t>(fy) * static_cast<std::size_t>(w) +
                                                         static_cast<std::size_t>(fx)] != 0;
        } else if (++shore > kShore) {
            return false;
        }
    }
    return water;
}

const std::vector<std::uint8_t>& Engine::open_sea_joined(std::uint16_t island) const {
    // The water tiles of the island's rectangle a ship reaches from outside it, by tile index:
    // flooded over the sailable tiles from those along the rectangle's edge that border the water
    // beyond it. Kept while the water stays the same.
    OpenSea& kept = m_open_sea[island];
    const std::uint64_t revision = m_sim.fleet().sea().revision();
    if (kept.revision == revision) {
        return kept.tiles;
    }
    const WorldIsland& isl = island_of(island);
    const SeaMap& sea = m_sim.fleet().sea();
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    const auto ox = static_cast<std::int32_t>(isl.x);
    const auto oy = static_cast<std::int32_t>(isl.y);
    std::vector<std::uint8_t>& out = kept.tiles;
    out.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
    const auto at = [w](std::int32_t x, std::int32_t y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
    };
    std::vector<std::pair<std::int32_t, std::int32_t>> open;
    const auto seed = [&](std::int32_t x, std::int32_t y, std::int32_t bx, std::int32_t by) {
        if (sea.sailable(ox + x, oy + y) && sea.sailable(ox + bx, oy + by) && out[at(x, y)] == 0) {
            out[at(x, y)] = 1;
            open.emplace_back(x, y);
        }
    };
    for (std::int32_t x = 0; x < w; ++x) {
        seed(x, 0, x, -1);
        seed(x, h - 1, x, h);
    }
    for (std::int32_t y = 0; y < h; ++y) {
        seed(0, y, -1, y);
        seed(w - 1, y, w, y);
    }
    constexpr std::array<std::array<std::int32_t, 2>, 4> kSteps{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}};
    while (!open.empty()) {
        const auto [x, y] = open.back();
        open.pop_back();
        for (const auto& [dx, dy] : kSteps) {
            const std::int32_t nx = x + dx;
            const std::int32_t ny = y + dy;
            if (nx >= 0 && ny >= 0 && nx < w && ny < h && out[at(nx, ny)] == 0 && sea.sailable(ox + nx, oy + ny)) {
                out[at(nx, ny)] = 1;
                open.emplace_back(nx, ny);
            }
        }
    }
    kept.revision = revision;
    return out;
}

const std::vector<std::uint8_t>& Engine::wide_sea_joined(std::uint16_t island) const {
    // Open1602 (feedback 22): the water tiles of the island's rectangle a ship reaches from outside
    // it without passing a channel one tile wide, by tile index: flooded over squares of two by two
    // sailable tiles from those that reach beyond the rectangle; a tile of a square reached is
    // reached. Kept while the water stays the same.
    OpenSea& kept = m_wide_sea[island];
    const std::uint64_t revision = m_sim.fleet().sea().revision();
    if (kept.revision == revision) {
        return kept.tiles;
    }
    const WorldIsland& isl = island_of(island);
    const SeaMap& sea = m_sim.fleet().sea();
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    const auto ox = static_cast<std::int32_t>(isl.x);
    const auto oy = static_cast<std::int32_t>(isl.y);
    // A square by its upper left tile, from one tile left of and above the rectangle on.
    const auto square = [w](std::int32_t x, std::int32_t y) {
        return static_cast<std::size_t>(y + 1) * static_cast<std::size_t>(w + 1) + static_cast<std::size_t>(x + 1);
    };
    const auto open_square = [&](std::int32_t x, std::int32_t y) {
        return sea.sailable(ox + x, oy + y) && sea.sailable(ox + x + 1, oy + y) && sea.sailable(ox + x, oy + y + 1) &&
               sea.sailable(ox + x + 1, oy + y + 1);
    };
    std::vector<std::uint8_t> reached(static_cast<std::size_t>(w + 1) * static_cast<std::size_t>(h + 1), 0);
    std::vector<std::pair<std::int32_t, std::int32_t>> open;
    for (std::int32_t y = -1; y < h; ++y) {
        for (std::int32_t x = -1; x < w; ++x) {
            if ((x == -1 || y == -1 || x == w - 1 || y == h - 1) && open_square(x, y)) {
                reached[square(x, y)] = 1;
                open.emplace_back(x, y);
            }
        }
    }
    constexpr std::array<std::array<std::int32_t, 2>, 4> kSteps{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}};
    while (!open.empty()) {
        const auto [x, y] = open.back();
        open.pop_back();
        for (const auto& [dx, dy] : kSteps) {
            const std::int32_t nx = x + dx;
            const std::int32_t ny = y + dy;
            if (nx >= -1 && ny >= -1 && nx < w && ny < h && reached[square(nx, ny)] == 0 && open_square(nx, ny)) {
                reached[square(nx, ny)] = 1;
                open.emplace_back(nx, ny);
            }
        }
    }
    std::vector<std::uint8_t>& out = kept.tiles;
    out.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
    for (std::int32_t y = 0; y < h; ++y) {
        for (std::int32_t x = 0; x < w; ++x) {
            // The squares that hold the tile: those whose upper left tile is it or one left of or above it.
            if (reached[square(x, y)] != 0 || reached[square(x - 1, y)] != 0 || reached[square(x, y - 1)] != 0 ||
                reached[square(x - 1, y - 1)] != 0) {
                out[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)] = 1;
            }
        }
    }
    kept.revision = revision;
    return out;
}

Target Engine::water_near(std::uint16_t island, std::int32_t x, std::int32_t y) const {
    // The original sails to the beach tile; Open1602 picks the open water nearest to it, so the
    // course can be planned.
    const WorldIsland& isl = island_of(island);
    const std::int32_t wx = static_cast<std::int32_t>(isl.x) + x;
    const std::int32_t wy = static_cast<std::int32_t>(isl.y) + y;
    const SeaMap& sea = m_sim.fleet().sea();
    for (std::int32_t r = 0; r <= 10; ++r) {
        std::int32_t best = -1;
        std::int32_t bx = 0;
        std::int32_t by = 0;
        for (std::int32_t dy = -r; dy <= r; ++dy) {
            for (std::int32_t dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dy)) != r || !sea.sailable(wx + dx, wy + dy)) {
                    continue;
                }
                const std::int32_t d = dx * dx + dy * dy;
                if (best < 0 || d < best) {
                    best = d;
                    bx = wx + dx;
                    by = wy + dy;
                }
            }
        }
        if (best >= 0) {
            return Target::position(static_cast<std::uint32_t>(bx), static_cast<std::uint32_t>(by));
        }
    }
    return Target::position(static_cast<std::uint32_t>(wx), static_cast<std::uint32_t>(wy));
}

// ---------------------------------------------------------------------------------------------
// Task 4: landing and founding

namespace {

// The ship lacks goods for the Kontor; gold comes in with time.
bool lacks_materials(BuildRefusal r) {
    return r == BuildRefusal::Tools || r == BuildRefusal::Wood || r == BuildRefusal::Bricks;
}

}  // namespace

void Engine::task_settle_land(AiPlayer& p) {
    Settlement& s = p.settle;
    Ship* ship = settle_ship(p);
    if (ship == nullptr || s.island < 0 || static_cast<std::size_t>(s.island) >= m_world.islands().size()) {
        pop(p);
        end_settlement(p);
        return;
    }
    pop(p);
    if (ship_moving(*ship)) {
        s.sailing = true;  // the root task comes back when the ship has stopped
        return;
    }
    s.sailing = false;
    const auto island = static_cast<std::uint16_t>(s.island);
    const WorldIsland& isl = island_of(island);
    const std::uint32_t free = free_land(island, MapCell::kNoCity, nullptr);
    if (!p.pirates && p.cities == 0 && free <= 600) {
        return;  // the search goes on with the next island
    }
    // Other cities on the island must leave room (blocker).
    if (const PlayerId owner = blocker(p, island, room_beside(free)); owner != kNoPlayer) {
        if (rivals()) {
            // Passed over like an island it gave a city up on (left_lately), so the search does
            // not send the ship straight back.
            log(p, "turns back from island %u: player %u's city leaves no room", island, owner);
            p.left_islands.emplace_back(island, std::max<std::uint64_t>(now_ms(), 1));
        }
        return;
    }
    if (shares_island(p, island) && crowds_neighbour(p, island, s.site_x, s.site_y)) {
        log(p, "island %u: another city stands by the site now, looks for the next site", island);
        push(p, kSettleArea, true);  // each time past one more city, so it ends
        return;
    }
    const std::int32_t tx = static_cast<std::int32_t>(isl.x) + s.site_x;
    const std::int32_t ty = static_cast<std::int32_t>(isl.y) + s.site_y;
    if (!in_circle(static_cast<std::int32_t>(ship->x) - tx, static_cast<std::int32_t>(ship->y) - ty, kLandRange)) {
        if (s.retries > 0) {
            --s.retries;
            ShipOrder order;
            order.player = p.player;
            order.ship = ship->id;
            order.target = water_near(island, s.site_x, s.site_y);
            execute(order);
            s.sailing = true;
            return;
        }
        site_unreachable(p);
        return;
    }
    // The measurement's counterfactual once more, where the island was chosen before it held (a
    // city of its own grew beside it on the way): logged, so that the probe counts what leaks.
    if (raw_colony_forbidden(p, island)) {
        log(p, "measurement: no raw-material colony on island %u", island);
        end_settlement(p);
        return;
    }
    Player& pl = player(p);
    if (gifts() && pl.money < cheats().founding_below) {
        pl.money =
            money_plus(pl.money, std::int64_t{cheats().founding_money});  // the original's founding money (cheat)
    }
    BuildOrder order;
    order.player = p.player;
    order.island = island;
    order.ship = ship->id;
    order.items.push_back(
        BuildItem{p.pirates ? id::kPirateKontor : id::kKontor1, s.site_x, s.site_y, s.site_rotation, 0});
    const bool contested = !island_allowed(p, island);
    const CommandResult result = execute(order);
    log(p, "found a city on island %u at %d,%d%s: %s", island, s.site_x, s.site_y, contested ? " (contested)" : "",
        result.build && result.build->placed != 0
            ? "built"
            : (result.build ? refusal_name(result.build->items.front().refusal) : "?"));
    if (!result.build || result.build->placed == 0) {
        // Open1602: pirates took the load on the way. No other site helps: the ship went from island
        // to island with what was left for up to 44 minutes. It takes that home, and a new plan follows.
        if (rivals() && home_city(p) != nullptr && result.build &&
            lacks_materials(result.build->items.front().refusal)) {
            log(p, "colony ship %u: lost its founding goods, goes home", ship->id);
            return_colony_cargo(p);
            end_settlement(p);
            s.previous_crop = 0;  // the crop is as good as before
            return;
        }
        push(p, kSettleSite, true);
        return;
    }
    const PlannedBuild& built = result.build->items.front();
    const Tile t = tile(island, built.x, built.y);
    City* c = t.city != MapCell::kNoCity ? city(island, t.city) : nullptr;
    if (c == nullptr || c->owner != p.player) {
        end_settlement(p);
        return;
    }
    if (logging()) {
        const City* home = p.home_valid ? city(p.home_island, p.home_city) : nullptr;
        log_decision(p, "found", s.crop, island, c->index, logged_commitment(p, s.crop), 0, 0, home);
        // P2.8: the colony plan it was founded from, by the plan decision's id (its game time); 0 for none.
        log(p, "found from plan %llu crop %u", static_cast<unsigned long long>(s.plan_ms), unsigned{s.plan_crop});
    }
    p.has_city = true;
    p.island = island;
    p.city = c->index;
    p.has_plan = true;
    ++p.cities;
    for (std::size_t i = 0; i < m_world.cities().size(); ++i) {
        if (&m_world.cities()[i] == c) {
            p.city_cursor = static_cast<std::uint32_t>(i);
        }
    }
    CityPlan& r = plan_of(p, island, c->index);
    r = CityPlan{};
    r.island = island;
    r.city = c->index;
    r.stage_ms = now_ms();
    if (timber_trip(p)) {
        r.stage = stage::kTimber;
    }
    r.land = free_land(island, c->index, &r.land_percent);
    unload_at(*c, *ship, false, false);
    if (gifts()) {
        add_goods(*c, m_buildings.materials().bricks,
                  cheats().founding_bricks * kStockUnitsPerTon);  // free bricks after founding
    }
    if (logging() && rivals() && !p.pirates) {
        log_founded_value(p, *c, r);  // with the ship's load in the colony's stock
    }
    s.failed = false;
    p.budget = 14;
    if (!p.home_valid) {
        p.home_valid = true;
        p.home_island = island;
        p.home_city = c->index;
    }
    push(p, kSurvey, true);
    push(p, kLayout, true);
    end_settlement(p);
}

void Engine::log_founded_value(const AiPlayer& p, const City& c, const CityPlan& r) const {
    // P2.8: the colony's value at its founding, its island and land now known: a raw-material colony
    // (becomes_colony) with the upkeep of its planned build-out minute by minute; a settlement grows
    // houses and pays taxes, which the virtual colony does not yet project.
    // shortcut: the build-out follows today's stage orders, so the value predicts today's build
    // behaviour; upgrade in Phase 3, where builds follow value() and the colony takes P3's planned path.
    // shortcut: valued at the founding, after the island is chosen, so it steers nothing yet; upgrade
    // with the behaviour step, where colony_rank or the founding check values each candidate island
    // (colony_buildout on a plan of its own, with the land and fertility the player sees there).
    const City* home = p.home_valid ? city(p.home_island, p.home_city) : nullptr;
    const std::uint8_t crop = p.settle.crop;
    if (home == nullptr || crop == kAnyCrop || crop == 0) {
        return;
    }
    const LogOnly caches(*this);
    const bool colony = becomes_colony(p, &c, r.land, building_count(c));
    if (!colony) {
        log(p, "value found city %u/%u kind settlement land %u", unsigned{c.island}, unsigned{c.index}, r.land);
        return;
    }
    const RawColonyValue v = raw_colony_value(p, *home, crop, c.island, r, c.goods);
    std::string list;
    for (const ColonyBuild& b : v.builds) {
        list += " " + std::to_string(b.minute) + ":" + std::to_string(b.type->id);
    }
    log(p, "value found city %u/%u kind colony land %u builds%s spent %lld upkeep %lld", unsigned{c.island},
        unsigned{c.index}, r.land, list.c_str(), static_cast<long long>(v.spent),
        static_cast<long long>(v.upkeep.by_minute.empty() ? v.upkeep.colony : v.upkeep.by_minute.back()));
    Commitment commit = logged_commitment(p, crop);
    const ColonyBundle bundle = colony_bundle(*home, crop, commit);
    const Inflow ship[] = {bundle.inflow};
    const Sheet::Producer* const shop[] = {bundle.workshop};
    log_value(p, "colony found", *home, ship, commit, nullptr, {},
              bundle.workshop != nullptr ? std::span<const Sheet::Producer* const>{shop}
                                         : std::span<const Sheet::Producer* const>{},
              &v.upkeep);
}

Engine::RawColonyValue Engine::raw_colony_value(const AiPlayer& p, const City& home, std::uint8_t crop,
                                                std::uint16_t island, const CityPlan& r,
                                                std::vector<std::uint32_t> stock) const {
    RawColonyValue out;
    Commitment commit = logged_commitment(p, crop);
    const ColonyBundle bundle = colony_bundle(home, crop, commit);
    std::int64_t kontor = 0;
    if (const assets::BuildingType* b = by_id(id::kontor(1)); b != nullptr) {
        kontor = b->running_cost;
    }
    const std::uint32_t horizon = m_world.balance().ai_budget_horizon_minutes;
    out.builds = colony_buildout(p, island, r, std::move(stock), horizon);
    out.upkeep.by_minute.assign(horizon, kontor);
    for (const ColonyBuild& b : out.builds) {
        for (std::uint32_t m = b.minute; m <= horizon; ++m) {
            out.upkeep.by_minute[m - 1] += b.type->running_cost;
        }
        out.spent += b.type->build_cost.money;
    }
    if (bundle.workshop != nullptr) {
        out.upkeep.workshop = bundle.workshop->running_cost;
        out.upkeep.workshop_from = bundle.inflow.from;
    }
    const Inflow ship[] = {bundle.inflow};
    const Sheet::Producer* const shop[] = {bundle.workshop};
    const std::span<const Sheet::Producer* const> planned = bundle.workshop != nullptr
                                                                ? std::span<const Sheet::Producer* const>{shop}
                                                                : std::span<const Sheet::Producer* const>{};
    const ActionValue v =
        action_value(project_city(p, home, horizon, ship, planned), project_city(p, home, horizon), commit);
    out.value = with_upkeep(v, commit.upkeep, out.upkeep);
    out.cost = commit.cost + out.spent;
    return out;
}

Engine::HomeBuildValue Engine::best_home_build(const AiPlayer& p) const {
    const std::uint32_t horizon = m_world.balance().ai_budget_horizon_minutes;
    const std::uint64_t now = now_ms();
    HomeBuildValue best;
    if (p.player < m_home_builds.size()) {
        for (const HomeBuildValue& h : m_home_builds[p.player]) {
            const bool recent = now - h.ms <= std::uint64_t{horizon} * kGoodsMinuteMs;
            // h.gold / h.cost above best.gold / best.cost
            if (recent && h.cost > 0 && h.gold > 0 && (best.cost == 0 || h.gold * best.cost > best.gold * h.cost)) {
                best = h;
            }
        }
    }
    return best;
}

void Engine::log_colony_rates(const AiPlayer& p, std::span<const std::uint8_t> crops) {
    // P2.9, only the log: the patience rule on each candidate. A raw-material colony is
    // worth founding when its gold at the budget's horizon is above zero and, per gold of its cost,
    // above the best home build's planned within that horizon; past the horizon the projection is
    // not validated, so nothing is extended. Idle gold earns nothing: with no home build or none that
    // pays, the bar is zero.
    // shortcut: value() counts gold only, so a colony whose good opens a class (need crop) or feeds a
    // chain (ore) shows its taxes but not the class it opens; upgrade when value() weighs a class's
    // rise. The founding ship's load as the stock, without food (colony_load).
    const City* home = p.home_valid ? city(p.home_island, p.home_city) : nullptr;
    if (!logging() || home == nullptr || home->owner != p.player) {
        return;
    }
    const LogOnly caches(*this);
    const std::uint32_t horizon = m_world.balance().ai_budget_horizon_minutes;
    const HomeBuildValue best = best_home_build(p);
    const std::vector<LuxuryCrop> luxuries = luxury_crops(p);
    const auto& m = m_buildings.materials();
    for (const std::uint8_t crop : crops) {
        const std::uint8_t c = crop == kAnyCrop ? std::uint8_t{0} : crop;
        const bool need = std::ranges::any_of(luxuries, [&](const LuxuryCrop& l) { return l.field == c; });
        const std::optional<std::uint16_t> island = colony_island(p, *home, crop);
        if (!island) {
            log(p, "colony rate crop %u need %d no island", unsigned{crop}, need ? 1 : 0);
            continue;
        }
        CityPlan r;
        r.island = *island;
        r.land = free_land(*island, MapCell::kNoCity, &r.land_percent);
        if (!becomes_colony(p, nullptr, r.land, 0)) {
            log(p, "colony rate crop %u need %d island %u kind settlement land %u", unsigned{crop}, need ? 1 : 0,
                unsigned{*island}, r.land);
            continue;
        }
        std::vector<std::uint32_t> stock(
            std::max<std::size_t>({std::size_t{m.wood}, std::size_t{m.tools}, std::size_t{m.bricks}}) + 1, 0);
        const std::uint32_t load = colony_full_load();
        stock[m.wood] = load;
        stock[m.tools] = load;
        stock[m.bricks] = load;
        const RawColonyValue v = raw_colony_value(p, *home, c, *island, r, std::move(stock));
        const std::int64_t gold =
            v.value.gold.empty() ? 0 : v.value.gold[std::min<std::size_t>(horizon, v.value.gold.size() - 1)];
        const char* verdict = patience_name(patience(gold, v.cost, best.gold, best.cost));
        log(p,
            "colony rate crop %u need %d island %u kind colony land %u colony %lld/%lld home %lld/%lld at %u verdict "
            "%s",
            unsigned{crop}, need ? 1 : 0, unsigned{*island}, r.land, static_cast<long long>(gold),
            static_cast<long long>(v.cost), static_cast<long long>(best.gold), static_cast<long long>(best.cost),
            horizon, verdict);
    }
}

void Engine::site_unreachable(AiPlayer& p) {
    // The original ends the settlement here and starts the search afresh, which picks the same
    // site again (the search has no randomness): a computer whose site cannot be reached tries it
    // forever. Open1602 goes on with the next island of the same search instead; the ship stays.
    if (classic()) {
        end_settlement(p);
        return;
    }
    Settlement& s = p.settle;
    log(p, "the ship cannot reach the site on island %d, the search goes on", s.island);
    // Feedback 18, K10: passed over like an island it turned back from (left_lately); the next
    // round of the search sent the ship to the same site again.
    if (s.island >= 0) {
        p.left_islands.emplace_back(static_cast<std::uint16_t>(s.island), std::max<std::uint64_t>(now_ms(), 1));
    }
    s.retries = 0;
    s.sailing = false;
    s.regions.clear();
    s.island = -1;
}

std::uint64_t Engine::search_pause(bool improved) noexcept {
    // Open1602 (feedback 18, K1): on a full map an improved computer's search failed, loaded its
    // ship again a minute later and failed again: the ship lay loaded at the Kontor for good.
    return improved ? kSearchFailedMs : kColonyCooldownMs;
}

void Engine::return_colony_cargo(AiPlayer& p) {
    // Open1602 (feedback 18, K1): the founding load of a search that found no island goes back
    // into the home city's warehouse, and the ship back to work.
    Ship* ship = settle_ship(p);
    City* home = home_city(p);
    if (ship == nullptr || home == nullptr || ship_moving(*ship)) {
        return;
    }
    if (ship_at_city(*ship, *home)) {
        unload_at(*home, *ship, false, false);
        log(p, "colony given up: ship %u unloads its founding goods at home", ship->id);
    } else {
        send_to_city(p, *ship, *home);
        log(p, "colony given up: ship %u takes its founding goods home", ship->id);
    }
}

void Engine::end_settlement(AiPlayer& p) {
    Settlement& s = p.settle;
    s.last_ms = now_ms();
    s.previous_crop = s.crop;
    s.crop = 0;
    s.retries = 0;
    s.ship = 0;
    s.active = false;
    s.sailing = false;
    s.regions.clear();
    s.island = -1;
    // Founded or given up, the plan is done with: its gold and its ship are free again.
    s.plan_crop = 0;
    s.plan_ms = 0;
    s.plan_ship = 0;
}

void Engine::unload_at(City& c, Ship& ship, bool keep_basics, bool destroy) {
    // Every hold into the warehouse as far as there is room; with `destroy` the rest
    // is thrown away (S-097: the original does this when it brings goods home).
    const auto& m = m_buildings.materials();
    for (CargoSlot& slot : ship.cargo) {
        if (!assets::is_good_number(slot.ware)) {
            continue;
        }
        if (keep_basics && (slot.ware == m.wood || slot.ware == m.tools || slot.ware == m.bricks ||
                            slot.ware == m_buildings.food_ware())) {
            continue;
        }
        c.ensure_ware(slot.ware);
        const std::uint32_t room = c.capacity > c.goods[slot.ware] ? c.capacity - c.goods[slot.ware] : 0;
        const std::uint32_t moved = std::min(room, slot.amount);
        c.goods[slot.ware] += moved;
        c.book(slot.ware, GoodsFlow::ShippedIn, moved);
        slot.amount -= moved;
        if (destroy) {
            slot.amount = 0;
        }
        if (slot.amount == 0) {
            slot = CargoSlot{};
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Later colonies

bool Engine::fertile_island_open(const AiPlayer& p, std::uint8_t crop) const {
    // Open1602 (Merlin, 2026-11-23): a player founds a colony where the crop grows fully before he
    // plants it on half-fertile land: an island it knows grows the crop fully and no city stands
    // there yet, so there is room, and its budget would found the colony now, as colony_plan
    // weighs it. One it cannot afford is not open: it bridges on half-fertile land meanwhile.
    return colony_affordable(p, crop) && fertile_island_free(p, crop);
}

bool Engine::colony_affordable(const AiPlayer& p, std::uint8_t crop) const {
    // Whether the budget would found a colony for the crop now, as colony_plan weighs it; the
    // money a planned colony already holds back counts as free for it.
    const Budget b = spend_budget(p, Spend::Colony, planned_colony_gold(p));
    return b.refusal(colony_commitment(p, crop)) == Refusal::None;
}

bool Engine::fertile_island_free(const AiPlayer& p, std::uint8_t crop) const {
    // An island the player knows grows the crop fully, and no city stands there yet.
    for (std::size_t i = 0; i < m_world.islands().size(); ++i) {
        const auto island = static_cast<std::uint16_t>(i);
        if (!view(p).grows(island, crop) || !knows_crops(p, island)) {
            continue;
        }
        if (std::ranges::none_of(m_world.cities(), [&](const City& c) { return c.island == island; })) {
            return true;
        }
    }
    return false;
}

const Crop* Engine::crop_of(std::uint8_t field) const {
    const auto crop = std::ranges::find(m_crops, field, &Crop::field);
    return crop != m_crops.end() ? &*crop : nullptr;
}

bool Engine::crop_available(const AiPlayer& p, std::uint8_t crop) const {
    // Some city of any computer player lies on an island that grows the crop fully
    // (ore: a big or small vein; gold: a big one). Shared by all the original's computers; an
    // improved computer knows only its own cities.
    for (const City& c : m_world.cities()) {
        const Player* o = m_world.player(c.owner);
        if (o == nullptr || o->role != PlayerRole::Computer || (rivals() && c.owner != p.player)) {
            continue;
        }
        // Nor a timber outpost: it plants nothing, and counted, no colony for its island's crops came.
        if (const CityPlan* t = timber_outpost(p); t != nullptr && t->island == c.island && t->city == c.index) {
            continue;
        }
        if (view(p).grows(c.island, crop) && !(rivals() && crop_blocked(p, c, crop))) {
            return true;
        }
    }
    return false;
}

bool Engine::crop_blocked(const AiPlayer& p, const City& c, std::uint8_t crop) const {
    // Open1602: an improved computer's city whose island grows the crop but whose farm for it found
    // no site there after repeated tries (the plan's slot blocked, as home_shortfall reads it) makes
    // little of it: counted as the crop's city, the computer bought the good for hours and never
    // founded the colony that would grow it.
    const Crop* farm = crop_of(crop);
    if (farm == nullptr) {
        return false;
    }
    const auto plan =
        std::ranges::find_if(p.plans, [&](const CityPlan& r) { return r.island == c.island && r.city == c.index; });
    return plan != p.plans.end() && plan->slots[farm->slot].fail_level >= 2;
}

std::vector<std::uint8_t> Engine::colony_candidates(AiPlayer& p) {
    // The original's order of motives; choose_colony_crop takes the first. G4b weighs them all.
    std::vector<std::uint8_t> out;
    const auto add = [&](std::uint8_t crop) {
        if (std::find(out.begin(), out.end(), crop) == out.end()) {
            out.push_back(crop);
        }
    };
    const std::uint8_t skip = p.settle.previous_crop;
    // Open1602: an improved computer looks for what its goal needs first: gold for its
    // aristocrats, ore to arm.
    if (const std::uint8_t g = goal_crop(p); g != 0 && g != skip) {
        add(g);
    }
    // Open1602: and then a crop for what its home city's people use, make too little of and run
    // out of soonest, alcohol from wine or sugar: settlers without it fell back and the city into
    // debt, while the original went for spices and tobacco first.
    if (const City* home = rivals() ? home_city(p) : nullptr) {
        std::vector<CropGood> needs = m_crop_goods;
        // What the houses will use once they rise counts too (demand_ahead): a colony founded for
        // the next class's tobacco grew sugar instead, and the city's tavern never opened.
        const auto lasts = [&](std::uint8_t w) -> std::uint64_t {
            const std::uint32_t used = demand_ahead(*home, w);
            if (used == 0 || supply(*home, w) >= used) {
                return std::numeric_limits<std::uint64_t>::max();
            }
            return std::uint64_t{home->stock(w)} * 256 / used;
        };
        std::ranges::stable_sort(needs, {}, [&](const CropGood& n) { return lasts(n.good); });
        for (const CropGood& n : needs) {
            if (lasts(n.good) == std::numeric_limits<std::uint64_t>::max() ||
                std::ranges::any_of(n.fields, [&](std::uint8_t crop) { return crop_available(p, crop); })) {
                continue;
            }
            for (const std::uint8_t crop : n.fields) {
                if (crop != skip) {
                    add(crop);
                }
            }
        }
    }
    for (const Crop& crop : m_crops) {
        if (crop.field != skip && !crop_available(p, crop.field)) {
            add(crop.field);
        }
    }
    struct Pair {
        std::uint8_t slot;
        std::uint8_t crop;
        bool needs_score;
    };
    constexpr std::array<Pair, 6> kPairs{{{kSlotSpices, ware::kSpiceField, false},
                                          {kSlotTobaccoGoods, ware::kTobaccoField, false},
                                          {kSlotWine, ware::kWineField, false},
                                          {kSlotCocoa, ware::kCocoaField, false},
                                          {kSlotCotton, ware::kCottonField, true},
                                          {kSlotSugar, ware::kSugarField, true}}};
    for (const Pair& pr : kPairs) {
        if (pr.needs_score && p.score <= 2) {
            continue;
        }
        if (pr.crop != skip && slot_present(p, pr.slot) == 0) {
            add(pr.crop);
        }
    }
    return out;
}

std::uint8_t Engine::choose_colony_crop(AiPlayer& p) {
    const std::vector<std::uint8_t> crops = colony_candidates(p);
    return crops.empty() ? 0 : crops.front();
}

Engine::Chain Engine::colony_chain(const AiPlayer& p, std::uint8_t crop) const {
    // The fields its colony order plants by the highest stage reached (colony_luxury), and the
    // workshop that works their harvest where it takes one; a mine for ore or gold.
    const std::uint32_t fields = colony_fields(p.max_stage);
    const auto mine = [&](std::uint8_t slot) {
        const auto d = need_def(slots(), slot, m_world.balance().computer_producers);
        return d ? by_id(d->fixed) : nullptr;
    };
    if (crop == ware::kOre) {
        return {{{mine(kSlotIronMine), 1}}};
    }
    if (crop == ware::kGold) {
        return {{{mine(kSlotGoldMine), 1}}};
    }
    const Crop* c = crop_of(crop);
    if (c == nullptr) {
        return {};
    }
    Chain chain{{{producer(c->harvest, crop), fields}}};
    if (c->good != c->harvest) {
        chain.parts.emplace_back(producer(c->good, c->harvest), 1);
    }
    return chain;
}

std::int64_t Engine::chain_upkeep(const AiPlayer& p, std::uint8_t crop) const {
    std::int64_t sum = 0;
    for (const auto& [b, n] : colony_chain(p, crop).parts) {
        sum += b != nullptr ? std::int64_t{n} * b->running_cost : 0;
    }
    return sum;
}

std::optional<std::uint16_t> Engine::colony_island(const AiPlayer& p, const City& home, std::uint8_t crop) {
    const auto [home_x, home_y] = city_point(home);
    std::optional<std::uint16_t> island;
    std::uint32_t nearest = 0;
    for (std::size_t i = 0; i < m_world.islands().size(); ++i) {
        const auto at_island = static_cast<std::uint16_t>(i);
        if (crop != 0 && crop != kAnyCrop && !view(p).grows(at_island, crop)) {
            continue;
        }
        if (!knows_crops(p, at_island) || !island_allowed(p, at_island) ||
            std::ranges::any_of(m_world.cities(),
                                [&](const City& c) { return c.island == at_island && c.owner == p.player; })) {
            continue;
        }
        if (industrialist(p) && !supplier_room(p, at_island, crop == kAnyCrop ? std::uint8_t{0} : crop)) {
            continue;
        }
        const WorldIsland& w = m_world.islands()[i];
        const std::uint32_t sail = sail_seconds(p, {home_x, home_y}, island_point(w));
        if (!island || sail < nearest) {
            island = at_island;
            nearest = sail;
        }
    }
    return island;
}

bool Engine::supplier_room(const AiPlayer& p, std::uint16_t island, std::uint8_t crop) const {
    const bool left = std::ranges::any_of(
        p.left_islands, [&](const auto& e) { return e.first == island && now_ms() - e.second < kLeftIslandMs; });
    return !left && colony_island_open(p, island, crop, kColonyFloor, crop != 0 && crop == goal_crop(p),
                                       p.cities < city_room(p));
}

std::int64_t Engine::shortage_value(const AiPlayer& p, const City& home, std::uint8_t good) const {
    const std::uint32_t used = demand(home, good);
    if (used == 0) {
        return 0;
    }
    const auto& classes = m_buildings.resident_classes();
    std::int64_t taxes = 0;
    std::size_t first = 0;  // the lowest class that asks for the good
    for (std::size_t k = 1; k < classes.size() && k < home.inhabitants.size(); ++k) {
        if (first == 0 && std::ranges::any_of(classes[k].needs, [&](const auto& n) { return n.ware == good; })) {
            first = k;
        }
        if (first != 0) {
            const std::uint64_t houses = home.inhabitants[k] / std::max<std::uint32_t>(m_sheet.max_per_house(k), 1);
            taxes +=
                static_cast<std::int64_t>(houses) * (class_taxes(home, k, m_sheet.max_per_house(k)) -
                                                     class_taxes(home, first - 1, m_sheet.max_per_house(first - 1)));
        }
    }
    return taxes * std::min(goods_short(p.player, good), used) / used;
}

std::int64_t Engine::colony_rank(const AiPlayer& p, std::uint8_t crop) {
    // Ranks the candidates of one computer at one time, so what all of them cost alike (the colony's
    // gold, its Kontor, the gold the home city goes without until the colony delivers) is left out.
    const City* home = p.home_valid ? city(p.home_island, p.home_city) : nullptr;
    if (home == nullptr || home->owner != p.player) {
        return 0;
    }
    const Balance& at = m_world.balance();
    const auto& classes = m_buildings.resident_classes();
    const std::uint8_t food = m_buildings.food_ware();
    // The inhabitants' good the crop brings.
    const Crop* grown = crop_of(crop);
    const std::uint8_t good = grown != nullptr ? grown->good : crop == ware::kGold ? ware::kJewellery : ware::kNone;
    // The taxes a minute of a full house of class k at the home city's rate.
    const auto house_tax = [&](std::size_t k) -> std::int64_t {
        return class_taxes(*home, k, m_sheet.max_per_house(k));
    };
    // The city the colony becomes, on the nearest island it knows to grow the crop (any island it
    // knows for none): as many houses as its free land holds beside the fields, as densely as the
    // home city's houses stand on its land, full of the highest class whose goods it will have (the
    // crop's, food, and what the home city holds and can send). A city founded as a colony without
    // houses (becomes_colony) has none.
    std::int64_t city_value = 0;
    const std::optional<Commitment> small = gain_colony(p, crop);  // founded without houses on any land
    const CityPlan* own = nullptr;
    for (const CityPlan& r : p.plans) {
        own = r.island == home->island && r.city == home->index ? &r : own;
    }
    const std::optional<std::uint16_t> island = colony_island(p, *home, crop);
    const Chain chain = colony_chain(p, crop);
    if (!small && island && own != nullptr && own->land != 0) {
        std::uint32_t land = free_land(*island, MapCell::kNoCity, nullptr);
        const std::uint32_t fields = chain.parts.empty() ? 0 : chain.parts.front().second;
        land -= std::min(land, fields * at.ai_colony_luxury_tiles);
        if (!becomes_colony(p, nullptr, land, 0)) {
            const std::uint64_t sites = std::uint64_t{land} * own->slots[kSlotHouses].count / own->land;
            std::size_t top = 0;
            for (std::size_t k = 0; k < classes.size(); ++k) {
                const bool has_all = std::ranges::all_of(classes[k].needs, [&](const auto& n) {
                    return n.ware == food || n.ware == good || home->stock(n.ware) != 0;
                });
                if (!has_all) {
                    break;
                }
                top = k;
            }
            city_value = static_cast<std::int64_t>(sites) * house_tax(top);
        }
    }
    // The houses of the home city that rise with the good: those of the class below the lowest that
    // asks for it, as far as that class's other goods are in store, at the fuller houses of the class
    // above.
    std::int64_t rise = 0;
    for (std::size_t k = 1; good != 0 && k < classes.size() && k - 1 < home->inhabitants.size(); ++k) {
        if (std::ranges::none_of(classes[k].needs, [&](const auto& n) { return n.ware == good; })) {
            continue;
        }
        std::uint64_t others = 0;
        std::uint64_t held = 0;
        for (const assets::ResidentClass::Need& n : classes[k].needs) {
            if (n.ware != good && n.ware != food) {
                ++others;
                held += home->stock(n.ware) != 0 ? 1U : 0U;
            }
        }
        const std::uint32_t per_house = std::max<std::uint32_t>(m_sheet.max_per_house(k - 1), 1);
        const std::uint64_t houses = home->inhabitants[k - 1] / per_house;
        const std::uint64_t rising = others != 0 ? houses * held / others : houses;
        rise = static_cast<std::int64_t>(rising) * (house_tax(k) - house_tax(k - 1));
        break;
    }
    // Open1602 (docs/industrialist.md): the industrialist's colony is a supplier. A good
    // its people go without now counts too, and none where no island it could settle grows the crop.
    if (industrialist(p) && good != 0) {
        rise =
            island || timber_grows(p, crop) ? rise + (crop_available(p, crop) ? 0 : shortage_value(p, *home, good)) : 0;
    }
    return city_value - (small ? small->upkeep : chain_upkeep(p, crop)) + rise;
}

void Engine::colony_plan(AiPlayer& p, bool asked) {
    // Open1602 (G4b): one decision a step, whatever order or stage asks for the colony; asked in
    // several modes a step, the colony was wanted for one crop and not wanted by turns.
    if (m_colony_plan_ms.size() <= p.player) {
        m_colony_plan_ms.resize(std::size_t{p.player} + 1, 0);
    }
    Settlement& s = p.settle;
    if (!asked && s.plan_crop == 0) {
        return;
    }
    const std::uint64_t step = std::max<std::uint64_t>(now_ms(), 1);
    if (m_colony_plan_ms[p.player] == step) {
        return;
    }
    m_colony_plan_ms[p.player] = step;
    if (s.plan_ship != 0) {
        const Ship* kept = m_world.ship(s.plan_ship);
        if (kept == nullptr || kept->owner != p.player || kept->sinking) {
            s.plan_ship = 0;
        }
    }
    // Under way the plan stands: the ship is called home to load or sails.
    if (s.active || s.ship != 0) {
        return;
    }
    bool unreachable_drop = false;
    const auto clear = [&] {
        if (s.plan_crop != 0) {
            log(p, "colony plan dropped (crop %u)%s", unsigned{s.plan_crop}, unreachable_drop ? ": no island" : "");
        }
        s.plan_crop = 0;
        s.plan_ms = 0;
        s.plan_ship = 0;
    };
    // The candidates are the original's motives in its order, each as its budget weighs it
    // (colony_commitment, its own gold set aside by reserved() left out for the plan's).
    std::vector<std::uint8_t> crops = colony_candidates(p);
    if (crops.empty()) {
        crops.push_back(kAnyCrop);  // the original then founds on any island
    }
    const Budget b = spend_budget(p, Spend::Colony, planned_colony_gold(p));
    std::vector<ColonyCandidate> weighed;
    bool plan_holds = false;
    // D2: a crop only while the search can found a colony for it, or without it (the search drops
    // the crop when no island grows it).
    const bool any_island = colony_reachable(p, 0);
    bool unreachable = false;
    const auto converts = [&](std::uint8_t crop) {
        return asked && timber_grows(p, crop) && (home_wants_crop(p, crop) || crop == goal_crop(p));
    };
    for (const std::uint8_t crop : crops) {
        ColonyCandidate c;
        c.crop = crop;
        Commitment bill = colony_commitment(p, crop == kAnyCrop ? std::uint8_t{0} : crop);
        if (converts(crop)) {
            // The outpost already pays for its Kontor. Only the new production chain is extra.
            bill.cost = bill.upkeep = 0;
            for (const auto& [building, count] : colony_chain(p, crop).parts) {
                if (building != nullptr) {
                    bill.cost += std::int64_t{count} * building->build_cost.money;
                    bill.upkeep += std::int64_t{count} * building->running_cost;
                }
            }
        }
        c.passes = b.refusal(bill) == Refusal::None;
        // Open1602 (docs/industrialist.md): while its operating income is
        // negative the industrialist still covers current crop shortages and missing ore for tools.
        if (c.passes && p.strategy.character == character::kIndustrialist && b.net < 0 &&
            !home_short_of_crop(p, crop) && !(crop == ware::kOre && needs_ore_colony(p))) {
            c.passes = false;
        }
        // Nor a plantation it could not run (luxury_budget): founded all the same, it stood without a
        // farm to the end and cost its Kontor.
        if (c.passes && industrialist(p) && crop != kAnyCrop && crop != ware::kOre && crop != ware::kGold &&
            !luxury_budget(p, net_income(p), std::int64_t{player(p).money} - bill.cost)) {
            c.passes = false;
        }
        if (c.passes && !any_island && !timber_grows(p, crop) && (crop == kAnyCrop || !colony_reachable(p, crop))) {
            c.passes = false;
            unreachable = true;
        }
        c.rank = c.passes ? colony_rank(p, crop) : 0;
        plan_holds = plan_holds || (c.passes && crop == s.plan_crop);
        weighed.push_back(c);
    }
    const std::optional<std::size_t> pick = pick_colony(weighed);
    const std::optional<std::uint8_t> best = pick ? std::optional<std::uint8_t>{weighed[*pick].crop} : std::nullopt;
    const std::int64_t best_rank = pick ? weighed[*pick].rank : 0;
    if (!best || (!asked && !plan_holds)) {
        unreachable_drop = unreachable;
        clear();
        return;
    }
    // The industrialist's timber outpost becomes the supplier of a crop the home city needs and its
    // island grows: near, its Kontor paid for.
    if (converts(*best)) {
        clear();
        CityPlan& outpost = plan_of(p, timber_outpost(p)->island, timber_outpost(p)->city);
        log(p, "timber outpost %u/%u: becomes a colony for crop %u", unsigned{outpost.island}, unsigned{outpost.city},
            unsigned{*best});
        set_stage(p, outpost, stage::kColony);
        s.last_ms = now_ms();  // the next colony once this one's costs show (kColonySpacingMs)
        return;
    }
    const bool load = colony_load_in_stock(p, false) || (colony_load_in_stock(p, true) && !colony_awaits_bricks(p));
    if (!asked) {
        if (s.plan_ship != 0 && !load) {
            log(p, "colony plan: ship %u released (no load)", s.plan_ship);
            s.plan_ship = 0;
        }
        return;  // the plan holds; a new one is made when an order asks
    }
    if (*best != s.plan_crop) {
        // Another colony takes the plan's place only while no ship is kept for it.
        if (plan_holds && s.plan_ship != 0) {
            return;
        }
        log(p, "colony plan: crop %u rank %lld (first %u rank %lld)", unsigned{*best},
            static_cast<long long>(best_rank), unsigned{crops.front()},
            static_cast<long long>(colony_rank(p, crops.front())));
        if (!plan_holds) {
            s.plan_ship = 0;
        }
        if (s.plan_crop == 0) {
            s.plan_ms = step;  // another crop goes on with the same plan: its wait for bricks does not start over
        }
        s.plan_crop = *best;
        if (logging()) {
            std::vector<std::uint8_t> passing;
            for (const ColonyCandidate& w : weighed) {
                if (w.passes) {
                    passing.push_back(w.crop);
                }
            }
            log_colony_rates(p, passing);
            Commitment c = logged_commitment(p, *best == kAnyCrop ? std::uint8_t{0} : *best);
            c.value = best_rank;  // the plan is chosen by its rank, gold a minute
            const City* home = p.home_valid ? city(p.home_island, p.home_city) : nullptr;
            log_decision(p, "colony plan", *best, -1, -1, c, 0, 0, home);
            if (home != nullptr && *best != kAnyCrop) {
                Commitment commit = logged_commitment(p, *best);
                const ColonyBundle bundle = colony_bundle(*home, *best, commit);
                const Inflow ship[] = {bundle.inflow};
                const Sheet::Producer* const shop[] = {bundle.workshop};
                if (bundle.workshop != nullptr) {
                    log(p, "colony plan workshop %u cost %lld upkeep %u", unsigned{bundle.workshop->type->id},
                        static_cast<long long>(bundle.workshop->build_cost.money), bundle.workshop->running_cost);
                }
                std::int64_t kontor = 0;
                if (const assets::BuildingType* k = by_id(id::kontor(1)); k != nullptr) {
                    kontor = k->running_cost;
                }
                // shortcut: the colony's workers taxed at the home's pioneer rate; upgrade when P2.8
                // projects the colony's own city.
                const std::uint32_t rate = home->tax_rate.empty() ? 0 : home->tax_rate.front();
                const ColonyUpkeep own = colony_upkeep(m_sheet, bundle, kontor, rate);
                log_value(p, "colony plan", *home, ship, commit, nullptr, {},
                          bundle.workshop != nullptr ? std::span<const Sheet::Producer* const>{shop}
                                                     : std::span<const Sheet::Producer* const>{},
                          &own);
            }
        }
    }
    // A ship is kept for it once the home city holds the load, so that the supply runs do not take
    // it while it is called home; before, kept from the plan on, it lay idle for most of an hour.
    if (s.plan_ship != 0 && !load) {
        log(p, "colony plan: ship %u released (no load)", s.plan_ship);
        s.plan_ship = 0;
    } else if (s.plan_ship == 0 && load) {
        if (const std::uint32_t ship = colony_ship_candidate(p); ship != 0) {
            s.plan_ship = ship;
            log(p, "colony plan: ship %u kept", ship);
        }
    }
}

namespace {}  // namespace

std::int64_t Engine::colony_deficit(const AiPlayer& p) const {
    // What one of the computer's cities beyond the home city costs a minute beyond its taxes, on
    // average over those that cost more than they pay; 0 without such a city. Its uninhabited
    // colonies too: plantations and mines pay no taxes and cost 200 to 1400 gold a minute each,
    // and five of them founded on a margin of 500 a minute took a computer into a debt of 79,000.
    // A young colony (young_colony) is left out: with its Kontor alone it cost little, and each
    // founding made the next one look cheaper.
    const std::vector<std::int32_t>& costs = flows().costs;
    std::int64_t sum = 0;
    std::int64_t n = 0;
    for (std::size_t i = 0; i < m_world.cities().size(); ++i) {
        const City& c = m_world.cities()[i];
        if (c.owner != p.player || is_home(p, c) || (rivals() && young_colony(c))) {
            continue;
        }
        if (const std::int64_t d = std::int64_t{costs[i]} - tax_income(c, m_buildings); d > 0) {
            sum += d;
            ++n;
        }
    }
    return n != 0 ? sum / n : 0;
}

std::uint8_t Engine::goal_crop(const AiPlayer& p) const {
    // What the goal of an improved computer asks a colony for: gold or ore it has none of, once
    // its budget carries a colony that brings nothing within the horizon (a mine pays off late).
    // Open1602: the colony plan's own gold counts for its colony, not twice: counted twice, the goal's
    // crop fell out of the candidates whenever a plan held, and the plan went with it.
    // An ore outpost's ship under way was weighed before it was called home. Weighed again at each
    // look, a purse low for a moment sent it to any island, with a vein or without.
    if (!rivals() || p.pirates) {
        return 0;
    }
    const bool replace_ore = ore_outpost_due(p);
    if (replace_ore && p.settle.active && p.settle.crop == ware::kOre) {
        return ware::kOre;
    }
    if (!can_commit(p, colony_commitment(p, replace_ore ? ware::kOre : std::uint8_t{0}), Spend::GoalColony,
                    planned_colony_gold(p))) {
        return 0;
    }
    // The smaller bill pays only for restoring the tool chain, never for a gold colony.
    if (replace_ore) {
        return ware::kOre;
    }
    if (p.strategy.goal == goal::kGold && !crop_available(p, ware::kGold)) {
        return ware::kGold;
    }
    if ((p.strategy.goal == goal::kMilitary && !crop_available(p, ware::kOre)) || ore_running_out(p) ||
        needs_ore_colony(p)) {
        return ware::kOre;
    }
    return 0;
}

bool Engine::ore_running_out(const AiPlayer& p) const {
    // Open1602: an improved computer that mines iron ore sees its veins run low before they are
    // gone, as a player does: the ore left in the veins of its own islands (a big vein that never
    // runs out counts as endless) below kOreLowTons, while it has an iron mine, or no vein at all
    // once its city is past the settlers. It then looks for a
    // colony with a vein of its own (goal_crop), and buys ore and iron in the meantime.
    if (!rivals() || p.pirates) {
        return false;
    }
    bool mines = false;
    for (const CityPlan& r : p.plans) {
        mines = mines || r.slots[kSlotIronMine].count != 0;
    }
    if (!mines) {
        // Without a mine of its own: a city past the settlers with no vein on its islands needs one
        // for its tools and iron.
        return p.max_stage >= stage::kCitizens && !crop_available(p, ware::kOre);
    }
    const bool game_endless = (m_world.game_settings().flags & World::GameSettings::kEndlessVeins) != 0;
    const bool endless = m_sim.rules().endless_veins(game_endless);
    std::vector<std::uint16_t> islands;
    std::uint64_t left = 0;
    for (const City* own_c : view(p).own_cities()) {
        const City& c = *own_c;
        if (std::find(islands.begin(), islands.end(), c.island) != islands.end()) {
            continue;
        }
        islands.push_back(c.island);
        for (const auto& d : island_of(c.island).header.deposits) {
            if (d.ware != ware::kOre || d.amount == 0) {
                continue;
            }
            if (endless && d.kind != 1 && player(p).unlocked(infra::kLevel3F)) {
                return false;  // a big vein its deep mines dig for good
            }
            left += d.amount;
        }
    }
    return left < kOreLowTons * kTon;
}

std::uint32_t Engine::colony_ship_candidate(AiPlayer& p) {
    // An idle or patrolling ship without a mission, the fewest cannons.
    if (Ship* s = settle_ship(p)) {
        return s->id;
    }
    // G4b: the ship kept for the planned colony.
    if (p.settle.plan_ship != 0) {
        if (const Ship* kept = m_world.ship(p.settle.plan_ship);
            kept != nullptr && kept->owner == p.player && !kept->sinking && !kept->repairing) {
            return kept->id;
        }
    }
    // Open1602: an improved computer does not send its only ship to found a city while one of its
    // cities runs out of food (food_runs_out): the founding took the ship for twenty minutes, and a
    // colony of 450 people starved meanwhile.
    if (rivals() && !p.pirates && own_ships(p).size() < 2 && food_runs_out(p)) {
        return 0;
    }
    std::uint32_t best = 0;
    std::uint32_t best_cannons = 25;
    for (Ship* s : own_ships(p)) {
        const ShipNote& n = note(p, s->id);
        const bool idle = !ship_moving(*s) && !s->route.active;
        if (s->repairing || s->held || n.mission != 0 || !(idle || n.patrol) || s->cannons >= best_cannons) {
            continue;
        }
        best = s->id;
        best_cannons = s->cannons;
    }
    return best;
}

std::uint32_t Engine::city_room(const AiPlayer& p) const {
    // Merlin (2026-11-24): more cities than the limit only where the game's victory needs them.
    if (!rivals()) {
        return city_limit(false, p.player);
    }
    const std::uint32_t limit = city_limit(aggressor(p), p.player);
    const VictoryConditions& v = m_sim.rules().victory;
    std::int32_t mission = 0;
    if (const MissionId m = player(p).mission; m < m_world.missions().size()) {
        const Mission& ms = m_world.missions()[m];
        mission = (ms.goals & sim::goal::kCityCount) != 0 ? ms.min_cities : 0;
    }
    // The timber outpost takes no other city's place.
    return std::max(limit, goal_city_count(static_cast<std::uint32_t>(m_world.islands().size()), v.islands_percent,
                                           v.computers, mission)) +
           (timber_outpost(p) != nullptr ? 1U : 0U);
}

std::uint32_t Engine::goal_city_count(std::uint32_t islands, std::uint8_t percent, bool computers_win,
                                      std::int32_t mission_min) noexcept {
    // The islands share as victory.cpp counts it (own cities * 100 >= islands * percent), only where
    // computers can win; a mission's own count wins for its player.
    const std::uint32_t share = computers_win ? (islands * percent + 99) / 100 : 0;
    return std::max(share, static_cast<std::uint32_t>(std::max(mission_min, 0)));
}

std::uint32_t Engine::city_limit(bool aggressor, PlayerId player) const {
    if (m_sim.rules().computer_cities == ComputerCities::Original) {
        return kOriginalCityLimit;
    }
    std::uint32_t islands = 0;
    for (std::size_t i = 0; i < m_world.islands().size(); ++i) {
        islands += island_size(static_cast<std::uint16_t>(i)) >= 1 ? 1U : 0U;
    }
    std::uint32_t players = 0;
    for (const Player& pl : m_world.players()) {
        players += (pl.role == PlayerRole::Human || pl.role == PlayerRole::Computer) && pl.active() ? 1U : 0U;
    }
    // Open1602: the aggressor settles on whatever the difficulty.
    const std::uint32_t most =
        aggressor ? kAggressorCityLimitMost
                  : kCityLimitMost[std::min<std::size_t>(difficulty(player), kCityLimitMost.size() - 1)];
    return std::clamp(islands / std::max(players, 1U), kOriginalCityLimit, most);
}

bool Engine::freed_island(const AiPlayer& p) const {
    // An island its war freed (Strategy::freed_islands) that no city stands on yet.
    return rivals() && std::ranges::any_of(p.strategy.freed_islands, [&](std::uint16_t island) {
               return std::ranges::none_of(m_world.cities(), [&](const City& c) { return c.island == island; });
           });
}

bool Engine::beyond_limit(bool below_limit, bool freed, bool chosen_freed) noexcept {
    return below_limit || (freed && chosen_freed);
}

bool Engine::wants_room(const AiPlayer& p) const {
    return room_hold(p) == nullptr;
}

const char* Engine::room_hold(const AiPlayer& p) const {
    if (const char* wait = room_wait(p); wait != nullptr) {
        return wait;
    }
    if (p.settle.ship != 0) {
        return nullptr;  // the ship is being loaded: go on whatever the gold does meanwhile
    }
    // An improved rival settles for room once its budget carries a colony that opens no class.
    if (rivals()) {
        return can_commit(p, colony_commitment(p, 0), Spend::RoomColony, planned_colony_gold(p)) ? nullptr : "budget";
    }
    const auto n = static_cast<std::int32_t>(p.cities);
    return player(p).money >= kRoomMoney && net_income(p) >= kRoomIncome * n ? nullptr : "budget";
}

bool Engine::room_saving(const AiPlayer& p) const {
    // Open1602: the aggressor whose room colony waits for its gold alone keeps that gold back
    // (reserved), as colony_savings does for a crop: its houses and workshops took every coin as it
    // came, and 19 in 20 of its room colonies' refusals were for the gold in hand (Refusal::Now).
    // Only below its city limit, as want_colony founds (an island its war freed does not do), with
    // an island the search could found it on (room_feasible), and gold that comes in with its trade.
    return rivals() && aggressor(p) && p.settle.ship == 0 && p.settle.plan_crop == 0 && !p.settle.failed &&
           room_wait(p) == nullptr && p.cities < city_room(p) && earned_income(p) > 0 && room_feasible(p);
}

bool Engine::crop_saving(const AiPlayer& p) const {
    // Open1602: a colony is planned only once its gold is there (colony_plan), and until then the houses
    // took every coin: computers that earned 130 to 330 gold a minute waited more than an hour and a half
    // for 3,000. So the gold is kept back from when the home city uses a good none of their islands grows
    // and a free island they know grows it. As colony_crop_missing, not for a small town.
    if (!rivals() || p.pirates || p.settle.active || p.settle.ship != 0 || p.settle.plan_crop != 0 || p.settle.failed ||
        p.cities >= city_room(p) || player(p).scenario.has(scenario_flag::kNoColonies)) {
        return false;
    }
    const City* home = p.home_valid ? city(p.home_island, p.home_city) : nullptr;
    if (home == nullptr || home->owner != p.player || population(*home) < kColonySaveFrom) {
        return false;
    }
    const bool wanted = std::ranges::any_of(m_crop_goods, [&](const CropGood& n) {
        return demand(*home, n.good) != 0 &&
               std::ranges::none_of(n.fields, [&](std::uint8_t crop) { return crop_available(p, crop); }) &&
               std::ranges::any_of(n.fields, [&](std::uint8_t crop) { return fertile_island_free(p, crop); });
    });
    // Without a ship the gold lay idle, and kept back it would buy none.
    return wanted && earned_income(p) > 0 &&
           std::ranges::any_of(m_world.ships(), [&](const Ship& s) {  // ai-view: eigen: its own ships
               return s.owner == p.player && !s.sinking && !s.trader && !s.cart();
           });
}

bool Engine::room_feasible(const AiPlayer& p) const {
    // colony_reachable's test for a colony on any island, without its bookkeeping (left_lately):
    // asked by every budget of the step, worked out once a step.
    if (m_room_feasible.size() <= p.player) {
        m_room_feasible.resize(std::size_t{p.player} + 1);
    }
    RoomFeasible& f = m_room_feasible[p.player];
    if (f.valid && f.ms == now_ms()) {
        return f.value;
    }
    f.valid = true;
    f.ms = now_ms();
    f.value = false;
    // room_saving asks only below the city limit.
    const std::size_t n = m_world.islands().size();  // ai-view: Regel: the islands on the map
    for (std::size_t k = 0; k < n && !f.value; ++k) {
        const auto i = static_cast<std::uint16_t>(k);
        if (explore_candidate(p, i, 0)) {
            f.value = true;
        } else if ((island_allowed(p, i) || island_contested(p, i)) && knows_island(p, i) &&
                   std::ranges::none_of(p.left_islands, [&](const auto& e) {
                       return e.first == i && now_ms() - e.second < kLeftIslandMs;
                   })) {
            f.value = colony_island_open(p, i, 0, kColonyFloor, false, true);
        }
    }
    return f.value;
}

const char* Engine::room_wait(const AiPlayer& p) const {
    // Not in the original: its computers found cities only for crops. Scaled, one whose towns
    // reached the citizens and earn well settles on, a city at a time with a pause between;
    // Open1602: the aggressor from its main city's second stage on.
    if (m_sim.rules().computer_cities != ComputerCities::Scaled || p.pirates || tutorial()) {
        return "not scaled";
    }
    if (player(p).scenario.has(scenario_flag::kNoColonies)) {
        return "no colonies";
    }
    if (p.cities == 0 || p.max_stage < (aggressor(p) ? stage::kMain2 : stage::kCitizens)) {
        return "stage";
    }
    if (p.settle.active) {
        return "settling";
    }
    if (now_ms() - p.settle.last_ms < (aggressor(p) ? kAggressorRoomPauseMs : kRoomPauseMs)) {
        return "pause";
    }
    if (p.cities >= city_room(p) && !freed_island(p)) {
        return "city limit";
    }
    return nullptr;
}

const char* Engine::room_blocker() const {
    // After want_colony refused a room colony it wanted: the measurement of the aggressor's growth.
    return m_colony_refusal;
}

void Engine::log_room(const AiPlayer& p, const char* what) const {
    // Once a game minute: the first state of the aggressor's room colony in it.
    if (m_room_logged.size() <= p.player) {
        m_room_logged.resize(std::size_t{p.player} + 1, 0);
    }
    const std::uint64_t minute = now_ms() / 60'000 + 1;
    if (m_room_logged[p.player] != minute) {
        m_room_logged[p.player] = minute;
        log(p, "room colony: %s", what);
    }
}

bool Engine::want_colony(AiPlayer& p, std::uint8_t mode, bool force, bool food) {
    // Why it refused, for the aggressor's room colony log (room_blocker).
    const auto refuse = [this](const char* why) {
        m_colony_refusal = why;
        return false;
    };
    m_colony_refusal = "loading";
    // A scenario can forbid further cities.
    if (player(p).scenario.has(scenario_flag::kNoColonies)) {
        return refuse("no colonies");
    }
    // Open1602: the aggressor's booked ship lost (settle_ship) gives its loading up before the
    // pause and the plan are weighed, so the same order books no other ship without either.
    if (aggressor(p) && !p.settle.active) {
        static_cast<void>(settle_ship(p));
    }
    if (now_ms() - p.settle.last_ms < (rivals() && p.settle.failed ? search_pause(true) : kColonyCooldownMs)) {
        return refuse("search failed");
    }
    // Open1602: an improved computer founds a colony only with the gold to build it up; founded
    // with its last gold, the colony stood empty and was given up. An improved rival founds one
    // from its budget (gold_budget): the colony's gold now, what one of its colonies costs beyond
    // its taxes (colony_deficit) from now on and what the crop's good opens in the home city
    // (gate_value) once the colony delivers. Weighed before the ship is called home only: from
    // then on the budget keeps the colony's gold (reserved), and a ship called for a founding
    // that was then refused lay idle at the Kontor. Three colonies in two hours took a computer
    // from 24,000 gold into a debt it never left; a city that waited for a good of its next class
    // sat on 45,000 gold for hours.
    // G4b: an improved rival weighs it in its one colony decision (colony_plan), below.
    const bool planned = rivals() && !p.pirates;
    if (planned && p.settle.ship == 0 && !p.settle.active) {
    } else if (!classic() && player(p).money < planned_money(p)) {
        return refuse("gold");
    }
    const std::uint32_t n = p.cities;
    // The original's computers found a further colony only while their cities earn more than they
    // cost, or with 15,001 gold in hand.
    if (classic() && n >= 2 && net_income(p) <= static_cast<std::int32_t>(50 * n) && player(p).money < 15001) {
        return refuse("income");
    }
    if (p.settle.active && !p.settle.sailing && !classic() && !p.settle.failed) {
        // Open1602: the loaded ship looks for its island at every look of the city's order, not
        // only when the whole order is through (root); it lay loaded at the Kontor for minutes.
        const std::size_t before = p.stack.size();
        pick_island(p);
        return p.stack.size() > before;
    }
    if (p.settle.active || n >= city_room(p)) {
        return refuse("settling");
    }
    // Open1602: an improved computer founds one colony after the other: the next only once the
    // last one's costs show in its income (kColonySpacingMs). Three founded within forty minutes
    // spent the gold of a lone home city, whose income then could not carry them.
    if (rivals() && n >= 2 &&
        now_ms() - p.settle.last_ms < (aggressor(p) ? kAggressorColonySpacingMs : kColonySpacingMs)) {
        return refuse("spacing");
    }
    std::vector<std::uint8_t> wanted{ware::kWineField};
    if (mode >= 2) {
        wanted.push_back(ware::kTobaccoField);
        wanted.push_back(ware::kSpiceField);
    }
    if (mode >= 3) {
        wanted.push_back(ware::kCocoaField);
        wanted.push_back(ware::kSugarField);
    }
    if (mode >= 4) {
        wanted.push_back(ware::kGold);
    }
    if (const std::uint8_t g = goal_crop(p); g != 0) {
        wanted.push_back(g);
    }
    bool all = true;
    for (const std::uint8_t crop : wanted) {
        all = all && crop_available(p, crop);
    }
    if (all && !force && !wants_room(p)) {
        return refuse("no need");
    }
    // G4b: the order asks; the plan decides which colony, if any.
    if (planned) {
        colony_plan(p, true);
        if (p.settle.plan_crop == 0 && p.settle.ship == 0) {
            return refuse("no colony plan");
        }
    }
    // Open1602: an improved computer's colony asked for the bricks load takes food when the bricks
    // are short; colony_plan keeps the ship for either load, and a home city that never held a full
    // load of bricks called and released it for hours.
    if (!classic() && !food && !colony_load_in_stock(p, false)) {
        food = true;
    }
    // Open1602: a colony without people needs bricks for its farms, not food: landed without any, some
    // built nothing for hours. It waits a while for them, then sails with what the home city has.
    if (planned && food && p.settle.ship == 0 && plans_bare_colony(p)) {
        if (colony_awaits_bricks(p)) {
            return refuse("cargo not ready");
        }
        food = !colony_load_in_stock(p, false);
    } else if (planned && p.settle.ship != 0 && plans_bare_colony(p)) {
        food = p.settle.load_food;  // what the ship was called for, though the bricks are aboard now
    }
    // Open1602 (docs/industrialist.md): a home city short of the load's wood gets another
    // woodcutter for a crop its people want now or in their next class. The one it had fed its smelter
    // to the last ton, and its colony waited five hours with 46,000 gold in hand.
    if (const City* home = home_city(p); planned && home != nullptr && home == current_city(p) &&
                                         home->stock(m_buildings.materials().wood) < colony_full_load() &&
                                         home_wants_crop(p, p.settle.plan_crop)) {
        if (const CityPlan* r = current_plan(p); r != nullptr && another_woodcutter(p, *r, "a colony waits")) {
            return true;
        }
    }
    const std::uint32_t ship = colony_ship_candidate(p);
    if (ship == 0) {
        cancel_colony_load(p, "no ship", true);
        return refuse("no ship");
    }
    if (!classic() && p.settle.ship == ship && !colony_load_in_stock(p, p.settle.load_food) && !colony_loading(p)) {
        // Called from another city's order, which does not hold the load: the ship goes back to work.
        cancel_colony_load(p, "cargo not ready", true);
        return refuse("cargo not ready");
    }
    if (p.settle.ship != ship) {
        // Open1602: an improved computer calls the ship home only once the city holds the load; the
        // original called it at once, and a city short of tools or bricks kept it idle at the Kontor
        // for good, away from every other job.
        if (!classic() && !colony_load_in_stock(p, food)) {
            return refuse("cargo not ready");
        }
        log(p, "colony (mode %u): ship %u goes home to load", mode, ship);
        // First call: the ship goes to the home city to load.
        p.settle.ship = ship;
        p.settle.load_ms = classic() ? 0 : std::max<std::uint64_t>(now_ms(), 1);
        p.settle.load_food = food;
        Ship* s = m_world.ship(ship);
        if (const City* home = home_city(p); home != nullptr && s != nullptr) {
            if (!classic() && !ship_at_city(*s, *home)) {
                // The time to load starts when the ship is home (continue_colony_load), at the latest
                // after the expected voyage: one called from fourteen minutes away never came to load.
                p.settle.load_ms += std::uint64_t{sail_seconds(p, {s->x, s->y}, city_point(*home), s)} * 1000;
            }
            send_to_city(p, *s, *home);
        }
        return true;
    }
    // Open1602: the aggressor's ship loads what it was called for, whichever city's order asks now.
    return prepare_colony_ship(p, planned_crop(p), !classic() && aggressor(p) ? p.settle.load_food : food);
}

std::uint8_t Engine::planned_crop(AiPlayer& p) {
    const std::uint8_t plan = rivals() && !p.pirates ? p.settle.plan_crop : std::uint8_t{0};
    return plan == 0 ? choose_colony_crop(p) : plan == kAnyCrop ? std::uint8_t{0} : plan;
}

bool Engine::colony_loading(AiPlayer& p) {
    // Whether the colony ship already holds part of its load.
    const Ship* ship = settle_ship(p);
    if (ship == nullptr) {
        return false;
    }
    const auto& m = m_buildings.materials();
    return ship->load(m.wood) != 0 || ship->load(m.tools) != 0 || ship->load(m.bricks) != 0;
}

std::uint32_t Engine::colony_load(std::uint32_t tons) const {
    // The original's 30 t of wood, tools and bricks (15 t of food) took a city hours to spare; two
    // thirds found a Kontor, a market and the first farms all the same.
    return classic() ? tons : tons * 2 / 3;
}

std::uint32_t Engine::colony_full_load() const {
    return colony_load(30) * kTon;
}

bool Engine::colony_load_in_stock(AiPlayer& p, bool food) {
    // The whole load in the home city: an improved computer loads all of its stock there
    // (prepare_colony_ship) and sets out as soon as the ship is home.
    const City* c = home_city(p);
    if (c == nullptr) {
        return false;
    }
    const auto& m = m_buildings.materials();
    const BuildBill goods = colony_goods(p, p.settle.plan_crop);
    // Open1602: the aggressor's home keeps its food for kFoodAheadMinutes (spare_food).
    const std::uint32_t meals = aggressor(p) ? spare_food(*c) : c->stock(m_buildings.food_ware());
    return c->stock(m.wood) >= goods.wood && c->stock(m.tools) >= goods.tools &&
           (food ? meals >= colony_load(15) * kTon : c->stock(m.bricks) >= goods.bricks);
}

bool Engine::plans_bare_colony(AiPlayer& p) {
    const City* home = home_city(p);
    if (!rivals() || p.pirates || home == nullptr || p.settle.plan_crop == 0) {
        return false;
    }
    if (gain_colony(p, p.settle.plan_crop)) {
        return true;
    }
    auto island = colony_island(p, *home, p.settle.plan_crop);
    if (!island) {
        island = colony_island(p, *home, 0);  // the search drops a crop no island grows
    }
    return island && becomes_colony(p, nullptr, free_land(*island, MapCell::kNoCity, nullptr), 0);
}

bool Engine::colony_awaits_bricks(AiPlayer& p) {
    const City* home = home_city(p);
    return home != nullptr && p.settle.plan_crop != 0 && now_ms() - p.settle.plan_ms < kColonyBricksMs &&
           home->stock(m_buildings.materials().bricks) < colony_goods(p, p.settle.plan_crop).bricks &&
           plans_bare_colony(p);
}

std::uint32_t Engine::spare_food(const City& c) const {
    // What the city keeps: its shortfall for kFoodAheadMinutes (food_behind).
    const std::uint8_t food = m_buildings.food_ware();
    const std::uint32_t made = supply(c, food);
    const std::uint32_t eaten = demand(c, food);
    const std::uint64_t keep = made < eaten ? std::uint64_t{eaten - made} * kFoodAheadMinutes : 0;
    return c.stock(food) > keep ? static_cast<std::uint32_t>(c.stock(food) - keep) : 0;
}

bool Engine::prepare_colony_ship(AiPlayer& p, std::uint8_t crop, bool food) {
    Settlement& s = p.settle;
    if (s.active) {
        pick_island(p);
        return true;
    }
    if (s.failed) {
        if (now_ms() - s.last_ms < search_pause(rivals())) {
            return false;
        }
        s.failed = false;
    }
    Ship* ship = settle_ship(p);
    City* c = current_city(p);
    if (ship == nullptr || c == nullptr) {
        return false;
    }
    const auto& m = m_buildings.materials();
    const std::uint8_t food_ware = m_buildings.food_ware();
    if (gifts() && behind(p) && !threatened(p)) {
        // The colony subsidy (cheat): one ware per call into the current city.
        bool given = true;
        if (c->stock(m.wood) < cheats().wood_below * kStockUnitsPerTon) {
            add_goods(*c, m.wood, cheats().wood * kStockUnitsPerTon);
        } else if (c->stock(m.tools) < cheats().tools_below * kStockUnitsPerTon) {
            add_goods(*c, m.tools, cheats().tools * kStockUnitsPerTon);
        } else {
            std::uint32_t inhabited = 0;
            for (const City& o : m_world.cities()) {
                inhabited += o.owner == p.player && population(o) > 0 ? 1U : 0U;
            }
            if (inhabited < 2 && c->stock(food_ware) < cheats().food_below * kStockUnitsPerTon) {
                add_goods(*c, food_ware, cheats().food * kStockUnitsPerTon);
            } else if (inhabited >= 2 && c->stock(m.bricks) < cheats().bricks_below * kStockUnitsPerTon) {
                add_goods(*c, m.bricks, cheats().bricks * kStockUnitsPerTon);
            } else {
                given = false;
            }
        }
        if (given) {
            return true;
        }
    }
    // Loading from the current city. The original loads wherever the ship is (S-097); Open1602 sends
    // the ship to the city first, an improved computer to its home city, where it called the ship.
    City* home = classic() ? nullptr : home_city(p);
    City& here = home != nullptr ? *home : *c;
    if (ship_moving(*ship)) {
        return true;
    }
    if (!ship_at_city(*ship, here)) {
        send_to_city(p, *ship, here);
        return true;
    }
    load_colony_ship(p, here, *ship, food, crop);
    return true;
}

bool Engine::load_colony_ship(AiPlayer& p, City& c, Ship& ship, bool food, std::uint8_t crop) {
    Settlement& s = p.settle;
    const auto& m = m_buildings.materials();
    const std::uint8_t food_ware = m_buildings.food_ware();
    if (!classic()) {
        // Open1602: other goods aboard go into the warehouse first; a ship whose holds were full of
        // them took no wood or tools and lay at the Kontor.
        unload_at(c, ship, true, false);
    }
    const auto load = [&](std::uint8_t w, std::uint32_t enough, std::uint32_t min_city, std::uint32_t amount) {
        // Open1602: an improved computer sets out with nine tenths too; the last ton of food was
        // eaten in town as fast as it came in, and the ship waited for it.
        if (ship.load(w) >= (classic() ? enough : enough - enough / 10)) {
            return true;
        }
        // Open1602: an improved computer loads what the city has; the original leaves it min_city, so
        // a city short of tools kept its ship waiting at the Kontor.
        const std::uint32_t stock = w == food_ware && aggressor(p) ? spare_food(c) : c.stock(w);
        if (stock >= min_city || (!classic() && stock != 0)) {
            CargoTransfer t;
            t.player = p.player;
            t.ship = ship.id;
            t.ware = w;
            t.to_ship = true;
            t.amount = classic() ? amount : std::min(stock, enough - ship.load(w));  // all at once
            // Open1602: from this city's Kontor, not another own one in reach (Fleet::transfer).
            if (!classic()) {
                t.kontor_island = c.island;
                t.kontor_city = c.index;
            }
            execute(t);
        }
        return false;
    };
    // Open1602: an improved computer sets out with two thirds of the original's load (colony_load).
    const BuildBill goods = colony_goods(p, crop);
    bool ready = load(m.wood, goods.wood, 15 * kTon, 5 * kTon);
    ready = load(m.tools, goods.tools, 18 * kTon, 5 * kTon) && ready;
    if (food) {
        ready = load(food_ware, colony_load(15) * kTon, 9 * kTon, 3 * kTon) && ready;
    }
    if (!food || plans_bare_colony(p)) {
        const bool bricks = load(m.bricks, goods.bricks, 15 * kTon, 5 * kTon);
        if (!food) {
            ready = bricks && ready;  // A food trip takes spare bricks without waiting for them.
        }
    }
    if (ready) {
        log(p, "colony ship %u loaded: wood %u tools %u bricks %u food %u", ship.id, ship.load(m.wood) / 32,
            ship.load(m.tools) / 32, ship.load(m.bricks) / 32, ship.load(food_ware) / 32);
        s.need = kColonyNeed;
        if (industrialist(p) && crop != 0) {
            // Fertility first, then the way, then the size (docs/industrialist.md): the
            // nearest island with land for a city's houses or a colony's farms, not the largest.
            s.need = std::clamp(static_cast<std::int32_t>(m_world.balance().ai_colony_below_land), kColonyFloor,
                                kColonyNeed);
        }
        s.floor = kColonyFloor;
        s.crop = crop;
        s.active = true;
        s.load_ms = 0;
    }
    return ready;
}

void Engine::continue_colony_load(AiPlayer& p) {
    // Open1602: an improved computer loads its colony ship at home every few seconds; the original
    // loaded only when the city's order asked for the colony again, and an order that moved on left
    // the ship waiting.
    Settlement& s = p.settle;
    City* home = home_city(p);
    Ship* ship = settle_ship(p);
    if (classic() || s.active || s.load_ms == 0 || home == nullptr || ship == nullptr || ship_moving(*ship)) {
        return;
    }
    if (!ship_at_city(*ship, *home)) {
        log(p, "colony ship %u: not at home yet (at %u,%u, target %d, route %d)", ship->id, unsigned{ship->x},
            unsigned{ship->y}, ship->target.empty() ? 0 : 1, ship->route.active ? 1 : 0);
        if (ship->target.empty()) {
            send_to_city(p, *ship, *home);
        }
        return;
    }
    s.load_ms = std::min(s.load_ms, std::max<std::uint64_t>(now_ms(), 1));  // home: the time to load starts
    // Open1602: the aggressor's ship called for food its home can no longer spare (spare_food) loads
    // bricks instead, once the home holds them; else it waits until colony_load_timeout frees it.
    const auto& mat = m_buildings.materials();
    const std::uint8_t food = m_buildings.food_ware();
    // The food already aboard goes back into the warehouse; without a hold for the bricks then the
    // loading is given up (drop_colony_load).
    if (aggressor(p) && s.load_food && ship->load(food) < colony_load(15) * kTon - colony_load(15) * kTon / 10 &&
        spare_food(*home) == 0 && home->stock(mat.bricks) + ship->load(mat.bricks) >= colony_full_load()) {
        log(p, "colony ship %u: its home spares no food, bricks instead", ship->id);
        if (const std::uint32_t aboard = ship->load(food); aboard != 0) {
            CargoTransfer t;
            t.player = p.player;
            t.ship = ship->id;
            t.ware = food;
            t.to_ship = false;
            t.amount = aboard;
            // Into the home's Kontor, not another own one in reach (Fleet::transfer); the
            // aggressor's only (see load_colony_ship).
            t.kontor_island = home->island;
            t.kontor_city = home->index;
            execute(t);
        }
        const bool hold = std::ranges::any_of(ship->cargo, [&](const CargoSlot& h) {
            return h.ware == mat.bricks || !assets::is_good_number(h.ware) || h.amount == 0;
        });
        if (ship->load(food) != 0 || !hold) {
            unload_at(*home, *ship, false, false);
            drop_colony_load(p, "no hold for the bricks");
            return;
        }
        s.load_food = false;
    }
    if (!load_colony_ship(p, *home, *ship, s.load_food, planned_crop(p))) {
        const auto& m = m_buildings.materials();
        log(p, "colony ship %u: loading, aboard wood %u tools %u bricks %u food %u, holds %zu", ship->id,
            ship->load(m.wood) / kTon, ship->load(m.tools) / kTon, ship->load(m.bricks) / kTon,
            ship->load(m_buildings.food_ware()) / kTon, ship->cargo.size());
    }
}

// ---------------------------------------------------------------------------------------------
// Task 0x2E: giving a city up

void Engine::task_abandon(AiPlayer& p) {
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr) {
        pop(p);
        return;
    }
    const std::uint16_t island = c->island;
    const std::uint8_t index = c->index;
    const IslandMap& map = island_of(island).map;
    // At most 25 removals per step. A refused order is skipped, and a pass that removes nothing
    // gives up: the city stays (GB-3; the original repeats the pass every step until the re-init).
    std::uint32_t done = 0;
    bool others = false;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> kontors;  // Rules::more_kontors: several
    for (std::uint32_t y = 0; y < map.height() && done < 25; ++y) {
        for (std::uint32_t x = 0; x < map.width() && done < 25; ++x) {
            const Tile t = tile(island, static_cast<std::int32_t>(x), static_cast<std::int32_t>(y));
            if (!t.valid() || t.city != index || !t.origin || t.owner != p.player) {
                continue;
            }
            if (!territory_building(m_buildings, *t.type) || t.ware == ware::kTree) {
                continue;
            }
            if (t.prod == prod::kKontor) {
                if (c->warehouse_x != x || c->warehouse_y != y) {
                    kontors.emplace_back(x, y);
                }
                continue;  // last
            }
            others = true;
            if (demolish_tile(p, static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)) != 0) {
                ++done;
            }
        }
    }
    if (others && done == 0) {
        log(p, "abandon: nothing could be demolished, the city stays");
        pop(p);
        r->flags &= ~city_flag::kAbandon;
        return;
    }
    if (others) {
        return;
    }
    // Only the Kontors are left: the stock goes on an idle ship lying there, then they go, the first
    // one last. A further one left standing would keep the city, which nobody looks after any more.
    for (const auto& [x, y] : kontors) {
        demolish_tile(p, static_cast<std::int32_t>(x), static_cast<std::int32_t>(y));
    }
    if (c->warehouse_x && c->warehouse_y) {
        demolish_tile(p, *c->warehouse_x, *c->warehouse_y);
    }
    pop(p);
    if (p.cities > 0) {
        --p.cities;
    }
    r->flags &= ~city_flag::kAbandon;
    p.has_city = false;
}

std::optional<Engine::KontorSite> Engine::further_kontor_site(const AiPlayer& p) const {
    const City* c = current_city(p);
    const assets::BuildingType* kontor = by_id(id::kKontor1);
    if (c == nullptr || kontor == nullptr) {
        return std::nullopt;
    }
    const WorldIsland& isl = island_of(p.island);
    const SeaMap& sea = m_sim.fleet().sea();
    const auto iw = static_cast<std::int32_t>(isl.map.width());
    const auto ih = static_cast<std::int32_t>(isl.map.height());
    // Steps by sea from the city's Kontors, over the water around the island: a ship farther out
    // than that is far from them anyway.
    constexpr std::int32_t kShore = 3;  // the water a Kontor serves, as open_sea_ahead's beach
    constexpr std::int32_t kMargin = kFurtherKontorSea + kShore;
    const std::int32_t x0 = static_cast<std::int32_t>(isl.x) - kMargin;
    const std::int32_t y0 = static_cast<std::int32_t>(isl.y) - kMargin;
    const std::int32_t w = iw + 2 * kMargin;
    const std::int32_t h = ih + 2 * kMargin;
    const auto at = [&](std::int32_t wx, std::int32_t wy) {
        return static_cast<std::size_t>(wy - y0) * static_cast<std::size_t>(w) + static_cast<std::size_t>(wx - x0);
    };
    std::vector<std::int32_t> steps(std::size_t(w) * std::size_t(h), -1);
    std::vector<std::pair<std::int32_t, std::int32_t>> queue;
    for (const TilePos& k : city_kontors(m_world, m_buildings, *c)) {
        const Tile t = tile(p.island, k.x, k.y);
        if (!t.valid()) {
            continue;
        }
        std::uint32_t fw = 0;
        std::uint32_t fh = 0;
        rotated_size(*t.type, isl.map.top(static_cast<std::uint32_t>(k.x), static_cast<std::uint32_t>(k.y)).rotation,
                     fw, fh);
        for (std::int32_t y = k.y - kShore; y < k.y + static_cast<std::int32_t>(fh) + kShore; ++y) {
            for (std::int32_t x = k.x - kShore; x < k.x + static_cast<std::int32_t>(fw) + kShore; ++x) {
                const std::int32_t wx = static_cast<std::int32_t>(isl.x) + x;
                const std::int32_t wy = static_cast<std::int32_t>(isl.y) + y;
                if (sea.sailable(wx, wy) && steps[at(wx, wy)] < 0) {
                    steps[at(wx, wy)] = 0;
                    queue.emplace_back(wx, wy);
                }
            }
        }
    }
    if (queue.empty()) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < queue.size(); ++i) {
        const auto [x, y] = queue[i];
        for (std::int32_t dy = -1; dy <= 1; ++dy) {
            for (std::int32_t dx = -1; dx <= 1; ++dx) {
                const std::int32_t nx = x + dx;
                const std::int32_t ny = y + dy;
                if (nx < x0 || ny < y0 || nx >= x0 + w || ny >= y0 + h || !sea.sailable(nx, ny) ||
                    steps[at(nx, ny)] >= 0) {
                    continue;
                }
                steps[at(nx, ny)] = steps[at(x, y)] + 1;
                queue.emplace_back(nx, ny);
            }
        }
    }
    // Water out of reach within the margin lies farther still.
    const auto far = [&](std::int32_t ix, std::int32_t iy) {
        const std::int32_t d = steps[at(static_cast<std::int32_t>(isl.x) + ix, static_cast<std::int32_t>(isl.y) + iy)];
        return d < 0 || d > kFurtherKontorSea;
    };
    // A beach tile only where no water within kShore of it is near a Kontor: most of the city's coast
    // never gets as far as the build rules.
    const auto far_beach = [&](std::int32_t x, std::int32_t y) {
        bool water = false;
        for (std::int32_t yy = y - kShore; yy <= y + kShore; ++yy) {
            for (std::int32_t xx = x - kShore; xx <= x + kShore; ++xx) {
                if (!sea.sailable(static_cast<std::int32_t>(isl.x) + xx, static_cast<std::int32_t>(isl.y) + yy)) {
                    continue;
                }
                if (!far(xx, yy)) {
                    return false;
                }
                water = true;
            }
        }
        return water;
    };
    constexpr std::int32_t kNear = 12;  // producers counted around a site
    const auto producers = [&](std::int32_t cx, std::int32_t cy) {
        std::int32_t n = 0;
        for (std::int32_t y = cy - kNear; y <= cy + kNear; ++y) {
            for (std::int32_t x = cx - kNear; x <= cx + kNear; ++x) {
                const Tile t = tile(p.island, x, y);
                n += t.valid() && t.origin && t.owner == p.player && t.city == p.city && t.ware != 0 &&
                             t.prod != prod::kMarket && t.prod != prod::kKontor && t.prod != prod::kHouse
                         ? 1
                         : 0;
            }
        }
        return n;
    };
    struct Best {
        KontorSite site;
        std::int32_t producers = 0;  // 0: none yet
        bool wide = false;
    } best;
    const std::int32_t before = static_cast<std::int32_t>(std::max(kontor->size_x, kontor->size_y));
    std::vector<std::uint8_t> tried(std::size_t(iw) * std::size_t(ih), 0);
    for (std::int32_t y = 0; y < ih; ++y) {
        for (std::int32_t x = 0; x < iw; ++x) {
            const Tile t = tile(p.island, x, y);
            if (!t.valid() || t.city != p.city || !beach_kind(t.kind) || !far_beach(x, y)) {
                continue;
            }
            // As task_settle_site's window: Kontors on every side of the beach tile.
            for (std::int32_t oy = y - before; oy <= y + 1; ++oy) {
                for (std::int32_t ox = x - before; ox <= x + 1; ++ox) {
                    if (!isl.map.contains(ox, oy) || tried[std::size_t(oy) * std::size_t(iw) + std::size_t(ox)] != 0) {
                        continue;
                    }
                    tried[std::size_t(oy) * std::size_t(iw) + std::size_t(ox)] = 1;
                    BuildOrder order;
                    order.player = p.player;
                    order.island = p.island;
                    order.items.push_back(BuildItem{kontor->id, ox, oy, 0, 0});
                    const BuildPlan plan = plan_build(m_world, m_buildings, order);
                    const PlannedBuild& item = plan.items.front();
                    switch (item.refusal) {
                        case BuildRefusal::None:
                        case BuildRefusal::Money:
                        case BuildRefusal::Tools:
                        case BuildRefusal::Wood:
                        case BuildRefusal::Bricks:
                            break;
                        default:
                            continue;  // the market circles (MarketReach) among them
                    }
                    if (plan.city != p.city || plan.takeover) {
                        continue;
                    }
                    std::uint32_t fw = 0;
                    std::uint32_t fh = 0;
                    rotated_size(*kontor, item.rotation, fw, fh);
                    std::pair<std::int32_t, std::int32_t> water{};
                    if (!open_sea_ahead(p.island, item.x, item.y, fw, fh, item.rotation, &water) ||
                        !far(water.first, water.second)) {
                        continue;
                    }
                    const std::int32_t n = producers(item.x + static_cast<std::int32_t>(fw) / 2,
                                                     item.y + static_cast<std::int32_t>(fh) / 2);
                    if (n == 0) {
                        continue;  // nothing there for the ships to fetch
                    }
                    const bool wide =
                        wide_sea_joined(
                            p.island)[static_cast<std::size_t>(water.second) * static_cast<std::size_t>(iw) +
                                      static_cast<std::size_t>(water.first)] != 0;
                    if (wide != best.wide ? wide : n > best.producers) {
                        best = {{item.x, item.y, item.rotation}, n, wide};
                    }
                }
            }
        }
    }
    if (best.producers == 0) {
        return std::nullopt;
    }
    return best.site;
}

}  // namespace o1602::sim::ai
