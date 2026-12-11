// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/sdl_day_light.hpp"

#include <SDL3/SDL.h>

namespace o1602::render {

void SdlDayLight::draw(assets::Rgba light) {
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
}

}  // namespace o1602::render
