// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/docked_mouths.hpp"

#include <cstddef>
#include <cstdlib>

#include "o1602/assets/game_data.hpp"
#include "o1602/render/seasons.hpp"

namespace o1602::render {

std::vector<std::pair<std::uint32_t, std::uint32_t>> mouth_sprites(const assets::BuildingTable& buildings) {
    return building_sprite_ranges(buildings,
                                  [](const assets::BuildingType& b) { return b.kind == assets::kind::kBeachMouth; });
}

DockedMouthSource::DockedMouthSource(const SpriteSource& terrain,
                                     const std::vector<std::pair<std::uint32_t, std::uint32_t>>& mouths,
                                     std::uint32_t dock)
    : m_terrain(terrain), m_dock(dock) {
    for (const auto& [first, n] : mouths) {
        for (std::uint32_t k = 0; k < n && std::uint64_t{first} + k < terrain.count(); ++k) {
            m_mouths.push_back({first + k, k % 4});  // four rotations per frame
        }
    }
}

void DockedMouthSource::size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const {
    width = 0;
    height = 0;
    if (i < count()) {
        m_terrain.size(m_mouths[i].sprite, width, height);
    }
}

bool DockedMouthSource::pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const {
    if (i >= count() || !m_terrain.pixels(m_mouths[i].sprite, rgba)) {
        return false;
    }
    std::uint32_t uw = 0;
    std::uint32_t uh = 0;
    size(i, uw, uh);
    std::uint32_t dw = 0;
    std::uint32_t dh = 0;
    std::vector<std::uint8_t> dock;
    if (m_dock < m_terrain.count()) {
        m_terrain.size(m_dock, dw, dh);
    }
    if (dw != uw || !m_terrain.pixels(m_dock, dock)) {
        return true;  // a package's picture of another size: the mouth stays as it is
    }
    const auto width = static_cast<std::int32_t>(uw);
    const auto height = static_cast<std::int32_t>(uh);
    const auto dock_height = static_cast<std::int32_t>(dh);
    const std::uint32_t rotation = m_mouths[i].rotation;
    // From behind (the sea up on the screen) the dock's side towards the mouth is the land's: only
    // the dock's top is cleared, the river bank before it stays.
    const bool from_behind = rotation == 1 || rotation == 2;
    // The dock's place: half a tile to the side and a quarter up from the mouth's.
    const std::int32_t dx = beach_behind_left(rotation) ? width / 2 : -width / 2;
    const std::int32_t dy = width / 4;
    for (std::int32_t y = 0; y < height; ++y) {
        for (std::int32_t x = 0; x < width; ++x) {
            const std::int32_t px = x + dx;
            const std::int32_t py = dock_height - (height - y - dy);
            if (px < 0 || px >= width || py < 0 || py >= dock_height) {
                continue;
            }
            // The top is the diamond of a tile from the dock's first row down.
            const bool top = std::abs(2 * px + 1 - width) + 2 * std::abs(2 * py + 1 - width / 2) <= width;
            const auto at = [width](std::int32_t ax, std::int32_t ay) {
                return (static_cast<std::size_t>(ay) * static_cast<std::size_t>(width) + static_cast<std::size_t>(ax)) *
                           4 +
                       3;
            };
            if (dock[at(px, py)] != 0 && (top || !from_behind)) {
                rgba[at(x, y)] = 0;
            }
        }
    }
    return true;
}

void DockedMouthSource::add_to(DockedMouthTable& table, std::uint32_t terrain_base, std::uint32_t base) const {
    for (std::uint32_t i = 0; i < count(); ++i) {
        table.emplace(terrain_base + m_mouths[i].sprite, base + i);
    }
}

}  // namespace o1602::render
