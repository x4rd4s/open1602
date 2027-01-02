// SPDX-License-Identifier: GPL-3.0-or-later
//
// The city planner of the computer players: task 5 refreshes the
// current city (Kontor settings, production switches, money) or runs the handler of its stage,
// which asks a fixed list of Needs and queues the first building that is missing.
#include <algorithm>
#include <array>
#include <limits>
#include <span>
#include <string_view>
#include <utility>

#include "ai_engine.hpp"
#include "ai_tables.hpp"
#include "ai_view.hpp"
#include "ai_war.hpp"

#include "o1602/assets/resident_classes.hpp"
#include "o1602/sim/consumption.hpp"
#include "o1602/sim/disasters.hpp"
#include "o1602/sim/goods_statistics.hpp"
#include "o1602/sim/houses.hpp"
#include "o1602/sim/mission.hpp"
#include "o1602/sim/production_cycle.hpp"
#include "o1602/sim/ships.hpp"

namespace o1602::sim::ai {

namespace {

constexpr std::uint64_t kRefreshMs = 5100;  // a refresh every 5.1 s
constexpr std::size_t kLockFromClass = 2;   // the citizens
constexpr std::int64_t kLockMoney = 0;      // improved computers lock the material only in debt
constexpr std::int64_t kUnlockMoney = 3000;
/// rises_for_milestone: the last fifth of the people an unlock level asks for counts as near.
constexpr std::uint32_t kNearMilestone = 5;
constexpr std::int64_t kLeanMoney = -1000;      // improved computers below this cut running costs
constexpr std::size_t kShedPerVisit = 4;        // producers nobody needs torn down per visit of a city
constexpr std::int64_t kShedFarMoney = -10000;  // below this whatever they refund

/// The classes up to the highest that lives in the city.
std::size_t living_classes(const City& c, std::size_t classes) {
    std::size_t top = std::min(classes, c.inhabitants.size());
    while (top != 0 && c.inhabitants[top - 1] == 0) {
        --top;
    }
    return top;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Task 5

void Engine::task_develop(AiPlayer& p) {
    if (now_ms() - p.refresh_ms >= kRefreshMs && refresh_turn(p)) {
        refresh_city(p);
        return;  // the task stays; the next step runs the stage handler
    }
    pop(p);
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr || peaceful(p)) {
        return;
    }
    if (p.yard_wanted) {
        p.yard_wanted = false;
        if (!p.yard_valid && need_shipyard(p)) {
            return;
        }
    }
    run_stage(p, *c, *r);
}

Cheats Engine::cheats() const {
    return cheats_of(m_world.balance());
}

void Engine::tutorial_money(AiPlayer& p) {
    // At most once a second, money below 3791 gets 379.
    if (now_ms() - p.refresh_ms <= 1000) {
        return;
    }
    p.refresh_ms = now_ms();
    Player& pl = player(p);
    if (pl.money < cheats().steady_below) {
        pl.money = money_plus(pl.money, std::int64_t{cheats().steady_money});
    }
}

bool Engine::peaceful(AiPlayer& p) {
    // A computer a scenario keeps quiet builds nothing while every
    // human holds a peace treaty with it and it likes each of them at least -30. Once one does not,
    // the switch goes for good.
    Player& self = player(p);
    if (!self.scenario.has(scenario_flag::kPassive)) {
        return false;
    }
    const Diplomacy& d = m_world.diplomacy();
    for (std::size_t h = 0; h < m_world.players().size(); ++h) {
        const Player& other = m_world.players()[h];
        if (other.role != PlayerRole::Human || other.status != PlayerStatus::Playing) {
            continue;
        }
        const auto b = static_cast<PlayerId>(h);
        if (d.relation(p.player, b).peace != Treaty::Signed || d.mood(m_world, p.player, b, 0, now_ms()) < -30) {
            self.scenario.flags &= ~scenario_flag::kPassive;
            log(p, "the scenario's peace is over");
            return false;
        }
    }
    return true;
}

void Engine::log_disasters(const AiPlayer& p, const City& c) {
    // Only the log: the fires and plagues burning in the city, and its inhabitants, whenever their
    // number changes, so that a measurement can count what they cost.
    if (!rivals() || !logging()) {
        return;
    }
    std::uint32_t fires = 0;
    std::uint32_t plagues = 0;
    const IslandMap& map = island_of(c.island).map;
    for (const Disaster& d : m_world.disasters()) {
        if (d.island == c.island && map.contains(d.x, d.y) && map.top(d.x, d.y).city == c.index) {
            (d.kind == Disaster::Kind::Fire ? fires : plagues) += 1;
        }
    }
    auto it = std::ranges::find_if(m_disaster_logged,
                                   [&](const DisasterLog& d) { return d.island == c.island && d.city == c.index; });
    if (it == m_disaster_logged.end()) {
        if (fires == 0 && plagues == 0) {
            return;
        }
        m_disaster_logged.push_back(DisasterLog{c.island, c.index, 0, 0});
        it = std::prev(m_disaster_logged.end());
    }
    if (it->fires != fires || it->plagues != plagues) {
        it->fires = fires;
        it->plagues = plagues;
        // With the fire brigades (Brunnen) and doctors (Klinik) its plan counts.
        const auto plan =
            std::ranges::find_if(p.plans, [&](const CityPlan& r) { return r.island == c.island && r.city == c.index; });
        const std::uint32_t brigades = plan != p.plans.end() ? plan->slots[kSlotBrunnen].count : 0U;
        const std::uint32_t doctors = plan != p.plans.end() ? plan->slots[kSlotKlinik].count : 0U;
        log(p, "city %u/%u: disasters: %u fires, %u plagues (inhabitants %llu, fire brigades %u, doctors %u)", c.island,
            c.index, fires, plagues, static_cast<unsigned long long>(population(c)), brigades, doctors);
    }
}

bool Engine::refresh_turn(AiPlayer& p) {
    // Open1602: the cities share one clock (refresh_ms). While nothing changes, their visits take the
    // same steps each time, and where these fit kRefreshMs one city took every refresh: the others
    // kept their prices, taxes and producers for minutes (docs/industrialist.md).
    CityPlan* here = rivals() && !p.pirates ? current_plan(p) : nullptr;
    if (here == nullptr) {
        return true;
    }
    // A lost city's plan stays until the next new start, and one given up is never developed.
    const auto waits = [&](const CityPlan& r) {
        const City* c = city(r.island, r.city);
        return !r.refreshed && (r.flags & city_flag::kAbandon) == 0 && c != nullptr && c->owner == p.player;
    };
    const auto end_round = [&] {
        for (CityPlan& r : p.plans) {
            r.refreshed = false;
        }
    };
    if (here->refreshed) {
        if (std::ranges::any_of(p.plans, waits)) {
            return false;
        }
        end_round();  // the cities it waited for are gone
    }
    here->refreshed = true;
    if (std::ranges::none_of(p.plans, waits)) {
        end_round();
    }
    return true;
}

void Engine::refresh_city(AiPlayer& p) {
    // Open1602: an Industrialist that lost its capital takes the best city left at once; the next
    // new start (kReinitMs) is up to an hour away. Before current_plan: it may add plans.
    if (industrialist(p) && home_city(p) == nullptr && current_city(p) != nullptr) {
        choose_home(p);
        log(p, "its capital is gone: city %u/%u takes its place", p.home_island, p.home_city);
    }
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c != nullptr && r != nullptr) {
        MaterialBudget materials;
        const bool improved = rivals() && !p.pirates;
        if (improved) {
            const auto batch =
                settling_district(p, *r) && m_buildings.first_house(1) ? growth_batch(gold_budget(p), {}) : 0U;
            materials = growth_materials(*c, *r, batch ? town_zone(p) : TownZone{}, batch);
        }
        materials.forecast.tools = std::max(materials.forecast.tools, tool_stock(p, *c, *r));
        buy_settings(p, *c, *r, materials);
        sell_settings(p, *c, improved ? materials.forecast : assets::BuildingType::BuildCost{});
        production_switches(p, *c);
        shed_producers(p, *c);
        shed_public(p, *c);
        tax_rates(p, *c);
        material_lock(p, *c);
        log_disasters(p, *c);
        doctor_gaps(p, *c, *r);
        fire_gaps(p, *c, *r);
        mine_roads(p, *c);
    }
    // Several stage lists can ask for the same mine in one tick. After an unsuccessful
    // search, try again when supplies and the city's orders are refreshed (rearm_mines).
    if (rivals()) {
        rearm_mines(p);
    }
    p.refresh_ms = now_ms();
    // The original's steady money and subsidy (cheats), on every difficulty; improved computers
    // live from what they earn, as a player does.
    if (!gifts()) {
        return;
    }
    Player& pl = player(p);
    if (pl.money < cheats().steady_below) {
        pl.money = money_plus(pl.money, std::int64_t{cheats().steady_money});
    }
    if (!threatened(p) && behind(p)) {
        subsidy(p, 1);
    }
}

void Engine::subsidy(AiPlayer& p, std::int32_t m) {
    // Money and goods into the current city while the computer is behind.
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr || !gifts()) {
        return;
    }
    Player& pl = player(p);
    if (pl.money < cheats().subsidy_poor_below) {
        pl.money = money_plus(pl.money, static_cast<std::int64_t>(cheats().subsidy_poor * m));
    } else if (pl.money < cheats().subsidy_below && civ_level(p) >= 1) {
        pl.money = money_plus(pl.money, static_cast<std::int64_t>(cheats().subsidy * m));
    }
    const auto& mat = m_buildings.materials();
    const auto u = static_cast<std::uint32_t>(m);
    if (p.score >= 1 && p.present[kSlotWoodcutter] && c->stock(mat.wood) < cheats().subsidy_wood * kStockUnitsPerTon) {
        add_goods(*c, mat.wood, cheats().subsidy_wood * kStockUnitsPerTon * u);
    }
    if (p.score >= 2 && c->stock(mat.tools) < cheats().subsidy_tools * kStockUnitsPerTon) {
        add_goods(*c, mat.tools, cheats().subsidy_tools * kStockUnitsPerTon * u);
    }
    // The bricks of the original need a score of 20, which never comes.
    if (population(*c, 2) >= 50) {
        for (const ComputerSlot& k : slots()) {
            if (k.subsidy_tons != 0 && r->slots[k.number].count > k.subsidy_above &&
                c->stock(k.subsidy_ware) < 3 * kTon &&
                (k.subsidy_people == 0 || population(*c, k.subsidy_class) >= k.subsidy_people)) {
                add_goods(*c, k.subsidy_ware, k.subsidy_tons * kTon * u);
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Kontor settings and production switches

std::uint32_t Engine::tool_stock(const AiPlayer& p, const City& c, const CityPlan& r) const {
    const auto tools = (population(c) >= 2 && r.slots[kSlotToolsmith].count == 0) ? 20U * kTon : 10U * kTon;
    return rivals() && !p.pirates ? tool_floor(tools, r.slots[kSlotHouses].count) : tools;
}

std::uint32_t Engine::buy_limit(std::uint32_t target) noexcept {
    return target + target / 4;
}

void Engine::buy_settings(AiPlayer& p, City& c, CityPlan& r, const MaterialBudget& budget) {
    const auto& materials = budget.forecast;
    if (!c.warehouse_x || !c.warehouse_y) {
        return;
    }
    if (kontor_level(c) == 0) {
        if (restores_kontor(p)) {
            buy_for_kontor(p, c);
        }
        return;
    }
    const Tile k = tile(c.island, *c.warehouse_x, *c.warehouse_y);
    const std::uint32_t max_entries = k.valid() ? k.type->max_wares2 : 0;
    std::vector<Want> wanted;
    std::uint32_t counted = 0;
    // Open1602: the Industrialist, while its gold lasts, by what its next rise will use.
    const bool plans_rise =
        industrialist(p) && living_classes(c, c.inhabitants.size()) > kLockFromClass && !heading_for_debt(p);
    const auto use = [&](std::uint8_t w) { return plans_rise ? rise_use(c, w) : demand(c, w); };
    constexpr std::array goods{ware::kAlcohol, ware::kTobaccoGoods, ware::kSpices, ware::kCocoa, ware::kClothes};
    const auto want = [&](std::uint8_t w, std::uint32_t target, bool counts = true) {
        if (counts && counted >= max_entries) {
            return;
        }
        if (std::any_of(wanted.begin(), wanted.end(), [&](const Want& x) { return x.ware == w; })) {
            return;  // already wanted, by an improved computer's need
        }
        // What holds the city's rise, up to the stock that ends the pause (pause_stock).
        target = std::max(target, pause_stock(p, c, w));
        // Open1602: an improved computer counts what its building sites have not reserved, as the
        // trader does, who brings the limit on top of the reservations.
        // Residents' goods that own ships bring in time need no bid, whichever rule below asks for them.
        if ((rivals() && !p.pirates ? c.available(w) : c.stock(w)) < target &&
            (std::ranges::count(goods, w) == 0 || !own_freight_covers(p, c, w, use(w), target))) {
            wanted.push_back({w, buy_limit(target)});
            counted += counts ? 1U : 0U;
        }
    };
    // Luxury goods by demand: ten minutes' worth, at least 21 t (below 20 t it is raised, as in the original).
    const auto lux = [&](std::uint8_t w, std::uint32_t factor) {
        std::uint32_t t = factor * use(w);
        if (t < 20 * kTon) {
            t = 21 * kTon;
        }
        return t;
    };
    const std::uint8_t food = m_buildings.food_ware();
    const auto& m = m_buildings.materials();
    const std::uint32_t civ = civ_level(p);
    if (r.stage == stage::kTimber) {
        set_buying(p, c, wanted);  // nothing: it brought what its foresters take
        return;
    }
    if (r.stage != stage::kColony) {
        want(food, std::max(8 * use(food), std::uint32_t{8 * kTon}));
    }
    const auto wood = r.slots[kSlotSmelter].count < 2 ? 20U * kTon : 0U;
    const auto bricks = r.slots[kSlotStonemason].count < 2 ? (civ + 1) * 10 * kTon : 0U;
    // Retain the early tools bid for a new lot. A waiting ascent at any tier can
    // also bid full price for the specific materials it lacks.
    const auto* house = by_id(id::kHouse);
    const auto* settler = m_buildings.first_house(1);
    const auto material = [&](std::uint8_t w, std::uint32_t target, std::uint64_t urgent) {
        want(w, target);
        if (rivals() && !p.pirates && !wanted.empty() && wanted.back().ware == w && c.available(w) < urgent) {
            wanted.back().urgent = true;
        }
    };
    const auto tools = house && settler ? std::uint64_t{house->build_cost.tools} + settler->build_cost.tools : 0;
    const auto urgent_tools = std::max<std::uint64_t>(tools, budget.keep.tools);
    const auto smith_covers_gap = [&] {
        const auto stock = c.available(m.tools);
        if (!industrialist(p) || !r.slots[kSlotToolsmith].count || stock < urgent_tools || tools_critical(c, m.tools) ||
            stock >= materials.tools || tool_link(c.available(ware::kIron), c.available(ware::kOre)) == kSlotIronMine) {
            return false;
        }
        // Only actual local output can replace purchases. Deduct construction, sales and freight.
        const auto recent = c.ledger.totals(m.tools, GoodsLedger::kQuarterMinutes);
        return recent.of(GoodsFlow::Produced) >= recent.out() + (materials.tools - stock);
    };
    // A colony without people waits for the own ship that brings enough. It goes on bidding while
    // that ship is still empty and the tools for the next building are missing.
    const auto ship_covers_gap = [&] {
        if (!industrialist(p) || population(c) != 0) {
            return false;
        }
        const Inbound in = inbound(p, c, m.tools);
        const std::uint64_t stock = c.available(m.tools);
        return in.total != 0 && stock + in.total >= materials.tools && stock + in.aboard >= urgent_tools;
    };
    if (!smith_covers_gap() && !ship_covers_gap()) {
        material(m.tools, materials.tools, urgent_tools);
    }
    material(m.wood, std::max(wood, materials.wood), budget.keep.wood);
    material(m.bricks, std::max(bricks, materials.bricks), budget.keep.bricks);
    if (materials.cannons) {
        want(m.cannons, materials.cannons);
    }
    if (population(c) >= 25) {
        want(ware::kCloth, std::max(8 * demand(c, ware::kCloth), std::uint32_t{10 * kTon}));
    }
    if (rivals()) {
        // Open1602: an improved computer buys the goods its people use and it makes too little of
        // as soon as they use them, the one that runs out first ahead, before ore and iron take the
        // Kontor's few buying places: alcohol came last and its settlers went without for hours.
        struct Lack {
            std::uint8_t ware;
            std::uint64_t lasts;  ///< stock * 256 / demand
        };
        std::vector<Lack> lacks;
        for (const std::uint8_t w : goods) {
            const std::uint32_t used = use(w);
            if (used != 0 && supply(c, w) < used) {
                lacks.push_back({w, std::uint64_t{c.stock(w)} * 256 / used});
            }
        }
        std::stable_sort(lacks.begin(), lacks.end(), [](const Lack& a, const Lack& b) { return a.lasts < b.lasts; });
        for (const Lack& l : lacks) {
            want(l.ware, lux(l.ware, 10));
        }
        // A good that holds the rise and that no other rule asks for yet (jewellery).
        if (plans_rise && c.material_lock) {
            for (const std::uint8_t w : rise_lacks(c)) {
                want(w, 0);
            }
        }
    }
    if (population(c, 1) >= 170) {
        if (player(p).money > 2000) {
            // Open1602: with its veins running low, twice as much in store before they are gone.
            const std::uint32_t more = ore_running_out(p) ? 2U : 1U;
            want(ware::kOre, more * (r.slots[kSlotSmelter].count != 0 ? 15U : 10U) * kTon);
            want(ware::kIron, more * (r.slots[kSlotToolsmith].count != 0 ? 15U : 10U) * kTon);
        }
        want(ware::kSpices, lux(ware::kSpices, 10));
        want(ware::kTobaccoGoods, lux(ware::kTobaccoGoods, 10));
        want(ware::kAlcohol, lux(ware::kAlcohol, 10));
    }
    if (population(c, 2) >= 350) {
        want(ware::kCocoa, lux(ware::kCocoa, 10));
    }
    if (population(c, 3) >= 400) {
        want(ware::kClothes, lux(ware::kClothes, 10));
        if (c.stock(ware::kGold) < 11 * kTon && counted < max_entries) {
            wanted.push_back({ware::kGold, 13 * kTon + 3 * kTon / 4});
            ++counted;
        }
        want(ware::kJewellery, lux(ware::kJewellery, 4), false);
    }
    set_buying(p, c, wanted);
}

bool Engine::restores_kontor(const AiPlayer& p) const {
    // Open1602 (issue 1038): as a player does. The original's gets the goods as gifts (subsidy) and
    // builds only from its second stage on.
    return rivals() && !p.pirates;
}

bool Engine::wood_first(AiPlayer& p, const City& c, const CityPlan& r) {
    // Open1602 (issue 1044): a city without wood and woodcutter builds a woodcutter, which takes no
    // wood, before all else. The orders ask for one after buildings that wait for wood, or not at
    // all, so the city waited for a trader to bring wood. A colony is supplied by ship while its
    // Kontor stands.
    if (!rivals() || p.pirates) {
        return false;
    }
    const Tile kontor = c.warehouse_x && c.warehouse_y ? tile(c.island, *c.warehouse_x, *c.warehouse_y) : Tile{};
    const bool razed = kontor.valid() && kontor.prod == prod::kKontor && kontor.type->destroyed;
    const assets::BuildingType* next = by_id(razed ? id::kontor(1) : std::uint32_t{id::kMarket});
    if (next == nullptr || (r.stage == stage::kColony && !razed)) {
        return false;
    }
    if (r.slots[kSlotWoodcutter].count == 0 && c.stock(m_buildings.materials().wood) < next->build_cost.wood) {
        const std::size_t before = p.stack.size();
        (void)need(p, kSlotWoodcutter, 1);
        if (p.stack.size() > before) {
            log(p, "city %u/%u: no wood, a woodcutter first", r.island, r.city);
            return true;
        }
    }
    // A razed Kontor comes next (kontor_restore): the order would spend its wood and tools.
    return razed && !affordable(p, c, *next);
}

void Engine::buy_for_kontor(AiPlayer& p, const City& c) {
    // Open1602 (issue 1038): a razed Kontor still trades, but the computer bought nothing there: a
    // city that lacked the wood or tools for a new one had none for good, whatever gold it had.
    const assets::BuildingType* kontor = by_id(id::kontor(1));
    const Tile razed = tile(c.island, *c.warehouse_x, *c.warehouse_y);
    if (kontor == nullptr || !razed.valid() || razed.prod != prod::kKontor) {
        return;
    }
    const auto& m = m_buildings.materials();
    const auto& cost = kontor->build_cost;
    std::vector<Want> wanted;
    for (const auto& [ware, need] :
         {std::pair{m.tools, cost.tools}, std::pair{m.wood, cost.wood}, std::pair{m.bricks, cost.bricks}}) {
        if (c.stock(ware) < need && wanted.size() < razed.type->max_wares2) {
            wanted.push_back({ware, buy_limit(need)});
        }
    }
    set_buying(p, c, wanted);
}

void Engine::set_buying(AiPlayer& p, const City& c, std::span<const Want> wanted) {
    const auto& m = m_buildings.materials();
    for (const std::uint8_t w : m_world.goods().trade_wares()) {
        const City::Trade* t = c.trade_of(w);
        const auto it = std::find_if(wanted.begin(), wanted.end(), [&](const Want& x) { return x.ware == w; });
        TradeSetting s;
        s.player = p.player;
        s.island = c.island;
        s.city = c.index;
        s.ware = w;
        if (it == wanted.end()) {
            if (t != nullptr && t->buy) {
                s.mode = TradeSetting::Mode::None;
                execute(s);
            }
            continue;
        }
        // The original writes the limit only when it switches buying on (S-101); Open1602 keeps it
        // up to date. The original lets ships sell beyond the storage room (S-075), Open1602 does
        // not: a limit above the room would show the ware as wanted to visiting ships although
        // the full Kontor takes none, so it never asks for more than the room.
        const std::uint32_t limit = c.capacity != 0 ? std::min(it->limit, c.capacity) : it->limit;
        // The full price of an urgent purchase goes back to the default once it is no longer
        // urgent: buying switched off and on again takes the default price.
        const std::uint16_t full = trade_price_range(m_world, w).max;
        const bool lower = rivals() && !p.pirates && (w == m.tools || w == m.wood || w == m.bricks) && !it->urgent &&
                           t != nullptr && t->buy && full != 0 && t->buy_price == full;
        if (lower) {
            s.mode = TradeSetting::Mode::None;
            execute(s);
        }
        if (lower || t == nullptr || !t->buy || t->limit != limit || (it->urgent && t->buy_price != full)) {
            s.mode = TradeSetting::Mode::Buy;
            s.amount = limit;
            if (it->urgent) {
                s.price = full;
            }
            execute(s);
        }
    }
}

std::uint32_t Engine::resident_floor(const AiPlayer& p, const City& c, std::uint8_t w) const {
    if (w == ware::kJewellery) {
        return 25 * kTon;
    }
    if (w == ware::kCloth) {
        return 17 * kTon;
    }
    // Open1602: an improved rival keeps also what its houses will use once they rise (demand_ahead),
    // the store ascent_ready waits for.
    return std::max(15 * (rivals() ? planned_use(p, c, w) : demand(c, w)), std::uint32_t{17 * kTon});
}

std::uint32_t Engine::resident_keep(AiPlayer& p, const City& c, std::uint8_t w) {
    const std::uint64_t floor = resident_floor(p, c, w);
    if (!keeps_booked(p, c, w)) {
        return static_cast<std::uint32_t>(floor);
    }
    // Sold as well, what own ships still load here would come out of the people's reserve. Of a good
    // they do not use yet a run leaves only supply_reserve (own_spare), and so may a sale. The limit
    // leaves room for what is added to a Kontor's keep in 32 bits (Fleet::move_goods).
    const auto loads = booked(p, c, w);
    const auto keep = demand(c, w) != 0 ? floor + loads : std::max(floor, loads + supply_reserve(w));
    const std::uint64_t most = std::numeric_limits<std::int32_t>::max();
    return static_cast<std::uint32_t>(std::min(keep, most));
}

void Engine::sell_settings(AiPlayer& p, City& c, const assets::BuildingType::BuildCost& materials) {
    // A player offers what is spare from the first day; without it a town short of gold and tools never recovered.
    if (!player(p).unlocked(infra::kLevel2C) && !industrialist(p)) {
        return;
    }
    if (kontor_level(c) == 0 || !c.warehouse_x || !c.warehouse_y) {
        return;
    }
    const Tile k = tile(c.island, *c.warehouse_x, *c.warehouse_y);
    const std::uint32_t max_entries = k.valid() ? k.type->max_wares : 0;
    struct Offer {
        std::uint8_t ware;
        std::uint32_t keep;
    };
    std::vector<Offer> offers;
    std::uint32_t counted = 0;
    const auto offer = [&](std::uint8_t w, std::uint32_t keep, std::uint32_t above, bool counts = true) {
        if (counts && counted >= max_entries) {
            return;
        }
        const City::Trade* t = c.trade_of(w);
        if (t != nullptr && t->buy) {
            return;  // never sells what it buys
        }
        const auto stock = w == m_buildings.materials().tools && industrialist(p) ? c.available(w) : c.stock(w);
        if (stock > above) {
            offers.push_back({w, keep});
            counted += counts ? 1U : 0U;
        }
    };
    const std::uint32_t civ = civ_level(p);
    struct Lux {
        std::uint8_t ware;
        std::uint8_t slot;
    };
    constexpr std::array<Lux, 5> kLux{{{ware::kTobaccoGoods, kSlotTobaccoGoods},
                                       {ware::kSpices, kSlotSpices},
                                       {ware::kAlcohol, kSlotAlcohol},
                                       {ware::kCocoa, kSlotCocoa},
                                       {ware::kClothes, kSlotTailor}}};
    for (const Lux& l : kLux) {
        if (p.present[l.slot]) {
            const std::uint32_t keep = resident_keep(p, c, l.ware);
            offer(l.ware, keep, keep + 8 * kTon);
        }
    }
    const auto& m = m_buildings.materials();
    const auto offer_material = [&](std::uint8_t w, std::uint32_t forecast) {
        auto keep = std::max<std::uint32_t>((civ + 1) * 15 * kTon, forecast);
        if (const CityPlan* r = current_plan(p); w == m.tools && r != nullptr && tools_pay(p) && heading_for_debt(p)) {
            keep = std::min(keep, tool_stock(p, c, *r));  // its gold runs out: the tools bring some
        }
        if (w == m.tools && industrialist(p)) {
            const auto stock = c.available(w);
            if (stock <= keep || c.ledger.totals(w, GoodsLedger::kMinutes).of(GoodsFlow::Produced) == 0) {
                return;
            }
            keep += tools_for_colonies(p, c);
            if (stock <= keep) {
                return;
            }
            // A ship already bound here has first claim on the surplus.
            keep = stock - unbooked(p, c, w, stock - keep, 0);
        }
        offer(w, keep, keep + 8 * kTon);
    };
    if (p.present[kSlotToolsmith]) {
        offer_material(m.tools, materials.tools);
    }
    offer(ware::kOre, (civ + 1) * 10 * kTon, (civ + 1) * 10 * kTon + 8 * kTon);
    offer(ware::kIron, (civ + 1) * 15 * kTon, (civ + 1) * 15 * kTon + 8 * kTon);
    offer(ware::kGold, 25 * kTon, 30 * kTon);
    const auto jewellery = resident_keep(p, c, ware::kJewellery);
    offer(ware::kJewellery, jewellery, jewellery + 5 * kTon);
    const auto cloth = resident_keep(p, c, ware::kCloth);
    offer(ware::kCloth, cloth, cloth + 8 * kTon);
    offer_material(m.bricks, materials.bricks);
    offer_material(m.wood, materials.wood);
    const std::uint8_t food = m_buildings.food_ware();
    const auto meals = resident_keep(p, c, food);
    offer(food, meals, meals + 8 * kTon, false);
    for (const std::uint8_t w : m_world.goods().trade_wares()) {
        const City::Trade* t = c.trade_of(w);
        const auto it = std::find_if(offers.begin(), offers.end(), [&](const Offer& x) { return x.ware == w; });
        TradeSetting s;
        s.player = p.player;
        s.island = c.island;
        s.city = c.index;
        s.ware = w;
        if (it == offers.end()) {
            if (t != nullptr && t->sell) {
                s.mode = TradeSetting::Mode::None;
                execute(s);
            }
            continue;
        }
        if (t == nullptr || !t->sell || t->keep != it->keep) {
            s.mode = TradeSetting::Mode::Sell;
            s.amount = it->keep;
            execute(s);
        }
    }
}

std::int64_t Engine::stage_gold(std::uint32_t gold) const {
    // The original's computers hoard their gold before a city moves on, which the steady money
    // makes easy. Improved computers live from their taxes and trade and move on with a part of it,
    // as a player does, who puts what comes in back into the city.
    return rivals() ? std::int64_t{gold} * m_world.balance().ai_rival_money_percent / 100 : std::int64_t{gold};
}

void Engine::tax_rates(AiPlayer& p, City& c) {
    // Improved computers set their taxes as a player does (chosen_tax). The original's computers
    // keep the normal rate.
    if (!rivals()) {
        return;
    }
    const auto& classes = m_buildings.resident_classes();
    const bool broke = tax_broke(p);
    for (std::size_t k = 0; k < classes.size() && k < c.tax_rate.size() && k < c.inhabitants.size(); ++k) {
        if (c.inhabitants[k] == 0) {
            continue;
        }
        const std::uint8_t chosen = chosen_tax(c, k, broke, player(p).money);
        if (c.tax_rate[k] != chosen) {
            c.tax_rate[k] = chosen;
            if (k < c.satisfaction.size()) {
                c.satisfaction[k] = satisfaction_of(c, classes[k], chosen);
            }
            log(p, "city %u/%u: tax of class %zu at %u", c.island, c.index, k, unsigned{chosen});
        }
    }
}

bool Engine::tax_broke(const AiPlayer& p) const {
    // Only in debt does a computer tax its people below full content: a city at 120 stops growing,
    // and with little gold but no debt it kept that rate for hours.
    return player(p).money < 0 && net_income(p) < 0;
}

std::uint8_t Engine::chosen_tax(const City& c, std::size_t k, bool broke, std::int64_t money,
                                std::uint8_t given) const {
    // As high as class `k` stays fully content, as a player sets it while the face still smiles:
    // growth goes on, and the next step would stop it. The step is the player's (+/- in the city
    // window); the rate is looked at again on every plan, so a falling supply lowers it at once.
    // Short of money, a class that is fully supplied pays up to where it is just content enough not
    // to move out; with money to spare, a class short of goods pays less so that it still grows.
    constexpr std::uint8_t kNormal = 128;
    constexpr std::uint8_t kStep = 4;
    constexpr std::uint8_t kStable = 112;  // above the 107 below which houses lose people
    const assets::ResidentClass& resident_class = m_buildings.resident_classes()[k];
    std::uint64_t goods = 0;
    for (const assets::ResidentClass::Need& n : resident_class.needs) {
        goods += (given != 0 && n.ware == given) || n.ware >= c.supply.size() ? kFullSupply : c.supply[n.ware].ratio;
    }
    const auto content = [&](std::uint32_t rate) {
        return satisfaction_for(goods, c, resident_class,
                                static_cast<std::uint8_t>(std::min<std::uint32_t>(rate, 255)));
    };
    std::uint32_t rate = CityOrder::kMinTax;
    for (std::uint32_t r = CityOrder::kMinTax; r <= CityOrder::kMaxTax; r += kStep) {
        if (content(r) >= kFullSupply) {
            rate = r;
        }
    }
    if (rate < kNormal) {
        rate = money >= 4000 ? std::max<std::uint32_t>(rate, kNormal - 32) : kNormal;
    }
    if (broke) {
        for (std::uint32_t r = rate + kStep; r <= CityOrder::kMaxTax; r += kStep) {
            if (content(r) >= kStable) {
                rate = r;
            }
        }
    }
    return static_cast<std::uint8_t>(rate);
}

void Engine::material_lock(AiPlayer& p, City& c) {
    if (!rivals()) {
        return;
    }
    // Ascents stop until the stock pays for the mine (rearm_mines).
    if (const CityPlan* r = current_plan(p); r != nullptr && saving_for_mine(p, c, *r)) {
        if (!c.material_lock) {
            set_material_lock(p, c, true);
        }
        return;
    }
    // Nobody rises in a city without people: the lock kept for its mine goes with the hold.
    if (industrialist(p) && population(c) == 0) {
        if (c.material_lock) {
            set_material_lock(p, c, false);
        }
        return;
    }
    // docs/industrialist.md: just enough houses rise for a milestone, short of goods or not:
    // the deep ore mine ends the buying of tools, and those make the goods.
    if (rises_for_milestone(p, c)) {
        if (c.material_lock) {
            log(p, "city %u/%u: a few houses rise for a milestone", c.island, c.index);
            set_material_lock(p, c, false);
        }
        return;
    }
    // An Industrialist's city also holds its ascents, gold or not, while its top class (citizens
    // or above) has gone short of a good for a quarter of an hour that ships rather than its own
    // workshops bring. Every city, not only the growth capital: at phase 900 the capital by land
    // was the colony while the home's merchants ran out of cloth (supply-hold.md). Restored
    // deliveries free it. So too, before anybody goes short, while the next rise would run out of
    // food or a good (rise_unsupplied).
    if (supply_hold(p, c)) {
        if (!c.material_lock) {
            set_material_lock(p, c, true);
        }
        return;
    }
    // Houses that rise without the goods of their class only lose their people again, and with
    // them the taxes that pay for the city. So the material stays locked while the city has no
    // food left, or none of a good that its classes from the citizens on want and that it does
    // not make enough of itself. Only in debt: a computer with gold in
    // hand lets its city grow and builds or buys what is missing. A lock holds until the gold is back above 3000.
    if (player(p).money >= (c.material_lock ? kUnlockMoney : kLockMoney)) {
        if (c.material_lock) {
            set_material_lock(p, c, false);
        }
        return;
    }
    const std::uint8_t food = m_buildings.food_ware();
    bool lack = c.stock(food) < kTon;
    const auto& classes = m_buildings.resident_classes();
    for (std::size_t k = kLockFromClass; !lack && k < classes.size() && k < c.inhabitants.size(); ++k) {
        if (c.inhabitants[k] == 0) {
            continue;
        }
        for (const assets::ResidentClass::Need& n : classes[k].needs) {
            if (c.stock(n.ware) < kTon && supply(c, n.ware) < demand(c, n.ware)) {
                lack = true;
                break;
            }
        }
    }
    if (lack != c.material_lock) {
        set_material_lock(p, c, lack);
    }
}

bool Engine::rises_for_milestone(const AiPlayer& p, const City& c) const {
    if (!industrialist(p) || &c != growth_capital(p) || player(p).money < 0) {
        return false;
    }
    const auto plan =
        std::ranges::find_if(p.plans, [&](const CityPlan& r) { return r.island == c.island && r.city == c.index; });
    if (plan == p.plans.end() || rise_gap(c, m_buildings.food_ware()) != 0) {
        return false;  // people who would starve bring no milestone
    }
    // Whether a few houses are all that lacks for unlock level `n`: not so many that their goods come
    // first, and none once there are enough of them, which only have to fill.
    const auto near = [&](std::uint32_t n) {
        const auto& levels = m_buildings.infra_levels();
        if (n == 0 || n >= levels.size() || player(p).unlocked(n)) {
            return false;
        }
        std::uint32_t housed = 0;
        for (const House& h : m_world.houses()) {  // ai-view: eigen: only the current city's houses
            if (h.island == c.island && h.city == c.index && h.resident_class >= levels[n].resident_class) {
                housed += m_sheet.max_per_house(h.resident_class);
            }
        }
        const std::uint32_t wanted = levels[n].min_inhabitants;
        return housed < wanted && housed + wanted / kNearMilestone >= wanted;
    };
    // The deep ore mine, for a toolsmith without a mine whose only vein lies too deep for now.
    const assets::BuildingType* deep = by_id(id::kOreMineDeep);
    if (deep != nullptr && plan->slots[kSlotToolsmith].count != 0 && plan->slots[kSlotIronMine].count == 0 &&
        !has_ore_vein(p, c) &&
        std::ranges::any_of(island_of(c.island).header.deposits,
                            [](const auto& d) { return d.ware == ware::kOre && d.kind == 0 && d.amount > 0; }) &&
        (near(deep->infra) || near(infra::kLevel3F))) {
        return true;
    }
    // The big shipyard, for a city with the small one.
    const assets::BuildingType* yard = by_id(id::kShipyardBig);
    return yard != nullptr && plan->slots[kSlotShipyard].count == 1 && near(yard->infra);
}

bool Engine::supply_hold(const AiPlayer& p, const City& c) const {
    if (!industrialist(p)) {
        return false;
    }
    const auto& classes = m_buildings.resident_classes();
    const std::size_t top = living_classes(c, classes.size());
    // From the citizens on, as the debt lock: below, the stages that build the city's first
    // workshops wait for the very ascents a hold would stop (phase 0 stalled at six settlers).
    if (top <= kLockFromClass) {
        return false;
    }
    for (const assets::ResidentClass::Need& n : classes[top - 1].needs) {
        // A lock holds through one delivery that fills the ratio for a moment: at phase 900 the
        // merchants rose from 300 to 389 in the four minutes such a delivery freed (supply-hold.md).
        if (n.ware == m_buildings.food_ware() || n.ware >= c.supply.size() ||
            (!c.material_lock && c.supply[n.ware].ratio >= kFullSupply)) {
            continue;
        }
        // Short over the quarter, and ships brought more than the city made. A good that
        // nothing brings is no supply to protect: a first citizen house without spices held
        // phase 600 for an hour (supply-hold.md).
        const FlowTotals t = c.ledger.totals(n.ware, GoodsLedger::kQuarterMinutes);
        if (t.of(GoodsFlow::Demand) > t.of(GoodsFlow::Residents) &&
            t.production() < t.of(GoodsFlow::Bought) + t.of(GoodsFlow::ShippedIn)) {
            return true;
        }
    }
    return rise_unsupplied(p, c);
}

std::size_t Engine::rising_classes(const City& c) const {
    const auto& classes = m_buildings.resident_classes();
    const std::size_t top = living_classes(c, classes.size());
    if (top == 0 || top >= classes.size()) {
        return top;
    }
    const auto& homes = m_world.houses();  // ai-view: eigen: only the current city's houses
    const bool open = std::ranges::any_of(homes, [&](const House& h) {
        return h.island == c.island && h.city == c.index && std::size_t{h.resident_class} + 1 == top &&
               has_services(h, m_buildings, static_cast<std::uint8_t>(top));
    });
    return open ? top + 1 : top;
}

std::uint32_t Engine::rise_use(const City& c, std::uint8_t w) const {
    const bool food = w == m_buildings.food_ware();
    const auto need = [&](std::size_t k) { return food ? m_sheet.food_need() : m_sheet.need_amount(k, w); };
    const std::size_t n = rising_classes(c);
    std::uint64_t more = 0;
    for (std::size_t k = 1; k < n; ++k) {
        const std::uint64_t before = m_sheet.max_per_house(k - 1);
        const std::uint64_t after = m_sheet.max_per_house(k);
        const std::uint64_t risers = k - 1 < c.inhabitants.size() ? c.inhabitants[k - 1] / 2 : 0;
        const std::uint64_t filled = before != 0 && after > before ? risers * after / before : risers;
        const std::uint64_t used = risers * need(k - 1);
        more += std::max(filled * need(k), used) - used;
    }
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(std::uint64_t{demand(c, w)} + Sheet::per_minute(more),
                                                              std::numeric_limits<std::uint32_t>::max()));
}

std::uint32_t Engine::planned_use(const AiPlayer& p, const City& c, std::uint8_t w) const {
    const std::uint32_t ahead = demand_ahead(c, w);
    return industrialist(p) && living_classes(c, c.inhabitants.size()) > kLockFromClass
               ? std::max(ahead, rise_use(c, w))
               : ahead;
}

std::uint64_t Engine::reliable_imports(const City& c, std::uint8_t w) {
    // The lower of the last half hour's and the last hour's average: one lucky delivery counts for
    // little, and a seller or a route that stopped for nothing after half an hour.
    const auto rate = [&](std::uint32_t minutes) -> std::uint64_t {
        const FlowTotals t = c.ledger.totals(w, minutes);
        return t.minutes != 0 ? (t.of(GoodsFlow::Bought) + t.of(GoodsFlow::ShippedIn)) / t.minutes : 0;
    };
    return std::min(rate(kFoodAheadMinutes), rate(GoodsLedger::kMinutes));
}

std::uint32_t Engine::rise_gap(const City& c, std::uint8_t w) const {
    // Open1602 (docs/industrialist.md): 28 houses rose to
    // merchants on the same lots, food use went from 146 to 177 t in ten minutes against 130 made,
    // and only the stock hid it. So the forecast of the next rise is held against what the city
    // makes and what reliably arrives. The rise stops while the stock, not growing, carries the
    // difference for less than a quarter of an hour (at most a quarter of the Kontor, as in
    // ascent_ready), and goes on once covered, at that stock while it grows, or at twice that.
    if (c.ledger.minutes_closed() < GoodsLedger::kQuarterMinutes) {
        return 0;
    }
    const std::uint64_t made = supply(c, w);
    // A good that nothing made or brought within the hour is no supply to protect: a first
    // citizen house without spices held a city until it was lost (supply-hold.md). ascent_ready
    // asks for it before the class's first public building.
    if (w != m_buildings.food_ware() && made == 0 && c.ledger.totals(w, GoodsLedger::kMinutes).in() == 0) {
        return 0;
    }
    const std::uint64_t use = rise_use(c, w);
    const std::uint64_t comes = made + reliable_imports(c, w);
    if (comes >= use) {
        return 0;
    }
    const auto enough = static_cast<std::uint32_t>(
        std::min<std::uint64_t>((use - comes) * GoodsLedger::kQuarterMinutes, c.capacity / 4));
    const bool grows = stock_change(c, w, GoodsLedger::kQuarterMinutes) > 0;
    if (!c.material_lock) {
        return c.stock(w) < enough && !grows ? enough : 0;
    }
    // A good nobody uses yet does not drain while the rise waits, and its runs bring no more:
    // 49 t of cocoa held a city for two hours.
    const std::uint32_t until = grows || demand(c, w) == 0 ? enough : 2 * enough;
    return c.stock(w) < until ? until : 0;
}

std::vector<std::uint8_t> Engine::rise_lacks(const City& c) const {
    const auto& classes = m_buildings.resident_classes();
    const std::uint8_t food = m_buildings.food_ware();
    std::vector<std::uint8_t> lacks;
    if (rise_gap(c, food) != 0) {
        lacks.push_back(food);
    }
    // Goods as in ascent_ready: one the class is content without, at the normal tax, holds nothing.
    // Held for tobacco alone, a content capital stood at fifty merchants for five hours.
    const std::size_t n = rising_classes(c);
    for (std::size_t k = std::min(n, living_classes(c, classes.size())); k != 0 && k <= n; ++k) {
        std::vector<std::uint8_t> missing;
        for (const assets::ResidentClass::Need& need : classes[k - 1].needs) {
            if (need.ware != food && rise_gap(c, need.ware) != 0) {
                missing.push_back(need.ware);
            }
        }
        if (!missing.empty() && !content_at(c, classes[k - 1], missing.size(), kFullSupply)) {
            lacks.insert(lacks.end(), missing.begin(), missing.end());
        }
    }
    return lacks;
}

bool Engine::rise_unsupplied(const AiPlayer& p, const City& c) const {
    const std::vector<std::uint8_t> lacks = rise_lacks(c);
    if (!lacks.empty() && !c.material_lock) {
        const std::uint8_t w = lacks.front();
        log(p, "city %u/%u: its next rise would run out of ware %u (use %u, made %u, brought %llu, stock %u)", c.island,
            c.index, unsigned{w}, rise_use(c, w), supply(c, w), static_cast<unsigned long long>(reliable_imports(c, w)),
            c.stock(w));
    }
    return !lacks.empty();
}

std::uint32_t Engine::pause_stock(const AiPlayer& p, const City& c, std::uint8_t w) const {
    // Ships and bids stopped at their own targets, below the stock the pause waits for: only a
    // stock that happened to grow ended it.
    if (!c.material_lock || !industrialist(p) || living_classes(c, c.inhabitants.size()) <= kLockFromClass ||
        heading_for_debt(p)) {
        return 0;
    }
    const std::uint32_t until = rise_gap(c, w);
    return until != 0 && std::ranges::count(rise_lacks(c), w) != 0 ? until : 0;
}

bool Engine::rise_food_behind(const AiPlayer& p, const City& c) const {
    // food_behind for the people the next rise brings: the farms come before them, while the gold
    // lasts. Not only with an income: the pause (rise_unsupplied) holds the houses that would pay it.
    if (!industrialist(p) || living_classes(c, c.inhabitants.size()) <= kLockFromClass || player(p).money < 0 ||
        heading_for_debt(p)) {
        return false;
    }
    const std::uint8_t food = m_buildings.food_ware();
    const std::uint64_t made = supply(c, food);
    const std::uint64_t use = rise_use(c, food);
    return made < use && c.stock(food) < (use - made) * kFoodAheadMinutes;
}

void Engine::set_material_lock(AiPlayer& p, City& c, bool on) {
    CityOrder o;
    o.player = p.player;
    o.island = c.island;
    o.city = c.index;
    o.op = CityOrder::Op::MaterialLock;
    o.on = on;
    execute(o);
    log(p, "city %u/%u: material %s", c.island, c.index, on ? "locked, goods are missing" : "free again");
}

Engine::WareSet Engine::sold_wares(const World& world, PlayerId player) {
    WareSet sold{};
    for (const City& c : world.cities()) {
        if (c.owner != player) {
            continue;
        }
        for (std::size_t w = 0; w < sold.size(); ++w) {
            const auto ware = static_cast<std::uint8_t>(w);
            if (c.ledger.used(ware) && c.ledger.totals(ware, GoodsLedger::kMinutes).of(GoodsFlow::Sold) != 0) {
                sold[w] = true;
            }
        }
    }
    return sold;
}

bool Engine::may_shed(const assets::BuildingType& b, const WareSet& keep) noexcept {
    return b.ware != 0 && !keep[b.ware] && b.prod_kind >= prod::kWorkshop && b.prod_kind <= prod::kFisher &&
           b.prod_kind != prod::kFarm;
}

bool Engine::plants_on(std::uint32_t fertility, bool lacking, bool traded, bool colony, bool pays) noexcept {
    return fertility == 128 || (fertility != 0 && lacking && !traded && !colony && pays);
}

bool Engine::half_crop_planted(std::uint32_t fertility, std::uint32_t other) noexcept {
    return fertility == 128 || other != 128;
}

Engine::WareSet Engine::needed_wares(const AiPlayer& p, bool soon, bool sales) const {
    // The wares the computer needs: building material and food, what its inhabitants want and
    // what its own buildings work into such a ware, down the chain, and the weapons while it arms
    // or is at war. With `soon` also what the next class of each of its cities will want, and ore
    // and iron: the ore mine comes before the smelter that needs it, and was torn down again. With
    // `sales` also what its cities sold in the last hour (Open1602): in debt a ware that sells
    // earns the gold it lacks (gate f25, g4-202 P1 tore down 18 cocoa plantations of a ware it
    // sold until five minutes before).
    WareSet needed{};
    const auto& m = m_buildings.materials();
    for (const std::uint8_t w : {m.wood, m.tools, m.bricks, m_buildings.food_ware()}) {
        needed[w] = true;
    }
    if (soon) {
        needed[ware::kOre] = needed[ware::kIron] = true;
    }
    const auto& classes = m_buildings.resident_classes();
    for (const City* own_o : view(p).own_cities()) {
        const City& o = *own_o;
        std::size_t top = 0;
        for (std::size_t k = 0; k < classes.size() && k < o.inhabitants.size(); ++k) {
            if (o.inhabitants[k] != 0) {
                top = k + 1;
                for (const assets::ResidentClass::Need& n : classes[k].needs) {
                    needed[n.ware] = true;
                }
            }
        }
        if (soon && top != 0 && top < classes.size()) {
            for (const assets::ResidentClass::Need& n : classes[top].needs) {
                needed[n.ware] = true;
            }
        }
    }
    // Swords always, for the army it keeps to defend itself; the rest of the weapons while it arms
    // or is at war.
    needed[ware::kSwords] = true;
    if (p.strategy.goal == goal::kMilitary || p.strategy.war_target != kNoPlayer) {
        for (const std::uint8_t w : {ware::kMuskets, m.cannons}) {
            needed[w] = true;
        }
    }
    if (sales) {
        const WareSet sold = sold_wares(m_world, p.player);
        for (std::size_t w = 0; w < needed.size(); ++w) {
            needed[w] = needed[w] || sold[w];
        }
    }
    std::vector<const assets::BuildingType*> made;  // the computer's producers, once per type
    for (const Production& pr : m_world.productions()) {
        if (!pr.used || pr.island >= m_world.islands().size()) {
            continue;
        }
        const IslandMap& map = island_of(pr.island).map;
        if (!map.contains(pr.x, pr.y) || map.top(pr.x, pr.y).empty()) {
            continue;
        }
        const City* o = m_world.city(pr.island, map.top(pr.x, pr.y).city);
        const assets::BuildingType* b = m_buildings.by_sprite(map.top(pr.x, pr.y).sprite);
        if (o != nullptr && o->owner == p.player && b != nullptr && b->raw_ware != 0 &&
            std::find(made.begin(), made.end(), b) == made.end()) {
            made.push_back(b);
        }
    }
    for (bool more = true; more;) {
        more = false;
        for (const assets::BuildingType* b : made) {
            if (needed[b->ware] && !needed[b->raw_ware]) {
                needed[b->raw_ware] = true;
                more = true;
            }
        }
    }
    return needed;
}

bool Engine::saving_costs(const AiPlayer& p) const {
    // Its gold runs out (heading_for_debt), or arming with an army that is at its budget.
    if (!rivals() || p.pirates) {
        return false;
    }
    if (heading_for_debt(p)) {
        return true;
    }
    const Strategy& st = p.strategy;
    const std::int32_t upkeep = military_cost(p);
    return (st.goal == goal::kMilitary || st.war_target != kNoPlayer) && upkeep != 0 &&
           upkeep + unit_upkeep_estimate(p) > army_budget(p);
}

bool Engine::losing_gold(const AiPlayer& p) const {
    const std::vector<CitySample> past = city_history(m_world, GoodsScope{p.player, std::nullopt}, false);
    const std::size_t half = CityHistory::kQuarterMinutes;
    if (past.size() < 2 * half) {
        return false;
    }
    const auto loses = [&](std::size_t end) {
        std::int64_t sum = 0;
        for (std::size_t k = end - half; k < end; ++k) {
            sum += std::int64_t{past[k].of(CityFigure::Taxes)} + past[k].of(CityFigure::Sales) -
                   past[k].of(CityFigure::RunningCosts) - past[k].of(CityFigure::Purchases) - military_cost(p);
        }
        return sum < 0;
    };
    return loses(past.size()) && loses(past.size() - half);
}

bool Engine::sold_out_of_debt(const AiPlayer& p) const {
    const GoodsScope own{p.player, std::nullopt};
    const std::vector<CitySample> past = city_history(m_world, own, false);
    const std::vector<GoodsSample> wood = goods_history(m_world, own, m_buildings.materials().wood, false);
    // The books' trade is an average that takes in a fifteenth of the rest each minute
    // (Player::sales): what it still holds came in too, a sale of the running minute and those of
    // ships included.
    constexpr std::int64_t kTradeMinutes = 15;
    const std::int64_t trade = trade_balance(player(p));
    std::int64_t before = player(p).money;  // the gold at the start of the minute, going back
    std::int64_t earned = 0;                // taxes less all costs since then
    bool built = false;
    for (std::size_t back = 1; back <= past.size(); ++back) {
        const CitySample& s = past[past.size() - back];
        const std::int64_t traded = std::int64_t{s.of(CityFigure::Sales)} - s.of(CityFigure::Purchases);
        const std::int64_t net =
            std::int64_t{s.of(CityFigure::Taxes)} - s.of(CityFigure::RunningCosts) - military_cost(p);
        earned += net;
        before -= net + traded;
        built = built || (back <= wood.size() && wood[wood.size() - back].of(GoodsFlow::Construction) != 0);
        // The books do not show what it paid for buildings, so a town that builds looks poorer in the
        // past than it was, by hundreds in an opening: only one that built nothing or lived on sales,
        // and only below the gold at which the debt had switched its producers off.
        if (before - (trade - traded) * kTradeMinutes < kLeanMoney && (!built || earned < 0)) {
            return true;
        }
    }
    return false;
}

void Engine::shed_crops(AiPlayer& p, City& c) {
    // docs/industrialist.md: 24 plantations and 12 workshops, all switched off, cost
    // 480 gold a minute for hours. One a game minute, so that each next one is weighed with what the
    // rest then makes.
    CityPlan* r = current_plan(p);
    if (r == nullptr || c.island != p.island || c.index != p.city || now_ms() / 60'000 == p.refresh_ms / 60'000 ||
        !heading_for_debt(player(p).money, earned_income(p)) || !losing_gold(p)) {
        return;
    }
    const bool far = player(p).money < kShedFarMoney;
    const IslandMap& map = island_of(c.island).map;
    struct Part {
        std::uint8_t slot = 0;
        std::uint32_t keep = 0;
        std::uint32_t count = 0;
        const Production* idle = nullptr;
        const assets::BuildingType* type = nullptr;
    };
    for (const Crop& crop : m_crops) {
        // Not cotton: the orders for sheep ask for it again.
        if (!crop.only_source || crop.good == 0) {
            continue;
        }
        const bool worked = crop.good != crop.harvest;
        std::array<Part, 2> parts{};
        parts[0].slot = crop.slot;
        parts[0].keep = worked ? 2 : 1;
        parts[1].keep = 1;
        for (const Production& pr : productions_on(c.island)) {
            if (!map.contains(pr.x, pr.y)) {
                continue;
            }
            const MapCell& cell = map.top(pr.x, pr.y);
            const assets::BuildingType* b =
                cell.city != c.index || cell.empty() ? nullptr : m_buildings.by_sprite(cell.sprite);
            if (b == nullptr) {
                continue;
            }
            const bool farm = b->ware == crop.harvest && b->raw_ware == crop.field;
            if (!farm && (!worked || b->ware != crop.good || b->raw_ware != crop.harvest)) {
                continue;
            }
            Part& part = parts[farm ? 0 : 1];
            ++part.count;
            if (!pr.enabled && part.idle == nullptr) {
                part.idle = &pr;
                part.type = b;
            }
        }
        if (std::ranges::none_of(parts, [](const Part& k) { return k.idle != nullptr; })) {
            continue;
        }
        if (worked) {
            parts[1].slot = producer_slot(slots(), crop.good, crop.harvest, 0).value_or(0);
        }
        const std::uint64_t need = crop_need(p, crop.good);
        for (const Part& part : parts) {
            // A quarter more than the need stays, so that luxury() and processing() do not ask for it again.
            if (part.idle == nullptr || part.count <= (far && need == 0 ? 0 : part.keep) ||
                crop_capacity(p, crop.good, true, part.idle) * 4 < need * 5) {
                continue;
            }
            // Its fields go with it and refund nothing.
            const auto def = need_def(slots(), part.slot, m_world.balance().computer_producers);
            const std::uint64_t paid = build_value(part.type->build_cost);
            const std::uint64_t value = paid + (def ? static_cast<std::uint64_t>(fields_money(*def)) : 0);
            const std::uint64_t refund = value != 0 ? m_sim.rules().refund_share() * paid / value : 0;
            if (!far && !worth_demolishing(part.type->idle_cost, value, static_cast<std::uint32_t>(refund), true)) {
                continue;
            }
            const std::uint32_t id = part.type->id;
            if (demolish_tile(p, part.idle->x, part.idle->y) == 0) {
                continue;
            }
            if (part.slot != 0 && r->slots[part.slot].count != 0) {
                --r->slots[part.slot].count;
            }
            log(p, "city %u/%u: tears down spare building %u for ware %u, %u of %u left (need %llu, gold %d)", c.island,
                c.index, id, crop.good, part.count - 1, part.count, static_cast<unsigned long long>(need),
                player(p).money);
            return;
        }
    }
}

void Engine::shed_producers(AiPlayer& p, City& c) {
    // Open1602: an improved computer whose gold runs out (heading_for_debt) gets rid of the producers
    // of the city whose ware none of its cities needs (needed_wares). It weighs switching off
    // against tearing down as a player does: one whose ware it will want soon (the next class of a
    // city, weapons at war) only goes off (production_switches); another is torn down where the
    // idle costs it would still cost and what the game refunds outweigh building it again later
    // (worth_demolishing, by the game's refund rule), else it stays switched off. A few at a time.
    // The Industrialist's plantations and their workshops go by what they can make (shed_crops).
    if (industrialist(p)) {
        shed_crops(p, c);
    }
    if (!rivals() || p.pirates || !heading_for_debt(p)) {
        return;
    }
    // Far in debt nothing is kept for later: what no city needs now goes, whatever it refunds.
    const bool far = player(p).money < kShedFarMoney;
    const WareSet soon = needed_wares(p, !far, true);
    const WareSet unsold = needed_wares(p, !far, false);
    const std::uint32_t refund = m_sim.rules().refund_share();
    const IslandMap& map = island_of(c.island).map;
    std::vector<std::pair<std::int32_t, std::int32_t>> shed;
    std::uint32_t selling = 0;  // kept only because their ware sold in the last hour
    std::uint32_t farms = 0;    // farms with fields, which only go off
    for (const Production& pr : productions_on(c.island)) {
        if (shed.size() >= kShedPerVisit) {
            break;
        }
        if (!map.contains(pr.x, pr.y)) {
            continue;
        }
        const MapCell& cell = map.top(pr.x, pr.y);
        if (cell.city != c.index || cell.empty()) {
            continue;
        }
        const assets::BuildingType* b = m_buildings.by_sprite(cell.sprite);
        if (b != nullptr && industrialist(p) && std::ranges::any_of(m_crops, [&](const Crop& k) {
                return k.only_source && b->ware != 0 && (b->ware == k.harvest || b->ware == k.good);
            })) {
            continue;
        }
        if (b == nullptr || !may_shed(*b, soon)) {
            if (b != nullptr && b->ware != 0 && soon[b->ware] && !unsold[b->ware] &&
                (may_shed(*b, unsold) || b->prod_kind == prod::kFarm)) {
                ++selling;  // a farm too: kept standing by the sale before its fields keep it
            } else if (b != nullptr && b->prod_kind == prod::kFarm && b->ware != 0 && !soon[b->ware]) {
                ++farms;
            }
            continue;
        }
        if (!far && !worth_demolishing(b->idle_cost, build_value(b->build_cost), refund, true)) {
            continue;  // cheaper to keep switched off
        }
        shed.emplace_back(pr.x, pr.y);
    }
    std::size_t done = 0;
    for (const auto& [x, y] : shed) {
        done += demolish_tile(p, x, y) != 0 ? 1U : 0U;
    }
    if (done != 0) {
        log(p, "city %u/%u: tears down %zu producers nobody needs (gold %d)", c.island, c.index, done, player(p).money);
    }
    if (auto& last = p.debt_kept[{c.island, c.index}]; last.standing != selling || last.farms != farms) {
        last.standing = selling;
        last.farms = farms;
        log(p,
            "city %u/%u: in debt keeps %u producers whose ware sold in the last hour and %u farms with fields "
            "(switched off, not torn down)",
            c.island, c.index, selling, farms);
    }
}

void Engine::shed_public(AiPlayer& p, City& c) {
    // Open1602: an improved computer whose gold runs out tears down a public building that only a
    // class from the citizens on uses (user_class) when nobody of that class or above lives in the
    // city any more: a church and a bath house for merchants who had left kept costing 835 gold a
    // minute against 424 of taxes. One a visit, and not yet in debt (issue 1045): a raided city
    // ran through its gold on them. Until it is far in debt it keeps one whose class can rise now
    // (need_public built it for that) and one that costs less to keep than to build again; a
    // chapel always (settlers and the pioneers who rise need it), and a church that stands in for one.
    if (!rivals() || p.pirates || !heading_for_debt(p) || c.island != p.island) {
        return;
    }
    // The Industrialist counts its trade, as the budget that bought the building does (can_commit): it lives
    // on tools sold, and by taxes less costs alone it tore down one bath house 24 times in two hours.
    if (industrialist(p) && !heading_for_debt(player(p).money, earned_income(p))) {
        return;
    }
    const bool far = player(p).money < kShedFarMoney;
    std::vector<std::uint32_t> unused;
    for (const ComputerSlot& def : slots()) {
        if (def.kind != ComputerSlot::Kind::Public) {
            continue;
        }
        const std::size_t g = user_class(def);
        if (g >= kLockFromClass && !lives_from(c, g) && !houses_depend(c, def) &&
            (far || def.service == house_service::kGalgen || !ascent_ready(p, c, g))) {
            unused.push_back(def.building);
        }
    }
    if (unused.empty()) {
        return;
    }
    const IslandMap& map = island_of(c.island).map;
    for (std::uint32_t y = 0; y < map.height(); ++y) {
        for (std::uint32_t x = 0; x < map.width(); ++x) {
            const auto tx = static_cast<std::int32_t>(x);
            const auto ty = static_cast<std::int32_t>(y);
            const MapCell& cell = map.top(x, y);
            if (cell.empty() || cell.city != c.index || cell.owner != p.player) {
                continue;
            }
            const assets::BuildingType* b = m_buildings.by_sprite(cell.sprite);
            if (b == nullptr || std::ranges::find(unused, b->id) == unused.end() ||
                (!far &&
                 !worth_demolishing(b->running_cost, build_value(b->build_cost), m_sim.rules().refund_share(), true))) {
                continue;
            }
            if (demolish_tile(p, tx, ty) != 0) {
                log(p, "city %u/%u: tears down public building %u nobody uses (gold %d, income %d)", c.island, c.index,
                    b->id, player(p).money, net_income(p));
                return;
            }
        }
    }
}

bool Engine::tools_pay(const AiPlayer& p) const {
    // A smith costs 25 gold a minute and makes tools for over 100. Switched off at 10 t to save gold, below
    // the stock the city sells from, it stood for hours over 130 t of iron while the colonies bought theirs.
    return industrialist(p) && player(p).unlocked(infra::kLevel2C);
}

Engine::WareSet Engine::spare_materials(const AiPlayer& p) const {
    WareSet spare{};
    if (!industrialist(p) || !heading_for_debt(p)) {
        return spare;
    }
    const WareSet sold = sold_wares(m_world, p.player);
    const auto& m = m_buildings.materials();
    spare[m.bricks] = !sold[m.bricks];
    spare[m.tools] = !sold[m.tools] && !tools_pay(p);
    for (bool more = true; more;) {
        more = false;
        for (const ComputerSlot& k : slots()) {
            if (k.kind == ComputerSlot::Kind::Producer && k.raw != 0 && spare[k.ware] && !spare[k.raw] &&
                !sold[k.raw]) {
                spare[k.raw] = more = true;
            }
        }
    }
    return spare;
}

std::vector<bool> Engine::wanted_producers(const AiPlayer& p, std::int64_t& upkeep) const {
    struct Maker {
        std::uint32_t index = 0;  // in World::productions
        std::size_t city = 0;     // in `cities`
        const Sheet::Producer* sheet = nullptr;
        std::uint64_t left = 0;  // what it makes a minute that no use has taken yet, 1/32 t
        std::int64_t extra = 0;  // what it costs a minute running beyond idle
        bool on = false;
        bool ready = false;  // it lacks no raw material now
        bool can = false;    // its raw material is there, comes by ship or can be made in its city
        bool wanted = false;
        bool busy = false;
    };
    const std::vector<const City*> cities = view(p).own_cities();
    const std::uint8_t food = m_buildings.food_ware();
    // Ships cover a use only by what they landed in both of the last half hours.
    const auto steady = [](const City& c, std::uint8_t w, GoodsFlow flow) {
        const std::uint64_t hour = c.ledger.totals(w, GoodsLedger::kMinutes).of(flow);
        const std::uint64_t half = c.ledger.totals(w, kFoodAheadMinutes).of(flow);
        return std::min(half, hour - half) / kFoodAheadMinutes;
    };
    std::vector<Maker> makers;
    WareSet made{};
    for (std::size_t at = 0; at < cities.size(); ++at) {
        const City& c = *cities[at];
        const bool hungry = c.stock(food) < std::uint64_t{demand(c, food)} * GoodsLedger::kQuarterMinutes;
        const IslandMap& map = island_of(c.island).map;
        for (const Production& pr : productions_on(c.island)) {
            if (!map.contains(pr.x, pr.y) || map.top(pr.x, pr.y).empty() || map.top(pr.x, pr.y).city != c.index) {
                continue;
            }
            const assets::BuildingType* b = m_buildings.by_sprite(map.top(pr.x, pr.y).sprite);
            const Sheet::Producer* sheet = b != nullptr ? m_sheet.producer(*b) : nullptr;
            if (sheet == nullptr || b->ware == 0 || b->prod_kind == prod::kMarket || b->prod_kind == prod::kKontor ||
                b->prod_kind < prod::kWorkshop || b->prod_kind > prod::kFisher) {
                continue;
            }
            Maker m;
            m.index = static_cast<std::uint32_t>(
                &pr - std::as_const(m_world).productions().data());  // ai-view: eigen: slots of its own producers
            m.city = at;
            m.sheet = sheet;
            m.extra = std::int64_t{b->running_cost} - b->idle_cost;
            m.on = pr.enabled;
            const bool fed = !assets::is_trade_ware(b->raw_ware);
            m.ready = fed || c.stock(b->raw_ware) > kTon;
            m.can = m.ready || steady(c, b->raw_ware, GoodsFlow::ShippedIn) != 0;
            // At least half the full rate: the statistics of one switched off are those of its last
            // minutes, often of a full store. One that runs without making anything counts for
            // nothing, and where people go hungry only what a running one really makes.
            const std::uint64_t rate = has_window(pr) ? made_rate(pr, sheet->output) : 0;
            const bool dead = fed && pr.idle_cycles >= std::max<std::uint32_t>(b->max_idle_cycles, 1);
            const bool real = pr.enabled && ((rate == 0 && dead) || (rate != 0 && hungry && b->ware == food));
            m.left = real ? rate : std::max<std::uint64_t>({rate, sheet->output / 2, 1});
            made[b->ware] = true;
            makers.push_back(m);
        }
    }
    // Down the chain: a workshop whose raw material nobody can bring covers no use.
    std::vector<WareSet> supplied(cities.size());
    for (bool more = true; more;) {
        more = false;
        for (Maker& m : makers) {
            m.can = m.can || supplied[m.city][m.sheet->raw];
            if (m.can && !supplied[m.city][m.sheet->ware]) {
                supplied[m.city][m.sheet->ware] = more = true;
            }
        }
    }
    // Those that can start at once first, then the cheapest for what they make.
    std::ranges::stable_sort(makers, [](const Maker& a, const Maker& b) {
        if (a.ready != b.ready) {
            return a.ready;
        }
        return a.extra * static_cast<std::int64_t>(std::max<std::uint64_t>(b.left, 1)) <
               b.extra * static_cast<std::int64_t>(std::max<std::uint64_t>(a.left, 1));
    });
    // By city and ware, 1/32 t a minute.
    std::vector<std::array<std::uint64_t, std::tuple_size_v<WareSet>>> uses(cities.size());
    // Marks the makers for `rate` of `w` used in a city, and those of their raw materials; returns
    // what the marked ones give of it.
    const auto serve = [&](const auto& self, std::size_t at, std::uint8_t w, std::uint64_t rate) -> std::uint64_t {
        const std::uint64_t use = uses[at][w] += rate;
        // Idle ones start below half an hour's use in store and stay wanted up to an hour's: between
        // the two nothing changes, so that no visit undoes the one before.
        const std::uint64_t low = std::max<std::uint64_t>(use * kFoodAheadMinutes, 4 * kTon);
        const std::uint64_t enough = std::max<std::uint64_t>(use * GoodsLedger::kMinutes, 10 * kTon);
        const std::uint64_t stock = cities[at]->stock(w);
        std::uint64_t served = 0;
        const auto take = [&](bool running, bool here) {
            for (Maker& m : makers) {
                if (rate == 0) {
                    return;
                }
                if (m.sheet->ware != w || (m.on || m.wanted) != running || (m.city == at) != here || m.left == 0 ||
                    !m.can || m.busy) {
                    continue;
                }
                const std::uint64_t part = std::min(rate, m.left);
                m.left -= part;
                rate -= part;
                if (stock >= enough || cities[m.city]->stock(w) >= enough) {
                    continue;  // the store covers it: it may go off
                }
                m.wanted = m.busy = true;
                served += part;
                for (const auto& [raw, amount] :
                     {std::pair{m.sheet->raw, m.sheet->raw_use}, std::pair{m.sheet->raw2, m.sheet->raw2_use}}) {
                    if (assets::is_trade_ware(raw) && amount != 0 && m.sheet->output != 0) {
                        self(self, m.city, raw, (part * amount + m.sheet->output - 1) / m.sheet->output);
                    }
                }
                m.busy = false;
            }
        };
        take(true, true);
        if (stock >= kTon) {  // with nothing left, the ships do not bring enough
            rate -= std::min(rate, steady(*cities[at], w, GoodsFlow::ShippedIn));
        }
        if (stock < low) {
            take(false, true);
        }
        take(true, false);
        std::uint64_t elsewhere = 0;
        for (std::size_t o = 0; o < cities.size(); ++o) {
            elsewhere += o != at ? cities[o]->stock(w) : 0;
        }
        if (stock < low && elsewhere < std::max<std::uint64_t>(rate * kFoodAheadMinutes, 4 * kTon)) {
            take(false, false);  // no other city has it lying there for the ships
        }
        return served;
    };
    const auto& mat = m_buildings.materials();
    const bool war = p.strategy.goal == goal::kMilitary || p.strategy.war_target != kNoPlayer || threatened(p);
    for (std::size_t at = 0; at < cities.size(); ++at) {
        const City& c = *cities[at];
        for (std::size_t i = 0; i < made.size(); ++i) {
            const auto w = static_cast<std::uint8_t>(i);
            if (!made[i]) {
                continue;
            }
            if (const std::uint32_t eaten = demand(c, w); eaten != 0) {
                serve(serve, at, w, eaten);
            }
            const City::Trade* t = c.trade_of(w);
            if ((w == mat.wood || w == mat.tools || w == mat.bricks) && t != nullptr && t->buy &&
                c.stock(w) < t->limit) {
                serve(serve, at, w, t->limit / GoodsLedger::kQuarterMinutes);  // making it costs less than buying
            } else if (w == mat.wood || w == mat.tools ||
                       (war && (w == ware::kSwords || w == ware::kMuskets || w == mat.cannons))) {
                serve(serve, at, w,
                      c.stock(w) < 4 * kTon ? 10 * kTon / GoodsLedger::kQuarterMinutes : 4 * kTon / kFoodAheadMinutes);
            }
        }
    }
    if (tools_pay(p)) {
        for (std::size_t at = 0; at < cities.size(); ++at) {
            for (std::size_t i = 0; i < makers.size(); ++i) {
                Maker& m = makers[i];
                if (m.city != at || m.sheet->ware != mat.tools || !m.can || m.left == 0) {
                    continue;
                }
                m.wanted = true;
                const std::uint64_t part = std::exchange(m.left, 0);
                if (assets::is_trade_ware(m.sheet->raw) && m.sheet->output != 0) {
                    serve(serve, at, m.sheet->raw, (part * m.sheet->raw_use + m.sheet->output - 1) / m.sheet->output);
                }
            }
        }
    }
    // Exports last: only what sold in both of the last half hours, and only where that pays for the
    // whole chain it takes beyond the city's own use. One large sale starts nothing.
    for (std::size_t at = 0; at < cities.size(); ++at) {
        for (std::size_t i = 0; i < made.size(); ++i) {
            const auto w = static_cast<std::uint8_t>(i);
            const std::uint64_t sold = made[i] ? steady(*cities[at], w, GoodsFlow::Sold) : 0;
            if (sold == 0) {
                continue;
            }
            const FlowTotals hour = cities[at]->ledger.totals(w, GoodsLedger::kMinutes);
            const std::vector<Maker> before = makers;
            const auto uses_before = uses;
            const std::uint64_t served = serve(serve, at, w, sold);
            std::int64_t cost = 0;
            for (std::size_t k = 0; k < makers.size(); ++k) {
                cost += makers[k].wanted && !before[k].wanted ? makers[k].extra : 0;
            }
            if (static_cast<std::int64_t>(served * hour.of(GoodsFlow::SoldValue) / hour.of(GoodsFlow::Sold)) < cost) {
                makers = before;
                uses = uses_before;
            }
        }
    }
    std::vector<bool> wanted(
        std::as_const(m_world).productions().size());  // ai-view: eigen: slots of its own producers
    upkeep = 0;
    for (const Maker& m : makers) {
        wanted[m.index] = m.wanted;
        upkeep += m.wanted && !m.on ? m.extra : 0;
    }
    return wanted;
}

void Engine::production_switches(AiPlayer& p, City& c) {
    // Every producer of the current city, by the ware it makes. Each check looks at the
    // building's switch first: one that is on can only go off, one that is off only on.
    // An off building is not ticked, so its count of cycles without raw
    // material stays until it is switched on again and must not keep it off.
    const IslandMap& map = island_of(c.island).map;
    const std::uint32_t cap = c.capacity;
    const auto& m = m_buildings.materials();
    std::vector<std::pair<std::uint32_t, bool>> changes;  // production index, on; in the original's order
    // Deep in debt an improved computer also saves the running costs of its stores: whatever has
    // 10 t of its ware in stock goes off and stays off until the stock is down to 4 t.
    const bool lean = rivals() && player(p).money < kLeanMoney && net_income(p) < 0;
    // Saving for its army or in debt it also switches off what none of its cities needs now
    // (needed_wares), until it can afford them again.
    const bool saving = saving_costs(p);
    // While its gold only runs out (heading_for_debt) what the next class wants and what sold lately
    // keeps running: taxes less costs leave the sales out, and tobacco that paid for the growth went
    // off. In debt the sales only keep a producer from being torn down (shed_producers), not running.
    const bool early = player(p).money >= kLeanMoney && heading_for_debt(p);
    const WareSet needed = saving ? needed_wares(p, early, early) : WareSet{};
    // The Industrialist stops its bricks and tools at the same stocks before it is in debt.
    // Not while the city bids for them (buy_settings, just before): making them costs less.
    WareSet spare = spare_materials(p);
    for (std::size_t w = 0; w < spare.size(); ++w) {
        const City::Trade* t = spare[w] ? c.trade_of(static_cast<std::uint8_t>(w)) : nullptr;
        spare[w] = spare[w] && (t == nullptr || !t->buy);
    }
    std::uint32_t saved = 0;
    std::uint32_t idled = 0;
    // One sale that lifted the gold out of debt ended every hold above, and all that stood idle
    // started at once, until the debt was back (docs/industrialist.md). So where the
    // gold does not carry an hour of the city's restarts together, the Industrialist starts what is
    // needed (wanted_producers), and the rest only out of debt and as far as the income pays for it.
    // The income counts what every earlier visit started, here and in its other cities.
    // Only in debt or just out of a deep one: a new town's costs outrun its taxes as a matter of course,
    // and its foresters and butcher waited with thousands of gold in hand.
    bool tight = industrialist(p) && player(p).money < 0;
    if (!tight && industrialist(p)) {
        std::int64_t all = 0;
        for (const Production& pr : productions_on(c.island)) {
            if (!pr.enabled && map.contains(pr.x, pr.y) && map.top(pr.x, pr.y).city == c.index &&
                !map.top(pr.x, pr.y).empty()) {
                const assets::BuildingType* b = m_buildings.by_sprite(map.top(pr.x, pr.y).sprite);
                all += b != nullptr ? std::int64_t{b->running_cost} - b->idle_cost : 0;
            }
        }
        tight = heading_for_debt(player(p).money, net_income(p) - all) && sold_out_of_debt(p);
    }
    std::int64_t room = 0;
    std::vector<bool> wanted;
    if (tight) {
        std::int64_t upkeep = 0;
        wanted = wanted_producers(p, upkeep);
        room = player(p).money >= 0 ? net_income(p) - upkeep : 0;
    }
    std::uint32_t waiting = 0;
    // Open1602: the food of the city and what its producers work into food (cattle, grain, flour)
    // keep running in debt; without it the people leave faster than any saving pays back.
    WareSet feeds{};
    if (rivals()) {
        feeds[m_buildings.food_ware()] = true;
        std::vector<const assets::BuildingType*> types;
        for (const Production& pr : productions_on(c.island)) {
            if (map.contains(pr.x, pr.y) && map.top(pr.x, pr.y).city == c.index && !map.top(pr.x, pr.y).empty()) {
                if (const assets::BuildingType* b = m_buildings.by_sprite(map.top(pr.x, pr.y).sprite);
                    b != nullptr && b->raw_ware != 0) {
                    types.push_back(b);
                }
            }
        }
        for (bool more = true; more;) {
            more = false;
            for (const assets::BuildingType* b : types) {
                if (feeds[b->ware] && !feeds[b->raw_ware]) {
                    feeds[b->raw_ware] = true;
                    more = true;
                }
            }
        }
    }
    for (const std::uint64_t slot : m_world.island_productions(c.island)) {
        const auto index = static_cast<std::uint32_t>(slot);
        const Production& pr = m_world.productions()[index];
        if (!map.contains(pr.x, pr.y)) {
            continue;
        }
        const MapCell& cell = map.top(pr.x, pr.y);
        if (cell.city != c.index || cell.empty()) {
            continue;
        }
        const assets::BuildingType* b = m_buildings.by_sprite(cell.sprite);
        if (b == nullptr || b->prod_kind == prod::kMarket || b->prod_kind == prod::kKontor ||
            b->prod_kind < prod::kWorkshop || b->prod_kind > prod::kFisher) {
            continue;
        }
        bool enabled = pr.enabled;
        // Open1602: what its cities go short of (critical_short) keeps running in debt; the ships
        // carry the stock to where it is missing.
        const bool want = tight && wanted[index];
        const bool short_of =
            want || (rivals() && b->ware != 0 && (feeds[b->ware] || goods_short(p.player, b->ware) != 0));
        const bool pays = b->ware == m.tools && tools_pay(p);
        const bool idle = saving && b->ware != 0 && !needed[b->ware] && !pays && !want;
        const bool sheds = (lean && !short_of && !pays) || (spare[b->ware] && !want);
        const bool hold = (sheds && c.stock(b->ware) >= 4 * kTon) || idle;
        const auto set = [&](bool on) {
            if (on && hold) {
                return;
            }
            if (on && tight && !want && !pr.enabled) {
                const std::int64_t extra = std::int64_t{b->running_cost} - b->idle_cost;
                if (extra > 0 && extra > room) {
                    ++waiting;
                    return;
                }
                room -= extra;
            }
            changes.emplace_back(index, on);
            enabled = on;
        };
        // NoRawGoods: a Maxnorohst of 0 counts as starved at once.
        const bool starved = pr.idle_cycles >= b->max_idle_cycles;
        const std::uint8_t w = b->ware;
        const auto raw = [&] {
            // Raw materials: off when the warehouse is full, on below its room less 4 t.
            if (enabled) {
                if (c.stock(w) >= cap) {
                    set(false);
                }
            } else if (c.stock(w) + 4 * kTon < cap) {
                set(true);
            }
        };
        const auto workshop = [&] {
            // Workshops: off when starved, on with more than 4 t of raw material. A starved one with
            // raw material goes off now and on at the next refresh, which clears its idle count.
            if (enabled) {
                if (starved) {
                    set(false);
                }
            } else if (c.stock(b->raw_ware) > static_cast<std::uint32_t>(short_of ? kTon : 4 * kTon)) {
                set(true);  // Open1602: for a good its cities go short of, with the first ton
            }
        };
        const auto capped = [&](std::uint32_t limit) {
            if (enabled) {
                if (starved || c.stock(w) >= limit) {
                    set(false);
                }
            } else if (c.stock(b->raw_ware) > kTon && c.stock(w) < limit) {
                set(true);
            }
        };
        // The Industrialist's smelters leave the last wood to its buildings while tools are in store: seven
        // smiths' iron burned all of it for hours, often beside 40 t of tools and more, and the church waited.
        const bool burns_last = industrialist(p) && w == ware::kIron && b->raw2_ware == m.wood &&
                                c.stock(m.wood) < 10 * kTon && c.stock(m.tools) >= 40 * kTon;
        if (burns_last) {
            if (enabled) {
                set(false);
            }
        } else if (w == ware::kIron) {
            capped(60 * kTon);
        } else if (w == ware::kSwords || w == ware::kMuskets) {
            capped(10 * kTon);
        } else if (w == m.cannons) {
            capped(25 * kTon);
        } else if (w == m.tools && industrialist(p)) {
            workshop();  // Keep making tools for sale above the city's reserve.
        } else if (w == m.tools) {
            capped(40 * kTon);
        } else if (b->prod_kind == prod::kWorkshop && b->raw_ware != 0 && b->raw_ware < ware::kCornField &&
                   w != m.bricks) {
            workshop();
            if (w == ware::kAlcohol) {
                raw();  // the rum distillery is asked twice, as workshop and as producer of alcohol
            }
        } else {
            raw();  // farms, pastures, mines, hunters, fishers and the workshops without a raw ware
        }
        if (sheds && enabled && c.stock(w) >= 10 * kTon) {
            set(false);
            ++saved;
        } else if (idle && enabled) {
            set(false);
            ++idled;
        }
    }
    if (saved != 0) {
        log(p, "city %u/%u: switches %u full producers off %s", c.island, c.index, saved,
            lean ? "in debt" : "before it is in debt");
    }
    if (idled != 0) {
        log(p, "city %u/%u: switches %u producers off nobody needs now (gold %d, income %d)", c.island, c.index, idled,
            player(p).money, net_income(p));
    }
    if (tight && logging()) {
        const auto& list = m_world.productions();  // ai-view: Buchung: the log's count of restarts
        const auto started =
            std::ranges::count_if(changes, [&](const auto& ch) { return ch.second && !list[ch.first].enabled; });
        if (started != 0) {
            log(p, "city %u/%u: starts %lld idle producers, %u wait (gold %d, income %d)", c.island, c.index,
                static_cast<long long>(started), waiting, player(p).money, net_income(p));
        }
    }
    for (const auto& [index, on] : changes) {
        const Production& pr = m_world.productions()[index];
        ProductionSwitch s;
        s.player = p.player;
        s.island = pr.island;
        s.x = pr.x;
        s.y = pr.y;
        s.on = on;
        execute(s);
    }
}

// ---------------------------------------------------------------------------------------------
// Stages and their handlers

void Engine::set_stage(AiPlayer& p, CityPlan& r, std::uint8_t s) {
    log(p, "city %u/%u: stage 0x%x -> 0x%x", r.island, r.city, r.stage, s);
    r.stage = s;
    r.stage_ms = now_ms();
    if (s > p.max_stage) {
        p.max_stage = s;
        // Open1602: an improved computer keeps its home (choose_home) when another city reaches a
        // new stage: the home went back and forth between two cities, and the runs with it.
        if (s > stage::kPioneers && !(rivals() && !p.pirates && home_city(p) != nullptr)) {
            p.home_valid = true;
            p.home_island = r.island;
            p.home_city = r.city;
        }
    }
    const std::uint8_t score = s >= stage::kMerchants2  ? 4
                               : s >= stage::kCitizens2 ? 3
                               : s >= stage::kSecond    ? 2
                               : s >= stage::kSettlers  ? 1
                                                        : 0;
    p.score = std::max(p.score, score);
}

bool Engine::resettles(AiPlayer& p, const City& c, const CityPlan& r) {
    // Open1602: a colony never builds houses (kColony is terminal), so an Industrialist left with
    // colonies alone had no taxes for good. Its home among them takes settlers, land permitting.
    return industrialist(p) && r.stage == stage::kColony && &c == home_city(p) &&
           r.land >= m_world.balance().ai_colony_below_land &&
           std::ranges::none_of(view(p).own_cities(), [&](const City* o) { return population(*o) != 0; });
}

bool Engine::last_town(AiPlayer& p, const City& c, const CityPlan& r) {
    // The colony that `resettles` may lack the wood or food of its first houses for longer than a
    // new town is given: torn down, its farms and stores went with it, and nothing was left. A
    // first town (no city got further) and a bare Kontor still make way for a better site.
    return industrialist(p) && p.max_stage > stage::kPioneers && &c == home_city(p) &&
           std::ranges::any_of(slots(),
                               [&](const ComputerSlot& k) {
                                   return k.kind == ComputerSlot::Kind::Producer && r.slots[k.number].count != 0;
                               }) &&
           std::ranges::none_of(view(p).own_cities(), [&](const City* o) { return o != &c && population(*o) != 0; });
}

void Engine::nothing_to_do(AiPlayer& p) {
    // With several cities the visit ends.
    if (p.cities > 1) {
        p.budget = 0;
    }
}

const Engine::Flows& Engine::flows() const {
    if (!m_in_tick || !m_flows.valid) {
        m_flows.costs = running_costs(m_world, m_buildings);
        m_flows.upkeep.clear();
        if (m_sim.figures() != nullptr) {
            m_flows.upkeep = military_upkeep(m_world, *m_sim.figures());
        }
        m_flows.valid = true;
    }
    return m_flows;
}

std::int32_t Engine::civil_income(const AiPlayer& p) const {
    // Taxes less the running costs of all own cities, per minute.
    const std::vector<std::int32_t>& costs = flows().costs;
    std::int32_t sum = 0;
    for (std::size_t i = 0; i < m_world.cities().size(); ++i) {
        const City& c = m_world.cities()[i];
        if (c.owner == p.player) {
            sum += tax_income(c, m_buildings) - costs[i];
        }
    }
    return sum;
}

std::int32_t Engine::military_cost(const AiPlayer& p) const {
    // What its army costs a minute; nothing for the original's computers (pays_upkeep).
    const std::vector<std::uint32_t>& upkeep = flows().upkeep;
    return p.player < upkeep.size() ? static_cast<std::int32_t>(upkeep[p.player]) : 0;
}

std::int32_t Engine::unit_upkeep_estimate(const AiPlayer& p) const {
    // What one more soldier costs a minute: the average of its army, else of the unit kinds.
    const assets::FigureTable* f = m_sim.figures();
    if (f == nullptr || !pays_upkeep(m_world, player(p))) {
        return 0;
    }
    const auto counts = army_counts(p.player);
    const std::uint32_t units = counts[0] + counts[1] + counts[2] + counts[3];
    if (units != 0) {
        return std::max<std::int32_t>(1, military_cost(p) / static_cast<std::int32_t>(units));
    }
    std::uint32_t sum = 0;
    std::uint32_t n = 0;
    for (std::int32_t k = 0; k < 4; ++k) {
        if (const std::uint32_t u = f->unit_upkeep(k); u != 0) {
            sum += u;
            ++n;
        }
    }
    return n != 0 ? static_cast<std::int32_t>(sum / n) : 0;
}

std::int32_t Engine::net_income(const AiPlayer& p) const {
    return civil_income(p) - military_cost(p);
}

bool Engine::heading_for_debt(std::int64_t money, std::int64_t net) noexcept {
    return net < 0 && money + net * kDemolishMinutes < 0;
}

bool Engine::heading_for_debt(const AiPlayer& p) const {
    return heading_for_debt(player(p).money, net_income(p));
}

std::int32_t Engine::earned_income(const AiPlayer& p) const {
    // What the computer's gold does a minute with its trade: its purchases of goods for the
    // inhabitants count against it.
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(std::int64_t{net_income(p)} + trade_balance(player(p)),
                                                              std::numeric_limits<std::int32_t>::min(),
                                                              std::numeric_limits<std::int32_t>::max()));
}

bool Engine::incomes_ok(const AiPlayer& p, std::int32_t minimum) const {
    // Every inhabited city of the computer earns at least `minimum` per minute.
    const std::vector<std::int32_t>& costs = flows().costs;
    for (std::size_t i = 0; i < m_world.cities().size(); ++i) {
        const City& c = m_world.cities()[i];
        if (c.owner == p.player && population(c) > 0 && tax_income(c, m_buildings) - costs[i] < minimum) {
            return false;
        }
    }
    return true;
}

bool Engine::becomes_colony(const AiPlayer& p, const City* founded, std::uint32_t land, std::uint32_t buildings) const {
    // A city founded becomes a colony without houses with little land, with many buildings, beside
    // more than one other city with people or beside a large one.
    const Balance& at = m_world.balance();
    std::uint32_t big_cities = 0;
    bool large = false;
    for (const City& o : m_world.cities()) {
        if (o.owner == p.player && &o != founded) {
            big_cities += population(o) >= at.ai_colony_other_people ? 1U : 0U;
            large = large || population(o) >= at.ai_colony_large_city;
        }
    }
    // Open1602: an improved rival settles a colony with land enough for a main city (kGrowFrom)
    // however many cities it has; the original made every city after its second a colony
    // without houses, whose land lay empty.
    const bool room = rivals() && !p.pirates && land >= kGrowFrom;
    return land < at.ai_colony_below_land || (!room && (buildings > at.ai_colony_buildings || big_cities > 1 || large));
}

std::int32_t Engine::land_rank(const AiPlayer& p) const {
    // -1 another own city has no land measured, 0 another has more, 1 the largest.
    const CityPlan* here = nullptr;
    for (const CityPlan& r : p.plans) {
        if (r.island == p.island && r.city == p.city) {
            here = &r;
        }
    }
    if (here == nullptr) {
        return 1;
    }
    std::int32_t rank = 1;
    for (const CityPlan& r : p.plans) {
        if (&r == here) {
            continue;
        }
        const City* c = city(r.island, r.city);
        if (c == nullptr || c->owner != p.player) {
            continue;
        }
        // Open1602: an improved computer's young colony (before its settlers) does not make the
        // older city a second one; were it given up, the older one would stay a second city for good.
        if (!classic() && r.stage < stage::kSettlers) {
            continue;
        }
        if (r.land == 0) {
            return -1;
        }
        if (r.land > here->land) {
            rank = 0;
        }
    }
    // Open1602: a city with land enough for a main city stays one, however much more another city
    // of the computer has. The original makes the city with less land a second city that grows
    // goods for the other; on large islands far apart that leaves the first city short of food
    // while its land lies empty.
    if (rank == 0 && !classic() && here->land >= kGrowFrom) {
        rank = 1;
    }
    return rank;
}

std::uint32_t Engine::luxury_in_stock(const AiPlayer& p, const City& c, const CityPlan& r, std::uint32_t level) const {
    // Luxury goods the city has enough of (4 t with an own producer, else 20 t).
    const auto t = [](bool own) { return (own ? 4U : 20U) * kTon; };
    std::uint32_t n = 0;
    if (level >= 2) {
        n += c.stock(ware::kSpices) > t(r.slots[kSlotSpices].count != 0) ? 1U : 0U;
        n += c.stock(ware::kTobaccoGoods) >= t(r.slots[kSlotTobaccoGoods].count != 0) ? 1U : 0U;
        n += c.stock(ware::kAlcohol) >= t(r.slots[kSlotWine].count != 0 || r.slots[kSlotRum].count != 0) ? 1U : 0U;
    }
    if (level >= 3) {
        n += c.stock(ware::kCocoa) >= t(r.slots[kSlotCocoa].count != 0) ? 1U : 0U;
    }
    if (level >= 4) {
        n += c.stock(ware::kClothes) >= t(p.present[kSlotTailor]) ? 1U : 0U;
        n += c.stock(ware::kJewellery) >= t(p.present[kSlotGoldsmith]) ? 1U : 0U;
    }
    return n;
}

// ---------------------------------------------------------------------------------------------
// Build orders of the stages (task 5)
//
// Each stage of a city tries what it needs in a fixed order and stops at the first entry that
// finds something to do. The orders are data (computer_orders.hpp): the original's, or a package's
// from its computers.toml.

std::uint32_t Engine::grown(const CityPlan& r, std::uint32_t n, bool any_stage) const {
    if (classic() || (r.stage < stage::kSecond && !any_stage)) {
        return n;
    }
    return grown_count(r.land, n, any_stage || m_grow_from == 0 ? kGrowFrom : m_grow_from);
}

std::uint32_t Engine::houses_wanted(const City& c, const CityPlan& r, std::uint32_t n, bool home) const {
    // The home city grows from kGrowLand tiles on rather than kGrowFrom: most home islands give
    // their main city between 1000 and 2000 tiles, and it stood at the order's number of houses.
    const std::uint32_t wanted = home ? std::max(grown(r, n), grown_count(r.land, n, kGrowLand)) : grown(r, n);
    if (wanted <= n) {
        return n;
    }
    // Houses beyond the original's number only while the city's houses move up: a new house starts
    // with the pioneers, and a city that keeps building them grows wide instead of tall, its
    // goods spread over houses that never reach the next class.
    std::uint32_t houses = 0;
    std::uint32_t pioneers = 0;
    for (const House& h : m_world.houses()) {
        if (h.island == c.island && h.city == c.index) {
            ++houses;
            pioneers += h.resident_class == 0 ? 1U : 0U;
        }
    }
    return pioneers * 8 <= houses ? wanted : n;
}

std::uint32_t Engine::deficit_houses(AiPlayer& p, const City& c, const CityPlan& r, std::uint32_t n) {
    // A rich capital stood at its order's 40 houses for hours because a colony's costs outran the
    // taxes, though more taxpayers were what it needed (docs/industrialist.md).
    const std::uint32_t houses = r.slots[kSlotHouses].count;
    if (houses < n || houses >= n + kDistrictHouses || r.stage < stage::kMerchants || !industrialist(p) ||
        net_income(p) >= 0 || &c != growth_capital(p) || !district_growth_allowed(p, Growth::Deficit) ||
        !supplies_growth(c)) {
        return n;
    }
    // The next few houses only once the last ones rose and pay a settler's taxes.
    constexpr std::uint32_t kBatch = 4;
    const auto* house = by_id(id::kHouse);
    if (house == nullptr || pioneer_houses(c) >= kBatch) {
        return n;
    }
    const std::uint64_t people = std::uint64_t{kBatch} * m_sheet.max_per_house(1);
    const Commitment plan{std::int64_t{kBatch} * house->build_cost.money, std::int64_t{kBatch} * house->running_cost};
    if (class_taxes(c, 1, people) <= plan.upkeep) {
        return n;
    }
    // Neither the materials nor the gold set aside for ascents, mine, toolsmith, colony and yard.
    if (!affordable(p, c, *house) || !keeps_upgrades(c, house->build_cost) || saving_for_mine(p, c, r) ||
        saving_for_smith(p, c, r)) {
        return n;
    }
    // The gold carries the loss to the horizon without the houses' taxes or a lucky sale.
    Budget budget = gold_budget(p);
    budget.reserved = std::max(budget.reserved, colony_savings(p)) + yard_savings(p);
    budget.net = std::min<std::int64_t>(budget.net, net_income(p));
    if (!budget.allows(plan)) {
        return n;
    }
    // What the newcomers eat and use as settlers comes in, or the store covers the rest.
    const auto covered = [&](std::uint8_t ware, std::uint64_t each) {
        const std::uint64_t use = demand(c, ware) + Sheet::per_minute(people * each);
        const std::uint64_t made = supply(c, ware);
        return made >= use || c.stock(ware) >= (use - made) * kFoodAheadMinutes;
    };
    const auto classes = m_sheet.classes();
    if (!covered(m_buildings.food_ware(), m_sheet.food_need()) || classes.size() < 2 ||
        !std::ranges::all_of(classes[1].needs, [&](const auto& need) { return covered(need.ware, need.amount); })) {
        return n;
    }
    return std::min(houses_wanted(c, r, n), n + kDistrictHouses);
}

bool Engine::first_need(AiPlayer& p, const City& c, const CityPlan& r, std::int32_t money,
                        std::span<const StageNeed> needs, bool grow) {
    const auto count = [&](std::uint32_t n) { return grow ? grown(r, n) : n; };
    // Open1602: an order's producers grow with the land only while the city has little of their
    // good; more would make goods nobody needs.
    const auto producers = [&](std::uint8_t slot, std::uint32_t n) {
        const ComputerSlot* k = computer_slot(slots(), slot);
        const std::uint8_t w = k == nullptr ? 0 : k->ware != 0 ? k->ware : k->count_ware;
        if (grow && !classic() && w != 0 && c.stock(w) >= kGrowStock * kStockUnitsPerTon) {
            return n;
        }
        return count(n);
    };
    if (!classic() && tailor_for_cloth(p, c, r)) {
        return true;
    }
    const auto holds = [&](StageNeed::When w) {
        switch (w) {
            case StageNeed::When::Never:
                return false;
            case StageNeed::When::Always:
                return true;
            case StageNeed::When::Gold4000:
                return money >= stage_gold(4000);
            case StageNeed::When::Gold5000:
                return money >= stage_gold(5000);
            case StageNeed::When::Gold8000:
                return money >= stage_gold(8000);
        }
        return false;
    };
    for (const StageNeed& n : needs) {
        if (!holds(n.when)) {
            continue;
        }
        bool found = false;
        switch (n.kind) {
            case StageNeed::Kind::Building:
                found = need(p, n.slot, producers(n.slot, n.n));
                break;
            case StageNeed::Kind::Market:
                found = need_market(p, n.n) || need_further_kontor(p);
                break;
            case StageNeed::Kind::Houses: {
                // Open1602: the home city of an improved computer that earns gold, from its
                // cities too, grows its houses with its land at once (houses_wanted): more
                // inhabitants pay more taxes. It stops while its supply does not carry more, and
                // its food and cloth grow ahead of the houses, and keep up with those it has.
                const bool home_city_here = rivals() && &c == home_city(p);
                const bool earns = home_city_here && earned_income(p) > 0 && civil_income(p) > 0 && !food_short(c);
                const bool wants_more = earns && houses_wanted(c, r, n.n, true) > r.slots[kSlotHouses].count;
                if (home_city_here && supply_ahead(p, c, r, wants_more)) {
                    found = true;
                    break;
                }
                // The same supply holds the home city once its order is through (`grow`): it went on
                // building houses whose settlers then lacked cloth and alcohol.
                const bool supplied = home_city_here ? supplies_growth(c) : true;
                const bool home = earns && supplied;
                // Nor its order's houses while a good it makes is used up and comes in short: their
                // people would only fall back (the order filled up a city whose cloth was gone).
                if (home_city_here && lacking_ware(c, true) != 0) {
                    break;
                }
                const bool scale = ((grow && supplied) || home) && district_growth_allowed(p, Growth::ScaledOrder);
                found = need_houses(p, scale  ? houses_wanted(c, r, n.n, home)
                                       : grow ? deficit_houses(p, c, r, n.n)
                                              : n.n);
            } break;
            case StageNeed::Kind::Public:
                found = need_public(p, n.slot, count(n.n), holds(n.flag));
                break;
            case StageNeed::Kind::Kontor:
                found = need_kontor(p, n.n);
                break;
            case StageNeed::Kind::Storehouse:
                found = need_storehouse(p, n.n);
                break;
            case StageNeed::Kind::Castle:
                found = need_castle(p);
                break;
            case StageNeed::Kind::Monument:
                found = need_denkmal(p);
                break;
            case StageNeed::Kind::Shipyard:
                found = need_shipyard(p);
                break;
            case StageNeed::Kind::Processing:
                found = processing(p);
                break;
            case StageNeed::Kind::IronTools:
                found = iron_tools(p);
                break;
            case StageNeed::Kind::Weapons:
                found = weapons(p);
                break;
            case StageNeed::Kind::Luxury:
                found = luxury(p, count(n.n), holds(n.flag));
                break;
            case StageNeed::Kind::ColonyLuxury:
                found = colony_luxury(p, c, r, n.n);
                break;
            case StageNeed::Kind::Tower:
                found = need_tower(p, 1, count(n.n));
                break;
            case StageNeed::Kind::RoadsIfMason:
                found = roads_if_mason(p);
                break;
            case StageNeed::Kind::Colony:
                found = want_colony(p, static_cast<std::uint8_t>(n.n), false, false);
                break;
            case StageNeed::Kind::Package:
                found = package_order(p, c, r, n.slot, count(n.n));
                break;
            case StageNeed::Kind::Crop:
                break;  // first_crops only: nothing a stage builds
        }
        if (found) {
            if (logging()) {
                if (m_last_need.size() <= p.player) {
                    m_last_need.resize(std::size_t{p.player} + 1, -1);
                }
                m_last_need[p.player] = static_cast<std::int32_t>(n.kind) << 8 | n.slot;
                CityVisits& v = visits_of(p, c);
                v.hold_kind = static_cast<std::uint8_t>(static_cast<std::uint8_t>(n.kind) + 1);
                v.hold_slot = n.slot;
            }
            return true;
        }
    }
    return false;
}

void Engine::unload_ship(AiPlayer& p, City& c) {
    if (!c.warehouse_x || !c.warehouse_y) {
        return;
    }
    for (Ship* s : own_ships(p)) {
        if (!s->target.empty() || s->total_load() == 0 || s->id == p.settle.ship) {
            continue;
        }
        if (building_in_reach(m_world, m_buildings, c.island, *c.warehouse_x, *c.warehouse_y, s->x, s->y)) {
            unload_at(c, *s, false, false);
            return;
        }
    }
}

std::uint32_t Engine::colony_fields(std::uint8_t max_stage) noexcept {
    switch (max_stage) {
        case stage::kSettlers:
        case stage::kMain:
        case stage::kMain2:
        case stage::kCitizens2:
            return 4;
        case stage::kCitizens:
        case stage::kMerchants:
        case stage::kMerchants2:
            return 6;
        case stage::kAristocrats:
        case stage::kAristocrats2:
            return 10;
        default:
            return 8;
    }
}

bool Engine::colony_luxury(AiPlayer& p, const City& c, const CityPlan& r, std::uint32_t tiles_per_field) {
    // Luxury crops of a colony by the highest stage the player reached (stage 1, 0x17).
    const std::uint32_t n = r.land / tiles_per_field;
    const std::uint32_t q = view(p).full_crops(c.island);
    const std::uint32_t cap = colony_fields(p.max_stage);
    switch (p.max_stage) {
        case stage::kSettlers:
        case stage::kMain:
        case stage::kMain2:
        case stage::kCitizens:
            return luxury(p, std::min(n, grown(r, cap, true)), true);
        case stage::kCitizens2:
            return luxury(p, std::min(n, grown(r, cap, true)), false);
        case stage::kCitizensSmall:
        case stage::kMerchantsSmall:
        case stage::kMerchants:
        case stage::kMerchants2:
        case stage::kAristocrats:
        case stage::kAristocrats2: {
            const std::uint32_t k = std::min(n, grown(r, cap, true));
            if (q == 1) {
                if (luxury(p, k, false)) {
                    return true;
                }
                const City* home = home_city(p);
                // Open1602: not for a home city with land enough to feed itself (more_food).
                if (!classic() && home != nullptr) {
                    for (const CityPlan& h : p.plans) {
                        if (h.island == home->island && h.city == home->index && h.land >= kGrowFrom) {
                            return false;
                        }
                    }
                }
                return home != nullptr && home->stock(m_buildings.food_ware()) < 8 * kTon && need(p, kSlotCattle, k);
            }
            return luxury(p, k, false);
        }
        default:
            return false;
    }
}

bool Engine::farm_animals(AiPlayer& p, const CityPlan& r) {
    // A second city without luxury crops keeps sheep and cattle, by the highest stage reached.
    const std::uint32_t n = r.land / 128;
    switch (p.max_stage) {
        case stage::kMain:
        case stage::kMain2:
            return need(p, kSlotSheep, std::min(n, grown(r, 4U, true)));
        case stage::kCitizens:
            return need(p, kSlotSheep, std::min(n, grown(r, 6U, true)));
        case stage::kCitizens2:
            return need(p, kSlotCattle, std::min(n, grown(r, 4U, true))) ||
                   need(p, kSlotSheep, std::min(n, grown(r, 4U, true)));
        case stage::kCitizensSmall:
        case stage::kMerchantsSmall:
        case stage::kAristocrats:
        case stage::kAristocrats2:
            return need(p, kSlotCattle, std::min(n, grown(r, 8U, true))) ||
                   need(p, kSlotSheep, std::min(n, grown(r, 8U, true)));
        case stage::kMerchants:
        case stage::kMerchants2:
            return need(p, kSlotCattle, std::min(n, grown(r, 6U, true))) ||
                   need(p, kSlotSheep, std::min(n, grown(r, 6U, true)));
        default:
            return false;
    }
}

void Engine::run_stage(AiPlayer& p, City& c, CityPlan& r) {
    const std::int32_t money = player(p).money;
    if (logging()) {
        CityVisits& v = visits_of(p, c);
        ++v.visits;
        v.stage = r.stage;
    }
    // When the city moves on (balance.toml [computer_stages]; the original's numbers by default).
    const Balance& at = m_world.balance();
    const auto has = [&](std::uint32_t gold) { return std::int64_t{money} >= stage_gold(gold); };
    // Main2's count of citizens begun to come, which an improved computer's rich exits also wait for.
    const bool citizens_come = population(c, 2) >= at.ai_citizens2_citizens / 2;
    // The stage's own Needs first, then the producers of the packages' goods its inhabitants want.
    // The lists this visit went through; once there is nothing to do, Open1602 goes through them
    // again with their numbers grown by the city's land, so that a large island fills up without
    // holding up the way to the next stage.
    std::vector<ComputerList> asked;
    const auto needs = [&](ComputerList list) {
        asked.push_back(list);
        return first_need(p, c, r, money, order_of(m_world.balance().computer_orders, list)) || package_chains(p, c, r);
    };
    // A city that stopped growing is given up after a while.
    const auto give_up = [&](std::uint32_t seconds) {
        if (last_town(p, c, r)) {
            return;
        }
        if (now_ms() - r.stage_ms >= std::uint64_t{seconds} * 1000 && (r.flags & city_flag::kAbandon) == 0) {
            r.flags |= city_flag::kAbandon;
            if (!classic()) {
                p.left_islands.emplace_back(r.island, std::max<std::uint64_t>(now_ms(), 1));
            }
            log(p, "city %u/%u: given up, %u inhabitants after %u s at stage 0x%02x (money %d)", r.island, r.city,
                population(c), seconds, unsigned{r.stage}, money);
        }
    };
    const auto idle = [&] {
        if (!classic()) {
            // A city at its last stage that earns well grows on the original's large islands too
            // (from kGrowLand tiles); before, it would spend what its next stage needs.
            m_grow_from = r.stage == stage::kAristocrats2 && net_income(p) >= kGrowIncome ? kGrowLand : kGrowFrom;
            for (const ComputerList list : asked) {
                if (first_need(p, c, r, money, order_of(m_world.balance().computer_orders, list), true)) {
                    m_grow_from = 0;
                    return;
                }
            }
            m_grow_from = 0;
        }
        // Open1602: the home city, its orders done, settles a further island for room to grow
        // (Rules::computer_cities). Only from the home city, where the ship loads.
        // So too, improved, when the home city lacks food or cloth its island has no room for and
        // no colony makes.
        const bool short_home = &c == home_city(p) && (home_shortfall(p, m_buildings.food_ware()) != 0 ||
                                                       home_shortfall(p, ware::kCloth) != 0);
        if (&c == home_city(p) && (wants_room(p) || short_home) && want_colony(p, 0, short_home, true)) {
            return;
        }
        if (logging()) {
            ++visits_of(p, c).done;
        }
        nothing_to_do(p);
    };

    if (start_timber_trip(p, c, r) || go_on_timber_trip(p) || wood_first(p, c, r)) {
        return;
    }
    if (resettles(p, c, r)) {
        set_stage(p, r, stage::kPioneers);
        return;
    }
    // Open1602: a city that cannot feed its inhabitants builds food producers first. A founded city
    // and the pioneers follow their orders (the fisher before the houses); need_houses asks for
    // food there.
    // Improved: also while the city's own producers make less than it eats and its stock would last
    // less than kFoodAheadMinutes at that shortfall, allowing for loaded ships due in time: the runs
    // carried a home city of 2200 for hours while its fields and pastures, with land and gold for
    // more, stayed as they were, until it starved. Not merely below the margin: the growing cities
    // then built food at every look and their stages stood still (no shipyard in three hours).
    // The Industrialist's also for the people its next rise brings (rise_food_behind).
    if (r.stage != stage::kFounded && r.stage != stage::kPioneers &&
        more_food(p, c, r, rivals() && (food_behind(c) || rise_food_behind(p, c)))) {
        return;
    }
    if (&c == home_city(p) && r.stage >= stage::kSettlers && alcohol_first(p)) {
        return;
    }
    if (smith_for_iron(p, c, r) != nullptr) {
        const auto before = p.stack.size();
        (void)need(p, kSlotToolsmith, r.slots[kSlotToolsmith].count + 1U);
        if (p.stack.size() > before) {
            log(p, "city %u/%u: toolsmith %u for its iron (%u t)", c.island, c.index,
                r.slots[kSlotToolsmith].count + 1U, c.available(ware::kIron) / kTon);
            return;
        }
    }
    if (settling_district(p, r)) {
        if (const auto* smith = additional_smith(p, c, r);
            smith && c.available(m_buildings.materials().tools) >= smith->build_cost.tools) {
            const auto before = p.stack.size();
            (void)need(p, kSlotToolsmith, r.slots[kSlotToolsmith].count + 1U);
            if (p.stack.size() > before) {
                return;
            }
        }
    }
    if (yard_against_pirates(p, c, r)) {
        return;
    }
    if (settling_district(p, r) && r.land >= kGrowFrom && develop_district(p, c, r)) {
        return;
    }
    // Open1602: the Industrialist's ore for a capital without a vein (ore_supplier), the city's
    // materials kept for the mine while it waits for them (saving_for_mine).
    // A timber outpost, which buys and gets nothing, becomes a colony first (kTimber below).
    if (r.stage != stage::kFounded && r.stage != stage::kPioneers && r.stage != stage::kTimber &&
        &c == ore_supplier(p) && (need_iron_mine(p, 1) || saving_for_mine(p, c, r))) {
        return;
    }
    // Open1602: a colony makes the food and cloth its home city has no room left to make.
    if (r.stage != stage::kFounded && r.stage != stage::kPioneers && &c != home_city(p) && grow_for_home(p, c, r)) {
        return;
    }
    if ((r.stage == stage::kColony || (&c == home_city(p) && r.stage >= stage::kSettlers)) && gain_crop(p)) {
        return;
    }
    // Open1602: an improved computer whose people want a good none of its islands grows the crop
    // for asks for the colony at every look of its home city, once the gold for it is saved
    // (colony_savings); the orders asked only at their steps, hours apart.
    if (&c == home_city(p) && colony_savings(p) != 0 && player(p).money >= planned_money(p) &&
        want_colony(p, 3, false, false)) {
        return;
    }
    // Open1602: the aggressor asks for its room colony at every look of its home city, after the
    // food it lacks and before its routine construction; the budget, the city limit, the spacing,
    // the load, the coast and the ship are want_colony's as for any colony.
    if (&c == home_city(p) && aggressor(p)) {
        // Provide a recruiting base before expanding for room, after urgent supplies.
        if (at.ai_castle_inhabitants != 0 && r.stage >= stage::kSettlers && p.castles.empty() && !p.pirates &&
            need_castle(p, true)) {
            return;
        }
        const char* hold = room_hold(p);
        // Food as the load only while the home keeps its own (spare_food), else bricks.
        if (hold == nullptr && want_colony(p, 0, false, colony_load_in_stock(p, true))) {
            if (logging()) {
                log_room(p, "under way");
            }
            return;
        }
        if (logging()) {
            log_room(p, hold != nullptr ? hold : room_blocker());
        }
    }
    // A prosperous city can otherwise spend every visit on the growing stage list before
    // reaching luxury(). Open its first local ore and gold lines after the urgent needs.
    // Only while the income carries the mine and one market of its chain: an early mine took the
    // aggressor into debt (sprawling-aggressor runs).
    const auto chain_upkeep = [&](std::uint8_t slot) {
        const auto def = need_def(slots(), slot, m_world.balance().computer_producers);
        const auto* mine = def ? by_id(def->fixed) : nullptr;
        const auto* market = by_id(id::kMarket);
        return mine == nullptr || market == nullptr ? std::numeric_limits<std::int64_t>::max()
                                                    : std::int64_t{mine->running_cost} + market->running_cost;
    };
    if (rivals() && !p.pirates && r.stage >= stage::kCitizens && money >= stage_gold(8000) && !food_short(c) &&
        !island_of(c.island).header.deposits.empty()) {
        const std::int64_t income = std::min<std::int64_t>(net_income(p), gold_budget(p).net);
        if ((income > chain_upkeep(kSlotIronMine) && need_iron_mine(p, 1)) ||
            (r.stage >= stage::kMerchants && income > chain_upkeep(kSlotGoldMine) && need_gold_mine(p))) {
            return;
        }
    }
    // Open1602: a farm without room for its fields moves (move_farm_later).
    if (r.move_x >= 0 && !classic() && relocate_farm(p, c, r)) {
        return;
    }
    // Open1602: a second city with land enough for a main city becomes one (see land_rank), and so
    // does one that no longer has a larger city beside it.
    if ((r.stage == stage::kSecond || r.stage == stage::kSecondLuxury || r.stage == stage::kSecondFarming) &&
        !classic() && (r.land >= kGrowFrom || land_rank(p) == 1)) {
        set_stage(p, r, stage::kMain);
        return;
    }

    // Open1602: a colony moves its Kontor up when its room or trade list is too small (colony_kontor).
    if ((r.stage == stage::kColony || r.stage == stage::kSecond || r.stage == stage::kSecondLuxury ||
         r.stage == stage::kSecondFarming) &&
        !classic() && colony_kontor(p, c)) {
        return;
    }

    switch (r.stage) {
        case stage::kFounded: {
            unload_ship(p, c);
            r.land = free_land(c.island, c.index, &r.land_percent);
            if (population(c) >= at.ai_pioneers_inhabitants) {
                set_stage(p, r, stage::kPioneers);
                return;
            }
            // The Industrialist's small colony (gain_colony) grows no town on a large island either: its
            // foresters and food took the plantation's gold, and the city was given up without one.
            if (becomes_colony(p, &c, r.land, building_count(c)) || (!is_home(p, c) && colony_stays_small(p, r))) {
                set_stage(p, r, stage::kColony);
                return;
            }
            if (needs(ComputerList::Founded)) {
                return;
            }
            give_up(at.ai_founded_abandon_seconds);
            return;
        }
        case stage::kTimber: {
            if (is_home(p, c) || !industrialist(p)) {
                set_stage(p, r, stage::kFounded);  // the last city left, a new capital, or another character's
                return;
            }
            // The only vein for the home city's tools: goal_crop asks no colony for ore while an own
            // city has some, and the outpost never got the tools and bricks of the mine.
            if (const auto mine = need_def(slots(), kSlotIronMine, at.computer_producers);
                mine && &c == ore_supplier(p)) {
                if (const auto* b = by_id(mine->fixed);
                    b != nullptr && unlocked(p, *b) && money >= std::int64_t{b->build_cost.money}) {
                    log(p, "timber outpost %u/%u: becomes a colony for its ore", r.island, r.city);
                    set_stage(p, r, stage::kColony);
                    return;
                }
            }
            if (!need(p, kSlotWoodcutter, kTimberForesters)) {
                if (r.slots[kSlotWoodcutter].count == 0) {
                    give_up(at.ai_founded_abandon_seconds);
                }
                nothing_to_do(p);
            }
            return;
        }
        case stage::kColony: {
            if (colony_stays_small(p, r)) {
                return;
            }
            if (needs(ComputerList::Colony)) {
                return;
            }
            if (view(p).full_crops(c.island) == 0) {
                const std::uint32_t n =
                    std::min(r.land / at.ai_colony_animal_tiles, grown(r, at.ai_colony_animals, true));
                if (need(p, kSlotSheep, n) || need(p, kSlotCattle, n)) {
                    return;
                }
            } else if (colony_luxury(p, c, r, at.ai_colony_luxury_tiles)) {
                return;
            }
            if (needs(ComputerList::ColonyMaterials)) {
                return;
            }
            idle();
            return;
        }
        case stage::kPioneers: {
            unload_ship(p, c);
            if (population(c) >= at.ai_settlers_inhabitants) {
                set_stage(p, r, stage::kSettlers);
                return;
            }
            if (needs(ComputerList::Pioneers)) {
                return;
            }
            give_up(at.ai_pioneers_abandon_seconds);
            return;
        }
        case stage::kSettlers: {
            const bool grown =
                (r.slots[kSlotHouses].count >= at.ai_grown_houses && population(c, 1) >= at.ai_grown_settlers) ||
                now_ms() - r.stage_ms > std::uint64_t{at.ai_grown_seconds} * 1000;
            if (grown) {
                // A first colony before the city grows on (the original waits for it forever if no
                // island is found, S-097; Open1602 goes on once the search has failed). Not if the
                // scenario forbids colonies.
                const bool colony_first = kontor_level(c) == 1 && settled_cities(p) < 2 &&
                                          (!p.colony_failed || classic()) &&
                                          !player(p).scenario.has(scenario_flag::kNoColonies);
                // Open1602: an improved computer that cannot found its first colony yet (it has not
                // the gold) does not wait for it with its city at the settlers' houses; it moves on
                // and founds the colony later (the main city asks for one too).
                const bool waits = colony_first && (want_colony(p, 1, true, true) || classic() || p.settle.active);
                if (!waits &&
                    (has(at.ai_grown_money) || incomes_ok(p, static_cast<std::int32_t>(at.ai_grown_income)))) {
                    const std::int32_t rank = land_rank(p);
                    if (rank == 0) {
                        set_stage(p, r, stage::kSecond);
                        return;
                    }
                    if (rank == 1) {
                        set_stage(p, r, stage::kMain);
                        return;
                    }
                }
            }
            if (needs(ComputerList::Settlers)) {
                return;
            }
            if (population(c, 1) >= at.ai_settlers_luxury_settlers) {
                (void)(processing(p) || luxury(p, at.ai_settlers_luxury_fields, true));
            }
            return;
        }
        case stage::kSecond: {
            if (needs(ComputerList::Second)) {
                return;
            }
            set_stage(p, r, view(p).full_crops(c.island) != 0 ? stage::kSecondLuxury : stage::kSecondFarming);
            return;
        }
        case stage::kSecondLuxury: {
            if (needs(ComputerList::SecondLuxury)) {
                return;
            }
            idle();
            return;
        }
        case stage::kSecondFarming: {
            if (needs(ComputerList::SecondFarming) || farm_animals(p, r) || need_tower(p, 1, 6)) {
                return;
            }
            idle();
            return;
        }
        case stage::kMain: {
            if ((population(c, 1) >= at.ai_main2_settlers && has(at.ai_main2_money)) || has(at.ai_main2_rich_money)) {
                if (kontor_level(c) < 3 && settled_cities(p) < 3 && want_colony(p, 2, false, true)) {
                    return;
                }
                set_stage(p, r, stage::kMain2);
                return;
            }
            if (tools_first(p, c, r, ComputerList::Main) || needs(ComputerList::Main) ||
                needs(ComputerList::MainRich)) {
                return;
            }
            if (has(at.ai_main_idle_money)) {
                idle();
            }
            return;
        }
        case stage::kMain2: {
            // Open1602: an improved computer whose houses rose to citizens already, with an income,
            // moves on with them: before, the stage could trail the houses by hours, waiting for gold
            // or a luxury good in store while its lists built nothing new.
            const bool risen = rivals() && citizens_come && net_income(p) > 0 &&
                               std::int64_t{money} >= stage_gold(at.ai_citizens_money) / 4;
            if (risen ||
                (has(at.ai_citizens_money) && !want_colony(p, 2, false, true) &&
                 (luxury_in_stock(p, c, r, 2) > at.ai_citizens_luxury || kontor_level(c) > at.ai_citizens_kontor))) {
                set_stage(p, r, stage::kCitizens);
                return;
            }
            if (tools_first(p, c, r, ComputerList::Main2) || needs(ComputerList::Main2)) {
                return;
            }
            idle();
            return;
        }
        case stage::kCitizens: {
            // Open1602 (f39, x3 o4-707-p0 P1): an improved computer whose citizens are there, with an
            // income, moves on without the gold in store, as from kMain2 (risen): a poor computer
            // whose costs track its taxes never held the 6,001 gold and waited 3.6 hours here while
            // its lists built nothing new; the budget still weighs every building of the next stage.
            if (citizens_rise(population(c, 2) >= at.ai_citizens2_citizens, has(at.ai_citizens2_money),
                              rivals() && net_income(p) > 0) ||
                gold_exit(rivals(), has(at.ai_citizens2_rich_money), citizens_come)) {
                set_stage(p, r, stage::kCitizens2);
                return;
            }
            if (tools_first(p, c, r, ComputerList::Citizens) || needs(ComputerList::Citizens)) {
                return;
            }
            idle();
            return;
        }
        case stage::kCitizens2: {
            if ((population(c, 2) >= at.ai_merchants_citizens && has(at.ai_merchants_money)) ||
                gold_exit(rivals(), has(at.ai_merchants_rich_money), citizens_come)) {
                set_stage(p, r, r.land < at.ai_merchants_land ? stage::kCitizensSmall : stage::kMerchants);
                return;
            }
            if (needs(ComputerList::Citizens2)) {
                return;
            }
            idle();
            return;
        }
        case stage::kCitizensSmall: {
            if (needs(ComputerList::CitizensSmall)) {
                return;
            }
            idle();
            return;
        }
        case stage::kMerchants: {
            if (population(c, 3) >= at.ai_merchants2_merchants || kontor_level(c) >= at.ai_merchants2_kontor) {
                set_stage(p, r, stage::kMerchants2);
                return;
            }
            if (needs(ComputerList::Merchants)) {
                return;
            }
            if (luxury_in_stock(p, c, r, 3) > 2 && needs(ComputerList::MerchantsLuxury)) {
                return;
            }
            if (needs(ComputerList::MerchantsTail)) {
                return;
            }
            idle();
            return;
        }
        case stage::kMerchants2:
        case stage::kMerchantsSmall: {
            const bool small = r.stage == stage::kMerchantsSmall;
            if (!small && has(at.ai_aristocrats_money) && population(c, 3) >= at.ai_aristocrats_merchants) {
                set_stage(p, r, r.land < at.ai_aristocrats_land ? stage::kMerchantsSmall : stage::kAristocrats);
                return;
            }
            if (small ? needs(ComputerList::MerchantsSmall) || needs(ComputerList::MerchantsSmallTail)
                      : needs(ComputerList::Merchants2) || needs(ComputerList::Merchants2Tail)) {
                return;
            }
            idle();
            return;
        }
        case stage::kAristocrats: {
            if (want_colony(p, 4, false, false)) {
                return;
            }
            if (luxury_in_stock(p, c, r, 4) > at.ai_aristocrats2_luxury && has(at.ai_aristocrats2_money)) {
                set_stage(p, r, stage::kAristocrats2);
                return;
            }
            if (needs(ComputerList::Aristocrats)) {
                return;
            }
            idle();
            return;
        }
        case stage::kAristocrats2: {
            if (needs(ComputerList::Aristocrats2)) {
                return;
            }
            idle();
            return;
        }
        default:
            set_stage(p, r, stage::kFounded);
            return;
    }
}

// ---------------------------------------------------------------------------------------------
// Needs

bool Engine::plan_building(AiPlayer& p, std::uint8_t task, const assets::BuildingType& b, std::uint8_t slot, bool force,
                           bool from_start) {
    if (!push(p, task, force)) {
        return false;
    }
    start_search(p, b, slot, from_start);
    if (logging()) {
        const LogOnly caches(*this);
        // What the building is weighed with today: its price and running costs; no value of its own.
        Commitment c;
        c.cost = b.build_cost.money;
        c.upkeep = b.running_cost;
        const City* at = current_city(p);
        log_decision(p, "build", b.id, at != nullptr ? at->island : -1, at != nullptr ? at->index : -1, c, b.ware);
        if (at != nullptr && b.ware != 0) {
            // shortcut: its good as made by the producers like it there, from now on, its inputs not
            // taken; upgrade when the projection runs the city's producers.
            const std::uint32_t horizon = m_world.balance().ai_budget_horizon_minutes;
            const Inflow made[] = {{b.ware, made_per_minute(*at, b), 1, horizon}};
            const std::optional<ActionValue> logged = log_value(p, "build", *at, made, c);
            // P2.9: the home build's rate for the colony patience rule (log_colony_rates), from the
            // player's own cities only.
            if (at->owner == p.player && c.cost > 0) {
                const ActionValue v =
                    logged ? *logged
                           : action_value(project_city(p, *at, horizon, made), project_city(p, *at, horizon), c);
                if (m_home_builds.size() <= p.player) {
                    m_home_builds.resize(std::size_t{p.player} + 1);
                }
                std::vector<HomeBuildValue>& list = m_home_builds[p.player];
                const std::uint64_t now = now_ms();
                std::erase_if(list, [&](const HomeBuildValue& h) {
                    return now - h.ms > std::uint64_t{horizon} * kGoodsMinuteMs;
                });
                list.push_back(
                    {now, v.gold.empty() ? 0 : v.gold[std::min<std::size_t>(horizon, v.gold.size() - 1)], c.cost});
            }
        }
    }
    return true;
}

void Engine::reserve(AiPlayer& p, const assets::BuildingType& b, std::int64_t extra_money) {
    // The costs leave the player and the city while the site is searched. The
    // original overwrites the building's gold with the fields' gold for farms (S-096); Open1602
    // keeps both.
    refund(p);
    City* c = current_city(p);
    if (c == nullptr) {
        return;
    }
    const auto& m = m_buildings.materials();
    Reservation& r = p.reserved;
    r.island = c->island;
    r.city = c->index;
    r.money = std::int64_t{b.build_cost.money} + extra_money;
    player(p).money = money_plus(player(p).money, -std::int64_t{r.money});
    log(p, "city %u/%u: reserve %lld gold for building %u (money left %d)", r.island, r.city,
        static_cast<long long>(r.money), b.id, player(p).money);
    r.wood = reserve_goods(p, *c, m.wood, b.build_cost.wood);
    r.bricks = reserve_goods(p, *c, m.bricks, b.build_cost.bricks);
    r.tools = reserve_goods(p, *c, m.tools, b.build_cost.tools);
    r.cannons = reserve_goods(p, *c, m.cannons, b.build_cost.cannons);
}

void Engine::refund(AiPlayer& p) {
    Reservation& r = p.reserved;
    if (r.empty()) {
        return;
    }
    if (Player* pl = m_world.player(p.player)) {
        pl->money = money_plus(pl->money, std::int64_t{r.money});
    }
    if (City* c = city(r.island, r.city); c != nullptr && c->owner == p.player) {
        const auto& m = m_buildings.materials();
        add_goods(*c, m.wood, r.wood);
        add_goods(*c, m.bricks, r.bricks);
        add_goods(*c, m.tools, r.tools);
        add_goods(*c, m.cannons, r.cannons);
    }
    r = Reservation{};
}

std::uint32_t Engine::processors_fed(const City& c, const CityPlan& r, const ComputerSlot& k) const {
    if (k.process_from == kNoProducer || k.process_per == 0) {
        return std::numeric_limits<std::uint32_t>::max();
    }
    const ComputerSlot* source = computer_slot(slots(), k.process_from);
    const std::uint8_t raw = source == nullptr ? 0 : source->ware != 0 ? source->ware : source->count_ware;
    return workshops_fed(r.slots[k.process_from].count, k.process_per, k.process_max,
                         raw != 0 && c.stock(raw) >= kGrowStock * kStockUnitsPerTon);
}

bool Engine::need(AiPlayer& p, std::uint8_t which, std::uint32_t n, bool cov) {
    (void)cov;
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr) {
        return false;
    }
    // Some Needs choose another building first (ComputerSlot::instead): wool and cloth from cotton
    // where it grows fully.
    const std::vector<ComputerProducer>& changes = m_world.balance().computer_producers;
    if (const ComputerSlot* k = computer_slot(slots(), which);
        k != nullptr && k->instead != kNoProducer && view(p).fertility(c->island, k->instead_crop).value_or(0) == 128) {
        // With `instead_unlocked`, only once its building is unlocked.
        bool open = k->instead_unlocked == kNoProducer;
        if (!open) {
            const auto first = need_def(slots(), k->instead_unlocked, changes);
            const assets::BuildingType* b = first ? by_id(first->fixed) : nullptr;
            open = b != nullptr && unlocked(p, *b);
        }
        if (open) {
            which = k->instead;
        }
    }
    const ComputerSlot* slot = computer_slot(slots(), which);
    if (slot != nullptr && slot->deposit == ware::kOre) {
        return need_iron_mine(p, n);
    }
    if (slot != nullptr && slot->deposit == ware::kGold) {
        return need_gold_mine(p);
    }
    const auto d = need_def(slots(), which, changes);
    if (!d || slot == nullptr) {
        return false;
    }
    if (which == kSlotWoodcutter && is_home(p, *c) && timber_covers(p, *c, *r)) {
        return false;
    }
    SlotState& s = r->slots[which];
    std::uint32_t wanted = n;
    if (slot->single_below_stock != 0) {
        // More than one only with the raw material in stock and as many producers that need it.
        std::uint32_t users = 0;
        for (const ComputerSlot& k : slots()) {
            users += k.after == which && r->slots[k.number].count != 0 ? 1U : 0U;
        }
        if (!(c->stock(slot->raw) >= slot->single_below_stock * kStockUnitsPerTon &&
              users >= slot->single_below_users)) {
            wanted = std::min<std::uint32_t>(wanted, 1);
        }
    }
    // Open1602: workshops only as many as the producers of their raw material keep busy (also a
    // mill, which the original builds without waiting for grain), unless a package's producer waits
    // for another or none.
    if (!classic() && slot->process_from != kNoProducer) {
        const ComputerProducer* own = producer_change(changes, which);
        if (own == nullptr || !own->after || *own->after == slot->process_from) {
            wanted = std::min(wanted, processors_fed(*c, *r, *slot));
        }
    }
    if (s.count >= wanted || s.attempts >= d->attempts) {
        return false;
    }
    // Processors only where their raw material is produced (NeedDef::after, a package may change
    // it). The original bounds the raw producers from above instead (ceil(raw / 2) <= n), so more
    // farms stop the workshop, and asks for bakeries even where no mill feeds them (S-098).
    const ComputerProducer* change = producer_change(changes, which);
    const bool original_bakery = which == kSlotBakery && classic() && (change == nullptr || !change->after);
    const bool stored_iron = rivals() && !p.pirates && which == kSlotToolsmith && d->after == kSlotSmelter &&
                             d->raw == ware::kIron && c->available(ware::kIron) >= kGrowStock * kTon;
    if (d->after != kNoProducer && r->slots[d->after].count == 0 && !original_bakery && !stored_iron) {
        return false;
    }
    // Conditions besides the count that stay the original's.
    if (slot->process_max != 0 && slot->process_from != kNoProducer &&
        n > std::uint32_t{slot->process_max} * r->slots[slot->process_from].count) {
        return false;
    }
    if (slot->raw_stock != 0 && c->stock(slot->raw) <= slot->raw_stock * kStockUnitsPerTon) {
        return false;
    }
    if (d->fertile != 0 && view(p).fertility(c->island, d->fertile).value_or(0) == 0) {
        return false;
    }
    const assets::BuildingType* b = d->fixed != 0 ? by_id(d->fixed) : producer(d->ware, d->raw);
    if (b == nullptr) {
        return false;
    }
    // Open1602: no further producer of a good that fills the warehouse.
    if (!classic() && s.count != 0 && stock_full(*c, b->ware)) {
        return false;
    }
    if (cloth_covered(p, *c, *r, *b)) {
        return false;
    }
    // Nor one of a good the Industrialist's capital gets from its other cities (reclaim_industry).
    if (made_elsewhere(p, *c, b->ware)) {
        return false;
    }
    if (!unlocked(p, *b)) {
        return d->type == NeedType::C;
    }
    const std::int64_t field_money = fields_money(*d);
    // Never hold the means of feeding the town or replenishing the materials themselves.
    const auto& m = m_buildings.materials();
    const bool essential =
        b->ware == m_buildings.food_ware() || b->ware == m.wood || b->ware == m.tools || b->ware == m.bricks;
    if (!slot_affordable(p, *c, *d, *b) ||
        (s.count && !essential && settling_district(p, *r) && !keeps_upgrades(*c, b->build_cost))) {
        return d->type == NeedType::B || d->type == NeedType::C;
    }
    const bool pushed = plan_building(p, d->task, *b, which, false, d->from_start);
    if (pushed) {
        reserve(p, *b, field_money);
    }
    return d->type == NeedType::D ? pushed : true;
}

std::int64_t Engine::fields_money(const NeedDef& d) const {
    if (d.field != 0) {
        if (const assets::BuildingType* f = producer(d.field, 0)) {
            return 64 * std::int64_t{f->build_cost.money};
        }
    }
    return 0;
}

bool Engine::slot_affordable(const AiPlayer& p, const City& c, const NeedDef& d, const assets::BuildingType& b) const {
    return affordable(p, c, b) &&
           (d.field == 0 || std::int64_t{player(p).money} > fields_money(d) + b.build_cost.money);
}

bool Engine::slot_affordable_now(const AiPlayer& p, std::uint8_t which) const {
    const City* c = current_city(p);
    const auto d = need_def(slots(), which, m_world.balance().computer_producers);
    if (c == nullptr || !d) {
        return false;
    }
    const assets::BuildingType* b = d->fixed != 0 ? by_id(d->fixed) : producer(d->ware, d->raw);
    return b != nullptr && slot_affordable(p, *c, *d, *b);
}

std::optional<std::uint8_t> Engine::package_slot(std::uint8_t w) const {
    for (const PackageNeed& n : m_package_needs) {
        if (n.ware == w) {
            return n.slot;
        }
    }
    return std::nullopt;
}

bool Engine::package_chains(AiPlayer& p, const City& c, const CityPlan& r) {
    if (m_package_needs.empty()) {
        return false;
    }
    std::vector<std::uint32_t> use(m_package_needs.size());
    for (std::size_t i = 0; i < use.size(); ++i) {
        use[i] = demand(c, m_package_needs[i].ware);
    }
    const std::vector<std::uint32_t> wanted = package_wanted(m_package_needs, use);
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        if (wanted[i] != 0 && package_need(p, c, r, m_package_needs[i], wanted[i])) {
            return true;
        }
    }
    return false;
}

