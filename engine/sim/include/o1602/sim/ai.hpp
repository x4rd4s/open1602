// SPDX-License-Identifier: GPL-3.0-or-later
//
// The computer players and the pirates' nest building.
//
// The original runs its AI only on the host and sends what it does over the network;
// its pace follows the frame rate, it draws from the shared C library rand() and seeds
// the island search with the clock (S-095). Open1602 runs the AI on every computer as part of the
// simulation: at a fixed pace, with its own random numbers and through the same build, ship and
// soldier orders a player gives. Its state is saved with the game; for games of the original it is
// rebuilt from the world as the original does after every load.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "annokit/core/byte_reader.hpp"
#include "annokit/core/byte_writer.hpp"
#include "annokit/core/result.hpp"

#include "o1602/sim/player.hpp"

namespace o1602::sim {

class Simulation;

namespace ai {
struct State;
class Engine;
}  // namespace ai

class ComputerPlayers {
public:
    explicit ComputerPlayers(Simulation& simulation);
    ~ComputerPlayers();
    ComputerPlayers(const ComputerPlayers&) = delete;
    ComputerPlayers& operator=(const ComputerPlayers&) = delete;

    /// One tick of game time (Simulation::kTickMs).
    void tick(std::uint32_t dt_ms);

    /// Rebuilds the state of every computer player from the world (AI_Init). This and load() end the
    /// two settings for measurements below.
    void reset();
    /// For measurements only (o1602-tool bench --ai-phase): each computer's first step comes
    /// `steps` steps later, so that runs of the same world show what chance alone moves. No game
    /// calls it; 0 leaves every run as it was.
    void delay_first_step(std::uint32_t steps);
    /// For measurements only (o1602-tool bench --ai-no-raw-colonies, P2.9): an improved computer
    /// founds no city that would become a colony without houses. No game calls it.
    void forbid_raw_colonies(bool on);

    /// A ship a computer player or the pirates direct themselves (a nest founding): the pirates'
    /// own wandering leaves it alone.
    [[nodiscard]] bool directs(std::uint32_t ship) const;
    /// A city was founded (event 0x0E): a computer at peace with the founder that has
    /// a young colony (fewer than 10 inhabitants) on that island, its home city elsewhere, remembers
    /// it against him (diplomacy event 5).
    void city_founded(std::uint16_t island, std::uint8_t city);
    /// Land on `island` became free (a city dissolved, a native village gone): the computers'
    /// cities there search their sites anew (Open1602; not with Rules::bugs.classic_ai).
    void land_freed(std::uint16_t island);
    /// How many cities a computer founds at most (Rules::computer_cities): four as in the original,
    /// or, scaled, the world's islands of more than the smallest size for each player who plays, at
    /// least four and at most 6, 8, 10 or 12 by the difficulty.
    [[nodiscard]] std::uint32_t city_limit() const;
    /// `asker` is about to found a city on `island` (with island order 0x4C): the first
    /// computer with a city there answers if it is at peace with him and the island is not a large
    /// one (DiplomacyNotice::Kind::FoundingProtest, FoundingRefused, FoundingTolerated).
    void founding_query(PlayerId asker, std::uint16_t island);
    /// `asker` asked its ally `ally` for help against `enemy` (DiplomacyOrder::Kind::AskHelp): an
    /// improved computer remembers the ask, the only way it learns of its ally's war (P1.8).
    void help_asked(PlayerId asker, PlayerId ally, PlayerId enemy);

    /// The version save() writes, the section AIST of the running game's state (DS-3): the oldest
    /// that holds the state. load() reads every version from the first to max_state_version().
    [[nodiscard]] std::uint16_t state_version() const noexcept;
    [[nodiscard]] static std::uint16_t max_state_version() noexcept;
    void save(annokit::core::ByteWriter& out) const;
    /// Restores what save() of `version` wrote; an error if the data is damaged or the computers'
    /// engine cannot take it (nothing changed then).
    annokit::core::Status load(annokit::core::ByteReader& in, std::uint16_t version);

    /// What a computer player is doing, for tests and the debug display.
    struct View {
        PlayerId player = kNoPlayer;
        std::uint32_t cities = 0;
        std::uint8_t max_stage = 0;
        std::uint8_t score = 0;
        bool settling = false;
        bool settle_failed = false;
        std::vector<std::uint8_t> stack;
        /// Improved computers: the character (0 none yet, 1 trader, 2 conqueror, 3 settler, 4 aggressor,
        /// 5 industrialist) and the goal (0 economy, 1 military, 2 gold, 3 land).
        std::uint8_t character = 0;
        std::uint8_t goal = 0;
        struct City {
            std::uint16_t island = 0;
            std::uint8_t city = 0;
            std::uint8_t stage = 0;
            std::uint64_t flags = 0;
            /// Per building slot: count, attempts, failure level.
            std::vector<std::array<std::uint16_t, 3>> slots;
        };
        std::vector<City> plans;
    };
    [[nodiscard]] std::vector<View> view() const;
    /// Open1602 (o1602-tool aggressor, test fixtures): gives the computer player `player` the
    /// character `character` (as View::character, 1 up to 5); false for the pirates, a player
    /// without a computer's state, or a character that is none (0) or unknown (above 5). Leaving
    /// the aggressor forgets its raid and appeasements.
    bool set_character(PlayerId player, std::uint8_t character);

    /// Open1602 (PB.3): how the land of an improved computer's city is used (o1602-tool state
    /// --city-metrics; the original's computers have no zone): its town zone, the zone's free land, the part of it in
    /// its producers' work circles (in all and per producer type, by building id) and its house tiles inside and
    /// outside the zone. Taking it draws nothing and changes nothing of the game.
    struct LandUseView {
        PlayerId player = kNoPlayer;
        std::uint16_t island = 0;
        std::uint8_t city = 0;
        bool zone_valid = false;
        std::int32_t zone_x = 0;
        std::int32_t zone_y = 0;
        std::int32_t zone_radius = 0;
        std::int32_t zone_free = 0;
        std::int32_t zone_work = 0;
        std::vector<std::pair<std::uint32_t, std::int32_t>> zone_work_by_type;
        std::int32_t work_circles = 0;
        std::int32_t house_tiles = 0;
        std::int32_t house_tiles_outside_zone = 0;
    };
    [[nodiscard]] std::vector<LandUseView> land_use();

private:
    Simulation& m_simulation;
    std::unique_ptr<ai::State> m_state;
    std::unique_ptr<ai::Engine> m_engine;
};

}  // namespace o1602::sim
