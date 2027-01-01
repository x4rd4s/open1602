// SPDX-License-Identifier: GPL-3.0-or-later
//
// Scheduler, task stack, root task and (re)initialisation of the computer players.
#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <limits>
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
    m_crops = crops_of(m_buildings);
    m_crop_goods = crop_goods(m_crops);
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
    m_upgrade_ready.clear();
    m_supply.clear();
    m_flows.valid = false;  // A command may change a building or its owner.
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
    const std::vector<std::int32_t>& costs = flows().costs;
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
            if (ware == m_buildings.materials().tools && industrialist(p) &&
                (t.of(GoodsFlow::SoldValue) || t.of(GoodsFlow::BoughtValue))) {
                log(p, "track tool gold %u/%u sold %llu bought %llu trader sold %llu bought %llu", unsigned{c.island},
                    unsigned{c.index}, static_cast<unsigned long long>(t.of(GoodsFlow::SoldValue)),
                    static_cast<unsigned long long>(t.of(GoodsFlow::BoughtValue)),
                    static_cast<unsigned long long>(t.of(GoodsFlow::TraderSoldValue)),
                    static_cast<unsigned long long>(t.of(GoodsFlow::TraderBoughtValue)));
            }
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
    const ActionValue v = action_value(project_city(p, c, horizon, {}, {}, grant), project_city(p, c, horizon), commit);
    const std::int64_t gold = v.gold.empty() ? 0 : v.gold[std::min<std::size_t>(horizon, v.gold.size() - 1)];
    const HomeBuildValue best = best_home_build(p);
    std::string people;
    for (const std::int64_t n : v.people) {
        people += " " + std::to_string(n);
    }
    log(p,
        "rise value city %u/%u public %u for class %zu gold %lld cost %lld upkeep %lld home %lld/%lld verdict %s "
        "people%s",
        unsigned{c.island}, unsigned{c.index}, unsigned{slot}, cls, static_cast<long long>(gold),
        static_cast<long long>(commit.cost), static_cast<long long>(commit.upkeep), static_cast<long long>(best.gold),
        static_cast<long long>(best.cost), patience_name(patience(gold, commit.cost, best.gold, best.cost)),
        people.c_str());
}

bool Engine::record_value(PlayerId player, std::string_view kind, const City& city, std::uint8_t ware,
                          bool full) const {
    if (full || (kind != "build" && kind != "supply")) {
        return true;
    }
    const auto key = std::tuple{player, city.island, city.index, ware, kind == "supply"};
    const auto now = now_ms();
    const auto [it, first] = m_value_ms.try_emplace(key, now);
    if (!first && now - it->second < kTrackMinutes * kGoodsMinuteMs) {
        return false;
    }
    it->second = now;
    return true;
}

