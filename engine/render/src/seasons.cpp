// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/seasons.hpp"

#include <algorithm>
#include <cmath>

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

Season season_at(std::uint64_t game_time_ms) noexcept {
    return static_cast<Season>(game_time_ms / kSeasonLengthMs % 4);
}

assets::Rgba season_colour(assets::Rgba colour, Season season) noexcept {
    if (season == Season::Summer || colour.a == 0) {
        return colour;
    }
    const Hsv c = to_hsv(colour);
    const float coloured = std::clamp((c.s - 0.06F) / 0.12F, 0.0F, 1.0F);  // greys stay grey
    // From yellow-green on: sand (yellow) stays.
    const float green = band(c.h, 62.0F, 170.0F, 14.0F) * coloured;
    const float blue = band(c.h, 170.0F, 255.0F, 15.0F) * coloured;
    Hsv out = c;
    if (green > 0.0F) {
        Hsv to = c;
        switch (season) {
            case Season::Spring:  // fresher, a little yellower and brighter
                to = Hsv{c.h - (c.h - 85.0F) * 0.5F, c.s * 1.2F, c.v * 1.12F};
                break;
            case Season::Autumn:  // dark leaves red-brown, light ones golden
                to = Hsv{22.0F + 22.0F * c.v, c.s * 1.1F, c.v * 0.95F};
                break;
            case Season::Winter:  // snow: bright, its shading kept, so trees keep their shape
                to = Hsv{210.0F, c.s * 0.12F, 0.6F + 0.38F * c.v};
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

bool SeasonSource::pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const {
    if (!m_source.pixels(i, rgba)) {
        return false;
    }
    for (std::size_t p = 0; p + 3 < rgba.size(); p += 4) {
        const assets::Rgba c = season_colour(assets::Rgba{rgba[p], rgba[p + 1], rgba[p + 2], rgba[p + 3]}, m_season);
        rgba[p] = c.r;
        rgba[p + 1] = c.g;
        rgba[p + 2] = c.b;
    }
    return true;
}

}  // namespace o1602::render
