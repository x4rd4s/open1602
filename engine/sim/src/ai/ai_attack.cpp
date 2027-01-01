// SPDX-License-Identifier: GPL-3.0-or-later
// Whom and when the computers attack: a look at one foreign city after every step, the war party
// and its start.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <span>
#include <string>

#include "ai_engine.hpp"
#include "ai_view.hpp"
#include "ai_war.hpp"

#include "o1602/sim/mission.hpp"

namespace o1602::sim::ai {

namespace {

/// Open1602 (feedback 17, K2): an improved computer leaves a city be after kAttackTries attacks on it
/// that landed no soldier, the war's kWarFails looks without progress, for kAttackTriesMs, the time
/// it leaves an island it turned back from (kLeftIslandMs).
constexpr std::uint64_t kAttackTriesMs = 2'700'000;

}  // namespace

bool Engine::defenceless(std::uint16_t island, std::uint8_t city) {
    // The same as city_defenceless, whose scan of the island answers for all its cities
    // as long as its tiles stay the same.
    if (island >= m_world.islands().size()) {
        return false;
    }
    if (m_defences.size() < m_world.islands().size()) {
        m_defences.resize(m_world.islands().size());
    }
    Defences& d = m_defences[island];
    const std::uint64_t revision = island_revision(island);
    if (!d.valid || d.revision != revision) {
        d.valid = true;
        d.revision = revision;
        d.defended.fill(false);
        const IslandMap& map = island_of(island).map;
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            for (std::uint32_t x = 0; x < map.width(); ++x) {
                const MapCell& c = map.top(x, y);
                if (c.empty() || d.defended[c.city]) {
                    continue;
                }
                const assets::BuildingType* b = m_buildings.by_sprite(c.sprite);
                if (b != nullptr &&
                    (((b->prod_kind == prod::kMarket || b->prod_kind == prod::kKontor) && !b->destroyed) ||
                     b->prod_kind == prod::kTower)) {
                    d.defended[c.city] = true;
                }
            }
        }
    }
    return !d.defended[city];
}

void Engine::note_war_party(AiPlayer& p, const City& t, const Convoy& cv) {
    // Open1602 (feedback 16, K5): a city of its war's target it passes over for want of soldiers at
    // home to storm the towers no fleet of its wrecks. What it lacks, if its landing ships hold that
    // many: of several such cities the one that lacks the fewest, that one's anew each time.
    Strategy& st = p.strategy;
    if (!rivals() || t.owner != st.war_target || cv.needs == SIZE_MAX || cv.needs <= cv.has) {
        return;
    }
    if (team_enemies(m_world, p.player, t.owner)) {
        fetch_garrisons(p);
    }
    std::size_t holds = 0;
    for (const Ship* s : landing_ships(p)) {
        holds += free_berths(*s) + soldiers_aboard(*s);
    }
    // And the ships it may order for the war (war_ships_wanted).
    holds += kWarShipHolds * static_cast<std::size_t>(war_ships_most(p));
    const std::uint32_t key = city_param(t);
    const std::size_t lacking = cv.needs - cv.has;
    if (cv.needs > holds || (st.war_party != 0 && st.war_party_city != key && lacking >= st.war_party)) {
        return;
    }
    const auto n = static_cast<std::uint16_t>(std::min<std::size_t>(lacking, UINT16_MAX));
    if (n != st.war_party || key != st.war_party_city) {
        log(p, "war on player %u: arms for %u more soldiers to storm city %u/%u (needs %zu, has %zu)", t.owner,
            unsigned{n}, t.island, t.index, cv.needs, cv.has);
    }
    st.war_party = n;
    st.war_party_city = key;
}

std::size_t Engine::attack_tries(AiPlayer& p, const City& t) {
    std::erase_if(p.strategy.attack_tries, [&](const auto& e) { return now_ms() - e.second >= kAttackTriesMs; });
    const std::uint32_t key = city_param(t);
    return static_cast<std::size_t>(
        std::ranges::count_if(p.strategy.attack_tries, [&](const auto& e) { return e.first == key; }));
}

void Engine::forget_attack_tries(AiPlayer& p, PlayerId owner) {
    std::erase_if(p.strategy.attack_tries, [&](const auto& e) {
        const City* c = param_city(e.first);
        return c == nullptr || c->owner == owner;
    });
}

