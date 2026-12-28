// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/sdl_sprite_renderer.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <span>
#include <vector>

namespace o1602::render {

SdlSpriteRenderer::SdlSpriteRenderer(SDL_Renderer* renderer) : m_renderer(renderer) {}

SdlSpriteRenderer::~SdlSpriteRenderer() {
    release();
}

void SdlSpriteRenderer::release() {
    for (SDL_Texture* texture : m_pages) {
        SDL_DestroyTexture(texture);
    }
    m_pages.clear();
    for (SDL_Palette* palette : m_palettes) {
        SDL_DestroyPalette(palette);
    }
    m_palettes.clear();
    if (m_hatch != nullptr) {
        SDL_DestroyTexture(m_hatch);
        m_hatch = nullptr;
    }
    for (SDL_Texture** t : {&m_checker_pattern, &m_checker}) {
        if (*t != nullptr) {
            SDL_DestroyTexture(*t);
            *t = nullptr;
        }
    }
    m_checker_width = 0;
    m_checker_height = 0;
    m_checker_failed = false;
    m_first_page = 0;
    m_first_palette = 0;
    m_atlas = nullptr;
}

void SdlSpriteRenderer::reset_checker_if_needed(const SpriteAtlas& atlas) noexcept {
    if (m_checker == nullptr) {
        return;
    }
    if (atlas.max_sprite_width() > m_checker_width || atlas.max_sprite_height() > m_checker_height) {
        for (SDL_Texture** t : {&m_checker_pattern, &m_checker}) {
            if (*t != nullptr) {
                SDL_DestroyTexture(*t);
                *t = nullptr;
            }
        }
        m_checker_width = 0;
        m_checker_height = 0;
        m_checker_failed = false;
    }
}

void SdlSpriteRenderer::drop_seasonal(std::size_t static_pages, std::size_t static_palettes) noexcept {
    // Destroy seasonal textures before seasonal palettes that may be bound to them.
    if (static_pages < m_pages.size()) {
        for (std::size_t i = static_pages; i < m_pages.size(); ++i) {
            SDL_DestroyTexture(m_pages[i]);
        }
        m_pages.resize(static_pages);
    }
    if (static_palettes < m_palettes.size()) {
        for (std::size_t i = static_palettes; i < m_palettes.size(); ++i) {
            SDL_DestroyPalette(m_palettes[i]);
        }
        m_palettes.resize(static_palettes);
    }
    m_atlas = nullptr;
}

void SdlSpriteRenderer::adopt_seasonal(SdlSpriteRenderer& incoming, const SpriteAtlas& atlas) noexcept {
    drop_seasonal(incoming.m_first_page, incoming.m_first_palette);
    m_pages.insert(m_pages.end(), incoming.m_pages.begin(), incoming.m_pages.end());
    incoming.m_pages.clear();
    m_palettes.insert(m_palettes.end(), incoming.m_palettes.begin(), incoming.m_palettes.end());
    incoming.m_palettes.clear();
    incoming.m_first_page = 0;
    incoming.m_first_palette = 0;
    incoming.m_atlas = nullptr;
    reset_checker_if_needed(atlas);
    m_atlas = &atlas;
}

annokit::core::Status SdlSpriteRenderer::upload(const SpriteAtlas& atlas) {
    release();
    bool done = false;
    while (!done) {
        if (auto status = upload_step(atlas, done); !status) {
            return status;
        }
    }
    return annokit::core::Ok{};
}

annokit::core::Status SdlSpriteRenderer::upload_step(const SpriteAtlas& atlas, bool& done) {
    done = m_atlas != nullptr;
    if (done) {
        return annokit::core::Ok{};  // all there already
    }
    if (m_palettes.size() < atlas.palettes().size()) {
#if !SDL_VERSION_ATLEAST(3, 4, 0)
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported, "indexed textures need SDL 3.4");
#else
        for (std::size_t p = m_palettes.size(); p < atlas.palettes().size(); ++p) {
            const std::vector<assets::Rgba>& palette = atlas.palettes()[p];
            std::array<SDL_Color, 256> colours{};
            for (std::size_t i = 0; i < palette.size() && i < colours.size(); ++i) {
                colours[i] = SDL_Color{palette[i].r, palette[i].g, palette[i].b, palette[i].a};
            }
            m_palettes.push_back(SDL_CreatePalette(static_cast<int>(colours.size())));
            if (m_palettes.back() == nullptr ||
                !SDL_SetPaletteColors(m_palettes.back(), colours.data(), 0, static_cast<int>(colours.size()))) {
                release();
                return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                                 std::string("SDL_CreatePalette: ") + SDL_GetError());
            }
        }
#endif
    }
    if (m_pages.size() < atlas.pages().size()) {
        const AtlasPage& page = atlas.pages()[m_pages.size()];
        SDL_Texture* texture =
            SDL_CreateTexture(m_renderer, page.indexed ? SDL_PIXELFORMAT_INDEX8 : SDL_PIXELFORMAT_RGBA32,
                              SDL_TEXTUREACCESS_STATIC, static_cast<int>(page.width), static_cast<int>(page.height));
        if (texture == nullptr) {
            release();
            return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                             std::string("SDL_CreateTexture: ") + SDL_GetError());
        }
        m_pages.push_back(texture);
