// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/seasons.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <thread>

#include "o1602/assets/building_looks.hpp"
#include "o1602/assets/game_data.hpp"
#include "o1602/sim/growth.hpp"
#include "o1602/sim/island_map.hpp"
#include "o1602/sim/parallel.hpp"

namespace o1602::render {

namespace {

struct Hsv {
    float h = 0.0F;  ///< degrees, 0 .. 360
    float s = 0.0F;  ///< 0 .. 1
    float v = 0.0F;  ///< 0 .. 1
};

Hsv to_hsv(assets::Rgba c) noexcept {
    const float r = c.r / 255.0F;
    const float g = c.g / 255.0F;
    const float b = c.b / 255.0F;
    const float hi = std::max({r, g, b});
    const float lo = std::min({r, g, b});
    const float d = hi - lo;
    Hsv out{0.0F, hi > 0.0F ? d / hi : 0.0F, hi};
    if (d > 0.0F) {
        if (hi == r) {
            out.h = 60.0F * std::fmod((g - b) / d + 6.0F, 6.0F);
        } else if (hi == g) {
            out.h = 60.0F * ((b - r) / d + 2.0F);
        } else {
            out.h = 60.0F * ((r - g) / d + 4.0F);
        }
    }
    return out;
}

assets::Rgba to_rgba(Hsv c, std::uint8_t alpha) noexcept {
    const float h = std::fmod(c.h + 360.0F, 360.0F) / 60.0F;
    const float s = std::clamp(c.s, 0.0F, 1.0F);
    const float v = std::clamp(c.v, 0.0F, 1.0F);
    const float x = v * (1.0F - s * std::fabs(std::fmod(h, 2.0F) - 1.0F));
    const float m = v * (1.0F - s);
    const auto [r, g, b] = [&]() -> std::array<float, 3> {
        switch (static_cast<int>(h)) {
            case 0:
                return {v, x, m};
            case 1:
                return {x, v, m};
            case 2:
                return {m, v, x};
            case 3:
                return {m, x, v};
            case 4:
                return {x, m, v};
            default:
                return {v, m, x};
        }
    }();
    const auto byte = [](float f) {
        return static_cast<std::uint8_t>(std::lround(std::clamp(f, 0.0F, 1.0F) * 255.0F));
    };
    return assets::Rgba{byte(r), byte(g), byte(b), alpha};
}

/// 1 inside [lo + feather, hi - feather], falling to 0 at lo and hi.
float band(float x, float lo, float hi, float feather) noexcept {
    return std::clamp(std::min(x - lo, hi - x) / feather, 0.0F, 1.0F);
}

float mix(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

Hsv mix(Hsv a, Hsv b, float t) noexcept {
    return Hsv{mix(a.h, b.h, t), mix(a.s, b.s, t), mix(a.v, b.v, t)};
}

/// Two colours mixed as light (never through the hues between them: brown and blue give no green).
assets::Rgba mix_rgb(assets::Rgba a, assets::Rgba b, float t) noexcept {
    const auto m = [&](std::uint8_t x, std::uint8_t y) {
        return static_cast<std::uint8_t>(std::lround(mix(static_cast<float>(x), static_cast<float>(y), t)));
    };
    return assets::Rgba{m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), a.a};
}

/// The yellowest hue of the grass that changes on buildings (SeasonSource::m_grass).
constexpr float kGrassHue = 58.0F;

/// How much of a green the colour is, 0 .. 1: greys, roofs, rock and sand are none.
float green_weight(const Hsv& c) noexcept {
    const float coloured = std::clamp((c.s - 0.2F) / 0.15F, 0.0F, 1.0F);  // slate and stone stay
    return band(c.h, 72.0F, 160.0F, 12.0F) * coloured;
}

/// In nature: green, and the dry olive and yellow of meadows and fields too (not the orange sand).
float meadow_weight(const Hsv& c) noexcept {
    const float coloured = std::clamp((c.s - 0.12F) / 0.15F, 0.0F, 1.0F);
    return band(c.h, 42.0F, 160.0F, 8.0F) * coloured;
}

/// A colour under snow: bright, with its shading kept, so trees keep their shape.
Hsv snow(const Hsv& c) noexcept {
    return Hsv{210.0F, c.s * 0.12F, 0.6F + 0.38F * c.v};
}

/// The water, by how blue the colour is, `cold` of the way (0 .. 1) from the original's summer
/// turquoise to winter's deep, cold blue.
Hsv cold_water(const Hsv& c, float cold) noexcept {
    const float coloured = std::clamp((c.s - 0.12F) / 0.15F, 0.0F, 1.0F);
    return mix(c, Hsv{222.0F, c.s * 0.85F, c.v * 0.85F}, cold * band(c.h, 170.0F, 255.0F, 15.0F) * coloured);
}

/// The leaf tone of each kind of the northern forest, Wald (1) .. (11) in the order of their ids:
/// four of its pure broadleaf kinds turn (a broad crown yellow, a round one red, a slim one golden, a
/// group of crowns brown); the conifers, the mixed kinds (whose conifers would turn with them) and the
/// bare tree stay.
constexpr std::array<LeafTone, assets::id::kNorthForestKinds> kAutumnTones{
    LeafTone::Green,  LeafTone::Green, LeafTone::Green, LeafTone::Yellow, LeafTone::Red,  LeafTone::Green,
    LeafTone::Golden, LeafTone::Brown, LeafTone::Green, LeafTone::Green,  LeafTone::Green};

/// Grass in autumn: the greens a little muted and darker, still green.
assets::Rgba autumn_grass(assets::Rgba colour) noexcept {
    const Hsv c = to_hsv(colour);
    const Hsv to{c.h - (c.h - 75.0F) * 0.1F, c.s * 0.86F, c.v * 0.94F};
    return mix_rgb(colour, to_rgba(to, colour.a), green_weight(c));
}

/// How far the grass turns to straw in the tropics' dry season, 0 .. 1: half dry it still looks alive.
constexpr float kDryness = 0.5F;

/// Grass in the tropics' dry season, its light and shade kept.
assets::Rgba dry_grass(assets::Rgba colour) noexcept {
    const Hsv c = to_hsv(colour);
    const Hsv to{c.h - (c.h - 52.0F) * 0.68F, c.s * 0.74F, std::min(1.0F, c.v * 1.08F)};
    return mix_rgb(colour, to_rgba(to, colour.a), kDryness * green_weight(c));
}

/// A leaf of a tree that turns in autumn, in its tone, `crown` (0 .. 1) of the way: the light
/// leaves of a crown a warmer, lighter shade than the dark ones, so it keeps its shape.
assets::Rgba autumn_leaf(assets::Rgba colour, LeafTone tone, float crown) noexcept {
    const Hsv c = to_hsv(colour);
    // Not the darkest greens: the outlines and the needles of conifers among the broadleaf trees.
    const float leaves = band(c.h, 0.0F, 195.0F, 10.0F) * std::clamp((c.s - 0.2F) / 0.15F, 0.0F, 1.0F) *
                         std::clamp((c.v - 0.1F) / 0.12F, 0.0F, 1.0F) * (c.h < 72.0F ? green_weight(c) : 1.0F);
    if (leaves * crown <= 0.0F || tone == LeafTone::Green) {
        return colour;
    }
    Hsv to = c;
    switch (tone) {
        case LeafTone::Golden:
            to = Hsv{36.0F + 14.0F * c.v, c.s * 1.05F, c.v * 1.04F};
            break;
        case LeafTone::Red:
            to = Hsv{4.0F + 20.0F * c.v, c.s * 1.1F, c.v * 0.92F};
            break;
        case LeafTone::Brown:
            to = Hsv{24.0F + 8.0F * c.v, c.s * 0.75F, c.v * 0.8F};
            break;
        case LeafTone::Yellow:
            to = Hsv{48.0F + 8.0F * c.v, c.s * 1.1F, std::min(1.0F, c.v * 1.12F)};
            break;
        case LeafTone::Green:
            break;
    }
    return mix_rgb(colour, to_rgba(to, colour.a), leaves * crown);
}

}  // namespace

float grid_noise(float u, float v, std::int64_t period, std::uint32_t seed) noexcept {
    const auto corner = [&](std::int64_t cu, std::int64_t cv) {
        const auto wrap = [&](std::int64_t c) { return static_cast<std::uint32_t>(((c % period) + period) % period); };
        std::uint32_t h = wrap(cu) * 73856093U ^ wrap(cv) * 19349663U ^ seed * 0x9e3779b9U;
        h ^= h >> 16U;
        h *= 0x7feb352dU;
        h ^= h >> 15U;
        h *= 0x846ca68bU;
        h ^= h >> 16U;
        return static_cast<float>(h & 0xffffU) / 65535.0F;
    };
    const float fu = std::floor(u);
    const float fv = std::floor(v);
    const auto cu = static_cast<std::int64_t>(fu);
    const auto cv = static_cast<std::int64_t>(fv);
    const float tu = (u - fu) * (u - fu) * (3.0F - 2.0F * (u - fu));  // smoothstep: no creases
    const float tv = (v - fv) * (v - fv) * (3.0F - 2.0F * (v - fv));
    return mix(mix(corner(cu, cv), corner(cu + 1, cv), tu), mix(corner(cu, cv + 1), corner(cu + 1, cv + 1), tu), tv);
}

Season season_at(std::uint64_t game_time_ms) noexcept {
    return static_cast<Season>(game_time_ms / kSeasonLengthMs % 4);
}

CalendarDay calendar_day(std::uint64_t game_time_ms) noexcept {
    struct Month {
        std::uint8_t number;
        std::uint32_t days;
    };
    // Three months to a season, spring's first.
    static constexpr std::array<Month, 12> kMonths{{{3, 31},
                                                    {4, 30},
                                                    {5, 31},
                                                    {6, 30},
                                                    {7, 31},
                                                    {8, 31},
                                                    {9, 30},
                                                    {10, 31},
                                                    {11, 30},
                                                    {12, 31},
                                                    {1, 31},
                                                    {2, 28}}};
    const std::span<const Month> months(&kMonths[game_time_ms / kSeasonLengthMs % 4 * 3], 3);
    const std::uint64_t days = std::uint64_t{months[0].days} + months[1].days + months[2].days;
    auto day = static_cast<std::uint32_t>(game_time_ms % kSeasonLengthMs * days / kSeasonLengthMs);
    std::size_t m = 0;
    while (m < 2 && day >= months[m].days) {
        day -= months[m].days;
        ++m;
    }
    return CalendarDay{months[m].number, static_cast<std::uint8_t>(day + 1)};
}

assets::Rgba season_colour(assets::Rgba colour, Season season) noexcept {
    if (season == Season::Summer || colour.a == 0) {
        return colour;
    }
    const Hsv c = to_hsv(colour);
    const float green = green_weight(c);
    Hsv out = c;
    if (season == Season::Autumn) {
        return autumn_grass(colour);
    }
    if (green > 0.0F) {
        Hsv to = c;
        switch (season) {
            case Season::Spring:  // a barely visible touch fresher and brighter
                to = Hsv{c.h - (c.h - 90.0F) * 0.2F, c.s * 1.08F, c.v * 1.06F};
                break;
            case Season::Winter:
                to = snow(c);
                break;
            case Season::Summer:
            case Season::Autumn:
                break;
        }
        return mix_rgb(colour, to_rgba(to, colour.a), green);
    }
    if (season == Season::Winter) {
        out = cold_water(c, 1.0F);
    }
    return to_rgba(out, colour.a);
}

assets::Rgba dry_colour(assets::Rgba colour) noexcept {
    return colour.a == 0 ? colour : dry_grass(colour);
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> building_sprite_ranges(
    const assets::BuildingTable& buildings, const std::function<bool(const assets::BuildingType&)>& pick, bool shared) {
    std::vector<std::uint8_t> marks;  // per sprite: 1 picked, 2 another building's as well (it wins)
    for (const assets::BuildingType& b : buildings.types()) {
        const std::uint64_t end = std::uint64_t{b.gfx} + assets::building_sprite_count(b);
        if (end > 0x1000000U) {
            continue;  // no real sheet has so many sprites
        }
        if (marks.size() < end) {
            marks.resize(static_cast<std::size_t>(end), 0);
        }
        const std::uint8_t mark = pick(b) ? 1 : (shared ? 0 : 2);
        for (std::uint64_t i = b.gfx; i < end; ++i) {
            marks[static_cast<std::size_t>(i)] = std::max(marks[static_cast<std::size_t>(i)], mark);
        }
    }
    std::vector<std::pair<std::uint32_t, std::uint32_t>> out;
    for (std::size_t i = 0; i < marks.size(); ++i) {
        if (marks[i] != 1) {
            continue;
        }
        if (!out.empty() && out.back().first + out.back().second == i) {
            ++out.back().second;
        } else {
            out.emplace_back(static_cast<std::uint32_t>(i), 1U);
        }
    }
    return out;
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> nature_sprites(const assets::BuildingTable& buildings) {
    namespace kind = assets::kind;
    namespace prod = assets::prod;
    return building_sprite_ranges(buildings, [](const assets::BuildingType& b) {
        const bool land = b.kind == kind::kForest || b.kind == kind::kGround || b.kind == kind::kRock ||
                          (b.kind >= kind::kSlope && b.kind <= kind::kSlopeSpring);
        const bool water = b.kind == kind::kSea || b.kind == kind::kSurf || b.kind == kind::kSurfCorner ||
                           b.kind == kind::kRiver || b.kind == kind::kRiverCorner || b.kind == kind::kRiverMouth ||
                           (b.kind >= kind::kBeach && b.kind <= kind::kBeachVariant);
        const bool field = b.prod_kind == prod::kRipe || b.prod_kind == prod::kGrowing;
        return land || water || field;
    });
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> forest_sprites(const assets::BuildingTable& buildings) {
    return building_sprite_ranges(buildings,
                                  [](const assets::BuildingType& b) { return b.kind == assets::kind::kForest; });
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> field_sprites(const assets::BuildingTable& buildings) {
    namespace prod = assets::prod;
    return building_sprite_ranges(buildings, [&](const assets::BuildingType& b) {
        const bool field = b.prod_kind == prod::kRipe || b.prod_kind == prod::kGrowing;
        return (b.kind == assets::kind::kForest || (field && b.kind != assets::kind::kGround)) &&  // meadows feed sheep
               sim::crop_ware(buildings, b) != assets::ware::kTree;
    });
}

std::vector<std::uint8_t> autumn_tree_tones(const assets::BuildingTable& buildings) {
    constexpr std::uint32_t kFirst = assets::id::kNorthForestFirst;
    const auto& tones = kAutumnTones;
    std::vector<std::uint8_t> out;
    for (const assets::BuildingType& b : buildings.types()) {
        const std::uint32_t kind = (b.id - kFirst) / 2;
        // Only the grown trees: the young ones of some kinds stand among small conifers.
        if (b.kind != assets::kind::kForest || b.id < kFirst || (b.id - kFirst) % 2 == 0 || kind >= tones.size() ||
            tones[kind] == LeafTone::Green) {
            continue;
        }
        const std::uint64_t end = std::uint64_t{b.gfx} + assets::building_sprite_count(b);
        if (end > 0x1000000U) {
            continue;  // no real sheet has so many sprites
        }
        out.resize(std::max<std::size_t>(out.size(), static_cast<std::size_t>(end)), 0);
        std::fill(out.begin() + b.gfx, out.begin() + static_cast<std::ptrdiff_t>(end),
                  static_cast<std::uint8_t>(tones[kind]));
    }
    return out;
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> sea_sprites(const assets::BuildingTable& buildings) {
    return building_sprite_ranges(buildings,
                                  [](const assets::BuildingType& b) { return b.kind == assets::kind::kSea; });
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> dock_sprites(const assets::BuildingTable& buildings) {
    return building_sprite_ranges(buildings,
                                  [](const assets::BuildingType& b) { return b.kind == assets::kind::kPier; });
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> road_sprites(const assets::BuildingTable& buildings) {
    return building_sprite_ranges(buildings, [](const assets::BuildingType& b) {
        return b.kind == assets::kind::kRoad || b.kind == assets::kind::kSquare;
    });
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> wall_sprites(const assets::BuildingTable& buildings) {
    namespace kind = assets::kind;
    return building_sprite_ranges(buildings, [](const assets::BuildingType& b) {
        return (b.kind >= kind::kGate && b.kind <= kind::kTowerBeach) || b.kind == kind::kBridge || b.destroyed;
    });
}

std::vector<BuildingPicture> building_pictures(const assets::BuildingTable& buildings) {
    std::vector<BuildingPicture> out;
    std::vector<std::uint32_t> firsts;  // several ids share their pictures
    for (const assets::BuildingType& b : buildings.types()) {
        const std::uint32_t rotations = b.rotate > 0 ? 4 : 1;
        const std::uint32_t frames = std::max(b.anim_count, 1U);
        for (std::uint32_t r = 0; r < rotations; ++r) {
            BuildingPicture picture{.sprites = {}, .snow = drawn_snow(b.id, r), .steady = b.id == assets::id::kGalgen};
            if (b.tile_count() < 2 && picture.snow.empty()) {
                continue;
            }
            for (std::uint32_t f = 0; f < frames; ++f) {
                const std::uint32_t first = b.gfx + r * b.rotate + (b.anim_count > 1 ? f * b.anim_add : 0);
                if (std::find(firsts.begin(), firsts.end(), first) != firsts.end()) {
                    continue;
                }
                firsts.push_back(first);
                // As the map lays the building out: the sprite of rotation r on the tiles of rotation r.
                sim::for_each_footprint(b, 0, 0, static_cast<std::uint8_t>(r),
                                        [&](std::int32_t x, std::int32_t y, std::uint32_t k) {
                                            picture.sprites.push_back(TileSprite{first + k, x, y, f});
                                        });
            }
            if (!picture.sprites.empty()) {
                out.push_back(std::move(picture));
            }
        }
    }
    return out;
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> ground_sprites(const assets::BuildingTable& buildings) {
    return building_sprite_ranges(buildings,
                                  [](const assets::BuildingType& b) { return b.kind == assets::kind::kGround; });
}

namespace {

constexpr std::uint32_t kEmptyKey = 0xFFFFFFFFU;
constexpr std::uint8_t kFlagGrass = 1;
constexpr std::uint8_t kFlagDarkGrass = 2;
constexpr std::uint8_t kFlagSandy = 4;
constexpr std::uint8_t kFlagRedTile = 8;

std::size_t colour_hash(std::uint32_t key) noexcept {
    return static_cast<std::size_t>((key * 2654435761U) >> 22U);
}

/// 2D rectangle sum on a (width + 1) x (height + 1) inclusive prefix-sum table.
std::uint32_t rect_sum(const std::vector<std::uint32_t>& ps, std::size_t stride, std::uint32_t x0, std::uint32_t y0,
                       std::uint32_t x1, std::uint32_t y1) noexcept {
    const std::size_t r0 = std::size_t{y0} * stride;
    const std::size_t r1 = (std::size_t{y1} + 1) * stride;
    return ps[r1 + x1 + 1] - ps[r0 + x1 + 1] - ps[r1 + x0] + ps[r0 + x0];
}

/// Mean of `weight` over the opaque pixels of each opaque pixel's (2 r + 1)^2 neighbourhood.
std::vector<float> around(const std::vector<float>& weight, std::span<const std::uint8_t> rgba, std::uint32_t width,
                          std::uint32_t height, std::uint32_t r) {
    const std::size_t n = std::size_t{width} * height;
    std::vector<float> out(n, 0.0F);
    if (n == 0) {
        return out;
    }
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint32_t y0 = y > r ? y - r : 0;
        const std::uint32_t y1 = std::min(y + r, height - 1);
        const std::size_t row = std::size_t{y} * width;
        for (std::uint32_t x = 0; x < width; ++x) {
            if (rgba[(row + x) * 4 + 3] == 0) {
                continue;
            }
            const std::uint32_t x0 = x > r ? x - r : 0;
            const std::uint32_t x1 = std::min(x + r, width - 1);
            float sum = 0.0F;
            std::uint32_t cnt = 0;
            for (std::uint32_t ny = y0; ny <= y1; ++ny) {
                const std::size_t nrow = std::size_t{ny} * width;
                for (std::uint32_t nx = x0; nx <= x1; ++nx) {
                    if (rgba[(nrow + nx) * 4 + 3] != 0) {
                        sum += weight[nrow + nx];
                        ++cnt;
                    }
                }
            }
            out[row + x] = cnt > 0 ? sum / static_cast<float>(cnt) : 0.0F;
        }
    }
    return out;
}

/// Exact O(1)-per-pixel mean of a 0/1 mask over opaque pixels in each opaque pixel's (2 r + 1)^2 box.
std::vector<float> around_binary(const std::vector<std::uint8_t>& mask, std::span<const std::uint8_t> rgba,
                                 std::uint32_t width, std::uint32_t height, std::uint32_t r) {
    const std::size_t n = std::size_t{width} * height;
    std::vector<float> out(n, 0.0F);
    if (n == 0) {
        return out;
    }
    const std::size_t stride = std::size_t{width} + 1;
    const std::size_t ps_size = (std::size_t{height} + 1) * stride;
    std::vector<std::uint32_t> ps_val(ps_size, 0);
    std::vector<std::uint32_t> ps_cnt(ps_size, 0);
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::size_t row = std::size_t{y} * width;
        const std::size_t prev = std::size_t{y} * stride;
        const std::size_t cur = prev + stride;
        std::uint32_t run_val = 0;
        std::uint32_t run_cnt = 0;
        for (std::uint32_t x = 0; x < width; ++x) {
            if (rgba[(row + x) * 4 + 3] != 0) {
                run_val += mask[row + x];
                ++run_cnt;
            }
            ps_val[cur + x + 1] = ps_val[prev + x + 1] + run_val;
            ps_cnt[cur + x + 1] = ps_cnt[prev + x + 1] + run_cnt;
        }
    }
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint32_t y0 = y > r ? y - r : 0;
        const std::uint32_t y1 = std::min(y + r, height - 1);
        const std::size_t row = std::size_t{y} * width;
        for (std::uint32_t x = 0; x < width; ++x) {
            if (rgba[(row + x) * 4 + 3] == 0) {
                continue;
            }
            const std::uint32_t x0 = x > r ? x - r : 0;
            const std::uint32_t x1 = std::min(x + r, width - 1);
            const std::uint32_t cnt = rect_sum(ps_cnt, stride, x0, y0, x1, y1);
            if (cnt > 0) {
                out[row + x] = static_cast<float>(rect_sum(ps_val, stride, x0, y0, x1, y1)) / static_cast<float>(cnt);
            }
        }
    }
    return out;
}

/// Exact O(1)-per-pixel mean of two 0/1 masks (`a`, `b`) over opaque pixels in a single prefix-sum pass.
void around_binary_pair(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b,
                        std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height, std::uint32_t r,
                        std::vector<float>& out_a, std::vector<float>& out_b) {
    const std::size_t n = std::size_t{width} * height;
    out_a.assign(n, 0.0F);
    out_b.assign(n, 0.0F);
    if (n == 0) {
        return;
    }
    const std::size_t stride = std::size_t{width} + 1;
    const std::size_t ps_size = (std::size_t{height} + 1) * stride;
    std::vector<std::uint32_t> ps_a(ps_size, 0);
    std::vector<std::uint32_t> ps_b(ps_size, 0);
    std::vector<std::uint32_t> ps_cnt(ps_size, 0);
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::size_t row = std::size_t{y} * width;
        const std::size_t prev = std::size_t{y} * stride;
        const std::size_t cur = prev + stride;
        std::uint32_t run_a = 0;
        std::uint32_t run_b = 0;
        std::uint32_t run_cnt = 0;
        for (std::uint32_t x = 0; x < width; ++x) {
            if (rgba[(row + x) * 4 + 3] != 0) {
                run_a += a[row + x];
                run_b += b[row + x];
                ++run_cnt;
            }
            ps_a[cur + x + 1] = ps_a[prev + x + 1] + run_a;
            ps_b[cur + x + 1] = ps_b[prev + x + 1] + run_b;
            ps_cnt[cur + x + 1] = ps_cnt[prev + x + 1] + run_cnt;
        }
    }
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint32_t y0 = y > r ? y - r : 0;
        const std::uint32_t y1 = std::min(y + r, height - 1);
        const std::size_t row = std::size_t{y} * width;
        for (std::uint32_t x = 0; x < width; ++x) {
            if (rgba[(row + x) * 4 + 3] == 0) {
                continue;
            }
            const std::uint32_t x0 = x > r ? x - r : 0;
            const std::uint32_t x1 = std::min(x + r, width - 1);
            const std::uint32_t cnt = rect_sum(ps_cnt, stride, x0, y0, x1, y1);
            if (cnt > 0) {
                const auto fcnt = static_cast<float>(cnt);
                out_a[row + x] = static_cast<float>(rect_sum(ps_a, stride, x0, y0, x1, y1)) / fcnt;
                out_b[row + x] = static_cast<float>(rect_sum(ps_b, stride, x0, y0, x1, y1)) / fcnt;
            }
        }
    }
}

/// Mean of the RGB channels (0 .. 1) over the opaque pixels of each pixel's (2 r + 1)^2 neighbourhood,
/// also of a transparent pixel's: an animation's frame may show something where the still picture is open.
std::array<std::vector<float>, 3> around_rgb(std::span<const std::uint8_t> rgba, std::uint32_t width,
                                             std::uint32_t height, std::uint32_t r) {
    const std::size_t n = std::size_t{width} * height;
    std::array<std::vector<float>, 3> out{std::vector<float>(n, 0.0F), std::vector<float>(n, 0.0F),
                                          std::vector<float>(n, 0.0F)};
    static const std::array<float, 256> kShare = [] {
        std::array<float, 256> share{};
        for (std::size_t v = 0; v < share.size(); ++v) {
            share[v] = static_cast<float>(v) / 255.0F;
        }
        return share;
    }();
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint32_t y0 = y > r ? y - r : 0;
        const std::uint32_t y1 = std::min(y + r, height - 1);
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::uint32_t x0 = x > r ? x - r : 0;
            const std::uint32_t x1 = std::min(x + r, width - 1);
            std::array<float, 3> sum{};
            std::uint32_t count = 0;
            for (std::uint32_t ny = y0; ny <= y1; ++ny) {
                for (std::uint32_t nx = x0; nx <= x1; ++nx) {
                    const std::uint8_t* q = &rgba[(std::size_t{ny} * width + nx) * 4];
                    if (q[3] != 0) {
                        sum[0] += kShare[q[0]];
                        sum[1] += kShare[q[1]];
                        sum[2] += kShare[q[2]];
                        ++count;
                    }
                }
            }
            for (std::size_t k = 0; count > 0 && k < 3; ++k) {
                out[k][std::size_t{y} * width + x] = sum[k] / static_cast<float>(count);
            }
        }
    }
    return out;
}

/// How much snow lies at the world pixel (x, y) of zoom level `zoom` on a dock, 0 .. 1: a thin, even
/// cover, a little thicker and thinner in soft drifts about a tile across (the planks show through
/// it), the pattern repeating every kDockPeriod tiles along both of the map's axes.
float snow_patch(std::int64_t x, std::int64_t y, std::uint32_t zoom) noexcept {
    const float tw = static_cast<float>(64U >> std::min(zoom, 2U));
    const float th = tw / 2.0F;
    // In tiles along the map's axes: a step of half a tile right and down is one along u.
    const float u = static_cast<float>(x) / tw + static_cast<float>(y) / th;
    const float v = static_cast<float>(y) / th - static_cast<float>(x) / tw;
    constexpr auto kPeriod = static_cast<std::int64_t>(kDockPeriod);
    const float noise = 0.7F * grid_noise(u, v, kPeriod, 1) + 0.3F * grid_noise(u * 2.0F, v * 2.0F, kPeriod * 2, 2);
    return 0.55F + 0.3F * std::clamp((noise - 0.3F) / 0.4F, 0.0F, 1.0F);
}

/// The colours a roof is made of: red tiles (in shade a dark red-brown), wooden shingles, thatch and boards,
/// slate (dark grey, a little blue or green; known by little colour at all, since the dark
/// palette's slate is strongly saturated), mossy slate in the light (a greyish green) and blue
/// (painted roofs, near white where lit). Tiles are told by a pixel's own colour, the others by the
/// colour around it (their pixels are noisy).
enum RoofColour : std::uint8_t { kShingles = 1, kSlate = 2, kBlue = 4, kMossy = 8 };

bool red_tiles(const Hsv& c) noexcept {
    return (c.h <= 22.0F || c.h >= 340.0F || (c.h <= 30.0F && c.v < 0.3F)) && c.s >= 0.4F && c.v >= 0.05F;
}

/// Green copper: it stays bare, as its colour is what the building is known by.
bool copper_roof(const Hsv& c) noexcept {
    return c.h >= 150.0F && c.h <= 180.0F && c.s >= 0.5F && c.v >= 0.2F;
}

std::uint8_t roof_colours(const Hsv& c) noexcept {
    std::uint8_t out = 0;
    if (c.h >= 15.0F && c.h <= 40.0F && c.s >= 0.3F && c.v >= 0.12F && c.v <= 0.6F) {
        out |= kShingles;
    }
    if (c.h > 40.0F && c.h <= 55.0F && c.s >= 0.45F && c.v >= 0.3F && c.v <= 0.85F) {
        out |= kShingles;  // thatch
    }
    if (c.s * c.v <= 0.12F && c.v <= 0.4F) {
        out |= kSlate;
    }
    if (c.h >= 75.0F && c.h <= 150.0F && c.s >= 0.1F && c.s <= 0.4F && c.v >= 0.3F && c.v <= 0.55F) {
        out |= kMossy;
    }
    if (c.v >= 0.3F && ((c.h >= 185.0F && c.h <= 240.0F && c.s >= 0.1F) || (c.v >= 0.7F && c.s <= 0.25F))) {
        out |= kBlue;  // near white only where it joins a blue roof (see the seeds)
    }
    return out;
}

/// A seed of blue: blue itself, not the near white of its highlights.
bool blue_seed(const Hsv& c) noexcept {
    return c.h >= 185.0F && c.h <= 240.0F && c.s >= 0.1F && c.v >= 0.3F;
}

/// The rows at a building sprite's foot that show its plate (the ground), at zoom level `zoom`.
std::uint32_t plate_rows(std::uint32_t zoom) noexcept {
    return std::max(1U, 24U >> std::min(zoom, 2U));
}

/// How thick the snow of snow_on_roofs lies on each pixel, 0 .. 1.
std::vector<float> roof_snow(std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height,
                             std::uint32_t zoom, bool tops_only, std::span<const std::uint8_t> foot) {
    const std::size_t n = std::size_t{width} * height;
    if (n == 0 || rgba.size() < n * 4 || (!foot.empty() && foot.size() < n)) {
        return {};
    }
    // The rules in pixels of the largest pictures, halved with each zoom level.
    const float scale = 1.0F / static_cast<float>(1U << std::min(zoom, 2U));
    const auto px = [&](float v) { return std::max(1.0F, v * scale); };
    const float sky = px(6.0F);         // a roof reaches the open sky: this near to it
    const float wide = px(4.0F);        // along this many columns at least (not a wall's edge under an eave)
    const float verge = px(3.0F);       // under a steep edge of the sky (a gable's) snow only this deep
    const float wood_wide = px(10.0F);  // wood along more: a finial or a post's tip over a gable is none
    // Slate and blue take snow down to this far below the sky, thinning over the last pixels of it.
    const float deep = px(tops_only ? 5.0F : 40.0F);
    const float fade = px(tops_only ? 3.0F : 6.0F);
    const float drift = px(7.0F);  // the snow's lower edge waves over this many columns
    // Shingles and boards (walls of planks, palisades too): only their tops; on walls only the stakes' tips.
    const float wood = px(tops_only ? 5.0F : 36.0F);
    const float wood_fade = px(tops_only ? 3.0F : 6.0F);
    const float stake = px(10.0F);  // wood narrower than this in its row (a lone stake or pole): only its tip
    const float tip = px(5.0F);
    const auto big = static_cast<std::size_t>(px(60.0F * scale));   // red tiles this many: a roof
    const auto hole = static_cast<std::size_t>(px(12.0F * scale));  // a gap in a roof (a window, a few pixels)
    const std::uint32_t ground = plate_rows(zoom);
    const auto on_plate = [&](std::size_t p) { return foot.empty() ? p / width + ground >= height : foot[p] != 0; };
    constexpr float kStep = 0.04F;    // a roof's colour (around a pixel) changes this little from pixel to pixel
    constexpr float kRange = 0.12F;   // and this little from where it meets the sky (slate)
    constexpr float kRidge = 0.3F;    // and this little from its ridge's
    constexpr float kOneRoof = 0.1F;  // tiles or copper on this share of the building: all its roofs are of them

    std::vector<std::uint8_t> tiles(n, 0);
    std::size_t copper = 0;
    std::size_t above_plate = 0;
    std::vector<std::uint32_t> depth(n, 0);  // opaque pixels above, up to the sky
    const std::uint32_t top = height + 1;    // the top edge: the building may go on in the sprite above
    for (std::uint32_t x = 0; x < width; ++x) {
        std::uint32_t run = top;
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::size_t p = std::size_t{y} * width + x;
            if (rgba[p * 4 + 3] == 0) {
                run = 0;
                continue;
            }
            run = run >= top ? top : run + 1;
            depth[p] = run;
            if (!on_plate(p)) {
                const Hsv c = to_hsv(assets::Rgba{rgba[p * 4], rgba[p * 4 + 1], rgba[p * 4 + 2], 255});
                tiles[p] = red_tiles(c) ? 1 : 0;
                copper += copper_roof(c) ? 1U : 0U;
                ++above_plate;
            }
        }
    }
    // A narrow run of columns under the top edge between open ones (a slab's or roof's top corner
    // touching it) is as deep as its neighbours, not covered: else a dark streak runs down the snow.
    const auto narrow = static_cast<std::uint32_t>(px(4.0F));
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::size_t row = std::size_t{y} * width;
        for (std::uint32_t x = 1; x < width; ++x) {
            if (depth[row + x] != top || depth[row + x - 1] == top || rgba[(row + x - 1) * 4 + 3] == 0) {
                continue;
            }
            std::uint32_t end = x;
            while (end < width && depth[row + end] == top) {
                ++end;
            }
            if (end < width && end - x <= narrow && rgba[(row + end) * 4 + 3] != 0) {
                const std::uint32_t d = std::max(depth[row + x - 1], depth[row + end]);
                std::fill(depth.begin() + static_cast<std::ptrdiff_t>(row + x),
                          depth.begin() + static_cast<std::ptrdiff_t>(row + end), d);
            }
            x = end;
        }
    }
    const auto opaque = [&](std::size_t p) { return rgba[p * 4 + 3] != 0; };
    std::vector<std::uint32_t> run_width(n, 0);  // the opaque run in its row each pixel is part of
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::size_t row = std::size_t{y} * width;
        for (std::uint32_t x = 0; x < width;) {
            std::uint32_t end = x;
            while (end < width && opaque(row + end)) {
                ++end;
            }
            std::fill(run_width.begin() + static_cast<std::ptrdiff_t>(row + x),
                      run_width.begin() + static_cast<std::ptrdiff_t>(row + end), end - x);
            x = end + 1;
        }
    }
    // The colour around each pixel and what roof it is of.
    const std::array<std::vector<float>, 3> channel = around_rgb(rgba, width, height, 2U);
    std::vector<std::uint8_t> colours(n, 0);
    std::vector<std::uint8_t> blue_seeds(n, 0);
    for (std::size_t p = 0; p < n; ++p) {
        if (opaque(p) && !on_plate(p)) {
            const auto byte = [&](std::size_t k) {
                return static_cast<std::uint8_t>(std::lround(std::clamp(channel[k][p], 0.0F, 1.0F) * 255.0F));
            };
            const Hsv c = to_hsv(assets::Rgba{byte(0), byte(1), byte(2), 255});
            colours[p] = roof_colours(c);
            blue_seeds[p] = blue_seed(c) ? 1 : 0;
        }
    }
    // Where the sky's edge above a pixel runs steeply on either side, it is a gable's or a
    // wall's edge, not a roof's: a roof meets the sky along a ridge or eave, flat in the picture.
    // Snow starts only from the flat edges (red tiles apart, which are a roof wherever they are).
    const auto reach = static_cast<std::uint32_t>(px(4.0F));
    const float rise = 0.5F * static_cast<float>(reach) + 0.5F;  // a ridge rises 1 in 2, a gable more
    const auto sky_edge = [&](std::uint32_t x, std::uint32_t y) {
        return y > 0 && opaque(std::size_t{y} * width + x) && !opaque(std::size_t{y - 1} * width + x);
    };
    // The rows from the sky's edge at row `e` to the nearest one in column x (more than `rise`: none).
    const auto step = [&](std::uint32_t x, std::uint32_t e) {
        const auto limit = static_cast<std::uint32_t>(rise);
        for (std::uint32_t d = 0; d <= limit; ++d) {
            if ((e >= d && sky_edge(x, e - d)) || (e + d < height && sky_edge(x, e + d))) {
                return static_cast<float>(d);
            }
        }
        return rise + 1.0F;
    };
    // `both`: flat on both sides (along a ridge); else on one (also where a ridge meets a hip or gable).
    const auto flat_sky = [&](std::size_t p, bool both) {
        const auto x = static_cast<std::uint32_t>(p % width);
        const auto y = static_cast<std::uint32_t>(p / width);
        if (depth[p] == 0 || depth[p] > y) {
            return false;
        }
        const std::uint32_t e = y + 1 - depth[p];  // the row under the sky
        const float left = x >= reach ? step(x - reach, e) : rise + 1.0F;
        const float right = x + reach < width ? step(x + reach, e) : rise + 1.0F;
        return (both ? std::max(left, right) : std::min(left, right)) <= rise;
    };
    const auto apart = [&](std::size_t p, std::size_t q, float most) {
        return std::max({std::fabs(channel[0][p] - channel[0][q]), std::fabs(channel[1][p] - channel[1][q]),
                         std::fabs(channel[2][p] - channel[2][q])}) > most;
    };

    std::vector<float> roof(n, 0.0F);  // how thick the snow lies, 0 .. 1
    std::vector<std::uint8_t> seen(n, 0);
    std::vector<std::size_t> patch;
    std::vector<std::size_t> stack;
    // The pixels (4-neighbours) from `start` on that `inside(from, to)` lets in.
    const auto flood = [&](std::size_t start, const auto& inside) {
        patch.clear();
        stack.assign(1, start);
        seen[start] = 1;
        while (!stack.empty()) {
            const std::size_t p = stack.back();
            stack.pop_back();
            patch.push_back(p);
            const std::size_t x = p % width;
            const std::size_t next[4] = {x > 0 ? p - 1 : n, x + 1 < width ? p + 1 : n, p >= width ? p - width : n,
                                         p + width < n ? p + width : n};
            for (const std::size_t q : next) {
                if (q < n && seen[q] == 0 && inside(p, q)) {
                    seen[q] = 1;
                    stack.push_back(q);
                }
            }
        }
    };
    // Red tiles: a patch reaching the sky or a large one is a roof, wholly under snow. On walls only a
    // large one: their reddish stakes and boards reach the sky too.
    for (std::size_t p = 0; p < n; ++p) {
        if (seen[p] != 0 || tiles[p] == 0) {
            continue;
        }
        flood(p, [&](std::size_t, std::size_t q) { return tiles[q] != 0; });
        const bool open =
            std::any_of(patch.begin(), patch.end(), [&](std::size_t q) { return static_cast<float>(depth[q]) <= sky; });
        if ((open && !tops_only) || patch.size() >= big) {
            for (const std::size_t q : patch) {
                roof[q] = 1.0F;
            }
        }
    }
    const std::vector<float> tiled = roof;
    // Under a roof of red tiles or of copper everything of another colour is a wall or a column.
    const auto roof_pixels = static_cast<std::size_t>(std::ranges::count(tiled, 1.0F)) + copper;
    const bool one_roof = !tops_only && static_cast<float>(roof_pixels) >= kOneRoof * static_cast<float>(above_plate);
    // The others: from where they meet the sky down over the colour of the roof there, as far as it
    // goes on smoothly, thinning towards the depth of their kind.
    for (const std::uint8_t colour : {kSlate, kMossy, kBlue, kShingles}) {
        if (one_roof) {
            break;
        }
        const auto most = [&](std::size_t q) {
            if (colour != kShingles) {
                return deep;
            }
            return static_cast<float>(run_width[q]) < stake ? std::min(wood, tip) : wood;
        };
        const float thin = colour == kShingles ? wood_fade : fade;
        // Blue runs from white to dark blue, wood from light to shade: only slate keeps to one colour.
        const float range = colour == kSlate ? kRange : 1.0F;
        const auto is = [&](std::size_t q) {
            return (colours[q] & colour) != 0 && static_cast<float>(depth[q]) <= most(q);
        };
        const auto touches = [&](std::size_t q) {
            return is(q) && static_cast<float>(depth[q]) <= sky && (colour != kBlue || blue_seeds[q] != 0);
        };
        const auto seed = [&](std::size_t q) { return touches(q) && flat_sky(q, false); };
        std::fill(seen.begin(), seen.end(), std::uint8_t{0});
        std::vector<std::uint8_t> seeds(n, 0);
        // Each patch of seeds has the colour of its ridge: the snow spreads only over that colour, so
        // from where a ridge meets a gable it does not run down the gable's wall of another colour.
        std::vector<std::array<float, 3>> ridge_colour;
        std::vector<std::uint32_t> ridge_of(n, 0);
        for (std::size_t p = 0; p < n; ++p) {
            if (seen[p] != 0 || !seed(p)) {
                continue;
            }
            flood(p, [&](std::size_t, std::size_t q) { return seed(q); });
            const auto [left, right] = std::minmax_element(
                patch.begin(), patch.end(), [&](std::size_t a, std::size_t b) { return a % width < b % width; });
            std::array<float, 3> sum{};
            std::size_t ridge = 0;
            for (const std::size_t q : patch) {
                if (flat_sky(q, true)) {
                    for (std::size_t k = 0; k < 3; ++k) {
                        sum[k] += channel[k][q];
                    }
                    ++ridge;
                }
            }
            if (ridge == 0 || static_cast<float>(*right % width - *left % width + 1) <
                                  (colour == kShingles || tops_only ? wood_wide : wide)) {
                continue;
            }
            for (float& c : sum) {
                c /= static_cast<float>(ridge);
            }
            ridge_colour.push_back(sum);
            for (const std::size_t q : patch) {
                seeds[q] = 1;
                ridge_of[q] = static_cast<std::uint32_t>(ridge_colour.size() - 1);
            }
        }
        std::fill(seen.begin(), seen.end(), std::uint8_t{0});
        for (std::size_t p = 0; p < n; ++p) {
            if (seeds[p] == 0 && touches(p) && static_cast<float>(depth[p]) <= verge) {
                roof[p] = 1.0F;  // under a steep edge only a thin cap, as on a gable's verge
            }
            if (seen[p] != 0 || seeds[p] == 0) {
                continue;
            }
            const std::array<float, 3>& ridge = ridge_colour[ridge_of[p]];
            const auto like_ridge = [&](std::size_t q) {
                return std::max({std::fabs(channel[0][q] - ridge[0]), std::fabs(channel[1][q] - ridge[1]),
                                 std::fabs(channel[2][q] - ridge[2])}) <= kRidge;
            };
            flood(p, [&](std::size_t from, std::size_t q) {
                return is(q) && !apart(from, q, kStep) && !apart(p, q, range) && like_ridge(q);
            });
            for (const std::size_t q : patch) {
                // Not to an even depth: the snow's lower edge waves, else it ran in a straight line.
                const float wave = grid_noise(static_cast<float>(q % width) / drift, 0.0F, 4096, 7);
                const float lowest = most(q) * (1.0F + 0.25F * wave);
                roof[q] = std::max(roof[q], std::clamp((lowest - static_cast<float>(depth[q])) / thin, 0.0F, 1.0F));
            }
        }
    }
    // Small gaps that a roof closes in on every side go under the snow too.
    std::fill(seen.begin(), seen.end(), std::uint8_t{0});
    const auto gap = [&](std::size_t q) { return opaque(q) && roof[q] == 0.0F; };
    const auto closed = [&] {
        return std::all_of(patch.begin(), patch.end(), [&](std::size_t q) {
            const std::size_t x = q % width;
            // The top edge closes too: the building goes on above (a column under a roof's top corner).
            return x > 0 && x + 1 < width && q + width < n && (gap(q - 1) || roof[q - 1] != 0.0F) &&
                   (gap(q + 1) || roof[q + 1] != 0.0F) && (q < width || gap(q - width) || roof[q - width] != 0.0F) &&
                   (gap(q + width) || roof[q + width] != 0.0F);
        });
    };
    for (std::size_t p = 0; p < n; ++p) {
        if (seen[p] == 0 && gap(p)) {
            flood(p, [&](std::size_t, std::size_t q) { return gap(q); });
            if (patch.size() <= hole && closed()) {
                for (const std::size_t q : patch) {
                    roof[q] = 1.0F;
                }
            }
        }
    }
    // Soft edges: each pixel's snow the mean of its neighbours'. The red tiles' stay sharp, as they
    // were: a pixel mostly among them (a speck of another colour) wholly under snow.
    std::vector<std::uint8_t> tiled_mask(n, 0);
    for (std::size_t p = 0; p < n; ++p) {
        if (tiled[p] != 0.0F) {
            tiled_mask[p] = 1;
            roof[p] = 0.0F;
        }
    }
    const std::vector<float> among_tiles = around_binary(tiled_mask, rgba, width, height, 1U);
    std::vector<float> soft = around(roof, rgba, width, height, 1U);
    for (std::size_t p = 0; p < n; ++p) {
        soft[p] = !opaque(p) ? 0.0F : tiled_mask[p] != 0 || among_tiles[p] >= 0.6F ? 1.0F : soft[p];
    }
    return soft;
}

/// The picture an animation's frames have in common: the middle value of each pixel, so what moves
/// over it for less than half of the time (a mill's sails) is gone.
std::vector<std::uint8_t> still_picture(const std::vector<std::vector<std::uint8_t>>& frames) {
    std::vector<std::uint8_t> out(frames.front().size());
    std::vector<std::uint8_t> values;
    values.reserve(frames.size());
    const std::vector<std::uint8_t>& first = frames.front();
    for (std::size_t p = 0; p + 3 < out.size(); p += 4) {
        bool same = true;
        for (std::size_t f = 1; f < frames.size(); ++f) {
            if (std::memcmp(&frames[f][p], &first[p], 4) != 0) {
                same = false;
                break;
            }
        }
        if (same) {
            if (first[p + 3] != 0) {
                out[p] = first[p];
                out[p + 1] = first[p + 1];
                out[p + 2] = first[p + 2];
                out[p + 3] = 255;
            }
            continue;
        }
        const auto opaque = static_cast<std::size_t>(
            std::count_if(frames.begin(), frames.end(), [&](const auto& frame) { return frame[p + 3] != 0; }));
        if (opaque * 2 <= frames.size()) {
            continue;
        }
        for (std::size_t k = 0; k < 3; ++k) {
            values.clear();
            for (const std::vector<std::uint8_t>& frame : frames) {
                if (frame[p + 3] != 0) {
                    values.push_back(frame[p + k]);
                }
            }
            const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
            std::nth_element(values.begin(), middle, values.end());
            out[p + k] = *middle;
        }
        out[p + 3] = 255;
    }
    return out;
}

/// The pixels of an animation's frame that show something moving before the still picture: around
/// them it is lighter or of another colour. Only darker is the shadow it casts.
std::vector<bool> moving_pixels(std::span<const std::uint8_t> frame, const std::array<std::vector<float>, 3>& rest,
                                std::uint32_t width, std::uint32_t height) {
    constexpr float kLighter = 0.08F;
    constexpr float kOtherColour = 0.025F;
    const std::size_t n = std::size_t{width} * height;
    const std::array<std::vector<float>, 3> now = around_rgb(frame, width, height, 1U);
    std::vector<std::uint8_t> moves_mask(n, 0);
    for (std::size_t p = 0; p < n; ++p) {
        const float light = now[0][p] + now[1][p] + now[2][p];
        const float rest_light = rest[0][p] + rest[1][p] + rest[2][p];
        const float shade = rest_light > 0.0F ? std::min(1.0F, light / rest_light) : 1.0F;
        float other = 0.0F;
        for (std::size_t k = 0; k < 3; ++k) {
            other = std::max(other, std::fabs(now[k][p] - rest[k][p] * shade));
        }
        moves_mask[p] = light - rest_light > 3.0F * kLighter || other > kOtherColour ? 1 : 0;
    }
    const std::vector<float> moves = around_binary(moves_mask, frame, width, height, 2U);  // no single specks
    std::vector<bool> out(n);
    for (std::size_t p = 0; p < n; ++p) {
        out[p] = moves[p] >= 0.45F;
    }
    return out;
}

/// Whether a pixel of a winter picture is grass under snow (the bluish white of snow()).
bool snowy(std::span<const std::uint8_t> rgba, std::size_t p) noexcept {
    const Hsv c = to_hsv(assets::Rgba{rgba[p * 4], rgba[p * 4 + 1], rgba[p * 4 + 2], 255});
    return rgba[p * 4 + 3] != 0 && c.v >= 0.6F && c.s <= 0.15F && c.h >= 190.0F && c.h <= 230.0F;
}

/// How much of each pixel of `ground` (drawn, 0 .. 1) lies under the meadow's snow: the shaded grass
/// the seasons leave green and the dark pixels among it. A wall's few greenish pixels stay.
std::vector<float> shaded_grass(std::vector<float> ground, std::span<const std::uint8_t> rgba, std::uint32_t width,
                                std::uint32_t height) {
    const std::size_t n = ground.size();
    std::vector<Hsv> colour(n);
    std::vector<std::uint8_t> green(n, 0);
    std::vector<float> sure(n, 0.0F);
    bool any_drawn = false;
    for (std::size_t p = 0; p < n; ++p) {
        if (ground[p] < 0.25F || rgba[p * 4 + 3] == 0) {
            continue;
        }
        any_drawn = true;
        const Hsv c = to_hsv({rgba[p * 4], rgba[p * 4 + 1], rgba[p * 4 + 2], 255});
        const bool lush = c.h >= 85.0F && c.h <= 170.0F && c.s >= 0.45F && c.v >= 0.15F;
        const bool dull = c.h >= 65.0F && c.h <= 170.0F && c.s >= 0.3F && c.v <= 0.5F;
        green[p] = lush || dull ? 1 : 0;
        sure[p] = lush ? 1.0F : 0.0F;
        colour[p] = c;
    }
    if (!any_drawn) {
        std::fill(ground.begin(), ground.end(), 0.0F);
        return ground;
    }
    const std::vector<float> near = around_binary(green, rgba, width, height, 2U);
    for (std::size_t p = 0; p < n; ++p) {
        if (ground[p] < 0.25F || rgba[p * 4 + 3] == 0) {
            ground[p] = 0.0F;
            continue;
        }
        const Hsv& c = colour[p];
        const bool wood = c.h <= 45.0F && c.s >= 0.4F && c.v >= 0.3F;
        const bool grass = green[p] != 0 || (c.v <= 0.45F && !wood);
        ground[p] = std::max(sure[p], grass ? std::clamp((near[p] - 0.1F) / 0.15F, 0.0F, 1.0F) : 0.0F);
    }
    return ground;
}

/// The meadow's snow in the shade: bluish as in the light, whatever ground lies under it, and little darker.
Hsv shaded_snow(const Hsv& c) noexcept {
    return Hsv{210.0F, 0.11F, 0.65F + 0.28F * c.v};
}

/// The colour of a roof's pixel under snow `thick` (0 .. 1), its light and shade kept.
assets::Rgba under_snow(assets::Rgba c, float thick) noexcept {
    return mix_rgb(c, to_rgba(snow(Hsv{0.0F, 0.0F, to_hsv(c).v}), 255), 0.9F * thick);
}

}  // namespace

