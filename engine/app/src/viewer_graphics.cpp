// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer: the pictures of the zoom levels and seasons, the renderer and its textures, the cursors.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <tuple>
#include <utility>

#include "map_viewer.hpp"
#include "mod_rules.hpp"
#include "tile_status.hpp"
#include "viewer_parts.hpp"

#include "annokit/core/file.hpp"

#include "o1602/assets/cursor_resource.hpp"
#include "o1602/assets/data_fixes.hpp"
#include "o1602/assets/game_data.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/render/river_holes.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

struct ForcedSeason {
    render::Season season = render::Season::Summer;
    float progress = 1.0F;
};

/// O1602_SEASON=spring|summer|autumn|winter: always that season (to look at one), even with the
/// switch off; with :P after it, P percent of the way from the season before.
const std::optional<ForcedSeason>& forced_season() {
    static const std::optional<ForcedSeason> forced = []() -> std::optional<ForcedSeason> {
        const auto value = annokit::core::environment_variable("O1602_SEASON");
        if (!value) {
            return std::nullopt;
        }
        const std::string name = value->substr(0, value->find(':'));
        for (std::size_t i = 0; i < kSeasonNames.size(); ++i) {
            if (name == kSeasonNames[i]) {
                const float percent =
                    name.size() < value->size() ? std::strtof(value->c_str() + name.size() + 1, nullptr) : 100.0F;
                return ForcedSeason{static_cast<render::Season>(i), std::clamp(percent / 100.0F, 0.0F, 1.0F)};
            }
        }
        return std::nullopt;
    }();
    return forced;
}

/// The next page goes to the GPU, and its pixels go.
annokit::core::Status upload_page(ZoomGraphics& level, bool& done) {
    auto status = level.renderer->upload_step(level.graphics.atlas, done);
    level.graphics.atlas.drop_pixels(level.renderer->uploaded_pages());
    return status;
}

}  // namespace

bool indexed_textures([[maybe_unused]] SDL_Renderer* renderer) {
#if SDL_VERSION_ATLEAST(3, 4, 0)
    const auto* formats = static_cast<const SDL_PixelFormat*>(SDL_GetPointerProperty(
        SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_TEXTURE_FORMATS_POINTER, nullptr));
    for (; formats != nullptr && *formats != SDL_PIXELFORMAT_UNKNOWN; ++formats) {
        if (*formats == SDL_PIXELFORMAT_INDEX8) {
            return true;
        }
    }
#endif
    return false;
}

const char* zoom_name(render::Zoom zoom) {
    switch (zoom) {
        case render::Zoom::Large:
            return "GFX";
        case render::Zoom::Medium:
            return "MGFX";
        default:
            return "SGFX";
    }
}

render::GraphicsOptions MapViewer::make_graphics_options(render::Season season, bool fade) const {
    render::GraphicsOptions options;
    options.page_size = m_window->max_texture_size() >= 4096 ? 4096U : 2048U;
    options.indexed_pages = m_app_settings.display.indexed_textures && indexed_textures(m_window->sdl_renderer());
    options.derive_missing_sheets = m_options.derive_small_figures;
    options.dither = m_app_settings.display.classic_graphics;
    options.season = season;
    options.blossoms = seasons_on();
    options.fade_season = fade;
    options.dock_sprites = render::dock_sprites(m_buildings);
    options.mouth_sprites = render::mouth_sprites(m_buildings);
    options.road_pieces = render::road_pieces(m_buildings);
    if (m_app_settings.data_fixes && !m_options.original_data) {
        options.river_sprites = render::river_sprites(m_buildings);
    }
    if (season != render::Season::Summer || fade) {
        options.sea_sprites = render::sea_sprites(m_buildings);
        options.nature_sprites = render::nature_sprites(m_buildings);
        options.ground_sprites = render::ground_sprites(m_buildings);
        options.forest_sprites = render::forest_sprites(m_buildings);
        options.field_sprites = render::field_sprites(m_buildings);
        options.autumn_tones = render::autumn_tree_tones(m_buildings);
        options.road_sprites = render::road_sprites(m_buildings);
        options.wall_sprites = render::wall_sprites(m_buildings);
        options.building_pictures = render::building_pictures(m_buildings);
    }
    options.package_images = m_mods.rules.images;
    options.sprite_redirects = m_mods.rules.redirects;
    options.package_flags = m_mods.rules.flags;
    options.template_sprites = assets::tint_template_sprites(m_mods.rules.own_units, m_figures, m_mods.rules.own_ships);
    if (m_app_settings.display.day_night) {
        options.lit_sprites = render::lit_sprites(m_buildings);
        options.dark_glass_sprites = render::dark_glass_sprites(m_buildings);
        options.painted_light_sprites = render::painted_light_sprites(m_buildings);
        options.lit_buildings = render::lit_buildings(m_buildings);
    }
    return options;
}

