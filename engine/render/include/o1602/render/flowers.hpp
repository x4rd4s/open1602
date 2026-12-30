// SPDX-License-Identifier: GPL-3.0-or-later
//
// Flowers on the meadows in spring (Open1602, with the seasons): dense beside forests and rivers, a
// few one tile further, none on open land. They come up once the snow around them has melted, first
// as buds, and wither one after the other as summer comes (season_fade.hpp). Where they stand
// follows from the place alone, so every player sees the same ones in every rotation.
#pragma once

#include <cstdint>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/render/island_renderer.hpp"
#include "o1602/render/seasons.hpp"
#include "o1602/render/sprite_source.hpp"

namespace o1602::render {

/// The meadows of flowers repeat every so many tiles along both axes of the map.
inline constexpr std::uint32_t kFlowerPeriod = 16;
/// Steps in which a tile's flowers come up and wither; the last one is full bloom.
inline constexpr std::uint32_t kFlowerSteps = 5;
/// Pictures of a place: one per step, then the thin one (a tile further from forest and river).
inline constexpr std::uint32_t kFlowerPictures = kFlowerSteps + 1;

/// How far a flower picture lies from the meadow's: its left edge and its bottom.
struct FlowerOffset {
    std::int16_t x = 0;
    std::int16_t y = 0;
};

/// Where the flowers' pictures lie in the atlas.
struct FlowerTable {
    std::uint32_t first = 0;
    std::vector<FlowerOffset> offsets;  ///< per picture; empty: no flowers in this season
    std::vector<bool> drawn;            ///< per picture: whether it has any flower
    Season season = Season::Spring;     ///< they come up into spring, they wither into summer
    bool tropical = false;              ///< the tropics' blossoms: up into summer, withering into autumn

    /// The picture of world tile (x, y) at `step` (1 .. kFlowerSteps), `thin` or not.
    [[nodiscard]] static constexpr std::uint32_t picture(std::uint32_t x, std::uint32_t y, std::uint32_t step,
                                                         bool thin) noexcept {
        const std::uint32_t place = y % kFlowerPeriod * kFlowerPeriod + x % kFlowerPeriod;
        return place * kFlowerPictures + (thin ? kFlowerSteps : step - 1);
    }
};

/// The flowers' pictures for a zoom level. Those of the steps before full bloom are empty unless
/// `changing` (a change of season). `tropical`: the bright blossoms at the edge of the jungle, in the
/// rainy season, instead of the northern meadows' flowers.
class FlowerSource final : public SpriteSource {
public:
    FlowerSource(Zoom zoom, bool changing, bool tropical = false);
    [[nodiscard]] std::uint32_t count() const override { return static_cast<std::uint32_t>(m_pictures.size()); }
    void size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const override;
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override;
    /// The table with the pictures counted from this source's first at `base`.
    [[nodiscard]] FlowerTable table(std::uint32_t base, Season season) const;

private:
    struct Picture {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        FlowerOffset offset;
        std::vector<std::uint8_t> rgba;
    };
    bool m_tropical;
    std::vector<Picture> m_pictures;
};

/// Whether flowers grow on the building: the green meadows, not dry land, stones or packages' ground.
[[nodiscard]] bool flowers_grow_on(const assets::BuildingType& building) noexcept;
/// Whether flowers grow around the building: forest (not the fields, which are of its kind) and rivers.
[[nodiscard]] bool flowers_grow_beside(const assets::BuildingTable& buildings,
                                       const assets::BuildingType& building) noexcept;

/// The step of the flowers on world tile (x, y), 0 (none) .. kFlowerSteps, `progress` of the way
/// into `season`: in spring after the snow there is gone, in summer until they have withered. The `tropical` ones come
/// up into summer, when the rain has turned the grass green, and wither into autumn.
[[nodiscard]] std::uint32_t flower_step(Season season, float progress, std::uint32_t x, std::uint32_t y,
                                        bool tropical = false) noexcept;

}  // namespace o1602::render
