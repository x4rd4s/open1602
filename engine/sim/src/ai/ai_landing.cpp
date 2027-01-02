// SPDX-License-Identifier: GPL-3.0-or-later
// Where and with what strength the computers land: beaches, walls and towers in the way, shelling
// and what a storm needs.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_set>

#include "ai_engine.hpp"
#include "ai_tables.hpp"
#include "ai_view.hpp"
#include "ai_war.hpp"

#include "o1602/sim/combat.hpp"
#include "o1602/sim/land_paths.hpp"
#include "o1602/sim/mission.hpp"
#include "o1602/sim/sea_paths.hpp"
#include "o1602/sim/ships.hpp"

namespace o1602::sim::ai {

namespace {

/// Counts one unit of `figure` in a list of figure and count (only the log).
void tally(std::vector<std::pair<std::uint16_t, std::uint32_t>>& list, std::uint16_t figure) {
    auto it = std::ranges::find(list, figure, &std::pair<std::uint16_t, std::uint32_t>::first);
    if (it == list.end()) {
        list.emplace_back(figure, 1);
    } else {
        ++it->second;
    }
}

/// A list of figure and count as the log writes it: "figure x count " each.
std::string tallied(const std::vector<std::pair<std::uint16_t, std::uint32_t>>& list) {
    std::string out;
    for (const auto& [figure, count] : list) {
        out += std::to_string(figure) + "x" + std::to_string(count) + " ";
    }
    return out;
}

/// How often the log follows a landing party: once a minute of game time (only the log).
constexpr std::uint64_t kLandingLogMs = 60'000;

}  // namespace

void Engine::plan_landing(AiPlayer& p, Ship& s, ShipNote& n) {
    // A beach near the target's markets, away from its towers and soldiers.
    const City* t = param_city(n.param);
    if (t == nullptr || t->owner == p.player ||
        (building_count(*t) <= 3 && !team_enemies(m_world, p.player, t->owner)) ||
        m_world.diplomacy().relation(p.player, t->owner).peace == Treaty::Signed ||
        ((!rivals() || !team_enemies(m_world, p.player, t->owner)) &&
         soldiers_on_island(p.player, t->island) >= landing_most(p))) {
        mission_end(p, s, n);
        return;
    }
    const auto beach = landing_beach(p, *t);
    if (!beach) {
        if (rivals()) {
            breach(p, s, n, *t);
        } else {
            mission_end(p, s, n);
        }
        return;
    }
    // Open1602 (3b): the towers that cover the landing or the way from it to the city are shelled
    // first by enough warships, as a player does, while the troops wait aboard at home; where none
    // can, the landing is called off (shell_towers).
    if (rivals()) {
        if (const auto towers = covering_towers(p, *t, *beach); !towers.empty()) {
            shell_towers(p, s, n, *t, towers, *beach);
            return;
        }
        convoy_sails(p, s, n, *t, *beach);
        return;
    }
    ship_send(p, s, water_near(t->island, beach->first, beach->second), kMissionLanding, t->owner);
}

std::uint32_t Engine::landing_most(const AiPlayer& p) const {
    return rivals() ? kLandingMost[std::min<std::size_t>(difficulty(p.player), kLandingMost.size() - 1)] : 8U;
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> Engine::party_ashore(const AiPlayer& p,
                                                                          std::uint16_t island) const {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> out;
    for (const Soldier& u : m_world.soldiers()) {  // ai-view: eigen: its own soldiers
        if (u.owner == p.player && u.island == island && !u.away() && !u.dying()) {
            out.emplace_back(u.figure, u.health);
        }
    }
    return out;
}

std::size_t Engine::attack_keeps(std::size_t soldiers) noexcept {
    return std::min(soldiers / 3, soldiers - std::min(soldiers, kLeastParty));
}

std::size_t Engine::attack_keeps(const AiPlayer& p, std::size_t soldiers) const {
    const std::size_t third = attack_keeps(soldiers);
    if (third <= kColonyGuard || !presses_team_enemy(p)) {
        return third;
    }
    // No more than the enemy team could land with: against its last city an army stood at home.
    const View seen = view(p);
    std::size_t enemies = 0;
    for (const Soldier& u : m_world.soldiers()) {  // ai-view: gesehen: soldiers on the islands it knows
        enemies += !u.away() && team_enemies(m_world, p.player, u.owner) &&
                           (seen.omniscient_level() || seen.knows_island(u.island))
                       ? 1U
                       : 0U;
    }
    return std::min(third, std::max(kColonyGuard, enemies));
}

std::size_t Engine::attack_goes(const AiPlayer& p, std::size_t home, const std::vector<Ship*>& ships) const {
    std::size_t aboard = 0;
    for (const Ship* s : ships) {
        aboard += soldiers_aboard(*s);
    }
    return home - std::min(home, attack_keeps(p, home + aboard));
}

std::uint32_t Engine::attack_room(AiPlayer& p, const Ship& s, const City& home, std::uint32_t param) {
    const std::uint32_t holds = free_berths(s);
    const City* t = param_city(param);
    if (t == nullptr) {
        return holds;
    }
    const auto near = soldiers_near(p.player, home, 8, SIZE_MAX);
    const auto all = muster(p, home);
    std::size_t party = all.size();
    std::size_t elsewhere = 0;  // on their way aboard the attack's other ships
    for (const ShipNote& o : p.ships) {
        const Ship* os = m_world.ship(o.id);  // ai-view: eigen: its own ships
        if (os == nullptr || o.param != param || (o.mission != 5 && o.mission != 6)) {
            continue;
        }
        party += soldiers_aboard(*os);
        if (o.id != s.id) {
            elsewhere += static_cast<std::size_t>(std::ranges::count_if(near, [&](const Soldier* u) {
                return u->target.kind == Target::Kind::Ship && u->target.ship == o.id;
            }));
        }
    }
    const std::size_t ashore = soldiers_on_island(p.player, t->island);
    const std::size_t most = attack_most(p, *t);
    const std::size_t go = std::min<std::size_t>(party - attack_keeps(p, party), most - std::min(most, ashore));
    // Those at their posts stay first, then some of those at the Kontor.
    const std::size_t posted = all.size() - near.size() - walking_to_port(p.player, home);
    const std::size_t stay = party - go > posted ? party - go - posted : std::size_t{0};
    return static_cast<std::uint32_t>(
        std::min<std::size_t>(holds, near.size() > stay + elsewhere ? near.size() - stay - elsewhere : std::size_t{0}));
}

std::size_t Engine::attack_most(const AiPlayer& p, const City& t) const {
    return city_towers(p, t).empty() && !team_enemies(m_world, p.player, t.owner) ? landing_most(p) : SIZE_MAX;
}

std::vector<Soldier*> Engine::muster(const AiPlayer& p, const City& home) {
    std::vector<Soldier*> out = soldiers_near(p.player, home, 8, SIZE_MAX);
    const std::unordered_set<const Soldier*> near(out.begin(), out.end());
    // Not those no way leads from to the Kontor: counted for each attack, they never came, and the
    // ships left empty.
    const WorldIsland& isl = island_of(home.island);
    // Worked out for the first soldier it is asked of: the flood of a giant island takes some 10 ms,
    // and every look of the logistics musters, mostly with no soldier far from the Kontor.
    std::optional<std::vector<std::uint8_t>> flooded;
    const auto comes = [&](const Soldier& s) {
        if (!flooded) {
            flooded = rivals() ? walk_reach_to(p, home, true) : std::vector<std::uint8_t>{};
        }
        const std::vector<std::uint8_t>& reach = *flooded;
        const std::int32_t x = s.cell_x() / 2 - static_cast<std::int32_t>(isl.x);
        const std::int32_t y = s.cell_y() / 2 - static_cast<std::int32_t>(isl.y);
        return reach.empty() ||
               (isl.map.contains(x, y) &&
                reach[static_cast<std::size_t>(y) * isl.map.width() + static_cast<std::size_t>(x)] != 0);
    };
    for (Soldier& s : m_world.soldiers()) {  // ai-view: eigen: its own soldiers
        if (s.owner == p.player && s.island == home.island && !s.away() && !near.contains(&s) &&
            (s.target.empty() || s.target.kind == Target::Kind::Position || s.target.kind == Target::Kind::Spot) &&
            comes(s)) {
            out.push_back(&s);
        }
    }
    return out;
}

std::size_t Engine::walking_to_port(PlayerId owner, const City& home) {
    if (!home.warehouse_x || !home.warehouse_y) {
        return 0;
    }
    const Target rally = port_rally(island_of(home.island), home);
    const auto near = soldiers_near(owner, home, 8, SIZE_MAX);
    const auto there = [&](const Soldier& s) {
        return s.owner == owner && s.island == home.island && !s.away() && s.target == rally;
    };
    const auto all = std::ranges::count_if(m_world.soldiers(), there);  // ai-view: eigen: its own soldiers
    const auto arrived = std::ranges::count_if(near, [&](const Soldier* s) { return there(*s); });
    return static_cast<std::size_t>(all - arrived);
}

Engine::Convoy Engine::plan_garrison(AiPlayer& p, const City& t, const City& home, const std::vector<Ship*>& ships,
                                     std::pair<std::int32_t, std::int32_t> from,
                                     const std::vector<TowerCover>& shelled) {
    bool guarded = !city_towers(p, t).empty();
    for (const Soldier& o : m_world.soldiers()) {  // ai-view: gesehen: soldiers on an island it knows
        guarded = guarded || (o.island == t.island && !o.away() && fought_at(p, t, o.owner));
    }
    if (!guarded) {
        // One ship, if it takes more than kFewSoldiers (start_attack), or as many small ones as do.
        std::size_t holds = 0;
        std::size_t small = 0;
        for (const Ship* s : ships) {
            const std::size_t takes = free_berths(*s) + soldiers_aboard(*s);
            if (takes > kFewSoldiers) {
                return Convoy{1, 0, 0, 0};
            }
            if (holds <= kFewSoldiers) {
                holds += takes;
                ++small;
            }
        }
        return ships.empty() ? Convoy{1, 0, 0, 0} : holds > kFewSoldiers ? Convoy{small, 0, 0, 0} : Convoy{};
    }
    std::vector<std::pair<std::uint32_t, std::uint32_t>> party = party_ashore(p, t.island);
    const std::size_t ashore = party.size();
    const auto near = muster(p, home);
    const std::size_t most = attack_most(p, t);
    const std::size_t go = std::min<std::size_t>(attack_goes(p, near.size(), ships), most - std::min(most, ashore));
    Convoy out;
    std::size_t boarded = 0;
    for (std::size_t k = 0; k < ships.size() && party.size() < most; ++k) {
        for (const CargoSlot& h : ships[k]->cargo) {
            if (is_soldier_ware(h.ware)) {
                party.insert(party.end(), units_in(h), {hold_unit(h), 0U});
            }
        }
        for (std::uint32_t holds = free_berths(*ships[k]); holds != 0 && boarded < go; --holds, ++boarded) {
            party.emplace_back(near[boarded]->figure, near[boarded]->health);
        }
        if (party.size() == ashore) {
            break;
        }
        // Half as many again as guards of the same strength: storm_needs counts their fire in full
        // until the last has fallen.
        out.needs = attack_needs(p, t, {}, party, from, &out.plain, shelled);
        out.has = party.size();
        if (out.needs <= out.has) {
            out.ships = k + 1;
            return out;
        }
    }
    out.ships = 0;
    return out;
}

void Engine::convoy_sails(AiPlayer& p, Ship& s, ShipNote& n, const City& t,
                          std::pair<std::int32_t, std::int32_t> beach) {
    // Open1602 (issue 1210): the ships of one attack sail together, as those that storm towers do
    // (shell_towers), so that their soldiers fight side by side.
    const std::uint32_t param = city_param(t);
    // docs/industrialist.md, landing: the Industrialist's ship joins those of its attack already
    // under way at once (mission_send gives them the owner as parameter).
    if (industrialist(p) && std::ranges::any_of(p.ships, [&](const ShipNote& o) {
            return o.id != s.id && o.mission == kMissionLanding && o.param == t.owner;
        })) {
        ship_send(p, s, water_near(t.island, beach.first, beach.second), kMissionLanding, t.owner);
        return;
    }
    std::vector<Ship*> convoy;
    bool boarding = false;
    for (const ShipNote& o : p.ships) {
        Ship* os = m_world.ship(o.id);  // ai-view: eigen: its own ships
        if (os == nullptr || o.param != param) {
            continue;
        }
        // Nor do the soldiers of its ship that cannot leave now count.
        if (industrialist(p) && os != &s && o.mission == 6 && (os->held || os->repairing)) {
            continue;
        }
        const bool still = os == &s || !ship_moving(*os);
        boarding = boarding || o.mission == 5 || (o.mission == 6 && !still);
        if (o.mission == 6 && still) {
            convoy.push_back(os);
        }
    }
    if (boarding && n.counter != 0) {
        --n.counter;
        return;
    }
    std::vector<std::pair<std::uint32_t, std::uint32_t>> party = party_ashore(p, t.island);
    for (const Ship* o : convoy) {
        for (const CargoSlot& h : o->cargo) {
            if (is_soldier_ware(h.ware)) {
                party.insert(party.end(), units_in(h), {hold_unit(h), 0U});
            }
        }
    }
    const WorldIsland& isl = island_of(t.island);
    const std::size_t needs = attack_needs(p, t, {}, party,
                                           {2 * (static_cast<std::int32_t>(isl.x) + beach.first) + 1,
                                            2 * (static_cast<std::int32_t>(isl.y) + beach.second) + 1});
    // To soldiers ashore the Industrialist brings what it has.
    const bool enough = needs <= party.size() || (industrialist(p) && soldiers_on_island(p.player, t.island) != 0);
    if (!enough || convoy.size() > 1) {
        log(p, "%zu ships of the attack on city %u/%u %s: %zu soldiers with those ashore, its guards take %zu",
            convoy.size(), t.island, t.index, enough ? "sail together" : "call it off", party.size(), needs);
    }
    for (Ship* o : convoy) {
        if (enough) {
            ship_send(p, *o, water_near(t.island, beach.first, beach.second), kMissionLanding, t.owner);
        } else {
            mission_end(p, *o, note(p, o->id));
        }
    }
}

std::vector<std::pair<std::int32_t, std::int32_t>> Engine::way_to(const City& c, std::int32_t cx,
                                                                  std::int32_t cy) const {
    // The cells on the straight line from cell (cx, cy) to the city's market, or its Kontor, which
    // a party walks or cuts its way along (way_in).
    std::vector<std::pair<std::int32_t, std::int32_t>> way;
    std::optional<std::pair<std::int32_t, std::int32_t>> goal;
    for (const Production& pr : productions_on(c.island)) {
        if (!goal) {
            const Tile tt = tile(c.island, pr.x, pr.y);
            // Open1602 (feedback 16, K1): an improved computer's way leads to a market still
            // standing, not to one its soldiers destroyed.
            if (tt.valid() && tt.city == c.index && tt.prod == prod::kMarket && !(rivals() && tt.type->destroyed)) {
                goal = std::pair{static_cast<std::int32_t>(pr.x), static_cast<std::int32_t>(pr.y)};
            }
        }
    }
    if (!goal && c.warehouse_x && c.warehouse_y) {
        goal = std::pair{static_cast<std::int32_t>(*c.warehouse_x), static_cast<std::int32_t>(*c.warehouse_y)};
    }
    if (goal) {
        const WorldIsland& isl = island_of(c.island);
        const std::int32_t gx = 2 * (static_cast<std::int32_t>(isl.x) + goal->first);
        const std::int32_t gy = 2 * (static_cast<std::int32_t>(isl.y) + goal->second);
        const std::int32_t n = std::max({std::abs(gx - cx), std::abs(gy - cy), 1});
        for (std::int32_t k = 0; k <= n; ++k) {
            way.emplace_back(cx + (gx - cx) * k / n, cy + (gy - cy) * k / n);
        }
    }
    return way;
}

bool Engine::fought_at(const AiPlayer& p, const City& c, PlayerId owner) const {
    // The city's own too while the peace with it still stands: a war is weighed before it is declared.
    return owner == c.owner ||
           m_world.diplomacy().hostile(p.player, owner);  // ai-view: Regel: treaties, shown to every player
}

std::vector<Engine::TowerCover> Engine::city_towers(const AiPlayer& p, const City& c) const {
    std::vector<TowerCover> out;
    for (const Tower& tw : m_world.towers()) {  // ai-view: gesehen: buildings on an island it knows
        const Tile b = tw.island == c.island ? tile(tw.island, tw.x, tw.y) : Tile{};
        if (!b.valid() || b.city != c.index || b.type->destroyed || !fought_at(p, c, tw.owner)) {
            continue;
        }
        const auto f = m_sim.combat().fighter(Target::building(tw.island, tw.x, tw.y));
        if (!f) {
            continue;
        }
        TowerCover t;
        t.x = tw.x;
        t.y = tw.y;
        const std::uint32_t damage = m_sim.military().building_damage(tw.island, tw.x, tw.y);
        t.health = b.type->max_health > damage ? b.type->max_health - damage : 1U;
        t.threat = f->threat;
        out.push_back(t);
    }
    return out;
}

std::vector<Engine::TowerCover> Engine::covering_towers(const AiPlayer& p, const City& c,
                                                        std::pair<std::int32_t, std::int32_t> beach) const {
    // The hostile towers of the island whose own reach (their fighter's cells within range8 / 4,
    // as they shoot and as the landing log counts them) covers the landing at `beach` or a cell of
    // the way from it to the city; the nearest to the landing first. The Industrialist's plan counts
    // those over every market and the Kontor too: ashore its party is sent at them, or away from them
    // when it is too weak (attack_orders). Planned without, 4 landed for one tower where 9 were needed
    // for three (docs/industrialist.md).
    const WorldIsland& isl = island_of(c.island);
    return towers_over_way(p, c, 2 * (static_cast<std::int32_t>(isl.x) + beach.first),
                           2 * (static_cast<std::int32_t>(isl.y) + beach.second), industrialist(p));
}

// Logged with the towers a decision weighs: how many of them count only as their city has no
// market or Kontor (F15), so that the gate can tell this lever from the others.
std::size_t Engine::by_city_rule(const std::vector<TowerCover>& towers) {
    return static_cast<std::size_t>(std::ranges::count_if(towers, &TowerCover::city_rule));
}

std::size_t Engine::towers_in_the_way(const AiPlayer& p, const City& c, std::int32_t cx, std::int32_t cy) const {
    return towers_over_way(p, c, cx, cy).size();
}

std::vector<Engine::TowerCover> Engine::towers_over_way(const AiPlayer& p, const City& c, std::int32_t cx,
                                                        std::int32_t cy, bool goals) const {
    // covering_towers from cell (cx, cy).
    const Combat& combat = m_sim.combat();
    std::vector<std::pair<std::int32_t, std::int32_t>> way = way_to(c, cx, cy);
    if (way.empty()) {
        way.emplace_back(cx, cy);
    }
    if (goals && rivals()) {
        // Open1602 (feedback 16, K1): the party attacks every standing market and the Kontor
        // (attack_orders), so a tower beside any of them shoots it too, not only one over the way
        // to the first market.
        const WorldIsland& isl = island_of(c.island);
        for (const Production& pr : productions_on(c.island)) {
            const Tile tt = tile(c.island, pr.x, pr.y);
            if (tt.valid() && tt.city == c.index && (tt.prod == prod::kMarket || tt.prod == prod::kKontor) &&
                !tt.type->destroyed) {
                way.emplace_back(2 * (static_cast<std::int32_t>(isl.x) + pr.x),
                                 2 * (static_cast<std::int32_t>(isl.y) + pr.y));
            }
        }
    }
    // Open1602 (F15): a city with no market and no Kontor standing is taken by its towers
    // (tower_goals), so every tower of it lies in the way.
    bool towers_only = false;
    if (rivals()) {
        bool standing = std::ranges::any_of(productions_on(c.island), [&](const Production& pr) {
            const Tile tt = tile(c.island, pr.x, pr.y);
            return tt.valid() && tt.city == c.index && tt.prod == prod::kMarket && !tt.type->destroyed;
        });
        if (!standing && c.warehouse_x && c.warehouse_y) {
            const Tile k = tile(c.island, *c.warehouse_x, *c.warehouse_y);
            standing = k.valid() && !k.type->destroyed && k.type->kind == kind::kHq;
        }
        towers_only = !standing;
    }
    std::vector<std::pair<std::int32_t, TowerCover>> found;  // distance, tower
    for (const Tower& tw : m_world.towers()) {
        if (tw.island != c.island || !fought_at(p, c, tw.owner)) {
            continue;
        }
        const auto f = combat.fighter(Target::building(tw.island, tw.x, tw.y));
        const Tile b = tile(tw.island, tw.x, tw.y);
        if (!f || !b.valid() || b.type->destroyed) {
            continue;
        }
        const bool on_way = std::ranges::any_of(
            way, [&](const auto& w) { return f->cells.distance(w.first, w.second) <= f->range8 / 4; });
        if (!on_way && !(towers_only && b.city == c.index)) {
            continue;
        }
        TowerCover t;
        t.city_rule = !on_way;
        t.x = tw.x;
        t.y = tw.y;
        const std::uint32_t damage = m_sim.military().building_damage(tw.island, tw.x, tw.y);
        t.health = b.type->max_health > damage ? b.type->max_health - damage : 1U;
        t.threat = f->threat;
        t.value = build_value(b.type->build_cost);
        found.emplace_back(f->cells.distance(cx, cy), t);
    }
    std::ranges::stable_sort(found, {}, &std::pair<std::int32_t, TowerCover>::first);
    std::vector<TowerCover> out;
    for (const auto& [d, t] : found) {
        out.push_back(t);
    }
    return out;
}

Engine::Shelling Engine::plan_shelling(const AiPlayer& p, const City& t, const std::vector<TowerCover>& towers,
                                       const std::vector<Ship*>& fleet, const Ship* troops) const {
    // Merlin's rule (plan "Landungstruppen und Türme", 2026-11-19): a fleet big enough to wreck
    // the towers, so that the landing loses no soldiers; ships may be lost while the damage is
    // worth more than the own losses. In gold from the game's data: the towers' build value and the
    // soldiers aboard `troops`, whom the towers would shoot (their cost by the Soldat: line),
    // against the price of the ships the towers sink while they are shelled. `fleet` the strongest
    // first.
    Shelling out;
    if (fleet.empty()) {
        out.refusal = "no warship free";
        return out;
    }
    // The towers the strongest ship can shell from the water; a tower inland, out of the ships'
    // range, no ship wrecks. The ships shoot from the water nearest to each (water_near), where
    // every hostile tower that reaches that water fires on them, the coast's too.
    std::vector<TowerCover>& targets = out.targets;
    for (const TowerCover& c : towers) {
        if (shells_from_water(*fleet.front(), t.island, c.x, c.y)) {
            targets.push_back(c);
        }
    }
    if (targets.empty()) {
        out.refusal = "none within the ships' reach from the water";
        return out;
    }
    std::vector<std::pair<std::int32_t, std::int32_t>> spots;  // half tiles
    for (const TowerCover& c : targets) {
        const Target w = *shelling_water(*fleet.front(), t.island, c.x, c.y);
        spots.emplace_back(2 * static_cast<std::int32_t>(w.x) + 1, 2 * static_cast<std::int32_t>(w.y) + 1);
    }
    const Combat& combat = m_sim.combat();
    const assets::FigureTable* figures = m_sim.figures();
    // The targets fall one after the other (shell_towers): while one is shelled only those still
    // standing that reach the ships off it fire. Counted as if all fired until the last had fallen,
    // the fleets refused most of the cities with many towers.
    std::uint64_t fire_on_work = 0;  // the fire on the ships times the health it takes to end it
    std::uint64_t gain = 0;          // gold
    for (std::size_t j = 0; j < targets.size(); ++j) {
        const auto& [sx, sy] = spots[j];
        std::uint64_t threat = 0;  // 1/32 per second
        for (const Tower& tw : m_world.towers()) {
            if (tw.island != t.island || !fought_at(p, t, tw.owner) ||
                std::any_of(targets.begin(), targets.begin() + static_cast<std::ptrdiff_t>(j),
                            [&](const TowerCover& c) { return c.x == tw.x && c.y == tw.y; })) {
                continue;
            }
            const auto f = combat.fighter(Target::building(tw.island, tw.x, tw.y));
            const Tile b = tile(tw.island, tw.x, tw.y);
            if (f && b.valid() && !b.type->destroyed && f->cells.distance(sx, sy) <= f->range8 / 4) {
                threat += f->threat;
            }
        }
        fire_on_work += threat * targets[j].health;
        gain += targets[j].value;
    }
    // The soldiers aboard count only when no covering tower is left for them to land under.
    if (troops != nullptr && targets.size() == towers.size()) {
        for (const CargoSlot& c : troops->cargo) {
            if (is_soldier_ware(c.ware) && figures != nullptr) {
                gain += units_in(c) * figures->disband_cost(hold_unit(c));
            }
        }
    }
    // Ships one by one, the strongest first: each adds its fire (Hitpoint * cannons per Worktime,
    // the naval reload), shortens the shelling and so the towers' fire on the fleet. Each ship
    // turns for the yard once it is no longer healthy (hull_to_spare), so the fleet finishes only
    // when what it can spare covers that fire; what it takes sinks the weakest hulls first. Of the
    // fleets that finish, the fewest ships that lose none; else the cheapest loss.
    std::uint64_t fire = 0;  // 1/32 per second
    std::size_t best = 0;
    std::uint64_t best_loss = 0;
    for (std::size_t k = 0; k < fleet.size(); ++k) {
        const assets::FigureType* ft = ship_type(*fleet[k]);
        if (ft == nullptr || ft->work_time_ms == 0) {
            continue;
        }
        fire += std::uint64_t{ft->combat.hit} * fleet[k]->cannons * 1000U / ft->work_time_ms;
        if (fire == 0) {
            continue;
        }
        const std::uint64_t taken = fire_on_work / fire;  // 1/32 HP the fleet takes
        std::uint64_t spare = 0;
        for (std::size_t i = 0; i <= k; ++i) {
            spare += hull_to_spare(p, *fleet[i]);
        }
        if (spare < taken) {
            continue;
        }
        std::vector<std::pair<std::uint64_t, std::uint64_t>> hulls;  // health, price
        for (std::size_t i = 0; i <= k; ++i) {
            const assets::FigureType* it = ship_type(*fleet[i]);
            const std::uint64_t max = it != nullptr && it->ship.max_health != 0 ? it->ship.max_health : 1U;
            const std::uint64_t h = fleet[i]->health != 0 ? std::min<std::uint64_t>(fleet[i]->health, max) : max;
            std::uint64_t price = it != nullptr ? it->ship.price : 0U;
            if (fleet[i] == troops && figures != nullptr) {
                for (const CargoSlot& c : troops->cargo) {
                    if (is_soldier_ware(c.ware)) {
                        price += units_in(c) * figures->disband_cost(hold_unit(c));
                    }
                }
            }
            hulls.emplace_back(h, price);
        }
        std::ranges::sort(hulls);
        std::uint64_t left = taken;
        std::uint64_t loss = 0;
        for (const auto& [h, price] : hulls) {
            if (left < h) {
                break;
            }
            left -= h;
            loss += price;
        }
        if (best == 0 || loss < best_loss) {
            best = k + 1;
            best_loss = loss;
        }
        if (loss == 0) {
            break;
        }
    }
    out.ships = best;
    out.loss = best_loss;
    out.gain = gain;
    if (best == 0) {
        out.refusal = "the warships would turn away first";
    } else if (best_loss >= gain) {
        out.refusal = "shelling does not pay";
    }
    return out;
}

std::vector<Engine::TowerCover> Engine::unshelled(const std::vector<TowerCover>& towers, const Shelling& plan) {
    // The towers of `towers` that `plan` does not shell: those the ships cannot reach from the water.
    std::vector<TowerCover> rest;
    for (const TowerCover& c : towers) {
        if (std::ranges::none_of(plan.targets, [&](const TowerCover& o) { return o.x == c.x && o.y == c.y; })) {
            rest.push_back(c);
        }
    }
    return rest;
}

void Engine::shell_towers(AiPlayer& p, Ship& s, ShipNote& n, const City& t, const std::vector<TowerCover>& towers,
                          std::pair<std::int32_t, std::int32_t> beach) {
    // The towers over the landing are shelled first (plan_shelling), while the troop ship waits at
    // home, out of their reach, or by the troop ship itself. Open1602:
    // where no fleet can wreck them the soldiers aboard storm them on land when they are enough for
    // it (storm_needs); else it calls the landing off rather than land under them, where every
    // party too small for them died without taking a city (gate f17: 27 of 27).
    const std::uint32_t param = city_param(t);
    const auto call_off = [&](const char* why, std::uint64_t loss, std::uint64_t gain) {
        // Open1602: soldiers of the computer's already ashore there, the party of this attack that
        // landed before, get the ship's as reinforcements, as a player lands them; a ship of a
        // convoy that came late turned home with them (gate f24: 4 soldiers, 400 s after the
        // others had stormed).
        if (const std::uint32_t ashore = soldiers_on_island(p.player, t.island);
            ashore != 0 && soldiers_aboard(s) != 0) {
            log(p, "ship %u lands its %u soldiers to join the %u ashore on island %u (instead of: %s)", s.id,
                soldiers_aboard(s), ashore, t.island, why);
            ship_send(p, s, water_near(t.island, beach.first, beach.second), kMissionLanding, t.owner);
            return;
        }
        log(p,
            "ship %u calls the landing under %zu towers (%zu by no market or Kontor) of city %u/%u off: %s (loss "
            "%llu, gain %llu)",
            s.id, towers.size(), by_city_rule(towers), t.island, t.index, why, static_cast<unsigned long long>(loss),
            static_cast<unsigned long long>(gain));
        mission_end(p, s, n);
    };
    if (n.counter == 0) {
        call_off("no tries left", 0, 0);
        return;
    }
    --n.counter;
    if (std::ranges::any_of(p.ships,
                            [&](const ShipNote& o) { return o.mission == kMissionBreach && o.param == param; })) {
        return;
    }
    // With no warship free the troop ship shells them itself, as a breach does, its soldiers aboard
    // counted with its price.
    std::vector<Ship*> fleet = free_warships(p);
    if (fleet.empty() && defends_home(p)) {
        return;  // its warships are at an own island in danger: the troops wait for them
    }
    if (fleet.empty() && s.cannons != 0 && healthy(s)) {
        fleet.push_back(&s);
    }
    const Shelling plan = plan_shelling(p, t, towers, fleet, &s);
    // The soldiers aboard the convoy, the ships of this attack (start_attack) waiting at home;
    // while one of them still boards, the others wait for it.
    std::vector<Ship*> convoy;
    bool boarding = false;
    for (const ShipNote& o : p.ships) {
        Ship* os = m_world.ship(o.id);
        if (os == nullptr || o.param != param || (o.mission != 5 && o.mission != 6)) {
            continue;
        }
        if (o.mission == 5 || (os != &s && ship_moving(*os))) {
            boarding = true;  // or on its way to its place at home: the party is not whole yet
        } else {
            convoy.push_back(os);
        }
    }
    std::vector<std::pair<std::uint32_t, std::uint32_t>> party;
    for (const Ship* o : convoy) {
        for (const CargoSlot& c : o->cargo) {
            if (is_soldier_ware(c.ware)) {
                party.insert(party.end(), units_in(c), {hold_unit(c), 0U});
            }
        }
    }
    const WorldIsland& bi = island_of(t.island);
    const std::pair<std::int32_t, std::int32_t> from{2 * (static_cast<std::int32_t>(bi.x) + beach.first) + 1,
                                                     2 * (static_cast<std::int32_t>(bi.y) + beach.second) + 1};
    // The towers the ships cannot shell from the water the party storms once the others fall; a
    // shelling that leaves more than it can storm ends in a call-off under them, and the attack
    // started again on the next scan (probe p8: 4 starts, no landing).
    if (plan.refusal == nullptr) {
        const std::vector<TowerCover> rest = unshelled(towers, plan);
        if (!rest.empty() && attack_needs(p, t, rest, party, from, nullptr, plan.targets) > party.size()) {
            if (boarding && n.counter != 0) {
                return;
            }
            call_off("the towers out of the ships' reach outlast the party", plan.loss, plan.gain);
            return;
        }
    }
    if (plan.refusal != nullptr) {
        std::size_t plain = 0;  // logged: what it needs without the walk
        const std::size_t needs = attack_needs(p, t, towers, party, from, &plain);
        if (needs <= party.size()) {
            for (Ship* o : convoy) {
                log(p,
                    "ship %u storms the %zu towers (%zu by no market or Kontor) of city %u/%u with %zu soldiers in "
                    "%zu ships (needs %zu, %zu without the walk): %s",
                    o->id, towers.size(), by_city_rule(towers), t.island, t.index, party.size(), convoy.size(), needs,
                    plain, plan.refusal);
                ship_send(p, *o, water_near(t.island, beach.first, beach.second), kMissionLanding, t.owner);
            }
            return;
        }
        if (boarding && n.counter != 0) {
            return;
        }
        if (plain <= party.size()) {
            log(p,
                "ship %u: the walk under the towers' fire keeps %zu soldiers from storming (needs %zu, %zu without it)",
                s.id, party.size(), needs, plain);
        }
        call_off(plan.refusal, plan.loss, plan.gain);
        return;
    }
    const Target at = Target::building(t.island, plan.targets.front().x, plan.targets.front().y);
    for (std::size_t k = 0; k < plan.ships; ++k) {
        log(p, "ship %u shells %zu of %zu towers of city %u/%u for ship %u (%zu ships, loss %llu, gain %llu)",
            fleet[k]->id, plan.targets.size(), towers.size(), t.island, t.index, s.id, plan.ships,
            static_cast<unsigned long long>(plan.loss), static_cast<unsigned long long>(plan.gain));
        shell(p, *fleet[k], at, param);
    }
}

std::size_t Engine::attack_needs(const AiPlayer& p, const City& c, const std::vector<TowerCover>& towers,
                                 const std::vector<std::pair<std::uint32_t, std::uint32_t>>& units,
                                 std::pair<std::int32_t, std::int32_t> from, std::size_t* plain,
                                 const std::vector<TowerCover>& shelled) const {
    // Open1602 (issue 1210): a party counted against the towers over its way alone won there and died
    // under the next: 42 storms in ten games took no city. A city holds as long as a tower of it stands.
    std::vector<TowerCover> later;
    const auto listed = [](const std::vector<TowerCover>& list, const TowerCover& t) {
        return std::ranges::any_of(list, [&](const TowerCover& o) { return o.x == t.x && o.y == t.y; });
    };
    for (const TowerCover& t : city_towers(p, c)) {
        if (!listed(towers, t) && !listed(shelled, t)) {
            later.push_back(t);
        }
    }
    const std::size_t needs = storm_needs(p, c, towers, units, from, plain, later);
    // A handful goes twice as strong: of 21 measured storms parties of three to six lost though they
    // had the number, those of eight and more took the city.
    return towers.empty() && later.empty() ? needs : std::max(needs, std::min(kStormParty, needs + needs));
}

std::size_t Engine::storm_needs(const AiPlayer& p, const City& c, const std::vector<TowerCover>& towers,
                                const std::vector<std::pair<std::uint32_t, std::uint32_t>>& units,
                                std::pair<std::int32_t, std::int32_t> from, std::size_t* plain,
                                const std::vector<TowerCover>& later) const {
    // In unit-seconds (ms): the work of wrecking the towers (their health by the party's mean fire
    // on them, Military::building_hit) and of beating the island's hostile soldiers, against what
    // k units give under the towers' and soldiers' fire E, which kills one of mean health h every
    // D = h / E. The party first walks the towers' reach down to its own under that fire
    // on the straight line from `from` (Military::cell_us by the land's Wegspeed, the walk T):
    // unit i fires from T on until it falls at i D, so k give the sum of i D - T over the i whose
    // i D is past T. The towers of `later` it goes for one after the other once those have fallen:
    // each adds its work, its walk and its fire (towers of a city cover each other).
    if (plain != nullptr) {
        *plain = SIZE_MAX;
    }
    const assets::FigureTable* figures = m_sim.figures();
    if (figures == nullptr) {
        return SIZE_MAX;
    }
    struct Unit {
        std::uint32_t damage = 0;  // 1/32 HP per shot
        std::uint32_t work_time_ms = 1;
        bool cannon = false;
        std::int32_t range8 = 0;  // Shotradius, 1/8 tile
        std::uint32_t speed = 0;
        std::uint8_t speed_type = 0;
    };
    std::vector<Unit> party;
    std::int32_t reach8 = std::numeric_limits<std::int32_t>::max();  // the shortest Shotradius
    std::uint64_t health = 0;                                        // 1/32 HP
    std::uint64_t fire = 0;                                          // on soldiers, 1/32 HP per second
    for (const auto& [figure, h] : units) {
        const assets::FigureType* ft = figures->get(figure);
        if (ft == nullptr || ft->work_time_ms == 0) {
            continue;
        }
        const std::uint32_t max = std::max<std::uint32_t>(1, ft->combat.max_health);
        const std::uint32_t now = h != 0 ? std::min(h, max) : max;
        Unit u;
        u.range8 = static_cast<std::int32_t>(ft->combat.range8);
        reach8 = std::min(reach8, u.range8);
        u.speed = ft->speed;
        u.speed_type = ft->speed_type;
        u.damage = Combat::scaled_damage(ft->combat.hit, now, max);
        u.work_time_ms = ft->work_time_ms;
        u.cannon = ft->kind == figtype::kGunner;
        party.push_back(u);
        health += now;
        fire += std::uint64_t{u.damage} * 1000U / u.work_time_ms;
    }
    if (party.empty() || fire == 0) {
        return SIZE_MAX;
    }
    const std::uint64_t n = party.size();
    std::uint64_t work = 0;    // unit-ms
    std::uint64_t threat = 0;  // 1/32 HP per second
    std::uint64_t walk = 0;    // T, ms: the longest walk through a tower's reach, and those to the later ones
    for (std::size_t j = 0; j < towers.size() + later.size(); ++j) {
        const bool first = j < towers.size();
        const TowerCover& tc = first ? towers[j] : later[j - towers.size()];
        const Tile b = tile(c.island, tc.x, tc.y);
        if (!b.valid()) {
            continue;
        }
        if (const auto f = m_sim.combat().fighter(Target::building(c.island, tc.x, tc.y))) {
            // The way from `from` up to the tower (walk_path: the walk around what stands in the
            // way; the straight line where none leads there), its cells within the tower's reach and
            // not yet within the unit's own.
            std::vector<std::pair<std::int32_t, std::int32_t>> way;
            if (first) {
                way = walk_path(p, c.island, from, *f, reach8);
            }
            const bool tiles = !way.empty();
            if (!tiles) {
                const std::int32_t tx = f->x8 / 4;
                const std::int32_t ty = f->y8 / 4;
                const std::int32_t steps = std::max(std::abs(tx - from.first), std::abs(ty - from.second));
                for (std::int32_t k = 1; k <= steps; ++k) {
                    way.emplace_back(from.first + (tx - from.first) * k / steps,
                                     from.second + (ty - from.second) * k / steps);
                }
            }
            std::uint64_t us = 0;  // the party's walks through its reach, summed
            std::int32_t px = from.first;
            std::int32_t py = from.second;
            for (const auto& [x, y] : way) {
                const bool diagonal = x != px && y != py;
                px = x;
                py = y;
                const std::int32_t d = f->cells.distance(x, y);
                if (d > f->range8 / 4) {
                    continue;
                }
                for (std::size_t i = 0; i < party.size(); ++i) {
                    const Unit& u = party[i];
                    if (d > u.range8 / 4) {
                        std::uint8_t ways = 0;
                        (void)m_sim.combat().land().cell(x, y, u.speed_type, &ways);
                        // A party walks together: each but the first beside another (run_us).
                        const std::uint32_t w = i == 0 ? ways : Military::crowded_ways(ways);
                        // a step of the tile way is two half tiles
                        us += Military::cell_us(u.speed, w, diagonal) * (tiles ? 2U : 1U);
                    }
                }
            }
            const std::uint64_t ms = us / party.size() / 1000U;
            walk = first ? std::max(walk, ms) : walk + ms;
        }
        std::uint64_t on = 0;
        for (const Unit& u : party) {
            on += std::uint64_t{Military::building_hit(u.damage, u.cannon, b.type->kind)} * 1000U / u.work_time_ms;
        }
        if (on == 0) {
            return SIZE_MAX;
        }
        work += std::uint64_t{tc.health} * n * 1000U / on;
        threat += tc.threat;
    }
    for (const Soldier& o : m_world.soldiers()) {
        if (o.island != c.island || o.away() || !fought_at(p, c, o.owner)) {
            continue;
        }
        const assets::FigureType* ft = figures->get(o.figure);
        if (ft == nullptr || ft->work_time_ms == 0) {
            continue;
        }
        const std::uint32_t max = std::max<std::uint32_t>(1, ft->combat.max_health);
        const std::uint32_t now = o.health != 0 ? std::min(o.health, max) : max;
        work += std::uint64_t{now} * n * 1000U / fire;
        threat += std::uint64_t{Combat::scaled_damage(ft->combat.hit, now, max)} * 1000U / ft->work_time_ms;
    }
    if (threat == 0) {
        if (plain != nullptr) {
            *plain = 1;
        }
        return 1;
    }
    if (plain != nullptr) {
        *plain = storm_party(health, n, work, threat, 0);
    }
    return storm_party(health, n, work, threat, walk);
}

std::size_t Engine::storm_party(std::uint64_t health, std::uint64_t n, std::uint64_t work, std::uint64_t threat,
                                std::uint64_t walk) noexcept {
    // Times n E: f(k) = A (k (k + 1) / 2 - m (m + 1) / 2) - B (k - m) >= C, with A = health 1000
    // (n h 1000), B = n T E, C = n work E, and m = B / A the units that fall on the walk. With
    // k = m + j that is A j (j + 1) / 2 - (B mod A) j, which grows with j: the least j by halving.
    constexpr std::uint64_t kMost = std::uint64_t{1} << 58U;  // f(j) stays below 32 times it
    const std::uint64_t per = std::max<std::uint64_t>({work, walk, 1});
    if (health == 0 || n == 0 || health > kMost / 1000U || per > kMost / n || threat > kMost / (per * n)) {
        return SIZE_MAX;  // no party is large enough
    }
    const std::uint64_t a = health * 1000U;
    const std::uint64_t b = n * walk * threat;
    const std::uint64_t c = n * work * threat;
    const std::uint64_t rest = b % a;
    const auto enough = [&](std::uint64_t j) { return a * (j * (j + 1) / 2) - rest * j >= c; };
    std::uint64_t high = 1;
    while (!enough(high)) {
        high *= 2;
    }
    std::uint64_t low = high / 2;  // not enough, or 0
    while (high - low > 1) {
        const std::uint64_t mid = low + (high - low) / 2;
        (enough(mid) ? high : low) = mid;
    }
    return static_cast<std::size_t>(b / a + high);
}

std::vector<std::pair<std::int32_t, std::int32_t>> Engine::walk_path(const AiPlayer& p, std::uint16_t island,
                                                                     std::pair<std::int32_t, std::int32_t> from,
                                                                     const Fighter& f, std::int32_t reach8) const {
    // Breadth first over the tiles the soldiers walk on (walk_flood's), from the tile of `from` to
    // the nearest within `reach8` of the fighter's cells.
    const WorldIsland& isl = island_of(island);
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    const auto ox = static_cast<std::int32_t>(isl.x);
    const auto oy = static_cast<std::int32_t>(isl.y);
    const std::int32_t sx = from.first / 2 - ox;
    const std::int32_t sy = from.second / 2 - oy;
    std::vector<std::pair<std::int32_t, std::int32_t>> out;
    if (sx < 0 || sy < 0 || sx >= w || sy >= h) {
        return out;
    }
    const LandMap& land = m_sim.m_combat.land();
    const auto at = [w](std::int32_t x, std::int32_t y) { return static_cast<std::size_t>(y * w + x); };
    const auto goal = [&](std::int32_t x, std::int32_t y) {
        return f.cells.distance(2 * (ox + x) + 1, 2 * (oy + y) + 1) <= reach8 / 4;
    };
    std::vector<std::int32_t> parent(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), -1);
    std::vector<std::pair<std::int32_t, std::int32_t>> queue{{sx, sy}};
    parent[at(sx, sy)] = static_cast<std::int32_t>(at(sx, sy));
    constexpr std::array<std::pair<std::int32_t, std::int32_t>, 4> kSteps = {{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const auto [x, y] = queue[head];
        if (goal(x, y)) {
            for (std::size_t i = at(x, y); static_cast<std::int32_t>(i) != parent[i];
                 i = static_cast<std::size_t>(parent[i])) {
                const auto ix = static_cast<std::int32_t>(i) % w;
                const auto iy = static_cast<std::int32_t>(i) / w;
                out.emplace_back(2 * (ox + ix) + 1, 2 * (oy + iy) + 1);
            }
            std::ranges::reverse(out);
            return out;
        }
        for (const auto& [dx, dy] : kSteps) {
            const std::int32_t nx = x + dx;
            const std::int32_t ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= w || ny >= h || parent[at(nx, ny)] != -1 ||
                land.tile(ox + nx, oy + ny, 0, nullptr, p.player) != LandMap::Cell::Walk) {
                continue;
            }
            parent[at(nx, ny)] = static_cast<std::int32_t>(at(x, y));
            queue.emplace_back(nx, ny);
        }
    }
    return out;
}

/// Whether cannons that reach `range` half tiles shoot `f` from tile (x, y), as Fleet::bearing_to.
static bool clear_shot(const LandMap& land, const Fighter& f, std::int32_t range, std::int32_t x, std::int32_t y) {
    const std::int32_t cx = 2 * x + 1;
    const std::int32_t cy = 2 * y + 1;
    const auto [nx, ny] = f.cells.nearest(cx, cy);
    return f.cells.distance(cx, cy) <= range && line_of_sight(land, cx, cy, nx, ny, f.cells);
}

std::optional<Target> Engine::shelling_water(const Ship& s, std::uint16_t island, std::uint32_t x,
                                             std::uint32_t y) const {
    // As the ship's cannons reach (Fleet::bearing_to): of the water it can sail to within its
    // Shotradius of the building, with nothing in between that stops a shot, the nearest to it. The
    // open water nearest to a tower alone lay behind a wall, or where no ship gets: most fleets
    // fired no shot there.
    const Combat& combat = m_sim.combat();
    const auto f = combat.fighter(Target::building(island, x, y));
    const assets::FigureType* ft = ship_type(s);
    if (!f || ft == nullptr) {
        return std::nullopt;
    }
    const SeaMap& sea = m_sim.fleet().sea();
    const std::uint32_t water = sea.water_of_ship(s.x, s.y);
    const auto range = static_cast<std::int32_t>(ft->combat.range8 / 4);  // half tiles
    std::int32_t best = range + 1;
    std::optional<Target> out;
    for (std::int32_t wy = (f->cells.y0 - range) / 2; wy <= (f->cells.y1 + range) / 2; ++wy) {
        for (std::int32_t wx = (f->cells.x0 - range) / 2; wx <= (f->cells.x1 + range) / 2; ++wx) {
            const std::int32_t d = f->cells.distance(2 * wx + 1, 2 * wy + 1);
            if (d < best && sea.sailable(wx, wy) && sea.water_at(wx, wy) == water &&
                clear_shot(combat.land(), *f, range, wx, wy)) {
                best = d;
                out = Target::position(static_cast<std::uint32_t>(wx), static_cast<std::uint32_t>(wy));
            }
        }
    }
    return out;
}

bool Engine::shells_from_water(const Ship& s, std::uint16_t island, std::uint32_t x, std::uint32_t y) const {
    return shelling_water(s, island, x, y).has_value();
}

void Engine::shell(AiPlayer& p, Ship& s, const Target& at, std::uint32_t param) {
    // Straight at the building where it can shoot it, else first to the water it can from.
    const auto f = m_sim.combat().fighter(at);
    const assets::FigureType* ft = ship_type(s);
    const auto water = shelling_water(s, at.island, at.x, at.y);
    if (f && ft != nullptr && water &&
        !clear_shot(m_sim.combat().land(), *f, static_cast<std::int32_t>(ft->combat.range8 / 4), s.x, s.y)) {
        ship_send(p, s, *water, kMissionBreach, param);
        // It fires as soon as it lies there: until the missions' next look it only took fire.
        ShipOrder fire;
        fire.player = p.player;
        fire.ship = s.id;
        fire.target = at;
        fire.queue = true;
        execute(fire);
        return;
    }
    ship_send(p, s, at, kMissionBreach, param);
}

bool Engine::beach_wall(std::uint16_t island, std::uint32_t x, std::uint32_t y) const {
    // A wall standing on the beach: the beach wall, or a wall whose ground is beach.
    const Tile b = tile(island, static_cast<std::int32_t>(x), static_cast<std::int32_t>(y));
    if (!b.valid() || !(b.kind == kind::kWall || b.kind == kind::kWallBeach)) {
        return false;
    }
    const MapCell& g = island_of(island).map.ground(x, y);
    const assets::BuildingType* gt = g.empty() ? nullptr : m_buildings.by_sprite(g.sprite);
    return b.kind == kind::kWallBeach ||
           (gt != nullptr && (gt->kind == kind::kBeach || gt->kind == kind::kBeachVariant));
}

bool Engine::beach_gap(std::uint16_t island, std::uint32_t x, std::uint32_t y) const {
    // The ruin a wall on the beach leaves when it is shot down: a gap to land through.
    const Tile b = tile(island, static_cast<std::int32_t>(x), static_cast<std::int32_t>(y));
    if (!b.valid() || !(b.kind == kind::kBeachRuin || b.kind == kind::kRuin)) {
        return false;
    }
    const MapCell& g = island_of(island).map.ground(x, y);
    const assets::BuildingType* gt = g.empty() ? nullptr : m_buildings.by_sprite(g.sprite);
    return b.kind == kind::kBeachRuin ||
           (gt != nullptr && (gt->kind == kind::kBeach || gt->kind == kind::kBeachVariant));
}

void Engine::breach(AiPlayer& p, Ship& s, ShipNote& n, const City& t) {
    // Open1602: the target's coast is walled all along, so no beach is free to land on. As a
    // player would, a warship shoots a gap into the wall on the beach the landing would take, and
    // the troops wait aboard until it is open. With no warship free the troop ship shoots it itself.
    const auto wall = breach_target(p, t);
    if (!wall) {
        // Open1602: a free beach whose landing cell nothing in reach opens: the landing as before.
        if (const auto beach = landing_beach(p, t, false, true)) {
            log(p, "ship %u lands at beach %d,%d of city %u/%u: nothing to shoot clears a landing cell", s.id,
                beach->first, beach->second, t.island, t.index);
            ship_send(p, s, water_near(t.island, beach->first, beach->second), kMissionLanding, t.owner);
            return;
        }
        log(p, "ship %u finds no beach and no wall on the beach of city %u/%u", s.id, t.island, t.index);
        mission_end(p, s, n);
        return;
    }
    const std::uint32_t param = city_param(t);
    if (std::ranges::any_of(p.ships,
                            [&](const ShipNote& o) { return o.mission == kMissionBreach && o.param == param; })) {
        if (n.counter == 0) {
            mission_end(p, s, n);
        } else {
            --n.counter;  // the troops wait for the gap
        }
        return;
    }
    Ship* best = free_warship(p);
    const Target at =
        Target::building(t.island, static_cast<std::uint32_t>(wall->first), static_cast<std::uint32_t>(wall->second));
    const char* what = tile(t.island, wall->first, wall->second).kind == kind::kForest ? "trees" : "wall";
    if (best != nullptr) {
        log(p, "ship %u breaches the %s at %d,%d of city %u/%u for ship %u", best->id, what, wall->first, wall->second,
            t.island, t.index, s.id);
        shell(p, *best, at, param);
        return;
    }
    if (n.counter != 0 && defends_home(p)) {
        --n.counter;  // its warships are at an own island in danger: the troops wait for them
        return;
    }
    if (s.cannons == 0) {
        log(p, "ship %u finds the coast of city %u/%u walled and no ship with cannons to breach it", s.id, t.island,
            t.index);
        mission_end(p, s, n);
        return;
    }
    log(p, "ship %u breaches the %s at %d,%d of city %u/%u itself, %u soldiers aboard (no warship free)", s.id, what,
        wall->first, wall->second, t.island, t.index, soldiers_aboard(s));
    shell(p, s, at, param);
}

std::optional<std::pair<std::int32_t, std::int32_t>> Engine::breach_target(const AiPlayer& p, const City& c,
                                                                           const Ship* s) const {
    // What a breach shoots at: a wall on the beach, else what seals the landing cells of the beach.
    // Open1602 (3b): with a beach free, the covering tower nearest to it (covering_towers) that the
    // ship can shell from the water.
    if (rivals()) {
        if (const auto beach = landing_beach(p, c)) {
            for (const TowerCover& tc : covering_towers(p, c, *beach)) {
                if (s == nullptr || shells_from_water(*s, c.island, tc.x, tc.y)) {
                    return std::pair{static_cast<std::int32_t>(tc.x), static_cast<std::int32_t>(tc.y)};
                }
            }
            return std::nullopt;
        }
    }
    if (const auto wall = landing_beach(p, c, true)) {
        return wall;
    }
    return landing_blocker(p, c);
}

std::optional<std::pair<std::int32_t, std::int32_t>> Engine::landing_blocker(const AiPlayer& p, const City& c) const {
    // Open1602: the beach a landing would take is free, but nothing within the unload range of it
    // is a cell the soldiers can stand on: trees or a hostile wall behind the sand. The one of those
    // nearest to the beach, as a player shoots a forest ring open (a tree not its own, which a ship
    // fells as Combat::fellable allows, or a wall or gate of the enemy). The soldiers ashore cut
    // their own way on (way_in).
    const auto beach = landing_beach(p, c, false, true);
    if (!beach) {
        return std::nullopt;
    }
    const auto range = static_cast<std::int32_t>(m_world.balance().castle_unload_range);
    const IslandMap& map = island_of(c.island).map;
    const auto w = static_cast<std::int32_t>(map.width());
    const auto h = static_cast<std::int32_t>(map.height());
    std::optional<std::pair<std::int32_t, std::int32_t>> best;
    std::int32_t best_d = 0;
    for (std::int32_t y = std::max(0, beach->second - range); y <= std::min(h - 1, beach->second + range); ++y) {
        for (std::int32_t x = std::max(0, beach->first - range); x <= std::min(w - 1, beach->first + range); ++x) {
            const Tile t = tile(c.island, x, y);
            if (!t.valid() || t.type->destroyed) {
                continue;
            }
            const bool tree = t.kind == kind::kForest && t.owner != p.player;
            const bool wall = (t.kind == kind::kWall || t.kind == kind::kWallBeach || t.kind == kind::kGate) &&
                              t.owner != kNoPlayer && m_world.diplomacy().hostile(p.player, t.owner);
            if (!tree && !wall) {
                continue;
            }
            const std::int32_t d = sea_distance(x - beach->first, y - beach->second);
            if (d <= range && (!best || d < best_d)) {
                best = std::pair{x, y};
                best_d = d;
            }
        }
    }
    return best;
}

std::optional<std::pair<std::int32_t, std::int32_t>> Engine::landing_beach(const AiPlayer& p, const City& c, bool wall,
                                                                           bool any) const {
    const City* t = &c;
    const std::uint16_t island = t->island;
    const WorldIsland& isl = island_of(island);
    const IslandMap& map = isl.map;
    const std::vector<std::pair<std::int32_t, std::int32_t>> targets = attack_targets(*t);
    if (targets.empty()) {
        return std::nullopt;
    }
    // Open1602 (feedback 18, K8; feedback 22): only a beach from which the soldiers get to a target
    // as they go ashore (attack_reach); across a river with no bridge they stood on the far bank for
    // good, behind another's wall on an islet in front of the coast likewise.
    const std::vector<AttackReach> afoot =
        rivals() ? std::vector<AttackReach>{{island, attack_reach(p, island, t->owner, targets)}}
                 : std::vector<AttackReach>{};
    // The danger, gathered once (TB-10): hostile soldiers on the island and hostile towers on it
    // (tile positions), hostile ships near it (world positions); a ship farther than 16 tiles
    // from the island's rectangle reaches no beach tile.
    std::vector<std::pair<std::int32_t, std::int32_t>> soldiers;
    for (const Soldier& o : m_world.soldiers()) {
        if (o.island == island && m_world.diplomacy().hostile(p.player, o.owner)) {
            soldiers.emplace_back(o.pos_x / kPosUnit, o.pos_y / kPosUnit);
        }
    }
    std::vector<std::pair<std::int32_t, std::int32_t>> towers;
    for (const Tower& tw : m_world.towers()) {
        if (tw.island == island && m_world.diplomacy().hostile(p.player, tw.owner)) {
            towers.emplace_back(tw.x, tw.y);
        }
    }
    std::vector<std::pair<std::int32_t, std::int32_t>> ships;
    for (const Ship& o : m_world.ships()) {
        if (!o.cart() && near_island(isl, o) && m_world.diplomacy().hostile(p.player, o.owner)) {
            ships.emplace_back(o.x, o.y);
        }
    }
    // Beach tiles within 24 tiles of a target, scored by the danger around them.
    std::uint32_t sealed = 0;
    std::int32_t best = 10000;
    std::int32_t bx = 0;
    std::int32_t by = 0;
    // Open1602 (feedback 16, K4): with no such beach (or no wall on one), a beach farther away (the
    // soldiers walk), a hostile wall or gate on any other coast, as a player shoots one, and a gap in
    // such a wall (Military::landing_cell_at takes any cell to stand on), landed at from the water
    // beside it.
    const auto sea_beside = [&](std::uint32_t x,
                                std::uint32_t y) -> std::optional<std::pair<std::int32_t, std::int32_t>> {
        for (std::int32_t dy = -1; dy <= 1; ++dy) {
            for (std::int32_t dx = -1; dx <= 1; ++dx) {
                const std::int32_t nx = static_cast<std::int32_t>(x) + dx;
                const std::int32_t ny = static_cast<std::int32_t>(y) + dy;
                const Tile n = tile(island, nx, ny);
                if (!map.contains(nx, ny) ||
                    (n.valid() && (n.kind == kind::kSea || n.kind == kind::kSurf || n.kind == kind::kSurfCorner))) {
                    return std::pair{static_cast<std::int32_t>(isl.x) + nx, static_cast<std::int32_t>(isl.y) + ny};
                }
            }
        }
        return std::nullopt;
    };
    // A gap in a coastal wall: hostile walls or gates on both sides of the cell, in a line.
    const auto wall_at = [&](std::int32_t x, std::int32_t y) {
        const Tile n = tile(island, x, y);
        return n.valid() && (n.kind == kind::kWall || n.kind == kind::kWallBeach || n.kind == kind::kGate) &&
               n.owner != kNoPlayer && m_world.diplomacy().hostile(p.player, n.owner);
    };
    const auto wall_beside = [&](std::uint32_t ux, std::uint32_t uy) {
        const auto x = static_cast<std::int32_t>(ux);
        const auto y = static_cast<std::int32_t>(uy);
        return (wall_at(x - 1, y) && wall_at(x + 1, y)) || (wall_at(x, y - 1) && wall_at(x, y + 1)) ||
               (wall_at(x - 1, y - 1) && wall_at(x + 1, y + 1)) || (wall_at(x - 1, y + 1) && wall_at(x + 1, y - 1));
    };
    constexpr std::array<std::pair<std::int32_t, std::int32_t>, 5> kAround = {
        {{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
    bool found = false;
    const auto scan = [&](bool coast) {
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            for (std::uint32_t x = 0; x < map.width(); ++x) {
                const Tile b = tile(island, static_cast<std::int32_t>(x), static_cast<std::int32_t>(y));
                if (!b.valid()) {
                    continue;
                }
                std::optional<std::pair<std::int32_t, std::int32_t>> water;
                if (coast) {
                    const bool fits =
                        wall ? (b.kind == kind::kWall || b.kind == kind::kWallBeach || b.kind == kind::kGate) &&
                                   b.owner != kNoPlayer && m_world.diplomacy().hostile(p.player, b.owner)
                             : (b.kind == kind::kRuin || b.kind == kind::kGround) && wall_beside(x, y);
                    const bool sand =
                        !wall && (b.kind == kind::kBeach || b.kind == kind::kBeachVariant || beach_gap(island, x, y));
                    if (!sand) {
                        if (fits) {
                            water = sea_beside(x, y);
                        }
                        if (!water) {
                            continue;
                        }
                    }
                } else if (wall ? !(beach_wall(island, x, y) && m_world.diplomacy().hostile(p.player, b.owner))
                                : !(b.kind == kind::kBeach || b.kind == kind::kBeachVariant ||
                                    (rivals() && beach_gap(island, x, y)))) {
                    continue;
                }
                // The sand itself is no land the soldiers walk on: the tile or one beside it.
                if (!afoot.empty() &&
                    std::ranges::none_of(kAround, [&](const std::pair<std::int32_t, std::int32_t>& d) {
                        const std::int32_t nx = static_cast<std::int32_t>(x) + d.first;
                        const std::int32_t ny = static_cast<std::int32_t>(y) + d.second;
                        return map.contains(nx, ny) && afoot.front().reach[static_cast<std::size_t>(ny) * map.width() +
                                                                           static_cast<std::size_t>(nx)] != 0;
                    })) {
                    continue;
                }
                std::int32_t near = 1000;
                for (const auto& [tx, ty] : targets) {
                    near = std::min(near,
                                    sea_distance(static_cast<std::int32_t>(x) - tx, static_cast<std::int32_t>(y) - ty));
                }
                if (near > 24 && !coast) {
                    continue;
                }
                std::int32_t score = 1000 + near * 4;
                const std::int32_t wx = static_cast<std::int32_t>(isl.x + x);
                const std::int32_t wy = static_cast<std::int32_t>(isl.y + y);
                for (const auto& [ox, oy] : soldiers) {
                    score += sea_distance(ox - wx, oy - wy) <= 16 ? 10 : 0;
                }
                for (const auto& [tx, ty] : towers) {
                    score += sea_distance(tx - static_cast<std::int32_t>(x), ty - static_cast<std::int32_t>(y)) <= 10
                                 ? 100
                                 : 0;
                }
                for (const auto& [ox, oy] : ships) {
                    score += sea_distance(ox - wx, oy - wy) <= 16 ? 30 : 0;
                }
                if (score >= best) {
                    continue;
                }
                // Open1602: a beach only where the soldiers, unloaded from the water the ship sails
                // to (water_near), stand on a cell from which they get to a target (lands_toward);
                // trees or walls right behind the sand seal it, and so does an islet the nearest
                // cell lies on.
                if (!wall && !any && rivals()) {
                    const Target sail = water_near(island, static_cast<std::int32_t>(x), static_cast<std::int32_t>(y));
                    if (!lands_toward(p, static_cast<std::int32_t>(sail.x), static_cast<std::int32_t>(sail.y), afoot)) {
                        ++sealed;
                        continue;
                    }
                }
                best = score;
                found = true;
                bx = static_cast<std::int32_t>(x);
                by = static_cast<std::int32_t>(y);
            }
        }
    };
    scan(false);
    if (!found && rivals()) {
        scan(true);
    }
    if (best >= 10000) {
        if (sealed != 0) {
            log_sealed(p, c, sealed);
        }
        return std::nullopt;
    }
    return std::pair{bx, by};
}

void Engine::log_sealed(const AiPlayer& p, const City& c, std::uint32_t beaches) const {
    // Once each time the beaches of a city start to have no landing cell (only the log).
    const std::pair<PlayerId, std::uint32_t> key{p.player, city_param(c)};
    if (std::ranges::find(m_sealed_logged, key) != m_sealed_logged.end()) {
        return;
    }
    m_sealed_logged.push_back(key);
    log(p, "beaches of city %u/%u have no landing cell (%u rejected): trees or walls behind them", c.island, c.index,
        beaches);
}

bool Engine::takes_landing(const AiPlayer& p, const Ship& s, const ShipNote& n) const {
    // Open1602: an improved computer's only when healthy. yard_service calls a badly damaged ship
    // to the yard even on a mission, and start_attack took it straight back for the next attack:
    // every 10 s, so that it never got repaired nor sailed (x3 o4-404-p0, 453 attack orders).
    // The Industrialist's lie off an enemy's yard until a landing needs them, and none leaves with
    // goods aboard.
    return s.id != p.settle.ship && !s.held && (n.mission == 0 || stands_by(p, s, n)) && !n.supply && s.cannons != 0 &&
           !(industrialist(p) && has_goods(s)) && free_berths(s) + soldiers_aboard(s) >= kLandingHolds &&
           (classic() || healthy(s));
}

bool Engine::storms_alone(const AiPlayer& p, const Ship& s, PlayerId owner) {
    // The towers over the way from the ship to a city of `owner` on the island it lies off
    // (towers_over_way) and the island's guards against the soldiers aboard and ashore (storm_needs).
    for (const City& c : m_world.cities()) {
        if (c.owner != owner || c.island != s.near_island) {
            continue;
        }
        const auto towers =
            towers_over_way(p, c, 2 * static_cast<std::int32_t>(s.x) + 1, 2 * static_cast<std::int32_t>(s.y) + 1,
                            industrialist(p));  // as covering_towers
        std::vector<std::pair<std::uint32_t, std::uint32_t>> party = party_ashore(p, c.island);
        for (const CargoSlot& h : s.cargo) {
            if (is_soldier_ware(h.ware)) {
                party.insert(party.end(), units_in(h), {hold_unit(h), 0U});
            }
        }
        return attack_needs(p, c, towers, party,
                            {2 * static_cast<std::int32_t>(s.x) + 1, 2 * static_cast<std::int32_t>(s.y) + 1}) <=
               party.size();
    }
    return true;
}

bool Engine::carries_party(const AiPlayer& p, const Ship& s) const {
    const auto on = std::ranges::find(p.ships, s.id, &ShipNote::id);
    return on != p.ships.end() && on->mission == 0 && s.id != p.settle.ship && s.id != p.settle.plan_ship && !s.held &&
           !s.repairing && healthy(s) && !(industrialist(p) && has_goods(s)) &&
           free_berths(s) + soldiers_aboard(s) >= kLandingHolds &&
           (!on->supply || (std::ranges::none_of(s.cargo, [](const CargoSlot& c) { return c.ware != 0; }) &&
                            !supply_run_urgent(p, s)));
}

std::vector<Ship*> Engine::landing_ships(AiPlayer& p) {
    // As best_armed_ship: strength above 8, equals in the order of the ships. Only notes the
    // computer has: a ship without one is idle.
    static const ShipNote idle{};
    std::vector<std::pair<std::uint32_t, Ship*>> found;
    for (Ship* s : own_ships(p)) {
        const auto it = std::ranges::find(p.ships, s->id, &ShipNote::id);
        if (!takes_landing(p, *s, it != p.ships.end() ? *it : idle)) {
            continue;
        }
        const std::uint32_t score = ship_strength(health128(*s), s->cannons);
        if (score > 8) {
            found.emplace_back(score, s);
        }
    }
    std::ranges::stable_sort(found, std::greater<>{}, &std::pair<std::uint32_t, Ship*>::first);
    // Then the armed supply ships lying empty between two loads, as a player takes a ship off its
    // route for an attack: after all the others, so that a convoy takes them only when those are
    // too few (trace trV: in 14 of 32 skips short of holds they would have closed the gap). The
    // logistics give the supply job to another ship.
    std::vector<std::pair<std::uint32_t, Ship*>> supply;
    for (Ship* s : own_ships(p)) {
        const auto it = std::ranges::find(p.ships, s->id, &ShipNote::id);
        if (it == p.ships.end() || !it->supply || it->mission != 0 || s->id == p.settle.ship || s->held ||
            s->cannons == 0 || !healthy(*s) ||
            std::ranges::any_of(s->cargo, [](const CargoSlot& c) { return c.ware != 0; }) ||
            free_berths(*s) < kLandingHolds || supply_run_urgent(p, *s)) {
            continue;
        }
        const std::uint32_t score = ship_strength(health128(*s), s->cannons);
        if (score > 8) {
            supply.emplace_back(score, s);
        }
    }
    std::ranges::stable_sort(supply, std::greater<>{}, &std::pair<std::uint32_t, Ship*>::first);
    std::vector<Ship*> out;
    for (const auto& [score, s] : found) {
        out.push_back(s);
    }
    for (const auto& [score, s] : supply) {
        out.push_back(s);
    }
    // Pressing an enemy team, last the ships without cannons, as a player loads whatever floats, in
    // the convoy of an armed one: 27 ships, one of them armed, left 139 soldiers waiting at a port.
    if (!out.empty() && presses_team_enemy(p)) {
        for (Ship* s : own_ships(p)) {
            if (s->cannons == 0 && carries_party(p, *s)) {
                out.push_back(s);
            }
        }
    }
    return out;
}

Engine::Convoy Engine::plan_convoy(const AiPlayer& p, const City& t, const City& home,
                                   const std::vector<TowerCover>& towers, const std::vector<Ship*>& ships,
                                   std::pair<std::int32_t, std::int32_t> from, const std::vector<TowerCover>& shelled) {
    // Ship by ship: the soldiers aboard them and those at home their free holds take (as they
    // board, soldiers_near), until these storm the towers, or no more soldiers are at home for
    // another ship. A ship back from a called-off landing still has its party aboard (takes_landing).
    Convoy out;
    std::uint32_t holds = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> aboard;
    // The Industrialist's party ashore fights beside those who reinforce it.
    if (industrialist(p)) {
        aboard = party_ashore(p, t.island);
    }
    const std::vector<Soldier*> near = muster(p, home);
    const std::size_t go = attack_goes(p, near.size(), ships);
    for (std::size_t k = 0; k < ships.size(); ++k) {
        holds += free_berths(*ships[k]);
        for (const CargoSlot& h : ships[k]->cargo) {
            if (is_soldier_ware(h.ware)) {
                aboard.insert(aboard.end(), units_in(h), {hold_unit(h), 0U});
            }
        }
        std::vector<std::pair<std::uint32_t, std::uint32_t>> party = aboard;
        for (std::size_t i = 0; i < go && i < holds; ++i) {
            party.emplace_back(near[i]->figure, near[i]->health);
        }
        // Twice what the storm needs (attack_needs), more than the quarter the Industrialist adds in raid_strong.
        out.needs = attack_needs(p, t, towers, party, from, &out.plain, shelled);
        out.has = party.size();
        if (out.needs <= out.has) {
            out.ships = k + 1;
            return out;
        }
        if (party.size() < aboard.size() + holds) {
            break;
        }
    }
    out.ships = 0;
    return out;
}

std::optional<Target> Engine::landing_shore(const AiPlayer& p, const Ship& s, const City& c) const {
    // Open1602 (F5): soldiers land on the nearest cell they can stand on, which at a Kontor behind
    // the city's own coast wall is the pocket by the pier, cut off from the city. The tiles the
    // city's buildings can be walked to from; when the landing cell is not among them, the water
    // off the shore tile among them nearest to the ship from which they would land among them.
    const auto landing = m_sim.military().landing_cell(s);
    if (!landing) {
        return std::nullopt;
    }
    const WorldIsland& isl = island_of(c.island);
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    const auto at = [w](std::int32_t x, std::int32_t y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
    };
    constexpr std::array<std::pair<std::int32_t, std::int32_t>, 4> kSteps = {{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
    std::vector<std::uint8_t> reach = walk_reach_to(p, c, false);
    if (std::ranges::none_of(reach, [](std::uint8_t r) { return r != 0; })) {
        return std::nullopt;  // nothing of the city to walk to
    }
    const std::int32_t lx = landing->first / 2 - static_cast<std::int32_t>(isl.x);
    const std::int32_t ly = landing->second / 2 - static_cast<std::int32_t>(isl.y);
    if (lx < 0 || ly < 0 || lx >= w || ly >= h || reach[at(lx, ly)] != 0) {
        return std::nullopt;
    }
    const auto shore = [&](std::int32_t x, std::int32_t y) {
        return std::ranges::any_of(kSteps, [&](const std::pair<std::int32_t, std::int32_t>& d) {
            const Tile n = tile(c.island, x + d.first, y + d.second);
            return n.valid() && (n.kind == kind::kBeach || n.kind == kind::kBeachOuter || n.kind == kind::kBeachInner ||
                                 n.kind == kind::kBeachVariant || n.kind == kind::kBeachMouth);
        });
    };
    std::vector<std::pair<std::int32_t, std::int32_t>> shores;  // distance to the ship, tile
    for (std::int32_t y = 0; y < h; ++y) {
        for (std::int32_t x = 0; x < w; ++x) {
            if (reach[at(x, y)] != 0 && shore(x, y)) {
                const std::int32_t d =
                    sea_distance(static_cast<std::int32_t>(isl.x) + x - static_cast<std::int32_t>(s.x),
                                 static_cast<std::int32_t>(isl.y) + y - static_cast<std::int32_t>(s.y));
                shores.emplace_back(d, static_cast<std::int32_t>(at(x, y)));
            }
        }
    }
    std::ranges::sort(shores);
    Ship there = s;
    for (const auto& [d, i] : shores) {
        const Target t = water_near(c.island, i % w, i / w);
        there.x = static_cast<std::uint16_t>(t.x);
        there.y = static_cast<std::uint16_t>(t.y);
        const auto cell = m_sim.military().landing_cell(there);
        if (!cell) {
            continue;
        }
        const std::int32_t x = cell->first / 2 - static_cast<std::int32_t>(isl.x);
        const std::int32_t y = cell->second / 2 - static_cast<std::int32_t>(isl.y);
        if (x >= 0 && y >= 0 && x < w && y < h && reach[at(x, y)] != 0) {
            return t;
        }
    }
    return std::nullopt;
}

bool Engine::boards_here(const AiPlayer& p, const Ship& s, std::uint16_t island,
                         const std::vector<std::uint32_t>& soldiers) const {
    // Whether the soldiers can walk to where they board the ship as it lies.
    const WorldIsland& isl = island_of(island);
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const std::vector<std::uint8_t> reach = land_reach(p.player, island, soldiers);
    for (std::int32_t i = 0; i < std::ssize(reach); ++i) {
        const std::int32_t cx = 2 * (static_cast<std::int32_t>(isl.x) + i % w);
        const std::int32_t cy = 2 * (static_cast<std::int32_t>(isl.y) + i / w);
        if (reach[static_cast<std::size_t>(i)] != 0 &&
            (Military::boards_from(s, cx, cy) || Military::boards_from(s, cx + 1, cy) ||
             Military::boards_from(s, cx, cy + 1) || Military::boards_from(s, cx + 1, cy + 1))) {
            return true;
        }
    }
    return false;
}

std::vector<std::uint32_t> Engine::reaching(const AiPlayer& p, const Ship& s, std::uint16_t island,
                                            std::vector<std::uint32_t> soldiers) const {
    const WorldIsland& isl = island_of(island);
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    std::vector<std::pair<std::int32_t, std::uint32_t>> out;  // distance to the ship, id
    // Soldiers who can walk to each other reach the same: one flood for each such group.
    while (!soldiers.empty()) {
        const std::vector<std::uint8_t> reach = land_reach(p.player, island, {soldiers.front()});
        bool boards = false;
        for (std::int32_t i = 0; i < w * h && !boards; ++i) {
            const std::int32_t cx = 2 * (static_cast<std::int32_t>(isl.x) + i % w);
            const std::int32_t cy = 2 * (static_cast<std::int32_t>(isl.y) + i / w);
            boards = reach[static_cast<std::size_t>(i)] != 0 &&
                     (Military::boards_from(s, cx, cy) || Military::boards_from(s, cx + 1, cy) ||
                      Military::boards_from(s, cx, cy + 1) || Military::boards_from(s, cx + 1, cy + 1));
        }
        std::vector<std::uint32_t> rest;
        for (std::size_t k = 0; k < soldiers.size(); ++k) {
            const Soldier& u = *m_world.soldier(soldiers[k]);  // ai-view: eigen: its own soldiers
            const std::int32_t x = u.cell_x() / 2;
            const std::int32_t y = u.cell_y() / 2;
            const std::int32_t i = (y - static_cast<std::int32_t>(isl.y)) * w + x - static_cast<std::int32_t>(isl.x);
            const bool in = i >= 0 && i < w * h && reach[static_cast<std::size_t>(i)] != 0;
            if (k != 0 && !in) {
                rest.push_back(u.id);
            } else if (boards) {
                out.emplace_back(sea_distance(x - static_cast<std::int32_t>(s.x), y - static_cast<std::int32_t>(s.y)),
                                 u.id);
            }
        }
        soldiers = std::move(rest);
    }
    std::ranges::stable_sort(out, {}, &std::pair<std::int32_t, std::uint32_t>::first);
    std::vector<std::uint32_t> ids;
    for (const auto& [d, id] : out) {
        ids.push_back(id);
    }
    return ids;
}

std::optional<Target> Engine::boarding_water(const AiPlayer& p, const Ship& s, const City& c,
                                             const std::vector<std::uint32_t>& soldiers) const {
    return boarding_water(p, s, c.island, soldiers);
}

std::optional<Target> Engine::boarding_water(const AiPlayer& p, const Ship& s, std::uint16_t island,
                                             const std::vector<std::uint32_t>& soldiers) const {
    // Open1602 (BD): soldiers go on board only from a cell within the engine's boarding range of the
    // ship. Off a quay strip that the Kontor itself, a tower, a wall or trees cut off from the land
    // behind, the soldiers gathered there end their ways out of range and stand: a player moves the
    // ship to where they can reach it. The tiles they can walk to are flooded from where they stand.
    const WorldIsland& isl = island_of(island);
    const auto w = static_cast<std::int32_t>(isl.map.width());
    const auto h = static_cast<std::int32_t>(isl.map.height());
    const auto at = [w](std::int32_t x, std::int32_t y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
    };
    const std::vector<std::uint8_t> reach = land_reach(p.player, island, soldiers);
    const auto boards = [&](const Ship& ship, std::int32_t x, std::int32_t y) {
        const std::int32_t cx = 2 * (static_cast<std::int32_t>(isl.x) + x);
        const std::int32_t cy = 2 * (static_cast<std::int32_t>(isl.y) + y);
        return Military::boards_from(ship, cx, cy) || Military::boards_from(ship, cx + 1, cy) ||
               Military::boards_from(ship, cx, cy + 1) || Military::boards_from(ship, cx + 1, cy + 1);
    };
    const SeaMap& sea = m_sim.fleet().sea();
    const std::uint32_t own = sea.water_of_ship(s.x, s.y);
    std::vector<std::pair<std::int32_t, std::int32_t>> land;  // distance to the ship, tile
    for (std::int32_t y = 0; y < h; ++y) {
        for (std::int32_t x = 0; x < w; ++x) {
            if (reach[at(x, y)] == 0) {
                continue;
            }
            if (boards(s, x, y)) {
                return std::nullopt;  // the soldiers can walk into boarding range
            }
            const std::int32_t d = sea_distance(static_cast<std::int32_t>(isl.x) + x - static_cast<std::int32_t>(s.x),
                                                static_cast<std::int32_t>(isl.y) + y - static_cast<std::int32_t>(s.y));
            land.emplace_back(d, static_cast<std::int32_t>(at(x, y)));
        }
    }
    if (own == SeaMap::kNoRegion) {
        return std::nullopt;
    }
    std::ranges::sort(land);
    // Whatever lies between the tile and the water: beach, wall or the Kontor. Only water the ship can
    // sail to, however far away it is (issue 1235): a ship over 80 tiles off found none and never came.
    constexpr std::int32_t kRange = 4;  // tiles, no less than the boarding range
    Ship there = s;
    for (const auto& [d, i] : land) {
        const std::int32_t x = i % w;
        const std::int32_t y = i / w;
        std::optional<std::tuple<std::int32_t, std::int32_t, std::int32_t>> best;  // squared distance, tile
        for (std::int32_t dy = -kRange; dy <= kRange; ++dy) {
            for (std::int32_t dx = -kRange; dx <= kRange; ++dx) {
                const std::tuple water{dx * dx + dy * dy, static_cast<std::int32_t>(isl.x) + x + dx,
                                       static_cast<std::int32_t>(isl.y) + y + dy};
                if ((!best || water < *best) && sea.water_at(std::get<1>(water), std::get<2>(water)) == own) {
                    best = water;
                }
            }
        }
        if (!best) {
            continue;
        }
        there.x = static_cast<std::uint16_t>(std::get<1>(*best));
        there.y = static_cast<std::uint16_t>(std::get<2>(*best));
        if (boards(there, x, y)) {
            return Target::position(there.x, there.y);
        }
    }
    return std::nullopt;
}

void Engine::log_landing(const AiPlayer& p, const Ship& s, std::uint32_t first_id, PlayerId owner) {
    // What a landing meets, for the landing troops' plan (only the log): the party by unit type,
    // the hostile towers that reach the landing cell and those on the island, the hostile
    // soldiers on the island, and the target city as it stands.
    const Combat& combat = m_sim.combat();
    std::uint32_t last_id = 0;
    std::uint16_t island = 0;
    std::int32_t cx = 0;
    std::int32_t cy = 0;
    std::vector<std::pair<std::uint16_t, std::uint32_t>> types;  // figure, count
    std::uint32_t hp = 0;
    for (const Soldier& u : m_world.soldiers()) {
        if (u.owner != p.player || u.id < first_id) {
            continue;
        }
        last_id = std::max(last_id, u.id);
        island = u.island;
        cx = u.cell_x();
        cy = u.cell_y();
        hp += u.health;
        tally(types, u.figure);
    }
    if (last_id == 0) {
        log(p, "landing of ship %u: no soldier got off", s.id);
        return;
    }
    // The target: the city of the defender on the island nearest to the landing.
    const auto& cities = m_world.cities();
    std::uint32_t city = static_cast<std::uint32_t>(cities.size());
    for (std::uint32_t i = 0; i < cities.size(); ++i) {
        if (cities[i].island == island && cities[i].owner == owner) {
            city = i;
            break;
        }
    }
    // The way to the city (way_to).
    const std::vector<std::pair<std::int32_t, std::int32_t>> way =
        city < cities.size() ? way_to(cities[city], cx, cy) : std::vector<std::pair<std::int32_t, std::int32_t>>{};
    std::uint32_t covering = 0;
    std::uint32_t reach = 0;
    std::uint32_t towers = 0;
    for (const Tower& tw : m_world.towers()) {
        if (tw.island != island || !m_world.diplomacy().hostile(p.player, tw.owner)) {
            continue;
        }
        ++towers;
        const auto f = combat.fighter(Target::building(tw.island, tw.x, tw.y));
        if (f && f->cells.distance(cx, cy) <= f->range8 / 4) {
            ++reach;
        }
        if (f && std::ranges::any_of(
                     way, [&](const auto& c) { return f->cells.distance(c.first, c.second) <= f->range8 / 4; })) {
            ++covering;
        }
    }
    // Hostile soldiers: those in the field the attacker sees (on a discovered island, as seen_army
    // counts them), and all of them with the units in the castles, which it cannot see.
    const bool known = island_of(island).discovered_by(p.player);
    std::vector<std::uint32_t> foes;
    std::uint32_t field = 0;
    std::uint32_t field_hp = 0;
    std::vector<std::pair<std::uint16_t, std::uint32_t>> field_types;
    for (const Soldier& u : m_world.soldiers()) {
        if (u.island == island && !u.away() && m_world.diplomacy().hostile(p.player, u.owner)) {
            foes.push_back(u.id);
            ++field;
            field_hp += u.health;
            tally(field_types, u.figure);
        }
    }
    std::uint32_t hidden = 0;
    std::vector<std::pair<std::uint16_t, std::uint32_t>> castle_types;
    for (const CostBuilding& b : m_world.cost_buildings()) {
        if (b.kind != CostBuilding::Kind::Castle || b.island != island ||
            !m_world.diplomacy().hostile(p.player, m_world.islands()[b.island].map.top(b.x, b.y).owner)) {
            continue;
        }
        for (const CastleSlot& slot : b.slots) {
            if (slot.figure != 0) {
                ++hidden;
                tally(castle_types, slot.figure);
            }
        }
    }
    log(p,
        "landing of ship %u: towers covering the way to the city %u (%u cells); defenders in the field %sHP %u/32; in "
        "castles %s",
        s.id, covering, static_cast<unsigned>(way.size()), tallied(field_types).c_str(), field_hp,
        tallied(castle_types).c_str());
    const std::string party = tallied(types);
    std::uint32_t people = 0;
    if (city < cities.size()) {
        for (const std::uint32_t n : cities[city].inhabitants) {
            people += n;
        }
    }
    log(p,
        "landing of ship %u on island %u against player %u: party %sHP %u/32; towers reaching the landing %u of %u on "
        "the island; hostile soldiers seen %u, all %u (field %u, in castles %u); city %u inhabitants %u",
        s.id, unsigned{island}, unsigned{owner}, party.c_str(), hp, reach, towers, known ? field : 0U, field + hidden,
        field, hidden, city, people);
    LandingWatch w;
    w.player = p.player;
    w.owner = owner;
    w.island = island;
    w.city = city;
    w.ship = s.id;
    w.landed_ms = now_ms();
    w.next_ms = now_ms() + kLandingLogMs;
    w.first_id = first_id;
    w.last_id = last_id;
    w.towers = towers;
    w.foes = std::move(foes);
    w.ships = ships_off(island, p.player);
    for (const std::uint32_t id : w.ships) {
        if (const Ship* o = m_world.ship(id)) {
            log(p, "landing of ship %u: ship %u off the island, figure %u, HP %u/32, cannons %u, soldiers aboard %u",
                s.id, o->id, unsigned{o->figure}, o->health, unsigned{o->cannons}, soldiers_aboard(*o));
        }
    }
    w.buildings = buildings_of(island, owner);
    std::uint32_t standing = 0;
    std::uint64_t worth = 0;
    for (const BuildingCount& b : w.buildings) {
        standing += b.count;
        worth += b.value * b.count;
    }
    log(p, "landing of ship %u: player %u has %u buildings on the island (value %llu)", s.id, unsigned{owner}, standing,
        static_cast<unsigned long long>(worth));
    m_landings.push_back(w);
}

std::vector<Engine::BuildingCount> Engine::buildings_of(std::uint16_t island, PlayerId owner) const {
    std::vector<BuildingCount> out;
    const IslandMap& map = island_of(island).map;
    for (std::int32_t y = 0; y < static_cast<std::int32_t>(map.height()); ++y) {
        for (std::int32_t x = 0; x < static_cast<std::int32_t>(map.width()); ++x) {
            const Tile t = tile(island, x, y);
            // Buildings only: not the trees, fields and ground a city's land carries (woodcutters
            // and farms take those all the time), nor ruins.
            if (!t.valid() || !t.origin || t.owner != owner || t.kind == kind::kForest || t.kind == kind::kGround ||
                t.kind == kind::kRuin || t.kind == kind::kBeachRuin) {
                continue;
            }
            const std::uint64_t value = build_value(t.type->build_cost);
            auto it = std::ranges::find(out, t.type->id, &BuildingCount::id);
            if (it == out.end()) {
                out.push_back(BuildingCount{t.type->id, 1, value});
            } else {
                ++it->count;
            }
        }
    }
    return out;
}

std::vector<std::uint32_t> Engine::ships_off(std::uint16_t island, PlayerId player) const {
    const WorldIsland& isl = island_of(island);
    std::vector<std::uint32_t> out;
    for (const Ship& o : m_world.ships()) {
        if (o.owner == player && !o.cart() && !o.sinking && near_island(isl, o)) {
            out.push_back(o.id);
        }
    }
    return out;
}

void Engine::watch_landings() {
    // Each minute after a landing: the party alive and its HP, the hostile towers that reach one of
    // them, the towers left on the island, and the target city's owner and inhabitants. When the
    // party is gone, its end (only the log).
    const Combat& combat = m_sim.combat();
    const auto& cities = m_world.cities();
    for (std::size_t i = 0; i < m_landings.size();) {
        LandingWatch& w = m_landings[i];
        if (now_ms() < w.next_ms) {
            ++i;
            continue;
        }
        w.next_ms += kLandingLogMs;
        const AiPlayer* p = nullptr;
        for (const AiPlayer& q : m_state.players) {
            p = q.player == w.player ? &q : p;
        }
        std::uint32_t alive = 0;
        std::uint32_t hp = 0;
        std::uint32_t ashore = 0;
        std::vector<std::pair<std::int32_t, std::int32_t>> cells;
        for (const Soldier& u : m_world.soldiers()) {
            if (u.owner != w.player || u.id < w.first_id || u.id > w.last_id || u.dying()) {
                continue;
            }
            ++alive;
            hp += u.health;
            if (u.island == w.island) {
                ++ashore;
                cells.emplace_back(u.cell_x(), u.cell_y());
            }
        }
        std::vector<std::pair<std::uint16_t, std::uint32_t>> foes;
        std::uint32_t foes_hp = 0;
        std::uint32_t there = 0;
        std::uint32_t fresh = 0;
        std::uint32_t came = 0;
        for (const Soldier& u : m_world.soldiers()) {
            if (u.island == w.island && !u.away() && m_world.diplomacy().hostile(w.player, u.owner)) {
                tally(foes, u.figure);
                foes_hp += u.health;
                // Where it comes from: on the island at the landing, a unit new since (recruited
                // or out of a castle), or one that came from another island.
                if (std::ranges::find(w.foes, u.id) != w.foes.end()) {
                    ++there;
                } else if (u.id > w.last_id) {
                    ++fresh;
                } else {
                    ++came;
                }
            }
        }
        std::uint32_t reach = 0;
        std::uint32_t towers = 0;
        for (const Tower& tw : m_world.towers()) {
            if (tw.island != w.island || !m_world.diplomacy().hostile(w.player, tw.owner)) {
                continue;
            }
            ++towers;
            const auto f = combat.fighter(Target::building(tw.island, tw.x, tw.y));
            if (f && std::ranges::any_of(
                         cells, [&](const auto& c) { return f->cells.distance(c.first, c.second) <= f->range8 / 4; })) {
                ++reach;
            }
        }
        PlayerId owner = kNoPlayer;
        std::uint32_t people = 0;
        if (w.city < cities.size()) {
            owner = cities[w.city].owner;
            for (const std::uint32_t n : cities[w.city].inhabitants) {
                people += n;
            }
        }
        std::uint32_t afloat = 0;
        std::uint32_t ship_hp = 0;
        std::uint32_t aboard = 0;  // a party that boarded again leaves the soldiers' list
        for (const std::uint32_t id : w.ships) {
            if (const Ship* o = m_world.ship(id); o != nullptr && !o->sinking) {
                ++afloat;
                ship_hp += o->health;
                aboard += soldiers_aboard(*o);
            }
        }
        // The defender's buildings destroyed since the landing, by building id, and their value.
        std::string lost;
        std::uint64_t value = 0;
        const auto now_b = buildings_of(w.island, w.owner);
        for (const BuildingCount& b : w.buildings) {
            const auto it = std::ranges::find(now_b, b.id, &BuildingCount::id);
            const std::uint32_t left = it != now_b.end() ? it->count : 0;
            if (left < b.count) {
                value += b.value * (b.count - left);
                lost += std::to_string(b.id) + "x" + std::to_string(b.count - left) + " ";
            }
        }
        const auto minute = static_cast<unsigned>((now_ms() - w.landed_ms) / kLandingLogMs);
        if (p != nullptr) {
            log(*p,
                "landing of ship %u, minute %u: %u alive (%u ashore), HP %u/32; towers reaching them %u, on the "
                "island %u of %u; defenders in the field %sHP %u/32 (%u there at the landing, %u new, %u from other "
                "islands); city %u owner %u inhabitants %u; ships afloat "
                "%u of %u, HP %u/32, soldiers aboard %u; buildings destroyed %s(value %llu)%s",
                w.ship, minute, alive, ashore, hp, reach, towers, w.towers, tallied(foes).c_str(), foes_hp, there,
                fresh, came, w.city, unsigned{owner}, people, afloat, static_cast<unsigned>(w.ships.size()), ship_hp,
                aboard, lost.c_str(), static_cast<unsigned long long>(value),
                alive == 0 ? "; the party is gone (fallen or aboard)" : "");
        }
        if (alive == 0) {
            m_landings.erase(m_landings.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

}  // namespace o1602::sim::ai
