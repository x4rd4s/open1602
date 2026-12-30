// SPDX-License-Identifier: GPL-3.0-or-later
// Seasons over the map (render::season_at, season_colour, SeasonSource, SeasonSprites).

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <new>
#include <span>
#include <string>
#include <vector>

#include "../test_framework.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/render/seasons.hpp"
#include "o1602/render/sprite_atlas.hpp"

using namespace o1602;

namespace {

constexpr assets::Rgba kGrass{60, 140, 40, 255};
constexpr assets::Rgba kTurquoise{30, 140, 170, 255};  // the sea in summer
constexpr assets::Rgba kBand{22, 49, 12, 255};         // a dark green of a building's own
constexpr assets::Rgba kSpeck{133, 187, 58, 255};      // a bright green in a roof
constexpr assets::Rgba kRoof{170, 40, 30, 255};
constexpr assets::Rgba kGrey{120, 120, 120, 255};
constexpr assets::Rgba kRim{110, 120, 40, 255};     // the olive edge of a yard's grass
constexpr assets::Rgba kYellow{202, 172, 52, 255};  // the desert's, a clay wall's, a forge's fire
constexpr assets::Rgba kShade{30, 70, 20, 255};     // grass in shade
constexpr assets::Rgba kSand{170, 120, 50, 255};

bool same(const assets::Rgba& a, const assets::Rgba& b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

/// Two sprites of 1 x 1 pixel: grass and a roof.
class Pixels final : public render::SpriteSource {
public:
    [[nodiscard]] std::uint32_t count() const override { return 2; }
    void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override { width = height = 1; }
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
        const assets::Rgba c = i == 0 ? kGrass : kRoof;
        rgba = {c.r, c.g, c.b, c.a};
        return true;
    }
};

}  // namespace

TEST_CASE("seasons: spring first, then summer, autumn and winter, year after year") {
    using render::Season;
    CHECK(render::season_at(0) == Season::Spring);
    CHECK(render::season_at(render::kSeasonLengthMs - 1) == Season::Spring);
    CHECK(render::season_at(render::kSeasonLengthMs) == Season::Summer);
    CHECK(render::season_at(2 * render::kSeasonLengthMs + 5) == Season::Autumn);
    CHECK(render::season_at(3 * render::kSeasonLengthMs) == Season::Winter);
    CHECK(render::season_at(4 * render::kSeasonLengthMs) == Season::Spring);
}

TEST_CASE("seasons: the calendar begins each season on the first of its first month") {
    using render::calendar_day;
    const auto is = [](render::CalendarDay d, int month, int day) { return d.month == month && d.day == day; };
    const std::uint64_t season = render::kSeasonLengthMs;
    CHECK(is(calendar_day(0), 3, 1));
    CHECK(is(calendar_day(season - 1), 5, 31));
    CHECK(is(calendar_day(season), 6, 1));
    CHECK(is(calendar_day(2 * season), 9, 1));
    CHECK(is(calendar_day(3 * season), 12, 1));
    CHECK(is(calendar_day(4 * season - 1), 2, 28));
    CHECK(is(calendar_day(4 * season), 3, 1));  // the next year
    // Every day of the year once, in order: 365 days of equal length within each season.
    int days = 0;
    render::CalendarDay last{2, 28};
    for (std::uint64_t t = 0; t < 4 * season; t += 1000) {
        const render::CalendarDay d = calendar_day(t);
        if (d.month != last.month || d.day != last.day) {
            const bool next_day = d.month == last.month && d.day == last.day + 1;
            const bool next_month = d.day == 1 && d.month == last.month % 12 + 1;
            CHECK((next_day || next_month));
            ++days;
            last = d;
        }
    }
    CHECK(days == 365);
}

TEST_CASE("seasons: greens change, water freezes in winter, roofs and greys stay") {
    using render::Season;
    CHECK(same(render::season_colour(kGrass, Season::Summer), kGrass));
    const assets::Rgba autumn = render::season_colour(kGrass, Season::Autumn);
    CHECK(autumn.g > autumn.r);  // still green
    CHECK(autumn.g > autumn.b);
    CHECK(autumn.g < kGrass.g);                        // a little darker
    CHECK(autumn.g - autumn.b < kGrass.g - kGrass.b);  // and muted
    CHECK(autumn.g > kGrass.g - 20);                   // but only a little
    const assets::Rgba winter = render::season_colour(kGrass, Season::Winter);
    CHECK(winter.r > 180);  // snow
    CHECK(winter.g > 180);
    CHECK(winter.b > 180);
    const assets::Rgba spring = render::season_colour(kGrass, Season::Spring);
    CHECK(spring.g >= kGrass.g);       // fresher
    CHECK(spring.g <= kGrass.g + 15);  // but only a touch: no neon
    CHECK(spring.a == 255);
    // The water: summer's (the original's) turquoise in spring and autumn, deep blue in winter.
    CHECK(same(render::season_colour(kTurquoise, Season::Spring), kTurquoise));
    CHECK(same(render::season_colour(kTurquoise, Season::Autumn), kTurquoise));
    const assets::Rgba ice = render::season_colour(kTurquoise, Season::Winter);
    const auto blue = [](assets::Rgba c) { return static_cast<float>(c.b) / static_cast<float>(c.g); };
    CHECK(blue(ice) > blue(kTurquoise));
    CHECK(ice.b < kTurquoise.b);  // darker too
    const assets::Rgba thatch{140, 100, 50, 255};
    const assets::Rgba slate{90, 100, 95, 255};
    for (const Season s : {Season::Spring, Season::Autumn, Season::Winter}) {
        CHECK(same(render::season_colour(thatch, s), thatch));
        CHECK(same(render::season_colour(slate, s), slate));
        CHECK(same(render::season_colour(kRoof, s), kRoof));
        CHECK(same(render::season_colour(kGrey, s), kGrey));
    }
}

TEST_CASE("seasons: a source in the colours of a season, sizes and count as they were") {
    const Pixels source;
    const render::SeasonSource winter(source, render::Season::Winter, {true, false});
    REQUIRE(winter.count() == 2);
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    winter.size(1, w, h);
    CHECK(w == 1);
    CHECK(h == 1);
    std::vector<std::uint8_t> rgba;
    REQUIRE(winter.pixels(0, rgba));  // the grass under snow
    CHECK(rgba[0] > 180);
    CHECK(rgba[3] == 255);
    REQUIRE(winter.pixels(1, rgba));  // the roof as it was
    CHECK(rgba[0] == kRoof.r);
    CHECK(rgba[1] == kRoof.g);
}

TEST_CASE("seasons: a winter picture of its own is drawn as it is, in winter only") {
    const Pixels source;
    std::vector<std::uint8_t> rgba;
    render::SeasonSource winter(source, render::Season::Winter, {true, false});
    winter.set_winter_pictures({{0, 1, 1}});
    REQUIRE(winter.pixels(0, rgba));
    CHECK(rgba[0] == kRoof.r);
    CHECK(rgba[1] == kRoof.g);
    render::SeasonSource autumn(source, render::Season::Autumn, {true, false});
    autumn.set_winter_pictures({{0, 1, 1}});
    REQUIRE(autumn.pixels(0, rgba));
    CHECK(rgba[0] != kRoof.r);  // the grass
}

TEST_CASE("seasons: sand and dark shading under snow stay apart from the snow on the grass") {
    const assets::Rgba sand{200, 170, 100, 255};
    CHECK(same(render::season_colour(sand, render::Season::Winter), sand));
    const assets::Rgba shade = render::season_colour(assets::Rgba{20, 50, 15, 255}, render::Season::Winter);
    const assets::Rgba lit = render::season_colour(kGrass, render::Season::Winter);
    CHECK(shade.g > 140);    // a dark leaf is snowy too, not a dark speck
    CHECK(shade.g < lit.g);  // but darker than a lit one: the tree keeps its shape
}

TEST_CASE("seasons: snow covers the dark pixels between the leaves too, not the roof far from them") {
    // One row: grass, a black gap, grass, then roof, roof, roof.
    class Row final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 1; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = 6;
            height = 1;
        }
        bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override {
            rgba.clear();
            for (const assets::Rgba c : {kGrass, assets::Rgba{10, 10, 10, 255}, kGrass, kRoof, kRoof, kRoof}) {
                rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
            }
            return true;
        }
    };
    const Row row;
    const render::SeasonSource winter(row, render::Season::Winter, {true});
    std::vector<std::uint8_t> rgba;
    REQUIRE(winter.pixels(0, rgba));
    CHECK(rgba[4] > 100);           // the gap is snowy, no dark speck
    CHECK(rgba[5 * 4] == kRoof.r);  // the roof's far end as it was
    CHECK(rgba[5 * 4 + 1] == kRoof.g);
}

