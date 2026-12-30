// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/world_graphics.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "o1602/assets/figure_looks.hpp"
#include "o1602/render/dither.hpp"
#include "o1602/render/flag_tint.hpp"
#include "o1602/render/package_sprites.hpp"
#include "o1602/render/unit_tint.hpp"

namespace o1602::render {

std::string sheet_path(assets::FigureSheet sheet, Zoom zoom) {
    constexpr const char* kDirs[] = {"gfx/", "mgfx/", "sgfx/"};
    return std::string(kDirs[static_cast<int>(zoom) % 3]) + assets::figure_sheet_file(sheet);
}

namespace {

annokit::core::Result<WorldGraphics> load_world_graphics_impl(
    const assets::GameDirectory& game, const assets::Palette& palette, Zoom zoom,
    std::span<const assets::FigureSheet> figure_sheets, const GraphicsOptions& options, const BannerTable* banners,
    const assets::FigureTable* figures, std::shared_ptr<StaticWorldGraphics>* created_static, bool* reused_static_out) {
    const auto cancelled = [&options] {
        return options.cancel != nullptr && options.cancel->load(std::memory_order_relaxed);
    };
    if (cancelled()) {
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported, "cancelled");
    }
    const auto load = [&](assets::FigureSheet id, Zoom z) -> std::optional<assets::SpriteSheet> {
        const auto path = game.resolve(sheet_path(id, z));
        if (!path) {
            return std::nullopt;
        }
        auto sheet = assets::SpriteSheet::load(*path);
        if (!sheet) {
            return std::nullopt;
        }
        return std::move(sheet).value();
    };
    const auto indexed_colours =
        options.indexed_pages ? std::span<const assets::Rgba>(palette.colours()) : std::span<const assets::Rgba>();

    // The packages' images join the terrain at their sprite numbers, after STADTFLD's, then the
    // packages' redirects; `placed`, `own` and `redirected` keep what the result refers to.
    const auto with_packages = [&options](const SpriteSource& base, Zoom z, PlacedSources& placed,
                                          std::vector<std::unique_ptr<PackageImageSource>>& own,
                                          std::optional<RedirectedSprites>& redirected) -> const SpriteSource* {
        if (options.package_images.empty() || base.count() > assets::kFirstPackageSprite) {
            return &base;
        }
        placed.place(0, base);
        for (const assets::PackageImage& image : options.package_images) {
            own.push_back(std::make_unique<PackageImageSource>(image, static_cast<std::size_t>(z)));
            if (!own.back()->error().empty()) {
                std::fprintf(stderr, "mods: %s: %s\n", image.id.c_str(), own.back()->error().c_str());
            }
            placed.place(image.first, *own.back());
        }
        if (options.sprite_redirects.empty()) {
            return &placed;
        }
        redirected.emplace(placed, options.sprite_redirects);
        return &*redirected;
    };

    // Check whether an existing StaticWorldGraphics matches the requested page size and indexing.
    bool reusing = options.reuse_static != nullptr && options.reuse_static->atlas.page_size() == options.page_size &&
                   (options.reuse_static->atlas.static_palette_count() > 0) == options.indexed_pages;

    std::shared_ptr<StaticWorldGraphics> fresh_static;
    std::shared_ptr<const StaticWorldGraphics> static_base;
    if (reusing) {
        static_base = options.reuse_static;
    } else {
        auto terrain = load(assets::FigureSheet::Stadtfld, zoom);
        if (!terrain) {
            return annokit::core::make_error(annokit::core::ErrorCode::NotFound,
                                             sheet_path(assets::FigureSheet::Stadtfld, zoom) + " not found or invalid");
        }
        fresh_static = std::make_shared<StaticWorldGraphics>();
        fresh_static->terrain_sheet = std::move(*terrain);
        static_base = fresh_static;
    }

    // Terrain source (summer colours): references static_base->terrain_sheet, which never moves.
    const SheetSource terrain_sheet_source(static_base->terrain_sheet, palette);
    const RiverHolesSource whole_rivers(terrain_sheet_source, options.river_sprites);
    std::vector<std::unique_ptr<PackageImageSource>> package_sources;
    PlacedSources terrain_with_packages;
    std::optional<RedirectedSprites> redirected;
    const SpriteSource* summer = with_packages(whole_rivers, zoom, terrain_with_packages, package_sources, redirected);

    // If package images changed terrain sprite count compared to the cached static base, fall back
    // cleanly to a full static build.
    if (reusing && summer->count() != static_base->terrain_count) {
        reusing = false;
        fresh_static = std::make_shared<StaticWorldGraphics>();
        fresh_static->terrain_sheet = static_base->terrain_sheet;
        static_base = fresh_static;
    }

