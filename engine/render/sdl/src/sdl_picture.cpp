// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/sdl_picture.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <memory>
#include <new>

#include "annokit/platform/window.hpp"

namespace o1602::render {

annokit::core::Result<std::vector<std::uint8_t>> draw_in_parts(
    SDL_Renderer* renderer, std::int32_t width, std::int32_t height, std::int32_t max_side,
    const std::function<void(std::int32_t, std::int32_t, std::int32_t, std::int32_t)>& draw) {
    constexpr std::int32_t kPartSide = 2048;
    const std::int32_t side = max_side > 0 ? std::min(max_side, kPartSide) : kPartSide;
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
    const int pitch = width * 4;
    for (std::int32_t y = 0; y < height; y += side) {
        for (std::int32_t x = 0; x < width; x += side) {
            const SDL_Rect area{0, 0, std::min(side, width - x), std::min(side, height - y)};
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            draw(x, y, area.w, area.h);
            const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> read(
                SDL_RenderReadPixels(renderer, &area), &SDL_DestroySurface);
            if (!read) {
                return annokit::platform::sdl_error("SDL_RenderReadPixels");
            }
            std::uint8_t* to = pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(pitch) +
                               static_cast<std::size_t>(x) * 4;
            if (read->w != area.w || read->h != area.h ||
                !SDL_ConvertPixels(area.w, area.h, read->format, read->pixels, read->pitch, SDL_PIXELFORMAT_RGBA32, to,
                                   pitch)) {
                return annokit::platform::sdl_error("SDL_ConvertPixels");
            }
        }
    }
    for (std::size_t i = 3; i < pixels.size(); i += 4) {
        pixels[i] = 255;
    }
    return pixels;
}

}  // namespace o1602::render
