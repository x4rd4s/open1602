// SPDX-License-Identifier: GPL-3.0-or-later
// The computers' soldiers on land, one island per tick: orders in war and peace, ways through gates
// and walls, the defence.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <functional>
#include <limits>
#include <optional>
#include <queue>
#include <tuple>

#include "ai_engine.hpp"
#include "ai_war.hpp"

#include "o1602/sim/combat.hpp"
#include "o1602/sim/mission.hpp"
#include "o1602/sim/ships.hpp"

namespace o1602::sim::ai {

/// To the four tiles beside one.
constexpr std::array<std::pair<std::int32_t, std::int32_t>, 4> kSteps = {{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};

namespace {

/// Whether `t` is a tower, as the survey counts them (task_survey).
bool is_tower(const Tile& t) {
    return t.kind == kind::kTower || t.kind == kind::kTowerBeach || t.prod == prod::kTower;
}

/// Whether `t` stays in the way once razed: a Kontor or market leaves its destroyed building, which
/// soldiers neither walk over nor attack (issue 984: shut in on the pier of a razed Kontor).
bool razed_stands(const Tile& t) {
    return t.prod == prod::kKontor || t.prod == prod::kMarket;
}

/// How far beyond a tower's own reach a computer's soldier still goes for it by itself, whatever its
/// order (Military::decide), in 1/8 tiles: 8 tiles beyond the soldier's range, which is the shorter.
constexpr std::int32_t kTowerLure8 = 64;

/// Industrialist (awaits_defenders): its cannoneers hold for one minute of every two at most. A
/// defender walks from twice their range to their range in about 25 s.
constexpr std::uint64_t kHoldFireMs = 60'000;
}  // namespace

void Engine::peacetime_orders(AiPlayer& a, std::uint16_t island) {
    // Peacetime: soldiers without a city here are disbanded, the others gather at the
    // Kontor or go to the doctor.
    const City* own = nullptr;
    for (const City& c : m_world.cities()) {
        if (c.owner == a.player && c.island == island) {
            own = &c;
        }
    }
    if (own == nullptr) {
        // Open1602 (issue 1210): an improved computer takes the soldiers of a won war home, as long as
        // it can pay them: a landing brings more of them than one ship's.
        if (rivals() && player(a).money >= 0 && home_city(a) != nullptr && !own_ships(a).empty()) {
            std::vector<std::uint32_t> mine;
            for (const Soldier& s : m_world.soldiers()) {  // ai-view: eigen: its own soldiers
                if (s.owner == a.player && s.island == island && !s.away()) {
                    mine.push_back(s.id);
                }
            }
            if (!mine.empty()) {
                fetch_stranded(a, island, mine);
            }
            return;
        }
        for (const Soldier& s : m_world.soldiers()) {
            if (s.owner == a.player && s.island == island && !s.away()) {
                SoldierCommand cmd;
                cmd.player = a.player;
                cmd.soldier = s.id;
                cmd.op = SoldierCommand::Op::Disband;
                execute(cmd);
                break;
            }
        }
        return;
    }
    if (!own->warehouse_x || !own->warehouse_y) {
        return;
    }
    const CityPlan& r = plan_of(a, own->island, own->index);
    const WorldIsland& isl = island_of(island);
    const Target kontor = port_rally(isl, *own);
    SoldierOrder to_kontor;
    to_kontor.player = a.player;
    to_kontor.target = kontor;
    for (const Soldier& s : m_world.soldiers()) {
        if (s.owner != a.player || s.island != island || s.away() || s.motion.phase == SoldierMotion::Phase::Run) {
            continue;
        }
        const assets::FigureType* ft = m_sim.m_figures->get(s.figure);
        const std::uint32_t max = ft != nullptr && ft->combat.max_health != 0 ? ft->combat.max_health : 1;
        if (r.doctor && s.health != 0 && s.health * 128U / max < 96U) {
            SoldierOrder heal;
            heal.player = a.player;
            heal.soldiers.push_back(s.id);
            heal.target = Target::building(island, r.doctor->first, r.doctor->second);
            execute(heal);
            continue;
        }
        if (s.target.empty() || s.target.kind == Target::Kind::Position) {
            to_kontor.soldiers.push_back(s.id);
        }
    }
    if (!to_kontor.soldiers.empty()) {
        execute(to_kontor);
    }
}

bool Engine::may_add_unit(bool below_core, std::int64_t money, std::int32_t next, std::int32_t civil,
                          std::int32_t budget) noexcept {
    return money > 0 && ((below_core && next <= civil) || std::int64_t{next} * 4 <= std::int64_t{budget} * 3);
}

bool Engine::attack_orders(AiPlayer& a, std::uint16_t island, const std::vector<PlayerId>& enemies) {
    bool ordered = false;
    // A hostile city: the group with the most soldiers goes for its markets, its Kontor,
    // its houses. Without one: the soldiers meet the largest enemy group with a quarter more.
    std::vector<std::uint32_t> mine;
    const bool home_island = std::ranges::any_of(m_world.cities(), [&](const City& o) {  // ai-view: eigen: own cities
        return o.island == island && o.owner == a.player;
    });
    // docs/industrialist.md, war: the Industrialist razes the city of a settler player only in
    // a war of its own (target_scan), not beside its own city for a declaration it leaves unanswered or
    // a peace that is only offered, nor on the way to its target. A party without a war target fights on.
    const auto razes = [&](PlayerId e) {
        return !industrialist(a) || !is_settler(e) || a.strategy.war_target == e ||
               (!home_island && a.strategy.war_target == kNoPlayer &&
                m_world.diplomacy().relation(a.player, e).peace == Treaty::None);
    };
    const bool no_war = std::ranges::none_of(enemies, razes);
    const bool landed = industrialist(a) && !home_island;
    const bool fighting = landed && std::ranges::any_of(enemies, [&](PlayerId e) {
                              return m_world.diplomacy().relation(a.player, e).peace == Treaty::None;
                          });
    const bool boards = landed && fetches(a, island);  // those at a building go to the ship too
    // A depleted landing holds even when no ship can bring more soldiers yet.
    const bool hold = fighting && !boards && soldiers_on_island(a.player, island) < island_threat(a, island);
    // Open1602: a soldier whose target is a building no longer standing (a tree felled, a house
    // wrecked) stands idle with it, as a player sees: it gets the next order too. Trace trW: the
    // party that cut a forest ring under a tower's fire waited on felled trees while two of seven
    // fired at the tower.
    const auto gone = [&](const Target& t) {
        if (!rivals() || t.kind != Target::Kind::Building || t.island != island) {
            return false;
        }
        const Tile b = tile(island, static_cast<std::int32_t>(t.x), static_cast<std::int32_t>(t.y));
        return !b.valid() || b.type->destroyed || b.kind == kind::kGround || b.kind == kind::kRuin ||
               b.kind == kind::kBeachRuin || (boards && b.owner != a.player) ||
               (no_war && b.owner != a.player && is_settler(b.owner));
    };
    std::vector<std::uint32_t> stale_ids;  // those with such a target
    for (const Soldier& s : m_world.soldiers()) {
        if (s.owner == a.player && s.island == island && !s.away()) {
            if (hold) {
                if (!s.target.empty() && s.target.kind != Target::Kind::Ship) {
                    stale_ids.push_back(s.id);
                }
                continue;
            }
            if (s.target.empty() || s.target.kind == Target::Kind::Position || s.target.kind == Target::Kind::Spot) {
                mine.push_back(s.id);
            } else if (gone(s.target)) {
                mine.push_back(s.id);
                stale_ids.push_back(s.id);
            }
        }
    }
    const std::size_t stale = stale_ids.size();  // logged with the orders
    std::vector<std::uint32_t> given;            // the soldiers of the orders accepted
    // Those left out of every order stop, as a player stops them: their gone target kept them
    // listed as such, and they were "re-ordered" every pass with no order (gate f24: one soldier
    // every 16 s for 3 hours, with no hostile soldier left to meet).
    const auto stop_rest = [&] {
        SoldierOrder stop;
        stop.player = a.player;
        for (const std::uint32_t id : stale_ids) {
            if (std::ranges::find(given, id) == given.end()) {
                stop.soldiers.push_back(id);
            }
        }
        if (!stop.soldiers.empty()) {
            log(a,
                hold ? "holds %zu soldiers on island %u for reinforcements"
                     : "stops %zu soldiers on island %u whose target no longer stands: no order for them",
                stop.soldiers.size(), island);
            execute(stop);
        }
    };
    if (hold) {
        stop_rest();
        return false;
    }
    if (mine.empty()) {
        return false;
    }
    if (landed) {
        // docs/industrialist.md: its war over, the party goes home while the peace waits for
        // the other's hand; in the war it stands while defenders come to its cannons.
        if (!fighting || boards) {
            fetch_stranded(a, island, mine);
            stop_rest();
            return false;
        }
        if ((now_ms() - a.strategy.war_since_ms) % (2 * kHoldFireMs) < kHoldFireMs &&
            awaits_defenders(island, mine, enemies)) {
            return false;
        }
        // Too few for the defenders, it waits for the ship that brings more, as long as one is at it.
        if (!raid_strong(soldiers_on_island(a.player, island), island_threat(a, island)) &&
            reinforced(a, island, enemies)) {
            return false;
        }
    }
    const City* hostile = nullptr;
    std::vector<std::pair<std::int32_t, std::int32_t>> goals;
    bool for_tower = false;  // the goals are towers, or what stands on the way to one (way_in)
    std::vector<const City*> hostiles;
    for (const City& c : m_world.cities()) {
        if (c.island == island && std::find(enemies.begin(), enemies.end(), c.owner) != enemies.end()) {
            hostiles.push_back(&c);
        }
    }
    if (rivals()) {
        // Open1602 (feedback 22): the city the soldiers stand by first, a natives' village last. In
        // the order of the world's cities, a computer landed beside a Kontor of the enemy it came for
        // and went for a village of natives it was also at war with on the same island.
        std::int64_t sx = 0;
        std::int64_t sy = 0;
        for (const std::uint32_t id : mine) {
            const Soldier* u = m_world.soldier(id);  // ai-view: eigen: its own soldiers
            sx += u->cell_x() / 2;
            sy += u->cell_y() / 2;
        }
        const WorldIsland& isl = island_of(island);
        sx = sx / static_cast<std::int64_t>(mine.size()) - isl.x;
        sy = sy / static_cast<std::int64_t>(mine.size()) - isl.y;
        const auto rank = [&](const City* c) {
            const Player* o = m_world.player(c->owner);  // ai-view: Regel: a natives player, as island_enemies
            const bool natives = o != nullptr && m_world.behaviour(*o) == FactionBehaviour::Natives;
            const std::int64_t d = c->warehouse_x && c->warehouse_y
                                       ? sea_distance(static_cast<std::int32_t>(*c->warehouse_x - sx),
                                                      static_cast<std::int32_t>(*c->warehouse_y - sy))
                                       : std::numeric_limits<std::int32_t>::max();
            return std::pair{natives, d};
        };
        std::ranges::stable_sort(hostiles, [&](const City* l, const City* r) { return rank(l) < rank(r); });
    }
    // Open1602 (issue 1032): beside a city of their own the soldiers wait at home until they are
    // enough to storm the towers over their way; each new recruit went alone and fell to them. A
    // party that cannot walk home (landed, or across a river) fights on.
    bool waits = false;
    bool holds = false;  // a razed city until a ship takes it over (takes_over)
    const bool may_wait = rivals() && home_island && !hostiles.empty() && walks_home(a, island, mine);
    for (const City* hc : hostiles) {
        const City& c = *hc;
        goals.clear();
        if (!razes(c.owner)) {
            waits = waits || may_wait;  // home, or against soldiers outside that city
            continue;
        }
        // docs/industrialist.md, siege: a tower far off waits. What the party gets to out of its
        // reach falls first, unchallenged.
        if (industrialist(a) && a.strategy.war_target == c.owner && island_threat(a, island) == 0) {
            clear_of_towers(a, c, mine, goals);
            if (!goals.empty()) {
                hostile = &c;
                break;
            }
        }
        if (may_wait) {
            const std::size_t lacking = storm_lacking(a, c, mine);
            if (lacking != 0 || a.strategy.war_party_city == city_param(c)) {
                arm_for_storm(a, c, lacking);
            }
            if (lacking != 0) {
                waits = true;
                continue;
            }
        }
        // Open1602: an aggressor's raid (or its party left after one) goes for the markets only: no
        // towers or houses, and the Kontor only once no market of the city stands (issue 979: the
        // party sailed off and left the Kontor of the city it had razed). Ending a raid clears the
        // war target, but the party remains hostile until peace is signed. A pending offer is no
        // licence to raze a shared island.
        const Player* owner = m_world.player(c.owner);  // ai-view: Regel: the public faction
        const bool defending = home_island && m_world.diplomacy().relation(a.player, c.owner).peace == Treaty::None;
        const bool limited = aggressor(a) && owner != nullptr &&
                             m_world.behaviour(*owner) == FactionBehaviour::Settlers &&
                             (a.strategy.war_target == c.owner ? a.strategy.raid : !defending);
        const IslandMap& map = island_of(island).map;
        for (const Production& pr : productions_on(island)) {
            if (!map.contains(pr.x, pr.y)) {
                continue;
            }
            const Tile t = tile(island, pr.x, pr.y);
            if (t.valid() && t.city == c.index && (t.prod == prod::kMarket || (!limited && t.prod == prod::kKontor)) &&
                !t.type->destroyed) {
                goals.emplace_back(pr.x, pr.y);
            }
        }
        if (limited && goals.empty() && c.warehouse_x && c.warehouse_y) {
            const Tile k = tile(island, *c.warehouse_x, *c.warehouse_y);
            if (k.valid() && k.city == c.index && k.prod == prod::kKontor && !k.type->destroyed) {
                goals.emplace_back(*c.warehouse_x, *c.warehouse_y);
            }
        }
        // Open1602 (issue 1235): a raid that razed the markets and the Kontor stood among the houses
        // until a ship came. While its war lasts it goes on to the houses, as a conquest does, unless
        // a tower still defends the city.
        const bool razes_on =
            limited && goals.empty() && a.strategy.war_target == c.owner && defenceless(island, c.index);
        if (rivals() && goals.empty() && (!limited || razes_on) && takes_over(a, c)) {
            holds = true;
            continue;
        }
        if (limited && !razes_on) {
            if (reachable_goals(a, island, c, mine, goals)) {
                hostile = &c;
                break;
            }
            goals.clear();
            continue;
        }
        if (rivals() && !goals.empty()) {
            // Open1602: a tower whose reach covers the way from the soldiers to the market shoots
            // them on the way, one by one, while they cannot hit back: those towers come first, as
            // a player takes them, the nearest to the soldiers first (towers_over_way).
            std::int64_t sx = 0;
            std::int64_t sy = 0;
            std::int64_t n = 0;
            for (const std::uint32_t id : mine) {
                if (const Soldier* u = m_world.soldier(id)) {
                    sx += u->cell_x();
                    sy += u->cell_y();
                    ++n;
                }
            }
            std::vector<std::pair<std::int32_t, std::int32_t>> over;
            for (const TowerCover& tc : n == 0 ? std::vector<TowerCover>{}
                                               : towers_over_way(a, c, static_cast<std::int32_t>(sx / n),
                                                                 static_cast<std::int32_t>(sy / n), true)) {
                over.emplace_back(tc.x, tc.y);
            }
            if (!over.empty() && reachable_goals(a, island, c, mine, over)) {
                goals = std::move(over);
                hostile = &c;
                for_tower = true;
                break;
            }
        }
        if (rivals() && goals.empty()) {
            // Open1602 (F15): with its markets and Kontor gone, a city with a tower is still
            // defended (city_defenceless) and cannot be taken. Its towers come first, the nearest
            // to the soldiers first; the original goes for its houses alone, and once these are
            // gone its soldiers stand in front of the tower for good.
            tower_goals(island, c, mine, goals);
            // Only the towers, so that a house within reach does not keep the soldiers from
            // cutting their way to a tower behind a forest; the houses when no way leads to one.
            if (!goals.empty() && reachable_goals(a, island, c, mine, goals)) {
                hostile = &c;
                for_tower = true;
                break;
            }
            goals.clear();
        }
        if (industrialist(a) && island_threat(a, island) == 0) {
            // docs/industrialist.md, siege: with no defender left on the island and no tower
            // over them, the services its people live by go before their houses.
            exposed_services(a, c, goals);
        }
        for (const House& h : m_world.houses()) {
            if (h.island == island && h.city == c.index && goals.size() < 16) {
                goals.emplace_back(h.x, h.y);
            }
        }
        if (classic()) {
            // The original takes the first hostile city on the island, even one with nothing left
            // to attack (a destroyed Kontor), and its soldiers stand there for good.
            hostile = &c;
            break;
        }
        // The original sends them to the markets even behind a wall, where they give up and get
        // the same order again: they stand in front of the wall for good.
        // Open1602 (feedback 22): only goals they can get to. Those it found none of were kept as
        // they were, and the soldiers across a river from them got the order again and again.
        if (reachable_goals(a, island, c, mine, goals)) {
            hostile = &c;  // Open1602: the first hostile city with something to attack
            break;
        }
        goals.clear();
    }
    if (hostile != nullptr) {
        // Open1602 (F15): a tower shoots back, and four soldiers fall one by one where all of them
        // take it: all go for a tower, and all cut the way to one together (trace trW: four of
        // seven cut a forest ring under its fire, the others stood).
        const bool tower = rivals() && !goals.empty() &&
                           (for_tower || is_tower(tile(island, goals.front().first, goals.front().second)));
        if (stale != 0) {
            log(a, "re-orders %zu soldiers on island %u whose target no longer stands (%s)", stale, island,
                tower ? "to a tower" : "to the city");
        }
        std::size_t next = 0;
        for (std::size_t g = 0; g < goals.size() && next < mine.size(); ++g) {
            const Tile own = tile(island, goals[g].first, goals[g].second);
            if (own.valid() && own.kind == kind::kForest && own.owner == a.player) {
                // Soldiers do not fell their own trees: the computer demolishes the one in the way,
                // as a player would, and the soldiers go on at the next pass.
                DemolishOrder cut;
                cut.player = a.player;
                cut.island = island;
                cut.from = TilePos{goals[g].first, goals[g].second};
                cut.to = cut.from;
                const std::size_t felled = execute(cut).demolished;
                log(a, "demolishes its own tree at %d,%d on island %u in the way of its soldiers: %s", goals[g].first,
                    goals[g].second, island, felled > 0 ? "done" : "refused");
                ordered = ordered || felled > 0;
                continue;
            }
            if (const auto rotation = own_gate(a, island, goals[g].first, goals[g].second)) {
                // Open1602 (issue 874): its own wall shuts the soldiers in. The computer builds a gate
                // into it, as a player would, or else demolishes the piece, and the soldiers go on
                // at the next pass.
                bool open = false;
                if (const assets::BuildingType* gate = by_id(id::kGate)) {
                    BuildOrder build;
                    build.player = a.player;
                    build.island = island;
                    build.orient_to_road = false;
                    build.items.push_back(BuildItem{gate->id, goals[g].first, goals[g].second, *rotation, 0});
                    const CommandResult r = execute(build);
                    open = r.build && r.build->placed > 0;
                }
                if (!open) {
                    DemolishOrder cut;
                    cut.player = a.player;
                    cut.island = island;
                    cut.from = TilePos{goals[g].first, goals[g].second};
                    cut.to = cut.from;
                    open = execute(cut).demolished > 0;
                }
                log(a, "opens its own wall at %d,%d on island %u in the way of its soldiers: %s", goals[g].first,
                    goals[g].second, island, open ? "done" : "refused");
                ordered = ordered || open;
                continue;
            }
            const std::size_t count = tower ? mine.size() : g == 0 ? 4 : 2;
            SoldierOrder order;
            order.player = a.player;
            order.attack = true;
            order.attack_move = rivals();  // a player's units chase only by such an order
            order.target = Target::building(island, static_cast<std::uint32_t>(goals[g].first),
                                            static_cast<std::uint32_t>(goals[g].second));
            for (std::size_t k = 0; k < count && next < mine.size(); ++k) {
                order.soldiers.push_back(mine[next++]);
            }
            if (execute(order).accepted) {
                ordered = true;
                given.insert(given.end(), order.soldiers.begin(), order.soldiers.end());
            }
        }
    } else {
        if (stale != 0) {
            log(a, "re-orders %zu soldiers on island %u whose target no longer stands (to the soldiers)", stale,
                island);
        }
        // The enemy soldier nearest to the middle of ours.
        const Soldier* enemy = nullptr;
        std::int64_t cx = 0;
        std::int64_t cy = 0;
        for (const std::uint32_t id : mine) {
            const Soldier* s = m_world.soldier(id);
            cx += s->pos_x;
            cy += s->pos_y;
        }
        cx /= static_cast<std::int64_t>(mine.size());
        cy /= static_cast<std::int64_t>(mine.size());
        std::int64_t best = -1;
        std::uint32_t enemy_count = 0;
        // Open1602 (feedback 22): soldiers on an island without a city of their own's, with nothing
        // there they can walk to, go for no enemy soldier they cannot reach either (across a river
        // they stood for good, an order every few seconds): a ship fetches them (fetch_stranded).
        // Issue 984: likewise where a city of their own on the island lies out of their reach, as
        // from the pier of a Kontor they razed.
        const WorldIsland& isl = island_of(island);
        const bool strand = rivals() && !waits && !walks_home(a, island, mine);
        std::vector<std::uint8_t> reach;
        if (strand) {
            reach = land_reach(a.player, island, mine);
        }
        const auto rw = static_cast<std::int32_t>(isl.map.width());
        const auto rh = static_cast<std::int32_t>(isl.map.height());
        const auto reached_at = [&](std::int32_t x, std::int32_t y) {
            return x >= 0 && y >= 0 && x < rw && y < rh &&
                   reach[static_cast<std::size_t>(y) * static_cast<std::size_t>(rw) + static_cast<std::size_t>(x)] != 0;
        };
        // On a tile they reach or next to one.
        const auto reached = [&](const Soldier& o) {
            const std::int32_t x = o.cell_x() / 2 - static_cast<std::int32_t>(isl.x);
            const std::int32_t y = o.cell_y() / 2 - static_cast<std::int32_t>(isl.y);
            return reached_at(x, y) || reached_at(x + 1, y) || reached_at(x - 1, y) || reached_at(x, y + 1) ||
                   reached_at(x, y - 1);
        };
        for (const Soldier& o : m_world.soldiers()) {
            if (o.island != island || o.away() || std::find(enemies.begin(), enemies.end(), o.owner) == enemies.end()) {
                continue;
            }
            if (strand && !reached(o)) {
                continue;
            }
            if (!razes(o.owner) &&
                (in_city_of(o.owner, o) || m_world.diplomacy().relation(a.player, o.owner).peace != Treaty::None)) {
                continue;  // defend meets those inside its own city
            }
            if (waits && in_city_of(o.owner, o)) {
                continue;  // under the towers they are too few for
            }
            ++enemy_count;
            const std::int64_t d = std::abs(o.pos_x - cx) + std::abs(o.pos_y - cy);
            if (best < 0 || d < best) {
                best = d;
                enemy = &o;
            }
        }
        if (enemy != nullptr) {
            SoldierOrder order;
            order.player = a.player;
            order.attack = true;
            order.attack_move = rivals();  // a player's units chase only by such an order
            order.target = Target::soldier(enemy->id);
            const std::uint32_t need = enemy_count + enemy_count / 4;
            for (std::size_t k = 0; k < mine.size() && k < need; ++k) {
                order.soldiers.push_back(mine[k]);
            }
            if (execute(order).accepted) {
                ordered = true;
                given.insert(given.end(), order.soldiers.begin(), order.soldiers.end());
            }
        } else if (holds) {
            // They stay to guard it.
        } else if (strand) {
            fetch_stranded(a, island, mine);
        } else if (waits) {
            peacetime_orders(a, island);  // to the Kontor or the doctor
        }
    }
    stop_rest();
    return ordered;
}

bool Engine::reinforced(const AiPlayer& a, std::uint16_t island, const std::vector<PlayerId>& enemies) {
    // A ship that boards for the island or sails to land there.
    return std::ranges::any_of(a.ships, [&](const ShipNote& n) {
        const City* t = n.mission == 5 || n.mission == 6 ? param_city(n.param) : nullptr;
        return t != nullptr ? t->island == island
                            : n.mission == kMissionLanding &&
                                  std::ranges::find(enemies, static_cast<PlayerId>(n.param)) != enemies.end();
    });
}

bool Engine::fetches(const AiPlayer& a, std::uint16_t island) const {
    return std::ranges::any_of(a.ships, [&](const ShipNote& n) {
        return n.mission == kMissionFetch && n.param == island &&
               m_world.ship(n.id) != nullptr;  // ai-view: eigen: its own ship
    });
}

void Engine::exposed_services(const AiPlayer& a, const City& c,
                              std::vector<std::pair<std::int32_t, std::int32_t>>& goals) const {
    const WorldIsland& isl = island_of(c.island);
    for (const Production& pr : m_world.productions()) {  // ai-view: gesehen: a city its soldiers stand by
        if (!pr.used || pr.island != c.island || !isl.map.contains(pr.x, pr.y)) {
            continue;
        }
        const Tile t = tile(c.island, pr.x, pr.y);
        // Those of the residents' needs: not the doctor, the gallows, the fire brigade or a palace.
        if (t.valid() && t.city == c.index && !t.type->destroyed &&
            ((t.prod >= prod::kWirt && t.prod <= prod::kTheater) || t.prod == prod::kSchule ||
             t.prod == prod::kHochschule) &&
            !under_tower(a, c.island, 2 * static_cast<std::int32_t>(isl.x + pr.x) + 1,
                         2 * static_cast<std::int32_t>(isl.y + pr.y) + 1)) {
            goals.emplace_back(pr.x, pr.y);
        }
    }
}

void Engine::clear_of_towers(const AiPlayer& a, const City& c, const std::vector<std::uint32_t>& party,
                             std::vector<std::pair<std::int32_t, std::int32_t>>& goals) const {
    const bool tower = std::ranges::any_of(m_world.towers(), [&](const Tower& t) {  // ai-view: gesehen: as under_tower
        return t.island == c.island && m_world.diplomacy().hostile(a.player, t.owner);
    });
    if (!tower) {
        return;  // the usual order: markets, Kontor, services, houses
    }
    const WorldIsland& isl = island_of(c.island);
    const auto w = static_cast<std::size_t>(isl.map.width());
    const LandMap& land = m_sim.m_combat.land();
    std::vector<std::uint8_t> seen(w * isl.map.height(), 0);
    std::vector<std::pair<std::int32_t, std::int32_t>> open;  // the nearest first
    const auto enter = [&](std::int32_t x, std::int32_t y, bool stands) {
        if (!isl.map.contains(x, y)) {
            return;
        }
        std::uint8_t& mark = seen[static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x)];
        const std::int32_t wx = static_cast<std::int32_t>(isl.x) + x;
        const std::int32_t wy = static_cast<std::int32_t>(isl.y) + y;
        if (mark != 0 || under_tower(a, c.island, 2 * wx + 1, 2 * wy + 1, kTowerLure8)) {
            return;
        }
        mark = 1;
        if (stands || land.tile(wx, wy, 0, nullptr, a.player) == LandMap::Cell::Walk) {
            open.emplace_back(x, y);
            return;
        }
        const Tile t = tile(c.island, x, y);
        if (!t.valid() || t.city != c.index || t.owner != c.owner || t.kind == kind::kWall ||
            t.kind == kind::kWallBeach || t.kind == kind::kGate || is_tower(t) || !destroyable(*t.type, false)) {
            return;
        }
        const std::pair<std::int32_t, std::int32_t> at{t.ox, t.oy};
        if (std::ranges::find(goals, at) == goals.end()) {
            goals.push_back(at);
        }
    };
    for (const std::uint32_t id : party) {
        const Soldier* u = m_world.soldier(id);  // ai-view: eigen: its own soldiers
        enter(u->cell_x() / 2 - static_cast<std::int32_t>(isl.x), u->cell_y() / 2 - static_cast<std::int32_t>(isl.y),
              true);
    }
    for (std::size_t i = 0; i < open.size() && goals.size() < 16; ++i) {
        const auto [x, y] = open[i];
        enter(x + 1, y, false);
        enter(x - 1, y, false);
        enter(x, y + 1, false);
        enter(x, y - 1, false);
    }
}

bool Engine::awaits_defenders(std::uint16_t island, const std::vector<std::uint32_t>& party,
                              const std::vector<PlayerId>& enemies) const {
    // Cannoneers ashore hold their fire line while an enemy soldier walks within twice their range but
    // not yet inside it. One already inside they fight by themselves, one that stands they go on past.
    // A patrol that circles there does not hold them for good: attack_orders asks for kHoldFireMs of
    // every two such spans of the war's clock.
    std::int32_t range8 = 0;
    std::int64_t cx = 0;
    std::int64_t cy = 0;
    std::size_t gunners = 0;
    for (const std::uint32_t id : party) {
        const Soldier* u = m_world.soldier(id);  // ai-view: eigen: its own soldiers
        const assets::FigureType* t = m_sim.m_figures->get(u->figure);
        cx += u->cell_x();
        cy += u->cell_y();
        if (t != nullptr && t->kind == figtype::kGunner) {
            ++gunners;
            range8 = std::max(range8, static_cast<std::int32_t>(t->combat.range8));
        }
    }
    if (2 * gunners < party.size() || gunners == 0) {
        return false;
    }
    const auto x = static_cast<std::int32_t>(cx / std::ssize(party));
    const auto y = static_cast<std::int32_t>(cy / std::ssize(party));
    return std::ranges::any_of(m_world.soldiers(), [&](const Soldier& o) {    // ai-view: gesehen: near its own soldiers
        const std::int32_t d = sea_distance(o.cell_x() - x, o.cell_y() - y);  // half tiles
        return o.island == island && !o.away() && !o.dying() && o.motion.phase == SoldierMotion::Phase::Run &&
               std::ranges::find(enemies, o.owner) != enemies.end() && d > range8 / 4 && d <= range8 / 2;
    });
}

const ShipNote* Engine::errand_note(const AiPlayer& a, const Ship& s, std::pair<std::int32_t, std::int32_t> at) const {
    const auto on = std::ranges::find(a.ships, s.id, &ShipNote::id);
    if (on == a.ships.end() || on->mission != 0 || s.id == a.settle.ship || s.id == a.settle.plan_ship ||
        (on->supply &&
         (std::ranges::any_of(s.cargo, [](const CargoSlot& h) { return h.ware != 0; }) || supply_run_urgent(a, s))) ||
        s.held || s.repairing || s.sinking || !healthy(s) || soldiers_aboard(s) != 0 ||
        (rivals() && !sails_safe(a, s, at))) {
        return nullptr;
    }
    return &*on;
}

/// Tries of a takeover's ship, one every 10 s while it lies still: it loads at home for up to 5 min.
constexpr std::uint8_t kTakeoverTries = 30;

bool Engine::takes_over(AiPlayer& a, const City& c) {
    // Open1602 (issue 1235): as a player does, an improved computer spares the houses of a city
    // whose markets and Kontor it razed and takes it over with a Kontor of its own on the ruin, for
    // which a ship brings the goods (takeover). Without the room, the gold or a ship for it the
    // houses are razed too.
    if (std::ranges::any_of(a.ships, [&](const ShipNote& n) {
            return n.mission == kMissionTakeover && n.param == city_param(c) &&
                   m_world.ship(n.id) != nullptr;  // ai-view: eigen: its own ship
        })) {
        return true;
    }
    const City* home = home_city(a);
    if (home == nullptr || !c.warehouse_x || !c.warehouse_y || population(c) == 0 || !defenceless(c.island, c.index) ||
        left_lately(a, c.island) || !war_settles(settle_room(a), war_colony_affordable(a))) {
        return false;
    }
    const Tile ruin = tile(c.island, *c.warehouse_x, *c.warehouse_y);
    if (!ruin.valid() || ruin.city != c.index || ruin.kind != kind::kHq || !ruin.type->destroyed) {
        return false;
    }
    const auto [hx, hy] = city_point(*home);
    Ship* best = nullptr;
    std::pair<bool, std::int32_t> best_d{};  // on a supply run, distance
    for (Ship* o : own_ships(a)) {
        const ShipNote* on = errand_note(a, *o, city_point(c));
        if (on == nullptr || !sails_safe(a, *o, {hx, hy})) {
            continue;
        }
        const std::pair d{on->supply, sea_distance(hx - std::int32_t{o->x}, hy - std::int32_t{o->y})};
        if (best == nullptr || d < best_d) {
            best = o;
            best_d = d;
        }
    }
    if (best == nullptr) {
        return false;
    }
    log(a, "ship %u is to take over city %u/%u of player %u", best->id, c.island, c.index, c.owner);
    ship_send(a, *best, Target::city_of(home->island, home->index), kMissionTakeover, city_param(c));
    note(a, best->id).counter = kTakeoverTries;
    return true;
}

BuildBill Engine::takeover_goods() const {
    // The Kontor, and a market for the houses, whose markets fell.
    BuildBill bill;
    for (const std::uint32_t id : {id::kKontor1, id::kMarket}) {
        if (const assets::BuildingType* b = by_id(id)) {
            bill.add(b->build_cost);
        }
    }
    return bill;
}

void Engine::takeover(AiPlayer& p, Ship& s, ShipNote& n) {
    // At home it loads, off the razed city (takes_over) it builds the Kontor. The tries are the counter.
    const std::uint32_t param = n.param;
    City* c = param_city(param);
    City* home = home_city(p);
    const auto& treaties = m_world.diplomacy();  // ai-view: Regel: shown to every player
    if (c == nullptr || c->owner == p.player || home == nullptr || population(*c) == 0 ||
        !defenceless(c->island, c->index) || treaties.relation(p.player, c->owner).peace != Treaty::None) {
        log(p, "ship %u: its city is no longer to be taken over", s.id);
        mission_end(p, s, n);
        return;
    }
    const std::uint16_t island = c->island;
    const std::uint8_t index = c->index;
    if (n.counter == 0) {
        log(p, "ship %u could not take over city %u/%u", s.id, island, index);
        p.left_islands.emplace_back(island, std::max<std::uint64_t>(now_ms(), 1));  // not again for a while
        mission_end(p, s, n);
        return;
    }
    const auto tries = static_cast<std::uint8_t>(n.counter - 1);
    const auto sail = [&](const Target& to) {
        ship_send(p, s, to, kMissionTakeover, param);
        n.counter = tries;
    };
    const auto& m = m_buildings.materials();
    const BuildBill bill = takeover_goods();
    const std::array goods{std::pair{m.wood, bill.wood}, std::pair{m.tools, bill.tools},
                           std::pair{m.bricks, bill.bricks}};
    const auto loaded = [&] {
        return std::ranges::all_of(goods, [&](const auto& g) { return s.load(g.first) >= g.second; });
    };
    if (!loaded()) {
        if (!ship_at_city(s, *home)) {
            sail(Target::city_of(home->island, home->index));
            return;
        }
        unload_at(*home, s, true, false);
        for (const auto& [ware, amount] : goods) {
            // What the home city has now: its stock comes and goes, and the ship gathers it.
            const std::uint32_t now = std::min(amount - std::min(amount, s.load(ware)), home->stock(ware));
            if (now == 0) {
                continue;
            }
            CargoTransfer t;
            t.player = p.player;
            t.ship = s.id;
            t.ware = ware;
            t.to_ship = true;
            t.amount = now;
            t.kontor_island = home->island;
            t.kontor_city = home->index;
            execute(t);
        }
        if (!loaded()) {
            n.counter = tries;
            return;
        }
    }
    const auto x = static_cast<std::int32_t>(*c->warehouse_x);
    const auto y = static_cast<std::int32_t>(*c->warehouse_y);
    const Target water = water_near(island, x, y);
    if (s.x != water.x || s.y != water.y) {
        sail(water);
        return;
    }
    BuildOrder order;
    order.player = p.player;
    order.island = island;
    order.ship = s.id;
    order.items.push_back(BuildItem{id::kKontor1, x, y, 0, 0});
    const CommandResult result = execute(order);
    c = city(island, index);
    if (c == nullptr || c->owner != p.player) {
        log(p, "ship %u: no Kontor on the ruin of city %u/%u: %s", s.id, island, index,
            result.build ? refusal_name(result.build->items.front().refusal) : "?");
        n.counter = tries;
        return;
    }
    log(p, "takes over city %u/%u with %u inhabitants", island, index, population(*c));
    // The computer's next round over its cities (root) goes on from here.
    ++p.cities;
    CityPlan& r = plan_of(p, island, index);
    r = CityPlan{};
    r.island = island;
    r.city = index;
    r.stage_ms = now_ms();
    r.land = free_land(island, index, &r.land_percent);
    unload_at(*c, s, false, false);
    n.mission = 0;
    n.param = 0;
    n.counter = 0;
}

void Engine::fetch_stranded(AiPlayer& a, std::uint16_t island, const std::vector<std::uint32_t>& soldiers) {
    // Open1602 (feedback 22): soldiers left where they can walk to nothing hostile, on an island
    // without a city of their own (landed across a river from the target, before #816, or the
    // target gone), stood there for good. As a player does, a ship fetches them; at home it unloads
    // them (troops_home). One ship for each island at a time: the free one nearest to them.
    if (fetches(a, island)) {
        return;
    }
    const Soldier* first = m_world.soldier(soldiers.front());  // ai-view: eigen: its own soldiers
    if (first == nullptr) {
        return;
    }
    // Open1602 (issue 1235): else a supply ship lying empty between two loads, as an attack takes one
    // (landing_ships): with every ship on supply runs the soldiers stood there for good.
    Ship* best = nullptr;
    std::pair<bool, std::int32_t> best_d{};  // on a supply run, distance
    for (Ship* o : own_ships(a)) {
        const ShipNote* on = errand_note(a, *o, {first->cell_x() / 2, first->cell_y() / 2});
        if (on == nullptr || free_berths(*o) == 0) {
            continue;
        }
        const std::pair d{on->supply, sea_distance(first->cell_x() / 2 - static_cast<std::int32_t>(o->x),
                                                   first->cell_y() / 2 - static_cast<std::int32_t>(o->y))};
        if (best == nullptr || d < best_d) {
            best = o;
            best_d = d;
        }
    }
    if (best == nullptr) {
        return;
    }
    auto water = boarding_water(a, *best, island, soldiers);
    if (!water && industrialist(a) && boards_here(a, *best, island, soldiers)) {
        water = Target::position(best->x, best->y);  // still off the beach where it landed them
    }
    if (!water || (industrialist(a) && under_tower(a, island, 2 * static_cast<std::int32_t>(water->x) + 1,
                                                   2 * static_cast<std::int32_t>(water->y) + 1))) {
        return;
    }
    log(a, "ship %u fetches soldiers from island %u, %zu there: nothing hostile they can walk to", best->id, island,
        soldiers.size());
    ship_send(a, *best, *water, kMissionFetch, island);
}

void Engine::fetch_garrisons(AiPlayer& p) {
    // Open1602 (issue 1268): a third of an army stood in quiet colonies while attacks on an enemy
    // team wanted for soldiers. As a player does, ships fetch them to the port the attacks start from.
    const City* port = attack_port(p);
    if (port == nullptr) {
        return;
    }
    for (const City& c : m_world.cities()) {  // ai-view: eigen: own cities
        if (c.owner != p.player || c.island == port->island || c.island == p.home_island ||
            island_threat(p, c.island) != 0) {
            continue;
        }
        std::vector<std::uint32_t> soldiers;
        for (const Soldier* s : muster(p, c)) {
            soldiers.push_back(s->id);
        }
        if (soldiers.size() >= kColonyGuard + kStormParty) {
            fetch_stranded(p, c.island, soldiers);
        }
    }
}

void Engine::fetch_aboard(AiPlayer& p, Ship& s, ShipNote& n) {
    // At the water off the stranded soldiers (fetch_stranded): those of the island not yet on their
    // way aboard are ordered aboard, until none is left there or the holds are full; with soldiers
    // aboard the ship is free again and takes them home (troops_home). The tries are the counter.
    const auto island = static_cast<std::uint16_t>(n.param);
    SoldierOrder order;
    order.player = p.player;
    order.target = Target::other_ship(s.id);
    bool walking = false;
    Ship full = s;                                 // with those on their way
    for (const Soldier& u : m_world.soldiers()) {  // ai-view: eigen: its own soldiers
        if (u.owner != p.player || u.island != island || u.away()) {
            continue;
        }
        if (u.target.kind == Target::Kind::Ship && u.target.ship == s.id) {
            walking = true;
            stow_unit(full, u.figure, 1, *m_sim.m_figures);
        } else if ((u.target.empty() || u.target.kind == Target::Kind::Position ||
                    u.target.kind == Target::Kind::Spot)) {
            order.soldiers.push_back(u.id);
        }
    }
    // A colony's garrison (fetch_garrisons) leaves a guard: those nearest to the Kontor.
    for (const City& c : m_world.cities()) {  // ai-view: eigen: own cities
        if (c.owner == p.player && c.island == island) {
            const std::vector<Soldier*> garrison = muster(p, c);
            for (std::size_t k = 0; k < std::min(kColonyGuard, garrison.size()); ++k) {
                std::erase(order.soldiers, garrison[k]->id);
            }
            break;
        }
    }
    order.soldiers = fitting(full, std::move(order.soldiers), free_berths(full));
    if (!order.soldiers.empty() && n.counter != 0) {
        execute(order);
        --n.counter;
        return;
    }
    if (walking && n.counter != 0) {
        --n.counter;
        return;
    }
    log(p, "ship %u has fetched %u soldiers from island %u", s.id, soldiers_aboard(s), island);
    n.mission = 0;
    n.param = 0;
    n.counter = 0;
}

std::vector<std::pair<std::int32_t, std::int32_t>> Engine::attack_targets(const City& c) const {
    // What a landing goes for: the markets (by origin), or the Kontor of a small city: all its
    // tiles, for it stands on the coast and its origin may be shut in between it and the beach.
    std::vector<std::pair<std::int32_t, std::int32_t>> targets;
    const IslandMap& map = island_of(c.island).map;
    for (const Production& pr : productions_on(c.island)) {
        if (!map.contains(pr.x, pr.y)) {
            continue;
        }
        const Tile tt = tile(c.island, pr.x, pr.y);
        if (tt.valid() && tt.city == c.index && tt.prod == prod::kMarket) {
            targets.emplace_back(pr.x, pr.y);
        }
    }
    if (targets.empty() && c.warehouse_x && c.warehouse_y) {
        const std::int32_t x0 = *c.warehouse_x;
        const std::int32_t y0 = *c.warehouse_y;
        std::uint32_t w = 1;
        std::uint32_t h = 1;
        if (const Tile k = tile(c.island, x0, y0); k.valid() && k.kind == kind::kHq) {
            rotated_size(*k.type, map.top(*c.warehouse_x, *c.warehouse_y).rotation, w, h);
        }
        for (std::int32_t y = y0; y < y0 + static_cast<std::int32_t>(h); ++y) {
            for (std::int32_t x = x0; x < x0 + static_cast<std::int32_t>(w); ++x) {
                targets.emplace_back(x, y);
            }
        }
    }
    return targets;
}

std::vector<std::uint8_t> Engine::attack_reach(const AiPlayer& p, std::uint16_t island, PlayerId owner,
                                               const std::vector<std::pair<std::int32_t, std::int32_t>>& from) const {
    // The tiles of `island` from which `p`'s soldiers get to the tiles `from` the way way_in takes
    // them: over land they walk, through trees of nobody, of `p` or of `owner`, and through
    // `owner`'s buildings, walls and towers.
    // Water, rivers, rock, and the buildings and walls of others close the way.
    const WorldIsland& isl = island_of(island);
    const IslandMap& map = isl.map;
    const auto w = static_cast<std::int32_t>(map.width());
    const auto h = static_cast<std::int32_t>(map.height());
    const LandMap& land = m_sim.m_combat.land();
    std::vector<std::uint8_t> reach(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
    const auto at = [w](std::int32_t x, std::int32_t y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
    };
    const auto passable = [&](std::int32_t x, std::int32_t y) {
        if (land.tile(static_cast<std::int32_t>(isl.x) + x, static_cast<std::int32_t>(isl.y) + y, 0, nullptr,
                      p.player) == LandMap::Cell::Walk) {
            return true;
        }
        const Tile t = tile(island, x, y);
        return t.valid() && !t.type->destroyed &&
               ((t.kind == kind::kForest && (t.owner == kNoPlayer || t.owner == p.player || t.owner == owner)) ||
                (t.owner == owner && destroyable(*t.type, false) && !razed_stands(t)));
    };
    std::vector<std::pair<std::int32_t, std::int32_t>> open;
    for (const auto& [x, y] : from) {
        if (map.contains(x, y) && reach[at(x, y)] == 0) {
            reach[at(x, y)] = 1;
            open.emplace_back(x, y);
        }
    }
    while (!open.empty()) {
        const auto [x, y] = open.back();
        open.pop_back();
        for (const auto& [dx, dy] : kSteps) {
            const std::int32_t nx = x + dx;
            const std::int32_t ny = y + dy;
            if (nx >= 0 && ny >= 0 && nx < w && ny < h && reach[at(nx, ny)] == 0 && passable(nx, ny)) {
                reach[at(nx, ny)] = 1;
                open.emplace_back(nx, ny);
            }
        }
    }
    return reach;
}

std::vector<std::uint8_t> Engine::land_reach(PlayerId owner, std::uint16_t island,
                                             const std::vector<std::uint32_t>& soldiers) const {
    const WorldIsland& isl = island_of(island);
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    std::vector<std::uint8_t> reach(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
    const auto at = [w](std::int32_t x, std::int32_t y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
    };
    std::vector<std::pair<std::int32_t, std::int32_t>> open;
    for (const std::uint32_t id : soldiers) {
        const Soldier* s = m_world.soldier(id);
        if (s == nullptr) {
            continue;
        }
        const std::int32_t x = s->cell_x() / 2 - static_cast<std::int32_t>(isl.x);
        const std::int32_t y = s->cell_y() / 2 - static_cast<std::int32_t>(isl.y);
        if (x >= 0 && y >= 0 && x < w && y < h && reach[at(x, y)] == 0) {
            reach[at(x, y)] = 1;  // where a soldier stands, whatever lies there
            open.emplace_back(x, y);
        }
    }
    walk_flood(owner, island, reach, std::move(open));
    return reach;
}

void Engine::walk_flood(PlayerId owner, std::uint16_t island, std::vector<std::uint8_t>& reach,
                        std::vector<std::pair<std::int32_t, std::int32_t>> open) const {
    const WorldIsland& isl = island_of(island);
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    const LandMap& land = m_sim.m_combat.land();
    const auto at = [w](std::int32_t x, std::int32_t y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
    };
    while (!open.empty()) {
        const auto [x, y] = open.back();
        open.pop_back();
        for (const auto& [dx, dy] : kSteps) {
            const std::int32_t nx = x + dx;
            const std::int32_t ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= w || ny >= h || reach[at(nx, ny)] != 0 ||
                land.tile(static_cast<std::int32_t>(isl.x) + nx, static_cast<std::int32_t>(isl.y) + ny, 0, nullptr,
                          owner) != LandMap::Cell::Walk) {
                continue;
            }
            reach[at(nx, ny)] = 1;
            open.emplace_back(nx, ny);
        }
    }
}

std::vector<std::uint8_t> Engine::walk_reach_to(const AiPlayer& p, const City& c, bool kontor) const {
    // The tiles of `c`'s island from which `p`'s soldiers can walk up to the city's buildings (with
    // `kontor`, to its Kontor), one flag per tile; none at all when nothing of the city is in reach.
    const WorldIsland& isl = island_of(c.island);
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    const LandMap& land = m_sim.m_combat.land();
    const auto at = [w](std::int32_t x, std::int32_t y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
    };
    const auto walk = [&](std::int32_t x, std::int32_t y) {
        return x >= 0 && y >= 0 && x < w && y < h &&
               land.tile(static_cast<std::int32_t>(isl.x) + x, static_cast<std::int32_t>(isl.y) + y, 0, nullptr,
                         p.player) == LandMap::Cell::Walk;
    };
    const std::int32_t goal = kontor ? kind::kHq : kind::kBuilding;
    std::vector<std::uint8_t> reach(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
    std::vector<std::pair<std::int32_t, std::int32_t>> open;
    for (std::int32_t y = 0; y < h; ++y) {
        for (std::int32_t x = 0; x < w; ++x) {
            // Most of the island is not the city's: its tiles are passed over without decoding them.
            const MapCell& cell = isl.map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
            if (cell.city != c.index || cell.owner != c.owner) {
                continue;
            }
            const Tile t = tile_of(cell, x, y);
            if (!t.valid() || t.kind != goal) {
                continue;
            }
            for (const auto& [dx, dy] : kSteps) {
                if (walk(x + dx, y + dy) && reach[at(x + dx, y + dy)] == 0) {
                    reach[at(x + dx, y + dy)] = 1;
                    open.emplace_back(x + dx, y + dy);
                }
            }
        }
    }
    walk_flood(p.player, c.island, reach, std::move(open));
    return reach;
}

bool Engine::way_out(const AiPlayer& p, std::uint16_t island, const CastleEntry& e) const {
    // Open1602 (F4): units released from a castle step out on the cell next to it the engine
    // picks and walk to the rally point, the Kontor. Where trees, walls or buildings close that
    // cell off from the Kontor, they would stand there for good: they stay in the castle instead.
    const auto cell = m_sim.military().exit_cell(island, e.x, e.y);
    const City* c = cell ? city(island, tile(island, e.x, e.y).city) : nullptr;
    if (c == nullptr || c->owner != p.player) {
        return true;  // the engine releases nobody, or the castle is not in a city of its own
    }
    const std::vector<std::uint8_t> reach = walk_reach_to(p, *c, true);
    const WorldIsland& isl = island_of(island);
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    const std::int32_t x = cell->first / 2 - static_cast<std::int32_t>(isl.x);
    const std::int32_t y = cell->second / 2 - static_cast<std::int32_t>(isl.y);
    const auto key = std::tuple{p.player, island, e.x, e.y};
    const auto kept = std::ranges::find(m_castles_kept, key);
    if (x < 0 || y < 0 || x >= w || y >= h ||
        reach[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)] != 0) {
        if (kept != m_castles_kept.end()) {
            m_castles_kept.erase(kept);
        }
        return true;
    }
    if (kept == m_castles_kept.end()) {
        m_castles_kept.push_back(key);
        log(p, "castle at %u,%u keeps its units: its way out is cut off from the Kontor", e.x, e.y);
    }
    return false;
}

void Engine::open_way(AiPlayer& p, std::uint16_t island, const CastleEntry& e) {
    // As a player does: a road through the trees and fields that shut the castle's way out off from
    // the Kontor. Its units stayed inside for good, and it trained no more swordsmen and cavalry.
    const auto cell = m_sim.military().exit_cell(island, e.x, e.y);
    const City* c = cell ? city(island, tile(island, e.x, e.y).city) : nullptr;
    if (c == nullptr) {
        return;
    }
    const std::vector<std::uint8_t> reach = walk_reach_to(p, *c, true);
    const WorldIsland& isl = island_of(island);
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    const LandMap& land = m_sim.m_combat.land();
    const auto walks = [&](std::int32_t k) {
        return land.tile(static_cast<std::int32_t>(isl.x) + k % w, static_cast<std::int32_t>(isl.y) + k / w, 0, nullptr,
                         p.player) == LandMap::Cell::Walk;
    };
    // The way with the fewest tiles of road: tiles they walk on cost nothing.
    std::vector<std::int32_t> prev(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), -1);
    std::vector<std::uint8_t> done(prev.size(), 0);
    std::deque<std::pair<std::int32_t, std::int32_t>> open;  // tile, the one before it
    const std::int32_t from =
        (cell->second / 2 - static_cast<std::int32_t>(isl.y)) * w + cell->first / 2 - static_cast<std::int32_t>(isl.x);
    if (from < 0 || from >= w * h) {
        return;
    }
    open.emplace_back(from, from);
    while (!open.empty()) {
        const auto [k, before] = open.front();
        open.pop_front();
        if (done[static_cast<std::size_t>(k)] != 0) {
            continue;
        }
        done[static_cast<std::size_t>(k)] = 1;
        prev[static_cast<std::size_t>(k)] = before;
        if (reach[static_cast<std::size_t>(k)] != 0) {
            BuildOrder order;
            order.player = p.player;
            order.island = island;
            for (std::int32_t at = k; at != from; at = prev[static_cast<std::size_t>(at)]) {
                // And the tile beyond them: the sweep tears a lone piece of road down again.
                const std::int32_t ground = tile(island, at % w, at / w).kind;
                if (!walks(at) || (!walks(prev[static_cast<std::size_t>(at)]) &&
                                   (ground == kind::kGround || ground == kind::kForest))) {
                    order.items.push_back(BuildItem{id::kRoadDirt, at % w, at / w, 0, 0});
                }
            }
            const CommandResult r = execute(order);
            if (r.build && r.build->placed != 0) {
                log(p, "castle at %u,%u: %zu tiles of road open its way out", e.x, e.y, r.build->placed);
            }
            return;
        }
        for (const auto& [dx, dy] : kSteps) {
            const std::int32_t x = k % w + dx;
            const std::int32_t y = k / w + dy;
            if (x < 0 || y < 0 || x >= w || y >= h || done[static_cast<std::size_t>(y * w + x)] != 0) {
                continue;
            }
            if (walks(y * w + x)) {
                open.emplace_front(y * w + x, k);
                continue;
            }
            const Tile t = tile(island, x, y);
            if (t.valid() && t.city == c->index && (t.kind == kind::kForest || t.kind == kind::kRuin)) {
                open.emplace_back(y * w + x, k);
            }
        }
    }
}

void Engine::tower_goals(std::uint16_t island, const City& hostile, const std::vector<std::uint32_t>& soldiers,
                         std::vector<std::pair<std::int32_t, std::int32_t>>& goals) const {
    std::int64_t cx = 0;
    std::int64_t cy = 0;
    std::int64_t n = 0;
    for (const std::uint32_t id : soldiers) {
        const Soldier* s = m_world.soldier(id);
        if (s == nullptr) {
            continue;
        }
        cx += s->cell_x() / 2;
        cy += s->cell_y() / 2;
        ++n;
    }
    if (n == 0) {
        return;
    }
    const WorldIsland& isl = island_of(island);
    cx = cx / n - isl.x;
    cy = cy / n - isl.y;
    std::vector<std::tuple<std::int64_t, std::int32_t, std::int32_t>> towers;  // distance, origin
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    for (std::int32_t y = 0; y < h; ++y) {
        for (std::int32_t x = 0; x < w; ++x) {
            const Tile t = tile(island, x, y);
            if (t.valid() && t.origin && t.city == hostile.index && t.owner == hostile.owner && is_tower(t) &&
                !t.type->destroyed) {
                towers.emplace_back(std::abs(x - cx) + std::abs(y - cy), x, y);
            }
        }
    }
    std::ranges::sort(towers);
    for (const auto& [d, x, y] : towers) {
        goals.emplace_back(x, y);
    }
}

bool Engine::reachable_goals(const AiPlayer& a, std::uint16_t island, const City& hostile,
                             const std::vector<std::uint32_t>& soldiers,
                             std::vector<std::pair<std::int32_t, std::int32_t>>& goals) const {
    if (goals.empty()) {
        return false;
    }
    const std::vector<std::uint8_t> reach = land_reach(a.player, island, soldiers);
    const WorldIsland& isl = island_of(island);
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    const auto at = [w](std::int32_t x, std::int32_t y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
    };
    const auto reached = [&](std::int32_t x, std::int32_t y) {
        return x >= 0 && y >= 0 && x < w && y < h && reach[at(x, y)] != 0;
    };
    // The tiles of the goals, by the goal's index; a goal is kept when one of its tiles lies next
    // to one the soldiers reach.
    constexpr std::int16_t kNone = -1;
    std::vector<std::int16_t> goal_at(reach.size(), kNone);
    std::vector<std::uint8_t> keep(goals.size(), 0);
    for (std::int32_t y = 0; y < h; ++y) {
        for (std::int32_t x = 0; x < w; ++x) {
            const Tile t = tile(island, x, y);
            if (!t.valid() || t.city != hostile.index || t.owner != hostile.owner) {
                continue;
            }
            for (std::size_t g = 0; g < goals.size(); ++g) {
                if (goals[g].first != t.ox || goals[g].second != t.oy) {
                    continue;
                }
                goal_at[at(x, y)] = static_cast<std::int16_t>(g);
                if (reached(x - 1, y) || reached(x + 1, y) || reached(x, y - 1) || reached(x, y + 1)) {
                    keep[g] = 1;
                }
                break;
            }
        }
    }
    std::vector<std::pair<std::int32_t, std::int32_t>> kept;
    for (std::size_t g = 0; g < goals.size(); ++g) {
        if (keep[g] != 0) {
            kept.push_back(goals[g]);
        }
    }
    if (kept.empty()) {
        if (const auto in = way_in(a, island, hostile, reach, goal_at)) {
            kept.push_back(*in);
        }
    }
    if (kept.empty()) {
        return false;
    }
    goals = std::move(kept);
    return true;
}

std::optional<std::pair<std::int32_t, std::int32_t>> Engine::way_in(const AiPlayer& a, std::uint16_t island,
                                                                    const City& hostile,
                                                                    const std::vector<std::uint8_t>& reach,
                                                                    const std::vector<std::int16_t>& goal_at) const {
    // The cheapest way from where the soldiers stand to a goal, over open land and through what
    // they can knock down: trees of anyone and fields of nobody or of the enemy, and the enemy's buildings,
    // walls, gates and towers. Each of those costs by its hit points (the sturdy kinds take only
    // 51/128 of a hit without cannons), so a forest is cut through before a wall is broken and a
    // short way round beats both. The answer is the first such obstacle on the way, by its origin.
    const WorldIsland& isl = island_of(island);
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    const LandMap& land = m_sim.m_combat.land();
    const auto at = [w](std::int32_t x, std::int32_t y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
    };
    constexpr std::uint32_t kBlocked = 0;
    // What entering tile (x, y) costs: 1 for open land, more for an obstacle, kBlocked for none.
    const auto cost = [&](std::int32_t x, std::int32_t y) -> std::uint32_t {
        if (land.tile(static_cast<std::int32_t>(isl.x) + x, static_cast<std::int32_t>(isl.y) + y, 0, nullptr,
                      a.player) == LandMap::Cell::Walk) {
            return 1;
        }
        const Tile t = tile(island, x, y);
        if (!t.valid() || t.type->destroyed) {
            return kBlocked;
        }
        // Trees of nobody and of the enemy: the soldiers fell those, the computer demolishes its own
        // (attack_orders); its own woods closed the way for good (feedback after 0.9.1). A third
        // player's tree is no way: felling it is an attack, which declared war on the natives
        // (feedback 22).
        const bool tree =
            t.kind == kind::kForest && (t.owner == kNoPlayer || t.owner == a.player || t.owner == hostile.owner);
        // Open1602 (issue 874): its own wall shut its soldiers in for good; the computer opens a
        // gate in it (attack_orders), at the cost of breaking an enemy wall, so not for a short cut.
        const bool own_wall = own_gate(a, island, x, y).has_value();
        const bool building = (t.owner == hostile.owner && destroyable(*t.type, false) && !razed_stands(t)) || own_wall;
        if (!tree && !building) {
            return kBlocked;
        }
        const std::uint32_t hp = std::max<std::uint32_t>(1, t.type->max_health / 32);
        return 1 + 2 * (building ? hp * 5 / 2 : hp);
    };
    constexpr std::uint32_t kFar = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> dist(reach.size(), kFar);
    std::vector<std::int32_t> from(reach.size(), -1);
    using Entry = std::pair<std::uint32_t, std::uint32_t>;  // cost, tile; ties go to the lower tile
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
    for (std::size_t i = 0; i < reach.size(); ++i) {
        if (reach[i] != 0) {
            dist[i] = 0;
            open.emplace(0, static_cast<std::uint32_t>(i));
        }
    }
    while (!open.empty()) {
        const auto [d, i] = open.top();
        open.pop();
        if (d != dist[i]) {
            continue;
        }
        if (goal_at[i] >= 0) {
            // Back along the way: the obstacle nearest to the soldiers.
            auto k = static_cast<std::int32_t>(i);
            auto first = k;
            while (from[static_cast<std::size_t>(k)] >= 0) {
                first = k;
                k = from[static_cast<std::size_t>(k)];
            }
            const Tile t = tile(island, first % w, first / w);
            return std::pair{t.ox, t.oy};
        }
        const auto x = static_cast<std::int32_t>(i % static_cast<std::uint32_t>(w));
        const auto y = static_cast<std::int32_t>(i / static_cast<std::uint32_t>(w));
        for (const auto& [dx, dy] : kSteps) {
            const std::int32_t nx = x + dx;
            const std::int32_t ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= w || ny >= h) {
                continue;
            }
            const std::size_t n = at(nx, ny);
            const std::uint32_t c = goal_at[n] >= 0 ? 1 : cost(nx, ny);
            if (c == kBlocked || d + c >= dist[n]) {
                continue;
            }
            dist[n] = d + c;
            from[n] = static_cast<std::int32_t>(i);
            open.emplace(d + c, static_cast<std::uint32_t>(n));
        }
    }
    return std::nullopt;
}

