// SPDX-License-Identifier: GPL-3.0-or-later
// The windows of the buildings' pictures (render::find_windows, lit_sprites).

#include <cstdint>
#include <vector>

#include "../test_framework.hpp"

#include "o1602/render/windows.hpp"

using namespace o1602;

namespace {

struct Sprite {
    std::uint32_t width;
    std::uint32_t height;
    std::vector<std::uint8_t> rgba;

    Sprite(std::uint32_t w, std::uint32_t h) : width(w), height(h), rgba(std::size_t{w} * h * 4, 0) {}

    void fill(std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h, std::uint8_t r, std::uint8_t g,
              std::uint8_t b, std::uint8_t a = 255) {
        for (std::uint32_t yy = y; yy < y + h; ++yy) {
            for (std::uint32_t xx = x; xx < x + w; ++xx) {
                std::uint8_t* p = &rgba[(std::size_t{yy} * width + xx) * 4];
                p[0] = r;
                p[1] = g;
                p[2] = b;
                p[3] = a;
            }
        }
    }
    void wall(std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) { fill(x, y, w, h, 205, 182, 140); }
    void pane(std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h) { fill(x, y, w, h, 0, 4, 4); }
    [[nodiscard]] std::uint16_t at(const std::vector<std::uint16_t>& ids, std::uint32_t x, std::uint32_t y) const {
        return ids[std::size_t{y} * width + x];
    }
};

}  // namespace

TEST_CASE("windows: dark panes in a light wall are windows, numbered in reading order") {
    Sprite s(24, 16);
    s.wall(0, 0, 24, 16);
    s.pane(3, 4, 2, 3);
    s.pane(10, 4, 2, 3);
    s.pane(3, 10, 3, 2);
    std::uint16_t count = 0;
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    REQUIRE(count == 3);
    CHECK(s.at(ids, 3, 4) == 1);
    CHECK(s.at(ids, 11, 6) == 2);
    CHECK(s.at(ids, 5, 11) == 3);
    CHECK(s.at(ids, 0, 0) == 0);  // the wall
    CHECK(s.at(ids, 6, 5) == 0);
}

TEST_CASE("windows: trees, roof shade, shadows and outlines are no windows") {
    Sprite s(32, 20);
    s.wall(1, 1, 30, 18);
    s.fill(3, 3, 2, 2, 24, 82, 28);    // a dark green leaf: no glass
    s.fill(8, 3, 2, 2, 110, 30, 22);   // a dark red roof shade
    s.fill(14, 3, 10, 8, 40, 40, 46);  // a grey shade: no glass
    s.pane(1, 14, 2, 2);               // glass at the transparent outline
    s.fill(17, 12, 13, 6, 0, 8, 8);    // a black shadow: too large for a pane ...
    s.pane(20, 14, 2, 2);              // ... and a pane in it is part of it
    s.pane(4, 8, 1, 1);                // scattered black specks of a slate roof
    s.pane(5, 9, 1, 1);
    s.pane(6, 10, 1, 1);
    s.pane(7, 11, 1, 1);
    std::uint16_t count = 0;
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    CHECK(count == 0);
    CHECK(s.at(ids, 3, 3) == 0);
}

TEST_CASE("windows: the blue panes of a sunlit side are windows, a blue awning is none") {
    Sprite s(24, 12);
    s.fill(0, 0, 24, 12, 140, 70, 30);  // timber frame
    s.fill(3, 3, 2, 4, 34, 126, 176);   // clear blue glass
    s.fill(12, 3, 6, 2, 0, 92, 138);    // a fully saturated awning
    std::uint16_t count = 0;
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    CHECK(count == 1);
    CHECK(s.at(ids, 4, 5) == 1);
    CHECK(s.at(ids, 13, 3) == 0);
}

TEST_CASE("windows: a pane cut by the sprite's edge is still one") {
    Sprite s(12, 10);
    s.wall(0, 0, 12, 10);
    s.pane(10, 3, 2, 3);  // runs on in the next tile's sprite
    std::uint16_t count = 0;
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    CHECK(count == 1);
    CHECK(s.at(ids, 11, 4) == 1);
}

TEST_CASE("windows: smaller zoom levels take smaller panes") {
    Sprite s(12, 10);
    s.wall(0, 0, 12, 10);
    s.pane(3, 3, 1, 1);
    std::uint16_t count = 0;
    (void)render::find_windows(s.rgba, s.width, s.height, render::WindowRules::for_zoom(0), count);
    CHECK(count == 0);  // a single pixel is no window in the largest pictures
    (void)render::find_windows(s.rgba, s.width, s.height, render::WindowRules::for_zoom(2), count);
    CHECK(count == 1);
    s.pane(6, 3, 3, 3);
    (void)render::find_windows(s.rgba, s.width, s.height, render::WindowRules::for_zoom(2), count);
    CHECK(count == 1);  // nine pixels are too many there
}

TEST_CASE("windows: a broken sprite finds none") {
    std::uint16_t count = 7;
    const std::vector<std::uint8_t> short_rgba(10, 255);
    const auto ids = render::find_windows(short_rgba, 4, 4, render::WindowRules{}, count);
    CHECK(count == 0);
    CHECK(ids.size() == 16);
}