TEST_CASE("seasons: a building's patch of the ground's grass changes, its roof does not") {
    // Sprite 0, 8 x 8: four columns of grass, an olive rim, then roof with one grass pixel in its
    // middle. Sprite 1: the plain ground, of grass and the rim's olive.
    class Yard final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override { width = height = 8; }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            rgba.clear();
            for (int y = 0; y < 8; ++y) {
                for (int x = 0; x < 8; ++x) {
                    const assets::Rgba c = x < 4 || (i == 1 && x % 2 == 0) || (x == 6 && y == 4) ? kGrass
                                           : x == 4 || i == 1                                    ? kRim
                                                                                                 : kRoof;
                    rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
                }
            }
            return true;
        }
    };
    const Yard yard;
    const auto at = [](const std::vector<std::uint8_t>& rgba, int x, int y) {
        const auto p = static_cast<std::size_t>((y * 8 + x) * 4);
        return assets::Rgba{rgba[p], rgba[p + 1], rgba[p + 2], rgba[p + 3]};
    };
    std::vector<std::uint8_t> summer;
    REQUIRE(yard.pixels(0, summer));
    std::vector<std::uint8_t> rgba;
    for (const render::Season season : {render::Season::Spring, render::Season::Autumn, render::Season::Winter}) {
        REQUIRE(render::SeasonSource(yard, season, {}).pixels(0, rgba));  // no ground known: as it was
        CHECK(rgba == summer);
    }
    const std::vector<bool> nature{false, true};
    REQUIRE(render::SeasonSource(yard, render::Season::Winter, nature, nature).pixels(0, rgba));
    CHECK(at(rgba, 1, 4).r > 180);        // the grass under snow
    CHECK(at(rgba, 4, 4).r > 180);        // and its rim
    CHECK(same(at(rgba, 6, 4), kGrass));  // the lone pixel in the roof as it was
    CHECK(same(at(rgba, 7, 0), kRoof));   // and the roof
    REQUIRE(render::SeasonSource(yard, render::Season::Autumn, nature, nature).pixels(0, rgba));
    CHECK(!same(at(rgba, 1, 4), kGrass));  // the grass is muted
    CHECK(same(at(rgba, 6, 4), kGrass));   // the roof's pixel does not
}

TEST_CASE(
    "seasons: in autumn a building's dark green band at the grass changes with it, a roof's green speck does not") {
    class Farm final : public render::SpriteSource {  // 0: grass, a band, a roof with a speck; 1: the ground
    public:
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override { width = height = 8; }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            rgba.clear();
            for (int y = 0; y < 8; ++y) {
                for (int x = 0; x < 8; ++x) {
                    const assets::Rgba c = i == 1 || x < 3 ? kGrass : x < 5 ? kBand : x == 6 && y == 4 ? kSpeck : kRoof;
                    rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
                }
            }
            return true;
        }
    };
    const Farm farm;
    std::vector<std::uint8_t> rgba;
    REQUIRE(render::SeasonSource(farm, render::Season::Autumn, {false, true}, {false, true}).pixels(0, rgba));
    const auto at = [&](int x, int y) {
        const auto p = static_cast<std::size_t>((y * 8 + x) * 4);
        return assets::Rgba{rgba[p], rgba[p + 1], rgba[p + 2], 255};
    };
    CHECK(!same(at(1, 4), kGrass));  // the grass is muted
    CHECK(!same(at(4, 4), kBand));   // the band beside it too
    CHECK(same(at(6, 4), kSpeck));   // the roof's speck keeps its colour
    CHECK(same(at(5, 4), kRoof));
}

TEST_CASE("seasons: in autumn a turning tree's crown changes colour, its ground and other trees stay") {
    // 12 x 12: leaves in the top rows, a dark needle among them, grass on the tile's diamond.
    static constexpr assets::Rgba kLeaf{50, 120, 30, 255};
    static constexpr assets::Rgba kNeedle{6, 22, 12, 255};
    struct Tree final : render::SpriteSource {
        [[nodiscard]] std::uint32_t count() const override { return 1; }
        void size(std::uint32_t, std::uint32_t& w, std::uint32_t& h) const override { w = h = 12; }
        bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override {
            rgba.clear();
            for (int y = 0; y < 12; ++y) {
                for (int x = 0; x < 12; ++x) {
                    const assets::Rgba c = y >= 4 ? kGrass : (x == 0 ? kNeedle : kLeaf);
                    rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
                }
            }
            return true;
        }
    };
    const Tree tree;
    const auto turned = [&](render::LeafTone tone) {
        std::vector<std::uint8_t> rgba;
        REQUIRE(render::SeasonSource(tree, render::Season::Autumn, {true}, {}, {true}, 0, {}, {},
                                     {static_cast<std::uint8_t>(tone)})
                    .pixels(0, rgba));
        return rgba;
    };
    const auto at = [](const std::vector<std::uint8_t>& rgba, int x, int y) {
        const auto p = static_cast<std::size_t>((y * 12 + x) * 4);
        return assets::Rgba{rgba[p], rgba[p + 1], rgba[p + 2], 255};
    };
    const auto green = turned(render::LeafTone::Green);
    CHECK(same(at(green, 5, 1), kLeaf));  // most trees keep their leaves
    const auto red = turned(render::LeafTone::Red);
    CHECK(at(red, 5, 1).r > 2 * at(red, 5, 1).g);
    const auto golden = turned(render::LeafTone::Golden);
    CHECK(at(golden, 5, 1).r > at(golden, 5, 1).b + 40);
    CHECK(at(golden, 5, 1).g > at(golden, 5, 1).b + 20);
    const auto yellow = turned(render::LeafTone::Yellow);
    CHECK(at(yellow, 5, 1).r > at(yellow, 5, 1).b + 40);
    CHECK(at(yellow, 5, 1).g > at(golden, 5, 1).g);  // lighter and yellower than golden
    CHECK(same(at(red, 0, 1), kNeedle));             // the dark outline and needles stay
    CHECK(same(at(red, 6, 10), at(green, 6, 10)));   // the ground stays as with a green tree
    CHECK(at(red, 6, 10).g > at(red, 6, 10).r);      // green
}

TEST_CASE("seasons: in autumn the ground between the trees is the meadow's green") {
    // 0: a meadow; 1: a forest tile, a crown of leaves and grass-coloured leaves above, grass below.
    struct Wood final : render::SpriteSource {
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t, std::uint32_t& w, std::uint32_t& h) const override { w = h = 12; }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            constexpr assets::Rgba kLeaf{50, 120, 30, 255};
            rgba.clear();
            for (int y = 0; y < 12; ++y) {
                for (int x = 0; x < 12; ++x) {
                    const assets::Rgba c = i == 0 || y >= 4 || (x + y) % 2 == 0 ? kGrass : kLeaf;
                    rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
                }
            }
            return true;
        }
    };
    const Wood wood;
    const render::SeasonSource autumn(wood, render::Season::Autumn, {true, true}, {true, false}, {false, true}, 0, {},
                                      {}, {0, static_cast<std::uint8_t>(render::LeafTone::Golden)});
    std::vector<std::uint8_t> rgba;
    REQUIRE(autumn.pixels(1, rgba));
    const auto at = [&](int x, int y) {
        const auto p = static_cast<std::size_t>((y * 12 + x) * 4);
        return assets::Rgba{rgba[p], rgba[p + 1], rgba[p + 2], 255};
    };
    std::vector<std::uint8_t> meadow;
    REQUIRE(autumn.pixels(0, meadow));
    CHECK(same(at(6, 10), assets::Rgba{meadow[0], meadow[1], meadow[2], 255}));  // the ground as the meadow
    CHECK(at(5, 1).r > at(5, 1).b + 40);  // a leaf of the grass's colour in the crown turns with the others
    CHECK(at(4, 1).r > at(4, 1).b + 40);  // the leaves golden
}

TEST_CASE("seasons: in autumn a patch of the grass's colours high in a crown turns, the ground stays") {
    // 0: a meadow; 1: a forest tile 12 x 20, a crown of leaves with a patch of grass-coloured leaves
    // at its top right, the tile's diamond of grass below.
    struct Wood final : render::SpriteSource {
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t i, std::uint32_t& w, std::uint32_t& h) const override {
            w = 12;
            h = i == 0 ? 12 : 20;
        }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            constexpr assets::Rgba kLeaf{50, 120, 30, 255};
            rgba.clear();
            for (int y = 0; y < (i == 0 ? 12 : 20); ++y) {
                for (int x = 0; x < 12; ++x) {
                    const assets::Rgba c = i == 0 || y >= 14 || (x >= 6 && y < 6) ? kGrass : kLeaf;
                    rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
                }
            }
            return true;
        }
    };
    const Wood wood;
    const render::SeasonSource autumn(wood, render::Season::Autumn, {true, true}, {true, false}, {false, true}, 0, {},
                                      {}, {0, static_cast<std::uint8_t>(render::LeafTone::Golden)});
    std::vector<std::uint8_t> rgba;
    REQUIRE(autumn.pixels(1, rgba));
    const auto at = [&](int x, int y) {
        const auto p = static_cast<std::size_t>((y * 12 + x) * 4);
        return assets::Rgba{rgba[p], rgba[p + 1], rgba[p + 2], 255};
    };
    CHECK(at(9, 2).r > at(9, 2).b + 40);  // the patch in the crown golden, no meadow above the diamond
    CHECK(at(6, 18).g > at(6, 18).r);     // the ground on the diamond green
}