bool Engine::attack_ok(AiPlayer& p, const City& t, std::size_t& convoy) {
    convoy = 1;
    // The original's conditions, the cheap ones first: none has a side effect, so the
    // answer is the same, but most targets fail before the island or the world is walked (TB-9).
    for (const ShipNote& n : p.ships) {
        if (n.mission >= 5 && n.mission <= 9) {
            const City* c = param_city(n.param);
            if ((n.mission <= 6 && c != nullptr && c->owner == t.owner) ||
                (n.mission >= 7 && (n.param & 0xFF) == t.owner)) {
                return false;
            }
        }
    }
    const City* home = attack_port(p);
    // Open1602: an improved computer's landing ends with landing_most() of its soldiers on the island
    // (plan_landing), so it starts none there: the original's 10 here sent ships that turned home.
    // Against an enemy team no such end (attack_most).
    const bool ends = !rivals() || !team_enemies(m_world, p.player, t.owner);
    if (home == nullptr || (ends && soldiers_on_island(p.player, t.island) >= (rivals() ? landing_most(p) : 10U))) {
        return false;
    }
    // An enemy team is beaten only without a city, so its smallest outposts are targets too.
    if ((building_count(t) <= 4 && !team_enemies(m_world, p.player, t.owner)) || defenceless(t.island, t.index)) {
        return false;
    }
    if ((rivals() ? muster(p, *home) : soldiers_near(p.player, *home, 8, kLeastParty)).size() < kLeastParty) {
        return false;
    }
    if (rivals() && attack_tries(p, t) >= kAttackTries) {
        return false;
    }
    // Open1602: no attack on a city whose towers over the landing no fleet of the computer's armed,
    // healthy ships could wreck (plan_shelling, its gain aside: the troops are not aboard yet); the
    // landing would be called off.
    if (rivals()) {
        if (const auto beach = landing_beach(p, t)) {
            std::vector<TowerCover> shelled;  // by the fleet before anybody lands
            if (const auto towers = covering_towers(p, t, *beach); !towers.empty()) {
                // The fleet shell_towers will have: the warships free then, the troop ship apart
                // (the first landing ship, as start_attack takes it), or the troop ship itself when
                // none is. Every armed ship counted, those on supply runs and missions too, it
                // started attacks shell_towers then called off ("the warships would turn away
                // first"), every 30 s for one city (gate f24).
                const std::vector<Ship*> fleet = attack_fleet(p);
                // Weighed as shell_towers will: with the troop ship's soldiers aboard, those at home
                // it takes, so that a shelling refused there ("shelling does not pay") is refused
                // here, and the party storms or no attack starts.
                std::vector<Ship*> shellers = fleet;
                const std::vector<Ship*> landing = landing_ships(p);
                std::optional<Ship> loaded;
                if (!landing.empty()) {
                    loaded = *landing.front();
                    for (const Soldier* u : soldiers_near(p.player, *home, 8, free_berths(*landing.front()))) {
                        stow_unit(*loaded, u->figure, 1, *m_sim.m_figures);
                    }
                    for (Ship*& o : shellers) {
                        if (o == landing.front()) {
                            o = &*loaded;
                        }
                    }
                }
                const Shelling plan = plan_shelling(p, t, towers, shellers, loaded ? &*loaded : nullptr);
                // Or the party that as many ships as it takes bring from home storms them on land
                // (plan_convoy). Logged when it begins and ends.
                // A shelling that leaves towers out of the ships' reach needs the party that storms
                // those (shell_towers), as many ships as it takes.
                const std::pair<std::int32_t, std::int32_t> from{
                    2 * (static_cast<std::int32_t>(island_of(t.island).x) + beach->first) + 1,
                    2 * (static_cast<std::int32_t>(island_of(t.island).y) + beach->second) + 1};
                if (plan.refusal == nullptr) {
                    shelled = plan.targets;
                }
                const std::vector<TowerCover> rest = plan.refusal != nullptr ? towers : unshelled(towers, plan);
                const Convoy cv = !rest.empty() ? plan_convoy(p, t, *home, rest, landing_ships(p), from, shelled)
                                                : Convoy{1, 0, 0, 0};
                const char* why =
                    plan.refusal != nullptr ? plan.refusal : "some out of the ships' reach from the water";
                const std::size_t needs = cv.needs;
                const std::size_t has = cv.has;
                const std::pair<PlayerId, std::uint32_t> key{p.player, city_param(t)};
                const auto logged = std::ranges::find(m_skips_logged, key);
                if (cv.ships == 0) {
                    note_war_party(p, t, cv);
                    if (logged == m_skips_logged.end()) {
                        m_skips_logged.push_back(key);
                        if (needs == SIZE_MAX) {
                            log(p,
                                "skips city %u/%u: its %zu towers (%zu by no market or Kontor) over the landing "
                                "out of the fleet's reach (%s), no party at home that harms them (%zu soldiers)",
                                t.island, t.index, towers.size(), by_city_rule(towers), why, has);
                        } else {
                            log(p,
                                "skips city %u/%u: its %zu towers (%zu by no market or Kontor) over the landing "
                                "out of the fleet's reach (%s), a party would need %zu soldiers (%zu without the "
                                "walk), has %zu",
                                t.island, t.index, towers.size(), by_city_rule(towers), why, needs, cv.plain, has);
                        }
                    }
                    return false;
                }
                if (logged != m_skips_logged.end()) {
                    m_skips_logged.erase(logged);
                    log(p, "skips city %u/%u no more: %s (%zu ships)", t.island, t.index,
                        rest.empty() ? "its towers within the fleet's reach" : "a party big enough to storm them",
                        cv.ships);
                }
                convoy = cv.ships;
            }
            // Open1602 (issue 1210): as many ships as the soldiers on the island take. One ship at a
            // time landed its few soldiers beside a garrison that beat each party in turn.
            const Convoy cv =
                plan_garrison(p, t, *home, landing_ships(p),
                              {2 * (static_cast<std::int32_t>(island_of(t.island).x) + beach->first) + 1,
                               2 * (static_cast<std::int32_t>(island_of(t.island).y) + beach->second) + 1},
                              shelled);
            const std::pair<PlayerId, std::uint32_t> key{p.player, city_param(t)};
            const auto logged = std::ranges::find(m_guards_logged, key);
            if (cv.ships == 0) {
                if (cv.needs == SIZE_MAX && cv.has == 0) {
                    return false;  // no ship free
                }
                if (cv.needs <= landing_most(p) || team_enemies(m_world, p.player, t.owner)) {
                    note_war_party(p, t, cv);
                }
                if (logged == m_guards_logged.end()) {
                    m_guards_logged.push_back(key);
                    if (cv.needs == SIZE_MAX) {
                        log(p, "skips city %u/%u: no party at home beats its guards (%zu soldiers)", t.island, t.index,
                            cv.has);
                    } else {
                        log(p, "skips city %u/%u: its guards take %zu soldiers, the party has %zu", t.island, t.index,
                            cv.needs, cv.has);
                    }
                }
                return false;
            }
            if (logged != m_guards_logged.end()) {
                m_guards_logged.erase(logged);
                log(p, "skips city %u/%u no more: a party big enough for its guards (%zu ships)", t.island, t.index,
                    cv.ships);
            }
            convoy = std::max(convoy, cv.ships);
        }
    }
    return !industrialist(p) || !freight_waits(p);
}

