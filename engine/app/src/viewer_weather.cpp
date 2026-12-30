// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer: weather, day and night, and the life around: effects, birds, sounds.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include "map_viewer.hpp"

#include "o1602/assets/data_fixes.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

void MapViewer::apply_production_events() {
    const std::vector<sim::ProductionEvent> production = m_state->simulation.take_production_events();
    if (m_hud != nullptr && m_hud->texts() != nullptr) {
        m_stock_notes.add(m_state->world, m_buildings, *m_hud->texts(), production, m_local_player, stock_note_time());
    }
    for (const sim::ProductionEvent& e : production) {
        if (e.kind != sim::ProductionEvent::Kind::Started && e.kind != sim::ProductionEvent::Kind::Stopped) {
            continue;
        }
        // The picture continues smoothly; the phase follows the animation clock and so stays with
        // the presentation, the game state keeps its own (ADR 0004).
        const sim::Production& p = m_state->world.productions()[e.production];
        const sim::MapCell& cell = m_state->world.islands()[p.island].map.top(p.x, p.y);
        if (const assets::BuildingType* b = m_buildings.by_sprite(cell.sprite)) {
            const std::uint8_t phase = m_production_phases.get(e.production).value_or(p.anim_phase);
            m_production_phases.set(e.production,
                                    render::phase_after_change(*b, phase, m_clock.frame(*b),
                                                               e.kind == sim::ProductionEvent::Kind::Started));
        }
    }
    // Messages for the local player.
    show_notices(m_events.production_events(m_state->world, m_local_player, production));
    show_notices(m_events.city_events(m_state->world, m_state->simulation.vision(), m_local_player,
                                      m_state->simulation.take_city_events()));
    const std::vector<sim::ShipEvent> ship_events = m_state->simulation.take_ship_events();
    m_sound->ships(m_state->world, m_figures, ship_events, m_local_player, m_state->world.time_ms());
    show_notices(m_events.ship_events(m_state->world, m_local_player, ship_events));
    m_combat.ships(m_state->world, m_figures, ship_events);
    show_notices(m_events.disaster_events(m_state->world, m_local_player, m_state->simulation.take_disaster_events()));
    show_notices(m_events.island_events(m_state->world, m_local_player, m_state->simulation.take_island_events()));
    show_notices(m_events.volcano_events(m_state->world, m_local_player, m_state->simulation.take_volcano_events()));
}

void MapViewer::collect_effects() {
    m_effects.clear();
    const sim::VolcanoState& v = m_state->world.volcanoes();
    for (const sim::Eruption& e : v.eruptions) {
        const sim::WorldIsland& island = m_state->world.islands()[e.crater.island];
        render::EffectFigure f;
        f.x = island.x + e.crater.x + 2.0;  // the centre of the 4x4 mountain
        f.y = island.y + e.crater.y + 2.0;
        f.z = sim::kVolcanoHeight;
        f.figure = sim::kFigureVolcano;
        f.island = e.crater.island;
        m_effects.push_back(f);
    }
    // Between the ticks, so that the lava flies smoothly at any frame rate.
    const auto now_us = static_cast<std::uint64_t>(
        (static_cast<double>(m_state->world.time_ms()) + m_tick_fraction * sim::Simulation::kTickMs) * 1000.0);
    for (const sim::LavaLump& p : v.lava) {
        const sim::LavaPoint at = sim::lava_position(p, now_us);
        render::EffectFigure f;
        f.x = at.x;
        f.y = at.y;
        f.z = at.z;
        f.ground = sim::lava_ground(m_state->world, m_buildings, at.x, at.y);
        f.figure = sim::kFigureLava;
        f.island = p.island;
        f.anim = p.anim;
        f.phase = static_cast<std::uint32_t>(p.launch_us / 1000);
        m_effects.push_back(f);
    }
    const auto& combat = m_combat.effects();
    m_effects.insert(m_effects.end(), combat.begin(), combat.end());
    const auto& ambient = m_ambient.effects();
    m_effects.insert(m_effects.end(), ambient.begin(), ambient.end());
}

