// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/render/sdl_picture.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cstddef>
#include <exception>
#include <string>
#include <utility>

#include "annokit/platform/window.hpp"

namespace o1602::render {

namespace {

using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;

/// The pixels of `read` into the picture at `to`, each the mean of `shrink` x `shrink` of them.
annokit::core::Status put_part(const Surface& read, std::int32_t width, std::int32_t height, std::int32_t shrink,
                               std::uint8_t* to, std::size_t pitch) {
    const Surface rgba(SDL_ConvertSurface(read.get(), SDL_PIXELFORMAT_RGBA32), &SDL_DestroySurface);
    if (!rgba || rgba->w != width * shrink || rgba->h != height * shrink) {
        return annokit::platform::sdl_error("SDL_ConvertSurface");
    }
    const auto* from = static_cast<const std::uint8_t*>(rgba->pixels);
    const auto from_pitch = static_cast<std::size_t>(rgba->pitch);
    const auto n = static_cast<std::size_t>(shrink);
    const std::size_t bytes = static_cast<std::size_t>(width) * 4;
    for (std::size_t row = 0; row < static_cast<std::size_t>(height); ++row, to += pitch) {
        if (n == 1) {
            std::copy_n(from + row * from_pitch, bytes, to);
        } else {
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
        for (std::size_t i = 3; i < bytes; i += 4) {
            to[i] = 255;
        }
    }
    return annokit::core::Ok{};
}

void blacken(std::vector<std::uint8_t>& rgba) {
    std::fill(rgba.begin(), rgba.end(), std::uint8_t{0});
    for (std::size_t i = 3; i < rgba.size(); i += 4) {
        rgba[i] = 255;
    }
}

}  // namespace

SdlPicture::SdlPicture(SDL_Renderer* renderer, std::int32_t width, std::int32_t height, std::int32_t shrink,
                       std::int32_t step, Rows rows)
    : m_renderer(renderer), m_width(width), m_height(height), m_shrink(shrink), m_step(step), m_rows(std::move(rows)) {}

annokit::core::Result<std::unique_ptr<SdlPicture>> SdlPicture::start(SDL_Renderer* renderer, std::int32_t width,
                                                                     std::int32_t height, std::int32_t shrink,
                                                                     std::int32_t max_side, Rows rows) {
    constexpr std::int32_t kPartSide = 1024;  // small enough that drawing one does not hold up a frame
    const std::int32_t step = (max_side > 0 ? std::min(max_side, kPartSide) : kPartSide) / shrink;
    std::unique_ptr<SdlPicture> picture(new SdlPicture(renderer, width, height, shrink, step, std::move(rows)));
    picture->m_texture =
        SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, step * shrink, step * shrink);
    if (picture->m_texture == nullptr) {
        return annokit::platform::sdl_error("SDL_CreateTexture");
    }
    picture->m_band.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(std::min(step, height)) * 4);
    blacken(picture->m_band);
    return picture;
}

SdlPicture::~SdlPicture() {
    m_given_up = true;
    if (m_work.valid()) {
        m_work.wait();
    }
    SDL_DestroyTexture(m_texture);
}

bool SdlPicture::wait_until(std::chrono::steady_clock::time_point deadline) const {
    return !m_work.valid() || m_work.wait_until(deadline) == std::future_status::ready;
}

annokit::core::Status SdlPicture::settle() {
    if (!m_work.valid()) {
        return annokit::core::Ok{};
    }
    try {
        return m_work.get();
    } catch (const std::exception& e) {  // no memory
        return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                         std::string("the picture could not be made: ") + e.what());
    }
}

SdlPicture::Part SdlPicture::next() const noexcept {
    return {m_x * m_shrink, m_y * m_shrink, std::min(m_step, m_width - m_x) * m_shrink,
            std::min(m_step, m_height - m_y) * m_shrink};
}

annokit::core::Status SdlPicture::hand_on(std::size_t height) {
    const std::span<const std::uint8_t> band(m_band);
    const std::size_t pitch = static_cast<std::size_t>(m_width) * 4;
    constexpr std::size_t kRows = 32;  // packing them takes a few hundredths of a second: giving up is quick
    for (std::size_t y = 0; y < height && !m_given_up; y += kRows) {
        if (auto status = m_rows(band.subspan(y * pitch, std::min(kRows, height - y) * pitch)); !status) {
            return status;
        }
    }
    blacken(m_band);
    return annokit::core::Ok{};
}

annokit::core::Status SdlPicture::move_on(std::function<annokit::core::Status()> put) {
    const auto height = static_cast<std::size_t>(std::min(m_step, m_height - m_y));
    m_x += m_step;
    const bool band_done = m_x >= m_width;
    if (band_done) {
        m_x = 0;
        m_y += m_step;
    }
    if (!put && !band_done) {
        return annokit::core::Ok{};
    }
    if (auto status = settle(); !status) {
        return status;
    }
    try {
        m_work = std::async(std::launch::async, [this, put = std::move(put), band_done, height] {
            auto status = put ? put() : annokit::core::Status(annokit::core::Ok{});
            return status && band_done ? hand_on(height) : status;
        });
    } catch (const std::exception& e) {  // no thread or no memory
        return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                         std::string("the picture could not be made: ") + e.what());
    }
    return annokit::core::Ok{};
}

annokit::core::Status SdlPicture::skip() {
    return move_on({});
}

annokit::core::Status SdlPicture::begin() {
    if (!SDL_SetRenderTarget(m_renderer, m_texture)) {
        return annokit::platform::sdl_error("SDL_SetRenderTarget");
    }
    SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 255);
    SDL_RenderClear(m_renderer);
    return annokit::core::Ok{};
}

annokit::core::Status SdlPicture::end() {
    const Part part = next();
    const SDL_Rect area{0, 0, part.width, part.height};
    Surface read(SDL_RenderReadPixels(m_renderer, &area), &SDL_DestroySurface);
    auto read_error = read ? annokit::core::Status(annokit::core::Ok{})
                           : annokit::core::Status(annokit::platform::sdl_error("SDL_RenderReadPixels"));
    SDL_SetRenderTarget(m_renderer, nullptr);
    if (!read_error) {
        return read_error;
    }
    const std::size_t pitch = static_cast<std::size_t>(m_width) * 4;
    std::uint8_t* to = m_band.data() + static_cast<std::size_t>(m_x) * 4;
    // std::function wants what it holds to be copyable, which a unique_ptr is not.
    return move_on([read = std::make_shared<const Surface>(std::move(read)), w = part.width / m_shrink,
                    h = part.height / m_shrink, shrink = m_shrink, to,
                    pitch] { return put_part(*read, w, h, shrink, to, pitch); });
}

}  // namespace o1602::render
