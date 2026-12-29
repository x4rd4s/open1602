// SPDX-License-Identifier: GPL-3.0-or-later
#include "fertility_view.hpp"

#include <algorithm>
#include <cmath>

#include "o1602/sim/construction.hpp"
#include "o1602/sim/growth.hpp"

namespace o1602::app {

namespace {

[[nodiscard]] bool checked_crop(std::uint8_t ware) noexcept {
    return ware >= assets::ware::kCornField && ware <= assets::ware::kCocoaField;
}

/// Whether `player` holds any tile of the island.
[[nodiscard]] bool holds_land(const sim::IslandMap& map, sim::PlayerId player) noexcept {
    for (std::uint32_t y = 0; y < map.height(); ++y) {
        for (std::uint32_t x = 0; x < map.width(); ++x) {
            const sim::MapCell& cell = map.top(x, y);
            if (!cell.empty() && cell.owner == player) {
                return true;
            }
        }
    }
    return false;
}

/// The part of an island's tiles in `drawn`: first to before last.
struct TileSpan {
    std::uint32_t x0 = 0;
    std::uint32_t y0 = 0;
    std::uint32_t x1 = 0;
    std::uint32_t y1 = 0;
};

[[nodiscard]] TileSpan tiles_in(const sim::WorldIsland& isl, const render::TileBox& drawn) noexcept {
    const auto clip = [](double at, std::uint32_t island, std::uint32_t size) {
        return static_cast<std::uint32_t>(std::clamp(at - island, 0.0, static_cast<double>(size)));
    };
    return {clip(std::floor(drawn.x0), isl.x, isl.map.width()), clip(std::floor(drawn.y0), isl.y, isl.map.height()),
            clip(std::ceil(drawn.x1) + 1.0, isl.x, isl.map.width()),
            clip(std::ceil(drawn.y1) + 1.0, isl.y, isl.map.height())};
}

}  // namespace

std::uint8_t fertility_crop(const assets::BuildingTable& buildings, const assets::BuildingType& type) {
    const std::uint8_t own = sim::crop_ware(buildings, type);
    if (checked_crop(own)) {
        return own;
    }
    return own == 0 && type.radius > 0 && checked_crop(type.raw_ware) ? type.raw_ware : std::uint8_t{0};
}

void fertility_marks(const sim::World& world, const assets::BuildingTable& buildings, sim::PlayerId player,
                     std::uint16_t island, std::uint8_t crop, std::vector<render::TileMark>& out, bool everyone,
                     const render::TileBox& drawn) {
    if (island >= world.islands().size() || !checked_crop(crop)) {
        return;
    }
    const sim::WorldIsland& isl = world.islands()[island];
    const sim::IslandMap& map = isl.map;
    // What grows where is learnt only by exploring the island with a ship, or by settling on it.
    if (!everyone && !isl.explored_by(player) && !holds_land(map, player)) {
        return;
    }
    const TileSpan span = tiles_in(isl, drawn);
    for (std::uint32_t y = span.y0; y < span.y1; ++y) {
        for (std::uint32_t x = span.x0; x < span.x1; ++x) {
            const sim::MapCell& cell = map.top(x, y);
            if (cell.empty() || (!everyone && cell.owner != player && cell.owner != sim::kNoPlayer)) {
                continue;
            }
            const assets::BuildingType* b = buildings.by_sprite(cell.sprite);
            if (b == nullptr) {
                continue;
            }
            const bool field =
                checked_crop(sim::crop_ware(buildings, *b)) || sim::ripe_of_withered(buildings, *b) != nullptr;
            if (b->kind != assets::kind::kGround && !field) {
                continue;
            }
            const auto tx = static_cast<std::int32_t>(x);
            const auto ty = static_cast<std::int32_t>(y);
            out.push_back(render::TileMark{
                island, static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y),
                sim::tile_fertile_at(world, buildings, island, crop, tx, ty, 0) ? kFertileTint : kInfertileTint});
        }
    }
}

assets::Rgba ground_tint(std::uint32_t edge) noexcept {
    // 100 % green, 75 % yellow-green, 50 % yellow, 40 % orange, 25 % and below red.
    if (edge >= 128) {
        return kFertileTint;
    }
    if (edge >= 96) {
        return assets::Rgba{150, 210, 40, 110};
    }
    if (edge >= 64) {
        return assets::Rgba{235, 210, 40, 110};
    }
    if (edge >= 48) {
        return assets::Rgba{235, 130, 30, 110};
    }
    return kInfertileTint;
}

void ground_marks(const sim::World& world, const assets::BuildingTable& buildings, std::uint16_t island,
                  std::vector<render::TileMark>& out, const render::TileBox& drawn) {
    if (island >= world.islands().size()) {
        return;
    }
    const sim::IslandMap& map = world.islands()[island].map;
    const TileSpan span = tiles_in(world.islands()[island], drawn);
    for (std::uint32_t y = span.y0; y < span.y1; ++y) {
        for (std::uint32_t x = span.x0; x < span.x1; ++x) {
            const sim::MapCell& ground = map.ground(x, y);
            const assets::BuildingType* g = ground.empty() ? nullptr : buildings.by_sprite(ground.sprite);
            if (g == nullptr || g->kind != assets::kind::kGround) {
                continue;
            }
            out.push_back(render::TileMark{island, static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y),
                                           ground_tint(world.fertile_fields() ? 128 : g->edge_growth)});
        }
    }
}

}  // namespace o1602::app
