// SPDX-License-Identifier: GPL-3.0-or-later
//
// The windows of the buildings' pictures (Open1602): small panes of glass, near black or (on a
// sunlit side) clear blue, set in a wall, found in the sprites themselves when the graphics are
// loaded, so that at night only the windows light up (DisplaySettings::day_night).
#pragma once

#include <cstdint>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/render/island_renderer.hpp"
#include "o1602/render/sprite_source.hpp"

namespace o1602::render {

/// What a window looks like in a sprite of one zoom level.
struct WindowRules {
    float max_dark_value = 0.075F;      ///< the glass: near black (HSV value, 0 .. 1), any hue
    float max_dark_blue_value = 0.11F;  ///< or a little lighter if bluish
    float min_wall_contrast = 0.05F;    ///< the wall around dark glass: brighter by at least this much
    float min_wall_share = 0.75F;       ///< and most of the pixels around it are wall, not more glass or shadow
    float max_black_value = 0.035F;     ///< the black core of dark glass (HSV value)
    std::uint32_t min_black = 4;        ///< dark glass has this many core pixels: slate gaps are dark grey-blue
    std::uint32_t min_area = 4;         ///< pixels of one pane
    std::uint32_t max_area = 40;
    std::uint32_t min_side = 2;   ///< its width and height at least
    std::uint32_t max_side = 12;  ///< and at most
    float min_fill = 0.6F;        ///< share of its bounding box it fills: a pane, not scattered specks
    /// Opaque pixels above the pane in each of its columns at least: a window has its wall and roof
    /// above it, a chimney's mouth only the sky.
    std::uint32_t min_cover = 3;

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

/// Where the lit windows of a terrain sprite lie in the atlas: the first of its kWindowVariants
/// pictures and their place relative to the sprite (x from its left, y from its bottom, both
/// to the bottom left of the pictures).
struct WindowLight {
    std::uint32_t first = 0;
    std::int32_t dx = 0;
    std::int32_t dy = 0;
};
using WindowLightTable = std::unordered_map<std::uint32_t, WindowLight>;

/// How many pictures of each sprite's lit windows there are: from a few to most panes lit, so
/// that neighbouring houses differ.
inline constexpr std::uint32_t kWindowVariants = 3;

/// The lit windows of the lit buildings' sprites (lit_sprites) as pictures of their own, cut to
/// the box around the panes: warm light in the lit panes and a faint glow on the wall right
/// beside them, the rest transparent. Sprites without panes have none. Reads every lit sprite of
/// `terrain` once, when made.
class WindowLightSource final : public SpriteSource {
public:
    WindowLightSource(const SpriteSource& terrain, const std::vector<std::pair<std::uint32_t, std::uint32_t>>& lit,
                      const WindowRules& rules);
    [[nodiscard]] std::uint32_t count() const override {
        return static_cast<std::uint32_t>(m_boxes.size()) * kWindowVariants;
    }
    void size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const override;
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override;
    /// The table with `first` counted from this source's first picture at `base`.
    [[nodiscard]] WindowLightTable table(std::uint32_t base) const;

private:
    struct Box {
        std::uint32_t sprite = 0;
        std::uint32_t x = 0;  ///< in the sprite, from its top left, one pixel around the panes
        std::uint32_t y = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t sprite_height = 0;
        /// Per pixel of the box: 0 transparent, 1 opaque, 2 + n pane n.
        std::vector<std::uint16_t> cells;
    };
    std::vector<Box> m_boxes;
};

/// The map's commands drawn for the night's light at strength `glow` (night_glow): every sprite
/// as a black shape (it hides the light behind it), then the lit windows of a lit building's
/// sprite over it, in one of its pictures chosen by its place. The windows light up one after
/// another as `glow` rises in the evening and go out so in the morning; at full night all are lit.
/// Figure shadows and overlays cast none.
void window_light_commands(std::span<const DrawCommand> map, const WindowLightTable& table, std::uint8_t glow,
                           std::vector<DrawCommand>& out);

/// How brightly the lit windows shine at `glow`: soon at full strength, since few are lit yet.
[[nodiscard]] constexpr std::uint8_t window_light_strength(std::uint8_t glow) noexcept {
    return static_cast<std::uint8_t>(glow >= 128 ? 255 : glow * 2);
}

}  // namespace o1602::render
