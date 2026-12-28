// SPDX-License-Identifier: GPL-3.0-or-later
//
// The picture of the button that plants a farm's fields: a tile of the map as a piece of turf with
// a shadow, in the style of the market cart's button beside it.
#pragma once

#include <cstdint>
#include <span>

#include "o1602/assets/building_looks.hpp"
#include "o1602/assets/game_directory.hpp"
#include "o1602/assets/package_graphics.hpp"
#include "o1602/assets/palette.hpp"
#include "o1602/render/package_sprites.hpp"

namespace o1602::render {

/// Size of field_button().
inline constexpr std::uint32_t kFieldButtonWidth = 74;
inline constexpr std::uint32_t kFieldButtonHeight = 74;

/// Sprite `sprite` of the terrain at the largest zoom level, as the map draws it: STADTFLD.BSH, the
/// packages' images and the original's buildings they draw anew. Reads the sprite from its file each time.
[[nodiscard]] IconPixels terrain_picture(const assets::GameDirectory& game, const assets::Palette& palette,
                                         std::span<const assets::PackageImage> images,
                                         std::span<const assets::SpriteRedirect> redirects, std::uint32_t sprite);

/// `tile` (one tile of the map, 64 pixels wide at its foot) on a piece of turf; `pressed`: with a
/// bright outline, as the original's buttons held down. What is larger than the button is cut off.
[[nodiscard]] IconPixels field_button(const IconPixels& tile, bool pressed);

}  // namespace o1602::render
