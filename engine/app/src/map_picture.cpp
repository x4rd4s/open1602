// SPDX-License-Identifier: GPL-3.0-or-later
#include "map_picture.hpp"

#include <exception>
#include <string>
#include <utility>

namespace o1602::app {

MapPicture::MapPicture(const Source& source, const render::MapPicturePlan& plan,
                       std::unique_ptr<render::SdlPicture> picture)
    : m_plan(plan),
      m_world(source.world),
      m_vision(source.vision),
      m_buildings(source.buildings),
      m_figures(*source.layers.figures),
      m_banners(*source.layers.banners),
      m_clock(source.clock, m_buildings),
      m_ship_trail(*source.layers.ship_trail),
      m_ship_smoke(*source.layers.ship_smoke),
      m_production_phases(*source.layers.production_phases),
      m_building_figures(*source.layers.building_figures),
      m_effects(*source.layers.effects),
      m_layers(source.layers),
      m_graphics(source.graphics),
      m_blend(source.blend),
      m_picture(std::move(picture)) {
    m_land_figures.reserve(source.layers.land_figures.size());
    m_layers.land_figures.clear();
    for (const auto* list : source.layers.land_figures) {
        m_layers.land_figures.push_back(&m_land_figures.emplace_back(*list));
    }
    m_veil.set(&m_vision, m_layers.local_player);
    m_veil.update(m_world, m_clock.elapsed_ms());
    m_layers.veil = &m_veil;
    m_layers.figures = &m_figures;
    m_layers.banners = &m_banners;
    m_layers.ship_trail = &m_ship_trail;
    m_layers.ship_smoke = &m_ship_smoke;
    m_layers.production_phases = &m_production_phases;
    m_layers.building_figures = &m_building_figures;
    m_layers.effects = &m_effects;
    m_layers.tile_marks = nullptr;
    m_layers.lighting = nullptr;
    m_layers.sprite_tints = nullptr;
    m_layers.sprite_checker = nullptr;
    m_layers.ghost_cells = nullptr;
}

annokit::core::Result<std::unique_ptr<MapPicture>> MapPicture::take(const Source& source,
                                                                    const render::MapPicturePlan& plan,
                                                                    SDL_Renderer* renderer, std::int32_t max_side) {
    try {
        auto picture = render::SdlPicture::start(renderer, plan.width, plan.height, plan.shrink, max_side);
        if (!picture) {
            return picture.error();
        }
        return std::unique_ptr<MapPicture>(new MapPicture(source, plan, std::move(picture).value()));
    } catch (const std::exception& e) {  // the copy of a large world may find no memory
        return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                         std::string("the picture could not be made: ") + e.what());
    }
}

annokit::core::Result<bool> MapPicture::draw_until(std::chrono::steady_clock::time_point deadline) {
    const render::WorldGraphics& graphics = m_graphics.graphics;
    while (!m_picture->done() && m_picture->wait_until(deadline)) {
        const render::SdlPicture::Part part = m_picture->next();
        render::build_world_draw_list(m_world, m_buildings, m_clock, m_plan.view,
                                      render::Viewport{part.x, part.y, part.width, part.height}, m_layers, m_commands,
                                      m_scratch);
        if (m_commands.empty()) {
            m_picture->skip();  // beyond the map's edge
        } else {
            render::season_fade_commands(m_commands, graphics.season_fade, m_layers.season_progress, graphics.atlas,
                                         m_plan.view, m_fade_scratch, m_blend);
            render::dock_snow_commands(m_commands, graphics.dock_snow);
            if (auto status = m_picture->begin(); !status) {
                return status.error();
            }
            m_graphics.renderer->draw(m_commands, part.x, part.y, 1.0);
            if (auto status = m_picture->end(); !status) {
                return status.error();
            }
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            break;
        }
    }
    return m_picture->done() && m_picture->wait_until(deadline);
}

}  // namespace o1602::app
