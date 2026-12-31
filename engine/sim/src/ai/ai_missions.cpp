// SPDX-License-Identifier: GPL-3.0-or-later
// The computers' ship missions: boarding, sailing, landing and coming home, with the logistics every
// 10 s.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <optional>

#include "ai_engine.hpp"
#include "ai_view.hpp"
#include "ai_war.hpp"

#include "o1602/sim/combat.hpp"
#include "o1602/sim/mission.hpp"
#include "o1602/sim/ships.hpp"

namespace o1602::sim::ai {

void Engine::buy_pirate_peace(AiPlayer& p) {
    // With more than 10,000 gold and a price above 1000.
    PlayerId pirates = kNoPlayer;
    for (std::size_t i = 0; i < m_world.players().size(); ++i) {
        if (m_world.behaviour(m_world.players()[i]) == FactionBehaviour::Pirates) {
            pirates = static_cast<PlayerId>(i);
        }
    }
    if (pirates == kNoPlayer) {
        return;
    }
    const std::uint32_t price = pirate_peace_price(m_world, pirates, p.player);
    Player& pl = player(p);
    if (price > 1000 && static_cast<std::int64_t>(price) < std::int64_t{pl.money} - 9000) {
        m_world.diplomacy().add_event(pirates, p.player, DiplomacyEventType::PeaceBought, now_ms());
        pl.money = money_plus(pl.money, -std::int64_t{price});
    }
}

bool Engine::attack_move_for(const Ship& s, std::uint8_t mission) const {
    // Raids, attacks and landings: improved computers' ships fight on the way only by such an
    // order, as a player's do; the original's engage on their own. A ship with soldiers aboard
    // sails on to land them by a plain move, as a player steers a troop ship: it neither chases
    // nor fires on the way (only an ordered target is fought), so it does not stop at every
    // hostile ship near its way.
    return rivals() && (mission == 3 || mission == 5 || mission == 7) && soldiers_aboard(s) == 0;
}

void Engine::ship_send(AiPlayer& p, Ship& s, const Target& t, std::uint8_t mission, std::uint32_t param) {
    ShipOrder order;
    order.player = p.player;
    order.ship = s.id;
    order.target = t;
    order.attack_move = attack_move_for(s, mission);
    execute(order);
    ShipNote& n = note(p, s.id);
    n.mission = mission;
    n.param = param;
    n.counter = 10;
    n.patrol = false;
    n.supply = false;
}

City* Engine::param_city(std::uint32_t param) {
    // The city a mission's parameter names (city_param).
    return city(static_cast<std::uint16_t>(param >> 8), static_cast<std::uint8_t>(param & 0xFF));
}

std::vector<Engine::AttackReach> Engine::attack_reaches(const AiPlayer& p, PlayerId owner) const {
    std::vector<AttackReach> out;
    for (const City& c : m_world.cities()) {
        if (c.owner != owner) {
            continue;
        }
        const auto targets = attack_targets(c);
        if (!targets.empty()) {
            out.push_back({c.island, attack_reach(p, c.island, owner, targets)});
        }
    }
    return out;
}

bool Engine::lands_toward(const AiPlayer& p, std::int32_t x, std::int32_t y,
                          const std::vector<AttackReach>& reaches) const {
    // Whether soldiers unloaded at world tile (x, y) (Military::landing_cell) stand where they get
    // to a target of one of `reaches`: on its island, and joined to it over land.
    const auto cell = m_sim.military().landing_cell_at(x, y, p.player);
    if (!cell) {
        return false;
    }
    const std::uint16_t island = m_sim.combat().land().island_at(cell->first / 2, cell->second / 2);
    return std::ranges::any_of(reaches, [&](const AttackReach& r) {
        if (r.island != island) {
            return false;
        }
        const WorldIsland& isl = island_of(island);
        const std::int32_t lx = cell->first / 2 - static_cast<std::int32_t>(isl.x);
        const std::int32_t ly = cell->second / 2 - static_cast<std::int32_t>(isl.y);
        return isl.map.contains(lx, ly) &&
               r.reach[static_cast<std::size_t>(ly) * isl.map.width() + static_cast<std::size_t>(lx)] != 0;
    });
}

bool Engine::lands_on_target(const AiPlayer& p, const Ship& s, PlayerId owner) const {
    if (!m_sim.military().landing_cell(s)) {
        return true;  // no landing at all: the unload refuses, as before
    }
    return lands_toward(p, static_cast<std::int32_t>(s.x), static_cast<std::int32_t>(s.y), attack_reaches(p, owner));
}

std::optional<Target> Engine::target_landing_water(const AiPlayer& p, const Ship& s, PlayerId owner) const {
    // The open water nearest to the ship, within its unload range, from which soldiers land where
    // they get to a city of `owner` (lands_toward).
    const auto range = static_cast<std::int32_t>(m_world.balance().castle_unload_range);
    const SeaMap& sea = m_sim.fleet().sea();
    const auto x0 = static_cast<std::int32_t>(s.x);
    const auto y0 = static_cast<std::int32_t>(s.y);
    const std::vector<AttackReach> reaches = attack_reaches(p, owner);
    for (std::int32_t r = 1; r <= range; ++r) {
        for (std::int32_t dy = -r; dy <= r; ++dy) {
            for (std::int32_t dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dy)) == r && sea.sailable(x0 + dx, y0 + dy) &&
                    lands_toward(p, x0 + dx, y0 + dy, reaches)) {
                    return Target::position(static_cast<std::uint32_t>(x0 + dx), static_cast<std::uint32_t>(y0 + dy));
                }
            }
        }
    }
    return std::nullopt;
}

