// SPDX-License-Identifier: GPL-3.0-or-later
//
// Windows marked by hand (Open1602) on the pirates' buildings: theirs are too large, too narrow or in
// walls too dark for the rules of find_windows, which would also take shadows on them for glass.
#pragma once

#include <cstdint>
#include <span>

namespace o1602::render {

/// A window on a building's picture in one rotation: the pixels in its box that are no brighter than
/// `max_value`. In pixels of the largest zoom level, counted from the upper left corner of the
/// diamond of the building's back tile, as SnowShape.
struct DrawnWindow {
    std::uint32_t building;
    std::uint8_t rotation;
    std::int16_t x;
    std::int16_t y;
    std::uint8_t width;
    std::uint8_t height;
    std::uint8_t max_value = 28;  ///< of the brightest channel, 0 .. 255: dark glass
};

/// The windows drawn on the building with this id in `rotation`; empty: none drawn.
[[nodiscard]] std::span<const DrawnWindow> drawn_windows(std::uint32_t building, std::uint32_t rotation) noexcept;

}  // namespace o1602::render
