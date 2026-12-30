// SPDX-License-Identifier: GPL-3.0-or-later
//
// Seasons over the map (Open1602, off by default; DisplaySettings::seasons): the greens of the
// terrain sheet fresher in spring, a little muted in autumn with a few trees turned, and under snow in winter with snow
// on the roofs too, the water grey in winter; summer is the original's look. Taken from the game time alone, so every
// player of a multiplayer game sees the same season and nothing in the simulation changes. A zoom level's atlas is made
// in the colours of one season (GraphicsOptions::season) with the same layout as in summer; at the change of season the
// next one is made in the background and takes its place, softly over the last one's pictures
// (season_fade.hpp).
#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/palette.hpp"
#include "o1602/render/drawn_snow.hpp"
#include "o1602/render/island_renderer.hpp"
#include "o1602/render/sprite_source.hpp"

namespace o1602::render {

enum class Season : std::uint8_t { Spring, Summer, Autumn, Winter };

/// Game time of one season; a game starts in spring.
inline constexpr std::uint64_t kSeasonLengthMs = 30ULL * 60 * 1000;

[[nodiscard]] Season season_at(std::uint64_t game_time_ms) noexcept;

/// Whether it is the dry season on the tropical islands of the southern half of the map (tropical):
/// in winter and spring; in summer and autumn it is the rainy season.
[[nodiscard]] constexpr bool dry_season(Season season) noexcept {
    return season == Season::Winter || season == Season::Spring;
}

/// A day of the calendar the seasons follow: spring is March to May, summer June to August, autumn
/// September to November and winter December to February (no leap years); a game starts on 1 March.
struct CalendarDay {
    std::uint8_t month = 3;  ///< 1 (January) .. 12
    std::uint8_t day = 1;    ///< 1 .. 31
};

/// The day at `game_time_ms`: a season's days are spread evenly over its game time, so a new
/// season begins on the first of its first month.
[[nodiscard]] CalendarDay calendar_day(std::uint64_t game_time_ms) noexcept;

/// A colour of the original's summer in `season`: greens and blues change, everything else stays
/// (roofs, walls, roads, rock and sand keep their colours).
[[nodiscard]] assets::Rgba season_colour(assets::Rgba colour, Season season) noexcept;

/// A colour of the original's summer in the tropics' dry season: greens turn towards straw,
/// everything else stays.
[[nodiscard]] assets::Rgba dry_colour(assets::Rgba colour) noexcept;

/// A smooth noise 0 .. 1 at (u, v), in cells of the grid (bilinear between its corners), repeating
/// every `period` cells in both directions.
[[nodiscard]] float grid_noise(float u, float v, std::int64_t period, std::uint32_t seed) noexcept;

/// The sprites of the buildings `pick` takes, in ranges (first sprite, count); a sprite that any
/// other building has as well is left out (a building on a field's sprite is no field), but with
/// `shared`.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> building_sprite_ranges(
    const assets::BuildingTable& buildings, const std::function<bool(const assets::BuildingType&)>& pick,
    bool shared = false);

/// The sprites of the terrain sheet that are nature, in ranges (first sprite, count): ground,
/// forest, fields, slopes, rivers, the coast and the sea. Snow covers them wholly; on the others
/// (buildings, roads, walls) only patches of the ground's own grass colours change.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> nature_sprites(
    const assets::BuildingTable& buildings);

/// The forest's sprites, in ranges like nature_sprites: in winter their branches show through.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> forest_sprites(
    const assets::BuildingTable& buildings);

/// The fields' and pastures' sprites, in ranges like nature_sprites: they stay green in the tropics'
/// dry season, or they would look withered by a drought.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> field_sprites(
    const assets::BuildingTable& buildings);

/// The plain ground's sprites (meadows), in ranges like nature_sprites: their greens are the
/// grass colours that change on buildings and roads as well.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> ground_sprites(
    const assets::BuildingTable& buildings);

/// The colour a tree's leaves turn in autumn: most trees stay green.
enum class LeafTone : std::uint8_t { Green, Golden, Red, Brown, Yellow };

/// The leaf tone of each sprite of the terrain sheet in autumn (LeafTone, 0: green): a few of the
/// northern forest's broadleaf kinds turn, in all their stages of growth; conifers, the bare tree
/// and the palms stay. A forest tile's kind is chosen at random, so the turned trees lie scattered.
[[nodiscard]] std::vector<std::uint8_t> autumn_tree_tones(const assets::BuildingTable& buildings);

