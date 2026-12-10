// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/seasons.hpp"

#include <algorithm>
#include <cmath>

#include "o1602/assets/building_looks.hpp"
#include "o1602/assets/game_data.hpp"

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
    float r = v;
    float g = x;
    float b = m;
    switch (static_cast<int>(h)) {
        case 0:
            r = v, g = x, b = m;
            break;
        case 1:
            r = x, g = v, b = m;
            break;
        case 2:
            r = m, g = v, b = x;
            break;
        case 3:
            r = m, g = x, b = v;
            break;
        case 4:
            r = x, g = m, b = v;
            break;
        default:
            r = v, g = m, b = x;
            break;
    }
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

/// Cold, grey water in winter, by how blue the colour is.
Hsv winter_water(const Hsv& c) noexcept {
    const float coloured = std::clamp((c.s - 0.12F) / 0.15F, 0.0F, 1.0F);
    return mix(c, Hsv{205.0F, c.s * 0.6F, c.v * 0.92F}, band(c.h, 170.0F, 255.0F, 15.0F) * coloured);
}

/// Conifer needles (the bluer greens up to teal) in autumn: darker and less blue, so the conifers
/// stand dark green among the golden leaves instead of bright teal.
assets::Rgba autumn_needles(assets::Rgba colour, const Hsv& c) noexcept {
    const float coloured = std::clamp((c.s - 0.2F) / 0.15F, 0.0F, 1.0F);
    const float needles = band(c.h, 135.0F, 178.0F, 8.0F) * coloured;
    return mix_rgb(colour, to_rgba(Hsv{125.0F, c.s * 0.75F, c.v * 0.8F}, colour.a), needles);
}

}  // namespace

Season season_at(std::uint64_t game_time_ms) noexcept {
    return static_cast<Season>(game_time_ms / kSeasonLengthMs % 4);
}

assets::Rgba season_colour(assets::Rgba colour, Season season) noexcept {
    if (season == Season::Summer || colour.a == 0) {
        return colour;
    }
    const Hsv c = to_hsv(colour);
    const float green = green_weight(c);
    Hsv out = c;
    if (season == Season::Autumn && green <= 0.0F) {
        return autumn_needles(colour, c);
    }
    if (green > 0.0F) {
        Hsv to = c;
        switch (season) {
            case Season::Spring:  // fresher, a little yellower and brighter
                to = Hsv{c.h - (c.h - 85.0F) * 0.5F, c.s * 1.2F, c.v * 1.12F};
                break;
            case Season::Autumn: {  // dark leaves red-brown, light ones golden
                const float leaves = band(c.h, 0.0F, 140.0F, 15.0F);
                to = Hsv{22.0F + 22.0F * c.v, c.s * 1.1F, c.v * 0.95F};
                return mix_rgb(autumn_needles(colour, c), to_rgba(to, colour.a), green * leaves);
            }
            case Season::Winter:
                to = snow(c);
                break;
            case Season::Summer:
                break;
        }
        return mix_rgb(colour, to_rgba(to, colour.a), green);
    }
    if (season == Season::Winter) {
        out = winter_water(c);
    }
    return to_rgba(out, colour.a);
}

