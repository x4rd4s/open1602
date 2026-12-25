// SPDX-License-Identifier: GPL-3.0-or-later
#include "catchment_view.hpp"

#include "o1602/sim/construction.hpp"
#include "o1602/sim/logistics.hpp"
#include "o1602/sim/production.hpp"
#include "o1602/sim/ships.hpp"

namespace o1602::app {

namespace {

/// The building of `type` and `player` with its origin at (x, y) of `map`, if there is one: its
/// rotation.
[[nodiscard]] std::optional<std::uint8_t> origin_of(const sim::IslandMap& map, const assets::BuildingTable& buildings,
                                                    const assets::BuildingType& type, sim::PlayerId player,
                                                    std::uint32_t x, std::uint32_t y) {
    if (!map.contains(static_cast<std::int32_t>(x), static_cast<std::int32_t>(y))) {
        return std::nullopt;
    }
    const sim::MapCell& cell = map.top(x, y);
    if (cell.empty() || cell.owner != player) {
        return std::nullopt;
    }
    const sim::SubTile t = map.sub_tile(buildings, x, y);
    if (t.building == nullptr || t.building->id != type.id || t.origin_x != static_cast<std::int32_t>(x) ||
        t.origin_y != static_cast<std::int32_t>(y)) {
        return std::nullopt;
    }
    return cell.rotation;
}

}  // namespace

bool shows_catchment(const assets::BuildingType& type) noexcept {
    return type.radius > 0 && type.prod_kind != sim::prod::kHouse;
}

bool planned_further_kontor(const sim::World& world, const assets::BuildingTable& buildings, std::uint16_t island,
                            const assets::BuildingType& type, sim::TilePos at) {
    if (type.prod_kind != sim::prod::kKontor || island >= world.islands().size()) {
        return false;
    }
    const sim::IslandMap& map = world.islands()[island].map;
    if (!map.contains(at.x, at.y)) {
        return false;
    }
    const std::uint8_t city = map.top(static_cast<std::uint32_t>(at.x), static_cast<std::uint32_t>(at.y)).city;
    if (city == sim::MapCell::kNoCity) {
        return false;
    }
    // Over a Kontor of the city the order steps it up or down in place, at its origin.
    const auto there = sim::building_at(world, buildings, island, at);
    const sim::TilePos origin = there && there->type->prod_kind == sim::prod::kKontor ? there->origin : at;
    return sim::besides_first_kontor(world, buildings, island, city, origin);
}

std::optional<CatchmentCircles> catchment_circles(const sim::World& world, const assets::BuildingTable& buildings,
                                                  sim::PlayerId player, std::uint16_t island, std::uint16_t x,
                                                  std::uint16_t y, bool same_type) {
    if (island >= world.islands().size()) {
        return std::nullopt;
    }
    const sim::IslandMap& map = world.islands()[island].map;
    if (!map.contains(x, y)) {
        return std::nullopt;
    }
    const sim::MapCell& cell = map.top(x, y);
    const sim::SubTile t = map.sub_tile(buildings, x, y);
    if (player == sim::kNoPlayer) {
        player = cell.owner;  // a spectator: as the building's owner sees it
    }
    if (t.building == nullptr || cell.empty() || player == sim::kNoPlayer || cell.owner != player ||
        !shows_catchment(*t.building)) {
        return std::nullopt;
    }
    const assets::BuildingType& type = *t.building;
    CatchmentCircles out;
    out.type = &type;
    out.owner = player;
    // A further Kontor (Rules::more_kontors) holds no land: only its harbour, no circle.
    const auto put = [&](sim::TilePos origin, std::uint8_t rotation) {
        const std::uint8_t city =
            map.top(static_cast<std::uint32_t>(origin.x), static_cast<std::uint32_t>(origin.y)).city;
        if (!sim::further_kontor(world, buildings, island, city, origin)) {
            out.circles.push_back(sim::catchment_of(type, rotation, origin));
        }
        out.origins.push_back(origin);
    };
    put(sim::TilePos{x, y}, cell.rotation);
    if (!same_type) {
        return out;
    }
    const auto add = [&](std::uint32_t ox, std::uint32_t oy) {
        if (ox == x && oy == y) {
            return;  // the clicked one, already first
        }
        if (const auto rotation = origin_of(map, buildings, type, player, ox, oy)) {
            put(sim::TilePos{static_cast<std::int32_t>(ox), static_cast<std::int32_t>(oy)}, *rotation);
        }
    };
    if (world.production_index(island, x, y)) {
        // Production, public buildings, market places and Kontors are listed: no need to look at
        // every tile of the island.
        for (const sim::Production& p : world.productions()) {
            if (p.used && p.island == island) {
                add(p.x, p.y);
            }
        }
    } else {
        // Towers and the like: the island tile by tile.
        for (std::uint32_t oy = 0; oy < map.height(); ++oy) {
            for (std::uint32_t ox = 0; ox < map.width(); ++ox) {
                const sim::MapCell& c = map.top(ox, oy);
                if (!c.empty() && c.owner == player && buildings.by_sprite(c.sprite) == &type) {
                    add(ox, oy);
                }
            }
        }
    }
    return out;
}

std::vector<sim::Catchment> public_coverage(const sim::World& world, const assets::BuildingTable& buildings,
                                            sim::PlayerId player, std::uint16_t island,
                                            const assets::BuildingType& type, std::optional<sim::TilePos> moved_from) {
    std::vector<sim::Catchment> out;
    if (!shows_catchment(type) || type.prod_kind < sim::prod::kPublicFirst || type.prod_kind > sim::prod::kPublicLast ||
        player == sim::kNoPlayer || island >= world.islands().size()) {
        return out;
    }
    const sim::IslandMap& map = world.islands()[island].map;
    for (const sim::Production& p : world.productions()) {
        if (!p.used || p.island != island || moved_from == sim::TilePos{p.x, p.y}) {
            continue;
        }
        if (const auto rotation = origin_of(map, buildings, type, player, p.x, p.y)) {
            out.push_back(sim::catchment_of(type, *rotation, sim::TilePos{p.x, p.y}));
        }
    }
    return out;
}

std::vector<sim::TilePos> foreign_trade_kontors(const sim::World& world, const assets::BuildingTable& buildings,
                                                sim::PlayerId player, std::uint16_t island, std::uint16_t x,
                                                std::uint16_t y) {
    if (player == sim::kNoPlayer || island >= world.islands().size()) {
        return {};
    }
    const sim::IslandMap& map = world.islands()[island].map;
    if (!map.contains(x, y)) {
        return {};
    }
    const sim::MapCell& cell = map.top(x, y);
    if (cell.empty() || cell.owner == player || cell.owner == sim::kNoPlayer) {
        return {};
    }
    const sim::SubTile t = map.sub_tile(buildings, x, y);
    if (t.building == nullptr ||
        (t.building->prod_kind != sim::prod::kKontor && t.building->prod_kind != sim::prod::kMarket)) {
        return {};
    }
    const sim::City* city = world.city(island, cell.city);
    if (city == nullptr || !world.diplomacy().may_trade(player, city->owner)) {
        return {};
    }
    // Ships trade at the city's Kontors, also when its market place was clicked.
    return sim::city_kontors(world, buildings, *city);
}

}  // namespace o1602::app