    // ---- Phase A: Build season-independent static pages (skipped when reusing) ----
    std::optional<SpriteAtlas> full_static_atlas;
    if (!reusing) {
        struct LoadedFigure {
            assets::FigureSheet id;
            assets::SpriteSheet sheet;
            bool derived;
        };
        std::vector<LoadedFigure> loaded;
        for (const assets::FigureSheet id : figure_sheets) {
            if (id == assets::FigureSheet::Stadtfld) {
                continue;
            }
            if (auto sheet = load(id, zoom)) {
                loaded.push_back(LoadedFigure{id, std::move(*sheet), false});
            } else if (options.derive_missing_sheets && zoom != Zoom::Large) {
                const auto larger = static_cast<Zoom>(static_cast<int>(zoom) - 1);
                if (auto big = load(id, larger)) {
                    loaded.push_back(LoadedFigure{id, std::move(*big), true});
                }
            }
        }
        if (cancelled()) {
            return annokit::core::make_error(annokit::core::ErrorCode::Unsupported, "cancelled");
        }

        // Static sources: indices in `static_pointers` correspond to sheet_base(1 + k) because
        // slot 0 in SpriteAtlas::m_sheet_bases is reserved for terrain.
        std::vector<std::unique_ptr<SpriteSource>> static_sources;
        std::vector<const SpriteSource*> static_pointers;
        for (const LoadedFigure& l : loaded) {
            if (l.derived) {
                static_sources.push_back(std::make_unique<HalfSizeSource>(l.sheet, palette));
            } else {
                static_sources.push_back(std::make_unique<SheetSource>(l.sheet, palette));
            }
            static_pointers.push_back(static_sources.back().get());
        }

        // Tinted player flags after all sheets: one block of frames per banner with a tinted flag.
        std::vector<std::optional<std::uint32_t>> flag_slot;  // block index per banner
        std::optional<std::size_t> flag_source;
        if (banners != nullptr && banners->flag_template()) {
            const SpriteSource* ship = nullptr;
            for (std::size_t i = 0; i < loaded.size(); ++i) {
                if (loaded[i].id == assets::FigureSheet::Ship) {
                    ship = static_sources[i].get();
                }
            }
            std::vector<assets::Rgba> colours;
            for (const Banner& b : banners->banners()) {
                if (b.flag == FlagStyle::Tinted && ship != nullptr) {
                    flag_slot.emplace_back(static_cast<std::uint32_t>(colours.size()));
                    colours.push_back(b.colour);
                } else {
                    flag_slot.emplace_back(std::nullopt);
                }
            }
            if (!colours.empty()) {
                const FlagTemplate& t = *banners->flag_template();
                // A bad mod would throw out_of_range while the atlas is built (HI-13): say which.
                if (std::uint64_t{t.gfx} + t.frames > ship->count()) {
                    return annokit::core::make_error(annokit::core::ErrorCode::InvalidFormat,
                                                     "the flag sprites " + std::to_string(t.gfx) + " + " +
                                                         std::to_string(t.frames) + " lie beyond the " +
                                                         std::to_string(ship->count()) + " ship sprites");
                }
                flag_source = 1 + static_pointers.size();
                static_sources.push_back(
                    std::make_unique<TintedFlagSource>(*ship, t.gfx, t.frames, colours, t.from_original));
                static_pointers.push_back(static_sources.back().get());
            }
        }

        // The packages' flags (flags.toml): a source of their own per banner that has one, its
        // frames whole (a flag hangs from its top row), tinted in the banner's colour if a template.
        std::vector<std::pair<std::size_t, std::size_t>> package_flag_at;  // banner, sheet_base slot
        if (banners != nullptr) {
            for (std::size_t b = 0; b < banners->size(); ++b) {
                const Banner* banner = banners->get(static_cast<sim::BannerId>(b));
                const assets::PackageFlag* flag =
                    banner != nullptr ? assets::find_package_flag(options.package_flags, banner->id) : nullptr;
                if (flag == nullptr) {
                    continue;
                }
                auto image = std::make_unique<PackageImageSource>(flag->image, static_cast<std::size_t>(zoom), true);
                if (!image->error().empty()) {
                    std::fprintf(stderr, "mods: %s: %s\n", flag->image.id.c_str(), image->error().c_str());
                }
                const SpriteSource* frames = image.get();
                static_sources.push_back(std::move(image));
                if (flag->tint) {
                    static_sources.push_back(std::make_unique<TintedFlagSource>(*frames, 0, assets::kFlagFrames,
                                                                                std::vector{banner->colour}, false));
                } else {
                    static_sources.push_back(std::make_unique<PlacedSources>());
                    static_cast<PlacedSources&>(*static_sources.back()).place(0, *frames);
                }
                package_flag_at.emplace_back(b, 1 + static_pointers.size());
                static_pointers.push_back(static_sources.back().get());
            }
        }

        // Tinted units after that: one block per banner whose units have no drawn variant.
        std::vector<std::optional<std::uint32_t>> unit_slot;
        std::optional<std::size_t> unit_source;
        std::vector<UnitImageGroup> unit_groups;
        if (banners != nullptr && figures != nullptr) {
            const SpriteSource* soldat = nullptr;
            for (std::size_t i = 0; i < loaded.size(); ++i) {
                if (loaded[i].id == assets::FigureSheet::Soldat) {
                    soldat = static_sources[i].get();
                }
            }
            for (const std::uint32_t family : assets::FigureTable::kUnitFamilies) {
                const assets::FigureType* first = figures->get(family);
                const assets::FigureType* second = figures->get(family + 1);
                if (first == nullptr || second == nullptr || second->gfx <= first->gfx) {
                    continue;
                }
                constexpr std::int32_t kFigtypKavalerie = 2;  // figuren.cod Kind FIGTYP_KAVALERIE
                UnitImageGroup g;
                g.first = first->gfx;
                g.stride = second->gfx - first->gfx;
                g.variants = assets::FigureTable::kUnitVariants;
                g.base = assets::FigureTable::kUnitVariants - 1;  // white
                g.mounted = first->kind == kFigtypKavalerie;
                g.family = family;
                unit_groups.push_back(g);
            }
            std::vector<UnitTintColour> colours;
            for (const Banner& b : banners->banners()) {
                if (soldat != nullptr && !unit_groups.empty() && !b.unit_variant && b.flag == FlagStyle::Tinted) {
                    unit_slot.emplace_back(static_cast<std::uint32_t>(colours.size()));
                    colours.push_back(UnitTintColour{b.colour, b.unit_mount});
                } else {
                    unit_slot.emplace_back(std::nullopt);
                }
            }
            if (!colours.empty()) {
                // A bad mod would throw out_of_range while the atlas is built (HI-13): say which figure.
                for (const UnitImageGroup& g : unit_groups) {
                    if (std::uint64_t{g.first} + std::uint64_t{g.stride} * g.variants > soldat->count()) {
                        return annokit::core::make_error(annokit::core::ErrorCode::InvalidFormat,
                                                         "figure " + std::to_string(g.family) + ": its " +
                                                             std::to_string(g.variants) + " colours from sprite " +
                                                             std::to_string(g.first) + " lie beyond the " +
                                                             std::to_string(soldat->count()) + " soldier sprites");
                    }
                }
                // Player colours of the drawn variants: the original red, blue, yellow and white.
                std::vector<assets::Rgba> variant_colours(
                    BannerTable::kDefaultColours.begin(),
                    BannerTable::kDefaultColours.begin() + assets::FigureTable::kUnitVariants);
                auto source = std::make_unique<TintedUnitSource>(*soldat, unit_groups, variant_colours, colours);
                std::uint32_t offset = 0;
                for (UnitImageGroup& g : unit_groups) {  // same layout as in the source
                    g.offset = offset;
                    offset += g.stride;
                }
                unit_source = 1 + static_pointers.size();
                static_sources.push_back(std::move(source));
                static_pointers.push_back(static_sources.back().get());
            }
        }

        // Package units on the terrain sheet: drawn as tint templates for every banner, or with a
        // block per colour, whose template is made like the original's for banners without a variant.
        const auto in_terrain = [&](std::uint64_t first, std::uint64_t n) { return first + n <= summer->count(); };
        std::vector<UnitImageGroup> template_groups;
        for (const auto& [first, n] : options.template_sprites) {
            if (n == 0 || !in_terrain(first, n)) {
                continue;  // checked by the packages' reader; a bad range is left out
            }
            const bool known = std::any_of(template_groups.begin(), template_groups.end(),
                                           [&](const UnitImageGroup& g) { return g.first == first; });
            if (!known) {
                UnitImageGroup g;
                g.first = first;
                g.stride = n;
                g.variants = 1;
                template_groups.push_back(g);
            }
        }
        const auto is_template = [&](std::uint32_t sprite) {
            return std::any_of(template_groups.begin(), template_groups.end(), [&](const UnitImageGroup& g) {
                return sprite >= g.first && sprite < g.first + g.stride;
            });
        };
        std::optional<std::size_t> template_source;
        if (banners != nullptr && !template_groups.empty()) {
            std::vector<assets::Rgba> colours;
            for (const Banner& b : banners->banners()) {
                colours.push_back(b.colour);
            }
            template_source = 1 + static_pointers.size();
            static_sources.push_back(std::make_unique<TintedTemplateSource>(*summer, template_groups, colours));
            static_pointers.push_back(static_sources.back().get());
            std::uint32_t offset = 0;
            for (UnitImageGroup& g : template_groups) {  // same layout as in the source
                g.offset = offset;
                offset += g.stride;
            }
        }
        std::vector<UnitImageGroup> package_groups;
        std::optional<std::size_t> package_source;
        if (banners != nullptr && figures != nullptr) {
            for (const std::uint32_t family : figures->unit_families()) {
                if (std::find(assets::FigureTable::kUnitFamilies.begin(), assets::FigureTable::kUnitFamilies.end(),
                              family) != assets::FigureTable::kUnitFamilies.end()) {
                    continue;
                }
                const assets::FigureType* first = figures->get(family);
                const assets::FigureType* second = figures->get(family + 1);
                if (first == nullptr || second == nullptr || !assets::draws_package_image(*first) ||
                    !assets::draws_package_image(*second) || second->gfx <= first->gfx || is_template(first->gfx)) {
                    continue;  // one image for all colours: it stays as drawn
                }
                constexpr std::int32_t kFigtypKavalerie = 2;
                UnitImageGroup g;
                g.first = first->gfx;
                g.stride = second->gfx - first->gfx;
                g.variants = assets::FigureTable::kUnitVariants;
                g.base = assets::FigureTable::kUnitVariants - 1;
                g.mounted = first->kind == kFigtypKavalerie;
                g.family = family;
                if (in_terrain(g.first, std::uint64_t{g.stride} * g.variants)) {
                    package_groups.push_back(g);
                }
            }
            std::vector<UnitTintColour> colours;
            for (const Banner& b : banners->banners()) {
                if (!package_groups.empty() && !b.unit_variant && b.flag == FlagStyle::Tinted) {
                    colours.push_back(UnitTintColour{b.colour, b.unit_mount});
                }
            }
            if (!colours.empty()) {
                std::vector<assets::Rgba> variant_colours(
                    BannerTable::kDefaultColours.begin(),
                    BannerTable::kDefaultColours.begin() + assets::FigureTable::kUnitVariants);
                package_source = 1 + static_pointers.size();
                static_sources.push_back(
                    std::make_unique<TintedUnitSource>(*summer, package_groups, variant_colours, colours));
                static_pointers.push_back(static_sources.back().get());
                std::uint32_t offset = 0;
                for (UnitImageGroup& g : package_groups) {
                    g.offset = offset;
                    offset += g.stride;
                }
            }
        }

        // Dithered shadows and smoke (classic graphics): two blocks per sheet.
        std::vector<std::pair<std::size_t, std::size_t>> dithered;  // loaded figure idx, sheet_base slot
        for (std::size_t i = 0; i < loaded.size() && options.dither; ++i) {
            if (loaded[i].id == assets::FigureSheet::Schatten || loaded[i].id == assets::FigureSheet::Effekte) {
                dithered.emplace_back(i, 1 + static_pointers.size());
                static_sources.push_back(std::make_unique<DitheredSource>(*static_sources[i]));
                static_pointers.push_back(static_sources.back().get());
            }
        }

        // The lit windows, found in the summer colours: snow could hide the panes.
        const WindowLightSource* window_lights = nullptr;
        std::optional<std::size_t> window_source;
        std::optional<assets::SpriteSheet> large_sheet;
        std::optional<SheetSource> large_terrain;
        std::vector<std::unique_ptr<PackageImageSource>> large_packages;
        PlacedSources large_with_packages;
        std::optional<RedirectedSprites> large_redirected;
        const SpriteSource* large = nullptr;
        if (!options.lit_sprites.empty() && zoom != Zoom::Large) {
            large_sheet = load(assets::FigureSheet::Stadtfld, Zoom::Large);
            if (large_sheet) {
                large_terrain.emplace(*large_sheet, palette);
                large =
                    with_packages(*large_terrain, Zoom::Large, large_with_packages, large_packages, large_redirected);
            }
        }
        if (!options.lit_sprites.empty()) {
            auto source = std::make_unique<WindowLightSource>(
                *summer, options.lit_sprites, options.dark_glass_sprites, WindowRules{}, large,
                large != nullptr ? 1U << static_cast<unsigned>(zoom) : 1U, options.painted_light_sprites,
                options.lit_buildings, options.cancel);
            window_lights = source.get();
            window_source = 1 + static_pointers.size();
            static_sources.push_back(std::move(source));
            static_pointers.push_back(static_sources.back().get());
            static_sources.push_back(std::make_unique<FireGlowSource>(zoom));
            static_pointers.push_back(static_sources.back().get());
        }
        if (cancelled()) {
            return annokit::core::make_error(annokit::core::ErrorCode::Unsupported, "cancelled");
        }

        auto built_static = SpriteAtlas::build_static(summer->count(), static_pointers, options.page_size,
                                                      options.cancel, indexed_colours);
        if (!built_static) {
            return built_static.error();
        }
        full_static_atlas = std::move(built_static).value();

        // Populate StaticWorldGraphics with pixel-free layout and static metadata.
        fresh_static->atlas = full_static_atlas->clone_layout();
        fresh_static->terrain_count = summer->count();
        fresh_static->base[static_cast<std::size_t>(assets::FigureSheet::Stadtfld)] = 0;
        fresh_static->derived[static_cast<std::size_t>(assets::FigureSheet::Stadtfld)] = false;
        for (std::size_t i = 0; i < loaded.size(); ++i) {
            const auto k = static_cast<std::size_t>(loaded[i].id);
            fresh_static->base[k] = full_static_atlas->sheet_base(1 + i);
            fresh_static->derived[k] = loaded[i].derived;
        }
        if (flag_source) {
            const std::uint32_t base = full_static_atlas->sheet_base(*flag_source);
            const std::uint32_t frames = banners->flag_template()->frames;
            for (const auto& slot : flag_slot) {
                fresh_static->banner_flags.push_back(slot ? std::optional<std::uint32_t>(base + *slot * frames)
                                                          : std::nullopt);
            }
        }
        if (!package_flag_at.empty()) {
            fresh_static->banner_flags.resize(banners->size());
            fresh_static->package_flags.resize(banners->size());
            for (const auto& [banner, source] : package_flag_at) {
                fresh_static->banner_flags[banner] = full_static_atlas->sheet_base(source);
                fresh_static->package_flags[banner] = true;
            }
        }
        if (unit_source) {
            const std::uint32_t base = full_static_atlas->sheet_base(*unit_source);
            fresh_static->unit_tint.groups = unit_groups;
            for (const UnitImageGroup& group : unit_groups) {
                fresh_static->unit_tint.block_size += group.stride;
            }
            for (const auto& slot : unit_slot) {
                fresh_static->unit_tint.banner_base.push_back(
                    slot ? std::optional<std::uint32_t>(base + *slot * fresh_static->unit_tint.block_size)
                         : std::nullopt);
            }
        }
        if (package_source) {
            const std::uint32_t base = full_static_atlas->sheet_base(*package_source);
            fresh_static->package_unit_tint.groups = package_groups;
            for (const UnitImageGroup& group : package_groups) {
                fresh_static->package_unit_tint.block_size += group.stride;
            }
            std::uint32_t slot = 0;
            for (const Banner& b : banners->banners()) {
                if (!b.unit_variant && b.flag == FlagStyle::Tinted) {
                    fresh_static->package_unit_tint.banner_base.emplace_back(
                        base + slot++ * fresh_static->package_unit_tint.block_size);
                } else {
                    fresh_static->package_unit_tint.banner_base.emplace_back(std::nullopt);
                }
            }
        }
        if (template_source && !template_groups.empty()) {
            const std::uint32_t base = full_static_atlas->sheet_base(*template_source);
            fresh_static->template_tint.groups = template_groups;
            for (const UnitImageGroup& group : template_groups) {
                fresh_static->template_tint.block_size += group.stride;
            }
            for (std::size_t b = 0; b < banners->banners().size(); ++b) {
                fresh_static->template_tint.banner_base.emplace_back(base + static_cast<std::uint32_t>(b) *
                                                                                fresh_static->template_tint.block_size);
            }
        }
        for (const auto& [fig_idx, source] : dithered) {
            fresh_static->dither.sheets.push_back(DitheredSheet{full_static_atlas->sheet_base(1 + fig_idx),
                                                                static_pointers[fig_idx]->count(),
                                                                full_static_atlas->sheet_base(source)});
        }
        if (window_lights != nullptr && window_source) {
            fresh_static->base_window_lights = window_lights->table(full_static_atlas->sheet_base(*window_source));
            fresh_static->fire_glow = full_static_atlas->sheet_base(*window_source + 1);
        }
    }

