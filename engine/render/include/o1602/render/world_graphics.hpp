// SPDX-License-Identifier: GPL-3.0-or-later
//
// Loads the sprite sheets of one zoom level into a single atlas: terrain plus the figure sheets
// (ships, animals, shadows, ...). Shared by the tools and the viewer.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "annokit/core/result.hpp"

#include "o1602/assets/building_looks.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/assets/game_directory.hpp"
#include "o1602/assets/package_flags.hpp"
#include "o1602/assets/package_graphics.hpp"
#include "o1602/assets/palette.hpp"
#include "o1602/assets/sprite_sheet.hpp"
#include "o1602/render/banner.hpp"
#include "o1602/render/dither.hpp"
#include "o1602/render/docked_mouths.hpp"
#include "o1602/render/flowers.hpp"
#include "o1602/render/river_holes.hpp"
#include "o1602/render/season_fade.hpp"
#include "o1602/render/seasons.hpp"
#include "o1602/render/sprite_atlas.hpp"
#include "o1602/render/sprite_hit_mask.hpp"
#include "o1602/render/unit_tint.hpp"
#include "o1602/render/wide_roads.hpp"
#include "o1602/render/windows.hpp"

namespace o1602::render {

/// Path of a sheet of a zoom level, e.g. "mgfx/tiere.bsh".
[[nodiscard]] std::string sheet_path(assets::FigureSheet sheet, Zoom zoom);

/// Season-independent part of a zoom level's graphics (figure sheets, tinted flags and units,
/// dithered sheets, window lights, fire glow, static atlas layout, cached terrain sheet and base
/// hit mask), shared across season transitions so only seasonal terrain pages are rebuilt.
struct StaticWorldGraphics {
    assets::SpriteSheet terrain_sheet;
    SpriteAtlas atlas;  ///< static layout (rects, page headers without pixels, palettes, sheet bases)
    std::array<std::optional<std::uint32_t>, assets::kFigureSheetCount> base{};
    std::array<bool, assets::kFigureSheetCount> derived{};
    std::vector<std::optional<std::uint32_t>> banner_flags;
    std::vector<bool> package_flags;
    UnitTint unit_tint;
    UnitTint package_unit_tint;
    UnitTint template_tint;
    Dither dither;
    WindowLightTable base_window_lights;  ///< for terrain [0, terrain_count) before south/previous aliases
    std::optional<std::uint32_t> fire_glow;
    std::shared_ptr<const SpriteHitMask> hit_mask;  ///< visible pixels for [0, atlas.sprite_count())
    std::uint32_t terrain_count = 0;                ///< terrain + package sprites at [0, terrain_count)
};

struct GraphicsOptions {
    /// Some editions of the original have no animals, carriers or soldiers at the smallest zoom
    /// level (SGFX without TIERE.BSH, TRAEGER.BSH, SOLDAT.BSH, ...; the GOG edition has them). If
    /// set, missing sheets are made from the next larger level at half size, so these figures stay
    /// visible when zoomed out.
    bool derive_missing_sheets = true;
    std::uint32_t page_size = 2048;
    /// Sprites in the palette's colours go to indexed atlas pages (SpriteAtlas::build): a quarter
    /// of the memory for nearly all of them. Only for a renderer that draws such pages.
    bool indexed_pages = false;
    /// Checked while the sprites are decoded: once set, loading stops with an error (the game is
    /// quitting and waits for the thread that loads).
    const std::atomic<bool>* cancel = nullptr;
    /// Also the dithered copies of SCHATTEN.BSH and EFFEKTE.BSH (WorldGraphics::dither), for the
    /// classic graphics: a few hundred sprites more, an atlas page more at the larger zoom levels.
    bool dither = false;
    /// The images of the content packages (assets/package_graphics.hpp): their sprites join the
    /// terrain's at their sprite numbers. An image that cannot be read stays empty, with a warning.
    std::vector<assets::PackageImage> package_images{};
    /// Sprites of the terrain sheet drawn with those of the packages' images: the original's
    /// buildings a package draws anew (building_images.toml).
    std::vector<assets::SpriteRedirect> sprite_redirects{};
    /// Flags of the packages (flags.toml): a banner with one waves it instead of the tinted
    /// generic flag (WorldGraphics::banner_flags).
    std::vector<assets::PackageFlag> package_flags{};
    /// Sprites of the terrain sheet (with the packages' images) drawn as tint templates, as first
    /// sprite and count: the units of packages with `tint = true` (WorldGraphics::template_tint).
    std::vector<std::pair<std::uint32_t, std::uint32_t>> template_sprites{};
    /// The terrain sheet (with the packages' images) in the colours of this season (seasons.hpp);
    /// the atlas's layout is the same in every season.
    Season season = Season::Summer;
    /// In summer the tropics' blossoms too (WorldGraphics::tropical_flowers): with the seasons on.
    bool blossoms = false;
    /// The pictures of the season before too, for the soft change into `season` (WorldGraphics::season_fade).
    bool fade_season = false;
    /// The open sea among the terrain sheet's sprites, for the soft change.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> sea_sprites{};
    /// The nature among the terrain sheet's sprites (nature_sprites), for the season's colours.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> nature_sprites{};
    /// The plain ground among them (ground_sprites): its grass colours change on buildings too.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> ground_sprites{};
    /// The forest among them (forest_sprites): in winter its branches show through the snow.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> forest_sprites{};
    /// The fields among them (field_sprites): green also in the tropics' dry season.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> field_sprites{};
    /// The leaf tone of each sprite in autumn (autumn_tree_tones).
    std::vector<std::uint8_t> autumn_tones{};
    /// The docks among them (dock_sprites): in winter in pictures of their own (DockSnowSource).
    std::vector<std::pair<std::uint32_t, std::uint32_t>> dock_sprites{};
    /// The rivers whose pictures are closed where they have holes (river_sprites, D-016); empty with
    /// the original's data as it is.
    RiverSprites river_sprites{};
    /// The river mouths among them (mouth_sprites): each also cut for a dock behind it, with
    /// dock_sprites given.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> mouth_sprites{};
    /// The roads' pieces among them (road_pieces): each also without the corners where roads lie side
    /// by side.
    std::vector<RoadPiece> road_pieces{};
    /// The roads and squares among them (road_sprites): no snow on roofs.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> road_sprites{};
    /// The walls among them (wall_sprites): snow only on their tops.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> wall_sprites{};
    /// The buildings' pictures (building_pictures) that take their snow as a whole.
    std::vector<BuildingPicture> building_pictures{};
    /// The sprites of the buildings lit at night (lit_sprites): their lit windows join the atlas
    /// (WorldGraphics::window_lights), found in the summer colours.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> lit_sprites{};
    /// Those of them whose blue is no glass (dark_glass_sprites).
    std::vector<std::pair<std::uint32_t, std::uint32_t>> dark_glass_sprites{};
    /// Those of them that paint their windows lit while they work (painted_light_sprites).
    RestFrames painted_light_sprites{};
    /// The buildings they belong to (lit_buildings).
    std::vector<LitBuilding> lit_buildings{};
    /// Reuse the season-independent pages and hit mask from an earlier build of the same zoom
    /// level and display/mod settings. When set, pages [0, atlas.static_page_count()) of the
    /// returned atlas carry layout metadata only (empty pixels) for a GPU renderer that keeps
    /// those textures alive; only pages [static_page_count(), pages().size()) carry pixels.
    std::shared_ptr<const StaticWorldGraphics> reuse_static{};
};

struct WorldGraphics {
    SpriteAtlas atlas;
    /// First atlas index of each sheet, nothing if the sheet is not available at this zoom level.
    std::array<std::optional<std::uint32_t>, assets::kFigureSheetCount> base{};
    /// Sheets made from the next larger zoom level.
    std::array<bool, assets::kFigureSheetCount> derived{};
    /// Per banner (BannerTable index): atlas index of the first image of its tinted flag or of the
    /// flag a package gives it, nothing for banners without one.
    std::vector<std::optional<std::uint32_t>> banner_flags;
    /// Per banner: whether its flag is a package's (assets::kFlagFrames images) rather than the
    /// tinted generic flag (as many as the template); empty when no package gives a flag.
    std::vector<bool> package_flags;
    /// Units in banner colours without drawn variants (needs the soldier sheet and the figures).
    UnitTint unit_tint;
    /// The same for package units whose image has a block per colour (terrain sheet).
    UnitTint package_unit_tint;
    /// Package units drawn as tint templates (GraphicsOptions::template_sprites), for every banner.
    UnitTint template_tint;
    /// Shadows (SCHATTEN.BSH) and smoke (EFFEKTE.BSH) as the original draws them, for the classic
    /// graphics (WorldLayers::dither); empty unless GraphicsOptions::dither.
    Dither dither;
    /// The season the terrain is coloured for (GraphicsOptions::season).
    Season season = Season::Summer;
    /// The last season's pictures (GraphicsOptions::fade_season), else empty.
    SeasonFade season_fade;
    /// The lit windows of the terrain sprites (GraphicsOptions::lit_sprites).
    WindowLightTable window_lights;
    /// The fire's glow at night (FireGlowSource), with the lit windows.
    std::optional<std::uint32_t> fire_glow;
    /// The docks' snowy pictures in winter (GraphicsOptions::dock_sprites), else empty.
    DockSnowTable dock_snow;
    /// The southern islands' terrain in winter (SouthWinterSource) and autumn (summer's) and, with
    /// fade_season, in spring (spring's, whose last pictures are without snow), else none.
    SouthTerrain south;
    /// The tropical islands' terrain (tropical) in the dry season (dry_season_source: winter, spring)
    /// and, with fade_season, in summer (summer's, whose last pictures are the dry ones), else none.
    SouthTerrain tropics;
    /// The river mouths cut for a dock behind them (GraphicsOptions::mouth_sprites), else empty.
    DockedMouthTable docked_mouths;
    /// The roads' pieces for roads side by side (GraphicsOptions::road_pieces), else empty.
    WideRoadTable wide_roads;
    /// The flowers of spring, also while they wither into summer (fade_season), else empty.
    FlowerTable flowers;
    /// The tropics' blossoms of the rainy season: summer's, also while they wither into autumn
    /// (fade_season), else empty; summer's only with GraphicsOptions::blossoms.
    FlowerTable tropical_flowers;
    /// Season-independent base shared across season rebuilds (passed back via GraphicsOptions::reuse_static).
    std::shared_ptr<const StaticWorldGraphics> static_base;
    /// Hit-mask aliases for seasonal terrain copies (used by prepare_world_graphics).
    std::vector<SpriteHitMask::Alias> seasonal_hit_aliases;

