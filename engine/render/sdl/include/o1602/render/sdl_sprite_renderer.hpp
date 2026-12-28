// SPDX-License-Identifier: GPL-3.0-or-later
//
// Draws DrawCommands with an SDL_Renderer: atlas pages become textures, sprites are batched into
// one SDL_RenderGeometry call per run of consecutive sprites on the same page (painter's order
// is preserved). Nearest filtering keeps the pixel art sharp at integer pixel scales.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <vector>

#include "annokit/core/result.hpp"

#include "o1602/render/island_renderer.hpp"
#include "o1602/render/sprite_atlas.hpp"

struct SDL_Renderer;
struct SDL_Palette;
struct SDL_Texture;
struct SDL_Vertex;

namespace o1602::render {

class SdlSpriteRenderer {
public:
    /// Its textures are `renderer`'s: it goes before the renderer does.
    explicit SdlSpriteRenderer(SDL_Renderer* renderer);
    ~SdlSpriteRenderer();
    SdlSpriteRenderer(const SdlSpriteRenderer&) = delete;
    SdlSpriteRenderer& operator=(const SdlSpriteRenderer&) = delete;

    /// Uploads the atlas pages (replacing previous ones). The atlas must outlive draw calls.
    annokit::core::Status upload(const SpriteAtlas& atlas);
    /// upload() a page at a time, e.g. one per frame while another renderer still draws (a fresh
    /// renderer, one after release(), or one whose static pages remain after drop_seasonal()).
    /// `done` once the last page is there and it can draw.
    annokit::core::Status upload_step(const SpriteAtlas& atlas, bool& done);
    /// Uploads only the seasonal pages [atlas.static_page_count(), atlas.pages().size()) and new
    /// palettes [atlas.static_palette_count(), atlas.palettes().size()) onto a fresh staging
    /// renderer, borrowing static palettes from `base` (which must outlive this staging renderer
    /// until adopt_seasonal() or destruction).
    annokit::core::Status upload_seasonal_step(const SpriteAtlas& atlas, const SdlSpriteRenderer& base, bool& done);
    /// Replaces only the seasonal pages [incoming's first_page ..) and palettes of this renderer
    /// with those staged in `incoming`, keeping static pages and palettes untouched.
    void adopt_seasonal(SdlSpriteRenderer& incoming, const SpriteAtlas& atlas) noexcept;
    /// Releases seasonal pages [static_pages ..) and seasonal palettes [static_palettes ..),
    /// keeping static textures, static palettes and helpers alive for a subsequent upload_step().
    void drop_seasonal(std::size_t static_pages, std::size_t static_palettes) noexcept;
    /// How many of the atlas' pages are there (including skipped static pages on a staging
    /// renderer): their pixels are not needed any more.
    [[nodiscard]] std::size_t uploaded_pages() const noexcept { return m_first_page + m_pages.size(); }
    [[nodiscard]] std::size_t page_count() const noexcept { return m_pages.size(); }
    [[nodiscard]] std::size_t palette_count() const noexcept { return m_palettes.size(); }
    /// The uploaded atlas was moved (its pages unchanged): it is drawn from its new place.
    void follow(const SpriteAtlas& atlas) noexcept { m_atlas = &atlas; }

    /// Draws at screen = (x, y) * scale - origin; returns the number of sprites drawn. A scale that
    /// is no whole number gives uneven pixels (render::RenderPlan avoids it for the map).
    std::size_t draw(const std::vector<DrawCommand>& commands, double origin_x, double origin_y, double scale);
    /// Draw calls (SDL_RenderGeometry) of the last draw (FB-7): a new one each time the atlas page
    /// changes between commands.
    [[nodiscard]] std::size_t batches() const noexcept { return m_batches; }

private:
    static constexpr std::uint16_t kUntextured = 0xFFFF;  ///< batch of overlay diamonds
    static constexpr std::uint16_t kHatched = 0xFFFE;     ///< batch of hatched diamonds (m_hatch)
    static constexpr std::uint16_t kChecked = 0xFFFD;     ///< batch of checkers (m_checker)
    static constexpr int kCheckersSide = 1024;            ///< pixels, or as large as the largest sprite

    struct CheckerPlace {
        float x, y, w, h;
    };

    void release();
    void reset_checker_if_needed(const SpriteAtlas& atlas) noexcept;
    void flush(std::uint16_t page);
    /// Makes the checkers of the Mode::Checkered and Mode::CheckerOnly sprites of `commands`, the first
    /// one always, further ones while there is room: m_checker_pattern masked by the sprite's shape.
    /// False where the renderer cannot (no render targets or blend mode).
    bool make_checkers(std::span<const DrawCommand> commands);

    SDL_Renderer* m_renderer;
    const SpriteAtlas* m_atlas = nullptr;
    std::size_t m_first_page = 0;     ///< non-zero on a staging renderer during upload_seasonal_step
    std::size_t m_first_palette = 0;  ///< non-zero on a staging renderer during upload_seasonal_step
    std::vector<SDL_Texture*> m_pages;
    std::vector<SDL_Palette*> m_palettes;  ///< those of the atlas' indexed pages
    /// Checkerboard, white and clear, one tile diamond wide (and a column more to shift the
    /// pattern by a pixel), tinted by hatched diamonds. Not repeated: SDL 3.2 has no wrap mode.
    static constexpr int kHatchWidth = 65;
    static constexpr int kHatchHeight = 32;
    SDL_Texture* m_hatch = nullptr;
    /// For Mode::Checkered: a white checkerboard as large as the largest sprite and a column more
    /// (hatch_pixel), and the render target the checkers of a picture are put together in.
    SDL_Texture* m_checker_pattern = nullptr;
    SDL_Texture* m_checker = nullptr;
    std::map<std::array<std::uint32_t, 3>, CheckerPlace> m_checkers;  ///< by checker_key: its place in m_checker
    int m_checker_width = 0;
    int m_checker_height = 0;
    bool m_checker_failed = false;
    std::vector<SDL_Vertex> m_vertices;
    std::vector<int> m_indices;
    std::size_t m_batches = 0;
};

}  // namespace o1602::render
