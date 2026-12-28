// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer: screenshots and the picture of the whole map.
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

#include "local_time.hpp"
#include "map_viewer.hpp"
#include "viewer_parts.hpp"

#include "annokit/core/file.hpp"
#include "annokit/core/png_writer.hpp"

#include "o1602/render/world_renderer.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

void MapViewer::request_screenshot() {
    finish_screenshot(true);  // its name is taken
    // Read in the next present(), when the frame is complete.
    m_screenshot = ScreenshotRequest{next_screenshot_path(), true};
}

void MapViewer::request_map_picture() {
    notify(ui::tr("notice.map_picture_busy"), "notice.map_picture_busy");
    m_map_picture_wanted = !m_map_picture;  // one at a time: each takes much memory
}

annokit::core::Status MapViewer::take_map_picture() {
    const render::MapPicturePlan plan = render::map_picture_plan(render::fit_view(m_camera.view(), m_state->world));
    if (auto status = ensure_graphics(plan.view.zoom); !status) {
        return status;
    }
    // The figures all over the map, not only those on screen; the next frame narrows them again.
    if (!m_editor) {
        update_ambient(render::TileBox{});
        m_soldiers.sync(m_state->world, m_buildings, m_figures, m_tick_fraction);
        m_walkers.show(m_state->world, m_buildings, render::TileBox{});
    }
    collect_effects();
    ZoomGraphics& graphics = *m_graphics[static_cast<std::size_t>(plan.view.zoom)];
    render::WorldLayers layers = world_layers(graphics);
    layers.effects = &m_effects;
    auto picture = MapPicture::take(
        {m_state->world, m_state->simulation.vision(), m_buildings, m_clock, layers, graphics, !m_software_renderer},
        plan, m_window->sdl_renderer(), m_window->max_texture_size(), next_screenshot_path("map"));
    if (!picture) {
        return picture.error();
    }
    m_map_picture = std::move(picture).value();
    return annokit::core::Ok{};
}

void MapViewer::draw_map_picture(bool wait) {
    if (!m_map_picture) {
        return;
    }
    // Few enough that the game stays fluent; a part begun is drawn to its end.
    constexpr std::chrono::milliseconds kPerFrame{4};
    auto drawn = m_map_picture->draw_until(std::chrono::steady_clock::now() + kPerFrame);
    while (wait && drawn && !*drawn) {
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
        drawn = m_map_picture->draw_until(std::chrono::steady_clock::now() + kPerFrame);
    }
    if (drawn && !*drawn) {
        return;
    }
    const std::unique_ptr<MapPicture> picture = std::move(m_map_picture);
    if (!drawn) {
        map_picture_failed(drawn.error());
        return;
    }
    const std::string file = annokit::core::path_to_utf8(picture->path().filename());
    notify(ui::tr("notice.screenshot_saved", {ui::from_utf8(file)}), "notice.screenshot_saved " + file);
}

void MapViewer::give_up_map_picture() {
    if (std::exchange(m_map_picture, nullptr)) {
        map_picture_failed(annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                                     "the graphics were loaded again meanwhile"));
    }
}

void MapViewer::map_picture_failed(const annokit::core::Error& error) {
    notify(ui::tr("notice.screenshot_failed", {ui::error_text(error, "map picture")}), "notice.screenshot_failed");
}

std::filesystem::path MapViewer::next_screenshot_path(const std::string& name) {
    const std::filesystem::path folder = data_folder() / "screenshots";
    char stamp[32] = "";
    if (const auto local = local_time()) {
        std::strftime(stamp, sizeof stamp, "-%Y%m%d-%H%M%S", &*local);
    }
    std::filesystem::path path = folder / (name + stamp + ".png");
    std::error_code ec;
    for (int n = 2; std::filesystem::exists(path, ec) && n < 1000; ++n) {
        path = folder / (name + stamp + "-" + std::to_string(n) + ".png");
    }
    return path;
}

annokit::core::Result<std::future<annokit::core::Status>> MapViewer::start_screenshot(
    const std::filesystem::path& path) {
    using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;
    Surface frame(SDL_RenderReadPixels(m_window->sdl_renderer(), nullptr), &SDL_DestroySurface);
    if (!frame) {
        return annokit::platform::sdl_error("SDL_RenderReadPixels");
    }
    auto write = [path, frame = std::move(frame)]() -> annokit::core::Status {
        const Surface rgba(SDL_ConvertSurface(frame.get(), SDL_PIXELFORMAT_RGBA32), &SDL_DestroySurface);
        if (!rgba) {
            return annokit::platform::sdl_error("SDL_ConvertSurface");
        }
        const auto width = static_cast<std::uint32_t>(rgba->w);
        const auto height = static_cast<std::uint32_t>(rgba->h);
        std::vector<std::uint8_t> pixels(std::size_t{width} * height * 4);
        for (std::uint32_t y = 0; y < height; ++y) {
            const auto* row =
                static_cast<const std::uint8_t*>(rgba->pixels) + std::size_t{y} * static_cast<std::size_t>(rgba->pitch);
            std::copy_n(row, std::size_t{width} * 4,
                        pixels.begin() + static_cast<std::ptrdiff_t>(std::size_t{y} * width * 4));
        }
        for (std::size_t i = 3; i < pixels.size(); i += 4) {
            pixels[i] = 255;
        }
        if (path.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(path.parent_path(), ec);
        }
        return annokit::core::write_png_rgba(path, width, height, pixels);
    };
    try {
        return std::async(std::launch::async, std::move(write));
    } catch (const std::exception& e) {  // no thread
        return annokit::core::make_error(annokit::core::ErrorCode::PlatformError, e.what());
    }
}

void MapViewer::finish_screenshot(bool wait) {
    if (!m_screenshot_job || (!wait && !is_ready(m_screenshot_job->written))) {
        return;
    }
    ScreenshotJob job = std::move(*m_screenshot_job);
    m_screenshot_job.reset();
    const annokit::core::Status status = result_of(job.written);
    m_screenshot_error.reset();
    if (!status) {
        m_screenshot_error = status.error().message;
    }
    if (!job.request.notify) {
        return;
    }
    if (status) {
        const std::string file = annokit::core::path_to_utf8(job.request.path.filename());
        notify(ui::tr("notice.screenshot_saved", {ui::from_utf8(file)}), "notice.screenshot_saved " + file);
    } else {
        notify(ui::tr("notice.screenshot_failed", {ui::error_text(status.error(), "screenshot")}),
               "notice.screenshot_failed");
    }
}

}  // namespace o1602::app
