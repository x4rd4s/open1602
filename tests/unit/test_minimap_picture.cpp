// SPDX-License-Identifier: GPL-3.0-or-later
// The minimap's picture (engine/app/menus/src/minimap_picture.hpp): which colour a pixel shows, and that
// shrinking only the changed rows gives the same as shrinking all of them.

#include <cstdint>
#include <utility>
#include <vector>

#include "../test_framework.hpp"
#include "minimap_picture.hpp"

using o1602::app::MinimapPicture;

namespace {

constexpr MinimapPicture::Colour kLand{10, 20, 30, 255};
constexpr MinimapPicture::Colour kRed{200, 0, 0, 255};
constexpr MinimapPicture::Colour kWater{0, 0, 0, 1};

std::vector<std::uint8_t> pixel(const MinimapPicture& p, std::size_t i) {
    return {p.small().begin() + static_cast<std::ptrdiff_t>(i * 4),
            p.small().begin() + static_cast<std::ptrdiff_t>(i * 4 + 4)};
}

}  // namespace

TEST_CASE("minimap picture: a pixel shows its last land tile where land outweighs water") {
    MinimapPicture p;
    p.reset(8, 4);
    CHECK(p.set(0, 0, kLand));
    CHECK(!p.set(0, 0, kLand));  // the same colour: nothing changed
    CHECK(p.set(1, 1, kRed));
    CHECK(p.set(4, 0, kLand));
    CHECK(p.set(5, 0, kWater));  // as much water as land
    p.shrink(2, 1);
    CHECK(pixel(p, 0) == std::vector<std::uint8_t>({200, 0, 0, 255}));
    CHECK(pixel(p, 1) == std::vector<std::uint8_t>({0, 0, 0, 0}));
    CHECK(p.at(1, 1) == kRed);
    // The water dries up, the land sinks.
    p.set(5, 0, {});
    p.set(0, 0, {});
    p.set(1, 1, {});
    p.shrink(2, 1);
    CHECK(pixel(p, 0) == std::vector<std::uint8_t>({0, 0, 0, 0}));
    CHECK(pixel(p, 1) == std::vector<std::uint8_t>({10, 20, 30, 255}));
}

TEST_CASE("minimap picture: the changed rows alone give the same picture as all of them") {
    // A world larger than the minimap, and one smaller, whose tiles cover several pixels.
    for (const auto& [w, h] : {std::pair{97U, 61U}, std::pair{13U, 7U}}) {
        MinimapPicture grown;
        grown.reset(w, h);
        std::vector<MinimapPicture::Colour> tiles(std::size_t{w} * h);
        std::uint32_t random = 1602;
        const auto next = [&random](std::uint32_t below) {
            random = random * 1'664'525U + 1'013'904'223U;
            return (random >> 16U) % below;
        };
        for (int step = 0; step < 50; ++step) {
            for (int i = 0; i < 5; ++i) {
                const std::uint32_t x = next(w);
                const std::uint32_t y = next(h);
                const MinimapPicture::Colour colours[] = {kLand, kRed, kWater, {}};
                tiles[std::size_t{y} * w + x] = colours[next(4)];
                grown.set(x, y, tiles[std::size_t{y} * w + x]);
            }
            grown.shrink(31, 17);
            MinimapPicture anew;
            anew.reset(w, h);
            for (std::uint32_t y = 0; y < h; ++y) {
                for (std::uint32_t x = 0; x < w; ++x) {
                    anew.set(x, y, tiles[std::size_t{y} * w + x]);
                }
            }
            anew.shrink(31, 17);
            REQUIRE(grown.small() == anew.small());
        }
    }
}