    // ---- Phase B: Build seasonal terrain pages atop the static base ----
    const std::size_t trailing_base = static_base->atlas.sheet_count();
    std::vector<std::unique_ptr<SpriteSource>> seasonal_owned;
    std::vector<const SpriteSource*> seasonal_trailing;
    const auto add_trailing = [&](const SpriteSource* src) -> std::size_t {
        const std::size_t slot = trailing_base + seasonal_trailing.size();
        seasonal_trailing.push_back(src);
        return slot;
    };
    const auto flags = [count = summer->count()](const std::vector<std::pair<std::uint32_t, std::uint32_t>>& ranges) {
        std::vector<bool> out(count, false);
        for (const auto& [first, n] : ranges) {
            for (std::uint64_t i = first; i < std::uint64_t{first} + n && i < out.size(); ++i) {
                out[i] = true;
            }
        }
        return out;
    };
    // No snow on roofs: the docks (theirs is in pictures of their own) and the roads.
    auto bare = options.road_sprites;
    bare.insert(bare.end(), options.dock_sprites.begin(), options.dock_sprites.end());
    // Nor on the packages' images with a winter picture of their own.
    std::vector<SeasonSource::WinterPicture> winter_pictures;
    for (const assets::PackageImage& image : options.package_images) {
        if (image.winter != 0) {
            winter_pictures.push_back({image.first, image.count, image.winter});
            bare.emplace_back(image.first, image.count);
        }
    }
    const auto add_season = [&](Season season) -> const SpriteSource* {
        auto source = std::make_unique<SeasonSource>(
            *summer, season, flags(options.nature_sprites), flags(options.ground_sprites),
            flags(options.forest_sprites), static_cast<std::uint32_t>(zoom), flags(bare), flags(options.wall_sprites),
            options.autumn_tones, options.building_pictures, std::span<const assets::Rgba>(palette.colours()));
        source->set_winter_pictures(winter_pictures);
        seasonal_owned.push_back(std::move(source));
        return seasonal_owned.back().get();
    };
    const SpriteSource* leading = summer;
    if (options.season != Season::Summer) {
        leading = add_season(options.season);
    }
    const auto source_at = [&](std::size_t slot) -> const SpriteSource* {
        return slot == 0 ? leading : seasonal_trailing[slot - trailing_base];
    };

