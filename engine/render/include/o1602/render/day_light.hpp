// SPDX-License-Identifier: GPL-3.0-or-later
//
// Day and night over the map (Open1602, off by default; DisplaySettings::day_night): the light of
// the hour as a colour the map's pixels are multiplied with. Taken from the game time alone, so
// every player of a multiplayer game sees the same hour and nothing in the simulation changes.
#pragma once

#include <cstdint>

#include "o1602/assets/palette.hpp"

namespace o1602::render {

/// Game time of a whole day; a game starts in the morning.
inline constexpr std::uint64_t kDayLengthMs = 20ULL * 60 * 1000;

/// The light at `game_time_ms`: bluish in the morning, white by day, orange in the evening, dark
/// blue at night, blended smoothly between them. Alpha is always 255.
[[nodiscard]] assets::Rgba day_light(std::uint64_t game_time_ms) noexcept;

}  // namespace o1602::render
