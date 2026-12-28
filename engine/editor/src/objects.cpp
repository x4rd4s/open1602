// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/editor/objects.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

#include "o1602/editor/islands.hpp"
#include "o1602/editor/special_objects.hpp"
#include "o1602/sim/island_map.hpp"
#include "o1602/sim/logistics.hpp"
#include "o1602/sim/ships.hpp"
#include "o1602/sim/soldier.hpp"
#include "o1602/sim/world.hpp"

namespace o1602::editor {

using annokit::core::ErrorCode;
using annokit::core::make_error;

namespace {

/// The tiles of `at` show their ground again; false if they show it already (terrain, not built).
bool clear_to_ground(sim::IslandMap& map, const sim::BuildingAt& at) {
    bool cleared = false;
    for (std::uint32_t j = 0; j < at.height; ++j) {
        for (std::uint32_t i = 0; i < at.width; ++i) {
            const auto x = static_cast<std::uint32_t>(at.origin.x) + i;
            const auto y = static_cast<std::uint32_t>(at.origin.y) + j;
            if (x >= map.width() || y >= map.height()) {
                continue;
            }
            const sim::MapCell& top = map.top(x, y);
            const sim::MapCell& ground = map.ground(x, y);
            if (top.sprite != ground.sprite || top.rotation != ground.rotation) {
                map.restore_ground(x, y);
                cleared = true;
            }
        }
    }
    return cleared;
}

/// Forgets what the game keeps about the building at `at` once the editor cleared its tiles: its
/// house, production, cost, damage and tower entries.
void forget_building(sim::World& world, std::uint16_t island, const sim::BuildingAt& at) {
    const auto x = static_cast<std::uint16_t>(at.origin.x);
    const auto y = static_cast<std::uint16_t>(at.origin.y);
    if (world.house(island, x, y) != nullptr) {
        world.remove_house(island, x, y);
    }
    (void)world.remove_production(island, x, y);
    const auto here = [&](const auto& e) { return e.island == island && e.x == x && e.y == y; };
    std::erase_if(world.cost_buildings(), here);
    std::erase_if(world.building_damage(), here);
    std::erase_if(world.towers(), here);
}

/// Whether tower `t` names no standing tower: the building at its tile is gone or another.
bool fallen(const sim::World& world, const assets::BuildingTable& buildings, const sim::Tower& t) {
    if (t.island >= world.islands().size()) {
        return true;
    }
    const auto b = sim::building_at(world, buildings, t.island, {t.x, t.y});
    return !b || b->type->prod_kind != assets::prod::kTower || b->origin.x != t.x || b->origin.y != t.y;
}

/// Forgets the towers of `island` whose building is gone: the game drops them on its next look
/// (Military::update_towers), the editor at once, so that they do not hold the island.
void forget_fallen_towers(sim::World& world, const assets::BuildingTable& buildings, std::uint16_t island) {
    std::erase_if(world.towers(),
                  [&](const sim::Tower& t) { return t.island == island && fallen(world, buildings, t); });
}

}  // namespace

bool refuse_second_city(const sim::World& world, const sim::BuildOrder& order, sim::BuildPlan& plan) {
    if (plan.placed == 0 || plan.city != sim::MapCell::kNoCity) {
        return false;
    }
    const bool second = std::any_of(world.cities().begin(), world.cities().end(), [&](const sim::City& c) {
        return c.island == order.island && c.owner == order.player;
    });
    if (!second) {
        return false;
    }
    for (sim::PlannedBuild& p : plan.items) {
        if (p.ok()) {
            p.refusal = sim::BuildRefusal::CityLimit;
        }
    }
    plan.placed = 0;
    return true;
}

PlacedBuildings place_buildings(const sim::World& world, const assets::BuildingTable& buildings, sim::BuildOrder order,
                                const std::vector<std::string>& city_names, std::string_view own_name) {
    order.free = true;
    PlacedBuildings result;
    result.plan = sim::plan_build(world, buildings, order);
    if (result.plan.placed == 0) {
        return result;
    }
    const auto has_city = [&](const sim::World& w, std::uint16_t island, std::uint8_t index) {
        return w.city(island, index) != nullptr;
    };
    if (refuse_second_city(world, order, result.plan)) {
        return result;
    }
    sim::World after = world;
    result.plan = sim::execute_build(after, buildings, order, city_names, nullptr);
    // A native village founded trades as a new game's villages do (the author may change it).
    for (std::uint8_t index = 0; index < sim::kMaxCitiesPerIsland; ++index) {
        sim::City* c = after.city(order.island, index);
        if (c != nullptr && !has_city(world, order.island, index) &&
            after.acts_as(c->owner, sim::FactionBehaviour::Natives)) {
            sim::native_village_offer(after, after.islands()[order.island], *c);
        }
    }
    if (!own_name.empty()) {
        // A city founded: its own name, and the list's turn stays where it was.
        for (std::uint8_t index = 0; index < sim::kMaxCitiesPerIsland; ++index) {
            sim::City* c = after.city(order.island, index);
            if (c != nullptr && !has_city(world, order.island, index)) {
                c->name = numbered_name(after, own_name);
                after.set_city_name_index(world.city_name_index());
            }
        }
    }
    if (result.plan.placed > 0) {
        result.step = std::make_unique<WorldEdit>(std::move(after), "building_place");
    }
    return result;
}

std::string numbered_name(const sim::World& world, std::string_view name) {
    const auto taken = [&](const std::string& n) {
        return std::any_of(world.cities().begin(), world.cities().end(),
                           [&](const sim::City& c) { return c.name == n; });
    };
    std::string candidate(name);
    for (int n = 2; taken(candidate); ++n) {
        candidate = std::string(name) + " " + std::to_string(n);
    }
    return candidate;
}

annokit::core::Result<std::unique_ptr<Operation>> remove_building(const sim::World& world,
                                                                  const assets::BuildingTable& buildings,
                                                                  std::uint16_t island, sim::TilePos tile) {
    if (island >= world.islands().size()) {
        return make_error(ErrorCode::NotFound, "no such island");
    }
    const auto at = sim::building_at(world, buildings, island, tile);
    if (!at) {
        return make_error(ErrorCode::NotFound, "no building there");
    }
    const sim::IslandMap& map = world.islands()[island].map;
    const sim::MapCell& cell =
        map.top(static_cast<std::uint32_t>(at->origin.x), static_cast<std::uint32_t>(at->origin.y));
    const std::int32_t k = at->type->kind;
    if ((at->city == sim::MapCell::kNoCity || world.city(island, at->city) == nullptr) &&
        (k == assets::kind::kPier || is_special(buildings, *at->type) ||
         sim::territory_building(buildings, *at->type))) {
        // A pier or ruin outside every city (left by a Kontor taken away in an older map), a
        // building whose city is gone (a tower of the original's scenarios that stayed when its
        // city went), or a special object (a wild field, an unused building): the ground under
        // it comes back.
        sim::World after = world;
        if (!clear_to_ground(after.island(island).map, *at)) {
            return make_error(ErrorCode::Unsupported, "the building cannot be taken away");
        }
        forget_building(after, island, *at);
        forget_fallen_towers(after, buildings, island);
        // A growing field grows no more.
        std::erase_if(after.growth().entries, [&](const sim::GrowthEntry& e) {
            return e.island == island && e.x >= at->origin.x && e.y >= at->origin.y &&
                   e.x < at->origin.x + static_cast<std::int32_t>(at->width) &&
                   e.y < at->origin.y + static_cast<std::int32_t>(at->height);
        });
        return std::unique_ptr<Operation>(std::make_unique<WorldEdit>(std::move(after), "building_remove"));
    }
    if (at->city == sim::MapCell::kNoCity || world.city(island, at->city) == nullptr) {
        return make_error(ErrorCode::NotFound, "no building there");  // terrain
    }
    const bool kontor = at->type->kind == assets::kind::kHq;
    sim::DemolishOrder order;
    order.player = cell.owner;
    order.island = island;
    order.from = at->origin;
    order.to = at->origin;
    if (sim::plan_demolish(world, buildings, order).empty()) {
        return make_error(ErrorCode::Unsupported, "the building cannot be taken away");
    }
    sim::World after = world;
    const sim::DemolishResult removed = sim::execute_demolish(after, buildings, order, nullptr);
    if (removed.removed == 0) {
        return make_error(ErrorCode::Unsupported, "the building cannot be taken away");
    }
    if (kontor) {
        // With the city gone, what was left of it (its piers, roads) fell to ruins: in the editor
        // the ground comes back there instead, and the piers of the city or right at the Kontor go too.
        sim::IslandMap& m = after.island(island).map;
        const sim::IslandMap& was = world.islands()[island].map;
        const auto ruin = [&](const sim::IslandMap& in, std::uint32_t x, std::uint32_t y) {
            const assets::BuildingType* b = buildings.by_sprite(in.top(x, y).sprite);
            return b != nullptr && (b->kind == assets::kind::kRuin || b->kind == assets::kind::kBeachRuin);
        };
        for (std::uint32_t y = 0; y < m.height(); ++y) {
            for (std::uint32_t x = 0; x < m.width(); ++x) {
                const sim::MapCell& top = m.top(x, y);
                const bool pier = [&] {
                    const assets::BuildingType* b = buildings.by_sprite(top.sprite);
                    const auto px = static_cast<std::int32_t>(x);
                    const auto py = static_cast<std::int32_t>(y);
                    const bool beside = px >= at->origin.x - 1 && py >= at->origin.y - 1 &&
                                        px <= at->origin.x + static_cast<std::int32_t>(at->width) &&
                                        py <= at->origin.y + static_cast<std::int32_t>(at->height);
                    return b != nullptr && b->kind == assets::kind::kPier && (beside || was.top(x, y).city == at->city);
                }();
                if (top.city != sim::MapCell::kNoCity && after.city(island, top.city) != nullptr) {
                    continue;
                }
                if ((ruin(m, x, y) && !ruin(was, x, y)) || pier) {
                    const sim::MapCell& ground = m.ground(x, y);
                    if (top.sprite != ground.sprite || top.rotation != ground.rotation) {
                        m.restore_ground(x, y);
                    }
                }
            }
        }
    }
    forget_fallen_towers(after, buildings, island);
    return std::unique_ptr<Operation>(std::make_unique<WorldEdit>(std::move(after), "building_remove"));
}

std::size_t forget_fallen_towers(sim::World& world, const assets::BuildingTable& buildings) {
    return std::erase_if(world.towers(), [&](const sim::Tower& t) { return fallen(world, buildings, t); });
}

}  // namespace o1602::editor
