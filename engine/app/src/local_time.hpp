// SPDX-License-Identifier: GPL-3.0-or-later
// The time of day where the player is, for the numbers of new games and the names of screenshots.
#pragma once

#include <cstdint>
#include <ctime>
#include <optional>

#include "o1602/sim/new_game.hpp"

namespace o1602::app {

/// Now; nothing if the system does not know its time zone. Unlike std::localtime(), safe while
/// another thread asks too.
[[nodiscard]] inline std::optional<std::tm> local_time() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    const bool known = localtime_s(&local, &now) == 0;
#else
    const bool known = localtime_r(&now, &local) != nullptr;
#endif
    return known ? std::optional(local) : std::nullopt;
}

/// The number of a game that starts now; `random` keeps two of the same minute apart.
[[nodiscard]] inline std::uint32_t new_game_id_now(std::uint32_t random) {
    const auto t = local_time();
    return t ? sim::new_game_id(static_cast<std::uint32_t>(t->tm_year + 1900),
                                static_cast<std::uint32_t>(t->tm_mon + 1), static_cast<std::uint32_t>(t->tm_mday),
                                static_cast<std::uint32_t>(t->tm_hour), static_cast<std::uint32_t>(t->tm_min), random)
             : random;
}

}  // namespace o1602::app