    // The docks' snow, in pictures of their own (winter only).
    const DockSnowSource* dock_snow = nullptr;
    std::optional<std::size_t> dock_source;
    if (options.season == Season::Winter && !options.dock_sprites.empty()) {
        auto source =
            std::make_unique<DockSnowSource>(*leading, options.dock_sprites, static_cast<std::uint32_t>(zoom));
        dock_snow = source.get();
        seasonal_owned.push_back(std::move(source));
        dock_source = add_trailing(seasonal_owned.back().get());
    }
    // The southern islands' terrain in winter: summer's, with winter's water (no snow in the tropics);
    // in autumn summer's own (the tropics know no autumn).
    std::optional<std::size_t> south_source;
    if (options.season == Season::Winter) {
        seasonal_owned.push_back(std::make_unique<SouthWinterSource>(*summer, flags(options.nature_sprites),
                                                                     std::span<const assets::Rgba>(palette.colours())));
        south_source = add_trailing(seasonal_owned.back().get());
    } else if (options.season == Season::Autumn) {
        south_source = add_trailing(summer);
    }
    // The tropical islands' terrain in the dry season; of it only the pictures that differ from the
    // others' (the southern islands' in winter, the leading ones in spring) go into the atlas.
    const std::vector<bool> all(summer->count(), true);
    const SpriteSource* dry = nullptr;       // with summer's water
    const SpriteSource* cold_dry = nullptr;  // with winter's
    if (dry_season(options.season) || (options.season == Season::Summer && options.fade_season)) {
        seasonal_owned.push_back(dry_season_source(*summer, flags(options.nature_sprites),
                                                   flags(options.ground_sprites), flags(options.forest_sprites),
                                                   flags(options.field_sprites), palette.colours()));
        dry = seasonal_owned.back().get();
    }
    if (options.season == Season::Winter || (options.season == Season::Spring && options.fade_season)) {
        seasonal_owned.push_back(std::make_unique<SouthWinterSource>(*dry, flags(options.nature_sprites),
                                                                     std::span<const assets::Rgba>(palette.colours())));
        cold_dry = seasonal_owned.back().get();
    }
    const auto add_changed = [&](const SpriteSource& source, const SpriteSource& other) {
        seasonal_owned.push_back(std::make_unique<ChangedSource>(source, other, all, options.cancel));
        return add_trailing(seasonal_owned.back().get());
    };
    std::optional<std::size_t> tropics_source;
    const SpriteSource* const tropics = options.season == Season::Winter ? cold_dry : dry;
    if (dry_season(options.season)) {
        tropics_source = add_changed(*tropics, south_source ? *source_at(*south_source) : *leading);
    }
    // The season before, for the soft change: its terrain, the southern islands' and its docks' snow.
    const Season before = season_before(options.season);
    std::optional<std::size_t> last_source;
    std::optional<std::size_t> last_south_source;
    std::optional<std::size_t> last_tropics_source;
    std::optional<std::size_t> last_dock_source;
    const DockSnowSource* last_dock_snow = nullptr;
    if (options.fade_season) {
        if (options.season == Season::Autumn) {
            last_source = south_source;  // summer's own, there already
        } else {
            last_source = add_trailing(add_season(before));
        }
        if (options.season == Season::Winter) {
            // Only the water changes there.
            seasonal_owned.push_back(std::make_unique<ChangedSource>(*summer, *source_at(*south_source),
                                                                     flags(options.nature_sprites), options.cancel));
            last_south_source = add_trailing(seasonal_owned.back().get());
        } else if (before == Season::Winter) {
            seasonal_owned.push_back(std::make_unique<SouthWinterSource>(
                *summer, flags(options.nature_sprites), std::span<const assets::Rgba>(palette.colours())));
            last_south_source = add_trailing(seasonal_owned.back().get());
            if (!options.dock_sprites.empty()) {
                auto source = std::make_unique<DockSnowSource>(*source_at(*last_source), options.dock_sprites,
                                                               static_cast<std::uint32_t>(zoom));
                last_dock_snow = source.get();
                seasonal_owned.push_back(std::move(source));
                last_dock_source = add_trailing(seasonal_owned.back().get());
            }
        }
    }
    if (options.fade_season) {
        if (options.season == Season::Winter) {
            last_tropics_source = add_changed(*summer, *cold_dry);
        } else if (options.season == Season::Spring) {
            last_tropics_source = add_changed(*cold_dry, *dry);  // only the water changes
        } else if (options.season == Season::Summer) {
            last_tropics_source = add_changed(*dry, *summer);
        }
    }
    // The terrains the pictures below are made of, also in the southern islands' colours.
    std::vector<std::size_t> terrains{0};
    if (south_source) {
        terrains.push_back(*south_source);
    }
    if (tropics_source) {
        terrains.push_back(*tropics_source);
    }
    const auto terrain_source = [&](std::size_t slot) -> const SpriteSource& {
        return slot == tropics_source ? *tropics : *source_at(slot);
    };
    for (const std::optional<std::size_t> last : {last_source, last_south_source, last_tropics_source}) {
        if (last && std::find(terrains.begin(), terrains.end(), *last) == terrains.end()) {
            terrains.push_back(*last);
        }
    }
    // The river mouths cut for a dock behind them.
    std::vector<std::tuple<std::size_t, std::size_t, const DockedMouthSource*>> docked_mouths;  // terrain, slot, src
    if (!options.mouth_sprites.empty() && !options.dock_sprites.empty()) {
        for (const std::size_t terrain_at : terrains) {
            auto source = std::make_unique<DockedMouthSource>(terrain_source(terrain_at), options.mouth_sprites,
                                                              options.dock_sprites.front().first);
            const DockedMouthSource* raw = source.get();
            seasonal_owned.push_back(std::move(source));
            const std::size_t slot = add_trailing(raw);
            docked_mouths.emplace_back(terrain_at, slot, raw);
        }
    }
    // The roads' pieces for roads side by side.
    std::vector<std::tuple<std::size_t, std::size_t, const WideRoadSource*>> wide_roads;  // terrain, slot, source
    if (!options.road_pieces.empty()) {
        for (const std::size_t terrain_at : terrains) {
            auto source = std::make_unique<WideRoadSource>(terrain_source(terrain_at), options.road_pieces);
            const WideRoadSource* raw = source.get();
            seasonal_owned.push_back(std::move(source));
            const std::size_t slot = add_trailing(raw);
            wide_roads.emplace_back(terrain_at, slot, raw);
        }
    }
    const FlowerSource* flowers = nullptr;
    std::optional<std::size_t> flower_source;
    if (options.season == Season::Spring || (options.season == Season::Summer && options.fade_season)) {
        auto source = std::make_unique<FlowerSource>(zoom, options.fade_season);
        flowers = source.get();
        seasonal_owned.push_back(std::move(source));
        flower_source = add_trailing(seasonal_owned.back().get());
    }
    const FlowerSource* blossoms = nullptr;
    std::optional<std::size_t> blossom_source;
    if ((options.season == Season::Summer && options.blossoms) ||
        (options.season == Season::Autumn && options.fade_season)) {
        auto source = std::make_unique<FlowerSource>(zoom, options.fade_season, true);
        blossoms = source.get();
        seasonal_owned.push_back(std::move(source));
        blossom_source = add_trailing(seasonal_owned.back().get());
    }
    if (cancelled()) {
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported, "cancelled");
    }