bool Engine::package_order(AiPlayer& p, const City& c, const CityPlan& r, std::uint8_t w, std::uint32_t wanted) {
    // An order's entry for a good of a package: as many producers as it says, where the computers
    // have a producer for the good (package_needs).
    for (const PackageNeed& n : m_package_needs) {
        if (n.ware == w) {
            return package_need(p, c, r, n, wanted);
        }
    }
    return false;
}

bool Engine::package_need(AiPlayer& p, const City& c, const CityPlan& r, const PackageNeed& n, std::uint32_t wanted) {
    const SlotState& s = r.slots[n.slot];
    if (s.count >= wanted || s.attempts >= 2) {
        return false;
    }
    if (!classic() && s.count != 0 && stock_full(c, n.ware)) {
        return false;
    }
    // A workshop waits for the producer of its raw material. The original's Need of it is asked
    // for one; one of a package's comes in its own turn, as the city wants it too.
    if (n.raw_slot != kNoSlot && r.slots[n.raw_slot].count == 0) {
        if (n.raw_slot >= kSlots) {
            return false;
        }
        const std::size_t before = p.stack.size();
        (void)need(p, n.raw_slot, 1);
        return p.stack.size() > before;
    }
    if (n.fertile != 0 && view(p).fertility(c.island, n.fertile).value_or(0) == 0) {
        return false;
    }
    const assets::BuildingType* b = by_id(n.building);
    if (b == nullptr || !unlocked(p, *b)) {
        return false;
    }
    std::int64_t field_money = 0;
    if (n.field != 0) {
        if (const assets::BuildingType* f = producer(n.field, 0)) {
            field_money = 64 * std::int64_t{f->build_cost.money};
        }
    }
    if (!affordable(p, c, *b) || std::int64_t{player(p).money} <= field_money + b->build_cost.money) {
        return false;
    }
    if (!plan_building(p, n.task, *b, n.slot, false, false)) {
        return false;
    }
    reserve(p, *b, field_money);
    return true;
}