std::uint32_t Engine::expedition_size(const AiPlayer& p, const City& port, bool include_incoming) {
    if (!port.warehouse_x || !port.warehouse_y) {
        return 0;
    }
    const WorldIsland& isl = island_of(port.island);
    const Target rally = port_rally(isl, port);
    // A recruit walks to a Spot. It belongs to the reserve on the way, but can board
    // only inside the same radius and selection window as board().
    const auto near = soldiers_near(p.player, port, 8, 16);
    std::uint32_t count = 0;
    for (const Soldier* s : near) {
        if (s->target.empty() || s->target == rally || s->target.kind == Target::Kind::Position) {
            ++count;
        }
    }
    if (include_incoming) {
        for (Soldier& s : m_world.soldiers()) {  // ai-view: eigen: own soldiers walking to the rally
            if (s.owner == p.player && s.island == port.island && !s.away() && s.target == rally &&
                std::ranges::find(near, &s) == near.end()) {
                ++count;
            }
        }
        for (const CostBuilding& b : m_world.cost_buildings()) {
            if (b.kind == CostBuilding::Kind::Castle && b.island == port.island &&
                isl.map.top(b.x, b.y).owner == p.player && isl.map.top(b.x, b.y).city == port.index) {
                for (const CastleSlot& slot : b.slots) {
                    count += slot.figure != 0 ? 1U : 0U;
                }
            }
        }
        for (const Ship* s : own_ships(p)) {
            const auto it = std::ranges::find(p.ships, s->id, &ShipNote::id);
            if (s->held || s->repairing || s->id == p.settle.ship || s->id == p.settle.plan_ship) {
                continue;
            }
            if (it == p.ships.end() || it->mission == 0 ||
                (it->mission == 2 && s->order == Target::city_of(port.island, port.index))) {
                count += soldiers_aboard(*s);
            }
        }
    }
    return count;
}

