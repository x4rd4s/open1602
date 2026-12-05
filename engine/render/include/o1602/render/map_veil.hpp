// SPDX-License-Identifier: GPL-3.0-or-later
//
// Open1602: the darkness over the map that the local player has not explored (Rules::map_visibility,
// sim::Vision). An unexplored tile is drawn black, the tiles on the border between explored and
// unexplored half dark, so the edge is soft. An island the player discovers is not shown at once:
// the darkness withdraws over it as a wave from the ship that found it, within about two seconds.
// With the fog of war an explored tile the player does not see now is drawn half dark.
#pragma once

#include <cstdint>
#include <vector>

#include "o1602/sim/vision.hpp"
#include "o1602/sim/world.hpp"

namespace o1602::render {

class MapVeil {
public:
    static constexpr std::uint32_t kWaveMs = 1500;               ///< from the first tile of an island to the last
    static constexpr std::uint32_t kFadeMs = 600;                ///< a tile from black to full brightness
    static constexpr std::uint8_t kEdgeDark = 72;                ///< an unexplored tile beside an explored one
    static constexpr std::uint8_t kEdgeLight = 255 - kEdgeDark;  ///< an explored tile beside an unexplored one
    static constexpr std::uint8_t kFog = 128;                    ///< an explored tile in the fog of war

    /// Follows `vision` for `player`. Without a vision, or for a player it does not track (a
    /// computer, a spectator, the whole map visible), nothing is veiled. Forgets the waves.
    void set(const sim::Vision* vision, sim::PlayerId player);
    /// set(), unless it follows `vision` and `player` already.
    void follow(const sim::Vision* vision, sim::PlayerId player) {
        if (vision != m_vision || player != m_player) {
            set(vision, player);
        }
    }
    /// Once per frame, `now_ms` of a clock that runs while the game is shown: starts a wave for each
    /// island the player discovered since the last call. The islands known at the first call after
    /// set() show at once.
    void update(const sim::World& world, std::uint64_t now_ms);

    [[nodiscard]] bool active(const sim::World& world) const noexcept;
    /// Whether the player has explored world tile (x, y); a wave still running counts as explored.
    [[nodiscard]] bool explored(const sim::World& world, std::uint32_t x, std::uint32_t y) const;
    /// Whether the player sees world tile (x, y) now (sim::Vision::visible); true when not veiled.
    [[nodiscard]] bool visible(const sim::World& world, std::uint32_t x, std::uint32_t y) const;
    /// The tile (lx, ly) of `island` as the player last saw it, while it lies in their fog of war
    /// (sim::Vision::remembered); else nullptr.
    [[nodiscard]] const sim::MapCell* remembered(const sim::World& world, std::uint16_t island, std::uint32_t lx,
                                                 std::uint32_t ly) const {
        return active(world) ? m_vision->remembered(world, m_player, island, lx, ly) : nullptr;
    }
    /// How bright world tile (x, y) is drawn, 0 (black) to 255 (as it is).
    [[nodiscard]] std::uint8_t brightness(const sim::World& world, std::uint32_t x, std::uint32_t y) const;

private:
    struct Wave {
        std::uint16_t island = 0;
        std::uint64_t start_ms = 0;
        double origin_x = 0.0;  ///< world tiles
        double origin_y = 0.0;
        double reach = 1.0;  ///< tiles from the origin to the island's farthest corner
    };
    /// The brightness of an explored tile at (x, y) of an island still being revealed, else 255.
    /// 0 unexplored, 1 in the fog, 2 seen now.
    [[nodiscard]] int level(const sim::World& world, std::uint32_t x, std::uint32_t y) const;
    [[nodiscard]] std::uint8_t wave(std::uint16_t island, std::uint32_t x, std::uint32_t y) const;

    const sim::Vision* m_vision = nullptr;
    sim::PlayerId m_player = sim::kNoPlayer;
    std::vector<bool> m_known;  ///< islands discovered at the last update
    bool m_started = false;
    std::vector<Wave> m_waves;
    std::uint64_t m_now_ms = 0;
};

}  // namespace o1602::render
