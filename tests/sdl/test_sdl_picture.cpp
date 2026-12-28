// SPDX-License-Identifier: GPL-3.0-or-later
// Pictures drawn part by part (engine/render/sdl/sdl_picture.cpp), on a software renderer.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "../test_framework.hpp"
#include "sdl_support.hpp"

#include "o1602/render/sdl_picture.hpp"

using namespace o1602;

namespace {

/// The whole picture, each part drawn by `draw`(x, y, w, h).
render::SdlPicture::Rows into(std::vector<std::uint8_t>& pixels) {
    return [&pixels](std::span<const std::uint8_t> rows) {
        pixels.insert(pixels.end(), rows.begin(), rows.end());
        return annokit::core::Status(annokit::core::Ok{});
    };
}

template <class Draw>
std::vector<std::uint8_t> draw_all(SDL_Renderer* renderer, int width, int height, int shrink, int max_side,
                                   const Draw& draw) {
    std::vector<std::uint8_t> pixels;
    auto picture = render::SdlPicture::start(renderer, width, height, shrink, max_side, into(pixels));
    REQUIRE(picture.ok());
    render::SdlPicture& p = **picture;
    while (!p.done()) {
        const auto part = p.next();
        REQUIRE(p.begin().ok());
        draw(part.x, part.y, part.width, part.height);
        REQUIRE(p.end().ok());
    }
    REQUIRE(p.finish().ok());
    return pixels;
}

}  // namespace

TEST_CASE("sdl picture: the parts join into one opaque picture and the screen stays as it was") {
    const assets::Rgba background{0, 0, 200, 255};
    test::Canvas canvas(8, 8);
    canvas.clear(background);
    // A white line down column 20 and one along row 13, across parts of 16 x 16 pixels.
    int parts = 0;
    const auto drawn = draw_all(canvas.renderer(), 40, 25, 1, 16, [&](int x, int y, int w, int h) {
        ++parts;
        CHECK(w == std::min(16, 40 - x));
        CHECK(h == std::min(16, 25 - y));
        SDL_SetRenderDrawColor(canvas.renderer(), 255, 255, 255, 255);
        const SDL_FRect column{static_cast<float>(20 - x), static_cast<float>(-y), 1.0F, 25.0F};
        const SDL_FRect row{static_cast<float>(-x), static_cast<float>(13 - y), 40.0F, 1.0F};
        SDL_RenderFillRect(canvas.renderer(), &column);
        SDL_RenderFillRect(canvas.renderer(), &row);
    });
    CHECK(parts == 6);
    REQUIRE(drawn.size() == std::size_t{40} * 25 * 4);
    std::size_t wrong = 0;
    for (std::size_t y = 0; y < 25; ++y) {
        for (std::size_t x = 0; x < 40; ++x) {
            const std::uint8_t* p = drawn.data() + (y * 40 + x) * 4;
            const std::uint8_t want = x == 20 || y == 13 ? 255 : 0;
            wrong += p[0] != want || p[1] != want || p[2] != want || p[3] != 255 ? 1U : 0U;
        }
    }
    CHECK(wrong == 0);
    canvas.read();
    CHECK(canvas.at(4, 4) == background);
}

TEST_CASE("sdl picture: a shrunk picture takes the mean of the pixels drawn, across the parts") {
    test::Canvas canvas(8, 8);
    // Drawn 20 x 12 in parts of 6 x 6 (7 is no multiple of 2): white on every second column.
    const auto drawn = draw_all(canvas.renderer(), 10, 6, 2, 7, [&](int x, int y, int w, int h) {
        CHECK(x % 6 == 0);
        CHECK(y % 6 == 0);
        CHECK(w <= 6);
        SDL_SetRenderDrawColor(canvas.renderer(), 255, 255, 255, 255);
        for (int i = x % 2; i < w; i += 2) {
            const SDL_FRect column{static_cast<float>(i), 0.0F, 1.0F, static_cast<float>(h)};
            SDL_RenderFillRect(canvas.renderer(), &column);
        }
    });
    REQUIRE(drawn.size() == std::size_t{10} * 6 * 4);
    std::size_t wrong = 0;
    for (std::size_t i = 0; i < drawn.size(); ++i) {
        wrong += drawn[i] != (i % 4 == 3 ? 255 : 127) ? 1U : 0U;
    }
    CHECK(wrong == 0);
}

TEST_CASE("sdl picture: parts skipped stay black and opaque, and one given up halfway leaves nothing behind") {
    test::Canvas canvas(8, 8);
    std::vector<std::uint8_t> pixels;
    auto picture = render::SdlPicture::start(canvas.renderer(), 8, 12, 1, 4, into(pixels));
    REQUIRE(picture.ok());
    REQUIRE((*picture)->skip().ok());
    REQUIRE((*picture)->begin().ok());
    test::clear(canvas.renderer(), assets::Rgba{255, 255, 255, 255});
    REQUIRE((*picture)->end().ok());
    for (int part = 0; part < 4; ++part) {  // two more bands of them
        CHECK(!(*picture)->done());
        REQUIRE((*picture)->skip().ok());
    }
    CHECK((*picture)->done());
    REQUIRE((*picture)->finish().ok());
    REQUIRE(pixels.size() == std::size_t{8} * 12 * 4);
    CHECK(pixels[0] == 0);
    CHECK(pixels[3] == 255);
    CHECK(pixels[4 * 4] == 255);
    CHECK(pixels[(5 * 8 + 4) * 4] == 0);  // nothing left of the band above
    CHECK(pixels[(5 * 8 + 4) * 4 + 3] == 255);

    auto given_up = render::SdlPicture::start(canvas.renderer(), 64, 64, 1, 16, into(pixels));
    REQUIRE(given_up.ok());
    REQUIRE((*given_up)->begin().ok());
    REQUIRE((*given_up)->end().ok());
    given_up->reset();
    CHECK(SDL_GetRenderTarget(canvas.renderer()) == nullptr);

    // What the taker of the rows says stops the picture.
    auto full = render::SdlPicture::start(canvas.renderer(), 4, 8, 1, 4, [](std::span<const std::uint8_t>) {
        return annokit::core::Status(annokit::core::make_error(annokit::core::ErrorCode::IoError, "disk full"));
    });
    REQUIRE(full.ok());
    REQUIRE((*full)->skip().ok());
    CHECK(!(*full)->skip().ok());
}
