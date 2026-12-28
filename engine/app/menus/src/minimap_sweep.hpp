// SPDX-License-Identifier: GPL-3.0-or-later
//
// The minimap's steady refresh: a fixed number of island tiles per frame, row by row and island by
// island, so that one huge island costs no more per frame than many small ones.

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "o1602/sim/island_map.hpp"
#include "o1602/sim/player.hpp"

namespace o1602::app {

struct MinimapSweep {
    /// Tiles redrawn per frame: a whole map of 4000 x 4000 land in about four seconds at 60 fps.
    static constexpr std::uint32_t kTilesPerFrame = 65'536;

    std::size_t island = 0;  ///< the island refreshed next
    std::uint32_t row = 0;   ///< its next row

    /// A change of banner or neutral status can recolour land without a tile edit.
    void update_players(const std::vector<sim::Player>& players) {
        if (players.size() != m_colours.size()) {
            m_colours.resize(players.size());
            m_islands.clear();
        }
        for (std::size_t i = 0; i < players.size(); ++i) {
            const auto colour = std::pair{players[i].banner, players[i].role == sim::PlayerRole::Neutral};
            if (m_colours[i] != colour) {
                m_colours[i] = colour;
                m_islands.clear();
            }
        }
    }

    /// Visit changed blocks inside this frame's rows. Discovery also changes the colours.
    template <class Refresh>
    void changed_blocks(std::size_t index, const sim::IslandMap& map, bool hidden, std::uint32_t first,
                        std::uint32_t rows, Refresh&& refresh) {
        if (index >= m_islands.size()) {
            m_islands.resize(index + 1);
        }
        auto& cache = m_islands[index];
        if (cache.hidden != hidden) {
            cache.hidden = hidden;
            cache.revisions.clear();
        }
        cache.revisions.resize(std::size_t{map.blocks_x()} * map.blocks_y());
        constexpr auto side = sim::IslandMap::kBlockSide;
        const auto end = first + rows;
        for (auto by = first / side; by * side < end; ++by) {
            const auto top = by * side;
            const auto bottom = std::min(top + side, map.height());
            for (std::uint32_t bx = 0; bx < map.blocks_x(); ++bx) {
                const auto k = std::size_t{by} * map.blocks_x() + bx;
                const auto revision = map.block_revision(k);
                if (cache.revisions[k] == revision) {
                    continue;
                }
                refresh(bx * side, std::max(first, top), std::min((bx + 1) * side, map.width()), std::min(end, bottom));
                // A block split across frames still has rows to refresh.
                if (first <= top && bottom <= end) {
                    cache.revisions[k] = revision;
                }
            }
        }
    }

    /// Hands `refresh(island, first_row, rows)` the next rows, about `budget` tiles in all (at
    /// least one row), each island at most once per call; returns whether any of them changed.
    template <class Islands, class Refresh>
    bool step(const Islands& islands, std::uint32_t budget, Refresh&& refresh) {
        bool changed = false;
        for (std::size_t visited = 0; budget > 0 && visited < islands.size(); ++visited) {
            island %= islands.size();
            const auto& map = islands[island].map;
            const std::uint32_t width = std::max<std::uint32_t>(map.width(), 1);
            std::uint32_t rows =
                std::min(std::max<std::uint32_t>(budget / width, 1), map.height() - std::min(row, map.height()));
            // End on a whole block where one fits: changed_blocks() cannot mark a split one as current.
            constexpr auto side = sim::IslandMap::kBlockSide;
            if (const auto end = (row + rows) / side * side; row + rows < map.height() && end > row) {
                rows = end - row;
            }
            if (rows > 0) {
                changed |= refresh(island, row, rows);
            }
            budget -= std::min(budget, rows * width);
            row += rows;
            if (row < map.height()) {
                break;  // the budget ends inside this island
            }
            row = 0;
            ++island;
        }
        return changed;
    }

private:
    struct Island {
        bool hidden = false;
        std::vector<std::uint64_t> revisions;
    };
    std::vector<Island> m_islands;
    std::vector<std::pair<sim::BannerId, bool>> m_colours;
};

}  // namespace o1602::app