void snow_on_roofs(std::span<std::uint8_t> rgba, std::uint32_t width, std::uint32_t height, std::uint32_t zoom,
                   bool tops_only, std::span<const std::uint8_t> foot) {
    const std::vector<float> thick = roof_snow(rgba, width, height, zoom, tops_only, foot);
    for (std::size_t p = 0; p < thick.size(); ++p) {
        if (thick[p] > 0.0F) {
            const assets::Rgba c = under_snow({rgba[p * 4], rgba[p * 4 + 1], rgba[p * 4 + 2], 255}, thick[p]);
            rgba[p * 4] = c.r;
            rgba[p * 4 + 1] = c.g;
            rgba[p * 4 + 2] = c.b;
        }
    }
}

SeasonSource::SeasonSource(const SpriteSource& source, Season season, std::vector<bool> nature,
                           const std::vector<bool>& ground, std::vector<bool> forest, std::uint32_t zoom,
                           std::vector<bool> bare, std::vector<bool> walls, std::vector<std::uint8_t> tones,
                           std::vector<BuildingPicture> pictures, std::span<const assets::Rgba> palette)
    : m_source(source),
      m_season(season),
      m_zoom(zoom),
      m_nature(std::move(nature)),
      m_forest(std::move(forest)),
      m_ground(ground),
      m_bare(std::move(bare)),
      m_walls(std::move(walls)),
      m_tones(std::move(tones)) {
    // The pictures that take snow: of buildings that are no nature nor bare, all their sprites there.
    const auto flag = [](const std::vector<bool>& f, std::uint32_t i) { return i < f.size() && f[i]; };
    if (season == Season::Winter) {
        m_picture_of.assign(source.count(), -1);
        for (BuildingPicture& picture : pictures) {
            const bool takes =
                !picture.sprites.empty() && std::ranges::all_of(picture.sprites, [&](const TileSprite& t) {
                    return t.sprite < source.count() && !flag(m_nature, t.sprite) && !flag(m_bare, t.sprite);
                });
            if (!takes) {
                continue;
            }
            for (const TileSprite& t : picture.sprites) {
                m_picture_of[t.sprite] = static_cast<std::int32_t>(m_pictures.size());
            }
            m_pictures.push_back(std::move(picture));
        }
        m_making.assign(m_pictures.size(), 0);
    }
    std::vector<std::uint8_t> rgba;
    for (std::uint32_t i = 0; i < ground.size() && i < source.count(); ++i) {
        if (!ground[i] || !source.pixels(i, rgba)) {
            continue;
        }
        for (std::size_t p = 0; p + 3 < rgba.size(); p += 4) {
            const assets::Rgba c{rgba[p], rgba[p + 1], rgba[p + 2], 255};
            // Only the clearly coloured greens: slate, green-grey walls and paving share the
            // meadow's greyish ones. Its dark greens (the verges at roads and yards) apart: slate
            // and walls have some of them too, so they change only beside the bright ones. Not
            // its yellows: clay walls and a forge's fire share them.
            const Hsv h = to_hsv(c);
            if (rgba[p + 3] != 0 && h.s > 0.3F && h.h >= kGrassHue && meadow_weight(h) > 0.0F) {
                (h.v > 0.35F ? m_grass : m_dark_grass).push_back(rgb_key(c));
            }
        }
    }
    for (std::vector<std::uint32_t>* colours : {&m_grass, &m_dark_grass}) {
        std::sort(colours->begin(), colours->end());
        colours->erase(std::unique(colours->begin(), colours->end()), colours->end());
    }
    m_grass_table.fill(kEmptyKey);
    const auto add_grass = [&](std::uint32_t key, std::uint32_t kind) {
        std::size_t slot = colour_hash(key);
        while (m_grass_table[slot] != kEmptyKey && (m_grass_table[slot] >> 2U) != key) {
            slot = (slot + 1) & (m_grass_table.size() - 1);
        }
        if (m_grass_table[slot] == kEmptyKey) {
            m_grass_table[slot] = (key << 2U) | kind;
        } else {
            m_grass_table[slot] |= kind;
        }
    };
    for (const std::uint32_t key : m_grass) {
        add_grass(key, kFlagGrass);
    }
    for (const std::uint32_t key : m_dark_grass) {
        add_grass(key, kFlagDarkGrass);
    }
    if (!palette.empty()) {
        m_colours.assign(1024, ColourEntry{});
        for (const assets::Rgba& raw : palette) {
            const assets::Rgba c{raw.r, raw.g, raw.b, 255};
            const std::uint32_t key = rgb_key(c);
            std::size_t slot = colour_hash(key);
            while (m_colours[slot].key != kEmptyKey && m_colours[slot].key != key) {
                slot = (slot + 1) & (m_colours.size() - 1);
            }
            if (m_colours[slot].key == key) {
                continue;
            }
            const Hsv h = to_hsv(c);
            ColourEntry e;
            e.key = key;
            e.seasonal = season_colour(c, m_season);
            e.cold = to_rgba(cold_water(h, 1.0F), 255);
            e.snowy = to_rgba(snow(h), 255);
            e.meadow_w = meadow_weight(h);
            e.green_w = green_weight(h);
            e.value = h.v;
            e.flags = grass_kind(key);
            if (h.h >= 15.0F && h.h <= 42.0F && h.s > 0.35F) {
                e.flags |= kFlagSandy;
            }
            if (red_tiles(h)) {
                e.flags |= kFlagRedTile;
            }
            m_colours[slot] = e;
        }
    }
}