void MapViewer::start_preloading() {
    const render::Season season = wanted_season();
    start_preloading_for(season, season_shown_progress(season) < 1.0F, false);
}

void MapViewer::start_preloading_for(render::Season season, bool fade, bool hinted) {
    m_preload_season = season;
    m_preload_fade = fade;
    m_preload_blossoms = seasons_on();
    m_preload_hinted = hinted;
    render::GraphicsOptions options = make_graphics_options(season, fade);
    // Reuse season-independent static pages for any zoom level whose static GPU textures are still
    // live (either in m_graphics or parked in m_static_renderers).
    const auto static_for = [&](std::size_t z) -> std::shared_ptr<const render::StaticWorldGraphics> {
        const auto& base = m_static_graphics[z];
        if (!base) {
            return nullptr;
        }
        const std::size_t sp = base->atlas.static_page_count();
        const std::size_t spal = base->atlas.static_palette_count();
        const render::SdlSpriteRenderer* r =
            m_graphics[z] ? m_graphics[z]->renderer.get() : m_static_renderers[z].get();
        if (r != nullptr && r->page_count() >= sp && r->palette_count() >= spal) {
            return base;
        }
        return nullptr;
    };
    std::array<std::shared_ptr<const render::StaticWorldGraphics>, 3> reuse_static{static_for(0), static_for(1),
                                                                                   static_for(2)};
    // The thread works on its own copies: nothing it reads changes under it.
    m_preloader = std::make_unique<render::GraphicsPreloader>(
        [game = m_game, palette = m_palette, banners = m_banners, figures = m_figures, options, reuse_static](
            render::Zoom zoom, const std::atomic<bool>& cancel) {
            render::GraphicsOptions own = options;
            own.cancel = &cancel;
            own.reuse_static = reuse_static[static_cast<std::size_t>(zoom)];
            return render::prepare_world_graphics(game, palette, zoom, render::kWorldFigureSheets, own, &banners,
                                                  &figures);
        },
        true);
    // Queue zoom levels that do not already match `(season, fade)`, the one shown first.
    std::vector<render::Zoom> needed;
    for (const render::Zoom z : render::preload_order(m_camera.view().zoom)) {
        const auto& shown = m_graphics[static_cast<std::size_t>(z)];
        if (shown && shown->graphics.season == season && shown->graphics.season_fade.previous.empty() == !fade) {
            m_incoming[static_cast<std::size_t>(z)].reset();  // another season's, it would replace the right one
            continue;
        }
        needed.push_back(z);
    }
    if (!needed.empty()) {
        m_preloader->request(needed);
    }
}

annokit::core::Status MapViewer::ensure_graphics(render::Zoom zoom) {
    if (m_graphics[static_cast<std::size_t>(zoom)]) {
        return annokit::core::Ok{};
    }
    // Wanted before the background has it: the frames stand still until it is there, the sound
    // goes on.
    const std::uint64_t start = annokit::platform::real_ticks_ms();
    auto prepared = m_preloader->take(zoom, [this] {
        if (m_sound) {
            m_sound->prefill();
        }
    });
    if (const std::uint64_t waited = annokit::platform::real_ticks_ms() - start; waited > 0) {
        std::fprintf(stderr, "%s: waited %llu ms for it\n", zoom_name(zoom), static_cast<unsigned long long>(waited));
    }
    if (!prepared) {
        return prepared.error();
    }
    return install_graphics(zoom, std::move(prepared).value());
}