TEST_CASE("seasons: in autumn a big crown turns also where it hangs down over the diamond") {
    // 0: a meadow; 1: a forest tile 24 x 30 (its diamond from row 18, its middle row 24): a crown of
    // leaves mixed with grass-coloured ones, hanging down to row 22 in the middle (columns 6 .. 17), grass around it.
    struct Wood final : render::SpriteSource {
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t i, std::uint32_t& w, std::uint32_t& h) const override {
            w = i == 0 ? 12 : 24;
            h = i == 0 ? 12 : 30;
        }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            constexpr assets::Rgba kLeaf{50, 120, 30, 255};
            rgba.clear();
            for (int y = 0; y < (i == 0 ? 12 : 30); ++y) {
                for (int x = 0; x < (i == 0 ? 12 : 24); ++x) {
                    const bool crown = y < 18 || (y < 23 && x >= 6 && x < 18);
                    const assets::Rgba c = i == 0 || !crown || (x + y) % 2 == 0 ? kGrass : kLeaf;
                    rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
                }
            }
            return true;
        }
    };
    const Wood wood;
    const render::SeasonSource autumn(wood, render::Season::Autumn, {true, true}, {true, false}, {false, true}, 0, {},
                                      {}, {0, static_cast<std::uint8_t>(render::LeafTone::Golden)});
    std::vector<std::uint8_t> rgba;
    REQUIRE(autumn.pixels(1, rgba));
    const auto at = [&](int x, int y) {
        const auto p = static_cast<std::size_t>((y * 24 + x) * 4);
        return assets::Rgba{rgba[p], rgba[p + 1], rgba[p + 2], 255};
    };
    CHECK(at(12, 20).r > at(12, 20).b + 40);  // a grass-coloured leaf low in the hanging crown golden
    CHECK(at(13, 20).r > at(13, 20).b + 40);  // and a leaf beside it
    CHECK(at(3, 26).g > at(3, 26).r);         // the ground beside the crown green
    CHECK(at(12, 28).g > at(12, 28).r);       // and below it
}

TEST_CASE("seasons: in autumn only a few grown broadleaf kinds of the northern forest turn") {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    std::string cod = "Objekt: HAUS\n";
    for (std::uint32_t k = 0; k < 11; ++k) {  // Wald (1) .. (11): growing (5 frames), then grown
        const std::uint32_t gfx = 1444 + 6 * k;
        cod += "  @Nummer: " + std::to_string(2 * k) + "\n  Id: " + std::to_string(21303 + 2 * k) +
               "\n  Gfx: " + std::to_string(gfx) + "\n  Size: 1, 1\n  Kind: 10\n  AnimAnz: 5\n  AnimAdd: 1\n";
        cod += "  @Nummer: " + std::to_string(2 * k + 1) + "\n  Id: " + std::to_string(21304 + 2 * k) +
               "\n  Gfx: " + std::to_string(gfx + 5) + "\n  Size: 1, 1\n  Kind: 10\n";
    }
    cod += "  @Nummer: 22\n  Id: 22802\n  Gfx: 1515\n  Size: 1, 1\n  Kind: 10\nEndObj\n";  // a palm
    auto table = assets::BuildingTable::from_cod(assets::cod::parse(cod, types));
    REQUIRE(table.ok());
    const std::vector<std::uint8_t> tones = render::autumn_tree_tones(*table);
    const auto tone = [&](std::uint32_t sprite) {
        return static_cast<render::LeafTone>(sprite < tones.size() ? tones[sprite] : 0U);
    };
    int turned = 0;
    for (std::uint32_t k = 0; k < 11; ++k) {
        const std::uint32_t gfx = 1444 + 6 * k;
        for (std::uint32_t f = 0; f < 5; ++f) {
            CHECK(tone(gfx + f) == render::LeafTone::Green);  // the young trees stay green
        }
        turned += tone(gfx + 5) != render::LeafTone::Green ? 1 : 0;
    }
    CHECK(turned == 4);
    CHECK(tone(1444 + 5) == render::LeafTone::Green);           // conifers
    CHECK(tone(1444 + 6 * 3 + 5) == render::LeafTone::Yellow);  // the broad crown
    CHECK(tone(1444 + 6 * 4 + 5) == render::LeafTone::Red);     // the round crown
    CHECK(tone(1515) == render::LeafTone::Green);               // the palms
}

TEST_CASE("seasons: ground, forest and fields are nature, buildings and roads are not") {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Gfx: 10\n  Size: 1, 1\n  Kind: 11\n  RandAnz: 3\n  RandAdd: 2\n"
        "  @Nummer: +1\n  Id: 20201\n  Gfx: 40\n  Size: 1, 1\n  Kind: 1\n"
        "  @Nummer: +1\n  Id: 20301\n  Gfx: 72\n  Size: 1, 1\n  Kind: 14\n"  // a building on the field's sprite"
        "  @Nummer: +1\n  Id: 20605\n  Gfx: 50\n  Size: 2, 2\n  Kind: 14\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n  EndObj\n"
        "  @Nummer: +1\n  Id: 21401\n  Gfx: 70\n  Size: 1, 1\n  Kind: 14\n  AnimAnz: 4\n  AnimAdd: 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n  EndObj\n"
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    const auto ranges = render::nature_sprites(*table);
    REQUIRE(ranges.size() >= 2);
    CHECK(ranges[0].first == 10);  // the meadow
    CHECK(ranges[0].second == 1);
    CHECK(ranges[1].first == 70);  // the growing field in each frame, but the building's sprite
    CHECK(ranges[1].second == 2);
    REQUIRE(ranges.size() == 3);
    CHECK(ranges[2].first == 73);
    CHECK(ranges[2].second == 1);
    const auto ground = render::ground_sprites(*table);
    REQUIRE(ground.size() == 1);
    CHECK(ground[0].first == 10);  // the meadow alone
}

TEST_CASE("seasons: orange flowers in a winter meadow go under the snow, a sandy beach does not") {
    // 6 x 6: grass with two orange pixels in its middle, or all sand.
    class Meadow final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override { width = height = 6; }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            rgba.clear();
            for (int p = 0; p < 36; ++p) {
                const assets::Rgba c = i == 1 || p == 14 || p == 15 ? assets::Rgba{200, 110, 40, 255} : kGrass;
                rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
            }
            return true;
        }
    };
    const Meadow meadow;
    const render::SeasonSource winter(meadow, render::Season::Winter, {true, true});
    std::vector<std::uint8_t> rgba;
    REQUIRE(winter.pixels(0, rgba));
    CHECK(rgba[14 * 4 + 2] > 180);  // the flower is white, its blue as high as the snow's
    REQUIRE(winter.pixels(1, rgba));
    CHECK(rgba[14 * 4] == 200);  // the sand as it was
    CHECK(rgba[14 * 4 + 2] == 40);
}

TEST_CASE("seasons: a slate roof keeps its colour in winter though the meadow has its dark green") {
    // Sprite 0, 8 x 8: all slate. Sprite 1: the plain ground, grass and the same slate green.
    class Roof final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override { width = height = 8; }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            rgba.clear();
            for (int p = 0; p < 64; ++p) {
                const assets::Rgba c = i == 1 && p % 2 == 0 ? kGrass : assets::Rgba{80, 100, 75, 255};
                rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
            }
            return true;
        }
    };
    const Roof roof;
    std::vector<std::uint8_t> summer;
    REQUIRE(roof.pixels(0, summer));
    const std::vector<bool> nature{false, true};
    std::vector<std::uint8_t> rgba;
    REQUIRE(render::SeasonSource(roof, render::Season::Winter, nature, nature).pixels(0, rgba));
    CHECK(rgba == summer);
}

TEST_CASE("seasons: a dark verge beside a building's grass changes, the same dark green in its roof does not") {
    // Sprite 0, 10 x 8: four columns of grass, a dark green verge, roof with a dark green column.
    // Sprite 1: the plain ground, of grass and that dark green.
    class Verge final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = 10;
            height = 8;
        }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            constexpr assets::Rgba kDark{30, 70, 20, 255};
            rgba.clear();
            for (int p = 0; p < 80; ++p) {
                const int x = p % 10;
                const assets::Rgba c = i == 1             ? (p % 2 == 0 ? kGrass : kDark)
                                       : x < 4            ? kGrass
                                       : x == 4 || x == 8 ? kDark
                                                          : kRoof;
                rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
            }
            return true;
        }
    };
    const Verge verge;
    std::vector<std::uint8_t> summer;
    REQUIRE(verge.pixels(0, summer));
    const std::vector<bool> nature{false, true};
    std::vector<std::uint8_t> rgba;
    REQUIRE(render::SeasonSource(verge, render::Season::Winter, nature, nature).pixels(0, rgba));
    const std::size_t verge_px = (3 * 10 + 4) * 4;
    const std::size_t roof_px = (3 * 10 + 8) * 4;
    CHECK(rgba[verge_px] > 150);              // the verge under snow
    CHECK(rgba[roof_px] == summer[roof_px]);  // the roof's dark green as it was
    CHECK(rgba[roof_px + 1] == summer[roof_px + 1]);
}

