// SPDX-License-Identifier: GPL-3.0-or-later
//
// The windows of the buildings' pictures (Open1602): small panes of glass, near black or (on a
// sunlit side) clear blue, set in a wall, found in the sprites themselves when the graphics are
// loaded, so that at night only the windows light up (DisplaySettings::day_night).
#pragma once

#include <atomic>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/render/drawn_windows.hpp"
#include "o1602/render/island_renderer.hpp"
#include "o1602/render/seasons.hpp"
#include "o1602/render/sprite_atlas.hpp"
#include "o1602/render/sprite_source.hpp"

namespace o1602::render {

/// What a window looks like in a sprite of the largest zoom level (the smaller ones take its
/// windows, WindowLightSource).
struct WindowRules {
    float max_dark_value = 0.075F;      ///< the glass: near black (HSV value, 0 .. 1), any hue
    float max_dark_blue_value = 0.11F;  ///< or a little lighter if bluish
    float min_wall_contrast = 0.05F;    ///< the wall around dark glass: brighter by at least this much
    float min_wall_share = 0.75F;       ///< and most of the pixels around it are wall, not more glass or shadow
    float max_black_value = 0.035F;     ///< the black core of dark glass (HSV value)
    float max_bar_value = 0.25F;        ///< a dark bar down the middle of a black pane, part of it
    std::uint32_t min_black = 4;        ///< dark glass has this many core pixels: slate gaps are dark grey-blue
    /// Dark glass of up to max_gap_area pixels with less wall around it than this share is mostly black
    /// core (min_black_share): the dark gaps at the edges of roofs and gables are partly grey. Larger
    /// glass needs less of it (min_large_black_share): a window half in the shade, but no shaded roof.
    float full_wall_share = 0.96F;
    float min_black_share = 0.8F;
    float min_large_black_share = 0.4F;
    std::uint32_t max_gap_area = 12;
    std::uint32_t min_area = 4;       ///< pixels of one pane
    std::uint32_t min_dark_area = 6;  ///< of dark glass: a chimney's mouth is smaller
    std::uint32_t max_area = 48;
    /// Glass of more than large_area pixels is at most this many times as high as wide: else a doorway.
    std::uint32_t large_area = 40;
    float max_large_height = 2.3F;
    std::uint32_t min_side = 2;   ///< its width and height at least
    std::uint32_t max_side = 12;  ///< and at most
    /// A pane stands upright, at least this high and as high as wide: flat dark gaps lie in roofs,
    /// chimneys, stalls and paving.
    std::uint32_t min_height = 3;
    float min_fill = 0.6F;  ///< share of its bounding box it fills: a pane, not scattered specks
    /// Opaque pixels above the pane in each of its columns at least: a window has its wall and roof
    /// above it, a chimney's mouth only the sky.
    std::uint32_t min_cover = 3;
    /// Whether clear blue counts as sunlit glass. Not on buildings whose blue is banners, awnings
    /// and roofs (dark_glass_sprites).
    bool blue_glass = true;
    /// Rows of the sprite below sunlit glass at least: blue paving in front of a wall is none.
    std::uint32_t min_blue_below = 12;
};

/// The window panes of an RGBA sprite (`width` x `height`, alpha 0 or 255): for each pixel the
/// number of its pane, 1 .. count, or 0: in reading order, last the dark panes set in blue walls. A pane may touch the
/// sprite's edge (big buildings are cut into one sprite per tile), but not a transparent pixel (an outline or a gap).
[[nodiscard]] std::vector<std::uint16_t> find_windows(std::span<const std::uint8_t> rgba, std::uint32_t width,
                                                      std::uint32_t height, const WindowRules& rules,
                                                      std::uint16_t& count);

/// The sprites of the buildings whose windows are lit at night (lit_at_night), in ranges (first
/// sprite, count) like nature_sprites.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> lit_sprites(const assets::BuildingTable& buildings);

/// The lit sprites whose blue is no glass (WindowRules::blue_glass): the markets' awnings, the
/// towers' banners and roofs and the workshops' painted walls. They take dark_glass_rules.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> dark_glass_sprites(
    const assets::BuildingTable& buildings);

/// Per sprite, the sprite of the same tile in the resting picture.
using RestFrames = std::unordered_map<std::uint32_t, std::uint32_t>;

/// The working pictures of the lit buildings that paint their windows lit while they work (the
/// workshops), each to its resting picture (WindowLightSource's `painted`).
[[nodiscard]] RestFrames painted_light_sprites(const assets::BuildingTable& buildings);

/// A building's picture in one rotation with its windows drawn by hand (drawn_windows).
struct DrawnWindowPicture {
    std::vector<TileSprite> sprites;
    std::span<const DrawnWindow> windows;
};

/// A lit building's sprites: `count` from `first` on, `tiles` for each view (rotation and frame).
struct LitBuilding {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
    std::uint32_t tiles = 1;
    std::vector<DrawnWindowPicture> drawn{};  ///< its pictures; empty: find_windows finds its windows
};

/// The buildings whose windows are lit at night (WindowLightSource's `buildings`).
[[nodiscard]] std::vector<LitBuilding> lit_buildings(const assets::BuildingTable& buildings);

/// The rules for the dark glass sprites: no blue glass, and the many dark gaps at the edges of
/// their roofs and gables (the workshops') are no windows, whatever their size.
[[nodiscard]] WindowRules dark_glass_rules(WindowRules rules) noexcept;