    [[nodiscard]] std::optional<std::uint32_t> sheet_base(assets::FigureSheet sheet) const noexcept {
        return base[static_cast<std::size_t>(sheet)];
    }
};

/// Terrain (STADTFLD) is required; every sheet in `figure_sheets` is optional and simply missing
/// from WorldGraphics::base if neither it nor (with derive_missing_sheets) its larger version exists.
/// With `banners`, the generic flag is tinted once per banner with FlagStyle::Tinted (needs the
/// ship sheet). With `banners` and `figures`, the units drawn per colour (FigureTable::kUnitFamilies)
/// are tinted once per banner without unit_variant (needs the soldier sheet).
annokit::core::Result<WorldGraphics> load_world_graphics(const assets::GameDirectory& game,
                                                         const assets::Palette& palette, Zoom zoom,
                                                         std::span<const assets::FigureSheet> figure_sheets,
                                                         const GraphicsOptions& options = {},
                                                         const BannerTable* banners = nullptr,
                                                         const assets::FigureTable* figures = nullptr);

/// A zoom level's graphics as far as they are made without the GPU: the atlas with its pixels and
/// the masks of the figures for picking units. Reads only files and its arguments, so it may run
/// on another thread while the game goes on (GraphicsPreloader).
struct PreparedGraphics {
    WorldGraphics graphics;
    SpriteHitMask hit_mask;      ///< visible pixels of all sprites, for picking buildings and units
    std::uint32_t ms = 0;        ///< time it took
    bool reused_static = false;  ///< true when static pages [0, static_page_count()) were reused without pixels
};

/// load_world_graphics plus the figures' hit mask.
annokit::core::Result<PreparedGraphics> prepare_world_graphics(const assets::GameDirectory& game,
                                                               const assets::Palette& palette, Zoom zoom,
                                                               std::span<const assets::FigureSheet> figure_sheets,
                                                               const GraphicsOptions& options = {},
                                                               const BannerTable* banners = nullptr,
                                                               const assets::FigureTable* figures = nullptr);

/// The sheets the world renderer uses: ships, animals, shadows, effects (smoke, status icons),
/// soldiers, carriers and carts (TRAEGER.BSH), farm workers (MAEHER.BSH), fish, jugglers and the
/// group numbers over selected units (NUMBERS.BSH).
inline constexpr std::array<assets::FigureSheet, 10> kWorldFigureSheets = {
    assets::FigureSheet::Ship,    assets::FigureSheet::Tiere,  assets::FigureSheet::Schatten,
    assets::FigureSheet::Effekte, assets::FigureSheet::Soldat, assets::FigureSheet::Traeger,
    assets::FigureSheet::Maeher,  assets::FigureSheet::Fische, assets::FigureSheet::Gaukler,
    assets::FigureSheet::Numbers};

}  // namespace o1602::render