bool MapViewer::seasons_on() const {
    return m_app_settings.display.seasons || m_season_cheat || forced_season();
}

bool MapViewer::seasons_shown() const {
    return m_state && !m_state->view_only && seasons_on();
}

render::Season MapViewer::wanted_season() const {
    if (m_editor && m_state && m_state->view_only) {
        return m_editor->season;
    }
    if (m_season_cheat && m_state && !m_state->view_only) {
        return *m_season_cheat;
    }
    if (forced_season() && m_state && !m_state->view_only) {
        return forced_season()->season;
    }
    if (!m_app_settings.display.seasons || !m_state || m_state->view_only) {
        return render::Season::Summer;
    }
    return render::season_at(m_state->simulation.game_time_ms());
}

float MapViewer::season_shown_progress(render::Season season) const {
    if (!m_state || m_state->view_only || m_season_cheat || wanted_season() != season) {
        return 1.0F;  // a season picked by hand is there at once
    }
    if (forced_season()) {
        return forced_season()->progress;
    }
    const std::uint64_t now = m_state->simulation.game_time_ms();
    return m_app_settings.display.seasons && render::season_at(now) == season ? render::season_progress(now) : 1.0F;
}

std::optional<std::pair<render::Season, bool>> MapViewer::peek_save_season(const std::filesystem::path& path) const {
    if (!m_app_settings.display.seasons || m_season_cheat || forced_season()) {
        return std::nullopt;
    }
    const auto head = annokit::core::read_file_head(path, sim::kSaveInfoHead);
    if (!head || !sim::is_open1602_save(head->bytes)) {
        return std::nullopt;
    }
    const auto info = sim::save_info(head->bytes, head->size);
    if (!info || !info->meta) {
        return std::nullopt;
    }
    const std::uint64_t time_ms = info->meta->time_ms;
    return std::pair{render::season_at(time_ms), render::season_progress(time_ms) < 1.0F};
}