void MapViewer::update_ambient(const render::TileBox& drawn) {
    // Decided tick by tick through the simulation's observer; here only the pictures and sounds.
    std::int32_t w = 0;
    std::int32_t h = 0;
    m_window->output_size(w, h);
    render::AmbientView view;
    view.game_speed = m_state->simulation.speed();
    view.tick_fraction = m_tick_fraction;
    view.local_player = m_local_player;
    // Islands on screen: those overlapping the box of the tiles at the screen's corners and edges.
    std::uint32_t x0 = m_state->world.width();
    std::uint32_t y0 = m_state->world.height();
    std::uint32_t x1 = 0;
    std::uint32_t y1 = 0;
    for (const double u : {0.0, 0.5, 1.0}) {
        for (const double v : {0.0, 0.5, 1.0}) {
            if (const auto t = m_camera.tile_at_screen(u * w, v * h)) {
                x0 = std::min(x0, t->x);
                y0 = std::min(y0, t->y);
                x1 = std::max(x1, t->x);
                y1 = std::max(y1, t->y);
            }
        }
    }
    view.drawn = drawn;
    m_drawn_tiles = view.drawn;
    view.islands.assign(m_state->world.islands().size(), false);
    for (std::size_t i = 0; i < m_state->world.islands().size(); ++i) {
        const sim::WorldIsland& island = m_state->world.islands()[i];
        view.islands[i] = island.x <= x1 && island.x + island.map.width() > x0 && island.y <= y1 &&
                          island.y + island.map.height() > y0;
    }
    m_ambient.frame(m_state->world, m_buildings, m_figures, view);
    std::vector<render::AmbientSound> sounds = m_ambient.take_sounds();
    if (m_app_settings.display.precipitation && !m_editor && m_rain_shown + m_snow_shown > 0.1F) {
        std::erase_if(sounds,
                      [](const render::AmbientSound& s) { return s.kind == render::AmbientSound::Kind::Birds; });
    }
    m_sound->scenery(sounds);
}

void MapViewer::place_listener() {
    const render::Viewport v = m_camera.viewport();
    const render::WorldView view = m_camera.view();
    const double cx = v.left + v.width / 2.0;
    const double cy = v.top + v.height / 2.0;
    const double hw = std::max(1.0, v.width / 2.0);
    const double hh = std::max(1.0, v.height / 2.0);
    const double large_per_pixel = m_camera.scale() / m_camera.magnification();
    m_sound->set_view(
        [view, cx, cy, hw, hh](double tx, double ty) {
            // World pixels of the point: the tile centres around it, in between by its fraction.
            const auto x0 = static_cast<std::uint32_t>(std::max(0.0, std::floor(tx)));
            const auto y0 = static_cast<std::uint32_t>(std::max(0.0, std::floor(ty)));
            std::int32_t ax = 0;
            std::int32_t ay = 0;
            std::int32_t bx = 0;
            std::int32_t by = 0;
            std::int32_t c_x = 0;
            std::int32_t c_y = 0;
            render::world_tile_center(view, x0, y0, ax, ay);
            render::world_tile_center(view, x0 + 1, y0, bx, by);
            render::world_tile_center(view, x0, y0 + 1, c_x, c_y);
            const double fx = tx - x0;
            const double fy = ty - y0;
            const double px = ax + fx * (bx - ax) + fy * (c_x - ax);
            const double py = ay + fx * (by - ay) + fy * (c_y - ay);
            return std::make_pair(static_cast<float>((px - cx) / hw), static_cast<float>((py - cy) / hh));
        },
        static_cast<float>(v.width), static_cast<float>(v.height),
        // The view in pixels of the large zoom level, and how large it is drawn.
        audio::scenery_reach(v.width * large_per_pixel, v.height * large_per_pixel, m_camera.magnification()));
}

std::uint64_t MapViewer::day_light_time() const {
    // The forced hours (Shift+N) in thousandths of the day: full day, the orange hour, deep night,
    // the dawn.
    static constexpr std::array<std::uint64_t, 5> kHour{0, 300, 620, 780, 960};
    return m_hour_cheat == HourCheat::Off ? m_state->simulation.game_time_ms()
                                          : kHour[static_cast<std::size_t>(m_hour_cheat)] * render::kDayLengthMs / 1000;
}