City* Engine::attack_port(AiPlayer& p) {
    City* home = home_city(p);
    if (!rivals() || home == nullptr) {
        return home;
    }
    City* best = home;
    std::size_t most = muster(p, *home).size();
    for (const City& c : m_world.cities()) {  // ai-view: eigen: own cities
        if (c.owner != p.player || c.island == best->island || !c.warehouse_x || !c.warehouse_y) {
            continue;
        }
        if (const std::size_t n = muster(p, c).size(); n > most) {
            best = city(c.island, c.index);
            most = n;
        }
    }
    return best;
}

City* Engine::port_of(AiPlayer& p, const Ship& s) {
    City* best = nullptr;
    std::int64_t best_d = 0;
    for (const City& c : m_world.cities()) {  // ai-view: eigen: own cities
        if (c.owner != p.player || !c.warehouse_x || !c.warehouse_y) {
            continue;
        }
        const WorldIsland& isl = island_of(c.island);
        const auto off = [](std::int64_t at, std::int64_t from, std::int64_t size) {
            return std::max({std::int64_t{0}, from - at, at - (from + size - 1)});
        };
        const std::int64_t d = std::max(off(s.x, isl.x, isl.map.width()), off(s.y, isl.y, isl.map.height()));
        if (best == nullptr || d < best_d) {
            best = city(c.island, c.index);
            best_d = d;
        }
    }
    return best;
}

City* Engine::staging_city(AiPlayer& p) {
    // Recruits rally at the castle city's Kontor, even if a different city is now home.
    if (p.castle_island && *p.castle_island != p.home_island && !p.castles.empty()) {
        const auto& e = p.castles.front();
        const Tile castle = tile(*p.castle_island, e.x, e.y);
        if (castle.valid() && castle.owner == p.player && castle.prod == prod::kMilitary) {
            City* port = city(*p.castle_island, castle.city);
            if (port && port->owner == p.player && port->warehouse_x && port->warehouse_y) {
                return port;
            }
        }
    }
    return home_city(p);
}