std::uint32_t SeasonSource::rgb_key(assets::Rgba c) noexcept {
    return std::uint32_t{c.r} << 16U | std::uint32_t{c.g} << 8U | c.b;
}

const SeasonSource::ColourEntry* SeasonSource::find_colour(std::uint32_t key) const noexcept {
    if (m_colours.empty()) {
        return nullptr;
    }
    for (std::size_t slot = colour_hash(key); m_colours[slot].key != kEmptyKey;
         slot = (slot + 1) & (m_colours.size() - 1)) {
        if (m_colours[slot].key == key) {
            return &m_colours[slot];
        }
    }
    return nullptr;
}

std::uint8_t SeasonSource::grass_kind(std::uint32_t key) const noexcept {
    for (std::size_t slot = colour_hash(key); m_grass_table[slot] != kEmptyKey;
         slot = (slot + 1) & (m_grass_table.size() - 1)) {
        if ((m_grass_table[slot] >> 2U) == key) {
            return static_cast<std::uint8_t>(m_grass_table[slot] & 3U);
        }
    }
    return 0;
}

void SeasonSource::prepare(const std::atomic<bool>* cancel) const {
    if (m_season != Season::Winter || m_pictures.empty()) {
        return;
    }
    m_premade.assign(m_source.count(), {});
    const std::size_t workers =
        std::min<std::size_t>(std::clamp(std::thread::hardware_concurrency(), 1U, 16U), m_pictures.size());
    std::atomic<std::size_t> next{0};
    sim::run_parallel(workers, [&] {
        for (std::size_t p = next++; p < m_pictures.size(); p = next++) {
            if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
                return;
            }
            std::vector<std::vector<std::uint8_t>> made = snow_picture(p);
            for (std::size_t k = 0; k < made.size(); ++k) {
                const std::uint32_t sprite = m_pictures[p].sprites[k].sprite;
                if (sprite < m_premade.size() && m_picture_of[sprite] == static_cast<std::int32_t>(p) &&
                    !made[k].empty()) {
                    m_premade[sprite] = std::move(made[k]);
                }
            }
        }
    });
}

