// SPDX-License-Identifier: GPL-3.0-or-later
//
// Day and night over the map drawn (day_light.hpp): the map multiplied with the hour's light.
// Drawn after the map and before its lit windows (windows.hpp) and the interface.
#pragma once

#include "o1602/assets/palette.hpp"

struct SDL_Renderer;

namespace o1602::render {

class SdlDayLight {
public:
    explicit SdlDayLight(SDL_Renderer* renderer) noexcept : m_renderer(renderer) {}

    /// Everything drawn so far times `light`. The renderer's draw colour and blend mode stay as
    /// they were.
    void draw(assets::Rgba light);

    /// The renderer was made again.
    void set_renderer(SDL_Renderer* renderer) noexcept { m_renderer = renderer; }

private:
    SDL_Renderer* m_renderer;
};

}  // namespace o1602::render
