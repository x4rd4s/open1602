// SPDX-License-Identifier: GPL-3.0-or-later
// The windows of the buildings' pictures (render::find_windows, lit_sprites).

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <tuple>
#include <vector>

#include "../test_framework.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod_parser.hpp"
#include "o1602/render/sprite_atlas.hpp"
#include "o1602/render/windows.hpp"
#include "o1602/render/world_renderer.hpp"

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
    s.pane(3, 10, 2, 3);
    std::uint16_t count = 0;
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    REQUIRE(count == 3);
    CHECK(s.at(ids, 3, 4) == 1);
    CHECK(s.at(ids, 11, 6) == 2);
    CHECK(s.at(ids, 4, 12) == 3);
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

TEST_CASE("windows: dark grey-blue gaps in a slate roof are no windows, black panes in it are") {
    Sprite s(16, 10);
    s.fill(0, 0, 16, 10, 60, 66, 70);  // slate
    s.fill(3, 3, 2, 3, 14, 20, 24);    // a gap: dark, bluish, but not black ...
    s.pane(3, 3, 1, 1);                // ... but for one pixel
    s.pane(10, 3, 2, 3);               // a dormer's window
    std::uint16_t count = 0;
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    CHECK(count == 1);
    CHECK(s.at(ids, 4, 4) == 0);
    CHECK(s.at(ids, 10, 3) == 1);
}

TEST_CASE("windows: a chimney's mouth under the open sky is no window") {
    Sprite s(16, 14);
    s.wall(5, 2, 5, 12);  // a chimney from the sprite's top two rows down
    s.wall(0, 6, 16, 8);  // the house
    s.fill(5, 2, 5, 2, 0, 0, 0, 0);
    s.wall(5, 3, 5, 1);  // the chimney's rim: one row under the sky
    s.pane(6, 4, 3, 2);  // its dark mouth
    s.pane(2, 9, 2, 3);  // a window in the house
    std::uint16_t count = 0;
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    CHECK(count == 1);
    CHECK(s.at(ids, 7, 4) == 0);
    CHECK(s.at(ids, 2, 9) == 1);
}

TEST_CASE("windows: the blue panes of a sunlit side are windows, a blue awning is none") {
    Sprite s(24, 20);
    s.fill(0, 0, 24, 20, 140, 70, 30);  // timber frame
    s.fill(3, 3, 2, 4, 34, 126, 176);   // clear blue glass
    s.fill(12, 3, 6, 2, 0, 92, 138);    // a fully saturated awning
    std::uint16_t count = 0;
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    CHECK(count == 1);
    CHECK(s.at(ids, 4, 5) == 1);
    CHECK(s.at(ids, 13, 3) == 0);
}

TEST_CASE("windows: the dark glass rules take no half grey gap at a roof's edge, a black pane they do") {
    Sprite s(24, 16);
    s.wall(0, 0, 24, 16);
    s.pane(3, 6, 2, 3);               // a window: black, in the wall
    s.pane(10, 5, 3, 2);              // a large gap: partly black ...
    s.fill(10, 7, 3, 3, 18, 18, 18);  // ... mostly dark grey
    s.fill(9, 6, 1, 2, 21, 15, 10);   // and beside it dark wood, no wall
    std::uint16_t count = 0;
    const auto all = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    CHECK(count == 2);
    CHECK(s.at(all, 11, 5) != 0);  // the gap counts as glass by default
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::dark_glass_rules({}), count);
    CHECK(count == 1);
    CHECK(s.at(ids, 3, 6) == 1);
    CHECK(s.at(ids, 11, 5) == 0);
    CHECK(!render::dark_glass_rules({}).blue_glass);
}

TEST_CASE("windows: a small half grey gap in a roof and a chimney's small mouth are no windows") {
    Sprite s(24, 16);
    s.wall(0, 0, 24, 16);
    s.pane(3, 6, 2, 3);               // a window
    s.pane(10, 5, 3, 2);              // a gap: half black ...
    s.fill(10, 7, 3, 2, 18, 18, 18);  // ... half dark grey
    s.fill(9, 6, 1, 2, 21, 15, 10);   // and beside it more shade
    s.pane(18, 6, 2, 3);              // a chimney's mouth, its rim in one corner
    s.wall(18, 6, 1, 1);
    std::uint16_t count = 0;
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    CHECK(count == 1);
    CHECK(s.at(ids, 3, 6) == 1);
    CHECK(s.at(ids, 11, 5) == 0);
    CHECK(s.at(ids, 19, 7) == 0);
}

TEST_CASE("windows: a large grey shade on a roof is no window, a mostly black pane half in the shade is") {
    Sprite s(24, 16);
    s.wall(0, 0, 24, 16);
    s.fill(3, 4, 3, 6, 18, 18, 18);  // a dark grey shade ...
    s.pane(3, 4, 3, 2);              // ... a third of it black
    s.pane(14, 4, 3, 6);             // a window: half black ...
    s.fill(14, 7, 3, 3, 18, 18, 18);
    s.fill(2, 5, 1, 2, 21, 15, 10);  // and beside both more shade
    s.fill(13, 5, 1, 2, 21, 15, 10);
    std::uint16_t count = 0;
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    CHECK(count == 1);
    CHECK(s.at(ids, 4, 5) == 0);
    CHECK(s.at(ids, 15, 5) == 1);
}

