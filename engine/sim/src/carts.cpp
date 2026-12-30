// SPDX-License-Identifier: GPL-3.0-or-later
//
// The trade cart, "fahrender Händler": a player's TRADER1 that
// the city panel's button 43026 sends out from the Kontor. The original keeps it in the ship table
// (SHIP4 kind 5) with a ship's name, holds and trade route, and moves it with its own logic:
// on land, through the walk grid of the carriers, to a
// clicked tile or within 2 tiles of a market or Kontor. There it trades as a ship
// does at a Kontor: its owner's goods for nothing, a foreign city's with a trade treaty.
#include <algorithm>
#include <array>
#include <cstdlib>
#include <functional>
#include <queue>
#include <utility>
#include <vector>

#include "o1602/sim/logistics.hpp"
#include "o1602/sim/ships.hpp"

namespace o1602::sim {

namespace {

constexpr std::uint32_t kCartIdleMs = 1000;   // an idle cart decides again after a second
constexpr std::uint32_t kCartNoWayMs = 2000;  // after a plan without a way
constexpr std::uint8_t kCartMaxFailures = 2;  // the order is given up after the third failed plan
/// A tile takes 6 250 000 * Wegspeed / Speed microseconds straight, sqrt 2 times that diagonally
/// (0.16 * Speed / Wegspeed tiles per second).
constexpr std::uint64_t kCartStraightUs = 6'250'000;
constexpr std::uint64_t kCartDiagonalUs = 8'838'835;
constexpr std::uint8_t kFootprintCost = 40;  // a building it stands in

/// The island whose rectangle holds the world tile, if any.
std::optional<std::uint16_t> island_of(const World& world, std::int32_t wx, std::int32_t wy) {
    if (wx < 0 || wy < 0 || !world.contains(static_cast<std::uint32_t>(wx), static_cast<std::uint32_t>(wy))) {
        return std::nullopt;
    }
    const std::uint16_t island = world.cell(static_cast<std::uint32_t>(wx), static_cast<std::uint32_t>(wy)).island;
    if (island == World::kSea || island >= world.islands().size()) {
        return std::nullopt;
    }
    return island;
}

/// The building on an island tile, if any.
const assets::BuildingType* building_on(const IslandMap& map, const assets::BuildingTable& buildings, std::int32_t x,
                                        std::int32_t y) {
    if (!map.contains(x, y)) {
        return nullptr;
    }
    const MapCell& c = map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
    return c.empty() ? nullptr : buildings.by_sprite(c.sprite);
}

/// Open1602: whether the tile is a gate its owner has closed: it stops foreign carts too.
bool closed_gate(const World& world, const assets::BuildingType& building, const MapCell& cell, PlayerId cart_owner) {
    if (building.kind != building_kind::kGate || cell.owner == cart_owner) {
        return false;
    }
    const Player* owner = world.player(cell.owner);
    return owner != nullptr && owner->gates_closed;
}

/// Whether a cart can drive on the world tile.
bool drivable(const World& world, const assets::BuildingTable& buildings, std::int32_t wx, std::int32_t wy) {
    const auto island = island_of(world, wx, wy);
    if (!island) {
        return false;
    }
    const WorldIsland& isl = world.islands()[*island];
    const std::int32_t x = wx - static_cast<std::int32_t>(isl.x);
    const std::int32_t y = wy - static_cast<std::int32_t>(isl.y);
    const assets::BuildingType* b = building_on(isl.map, buildings, x, y);
    return b != nullptr &&
           walkable(*b, isl.map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)), WalkClass::Land);
}

bool trades_there(const assets::BuildingType* b) {
    return b != nullptr && (b->prod_kind == prod::kMarket || b->prod_kind == prod::kKontor);
}

}  // namespace