void MapViewer::adopt_preloaded_graphics() {
    // The map picture is drawn with the graphics as they are: a new season's wait until it is done, only levels not
    // there yet are taken over meanwhile.
    const bool may_swap = !m_map_picture;
    if (!in_menu() && !m_pending_load) {
        m_preload_hinted = false;
    }
    if (const render::Season season = wanted_season();
        may_swap && m_preloader && !m_preload_hinted &&
        (season != m_preload_season || (season_shown_progress(season) < 1.0F) != m_preload_fade)) {
        // A new season (or the switch), or one that has wholly come: its colours are made in the background; the map
        // keeps the last ones until they are there, then they take their place (install_graphics).
        start_preloading();
    }
    for (std::size_t z = 0; may_swap && z < m_incoming.size(); ++z) {
        auto& incoming = m_incoming[z];
        if (!incoming) {
            continue;
        }
        bool done = false;
        annokit::core::Status status = annokit::core::Ok{};
        if (incoming->seasonal_only && m_graphics[z] && m_graphics[z]->renderer) {
            status = incoming->level.renderer->upload_seasonal_step(incoming->level.graphics.atlas,
                                                                    *m_graphics[z]->renderer, done);
            incoming->level.graphics.atlas.drop_pixels(incoming->level.renderer->uploaded_pages());
        } else {
            status = upload_page(incoming->level, done);
        }
        if (!status) {
            std::fprintf(stderr, "error: %s\n", status.error().message.c_str());
            incoming.reset();  // the level keeps the colours it has
            continue;
        }
        if (done) {
            if (incoming->seasonal_only && m_graphics[z] && m_graphics[z]->renderer) {
                const std::size_t seasonal_pages =
                    incoming->level.graphics.atlas.pages().size() - incoming->level.graphics.atlas.static_page_count();
                std::fprintf(stderr, "%s: the season's colours in place (%zu seasonal page(s))\n",
                             zoom_name(static_cast<render::Zoom>(z)), seasonal_pages);
                auto renderer = std::move(m_graphics[z]->renderer);
                renderer->adopt_seasonal(*incoming->level.renderer, incoming->level.graphics.atlas);
                m_graphics[z]->graphics = std::move(incoming->level.graphics);
                m_graphics[z]->hit_mask = std::move(incoming->level.hit_mask);
                m_graphics[z]->renderer = std::move(renderer);
                m_graphics[z]->renderer->follow(m_graphics[z]->graphics.atlas);
                incoming.reset();
            } else {
                std::fprintf(stderr, "%s: the season's colours in place (%zu page(s))\n",
                             zoom_name(static_cast<render::Zoom>(z)), incoming->level.graphics.atlas.pages().size());
                if (incoming->level.graphics.static_base) {
                    m_static_graphics[z] = incoming->level.graphics.static_base;
                }
                m_graphics[z].emplace(std::move(incoming->level));
                incoming.reset();
                m_graphics[z]->renderer->follow(m_graphics[z]->graphics.atlas);
            }
        }
        break;  // one page or one swap a frame, whatever the zoom level
    }
    // A season's level on its way comes first: two at once would take twice the memory. Also leave
    // a speculative savegame preload inside m_preloader while a player-choice dialog is open over
    // the old game, so it neither recolours the old map nor has to be rebuilt once chosen.
    const auto uploading = [this] {
        return (m_preload_hinted && !in_menu()) ||
               std::any_of(m_incoming.begin(), m_incoming.end(),
                           [](const auto& incoming) { return incoming.has_value(); });
    };
    while (auto ready = uploading() ? std::nullopt : m_preloader->take_ready()) {
        auto& [zoom, prepared] = *ready;
        if (!prepared) {
            // Tried again (and reported) when the player switches to it; the level shown at once.
            std::fprintf(stderr, "warning: %s: %s\n", zoom_name(zoom), prepared.error().message.c_str());
            if (zoom == m_camera.view().zoom) {
                m_graphics_reloading = false;
            }
            continue;
        }
        const auto& shown = m_graphics[static_cast<std::size_t>(zoom)];
        if (shown && shown->graphics.season == prepared->graphics.season &&
            shown->graphics.season_fade.previous.empty() == prepared->graphics.season_fade.previous.empty()) {
            continue;
        }
        if (shown) {
            const std::size_t sp = prepared->graphics.atlas.static_page_count();
            const std::size_t spal = prepared->graphics.atlas.static_palette_count();
            const bool can_seasonal = prepared->reused_static && shown->renderer &&
                                      shown->renderer->page_count() >= sp && shown->renderer->palette_count() >= spal;
            if (prepared->reused_static && !can_seasonal) {
                continue;  // static textures changed; ignore stale seasonal-only build
            }
            // Another season's colours: uploaded a page a frame while the map still shows the last
            // ones, then they take their place (a whole level at once would stand the game still).
            auto& incoming = m_incoming[static_cast<std::size_t>(zoom)];
            incoming.emplace(
                IncomingGraphics{ZoomGraphics{std::move(prepared->graphics),
                                              std::make_unique<render::SdlSpriteRenderer>(m_window->sdl_renderer()),
                                              std::move(prepared->hit_mask)},
                                 can_seasonal});
            continue;
        }
        if (m_sound) {
            m_sound->prefill();  // the upload stands this frame still for a moment
        }
        if (auto status = install_graphics(zoom, std::move(prepared).value()); !status) {
            std::fprintf(stderr, "error: %s\n", status.error().message.c_str());
        }
    }
}

