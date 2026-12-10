// SPDX-License-Identifier: GPL-3.0-or-later
// The minimap's steady refresh (engine/app/src/minimap_sweep.hpp): a share of tiles per frame, so a
// huge island is spread over several frames and small ones share one.

#include <cstdint>
#include <tuple>
#include <vector>

#include "../test_framework.hpp"
#include "minimap_sweep.hpp"

#include "o1602/sim/island_map.hpp"

using namespace o1602;

namespace {

struct Island {
    sim::IslandMap map;
};

using Calls = std::vector<std::tuple<std::size_t, std::uint32_t, std::uint32_t>>;

Calls step(app::MinimapSweep& sweep, const std::vector<Island>& islands, std::uint32_t budget) {
    Calls calls;
    sweep.step(islands, budget, [&](std::size_t island, std::uint32_t first, std::uint32_t rows) {
        calls.emplace_back(island, first, rows);
        return false;
    });
    return calls;
}

}  // namespace

TEST_CASE("minimap sweep: a huge island is spread over frames, small ones share one") {
    std::vector<Island> islands;
    islands.push_back({sim::IslandMap(100, 50)});  // 5000 tiles
    islands.push_back({sim::IslandMap(10, 10)});
    islands.push_back({sim::IslandMap(20, 5)});
    app::MinimapSweep sweep;

    // 2000 tiles: 20 rows of the big island.
    CHECK((step(sweep, islands, 2000) == Calls{{0, 0, 20}}));
    CHECK((step(sweep, islands, 2000) == Calls{{0, 20, 20}}));
    // The rest of the big island (10 rows), then the two small ones, then the big one again.
    CHECK((step(sweep, islands, 2000) == Calls{{0, 40, 10}, {1, 0, 10}, {2, 0, 5}}));
    CHECK(sweep.island == 3);
    CHECK((step(sweep, islands, 2000) == Calls{{0, 0, 20}}));
}

TEST_CASE("minimap sweep: each island once per frame, at least one row") {
    std::vector<Island> islands;
    islands.push_back({sim::IslandMap(10, 2)});
    islands.push_back({sim::IslandMap(500, 3)});
    app::MinimapSweep sweep;
    // A large budget visits every island once, not round and round.
    CHECK((step(sweep, islands, 1'000'000) == Calls{{0, 0, 2}, {1, 0, 3}}));
    // A row wider than the budget still moves on by one row.
    sweep = {};
    sweep.island = 1;
    CHECK((step(sweep, islands, 100) == Calls{{1, 0, 1}}));
    CHECK((step(sweep, islands, 100) == Calls{{1, 1, 1}}));
    // No islands: nothing to do.
    CHECK(step(sweep, {}, 100).empty());
}