TEST_CASE("seasons: in winter a forest's dark branches show through the snow") {
    // 5 x 5 leaves with a dark branch in the middle.
    class Tree final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 1; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override { width = height = 5; }
        bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override {
            rgba.clear();
            for (int p = 0; p < 25; ++p) {
                const assets::Rgba c = p == 12 ? assets::Rgba{40, 28, 16, 255} : kGrass;
                rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
            }
            return true;
        }
    };
    const Tree tree;
    std::vector<std::uint8_t> meadow;
    std::vector<std::uint8_t> forest;
    REQUIRE(render::SeasonSource(tree, render::Season::Winter, {true}).pixels(0, meadow));
    REQUIRE(render::SeasonSource(tree, render::Season::Winter, {true}, {}, {true}).pixels(0, forest));
    CHECK(forest[0] == meadow[0]);                // the leaves as white as a meadow's
    CHECK(forest[12 * 4] + 40 < meadow[12 * 4]);  // the branch darker than the snow around it
}

TEST_CASE("seasons: snow on red tiles, not on a wall below or beside their roof") {
    // 21 x 60, open sky above row 5. Left (x 0..9): red tiles over a dark grey wall; x 10 plaster;
    // right (x 11..20): a wall in slate's colours from the sky down to row 44; plaster below both, the plate at the
    // foot.
    constexpr std::uint32_t kW = 21;
    constexpr std::uint32_t kH = 60;
    constexpr assets::Rgba kSlate{60, 64, 72, 255};
    constexpr assets::Rgba kPlaster{220, 210, 180, 255};
    std::vector<std::uint8_t> rgba(std::size_t{kW} * kH * 4, 0);
    const auto at = [&](std::uint32_t x, std::uint32_t y) { return (std::size_t{y} * kW + x) * 4; };
    for (std::uint32_t y = 5; y < kH; ++y) {
        for (std::uint32_t x = 0; x < kW; ++x) {
            assets::Rgba c = kPlaster;
            if (x < 10 && y < 25) {
                c = kRoof;
            } else if (x < 10 && y < 36) {
                c = kSlate;  // a shaded wall in the slate's colours
            } else if (x > 10 && y < 45) {
                c = kSlate;
            }
            rgba[at(x, y)] = c.r;
            rgba[at(x, y) + 1] = c.g;
            rgba[at(x, y) + 2] = c.b;
            rgba[at(x, y) + 3] = 255;
        }
    }
    const std::vector<std::uint8_t> summer = rgba;
    render::snow_on_roofs(rgba, kW, kH, 0);
    CHECK(rgba[at(4, 15)] > 180);  // the tiles under snow
    CHECK(rgba[at(4, 15) + 1] > 180);
    CHECK(rgba[at(4, 30)] == summer[at(4, 30)]);    // the wall below them as it was
    CHECK(rgba[at(15, 8)] == summer[at(15, 8)]);    // the one beside them too, up to its top
    CHECK(rgba[at(10, 50)] == summer[at(10, 50)]);  // the plaster as it was
}

TEST_CASE("seasons: a dock in winter is drawn in the picture of its place, the pattern going on to its neighbours") {
    render::DockSnowTable table;
    table.first.emplace(5, 100);  // dock sprite 5: pictures 100 .. 115
    table.tile_width = 64;
    const auto drawn = [&](std::uint32_t sprite, std::int32_t x, std::int32_t y) {
        render::DrawCommand c;
        c.sprite = sprite;
        c.x = x;
        c.y = y;
        render::dock_snow_commands(std::span<render::DrawCommand>(&c, 1), table);
        return c.sprite;
    };
    CHECK(drawn(5, 0, 0) == 100);
    CHECK(drawn(5, 32, 16) == 101);    // one step along the map's one axis
    CHECK(drawn(5, -32, 16) == 104);   // and along the other
    CHECK(drawn(5, 128, 64) == 100);   // the pattern repeats every kDockPeriod tiles
    CHECK(drawn(5, -32, -16) == 103);  // also before the origin
    CHECK(drawn(6, 32, 16) == 6);      // no dock: as it was
}

TEST_CASE("seasons: a slate roof lies under snow down to its eaves, deeper than the old cap, the wall below bare") {
    // 21 x 90, open sky above row 5: slate down to row 40 (36 rows), plaster below, the plate at the foot.
    constexpr std::uint32_t kW = 21;
    constexpr std::uint32_t kH = 90;
    constexpr assets::Rgba kSlate{60, 64, 72, 255};
    constexpr assets::Rgba kPlaster{220, 210, 180, 255};
    std::vector<std::uint8_t> rgba(std::size_t{kW} * kH * 4, 0);
    const auto at = [&](std::uint32_t x, std::uint32_t y) { return (std::size_t{y} * kW + x) * 4; };
    for (std::uint32_t y = 5; y < kH; ++y) {
        for (std::uint32_t x = 0; x < kW; ++x) {
            const assets::Rgba c = y < 41 ? kSlate : kPlaster;
            rgba[at(x, y)] = c.r;
            rgba[at(x, y) + 1] = c.g;
            rgba[at(x, y) + 2] = c.b;
            rgba[at(x, y) + 3] = 255;
        }
    }
    const std::vector<std::uint8_t> summer = rgba;
    render::snow_on_roofs(rgba, kW, kH, 0);
    for (const std::uint32_t y : {6U, 20U, 36U}) {  // evenly white from the sky to near the eaves
        CHECK(rgba[at(10, y)] > 150);
        CHECK(rgba[at(10, y)] == rgba[at(10, 6)]);
    }
    CHECK(rgba[at(10, 55)] == summer[at(10, 55)]);  // the wall as it was
}

TEST_CASE("seasons: a blue roof under snow, a green copper roof bare") {
    constexpr std::uint32_t kW = 10;
    constexpr std::uint32_t kH = 60;
    constexpr assets::Rgba kBlue{70, 110, 190, 255};
    constexpr assets::Rgba kCopper{40, 170, 150, 255};
    constexpr assets::Rgba kPlaster{220, 210, 180, 255};
    for (const assets::Rgba roof : {kBlue, kCopper}) {  // of 20 rows under the sky
        std::vector<std::uint8_t> rgba(std::size_t{kW} * kH * 4, 0);
        for (std::size_t p = std::size_t{5} * kW; p < std::size_t{kW} * kH; ++p) {
            const assets::Rgba c = p >= std::size_t{25} * kW ? kPlaster : roof;
            rgba[p * 4] = c.r;
            rgba[p * 4 + 1] = c.g;
            rgba[p * 4 + 2] = c.b;
            rgba[p * 4 + 3] = 255;
        }
        render::snow_on_roofs(rgba, kW, kH, 0);
        const std::size_t at = (std::size_t{15} * kW + 4) * 4;
        CHECK((rgba[at] > 180) == (roof.r == kBlue.r));
        CHECK((rgba[at + 1] == roof.g) == (roof.r == kCopper.r));
    }
}

TEST_CASE("seasons: a dock in winter lies wholly under a thin, even cover of snow, its stone showing through") {
    // One dock sprite, a tile of 64 x 32 of grey stone.
    class Dock final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 1; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = 64;
            height = 32;
        }
        bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override {
            rgba.assign(std::size_t{64} * 32 * 4, 100);
            for (std::size_t p = 3; p < rgba.size(); p += 4) {
                rgba[p] = 255;
            }
            return true;
        }
    };
    const Dock dock;
    const render::DockSnowSource snow(dock, {{0, 1}}, 0);
    REQUIRE(snow.count() == render::kDockVariants);
    std::vector<std::uint8_t> rgba;
    int lightest = 0;
    int darkest = 255;
    for (std::uint32_t i = 0; i < snow.count(); ++i) {
        REQUIRE(snow.pixels(i, rgba));
        for (std::uint32_t y = 4; y < 28; ++y) {
            for (std::uint32_t x = 16; x < 48; ++x) {
                if (std::abs(static_cast<int>(x) - 32) * 16 + std::abs(static_cast<int>(y) - 16) * 32 <= 400) {
                    const int r = rgba[(std::size_t{y} * 64 + x) * 4];
                    lightest = std::max(lightest, r);
                    darkest = std::min(darkest, r);
                }
            }
        }
    }
    CHECK(darkest > 130);            // no bare stone
    CHECK(lightest < 185);           // nor a thick white patch: the stone shows through everywhere
    CHECK(lightest - darkest < 40);  // drifts of low contrast
}

namespace {

/// A block of planks (or stakes) `width` wide from under the open sky (row 5) down to row 59.
std::vector<std::uint8_t> planks(std::uint32_t width) {
    constexpr assets::Rgba kWood{115, 75, 40, 255};
    std::vector<std::uint8_t> rgba(std::size_t{width} * 60 * 4, 0);
    for (std::size_t p = std::size_t{width} * 5; p < std::size_t{width} * 60; ++p) {
        rgba[p * 4] = kWood.r;
        rgba[p * 4 + 1] = kWood.g;
        rgba[p * 4 + 2] = kWood.b;
        rgba[p * 4 + 3] = 255;
    }
    return rgba;
}

}  // namespace

