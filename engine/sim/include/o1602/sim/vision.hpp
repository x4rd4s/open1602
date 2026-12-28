// SPDX-License-Identifier: GPL-3.0-or-later
//
// Open1602: how much of the map each human player sees (Rules::map_visibility). Every 500 ms of
// game time the tiles a player sees now are stamped anew from their ships, units, towers, castles
// and land (the ranges are values of the balance, [vision] of balance.toml), and
// added to what they have explored. Of an island a player sees only what their ships and units saw,
// until they know it as a whole: once they explored it with a ship (WorldIsland::explored_by), have
// a city there, or the settings show it to them (Rules::reveal; with Rules::reveal_resources, once
// discovered). Knowing an island reveals its land and a strip of sea along its coast, 2 to 8 tiles
// wide and wobbling along it (shore_island()), not the whole rectangle of the island.
// With the fog of war each player also remembers the islands' tiles as they last saw them, and sees
// another player's buildings in the fog as they were then. What goes out of sight is looked at once
// more: a market place that falls takes its own sight along, and is still remembered as fallen. A
// remembered building of which the player saw a part gone is forgotten as a whole.
// Allies (Diplomacy::allied) share it: a player also sees what their allies' ships, units, towers,
// castles and land see, and takes over what the allies explored. When the alliance ends the shared
// sight goes, what was explored stays. A computer ally's sea is not tracked: only its sight from
// then on counts, and the islands it knows.
//
// It is part of the simulation's state: every computer of a multiplayer game computes the same,
// the savegame keeps it, and the game's fingerprint covers it. With the whole map visible (the
// default) nothing is tracked or saved.
#pragma once

#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include "annokit/core/byte_reader.hpp"
#include "annokit/core/byte_writer.hpp"
#include "annokit/core/result.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/sim/island_map.hpp"
#include "o1602/sim/rules.hpp"
#include "o1602/sim/world.hpp"

namespace o1602::sim {

/// How far `ship` sees ([vision] of the balance): by its shipyard type (`figures` know a package's
/// ships; without them only the original's); a ship no shipyard builds as a large merchant ship.
[[nodiscard]] std::uint32_t ship_vision(const Balance& balance, const Ship& ship,
                                        const assets::FigureTable* figures) noexcept;

class Vision {
public:
    static constexpr std::uint16_t kStateVersion = 3;  ///< 2: the tiles remembered in the fog; 3: islands known
    static constexpr std::uint32_t kPeriodMs = 500;    ///< game time between two updates

    /// Before load(): the state to come was made with `mode` and `crops_known` (reset()).
    void expect(MapVisibility mode, bool crops_known) noexcept {
        m_mode = mode;
        m_crops_known = crops_known;
        m_layers.clear();
    }
    /// Whether reset() or load() began a vision that tracks anything.
    [[nodiscard]] bool started() const noexcept { return !m_layers.empty(); }
    /// Starts anew for `world` with `mode` and stamps what its human players see now. Players
    /// added later are not tracked: they see the whole map. The islands they discovered already
    /// count as known as a whole. With `crops_known` (Rules::reveal_resources) there is nothing to
    /// explore: an island is known as a whole once discovered.
    /// `figures` tell the type of a package's ship (ship_vision); with `buildings` a building is
    /// seen as a whole when any of its tiles is.
    void reset(const World& world, MapVisibility mode, bool crops_known = false,
               const assets::FigureTable* figures = nullptr, const assets::BuildingTable* buildings = nullptr);
    /// Stamps what each tracked player sees now and adds it to what they have explored.
    void update(const World& world, const assets::FigureTable* figures = nullptr,
                const assets::BuildingTable* buildings = nullptr);
    /// The settings showed `island` to every player who discovered it (Rules::reveal): known as a whole.
    void reveal(const World& world, std::uint16_t island);

