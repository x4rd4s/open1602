// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/sdl_map_canvas.hpp"

#include <SDL3/SDL.h>
#include <algorithm>

namespace o1602::render {

SdlMapCanvas::~SdlMapCanvas() {
    release();
}

void SdlMapCanvas::release() {
    if (m_texture != nullptr) {
        SDL_DestroyTexture(m_texture);
        m_texture = nullptr;
    }
    m_width = 0;
    m_height = 0;
    m_failed_width = 0;
    m_failed_height = 0;
    m_active = false;
}

void SdlMapCanvas::idle() {
    m_active = false;
    m_used = false;
    constexpr int kIdleFrames = 600;  // some seconds: zooming in and out does not make it again and again
    if (m_texture != nullptr && ++m_idle_frames > kIdleFrames) {
        release();
    }
}

bool SdlMapCanvas::begin(const RenderPlan& plan) {
    m_plan = plan;
    m_active = false;
    m_used = false;
    if (plan.direct) {
        idle();
        return true;
    }
    m_idle_frames = 0;
    // Grown by an eighth at a time, so that resizing the window or zooming does not make a new
    // texture every frame; made again when it is more than twice as wide and high as needed (a
    // window back from 4K, FB-35).
    if (m_texture == nullptr || plan.width > m_width || plan.height > m_height ||
        (plan.width * 2 < m_width && plan.height * 2 < m_height)) {
        if (plan.width == m_failed_width && plan.height == m_failed_height) {
            return false;  // no use trying every frame
        }
        release();
        const auto limit = static_cast<std::int32_t>(
            SDL_GetNumberProperty(SDL_GetRendererProperties(m_renderer), SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0));
        const auto grown = [limit](std::int32_t side) {
            const std::int32_t wanted = side + side / 8;
            return limit > 0 ? std::max(side, std::min(wanted, limit)) : wanted;
        };
        const std::int32_t w = grown(plan.width);
        const std::int32_t h = grown(plan.height);
        if (limit <= 0 || std::max(w, h) <= limit) {
            m_texture = SDL_CreateTexture(m_renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h);
        }
        if (m_texture == nullptr) {
            m_failed_width = plan.width;
            m_failed_height = plan.height;
            return false;
        }
        SDL_SetTextureScaleMode(m_texture, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureBlendMode(m_texture, SDL_BLENDMODE_NONE);
        m_width = w;
        m_height = h;
    }
    if (!SDL_SetRenderTarget(m_renderer, m_texture)) {
        return false;
    }
    const SDL_Rect area{0, 0, plan.width, plan.height};
    SDL_SetRenderViewport(m_renderer, &area);
    SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 255);
    SDL_RenderClear(m_renderer);
    m_active = true;
    m_used = true;
    return true;
}

void SdlMapCanvas::end() {
    finish(false, 255);
}

void SdlMapCanvas::end_added(std::uint8_t strength) {
    finish(true, strength);
}

void SdlMapCanvas::finish(bool added, std::uint8_t strength) {
    if (!m_active) {
        return;
    }
    SDL_SetRenderViewport(m_renderer, nullptr);
    SDL_SetRenderTarget(m_renderer, nullptr);
    const SDL_FRect src{0.0F, 0.0F, static_cast<float>(m_plan.width), static_cast<float>(m_plan.height)};
    const auto f = static_cast<float>(m_plan.dst_scale);
    const SDL_FRect dst{static_cast<float>(m_plan.dst_x), static_cast<float>(m_plan.dst_y),
                        static_cast<float>(m_plan.width) * f, static_cast<float>(m_plan.height) * f};
    SDL_SetTextureBlendMode(m_texture, added ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_NONE);
    SDL_SetTextureColorMod(m_texture, strength, strength, strength);
    SDL_RenderTexture(m_renderer, m_texture, &src, &dst);
    m_active = false;
}

}  // namespace o1602::render
