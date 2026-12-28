// SPDX-License-Identifier: GPL-3.0-or-later
#include "minimap_picture.hpp"

#include <algorithm>
#include <utility>

namespace o1602::app {

void MinimapPicture::reset(std::uint32_t width, std::uint32_t height) {
    m_width = width;
    m_height = height;
    m_tiles.assign(std::size_t{width} * height, 0);
    m_colours = {Colour{}};
    m_changed.assign(height, true);
}

std::uint8_t MinimapPicture::index_of(const Colour& colour) {
    const auto it = std::find(m_colours.begin(), m_colours.end(), colour);
    if (it != m_colours.end()) {
        return static_cast<std::uint8_t>(it - m_colours.begin());
    }
    // shortcut: 256 colours, far more than land, water and every player's in two shades; two bytes a
    // tile when a map needs more.
    if (m_colours.size() < 256) {
        m_colours.push_back(colour);
    }
    return static_cast<std::uint8_t>(m_colours.size() - 1);
}

bool MinimapPicture::set(std::uint32_t x, std::uint32_t y, const Colour& colour) {
    std::uint8_t& tile = m_tiles[std::size_t{y} * m_width + x];
    if (m_colours[tile] == colour) {
        return false;
    }
    tile = index_of(colour);
    m_changed[y] = true;
    return true;
}

void MinimapPicture::shrink(std::uint32_t width, std::uint32_t height) {
    if (m_width == 0 || m_height == 0) {
        return;
    }
    if (width != m_small_w || height != m_small_h) {
        m_small_w = width;
        m_small_h = height;
        m_small.assign(std::size_t{width} * height * 4, 0);
        m_changed.assign(m_height, true);
    }
    // A tile lands on pixel (x * step) >> shift with the step in fixed point, cut off. A world
    // smaller than the parchment spreads each tile over the pixels up to the next one's. The
    // original's step has 8 bits of fraction; on a large world that cut-off step shrinks the land
    // towards the top left, away from the ships, the view frame and the clicks, which use the exact
    // scale (on 4000 tiles by up to 8 %), so Open1602 keeps 16 bits.
    constexpr unsigned kShift = 16U;
    const auto pixels_of = [](std::uint32_t tile, std::uint64_t step, std::uint32_t size) {
        const std::uint64_t first = (tile * step) >> kShift;
        const std::uint64_t end = std::max(first + 1, ((tile + 1) * step) >> kShift);
        return std::pair{static_cast<std::uint32_t>(std::min<std::uint64_t>(first, size)),
                         static_cast<std::uint32_t>(std::min<std::uint64_t>(end, size))};
    };
    const std::uint64_t step_x = (std::uint64_t{width} << kShift) / m_width;
    const std::uint64_t step_y = (std::uint64_t{height} << kShift) / m_height;
    std::vector<bool> rows(height, false);  // of pixels, made anew
    for (std::uint32_t y = 0; y < m_height; ++y) {
        const auto [first, end] = pixels_of(y, step_y, height);
        for (std::uint32_t py = first; m_changed[y] && py < end; ++py) {
            rows[py] = true;
        }
    }
    m_changed.assign(m_height, false);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> columns(m_width);
    for (std::uint32_t x = 0; x < m_width; ++x) {
        columns[x] = pixels_of(x, step_x, width);
    }
    const std::size_t pixels = std::size_t{width} * height;
    std::vector<std::int32_t> balance(pixels, 0);  // land tiles minus water tiles
    std::vector<std::uint8_t> colour(pixels, 0);   // of the last land tile
    for (std::uint32_t y = 0; y < m_height; ++y) {
        const auto [first, end] = pixels_of(y, step_y, height);
        for (std::uint32_t py = first; py < end; ++py) {
            if (!rows[py]) {
                continue;
            }
            const std::size_t row = std::size_t{py} * width;
            for (std::uint32_t x = 0; x < m_width; ++x) {
                const std::uint8_t tile = m_tiles[std::size_t{y} * m_width + x];
                const std::uint8_t kind = m_colours[tile][3];
                if (kind == 0) {
                    continue;  // the open sea
                }
                for (std::uint32_t px = columns[x].first; px < columns[x].second; ++px) {
                    if (kind == 255) {
                        ++balance[row + px];
                        colour[row + px] = tile;
                    } else {
                        --balance[row + px];
                    }
                }
            }
        }
    }
    for (std::uint32_t py = 0; py < height; ++py) {
        for (std::uint32_t px = 0; rows[py] && px < width; ++px) {
            const std::size_t o = std::size_t{py} * width + px;
            const Colour shown = balance[o] > 0 ? m_colours[colour[o]] : Colour{};
            std::copy(shown.begin(), shown.end(), m_small.begin() + static_cast<std::ptrdiff_t>(o * 4));
        }
    }
}

}  // namespace o1602::app