annokit::core::Status MapViewer::install_graphics(render::Zoom zoom, render::PreparedGraphics prepared) {
    const auto z = static_cast<std::size_t>(zoom);
    auto& slot = m_graphics[z];
    const std::uint32_t made_ms = prepared.ms;
    const std::uint64_t start = annokit::platform::real_ticks_ms();
    const std::size_t sp = prepared.graphics.atlas.static_page_count();
    const std::size_t spal = prepared.graphics.atlas.static_palette_count();
    std::unique_ptr<render::SdlSpriteRenderer> renderer;
    const bool reused_static = prepared.reused_static;
    if (reused_static) {
        if (m_static_renderers[z] && m_static_renderers[z]->page_count() == sp &&
            m_static_renderers[z]->palette_count() == spal) {
            renderer = std::move(m_static_renderers[z]);
        } else {
            // Static GPU textures are gone: fall back cleanly to a full rebuild.
            m_static_renderers[z].reset();
            m_static_graphics[z].reset();
            const render::GraphicsOptions full_opts =
                make_graphics_options(prepared.graphics.season, !prepared.graphics.season_fade.previous.empty());
            auto rebuilt = render::prepare_world_graphics(m_game, m_palette, zoom, render::kWorldFigureSheets,
                                                          full_opts, &m_banners, &m_figures);
            if (!rebuilt) {
                return rebuilt.error();
            }
            return install_graphics(zoom, std::move(rebuilt).value());
        }
    } else {
        m_static_renderers[z].reset();
        renderer = std::make_unique<render::SdlSpriteRenderer>(m_window->sdl_renderer());
    }
    slot.emplace(ZoomGraphics{std::move(prepared.graphics), std::move(renderer), std::move(prepared.hit_mask)});
    for (bool done = false; !done;) {
        if (auto status = upload_page(*slot, done); !status) {
            slot.reset();
            m_static_graphics[z].reset();
            return status;
        }
    }
    if (slot->graphics.static_base) {
        m_static_graphics[z] = slot->graphics.static_base;
    }
    const auto& pages = slot->graphics.atlas.pages();
    const auto indexed = std::count_if(pages.begin(), pages.end(), [](const auto& page) { return page.indexed; });
    const std::size_t uploaded = reused_static ? pages.size() - sp : pages.size();
    std::fprintf(stderr,
                 "%s: %zu sprites in %zu page(s) (%zu uploaded, %td indexed) of %u px, figure masks %zu KB, made in "
                 "%u ms, upload %llu ms\n",
                 zoom_name(zoom), slot->graphics.atlas.sprite_count(), pages.size(), uploaded, indexed,
                 slot->graphics.atlas.page_size(), slot->hit_mask.bytes() / 1024, made_ms,
                 static_cast<unsigned long long>(annokit::platform::real_ticks_ms() - start));
    return annokit::core::Ok{};
}

const ZoomGraphics* MapViewer::graphics() const {
    const auto& graphics = m_graphics[static_cast<std::size_t>(m_camera.view().zoom)];
    return graphics ? &*graphics : nullptr;
}

bool MapViewer::nothing_shown() const {
    std::int32_t w = 0;
    std::int32_t h = 0;
    m_window->output_size(w, h);
    return w <= 0 || h <= 0 || (SDL_GetWindowFlags(m_window->sdl_window()) & SDL_WINDOW_MINIMIZED) != 0;
}

void MapViewer::cycle_season() {
    // As it comes, then spring, summer, autumn, winter (render::Season's order), then as it comes again.
    static constexpr std::array<const char*, 4> kNotice{"notice.season_spring", "notice.season_summer",
                                                        "notice.season_autumn", "notice.season_winter"};
    const std::size_t next = m_season_cheat ? static_cast<std::size_t>(*m_season_cheat) + 1 : 0;
    m_season_cheat = next < kNotice.size() ? std::optional(static_cast<render::Season>(next)) : std::nullopt;
    const char* key = m_season_cheat ? kNotice[next] : "notice.season_off";
    notify(ui::tr(key), key);
}

void MapViewer::recreate_renderer() {
    std::fprintf(stderr, "the render device was lost: the renderer is made again\n");
    // Every texture goes before the old renderer does; the world's sprites with their renderers.
    give_up_map_picture();
    for (auto& g : m_incoming) {
        g.reset();
    }
    for (auto& g : m_graphics) {
        g.reset();
    }
    for (auto& r : m_static_renderers) {
        r.reset();
    }
    for (auto& s : m_static_graphics) {
        s.reset();
    }
    if (m_hud) {
        m_hud->release_textures();
    }
    m_video->release_texture();
    m_map_canvas->release();
    m_light_canvas->release();
    if (auto status = m_window->recreate_renderer(); !status) {
        std::fprintf(stderr, "error: %s\n", status.error().message.c_str());
        m_running = false;
        return;
    }
    SDL_Renderer* renderer = m_window->sdl_renderer();
    if (m_hud) {
        m_hud->set_renderer(renderer);
    }
    m_video->set_renderer(renderer);
    m_map_canvas->set_renderer(renderer);
    m_light_canvas->set_renderer(renderer);
    m_day_light->set_renderer(renderer);
    m_weather->set_renderer(renderer);
    m_software_renderer = m_window->renderer_name() == "software";
    std::fprintf(stderr, "renderer: %s\n", m_window->renderer_name().c_str());
    reload_graphics();
}