TEST_CASE("seasons: a palisade and a lone stake take snow only at their tips, a wall of planks deeper") {
    constexpr std::uint32_t kW = 21;
    const auto at = [](std::uint32_t w, std::uint32_t x, std::uint32_t y) { return (std::size_t{y} * w + x) * 4; };
    const std::vector<std::uint8_t> summer = planks(kW);
    std::vector<std::uint8_t> wall = summer;
    std::vector<std::uint8_t> palisade = summer;
    render::snow_on_roofs(wall, kW, 60, 0);
    render::snow_on_roofs(palisade, kW, 60, 0, true);
    CHECK(wall[at(kW, 10, 6)] > 150);  // both white at the top
    CHECK(palisade[at(kW, 10, 6)] > 150);
    CHECK(wall[at(kW, 10, 20)] > 150);                          // the wall's planks deeper down
    CHECK(palisade[at(kW, 10, 20)] == summer[at(kW, 10, 20)]);  // the palisade's face as it was

    std::vector<std::uint8_t> stake = planks(4);  // 4 pixels wide, the sky on both sides
    const std::vector<std::uint8_t> bare = stake;
    render::snow_on_roofs(stake, 4, 60, 0);
    CHECK(stake[at(4, 1, 6)] > 150);                   // its tip white
    CHECK(stake[at(4, 1, 20)] == bare[at(4, 1, 20)]);  // its shaft as it was
}

TEST_CASE("seasons: on a wall the snow of a narrow top does not run down its face of the same colour") {
    // A merlon 9 pixels wide of blue-grey stone from under the open sky (row 5) down to row 59.
    constexpr std::uint32_t kW = 9;
    constexpr assets::Rgba kStone{66, 90, 102, 255};
    std::vector<std::uint8_t> summer(std::size_t{kW} * 60 * 4, 0);
    for (std::size_t p = std::size_t{kW} * 5; p < std::size_t{kW} * 60; ++p) {
        summer[p * 4] = kStone.r;
        summer[p * 4 + 1] = kStone.g;
        summer[p * 4 + 2] = kStone.b;
        summer[p * 4 + 3] = 255;
    }
    const auto at = [](std::uint32_t x, std::uint32_t y) { return (std::size_t{y} * kW + x) * 4; };
    std::vector<std::uint8_t> roof = summer;
    std::vector<std::uint8_t> wall = summer;
    render::snow_on_roofs(roof, kW, 60, 0);
    render::snow_on_roofs(wall, kW, 60, 0, true);
    CHECK(roof[at(4, 20)] > 150);                 // on a building a blue roof, under snow far down
    CHECK(wall[at(4, 20)] == summer[at(4, 20)]);  // on a wall the face as it was
}

TEST_CASE("seasons: on a building only the grass's greens change in winter, not the desert's yellows") {
    // Sprite 0, 8 x 8: a building's patch of the desert's yellow (clay, a forge's fire) beside a patch
    // of grass all in shade. Sprite 1: the plain ground, of grass, its dark green and that yellow.
    class Yard final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override { width = height = 8; }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            rgba.clear();
            for (int p = 0; p < 64; ++p) {
                const assets::Rgba c = i == 1 ? (p % 3 == 0   ? kGrass
                                                 : p % 3 == 1 ? kShade
                                                              : kYellow)
                                              : (p % 8 < 4 ? kYellow : kShade);
                rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
            }
            return true;
        }
    };
    const Yard yard;
    std::vector<std::uint8_t> summer;
    REQUIRE(yard.pixels(0, summer));
    const std::vector<bool> nature{false, true};
    std::vector<std::uint8_t> rgba;
    REQUIRE(render::SeasonSource(yard, render::Season::Winter, nature, nature).pixels(0, rgba));
    const std::size_t yellow = (3 * 8 + 1) * 4;
    const std::size_t shade = (3 * 8 + 6) * 4;
    CHECK(rgba[yellow] == summer[yellow]);  // the yellow as it was
    CHECK(rgba[yellow + 2] == summer[yellow + 2]);
    CHECK(rgba[shade] > 150);  // the grass in shade under snow, though no bright grass is near
}

TEST_CASE("seasons: in winter the plain ground's sand lies evenly under snow") {
    // A ground tile of 16 x 8 (the diamond), mostly sand with a few blades of grass.
    class Desert final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 1; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = 16;
            height = 8;
        }
        bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override {
            rgba.clear();
            for (int p = 0; p < 128; ++p) {
                const assets::Rgba c = p % 11 == 0 ? kGrass : kSand;
                rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
            }
            return true;
        }
    };
    const Desert desert;
    std::vector<std::uint8_t> rgba;
    REQUIRE(render::SeasonSource(desert, render::Season::Winter, {true}, {true}).pixels(0, rgba));
    const std::size_t middle = (4 * 16 + 8) * 4;
    CHECK(rgba[middle] > 150);  // sand far from any grass white
    CHECK(rgba[middle + 2] > 150);
}

TEST_CASE("seasons: in winter the plain ground's sand lies under snow out to the edges of its diamond") {
    // A tile's diamond of sand, 64 x 31 as the largest zoom's: its edges show no line of sand.
    class Tile final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 1; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = 64;
            height = 31;
        }
        bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override {
            rgba.assign(64 * 31 * 4, 0);
            for (int y = 0; y < 31; ++y) {
                const int w = 4 * ((y < 16 ? y : 30 - y) + 1);
                for (int x = 32 - w / 2; x < 32 + w / 2; ++x) {
                    const auto p = static_cast<std::size_t>(y * 64 + x) * 4;
                    rgba[p] = kSand.r;
                    rgba[p + 1] = kSand.g;
                    rgba[p + 2] = kSand.b;
                    rgba[p + 3] = 255;
                }
            }
            return true;
        }
    };
    const Tile tile;
    std::vector<std::uint8_t> rgba;
    REQUIRE(render::SeasonSource(tile, render::Season::Winter, {true}, {true}).pixels(0, rgba));
    for (std::size_t p = 0; p * 4 < rgba.size(); ++p) {
        if (rgba[p * 4 + 3] != 0) {
            CHECK(rgba[p * 4 + 2] > 150);  // white, not sand
        }
    }
}

TEST_CASE("seasons: the southern islands in winter keep summer's greens, their water is winter's") {
    /// Sprite 0: grass and sea (nature); sprite 1: a roof.
    class Coast final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const override {
            width = i == 0 ? 2 : 1;
            height = 1;
        }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            rgba = i == 0 ? std::vector<std::uint8_t>{kGrass.r,     kGrass.g,     kGrass.b,     255,
                                                      kTurquoise.r, kTurquoise.g, kTurquoise.b, 255}
                          : std::vector<std::uint8_t>{kRoof.r, kRoof.g, kRoof.b, 255};
            return true;
        }
    } coast;
    const render::SouthWinterSource south(coast, {true, false});
    REQUIRE(south.count() == 2);
    std::vector<std::uint8_t> rgba;
    REQUIRE(south.pixels(0, rgba));
    CHECK(same({rgba[0], rgba[1], rgba[2], rgba[3]}, kGrass));  // no snow
    CHECK(same({rgba[4], rgba[5], rgba[6], rgba[7]}, render::season_colour(kTurquoise, render::Season::Winter)));
    REQUIRE(south.pixels(1, rgba));
    CHECK(same({rgba[0], rgba[1], rgba[2], rgba[3]}, kRoof));  // no snow on the roof either
}

TEST_CASE("seasons: in the tropics' dry season the grass dries, trees, fields, water and roofs stay") {
    using render::Season;
    CHECK(render::dry_season(Season::Winter));
    CHECK(render::dry_season(Season::Spring));
    CHECK(!render::dry_season(Season::Summer));
    CHECK(!render::dry_season(Season::Autumn));
    const assets::Rgba dry = render::dry_colour(kGrass);
    CHECK(dry.r > kGrass.r + 20);  // yellower
    CHECK(dry.g > dry.b);
    for (const assets::Rgba& c : {kTurquoise, kRoof, kGrey, kSand}) {
        CHECK(same(render::dry_colour(c), c));
    }
    CHECK(render::dry_colour(assets::Rgba{60, 140, 40, 0}).a == 0);

    /// Sprites of grass alone: 0 a meadow, 1 a tree's crown above its tile, 2 a field, 3 a roof.
    class Land final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 4; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = 16;
            height = 24;
        }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            const assets::Rgba c = i == 3 ? kRoof : kGrass;
            rgba.clear();
            for (std::size_t p = 0; p < std::size_t{16} * 24; ++p) {
                rgba.insert(rgba.end(), {c.r, c.g, c.b, 255});
            }
            return true;
        }
    } land;
    const std::array<assets::Rgba, 3> palette{kGrass, kTurquoise, kRoof};
    for (const bool cached : {false, true}) {
        const auto source = render::dry_season_source(
            land, {true, true, true, false}, {true, false, false, false}, {false, true, true, false},
            {false, false, true, false},
            cached ? std::span<const assets::Rgba>(palette) : std::span<const assets::Rgba>{});
        const auto pixel = [&](std::uint32_t sprite, std::size_t x, std::size_t y) {
            std::vector<std::uint8_t> rgba;
            REQUIRE(source->pixels(sprite, rgba));
            const std::size_t p = (y * 16 + x) * 4;
            return assets::Rgba{rgba[p], rgba[p + 1], rgba[p + 2], rgba[p + 3]};
        };
        CHECK(same(pixel(0, 8, 20), dry));
        CHECK(same(pixel(1, 8, 2), kGrass));  // the crown
        CHECK(same(pixel(1, 8, 20), dry));    // the ground under it
        CHECK(same(pixel(2, 8, 20), kGrass));
        CHECK(same(pixel(3, 8, 20), kRoof));
    }
}

