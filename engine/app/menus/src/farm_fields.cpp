// SPDX-License-Identifier: GPL-3.0-or-later
#include "farm_fields.hpp"

#include <utility>

#include "o1602/sim/construction.hpp"
#include "o1602/sim/growth.hpp"
#include "o1602/ui/build_menu.hpp"

namespace o1602::app {

namespace {

/// The building of `player` at (x, y), nullptr if there is none.
const assets::BuildingType* own_building(const sim::World& world, const assets::BuildingTable& buildings,
                                         sim::PlayerId player, std::uint16_t island, std::int32_t x, std::int32_t y) {
    if (island >= world.islands().size() || !world.islands()[island].map.contains(x, y)) {
        return nullptr;
    }
    const sim::MapCell& cell =
        world.islands()[island].map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
    return cell.empty() || cell.owner != player ? nullptr : buildings.by_sprite(cell.sprite);
}

/// The field of the build menu that grows `raw`, nullptr if there is none.
const assets::BuildingType* field_of(const assets::BuildingTable& buildings, std::uint8_t raw) {
    if (raw == 0) {
        return nullptr;
    }
    for (const assets::BuildingType& field : buildings.types()) {
        const assets::BuildingType* ripe =
            field.prod_kind == sim::prod::kGrowing ? sim::ripe_record(buildings, field) : nullptr;
        if (ripe != nullptr && ripe->ware == raw && ui::build_menu().category_of(field.id) != nullptr) {
            return &field;
        }
    }
    return nullptr;
}

/// The field order of the farm at (x, y), nothing for another building.
std::optional<sim::BuildOrder> field_order(const sim::World& world, const assets::BuildingTable& buildings,
                                           sim::PlayerId player, std::uint16_t island, std::int32_t x, std::int32_t y,
                                           const assets::BuildingType& field) {
    return sim::plant_fields_order(world, buildings, player, island, {x, y}, field.id,
                                   static_cast<std::uint32_t>(world.time_ms()));
}

}  // namespace

std::vector<sim::Command> farm_orders(const sim::World& world, const assets::BuildingTable& buildings,
                                      sim::PlayerId player, std::uint16_t island, std::int32_t x, std::int32_t y) {
    std::vector<sim::Command> orders;
    const assets::BuildingType* farm = own_building(world, buildings, player, island, x, y);
    if (farm == nullptr) {
        return orders;
    }
    // A pasture has no field to plant: the trees and ruins of its catchment go, each as a click of the
    // player's demolishing it would.
    if (farm->raw_ware == sim::ware::kGrass) {
        for (const sim::TilePos& at : sim::pasture_clearing(world, buildings, player, island, {x, y})) {
            orders.emplace_back(sim::DemolishOrder{player, island, at, at});
        }
        return orders;
    }
    if (const assets::BuildingType* field = field_of(buildings, farm->raw_ware)) {
        if (auto order = field_order(world, buildings, player, island, x, y, *field); order && !order->items.empty()) {
            orders.emplace_back(std::move(*order));
        }
    }
    return orders;
}

std::optional<FarmWork> farm_work(const sim::World& world, const assets::BuildingTable& buildings, sim::PlayerId player,
                                  std::uint16_t island, std::int32_t x, std::int32_t y) {
    const assets::BuildingType* farm = own_building(world, buildings, player, island, x, y);
    if (farm == nullptr) {
        return std::nullopt;
    }
    FarmWork work;
    work.fells = farm->raw_ware == sim::ware::kGrass;
    work.trees = work.fells || farm->raw_ware == sim::ware::kTree;
    const assets::BuildingType* field = field_of(buildings, work.fells ? sim::ware::kTree : farm->raw_ware);
    if (field == nullptr) {
        return std::nullopt;
    }
    // A palm on a southern island, as the trees planted there.
    const assets::BuildingType* ripe =
        sim::ripe_record(buildings, *sim::palm_or_self(buildings, world.islands()[island], *field));
    if (ripe == nullptr) {
        ripe = sim::ripe_record(buildings, *field);  // field_of() found it
    }
    work.sprite = ripe->gfx;
    if (work.fells) {
        work.count = sim::pasture_clearing(world, buildings, player, island, {x, y}).size();
        return work;
    }
    const auto order = field_order(world, buildings, player, island, x, y, *field);
    if (!order) {
        return std::nullopt;
    }
    if (!order->items.empty()) {
        const sim::BuildPlan plan = sim::plan_build(world, buildings, *order);
        work.count = plan.placed;
        work.cost = plan.bill.money;
        work.short_of_gold = plan.placed == 0 && plan.shown.money > 0;
    }
    return work;
}

}  // namespace o1602::app