void Engine::mission_end(AiPlayer& p, Ship& s, ShipNote& n, const char* why) {
    // Home with the troops, or stop.
    if (n.mission == 3 || n.mission == 4) {
        ShipOrder stop;
        stop.player = p.player;
        stop.ship = s.id;
        execute(stop);
        n.mission = 0;
        n.param = 0;
        n.counter = 0;
        return;
    }
    if (n.mission == kMissionStage || n.mission == kMissionSurprise) {
        log(p, "ship %u withdraws from surprise attack on player %u: %s (mission %u, %u aboard)", s.id, n.param >> 24,
            why != nullptr ? why : "called off", n.mission, soldiers_aboard(s));
        // Back to where the next party boards (staging_city), the castle port as the case may be.
        if (const City* port = staging_city(p)) {
            ship_send(p, s, Target::city_of(port->island, port->index), 2, 0);
            return;
        }
    }
    if (n.mission >= 5 && n.mission <= 9) {
        log(p, "ship %u calls its attack off (mission %u, %u soldiers aboard)", s.id, n.mission, soldiers_aboard(s));
    }
    if (City* home = home_city(p)) {
        ship_send(p, s, Target::city_of(home->island, home->index), 2, 0);
        return;
    }
    n.mission = 0;
    n.param = 0;
    n.counter = 0;
}

std::vector<std::uint32_t> Engine::boarders(const AiPlayer& p, const City& at) {
    // The soldiers near the city's Kontor that are not headed into a building.
    std::vector<std::uint32_t> out;
    for (const Soldier* soldier : soldiers_near(p.player, at, 8, 16)) {
        if (soldier->target.kind != Target::Kind::Building) {
            out.push_back(soldier->id);
        }
    }
    return out;
}

std::size_t Engine::board(AiPlayer& p, Ship& s, const City& at, std::uint32_t max) {
    SoldierOrder order;
    order.player = p.player;
    order.target = Target::other_ship(s.id);
    // Open1602 (issue 1210): the first of the list may stand where no way leads to the ship, and
    // got the order again and again while others stood beside it.
    std::vector<std::uint32_t> near = boarders(p, at);
    if (rivals()) {
        near.clear();
        for (const Soldier* u : soldiers_near(p.player, at, 8, SIZE_MAX)) {
            if (u->target.kind != Target::Kind::Building) {
                near.push_back(u->id);
            }
        }
        near = reaching(p, s, at.island, near);
    }
    for (const std::uint32_t id : near) {
        // Open1602: not the soldiers on their way aboard another ship of the computer's that
        // takes troops on board (missions 1 and 5), as a convoy's ships board at once: each would call
        // them over to itself in turn, and none got on. A ship gone, sinking or on another
        // mission frees them.
        if (const Soldier* u = m_world.soldier(id);
            rivals() && u != nullptr && u->target.kind == Target::Kind::Ship && u->target.ship != s.id) {
            const Ship* other = m_world.ship(u->target.ship);
            const auto on = std::ranges::find(p.ships, u->target.ship, &ShipNote::id);
            if (other != nullptr && !other->sinking && other->owner == p.player && on != p.ships.end() &&
                (on->mission == 1 || on->mission == 5 || on->mission == kMissionStage)) {
                continue;
            }
        }
        order.soldiers.push_back(id);
    }
    order.soldiers = fitting(s, std::move(order.soldiers), max);
    if (!order.soldiers.empty()) {
        execute(order);
    }
    return order.soldiers.size();
}