std::optional<std::uint8_t> Engine::own_gate(const AiPlayer& a, std::uint16_t island, std::int32_t x,
                                             std::int32_t y) const {
    if (classic()) {
        return std::nullopt;
    }
    const Tile t = tile(island, x, y);
    if (!t.valid() || t.type->destroyed || t.owner != a.player || t.kind != kind::kWall) {
        return std::nullopt;
    }
    const auto wall = [&](std::int32_t nx, std::int32_t ny) {
        const std::int32_t k = tile(island, nx, ny).kind;
        return k == kind::kWall || k == kind::kWallBeach || k == kind::kGate || k == kind::kTower ||
               k == kind::kTowerBeach;
    };
    const bool along_x = wall(x - 1, y) && wall(x + 1, y);
    const bool along_y = wall(x, y - 1) && wall(x, y + 1);
    if (along_x == along_y) {
        return std::nullopt;  // a corner, a crossing or a lone piece: no gate goes there
    }
    // As wall_item's gate on a road: 2 opens the way along x, 1 along y.
    return static_cast<std::uint8_t>(along_y ? 2 : 1);
}

bool Engine::defend(AiPlayer& a, std::uint16_t island, const std::vector<PlayerId>& enemies) {
    // Open1602: enemy soldiers inside one of its cities come before everything else. The original
    // meets only the enemy soldier nearest to the middle of its free soldiers, with a quarter more
    // than the enemy has, and goes for a hostile city on the island first: its soldiers stand by or
    // march off while the enemy burns its own city.
    const auto intruder = [&](const Soldier& o) {
        return o.island == island && !o.away() && std::find(enemies.begin(), enemies.end(), o.owner) != enemies.end() &&
               in_city_of(a.player, o);
    };
    const auto& near = m_world.soldiers();  // ai-view: gesehen: enemy soldiers inside its own city are in its sight
    if (std::ranges::none_of(near, intruder)) {
        return false;
    }
    // Open1602 (feedback 19, K6): the trained units in its castles on the island come out at once and
    // join the defence; at the recruiting's pace, one a castle every 6 s and none beyond its army's
    // cap, they stayed inside while enemy cavalry burnt the city. Before the intruders are listed:
    // the new soldiers may move the list.
    for (const CostBuilding& b : m_world.cost_buildings()) {
        if (!trained_in(b, a.player, island)) {
            continue;
        }
        CastleOrder out;
        out.player = a.player;
        out.island = island;
        out.x = b.x;
        out.y = b.y;
        out.op = CastleOrder::Op::ReleaseAll;
        if (execute(out).accepted) {
            log(a, "castle at %u,%u sends its units against the intruders", unsigned{b.x}, unsigned{b.y});
        }
    }
    std::vector<const Soldier*> intruders;
    for (const Soldier& o : m_world.soldiers()) {
        if (intruder(o)) {
            intruders.push_back(&o);
        }
    }
    // Every soldier that is not fighting a unit already or on its way to the doctor: free ones,
    // guards and those attacking enemy buildings come back. Each goes for the intruder nearest to it.
    std::vector<SoldierOrder> orders;
    for (const Soldier& s : m_world.soldiers()) {
        if (s.owner != a.player || s.island != island || s.away() || s.target.kind == Target::Kind::Soldier) {
            continue;
        }
        if (s.target.kind == Target::Kind::Building) {
            const Tile t = tile(island, static_cast<std::int32_t>(s.target.x), static_cast<std::int32_t>(s.target.y));
            if (t.valid() && t.owner == a.player) {
                continue;  // healing
            }
        }
        const Soldier* best = nullptr;
        std::int64_t best_d = 0;
        for (const Soldier* o : intruders) {
            const std::int64_t d = std::abs(o->pos_x - s.pos_x) + std::abs(o->pos_y - s.pos_y);
            if (best == nullptr || d < best_d) {
                best = o;
                best_d = d;
            }
        }
        if (best == nullptr) {
            break;  // not reached: there is an intruder
        }
        const Target target = Target::soldier(best->id);
        auto it = std::find_if(orders.begin(), orders.end(), [&](const SoldierOrder& o) { return o.target == target; });
        if (it == orders.end()) {
            SoldierOrder order;
            order.player = a.player;
            order.attack = true;
            order.attack_move = rivals();  // a player's units chase only by such an order
            order.target = target;
            orders.push_back(order);
            it = orders.end() - 1;
        }
        it->soldiers.push_back(s.id);
    }
    bool ordered = false;
    for (const SoldierOrder& order : orders) {
        ordered = execute(order).accepted || ordered;
    }
    return ordered;
}