#if SDL_VERSION_ATLEAST(3, 4, 0)
        if (page.indexed && !SDL_SetTexturePalette(texture, m_palettes[page.palette])) {
            release();
            return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                             std::string("SDL_SetTexturePalette: ") + SDL_GetError());
        }
#endif
        if (!SDL_UpdateTexture(texture, nullptr, page.pixels.data(),
                               static_cast<int>(page.width * page.pixel_bytes()))) {
            release();
            return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                             std::string("SDL_UpdateTexture: ") + SDL_GetError());
        }
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
        if (m_pages.size() < atlas.pages().size()) {
            return annokit::core::Ok{};
        }
    }
    done = true;
    if (m_hatch == nullptr) {
        m_hatch =
            SDL_CreateTexture(m_renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, kHatchWidth, kHatchHeight);
        if (m_hatch != nullptr) {
            // Texel (x, y) is lit where hatch_pixel(x, y) holds.
            std::vector<std::uint8_t> pixels(std::size_t{kHatchWidth} * kHatchHeight * 4, 0);
            for (int y = 0; y < kHatchHeight; ++y) {
                for (int x = 0; x < kHatchWidth; ++x) {
                    if (hatch_pixel(x, y)) {
                        std::fill_n(pixels.begin() + (y * kHatchWidth + x) * 4, 4, std::uint8_t{255});
                    }
                }
            }
            SDL_UpdateTexture(m_hatch, nullptr, pixels.data(), kHatchWidth * 4);
            SDL_SetTextureBlendMode(m_hatch, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(m_hatch, SDL_SCALEMODE_NEAREST);
        }
    }
    reset_checker_if_needed(atlas);
    m_atlas = &atlas;
    return annokit::core::Ok{};
}

annokit::core::Status SdlSpriteRenderer::upload_seasonal_step(const SpriteAtlas& atlas,
                                                              [[maybe_unused]] const SdlSpriteRenderer& base,
                                                              bool& done) {
    done = m_atlas != nullptr;
    if (done) {
        return annokit::core::Ok{};
    }
    if (m_pages.empty() && m_palettes.empty()) {
        m_first_page = atlas.static_page_count();
        m_first_palette = atlas.static_palette_count();
    }
    if (m_first_palette + m_palettes.size() < atlas.palettes().size()) {
#if !SDL_VERSION_ATLEAST(3, 4, 0)
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported, "indexed textures need SDL 3.4");
#else
        for (std::size_t p = m_first_palette + m_palettes.size(); p < atlas.palettes().size(); ++p) {
            const std::vector<assets::Rgba>& palette = atlas.palettes()[p];
            std::array<SDL_Color, 256> colours{};
            for (std::size_t i = 0; i < palette.size() && i < colours.size(); ++i) {
                colours[i] = SDL_Color{palette[i].r, palette[i].g, palette[i].b, palette[i].a};
            }
            m_palettes.push_back(SDL_CreatePalette(static_cast<int>(colours.size())));
            if (m_palettes.back() == nullptr ||
                !SDL_SetPaletteColors(m_palettes.back(), colours.data(), 0, static_cast<int>(colours.size()))) {
                release();
                return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                                 std::string("SDL_CreatePalette: ") + SDL_GetError());
            }
        }
