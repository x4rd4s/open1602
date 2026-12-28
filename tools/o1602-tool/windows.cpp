// SPDX-License-Identifier: GPL-3.0-or-later
//
// o1602-tool: the windows found in the pictures of the lit buildings, for checking the rules.

#include "o1602/render/windows.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <set>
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
#include "o1602/render/world_renderer.hpp"

namespace o1602::tool {

int cmd_window_sheet(const Args& args) {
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
    // The windows are found in the largest pictures; the smaller zoom levels take them from there.
    const auto sheet_path = game->resolve(render::terrain_sheet_path(render::Zoom::Large));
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
    render::WindowRules rules;
    const render::WindowRules dark_rules = render::dark_glass_rules(rules);
    const auto dark_glass = render::dark_glass_sprites(*buildings);
    const render::WindowRules framed_rules = render::framed_glass_rules(rules);
    const auto framed_glass = render::framed_glass_sprites(*buildings);
    const fs::path out_dir(args.positional[0]);
    std::error_code ec;
    fs::create_directories(out_dir, ec);
    if (ec) {
        return fail(annokit::core::make_error(annokit::core::ErrorCode::IoError, "cannot create " + out_dir.string()));
    }

    // One picture per lit building: its sprites side by side, above as they are, below with the
    // windows found in magenta.
    std::set<std::uint32_t> done;  // first sprites (several ids share pictures)
    std::size_t total = 0;
    std::vector<std::uint8_t> rgba;
    for (const assets::BuildingType& b : buildings->types()) {
        if (!render::lit_at_night(b) || !done.insert(b.gfx).second) {
            continue;
        }
        const std::uint64_t count = assets::building_sprite_count(b);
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
        std::size_t windows = 0;
        std::uint32_t at = 0;
        for (std::uint64_t i = 0; i < count; ++i) {
            const auto sprite = static_cast<std::uint32_t>(b.gfx + i);
            std::uint32_t w = 0;
            std::uint32_t h = 0;
            source.size(sprite, w, h);
            if (w == 0 || h == 0 || !source.pixels(sprite, rgba)) {
                continue;
            }
            std::uint16_t panes = 0;
            const auto in = [&](const auto& ranges) {
                return std::any_of(ranges.begin(), ranges.end(), [&](const auto& r) {
                    return sprite >= r.first && std::uint64_t{sprite} < std::uint64_t{r.first} + r.second;
                });
            };
            const auto& used = in(framed_glass) ? framed_rules : in(dark_glass) ? dark_rules : rules;
            const auto ids = render::find_windows(rgba, w, h, used, panes);
            windows += panes;
            for (std::uint32_t y = 0; y < h; ++y) {
                for (std::uint32_t x = 0; x < w; ++x) {
                    const std::size_t p = std::size_t{y} * w + x;
                    std::uint8_t* top = &image[(std::size_t{y} * width + at + x) * 4];
                    std::uint8_t* below = &image[(std::size_t{y + height + 2} * width + at + x) * 4];
                    std::copy_n(&rgba[p * 4], 4, top);
                    std::copy_n(&rgba[p * 4], 4, below);
                    if (ids[p] != 0) {
                        below[0] = 255;
                        below[1] = 0;
                        below[2] = 255;
                    }
                }
            }
            at += w + 2;
        }
        total += windows;
        const fs::path out = out_dir / (std::to_string(b.id) + ".png");
        if (auto status = annokit::core::write_png_rgba(out, width, height * 2 + 2, image); !status) {
            return fail(status.error());
        }
        std::printf("%u (kind %d): %llu sprites, %zu windows -> %s\n", b.id, b.prod_kind,
                    static_cast<unsigned long long>(count), windows, out.string().c_str());
    }
    std::printf("%zu buildings, %zu windows\n", done.size(), total);
    return 0;
}

}  // namespace o1602::tool