void MapViewer::draw_day_light() {
    // The hour's light over the map; the interface drawn after it stays as it is.
    m_day_light->draw(render::day_light(day_light_time()));
}

void MapViewer::draw_window_lights(ZoomGraphics& graphics) {
    // The lit windows, hidden where something stands before them, drawn as the map was.
    const std::uint8_t glow = render::night_glow(day_light_time());
    if (glow == 0) {
        m_light_canvas->idle();
        return;
    }
    render::window_light_commands(m_commands, graphics.graphics.window_lights, graphics.graphics.fire_glow,
                                  graphics.graphics.atlas, render::day_light(day_light_time()), glow,
                                  m_camera.view().zoom, m_light_commands);
    if (!m_light_commands.empty() && m_light_canvas->begin(m_map_plan)) {
        graphics.renderer->draw(m_light_commands, m_map_origin_x, m_map_origin_y, m_map_scale);
        m_light_canvas->end_added(render::window_light_strength(glow));
    }
}

void MapViewer::draw_weather() {
    // Whether it rains comes from the game time (the same for every player), the drops' fall from
    // the weather's clock: the real time, stopped while the game is paused.
    const std::uint64_t now = annokit::platform::real_ticks_ms();
    const std::uint64_t delta = m_weather_real_ms == 0 ? 0 : now - m_weather_real_ms;
    m_weather_real_ms = now;
    if (!m_state->simulation.paused()) {
        m_weather_ms += delta;
    }
    update_land_in_view();
    // No rain or snow falls while an island on screen has a drought.
    // Where most of the land on screen is tropical, showers come as its dry or rainy season has them.
    const render::Rainfall rainfall = !seasons_shown() || m_tropical_in_view < 0.5F ? render::Rainfall{}
                                      : render::dry_season(wanted_season())         ? render::kDrySeason
                                                                                    : render::kRainySeason;
    float strength = m_drought_in_view ? 0.0F : render::precipitation(m_state->simulation.game_time_ms(), rainfall);
    bool storm = render::thunderstorm(m_state->simulation.game_time_ms(), rainfall);
    bool snow = wanted_season() == render::Season::Winter;
    switch (m_weather_cheat) {
        case WeatherCheat::Off:
            break;
        case WeatherCheat::Rain:
        case WeatherCheat::Storm:
        case WeatherCheat::Snow:
            strength = 1.0F;
            snow = m_weather_cheat == WeatherCheat::Snow;
            storm = m_weather_cheat == WeatherCheat::Storm;
            break;
        case WeatherCheat::Dry:
            strength = 0.0F;
            break;
    }
    // Rain and snow ease in and out over a few seconds, also when the season turns one into the
    // other; they stand while the game is paused.
    const bool paused = m_state->simulation.paused();
    const std::uint64_t step = paused ? 0 : delta;
    constexpr float kChangePerSecond = 0.4F;
    // No snow falls over the southern half of the map: winter brings rain there.
    const float tropics = snow && m_weather_cheat != WeatherCheat::Snow ? m_tropics_in_view : 0.0F;
    m_rain_shown = render::approach(m_rain_shown, snow ? strength * tropics : strength, kChangePerSecond, step);
    m_snow_shown = render::approach(m_snow_shown, snow ? strength * (1.0F - tropics) : 0.0F, kChangePerSecond, step);
    m_storm_shown = render::approach(m_storm_shown, storm && !snow ? 1.0F : 0.0F, kChangePerSecond, step);
    // Lightning in a thunderstorm of rain; its thunder follows the later, the farther it struck.
    const std::uint64_t game_ms = m_state->simulation.game_time_ms();
    if (m_lightning_checked > game_ms) {
        m_lightning_checked = game_ms;  // another game
    }
    const auto strike =
        render::lightning(m_lightning_checked, game_ms, m_weather_cheat == WeatherCheat::Storm, rainfall);
    m_lightning_checked = game_ms;
    if (strike && m_rain_shown > 0.5F && m_weather_cheat != WeatherCheat::Dry) {
        m_strike = strike;
        m_strike_ms = m_weather_ms;
        m_thunder_due = m_weather_ms + 300 + static_cast<std::uint64_t>(3500.0F * strike->distance);
    }
    if (m_thunder_due && m_strike && m_weather_ms >= *m_thunder_due) {
        const float far = m_strike->distance;
        // shortcut: the thunder pans by the strike's game time, not a place on the map; good
        // enough for a sound with no place.
        const float pan = 0.6F * (static_cast<float>(m_strike->game_ms % 1000) / 500.0F - 1.0F);
        m_sound->thunder(far < 0.35F, 1.0F - 0.6F * far, pan);
        m_thunder_due.reset();
    }
    render::DropView view;
    m_window->output_size(view.width, view.height);
    if (m_hud) {  // the game view starts at the window's corner; drops under the panel are never seen
        view.width = std::min(view.width, m_hud->game_view().w);
        view.height = std::min(view.height, m_hud->game_view().h);
    }
    // The drops scroll with the map, by the screen point of its corner.
    double ax = 0.0;
    double ay = 0.0;
    m_camera.world_to_screen(0.0, 0.0, ax, ay);
    view.scale = render::drop_scale(m_camera.magnification(), static_cast<double>(m_display_pixel_scale));
    m_drop_motion.advance(ax, ay, m_camera.magnification(), view.scale, step);
    view.scroll_x = static_cast<float>(m_drop_motion.scroll_x);
    view.scroll_y = static_cast<float>(m_drop_motion.scroll_y);
    view.fallen = static_cast<float>(m_drop_motion.fallen);
    render::falling_drops(m_rain_shown * (1.0F + 0.7F * m_storm_shown), false, m_weather_ms, view, m_drops);
    render::falling_drops(m_snow_shown, true, m_weather_ms, view, m_flakes);
    m_weather->draw(m_rain_shown, m_drops, m_snow_shown, m_flakes, m_storm_shown);
    if (m_strike) {
        m_weather->flash(render::lightning_flash(m_weather_ms - m_strike_ms, m_strike->distance));
    }
}