#endif
    }
    const std::size_t page_index = m_first_page + m_pages.size();
    if (page_index < atlas.pages().size()) {
        const AtlasPage& page = atlas.pages()[page_index];
        SDL_Texture* texture =
            SDL_CreateTexture(m_renderer, page.indexed ? SDL_PIXELFORMAT_INDEX8 : SDL_PIXELFORMAT_RGBA32,
                              SDL_TEXTUREACCESS_STATIC, static_cast<int>(page.width), static_cast<int>(page.height));
        if (texture == nullptr) {
            release();
            return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                             std::string("SDL_CreateTexture: ") + SDL_GetError());
        }
        m_pages.push_back(texture);
#if SDL_VERSION_ATLEAST(3, 4, 0)
        if (page.indexed) {
            SDL_Palette* pal = page.palette < m_first_palette ? base.m_palettes[page.palette]
                                                              : m_palettes[page.palette - m_first_palette];
            if (!SDL_SetTexturePalette(texture, pal)) {
                release();
                return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                                 std::string("SDL_SetTexturePalette: ") + SDL_GetError());
            }
        }
#endif
        if (!SDL_UpdateTexture(texture, nullptr, page.pixels.data(),
                               static_cast<int>(page.width * page.pixel_bytes()))) {
            release();
            return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                             std::string("SDL_UpdateTexture: ") + SDL_GetError());
        }
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
        if (m_first_page + m_pages.size() < atlas.pages().size()) {
            return annokit::core::Ok{};
        }
    }
    done = true;
    m_atlas = &atlas;
    return annokit::core::Ok{};
}

namespace {

/// The rows of a sprite a command shows (DrawCommand::cut_bottom).
std::int32_t shown_rows(const DrawCommand& c, const AtlasRect& r) {
    return r.height - std::min<std::int32_t>(c.cut_bottom, r.height);
}

/// What a checker looks like: the sprite, its rows, the colour and which pixels of the pattern.
std::array<std::uint32_t, 3> checker_key(const DrawCommand& c, const AtlasRect& r) {
    const auto shift = static_cast<std::uint32_t>((c.x + c.y - r.height) & 1);
    return {c.sprite, static_cast<std::uint32_t>(shown_rows(c, r)) << 1U | shift,
            std::uint32_t{c.tint.r} << 16U | std::uint32_t{c.tint.g} << 8U | c.tint.b};
}

}  // namespace