std::vector<std::size_t> cities_near_cart(const World& world, const assets::BuildingTable& buildings, std::int32_t wx,
                                          std::int32_t wy, std::int32_t reach) {
    std::vector<std::size_t> out;
    const auto island = island_of(world, wx, wy);
    if (!island) {
        return out;
    }
    const WorldIsland& isl = world.islands()[*island];
    const std::int32_t lx = wx - static_cast<std::int32_t>(isl.x);
    const std::int32_t ly = wy - static_cast<std::int32_t>(isl.y);
    for (std::int32_t dy = -reach; dy <= reach; ++dy) {
        for (std::int32_t dx = -reach; dx <= reach; ++dx) {
            if (!trades_there(building_on(isl.map, buildings, lx + dx, ly + dy))) {
                continue;
            }
            const MapCell& c = isl.map.top(static_cast<std::uint32_t>(lx + dx), static_cast<std::uint32_t>(ly + dy));
            const City* city = c.city != MapCell::kNoCity ? world.city(*island, c.city) : nullptr;
            if (city == nullptr) {
                continue;
            }
            const auto index = static_cast<std::size_t>(city - world.cities().data());
            if (std::find(out.begin(), out.end(), index) == out.end()) {
                out.push_back(index);
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool cart_drivable(const World& world, const assets::BuildingTable& buildings, std::int32_t wx, std::int32_t wy) {
    return drivable(world, buildings, wx, wy);
}

const Ship* trade_cart_of(const World& world, PlayerId player, std::uint16_t island) {
    for (const Ship& s : world.ships()) {
        if (s.cart() && s.owner == player && !s.sinking && island_of(world, s.x, s.y) == island) {
            return &s;
        }
    }
    return nullptr;
}

std::vector<const Ship*> trade_carts_of(const World& world, PlayerId player, std::uint16_t island) {
    std::vector<const Ship*> carts;
    for (const Ship& s : world.ships()) {
        if (s.cart() && s.owner == player && !s.sinking && island_of(world, s.x, s.y) == island) {
            carts.push_back(&s);
        }
    }
    return carts;
}

std::uint32_t cart_places(const World& world, const assets::BuildingTable& buildings, PlayerId player,
                          std::uint16_t island) {
    if (island >= world.islands().size()) {
        return 0;
    }
    const IslandMap& map = world.islands()[island].map;
    std::uint32_t n = 0;
    for (const Production& p : world.productions()) {
        if (p.used && p.island == island && map.contains(p.x, p.y) && map.top(p.x, p.y).owner == player &&
            trades_there(building_on(map, buildings, p.x, p.y))) {
            ++n;
        }
    }
    return n;
}

const Ship* Fleet::cart_of(PlayerId player, std::uint16_t island) const {
    return trade_cart_of(*m_world, player, island);
}

std::uint32_t Fleet::request_cart(const CartRequest& r) {
    // At the city's Kontor or market, for its owner, one per island (Open1602: Rules::more_carts).
    City* city = m_world->city(r.island, r.city);
    const Player* player = m_world->player(r.player);
    if (city == nullptr || player == nullptr || !player->active() ||
        (player->role != PlayerRole::Human && player->role != PlayerRole::Computer) || city->owner != r.player ||
        !city->warehouse_x || !city->warehouse_y || r.island >= m_world->islands().size()) {
        return 0;
    }
    if (cart_of(r.player, r.island) != nullptr && (!r.another || !m_rules->more_carts ||
                                                   trade_carts_of(*m_world, r.player, r.island).size() >=
                                                       cart_places(*m_world, *m_buildings, r.player, r.island))) {
        return 0;  // one per island, or in Open1602 one for each Kontor and market there
    }
    const assets::FigureType* type = m_figures->get(figure::kTradeCart);
    if (type == nullptr) {
        return 0;
    }
    const WorldIsland& isl = m_world->islands()[r.island];
    const std::uint32_t sx = isl.x + *city->warehouse_x;
    const std::uint32_t sy = isl.y + *city->warehouse_y;
    if ((r.x == sx && r.y == sy) || island_of(*m_world, r.x, r.y) != r.island) {
        return 0;  // a click on the Kontor itself sends nothing out; only to a tile of its island
    }
    // It sets off from the middle (origin + half its footprint) of the Kontor, or of the city's
    // market whose window asked for it, as in the original.
    TilePos from{static_cast<std::int32_t>(*city->warehouse_x), static_cast<std::int32_t>(*city->warehouse_y)};
    if (island_of(*m_world, r.from_x, r.from_y) == r.island) {
        const TilePos at{static_cast<std::int32_t>(r.from_x) - static_cast<std::int32_t>(isl.x),
                         static_cast<std::int32_t>(r.from_y) - static_cast<std::int32_t>(isl.y)};
        if (const auto m = building_at(*m_world, *m_buildings, r.island, at);
            m && m->type->prod_kind == prod::kMarket && m->city == r.city) {
            from = m->origin;
        }
    }
    std::uint32_t cx = sx;
    std::uint32_t cy = sy;
    if (const auto b = building_at(*m_world, *m_buildings, r.island, from)) {
        cx = isl.x + static_cast<std::uint32_t>(b->origin.x) + b->width / 2;
        cy = isl.y + static_cast<std::uint32_t>(b->origin.y) + b->height / 2;
    }
    Ship cart = make_ship(next_ship_name(), cx, cy, figure::kTradeCart, r.player, 4);
    cart.cargo.resize(type->ship.cargo_slots != 0 ? type->ship.cargo_slots : 3U);
    cart.health = type->ship.max_health;
    cart.previous = Target::city_of(r.island, r.city);
    cart.target = Target::position(r.x, r.y);
    cart.order = cart.target;
    m_world->add_ship(std::move(cart));
    return m_world->ships().back().id;
}

bool Fleet::cart_target_allowed(const Ship& ship, const Target& target) const {
    const auto island = island_of(*m_world, ship.x, ship.y);
    if (!island || !target_valid(target)) {
        return false;
    }
    switch (target.kind) {
        case Target::Kind::Position:
            return island_of(*m_world, static_cast<std::int32_t>(target.x), static_cast<std::int32_t>(target.y)) ==
                   island;
        case Target::Kind::City:
            return target.island == *island;
        default:
            return false;
    }
}

bool Fleet::cart_at(const Ship& ship, const Target& target) const {
    switch (target.kind) {
        case Target::Kind::Position: {
            // The tile itself, or next to it when a cart cannot drive there (a house, a field).
            const auto tx = static_cast<std::int32_t>(target.x);
            const auto ty = static_cast<std::int32_t>(target.y);
            if (ship.x == tx && ship.y == ty) {
                return true;
            }
            return std::max(std::abs(ship.x - tx), std::abs(ship.y - ty)) <= 1 &&
                   !drivable(*m_world, *m_buildings, tx, ty);
        }
        case Target::Kind::City: {
            const City* city = m_world->city(target.island, target.city);
            if (city == nullptr) {
                return false;
            }
            const auto index = static_cast<std::size_t>(city - m_world->cities().data());
            const std::vector<std::size_t> near = cities_near_cart(*m_world, *m_buildings, ship.x, ship.y);
            return std::find(near.begin(), near.end(), index) != near.end();
        }
        default:
            return false;
    }
}

std::uint32_t Fleet::cart_run_us(const Ship& ship, std::uint8_t direction) const {
    const assets::FigureType* t = type_of(ship);
    const std::uint64_t speed = t != nullptr && t->speed != 0 ? t->speed : 300U;
    const std::uint8_t speed_type = t != nullptr ? std::min<std::uint8_t>(t->speed_type, 3) : 2U;
    // The Wegspeed of the tile it leaves.
    std::uint64_t cost = kFootprintCost;
    if (const auto island = island_of(*m_world, ship.x, ship.y)) {
        const WorldIsland& isl = m_world->islands()[*island];
        const std::int32_t x = ship.x - static_cast<std::int32_t>(isl.x);
        const std::int32_t y = ship.y - static_cast<std::int32_t>(isl.y);
        const assets::BuildingType* b = building_on(isl.map, *m_buildings, x, y);
        if (b != nullptr &&
            walkable(*b, isl.map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)), WalkClass::Land)) {
            cost = b->walk_speed[speed_type] != 0 ? b->walk_speed[speed_type] : 32U;
        }
    }
    const std::uint64_t per_tile = ((direction & 1U) != 0 ? kCartDiagonalUs : kCartStraightUs) * cost / speed;
    return static_cast<std::uint32_t>(std::max<std::uint64_t>(1, per_tile));
}

bool Fleet::cart_connects(const Ship& ship, std::uint16_t island) {
    // Whether, not how: walks from the cart and from the target at once, each towards the other, and
    // looks only at the tiles it comes to. Woods and mountains part the towns of a giant island, and
    // plan_cart's search of its million tiles takes far longer than walking the smaller of the two lands.
    const WorldIsland& isl = m_world->islands()[island];
    const IslandMap& map = isl.map;
    const TilePos corner{static_cast<std::int32_t>(isl.x), static_cast<std::int32_t>(isl.y)};
    const TilePos start{ship.x - corner.x, ship.y - corner.y};
    const Target& target = ship.target;
    const auto cell = [&](TilePos p) -> const MapCell& {
        return map.top(static_cast<std::uint32_t>(p.x), static_cast<std::uint32_t>(p.y));
    };
    // The building it stands in is open to it as in PathFinder::open_footprint.
    const auto home = building_at(*m_world, *m_buildings, island, start);
    const assets::BuildingType* home_type = home ? building_on(map, *m_buildings, start.x, start.y) : nullptr;
    const auto in_home = [&](TilePos p) {
        if (!home || p.x < home->origin.x || p.x >= home->origin.x + static_cast<std::int32_t>(home->width) ||
            p.y < home->origin.y || p.y >= home->origin.y + static_cast<std::int32_t>(home->height)) {
            return false;
        }
        const MapCell& ground = map.ground(static_cast<std::uint32_t>(p.x), static_cast<std::uint32_t>(p.y));
        const assets::BuildingType* under = ground.empty() ? nullptr : m_buildings->by_sprite(ground.sprite);
        return home_type == nullptr || !home_type->draw_ground ||
               (under != nullptr && under->kind >= kind::kForest && under->kind <= kind::kRuin);
    };
    const auto open = [&](TilePos p) {
        if (!map.contains(p.x, p.y)) {
            return false;
        }
        const assets::BuildingType* b = building_on(map, *m_buildings, p.x, p.y);
        return b != nullptr && !closed_gate(*m_world, *b, cell(p), ship.owner) &&
               (walkable(*b, cell(p), WalkClass::Land) || in_home(p));
    };
    const auto width = static_cast<std::int32_t>(map.width());
    const auto index = [&](TilePos p) { return static_cast<std::size_t>(p.y * width + p.x); };
    struct Walk {
        std::uint8_t mark;
        TilePos aim;
        // By the distance to the aim; the tile.
        std::priority_queue<std::pair<std::int32_t, std::int32_t>, std::vector<std::pair<std::int32_t, std::int32_t>>,
                            std::greater<>>
            queue;
    };
    std::array<Walk, 2> walks{Walk{1, start, {}}, Walk{2, start, {}}};
    std::vector<std::uint8_t> seen(std::size_t{map.width()} * map.height(), 0);
    const auto visit = [&](Walk& w, TilePos p) {
        seen[index(p)] = w.mark;
        w.queue.emplace(std::max(std::abs(p.x - w.aim.x), std::abs(p.y - w.aim.y)), p.y * width + p.x);
    };
    // plan_cart's goals, where the second walk starts.
    const auto goals_near = [&](TilePos p, std::int32_t reach) {
        for (std::int32_t dy = -reach; dy <= reach; ++dy) {
            for (std::int32_t dx = -reach; dx <= reach; ++dx) {
                const TilePos q{p.x + dx, p.y + dy};
                if (open(q) && seen[index(q)] == 0) {
                    walks[0].aim = q;
                    visit(walks[1], q);
                }
            }
        }
    };
    if (target.kind == Target::Kind::Position) {
        const TilePos t{static_cast<std::int32_t>(target.x) - corner.x, static_cast<std::int32_t>(target.y) - corner.y};
        goals_near(t, open(t) ? 0 : 1);
    } else if (target.kind == Target::Kind::City && target.island == island) {
        std::vector<TilePos> trading;
        for (std::int32_t y = 0; y < static_cast<std::int32_t>(map.height()); ++y) {
            for (std::int32_t x = 0; x < width; ++x) {
                if (cell({x, y}).city == target.city && trades_there(building_on(map, *m_buildings, x, y))) {
                    trading.push_back({x, y});
                }
            }
        }
        for (const std::int32_t reach : {kCartHandReach, kCartReach}) {
            if (walks[1].queue.empty()) {
                std::ranges::for_each(trading, [&](TilePos p) { goals_near(p, reach); });
            }
        }
    }
    if (seen[index(start)] != 0) {
        return true;
    }
    visit(walks[0], start);
    const auto passable = [&](TilePos p) { return p == start || open(p); };
    while (!walks[0].queue.empty() && !walks[1].queue.empty()) {
        for (Walk& w : walks) {
            const TilePos at{w.queue.top().second % width, w.queue.top().second / width};
            w.queue.pop();
            for (std::uint8_t dir = 0; dir < 8; ++dir) {
                const TilePos to{at.x + step_x(dir), at.y + step_y(dir)};
                if (!map.contains(to.x, to.y) || seen[index(to)] == w.mark || !passable(to)) {
                    continue;
                }
                // No corner cutting, as in PathFinder::expand.
                if (to.x != at.x && to.y != at.y && (!passable({to.x, at.y}) || !passable({at.x, to.y}))) {
                    continue;
                }
                if (seen[index(to)] != 0) {
                    return true;  // the two walks meet
                }
                visit(w, to);
            }
            if (w.queue.empty()) {
                break;
            }
        }
    }
    return false;
}

bool Fleet::plan_cart(Ship& ship) {
    // The A* over the walk grid of the carriers (roads, open ground, ruins, squares,
    // bridges, piers, the middle of gates) of the whole island; Open1602's exact search.
    ShipMotion& m = ship.motion;
    m.path.clear();
    m.path_index = 0;
    const auto island = island_of(*m_world, ship.x, ship.y);
    if (!island) {
        return false;
    }
    const WorldIsland& isl = m_world->islands()[*island];
    const IslandMap& map = isl.map;
    const assets::FigureType* type = type_of(ship);
    const std::uint8_t speed_type = type != nullptr ? type->speed_type : std::uint8_t{2};
    if (!cart_connects(ship, *island)) {
        return false;
    }
    Catchment area;
    area.centre = {static_cast<std::int32_t>(map.width() / 2), static_cast<std::int32_t>(map.height() / 2)};
    area.radius = static_cast<std::uint16_t>(std::max(map.width(), map.height()) / 2 + 1);
    m_cart_paths.begin(map, *m_buildings, area, WalkClass::Land, speed_type, false);
    const auto ox = static_cast<std::int32_t>(isl.x);
    const auto oy = static_cast<std::int32_t>(isl.y);
    // The building it stands in (the Kontor it set off from) is open to it, so that it can leave
    // it from the middle.
    if (const auto b = building_at(*m_world, *m_buildings, *island, {ship.x - ox, ship.y - oy})) {
        m_cart_paths.open_footprint(b->origin, b->width, b->height);
    }
    const auto goal_near = [&](std::int32_t x, std::int32_t y, std::int32_t reach) {
        bool any = false;
        for (std::int32_t dy = -reach; dy <= reach; ++dy) {
            for (std::int32_t dx = -reach; dx <= reach; ++dx) {
                const TilePos q{x + dx, y + dy};
                if (m_cart_paths.cell(q) == PathFinder::Cell::Walkable ||
                    m_cart_paths.cell(q) == PathFinder::Cell::Goal) {
                    m_cart_paths.set(q, PathFinder::Cell::Goal);
                    any = true;
                }
            }
        }
        return any;
    };
    std::vector<TilePos> city_tiles;  // the target city's markets and Kontor
    for (std::uint32_t y = 0; y < map.height(); ++y) {
        for (std::uint32_t x = 0; x < map.width(); ++x) {
            const MapCell& c = map.top(x, y);
            const assets::BuildingType* b = c.empty() ? nullptr : m_buildings->by_sprite(c.sprite);
            if (b == nullptr) {
                continue;
            }
            const TilePos p{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)};
            if (closed_gate(*m_world, *b, c, ship.owner)) {
                m_cart_paths.set(p, PathFinder::Cell::Blocked);
            }
            if (ship.target.kind == Target::Kind::City && trades_there(b) && c.city == ship.target.city &&
                *island == ship.target.island) {
                city_tiles.push_back(p);
            }
        }
    }
    // A city: next to its market or Kontor, where the window offers the exchange by hand; where no
    // tile there can be driven to, within the reach of a route stop.
    bool beside = false;
    for (const TilePos& p : city_tiles) {
        beside = goal_near(p.x, p.y, kCartHandReach) || beside;
    }
    if (!beside) {
        for (const TilePos& p : city_tiles) {
            goal_near(p.x, p.y, kCartReach);
        }
    }
    if (ship.target.kind == Target::Kind::Position) {
        const TilePos t{static_cast<std::int32_t>(ship.target.x) - ox, static_cast<std::int32_t>(ship.target.y) - oy};
        if (m_cart_paths.cell(t) == PathFinder::Cell::Walkable) {
            m_cart_paths.set(t, PathFinder::Cell::Goal);
        } else {
            (void)goal_near(t.x, t.y, 1);
        }
    }
    const TilePos start{ship.x - ox, ship.y - oy};
    const auto end = m_cart_paths.search(start, [](TilePos) { return PathFinder::Answer::Accept; });
    std::vector<TilePos> tiles;
    if (!end || !m_cart_paths.path_to(*end, tiles) || tiles.empty()) {
        return false;
    }
    TilePos from = start;
    for (const TilePos& to : tiles) {
        if (m.path.size() >= kMaxCartRuns) {
            break;  // planned on from there
        }
        m.path.push_back(
            static_cast<std::uint8_t>((static_cast<std::uint32_t>(direction_between(from, to)) << 4U) | 1U));
        from = to;
    }
    return true;
}

std::vector<TilePos> cart_road(const Ship& cart) {
    std::vector<TilePos> road;
    TilePos at{cart.x, cart.y};
    for (std::size_t i = cart.motion.path_index; i < cart.motion.path.size(); ++i) {
        const std::uint8_t code = cart.motion.path[i];
        const auto dir = static_cast<std::uint8_t>((code >> 4U) & 7U);
        for (std::uint32_t n = code & 0x0FU; n > 0; --n) {
            at = {at.x + step_x(dir), at.y + step_y(dir)};
            road.push_back(at);
        }
    }
    return road;
}

std::uint64_t Fleet::closed_gates() const {
    static_assert(kMaxPlayers <= 64);
    std::uint64_t gates = 0;
    for (std::size_t i = 0; i < m_world->players().size(); ++i) {
        gates |= std::uint64_t{m_world->players()[i].gates_closed} << i;
    }
    return gates;
}

bool Fleet::cart_gets_to(PlayerId owner, std::uint32_t x, std::uint32_t y, const Target& target) {
    Ship probe = make_ship({}, x, y, figure::kTradeCart, owner);
    probe.target = target;
    const auto island = island_of(*m_world, probe.x, probe.y);
    return island && cart_target_allowed(probe, target) && (cart_at(probe, target) || cart_connects(probe, *island));
}

bool Fleet::cart_way(PlayerId owner, std::uint32_t x, std::uint32_t y, const Target& target,
                     std::vector<TilePos>* road) {
    Ship probe = make_ship({}, x, y, figure::kTradeCart, owner);
    probe.target = target;
    if (!cart_target_allowed(probe, target)) {
        return false;
    }
    if (road != nullptr) {
        road->clear();
    }
    if (cart_at(probe, target)) {
        return true;
    }
    if (!plan_cart(probe)) {
        return false;
    }
    if (road != nullptr) {
        *road = cart_road(probe);
    }
    return true;
}

void Fleet::decide_cart(Ship& ship) {
    // At the end of each tile whether it has arrived, the next stop of its
    // route, a way to the target. No sea, no fighting, no other ships in its way.
    ShipMotion& m = ship.motion;
    if (ship.sinking) {
        return;
    }
    if (!ship.target.empty() && !cart_target_allowed(ship, ship.target)) {
        finish_order(ship);
    }
    const bool path_done = m.path_index >= m.path.size();
    std::optional<std::uint32_t> wait;
    bool want_plan = false;
    if (path_done) {
        if (!ship.target.empty() && cart_at(ship, ship.target)) {
            wait = arrive_at_target(ship);
        }
        if (ship.target.empty() && !wait && ship.route.active) {
            route_next_stop(ship);
        }
        want_plan = !ship.target.empty() && !wait && !cart_at(ship, ship.target);
    }
    if (want_plan && m_plans_left == 0) {
        start_wait(ship, std::max<std::uint32_t>(1, m_tick_ms));
        return;
    }
    if (want_plan) {
        --m_plans_left;
        if (!plan_cart(ship)) {
            ++m.failures;
            if (m.failures > kCartMaxFailures) {
                m_events.push_back(ShipEvent{ShipEvent::Kind::GaveUp, ship.id, ship.owner});
                if (ship.route.active) {
                    // Open1602: a stop without a way counts as a refused transfer, so three such
                    // rounds warn the player and the route list shows it red.
                    ship.route.problem = true;
                    route_next_stop(ship);
                } else {
                    finish_order(ship);
                }
            }
            start_wait(ship, kCartNoWayMs);
            return;
        }
    }
    if (wait) {
        m.path.clear();
        m.path_index = 0;
        start_wait(ship, *wait);
        return;
    }
    if (!start_next_run(ship)) {
        start_wait(ship, kCartIdleMs);
    }
}

}  // namespace o1602::sim
