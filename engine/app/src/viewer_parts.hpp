// SPDX-License-Identifier: GPL-3.0-or-later
// What several files of MapViewer share.
#pragma once

#include <array>
#include <future>
#include <span>
#include <string_view>
#include <vector>

#include "mod_rules.hpp"

#include "annokit/core/result.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/assets/game_content.hpp"
#include "o1602/assets/game_directory.hpp"
#include "o1602/render/island_renderer.hpp"
#include "o1602/sim/package_islands.hpp"
#include "o1602/sim/package_landscapes.hpp"
#include "o1602/sim/world.hpp"

struct SDL_Renderer;

namespace o1602::app {

/// The renderer draws textures of one byte per pixel with a palette.
bool indexed_textures(SDL_Renderer* renderer);

const char* zoom_name(render::Zoom zoom);

/// The game's tables, read anew, with what `packages` add.
annokit::core::Result<ModContent> load_mod_content(const assets::GameDirectory& game, bool data_fixes,
                                                   std::span<const assets::ModPackage> packages);

/// `world` gets what `mods` give a game that does not bring its own.
void give_content(sim::World& world, const ModContent& mods);

std::vector<sim::PackageLandscape> logged_landscapes(std::span<const assets::ModPackage> packages);

/// The packages' island templates, which new own worlds draw from (package_islands.hpp).
std::vector<sim::PackageIsland> logged_islands(std::span<const assets::ModPackage> packages);

/// By render::Season.
inline constexpr std::array<std::string_view, 4> kSeasonNames{"spring", "summer", "autumn", "winter"};

/// Whether a job started with std::async is done.
[[nodiscard]] bool is_ready(const std::future<annokit::core::Status>& job);

/// What such a job returns; an exception in it (no memory) is an error as well.
[[nodiscard]] annokit::core::Status result_of(std::future<annokit::core::Status>& job);

}  // namespace o1602::app