bool Engine::has_window(const Production& pr) noexcept {
    return pr.elapsed >= 60;
}

std::uint64_t Engine::made_rate(const Production& pr, std::uint64_t full) noexcept {
    return has_window(pr) ? std::uint64_t{pr.produced} * 60 / pr.elapsed : full / 2;
}

std::uint32_t Engine::good_per_farm(const AiPlayer& p, const City& c, std::uint8_t field) const {
    const Chain chain = colony_chain(p, field);
    if (chain.parts.empty() || chain.parts.front().first == nullptr) {
        return 0;
    }
    std::uint64_t made = made_per_minute(c, *chain.parts.front().first);
    if (chain.parts.size() > 1) {
        // Tobacco, sugar and cotton: as much as the workshop makes of the harvest.
        const assets::BuildingType* shop = chain.parts[1].first;
        const Sheet::Producer* rates = shop != nullptr ? m_sheet.producer(*shop) : nullptr;
        if (rates == nullptr || rates->raw_use == 0) {
            return 0;
        }
        made = made * rates->output / rates->raw_use;
    }
    return static_cast<std::uint32_t>(std::max<std::uint64_t>(made, 1));
}

std::uint32_t Engine::made_per_minute(const City& c, const assets::BuildingType& b) const {
    // What the producers of `b` in the city made in their statistics windows, on average; for none
    // that has run a minute yet, half the full rate.
    const Sheet::Producer* rates = m_sheet.producer(b);
    const std::uint64_t full = rates != nullptr ? rates->output : 0;
    const IslandMap& map = island_of(c.island).map;
    std::uint64_t sum = 0;
    std::uint32_t n = 0;
    for (const Production& pr : productions_on(c.island)) {
        if (!has_window(pr) || !map.contains(pr.x, pr.y)) {
            continue;
        }
        const MapCell& cell = map.top(pr.x, pr.y);
        if (cell.city != c.index || cell.empty() || m_buildings.by_sprite(cell.sprite) != &b) {
            continue;
        }
        sum += made_rate(pr, full);
        ++n;
    }
    return static_cast<std::uint32_t>(
        std::min<std::uint64_t>(n == 0 ? made_rate(Production{}, full) : sum / n, 0xFFFFFFFFU));
}