TEST_CASE("sprite atlas: copies take the other sprites' pictures where their own are empty") {
    /// Two sprites, the first empty in the second sheet.
    class Sheet final : public render::SpriteSource {
    public:
        explicit Sheet(bool gap) : m_gap(gap) {}
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const override {
            width = height = m_gap && i == 0 ? 0 : 1;
        }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            const assets::Rgba c = m_gap ? kGrass : kRoof;
            rgba = {c.r, c.g, c.b, c.a};
            return !(m_gap && i == 0);
        }

    private:
        bool m_gap;
    };
    const Sheet full(false);
    const Sheet gap(true);
    const std::array<const render::SpriteSource*, 2> sheets{&full, &gap};
    auto atlas = render::SpriteAtlas::build(sheets, 64);
    REQUIRE(atlas.ok());
    render::SpriteAtlas& a = *atlas;
    const std::uint32_t copy = a.append_copies(a.sheet_base(1), a.sheet_base(0), 2);
    CHECK(a.same_picture(copy, a.sheet_base(0)));
    CHECK(a.same_picture(copy + 1, a.sheet_base(1) + 1));
    CHECK(!a.same_picture(copy + 1, a.sheet_base(0) + 1));
}

TEST_CASE("seasons: a gable's wall of planks under its steep edges stays bare, a roof under a flat edge takes snow") {
    // 81 x 90: on the left a gable of planks (its edges rise 1 in 1 to its tip at row 5), on the right a
    // roof of shingles in a darker brown that meets the sky along a flat ridge at row 5; the plate at the foot.
    constexpr std::uint32_t kW = 81;
    constexpr std::uint32_t kH = 90;
    constexpr assets::Rgba kPlanks{140, 95, 50, 255};
    constexpr assets::Rgba kShingles{60, 40, 20, 255};
    std::vector<std::uint8_t> rgba(std::size_t{kW} * kH * 4, 0);
    const auto at = [&](std::uint32_t x, std::uint32_t y) { return (std::size_t{y} * kW + x) * 4; };
    for (std::uint32_t y = 5; y < kH; ++y) {
        for (std::uint32_t x = 0; x < kW; ++x) {
            const std::uint32_t off = x < 20 ? 20 - x : x - 20;
            if (x <= 40 && y < 5 + off) {
                continue;  // the sky beside the gable's tip
            }
            const assets::Rgba c = x <= 40 ? kPlanks : kShingles;
            rgba[at(x, y)] = c.r;
            rgba[at(x, y) + 1] = c.g;
            rgba[at(x, y) + 2] = c.b;
            rgba[at(x, y) + 3] = 255;
        }
    }
    const std::vector<std::uint8_t> summer = rgba;
    render::snow_on_roofs(rgba, kW, kH, 0);
    CHECK(rgba[at(20, 15)] == summer[at(20, 15)]);  // the gable's wall below its tip as it was
    CHECK(rgba[at(10, 25)] == summer[at(10, 25)]);
    CHECK(rgba[at(65, 12)] > 150);  // the roof under the ridge under snow
}

TEST_CASE("seasons: a building of two tiles takes its snow as a whole, not cut at its sprites' edges") {
    // A slate roof over two tiles side by side (sprites of 64 x 80): flat under the sky at row 10 of the
    // first sprite; the second lies half a tile lower, so the roof runs over its top edge and in it
    // alone shows no sky.
    class TwoTiles final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = 64;
            height = 80;
        }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            constexpr assets::Rgba kSlate{60, 64, 72, 255};
            rgba.assign(64U * 80U * 4U, 0);
            const std::uint32_t lower = i == 0 ? 0 : 16;  // the second tile's sprite starts 16 rows lower
            for (std::uint32_t y = 0; y < 80; ++y) {
                for (std::uint32_t x = 0; y + lower >= 10 && x < 64; ++x) {
                    const std::size_t p = (std::size_t{y} * 64 + x) * 4;
                    rgba[p] = kSlate.r;
                    rgba[p + 1] = kSlate.g;
                    rgba[p + 2] = kSlate.b;
                    rgba[p + 3] = 255;
                }
            }
            return true;
        }
    };
    const TwoTiles source;
    const std::vector<bool> none(2, false);
    const auto at = [](std::uint32_t x, std::uint32_t y) { return (std::size_t{y} * 64 + x) * 4; };
    std::vector<std::uint8_t> apart;
    REQUIRE(render::SeasonSource(source, render::Season::Winter, none, none).pixels(1, apart));
    CHECK(apart[at(40, 5)] == 60);  // alone: no sky over the second sprite, no snow
    const std::vector<render::BuildingPicture> pictures{{.sprites = {{0, 0, 0}, {1, 1, 0}}}};
    const render::SeasonSource together(source, render::Season::Winter, none, none, {}, 0, {}, {}, {}, pictures);
    std::vector<std::uint8_t> first;
    std::vector<std::uint8_t> second;
    REQUIRE(together.pixels(1, second));
    REQUIRE(together.pixels(0, first));
    CHECK(first[at(10, 20)] > 150);   // under the ridge in the first sprite
    CHECK(second[at(40, 5)] > 150);   // and on in the second
    CHECK(second[at(40, 70)] == 60);  // far below the sky bare
}

TEST_CASE("seasons: the snow on an animated building's roof stays when something and its shadow move over it") {
    // One tile in five frames of 64 x 80: a slate roof under the sky at row 20; in each frame a light sail
    // of ten columns elsewhere stands before it from above the roof to row 50, its shadow right of it.
    class Mill final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 5; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = 64;
            height = 80;
        }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            constexpr assets::Rgba kSlate{60, 64, 72, 255};
            constexpr assets::Rgba kShadow{30, 32, 36, 255};
            constexpr assets::Rgba kSail{240, 230, 190, 255};
            rgba.assign(64U * 80U * 4U, 0);
            for (std::uint32_t y = 5; y < 80; ++y) {
                for (std::uint32_t x = 0; x < 64; ++x) {
                    const bool sail = x / 12 == i && x % 12 < 10 && y < 50;
                    if (y < 20 && !sail) {
                        continue;
                    }
                    const bool shadow = x / 12 == i + 1 && y < 50;
                    const assets::Rgba c = sail ? kSail : shadow ? kShadow : kSlate;
                    const std::size_t p = (std::size_t{y} * 64 + x) * 4;
                    rgba[p] = c.r;
                    rgba[p + 1] = c.g;
                    rgba[p + 2] = c.b;
                    rgba[p + 3] = 255;
                }
            }
            return true;
        }
    };
    const Mill source;
    const std::vector<bool> none(5, false);
    const std::vector<render::BuildingPicture> pictures{
        {.sprites = {{0, 0, 0, 0}, {1, 0, 0, 1}, {2, 0, 0, 2}, {3, 0, 0, 3}, {4, 0, 0, 4}}}};
    const render::SeasonSource winter(source, render::Season::Winter, none, none, {}, 0, {}, {}, {}, pictures);
    for (std::uint32_t i = 0; i < 5; ++i) {
        std::vector<std::uint8_t> rgba;
        REQUIRE(winter.pixels(i, rgba));
        for (std::uint32_t k = 0; k < 5; ++k) {
            const std::size_t p = (std::size_t{35} * 64 + k * 12 + 5) * 4;
            if (k == i) {
                CHECK(same({rgba[p], rgba[p + 1], rgba[p + 2], 255}, {240, 230, 190, 255}));  // the sail bare
                CHECK(rgba[(std::size_t{54} * 64 + k * 12 + 5) * 4] > 110);  // the roof below it under snow
            } else {
                CHECK(rgba[p] > 140);  // the roof beside it and in its shadow under snow
            }
        }
    }
}

