// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/sdl_picture.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cstddef>
#include <memory>
#include <new>

#include "annokit/platform/window.hpp"

namespace o1602::render {

annokit::core::Result<std::vector<std::uint8_t>> draw_in_parts(
    SDL_Renderer* renderer, std::int32_t width, std::int32_t height, std::int32_t shrink, std::int32_t max_side,
    const std::function<void(std::int32_t, std::int32_t, std::int32_t, std::int32_t)>& draw) {
    constexpr std::int32_t kPartSide = 2048;
    const std::int32_t largest = max_side > 0 ? std::min(max_side, kPartSide) : kPartSide;
    const std::int32_t step = largest / shrink;  // a part's side in the picture
    const std::int32_t side = step * shrink;
    using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;
    std::vector<std::uint8_t> pixels;
    try {
        pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
    } catch (const std::bad_alloc&) {
        return annokit::core::make_error(annokit::core::ErrorCode::PlatformError, "not enough memory for the picture");
    }
    const std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> part(
        SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, side, side), &SDL_DestroyTexture);
    if (!part) {
        return annokit::platform::sdl_error("SDL_CreateTexture");
    }
    // Back to the old target before the texture goes, however this ends.
    const std::unique_ptr<SDL_Renderer, void (*)(SDL_Renderer*)> back(
        renderer, [](SDL_Renderer* r) { SDL_SetRenderTarget(r, nullptr); });
    if (!SDL_SetRenderTarget(renderer, part.get())) {
        return annokit::platform::sdl_error("SDL_SetRenderTarget");
    }
    const std::size_t pitch = static_cast<std::size_t>(width) * 4;
    const auto n = static_cast<std::size_t>(shrink);
    for (std::int32_t y = 0; y < height; y += step) {
        for (std::int32_t x = 0; x < width; x += step) {
            const std::int32_t w = std::min(step, width - x);
            const std::int32_t h = std::min(step, height - y);
            const SDL_Rect area{0, 0, w * shrink, h * shrink};
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            draw(x * shrink, y * shrink, area.w, area.h);
            const Surface read(SDL_RenderReadPixels(renderer, &area), &SDL_DestroySurface);
            if (!read) {
                return annokit::platform::sdl_error("SDL_RenderReadPixels");
            }
            const Surface rgba(SDL_ConvertSurface(read.get(), SDL_PIXELFORMAT_RGBA32), &SDL_DestroySurface);
            if (!rgba || rgba->w != area.w || rgba->h != area.h) {
                return annokit::platform::sdl_error("SDL_ConvertSurface");
            }
            const auto* from = static_cast<const std::uint8_t*>(rgba->pixels);
            const auto from_pitch = static_cast<std::size_t>(rgba->pitch);
            for (std::size_t row = 0; row < static_cast<std::size_t>(h); ++row) {
                std::uint8_t* to =
                    pixels.data() + (static_cast<std::size_t>(y) + row) * pitch + static_cast<std::size_t>(x) * 4;
                const std::size_t bytes = static_cast<std::size_t>(w) * 4;
                if (n == 1) {
                    std::copy_n(from + row * from_pitch, bytes, to);
                    continue;
                }
                for (std::size_t i = 0; i < bytes; ++i) {
                    const std::uint8_t* block = from + row * n * from_pitch + (i / 4 * n) * 4 + i % 4;
                    std::size_t sum = 0;
                    for (std::size_t v = 0; v < n; ++v) {
                        for (std::size_t u = 0; u < n; ++u) {
                            sum += block[v * from_pitch + u * 4];
                        }
                    }
                    to[i] = static_cast<std::uint8_t>(sum / (n * n));
                }
            }
        }
    }
    for (std::size_t i = 3; i < pixels.size(); i += 4) {
        pixels[i] = 255;
    }
    return pixels;
}

}  // namespace o1602::render