std::uint64_t Engine::full_speed(const assets::BuildingType& b) const {
    const Sheet::Producer* rates = m_sheet.producer(b);
    const std::uint64_t rate = rates != nullptr ? rates->output : 0;
    const std::uint32_t cycle = full_speed_seconds(b, m_sim.figures());
    return cycle > b.interval ? rate * b.interval / cycle : rate;
}

std::uint32_t Engine::roomy_share(const City& c, std::uint8_t ware) const {
    // A producer's statistics window counts the time it stood still over a full store and takes
    // minutes to forget it: a town whose store a ship had just emptied ordered more of the farms and
    // workshops that had filled it. The ledger tells that time from the time they were slow.
    const FlowTotals past = c.ledger.totals(ware, GoodsLedger::kQuarterMinutes);
    const std::uint64_t withheld = past.of(GoodsFlow::Withheld);
    if (classic() || withheld == 0) {
        return 0;
    }
    const IslandMap& map = island_of(c.island).map;
    std::uint64_t could = 0;
    for (const Production& pr : productions_on(c.island)) {
        if (!pr.enabled || !map.contains(pr.x, pr.y)) {
            continue;
        }
        const MapCell& cell = map.top(pr.x, pr.y);
        const assets::BuildingType* b =
            cell.city != c.index || cell.empty() ? nullptr : m_buildings.by_sprite(cell.sprite);
        could += b != nullptr && b->ware == ware ? full_speed(*b) * past.minutes : 0;
    }
    // With room for less than half the time nobody can tell how fast they are.
    if (withheld * 2 > could) {
        return 128;
    }
    const std::uint64_t share = past.of(GoodsFlow::Produced) * 128 / (could - withheld);
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(share, 128));
}

