// SPDX-License-Identifier: GPL-3.0-or-later
//
// Winter snow drawn by hand (Open1602) on the buildings whose walls share the colours of their roofs:
// the natives' and the pirates' (clay, thatch, planks) and many of the players' (slate, shingles,
// plaster in the shade). The snow of the others, found by the colours of their roofs (snow_on_roofs),
// would miss these roofs or run down the walls.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <vector>

namespace o1602::render {

/// One shape of the snow on a building's picture in one rotation. Its points are pixels of the
/// largest zoom level, counted from the upper left corner of the diamond of the building's back tile.
struct SnowShape {
    enum class Kind : std::uint8_t {
        Ground,  ///< the grass inside the outline, in shade too: under snow like the meadow's
        Area,    ///< snow all over the outline: a roof
        Bare,    ///< none inside the outline, nor of the shapes before it: what stands before a roof, a mossy wall
        Edge,    ///< snow along the line, `depth` pixels deep: the top of a wall, a beam, a stake
    };
    struct Point {
        std::int16_t x = 0;
        std::int16_t y = 0;
    };
    static constexpr std::size_t kMaxPoints = 20;
    static constexpr std::uint32_t kAllFrames = 0xFFFFFFFFU;

    constexpr SnowShape(std::uint32_t of, std::uint8_t r, Kind k, std::initializer_list<Point> line, float d = 0.0F,
                        std::uint32_t in = kAllFrames)
        : building(of), rotation(r), kind(k), count(static_cast<std::uint8_t>(line.size())), depth(d), frames(in) {
        std::copy(line.begin(), line.end(), points.begin());
    }

    std::uint32_t building;
    std::uint8_t rotation;
    Kind kind;
    std::uint8_t count;  ///< of `points`
    float depth;
    std::uint32_t frames;  ///< of the building's animation, a bit each (steady pictures only)
    std::array<Point, kMaxPoints> points{};
};

/// The snow drawn on the building with this id in `rotation`; empty: none drawn.
[[nodiscard]] std::span<const SnowShape> drawn_snow(std::uint32_t building, std::uint32_t rotation) noexcept;

/// How thick the snow of `shapes` lies on each pixel, 0 .. 1 (soft and uneven at its edges; -1: bare), either
/// that on the ground (`kind` Ground: the outlines alone) or that on the building, of a picture of
/// `width` x `height` at zoom level `zoom` whose upper left pixel is (left, top) from the points' origin.
/// With `rgba` (width * height * 4) given, transparent pixels are left at 0 unless bare
/// (something moving may show there). Shapes that are not in the animation's `frame` are left out.
[[nodiscard]] std::vector<float> snow_cover(std::span<const SnowShape> shapes, SnowShape::Kind kind, std::int32_t left,
                                            std::int32_t top, std::uint32_t width, std::uint32_t height,
                                            std::uint32_t zoom, std::span<const std::uint8_t> rgba = {},
                                            std::uint32_t frame = 0);

}  // namespace o1602::render