bool SeasonSource::pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const {
    if (const auto winter = winter_picture(i)) {
        return m_source.pixels(*winter, rgba);
    }
    if (i < m_premade.size() && !m_premade[i].empty()) {
        rgba = m_premade[i];  // a copy: other sources (docks, river mouths) read the same picture
        return true;
    }
    if (i < m_picture_of.size() && m_picture_of[i] >= 0) {
        const auto p = static_cast<std::size_t>(m_picture_of[i]);
        std::unique_lock lock(m_mutex);
        for (;;) {
            if (const auto it = m_made.find(i); it != m_made.end()) {
                rgba = std::move(it->second);
                m_made.erase(it);
                return true;
            }
            if (m_making[p] == 0) {
                break;
            }
            m_picture_done.wait(lock);
        }
        m_making[p] = 1;
        // Also when there is no memory for the picture: the threads waiting for it try themselves.
        const auto done = [&](std::uint8_t* making) {
            if (!lock.owns_lock()) {
                lock.lock();
            }
            *making = 0;
            m_picture_done.notify_all();
        };
        const std::unique_ptr<std::uint8_t, decltype(done)> made_or_failed(&m_making[p], done);
        lock.unlock();
        std::vector<std::vector<std::uint8_t>> made = snow_picture(p);
        lock.lock();
        bool found = false;
        for (std::size_t k = 0; k < made.size(); ++k) {
            const std::uint32_t sprite = m_pictures[p].sprites[k].sprite;
            if (sprite == i) {
                rgba = std::move(made[k]);
                found = !rgba.empty();
            } else if (!made[k].empty()) {
                m_made[sprite] = std::move(made[k]);
            }
        }
        return found;
    }
    if (!m_source.pixels(i, rgba)) {
        return false;
    }
    colour_grass(i, rgba);
    if (m_season == Season::Winter && !(i < m_nature.size() && m_nature[i])) {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        m_source.size(i, width, height);
        if (std::size_t{width} * height * 4 == rgba.size()) {
            if (!(i < m_bare.size() && m_bare[i])) {
                snow_on_roofs(rgba, width, height, m_zoom, i < m_walls.size() && m_walls[i]);
            }
        }
    }
    return true;
}