void Engine::start_attack(AiPlayer& p, const City& t, std::size_t convoy, Ship* staging) {
    if (!staging && m_world.diplomacy().relation(p.player, t.owner).peace == Treaty::Signed) {
        return;
    }
    City* home = staging ? staging_city(p) : attack_port(p);
    if (home == nullptr) {
        return;
    }
    // Open1602: an improved computer sends one attack at a time, and gathers its soldiers at the
    // Kontor for the ship to take them on board.
    if (rivals() && std::any_of(p.ships.begin(), p.ships.end(),
                                [](const ShipNote& n) { return n.mission >= 5 && n.mission <= 9; })) {
        return;
    }
    const Target ref = Target::city_of(home->island, home->index);
    Ship* ship = staging ? staging : best_armed_ship(p, ref, 1);
    if (ship == nullptr) {
        return;
    }
    // Open1602: a ship alone sails on only with more than kFewSoldiers aboard (missions(), case 5),
    // so one that takes no more never attacks alone: it boarded three, called it off and was taken
    // again seconds later, 14 times in a row for one ship (probe p6). It goes in a convoy only.
    if (!staging && rivals() && convoy <= 1 && free_berths(*ship) + soldiers_aboard(*ship) <= kFewSoldiers) {
        Ship* bigger = nullptr;
        for (Ship* o : landing_ships(p)) {
            if (bigger == nullptr && free_berths(*o) + soldiers_aboard(*o) > kFewSoldiers) {
                bigger = o;
            }
        }
        if (bigger == nullptr) {
            return;
        }
        ship = bigger;
    }
    if (staging && home->island != p.home_island) {
        log(p, "ship %u stages at castle port %u instead of home %u", ship->id, home->island, p.home_island);
    }
    log(p, "attack on city %u/%u of player %u with ship %u", t.island, t.index, t.owner, ship->id);
    if (rivals()) {
        p.strategy.attack_tries.emplace_back(city_param(t), std::max<std::uint64_t>(now_ms(), 1));
        if (attack_tries(p, t) == kAttackTries) {
            log(p, "leaves city %u/%u be after this attack unless it lands: %zu attacks without a landing", t.island,
                t.index, kAttackTries);
        }
    }
    // The party is for that one city: an attack on another city of the same target leaves it be
    // (probe p27, where one on a nearer city cleared it before any soldier was raised).
    if (rivals() && t.owner == p.strategy.war_target && p.strategy.war_party != 0 &&
        p.strategy.war_party_city == city_param(t)) {
        log(p, "war on player %u: arms no more for a party (%u soldiers lacked for city %u/%u)", t.owner,
            unsigned{p.strategy.war_party}, p.strategy.war_party_city >> 8,
            unsigned{static_cast<std::uint8_t>(p.strategy.war_party_city)});
        p.strategy.war_party = 0;
        p.strategy.war_party_city = 0;
    }
    // Open1602: a convoy, as many ships as it takes to bring a party big enough to storm towers no
    // fleet wrecks (attack_ok): each boards at home, and they land together (shell_towers).
    std::vector<Ship*> ships{ship};
    if (rivals() && convoy > 1) {
        for (Ship* o : landing_ships(p)) {
            if (ships.size() < convoy && o != ship) {
                ships.push_back(o);
                log(p, "ship %u joins the attack on city %u/%u (convoy of %zu)%s", o->id, t.island, t.index, convoy,
                    note(p, o->id).supply ? ", leaving its supply route" : "");
                if (note(p, o->id).supply) {
                    // Logged for the gate's rule 3: the run it leaves, stop by stop.
                    for (const RouteStop& stop : o->route.stops) {
                        for (const RouteEntry& e : stop.entries) {
                            if (stop.target.kind == Target::Kind::City && e.unload && e.ware != 0) {
                                log(p, "supply run of ship %u skipped for the attack: ware %u to city %u/%u", o->id,
                                    e.ware, stop.target.island, stop.target.city);
                            }
                        }
                    }
                }
            }
        }
    }
    std::uint32_t holds = 0;
    for (Ship* o : ships) {
        const auto key = staging ? (std::uint32_t{t.owner} << 24) | city_param(t) : city_param(t);
        ship_send(p, *o, ref, staging ? kMissionStage : 5, key);
        note(p, o->id).counter = 80;
        holds += free_berths(*o);
    }
    if (rivals() && home->warehouse_x && home->warehouse_y) {
        const WorldIsland& isl = island_of(home->island);
        SoldierOrder gather;
        gather.player = p.player;
        gather.target = port_rally(isl, *home);
        if (staging) {
            for (const Soldier& s : m_world.soldiers()) {
                if (gather.soldiers.size() >= std::max<std::size_t>(8, holds)) {
                    break;
                }
                if (s.owner == p.player && s.island == home->island && !s.away() &&
                    (s.target.empty() || s.target.kind == Target::Kind::Position)) {
                    gather.soldiers.push_back(s.id);
                }
            }
        } else {
            // Open1602 (issue 1210): from their posts too, but for those that stay (attack_keeps).
            const std::vector<Soldier*> all = muster(p, *home);
            const std::size_t go = std::min<std::size_t>(all.size() - attack_keeps(p, all.size()), holds);
            for (std::size_t k = 0; k < go; ++k) {
                gather.soldiers.push_back(all[k]->id);
            }
        }
        if (!gather.soldiers.empty()) {
            log(p, "gathers %zu soldiers at the Kontor for the attack on city %u/%u", gather.soldiers.size(), t.island,
                t.index);
            execute(gather);
        }
    }
}

