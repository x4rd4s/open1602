// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the status line says about the map under the mouse: the kind of a ship or a
// land unit, the name of the building, the field or the fishing ground, and over grass and trees
// of an explored island the crops it is suited for. Without SDL, so that the tests have it.
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/sim/vision.hpp"
#include "o1602/sim/world.hpp"
#include "o1602/ui/unit_selection.hpp"

namespace o1602::app {

/// The name of a building as the build menu calls it: its place in
/// one of the build menu's lists or in [LANDSCHAFT] (natives, pirates, the forests). Empty for
/// anything in none of them. Windows-1252, as Text.cod has it.
[[nodiscard]] std::string menu_name(std::uint32_t id, const assets::TextTable& texts);

/// The status line over tile (x, y) of `island` for player `local`, empty for nothing to say.
/// On an island the player has not discovered it names the ground layer, not what stands on it.
/// `climates`: the game's climates of packages (Balance::climates). `seen`: the tile as the player
/// last saw it, in the fog of war (sim::Vision::remembered).
[[nodiscard]] std::string tile_status(const sim::WorldIsland& island, std::int32_t x, std::int32_t y,
                                      sim::PlayerId local, const assets::BuildingTable& buildings,
                                      const assets::TextTable& texts, std::span<const sim::Climate> climates = {},
                                      const sim::MapCell* seen = nullptr);

/// The city on tile (x, y) of `island` as far as player `local` knows it, for the top line; nullptr
/// for none, on an island or a tile not discovered yet, and in the fog of war for a city the player
/// has not seen there. A spectator knows every city.
[[nodiscard]] const sim::City* known_city_at(const sim::World& world, const sim::Vision& vision, sim::PlayerId local,
                                             std::uint16_t island, std::uint32_t x, std::uint32_t y);

/// Puts the tiles of `order` and around them that lie in the fog of war of player `local` as they
/// last saw them, until it goes out of scope: planned meanwhile, the order is judged by what the
/// player knows, and its preview does not tell what a rival built there since.
class SeenGround {
public:
    SeenGround(sim::World& world, const sim::Vision& vision, sim::PlayerId local, const sim::BuildOrder& order);
    SeenGround(const SeenGround&) = delete;
    SeenGround& operator=(const SeenGround&) = delete;
    ~SeenGround();

private:
    struct Kept {
        std::uint32_t x;
        std::uint32_t y;
        sim::MapCell cell;
    };
    sim::World& m_world;
    std::uint16_t m_island;
    std::vector<Kept> m_kept;
};

/// The status line over a ship or a land unit: "Schiff", "Piratenschiff" or "Freier Händler" by
/// its owner, a trade cart "Fahrender Händler", a unit by its kind ([FIGKIND] "Infanterist" ...), the natives' warriors
/// "Eingeborenenkrieger". Empty for a unit that is gone.
[[nodiscard]] std::string unit_status(const sim::World& world, const ui::UnitRef& unit,
                                      const assets::FigureTable& figures, const assets::TextTable& texts);

}  // namespace o1602::app