bool Engine::food_ahead(const City& c) const {
    const std::uint8_t food = m_buildings.food_ware();
    return std::uint64_t{supply(c, food)} * 4 >= std::uint64_t{demand(c, food)} * 5;
}

bool Engine::supplies_growth(const City& c) const {
    // A stock alone fills new houses that starve once it is eaten: the home city grows beyond its
    // order only while its own food comes in with a quarter to spare and every class living in it
    // is content (kContentForGrowth) with every good of theirs in store or coming in. A settler
    // without cloth or a citizen without alcohol turns discontent, the houses fall back and pay a
    // fraction; a good merely low in store, with the people content, holds nothing up.
    // Open1602: for an improved rival, so too while its own food covers three quarters and the
    // stock feeds them for kFoodAheadMinutes: a home island with no room left for farms got the
    // rest by ship and sat for hours on 20,000 gold and more, its houses never built.
    const std::uint8_t food = m_buildings.food_ware();
    const bool stocked = rivals() && std::uint64_t{supply(c, food)} * 4 >= std::uint64_t{demand(c, food)} * 3 &&
                         std::uint64_t{c.stock(food)} >= std::uint64_t{demand(c, food)} * kFoodAheadMinutes;
    return (food_ahead(c) || stocked) && residents_ready(c);
}

bool Engine::residents_ready(const City& c) const {
    for (std::size_t k = 0; k < c.inhabitants.size() && k < c.satisfaction.size(); ++k) {
        if (c.inhabitants[k] != 0 && c.satisfaction[k] < kContentForGrowth) {
            return false;
        }
    }
    // Contentment follows a missing good only after a while: nor while one of their goods that the
    // city makes is used up and comes in short.
    if (goods_lacking(c, true)) {
        return false;
    }
    return true;
}

bool Engine::goods_lacking(const City& c, bool content_too) const {
    return lacking_ware(c, content_too) != 0;
}

std::uint64_t Engine::stock_lasts(const City& c, std::uint8_t w) const {
    // A good its people do not use, or that the city makes enough of, lasts for good.
    const std::uint32_t used = demand(c, w);
    if (used == 0 || supply(c, w) >= used) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return std::uint64_t{c.stock(w)} * 256 / used;
}

std::uint32_t Engine::critical_short(PlayerId owner, std::uint8_t w) const {
    // Open1602: alcohol and cloth, what all the owner's cities use beyond what they make (1/32 t a
    // minute); the ships carry it between them. Food each city grows for itself (more_food).
    if (w != ware::kAlcohol && w != ware::kCloth) {
        return 0;
    }
    return goods_short(owner, w);
}

std::uint32_t Engine::goods_short(PlayerId owner, std::uint8_t w) const {
    // Open1602: what all the owner's cities use of a ware beyond what they make (1/32 t a minute).
    // Where it is short, the supply runs cannot bring enough however many ships sail: the
    // computer makes more of it (luxury) instead. Measured afresh at each look, so that a colony
    // that a rival takes or burns shows at once.
    std::uint64_t used = 0;
    std::uint64_t made = 0;
    for (const City& c : m_world.cities()) {
        if (c.owner == owner) {
            used += demand(c, w);
            made += supply(c, w);
        }
    }
    return used > made ? static_cast<std::uint32_t>(std::min<std::uint64_t>(used - made, 0xFFFFFFFFU)) : 0;
}

std::uint32_t Engine::ascent_extra(const City& c, std::size_t k, std::uint8_t w) const {
    // Open1602: half the people of class k - 1 risen into class k use what class k wants of the
    // good beyond what they used before.
    const auto& classes = m_buildings.resident_classes();
    if (k == 0 || k >= classes.size() || k - 1 >= c.inhabitants.size() || c.inhabitants[k - 1] == 0) {
        return 0;
    }
    const auto amount = [&](std::size_t of) { return m_sheet.need_amount(of, w); };
    const std::uint64_t up = amount(k);
    const std::uint64_t before = amount(k - 1);
    if (up <= before) {
        return 0;
    }
    const std::uint64_t risers = c.inhabitants[k - 1] / 2;
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(Sheet::per_minute(risers * (up - before)), 0xFFFFFFFFU));
}

std::uint32_t Engine::demand_ahead(const City& c, std::uint8_t w) const {
    // What the city uses now and what the next rise of each class adds (ascent_extra), where the
    // class below lives in the city.
    std::uint64_t sum = demand(c, w);
    const std::size_t n = m_buildings.resident_classes().size();
    for (std::size_t k = 1; k < n; ++k) {
        sum += ascent_extra(c, k, w);
    }
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(sum, 0xFFFFFFFFU));
}

std::uint32_t Engine::goods_ahead(PlayerId owner, std::uint8_t w) const {
    // Open1602: goods_short with the rise of the classes to come (demand_ahead): an improved
    // rival makes its goods before its houses rise, not once its new citizens go without.
    std::uint64_t used = 0;
    std::uint64_t made = 0;
    for (const City& c : m_world.cities()) {
        if (c.owner == owner) {
            used += demand_ahead(c, w);
            made += supply(c, w);
        }
    }
    return used > made ? static_cast<std::uint32_t>(std::min<std::uint64_t>(used - made, 0xFFFFFFFFU)) : 0;
}

bool Engine::ascent_ready(AiPlayer& p, const City& c, std::size_t k) {
    // Open1602: an improved rival lets its houses rise into class k only once that class's goods
    // are ready: its cities make at least kAscentMadeShare of what they will use after the rise
    // (demand_ahead), or a partner sells the good, and the city has kAscentStockMinutes of its use
    // after the rise in store (at least 10 t, at most a quarter of its Kontor); from the merchants
    // on a bought good twice that. Its food is not short. Risen without their goods, five hundred
    // citizens left again within the hour, and their taxes with them; asked for a quarter of an
    // hour in store of every good and food beyond its use, most home cities waited at the settlers
    // for the whole game.
    const auto& classes = m_buildings.resident_classes();
    if (k >= classes.size()) {
        return true;
    }
    const std::uint8_t food = m_buildings.food_ware();
    if (food_short(c)) {
        return false;
    }
    const auto ready = [&](std::uint8_t w) {
        const std::uint64_t use = std::uint64_t{demand(c, w)} + ascent_extra(c, k, w);
        if (w == food || use == 0) {
            return true;
        }
        const std::uint64_t cap = c.capacity / 4;
        const std::uint64_t store =
            std::min<std::uint64_t>(std::max<std::uint64_t>(10 * kTon, kAscentStockMinutes * use), cap);
        if (c.stock(w) < store) {
            return false;
        }
        std::uint64_t used = 0;
        std::uint64_t made = 0;
        for (const City& o : m_world.cities()) {
            if (o.owner == p.player) {
                used += demand_ahead(o, w);
                made += supply(o, w);
            }
        }
        if (4 * made < 3 * used) {
            // A good it makes none of needs twice the store (partners stopped selling, and their
            // runs came back empty) and is asked of a colony too (source_missing).
            if (!supply_source(p, c, w) ||
                ((k > kLockFromClass || made == 0) && c.stock(w) < std::min<std::uint64_t>(2 * store, cap))) {
                return false;
            }
        }
        return true;
    };
    // Open1602: a good that is not ready holds the rise only where the class would not be content
    // without it (counted as none at all): citizens are with three of their four goods, and a
    // city whose spices no partner sold and no island grew waited at the settlers for hours with
    // nine thousand gold.
    const auto missing = static_cast<std::size_t>(
        std::ranges::count_if(classes[k].needs, [&](const assets::ResidentClass::Need& n) { return !ready(n.ware); }));
    return missing == 0 || content_without(c, classes[k], k, missing);
}

bool Engine::content_without(const City& c, const assets::ResidentClass& rc, std::size_t k, std::size_t missing) {
    return content_at(c, rc, missing, k < c.tax_rate.size() ? c.tax_rate[k] : std::uint8_t{kFullSupply});
}

bool Engine::content_at(const City& c, const assets::ResidentClass& rc, std::size_t missing, std::uint8_t rate) {
    const std::uint64_t goods = std::uint64_t{kFullSupply} * (rc.needs.size() - std::min(missing, rc.needs.size()));
    return satisfaction_for(goods, c, rc, rate) >= kFullSupply;
}

std::uint8_t Engine::source_missing(AiPlayer& p, const City& c, std::size_t k) {
    // A good of class k (not food) that none of the computer's cities makes and the city has under
    // 10 t of.
    const auto& classes = m_buildings.resident_classes();
    if (k >= classes.size()) {
        return 0;
    }
    for (const assets::ResidentClass::Need& n : classes[k].needs) {
        const std::uint8_t w = n.ware;
        if (w == m_buildings.food_ware() || c.stock(w) >= 10 * kTon) {
            continue;
        }
        const bool made = std::ranges::any_of(m_world.cities(),
                                              [&](const City& o) { return o.owner == p.player && supply(o, w) != 0; });
        // Bought only, it counts as missing too: partners' Kontors ran empty, and a city that rose on
        // their spices lost its merchants within the hour.
        if (!made) {
            return w;
        }
    }
    return 0;
}

bool Engine::workshop_for(AiPlayer& p, const City& c, std::uint8_t w) {
    // Open1602: the tailor came only with the aristocrats' own stage, so the clothes they want were
    // never made before and their theatre never built: four rich computers waited at the merchants
    // for ten hours with the cloth in store.
    const CityPlan* r = current_plan(p);
    if (r == nullptr) {
        return false;
    }
    for (const ComputerSlot& k : slots()) {
        if (k.kind != ComputerSlot::Kind::Producer || k.ware != w || k.raw == 0 || k.field != 0 || k.deposit != 0 ||
            r->slots[k.number].count != 0 || c.stock(k.raw) < 10 * kTon) {
            continue;
        }
        const std::size_t before = p.stack.size();
        (void)need(p, k.number, 1);
        if (p.stack.size() > before) {
            log(p, "city %u/%u: a workshop for ware %u", c.island, c.index, unsigned{w});
            return true;
        }
    }
    return false;
}

std::size_t Engine::gate_class(const ComputerSlot& def, std::size_t from) const {
    // The lowest class from `from` on whose houses cannot do without the building: all the other
    // public buildings and the market do not serve it.
    House h;
    h.market = true;
    h.services = static_cast<assets::ServiceBits>(~def.service);
    const std::size_t n = m_buildings.resident_classes().size();
    for (std::size_t k = from; k < n; ++k) {
        if (!has_services(h, m_buildings, static_cast<std::uint8_t>(k))) {
            return k;
        }
    }
    return 0;
}

std::size_t Engine::user_class(const ComputerSlot& def) const {
    // Robbers come only to houses of citizens and better, so nobody below them uses the gallows.
    return def.service == house_service::kGalgen ? kLockFromClass : gate_class(def, 0);
}

bool Engine::houses_depend(const City& c, const ComputerSlot& def) const {
    return std::ranges::any_of(m_world.houses(), [&](const House& h) {  // ai-view: eigen: its own city's houses
        House without = h;
        without.services &= static_cast<assets::ServiceBits>(~def.service);
        return h.island == c.island && h.city == c.index && has_services(h, m_buildings, h.resident_class) &&
               !has_services(without, m_buildings, h.resident_class);
    });
}

bool Engine::lives_from(const City& c, std::size_t k) noexcept {
    for (std::size_t i = k; i < c.inhabitants.size(); ++i) {
        if (c.inhabitants[i] != 0) {
            return true;
        }
    }
    return false;
}

std::uint8_t Engine::lacking_ware(const City& c, bool content_too) const {
    // A class that lives in the city (discontent, unless `content_too`) with one of its goods (not
    // food) under a ton in stock and short in supply. With `content_too` only goods the city makes
    // itself count: one it has no producer for yet lacks from the start and shows in the
    // contentment; one it makes but too little of is used up before the people turn discontent.
    const auto& classes = m_buildings.resident_classes();
    for (std::size_t k = 0; k < classes.size() && k < c.inhabitants.size(); ++k) {
        if (c.inhabitants[k] == 0 ||
            (!content_too && k < c.satisfaction.size() && c.satisfaction[k] >= kContentForGrowth)) {
            continue;
        }
        for (const assets::ResidentClass::Need& n : classes[k].needs) {
            if (n.ware == m_buildings.food_ware() || c.stock(n.ware) >= kTon) {
                continue;
            }
            const std::uint32_t made = supply(c, n.ware);
            if (made < demand(c, n.ware) && (!content_too || made > 0)) {
                return n.ware;
            }
        }
    }
    return 0;
}

std::uint32_t Engine::pioneer_houses(const City& c) const {
    const auto& homes = m_world.houses();  // ai-view: eigen: only the current city's houses
    return static_cast<std::uint32_t>(std::ranges::count_if(
        homes, [&](const House& h) { return h.island == c.island && h.city == c.index && h.resident_class == 0; }));
}

std::int64_t Engine::stock_change(const City& c, std::uint8_t ware, std::uint32_t minutes) {
    // Older saves counted temporary reservations as consumption. Compare closed stocks instead.
    const auto& ledger = c.ledger;
    const auto closed = ledger.minutes_closed();
    if (closed <= minutes || minutes >= GoodsLedger::kMinutes || !ledger.used(ware)) {
        return 0;
    }
    const auto& samples = ledger.wares()[ware].minutes;
    const auto last = closed - 1;
    return std::int64_t{samples[last % samples.size()].stock} - samples[(last - minutes) % samples.size()].stock;
}

std::uint64_t Engine::district_materials(const TownZone& zone, std::uint8_t ware, std::uint32_t minimum_sites) const {
    const auto cost = [&](const assets::BuildingType* b) {
        if (b) {
            for (const auto& item : m_buildings.ware_costs(*b)) {
                if (item.ware == ware) {
                    return item.amount;
                }
            }
        }
        return 0U;
    };
    const auto upgrade = cost(m_buildings.first_house(1));
    std::uint64_t total = 0;
    // A nearly filled zone still takes the next batch: what does not fit opens the next district.
    const auto sites = std::max(zone.house_sites, minimum_sites);
    if (!sites) {
        return total;
    }
    total += std::uint64_t{sites} * (std::uint64_t{cost(by_id(id::kHouse))} + upgrade);
    if (!zone.district || zone.house_sites < minimum_sites) {
        total += cost(by_id(id::kMarket));
    }
    // Budget one shared building per missing service, then recalculate after placement.
    for (const auto slot : {kSlotKapelle, kSlotBrunnen}) {
        const auto* def = computer_slot(slots(), slot);
        const auto uncovered = slot == kSlotKapelle ? zone.without_chapel : zone.without_fire;
        if (uncovered && def && (slot == kSlotKapelle || static_cast<int>(uncovered) >= def->min_houses)) {
            total += cost(by_id(def->building));
        }
    }
    return total;
}

std::uint32_t tool_floor(std::uint32_t base, std::uint32_t houses) noexcept {
    return base * (1U + houses / kDistrictHouses);
}

std::uint8_t tool_link(std::uint32_t iron, std::uint32_t ore) noexcept {
    constexpr std::uint32_t waiting = kGrowStock * kTon;
    return iron >= waiting ? kSlotToolsmith : ore >= waiting ? kSlotSmelter : kSlotIronMine;
}

std::uint64_t producer_share(std::uint64_t built, std::uint32_t batch, std::uint32_t houses) noexcept {
    return houses != 0 ? built * batch / houses : 0U;
}

Engine::MaterialBudget Engine::upgrade_materials(const City& c, std::uint32_t batch) const {
    MaterialBudget budget;
    const auto& classes = m_buildings.resident_classes();
    if (c.material_lock || classes.size() < 2 || c.food_ratio < kFullSupply) {
        return budget;
    }
    // As in houses.cpp, the existing house must grow and the destination class
    // must be satisfied and served. Materials are precisely what we are planning for.
    std::array<std::uint32_t, assets::kMaxResidentClasses> ready{};
    const auto tiers = std::min(classes.size(), ready.size());
    // Within an Improved tick houses change only through execute(), which drops the counts.
    const bool reuse = m_in_tick && rivals();
    const auto counted = std::ranges::find_if(
        m_upgrade_ready, [&](const UpgradeReady& u) { return u.island == c.island && u.city == c.index; });
    if (reuse && counted != m_upgrade_ready.end()) {
        ready = counted->ready;
    } else {
        for (const House& h : m_world.houses()) {  // ai-view: eigen: only the current city's houses
            if (h.island != c.island || h.city != c.index) {
                continue;
            }
            const auto next = std::size_t{h.resident_class} + 1;
            if (next >= tiers || !classes[next - 1].max_per_house ||
                h.inhabitants() < classes[next - 1].max_per_house) {
                continue;
            }
            const auto content = next < c.satisfaction.size() ? c.satisfaction[next] : kFullSupply;
            if (ascent_open(c.food_ratio, content) && growth_rate(c, h) > 0 &&
                has_services(h, m_buildings, static_cast<std::uint8_t>(next))) {
                ++ready[next];
            }
        }
        if (reuse) {
            m_upgrade_ready.push_back({c.island, c.index, ready});
        }
    }
    const auto limit = std::max(1U, batch);
    for (auto& n : ready) {
        n = std::min(n, limit);
    }
    for (std::size_t k = 1; k < tiers; ++k) {
        const auto* target = ready[k] ? m_buildings.first_house(k) : nullptr;
        if (!target || std::ranges::any_of(m_buildings.ware_costs(*target),
                                           [&](const auto& cost) { return cost.amount > c.capacity; })) {
            continue;
        }
        // Recompute on demand. No stock is booked, and simultaneous queues share
        // the same working stock instead of accumulating one floor per tier.
        using Cost = assets::BuildingType::BuildCost;
        const auto add = [&](std::uint32_t Cost::*member) {
            const auto amount = target->build_cost.*member;
            auto& keep = budget.keep.*member;
            auto& forecast = budget.forecast.*member;
            keep = std::max(keep, amount);
            forecast = static_cast<std::uint32_t>(
                std::min<std::uint64_t>(c.capacity, forecast + std::uint64_t{ready[k]} * amount));
        };
        add(&Cost::wood);
        add(&Cost::tools);
        add(&Cost::bricks);
        add(&Cost::cannons);
    }
    return budget;
}

Engine::MaterialBudget Engine::growth_materials(const City& c, const CityPlan& r, const TownZone& zone,
                                                std::uint32_t batch) const {
    auto budget = upgrade_materials(c, batch);
    if (!batch) {
        return budget;
    }
    const auto& m = m_buildings.materials();
    struct Need {
        std::uint64_t wood = 0;
        std::uint64_t tools = 0;
        std::uint64_t bricks = 0;
        void add(const assets::BuildingType& b, std::uint64_t n) {
            wood += n * b.build_cost.wood;
            tools += n * b.build_cost.tools;
            bricks += n * b.build_cost.bricks;
        }
    };
    // The producers the plan counts, built again in the share the new houses take.
    Need built;
    for (const ComputerSlot& k : slots()) {
        if (k.kind != ComputerSlot::Kind::Producer || k.number >= r.slots.size() || r.slots[k.number].count == 0) {
            continue;
        }
        if (const auto* b = k.building != 0 ? by_id(k.building) : producer(k.ware, k.raw); b != nullptr) {
            built.add(*b, r.slots[k.number].count);
        }
    }
    const auto houses = r.slots[kSlotHouses].count;
    const auto room = [&](std::uint64_t own, std::uint64_t producers) {
        return static_cast<std::uint32_t>(
            std::min<std::uint64_t>(c.capacity, own + producer_share(producers, batch, houses)));
    };
    auto& out = budget.forecast;
    out.wood = room(out.wood + district_materials(zone, m.wood, batch), built.wood);
    out.tools = room(out.tools + district_materials(zone, m.tools, batch), built.tools);
    out.bricks = room(out.bricks + district_materials(zone, m.bricks, batch), built.bricks);
    return budget;
}

bool Engine::keeps_upgrades(const City& c, const assets::BuildingType::BuildCost& cost) const {
    const auto keep = upgrade_materials(c).keep;
    const auto& m = m_buildings.materials();
    const auto leaves = [&](std::uint8_t w, std::uint32_t spent, std::uint32_t held) {
        return !spent || !held || c.available(w) >= std::uint64_t{spent} + held;
    };
    return leaves(m.wood, cost.wood, keep.wood) && leaves(m.tools, cost.tools, keep.tools) &&
           leaves(m.bricks, cost.bricks, keep.bricks) && leaves(m.cannons, cost.cannons, keep.cannons);
}

bool Engine::tool_capacity_short(const City& c, const CityPlan& r, std::uint8_t link, std::uint32_t target) const {
    const auto tools = m_buildings.materials().tools;
    const auto stock = c.available(tools);
    const auto* smith = producer(tools, ware::kIron);
    const auto* rates = smith ? m_sheet.producer(*smith) : nullptr;
    if (stock >= target || !rates || !rates->output) {
        return false;
    }
    // Cover the forecast once, including workshops still waiting for their first cycle.
    const auto workshop_minutes = std::uint64_t{r.slots[link].count} * GoodsLedger::kQuarterMinutes;
    if (link == kSlotToolsmith) {
        return workshop_minutes * rates->output < target - stock;
    }
    const auto* smelter = producer(ware::kIron, ware::kOre);
    const auto* iron = smelter ? m_sheet.producer(*smelter) : nullptr;
    const auto needed = ((target - stock) * rates->raw_use + rates->output - 1) / rates->output;
    return iron && iron->output && c.available(ware::kIron) + workshop_minutes * iron->output < needed;
}

const assets::BuildingType* Engine::additional_smith(AiPlayer& p, const City& c, const CityPlan& r) {
    const auto& slot = r.slots[kSlotToolsmith];
    if (!slot.count || !settling_district(p, r) || r.land < kGrowFrom || slot.fail_level >= kNoSiteLevel ||
        !m_buildings.first_house(1) || c.available(ware::kIron) < kGrowStock * kTon) {
        return nullptr;
    }
    const auto& m = m_buildings.materials();
    const auto* smith = producer(m.tools, ware::kIron);
    const auto* rates = smith ? m_sheet.producer(*smith) : nullptr;
    const auto def = need_def(slots(), kSlotToolsmith, m_world.balance().computer_producers);
    if (!rates || !rates->output || !rates->raw_use || !def || slot.attempts >= def->attempts || def->ware != m.tools ||
        def->raw != ware::kIron || def->fixed || !unlocked(p, *smith) || stock_full(c, m.tools)) {
        return nullptr;
    }
    const auto& cost = smith->build_cost;
    if (player(p).money < cost.money || c.available(m.wood) < cost.wood || c.available(m.bricks) < cost.bricks ||
        c.available(m.cannons) < cost.cannons || c.capacity < cost.tools) {
        return nullptr;
    }
    // A busy quarter and real construction use justify expansion even with imported iron.
    // Leave enough iron for the existing users at their observed net draw.
    constexpr std::uint32_t minutes = GoodsLedger::kQuarterMinutes;
    const auto history = c.ledger.totals(m.tools, minutes);
    const auto made = history.of(GoodsFlow::Produced);
    const auto used = history.of(GoodsFlow::Construction);
    const auto iron = c.ledger.totals(ware::kIron, minutes);
    if (history.minutes < minutes || 4 * made < 3 * slot.count * rates->output * minutes || 2 * used < made ||
        std::uint64_t{c.available(ware::kIron)} + iron.in() < iron.out() + rates->raw_use * minutes) {
        return nullptr;
    }
    // Only while the free stock falls: a low stock alone is the normal state of a city spending
    // its tools on upgrades, and it asked for a smith in every city of a mature game.
    if (c.available(m.tools) >= used + cost.tools || stock_change(c, m.tools, minutes) >= 0) {
        return nullptr;
    }
    if (food_short(c) || food_behind(c)) {
        return nullptr;
    }
    const auto batch = growth_batch(gold_budget(p), {});
    const auto target = growth_materials(c, r, batch ? town_zone(p) : TownZone{}, batch).forecast.tools;
    return tool_capacity_short(c, r, kSlotToolsmith, target) ? smith : nullptr;
}

const assets::BuildingType* Engine::smith_for_iron(const AiPlayer& p, const City& c, const CityPlan& r) const {
    // One smith used two thirds of the iron of one mine and smelter: 80 to 150 t of it stood in the
    // warehouse for hours while the city bought its tools at 110 gold.
    const auto& slot = r.slots[kSlotToolsmith];
    const auto tools = m_buildings.materials().tools;
    if (!industrialist(p) || slot.count == 0 || slot.fail_level >= kNoSiteLevel || stock_full(c, tools)) {
        return nullptr;
    }
    const auto* smith = producer(tools, ware::kIron);
    const auto* rates = smith != nullptr ? m_sheet.producer(*smith) : nullptr;
    constexpr std::uint32_t minutes = GoodsLedger::kQuarterMinutes;
    const auto made = c.ledger.totals(tools, minutes);
    if (rates == nullptr || rates->output == 0 || made.minutes < minutes ||
        c.available(tools) < smith->build_cost.tools || player(p).money < smith->build_cost.money) {
        return nullptr;
    }
    // The smiths it has are at work: one built lately, or without a cart for its iron, is not yet.
    const bool busy = 4 * made.of(GoodsFlow::Produced) >= 3 * slot.count * rates->output * minutes;
    return busy && iron_waits(c.available(ware::kIron), c.ledger.totals(ware::kIron, minutes).in(), slot.count,
                              rates->raw_use, minutes)
               ? smith
               : nullptr;
}

bool Engine::saving_for_smith(AiPlayer& p, const City& c, const CityPlan& r) {
    // Stop deferring new houses in the last third of the quarter. Ascents remain open.
    constexpr auto minutes = GoodsLedger::kQuarterMinutes;
    if (c.ledger.minutes_closed() % minutes >= minutes * 2 / 3) {
        return false;
    }
    const auto* smith = additional_smith(p, c, r);
    return smith && c.available(m_buildings.materials().tools) <= smith->build_cost.tools;
}

bool Engine::saving_for_mine(const AiPlayer& p, const City& c, const CityPlan& r) {
    // Attempts past any order's count hold the id of the building the slot waits for (kTried).
    const auto& mine = r.slots[kSlotIronMine];
    if (!rivals() || p.pirates || p.strategy.character != character::kIndustrialist || mine.count != 0 ||
        mine.attempts <= std::numeric_limits<std::uint8_t>::max() || mine.fail_level >= kNoSiteLevel) {
        return false;
    }
    // The capital for its own mine. A capital without a vein has none to wait for; ore_supplier's
    // mine waited for tools and wood together as the capital's had (ore-supply runs).
    if (!((tool_link(c.available(ware::kIron), c.available(ware::kOre)) == kSlotIronMine && &c == growth_capital(p)) ||
          &c == ore_supplier(p))) {
        return false;
    }
    // Only while the mine comes within reach: an outpost that got no tools at all kept its wood for
    // one for 77 minutes.
    const auto* wanted = by_id(mine.attempts);
    if (wanted == nullptr) {
        return false;
    }
    // A colony without people for the capital's only ore waits as long as what it lacks comes in at
    // all: its hold ended a few tons of tools short, and a market and two plantations took them.
    if (population(c) == 0) {
        const auto& m = m_buildings.materials();
        const auto comes = [&](std::uint8_t w, std::uint32_t amount) {
            return c.available(w) >= amount || c.ledger.totals(w, GoodsLedger::kQuarterMinutes).in() != 0;
        };
        const auto& cost = wanted->build_cost;
        if (comes(m.tools, cost.tools) && comes(m.wood, cost.wood) && comes(m.bricks, cost.bricks)) {
            return true;
        }
    }
    return within_reach(p, c, r, wanted->build_cost);
}

bool Engine::within_reach(const AiPlayer& p, const City& c, const CityPlan& r,
                          const assets::BuildingType::BuildCost& cost) const {
    // By what came in during the last quarter of an hour, so a hold ends once nothing comes. A city
    // new at its stage has had no time to get anything: it waits that long.
    if (now_ms() - r.stage_ms < kToolWaitMinutes * 60'000) {
        return true;
    }
    const auto soon = [](std::int64_t missing, std::int64_t in, std::int64_t minutes) {
        return missing <= 0 || (in > 0 && missing * minutes <= in * std::int64_t{kToolWaitMinutes});
    };
    const auto comes = [&](std::uint8_t w, std::uint32_t amount) {
        constexpr std::uint32_t minutes = GoodsLedger::kQuarterMinutes;
        return soon(std::int64_t{amount} - c.available(w), static_cast<std::int64_t>(c.ledger.totals(w, minutes).in()),
                    minutes);
    };
    const auto& m = m_buildings.materials();
    return soon(std::int64_t{cost.money} - player(p).money, net_income(p), 1) && comes(m.tools, cost.tools) &&
           comes(m.wood, cost.wood) && comes(m.bricks, cost.bricks);
}

