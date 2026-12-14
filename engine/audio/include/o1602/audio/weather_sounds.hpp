// SPDX-License-Identifier: GPL-3.0-or-later
//
// The sounds of the weather (Open1602; the original has none): rain and thunder, made from noise
// in code rather than taken from files, so the game needs no new sound files for them.
#pragma once

#include <cstdint>

#include "annokit/audio/wav.hpp"

namespace o1602::audio {

/// Sample rate of the weather's sounds; the mixer converts them.
inline constexpr std::uint32_t kWeatherRate = 22050;

/// Rain on roofs and leaves: a few seconds of noise with drops pattering in it, played in a loop
/// (its end runs into its start without a click).
[[nodiscard]] annokit::audio::Pcm rain_loop();

/// One thunderclap, different for each `variant`: a rumble that rolls a few times and dies away;
/// a `near` one is brighter, a far one duller. No crack in front: a short burst sounds like a click.
[[nodiscard]] annokit::audio::Pcm thunder(std::uint32_t variant, bool near);

}  // namespace o1602::audio
