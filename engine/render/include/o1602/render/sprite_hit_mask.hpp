// SPDX-License-Identifier: GPL-3.0-or-later
//
// Which pixels of a sprite are visible, one bit per pixel, kept after the atlas pixels went to the
// GPU (SpriteAtlas::drop_pixels). Buildings and units are picked by the visible pixel under the
// mouse, the one drawn last winning, as in the original (reads an ID per
// screen pixel that the renderer writes with the figure).
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "o1602/render/island_renderer.hpp"
#include "o1602/render/sprite_atlas.hpp"

namespace o1602::render {

class SpriteHitMask {
public:
    /// Maps a contiguous range of sprites to a range in the base mask (e.g. seasonal copies that
    /// keep the same visible pixels as the terrain sheet).
    struct Alias {
        std::uint32_t first = 0;         ///< first aliased sprite index
        std::uint32_t count = 0;         ///< number of aliased sprites
        std::uint32_t target_first = 0;  ///< first target sprite index in the base mask
        std::uint32_t repeat = 1;        ///< consecutive sprites sharing each target (e.g. dock variants)
    };

    SpriteHitMask() = default;

    /// Masks of sprites [first, atlas.sprite_count()); the game keeps all (first = 0): buildings
    /// are picked by their pixels as units are. Needs the atlas pixels.
    static SpriteHitMask build(const SpriteAtlas& atlas, std::uint32_t first,
                               const std::atomic<bool>* cancel = nullptr);

    /// Masks of sprites [first, last) (clamped to atlas.sprite_count()).
    static SpriteHitMask build_range(const SpriteAtlas& atlas, std::uint32_t first, std::uint32_t last,
                                     const std::atomic<bool>* cancel = nullptr);

    /// Shares `base` for sprites [base->first(), base->end()) and builds masks only for
    /// [base->end(), atlas.sprite_count()), skipping ranges covered by `aliases`.
    static SpriteHitMask build_overlay(std::shared_ptr<const SpriteHitMask> base, const SpriteAtlas& atlas,
                                       std::vector<Alias> aliases, const std::atomic<bool>* cancel = nullptr);

    /// Whether pixel (x, y) of the sprite (from its top left corner) is visible. Outside the sprite:
    /// false; sprites without a mask count as visible in their whole rectangle.
    [[nodiscard]] bool visible(std::uint32_t sprite, std::int32_t x, std::int32_t y) const noexcept;

    [[nodiscard]] std::uint32_t first() const noexcept { return m_first; }
    [[nodiscard]] std::uint32_t end() const noexcept { return m_first + static_cast<std::uint32_t>(m_entries.size()); }
    [[nodiscard]] std::size_t bytes() const noexcept {
        return m_bits.size() * sizeof(std::uint64_t) + (m_base ? m_base->bytes() : 0);
    }

private:
    struct Entry {
        std::uint64_t bit = 0;  ///< first bit of the sprite in m_bits
        std::uint16_t width = 0;
        std::uint16_t height = 0;
    };
    std::shared_ptr<const SpriteHitMask> m_base;
    std::vector<Alias> m_aliases;
    std::uint32_t m_first = 0;
    std::vector<Entry> m_entries;
    std::vector<std::uint64_t> m_bits;
};

/// Screen-independent rectangle of a draw command in command coordinates: left, top, width,
/// height (cut rows left out); nothing for an empty sprite or an overlay.
[[nodiscard]] std::optional<std::array<std::int32_t, 4>> command_bounds(const DrawCommand& command,
                                                                        const SpriteAtlas& atlas);

/// Whether point (x, y) in command coordinates hits a visible pixel of the command's sprite.
[[nodiscard]] bool command_hit(const DrawCommand& command, const SpriteAtlas& atlas, const SpriteHitMask& mask,
                               std::int32_t x, std::int32_t y);

}  // namespace o1602::render