TEST_CASE("windows: a dark bar down a black pane belongs to it, a light one does not") {
    Sprite s(24, 16);
    s.wall(0, 0, 24, 16);
    s.pane(3, 4, 1, 5);
    s.fill(4, 4, 1, 5, 54, 17, 4);  // a dark bar
    s.pane(5, 4, 1, 5);
    s.pane(13, 4, 1, 5);
    s.fill(14, 4, 1, 5, 166, 93, 37);  // a light timber between two slits
    s.pane(15, 4, 1, 5);
    std::uint16_t count = 0;
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    CHECK(count == 1);
    CHECK(s.at(ids, 3, 5) == 1);
    CHECK(s.at(ids, 4, 5) == 1);
    CHECK(s.at(ids, 5, 5) == 1);
    CHECK(s.at(ids, 13, 5) == 0);
}

TEST_CASE("windows: a dark pane in a wall as blue as sunlit glass is one") {
    Sprite s(24, 16);
    s.fill(0, 0, 24, 16, 34, 90, 120);
    s.pane(3, 4, 2, 5);
    std::uint16_t count = 0;
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    CHECK(count == 1);
    CHECK(s.at(ids, 4, 5) == 1);
    CHECK(s.at(ids, 8, 5) == 0);
}

TEST_CASE("windows: a large opening in a gable is a window, a doorway is none") {
    Sprite s(24, 24);
    s.wall(0, 0, 24, 24);
    s.pane(3, 4, 4, 9);
    s.fill(7, 5, 1, 9, 0, 4, 4);  // slanting: 45 pixels in all
    s.pane(14, 4, 4, 11);
    std::uint16_t count = 0;
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    CHECK(count == 1);
    CHECK(s.at(ids, 4, 5) == 1);
    CHECK(s.at(ids, 15, 5) == 0);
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

TEST_CASE("windows: flat dark gaps are no windows, upright panes are") {
    Sprite s(16, 12);
    s.wall(0, 0, 16, 12);
    s.pane(2, 3, 3, 2);  // a gap between roof tiles or in a stall: flat ...
    s.pane(2, 8, 4, 3);  // ... or wider than high
    s.pane(9, 3, 2, 3);
    s.pane(12, 3, 3, 3);  // a square pane is upright enough
    std::uint16_t count = 0;
    const auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    CHECK(count == 2);
    CHECK(s.at(ids, 3, 3) == 0);
    CHECK(s.at(ids, 3, 9) == 0);
    CHECK(s.at(ids, 9, 3) == 1);
    CHECK(s.at(ids, 13, 4) == 2);
}

TEST_CASE("windows: blue paving near the ground and the blue of banners are no glass") {
    Sprite s(24, 24);
    s.fill(0, 0, 24, 24, 140, 70, 30);
    s.fill(3, 3, 2, 4, 34, 126, 176);    // glass high in the wall
    s.fill(12, 14, 2, 3, 34, 126, 176);  // the same blue, too near the sprite's bottom
    std::uint16_t count = 0;
    auto ids = render::find_windows(s.rgba, s.width, s.height, render::WindowRules{}, count);
    CHECK(count == 1);
    CHECK(s.at(ids, 3, 3) == 1);
    CHECK(s.at(ids, 12, 14) == 0);
    render::WindowRules banners;
    banners.blue_glass = false;  // a market's or tower's sprite
    ids = render::find_windows(s.rgba, s.width, s.height, banners, count);
    CHECK(count == 0);
}

TEST_CASE("windows: a broken sprite finds none") {
    std::uint16_t count = 7;
    const std::vector<std::uint8_t> short_rgba(10, 255);
    const auto ids = render::find_windows(short_rgba, 4, 4, render::WindowRules{}, count);
    CHECK(count == 0);
    CHECK(ids.size() == 16);
}

namespace {

/// Sprite 0: a bare wall. Sprite 1: a wall with four panes.
class House final : public render::SpriteSource {
public:
    House() {
        m_windows.wall(0, 0, 24, 16);
        m_windows.pane(3, 4, 2, 3);
        m_windows.pane(10, 4, 2, 3);
        m_windows.pane(3, 10, 2, 3);
        m_windows.pane(16, 10, 2, 3);
        m_bare.wall(0, 0, 24, 16);
    }
    [[nodiscard]] std::uint32_t count() const override { return 2; }
    void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
        width = 24;
        height = 16;
    }
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
        rgba = i == 0 ? m_bare.rgba : m_windows.rgba;
        return true;
    }

private:
    Sprite m_bare{24, 16};
    Sprite m_windows{24, 16};
};

