// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/field_picture.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "o1602/assets/sprite_sheet.hpp"
#include "o1602/render/world_graphics.hpp"

namespace o1602::render {

IconPixels terrain_picture(const assets::GameDirectory& game, const assets::Palette& palette,
                           std::span<const assets::PackageImage> images,
                           std::span<const assets::SpriteRedirect> redirects, std::uint32_t sprite) {
    IconPixels out;
    for (const assets::SpriteRedirect& r : redirects) {
        if (sprite >= r.from && sprite - r.from < r.count) {
            sprite = r.to + (sprite - r.from);
            break;
        }
    }
    const auto take = [&](const SpriteSource& source, std::uint32_t i) {
        source.size(i, out.width, out.height);
        if (!source.pixels(i, out.rgba)) {
            out = IconPixels{};
            out.error = "sprite " + std::to_string(sprite) + " cannot be read";
        }
    };
    for (const assets::PackageImage& image : images) {
        if (sprite >= image.first && sprite - image.first < image.count) {
            const PackageImageSource source(image, 0);
            take(source, sprite - image.first);
            return out;
        }
    }
    const std::string name = sheet_path(assets::FigureSheet::Stadtfld, Zoom::Large);
    const auto path = game.resolve(name);
    if (!path) {
        out.error = name + " not found";
        return out;
    }
    const auto sheet = assets::SpriteSheet::load(*path);
    if (!sheet) {
        out.error = name + ": " + sheet.error().message;
        return out;
    }
    take(SheetSource(*sheet, palette), sprite);
    return out;
}

IconPixels field_button(const IconPixels& tile, bool pressed) {
    constexpr std::int32_t kWidth = kFieldButtonWidth;
    constexpr std::int32_t kHeight = kFieldButtonHeight;
    constexpr std::int32_t kTile = 64;    // the tile's diamond: 64 x 31 pixels
    constexpr std::int32_t kLeft = 1;     // room for the outline
    constexpr std::int32_t kMiddle = 46;  // the row through the diamond's left and right corner
    constexpr std::int32_t kEdge = 4;     // the turf's height
    constexpr std::int32_t kShadow = 8;   // the shadow lies so far right and down
    constexpr assets::Rgba kTurf{20, 62, 8, 255};
    constexpr assets::Rgba kShade{40, 30, 20, 120};
    constexpr assets::Rgba kOutline{255, 235, 90, 255};

    IconPixels out;
    out.width = kFieldButtonWidth;
    out.height = kFieldButtonHeight;
    out.rgba.assign(std::size_t{out.width} * out.height * 4, 0);
    const auto at = [&](std::int32_t x, std::int32_t y) {
        return &out.rgba[(static_cast<std::size_t>(y) * out.width + static_cast<std::size_t>(x)) * 4];
    };
    const auto set = [&](std::int32_t x, std::int32_t y, const assets::Rgba& c) {
        if (x >= 0 && y >= 0 && x < kWidth && y < kHeight) {
            std::uint8_t* p = at(x, y);
            p[0] = c.r;
            p[1] = c.g;
            p[2] = c.b;
            p[3] = c.a;
        }
    };
    // Half the diamond's height in a column.
    const auto reach = [](std::int32_t x) { return std::min(x, kTile - 1 - x) / 2; };
    for (std::int32_t x = 0; x < kTile; ++x) {
        for (std::int32_t dy = -reach(x); dy <= reach(x); ++dy) {
            set(kLeft + x + kShadow, kMiddle + dy + kShadow, kShade);
        }
    }
    for (std::int32_t x = 0; x < kTile; ++x) {
        for (std::int32_t dy = -reach(x); dy <= reach(x) + kEdge; ++dy) {
            set(kLeft + x, kMiddle + dy, kTurf);
        }
    }
    // The tile's bottom row on the diamond's, its middle on the diamond's middle.
    const auto w = static_cast<std::int32_t>(tile.width);
    const auto h = static_cast<std::int32_t>(tile.height);
    if (tile.rgba.size() >= std::size_t{tile.width} * tile.height * 4) {
        for (std::int32_t y = 0; y < h; ++y) {
            for (std::int32_t x = 0; x < w; ++x) {
                const std::uint8_t* p =
                    &tile.rgba[(static_cast<std::size_t>(y) * tile.width + static_cast<std::size_t>(x)) * 4];
                const std::int32_t to_x = x + (kTile - w) / 2;
                if (p[3] >= 128 && to_x >= 0 && to_x < kTile) {
                    set(kLeft + to_x, kMiddle + kTile / 4 - h + y, assets::Rgba{p[0], p[1], p[2], 255});
                }
            }
        }
    }
    if (pressed) {
        const std::vector<std::uint8_t> before = out.rgba;
        const auto solid = [&](std::int32_t x, std::int32_t y) {
            return x >= 0 && y >= 0 && x < kWidth && y < kHeight &&
                   before[(static_cast<std::size_t>(y) * out.width + static_cast<std::size_t>(x)) * 4 + 3] == 255;
        };
        for (std::int32_t y = 0; y < kHeight; ++y) {
            for (std::int32_t x = 0; x < kWidth; ++x) {
                if (!solid(x, y) && (solid(x - 1, y) || solid(x + 1, y) || solid(x, y - 1) || solid(x, y + 1))) {
                    set(x, y, kOutline);
                }
            }
        }
    }
    return out;
}

}  // namespace o1602::render
