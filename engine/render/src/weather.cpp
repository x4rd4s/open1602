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
constexpr std::uint64_t kStrikeSlotMs = 6000;    ///< at most one strike in each slot of game time
constexpr float kStrikeChance = 0.5F;
constexpr std::int32_t kAreaPerDrop = 1800;   ///< screen pixels per rain drop in the hardest shower
constexpr std::int32_t kAreaPerFlake = 1000;  ///< the same for snow flakes
/// Screen pixels above the screen where drops come in, more than the longest streak. The same at
/// every zoom: the drops wrap around by it, so they would jump if it changed.
constexpr float kDropMargin = 80.0F;
constexpr double kFallWrap = 3600.0;  ///< the fall starts again before floats grow coarse

/// The strength of spell `spell`, 0 (dry) or a shower's, 0.4 .. 1.
float spell_strength(std::uint64_t spell, const Rainfall& rainfall) noexcept {
    const auto seed = static_cast<std::uint32_t>(spell * 2654435761ULL);
    return unit(seed) < rainfall.chance ? 0.4F + 0.6F * unit(seed ^ 0x9e3779b9U) : 0.0F;
}

}  // namespace

float precipitation(std::uint64_t game_time_ms, const Rainfall& rainfall) noexcept {
    const std::uint64_t spell = game_time_ms / kWeatherSpellMs;
    const std::uint64_t into = game_time_ms % kWeatherSpellMs;
    const float strength = spell_strength(spell, rainfall);
    // Fades in at the start of a spell and out at its end, so neighbouring showers join smoothly.
    const float in = std::min(1.0F, static_cast<float>(into) / static_cast<float>(kFadeMs));
    const float out = std::min(1.0F, static_cast<float>(kWeatherSpellMs - into) / static_cast<float>(kFadeMs));
    const float before = spell > 0 ? spell_strength(spell - 1, rainfall) : 0.0F;
    const float after = spell_strength(spell + 1, rainfall);
    const float now = strength * std::min(in, out);
    const float carried_in = (1.0F - in) * std::min(strength, before);
    const float carried_out = (1.0F - out) * std::min(strength, after);
    return std::clamp(now + carried_in + carried_out, 0.0F, 1.0F);
}

bool thunderstorm(std::uint64_t game_ms, const Rainfall& rainfall) noexcept {
    return spell_strength(game_ms / kWeatherSpellMs, rainfall) >= rainfall.storm;
}

std::optional<Lightning> lightning(std::uint64_t from, std::uint64_t to, bool storm,
                                   const Rainfall& rainfall) noexcept {
    if (to <= from) {
        return std::nullopt;
    }
    // After a long jump (a game loaded) only the last minute counts.
    from = std::max(from, to > 60000 ? to - 60000 : 0);
    std::optional<Lightning> last;
    for (std::uint64_t slot = from / kStrikeSlotMs; slot <= to / kStrikeSlotMs; ++slot) {
        const auto seed = static_cast<std::uint32_t>(slot * 2246822519ULL) ^ 0x51ed27U;
        if (unit(seed) >= kStrikeChance) {
            continue;
        }
        const std::uint64_t at = slot * kStrikeSlotMs + static_cast<std::uint64_t>(unit(seed ^ 0x3c6ef372U) *
                                                                                   static_cast<float>(kStrikeSlotMs));
        if (at <= from || at > to) {
            continue;
        }
        // Only in the heart of a storm, not while it sets in or stops.
        const bool stormy = storm || thunderstorm(at, rainfall);
        if (!stormy || (!storm && precipitation(at, rainfall) < 0.6F)) {
            continue;
        }
        last = Lightning{at, unit(seed ^ 0x9b05688cU)};
    }
    return last;
}

float lightning_flash(std::uint64_t since_ms, float distance) noexcept {
    const float strength = 1.0F - 0.6F * std::clamp(distance, 0.0F, 1.0F);
    if (since_ms < 70) {
        return strength;  // the first flicker
    }
    if (since_ms < 130) {
        return 0.15F * strength;
    }
    if (since_ms < 450) {  // the second, dying away
        return 0.8F * strength * (1.0F - static_cast<float>(since_ms - 130) / 320.0F);
    }
    return 0.0F;
}

