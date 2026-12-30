// SPDX-License-Identifier: GPL-3.0-or-later
//
// All sprites of a sheet decoded once and packed into a few large pages. The GPU backend uploads
// the pages as textures; the software rasterizer blits from them. Packing is done on the CPU
// without any platform dependency, so it is covered by the tests.
//
// A page is RGBA8, or, where the caller asks for it, one byte per pixel with a palette: the
// sprites of the original use nothing but the game's palette, tinted ones a few colours more, and
// such a page takes a quarter of the memory, in main memory and as a texture.
#pragma once

#include <atomic>
#include <cstdint>
#include <span>
#include <vector>

#include "annokit/core/result.hpp"

#include "o1602/assets/palette.hpp"
#include "o1602/assets/sprite_sheet.hpp"
#include "o1602/render/island_renderer.hpp"
#include "o1602/render/sprite_source.hpp"

namespace o1602::render {

struct AtlasRect {
    std::uint16_t page = 0;
    std::uint16_t x = 0;
    std::uint16_t y = 0;
    std::uint16_t width = 0;  ///< 0 = sprite missing or empty
    std::uint16_t height = 0;

    [[nodiscard]] bool empty() const noexcept { return width == 0 || height == 0; }
};

/// A page of the atlas: as wide as SpriteAtlas::page_size() and as high as its sprites need, that
/// size at most. An indexed page holds one byte per pixel, the place of the pixel's colour in its
/// palette.
struct AtlasPage {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool indexed = false;
    std::uint16_t palette = 0;         ///< of an indexed page: which of SpriteAtlas::palettes()
    std::vector<std::uint8_t> pixels;  ///< row major, RGBA8 or one index per pixel

    [[nodiscard]] std::size_t pixel_bytes() const noexcept { return indexed ? 1 : 4; }
};

class SpriteAtlas {
public:
    /// Decodes every sprite and packs them with a shelf packer (tallest first) into square pages
    /// of `page_size` pixels. One pixel of padding keeps linear filtering from bleeding.
    static annokit::core::Result<SpriteAtlas> build(const assets::SpriteSheet& sheet, const assets::Palette& palette,
                                                    std::uint32_t page_size = 2048);

    /// Several sheets in one atlas (e.g. STADTFLD.BSH and SHIP.BSH), so sprites of all of them can
    /// be drawn in one batch. Sprite i of sheet k has the index sheet_base(k) + i.
    static annokit::core::Result<SpriteAtlas> build(std::span<const assets::SpriteSheet* const> sheets,
                                                    const assets::Palette& palette, std::uint32_t page_size = 2048);

    /// General form: sprites from any sources (original sheets, reduced sheets, mod images). Stops
    /// with an error once `cancel` is set. With `indexed_colours` (e.g. the game's palette, the
    /// first 255 different ones count) the sprites go to indexed pages: one that is opaque in
    /// these colours only to a page of the first palette, one with other colours to a page of a
    /// further palette that has or takes them. Only a sprite with translucent pixels or more than
    /// 255 colours goes to an RGBA page, as every sprite does without `indexed_colours`.
    static annokit::core::Result<SpriteAtlas> build(std::span<const SpriteSource* const> sources,
                                                    std::uint32_t page_size = 2048,
                                                    const std::atomic<bool>* cancel = nullptr,
                                                    std::span<const assets::Rgba> indexed_colours = {});

    /// Builds a base atlas whose first `reserved_sprites` sprite indices [0, reserved_sprites) are
    /// left empty (sheet_base(0) == 0), to be populated on seasonal pages by build_overlay().
    static annokit::core::Result<SpriteAtlas> build_static(std::uint32_t reserved_sprites,
                                                           std::span<const SpriteSource* const> sources,
                                                           std::uint32_t page_size = 2048,
                                                           const std::atomic<bool>* cancel = nullptr,
                                                           std::span<const assets::Rgba> indexed_colours = {});