const std::uint8_t* pixel(const std::vector<std::uint8_t>& rgba, std::uint32_t width, std::uint32_t x,
                          std::uint32_t y) {
    return &rgba[(std::size_t{y} * width + x) * 4];
}

}  // namespace

TEST_CASE("windows: the window lights are cut to the panes of the sprites that have some") {
    const House house;
    const render::WindowLightSource lights(house, {{0, 2}, {5, 3}}, {}, render::WindowRules{});
    REQUIRE(lights.count() == render::kWindowVariants);  // sprite 0 has no panes, 5.. are none
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    lights.size(0, w, h);
    CHECK(w == 24);  // panes x 3..17, y 4..12, and the glow around them, up to the sprite's edges
    CHECK(h == 16);
    lights.size(render::kWindowVariants, w, h);
    CHECK(w == 0);
    const auto table = lights.table(50);
    REQUIRE(table.size() == 1);
    const render::WindowLight& l = table.at(1);
    CHECK(l.first == 50);
    CHECK(l.dx == 0);
    CHECK(l.dy == 0);  // the box reaches the sprite's bottom
}

TEST_CASE("windows: lit panes glow warm, with a soft glow on the wall around them") {
    const House house;
    const render::WindowLightSource lights(house, {{1, 1}}, {}, render::WindowRules{});
    REQUIRE(lights.count() == render::kWindowVariants);
    std::vector<std::uint8_t> rgba;
    bool any_lit = false;
    std::vector<std::uint32_t> lit_panes;
    for (std::uint32_t v = 0; v < render::kWindowVariants; ++v) {
        REQUIRE(lights.pixels(v, rgba));
        REQUIRE(rgba.size() == std::size_t{24} * 16 * 4);
        // The top left pixel of each pane (the box starts at the sprite's corner).
        std::uint32_t mask = 0;
        const std::uint32_t panes[4][2] = {{3, 4}, {10, 4}, {3, 10}, {16, 10}};
        for (std::uint32_t k = 0; k < 4; ++k) {
            const std::uint8_t* p = pixel(rgba, 24, panes[k][0], panes[k][1]);
            if (p[3] == 255) {
                CHECK(p[0] == 255);
                CHECK(p[1] == 206);
                CHECK(p[2] == 122);
                mask |= 1U << k;
            } else {
                CHECK(p[3] == 0);  // an unlit pane stays dark
            }
        }
        lit_panes.push_back(mask);
        if ((mask & 1U) != 0) {
            any_lit = true;
            // Left of the first pane, which lies farthest left: fading with the distance.
            CHECK(pixel(rgba, 24, 2, 5)[3] == 88);  // one pixel
            CHECK(pixel(rgba, 24, 1, 5)[3] == 61);  // two
            CHECK(pixel(rgba, 24, 0, 5)[3] == 39);  // three
            CHECK(pixel(rgba, 24, 2, 5)[1] == 170);
        }
        CHECK(pixel(rgba, 24, 23, 0)[3] == 0);  // wall far from every pane
    }
    CHECK(any_lit);
    CHECK(std::adjacent_find(lit_panes.begin(), lit_panes.end(), std::not_equal_to<>()) != lit_panes.end());
    CHECK(!lights.pixels(render::kWindowVariants, rgba));
}

namespace {

/// The house's sprites and their lit windows in one atlas, like the map's.
struct LitHouse {
    House house;
    render::WindowLightSource lights{house, {{1, 1}}, {}, render::WindowRules{}};
    render::FireGlowSource fire{render::Zoom::Large};
    render::SpriteAtlas atlas = [this] {
        const std::array<const render::SpriteSource*, 3> sources{&house, &lights, &fire};
        return std::move(render::SpriteAtlas::build(sources, 512)).value();
    }();
    render::WindowLightTable table = lights.table(atlas.sheet_base(1));
};

constexpr assets::Rgba kNight{115, 130, 195, 255};

std::size_t count_lit(const std::vector<render::DrawCommand>& out) {
    return static_cast<std::size_t>(std::count_if(out.begin(), out.end(), [](const render::DrawCommand& c) {
        return c.mode == render::DrawCommand::Mode::Normal;
    }));
}

}  // namespace

