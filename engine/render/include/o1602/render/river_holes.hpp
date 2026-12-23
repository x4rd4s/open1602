// SPDX-License-Identifier: GPL-3.0-or-later
//
// D-016 (assets/data_fixes.hpp): the original's pictures of the rivers have holes in the water
// through which the black background shows. They are closed with the colour beside them.
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/render/sprite_source.hpp"

namespace o1602::render {

/// The sprites whose holes are closed: the rivers' straight pieces and bends (kinds 16 and 17), as
/// first sprite and count, and a meadow, whose picture covers just a tile's ground.
struct RiverSprites {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> rivers;
    std::uint32_t meadow = 0;
};
[[nodiscard]] RiverSprites river_sprites(const assets::BuildingTable& buildings);

/// The sprites of `base`, the rivers without holes in the tile's ground, which is where the meadow
/// is opaque: each transparent pixel there takes the colour of the nearest one in its row or column.
class RiverHolesSource final : public SpriteSource {
public:
    RiverHolesSource(const SpriteSource& base, RiverSprites sprites) : m_base(base), m_sprites(std::move(sprites)) {}
    [[nodiscard]] std::uint32_t count() const override { return m_base.count(); }
    void size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const override {
        m_base.size(i, width, height);
    }
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override;
    [[nodiscard]] std::uint32_t colour_group(std::uint32_t i) const override { return m_base.colour_group(i); }

private:
    const SpriteSource& m_base;
    RiverSprites m_sprites;
};

}  // namespace o1602::render