void MapViewer::update_land_in_view() {
    // From a coarse grid of screen points; over open sea the shares of snow-free and tropical land stay the
    // last land's, but a drought left behind no longer keeps the rain away.
    std::int32_t w = 0;
    std::int32_t h = 0;
    m_window->output_size(w, h);
    constexpr int kSteps = 8;
    render::LandWeather seen;
    for (int i = 0; i < kSteps; ++i) {
        for (int j = 0; j < kSteps; ++j) {
            const auto t = m_camera.tile_at_screen((i + 0.5) * w / kSteps, (j + 0.5) * h / kSteps);
            if (t) {
                seen.add(m_state->world, t->x, t->y);
            }
        }
    }
    if (seen.land > 0) {
        m_tropics_in_view = static_cast<float>(seen.snow_free) / static_cast<float>(seen.land);
        m_tropical_in_view = static_cast<float>(seen.tropical) / static_cast<float>(seen.land);
    }
    m_drought_in_view = seen.drought;
}

void MapViewer::cycle_weather() {
    static constexpr std::array<std::pair<WeatherCheat, const char*>, 5> kNext{{
        {WeatherCheat::Rain, "notice.weather_rain"},
        {WeatherCheat::Storm, "notice.weather_storm"},
        {WeatherCheat::Snow, "notice.weather_snow"},
        {WeatherCheat::Dry, "notice.weather_dry"},
        {WeatherCheat::Off, "notice.weather_off"},
    }};
    const auto& [next, key] = kNext[static_cast<std::size_t>(m_weather_cheat)];
    m_weather_cheat = next;
    notify(ui::tr(key), key);
}

void MapViewer::cycle_hour() {
    static constexpr std::array<std::pair<HourCheat, const char*>, 5> kNext{{
        {HourCheat::Day, "notice.hour_day"},
        {HourCheat::Evening, "notice.hour_evening"},
        {HourCheat::Night, "notice.hour_night"},
        {HourCheat::Dawn, "notice.hour_dawn"},
        {HourCheat::Off, "notice.hour_off"},
    }};
    const auto& [next, key] = kNext[static_cast<std::size_t>(m_hour_cheat)];
    m_hour_cheat = next;
    notify(ui::tr(key), key);
}

}  // namespace o1602::app
