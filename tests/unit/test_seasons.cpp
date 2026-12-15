// SPDX-License-Identifier: GPL-3.0-or-later
// Seasons over the map (render::season_at, season_colour, SeasonSource, SeasonSprites).

#include <algorithm>
#include <cstdlib>
#include <span>
#include <vector>

#include "../test_framework.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/render/seasons.hpp"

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
    CHECK(autumn.g - autumn.b < kGrass.g - kGrass.b);  // a little muted
    const assets::Rgba winter = render::season_colour(kGrass, Season::Winter);
    CHECK(winter.r > 180);  // snow
    CHECK(winter.g > 180);
    CHECK(winter.b > 180);
    const assets::Rgba spring = render::season_colour(kGrass, Season::Spring);
    CHECK(spring.g >= kGrass.g);       // fresher
    CHECK(spring.g <= kGrass.g + 15);  // but only a touch: no neon
    CHECK(spring.a == 255);
    // The water: summer's (the original's) turquoise, bluer in autumn and deep blue in winter.
    CHECK(same(render::season_colour(kTurquoise, Season::Spring), kTurquoise));
    const assets::Rgba cool = render::season_colour(kTurquoise, Season::Autumn);
    const assets::Rgba ice = render::season_colour(kTurquoise, Season::Winter);
    const auto blue = [](assets::Rgba c) { return static_cast<float>(c.b) / static_cast<float>(c.g); };
    CHECK(blue(cool) > blue(kTurquoise));
    CHECK(blue(ice) > blue(cool));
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
    CHECK(!same(at(rgba, 1, 4), kGrass));  // the grass dries
    CHECK(same(at(rgba, 6, 4), kGrass));   // the roof's pixel does not
}

TEST_CASE("seasons: in autumn a building's dark green band at the grass dries with it, a roof's green speck does not") {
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
    CHECK(!same(at(1, 4), kGrass));  // the grass dries
    CHECK(!same(at(4, 4), kBand));   // the band beside it too
    CHECK(same(at(6, 4), kSpeck));   // the roof's speck keeps its colour
    CHECK(same(at(5, 4), kRoof));
}

TEST_CASE("seasons: in autumn meadows dry a little, the forest keeps its green and the water cools") {
    struct Row final : render::SpriteSource {
        [[nodiscard]] std::uint32_t count() const override { return 1; }
        void size(std::uint32_t, std::uint32_t& w, std::uint32_t& h) const override {
            w = 2;
            h = 1;
        }
        bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override {
            rgba = {kGrass.r, kGrass.g, kGrass.b, 255, kTurquoise.r, kTurquoise.g, kTurquoise.b, 255};
            return true;
        }
    };
    const Row row;
    std::vector<std::uint8_t> meadow;
    std::vector<std::uint8_t> forest;
    std::vector<std::uint8_t> turned;
    REQUIRE(render::SeasonSource(row, render::Season::Autumn, {true}).pixels(0, meadow));
    REQUIRE(render::SeasonSource(row, render::Season::Autumn, {true}, {}, {true}).pixels(0, forest));
    REQUIRE(render::SeasonSource(row, render::Season::Autumn, {true}, {}, {true}, 0, {}, {}, {render::Leaves::Turn2})
                .pixels(0, turned));
    const assets::Rgba dry{meadow[0], meadow[1], meadow[2], 255};
    CHECK(dry.g < kGrass.g);                                                  // darker
    CHECK(dry.g - dry.b < kGrass.g - kGrass.b);                               // less saturated
    CHECK(dry.g > dry.r);                                                     // but green
    CHECK(same(assets::Rgba{forest[0], forest[1], forest[2], 255}, kGrass));  // a tree that does not turn
    CHECK(turned[0] > turned[1]);                                             // one that does: red
    const assets::Rgba cool = render::season_colour(kTurquoise, render::Season::Autumn);
    CHECK(same(assets::Rgba{meadow[4], meadow[5], meadow[6], 255}, cool));  // the sea as everywhere in autumn
}