bool Engine::tools_first(AiPlayer& p, const City& c, const CityPlan& r, ComputerList order) {
    // Open1602 (docs/industrialist.md): a player has ore, smelter and toolsmith within
    // the hour. The main city's list has none of them, so they waited until its farms, markets and
    // houses were built and 1000 gold lay idle, while those took every ton of tools it bought.
    if (!industrialist(p) || &c != growth_capital(p) || settling_district(p, r) || food_short(c) || food_behind(c)) {
        return false;
    }
    const auto building = [&](std::uint8_t slot) -> const assets::BuildingType* {
        const auto d = need_def(slots(), slot, m_world.balance().computer_producers);
        return !d ? nullptr : d->fixed != 0 ? by_id(d->fixed) : producer(d->ware, d->raw);
    };
    const auto* mine = building(kSlotIronMine);
    const auto* smelter = building(kSlotSmelter);
    const auto* smith = building(kSlotToolsmith);
    if (mine == nullptr || smelter == nullptr || smith == nullptr || !unlocked(p, *smith)) {
        return false;
    }
    const bool vein = has_ore_vein(p, c);
    const bool ore = has_iron_mine(p) || c.available(ware::kOre) >= kGrowStock * kTon;
    if (!ore && !vein &&
        (tool_link(c.available(ware::kIron), c.available(ware::kOre)) != kSlotIronMine || ore_supplier(p) == nullptr)) {
        return false;  // iron in store keeps the smith at work, or no ore to be had: tools stay bought
    }
    // What the missing links cost together; a mine in another city takes that city's materials.
    assets::BuildingType::BuildCost bill;
    std::int64_t upkeep = 0;
    bool locked = false;
    const auto add = [&](const assets::BuildingType& b, bool here) {
        bill.money += b.build_cost.money;
        if (here) {
            bill.tools += b.build_cost.tools;
            bill.wood += b.build_cost.wood;
            bill.bricks += b.build_cost.bricks;
        }
        upkeep += b.running_cost;
        locked = locked || !unlocked(p, b);
    };
    std::uint8_t next = kNoSlot;
    const assets::BuildingType* link = nullptr;
    const auto want = [&](std::uint8_t slot, const assets::BuildingType& b, bool now) {
        add(b, now || slot != kSlotIronMine);
        if (link == nullptr && now) {
            next = slot;
            link = &b;
        }
    };
    if (!ore) {
        want(kSlotIronMine, *mine, vein);
    }
    if (r.slots[kSlotSmelter].count == 0) {
        want(kSlotSmelter, *smelter, ore);
    }
    if (r.slots[kSlotToolsmith].count == 0) {
        want(kSlotToolsmith, *smith, ore && r.slots[kSlotSmelter].count != 0);
    }
    if (bill.money == 0) {
        return false;
    }
    // Houses and their chapel go on: they take neither tools nor bricks, unlock the mine and pay for it.
    const auto grow = [&] {
        std::vector<StageNeed> homes;
        for (const StageNeed& n : order_of(m_world.balance().computer_orders, order)) {
            if ((n.kind == StageNeed::Kind::Public && n.slot == kSlotKapelle) ||
                (n.kind == StageNeed::Kind::Houses && c.available(m_buildings.materials().wood) >= bill.wood)) {
                homes.push_back(n);
            }
        }
        (void)first_need(p, c, r, player(p).money, homes);
        return true;
    };
    // The chain's running costs beside today's income and what its tools no longer cost to buy.
    constexpr std::uint32_t minutes = GoodsLedger::kQuarterMinutes;
    const auto tools = m_buildings.materials().tools;
    const auto bought = c.ledger.totals(tools, minutes).of(GoodsFlow::Bought);
    const std::int64_t income = net_income(p) + price_paid(p, tools, bought) / minutes - upkeep;
    const std::int64_t left = std::max<std::int64_t>(0, std::int64_t{player(p).money} - std::int64_t{bill.money});
    if (locked || heading_for_debt(left, income)) {
        return now_ms() - r.stage_ms < kToolGrowthMinutes * 60'000 && grow();
    }
    // A rich city skips the order with the quarry, and the next one waits for a vineyard's bricks:
    // one capital had none for 50 minutes beside its rock. Only once a task is pushed, so a spent
    // search or missing materials hold nothing, and only with rock in town: a search without it would
    // spend the one try the list has left when the mine's market brings the rock.
    if (bill.bricks > c.available(m_buildings.materials().bricks) && r.slots[kSlotStonemason].count == 0) {
        const auto before = p.stack.size();
        if (r.slots[kSlotQuarry].count != 0) {
            (void)need(p, kSlotStonemason, 1);
        } else if (r.slots[kSlotQuarry].attempts == 0 && owns_rock_slope(c)) {
            (void)need(p, kSlotQuarry, 1);
        }
        if (p.stack.size() != before) {
            log(p, "city %u/%u: slot %u first for the bricks of its own tools", c.island, c.index,
                unsigned{p.search.slot});
            return true;
        }
    }
    if (link == nullptr) {
        // The mine comes elsewhere: its gold waits with the materials of the workshops here.
        return within_reach(p, c, r, bill) && grow();
    }
    // The workshops' tools before the mine takes its gold: a computer buys only from the gold above
    // kComputerTradeReserve, so a smelter without tools stood unbuilt for 40 minutes after the mine.
    const auto& m = m_buildings.materials();
    const bool whole =
        c.available(m.tools) >= bill.tools && c.available(m.wood) >= bill.wood && c.available(m.bricks) >= bill.bricks;
    if (next == kSlotIronMine && !whole && within_reach(p, c, r, bill)) {
        return grow();
    }
    if (affordable(p, c, *link)) {
        const auto before = p.stack.size();
        (void)need(p, next, 1);
        if (p.stack.size() == before) {
            return false;  // no site: the list goes on
        }
        log(p, "city %u/%u: slot %u first for its own tools", c.island, c.index, unsigned{next});
        return true;
    }
    return within_reach(p, c, r, link->build_cost) && grow();
}

bool Engine::owns_rock_slope(const City& c) const {
    const IslandMap& map = island_of(c.island).map;
    const auto rock = [&](std::int32_t x, std::int32_t y) {
        const Tile t = tile(c.island, x, y);
        return t.valid() && t.kind == kind::kRock;
    };
    for (std::int32_t y = 0; y < static_cast<std::int32_t>(map.height()); ++y) {
        for (std::int32_t x = 0; x < static_cast<std::int32_t>(map.width()); ++x) {
            if (map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).city == c.index &&
                tile(c.island, x, y).kind == kind::kSlope &&
                (rock(x + 1, y) || rock(x - 1, y) || rock(x, y + 1) || rock(x, y - 1))) {
                return true;
            }
        }
    }
    return false;
}

bool Engine::has_ore_vein(const AiPlayer& p, const City& c) const {
    return std::ranges::any_of(island_of(c.island).header.deposits,
                               [&](const auto& d) { return mineable(p, d, ware::kOre); });
}

const City* Engine::capital_needing_ore(const AiPlayer& p) const {
    if (!rivals() || p.pirates || p.strategy.character != character::kIndustrialist) {
        return nullptr;
    }
    const City* capital = growth_capital(p);
    if (capital == nullptr || has_ore_vein(p, *capital)) {
        return nullptr;
    }
    if (smith_without_mine(p, *capital)) {
        return capital;
    }
    // Its first tool chain waits on ore (develop_district's tool_link) while it buys tools (buy_settings).
    const City::Trade* tools = capital->trade_of(m_buildings.materials().tools);
    return tools != nullptr && tools->buy && !has_iron_mine(p) &&
                   tool_link(capital->available(ware::kIron), capital->available(ware::kOre)) == kSlotIronMine
               ? capital
               : nullptr;
}

bool Engine::has_iron_mine(const AiPlayer& p) const {
    return std::ranges::any_of(p.plans, [&](const CityPlan& r) {
        const City* c = city(r.island, r.city);
        return r.slots[kSlotIronMine].count != 0 && c != nullptr && c->owner == p.player;
    });
}

bool Engine::smith_without_mine(const AiPlayer& p, const City& capital) const {
    // Open1602 (docs/industrialist.md): its vein ran out under a working toolsmith. The
    // iron in store lasts about as long as the next mine takes, so that mine is wanted at once, not
    // when the iron is gone, and also while the smith's output keeps the tool bid closed.
    const auto plan = std::ranges::find_if(
        p.plans, [&](const CityPlan& r) { return r.island == capital.island && r.city == capital.index; });
    return plan != p.plans.end() && plan->slots[kSlotToolsmith].count != 0 && !has_iron_mine(p);
}

bool Engine::needs_ore_colony(const AiPlayer& p) const {
    return capital_needing_ore(p) &&
           std::ranges::none_of(view(p).own_cities(), [&](const City* c) { return has_ore_vein(p, *c); });
}

const City* Engine::ore_supplier(const AiPlayer& p) {
    const City* capital = capital_needing_ore(p);
    if (!capital) {
        return nullptr;
    }
    const City* best = nullptr;
    std::uint32_t best_s = 0;
    for (const CityPlan& r : p.plans) {
        const City* c = city(r.island, r.city);
        if (c == nullptr || c->owner != p.player || c->island == capital->island || !has_ore_vein(p, *c)) {
            continue;
        }
        const auto seconds = freight_forecast(p, *c, *capital);
        if (best == nullptr || seconds < best_s) {
            best = c;
            best_s = seconds;
        }
    }
    return best;
}

const City* Engine::growth_capital(const AiPlayer& p) const {
    // Surveyed land includes built lots. Give established housing its footprint again
    // as a preference for growing an existing town over starting another.
    constexpr std::uint64_t kHouseTiles = 4;
    constexpr auto kDistrictTiles = kDistrictHouses * kHouseTiles;
    const auto room = [](const CityPlan& plan) { return plan.land + kHouseTiles * plan.slots[kSlotHouses].count; };
    const auto candidate = [&](const CityPlan& plan) -> const City* {
        const auto* c = city(plan.island, plan.city);
        return c && c->owner == p.player && population(*c) ? c : nullptr;
    };
    std::uint64_t best = 0;
    for (const auto& plan : p.plans) {
        if (candidate(plan)) {
            best = std::max(best, room(plan));
        }
    }
    // Within one district of the maximum, use stable map IDs regardless of visit order.
    const City* capital = nullptr;
    for (const auto& plan : p.plans) {
        if (room(plan) + kDistrictTiles < best) {
            continue;
        }
        const auto* c = candidate(plan);
        if (c && (!capital || std::pair{c->island, c->index} < std::pair{capital->island, capital->index})) {
            capital = c;
        }
    }
    return capital;
}

bool Engine::district_growth_allowed(AiPlayer& p, Growth growth) {
    const bool industrialist = rivals() && !p.pirates && p.strategy.character == character::kIndustrialist;
    if (growth == Growth::ScaledOrder && !industrialist) {
        return true;
    }
    const bool deficit = growth == Growth::Deficit;
    if (deficit && !industrialist) {
        return false;
    }
    if (!industrialist && (!rivals() || p.pirates || p.strategy.character != character::kSettler)) {
        return false;
    }
    if (growth == Growth::Frontier && !industrialist) {
        return true;
    }
    const City* capital = industrialist ? growth_capital(p) : home_city(p);
    if (!capital || !population(*capital) || capital->food_ratio < 128 || food_short(*capital) ||
        (!deficit && net_income(p) < 0)) {
        return false;
    }
    const City* here = current_city(p);
    if (deficit && here != capital) {
        return false;
    }
    if (industrialist && here != capital) {
        // House searches exhaust their sites only after repeated failures. Unaffordable
        // houses never reach the search, and a successful build clears the failure.
        const CityPlan* second = nullptr;
        bool stalled = false;
        for (const auto& plan : p.plans) {
            const auto& houses = plan.slots[kSlotHouses];
            if (plan.island == capital->island && plan.city == capital->index) {
                stalled = settling_district(p, plan) && houses.fail_level >= kNoSiteLevel;
            } else if (plan.land >= kGrowFrom && plan.stage >= stage::kSettlers &&
                       (!second || houses.count > second->slots[kSlotHouses].count)) {
                second = &plan;
            }
        }
        // Keep the largest existing satellite (plan order breaks ties) on its own
        // supplies. Never requisition a ship already serving the capital.
        const auto* house = by_id(id::kHouse);
        if (!stalled || !here || !second || second->island != here->island || second->city != here->index || !house ||
            !affordable(p, *here, *house) || !here->stock(m_buildings.food_ware()) || !supplies_growth(*here) ||
            std::ranges::none_of(m_world.ships(), [&](const Ship& ship) {  // ai-view: eigen: spare transport
                return ship.owner == p.player && !ship.sinking && healthy(ship) && free_holds(ship) &&
                       ship_idle(p, ship);
            })) {
            return false;
        }
    }
    if (growth == Growth::Supply) {
        return industrialist && here == capital;
    }
    // Open1602: settlers stay without alcohol, tobacco and spices. Until the first citizens the houses
    // of a stage's order wait only for food and cloth (supplies_growth), and for the toolsmith where an
    // own city has ore (tools_first): built before it, they put off the mine by up to an hour. Held for
    // every good, capitals stood at 32 houses for 90 minutes and never earned the gold for those goods.
    const auto tools = [&] {
        const auto plan = std::ranges::find_if(
            p.plans, [&](const CityPlan& r) { return r.island == capital->island && r.city == capital->index; });
        return (plan != p.plans.end() && plan->slots[kSlotToolsmith].count != 0) ||
               std::ranges::none_of(view(p).own_cities(), [&](const City* c) { return has_ore_vein(p, *c); });
    };
    if (deficit && !tools()) {
        return false;
    }
    const bool settlers = growth == Growth::ScaledOrder && population(*capital, 2) == 0 && tools();
    const auto& classes = m_buildings.resident_classes();
    for (std::size_t k = 0; !settlers && k < classes.size() && k < capital->inhabitants.size(); ++k) {
        if (capital->inhabitants[k] == 0) {
            continue;
        }
        for (const auto& need : classes[k].needs) {
            if (need.ware != m_buildings.food_ware() &&
                (need.ware >= capital->supply.size() || capital->supply[need.ware].ratio < 128)) {
                return false;
            }
        }
    }
    return std::ranges::none_of(m_world.houses(), [&](const House& h) {  // ai-view: eigen: capital houses
        return h.island == capital->island && h.city == capital->index && h.inhabitants() &&
               !has_services(h, m_buildings, h.resident_class);
    });
}

bool Engine::district_services(AiPlayer& p, const City& c, const CityPlan& r) {
    const auto before = p.stack.size();
    // Fill real coverage gaps first, including fire protection which isn't
    // a requirement for promotion. The usual ascent gates still apply.
    for (const auto slot : {kSlotBrunnen, kSlotKapelle, kSlotWirt, kSlotSchule, kSlotKlinik, kSlotKirche, kSlotBadehaus,
                            kSlotHochschule, kSlotTheater}) {
        const auto* def = computer_slot(slots(), slot);
        const bool chapel =
            slot == kSlotKapelle && m_buildings.first_house(1) && !c.inhabitants.empty() && c.inhabitants[0] != 0;
        if (def == nullptr || def->kind != ComputerSlot::Kind::Public ||
            (!chapel && r.slots[slot].fail_level >= kNoSiteLevel)) {
            continue;
        }
        const auto unprotected = [&](const House& h) {
            return h.island == c.island && h.city == c.index && !(h.services & def->service);
        };
        const auto& homes = m_world.houses();  // ai-view: eigen: fire protection in this city
        const bool gap =
            chapel ? std::ranges::any_of(homes, [&](const House& h) { return h.resident_class == 0 && unprotected(h); })
            : slot == kSlotBrunnen ? std::ranges::count_if(homes, unprotected) >= def->min_houses
                                   : service_gap(c, *def);
        if (gap) {
            (void)need_public(p, slot, r.slots[slot].count + 1U, true);
            if (p.stack.size() > before) {
                return true;
            }
        }
    }
    return false;
}

bool Engine::develop_district(AiPlayer& p, const City& c, const CityPlan& r) {
    const auto before = p.stack.size();
    const auto queued = [&] { return p.stack.size() > before; };
    const auto smiths = r.slots[kSlotToolsmith].count;
    const auto visit = visit_budget(p);
    const bool home = &c == home_city(p);
    if (p.budget < visit / 2 || food_short(c)) {
        return false;
    }
    // Goods its people lack hold the houses, not the producers of those goods: behind the same
    // check a capital short of cloth never ordered more and stopped growing for good.
    const bool grows = district_growth_allowed(p);
    if (!grows && !district_growth_allowed(p, Growth::Supply)) {
        return false;
    }
    Budget budget = gold_budget(p);
    budget.reserved = std::max(budget.reserved, colony_savings(p)) + yard_savings(p);
    const auto* house = by_id(id::kHouse);
    if (house == nullptr) {
        return false;
    }
    const auto batch = growth_batch(budget, Commitment{house->build_cost.money, house->running_cost});
    if (batch == 0) {
        return false;
    }
    // A richer capital gets more decisions per visit. Each building still goes
    // through the normal search, reservation and affordability checks.
    const auto spent = visit - p.budget;
    if (spent > static_cast<int>(batch / (home ? 2 : 4))) {
        return false;
    }
    const auto houses = r.slots[kSlotHouses].count;
    const auto food = m_buildings.food_ware();
    const auto forecast = [&](std::uint8_t ware) {
        // Count the incoming families as settlers, plus upgrades in existing homes.
        const std::uint64_t people = batch * m_sheet.max_per_house(1);
        const auto amount = ware == food ? m_sheet.food_need() : m_sheet.need_amount(1, ware);
        return planned_use(p, c, ware) + Sheet::per_minute(people * amount);
    };
    const auto made = supply(c, food);
    const auto eat = forecast(food);
    const bool fed = feeds_batch(made, eat, c.stock(food));
    // Give production a turn even with a full store. A newly built farm needs
    // time to produce, so don't spend the entire visit repeating its order.
    if (made < eat && (spent == 1 || !fed)) {
        (void)more_food(p, c, r, true);
        if (queued()) {
            return true;
        }
    }

    // Start the timber supply before the last planks go into houses. Without
    // them a city can no longer build either its services or its next forester.
    const auto wood = m_buildings.materials().wood;
    const auto pioneers = pioneer_houses(c);
    const auto* settler = m_buildings.first_house(1);
    const auto materials = growth_materials(c, r, town_zone(p), batch).forecast;
    const auto shortfall = [&](std::uint8_t w, std::uint32_t target) {
        return c.available(w) < target &&
               stock_change(c, w, GoodsLedger::kQuarterMinutes) < static_cast<std::int64_t>(target - c.available(w));
    };
    const auto limit = kMostWoodcutters + (settler ? houses / kDistrictHouses : 0U);
    const auto cutters = r.slots[kSlotWoodcutter].count;
    if (spent == 1 && cutters < limit &&
        (cutters < kMostWoodcutters ? c.available(wood) < materials.wood : shortfall(wood, materials.wood))) {
        (void)need(p, kSlotWoodcutter, cutters + 1U);
        if (queued()) {
            return true;
        }
    }
    const auto tools = m_buildings.materials().tools;
    if (spent == 1 && settler && !smiths && c.available(ware::kIron) >= kGrowStock * kTon &&
        shortfall(tools, materials.tools)) {
        const auto* smith = producer(tools, ware::kIron);
        const auto* rates = smith ? m_sheet.producer(*smith) : nullptr;
        const auto iron = c.ledger.totals(ware::kIron, GoodsLedger::kQuarterMinutes);
        // Keep enough iron for existing workshops before committing another smith.
        if (rates && rates->output &&
            std::uint64_t{c.available(ware::kIron)} + iron.in() >=
                iron.out() + rates->raw_use * GoodsLedger::kQuarterMinutes) {
            (void)need(p, kSlotToolsmith, 1);
            if (queued()) {
                return true;
            }
        }
    }
    // Another vein of the capital replaces the one that ran out while its iron lasts.
    if (industrialist(p) && &c == growth_capital(p) && has_ore_vein(p, c) && smith_without_mine(p, c)) {
        (void)need(p, kSlotIronMine, 1);
        if (queued()) {
            return true;
        }
    }
    // The Industrialist's capital makes its own tools for the coming ascents: the first link
    // back from the toolsmith whose input runs short. need() keeps its own limits.
    if (spent == 1 && settler && p.strategy.character == character::kIndustrialist && &c == growth_capital(p) &&
        shortfall(tools, materials.tools)) {
        const auto chain = tool_link(c.available(ware::kIron), c.available(ware::kOre));
        if (chain == kSlotIronMine || tool_capacity_short(c, r, chain, materials.tools)) {
            (void)need(p, chain, r.slots[chain].count + 1U);
            if (queued()) {
                return true;
            }
        }
    }
    // Wood and tools rarely stand in stock together while houses take both.
    if (saving_for_mine(p, c, r)) {
        return false;
    }
    if (district_services(p, c, r)) {
        return true;
    }

    // Prefer a missing processing link to planting still more raw material.
    // Draw on imports while the warehouse covers the projected shortfall.
    if (spent == 1 || goods_lacking(c, true)) {
        (void)processing(p);
        if (queued()) {
            return true;
        }
        for (const auto& crop : luxury_crops(p)) {
            const auto used = forecast(crop.good);
            const auto local = supply(c, crop.good);
            if (!crop.eligible || used <= local || c.stock(crop.good) >= (used - local) * kFoodAheadMinutes ||
                view(p).fertility(c.island, crop.field).value_or(0) != 128) {
                continue;
            }
            (void)need(p, crop.slot, r.slots[crop.slot].count + 1U);
            if (queued()) {
                return true;
            }
        }
        (void)supply_ahead(p, c, r, false);
        if (queued()) {
            return true;
        }
    }
    // A rolling target independent of the last stage's order. Bound the number
    // still waiting to rise, and check satisfaction and goods before every house.
    const bool ready = grows && fed && pioneers < batch && pioneers * 8 <= houses && residents_ready(c);
    if (ready) {
        (void)need_houses(p, houses + batch);
    }
    if (logging()) {
        log(p, "city %u/%u: district batch %u food %u/%llu pioneers %d: %s", c.island, c.index, batch, made,
            static_cast<unsigned long long>(eat), static_cast<int>(pioneers),
            queued() ? "housing"
            : !fed   ? "food"
            : !ready ? "waiting for residents or goods"
                     : "construction");
    }
    return queued();
}

bool Engine::supply_ahead(AiPlayer& p, const City& c, const CityPlan& r, bool growing) {
    // Short of gold, only where its own supply covers less than four fifths of the need: the rest
    // waits for gold to spare and, for food, for the stock to run low (a new farm's yield shows only
    // after a while). Ships and the trader bring some, but a city that lives on them starves when
    // they are late.
    const bool spare = std::int64_t{player(p).money} >= stage_gold(2000);
    const auto dire = [&](std::uint8_t w) { return std::uint64_t{supply(c, w)} * 5 < std::uint64_t{demand(c, w)} * 4; };
    // Food: while what comes in falls short of what its people eat (with a quarter more while it is
    // to grow).
    const std::uint8_t food = m_buildings.food_ware();
    const bool covered = growing ? food_ahead(c) : supply(c, food) >= demand(c, food);
    if (!covered && (dire(food) || (spare && c.stock(food) < 2 * kFoodStock * kStockUnitsPerTon)) &&
        more_food(p, c, r, true)) {
        return true;
    }
    // Cloth: one more sheep farm (cotton where it grows fully) while the cloth falls short and runs
    // out, once the weaving caught up with the farms (processing: one for every two), so that the
    // farms do not run ahead of a weaving whose yield has not shown yet.
    const std::uint32_t cloth = demand(c, ware::kCloth);
    const std::uint32_t farms = std::uint32_t{r.slots[kSlotSheep].count} + r.slots[kSlotCotton].count;
    const std::uint32_t weaving = std::uint32_t{r.slots[kSlotWebstube].count} + r.slots[kSlotWeberei].count;
    if (cloth != 0 && supply(c, ware::kCloth) < cloth && !food_lasts(c.stock(ware::kCloth), cloth) &&
        (spare || dire(ware::kCloth)) && farms < 2 * weaving + 2) {
        const std::size_t before = p.stack.size();
        (void)need(p, kSlotSheep, std::uint32_t{r.slots[kSlotSheep].count} + 1);
        if (p.stack.size() > before) {
            log(p, "city %u/%u: cloth short (%u/%u), a farm for it", r.island, r.city, supply(c, ware::kCloth), cloth);
            return true;
        }
    }
    return false;
}

bool Engine::more_food(AiPlayer& p, const City& c, const CityPlan& r, bool ahead) {
    if (classic() || population(c) == 0 || (!ahead && !food_short(c))) {
        return false;
    }
    const auto food = m_buildings.food_ware();
    if (const auto inbound = food_inbound(p, c);
        inbound != 0 && std::min<std::uint64_t>(c.capacity, c.stock(food) + inbound) >=
                            std::uint64_t{demand(c, food)} * kFoodAheadMinutes) {
        return false;
    }
    const std::vector<ComputerProducer>& changes = m_world.balance().computer_producers;
    const auto building = [&](std::uint8_t slot) -> const assets::BuildingType* {
        const auto d = need_def(slots(), slot, changes);
        return !d ? nullptr : d->fixed != 0 ? by_id(d->fixed) : producer(d->ware, d->raw);
    };
    const auto upkeep = [&](std::uint8_t slot) -> std::uint64_t {
        const assets::BuildingType* b = building(slot);
        return b != nullptr ? b->running_cost : 0;
    };
    const auto fed = [&](std::uint8_t slot) {
        const ComputerSlot* k = computer_slot(slots(), slot);
        return k != nullptr && r.slots[slot].count < processors_fed(c, r, *k);
    };
    // The ways to more food, each by what it adds a minute and what it costs a minute to run: a
    // workshop whose raw material the city already makes costs only its own upkeep; a new chain
    // the upkeep of its workshop and of the farms that feed it (one for every two). What a building
    // makes is what the city's own buildings of its kind make (a fisher by a sea with few fish
    // makes little), so the computer picks what pays best on this island.
    struct Way {
        std::uint8_t slot;       ///< what is built next
        std::uint8_t end;        ///< what makes the food
        std::uint64_t food = 0;  ///< 1/32 t a minute
        std::uint64_t cost = 0;  ///< gold a minute
    };
    std::vector<Way> ways;
    // `end` makes the food; `links` are its raw material's producers, the next first, each with
    // how many of them one `end` needs.
    const auto add = [&](std::uint8_t end, std::initializer_list<std::pair<std::uint8_t, std::uint32_t>> links) {
        const assets::BuildingType* b = building(end);
        if (b == nullptr) {
            return;
        }
        Way w{end, end, made_per_minute(c, *b), upkeep(end)};
        if (w.food == 0) {
            return;  // the city's own buildings of its kind make nothing here (a fisher by a sea without fish)
        }
        if (links.size() != 0 && !fed(end)) {
            // A whole new chain; built from the first link whose own raw material is there.
            for (const auto& [slot, per] : links) {
                w.cost += per * upkeep(slot);
            }
            for (const auto& [slot, per] : links) {
                w.slot = slot;
                if (fed(slot)) {
                    break;
                }
            }
        }
        ways.push_back(w);
    };
    add(kSlotFisher, {});
    add(kSlotButcher, {{kSlotCattle, 2}});
    add(kSlotBakery, {{kSlotMill, 2}, {kSlotGrain, 4}});
    // Not only the best on paper: each way counts for less the more of it the city has, and one of
    // those nearly as good as the best is taken at random, so cities mix fishers, pastures and
    // fields instead of building one kind only.
    const auto score = [&](const Way& w) { return food_way_score(w.food, w.cost, r.slots[w.end].count); };
    std::ranges::stable_sort(ways, [&](const Way& a, const Way& b) { return score(a) > score(b); });
    std::size_t close = 0;
    while (close < ways.size() && score(ways[close]) * 3 >= score(ways[0]) * 2) {
        ++close;
    }
    if (close > 1) {
        std::swap(ways[0], ways[rng().below(static_cast<std::uint32_t>(close))]);
    }
    for (const Way& w : ways) {
        const std::size_t before = p.stack.size();
        (void)need(p, w.slot, std::uint32_t{r.slots[w.slot].count} + 1);
        if (p.stack.size() > before) {
            log(p, "city %u/%u: %s, slot %u (%llu/min for %llu gold)", r.island, r.city,
                ahead && !food_short(c) ? "food ahead" : "short of food", w.slot,
                static_cast<unsigned long long>(w.food), static_cast<unsigned long long>(w.cost));
            // A way whose building failed already does not hold up the stage's list as well: the
            // city goes on with it while the food producer is tried again.
            return r.slots[w.slot].fail_level == 0;
        }
    }
    return false;
}

bool Engine::need_iron_mine(AiPlayer& p, std::uint32_t n) {
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr) {
        return false;
    }
    const std::optional<NeedDef> found = need_def(slots(), kSlotIronMine, m_world.balance().computer_producers);
    if (!found) {
        return false;  // a package removed the iron mine
    }
    const NeedDef& def = *found;
    SlotState& s = r->slots[kSlotIronMine];
    const std::uint32_t wanted = civ_level(p) >= 2 ? n : 1;
    const std::uint8_t blocked = std::max<std::uint8_t>(2, def.attempts);
    if (s.count >= wanted || s.attempts >= def.attempts) {
        return false;
    }
    if (ore_in_store_waits(!classic(), c->stock(ware::kOre), 8 * kTon)) {
        s.attempts = blocked;  // enough ore
        return false;
    }
    if (!has_ore_vein(p, *c)) {
        s.attempts = blocked;
        return false;
    }
    const assets::BuildingType* b = by_id(def.fixed);
    if (b == nullptr || !unlocked(p, *b)) {
        return false;
    }
    if (rivals()) {
        return develop_mine(p, *b, kSlotIronMine);
    }
    if (!affordable(p, *c, *b)) {
        return false;
    }
    if (plan_building(p, kIronMine, *b, kSlotIronMine, false, true)) {
        reserve(p, *b);
    }
    return true;
}

bool Engine::ore_in_store_waits(bool improved, std::uint32_t stock, std::uint32_t limit) noexcept {
    // Open1602 (issue 983): an improved computer keeps 10 to 15 t of ore in store and buys it in;
    // with the store as the gate its own vein was never mined while its money lasted.
    return !improved && stock >= limit;
}

bool Engine::need_gold_mine(AiPlayer& p) {
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr) {
        return false;
    }
    const std::optional<NeedDef> found = need_def(slots(), kSlotGoldMine, m_world.balance().computer_producers);
    if (!found) {
        return false;  // a package removed the gold mine
    }
    const NeedDef& def = *found;
    SlotState& s = r->slots[kSlotGoldMine];
    if (s.count != 0 || s.attempts >= def.attempts) {
        return false;
    }
    if (std::ranges::none_of(island_of(c->island).header.deposits,
                             [&](const auto& d) { return mineable(p, d, ware::kGold); })) {
        s.attempts = std::max<std::uint8_t>(2, def.attempts);
        return false;
    }
    const assets::BuildingType* b = by_id(def.fixed);
    if (b == nullptr || !unlocked(p, *b)) {
        return false;
    }
    if (rivals()) {
        return develop_mine(p, *b, kSlotGoldMine);
    }
    if (!affordable(p, *c, *b)) {
        return false;
    }
    if (plan_building(p, kGoldMine, *b, kSlotGoldMine, false, true)) {
        reserve(p, *b);
    }
    return true;
}

bool Engine::mineable(const AiPlayer& p, const assets::IslandHeader::Deposit& d, std::uint8_t w) const {
    return d.ware == w && d.amount > 0 &&
           (w != ware::kOre || d.kind == 1 || d.amount >= 120 * kTon || player(p).unlocked(infra::kLevel3F));
}

bool Engine::claim_land(AiPlayer& p, std::uint8_t slot, std::int32_t x, std::int32_t y) {
    // Open1602: a market that brings the free slope (x, y) into the city's land, or comes nearer
    // to it (task kClaimLand). A failed search counts against the mine's slot, so a deposit that
    // cannot be reached is given up like a mine without a site.
    City* c = current_city(p);
    const assets::BuildingType* b = by_id(id::kMarket);
    if (c == nullptr || b == nullptr || !affordable(p, *c, *b)) {
        return false;
    }
    if (!push(p, kClaimLand, false)) {
        return false;
    }
    start_search(p, *b, slot, true);
    p.search.target_x = x;
    p.search.target_y = y;
    p.search.extra = market_distance(p, x, y);
    reserve(p, *b);
    log(p, "claim land towards %d,%d for slot %u (nearest market %d)", x, y, slot, p.search.extra);
    return true;
}

bool Engine::claim_fields(AiPlayer& p, std::uint8_t slot, std::uint8_t field) {
    // Open1602: open land of the island for a farm whose slot found no site in the city's land:
    // the place with the most unclaimed land fields can take about it, nearest to the city's
    // markets, which a market then brings in (claim_land). Islands with a thousand free tiles and
    // more were left to the forest while the city starved.
    std::int32_t x = -1;
    std::int32_t y = -1;
    // The farm searches its sites anew in the land a market brought in.
    const auto search_anew = [&] {
        if (CityPlan* r = current_plan(p)) {
            r->slots[slot].attempts = 0;
            r->slots[slot].fail_level = 0;
        }
        return true;
    };
    if (!field_land(p, field, x, y)) {
        // None on this side of the mountains.
        return cross_range(p, field) && search_anew();
    }
    log(p, "fields: open land at %d,%d for slot %u", x, y, unsigned{slot});
    const TilePos target{x, y};
    const FootMap foot = foot_map(p, {&target, 1});
    City* c = current_city(p);
    const assets::BuildingType* market = by_id(id::kMarket);
    if (c != nullptr && market != nullptr && affordable(p, *c, *market) && claim_by_path(p, x, y, &foot)) {
        return search_anew();
    }
    // claim_land() steps along the straight line. Where the way round is over twice that, it would
    // end at the foot of the mountains.
    std::int32_t way = FootMap::no_way();
    for (const TilePos& m : market_middles(p)) {
        way = std::min(way, foot.at(m.x, m.y));
    }
    if (way / 2 > market_distance(p, x, y)) {
        return cross_range(p, field) && search_anew();
    }
    return claim_land(p, slot, x, y);
}

bool Engine::another_woodcutter(AiPlayer& p, const CityPlan& r, const char* who) {
    const std::uint32_t woodcutters = r.slots[kSlotWoodcutter].count;
    const std::size_t before = p.stack.size();
    if (woodcutters < std::min<std::uint32_t>(1 + r.slots[kSlotHouses].count / 4, kMostWoodcutters)) {
        (void)need(p, kSlotWoodcutter, woodcutters + 1);
    }
    if (p.stack.size() == before) {
        return false;
    }
    log(p, "city %u/%u: %s for wood, woodcutter %u", r.island, r.city, who, woodcutters + 1);
    return true;
}

