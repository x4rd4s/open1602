// SPDX-License-Identifier: GPL-3.0-or-later
//
// Day and night over the map drawn (day_light.hpp): the map multiplied with the hour's light, then
// a soft warm glow added around each lit window. Drawn after the map and before the interface.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "o1602/assets/palette.hpp"

struct SDL_Renderer;
struct SDL_Texture;
struct SDL_Vertex;

namespace o1602::render {

/// A glow on the screen, in screen pixels.
struct ScreenGlow {
    float x = 0.0F;
    float y = 0.0F;
    float radius = 0.0F;
    float weight = 1.0F;  ///< share of the full glow (NightLight::weight)
};

class SdlDayLight {
public:
    /// Its texture is `renderer`'s: it goes before the renderer does (or release() is called).
    explicit SdlDayLight(SDL_Renderer* renderer);
    ~SdlDayLight();
    SdlDayLight(const SdlDayLight&) = delete;
    SdlDayLight& operator=(const SdlDayLight&) = delete;

    /// Everything drawn so far times `light`, then the glows at strength `glow` (0: none). The
    /// renderer's draw colour and blend mode stay as they were.
    void draw(assets::Rgba light, std::uint8_t glow, std::span<const ScreenGlow> glows);

    /// The texture goes (the render device was reset or lost; made again when needed).
    void release();
    /// The renderer was made again (release() went before).
    void set_renderer(SDL_Renderer* renderer) noexcept { m_renderer = renderer; }

private:
    SDL_Renderer* m_renderer;
    SDL_Texture* m_glow = nullptr;  ///< white, its opacity falling from the middle to the edge
    bool m_glow_failed = false;
    std::vector<SDL_Vertex> m_vertices;
    std::vector<int> m_indices;
};

}  // namespace o1602::render