std::vector<std::vector<std::uint8_t>> SeasonSource::snow_picture(std::size_t p) const {
    const std::vector<TileSprite>& picture = m_pictures[p].sprites;
    const std::span<const SnowShape> drawn = m_pictures[p].snow;
    std::vector<std::vector<std::uint8_t>> out(picture.size());
    std::vector<std::vector<std::uint8_t>> plain(picture.size());  // before its grass was coloured
    // Each sprite where the map draws it: its left edge at its tile's, its foot at the tile's bottom.
    const auto tw = static_cast<std::int32_t>(64U >> std::min(m_zoom, 2U));
    const std::int32_t th = tw / 2;
    struct Placed {
        std::int32_t left = 0;
        std::int32_t top = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
    };
    std::vector<Placed> placed(picture.size());
    std::int32_t min_x = std::numeric_limits<std::int32_t>::max();
    std::int32_t min_y = min_x;
    std::int32_t max_x = std::numeric_limits<std::int32_t>::min();
    std::int32_t max_y = max_x;
    for (std::size_t k = 0; k < picture.size(); ++k) {
        const TileSprite& t = picture[k];
        Placed& at = placed[k];
        m_source.size(t.sprite, at.width, at.height);
        if (!m_source.pixels(t.sprite, out[k]) || std::size_t{at.width} * at.height * 4 != out[k].size()) {
            out[k].clear();
            continue;
        }
        plain[k] = out[k];
        colour_grass(t.sprite, out[k]);
        at.left = (t.x - t.y) * (tw / 2);
        at.top = (t.x + t.y) * (th / 2) + th - 1 - static_cast<std::int32_t>(at.height);
        min_x = std::min(min_x, at.left);
        min_y = std::min(min_y, at.top);
        max_x = std::max(max_x, at.left + static_cast<std::int32_t>(at.width));
        max_y = std::max(max_y, at.top + static_cast<std::int32_t>(at.height));
    }
    if (max_x <= min_x || max_y <= min_y) {
        return out;
    }
    const auto width = static_cast<std::uint32_t>(max_x - min_x);
    const auto height = static_cast<std::uint32_t>(max_y - min_y);
    const std::size_t n = std::size_t{width} * height;
    std::uint32_t frames = 1;
    for (const TileSprite& t : picture) {
        frames = std::max(frames, t.frame + 1);
    }
    std::vector<std::vector<std::uint8_t>> shown(frames, std::vector<std::uint8_t>(n * 4, 0));
    std::vector<std::vector<std::int32_t>> owner(frames, std::vector<std::int32_t>(n, -1));  // each pixel's sprite
    std::vector<std::uint8_t> foot(n, 0);
    const bool steady = m_pictures[p].steady;
    std::vector<std::uint8_t> whitened(n, 0);  // of a steady picture: grass under snow in any frame, so in all
    // Back to front, as the map draws them.
    std::vector<std::size_t> order(picture.size());
    for (std::size_t k = 0; k < order.size(); ++k) {
        order[k] = k;
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        const std::int32_t da = picture[a].x + picture[a].y;
        const std::int32_t db = picture[b].x + picture[b].y;
        return da != db ? da < db : picture[a].x < picture[b].x;
    });
    const std::uint32_t plate = plate_rows(m_zoom);
    for (const std::size_t k : order) {
        const Placed& at = placed[k];
        const std::uint32_t f = picture[k].frame;
        for (std::uint32_t y = 0; !out[k].empty() && y < at.height; ++y) {
            for (std::uint32_t x = 0; x < at.width; ++x) {
                const std::size_t from = (std::size_t{y} * at.width + x) * 4;
                if (out[k][from + 3] == 0) {
                    continue;
                }
                const std::size_t to = std::size_t(at.top - min_y + static_cast<std::int32_t>(y)) * width +
                                       std::size_t(at.left - min_x + static_cast<std::int32_t>(x));
                std::copy_n(&out[k][from], 4, &shown[f][to * 4]);
                foot[to] = y + plate >= at.height ? 1 : 0;
                if (steady && !std::equal(&out[k][from], &out[k][from] + 3, &plain[k][from])) {
                    whitened[to] = 1;
                }
                owner[f][to] = static_cast<std::int32_t>(k);
            }
        }
    }
    // The snow is found once for all frames of an animation, in the building at rest: found in each
    // frame, what moves before the roof (a mill's sails and their shadow) would leave holes in it.
    const std::vector<std::uint8_t> still = frames > 1 ? still_picture(shown) : shown.front();
    const std::uint32_t first = picture.front().sprite;
    std::vector<float> thick =
        drawn.empty() ? roof_snow(still, width, height, m_zoom, first < m_walls.size() && m_walls[first], foot)
                      : snow_cover(drawn, SnowShape::Kind::Area, min_x, min_y, width, height, m_zoom, still);
    const std::vector<float> ground =
        drawn.empty()
            ? std::vector<float>(n, 0.0F)
            : shaded_grass(snow_cover(drawn, SnowShape::Kind::Ground, min_x, min_y, width, height, m_zoom, still),
                           still, width, height);
    const std::array<std::vector<float>, 3> rest =
        frames > 1 ? around_rgb(still, width, height, 1U) : std::array<std::vector<float>, 3>{};
    for (std::uint32_t f = 0; f < frames; ++f) {
        if (steady) {
            thick = snow_cover(drawn, SnowShape::Kind::Area, min_x, min_y, width, height, m_zoom, shown[f], f);
        }
        const std::vector<bool> before =
            frames > 1 && !steady ? moving_pixels(shown[f], rest, width, height) : std::vector<bool>(n);
        // Each sprite takes back what it shows; what the sprites in front of it hide stays as it was.
        for (std::size_t q = 0; q < n; ++q) {
            if (owner[f][q] < 0) {
                continue;
            }
            // Grass in a passing shadow, too dark for colour_grass: the still picture knows its snow.
            const bool shaded = frames > 1 && snowy(still, q) && !snowy(shown[f], q);
            const bool settled = whitened[q] != 0 && still[q * 4 + 3] != 0;
            if (!shaded && !settled && ((thick[q] == 0.0F && ground[q] == 0.0F) || before[q])) {
                continue;
            }
            const auto k = static_cast<std::size_t>(owner[f][q]);
            const Placed& at = placed[k];
            const std::size_t x = q % width - static_cast<std::size_t>(at.left - min_x);
            const std::size_t y = q / width - static_cast<std::size_t>(at.top - min_y);
            const std::size_t to = (y * at.width + x) * 4;
            if (thick[q] < 0.0F) {  // drawn bare
                std::copy_n(&plain[k][to], 3, &out[k][to]);
                continue;
            }
            const std::uint8_t* const base = settled ? &still[q * 4] : &out[k][to];
            const assets::Rgba grass{base[0], base[1], base[2], 255};
            const assets::Rgba bare =
                ground[q] > 0.0F ? mix_rgb(grass, to_rgba(shaded_snow(to_hsv(grass)), 255), ground[q]) : grass;
            const assets::Rgba c = shaded ? season_colour(bare, Season::Winter) : under_snow(bare, thick[q]);
            out[k][to] = c.r;
            out[k][to + 1] = c.g;
            out[k][to + 2] = c.b;
        }
    }
    return out;
}

