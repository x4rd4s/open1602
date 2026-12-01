// SPDX-License-Identifier: GPL-3.0-or-later
// Open1602 (P2.4): a computer city projected minute by minute. The copy runs the game's own steps
// (advance_city, advance_houses) for the city alone, with the ledger's inflow of its goods: the
// supply levels, satisfaction, growth, ascents and descents follow each other as in the game.

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

#include "ai_engine.hpp"

#include "o1602/sim/consumption.hpp"
#include "o1602/sim/goods_statistics.hpp"
#include "o1602/sim/houses.hpp"
#include "o1602/sim/mission.hpp"
#include "o1602/sim/random.hpp"
#include "o1602/sim/simulation.hpp"

namespace o1602::sim::ai {

CityProjection Engine::project_city(const AiPlayer& p, const City& c, std::uint32_t minutes,
                                    std::span<const Inflow> extra, std::span<const Sheet::Producer* const> planned,
                                    std::span<const ServiceGrant> grants, std::span<const PlannedStep> path) const {
    CityProjection out;
    // ai-view: eigen: the copy keeps only the own city's houses and runs only the own city; nothing
    // of another player's is read from it. Its steps raise no events (nullptr). Their only draws pick
    // a picture (a risen or fallen house's variant, a ruin's), never an outcome; still, the copy
    // draws from streams of the default seed, not from the game's own, so that it cannot foresee
    // the game's next numbers, and the game's streams stay as they are.
    World copy = m_world;
    copy.reseed(kDefaultSimulationSeed);
    std::vector<House> others;
    for (const House& h : copy.houses()) {
        if (h.island != c.island || h.city != c.index) {
            others.push_back(h);
        }
    }
    for (const House& h : others) {
        copy.remove_house(h.island, h.x, h.y);
    }
    City* city = copy.city(c.island, c.index);
    if (city == nullptr) {
        return out;
    }
    // P3.2: a planned public building serves the houses in its reach from the first minute, as
    // update_services would give them its bit once it stands; the copy's own steps do the rest.
    const IslandMap& tiles = island_of(c.island).map;
    const auto grant = [&](const ServiceGrant& g) {
        for (House& h : copy.houses()) {
            // The house's own size, as update_services takes it from its tile.
            std::uint32_t hw = 1;
            std::uint32_t hh = 1;
            const MapCell& cell = tiles.top(h.x, h.y);
            if (const assets::BuildingType* type = cell.empty() ? nullptr : m_buildings.by_sprite(cell.sprite)) {
                rotated_size(*type, cell.rotation, hw, hh);
            }
            if (!reaches(g.x, g.y, g.w, g.h, g.radius, h.x, h.y, hw, hh)) {
                continue;
            }
            if (g.bit == assets::public_building::kMarket) {
                h.market = true;
            } else {
                h.services |= g.bit;
            }
            h.services_complete = has_services(h, m_buildings, h.resident_class);
        }
    };
    for (const ServiceGrant& g : grants) {
        grant(g);
    }
    // P3.7: the wares of the planned path's producers have their place in the copy's goods.
    for (const PlannedStep& step : path) {
        if (step.producer != nullptr) {
            city->ensure_ware(step.producer->ware);
            city->ensure_ware(step.producer->raw);
        }
    }
    for (const Inflow& in : extra) {
        city->ensure_ware(in.ware);
    }
    out.running_cost = running_cost(copy, m_buildings, *city);
    const std::uint32_t workers = city_workers(copy, m_buildings, *city);
    // Each ware's flows a minute (1/32 t, what a minute leaves over carried on). The steady ones
    // (production, workshops, what overflows) run at the budget's horizon rate, and so does trade at
    // the Kontor, as far as stock and room let it (P2.6). Own ships come and go in batches about as long apart as the
    // horizon, so they run at the rate of the ledger's whole minute window.
    enum Flow : std::size_t { kSteady, kSold, kBought, kShips, kExtra, kFlows };
    const std::uint32_t horizon = m_world.balance().ai_budget_horizon_minutes;
    std::vector<std::array<std::int64_t, kFlows>> rate(city->goods.size());
    std::vector<std::array<std::int64_t, kFlows>> carried(city->goods.size());
    std::vector<FlowTotals> window(city->goods.size());  // for the price the Kontor got and paid
    for (std::size_t w = 0; w < city->goods.size(); ++w) {
        const auto ware = static_cast<std::uint8_t>(w);
        if (!city->ledger.used(ware)) {
            continue;
        }
        const FlowTotals t = city->ledger.totals(ware, horizon);
        const FlowTotals l = city->ledger.totals(ware, GoodsLedger::kMinutes);
        const auto of = [](const FlowTotals& f, GoodsFlow k) { return static_cast<std::int64_t>(f.of(k)); };
        if (t.minutes != 0) {
            const std::int64_t n = t.minutes;
            const std::int64_t trade = of(t, GoodsFlow::Bought) - of(t, GoodsFlow::Sold);
            const std::int64_t ships = of(t, GoodsFlow::ShippedIn) - of(t, GoodsFlow::ShippedOut);
            // Building and recruiting are new decisions, not the city's own flow (P2.6 plans them).
            const std::int64_t decided = of(t, GoodsFlow::Construction) + of(t, GoodsFlow::Military);
            rate[w][kSteady] = (t.net() + of(t, GoodsFlow::Residents) + decided - trade - ships) / n;
            rate[w][kSold] = of(t, GoodsFlow::Sold) / n;
            rate[w][kBought] = of(t, GoodsFlow::Bought) / n;
            window[w] = t;
        }
        if (l.minutes != 0) {
            rate[w][kShips] = (of(l, GoodsFlow::ShippedIn) - of(l, GoodsFlow::ShippedOut)) / l.minutes;
        }
    }
    // P2.7: the city's workshops turn an action's raw materials into their goods, as far as their
    // rates now leave them spare; what the city makes without the action is in the steady flow.
    // shortcut: workshops with a second raw material are left out; upgrade when a decision values one.
    struct Shop {
        std::uint8_t raw = 0;
        std::uint8_t ware = 0;
        std::uint64_t raw_use = 0;  // per `output`, from the table
        std::uint64_t output = 0;
        std::int64_t spare = 0;  // raw material a minute the workshops could take on
        std::int64_t carried = 0;
        bool stock = false;  // P3.7: a planned path's workshop, working from the city's stock
    };
    std::vector<Shop> chains;
    // `idle` of producer `r`'s output a minute still free to take on the action's raw material.
    const auto add_shop = [&](const Sheet::Producer* r, std::uint64_t idle) {
        if (r == nullptr || r->raw == 0 || r->raw2 != 0 || r->output == 0 || r->raw_use == 0 ||
            r->raw >= city->goods.size() || r->ware >= city->goods.size()) {
            return;
        }
        auto it = std::ranges::find_if(chains, [&](const Shop& k) { return k.raw == r->raw && k.ware == r->ware; });
        if (it == chains.end()) {
            chains.push_back(Shop{r->raw, r->ware, r->raw_use, r->output, 0, 0});
            it = chains.end() - 1;
        }
        it->spare += static_cast<std::int64_t>(std::min(idle, r->output) * r->raw_use / r->output);
    };
    // P2.7c: the workshops an action list plans with its inflow, idle and at their full rate.
    // shortcut: a planned workshop works from the first minute; upgrade when its build time is planned.
    for (const Sheet::Producer* r : planned) {
        if (r != nullptr && r->raw2 != 0) {
            // Left out (the shortcut above): logged, so that a bundle valued too low shows.
            log(p, "value: planned shop %u skipped, second raw", unsigned{r->type->id});
            continue;
        }
        add_shop(r, r != nullptr ? r->output : 0);
    }
    if (!extra.empty()) {
        const IslandMap& map = island_of(c.island).map;
        for (const Production& pr : m_world.productions()) {  // ai-view: eigen: the own city's workshops
            if (!pr.used || pr.island != c.island || !map.contains(pr.x, pr.y)) {
                continue;
            }
            const MapCell& cell = map.top(pr.x, pr.y);
            const assets::BuildingType* b =
                cell.city == c.index && !cell.empty() ? m_buildings.by_sprite(cell.sprite) : nullptr;
            const Sheet::Producer* r = b != nullptr ? m_sheet.producer(*b) : nullptr;
            if (r != nullptr && r->output != 0) {
                add_shop(r, r->output - std::min(r->output, made_rate(pr, r->output)));
            }
        }
    }
    std::vector<std::int64_t> pool(city->goods.size(), 0);  // of the stock, what the action brought
    // A sixth of each flow's minute, with what is left over carried to the next tick.
    const auto share = [&](std::size_t w, Flow f) {
        carried[w][f] += rate[w][f];
        const std::int64_t now = carried[w][f] / kCityTicksPerMinute;
        carried[w][f] -= now * kCityTicksPerMinute;
        return now;
    };
    // Only a computer's own taxes follow its rule; a person sets theirs.
    // P2.8: the computer sets its taxes again as its city changes (tax_rates), with or without the
    // action, so that an action that contents a class lets it pay more. It does so for the city it
    // tends (refresh_city, every few seconds), at each of the city's ticks here; a person sets their
    // own taxes.
    // Its gold for the rule runs on at its net income now, minute by minute, as tax_rates sees both.
    // shortcut: only the city tended now, at today's net income; upgrade when the projection carries
    // which city is tended and the player's gold.
    const City* tended = current_city(p);
    const bool sets_taxes = rivals() && player(p).role == PlayerRole::Computer && tended != nullptr &&
                            tended->island == c.island && tended->index == c.index;
    const std::int64_t net = sets_taxes ? std::int64_t{net_income(p)} : 0;
    std::int64_t money = player(p).money;
    bool broke = false;
    const auto retax = [&] {
        const auto& classes = m_buildings.resident_classes();
        for (std::size_t k = 0; k < classes.size() && k < city->tax_rate.size() && k < city->inhabitants.size(); ++k) {
            if (city->inhabitants[k] == 0) {
                continue;
            }
            const std::uint8_t chosen = chosen_tax(*city, k, broke, money);
            if (city->tax_rate[k] != chosen) {
                city->tax_rate[k] = chosen;
                if (k < city->satisfaction.size()) {
                    city->satisfaction[k] = satisfaction_of(*city, classes[k], chosen);
                }
            }
        }
    };
    // P3.7: the planned path is built in its order, each step once the gold left after the steps
    // before covers its cost and the city holds its materials, as the planner builds.
    // shortcut: a producer works at its full table rate from the minute it is paid, a farm without
    // its fields' growth and any of them without its workers; upgrade when the log shows it matters.
    std::size_t next = 0;
    std::int64_t spent = 0;
    std::vector<std::pair<std::uint64_t, const Sheet::Producer*>> ripening;  // game ms from now its first harvest
    const auto build = [&](std::int64_t gold, std::uint32_t minute) {
        for (; next < path.size(); ++next) {
            const PlannedStep& step = path[next];
            if (step.type == nullptr || gold - spent < step.type->build_cost.money ||
                !materials_available(*city, m_buildings, *step.type)) {
                return;
            }
            spent += step.type->build_cost.money;
            for (const auto& [ware, amount] : m_buildings.ware_costs(*step.type)) {
                if (ware < city->goods.size()) {
                    city->goods[ware] -= std::min(city->goods[ware], amount);
                }
            }
            const Sheet::Producer* r = step.producer;
            if (r == nullptr) {
                grant(step.grant);
            } else if (r->raw == 0 && r->ware < rate.size()) {
                ripening.emplace_back(std::uint64_t{minute} * kGoodsMinuteMs + step.ripen_ms, r);
            } else if (r->raw2 == 0 && r->raw < city->goods.size() && r->ware < city->goods.size() && r->output != 0) {
                chains.push_back(
                    Shop{r->raw, r->ware, r->raw_use, r->output, static_cast<std::int64_t>(r->raw_use), 0, true});
            }
        }
    };
    std::uint32_t city_ms = m_sim.m_city_ms;
    out.minutes.reserve(minutes);
    for (std::uint32_t m = 0; m < minutes; ++m) {
        money = player(p).money + net * static_cast<std::int64_t>(m);
        if (!path.empty()) {
            build(money, m);
            money -= spent;
            std::erase_if(ripening, [&](const auto& k) {
                if (k.first > std::uint64_t{m} * kGoodsMinuteMs) {
                    return false;
                }
                rate[k.second->ware][kSteady] += static_cast<std::int64_t>(k.second->output);
                return true;
            });
        }
        broke = money < 0 && net < 0;  // tax_broke's rule at this minute's gold
        struct Traded {
            std::int64_t sold = 0;
            std::int64_t bought = 0;
        };
        std::vector<Traded> traded(rate.size());  // this minute
        for (std::size_t w = 0; w < rate.size(); ++w) {
            rate[w][kExtra] = 0;
        }
        for (const Inflow& in : extra) {
            if (in.from <= m + 1 && m + 1 <= in.until && in.ware < rate.size()) {
                rate[in.ware][kExtra] += in.per_minute;
            }
        }
        for (std::uint32_t ms = 0; ms < kCityTicksPerMinute * kCityTickMs; ms += Simulation::kTickMs) {
            city_ms += Simulation::kTickMs;
            if (city_ms >= kCityTickMs) {
                city_ms -= kCityTickMs;
                // The flows before the city takes its goods, as the producers' goods come before
                // the city tick.
                for (std::size_t w = 0; w < rate.size(); ++w) {
                    const std::int64_t room = std::max(city->capacity, city->goods[w]);
                    const std::int64_t brought = share(w, kExtra);
                    const std::int64_t came =
                        std::int64_t{city->goods[w]} + share(w, kSteady) + share(w, kShips) + brought;
                    std::int64_t stock = std::clamp<std::int64_t>(came, 0, room);
                    // What the room cuts off is the action's first: it brought no more than fits.
                    pool[w] = std::max<std::int64_t>(0, pool[w] + brought - std::max<std::int64_t>(0, came - stock));
                    // The window's rates already hold how the Kontor's settings let trade through; only
                    // the stock and the room bound it (P2.6: keep and limit as now cut half of it).
                    const std::int64_t sold = std::clamp<std::int64_t>(share(w, kSold), 0, stock);
                    stock -= sold;
                    const std::int64_t bought = std::clamp<std::int64_t>(share(w, kBought), 0, room - stock);
                    stock += bought;
                    traded[w].sold += sold;
                    traded[w].bought += bought;
                    city->goods[w] = static_cast<std::uint32_t>(stock);
                }
                for (Shop& k : chains) {
                    k.carried += k.spare;
                    const std::int64_t can = k.carried / kCityTicksPerMinute;
                    k.carried -= can * kCityTicksPerMinute;
                    const std::int64_t used =
                        std::min({can, k.stock ? can : pool[k.raw], std::int64_t{city->goods[k.raw]}});
                    const std::int64_t made =
                        used * static_cast<std::int64_t>(k.output) / static_cast<std::int64_t>(k.raw_use);
                    const std::int64_t room = std::max(city->capacity, city->goods[k.ware]);
                    const std::int64_t added = std::min(made, room - std::int64_t{city->goods[k.ware]});
                    city->goods[k.raw] -= static_cast<std::uint32_t>(used);
                    city->goods[k.ware] += static_cast<std::uint32_t>(std::max<std::int64_t>(0, added));
                    if (!k.stock) {
                        pool[k.raw] -= used;
                        pool[k.ware] += std::max<std::int64_t>(0, added);
                    }
                }
                if (sets_taxes) {
                    retax();
                }
                advance_city(copy, m_buildings, *city, out.running_cost, workers, nullptr);
            }
            advance_houses(copy, m_buildings, Simulation::kTickMs, nullptr);
        }
        ProjectedMinute pm;
        pm.stock = city->goods;
        for (const City::Supply& s : city->supply) {
            pm.ratio.push_back(s.ratio);
        }
        pm.inhabitants = city->inhabitants;
        pm.satisfaction = city->satisfaction;
        pm.taxes = tax_income(*city, m_buildings);
        for (std::size_t w = 0; w < traded.size(); ++w) {
            // At the window's prices: its gold per ton sold and bought.
            const FlowTotals& t = window[w];
            if (t.of(GoodsFlow::Sold) != 0) {
                pm.sold += traded[w].sold * static_cast<std::int64_t>(t.of(GoodsFlow::SoldValue)) /
                           static_cast<std::int64_t>(t.of(GoodsFlow::Sold));
            }
            if (t.of(GoodsFlow::Bought) != 0) {
                pm.trade -= traded[w].bought * static_cast<std::int64_t>(t.of(GoodsFlow::BoughtValue)) /
                            static_cast<std::int64_t>(t.of(GoodsFlow::Bought));
            }
        }
        pm.trade += pm.sold;
        out.minutes.push_back(std::move(pm));
    }
    return out;
}

ActionValue action_value(const CityProjection& with, const CityProjection& without, const Commitment& c) {
    // One rule for every kind of action: the city's gold with it less without it, less its cost now and
    // its running costs a minute (P2.7). The extra inhabitants' taxes are in the gold already.
    ActionValue v;
    const std::size_t n = std::min(with.minutes.size(), without.minutes.size());
    const auto gold = [](const CityProjection& f, std::size_t m) {
        return f.minutes[m].taxes - f.running_cost + f.minutes[m].trade;
    };
    std::int64_t sum = -c.cost;
    v.gold.push_back(sum);
    for (std::size_t m = 0; m < n; ++m) {
        sum += gold(with, m) - gold(without, m) - c.upkeep;
        v.gold.push_back(sum);
        if (v.payback == 0 && sum > 0) {
            v.payback = static_cast<std::uint32_t>(m + 1);
        }
    }
    if (n != 0) {
        const std::vector<std::uint32_t>& a = with.minutes[n - 1].inhabitants;
        const std::vector<std::uint32_t>& b = without.minutes[n - 1].inhabitants;
        for (std::size_t k = 0; k < std::max(a.size(), b.size()); ++k) {
            v.people.push_back(std::int64_t{k < a.size() ? a[k] : 0} - std::int64_t{k < b.size() ? b[k] : 0});
        }
    }
    return v;
}

ActionValue add_value(ActionValue a, const ActionValue& b) {
    a.payback = 0;
    for (std::size_t m = 0; m < a.gold.size(); ++m) {
        a.gold[m] += m < b.gold.size() ? b.gold[m] : 0;
        if (a.payback == 0 && m != 0 && a.gold[m] > 0) {
            a.payback = static_cast<std::uint32_t>(m);
        }
    }
    return a;
}

Extension extend_value(const ActionValue& v, std::uint32_t from, std::uint32_t period,
                       std::optional<std::uint32_t> left) noexcept {
    // A straight line on the action's own effect past what the projection shows, the yardstick's own
    // rule (P2.6), from the mean of the last period so that a tick or a tax step does not set it.
    Extension e;
    if (v.gold.empty()) {
        return e;
    }
    const auto horizon = static_cast<std::uint32_t>(v.gold.size() - 1);
    if (v.payback != 0) {
        e.payback = v.payback;
        return e;
    }
    if (period == 0 || from + period > horizon) {
        e.too_early = true;
        return e;
    }
    e.slope = (v.gold[horizon] - v.gold[horizon - period]) / static_cast<std::int64_t>(period);
    if (e.slope <= 0) {
        return e;
    }
    const std::int64_t past = -v.gold[horizon] / e.slope + 1;  // minutes past the horizon until above zero
    const std::int64_t at = std::int64_t{horizon} + past;
    if (!left || at <= std::int64_t{*left}) {
        e.payback = static_cast<std::uint32_t>(std::min<std::int64_t>(at, std::numeric_limits<std::uint32_t>::max()));
    }
    return e;
}

void add_city_gold(std::vector<std::int64_t>& gold, const CityProjection& f) {
    // Each city adds its own running sum; summing onto gold[m - 1] would drop the cities before.
    std::int64_t sum = 0;
    for (std::size_t m = 1; m < gold.size(); ++m) {
        if (m <= f.minutes.size()) {
            sum += f.minutes[m - 1].taxes - f.running_cost + f.minutes[m - 1].trade;
        }
        gold[m] += sum;
    }
}

}  // namespace o1602::sim::ai
