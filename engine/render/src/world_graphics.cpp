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

annokit::core::Result<WorldGraphics> load_world_graphics(const assets::GameDirectory& game,
                                                         const assets::Palette& palette, Zoom zoom,
                                                         std::span<const assets::FigureSheet> figure_sheets,
                                                         const GraphicsOptions& options, const BannerTable* banners,
                                                         const assets::FigureTable* figures) {
    struct Loaded {
        assets::FigureSheet id;
        assets::SpriteSheet sheet;
        bool derived;
    };
    std::vector<Loaded> loaded;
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

    auto terrain = load(assets::FigureSheet::Stadtfld, zoom);
    if (!terrain) {
        return annokit::core::make_error(annokit::core::ErrorCode::NotFound,
                                         sheet_path(assets::FigureSheet::Stadtfld, zoom) + " not found or invalid");
    }
    loaded.push_back(Loaded{assets::FigureSheet::Stadtfld, std::move(*terrain), false});
    for (const assets::FigureSheet id : figure_sheets) {
        if (id == assets::FigureSheet::Stadtfld) {
            continue;
        }
        if (auto sheet = load(id, zoom)) {
            loaded.push_back(Loaded{id, std::move(*sheet), false});
        } else if (options.derive_missing_sheets && zoom != Zoom::Large) {
            const auto larger = static_cast<Zoom>(static_cast<int>(zoom) - 1);
            if (auto big = load(id, larger)) {
                loaded.push_back(Loaded{id, std::move(*big), true});
            }
        }
    }

    // Sources refer to the loaded sheets, which must not move from here on.
    std::vector<std::unique_ptr<SpriteSource>> sources;
    std::vector<const SpriteSource*> pointers;
    for (const Loaded& l : loaded) {
        if (l.derived) {
            sources.push_back(std::make_unique<HalfSizeSource>(l.sheet, palette));
        } else {
            sources.push_back(std::make_unique<SheetSource>(l.sheet, palette));
        }
        pointers.push_back(sources.back().get());
    }
    const RiverHolesSource whole_rivers(*pointers.front(), options.river_sprites);
    pointers.front() = &whole_rivers;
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
    std::vector<std::unique_ptr<PackageImageSource>> package_sources;
    PlacedSources terrain_with_packages;
    std::optional<RedirectedSprites> redirected;
    pointers.front() = with_packages(*pointers.front(), zoom, terrain_with_packages, package_sources, redirected);
    // Tinted player flags after all sheets: one block of frames per banner with a tinted flag.
    std::vector<std::optional<std::uint32_t>> flag_slot;  // block index per banner
    std::size_t flag_source = pointers.size();
    if (banners != nullptr && banners->flag_template()) {
        const SpriteSource* ship = nullptr;
        for (std::size_t i = 0; i < loaded.size(); ++i) {
            if (loaded[i].id == assets::FigureSheet::Ship) {
                ship = sources[i].get();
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
            sources.push_back(std::make_unique<TintedFlagSource>(*ship, t.gfx, t.frames, colours, t.from_original));
            pointers.push_back(sources.back().get());
        }
    }
    // The packages' flags (flags.toml): a source of their own per banner that has one, its frames
    // whole (a flag hangs from its top row), tinted in the banner's colour if it is a template.
    std::vector<std::pair<std::size_t, std::size_t>> package_flag_at;  // banner, source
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
            sources.push_back(std::move(image));
            if (flag->tint) {
                sources.push_back(std::make_unique<TintedFlagSource>(*frames, 0, assets::kFlagFrames,
                                                                     std::vector{banner->colour}, false));
            } else {
                sources.push_back(std::make_unique<PlacedSources>());
                static_cast<PlacedSources&>(*sources.back()).place(0, *frames);
            }
            package_flag_at.emplace_back(b, pointers.size());
            pointers.push_back(sources.back().get());
        }
    }
    // Tinted units after that: one block per banner whose units have no drawn variant.
    std::vector<std::optional<std::uint32_t>> unit_slot;
    std::size_t unit_source = pointers.size();
    std::vector<UnitImageGroup> unit_groups;
    if (banners != nullptr && figures != nullptr) {
        const SpriteSource* soldat = nullptr;
        for (std::size_t i = 0; i < loaded.size(); ++i) {
            if (loaded[i].id == assets::FigureSheet::Soldat) {
                soldat = sources[i].get();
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
            sources.push_back(std::move(source));
            pointers.push_back(sources.back().get());
        }
    }
    // Package units on the terrain sheet: drawn as tint templates for every banner, or with a
    // block per colour, whose template is made like the original's for banners without a variant.
    const SpriteSource& terrain_source = *pointers.front();
    const auto in_terrain = [&](std::uint64_t first, std::uint64_t n) { return first + n <= terrain_source.count(); };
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
        return std::any_of(template_groups.begin(), template_groups.end(),
                           [&](const UnitImageGroup& g) { return sprite >= g.first && sprite < g.first + g.stride; });
    };
    std::size_t template_source = pointers.size();
    if (banners != nullptr && !template_groups.empty()) {
        std::vector<assets::Rgba> colours;
        for (const Banner& b : banners->banners()) {
            colours.push_back(b.colour);
        }
        sources.push_back(std::make_unique<TintedTemplateSource>(terrain_source, template_groups, colours));
        pointers.push_back(sources.back().get());
        std::uint32_t offset = 0;
        for (UnitImageGroup& g : template_groups) {  // same layout as in the source
            g.offset = offset;
            offset += g.stride;
        }
    }
    std::vector<UnitImageGroup> package_groups;
    std::size_t package_source = pointers.size();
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
            sources.push_back(
                std::make_unique<TintedUnitSource>(terrain_source, package_groups, variant_colours, colours));
            pointers.push_back(sources.back().get());
            std::uint32_t offset = 0;
            for (UnitImageGroup& g : package_groups) {
                g.offset = offset;
                offset += g.stride;
            }
        }
    }
    // Dithered shadows and smoke last (classic graphics): two blocks per sheet.
    std::vector<std::pair<std::size_t, std::size_t>> dithered;  // loaded sheet, source
    for (std::size_t i = 0; i < loaded.size() && options.dither; ++i) {
        if (loaded[i].id == assets::FigureSheet::Schatten || loaded[i].id == assets::FigureSheet::Effekte) {
            dithered.emplace_back(i, pointers.size());
            sources.push_back(std::make_unique<DitheredSource>(*sources[i]));
            pointers.push_back(sources.back().get());
        }
    }
    // The lit windows, found in the summer colours: snow could hide the panes.
    const WindowLightSource* window_lights = nullptr;
    std::size_t window_source = pointers.size();
    // The windows are found in the largest pictures, so every zoom level lights the same ones.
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
            large = with_packages(*large_terrain, Zoom::Large, large_with_packages, large_packages, large_redirected);
        }
    }
    if (!options.lit_sprites.empty()) {
        auto source = std::make_unique<WindowLightSource>(*pointers.front(), options.lit_sprites,
                                                          options.dark_glass_sprites, WindowRules{}, large,
                                                          large != nullptr ? 1U << static_cast<unsigned>(zoom) : 1U,
                                                          options.painted_light_sprites, options.lit_buildings);
        window_lights = source.get();
        sources.push_back(std::move(source));
        pointers.push_back(sources.back().get());
        sources.push_back(std::make_unique<FireGlowSource>(zoom));
        pointers.push_back(sources.back().get());
    }
    const auto cancelled = [&options] {
        return options.cancel != nullptr && options.cancel->load(std::memory_order_relaxed);
    };
    if (cancelled()) {
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported, "cancelled");
    }
    // The terrain in the colours of the season (Open1602); what is made from it above keeps its own.
    const SpriteSource* summer = pointers.front();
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
    const auto add_season = [&](Season season) {
        sources.push_back(std::make_unique<SeasonSource>(
            *summer, season, flags(options.nature_sprites), flags(options.ground_sprites),
            flags(options.forest_sprites), static_cast<std::uint32_t>(zoom), flags(bare), flags(options.wall_sprites),
            options.autumn_tones, options.building_pictures));
        return sources.back().get();
    };
    if (options.season != Season::Summer) {
        pointers.front() = add_season(options.season);
    }
    // The docks' snow, in pictures of their own (winter only).
    const DockSnowSource* dock_snow = nullptr;
    const std::size_t dock_source = pointers.size();
    if (options.season == Season::Winter && !options.dock_sprites.empty()) {
        auto source =
            std::make_unique<DockSnowSource>(*pointers.front(), options.dock_sprites, static_cast<std::uint32_t>(zoom));
        dock_snow = source.get();
        sources.push_back(std::move(source));
        pointers.push_back(sources.back().get());
    }
    // The southern islands' terrain in winter: summer's, with winter's water (no snow in the tropics);
    // in autumn summer's own (the tropics know no autumn).
    const std::size_t south_source = pointers.size();
    if (options.season == Season::Winter) {
        sources.push_back(std::make_unique<SouthWinterSource>(*summer, flags(options.nature_sprites)));
        pointers.push_back(sources.back().get());
    } else if (options.season == Season::Autumn) {
        pointers.push_back(summer);
    }
    // The season before, for the soft change: its terrain, the southern islands' and its docks' snow.
    const Season before = season_before(options.season);
    std::size_t last_source = 0;        // 0: none
    std::size_t last_south_source = 0;  // 0: the southern islands looked as the others or do not change
    std::size_t last_dock_source = 0;
    const DockSnowSource* last_dock_snow = nullptr;
    if (options.fade_season) {
        if (options.season == Season::Autumn) {
            last_source = south_source;  // summer's own, there already
        } else {
            last_source = pointers.size();
            pointers.push_back(add_season(before));
        }
        if (options.season == Season::Winter) {
            // Only the water changes there.
            last_south_source = pointers.size();
            sources.push_back(
                std::make_unique<ChangedSource>(*summer, *pointers[south_source], flags(options.nature_sprites)));
            pointers.push_back(sources.back().get());
        } else if (before == Season::Winter) {
            last_south_source = pointers.size();
            sources.push_back(std::make_unique<SouthWinterSource>(*summer, flags(options.nature_sprites)));
            pointers.push_back(sources.back().get());
            if (!options.dock_sprites.empty()) {
                last_dock_source = pointers.size();
                auto source = std::make_unique<DockSnowSource>(*pointers[last_source], options.dock_sprites,
                                                               static_cast<std::uint32_t>(zoom));
                last_dock_snow = source.get();
                sources.push_back(std::move(source));
                pointers.push_back(sources.back().get());
            }
        }
    }
    // The river mouths cut for a dock behind them, also in the southern islands' colours.
    std::vector<std::pair<std::size_t, const DockedMouthSource*>> docked_mouths;  // terrain, source
    if (!options.mouth_sprites.empty() && !options.dock_sprites.empty()) {
        std::vector<std::size_t> terrains{0};
        if (options.season == Season::Winter || options.season == Season::Autumn) {
            terrains.push_back(south_source);
        }
        for (const std::size_t last : {last_source, last_south_source}) {
            if (last != 0 && std::find(terrains.begin(), terrains.end(), last) == terrains.end()) {
                terrains.push_back(last);
            }
        }
        for (const std::size_t terrain_at : terrains) {
            auto source = std::make_unique<DockedMouthSource>(*pointers[terrain_at], options.mouth_sprites,
                                                              options.dock_sprites.front().first);
            docked_mouths.emplace_back(terrain_at, source.get());
            sources.push_back(std::move(source));
            pointers.push_back(sources.back().get());
        }
    }
    const std::size_t docked_source = pointers.size() - docked_mouths.size();
    const FlowerSource* flowers = nullptr;
    const std::size_t flower_source = pointers.size();
    if (options.season == Season::Spring || (options.season == Season::Summer && options.fade_season)) {
        auto source = std::make_unique<FlowerSource>(zoom, options.fade_season);
        flowers = source.get();
        sources.push_back(std::move(source));
        pointers.push_back(sources.back().get());
    }
    if (cancelled()) {
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported, "cancelled");
    }
    auto atlas = SpriteAtlas::build(
        std::span<const SpriteSource* const>(pointers), options.page_size, options.cancel,
        options.indexed_pages ? std::span<const assets::Rgba>(palette.colours()) : std::span<const assets::Rgba>());
    if (!atlas) {
        return atlas.error();
    }
    WorldGraphics g{std::move(atlas).value(), {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}};
    for (std::size_t i = 0; i < loaded.size(); ++i) {
        const auto k = static_cast<std::size_t>(loaded[i].id);
        g.base[k] = g.atlas.sheet_base(i);
        g.derived[k] = loaded[i].derived;
    }
    if (flag_source < pointers.size()) {
        const std::uint32_t base = g.atlas.sheet_base(flag_source);
        const std::uint32_t frames = banners->flag_template()->frames;
        for (const auto& slot : flag_slot) {
            g.banner_flags.push_back(slot ? std::optional<std::uint32_t>(base + *slot * frames) : std::nullopt);
        }
    }
    if (!package_flag_at.empty()) {
        g.banner_flags.resize(banners->size());
        g.package_flags.resize(banners->size());
        for (const auto& [banner, source] : package_flag_at) {
            g.banner_flags[banner] = g.atlas.sheet_base(source);
            g.package_flags[banner] = true;
        }
    }
    if (unit_source < pointers.size()) {
        const std::uint32_t base = g.atlas.sheet_base(unit_source);
        g.unit_tint.groups = unit_groups;
        for (const UnitImageGroup& group : unit_groups) {
            g.unit_tint.block_size += group.stride;
        }
        for (const auto& slot : unit_slot) {
            g.unit_tint.banner_base.push_back(slot ? std::optional<std::uint32_t>(base + *slot * g.unit_tint.block_size)
                                                   : std::nullopt);
        }
    }
    if (package_source < pointers.size()) {
        const std::uint32_t base = g.atlas.sheet_base(package_source);
        g.package_unit_tint.groups = package_groups;
        for (const UnitImageGroup& group : package_groups) {
            g.package_unit_tint.block_size += group.stride;
        }
        std::uint32_t slot = 0;
        for (const Banner& b : banners->banners()) {
            if (!b.unit_variant && b.flag == FlagStyle::Tinted) {
                g.package_unit_tint.banner_base.emplace_back(base + slot++ * g.package_unit_tint.block_size);
            } else {
                g.package_unit_tint.banner_base.emplace_back(std::nullopt);
            }
        }
    }
    if (template_source < pointers.size() && !template_groups.empty()) {
        const std::uint32_t base = g.atlas.sheet_base(template_source);
        g.template_tint.groups = template_groups;
        for (const UnitImageGroup& group : template_groups) {
            g.template_tint.block_size += group.stride;
        }
        for (std::size_t b = 0; b < banners->banners().size(); ++b) {
            g.template_tint.banner_base.emplace_back(base + static_cast<std::uint32_t>(b) * g.template_tint.block_size);
        }
    }
    for (const auto& [sheet, source] : dithered) {
        g.dither.sheets.push_back(
            DitheredSheet{g.atlas.sheet_base(sheet), pointers[sheet]->count(), g.atlas.sheet_base(source)});
    }
    g.season = options.season;
    if (window_lights != nullptr) {
        g.window_lights = window_lights->table(g.atlas.sheet_base(window_source));
        g.fire_glow = g.atlas.sheet_base(window_source + 1);
    }
    if (flowers != nullptr) {
        g.flowers = flowers->table(g.atlas.sheet_base(flower_source), options.season);
    }
    if (dock_snow != nullptr) {
        g.dock_snow = dock_snow->table(g.atlas.sheet_base(dock_source));
    }
    for (std::size_t k = 0; k < docked_mouths.size(); ++k) {
        const auto& [terrain_at, source] = docked_mouths[k];
        source->add_to(g.docked_mouths, g.atlas.sheet_base(terrain_at), g.atlas.sheet_base(docked_source + k));
    }
    if (options.season == Season::Winter || options.season == Season::Autumn) {
        g.south = SouthTerrain{g.atlas.sheet_base(0), summer->count(), g.atlas.sheet_base(south_source)};
    } else if (last_south_source != 0) {
        // Spring's pictures under numbers of their own, as the southern islands' last ones differ.
        g.south = SouthTerrain{g.atlas.sheet_base(0), summer->count(),
                               g.atlas.append_copies(g.atlas.sheet_base(0), summer->count())};
        std::vector<std::pair<std::uint32_t, std::uint32_t>> cuts;
        for (const auto& [mouth, cut] : g.docked_mouths) {
            if (const std::uint32_t copy = g.south.sprite(mouth); copy != mouth) {
                cuts.emplace_back(copy, cut);
            }
        }
        for (const auto& [mouth, cut] : cuts) {
            g.docked_mouths.emplace(mouth, g.atlas.append_copies(cut, 1));
        }
    }
    // Copies light their windows as the terrain does.
    const WindowLightTable lights = g.window_lights;
    for (const auto& [sprite, light] : lights) {
        if (const std::uint32_t copy = g.south.sprite(sprite); copy != sprite) {
            g.window_lights.emplace(copy, light);
        }
    }
    if (last_source != 0) {
        SeasonFade& fade = g.season_fade;
        fade.previous.assign(g.atlas.sprite_count(), SeasonFade::kNone);
        fade.turns.assign(g.atlas.sprite_count(), SeasonTurn::Even);
        const std::vector<SeasonTurn> turns =
            season_turns(options.season, summer->count(), options.sea_sprites, options.autumn_tones);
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
        const std::uint32_t last = g.atlas.sheet_base(last_source);
        for (std::uint32_t i = 0; i < summer->count(); ++i) {
            // The docks' snow comes later (dock_snow_commands).
            add(own + i, last + i, turns[i], docks[i] && (dock_snow != nullptr || last_dock_snow != nullptr));
            if (last_south_source != 0) {
                add(g.south.copy + i, g.atlas.sheet_base(last_south_source) + i, turns[i], false);
            }
        }
        for (const auto& [mouth, cut] : g.docked_mouths) {
            const auto it = g.docked_mouths.find(fade.previous_of(mouth));
            if (it != g.docked_mouths.end()) {
                add(cut, it->second, fade.turns[mouth], false);
            }
        }
        for (const auto& [sprite, light] : WindowLightTable(g.window_lights)) {
            if (const std::uint32_t then = fade.previous_of(sprite); then != SeasonFade::kNone) {
                g.window_lights.emplace(then, light);
            }
        }
        if (last_dock_snow != nullptr) {
            const DockSnowTable table = last_dock_snow->table(g.atlas.sheet_base(last_dock_source));
            g.dock_snow.tile_width = table.tile_width;
            for (const auto& [dock, first] : table.first) {
                g.dock_snow.first.emplace(last + dock, first);
            }
        }
    }
    return g;
}

annokit::core::Result<PreparedGraphics> prepare_world_graphics(const assets::GameDirectory& game,
                                                               const assets::Palette& palette, Zoom zoom,
                                                               std::span<const assets::FigureSheet> figure_sheets,
                                                               const GraphicsOptions& options,
                                                               const BannerTable* banners,
                                                               const assets::FigureTable* figures) {
    const auto start = std::chrono::steady_clock::now();
    auto graphics = load_world_graphics(game, palette, zoom, figure_sheets, options, banners, figures);
    if (!graphics) {
        return graphics.error();
    }
    PreparedGraphics p{std::move(graphics).value(), {}, 0};
    if (options.cancel != nullptr && options.cancel->load(std::memory_order_relaxed)) {
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported, "cancelled");
    }
    // Buildings and units are picked by their visible pixels: every sprite keeps a mask, the
    // terrain sheet's (buildings, also those of mods) as the figures'.
    p.hit_mask = SpriteHitMask::build(p.graphics.atlas, 0);
    p.ms = static_cast<std::uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
    return p;
}

}  // namespace o1602::render