void Engine::raid_outpost(AiPlayer& p, const City& t) {
    // A warship shells the Kontor of a tiny outpost.
    if (m_world.diplomacy().relation(p.player, t.owner).peace == Treaty::Signed || !t.warehouse_x || !t.warehouse_y) {
        return;
    }
    for (const ShipNote& n : p.ships) {
        if (n.mission == 3 && n.param == city_param(t)) {
            return;
        }
    }
    Ship* best = nullptr;
    std::uint32_t best_score = 8;
    for (Ship* s : own_ships(p)) {
        const ShipNote& n = note(p, s->id);
        if (s->id == p.settle.ship || s->held || (n.mission != 0 && !stands_by(p, *s, n)) || s->cannons == 0 ||
            (industrialist(p) &&
             (n.supply || soldiers_aboard(*s) != 0 || has_goods(*s) || !healthy(*s) || !shells_kontor(p, *s, t)))) {
            continue;
        }
        const std::uint32_t score = ship_strength(health128(*s), s->cannons);
        if (score > best_score) {
            best = s;
            best_score = score;
        }
    }
    if (best != nullptr) {
        ship_send(p, *best, Target::building(t.island, *t.warehouse_x, *t.warehouse_y), 3, city_param(t));
    }
}

void Engine::target_scan(AiPlayer& p) {
    const auto& cities = m_world.cities();
    if (cities.empty()) {
        return;
    }
    p.target_cursor = static_cast<std::uint32_t>((p.target_cursor + 1) % cities.size());
    const City& t = cities[p.target_cursor];
    const Player* o = m_world.player(t.owner);
    if (o == nullptr || t.owner == p.player || !knows_island(p, t.island)) {
        return;  // improved computers attack only cities on islands they discovered
    }
    if (appeased_by(p, t.owner)) {
        return;  // Open1602: an appeased aggressor's peace offer stands (war_plan)
    }
    // The Industrialist attacks a settler player, a human too, only in a war of its own (war_plan): not
    // for a declaration it leaves unanswered, nor while its peace offer waits. Its defence asks for none.
    if (industrialist(p) && is_settler(t.owner) && p.strategy.war_target != t.owner) {
        return;
    }
    const bool at_peace = m_world.diplomacy().relation(p.player, t.owner).peace == Treaty::Signed;
    bool ok = false;
    std::size_t convoy = 1;
    if (aggressor(p) && m_world.behaviour(*o) == FactionBehaviour::Settlers) {
        // Only a conquest sends follow-up ships, under the same rules against either role.
        ok = !at_peace && !p.strategy.raid && p.strategy.war_target == t.owner && attack_ok(p, t, convoy);
    } else if (o->role == PlayerRole::Human) {
        const City* own = nullptr;
        for (const City& c : cities) {
            if (c.owner == p.player && c.island == t.island) {
                own = &c;
            }
        }
        if (own != nullptr && island_size(t.island) < 4) {
            if (p.cities > 2 && own->inhabitants.size() > 0 && own->inhabitants[0] < 4) {
                return;
            }
            if (market_count(t) < 2 && building_count(t) < 3 && view(p).seen_soldiers_on(t.owner, t.island) == 0) {
                raid_outpost(p, t);
                return;
            }
        } else if (at_peace) {
            return;
        }
        ok = attack_ok(p, t, convoy);
    } else if (m_world.behaviour(*o) == FactionBehaviour::Natives && !at_peace) {
        ok = attack_ok(p, t, convoy);
    } else if (rivals() && o->role == PlayerRole::Computer && m_world.behaviour(*o) == FactionBehaviour::Settlers &&
               !at_peace && p.strategy.war_target == t.owner) {
        // Open1602: an improved computer attacks another computer it wages its war on, as a human;
        // after the war, while the peace is not signed yet, it leaves it alone.
        ok = attack_ok(p, t, convoy);
    }
    if (!ok) {
        if (industrialist(p) && !team_enemies(m_world, p.player, t.owner) && p.strategy.war_target == t.owner &&
            !at_peace &&
            std::ranges::none_of(p.ships, [](const ShipNote& n) { return n.mission >= 5 && n.mission <= 9; }) &&
            !freight_waits(p)) {
            // docs/industrialist.md, siege: a Kontor its ships reach, clear of towers, falls to
            // them while no party can land.
            raid_outpost(p, t);
        }
        return;
    }
    const City* target = &t;
    if (rivals() && team_enemies(m_world, p.player, t.owner)) {
        // Of an enemy team's cities the biggest it can take: one attack runs at a time, and those on
        // the outposts, each in turn, left its cities be until the game ended.
        std::vector<std::pair<std::uint32_t, const City*>> bigger;
        for (const City& c : cities) {  // ai-view: gesehen: knows_island
            if (const std::uint32_t n = building_count(c);
                c.owner == t.owner && knows_island(p, c.island) && n > building_count(t)) {
                bigger.emplace_back(n, &c);
            }
        }
        std::ranges::stable_sort(bigger, std::ranges::greater{}, &std::pair<std::uint32_t, const City*>::first);
        for (const auto& [n, c] : bigger) {
            if (std::size_t ships = 1; attack_ok(p, *c, ships)) {
                target = c;
                convoy = ships;
                break;
            }
        }
    }
    start_attack(p, *target, convoy);
}