void SeasonSource::colour_grass(std::uint32_t i, std::vector<std::uint8_t>& rgba) const {
    if (i < m_fields.size() && m_fields[i]) {
        return;
    }
    const bool nature = i < m_nature.size() && m_nature[i];
    const bool forest = i < m_forest.size() && m_forest[i];
    const bool plain = i < m_ground.size() && m_ground[i];
    if (!nature && m_grass.empty()) {
        return;  // no grass known: buildings and roads keep their colours
    }
    const auto colour = [&](std::size_t p) { return assets::Rgba{rgba[p * 4], rgba[p * 4 + 1], rgba[p * 4 + 2], 255}; };
    const auto put = [&](std::size_t p, assets::Rgba c) {
        rgba[p * 4] = c.r;
        rgba[p * 4 + 1] = c.g;
        rgba[p * 4 + 2] = c.b;
    };
    if (nature && m_season != Season::Winter) {
        if (m_season == Season::Autumn && forest) {
            colour_forest(i, rgba);
            return;
        }
        for (std::size_t p = 0; p * 4 + 3 < rgba.size(); ++p) {
            if (rgba[p * 4 + 3] == 0) {
                continue;
            }
            const assets::Rgba c = colour(p);
            if (const ColourEntry* e = find_colour(rgb_key(c))) {
                put(p, e->seasonal);
            } else {
                put(p, seasonal(c));
            }
        }
        return;
    }
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    m_source.size(i, width, height);
    const std::size_t n = std::size_t{width} * height;
    if (n * 4 != rgba.size()) {
        return;  // shortcut: a sprite of another size stays as it is (none known)
    }
    // How much of the season each pixel takes, 0 .. 1. In nature snow lies where the greens are,
    // spread over their 3 x 3 neighbourhood: the dark pixels between the leaves and blades get
    // their share, so a tree or meadow is evenly white, not speckled. On a building or road only
    // the colours of the ground's own grass change, and only in a patch of them: a roof or wall
    // that shares a few of those colours keeps them.
    std::vector<float> covered(n, 0.0F);
    if (!nature) {
        std::vector<std::uint8_t> seed(n, 0);
        std::vector<std::uint8_t> any(n, 0);
        bool has_grass = false;
        for (std::size_t p = 0; p < n; ++p) {
            if (rgba[p * 4 + 3] == 0) {
                continue;
            }
            const std::uint8_t kind = grass_kind(rgb_key(colour(p)));
            if ((kind & kFlagGrass) != 0) {
                seed[p] = 1;
                any[p] = 1;
                has_grass = true;
            } else if ((kind & kFlagDarkGrass) != 0) {
                any[p] = 1;
                has_grass = true;
            }
        }
        if (!has_grass) {
            return;  // no grass pixels in this sprite at all
        }
        std::vector<float> near;
        std::vector<float> patch;
        around_binary_pair(seed, any, rgba, width, height, 2U, near, patch);
        bool has_covered = false;
        for (std::size_t p = 0; p < n; ++p) {
            if (any[p] == 0) {
                continue;
            }
            if (seed[p] != 0) {  // the grass, if not a few pixels in a dark roof
                covered[p] = std::min(std::clamp((patch[p] - 0.3F) / 0.2F, 0.0F, 1.0F),
                                      std::clamp((near[p] - 0.1F) / 0.15F, 0.0F, 1.0F));
            } else {  // its shade and verges, or a patch of grass all in shade
                covered[p] = std::max(std::min(std::clamp((patch[p] - 0.3F) / 0.2F, 0.0F, 1.0F),
                                               std::clamp((near[p] - 0.15F) / 0.15F, 0.0F, 1.0F)),
                                      std::clamp((patch[p] - 0.8F) / 0.15F, 0.0F, 1.0F));
            }
            has_covered = has_covered || covered[p] > 0.0F;
        }
        if (!has_covered) {
            return;
        }
        if (m_season == Season::Autumn) {
            // The building's own greens that touch its grass (the dark band at a farm's foot) change with
            // it: spread from the grass through the strong greens next to it. Slate and grey roofs are
            // no strong green, and a roof's green speck touches no grass.
            std::vector<std::size_t> todo;
            for (std::size_t p = 0; p < n; ++p) {
                if (covered[p] >= 0.5F) {
                    todo.push_back(p);
                }
            }
            while (!todo.empty()) {
                const std::size_t p = todo.back();
                todo.pop_back();
                const std::size_t x = p % width;
                const std::array<std::size_t, 4> next{x > 0 ? p - 1 : p, x + 1 < width ? p + 1 : p,
                                                      p >= width ? p - width : p, p + width < n ? p + width : p};
                for (const std::size_t q : next) {
                    if (q != p && covered[q] < 1.0F && rgba[q * 4 + 3] != 0) {
                        const assets::Rgba cq = colour(q);
                        const ColourEntry* e = find_colour(rgb_key(cq));
                        const float gw = e != nullptr ? e->green_w : green_weight(to_hsv(cq));
                        if (gw >= 0.5F) {
                            covered[q] = 1.0F;
                            todo.push_back(q);
                        }
                    }
                }
            }
        }
        // A few pixels left in the middle of the change (flowers, leaves) go with their neighbours.
        const std::vector<float> filled = around(covered, rgba, width, height, 1U);
        for (std::size_t p = 0; p < n; ++p) {
            if (rgba[p * 4 + 3] == 0) {
                continue;
            }
            const float t = filled[p] >= 0.6F ? std::max(covered[p], filled[p]) : covered[p];
            if (t <= 0.0F) {
                continue;
            }
            const assets::Rgba c = colour(p);
            const ColourEntry* e = find_colour(rgb_key(c));
            const assets::Rgba target = m_season != Season::Winter
                                            ? (e != nullptr ? e->seasonal : seasonal(c))
                                            : (e != nullptr ? e->snowy : to_rgba(snow(to_hsv(c)), 255));
            put(p, t >= 1.0F ? target : mix_rgb(c, target, t));
        }
        return;
    }

    // Nature in Winter:
    std::vector<float> seed(n, 0.0F);
    for (std::size_t p = 0; p < n; ++p) {
        if (rgba[p * 4 + 3] != 0) {
            const assets::Rgba c = colour(p);
            const ColourEntry* e = find_colour(rgb_key(c));
            seed[p] = e != nullptr ? e->meadow_w : meadow_weight(to_hsv(c));
        }
    }
    const std::vector<float> near = around(seed, rgba, width, height, 1U);
    for (std::size_t p = 0; p < n; ++p) {
        if (rgba[p * 4 + 3] == 0) {
            continue;
        }
        const assets::Rgba c = colour(p);
        const ColourEntry* e = find_colour(rgb_key(c));
        bool sandy = false;
        float v = 0.0F;
        if (e != nullptr) {
            sandy = (e->flags & kFlagSandy) != 0;
            v = e->value;
        } else {
            const Hsv h = to_hsv(c);
            sandy = h.h >= 15.0F && h.h <= 42.0F && h.s > 0.35F;
            v = h.v;
        }
        // Sand and earth (orange and brown) only where the snow lies thick around them.
        const bool spreads = seed[p] > 0.0F || v < 0.35F || near[p] >= (sandy ? 0.3F : 0.25F);
        covered[p] = spreads ? std::min(1.0F, 2.0F * std::max(seed[p], near[p])) : 0.0F;
    }
    // A few pixels left in the middle of the change (flowers, leaves) go with their neighbours.
    const std::vector<float> filled = around(covered, rgba, width, height, 1U);
    const float half = static_cast<float>(width) / 2.0F;  // the tile's diamond at the sprite's foot
    for (std::size_t p = 0; p < n; ++p) {
        if (rgba[p * 4 + 3] == 0) {
            continue;
        }
        float t = filled[p] >= 0.6F ? std::max(covered[p], filled[p]) : covered[p];
        const assets::Rgba c = colour(p);
        const ColourEntry* e = find_colour(rgb_key(c));
        if (plain) {
            const auto x = static_cast<float>(p % width) + 0.5F;
            const auto y = static_cast<float>(p / width) + 0.5F;
            // A pixel of slack: the sprite's outermost pixels lie a little outside the exact diamond.
            const bool on_ground =
                std::fabs(x - half) / half + std::fabs(y - static_cast<float>(height) + half / 2.0F) / (half / 2.0F) <=
                1.0F + 2.0F / half;
            const float v = e != nullptr ? e->value : to_hsv(c).v;
            t = on_ground ? 1.0F : std::min(t, 0.45F + 0.55F * std::clamp((v - 0.2F) / 0.25F, 0.0F, 1.0F));
        } else if (forest) {
            // The dark branches and trunks show through the snow, so a tree is not wholly white.
            const float v = e != nullptr ? e->value : to_hsv(c).v;
            t = std::min(t, 0.45F + 0.55F * std::clamp((v - 0.2F) / 0.25F, 0.0F, 1.0F));
        }
        if (e != nullptr) {
            put(p, t <= 0.0F ? e->cold : (t >= 1.0F ? e->snowy : mix_rgb(e->cold, e->snowy, t)));
        } else {
            const Hsv h = to_hsv(c);
            put(p, mix_rgb(to_rgba(cold_water(h, 1.0F), 255), to_rgba(snow(h), 255), t));
        }
    }
}