    auto atlas = full_static_atlas ? SpriteAtlas::build_overlay(std::move(*full_static_atlas), leading,
                                                                seasonal_trailing, options.cancel, indexed_colours)
                                   : SpriteAtlas::build_overlay(static_base->atlas, leading, seasonal_trailing,
                                                                options.cancel, indexed_colours);
    if (!atlas) {
        return atlas.error();
    }

    WorldGraphics g{std::move(atlas).value(),
                    static_base->base,
                    static_base->derived,
                    static_base->banner_flags,
                    static_base->package_flags,
                    static_base->unit_tint,
                    static_base->package_unit_tint,
                    static_base->template_tint,
                    static_base->dither,
                    options.season,
                    {},
                    static_base->base_window_lights,
                    static_base->fire_glow,
                    {},
                    {},
                    {},
                    {},
                    {},
                    {},
                    {},
                    static_base,
                    {}};

    const std::uint32_t terrain_count = summer->count();
    const auto add_dock_aliases = [&](std::uint32_t base_idx) {
        std::uint32_t cursor = base_idx;
        for (const auto& [first, n] : options.dock_sprites) {
            if (first >= terrain_count) {
                continue;
            }
            const std::uint32_t clamped = std::min(n, terrain_count - first);
            if (clamped > 0) {
                g.seasonal_hit_aliases.push_back(
                    SpriteHitMask::Alias{cursor, clamped * kDockVariants, first, kDockVariants});
                cursor += clamped * kDockVariants;
            }
        }
    };