bool Engine::move_to_board(AiPlayer& p, Ship& s, ShipNote& n, const City& home) {
    // Open1602 (BD): to water from which the soldiers at the Kontor can go on board. The mission
    // and its counter go on, so a ship that finds no boarding there still ends its mission.
    const std::vector<std::uint32_t> soldiers = boarders(p, home);
    if (soldiers.empty()) {
        return false;
    }
    const auto water = boarding_water(p, s, home, soldiers);
    if (!water || (water->x == s.x && water->y == s.y)) {
        return false;
    }
    log(p, "ship %u moves to %u,%u: no cell walkable to the Kontor lies within boarding range", s.id, water->x,
        water->y);
    const std::uint8_t counter = n.counter;
    ship_send(p, s, *water, n.mission, n.param);
    n.counter = static_cast<std::uint8_t>(counter - 1);
    return true;
}

void Engine::troops_home(AiPlayer& p, ShipNote& n) {
    // Open1602 (feedback 16, K4): a ship left without a mission with soldiers aboard (a breach
    // with too few, an unload that failed) takes them home and unloads them there; before, it was
    // taken for supply runs with the soldiers aboard. Boarding happens only in missions 1 and 5.
    Ship* s = m_world.ship(n.id);
    if (s == nullptr || s->held || s->repairing || ship_moving(*s) || s->id == p.settle.ship ||
        s->id == p.settle.plan_ship || soldiers_aboard(*s) == 0) {
        return;
    }
    // In a war on an enemy team to the port its attacks start from (fetch_garrisons).
    const PlayerId enemy = p.strategy.war_target;
    const City* home = enemy != kNoPlayer && team_enemies(m_world, p.player, enemy)       ? attack_port(p)
                       : aggressor(p) && !player(p).scenario.has(scenario_flag::kPassive) ? staging_city(p)
                                                                                          : home_city(p);
    if (home == nullptr) {
        return;
    }
    if (!ship_at_city(*s, *home)) {
        if (n.cooldown > 0) {
            --n.cooldown;  // turned for a safe port on its way (ships_midroute): held there
            return;
        }
        // Open1602: not into a danger off home it does not outgun; it waits for it to leave. Only the
        // danger off home counts: one beside the ship sinks it if it waits there.
        const std::uint32_t danger = rivals() ? danger_near(p, city_point(*home)) : 0;
        if (danger != 0 && ship_strength(health128(*s), s->cannons) <= danger) {
            log(p, "ship %u waits with %u soldiers aboard: a danger it does not outgun", s->id, soldiers_aboard(*s));
            return;
        }
        log(p, "ship %u has %u soldiers aboard and no mission: home to unload them", s->id, soldiers_aboard(*s));
        ship_send(p, *s, Target::city_of(home->island, home->index), 2, 0);
        return;
    }
    UnloadOrder order;
    order.player = p.player;
    order.ship = s->id;
    execute(order);
}