    [[nodiscard]] bool active() const noexcept { return m_mode != MapVisibility::All; }
    [[nodiscard]] MapVisibility mode() const noexcept { return m_mode; }
    /// Whether only what the players' ships, units and land see now is current (the fog of war).
    [[nodiscard]] bool fog() const noexcept { return m_mode == MapVisibility::Fog || m_mode == MapVisibility::MapFog; }
    /// Whether `player` is limited by the setting: a human player of the game when it began.
    [[nodiscard]] bool tracks(PlayerId player) const noexcept {
        return active() && player < m_layers.size() && !m_layers[player].explored.empty();
    }
    /// Whether `player` has explored world tile (x, y). True for a player who is not tracked (a
    /// computer, a spectator, the whole map visible).
    [[nodiscard]] bool explored(const World& world, PlayerId player, std::uint32_t x, std::uint32_t y) const;
    /// Whether `player` knows `island` as a whole; true for a player who is not tracked.
    [[nodiscard]] bool knows(PlayerId player, std::uint16_t island) const noexcept {
        return !tracks(player) || (island < m_layers[player].known.size() && m_layers[player].known[island]);
    }
    /// Whether `player`'s ships, units or land have seen world tile (x, y); false for a player who
    /// is not tracked.
    [[nodiscard]] bool sighted(PlayerId player, std::uint32_t x, std::uint32_t y) const noexcept {
        return tracks(player) && bit(m_layers[player].explored, x, y);
    }
    /// Whether `player` sees world tile (x, y) now: what they explored, and with the fog of war only
    /// what their ships, units and land see.
    [[nodiscard]] bool visible(const World& world, PlayerId player, std::uint32_t x, std::uint32_t y) const;
    /// visible() for a tile `player` has explored: with the fog of war whether their ships, units
    /// and land see it now, else true.
    [[nodiscard]] bool in_sight(PlayerId player, std::uint32_t x, std::uint32_t y) const noexcept {
        return !fog() || !tracks(player) || bit(m_layers[player].visible, x, y);
    }
    /// explored() and visible() at once, for a tracked `player` and a tile on the map: 0 not
    /// explored, 1 explored but not seen now (the fog of war), 2 seen. Every tile of a frame asks.
    [[nodiscard]] int sight(const World& world, PlayerId player, std::uint32_t x, std::uint32_t y) const noexcept {
        const Layer& layer = m_layers[player];
        const std::uint16_t island = shore_island(world, x, y);
        const bool known = island != World::kSea && island < layer.known.size() && layer.known[island];
        if (!known && !bit(layer.explored, x, y)) {
            return 0;
        }
        return !fog() || bit(layer.visible, x, y) ? 2 : 1;
    }

    /// The island whose knowing reveals world tile (x, y): its land, or sea along its coast; World::kSea
    /// for open sea. Without the buildings at reset() or load(): the island whose rectangle holds the tile.
    [[nodiscard]] std::uint16_t shore_island(const World& world, std::uint32_t x, std::uint32_t y) const noexcept {
        return m_shore.empty() ? world.cell(x, y).island : m_shore[std::size_t{y} * m_width + x];
    }

    /// The tile (lx, ly) of `island` as `player` last saw it, while it lies in their fog of war;
    /// nullptr when they see it now, have not discovered the island, or there is no fog of war.
    [[nodiscard]] const MapCell* remembered(const World& world, PlayerId player, std::uint16_t island, std::uint32_t lx,
                                            std::uint32_t ly) const;

