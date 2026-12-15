// SPDX-License-Identifier: GPL-3.0-or-later
//
// Rain and snow over the map drawn (weather.hpp): the map a little greyer while it rains, then
// the drops as thin pale streaks or the flakes as small white dots, in one batch. Drawn after the
// map and its day light, below the lit windows, and before the interface.
#pragma once

#include <span>
#include <vector>

#include "o1602/render/weather.hpp"

struct SDL_Renderer;
struct SDL_Vertex;

namespace o1602::render {

class SdlWeather {
public:
    explicit SdlWeather(SDL_Renderer* renderer);
    ~SdlWeather();
    SdlWeather(const SdlWeather&) = delete;
    SdlWeather& operator=(const SdlWeather&) = delete;

    /// A shower of rain of strength `rain` with its `drops` and one of snow of strength `snow`
    /// with its `flakes` (falling_drops), both at once while one turns into the other; `storm`
    /// (0 .. 1) darkens the sky further. The renderer's draw colour and blend mode stay as they were.
    void draw(float rain, std::span<const ScreenDrop> drops, float snow, std::span<const ScreenDrop> flakes,
              float storm = 0.0F);

    /// A lightning's flash of `brightness` (lightning_flash) over everything drawn so far.
    void flash(float brightness);

    /// The renderer was made again.
    void set_renderer(SDL_Renderer* renderer) noexcept { m_renderer = renderer; }

private:
    SDL_Renderer* m_renderer;
    void draw_drops(bool snow, std::span<const ScreenDrop> drops);

    std::vector<SDL_Vertex> m_vertices;
    std::vector<int> m_indices;
};

}  // namespace o1602::render