namespace {

/// The sprites of the buildings `pick` takes, in ranges (first sprite, count); a sprite that any
/// other building has as well is left out (a building on a field's sprite is no field).
template <typename Pick>
std::vector<std::pair<std::uint32_t, std::uint32_t>> sprite_ranges(const assets::BuildingTable& buildings, Pick pick) {
    std::vector<std::uint8_t> marks;  // per sprite: 1 picked, 2 another building's as well (it wins)
    for (const assets::BuildingType& b : buildings.types()) {
        const std::uint64_t end = std::uint64_t{b.gfx} + assets::building_sprite_count(b);
        if (end > 0x1000000U) {
            continue;  // no real sheet has so many sprites
        }
        if (marks.size() < end) {
            marks.resize(static_cast<std::size_t>(end), 0);
        }
        const std::uint8_t mark = pick(b) ? 1 : 2;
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

}  // namespace

std::vector<std::pair<std::uint32_t, std::uint32_t>> nature_sprites(const assets::BuildingTable& buildings) {
    namespace kind = assets::kind;
    namespace prod = assets::prod;
    return sprite_ranges(buildings, [](const assets::BuildingType& b) {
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
    return sprite_ranges(buildings, [](const assets::BuildingType& b) { return b.kind == assets::kind::kForest; });
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> ground_sprites(const assets::BuildingTable& buildings) {
    return sprite_ranges(buildings, [](const assets::BuildingType& b) { return b.kind == assets::kind::kGround; });
}

namespace {

/// Mean of `weight` over the opaque pixels of each pixel's (2 r + 1)^2 neighbourhood.
std::vector<float> around(const std::vector<float>& weight, const std::vector<std::uint8_t>& rgba, std::uint32_t width,
                          std::uint32_t height, std::uint32_t r) {
    std::vector<float> out(weight.size(), 0.0F);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            float sum = 0.0F;
            int count = 0;
            for (std::uint32_t ny = y > r ? y - r : 0; ny <= std::min(y + r, height - 1); ++ny) {
                for (std::uint32_t nx = x > r ? x - r : 0; nx <= std::min(x + r, width - 1); ++nx) {
                    const std::size_t q = std::size_t{ny} * width + nx;
                    if (rgba[q * 4 + 3] != 0) {
                        sum += weight[q];
                        ++count;
                    }
                }
            }
            out[std::size_t{y} * width + x] = count > 0 ? sum / static_cast<float>(count) : 0.0F;
        }
    }
    return out;
}

}  // namespace

SeasonSource::SeasonSource(const SpriteSource& source, Season season, std::vector<bool> nature,
                           const std::vector<bool>& ground, std::vector<bool> forest)
    : m_source(source), m_season(season), m_nature(std::move(nature)), m_forest(std::move(forest)) {
    std::vector<std::uint8_t> rgba;
    for (std::uint32_t i = 0; i < ground.size() && i < source.count(); ++i) {
        if (!ground[i] || !source.pixels(i, rgba)) {
            continue;
        }
        for (std::size_t p = 0; p + 3 < rgba.size(); p += 4) {
            const assets::Rgba c{rgba[p], rgba[p + 1], rgba[p + 2], 255};
            // Only the clearly coloured greens: slate, green-grey walls and paving share the
            // meadow's greyish ones. Its dark greens (the verges at roads and yards) apart: slate
            // and walls have some of them too, so they change only beside the bright ones.
            const Hsv h = to_hsv(c);
            if (rgba[p + 3] != 0 && h.s > 0.3F && meadow_weight(h) > 0.0F) {
                (h.v > 0.35F ? m_grass : m_dark_grass).push_back(rgb_key(c));
            }
        }
    }
    for (std::vector<std::uint32_t>* colours : {&m_grass, &m_dark_grass}) {
        std::sort(colours->begin(), colours->end());
        colours->erase(std::unique(colours->begin(), colours->end()), colours->end());
    }
}

std::uint32_t SeasonSource::rgb_key(assets::Rgba c) noexcept {
    return std::uint32_t{c.r} << 16U | std::uint32_t{c.g} << 8U | c.b;
}

bool SeasonSource::pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const {
    if (!m_source.pixels(i, rgba)) {
        return false;
    }
    const bool nature = i < m_nature.size() && m_nature[i];
    const bool forest = i < m_forest.size() && m_forest[i];
    if (!nature && m_grass.empty()) {
        return true;  // no grass known: buildings and roads keep their colours
    }
    const auto colour = [&](std::size_t p) { return assets::Rgba{rgba[p * 4], rgba[p * 4 + 1], rgba[p * 4 + 2], 255}; };
    const auto put = [&](std::size_t p, assets::Rgba c) {
        rgba[p * 4] = c.r;
        rgba[p * 4 + 1] = c.g;
        rgba[p * 4 + 2] = c.b;
    };
    if (nature && m_season != Season::Winter) {
        for (std::size_t p = 0; p * 4 + 3 < rgba.size(); ++p) {
            put(p,
                season_colour(assets::Rgba{rgba[p * 4], rgba[p * 4 + 1], rgba[p * 4 + 2], rgba[p * 4 + 3]}, m_season));
        }
        return true;
    }
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    m_source.size(i, width, height);
    const std::size_t n = std::size_t{width} * height;
    if (n * 4 != rgba.size()) {
        return true;  // shortcut: a sprite of another size stays as it is (none known)
    }
    // How much of the season each pixel takes, 0 .. 1. In nature snow lies where the greens are,
    // spread over their 3 x 3 neighbourhood: the dark pixels between the leaves and blades get
    // their share, so a tree or meadow is evenly white, not speckled. On a building or road only
    // the colours of the ground's own grass change, and only in a patch of them: a roof or wall
    // that shares a few of those colours keeps them.
    std::vector<float> seed(n, 0.0F);
    for (std::size_t p = 0; p < n; ++p) {
        if (rgba[p * 4 + 3] != 0) {
            const assets::Rgba c = colour(p);
            seed[p] = nature ? meadow_weight(to_hsv(c))
                             : (std::binary_search(m_grass.begin(), m_grass.end(), rgb_key(c)) ? 1.0F : 0.0F);
        }
    }
    const std::vector<float> near = around(seed, rgba, width, height, nature ? 1U : 2U);
    // On a building the dark greens make a patch with the bright ones (a thin verge is a patch),
    // but change only beside bright ones: slate and walls have dark greens of their own.
    std::vector<float> dark(n, 0.0F);
    std::vector<float> patch;
    if (!nature) {
        std::vector<float> any = seed;
        for (std::size_t p = 0; p < n; ++p) {
            if (rgba[p * 4 + 3] != 0 && seed[p] == 0.0F &&
                std::binary_search(m_dark_grass.begin(), m_dark_grass.end(), rgb_key(colour(p)))) {
                dark[p] = 1.0F;
                any[p] = 1.0F;
            }
        }
        patch = around(any, rgba, width, height, 2U);
    }
    std::vector<float> covered(n, 0.0F);
    for (std::size_t p = 0; p < n; ++p) {
        if (rgba[p * 4 + 3] == 0) {
            continue;
        }
        const Hsv c = to_hsv(colour(p));
        if (nature) {
            // Sand and earth (orange and brown) only where the snow lies thick around them.
            const bool sandy = c.h >= 15.0F && c.h <= 42.0F && c.s > 0.35F;
            const bool spreads = seed[p] > 0.0F || c.v < 0.35F || near[p] >= (sandy ? 0.3F : 0.25F);
            covered[p] = spreads ? std::min(1.0F, 2.0F * std::max(seed[p], near[p])) : 0.0F;
        } else if (seed[p] > 0.0F) {  // the grass, if not a few pixels in a dark roof
            covered[p] = std::min(std::clamp((patch[p] - 0.3F) / 0.2F, 0.0F, 1.0F),
                                  std::clamp((near[p] - 0.1F) / 0.15F, 0.0F, 1.0F));
        } else if (dark[p] > 0.0F) {  // its shade and verges
            covered[p] = std::min(std::clamp((patch[p] - 0.3F) / 0.2F, 0.0F, 1.0F),
                                  std::clamp((near[p] - 0.15F) / 0.15F, 0.0F, 1.0F));
        }
    }
    // A few pixels left in the middle of the change (flowers, leaves) go with their neighbours.
    const std::vector<float> filled = around(covered, rgba, width, height, 1U);
    for (std::size_t p = 0; p < n; ++p) {
        if (rgba[p * 4 + 3] == 0) {
            continue;
        }
        float t = filled[p] >= 0.6F ? std::max(covered[p], filled[p]) : covered[p];
        const assets::Rgba c = colour(p);
        const Hsv h = to_hsv(c);
        if (forest && m_season == Season::Winter) {
            // The dark branches and trunks show through the snow, so a tree is not wholly white.
            t = std::min(t, 0.45F + 0.55F * std::clamp((h.v - 0.2F) / 0.25F, 0.0F, 1.0F));
        }
        if (m_season != Season::Winter) {  // a building's grass in the colours of the season
            put(p, mix_rgb(c, season_colour(c, m_season), t));
        } else {
            put(p, mix_rgb(nature ? to_rgba(winter_water(h), 255) : c, to_rgba(snow(h), 255), t));
        }
    }
    return true;
}

}  // namespace o1602::render
