// SPDX-License-Identifier: GPL-3.0-or-later
//
// Roads side by side (Open1602). A curve, T or cross piece ends in a post or a tuft of grass at the
// corner between two of its arms; where the roads around that corner fill a square of 2 x 2 tiles,
// these lay in the middle of the road. Such a piece is drawn from a copy of its picture with the
// road's surface there, so that parallel roads make one wide road with a border only outside.
#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/render/sprite_source.hpp"

namespace o1602::render {

/// The corners of a tile as seen, clockwise from the right one on the screen (between the arms to the
/// upper right and the lower right): corner i is bit 1 << i, and the tile across it lies at
/// kRoadCorners[i] from this one, in view tiles.
struct RoadCorner {
    std::int32_t dx = 0;
    std::int32_t dy = 0;
};
inline constexpr RoadCorner kRoadCorners[4] = {{1, -1}, {1, 1}, {-1, 1}, {-1, -1}};

/// The corners between two arms of a road tile's piece, turned to `seen_rotation`; 0 for a straight
/// one and for what is no road that fits itself to its neighbours.
[[nodiscard]] std::uint32_t open_road_corners(const assets::BuildingType& road, std::uint32_t seen_rotation);

/// One piece of a road that has corners between its arms, with the pictures its copies are made of.
struct RoadPiece {
    std::uint32_t sprite = 0;
    std::uint32_t corners = 0;  ///< open_road_corners
    std::uint32_t closed = 0;   ///< bits of the sides without an arm: 0 upper right, then clockwise
    std::uint32_t cross = 0;    ///< the road's cross, whose middle is the paved road's surface
    /// The dirt road: its straight piece, along the closed side of a T; else 0. Its pictures are full
    /// of wheel tracks with grass between them, which would cross on every tile of a wide road: there
    /// the tracks only run along its sides, and the rest is bare earth in the straight piece's colours.
    std::uint32_t track = 0;
    bool tee = false;
};
[[nodiscard]] std::vector<RoadPiece> road_pieces(const assets::BuildingTable& buildings);

/// The dirt road's copies come in this many looks, so that its earth does not repeat on every tile.
inline constexpr std::uint32_t kRoadLooks = 4;

/// The look of the road at world tile (x, y).
[[nodiscard]] std::uint32_t road_look(std::uint32_t x, std::uint32_t y);

/// Atlas index of a road sprite's copy with the surface at some of its corners.
struct WideRoadTable {
    std::unordered_map<std::uint32_t, std::uint32_t> copies;  ///< by key()

    [[nodiscard]] static constexpr std::uint32_t key(std::uint32_t sprite, std::uint32_t corners,
                                                     std::uint32_t look = 0) noexcept {
        return sprite << 6U | look << 4U | corners;
    }
    [[nodiscard]] static constexpr std::uint32_t sprite_of(std::uint32_t key) noexcept { return key >> 6U; }
    /// The key of the same copy of another sprite.
    [[nodiscard]] static constexpr std::uint32_t with_sprite(std::uint32_t key, std::uint32_t sprite) noexcept {
        return sprite << 6U | (key & 63U);
    }
    /// The sprite to draw for `sprite` with these corners filled; itself without a copy.
    [[nodiscard]] std::uint32_t sprite(std::uint32_t sprite, std::uint32_t corners, std::uint32_t look = 0) const {
        auto it = copies.find(key(sprite, corners, look));
        if (it == copies.end()) {
            it = copies.find(key(sprite, corners));  // the paved road has one look
        }
        return it != copies.end() ? it->second : sprite;
    }
};

/// The copies of `pieces` (road_pieces) of the terrain `terrain`, one for each set of their corners
/// (the dirt road's in kRoadLooks looks).
class WideRoadSource final : public SpriteSource {
public:
    WideRoadSource(const SpriteSource& terrain, const std::vector<RoadPiece>& pieces);
    [[nodiscard]] std::uint32_t count() const override { return static_cast<std::uint32_t>(m_copies.size()); }
    void size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const override;
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override;
    /// Adds the copies to `table`: the terrain's sprites counted from `terrain_base`, this source's
    /// from `base`.
    void add_to(WideRoadTable& table, std::uint32_t terrain_base, std::uint32_t base) const;

private:
    struct Copy {
        RoadPiece piece;
        std::uint32_t filled = 0;  ///< the corners with the surface
        std::uint32_t look = 0;
    };
    /// The paved road's copy: its surface over the filled corners of `rgba`, the piece's picture.
    void pave(const Copy& copy, std::int32_t width, std::int32_t height, std::vector<std::uint8_t>& rgba) const;
    /// The dirt road's copy: uneven earth with a few tufts of grass, but for the tracks and the grass
    /// at its closed sides and the corners that stay.
    void level(const Copy& copy, std::int32_t width, std::int32_t height, std::vector<std::uint8_t>& rgba) const;
    /// The pixels of terrain sprite `sprite`, nothing if it is not of this size.
    [[nodiscard]] bool same_size(std::uint32_t sprite, std::int32_t width, std::int32_t height,
                                 std::vector<std::uint8_t>& rgba) const;

    const SpriteSource& m_terrain;
    std::vector<Copy> m_copies;
};

}  // namespace o1602::render
