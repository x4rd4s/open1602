// SPDX-License-Identifier: GPL-3.0-or-later
//
// The soft change from one season to the next (Open1602): over the first minutes of a season the
// map still shows the last one's pictures where they have not turned yet. The trees turn one after
// the other in autumn, the snow comes and melts in patches, the rest changes evenly. How far a
// place is follows from the game time and the place alone, so every player of a multiplayer game
// sees the same, at every zoom level and in every rotation.
#pragma once

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "o1602/render/island_renderer.hpp"
#include "o1602/render/seasons.hpp"
#include "o1602/render/sprite_atlas.hpp"
#include "o1602/render/world_renderer.hpp"

namespace o1602::render {

/// Game time a season takes to replace the last one, from its beginning on: its first month.
inline constexpr std::uint64_t kSeasonChangeMs = kSeasonLengthMs / 3;

/// How far the season of `game_time_ms` has replaced the last one, 0 .. 1. A game starts in full spring.
[[nodiscard]] float season_progress(std::uint64_t game_time_ms) noexcept;

/// The season before `season`.
[[nodiscard]] constexpr Season season_before(Season season) noexcept {
    return static_cast<Season>((static_cast<unsigned>(season) + 3U) % 4U);
}

/// How a sprite changes with the season.
enum class SeasonTurn : std::uint8_t {
    Even,     ///< everywhere at the same time
    Patches,  ///< in patches over the land (snow)
    Sea,      ///< as Patches, so that the coast has no edge; all at once where nothing is blended
    Yellow,   ///< the trees that turn in autumn, one after the other, in this order of their tones
    Golden,
    Red,
    Brown,
};

/// How each of the terrain sheet's `count` sprites changes into `to`.
[[nodiscard]] std::vector<SeasonTurn> season_turns(Season to, std::uint32_t count,
                                                   std::span<const std::pair<std::uint32_t, std::uint32_t>> sea,
                                                   std::span<const std::uint8_t> autumn_tones);

/// The share (0 .. 1) of the new season in a sprite at world tile (x, y), `progress` of the way.
[[nodiscard]] float season_share(SeasonTurn turn, float progress, double x, double y) noexcept;

/// The progress into spring at which the last snow at world tile (x, y) is gone (SeasonTurn::Patches), below 1.
[[nodiscard]] float snow_melted_at(double x, double y) noexcept;

/// The last season's pictures in the atlas while the next one replaces it.
struct SeasonFade {
    static constexpr std::uint32_t kNone = 0xFFFFFFFF;
    /// Per atlas sprite: its picture in the last season, kNone where it looks the same.
    std::vector<std::uint32_t> previous;
    std::vector<SeasonTurn> turns;  ///< per atlas sprite that has one

    [[nodiscard]] std::uint32_t previous_of(std::uint32_t sprite) const noexcept {
        return sprite < previous.size() ? previous[sprite] : kNone;
    }
};

/// Lays the last season's pictures over the commands of the map, `progress` of the way: a sprite
/// that has not turned yet is replaced by its last picture, one that is turning gets it on top,
/// partly transparent (DrawCommand::fade). Before dock_snow_commands. `scratch` is reused. Without
/// `blend` each sprite shows the one or the other picture, whichever is nearer:
/// no more to draw than without a change, for SDL's software renderer.
void season_fade_commands(std::vector<DrawCommand>& commands, const SeasonFade& fade, float progress,
                          const SpriteAtlas& atlas, const WorldView& view, std::vector<DrawCommand>& scratch,
                          bool blend = true);

}  // namespace o1602::render
