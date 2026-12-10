// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/sdl_day_light.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace o1602::render {

namespace {

constexpr int kGlowSize = 64;
/// The glow's warm colour at full strength (added to the map).
constexpr SDL_FColor kGlowColour{1.0F, 0.72F, 0.35F, 0.42F};  // weak enough that a dense quarter stays night

}  // namespace

SdlDayLight::SdlDayLight(SDL_Renderer* renderer) : m_renderer(renderer) {}

SdlDayLight::~SdlDayLight() {
    release();
}

void SdlDayLight::release() {
    if (m_glow != nullptr) {
        SDL_DestroyTexture(m_glow);
        m_glow = nullptr;
    }
    m_glow_failed = false;
}

void SdlDayLight::draw(assets::Rgba light, std::uint8_t glow, std::span<const ScreenGlow> glows) {
    SDL_BlendMode mode = SDL_BLENDMODE_NONE;
    Uint8 old_r = 0;
    Uint8 old_g = 0;
    Uint8 old_b = 0;
    Uint8 old_a = 0;
    SDL_GetRenderDrawBlendMode(m_renderer, &mode);
    SDL_GetRenderDrawColor(m_renderer, &old_r, &old_g, &old_b, &old_a);
    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_MOD);
    SDL_SetRenderDrawColor(m_renderer, light.r, light.g, light.b, 255);
    SDL_RenderFillRect(m_renderer, nullptr);
    SDL_SetRenderDrawBlendMode(m_renderer, mode);
    SDL_SetRenderDrawColor(m_renderer, old_r, old_g, old_b, old_a);
    if (glow == 0 || glows.empty()) {
        return;
    }
    if (m_glow == nullptr && !m_glow_failed) {
        std::array<std::uint8_t, kGlowSize * kGlowSize * 4> pixels{};
        for (int y = 0; y < kGlowSize; ++y) {
            for (int x = 0; x < kGlowSize; ++x) {
                const float dx = (static_cast<float>(x) + 0.5F) / (kGlowSize / 2.0F) - 1.0F;
                const float dy = (static_cast<float>(y) + 0.5F) / (kGlowSize / 2.0F) - 1.0F;
                const float fall = std::max(0.0F, 1.0F - std::sqrt(dx * dx + dy * dy));
                std::uint8_t* p = &pixels[static_cast<std::size_t>((y * kGlowSize + x) * 4)];
                p[0] = p[1] = p[2] = 255;
                p[3] = static_cast<std::uint8_t>(std::lround(fall * fall * 255.0F));
            }
        }
        m_glow = SDL_CreateTexture(m_renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, kGlowSize, kGlowSize);
        if (m_glow == nullptr || !SDL_UpdateTexture(m_glow, nullptr, pixels.data(), kGlowSize * 4) ||
            !SDL_SetTextureBlendMode(m_glow, SDL_BLENDMODE_ADD)) {
            release();
            m_glow_failed = true;  // night without lights rather than an error every frame
            return;
        }
        SDL_SetTextureScaleMode(m_glow, SDL_SCALEMODE_LINEAR);
    }
    const float strength = static_cast<float>(glow) / 255.0F;
    const SDL_FColor colour{kGlowColour.r, kGlowColour.g, kGlowColour.b, kGlowColour.a * strength};
    m_vertices.clear();
    m_indices.clear();
    for (const ScreenGlow& g : glows) {
        const int base = static_cast<int>(m_vertices.size());
        const float x0 = g.x - g.radius;
        const float y0 = g.y - g.radius;
        const float x1 = g.x + g.radius;
        const float y1 = g.y + g.radius;
        m_vertices.push_back(SDL_Vertex{{x0, y0}, colour, {0.0F, 0.0F}});
        m_vertices.push_back(SDL_Vertex{{x1, y0}, colour, {1.0F, 0.0F}});
        m_vertices.push_back(SDL_Vertex{{x1, y1}, colour, {1.0F, 1.0F}});
        m_vertices.push_back(SDL_Vertex{{x0, y1}, colour, {0.0F, 1.0F}});
        m_indices.insert(m_indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    SDL_RenderGeometry(m_renderer, m_glow, m_vertices.data(), static_cast<int>(m_vertices.size()), m_indices.data(),
                       static_cast<int>(m_indices.size()));
}

}  // namespace o1602::render