TEST_CASE("seasons: in autumn the ground between the trees dries as the meadow does") {
    // 0: a meadow; 1: a forest tile, a crown of leaves and grass-coloured leaves above, grass below.
    struct Wood final : render::SpriteSource {
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t, std::uint32_t& w, std::uint32_t& h) const override {
            w = 12;
            h = 8;
        }
        bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override {
            constexpr assets::Rgba kLeaf{50, 120, 30, 255};
            rgba.clear();
            for (int y = 0; y < 8; ++y) {
                for (int x = 0; x < 12; ++x) {
                    const assets::Rgba c = i == 0 || y >= 4 || (x + y) % 2 == 0 ? kGrass : kLeaf;
                    rgba.insert(rgba.end(), {c.r, c.g, c.b, c.a});
                }
            }
            return true;
        }
    };
    const Wood wood;
    std::vector<std::uint8_t> rgba;
    const std::vector<render::Leaves> leaves{render::Leaves::Green, render::Leaves::Turn1};
    REQUIRE(render::SeasonSource(wood, render::Season::Autumn, {true, true}, {true, false}, {false, true}, 0, {}, {},
                                 leaves)
                .pixels(1, rgba));
    const auto at = [&](int x, int y) {
        const auto p = static_cast<std::size_t>((y * 12 + x) * 4);
        return assets::Rgba{rgba[p], rgba[p + 1], rgba[p + 2], 255};
    };
    std::vector<std::uint8_t> meadow;
    REQUIRE(render::SeasonSource(wood, render::Season::Autumn, {true, true}, {true, false}, {false, true})
                .pixels(0, meadow));
    CHECK(same(at(6, 6), assets::Rgba{meadow[0], meadow[1], meadow[2], 255}));  // the ground as the meadow
    CHECK(!same(at(5, 1), kGrass));  // a leaf of the grass's colour in the crown turns with the others
    CHECK(at(4, 1).r > at(4, 1).g);  // the leaves yellow
}

TEST_CASE("seasons: in autumn grass-coloured leaves at the top of a turning crown turn, only the foot is ground") {
    // 0: a meadow; 1: a tree 40 pixels high, wholly in the grass's colour.
    struct Tall final : render::SpriteSource {
        [[nodiscard]] std::uint32_t count() const override { return 2; }
        void size(std::uint32_t, std::uint32_t& w, std::uint32_t& h) const override {
            w = 8;
            h = 40;
        }
        bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override {
            rgba.clear();
            for (int p = 0; p < 8 * 40; ++p) {
                rgba.insert(rgba.end(), {kGrass.r, kGrass.g, kGrass.b, kGrass.a});
            }
            return true;
        }
    };
    const Tall tall;
    std::vector<std::uint8_t> rgba;
    const std::vector<render::Leaves> leaves{render::Leaves::Green, render::Leaves::Turn1};
    REQUIRE(render::SeasonSource(tall, render::Season::Autumn, {true, true}, {true, false}, {false, true}, 0, {}, {},
                                 leaves)
                .pixels(1, rgba));
    CHECK(rgba[(1 * 8 + 4) * 4] > rgba[(1 * 8 + 4) * 4 + 1]);    // the crown's top: yellow
    CHECK(rgba[(38 * 8 + 4) * 4] < rgba[(38 * 8 + 4) * 4 + 1]);  // the foot: green grass
}

