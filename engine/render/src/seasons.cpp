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

}  // namespace

SeasonTime season_at(std::uint64_t game_time_ms) noexcept {
    const std::uint64_t year = kSeasonLengthMs * 4;
    const std::uint64_t at = game_time_ms % year;
    const auto from = static_cast<std::uint8_t>(at / kSeasonLengthMs);
    const std::uint64_t into = at % kSeasonLengthMs;
    SeasonTime t;
    t.from = static_cast<Season>(from);
    t.to = static_cast<Season>((from + 1) % 4);
    if (into + kSeasonChangeMs > kSeasonLengthMs) {
        t.change = static_cast<std::uint16_t>((into + kSeasonChangeMs - kSeasonLengthMs) * 1000 / kSeasonChangeMs);
    }
    return t;
}

assets::Rgba season_colour(assets::Rgba colour, Season season) noexcept {
    if (season == Season::Summer || colour.a == 0) {
        return colour;
    }
    const Hsv c = to_hsv(colour);
    const float coloured = std::clamp((c.s - 0.1F) / 0.15F, 0.0F, 1.0F);  // greys stay grey
    const float green = band(c.h, 45.0F, 170.0F, 20.0F) * coloured;
    const float blue = band(c.h, 170.0F, 255.0F, 15.0F) * coloured;
    Hsv out = c;
    if (green > 0.0F) {
        Hsv to = c;
        switch (season) {
            case Season::Spring:  // fresher, a little yellower and brighter
                to = Hsv{c.h - (c.h - 90.0F) * 0.4F, c.s * 1.15F, c.v * 1.08F};
                break;
            case Season::Autumn:  // dark leaves red-brown, light ones golden
                to = Hsv{22.0F + 22.0F * c.v, c.s * 1.1F, c.v * 0.95F};
                break;
            case Season::Winter:  // snow, its shading kept a little, cool blue in the shadows
                to = Hsv{210.0F, c.s * 0.12F, mix(c.v, 1.0F, 0.65F) * 0.97F};
                break;
            case Season::Summer:
                break;
        }
        out = mix(c, to, green);
    } else if (blue > 0.0F && season == Season::Winter) {  // cold, grey water
        out = mix(c, Hsv{205.0F, c.s * 0.6F, c.v * 0.92F}, blue);
    }
    return to_rgba(out, colour.a);
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> seasonal_sprites(const assets::BuildingTable& buildings) {
    namespace kind = assets::kind;
    namespace prod = assets::prod;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> out;
    for (const assets::BuildingType& b : buildings.types()) {
        const bool land = b.kind == kind::kForest || b.kind == kind::kGround || b.kind == kind::kRock ||
                          (b.kind >= kind::kSlope && b.kind <= kind::kSlopeSpring);
        const bool water = b.kind == kind::kSea || b.kind == kind::kSurf || b.kind == kind::kSurfCorner ||
                           b.kind == kind::kRiver || b.kind == kind::kRiverCorner || b.kind == kind::kRiverMouth ||
                           (b.kind >= kind::kBeach && b.kind <= kind::kBeachVariant);
        const bool field = b.prod_kind == prod::kRipe || b.prod_kind == prod::kGrowing;
        if (!land && !water && !field) {
            continue;
        }
        std::uint64_t n = assets::building_sprite_count(b);
        if (b.rand_count > 1) {
            n += std::uint64_t{b.rand_add} * (b.rand_count - 1);
        }
        out.emplace_back(b.gfx, static_cast<std::uint32_t>(std::min<std::uint64_t>(n, 0xFFFFFFFFU - b.gfx)));
    }
    return out;
}

void SeasonSource::size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const {
    m_source.size(m_sprites[i % m_sprites.size()], width, height);
}

bool SeasonSource::pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const {
    if (!m_source.pixels(m_sprites[i % m_sprites.size()], rgba)) {
        return false;
    }
    static constexpr Season kBlocks[] = {Season::Spring, Season::Autumn, Season::Winter};
    const Season season = kBlocks[i / m_sprites.size()];
    for (std::size_t p = 0; p + 3 < rgba.size(); p += 4) {
        const assets::Rgba c = season_colour(assets::Rgba{rgba[p], rgba[p + 1], rgba[p + 2], rgba[p + 3]}, season);
        rgba[p] = c.r;
        rgba[p + 1] = c.g;
        rgba[p + 2] = c.b;
    }
    return true;
}

std::uint32_t SeasonSprites::sprite(std::uint32_t sprite, Season season) const noexcept {
    if (season == Season::Summer || sprite >= slot.size() || slot[sprite] == kNone) {
        return sprite;
    }
    const std::uint32_t block = season == Season::Spring ? 0 : season == Season::Autumn ? 1 : 2;
    return base + block * count + slot[sprite];
}

Season tile_season(const SeasonTime& time, std::uint32_t x, std::uint32_t y) noexcept {
    if (time.change == 0) {
        return time.from;
    }
    // A fixed hash of the tile, 0 .. 999.
    std::uint32_t h = x * 73856093U ^ y * 19349663U;
    h ^= h >> 13;
    h *= 0x5bd1e995U;
    h ^= h >> 15;
    return h % 1000 < time.change ? time.to : time.from;
}

}  // namespace o1602::render
