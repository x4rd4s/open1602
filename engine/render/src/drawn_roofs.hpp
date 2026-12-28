// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <span>

#include "o1602/render/drawn_snow.hpp"

namespace o1602::render {

/// The roofs of the players' buildings under snow, sorted by building and rotation (part of drawn_snow).
[[nodiscard]] std::span<const SnowShape> drawn_roofs() noexcept;

}  // namespace o1602::render