void SeasonSource::colour_forest(std::uint32_t i, std::vector<std::uint8_t>& rgba) const {
    // The ground between the trees as the meadow: a wide patch almost wholly in the meadow's own
    // grass colours (the crowns share some of them, mixed with others).
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    m_source.size(i, width, height);
    const std::size_t n = std::size_t{width} * height;
    std::vector<std::uint8_t> grass;
    std::vector<float> ground;
    if (n * 4 == rgba.size() && !m_grass.empty()) {
        grass.assign(n, 0);
        for (std::size_t p = 0; p < n; ++p) {
            if (rgba[p * 4 + 3] != 0) {
                const assets::Rgba c{rgba[p * 4], rgba[p * 4 + 1], rgba[p * 4 + 2], 255};
                grass[p] = (grass_kind(rgb_key(c)) & kFlagGrass) != 0 ? 1 : 0;
            }
        }
        ground = around_binary(grass, rgba, width, height, 3U);
    }
    const auto tone = static_cast<LeafTone>(i < m_tones.size() ? m_tones[i] : 0U);
    // The crown: all above the diamond and what joins it down to the diamond's middle, but the open
    // meadow, so a big crown turns also where it hangs down over the diamond.
    std::vector<std::uint8_t> tree;
    if (!ground.empty() && tone != LeafTone::Green) {
        tree.assign(n, 0);
        const float half = static_cast<float>(width) / 2.0F;
        const float centre = static_cast<float>(height) - half / 2.0F;
        const auto row = [&](std::size_t q) { return static_cast<float>(q / width) + 0.5F; };
        std::vector<std::size_t> stack;
        for (std::size_t p = 0; p < n && row(p) < centre - half / 2.0F; ++p) {
            if (rgba[p * 4 + 3] != 0) {
                tree[p] = 1;
                stack.push_back(p);
            }
        }
        while (!stack.empty()) {
            const std::size_t p = stack.back();
            stack.pop_back();
            const std::size_t x = p % width;
            for (const std::size_t q : {x > 0 ? p - 1 : n, x + 1 < width ? p + 1 : n, p + width < n ? p + width : n}) {
                if (q < n && tree[q] == 0 && rgba[q * 4 + 3] != 0 && row(q) < centre &&
                    !(grass[q] != 0 && ground[q] >= 0.6F)) {
                    tree[q] = 1;
                    stack.push_back(q);
                }
            }
        }
    }
    for (std::size_t p = 0; p * 4 + 3 < rgba.size(); ++p) {
        if (rgba[p * 4 + 3] == 0) {
            continue;
        }
        const assets::Rgba c{rgba[p * 4], rgba[p * 4 + 1], rgba[p * 4 + 2], rgba[p * 4 + 3]};
        bool floor = !ground.empty() && grass[p] != 0 && ground[p] >= 0.8F;
        // The undergrowth on the tile's diamond stays green, only the crowns above it turn: below
        // the diamond's middle, fading in over a few pixels. Above the diamond is no floor.
        float crown = 1.0F;
        if (n * 4 == rgba.size() && (m_dry || tone != LeafTone::Green)) {
            const auto x = static_cast<float>(p % width) + 0.5F;
            const auto y = static_cast<float>(p / width) + 0.5F;
            const float half = static_cast<float>(width) / 2.0F;
            const float centre = static_cast<float>(height) - half / 2.0F;
            const bool on_ground = std::fabs(x - half) / half + std::fabs(y - centre) / (half / 2.0F) <=
                                   1.0F + 3.0F / half;  // twigs over its edge too
            // The meadow's grass colours from the diamond's top quarter, the crown's own down to its middle.
            const float cut = !grass.empty() && grass[p] != 0 ? centre - half / 4.0F : centre;
            crown = on_ground && (tree.empty() || tree[p] == 0) ? std::clamp((cut - y) / 3.0F, 0.0F, 1.0F) : 1.0F;
            floor = floor && on_ground;
        }
        const assets::Rgba out = floor ? seasonal(c) : autumn_leaf(c, tone, crown);
        rgba[p * 4] = out.r;
        rgba[p * 4 + 1] = out.g;
        rgba[p * 4 + 2] = out.b;
    }
}

