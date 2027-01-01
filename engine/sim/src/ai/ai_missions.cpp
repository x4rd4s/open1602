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

namespace {

/// Open1602 (fleet_defense): a fleet already met counts as gone only half the ring farther out, so
/// that a ship along the ring does not free and recall the defenders in turn.
constexpr std::int32_t kFleetGoneRing = kNearIsland + kNearIsland / 2;
/// Open1602 (fleet_defense): logistics passes (10 s) the defenders of a cleared island hold at its
/// Kontor before they go back to work or meet a fleet again. Naval bench (fleet fixes, s5/g11):
/// the chased ship came back 10 to 250 s after a clear, 18 of 20 times within 240 s.
constexpr std::uint8_t kFleetHold = 24;
/// Industrialist (docs/industrialist.md, fleet): at most eight ships go against a fleet, two
/// or three lie off a yard.
constexpr std::size_t kSweepShips = 8;
constexpr std::size_t kYardShips = 3;
constexpr std::size_t kYardShipsLeast = 2;

}  // namespace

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
    if (rivals()) {
        // Open1602: the original's pays every 6 s while it has the gold, also at peace. A payment only
        // renews the last one, so an improved computer waits until that no longer counts.
        const Diplomacy& d = m_world.diplomacy();
        if (d.relation(pirates, p.player).peace == Treaty::Signed ||
            std::ranges::any_of(d.events(pirates), [&](const DiplomacyEvent& e) {
                return e.type == DiplomacyEventType::PeaceBought && e.partner == p.player &&
                       diplomacy_event_value(e.type, now_ms() - e.time_ms) > 0;
            })) {
            return;
        }
    }
    const std::uint32_t price = pirate_peace_price(m_world, pirates, p.player);
    Player& pl = player(p);
    if (price > 1000 && static_cast<std::int64_t>(price) < std::int64_t{pl.money} - 9000) {
        m_world.diplomacy().add_event(pirates, p.player, DiplomacyEventType::PeaceBought, now_ms());
        pl.money = money_plus(pl.money, -std::int64_t{price});
        log(p, "buys peace of the pirates for %u (gold left %d)", price, pl.money);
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
        if (n.mission == kMissionDefend) {
            continue;  // fleet_defense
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
        if (s->held || s->repairing) {
            continue;
        }
        if (industrialist(p)) {
            const char* why = shelling_over(p, n) ? "it wages no war on the city's owner"
                              : frees_for_freight(p, n) && (n.mission != kMissionBreach || soldiers_aboard(*s) == 0)
                                  ? "goods its people run out of wait for a ship"
                                  : nullptr;
            if (why != nullptr) {
                log(p, "ship %u leaves the attack: %s", s->id, why);
                mission_end(p, *s, n);
                continue;
            }
        }
        if (ship_moving(*s)) {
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
                // Open1602 (Industrialist): a shelling of an outpost (raid_outpost) ends with the
                // war or the outpost, so that the ship is free for freight again; the original's
                // stayed on it for good.
                const City* t = param_city(n.param);
                if (rivals() && (t == nullptr || t->owner == p.player ||
                                 m_world.diplomacy().relation(p.player, t->owner).peace == Treaty::Signed)) {
                    mission_end(p, *s, n);
                } else if (industrialist(p) && (!fights_on(p, *s) || !shells_kontor(p, *s, *t))) {
                    log(p, "ship %u leaves the Kontor of city %u/%u: %s", s->id, t->island, t->index,
                        fights_on(p, *s) ? "nothing left to shell in safety" : "damaged");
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
                if (!wall || n.counter == 0 || !fights_on(p, *s)) {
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

std::vector<Ship*> Engine::free_warships(AiPlayer& p, bool shelling) {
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
        const bool shells = shelling && industrialist(p) && on.mission == kMissionShell;
        if (o->id == p.settle.ship || o->held || (on.mission != 0 && !shells && !stands_by(p, *o, on)) || on.supply ||
            o->cannons == 0 || soldiers_aboard(*o) != 0 || !healthy(*o) || (industrialist(p) && has_goods(*o))) {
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

std::vector<Ship*> Engine::shelling_ships(AiPlayer& p) {
    // The healthy warships without troops that shell towers or a wall for a landing (shell_towers, breach).
    std::vector<Ship*> out;
    for (Ship* o : own_ships(p)) {
        const auto on = std::ranges::find(p.ships, o->id, &ShipNote::id);
        if (on != p.ships.end() && on->mission == kMissionBreach && !o->held && !o->repairing && o->cannons != 0 &&
            soldiers_aboard(*o) == 0 && healthy(*o) && !has_goods(*o)) {
            out.push_back(o);
        }
    }
    return out;
}

std::pair<std::uint32_t, const Ship*> Engine::hostile_fleet(const AiPlayer& p, std::uint16_t island, std::int32_t ring,
                                                            bool pirates, bool open_sea) const {
    std::uint32_t war_mounted = 0;
    std::uint32_t war_most = 0;
    std::uint32_t merchant_mounted = 0;
    std::uint32_t merchant_most = 0;
    own_cannons(p.player, true, war_mounted, war_most);
    own_cannons(p.player, false, merchant_mounted, merchant_most);
    const WorldIsland& isl = island_of(island);
    std::uint32_t strength = 0;
    const Ship* nearest = nullptr;
    std::int64_t best = -1;
    std::uint32_t biggest = 0;
    for (const Ship& o : m_world.ships()) {  // ai-view: gesehen: ships are drawn everywhere
        const assets::FigureType* type = armable(o);
        // Only a player at war (no peace and none offered), as peacetime_orders defends against:
        // end_war only offers peace, and a former enemy's ships, its armed traders too, are not
        // chased while the offer is pending (naval bench g11: 84 % of the passes).
        if (type == nullptr || o.owner == p.player || o.sinking || o.held || !near_island(isl, o, ring) ||
            m_world.acts_as(o.owner, FactionBehaviour::Pirates) != pirates ||
            !m_world.diplomacy().hostile(p.player, o.owner) ||
            m_world.diplomacy().relation(p.player, o.owner).peace != Treaty::None) {
            continue;
        }
        // A pirate at its nest is left there: the Industrialist keeps the nests to pay them.
        if (pirates && !ship_moving(o) &&
            std::ranges::any_of(m_world.cities(), [&](const City& c) {  // ai-view: gesehen: the nest beside it
                return c.owner == o.owner && ship_at_city(o, c);
            })) {
            continue;
        }
        const bool war = warship(o.figure);
        const std::uint32_t cannons =
            sees_all(p.player)
                ? o.cannons
                : guessed_cannons(o, *type, war ? war_mounted : merchant_mounted, war ? war_most : merchant_most);
        if (cannons == 0) {
            continue;
        }
        strength += ship_strength(health128(o), cannons);
        // A ship in its towers' cover counts, but its attackers would stand in their fire: they shoot
        // from as far as its own cannons reach.
        if (open_sea && under_tower(p, island, 2 * std::int32_t{o.x} + 1, 2 * std::int32_t{o.y} + 1,
                                    static_cast<std::int32_t>(type->combat.range8))) {
            continue;
        }
        // The one nearest the island's middle comes first.
        const std::int64_t d = std::max(std::abs(2 * std::int64_t{o.x} - 2 * isl.x - isl.map.width()),
                                        std::abs(2 * std::int64_t{o.y} - 2 * isl.y - isl.map.height()));
        // The Industrialist's ships fire at the biggest warship first (docs/industrialist.md, fleet).
        const std::uint32_t size = industrialist(p) ? (war ? type->ship.max_health : 0U) + 1U : 0U;
        if (best < 0 || size > biggest || (size == biggest && d < best)) {
            best = d;
            biggest = size;
            nearest = &o;
        }
    }
    return {strength, nearest};
}

std::uint32_t Engine::danger_near(const AiPlayer& p, std::pair<std::int32_t, std::int32_t> at) const {
    // Open1602 (ship safety, naval bench): a warship on a supply run and an unarmed one taking
    // soldiers home were sunk on the way, by the pirates and by a player at war. As hostile_fleet,
    // with the pirates' ships too, within the reach a held ship waits for a pirate (pirate_threat).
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
        const std::uint32_t cannons =
            sees_all(p.player)
                ? o.cannons
                : guessed_cannons(o, *type, war ? war_mounted : merchant_mounted, war ? war_most : merchant_most);
        strength += cannons != 0 ? ship_strength(health128(o), cannons) : 0U;
    }
    return strength;
}

bool Engine::sails_safe(const AiPlayer& p, const Ship& s, std::pair<std::int32_t, std::int32_t> at) const {
    // An unarmed or weak ship waits; one that outguns the danger sails, as fleet_defense meets a fleet.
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

void Engine::fleet_defense(AiPlayer& p) {
    // Open1602 (step 6): a hostile fleet off an own island. The free healthy armed ships
    // (free_warships: no supply run, no mission) meet it all together when they outgun it
    // (ship_strength, the seen cannons), instead of meeting it one by one on patrol; against a
    // stronger fleet they wait at the Kontor. Ships already defending one threatened island, or
    // patrolling it, stay with it. Once no hostile ship is off the island they stop and go back to
    // work.
    struct Threat {
        std::uint16_t island = 0;
        const City* port = nullptr;
        std::uint32_t strength = 0;
        const Ship* nearest = nullptr;
        const Soldier* ashore = nullptr;  ///< without a fleet: a soldier in its city its ships can hit
    };
    std::vector<Threat> threats;
    // docs/industrialist.md: the Industrialist sinks pirates that trouble its coast where its
    // ships outgun them (else the white flag's rules go on), and a landing there draws fire from the
    // nearest ship that can fight.
    const bool guards_coast = industrialist(p);
    const auto strength_for = [&](std::uint16_t island) {
        std::uint32_t own = 0;
        for (const ShipNote& n : p.ships) {
            if (n.mission != kMissionDefend || n.param != island) {
                continue;
            }
            const Ship* s = m_world.ship(n.id);  // ai-view: eigen: its own ship
            own += s != nullptr ? ship_strength(health128(*s), s->cannons) : 0U;
        }
        for (const Ship* s : free_warships(p, true)) {
            own += ship_strength(health128(*s), s->cannons);
        }
        return own;
    };
    for (const City* c : view(p).own_cities()) {
        if (std::ranges::any_of(threats, [&](const Threat& t) { return t.island == c->island; })) {
            continue;
        }
        Threat t{c->island, c, 0, nullptr, nullptr};
        // A fleet the island's defenders meet already is followed out to kFleetGoneRing.
        const bool defended = std::ranges::any_of(
            p.ships, [&](const ShipNote& n) { return n.mission == kMissionDefend && n.param == c->island; });
        const std::int32_t ring = defended ? kFleetGoneRing : kNearIsland;
        std::tie(t.strength, t.nearest) = hostile_fleet(p, c->island, ring);
        if (guards_coast && t.nearest == nullptr) {
            const auto [strength, pirate] = hostile_fleet(p, c->island, ring, true);
            if (pirate != nullptr && strength_for(c->island) > strength) {
                t.strength = strength;
                t.nearest = pirate;
            } else {
                t.ashore = raider_in_reach(p, c->island);
            }
        }
        if (t.nearest != nullptr || t.ashore != nullptr) {
            threats.push_back(t);
        }
    }
    const auto threat_on = [&](std::uint16_t island) { return std::ranges::find(threats, island, &Threat::island); };
    // Defenders whose island is clear, or who are damaged, go back to work (yard_service calls the
    // damaged ones).
    for (ShipNote& n : p.ships) {
        Ship* s = n.mission == kMissionDefend ? m_world.ship(n.id) : nullptr;  // ai-view: eigen: its own ship
        if (s == nullptr) {
            continue;
        }
        const bool clear = threat_on(static_cast<std::uint16_t>(n.param)) == threats.end();
        // A cleared island's defenders first hold at its Kontor for kFleetHold passes (counter: the
        // passes left), also if the fleet comes back meanwhile; then they are freed, or meet it again.
        const bool holding = n.counter != 0;
        n.counter = holding ? static_cast<std::uint8_t>(n.counter - 1) : n.counter;
        const City* port = nullptr;
        for (const City* c : view(p).own_cities()) {
            port = port == nullptr && c->island == n.param ? c : port;
        }
        if (industrialist(p) && port == nullptr) {
            continue;  // off an enemy's island: fleet_sweep
        }
        if (fights_on(p, *s) && clear && !holding && port != nullptr) {
            log(p, "ship %u holds at the Kontor of island %u", s->id, n.param);
            n.counter = kFleetHold;
            const Target home = Target::city_of(port->island, port->index);
            if (s->order != home) {
                ShipOrder order;
                order.player = p.player;
                order.ship = s->id;
                order.target = home;
                execute(order);
            }
            continue;
        }
        if ((clear && n.counter == 0) || !fights_on(p, *s)) {
            log(p, "ship %u ends its fleet defense of island %u: %s", s->id, n.param,
                fights_on(p, *s) ? "clear" : "damaged");
            if (s->repairing) {
                n.mission = 0;
            } else {
                stop_ship(p, *s);
            }
        }
    }
    if (industrialist(p)) {
        fleet_sweep(p, !threats.empty());
    }
    // A shelling of a Kontor (raid_outpost) gives its ship to an own island in danger.
    std::vector<Ship*> free = free_warships(p, true);
    // Nor a ship with goods aboard: the logistics sent it home with them (send_to_city), without a
    // route and so without the supply mark; drafted, its food berthed only after the fight.
    std::erase_if(free, [&](const Ship* s) {
        return s->id == p.settle.plan_ship || std::ranges::any_of(s->cargo, [](const CargoSlot& h) {
                   return assets::is_good_number(h.ware) && h.amount != 0;
               });
    });
    for (const Threat& t : threats) {
        std::vector<Ship*> mine;
        for (const ShipNote& n : p.ships) {
            if (n.mission == kMissionDefend && n.param == t.island) {
                if (Ship* s = m_world.ship(n.id)) {  // ai-view: eigen: its own ship
                    mine.push_back(s);
                }
            }
        }
        std::uint32_t own = 0;
        for (const Ship* s : mine) {
            own += ship_strength(health128(*s), s->cannons);
        }
        // The free ships: not one patrolling another threatened island.
        std::vector<Ship*> joining;
        for (Ship* s : free) {
            const ShipNote& n = note(p, s->id);
            if (n.patrol && n.patrol_island != t.island && threat_on(n.patrol_island) != threats.end()) {
                continue;
            }
            joining.push_back(s);
        }
        if (t.ashore != nullptr) {
            // One ship against soldiers, the nearest: the others stay with their work.
            const auto away = [&](const Ship* s) {
                return sea_distance(static_cast<std::int32_t>(s->x) - t.ashore->cell_x() / 2,
                                    static_cast<std::int32_t>(s->y) - t.ashore->cell_y() / 2);
            };
            std::ranges::stable_sort(joining, {}, away);
            joining.resize(std::min<std::size_t>(joining.size(), mine.empty() ? 1 : 0));
        }
        for (const Ship* s : joining) {
            own += ship_strength(health128(*s), s->cannons);
        }
        const bool held = std::ranges::any_of(mine, [&](const Ship* s) { return note(p, s->id).counter != 0; });
        if (industrialist(p) && !held && own <= t.strength) {
            // docs/industrialist.md: "try to save every settlement". The ships that
            // shell for a landing, its troops still aboard, leave their towers when with them the
            // threat is met: all against a fleet, the nearest against soldiers ashore.
            std::vector<Ship*> shelling = shelling_ships(p);
            if (t.ashore != nullptr && !shelling.empty()) {
                shelling.front() = *std::ranges::min_element(shelling, {}, [&](const Ship* s) {
                    return sea_distance(static_cast<std::int32_t>(s->x) - t.ashore->cell_x() / 2,
                                        static_cast<std::int32_t>(s->y) - t.ashore->cell_y() / 2);
                });
                shelling.resize(1);
            }
            std::uint32_t more = 0;
            for (const Ship* s : shelling) {
                more += ship_strength(health128(*s), s->cannons);
            }
            if (own + more > t.strength) {
                own += more;
                joining.insert(joining.end(), shelling.begin(), shelling.end());
            }
        }
        // Against a fleet they cannot beat, only the ships patrolling the island or lying off it go
        // to its Kontor, under its towers.
        // Against an equal fleet they meet it only where all of them fight under their own Kontor or
        // towers (naval bench s11: one warship waited at the Kontor against an equal one, was damaged
        // there anyway and the island fell); elsewhere they wait as against a stronger one.
        const auto covered = [&](const Ship& s) {
            if (city_kontor_in_reach(m_world, m_buildings, *t.port, static_cast<std::int32_t>(s.x),
                                     static_cast<std::int32_t>(s.y))) {
                return true;
            }
            const std::int32_t cx = 2 * static_cast<std::int32_t>(s.x) + 1;
            const std::int32_t cy = 2 * static_cast<std::int32_t>(s.y) + 1;
            return std::ranges::any_of(m_world.towers(), [&](const Tower& tw) {  // ai-view: eigen: own towers
                if (tw.owner != p.player || tw.island != t.island) {
                    return false;
                }
                const auto f = m_sim.combat().fighter(Target::building(tw.island, tw.x, tw.y));
                return f && f->cells.distance(cx, cy) <= f->range8 / 4;
            });
        };
        const bool meet =
            !held && (own > t.strength || (own == t.strength && own != 0 &&
                                           std::ranges::all_of(mine, [&](const Ship* s) { return covered(*s); }) &&
                                           std::ranges::all_of(joining, [&](const Ship* s) { return covered(*s); })));
        const WorldIsland& isl = island_of(t.island);
        const PlayerId enemy = t.ashore != nullptr ? t.ashore->owner : t.nearest->owner;
        const Target at = !meet                 ? Target::city_of(t.port->island, t.port->index)
                          : t.ashore != nullptr ? Target::soldier(t.ashore->id)
                                                : Target::other_ship(t.nearest->id);
        for (Ship* s : joining) {
            const ShipNote& n = note(p, s->id);
            if (meet || (n.patrol && n.patrol_island == t.island) || (!n.patrol && near_island(isl, *s))) {
                mine.push_back(s);
                std::erase(free, s);
            }
        }
        // A line when the ships sent, the choice or the nearest enemy's owner change, not every pass (naval bench g11:
        // 921 lines of "0 ships"); the passes are told when the threat is gone.
        auto logged = std::ranges::find_if(
            m_fleet_logged, [&](const FleetLogged& f) { return f.player == p.player && f.island == t.island; });
        const bool known = logged != m_fleet_logged.end();
        if (!known) {
            logged =
                m_fleet_logged.insert(m_fleet_logged.end(), FleetLogged{p.player, t.island, 0, false, enemy, 0, 0});
        }
        ++logged->passes;
        logged->idle += mine.empty() ? 1U : 0U;
        if (!known || logged->ships != mine.size() || logged->meet != meet || logged->nearest != enemy) {
            logged->ships = mine.size();
            logged->meet = meet;
            logged->nearest = enemy;
            ++m_fleet_lines;
            log(p, "%s island %u: strength %u, own %u, %zu ships %s (nearest of player %u)",
                t.nearest != nullptr ? "fleet off" : "soldiers ashore on", t.island, t.strength, own, mine.size(),
                meet ? "meet it" : "lie at the Kontor", unsigned{enemy});
        }
        for (Ship* s : mine) {
            ShipNote& n = note(p, s->id);
            if (n.mission == kMissionDefend && s->order == at) {
                continue;
            }
            if (n.mission != kMissionDefend) {
                log(p, "ship %u defends island %u", s->id, t.island);
            }
            ShipOrder order;
            order.player = p.player;
            order.ship = s->id;
            order.target = at;
            order.attack_move = meet;
            if (!execute(order).accepted) {
                continue;
            }
            n.mission = kMissionDefend;
            n.param = t.island;
            n.counter = 0;
            n.patrol = false;
            n.supply = false;
        }
    }
    std::erase_if(m_fleet_logged, [&](const FleetLogged& f) {
        if (f.player != p.player || threat_on(f.island) != threats.end()) {
            return false;
        }
        ++m_fleet_lines;
        log(p, "fleet off island %u gone after %u passes, %u with no ship to send", f.island, f.passes, f.idle);
        return true;
    });
}

const Soldier* Engine::raider_in_reach(const AiPlayer& p, std::uint16_t island) const {
    // An enemy soldier inside a city of its own that a warship's cannons reach from open water: the
    // first in the order of the soldiers, so that the ship keeps to one until it falls.
    const std::vector<PlayerId> enemies = island_enemies(p, island);
    const assets::FigureType* gun = nullptr;
    for (const Ship& s : m_world.ships()) {  // ai-view: eigen: its own ships
        const assets::FigureType* t = s.owner == p.player && !s.sinking && s.cannons != 0 ? ship_type(s) : nullptr;
        gun = t != nullptr && (gun == nullptr || t->combat.range8 < gun->combat.range8) ? t : gun;
    }
    if (gun == nullptr) {
        return nullptr;
    }
    const WorldIsland& isl = island_of(island);
    for (const Soldier& o : m_world.soldiers()) {  // ai-view: gesehen: enemy soldiers inside its own city
        if (o.island != island || o.away() || o.dying() || std::ranges::find(enemies, o.owner) == enemies.end() ||
            !in_city_of(p.player, o)) {
            continue;
        }
        const Target w = water_near(island, o.cell_x() / 2 - static_cast<std::int32_t>(isl.x),
                                    o.cell_y() / 2 - static_cast<std::int32_t>(isl.y));
        const std::int32_t d = sea_distance(2 * static_cast<std::int32_t>(w.x) + 1 - o.cell_x(),
                                            2 * static_cast<std::int32_t>(w.y) + 1 - o.cell_y());
        if (m_sim.fleet().sea().sailable(static_cast<std::int32_t>(w.x), static_cast<std::int32_t>(w.y)) &&
            d <= static_cast<std::int32_t>(gun->combat.range8 / 4)) {
            return &o;
        }
    }
    return nullptr;
}

bool Engine::shells_kontor(const AiPlayer& p, const Ship& s, const City& t) const {
    // The city's Kontor stands, the ship's cannons reach it from the water, and no hostile tower
    // reaches that water.
    if (!t.warehouse_x || !t.warehouse_y || !shells_from_water(s, t.island, *t.warehouse_x, *t.warehouse_y)) {
        return false;
    }
    const Tile k = tile(t.island, *t.warehouse_x, *t.warehouse_y);
    if (!k.valid() || k.prod != prod::kKontor || k.type->destroyed) {
        return false;
    }
    const Target w = water_near(t.island, *t.warehouse_x, *t.warehouse_y);
    return !under_tower(p, t.island, 2 * static_cast<std::int32_t>(w.x) + 1, 2 * static_cast<std::int32_t>(w.y) + 1);
}

bool Engine::under_tower(const AiPlayer& p, std::uint16_t island, std::int32_t cx, std::int32_t cy,
                         std::int32_t beyond8) const {
    const auto& towers = m_world.towers();  // ai-view: gesehen: towers on an island it knows
    return std::ranges::any_of(towers, [&](const Tower& tw) {
        if (tw.island != island || !m_world.diplomacy().hostile(p.player, tw.owner)) {
            return false;
        }
        const auto f = m_sim.combat().fighter(Target::building(tw.island, tw.x, tw.y));
        return f && f->cells.distance(cx, cy) <= (f->range8 + beyond8) / 4;
    });
}

bool Engine::has_goods(const Ship& s) {
    return std::ranges::any_of(s.cargo,
                               [](const CargoSlot& h) { return assets::is_good_number(h.ware) && h.amount != 0; });
}

bool Engine::sweeps(const AiPlayer& p, const ShipNote& n) const {
    return industrialist(p) && n.mission == kMissionDefend &&
           std::ranges::none_of(view(p).own_cities(), [&](const City* c) { return c->island == n.param; });
}

bool Engine::stands_by(const AiPlayer& p, const Ship& s, const ShipNote& n) const {
    return sweeps(p, n) && s.order.kind != Target::Kind::Ship;
}

bool Engine::defends_home(const AiPlayer& p) const {
    return industrialist(p) && std::ranges::any_of(p.ships, [&](const ShipNote& n) {
               return n.mission == kMissionDefend && !sweeps(p, n) &&
                      m_world.ship(n.id) != nullptr;  // ai-view: eigen: its own ship
           });
}

bool Engine::shelling_over(const AiPlayer& p, const ShipNote& n) {
    // A war that ended leaves the peace on offer until the other signs: no licence to shell on.
    // The natives are no war target (war_plan).
    const City* t = n.mission == kMissionShell || n.mission == kMissionBreach ? param_city(n.param) : nullptr;
    return t != nullptr && is_settler(t->owner) && t->owner != p.strategy.war_target;
}

bool Engine::frees_for_freight(AiPlayer& p, const ShipNote& n) {
    // The shelling of a Kontor supports no party (target_scan).
    if (n.mission == kMissionShell) {
        return freight_waits(p, true);
    }
    if (n.mission != 5 && n.mission != 6 && n.mission != kMissionBreach) {
        return false;
    }
    // An attack whose ships all lie at home still waits for the food; one with a party ashore or on
    // its way goes on, or that party would be left alone.
    const City* t = param_city(n.param);
    return t != nullptr && soldiers_on_island(p.player, t->island) == 0 &&
           std::ranges::none_of(p.ships,
                                [](const ShipNote& o) { return o.mission >= kMissionLanding && o.mission <= 9; }) &&
           freight_waits(p, true);
}

std::optional<Target> Engine::yard_station(const AiPlayer& p, std::uint16_t island, PlayerId foe) const {
    // The open water nearest to a yard of `foe` there that no hostile tower reaches, within the ring
    // of water hostile_fleet looks at.
    const WorldIsland& isl = island_of(island);
    const SeaMap& sea = m_sim.fleet().sea();
    for (const CostBuilding& b : m_world.cost_buildings()) {  // ai-view: gesehen: a yard on an island it knows
        if (b.kind != CostBuilding::Kind::Shipyard || b.island != island || isl.map.top(b.x, b.y).owner != foe) {
            continue;
        }
        const Target w = water_near(island, b.x, b.y);
        const auto wx = static_cast<std::int32_t>(w.x);
        const auto wy = static_cast<std::int32_t>(w.y);
        std::optional<Target> best;
        std::int32_t best_d = 0;
        for (std::int32_t y = wy - kNearIsland; y <= wy + kNearIsland; ++y) {
            for (std::int32_t x = wx - kNearIsland; x <= wx + kNearIsland; ++x) {
                const std::int32_t d = (x - wx) * (x - wx) + (y - wy) * (y - wy);
                if ((!best || d < best_d) && sea.sailable(x, y) && !under_tower(p, island, 2 * x + 1, 2 * y + 1)) {
                    best = Target::position(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
                    best_d = d;
                }
            }
        }
        if (best) {
            return best;
        }
    }
    return std::nullopt;
}

void Engine::fleet_sweep(AiPlayer& p, bool threatened) {
    // docs/industrialist.md, fleet: in its war the Industrialist gathers its free warships at
    // home and sends them together against ships of its enemy out of their towers' reach, the biggest
    // warship first, or two or three to the water off a yard, to meet what it launches. They have the
    // mission of the fleet defense, with an island where it has no city; `threatened`: an own island
    // needs them (fleet_defense).
    std::vector<Ship*> mine;
    for (const ShipNote& n : p.ships) {
        Ship* s = sweeps(p, n) ? m_world.ship(n.id) : nullptr;  // ai-view: eigen: its own ship
        if (s != nullptr) {
            mine.push_back(s);
        }
    }
    const auto release = [&](Ship* s, const char* why) {
        log(p, "ship %u leaves the enemy's waters: %s", s->id, why);
        if (s->repairing) {
            note(p, s->id).mission = 0;
        } else {
            stop_ship(p, *s);
        }
    };
    std::erase_if(mine, [&](Ship* s) {
        const bool out = s->repairing || !fights_on(p, *s);
        if (out) {
            release(s, "damaged");
        }
        return out;
    });
    const PlayerId foe = p.strategy.war_target;
    const City* home = home_city(p);
    const char* why = foe == kNoPlayer || m_world.diplomacy().relation(p.player, foe).peace != Treaty::None
                          ? "the war is over"
                      : threatened || home == nullptr ? "needed at home"
                      // Once under way they turn only for cargo that finds no ship without them.
                      : freight_waits(p, !mine.empty()) ? "needed for freight"
                                                        : nullptr;
    if (why != nullptr) {
        for (Ship* s : mine) {
            release(s, why);
        }
        return;
    }
    // Those under way go on without the others, who would come one by one; those at home take all.
    const Target port = Target::city_of(home->island, home->index);
    std::vector<Ship*> team;
    std::ranges::copy_if(mine, std::back_inserter(team), [&](const Ship* s) { return s->order != port; });
    const bool sailing = !team.empty();
    if (!sailing) {
        team = mine;
        for (Ship* s : free_warships(p)) {
            if (std::ranges::find(mine, s) == mine.end() && s->id != p.settle.plan_ship) {
                team.push_back(s);
            }
        }
    }
    const auto drop = [&](const char* reason) {
        for (Ship* s : mine) {
            if (std::ranges::find(team, s) == team.end()) {
                release(s, reason);
            }
        }
    };
    team.resize(std::min(team.size(), kSweepShips));
    const auto strength = [&] {
        std::uint32_t own = 0;
        for (const Ship* s : team) {
            own += ship_strength(health128(*s), s->cannons);
        }
        return own;
    };
    std::uint16_t island = 0;
    std::optional<Target> at;
    const auto& cities = m_world.cities();  // ai-view: gesehen: cities on islands it knows
    for (const bool yards : {false, true}) {
        if (yards && !at) {
            team.resize(std::min(team.size(), kYardShips));
        }
        for (std::size_t k = 0; k < cities.size() && !at; ++k) {
            const City& c = cities[k];
            if (c.owner != foe || !knows_island(p, c.island) ||
                std::ranges::any_of(view(p).own_cities(), [&](const City* o) { return o->island == c.island; })) {
                continue;
            }
            const auto [there, prey] = hostile_fleet(p, c.island, kNearIsland, false, true);
            if (strength() <= there + there / 4) {
                continue;  // with a quarter to spare, as raid_strong
            }
            if (!yards && prey != nullptr) {
                at = Target::other_ship(prey->id);
            } else if (yards && team.size() >= kYardShipsLeast) {
                at = yard_station(p, c.island, foe);
            }
            island = c.island;
        }
    }
    if (!at) {
        team.clear();
        drop("nothing to meet");
        return;
    }
    drop("enough ships without it");
    // A ship that does not come home in time (kFleetHold passes) is left behind.
    if (!sailing) {
        const auto waits = [&](Ship* s) {
            const ShipNote& n = note(p, s->id);
            return !ship_at_city(*s, *home) && (n.mission != kMissionDefend || n.counter != 0);
        };
        if (std::ranges::any_of(team, waits)) {
            for (Ship* s : team) {
                ShipNote& n = note(p, s->id);
                if (n.mission == kMissionDefend) {
                    n.counter = n.counter != 0 ? static_cast<std::uint8_t>(n.counter - 1) : n.counter;
                    n.param = island;
                    continue;
                }
                sweep_order(p, *s, port, island);
            }
            return;
        }
        std::erase_if(team, [&](const Ship* s) { return !ship_at_city(*s, *home); });
        drop("not at the Kontor in time");
        if (team.empty()) {
            return;
        }
        log(p, "%zu warships sail together to island %u (%s)", team.size(), island,
            at->kind == Target::Kind::Ship ? "a fleet out of its towers' reach" : "off a yard");
    }
    for (Ship* s : team) {
        if (s->order != *at || note(p, s->id).param != island) {
            sweep_order(p, *s, *at, island);
        }
    }
}

void Engine::sweep_order(AiPlayer& p, Ship& s, const Target& at, std::uint16_t island) {
    ShipOrder order;
    order.player = p.player;
    order.ship = s.id;
    order.target = at;  // no attack move: it would chase a sunk ship's neighbours under their towers
    if (!execute(order).accepted) {
        return;
    }
    ShipNote& n = note(p, s.id);
    n.mission = kMissionDefend;
    n.param = island;
    n.counter = kFleetHold;
    n.patrol = false;
    n.supply = false;
}

bool Engine::freight_waits(const AiPlayer& p, bool without_ship) {
    // Goods its people run out of lie ready or lack only a ship (cargo_wait): the ships go there first.
    for (const City* c : view(p).own_cities()) {
        std::uint32_t target = 0;
        for (const std::uint8_t w : supply_wares(p, *c, &target)) {
            const CargoWait wait = cargo_wait(p, *c, w);
            if ((wait == CargoWait::Ready && !without_ship) || wait == CargoWait::Capacity ||
                wait == CargoWait::Danger) {
                return true;
            }
        }
    }
    return false;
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

Ship* Engine::best_armed_ship(AiPlayer& p, const Target& ref, std::uint32_t max_same, const City* near_city,
                              std::uint32_t at_least) {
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
    // Open1602 (Industrialist): troops for a colony go on the nearest ship well armed for the
    // trip (above the same 8 and above `at_least`, the fleet at war off the colony), not the strongest
    // wherever it lies; of equally near ones the stronger.
    const bool by_distance = near_city != nullptr && near_city->warehouse_x && near_city->warehouse_y;
    const std::int32_t kx =
        by_distance ? static_cast<std::int32_t>(island_of(near_city->island).x) + *near_city->warehouse_x : 0;
    const std::int32_t ky =
        by_distance ? static_cast<std::int32_t>(island_of(near_city->island).y) + *near_city->warehouse_y : 0;
    const std::uint32_t well_armed = std::max(best_score, at_least);
    std::int32_t best_distance = std::numeric_limits<std::int32_t>::max();
    for (Ship* s : own_ships(p)) {
        if (!takes_landing(p, *s, note(p, s->id))) {
            continue;
        }
        const std::uint32_t score = ship_strength(health128(*s), s->cannons);
        if (by_distance) {
            const std::int32_t d =
                sea_distance(static_cast<std::int32_t>(s->x) - kx, static_cast<std::int32_t>(s->y) - ky);
            if (score > well_armed && (d < best_distance || (d == best_distance && score > best_score))) {
                best = s;
                best_score = score;
                best_distance = d;
            }
        } else if (score > best_score) {
            best = s;
            best_score = score;
        }
    }
    return best;
}

}  // namespace o1602::sim::ai