void MapViewer::reload_graphics() {
    // The world's sprites keep no pixels after the upload (drop_pixels): drop all GPU textures and
    // static caches and start a fresh full background preload, the shown level first (FB-11).
    give_up_map_picture();
    for (auto& g : m_incoming) {
        g.reset();
    }
    for (auto& g : m_graphics) {
        g.reset();
    }
    for (auto& r : m_static_renderers) {
        r.reset();
    }
    for (auto& s : m_static_graphics) {
        s.reset();
    }
    start_preloading();
    m_graphics_reloading = true;
}

void MapViewer::drop_other_seasons() {
    m_preload_hinted = false;
    const render::Season season = wanted_season();
    const bool fade = season_shown_progress(season) < 1.0F;
    // A fade=1 atlas renders pixel-identically once progress >= 1.0F (season_fade_commands is a
    // no-op and flower_step matches), so only a mismatched season or missing fade pages require
    // dropping a slot immediately.
    const bool blossoms = season == render::Season::Summer && seasons_on();
    const auto other = [&](const render::WorldGraphics& graphics) {
        return graphics.season != season || (fade && graphics.season_fade.previous.empty()) ||
               (blossoms && graphics.tropical_flowers.offsets.empty());
    };
    const auto mismatched = [&](const std::optional<ZoomGraphics>& level) { return level && other(level->graphics); };
    const auto mismatched_incoming = [&](const std::optional<IncomingGraphics>& inc) {
        return inc && other(inc->level.graphics);
    };
    bool dropped_any = false;
    for (std::size_t z = 0; z < m_incoming.size(); ++z) {
        if (mismatched_incoming(m_incoming[z])) {
            m_incoming[z].reset();
            dropped_any = true;
        }
    }
    for (std::size_t z = 0; z < m_graphics.size(); ++z) {
        if (!mismatched(m_graphics[z])) {
            continue;
        }
        if (m_map_picture) {
            give_up_map_picture();
        }
        // Destroy any staging incoming renderer for this slot before touching m_graphics[z].
        m_incoming[z].reset();
        // Keep the static GPU pages alive in m_static_renderers[z] so the new season only rebuilds
        // and uploads seasonal terrain pages.
        auto& level = *m_graphics[z];
        const std::size_t sp = level.graphics.atlas.static_page_count();
        const std::size_t spal = level.graphics.atlas.static_palette_count();
        if (level.renderer && level.graphics.static_base && level.renderer->page_count() >= sp &&
            level.renderer->palette_count() >= spal) {
            level.renderer->drop_seasonal(sp, spal);
            m_static_renderers[z] = std::move(level.renderer);
            m_static_graphics[z] = level.graphics.static_base;
        }
        m_graphics[z].reset();
        dropped_any = true;
    }
    // Restart the preloader if it is targeting a different season or missing fade pages (also when
    // m_graphics is empty). If load_game() already preloaded the right season while reading the
    // save, keep that preloader alive and only ensure missing zoom levels are queued.
    const bool preloader_mismatch =
        !m_preloader || m_preload_season != season || (fade && !m_preload_fade) || (blossoms && !m_preload_blossoms);
    if (preloader_mismatch) {
        start_preloading_for(season, fade, false);
    } else if (dropped_any) {
        std::vector<render::Zoom> missing;
        for (const render::Zoom z : render::preload_order(m_camera.view().zoom)) {
            if (!m_graphics[static_cast<std::size_t>(z)]) {
                missing.push_back(z);
            }
        }
        if (!missing.empty()) {
            m_preloader->request(missing);
        }
    }
    if (dropped_any) {
        m_graphics_reloading = m_session != nullptr;  // alone the game waits; others must not wait for this computer
    }
}

void MapViewer::recreate_textures() {
    m_map_canvas->release();
    m_light_canvas->release();
    reload_graphics();
    if (m_hud) {
        m_hud->release_textures();
    }
    m_video->recreate_texture();
}