/// The open sea's sprites, in ranges like nature_sprites.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> sea_sprites(const assets::BuildingTable& buildings);

/// The docks' (piers') sprites, in ranges like nature_sprites.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> dock_sprites(const assets::BuildingTable& buildings);

/// The roads' and squares' sprites, in ranges like nature_sprites: flat, so no snow on roofs (their
/// kerbs share the colours of slate), only their verges' grass turns white.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> road_sprites(const assets::BuildingTable& buildings);

/// The walls', palisades', gates', towers' and bridges' sprites, in ranges like nature_sprites: the
/// faces of their stakes and planks share the colours of shingles, so snow lies only on their tops. The
/// ruins' too, which have no roofs left.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> wall_sprites(const assets::BuildingTable& buildings);

/// A sprite of a building of several tiles and the tile it lies on, counted from the building's
/// back corner as the map lays the building out in the rotation of the sprite's picture.
struct TileSprite {
    std::uint32_t sprite = 0;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint32_t frame = 0;  ///< of the building's animation
};

/// A building's picture in one rotation: its tiles' sprites in all frames of its animation. Its snow
/// is laid on the whole picture at once (SeasonSource), so it does not end at the edges of the
/// tiles' sprites and lies alike in every frame.
struct BuildingPicture {
    std::vector<TileSprite> sprites;
    std::span<const SnowShape> snow{};  ///< drawn by hand (drawn_snow); empty: found in the picture (snow_on_roofs)
    /// What moves stays within the drawn Bare shapes (each frame's own ones: SnowShape::frames): all else only
    /// flickers, and its snow is the same in every frame.
    bool steady = false;
};

/// The pictures of the buildings of several tiles and of those with snow drawn by hand.
[[nodiscard]] std::vector<BuildingPicture> building_pictures(const assets::BuildingTable& buildings);

/// Snow on the roofs of a building's RGBA sprite (`width` x `height`, alpha 0 or 255) of zoom level
/// `zoom` (0: the largest pictures), for winter: found in the sprite itself, as the windows are.
/// Red tiles anywhere in a large patch are a roof and lie wholly under snow. Slate, blue roofs and
/// shingles share their colours with shaded walls and stone: snow lies on them from where they
/// meet the open sky down over the roof's colour (the colour around each pixel) as far as it goes
/// on smoothly, to a depth below the sky (only the tops of wood: palisades and walls of planks
/// share its colour), thinning there, so a wall below a roof or a gable keeps its colour. They
/// start only where the sky's edge runs flat (a ridge, an eave): under a steep one (a gable's) lies
/// a thin cap only, so the wall of a gable stays bare. Its
/// edges are soft. The ground at the sprite's foot (a building's plate, a road) is left to the
/// grass's snow: the bottom rows of the sprite, or the pixels `foot` marks (one byte each, not 0:
/// the foot) for a picture made of several sprites. Where red tiles or green copper (bare, as ever)
/// make up a fair share of the building they are its roofs, and the other colours stay bare as its
/// walls and columns. With `tops_only` (wall_sprites) wood, slate and blue take snow only on their
/// very tops.
void snow_on_roofs(std::span<std::uint8_t> rgba, std::uint32_t width, std::uint32_t height, std::uint32_t zoom,
                   bool tops_only = false, std::span<const std::uint8_t> foot = {});

/// The sprites of a source in the colours of a season; `nature` marks the nature sprites
/// (nature_sprites), `ground` the plain ground's (ground_sprites) and `forest` the forest's
/// (forest_sprites), one flag per sprite
/// (missing ones count as none). Reads the ground's sprites once, for their grass colours. In
/// winter the other sprites get snow on their roofs (snow_on_roofs) for zoom level `zoom`, but
/// not those of `bare`: the docks (dock_sprites; theirs is in pictures of their own,
/// DockSnowSource) and the roads (road_sprites); the walls (`walls`, wall_sprites) only on top. The
/// sprites of a building's picture (`pictures`, building_pictures) get theirs together. Safe
/// to read from several threads at once.
class SeasonSource final : public SpriteSource {
public:
    SeasonSource(const SpriteSource& source, Season season, std::vector<bool> nature,
                 const std::vector<bool>& ground = {}, std::vector<bool> forest = {}, std::uint32_t zoom = 0,
                 std::vector<bool> bare = {}, std::vector<bool> walls = {}, std::vector<std::uint8_t> tones = {},
                 std::vector<BuildingPicture> pictures = {}, std::span<const assets::Rgba> palette = {});
    [[nodiscard]] std::uint32_t count() const override { return m_source.count(); }
    void size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const override {
        m_source.size(winter_picture(i).value_or(i), width, height);
    }
    void prepare(const std::atomic<bool>* cancel = nullptr) const override;
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override;
    [[nodiscard]] bool full_colour() const override { return true; }