std::optional<std::uint16_t> Engine::next_watched_island() {
    const auto n = static_cast<std::uint32_t>(m_world.islands().size());
    if (classic()) {
        // The original looks at one island per step, whether anything stands there or not, so on a
        // world with many islands its soldiers wait long for their orders.
        m_state.island_cursor = (m_state.island_cursor + 1) % n;
        return static_cast<std::uint16_t>(m_state.island_cursor);
    }
    // Open1602: the next island where a computer has soldiers and whose clock has run down.
    std::vector<std::uint8_t> manned(n, 0);
    for (const Soldier& s : m_world.soldiers()) {
        const Player* pl = m_world.player(s.owner);
        if (s.island < n && !s.away() && pl != nullptr && pl->role == PlayerRole::Computer) {
            manned[s.island] = 1;
        }
    }
    // Trained units in a computer's castle can defend the island too (defend releases them).
    for (const CostBuilding& b : m_world.cost_buildings()) {
        if (b.kind != CostBuilding::Kind::Castle || b.island >= n) {
            continue;
        }
        const PlayerId owner = island_of(b.island).map.top(b.x, b.y).owner;
        const Player* pl = m_world.player(owner);  // ai-view: Regel: a player's role is public
        if (pl != nullptr && pl->role == PlayerRole::Computer && trained_in(b, owner, b.island)) {
            manned[b.island] = 1;
        }
    }
    for (std::uint32_t k = 0; k < n; ++k) {
        m_state.island_cursor = (m_state.island_cursor + 1) % n;
        if (manned[m_state.island_cursor] != 0 && now_ms() >= m_state.islands[m_state.island_cursor].next_ms) {
            return static_cast<std::uint16_t>(m_state.island_cursor);
        }
    }
    return std::nullopt;
}

