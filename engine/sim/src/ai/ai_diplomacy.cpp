// SPDX-License-Identifier: GPL-3.0-or-later
// The computers' treaties every 30 s, and the pirates' nest.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

#include "ai_engine.hpp"
#include "ai_view.hpp"

#include "o1602/sim/mission.hpp"
#include "o1602/sim/ships.hpp"

namespace o1602::sim::ai {

namespace {

/// The pirate nest's offer comes again after more than 42 s.
constexpr std::uint64_t kNestOfferMs = 42'000;

}  // namespace

void Engine::diplomacy(AiPlayer& p) {
    if (p.cities < 1) {
        return;
    }
    Diplomacy& d = m_world.diplomacy();
    // The industrialist fights one war at a time (docs/industrialist.md): it remembers
    // another attacker and asks it for peace, whatever its mood.
    remember_attackers(p);
    const bool one_war = industrialist(p) && p.strategy.war_target != kNoPlayer;
    if (p.previous_mood.size() < m_world.players().size()) {
        p.previous_mood.resize(m_world.players().size(), 0);
    }
    for (std::size_t bi = 0; bi < m_world.players().size(); ++bi) {
        const auto b = static_cast<PlayerId>(bi);
        if (b == p.player || teams_bind(m_world, p.player, b)) {
            continue;  // the treaties of fixed teams stay as they are
        }
        const PlayerRole role = m_world.players()[bi].role;
        const Relation& rel = d.relation(p.player, b);
        const auto order = [&](DiplomacyOrder::Kind kind, Treaty value) {
            DiplomacyOrder o;
            o.player = p.player;
            o.partner = b;
            o.kind = kind;
            o.value = value;
            execute(o);
        };
        if (role == PlayerRole::Computer) {
            // Computers always trade with each other. The original's never touch their peace;
            // Open1602's improved computers offer peace to a computer they do not mind (mood not
            // below 0 and not falling) and sign one unless they are angry (war among computers
            // comes with their war plans).
            // Improved computers at war trade only once the war is over: with peace signed, not
            // just offered, since until then their towers and ships still fire on each other.
            const bool at_war = rivals() && d.hostile(p.player, b);
            if (rel.trade == Treaty::None && !at_war) {
                order(DiplomacyOrder::Kind::Trade, Treaty::Offered);
            } else if (rel.trade == Treaty::Received && !at_war) {
                order(DiplomacyOrder::Kind::Trade, Treaty::Signed);
            }
            if (rivals() && m_world.player(b) != nullptr && m_world.player(b)->status == PlayerStatus::Playing) {
                const std::int32_t m = regard(p, b);
                const std::int32_t prev = p.previous_mood[bi];
                const std::uint8_t st = stance_of(p, b);
                const bool waging = p.strategy.war_target == b;  // its own war plan: no peace
                if (!waging && rel.peace == Treaty::None &&
                    (one_war || (m >= prev && m >= 0 && st != stance::kPressure && st != stance::kHostile))) {
                    order(DiplomacyOrder::Kind::Peace, Treaty::Offered);
                    log(p, "offers peace to computer %u (mood %d)", b, m);
                } else if (!waging && rel.peace == Treaty::Received &&
                           (m > -20 || appeasing(b, p.player) || industrialist(p))) {
                    // Open1602: an appeased aggressor's offer is signed whatever the mood: the war
                    // was its. The industrialist signs any while it has no war of its own to finish.
                    order(DiplomacyOrder::Kind::Peace, Treaty::Signed);
                    log(p, "signs peace with computer %u (mood %d)", b, m);
                }
                p.previous_mood[bi] = m;
            }
            continue;
        }
        if (role != PlayerRole::Human) {
            continue;
        }
        const std::int32_t m = regard(p, b);
        const std::int32_t prev = p.previous_mood[bi];
        const bool waging = rivals() && p.strategy.war_target == b;  // its own war plan: no peace
        switch (rel.peace) {
            case Treaty::None:
                if (!waging && (one_war || (m >= prev && m > 20))) {
                    order(DiplomacyOrder::Kind::Peace, Treaty::Offered);
                }
                break;
            case Treaty::Offered:
            case Treaty::Signed:
                if (industrialist(p)) {
                    break;  // no war or bribe from mood: it fights for a reason (war_motive)
                }
                if (m < -90 || prev - m > 60) {
                    // Open1602: the aggressor declares no war from mood (stage_attack), it still bribes.
                    if (stronger(p, b)) {
                        if (aggressor(p) || d.war_barred(p.player, b, now_ms())) {
                            break;
                        }
                        log(p, "declares war on player %u (mood %d)", b, m);
                        order(DiplomacyOrder::Kind::Peace, Treaty::None);
                        subsidy(p, 3);
                    } else {
                        PlayerId pirates = kNoPlayer;
                        for (std::size_t i = 0; i < m_world.players().size(); ++i) {
                            if (m_world.behaviour(m_world.players()[i]) == FactionBehaviour::Pirates) {
                                pirates = static_cast<PlayerId>(i);
                            }
                        }
                        Player& pl = player(p);
                        if (pirates != kNoPlayer) {
                            const std::uint32_t price = pirate_bribe_price(m_world, pirates, p.player, b);
                            if (static_cast<std::int64_t>(price) < std::int64_t{pl.money} - 9000) {
                                d.add_event(pirates, p.player, DiplomacyEventType::BribedBy, now_ms());
                                d.add_event(pirates, b, DiplomacyEventType::BribedAgainst, now_ms());
                                pl.money = money_plus(pl.money, -std::int64_t{price});
                            }
                        }
                    }
                }
                break;
            case Treaty::Received:
                if ((m > -20 || industrialist(p)) && !waging) {
                    order(DiplomacyOrder::Kind::Peace, Treaty::Signed);
                    // Ships on missions against b come home.
                    for (ShipNote& n : p.ships) {
                        if (n.mission == 0) {
                            continue;
                        }
                        // The parameter names a player from the landing to its end (7 to 9), an island for a
                        // scout (10), a fetch or a defense, and else a city.
                        const City* c = param_city(n.param);
                        const bool at_city = (n.mission != 2 && n.mission < kMissionLanding) ||
                                             n.mission == kMissionBreach || n.mission == kMissionTakeover;
                        const bool against =
                            (n.mission == kMissionStage || n.mission == kMissionSurprise) ? n.param >> 24 == b
                            : at_city ? c != nullptr && c->owner == b
                                      : n.mission >= kMissionLanding && n.mission <= 9 && (n.param & 0xFF) == b;
                        if (Ship* s = m_world.ship(n.id); against && s != nullptr) {
                            mission_end(p, *s, n, "peace signed");
                        }
                    }
                }
                break;
        }
        if (d.relation(p.player, b).peace == Treaty::Signed) {
            const Treaty trade = d.relation(p.player, b).trade;
            if (trade == Treaty::None) {
                // Open1602 (B2): the largest of the partner's cities the computer knows of.
                std::uint32_t largest = 0;
                for (const City* c : view(p).seen_cities(b)) {
                    largest = std::max(largest, population(*c));
                }
                const std::uint32_t roll = (rng().next() & 63U) + 40U;
                if (logging() && !sees_all(p.player)) {
                    std::uint32_t all = 0;
                    for (const City& c : m_world.cities()) {  // ai-view: Buchung: the log's whole count
                        all = c.owner == b ? std::max(all, population(c)) : all;
                    }
                    if ((largest > roll) != (all > roll)) {
                        log(p, "seen cities: partner %u largest %u (all %u), trade offer %d", unsigned{b}, largest, all,
                            largest > roll ? 1 : 0);
                    }
                }
                // The industrialist offers trade broadly and reopens it once peace is signed, whatever
                // the mood, unless the partner ended a treaty lately.
                const bool offers =
                    industrialist(p) ? largest != 0 && !ended_trade(p, b) : m >= prev && m > -10 && largest > roll;
                if (offers) {
                    order(DiplomacyOrder::Kind::Trade, Treaty::Offered);
                }
            } else if (trade == Treaty::Offered || trade == Treaty::Signed) {
                if (m <= -56 && !industrialist(p)) {
                    order(DiplomacyOrder::Kind::Trade, Treaty::None);
                    continue;  // the mood is not remembered after this
                }
            } else if (trade == Treaty::Received && (m > -21 || industrialist(p))) {
                order(DiplomacyOrder::Kind::Trade, Treaty::Signed);
                continue;
            }
        }
        p.previous_mood[bi] = m;
    }
}

// ---------------------------------------------------------------------------------------------
// The pirates' nest (every 10 s)

void Engine::pirate_step(AiPlayer& p) {
    if (!pirates_enabled(m_world, m_sim.rules())) {
        return;  // no pirates
    }
    // Only once some player has grown.
    if (pirate_max_ships(m_world) <= 1) {
        return;
    }
    const std::vector<Ship*> ships = own_ships(p);
    if (ships.empty()) {
        return;
    }
    // A nest, and with Rules::pirate_nests one for every four players (the original founds one).
    if (view(p).own_city_count() < pirate_nests(m_world, m_sim.rules())) {
        if (!p.settle.active && p.stack.empty() && now_ms() - p.settle.last_ms > 36'000) {
            free_colony_cargo(p, *ships.front(), false);
            p.settle.ship = ships.front()->id;
            p.settle.need = 150;
            p.settle.floor = 0;
            p.settle.active = true;
            p.settle.pass = 1;
            pick_island(p);
        }
    }
    run_task(p);
}

void Engine::pirate_develop(AiPlayer& p) {
    // Pirate task 5: every 42 s the nest offers its most valuable goods, and only then
    // the pirates build: houses, a hunter, a fisher and four towers.
    pop(p);
    if (now_ms() - p.refresh_ms <= kNestOfferMs) {
        return;
    }
    City* c = current_city(p);
    if (c == nullptr) {
        return;
    }
    pirate_nest_offer(m_world, m_buildings, *c);
    p.refresh_ms = now_ms();
    const CityPlan* r = current_plan(p);
    if (r == nullptr || r->slots[kSlotPirateTower].count >= 4) {
        return;
    }
    const auto house = [&](std::uint32_t building, std::uint32_t n) {
        if (r->slots[kSlotPirateHouses].count >= n || r->slots[kSlotPirateHouses].attempts >= 2) {
            return false;
        }
        const assets::BuildingType* b = by_id(building);
        if (b == nullptr) {
            return false;
        }
        if (push(p, kPirateHouses, false)) {
            start_search(p, *b, kSlotPirateHouses, false);
        }
        return true;
    };
    const std::uint32_t first = (rng().next() & 1U) != 0 ? id::kPirateHouse2 : id::kPirateHouse1;
    if (house(first, 5) || house(id::kPirateHouse3, 6) || need(p, kSlotHunter, 1) || need(p, kSlotFisher, 1)) {
        return;
    }
    need_tower(p, 2, 4);
}

}  // namespace o1602::sim::ai
