// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/weather.hpp"

#include <algorithm>
#include <cmath>

namespace o1602::render {

namespace {

/// A well-mixed 32-bit number from `x` (lowbias32).
std::uint32_t hash(std::uint32_t x) noexcept {
    x ^= x >> 16U;
    x *= 0x7feb352dU;
    x ^= x >> 15U;
    x *= 0x846ca68bU;
    x ^= x >> 16U;
    return x;
}

/// 0 .. 1 from `x`.
float unit(std::uint32_t x) noexcept {
    return static_cast<float>(hash(x) >> 8U) / static_cast<float>(1U << 24U);
}

constexpr std::uint64_t kFadeMs = 20ULL * 1000;  ///< a shower sets in and stops over this much game time
constexpr float kShowerChance = 0.3F;
constexpr std::int32_t kAreaPerDrop = 1800;   ///< screen pixels per rain drop in the hardest shower
constexpr std::int32_t kAreaPerFlake = 1000;  ///< the same for snow flakes

/// The strength of spell `spell`, 0 (dry) or a shower's, 0.4 .. 1.
float spell_strength(std::uint64_t spell) noexcept {
    const auto seed = static_cast<std::uint32_t>(spell * 2654435761ULL);
    return unit(seed) < kShowerChance ? 0.4F + 0.6F * unit(seed ^ 0x9e3779b9U) : 0.0F;
}

}  // namespace

float precipitation(std::uint64_t game_time_ms) noexcept {
    const std::uint64_t spell = game_time_ms / kWeatherSpellMs;
    const std::uint64_t into = game_time_ms % kWeatherSpellMs;
    const float strength = spell_strength(spell);
    // Fades in at the start of a spell and out at its end, so neighbouring showers join smoothly.
    const float in = std::min(1.0F, static_cast<float>(into) / static_cast<float>(kFadeMs));
    const float out = std::min(1.0F, static_cast<float>(kWeatherSpellMs - into) / static_cast<float>(kFadeMs));
    const float before = spell > 0 ? spell_strength(spell - 1) : 0.0F;
    const float after = spell_strength(spell + 1);
    const float now = strength * std::min(in, out);
    const float carried_in = (1.0F - in) * std::min(strength, before);
    const float carried_out = (1.0F - out) * std::min(strength, after);
    return std::clamp(now + carried_in + carried_out, 0.0F, 1.0F);
}

void falling_drops(float strength, bool snow, std::uint64_t real_ms, std::int32_t width, std::int32_t height,
                   std::vector<ScreenDrop>& out) {
    out.clear();
    if (strength <= 0.0F || width <= 0 || height <= 0) {
        return;
    }
    const auto count =
        static_cast<std::size_t>(static_cast<float>(width) * static_cast<float>(height) /
                                 static_cast<float>(snow ? kAreaPerFlake : kAreaPerDrop) * std::min(strength, 1.0F));
    out.reserve(count);
    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);
    const float t = static_cast<float>(real_ms % 3600000ULL) / 1000.0F;  // seconds, wrapped before floats grow coarse
    for (std::size_t i = 0; i < count; ++i) {
        const auto seed = static_cast<std::uint32_t>(i);
        // Each drop falls at its own speed from its own place, slanted by the wind, and comes in
        // again at the top when it has left the screen.
        const float speed = snow ? 40.0F + 40.0F * unit(seed ^ 0x1234U) : 700.0F + 400.0F * unit(seed ^ 0x1234U);
        const float wind = snow ? 15.0F : 0.18F * speed;
        const float span = h + 40.0F;
        const float y = std::fmod(unit(seed) * span + speed * t, span) - 20.0F;
        float x = std::fmod(unit(seed ^ 0xabcdU) * w + wind * t, w);
        if (snow) {
            x += 6.0F * std::sin(t * 1.5F + 6.2832F * unit(seed ^ 0x55aaU));  // flakes drift to and fro
        }
        const float length = snow ? (unit(seed ^ 0x77U) < 0.3F ? 2.0F : 3.0F) : 10.0F + 8.0F * unit(seed ^ 0x77U);
        out.push_back(ScreenDrop{x, y, snow ? length : length * wind / speed, length});
    }
}

}  // namespace o1602::render
