// SPDX-License-Identifier: GPL-3.0-or-later
//
// The ships of the computer players: every 10 s the repair at the own
// shipyard, one supply run that brings goods home, the size of the fleet and new ships, and the
// patrols around the own islands (AI_Logistics).
#include <algorithm>
#include <array>
#include <cstdlib>
#include <ranges>
#include <tuple>
#include <utility>

#include "ai_engine.hpp"
#include "ai_tables.hpp"
#include "ai_view.hpp"

namespace o1602::sim::ai {

namespace {

constexpr std::uint32_t kHealthy = 0x5F;  // health * 128 / max above this: at least 75 %
/// Open1602 (Industrialist, docs/industrialist.md): it takes a ship out of a fight at 28 % of
/// its hull, above the quarter at which the yard calls a ship from its job.
constexpr std::uint32_t kWithdraw = 36;
constexpr std::uint32_t kYardRecall = 32;         // the yard calls a ship this badly damaged off its route
constexpr std::uint32_t kWornPatrol = 64;         // a patrol below half its health goes off duty while the yard repairs
constexpr std::uint64_t kFleetHoldMs = 600'000;   // improved computers: a fleet target holds 10 min
constexpr std::uint16_t kSpareShipFactor = 0x40;  // a spare ship for half its price
constexpr std::uint16_t kFullPriceFactor = 128;   // what the yard asks
constexpr std::int32_t kFirstShipPriceLimit = 100000;  // offers from this price on are not looked at
/// Open1602: logistics passes (10 s) a trade cart that turned home for an enemy near its road
/// stays there before cart_supply sends it again. Cart bench (g11 and c3 without a hold): an enemy
/// came back near a city's roads 50 to 530 s after they cleared, 8 of 12 times within 150 s.
constexpr std::uint8_t kCartHold = 15;
/// Open1602: logistics passes (10 s) a ship that turned for a safe port mid-route (ships_midroute)
/// lies there before its next job. kCartHold's measure of how soon an enemy comes back; not measured
/// for ships.
constexpr std::uint8_t kShipHold = kCartHold;

/// Goods on board the home city has room for. What does not fit stays on board (S-097), and a ship
/// carrying only that is free for the next supply run; otherwise it would lie at home until room
/// came up.
bool carries_goods_for(const Ship& s, const City& home) {
    for (const CargoSlot& c : s.cargo) {
        if (assets::is_good_number(c.ware) && c.amount != 0 && home.stock(c.ware) < home.capacity) {
            return true;
        }
    }
    return false;
}

}  // namespace

ShipNote& Engine::note(AiPlayer& p, std::uint32_t ship) {
    // Called inside loops over the computer's own ships: a walk of the list each time made a
    // logistics pass quadratic in the fleet (TB-16).
    if (const auto it = p.ship_slots.find(ship);
        it != p.ship_slots.end() && it->second < p.ships.size() && p.ships[it->second].id == ship) {
        return p.ships[it->second];
    }
    for (std::size_t i = 0; i < p.ships.size(); ++i) {
        if (p.ships[i].id == ship) {
            p.ship_slots[ship] = static_cast<std::uint32_t>(i);
            return p.ships[i];
        }
    }
    ShipNote n;
    n.id = ship;
    p.ship_slots[ship] = static_cast<std::uint32_t>(p.ships.size());
    p.ships.push_back(n);
    return p.ships.back();
}

void Engine::forget_ships(AiPlayer& p) {
    std::erase_if(p.ships, [&](const ShipNote& n) {
        const Ship* s = m_world.ship(n.id);
        return s == nullptr || s->owner != p.player || s->sinking;
    });
    p.ship_slots.clear();
    for (std::size_t i = 0; i < p.ships.size(); ++i) {
        p.ship_slots[p.ships[i].id] = static_cast<std::uint32_t>(i);
    }
}

const assets::FigureType* Engine::ship_type(const Ship& s) const {
    return m_sim.m_figures->get(s.figure);
}

bool Engine::healthy(const Ship& s) const {
    return health128(s) > kHealthy;
}

bool Engine::fights_on(const AiPlayer& p, const Ship& s) const {
    return health128(s) > (industrialist(p) ? kWithdraw : kHealthy);
}

std::uint32_t Engine::hull_to_spare(const AiPlayer& p, const Ship& s) const {
    // Open1602 (3b): the hull (1/32) a ship can lose before fights_on() no longer holds and it turns
    // for the yard, leaving a fight.
    const assets::FigureType* t = ship_type(s);
    const std::uint32_t max = t != nullptr && t->ship.max_health != 0 ? t->ship.max_health : 1U;
    const std::uint32_t health = s.health != 0 ? std::min(s.health, max) : max;
    const std::uint32_t line = max * ((industrialist(p) ? kWithdraw : kHealthy) + 1) / 128U;  // about
    return health > line ? health - line : 0U;
}

std::uint32_t Engine::health128(const Ship& s) const {
    const assets::FigureType* t = ship_type(s);
    const std::uint32_t max = t != nullptr && t->ship.max_health != 0 ? t->ship.max_health : 1U;
    const std::uint32_t health = s.health != 0 ? std::min(s.health, max) : max;
    return health * 128U / max;
}

bool Engine::ship_at_city(const Ship& s, const City& c) const {
    // At any of the city's Kontors (Rules::more_kontors): where an order to the city arrives
    // (Fleet::at_target), and every port reaches the one warehouse the callers unload into.
    return city_kontor_in_reach(m_world, m_buildings, c, s.x, s.y);
}

bool Engine::ship_idle(AiPlayer& p, const Ship& s) {
    // The white flag does not count (the original tests the wrong bit):
    // a plundered ship gets its next job, and the job strikes the flag.
    // Open1602: an improved computer's ship under the white flag gets none while a pirate is near:
    // every order strikes the flag.
    const ShipNote& n = note(p, s.id);
    if (rivals() && s.held && pirate_near(s)) {
        return false;
    }
    return !ship_moving(s) && !s.route.active && n.mission == 0 && !s.repairing && s.explore_steps == 0 &&
           s.id != p.settle.ship && s.id != p.settle.plan_ship && !troops_aboard_idle(rivals(), soldiers_aboard(s));
}

bool Engine::troops_aboard_idle(bool improved, std::uint32_t soldiers) noexcept {
    // Open1602 (feedback 16, K4): an improved computer's ship with soldiers aboard is never free
    // for a supply run; troops_home takes them home first.
    return improved && soldiers != 0;
}

bool Engine::patrols_under_flag(AiPlayer& p, const Ship& s) {
    return note(p, s.id).patrol && flag_keeps(rivals(), s.held, s.held && pirate_near(s));
}

void Engine::send_to_city(AiPlayer& p, Ship& s, const City& c) {
    if (patrols_under_flag(p, s)) {
        return;
    }
    ShipOrder order;
    order.player = p.player;
    order.ship = s.id;
    order.target = Target::city_of(c.island, c.index);
    // Open1602: an improved computer sends no ship into a danger off the city that it does not
    // outgun (port_safe), as pick_logistics_ship sends none past it: a new unarmed ship from the yard
    // or a worn patrol makes for the nearest own port it outguns the danger at (safe_port), or stops
    // where it is. With a danger beside it too it goes on: stopping there sinks it.
    if (rivals() && !ship_at_city(s, c) && !port_safe(p, s, city_point(c))) {
        const City* port = safe_port(p, s);
        if (port != nullptr) {
            order.target = Target::city_of(port->island, port->index);
        } else if (port_safe(p, s, {static_cast<std::int32_t>(s.x), static_cast<std::int32_t>(s.y)})) {
            order.target = Target{};
        }
        if (!(order.target == Target::city_of(c.island, c.index))) {
            log(p, "ship %u: not to city %u/%u past a danger it does not outgun, %s", s.id, c.island, c.index,
                port != nullptr ? "to a safe port" : "stops");
        }
    }
    execute(order);
    ShipNote& n = note(p, s.id);
    n.patrol = false;
    n.mission = 0;
    n.counter = 0;
}

void Engine::stop_ship(AiPlayer& p, Ship& s) {
    if (patrols_under_flag(p, s)) {
        return;
    }
    ShipOrder stop;
    stop.player = p.player;
    stop.ship = s.id;
    // Open1602: an improved computer's damaged ship does not stop beside a danger (danger_near) to
    // wait for the yard's call: it turns for the yard, or the home Kontor. Two armed trade ships
    // that ended their fleet defense damaged sank there seconds later (naval bench, round 2).
    if (rivals() && !healthy(s) &&
        danger_near(p, {static_cast<std::int32_t>(s.x), static_cast<std::int32_t>(s.y)}) != 0) {
        if (p.yard_valid) {
            stop.target = Target::building(p.yard_island, p.yard_x, p.yard_y);
        } else if (const City* home = home_city(p)) {
            stop.target = Target::city_of(home->island, home->index);
        }
    }
    execute(stop);
    ShipNote& n = note(p, s.id);
    n.patrol = false;
    n.mission = 0;
    n.counter = 0;
}

std::uint32_t Engine::cannons_kept(AiPlayer& p, const City& c) {
    // What a stone tower or castle costs in cannons, while the city may still build one: the tower
    // and the castle wait until the city holds their cost (affordable), and ships took it first. The
    // tower's stay however often its site search failed: raid_towers builds it against soldiers.
    const CityPlan& r = plan_of(p, c.island, c.index);
    std::uint32_t keep = 0;
    const auto add = [&](std::uint32_t id, std::uint8_t slot) {
        const assets::BuildingType* b = by_id(id);
        if (b != nullptr && unlocked(p, *b) && (slot == kSlotStoneTower || r.slots[slot].attempts < 2)) {
            keep = std::max(keep, b->build_cost.cannons);
        }
    };
    add(id::kStoneTower, kSlotStoneTower);
    for (const std::uint32_t id : {id::kCastle3, id::kCastle2, id::kCastle1}) {
        add(id, kSlotCastle);
    }
    return keep;
}

void Engine::arm_one(AiPlayer& p, City& c, Ship& s) {
    // One cannon from the city's stock onto the ship. Open1602: an improved computer fills every
    // place the stock allows, as a player mounts them all at once, and leaves the cannons for the
    // towers and castles the city may still build.
    const assets::FigureType* t = ship_type(s);
    const std::uint8_t cannons = m_buildings.materials().cannons;
    const std::uint32_t keep = rivals() ? cannons_kept(p, c) : 0;
    const std::uint32_t before = s.cannons;
    while (t != nullptr && s.cannons < t->ship.max_cannons && c.stock(cannons) > kTon + keep) {
        ++s.cannons;
        c.goods[cannons] -= kTon;
        c.book(cannons, GoodsFlow::Construction, kTon);
        if (!rivals()) {
            break;
        }
    }
    // The log names what the arming took, and when cannons are kept for towers and castles while
    // a place on the ship is free (the hold, written once per ship until it ends), for traces.
    if (rivals() && logging() && t != nullptr) {
        const bool held = s.cannons < t->ship.max_cannons && c.stock(cannons) > kTon;
        const auto it = std::ranges::find_if(m_cannon_holds, [&](const auto& e) { return e.first == s.id; });
        const bool was = it != m_cannon_holds.end() && it->second;
        if (it != m_cannon_holds.end()) {
            it->second = held;
        } else {
            m_cannon_holds.emplace_back(s.id, held);
        }
        if (s.cannons != before || (held && !was)) {
            log(p, "arm: ship %u at city %u/%u takes %u cannons (now %u of %u)%s, keeps %u t for towers", s.id,
                c.island, c.index, s.cannons - before, s.cannons, t->ship.max_cannons, held ? ", holds" : "",
                keep / kTon);
        }
    }
}

void Engine::arm_at_kontors(AiPlayer& p) {
    // Open1602: the original arms only the ship that gets the supply job at the home Kontor, one
    // cannon at a time, so warships on patrol or supply runs stayed almost unarmed (0 to 15% of
    // their cannons, with the cannons piling up in stock). Every warship that lies at one of the
    // computer's Kontors takes what that city has.
    for (Ship* s : own_ships(p)) {
        if (s->sinking || ship_moving(*s) || !warship(s->figure)) {
            continue;
        }
        for (const City& c : m_world.cities()) {
            if (c.owner == p.player && ship_at_city(*s, c)) {
                arm_one(p, *m_world.city(c.island, c.index), *s);
                break;
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------

void Engine::colony_load_timeout(AiPlayer& p) {
    // Open1602: a colony ship called home to load whose city never gathers the wood, tools and
    // bricks lay idle at the Kontor for good, kept from every other job. After kColonyLoadMs it goes
    // back to work, and the next colony starts over later. load_ms lies ahead by the voyage home while
    // the ship sails there.
    constexpr std::uint64_t kColonyLoadMs = 10ULL * 60 * 1000;
    Settlement& s = p.settle;
    if (s.load_ms == 0) {
        return;
    }
    if (s.ship == 0 || s.active) {
        s.load_ms = 0;
        return;
    }
    if (now_ms() < s.load_ms + kColonyLoadMs) {
        return;
    }
    log(p, "colony ship %u: no load after %llu min, back to work", s.ship,
        static_cast<unsigned long long>((now_ms() - s.load_ms) / 60'000));
    drop_colony_load(p, "timeout");
}

void Engine::cancel_colony_load(AiPlayer& p, const char* why, bool clear_timer) {
    // A pending loading given up before its timeout. Open1602: the aggressor's frees its plan and
    // gold the same way (drop_colony_load); every other computer only lets the ship go.
    Settlement& s = p.settle;
    if (aggressor(p) && s.load_ms != 0 && !s.active) {
        drop_colony_load(p, why);
        return;
    }
    s.ship = 0;
    if (clear_timer) {
        s.load_ms = 0;
    }
}

void Engine::drop_colony_load(AiPlayer& p, const char* why) {
    // The ship goes back to work and the next colony starts over after the pause (last_ms). Open1602:
    // the aggressor's plan goes with it, its kept ship and the gold reserved for it included; a plan
    // that held them kept the ship from every job and the gold from every build.
    Settlement& s = p.settle;
    if (aggressor(p) && (s.plan_crop != 0 || s.plan_ship != 0)) {
        log(p, "colony plan dropped (crop %u): %s", unsigned{s.plan_crop}, why);
        s.plan_crop = 0;
        s.plan_ms = 0;
        s.plan_ship = 0;
    }
    s.ship = 0;
    s.load_ms = 0;
    s.last_ms = now_ms();
}

bool Engine::beaten(const AiPlayer& p) {
    // Without a city it loads and earns nothing any more: it is beaten without a ship that carries
    // the goods of a Kontor, or the gold for one. Its last ships kept the war of two teams going for
    // hours: a computer is defeated only without a ship too.
    const assets::BuildingType* kontor = by_id(id::kKontor1);
    if (!rivals() || player(p).team == 0 || p.max_stage == 0 || kontor == nullptr || view(p).own_city_count() != 0) {
        return false;
    }
    BuildBill bill;
    bill.add(kontor->build_cost);
    const auto& m = m_buildings.materials();
    const bool goods = std::ranges::any_of(own_ships(p), [&](const Ship* s) {
        return s->load(m.wood) >= bill.wood && s->load(m.tools) >= bill.tools && s->load(m.bricks) >= bill.bricks;
    });
    return !goods || player(p).money < static_cast<std::int64_t>(kontor->build_cost.money);
}

void Engine::give_up(AiPlayer& p) {
    for (const Ship* s : own_ships(p)) {
        ShipCommand end;
        end.player = p.player;
        end.ship = s->id;
        end.op = ShipCommand::Op::Scuttle;
        if (execute(end).accepted) {
            log(p, "gives up: scuttles ship %u, no city left and nothing to found one with", end.ship);
        }
    }
}

void Engine::logistics(AiPlayer& p) {
    // A scenario can keep the computer's ships out of supply and patrols.
    if (p.pirates || player(p).scenario.has(scenario_flag::kNoFleet)) {
        // Open1602: the aggressor's colony ship, which want_colony books there too, still times out.
        if (aggressor(p)) {
            colony_load_timeout(p);
        }
        return;
    }
    forget_ships(p);
    if (beaten(p)) {
        give_up(p);
        return;
    }
    for (const City* c : view(p).own_cities()) {
        limit_loads(p, *city(c->island, c->index));
    }
    continue_colony_load(p);
    colony_load_timeout(p);
    // Patrol stops passed since the last look.
    for (ShipNote& n : p.ships) {
        const Ship* s = m_world.ship(n.id);
        if (s != nullptr && n.patrol && s->route.active && s->route.current != n.last_stop) {
            n.last_stop = s->route.current;
            if (n.counter > 0) {
                --n.counter;
            }
        }
        if (s != nullptr && n.patrol && !s->route.active) {
            n.patrol = false;
        }
        // Open1602: an improved computer that lost its last city calls its patrols off, so that a
        // ship is free to found anew; before, it sailed round the empty island for good and the
        // search waited for it.
        if (s != nullptr && n.patrol && rivals() && p.cities == 0) {
            RouteEdit off;
            off.player = p.player;
            off.ship = s->id;
            off.op = RouteEdit::Op::Stop;
            execute(off);
            n.patrol = false;
        }
        if (s != nullptr && n.supply && !s->route.active && !ship_moving(*s)) {
            n.supply = false;
        }
        // Open1602: an improved computer's ship on a route that struck its white flag sails on once
        // no pirate is near (pirate_threat), as a player waits for them to sail off. The flag
        // stays up until the ship gets its next job, and a ship on a route gets none: a supply ship
        // lay at its own Kontor under the white flag for four hours, its route active and its hold
        // empty. Not at once once plundered: beside the pirate it was shot at again (probe p55).
        if (s != nullptr && rivals() && s->held && s->route.active && !s->sinking && !pirate_near(*s)) {
            RouteEdit go;
            go.player = p.player;
            go.ship = s->id;
            go.op = RouteEdit::Op::Start;
            execute(go);
            log(p, "ship %u: strikes the white flag and sails on", s->id);
        }
    }
    // Open1602 (feedback 19, K10): every other ship of an improved computer strikes its white flag
    // too once no pirate is near, with its order and mission as they were. A ship that surrendered
    // and was never plundered keeps its order's target, so it looked busy to every picker and lay
    // under the flag for good; a ship on a mission was skipped by the missions while held.
    if (rivals()) {
        for (Ship* s : own_ships(p)) {
            if (s->held && !s->sinking && !s->route.active && !pirate_near(*s)) {
                ShipCommand flag;
                flag.player = p.player;
                flag.ship = s->id;
                flag.op = ShipCommand::Op::WhiteFlag;
                flag.on = false;
                execute(flag);
                log(p, "ship %u: strikes the white flag, no pirate near", s->id);
            }
        }
    }
    bool healthy = false;
    City* home = home_city(p);
    if ((home == nullptr || p.cities == 0) && !p.yard_valid) {
        log_yard(p, YardWait::NoHome);
    }
    if (home != nullptr && p.cities != 0) {
        if (p.yard_valid) {
            healthy = yard_service(p);
        }
        cart_supply(p);
        cargo_wait_logged(p);
        if (rivals()) {
            ships_midroute(p);
            relay_cargo(p);
        }
        if (Ship* s = pick_logistics_ship(p, healthy)) {
            // As in the original, a ship the computer offered for sale is withdrawn when it gets
            // this job (a patrol keeps the offer).
            if (s->for_sale) {
                ShipCommand withdraw;
                withdraw.player = p.player;
                withdraw.ship = s->id;
                withdraw.op = ShipCommand::Op::WithdrawSale;
                execute(withdraw);
            }
            if (!carries_goods_for(*s, *home) || s->route.active) {
                City* to = rivals() ? supply_destination(p, *home) : home;
                if (industrialist(p)) {
                    // Where no ship can go to the most urgent city, the next one is served. Each city is
                    // tried once at most, the home city too.
                    std::vector<const City*> refused;
                    while (!relief_route(p, *s, *to)) {
                        refused.push_back(to);
                        to = supply_destination(p, *home, refused);
                        if (std::ranges::find(refused, to) != refused.end()) {
                            break;
                        }
                    }
                } else if (!home_supply_route(p, *s, *to) && to != home) {
                    home_supply_route(p, *s, *home);
                }
            } else if (ship_at_city(*s, *home)) {
                unload_at(*home, *s, false, false);  // the original throws away what does not fit (S-097)
                arm_one(p, *home, *s);
            } else {
                send_to_city(p, *s, *home);
            }
        }
        if (industrialist(p)) {
            (void)selling_trip(p, *home);
        }
        // G4b: the plan of a colony holds while its budget carries it and its crop is still wanted.
        if (rivals() && !p.pirates) {
            colony_plan(p, false);
        }
        if (rivals()) {
            arm_at_kontors(p);
        }
        update_fleet_target(p);
        // Open1602: an improved computer orders no further ship while one of its own lies idle.
        // But for a war: war_ships_wanted has counted the holds of the idle ones.
        const bool spare =
            rivals() && war_ships_wanted(p) == 0 &&
            std::ranges::any_of(own_ships(p), [&](const Ship* s) { return ship_idle(p, *s) && !s->for_sale; });
        const bool enough = static_cast<std::int32_t>(own_ships(p).size()) >= p.fleet_target;
        const bool bought = !enough && !spare && buy_ship(p);
        if ((!p.yard_valid && (enough || bought)) || (!enough && spare)) {
            log_yard(p, enough ? YardWait::Enough : spare ? YardWait::Idle : YardWait::Bought);
        }
        if (!enough && !spare && !bought) {
            order_ship(p);
        }
    }
    missions(p);
    if (rivals()) {
        fleet_defense(p);
    }
    // Open1602: an improved computer's ship with nothing to carry explores before it patrols, as a
    // player sends his first ship around the islands.
    if (rivals() && p.cities != 0) {
        scout(p);
    }
    for (const City* own_c : view(p).own_cities()) {
        const City& c = *own_c;
        if (static_cast<std::int32_t>(patrols(p, c.island)) < p.ships_per_city) {
            Ship* s = pick_patrol_ship(p, healthy);
            if (s == nullptr) {
                break;
            }
            patrol_route(p, *s, c.island);
        }
    }
    if (rivals()) {
        guard_idle_ship(p, healthy);
    }
}

bool Engine::pirate_near(const Ship& s) const {
    return std::ranges::any_of(m_world.ships(), [&](const Ship& o) {
        if (o.sinking || !m_world.acts_as(o.owner, FactionBehaviour::Pirates)) {
            return false;
        }
        const auto nest = [&](const City& c) { return c.owner == o.owner && ship_at_city(o, c); };
        const auto& cities = m_world.cities();  // ai-view: gesehen: the nest beside a pirate in sight
        const bool at_nest = !ship_moving(o) && std::ranges::any_of(cities, nest);
        return pirate_threat(at_nest, std::max(std::abs(std::int32_t{o.x} - std::int32_t{s.x}),
                                               std::abs(std::int32_t{o.y} - std::int32_t{s.y})));
    });
}

bool Engine::pirate_threat(bool at_nest, std::int32_t distance) noexcept {
    // Open1602: a pirate within 24 tiles, unless it lies at its own nest: that one hunts nobody, and
    // a ship held near the nest kept its white flag for good.
    constexpr std::int32_t kPirateNear = 24;  // tiles
    return !at_nest && distance <= kPirateNear;
}

Ship* Engine::raid_transport(AiPlayer& p, std::uint32_t ready) {
    // A full party comes first. Otherwise preserve supply and scouting before gaining
    // a third seat. Neither job yields until a raid can board.
    Ship* best = nullptr;
    std::tuple<bool, bool, bool, bool, std::uint32_t, std::uint32_t> most{};
    for (Ship* s : own_ships(p)) {
        if (s->held || s->repairing || s->for_sale || !healthy(*s) || s->id == p.settle.ship ||
            s->id == p.settle.plan_ship || has_goods(*s)) {
            continue;
        }
        const auto it = std::ranges::find(p.ships, s->id, &ShipNote::id);
        static const ShipNote idle{};
        const ShipNote& n = it == p.ships.end() ? idle : *it;
        const bool supply = n.supply;
        const bool scout = n.mission == 10;
        const auto aboard = soldiers_aboard(*s);
        if ((n.mission != 0 && !scout) || (supply && supply_run_urgent(p, *s)) ||
            (!supply && !n.patrol && (s->route.active || (!scout && ship_moving(*s) && aboard == 0)))) {
            continue;
        }
        const auto capacity = aboard + free_berths(*s);
        if (capacity < kRaidParty || ((scout || supply) && (ready < kRaidParty || aboard != 0))) {
            continue;
        }
        const auto fit = std::min({capacity, ready + aboard, kExpedition});
        const auto score = std::tuple{fit >= kRaidParty, fit == kExpedition, !supply, !scout, fit, aboard};
        if (!best || score > most) {
            best = s;
            most = score;
        }
    }
    return best;
}

void Engine::guard_idle_ship(AiPlayer& p, bool healthy) {
    // Open1602: a ship left without a job (more ships than the supply takes, once the fleet target fell
    // back) guards the home island instead of lying at the yard for a quarter of an hour; as a patrol
    // the supply takes it again at the end of a leg. One a look.
    const City* home = home_city(p);
    if (home == nullptr) {
        return;
    }
    for (Ship* s : own_ships(p)) {
        const ShipNote& n = note(p, s->id);
        // Open1602: only a warship guards; an idle trade ship waits for the next supply run, as a
        // guard on the home patrol it lay on the Kontor's berth and kept the trade ships out of reach.
        if (ship_idle(p, *s) && n.cooldown == 0 && !s->for_sale && !has_goods(*s) &&
            (!healthy || health128(*s) > kHealthy) && warship(s->figure)) {
            log(p, "ship %u has no job: guards island %u", s->id, home->island);
            patrol_route(p, *s, home->island);
            return;
        }
    }
}

void Engine::scout(AiPlayer& p) {
    // Open1602: an improved computer sees only what its ships saw. A ship with nothing else to do
    // (no supply run; even the only one, which would otherwise patrol the home island) sails to the
    // nearest island it has not explored and explores it, one ship at a time, so that the island
    // search knows the crops when the city wants them.
    const std::vector<Ship*> ships = own_ships(p);
    if (ships.empty() ||
        std::any_of(p.ships.begin(), p.ships.end(), [](const ShipNote& n) { return n.mission == 10; })) {
        return;
    }
    Ship* ship = nullptr;
    for (Ship* s : ships) {
        // Not with goods on board: the founding goods of a new city would sail away with it.
        if (ship_idle(p, *s) && note(p, s->id).cooldown == 0 && health128(*s) > kHealthy && !has_goods(*s)) {
            ship = s;
            break;
        }
    }
    if (ship == nullptr) {
        return;
    }
    std::int64_t best = -1;
    Target goal;
    std::uint16_t target = 0;
    for (std::size_t i = 0; i < m_world.islands().size(); ++i) {
        const auto island = static_cast<std::uint16_t>(i);
        if (knows_crops(p, island) || island_size(island) == 0) {
            continue;
        }
        if (island_of(island).discovered_by(p.player) && !island_allowed(p, island)) {
            continue;
        }
        if (rim_goal(*ship, island, best, goal)) {
            target = island;
        }
    }
    if (best < 0) {
        return;
    }
    ShipOrder order;
    order.player = p.player;
    order.ship = ship->id;
    order.target = goal;
    if (!execute(order).accepted) {
        return;
    }
    ShipNote& n = note(p, ship->id);
    n.patrol = false;
    n.mission = 10;
    n.param = target;
    n.counter = 2;
    log(p, "scouting island %u with ship %u", target, ship->id);
}

bool Engine::repair_may_start(bool improved, bool stalled, bool supplied) noexcept {
    return !improved || !stalled || supplied;
}

bool Engine::yard_calls(bool improved, std::uint32_t health, bool idle, bool patrol) noexcept {
    return health <= kHealthy && (health < kYardRecall || idle || (improved && patrol));
}

bool Engine::yard_builds(bool improved, bool order, bool repairing, bool calling) noexcept {
    return !improved || !order || repairing || !calling;
}

bool Engine::yard_service(AiPlayer& p) {
    // One ship at a time into the yard for repair.
    const Tile t = tile(p.yard_island, p.yard_x, p.yard_y);
    if (!t.valid() || t.prod != prod::kShipyard || t.owner != p.player) {
        p.yard_valid = false;
        return false;
    }
    const CostBuilding* yard = nullptr;
    for (const CostBuilding& b : m_world.cost_buildings()) {
        if (b.kind == CostBuilding::Kind::Shipyard && b.island == p.yard_island && b.x == p.yard_x && b.y == p.yard_y) {
            yard = &b;
        }
    }
    if (yard == nullptr) {
        return false;
    }
    // Open1602: an improved computer releases a ship whose repair has had no material for
    // kYardStalled cycles while neither the yard nor the city's Kontor holds any, and starts no
    // repair at such a yard until it does: its only ship lay at the yard for fourteen hours, and
    // its cities went without supply runs.
    constexpr std::uint8_t kYardStalled = 15;
    const auto material = [&] {
        const City* c = city(yard->island, island_of(yard->island).map.top(yard->x, yard->y).city);
        const auto has = [&](std::uint32_t in_yard, std::uint8_t w) {
            return w == 0 || in_yard != 0 || (c != nullptr && c->stock(w) != 0);
        };
        return has(yard->wood, t.type->raw_ware) && has(yard->cloth, t.type->raw2_ware);
    };
    const bool repairs = !rivals() || yard->idle_cycles < kYardStalled || material();
    if (yard->repair_ship != 0 && m_world.ship(yard->repair_ship) != nullptr) {
        if (!rivals() || yard->idle_cycles < kYardStalled || repairs) {
            return true;
        }
        ShipyardOrder release;
        release.player = p.player;
        release.island = p.yard_island;
        release.x = p.yard_x;
        release.y = p.yard_y;
        release.op = ShipyardOrder::Op::Repair;
        release.on = false;
        release.ship = yard->repair_ship;
        execute(release);
        const Ship* stopped = m_world.ship(release.ship);
        log(p, "ship %u: no material at the yard, repair stopped (health %u of 128)", release.ship,
            stopped != nullptr ? health128(*stopped) : 0U);
        return false;
    }
    // After such a stall a repair starts only once the yard itself holds the material: with the
    // Kontor's stock alone a called ship started and was released again ten seconds later, when
    // that stock went elsewhere (f43, eight empty calls). Or the Kontor holds a cart's load of what the
    // yard lacks: a yard without a ship fetches nothing, so it never held any again, and the ships
    // lay damaged beside it to the end.
    const auto supplied = [&] {
        const City* c = city(yard->island, t.city);
        const auto has = [&](std::uint32_t in_yard, std::uint8_t w) {
            constexpr std::uint32_t kLoad = 4 * kTon;  // in here: MSVC calls it unused outside (C4189)
            return w == 0 || in_yard != 0 || (c != nullptr && c->stock(w) >= kLoad);
        };
        return has(yard->wood, t.type->raw_ware) && has(yard->cloth, t.type->raw2_ware);
    };
    if (!repairs || !repair_may_start(rivals(), yard->idle_cycles >= kYardStalled, supplied())) {
        return false;
    }
    for (Ship* s : own_ships(p)) {
        if (!ship_idle(p, *s) ||
            !building_in_reach(m_world, m_buildings, p.yard_island, p.yard_x, p.yard_y, s->x, s->y)) {
            continue;
        }
        if (health128(*s) <= kHealthy) {
            ShipyardOrder order;
            order.player = p.player;
            order.island = p.yard_island;
            order.x = p.yard_x;
            order.y = p.yard_y;
            order.op = ShipyardOrder::Op::Repair;
            order.ship = s->id;
            if (execute(order).accepted && rivals()) {
                log(p, "ship %u: repair at the yard (health %u of 128)", s->id, health128(*s));
            }
            return false;
        }
        if (City* home = home_city(p)) {
            // A ship already in reach of the home Kontor stays idle: sent there again on every pass
            // it never became free for the other jobs (a new ship from a yard next to the Kontor).
            if (!ship_at_city(*s, *home)) {
                send_to_city(p, *s, *home);
            }
            arm_one(p, *home, *s);
        }
    }
    // The weakest ship that needs it comes to the yard.
    Ship* weakest = nullptr;
    for (Ship* s : own_ships(p)) {
        const std::uint32_t h = health128(*s);
        // Not one that would refuse the order (execute): its patrol was forgotten, and it sailed on for good.
        if (s->repairing || s->id == p.settle.ship || flag_keeps(rivals(), s->held, s->held && pirate_near(*s)) ||
            !yard_calls(rivals(), h, ship_idle(p, *s), note(p, s->id).patrol)) {
            continue;
        }
        if (weakest == nullptr || h < health128(*weakest)) {
            weakest = s;
        }
    }
    // Open1602 (P1): an improved computer pauses the ship its yard builds while it calls a damaged
    // ship in, as a player switches the yard off, so that the build does not use up the wood the
    // repair needs; the repair switches the yard on again, and so does the next look without one.
    // On main a yard stopped its repairs for want of wood 57 times in 72 runs (gate f41), with a
    // ship order pending in 20 of them.
    if (const bool builds =
            yard_builds(rivals(), yard->order != CostBuilding::kNoOrder, yard->repair_ship != 0, weakest != nullptr);
        rivals() && yard->order != CostBuilding::kNoOrder && yard->repair_ship == 0 && yard->enabled != builds) {
        ShipyardOrder pause;
        pause.player = p.player;
        pause.island = p.yard_island;
        pause.x = p.yard_x;
        pause.y = p.yard_y;
        pause.op = ShipyardOrder::Op::Enable;
        pause.on = builds;
        execute(pause);
        log(p, "yard on island %u: %s its ship", p.yard_island, builds ? "goes on with" : "pauses");
    }
    if (weakest != nullptr) {
        ShipOrder order;
        order.player = p.player;
        order.ship = weakest->id;
        order.target = Target::building(p.yard_island, p.yard_x, p.yard_y);
        execute(order);
        ShipNote& n = note(p, weakest->id);
        n.patrol = false;
        n.mission = 0;
    }
    return true;
}

Ship* Engine::pick_logistics_ship(AiPlayer& p, bool healthy) {
    // An idle ship with the fewest cannons, else the patrol with the fewest stops left
    // that lies at the end of a leg; a ship under way is never taken.
    // Open1602: an improved computer tells a trade ship from a warship by its type, as a player
    // does, not by the cannons on board: once trade ships were armed, the fewest-cannons pick passed
    // them over for an unarmed one that could not reach the Kontor, and the supply stopped.
    Ship* best = nullptr;
    std::uint32_t best_cannons = 50;
    const auto fewer = [&](const Ship& s) {
        if (best == nullptr) {
            return true;
        }
        if (rivals() && (free_holds(s) == 0) != (free_holds(*best) == 0)) {
            return free_holds(s) != 0;
        }
        if (rivals() && warship(s.figure) != warship(best->figure)) {
            return !warship(s.figure);
        }
        return s.cannons < best_cannons;
    };
    // Open1602: an improved computer sends no ship past a danger near it or the home Kontor that it
    // does not outgun (sails_safe); a stronger one goes, or the run waits.
    const City* home = home_city(p);
    std::uint32_t held = 0;  // ships passed over for it, told when no ship goes
    const auto unsafe = [&](const Ship& s) {
        // At the home Kontor it only unloads; a run out of it is weighed in supply_source.
        const bool no = rivals() && home != nullptr && !ship_at_city(s, *home) && !sails_safe(p, s, city_point(*home));
        held += no ? 1U : 0U;
        return no;
    };
    for (Ship* s : own_ships(p)) {
        ShipNote& n = note(p, s->id);
        if (!ship_idle(p, *s)) {
            continue;
        }
        if (n.cooldown > 0) {
            --n.cooldown;
            continue;
        }
        if ((healthy && health128(*s) <= kHealthy) || unsafe(*s)) {
            continue;
        }
        if (fewer(*s)) {
            best = s;
            best_cannons = s->cannons;
        }
    }
    if (best != nullptr) {
        return best;
    }
    std::uint32_t best_counter = 9;
    for (Ship* s : own_ships(p)) {
        const ShipNote& n = note(p, s->id);
        // Taking patrols while they sailed turned them into supply runs about twice as often as
        // in the original (62 against 33 new jobs in game10.gam over 31 minutes, 2026-10-27).
        if (!n.patrol || ship_moving(*s) || !s->route.active || (healthy && health128(*s) <= kHealthy) || unsafe(*s)) {
            continue;
        }
        if (n.counter < best_counter) {
            best = s;
            best_counter = n.counter;
        }
    }
    if (best != nullptr || !rivals()) {
        return best;
    }
    // Open1602: an improved computer whose ships all patrol takes the one with the fewest cannons
    // under way: a patrol never lies at the end of a leg long enough, so a computer that had set
    // every ship to guard its island sent no supply run for six hours while its colony held
    // 99 t of the tobacco its home city waited for.
    for (Ship* s : own_ships(p)) {
        const ShipNote& n = note(p, s->id);
        if (!n.patrol || !s->route.active || (healthy && health128(*s) <= kHealthy) || unsafe(*s)) {
            continue;
        }
        if (fewer(*s)) {
            best = s;
            best_cannons = s->cannons;
        }
    }
    if (best == nullptr && held != 0) {
        log(p, "supply waits: %u ships do not outgun a danger by them or off home", held);
    }
    return best;
}

Ship* Engine::pick_patrol_ship(AiPlayer& p, bool healthy) {
    // An idle ship with the most cannons; worn-out patrols go home.
    const std::vector<Ship*> ships = own_ships(p);
    const City* home = home_city(p);
    Ship* best = nullptr;
    std::int32_t best_cannons = -1;
    for (Ship* s : ships) {
        ShipNote& n = note(p, s->id);
        const bool worn = healthy && health128(*s) < kWornPatrol;
        if (n.patrol && (n.counter == 0 || worn)) {
            if (n.counter != 0 && !classic() && (home == nullptr || !carries_goods_for(*s, *home))) {
                // Open1602: a damaged patrol with nothing for home stops where it is and waits there
                // until the yard calls it. Sent home, it came straight back out on the next patrol and
                // was sent home again, so that the damaged ships of a long war crowded the home Kontor.
                stop_ship(p, *s);
            } else if (home != nullptr) {
                send_to_city(p, *s, *home);
            }
            continue;
        }
        if (!ship_idle(p, *s)) {
            continue;
        }
        if (n.cooldown > 0) {
            // Open1602: pick_logistics_ship counted this pass; counted again here, once per city short
            // of patrols, a wait ended after half its passes.
            if (classic()) {
                --n.cooldown;
            }
            continue;
        }
        if (worn && !classic()) {
            continue;  // Open1602: it would be called back at the next look; it waits for the yard
        }
        if (ships.size() == 1 && (home == nullptr ? has_goods(*s) : carries_goods_for(*s, *home))) {
            continue;
        }
        // Open1602: an improved computer sends its warships on patrol first, by type.
        const bool by_type = rivals() && best != nullptr && warship(s->figure) != warship(best->figure);
        if (by_type ? warship(s->figure) : static_cast<std::int32_t>(s->cannons) > best_cannons) {
            best = s;
            best_cannons = s->cannons;
        }
    }
    return best;
}

std::uint32_t Engine::patrols(AiPlayer& p, std::uint16_t island) {
    std::uint32_t n = 0;
    for (const ShipNote& note_ : p.ships) {
        const Ship* s = m_world.ship(note_.id);
        n += s != nullptr && note_.patrol && note_.mission == 0 && note_.patrol_island == island && s->route.active
                 ? 1U
                 : 0U;
    }
    return n;
}

void Engine::patrol_route(AiPlayer& p, Ship& s, std::uint16_t island) {
    // The corners of the island's rectangle, a little apart each time, in a loop.
    const WorldIsland& isl = island_of(island);
    const std::int32_t r1 = static_cast<std::int32_t>(rng().next() & 3U);
    const std::int32_t r2 = static_cast<std::int32_t>(rng().next() & 3U);
    const auto x0 = static_cast<std::int32_t>(isl.x) - r1;
    const auto y0 = static_cast<std::int32_t>(isl.y) - r2;
    const std::int32_t x1 = static_cast<std::int32_t>(isl.x + isl.map.width()) - 1 + r2;
    const std::int32_t y1 = static_cast<std::int32_t>(isl.y + isl.map.height()) - 1 + r1;
    const auto clamp_x = [&](std::int32_t x) {
        return static_cast<std::uint32_t>(
            std::clamp<std::int32_t>(x, 0, static_cast<std::int32_t>(m_world.width()) - 1));
    };
    const auto clamp_y = [&](std::int32_t y) {
        return static_cast<std::uint32_t>(
            std::clamp<std::int32_t>(y, 0, static_cast<std::int32_t>(m_world.height()) - 1));
    };
    const std::array<Target, 4> corners{
        Target::position(clamp_x(x0), clamp_y(y0)), Target::position(clamp_x(x1), clamp_y(y0)),
        Target::position(clamp_x(x1), clamp_y(y1)), Target::position(clamp_x(x0), clamp_y(y1))};
    RouteEdit e;
    e.player = p.player;
    e.ship = s.id;
    e.op = RouteEdit::Op::ClearStop;
    e.stop = 0xFF;
    execute(e);
    for (std::uint8_t i = 0; i < 4; ++i) {
        RouteEdit stop;
        stop.player = p.player;
        stop.ship = s.id;
        stop.op = RouteEdit::Op::SetStop;
        stop.stop = i;
        stop.target = corners[i];
        execute(stop);
    }
    RouteEdit way;
    way.player = p.player;
    way.ship = s.id;
    way.op = RouteEdit::Op::OneWay;
    way.on = false;
    execute(way);
    RouteEdit start;
    start.player = p.player;
    start.ship = s.id;
    start.op = RouteEdit::Op::Start;
    execute(start);
    ShipNote& n = note(p, s.id);
    n.patrol = true;
    n.patrol_island = island;
    n.mission = 0;
    n.counter = s.cannons < 4 ? 3 : static_cast<std::uint8_t>(8 - r1 - r2);
    n.last_stop = s.route.current;
}

bool Engine::city_known(const AiPlayer& p, const City& c) const {
    // Open1602: a player knows of another's city only on an island they have discovered. A
    // computer below the hardest level knows no more.
    return sees_all(p.player) || island_of(c.island).discovered_by(p.player);
}

bool Engine::kontor_known(const AiPlayer& p, const City& c) const {
    // Open1602 (C4): a player sees a partner's prices and offer in its Kontor's window, which they
    // open by clicking the Kontor of a city they know of (with a trade treaty).
    return city_known(p, c);
}

bool Engine::tools_critical(const City& c, std::uint8_t w) const {
    return rivals() && w == m_buildings.materials().tools && c.available(w) < kMinSupplyRun;
}

bool Engine::awaits_first_farm(const AiPlayer& p, const City& c) const {
    if (!rivals() || p.pirates || is_home(p, c) || population(c) != 0 || !c.warehouse_x ||
        c.stock(m_buildings.materials().bricks) >= kStarterRun) {
        return false;
    }
    const auto plan =
        std::ranges::find_if(p.plans, [&](const CityPlan& r) { return r.island == c.island && r.city == c.index; });
    return plan != p.plans.end() && plan->stage == stage::kColony &&
           std::ranges::none_of(kFieldSlots, [&](std::uint8_t slot) { return plan->slots[slot].count != 0; });
}

Engine::Inbound Engine::inbound(const AiPlayer& p, const City& to, std::uint8_t w) {
    const Target at = Target::city_of(to.island, to.index);
    Inbound in;
    for (const Ship* s : own_ships(p)) {
        const TradeRoute& route = s->route;
        if (!route.active || s->held || s->sinking) {
            continue;
        }
        auto aboard = s->load(w);
        auto total = aboard;
        for (std::size_t i = route.current; i < route.stops.size(); ++i) {
            const RouteStop& stop = route.stops[i];
            std::uint32_t load = 0;
            std::uint32_t unload = 0;
            for (const RouteEntry& e : stop.entries) {
                if (e.ware == w) {
                    (e.unload ? unload : load) += e.amount;
                }
            }
            // Cargo for another port and later pickups cannot cover this delivery.
            if (stop.target == at) {
                in.aboard += std::min(aboard, unload);
                in.total += std::min(total, unload);
            }
            aboard -= std::min(aboard, unload);
            total -= std::min(total, unload);
            total = std::max(total, load);
        }
    }
    return in;
}

bool Engine::own_freight_covers(AiPlayer& p, const City& c, std::uint8_t w, std::uint32_t use, std::uint32_t wanted) {
    // The bid asks for ten minutes of the next rise's use, own runs stop far below that: the free
    // trader filled the gap at up to twice what the colony got for the same good
    // (docs/industrialist.md).
    if (!industrialist(p)) {
        return false;
    }
    std::uint32_t supply_target = 0;
    const auto wares = supply_wares(p, c, &supply_target);
    if (std::ranges::count(wares, w) == 0) {
        return false;
    }
    // No run has filled it up for a quarter of an hour: they come back empty, or go elsewhere.
    const std::uint32_t target = std::max(supply_target, pause_stock(p, c, w));
    const auto minutes = c.ledger.last_minutes(w);
    if (minutes.size() >= GoodsLedger::kQuarterMinutes &&
        std::all_of(minutes.end() - std::ptrdiff_t{GoodsLedger::kQuarterMinutes}, minutes.end(),
                    [&](const GoodsLedger::Sample& m) { return m.stock < target; })) {
        return false;
    }
    const auto at = city_point(c);
    const Target port = Target::city_of(c.island, c.index);
    constexpr std::uint32_t loading = 60;  // seconds at each end, as in supply_ships_for
    const auto lasts = [&](std::uint64_t stock, std::uint32_t seconds) {
        return stock * 60 >= std::uint64_t{use} * seconds;
    };
    // A run that has the good aboard or loads it on its way here, followed as Fleet::route_city_stop
    // moves goods: each stop unloads first and then fills up to its amount. A booked load counts only at
    // an own port the ship can call at, as far as other own runs leave it any: it may be used up or sold
    // since the run was planned. A partner's goods count once aboard. A run with a few tonnes covers
    // nothing: they followed each other while the town ran dry.
    struct Delivery {
        std::uint32_t load = 0;
        std::uint32_t seconds = 0;  ///< until it is unloaded
    };
    const auto brings = [&](const Ship& s) -> Delivery {
        if (!s.route.active || s.held || s.sinking || s.repairing || (p.yard_valid && health128(s) < kYardRecall) ||
            !sails_safe(p, s, at)) {
            return {};
        }
        std::pair<std::int32_t, std::int32_t> x{s.x, s.y};
        std::uint32_t seconds = 0;
        std::uint32_t load = s.load(w);
        for (const RouteStop& stop : s.route.stops | std::views::drop(s.route.current)) {
            const City* to =
                stop.target.kind == Target::Kind::City ? city(stop.target.island, stop.target.city) : nullptr;
            if (to == nullptr) {
                continue;
            }
            seconds += sail_seconds(p, x, city_point(*to), &s) + loading;
            x = city_point(*to);
            std::uint32_t unloads = 0;
            std::uint32_t fills = 0;
            for (const RouteEntry& e : stop.entries) {
                if (e.ware == w) {
                    (e.unload ? unloads : fills) += e.amount;
                }
            }
            unloads = std::min(unloads, load);
            if (stop.target == port && unloads >= kMinSupplyRun) {
                return lasts(c.available(w), seconds) ? Delivery{unloads, seconds} : Delivery{};
            }
            load -= unloads;
            if (fills > load && to->owner == p.player && port_safe(p, s, x)) {
                // unbooked() takes off this ship's own booking too.
                const std::uint64_t own = still_loads(fills, s.load(w), false);
                load += std::min(fills - load, unbooked(p, *to, w, to->stock(w) + own, 0));
            }
        }
        return {};
    };
    const auto ships = own_ships(p);
    std::uint64_t held = c.available(w);
    for (const Ship* s : ships) {
        held += brings(*s).load;
    }
    if (held > c.available(w) && held >= wanted) {
        return true;
    }
    // Else a ship that can still be sent for the rest, to an own city that keeps enough. Own goods replace the
    // purchase only where they fill the bid: a town that uses more than its colony makes needs both.
    std::uint32_t pickup = 0;
    const auto src = supply_source(p, c, w, &pickup);
    if (!src || pickup < kMinSupplyRun || held + pickup < wanted ||
        (&c != home_city(p) && run_urgency(p, c, w, supply_target) == kNoUrgency)) {
        return false;
    }
    const City& source = m_world.cities()[*src];  // ai-view: eigen: only the owner of another's is read
    if (source.owner != p.player) {
        return false;
    }
    // What the runs fill up to (home_supply_route). Where the next rise asks for more (ascent_ready),
    // the bid still brings the rest.
    const auto from = city_point(source);
    const std::uint32_t full = std::max(target, supply_buffer(supply_target, 2 * sail_seconds(p, at, from)));
    if (full < std::uint64_t{kAscentStockMinutes} * use) {
        return false;
    }
    return std::ranges::any_of(ships, [&](const Ship* s) {
        // A damaged ship goes to the yard next, where there is one (yard_service).
        if (s->held || s->sinking || s->repairing || (p.yard_valid && !healthy(*s)) || !port_safe(p, *s, from) ||
            !port_safe(p, *s, at)) {
            return false;
        }
        const std::uint32_t back = sail_seconds(p, from, at, s) + 2 * loading;
        const ShipNote& n = note(p, s->id);
        if ((ship_idle(p, *s) || (n.patrol && s->route.active)) && n.cooldown == 0 && free_holds(*s) != 0 &&
            sails_safe(p, *s, from)) {
            return lasts(held, sail_seconds(p, {s->x, s->y}, from, s) + back);
        }
        // One that brings a part goes again once it has landed.
        const std::uint32_t round = sail_seconds(p, at, from, s) + back;
        if (const Delivery run = brings(*s); run.load != 0) {
            return lasts(held, run.seconds + round);
        }
        // Busy elsewhere, it is needed only once the stock falls below what the runs fill up to.
        return c.stock(w) >= full && lasts(held, round);
    });
}

std::uint32_t Engine::colony_tools_short(const AiPlayer& p, const City& c) {
    if (!industrialist(p) || is_home(p, c) || population(c) != 0 || !c.warehouse_x) {
        return 0;
    }
    const auto plan =
        std::ranges::find_if(p.plans, [&](const CityPlan& r) { return r.island == c.island && r.city == c.index; });
    if (plan == p.plans.end() || plan->stage != stage::kColony || plan->slots[kSlotToolsmith].count != 0) {
        return 0;
    }
    const std::uint32_t target = tool_stock(p, c, *plan);
    const auto tools = m_buildings.materials().tools;
    const std::uint32_t have = c.available(tools) + inbound(p, c, tools).total;
    return have < target ? buy_limit(target) - have : 0U;
}

std::uint32_t Engine::tools_for_colonies(const AiPlayer& p, const City& from) {
    // What a colony lacks is worth more than its sale: the colony buys it back from the free trader
    // at a higher price. Only while a ship can bring it, and not for good: a colony no run has filled
    // up for a quarter of an hour, with every ship busy elsewhere, holds no more gold back.
    const auto tools = m_buildings.materials().tools;
    std::uint32_t held = 0;
    for (const City* c : view(p).own_cities()) {
        const std::uint32_t lacks = c->island != from.island ? colony_tools_short(p, *c) : 0U;
        if (lacks == 0) {
            continue;
        }
        const auto minutes = c->ledger.last_minutes(tools);
        const auto plan = std::ranges::find_if(
            p.plans, [&](const CityPlan& r) { return r.island == c->island && r.city == c->index; });
        const std::uint32_t target = tool_stock(p, *c, *plan);
        if (minutes.size() >= GoodsLedger::kQuarterMinutes &&
            std::all_of(minutes.end() - std::ptrdiff_t{GoodsLedger::kQuarterMinutes}, minutes.end(),
                        [&](const GoodsLedger::Sample& m) { return m.stock < target; })) {
            continue;
        }
        const auto reaches = [&](const Ship* s) {
            return !s->held && !s->sinking && port_safe(p, *s, city_point(from)) && port_safe(p, *s, city_point(*c));
        };
        held += std::ranges::any_of(own_ships(p), reaches) ? lacks : 0U;
    }
    return held;
}

std::uint32_t Engine::supply_reserve(std::uint8_t w) const {
    const auto& m = m_buildings.materials();
    return (w == m.tools || w == m.bricks || w == m.wood) ? kMaterialReserve : 5 * kTon;
}

std::optional<std::size_t> Engine::supply_source(AiPlayer& p, const City& to, std::uint8_t w, std::uint32_t* pickup,
                                                 const Ship* ship, const City* previous, std::uint32_t min_run,
                                                 std::int64_t committed) {
    // An own city on another island with goods to spare, else the cheapest Kontor
    // of a partner with a trade treaty.
    const auto& m = m_buildings.materials();
    const std::uint32_t reserve = supply_reserve(w);
    const auto& cities = m_world.cities();
    if (rivals()) {
        // Open1602: an improved computer weighs the way. Its nearest own city with goods to spare,
        // else the partner whose price, raised by the hours at sea, is lowest: ten minutes away
        // count as the price twice.
        const auto nearest_to = [&](std::pair<std::int32_t, std::int32_t> at, const City& c) {
            return nearest_kontor(m_world, m_buildings, c, at.first, at.second).value_or(city_point(c));
        };
        // A colony without a farm yet gets its first materials from own cities only, and the
        // Industrialist's colony without people its tools.
        const bool starter = pickup && (((w == m.tools || w == m.bricks || w == m.wood) && awaits_first_farm(p, to)) ||
                                        (w == m.tools && colony_tools_short(p, to) != 0));
        // Compare both legs once a ship is assigned. A second pickup starts at the first port.
        const auto via = [&](const City& source, std::uint32_t available) {
            if (!ship) {
                return freight_forecast(p, source, to);
            }
            // Each leg to the Kontor the ship would dock at (Rules::more_kontors), the nearest to where it starts.
            const auto from = previous ? nearest_to({ship->x, ship->y}, *previous)
                                       : std::pair<std::int32_t, std::int32_t>{ship->x, ship->y};
            const auto port = nearest_to(from, source);
            const auto back = sail_seconds(p, port, nearest_to(port, to), ship);
            if (!previous) {
                RouteStop trip[] = {{Target::city_of(source.island, source.index), {}},
                                    {Target::city_of(to.island, to.index), {}}};
                trip[0].entries[0] = {w, false, std::min(available, kHoldCapacity)};
                if (const auto seconds = m_sim.fleet().freight_seconds(*ship, trip)) {
                    return *seconds;
                }
            }
            return sail_seconds(p, from, port, ship) + back;
        };
        std::optional<std::size_t> nearest;
        std::optional<std::uint32_t> nearest_s;
        std::optional<std::size_t> best;
        std::uint64_t best_cost = 0;
        // Open1602: nor from a port with a danger the ship does not outgun (sails_safe). Asked after
        // the goods: it looks at every ship.
        const auto safe = [&](const City& c) { return ship == nullptr || sails_safe(p, *ship, city_point(c)); };
        for (std::size_t i = 0; i < cities.size(); ++i) {
            const City& c = cities[i];
            // A partner on the city's own island is the trade cart's (cart_supply): a ship sails there
            // only where no cart gets through.
            const bool same_island = c.island == to.island;
            if (same_island &&
                (c.owner == p.player || !to.warehouse_x || !to.warehouse_y || !c.warehouse_x || !c.warehouse_y)) {
                continue;
            }
            if (c.owner == p.player) {
                // Not from a city that uses more of it than it makes for one that makes more than it
                // uses, nor from one a ship brings it to: jewellery and clothes went back and forth
                // between two cities a minute apart, eight runs each way within two hours.
                const bool takes = supply(c, w) <= demand(c, w) && supply(to, w) > demand(to, w);
                if (takes || std::ranges::count(routed_wares(p, 0, c), w) != 0) {
                    continue;
                }
                const bool relief = min_run == kEmergencyRun && w != m.tools;  // only for cargo_critical
                const auto spare = relief ? relief_spare(c, w, is_home(p, c)) : city_spare(p, c, w, reserve, min_run);
                if (spare == 0) {
                    continue;
                }
                const auto available = pickup ? unbooked(p, c, w, spare, min_run) : spare;
                if (available == 0 || !safe(c)) {
                    continue;
                }
                // No course search for the common case of one eligible supplier.
                if (nearest) {
                    if (!nearest_s) {
                        nearest_s = via(cities[*nearest], pickup ? *pickup : 0);
                    }
                    const auto seconds = via(c, available);
                    if (seconds >= *nearest_s) {
                        continue;
                    }
                    nearest_s = seconds;
                }
                if (pickup) {
                    *pickup = available;
                }
                nearest = i;
                continue;
            }
            if (nearest || starter) {
                continue;
            }
            // Not to a Kontor whose towers fire on the ship: no partner without peace but the
            // pirates, with whom everyone trades at war as in the original.
            if (m_world.player(c.owner) == nullptr ||
                m_world.diplomacy().relation(p.player, c.owner).trade != Treaty::Signed || !kontor_known(p, c) ||
                (m_world.diplomacy().hostile(p.player, c.owner) &&
                 !m_world.acts_as(c.owner, FactionBehaviour::Pirates))) {
                continue;
            }
            const City::Trade* t = c.trade_of(w);
            if (t == nullptr || t->sell_price >= 1000) {
                continue;
            }
            auto available = partner_spare(p, c, w, min_run);
            if (industrialist(p) && t->sell_price != 0) {
                // Fleet::move_goods buys whole tons. Both pickups share the gold above the reserve.
                const auto gold = m_sim.fleet().trade_money(player(p)) - committed;
                const auto affordable = gold / t->sell_price * kTon;
                if (affordable < min_run) {
                    continue;
                }
                available = static_cast<std::uint32_t>(std::min<std::int64_t>(available, affordable));
            }
            if (available == 0 || !safe(c)) {
                continue;
            }
            const std::uint64_t cost = std::uint64_t{t->sell_price} * (600 + via(c, available));
            if ((!best || cost < best_cost) && !(same_island && cart_gets_through(p, to, c))) {
                best = i;
                best_cost = cost;
                if (pickup != nullptr) {
                    *pickup = available;
                }
            }
        }
        // Open1602: a city out of tools builds nothing. Where no source spares a full run, a small
        // one gets construction going (none of eight large towns got tools
        // while their donors held 23 to 29 t). Forecasts keep counting full runs only.
        // The Industrialist's cities also get a small run of consumer goods their people run out of:
        // a colony with few people kept 15 to 29 t of alcohol while the capital had none.
        if (!nearest && !best && pickup && min_run == kMinSupplyRun &&
            (tools_critical(to, w) || cargo_critical(p, to, w))) {
            return supply_source(p, to, w, pickup, ship, previous, kEmergencyRun, committed);
        }
        // Nor does a colony without the bricks of its first farm: that farm's worth is a run too.
        if (!nearest && starter && w == m.bricks && min_run == kMinSupplyRun) {
            return supply_source(p, to, w, pickup, ship, previous, kStarterRun, committed);
        }
        return nearest ? nearest : best;
    }
    for (std::size_t i = 0; i < cities.size(); ++i) {
        const City& c = cities[i];
        if (c.owner == p.player && c.island != to.island && c.stock(w) > reserve) {
            return i;
        }
    }
    std::optional<std::size_t> best;
    std::uint16_t best_price = 1000;
    for (std::size_t i = 0; i < cities.size(); ++i) {
        const City& c = cities[i];
        const Player* o = m_world.player(c.owner);
        // Any partner with a trade treaty, the pirates' nest and the natives' villages too, as in the
        // original.
        if (c.owner == p.player || o == nullptr) {
            continue;
        }
        if (m_world.diplomacy().relation(p.player, c.owner).trade != Treaty::Signed) {
            continue;
        }
        const City::Trade* t = c.trade_of(w);
        if (t == nullptr || !t->sell || c.stock(w) <= t->keep + 5 * kTon) {
            continue;
        }
        if (t->sell_price < best_price) {
            best = i;
            best_price = t->sell_price;
        }
    }
    return best;
}

std::vector<std::uint8_t> Engine::supply_wares(const AiPlayer& p, const City& home, std::uint32_t* target) const {
    std::vector<std::uint8_t> wares{m_buildings.food_ware(), m_buildings.materials().tools,
                                    m_buildings.materials().bricks, m_buildings.materials().wood, ware::kCloth};
    *target = 10 * kTon;
    // Open1602: an improved rival also the goods its houses will want once they rise (demand_ahead).
    const auto wanted = [&](std::uint8_t w) { return (rivals() ? demand_ahead(home, w) : demand(home, w)) > 0; };
    if (wanted(ware::kSpices) || wanted(ware::kTobaccoGoods) || p.max_stage > 30) {
        wares.insert(wares.end(), {ware::kTobaccoGoods, ware::kSpices, ware::kAlcohol, ware::kOre, ware::kIron});
        *target = 20 * kTon;
    }
    if (wanted(ware::kCocoa) || p.max_stage > 39) {
        wares.insert(wares.end(), {ware::kCocoa, ware::kClothes});
        *target = 30 * kTon;
    }
    if (p.max_stage > 49) {
        wares.insert(wares.end(), {ware::kGold, ware::kJewellery});
        *target = 40 * kTon;
    }
    // Open1602: the Industrialist's capital without a vein, ore from its own mine elsewhere
    // (ore_supplier), also before the stage above lists it (seed 3 of the ore-supply runs).
    const auto mine_elsewhere = [&](const CityPlan& r) {
        const City* c = city(r.island, r.city);
        return r.island != home.island && r.slots[kSlotIronMine].count != 0 && c != nullptr && c->owner == p.player;
    };
    if (rivals() && !p.pirates && p.strategy.character == character::kIndustrialist &&
        std::ranges::find(wares, ware::kOre) == wares.end() && &home == growth_capital(p) &&
        std::ranges::none_of(island_of(home.island).header.deposits,
                             [&](const auto& d) { return mineable(p, d, ware::kOre); }) &&
        std::ranges::any_of(p.plans, mine_elsewhere)) {
        wares.push_back(ware::kOre);
    }
    // Open1602: an improved computer brings first what runs out soonest (supply_urgency), so that
    // cloth or alcohol at the end of the list waits no longer behind building materials in store.
    // Food that runs out within kHomeFirstMinutes comes before all: a run for 10 t of tobacco goods
    // took the only ship thirteen minutes away while the city's food ran out.
    if (rivals()) {
        const std::uint32_t keep = *target;
        const std::uint8_t food = m_buildings.food_ware();
        std::ranges::stable_sort(wares, {}, [&](std::uint8_t w) {
            const std::uint64_t urgency = supply_urgency(home, w, keep);
            const bool hungry = w == food && urgency < std::uint64_t{kHomeFirstMinutes} * 256;
            return std::pair{hungry ? 0 : 1, urgency};
        });
    }
    return wares;
}

namespace {

/// The wares a route unloads (at `to` only, when given).
void unloaded_wares(const TradeRoute& route, std::vector<std::uint8_t>& out, const Target* to = nullptr,
                    std::uint8_t exclude = 0) {
    for (const RouteStop& stop : route.stops) {
        if (to != nullptr && !(stop.target == *to)) {
            continue;
        }
        for (const RouteEntry& e : stop.entries) {
            if (e.ware != 0 && e.ware != exclude && e.unload) {
                out.push_back(e.ware);
            }
        }
    }
}

}  // namespace

bool Engine::cart_gets_through(const AiPlayer& p, const City& home, const City& to) {
    // Asked for every ware of a pass: kept while neither a tile of the island nor a player's gates change.
    const std::uint64_t gates = m_sim.m_fleet.closed_gates();
    const std::uint64_t revision = island_revision(home.island);
    CartWay& way = m_cart_ways[{home.island, home.index, to.index}];
    if (way.revision != revision || way.gates != gates) {
        const WorldIsland& isl = island_of(home.island);
        way = {revision, gates,
               m_sim.m_fleet.cart_gets_to(p.player, isl.x + *home.warehouse_x, isl.y + *home.warehouse_y,
                                          Target::city_of(to.island, to.index))};
    }
    return way.open;
}

void Engine::cart_supply(AiPlayer& p) {
    // Open1602's computers: a city buys what it lacks from a partner's city on its own island with
    // its trade cart, as players do, before a ship sails for it. The original's computers never
    // send a cart out.
    if (classic()) {
        return;
    }
    for (std::size_t h = 0; h < m_world.cities().size(); ++h) {
        const City& home = m_world.cities()[h];
        if (home.owner != p.player || !home.warehouse_x || !home.warehouse_y) {
            continue;
        }
        const Ship* cart = trade_cart_of(m_world, p.player, home.island);
        const Target home_stop = Target::city_of(home.island, home.index);
        // Who could attack a cart on the island: soldiers and towers of players without peace
        // (island_enemies, as Combat's hostile); asked once, and only where a road is weighed.
        std::optional<std::vector<PlayerId>> foes;
        const auto enemies = [&]() -> const std::vector<PlayerId>& {
            if (!foes) {
                foes = island_enemies(p, home.island);
            }
            return *foes;
        };
        if (cart != nullptr && (cart->route.active || ship_moving(*cart))) {
            // On its way out: home again when an enemy comes near the rest of its road and none
            // near its road home, held there for kCartHold passes so that it does not go and turn
            // by turns. With an enemy near both it drives on: home would bring it to the enemy.
            const TradeRoute& r = cart->route;
            std::vector<TilePos> back_road;
            if (r.active && r.current < r.stops.size() && !(r.stops[r.current].target == home_stop) &&
                !enemies().empty() && view(p).danger_over_road(enemies(), home.island, cart_road(*cart)) &&
                m_sim.m_fleet.cart_way(p.player, static_cast<std::uint32_t>(cart->x),
                                       static_cast<std::uint32_t>(cart->y), home_stop, &back_road) &&
                !view(p).danger_over_road(enemies(), home.island, back_road)) {
                ShipOrder back;
                back.player = p.player;
                back.ship = cart->id;
                back.target = home_stop;
                if (execute(back).accepted) {
                    note(p, cart->id).cooldown = kCartHold;
                    log(p, "trade cart %u turns home on island %u: an enemy near its road", cart->id, home.island);
                }
            }
            continue;  // on its way
        }
        if (cart != nullptr) {
            if (const auto held = std::ranges::find(p.ships, cart->id, &ShipNote::id);
                held != p.ships.end() && held->cooldown > 0) {
                --held->cooldown;
                continue;  // turned home: held
            }
        }
        std::uint32_t target = 0;
        const std::vector<std::uint8_t> wares = supply_wares(p, home, &target);
        // Natives give their goods for goodwill, which goods they take bring: cloth or alcohol from
        // home, a cart load of it (10 t) while home keeps 5 t; nothing where they take neither.
        const auto natives_gift = [&](const City& c) -> std::uint8_t {
            for (const std::uint8_t g : {ware::kCloth, ware::kAlcohol}) {
                const City::Trade* t = c.trade_of(g);
                if (t != nullptr && t->buy && c.stock(g) + kTon <= t->limit && home.stock(g) >= 15 * kTon) {
                    return g;
                }
            }
            return 0;
        };
        const auto goodwill = [&](const City& c) { return p.player < c.goodwill.size() ? c.goodwill[p.player] : 0U; };
        // A partner the cart cannot drive to and back from stays with the supply ships: forests or
        // walls can part two cities of an island.
        // Open1602: nor one whose road (the cart's from where it stands) passes an enemy soldier or
        // tower (View::danger_over_road); the next partner with a clear road is taken instead. Where
        // the road is longer than one plan, the cart waits while any enemy soldier is on the island.
        const WorldIsland& home_isl = island_of(home.island);
        bool blocked = false;  // a partner was passed over for an enemy near its road
        std::vector<TilePos> road;
        const auto cart_gets_there = [&](const City& c) {
            const Target to = Target::city_of(c.island, c.index);
            Fleet& fleet = m_sim.m_fleet;
            const std::uint32_t x = cart != nullptr ? cart->x : home_isl.x + *home.warehouse_x;
            const std::uint32_t y = cart != nullptr ? cart->y : home_isl.y + *home.warehouse_y;
            if (!cart_gets_through(p, home, c) || !fleet.cart_way(p.player, x, y, to, &road)) {
                return false;
            }
            if (enemies().empty()) {
                return true;
            }
            const bool danger = road.size() >= kMaxCartRuns ? island_threat(p, home.island) != 0
                                                            : view(p).danger_over_road(enemies(), home.island, road);
            blocked = blocked || danger;
            return !danger;
        };
        std::optional<std::size_t> source;
        std::uint8_t ware = 0;
        for (const std::uint8_t w : wares) {
            if (home.stock(w) >= target) {
                continue;
            }
            std::uint16_t best_price = 1000;
            for (std::size_t i = 0; i < m_world.cities().size(); ++i) {
                const City& c = m_world.cities()[i];
                // Only to partners at peace: a cart drives overland, through the partner's warriors
                // or soldiers (a scenario may leave a trade treaty with natives it is at war with).
                if (c.island != home.island || c.owner == p.player || !c.warehouse_x || !c.warehouse_y ||
                    m_world.player(c.owner) == nullptr ||
                    m_world.diplomacy().relation(p.player, c.owner).trade != Treaty::Signed ||
                    m_world.diplomacy().hostile(p.player, c.owner)) {
                    continue;
                }
                const City::Trade* t = c.trade_of(w);
                if (t == nullptr || !t->sell || c.stock(w) <= t->keep + 5 * kTon || t->sell_price >= best_price) {
                    continue;
                }
                // Not to natives who would give nothing (too little goodwill for a ton) and take no gift.
                if (m_world.acts_as(c.owner, FactionBehaviour::Natives) &&
                    goodwill(c) < std::max<std::uint32_t>(1, m_world.goods().price(w) * 42U / 128U) &&
                    natives_gift(c) == 0) {
                    continue;
                }
                if (!cart_gets_there(c)) {
                    continue;
                }
                source = i;
                best_price = t->sell_price;
            }
            if (source) {
                ware = w;
                break;
            }
        }
        cart_wait_logged(p, home, !source && blocked);
        if (!source) {
            continue;
        }
        const City& from = m_world.cities()[*source];
        const std::uint8_t home_index = home.index;
        const std::uint16_t island = home.island;
        const Target load = Target::city_of(from.island, from.index);
        const std::uint32_t amount = std::max<std::uint32_t>(target - home.stock(ware), 5 * kTon);
        // A gift only while the goodwill there would not pay for the load.
        const std::uint64_t needed =
            std::uint64_t{std::max<std::uint32_t>(1, m_world.goods().price(ware) * 42U / 128U)} * amount / kTon;
        const std::uint8_t gift =
            m_world.acts_as(from.owner, FactionBehaviour::Natives) && goodwill(from) < needed ? natives_gift(from) : 0;
        std::uint32_t id = cart != nullptr ? cart->id : 0;
        if (cart == nullptr) {
            const WorldIsland& isl = island_of(island);
            CartRequest request;
            request.player = p.player;
            request.island = island;
            request.city = home_index;
            request.x = static_cast<std::uint16_t>(isl.x + *from.warehouse_x);
            request.y = static_cast<std::uint16_t>(isl.y + *from.warehouse_y);
            if (!execute(request).accepted) {
                continue;
            }
            const Ship* made = trade_cart_of(m_world, p.player, island);
            if (made == nullptr) {
                continue;
            }
            id = made->id;
            log(p, "trade cart %u on island %u", id, island);
        }
        // Load at the partner, unload at home, once.
        const auto edit = [&](RouteEdit e) {
            e.player = p.player;
            e.ship = id;
            execute(e);
        };
        RouteEdit clear;
        clear.op = RouteEdit::Op::ClearStop;
        clear.stop = 0xFF;
        edit(clear);
        // To natives first the gift from home, unloaded there before the ware is loaded.
        struct Stop {
            Target target;
            std::vector<RouteEntry> entries;
        };
        std::vector<Stop> stops;
        if (gift != 0) {
            stops.push_back(Stop{home_stop, {RouteEntry{gift, false, kCartHoldCapacity}}});
            stops.push_back(Stop{load, {RouteEntry{gift, true, kCartHoldCapacity}, RouteEntry{ware, false, amount}}});
        } else {
            stops.push_back(Stop{load, {RouteEntry{ware, false, amount}}});
        }
        // Home again: the ware, and what natives left of a gift, back into the home city's stock.
        Stop back{home_stop, {RouteEntry{ware, true, 50 * kTon}}};
        for (const std::uint8_t g : {assets::ware::kCloth, assets::ware::kAlcohol}) {
            const bool on_board = cart != nullptr && std::any_of(cart->cargo.begin(), cart->cargo.end(),
                                                                 [g](const CargoSlot& c) { return c.ware == g; });
            if (g != ware && (g == gift || on_board)) {
                back.entries.push_back(RouteEntry{g, true, kCartHoldCapacity});
            }
        }
        stops.push_back(std::move(back));
        for (std::size_t i = 0; i < stops.size(); ++i) {
            RouteEdit stop;
            stop.op = RouteEdit::Op::SetStop;
            stop.stop = static_cast<std::uint8_t>(i);
            stop.target = stops[i].target;
            edit(stop);
            for (std::size_t e = 0; e < stops[i].entries.size(); ++e) {
                RouteEdit entry;
                entry.op = RouteEdit::Op::SetEntry;
                entry.stop = static_cast<std::uint8_t>(i);
                entry.entry = static_cast<std::uint8_t>(e);
                entry.value = stops[i].entries[e];
                edit(entry);
            }
        }
        RouteEdit way;
        way.op = RouteEdit::Op::OneWay;
        way.on = true;
        edit(way);
        RouteEdit start;
        start.op = RouteEdit::Op::Start;
        edit(start);
        log(p, "trade cart %u fetches ware %u from city %u/%u, gift %u, %u t", id, ware, load.island, load.city, gift,
            amount / kTon);
    }
}

void Engine::ships_midroute(AiPlayer& p) {
    // Open1602 (freight sinkings, naval bench): the danger is weighed when a run starts (sails_safe in
    // pick_logistics_ship, supply_source, troops_home), and a pirate or a war that came up after
    // departure sank the ship on the way. A supply ship under way, or one taking soldiers home
    // (mission 2), weighs it again each pass: one that no longer outguns the danger off the port it
    // sails to turns for the nearest own port it outguns it at (safe_port) and lies there for
    // kShipHold passes (its cooldown), so that it does not go and turn by turns. With the danger
    // beside it too, or no safe port, it sails on. One or two danger_near walks of the ships per
    // ship at sea.
    for (ShipNote& n : p.ships) {
        Ship* s = m_world.ship(n.id);  // ai-view: eigen: the computer's own ship, from its ship notes
        if (s == nullptr || s->held || s->sinking) {
            continue;
        }
        Target to;
        if (n.mission == 2 && soldiers_aboard(*s) != 0) {
            to = s->order;
        } else if (n.supply && n.mission == 0 && s->route.active && s->route.current < s->route.stops.size()) {
            to = s->route.stops[s->route.current].target;
        }
        const City* dest = to.kind == Target::Kind::City ? city(to.island, to.city) : nullptr;
        // Only a danger off the port ahead turns it, none beside it (port_safe where it is): bench
        // s11, eight ships that turned with the enemy beside them sank on the way to the safe port.
        if (dest == nullptr || ship_at_city(*s, *dest) || port_safe(p, *s, city_point(*dest)) ||
            !port_safe(p, *s, {static_cast<std::int32_t>(s->x), static_cast<std::int32_t>(s->y)})) {
            continue;
        }
        const City* port = safe_port(p, *s);
        if (port == nullptr || port == dest) {
            continue;
        }
        log(p, "ship %u turns for city %u/%u: a danger it does not outgun on its way to city %u/%u", s->id,
            port->island, port->index, dest->island, dest->index);
        send_to_city(p, *s, *port);  // finds the note: the list does not move under the loop
        n.supply = false;
        n.cooldown = kShipHold;
    }
}

void Engine::cart_wait_logged(const AiPlayer& p, const City& home, bool waits) {
    // Only the log: a line when a city's cart starts to wait for an enemy near every partner's road,
    // and one with the passes when a road is clear again.
    const auto it = std::ranges::find_if(m_cart_logged, [&](const CartLogged& c) {
        return c.player == p.player && c.island == home.island && c.city == home.index;
    });
    if (waits && it == m_cart_logged.end()) {
        log(p, "trade cart of city %u/%u waits: an enemy near the road to every partner", home.island, home.index);
        m_cart_logged.push_back(CartLogged{p.player, home.island, home.index, 1});
    } else if (waits) {
        ++it->passes;
    } else if (it != m_cart_logged.end()) {
        log(p, "trade cart of city %u/%u: a road is clear again after %u passes", home.island, home.index, it->passes);
        m_cart_logged.erase(it);
    }
}

std::vector<std::uint8_t> Engine::routed_wares(AiPlayer& p, std::uint32_t ship, const City& to) {
    // Open1602: an improved computer's supply ships sail to several of its cities; a ware on the
    // way to one of them is not on the way to another.
    const Target at = Target::city_of(to.island, to.index);
    const Target* only = rivals() ? &at : nullptr;
    std::vector<std::uint8_t> routed;
    for (const ShipNote& n : p.ships) {
        const Ship* o = m_world.ship(n.id);
        if (o == nullptr || o->id == ship || !n.supply || !o->route.active) {
            continue;
        }
        if (rivals() && (o->sinking || o->owner != p.player)) {
            continue;
        }
        std::uint8_t exclude = 0;
        // A refused or partial pickup can leave the unload order intact on the return leg.
        if (rivals() && o->route.one_way && o->route.current < o->route.stops.size() &&
            o->route.stops[o->route.current].target == at) {
            const auto food = m_buildings.food_ware();
            const auto aboard = o->load(food);
            const auto need = std::uint64_t{demand(to, food)} * kHomeFirstMinutes;
            if (aboard == 0 || (aboard < kMinSupplyRun && std::uint64_t{to.stock(food)} + aboard < need)) {
                exclude = food;
            }
        }
        const auto before = static_cast<std::ptrdiff_t>(routed.size());
        unloaded_wares(o->route, routed, only, exclude);
        // The Industrialist's empty ship on its way back brings its people's other goods no more than food.
        if (industrialist(p) && o->route.one_way && o->route.current < o->route.stops.size() &&
            o->route.stops[o->route.current].target == at) {
            routed.erase(std::remove_if(routed.begin() + before, routed.end(),
                                        [&](std::uint8_t w) { return o->load(w) == 0 && cargo_critical(p, to, w); }),
                         routed.end());
        }
    }
    if (const Ship* cart = trade_cart_of(m_world, p.player, to.island);
        cart != nullptr && cart->route.active && !classic()) {
        unloaded_wares(cart->route, routed);
    }
    return routed;
}

std::uint32_t Engine::city_spare(AiPlayer& p, const City& c, std::uint8_t w, std::uint32_t reserve,
                                 std::uint32_t min_run) {
    const auto& m = m_buildings.materials();
    // Open1602: the industrialist's timber outpost builds nothing more with its wood, and its small
    // Kontor never held the reserve and a run beyond it. As a colony (colony_plan) it keeps both again.
    const CityPlan* outpost = w == m.wood ? timber_outpost(p) : nullptr;
    const bool timber = outpost != nullptr && outpost->island == c.island && outpost->city == c.index;
    const auto spare = own_spare(c, w, timber ? 0U : reserve, is_home(p, c), min_run);
    if (spare == 0 || !rivals() || p.pirates || (w != m.wood && w != m.tools && w != m.bricks)) {
        return spare;
    }
    // A normal run already leaves a large stock. Count only free goods and
    // respect even an unplanned town's more expensive package ascents.
    const auto keep = [&] {
        if (w == m.tools && min_run == kEmergencyRun) {
            // Small runs also leave the donor its planned district and tool floor.
            const auto plan = std::ranges::find_if(
                p.plans, [&](const CityPlan& r) { return r.island == c.island && r.city == c.index; });
            if (plan != p.plans.end()) {
                const auto batch = settling_district(p, *plan) ? growth_batch(gold_budget(p), {}) : 0U;
                const auto pending = growth_materials(c, *plan, {}, batch).forecast.tools;
                return std::max(tool_stock(p, c, *plan), pending);
            }
        }
        const auto held = upgrade_materials(c).keep;
        return w == m.wood ? held.wood : w == m.tools ? held.tools : held.bricks;
    }();
    const auto free = c.available(w);
    return free > keep ? std::min(spare, free - keep) : 0U;
}

std::vector<RouteEntry> Engine::colony_freight(AiPlayer& p, const Ship& s, const City& from, const City& colony) {
    std::vector<RouteEntry> out;
    if (!rivals() || p.pirates || population(colony) != 0) {
        return out;
    }
    const auto& m = m_buildings.materials();
    const auto routed = routed_wares(p, s.id, colony);
    for (const std::uint8_t w : {m.bricks, m.wood, m.tools}) {
        // The Industrialist's colony gets the tools it lacks from a small surplus too.
        const auto lacks = w == m.tools ? colony_tools_short(p, colony) : 0U;
        if ((lacks == 0 && colony.stock(w) >= kMinSupplyRun) || std::ranges::count(routed, w) != 0) {
            continue;
        }
        const auto least = lacks != 0 ? kEmergencyRun : kMinSupplyRun;
        const auto spare = city_spare(p, from, w, kMaterialReserve, least);
        const auto free = spare != 0 ? unbooked(p, from, w, spare, least) : 0U;
        const auto amount = std::min({free, lacks != 0 ? lacks : 2 * kMinSupplyRun, colony.free_space(w)});
        if (amount >= kTon) {
            out.push_back(RouteEntry{w, false, amount});
        }
    }
    return out;
}

std::uint32_t Engine::own_spare(const City& c, std::uint8_t w, std::uint32_t reserve, bool home,
                                std::uint32_t min_run) const {
    // Open1602: what an improved computer's city can give of a ware to another of its cities. One
    // where people live gives only what it makes beyond their use, keeping 20 t, so that a city the
    // runs bring a ware to does not pass it on (it ran dry itself). The home city also keeps what
    // its people use in kSpareKeepMinutes: a home that gave its alcohol to a new colony down to
    // 18 t ran out of it within the hour. A colony does not: kept back there, the cloth and alcohol
    // it made for the home city lay in its Kontor while the home city went without. A city where
    // nobody lives gives all beyond the reserve.
    const std::uint32_t floor = kSpareFloor;
    std::uint32_t keep = reserve;
    if (population(c) != 0 && demand(c, w) != 0) {
        if (supply(c, w) <= demand(c, w)) {
            // A colony that makes less than it uses still gives what lasts it beyond
            // kSpareKeepMinutes: it held its alcohol in store while the home city, which pays for
            // it, ran dry (2323 runs found no source so).
            if (home) {
                return 0;
            }
            keep = std::max<std::uint32_t>({reserve, floor, kSpareKeepMinutes * demand(c, w)});
        } else {
            keep = std::max<std::uint32_t>({reserve, floor, home ? kSpareKeepMinutes * demand(c, w) : 0U});
        }
    }
    // Less than kMinSupplyRun is not worth a run: ships sailed for a ton or four and crowded the
    // narrow harbours of the cities they left.
    if (c.stock(w) >= keep + kMinSupplyRun) {
        return c.stock(w) - keep;
    }
    if (min_run >= kMinSupplyRun) {
        return 0;
    }
    // A small run for tools (supply_source) takes what lies beyond the 20 t floor, only from a
    // donor whose stock did not fall over the last kSpareKeepMinutes: its planned houses wait
    // while a city with no tools builds nothing. unbooked() then deducts other runs' loads.
    const auto hour = c.ledger.last_minutes(w);
    if (hour.size() > kSpareKeepMinutes && hour.back().stock < hour[hour.size() - 1 - kSpareKeepMinutes].stock) {
        return 0;
    }
    return c.available(w) >= floor + min_run ? c.available(w) - floor : 0;
}

void Engine::limit_loads(const AiPlayer& p, City& c) const {
    // Open1602: own_spare and relief_spare judge the stock when a run is planned. Until the ship or cart
    // is there the people eat on, and a full load emptied the store they live on. The minimum stock of a
    // person's window (City::route_keep) holds at the loading: what the people use in kSpareKeepMinutes,
    // never more than any of the two leaves. A person's own limits in a seat the computer took over go.
    c.route_keep.clear();
    if (!rivals() || population(c) == 0) {
        return;
    }
    for (const std::uint8_t w : consumer_goods(m_buildings)) {
        const std::uint32_t use = demand(c, w);
        const std::uint32_t keep = kSpareKeepMinutes * use;
        c.set_route_keep(w, is_home(p, c) || supply(c, w) <= use ? keep : std::min(keep, kSpareFloor));
    }
}

std::uint32_t Engine::relief_spare(const City& c, std::uint8_t w, bool home, std::uint32_t added) const {
    // own_spare's 20 t floor is far more than a small colony uses. Twice the minutes that make a
    // city critical stay here, so that the donor does not ask for the ware back at once.
    const std::uint32_t used = demand(c, w);
    if (home && used != 0 && supply(c, w) <= used) {
        return 0;
    }
    const std::uint32_t keep = std::max<std::uint32_t>(5 * kTon, 2 * kSpareKeepMinutes * used);
    const std::uint32_t free = c.available(w) + added;
    return free >= keep + kEmergencyRun ? free - keep : 0U;
}

bool Engine::cargo_critical(const AiPlayer& p, const City& c, std::uint8_t w) const {
    const auto& m = m_buildings.materials();
    if (!industrialist(p) || w == m.tools || w == m.bricks || w == m.wood || demand(c, w) == 0) {
        return false;
    }
    return supply_urgency(c, w, 0) < std::uint64_t{kHomeFirstMinutes} * 256;
}

Ship* Engine::relief_ship(AiPlayer& p, const Ship& than, const City& to) {
    Ship* best = nullptr;
    std::uint32_t most = ship_strength(health128(than), than.cannons);
    for (Ship* s : own_ships(p)) {
        const ShipNote& n = note(p, s->id);
        const std::uint32_t strength = ship_strength(health128(*s), s->cannons);
        if (strength <= most || n.cooldown != 0 || s->held || s->for_sale || !healthy(*s) || free_holds(*s) == 0 ||
            has_goods(*s)) {
            continue;
        }
        // A guard stays while there is something to guard against.
        const bool guard = n.patrol && n.mission == 0 && s->route.active && s->id != p.settle.ship &&
                           s->id != p.settle.plan_ship && soldiers_aboard(*s) == 0 &&
                           danger_near(p, {static_cast<std::int32_t>(s->x), static_cast<std::int32_t>(s->y)}) == 0;
        if ((guard || ship_idle(p, *s)) && sails_safe(p, *s, city_point(to))) {
            best = s;
            most = strength;
        }
    }
    return best;
}

bool Engine::relief_route(AiPlayer& p, Ship& s, City& to) {
    if (home_supply_route(p, s, to)) {
        return true;
    }
    // The Industrialist's armed ships carry freight themselves: where the picked ship finds no safe
    // way with goods the people of `to` run out of, one that outguns the danger goes.
    std::uint32_t target = 0;
    const auto waits = [&](std::uint8_t w) { return cargo_critical(p, to, w) && supply_need(p, to, w) != kNoUrgency; };
    if (std::ranges::none_of(supply_wares(p, to, &target), waits)) {
        return false;
    }
    Ship* strong = relief_ship(p, s, to);
    return strong != nullptr && home_supply_route(p, *strong, to);
}

void Engine::relay_cargo(AiPlayer& p) {
    // A ship that turned from a danger lies kShipHold passes at a safe port with its cargo aboard and
    // then takes it home. Where the cargo is urgent and a stronger ship can finish the way, the port
    // becomes the relay. Planned relays past a direct way are not: they need more ship time for the
    // same goods (docs/industrialist.md).
    if (!industrialist(p)) {
        return;
    }
    for (Ship* s : own_ships(p)) {
        if (note(p, s->id).cooldown == 0 || !has_goods(*s) || !ship_idle(p, *s)) {
            continue;
        }
        // The last city its run was to unload at.
        const City* dest = nullptr;
        for (const RouteStop& stop : s->route.stops) {
            if (stop.target.kind == Target::Kind::City &&
                std::ranges::any_of(stop.entries, [](const RouteEntry& e) { return e.ware != 0 && e.unload; })) {
                dest = city(stop.target.island, stop.target.city);
            }
        }
        if (dest == nullptr || dest->owner != p.player || port_safe(p, *s, city_point(*dest))) {
            continue;  // nothing in the way any more
        }
        for (const City* c : view(p).own_cities()) {
            if (c->island == dest->island || !ship_at_city(*s, *c)) {
                continue;
            }
            City* port = city(c->island, c->index);
            City* to = city(dest->island, dest->index);
            // Only what a run can take on from here after the port has kept its own.
            const auto onward = [&](const CargoSlot& slot) {
                return assets::is_good_number(slot.ware) && slot.amount != 0 && cargo_critical(p, *dest, slot.ware) &&
                       relief_spare(*c, slot.ware, is_home(p, *c),
                                    std::min(s->load(slot.ware), c->free_space(slot.ware))) != 0;
            };
            Ship* relief = port != nullptr && to != nullptr && std::ranges::any_of(s->cargo, onward)
                               ? relief_ship(p, *s, *dest)
                               : nullptr;
            if (relief != nullptr) {
                hand_over(p, *s, *port, *relief, *to, onward);
            }
            break;
        }
    }
}

void Engine::hand_over(AiPlayer& p, Ship& s, City& port, Ship& relief, City& to,
                       const std::function<bool(const CargoSlot&)>& onward) {
    // The run is planned with the cargo in the port's store. What neither a run books there nor the
    // port keeps goes back aboard in the same step, before anybody else sees it; only what stays is
    // booked and logged.
    struct Moved {
        CargoSlot* slot;
        std::uint32_t amount;
    };
    std::vector<Moved> moved;
    for (CargoSlot& slot : s.cargo) {
        if (!onward(slot)) {
            continue;
        }
        const std::uint32_t amount = std::min(slot.amount, port.free_space(slot.ware));
        port.ensure_ware(slot.ware);
        port.goods[slot.ware] += amount;
        slot.amount -= amount;
        moved.push_back({&slot, amount});
    }
    const bool sent = home_supply_route(p, relief, to);
    const Target at = Target::city_of(port.island, port.index);
    for (const Moved& m : moved) {
        const std::uint8_t w = m.slot->ware;
        std::uint32_t loads = 0;
        for (const RouteStop& stop : relief.route.stops) {
            for (const RouteEntry& e : stop.entries) {
                loads += sent && stop.target == at && e.ware == w && !e.unload ? e.amount : 0U;
            }
        }
        // All runs' loads there count, the new one's too. Taken anew for each hold of the same ware,
        // since the one before took its part back.
        const std::uint32_t over =
            loads == 0 ? m.amount
                       : std::min(m.amount, unbooked(p, port, w, relief_spare(port, w, is_home(p, port)), 0));
        port.goods[w] -= over;
        m.slot->amount += over;
        if (over == m.amount) {
            continue;
        }
        port.book(w, GoodsFlow::ShippedIn, m.amount - over);
        log(p, "relay: ship %u leaves %u t of ware %u at %u/%u, ship %u loads %u t there for %u/%u", s.id,
            (m.amount - over) / kTon, unsigned{w}, port.island, port.index, relief.id, loads / kTon, to.island,
            to.index);
    }
    for (CargoSlot& slot : s.cargo) {
        if (slot.amount == 0) {
            slot = CargoSlot{};
        }
    }
}

Engine::CargoWait Engine::cargo_wait(const AiPlayer& player, const City& to, std::uint8_t w) {
    if (!cargo_critical(player, to, w)) {
        return CargoWait::None;
    }
    // The queries below add missing ship notes, which are saved: they get a copy.
    AiPlayer p = player;
    if (std::ranges::count(routed_wares(p, 0, to), w) != 0) {
        return CargoWait::Sailing;
    }
    std::uint32_t pickup = 0;
    if (const auto src = supply_source(p, to, w, &pickup)) {
        const auto from = city_point(m_world.cities()[*src]);  // ai-view: Buchung: log
        bool free = false;
        for (Ship* s : own_ships(p)) {
            const ShipNote& n = note(p, s->id);
            if ((!ship_idle(p, *s) && !(n.patrol && s->route.active)) || n.cooldown != 0 || free_holds(*s) == 0) {
                continue;
            }
            free = true;
            if (sails_safe(p, *s, from) && port_safe(p, *s, city_point(to))) {
                return CargoWait::Ready;
            }
        }
        return free ? CargoWait::Danger : CargoWait::Capacity;
    }
    CargoWait wait = CargoWait::Missing;
    for (const City* c : view(p).own_cities()) {
        if (c->island == to.island || c->stock(w) == 0) {
            continue;
        }
        // Free for a full or a small run (supply_source), had others not booked it.
        const auto booked = [&](std::uint32_t spare, std::uint32_t min_run) {
            return spare != 0 && unbooked(p, *c, w, spare, min_run) == 0;
        };
        const bool home = is_home(p, *c);
        if (booked(own_spare(*c, w, 5 * kTon, home), kMinSupplyRun) ||
            booked(relief_spare(*c, w, home), kEmergencyRun)) {
            return CargoWait::Booked;
        }
        wait = CargoWait::Reserved;
    }
    // A ship that turned back still has it aboard: held up, not missing.
    if (std::ranges::any_of(own_ships(p), [&](const Ship* s) { return s->load(w) != 0; })) {
        return CargoWait::Aboard;
    }
    return wait;
}

void Engine::cargo_wait_logged(const AiPlayer& p) {
    if (!logging() || !industrialist(p)) {
        return;
    }
    const LogOnly caches(*this);
    const std::array names{"supplied", "sailing", "none held", "kept where it lies", "booked",
                           "no ship",  "danger",  "ready",     "held up aboard"};
    for (const City* c : view(p).own_cities()) {
        std::uint32_t target = 0;
        for (const std::uint8_t w : supply_wares(p, *c, &target)) {
            const CargoWait wait = cargo_wait(p, *c, w);
            auto it = std::ranges::find_if(m_cargo_logged, [&](const CargoLogged& l) {
                return l.player == p.player && l.island == c->island && l.city == c->index && l.ware == w;
            });
            if (it == m_cargo_logged.end()) {
                it = m_cargo_logged.insert(it, CargoLogged{p.player, c->island, c->index, w, CargoWait::None});
            }
            if (it->wait != wait) {
                it->wait = wait;
                log(p, "cargo: ware %u for city %u/%u: %s", unsigned{w}, c->island, c->index,
                    names[static_cast<std::size_t>(wait)]);
            }
        }
    }
}

std::uint64_t Engine::kontor_offer(PlayerId viewer, const City& c, std::uint8_t w) const {
    const City::Trade* t = c.trade_of(w);
    if (t == nullptr || !t->sell) {
        return 0;
    }
    std::uint64_t offer = c.stock(w) > t->keep ? c.stock(w) - t->keep : 0U;
    // Open1602 (C4): below the hardest level what the Kontor's window offers, stock less what it
    // keeps and what is reserved there, nothing under a ton (the human's "Angebot").
    if (!sees_all(viewer)) {
        offer = offer > c.reserved_of(w) ? offer - c.reserved_of(w) : 0U;
        offer = offer >= kTon ? offer : 0U;
    }
    return offer;
}

std::uint32_t Engine::still_loads(std::uint32_t amount, std::uint32_t aboard, bool passed) noexcept {
    return passed || amount <= aboard ? 0U : amount - aboard;
}

std::uint32_t Engine::partner_spare(AiPlayer& p, const City& c, std::uint8_t w, std::uint32_t min_run) {
    // Open1602: what an improved computer can still buy of a ware at a partner's Kontor: what it
    // sells beyond what it keeps (and 5 t), less what the computer's own runs are already on their
    // way to load there; natives only for as much as the goodwill there pays for. Bought on what
    // the Kontor merely held, nearly two thirds of the runs came back empty.
    const City::Trade* t = c.trade_of(w);
    if (t == nullptr || !t->sell || !kontor_known(p, c)) {
        return 0;
    }
    const std::uint64_t offer = kontor_offer(p.player, c, w);
    if (offer <= 5 * kTon) {
        return 0;
    }
    std::uint64_t spare = offer - 5 * kTon;
    if (m_world.acts_as(c.owner, FactionBehaviour::Natives)) {
        const std::uint32_t goodwill = p.player < c.goodwill.size() ? c.goodwill[p.player] : 0U;
        const std::uint32_t per_ton = std::max<std::uint32_t>(1, m_world.goods().price(w) * 42U / 128U);
        spare = std::min<std::uint64_t>(spare, std::uint64_t{goodwill} / per_ton * kTon);
    }
    return unbooked(p, c, w, spare, min_run, true);
}

bool Engine::keeps_booked(const AiPlayer& owner, const City& c, std::uint8_t w) const {
    return industrialist(owner) && population(c) != 0 && std::ranges::count(consumer_goods(m_buildings), w) != 0;
}

std::uint32_t Engine::unbooked(AiPlayer& p, const City& c, std::uint8_t w, std::uint64_t spare, std::uint32_t min_run,
                               bool offered) {
    const auto loads = booked(p, c, w, offered);
    return spare >= loads + min_run ? static_cast<std::uint32_t>(spare - loads) : 0;
}

std::uint64_t Engine::booked(AiPlayer& p, const City& c, std::uint8_t w, bool offered) {
    // Every ship's route that loads there, the computer's own and other buyers': bought on its own
    // runs alone, every other purchase at a computer's Kontor still came back empty. Open1602 (C2):
    // a player sees only the Kontor's offer, not where others' ships are bound or what they carry,
    // so below the hardest level a computer counts its own runs alone.
    // A stop loads up to its amount on board (Fleet::route_city_stop): a ship books there only what
    // it can still take, and a one-way run nothing at a stop it has passed. Counted at the full
    // amount, runs that had loaded and sailed on kept a Kontor's spare booked to the end of their
    // way, and a computer whose luxury ran out found no seller among Kontors that held it.
    const bool all = c.owner != p.player && view(p).omniscient_level();
    // The owner's own loads are out of such an offer already.
    const bool kept = offered && all && std::ranges::any_of(m_state.players, [&](const AiPlayer& owner) {
                          return owner.player == c.owner && keeps_booked(owner, c, w);
                      });
    const Target at = Target::city_of(c.island, c.index);
    std::uint64_t loads = 0;
    for (const Ship& o : m_world.ships()) {
        if (!o.route.active || o.sinking || (!all && o.owner != p.player) || (kept && o.owner == c.owner)) {
            continue;
        }
        for (std::size_t i = 0; i < o.route.stops.size(); ++i) {
            const RouteStop& stop = o.route.stops[i];
            if (!(stop.target == at)) {
                continue;
            }
            std::uint32_t amount = 0;
            for (const RouteEntry& e : stop.entries) {
                if (e.ware == w && !e.unload) {
                    amount += e.amount;
                }
            }
            loads += still_loads(amount, o.load(w), o.route.one_way && i < o.route.current);
        }
    }
    return loads;
}

std::uint32_t Engine::supply_load(AiPlayer& p) {
    // What a supply run brings of one ware: half the holds (a run takes two wares), by the
    // computer's ships on average, at least one hold.
    std::size_t holds = 0;
    std::size_t ships = 0;
    for (const Ship* s : own_ships(p)) {
        holds += usable_holds(*s, *m_sim.m_figures);
        ++ships;
    }
    const std::size_t half = ships != 0 ? holds / (2 * ships) : 1;
    return static_cast<std::uint32_t>(std::max<std::size_t>(half, 1) * kHoldCapacity);
}

std::uint32_t Engine::supply_ships_for(AiPlayer& p, const City& to, std::uint8_t w, std::size_t src,
                                       std::uint32_t seconds) {
    // Open1602: as many runs at a time as it takes to bring what the city uses beyond what it
    // makes while one run sails there and back: its shortfall a minute times the minutes of the
    // round trip (a minute at each end for the loading), over what one run brings of the ware. From
    // an own city no more than that city makes beyond its own use, so that the runs do not wait
    // there for goods. At least one, at most kMaxRunsPerWare.
    const City& from = m_world.cities()[src];
    const std::uint32_t used = demand(to, w);
    const std::uint32_t made = supply(to, w);
    std::uint64_t rate = used > made ? used - made : 0;  // 1/32 t a minute
    if (from.owner == p.player) {
        const std::uint32_t there_used = demand(from, w);
        const std::uint32_t there_made = supply(from, w);
        rate = std::min<std::uint64_t>(rate, there_made > there_used ? there_made - there_used : 0);
    }
    const std::uint64_t round_s = 2 * std::uint64_t{seconds} + 120;
    const std::uint64_t per_round = rate * round_s / 60;  // stock units over one round trip
    const std::uint64_t load = supply_load(p);
    const std::uint64_t runs = (per_round + load - 1) / load;
    return static_cast<std::uint32_t>(std::clamp<std::uint64_t>(runs, 1, kMaxRunsPerWare));
}

std::uint64_t Engine::supply_urgency(const City& c, std::uint8_t w, std::uint32_t target) const {
    const auto& m = m_buildings.materials();
    if (w == m.tools || w == m.bricks || w == m.wood) {
        return c.stock(w) < target / 2 ? 0 : kNoUrgency;
    }
    // Open1602: an improved rival also brings what its houses will use once they rise (demand_ahead),
    // to have it in store before (ascent_ready).
    if (rivals() && demand(c, w) == 0) {
        const std::uint32_t ahead = demand_ahead(c, w);
        if (ahead != 0 && supply(c, w) < ahead) {
            return std::uint64_t{c.stock(w)} * 256 / ahead;
        }
    }
    // Food made only just as fast as it is eaten counts too: the farms' rate is what they make at
    // best, and a colony that made 220 against 207 ran dry within the hour.
    if (rivals() && w == m_buildings.food_ware()) {
        if (const std::uint32_t used = demand(c, w);
            used != 0 && 4 * std::uint64_t{supply(c, w)} < 5 * std::uint64_t{used}) {
            return std::uint64_t{c.stock(w)} * 256 / used;
        }
    }
    return stock_lasts(c, w);
}

std::uint64_t Engine::run_urgency(const AiPlayer& p, const City& c, std::uint8_t w, std::uint32_t target) const {
    // A good that lasts but holds the city's rise is brought after everything that runs out within
    // kHomeFirstMinutes anywhere.
    const std::uint64_t urgency = supply_urgency(c, w, target);
    if (urgency != kNoUrgency || pause_stock(p, c, w) == 0) {
        return urgency;
    }
    return std::max(std::uint64_t{c.stock(w)} * 256 / rise_use(c, w), std::uint64_t{kHomeFirstMinutes} * 256);
}

std::uint64_t Engine::supply_need(AiPlayer& p, const City& c, std::uint8_t only) {
    std::uint32_t target = 0;
    const std::vector<std::uint8_t> wares = supply_wares(p, c, &target);
    const std::vector<std::uint8_t> routed = routed_wares(p, 0, c);
    for (const std::uint8_t w : wares) {  // the most urgent first
        if (only != 0 && w != only) {
            continue;
        }
        const std::uint64_t urgency = run_urgency(p, c, w, target);
        if (urgency == kNoUrgency) {
            continue;
        }
        std::uint32_t pickup = 0;
        const auto src = supply_source(p, c, w, &pickup);
        if (src && static_cast<std::uint32_t>(std::ranges::count(routed, w)) <
                       supply_ships_for(p, c, w, *src, freight_forecast(p, c, m_world.cities()[*src]))) {
            return urgency;
        }
    }
    return kNoUrgency;
}

City* Engine::supply_destination(AiPlayer& p, City& home, std::span<const City* const> refused) {
    // Open1602: an improved computer supplies each of its cities where people live, not the home
    // city alone: the next ship goes where a ware runs out soonest; the home city keeps its runs
    // for the rest. While a ware of the home city lasts less than kHomeFirstMinutes, the ship goes
    // there: the home city pays for the others, and a run of alcohol that went to a new colony
    // while the home city had none took its merchants with it.
    City* best = &home;
    const auto out = [&](const City& c) { return std::ranges::find(refused, &c) != refused.end(); };
    // Food first: while the home city's own food lasts, a city whose food runs out within
    // kHomeFirstMinutes gets the run before any good the home city waits for. A colony whose fields
    // had no room left starved with 220 t of food in the home city's Kontor, while the computer's
    // only ship brought cocoa to the home city run after run.
    const std::uint8_t food = m_buildings.food_ware();
    const std::uint64_t first = std::uint64_t{kHomeFirstMinutes} * 256;
    if (out(home) || supply_need(p, home, food) >= first) {
        City* hungry = nullptr;
        std::uint64_t hungry_need = first;
        for (const City* own_c : view(p).own_cities()) {
            const City& c = *own_c;
            if (&c == &home || c.island == home.island || !c.warehouse_x || population(c) == 0 || out(c)) {
                continue;
            }
            if (const std::uint64_t need = supply_need(p, c, food); need < hungry_need) {
                if (City* to = city(c.island, c.index); to != nullptr) {
                    hungry = to;
                    hungry_need = need;
                }
            }
        }
        if (hungry != nullptr) {
            return hungry;
        }
    } else {
        return &home;
    }
    // Food still comes first. Only move a material run ahead of the saved
    // home if an ascent in the growth capital actually lacks that material
    // and the usual supplier, ship count and urgency checks allow the run.
    if (!p.pirates && p.strategy.character == character::kIndustrialist) {
        const auto* capital = growth_capital(p);
        if (capital && capital->island != home.island && capital->warehouse_x && !out(*capital)) {
            const auto keep = upgrade_materials(*capital).keep;
            const auto& m = m_buildings.materials();
            const auto waiting = [&](std::uint8_t w, std::uint32_t need) {
                return capital->available(w) < need && supply_need(p, *capital, w) == 0;
            };
            if (waiting(m.tools, keep.tools) || waiting(m.wood, keep.wood) || waiting(m.bricks, keep.bricks)) {
                return city(capital->island, capital->index);
            }
        }
    }
    std::uint64_t best_need = out(home) ? kNoUrgency : supply_need(p, home);
    if (best_need < first) {
        return best;
    }
    for (const City* own_c : view(p).own_cities()) {
        const City& c = *own_c;
        if (&c == &home || c.island == home.island || !c.warehouse_x || out(c)) {
            continue;
        }
        // A colony without people gets a run only for its first farm; ships that fetch what the farm
        // makes bring the rest (colony_freight). Landed without bricks, one built nothing for an hour.
        // The Industrialist's also gets tools an own city has over, after all that runs out within
        // kHomeFirstMinutes: an idle ship lay off the capital while that sold its tools and the
        // colony bought some from the free trader.
        std::uint64_t need = kNoUrgency;
        if (population(c) != 0) {
            need = supply_need(p, c);
        } else if (const auto bricks = m_buildings.materials().bricks; awaits_first_farm(p, c)) {
            std::uint32_t pickup = 0;
            if (std::ranges::count(routed_wares(p, 0, c), bricks) == 0 && supply_source(p, c, bricks, &pickup)) {
                need = 0;
            }
        } else if (colony_tools_short(p, c) != 0) {
            std::uint32_t pickup = 0;
            if (supply_source(p, c, m_buildings.materials().tools, &pickup)) {
                need = first;
            }
        }
        if (need < best_need) {
            if (City* to = city(c.island, c.index); to != nullptr) {
                best = to;
                best_need = need;
            }
        }
    }
    return best;
}

bool Engine::food_runs_out(AiPlayer& p) {
    for (const City& c : m_world.cities()) {
        if (c.owner == p.player && c.warehouse_x && population(c) != 0 &&
            supply_need(p, c, m_buildings.food_ware()) < std::uint64_t{kHomeFirstMinutes} * 256) {
            return true;
        }
    }
    return false;
}

void Engine::start_freight(AiPlayer& p, const Ship& s, std::span<const RouteStop> stops) {
    RouteEdit clear;
    clear.player = p.player;
    clear.ship = s.id;
    clear.op = RouteEdit::Op::ClearStop;
    clear.stop = 0xFF;
    execute(clear);
    for (std::size_t i = 0; i < stops.size(); ++i) {
        RouteEdit stop;
        stop.player = p.player;
        stop.ship = s.id;
        stop.op = RouteEdit::Op::SetStop;
        stop.stop = static_cast<std::uint8_t>(i);
        stop.target = stops[i].target;
        execute(stop);
        for (std::uint8_t k = 0; k < RouteStop::kEntries; ++k) {
            if (stops[i].entries[k].ware == 0) {
                continue;
            }
            RouteEdit entry;
            entry.player = p.player;
            entry.ship = s.id;
            entry.op = RouteEdit::Op::SetEntry;
            entry.stop = static_cast<std::uint8_t>(i);
            entry.entry = k;
            entry.value = stops[i].entries[k];
            execute(entry);
        }
    }
    RouteEdit way;
    way.player = p.player;
    way.ship = s.id;
    way.op = RouteEdit::Op::OneWay;
    way.on = true;
    execute(way);
    RouteEdit start;
    start.player = p.player;
    start.ship = s.id;
    start.op = RouteEdit::Op::Start;
    execute(start);
    // A buyer may call before the towns look at their offers again (sell_settings).
    for (const RouteStop& stop : stops) {
        const City* town =
            stop.target.kind == Target::Kind::City ? city(stop.target.island, stop.target.city) : nullptr;
        for (const RouteEntry& e : stop.entries) {
            if (town == nullptr || town->owner != p.player || e.ware == 0 || e.unload ||
                !keeps_booked(p, *town, e.ware)) {
                continue;
            }
            const City::Trade* t = town->trade_of(e.ware);
            const auto keep = resident_keep(p, *town, e.ware);
            if (t != nullptr && t->sell && t->keep != keep) {
                TradeSetting offer;
                offer.player = p.player;
                offer.island = town->island;
                offer.city = town->index;
                offer.ware = e.ware;
                offer.mode = TradeSetting::Mode::Sell;
                offer.amount = keep;
                execute(offer);
            }
        }
    }
    ShipNote& n = note(p, s.id);
    n.patrol = false;
    n.supply = true;
    n.mission = 0;
    n.counter = 0;
}

bool Engine::selling_trip(AiPlayer& p, const City& home) {
    // docs/industrialist.md: the player loads tools, alcohol and bricks and sails to the Kontors
    // that ask for them, instead of waiting for a free trader. What goes is what the home Kontor offers,
    // so its own needs and its colonies' are kept already, and only a ship without another job sails.
    const auto& m = m_buildings.materials();
    const std::array<std::uint8_t, 3> wares{m.tools, ware::kAlcohol, m.bricks};
    std::array<std::uint32_t, wares.size()> spare{};
    for (std::size_t i = 0; i < wares.size(); ++i) {
        const auto offer = kontor_offer(p.player, home, wares[i]);
        if (!keeps_booked(p, home, wares[i])) {
            spare[i] = unbooked(p, home, wares[i], offer, kTon);
            continue;
        }
        // The offer leaves out the loads already. Only beside loads of a good the people do not use yet may it
        // go below the usual floor, and this trip does not.
        std::uint64_t left = offer;
        if (const auto held = demand(home, wares[i]) == 0 ? booked(p, home, wares[i]) : 0; held != 0) {
            const std::uint64_t stock = home.stock(wares[i]);
            left = std::min(left, stock - std::min(stock, held + resident_floor(p, home, wares[i])));
        }
        spare[i] = left >= kTon ? static_cast<std::uint32_t>(left) : 0;
    }
    if (std::ranges::all_of(spare, [](std::uint32_t n) { return n == 0; })) {
        return false;
    }
    Ship* ship = nullptr;
    for (Ship* s : own_ships(p)) {
        if (ship_idle(p, *s) && note(p, s->id).cooldown == 0 && !s->for_sale && !has_goods(*s) && free_holds(*s) != 0 &&
            !warship(s->figure) && healthy(*s) && sails_safe(p, *s, city_point(home))) {
            ship = s;
            break;
        }
    }
    if (ship == nullptr) {
        return false;
    }
    struct Trip {
        const City* to = nullptr;
        std::array<std::uint32_t, 3> load{};  ///< of each of `wares`
        std::uint64_t gold = 0;
        std::uint64_t seconds = 1;
    } best;
    for (const City& c : m_world.cities()) {  // ai-view: gesehen: only a Kontor it knows, by kontor_known
        if (c.owner == p.player || c.island == home.island ||
            m_world.player(c.owner) == nullptr ||                   // ai-view: Regel: the city has an owner
            m_world.acts_as(c.owner, FactionBehaviour::Natives) ||  // they pay in goodwill
            m_world.diplomacy().relation(p.player, c.owner).trade != Treaty::Signed ||
            m_world.diplomacy().hostile(p.player, c.owner) || !kontor_known(p, c)) {
            continue;
        }
        const Target at = Target::city_of(c.island, c.index);
        if (std::ranges::any_of(own_ships(p), [&](const Ship* o) {
                return o->route.active && !o->sinking &&
                       std::ranges::any_of(o->route.stops, [&](const RouteStop& r) { return r.target == at; });
            })) {
            continue;  // one ship at a time: the second finds the Kontor full
        }
        Trip t;
        t.to = &c;
        std::uint32_t tons = 0;
        std::uint32_t holds = free_holds(*ship);
        for (std::size_t i = 0; i < wares.size() && holds != 0; ++i) {
            const City::Trade* asks = c.trade_of(wares[i]);
            const City::Trade* here = home.trade_of(wares[i]);
            if (asks == nullptr || here == nullptr || asks->buy_price < here->sell_price) {
                continue;
            }
            t.load[i] = std::min({spare[i], kontor_buys(m_world, c, wares[i]), kHoldCapacity}) / kTon * kTon;
            if (t.load[i] != 0) {
                --holds;
                tons += t.load[i];
                t.gold += std::uint64_t{t.load[i] / kTon} * asks->buy_price;
            }
        }
        if (tons < kMinSupplyRun || !port_safe(p, *ship, city_point(c))) {
            continue;
        }
        t.seconds = 1U + sail_seconds(p, {ship->x, ship->y}, city_point(home), ship) +
                    2U * sail_seconds(p, city_point(home), city_point(c), ship);
        if (best.to == nullptr || t.gold * best.seconds > best.gold * t.seconds) {
            best = t;
        }
    }
    if (best.to == nullptr) {
        return false;
    }
    std::array<RouteStop, 2> stops{RouteStop{Target::city_of(home.island, home.index), {}},
                                   RouteStop{Target::city_of(best.to->island, best.to->index), {}}};
    std::size_t k = 0;
    for (std::size_t i = 0; i < wares.size(); ++i) {
        if (best.load[i] != 0) {
            stops[0].entries[k] = RouteEntry{wares[i], false, best.load[i]};
            stops[1].entries[k++] = RouteEntry{wares[i], true, best.load[i]};
        }
    }
    start_freight(p, *ship, stops);
    log(p, "selling trip: ship %u to city %u/%u with %u t tools, %u t alcohol, %u t bricks for %llu gold, %llu s",
        ship->id, best.to->island, best.to->index, best.load[0] / kTon, best.load[1] / kTon, best.load[2] / kTon,
        static_cast<unsigned long long>(best.gold), static_cast<unsigned long long>(best.seconds));
    return true;
}

bool Engine::home_supply_route(AiPlayer& p, Ship& s, City& home) {
    // One or two wares the home city lacks, from where they are, one-way home. An improved
    // computer's runs go to any of its cities (supply_destination); `home` is that city.
    // The picked ship is weighed against a danger off the home city only (pick_logistics_ship): the
    // Industrialist's does not load for another city whose port it would have to turn from.
    if (industrialist(p) && !ship_at_city(s, home) && !port_safe(p, s, city_point(home))) {
        return false;
    }
    std::uint32_t target = 0;
    std::vector<std::uint8_t> wares = supply_wares(p, home, &target);
    const auto& materials = m_buildings.materials();
    const bool starter = awaits_first_farm(p, home);
    if (starter) {
        wares = {materials.bricks, materials.tools, materials.wood};
    }
    const std::uint32_t tools_short = starter ? 0U : colony_tools_short(p, home);
    if (tools_short != 0) {
        wares = {materials.tools};
    }
    // Wares other supply ships already bring, and the trade cart on the home island.
    const std::vector<std::uint8_t> routed = routed_wares(p, s.id, home);
    const bool own_home = &home == home_city(p);
    struct Pick {
        std::uint8_t ware = 0;
        std::size_t source = 0;
        std::uint32_t amount = 0;
        bool own = false;
    };
    const auto empty = rivals() ? free_holds(s) : 0U;
    const auto choose = [&](const Pick* previous) -> std::optional<Pick> {
        const City* via = previous ? &m_world.cities()[previous->source] : nullptr;
        std::int64_t committed = 0;
        if (via && !previous->own && industrialist(p)) {
            const auto* offer = via->trade_of(previous->ware);
            if (offer == nullptr) {
                return std::nullopt;
            }
            committed = std::int64_t{previous->amount / kTon} * offer->sell_price;
        }
        for (const std::uint8_t w : wares) {
            const auto on_way = static_cast<std::uint32_t>(std::ranges::count(routed, w));
            if (w == (previous ? previous->ware : 0) || (on_way != 0 && classic())) {
                continue;
            }
            if (classic() && home.stock(w) >= target) {
                continue;
            }
            if (starter) {
                if (on_way != 0 || (w != materials.bricks && supply_urgency(home, w, target) == kNoUrgency)) {
                    continue;
                }
            } else if (!own_home && tools_short == 0 && run_urgency(p, home, w, target) == kNoUrgency) {
                continue;  // another city gets only what runs out there or holds its rise
            }
            std::uint32_t pickup = 0;
            const auto src = supply_source(p, home, w, &pickup, &s, via, kMinSupplyRun, committed);
            if (!src) {
                continue;
            }
            std::uint32_t keep = target;
            if (rivals()) {
                // Open1602: the further the source, the more the ship brings: what the city needs
                // until the ship can be back, at most half the ship's holds. A second ware loads
                // near the first port, which may lie far from the city: the need is judged by the
                // source the city would use on its own, or it buys what it does not lack.
                std::uint32_t alone = 0;
                const auto need_src = previous ? supply_source(p, home, w, &alone, &s).value_or(*src) : *src;
                const auto seconds = sail_seconds(p, city_point(home), city_point(m_world.cities()[need_src]), &s);
                keep = std::max(supply_buffer(target, 2 * seconds), pause_stock(p, home, w));
                // The Industrialist's home city whose farms carry its people and its next rise fetches no
                // food from far away: only the way made a store of 37 t look short of 80 t, and its only
                // ship left the timber for 42 minutes. A ship back within kHomeFirstMinutes is in time
                // for whatever runs out meanwhile (supply_destination), so shorter runs go on.
                if (own_home && industrialist(p) && w == m_buildings.food_ware() &&
                    2 * seconds > kHomeFirstMinutes * 60 && home.stock(w) >= target &&
                    home.stock(w) >= std::uint64_t{kHomeFirstMinutes} * demand(home, w) &&
                    run_urgency(p, home, w, target) == kNoUrgency) {
                    continue;
                }
                // Food for kHomeFirstMinutes of what the city eats, up to half its Kontor: 40 t
                // lasted a colony of 450 people four minutes.
                if (w == m_buildings.food_ware()) {
                    const std::uint64_t eaten = std::uint64_t{kHomeFirstMinutes} * demand(home, w);
                    keep = std::max<std::uint32_t>(
                        keep, static_cast<std::uint32_t>(std::min<std::uint64_t>(eaten, home.capacity / 2)));
                }
                if (tools_short != 0) {
                    keep = home.stock(w) + tools_short;
                } else if (home.stock(w) >= keep || on_way >= supply_ships_for(p, home, w, need_src, seconds)) {
                    continue;
                }
            }
            const std::uint32_t need = keep - home.stock(w);
            const bool own = m_world.cities()[*src].owner == p.player;
            std::uint32_t amount = std::max<std::uint32_t>(need, 20 * kTon);
            if (rivals()) {
                const auto half = static_cast<std::uint32_t>(
                    std::max<std::size_t>(1, usable_holds(s, *m_sim.m_figures) / 2) * kHoldCapacity);
                // The Industrialist's emergency run fills the ship, unless another city runs out of
                // the ware too and nothing brings it any.
                const auto waits = [&](const City* c) {
                    return c != &home && c->island != home.island && cargo_critical(p, *c, w) &&
                           std::ranges::count(routed_wares(p, s.id, *c), w) == 0;
                };
                const bool fill = cargo_critical(p, home, w) && std::ranges::none_of(view(p).own_cities(), waits);
                amount = std::min(std::max(amount, own ? 50 * kTon : amount), fill ? empty * kHoldCapacity : half);
                // Reserve whole holds for the first ware before offering space for the second.
                const auto taken = previous ? (previous->amount + kHoldCapacity - 1) / kHoldCapacity : 0U;
                if (taken >= empty) {
                    continue;
                }
                if (starter) {
                    amount = std::min(amount, 2 * kMinSupplyRun);
                } else if (tools_short != 0) {
                    amount = std::min(amount, tools_short);
                }
                amount = std::min({amount, pickup, (empty - taken) * kHoldCapacity, home.free_space(w)});
                if (amount < kTon) {
                    continue;
                }
            }
            return Pick{w, *src, amount, own};
        }
        return std::nullopt;
    };
    const auto first = choose(nullptr);
    if (!first || (starter && first->ware != materials.bricks)) {
        return false;
    }
    if (starter) {
        const City& from = m_world.cities()[first->source];  // ai-view: eigen: starters load in own cities only
        log(p, "colony starter: ship %u brings %u t of bricks to %u/%u from %u/%u", s.id, first->amount / kTon,
            home.island, home.index, from.island, from.index);
    }
    auto second = choose(&*first);
    // Food the city runs out of soon waits for no second ware from elsewhere: the ship sails home
    // with it straight from where it loads.
    if (second && rivals() && first->ware == m_buildings.food_ware() && second->source != first->source &&
        supply_urgency(home, first->ware, target) < std::uint64_t{kHomeFirstMinutes} * 256) {
        second.reset();
    }
    // The Industrialist's other goods too, when the stock does not last through the way round; a
    // supplier on the way costs nothing.
    if (second && second->source != first->source && first->ware != m_buildings.food_ware() &&
        cargo_critical(p, home, first->ware)) {
        const auto at1 = city_point(m_world.cities()[first->source]);   // ai-view: eigen: the run's own stops
        const auto at2 = city_point(m_world.cities()[second->source]);  // ai-view: eigen: the run's own stops
        const auto to = city_point(home);
        const std::uint64_t direct = sail_seconds(p, at1, to, &s);
        const std::uint64_t round = std::uint64_t{sail_seconds(p, at1, at2, &s)} + sail_seconds(p, at2, to, &s);
        const std::uint64_t arrives = sail_seconds(p, {s.x, s.y}, at1, &s) + round;
        if (round > direct && arrives * demand(home, first->ware) > std::uint64_t{home.stock(first->ware)} * 60) {
            second.reset();
        }
    }
    std::vector<RouteStop> stops;
    const City& src1 = m_world.cities()[first->source];
    const City* src2 = second ? &m_world.cities()[second->source] : nullptr;
    // Cannons for an own colony on the way out.
    const std::uint8_t cannons = m_buildings.materials().cannons;
    std::uint32_t arms = src1.stock(cannons) < kTon && home.stock(cannons) > 2 * kTon ? 2 * kTon : 0U;
    if (first->own && ship_at_city(s, home) && industrialist(p)) {
        arms = std::max(arms, outpost_cannons(p, home, src1));
    }
    if (first->own && ship_at_city(s, home) && arms != 0) {
        RouteStop out{Target::city_of(home.island, home.index), {}};
        out.entries[0] = RouteEntry{cannons, false, arms};
        stops.push_back(out);
    }
    RouteStop load1{Target::city_of(src1.island, src1.index), {}};
    if (!stops.empty()) {
        load1.entries[0] = RouteEntry{cannons, true, arms};
    }
    load1.entries[1] = RouteEntry{first->ware, false, first->own && classic() ? 50U * kTon : first->amount};
    stops.push_back(load1);
    if (second) {
        RouteStop load2{Target::city_of(src2->island, src2->index), {}};
        // The original loads the first ware's amount here too (S-101).
        load2.entries[1] = RouteEntry{second->ware, false, second->own && classic() ? 50U * kTon : second->amount};
        if (load2.target == load1.target) {
            stops.back().entries[2] = load2.entries[1];
        } else {
            stops.push_back(load2);
        }
    }
    // Open1602: building materials for a colony without people on the way out. Ships fetched one's
    // alcohol twelve times and came empty each time, while its next farm waited for bricks.
    if (first->own) {
        const bool here = ship_at_city(s, home);
        const auto freight = here ? colony_freight(p, s, home, src1) : std::vector<RouteEntry>{};
        if (!here && logging()) {
            const LogOnly caches(*this);
            AiPlayer copy = p;  // the query adds missing ship notes, which are saved
            if (!colony_freight(copy, s, home, src1).empty()) {
                log(p, "colony freight: ship %u is not at city %u/%u, none for %u/%u", s.id, home.island, home.index,
                    src1.island, src1.index);
            }
        }
        const bool armed = stops.front().target == Target::city_of(home.island, home.index);  // the cannons' stop
        const std::size_t holds = usable_holds(s, *m_sim.m_figures);
        const std::size_t entries = std::clamp(holds, RouteStop::kOriginalEntries, RouteStop::kEntries);
        std::size_t room = empty - std::min<std::size_t>(empty, armed ? 1 : 0);
        if (!freight.empty() && !armed) {
            stops.insert(stops.begin(), RouteStop{Target::city_of(home.island, home.index), {}});
        }
        const auto put = [&](RouteStop& stop, const RouteEntry& e) {
            const auto at = std::find_if(stop.entries.begin(), stop.entries.begin() + std::ptrdiff_t(entries),
                                         [](const RouteEntry& x) { return x.ware == 0; });
            if (at == stop.entries.begin() + std::ptrdiff_t(entries)) {
                return false;
            }
            *at = e;
            return true;
        };
        for (const RouteEntry& e : freight) {
            if (room == 0 || !put(stops[1], RouteEntry{e.ware, true, e.amount})) {
                break;
            }
            put(stops[0], e);
            --room;
            log(p, "colony freight: ship %u takes %u t of ware %u to %u/%u", s.id, e.amount / kTon, unsigned{e.ware},
                src1.island, src1.index);
        }
    }
    RouteStop back{Target::city_of(home.island, home.index), {}};
    // Also unload cargo already aboard. A multi-hold booking must not leave the excess at sea.
    const auto unload = [&](const Pick& pick) {
        return RouteEntry{pick.ware, true, rivals() ? std::max(kHoldCapacity, pick.amount) : kHoldCapacity};
    };
    back.entries[0] = unload(*first);
    if (second) {
        back.entries[1] = unload(*second);
    }
    stops.push_back(back);
    if (stops.size() > TradeRoute::kOriginalStops) {  // the supply runs of the original
        stops.erase(stops.begin());
    }
    start_freight(p, s, stops);
    if (logging()) {
        std::uint32_t seconds = 0;
        if (rivals()) {
            if (const auto estimate = m_sim.fleet().freight_seconds(s, stops)) {
                seconds = *estimate;
            } else {
                auto from = std::pair<std::int32_t, std::int32_t>{s.x, s.y};
                for (const RouteStop& stop : stops) {
                    // The log's estimate along the computer's own route.
                    const auto at =
                        city_point(*m_world.city(stop.target.island, stop.target.city));  // ai-view: Buchung: log
                    seconds += sail_seconds(p, from, at, &s);
                    from = at;
                }
            }
        }
        // A run's price is what it buys from partners (none from its own cities); its value is not
        // weighed today.
        Commitment c;
        c.cost = first->own ? 0 : price_paid(p, first->ware, first->amount);
        log_decision(p, "supply", first->ware, home.island, home.index, c, first->ware, first->amount);
        // The load lands in the minute the run arrives; the ship's upkeep is paid with or without it.
        const std::uint32_t arrives = seconds / 60 + 1;
        const Inflow load[] = {{first->ware, first->amount, arrives, arrives}};
        // From an own city the load is the source's loss: a run between own cities is not free.
        // shortcut: the source loses it in the first minute; upgrade when the run's loading minute is known.
        const Inflow taken[] = {{first->ware, -std::int64_t{first->amount}, 1, 1}};
        log_value(p, "supply", home, load, c, first->own ? &src1 : nullptr, taken);
        if (second) {
            c.cost = second->own ? 0 : price_paid(p, second->ware, second->amount);
            log_decision(p, "supply", second->ware, home.island, home.index, c, second->ware, second->amount);
            const Inflow more[] = {{second->ware, second->amount, arrives, arrives}};
            const Inflow gone[] = {{second->ware, -std::int64_t{second->amount}, 1, 1}};
            log_value(p, "supply", home, more, c, second->own ? src2 : nullptr, gone);
        }
        if (rivals()) {
            log(p, "supply ship %u: ware %u (%u t) from city %u/%u to %u/%u, %u s away%s", s.id, first->ware,
                first->amount / kTon, src1.island, src1.index, home.island, home.index, seconds,
                second ? ", and a second ware" : "");
            // Small runs for tools (supply_source's kEmergencyRun fallback), counted from the log.
            for (const auto& pick : {first, second}) {
                if (pick && tools_critical(home, pick->ware) && pick->amount < kMinSupplyRun) {
                    const City& from = m_world.cities()[pick->source];  // ai-view: Buchung: log
                    log(p, "small tool run: ship %u, %u t from city %u/%u to %u/%u", s.id, pick->amount / kTon,
                        from.island, from.index, home.island, home.index);
                }
            }
        }
    }
    return true;
}

bool Engine::landing_ship_missing(AiPlayer& p) {
    const City* home =
        industrialist(p) && p.strategy.war_target != kNoPlayer && player(p).money >= 0 ? home_city(p) : nullptr;
    if (home == nullptr || soldiers_near(p.player, *home, 8, kExpedition).size() < kExpedition ||
        !landing_ships(p).empty()) {
        return false;
    }
    // One away on the attack, fighting a fleet or waiting for the yard, or its cannons, comes back to it.
    return std::ranges::none_of(own_ships(p), [&](const Ship* s) {
        const auto n = std::ranges::find(p.ships, s->id, &ShipNote::id);
        const bool attacks =
            n != p.ships.end() && ((n->mission >= 5 && n->mission <= 9) || n->mission == kMissionDefend);
        return attacks || (s->id != p.settle.ship && warship(s->figure) && (!healthy(*s) || s->cannons == 0));
    });
}

std::uint32_t Engine::outpost_cannons(AiPlayer& p, const City& home, const City& to) {
    const assets::BuildingType* tower = by_id(id::kStoneTower);
    const std::uint8_t cannons = m_buildings.materials().cannons;
    if (tower == nullptr || !unlocked(p, *tower) || tower->build_cost.cannons == 0 ||
        std::ranges::count(routed_wares(p, 0, to), cannons) != 0) {
        return 0;
    }
    const std::uint32_t cost = tower->build_cost.cannons;
    const std::uint32_t want = cost * static_cast<std::uint32_t>(kRaidTowers);
    const std::uint32_t keep = std::max<std::uint32_t>(cannons_kept(p, home), kTon);
    const std::uint32_t spare = home.available(cannons) > keep ? home.available(cannons) - keep : 0U;
    const std::uint32_t lacks = want > to.stock(cannons) ? want - to.stock(cannons) : 0U;
    // Whole towers only: a load that pays for none is not worth a hold.
    return std::min(lacks, spare) / cost * cost;
}

void Engine::update_fleet_target(AiPlayer& p) {
    // About one ship per city, more against strong human fleets once the computer
    // casts cannons.
    const auto ships = static_cast<std::int32_t>(own_ships(p).size());
    const auto n = static_cast<std::int32_t>(p.cities);
    p.ships_per_city = n > 1 ? std::max(1, ships / n + 1) : ships;
    // At most four as in the original, or as many as the computer may found (Rules::computer_cities).
    // No guard for a timber outpost.
    std::int32_t t = std::min(static_cast<std::int32_t>(settled_cities(p)),
                              static_cast<std::int32_t>(city_limit(aggressor(p), p.player)));
    std::int32_t supply = 0;
    if (rivals()) {
        // Open1602: an improved computer keeps one ship to guard each city and as many more as its
        // supply takes, by how much it lacks and how far it sails for it. The ships carry rather
        // than circle their islands.
        p.ships_per_city = 1;
        // In debt it wants no ships beyond its guards.
        if (const City* home = home_city(p); home != nullptr && player(p).money >= 0) {
            supply = supply_ships_wanted(p, *home);
            // Open1602: and one more for a colony it wants while no ship is free to sail for it.
            if (colony_crop_missing(p) && colony_ship_candidate(p) == 0) {
                ++supply;
            }
        }
        t = std::min(t + supply, std::max(n, 1) + static_cast<std::int32_t>(kMaxSupplyShips));
    }
    if (p.present[kSlotCannons]) {
        std::int32_t h = 0;
        for (std::size_t q = 0; q < m_world.players().size(); ++q) {
            if (m_world.players()[q].role == PlayerRole::Human) {
                h = std::max(h, static_cast<std::int32_t>(view(p).seen_cannons(static_cast<PlayerId>(q))));
            }
        }
        switch (difficulty(p.player)) {
            case 0:
                h = h * 3 / 4;
                break;
            case 1:
                break;
            case 2:
                h = h * 3 / 2;
                break;
            default:
                h *= 2;
                break;
        }
        const City* home = home_city(p);
        const auto own = static_cast<std::int32_t>(view(p).seen_cannons(p.player));
        if (t > 0 && own < h && home != nullptr && home->stock(m_buildings.materials().cannons) > kTon && own / t > 3) {
            t = h / 8;
        }
        t = std::max(t, 2 * n);
        if (t > ships) {
            t = ships + 1;
        }
    }
    // The Industrialist builds a ship for an expedition (docs/industrialist.md, fleet): one
    // above the fleet its cities need, counted anew each time, so that it never adds a second.
    if (t == ships && landing_ship_missing(p)) {
        ++t;
    }
    const std::int32_t war = war_ships_wanted(p);
    if (war != 0) {
        t = std::max(t, std::min(ships + war, t + war_ships_most(p)));
    }
    const std::uint32_t limit = m_sim.rules().max_ships_per_player;
    const std::int32_t before = p.fleet_target;
    p.fleet_target = limit != 0 ? std::min<std::int32_t>(t, static_cast<std::int32_t>(limit)) : t;
    if (rivals()) {
        // The target falls only once the supply wanted fewer ships for ten minutes.
        if (p.fleet_target >= before) {
            p.fleet_ms = std::max<std::uint64_t>(now_ms(), 1);
        } else if (now_ms() - p.fleet_ms < kFleetHoldMs) {
            p.fleet_target = before;
        }
    }
    if (rivals() && p.fleet_target != before) {
        log(p, "fleet target %d (ships %d, cities %d, for supply %d, for war %d)", p.fleet_target, ships, n, supply,
            war);
    }
}

std::int32_t Engine::war_ships_most(const AiPlayer& p) const {
    const std::int32_t most = kWarShips[std::min<std::size_t>(difficulty(p.player), kWarShips.size() - 1)];
    if (most == 0 || !team_enemies(m_world, p.player, p.strategy.war_target) ||
        (war_party_lacking(p) != 0 && !party_paid(p))) {
        return most;
    }
    // Against an enemy team as many as its gold above the war reserve buys: the towers of a grown
    // city take several times the soldiers that the few ships of a passing war carry. No more ships
    // for soldiers it could not pay.
    const WarGold g = war_gold_input(p);
    const std::int64_t price = warship_price(p);
    return price <= 0 ? most
                      : static_cast<std::int32_t>(
                            std::clamp<std::int64_t>((g.money - g.reserve) / price, most, std::int64_t{INT16_MAX}));
}

std::int32_t Engine::war_ships_wanted(AiPlayer& p) {
    const City* home = rivals() && !p.pirates ? attack_port(p) : nullptr;
    if (home == nullptr || player(p).money < 0 || (p.strategy.war_target == kNoPlayer && !p.strategy.war_arming)) {
        return 0;
    }
    const std::size_t near = muster(p, *home).size();
    // Against an enemy team all that go: its cities' towers take more than landing_most().
    const std::size_t most = team_enemies(m_world, p.player, p.strategy.war_target) ? SIZE_MAX : landing_most(p);
    const std::size_t go = std::min(near - attack_keeps(p, near), most) + war_party_lacking(p);
    std::size_t holds = 0;
    bool armed = false;
    for (const Ship* s : own_ships(p)) {
        const auto note = std::ranges::find(p.ships, s->id, &ShipNote::id);
        if (s->id != p.settle.ship && (note == p.ships.end() || !note->supply)) {
            holds += usable_holds(*s, *m_sim.m_figures) * units_per_hold(*s, *m_sim.m_figures);
            armed = armed || s->cannons != 0;
        }
    }
    if (!armed && presses_team_enemy(p)) {
        holds = 0;  // unarmed ships sail only behind an armed one (landing_ships)
    }
    if (go <= holds) {
        return 0;
    }
    return std::min(static_cast<std::int32_t>((go - holds + kWarShipHolds - 1) / kWarShipHolds), war_ships_most(p));
}

std::pair<std::int32_t, std::int32_t> Engine::city_point(const City& c) const {
    const WorldIsland& isl = island_of(c.island);
    if (c.warehouse_x && c.warehouse_y) {
        return {static_cast<std::int32_t>(isl.x + *c.warehouse_x), static_cast<std::int32_t>(isl.y + *c.warehouse_y)};
    }
    return island_point(isl);
}

std::pair<std::int32_t, std::int32_t> Engine::island_point(const WorldIsland& isl) noexcept {
    return {static_cast<std::int32_t>(isl.x + isl.map.width() / 2),
            static_cast<std::int32_t>(isl.y + isl.map.height() / 2)};
}

std::uint64_t Engine::food_inbound(const AiPlayer& p, const City& to) {
    const auto food = m_buildings.food_ware();
    const auto used = demand(to, food);
    const auto at = Target::city_of(to.island, to.index);
    std::uint64_t inbound = 0;
    for (const Ship* s : own_ships(p)) {
        const auto& route = s->route;
        if (!route.active || s->held || s->sinking || route.current >= route.stops.size() || s->load(food) == 0) {
            continue;
        }
        const auto& stop = route.stops[route.current];
        if (stop.target != at) {
            continue;
        }
        std::uint64_t unload = 0;
        for (const auto& entry : stop.entries) {
            if (entry.ware == food && entry.unload) {
                unload += entry.amount;
            }
        }
        const auto seconds = sail_seconds(p, {s->x, s->y}, city_point(to), s);
        if (std::uint64_t{used} * seconds <= std::uint64_t{to.stock(food)} * 60) {
            inbound += std::min<std::uint64_t>(unload, s->load(food));
        }
    }
    return inbound;
}

std::uint32_t Engine::sail_seconds(const AiPlayer& p, std::pair<std::int32_t, std::int32_t> from,
                                   std::pair<std::int32_t, std::int32_t> to, const Ship* ship) {
    const auto dx = static_cast<std::uint64_t>(std::abs(from.first - to.first));
    const auto dy = static_cast<std::uint64_t>(std::abs(from.second - to.second));
    const std::uint64_t diagonal = std::min(dx, dy);
    const std::uint64_t straight = std::max(dx, dy) - diagonal;
    // A ship of 500 sails a straight tile in 0.4 s (Fleet::speed_milli); the way round the coasts
    // is taken as a quarter longer.
    std::uint64_t us_straight = 400'000;
    std::uint64_t us_diagonal = 565'685;
    if (ship == nullptr) {
        const auto ships = own_ships(p);
        ship = ships.empty() ? nullptr : ships.front();
    }
    if (ship != nullptr) {
        if (const std::uint32_t milli = m_sim.fleet().speed_milli(*ship); milli != 0) {
            us_straight = 1'000'000'000ULL / milli;
            us_diagonal = us_straight * 1414 / 1000;
        }
    }
    const std::uint64_t us = (straight * us_straight + diagonal * us_diagonal) * 5 / 4;
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(us / 1'000'000, 1'000'000));
}

std::uint32_t Engine::freight_forecast(const AiPlayer& p, const City& from, const City& to) {
    const auto start = city_point(from);
    const auto end = city_point(to);
    const auto ships = own_ships(p);
    if (ships.empty()) {
        return sail_seconds(p, start, end);
    }
    std::uint64_t total = 0;
    for (const Ship* ship : ships) {
        total += sail_seconds(p, start, end, ship);
    }
    return static_cast<std::uint32_t>(total / ships.size());
}

std::uint32_t Engine::supply_buffer(std::uint32_t target, std::uint32_t seconds) {
    // Ten minutes there and back double what the city keeps, at most four times as much.
    return target + static_cast<std::uint32_t>(std::uint64_t{target} * std::min<std::uint32_t>(seconds, 1800) / 600);
}

std::int32_t Engine::supply_ships_wanted(AiPlayer& p, const City& home) {
    // A ship brings two wares. Open1602: an improved computer counts for each ware the runs it
    // takes at a time (supply_ships_for: what the city lacks a minute against the way there and
    // back), for a ware it lacks for good as well as for one low in store. At most kMaxSupplyShips.
    std::uint64_t runs = 0;
    const auto count = [&](const City& to, bool all) {
        std::uint32_t target = 0;
        const std::vector<std::uint8_t> wares = supply_wares(p, to, &target);
        for (const std::uint8_t w : wares) {
            if (!all && run_urgency(p, to, w, target) == kNoUrgency) {
                continue;
            }
            const auto src = supply_source(p, to, w);
            if (!src) {
                continue;
            }
            const std::uint32_t seconds = freight_forecast(p, to, m_world.cities()[*src]);
            if (to.stock(w) >= std::max(supply_buffer(target, 2 * seconds), pause_stock(p, to, w)) &&
                demand(to, w) <= supply(to, w)) {
                continue;
            }
            runs += supply_ships_for(p, to, w, *src, seconds);
        }
    };
    count(home, true);
    // Open1602: the other cities where people live, for what runs out there (supply_destination).
    for (const City& c : m_world.cities()) {
        if (c.owner == p.player && &c != &home && c.island != home.island && c.warehouse_x && population(c) != 0) {
            count(c, false);
        }
    }
    return static_cast<std::int32_t>(std::min<std::uint64_t>((runs + 1) / 2, kMaxSupplyShips));
}

void Engine::order_ship(AiPlayer& p) {
    // A ship of a random type the yard can build, while the money covers half of it.
    // Never in the tutorial.
    if (tutorial()) {
        return;
    }
    if (!p.yard_valid) {
        // Without a yard the computer plans one (when a building task is on top of its
        // stack), whatever its stage; the stage lists ask for it only from the merchants
        // on. Without this a computer never had more than its first ship. The original plans it
        // right here and so replaces the search of the paused task (GB-2); Open1602 leaves the
        // request for the next develop step; the original's computers keep the quirk.
        if (top(p) > kSurvey) {
            if (classic()) {
                if (need_shipyard(p)) {
                    return;
                }
            } else {
                p.yard_wanted = true;
            }
            // Until the yard stands, a computer without any ship buys the cheapest one on offer, as
            // in the original.
            if (own_ships(p).empty()) {
                buy_first_ship(p);
            }
        } else if (!classic()) {
            log_yard(p, YardWait::Survey);
        }
        return;
    }
    const CostBuilding* yard = nullptr;
    for (const CostBuilding& b : m_world.cost_buildings()) {
        if (b.kind == CostBuilding::Kind::Shipyard && b.island == p.yard_island && b.x == p.yard_x && b.y == p.yard_y) {
            yard = &b;
        }
    }
    if (yard == nullptr) {
        log_yard(p, YardWait::Missing);
        return;
    }
    const std::vector<Ship*> ships = own_ships(p);
    Ship* at_yard = nullptr;
    for (Ship* s : ships) {
        if (ship_idle(p, *s) &&
            building_in_reach(m_world, m_buildings, p.yard_island, p.yard_x, p.yard_y, s->x, s->y)) {
            at_yard = s;
            break;
        }
    }
    if (yard->order != CostBuilding::kNoOrder) {
        log_yard(p, YardWait::Pending);
    } else if (at_yard != nullptr) {
        log_yard(p, YardWait::Waiting);
    }
    if (yard->order == CostBuilding::kNoOrder && at_yard == nullptr) {
        const bool small = small_yard(p);
        auto type = static_cast<std::uint8_t>((rng().next() & 1U) * 2U + (small ? 0U : 1U));
        // The Industrialist's ship is the large warship (docs/industrialist.md
        // networks): fast, armed, with holds. Where it cannot pay for one now the draw stands.
        constexpr std::uint8_t kLargeWarship = static_cast<std::uint8_t>(figure::kShips.size() - 1);
        if (const assets::FigureType* big = m_sim.m_figures->get(figure::ship_figure(kLargeWarship));
            industrialist(p) && !small && big != nullptr) {
            Commitment large;
            large.cost = big->ship.price;
            if (std::int64_t{player(p).money} > large.cost && can_commit(p, large, Spend::Ship)) {
                type = kLargeWarship;
            }
        }
        // Open1602: a ship of a package of that type is built as often as the original's
        // (docs/modding/own-figures.md#ships); the original's computers know only theirs.
        std::uint32_t package_ship = 0;
        if (!classic()) {
            std::vector<std::uint32_t> choice{0};
            for (const auto& [number, ship_type] : m_sim.m_figures->package_ships()) {
                if (ship_type == type) {
                    choice.push_back(number);
                }
            }
            if (choice.size() > 1) {
                package_ship = choice[rng().next() % choice.size()];
            }
        }
        const assets::FigureType* f =
            m_sim.m_figures->get(package_ship != 0 ? package_ship : figure::ship_figure(type));
        const std::int64_t price = f != nullptr ? f->ship.price : 0;
        // Open1602: an improved computer pays for a ship only with the price in hand; the original's
        // orders with half of it and may run into debt. An improved rival orders it from its budget
        // (gold_budget): three ships ordered within half an hour took a computer to −16,706 gold.
        Commitment plan;
        plan.cost = price;
        const bool budget = !rivals() || p.pirates || can_commit(p, plan, Spend::Ship);
        const std::int64_t needed = classic() ? price / 2 : price;
        if (!budget || std::int64_t{player(p).money} <= needed) {
            log_yard(p, YardWait::Money);
        }
        if (budget && std::int64_t{player(p).money} > needed) {
            ShipyardOrder order;
            order.player = p.player;
            order.island = p.yard_island;
            order.x = p.yard_x;
            order.y = p.yard_y;
            order.op = ShipyardOrder::Op::Build;
            order.ship_type = type;
            order.figure = package_ship;
            if (execute(order).accepted && rivals()) {
                log(p, "ordered a ship of type %u at the yard on island %u (money %d)", type, p.yard_island,
                    player(p).money);
            }
            return;
        }
    }
    // The yard is busy, a ship lies idle at it, or the money is short: with at least as many ships
    // as cities and none on offer yet, the ship at the yard is offered for half its price if it has
    // no cannons and nothing on board (the others are told), and gets no job for four looks.
    if (ships.size() < p.cities || at_yard == nullptr || at_yard->cannons != 0 ||
        std::any_of(ships.begin(), ships.end(), [](const Ship* s) { return s->for_sale; }) ||
        std::any_of(at_yard->cargo.begin(), at_yard->cargo.end(),
                    [](const CargoSlot& c) { return c.ware != 0 && c.amount != 0; })) {
        return;
    }
    ShipCommand offer;
    offer.player = p.player;
    offer.ship = at_yard->id;
    offer.op = ShipCommand::Op::OfferForSale;
    offer.factor = kSpareShipFactor;
    execute(offer);
    note(p, at_yard->id).cooldown = 4;
    log(p, "ship %u offered for sale", at_yard->id);
}

bool Engine::small_yard(const AiPlayer& p) const {
    // A yard of three tiles across builds the small ships (types 0 and 2), a larger one the large.
    const Tile t = tile(p.yard_island, p.yard_x, p.yard_y);
    return !t.valid() || t.type->size_x <= 3;
}

void Engine::buy_first_ship(AiPlayer& p) {
    // The original's: the cheapest ship another player offers, if the price stays below the money.
    // The original asks for no peace and buys from anyone; Open1602 leaves out the offers its Buy
    // turns down (pirates, soldiers on board) so that they do not hide a ship it could buy.
    const std::int64_t money = player(p).money;
    const Ship* best = nullptr;
    std::int32_t best_price = kFirstShipPriceLimit;
    for (const Ship& s : m_world.ships()) {
        const Player* seller = m_world.player(s.owner);
        if (!s.for_sale || s.sinking || s.owner == p.player || seller == nullptr ||
            (seller->role != PlayerRole::Human && seller->role != PlayerRole::Computer) ||
            std::any_of(s.cargo.begin(), s.cargo.end(), [](const CargoSlot& c) { return is_soldier_ware(c.ware); })) {
            continue;
        }
        const std::int32_t price = m_sim.fleet().sale_price(s);
        if (price < best_price) {
            best = &s;
            best_price = price;
        }
    }
    if (best == nullptr || std::int64_t{best_price} >= money) {
        return;
    }
    ShipCommand buy;
    buy.player = p.player;
    buy.ship = best->id;
    buy.op = ShipCommand::Op::Buy;
    const std::uint32_t id = best->id;
    if (execute(buy).accepted) {
        log(p, "bought first ship %u for %d", id, best_price);
    }
}

bool Engine::buy_ship(AiPlayer& p) {
    // Open1602 (the History Edition's computers buy ships too; Rules::computers_buy_ships, off with
    // the original's settings): a computer short of ships buys one a partner at peace offers at no
    // more than its yard price, if it keeps half its money. Not while it offers one itself, so
    // that two computers do not pass a ship back and forth; the cheapest offer first, then the
    // larger ship.
    if (!m_sim.rules().computers_buy_ships || p.pirates || tutorial()) {
        return false;
    }
    const std::vector<Ship*> ships = own_ships(p);
    if (std::any_of(ships.begin(), ships.end(), [](const Ship* s) { return s->for_sale; })) {
        return false;
    }
    const std::int64_t money = player(p).money;
    const Ship* best = nullptr;
    std::int32_t best_price = 0;
    std::uint32_t best_value = 0;
    for (const Ship& s : m_world.ships()) {
        const Player* seller = m_world.player(s.owner);
        if (!s.for_sale || s.sinking || s.owner == p.player || seller == nullptr ||
            (seller->role != PlayerRole::Human && seller->role != PlayerRole::Computer) ||
            s.sale_factor > kFullPriceFactor ||
            m_world.diplomacy().relation(p.player, s.owner).peace != Treaty::Signed ||
            std::any_of(s.cargo.begin(), s.cargo.end(), [](const CargoSlot& c) { return is_soldier_ware(c.ware); })) {
            continue;
        }
        const std::int32_t price = m_sim.fleet().sale_price(s);
        const assets::FigureType* t = ship_type(s);
        const std::uint32_t value = t != nullptr ? t->ship.price : 0;
        if (value == 0 || std::int64_t{price} * 2 > money) {
            continue;
        }
        if (best == nullptr || s.sale_factor < best->sale_factor ||
            (s.sale_factor == best->sale_factor && value > best_value)) {
            best = &s;
            best_price = price;
            best_value = value;
        }
    }
    if (best == nullptr) {
        return false;
    }
    ShipCommand buy;
    buy.player = p.player;
    buy.ship = best->id;
    buy.op = ShipCommand::Op::Buy;
    const std::uint32_t id = best->id;
    if (!execute(buy).accepted) {
        return false;
    }
    log(p, "bought ship %u for %d", id, best_price);
    return true;
}

}  // namespace o1602::sim::ai