TEST_CASE("seasons: the snow on the gallows lies still while the wood and the grass flicker and the man swings") {
    // Three frames of 64 x 71 as the gallows' pictures: wood in changing browns, a green or grey ground at the foot,
    // a man in the grass's green before the sky, a column further right in each. Sprite 3: a meadow.
    static constexpr assets::Rgba kMeadow{60, 120, 40, 255};
    static constexpr assets::Rgba kCobble{100, 95, 90, 255};
    static constexpr assets::Rgba kBrowns[] = {{54, 17, 4, 255}, {115, 33, 10, 255}, {166, 93, 37, 255}};
    static constexpr auto kMan = [](std::uint32_t i, std::uint32_t x, std::uint32_t y) {
        return x >= 28 + i && x < 38 + i && y >= 10 && y < 35;
    };
    class Gallows final : public render::SpriteSource {
    public:
        [[nodiscard]] std::uint32_t count() const override { return 4; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = 64;
            height = 71;
        }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            rgba.assign(std::size_t{64} * 71 * 4, 0);
            for (std::uint32_t y = 0; y < 71; ++y) {
                for (std::uint32_t x = 0; x < 64; ++x) {
                    assets::Rgba c{};
                    if (i == 3 || kMan(i, x, y)) {
                        c = kMeadow;
                    } else if (y >= 60) {
                        c = (x + i) % 3 == 0 ? kCobble : kMeadow;
                    } else if (y >= 35 || y < 8 || (x >= 20 && x < 23)) {
                        c = kBrowns[(x + y + i) % 3];
                    }
                    const std::size_t p = (std::size_t{y} * 64 + x) * 4;
                    rgba[p] = c.r;
                    rgba[p + 1] = c.g;
                    rgba[p + 2] = c.b;
                    rgba[p + 3] = c.a;
                }
            }
            return true;
        }
    };
    const Gallows source;
    const std::vector<bool> ground{false, false, false, true};
    const std::vector<render::BuildingPicture> pictures{
        {.sprites = {{0, 0, 0, 0}, {1, 0, 0, 1}, {2, 0, 0, 2}}, .snow = render::drawn_snow(20841, 0), .steady = true}};
    const render::SeasonSource winter(source, render::Season::Winter, ground, ground, {}, 0, {}, {}, {}, pictures);
    std::vector<std::vector<std::uint8_t>> summer(3);
    std::vector<std::vector<std::uint8_t>> snowed(3);
    for (std::uint32_t i = 0; i < 3; ++i) {
        REQUIRE(source.pixels(i, summer[i]));
        REQUIRE(winter.pixels(i, snowed[i]));
    }
    std::size_t moving = 0;
    std::size_t changed_men = 0;
    std::size_t snowy = 0;
    for (std::uint32_t y = 0; y < 71; ++y) {
        for (std::uint32_t x = 0; x < 64; ++x) {
            const std::size_t p = (std::size_t{y} * 64 + x) * 4;
            const auto under_snow = [&](std::uint32_t i) {
                return !std::equal(&snowed[i][p], &snowed[i][p] + 3, &summer[i][p]);
            };
            if (y >= 60) {  // the ground: one colour in all frames
                moving += !std::equal(&snowed[0][p], &snowed[0][p] + 3, &snowed[1][p]) ||
                                  !std::equal(&snowed[0][p], &snowed[0][p] + 3, &snowed[2][p])
                              ? 1U
                              : 0U;
                continue;
            }
            const bool boots = y >= 35 && y < 39 && x >= 29 && x < 40;  // before the platform, see below
            moving += !boots && (under_snow(0) != under_snow(1) || under_snow(0) != under_snow(2)) ? 1U : 0U;
            snowy += under_snow(0) ? 1U : 0U;
            for (std::uint32_t i = 0; i < 3; ++i) {
                changed_men += kMan(i, x, y) && under_snow(i) ? 1U : 0U;
            }
        }
    }
    CHECK(moving == 0);
    CHECK(changed_men == 0);
    CHECK(snowy > 200);
    // His boots before the platform stay bare in the frames they are there; snow lies behind them.
    const auto at_boot = [](std::uint32_t frame) {
        return render::snow_cover(render::drawn_snow(20841, 0), render::SnowShape::Kind::Area, 0, -40, 64, 71, 0, {},
                                  frame)[std::size_t{37} * 64 + 31];
    };
    CHECK(at_boot(0) == -1.0F);
    CHECK(at_boot(2) > 0.5F);
    for (std::uint32_t r = 1; r < 4; ++r) {  // one picture for all sides
        CHECK(render::drawn_snow(20841, r).data() == render::drawn_snow(20841, 0).data());
    }
}

TEST_CASE("seasons: the natives' and the pirates' buildings have snow drawn in every rotation") {
    for (const std::uint32_t building : {22201U, 22202U, 22203U, 22204U, 22205U, 22210U, 22231U, 22232U, 22233U, 22234U,
                                         22235U, 22240U, 22221U, 22222U, 22223U, 22224U}) {
        for (std::uint32_t r = 0; r < 4; ++r) {
            const auto shapes = render::drawn_snow(building, r);
            CHECK(!shapes.empty());
            CHECK(std::ranges::all_of(shapes, [&](const render::SnowShape& s) { return s.rotation == r; }));
        }
    }
    CHECK(!render::drawn_snow(22241, 0).empty());  // the tower of a single tile, on land and on the beach
    CHECK(!render::drawn_snow(22242, 0).empty());
    CHECK(render::drawn_snow(20501, 0).empty());

    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto table = assets::BuildingTable::from_cod(
        assets::cod::parse("Objekt: HAUS\n"
                           "  @Nummer: 0\n  Id: 22202\n  Gfx: 10\n  Size: 2, 2\n  Kind: 14\n  Rotate: 4\n"
                           "  @Nummer: +1\n  Id: 22241\n  Gfx: 40\n  Size: 1, 1\n  Kind: 6\n"
                           "  @Nummer: +1\n  Id: 20501\n  Gfx: 50\n  Size: 1, 1\n  Kind: 14\n"
                           "EndObj\n",
                           types));
    REQUIRE(table.ok());
    const auto pictures = render::building_pictures(*table);
    REQUIRE(pictures.size() == 5);  // the house's rotations and the tower; the other tile takes its snow alone
    CHECK(pictures[1].sprites.front().sprite == 14);
    CHECK(pictures[1].snow.data() == render::drawn_snow(22202, 1).data());
    CHECK(pictures[4].sprites.front().sprite == 40);
    CHECK(!pictures[4].snow.empty());
}

TEST_CASE("seasons: players' buildings with walls like their roofs have snow drawn in every rotation") {
    for (const std::uint32_t building :
         {20311U, 20313U, 20315U, 20503U, 20527U, 20601U, 20611U, 20655U, 20805U, 22003U, 22101U, 22105U, 22111U}) {
        for (std::uint32_t r = 0; r < 4; ++r) {
            CHECK(!render::drawn_snow(building, r).empty());
        }
    }
    for (const std::uint32_t castle : {20311U, 20313U, 20315U}) {  // on their battlements too, not on the roofs alone
        for (std::uint32_t r = 0; r < 4; ++r) {
            CHECK(std::ranges::any_of(render::drawn_snow(castle, r), [](const render::SnowShape& s) {
                return s.kind == render::SnowShape::Kind::Edge;
            }));
        }
    }
    // One picture for several sides or buildings: the same shapes.
    CHECK(render::drawn_snow(20311, 3).data() == render::drawn_snow(20311, 0).data());
    CHECK(render::drawn_snow(20611, 2).data() == render::drawn_snow(20605, 0).data());
    CHECK(render::drawn_snow(22101, 3).data() == render::drawn_snow(22101, 1).data());
}

TEST_CASE("seasons: columns in the colours of slate stay bare beside a roof of red tiles or copper") {
    // 40 x 60, open sky above row 5: a roof on the left, on the right a wall of slate's colours up to the sky.
    constexpr std::uint32_t kW = 40;
    constexpr std::uint32_t kH = 60;
    constexpr assets::Rgba kStone{60, 64, 72, 255};
    for (const assets::Rgba roof : {kRoof, assets::Rgba{40, 170, 150, 255}, kStone}) {
        std::vector<std::uint8_t> rgba(std::size_t{kW} * kH * 4, 0);
        for (std::uint32_t y = 5; y < kH; ++y) {
            for (std::uint32_t x = 0; x < kW; ++x) {
                const assets::Rgba c = x < 20 && y < 25 ? roof : kStone;
                const std::size_t at = (std::size_t{y} * kW + x) * 4;
                rgba[at] = c.r;
                rgba[at + 1] = c.g;
                rgba[at + 2] = c.b;
                rgba[at + 3] = 255;
            }
        }
        render::snow_on_roofs(rgba, kW, kH, 0);
        const std::size_t wall = (std::size_t{10} * kW + 30) * 4;
        CHECK((rgba[wall] == kStone.r) == (roof.r != kStone.r));  // alone it is a slate roof under snow
    }
}

TEST_CASE("seasons: a ruin takes snow only on its tops, as a wall") {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto table = assets::BuildingTable::from_cod(
        assets::cod::parse("Objekt: HAUS\n"
                           "  @Nummer: 0\n  Id: 22121\n  Gfx: 10\n  Size: 1, 1\n  Kind: 14\n  Destroyflg: 1\n"
                           "  @Nummer: +1\n  Id: 20501\n  Gfx: 50\n  Size: 1, 1\n  Kind: 14\n  Destroyflg: 0\n"
                           "EndObj\n",
                           types));
    REQUIRE(table.ok());
    const auto walls = render::wall_sprites(*table);
    REQUIRE(walls.size() == 1);
    CHECK(walls.front().first == 10);
}

