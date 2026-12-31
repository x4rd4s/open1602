// SPDX-License-Identifier: GPL-3.0-or-later
// "Insel erkunden": a ship explores the crops and deposits of the island it stands in.
// Part of sim::Fleet.

#include <algorithm>
#include <cstdlib>

#include "o1602/sim/game_data.hpp"
#include "o1602/sim/ships.hpp"

namespace o1602::sim {

namespace {

constexpr std::int32_t kIslandReach = 24;       // tiles looked for the land of an island
constexpr std::uint8_t kExploreSteps = 11;      // steps after the click
constexpr std::uint32_t kExploreStepMs = 1500;  // timer type 2, 15 tenths
constexpr std::uint8_t kCropsStep = 10;         // 3.0 s after the click
constexpr std::uint8_t kFirstOreStep = 7;       // 7.5 s
constexpr std::uint8_t kSecondOreStep = 5;      // 10.5 s
constexpr std::uint8_t kGoldStep = 2;           // 15.0 s

bool moving(const Ship& ship) noexcept {
    return ship.motion.phase == ShipMotion::Phase::Run || ship.motion.phase == ShipMotion::Phase::Turn;
}

}  // namespace

std::optional<std::uint16_t> Fleet::island_near(std::int32_t x, std::int32_t y, std::int32_t margin) const {
    const auto& islands = m_world->islands();
    const auto holds = [&](const WorldIsland& isl) {
        return x >= static_cast<std::int32_t>(isl.x) - margin && y >= static_cast<std::int32_t>(isl.y) - margin &&
               x < static_cast<std::int32_t>(isl.x + isl.map.width()) + margin &&
               y < static_cast<std::int32_t>(isl.y + isl.map.height()) + margin;
    };
    std::optional<std::uint16_t> first;
    bool several = false;
    for (std::size_t i = 0; i < islands.size() && !several; ++i) {
        if (holds(islands[i])) {
            several = first.has_value();
            first = first.value_or(static_cast<std::uint16_t>(i));
        }
    }
    if (!several) {
        return first;
    }
    // Rings of growing size around the tile: the first island with land on one is the nearest.
    const auto land = [&](const WorldIsland& isl, std::int32_t tx, std::int32_t ty) {
        const std::int32_t lx = tx - static_cast<std::int32_t>(isl.x);
        const std::int32_t ly = ty - static_cast<std::int32_t>(isl.y);
        if (!isl.map.contains(lx, ly)) {
            return false;
        }
        const MapCell& c = isl.map.top(static_cast<std::uint32_t>(lx), static_cast<std::uint32_t>(ly));
        const assets::BuildingType* b = c.empty() ? nullptr : m_buildings->by_sprite(c.sprite);
        return b != nullptr && !(b->kind >= assets::kind::kSea && b->kind <= assets::kind::kBeachVariant);
    };
    for (std::int32_t r = 0; r <= kIslandReach; ++r) {
        for (std::int32_t dy = -r; dy <= r; ++dy) {
            const std::int32_t step = std::abs(dy) == r ? 1 : 2 * r;
            for (std::int32_t dx = -r; dx <= r; dx += std::max(step, 1)) {
                for (std::size_t i = *first; i < islands.size(); ++i) {
                    if (holds(islands[i]) && land(islands[i], x + dx, y + dy)) {
                        return static_cast<std::uint16_t>(i);
                    }
                }
            }
        }
    }
    return first;
}

std::optional<std::uint16_t> Fleet::island_at_ship(const Ship& ship) const {
    // The rectangle itself, without the margin of 5 tiles that discovering uses.
    return island_near(static_cast<std::int32_t>(ship.x), static_cast<std::int32_t>(ship.y), 0);
}

ExploreState Fleet::explore_state(const Ship& ship, PlayerId player) const {
    if (ship.sinking || ship.cart() || (player != kNoPlayer && ship.owner != player)) {
        return ExploreState::NotAllowed;
    }
    if (ship.explore_steps != 0) {
        return ExploreState::Running;
    }
    if (moving(ship)) {
        return ExploreState::Moving;
    }
    const auto island = island_at_ship(ship);
    if (!island) {
        return ExploreState::NoIsland;
    }
    if (discovers_by_sight(ship.owner) && !m_world->islands()[*island].discovered_by(ship.owner)) {
        return ExploreState::NoIsland;  // none the player knows of
    }
    // Done when the crops are known and no ore or gold deposit is unknown. Unlike the
    // original, a shipyard in reach or a pirate Kontor does not hide the button (U-013).
    const WorldIsland& isl = m_world->islands()[*island];
    if (!isl.explored_by(ship.owner)) {
        return ExploreState::Possible;
    }
    for (const auto& d : isl.header.deposits) {
        if ((d.ware == ware::kOre || d.ware == ware::kGold) && !deposit_known(d, ship.owner)) {
            return ExploreState::Possible;
        }
    }
    return ExploreState::Done;
}

bool Fleet::explore(const ExploreOrder& order) {
    Ship* ship = m_world->ship(order.ship);
    // A second click while exploring is refused (the original starts a second timer, U-012).
    if (ship == nullptr || explore_state(*ship, order.player) != ExploreState::Possible) {
        return false;
    }
    ship->explore_steps = kExploreSteps;
    ship->explore_next_ms = m_world->time_ms() + kExploreStepMs;
    return true;
}

void Fleet::stop_exploring(Ship& ship) {
    if (ship.explore_steps == 0) {
        return;
    }
    ship.explore_steps = 0;
    m_events.push_back(ShipEvent{ShipEvent::Kind::ExploreFinished, ship.id, ship.owner, 0xFFFF});
}

void Fleet::explore_tick() {
    for (Ship& ship : m_world->ships()) {
        if (ship.explore_steps == 0) {
            continue;
        }
        if (moving(ship) || ship.sinking) {
            stop_exploring(ship);  // under way again
            continue;
        }
        while (ship.explore_steps != 0 && m_world->time_ms() >= ship.explore_next_ms) {
            explore_step(ship);
        }
    }
}

void Fleet::explore_step(Ship& ship) {
    const auto found = island_at_ship(ship);
    if (!found) {
        stop_exploring(ship);  // the original ends without resetting the counter (U-011)
        return;
    }
    WorldIsland& isl = m_world->island(*found);
    const PlayerId p = ship.owner;
    const std::uint8_t n = ship.explore_steps;
    if (n == kCropsStep && !isl.explored_by(p)) {
        // Message 0x2A at the centre of the island.
        isl.explore(p);
        ShipEvent e{ShipEvent::Kind::CropsExplored, ship.id, p, *found};
        e.x = static_cast<std::uint16_t>(isl.map.width() / 2);
        e.y = static_cast<std::uint16_t>(isl.map.height() / 2);
        m_events.push_back(e);
    } else if (n == kFirstOreStep || n == kSecondOreStep || n == kGoldStep) {
        // Deposits from the end of the list. The original finds one ore deposit at each ore step
        // and up to two gold veins, which is every deposit of its islands. Islands of their own
        // shape can have many more, so one exploration finds them all: half of the unknown ore
        // (rounded up) at the first ore step, the rest at the second, every gold vein at the
        // gold step. Up to two of each, that is exactly the original's count.
        const std::uint8_t ware = n == kGoldStep ? ware::kGold : ware::kOre;
        auto& deposits = isl.header.deposits;
        const auto unknown = static_cast<std::uint32_t>(std::count_if(
            deposits.begin(), deposits.end(), [&](const auto& d) { return d.ware == ware && !deposit_known(d, p); }));
        std::uint32_t left = n == kFirstOreStep ? (unknown + 1) / 2 : unknown;
        for (auto it = deposits.rbegin(); it != deposits.rend() && left != 0; ++it) {
            if (it->ware != ware || deposit_known(*it, p)) {
                continue;
            }
            it->mask.insert(p);
            --left;
            ShipEvent e{ShipEvent::Kind::DepositFound, ship.id, p, *found};
            e.ware = ware;
            e.x = it->x;
            e.y = it->y;
            m_events.push_back(e);
        }
    }
    if (n <= 1) {
        ship.explore_steps = 0;
        m_events.push_back(ShipEvent{ShipEvent::Kind::ExploreFinished, ship.id, p, *found});
        return;
    }
    ship.explore_steps = static_cast<std::uint8_t>(n - 1);
    ship.explore_next_ms += kExploreStepMs;
}

}  // namespace o1602::sim