    struct ColourEntry {
        std::uint32_t key = 0xFFFFFFFFU;
        assets::Rgba seasonal{};
        assets::Rgba cold{};
        assets::Rgba snowy{};
        float meadow_w = 0.0F;
        float green_w = 0.0F;
        float value = 0.0F;
        std::uint8_t flags = 0;  ///< 1 grass, 2 dark grass, 4 sandy, 8 red tiles
    };

    /// Sprites with a winter picture of their own (a package's), shown as it is in winter: `count`
    /// from `first` on are drawn as those from `winter` on.
    struct WinterPicture {
        std::uint32_t first = 0;
        std::uint32_t count = 0;
        std::uint32_t winter = 0;
    };
    void set_winter_pictures(std::vector<WinterPicture> pictures) { m_winter_pictures = std::move(pictures); }

private:
    friend std::unique_ptr<SeasonSource> dry_season_source(const SpriteSource&, std::vector<bool>,
                                                           const std::vector<bool>&, std::vector<bool>,
                                                           std::vector<bool>, std::span<const assets::Rgba>);
    /// A colour of the source in the season (or the dry season).
    [[nodiscard]] assets::Rgba seasonal(assets::Rgba colour) const noexcept {
        return m_dry ? dry_colour(colour) : season_colour(colour, m_season);
    }
    [[nodiscard]] std::optional<std::uint32_t> winter_picture(std::uint32_t i) const noexcept {
        for (const WinterPicture& w : m_winter_pictures) {
            if (m_season == Season::Winter && i >= w.first && i - w.first < w.count) {
                return w.winter + (i - w.first);
            }
        }
        return std::nullopt;
    }
    void colour_grass(std::uint32_t i, std::vector<std::uint8_t>& rgba) const;
    /// The sprites of picture `p` with their grass and snow, in its order (empty: not decoded).
    [[nodiscard]] std::vector<std::vector<std::uint8_t>> snow_picture(std::size_t p) const;
    void colour_forest(std::uint32_t i, std::vector<std::uint8_t>& rgba) const;
    [[nodiscard]] const ColourEntry* find_colour(std::uint32_t key) const noexcept;
    [[nodiscard]] std::uint8_t grass_kind(std::uint32_t key) const noexcept;
    static std::uint32_t rgb_key(assets::Rgba c) noexcept;

    const SpriteSource& m_source;
    Season m_season;
    bool m_dry = false;  ///< the tropics' dry season (dry_season_source): as autumn, but in dry_colour
    std::uint32_t m_zoom;
    std::vector<bool> m_nature;
    std::vector<bool> m_fields;  ///< left as they are in the dry season
    std::vector<bool> m_forest;
    std::vector<bool> m_ground;
    std::vector<bool> m_bare;
    std::vector<bool> m_walls;
    std::vector<std::uint8_t> m_tones;                ///< autumn_tree_tones
    std::vector<std::uint32_t> m_grass;               ///< the ground's grass colours (rgb_key), sorted
    std::vector<std::uint32_t> m_dark_grass;          ///< its dark greens (rgb_key), sorted
    std::array<std::uint32_t, 1024> m_grass_table{};  ///< open hash: key << 2 | kind (1 grass, 2 dark), 0xFFFFFFFF free
    std::vector<ColourEntry> m_colours;               ///< 1024-slot open hash for palette colours (empty if no palette)
    std::vector<BuildingPicture> m_pictures;          ///< those that take snow
    std::vector<WinterPicture> m_winter_pictures;
    std::vector<std::int32_t> m_picture_of;  ///< per sprite: its picture, -1 none
    // Pre-made multi-tile pictures (prepare()) so atlas workers do not wait on each other.
    mutable std::vector<std::vector<std::uint8_t>> m_premade;
    // On-demand fallback when pixels() is called without prepare().
    mutable std::mutex m_mutex;
    mutable std::condition_variable m_picture_done;
    mutable std::vector<std::uint8_t> m_making;  ///< per picture: being made by a thread
    mutable std::unordered_map<std::uint32_t, std::vector<std::uint8_t>> m_made;
};

