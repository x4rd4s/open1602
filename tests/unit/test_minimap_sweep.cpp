// SPDX-License-Identifier: GPL-3.0-or-later
// The minimap's steady refresh (engine/app/menus/src/minimap_sweep.hpp): a share of tiles per frame, so a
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

    // 2000 tiles: 20 rows of the big island, cut to whole blocks of 16.
    CHECK((step(sweep, islands, 2000) == Calls{{0, 0, 16}}));
    CHECK((step(sweep, islands, 2000) == Calls{{0, 16, 16}}));
    // The rest of the big island (18 rows), then the two small ones, then the big one again.
    CHECK((step(sweep, islands, 2000) == Calls{{0, 32, 18}, {1, 0, 10}, {2, 0, 5}}));
    CHECK(sweep.island == 3);
    CHECK((step(sweep, islands, 2000) == Calls{{0, 0, 16}}));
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

TEST_CASE("minimap sweep: edits, discovery and banner changes invalidate the affected blocks") {
    app::MinimapSweep sweep;
    std::vector<sim::Player> players(1);
    players[0].role = sim::PlayerRole::Human;
    sweep.update_players(players);
    sim::IslandMap map(19, 17);
    const auto tiles = [&](bool hidden, std::uint32_t first, std::uint32_t rows) {
        std::uint32_t count = 0;
        sweep.changed_blocks(0, map, hidden, first, rows,
                             [&](auto x0, auto y0, auto x1, auto y1) { count += (x1 - x0) * (y1 - y0); });
        return count;
    };
    CHECK(tiles(true, 0, 17) == 19 * 17);
    CHECK(tiles(true, 0, 17) == 0);
    CHECK(tiles(false, 0, 17) == 19 * 17);
    sim::MapCell land;
    land.owner = 0;
    map.set_ground_cell(18, 16, land);
    CHECK(tiles(false, 0, 17) == 3);
    CHECK(tiles(false, 0, 17) == 0);

    // Touch the second half after the first half has already been drawn.
    map.set_sprite(4, 2, 1);
    CHECK(tiles(false, 0, 8) == 16 * 8);
    map.set_sprite(4, 12, 2);
    CHECK(tiles(false, 8, 9) == 16 * 8);
    CHECK(tiles(false, 0, 17) == 16 * 16);
    CHECK(tiles(false, 0, 17) == 0);
    ++players[0].banner;
    sweep.update_players(players);
    CHECK(tiles(false, 0, 17) == 19 * 17);
    players[0].role = sim::PlayerRole::Neutral;
    sweep.update_players(players);
    CHECK(tiles(false, 0, 17) == 19 * 17);
    sweep.update_players(players);
    CHECK(tiles(false, 0, 17) == 0);
}

TEST_CASE("minimap sweep: an unchanged island costs nothing after one pass, whatever its width") {
    for (const std::uint32_t width : {100U, 130U, 97U}) {
        std::vector<Island> islands;
        islands.push_back({sim::IslandMap(width, 150)});
        app::MinimapSweep sweep;
        std::uint32_t tiles = 0;
        const auto pass = [&] {
            tiles = 0;
            do {
                sweep.step(islands, 2100, [&](std::size_t island, std::uint32_t first, std::uint32_t rows) {
                    sweep.changed_blocks(island, islands[island].map, false, first, rows,
                                         [&](auto x0, auto y0, auto x1, auto y1) { tiles += (x1 - x0) * (y1 - y0); });
                    return false;
                });
            } while (sweep.row != 0);
        };
        pass();
        CHECK(tiles == width * 150);
        pass();
        CHECK(tiles == 0);
    }
}