bool Engine::need_houses(AiPlayer& p, std::uint32_t n) {
    // Houses while affordable, with half a ton of food and more than 1000 gold.
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr) {
        return false;
    }
    SlotState& s = r->slots[kSlotHouses];
    if (s.count >= n || s.attempts >= 2) {
        return false;
    }
    const assets::BuildingType* b = by_id(id::kHouse);
    if (b == nullptr || !unlocked(p, *b)) {
        return false;
    }
    if (settling_district(p, *r) && (!keeps_upgrades(*c, b->build_cost) || saving_for_smith(p, *c, *r))) {
        return false;
    }
    if (!affordable(p, *c, *b)) {
        // Open1602: a city whose houses wait for wood gets another woodcutter, one for every four
        // houses (a town's first roads and markets take the wood its one woodcutter makes).
        const auto& m = m_buildings.materials();
        if (!classic() && c->stock(m.wood) < b->build_cost.wood &&
            std::int64_t{player(p).money} >= b->build_cost.money && c->stock(m.tools) >= b->build_cost.tools) {
            return another_woodcutter(p, *r, "houses wait");
        }
        return false;
    }
    // Open1602: an improved computer builds houses with a quarter of the original's 1000 gold in
    // hand (stage_gold), as it lives from its taxes.
    if (c->stock(m_buildings.food_ware()) <= kTon / 2 || std::int64_t{player(p).money} <= stage_gold(1000)) {
        return false;
    }
    // Open1602: an improved computer that wants its first yard keeps the gold for it; its houses took
    // every coin above 250, and some never had a yard after hours.
    if (const std::int64_t yard = yard_savings(p);
        yard != 0 && std::int64_t{player(p).money} < yard + stage_gold(1000)) {
        return false;
    }
    // Open1602: so too for a colony whose crop its home island does not grow (colony_savings).
    if (const std::int64_t colony = colony_savings(p);
        colony != 0 && std::int64_t{player(p).money} < colony + stage_gold(1000)) {
        return false;
    }
    // Open1602: no new inhabitants a city cannot feed; its food producers come first (more_food).
    // A city that has no way to more food (no site for a fisher, its farms not yet open to it, as
    // in a town just founded) builds its houses all the same while its stock lasts, instead of
    // standing still until the computer gives it up.
    if (!classic() && food_short(*c)) {
        if (more_food(p, *c, *r)) {
            return true;
        }
        // Counted with every house full, the new one too: houses fill up after they are built.
        const auto room = [&](std::uint8_t k) -> std::uint64_t { return m_sheet.max_per_house(k); };
        std::uint64_t full = room(0);
        for (const House& h : m_world.houses()) {
            if (h.island == c->island && h.city == c->index) {
                full += room(h.resident_class);
            }
        }
        const std::uint64_t people = std::max<std::uint64_t>(population(*c), full);
        const auto eat = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(Sheet::per_minute(people * m_sheet.food_need()), 0xFFFFFFFFU));
        if (!food_lasts(c->stock(m_buildings.food_ware()), eat)) {
            return false;
        }
    }
    if (plan_building(p, kHouses, *b, kSlotHouses, false)) {
        reserve(p, *b);
    }
    return true;
}

bool Engine::need_market(AiPlayer& p, std::uint32_t n) {
    // A market while fewer than n stand or the market flag is clear; no unlock test,
    // pushed even without budget.
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr) {
        return false;
    }
    SlotState& s = r->slots[kSlotMarket];
    if (!(s.count < n || (r->flags & city_flag::kMarket) == 0) || s.attempts >= 2) {
        return false;
    }
    const assets::BuildingType* b = by_id(id::kMarket);
    if (b == nullptr) {
        return false;
    }
    if (!affordable(p, *c, *b)) {
        // The original waits for the market, even in a city without a woodcutter that lacks the wood
        // for it: the woodcutter comes later in the order, so the city waits for good. Open1602 goes
        // on with the order then.
        return classic() || r->slots[kSlotWoodcutter].count != 0;
    }
    if (plan_building(p, kMarket, *b, kSlotMarket, true)) {
        reserve(p, *b);
    }
    return true;
}

bool Engine::need_kontor(AiPlayer& p, std::uint32_t level) {
    // The next Kontor up to `level`.
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr || level > 4) {
        return false;
    }
    const std::uint32_t have = kontor_level(*c);
    if (have == 0 || have >= level || r->slots[kSlotKontor].attempts >= 2) {
        return false;
    }
    const assets::BuildingType* b = by_id(id::kontor(have + 1));
    if (b == nullptr || !unlocked(p, *b)) {
        return false;
    }
    if (!affordable(p, *c, *b)) {
        return true;
    }
    if (push(p, kKontorUpgrade, false)) {
        start_search(p, *b, kSlotKontor, false);
        reserve(p, *b);
    }
    return true;
}

bool Engine::need_storehouse(AiPlayer& p, std::uint32_t n) {
    // Open1602: room for a city whose stock of a good nears it: the next step of a storehouse that
    // stands, else a new one while fewer than n stand. As for a colony's Kontor (colony_kontor), it
    // keeps kColonyKontorReserve gold: room paid with a town's last gold held its houses back.
    const City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr || r->slots[kSlotStorehouse].attempts >= 2 ||
        std::ranges::none_of(c->goods, [&](std::uint32_t stock) { return full_stock(stock, c->capacity); })) {
        return false;
    }
    const std::vector<Tile> standing = storehouses(*c);
    const assets::BuildingType* step = nullptr;
    const assets::BuildingType* first = nullptr;
    for (const assets::BuildingType& b : m_buildings.types()) {
        if (b.prod_kind != prod::kHaupt || !unlocked(p, b) || !affordable(p, *c, b) ||
            std::int64_t{player(p).money} < std::int64_t{b.build_cost.money} + kColonyKontorReserve) {
            continue;
        }
        if (b.upgrade_from == assets::BuildingType::kNoRecord) {
            first = first == nullptr ? &b : first;
        } else if (step == nullptr &&
                   std::ranges::any_of(standing, [&](const Tile& t) { return b.upgrades(*t.type); })) {
            step = &b;
        }
    }
    const assets::BuildingType* next = step != nullptr ? step : standing.size() < n ? first : nullptr;
    if (next == nullptr) {
        return false;  // no waiting for it: the city goes on with its order
    }
    if (plan_building(p, kStorehouse, *next, kSlotStorehouse, false)) {
        reserve(p, *next);
    }
    return true;
}

bool Engine::need_further_kontor(AiPlayer& p) {
    // Open1602 (Rules::more_kontors): the original's computers know one Kontor a city. An improved
    // city with its first market builds a further one, one for each Kontor level past the first,
    // where its ships sail far to the others (further_kontor_site).
    if (classic() || p.pirates || !m_world.more_kontors()) {
        return false;
    }
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr || (r->flags & city_flag::kNoKontorSite) != 0 ||
        r->slots[kSlotMarket].count == 0) {
        return false;
    }
    const std::uint32_t level = kontor_level(*c);
    const std::size_t further = city_kontors(m_world, m_buildings, *c).size() - 1;
    if (level < 2 || further >= std::min<std::size_t>(kMaxFurtherKontors, level - 1)) {
        return false;
    }
    const assets::BuildingType* b = by_id(id::kKontor1);
    if (b == nullptr || !affordable(p, *c, *b)) {
        return false;  // no waiting for it: the city goes on with its order
    }
    return push(p, kKontorMore, false);
}

bool Engine::colony_kontor(AiPlayer& p, const City& c) {
    // The level of the computer's best Kontor in another city: its main city's, as a rule.
    std::uint32_t best = 0;
    for (const City& o : m_world.cities()) {
        if (o.owner == p.player && &o != &c) {
            best = std::max(best, kontor_level(o));
        }
    }
    const std::uint32_t have = kontor_level(c);
    if (have == 0 || have >= best) {
        return false;
    }
    const assets::BuildingType* b = by_id(id::kontor(have + 1));
    if (b == nullptr || !unlocked(p, *b) || !affordable(p, c, *b)) {
        return false;  // no waiting for it: the colony goes on with its order
    }
    const std::int64_t money = player(p).money;
    if (money < std::int64_t{b->build_cost.money} + kColonyKontorReserve) {
        return false;
    }
    // Of use when a good fills the warehouse (more room) or when the computer can well afford it
    // (more room and more goods on the Kontor's trade list).
    bool full = false;
    for (const std::uint32_t stock : c.goods) {
        full = full || std::uint64_t{stock} * 16 >= std::uint64_t{c.capacity} * kFullStock;
    }
    if (c.capacity == 0 || (!full && money < kColonyKontorMoney)) {
        return false;
    }
    return need_kontor(p, have + 1);
}

bool Engine::need_stone_roads(AiPlayer& p) {
    // Paving with three quarters of the warehouse in bricks and money to spare.
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    const assets::BuildingType* road = by_id(id::kRoadStone);
    if (c == nullptr || r == nullptr || road == nullptr || r->slots[kSlotStoneRoads].attempts >= 2) {
        return false;
    }
    const auto& m = m_buildings.materials();
    const std::int32_t money = player(p).money;
    if (c->stock(m.bricks) < c->capacity * 3 / 4 || money <= 2000 || money <= 7 * road->build_cost.money ||
        c->stock(m.bricks) <= 7 * road->build_cost.bricks || !unlocked(p, *road)) {
        return false;
    }
    return push(p, kPaving, false);
}

bool Engine::roads_if_mason(AiPlayer& p) {
    const CityPlan* r = current_plan(p);
    return r != nullptr && r->slots[kSlotStonemason].count != 0 && need_stone_roads(p);
}

std::int64_t Engine::colony_savings(AiPlayer& p) {
    // The gold of a colony while an improved computer wants one for a crop none of its islands
    // grows (colony_crop_missing), else 0. Without it, the houses took every coin and the colony
    // came hours late.
    if (!rivals() || p.pirates || p.settle.failed || player(p).scenario.has(scenario_flag::kNoColonies)) {
        return 0;
    }
    // A settlement under way keeps the gold until the Kontor stands: spent meanwhile, the ship
    // arrived to find too little to found the city.
    // The timber outpost's own costs: its materials are aboard.
    if (timber_trip(p)) {
        return timber_commitment().cost;
    }
    // So too while its ship goes home to load: the gold fell from 3600 to 130 in those minutes.
    if (p.settle.active || p.settle.ship != 0) {
        return planned_money(p);
    }
    // G4b: an improved rival from when the colony is planned (colony_plan); its ship is kept. The
    // aggressor too while it saves for a room colony (room_saving).
    if (rivals() && !p.pirates) {
        return p.settle.plan_crop != 0 || room_saving(p) || crop_saving(p) ? planned_money(p) : 0;
    }
    // Only with a ship to sail: without one the gold lay idle (update_fleet_target orders one).
    return colony_crop_missing(p) && colony_ship_candidate(p) != 0 ? colony_money(p) : 0;
}

std::uint32_t Engine::home_shortfall(AiPlayer& p, std::uint8_t w) {
    if (!rivals() || p.pirates || p.cities < 1) {
        return 0;
    }
    const City* home = home_city(p);
    if (home == nullptr || population(*home) == 0) {
        return 0;
    }
    const CityPlan& r = plan_of(p, home->island, home->index);
    const auto blocked = [&](std::uint8_t slot) { return r.slots[slot].fail_level >= 2; };
    std::uint64_t wanted = 0;
    if (w == m_buildings.food_ware()) {
        // The fishers alone feed no large city: the pastures or the fields have no site left. Once
        // one of them has none, not only both: waited for both, the colonies grew the home city's
        // food three hours after its first pasture found no site, and its merchants starved.
        if (!blocked(kSlotCattle) && !blocked(kSlotGrain)) {
            return 0;
        }
        wanted = std::uint64_t{demand(*home, w)} * 5 / 4;
    } else if (w == ware::kCloth) {
        if (!blocked(kSlotSheep) && !blocked(kSlotCotton)) {
            return 0;
        }
        wanted = demand(*home, w);
    } else {
        return 0;
    }
    const std::uint64_t made = supply(*home, w);
    if (made >= wanted) {
        return 0;
    }
    std::uint64_t missing = wanted - made;
    // What the other cities make beyond their own use comes by ship (home_supply_route).
    for (const City* own_o : view(p).own_cities()) {
        const City& o = *own_o;
        if (&o == home) {
            continue;
        }
        const std::uint32_t own = supply(o, w);
        const std::uint32_t used = demand(o, w);
        if (own > used) {
            missing -= std::min<std::uint64_t>(missing, own - used);
        }
    }
    return static_cast<std::uint32_t>(missing);
}

bool Engine::grow_for_home(AiPlayer& p, const City& c, const CityPlan& r) {
    if (!rivals() || population(c) == 0) {
        return false;
    }
    if (home_shortfall(p, m_buildings.food_ware()) != 0 && more_food(p, c, r, true)) {
        log(p, "city %u/%u: food for the home city", r.island, r.city);
        return true;
    }
    if (home_shortfall(p, ware::kCloth) != 0) {
        // Farms only as far as the weaving keeps up (supply_ahead); processing() adds the weaving.
        const std::uint32_t farms = std::uint32_t{r.slots[kSlotSheep].count} + r.slots[kSlotCotton].count;
        const std::uint32_t weaving = std::uint32_t{r.slots[kSlotWebstube].count} + r.slots[kSlotWeberei].count;
        if (farms < 2 * weaving + 2) {
            const std::size_t before = p.stack.size();
            (void)need(p, kSlotSheep, std::uint32_t{r.slots[kSlotSheep].count} + 1);
            if (p.stack.size() > before) {
                log(p, "city %u/%u: cloth for the home city", r.island, r.city);
                return true;
            }
        }
    }
    return false;
}

bool Engine::colony_crop_missing(AiPlayer& p) {
    if (!rivals() || p.pirates || p.settle.active || p.settle.failed || p.cities >= city_room(p) ||
        player(p).scenario.has(scenario_flag::kNoColonies)) {
        return false;
    }
    const City* home = home_city(p);
    // Only once settlers live there and the city has grown to kColonySaveFrom: saving from the
    // first settler held the houses that bring the gold, and the town stood still for two hours.
    if (home == nullptr || population(*home, 1) == 0 || population(*home) < kColonySaveFrom) {
        return false;
    }
    return std::ranges::any_of(m_crop_goods, [&](const CropGood& n) {
        return demand_ahead(*home, n.good) != 0 &&
               std::ranges::none_of(n.fields, [&](std::uint8_t crop) { return crop_available(p, crop); });
    });
}

std::int64_t Engine::yard_savings(AiPlayer& p) {
    // The gold of the small yard while an improved computer wants another ship, has no yard and its
    // home city could build one (a weaving mill, as need_shipyard asks), else 0.
    if (classic() || p.yard_valid || !p.home_valid ||
        static_cast<std::int32_t>(own_ships(p).size()) >= p.fleet_target) {
        return 0;  // only while it wants another ship
    }
    const CityPlan& r = plan_of(p, p.home_island, p.home_city);
    if (r.slots[kSlotShipyard].count != 0 || r.slots[kSlotShipyard].attempts > 3 ||
        (r.slots[kSlotWebstube].count == 0 && r.slots[kSlotWeberei].count == 0)) {
        return 0;
    }
    const assets::BuildingType* small = by_id(id::kShipyardSmall);
    return small != nullptr && unlocked(p, *small) ? small->build_cost.money : 0;
}

void Engine::log_yard(const AiPlayer& p, YardWait why) const {
    // Which of need_shipyard's conditions keeps an improved rival without its first yard, each time
    // the condition changes (only the log).
    if (!logging() || !rivals() || p.pirates) {
        return;
    }
    if (m_yard_logged.size() <= p.player) {
        m_yard_logged.resize(std::size_t{p.player} + 1, YardWait::Unlogged);
    }
    if (m_yard_logged[p.player] == why || (why == YardWait::Away && m_yard_logged[p.player] != YardWait::Unlogged)) {
        return;  // away from the home city only until a reason there is known: it changes with every turn
    }
    m_yard_logged[p.player] = why;
    const char* text = "builds one";
    switch (why) {
        case YardWait::Unlogged:
        case YardWait::None:
            break;
        case YardWait::NoHome:
            text = "no home city";
            break;
        case YardWait::Enough:
            text = "ships enough";
            break;
        case YardWait::Idle:
            text = "a ship lies idle";
            break;
        case YardWait::Bought:
            text = "bought a ship instead";
            break;
        case YardWait::Missing:
            text = "its yard is not found";
            break;
        case YardWait::Money:
            text = "money short for a ship";
            break;
        case YardWait::Pending:
            text = "an order is pending at its yard";
            break;
        case YardWait::Waiting:
            text = "a ship waits at its yard";
            break;
        case YardWait::Survey:
            text = "survey on top, no yard wanted";
            break;
        case YardWait::Away:
            text = "not in the home city";
            break;
        case YardWait::Elsewhere:
            text = "a yard in another city";
            break;
        case YardWait::Unsurveyed:
            text = "cities not all surveyed";
            break;
        case YardWait::Weaving:
            text = "no weaving mill or hut in the home city";
            break;
        case YardWait::Attempts:
            text = "attempts used up";
            break;
        case YardWait::Locked:
            text = "not unlocked";
            break;
        case YardWait::Afford:
            text = "not affordable";
            break;
    }
    log(p, "yard: %s (fleet target %d, surveyed %u of %u)", text, p.fleet_target, p.surveyed, p.cities);
}

bool Engine::need_shipyard(AiPlayer& p) {
    // The first yard belongs in the home city; improved computers upgrade where their yard stands.
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr) {
        return false;
    }
    SlotState& s = r->slots[kSlotShipyard];
    if ((classic() || s.count != 1) && !own_ships(p).empty() &&
        !(p.home_valid && p.home_island == p.island && p.home_city == p.city)) {
        log_yard(p, YardWait::Away);
        return false;  // asked again in the home city
    }
    if (r->slots[kSlotWebstube].count == 0 && r->slots[kSlotWeberei].count == 0) {
        log_yard(p, YardWait::Weaving);
        return false;
    }
    if (s.attempts > 3) {
        log_yard(p, YardWait::Attempts);
        return false;
    }
    const assets::BuildingType* big = by_id(id::kShipyardBig);
    const assets::BuildingType* small = by_id(id::kShipyardSmall);
    if (s.count == 0) {
        if (const std::int32_t present = slot_present(p, kSlotShipyard); present != 0) {
            log_yard(p, present < 0 ? YardWait::Unsurveyed : YardWait::Elsewhere);
            return false;  // a yard elsewhere (or not every city surveyed yet)
        }
        if (small == nullptr || !unlocked(p, *small)) {
            log_yard(p, YardWait::Locked);
            return false;
        }
        const assets::BuildingType* b = small;
        if (big != nullptr && unlocked(p, *big) && s.attempts <= 1 && affordable(p, *c, *big)) {
            b = big;
        }
        if (!affordable(p, *c, *b)) {
            log_yard(p, YardWait::Afford);
            return false;
        }
        log_yard(p, YardWait::None);
        if (plan_building(p, kShipyard, *b, kSlotShipyard, false)) {
            reserve(p, *b);
        }
        return true;
    }
    // Open1602: an improved computer builds the big yard on a site of its own and counts what
    // demolishing the small one gives back (Rules::demolish_refund); the original's upgrade tore the
    // small one down first, and where the big one then did not fit or the gold fell short, the
    // computer was left without a yard.
    const auto affordable_big = [&] {
        if (affordable(p, *c, *big)) {
            return true;
        }
        const std::uint32_t share = m_sim.rules().refund_share();
        if (classic() || share == 0 || small == nullptr) {
            return false;
        }
        const auto& m = m_buildings.materials();
        const auto& want = big->build_cost;
        const auto& back = small->build_cost;
        const auto has = [&](std::int64_t have, std::int64_t returned, std::int64_t cost) {
            return have + returned * share / 100 >= cost;
        };
        return has(player(p).money, back.money, want.money) && has(c->stock(m.wood), back.wood, want.wood) &&
               has(c->stock(m.bricks), back.bricks, want.bricks) && has(c->stock(m.tools), back.tools, want.tools) &&
               has(c->stock(m.cannons), back.cannons, want.cannons);
    };
    if (s.count == 1 && big != nullptr && unlocked(p, *big) && affordable_big()) {
        if (plan_building(p, classic() ? kShipyardUpgrade : kShipyard, *big, kSlotShipyard, false)) {
            reserve(p, *big);
        }
        return true;
    }
    return false;
}

bool Engine::pirates_press(const AiPlayer& p) const {
    for (std::size_t i = 0; i < m_world.players().size(); ++i) {  // ai-view: Regel: public faction
        const auto o = static_cast<PlayerId>(i);
        if (!m_world.acts_as(o, FactionBehaviour::Pirates)) {
            continue;
        }
        const Relation& r = m_world.diplomacy().relation(p.player, o);  // ai-view: eigen: its own treaty and harm
        if (r.peace == Treaty::None && r.damage != 0) {
            return true;
        }
    }
    return std::ranges::any_of(view(p).own_cities(), [&](const City* c) {
        return hostile_fleet(p, c->island, kNearIsland, true).second != nullptr;
    });
}

bool Engine::yard_against_pirates(AiPlayer& p, const City& c, const CityPlan& r) {
    // docs/industrialist.md: "The big shipyard becomes urgent when pirates do." The stage
    // lists ask for it only after their houses, and a growing capital's districts come before the
    // lists. Food, and the materials kept for the ore mine or another toolsmith, still go first.
    const assets::BuildingType* big = by_id(id::kShipyardBig);
    if (!industrialist(p) || r.slots[kSlotShipyard].count != 1 || big == nullptr || !unlocked(p, *big) ||
        food_short(c) || !pirates_press(p) || saving_for_mine(p, c, r) || saving_for_smith(p, c, r)) {
        return false;
    }
    // Only a search that started takes the visit.
    const std::size_t before = p.stack.size();
    (void)need_shipyard(p);
    if (p.stack.size() == before) {
        return false;
    }
    log(p, "city %u/%u: the big yard first, pirates press", c.island, c.index);
    return true;
}

bool Engine::need_tower(AiPlayer& p, std::uint8_t type, std::uint32_t n) {
    // 0 wooden, 1 stone, 2 pirate tower.
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr) {
        return false;
    }
    const std::uint8_t slot = type == 0 ? kSlotWoodTower : type == 1 ? kSlotStoneTower : kSlotPirateTower;
    const std::uint32_t building = type == 0 ? id::kWoodTower : type == 1 ? id::kStoneTower : id::kPirateTower;
    SlotState& s = r->slots[slot];
    if (s.count >= n || s.attempts >= 2) {
        return false;
    }
    const assets::BuildingType* b = by_id(building);
    if (b == nullptr || !unlocked(p, *b) || (!p.pirates && !affordable(p, *c, *b))) {
        return false;
    }
    // Open1602: a cannon tower costs upkeep like a soldier; only within the army's budget.
    if (!p.pirates && rivals() && pays_upkeep(m_world, player(p)) && m_sim.figures() != nullptr &&
        military_cost(p) + static_cast<std::int32_t>(m_sim.figures()->tower_upkeep()) > army_budget(p)) {
        return false;
    }
    if (!push(p, kTowers, false)) {
        return false;
    }
    start_search(p, *b, slot, false);
    if (!p.pirates) {
        reserve(p, *b);
    }
    return true;
}

bool Engine::need_denkmal(AiPlayer& p) {
    // While the player has monuments allowed.
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    const Player& pl = player(p);
    if (c == nullptr || r == nullptr || pl.monuments_built >= pl.monuments_allowed ||
        r->slots[kSlotDenkmal].attempts >= 2) {
        return false;
    }
    const assets::BuildingType* b = by_id(id::kDenkmal);
    if (b == nullptr || !unlocked(p, *b) || !affordable(p, *c, *b)) {
        return false;
    }
    if (plan_building(p, kDenkmal, *b, kSlotDenkmal, false)) {
        reserve(p, *b);
    }
    return true;
}

bool Engine::gold_exit(bool improved, bool rich, bool risen) noexcept {
    // Open1602 (p52 and p59, x3 g4-404-p1/p3 P1): an improved computer's city leaves the citizens'
    // stages on gold alone only once its citizens have begun to come (risen, as Main2's own exit
    // counts them). Its rich thresholds are a quarter of the original's: with 5,700 to 7,000 gold a
    // city went from citizens to merchants within seconds with no citizen, and its houses stood at
    // settlers for 300 minutes. Holding the exit behind the stage's list instead (p59) delayed the
    // early stages and lost more than it gained.
    return rich && (!improved || risen);
}

bool Engine::citizens_rise(bool citizens, bool gold, bool earning) noexcept {
    return citizens && (gold || earning);
}

bool Engine::need_castle(AiPlayer& p, bool priority) {
    // A castle in the home city while the computer trails the leading human. Open1602 (rivals): also
    // as the home city grows, a castle for every so many inhabitants while the army is short of its
    // target (Balance's [computer_military]).
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr || (m_world.game_settings().flags & World::GameSettings::kNoMilitary) != 0) {
        return false;
    }
    if (!(p.home_valid && p.home_island == p.island && p.home_city == p.city)) {
        return false;
    }
    const auto& slot = r->slots[kSlotCastle];
    // Leave further site searches to the normal orders after a failed early attempt.
    if (p.castles.size() >= 3 || slot.attempts >= 2 || (priority && (slot.attempts != 0 || slot.fail_level != 0))) {
        return false;
    }
    const Balance& bal = m_world.balance();
    const auto castles = static_cast<std::uint32_t>(p.castles.size());
    // Rivals: grown enough for one more castle, and the army short of its target (the first castle
    // in any case, so that the computer can recruit at all).
    const bool grown = rivals() && bal.ai_castle_inhabitants != 0 &&
                       population(*c) >= std::uint64_t{bal.ai_castle_inhabitants} * (castles + 1U) &&
                       (castles == 0 || weighted_army(p.player) < army_target(p));
    if (!p.castles.empty() && !grown) {
        bool war = false;
        for (std::size_t h = 0; h < m_world.players().size(); ++h) {
            if (m_world.players()[h].role == PlayerRole::Human &&
                m_world.diplomacy().relation(p.player, static_cast<PlayerId>(h)).peace != Treaty::Signed) {
                war = true;
            }
        }
        if (p.castles.size() > 1 || !war) {
            return false;
        }
    }
    const auto* square = by_id(id::kSquare);
    const auto& m = m_buildings.materials();
    const assets::BuildingType* b = nullptr;
    std::uint32_t ring = 0;
    for (const std::uint32_t id : {id::kCastle3, id::kCastle2, id::kCastle1}) {
        const auto* t = by_id(id);
        if (t == nullptr || !unlocked(p, *t)) {
            continue;
        }
        ring = square != nullptr ? (t->size_x + t->size_y + 2) * 2 * square->build_cost.bricks : 0;
        if (priority && (army_cash(p) < std::int64_t{t->build_cost.money} + bal.ai_castle_reserve ||
                         std::min<std::int64_t>(net_income(p), gold_budget(p).net) < t->running_cost)) {
            continue;
        }
        if (affordable(p, *c, *t) && c->stock(m.bricks) >= t->build_cost.bricks + ring) {
            b = t;
            break;
        }
        if (!priority) {
            return false;
        }
    }
    if (b == nullptr) {
        return false;
    }
    // Preserve the usual defensive exception at the castle's normal place in the orders.
    const bool first_castle = !priority && rivals() && !p.pirates && castles == 0 && outmatched(p);
    if (!priority && !first_castle) {
        if (grown) {
            if (player(p).money < std::int64_t{b->build_cost.money} + bal.ai_castle_reserve) {
                return false;
            }
        } else if (!behind(p)) {
            return false;
        }
    }
    if (plan_building(p, kCastle, *b, kSlotCastle, false)) {
        if (first_castle) {
            log(p, "plans its first castle: a near rival shows the stronger army (gold %d)", player(p).money);
        }
        reserve(p, *b);
        p.reserved.bricks += reserve_goods(p, *c, m.bricks, ring);
    }
    return true;
}

bool Engine::checks_coverage(bool improved, std::uint8_t which, bool cov) noexcept {
    return cov || which == kSlotKapelle || which == kSlotGalgen || which == kSlotBrunnen ||
           (improved && which == kSlotKlinik);
}

bool Engine::doctor_gap(std::int32_t lacking, std::int32_t min_houses) noexcept {
    return lacking > 0 && lacking >= min_houses;
}

bool Engine::lacks_doctor(const House& h, const City& c) noexcept {
    return h.island == c.island && h.city == c.index && plague_prone(h) && (h.services & house_service::kKlinik) == 0;
}

void Engine::doctor_gaps(AiPlayer& p, const City& c, CityPlan& r) {
    // Open1602 (p48): the original opens the doctor again only for a new house built without one;
    // houses that never had one, or lost it, kept the city "covered" for good, and 92 % of the
    // plague losses fell in cities with one doctor that never got the next. An improved computer
    // looks at its houses the plague can break out in, as a player sees the gap on the map.
    if (!rivals() || (r.flags & city_flag::kKlinik) == 0) {
        return;
    }
    // Only once as many houses lack one as a doctor's site must newly cover (min_houses, p49): a
    // gap of a few houses had the search fail again and again.
    const ComputerSlot* def = computer_slot(slots(), kSlotKlinik);
    if (def == nullptr) {
        return;
    }
    // One no doctor gets to lacks one too (Industrialist).
    const std::vector<TilePos>& cut_off = responses(p, def->service).cut_off;
    const auto lacking = static_cast<std::int32_t>(std::ranges::count_if(m_world.houses(), [&](const House& h) {
        return lacks_doctor(h, c) || (h.island == c.island && h.city == c.index && plague_prone(h) &&
                                      std::ranges::find(cut_off, TilePos{h.x, h.y}) != cut_off.end());
    }));
    if (doctor_gap(lacking, def->min_houses)) {
        r.flags &= ~city_flag::kKlinik;
        log(p, "city %u/%u: %d houses have no doctor", c.island, c.index, lacking);
    }
}

void Engine::fire_gaps(AiPlayer& p, const City& c, CityPlan& r) {
    // No class needs a fire station, so service_gap() never counts it, and district_services() sees
    // to it only on large land: elsewhere the town waited for the hourly new start for each more.
    const ComputerSlot* def = computer_slot(slots(), kSlotBrunnen);
    if (!industrialist(p) || def == nullptr || (r.flags & def->flag) == 0 || m_sim.rules().fires == Outbreaks::Off) {
        return;
    }
    const auto lacking = static_cast<std::int32_t>(
        responses(p, def->service).cut_off.size() +
        static_cast<std::size_t>(
            std::ranges::count_if(m_world.houses(), [&](const House& h) {  // ai-view: eigen: its own city's houses
                return h.island == c.island && h.city == c.index && (h.services & def->service) == 0;
            })));
    if (gap_reopens(doctor_gap(lacking, def->min_houses), r.slots[kSlotBrunnen].fail_level)) {
        r.flags &= ~def->flag;
        log(p, "city %u/%u: %d houses have no fire station", c.island, c.index, lacking);
    }
}

bool Engine::gap_reopens(bool gap, std::uint16_t fail_level) noexcept {
    return gap && fail_level < kNoSiteLevel;
}

bool Engine::service_gap(const City& c, const ComputerSlot& def) const {
    const assets::BuildingType* b = by_id(def.building);
    const assets::ServiceBits bit = b != nullptr ? service_of(*b) : 0;
    if (bit == 0) {
        return false;
    }
    const std::size_t classes = m_buildings.resident_classes().size();
    const auto needs = [&](std::size_t k) {
        return k < classes && std::ranges::any_of(class_needs(m_buildings, static_cast<std::uint8_t>(k)),
                                                  [&](const assets::ServiceBits n) { return (n & bit) != 0; });
    };
    const auto lacking = static_cast<std::int32_t>(
        std::ranges::count_if(m_world.houses(), [&](const House& h) {  // ai-view: eigen: its own city's houses
            return h.island == c.island && h.city == c.index && (h.services & bit) == 0 &&
                   (needs(h.resident_class) || needs(std::size_t{h.resident_class} + 1));
        }));
    return doctor_gap(lacking, def.min_houses);
}

bool Engine::settling_district(const AiPlayer& p, const CityPlan& r) const {
    return rivals() && !p.pirates && r.stage >= stage::kCitizens && r.slots[kSlotHouses].count >= kDistrictHouses;
}

