// SPDX-License-Identifier: GPL-3.0-or-later
//
// The picture of the whole map (Shift+F12) while the game goes on: a copy of everything the map is
// drawn from, taken in one frame, and the picture drawn from it and written over the next ones.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

#include "zoom_graphics.hpp"

#include "annokit/core/png_writer.hpp"
#include "annokit/core/result.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/render/animation_clock.hpp"
#include "o1602/render/banner.hpp"
#include "o1602/render/camera.hpp"
#include "o1602/render/map_veil.hpp"
#include "o1602/render/sdl_picture.hpp"
#include "o1602/render/ship_trail.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/sim/vision.hpp"
#include "o1602/sim/world.hpp"

namespace o1602::app {

class MapPicture {
public:
    /// What the map is drawn from now.
    struct Source {
        const sim::World& world;
        const sim::Vision& vision;
        const assets::BuildingTable& buildings;
        const render::AnimationClock& clock;
        /// With figures, banners, building_figures, effects, ship_smoke, ship_trail and
        /// production_phases; the veil is made from `vision`. Tile marks and the like are left out.
        const render::WorldLayers& layers;
        /// Not copied: they stay as they are until the picture is drawn or given up.
        ZoomGraphics& graphics;
        bool blend = true;  ///< season_fade_commands
    };

    /// The picture goes into the PNG `path`; given up before it is done, it leaves no file.
    [[nodiscard]] static annokit::core::Result<std::unique_ptr<MapPicture>> take(const Source& source,
                                                                                 const render::MapPicturePlan& plan,
                                                                                 SDL_Renderer* renderer,
                                                                                 std::int32_t max_side,
                                                                                 const std::filesystem::path& path);

    /// Draws parts until `deadline`, none while the thread that takes and packs them is busy.
    /// Not between SDL_RenderClear and the frame's present. True once the PNG is written.
    annokit::core::Result<bool> draw_until(std::chrono::steady_clock::time_point deadline);
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return m_path; }

private:
    MapPicture(const Source& source, const render::MapPicturePlan& plan, const std::filesystem::path& path,
               annokit::core::PngFile file);

    std::filesystem::path m_path;
    render::MapPicturePlan m_plan;
    sim::World m_world;
    sim::Vision m_vision;
    assets::BuildingTable m_buildings;
    assets::FigureTable m_figures;
    render::BannerTable m_banners;
    render::AnimationClock m_clock;
    render::ShipTrail m_ship_trail;
    render::MapVeil m_veil;
    render::ShipSmokeMap m_ship_smoke;
    render::ProductionPhases m_production_phases;
    std::vector<render::BuildingFigure> m_building_figures;
    std::vector<render::EffectFigure> m_effects;
    std::vector<std::vector<render::FigureInstance>> m_land_figures;
    render::WorldLayers m_layers;  ///< of the copies above
    ZoomGraphics& m_graphics;
    bool m_blend;
    std::vector<render::DrawCommand> m_commands;
    std::vector<render::DrawCommand> m_fade_scratch;
    render::DrawListScratch m_scratch;
    annokit::core::PngFile m_file;  ///< m_picture's thread writes into it
    std::unique_ptr<render::SdlPicture> m_picture;
};

}  // namespace o1602::app
