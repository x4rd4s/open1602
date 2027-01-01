// SPDX-License-Identifier: GPL-3.0-or-later
//
// The computers' armies: what they and their rivals have, recruiting and guards every 6 s.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <optional>
#include <span>
#include <tuple>

#include "ai_engine.hpp"
#include "ai_view.hpp"
#include "ai_war.hpp"

#include "o1602/sim/combat.hpp"
#include "o1602/sim/mission.hpp"
#include "o1602/sim/new_game.hpp"
#include "o1602/sim/ships.hpp"

namespace o1602::sim::ai {

namespace {

/// Guard posts the original keeps per city; an improved computer keeps one for each of its markets.
constexpr std::size_t kMaxPosts = 64;

/// Open1602 (raid_towers): none for a colony with fewer people than 25 houses of pioneers.
constexpr std::uint32_t kRaidTowerPeople = 50;
/// How far past the distance the game demands from enemy soldiers a raid tower may stand, in tiles.
constexpr std::int32_t kRaidTowerBeyond = 6;

constexpr std::uint32_t kDisbandPaybackMinutes = 30;  // a soldier is disbanded only if its upkeep pays the cost back

/// The index in figure::kUnitFamilies of a unit's family, for a unit of a package that of the
/// original's unit of its kind (Kind, as its hold shows it); 0 for other figures.
std::uint32_t family_index(const assets::FigureTable* figures, std::uint32_t figure) {
    const auto v = assets::FigureTable::unit_variant(figure);
    if (!v && figures != nullptr) {
        if (const auto own = figures->unit_of(figure)) {
            if (const assets::FigureType* t = figures->get(own->family)) {
                return static_cast<std::uint32_t>(std::clamp<std::int32_t>(t->kind, 1, 4) - 1);
            }
        }
    }
    const std::uint32_t family = v ? v->family : figure;
    for (std::uint32_t i = 0; i < figure::kUnitFamilies.size(); ++i) {
        if (figure::kUnitFamilies[i] == family) {
            return i;
        }
    }
    return 0;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Armies

const Engine::Census* Engine::census() const {
    if (!m_in_tick) {
        return nullptr;
    }
    Census& c = m_census;
    if (c.valid) {
        return &c;
    }
    c.players = m_world.players().size();
    c.islands = m_world.islands().size();
    c.on_island.assign(c.players * c.islands, 0);
    c.army.assign(c.players, {});
    c.aboard.assign(c.players, {});
    c.cannons.assign(c.players, 0);
    c.own_ships.resize(c.players);
    for (auto& list : c.own_ships) {
        list.clear();
    }
    for (const Soldier& s : m_world.soldiers()) {
        if (s.owner >= c.players) {
            continue;
        }
        if (!s.away() && s.island < c.islands) {
            ++c.on_island[std::size_t{s.owner} * c.islands + s.island];
        }
        if (!s.dying()) {
            ++c.army[s.owner][family_index(m_sim.m_figures, s.figure)];
        }
    }
    const auto& ships = m_world.ships();
    for (std::size_t i = 0; i < ships.size(); ++i) {
        const Ship& s = ships[i];
        if (s.owner >= c.players) {
            continue;
        }
        for (const CargoSlot& slot : s.cargo) {
            if (is_soldier_ware(slot.ware)) {
                c.aboard[s.owner][family_index(m_sim.m_figures, unit_of_ware(slot.ware))] += units_in(slot);
            }
        }
        if (!s.sinking) {
            c.cannons[s.owner] += s.cannons;
            if (!s.trader && !s.cart()) {
                c.own_ships[s.owner].push_back(static_cast<std::uint32_t>(i));
            }
        }
    }
    c.valid = true;
    return &c;
}

std::vector<Ship*> Engine::own_ships(const AiPlayer& p) {
    std::vector<Ship*> out;
    if (const Census* c = census(); c != nullptr && p.player < c->players) {
        out.reserve(c->own_ships[p.player].size());
        for (const std::uint32_t i : c->own_ships[p.player]) {
            out.push_back(&m_world.ships()[i]);
        }
        return out;
    }
    for (Ship& s : m_world.ships()) {
        if (s.owner == p.player && !s.sinking && !s.trader && !s.cart()) {
            out.push_back(&s);
        }
    }
    return out;
}

std::array<std::uint32_t, 4> Engine::army_counts(PlayerId owner) const {
    const Census* census = this->census();
    std::array<std::uint32_t, 4> n{};
    if (census != nullptr && owner < census->players) {
        n = census->army[owner];
    } else {
        for (const Soldier& s : m_world.soldiers()) {
            if (s.owner == owner && !s.dying()) {
                ++n[family_index(m_sim.m_figures, s.figure)];
            }
        }
    }
    for (const CostBuilding& b : m_world.cost_buildings()) {
        if (b.kind != CostBuilding::Kind::Castle || b.island >= m_world.islands().size() ||
            m_world.islands()[b.island].map.top(b.x, b.y).owner != owner) {
            continue;
        }
        for (const CastleSlot& slot : b.slots) {
            if (slot.figure != 0) {
                ++n[family_index(m_sim.m_figures, slot.figure)];
            }
        }
    }
    if (census != nullptr && owner < census->players) {
        for (std::size_t i = 0; i < 4; ++i) {
            n[i] += census->aboard[owner][i];
        }
        return n;
    }
    for (const Ship& s : m_world.ships()) {
        if (s.owner != owner) {
            continue;
        }
        for (const CargoSlot& c : s.cargo) {
            if (is_soldier_ware(c.ware)) {
                n[family_index(m_sim.m_figures, unit_of_ware(c.ware))] += units_in(c);
            }
        }
    }
    return n;
}

std::array<std::uint32_t, 4> Engine::unit_weights() const {
    // Damage per second of each unit: Hitpoint / Worktime (sword 40, cavalry 51, musket 38, cannon 49).
    std::array<std::uint32_t, 4> w{};
    for (std::size_t i = 0; i < figure::kUnitFamilies.size(); ++i) {
        const assets::FigureType* t = m_sim.m_figures->get(figure::kUnitFamilies[i]);
        if (t != nullptr && t->work_time_ms != 0) {
            w[i] = static_cast<std::uint32_t>(std::uint64_t{t->combat.hit} * 1000U / (32U * t->work_time_ms));
        }
    }
    return w;
}

std::uint32_t Engine::weighted_army(PlayerId owner) const {
    const auto n = army_counts(owner);
    const auto w = unit_weights();
    std::uint32_t s = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        s += n[i] * w[i];
    }
    return s;
}

std::uint32_t Engine::army_target(const AiPlayer& p, bool whole) const {
    // A scenario can ask for a fixed strength instead: a hundred cannons' worth,
    // on every level.
    if (player(p).scenario.has(scenario_flag::kFixedArmy)) {
        return unit_weights()[3] * 100;
    }
    // 1.5 times the strongest human army, more on harder levels. Open1602: the aggressor's is the
    // strongest settler rival's of either role, by the same multipliers, while it is solvent
    // (aggressor_solvent); in debt or with a falling income it keeps the rivals' share below, so
    // that two aggressors do not outbid each other into debt.
    std::uint32_t best = 0;
    const bool scaled = !aggressor(p) || aggressor_solvent(p);
    for (std::size_t h = 0; h < m_world.players().size() && scaled; ++h) {
        const Player& pl = m_world.players()[h];  // ai-view: Regel: public role, status and faction
        if (aggressor(p) ? h == p.player || (pl.role != PlayerRole::Human && pl.role != PlayerRole::Computer) ||
                               pl.status != PlayerStatus::Playing || m_world.behaviour(pl) != FactionBehaviour::Settlers
                         : pl.role != PlayerRole::Human) {
            continue;
        }
        const auto human = static_cast<PlayerId>(h);
        // `whole` (the human's own view of itself) is the log's census comparison only.
        std::uint32_t s = whole ? seen_army(human, human) : view(p).seen_army(human);
        s += s / 2;
        best = std::max(best, s);
    }
    switch (difficulty(p.player)) {
        case 0:
            break;
        case 1:
            best += best / 4;
            break;
        case 2:
            best += best / 2;
            break;
        default:
            best *= 2;
            break;
    }
    if (!rivals()) {
        return best;
    }
    best = std::max(best, rival_army_target(p, whole));
    // Open1602 (feedback 16, K5): its war lacks soldiers at home to storm the next city's towers
    // (attack_ok): it arms for them too, a swordsman's strength each, within its budget as any unit
    // (may_add_unit). Without, its soldiers waited at the Kontor until the war ended for no progress.
    if (const std::uint32_t lacking = war_party_lacking(p); lacking != 0) {
        best = std::max(best, weighted_army(p.player) + lacking * unit_weights()[0]);
    }
    // Open1602 (feedback 19, K7): enemy soldiers inside its cities call up as many again as they
    // are strong, whatever the armies elsewhere ask for.
    if (const std::uint32_t intruders = intruder_strength(p); intruders != 0) {
        best = std::max(best, weighted_army(p.player) + intruders);
    }
    return best;
}

std::uint32_t Engine::war_party_lacking(const AiPlayer& p) const {
    const Strategy& st = p.strategy;
    if (!rivals() || st.war_party == 0 || st.war_target == kNoPlayer) {
        return 0;
    }
    const City* c =
        city(static_cast<std::uint16_t>(st.war_party_city >> 8), static_cast<std::uint8_t>(st.war_party_city));
    return c != nullptr && c->owner == st.war_target ? st.war_party : 0U;
}

std::uint32_t Engine::rival_army_target(const AiPlayer& p, bool whole) const {
    // A swordsman's strength per so many inhabitants, and a share of the strongest army of the other
    // computers, at peace or not: a peace can end, as a player knows. The share stays below the whole, so that two
    // computers arming against each other settle at their inhabitants' army instead of outbidding each other.
    const Balance& bal = m_world.balance();
    std::uint32_t own = 0;
    if (bal.ai_inhabitants_per_unit != 0) {
        own = static_cast<std::uint32_t>(std::uint64_t{unit_weights()[0]} * view(p).own_population() /
                                         bal.ai_inhabitants_per_unit);
    }
    std::uint32_t rival = 0;
    for (std::size_t i = 0; i < m_world.players().size(); ++i) {
        const auto other = static_cast<PlayerId>(i);
        const Player& pl = m_world.players()[i];
        if (other == p.player || (pl.role != PlayerRole::Computer && !(aggressor(p) && pl.role == PlayerRole::Human)) ||
            pl.status != PlayerStatus::Playing || m_world.behaviour(pl) != FactionBehaviour::Settlers) {
            continue;
        }
        rival = std::max(rival, whole ? seen_army(other, other) : view(p).seen_army(other));  // whole: log only
    }
    const std::uint32_t rival_whole = rival;
    rival = static_cast<std::uint32_t>(std::uint64_t{rival} * bal.ai_rival_army_percent / 100U);
    // The strategy: more while arming or as a conqueror; a trader keeps less of the rivals' share,
    // never less than its inhabitants' army.
    const std::uint32_t pct = army_percent(p);
    own = static_cast<std::uint32_t>(std::uint64_t{own} * std::max<std::uint32_t>(pct, 100) / 100U);
    // Never beyond the rival's whole army, so that two computers do not outbid each other.
    rival = std::min(static_cast<std::uint32_t>(std::uint64_t{rival} * pct / 100U), std::max(rival_whole, rival));
    return std::max(own, rival);
}

bool Engine::trained_in(const CostBuilding& b, PlayerId owner, std::uint16_t island) const {
    return b.kind == CostBuilding::Kind::Castle && b.island == island &&
           island < m_world.islands().size() &&  // ai-view: Regel: the map's frame (the number of islands)
           island_of(island).map.top(b.x, b.y).owner == owner &&
           std::ranges::any_of(b.slots, [](const CastleSlot& k) { return k.figure != 0 && !k.training; });
}

bool Engine::castle_ready(PlayerId owner, std::uint16_t island) const {
    return std::ranges::any_of(m_world.cost_buildings(),
                               [&](const CostBuilding& b) { return trained_in(b, owner, island); });
}

bool Engine::in_city_of(PlayerId owner, const Soldier& s) const {
    if (s.island >= m_world.islands().size()) {  // ai-view: Regel: the map's frame (the number of islands)
        return false;
    }
    const WorldIsland& isl = island_of(s.island);
    const std::int32_t x = s.cell_x() / 2 - static_cast<std::int32_t>(isl.x);
    const std::int32_t y = s.cell_y() / 2 - static_cast<std::int32_t>(isl.y);
    if (!isl.map.contains(x, y)) {
        return false;
    }
    const std::uint8_t c = isl.map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).city;
    const City* here = c != MapCell::kNoCity ? city(s.island, c) : nullptr;
    return here != nullptr && here->owner == owner;
}

std::uint32_t Engine::intruder_strength(const AiPlayer& p) const {
    if (!rivals()) {
        return 0;
    }
    const auto w = unit_weights();
    std::uint32_t sum = 0;
    for (const Soldier& o : m_world.soldiers()) {  // ai-view: gesehen: soldiers inside its own cities are in its sight
        if (o.owner != p.player && !o.away() && !o.dying() && m_world.diplomacy().hostile(p.player, o.owner) &&
            in_city_of(p.player, o)) {
            sum += w[family_index(m_sim.m_figures, o.figure)];
        }
    }
    return sum;
}

bool Engine::stronger(const AiPlayer& p, PlayerId b) const {
    // The original compares the armies and the cannons of the fleets. The original takes b's fleet
    // on both sides, so only the armies count (S-102).
    const View v = view(p);
    return v.strength(p.player) >= v.strength(b);
}

bool Engine::sees_all(PlayerId viewer) const {
    return !rivals() || difficulty(viewer) + 1 >= NewGameOptions::kDifficulties;
}

std::uint32_t Engine::seen_army(PlayerId viewer, PlayerId owner) const {
    if (viewer == owner || sees_all(viewer)) {
        return weighted_army(owner);
    }
    // A human sees the soldiers on every island it knows (discovered, explored or with a city of its
    // own: knows_island), and nothing of the others.
    std::vector<bool> known(m_world.islands().size());
    for (std::size_t i = 0; i < known.size(); ++i) {
        known[i] = island_of(static_cast<std::uint16_t>(i)).discovered_by(viewer) ||
                   island_of(static_cast<std::uint16_t>(i)).explored_by(viewer);
    }
    for (const City& c : m_world.cities()) {  // ai-view: eigen: the viewer's own cities
        if (c.owner == viewer && c.island < known.size()) {
            known[c.island] = true;
        }
    }
    const auto w = unit_weights();
    std::uint32_t s = 0;
    std::uint32_t flagged = 0;  // for the log: on discovered islands only, as before P1.5b
    for (const Soldier& u : m_world.soldiers()) {
        if (u.owner == owner && !u.away() && u.island < known.size() && known[u.island]) {
            const std::uint32_t k = w[family_index(m_sim.m_figures, u.figure)];
            s += k;
            flagged += island_of(u.island).discovered_by(viewer) ? k : 0U;
        }
    }
    if (logging() && flagged != s) {
        for (const AiPlayer& a : m_state.players) {
            if (a.player == viewer) {
                log(a, "seen army: player %u %u (discovered islands only %u)", unsigned{owner}, s, flagged);
            }
        }
    }
    return s;
}

bool Engine::warship(std::uint32_t figure) const {
    for (std::size_t type = 0; type < figure::kShips.size(); ++type) {
        if (figure::kShips[type] == figure) {
            return figure::warship_type(type);
        }
    }
    for (const auto& [number, type] : m_sim.m_figures->package_ships()) {
        if (number == figure) {
            return figure::warship_type(type);
        }
    }
    return false;
}

std::uint32_t Engine::seen_cannons(PlayerId viewer, PlayerId owner) const {
    const bool all = viewer == owner || sees_all(viewer);
    if (const Census* c = census(); all && c != nullptr && owner < c->players) {
        return c->cannons[owner];
    }
    // Ships are drawn everywhere, so a human sees every ship and its type, but not its cannons.
    // Open1602: merchant ships carry cannons too; the computer counts its own, so it guesses those of
    // others as well, each class by its own ships of that class (they are armed very differently).
    std::uint32_t war_mounted = 0;
    std::uint32_t war_most = 0;
    std::uint32_t merchant_mounted = 0;
    std::uint32_t merchant_most = 0;
    if (!all) {
        own_cannons(viewer, true, war_mounted, war_most);
        own_cannons(viewer, false, merchant_mounted, merchant_most);
    }
    std::uint32_t n = 0;
    for (const Ship& s : m_world.ships()) {
        if (s.owner != owner || s.sinking) {
            continue;
        }
        if (all) {
            n += s.cannons;
        } else if (const assets::FigureType* t = armable(s)) {
            const bool war = warship(s.figure);
            n += guessed_cannons(s, *t, war ? war_mounted : merchant_mounted, war ? war_most : merchant_most);
        }
    }
    return n;
}

const assets::FigureType* Engine::armable(const Ship& s) const {
    const assets::FigureType* t = s.cart() ? nullptr : ship_type(s);
    return t != nullptr && t->ship.max_cannons != 0 ? t : nullptr;
}

void Engine::own_cannons(PlayerId player, bool warships, std::uint32_t& mounted, std::uint32_t& most) const {
    mounted = 0;
    most = 0;
    for (const Ship& s : m_world.ships()) {
        if (s.owner != player || s.sinking || warship(s.figure) != warships) {
            continue;
        }
        if (const assets::FigureType* t = armable(s)) {
            mounted += std::min<std::uint32_t>(s.cannons, t->ship.max_cannons);
            most += t->ship.max_cannons;
        }
    }
}

std::uint32_t Engine::guessed_cannons(const Ship& s, const assets::FigureType& t, std::uint32_t mounted,
                                      std::uint32_t most) const {
    const std::uint32_t max = t.ship.max_cannons;
    // As its own ships of the class carry: a player who arms his ships half expects the same of
    // others. Without ships of the class of its own it knows no better than the type's maximum.
    // Rounded to the nearest cannon: cut down, every small ship lost up to one at every look.
    std::uint32_t guess = most == 0 ? max : (max * mounted + most / 2) / most;
    const auto seen = std::ranges::find(m_state.sightings, s.id, &Sighting::ship);
    if (seen != m_state.sightings.end()) {
        if (seen->unarmed) {
            return 0;
        }
        guess = std::max<std::uint32_t>(guess, seen->armed);
    }
    return std::min(guess, max);
}

void Engine::watch_fights() {
    // Open1602 (G5/B): what a fight at sea shows of a ship's cannons, a warship's or a merchant
    // ship's. A ship without cannons never fires, and a hit's damage tells the step of cannon_factor
    // it fired with. A ship shot at within its own range that stands, has no order and no white flag
    // fires back if it has cannons: if it has not after a reload (its type's Worktime), it has none.
    std::vector<Sighting>& seen = m_state.sightings;
    const auto record = [&](std::uint32_t id) -> Sighting& {
        const auto it = std::ranges::find(seen, id, &Sighting::ship);
        if (it != seen.end()) {
            return *it;
        }
        seen.push_back(Sighting{id});
        return seen.back();
    };
    const std::uint64_t now = now_ms();
    for (const PendingHit& h : m_world.pending_hits()) {
        const Ship* from = h.shooter.kind == Target::Kind::Ship ? m_world.ship(h.shooter.ship) : nullptr;
        if (const assets::FigureType* t = from != nullptr ? armable(*from) : nullptr;
            t != nullptr && t->combat.hit != 0) {
            const std::uint32_t step = h.damage / t->combat.hit;
            std::uint8_t fewest = 1;
            while (fewest < t->ship.max_cannons && Combat::cannon_factor(fewest) < step) {
                ++fewest;
            }
            Sighting& r = record(from->id);
            r.armed = std::max(r.armed, fewest);
            r.unarmed = false;
            r.challenged_ms = 0;
        }
        const Ship* at = h.target.kind == Target::Kind::Ship ? m_world.ship(h.target.ship) : nullptr;
        const assets::FigureType* t = at != nullptr ? armable(*at) : nullptr;
        if (t == nullptr || at->sinking || at->held || ship_moving(*at) || !at->target.empty() ||
            h.attacker == at->owner || !m_world.diplomacy().hostile(at->owner, h.attacker)) {
            continue;
        }
        // The shooter within its own reach (Shotradius in 1/8 tile).
        const std::int64_t reach = std::int64_t{t->combat.range8} * kEighth;
        if (std::max(std::abs(std::int64_t{h.from_x} - at->pos_x), std::abs(std::int64_t{h.from_y} - at->pos_y)) >
            reach) {
            continue;
        }
        Sighting& r = record(at->id);
        if (r.armed == 0 && !r.unarmed && r.challenged_ms == 0) {
            r.challenged_ms = now;
        }
    }
    for (Sighting& r : seen) {
        const Ship* s = m_world.ship(r.ship);
        if (s == nullptr || r.challenged_ms == 0) {
            continue;
        }
        const assets::FigureType* t = ship_type(*s);
        if (t == nullptr || s->held || ship_moving(*s) || !s->target.empty()) {
            r.challenged_ms = 0;  // it was kept from firing: nothing learnt
        } else if (t->work_time_ms != 0 && now - r.challenged_ms >= t->work_time_ms) {
            r.unarmed = true;
            r.challenged_ms = 0;
        }
    }
    // A ship gone, or at a Kontor, its owner's or another's, where it can load cannons: seen anew.
    // Cannons already in its holds it can mount anywhere, unseen by a player as well, until it fires.
    std::erase_if(seen, [&](const Sighting& r) {
        const Ship* s = m_world.ship(r.ship);
        if (s == nullptr || s->sinking) {
            return true;
        }
        return !ship_moving(*s) &&
               std::ranges::any_of(m_world.cities(), [&](const City& c) { return ship_at_city(*s, c); });
    });
}

std::uint32_t Engine::soldiers_on_island(PlayerId owner, std::uint16_t island) const {
    if (const Census* c = census(); c != nullptr && owner < c->players && island < c->islands) {
        return c->on_island[std::size_t{owner} * c->islands + island];
    }
    std::uint32_t n = 0;
    for (const Soldier& s : m_world.soldiers()) {
        n += s.owner == owner && s.island == island && !s.away() ? 1U : 0U;
    }
    return n;
}

std::vector<Soldier*> Engine::soldiers_near(PlayerId owner, const City& c, std::int32_t range, std::size_t max) {
    std::vector<Soldier*> out;
    if (!c.warehouse_x || !c.warehouse_y) {
        return out;
    }
    const WorldIsland& isl = island_of(c.island);
    const std::int32_t kx = static_cast<std::int32_t>(isl.x) + *c.warehouse_x;
    const std::int32_t ky = static_cast<std::int32_t>(isl.y) + *c.warehouse_y;
    for (Soldier& s : m_world.soldiers()) {
        if (out.size() >= max) {
            break;
        }
        if (s.owner != owner || s.island != c.island || s.away()) {
            continue;
        }
        if (sea_distance(s.pos_x / kPosUnit - kx, s.pos_y / kPosUnit - ky) <= range) {
            out.push_back(&s);
        }
    }
    return out;
}

std::uint32_t Engine::soldiers_aboard(const Ship& s) const {
    std::uint32_t n = 0;
    for (const CargoSlot& c : s.cargo) {
        n += units_in(c);
    }
    return n;
}

std::uint32_t Engine::free_holds(const Ship& s) const {
    std::uint32_t n = 0;
    for (const CargoSlot& c : std::span<const CargoSlot>(s.cargo.data(), usable_holds(s, *m_sim.m_figures))) {
        n += c.ware == 0 ? 1U : 0U;
    }
    return n;
}

std::uint32_t Engine::free_berths(const Ship& s) const {
    return static_cast<std::uint32_t>(sim::free_berths(s, *m_sim.m_figures));
}

std::vector<std::uint32_t> Engine::fitting(const Ship& s, std::vector<std::uint32_t> soldiers, std::size_t max) const {
    return fit_aboard(m_world, s, std::move(soldiers), max, *m_sim.m_figures);
}

// ---------------------------------------------------------------------------------------------
// Recruiting and guards (every 6 s)

std::vector<const CostBuilding*> Engine::castles_in(const City& c) const {
    std::vector<const CostBuilding*> out;
    const IslandMap& map = island_of(c.island).map;
    for (const CostBuilding& b : m_world.cost_buildings()) {
        if (b.kind == CostBuilding::Kind::Castle && b.island == c.island && map.top(b.x, b.y).owner == c.owner &&
            map.top(b.x, b.y).city == c.index) {
            out.push_back(&b);
        }
    }
    return out;
}

/// Whether `c` has cannons for a unit beyond those it keeps for its towers and ships.
static bool cannons_to_spare(const City& c) {
    return c.stock(ware::kCannons) > 127;
}

bool Engine::arms_in_stock(const City& c, std::uint32_t family) const {
    const assets::FigureType* t = m_sim.m_figures != nullptr ? m_sim.m_figures->get(family) : nullptr;
    return t != nullptr && c.stock(t->combat.weapon_ware) >= t->combat.weapon_amount &&
           (family != figure::kUnitFamilies[3] || cannons_to_spare(c));
}

bool Engine::front_recruits(const AiPlayer& p, const City& c) const {
    if (!island_enemies(p, c.island).empty()) {
        return false;
    }
    return std::ranges::any_of(m_world.cities(), [&](const City& o) {  // ai-view: eigen: own cities
        return o.owner == p.player && o.island != c.island &&
               std::ranges::any_of(figure::kUnitFamilies, [&](std::uint32_t f) { return arms_in_stock(o, f); }) &&
               std::ranges::any_of(castles_in(o), [](const CostBuilding* b) { return b->slots.empty(); }) &&
               !island_enemies(p, o.island).empty();
    });
}

bool Engine::queue_unit(AiPlayer& p, const CostBuilding& castle, std::uint32_t family) {
    // Swordsmen and cavalry one at a time per castle, the others may stack.
    // Open1602: a soldier of a package of the same kind is trained as often as the original's
    // (docs/modding/own-figures.md#soldiers); the original's computers know only theirs.
    if (!classic() && m_sim.m_figures != nullptr) {
        const std::uint32_t kind = family_index(m_sim.m_figures, family);
        std::vector<std::uint32_t> choice;
        for (const std::uint32_t f : m_sim.m_figures->unit_families()) {
            if (family_index(m_sim.m_figures, f) == kind) {
                choice.push_back(f);
            }
        }
        if (choice.size() > 1) {
            family = choice[rng().next() % choice.size()];
        }
    }
    const std::uint32_t t = family_index(m_sim.m_figures, family);
    for (const CastleSlot& slot : castle.slots) {
        if (slot.figure != 0 && family_index(m_sim.m_figures, slot.figure) == t && t < 2) {
            return false;
        }
    }
    CastleOrder order;
    order.player = p.player;
    order.island = castle.island;
    order.x = castle.x;
    order.y = castle.y;
    order.op = CastleOrder::Op::Recruit;
    order.figure = static_cast<std::uint16_t>(family);
    return execute(order).accepted;
}

bool Engine::guard_post(AiPlayer& p, City& c, CityPlan& r, std::int32_t& x, std::int32_t& y, bool& at_yard) {
    // The markets of the city in turn, then the own shipyard.
    const auto market_at = [&](std::int32_t mx, std::int32_t my) {
        const Tile t = tile(c.island, mx, my);
        return t.valid() && t.city == c.index && t.prod == prod::kMarket && !t.type->destroyed;
    };
    // The original fills the list once per plan (until the hourly re-init). Open1602 fills it again
    // when the survey counts more markets than it holds or the next post is no market any more
    // (GB-4), so new markets get guards and soldiers stop going to a burnt one. The original's
    // computers keep their list.
    const std::size_t max_posts = classic() ? kMaxPosts : std::numeric_limits<std::size_t>::max();
    const std::size_t markets = std::min<std::size_t>(r.slots[kSlotMarket].count, max_posts);
    const bool stale =
        !classic() && (r.posts.size() < markets || (r.post_cursor < r.posts.size() &&
                                                    !market_at(r.posts[r.post_cursor].x, r.posts[r.post_cursor].y)));
    if (r.posts.empty() || stale) {
        r.posts.clear();
        const IslandMap& map = island_of(c.island).map;
        for (const Production& pr : productions_on(c.island)) {
            if (!map.contains(pr.x, pr.y)) {
                continue;
            }
            if (market_at(pr.x, pr.y) && r.posts.size() < max_posts) {
                r.posts.push_back(GuardPost{pr.x, pr.y});
            }
        }
        r.post_cursor = 0;
    }
    at_yard = false;
    if (r.post_cursor < r.posts.size()) {
        x = r.posts[r.post_cursor].x;
        y = r.posts[r.post_cursor].y;
        ++r.post_cursor;
        return true;
    }
    r.post_cursor = 0;
    if (p.yard_valid && p.yard_island == c.island && r.slots[kSlotShipyard].count != 0) {
        x = p.yard_x;
        y = p.yard_y;
        at_yard = true;
        return true;
    }
    if (!r.posts.empty()) {
        x = r.posts[0].x;
        y = r.posts[0].y;
        r.post_cursor = 1;
        return true;
    }
    return false;
}

bool Engine::guard_takes(const Soldier& s, const Target& post) const {
    // Not one in a building or already on the way to the post. Open1602: nor, for an improved
    // computer, one on its way aboard a ship (board()): the guard sent it back to the post every
    // few seconds, so attack ships sailed without soldiers.
    return s.target.kind != Target::Kind::Building && !(s.target == post) &&
           !(rivals() && s.target.kind == Target::Kind::Ship);
}

void Engine::guard(AiPlayer& p, City& c, std::int32_t x, std::int32_t y, std::uint32_t n, bool castle_island) {
    // Soldiers beyond the reserve at the Kontor go to the post, but not while an attack boards there.
    if (rivals() && std::ranges::any_of(p.ships, [](const ShipNote& ship) { return ship.mission == 5; })) {
        return;
    }
    std::vector<Soldier*> near = soldiers_near(p.player, c, 8, 16);
    // A home port without a castle otherwise sends the entire boarding party to a guard post.
    const bool boarding =
        !castle_island && aggressor(p) && c.owner == p.player &&
        std::ranges::any_of(p.ships, [](const ShipNote& ship) { return ship.mission == kMissionStage; }) &&
        staging_city(p) == &c;
    const std::size_t reserve = castle_island ? 8 : boarding ? kExpedition : 0;
    if (near.size() <= reserve) {
        return;
    }
    const WorldIsland& isl = island_of(c.island);
    const Target post =
        Target::spot(2 * (isl.x + static_cast<std::uint32_t>(x)) + 1, 2 * (isl.y + static_cast<std::uint32_t>(y)) + 1);
    std::uint32_t here = 0;
    for (const Soldier& s : m_world.soldiers()) {
        here += s.owner == p.player && s.target == post ? 1U : 0U;
    }
    const auto spare = static_cast<std::uint32_t>(near.size() - reserve);
    const std::uint32_t wanted = n < 2 ? spare + here : soldiers_on_island(p.player, c.island) / n + 1;
    if (here >= wanted) {
        return;
    }
    SoldierOrder order;
    order.player = p.player;
    order.target = post;
    for (std::size_t i = reserve; i < near.size(); ++i) {
        if (guard_takes(*near[i], post)) {
            order.soldiers.push_back(near[i]->id);
        }
    }
    if (!order.soldiers.empty()) {
        execute(order);
    }
}

bool Engine::market_tower(AiPlayer& p, City& c, std::int32_t mx, std::int32_t my) {
    // One stone tower beside each market, on a wall or the beach if there is one.
    const Tile m = tile(c.island, mx, my);
    const assets::BuildingType* tower = by_id(id::kStoneTower);
    if (!m.valid() || tower == nullptr) {
        return false;
    }
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    rotated_size(*m.type,
                 island_of(c.island).map.top(static_cast<std::uint32_t>(mx), static_cast<std::uint32_t>(my)).rotation,
                 w, h);
    std::int32_t best = 0;
    std::int32_t bx = 0;
    std::int32_t by = 0;
    bool towers = false;
    rings(p, RingFilter::Own, mx, my, mx + static_cast<std::int32_t>(w) - 1, my + static_cast<std::int32_t>(h) - 1, 2,
          [&](const Tile& t, std::int32_t x, std::int32_t y, std::int32_t d) {
              if (t.prod == prod::kTower) {
                  towers = true;
              }
              std::int32_t score = 0;
              if (t.kind == kind::kWall || t.kind == kind::kWallBeach || t.kind == kind::kBeach ||
                  t.kind == kind::kBeachOuter || t.kind == kind::kBeachInner || t.kind == kind::kBeachVariant ||
                  t.kind == kind::kBeachRuin) {
                  score = 500;
              } else if (t.kind == kind::kRuin || t.ware == ware::kGrass || t.ware == ware::kTree) {
                  score = (2 - d) * 50;
              }
              if (t.prod == prod::kShipyard && d == 0) {
                  best = 0;
              }
              if (score > best && can_place(p, *tower, x, y, 1, 1)) {
                  best = score;
                  bx = x;
                  by = y;
              }
          });
    if (towers || best <= 0) {
        return false;
    }
    return build(p, {BuildItem{tower->id, bx, by, 0, 0}}, false) != 0;
}

void Engine::unload_cannons(AiPlayer& p, City& c, std::uint32_t want, std::uint8_t leave) {
    const std::uint8_t cannons = m_buildings.materials().cannons;
    for (Ship* s : own_ships(p)) {
        if (s->sinking || ship_moving(*s) || !ship_at_city(*s, c)) {
            continue;
        }
        const std::uint32_t before = s->cannons;
        while (c.stock(cannons) < want && s->cannons > leave && c.free_space(cannons) >= kTon) {
            c.ensure_ware(cannons);
            --s->cannons;
            c.goods[cannons] += kTon;
            c.book(cannons, GoodsFlow::Returned, kTon);
        }
        if (s->cannons != before) {
            log(p, "ship %u leaves %u cannons at city %u/%u for a tower (keeps %u)", s->id, before - s->cannons,
                unsigned{c.island}, unsigned{c.index}, unsigned{s->cannons});
        }
    }
}

void Engine::raid_towers(AiPlayer& p) {
    // Two to four soldiers razed cities that had none (docs/industrialist.md). A player
    // keeps no army for that: a stone tower stands at once, near the soldiers, with buildings between, and
    // trees around it that infantry must cut under its fire. Its cannons come from the trade ship.
    const assets::BuildingType* tower = by_id(id::kStoneTower);
    if (!rivals() || p.pirates || tower == nullptr || !unlocked(p, *tower) ||
        (m_world.game_settings().flags & World::GameSettings::kNoMilitary) != 0) {
        return;
    }
    const auto& m = m_buildings.materials();
    const auto& cost = tower->build_cost;
    // The game refuses a tower with an enemy soldier within its range and kTowerGraceTiles
    // (OriginalBugs::towers_near_enemies), so it stands just beyond, inside the city the soldiers walk into.
    const std::int32_t reach = std::int32_t{tower->radius} + kTowerGraceTiles + kRaidTowerBeyond;
    for (const City& own : m_world.cities()) {
        // The Industrialist tries to save every settlement, its outposts without people too.
        if (own.owner != p.player || (population(own) < kRaidTowerPeople && !industrialist(p))) {
            continue;
        }
        City& c = *m_world.city(own.island, own.index);  // ai-view: eigen: unload cannons at the own city above
        const std::vector<PlayerId> enemies = island_enemies(p, c.island);
        const Soldier* raider = nullptr;
        bool infantry = true;                          // swordsmen and cavalry: they must reach the tower
        for (const Soldier& s : m_world.soldiers()) {  // ai-view: gesehen: enemy soldiers inside its own city
            if (s.island == c.island && !s.away() && !s.dying() &&
                std::ranges::find(enemies, s.owner) != enemies.end() && in_city_of(p.player, s)) {
                raider = raider == nullptr ? &s : raider;
                infantry = infantry && family_index(m_sim.m_figures, s.figure) < 2;
            }
        }
        // One tower's cannons ahead of a raid, while the ship keeps as many for the pirates.
        unload_cannons(p, c, cost.cannons * (raider != nullptr ? std::uint32_t{kRaidTowers} : 1U),
                       raider != nullptr ? std::uint8_t{0} : static_cast<std::uint8_t>(cost.cannons / kTon));
        if (raider == nullptr) {
            continue;
        }
        const WorldIsland& isl = island_of(c.island);
        const std::int32_t rx = raider->cell_x() / 2 - static_cast<std::int32_t>(isl.x);
        const std::int32_t ry = raider->cell_y() / 2 - static_cast<std::int32_t>(isl.y);
        const auto near = std::ranges::count_if(m_world.towers(), [&](const Tower& t) {  // ai-view: eigen: own towers
            return t.owner == p.player && t.island == c.island &&
                   std::max(std::abs(std::int32_t{t.x} - rx), std::abs(std::int32_t{t.y} - ry)) <= reach;
        });
        // The gold in hand, not the building budget: the city is lost without it.
        if (std::cmp_greater_equal(near, kRaidTowers) || player(p).money < std::int64_t{cost.money} ||
            c.stock(m.cannons) < cost.cannons || c.stock(m.bricks) < cost.bricks || c.stock(m.tools) < cost.tools ||
            c.stock(m.wood) < cost.wood) {
            continue;
        }
        const auto saved = std::tuple{p.has_city, p.island, p.city};
        std::tie(p.has_city, p.island, p.city) = std::tuple{true, c.island, c.index};
        // ponytail: closed neighbour tiles stand in for the line of fire; trace it per soldier if
        // musketeers still shoot the towers down.
        const auto closed = [&](std::int32_t x, std::int32_t y) {
            const Tile t = tile(c.island, x, y);
            return !t.valid() || t.type->blocks_shots;
        };
        std::int32_t best = -1;
        std::int32_t bx = 0;
        std::int32_t by = 0;
        rings(p, RingFilter::Own, rx, ry, rx, ry, reach,
              [&](const Tile&, std::int32_t x, std::int32_t y, std::int32_t d) {
                  if (d < 2) {
                      return;  // out of the first blow's reach
                  }
                  // The nearest first; what stands around it decides between sites about as near.
                  std::int32_t score = 4 * (reach - d);
                  for (std::int32_t dy = -1; dy <= 1; ++dy) {
                      for (std::int32_t dx = -1; dx <= 1; ++dx) {
                          // Twice for the side the soldiers stand on.
                          const bool facing = dx * (rx - x) + dy * (ry - y) > 0;
                          score += (dx != 0 || dy != 0) && closed(x + dx, y + dy) ? (facing ? 2 : 1) : 0;
                      }
                  }
                  if (score > best && can_place(p, *tower, x, y, 1, 1)) {
                      best = score;
                      bx = x;
                      by = y;
                  }
              });
        if (best >= 0 && build(p, {BuildItem{tower->id, bx, by, 0, 0}}, false) != 0) {
            std::size_t trees = 0;
            const assets::BuildingType* tree =
                by_id(isl.header.climate == 0 ? id::kNorthForestFirst : id::island_shape::kForestSouth.front() - 1);
            for (std::int32_t k = 0; infantry && tree != nullptr && k < 9; ++k) {
                const std::int32_t x = bx + k % 3 - 1;
                const std::int32_t y = by + k / 3 - 1;
                const Tile t = tile(c.island, x, y);
                if (t.valid() && (t.kind == kind::kGround || t.kind == kind::kRuin) &&
                    can_place(p, *tree, x, y, 1, 1)) {
                    trees += build(p, {BuildItem{tree->id, x, y, 0, 0}}, false);
                }
            }
            log(p, "raid tower at %d,%d in city %u/%u against soldiers at %d,%d (score %d, %zu trees)", bx, by,
                unsigned{c.island}, unsigned{c.index}, rx, ry, best, trees);
        }
        std::tie(p.has_city, p.island, p.city) = saved;
    }
}

bool Engine::army_excess(const AiPlayer& p) const {
    // docs/industrialist.md: the Industrialist keeps no war's army in peace. What
    // it keeps is what it would raise again (army_target), with a quarter to spare as the rivals'
    // armies it is counted from move.
    if (!industrialist(p) || p.strategy.war_target != kNoPlayer || p.strategy.war_arming || intruder_strength(p) != 0) {
        return false;
    }
    const auto& players = m_world.players();  // ai-view: Regel: public role, status and faction
    for (std::size_t i = 0; i < players.size(); ++i) {
        const Player& pl = players[i];
        if (i != p.player && pl.status == PlayerStatus::Playing &&
            m_world.behaviour(pl) == FactionBehaviour::Settlers &&
            m_world.diplomacy().relation(p.player, static_cast<PlayerId>(i)).peace != Treaty::Signed) {
            return false;
        }
    }
    const std::uint32_t target = army_target(p);
    return weighted_army(p.player) > target + target / 4 + std::ranges::max(unit_weights());
}

void Engine::recruit(AiPlayer& p) {
    // One own city per call.
    const auto& cities = m_world.cities();
    if (cities.empty()) {
        return;
    }
    // Open1602: an improved computer deep in debt with its gold still falling disbands a soldier
    // every few seconds, as a player cuts the army's upkeep, down to half its inhabitants' army;
    // not while a war or a threat is worth the debt. Without a war of its own it does so before the
    // gold is gone, while the army costs more than its budget and the gold falls with its trade
    // counted: a threat that lasts would else eat it all (docs/industrialist.md); not
    // with enemy soldiers inside its cities. A scenario's fixed army (army_target) stays whole; it
    // only adds nothing while in debt.
    const std::int32_t upkeep = rivals() ? military_cost(p) : 0;
    const std::int32_t budget = upkeep != 0 ? army_budget(p) : 0;
    // Open1602 (issue 1210): also with an army beyond its budget and gold gone within the half hour a
    // soldier's disbanding pays back. Attacks that no longer throw soldiers away left armies that ran
    // it into debt, and then nearly all of them went at once.
    const std::int32_t net = rivals() ? net_income(p) : 0;
    const bool falling = net < 0;
    const bool in_debt = falling && player(p).money < -1000 && !war_economy(p);
    const bool before_debt =
        falling && !in_debt && upkeep > budget && !war_economy(p) &&
        player(p).money + (std::int64_t{net} + trade_balance(player(p))) * kDisbandPaybackMinutes < 0;
    // A threat is worth a small debt, not one beyond it (short_of_gold).
    const bool lends = player(p).money < 0 && !short_of_gold(p);
    const bool over_budget = falling && !lends && !p.pirates && p.strategy.war_target == kNoPlayer && upkeep > budget &&
                             earned_income(p) < 0 && intruder_strength(p) == 0;
    const bool excess = !in_debt && !before_debt && !over_budget && army_excess(p);
    if (in_debt || before_debt || over_budget || excess) {
        const auto counts = army_counts(p.player);
        const std::uint32_t units = counts[0] + counts[1] + counts[2] + counts[3];
        const Balance& bal = m_world.balance();
        const std::uint32_t keep =
            bal.ai_inhabitants_per_unit != 0 ? view(p).own_population() / bal.ai_inhabitants_per_unit / 2 : 0;
        // Disbanding costs gold (the third value of the Soldat: line): only a soldier whose upkeep
        // pays that back within half an hour goes; one that costs nothing to keep stays.
        const assets::FigureTable* f = m_sim.figures();
        const auto pays_back = [&](const Soldier& s) {
            const assets::FigureType* type = f != nullptr ? f->get(s.figure) : nullptr;
            if (type == nullptr) {
                return false;
            }
            const std::uint32_t keep_cost = f->unit_upkeep(type->kind);
            return keep_cost != 0 && keep_cost * kDisbandPaybackMinutes >= f->unit_cost(type->kind);
        };
        // An army too large for peace shrinks where most of it stands, not at an outpost's only guard.
        std::uint32_t most_on_island = 0;
        for (std::size_t i = 0; excess && i < m_world.islands().size(); ++i) {  // ai-view: Regel: the map's frame
            most_on_island = std::max(most_on_island, soldiers_on_island(p.player, static_cast<std::uint16_t>(i)));
        }
        if (units > keep && !player(p).scenario.has(scenario_flag::kFixedArmy)) {
            for (const Soldier& s : m_world.soldiers()) {
                if (s.owner == p.player && !s.away() && !s.dying() && pays_back(s) &&
                    (!excess || soldiers_on_island(p.player, s.island) == most_on_island)) {
                    SoldierCommand cmd;
                    cmd.player = p.player;
                    cmd.soldier = s.id;
                    cmd.op = SoldierCommand::Op::Disband;
                    execute(cmd);
                    log(p, "disbands a soldier %s (%u left, gold %d, upkeep %d of %d)",
                        in_debt       ? "in debt"
                        : before_debt ? "before its debt"
                        : over_budget ? "over budget"
                                      : "after the war",
                        units - 1, player(p).money, upkeep, budget);
                    return;
                }
            }
        }
        if (in_debt || before_debt) {
            return;
        }
    }
    City* c = nullptr;
    for (std::size_t n = 0; n < cities.size(); ++n) {
        p.recruit_cursor = static_cast<std::uint32_t>((p.recruit_cursor + 1) % cities.size());
        if (cities[p.recruit_cursor].owner == p.player) {
            c = city(cities[p.recruit_cursor].island, cities[p.recruit_cursor].index);
            break;
        }
    }
    if (c == nullptr) {
        return;
    }
    CityPlan& r = plan_of(p, c->island, c->index);
    std::int32_t px = 0;
    std::int32_t py = 0;
    bool at_yard = false;
    // Open1602 (#1047): every castle of an improved computer recruits, whatever island it is on; the
    // original's know those of one island only (AiPlayer::castles).
    const std::vector<const CostBuilding*> castles = rivals() ? castles_in(*c) : std::vector<const CostBuilding*>{};
    const bool post = guard_post(p, *c, r, px, py, at_yard);
    if (!post && castles.empty()) {
        return;
    }
    const std::uint32_t army = m_sim.military().army_size(p.player);
    const std::uint32_t pop = view(p).own_population();
    const std::uint32_t cap = m_sim.rules().max_army;
    // Castles that still stand.
    std::erase_if(p.castles, [&](const CastleEntry& e) {
        const Tile t = tile(p.castle_island.value_or(0), e.x, e.y);
        return !t.valid() || t.prod != prod::kMilitary || t.owner != p.player;
    });
    if (p.castles.empty()) {
        p.castle_island.reset();
    }
    const bool full = (cap != 0 && army >= cap) || army >= pop / 16;
    if (full) {
        // Room for better units: a swordsman goes when muskets are there (op 5 value 7).
        if (r.slots[kSlotMuskets].count != 0 && c->stock(ware::kMuskets) != 0) {
            for (const Soldier& s : m_world.soldiers()) {
                if (s.owner == p.player && s.island == c->island && family_index(m_sim.m_figures, s.figure) == 0 &&
                    !s.away()) {
                    SoldierCommand cmd;
                    cmd.player = p.player;
                    cmd.soldier = s.id;
                    cmd.op = SoldierCommand::Op::Disband;
                    execute(cmd);
                    break;
                }
            }
        }
    }
    const bool expedition = aggressor(p) && p.max_stage >= stage::kMain &&
                            !player(p).scenario.has(scenario_flag::kPassive) && c == staging_city(p);
    if (!full || (expedition && expedition_size(p, *c, false) < kExpedition)) {
        // A trained unit already counts against the cap. Releasing it costs no army space.
        std::vector<std::pair<std::uint16_t, CastleEntry>> all;
        if (rivals()) {
            for (const City& own : cities) {
                if (own.owner != p.player) {
                    continue;
                }
                for (const CostBuilding* b : castles_in(own)) {
                    all.emplace_back(b->island, CastleEntry{b->x, b->y, own.warehouse_x.value_or(b->x),
                                                            own.warehouse_y.value_or(b->y)});
                }
            }
        } else {
            for (const CastleEntry& e : p.castles) {
                all.emplace_back(p.castle_island.value_or(0), e);
            }
        }
        for (const auto& [island, e] : all) {
            for (const CostBuilding& b : m_world.cost_buildings()) {
                if (b.kind != CostBuilding::Kind::Castle || b.island != island || b.x != e.x || b.y != e.y) {
                    continue;
                }
                for (std::size_t i = 0; i < b.slots.size(); ++i) {
                    if (b.slots[i].figure != 0 && !b.slots[i].training) {
                        if (rivals() && !way_out(p, island, e)) {
                            open_way(p, island, e);
                            break;  // the units stay in the castle
                        }
                        const WorldIsland& isl = island_of(island);
                        CastleOrder order;
                        order.player = p.player;
                        order.island = island;
                        order.x = e.x;
                        order.y = e.y;
                        order.op = CastleOrder::Op::Release;
                        order.slot = static_cast<std::uint8_t>(i);
                        order.spot = Target::spot(2 * (isl.x + e.rally_x) + 1, 2 * (isl.y + e.rally_y) + 1);
                        execute(order);
                        break;
                    }
                }
                break;
            }
        }
    }
    // Open1602: an improved computer adds a unit or tower only while its war economy pays for it.
    // Half the army its inhabitants call for is always kept up, to defend itself.
    const Balance& mb = m_world.balance();
    const std::uint32_t core =
        mb.ai_inhabitants_per_unit != 0
            ? static_cast<std::uint32_t>(std::uint64_t{unit_weights()[0]} * view(p).own_population() /
                                         mb.ai_inhabitants_per_unit / 2)
            : 0;
    // The core only with gold in hand and cities that pay for it; beyond it the budget with a quarter
    // to spare, as the income it is counted from moves. One unit in training at a time, so that a
    // goal or war does not order a dozen within minutes before the income shows their cost.
    const bool pays = rivals() && pays_upkeep(m_world, player(p));
    std::uint32_t training = 0;
    if (pays) {
        for (const CostBuilding& b : m_world.cost_buildings()) {
            if (b.kind != CostBuilding::Kind::Castle || b.island >= m_world.islands().size() ||
                m_world.islands()[b.island].map.top(b.x, b.y).owner != p.player) {
                continue;
            }
            for (const CastleSlot& slot : b.slots) {
                training += slot.figure != 0 && slot.training ? 1U : 0U;
            }
        }
    }
    const std::int32_t next = upkeep + unit_upkeep_estimate(p);
    // Merlin (2026-11-24, feedback 16 K5): for the party its war lacks against towers, soldiers as
    // fast as its castles train them while its gold pays their upkeep (party_paid), beyond the
    // budget and several in training at once. Probe p30: at the budget's pace the war ended before
    // the party was there.
    const std::uint32_t lacking = pays ? war_party_lacking(p) : 0;
    const bool party = lacking != 0 && training < lacking && party_paid(p);
    // Open1602 (feedback 19, K7): with enemy soldiers inside its cities, units as fast as its castles
    // train them while it has gold, beyond the budget; the army target bounds how many.
    const bool emergency = pays && player(p).money > 0 && intruder_strength(p) != 0;
    // Open1602 (issue 1210): beyond the core nobody whose upkeep the gold does not last an hour for:
    // it raised soldiers for a war and disbanded them in debt right after.
    const bool below_core = weighted_army(p.player) < core;
    const bool lasts = below_core || !heading_for_debt(player(p).money, std::int64_t{net} + trade_balance(player(p)) -
                                                                            unit_upkeep_estimate(p));
    const bool can_add = !pays || emergency ||
                         (lasts && (party || (training == 0 && may_add_unit(below_core, player(p).money, next,
                                                                            civil_income(p), army_budget(p)))));
    // A tower beside the market (cannons from the city: 2 t in the home city, 1 t elsewhere).
    const bool home = p.home_valid && p.home_island == c->island && p.home_city == c->index;
    // A supplier can become home at the hourly review with exactly the two tons shipped to it.
    // Let affordable check the actual price for its first defense, without the extra home reserve.
    const auto cannons = m_buildings.materials().cannons;
    const bool delivered = home && rivals() && r.slots[kSlotStoneTower].count == 0 &&
                           soldiers_on_island(p.player, c->island) == 0 &&
                           c->ledger.totals(cannons, GoodsLedger::kMinutes).of(GoodsFlow::ShippedIn) != 0;
    const std::uint32_t cannons_needed = home && !delivered ? 0x41U : 0x20U;
    const assets::BuildingType* tower = by_id(id::kStoneTower);
    if (can_add && post && !at_yard && tower != nullptr && c->stock(cannons) >= cannons_needed && unlocked(p, *tower) &&
        affordable(p, *c, *tower)) {
        const bool own_city = p.has_city && p.island == c->island && p.city == c->index;
        const bool saved = p.has_city;
        const std::uint16_t si = p.island;
        const std::uint8_t sc = p.city;
        p.has_city = true;
        p.island = c->island;
        p.city = c->index;
        const bool built = market_tower(p, *c, px, py);
        if (!own_city) {
            p.has_city = saved;
            p.island = si;
            p.city = sc;
        }
        if (built) {
            ++r.slots[kSlotStoneTower].count;
            return;
        }
    }
    const std::uint32_t target = army_target(p);
    // Strength elsewhere cannot board here. Count recruits and returning troops once,
    // even between strategy updates, and keep the normal army and emergency orders separate.
    const bool reinforce =
        expedition && !full && p.strategy.war_arming && p.strategy.war_target == kNoPlayer && reinforce_port(p, *c);
    if (target == 0 && !reinforce) {
        return;
    }
    p.castle_cursor = static_cast<std::uint8_t>((p.castle_cursor + 1) % 3);
    const bool main_island = p.castle_island && *p.castle_island == c->island;
    if (main_island || !castles.empty()) {
        const bool normal = target != 0 && weighted_army(p.player) <= target;
        const CostBuilding* castle = nullptr;
        if (!castles.empty()) {
            // The emptiest one: the cursor can keep step with the turns of the cities and miss it for good.
            castle = *std::ranges::min_element(castles, {}, [](const CostBuilding* b) { return b->slots.size(); });
        } else if (p.castle_cursor < p.castles.size()) {
            const CastleEntry& e = p.castles[p.castle_cursor];
            for (const CostBuilding& b : m_world.cost_buildings()) {
                if (b.kind == CostBuilding::Kind::Castle && b.island == c->island && b.x == e.x && b.y == e.y) {
                    castle = &b;
                }
            }
        }
        // A city without the smithy arms its units from its stock, one unit at a time: nothing makes
        // the weapons a second one would wait for.
        const auto armed = [&](std::uint8_t slot, std::uint32_t family) {
            return r.slots[slot].count != 0 ||
                   (!castles.empty() && arms_in_stock(*c, family) &&
                    std::ranges::all_of(castle->slots, [](const CastleSlot& k) { return k.armed; }));
        };
        // Castles on an island shared with an enemy recruit before those out of the enemy's reach.
        const bool waits = rivals() && !party && !emergency && !reinforce && front_recruits(p, *c);
        if (can_add && castle != nullptr && !waits && (normal || reinforce)) {
            // Open1602: a computer that pays upkeep orders one unit a look, so that the budget is
            // checked for each; the original's order up to four at once.
            const bool one = pays || !normal || !main_island;
            bool queued = false;
            const auto order = [&](std::uint32_t family) {
                if (!(one && queued)) {
                    queued = queue_unit(p, *castle, family) || queued;
                    if (queued && one && logging()) {
                        log(p,
                            "recruits unit family %u (upkeep %d + %d, budget %d, civil %d, trade %d, gold %d, "
                            "goal %u, war %u, army %u core %u)%s",
                            family, upkeep, unit_upkeep_estimate(p), army_budget(p), civil_income(p),
                            trade_balance(player(p)), player(p).money, unsigned{p.strategy.goal},
                            unsigned{p.strategy.war_target}, weighted_army(p.player), core,
                            !normal && reinforce ? " for the expedition" : "");
                        if (party) {
                            log(p, "recruits for the war party (%u lacked, %u in training, gold %d)", lacking, training,
                                player(p).money);
                        }
                    }
                }
            };
            // The Industrialist's landings are of cannoneers (docs/industrialist.md, landing).
            const bool gunners = industrialist(p) && (p.strategy.war_target != kNoPlayer || p.strategy.war_arming);
            if (gunners && armed(kSlotCannons, figure::kUnitFamilies[3]) && cannons_to_spare(*c)) {
                order(figure::kUnitFamilies[3]);
            }
            if (armed(kSlotMuskets, figure::kUnitFamilies[2]) && c->stock(ware::kMuskets) > 31) {
                order(figure::kUnitFamilies[2]);
            }
            if (!gunners && armed(kSlotCannons, figure::kUnitFamilies[3]) && cannons_to_spare(*c)) {
                order(figure::kUnitFamilies[3]);
            }
            const bool cavalry = armed(kSlotSwords, figure::kUnitFamilies[1]);
            if (cavalry) {
                order(figure::kUnitFamilies[1]);
            }
            if (armed(kSlotSwords, figure::kUnitFamilies[0]) &&
                (!cavalry || (r.slots[kSlotMuskets].count == 0 && r.slots[kSlotCannons].count == 0))) {
                order(figure::kUnitFamilies[0]);
                if (cavalry) {
                    order(figure::kUnitFamilies[1]);
                }
            }
        }
        if (main_island) {
            if (post && !at_yard) {
                guard(p, *c, px, py, r.slots[kSlotMarket].count, true);
            }
            return;
        }
    }
    // A colony: guards, and troops from home by ship.
    const std::uint32_t k = soldiers_on_island(p.player, c->island);
    if (k != 0 && post && !at_yard) {
        guard(p, *c, px, py, static_cast<std::uint32_t>(r.posts.size()), false);
    }
    City* home_c = home_city(p);
    // What the troop ship must outgun on its way: the fleet at war off the colony (rivals() only).
    const std::uint32_t trip =
        home_c != nullptr && home_c != c && rivals() ? hostile_fleet(p, c->island, kNearIsland).first : 0;
    if (home_c != nullptr && home_c != c && !classic()) {
        // Open1602: a colony with enemy soldiers on its island and fewer of its own than they have
        // gets troops from home at once; the original sends them only by the size of its army.
        const std::uint32_t threat = island_threat(p, c->island);
        // Open1602: home keeps its own defence (home_keeps) besides the four that go.
        const std::uint32_t keeps = threat != 0 ? home_keeps(p, *home_c) : 0;
        if (threat != 0 && k < threat + threat / 4 + 1 && soldiers_near(p.player, *home_c, 8, 16).size() >= 4 + keeps) {
            if (Ship* ship = best_armed_ship(p, Target::city_of(home_c->island, home_c->index), 1,
                                             rivals() ? home_c : nullptr, trip)) {
                ship_send(p, *ship, Target::city_of(home_c->island, home_c->index), 1, city_param(*c));
                return;
            }
        }
    }
    if (home_c != nullptr && army >= 8) {
        // k < (army - 8) * 0.006 * (40 or 15), in integers (ADR 0004: no floating point in the game's
        // decisions). Equal to the floating point form for every army below 433 units.
        const std::uint64_t f = std::uint64_t{army - 8} * 6U * (has_population(*c, 0, 100) ? 40U : 15U);
        // Pressing an enemy team, colonies get a guard only: the army is wanted for the attacks.
        const bool guarded = k >= kColonyGuard && presses_team_enemy(p);
        if (!guarded && std::uint64_t{k} * 1000U < f && soldiers_near(p.player, *home_c, 8, 16).size() >= 8) {
            if (Ship* ship = best_armed_ship(p, Target::city_of(home_c->island, home_c->index), 1,
                                             rivals() ? home_c : nullptr, trip)) {
                ship_send(p, *ship, Target::city_of(home_c->island, home_c->index), 1, city_param(*c));
            }
        }
    }
}

}  // namespace o1602::sim::ai
