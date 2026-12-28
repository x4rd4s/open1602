// SPDX-License-Identifier: GPL-3.0-or-later
//
// Pictures larger than a texture can be: drawn part by part into one, as many a frame as there is
// time for. Each part is read back by a thread of its own, which hands on every finished band of rows:
// the picture is never in memory as a whole.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <span>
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

    /// Takes the next rows of the picture (opaque RGBA), from the top; not on the caller's thread.
    using Rows = std::function<annokit::core::Status(std::span<const std::uint8_t>)>;

    /// A picture of `width` x `height` pixels for `rows` (black where nothing is drawn), each the mean of
    /// `shrink` x `shrink` drawn ones. `max_side`: the largest texture the renderer makes (0: unknown).
    /// Its texture is `renderer`'s: it goes before the renderer does.
    [[nodiscard]] static annokit::core::Result<std::unique_ptr<SdlPicture>> start(SDL_Renderer* renderer,
                                                                                  std::int32_t width,
                                                                                  std::int32_t height,
                                                                                  std::int32_t shrink,
                                                                                  std::int32_t max_side, Rows rows);
    /// Before finish(): the rows still to come are given up.
    ~SdlPicture();
    SdlPicture(const SdlPicture&) = delete;
    SdlPicture& operator=(const SdlPicture&) = delete;

    /// Whether every part has been drawn or skipped.
    [[nodiscard]] bool done() const noexcept { return m_y >= m_height; }
    /// Waits until `deadline` for the thread to take the next part; false if it is still busy.
    [[nodiscard]] bool wait_until(std::chrono::steady_clock::time_point deadline) const;
    /// The part to draw next (not once done()).
    [[nodiscard]] Part next() const noexcept;
    /// Leaves the next part black. Like begin() only when wait_until() said true.
    annokit::core::Status skip();
    /// Draws the next part: from begin() to end() the renderer draws into it, the part's top left at (0, 0).
    annokit::core::Status begin();
    annokit::core::Status end();
    /// Once done(): waits until `rows` has taken the last ones.
    annokit::core::Status finish() { return settle(); }

private:
    SdlPicture(SDL_Renderer* renderer, std::int32_t width, std::int32_t height, std::int32_t shrink, std::int32_t step,
               Rows rows);
    /// Waits for the thread; what went wrong there.
    annokit::core::Status settle();
    /// Moves on to the next part; the band is handed on when this one ends it. On m_work's thread `put`
    /// first puts the part's pixels into the band.
    annokit::core::Status move_on(std::function<annokit::core::Status()> put);
    annokit::core::Status hand_on(std::size_t height);

    SDL_Renderer* m_renderer;
    SDL_Texture* m_texture = nullptr;
    std::int32_t m_width;
    std::int32_t m_height;
    std::int32_t m_shrink;
    std::int32_t m_step;   ///< a part's side in the picture
    std::int32_t m_x = 0;  ///< the next part's place in the picture
    std::int32_t m_y = 0;
    std::vector<std::uint8_t> m_band;  ///< the rows of the parts side by side; the thread's while m_work runs
    Rows m_rows;
    std::atomic<bool> m_given_up = false;
    std::future<annokit::core::Status> m_work;
};

}  // namespace o1602::render
