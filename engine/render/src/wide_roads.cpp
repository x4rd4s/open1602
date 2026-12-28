// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/wide_roads.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

#include "o1602/assets/game_data.hpp"

namespace o1602::render {

namespace {

/// The pieces of a road's KreuzBase family, in the order of its records.
enum Piece : std::int32_t { kStraight = 0, kCurve = 1, kTee = 2, kCross = 3 };

constexpr std::uint32_t kAllCorners = 15;

/// A straight dirt road across the tile, from side to side as 0 to 1: grass and the first track to
/// kTrackEnd, a strip of grass, the second track with the earth beside it, grass again.
constexpr double kTrackEnd = 0.40;
constexpr double kGrassBegin = 0.44;
constexpr double kGrassEnd = 0.55;
constexpr double kEarthBegin = 0.56;
constexpr double kSecondTrackBegin = 0.61;
constexpr double kEarthEnd = 0.80;

/// A pixel's place on its tile: how far it is from each side (0 upper right, then clockwise), a whole
/// tile being `unit`, and the corner nearest to it.
struct Place {
    std::int32_t unit;
    std::array<std::int32_t, 4> from_side;
    std::uint32_t corner;

    Place(std::int32_t x, std::int32_t y, std::int32_t width) : unit(2 * width) {
        const std::int32_t u = 2 * (2 * y + 1) + 2 * x + 1 - width;    // from the upper left side
        const std::int32_t v = 2 * (2 * y + 1) - (2 * x + 1 - width);  // from the upper right side
        from_side = {v, unit - u, unit - v, u};
        const bool right = 2 * u >= unit;
        const bool down = 2 * v >= unit;
        corner = right ? (down ? 1U : 0U) : (down ? 2U : 3U);
    }
    /// How far it is from a side, a whole tile being 1.
    [[nodiscard]] double from(std::uint32_t side) const { return static_cast<double>(from_side[side]) / unit; }
    /// Whether it lies where a piece has the post or the grass of its nearest corner.
    [[nodiscard]] bool at_corner() const {
        return 4 * from_side[corner] <= unit && 4 * from_side[(corner + 1) & 3U] <= unit;
    }
};

std::size_t pixel_at(std::int32_t x, std::int32_t y, std::int32_t width) {
    return static_cast<std::size_t>(std::int64_t{y} * width + x) * 4;
}

void copy_pixel(const std::vector<std::uint8_t>& from, std::size_t at, std::vector<std::uint8_t>& to, std::size_t put) {
    // The tile's outline stays, so that the ground does not show between the tiles.
    if (from[at + 3] != 0 && to[put + 3] != 0) {
        std::copy_n(from.begin() + static_cast<std::ptrdiff_t>(at), 4, to.begin() + static_cast<std::ptrdiff_t>(put));
    }
}

std::uint32_t scatter(std::uint32_t x, std::uint32_t y, std::uint32_t salt) {
    std::uint32_t n = x * 73856093U ^ y * 19349663U ^ salt * 83492791U;
    n = (n ^ n >> 13U) * 0x5BD1E995U;
    return n ^ n >> 15U;
}

/// 0 .. 1.
double scatter_unit(std::uint32_t x, std::uint32_t y, std::uint32_t salt) {
    return scatter(x, y, salt) % 1024U / 1024.0;
}

/// Soft patches over a tile, 0 .. 1: values on a grid of `across_u` x `across_v` cells, smooth in
/// between. `u` and `v` run along the tile's sides, 0 .. 1. All looks agree along the tile's sides, so
/// the patches run on from tile to tile.
double patches(double u, double v, std::uint32_t across_u, std::uint32_t across_v, std::uint32_t look,
               std::uint32_t salt) {
    const double gu = std::clamp(u, 0.0, 0.999) * across_u;
    const double gv = std::clamp(v, 0.0, 0.999) * across_v;
    const auto i = static_cast<std::uint32_t>(gu);
    const auto j = static_cast<std::uint32_t>(gv);
    const auto smooth = [](double t) { return t * t * (3.0 - 2.0 * t); };
    const double fu = smooth(gu - i);
    const double fv = smooth(gv - j);
    const auto value = [&](std::uint32_t a, std::uint32_t b) {
        a %= across_u;
        b %= across_v;
        return scatter_unit(a, b, salt * kRoadLooks + (a == 0 || b == 0 ? 0 : look));
    };
    return (value(i, j) * (1.0 - fu) + value(i + 1, j) * fu) * (1.0 - fv) +
           (value(i, j + 1) * (1.0 - fu) + value(i + 1, j + 1) * fu) * fv;
}

/// Which piece of its family a road is, -1 for none.
std::int32_t piece_of(const assets::BuildingType& road) {
    const std::int64_t piece = std::int64_t{road.record} - road.kreuz_base;
    return road.kind == assets::kind::kRoad && road.kreuz_base > 0 && road.size_x == 1 && road.size_y == 1 &&
                   piece >= kStraight && piece <= kCross
               ? static_cast<std::int32_t>(piece)
               : -1;
}

}  // namespace

std::uint32_t road_look(std::uint32_t x, std::uint32_t y) {
    return scatter(x, y, 0) % kRoadLooks;
}

std::uint32_t open_road_corners(const assets::BuildingType& road, std::uint32_t seen_rotation) {
    const std::uint32_t turn = seen_rotation & 3U;
    switch (piece_of(road)) {
        case kCurve:
            return 1U << turn;
        case kTee:
            return 1U << turn | 1U << ((turn + 1) & 3U);
        case kCross:
            return kAllCorners;
        default:
            return 0;
    }
}

std::vector<RoadPiece> road_pieces(const assets::BuildingTable& buildings) {
    std::vector<RoadPiece> out;
    for (const assets::BuildingType& road : buildings.types()) {
        const std::int32_t piece = piece_of(road);
        if (piece <= kStraight) {
            continue;
        }
        const auto base = static_cast<std::uint32_t>(road.kreuz_base);
        const assets::BuildingType* straight = buildings.by_record(base);
        const assets::BuildingType* cross = buildings.by_record(base + kCross);
        if (straight == nullptr || cross == nullptr || piece_of(*straight) != kStraight || piece_of(*cross) != kCross) {
            continue;
        }
        for (std::uint32_t turn = 0; turn < (road.rotate != 0 ? 4U : 1U); ++turn) {
            RoadPiece p;
            p.sprite = road.gfx + turn * road.rotate;
            p.corners = open_road_corners(road, turn);
            p.cross = cross->gfx;
            for (std::uint32_t side = 0; side < 4; ++side) {
                // A side with an arm has an open corner next to it.
                p.closed |= (p.corners & (1U << side | 1U << ((side + 3) & 3U))) == 0 ? 1U << side : 0U;
            }
            p.tee = piece == kTee;
            if (straight->id == assets::id::kRoadDirt) {
                p.track = straight->gfx + (p.tee && (p.closed & 5U) == 0 ? straight->rotate : 0U);
            }
            out.push_back(p);
        }
    }
    return out;
}

WideRoadSource::WideRoadSource(const SpriteSource& terrain, const std::vector<RoadPiece>& pieces) : m_terrain(terrain) {
    for (const RoadPiece& piece : pieces) {
        if (piece.sprite >= terrain.count()) {
            continue;
        }
        for (std::uint32_t filled = 1; filled <= kAllCorners; ++filled) {
            if ((filled & ~piece.corners) == 0) {
                for (std::uint32_t look = 0; look < (piece.track != 0 ? kRoadLooks : 1U); ++look) {
                    m_copies.push_back({piece, filled, look});
                }
            }
        }
    }
}

void WideRoadSource::size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const {
    width = 0;
    height = 0;
    if (i < count()) {
        m_terrain.size(m_copies[i].piece.sprite, width, height);
    }
}

bool WideRoadSource::pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const {
    if (i >= count() || !m_terrain.pixels(m_copies[i].piece.sprite, rgba)) {
        return false;
    }
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    size(i, width, height);
    const Copy& copy = m_copies[i];
    if (copy.piece.track != 0) {
        level(copy, static_cast<std::int32_t>(width), static_cast<std::int32_t>(height), rgba);
    } else {
        pave(copy, static_cast<std::int32_t>(width), static_cast<std::int32_t>(height), rgba);
    }
    return true;
}

bool WideRoadSource::same_size(std::uint32_t sprite, std::int32_t width, std::int32_t height,
                               std::vector<std::uint8_t>& rgba) const {
    if (sprite >= m_terrain.count()) {
        return false;
    }
    std::uint32_t w = 0;
    std::uint32_t h = 0;
    m_terrain.size(sprite, w, h);
    return std::int64_t{w} == width && std::int64_t{h} == height && m_terrain.pixels(sprite, rgba);
}

void WideRoadSource::pave(const Copy& copy, std::int32_t width, std::int32_t height,
                          std::vector<std::uint8_t>& rgba) const {
    std::vector<std::uint8_t> cross;
    if (!same_size(copy.piece.cross, width, height, cross)) {
        return;  // a package's picture of another size: the piece stays as it is
    }
    const std::int32_t step = width / 8;
    for (std::int32_t y = 0; y < height; ++y) {
        for (std::int32_t x = 0; x < width; ++x) {
            const Place place(x, y, width);
            if ((copy.filled & 1U << place.corner) == 0 || !place.at_corner()) {
                continue;
            }
            // From a quarter of a tile further in along both sides.
            constexpr std::int32_t kInwards[4][2] = {{-2, 0}, {0, -1}, {2, 0}, {0, 1}};
            const std::int32_t from_x = x + kInwards[place.corner][0] * step;
            const std::int32_t from_y = y + kInwards[place.corner][1] * step;
            if (from_x >= 0 && from_x < width && from_y >= 0 && from_y < height) {
                copy_pixel(cross, pixel_at(from_x, from_y, width), rgba, pixel_at(x, y, width));
            }
        }
    }
}

void WideRoadSource::level(const Copy& copy, std::int32_t width, std::int32_t height,
                           std::vector<std::uint8_t>& rgba) const {
    const RoadPiece& piece = copy.piece;
    std::vector<std::uint8_t> track;
    if (!same_size(piece.track, width, height, track)) {
        return;  // a package's picture of another size: the piece stays as it is
    }
    // Pairs of pixels side by side of the straight piece, as coarse as the picture's own grain: its
    // earth from dark to light, and its grass.
    const bool along_v = piece.tee && (piece.closed & 5U) == 0;  // which way the straight piece lies
    std::vector<std::size_t> earth;
    std::vector<std::size_t> grass;
    for (std::int32_t y = 0; y < height; ++y) {
        for (std::int32_t x = 0; x + 1 < width; ++x) {
            const std::size_t pixel = pixel_at(x, y, width);
            if (track[pixel + 3] == 0 || track[pixel + 7] == 0) {
                continue;
            }
            const double across = Place(x, y, width).from(along_v ? 3 : 0);
            // Earth is red rather than green, also where snow lies beside it.
            const auto red = [&](std::size_t at) { return track[at] >= track[at + 1] && track[at] >= track[at + 2]; };
            if (across >= kEarthBegin && across <= kEarthEnd && red(pixel) && red(pixel + 4)) {
                earth.push_back(pixel);
            } else if (across >= kGrassBegin && across <= kGrassEnd) {
                grass.push_back(pixel);
            }
        }
    }
    if (earth.empty() || grass.empty()) {
        return;
    }
    const auto light = [&](std::size_t at) {
        return 3 * (track[at] + track[at + 4]) + 6 * (track[at + 1] + track[at + 5]) + track[at + 2] + track[at + 6];
    };
    std::stable_sort(earth.begin(), earth.end(), [&](std::size_t a, std::size_t b) { return light(a) < light(b); });
    // A T whose corners are both filled is a lane along the road's side: it has both tracks.
    const bool lane = piece.tee && copy.filled == piece.corners;
    for (std::int32_t y = 0; y < height; ++y) {
        for (std::int32_t x = 0; x < width; ++x) {
            const Place place(x, y, width);
            const std::size_t pixel = pixel_at(x, y, width);
            const double u = place.from(3);
            const double v = place.from(0);
            double from_closed = 1.0;
            for (std::uint32_t side = 0; side < 4; ++side) {
                if ((piece.closed & 1U << side) != 0) {
                    from_closed = std::min(from_closed, place.from(side));
                }
            }
            const double ragged = (patches(u, v, 4, 4, copy.look, 1) - 0.5) * 0.14;  // the tracks' edge
            if (from_closed < kTrackEnd + ragged ||
                (lane && from_closed > kSecondTrackBegin + ragged / 2 && from_closed < kEarthEnd + ragged / 2)) {
                if (piece.tee) {
                    copy_pixel(track, pixel, rgba, pixel);
                }
                continue;
            }
            if ((piece.corners & ~copy.filled & 1U << place.corner) != 0 && place.at_corner()) {
                continue;
            }
            const auto px = static_cast<std::uint32_t>(x / 2);
            const auto py = static_cast<std::uint32_t>(y);
            const double grain = scatter_unit(px, py, copy.look);
            std::size_t from = 0;
            if (patches(u, v, 4, 4, copy.look, 2) > 0.82 && grain < 0.75) {
                from = grass[scatter(px, py, 5) % grass.size()];
            } else {
                // In a lane the patches are drawn out along the road.
                const double patch =
                    lane ? patches(u, v, along_v ? 7 : 2, along_v ? 2 : 7, copy.look, 3)
                         : 0.6 * patches(u, v, 3, 3, copy.look, 3) + 0.4 * patches(u, v, 6, 6, copy.look, 4);
                const double shade = std::clamp((patch - 0.5) * 1.2 + 0.5 + (grain - 0.5) * 0.8, 0.0, 0.999);
                from = earth[static_cast<std::size_t>(shade * static_cast<double>(earth.size()))];
            }
            copy_pixel(track, from + static_cast<std::size_t>(x % 2) * 4, rgba, pixel);
        }
    }
}

void WideRoadSource::add_to(WideRoadTable& table, std::uint32_t terrain_base, std::uint32_t base) const {
    for (std::uint32_t i = 0; i < count(); ++i) {
        table.copies.emplace(
            WideRoadTable::key(terrain_base + m_copies[i].piece.sprite, m_copies[i].filled, m_copies[i].look),
            base + i);
    }
}

}  // namespace o1602::render
