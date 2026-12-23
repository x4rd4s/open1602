// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/river_holes.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

#include "o1602/assets/game_data.hpp"
#include "o1602/render/seasons.hpp"

namespace o1602::render {

RiverSprites river_sprites(const assets::BuildingTable& buildings) {
    const assets::BuildingType* meadow = buildings.by_id(assets::id::kMeadow);
    if (meadow == nullptr) {
        return {};
    }
    return {building_sprite_ranges(buildings,
                                   [](const assets::BuildingType& b) {
                                       return b.kind == assets::kind::kRiver || b.kind == assets::kind::kRiverCorner;
                                   }),
            meadow->gfx};
}

bool RiverHolesSource::pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const {
    if (!m_base.pixels(i, rgba)) {
        return false;
    }
    if (std::none_of(m_sprites.rivers.begin(), m_sprites.rivers.end(),
                     [i](const auto& r) { return i >= r.first && i - r.first < r.second; })) {
        return true;
    }
    std::uint32_t uw = 0;
    std::uint32_t uh = 0;
    m_base.size(i, uw, uh);
    std::uint32_t mw = 0;
    std::uint32_t mh = 0;
    std::vector<std::uint8_t> meadow;
    if (m_sprites.meadow < count()) {
        m_base.size(m_sprites.meadow, mw, mh);
    }
    if (mw != uw || !m_base.pixels(m_sprites.meadow, meadow)) {
        return true;
    }
    const auto width = static_cast<std::int32_t>(uw);
    const auto height = static_cast<std::int32_t>(uh);
    const std::int32_t meadow_top = height - static_cast<std::int32_t>(mh);  // both stand on the same bottom row
    const auto at = [width](std::int32_t x, std::int32_t y) {
        return (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4;
    };
    const std::vector<std::uint8_t> original = rgba;
    for (std::int32_t y = std::max(meadow_top, 0); y < height; ++y) {
        for (std::int32_t x = 0; x < width; ++x) {
            if (meadow[at(x, y - meadow_top) + 3] == 0 || original[at(x, y) + 3] != 0) {
                continue;
            }
            for (std::int32_t d = 1; d < std::max(width, height); ++d) {
                const std::array<std::pair<std::int32_t, std::int32_t>, 4> beside{
                    {{x - d, y}, {x + d, y}, {x, y - d}, {x, y + d}}};
                const auto found = std::find_if(beside.begin(), beside.end(), [&](const auto& p) {
                    return p.first >= 0 && p.first < width && p.second >= 0 && p.second < height &&
                           original[at(p.first, p.second) + 3] != 0;
                });
                if (found != beside.end()) {
                    std::copy_n(original.begin() + static_cast<std::ptrdiff_t>(at(found->first, found->second)), 4,
                                rgba.begin() + static_cast<std::ptrdiff_t>(at(x, y)));
                    break;
                }
            }
        }
    }
    return true;
}

}  // namespace o1602::render
