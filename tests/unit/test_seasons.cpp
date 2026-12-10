// SPDX-License-Identifier: GPL-3.0-or-later
// Seasons over the map (render::season_at, season_colour, SeasonSource, SeasonSprites).

#include <vector>

#include "../test_framework.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/cod.hpp"
#include "o1602/render/seasons.hpp"

using namespace o1602;

namespace {

constexpr assets::Rgba kGrass{60, 140, 40, 255};
constexpr assets::Rgba kSea{30, 70, 150, 255};
constexpr assets::Rgba kRoof{170, 40, 30, 255};
constexpr assets::Rgba kGrey{120, 120, 120, 255};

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

TEST_CASE("seasons: spring first, each season long, the change spreads at its end") {
    using render::Season;
    const render::SeasonTime start = render::season_at(0);
    CHECK(start.from == Season::Spring);
    CHECK(start.change == 0);
    const render::SeasonTime summer = render::season_at(render::kSeasonLengthMs + 1000);
    CHECK(summer.from == Season::Summer);
    CHECK(summer.to == Season::Autumn);
    CHECK(summer.change == 0);
    const render::SeasonTime half = render::season_at(4 * render::kSeasonLengthMs - render::kSeasonChangeMs / 2);
    CHECK(half.from == Season::Winter);
    CHECK(half.to == Season::Spring);  // the year starts again
    CHECK(half.change == 500);
    // Half way, about half the tiles show the next season; a tile keeps its turn.
    int changed = 0;
    for (std::uint32_t y = 0; y < 50; ++y) {
        for (std::uint32_t x = 0; x < 50; ++x) {
            changed += render::tile_season(half, x, y) == Season::Spring ? 1 : 0;
        }
    }
    CHECK(changed > 1100);
    CHECK(changed < 1400);
    CHECK(render::tile_season(render::season_at(1000), 7, 9) == Season::Spring);
}

TEST_CASE("seasons: greens change, water freezes in winter, roofs and greys stay") {
    using render::Season;
    CHECK(same(render::season_colour(kGrass, Season::Summer), kGrass));
    const assets::Rgba autumn = render::season_colour(kGrass, Season::Autumn);
    CHECK(autumn.r > autumn.g);  // brown and orange
    CHECK(autumn.g > autumn.b);
    const assets::Rgba winter = render::season_colour(kGrass, Season::Winter);
    CHECK(winter.r > 180);  // snow
    CHECK(winter.g > 180);
    CHECK(winter.b > 180);
    const assets::Rgba spring = render::season_colour(kGrass, Season::Spring);
    CHECK(spring.g >= kGrass.g);  // fresher
    CHECK(spring.a == 255);
    CHECK(same(render::season_colour(kSea, Season::Autumn), kSea));
    const assets::Rgba ice = render::season_colour(kSea, Season::Winter);
    CHECK(ice.b < kSea.b);
    for (const Season s : {Season::Spring, Season::Autumn, Season::Winter}) {
        CHECK(same(render::season_colour(kRoof, s), kRoof));
        CHECK(same(render::season_colour(kGrey, s), kGrey));
    }
}

TEST_CASE("seasons: the copies of the seasonal sprites and where they lie") {
    const Pixels source;
    const render::SeasonSource seasons(source, {0});
    REQUIRE(seasons.count() == 3);
    std::vector<std::uint8_t> rgba;
    REQUIRE(seasons.pixels(2, rgba));  // winter
    CHECK(rgba[0] > 180);
    CHECK(rgba[3] == 255);

    render::SeasonSprites at;
    at.slot = {0, render::SeasonSprites::kNone};
    at.base = 100;
    at.count = 1;
    CHECK(at.sprite(0, render::Season::Summer) == 0);
    CHECK(at.sprite(0, render::Season::Spring) == 100);
    CHECK(at.sprite(0, render::Season::Autumn) == 101);
    CHECK(at.sprite(0, render::Season::Winter) == 102);
    CHECK(at.sprite(1, render::Season::Winter) == 1);  // the roof stays
    CHECK(at.sprite(5, render::Season::Winter) == 5);  // beyond the terrain: as it is
}

TEST_CASE("seasons: ground, forest and fields change, buildings and roads do not") {
    const assets::CodPredefinedSymbol types[] = {{"HAUS", 1}};
    const auto doc = assets::cod::parse(
        "Objekt: HAUS\n"
        "  @Nummer: 0\n  Id: 20101\n  Gfx: 10\n  Size: 1, 1\n  Kind: 11\n  RandAnz: 3\n  RandAdd: 2\n"
        "  @Nummer: +1\n  Id: 20201\n  Gfx: 40\n  Size: 1, 1\n  Kind: 1\n"
        "  @Nummer: +1\n  Id: 20605\n  Gfx: 50\n  Size: 2, 2\n  Kind: 14\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 13\n  EndObj\n"
        "  @Nummer: +1\n  Id: 21401\n  Gfx: 70\n  Size: 1, 1\n  Kind: 14\n  AnimAnz: 4\n  AnimAdd: 1\n"
        "  Objekt: HAUS_PRODTYP\n    Kind: 10\n  EndObj\n"
        "EndObj\n",
        types);
    auto table = assets::BuildingTable::from_cod(doc);
    REQUIRE(table.ok());
    const auto ranges = render::seasonal_sprites(*table);
    REQUIRE(ranges.size() == 2);
    CHECK(ranges[0].first == 10);  // the meadow and its variants
    CHECK(ranges[0].second == 5);
    CHECK(ranges[1].first == 70);  // the growing field in each frame
    CHECK(ranges[1].second == 4);
}