Hud::Resources MapViewer::resources() const {
    Hud::Resources r;
    const sim::Player* local = m_state->world.player(m_local_player);
    if (local != nullptr && local->role == sim::PlayerRole::Human) {
        r.money = local->money;
    }
    if (m_pending_bill) {
        r.money_cost = m_pending_bill->money;
    }
    if (m_app_settings.display.seasons && m_app_settings.display.show_date && !m_editor) {
        const std::uint64_t now = m_state->simulation.game_time_ms();
        const render::CalendarDay day = render::calendar_day(now);
        r.date = ui::tr("date.day", {std::to_string(day.day), ui::tr("date.month." + std::to_string(day.month))});
        r.season = ui::tr("season." + std::string(kSeasonNames[static_cast<std::size_t>(wanted_season())]));
    }
    if (m_state->simulation.paused()) {
        r.speed = ui::tr("hud.paused");
    } else if (m_state->simulation.speed() != 1) {
        r.speed = ui::tr("hud.speed", {std::to_string(m_state->simulation.speed())});
    }
    // The city a pending build order builds in, else the city on the tile under the mouse as far as
    // the player knows it. A spectator (no player of its own) sees every city, as in the city list.
    const sim::City* city = nullptr;
    if (m_pending_city) {
        city = m_state->world.city(m_pending_city->first, m_pending_city->second);
    } else {
        const auto tile = m_input->tile_at_mouse();
        if (!tile || tile->x >= m_state->world.width() || tile->y >= m_state->world.height()) {
            return r;
        }
        const sim::World::Cell& cell = m_state->world.cell(tile->x, tile->y);
        if (cell.island == sim::World::kSea) {
            return r;
        }
        city = known_city_at(m_state->world, m_state->simulation.vision(), m_local_player, cell.island, cell.local_x,
                             cell.local_y);
    }
    if (city == nullptr) {
        return r;
    }
    const sim::Player* owner = m_state->world.player(city->owner);
    const bool player_owner =
        owner != nullptr && (owner->role == sim::PlayerRole::Human || owner->role == sim::PlayerRole::Computer);
    // Open1602: a spectator reads the top line of the player whose city is under the mouse, as that
    // player sees it: the gold in the treasury and the city's building materials.
    const bool watching = m_local_player == sim::kNoPlayer && player_owner;
    if (watching) {
        r.money = owner->money;
    }
    if (city->owner == m_local_player || watching) {
        constexpr std::array<std::uint8_t, 3> kWares{sim::ware::kTools, sim::ware::kWood, sim::ware::kBricks};
        std::array<std::int64_t, 3> goods{};
        for (std::size_t i = 0; i < 3; ++i) {
            goods[i] = city->stock(kWares[i]) >> 5U;
        }
        r.goods = goods;
        if (m_pending_bill) {
            r.goods_cost = std::array<std::int64_t, 3>{m_pending_bill->tools >> 5U, m_pending_bill->wood >> 5U,
                                                       m_pending_bill->bricks >> 5U};
        }
        r.shortage = city->worst_good;
    }
    // Einwohner as the original counts them here:
    // residents plus the workers of the city's buildings, the same figure as the player status,
    // the city window and the population messages.
    r.inhabitants = sim::city_einwohner(*city, sim::city_workers(m_state->world, m_buildings, *city));
    // The owner's coat of arms for humans and computer opponents alike: the original tests the
    // player kind for 0 or 0x0C and draws the plain shield only
    // for the other factions.
    if (player_owner) {
        r.shield = owner->banner;
    }
    r.natives = owner != nullptr && m_state->world.behaviour(*owner) == sim::FactionBehaviour::Natives;
    return r;
}

namespace {

/// A plain arrow where the game folder has no cursors ('#' dark, 'o' light).
constexpr std::array<std::string_view, 17> kPlainArrow = {
    "#",          "##",          "#o#",     "#oo#",     "#ooo#",    "#oooo#",    "#ooooo#",   "#oooooo#", "#ooooooo#",
    "#oooooooo#", "#ooooo#####", "#oo#oo#", "#o# #oo#", "##  #oo#", "#    #oo#", "     #oo#", "      ##"};

}  // namespace

