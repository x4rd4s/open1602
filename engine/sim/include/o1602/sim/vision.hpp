// SPDX-License-Identifier: GPL-3.0-or-later
//
// Open1602: how much of the map each human player sees (Rules::map_visibility). Every 500 ms of
// game time the tiles a player sees now are stamped anew from their ships, units, towers, castles
// and land (the ranges are values of the balance, [vision] of balance.toml), and
// added to what they have explored. An island counts as explored as a whole once the player has
// discovered it (a ship came close, WorldIsland::discovered_by), so only the sea is kept tile by tile.
// With the fog of war each player also remembers the islands' tiles as they last saw them, and sees
// another player's buildings in the fog as they were then.
//
// It is part of the simulation's state: every computer of a multiplayer game computes the same,
// the savegame keeps it, and the game's fingerprint covers it. With the whole map visible (the
// default) nothing is tracked or saved.
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "annokit/core/byte_reader.hpp"
#include "annokit/core/byte_writer.hpp"
#include "annokit/core/result.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/sim/island_map.hpp"
#include "o1602/sim/rules.hpp"
#include "o1602/sim/world.hpp"

namespace o1602::sim {

class Vision {
public:
    static constexpr std::uint16_t kStateVersion = 2;  ///< 2: the tiles remembered in the fog
    static constexpr std::uint32_t kPeriodMs = 500;    ///< game time between two updates

    /// Starts anew for `world` with `mode` and stamps what its human players see now. Players
    /// added later are not tracked: they see the whole map.
    void reset(const World& world, MapVisibility mode);
    /// Stamps what each tracked player sees now and adds it to what they have explored.
    void update(const World& world);

    [[nodiscard]] bool active() const noexcept { return m_mode != MapVisibility::All; }
    [[nodiscard]] MapVisibility mode() const noexcept { return m_mode; }
    /// Whether `player` is limited by the setting: a human player of the game when it began.
    [[nodiscard]] bool tracks(PlayerId player) const noexcept {
        return active() && player < m_layers.size() && !m_layers[player].explored.empty();
    }
    /// Whether `player` has explored world tile (x, y). True for a player who is not tracked (a
    /// computer, a spectator, the whole map visible).
    [[nodiscard]] bool explored(const World& world, PlayerId player, std::uint32_t x, std::uint32_t y) const;
    /// Whether `player` sees world tile (x, y) now: what they explored, and with the fog of war only
    /// what their ships, units and land see.
    [[nodiscard]] bool visible(const World& world, PlayerId player, std::uint32_t x, std::uint32_t y) const;

    /// The tile (lx, ly) of `island` as `player` last saw it, while it lies in their fog of war;
    /// nullptr when they see it now, have not discovered the island, or there is no fog of war.
    [[nodiscard]] const MapCell* remembered(const World& world, PlayerId player, std::uint16_t island, std::uint32_t lx,
                                            std::uint32_t ly) const;

    /// Counts the updates that changed what anyone sees; changed_rows() gives the rows of the
    /// last one (first, last), for a picture of the map that follows it (the minimap).
    [[nodiscard]] std::uint64_t revision() const noexcept { return m_revision; }
    [[nodiscard]] std::pair<std::uint32_t, std::uint32_t> changed_rows() const noexcept { return m_changed_rows; }

    /// The remembered tiles are written as buildings of `buildings`, as savegames keep islands.
    void save(annokit::core::ByteWriter& out, const World& world, const assets::BuildingTable& buildings) const;
    /// Takes the state save() wrote for `world`; unchanged and an error if it does not fit it.
    annokit::core::Status load(annokit::core::ByteReader& in, std::uint16_t version, const World& world,
                               const assets::BuildingTable& buildings);

private:
    /// One bit per world tile, row by row.
    using Bits = std::vector<std::uint64_t>;
    struct Layer {
        Bits explored;  ///< empty: the player is not tracked
        Bits visible;
        /// With the fog of war, by island: its tiles as last seen, row by row; empty until the
        /// player discovered it.
        std::vector<std::vector<MapCell>> seen;
    };
    /// Remembers what `player` sees now of the islands they discovered.
    void remember(const World& world, Layer& layer, PlayerId player) const;

    [[nodiscard]] bool bit(const Bits& bits, std::uint32_t x, std::uint32_t y) const noexcept {
        const std::size_t i = std::size_t{y} * m_width + x;
        return x < m_width && y < m_height && (bits[i / 64] >> (i % 64) & 1U) != 0;
    }
    void stamp_circle(Bits& bits, std::int32_t cx, std::int32_t cy, std::int32_t radius) const;

    MapVisibility m_mode = MapVisibility::All;
    std::uint32_t m_width = 0;
    std::uint32_t m_height = 0;
    std::vector<Layer> m_layers;   ///< by player
    std::uint64_t m_revision = 0;  ///< not saved: a picture made after loading starts anew
    std::pair<std::uint32_t, std::uint32_t> m_changed_rows{0, 0};
    Bits m_before;  ///< scratch: the visible bits before an update
};

}  // namespace o1602::sim