void Engine::missions(AiPlayer& p) {
    for (ShipNote& n : p.ships) {
        if (n.mission == 0) {
            if (rivals()) {
                troops_home(p, n);
            }
            continue;
        }
        Ship* s = m_world.ship(n.id);
        const bool surprise = n.mission == kMissionStage || n.mission == kMissionSurprise;
        if (s == nullptr || ((s->held || s->repairing) && !(surprise && p.strategy.raid_until_ms != 0))) {
            continue;
        }
        if (surprise) {
            const City* t = param_city(n.param);
            const char* why = t == nullptr || t->owner != n.param >> 24 || !city_known(p, *t) ? "target lost"
                              : !surprise_target(p, t->owner)                                 ? "no longer a target"
                              : p.strategy.war_target != kNoPlayer                            ? "at war elsewhere"
                              : !healthy(*s)                                                  ? "ship damaged"
                                             : raid_stop(p, n.mission == kMissionStage);
            if (why != nullptr) {
                mission_end(p, *s, n, why);
                continue;
            }
        }
        if (s->held || s->repairing || ship_moving(*s)) {
            continue;
        }
        const Target target = s->order;
        bool arrived = !target.empty();
        if (target.kind == Target::Kind::City) {
            const City* c = city(target.island, target.city);
            arrived = c != nullptr && ship_at_city(*s, *c);
        }
        if (!arrived) {
            if (n.counter == 0 || target.empty()) {
                mission_end(p, *s, n);
                continue;
            }
            --n.counter;
            ShipOrder again;
            again.player = p.player;
            again.ship = s->id;
            again.target = target;
            execute(again);
            continue;
        }
        switch (n.mission) {
            case 1: {
                // Troops at home for a colony.
                const City* home = home_city(p);
                std::uint32_t room = free_berths(*s);
                if (rivals() && home != nullptr) {
                    // Open1602: only the soldiers beyond home's own defence (home_keeps) go aboard,
                    // counted again at each boarding, as more enemies may have landed at home.
                    if (const std::uint32_t keeps = home_keeps(p, *home); keeps != 0) {
                        const std::size_t near = boarders(p, *home).size();
                        room = std::min(room, near > keeps ? static_cast<std::uint32_t>(near - keeps) : 0U);
                    }
                }
                if (home != nullptr && soldiers_aboard(*s) < 2 && n.counter != 0 && room != 0) {
                    if (rivals() && move_to_board(p, *s, n, *home)) {
                        break;
                    }
                    board(p, *s, *home, room);
                    --n.counter;
                    break;
                }
                const City* colony = param_city(n.param);
                if (soldiers_aboard(*s) != 0 && colony != nullptr && colony->owner == p.player) {
                    ship_send(p, *s, Target::city_of(colony->island, colony->index), 2, 0);
                } else {
                    n.mission = 0;
                }
                break;
            }
            case 2: {
                // Open1602 (F5): at a city whose landing cell is cut off, first to a beach of the city,
                // with soldiers aboard to land there.
                const City* at = target.kind == Target::Kind::City ? city(target.island, target.city) : nullptr;
                if (rivals() && at != nullptr && at->owner == p.player && soldiers_aboard(*s) != 0) {
                    if (const auto shore = landing_shore(p, *s, *at)) {
                        log(p, "ship %u lands off %u,%u: the landing cell is cut off from the city", s->id, shore->x,
                            shore->y);
                        ship_send(p, *s, *shore, 2, 0);
                        break;
                    }
                }
                UnloadOrder order;
                order.player = p.player;
                order.ship = s->id;
                execute(order);
                n.mission = 0;
                n.param = 0;
                n.counter = 0;
                break;
            }
            case kMissionStage:
            case 5: {
                // Troops for an attack.
                const City* home = surprise ? staging_city(p) : rivals() ? port_of(p, *s) : home_city(p);
                const std::uint32_t aboard = soldiers_aboard(*s);
                if (home != nullptr && n.counter != 0 && free_berths(*s) != 0) {
                    // Open1602 (issue 1210): some of the soldiers stay at home (attack_keeps).
                    const std::uint32_t room =
                        rivals() && !surprise ? attack_room(p, *s, *home, n.param) : free_berths(*s);
                    if (rivals() && move_to_board(p, *s, n, *home)) {
                        break;
                    }
                    // Those called from their posts to the port (start_attack) are waited for.
                    const bool gathering = rivals() && !surprise && walking_to_port(p.player, *home) != 0;
                    std::size_t before = room != 0 ? soldiers_near(p.player, *home, 8, 16).size() : 0;
                    if (room != 0) {
                        const std::size_t called = board(p, *s, *home, room);
                        // The others cannot reach it, or fit into no half-filled hold.
                        before = rivals() && (!surprise || units_per_hold(*s, *m_sim.m_figures) > 1) ? called : before;
                    }
                    --n.counter;
                    // Open1602: soldiers still on their way aboard are waited for too: off a ship
                    // moved to where they can board it (move_to_board) they leave the Kontor's
                    // reach, and the ship called its attack off with the first three aboard, ten
                    // times in a row (probe p5).
                    // A stage ship can arrive before the gathering order reaches the port.
                    // Only wait for this rally or this ship, within the same boarding counter.
                    const Target rally = surprise && home->warehouse_x && home->warehouse_y
                                             ? port_rally(island_of(home->island), *home)
                                             : Target{};
                    const bool walking = rivals() && std::ranges::any_of(m_world.soldiers(), [&](const Soldier& u) {
                                             return u.owner == p.player && !u.away() &&
                                                    ((u.target.kind == Target::Kind::Ship && u.target.ship == s->id) ||
                                                     (!rally.empty() && u.island == home->island && u.target == rally));
                                         });
                    if (before == 0 && walking) {
                        log(p, "ship %u waits for the soldiers walking aboard (%u aboard, %u tries left)", s->id,
                            aboard, unsigned{n.counter});
                    }
                    if (before != 0 || walking || gathering) {
                        break;
                    }
                }
                const City* t = param_city(n.param);
                if (surprise) {
                    const auto beach = surprise_beach(p, *t);
                    const char* why = aboard < kRaidParty                                       ? "too few aboard"
                                      : view(p).seen_soldiers_on(t->owner, t->island) >= aboard ? "defenders"
                                      : !beach                                                  ? "no open beach"
                                                                                                : nullptr;
                    if (logging() && aboard < kRaidParty && home) {
                        unsigned spots = 0, buildings = 0, enemies = 0, ships = 0, other = 0;
                        for (const Soldier& u : m_world.soldiers()) {  // ai-view: Buchung: log only
                            if (u.owner != p.player || u.island != home->island || u.away()) {
                                continue;
                            }
                            switch (u.target.kind) {
                                case Target::Kind::Spot:
                                    ++spots;
                                    break;
                                case Target::Kind::Building:
                                    ++buildings;
                                    break;
                                case Target::Kind::Soldier:
                                    ++enemies;
                                    break;
                                case Target::Kind::Ship:
                                    ++ships;
                                    break;
                                default:
                                    ++other;
                                    break;
                            }
                        }
                        log(p, "surprise ship %u short at %u: spot %u building %u soldier %u ship %u other %u", s->id,
                            home->island, spots, buildings, enemies, ships, other);
                    }
                    if (why != nullptr) {
                        mission_end(p, *s, n, why);
                        break;
                    }
                    log(p, "ship %u stages surprise landing against player %u with %u soldiers", s->id, t->owner,
                        aboard);
                    ship_send(p, *s, *beach, kMissionSurprise, n.param);
                    break;
                }
                // Open1602: a ship of a convoy (start_attack) is judged with the others: their
                // soldiers together (shell_towers).
                const bool convoy = rivals() && std::ranges::any_of(p.ships, [&](const ShipNote& o) {
                                        return o.id != n.id && o.param == n.param &&
                                               (o.mission == 5 || o.mission == 6) && m_world.ship(o.id) != nullptr;
                                    });
                if ((aboard > kFewSoldiers || (convoy && aboard != 0)) && t != nullptr) {
                    n.mission = 6;
                    plan_landing(p, *s, n);
                } else if (aboard != 0 && home != nullptr) {
                    log(p, "ship %u calls its attack off (too few soldiers: %u aboard)", s->id, aboard);
                    ship_send(p, *s, Target::city_of(home->island, home->index), 2, 0);  // S-101: home, not a stray ref
                } else {
                    mission_end(p, *s, n);
                }
                break;
            }
            case 3: {
                // Open1602: a shelling of an outpost (raid_outpost) ends with the
                // war or the outpost, so that the ship is free for freight again; the original's
                // stayed on it for good.
                const City* t = param_city(n.param);
                if (rivals() && (t == nullptr || t->owner == p.player ||
                                 m_world.diplomacy().relation(p.player, t->owner).peace == Treaty::Signed)) {
                    mission_end(p, *s, n);
                }
                break;
            }
            case 6:
                plan_landing(p, *s, n);
                break;
            case kMissionSurprise:
            case 7:
            case 8:
            case 9: {
                const PlayerId owner = static_cast<PlayerId>(surprise ? n.param >> 24 : n.param & 0xFF);
                if (surprise) {
                    const City& t = *param_city(n.param);
                    const auto cell = m_sim.military().landing_cell(*s);
                    const auto aboard = soldiers_aboard(*s);
                    const char* why = !cell                                                 ? "no landing cell"
                                      : aboard < kRaidParty                                 ? "too few aboard"
                                      : view(p).seen_soldiers_on(owner, t.island) >= aboard ? "defenders"
                                      // A raid goes for markets only (attack_orders): none left, nothing to raid.
                                      : market_count(t, false) == 0 && !conquest_ready(p)               ? "no market"
                                      : !towers_over_way(p, t, cell->first, cell->second, true).empty() ? "towers"
                                      : !lands_toward(p, s->x, s->y,
                                                      {{t.island, attack_reach(p, t.island, owner, attack_targets(t))}})
                                          ? "cut off"
                                          : nullptr;
                    if (why != nullptr) {
                        mission_end(p, *s, n, why);
                        break;
                    }
                }
                // Open1602: a convoy's ships (shell_towers) unload together, once none of them is
                // still under way to the beach, after their tries (every 10 s) only when the
                // soldiers aboard storm the towers alone; else the whole convoy calls it off, no
                // ships one by one.
                if (rivals() && n.mission == kMissionLanding && std::ranges::any_of(p.ships, [&](const ShipNote& o) {
                        const Ship* os = m_world.ship(o.id);
                        return o.id != n.id && o.mission == kMissionLanding && o.param == n.param && os != nullptr &&
                               !os->sinking && soldiers_aboard(*os) != 0 && ship_moving(*os);
                    })) {
                    if (n.counter != 0) {
                        --n.counter;
                        break;
                    }
                    if (storms_alone(p, *s, owner)) {
                        log(p, "ship %u lands alone: the others still under way, its %u soldiers enough for the towers",
                            s->id, soldiers_aboard(*s));
                    } else {
                        log(p,
                            "ship %u calls the convoy's landing off: the others still under way, its %u soldiers "
                            "too few for the towers",
                            s->id, soldiers_aboard(*s));
                        const std::uint32_t param = n.param;
                        for (ShipNote& o : p.ships) {
                            if (o.mission == kMissionLanding && o.param == param) {
                                if (Ship* os = m_world.ship(o.id)) {
                                    mission_end(p, *os, o);
                                }
                            }
                        }
                        break;
                    }
                }
                if (m_world.diplomacy().relation(p.player, owner).peace != Treaty::Signed && rivals() &&
                    !lands_on_target(p, *s, owner)) {
                    // Open1602 (feedback 16, K3): the soldiers would land on the nearest walkable
                    // cell, an islet in front of the beach; the ship moves to water from which they
                    // land on an island of the target, or the landing is called off.
                    if (const auto water = target_landing_water(p, *s, owner); water && n.counter != 0) {
                        log(p, "ship %u moves to %u,%u: its landing cell lies on an island without a city of player %u",
                            s->id, water->x, water->y, owner);
                        const std::uint8_t counter = n.counter;
                        ship_send(p, *s, *water, n.mission, n.param);
                        n.counter = static_cast<std::uint8_t>(counter - 1);
                    } else {
                        mission_end(p, *s, n);
                    }
                    break;
                }
                if (surprise || m_world.diplomacy().relation(p.player, owner).peace != Treaty::Signed) {
                    log(p, "ship %u lands %u soldiers against player %u", s->id, soldiers_aboard(*s), owner);
                    if (p.strategy.war_target == owner) {
                        p.strategy.war_fails = 0;  // a landing is progress: the fight takes its time
                    }
                    UnloadOrder order;
                    order.player = p.player;
                    order.ship = s->id;
                    std::uint32_t first_id = 0;
                    if (logging() && rivals()) {
                        for (const Soldier& u : m_world.soldiers()) {
                            first_id = std::max(first_id, u.id + 1);
                        }
                    }
                    const bool raid = surprise && (p.strategy.raid_until_ms != 0 || !conquest_ready(p));
                    const bool open = m_world.diplomacy().relation(p.player, owner).peace != Treaty::Signed;
                    const std::uint32_t aboard = soldiers_aboard(*s);
                    const bool landed = execute(order).accepted;
                    if (surprise) {
                        if (!landed) {
                            mission_end(p, *s, n, "unload refused");
                            break;
                        }
                        // Open1602: against a rival already at war (one that declared, or ignores its
                        // peace offer) it takes the war up without a declaration (start_war).
                        log(p,
                            open ? "takes up the open war on player %u (%s, ship %u)"
                                 : "declares war on player %u (surprise %s, ship %u)",
                            owner, raid ? "raid" : "conquest", s->id);
                        start_war(p, owner);
                        p.strategy.raid = raid;
                        if (p.strategy.raid_until_ms != 0) {
                            p.strategy.war_check_ms = p.strategy.raid_until_ms;
                        }
                    }
                    // Open1602: not when nobody got off (it sent the same ship there again 12 times): the next
                    // one would not either, so the city is left be at once.
                    if (soldiers_aboard(*s) < aboard) {
                        forget_attack_tries(p, owner);
                    } else if (rivals()) {
                        // The city of its last attack on that player (start_attack).
                        auto& tries = p.strategy.attack_tries;
                        const auto last = std::find_if(tries.rbegin(), tries.rend(), [&](const auto& e) {
                            const City* c = param_city(e.first);
                            return c != nullptr && c->owner == owner;
                        });
                        if (last != tries.rend()) {
                            const std::uint32_t key = last->first;
                            tries.insert(tries.end(), kAttackTries, {key, std::max<std::uint64_t>(now_ms(), 1)});
                        }
                    }
                    if (logging() && rivals()) {
                        log_landing(p, *s, first_id, owner);
                    }
                    n.mission = 0;
                    n.param = 0;
                } else {
                    mission_end(p, *s, n);
                }
                break;
            }
            case kMissionBreach: {
                // Open1602: shooting a gap into a walled coast for a landing (breach).
                const City* t = param_city(n.param);
                if (t == nullptr || t->owner == p.player ||
                    m_world.diplomacy().relation(p.player, t->owner).peace == Treaty::Signed) {
                    log(p, "ship %u ends its breach: no war with the city any more", s->id);
                    n.mission = 0;
                    n.param = 0;
                    n.counter = 0;
                    break;
                }
                const auto gap = landing_beach(p, *t);
                if (gap && !(rivals() && !covering_towers(p, *t, *gap).empty())) {
                    log(p, "ship %u: the wall of city %u/%u is open at %d,%d", s->id, t->island, t->index, gap->first,
                        gap->second);
                    if (soldiers_aboard(*s) > kFewSoldiers) {
                        ship_send(p, *s, water_near(t->island, gap->first, gap->second), kMissionLanding, t->owner);
                    } else {
                        n.mission = 0;
                        n.param = 0;
                        n.counter = 0;
                    }
                    break;
                }
                const auto wall = breach_target(p, *t, s);
                if (!wall || n.counter == 0 || !healthy(*s)) {
                    log(p, "ship %u ends its breach of city %u/%u (%s)", s->id, t->island, t->index,
                        !wall            ? "no wall left to shoot"
                        : n.counter == 0 ? "no tries left"
                                         : "damaged");
                    if (soldiers_aboard(*s) != 0) {
                        mission_end(p, *s, n);
                    } else {
                        n.mission = 0;
                        n.param = 0;
                        n.counter = 0;
                    }
                    break;
                }
                // A ship still sailing does not come here (ship_moving), so the tries count the shots.
                const Target at = Target::building(t->island, static_cast<std::uint32_t>(wall->first),
                                                   static_cast<std::uint32_t>(wall->second));
                const std::uint8_t tries = n.counter;
                shell(p, *s, at, n.param);
                n.counter = static_cast<std::uint8_t>(tries - 1);
                break;
            }
            case kMissionFetch:
                fetch_aboard(p, *s, n);
                break;
            case kMissionTakeover:
                takeover(p, *s, n);
                break;
            case 10: {
                // An improved computer's scout at the island: it explores, then is free again.
                ExploreOrder order;
                order.player = p.player;
                order.ship = s->id;
                execute(order);
                n.mission = 0;
                n.param = 0;
                n.counter = 0;
                break;
            }
            default:
                break;
        }
    }
}

