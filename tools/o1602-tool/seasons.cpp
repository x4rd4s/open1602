// SPDX-License-Identifier: GPL-3.0-or-later
//
// o1602-tool: the buildings' pictures in summer and in another season, for checking the seasons'
// colours (snow on the roofs in winter).

#include "o1602/render/seasons.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <set>
#include <span>
#include <string>
#include <system_error>
#include <vector>

#include "tool.hpp"

#include "annokit/core/png_writer.hpp"

#include "o1602/assets/building_looks.hpp"
#include "o1602/assets/building_table.hpp"
#include "o1602/assets/game_directory.hpp"
#include "o1602/assets/sprite_sheet.hpp"
#include "o1602/render/island_renderer.hpp"
#include "o1602/render/sprite_source.hpp"

namespace o1602::tool {

int cmd_season_sheet(const Args& args) {
    if (args.positional.size() != 1) {
        return usage();
    }
    auto game = assets::GameDirectory::from_environment();
    if (!game) {
        return fail(game.error());
    }
    auto buildings = assets::BuildingTable::load(*game);
    if (!buildings) {
        return fail(buildings.error());
    }
    const auto zoom = static_cast<std::uint32_t>(std::min<std::size_t>(args.number("--zoom").value_or(0), 2));
    const auto season = static_cast<render::Season>(std::min<std::size_t>(args.number("--season").value_or(3), 3));
    const auto sheet_path = game->resolve(render::terrain_sheet_path(static_cast<render::Zoom>(zoom)));
    const auto palette_path = game->resolve(render::kTerrainPalettePath);
    if (!sheet_path || !palette_path) {
        return fail(annokit::core::make_error(annokit::core::ErrorCode::NotFound, "stadtfld.bsh or .col not found"));
    }
    auto sheet = assets::SpriteSheet::load(*sheet_path);
    if (!sheet) {
        return fail(sheet.error());
    }
    auto palette = assets::Palette::load(*palette_path);
    if (!palette) {
        return fail(palette.error());
    }
    const render::SheetSource source(*sheet, *palette);
    const auto flags = [&](const std::vector<std::pair<std::uint32_t, std::uint32_t>>& ranges) {
        std::vector<bool> out(source.count(), false);
        for (const auto& [first, n] : ranges) {
            for (std::uint64_t i = first; i < std::uint64_t{first} + n && i < out.size(); ++i) {
                out[i] = true;
            }
        }
        return out;
    };
    const std::vector<bool> nature = flags(render::nature_sprites(*buildings));
    const auto docks = render::dock_sprites(*buildings);
    std::vector<render::Leaves> leaves(source.count(), render::Leaves::Green);
    const auto trees = render::autumn_trees(*buildings);
    for (std::size_t k = 0; k < trees.size(); ++k) {
        const std::vector<bool> turns = flags(trees[k]);
        for (std::size_t i = 0; i < leaves.size(); ++i) {
            leaves[i] = turns[i] ? static_cast<render::Leaves>(k + 1) : leaves[i];
        }
    }
    auto bare = render::road_sprites(*buildings);  // no snow on roofs: the roads and the docks
    bare.insert(bare.end(), docks.begin(), docks.end());
    const render::SeasonSource seasoned(source, season, nature, flags(render::ground_sprites(*buildings)),
                                        flags(render::forest_sprites(*buildings)), zoom, flags(bare),
                                        flags(render::wall_sprites(*buildings)), leaves);
    const bool only_nature = args.flag("--nature");  // the nature's sprites instead (fields, forest, coast)
    const fs::path out_dir(args.positional[0]);
    std::error_code ec;
    fs::create_directories(out_dir, ec);
    if (ec) {
        return fail(annokit::core::make_error(annokit::core::ErrorCode::IoError, "cannot create " + out_dir.string()));
    }

    // One picture per building that is no nature (with --nature: per nature's one): its sprites side by side, above in
    // summer, below in the season.
    std::set<std::uint32_t> done;  // first sprites (several ids share pictures)
    std::vector<std::uint8_t> top;
    std::vector<std::uint8_t> below;
    for (const assets::BuildingType& b : buildings->types()) {
        const std::uint64_t count = assets::building_sprite_count(b);
        if (count == 0 || b.gfx >= nature.size() || nature[b.gfx] != only_nature || !done.insert(b.gfx).second) {
            continue;
        }
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        for (std::uint64_t i = 0; i < count; ++i) {
            std::uint32_t w = 0;
            std::uint32_t h = 0;
            source.size(static_cast<std::uint32_t>(b.gfx + i), w, h);
            width += w + 2;
            height = std::max(height, h);
        }
        if (width == 0 || height == 0) {
            continue;
        }
        std::vector<std::uint8_t> image(std::size_t{width} * (height * 2 + 2) * 4, 0);
        std::uint32_t at = 0;
        for (std::uint64_t i = 0; i < count; ++i) {
            const auto sprite = static_cast<std::uint32_t>(b.gfx + i);
            std::uint32_t w = 0;
            std::uint32_t h = 0;
            source.size(sprite, w, h);
            if (w == 0 || h == 0 || !source.pixels(sprite, top) || !seasoned.pixels(sprite, below)) {
                continue;
            }
            for (std::uint32_t y = 0; y < h; ++y) {
                const std::size_t p = std::size_t{y} * w * 4;
                std::copy_n(&top[p], w * 4, &image[(std::size_t{y} * width + at) * 4]);
                std::copy_n(&below[p], w * 4, &image[(std::size_t{y + height + 2} * width + at) * 4]);
            }
            at += w + 2;
        }
        const fs::path out = out_dir / (std::to_string(b.id) + ".png");
        if (auto status = annokit::core::write_png_rgba(out, width, height * 2 + 2, image); !status) {
            return fail(status.error());
        }
    }
    std::printf("%zu buildings -> %s\n", done.size(), out_dir.string().c_str());
    if (season != render::Season::Winter || docks.empty() || only_nature) {
        return 0;
    }

    // docks.png: a field of 6 x 6 docks (the first dock sprite) as the map draws them, in summer and
    // beside it in winter, each in the picture of its place (dock_snow_commands).
    const render::DockSnowSource dock_snow(seasoned, docks, zoom);
    const render::DockSnowTable table = dock_snow.table(0);
    const std::uint32_t dock = docks.front().first;
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    source.size(dock, w, h);
    const std::int32_t tw = table.tile_width;
    constexpr std::int32_t kSide = 6;
    const auto field_w = static_cast<std::uint32_t>(kSide * tw) + w;
    const auto field_h = static_cast<std::uint32_t>(kSide * tw / 2) + h;
    std::vector<std::uint8_t> image(std::size_t{field_w} * 2 * field_h * 4, 0);
    for (std::int32_t row = 0; row < 2 * kSide - 1; ++row) {  // back to front
        for (std::int32_t a = 0; a < kSide; ++a) {
            const std::int32_t b = row - a;
            if (b < 0 || b >= kSide) {
                continue;
            }
            render::DrawCommand c;
            c.sprite = dock;
            c.x = (a - b) * tw / 2;
            c.y = (a + b) * tw / 4;
            render::dock_snow_commands(std::span<render::DrawCommand>(&c, 1), table);
            for (const bool winter : {false, true}) {
                if (!(winter ? dock_snow.pixels(c.sprite, top) : source.pixels(dock, top))) {
                    continue;
                }
                const auto ox = static_cast<std::uint32_t>(c.x + (kSide - 1) * tw / 2) + (winter ? field_w : 0);
                const auto oy = static_cast<std::uint32_t>(c.y);
                for (std::uint32_t y = 0; y < h; ++y) {
                    for (std::uint32_t x = 0; x < w; ++x) {
                        const std::size_t p = (std::size_t{y} * w + x) * 4;
                        if (top[p + 3] != 0) {
                            std::copy_n(&top[p], 4, &image[(std::size_t{oy + y} * field_w * 2 + ox + x) * 4]);
                        }
                    }
                }
            }
        }
    }
    if (auto status = annokit::core::write_png_rgba(out_dir / "docks.png", field_w * 2, field_h, image); !status) {
        return fail(status.error());
    }
    return 0;
}

}  // namespace o1602::tool