bool SdlSpriteRenderer::make_checkers(std::span<const DrawCommand> commands) {
    m_checkers.clear();
    const int w = std::max(m_atlas->max_sprite_width(), 1);
    const int h = std::max(m_atlas->max_sprite_height(), 1);
    const int width = std::max(w, kCheckersSide);
    const int height = std::max(h, kCheckersSide);
    m_checker_failed = true;  // until all went well
    if (m_checker == nullptr) {
        m_checker_pattern = SDL_CreateTexture(m_renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w + 1, h);
        m_checker = SDL_CreateTexture(m_renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, width, height);
        if (m_checker_pattern == nullptr || m_checker == nullptr) {
            return false;
        }
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(w + 1) * static_cast<std::size_t>(h) * 4, 0);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w + 1; ++x) {
                if (hatch_pixel(x, y)) {
                    std::fill_n(pixels.begin() + (static_cast<std::ptrdiff_t>(y) * (w + 1) + x) * 4, 4,
                                std::uint8_t{255});
                }
            }
        }
        SDL_UpdateTexture(m_checker_pattern, nullptr, pixels.data(), (w + 1) * 4);
        SDL_SetTextureScaleMode(m_checker_pattern, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureScaleMode(m_checker, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(m_checker, SDL_BLENDMODE_BLEND);
        m_checker_width = w;
        m_checker_height = h;
    }
    // The checkers of these commands in rows, each once, as many as there is room for.
    struct Slot {
        const DrawCommand* command;
        SDL_FRect at;
    };
    std::vector<Slot> slots;
    int x = 0;
    int y = 0;
    int row = 0;
    for (const DrawCommand& c : commands) {
        if (c.overlay() || (c.mode != DrawCommand::Mode::Checkered && c.mode != DrawCommand::Mode::CheckerOnly)) {
            continue;
        }
        const AtlasRect& r = m_atlas->rect(c.sprite);
        const std::int32_t rows = r.empty() ? 0 : shown_rows(c, r);
        if (rows <= 0 || m_checkers.contains(checker_key(c, r))) {
            continue;
        }
        if (x + r.width > width) {
            x = 0;
            y += row + 1;
            row = 0;
        }
        if (y + rows > height) {
            break;
        }
        const SDL_FRect at{static_cast<float>(x), static_cast<float>(y), static_cast<float>(r.width),
                           static_cast<float>(rows)};
        slots.push_back(Slot{&c, at});
        m_checkers.emplace(checker_key(c, r), CheckerPlace{at.x, at.y, at.w, at.h});
        x += r.width + 1;
        row = std::max(row, rows);
    }
    // A checker keeps the pattern only where the sprite is: dst = dst * source alpha.
    const SDL_BlendMode mask =
        SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
                                   SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
    SDL_Texture* screen = SDL_GetRenderTarget(m_renderer);
    if (!SDL_SetTextureBlendMode(m_checker_pattern, SDL_BLENDMODE_NONE) ||
        !SDL_SetRenderTarget(m_renderer, m_checker)) {
        m_checkers.clear();
        return false;
    }
    SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 0);
    SDL_RenderClear(m_renderer);
    for (const Slot& slot : slots) {
        // The pattern lies on the world's pixels: a column later where the sprite's corner is not lit.
        const DrawCommand& c = *slot.command;
        const int shift = (c.x + c.y - m_atlas->rect(c.sprite).height) & 1;
        SDL_SetTextureColorMod(m_checker_pattern, c.tint.r, c.tint.g, c.tint.b);
        const SDL_FRect src{static_cast<float>(shift), 0.0F, slot.at.w, slot.at.h};
        SDL_RenderTexture(m_renderer, m_checker_pattern, &src, &slot.at);
    }
    bool masked = true;
    for (const Slot& slot : slots) {
        const AtlasRect& r = m_atlas->rect(slot.command->sprite);
        SDL_Texture* page = m_pages[r.page];
        masked = masked && SDL_SetTextureBlendMode(page, mask);
        const SDL_FRect src{static_cast<float>(r.x), static_cast<float>(r.y), slot.at.w, slot.at.h};
        SDL_RenderTexture(m_renderer, page, &src, &slot.at);
        SDL_SetTextureBlendMode(page, SDL_BLENDMODE_BLEND);
    }
    SDL_SetRenderTarget(m_renderer, screen);
    m_checker_failed = !masked;
    if (!masked) {
        m_checkers.clear();
    }
    return masked;
}

void SdlSpriteRenderer::flush(std::uint16_t page) {
    if (m_indices.empty()) {
        return;
    }
    SDL_Texture* texture = page == kUntextured ? nullptr
                           : page == kHatched  ? m_hatch
                           : page == kChecked  ? m_checker
                                               : m_pages[page];
    if (texture == nullptr) {
        SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);  // untextured geometry uses it
    }
    SDL_RenderGeometry(m_renderer, texture, m_vertices.data(), static_cast<int>(m_vertices.size()), m_indices.data(),
                       static_cast<int>(m_indices.size()));
    ++m_batches;
    m_vertices.clear();
    m_indices.clear();
}

