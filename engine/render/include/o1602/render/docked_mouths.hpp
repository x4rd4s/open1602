// SPDX-License-Identifier: GPL-3.0-or-later
//
// A river mouth beside a dock (Open1602). The mouth's picture is a cliff with a waterfall that
// reaches over the tile behind it; where a dock stands there, rock and grass lay on the dock. Such a
// mouth is drawn from a copy of its picture without them, so that the dock ends in its own wall.
#pragma once

#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/render/sprite_source.hpp"

namespace o1602::render {

/// The river mouths on the beach (kind 24), as first sprite and count.
[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> mouth_sprites(
    const assets::BuildingTable& buildings);

/// Whether the beach behind a mouth lies up left on the screen (else up right), by the mouth's
/// rotation as seen: at 0 the sea lies down left, each further one turns it clockwise.
[[nodiscard]] constexpr bool beach_behind_left(std::uint32_t seen_rotation) noexcept {
    return seen_rotation % 2 == 0;
}

/// Atlas index of each mouth sprite's copy for a dock behind it.
using DockedMouthTable = std::unordered_map<std::uint32_t, std::uint32_t>;

/// The copies of `mouths` (mouth_sprites) of the terrain `terrain`, cut where the dock `dock` (a
/// sprite of the same terrain) stands on the beach behind.
class DockedMouthSource final : public SpriteSource {
public:
    DockedMouthSource(const SpriteSource& terrain, const std::vector<std::pair<std::uint32_t, std::uint32_t>>& mouths,
                      std::uint32_t dock);
    [[nodiscard]] std::uint32_t count() const override { return static_cast<std::uint32_t>(m_mouths.size()); }
    void size(std::uint32_t i, std::uint32_t& width, std::uint32_t& height) const override;
    bool pixels(std::uint32_t i, std::vector<std::uint8_t>& rgba) const override;
    /// Adds the copies to `table`: the terrain's sprites counted from `terrain_base`, this source's
    /// from `base`.
    void add_to(DockedMouthTable& table, std::uint32_t terrain_base, std::uint32_t base) const;

private:
    struct Mouth {
        std::uint32_t sprite = 0;
        std::uint32_t rotation = 0;  ///< as seen
    };
    const SpriteSource& m_terrain;
    std::vector<Mouth> m_mouths;
    std::uint32_t m_dock;
};

}  // namespace o1602::render
