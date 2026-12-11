// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/day_light.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numeric>

namespace o1602::render {

namespace {

struct Key {
    std::uint32_t at;  ///< per mille of the day
    assets::Rgba light;
};

// The day starts with the morning; the last key leads back to the first. Night keeps about 45 %
// of red so the map stays playable.
constexpr std::array<Key, 6> kKeys = {{
    {0, {200, 210, 240, 255}},    // morning, bluish
    {80, {255, 255, 255, 255}},   // day
    {500, {255, 255, 255, 255}},  // late afternoon
    {600, {255, 200, 145, 255}},  // evening, orange
    {680, {115, 130, 195, 255}},  // night, dark blue
    {900, {115, 130, 195, 255}},  // before dawn
}};

std::uint8_t mix(std::uint8_t a, std::uint8_t b, std::uint64_t t, std::uint64_t span) noexcept {
    return static_cast<std::uint8_t>((a * (span - t) + b * t) / span);
}

}  // namespace

assets::Rgba day_light(std::uint64_t game_time_ms) noexcept {
    // In parts of a thousandth of a per mille, so the light changes smoothly from frame to frame.
    constexpr std::uint64_t kFine = 1000;
    const std::uint64_t at = (game_time_ms % kDayLengthMs) * 1000 * kFine / kDayLengthMs;
    std::size_t k = kKeys.size() - 1;
    while (std::uint64_t{kKeys[k].at} * kFine > at) {
        --k;
    }
    const Key& from = kKeys[k];
    const Key& to = kKeys[(k + 1) % kKeys.size()];
    const std::uint64_t start = std::uint64_t{from.at} * kFine;
    const std::uint64_t end = (k + 1 < kKeys.size() ? std::uint64_t{to.at} : 1000) * kFine;
    const std::uint64_t t = at - start;
    const std::uint64_t span = end - start;
    return assets::Rgba{mix(from.light.r, to.light.r, t, span), mix(from.light.g, to.light.g, t, span),
                        mix(from.light.b, to.light.b, t, span), 255};
}

std::uint8_t night_glow(std::uint64_t game_time_ms) noexcept {
    // Green falls from 255 by day to the night's, through the evening's, so the windows are half lit
    // at the orange hour.
    constexpr std::uint32_t kDay = 255;
    constexpr std::uint32_t kNight = 130;
    const std::uint32_t g = std::max<std::uint32_t>(day_light(game_time_ms).g, kNight);
    return static_cast<std::uint8_t>((kDay - g) * 255 / (kDay - kNight));
}

void night_lights(const sim::World& world, const WorldView& view, std::span<const BuildingFigure> figures,
                  sim::PlayerId player, std::vector<NightLight>& out) {
    out.clear();
    const std::int32_t tw = tile_width(view.zoom);
    // The sides of a building that face the viewer (bits as BuildingFigure::trees), by view rotation.
    constexpr std::array<std::uint8_t, 4> kFront{0b0011, 0b1001, 0b1100, 0b0110};
    const std::uint8_t front = kFront[view.rotation & 3U];
    for (const BuildingFigure& f : figures) {
        if (f.role != BuildingFigureRole::Light || f.island >= world.islands().size() ||
            (player != sim::kNoPlayer && !world.islands()[f.island].discovered_by(player)) || (f.trees & front) != 0) {
            continue;  // a tree in front would light up instead of the windows behind it
        }
        const auto [x, y] = text_figure_point(view, f.x, f.y, f.z);
        // A small spot of light per lit window, so a town at night shows its houses one by one.
        out.push_back(NightLight{x, y, tw * (1 + f.size) / 5});
    }
}

void share_light(std::span<NightLight> lights) {
    // Added glows would run together into a bright patch over a town: each glow's share falls
    // with how much its neighbours overlap it (gently, so every house keeps a visible spot).
    std::vector<std::size_t> order(lights.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::ranges::sort(order, {}, [&](std::size_t i) { return lights[i].x; });
    std::int32_t max_radius = 0;
    for (const NightLight& l : lights) {
        max_radius = std::max(max_radius, l.radius);
    }
    std::vector<float> overlap(lights.size(), 0.0F);
    for (std::size_t a = 0; a < order.size(); ++a) {
        const NightLight& p = lights[order[a]];
        for (std::size_t b = a + 1; b < order.size(); ++b) {
            const NightLight& q = lights[order[b]];
            if (q.x - p.x >= p.radius + max_radius) {
                break;  // sorted by x: no later glow reaches p
            }
            const float reach = static_cast<float>(p.radius + q.radius);
            const float d = std::hypot(static_cast<float>(q.x - p.x), static_cast<float>(q.y - p.y));
            if (d < reach) {
                const float shared = 1.0F - d / reach;
                overlap[order[a]] += shared;
                overlap[order[b]] += shared;
            }
        }
    }
    for (std::size_t i = 0; i < lights.size(); ++i) {
        lights[i].weight = 1.0F / std::sqrt(1.0F + overlap[i]);
    }
}

}  // namespace o1602::render