std::optional<Target> Engine::surprise_beach(const AiPlayer& p, const City& t) const {
    // Check the actual unload cell and every objective before committing a ship to a defended coast.
    const auto beach = landing_beach(p, t);
    if (!beach) {
        return std::nullopt;
    }
    const Target water = water_near(t.island, beach->first, beach->second);
    const auto cell = m_sim.military().landing_cell_at(static_cast<std::int32_t>(water.x),
                                                       static_cast<std::int32_t>(water.y), p.player);
    if (!cell || !towers_over_way(p, t, cell->first, cell->second, true).empty()) {
        return std::nullopt;
    }
    return water;
}

std::vector<Ship*> Engine::attack_fleet(AiPlayer& p) {
    std::vector<Ship*> landing = landing_ships(p);
    const Ship* troops = landing.empty() ? nullptr : landing.front();
    std::vector<Ship*> fleet;
    for (Ship* o : free_warships(p)) {
        if (o != troops) {
            fleet.push_back(o);
        }
    }
    if (fleet.empty() && !landing.empty()) {
        fleet.push_back(landing.front());
    }
    return fleet;
}

std::vector<Ship*> Engine::free_warships(AiPlayer& p) {
    // The healthy ships with cannons and nothing else to do, no troops aboard: the strongest first,
    // equals in the order of the ships.
    std::vector<std::pair<std::uint32_t, Ship*>> found;
    // Only ships the computer has a note of: called inside the missions' loop over the notes, a new
    // note (note()) would move the list under that loop.
    for (Ship* o : own_ships(p)) {
        const auto on_it = std::ranges::find(p.ships, o->id, &ShipNote::id);
        if (on_it == p.ships.end()) {
            continue;
        }
        const ShipNote& on = *on_it;
        if (o->id == p.settle.ship || o->held || on.mission != 0 || on.supply || o->cannons == 0 ||
            soldiers_aboard(*o) != 0 || !healthy(*o)) {
            continue;
        }
        found.emplace_back(ship_strength(health128(*o), o->cannons), o);
    }
    std::ranges::stable_sort(found, std::greater<>{}, &std::pair<std::uint32_t, Ship*>::first);
    std::vector<Ship*> out;
    for (const auto& [score, o] : found) {
        out.push_back(o);
    }
    return out;
}