void Engine::island_controller() {
    const auto n = static_cast<std::uint32_t>(m_world.islands().size());
    if (n == 0 || m_state.islands.size() != n) {
        return;
    }
    const std::optional<std::uint16_t> next = next_watched_island();
    if (!next) {
        return;
    }
    const std::uint16_t island = *next;
    IslandWatch& w = m_state.islands[island];
    if (now_ms() < w.next_ms) {
        return;
    }
    bool ordered = false;
    bool conflict = false;
    for (AiPlayer& a : m_state.players) {
        if (a.pirates ||
            (soldiers_on_island(a.player, island) == 0 && (classic() || !castle_ready(a.player, island)))) {
            continue;
        }
        const Player* pa = m_world.player(a.player);
        if (pa == nullptr || pa->role != PlayerRole::Computer) {
            continue;
        }
        const std::vector<PlayerId> enemies = island_enemies(a, island);
        if (enemies.empty()) {
            peacetime_orders(a, island);
            continue;
        }
        conflict = true;
        if (!classic() && defend(a, island, enemies)) {
            ordered = true;
            continue;
        }
        ordered = attack_orders(a, island, enemies) || ordered;
    }
    // After orders the original looks again at the island's next turn, one round over all islands
    // later; Open1602 visits only manned islands, so it waits a second instead.
    const std::uint64_t again = classic() ? 0 : 1'000;
    w.next_ms = now_ms() + (conflict && ordered ? again : conflict ? 3'000 : 8'000);
}

}  // namespace o1602::sim::ai