TEST_CASE("seasons: in autumn a turning tree's bluish highlights turn with its leaves, in patches") {
    struct Highlight final : render::SpriteSource {
        [[nodiscard]] std::uint32_t count() const override { return 1; }
        void size(std::uint32_t, std::uint32_t& w, std::uint32_t& h) const override { w = h = 32; }
        bool pixels(std::uint32_t, std::vector<std::uint8_t>& rgba) const override {
            rgba.clear();
            for (int p = 0; p < 32 * 32; ++p) {
                rgba.insert(rgba.end(), {150, 220, 210, 255});  // pale cyan
            }
            return true;
        }
    };
    const Highlight highlight;
    std::vector<std::uint8_t> rgba;
    REQUIRE(
        render::SeasonSource(highlight, render::Season::Autumn, {true}, {}, {true}, 0, {}, {}, {render::Leaves::Turn3})
            .pixels(0, rgba));
    int warm = 0;
    int kept = 0;
    for (std::size_t p = 0; p < rgba.size(); p += 4) {
        warm += rgba[p] > rgba[p + 2] ? 1 : 0;
        kept += rgba[p] == 150 && rgba[p + 1] == 220 ? 1 : 0;
    }
    CHECK(warm > 32 * 32 / 4);  // much of the crown turns warm
    CHECK(kept > 0);            // and some stays as it was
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

TEST_CASE("seasons: in autumn three kinds of the north's trees turn, the others, palms and fields do not") {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    // The north's 11 kinds of trees (RandAnz variants), their palms after them, then a field.
    const auto doc = assets::cod::parse(
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 21304\n  Gfx: 100\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 21306\n  Gfx: 101\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 21308\n  Gfx: 102\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 21310\n  Gfx: 103\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 21312\n  Gfx: 104\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 21314\n  Gfx: 105\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 21316\n  Gfx: 106\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 21318\n  Gfx: 107\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 21320\n  Gfx: 108\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 21322\n  Gfx: 109\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 21324\n  Gfx: 110\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 22802\n  Gfx: 200\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 22804\n  Gfx: 201\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 22806\n  Gfx: 202\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 22808\n  Gfx: 203\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 22810\n  Gfx: 204\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 22812\n  Gfx: 205\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 22814\n  Gfx: 206\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 22816\n  Gfx: 207\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 22818\n  Gfx: 208\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 22820\n  Gfx: 209\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 22822\n  Gfx: 210\n  Size: 1, 1\n  Kind: 10\n  RandAnz: 11\n  RandAdd: 1\n"
        "  @Nummer: +1\n  Id: 21301\n  Gfx: 300\n  Size: 1, 1\n  Kind: 10\n"
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    const auto trees = render::autumn_trees(*table);
    const auto one = [](const std::vector<std::pair<std::uint32_t, std::uint32_t>>& ranges, std::uint32_t gfx) {
        return ranges.size() == 1 && ranges[0].first == gfx && ranges[0].second == 1;
    };
    CHECK(one(trees[0], 104));  // yellow
    CHECK(one(trees[1], 106));  // red
    CHECK(one(trees[2], 107));  // brown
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

TEST_CASE("seasons: snow on red tiles and on slate under the sky, not on a wall below a roof") {
    // 21 x 60, open sky above row 5. Left (x 0..9): red tiles over a dark grey wall; x 10 plaster;
    // right (x 11..20): slate from the sky down to row 44; plaster below both, the plate at the foot.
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
    CHECK(rgba[at(15, 8)] > 150);                   // the slate at the top under snow
    CHECK(rgba[at(15, 42)] == summer[at(15, 42)]);  // far below the sky bare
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
    // Two roofs side by side under the sky, 10 x 20 each, a column of plaster between them.
    constexpr std::uint32_t kW = 21;
    constexpr std::uint32_t kH = 60;
    constexpr assets::Rgba kBlue{70, 110, 190, 255};
    constexpr assets::Rgba kCopper{40, 170, 150, 255};
    constexpr assets::Rgba kPlaster{220, 210, 180, 255};
    std::vector<std::uint8_t> rgba(std::size_t{kW} * kH * 4, 0);
    const auto at = [&](std::uint32_t x, std::uint32_t y) { return (std::size_t{y} * kW + x) * 4; };
    for (std::uint32_t y = 5; y < kH; ++y) {
        for (std::uint32_t x = 0; x < kW; ++x) {
            const assets::Rgba c = y >= 25 || x == 10 ? kPlaster : x < 10 ? kBlue : kCopper;
            rgba[at(x, y)] = c.r;
            rgba[at(x, y) + 1] = c.g;
            rgba[at(x, y) + 2] = c.b;
            rgba[at(x, y) + 3] = 255;
        }
    }
    const std::vector<std::uint8_t> summer = rgba;
    render::snow_on_roofs(rgba, kW, kH, 0);
    CHECK(rgba[at(4, 15)] > 180);                   // the blue roof white
    CHECK(rgba[at(16, 15)] == summer[at(16, 15)]);  // the copper as it was
    CHECK(rgba[at(16, 15) + 1] == summer[at(16, 15) + 1]);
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