std::uint32_t Engine::danger_near(const AiPlayer& p, std::pair<std::int32_t, std::int32_t> at) const {
    // Open1602 (ship safety, naval bench): a warship on a supply run and an unarmed one taking
    // soldiers home were sunk on the way, by the pirates and by a player at war. Their armed ships
    // (pirates, or a player at war, no peace offered), within the reach a held ship waits for a
    // pirate (pirate_threat), weighed by the seen cannons.
    std::uint32_t war_mounted = 0;
    std::uint32_t war_most = 0;
    std::uint32_t merchant_mounted = 0;
    std::uint32_t merchant_most = 0;
    bool counted = false;
    std::uint32_t strength = 0;
    for (const Ship& o : m_world.ships()) {  // ai-view: gesehen: ships are drawn everywhere
        const std::int32_t distance =
            std::max(std::abs(std::int32_t{o.x} - at.first), std::abs(std::int32_t{o.y} - at.second));
        if (!pirate_threat(false, distance)) {
            continue;
        }
        const assets::FigureType* type = armable(o);
        if (type == nullptr || o.owner == p.player || o.sinking || o.held) {
            continue;
        }
        const bool pirate = m_world.acts_as(o.owner, FactionBehaviour::Pirates);
        if (!pirate && (!m_world.diplomacy().hostile(p.player, o.owner) ||
                        m_world.diplomacy().relation(p.player, o.owner).peace != Treaty::None)) {
            continue;
        }
        const auto nest = [&](const City& c) { return c.owner == o.owner && ship_at_city(o, c); };
        const auto& cities = m_world.cities();  // ai-view: gesehen: the nest beside a pirate in sight
        const bool at_nest = pirate && !ship_moving(o) && std::ranges::any_of(cities, nest);
        if (!pirate_threat(at_nest, distance)) {
            continue;
        }
        if (!counted) {
            counted = true;
            own_cannons(p.player, true, war_mounted, war_most);
            own_cannons(p.player, false, merchant_mounted, merchant_most);
        }
        const bool war = warship(o.figure);
        const std::uint32_t cannons = sees_all() ? o.cannons
                                                 : guessed_cannons(o, *type, war ? war_mounted : merchant_mounted,
                                                                   war ? war_most : merchant_most);
        strength += cannons != 0 ? ship_strength(health128(o), cannons) : 0U;
    }
    return strength;
}

