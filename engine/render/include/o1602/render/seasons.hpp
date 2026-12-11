// SPDX-License-Identifier: GPL-3.0-or-later
//
// Seasons over the map (Open1602, off by default; DisplaySettings::seasons): the greens of the
// terrain sheet fresher in spring, brown and orange in autumn and under snow in winter, the water
// grey in winter; summer is the original's look. Taken from the game time alone, so every player
// of a multiplayer game sees the same season and nothing in the simulation changes. A zoom level's
// atlas is made in the colours of one season (GraphicsOptions::season) with the same layout as in
// summer; at the change of season the next one is made in the background and takes its place.
#pragma once

#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/palette.hpp"
#include "o1602/render/sprite_source.hpp"

namespace o1602::render {

enum class Season : std::uint8_t { Spring, Summer, Autumn, Winter };

/// Game time of one season; a game starts in spring.
inline constexpr std::uint64_t kSeasonLengthMs = 30ULL * 60 * 1000;

[[nodiscard]] Season season_at(std::uint64_t game_time_ms) noexcept;

/// A colour of the original's summer in `season`: greens and blues change, everything else stays
/// (roofs, walls, roads, rock and sand keep their colours).
[[nodiscard]] assets::Rgba season_colour(assets::Rgba colour, Season season) noexcept;

/// The sprites of the buildings `pick` takes, in ranges (first sprite, count); a sprite that any
/// other building has as well is left out (a building on a field's sprite is no field).
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> building_sprite_ranges(
    const assets::BuildingTable& buildings, const std::function<bool(const assets::BuildingType&)>& pick);

/// The sprites of the terrain sheet that are nature, in ranges (first sprite, count): ground,
/// forest, fields, slopes, rivers, the coast and the sea. Snow covers them wholly; on the others
/// (buildings, roads, walls) only patches of the ground's own grass colours change.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> nature_sprites(
    const assets::BuildingTable& buildings);

/// The forest's sprites, in ranges like nature_sprites: in winter their branches show through.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> forest_sprites(
    const assets::BuildingTable& buildings);

/// The plain ground's sprites (meadows), in ranges like nature_sprites: their greens are the
/// grass colours that change on buildings and roads as well.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> ground_sprites(
    const assets::BuildingTable& buildings);

/// The sprites of a source in the colours of a season; `nature` marks the nature sprites
/// (nature_sprites), `ground` the plain ground's (ground_sprites) and `forest` the forest's
/// (forest_sprites), one flag per sprite
/// (missing ones count as none). Reads the ground's sprites once, for their grass colours.
class SeasonSource final : public SpriteSource {
public:
    SeasonSource(const SpriteSource& source, Season season, std::vector<bool> nature,
                 const std::vector<bool>& ground = {}, std::vector<bool> forest = {});
    [[nodiscard]] std::uint32_t count() const override { return m_source.count(); }
    void size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const override {
        m_source.size(i, width, height);
    }
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override;

private:
    static std::uint32_t rgb_key(assets::Rgba c) noexcept;

    const SpriteSource& m_source;
    Season m_season;
    std::vector<bool> m_nature;
    std::vector<bool> m_forest;
    std::vector<std::uint32_t> m_grass;       ///< the ground's grass colours (rgb_key), sorted
    std::vector<std::uint32_t> m_dark_grass;  ///< its dark greens (rgb_key), sorted
};

}  // namespace o1602::render