TEST_CASE("seasons: drawn snow slides off the eaves unevenly, the same at each zoom level") {
    using Kind = render::SnowShape::Kind;
    static constexpr std::array<render::SnowShape, 1> kSlope{
        {{1, 0, Kind::Area, {{0, 0}, {64, 0}, {64, 32}, {0, 32}}}}};
    const auto eaves = [&](std::uint32_t zoom) {  // how far down the snow reaches in each column
        const std::uint32_t side = 64U >> zoom;
        const auto cover = render::snow_cover(kSlope, Kind::Area, 0, 0, side, side, zoom);
        std::vector<float> depth(side, 0.0F);
        for (std::size_t p = 0; p < cover.size(); ++p) {
            depth[p % side] += cover[p] * static_cast<float>(1U << zoom);
        }
        return depth;
    };
    const auto large = eaves(0);
    CHECK(std::ranges::max(large) <= 32.0F);
    const float least = std::ranges::min(std::span(large).subspan(8, 48));  // the steep edges melt too
    CHECK(least >= 20.0F);
    CHECK(std::ranges::max(large) - least >= 3.0F);
    const auto small = eaves(1);
    for (std::size_t x = 4; x + 4 < small.size(); ++x) {
        CHECK(std::abs(small[x] - 0.5F * (large[2 * x] + large[2 * x + 1])) < 2.5F);
    }
    CHECK(std::ranges::count(render::snow_cover(kSlope, Kind::Ground, 0, 0, 64, 64, 0), 0.0F) == 64 * 64);
}

TEST_CASE("seasons: drawn snow lies where it is drawn, bare stays as in summer, at each zoom level") {
    // One tile of clay with a patch of the meadow's green in its wall; sprite 1 is that meadow.
    static constexpr assets::Rgba kClay{190, 160, 100, 255};
    static constexpr assets::Rgba kShadow{18, 40, 8, 255};  // the grass in the hut's shadow, right in front
    class Hut final : public render::SpriteSource {
    public:
        explicit Hut(std::uint32_t zoom) : m_side(64U >> zoom) {}
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = height = m_side;
        }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            rgba.clear();
            for (std::uint32_t p = 0; p < m_side * m_side; ++p) {
                const bool shade = i == 0 && p % m_side * 4 / m_side == 2;
                const assets::Rgba c = i == 1 || p / m_side >= m_side * 3 / 4 ? (shade ? kShadow : kGrass) : kClay;
                rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
            }
            return true;
        }

    private:
        std::uint32_t m_side;
    };
    // The sprite's upper left pixel is (0, -33): its foot lies on the tile's lower edge.
    using Kind = render::SnowShape::Kind;
    static constexpr std::array<render::SnowShape, 5> kSnow{{
        {1, 0, Kind::Ground, {{0, -33}, {64, -33}, {64, 31}, {0, 31}}},
        {1, 0, Kind::Area, {{0, -33}, {64, -33}, {64, -13}, {0, -13}}},
        {1, 0, Kind::Bare, {{40, -33}, {64, -33}, {64, -13}, {40, -13}}},
        {1, 0, Kind::Bare, {{0, 0}, {32, 0}, {32, 31}, {0, 31}}},
        {1, 0, Kind::Edge, {{0, -1}, {64, -1}}, 4.0F},
    }};
    for (std::uint32_t zoom = 0; zoom < 3; ++zoom) {
        const Hut source(zoom);
        const render::SeasonSource winter(source, render::Season::Winter, {}, {false, true}, {}, zoom, {}, {}, {},
                                          {{.sprites = {{0, 0, 0}}, .snow = kSnow}});
        std::vector<std::uint8_t> rgba;
        REQUIRE(winter.pixels(0, rgba));
        const auto at = [&](std::uint32_t x, std::uint32_t y) {  // in pixels of the largest zoom level
            const std::size_t p = (std::size_t{y >> zoom} * (64U >> zoom) + (x >> zoom)) * 4;
            return assets::Rgba{rgba[p], rgba[p + 1], rgba[p + 2], rgba[p + 3]};
        };
        CHECK(at(20, 10).b > 180);        // the roof
        CHECK(same(at(50, 10), kClay));   // what stands before it
        CHECK(same(at(20, 26), kClay));   // the wall
        CHECK(at(20, 33).b > 180);        // the top of the edge
        CHECK(same(at(20, 42), kClay));   // the wall under it
        CHECK(same(at(10, 56), kGrass));  // green, drawn bare
        CHECK(at(40, 56).b > 140);        // the shaded grass
        CHECK(at(50, 56).b > 180);        // the grass beside it
    }
}

TEST_CASE("seasons: no memory for a building's picture ends neither the program nor the next try") {
    class Short final : public render::SpriteSource {  // the first look at a picture fails
    public:
        mutable std::atomic<bool> fails{true};
        [[nodiscard]] std::uint32_t count() const override { return 200; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override { width = height = 8; }
        bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override {
            if (fails.exchange(false)) {
                throw std::bad_alloc();
            }
            rgba.assign(std::size_t{8} * 8 * 4, 255);
            return true;
        }
    };
    const Short source;
    const auto throws = [&](const auto& work) {
        source.fails = true;
        try {
            work();
        } catch (const std::bad_alloc&) {
            return true;
        }
        return false;
    };
    const render::SeasonSource winter(source, render::Season::Winter, std::vector<bool>(200), {}, {}, 0, {}, {}, {},
                                      {{.sprites = {{0, 0, 0}, {1, 1, 0}}}});
    std::vector<std::uint8_t> rgba;
    CHECK(throws([&] { (void)winter.pixels(0, rgba); }));
    CHECK(winter.pixels(0, rgba));  // no longer waits for the try that failed

    // The same on the threads of an atlas.
    const render::SpriteSource* const sources[] = {&source};
    CHECK(throws([&] { (void)render::SpriteAtlas::build(sources, 256); }));
    CHECK(render::SpriteAtlas::build(sources, 256));
}

TEST_CASE("seasons: palette lookup matches direct calculation and prepare honours cancellation") {
    const std::array<assets::Rgba, 6> palette{{{40, 140, 50, 255},
                                               {25, 95, 35, 255},
                                               {30, 130, 180, 255},
                                               {180, 130, 80, 255},
                                               {140, 50, 40, 255},
                                               {90, 90, 95, 255}}};
    class PaletteScene final : public render::SpriteSource {
    public:
        explicit PaletteScene(std::array<assets::Rgba, 6> pal) : m_pal(pal) {}
        [[nodiscard]] std::uint32_t count() const override { return 4; }
        void size(std::uint32_t, std::uint32_t& width, std::uint32_t& height) const override {
            width = 16;
            height = 16;
        }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            rgba.assign(16U * 16U * 4U, 0);
            for (std::uint32_t y = 0; y < 16; ++y) {
                for (std::uint32_t x = 0; x < 16; ++x) {
                    const assets::Rgba c = m_pal[(x + y + i) % m_pal.size()];
                    const std::size_t p = (std::size_t{y} * 16 + x) * 4;
                    rgba[p] = c.r;
                    rgba[p + 1] = c.g;
                    rgba[p + 2] = c.b;
                    rgba[p + 3] = 255;
                }
            }
            return true;
        }

    private:
        std::array<assets::Rgba, 6> m_pal;
    };
    const PaletteScene scene(palette);
    const std::vector<bool> nature{true, true, false, false};
    const std::vector<bool> ground{true, false, false, false};
    const std::vector<bool> forest{false, true, false, false};
    for (const render::Season season : {render::Season::Spring, render::Season::Autumn, render::Season::Winter}) {
        const render::SeasonSource direct(scene, season, nature, ground, forest);
        const render::SeasonSource cached(scene, season, nature, ground, forest, 0, {}, {}, {}, {}, palette);
        cached.prepare();
        for (std::uint32_t i = 0; i < scene.count(); ++i) {
            std::vector<std::uint8_t> a;
            std::vector<std::uint8_t> b;
            REQUIRE(direct.pixels(i, a));
            REQUIRE(cached.pixels(i, b));
            CHECK(a == b);
        }
    }
    const render::SouthWinterSource sw_direct(scene, nature);
    const render::SouthWinterSource sw_cached(scene, nature, palette);
    for (std::uint32_t i = 0; i < scene.count(); ++i) {
        std::vector<std::uint8_t> a;
        std::vector<std::uint8_t> b;
        REQUIRE(sw_direct.pixels(i, a));
        REQUIRE(sw_cached.pixels(i, b));
        CHECK(a == b);
    }
    const render::SeasonSource winter(scene, render::Season::Winter, nature, ground, forest, 0, {}, {}, {},
                                      {{.sprites = {{2, 0, 0}, {3, 1, 0}}}}, palette);
    const std::atomic<bool> cancel{true};
    winter.prepare(&cancel);
    std::vector<std::uint8_t> px;
    CHECK(winter.pixels(2, px));  // on-demand fallback still works if prepare() was cancelled
    // Several sources read the same prepared picture: it is there for each of them.
    const render::SeasonSource shared(scene, render::Season::Winter, nature, ground, forest, 0, {}, {}, {},
                                      {{.sprites = {{2, 0, 0}, {3, 1, 0}}}}, palette);
    shared.prepare();
    for (int reader = 0; reader < 2; ++reader) {
        std::vector<std::uint8_t> again;
        CHECK(shared.pixels(2, again));
        CHECK(again == px);
    }
}