TEST_CASE("windows: the night's light commands add the lit windows and hide only light drawn before") {
    const LitHouse h;
    const std::uint32_t first = h.atlas.sheet_base(1);
    using Mode = render::DrawCommand::Mode;
    std::vector<render::DrawCommand> map(8);
    map[0].sprite = 0;  // before every light: no shape
    map[1].sprite = 1;
    map[1].x = 100;
    map[1].y = 200;
    map[2].sprite = 1;
    map[2].mode = Mode::Shadow;  // a figure's shadow casts none
    map[2].x = 100;
    map[2].y = 200;
    map[3].sprite = render::DrawCommand::kOverlayDiamond;
    map[4].sprite = 0;  // smoke before the lit window
    map[4].mode = Mode::Translucent;
    map[4].tint = assets::Rgba{255, 255, 255, 128};
    map[4].x = 110;
    map[4].y = 205;
    map[5].sprite = 0;  // far from every light: no shape
    map[5].x = 300;
    map[5].y = 200;
    map[6].sprite = 0;  // fire
    map[6].self_lit = 255;
    map[6].x = 300;
    map[6].y = 200;
    map[7].sprite = 1;
    map[7].mode = Mode::Dimmed;
    map[7].cut_bottom = 5;
    map[7].x = 104;
    map[7].y = 210;
    std::vector<render::DrawCommand> out{render::DrawCommand{}};
    render::window_light_commands(map, h.table, std::nullopt, h.atlas, kNight, 255, render::Zoom::Large, out);
    REQUIRE(out.size() == 5);
    CHECK(out[0].mode == Mode::Normal);
    CHECK(out[0].sprite >= first);
    CHECK(out[0].sprite < first + render::kWindowVariants);
    CHECK(out[0].x == 100);
    CHECK(out[0].y == 200);
    // Far from the others, the fire is drawn with the first light: it gets back what the night took.
    CHECK(out[1].mode == Mode::Dimmed);
    CHECK(out[1].sprite == 0);
    CHECK(out[1].x == 300);
    CHECK(out[1].tint.r == 140);
    CHECK(out[1].tint.g == 125);
    CHECK(out[1].tint.b == 60);
    CHECK(out[2].mode == Mode::Shadow);  // smoke hides the light only as much as it is opaque
    CHECK(out[2].sprite == 0);
    CHECK(out[2].tint.a == 128);
    CHECK(out[2].tint.r == 0);
    CHECK(out[3].mode == Mode::Shadow);
    CHECK(out[3].sprite == 1);
    CHECK(out[3].tint.a == 255);
    CHECK(out[4].mode == Mode::Normal);
    CHECK(out[4].cut_bottom == 0);
    CHECK(out[4].x == 104);
    render::window_light_commands(map, h.table, std::nullopt, h.atlas, kNight, 0, render::Zoom::Large, out);
    CHECK(out.empty());  // by day
}

TEST_CASE("windows: a town at night is drawn in few changes between lights and the shapes over them") {
    const LitHouse h;
    std::vector<render::DrawCommand> map;
    for (std::int32_t i = 0; i < 200; ++i) {  // ten rows of houses, each row over the one behind it
        render::DrawCommand c;
        c.sprite = 1;
        c.x = (i % 20) * 24;
        c.y = 100 + (i / 20) * 8;
        map.push_back(c);
    }
    std::vector<render::DrawCommand> out;
    render::window_light_commands(map, h.table, std::nullopt, h.atlas, kNight, 255, render::Zoom::Large, out);
    const std::size_t shapes = static_cast<std::size_t>(std::count_if(
        out.begin(), out.end(), [](const auto& c) { return c.mode == render::DrawCommand::Mode::Shadow; }));
    CHECK(shapes >= 180);
    CHECK(out.size() == shapes + 200);
    std::size_t changes = 0;
    for (std::size_t i = 1; i < out.size(); ++i) {
        changes += out[i].mode != out[i - 1].mode ? 1U : 0U;
    }
    CHECK(changes <= 60);  // nearly 400 in the order of the map
}

TEST_CASE("windows: fire glows around its flames, the glow drawn before them") {
    const LitHouse h;
    const std::uint32_t glow = h.atlas.sheet_base(2);
    std::vector<render::DrawCommand> map(1);
    map[0].sprite = 1;  // 24 x 16
    map[0].self_lit = 255;
    map[0].x = 300;
    map[0].y = 200;
    std::vector<render::DrawCommand> out;
    render::window_light_commands(map, h.table, glow, h.atlas, kNight, 255, render::Zoom::Large, out);
    REQUIRE(out.size() == 2);
    CHECK(out[0].sprite == glow);
    CHECK(out[0].mode == render::DrawCommand::Mode::Dimmed);
    CHECK(out[0].tint.r >= 200);
    CHECK(out[0].x == 300 + (24 - 256) / 2);  // centred on the flames' foot
    CHECK(out[0].y == 200 + 85);
    CHECK(out[1].sprite == 1);
    map[0].self_lit = 128;  // a unit casts none
    render::window_light_commands(map, h.table, glow, h.atlas, kNight, 255, render::Zoom::Large, out);
    CHECK(out.size() == 1);
    // The glow fades from its middle to nothing at its edge.
    std::vector<std::uint8_t> rgba;
    REQUIRE(h.fire.pixels(0, rgba));
    std::uint32_t w = 0;
    std::uint32_t gh = 0;
    h.fire.size(0, w, gh);
    CHECK(w == 256);
    CHECK(gh == 170);
    CHECK(pixel(rgba, w, w / 2, gh / 2)[3] > 140);
    CHECK(pixel(rgba, w, w / 2 + 40, gh / 2)[3] < pixel(rgba, w, w / 2, gh / 2)[3]);
    CHECK(pixel(rgba, w, 0, 0)[3] == 0);
    CHECK(!h.fire.pixels(1, rgba));
}