bool Engine::need_public(AiPlayer& p, std::uint8_t which, std::uint32_t n, bool cov) {
    // A public building while fewer than n stand or houses lack it.
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr) {
        return false;
    }
    // The public building of the slot (computer_slots.hpp); none for a removed one.
    const ComputerSlot* def = computer_slot(slots(), which);
    if (def == nullptr || def->kind != ComputerSlot::Kind::Public) {
        return false;
    }
    // Open1602 (issue 1045): no gallows where nobody uses them; shed_public would tear them down again.
    if (rivals() && def->service == house_service::kGalgen && !lives_from(*c, user_class(*def))) {
        return false;
    }
    // Nor one the Industrialist's houses no longer need (drop_replaced_service).
    if (const assets::BuildingType* own = by_id(def->building);
        own != nullptr && service_replaced(p, *c, service_of(*own))) {
        return false;
    }
    // The Kapelle always checks its flag; gallows and fountains ignore `cov`. Open1602 (p48): an
    // improved computer builds its doctors where houses lack one too, as it does chapels, whatever
    // its gold: affordable() weighs the cost and the running cost against its budget.
    cov = checks_coverage(rivals(), which, cov);
    // Open1602 (PB.7c): an improved computer builds another of a service while as many of its
    // houses lack it as a site must newly reach (min_houses), counting only houses whose class or
    // next class needs it: the count follows the coverage, not the list's number.
    if (rivals() && gap_reopens(service_gap(*c, *def), r->slots[which].fail_level)) {
        cov = true;
        r->flags &= ~def->flag;
    }
    if (!cov) {
        r->flags |= def->flag;  // count only
    }
    SlotState& s = r->slots[which];
    // A chapel in a new neighbourhood first serves settlers. Waiting for the
    // citizens' goods here strands the entire pioneer batch without a chapel.
    const bool settling =
        which == kSlotKapelle && settling_district(p, *r) && !c->inhabitants.empty() && c->inhabitants[0] != 0;
    // Nor does the Industrialist's chapel for pioneers without one wait for them in any stage: eight
    // houses stayed pioneers for 70 minutes for want of alcohol, and the ore mine locked with them.
    const bool rising = which == kSlotKapelle && industrialist(p) && !food_short(*c) &&
                        std::ranges::any_of(m_world.houses(), [&](const House& h) {  // ai-view: eigen: own pioneers
                            return h.island == c->island && h.city == c->index && h.resident_class == 0 &&
                                   (h.services & def->service) == 0;
                        });
    const std::size_t gate = settling || rising ? 1 : (rivals() || logging() ? gate_class(*def) : 0);
    const auto key = std::tuple{c->island, c->index, which};
    const auto held = [&](const char* why, unsigned ware) {
        if (!logging() || gate == 0) {
            return false;
        }
        auto [it, fresh] = m_held_logged.try_emplace(key, why, ware);
        if (!fresh && std::string_view(it->second.first) == why && it->second.second == ware) {
            return false;
        }
        it->second = {why, ware};
        log(p, "city %u/%u: public %u for class %zu held %s ware %u", c->island, c->index, unsigned{which}, gate, why,
            ware);
        return true;
    };
    if (!(s.count < n || (r->flags & def->flag) == 0)) {
        return false;
    }
    // Give a previously exhausted road search one chance to reach a pioneer
    // from inside its block. A newly uncovered house reopens the search.
    const bool relief = settling && m_buildings.first_house(1);
    if (s.attempts >= (relief ? 3 : 2)) {
        held("attempts", 0);
        return false;
    }
    const assets::BuildingType* b = by_id(def->building);
    if (b == nullptr) {
        return false;
    }
    if (!unlocked(p, *b)) {
        held("locked", 0);
        return false;
    }
    // Spend the last timber on a chapel only if no pioneer can already use it to rise.
    const auto& homes = m_world.houses();  // ai-view: eigen: pioneers of the current city
    const bool preserve = gate > 1 || (settling && std::ranges::any_of(homes, [&](const House& h) {
                                           return h.island == c->island && h.city == c->index &&
                                                  h.resident_class == 0 && has_services(h, m_buildings, 1);
                                       }));
    if (!affordable(p, *c, *b) || (preserve && settling_district(p, *r) && !keeps_upgrades(*c, b->build_cost))) {
        const auto& m = m_buildings.materials();
        const auto& cost = b->build_cost;
        // The material it is short of, else the gold, else what the rises keep.
        const unsigned lacks = c->stock(m.wood) < cost.wood       ? m.wood
                               : c->stock(m.bricks) < cost.bricks ? m.bricks
                               : c->stock(m.tools) < cost.tools   ? m.tools
                                                                  : 0U;
        if (held(lacks != 0 ? "materials" : !affordable(p, *c, *b) ? "cost" : "kept", lacks)) {
            log_rise_value(p, *c, *b, which, gate);
        }
        return false;
    }
    // Open1602: no costly public building (a church, a bath, a college) while the people already
    // living in the city run out of one of their goods: the gold goes to the goods first, and a
    // building that lifts houses to a class whose goods are missing only makes them fall back.
    if (rivals() && b->build_cost.money >= kCostlyPublic && goods_lacking(*c)) {
        held("lacking", lacking_ware(*c, false));
        return false;
    }
    // Open1602: nor one that lets houses rise into a class (a tavern, a theatre) before that
    // class's goods are made and in store (ascent_ready): until then it would only cost its gold
    // and running costs, and then lift houses whose people leave again.
    // In a mature district the settlers already consume these goods. If
    // they are fully supplied, a local chapel can unblock a pioneer now.
    const bool supplied =
        rising || (relief && c->inhabitants.size() > 1 && c->inhabitants[1] && c->satisfaction.size() > 1 &&
                   ascent_open(c->food_ratio, c->satisfaction[1]) && !food_short(*c));
    if (rivals() && gate != 0 && !supplied && !ascent_ready(p, *c, gate)) {
        // A good of that class that none of its cities makes and no partner sells it gets from
        // a colony: else the city waited at the settlers for the whole game, with the tobacco
        // its citizens would want never made, and fifty thousand gold in hand.
        // A good it can work from what it has in store gets its workshop first (workshop_for).
        const std::uint8_t w = source_missing(p, *c, gate);
        held("ascent", w);
        return w != 0 && (workshop_for(p, *c, w) ||
                          want_colony(p, static_cast<std::uint8_t>(std::min<std::size_t>(gate, 4)), true, false));
    }
    held("free", 0);
    if (plan_building(p, def->task, *b, which, false)) {
        reserve(p, *b);
    }
    return true;
}

bool Engine::processing(AiPlayer& p) {
    // Workshops for the raw materials the city has.
    const CityPlan* r = current_plan(p);
    if (r == nullptr) {
        return false;
    }
    // In the order of their ranks (of equal ranks by number): one for every so many producers of
    // their raw material.
    std::vector<const ComputerSlot*> by_rank;
    for (const ComputerSlot& k : slots()) {
        if (k.process_rank != 0 && k.process_from != kNoProducer && k.process_per != 0) {
            by_rank.push_back(&k);
        }
    }
    std::ranges::stable_sort(by_rank, {}, &ComputerSlot::process_rank);
    for (const ComputerSlot* k : by_rank) {
        const std::uint32_t from = r->slots[k->process_from].count;
        const std::uint32_t want =
            k->process_round_up ? (from + k->process_per - 1) / k->process_per : from / k->process_per;
        if (r->slots[k->number].count < want) {
            // The Industrialist's next workshop for a plantation's good only for what is needed of it.
            if (industrialist(p) && std::ranges::any_of(m_crops, [&](const Crop& crop) {
                    return crop.only_source && crop.good == k->ware && crop.harvest == k->raw &&
                           (r->slots[k->number].count != 0 ? crop_covered(p, crop.good, true)
                                                           : crop_need(p, crop.good) == 0);
                })) {
                continue;
            }
            // Open1602 (feedback 19, K8): an improved computer goes on to the next workshop when this
            // one waits (no site, its tries spent, its store full); the original stops at the first,
            // and a workshop that could not be built kept the tobacco works behind it from ever coming.
            const bool asked = need(p, k->number, want);
            if (asked || classic()) {
                return asked;
            }
        }
    }
    return false;
}

bool Engine::colony_stays_small(const AiPlayer& p, const CityPlan& r) const {
    // Its order went on with markets, a larger Kontor and more fields: 210 gold a minute at minute 244
    // for an alcohol that brought the capital 110, whose houses then waited for the gold.
    if (!rivals() || p.pirates || p.strategy.character != character::kIndustrialist || settled_cities(p) != 2 ||
        player(p).money >= colony_money(p, 0)) {
        return false;
    }
    return std::ranges::any_of(luxury_crops(p), [&](const LuxuryCrop& l) {
        return r.slots[l.slot].count != 0 ||
               (tax_gain(p, l.good) > 0 && view(p).fertility(r.island, l.field).value_or(0) == kFullSupply);
    });
}

bool Engine::alcohol_first(AiPlayer& p) {
    // docs/industrialist.md: alcohol comes before the city's own tools, since the settlers'
    // higher taxes pay for them. The orders asked for the colony only beside a public building, at
    // minute 60 or never, and the ore mine then took the tools.
    if (!early_colony(p) || (!gain_colony(p, ware::kWineField) && !gain_colony(p, ware::kSugarField))) {
        return false;
    }
    if (!p.settle.active && want_colony(p, 1, false, false)) {
        return true;
    }
    // The city keeps its materials for the load, as long as an order waits for tools, and the gold
    // while the ship sails: the ore mine spent it, and the ship landed with too little to found.
    return p.settle.plan_crop != 0 && now_ms() - p.settle.plan_ms < kToolWaitMinutes * 60'000 &&
           (p.settle.active || !colony_load_in_stock(p, false));
}

bool Engine::gain_crop(AiPlayer& p) {
    const City* c = current_city(p);
    const CityPlan* r = current_plan(p);
    if (c == nullptr || r == nullptr) {
        return false;
    }
    const std::vector<LuxuryCrop> crops = luxury_crops(p);
    for (const LuxuryCrop& crop : crops) {
        const std::int64_t gain = crop.eligible ? tax_gain(p, crop.good) : 0;
        if (gain <= 0 || view(p).fertility(c->island, crop.field).value_or(0) != kFullSupply) {
            continue;
        }
        // Not while another city, or another crop here, already grows the good.
        const bool grown = std::ranges::any_of(p.plans, [&](const CityPlan& o) {
            return std::ranges::any_of(crops, [&](const LuxuryCrop& l) {
                return l.good == crop.good && o.slots[l.slot].count != 0 && (&o != r || l.slot != crop.slot);
            });
        });
        const std::uint8_t shop = crop.slot == kSlotSugar     ? std::uint8_t{kSlotRum}
                                  : crop.slot == kSlotTobacco ? std::uint8_t{kSlotTobaccoGoods}
                                                              : std::uint8_t{0};
        const std::uint32_t shops = shop != 0 ? r->slots[shop].count : 0;
        const std::optional<Commitment> rest = first_chain(p, crop.field, r->slots[crop.slot].count, shops);
        if (grown || !rest || rest->cost == 0 || !gain_carries(gain, rest->upkeep, net_income(p))) {
            continue;
        }
        const std::size_t before = p.stack.size();
        if (!need(p, crop.slot, shop != 0 ? 2 : 1) && shop != 0) {
            (void)need(p, shop, 1);
        }
        // It counts only once a task is pushed: one that waits for gold or bricks holds nothing.
        if (p.stack.size() != before) {
            log(p, "city %u/%u: ware %u on its tax gain (%lld a minute, upkeep %lld, net %d, cash %d)", c->island,
                c->index, crop.good, static_cast<long long>(gain), static_cast<long long>(rest->upkeep), net_income(p),
                player(p).money);
            return true;
        }
    }
    return false;
}

bool Engine::tailor_for_cloth(AiPlayer& p, const City& c, const CityPlan& r) {
    // Open1602: the tailor comes with the aristocrats' stage, so a city whose merchants were to
    // rise by clothes bought them while its cloth store ran full (demand_ahead: the next rise's use
    // too). A full store sells no more cloth, so here the tailor costs no sale. Asked before every
    // order's first entry, which would else find other work first; it counts only once a task is
    // pushed, so a tailor waiting for gold holds nothing.
    if (r.slots[kSlotTailor].count != 0 || !stock_full(c, ware::kCloth) || demand_ahead(c, ware::kClothes) == 0) {
        return false;
    }
    const std::size_t before = p.stack.size();
    (void)need(p, kSlotTailor, 1);
    if (p.stack.size() == before) {
        return false;
    }
    log(p, "city %u/%u: a tailor for the full cloth store", c.island, c.index);
    return true;
}

bool Engine::iron_tools(AiPlayer& p) {
    const City* c = current_city(p);
    if (c == nullptr || c->stock(ware::kOre) <= kTon) {
        return false;
    }
    return need(p, kSlotSmelter, 2) || need(p, kSlotToolsmith, 1);
}

bool Engine::weapons(AiPlayer& p) {
    // The weapon workshops in the home city.
    if ((m_world.game_settings().flags & World::GameSettings::kNoMilitary) != 0 ||
        !(p.home_valid && p.home_island == p.island && p.home_city == p.city)) {
        return false;
    }
    // Open1602 (issue 1117): not one that shed_producers would tear down again, once paid for: nobody
    // needs its ware (muskets and cannons in peace) and the gold runs out with its running costs.
    const auto wanted = [&](std::uint8_t which) {
        const auto d = need_def(slots(), which, m_world.balance().computer_producers);
        const assets::BuildingType* b = !d ? nullptr : d->fixed != 0 ? by_id(d->fixed) : producer(d->ware, d->raw);
        const bool shed = b != nullptr && rivals() && !p.pirates &&
                          heading_for_debt(std::int64_t{player(p).money} - b->build_cost.money,
                                           std::int64_t{net_income(p)} - b->running_cost) &&
                          !needed_wares(p, true, true)[b->ware];
        return !shed && need(p, which, 1);
    };
    if (!p.castles.empty() && (wanted(kSlotSwords) || wanted(kSlotMuskets))) {
        return true;
    }
    return wanted(kSlotCannons);
}

std::optional<std::int64_t> Engine::luxury_budget(const AiPlayer& p, std::int64_t net, std::int64_t money) noexcept {
    // What luxury() lets a crop's producers cost a minute: the net income, or a hundredth of the
    // gold when the income is small; nothing with little gold besides.
    if (net >= std::int64_t{p.cities} * 25) {
        return net;
    }
    if (money < 7000) {
        return std::nullopt;
    }
    return money / 100;
}

std::vector<Engine::LuxuryCrop> Engine::luxury_crops(const AiPlayer& p) const {
    // The crops luxury() plants, with the good the home city must lack for each.
    const auto upkeep = [&](std::uint8_t w, std::uint8_t raw) -> std::int64_t {
        const assets::BuildingType* b = producer(w, raw);
        return b != nullptr ? b->running_cost : 0;
    };
    std::vector<LuxuryCrop> out;
    for (const Crop& c : m_crops) {
        const bool eligible = c.field == ware::kCocoaField    ? p.score >= 3 || m_state.max_score >= 3
                              : c.field == ware::kCottonField ? p.max_stage >= stage::kCitizens
                                                              : true;
        out.push_back({c.slot, c.field, c.good,
                       upkeep(c.harvest, c.field) + (c.good != c.harvest ? upkeep(c.good, c.harvest) : 0), eligible});
    }
    return out;
}

void produce_minute(const Sheet& sheet, const assets::BuildingType& b, std::vector<std::uint32_t>& stock) {
    const Sheet::Producer* f = sheet.producer(b);
    if (f == nullptr || f->output == 0 || f->ware >= stock.size() || f->raw2 != 0) {
        return;
    }
    // A raw material no staffed producer makes grows on the producer's own fields or trees.
    const bool grown_here = std::ranges::none_of(
        sheet.producers(), [&](const Sheet::Producer& q) { return q.ware == f->raw && q.workers != 0; });
    if (f->raw != 0 && !grown_here) {
        if (f->raw >= stock.size() || stock[f->raw] < f->raw_use) {
            return;
        }
        stock[f->raw] -= static_cast<std::uint32_t>(f->raw_use);
    }
    stock[f->ware] += static_cast<std::uint32_t>(f->output);
}

std::vector<Engine::ColonyBuild> Engine::colony_buildout(const AiPlayer& p, std::uint16_t island, const CityPlan& r,
                                                         std::vector<std::uint32_t> stock,
                                                         std::uint32_t minutes) const {
    // P2.8: the colony stage's handler (run_stage, stage::kColony) on slot counts and a stock of its
    // own: its order (a market, the workshops of its raw materials), then animals or the luxury fields
    // the island grows fully, then its materials. Each entry is tried as need() and need_market() try
    // it: one its gold (and its fields' gold) or its materials do not cover waits there (NeedType B and
    // C) or lets the handler go on to the next. ai-view: eigen and seen: the own plan, gold and stock,
    // the island's fertility as the player has seen it.
    // shortcut: no sites or catchments are looked for, no ship brings materials, the fields' gold
    // holds the plantation back but is not spent, the luxury crops come in their table order
    // (luxury() puts what the home city lacks first), and the gold runs on at today's net income;
    // upgrade when V2 runs the planner itself on a copy.
    std::vector<ColonyBuild> out;
    const Balance& at = m_world.balance();
    const std::vector<ComputerProducer>& changes = at.computer_producers;
    const auto& mat = m_buildings.materials();
    std::array<std::uint32_t, kAllSlots> count{};
    for (std::size_t k = 0; k < kAllSlots; ++k) {
        count[k] = r.slots[k].count;
    }
    stock.resize(std::max<std::size_t>({stock.size(), std::size_t{mat.wood} + 1, std::size_t{mat.bricks} + 1,
                                        std::size_t{mat.tools} + 1, std::size_t{mat.cannons} + 1}),
                 0);
    const auto in_stock = [&](std::uint8_t w) { return w < stock.size() ? stock[w] : 0U; };
    const auto goods_for = [&](const assets::BuildingType& b) {
        const auto& cost = b.build_cost;
        return in_stock(mat.wood) >= cost.wood && in_stock(mat.bricks) >= cost.bricks &&
               in_stock(mat.tools) >= cost.tools && in_stock(mat.cannons) >= cost.cannons;
    };
    const std::int64_t net = net_income(p);
    const std::uint32_t n_fields =
        std::min(r.land / at.ai_colony_luxury_tiles, grown(r, colony_fields(p.max_stage), true));
    const std::uint32_t n_animals = std::min(r.land / at.ai_colony_animal_tiles, grown(r, at.ai_colony_animals, true));
    const bool crops_here = view(p).full_crops(island) != 0;
    const std::vector<LuxuryCrop> crops = luxury_crops(p);
    // The slots the handler asks for, entry by entry in its order.
    const auto wanted = [&](std::int64_t budget) {
        std::vector<std::uint8_t> out_slots;
        // shortcut: one market, and one more for each crop that has fields (need_market's flag: the
        // fields lie apart); upgrade with V2's catchments.
        std::uint32_t planted = 0;
        for (const LuxuryCrop& crop : crops) {
            planted += count[crop.slot] != 0 ? 1U : 0U;
        }
        if (count[kSlotMarket] < 1 + planted) {
            out_slots.push_back(kSlotMarket);
        }
        // processing(): a workshop for every so many producers of its raw material.
        std::vector<const ComputerSlot*> by_rank;
        for (const ComputerSlot& k : slots()) {
            if (k.process_rank != 0 && k.process_from != kNoProducer && k.process_per != 0) {
                by_rank.push_back(&k);
            }
        }
        std::ranges::stable_sort(by_rank, {}, &ComputerSlot::process_rank);
        for (const ComputerSlot* k : by_rank) {
            const std::uint32_t from = count[k->process_from];
            const std::uint32_t want =
                k->process_round_up ? (from + k->process_per - 1) / k->process_per : from / k->process_per;
            if (count[k->number] < want) {
                out_slots.push_back(k->number);
                break;
            }
        }
        if (!crops_here) {
            for (const std::uint8_t slot : {std::uint8_t{kSlotSheep}, std::uint8_t{kSlotCattle}}) {
                if (count[slot] < n_animals) {
                    out_slots.push_back(slot);
                }
            }
        } else if (p.max_stage >= stage::kSettlers) {
            bool wine_island = false;
            for (const LuxuryCrop& crop : crops) {
                if (!crop.eligible ||
                    !plants_on(view(p).fertility(island, crop.field).value_or(0), false, true, true, false)) {
                    continue;
                }
                wine_island = wine_island || crop.slot == kSlotWine;
                if ((crop.slot == kSlotSugar && wine_island) || count[crop.slot] >= n_fields || crop.upkeep >= budget) {
                    continue;
                }
                out_slots.push_back(crop.slot);
            }
        }
        for (const std::uint8_t slot :
             {std::uint8_t{kSlotQuarry}, std::uint8_t{kSlotWoodcutter}, std::uint8_t{kSlotStonemason}}) {
            if (count[slot] < grown(r, 1)) {
                out_slots.push_back(slot);
            }
        }
        return out_slots;
    };
    std::int64_t money = player(p).money;
    std::int64_t upkeep = 0;
    for (std::uint32_t m = 1; m <= minutes; ++m) {
        money += net - upkeep;
        // What the colony's producers made this minute, at their table rates.
        for (const ColonyBuild& b : out) {
            produce_minute(m_sheet, *b.type, stock);
        }
        const std::int64_t budget =
            luxury_budget(p, net - upkeep, money).value_or(std::numeric_limits<std::int64_t>::min());
        // shortcut: one building a minute at most; the planner's rounds are shorter, gold and goods bind.
        for (const std::uint8_t slot : wanted(budget)) {
            const assets::BuildingType* b = nullptr;
            std::optional<NeedDef> d;
            if (slot == kSlotMarket) {
                b = by_id(id::kMarket);
            } else {
                d = need_def(slots(), slot, changes);
                if (d) {
                    b = d->fixed != 0 ? by_id(d->fixed) : producer(d->ware, d->raw);
                }
            }
            if (b == nullptr || (d && d->after != kNoProducer && count[d->after] == 0)) {
                continue;  // need(): no building, or its raw material's producer first
            }
            if (d && !unlocked(p, *b)) {
                if (d->type == NeedType::C) {
                    break;
                }
                continue;
            }
            const std::int64_t fields = d ? fields_money(*d) : 0;
            const bool gold = money >= std::int64_t{b->build_cost.money} &&
                              (fields == 0 || money > fields + std::int64_t{b->build_cost.money});
            if (!gold || !goods_for(*b)) {
                // need_market waits once a woodcutter stands; need() waits for NeedType B and C.
                if (slot == kSlotMarket ? count[kSlotWoodcutter] != 0
                                        : d->type == NeedType::B || d->type == NeedType::C) {
                    break;
                }
                continue;
            }
            ++count[slot];
            money -= b->build_cost.money;
            upkeep += b->running_cost;
            stock[mat.wood] -= b->build_cost.wood;
            stock[mat.bricks] -= b->build_cost.bricks;
            stock[mat.tools] -= b->build_cost.tools;
            stock[mat.cannons] -= b->build_cost.cannons;
            out.push_back(ColonyBuild{m, b});
            break;
        }
    }
    return out;
}

std::uint64_t Engine::crop_capacity(const AiPlayer& p, std::uint8_t good, bool worked, const Production* without,
                                    const City* only) const {
    std::uint64_t sum = 0;
    for (const Crop& crop : m_crops) {
        if (crop.good != good || crop.harvest == 0) {
            continue;
        }
        const bool shops = crop.good != crop.harvest;
        const assets::BuildingType* shop = shops ? producer(crop.good, crop.harvest) : nullptr;
        const Sheet::Producer* rates = shop != nullptr ? m_sheet.producer(*shop) : nullptr;
        if (shops && (rates == nullptr || rates->raw_use == 0)) {
            continue;
        }
        for (const City* c : view(p).own_cities()) {
            if (only != nullptr && c != only) {
                continue;
            }
            const IslandMap& map = island_of(c->island).map;
            std::uint64_t harvest = 0;
            std::uint64_t made = 0;
            const std::uint32_t farms_share = roomy_share(*c, crop.harvest);
            const std::uint32_t shops_share = shops ? roomy_share(*c, crop.good) : 0;
            for (const Production& pr : productions_on(c->island)) {
                if (&pr == without || !map.contains(pr.x, pr.y)) {
                    continue;
                }
                const MapCell& cell = map.top(pr.x, pr.y);
                const assets::BuildingType* b =
                    cell.city != c->index || cell.empty() ? nullptr : m_buildings.by_sprite(cell.sprite);
                if (b == nullptr) {
                    continue;
                }
                // Wool from sheep counts for cotton's cloth too.
                const bool farm = b->ware == crop.harvest && (shops || b->raw_ware == crop.field);
                const Sheet::Producer* full = farm || (shops && b->ware == crop.good && b->raw_ware == crop.harvest)
                                                  ? m_sheet.producer(*b)
                                                  : nullptr;
                if (full == nullptr) {
                    continue;
                }
                // At full speed, with its workers' way and as the island grows the crop.
                std::uint64_t rate = full_speed(*b);
                const std::uint64_t roomy = rate * (farm ? farms_share : shops_share) / 128;
                if (b->raw_ware == crop.field) {
                    rate = rate * std::min(view(p).fertility(c->island, crop.field).value_or(kFullSupply), 128U) / 128;
                }
                if (pr.enabled && !stock_full(*c, b->ware) && !waits_for_room(pr, *b, *c)) {
                    // One that has made nothing yet counts half (made_rate): its fields may still grow.
                    const std::uint64_t now = has_window(pr) ? made_rate(pr, rate) : 0;
                    rate = std::max(now != 0 ? now : rate / 2, std::min(roomy, rate));
                }
                (farm ? harvest : made) += rate;
            }
            if (shops) {
                harvest = harvest * rates->output / rates->raw_use;
            }
            sum += shops && worked ? std::min(harvest, made) : harvest;
        }
    }
    return sum;
}

std::uint64_t Engine::crop_need(const AiPlayer& p, std::uint8_t good, const City* only) const {
    std::uint64_t need = 0;
    for (const City* c : view(p).own_cities()) {
        if (only != nullptr && c != only) {
            continue;
        }
        need += planned_use(p, *c, good);
        const IslandMap& map = island_of(c->island).map;
        for (const Production& pr : productions_on(c->island)) {
            if (!map.contains(pr.x, pr.y)) {
                continue;
            }
            const MapCell& cell = map.top(pr.x, pr.y);
            const assets::BuildingType* b =
                cell.city != c->index || cell.empty() ? nullptr : m_buildings.by_sprite(cell.sprite);
            if (b != nullptr && b->raw_ware == good) {
                const Sheet::Producer* user = m_sheet.producer(*b);
                need += user != nullptr ? user->raw_use : 0;
            }
        }
    }
    // Its sales of the last two hours without their best quarter: one ship that emptied the store
    // once is no customer.
    const GoodsScope scope{p.player, only != nullptr ? std::optional{only->island} : std::nullopt};
    const std::vector<GoodsSample> past = goods_history(m_world, scope, good, true);
    const std::size_t n = std::min(past.size(), 2 * GoodsLedger::kMinutes / GoodsLedger::kQuarterMinutes);
    std::uint64_t sold = 0;
    std::uint64_t best = 0;
    std::uint64_t gold = 0;
    for (std::size_t k = past.size() - n; k < past.size(); ++k) {
        sold += past[k].of(GoodsFlow::Sold);
        best = std::max(best, past[k].of(GoodsFlow::Sold));
        gold += past[k].of(GoodsFlow::SoldValue);
    }
    if (sold == best) {
        return need;
    }
    // Only at a price that pays the running costs of a plantation and its share of a workshop.
    const bool pays = std::ranges::any_of(m_crops, [&](const Crop& crop) {
        const assets::BuildingType* farm = crop.good == good ? producer(crop.harvest, crop.field) : nullptr;
        const Sheet::Producer* grows = farm != nullptr ? m_sheet.producer(*farm) : nullptr;
        if (grows == nullptr || grows->output == 0) {
            return false;
        }
        if (crop.good == crop.harvest) {
            return gold * grows->output >= sold * grows->running_cost;
        }
        const assets::BuildingType* shop = producer(crop.good, crop.harvest);
        const Sheet::Producer* works = shop != nullptr ? m_sheet.producer(*shop) : nullptr;
        return works != nullptr &&
               gold * works->output * grows->output >=
                   sold * (works->running_cost * grows->output + works->raw_use * grows->running_cost);
    });
    return need + (pays ? (sold - best) / n : 0);
}

bool Engine::crop_covered(const AiPlayer& p, std::uint8_t good, bool worked) const {
    const std::uint64_t need = crop_need(p, good);
    std::uint64_t stock = 0;
    for (const City* c : view(p).own_cities()) {
        stock += c->stock(good);
    }
    return need == 0 || stock >= need * kDemolishMinutes || crop_capacity(p, good, worked) >= need;
}

bool Engine::cloth_covered(const AiPlayer& p, const City& c, const CityPlan& r, const assets::BuildingType& b) const {
    // The orders' number of sheep farms grows with the land, not with the people, and goes to cotton
    // plantations where it grows: 11 of them and 6 weaving mills cost a town of 360 people 395 gold a
    // minute, more than half its taxes, with 150 t of cloth in store.
    if (!rivals() || p.pirates) {
        return false;
    }
    const auto crop = std::ranges::find(m_crops, ware::kCottonField, &Crop::field);
    if (crop == m_crops.end() || crop->good == crop->harvest) {
        return false;
    }
    const bool farm = b.ware == crop->harvest;
    if (!farm && (b.ware != crop->good || b.raw_ware != crop->harvest)) {
        return false;
    }
    const auto count = [&](std::uint8_t one, std::uint8_t other) { return r.slots[one].count + r.slots[other].count; };
    // A small town's second farm comes before its people need it: later the gold or the site is gone.
    if (farm ? count(kSlotSheep, kSlotCotton) < 2 : count(kSlotWebstube, kSlotWeberei) == 0) {
        return false;
    }
    // Half as much again as the need, since new fields take long to yield. In the city too: what
    // another one has to spare may lack a ship.
    const auto enough = [&](const City* only) {
        return crop_capacity(p, crop->good, !farm, nullptr, only) * 2 >= crop_need(p, crop->good, only) * 3;
    };
    return enough(&c) && enough(nullptr);
}

bool Engine::luxury(AiPlayer& p, std::uint32_t n, bool exclusive) {
    // Luxury raw materials by the island's fertility, what the home city lacks and
    // what the computer can afford to run.
    City* c = current_city(p);
    CityPlan* r = current_plan(p);
    City* home = home_city(p);
    if (c == nullptr || r == nullptr || home == nullptr || p.max_stage < stage::kSettlers) {
        return false;
    }
    const std::optional<std::int64_t> afford = luxury_budget(p, net_income(p), player(p).money);
    if (!afford) {
        return false;
    }
    // The gold set aside for an ore outpost: two plantations of another colony took it while the ship
    // sailed, and the Kontor could not be paid.
    if (p.settle.plan_crop == ware::kOre && ore_outpost_due(p)) {
        return false;
    }
    const std::int64_t budget = *afford;
    const std::uint32_t cap = home->capacity / 2;
    // 1. Iron
    if (p.score >= 2 && view(p).fertility(c->island, ware::kOre).value_or(0) >= 64 &&
        !ore_in_store_waits(!classic(), home->stock(ware::kOre), 10 * kTon)) {
        static constexpr std::array<std::uint32_t, 4> kMines{1, 2, 2, 3};
        if (need_iron_mine(p, kMines[std::min<std::uint32_t>(difficulty(p.player), 3)])) {
            return true;
        }
    }
    // 2. Gold
    if (p.score >= 4 && view(p).fertility(c->island, ware::kGold).value_or(0) >= 64) {
        const auto gold = need_def(slots(), kSlotGoldMine, m_world.balance().computer_producers);
        const assets::BuildingType* mine = gold ? by_id(gold->fixed) : nullptr;
        if (mine != nullptr && mine->running_cost < budget && need_gold_mine(p)) {
            return true;
        }
    }
    bool wine_island = false;
    const std::vector<LuxuryCrop> crops = luxury_crops(p);
    // Open1602: an improved computer plants first what its people go without (critical_short),
    // then what its home city's people run out of soonest; for a critical good as many fields as
    // make up what its cities lack, beyond the order's number.
    std::vector<LuxuryCrop> order = crops;
    if (rivals()) {
        wine_island = view(p).fertility(c->island, ware::kWineField).value_or(0) == 128;
        std::ranges::stable_sort(order, {}, [&](const LuxuryCrop& crop) {
            if (critical_short(p.player, crop.good) != 0) {
                return std::uint64_t{0};
            }
            return goods_ahead(p.player, crop.good) != 0 ? 1 : 2 + stock_lasts(*home, crop.good) / 2;
        });
    }
    for (const LuxuryCrop& crop : order) {
        if (!crop.eligible) {
            continue;
        }
        bool half = false;  // grows half here, planted for a dry market
        if (const std::uint32_t f = view(p).fertility(c->island, crop.field).value_or(0);
            !plants_on(f, false, true, true, false)) {
            // Open1602: where it grows only half, an improved computer plants it too while its cities
            // lack the good and no partner offers it (gate f26, g4-202 P3: its tobacco goods came
            // only by ship; when the market ran dry its citizens left, 420 to 133).
            // Lacking now (goods_short), not only once houses rise (goods_ahead): planted early for
            // the next class, half the output at full upkeep slowed the founding of cities (gate
            // f28, l3 g8-606-p3 P0: 3 cities and 1145 inhabitants against 5 and 2842).
            const bool lacking = rivals() && goods_short(p.player, crop.good) != 0;
            // A last resort only (Merlin, 2026-11-23): not while a free island that grows it fully
            // is open for a colony (fertile_island_open), not while trade covers it, and only what
            // it can pay now: a need it cannot afford waits (need()), and a half-fertile plantation
            // out of reach held the city's planner for hours (gate f27, x3 o4-505-p0 P1).
            // Trade is not enough once the city has run dry of the good while its people use it
            // (goods_short): whatever partners sell, it did not arrive. Not before: on any refused
            // colony it planted from the first hour (probe p17: l3 up to -27 %).
            const bool traded = lacking && c->stock(crop.good) != 0;
            if (!plants_on(f, lacking, traded, lacking && !traded && fertile_island_open(p, crop.field),
                           lacking && !traded && slot_affordable_now(p, crop.slot))) {
                continue;
            }
            // Not while another crop for the same good grows fully here (half_crop_planted).
            std::uint32_t other = 0;
            for (const LuxuryCrop& o : crops) {
                if (o.slot != crop.slot && o.good == crop.good && o.eligible && o.upkeep < budget) {
                    other = std::max(other, view(p).fertility(c->island, o.field).value_or(0));
                }
            }
            if (!half_crop_planted(f, other)) {
                continue;
            }
            half = true;
        }
        if (crop.slot == kSlotWine) {
            wine_island = true;
        }
        if (crop.slot == kSlotSugar && wine_island) {
            continue;
        }
        // At most two beyond the order in a city, so that the fields do not take its houses' land.
        std::uint32_t want = n;
        // What its cities will lack once their houses rise (goods_ahead): the goods are made before.
        const std::uint32_t lacking = rivals() ? goods_ahead(p.player, crop.good) : 0;
        if (lacking != 0) {
            const std::uint32_t per = good_per_farm(p, *c, crop.field);
            if (per != 0) {
                want = std::max(want, std::min(r->slots[crop.slot].count + (lacking + per - 1) / per, n + 2));
            }
        }
        if (r->slots[crop.slot].count >= want || home->stock(crop.good) >= cap || crop.upkeep >= budget) {
            continue;
        }
        // The order's number grows with the land (grown), not with who wants the good.
        if (industrialist(p) && crop_covered(p, crop.good, false)) {
            continue;
        }
        if (need(p, crop.slot, want)) {
            if (half) {
                log(p, "city %u/%u: plants field ware %u on half-fertile land, no partner offers ware %u", c->island,
                    c->index, crop.field, crop.good);
            }
            return true;
        }
        if (exclusive && crop.slot != kSlotSugar) {
            return false;
        }
    }
    return false;
}

}  // namespace o1602::sim::ai
