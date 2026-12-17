// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/baked_shadow.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace o1602::render {

namespace {

constexpr std::uint32_t rgb(std::uint32_t r, std::uint32_t g, std::uint32_t b) noexcept {
    return (r << 16U) | (g << 8U) | b;
}

// The panel's ground under its buttons' shadows: darkened stone and parchment, dithered.
constexpr std::array kShadowColours{
    rgb(88, 80, 70),  rgb(111, 82, 57), rgb(90, 64, 26),    rgb(111, 107, 90),  rgb(87, 102, 68),   rgb(90, 94, 45),
    rgb(93, 107, 77), rgb(90, 88, 89),  rgb(62, 68, 41),    rgb(108, 111, 65),  rgb(107, 104, 107), rgb(89, 79, 80),
    rgb(85, 103, 80), rgb(61, 74, 63),  rgb(108, 123, 103), rgb(119, 119, 105), rgb(87, 99, 98)};
constexpr std::size_t kEdgePasses = 3;
constexpr std::size_t kSmallestPiece = 12;

}  // namespace

void clear_baked_shadow(std::vector<std::uint8_t>& rgba, std::uint32_t width, std::uint32_t height) {
    const std::size_t count = std::size_t{width} * height;
    if (count == 0 || rgba.size() < count * 4) {
        return;
    }
    const auto opaque = [&](std::size_t i) { return rgba[i * 4 + 3] != 0; };
    const auto shadow = [&](std::size_t i) {
        const std::uint32_t c = rgb(rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2]);
        return opaque(i) && std::find(kShadowColours.begin(), kShadowColours.end(), c) != kShadowColours.end();
    };
    const auto clear = [&](std::size_t i) { rgba[i * 4 + 3] = 0; };
    const auto at = [&](std::uint32_t x, std::uint32_t y) { return std::size_t{y} * width + x; };

    // From outside the picture through shadow pixels only.
    std::vector<bool> seen(count, false);
    std::vector<std::size_t> queue;
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t i = at(x, y);
            const bool border = x == 0 || y == 0 || x + 1 == width || y + 1 == height;
            if (!opaque(i) || (border && shadow(i))) {
                seen[i] = true;
                queue.push_back(i);
            }
        }
    }
    std::vector<std::size_t> reached;
    for (std::size_t q = 0; q < queue.size(); ++q) {
        const std::size_t i = queue[q];
        if (opaque(i)) {
            reached.push_back(i);
        }
        const auto x = static_cast<std::uint32_t>(i % width);
        const auto y = static_cast<std::uint32_t>(i / width);
        const auto visit = [&](std::size_t n) {
            if (!seen[n] && shadow(n)) {
                seen[n] = true;
                queue.push_back(n);
            }
        };
        if (x > 0) {
            visit(i - 1);
        }
        if (x + 1 < width) {
            visit(i + 1);
        }
        if (y > 0) {
            visit(i - width);
        }
        if (y + 1 < height) {
            visit(i + width);
        }
    }
    for (const std::size_t i : reached) {
        clear(i);
    }

    // Shadow pixels left at the edge: open on two sides or more.
    const auto open = [&](std::int64_t x, std::int64_t y) {
        return x < 0 || y < 0 || x >= width || y >= height ||
               !opaque(at(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)));
    };
    for (std::size_t pass = 0; pass < kEdgePasses; ++pass) {
        std::vector<std::size_t> edge;
        for (std::uint32_t y = 0; y < height; ++y) {
            for (std::uint32_t x = 0; x < width; ++x) {
                const std::int64_t sx = x;
                const std::int64_t sy = y;
                const int sides = static_cast<int>(open(sx - 1, sy)) + static_cast<int>(open(sx + 1, sy)) +
                                  static_cast<int>(open(sx, sy - 1)) + static_cast<int>(open(sx, sy + 1));
                if (shadow(at(x, y)) && sides >= 2) {
                    edge.push_back(at(x, y));
                }
            }
        }
        for (const std::size_t i : edge) {
            clear(i);
        }
    }

    // Loose pieces (8-connected) too small to be part of the picture.
    std::fill(seen.begin(), seen.end(), false);
    std::vector<std::size_t> piece;
    for (std::size_t start = 0; start < count; ++start) {
        if (seen[start] || !opaque(start)) {
            continue;
        }
        piece.assign(1, start);
        seen[start] = true;
        for (std::size_t p = 0; p < piece.size(); ++p) {
            const auto x = static_cast<std::int64_t>(piece[p] % width);
            const auto y = static_cast<std::int64_t>(piece[p] / width);
            for (std::int64_t dy = -1; dy <= 1; ++dy) {
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    if (open(x + dx, y + dy)) {
                        continue;
                    }
                    const std::size_t n = at(static_cast<std::uint32_t>(x + dx), static_cast<std::uint32_t>(y + dy));
                    if (!seen[n]) {
                        seen[n] = true;
                        piece.push_back(n);
                    }
                }
            }
        }
        if (piece.size() < kSmallestPiece) {
            for (const std::size_t i : piece) {
                clear(i);
            }
        }
    }
}

}  // namespace o1602::render