TEST_CASE("windows: a workshop at work lights the panes it paints lit, all night") {
    // Sprite 0 at rest, sprite 1 at work with two of its four panes painted yellow and its forge
    // and a single speck painted glowing, sprite 2 at work with none.
    class Workshop final : public render::SpriteSource {
    public:
        Workshop() {
            for (Sprite* s : {&m_rest, &m_work}) {
                s->wall(0, 0, 24, 16);
                s->pane(3, 4, 2, 3);
                s->pane(10, 4, 2, 3);
                s->pane(3, 10, 2, 3);
                s->pane(16, 10, 2, 3);
                s->fill(8, 12, 4, 3, 110, 80, 50);  // the forge
                s->fill(21, 2, 1, 1, 110, 80, 50);
            }
            m_work.fill(3, 4, 2, 3, 240, 200, 80);
            m_work.fill(16, 10, 2, 3, 200, 150, 60);
            m_work.fill(8, 12, 4, 3, 250, 160, 40);
            m_work.fill(21, 2, 1, 1, 250, 160, 40);
        }
        [[nodiscard]] std::uint32_t count() const override { return 3; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = 24;
            height = 16;
        }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            rgba = i == 1 ? m_work.rgba : m_rest.rgba;
            return true;
        }

    private:
        Sprite m_rest{24, 16};
        Sprite m_work{24, 16};
    };
    const Workshop workshop;
    const render::WindowLightSource lights(workshop, {{0, 3}}, {}, render::WindowRules{}, nullptr, 1, {{1, 0}, {2, 0}});
    const auto table = lights.table(0);
    REQUIRE(table.size() == 3);
    // The animation runs through all three: alike, or the windows would flicker.
    CHECK(table.at(0).always);
    CHECK(table.at(1).always);
    CHECK(table.at(2).always);
    const render::WindowLight& l = table.at(1);
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    lights.size(l.first, w, h);
    std::vector<std::uint8_t> rgba;
    for (const std::uint32_t sprite : {0U, 2U}) {  // without the forge, but with the same panes
        const render::WindowLight& other = table.at(sprite);
        std::uint32_t ow = 0;
        std::uint32_t oh = 0;
        lights.size(other.first, ow, oh);
        REQUIRE(lights.pixels(other.first, rgba));
        const auto alpha = [&](std::int32_t x, std::int32_t y) {
            return pixel(rgba, ow, static_cast<std::uint32_t>(x - other.dx),
                         static_cast<std::uint32_t>(y - (other.dy + 16 - static_cast<std::int32_t>(oh))))[3];
        };
        CHECK(alpha(3, 4) == 255);
        CHECK(alpha(16, 10) == 255);
        CHECK(alpha(10, 4) < 255);
        CHECK(alpha(3, 10) < 255);
        CHECK(alpha(8, 12) < 255);
    }
    REQUIRE(lights.pixels(l.first, rgba));
    const auto at = [&](std::uint32_t x, std::uint32_t y) {
        return pixel(
            rgba, w, static_cast<std::uint32_t>(static_cast<std::int32_t>(x) - l.dx),
            static_cast<std::uint32_t>(static_cast<std::int32_t>(y) - (l.dy + 16 - static_cast<std::int32_t>(h))));
    };
    CHECK(at(3, 4)[3] == 255);    // painted: lit
    CHECK(at(16, 10)[3] == 255);  // painted: lit
    CHECK(at(10, 4)[3] < 255);    // dark at work too: no light, at most the glow around the others
    CHECK(at(3, 10)[3] < 255);
    CHECK(at(8, 12)[3] == 255);  // the forge glows at work
    CHECK(at(10, 13)[3] == 255);
    CHECK(at(21, 2)[3] < 255);  // a single speck does not
}

TEST_CASE("windows: a workshop that paints no window lit keeps the same ones in every picture") {
    // Eight pictures of the same house, the first its resting one.
    class Pictures final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 8; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            m_house.size(1, width, height);
        }
        bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override { return m_house.pixels(1, rgba); }

    private:
        House m_house;
    };
    const Pictures pictures;
    render::RestFrames painted;
    for (std::uint32_t i = 1; i < 8; ++i) {
        painted.emplace(i, 0);
    }
    const render::WindowLightSource lights(pictures, {{0, 8}}, {}, render::WindowRules{}, nullptr, 1, painted);
    const auto table = lights.table(0);
    REQUIRE(table.size() == 8);
    for (std::uint32_t v = 0; v < render::kWindowVariants; ++v) {
        std::vector<std::uint8_t> rest;
        REQUIRE(lights.pixels(table.at(0).first + v, rest));
        for (std::uint32_t i = 1; i < 8; ++i) {
            std::vector<std::uint8_t> work;
            REQUIRE(lights.pixels(table.at(i).first + v, work));
            CHECK(work == rest);
            CHECK(!table.at(i).always);
        }
    }
}