bool Engine::pirate_raid_pays(const AiPlayer& a, std::uint16_t island, PlayerId pirates) const {
    // Open1602 (feedback 18, D1, Merlin 2026-11-30): an improved computer storms a pirates' nest on
    // an island where it has a city of its own, once the pirates have done it harm lately (their
    // damage to it, which decays, Diplomacy::add_damage) and its soldiers there are enough to storm
    // the nest's towers (storm_needs) with a quarter to spare. It trades nothing with the pirates,
    // so no trade is lost. The Industrialist leaves the nests be: it pays the pirates.
    if (industrialist(a)) {
        return false;
    }
    const City* nest = nullptr;
    bool own = false;
    for (const City& c : m_world.cities()) {  // ai-view: gesehen: cities on an island it has a city on
        own = own || (c.island == island && c.owner == a.player);
        nest = c.island == island && c.owner == pirates ? &c : nest;
    }
    const bool harmed = m_world.diplomacy().relation(a.player, pirates).damage != 0;
    if (nest == nullptr || !own || !harmed) {
        return false;
    }
    std::vector<std::pair<std::uint32_t, std::uint32_t>> party;
    std::int64_t cx = 0;
    std::int64_t cy = 0;
    for (const Soldier& u : m_world.soldiers()) {  // ai-view: eigen: its own soldiers
        if (u.owner == a.player && u.island == island && !u.away()) {
            party.emplace_back(u.figure, u.health);
            cx += u.cell_x();
            cy += u.cell_y();
        }
    }
    if (party.empty()) {
        return false;
    }
    const std::pair<std::int32_t, std::int32_t> from{static_cast<std::int32_t>(cx / std::ssize(party)),
                                                     static_cast<std::int32_t>(cy / std::ssize(party))};
    const std::vector<TowerCover> towers = towers_over_way(a, *nest, from.first, from.second);
    return raid_strong(party.size(), towers.empty() ? 0 : storm_needs(a, *nest, towers, party, from));
}

bool Engine::raid_strong(std::size_t party, std::size_t needs) noexcept {
    // Enough to storm the towers with a quarter to spare, as an attack's convoy is sized
    // (needs + needs / 4); SIZE_MAX: the party does the towers no harm.
    return needs != SIZE_MAX && party > 0 && party >= needs + needs / 4;
}

std::uint32_t Engine::island_threat(const AiPlayer& p, std::uint16_t island) const {
    std::uint32_t n = 0;
    const std::vector<PlayerId> enemies = island_enemies(p, island);
    for (const Soldier& o : m_world.soldiers()) {
        n += o.island == island && !o.away() && std::ranges::find(enemies, o.owner) != enemies.end() ? 1U : 0U;
    }
    return n;
}

std::uint32_t Engine::home_keeps(const AiPlayer& p, const City& home) const {
    // A quarter more than the enemy soldiers on home's island, plus one; none without enemies there.
    const std::uint32_t threat = island_threat(p, home.island);
    return threat != 0 ? threat + threat / 4 + 1 : 0;
}