std::size_t SdlSpriteRenderer::draw(const std::vector<DrawCommand>& commands, double origin_x, double origin_y,
                                    double scale) {
    m_batches = 0;
    if (m_atlas == nullptr || m_pages.empty()) {
        return 0;
    }
    const auto inv_page = 1.0F / static_cast<float>(m_atlas->page_size());
    const SDL_FColor white{1.0F, 1.0F, 1.0F, 1.0F};
    const auto s = static_cast<float>(scale);
    // Screen position of a world pixel.
    const auto sx = [&](std::int32_t x) { return static_cast<float>(x * scale - origin_x); };
    const auto sy = [&](std::int32_t y) { return static_cast<float>(y * scale - origin_y); };
    std::size_t drawn = 0;
    std::uint16_t current = 0;
    m_vertices.clear();
    m_indices.clear();
    m_checkers.clear();
    // The checker over a sprite, from (x0, y0) to (x1, y1). False where the renderer cannot (no render
    // targets or blend mode). They are made for all commands from this one on together, as each time
    // the target changes the renderer draws what it has.
    const auto draw_checker = [&](const DrawCommand& c, float x0, float y0, float x1, float y1) {
        if (m_checker_failed) {
            return false;
        }
        const auto key = checker_key(c, m_atlas->rect(c.sprite));
        auto it = m_checkers.find(key);
        if (it == m_checkers.end()) {
            flush(current);  // what is still to be drawn may use the ones made before
            if (!make_checkers(std::span(commands).subspan(static_cast<std::size_t>(&c - commands.data())))) {
                return false;
            }
            it = m_checkers.find(key);
        }
        if (current != kChecked) {
            flush(current);
            current = kChecked;
        }
        float tw = 0.0F;
        float th = 0.0F;
        SDL_GetTextureSize(m_checker, &tw, &th);
        const CheckerPlace& at = it->second;
        const int base = static_cast<int>(m_vertices.size());
        m_vertices.push_back(SDL_Vertex{{x0, y0}, white, {at.x / tw, at.y / th}});
        m_vertices.push_back(SDL_Vertex{{x1, y0}, white, {(at.x + at.w) / tw, at.y / th}});
        m_vertices.push_back(SDL_Vertex{{x1, y1}, white, {(at.x + at.w) / tw, (at.y + at.h) / th}});
        m_vertices.push_back(SDL_Vertex{{x0, y1}, white, {at.x / tw, (at.y + at.h) / th}});
        m_indices.insert(m_indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        return true;
    };
    for (const DrawCommand& c : commands) {
        if (c.sprite == DrawCommand::kOverlayDiamond) {  // untextured translucent tile diamond
            if (current != kUntextured) {
                flush(current);
                current = kUntextured;
            }
            const assets::Rgba rgb = c.tint;
            const SDL_FColor colour{rgb.r / 255.0F, rgb.g / 255.0F, rgb.b / 255.0F, rgb.a / 255.0F};
            const float w = static_cast<float>(c.tint_size) * s;
            const float left = sx(c.x);
            const float bottom = sy(c.y);
            const float cy = bottom - w / 4.0F;
            const int base = static_cast<int>(m_vertices.size());
            m_vertices.push_back(SDL_Vertex{{left + w / 2.0F, bottom - w / 2.0F}, colour, {0, 0}});
            m_vertices.push_back(SDL_Vertex{{left + w, cy}, colour, {0, 0}});
            m_vertices.push_back(SDL_Vertex{{left + w / 2.0F, bottom}, colour, {0, 0}});
            m_vertices.push_back(SDL_Vertex{{left, cy}, colour, {0, 0}});
            m_indices.insert(m_indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            continue;
        }
        if (c.sprite == DrawCommand::kOverlayHatch) {  // every second pixel of the tile diamond
            if (m_hatch == nullptr) {
                continue;
            }
            if (current != kHatched) {
                flush(current);
                current = kHatched;
            }
            const SDL_FColor colour{c.tint.r / 255.0F, c.tint.g / 255.0F, c.tint.b / 255.0F, c.tint.a / 255.0F};
            const std::int32_t w = c.tint_size;
            const std::int32_t top = c.y - w / 2;
            // The texture's checkerboard starts a column later where the world's is the other way
            // round at the diamond's corner, so the pattern lines up from tile to tile.
            const std::int32_t shift = (c.x + top) & 1;
            const std::array<std::array<std::int32_t, 2>, 4> corners = {
                {{w / 2, 0}, {w, w / 4}, {w / 2, w / 2}, {0, w / 4}}};  // in the diamond's box
            const int base = static_cast<int>(m_vertices.size());
            for (const auto& [lx, ly] : corners) {
                m_vertices.push_back(
                    SDL_Vertex{{sx(c.x + lx), sy(top + ly)},
                               colour,
                               {static_cast<float>(lx + shift) / kHatchWidth, static_cast<float>(ly) / kHatchHeight}});
            }
            m_indices.insert(m_indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            continue;
        }
        if (c.sprite == DrawCommand::kOverlayOutline) {  // tile edges in steps two pixels wide
            if (current != kUntextured) {
                flush(current);
                current = kUntextured;
            }
            const SDL_FColor colour{c.tint.r / 255.0F, c.tint.g / 255.0F, c.tint.b / 255.0F, c.tint.a / 255.0F};
            const float height = static_cast<float>(outline_step_height(c)) * s;
            for_each_outline_step(c, [&](std::int32_t x, std::int32_t y) {
                const float x0 = sx(c.x + x);
                const float y0 = sy(c.y + y);
                const int base = static_cast<int>(m_vertices.size());
                m_vertices.push_back(SDL_Vertex{{x0, y0}, colour, {0, 0}});
                m_vertices.push_back(SDL_Vertex{{x0 + 2.0F * s, y0}, colour, {0, 0}});
                m_vertices.push_back(SDL_Vertex{{x0 + 2.0F * s, y0 + height}, colour, {0, 0}});
                m_vertices.push_back(SDL_Vertex{{x0, y0 + height}, colour, {0, 0}});
                m_indices.insert(m_indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            });
            continue;
        }
        const AtlasRect& r = m_atlas->rect(c.sprite);
        if (r.empty()) {
            continue;
        }
        const float x0 = sx(c.x);
        const float y0 = sy(c.y - r.height);
        // Rows cut off at the bottom (figures in crops) are left out of the quad and the texture.
        const std::int32_t height = shown_rows(c, r);
        if (height <= 0) {
            continue;
        }
        const float x1 = x0 + static_cast<float>(r.width) * s;
        const float y1 = y0 + static_cast<float>(height) * s;
        if (c.mode == DrawCommand::Mode::CheckerOnly && draw_checker(c, x0, y0, x1, y1)) {
            ++drawn;
            continue;
        }
        if (r.page != current) {
            flush(current);
            current = r.page;
        }
        const float u0 = static_cast<float>(r.x) * inv_page;
        const float inv_height = 1.0F / static_cast<float>(m_atlas->pages()[r.page].height);
        const float v0 = static_cast<float>(r.y) * inv_height;
        const float u1 = static_cast<float>(r.x + r.width) * inv_page;
        const float v1 = static_cast<float>(r.y + height) * inv_height;
        // Shadows: the texture colour multiplied by the (black, translucent) vertex colour;
        // translucent sprites: white with the opacity as alpha; dimmed ones: a grey vertex colour.
        SDL_FColor colour = white;
        if (c.mode == DrawCommand::Mode::Shadow) {
            colour = SDL_FColor{c.tint.r / 255.0F, c.tint.g / 255.0F, c.tint.b / 255.0F, c.tint.a / 255.0F};
        } else if (c.mode == DrawCommand::Mode::Translucent) {
            colour.a = c.tint.a / 255.0F;
        } else if (c.mode == DrawCommand::Mode::Dimmed) {
            colour = SDL_FColor{c.tint.r / 255.0F, c.tint.g / 255.0F, c.tint.b / 255.0F, 1.0F};
        } else if (c.mode == DrawCommand::Mode::Tinted) {
            colour = SDL_FColor{c.tint.r / 255.0F, c.tint.g / 255.0F, c.tint.b / 255.0F, c.tint.a / 255.0F};
        } else if (c.mode == DrawCommand::Mode::CheckerOnly) {
            // Without render targets: the sprite half translucent, tinted towards the colour.
            colour = SDL_FColor{c.tint.r / 255.0F, c.tint.g / 255.0F, c.tint.b / 255.0F, 0.5F};
        }
        const int base = static_cast<int>(m_vertices.size());
        const bool even = c.shade[0] == c.shade[1] && c.shade[1] == c.shade[2] && c.shade[2] == c.shade[3];
        if (c.shaded() && even) {
            // The veil evenly over the sprite: one darker colour for the plain quad.
            const float f = static_cast<float>(c.shade[0]) / 255.0F;
            colour = SDL_FColor{colour.r * f, colour.g * f, colour.b * f, colour.a};
        }
        // Opacity at (u, v) of the sprite, 0 .. 1 each: the last season's picture (DrawCommand::fade).
        const auto opacity = [&](float u, float v) {
            const float upper = static_cast<float>(c.fade[0]) * (1.0F - u) + static_cast<float>(c.fade[1]) * u;
            const float lower = static_cast<float>(c.fade[2]) * (1.0F - u) + static_cast<float>(c.fade[3]) * u;
            return (upper * (1.0F - v) + lower * v) / 255.0F;
        };
        if (c.shaded() && !even) {
            // The veil's shade: the diamond's corners in the middles of the sides, its middle the
            // mean, four triangles inside and one outside each of its sides, so the colours run
            // linear along the sides, as on the neighbouring tiles.
            const auto lit = [&](float f, float u, float v) {
                return SDL_FColor{colour.r * f, colour.g * f, colour.b * f, colour.a * opacity(u, v)};
            };
            const auto side = [&](std::size_t k) { return static_cast<float>(c.shade[k]) / 255.0F; };
            const float xm = (x0 + x1) / 2.0F;
            const float ym = (y0 + y1) / 2.0F;
            const float um = (u0 + u1) / 2.0F;
            const float vm = (v0 + v1) / 2.0F;
            const float top = side(0);
            const float right = side(1);
            const float bottom = side(2);
            const float left = side(3);
            m_vertices.push_back(SDL_Vertex{{xm, y0}, lit(top, 0.5F, 0.0F), {um, v0}});     // 0
            m_vertices.push_back(SDL_Vertex{{x1, ym}, lit(right, 1.0F, 0.5F), {u1, vm}});   // 1
            m_vertices.push_back(SDL_Vertex{{xm, y1}, lit(bottom, 0.5F, 1.0F), {um, v1}});  // 2
            m_vertices.push_back(SDL_Vertex{{x0, ym}, lit(left, 0.0F, 0.5F), {u0, vm}});    // 3
            m_vertices.push_back(
                SDL_Vertex{{xm, ym}, lit((top + right + bottom + left) / 4.0F, 0.5F, 0.5F), {um, vm}});      // 4
            m_vertices.push_back(SDL_Vertex{{x0, y0}, lit((left + top) / 2.0F, 0.0F, 0.0F), {u0, v0}});      // 5
            m_vertices.push_back(SDL_Vertex{{x1, y0}, lit((top + right) / 2.0F, 1.0F, 0.0F), {u1, v0}});     // 6
            m_vertices.push_back(SDL_Vertex{{x1, y1}, lit((right + bottom) / 2.0F, 1.0F, 1.0F), {u1, v1}});  // 7
            m_vertices.push_back(SDL_Vertex{{x0, y1}, lit((bottom + left) / 2.0F, 0.0F, 1.0F), {u0, v1}});   // 8
            m_indices.insert(m_indices.end(),
                             {base + 3, base + 0, base + 4, base + 0, base + 1, base + 4, base + 1, base + 2,
                              base + 4, base + 2, base + 3, base + 4, base + 5, base + 0, base + 3, base + 6,
                              base + 1, base + 0, base + 7, base + 2, base + 1, base + 8, base + 3, base + 2});
        } else {
            const auto at = [&](float u, float v) {
                return SDL_FColor{colour.r, colour.g, colour.b, colour.a * opacity(u, v)};
            };
            m_vertices.push_back(SDL_Vertex{{x0, y0}, at(0.0F, 0.0F), {u0, v0}});
            m_vertices.push_back(SDL_Vertex{{x1, y0}, at(1.0F, 0.0F), {u1, v0}});
            m_vertices.push_back(SDL_Vertex{{x1, y1}, at(1.0F, 1.0F), {u1, v1}});
            m_vertices.push_back(SDL_Vertex{{x0, y1}, at(0.0F, 1.0F), {u0, v1}});
            m_indices.insert(m_indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        }
        ++drawn;
        if (c.mode == DrawCommand::Mode::Checkered) {
            if (!draw_checker(c, x0, y0, x1, y1)) {
                // Without render targets: the sprite once more, tinted half way to the colour.
                const SDL_FColor half{(1.0F + c.tint.r / 255.0F) / 2.0F, (1.0F + c.tint.g / 255.0F) / 2.0F,
                                      (1.0F + c.tint.b / 255.0F) / 2.0F, 0.5F};
                const int again = static_cast<int>(m_vertices.size());
                m_vertices.push_back(SDL_Vertex{{x0, y0}, half, {u0, v0}});
                m_vertices.push_back(SDL_Vertex{{x1, y0}, half, {u1, v0}});
                m_vertices.push_back(SDL_Vertex{{x1, y1}, half, {u1, v1}});
                m_vertices.push_back(SDL_Vertex{{x0, y1}, half, {u0, v1}});
                m_indices.insert(m_indices.end(), {again, again + 1, again + 2, again, again + 2, again + 3});
            }
        }
    }
    flush(current);
    return drawn;
}

}  // namespace o1602::render
