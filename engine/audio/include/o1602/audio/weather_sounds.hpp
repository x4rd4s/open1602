// SPDX-License-Identifier: GPL-3.0-or-later
//
// The sounds of the weather (Open1602; the original has none): rain made from noise in code, and
// thunder from a recording compiled into the game (data/sounds/thunder.ogg).
#pragma once

#include <cstdint>

#include "annokit/audio/wav.hpp"

namespace o1602::audio {

/// Sample rate of the weather's sounds; the mixer converts them.
inline constexpr std::uint32_t kWeatherRate = 22050;

/// Rain on roofs and leaves: a few seconds of noise with drops pattering in it, played in a loop
/// (its end runs into its start without a click).
[[nodiscard]] annokit::audio::Pcm rain_loop();

/// One thunderclap from the recording, a little deeper for odd `variant`s: a `near` one with its
/// clap, a far one only the dull rumble. Empty if the recording cannot be decoded.
[[nodiscard]] annokit::audio::Pcm thunder(std::uint32_t variant, bool near);

}  // namespace o1602::audio