float drop_scale(double magnification, double start) noexcept {
    if (!(magnification > 0.0) || !(start > 0.0)) {
        return 1.0F;
    }
    // 1.3 = 2^0.38: the drops grow by the map's zoom to the power 0.38.
    const double zoom = std::pow(magnification / start, 0.38);
    return static_cast<float>(std::clamp(start * zoom, 0.5, 4.0 * start));
}

void DropMotion::advance(double map_x, double map_y, double magnification, float scale,
                         std::uint64_t delta_ms) noexcept {
    // Exact: the magnification stays the very same number while the map only scrolls.
    if (magnification == m_magnification) {
        scroll_x += map_x - m_map_x;
        scroll_y += map_y - m_map_y;
    }
    m_map_x = map_x;
    m_map_y = map_y;
    m_magnification = magnification;
    fallen = std::fmod(fallen + static_cast<double>(scale) * static_cast<double>(delta_ms) / 1000.0, kFallWrap);
}

void falling_drops(float strength, bool snow, std::uint64_t ms, const DropView& view, std::vector<ScreenDrop>& out) {
    out.clear();
    if (strength <= 0.0F || view.width <= 0 || view.height <= 0 || !(view.scale > 0.0F)) {
        return;
    }
    // Larger drops, fewer of them: the shower covers the screen alike at every size.
    const float area = static_cast<float>(snow ? kAreaPerFlake : kAreaPerDrop) * view.scale * view.scale;
    const auto count = static_cast<std::size_t>(static_cast<float>(view.width) * static_cast<float>(view.height) /
                                                area * std::min(strength, 2.0F));
    out.reserve(count);
    const float w = static_cast<float>(view.width);
    const float h = static_cast<float>(view.height);
    const float t = static_cast<float>(ms % 3600000ULL) / 1000.0F;  // seconds, wrapped before floats grow coarse
    // Per layer, far to near: size and speed, colour, and how much it moves with the map.
    constexpr float kDepth[3] = {0.6F, 0.8F, 1.0F};
    constexpr float kAlpha[3] = {0.45F, 0.7F, 1.0F};
    constexpr float kParallax[3] = {1.0F, 1.1F, 1.2F};
    const auto wrap = [](float v, float span) {
        const float r = std::fmod(v, span);
        return r < 0.0F ? r + span : r;
    };
    for (std::size_t i = 0; i < count; ++i) {
        const auto seed = static_cast<std::uint32_t>(i);
        const std::size_t layer = i % 3;
        const float depth = kDepth[layer];
        // Each drop falls at its own speed from its own place, slanted by the wind, and comes in
        // again at the top when it has left the screen.
        const float speed =
            depth * (snow ? 40.0F + 40.0F * unit(seed ^ 0x1234U) : 700.0F + 400.0F * unit(seed ^ 0x1234U));
        const float wind = snow ? 15.0F * depth : 0.18F * speed;
        const float span = h + kDropMargin;
        const float y =
            wrap(unit(seed) * span + speed * view.fallen + kParallax[layer] * view.scroll_y, span) - kDropMargin;
        float x = wrap(unit(seed ^ 0xabcdU) * w + wind * view.fallen + kParallax[layer] * view.scroll_x, w);
        if (snow) {
            x += 6.0F * depth * view.scale *
                 std::sin(t * 1.5F + 6.2832F * unit(seed ^ 0x55aaU));  // flakes drift to and fro
        }
        const float length =
            depth * view.scale * (snow ? (unit(seed ^ 0x77U) < 0.3F ? 2.0F : 3.0F) : 10.0F + 8.0F * unit(seed ^ 0x77U));
        out.push_back(ScreenDrop{x, y, snow ? length : length * wind / speed, length, kAlpha[layer]});
    }
}

float approach(float current, float target, float rate, std::uint64_t delta_ms) noexcept {
    const float step = rate * static_cast<float>(std::min<std::uint64_t>(delta_ms, 1000)) / 1000.0F;
    return current < target ? std::min(target, current + step) : std::max(target, current - step);
}

float rain_heard(float shown, bool on_screen, bool paused) noexcept {
    return on_screen && !paused ? std::clamp(shown, 0.0F, 1.0F) : 0.0F;
}

}  // namespace o1602::render