bool Engine::sails_safe(const AiPlayer& p, const Ship& s, std::pair<std::int32_t, std::int32_t> at) const {
    // An unarmed or weak ship waits; one that outguns the danger sails.
    return port_safe(p, s, {static_cast<std::int32_t>(s.x), static_cast<std::int32_t>(s.y)}) && port_safe(p, s, at);
}

bool Engine::port_safe(const AiPlayer& p, const Ship& s, std::pair<std::int32_t, std::int32_t> at) const {
    const std::uint32_t danger = danger_near(p, at);
    return danger == 0 || ship_strength(health128(s), s.cannons) > danger;
}

const City* Engine::safe_port(const AiPlayer& p, const Ship& s) const {
    const City* best = nullptr;
    std::int32_t best_d = 0;
    for (const City* c : view(p).own_cities()) {
        const auto at = city_point(*c);
        const std::int32_t d =
            sea_distance(at.first - static_cast<std::int32_t>(s.x), at.second - static_cast<std::int32_t>(s.y));
        if ((best == nullptr || d < best_d) && port_safe(p, s, at)) {
            best = c;
            best_d = d;
        }
    }
    return best;
}

Ship* Engine::free_warship(AiPlayer& p) {
    // The strongest of them (breach); of equals the first, as before.
    const std::vector<Ship*> all = free_warships(p);
    return all.empty() ? nullptr : all.front();
}

