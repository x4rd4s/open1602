// SPDX-License-Identifier: GPL-3.0-or-later
//
// Rain and snow over the map (Open1602, off by default; DisplaySettings::precipitation): showers
// come and go with the game time alone, so every player of a multiplayer game has the same showers
// and nothing in the simulation changes; none falls while an island in view has a drought
// (LandWeather). Snow falls in winter when the seasons are on; the hardest rain showers are
// thunderstorms with lightning.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace o1602::render {

/// Game time of one weather spell: each spell is dry or brings a shower.
inline constexpr std::uint64_t kWeatherSpellMs = 4ULL * 60 * 1000;

/// How often showers come and how hard one is at least to be a thunderstorm. A spell that rains with
/// a lower chance also rains, as hard, with a higher one.
struct Rainfall {
    float chance = 0.3F;
    float storm = 0.8F;
};
/// The tropics' dry and rainy season (dry_season).
inline constexpr Rainfall kDrySeason{0.08F, 0.95F};
inline constexpr Rainfall kRainySeason{0.5F, 0.65F};

/// How hard it rains or snows at `game_time_ms`, 0 (dry) to 1; a shower sets in and stops over
/// a few seconds of game time.
[[nodiscard]] float precipitation(std::uint64_t game_time_ms, const Rainfall& rainfall = {}) noexcept;

/// A lightning strike of a thunderstorm (the hardest third of the showers): when in game time,
/// and how far away (0 overhead .. 1 far: a fainter flash, a later, softer thunder).
struct Lightning {
    std::uint64_t game_ms = 0;
    float distance = 0.0F;
};

/// Whether the shower at `game_ms` is a thunderstorm: darker, denser, with lightning.
[[nodiscard]] bool thunderstorm(std::uint64_t game_ms, const Rainfall& rainfall = {}) noexcept;

/// The last strike after `from` up to `to` (game time), if any; like the showers, the same for
/// every player. `storm` makes every shower a thunderstorm (the weather cheat).
[[nodiscard]] std::optional<Lightning> lightning(std::uint64_t from, std::uint64_t to, bool storm = false,
                                                 const Rainfall& rainfall = {}) noexcept;

/// How bright a strike's flash is `since_ms` after it (0 .. 1): a flicker, then a longer glow.
[[nodiscard]] float lightning_flash(std::uint64_t since_ms, float distance) noexcept;

/// A drop or flake on the screen: a short line from (x, y) to (x + dx, y + dy), in screen pixels,
/// at `alpha` times the full colour (the farther layers paler).
struct ScreenDrop {
    float x = 0.0F;
    float y = 0.0F;
    float dx = 0.0F;
    float dy = 0.0F;
    float alpha = 1.0F;
};

/// Where the drops fall: the screen, how far the map has scrolled and how long the drops have
/// fallen (DropMotion), and how large the drops are drawn (drop_scale).
struct DropView {
    std::int32_t width = 0;
    std::int32_t height = 0;
    float scroll_x = 0.0F;
    float scroll_y = 0.0F;
    float fallen = 0.0F;
    float scale = 1.0F;
};

/// How far the drops have moved, added up frame by frame: a zoom changes only how fast they fall
/// from then on, never where they are.
struct DropMotion {
    double scroll_x = 0.0;  ///< screen pixels the map has scrolled; zooming is no scrolling
    double scroll_y = 0.0;
    double fallen = 0.0;  ///< seconds, each times the drop_scale of its frame

    /// The next frame, `delta_ms` later: a fixed map point is now at (`map_x`, `map_y`) on the screen.
    void advance(double map_x, double map_y, double magnification, float scale, std::uint64_t delta_ms) noexcept;

private:
    double m_map_x = 0.0;
    double m_map_y = 0.0;
    double m_magnification = 0.0;  ///< of the last frame; 0 before the first
};

/// How large the drops are drawn at `magnification` (screen pixels per sprite pixel) when the game
/// starts at `start` (its whole pixel scale): they grow with the map, but less, so a map twice as
/// large makes them 1.3 times as large.
[[nodiscard]] float drop_scale(double magnification, double start) noexcept;

/// The drops (or flakes, `snow`) of a shower of `strength` (precipitation) over `view`; the flakes
/// sway by `ms` of the weather's own clock (it runs with the real time, but stops while the game is
/// paused). Replaces `out`; a `strength` above 1 (up to 2) is a storm, denser. They fall in three layers, the nearer
/// ones larger, faster and moving more with the map (parallax). Their number grows with the screen's area and the
/// strength.
void falling_drops(float strength, bool snow, std::uint64_t ms, const DropView& view, std::vector<ScreenDrop>& out);

/// `current` moved towards `target` by at most `rate` per second over `delta_ms`: the weather
/// shown changes smoothly also where its cause jumps (a cheat, the season, fast game speed).
[[nodiscard]] float approach(float current, float target, float rate, std::uint64_t delta_ms) noexcept;

/// How loud the rain is heard (0 .. 1) when `shown` is the rain on the map: only while a game's map
/// is `on_screen` (not behind a menu, not in the editor, precipitation shown) and the game runs
/// (not `paused`); otherwise silent, so the rain never goes on in the main menu.
[[nodiscard]] float rain_heard(float shown, bool on_screen, bool paused) noexcept;

}  // namespace o1602::render
