// SPDX-License-Identifier: GPL-3.0-or-later
//
// Pictures larger than a texture can be: drawn part by part into one, as many a frame as there is
// time for. Each part is read back and put into the picture by a thread of its own.
#pragma once

#include <chrono>
#include <cstdint>
#include <future>
#include <memory>
#include <vector>

#include "annokit/core/result.hpp"

struct SDL_Renderer;
struct SDL_Texture;

namespace o1602::render {

class SdlPicture {
public:
    /// The drawn pixels of a part, before they are shrunk.
    struct Part {
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::int32_t width = 0;
        std::int32_t height = 0;
    };

    /// A picture of `width` x `height` pixels (opaque RGBA, black where nothing is drawn), each the mean of
    /// `shrink` x `shrink` drawn ones. `max_side`: the largest texture the renderer makes (0: unknown).
    /// Its texture is `renderer`'s: it goes before the renderer does.
    [[nodiscard]] static annokit::core::Result<std::unique_ptr<SdlPicture>> start(
        SDL_Renderer* renderer, std::int32_t width, std::int32_t height, std::int32_t shrink, std::int32_t max_side);
    ~SdlPicture();
    SdlPicture(const SdlPicture&) = delete;
    SdlPicture& operator=(const SdlPicture&) = delete;

    /// Whether every part has been drawn or skipped.
    [[nodiscard]] bool done() const noexcept { return m_y >= m_height; }
    /// Waits until `deadline` for the thread to take the next part; false if it is still busy.
    [[nodiscard]] bool wait_until(std::chrono::steady_clock::time_point deadline) const;
    /// The part to draw next (not once done()).
    [[nodiscard]] Part next() const noexcept;
    /// Leaves the next part black.
    void skip() noexcept;
    /// Draws the next part: from begin() to end() the renderer draws into it, the part's top left at (0, 0).
    annokit::core::Status begin();
    annokit::core::Status end();
    /// The finished picture, once: waits for the last part.
    [[nodiscard]] annokit::core::Result<std::vector<std::uint8_t>> take();

private:
    SdlPicture(SDL_Renderer* renderer, std::int32_t width, std::int32_t height, std::int32_t shrink, std::int32_t step);
    /// Waits for the thread; what went wrong there.
    annokit::core::Status settle();

    SDL_Renderer* m_renderer;
    SDL_Texture* m_texture = nullptr;
    std::int32_t m_width;
    std::int32_t m_height;
    std::int32_t m_shrink;
    std::int32_t m_step;   ///< a part's side in the picture
    std::int32_t m_x = 0;  ///< the next part's place in the picture
    std::int32_t m_y = 0;
    std::vector<std::uint8_t> m_pixels;  ///< the thread's while m_work runs
    std::future<annokit::core::Status> m_work;
};

}  // namespace o1602::render
