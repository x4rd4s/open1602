// SPDX-License-Identifier: GPL-3.0-or-later
// The soft change of the seasons (render::season_fade_commands and what it is made of).

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "../test_framework.hpp"

#include "o1602/render/season_fade.hpp"
#include "o1602/render/sprite_atlas.hpp"
#include "o1602/render/windows.hpp"

using namespace o1602;
using render::Season;
using render::SeasonFade;
using render::SeasonTurn;
using Mode = render::DrawCommand::Mode;

namespace {

constexpr std::array kTurns{SeasonTurn::Even,   SeasonTurn::Patches, SeasonTurn::Sea,  SeasonTurn::Yellow,
                            SeasonTurn::Golden, SeasonTurn::Red,     SeasonTurn::Brown};

/// Sprites of one tile (64 x 32), each in one colour.
class Tiles final : public render::SpriteSource {
public:
    explicit Tiles(std::vector<assets::Rgba> colours) : m_colours(std::move(colours)) {}
    [[nodiscard]] std::uint32_t count() const override { return static_cast<std::uint32_t>(m_colours.size()); }
    void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
        width = 64;
        height = 32;
    }
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
        rgba.clear();
        for (int p = 0; p < 64 * 32; ++p) {
            rgba.insert(rgba.end(), {m_colours[i].r, m_colours[i].g, m_colours[i].b, m_colours[i].a});
        }
        return true;
    }

private:
    std::vector<assets::Rgba> m_colours;
};

/// Sprite 0 looked as 2 in the last season, sprite 1 never changes.
struct Scene {
    render::SpriteAtlas atlas;
    SeasonFade fade;
};

Scene make_scene(SeasonTurn turn) {
    const Tiles tiles({{200, 100, 0, 255}, {9, 9, 9, 255}, {0, 200, 100, 255}});
    const render::SpriteSource* source = &tiles;
    auto atlas = render::SpriteAtlas::build(std::span<const render::SpriteSource* const>(&source, 1), 256);
    REQUIRE(atlas.ok());
    return {std::move(atlas).value(), {{2, SeasonFade::kNone, SeasonFade::kNone}, {turn, turn, turn}}};
}

}  // namespace

TEST_CASE("season fade: over the first third of a season, but not at the start of a game") {
    const std::uint64_t season = render::kSeasonLengthMs;
    CHECK(render::kSeasonChangeMs == 10ULL * 60 * 1000);
    CHECK(render::season_progress(0) == 1.0F);
    CHECK(render::season_progress(season - 1) == 1.0F);
    for (std::uint64_t k = 1; k < 6; ++k) {  // also the second year's spring
        CHECK(render::season_progress(k * season) == 0.0F);
        CHECK(render::season_progress(k * season + render::kSeasonChangeMs / 2) == 0.5F);
        CHECK(render::season_progress(k * season + render::kSeasonChangeMs) == 1.0F);
        CHECK(render::season_progress((k + 1) * season - 1) == 1.0F);
    }
    CHECK(render::season_before(Season::Spring) == Season::Winter);
    CHECK(render::season_before(Season::Winter) == Season::Autumn);
}

TEST_CASE("season fade: every place turns steadily, from not at all to wholly") {
    for (const SeasonTurn turn : kTurns) {
        for (int place = 0; place < 400; ++place) {
            const double x = place * 1.37 - 50.0;
            const double y = place * 0.73;
            CHECK(render::season_share(turn, 0.0F, x, y) == 0.0F);
            CHECK(render::season_share(turn, 1.0F, x, y) == 1.0F);
            float last = 0.0F;
            for (int p = 0; p <= 20; ++p) {
                const float share = render::season_share(turn, static_cast<float>(p) / 20.0F, x, y);
                CHECK(share >= last);
                last = share;
            }
        }
    }
}

TEST_CASE("season fade: trees turn one after the other, the yellow ones first, the brown ones last") {
    const auto turned = [](SeasonTurn turn, float progress) {
        int n = 0;
        for (int x = 0; x < 20; ++x) {
            for (int y = 0; y < 20; ++y) {
                n += render::season_share(turn, progress, x + 0.5, y + 0.5) >= 0.5F ? 1 : 0;
            }
        }
        return n;
    };
    const int some = turned(SeasonTurn::Yellow, 0.3F);
    CHECK(some > 0);
    CHECK(some < 400);
    CHECK(turned(SeasonTurn::Brown, 0.3F) == 0);
    CHECK(turned(SeasonTurn::Golden, 0.6F) > turned(SeasonTurn::Red, 0.6F));
    CHECK(turned(SeasonTurn::Red, 0.6F) > turned(SeasonTurn::Brown, 0.6F));
}