/// The docks in winter: a row of them along a coast all alike would show the same snow again and
/// again, so each dock sprite has kDockVariants pictures, cut from one pattern of snow (a thin
/// cover in soft drifts) over the whole map that repeats every kDockPeriod tiles along both of its
/// axes, and a dock is drawn in the one of its place (dock_snow_commands): the drifts go on from
/// one dock into the next.
inline constexpr std::uint32_t kDockPeriod = 4;
inline constexpr std::uint32_t kDockVariants = kDockPeriod * kDockPeriod;

/// Where the docks' pictures lie in the atlas: each dock sprite's first one.
struct DockSnowTable {
    std::unordered_map<std::uint32_t, std::uint32_t> first;
    std::int32_t tile_width = 64;  ///< of the zoom level, in pixels
};

/// The docks' sprites (dock_sprites) of the winter terrain `winter` in their kDockVariants
/// pictures each, for zoom level `zoom`.
class DockSnowSource final : public SpriteSource {
public:
    DockSnowSource(const SpriteSource& winter, const std::vector<std::pair<std::uint32_t, std::uint32_t>>& docks,
                   std::uint32_t zoom);
    [[nodiscard]] std::uint32_t count() const override {
        return static_cast<std::uint32_t>(m_docks.size()) * kDockVariants;
    }
    void size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const override;
    void prepare(const std::atomic<bool>* cancel = nullptr) const override;
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override;
    /// The table with the pictures counted from this source's first at `base`.
    [[nodiscard]] DockSnowTable table(std::uint32_t base) const;

private:
    const SpriteSource& m_winter;
    std::uint32_t m_zoom;
    std::vector<std::uint32_t> m_docks;
    mutable std::mutex m_cache_mutex;
    mutable std::vector<std::vector<std::uint8_t>> m_cached;  ///< decoded base winter dock sprite per m_docks entry
    mutable std::vector<std::uint8_t> m_cache_state;          ///< 0 uncached, 1 ok, 2 failed
};

/// The docks of the map's commands drawn in the picture of their place (DockSnowTable).
void dock_snow_commands(std::span<DrawCommand> map, const DockSnowTable& table);

/// The islands of the southern half of the map (snow_free) in winter (Open1602): no snow lies there, so their tiles are
/// drawn from a copy of the terrain in summer's colours with winter's cold water
/// (SouthWinterSource), which meets the sea around them without a seam.
class SouthWinterSource final : public SpriteSource {
public:
    /// `summer`: the terrain in summer's colours; `nature` as for SeasonSource.
    SouthWinterSource(const SpriteSource& summer, std::vector<bool> nature, std::span<const assets::Rgba> palette = {});
    [[nodiscard]] std::uint32_t count() const override { return m_summer.count(); }
    void size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const override {
        m_summer.size(i, width, height);
    }
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override;

private:
    struct ColdEntry {
        std::uint32_t key = 0xFFFFFFFFU;
        assets::Rgba cold{};
    };
    const SpriteSource& m_summer;
    std::vector<bool> m_nature;
    std::vector<ColdEntry> m_cold;  ///< 1024-slot open hash for palette colours
};

/// The sprites of `source` that differ from those of `other`, of the `candidates` (one flag per
/// sprite); the others are empty.
class ChangedSource final : public SpriteSource {
public:
    ChangedSource(const SpriteSource& source, const SpriteSource& other, const std::vector<bool>& candidates,
                  const std::atomic<bool>* cancel = nullptr);
    [[nodiscard]] std::uint32_t count() const override { return m_source.count(); }
    void size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const override;
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override { return m_source.pixels(i, rgba); }

private:
    const SpriteSource& m_source;
    std::vector<bool> m_changed;
};

/// The tropical islands of the southern half in the dry season (dry_season): the grass, also between
/// the trees and around the buildings, in dry_colour; trees and `fields` (field_sprites) stay green.
/// The other parameters as for SeasonSource.
[[nodiscard]] std::unique_ptr<SeasonSource> dry_season_source(const SpriteSource& summer, std::vector<bool> nature,
                                                              const std::vector<bool>& ground, std::vector<bool> forest,
                                                              std::vector<bool> fields,
                                                              std::span<const assets::Rgba> palette = {});

/// Where the southern islands' copy of the terrain (SouthWinterSource) lies in the atlas: terrain
/// sprite `first + k` (k < count) is drawn as `copy + k` on them. count 0: none (not winter).
struct SouthTerrain {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
    std::uint32_t copy = 0;

    [[nodiscard]] std::uint32_t sprite(std::uint32_t s) const noexcept {
        return s - first < count ? copy + (s - first) : s;  // below `first` wraps past `count`
    }
};

}  // namespace o1602::render
