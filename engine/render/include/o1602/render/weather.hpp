// SPDX-License-Identifier: GPL-3.0-or-later
//
// Rain and snow over the map (Open1602, off by default; DisplaySettings::precipitation): showers
// come and go with the game time alone, so every player of a multiplayer game sees the same
// weather and nothing in the simulation changes. Snow falls in winter when the seasons are on.
#pragma once

#include <cstdint>
#include <vector>

namespace o1602::render {

/// Game time of one weather spell: each spell is dry or brings a shower.
inline constexpr std::uint64_t kWeatherSpellMs = 4ULL * 60 * 1000;

/// How hard it rains or snows at `game_time_ms`, 0 (dry) to 1; a shower sets in and stops over
/// a few seconds of game time.
[[nodiscard]] float precipitation(std::uint64_t game_time_ms) noexcept;

/// A drop or flake on the screen: a short line from (x, y) to (x + dx, y + dy), in screen pixels.
struct ScreenDrop {
    float x = 0.0F;
    float y = 0.0F;
    float dx = 0.0F;
    float dy = 0.0F;
};

/// The drops (or flakes, `snow`) of a shower of `strength` (precipitation) over a screen of
/// `width` x `height` at `real_ms` (the real time, so they keep falling while the game is paused
/// or fast), replacing `out`. Their number grows with the screen's area and the strength.
void falling_drops(float strength, bool snow, std::uint64_t real_ms, std::int32_t width, std::int32_t height,
                   std::vector<ScreenDrop>& out);

}  // namespace o1602::render
