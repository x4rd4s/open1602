// SPDX-License-Identifier: GPL-3.0-or-later
// The shadows baked into the build menu's buttons, cleared for the quick build menu
// (render/baked_shadow.hpp).

#include <cstdint>
#include <vector>

#include "../test_framework.hpp"

#include "o1602/render/baked_shadow.hpp"

namespace {

constexpr std::uint32_t kW = 12;
constexpr std::uint32_t kH = 10;

void put(std::vector<std::uint8_t>& rgba, std::uint32_t x, std::uint32_t y, std::uint8_t r, std::uint8_t g,
         std::uint8_t b) {
    const std::size_t i = (std::size_t{y} * kW + x) * 4;
    rgba[i] = r;
    rgba[i + 1] = g;
    rgba[i + 2] = b;
    rgba[i + 3] = 255;
}

bool shown(const std::vector<std::uint8_t>& rgba, std::uint32_t x, std::uint32_t y) {
    return rgba[(std::size_t{y} * kW + x) * 4 + 3] != 0;
}

}  // namespace

TEST_CASE("baked shadow: the shadow outside the picture's outline goes, its own dark pixels stay") {
    std::vector<std::uint8_t> rgba(std::size_t{kW} * kH * 4, 0);
    // The picture: a light outline around red, one pixel of a shadow colour inside.
    for (std::uint32_t y = 1; y <= 5; ++y) {
        for (std::uint32_t x = 2; x <= 8; ++x) {
            const bool outline = y == 1 || y == 5 || x == 2 || x == 8;
            if (outline) {
                put(rgba, x, y, 175, 154, 124);
            } else {
                put(rgba, x, y, 200, 0, 0);
            }
        }
    }
    put(rgba, 5, 3, 88, 80, 70);
    // Its shadow below, dithered of two shadow colours, touching the outline.
    for (std::uint32_t y = 6; y <= 8; ++y) {
        for (std::uint32_t x = 3; x <= 9; ++x) {
            if (((x + y) & 1U) == 0) {
                put(rgba, x, y, 88, 80, 70);
            } else {
                put(rgba, x, y, 111, 82, 57);
            }
        }
    }
    // A loose speck of another colour.
    put(rgba, 10, 0, 200, 200, 200);
    put(rgba, 11, 0, 200, 200, 200);

    o1602::render::clear_baked_shadow(rgba, kW, kH);

    for (std::uint32_t y = 6; y <= 8; ++y) {
        for (std::uint32_t x = 3; x <= 9; ++x) {
            CHECK(!shown(rgba, x, y));
        }
    }
    CHECK(shown(rgba, 5, 3));  // inside the outline
    CHECK(shown(rgba, 2, 1));
    CHECK(shown(rgba, 8, 5));
    CHECK(shown(rgba, 4, 2));
    CHECK(!shown(rgba, 10, 0));
    CHECK(!shown(rgba, 11, 0));
}

TEST_CASE("baked shadow: an empty or short image is left alone") {
    std::vector<std::uint8_t> none;
    o1602::render::clear_baked_shadow(none, 0, 0);
    CHECK(none.empty());
    std::vector<std::uint8_t> short_image(8, 255);
    o1602::render::clear_baked_shadow(short_image, 4, 4);
    CHECK(short_image[3] == 255);
}