    /// Counts the updates in which anyone explored more; changed_spans() gives the rows of those
    /// after `revision` (runs of first, last), for a picture of the map that follows (the minimap).
    [[nodiscard]] std::uint64_t revision() const noexcept { return m_revision; }
    [[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> changed_spans(std::uint64_t revision) const;
    /// Counts the updates that changed what anyone sees now (the fog of war) without exploring.
    [[nodiscard]] std::uint64_t sight_revision() const noexcept { return m_sight_revision; }

    /// The remembered tiles are written as buildings of `buildings`, as savegames keep islands.
    void save(annokit::core::ByteWriter& out, const World& world, const assets::BuildingTable& buildings) const;
    /// Takes the state save() wrote for `world`; unchanged and an error if it does not fit it.
    annokit::core::Status load(annokit::core::ByteReader& in, std::uint16_t version, const World& world,
                               const assets::BuildingTable& buildings);
    /// Whether load() would take the state.
    [[nodiscard]] static annokit::core::Status readable(annokit::core::ByteReader& in, std::uint16_t version,
                                                        const World& world, const assets::BuildingTable& buildings);

private:
    /// One bit per world tile, row by row.
    using Bits = std::vector<std::uint64_t>;
    /// An island's tiles as a player last saw them, where they differ from m_last.
    struct Seen {
        std::map<std::uint32_t, MapCell> tiles;  ///< by place in the island, row by row
        std::vector<std::uint16_t> blocks;       ///< how many of them lie in each block of the island
    };
    struct Layer {
        Bits explored;  ///< empty: the player is not tracked
        Bits visible;
        std::vector<Seen> seen;   ///< by island, with the fog of war
        std::vector<bool> known;  ///< by island: known as a whole
    };
    [[nodiscard]] static annokit::core::Result<std::vector<Layer>> read_layers(annokit::core::ByteReader& in,
                                                                               std::uint16_t version,
                                                                               const World& world,
                                                                               const assets::BuildingTable& buildings);
    static constexpr std::uint32_t kShoreMax = 8;  ///< the widest strip of sea knowing an island reveals

    /// Works out shore_island() for every tile of `world` (m_shore); nothing without `buildings`.
    void map_shores(const World& world, const assets::BuildingTable* buildings);
    /// The rows from `island`'s first to its last, with the sea knowing it reveals.
    [[nodiscard]] std::pair<std::uint32_t, std::uint32_t> island_rows(const WorldIsland& island) const noexcept;
    /// Marks the islands anyone of `party` (the layer's player and their allies) knows as a whole, and the rows they
    /// cover as changed.
    void learn(const World& world, Layer& layer, const std::vector<PlayerId>& party, std::vector<bool>& rows) const;
    /// Every tile of the buildings `bits` holds a tile of.
    void whole_buildings(const World& world, const assets::BuildingTable& buildings, Bits& bits) const;
    /// Blocks with no owner on either layer need no land scan until they change.
    std::vector<std::vector<std::uint64_t>> m_unowned;
    /// Each set bit covers 64 columns in a band of 16 rows where sight grew this update.
    std::vector<std::uint64_t> m_gained;
    /// An island at the last update, the same for every player.
    struct Island {
        std::vector<MapCell> top;
        std::vector<std::uint64_t> revisions;  ///< of its blocks then
    };
    std::vector<Island> m_last;  ///< by island, with the fog of war
    bool m_check_all = false;    ///< after loading: the next update looks at every block
    /// Takes the islands' tiles as they are now over into m_last.
    void keep_islands(const World& world);
    /// Remembers what the layer's player sees now of the islands or saw at the update `before`, and what they never
    /// saw as it is. With `buildings` no part of a building is left whose other part they saw gone.
    /// Compares with m_last: keep_islands() comes after the last player.
    void remember(const World& world, Layer& layer, const Bits& before, const assets::BuildingTable* buildings) const;

    [[nodiscard]] bool bit(const Bits& bits, std::uint32_t x, std::uint32_t y) const noexcept {
        const std::size_t i = std::size_t{y} * m_width + x;
        return x < m_width && y < m_height && (bits[i / 64] >> (i % 64) & 1U) != 0;
    }
    void market_sight(const WorldIsland& isl, const assets::BuildingTable& buildings, Bits& bits, std::uint32_t lx,
                      std::uint32_t ly) const;
    void stamp_circle(Bits& bits, std::int32_t cx, std::int32_t cy, std::int32_t radius) const;

    MapVisibility m_mode = MapVisibility::All;
    bool m_crops_known = false;
    std::uint32_t m_width = 0;
    std::uint32_t m_height = 0;
    std::vector<Layer> m_layers;                ///< by player
    std::uint64_t m_revision = 0;               ///< not saved: a picture made after loading starts anew
    std::uint64_t m_sight_revision = 0;         ///< not saved either
    std::vector<std::uint64_t> m_row_revision;  ///< by row: the last of m_revision that changed it; not saved
    Bits m_before;                              ///< scratch: the visible bits before an update
    std::vector<std::uint16_t> m_shore;         ///< by world tile: shore_island(); not saved, follows from the world
};

}  // namespace o1602::sim
