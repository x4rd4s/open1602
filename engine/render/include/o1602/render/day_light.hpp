// SPDX-License-Identifier: GPL-3.0-or-later
//
// Day and night over the map (Open1602, off by default; DisplaySettings::day_night): the light of
// the hour as a colour the map's pixels are multiplied with. Taken from the game time alone, so
// every player of a multiplayer game sees the same hour and nothing in the simulation changes.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "o1602/assets/palette.hpp"
#include "o1602/render/world_renderer.hpp"

namespace o1602::render {

/// Game time of a whole day; a game starts in the morning.
inline constexpr std::uint64_t kDayLengthMs = 20ULL * 60 * 1000;

/// The light at `game_time_ms`: bluish in the morning, white by day, orange in the evening, dark
/// blue at night, blended smoothly between them. Alpha is always 255.
[[nodiscard]] assets::Rgba day_light(std::uint64_t game_time_ms) noexcept;

/// How strongly the windows shine at `game_time_ms`, 0 (by day) to 255 (at night); they light up
/// in the evening and go out in the morning, with the light.
[[nodiscard]] std::uint8_t night_glow(std::uint64_t game_time_ms) noexcept;

/// A lit window's glow, in world pixels of the view's zoom: its centre and radius, and how much
/// of its full strength it shines with (less where neighbouring glows overlap it).
struct NightLight {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t radius = 0;
    float weight = 1.0F;
};

/// The glows of the lit buildings among `figures` (BuildingFigureRole::Light) on the islands
/// `player` has discovered (all of them for a spectator, kNoPlayer), replacing `out`.
void night_lights(const sim::World& world, const WorldView& view, std::span<const BuildingFigure> figures,
                  sim::PlayerId player, std::vector<NightLight>& out);

/// Sets the weights of `lights`: overlapping glows share their light, so a dense town does not
/// add up to a bright patch, while a lone house shines fully.
void share_light(std::span<NightLight> lights);

}  // namespace o1602::render
