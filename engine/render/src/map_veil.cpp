// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/map_veil.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

#include "o1602/sim/ship.hpp"

namespace o1602::render {

void MapVeil::set(const sim::Vision* vision, sim::PlayerId player) {
    m_vision = vision;
    m_player = player;
    m_known.clear();
    m_started = false;
    m_waves.clear();
    m_wave_of.clear();
}

bool MapVeil::active(const sim::World& world) const noexcept {
    return m_vision != nullptr && m_vision->tracks(m_player) && world.width() > 0;
}

void MapVeil::update(const sim::World& world, std::uint64_t now_ms) {
    m_now_ms = now_ms;
    if (!active(world)) {
        return;
    }
    std::erase_if(m_waves, [&](const Wave& w) { return now_ms >= w.start_ms + kWaveMs + kFadeMs; });
    const std::size_t n = world.islands().size();
    m_known.resize(n, false);
    for (std::size_t i = 0; i < n; ++i) {
        const sim::WorldIsland& isl = world.islands()[i];
        if (m_known[i] || !m_vision->knows(m_player, static_cast<std::uint16_t>(i))) {
            continue;
        }
        m_known[i] = true;
        if (!m_started) {
            continue;  // known when the game was shown: no wave
        }
        // The wave starts at the player's ship nearest to the island, else at its middle.
        Wave w;
        w.island = static_cast<std::uint16_t>(i);
        w.start_ms = now_ms;
        const double cx = isl.x + isl.map.width() / 2.0;
        const double cy = isl.y + isl.map.height() / 2.0;
        w.origin_x = cx;
        w.origin_y = cy;
        double best = std::numeric_limits<double>::max();
        for (const sim::Ship& ship : world.ships()) {
            if (ship.owner != m_player || ship.sinking) {
                continue;
            }
            const double d = std::hypot(ship.x - cx, ship.y - cy);
            if (d < best) {
                best = d;
                w.origin_x = ship.x;
                w.origin_y = ship.y;
            }
        }
        for (const double x : {static_cast<double>(isl.x), static_cast<double>(isl.x + isl.map.width())}) {
            for (const double y : {static_cast<double>(isl.y), static_cast<double>(isl.y + isl.map.height())}) {
                w.reach = std::max(w.reach, std::hypot(x - w.origin_x, y - w.origin_y));
            }
        }
        m_waves.push_back(w);
    }
    m_started = true;
    // Each island's wave, found at once for every tile drawn.
    m_wave_of.assign(n, 0);
    for (std::size_t k = 0; k < m_waves.size(); ++k) {
        if (m_waves[k].island < n && m_wave_of[m_waves[k].island] == 0) {
            m_wave_of[m_waves[k].island] = static_cast<std::uint32_t>(k + 1);
        }
    }
}

std::uint8_t MapVeil::wave(std::uint16_t island, std::uint32_t x, std::uint32_t y) const {
    if (island < m_wave_of.size() && m_wave_of[island] != 0) {
        const Wave& w = m_waves[m_wave_of[island] - 1];
        const double d = std::hypot(x + 0.5 - w.origin_x, y + 0.5 - w.origin_y);
        const double delay = std::clamp(d / w.reach, 0.0, 1.0) * kWaveMs;
        const double t = (static_cast<double>(m_now_ms - w.start_ms) - delay) / kFadeMs;
        return static_cast<std::uint8_t>(std::lround(std::clamp(t, 0.0, 1.0) * 255.0));
    }
    return 255;
}

bool MapVeil::explored(const sim::World& world, std::uint32_t x, std::uint32_t y) const {
    return !active(world) || m_vision->explored(world, m_player, x, y);
}

bool MapVeil::visible(const sim::World& world, std::uint32_t x, std::uint32_t y) const {
    return !active(world) || m_vision->visible(world, m_player, x, y);
}

std::uint8_t MapVeil::brightness(const sim::World& world, std::uint32_t x, std::uint32_t y) const {
    if (!active(world) || !world.contains(x, y)) {
        return 255;
    }
    constexpr std::array<std::uint8_t, 3> kLevel{0, kFog, 255};
    const int own = m_vision->sight(world, m_player, x, y);
    std::uint8_t b = kLevel[static_cast<std::size_t>(own)];
    if (own > 0 && !m_waves.empty()) {
        if (const std::uint16_t island = m_vision->shore_island(world, x, y);
            island != sim::World::kSea && !m_vision->sighted(m_player, x, y)) {
            b = std::min(b, std::max(wave(island, x, y), kWaveDark));
        }
    }
    return b;
}

}  // namespace o1602::render