void MapViewer::load_cursors() {
    for (std::size_t y = 0; y < kPlainArrow.size(); ++y) {
        for (std::size_t x = 0; x < kPlainArrow[y].size(); ++x) {
            if (kPlainArrow[y][x] != ' ') {
                for (auto& shape : m_cursor_pixels) {
                    shape[kPlainArrow[y][x] == 'o' ? 1 : 0].push_back(
                        SDL_FRect{static_cast<float>(x), static_cast<float>(y), 1.0F, 1.0F});
                }
            }
        }
    }
    const auto dll = m_game.resolve("Language.dll");
    if (!dll) {
        std::fprintf(stderr, "cursors: Language.dll is missing\n");
        return;
    }
    const auto bytes = annokit::core::read_file(*dll);
    if (!bytes) {
        std::fprintf(stderr, "cursors: %s\n", bytes.error().message.c_str());
        return;
    }
    using Shape = annokit::platform::MouseCursors::Shape;
    for (const auto& [shape, id] :
         {std::pair{Shape::Arrow, assets::kArrowCursor}, std::pair{Shape::Target, assets::kTargetCursor}}) {
        const auto image = assets::read_cursor(*bytes, id);
        if (!image) {
            std::fprintf(stderr, "cursors: %s\n", image.error().message.c_str());
            continue;
        }
        auto& pixels = m_cursor_pixels[static_cast<std::size_t>(shape)];
        pixels = {};
        for (std::size_t i = 0; i + 3 < image->rgba.size(); i += 4) {
            if (image->rgba[i + 3] != 0) {
                const auto at = static_cast<std::uint32_t>(i / 4);
                pixels[image->rgba[i] > 127 ? 1 : 0].push_back(
                    SDL_FRect{static_cast<float>(at % image->width) - static_cast<float>(image->hot_x),
                              static_cast<float>(at / image->width) - static_cast<float>(image->hot_y), 1.0F, 1.0F});
            }
        }
        if (!m_cursors.set_image(shape, image->width, image->height, image->hot_x, image->hot_y, image->rgba)) {
            std::fprintf(stderr, "cursors: %s\n", SDL_GetError());
        }
    }
}

void MapViewer::update_cursor(bool video_full_screen) {
    using Shape = annokit::platform::MouseCursors::Shape;
    // The arrow, the target in the modes where a window waits for a
    // click on the map, none while a video plays.
    Shape shape = Shape::Arrow;
    if (video_full_screen) {
        shape = Shape::Hidden;
    } else if (m_hud && m_hud->pad_target()) {
        shape = Shape::Hidden;  // the button the controller is on has a frame
    } else if (m_hud && !m_hud->menu_active() && (m_hud->picking() || m_input->pick() != MapInput::Pick::None)) {
        shape = Shape::Target;
    }
    m_cursors.show(shape);
    m_cursor_shape = shape;
}

void MapViewer::draw_cursor() {
    if (!touch_controls() || !m_gamepad.points() || m_cursor_shape == annokit::platform::MouseCursors::Shape::Hidden) {
        return;
    }
    SDL_Renderer* renderer = m_window->sdl_renderer();
    const float density = std::max(SDL_GetWindowPixelDensity(m_window->sdl_window()), 0.01F);
    float x = 0.0F;
    float y = 0.0F;
    SDL_GetMouseState(&x, &y);
    const float size = std::max(1.0F, std::round(m_window->display_scale()));
    std::vector<SDL_FRect> rects;
    for (const bool light : {false, true}) {
        rects = m_cursor_pixels[static_cast<std::size_t>(m_cursor_shape)][light ? 1 : 0];
        for (SDL_FRect& r : rects) {
            r = SDL_FRect{std::floor(x * density) + r.x * size, std::floor(y * density) + r.y * size, size, size};
        }
        const Uint8 shade = light ? 255 : 0;
        SDL_SetRenderDrawColor(renderer, shade, shade, shade, 255);
        SDL_RenderFillRects(renderer, rects.data(), static_cast<int>(rects.size()));
    }
}

}  // namespace o1602::app