    if (flowers != nullptr && flower_source) {
        g.flowers = flowers->table(g.atlas.sheet_base(*flower_source), options.season);
    }
    if (blossoms != nullptr && blossom_source) {
        g.tropical_flowers = blossoms->table(g.atlas.sheet_base(*blossom_source), options.season);
    }
    if (dock_snow != nullptr && dock_source) {
        const std::uint32_t base = g.atlas.sheet_base(*dock_source);
        g.dock_snow = dock_snow->table(base);
        add_dock_aliases(base);
    }
    if (tropics_source) {
        const std::uint32_t others = g.atlas.sheet_base(south_source.value_or(0));
        const std::uint32_t changed = g.atlas.sheet_base(*tropics_source);
        g.tropics =
            SouthTerrain{g.atlas.sheet_base(0), terrain_count, g.atlas.append_copies(changed, others, terrain_count)};
        for (const std::uint32_t copy : {changed, g.tropics.copy}) {
            g.seasonal_hit_aliases.push_back(SpriteHitMask::Alias{copy, terrain_count, 0, 1});
        }
    }
    const auto terrain_base = [&](std::size_t slot) {
        return slot == tropics_source ? g.tropics.copy : g.atlas.sheet_base(slot);
    };
    for (const auto& [terrain_at, slot, source] : docked_mouths) {
        source->add_to(g.docked_mouths, terrain_base(terrain_at), g.atlas.sheet_base(slot));
    }
    for (const auto& [terrain_at, slot, source] : wide_roads) {
        source->add_to(g.wide_roads, terrain_base(terrain_at), g.atlas.sheet_base(slot));
    }
    // The leading pictures under numbers of their own, for islands whose last ones differ.
    const auto own_numbers = [&] {
        const std::uint32_t copy = g.atlas.append_copies(g.atlas.sheet_base(0), terrain_count);
        const SouthTerrain out{g.atlas.sheet_base(0), terrain_count, copy};
        g.seasonal_hit_aliases.push_back(SpriteHitMask::Alias{copy, terrain_count, 0, 1});
        std::vector<std::pair<std::uint32_t, std::uint32_t>> cuts;
        for (const auto& [mouth, cut] : g.docked_mouths) {
            if (const std::uint32_t own = out.sprite(mouth); own != mouth) {
                cuts.emplace_back(own, cut);
            }
        }
        for (const auto& [mouth, cut] : cuts) {
            g.docked_mouths.emplace(mouth, g.atlas.append_copies(cut, 1));
        }
        for (const auto& [key, wide] : WideRoadTable(g.wide_roads).copies) {
            const std::uint32_t road = WideRoadTable::sprite_of(key);
            if (const std::uint32_t own = out.sprite(road); own != road) {
                g.wide_roads.copies.emplace(WideRoadTable::with_sprite(key, own), g.atlas.append_copies(wide, 1));
            }
        }
        return out;
    };
    if (south_source) {
        const std::uint32_t copy = g.atlas.sheet_base(*south_source);
        g.south = SouthTerrain{g.atlas.sheet_base(0), terrain_count, copy};
        g.seasonal_hit_aliases.push_back(SpriteHitMask::Alias{copy, terrain_count, 0, 1});
    } else if (last_south_source) {
        g.south = own_numbers();  // spring's
    }
    if (last_tropics_source) {
        if (!tropics_source) {
            g.tropics = own_numbers();  // summer's
        }
        g.seasonal_hit_aliases.push_back(
            SpriteHitMask::Alias{g.atlas.sheet_base(*last_tropics_source), terrain_count, 0, 1});
    }
    // Copies light their windows as the terrain does.
    const WindowLightTable lights = g.window_lights;
    for (const auto& [sprite, light] : lights) {
        for (const SouthTerrain& terrain : {g.south, g.tropics}) {
            if (const std::uint32_t copy = terrain.sprite(sprite); copy != sprite) {
                g.window_lights.emplace(copy, light);
            }
        }
    }
    if (last_source) {
        if (last_source != south_source) {
            g.seasonal_hit_aliases.push_back(
                SpriteHitMask::Alias{g.atlas.sheet_base(*last_source), terrain_count, 0, 1});
        }
        if (last_south_source && before == Season::Winter) {
            // SouthWinterSource keeps identical alpha; ChangedSource (Winter) may have empty sprites.
            g.seasonal_hit_aliases.push_back(
                SpriteHitMask::Alias{g.atlas.sheet_base(*last_south_source), terrain_count, 0, 1});
        }
        SeasonFade& fade = g.season_fade;
        fade.previous.assign(g.atlas.sprite_count(), SeasonFade::kNone);
        fade.turns.assign(g.atlas.sprite_count(), SeasonTurn::Even);
        const std::vector<SeasonTurn> turns =
            season_turns(options.season, terrain_count, options.sea_sprites, options.autumn_tones);
        const auto add = [&](std::uint32_t sprite, std::uint32_t last, SeasonTurn turn, bool always) {
            const AtlasRect& now = g.atlas.rect(sprite);
            const AtlasRect& then = g.atlas.rect(last);
            if (now.empty() || now.width != then.width || now.height != then.height ||
                (!always && g.atlas.same_picture(sprite, last))) {
                return;
            }
            fade.previous[sprite] = last;
            fade.turns[sprite] = turn;
        };
        const auto docks = flags(options.dock_sprites);
        const std::uint32_t own = g.atlas.sheet_base(0);
        const std::uint32_t last = g.atlas.sheet_base(*last_source);
        for (std::uint32_t i = 0; i < terrain_count; ++i) {
            // The docks' snow comes later (dock_snow_commands).
            add(own + i, last + i, turns[i], docks[i] && (dock_snow != nullptr || last_dock_snow != nullptr));
            if (last_south_source) {
                add(g.south.copy + i, g.atlas.sheet_base(*last_south_source) + i, turns[i], false);
            }
            if (last_tropics_source) {
                add(g.tropics.copy + i, g.atlas.sheet_base(*last_tropics_source) + i, turns[i], false);
            }
        }
        for (const auto& [mouth, cut] : g.docked_mouths) {
            const auto it = g.docked_mouths.find(fade.previous_of(mouth));
            if (it != g.docked_mouths.end()) {
                add(cut, it->second, fade.turns[mouth], false);
            }
        }
        for (const auto& [key, wide] : g.wide_roads.copies) {
            const std::uint32_t road = WideRoadTable::sprite_of(key);
            if (const std::uint32_t then = fade.previous_of(road); then != SeasonFade::kNone) {
                if (const auto it = g.wide_roads.copies.find(WideRoadTable::with_sprite(key, then));
                    it != g.wide_roads.copies.end()) {
                    add(wide, it->second, fade.turns[road], false);
                }
            }
        }
        for (const auto& [sprite, light] : WindowLightTable(g.window_lights)) {
            if (const std::uint32_t then = fade.previous_of(sprite); then != SeasonFade::kNone) {
                g.window_lights.emplace(then, light);
            }
        }
        if (last_dock_snow != nullptr && last_dock_source) {
            const std::uint32_t base = g.atlas.sheet_base(*last_dock_source);
            const DockSnowTable table = last_dock_snow->table(base);
            g.dock_snow.tile_width = table.tile_width;
            for (const auto& [dock, first] : table.first) {
                g.dock_snow.first.emplace(last + dock, first);
            }
            add_dock_aliases(base);
        }
    }

