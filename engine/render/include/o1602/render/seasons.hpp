// SPDX-License-Identifier: GPL-3.0-or-later
//
// Seasons over the map (Open1602, off by default; DisplaySettings::seasons): the ground, trees,
// fields and water of the northern islands in fresher green in spring, brown and orange in autumn
// and under snow in winter; summer is the original's look, and the southern islands keep it all
// year. Taken from the game time alone, so every player of a multiplayer game sees the same season
// and nothing in the simulation changes. The coloured copies of those sprites join the atlas
// (GraphicsOptions::season_sprites); a change of season spreads over the map tile by tile.
#pragma once

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/palette.hpp"
#include "o1602/render/sprite_source.hpp"

namespace o1602::render {

enum class Season : std::uint8_t { Spring, Summer, Autumn, Winter };

/// Game time of one season; a game starts in spring.
inline constexpr std::uint64_t kSeasonLengthMs = 30ULL * 60 * 1000;
/// Game time the change to the next season takes, at the end of a season.
inline constexpr std::uint64_t kSeasonChangeMs = 2ULL * 60 * 1000;

/// Where the year stands: the season `from`, and how far (per mille) the change to the next one,
/// `to`, has spread over the map.
struct SeasonTime {
    Season from = Season::Spring;
    Season to = Season::Spring;
    std::uint16_t change = 0;  ///< 0 .. 1000
};

[[nodiscard]] SeasonTime season_at(std::uint64_t game_time_ms) noexcept;

/// A colour of the original's summer in `season`: greens and blues change, everything else stays
/// (houses, roads and rock keep their colours).
[[nodiscard]] assets::Rgba season_colour(assets::Rgba colour, Season season) noexcept;

/// The sprites of the terrain sheet that change with the season (in ranges: first sprite, count):
/// ground, forest, fields, slopes, rivers, the coast and the sea.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> seasonal_sprites(
    const assets::BuildingTable& buildings);

/// The seasonal sprites of a source in three blocks: spring, autumn, winter.
class SeasonSource final : public SpriteSource {
public:
    SeasonSource(const SpriteSource& source, std::vector<std::uint32_t> sprites) noexcept
        : m_source(source), m_sprites(std::move(sprites)) {}
    [[nodiscard]] std::uint32_t count() const override { return static_cast<std::uint32_t>(m_sprites.size()) * 3; }
    void size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const override;
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override;

private:
    const SpriteSource& m_source;
    std::vector<std::uint32_t> m_sprites;  ///< the source's sprites, in the order of the blocks
};

/// Where the seasonal copies lie in the atlas (WorldGraphics::seasons).
struct SeasonSprites {
    static constexpr std::uint32_t kNone = 0xFFFFFFFFU;
    /// Per terrain sprite: its place in the blocks, kNone for one that stays all year.
    std::vector<std::uint32_t> slot;
    std::uint32_t base = 0;   ///< atlas index of the spring block
    std::uint32_t count = 0;  ///< sprites per block

    [[nodiscard]] bool empty() const noexcept { return count == 0; }
    /// The atlas index terrain sprite `sprite` is drawn with in `season`.
    [[nodiscard]] std::uint32_t sprite(std::uint32_t sprite, Season season) const noexcept;
};

/// The season tile (x, y) shows while the year is at `time`: the change reaches the tiles in an
/// order that looks random but stays the same, so it spreads like a thaw or the first frost.
[[nodiscard]] Season tile_season(const SeasonTime& time, std::uint32_t x, std::uint32_t y) noexcept;

}  // namespace o1602::render
