// SPDX-License-Identifier: GPL-3.0-or-later
//
// "A fight to the death" (Open1602): a new game, on a generated world or a ready-made map, whose
// players sit in fixed teams (Player::team), with the starting money and the buildings open from the
// start that were chosen for it. The missions of a map do not count then; the victory conditions
// (Rules::victory) decide the game.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/sim/player.hpp"

namespace o1602::sim {

class World;

/// The stages a player's buildings can be open from the start (Open1602, feedback 16 V1): 0 none
/// beyond what the game opens itself, 1 to kMaxUnlockStage the unlock levels the inhabitants of the
/// first that many resident classes reach (assets::InfraLevel::resident_class below it; the last
/// stage every level). The levels of the triumphal arch and the monument stay apart: an allowance
/// opens them.
inline constexpr std::uint8_t kMaxUnlockStage = 5;

/// The stage `player`'s unlocked levels are, of `levels` (assets::BuildingTable::infra_levels()):
/// nothing if they are none of them (a saved game's, or an original scenario's own choice).
[[nodiscard]] std::optional<std::uint8_t> unlock_stage(const Player& player,
                                                       std::span<const assets::InfraLevel> levels);
/// Opens the levels of `stage` (at most kMaxUnlockStage) and shuts the others.
void set_unlock_stage(Player& player, std::span<const assets::InfraLevel> levels, std::uint8_t stage);

struct MatchSetup {
    /// Off: a game as before, and nothing below counts.
    bool on = false;
    /// What every player starts with; nothing: as the level or the map gives it.
    std::optional<std::int32_t> money;
    static constexpr std::int32_t kMaxMoney = 9'999'000;
    /// The buildings open from the start (unlock stage); nothing: as the game or the map has them.
    std::optional<std::uint8_t> unlock;

    struct Seat {
        std::uint8_t team = 0;      ///< Player::team, at most kMaxPlayers; 0: none
        std::uint8_t ai_level = 0;  ///< Player::ai_level
        /// Nobody plays the slot. Counts only for a computer without a city.
        bool closed = false;
        friend bool operator==(const Seat&, const Seat&) = default;
    };
    /// The players' seats in the order of their slots (match_seats()).
    std::array<Seat, kMaxPlayers> seats = every_other();

    /// Two teams, the seats by turns: the human, first in a new endless game, in the first.
    [[nodiscard]] static constexpr std::array<Seat, kMaxPlayers> every_other() noexcept {
        std::array<Seat, kMaxPlayers> seats{};
        for (std::size_t k = 0; k < seats.size(); ++k) {
            seats[k].team = static_cast<std::uint8_t>(1 + k % 2);
        }
        return seats;
    }
    friend bool operator==(const MatchSetup&, const MatchSetup&) = default;
};

/// The slots of the humans and computers `world` has, in order: seat k of a match is the k-th.
[[nodiscard]] std::vector<PlayerId> match_seats(const World& world);

/// Whether slot `id` can be closed: a human's or computer's that has no city yet.
[[nodiscard]] bool can_close(const World& world, PlayerId id);
/// Nobody plays slot `id`: it is absent and its ships and soldiers are gone. False (nothing
/// changed) where can_close() says no.
bool close_player(World& world, PlayerId id);

/// Makes `world`, a new game before its Simulation is made, the match `setup` describes: teams,
/// strengths, money, open buildings and closed seats, and no missions. The treaties follow from the
/// teams when the Simulation starts (Diplomacy::set_teams). Nothing with `setup` off.
void apply_match(World& world, const MatchSetup& setup, std::span<const assets::InfraLevel> levels);

}  // namespace o1602::sim