    if (created_static != nullptr) {
        *created_static = std::move(fresh_static);
    }
    if (reused_static_out != nullptr) {
        *reused_static_out = reusing;
    }
    return g;
}

}  // namespace

annokit::core::Result<WorldGraphics> load_world_graphics(const assets::GameDirectory& game,
                                                         const assets::Palette& palette, Zoom zoom,
                                                         std::span<const assets::FigureSheet> figure_sheets,
                                                         const GraphicsOptions& options, const BannerTable* banners,
                                                         const assets::FigureTable* figures) {
    return load_world_graphics_impl(game, palette, zoom, figure_sheets, options, banners, figures, nullptr, nullptr);
}

annokit::core::Result<PreparedGraphics> prepare_world_graphics(const assets::GameDirectory& game,
                                                               const assets::Palette& palette, Zoom zoom,
                                                               std::span<const assets::FigureSheet> figure_sheets,
                                                               const GraphicsOptions& options,
                                                               const BannerTable* banners,
                                                               const assets::FigureTable* figures) {
    const auto start = std::chrono::steady_clock::now();
    std::shared_ptr<StaticWorldGraphics> created_static;
    bool reused = false;
    auto graphics = load_world_graphics_impl(game, palette, zoom, figure_sheets, options, banners, figures,
                                             &created_static, &reused);
    if (!graphics) {
        return graphics.error();
    }
    PreparedGraphics p{std::move(graphics).value(), {}, 0, reused};
    if (options.cancel != nullptr && options.cancel->load(std::memory_order_relaxed)) {
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported, "cancelled");
    }
    // Buildings and units are picked by their visible pixels: keep the base hit mask covering
    // terrain + static sprites inside StaticWorldGraphics and build only the tiny seasonal overlay
    // (docked mouths, flowers, changed water) on top.
    std::shared_ptr<const SpriteHitMask> base_mask;
    if (p.graphics.static_base && p.graphics.static_base->hit_mask) {
        base_mask = p.graphics.static_base->hit_mask;
    } else if (created_static) {
        const auto static_end = static_cast<std::uint32_t>(created_static->atlas.sprite_count());
        auto built = std::make_shared<SpriteHitMask>(
            SpriteHitMask::build_range(p.graphics.atlas, 0, static_end, options.cancel));
        if (options.cancel != nullptr && options.cancel->load(std::memory_order_relaxed)) {
            return annokit::core::make_error(annokit::core::ErrorCode::Unsupported, "cancelled");
        }
        created_static->hit_mask = built;
        base_mask = std::move(built);
    }
    if (base_mask) {
        p.hit_mask = SpriteHitMask::build_overlay(std::move(base_mask), p.graphics.atlas,
                                                  p.graphics.seasonal_hit_aliases, options.cancel);
    } else {
        p.hit_mask = SpriteHitMask::build(p.graphics.atlas, 0, options.cancel);
    }
    if (options.cancel != nullptr && options.cancel->load(std::memory_order_relaxed)) {
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported, "cancelled");
    }
    p.ms = static_cast<std::uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
    return p;
}

}  // namespace o1602::render
