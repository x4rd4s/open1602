// SPDX-License-Identifier: GPL-3.0-or-later
//
// Scheduler, task stack, root task and (re)initialisation of the computer players.
#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <memory>
#include <string>

#include "ai_archive.hpp"
#include "ai_engine.hpp"
#include "ai_stage.hpp"
#include "ai_tables.hpp"
#include "ai_view.hpp"

#include "annokit/core/file.hpp"

#include "o1602/sim/ai.hpp"
#include "o1602/sim/consumption.hpp"
#include "o1602/sim/goods_statistics.hpp"
#include "o1602/sim/mission.hpp"

namespace o1602::sim {

namespace ai {

namespace {

constexpr std::uint64_t kReinitMs = 3'600'000;  // re-init after 3600 s
constexpr std::uint32_t kDiplomacyMs = 30'000;  // six phases of 5 s

}  // namespace

Engine::Engine(Simulation& sim, State& state)
    : m_sim(sim), m_world(*sim.m_world), m_buildings(*sim.m_buildings), m_sheet(m_buildings), m_state(state) {
    // The producer table of AI_Init: per ware up to four records in file order; a
    // record without raw material takes only the first place (the original's quirk, kept: it decides
    // which record a Need picks).
    m_producers.resize(256);
    for (const assets::BuildingType& b : m_buildings.types()) {
        if (b.ware <= 1 || b.id == 0) {
            continue;
        }
        auto& list = m_producers[b.ware];
        if (b.raw_ware != 0) {
            if (list.size() < 4) {
                list.push_back(&b);
            }
        } else if (list.empty()) {
            list.push_back(&b);
        }
    }
    m_package_needs = ai::package_needs(m_buildings, m_sheet);
}

CommandResult Engine::execute(const Command& command) {
    // Open1602 (gate f45: 3 ships sunk by pirates 2 to 33 s after a new order struck the white flag
    // with the pirate 6 to 22 tiles off): an improved computer's ship under the flag takes no order
    // while a pirate is near, whichever task gives it, as a player waits for the pirates to sail off.
    if (const auto* o = std::get_if<ShipOrder>(&command); o != nullptr) {
        const Ship* s = m_world.ship(o->ship);
        if (s != nullptr && s->owner == o->player &&
            flag_keeps(rivals(), s->held && !s->sinking, s->held && pirate_near(*s))) {
            return CommandResult{};
        }
    }
    m_census.valid = false;  // a command may add, move or remove units
    return m_sim.execute(command);
}

bool Engine::flag_keeps(bool improved, bool held, bool pirate_near) noexcept {
    return improved && held && pirate_near;
}

bool Engine::logging() noexcept {
    static const bool enabled = annokit::core::environment_variable("O1602_AI_LOG").has_value();
    return enabled;
}

void Engine::log(const AiPlayer& p, const char* format, ...) const {
    if (!logging()) {
        return;
    }
    std::fprintf(stderr, "[ai %u %llus] ", p.player, static_cast<unsigned long long>(now_ms() / 1000));
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
    std::fputc('\n', stderr);
}

void Engine::log_decision(const AiPlayer& p, const char* kind, std::uint32_t candidate, std::int32_t island,
                          std::int32_t city, const Commitment& c, std::uint8_t ware, std::uint32_t amount,
                          const City* to) const {
    // The fields a later step pairs with what came of the decision (P0.3): when, who, where, what
    // it was weighed with.
    if (!logging()) {
        return;
    }
    if (m_idle.size() <= p.player) {
        m_idle.resize(std::size_t{p.player} + 1);
    }
    ++m_idle[p.player].decisions;
    const std::uint64_t ms = now_ms();
    m_decision_seq = ms == m_decision_ms ? m_decision_seq + 1 : 0;
    m_decision_ms = ms;
    log(p,
        "decision %s id %llu.%u cand %u city %d/%d cost %lld upkeep %lld value %lld delay %u horizon %u ware %u amount "
        "%u "
        "to %d/%d",
        kind, static_cast<unsigned long long>(ms), m_decision_seq, candidate, island, city,
        static_cast<long long>(c.cost), static_cast<long long>(c.upkeep), static_cast<long long>(c.value), c.delay,
        m_world.balance().ai_budget_horizon_minutes, unsigned{ware}, amount, to != nullptr ? int{to->island} : island,
        to != nullptr ? int{to->index} : city);
}

namespace {

// Ten minutes: the shortest of P0.3's horizons (30, 60, 120 min) is three of them, and the ledger
// keeps the last hour minute by minute (GoodsLedger::kMinutes).
constexpr std::uint32_t kTrackMinutes = 10;

}  // namespace

Engine::CityVisits& Engine::visits_of(const AiPlayer& p, const City& c) const {
    if (m_idle.size() <= p.player) {
        m_idle.resize(std::size_t{p.player} + 1);
    }
    std::vector<CityVisits>& list = m_idle[p.player].cities;
    for (CityVisits& v : list) {
        if (v.island == c.island && v.city == c.index) {
            return v;
        }
    }
    CityVisits v;
    v.island = c.island;
    v.city = c.index;
    return list.emplace_back(v);
}

void Engine::track(const AiPlayer& p) const {
    constexpr std::uint64_t kTrackMs = std::uint64_t{kTrackMinutes} * 60 * 1000;
    if (!logging()) {
        return;
    }
    if (m_track_ms.size() <= p.player) {
        m_track_ms.resize(std::size_t{p.player} + 1, 0);
    }
    if (now_ms() < m_track_ms[p.player]) {
        return;
    }
    m_track_ms[p.player] = now_ms() + kTrackMs;
    log(p, "track gold %d", player(p).money);
    // P2.9: a window with gold above the cushion and no decision: what each city's order did, so that
    // a list gone through (done) tells apart from an entry that held it (holds kind:slot).
    // shortcut: the entry that held the visit, not why it held; upgrade with a reason per need().
    if (m_idle.size() <= p.player) {
        m_idle.resize(std::size_t{p.player} + 1);
    }
    IdleWindow& window = m_idle[p.player];
    if (window.decisions == 0 && m_world.balance().ai_budget_horizon_minutes != 0) {
        const std::vector<BudgetCache> budgets = m_budgets;
        const Census census = m_census;
        const std::vector<OverviewCache> overviews = m_overviews;
        const Budget b = gold_budget(p);
        m_budgets = budgets;
        m_census = census;
        m_overviews = overviews;
        if (b.cash - b.reserved > b.cushion()) {
            std::string cities;
            for (const CityVisits& v : window.cities) {
                cities += " " + std::to_string(v.island) + "/" + std::to_string(v.city) + " stage " +
                          std::to_string(v.stage) + " visits " + std::to_string(v.visits) + " done " +
                          std::to_string(v.done) + " holds " + std::to_string(v.hold_kind) + ":" +
                          std::to_string(v.hold_slot);
            }
            log(p, "track idle cash %lld reserved %lld cushion %lld cities%s", static_cast<long long>(b.cash),
                static_cast<long long>(b.reserved), static_cast<long long>(b.cushion()), cities.c_str());
        }
    }
    window = IdleWindow{};
    // The Kontors' share of the trade balance; the rest is the ships' (supply runs that buy at
    // partners, P2.6).
    std::int64_t kontors = 0;
    std::uint64_t sold = 0;  // the Kontors' gold of the last minutes in the ledger, as project_city prices it
    std::uint64_t bought = 0;
    for (const City& c : m_world.cities()) {  // ai-view: eigen: only the own cities' figures
        const std::vector<CitySample> last = c.owner == p.player ? c.history.last_minutes() : std::vector<CitySample>{};
        if (!last.empty()) {
            kontors += last.back().of(CityFigure::Sales) - last.back().of(CityFigure::Purchases);
        }
        for (std::size_t w = 0; c.owner == p.player && w < c.ledger.wares().size(); ++w) {
            const FlowTotals t = c.ledger.totals(static_cast<std::uint8_t>(w), kTrackMinutes);
            sold += t.of(GoodsFlow::SoldValue);
            bought += t.of(GoodsFlow::BoughtValue);
        }
    }
    // The terms of the budget's straight line a minute, as now (P2.6), to split the gold's error.
    log(p, "track money civil %d military %d kontor %lld ships %lld young %lld sold %llu bought %llu", civil_income(p),
        military_cost(p), static_cast<long long>(kontors), static_cast<long long>(trade_balance(player(p)) - kontors),
        static_cast<long long>(young_colonies_gap(p)), static_cast<unsigned long long>(sold),
        static_cast<unsigned long long>(bought));
    const std::vector<std::int32_t> costs = running_costs(m_world, m_buildings);
    for (std::size_t index = 0; index < m_world.cities().size(); ++index) {
        const City& c = m_world.cities()[index];
        if (c.owner != p.player) {
            continue;
        }
        std::string goods;
        for (std::size_t w = 0; w < c.ledger.wares().size(); ++w) {
            const auto ware = static_cast<std::uint8_t>(w);
            if (!c.ledger.used(ware)) {
                continue;
            }
            const FlowTotals t = c.ledger.totals(ware, kTrackMinutes);
            const std::uint64_t made = t.of(GoodsFlow::Produced);
            const std::uint64_t in = t.of(GoodsFlow::ShippedIn) + t.of(GoodsFlow::Bought);
            const std::uint64_t used = t.of(GoodsFlow::Residents);
            const std::uint64_t asked = t.of(GoodsFlow::Demand);
            const std::uint32_t stock = c.stock(ware);
            if (made == 0 && in == 0 && used == 0 && asked == 0 && stock == 0) {
                continue;
            }
            goods += " " + std::to_string(w) + ":" + std::to_string(made) + "/" + std::to_string(in) + "/" +
                     std::to_string(used) + "/" + std::to_string(asked) + "/" + std::to_string(stock) + "/" +
                     std::to_string(w < c.supply.size() ? c.supply[w].ratio : 0);
        }
        // Per class: inhabitants/satisfaction/taxes, as the value lines project them (P2.8's window reads).
        std::string classes;
        for (std::size_t k = 0; k < c.inhabitants.size(); ++k) {
            classes += " " + std::to_string(c.inhabitants[k]) + "/" +
                       std::to_string(k < c.satisfaction.size() ? c.satisfaction[k] : 0) + "/" +
                       std::to_string(m_sheet.tax(k, c.inhabitants[k], k < c.tax_rate.size() ? c.tax_rate[k] : 0));
        }
        log(p, "track city %u/%u people %u tax %d cost %d goods%s classes%s", unsigned{c.island}, unsigned{c.index},
            population(c), tax_income(c, m_buildings), index < costs.size() ? costs[index] : 0, goods.c_str(),
            classes.c_str());
        log_flows(p, c, kTrackMinutes);
    }
    log_projection(p, kTrackMinutes, kontors);
}

void Engine::log_projection(const AiPlayer& p, std::uint32_t every, std::int64_t kontors) const {
    // Open1602 (P2.4): each own city over the budget's horizon, at every `every` minutes of it, for
    // the track lines that come then; and the gold, against the budget's straight line. Only the
    // log: the budget's caches are put back.
    // P2.8: as far as the ledger keeps its minutes one by one, past the budget's horizon, so that the
    // log shows how far the projection still holds (the horizon a value may look ahead).
    const std::uint32_t horizon =
        std::max(m_world.balance().ai_budget_horizon_minutes, static_cast<std::uint32_t>(GoodsLedger::kMinutes));
    if (m_world.balance().ai_budget_horizon_minutes == 0 || every == 0) {
        return;
    }
    const std::vector<BudgetCache> budgets = m_budgets;
    const Census census = m_census;
    const std::vector<OverviewCache> overviews = m_overviews;
    const Budget b = gold_budget(p);
    m_budgets = budgets;
    m_census = census;
    m_overviews = overviews;
    std::vector<std::int64_t> gold(horizon + 1, 0);
    std::vector<std::int64_t> trade(horizon + 1, 0);  // the Kontors' part of gold
    std::vector<std::int64_t> sold(horizon + 1, 0);   // of it, the sales
    for (const City& c : m_world.cities()) {          // ai-view: eigen: only the own cities' figures
        if (c.owner != p.player) {
            continue;
        }
        const auto start = std::chrono::steady_clock::now();
        const CityProjection f = project_city(p, c, horizon);
        const auto us =
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
        add_city_gold(gold, f);
        log_next_stage(p, c, f);
        std::int64_t sum = 0;
        std::int64_t sales = 0;
        for (std::uint32_t m = 1; m <= horizon; ++m) {
            sum += m <= f.minutes.size() ? f.minutes[m - 1].trade : 0;
            sales += m <= f.minutes.size() ? f.minutes[m - 1].sold : 0;
            trade[m] += sum;
            sold[m] += sales;
        }
        for (std::uint32_t m = 1; m <= f.minutes.size(); ++m) {
            const ProjectedMinute& pm = f.minutes[m - 1];
            if (m % every != 0) {
                continue;
            }
            std::uint64_t people = 0;
            for (const std::uint32_t n : pm.inhabitants) {
                people += n;
            }
            std::string goods;
            for (std::size_t w = 0; w < pm.stock.size(); ++w) {
                if (c.ledger.used(static_cast<std::uint8_t>(w)) || pm.stock[w] != 0) {
                    goods += " " + std::to_string(w) + ":" + std::to_string(pm.stock[w]);
                }
            }
            log(p, "project city %u/%u +%u people %llu tax %d goods%s (%lld us)", unsigned{c.island}, unsigned{c.index},
                m, static_cast<unsigned long long>(people), pm.taxes, goods.c_str(), static_cast<long long>(us));
        }
    }
    // Only the Kontors' share of the trade balance is projected; the ships' share stays in the line
    // as it is now.
    for (std::uint32_t m = every; m <= horizon; m += every) {
        // The budget line with the cities' taxes less their running costs and the Kontors' trade as
        // projected instead of as now; the rest of the line (upkeep, what is set aside) stays.
        const std::int64_t line = b.at(Commitment{}, m);
        const std::int64_t now = (static_cast<std::int64_t>(civil_income(p)) + kontors) * static_cast<std::int64_t>(m);
        log(p, "project gold +%u %lld budget line %lld civil %lld kontor %lld sold %lld bought %lld", m,
            static_cast<long long>(line + gold[m] - now), static_cast<long long>(line),
            static_cast<long long>(gold[m] - trade[m]), static_cast<long long>(trade[m]),
            static_cast<long long>(sold[m]), static_cast<long long>(sold[m] - trade[m]));
    }
}

void Engine::log_next_stage(const AiPlayer& p, const City& c, const CityProjection& f) const {
    // P3.1: what a house of the city's highest class lacks to rise, as the houses' ascent checks it
    // (ai_stage.hpp), and the next class's goods now and at the budget's horizon against the share
    // the class asks for. Only the log: nothing steers by it yet.
    const NextStage s = next_stage(m_world.houses(), m_buildings, c);  // ai-view: eigen: its own city's houses
    if (s.top) {
        log(p, "next stage city %u/%u class %u top", unsigned{c.island}, unsigned{c.index}, unsigned{s.cls});
        return;
    }
    const auto n = static_cast<std::size_t>(s.cls) + 1;
    const std::uint32_t h = m_world.balance().ai_budget_horizon_minutes;
    const ProjectedMinute* at = h != 0 && h <= f.minutes.size() ? &f.minutes[h - 1] : nullptr;
    std::string goods;
    if (n < m_sheet.classes().size()) {
        for (const assets::ResidentClass::Need& need : m_sheet.classes()[n].needs) {
            const std::size_t w = need.ware;
            goods += " " + std::to_string(w) + ":" + std::to_string(w < c.supply.size() ? c.supply[w].ratio : 0) + "/" +
                     (at != nullptr && w < at->ratio.size() ? std::to_string(at->ratio[w]) : std::string("-"));
        }
    }
    // P3.2: of the full houses, those in reach of each need's public buildings, as need bits (decimal):houses.
    std::string reach;
    const std::span<const assets::ServiceBits> needs = class_needs(m_buildings, static_cast<std::uint8_t>(n));
    for (std::size_t i = 0; i < needs.size() && i < s.reached.size(); ++i) {
        if (needs[i] != 0) {
            reach += " " + std::to_string(needs[i]) + ":" + std::to_string(s.reached[i]);
        }
    }
    log(p,
        "next stage city %u/%u class %u>%zu full %u/%u food %u satisfaction %u/%s share %u services %d lacks %llx lock "
        "%d material %d missing %u reach%s goods%s",
        unsigned{c.island}, unsigned{c.index}, unsigned{s.cls}, n, s.full, s.houses, unsigned{s.food},
        unsigned{s.satisfaction},
        at != nullptr && n < at->satisfaction.size() ? std::to_string(at->satisfaction[n]).c_str() : "-",
        n < m_sheet.classes().size() ? m_sheet.classes()[n].share : 0U, s.services ? 1 : 0,
        static_cast<unsigned long long>(s.lacks), s.lock ? 1 : 0, s.materials ? 1 : 0, s.missing(), reach.c_str(),
        goods.c_str());
}

void Engine::log_flows(const AiPlayer& p, const City& c, std::uint32_t minutes) const {
    // Every goods movement of the last minutes by its kind, in the order of GoodsFlow, so a
    // reader can tell a sale from a ship or a building site (P2.4).
    static constexpr std::array<const char*, static_cast<std::size_t>(GoodsFlow::Lost) + 1> kNames{
        "made",     "bought",       "shipin", "returned", "residents", "workshops",
        "military", "construction", "sold",   "shipout",  "lost"};
    std::string flows;
    for (std::size_t w = 0; w < c.ledger.wares().size(); ++w) {
        const auto ware = static_cast<std::uint8_t>(w);
        if (!c.ledger.used(ware)) {
            continue;
        }
        const FlowTotals t = c.ledger.totals(ware, minutes);
        std::string kinds;
        for (std::size_t f = 0; f < kNames.size(); ++f) {
            if (t.flow[f] != 0) {
                kinds += (kinds.empty() ? "" : ",") + std::string(kNames[f]) + "=" + std::to_string(t.flow[f]);
            }
        }
        if (!kinds.empty()) {
            flows += " " + std::to_string(w) + ":" + kinds;
        }
    }
    log(p, "track flows %u/%u%s", unsigned{c.island}, unsigned{c.index}, flows.c_str());
}

void Engine::log_rise_value(AiPlayer& p, const City& c, const assets::BuildingType& b, std::uint8_t slot,
                            std::size_t cls) {
    // P3.2: the rise a public building of the next class brings, from the copy's own ascent steps
    // (project_city with its service granted), at the budget's horizon, and the colony patience rule's
    // verdict on it (the same bar). Only the log.
    // shortcut: placed at the town zone's middle (PB.3), as the site search comes after the decision;
    // upgrade when the value is taken once the site is found.
    if (!logging()) {
        return;
    }
    const TownZone& z = land_use(p).zone;
    if (!z.valid) {
        return;
    }
    std::uint32_t w = 1;
    std::uint32_t h = 1;
    rotated_size(b, 0, w, h);
    const ServiceGrant grant[] = {{service_of(b), z.cx, z.cy, w, h, b.radius}};
    const std::uint32_t horizon = m_world.balance().ai_budget_horizon_minutes;
    Commitment commit;
    commit.cost = b.build_cost.money;
    commit.upkeep = b.running_cost;
    const CityProjection without = project_city(p, c, horizon);
    // The stage of the class below the one the building lets rise into (P3.3).
    const CityProjection with =
        project_city(p, c, horizon, {}, {}, grant, true, static_cast<std::uint8_t>(cls == 0 ? 0 : cls - 1));
    const ActionValue v = action_value(with, without, commit);
    const std::int64_t gold = v.gold.empty() ? 0 : v.gold[std::min<std::size_t>(horizon, v.gold.size() - 1)];
    const HomeBuildValue best = best_home_build(p);
    std::string people;
    for (const std::int64_t n : v.people) {
        people += " " + std::to_string(n);
    }
    log(p,
        "rise value city %u/%u public %u for class %zu gold %lld cost %lld upkeep %lld home %lld/%lld verdict %s "
        "people%s%s%s",
        unsigned{c.island}, unsigned{c.index}, unsigned{slot}, cls, static_cast<long long>(gold),
        static_cast<long long>(commit.cost), static_cast<long long>(commit.upkeep), static_cast<long long>(best.gold),
        static_cast<long long>(best.cost), patience_name(patience(gold, commit.cost, best.gold, best.cost)),
        people.c_str(), without_path(c, without).c_str(),
        (priced_value(p, c, {}, {}, grant, commit, with, without) + stage_text(with) +
         bundle_text(p, c, cls, horizon, without))
            .c_str());
}

void Engine::log_rise_bundle(AiPlayer& p, const City& c, const assets::BuildingType& b, std::uint8_t slot,
                             std::size_t cls, const char* now) {
    // P3.9 (log only): need_public's decision on public building `b` (built, or held and why) beside
    // the verdict the class's whole bundle of public buildings (class_grants) would give: its gold
    // and stock at market price at the budget's horizon under the colony patience rule, once
    // without and once with P3.6's age rule (a shortfall the bundle's last rate repays within the
    // city's age), and the building alone's. Each verdict also as held: the one that has stood for
    // kTrackMinutes. At most once a goods minute for each city and slot.
    if (!logging() || !rivals() || cls == 0) {
        return;
    }
    const std::uint64_t t = now_ms();
    RiseWatch& watch = m_rise_watch[{p.player, c.island, c.index, slot}];
    if (watch.ms != 0 && t - watch.ms < kGoodsMinuteMs) {
        return;
    }
    watch.ms = std::max<std::uint64_t>(t, 1);
    const TownZone& z = land_use(p).zone;
    if (!z.valid) {
        return;
    }
    const std::uint32_t horizon = m_world.balance().ai_budget_horizon_minutes;
    const auto below = static_cast<std::uint8_t>(cls - 1);
    const HomeBuildValue best = best_home_build(p);
    const CityProjection without = project_city(p, c, horizon);
    const auto at_horizon = [&](const ActionValue& v) {
        return v.gold.empty() ? 0 : v.gold[std::min<std::size_t>(horizon, v.gold.size() - 1)];
    };
    Commitment commit;
    const std::vector<ServiceGrant> grants = class_grants(p, c, cls, commit);
    if (grants.empty()) {
        return;
    }
    const CityProjection with = project_city(p, c, horizon, {}, {}, grants, true, below);
    const std::int64_t value = at_horizon(action_value(with, without, commit)) + stock_value(p, with, without, true);
    const Patience verdict = patience(value, commit.cost, best.gold, best.cost);
    const std::int64_t rate = last_rate(p, with, without, commit.upkeep, nullptr, kTrackMinutes);
    const auto age = static_cast<std::int64_t>(c.ledger.minutes_closed());
    const bool repaid = verdict == Patience::NotPositive && rate > 0 && -value <= rate * age;
    const char* plain = patience_name(verdict);
    const char* aged = repaid ? "age" : plain;
    // The building alone, as log_rise_value weighs it, with its stock too.
    std::uint32_t w = 1;
    std::uint32_t h = 1;
    rotated_size(b, 0, w, h);
    const ServiceGrant one[] = {{service_of(b), z.cx, z.cy, w, h, b.radius}};
    Commitment single;
    single.cost = b.build_cost.money;
    single.upkeep = b.running_cost;
    const CityProjection alone = project_city(p, c, horizon, {}, {}, one, true, below);
    const std::int64_t single_value =
        at_horizon(action_value(alone, without, single)) + stock_value(p, alone, without, true);
    const auto hold = [&](RiseWatch::Held& k, const char* v) {
        if (k.raw == nullptr || std::string_view(k.raw) != v) {
            k.raw = v;
            k.since = t;
        }
        if (t - k.since >= std::uint64_t{kTrackMinutes} * kGoodsMinuteMs) {
            k.held = v;
        }
        return k.held != nullptr ? k.held : "-";
    };
    const char* held_plain = hold(watch.plain, plain);
    const char* held_aged = hold(watch.aged, aged);
    log(p,
        "rise bundle city %u/%u public %u class %zu now %s verdict %s age_verdict %s held %s held_age %s value %lld "
        "cost %lld upkeep %lld rate %lld age %lld bundle %zu single %s %lld",
        unsigned{c.island}, unsigned{c.index}, unsigned{slot}, cls, now, plain, aged, held_plain, held_aged,
        static_cast<long long>(value), static_cast<long long>(commit.cost), static_cast<long long>(commit.upkeep),
        static_cast<long long>(rate), static_cast<long long>(age), grants.size(),
        patience_name(patience(single_value, single.cost, best.gold, best.cost)), static_cast<long long>(single_value));
}

std::int64_t Engine::stock_value(const AiPlayer& p, const CityProjection& with, const CityProjection& without,
                                 bool market) const {
    if (with.minutes.empty() || without.minutes.empty()) {
        return 0;
    }
    const std::vector<std::uint32_t>& a = with.minutes.back().stock;
    const std::vector<std::uint32_t>& b = without.minutes.back().stock;
    std::int64_t sum = 0;
    for (std::size_t w = 0; w < std::max(a.size(), b.size()); ++w) {
        const std::int64_t d = std::int64_t{w < a.size() ? a[w] : 0} - std::int64_t{w < b.size() ? b[w] : 0};
        const auto ware = static_cast<std::uint8_t>(w);
        const auto price = [&](std::uint64_t amount) {
            return market ? market_cost(p, ware, amount) : replacement_cost(p, ware, amount);
        };
        sum += d < 0 ? -price(static_cast<std::uint64_t>(-d)) : price(static_cast<std::uint64_t>(d));
    }
    return sum;
}

std::int64_t Engine::market_cost(const AiPlayer& p, std::uint8_t w, std::uint64_t amount) const {
    const FlowTotals t =
        goods_totals(m_world, GoodsScope{p.player, std::nullopt}, w, m_world.balance().ai_budget_horizon_minutes);
    if (t.of(GoodsFlow::Bought) != 0) {
        return price_paid(p, w, amount);
    }
    if (const std::uint64_t sold = t.of(GoodsFlow::Sold); sold != 0) {
        return static_cast<std::int64_t>(amount * t.of(GoodsFlow::SoldValue) / sold);
    }
    return static_cast<std::int64_t>(amount * base_price(w) / kTon);
}

std::string Engine::stage_text(const CityProjection& f, std::span<const std::uint8_t> wares) {
    const NextStage& s = f.stage;
    std::string out = " stage class " + std::to_string(s.cls) + " full " + std::to_string(s.full) + "/" +
                      std::to_string(s.houses) + " food " + std::to_string(s.food) + " satisfaction " +
                      std::to_string(s.satisfaction) + " services " + std::to_string(s.services ? 1 : 0) + " lock " +
                      std::to_string(s.lock ? 1 : 0) + " materials " + std::to_string(s.materials ? 1 : 0) + " short";
    if (!f.minutes.empty()) {
        const std::vector<std::uint8_t>& r = f.minutes.back().ratio;
        for (std::size_t w = 0; w < r.size(); ++w) {
            const bool asked = wares.empty() || std::ranges::find(wares, static_cast<std::uint8_t>(w)) != wares.end();
            if (asked && r[w] < assets::kFullSupply) {
                out += " " + std::to_string(w) + ":" + std::to_string(r[w]);
            }
        }
    }
    return out;
}

std::vector<ServiceGrant> Engine::class_grants(const AiPlayer& p, const City& c, std::size_t cls, Commitment& commit) {
    std::vector<ServiceGrant> out;
    const TownZone& z = land_use(p).zone;
    if (!z.valid || cls == 0) {
        return out;
    }
    const auto below = static_cast<std::uint8_t>(cls - 1);
    const NextStage now = next_stage(m_world.houses(), m_buildings, c, below);  // ai-view: eigen: its own houses
    for (const assets::ServiceBits any : class_needs(m_buildings, static_cast<std::uint8_t>(cls))) {
        if (any == 0 || (now.lacks & any) == 0) {
            continue;
        }
        // P3.9: the cheapest type that gives the need, its gold and running costs over the budget's
        // horizon, so that a mod's type added earlier in the table changes nothing; of equal ones
        // the first in the table.
        const std::int64_t horizon = m_world.balance().ai_budget_horizon_minutes;
        const assets::BuildingType* best = nullptr;
        const auto price = [&](const assets::BuildingType& b) {
            return std::int64_t{b.build_cost.money} + std::int64_t{b.running_cost} * horizon;
        };
        for (const assets::BuildingType& b : m_buildings.types()) {
            if ((service_of(b) & any) != 0 && (best == nullptr || price(b) < price(*best))) {
                best = &b;
            }
        }
        if (best != nullptr) {
            std::uint32_t w = 1;
            std::uint32_t h = 1;
            rotated_size(*best, 0, w, h);
            out.push_back({service_of(*best), z.cx, z.cy, w, h, best->radius});
            commit.cost += best->build_cost.money;
            commit.upkeep += best->running_cost;
        }
    }
    return out;
}

std::string Engine::bundle_text(const AiPlayer& p, const City& c, std::size_t cls, std::uint32_t horizon,
                                const CityProjection& without) {
    Commitment commit;
    const std::vector<ServiceGrant> grants = class_grants(p, c, cls, commit);
    const auto below = static_cast<std::uint8_t>(cls == 0 ? 0 : cls - 1);
    const CityProjection with = project_city(p, c, horizon, {}, {}, grants, true, below);
    const ActionValue v = action_value(with, without, commit);
    std::int64_t eaten = 0;
    const std::int64_t rate = last_rate(p, with, without, commit.upkeep, &eaten);
    std::vector<std::uint8_t> wares;
    if (cls < m_buildings.resident_classes().size()) {
        for (const auto& n : m_buildings.resident_classes()[cls].needs) {
            wares.push_back(n.ware);
        }
    }
    std::string out = " bundle " + std::to_string(grants.size()) + " cost " + std::to_string(commit.cost) + " upkeep " +
                      std::to_string(commit.upkeep) + " gold " + std::to_string(v.gold.empty() ? 0 : v.gold.back()) +
                      " stock " + std::to_string(stock_value(p, with, without)) + " rate " + std::to_string(rate) +
                      " of stock " + std::to_string(eaten) + stage_text(with, wares);
    // P3.4 (log only): the bundle plus the class's short goods at the city's own demand rate, as
    // colony_inflow reads it, bought at market_cost; then plus the materials of the rises.
    std::vector<Inflow> extra;
    std::string goods;
    const std::uint32_t rising =
        next_stage(m_world.houses(), m_buildings, c, below).full;  // ai-view: eigen: its own houses
    // Without a ledger rate (a good the class below does not use) the table's: the class's need for
    // the inhabitants the full houses hold once risen (marked t).
    const std::uint64_t risen = cls < m_buildings.resident_classes().size()
                                    ? std::uint64_t{rising} * m_buildings.resident_classes()[cls].max_per_house
                                    : 0;
    const std::vector<LuxuryCrop> crops = luxury_crops(p);
    if (!with.minutes.empty()) {
        const std::vector<std::uint8_t>& r = with.minutes.back().ratio;
        for (const std::uint8_t w : wares) {
            if (w >= r.size() || r[w] >= assets::kFullSupply) {
                continue;
            }
            const FlowTotals t = c.ledger.totals(w, horizon);
            Inflow in{w, 0, 1, horizon};
            if (t.minutes != 0 && t.of(GoodsFlow::Demand) > t.of(GoodsFlow::Residents)) {
                in.per_minute =
                    static_cast<std::int64_t>((t.of(GoodsFlow::Demand) - t.of(GoodsFlow::Residents)) / t.minutes);
            }
            const bool table = in.per_minute == 0;
            if (table) {
                in.per_minute = static_cast<std::int64_t>(Sheet::per_minute(risen * m_sheet.need_amount(cls, w)));
            }
            const auto crop = std::ranges::find_if(crops, [&](const LuxuryCrop& k) { return k.good == w; });
            goods += " " + std::to_string(w) + ":" + std::to_string(in.per_minute) + (table ? " t" : "");
            if (crop != crops.end()) {
                goods += " c" + colony_text(p, c, crop->field);
            }
            if (in.per_minute <= 0) {
                continue;
            }
            // At the own chain's cost where the player's chain makes more than it uses by this much
            // (marked o); else bought, since a new chain's buildings would belong in the bundle too.
            const FlowTotals own = goods_totals(m_world, GoodsScope{p.player, std::nullopt}, w, horizon);
            const std::uint64_t made = own.of(GoodsFlow::Produced) + own.of(GoodsFlow::Withheld);
            const std::uint64_t used = own.of(GoodsFlow::Residents) + own.of(GoodsFlow::Workshops) +
                                       own.of(GoodsFlow::Construction) + own.of(GoodsFlow::Military);
            const auto amount = static_cast<std::uint64_t>(in.per_minute);
            if (own.minutes != 0 && made > used && (made - used) / own.minutes >= amount) {
                commit.upkeep += static_cast<std::int64_t>(chain_cost(w) * static_cast<double>(amount));
                goods += " o";
            } else {
                commit.upkeep += market_cost(p, w, amount);
            }
            extra.push_back(in);
        }
    }
    const auto arm = [&](const char* name) {
        const CityProjection more = project_city(p, c, horizon, extra, {}, grants, true, below);
        const ActionValue mv = action_value(more, without, commit);
        std::int64_t used = 0;
        const std::int64_t mr = last_rate(p, more, without, commit.upkeep, &used);
        out += std::string(" ") + name + goods + " cost " + std::to_string(commit.cost) + " upkeep " +
               std::to_string(commit.upkeep) + " gold " + std::to_string(mv.gold.empty() ? 0 : mv.gold.back()) +
               " stock " + std::to_string(stock_value(p, more, without)) + " rate " + std::to_string(mr) +
               " of stock " + std::to_string(used) + stage_text(more, wares);
    };
    arm("goods");
    const assets::BuildingType* target = m_buildings.first_house(cls);
    if (target != nullptr) {
        for (const auto& [w, amount] : m_buildings.ware_costs(*target)) {
            const std::int64_t total = std::int64_t{amount} * rising;
            if (total <= 0) {
                continue;
            }
            extra.push_back({w, std::max<std::int64_t>(amount, total / horizon), 1, horizon});
            commit.cost += market_cost(p, w, static_cast<std::uint64_t>(total));
        }
        arm("materials");
    }
    return out;
}

std::string Engine::colony_text(const AiPlayer& p, const City& home, std::uint8_t crop) {
    // A raw-material colony of the crop for this city, as log_colony_rates values one: its gold at
    // the horizon and its cost.
    const std::optional<std::uint16_t> island = colony_island(p, home, crop);
    if (!island) {
        return " colony none";
    }
    CityPlan r;
    r.island = *island;
    r.land = free_land(*island, MapCell::kNoCity, &r.land_percent);
    if (!becomes_colony(p, nullptr, r.land, 0)) {
        return " colony settlement";
    }
    const RawColonyValue v = loaded_colony_value(p, home, crop, r);
    const std::uint32_t horizon = m_world.balance().ai_budget_horizon_minutes;
    const std::int64_t gold =
        v.value.gold.empty() ? 0 : v.value.gold[std::min<std::size_t>(horizon, v.value.gold.size() - 1)];
    return " colony " + std::to_string(gold) + "/" + std::to_string(v.cost);
}

double Engine::chain_cost(std::uint8_t w) const {
    // A chain of the table, cheapest producer first at each step; a raw material on the way back
    // to `w` (a loop the table does not have) counts as free.
    std::vector<std::uint8_t> on_way;
    const auto cost = [&](const auto& self, std::uint8_t ware) -> double {
        if (std::ranges::find(on_way, ware) != on_way.end()) {
            return 0;
        }
        on_way.push_back(ware);
        double best = 0;
        bool found = false;
        for (const Sheet::Producer& r : m_sheet.producers()) {
            if (r.ware != ware || r.output == 0) {
                continue;
            }
            double gold = r.running_cost;
            if (r.raw != 0) {
                gold += self(self, r.raw) * static_cast<double>(r.raw_use);
            }
            if (r.raw2 != 0) {
                gold += self(self, r.raw2) * static_cast<double>(r.raw2_use);
            }
            const double unit = gold / static_cast<double>(r.output);
            if (!found || unit < best) {
                best = unit;
                found = true;
            }
        }
        on_way.pop_back();
        return best;
    };
    return cost(cost, w);
}

std::int64_t Engine::replacement_cost(const AiPlayer& p, std::uint8_t w, std::uint64_t amount) const {
    const FlowTotals t =
        goods_totals(m_world, GoodsScope{p.player, std::nullopt}, w, m_world.balance().ai_budget_horizon_minutes);
    const std::uint64_t bought = t.of(GoodsFlow::Bought);
    const std::uint64_t made = t.of(GoodsFlow::Produced);
    if (bought + made == 0) {
        return static_cast<std::int64_t>(amount * base_price(w) / kTon);
    }
    const double paid = static_cast<double>(t.of(GoodsFlow::BoughtValue));
    const double unit = (paid + chain_cost(w) * static_cast<double>(made)) / static_cast<double>(bought + made);
    return static_cast<std::int64_t>(unit * static_cast<double>(amount));
}

std::int64_t Engine::last_rate(const AiPlayer& p, const CityProjection& with, const CityProjection& without,
                               std::int64_t upkeep, std::int64_t* stock, std::size_t back) const {
    // The mean a minute over the projection's last `back` minutes.
    const std::size_t n = std::min(with.minutes.size(), without.minutes.size());
    if (back == 0 || n <= back) {
        return 0;
    }
    const std::size_t last = n - 1;
    const std::size_t before = last - back;
    const auto gold = [&](const CityProjection& f, std::size_t m) {
        return f.minutes[m].taxes - f.running_cost + f.minutes[m].trade;
    };
    std::int64_t earned = 0;
    for (std::size_t m = before + 1; m <= last; ++m) {
        earned += gold(with, m) - gold(without, m) - upkeep;
    }
    std::int64_t rate = 0;
    const auto at = [](const CityProjection& f, std::size_t m, std::size_t w) {
        const std::vector<std::uint32_t>& s = f.minutes[m].stock;
        return std::int64_t{w < s.size() ? s[w] : 0};
    };
    const std::size_t wares = std::max(with.minutes[last].stock.size(), without.minutes[last].stock.size());
    for (std::size_t w = 0; w < wares; ++w) {
        const std::int64_t d =
            (at(with, last, w) - at(with, before, w)) - (at(without, last, w) - at(without, before, w));
        const auto ware = static_cast<std::uint8_t>(w);
        rate += d < 0 ? -replacement_cost(p, ware, static_cast<std::uint64_t>(-d))
                      : replacement_cost(p, ware, static_cast<std::uint64_t>(d));
    }
    const auto minutes = static_cast<std::int64_t>(back);
    if (stock != nullptr) {
        *stock += rate / minutes;
    }
    return (earned + rate) / minutes;
}

std::string Engine::priced_value(const AiPlayer& p, const City& c, std::span<const Inflow> extra,
                                 std::span<const Sheet::Producer* const> planned, std::span<const ServiceGrant> grants,
                                 const Commitment& commit, const CityProjection& with, const CityProjection& without,
                                 const City* source, std::span<const Inflow> taken) const {
    const std::uint32_t horizon = m_world.balance().ai_budget_horizon_minutes;
    std::int64_t stock = stock_value(p, with, without);
    std::int64_t market = stock_value(p, with, without, true);
    std::int64_t eaten = 0;
    std::int64_t rate = last_rate(p, with, without, commit.upkeep, &eaten);
    std::int64_t eaten_mean = 0;
    std::int64_t mean = last_rate(p, with, without, commit.upkeep, &eaten_mean, kTrackMinutes);
    // The game's minutes left where the scenario ends (0: it does not).
    const std::uint32_t limit = m_sim.rules().victory.time_limit_minutes;
    const auto played = static_cast<std::uint32_t>(now_ms() / kGoodsMinuteMs);
    const std::uint32_t left = limit == 0 ? 0 : std::max(limit, played) - played;
    const CityProjection with_kept = project_city(p, c, horizon, extra, planned, grants, false);
    const CityProjection without_kept = project_city(p, c, horizon, {}, {}, {}, false);
    ActionValue kept = action_value(with_kept, without_kept, commit);
    std::int64_t stock_kept = stock_value(p, with_kept, without_kept);
    if (source != nullptr) {
        const CityProjection gave = project_city(p, *source, horizon, taken);
        const CityProjection kept_all = project_city(p, *source, horizon);
        stock += stock_value(p, gave, kept_all);
        market += stock_value(p, gave, kept_all, true);
        rate += last_rate(p, gave, kept_all, 0, &eaten);
        mean += last_rate(p, gave, kept_all, 0, &eaten_mean, kTrackMinutes);
        const CityProjection from = project_city(p, *source, horizon, taken, {}, {}, false);
        const CityProjection from_without = project_city(p, *source, horizon, {}, {}, {}, false);
        kept = add_value(std::move(kept), action_value(from, from_without, Commitment{}));
        stock_kept += stock_value(p, from, from_without);
    }
    return " stock " + std::to_string(stock) + " fixed tax gold " +
           std::to_string(kept.gold.empty() ? 0 : kept.gold.back()) + " stock " + std::to_string(stock_kept) +
           " without tax " + std::to_string(without_kept.minutes.empty() ? 0 : without_kept.minutes.back().taxes) +
           " rate " + std::to_string(rate) + " of stock " + std::to_string(eaten) + " mean " + std::to_string(mean) +
           " of stock " + std::to_string(eaten_mean) + " left " + std::to_string(left) + " market " +
           std::to_string(market);
}

std::string Engine::without_path(const City& c, const CityProjection& without) const {
    std::string out = " without now";
    for (const std::uint32_t n : c.inhabitants) {
        out += " " + std::to_string(n);
    }
    out += " tax " + std::to_string(tax_income(c, m_buildings));
    if (!without.minutes.empty()) {
        const ProjectedMinute& last = without.minutes.back();
        out += " +" + std::to_string(without.minutes.size());
        for (const std::uint32_t n : last.inhabitants) {
            out += " " + std::to_string(n);
        }
        out += " tax " + std::to_string(last.taxes);
    }
    return out;
}

void Engine::log_value(const AiPlayer& p, const char* kind, const City& c, std::span<const Inflow> extra,
                       const Commitment& commit, const City* source, std::span<const Inflow> taken,
                       std::span<const Sheet::Producer* const> planned, const ColonyUpkeep* derived) const {
    if (!logging()) {
        return;
    }
    const std::uint32_t horizon = m_world.balance().ai_budget_horizon_minutes;
    const auto start = std::chrono::steady_clock::now();
    const CityProjection with = project_city(p, c, horizon, extra, planned);
    const CityProjection without = project_city(p, c, horizon);
    ActionValue v = action_value(with, without, commit);
    if (source != nullptr) {
        v = add_value(std::move(v), action_value(project_city(p, *source, horizon, taken),
                                                 project_city(p, *source, horizon), Commitment{}));
    }
    const auto us =
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
    std::string gold;
    for (std::uint32_t m = kTrackMinutes; m < v.gold.size(); m += kTrackMinutes) {
        gold += " +" + std::to_string(m) + " " + std::to_string(v.gold[m]);
    }
    std::string people;
    for (const std::int64_t n : v.people) {
        people += " " + std::to_string(n);
    }
    // The supply level of the action's first ware with and without it, where the action acts (P2.7).
    std::string ratio;
    const std::uint8_t ware = extra.empty() ? 0 : extra.front().ware;
    for (std::uint32_t m = kTrackMinutes; m <= with.minutes.size() && m <= without.minutes.size(); m += kTrackMinutes) {
        const auto at = [&](const CityProjection& f) {
            const std::vector<std::uint8_t>& r = f.minutes[m - 1].ratio;
            return unsigned{ware < r.size() ? r[ware] : 0U};
        };
        ratio += " +" + std::to_string(m) + " " + std::to_string(at(with)) + "/" + std::to_string(at(without));
    }
    // With the action, per class at each horizon: inhabitants/satisfaction, then the city's taxes
    // (the path from supply level to gold, beside track city's actual figures).
    std::string path;
    for (std::uint32_t m = kTrackMinutes; m <= with.minutes.size(); m += kTrackMinutes) {
        const ProjectedMinute& f = with.minutes[m - 1];
        path += " +" + std::to_string(m);
        for (std::size_t k = 0; k < f.inhabitants.size(); ++k) {
            path += " " + std::to_string(f.inhabitants[k]) + "/" +
                    std::to_string(k < f.satisfaction.size() ? f.satisfaction[k] : 0);
        }
        path += " tax " + std::to_string(f.taxes);
    }
    // P2.8: past the validated horizon, the action's last slope until it pays back, up to the game's
    // end where the scenario has one.
    std::uint32_t from = extra.empty() ? 1 : extra.front().from;
    for (const Inflow& in : extra) {
        from = std::min(from, in.from);
    }
    const std::uint32_t limit = m_sim.rules().victory.time_limit_minutes;
    const auto played = static_cast<std::uint32_t>(now_ms() / kGoodsMinuteMs);
    const std::optional<std::uint32_t> left =
        limit == 0 ? std::nullopt : std::optional<std::uint32_t>{std::max(limit, played) - played};
    const auto beyond_of = [&](const ActionValue& a) {
        const Extension e = extend_value(a, from, kTrackMinutes, left);
        return e.too_early ? std::string{"too early to extend"}
                           : "slope " + std::to_string(e.slope) + " payback " + std::to_string(e.payback);
    };
    const std::string beyond = beyond_of(v);
    // P2.8: a colony's value with the upkeep of its own planned buildings, beside the booked one.
    std::string own;
    if (derived != nullptr) {
        const ActionValue d = with_upkeep(v, commit.upkeep, *derived);
        own = " derived upkeep colony " + std::to_string(derived->colony) + " fields " +
              std::to_string(derived->fields) + " workers " + std::to_string(derived->workers) + " workshop " +
              std::to_string(derived->workshop) + " from " + std::to_string(derived->workshop_from) + " gold";
        for (std::uint32_t m = kTrackMinutes; m < d.gold.size(); m += kTrackMinutes) {
            own += " +" + std::to_string(m) + " " + std::to_string(d.gold[m]);
        }
        own += " payback " + std::to_string(d.payback) + " beyond " + beyond_of(d);
    }
    // P3.3: what both arms keep of the ware from the ledger (ships, Kontor buying) beside the action's
    // own rate a minute, and the "without" arm now and at its end.
    const auto kept = [&](const std::vector<std::int64_t>& r) { return ware < r.size() ? r[ware] : 0; };
    const std::string base = " base ships " + std::to_string(kept(without.ships)) + " bought " +
                             std::to_string(kept(without.bought)) + " run " +
                             std::to_string(extra.empty() ? 0 : extra.front().per_minute) + without_path(c, without) +
                             priced_value(p, c, extra, planned, {}, commit, with, without, source, taken);
    log(p,
        "value %s city %u/%u gold%s payback %u people%s ware %u ratio%s path%s us %lld beyond validated horizon "
        "%s%s%s",
        kind, unsigned{c.island}, unsigned{c.index}, gold.c_str(), v.payback, people.c_str(), unsigned{ware},
        ratio.c_str(), path.c_str(), static_cast<long long>(us), beyond.c_str(), own.c_str(), base.c_str());
}

Commitment Engine::logged_commitment(const AiPlayer& p, std::uint8_t crop) const {
    const std::vector<BudgetCache> budgets = m_budgets;
    const Census census = m_census;
    const std::vector<OverviewCache> overviews = m_overviews;
    const Commitment c = colony_commitment(p, crop);
    m_budgets = budgets;
    m_census = census;
    m_overviews = overviews;
    return c;
}

// ---------------------------------------------------------------------------------------------
// Scheduler

void Engine::reset() {
    m_state.players.clear();
    m_overviews.clear();
    m_budgets.clear();
    for (std::size_t i = 0; i < m_world.players().size(); ++i) {
        const Player& pl = m_world.players()[i];
        if ((pl.role != PlayerRole::Computer && m_world.behaviour(pl) != FactionBehaviour::Pirates) ||
            m_world.faction(pl).scripted) {
            continue;  // a scripted faction's players are its scripts' (Faction::scripted)
        }
        AiPlayer p;
        p.player = static_cast<PlayerId>(i);
        p.pirates = m_world.behaviour(pl) == FactionBehaviour::Pirates;
        init_player(p);
        m_state.players.push_back(std::move(p));
    }
    m_state.islands.assign(m_world.islands().size(), IslandWatch{});
    for (IslandWatch& w : m_state.islands) {
        w.next_ms = now_ms() + 1000ULL * rng().below(16);
    }
    m_state.island_cursor = 0;
    m_state.max_score = 0;
    m_state.sightings.clear();
    m_state.initialised = true;
}

void Engine::adopt_new_computers() {
    // A slot the computer did not play before (a person's seat in a game saved after the host
    // left): it takes the slot on from what it finds there, as after loading a game of the original.
    for (std::size_t i = 0; i < m_world.players().size(); ++i) {
        if (m_world.players()[i].role != PlayerRole::Computer) {
            continue;
        }
        const auto id = static_cast<PlayerId>(i);
        if (std::any_of(m_state.players.begin(), m_state.players.end(),
                        [id](const AiPlayer& p) { return p.player == id && !p.pirates; })) {
            continue;
        }
        AiPlayer p;
        p.player = id;
        init_player(p);
        m_state.players.push_back(std::move(p));
    }
}

bool Engine::accepts(const State& state) const {
    // A save or snapshot is input like any other: a crafted one must not make a step index outside
    // a list (a negative road segment crashed the first step) or make a computer act twice a tick.
    constexpr std::int32_t kMaxSpan = 1 << 16;  // far beyond any road or distance on a 4096 map
    std::vector<bool> seen(m_world.players().size(), false);
    for (const AiPlayer& p : state.players) {
        if (p.player >= seen.size() || seen[p.player]) {
            return false;
        }
        seen[p.player] = true;
        if (p.stack.size() > kMaxStack) {
            return false;
        }
        for (std::size_t i = 0; i < p.stack.size(); ++i) {
            const std::uint8_t task = p.stack[i];
            if (task < kSettleArea || task > kOwnPublicLast ||
                std::find(p.stack.begin(), p.stack.begin() + static_cast<std::ptrdiff_t>(i), task) !=
                    p.stack.begin() + static_cast<std::ptrdiff_t>(i)) {
                return false;
            }
        }
        const Search& s = p.search;
        const bool own_public = s.slot > kOwnPublicSlot - kMaxOwnPublic && s.slot <= kOwnPublicSlot;
        if (s.segment < 0 || (s.slot >= kSlots + m_package_needs.size() && !own_public) || s.remaining < -kMaxSpan ||
            s.remaining > kMaxSpan || s.extra < -kMaxSpan || s.extra > kMaxSpan || s.target_x < -1 ||
            s.target_x > kMaxSpan || s.target_y < -1 || s.target_y > kMaxSpan || s.move_x < -1 || s.move_x > kMaxSpan ||
            s.move_y < -1 || s.move_y > kMaxSpan) {
            return false;
        }
        for (const CityPlan& r : p.plans) {
            if (r.move_x < -1 || r.move_x > kMaxSpan || r.move_y < -1 || r.move_y > kMaxSpan) {
                return false;
            }
        }
        const Strategy& st = p.strategy;
        if (st.character > character::kCount || st.goal > goal::kLand || st.stances.size() > seen.size() ||
            std::any_of(st.stances.begin(), st.stances.end(), [](std::uint8_t x) { return x > stance::kHostile; }) ||
            (st.war_target != kNoPlayer && (st.war_target >= seen.size() || st.war_target == p.player)) ||
            std::ranges::any_of(st.help_asks, [&](const auto& h) {
                return h.first / kHelpKey >= seen.size() || h.first % kHelpKey >= seen.size();
            })) {
            return false;
        }
    }
    return true;
}

void Engine::tick(std::uint32_t dt_ms) {
    if (!m_state.initialised) {
        reset();
    }
    adopt_new_computers();
    if (m_state.islands.size() != m_world.islands().size()) {
        m_state.islands.resize(m_world.islands().size());
    }
    const auto dt = static_cast<std::int32_t>(dt_ms);
    m_census.valid = false;
    m_budgets.clear();  // gold_budget's flows are worked out anew in each step
    m_in_tick = true;
    struct Leave {
        Engine& e;
        ~Leave() {
            e.m_in_tick = false;
            e.m_census.valid = false;
        }
    } leave{*this};
    island_controller();
    if (rivals() && !sees_all()) {
        watch_fights();
    }
    if (logging() && rivals()) {
        log_supply();
        watch_landings();
    }
    const bool computers_play =
        m_sim.rules().computers_play((m_world.game_settings().flags & World::GameSettings::kNoComputers) != 0);
    for (AiPlayer& p : m_state.players) {
        const Player* pl = m_world.player(p.player);
        if (pl == nullptr || !pl->active()) {
            continue;  // defeated players do nothing (controller 9)
        }
        if (p.pirates) {
            if (m_world.behaviour(*pl) != FactionBehaviour::Pirates) {
                continue;
            }
            // The pirates take one step every 10 s.
            p.t_main -= dt;
            if (p.t_main <= 0) {
                p.t_main = kPirateStepMs;
                pirate_step(p);
            }
            continue;
        }
        if (pl->role != PlayerRole::Computer) {
            continue;  // the slot was taken over by a human
        }
        if (!computers_play) {
            continue;  // switched off: the original skips its whole AI tick
        }
        // A measurement's delay (delay_first_step), once per computer before its first step.
        if (m_delay_steps != 0) {
            if (m_delayed.size() <= p.player) {
                m_delayed.resize(std::size_t{p.player} + 1, false);
            }
            if (!m_delayed[p.player]) {
                m_delayed[p.player] = true;
                p.t_main += static_cast<std::int32_t>(m_delay_steps) * kStepMs;
                p.t_10s += static_cast<std::int32_t>(m_delay_steps) * kStepMs;
            }
        }
        // Each computer steps every 50 ms of game time. The original lets only one slot act per
        // simulation slice, so its pace followed the frame rate and the number of computers (S-095).
        p.t_main -= dt;
        if (p.t_main <= 0) {
            step(p);
            p.t_main = std::max(p.t_main + kStepMs, -kStepMs);
        }
        if (p.t_6s >= 0) {
            p.t_6s -= dt;
        }
        if (p.t_10s >= 0) {
            p.t_10s -= dt;
        }
        if (p.has_plan && p.t_6s < 0) {
            if (!tutorial()) {  // the tutorial's computers neither buy peace nor recruit
                buy_pirate_peace(p);
                recruit(p);
            }
            p.t_6s = 6'000;  // absolute: the period is 6 s plus the wait
        }
        if (p.has_plan && p.t_10s < 0) {
            logistics(p);  // additive: the 10-s phase is kept
            p.t_10s += 10'000;
        }
        // A treaty that changed is answered at once, as in the original.
        const std::size_t players = m_world.players().size();
        p.seen_treaties.resize(players, 0xFF);
        for (std::size_t b = 0; b < players; ++b) {
            const Relation& rel = m_world.diplomacy().relation(p.player, static_cast<PlayerId>(b));
            const auto now = static_cast<std::uint8_t>(static_cast<std::uint8_t>(rel.peace) << 4 |
                                                       static_cast<std::uint8_t>(rel.trade));
            if (p.seen_treaties[b] != now) {
                p.diplomacy_due = p.diplomacy_due || p.seen_treaties[b] != 0xFF;
                p.seen_treaties[b] = now;
            }
        }
        p.diplomacy_ms += dt_ms;
        if (p.diplomacy_ms >= kDiplomacyMs || p.diplomacy_due) {
            p.diplomacy_ms = 0;
            p.diplomacy_due = false;
            diplomacy(p);
            check_city_loss(p);
        }
        if (rivals() && !p.pirates && p.has_plan && now_ms() >= p.strategy.next_ms) {
            plan_strategy(p);
        }
        if (logging() && p.has_plan) {
            report(p);
        }
        track(p);
    }
}

bool Engine::directs(std::uint32_t ship) const {
    for (const AiPlayer& p : m_state.players) {
        if (p.settle.active && p.settle.ship == ship) {
            return true;
        }
    }
    return false;
}

void Engine::step(AiPlayer& p) {
    const std::uint8_t id = top(p);
    run_task(p);
    if (id != kRoot && !p.pirates) {
        target_scan(p);  // one foreign city after every step
    }
    m_state.max_score = std::max(m_state.max_score, p.score);
}

void Engine::run_task(AiPlayer& p) {
    const std::uint8_t id = top(p);
    if (tutorial() && !p.pirates) {
        // The tutorial (TIMERS +0xA5): no city check or maintenance, no root task, so
        // no development; task 5 only tops up the money. Other tasks of a loaded
        // stack run out as usual.
        if (id == kRoot) {
            return;
        }
        if (id == kDevelop) {
            pop(p);
            tutorial_money(p);
            return;
        }
    } else if (id > kSettleLand) {
        if (!city_valid(p, true)) {
            return;
        }
        if (!p.pirates) {
            sweep(p);
        }
    }
    switch (id) {
        case kRoot:
            root(p);
            return;
        case kSettleArea:
            task_settle_area(p);
            break;
        case kSettleSite:
            task_settle_site(p);
            break;
        case kSettleLand:
            task_settle_land(p);
            break;
        case kDevelop:
            if (p.pirates) {
                pirate_develop(p);
            } else {
                task_develop(p);
            }
            break;
        case kRoads:
            task_roads(p);
            break;
        case kLayout:
            task_layout(p);
            break;
        case kSurvey:
            task_survey(p);
            break;
        case kAbandon:
            task_abandon(p);
            break;
        case kKontorUpgrade:
            task_kontor_upgrade(p);
            break;
        case kPaving:
            task_paving(p);
            break;
        case kTowers:
            task_towers(p);
            break;
        case kClaimLand:
            task_claim_land(p);
            break;
        case kPirateHouses:
            if (p.pirates) {
                task_pirate_houses(p);
            } else {
                pop(p);
            }
            break;
        default:
            if ((id >= kWoodcutter && id <= kDenkmal) || (id >= kOwnPublicFirst && id <= kOwnPublicLast)) {
                task_building(p, id);
            } else {
                pop(p);  // unknown ids never stay on the stack
            }
            break;
    }
}

// ---------------------------------------------------------------------------------------------
// Task stack

std::uint8_t Engine::top(const AiPlayer& p) const {
    return p.stack.empty() ? std::uint8_t{kRoot} : p.stack.back();
}

void Engine::pop(AiPlayer& p) {
    if (!p.stack.empty()) {
        p.stack.pop_back();
    }
}

void Engine::clear_stack(AiPlayer& p) {
    p.stack.clear();
}

bool Engine::push(AiPlayer& p, std::uint8_t task, bool force) {
    if (p.stack.size() >= kMaxStack) {
        return false;
    }
    if (!force && p.budget <= 0) {
        return false;
    }
    if (std::find(p.stack.begin(), p.stack.end(), task) != p.stack.end()) {
        return false;
    }
    p.stack.push_back(task);
    if (!force) {
        --p.budget;
    }
    return true;
}

bool Engine::city_valid(AiPlayer& p, bool clear) {
    const City* c = p.has_city ? city(p.island, p.city) : nullptr;
    if (c != nullptr && c->owner == p.player) {
        return true;
    }
    if (clear) {
        // Open1602 gives back what a dropped building plan had taken (the original loses it).
        refund(p);
        clear_stack(p);
        p.has_city = false;
        p.budget = 0;
    }
    return false;
}

void Engine::check_city_loss(AiPlayer& p) {
    // Fewer cities than at the last init -> start over.
    if (view(p).own_city_count() < p.cities) {
        init_player(p);
    }
}

bool Engine::classic() const {
    return m_sim.rules().bugs.classic_ai;
}

bool Engine::rivals() const {
    return !classic();
}

bool Engine::gifts() const {
    return classic();
}

// ---------------------------------------------------------------------------------------------
// Root task

void Engine::root(AiPlayer& p) {
    if (p.settle.active) {
        if (p.settle.sailing) {
            // The ship is on its way. The original keeps task 4 on the stack meanwhile, so all its
            // cities wait, S-097; Open1602 lets them develop and lands when the ship stops.
            const Ship* ship = settle_ship(p);
            if (ship == nullptr) {
                end_settlement(p);
            } else if (ship->target.empty() && ship->motion.phase != ShipMotion::Phase::Run &&
                       ship->motion.phase != ShipMotion::Phase::Turn) {
                push(p, kSettleLand, true);
                return;
            } else if (classic()) {
                return;
            }
        } else {
            pick_island(p);
            if (!p.stack.empty()) {
                return;  // an island to look at
            }
            if (p.settle.failed) {
                if (rivals()) {
                    return_colony_cargo(p);
                }
                p.settle.ship = 0;
                p.settle.previous_crop = p.settle.crop;
                p.settle.crop = 0;
                p.settle.active = false;
            } else if (!p.has_city) {
                return;
            }
        }
    }
    if (now_ms() - p.init_ms > kReinitMs) {
        init_player(p);
    }
    if (p.has_city && p.budget > 0) {
        push(p, kDevelop, false);
        return;
    }
    // Round robin over the cities of the world: the next city of this owner.
    const auto& cities = m_world.cities();
    bool selected = false;
    for (std::size_t n = 0; n < cities.size(); ++n) {
        p.city_cursor = static_cast<std::uint32_t>((p.city_cursor + 1) % cities.size());
        const City& c = cities[p.city_cursor];
        if (c.owner == p.player) {
            p.has_city = true;
            p.island = c.island;
            p.city = c.index;
            selected = true;
            break;
        }
    }
    if (selected) {
        CityPlan& r = plan_of(p, p.island, p.city);
        p.has_plan = true;
        p.budget = p.cities < 3 ? kBudgetFew : kBudgetMany;
        if ((r.flags & city_flag::kAbandon) != 0) {
            push(p, kAbandon, false);
            return;
        }
        p.skip_layout = false;
        r.flags &= ~city_flag::kSurveyed;
        kontor_restore(p);
    } else {
        p.has_city = false;
    }
    if (!p.has_city) {
        const std::vector<Ship*> ships = own_ships(p);
        if (ships.empty()) {
            // Retired by the players' check every 5 s (Simulation::players_tick).
            return;
        }
        if (p.settle.active) {
            return;  // the ship is under way
        }
        if (!p.settle.failed) {
            // Colonise: the island cursor starts at a random island of the first sixteen (the
            // original takes the clock, GetTickCount() & 15, S-095).
            p.settle.cursor = static_cast<std::uint16_t>(rng().below(16));
            p.settle.need = p.pirates ? 150 : kColonyNeed;
            p.settle.floor = kColonyFloor;
            p.settle.crop = p.pirates ? 0 : first_crop(m_world.balance().computer_orders, p.player);
            p.settle.active = true;
            if (const auto first = first_island_choice(p)) {
                // Open1602: the island the scenario chose for its first city is looked at first.
                p.settle.island = *first;
                log(p, "first island %u, as the scenario chose", unsigned{*first});
                push(p, kSettleArea, true);
            } else {
                pick_island(p);
            }
        }
        // A computer whose search failed for good gives its ship to the pirates (ship op 5 value 5)
        // and leaves the game with the players' next check. Open1602 kept it until 2026-10-28.
        if (p.settle.failed && m_world.first_of(FactionBehaviour::Pirates) != kNoPlayer) {
            for (const Ship* ship : ships) {
                ShipCommand give;
                give.player = p.player;
                give.ship = ship->id;
                give.op = ShipCommand::Op::ToPirates;
                execute(give);
                log(p, "no island for a city: ship %u goes to the pirates", ship->id);
            }
        }
        return;
    }
    if (push(p, kDevelop, false)) {
        const CityPlan* r = current_plan(p);
        if (r != nullptr && (r->flags & city_flag::kSurveyed) == 0) {
            push(p, kSurvey, true);
        }
        if (!p.skip_layout) {
            push(p, kLayout, true);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// (Re)initialisation

void Engine::init_player(AiPlayer& p) {
    refund(p);
    const PlayerId id = p.player;
    const bool pirates = p.pirates;
    // The jobs of the ships stay: the original keeps them on the ships themselves,
    // which its re-initialisation does not touch.
    std::vector<ShipNote> jobs = std::move(p.ships);
    // Open1602: improved computers keep where their cities stand. The original starts every city
    // at stage 0 again each hour; a main city then walks the founding stages anew and may stand
    // still at the settlers for hours. Only the failed site searches are forgotten.
    std::vector<CityPlan> kept;
    const std::uint8_t max_stage = p.max_stage;
    const std::uint8_t score = p.score;
    const std::uint64_t fleet_ms = p.fleet_ms;
    const std::int32_t fleet_target = p.fleet_target;
    std::vector<std::pair<std::uint16_t, std::uint64_t>> left = std::move(p.left_islands);
    Strategy strategy = std::move(p.strategy);  // its character, goal and war plan stay
    if (!classic()) {
        kept = std::move(p.plans);
    }
    p = AiPlayer{};
    p.player = id;
    p.pirates = pirates;
    p.ships = std::move(jobs);
    forget_ships(p);
    take_original_jobs(p);
    p.settle.need = pirates ? 150 : kColonyNeed;
    p.settle.floor = kColonyFloor;
    // The 6-s, 10-s and 30-s work of the computers spread over their periods by slot, so that
    // they do not all recruit, fetch and talk in one tick (TB-14).
    const auto slots = static_cast<std::int64_t>(std::max<std::size_t>(1, m_world.players().size()));
    const auto spread = [&](std::int64_t period) { return static_cast<std::int32_t>(period * (id % slots) / slots); };
    p.t_6s = 3000 + spread(6000);
    p.t_main = static_cast<std::int32_t>(rng().below(4096));
    p.t_10s = 20000 + spread(10'000);
    p.diplomacy_ms = static_cast<std::uint32_t>(spread(kDiplomacyMs));
    p.init_ms = now_ms();
    p.refresh_ms = now_ms();
    p.previous_mood.assign(m_world.players().size(), 0);
    for (std::size_t b = 0; b < m_world.players().size(); ++b) {
        p.previous_mood[b] = m_world.diplomacy().mood(m_world, id, static_cast<PlayerId>(b), 0, now_ms());
    }
    for (const City& c : m_world.cities()) {
        if (c.owner != id) {
            continue;
        }
        ++p.cities;
        CityPlan& r = plan_of(p, c.island, c.index);
        for (const CityPlan& k : kept) {
            if (k.island == c.island && k.city == c.index) {
                r.stage = k.stage;
                r.stage_ms = k.stage_ms;
                r.flags = k.flags & city_flag::kAbandon;
                r.move_x = k.move_x;
                r.move_y = k.move_y;
            }
        }
        r.land = free_land(c.island, c.index, &r.land_percent);
    }
    if (!classic()) {
        p.max_stage = max_stage;
        p.score = score;
        p.fleet_ms = fleet_ms;
        p.fleet_target = fleet_target;
        p.left_islands = std::move(left);
        p.strategy = std::move(strategy);
    }
    choose_home(p);
    const std::size_t ships = own_ships(p).size();
    p.ships_per_city = p.cities < 2 ? 1 : static_cast<std::int32_t>(ships / p.cities + 1);
    if (pirates) {
        p.t_main = ships == 0 && p.cities == 0 ? 360'000 : 10'000;
        p.t_6s = 120'000;
    }
}

void Engine::city_founded(std::uint16_t island, std::uint8_t index) {
    // On event 0x0E: a computer with a city on the island, at peace
    // with the founder, whose home city lies on another island and whose city here has fewer than
    // 10 inhabitants ((city, 0, 10) == 0) takes it ill (event 5).
    const City* founded = city(island, index);
    if (founded == nullptr) {
        return;
    }
    const PlayerId founder = founded->owner;
    for (AiPlayer& p : m_state.players) {
        // A city stands on an island a war freed: it is no longer its gain (freed_island).
        std::erase(p.strategy.freed_islands, island);
    }
    for (AiPlayer& p : m_state.players) {
        if (p.pirates || p.player == founder || !p.home_valid || p.home_island == island) {
            continue;
        }
        if (m_world.diplomacy().relation(p.player, founder).peace != Treaty::Signed) {
            continue;
        }
        // Open1602: an ally shares the islands.
        if (m_world.diplomacy().allied(p.player, founder)) {
            continue;
        }
        for (const City& c : m_world.cities()) {
            if (c.owner == p.player && c.island == island && population(c) < 10) {
                m_world.diplomacy().add_event(p.player, founder, DiplomacyEventType::Settled, now_ms());
                log(p, "%u founded a city next to ours on island %u", founder, island);
                break;
            }
        }
    }
}

void Engine::land_freed(std::uint16_t island) {
    // Open1602: the original learns of new land only at its hourly new start or after a long new
    // road; until then a site search that failed six times stays given up. The cities on the
    // island forget their failures, so a deposit or field that lay on the lost city's land is
    // looked for at their next turn.
    if (classic()) {
        return;
    }
    for (AiPlayer& p : m_state.players) {
        if (p.pirates) {
            continue;
        }
        // Open1602 (Merlin, 2026-11-24): an island freed while the computer's soldiers fought
        // there is its war's gain; it may settle it above its city limit (beyond_limit).
        if (rivals() &&
            std::ranges::any_of(
                m_world.soldiers(),
                [&](const Soldier& u) { return u.owner == p.player && u.island == island && !u.away(); }) &&
            std::ranges::find(p.strategy.freed_islands, island) == p.strategy.freed_islands.end()) {
            p.strategy.freed_islands.push_back(island);
            log(p, "its war freed island %u", island);
        }
        for (CityPlan& r : p.plans) {
            if (r.island != island) {
                continue;
            }
            for (SlotState& s : r.slots) {
                s.attempts = 0;
                s.fail_level = 0;
            }
            r.flags &= ~city_flag::kMarket;
            log(p, "land freed on island %u: city %u searches its sites anew", island, r.city);
        }
    }
}

void Engine::help_asked(PlayerId asker, PlayerId ally, PlayerId enemy) {
    // Open1602 (P1.8): the ally's message is how a player learns of its ally's war.
    if (!rivals()) {
        return;
    }
    for (AiPlayer& p : m_state.players) {
        if (p.player == ally && !p.pirates) {
            p.strategy.help_asks.emplace_back(std::uint32_t{asker} * kHelpKey + enemy, now_ms());
            log(p, "its ally %u asks for help against player %u", asker, enemy);
        }
    }
}

void Engine::founding_query(PlayerId asker, std::uint16_t island) {
    // As in the original: the computer of the first city on the island (its city
    // slots in order, player kind 0x0C) answers, at peace with the asker and on any but a large
    // island. Its home city there: a protest under threat of war (0x49); elsewhere it tolerates a
    // young colony (fewer than 10 inhabitants) once its cities reached the merchants' stages
    // (0x4B), otherwise not (0x4A).
    if (island >= m_world.islands().size() || m_world.islands()[island].header.template_size > 3) {
        return;
    }
    const City* first = nullptr;
    for (const City& c : m_world.cities()) {
        const Player* owner = m_world.player(c.owner);
        if (c.island == island && owner != nullptr && owner->role == PlayerRole::Computer &&
            (first == nullptr || c.index < first->index)) {
            first = &c;
        }
    }
    if (first == nullptr || first->owner == asker ||
        m_world.diplomacy().relation(first->owner, asker).peace != Treaty::Signed) {
        return;
    }
    const auto it = std::find_if(m_state.players.begin(), m_state.players.end(),
                                 [&](const AiPlayer& p) { return p.player == first->owner; });
    if (it == m_state.players.end()) {
        return;
    }
    DiplomacyNotice answer;
    answer.to = asker;
    answer.from = first->owner;
    answer.island = island;
    answer.city = first->index;
    if (!it->home_valid || it->home_island == island) {
        answer.kind = DiplomacyNotice::Kind::FoundingProtest;
    } else if (it->max_stage > 0x28 && population(*first) < 10) {
        answer.kind = DiplomacyNotice::Kind::FoundingTolerated;
    } else {
        answer.kind = DiplomacyNotice::Kind::FoundingRefused;
    }
    log(*it, "%u asks to found a city on island %u: answer %u", asker, island, static_cast<unsigned>(answer.kind));
    m_world.diplomacy().notify(answer);
}

void Engine::take_original_jobs(AiPlayer& p) {
    // An original savegame keeps the jobs on its ships (SHIP4 +0x24 mission, +0x3E parameter,
    // counter). Taken over: missions with a city (1 fetch troops, 2 go home, 5 and 6 attack,
    // parameter island number * 32 + city), and with mission 0 a patrol (a looping route round the
    // island in the parameter) or a cooldown. The rest starts over.
    for (Ship& s : m_world.ships()) {
        if (s.owner != p.player || !s.original_job) {
            continue;
        }
        const Ship::OriginalJob job = *s.original_job;
        s.original_job.reset();
        ShipNote& n = note(p, s.id);
        const auto island = m_world.island_index(job.param / 32U);
        switch (job.mission) {
            case 1:
            case 2:
            case 5:
            case 6:
                if (island) {
                    n.mission = static_cast<std::uint8_t>(job.mission);
                    n.param = std::uint32_t{*island} << 8 | (job.param % 32U);
                    n.counter = job.counter;
                }
                break;
            case 0:
                if (const auto patrol = m_world.island_index(job.param); patrol && s.route.active && !s.route.one_way) {
                    n.patrol = true;
                    n.patrol_island = *patrol;
                    n.counter = job.counter;
                } else {
                    n.cooldown = static_cast<std::uint8_t>(std::min<std::uint32_t>(job.param, 255));
                }
                break;
            default:
                break;
        }
    }
}

void Engine::choose_home(AiPlayer& p) {
    // The last city with at least 10 inhabitants of class 2 or higher, unless a later one has more
    // free land.
    // Open1602: an improved computer counts only cities where kHomePeople live, while it has one:
    // a new colony with much free land became the home while nobody lived there yet, the home
    // city's food runs went to the empty Kontor, 1381 t in one game, and the capital starved.
    constexpr std::uint32_t kHomePeople = 50;
    const auto& cities = m_world.cities();
    const bool peopled = rivals() && !p.pirates && std::ranges::any_of(cities, [&](const City& c) {
                             return c.owner == p.player && population(c) >= kHomePeople;
                         });
    std::uint32_t best = 0;
    std::optional<std::size_t> home;
    for (std::size_t i = 0; i < cities.size(); ++i) {
        const City& c = cities[i];
        if (c.owner != p.player || (peopled && population(c) < kHomePeople)) {
            continue;
        }
        const CityPlan& r = plan_of(p, c.island, c.index);
        if (has_population(c, 2, 10) || r.land > best) {
            home = i;
            best = r.land;
        }
    }
    p.home_valid = home.has_value();
    if (home) {
        p.home_island = cities[*home].island;
        p.home_city = cities[*home].index;
        p.city_cursor = static_cast<std::uint32_t>(*home == 0 ? cities.size() - 1 : *home - 1);
    }
}

Engine::SiteTally& Engine::site_tally(const AiPlayer& p) {
    if (m_site_tally.size() <= p.player) {
        m_site_tally.resize(std::size_t{p.player} + 1);
    }
    return m_site_tally[p.player];
}

void Engine::tally_site(const AiPlayer& p, bool road, bool market, std::int32_t score) {
    if (!logging()) {
        return;
    }
    SiteTally& t = site_tally(p);
    ++t.sites;
    t.road += road ? 1 : 0;
    t.market += market ? 1 : 0;
    if (road && market) {
        ++t.both;
        t.best = std::max(t.best, score);
    }
}

void Engine::log_no_site(const AiPlayer& p, std::uint32_t building) {
    if (!logging()) {
        return;
    }
    const SiteTally& t = site_tally(p);
    log(p, "city %u/%u: no site for building %u: %d free sites, %d by a road, %d in market reach, %d both, best %d",
        p.island, p.city, building, t.sites, t.road, t.market, t.both, t.both != 0 ? t.best : 0);
}

void Engine::report(AiPlayer& p) {
    // Every half hour of game time, for the log: what each city has and why it may stand still.
    constexpr std::uint64_t kReportMs = 30ULL * 60 * 1000;
    if (m_report_ms.size() <= p.player) {
        m_report_ms.resize(std::size_t{p.player} + 1, 0);
    }
    if (now_ms() < m_report_ms[p.player]) {
        return;
    }
    m_report_ms[p.player] = now_ms() + kReportMs;
    const std::int32_t need = p.player < m_last_need.size() ? m_last_need[p.player] : -1;
    log(p, "report: gold %d, civil %d, net %d, earned %d, stage %u, last need kind %d slot %d", player(p).money,
        civil_income(p), net_income(p), earned_income(p), unsigned{p.max_stage}, need < 0 ? -1 : need >> 8,
        need < 0 ? -1 : need & 0xFF);
    const std::vector<std::int32_t> costs = running_costs(m_world, m_buildings);
    for (const CityPlan& r : p.plans) {
        const City* c = city(r.island, r.city);
        if (c == nullptr || c->owner != p.player) {
            continue;
        }
        std::array<std::uint32_t, 5> classes{};
        std::uint32_t houses = 0;
        for (const House& h : m_world.houses()) {
            if (h.island == c->island && h.city == c->index) {
                ++houses;
                ++classes[std::min<std::size_t>(h.resident_class, classes.size() - 1)];
            }
        }
        const SlotState& hs = r.slots[kSlotHouses];
        const SlotState& ms = r.slots[kSlotMarket];
        log(p,
            "report city %u/%u: stage %u, people %u, houses %u (%u/%u/%u/%u/%u), land %u, grown16 %u, wanted %u, "
            "house slot %u/%u/%u, market %u/%u/%u flag %d, food %u t short %d",
            r.island, r.city, unsigned{r.stage}, population(*c), houses, classes[0], classes[1], classes[2], classes[3],
            classes[4], r.land, grown(r, 16), houses_wanted(*c, r, houses, rivals() && c == home_city(p)),
            unsigned{hs.count}, unsigned{hs.attempts}, unsigned{hs.fail_level}, unsigned{ms.count},
            unsigned{ms.attempts}, unsigned{ms.fail_level}, (r.flags & city_flag::kMarket) != 0 ? 1 : 0,
            c->stock(m_buildings.food_ware()) / kTon, food_short(*c) ? 1 : 0);
        // Where its gold comes from and goes, and what its people lack.
        std::size_t index = 0;
        while (index < m_world.cities().size() && &m_world.cities()[index] != c) {
            ++index;
        }
        const std::int32_t cost = index < costs.size() ? costs[index] : 0;
        const auto at = [](const std::vector<std::uint8_t>& v, std::size_t k) {
            return k < v.size() ? unsigned{v[k]} : 0U;
        };
        const std::uint8_t food = m_buildings.food_ware();
        log(p,
            "report goods %u/%u: tax %d, costs %d, food %u/%u (1/32 t a min), food makers %u/%u/%u, stock t: cloth %u "
            "alcohol %u tobacco %u spices %u cocoa %u clothes %u jewellery %u, content %u/%u/%u/%u/%u, "
            "tax rate %u/%u/%u/%u/%u, food ahead %d, supplies growth %d (used up: ware %u), goods lacking %d, yard "
            "savings %lld, all cities short (1/32 t a min): alcohol %u cloth %u",
            r.island, r.city, tax_income(*c, m_buildings), cost, supply(*c, food), demand(*c, food),
            unsigned{r.slots[kSlotFisher].count}, unsigned{r.slots[kSlotButcher].count},
            unsigned{r.slots[kSlotBakery].count}, c->stock(ware::kCloth) / kTon, c->stock(ware::kAlcohol) / kTon,
            c->stock(ware::kTobaccoGoods) / kTon, c->stock(ware::kSpices) / kTon, c->stock(ware::kCocoa) / kTon,
            c->stock(ware::kClothes) / kTon, c->stock(ware::kJewellery) / kTon, at(c->satisfaction, 0),
            at(c->satisfaction, 1), at(c->satisfaction, 2), at(c->satisfaction, 3), at(c->satisfaction, 4),
            at(c->tax_rate, 0), at(c->tax_rate, 1), at(c->tax_rate, 2), at(c->tax_rate, 3), at(c->tax_rate, 4),
            food_ahead(*c) ? 1 : 0, supplies_growth(*c) ? 1 : 0, unsigned{lacking_ware(*c, true)},
            goods_lacking(*c) ? 1 : 0, static_cast<long long>(yard_savings(p)),
            critical_short(p.player, ware::kAlcohol), critical_short(p.player, ware::kCloth));
    }
}

void Engine::log_supply() {
    // At each coarse sample of a city's goods statistics, what an improved rival's own ships
    // brought it in that time, by ware, beside what its people ask for and its producers make:
    // whether a colony's crop reaches the cities that lack it (only the log).
    const auto& cities = m_world.cities();
    m_supply_logged.resize(cities.size(), 0);
    for (const AiPlayer& p : m_state.players) {
        if (p.pirates) {
            continue;
        }
        for (std::size_t i = 0; i < cities.size(); ++i) {
            const City& c = cities[i];
            const std::uint32_t closed = c.ledger.minutes_closed();
            if (c.owner != p.player || closed == 0 || closed % GoodsLedger::kQuarterMinutes != 0 ||
                m_supply_logged[i] == closed) {
                continue;
            }
            m_supply_logged[i] = closed;
            for (const std::uint8_t w : m_world.goods().trade_wares()) {
                const std::uint64_t in = c.ledger.totals(w, GoodsLedger::kQuarterMinutes).of(GoodsFlow::ShippedIn);
                if (in != 0) {
                    log(p, "supply: city %u/%u ware %u shipped in %llu (demand %u, supply %u, stock %u)",
                        unsigned{c.island}, unsigned{c.index}, unsigned{w}, static_cast<unsigned long long>(in),
                        demand(c, w), supply(c, w), c.stock(w));
                }
            }
        }
    }
}

}  // namespace ai

// ---------------------------------------------------------------------------------------------
// ComputerPlayers

ComputerPlayers::ComputerPlayers(Simulation& simulation)
    : m_state(std::make_unique<ai::State>()), m_engine(std::make_unique<ai::Engine>(simulation, *m_state)) {}

ComputerPlayers::~ComputerPlayers() = default;

void ComputerPlayers::tick(std::uint32_t dt_ms) {
    m_engine->tick(dt_ms);
}

void ComputerPlayers::reset() {
    m_engine->reset();
}

void ComputerPlayers::delay_first_step(std::uint32_t steps) {
    m_engine->delay_first_step(steps);
}

void ComputerPlayers::forbid_raw_colonies(bool on) {
    m_engine->forbid_raw_colonies(on);
}

std::uint16_t ComputerPlayers::max_state_version() noexcept {
    return static_cast<std::uint16_t>(ai::kStateVersion);
}

std::uint16_t ComputerPlayers::state_version() const noexcept {
    // Without public buildings of a kind of their own past the 19th bit the state fits version 5, and
    // a game writes the bytes it wrote before.
    constexpr std::uint64_t kNarrow = 0xFFFFFFFFU;
    for (const ai::AiPlayer& p : m_state->players) {
        if (!p.strategy.help_asks.empty()) {
            return static_cast<std::uint16_t>(ai::kStateWithHelpAsks);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (!p.strategy.attack_tries.empty()) {
            return static_cast<std::uint16_t>(ai::kStateWithAttackTries);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (p.strategy.war_party != 0) {
            return static_cast<std::uint16_t>(ai::kStateWithWarParty);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (!p.strategy.freed_islands.empty()) {
            return static_cast<std::uint16_t>(ai::kStateWithFreedIslands);
        }
    }
    if (!m_state->sightings.empty()) {
        return static_cast<std::uint16_t>(ai::kStateWithSightings);
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (p.settle.plan_ms != 0) {
            return static_cast<std::uint16_t>(ai::kStateWithColonyPlan);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (p.strategy.war_arming) {
            return static_cast<std::uint16_t>(ai::kStateWithArming);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (p.settle.load_ms != 0) {
            return static_cast<std::uint16_t>(ai::kStateWithColonyLoad);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (p.strategy.war_target != kNoPlayer || p.strategy.war_ended_ms != 0) {
            return static_cast<std::uint16_t>(ai::kStateWithWarPlan);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (p.strategy.character != ai::character::kNone) {
            return static_cast<std::uint16_t>(ai::kStateWithStrategy);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (p.fleet_ms != 0 || !p.left_islands.empty()) {
            return static_cast<std::uint16_t>(ai::kStateWithLeftIslands);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (p.town_seed != 0) {
            return static_cast<std::uint16_t>(ai::kStateWithTownSeed);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (p.search.move_x >= 0 ||
            std::any_of(p.plans.begin(), p.plans.end(), [](const ai::CityPlan& r) { return r.move_x >= 0; })) {
            return static_cast<std::uint16_t>(ai::kStateWithMove);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (p.search.service > kNarrow) {
            return static_cast<std::uint16_t>(ai::kStateWithWideFlags);
        }
        for (const ai::CityPlan& r : p.plans) {
            if (r.flags > kNarrow) {
                return static_cast<std::uint16_t>(ai::kStateWithWideFlags);
            }
        }
    }
    return static_cast<std::uint16_t>(ai::kStateWithWideFlags - 1);
}

void ComputerPlayers::save(annokit::core::ByteWriter& out) const {
    ai::Saver saver(out, state_version());
    saver(*m_state);
}

annokit::core::Status ComputerPlayers::load(annokit::core::ByteReader& in, std::uint16_t version) {
    if (version < ai::kFirstStateVersion || version > ai::kStateVersion) {
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported,
                                         "AIST: version " + std::to_string(version));
    }
    StateIn reader(in);
    ai::State state;
    ai::Loader loader(reader, version);
    loader(state);
    if (!reader.ok()) {
        return annokit::core::make_error(annokit::core::ErrorCode::InvalidFormat, "AIST: cut off");
    }
    if (!m_engine->accepts(state)) {
        return annokit::core::make_error(annokit::core::ErrorCode::InvalidFormat,
                                         "AIST: the computers' state does not fit the world");
    }
    *m_state = std::move(state);
    return annokit::core::Ok{};
}

bool ComputerPlayers::directs(std::uint32_t ship) const {
    return m_engine->directs(ship);
}

std::uint32_t ComputerPlayers::city_limit() const {
    return m_engine->city_limit();
}

void ComputerPlayers::city_founded(std::uint16_t island, std::uint8_t city) {
    m_engine->city_founded(island, city);
}

void ComputerPlayers::land_freed(std::uint16_t island) {
    m_engine->land_freed(island);
}

void ComputerPlayers::founding_query(PlayerId asker, std::uint16_t island) {
    m_engine->founding_query(asker, island);
}

void ComputerPlayers::help_asked(PlayerId asker, PlayerId ally, PlayerId enemy) {
    m_engine->help_asked(asker, ally, enemy);
}

std::vector<ComputerPlayers::LandUseView> ComputerPlayers::land_use() {
    std::vector<LandUseView> out;
    for (const ai::AiPlayer& player : m_state->players) {
        for (const ai::CityPlan& r : player.plans) {
            ai::AiPlayer p = player;  // the city's view; the player's own state stays as it is
            p.island = r.island;
            p.city = r.city;
            const ai::LandUse& u = m_engine->land_use(p);
            const ai::ZoneOverlap o = ai::zone_overlap(u);
            LandUseView v;
            v.player = player.player;
            v.island = r.island;
            v.city = r.city;
            v.zone_valid = u.zone.valid;
            v.zone_x = u.zone.cx;
            v.zone_y = u.zone.cy;
            v.zone_radius = u.zone.radius;
            v.zone_free = o.zone_free;
            v.zone_work = o.zone_work;
            v.zone_work_by_type = o.by_type;
            v.work_circles = static_cast<std::int32_t>(u.circles.size());
            for (const std::uint8_t b : u.bits) {
                if ((b & ai::LandUse::bit(ai::LandUse::Use::House)) != 0) {
                    ++v.house_tiles;
                    v.house_tiles_outside_zone += (b & ai::LandUse::bit(ai::LandUse::Use::Zone)) == 0 ? 1 : 0;
                }
            }
            out.push_back(std::move(v));
        }
    }
    return out;
}

std::vector<ComputerPlayers::View> ComputerPlayers::view() const {
    std::vector<View> out;
    for (const ai::AiPlayer& p : m_state->players) {
        View v;
        v.player = p.player;
        v.cities = p.cities;
        v.max_stage = p.max_stage;
        v.score = p.score;
        v.settling = p.settle.active;
        v.settle_failed = p.settle.failed;
        v.stack = p.stack;
        v.character = p.strategy.character;
        v.goal = p.strategy.goal;
        for (const ai::CityPlan& r : p.plans) {
            View::City c{r.island, r.city, r.stage, r.flags, {}};
            for (std::size_t k = 0; k < ai::kSlots + m_engine->package_needs().size(); ++k) {
                const ai::SlotState& s = r.slots[k];
                c.slots.push_back({s.count, s.attempts, s.fail_level});
            }
            v.plans.push_back(std::move(c));
        }
        out.push_back(std::move(v));
    }
    return out;
}

}  // namespace o1602::sim
