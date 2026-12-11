// SPDX-License-Identifier: GPL-3.0-or-later
//
// The windows of the buildings' pictures (Open1602): small panes of glass, near black or (on a
// sunlit side) clear blue, set in a wall, found in the sprites themselves when the graphics are
// loaded, so that at night only the windows light up (DisplaySettings::day_night).
#pragma once

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "o1602/assets/building_table.hpp"

namespace o1602::render {

/// What a window looks like in a sprite of one zoom level.
struct WindowRules {
    float max_dark_value = 0.075F;      ///< the glass: near black (HSV value, 0 .. 1), any hue
    float max_dark_blue_value = 0.11F;  ///< or a little lighter if bluish
    float min_wall_contrast = 0.05F;    ///< the wall around dark glass: brighter by at least this much
    float min_wall_share = 0.75F;       ///< and most of the pixels around it are wall, not more glass or shadow
    std::uint32_t min_area = 4;         ///< pixels of one pane
    std::uint32_t max_area = 40;
    std::uint32_t min_side = 2;   ///< its width and height at least
    std::uint32_t max_side = 12;  ///< and at most
    float min_fill = 0.6F;        ///< share of its bounding box it fills: a pane, not scattered specks

    /// The rules for zoom level `zoom` (0: the largest pictures, 1: half, 2: a quarter).
    [[nodiscard]] static WindowRules for_zoom(std::uint32_t zoom) noexcept;
};

/// The window panes of an RGBA sprite (`width` x `height`, alpha 0 or 255): for each pixel the
/// number of its pane, 1 .. count in reading order, or 0. A pane may touch the sprite's edge (big
/// buildings are cut into one sprite per tile), but not a transparent pixel (an outline or a gap).
[[nodiscard]] std::vector<std::uint16_t> find_windows(std::span<const std::uint8_t> rgba, std::uint32_t width,
                                                      std::uint32_t height, const WindowRules& rules,
                                                      std::uint16_t& count);

/// The sprites of the buildings whose windows are lit at night (lit_at_night), in ranges (first
/// sprite, count) like nature_sprites.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> lit_sprites(const assets::BuildingTable& buildings);

}  // namespace o1602::render