TEST_CASE("windows: self-lit sprites keep their share of the day's colours, also at dusk") {
    const LitHouse h;
    std::vector<render::DrawCommand> map(1);
    map[0].sprite = 0;
    map[0].self_lit = 128;  // a unit
    std::vector<render::DrawCommand> out;
    render::window_light_commands(map, h.table, std::nullopt, h.atlas, kNight, 255, render::Zoom::Large, out);
    REQUIRE(out.size() == 1);
    CHECK(out[0].tint.r == 70);  // 140 * 128 / 255
    // At dusk the light is drawn weaker (window_light_strength): the colour makes up for it.
    render::window_light_commands(map, h.table, std::nullopt, h.atlas, assets::Rgba{255, 200, 145, 255}, 40,
                                  render::Zoom::Large, out);
    REQUIRE(out.size() == 1);
    CHECK(out[0].tint.r == 0);
    CHECK(out[0].tint.g == 88);   // 55 * 128 / 80
    CHECK(out[0].tint.b == 176);  // 110 * 128 / 80
}

TEST_CASE("windows: the houses light up one after another in the evening, all at night") {
    const LitHouse h;
    std::vector<render::DrawCommand> map;
    for (std::int32_t i = 0; i < 200; ++i) {
        render::DrawCommand c;
        c.sprite = 1;
        c.x = (i % 20) * 64;
        c.y = (i / 20) * 32;
        map.push_back(c);
    }
    std::vector<render::DrawCommand> out;
    const auto lit = [&](std::uint8_t glow) {
        render::window_light_commands(map, h.table, std::nullopt, h.atlas, kNight, glow, render::Zoom::Large, out);
        return count_lit(out);
    };
    CHECK(lit(0) == 0);
    const std::size_t early = lit(40);
    const std::size_t later = lit(120);
    CHECK(early > 0);
    CHECK(early < later);
    CHECK(later < 200);
    CHECK(lit(200) == 200);
    CHECK(lit(255) == 200);
    CHECK(out.size() == 200);  // apart, they hide none of each other's light
    CHECK(render::window_light_strength(0) == 0);
    CHECK(render::window_light_strength(40) == 80);
    CHECK(render::window_light_strength(200) == 255);
}

namespace {

/// House's sprites at half the size, the panes blurred away: a bare wall.
class SmallHouse final : public render::SpriteSource {
public:
    SmallHouse() { m_wall.wall(0, 0, 12, 8); }
    [[nodiscard]] std::uint32_t count() const override { return 2; }
    void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
        width = 12;
        height = 8;
    }
    bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override {
        rgba = m_wall.rgba;
        return true;
    }

private:
    Sprite m_wall{12, 8};
};

}  // namespace

TEST_CASE("windows: smaller zoom levels light the windows found in the largest pictures") {
    const House house;
    const SmallHouse small;
    CHECK(render::WindowLightSource(small, {{1, 1}}, {}, render::WindowRules{}).count() == 0);
    const render::WindowLightSource lights(small, {{1, 1}}, {}, render::WindowRules{}, &house, 2);
    REQUIRE(lights.count() == render::kWindowVariants);
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    lights.size(0, w, h);
    CHECK(w == 12);  // the glow of three pixels reaches the sprite's edges
    CHECK(h == 8);
    // The last picture lights most panes; the first pane (3..4, 4..6) is (1..2, 2..3) here.
    std::vector<std::uint8_t> rgba;
    bool lit = false;
    for (std::uint32_t v = 0; v < render::kWindowVariants; ++v) {
        REQUIRE(lights.pixels(v, rgba));
        if (pixel(rgba, 12, 1, 2)[3] == 255) {
            lit = true;
            CHECK(pixel(rgba, 12, 2, 3)[3] == 255);
            CHECK(pixel(rgba, 12, 0, 2)[3] < 255);  // the glow beside it
            CHECK(pixel(rgba, 12, 0, 2)[3] > 0);
        }
    }
    CHECK(lit);
}

TEST_CASE("windows: a smaller picture that keeps none of the panes has no lights") {
    class Empty final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = 6;
            height = 4;
        }
        bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override {
            rgba.assign(std::size_t{6} * 4 * 4, 0);  // transparent: no pane keeps a pixel
            return true;
        }
    };
    const House house;
    const Empty empty;
    const render::WindowLightSource lights(empty, {{1, 1}}, {}, render::WindowRules{}, &house, 4);
    CHECK(lights.count() == 0);
}