bool Engine::supply_run_urgent(const AiPlayer& p, const Ship& s) const {
    // The supply logic's own test (supply_destination): a ware that lasts a city less than
    // kHomeFirstMinutes; the gate L-g12-909 P8 lost a city when its supply stopped.
    for (const RouteStop& stop : s.route.stops) {
        if (stop.target.kind != Target::Kind::City) {
            continue;
        }
        const City* c = city(stop.target.island, stop.target.city);
        if (c == nullptr || c->owner != p.player) {
            continue;
        }
        std::uint32_t target = 0;
        (void)supply_wares(p, *c, &target);
        for (const RouteEntry& e : stop.entries) {
            if (e.unload && e.ware != 0 &&
                supply_urgency(*c, e.ware, target) < std::uint64_t{kHomeFirstMinutes} * 256) {
                return true;
            }
        }
    }
    return false;
}

Ship* Engine::best_armed_ship(AiPlayer& p, const Target& ref, std::uint32_t max_same) {
    // An armed ship with room, well armed (and healthy, for an improved computer: takes_landing).
    (void)max_same;
    // Pressing an enemy team, a ship on its way home holds no other up: more than half of the
    // attacks that could have started waited for one.
    const bool waits = classic() || !presses_team_enemy(p);
    for (const ShipNote& n : p.ships) {
        const Ship* s = m_world.ship(n.id);
        if (s != nullptr && (n.mission == 1 || (n.mission == 2 && waits) || n.mission == 5) && s->order == ref) {
            return nullptr;
        }
    }
    Ship* best = nullptr;
    std::uint32_t best_score = 8;
    for (Ship* s : own_ships(p)) {
        if (!takes_landing(p, *s, note(p, s->id))) {
            continue;
        }
        const std::uint32_t score = ship_strength(health128(*s), s->cannons);
        if (score > best_score) {
            best = s;
            best_score = score;
        }
    }
    return best;
}

}  // namespace o1602::sim::ai
