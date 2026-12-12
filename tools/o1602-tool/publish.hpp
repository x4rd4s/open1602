// SPDX-License-Identifier: GPL-3.0-or-later
//
// o1602-tool: a file written whole under its name, beside nothing it did not create itself.

#pragma once

#include <cstdint>
#include <filesystem>
#include <span>

#include "annokit/core/result.hpp"

namespace o1602::tool {

/// Writes `data` to a staging file of its own in the folder of `out` (created exclusively under a
/// name no other file has), then moves it to `out` in one step: replacing a file there only with
/// `replace`, else refused when `out` exists. No other file is truncated or removed, also not an
/// input named like a staging file or linked to `out`.
annokit::core::Status publish_file(const std::filesystem::path& out, std::span<const std::uint8_t> data, bool replace);

}  // namespace o1602::tool