/// Where the lit windows of a terrain sprite lie in the atlas: the first of its kWindowVariants
/// pictures and their place relative to the sprite (x from its left, y from its bottom, both
/// to the bottom left of the pictures).
struct WindowLight {
    std::uint32_t first = 0;
    std::int32_t dx = 0;
    std::int32_t dy = 0;
    /// Painted lit or glowing in a picture of the sprite's animation (a workshop's): lit from dusk
    /// to dawn.
    bool always = false;
    /// To the place that chooses the picture and the hour: the back tile of a building whose windows
    /// are drawn by hand, so that a window cut by the edge of two sprites is lit as one.
    std::int32_t place_x = 0;
    std::int32_t place_y = 0;
};
using WindowLightTable = std::unordered_map<std::uint32_t, WindowLight>;

/// How many pictures of each sprite's lit windows there are: from a few to most panes lit, so
/// that neighbouring houses differ.
inline constexpr std::uint32_t kWindowVariants = 3;

/// The lit windows of the lit buildings' sprites (lit_sprites) as pictures of their own, cut to
/// the box around the panes: warm light in the lit panes and a soft glow on the wall around
/// them, the rest transparent. Sprites without panes have none. Reads every lit sprite of
/// `terrain` once, when made.
///
/// The panes are found in `large`, the same sprites `scale` (2 or 4) times as large, if given: so
/// every zoom level lights the same windows, also where the smaller pictures blur them away.
/// The sprites in `painted` (painted_light_sprites) and their resting picture all light the same
/// panes, so that the windows do not flicker with the animation: those of the resting picture that
/// any of them paints lit, if any, all of them and all night (WindowLight::always). Each also lights
/// what it paints warm and bright outside the panes, like an open forge.
/// Those of `buildings` that show few windows light a larger share of them; those with windows drawn
/// by hand (LitBuilding::drawn) light these.
class WindowLightSource final : public SpriteSource {
public:
    using Ranges = std::vector<std::pair<std::uint32_t, std::uint32_t>>;
    WindowLightSource(const SpriteSource& terrain, const Ranges& lit, const Ranges& dark_glass,
                      const WindowRules& rules, const SpriteSource* large = nullptr, std::uint32_t scale = 1,
                      const RestFrames& painted = {}, std::span<const LitBuilding> buildings = {},
                      const std::atomic<bool>* cancel = nullptr);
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
        std::uint32_t picture = 0;  ///< its resting picture (`painted`), else the sprite itself
        std::uint32_t x = 0;        ///< in the sprite, from its top left, one pixel around the panes
        std::uint32_t y = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t sprite_height = 0;
        /// Per pixel of the box: 0 transparent, 1 opaque, 2 + n pane n.
        std::vector<std::uint16_t> cells;
        /// Per pixel of the box the light (r, g, b) of a lit pane there, less what blue glass shows of
        /// itself at night: the light is added to the map and would turn white on it. Empty: no blue glass.
        std::vector<std::uint8_t> light;
        std::int32_t place_x = 0;  ///< WindowLight::place_x, place_y
        std::int32_t place_y = 0;
        bool few = false;        ///< of a building with few windows
        bool drawn = false;      ///< the windows are drawn by hand (LitBuilding::drawn)
        bool painted = false;    ///< the panes are painted lit (`painted`): all of them shine
        std::uint16_t glow = 0;  ///< the cell of what glows at work (`painted`), always lit; 0 none
    };
    std::vector<Box> m_boxes;
    std::uint32_t m_halo = 0;  ///< pixels of the glow around a lit pane at this zoom level
};

/// The soft light fire casts around it at night, one picture for a zoom level: warm, fading from
/// its middle, wider than high as it falls on the ground.
class FireGlowSource final : public SpriteSource {
public:
    explicit FireGlowSource(Zoom zoom) noexcept : m_width(static_cast<std::uint32_t>(tile_width(zoom)) * 4) {}
    [[nodiscard]] std::uint32_t count() const override { return 1; }
    void size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const override;
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override;

private:
    std::uint32_t m_width;
};

/// The map's commands drawn for the night's light at strength `glow` (night_glow) under the hour's
/// `light` (day_light): the lit windows of a lit building's sprite, in one of its pictures chosen by
/// its place, and the self-lit sprites (DrawCommand::self_lit) with what the night took from them,
/// fire (self_lit 255) over the picture `fire_glow` (FireGlowSource), flickering with its frames,
/// each after the black shapes of the sprites drawn before it that hide light drawn earlier (the
/// canvas is black, so other shapes change nothing). `zoom`: the map's zoom level, so a building
/// keeps its lit windows when zooming. The windows light up one after another as `glow` rises in
/// the evening and go out so in the morning; at full night all are lit. Figure shadows and
/// overlays cast none. Nothing at `glow` 0.
void window_light_commands(std::span<const DrawCommand> map, const WindowLightTable& table,
                           std::optional<std::uint32_t> fire_glow, const SpriteAtlas& atlas, assets::Rgba light,
                           std::uint8_t glow, Zoom zoom, std::vector<DrawCommand>& out);

/// How brightly the lit windows shine at `glow`: soon at full strength, since few are lit yet.
[[nodiscard]] constexpr std::uint8_t window_light_strength(std::uint8_t glow) noexcept {
    return static_cast<std::uint8_t>(glow >= 128 ? 255 : glow * 2);
}

}  // namespace o1602::render
