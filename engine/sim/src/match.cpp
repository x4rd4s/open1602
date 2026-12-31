// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/sim/match.hpp"

#include <algorithm>
#include <utility>

#include "o1602/assets/unlock_levels.hpp"
#include "o1602/sim/world.hpp"

namespace o1602::sim {

namespace {

/// Whether level `n` is open at `stage`; the allowances' levels are none of them.
bool stage_opens(const assets::InfraLevel& level, std::uint8_t stage) {
    return stage >= kMaxUnlockStage || level.resident_class < stage;
}

bool stage_level(std::size_t n) {
    return n != assets::infra::kNone && n != assets::infra::kArch && n != assets::infra::kMonument &&
           n <= assets::kMaxUnlockLevel;
}

bool playable(const Player& p) {
    return p.status != PlayerStatus::Absent && (p.role == PlayerRole::Human || p.role == PlayerRole::Computer);
}

}  // namespace

std::optional<std::uint8_t> unlock_stage(const Player& player, std::span<const assets::InfraLevel> levels) {
    for (std::uint8_t stage = 0; stage <= kMaxUnlockStage; ++stage) {
        bool same = true;
        for (std::size_t n = 0; n < levels.size() && same; ++n) {
            same = !stage_level(n) || player.unlocked(static_cast<std::uint32_t>(n)) == stage_opens(levels[n], stage);
        }
        if (same) {
            return stage;
        }
    }
    return std::nullopt;
}

void set_unlock_stage(Player& player, std::span<const assets::InfraLevel> levels, std::uint8_t stage) {
    for (std::size_t n = 0; n < levels.size(); ++n) {
        if (stage_level(n)) {
            player.set_unlocked(static_cast<std::uint32_t>(n), stage_opens(levels[n], stage));
        }
    }
}

std::vector<PlayerId> match_seats(const World& world) {
    std::vector<PlayerId> seats;
    for (std::size_t i = 0; i < world.players().size() && seats.size() < kMaxPlayers; ++i) {
        if (playable(world.players()[i])) {
            seats.push_back(static_cast<PlayerId>(i));
        }
    }
    return seats;
}

bool can_close(const World& world, PlayerId id) {
    const Player* p = world.player(id);
    return p != nullptr && playable(*p) &&
           std::ranges::none_of(world.cities(), [id](const City& c) { return c.owner == id; });
}

bool close_player(World& world, PlayerId id) {
    Player* p = world.player(id);
    if (p == nullptr || !can_close(world, id)) {
        return false;
    }
    p->status = PlayerStatus::Absent;
    std::erase_if(world.ships(), [id](const Ship& s) { return s.owner == id; });
    std::erase_if(world.soldiers(), [id](const Soldier& s) { return s.owner == id; });
    return true;
}

void apply_match(World& world, const MatchSetup& setup, std::span<const assets::InfraLevel> levels) {
    if (!setup.on) {
        return;
    }
    const std::vector<PlayerId> seats = match_seats(world);
    for (std::size_t k = 0; k < seats.size(); ++k) {
        const MatchSetup::Seat& seat = setup.seats[k];
        Player* player = world.player(seats[k]);
        if (player == nullptr) {
            continue;
        }
        Player& p = *player;
        if (seat.closed && p.role == PlayerRole::Computer && close_player(world, seats[k])) {
            continue;
        }
        p.team = std::min<std::uint8_t>(seat.team, static_cast<std::uint8_t>(kMaxPlayers));
        p.ai_level = std::min(seat.ai_level, Player::kAiLevels);
        p.mission = kNoMission;
        if (setup.money) {
            p.money = std::clamp(*setup.money, 0, MatchSetup::kMaxMoney);
        }
        if (setup.unlock) {
            const std::uint32_t before = p.infra_mask;
            set_unlock_stage(p, levels, std::min(*setup.unlock, kMaxUnlockStage));
            p.infra_given = p.infra_mask & ~before;
        }
    }
}

}  // namespace o1602::sim