TEST_CASE("season fade: snow comes and goes in patches, trees by their autumn tone") {
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> sea{{0, 1}, {4, 5}};  // partly beyond the sheet
    const std::vector<std::uint8_t> tones{0, 0, 0, static_cast<std::uint8_t>(render::LeafTone::Red)};
    for (const Season to : {Season::Winter, Season::Spring}) {
        const auto turns = render::season_turns(to, 5, sea, tones);
        CHECK((turns == std::vector{SeasonTurn::Sea, SeasonTurn::Patches, SeasonTurn::Patches, SeasonTurn::Patches,
                                    SeasonTurn::Sea}));
    }
    const auto autumn = render::season_turns(Season::Autumn, 5, sea, tones);
    CHECK((autumn ==
           std::vector{SeasonTurn::Even, SeasonTurn::Even, SeasonTurn::Even, SeasonTurn::Red, SeasonTurn::Even}));
    CHECK((render::season_turns(Season::Summer, 5, sea, tones) == std::vector(5, SeasonTurn::Even)));
}

TEST_CASE("season fade: the last picture instead of the new one, then over it, then gone") {
    const Scene s = make_scene(SeasonTurn::Even);
    const render::WorldView view;
    std::vector<render::DrawCommand> scratch;
    const std::vector<render::DrawCommand> map{{0, 640, 320}, {1, 704, 320}, {render::DrawCommand::kOverlayDiamond}};
    auto commands = map;
    render::season_fade_commands(commands, s.fade, 0.0F, s.atlas, view, scratch);
    REQUIRE(commands.size() == 3);
    CHECK(commands[0].sprite == 2);
    CHECK(!commands[0].faded());
    CHECK(commands[1].sprite == 1);

    commands = map;
    render::season_fade_commands(commands, s.fade, 0.4F, s.atlas, view, scratch);
    REQUIRE(commands.size() == 4);
    CHECK(commands[0].sprite == 0);
    CHECK(!commands[0].faded());
    CHECK(commands[1].sprite == 2);
    CHECK(commands[1].x == 640);
    CHECK((commands[1].fade == std::array<std::uint8_t, 4>{153, 153, 153, 153}));
    CHECK(commands[2].sprite == 1);

    render::RgbaImage image{64, 32, std::vector<std::uint8_t>(64 * 32 * 4, 0)};
    render::blit_draw_list(commands, s.atlas, image, 640, 288);
    CHECK(std::abs(image.pixels[0] - 80) <= 1);  // 40 % of 200, 60 % of 0
    CHECK(std::abs(image.pixels[1] - 160) <= 1);
    CHECK(image.pixels[3] == 255);

    commands = map;
    render::season_fade_commands(commands, s.fade, 1.0F, s.atlas, view, scratch);
    CHECK(commands.size() == 3);
    CHECK(commands[0].sprite == 0);
}

TEST_CASE("season fade: see-through previews show one of the two pictures") {
    const Scene s = make_scene(SeasonTurn::Even);
    std::vector<render::DrawCommand> scratch;
    for (const auto& [progress, sprite] : {std::pair{0.3F, 2U}, std::pair{0.7F, 0U}}) {
        std::vector<render::DrawCommand> commands{{0, 640, 320}};
        commands[0].mode = Mode::Tinted;
        render::season_fade_commands(commands, s.fade, progress, s.atlas, {}, scratch);
        REQUIRE(commands.size() == 1);
        CHECK(commands[0].sprite == sprite);
        CHECK(commands[0].mode == Mode::Tinted);
    }
}

TEST_CASE("season fade: without blending each sprite shows one picture, the snow comes tile by tile") {
    const Scene s = make_scene(SeasonTurn::Patches);
    std::vector<render::DrawCommand> scratch;
    std::vector<render::DrawCommand> commands;
    for (std::int32_t x = 0; x < 128; ++x) {
        commands.push_back({0, x * 64, 3200});
    }
    render::season_fade_commands(commands, s.fade, 0.5F, s.atlas, {}, scratch, false);
    REQUIRE(commands.size() == 128);
    const auto old = std::count_if(commands.begin(), commands.end(), [](const auto& c) { return c.sprite == 2; });
    CHECK(old > 0);
    CHECK(old < 128);
    CHECK(std::none_of(commands.begin(), commands.end(), [](const auto& c) { return c.faded(); }));
}

TEST_CASE("season fade: without blending the sea turns all at once") {
    const Scene s = make_scene(SeasonTurn::Sea);
    std::vector<render::DrawCommand> scratch;
    for (const auto& [progress, sprite] : {std::pair{0.4F, 2U}, std::pair{0.6F, 0U}}) {
        std::vector<render::DrawCommand> commands;
        for (std::int32_t x = 0; x < 128; ++x) {
            commands.push_back({0, x * 64, 3200});
        }
        render::season_fade_commands(commands, s.fade, progress, s.atlas, {}, scratch, false);
        REQUIRE(commands.size() == 128);
        CHECK(std::all_of(commands.begin(), commands.end(), [&](const auto& c) { return c.sprite == sprite; }));
    }
}

