// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/sdl_weather.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>

namespace o1602::render {

SdlWeather::SdlWeather(SDL_Renderer* renderer) : m_renderer(renderer) {}

SdlWeather::~SdlWeather() = default;

void SdlWeather::draw(float strength, bool snow, std::span<const ScreenDrop> drops) {
    strength = std::clamp(strength, 0.0F, 1.0F);
    if (strength <= 0.0F) {
        return;
    }
    SDL_BlendMode mode = SDL_BLENDMODE_NONE;
    Uint8 old_r = 0;
    Uint8 old_g = 0;
    Uint8 old_b = 0;
    Uint8 old_a = 0;
    SDL_GetRenderDrawBlendMode(m_renderer, &mode);
    SDL_GetRenderDrawColor(m_renderer, &old_r, &old_g, &old_b, &old_a);
    // The sky clouds over: the map a little darker and greyer, less in snow.
    const float dim = (snow ? 0.08F : 0.18F) * strength;
    const auto keep = static_cast<Uint8>(std::lround(255.0F * (1.0F - dim)));
    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_MOD);
    SDL_SetRenderDrawColor(m_renderer, keep, keep, static_cast<Uint8>(std::min(255, keep + 8)), 255);
    SDL_RenderFillRect(m_renderer, nullptr);
    SDL_SetRenderDrawBlendMode(m_renderer, mode);
    SDL_SetRenderDrawColor(m_renderer, old_r, old_g, old_b, old_a);
    if (drops.empty()) {
        return;
    }
    const SDL_FColor colour = snow ? SDL_FColor{1.0F, 1.0F, 1.0F, 0.85F} : SDL_FColor{0.78F, 0.84F, 0.95F, 0.45F};
    m_vertices.clear();
    m_indices.clear();
    m_vertices.reserve(drops.size() * 4);
    m_indices.reserve(drops.size() * 6);
    for (const ScreenDrop& d : drops) {
        const int base = static_cast<int>(m_vertices.size());
        if (snow) {  // a small square
            const float s = d.dx;
            m_vertices.push_back(SDL_Vertex{{d.x, d.y}, colour, {}});
            m_vertices.push_back(SDL_Vertex{{d.x + s, d.y}, colour, {}});
            m_vertices.push_back(SDL_Vertex{{d.x + s, d.y + s}, colour, {}});
            m_vertices.push_back(SDL_Vertex{{d.x, d.y + s}, colour, {}});
        } else {  // a streak one pixel wide along (dx, dy)
            const float len = std::max(1.0F, std::sqrt(d.dx * d.dx + d.dy * d.dy));
            const float nx = -d.dy / len * 0.6F;
            const float ny = d.dx / len * 0.6F;
            m_vertices.push_back(SDL_Vertex{{d.x + nx, d.y + ny}, colour, {}});
            m_vertices.push_back(SDL_Vertex{{d.x - nx, d.y - ny}, colour, {}});
            m_vertices.push_back(SDL_Vertex{{d.x + d.dx - nx, d.y + d.dy - ny}, colour, {}});
            m_vertices.push_back(SDL_Vertex{{d.x + d.dx + nx, d.y + d.dy + ny}, colour, {}});
        }
        m_indices.insert(m_indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    SDL_RenderGeometry(m_renderer, nullptr, m_vertices.data(), static_cast<int>(m_vertices.size()), m_indices.data(),
                       static_cast<int>(m_indices.size()));
}

}  // namespace o1602::render
