// SPDX-License-Identifier: GPL-3.0-or-later
//
// The minimap's picture: a colour per tile of the world, shrunk to the minimap's pixels. It takes a
// byte per tile and shrinks only the rows that changed, so that a world of 4000 x 4000 tiles costs
// 16 MB and little time a refresh.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace o1602::app {

class MinimapPicture {
public:
    /// Red, green, blue and what the tile is: 0 the open sea, 1 an island's water, 255 land.
    using Colour = std::array<std::uint8_t, 4>;

    /// A world of `width` x `height` tiles, all open sea.
    void reset(std::uint32_t width, std::uint32_t height);
    /// Returns whether the tile had another colour.
    bool set(std::uint32_t x, std::uint32_t y, const Colour& colour);
    [[nodiscard]] const Colour& at(std::uint32_t x, std::uint32_t y) const {
        return m_colours[m_tiles[std::size_t{y} * m_width + x]];
    }

    /// Brings small() up to date, at `width` x `height` pixels. As the original: a pixel shows land when
    /// more of its island tiles are land than water (the open sea does not count), in the colour of
    /// its last land tile.
    void shrink(std::uint32_t width, std::uint32_t height);
    /// RGBA, clear where no land is.
    [[nodiscard]] const std::vector<std::uint8_t>& small() const noexcept { return m_small; }

private:
    [[nodiscard]] std::uint8_t index_of(const Colour& colour);

    std::uint32_t m_width = 0;
    std::uint32_t m_height = 0;
    std::vector<std::uint8_t> m_tiles;  ///< by tile: its colour in m_colours
    std::vector<Colour> m_colours{Colour{}};
    std::vector<bool> m_changed;  ///< by row of tiles: since the last shrink()
    std::uint32_t m_small_w = 0;
    std::uint32_t m_small_h = 0;
    std::vector<std::uint8_t> m_small;
};

}  // namespace o1602::app