TEST_CASE("season fade: the snow runs on from one tile to the next, from the land into the sea, without a seam") {
    Scene s = make_scene(SeasonTurn::Patches);
    s.fade.previous[1] = 2;
    s.fade.turns[1] = SeasonTurn::Sea;
    std::vector<render::DrawCommand> scratch;
    int partly = 0;
    for (std::int32_t x = 6400; x < 9600; x += 64) {
        std::vector<render::DrawCommand> pair{{0, x, 3200}, {1, x + 64, 3200}};
        render::season_fade_commands(pair, s.fade, 0.5F, s.atlas, {}, scratch);
        if (pair.size() == 4) {
            ++partly;
            CHECK(pair[1].fade[1] == pair[3].fade[0]);
            CHECK(pair[1].fade[3] == pair[3].fade[2]);
        }
    }
    CHECK(partly > 0);
}

TEST_CASE("season fade: a tree turns at the same time at every zoom level and in every rotation") {
    const Scene s = make_scene(SeasonTurn::Golden);
    std::vector<render::DrawCommand> scratch;
    int partly = 0;
    for (std::uint32_t tile = 0; tile < 60; ++tile) {
        std::array<std::uint8_t, 4> first{};
        for (const auto zoom : {render::Zoom::Large, render::Zoom::Medium, render::Zoom::Small}) {
            for (std::uint8_t rotation = 0; rotation < 4; ++rotation) {
                render::WorldView view;
                view.zoom = zoom;
                view.rotation = rotation;
                std::int32_t px = 0;
                std::int32_t py = 0;
                render::world_tile_center(view, 100 + tile, 150 + tile * 2, px, py);
                const std::int32_t tw = render::tile_width(zoom);
                // On land, its picture's middle over the tile's.
                std::vector<render::DrawCommand> commands{{0, px - 32, py + tw / 4 - 20 * tw / 64}};
                render::season_fade_commands(commands, s.fade, 0.4F, s.atlas, view, scratch);
                auto old = std::array<std::uint8_t, 4>{};
                if (commands.size() == 2) {
                    old = commands[1].fade;
                    ++partly;
                } else if (commands[0].sprite == 2) {
                    old.fill(255);
                }
                if (zoom == render::Zoom::Large && rotation == 0) {
                    first = old;
                }
                CHECK(old == first);
            }
        }
    }
    CHECK(partly > 0);
}

TEST_CASE("season fade: a lit window shines through the last season's picture over its house") {
    const Scene s = make_scene(SeasonTurn::Even);
    render::WindowLightTable lights;
    lights[0].first = 1;
    lights[0].always = true;
    std::vector<render::DrawCommand> map{{0, 640, 320}, {2, 640, 320}};
    map[1].fade = {90, 90, 90, 90};
    std::vector<render::DrawCommand> out;
    render::window_light_commands(map, lights, std::nullopt, s.atlas, {100, 100, 150, 255}, 255, render::Zoom::Large,
                                  out);
    REQUIRE(out.size() == 1);
    CHECK(out[0].mode == Mode::Normal);
}

TEST_CASE("season fade: copies of atlas sprites share their pictures, equal pictures are told apart from others") {
    const Tiles tiles({{1, 2, 3, 255}, {4, 5, 6, 255}, {1, 2, 3, 255}});
    const render::SpriteSource* source = &tiles;
    const std::array<assets::Rgba, 1> palette{assets::Rgba{4, 5, 6, 255}};
    for (const bool indexed : {false, true}) {
        auto atlas = render::SpriteAtlas::build(
            std::span<const render::SpriteSource* const>(&source, 1), 256, nullptr,
            indexed ? std::span<const assets::Rgba>(palette) : std::span<const assets::Rgba>());
        REQUIRE(atlas.ok());
        CHECK(atlas->same_picture(0, 2));
        CHECK(!atlas->same_picture(0, 1));
        const std::size_t pages = atlas->pages().size();
        CHECK(atlas->append_copies(1, 2) == 3);
        CHECK(atlas->sprite_count() == 5);
        CHECK(atlas->pages().size() == pages);
        CHECK(atlas->same_picture(3, 1));
        CHECK(atlas->rect(4).x == atlas->rect(2).x);
    }
}

TEST_CASE("season fade: only the changed sprites among the candidates are kept") {
    const Tiles now({{1, 2, 3, 255}, {4, 5, 6, 255}, {7, 8, 9, 255}});
    const Tiles then({{1, 2, 3, 255}, {0, 5, 6, 255}, {0, 8, 9, 255}});
    const render::ChangedSource changed(now, then, {true, true, false});
    REQUIRE(changed.count() == 3);
    const std::array<std::uint32_t, 3> widths{0, 64, 0};
    for (std::uint32_t i = 0; i < 3; ++i) {
        std::uint32_t w = 1;
        std::uint32_t h = 1;
        changed.size(i, w, h);
        CHECK(w == widths[i]);
    }
}