std::size_t Engine::storm_lacking(const AiPlayer& a, const City& c, const std::vector<std::uint32_t>& ready) const {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> party;
    std::int64_t cx = 0;
    std::int64_t cy = 0;
    for (const std::uint32_t id : ready) {
        const Soldier* u = m_world.soldier(id);  // ai-view: eigen: its own soldiers
        cx += u->cell_x();
        cy += u->cell_y();
    }
    const auto n = static_cast<std::int64_t>(ready.size());
    const std::pair<std::int32_t, std::int32_t> from{static_cast<std::int32_t>(cx / n),
                                                     static_cast<std::int32_t>(cy / n)};
    const std::vector<TowerCover> towers = towers_over_way(a, c, from.first, from.second, true);
    if (towers.empty()) {
        return 0;
    }
    for (const Soldier& u : m_world.soldiers()) {  // ai-view: eigen: its own soldiers
        if (u.owner != a.player || u.island != c.island || u.away() || u.dying()) {
            continue;
        }
        // Those who fight already count too, not those on their way to the doctor.
        if (u.target.kind == Target::Kind::Building && u.target.island == c.island &&
            tile(c.island, static_cast<std::int32_t>(u.target.x), static_cast<std::int32_t>(u.target.y)).owner ==
                a.player) {
            continue;
        }
        party.emplace_back(u.figure, u.health);
    }
    const std::size_t needs = storm_needs(a, c, towers, party, from);
    if (raid_strong(party.size(), needs)) {
        return 0;
    }
    return needs == SIZE_MAX ? SIZE_MAX : needs + needs / 4 - party.size();
}

bool Engine::walks_home(const AiPlayer& a, std::uint16_t island, const std::vector<std::uint32_t>& soldiers) const {
    const WorldIsland& isl = island_of(island);
    return std::ranges::any_of(m_world.cities(), [&](const City& c) {  // ai-view: eigen: own cities
        if (c.owner != a.player || c.island != island) {
            return false;
        }
        for (const bool kontor : {false, true}) {
            const std::vector<std::uint8_t> to = walk_reach_to(a, c, kontor);
            for (const std::uint32_t id : soldiers) {
                const Soldier* s = m_world.soldier(id);  // ai-view: eigen: its own soldiers
                const std::int32_t x = s->cell_x() / 2 - static_cast<std::int32_t>(isl.x);
                const std::int32_t y = s->cell_y() / 2 - static_cast<std::int32_t>(isl.y);
                if (isl.map.contains(x, y) &&
                    to[static_cast<std::size_t>(y) * isl.map.width() + static_cast<std::size_t>(x)] != 0) {
                    return true;
                }
            }
        }
        return false;
    });
}

void Engine::arm_for_storm(AiPlayer& a, const City& c, std::size_t lacking) {
    Strategy& st = a.strategy;
    const std::uint32_t key = city_param(c);
    if (c.owner != st.war_target || lacking == SIZE_MAX ||
        (st.war_party != 0 && st.war_party_city != key && lacking >= st.war_party)) {
        return;
    }
    const auto n = static_cast<std::uint16_t>(std::min<std::size_t>(lacking, UINT16_MAX));
    if (n != st.war_party || key != st.war_party_city) {
        log(a, "war on player %u: gathers at home, %u more soldiers to storm city %u/%u by land", c.owner, unsigned{n},
            c.island, c.index);
    }
    st.war_party = n;
    st.war_party_city = n != 0 ? key : 0;
}

std::vector<PlayerId> Engine::island_enemies(const AiPlayer& a, std::uint16_t island) const {
    // Hostile humans or natives here: soldiers of theirs or a city.
    std::vector<PlayerId> enemies;
    for (std::size_t b = 0; b < m_world.players().size(); ++b) {
        const Player& pl = m_world.players()[b];
        const auto pb = static_cast<PlayerId>(b);
        // Open1602: for improved computers, another computer at war with them too.
        const bool rival_computer = rivals() && pl.role == PlayerRole::Computer && pb != a.player &&
                                    m_world.behaviour(pl) == FactionBehaviour::Settlers;
        // Open1602 (feedback 18, D1): the pirates' nest on an island it shares, where a raid pays.
        const bool nest = rivals() && !a.pirates && m_world.behaviour(pl) == FactionBehaviour::Pirates &&
                          m_world.diplomacy().relation(a.player, pb).peace != Treaty::Signed &&
                          pirate_raid_pays(a, island, pb);
        if ((pl.role != PlayerRole::Human && m_world.behaviour(pl) != FactionBehaviour::Natives && !rival_computer &&
             !nest) ||
            m_world.diplomacy().relation(a.player, pb).peace == Treaty::Signed) {
            continue;
        }
        bool present = view(a).seen_soldiers_on(pb, island) != 0;
        for (const City& c : m_world.cities()) {
            present = present || (c.owner == pb && c.island == island);
        }
        if (present) {
            enemies.push_back(pb);
        }
    }
    return enemies;
}

}  // namespace o1602::sim::ai