std::optional<ActionValue> Engine::log_value(const AiPlayer& p, const char* kind, const City& c,
                                             std::span<const Inflow> extra, const Commitment& commit,
                                             const City* source, std::span<const Inflow> taken,
                                             std::span<const Sheet::Producer* const> planned,
                                             const ColonyUpkeep* derived) const {
    if (!logging()) {
        return std::nullopt;
    }
    static const bool full = annokit::core::environment_variable("O1602_AI_LOG") == "full";
    const std::uint8_t ware = extra.empty() ? 0 : extra.front().ware;
    if (!record_value(p.player, kind, c, ware, full)) {
        return std::nullopt;
    }
    const std::uint32_t horizon = m_world.balance().ai_budget_horizon_minutes;
    const auto baseline = [&](const City& city) -> const CityProjection& {
        const auto [it, first] = m_value_baselines.try_emplace(std::tuple{p.player, city.island, city.index});
        if (full || first) {
            it->second = project_city(p, city, horizon);
        }
        return it->second;
    };
    const auto start = std::chrono::steady_clock::now();
    const CityProjection with = project_city(p, c, horizon, extra, planned);
    const CityProjection& without = baseline(c);
    ActionValue v = action_value(with, without, commit);
    if (source != nullptr) {
        v = add_value(std::move(v),
                      action_value(project_city(p, *source, horizon, taken), baseline(*source), Commitment{}));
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
    log(p,
        "value %s city %u/%u gold%s payback %u people%s ware %u ratio%s path%s us %lld beyond validated horizon %s%s",
        kind, unsigned{c.island}, unsigned{c.index}, gold.c_str(), v.payback, people.c_str(), unsigned{ware},
        ratio.c_str(), path.c_str(), static_cast<long long>(us), beyond.c_str(), own.c_str());
    return v;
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
    for (std::size_t i = 0; i < m_world.players().size(); ++i) {
        const Player& pl = m_world.players()[i];
        if (!built_in(pl)) {
            continue;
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

bool Engine::aggressor(const AiPlayer& p) const {
    return rivals() && p.strategy.character == character::kAggressor;
}

bool Engine::industrialist(const AiPlayer& p) const {
    return rivals() && !p.pirates && p.strategy.character == character::kIndustrialist;
}

bool Engine::built_in(const Player& pl) const {
    // A scripted faction's players are its scripts' (Faction::scripted).
    return (pl.role == PlayerRole::Computer || m_world.behaviour(pl) == FactionBehaviour::Pirates) &&
           !m_world.faction(pl).scripted;
}

bool Engine::appeased_by(const AiPlayer& p, PlayerId b) const {
    return std::ranges::find(p.strategy.appeased, b) != p.strategy.appeased.end();
}

bool Engine::appeasing(PlayerId aggressor, PlayerId by) const {
    return std::ranges::any_of(
        m_state.players, [&](const AiPlayer& p) { return p.player == aggressor && !p.pirates && appeased_by(p, by); });
}

bool Engine::set_character(PlayerId player, std::uint8_t character) {
    const Player* pl = m_world.player(player);  // ai-view: Regel: a player's role is public
    // A seat the computer plays: not a person's, whose computer state waits for a later takeover.
    if (!rivals() || pl == nullptr || pl->role != PlayerRole::Computer || !built_in(*pl) ||
        character == character::kNone || character > character::kIndustrialist) {
        return false;
    }
    if (!m_state.initialised) {
        reset();
    }
    adopt_new_computers();
    for (AiPlayer& p : m_state.players) {
        if (p.player == player && !p.pirates) {
            p.strategy.character = character;
            if (character != character::kAggressor) {
                p.strategy.raid = false;
                p.strategy.raid_until_ms = 0;
                p.strategy.appeased.clear();  // only the aggressor is appeased (war_plan)
            }
            if (character != character::kIndustrialist) {
                p.strategy.grievances.clear();
                for (CityPlan& r : p.plans) {
                    r.plots.clear();
                }
            }
            return true;
        }
    }
    return false;
}

void Engine::adopt_new_computers() {
    // A slot the computer did not play before (a person's seat in a game saved after the host
    // left): it takes the slot on from what it finds there, as after loading a game of the original.
    for (std::size_t i = 0; i < m_world.players().size(); ++i) {
        const Player& pl = m_world.players()[i];
        if (pl.role != PlayerRole::Computer || !built_in(pl)) {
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
    // 0 is also the value of what is not set yet, in a world without islands too.
    const std::size_t islands = m_world.islands().size();
    const auto known = [islands](std::size_t island) { return island == 0 || island < islands; };
    const auto left_known = [&](const auto& left) { return known(left.first); };
    for (const AiPlayer& p : state.players) {
        if (!known(p.island) || !known(p.home_island) || !known(p.yard_island) || !known(p.castle_island.value_or(0)) ||
            !std::ranges::all_of(p.left_islands, left_known) || !std::ranges::all_of(p.strategy.freed_islands, known) ||
            !known(p.reserved.island) || !std::ranges::all_of(p.plans, known, &CityPlan::island) ||
            !std::ranges::all_of(p.ships, known, &ShipNote::patrol_island) || p.settle.island < -1 ||
            !known(static_cast<std::size_t>(std::max(p.settle.island, 0)))) {
            return false;
        }
        if (p.player >= seen.size() || seen[p.player]) {
            return false;
        }
        seen[p.player] = true;
        if (p.stack.size() > kMaxStack) {
            return false;
        }
        for (std::size_t i = 0; i < p.stack.size(); ++i) {
            const std::uint8_t task = p.stack[i];
            if (task < kSettleArea || task > kStorehouse ||
                std::find(p.stack.begin(), p.stack.begin() + static_cast<std::ptrdiff_t>(i), task) !=
                    p.stack.begin() + static_cast<std::ptrdiff_t>(i)) {
                return false;
            }
        }
        const Search& s = p.search;
        const bool own_public = s.slot > kOwnPublicSlot - kMaxOwnPublic && s.slot <= kOwnPublicSlot;
        if (s.segment < 0 || s.phase < 0 || s.phase > kMaxSpan ||
            (s.slot >= kSlots + m_package_needs.size() && !own_public) || s.remaining < -kMaxSpan ||
            s.remaining > kMaxSpan || s.extra < -kMaxSpan || s.extra > kMaxSpan || s.target_x < -1 ||
            s.target_x > kMaxSpan || s.target_y < -1 || s.target_y > kMaxSpan || s.move_x < -1 || s.move_x > kMaxSpan ||
            s.move_y < -1 || s.move_y > kMaxSpan) {
            return false;
        }
        for (const CityPlan& r : p.plans) {
            if (r.move_x < -1 || r.move_x > kMaxSpan || r.move_y < -1 || r.move_y > kMaxSpan) {
                return false;
            }
            if (std::ranges::any_of(r.plots, [&](const ServicePlot& plot) {
                    const ServiceArea a = plot_area(plot);
                    return islands == 0 || !island_of(r.island).map.contains(a.x1, a.y1);
                })) {
                return false;
            }
        }
        const Strategy& st = p.strategy;
        const auto bad_ask = [&](const auto& h) {
            return h.first / kHelpKey >= seen.size() || h.first % kHelpKey >= seen.size();
        };
        const auto bad_other = [&](PlayerId x) { return x >= seen.size() || x == p.player; };
        if (st.character > character::kIndustrialist || st.goal > goal::kLand || st.stances.size() > seen.size() ||
            std::any_of(st.stances.begin(), st.stances.end(), [](std::uint8_t x) { return x > stance::kHostile; }) ||
            (st.war_target != kNoPlayer && (st.war_target >= seen.size() || st.war_target == p.player)) ||
            st.appeased.size() > seen.size() || std::ranges::any_of(st.appeased, bad_other) ||
            st.grievances.size() > seen.size() || std::ranges::any_of(st.grievances, bad_other) ||
            std::ranges::any_of(st.help_asks, bad_ask) || std::ranges::any_of(st.asks_made, bad_ask)) {
            return false;
        }
    }
    return true;
}

void Engine::drop_lost_cities() {
    if (m_world.cities().size() == m_cities_kept) {
        return;
    }
    m_cities_kept = m_world.cities().size();
    const auto lost = [&](const auto& entry) { return city(entry.first.first, entry.first.second) == nullptr; };
    std::erase_if(m_free_land, lost);
    std::erase_if(m_cart_reach, lost);
    std::erase_if(m_city_scans, [&](const CityScans& s) { return city(s.island, s.city) == nullptr; });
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
    m_upgrade_ready.clear();
    m_supply.clear();
    m_flows.valid = false;
    drop_lost_cities();
    m_budgets.clear();  // gold_budget's flows are worked out anew in each step
    m_value_baselines.clear();
    m_in_tick = true;
    struct Leave {
        Engine& e;
        ~Leave() {
            e.m_in_tick = false;
            e.m_census.valid = false;
            e.m_upgrade_ready.clear();
            e.m_flows.valid = false;
        }
    } leave{*this};
    island_controller();
    if (rivals() && std::ranges::any_of(m_state.players, [&](const AiPlayer& p) { return !sees_all(p.player); })) {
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
                raid_towers(p);
                recruit(p);
            }
            p.t_6s = 6'000;  // absolute: the period is 6 s plus the wait
        }
        if (!p.has_plan && p.t_10s < 0 && !p.pirates && beaten(p)) {
            give_up(p);  // after a re-initialisation without a city no plan comes back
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
    // One foreign city after every step; an improved computer looks at one about every half second,
    // each computer in a step of its own, as a look can take long. An odd number of steps: the root
    // task often has every other one.
    constexpr std::uint64_t kScanSteps = 11;
    if (id != kRoot && !p.pirates && (classic() || (now_ms() / kStepMs + p.player) % kScanSteps == 0)) {
        target_scan(p);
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
        case kKontorMore:
            task_kontor_more(p);
            break;
        case kStorehouse:
            task_storehouse(p);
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
                // Long road networks need more search steps. Stop as soon as the task ends.
                const auto* plan = rivals() && !p.pirates ? current_plan(p) : nullptr;
                const auto steps = plan && plan->slots[kSlotHouses].count >= kDistrictHouses
                                       ? std::min<std::size_t>(kBudgetMany, 1 + p.segments.size() / 12)
                                       : 1;
                for (std::size_t i = 0; i < steps && top(p) == id; ++i) {
                    task_building(p, id);
                }
            } else {
                pop(p);  // unknown ids never stay on the stack
            }
            break;
    }
}

// ---------------------------------------------------------------------------------------------
// Task stack

namespace {

/// Whether `task` works on the player's one site search and reservation (start_search, reserve):
/// the building tasks, as the dispatcher above runs them, and the Kontor upgrade.
bool holds_search(std::uint8_t task) noexcept {
    return task == kClaimLand || task == kStorehouse || (task >= kOwnPublicFirst && task <= kOwnPublicLast) ||
           (task >= kWoodcutter && task <= kDenkmal && task != kPaving && task != kAbandon);
}

}  // namespace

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
    // Open1602: one building task at a time. A second one pushed while the first waits below it
    // takes over the search and reservation, and the first then builds the second's building at the
    // second's site: a farm task built a fisher's hut and planted its fish, sea, into the land
    // around it.
    if (!classic() && holds_search(task) && std::ranges::any_of(p.stack, holds_search)) {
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
        p.budget = visit_budget(p);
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
        // Open1602: a computer that starts with a ship gets its character before it looks for its first
        // island, not with its first strategy (plan_strategy): the industrialist chooses that island
        // by its own rules (ranks_first_site), and never did in a new game.
        if (rivals() && !p.pirates && m_sim.rules().industrialists && p.strategy.character == character::kNone) {
            deal_character(p);
        }
        if (!p.settle.failed) {
            // Colonise: the island cursor starts at a random island of the first sixteen (the
            // original takes the clock, GetTickCount() & 15, S-095).
            p.settle.cursor = static_cast<std::uint16_t>(rng().below(16));
            if (ranks_first_site(p)) {
                // Open1602: the Industrialist's ranked search starts at its best island.
                p.settle.cursor = std::numeric_limits<std::uint16_t>::max();
            }
            p.settle.need = p.pirates ? 150 : kColonyNeed;
            p.settle.floor = kColonyFloor;
            // The Industrialist can import its seat's default crop. Keep explicit first-crop orders.
            const auto& orders = m_world.balance().computer_orders;
            const bool land_first = industrialist(p) && std::ranges::find(orders, ComputerList::FirstCrops,
                                                                          &ComputerOrder::list) == orders.end();
            p.settle.crop = p.pirates || land_first ? 0 : first_crop(orders, p.player);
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
                r.plots = k.plots;  // what stands on them by now would make for another plan
                r.crossing = k.crossing;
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

bool Engine::far_apart(const City& a, const City& b) const {
    return a.island == b.island && island_of(a.island).giant() && a.warehouse_x && a.warehouse_y && b.warehouse_x &&
           b.warehouse_y &&
           std::max(std::abs(static_cast<std::int32_t>(*a.warehouse_x) - static_cast<std::int32_t>(*b.warehouse_x)),
                    std::abs(static_cast<std::int32_t>(*a.warehouse_y) - static_cast<std::int32_t>(*b.warehouse_y))) >=
               WorldIsland::kGiantSpacing;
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
        if (m_world.diplomacy().allied(p.player, founder) || welcomes(p, founder, island)) {
            continue;
        }
        for (const City& c : m_world.cities()) {
            // Open1602: on a giant island only a city founded close by.
            if (c.owner == p.player && c.island == island && population(c) < 10 && !far_apart(c, *founded)) {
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
        // there is its war's gain; it may settle it above its city limit (beyond_limit). Not when it
        // gave up a city of its own there. The industrialist's only when it needs the island:
        // retaliation alone leaves it empty.
        const bool own = std::ranges::any_of(
            p.plans, [&](const CityPlan& r) { return r.island == island && city(island, r.city) == nullptr; });
        if (rivals() && !own && (!industrialist(p) || needs_island(p, island)) &&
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
            r.flags &= ~(city_flag::kMarket | city_flag::kNoKontorSite);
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
            const std::uint32_t key = std::uint32_t{asker} * kHelpKey + enemy;
            std::erase_if(p.strategy.help_asks, [&](const auto& ask) { return ask.first == key; });
            p.strategy.help_asks.emplace_back(key, now_ms());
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
    if (welcomes(*it, asker, island)) {
        answer.kind = DiplomacyNotice::Kind::FoundingTolerated;
    } else if (!it->home_valid || it->home_island == island) {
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
    bool timber_home = false;
    for (std::size_t i = 0; i < cities.size(); ++i) {
        const City& c = cities[i];
        if (c.owner != p.player || (peopled && population(c) < kHomePeople)) {
            continue;
        }
        const CityPlan& r = plan_of(p, c.island, c.index);
        // A timber outpost only while there is no other city: with more free land than a young home
        // city it would take its place.
        if (r.stage == stage::kTimber && home) {
            continue;
        }
        if (has_population(c, 2, 10) || r.land > best || timber_home) {
            home = i;
            best = r.land;
            timber_home = r.stage == stage::kTimber;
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
    const std::vector<std::int32_t>& costs = flows().costs;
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
    : m_simulation(simulation),
      m_state(std::make_unique<ai::State>()),
      m_engine(std::make_unique<ai::Engine>(simulation, *m_state)) {}

ComputerPlayers::~ComputerPlayers() = default;

void ComputerPlayers::tick(std::uint32_t dt_ms) {
    m_engine->tick(dt_ms);
}

void ComputerPlayers::reset() {
    m_engine = std::make_unique<ai::Engine>(m_simulation, *m_state);  // nothing remembered of another game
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
    // The newest first: an industrialist's game needs its version whatever else it holds (raids).
    for (const ai::AiPlayer& p : m_state->players) {
        if (std::ranges::any_of(p.plans, [](const ai::CityPlan& r) { return !r.plots.empty(); })) {
            return static_cast<std::uint16_t>(ai::kStateWithPlots);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (std::ranges::any_of(p.plans, &ai::CityPlan::refreshed)) {
            return static_cast<std::uint16_t>(ai::kStateWithRefreshRound);
        }
    }
    if (std::ranges::any_of(m_state->players, [](const auto& p) { return !p.strategy.grievances.empty(); })) {
        return static_cast<std::uint16_t>(ai::kStateWithGrievances);
    }
    if (std::ranges::any_of(m_state->players, ai::holds_timber)) {
        return static_cast<std::uint16_t>(ai::kStateWithTimber);
    }
    if (std::ranges::any_of(m_state->players,
                            [](const auto& p) { return p.strategy.character == ai::character::kIndustrialist; })) {
        return static_cast<std::uint16_t>(ai::kStateWithIndustrialist);
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (std::ranges::any_of(p.ships, [](const ai::ShipNote& n) { return n.mission == ai::kMissionDefend; })) {
            return static_cast<std::uint16_t>(ai::kStateWithFleetDefense);
        }
    }
    if (std::ranges::any_of(m_state->players,
                            [](const auto& p) { return std::ranges::any_of(p.plans, &ai::CityPlan::crossing); })) {
        return static_cast<std::uint16_t>(ai::kStateWithCrossing);
    }
    if (std::ranges::any_of(m_state->players, [](const auto& p) { return !p.strategy.asks_made.empty(); })) {
        return static_cast<std::uint16_t>(ai::kStateWithAsksMade);
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (std::ranges::any_of(p.plans, [](const ai::CityPlan& c) {
                return c.post_cursor > std::numeric_limits<std::uint8_t>::max();
            })) {
            return static_cast<std::uint16_t>(ai::kStateWithWidePostCursor);
        }
    }
    if (std::ranges::any_of(m_state->players, [](const auto& p) { return p.strategy.raid_until_ms != 0; })) {
        return static_cast<std::uint16_t>(ai::kStateWithRaidDeadline);
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (p.strategy.raid || std::ranges::any_of(p.ships, [](const ai::ShipNote& n) {
                return n.mission == ai::kMissionStage || n.mission == ai::kMissionSurprise;
            })) {
            return static_cast<std::uint16_t>(ai::kStateWithRaid);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (!p.strategy.appeased.empty()) {
            return static_cast<std::uint16_t>(ai::kStateWithAppeasement);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (p.strategy.character == ai::character::kAggressor) {
            return static_cast<std::uint16_t>(ai::kStateWithAggressor);
        }
    }
    for (const ai::AiPlayer& p : m_state->players) {
        if (!p.strategy.offers_withdrawn.empty()) {
            return static_cast<std::uint16_t>(ai::kStateWithWithdrawnOffers);
        }
    }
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
    // A character that its version does not know: damage, not a game to play on.
    if (version < ai::kStateWithIndustrialist && std::ranges::any_of(state.players, [](const auto& p) {
            return p.strategy.character == ai::character::kIndustrialist;
        })) {
        return annokit::core::make_error(annokit::core::ErrorCode::InvalidFormat,
                                         "AIST: an industrialist in version " + std::to_string(version));
    }
    if (version < ai::kStateWithTimber && std::ranges::any_of(state.players, ai::holds_timber)) {
        return annokit::core::make_error(annokit::core::ErrorCode::InvalidFormat,
                                         "AIST: a timber outpost in version " + std::to_string(version));
    }
    if (!m_engine->accepts(state)) {
        return annokit::core::make_error(annokit::core::ErrorCode::InvalidFormat,
                                         "AIST: the computers' state does not fit the world");
    }
    *m_state = std::move(state);
    m_engine = std::make_unique<ai::Engine>(m_simulation, *m_state);  // nothing remembered of the state before
    return annokit::core::Ok{};
}

bool ComputerPlayers::directs(std::uint32_t ship) const {
    return m_engine->directs(ship);
}

std::uint32_t ComputerPlayers::city_limit() const {
    return m_engine->city_limit();
}

bool ComputerPlayers::set_character(PlayerId player, std::uint8_t character) {
    return m_engine->set_character(player, character);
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
