// SPDX-License-Identifier: GPL-3.0-or-later
//
// The minimap's steady refresh: a fixed number of island tiles per frame, row by row and island by
// island, so that one huge island costs no more per frame than many small ones.

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace o1602::app {

struct MinimapSweep {
    /// Tiles redrawn per frame: a whole map of 4000 x 4000 land in about four seconds at 60 fps.
    static constexpr std::uint32_t kTilesPerFrame = 65'536;

    std::size_t island = 0;  ///< the island refreshed next
    std::uint32_t row = 0;   ///< its next row

    /// Hands `refresh(island, first_row, rows)` the next rows, about `budget` tiles in all (at
    /// least one row), each island at most once per call; returns whether any of them changed.
    template <class Islands, class Refresh>
    bool step(const Islands& islands, std::uint32_t budget, Refresh&& refresh) {
        bool changed = false;
        for (std::size_t visited = 0; budget > 0 && visited < islands.size(); ++visited) {
            island %= islands.size();
            const auto& map = islands[island].map;
            const std::uint32_t width = std::max<std::uint32_t>(map.width(), 1);
            const std::uint32_t rows =
                std::min(std::max<std::uint32_t>(budget / width, 1), map.height() - std::min(row, map.height()));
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
};

}  // namespace o1602::app