DockSnowSource::DockSnowSource(const SpriteSource& winter,
                               const std::vector<std::pair<std::uint32_t, std::uint32_t>>& docks, std::uint32_t zoom)
    : m_winter(winter), m_zoom(zoom) {
    for (const auto& [first, n] : docks) {
        for (std::uint64_t i = first; i < std::uint64_t{first} + n && i < winter.count(); ++i) {
            m_docks.push_back(static_cast<std::uint32_t>(i));
        }
    }
    m_cached.resize(m_docks.size());
    m_cache_state.assign(m_docks.size(), 0);
}

void DockSnowSource::size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const {
    width = 0;
    height = 0;
    if (i < count()) {
        m_winter.size(m_docks[i / kDockVariants], width, height);
    }
}

void DockSnowSource::prepare(const std::atomic<bool>* cancel) const {
    for (std::size_t k = 0; k < m_docks.size(); ++k) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            return;
        }
        if (m_cache_state[k] != 0) {
            continue;
        }
        std::vector<std::uint8_t> decoded;
        const bool ok = m_winter.pixels(m_docks[k], decoded);
        m_cached[k] = std::move(decoded);
        m_cache_state[k] = ok ? 1 : 2;
    }
}

bool DockSnowSource::pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const {
    if (i >= count()) {
        return false;
    }
    const std::size_t dock_idx = i / kDockVariants;
    {
        const std::lock_guard lock(m_cache_mutex);
        if (m_cache_state[dock_idx] == 0) {
            std::vector<std::uint8_t> decoded;
            const bool ok = m_winter.pixels(m_docks[dock_idx], decoded);
            m_cached[dock_idx] = std::move(decoded);
            m_cache_state[dock_idx] = ok ? 1 : 2;
        }
        if (m_cache_state[dock_idx] != 1) {
            return false;
        }
        rgba = m_cached[dock_idx];
    }
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    size(i, width, height);
    // Variant (a, b): the dock a tiles along the map's one axis and b along the other from the
    // pattern's origin, a step along an axis being half a tile across and down on the screen.
    const auto a = static_cast<std::int64_t>(i % kDockVariants % kDockPeriod);
    const auto b = static_cast<std::int64_t>(i % kDockVariants / kDockPeriod);
    const std::int64_t half = std::int64_t{32} >> std::min(m_zoom, 2U);
    const std::int64_t ox = (a - b) * half;  // the world pixel of the sprite's corner, in the pattern
    const std::int64_t oy = (a + b) * half / 2;
    // The snow lies on the dock's top, the tile's diamond from the sprite's top row down, seams and
    // all; its dark sides share the colours of slate and stay bare.
    const auto opaque_row = [&](std::uint32_t y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            if (rgba[(std::size_t{y} * width + x) * 4 + 3] != 0) {
                return true;
            }
        }
        return false;
    };
    std::uint32_t top = 0;
    while (top < height && !opaque_row(top)) {
        ++top;
    }
    const float half_w = static_cast<float>(width) / 2.0F;  // a dock is one tile wide
    const float half_h = half_w / 2.0F;
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t p = (std::size_t{y} * width + x) * 4;
            const float dx = std::fabs(static_cast<float>(x) + 0.5F - half_w) / half_w;
            const float dy = std::fabs(static_cast<float>(y) + 0.5F - static_cast<float>(top) - half_h) / half_h;
            if (rgba[p + 3] == 0 || dx + dy > 1.0F) {
                continue;
            }
            const float thick = snow_patch(ox + x, oy + y, m_zoom);
            const assets::Rgba c{rgba[p], rgba[p + 1], rgba[p + 2], 255};
            const assets::Rgba out = mix_rgb(c, to_rgba(snow(Hsv{0.0F, 0.0F, to_hsv(c).v}), 255), 0.9F * thick);
            rgba[p] = out.r;
            rgba[p + 1] = out.g;
            rgba[p + 2] = out.b;
        }
    }
    return true;
}

DockSnowTable DockSnowSource::table(std::uint32_t base) const {
    DockSnowTable out;
    out.tile_width = std::int32_t{64} >> std::min(m_zoom, 2U);
    for (std::size_t k = 0; k < m_docks.size(); ++k) {
        out.first.emplace(m_docks[k], base + static_cast<std::uint32_t>(k) * kDockVariants);
    }
    return out;
}

SouthWinterSource::SouthWinterSource(const SpriteSource& summer, std::vector<bool> nature,
                                     std::span<const assets::Rgba> palette)
    : m_summer(summer), m_nature(std::move(nature)) {
    if (!palette.empty()) {
        m_cold.assign(1024, ColdEntry{});
        for (const assets::Rgba& raw : palette) {
            const assets::Rgba c{raw.r, raw.g, raw.b, 255};
            const std::uint32_t key = std::uint32_t{c.r} << 16U | std::uint32_t{c.g} << 8U | c.b;
            std::size_t slot = colour_hash(key);
            while (m_cold[slot].key != kEmptyKey && m_cold[slot].key != key) {
                slot = (slot + 1) & (m_cold.size() - 1);
            }
            if (m_cold[slot].key == key) {
                continue;
            }
            m_cold[slot] = ColdEntry{key, to_rgba(cold_water(to_hsv(c), 1.0F), 255)};
        }
    }
}

bool SouthWinterSource::pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const {
    if (!m_summer.pixels(i, rgba)) {
        return false;
    }
    if (i < m_nature.size() && m_nature[i]) {  // the water as cold as the sea around (greens keep theirs)
        for (std::size_t p = 0; p * 4 + 3 < rgba.size(); ++p) {
            if (rgba[p * 4 + 3] == 0) {
                continue;
            }
            assets::Rgba c{rgba[p * 4], rgba[p * 4 + 1], rgba[p * 4 + 2], 255};
            if (!m_cold.empty()) {
                const std::uint32_t key = std::uint32_t{c.r} << 16U | std::uint32_t{c.g} << 8U | c.b;
                bool found = false;
                for (std::size_t slot = colour_hash(key); m_cold[slot].key != kEmptyKey;
                     slot = (slot + 1) & (m_cold.size() - 1)) {
                    if (m_cold[slot].key == key) {
                        c = m_cold[slot].cold;
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    c = to_rgba(cold_water(to_hsv(c), 1.0F), 255);
                }
            } else {
                c = to_rgba(cold_water(to_hsv(c), 1.0F), 255);
            }
            rgba[p * 4] = c.r;
            rgba[p * 4 + 1] = c.g;
            rgba[p * 4 + 2] = c.b;
        }
    }
    return true;
}

std::unique_ptr<SeasonSource> dry_season_source(const SpriteSource& summer, std::vector<bool> nature,
                                                const std::vector<bool>& ground, std::vector<bool> forest,
                                                std::vector<bool> fields, std::span<const assets::Rgba> palette) {
    auto source = std::make_unique<SeasonSource>(summer, Season::Autumn, std::move(nature), ground, std::move(forest),
                                                 0U, std::vector<bool>{}, std::vector<bool>{},
                                                 std::vector<std::uint8_t>{}, std::vector<BuildingPicture>{}, palette);
    source->m_dry = true;
    source->m_fields = std::move(fields);
    for (SeasonSource::ColourEntry& e : source->m_colours) {
        if (e.key != kEmptyKey) {
            e.seasonal =
                dry_colour(assets::Rgba{static_cast<std::uint8_t>(e.key >> 16U), static_cast<std::uint8_t>(e.key >> 8U),
                                        static_cast<std::uint8_t>(e.key), 255});
        }
    }
    return source;
}

ChangedSource::ChangedSource(const SpriteSource& source, const SpriteSource& other, const std::vector<bool>& candidates,
                             const std::atomic<bool>* cancel)
    : m_source(source), m_changed(source.count(), false) {
    const std::uint32_t limit = static_cast<std::uint32_t>(std::min(m_changed.size(), candidates.size()));
    std::vector<std::uint32_t> todo;
    for (std::uint32_t i = 0; i < limit; ++i) {
        if (candidates[i]) {
            todo.push_back(i);
        }
    }
    if (todo.empty()) {
        return;
    }
    std::vector<std::uint8_t> changed(todo.size(), 0);
    const std::size_t workers =
        std::min<std::size_t>(std::clamp(std::thread::hardware_concurrency(), 1U, 8U), todo.size());
    std::atomic<std::size_t> next{0};
    sim::run_parallel(workers, [&] {
        std::vector<std::uint8_t> a;
        std::vector<std::uint8_t> b;
        for (std::size_t k = next++; k < todo.size(); k = next++) {
            if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
                return;
            }
            const std::uint32_t i = todo[k];
            if (source.pixels(i, a) && other.pixels(i, b) && a != b) {
                changed[k] = 1;
            }
        }
    });
    for (std::size_t k = 0; k < todo.size(); ++k) {
        m_changed[todo[k]] = changed[k] != 0;
    }
}

void ChangedSource::size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const {
    width = height = 0;
    if (i < m_changed.size() && m_changed[i]) {
        m_source.size(i, width, height);
    }
}

void dock_snow_commands(std::span<DrawCommand> map, const DockSnowTable& table) {
    if (table.first.empty()) {
        return;
    }
    const std::int64_t tw = table.tile_width;
    const std::int64_t th = tw / 2;
    const auto floor_div = [](std::int64_t a, std::int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
    const auto wrap = [](std::int64_t c) {
        constexpr auto kPeriod = static_cast<std::int64_t>(kDockPeriod);
        return ((c % kPeriod) + kPeriod) % kPeriod;
    };
    for (DrawCommand& c : map) {
        if (c.overlay()) {
            continue;
        }
        const auto it = table.first.find(c.sprite);
        if (it == table.first.end()) {
            continue;
        }
        // The dock's place along the map's axes, exact: neighbours differ by whole steps.
        const std::int64_t u = floor_div(std::int64_t{c.x} * th + std::int64_t{c.y} * tw, tw * th);
        const std::int64_t v = floor_div(std::int64_t{c.y} * tw - std::int64_t{c.x} * th, tw * th);
        c.sprite = it->second + static_cast<std::uint32_t>(wrap(u) + wrap(v) * kDockPeriod);
    }
}

}  // namespace o1602::render