    /// Builds a complete atlas atop `base`: keeps `base`'s static rects, page headers and palettes
    /// (without copying static page pixels) and packs `leading` into [0, leading->count()) and
    /// `trailing` after `base`'s sprites onto new pages starting at base.pages().size().
    static annokit::core::Result<SpriteAtlas> build_overlay(const SpriteAtlas& base, const SpriteSource* leading,
                                                            std::span<const SpriteSource* const> trailing,
                                                            const std::atomic<bool>* cancel = nullptr,
                                                            std::span<const assets::Rgba> indexed_colours = {});

    /// Same as build_overlay(const SpriteAtlas&, ...), moving `base`'s static page pixels intact
    /// into the returned atlas (used on the initial full build).
    static annokit::core::Result<SpriteAtlas> build_overlay(SpriteAtlas&& base, const SpriteSource* leading,
                                                            std::span<const SpriteSource* const> trailing,
                                                            const std::atomic<bool>* cancel = nullptr,
                                                            std::span<const assets::Rgba> indexed_colours = {});

    /// Copies rects, page headers (without pixel data), palettes and sheet bases for reuse with
    /// build_overlay().
    [[nodiscard]] SpriteAtlas clone_layout() const;

    /// Pages and palettes belonging to the static base (0 for a plain build()).
    [[nodiscard]] std::size_t static_page_count() const noexcept { return m_static_pages; }
    [[nodiscard]] std::size_t static_palette_count() const noexcept { return m_static_palettes; }

    /// First sprite index of a sheet given to build().
    [[nodiscard]] std::uint32_t sheet_base(std::size_t sheet) const noexcept {
        return sheet < m_sheet_bases.size() ? m_sheet_bases[sheet] : 0;
    }
    [[nodiscard]] std::size_t sheet_count() const noexcept { return m_sheet_bases.size(); }

    [[nodiscard]] std::size_t sprite_count() const noexcept { return m_rects.size(); }
    [[nodiscard]] const AtlasRect& rect(std::uint32_t sprite) const noexcept {
        return sprite < m_rects.size() ? m_rects[sprite] : m_missing;
    }
    [[nodiscard]] const std::vector<AtlasPage>& pages() const noexcept { return m_pages; }
    /// The palettes of the indexed pages, 256 colours at most each; the first colour of each is
    /// the transparent one. Empty without such pages.
    [[nodiscard]] const std::vector<std::vector<assets::Rgba>>& palettes() const noexcept { return m_palettes; }
    [[nodiscard]] std::uint32_t page_size() const noexcept { return m_page_size; }
    [[nodiscard]] std::int32_t max_sprite_width() const noexcept { return m_max_width; }
    [[nodiscard]] std::int32_t max_sprite_height() const noexcept { return m_max_height; }

    /// Adds sprites that show the same pictures as the `count` from `first` on, without new pixels;
    /// returns the first one's index.
    std::uint32_t append_copies(std::uint32_t first, std::uint32_t count);
    /// The same for the pictures of the `count` sprites from `first` on, those of `others` where they
    /// are empty.
    std::uint32_t append_copies(std::uint32_t first, std::uint32_t others, std::uint32_t count);
    /// Whether two sprites have the same size and pixels (before drop_pixels).
    [[nodiscard]] bool same_picture(std::uint32_t a, std::uint32_t b) const;

    /// Frees the pixels of the first `pages` pages (e.g. after uploading them to the GPU); rects and sizes stay
    /// valid.
    void drop_pixels(std::size_t pages = SIZE_MAX) noexcept;

private:
    std::vector<AtlasRect> m_rects;
    std::vector<AtlasPage> m_pages;
    std::vector<std::vector<assets::Rgba>> m_palettes;
    std::vector<std::uint32_t> m_sheet_bases;
    AtlasRect m_missing{};
    std::uint32_t m_page_size = 0;
    std::int32_t m_max_width = 0;
    std::int32_t m_max_height = 0;
    std::size_t m_static_pages = 0;
    std::size_t m_static_palettes = 0;
};

/// Draws the commands into `target` (RGBA8, already sized), with the target's top left corner at
/// (origin_x, origin_y) in command coordinates. Fully transparent atlas pixels are skipped.
void blit_draw_list(const std::vector<DrawCommand>& commands, const SpriteAtlas& atlas, RgbaImage& target,
                    std::int32_t origin_x, std::int32_t origin_y);

}  // namespace o1602::render