TEST_CASE("windows: a building keeps its lit windows when zooming") {
    const LitHouse h;
    std::vector<render::DrawCommand> large;
    std::vector<render::DrawCommand> small;
    for (std::int32_t i = 0; i < 100; ++i) {
        render::DrawCommand c;
        c.sprite = 1;
        c.x = (i % 10) * 16 - 40;  // the smallest zoom level's places ...
        c.y = (i / 10) * 8 + 3;
        small.push_back(c);
        c.x *= 4;  // ... four times as far apart in the largest
        c.y *= 4;
        large.push_back(c);
    }
    std::vector<render::DrawCommand> out_large;
    std::vector<render::DrawCommand> out_small;
    for (const std::uint8_t glow : {std::uint8_t{60}, std::uint8_t{255}}) {
        render::window_light_commands(large, h.table, std::nullopt, h.atlas, kNight, glow, render::Zoom::Large,
                                      out_large);
        render::window_light_commands(small, h.table, std::nullopt, h.atlas, kNight, glow, render::Zoom::Small,
                                      out_small);
        // The same pictures at the same places (the shapes and the layers differ with the spacing).
        std::erase_if(out_large, [](const auto& c) { return c.mode != render::DrawCommand::Mode::Normal; });
        std::erase_if(out_small, [](const auto& c) { return c.mode != render::DrawCommand::Mode::Normal; });
        const auto by_place = [](const auto& a, const auto& b) { return std::tie(a.y, a.x) < std::tie(b.y, b.x); };
        std::sort(out_large.begin(), out_large.end(), by_place);
        std::sort(out_small.begin(), out_small.end(), by_place);
        REQUIRE(out_large.size() == out_small.size());
        for (std::size_t k = 0; k < out_large.size(); ++k) {
            CHECK(out_large[k].sprite == out_small[k].sprite);
        }
    }
}

TEST_CASE("windows: the dark glass sprites take no blue for glass") {
    // Sprite 1 of a house whose blue counts, sprite 0 of a market whose blue is its awnings.
    class Blue final : public render::SpriteSource {
    public:
        Blue() {
            m_s.fill(0, 0, 24, 24, 140, 70, 30);
            m_s.fill(3, 3, 2, 4, 34, 126, 176);
        }
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = 24;
            height = 24;
        }
        bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override {
            rgba = m_s.rgba;
            return true;
        }

    private:
        Sprite m_s{24, 24};
    };
    const Blue blue;
    const render::WindowLightSource lights(blue, {{0, 2}}, {{0, 1}}, render::WindowRules{});
    const auto table = lights.table(0);
    CHECK(table.size() == 1);
    CHECK(table.count(1) == 1);
    // The light is added to the night's map: on the blue glass (34, 126, 176) it comes out as warm
    // as on dark glass, not white.
    bool any_lit = false;
    std::vector<std::uint8_t> rgba;
    for (std::uint32_t v = 0; v < render::kWindowVariants; ++v) {
        REQUIRE(lights.pixels(v, rgba));
        std::uint32_t w = 0;
        std::uint32_t h = 0;
        lights.size(v, w, h);
        const std::uint8_t* p = pixel(rgba, w, 3, 3);
        if (p[3] == 255) {
            any_lit = true;
            CHECK(p[0] + 34 * 115 / 255 == 255);
            CHECK(p[1] + 126 * 130 / 255 == 206);
            CHECK(p[2] == 0);  // the glass alone shows more blue than the light has
        }
    }
    CHECK(any_lit);
}

TEST_CASE("windows: a building with few windows lights a larger share of them, the same and more") {
    // Forty sprites with four windows each: buildings of one tile (four windows a view) or of ten.
    class Town final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 40; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            m_house.size(1, width, height);
        }
        bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override { return m_house.pixels(1, rgba); }

    private:
        House m_house;
    };
    const Town town;
    const std::array<render::LitBuilding, 1> small{{{0, 40, 1}}};
    const std::array<render::LitBuilding, 1> large{{{0, 40, 10}}};
    const render::WindowLightSource few(town, {{0, 40}}, {}, render::WindowRules{}, nullptr, 1, {}, small);
    const render::WindowLightSource many(town, {{0, 40}}, {}, render::WindowRules{}, nullptr, 1, {}, large);
    REQUIRE(few.count() == many.count());
    std::size_t few_lit = 0;
    std::size_t many_lit = 0;
    std::vector<std::uint8_t> a;
    std::vector<std::uint8_t> b;
    for (std::uint32_t i = 0; i < few.count(); ++i) {
        REQUIRE(few.pixels(i, a));
        REQUIRE(many.pixels(i, b));
        for (const auto& [x, y] : {std::pair{3U, 4U}, {10U, 4U}, {3U, 10U}, {16U, 10U}}) {
            const bool lit = pixel(a, 24, x, y)[3] == 255;
            const bool also = pixel(b, 24, x, y)[3] == 255;
            few_lit += lit ? 1U : 0U;
            many_lit += also ? 1U : 0U;
            CHECK((lit || !also));
        }
    }
    // Of 480 windows about 352 and 315.
    CHECK(few_lit > many_lit + 20);
    CHECK(few_lit < many_lit + 60);
}

