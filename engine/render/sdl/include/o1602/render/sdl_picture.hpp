// SPDX-License-Identifier: GPL-3.0-or-later
//
// Pictures larger than a texture can be: drawn part by part into one, each part read back.
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "annokit/core/result.hpp"

struct SDL_Renderer;

namespace o1602::render {

/// A picture of `width` x `height` pixels (opaque RGBA), each the mean of `shrink` x `shrink` drawn ones.
/// `draw` is called for each part, the drawn pixels (x, y, w, h) before they are shrunk, and draws them at
/// (0, 0) of the current render target, which is black.
/// `max_side`: the largest texture the renderer makes (0: unknown).
[[nodiscard]] annokit::core::Result<std::vector<std::uint8_t>> draw_in_parts(
    SDL_Renderer* renderer, std::int32_t width, std::int32_t height, std::int32_t shrink, std::int32_t max_side,
    const std::function<void(std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h)>& draw);

}  // namespace o1602::render
