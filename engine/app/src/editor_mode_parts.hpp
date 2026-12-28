// SPDX-License-Identifier: GPL-3.0-or-later
// What several of the editor's files of MapViewer share.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "o1602/sim/world.hpp"

namespace o1602::app {

/// The original's climate and the package's (WorldIsland::climate, 0 none) of the choice `choice`
/// of EditorNewIsland::climate: 0 north, 1 south, from 2 the world's package climates.
std::pair<std::uint8_t, std::uint8_t> new_island_climate(const sim::World& world, std::uint8_t choice);

inline constexpr std::string_view kScenarioEnding = ".o1602";

bool own_file(const std::filesystem::path& path);

/// The name a document shows for its file (Windows-1252): the file's name without its ending.
std::string shown_name(const std::filesystem::path& path);

/// The files with one of `endings` (lower case) in `folder`, sorted by name.
std::vector<std::filesystem::path> files_in(const std::filesystem::path& folder,
                                            std::initializer_list<std::string_view> endings);

std::string number(std::size_t n);

std::string tiles(std::uint32_t x, std::uint32_t y);

/// The note of why an island cannot be turned, copied or taken out; empty if it can.
std::string use_note(sim::World::IslandUse use);

}  // namespace o1602::app