TEST_CASE("windows: a window drawn by hand across two sprites is lit as one, nothing else is") {
    // Two tiles side by side, 64 x 40: the window spans the edge between them.
    class Pair final : public render::SpriteSource {
    public:
        Pair() {
            for (Sprite& s : m_tiles) {
                s.wall(0, 0, 64, 40);
                s.pane(20, 20, 3, 5);  // a shadow the rules take for a window
            }
            m_tiles[0].pane(0, 10, 3, 12);
            m_tiles[1].pane(61, 26, 3, 12);
        }
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = 64;
            height = 40;
        }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            rgba = m_tiles[i].rgba;
            return true;
        }

    private:
        std::array<Sprite, 2> m_tiles{Sprite{64, 40}, Sprite{64, 40}};
    };
    const Pair pair;
    // Sprite 1 at (0, 1): 32 left and 16 down. Its right half lies before sprite 0's left half.
    const std::array<render::DrawnWindow, 1> windows{{{1, 0, 29, 33, 6, 12}}};
    std::vector<render::LitBuilding> building(1);
    building[0].count = 2;
    building[0].tiles = 2;
    building[0].drawn.push_back({{{0, 0, 0, 0}, {1, 0, 1, 0}}, windows});
    const render::WindowLightSource lights(pair, {{0, 2}}, {}, render::WindowRules{}, nullptr, 1, {}, building);
    const auto table = lights.table(0);
    REQUIRE(table.size() == 1);  // all of the window's pixels in sight are on the sprite in front
    REQUIRE(table.contains(1));
    CHECK(table.at(1).place_x == 32);
    CHECK(table.at(1).place_y == -16);

    // Beside each other (the tiles (1, 0) and (0, 1) touch in the middle) the halves are lit alike.
    const std::array<render::DrawnWindow, 1> across{{{1, 0, 29, 0, 6, 47}}};
    building[0].drawn[0] = {{{0, 1, 0, 0}, {1, 0, 1, 0}}, across};
    const render::WindowLightSource halves(pair, {{0, 2}}, {}, render::WindowRules{}, nullptr, 1, {}, building);
    const auto both = halves.table(0);
    REQUIRE(both.size() == 2);
    // The same place for both sprites, wherever the building stands.
    CHECK(both.at(0).place_x + 32 == both.at(1).place_x - 32);
    CHECK(both.at(0).place_y == both.at(1).place_y);
    std::vector<std::uint8_t> a;
    std::vector<std::uint8_t> b;
    for (std::uint32_t v = 0; v < render::kWindowVariants; ++v) {
        REQUIRE(halves.pixels(both.at(0).first + v, a));
        REQUIRE(halves.pixels(both.at(1).first + v, b));
        const auto lit = [](const std::vector<std::uint8_t>& rgba) {
            for (std::size_t p = 3; p < rgba.size(); p += 4) {
                if (rgba[p] == 255) {
                    return true;
                }
            }
            return false;
        };
        CHECK(lit(a));  // the building's first window always is
        CHECK(lit(b));
    }
}

TEST_CASE("windows: the pirates' buildings are lit in every view, the natives' are not") {
    assets::BuildingType b;
    b.prod_kind = assets::prod::kPirateHouse;
    CHECK(!render::lit_at_night(b));  // also huts of the natives and landscape
    for (const std::uint32_t id :
         {assets::id::kPirateKontor, assets::id::kPirateHouse1, assets::id::kPirateHouse2, assets::id::kPirateHouse3}) {
        b.id = id;
        CHECK(render::lit_at_night(b));
        for (std::uint32_t r = 0; r < 4; ++r) {
            CHECK(!render::drawn_windows(id, r).empty());
        }
    }
}

TEST_CASE("windows: a lit building whose pictures an unlit entry has as well is lit") {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto table = assets::BuildingTable::from_cod(
        assets::cod::parse("Objekt: HAUS\n"
                           "  @Nummer: 0\n  Id: 20817\n  Gfx: 50\n  Size: 2, 2\n  Kind: 14\n"
                           "  Objekt: HAUS_PRODTYP\n    Kind: 22\n  EndObj\n"
                           "  @Nummer: +1\n  Id: 21411\n  Gfx: 50\n  Size: 2, 2\n  Kind: 14\n"
                           "  Objekt: HAUS_PRODTYP\n    Kind: 0\n  EndObj\n"
                           "  @Nummer: +1\n  Id: 21412\n  Gfx: 60\n  Size: 2, 2\n  Kind: 14\n"
                           "EndObj\n",
                           types));
    REQUIRE(table.ok());
    const auto lit = render::lit_sprites(*table);
    REQUIRE(lit.size() == 1);
    CHECK(lit[0].first == 50);
    CHECK(lit[0].second == 4);
}

TEST_CASE("windows: the theatre is not lit, it has no real windows") {
    assets::BuildingType b;
    b.prod_kind = assets::prod::kKlinik;
    CHECK(render::lit_at_night(b));
    b.prod_kind = assets::prod::kTheater;
    CHECK(!render::lit_at_night(b));
}

TEST_CASE("windows: constructor honours cancellation") {
    const House house;
    const std::atomic<bool> cancel{true};
    const render::WindowLightSource lights(house, {{1, 1}}, {}, render::WindowRules{}, nullptr, 1, {}, {}, &cancel);
    CHECK(lights.count() == 0);
}
