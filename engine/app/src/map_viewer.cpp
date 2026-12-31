// SPDX-License-Identifier: GPL-3.0-or-later
#include "map_viewer.hpp"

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

#include "app_icon.hpp"
#include "diagnostics.hpp"
#include "endless_setup.hpp"
#include "mod_rules.hpp"
#include "viewer_parts.hpp"

#include "annokit/core/file.hpp"

#include "o1602/assets/chunk_file.hpp"
#include "o1602/assets/data_fixes.hpp"
#include "o1602/assets/game_content.hpp"
#include "o1602/assets/game_data.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/render/field_picture.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/sim/new_game.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

/// Real time a frame may spend on ticks; the rest of the frame draws.
constexpr int kTickBudgetMs = 25;

std::string player_label(const sim::Player& p, sim::PlayerId slot, const render::BannerTable& banners,
                         const sim::World& world) {
    std::string label = "player " + std::to_string(slot);
    if (const render::Banner* b = banners.get(p.banner)) {
        const auto colon = b->id.find(':');
        label += " " + (colon == std::string::npos ? b->id : b->id.substr(colon + 1));
    }
    // A neutral slot by its faction ("anno1602:pirates"), the settlers by who steers them.
    return label + " (" + (p.role == sim::PlayerRole::Neutral ? world.faction(p).id : sim::role_name(p.role)) + ")";
}

}  // namespace

annokit::core::Result<std::unique_ptr<MapViewer>> MapViewer::create(const assets::GameDirectory& game,
                                                                    const ViewerOptions& options) {
    // settings.cfg as it was left: how the window opens (the rest is read with load_options()) and
    // whether the original's data is corrected, before anything draws from the tables.
    AppSettings remembered;
    if (auto bytes = annokit::core::read_file(data_folder() / "settings.cfg")) {
        remembered = parse_settings(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()), {});
    }
    const bool data_fixes = remembered.data_fixes && !options.original_data;
    // The player ID of this installation, drawn once: it goes into settings.cfg at once, as the
    // only line that changes there.
    std::uint64_t player_id = remembered.player_id;
    if (player_id == 0) {
        player_id = new_player_id();
        remember_player_id(player_id);
    }
    std::vector<std::string> warnings;
    std::vector<std::string> world_notes;  // of a world made now: in the log, no load problem
    std::vector<assets::ModPackage> packages;
    {
        std::vector<std::string> problems;
        packages = assets::load_mod_packages(data_folder() / "mods", problems, remembered.disabled_mods);
        for (const std::string& p : problems) {
            std::fprintf(stderr, "mods: %s\n", p.c_str());
        }
        for (const assets::ModPackage& p : packages) {
            std::fprintf(stderr, "mods: package %s\n", assets::package_label(p.content()).c_str());
        }
    }
    auto mods = load_mod_content(game, data_fixes, packages);
    if (!mods) {
        return mods.error();
    }
    annokit::core::Result<sim::World> world = annokit::core::make_error(annokit::core::ErrorCode::NotFound, "no game");
    const bool joining = options.multiplayer && options.multiplayer->role == ViewerOptions::Multiplayer::Role::Join;
    if (options.menu || joining) {
        world = sim::World(500, 350);  // the sea behind the menu until a game is chosen or comes from the host
        give_content(*world, *mods);
    } else if (options.new_game) {
        auto texts = assets::TextTable::load(game);
        if (!texts) {
            return texts.error();
        }
        sim::NewGameOptions start = *options.new_game;
        start.world.climates = mods->rules.balance.climates;
        world = sim::start_new_game(game, mods->buildings, *texts, start, &world_notes);
        if (world) {
            give_content(*world, *mods);
        }
    } else {
        auto bytes = annokit::core::read_file(options.scenario);
        if (!bytes) {
            return bytes.error();
        }
        if (sim::is_open1602_save(*bytes)) {
            world = sim::read_game(*bytes, mods->buildings, &warnings, &mods->figures);
            const std::string problem = world ? own_content_problem(*world, mods->rules) : std::string();
            if (!world || !problem.empty()) {
                return load_error(
                    world ? annokit::core::make_error(annokit::core::ErrorCode::NotFound, problem) : world.error(),
                    world ? world->packages() : sim::saved_packages(*bytes), mods->packages);
            }
            // A scenario that makes its islands or crops when the game starts (ADR 0013).
            world = sim::start_scenario(std::move(world).value(), game, mods->buildings, options.world, &world_notes);
        } else {
            auto file = assets::ChunkFile::from_bytes(std::move(bytes).value());
            if (!file) {
                return file.error();
            }
            world = sim::load_world(*file, mods->buildings, game, &warnings, options.world);
            if (world) {
                give_content(*world, *mods);  // the original's files have none of their own
            }
        }
    }
    if (!world) {
        return world.error();
    }
    if (!joining) {
        // Alone until a session begins: the human player this person played before.
        (void)sim::take_single_player(*world, net::player_verifier(player_id));
    }
    for (const auto& w : warnings) {
        std::fprintf(stderr, "warning: %s\n", w.c_str());
    }
    log_world_notes(world_notes);
    auto banners = render::BannerTable::original();
    banners.add_more_players();
    for (std::size_t i = 0; i < world->players().size(); ++i) {
        const auto& p = world->players()[i];
        std::fprintf(stderr, "%s, money %d\n", player_label(p, static_cast<sim::PlayerId>(i), banners, *world).c_str(),
                     p.money);
    }
    std::fprintf(stderr, "%zu islands, %zu ships\n", world->islands().size(), world->ships().size());
    const auto palette_path = game.resolve(render::kTerrainPalettePath);
    if (!palette_path) {
        return annokit::core::make_error(annokit::core::ErrorCode::NotFound, "toolgfx/stadtfld.col not found");
    }
    auto palette = assets::Palette::load(*palette_path);
    if (!palette) {
        return palette.error();
    }

    std::unique_ptr<MapViewer> viewer(
        new MapViewer(game, std::move(mods).value(), std::move(world).value(), std::move(palette).value(), options));
    assets::apply_figure_looks(viewer->m_figures, viewer->m_mods.figures, viewer->m_mods.rules.looks);
    viewer->m_packages = std::move(packages);
    viewer->load_package_scenarios();
    set_package_island_presets(logged_landscapes(viewer->m_packages));
    viewer->m_options.world.package_islands = logged_islands(viewer->m_packages);
    viewer->m_options.world.climates = viewer->m_mods.rules.balance.climates;
    {
        std::vector<std::string> problems;
        viewer->m_cached_packages = assets::cached_packages(data_folder() / "mods-cache", problems);
        for (const std::string& p : problems) {
            std::fprintf(stderr, "mods: %s\n", p.c_str());
        }
    }
    viewer->m_banners =
        render::BannerTable::original(&viewer->m_figures, render::BannerOptions{options.original_flags});
    viewer->m_banners.add_more_players();
    viewer->m_building_figures =
        render::collect_building_figures(viewer->m_state->world, viewer->m_buildings, viewer->m_figures);
    viewer->m_local_player = sim::playing_human(viewer->m_state->world);
    viewer->m_app_settings.player_id = player_id;  // settings.cfg says the same, unless it cannot be written
    const auto texts = assets::TextTable::load(game);
    if (texts) {
        viewer->m_city_names = texts->section("STAEDTE");
        viewer->m_ship_names = texts->section("SHIPS");
        viewer->m_campaign_labels = texts->section("KAMPAGNE");
        viewer->m_events.set_ware_names(texts->section("WARE"));
        viewer->m_state->simulation.offer_names(viewer->m_city_names, viewer->m_ship_names);
    }
    viewer->m_soldiers.reset(viewer->m_state->world, viewer->m_buildings, viewer->m_figures);
    viewer->m_show_owners = options.show_owners;
    auto sdl = annokit::platform::SdlSystem::init({"Open1602", O1602_VERSION, "org.open1602.Open1602"});
    if (!sdl) {
        return sdl.error();
    }
    viewer->m_sdl = std::move(sdl).value();
    // The window opens as it was left; --size wins over the size remembered.
    viewer->m_app_settings.display = remembered.display;
    const DisplaySettings& display = viewer->m_app_settings.display;
    annokit::platform::WindowConfig config;
    config.title = "Open1602";
    const app::AppIcon icon = app::app_icon();
    config.icon_bmp = icon.bmp;
    config.icon_bmp_large = icon.bmp_large;
    config.width = options.width > 0 ? options.width : (display.window_width > 0 ? display.window_width : 1280);
    config.height = options.height > 0 ? options.height : (display.window_height > 0 ? display.window_height : 800);
    config.fullscreen = display.fullscreen && options.width <= 0;
    config.vsync = display.vsync;
    auto window = annokit::platform::Window::create(config);
    if (!window) {
        return window.error();
    }
    viewer->m_window = std::move(window).value();
    viewer->m_map_canvas = std::make_unique<render::SdlMapCanvas>(viewer->m_window->sdl_renderer());
    viewer->m_day_light = std::make_unique<render::SdlDayLight>(viewer->m_window->sdl_renderer());
    viewer->m_light_canvas = std::make_unique<render::SdlMapCanvas>(viewer->m_window->sdl_renderer());
    viewer->m_weather = std::make_unique<render::SdlWeather>(viewer->m_window->sdl_renderer());
    viewer->m_software_renderer = viewer->m_window->renderer_name() == "software";
    viewer->load_cursors();
    // The viewer's own copy: GameSound keeps a pointer, and `game` may be a temporary (UI-15).
    viewer->m_sound = std::make_unique<GameSound>(viewer->m_game, options.effects, options.music);
    // The messages and build menu of the game's packages, before the panels take the menu.
    viewer->use_game_packages();
    viewer->m_sound->set_messages(&viewer->m_messages);
    viewer->m_sound->set_package_music(viewer->m_mods.rules.music);
    viewer->m_sound->set_package_sounds(viewer->m_mods.rules.sounds);
    viewer->m_sound->set_offscreen_orders(display.offscreen_orders);
    // Nothing is heard where the local player does not see now: no hints from the dark or the fog.
    viewer->m_sound->set_audible([self = viewer.get()](double tile_x, double tile_y) {
        return !self->m_state || tile_x < 0.0 || tile_y < 0.0 ||
               self->m_state->simulation.vision().visible(self->m_state->world, self->m_local_player,
                                                          static_cast<std::uint32_t>(tile_x),
                                                          static_cast<std::uint32_t>(tile_y));
    });
    viewer->m_video = std::make_unique<VideoController>(
        options.videos ? std::make_unique<VideoPlayer>(viewer->m_window->sdl_renderer(), viewer->m_game) : nullptr,
        *viewer->m_sound);
    viewer->m_video->set_package_videos(viewer->m_messages.package_videos());
    if (options.videos) {
        viewer->m_sound->set_video_check(
            [self = viewer.get()](std::uint16_t n) { return self->m_video->available(n); });
        if (options.intro) {
            // The start of the original: the two logos and the intro (chained 8 -> 9 -> 58).
            for (const std::uint16_t n : std::array<std::uint16_t, 3>{8, 9, 58}) {
                viewer->m_video->request(n, 0, false, true);
            }
            // Started now, not in the first frame: an Escape scripted for frame 0 already skips
            // them. Only the intro: a --video may belong in the minimap, which is not there yet.
            viewer->m_video->frame(annokit::platform::ticks_ms(), false);
        }
        if (options.video) {
            const std::uint16_t n = *options.video;
            viewer->m_video->request(n, 0, false, n == 8 || n == 9 || n == 58);
        }
    }
    if (options.frame) {
        viewer->m_hud = Hud::create(viewer->m_window->sdl_renderer(), game, viewer->m_palette,
                                    texts ? &texts.value() : nullptr, data_fixes);
        if (!viewer->m_hud) {
            std::fprintf(stderr, "no panel: the interface's files are missing\n");
        } else {
            viewer->m_hud->set_game(viewer->m_state->simulation, viewer->m_buildings, viewer->m_figures,
                                    viewer->m_local_player);
            viewer->m_hud->set_banners(&viewer->m_banners);
            viewer->m_hud->set_wrecks(&viewer->m_combat);
            viewer->m_hud->set_messages(&viewer->m_messages);
            viewer->m_hud->set_own_units(viewer->m_mods.rules.own_units);
            viewer->m_hud->set_own_ships(viewer->m_mods.rules.own_ships);
            viewer->m_hud->set_pictures([self = viewer.get()](std::int32_t gfx) {
                render::IconPixels tile =
                    render::terrain_picture(self->m_game, self->m_palette, self->m_mods.rules.images,
                                            self->m_mods.rules.redirects, static_cast<std::uint32_t>(gfx / 2));
                return tile.error.empty() ? render::field_button(tile, gfx % 2 != 0) : tile;
            });
            viewer->m_hud->set_available([self = viewer.get()](std::uint32_t id) {
                const sim::Player* p = self->m_state->world.player(self->m_local_player);
                const assets::BuildingType* b = self->m_buildings.by_id(id);
                return p != nullptr && b != nullptr && sim::building_available(*p, *b);
            });
            viewer->show_templates();  // the build menu offers them from the start
        }
    }
    viewer->m_input = std::make_unique<MapInput>(
        MapInput::Parts{*viewer, viewer->m_buildings, viewer->m_figures, viewer->m_state, viewer->m_local_player,
                        viewer->m_camera, viewer->m_tool, viewer->m_command_sink, *viewer->m_sound, *viewer->m_window,
                        viewer->m_hud.get(), options.confirm, options.keys_file});
    if (viewer->m_local_player < viewer->m_state->world.unit_groups().size()) {
        viewer->m_input->restore_groups(viewer->m_state->world.unit_groups()[viewer->m_local_player]);
    }
    if (viewer->m_hud) {
        viewer->m_hud->set_units(&viewer->m_input->units());
    }
    viewer->m_sound->set_listener([self = viewer.get()](MessageId message, std::uint16_t flags,
                                                        std::optional<std::pair<double, double>> tile,
                                                        std::optional<sim::PlayerId> about, std::string_view text,
                                                        bool renewed, std::optional<std::pair<double, double>> was) {
        if ((flags & audio::kMessageNormalSpeed) != 0 && self->m_state->simulation.speed() > 1 &&
            (!self->m_session || self->host_session() != nullptr) &&
            slows_down(self->m_app_settings.display.event_speed, message)) {
            // Fires, plagues and attacks: back to normal speed as in the original, unless the
            // display settings keep the speed, as a command like any other change of the speed; in a
            // multiplayer game only on the host's computer, by the host's settings.
            self->m_command_sink.submit(
                sim::GameSpeedOrder{self->m_local_player, sim::GameSpeedOrder::Op::SetSpeed, 1});
        }
        if (self->m_hud) {
            // The icon in the colour of the player the message is about (a rival's new city).
            const sim::Player* p = self->m_state->world.player(about.value_or(self->m_local_player));
            self->m_hud->message(message, p != nullptr ? p->banner : 0, tile, annokit::platform::ticks_ms(), text,
                                 renewed, was);
        }
    });
    viewer->m_input->load_key_settings(data_folder() / "keys.cfg");
    viewer->load_options();
    viewer->start_updater();
    if (options.width > 0) {
        viewer->m_app_settings.display.fullscreen = false;  // --size: a window this time
    }
    name_more_players(viewer->m_state->world);  // in the language the options set
    viewer->report_load_problems(warnings.size());
    if (options.new_game && options.new_game->name.empty() && viewer->m_state->world.time_ms() == 0) {
        // A new game started without --name: the name typed in the menu before, else "Nameless".
        if (sim::Player* p = viewer->m_state->world.player(viewer->m_local_player); p != nullptr) {
            p->name = viewer->m_app_settings.player_name.empty() ? ui::tr("menu.default_name")
                                                                 : viewer->m_app_settings.player_name;
        }
    }
    if (options.menu && viewer->m_hud) {
        viewer->m_hud->open_menu();
    }
    if (!options.message.empty() && !viewer->announce(options.message)) {
        std::fprintf(stderr, "--message: there is no message %s\n", options.message.c_str());
    }
    std::fprintf(stderr, "renderer: %s, max texture %d\n", viewer->m_window->renderer_name().c_str(),
                 viewer->m_window->max_texture_size());

    std::int32_t w = 0;
    std::int32_t h = 0;
    viewer->m_window->output_size(w, h);
    viewer->m_display_pixel_scale = render::pixel_scale_for(viewer->m_window->display_scale(), kMaxPixelScale);
    viewer->m_camera.set_world_size(viewer->m_state->world.width(), viewer->m_state->world.height());
    viewer->m_camera.set_screen(w, h, viewer->m_display_pixel_scale);
    viewer->lay_out();
    // The level asked for at the screen's whole pixel scale: the same picture as the original's
    // level, sharp, with or without the free zoom.
    viewer->m_camera.set_zoom(options.zoom, w / 2.0, h / 2.0);
    // Start over the player's own city.
    viewer->m_camera.center_on(viewer->home_tile());
    // Townsfolk and sea creatures follow the game tick by tick, the same on every computer.
    MapViewer* self = viewer.get();
    viewer->m_state->simulation.set_tick_observer(
        [self](const sim::World& now) { self->m_ambient.tick(now, self->m_buildings, self->m_figures); });
    viewer->m_ambient.tick(viewer->m_state->world, viewer->m_buildings, viewer->m_figures);
    if (options.select && viewer->m_hud && (*options.select)[0] < viewer->m_state->world.islands().size()) {
        const auto& [isl, sx, sy] = *options.select;
        const sim::WorldIsland& island = viewer->m_state->world.islands()[isl];
        if (island.map.contains(sx, sy)) {
            const sim::SubTile t = island.map.sub_tile(viewer->m_buildings, sx, sy);
            Selection sel;
            sel.kind = Selection::Kind::Building;
            sel.island = isl;
            sel.x = static_cast<std::uint16_t>(t.building != nullptr ? t.origin_x : sx);
            sel.y = static_cast<std::uint16_t>(t.building != nullptr ? t.origin_y : sy);
            viewer->m_hud->set_selection(sel);
            viewer->m_camera.center_on(render::TilePos{island.x + sx, island.y + sy});
        }
    }
    if (options.select_ship && *options.select_ship < viewer->m_state->world.ships().size()) {
        const sim::Ship& ship = viewer->m_state->world.ships()[*options.select_ship];
        viewer->m_input->units().select(viewer->m_state->world, ui::UnitRef{ui::UnitRef::Kind::Ship, ship.id});
        viewer->m_input->selection_changed(false);
        viewer->m_camera.center_on(render::TilePos{static_cast<std::uint32_t>(std::max<std::int32_t>(ship.x, 0)),
                                                   static_cast<std::uint32_t>(std::max<std::int32_t>(ship.y, 0))});
    }
    if (options.select_soldier && *options.select_soldier < viewer->m_state->world.soldiers().size()) {
        const sim::Soldier& s = viewer->m_state->world.soldiers()[*options.select_soldier];
        viewer->m_input->units().select(viewer->m_state->world, ui::UnitRef{ui::UnitRef::Kind::Soldier, s.id});
        viewer->m_input->selection_changed(false);
        viewer->m_camera.center_on(render::TilePos{static_cast<std::uint32_t>(std::max(0.0, s.x())),
                                                   static_cast<std::uint32_t>(std::max(0.0, s.y()))});
    }
    if (viewer->in_menu()) {
        // In the main menu, preload the season of lastgame.o1602 (if any) so "Continue" does not
        // have to discard and rebuild the terrain sprites.
        if (const auto hinted = viewer->peek_save_season(slot_file(save_folder(), kLastGameSlot))) {
            viewer->start_preloading_for(hinted->first, hinted->second, true);
        } else {
            viewer->start_preloading();
        }
    } else {
        viewer->start_preloading();
    }
    // The menu draws no world: its sprites are made while the player chooses, and a quit from the
    // menu does not wait for them. A game that starts without the menu needs them now.
    if (!viewer->in_menu()) {
        if (auto status = viewer->ensure_graphics(viewer->m_camera.view().zoom); !status) {
            return status.error();
        }
    }
    if (options.multiplayer) {
        if (auto status = viewer->start_multiplayer(); !status) {
            return status.error();
        }
        if (viewer->client_session() != nullptr && viewer->m_hud && viewer->m_hud->multiplayer() != nullptr) {
            // Joining from the command line: the menu shows the connection and the lobby.
            viewer->m_hud->open_multiplayer();
            viewer->m_hud->multiplayer()->show_connecting(options.multiplayer->address + ":" +
                                                          std::to_string(options.multiplayer->port));
        }
    }
    return viewer;
}

MapViewer::MapViewer(assets::GameDirectory game, ModContent mods, sim::World world, assets::Palette palette,
                     ViewerOptions options)
    : m_game(std::move(game)),
      m_mods(std::move(mods)),
      m_buildings(m_mods.buildings),
      m_palette(std::move(palette)),
      m_figures(m_mods.figures),
      m_options(std::move(options)),
      m_state(make_state(std::move(world), m_options.rules)),
      m_events(
          [this](const sim::Player& p, sim::PlayerId id) { return player_label(p, id, m_banners, m_state->world); }),
      m_clock(m_buildings),
      m_tool(m_buildings) {
    m_command_sink.set_simulation(&m_state->simulation);
    m_events.set_banners(&m_banners);
    m_events.set_messages(&m_messages);
    warn_if_state_damaged();
}

MapViewer::~MapViewer() {
    finish_save();  // the file it writes is complete before the program ends
    // The textures of the video and the HUD as well as the world's sprites, the sound's threads.
    // The other members with something of SDL's follow by themselves: m_sdl and m_window, declared
    // before all of them, go last.
    m_preloader.reset();  // cancels the zoom level being loaded
    m_map_picture.reset();
    m_video.reset();
    m_hud.reset();
    // Destroy staging incoming renderers first (they may borrow static palettes from m_graphics).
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
    m_sound.reset();
}

void MapViewer::quit() {
    const bool changed =
        (m_editor && m_editor->document.modified()) || (m_test_play && m_test_play->editor.document.modified());
    if (changed && m_hud) {
        if (m_hud->asking()) {
            return;  // the open question comes first: the changes are never dropped unasked
        }
        // The editor's changes are not kept anywhere else: ask first.
        EditorRequest request{EditorRequest::Kind::Close};
        request.name = "quit";
        m_editor_pending = request;
        m_hud->ask(ui::tr("editor.discard"));
        return;
    }
    std::fprintf(stderr, "quit: the key for quitting (Ctrl+Q)\n");
    m_running = false;
}

bool MapViewer::on_background(void* viewer, SDL_Event* event) {
    auto& self = *static_cast<MapViewer*>(viewer);
    if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND && self.m_between_steps) {
        self.keep_for_background();
    }
    return true;
}

bool MapViewer::poll_event(SDL_Event& event) {
    m_between_steps = true;
    const bool any = SDL_PollEvent(&event);
    m_between_steps = false;
    return any;
}

int MapViewer::run() {
    // A watch, not the event queue: Android stops the program inside SDL, while it polls or presents,
    // before the queue is read again.
    SDL_AddEventWatch(on_background, this);
    const int code = run_frames();
    SDL_RemoveEventWatch(on_background, this);
    return code;
}

int MapViewer::run_frames() {
    std::uint64_t last = annokit::platform::ticks_ms();
    const std::uint64_t run_start = annokit::platform::real_ticks_ms();
    std::uint64_t fps_start = last;
    std::uint32_t fps_frames = 0;
    std::uint32_t frames = 0;
    if (!m_options.save.empty()) {
        // A .gam the original cannot take (more than 7 players, a world too large) is told now, not
        // only after the game, when nothing can be done about it any more.
        std::string ending = annokit::core::path_to_utf8(m_options.save.extension());
        std::transform(ending.begin(), ending.end(), ending.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ending == ".gam") {
            if (auto bytes = sim::write_savegame(m_state->world, m_buildings, &m_state->simulation); !bytes) {
                std::fprintf(stderr, "error: --save %s: %s\n", annokit::core::path_to_utf8(m_options.save).c_str(),
                             bytes.error().message.c_str());
                return 1;
            }
        }
    }
    if (m_options.editor) {
        start_editor();
    }
    update_title(0.0);
    while (m_running) {
        adopt_preloaded_graphics();
        SDL_Event event;
        for (const ViewerOptions::ScriptedInput& in : m_options.input) {
            if (in.frame != frames) {
                continue;
            }
            SDL_Event e{};
            switch (in.kind) {
                case ViewerOptions::ScriptedInput::Kind::Move:
                    e.type = SDL_EVENT_MOUSE_MOTION;
                    e.motion.x = in.x;
                    e.motion.y = in.y;
                    break;
                case ViewerOptions::ScriptedInput::Kind::Down:
                case ViewerOptions::ScriptedInput::Kind::Up:
                    e.type = in.kind == ViewerOptions::ScriptedInput::Kind::Down ? SDL_EVENT_MOUSE_BUTTON_DOWN
                                                                                 : SDL_EVENT_MOUSE_BUTTON_UP;
                    e.button.button = in.right ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
                    e.button.down = in.kind == ViewerOptions::ScriptedInput::Kind::Down;
                    e.button.x = in.x;
                    e.button.y = in.y;
                    SDL_SetModState(static_cast<SDL_Keymod>(in.mod));  // what the click reads as held
                    break;
                case ViewerOptions::ScriptedInput::Kind::Key:
                    e.type = SDL_EVENT_KEY_DOWN;
                    e.key.key = static_cast<SDL_Keycode>(in.key);
                    e.key.scancode = SDL_GetScancodeFromKey(e.key.key, nullptr);
                    e.key.mod = in.mod;
                    e.key.down = true;
                    break;
                case ViewerOptions::ScriptedInput::Kind::Text:
                    e.type = SDL_EVENT_TEXT_INPUT;
                    e.text.text = in.text.c_str();  // the options outlive the event
                    break;
                case ViewerOptions::ScriptedInput::Kind::PadDown:
                case ViewerOptions::ScriptedInput::Kind::PadUp:
                    m_gamepad.script_button(in.key, in.kind == ViewerOptions::ScriptedInput::Kind::PadDown);
                    continue;  // the controller sends its own events
                case ViewerOptions::ScriptedInput::Kind::PadAxis:
                    m_gamepad.script_axis(in.key, static_cast<std::int16_t>(in.x));
                    continue;
                case ViewerOptions::ScriptedInput::Kind::Wheel:
                    e.type = SDL_EVENT_MOUSE_WHEEL;
                    e.wheel.y = static_cast<float>(in.key);
                    e.wheel.mouse_x = in.x;
                    e.wheel.mouse_y = in.y;
                    e.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
                    break;
            }
            SDL_PushEvent(&e);
        }
        if (termination_requested()) {
            m_running = false;  // SIGTERM and the like: ended as by the close button, settings kept
        }
        while (poll_event(event)) {
            if (m_touch.handle(event, *m_input, m_window->sdl_window()) ||
                m_gamepad.handle(event, *m_input, m_window->sdl_window())) {
                continue;  // its clicks and keys come back as events of the mouse and the keys
            }
            switch (m_video->route(event, m_hud.get())) {
                case VideoController::Input::Game:
                    handle_event(event);
                    break;
                case VideoController::Input::TogglePause:
                    toggle_pause_video();
                    break;
                case VideoController::Input::LeftReleased:
                    m_input->release_left();
                    break;
                case VideoController::Input::Taken:
                    break;
            }
        }
        annokit::platform::advance_fixed_clock();  // a run of N frames: the same step every frame
        const std::uint64_t now = annokit::platform::ticks_ms();
        const auto delta = static_cast<std::uint32_t>(std::min<std::uint64_t>(now - last, 1000));
        last = now;
        if (m_controller != m_gamepad.controller()) {
            m_controller = !m_controller;
            refresh_display();  // its row for the controller
        }
        m_input->set_pad_mouse(m_app_settings.display.pad_mouse);
        m_gamepad.frame(delta, *m_input, m_window->sdl_window());
        m_touch.frame(*m_input, m_window->sdl_window());
        ui::set_steppers(m_touch.used() && !m_editor);
        if (m_app_settings.display.touch_guide && m_touch.used() && m_hud && !m_editor && !m_hud->menu_active() &&
            !m_hud->modal() && !m_hud->typing()) {
            m_app_settings.display.touch_guide = false;
            save_settings();
            m_hud->open_touch_guide(display_model());
        }
        if (m_hud && m_hud->take_layout_change()) {
            lay_out();
        }
        m_input->set_click_roads(click_roads_on(m_app_settings.display, m_gamepad.controller() || m_touch.used()));
        m_tool.set_unpaid_blueprints(m_app_settings.display.unpaid_blueprints);
        m_input->set_original_mouse(m_options.original_mouse || m_app_settings.display.original_mouse);
        m_input->set_quick_build_hold(m_app_settings.display.quick_build);
        m_input->set_free_zoom(m_app_settings.display.free_zoom);
        m_input->quick_build_frame(delta);
        // A video that starts now plays in the minimap's window only while one is on screen.
        const bool video = m_video->frame(now, m_hud && !m_hud->menu_active());
        update_cursor(video && m_video->full_screen());
        follow_mouse_grab(video && m_video->full_screen());
        if (video && m_video->full_screen()) {
            // The game stands still while a video fills the screen (as in the original);
            // the time does not reach the simulation afterwards. Not in a multiplayer
            // game: the others would wait (M-018).
            if (m_session) {
                update(delta);
            }
            std::int32_t w = 0;
            std::int32_t h = 0;
            m_window->output_size(w, h);
            if (nothing_shown()) {
                SDL_Delay(16);
            } else {
                m_video->draw(w, h);
                present();
            }
        } else {
            m_input->sync_text_input();
            update_online();
            if (m_hud && m_hud->menu_active()) {
                apply_menu();  // no game runs behind the menu, but for a multiplayer game
                if (m_running && !m_hud->menu_active()) {
                    // Menu just closed for a game: ensure the current zoom's graphics before
                    // render() so the first frame never flashes black.
                    if (!m_session) {
                        m_graphics_reloading = false;
                    }
                    if (!m_graphics_reloading) {
                        if (auto status = ensure_graphics(m_camera.view().zoom); !status) {
                            std::fprintf(stderr, "error: %s\n", status.error().message.c_str());
                            return 1;
                        }
                    }
                }
                // Open1602: nor behind a spectator's score sheets, which follow the game (V3).
                if (m_session || live_rating()) {
                    update(delta);
                }
                refresh_rating(now);
                render();
            } else {
                // Leaving the menu: the game waits for the sprites of the zoom level if the
                // background has not made them yet; after a device reset it does not.
                if (m_graphics_reloading && m_graphics[static_cast<std::size_t>(m_camera.view().zoom)]) {
                    m_graphics_reloading = false;
                }
                if (!m_graphics_reloading) {
                    if (auto status = ensure_graphics(m_camera.view().zoom); !status) {
                        std::fprintf(stderr, "error: %s\n", status.error().message.c_str());
                        return 1;
                    }
                }
                if (m_editor) {
                    apply_editor();
                } else if (m_hud) {
                    // What the windows of the panel ordered (scuttling and disbanding ask first).
                    m_input->submit_orders(m_hud->take_commands(), false);
                    for (const TouchBar::Action a : m_hud->take_touch_bar_clicks()) {
                        m_input->touch_action(a);
                    }
                    update_blueprint_window();
                    update_template_window();
                    m_hud->set_moving_in_build_menu(m_state->simulation.rules().moving != sim::Moving::Off);
                    apply_options();
                }
                // An in-game load or season toggle via apply_options() may have dropped seasonal
                // pages; restore the active zoom before render() so no black frame flashes.
                if (!m_graphics_reloading && !m_graphics[static_cast<std::size_t>(m_camera.view().zoom)]) {
                    if (auto status = ensure_graphics(m_camera.view().zoom); !status) {
                        std::fprintf(stderr, "error: %s\n", status.error().message.c_str());
                        return 1;
                    }
                }
                update(delta);
                if (!m_editor) {
                    check_end_screen(now);
                }
                render();
            }
        }
        m_sound->frame(m_state->world.time_ms(), delta);

        transfer_saves();
        spare_battery();
        ++frames;
        ++fps_frames;
        if (now - fps_start >= 500) {
            update_title(fps_frames * 1000.0 / static_cast<double>(now - fps_start));
            fps_start = now;
            fps_frames = 0;
        }
        if (m_options.max_frames != 0 && frames >= m_options.max_frames) {
            break;
        }
    }
    if (m_options.max_frames == 0) {
        // A name still being typed in the multiplayer menu counts, as when leaving its field.
        if (m_hud && m_hud->multiplayer_open() && !m_hud->multiplayer()->name().empty()) {
            m_app_settings.player_name = m_hud->multiplayer()->name();
        }
        save_settings();  // the window's size for the next start
    }
    finish_save();
    if (m_options.max_frames != 0) {
        draw_map_picture(true);  // a run of a script; a player who quits does not wait for it
    }
    m_map_picture.reset();
    if (m_options.max_frames != 0) {
        const std::uint64_t elapsed = std::max<std::uint64_t>(annokit::platform::real_ticks_ms() - run_start, 1);
        std::fprintf(stderr, "%u frames in %llu ms (%.1f fps), %zu sprites in %zu batches in the last frame\n", frames,
                     static_cast<unsigned long long>(elapsed), frames * 1000.0 / static_cast<double>(elapsed),
                     m_sprites_drawn, m_batches_drawn);
    }
    if (!m_options.save.empty()) {
        if (auto status = save_game(m_options.save); !status) {
            std::fprintf(stderr, "error: %s\n", status.error().message.c_str());
            return 1;
        }
        std::fprintf(stderr, "game saved: %s\n", annokit::core::path_to_utf8(m_options.save).c_str());
    }
    if (!m_options.screenshot.empty()) {
        // Read back a complete frame.
        m_screenshot = ScreenshotRequest{m_options.screenshot};
        if (m_video->full_screen()) {
            std::int32_t w = 0;
            std::int32_t h = 0;
            m_window->output_size(w, h);
            m_video->draw(w, h);
            present();
        } else {
            render();
        }
        if (m_screenshot_error) {
            std::fprintf(stderr, "error: %s\n", m_screenshot_error->c_str());
            return 1;
        }
    }
    return 0;
}

void MapViewer::handle_event(const SDL_Event& original) {
    SDL_Event event = original;
    // Mouse positions in output pixels, independent of the screen's pixel density.
    SDL_ConvertEventToRenderCoordinates(m_window->sdl_renderer(), &event);
    // SDL_EVENT_RENDER_TARGETS_RESET needs nothing: the map's canvas is drawn anew every frame.
    switch (m_window->render_reset(event)) {
        case annokit::platform::RenderReset::Textures:
            std::fprintf(stderr, "the render device was reset: textures are made again\n");
            recreate_textures();
            return;
        case annokit::platform::RenderReset::Renderer:
            recreate_renderer();
            return;
        case annokit::platform::RenderReset::None:
            break;
    }
    switch (event.type) {
        case SDL_EVENT_QUIT:
            // The window's close button, Alt+F4 or the desktop: in the log, so that such an end is not
            // taken for a crash. Signals are reported by termination_requested().
            std::fprintf(stderr, "quit: the window was closed\n");
            m_running = false;
            break;
        case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:  // a phone turned round: its camera is on the other side
            lay_out();
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
            std::int32_t w = 0;
            std::int32_t h = 0;
            m_window->output_size(w, h);
            if (w <= 0 || h <= 0) {
                break;  // minimised on some systems: everything stays laid out for the last size
            }
            m_camera.set_screen(w, h, m_camera.scale());
            lay_out();
            follow_display_scale();  // a move to another screen may change both
            remember_window_size();
            break;
        }
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
            follow_display_scale();
            break;
        default:
            m_input->handle_event(event);
            break;
    }
}

void MapViewer::zoom_by(double steps, double sx, double sy) {
    if (steps == 0.0 || !std::isfinite(steps)) {
        return;
    }
    if (m_app_settings.display.free_zoom) {
        // Four notches of the wheel are one level (twice or half the size); the animation goes
        // on from where the last one aimed, so quick notches add up.
        const double from = m_zoom_target > 0.0 ? m_zoom_target : m_camera.magnification();
        m_zoom_target =
            std::clamp(from * std::exp2(-steps / 4.0), render::kMinMagnification, render::kMaxMagnification);
        m_zoom_anchor_x = sx;
        m_zoom_anchor_y = sy;
        return;
    }
    const int current = static_cast<int>(m_camera.view().zoom);
    const int next = std::clamp(current + (steps > 0.0 ? 1 : -1), 0, 2);
    if (next == current) {
        return;
    }
    const auto zoom = static_cast<render::Zoom>(next);
    if (auto status = ensure_graphics(zoom); !status) {
        std::fprintf(stderr, "error: %s\n", status.error().message.c_str());
        return;
    }
    m_camera.set_zoom(zoom, sx, sy);
}

void MapViewer::scale_by(int direction, double sx, double sy) {
    if (m_app_settings.display.free_zoom) {
        zoom_by(direction > 0 ? -4.0 : 4.0, sx, sy);
        return;
    }
    // The original's levels: whole pixel scales.
    const auto scale = static_cast<std::int32_t>(std::lround(m_camera.scale()));
    m_camera.set_scale(std::clamp(scale + (direction > 0 ? 1 : -1), 1, kMaxPixelScale), sx, sy);
}

void MapViewer::reset_zoom(double sx, double sy) {
    // The start's size (viewer_options: the large level at the screen's whole pixel scale).
    if (m_app_settings.display.free_zoom) {
        m_zoom_target = static_cast<double>(m_display_pixel_scale);
        m_zoom_anchor_x = sx;
        m_zoom_anchor_y = sy;
        return;
    }
    if (auto status = ensure_graphics(render::Zoom::Large); !status) {
        std::fprintf(stderr, "error: %s\n", status.error().message.c_str());
        return;
    }
    m_camera.set_zoom(render::Zoom::Large, sx, sy);
    m_camera.set_scale(m_display_pixel_scale, sx, sy);
}

void MapViewer::show_magnification(double magnification, double sx, double sy) {
    const render::ZoomChoice choice = render::zoom_for_magnification(magnification);
    if (choice.zoom != m_camera.view().zoom) {
        if (auto status = ensure_graphics(choice.zoom); !status) {
            std::fprintf(stderr, "error: %s\n", status.error().message.c_str());
            m_zoom_target = 0.0;
            return;
        }
    }
    m_camera.set_magnification(magnification, sx, sy);
}

void MapViewer::animate_zoom(std::uint32_t delta_ms) {
    if (m_zoom_target <= 0.0) {
        return;
    }
    // Exponentially towards the target in log space: the same speed zooming in and out, about
    // 0.15 s to get there.
    const double now = m_camera.magnification();
    const double t = 1.0 - std::exp(-static_cast<double>(delta_ms) / 45.0);
    double next = std::exp(std::log(now) + (std::log(m_zoom_target) - std::log(now)) * t);
    if (std::abs(std::log(m_zoom_target / next)) < 0.004 || delta_ms >= 1000) {
        next = m_zoom_target;  // there: exactly, so a whole scale draws without the canvas
        m_zoom_target = 0.0;
    }
    show_magnification(next, m_zoom_anchor_x, m_zoom_anchor_y);
}

void MapViewer::update(std::uint32_t delta_ms) {
    animate_zoom(delta_ms);
    m_input->scroll_with_keys(delta_ms);
    m_input->scroll_with_finger(delta_ms);
    if (m_app_settings.display.edge_scroll) {
        m_input->scroll_at_edges(delta_ms, m_app_settings.display.edge_speed);
    }
    if (m_editor) {
        // The editor's world is shown, never run (ADR 0013): no tick, no figures moving, no autosave.
        // The animations of the pictures (water, flags) go on, at 1x. The trade carts stand where
        // they were placed (they are land figures, not drawn with the ships).
        m_clock.advance(delta_ms, 1);
        m_tick_fraction = 1.0;
        m_ship_trail.set_fraction(m_tick_fraction);
        m_carts.update(m_state->world, m_buildings, m_figures, m_ship_trail, 0);
        return;
    }
    // The pause of the video ended another way (F3, another player): the video goes too.
    m_video->follow_pause(m_state->simulation.paused());
    m_input->follow_selection();
    m_input->end_blueprint_outside_build();
    // While the game is paused this only carries out the commands (building is possible then).
    // Ticks run while the frame has time (at least one); before each, the positions of the ships,
    // soldiers and walkers are kept so that they move smoothly between ticks. A computer too slow
    // for the speed runs the game slower instead of stalling (review point 20). Under a fixed clock
    // (--frames N) every tick owed runs, however long it takes: the frames do not hang on the computer.
    const bool budget = !annokit::platform::fixed_clock();
    const auto frame_end = std::chrono::steady_clock::now() + std::chrono::milliseconds(kTickBudgetMs);
    bool first = true;
    const auto before_tick = [&] {
        if (!first && budget && std::chrono::steady_clock::now() >= frame_end) {
            return false;
        }
        first = false;
        m_ship_trail.capture(m_state->world);
        m_soldiers.capture(m_state->world);
        m_walkers.capture(m_state->simulation.logistics(), m_state->world);
        return true;
    };
    if (m_session) {
        // A multiplayer game runs the frames the host has closed (ADR 0011).
        m_session->update(delta_ms, before_tick);
        update_lan_beacon();
        m_tick_fraction = m_session->tick_fraction();
        announce_take_overs();
        apply_session_events();  // may end the session
        // As it is now, for the frame drawn next: the menu's model is filled before the session
        // runs, and a game that came whole is loaded with the next update (and holds that frame).
        join_to_model();
    } else {
        m_session_roles.clear();
        if (!m_pending_load) {
            m_state->simulation.advance(delta_ms, before_tick);
        } else if (m_hud && !m_hud->asking()) {
            // A game waiting for its player: the one behind the question waits too, and the
            // question comes back when another one (leaving the program?) took its place.
            m_hud->ask_choice(ui::tr("dialog.choose_player"), m_pending_load->options, m_pending_load->players.size());
        }
        m_tick_fraction = m_state->simulation.tick_fraction();
    }
    update_chat();
    m_ship_trail.set_fraction(m_tick_fraction);
    if (!m_state->simulation.paused()) {
        place_listener();
        apply_production_events();
        apply_game_events();
        m_clock.advance(delta_ms, m_state->simulation.speed());
        update_ambient(drawn_tiles());  // also what is on screen (m_drawn_tiles)
        m_soldiers.sync(m_state->world, m_buildings, m_figures, m_tick_fraction, m_drawn_tiles);
        m_soldiers.advance(static_cast<std::uint32_t>(delta_ms), m_figures);
        m_walkers.update(m_state->simulation.logistics(), m_state->world, m_buildings, m_figures,
                         static_cast<std::uint32_t>(delta_ms) * m_state->simulation.speed(), m_tick_fraction,
                         m_drawn_tiles);
        m_carts.update(m_state->world, m_buildings, m_figures, m_ship_trail,
                       static_cast<std::uint32_t>(delta_ms) * m_state->simulation.speed());
        m_combat.frame(m_state->world, m_figures, m_tick_fraction);
        m_sound->figures({&m_walkers.instances(), &m_soldiers.instances(), &m_ambient.walkers()}, m_effects, m_figures,
                         m_state->world.time_ms(), m_state->simulation.speed(), m_drawn_tiles);
    }
    apply_construction();
    autosave_if_due();
}

void MapViewer::apply_construction() {
    m_events.command_results(m_state->simulation.take_command_results());
    const std::vector<sim::ConstructionEvent> events = m_state->simulation.take_construction_events();
    const bool changed = !events.empty();
    if (changed) {
        ++m_construction_serial;  // the circles of a clicked building's type may change
    }
    m_sound->construction(m_state->world, events);
    for (const sim::ConstructionEvent& e : events) {
        // A production entry that was freed or taken by a new building starts from its saved phase.
        if (e.kind == sim::ConstructionEvent::Kind::Removed && e.production) {
            m_production_phases.forget(*e.production);
        } else if (e.kind == sim::ConstructionEvent::Kind::Placed && e.x >= 0 && e.y >= 0) {
            if (const auto index = m_state->world.production_index(e.island, static_cast<std::uint16_t>(e.x),
                                                                   static_cast<std::uint16_t>(e.y))) {
                m_production_phases.forget(*index);
            }
            // With the setting on, a farm the local player placed plants its fields at once, as
            // key F would (clearing the forest for a crop or pasture). It is an ordinary order of
            // the local player (a farm of another player gives none), so every computer in a
            // multiplayer game sees the same.
            if (m_app_settings.display.plant_fields && e.type != nullptr &&
                (e.type->prod_kind == sim::prod::kFarm || e.type->prod_kind == sim::prod::kPasture)) {
                m_input->plant_fields_at(e.island, e.x, e.y);
            }
        }
    }
    m_stock_notes.add_treasures(m_state->world, m_buildings, events, m_local_player, stock_note_time());
    show_notices(m_events.construction_events(m_state->world, m_state->simulation.vision(), m_local_player, events));
    if (changed) {
        // Flags, smoke and status icons of the new buildings: only the islands built on are
        // collected again. The list stays ordered by island, as collect_building_figures() gives it.
        std::vector<std::uint16_t> islands;
        for (const sim::ConstructionEvent& e : events) {
            islands.push_back(e.island);
        }
        std::sort(islands.begin(), islands.end());
        islands.erase(std::unique(islands.begin(), islands.end()), islands.end());
        std::vector<render::BuildingFigure> fresh;
        for (const std::uint16_t island : islands) {
            if (island >= m_state->world.islands().size()) {
                continue;
            }
            fresh.clear();
            render::collect_island_building_figures(m_state->world, m_buildings, m_figures, island, fresh);
            const auto by_island = [](const render::BuildingFigure& f, std::uint16_t i) { return f.island < i; };
            const auto first =
                std::lower_bound(m_building_figures.begin(), m_building_figures.end(), island, by_island);
            auto last = first;
            while (last != m_building_figures.end() && last->island == island) {
                ++last;
            }
            const auto at = m_building_figures.erase(first, last);
            m_building_figures.insert(at, fresh.begin(), fresh.end());
        }
    }
}

void MapViewer::show_notices(const std::vector<Notice>& notices) {
    for (const Notice& n : notices) {
        if (const auto* a = std::get_if<Announcement>(&n)) {
            // The listener puts it into the status bar.
            m_sound->message(a->message, a->tile, a->about, a->text, a->voice);
            if (const auto video = m_sound->take_video()) {
                m_video->request(*video, a->tracks);
            }
        } else if (const auto* v = std::get_if<DirectVideo>(&n)) {
            m_video->request(v->number);
        } else if (const auto* u = std::get_if<ScoreUpdate>(&n)) {
            update_high_scores(u->defeated);
            if (u->progress) {
                record_progress();
            }
        }
    }
}

bool MapViewer::announce(std::string_view id, const MessageArgs& args, std::optional<std::pair<double, double>> tile,
                         std::optional<sim::PlayerId> about) {
    const auto message = m_messages.find(id);
    if (!message) {
        return false;
    }
    Announcement a;
    a.message = *message;
    a.tile = tile;
    a.about = about;
    a.text = m_messages.text(*message, ui::current_language(), args);
    show_notices({a});
    return true;
}

void MapViewer::notify(std::string text, std::string_view log) {
    m_events.notify(std::move(text), log, annokit::platform::ticks_ms());
}

void MapViewer::toggle_pause_video() {
    if (m_session && !m_session->may_change_speed()) {
        // Only the host controls the speed (MS-20): the order goes in to tell the player, the video
        // stays off.
        m_command_sink.submit(
            sim::GameSpeedOrder{m_local_player, sim::GameSpeedOrder::Op::Pause, m_state->simulation.speed()});
        return;
    }
    const bool on = m_video->toggle_pause(m_state->simulation.paused());
    m_command_sink.submit(sim::GameSpeedOrder{m_local_player,
                                              on ? sim::GameSpeedOrder::Op::Pause : sim::GameSpeedOrder::Op::Resume,
                                              m_state->simulation.speed()});
}

void MapViewer::follow_mouse_grab(bool video_full_screen) {
    // Full screen keeps the mouse for edge scrolling (as the original's did), so that it does not
    // slip onto a second screen, but lets it go while edge scrolling pauses (a menu or a window is
    // open, a video plays), so that the mouse can reach another screen then. In a window only if
    // the player asks for it, then always.
    const DisplaySettings& display = m_app_settings.display;
    const bool scrolling = display.edge_scroll && m_window->fullscreen() && !video_full_screen &&
                           !(m_input && m_input->edge_scroll_paused());
    m_window->set_mouse_grab(display.grab_mouse || scrolling);
}

void MapViewer::lay_out() {
    if (!m_hud) {
        return;
    }
    std::int32_t w = 0;
    std::int32_t h = 0;
    m_window->output_size(w, h);
    if (w <= 0 || h <= 0) {
        return;  // minimised: no scale fits into nothing
    }
    // What the camera's cutout leaves, in window coordinates.
    int window_w = 0;
    SDL_Rect safe{};
    if (SDL_GetWindowSize(m_window->sdl_window(), &window_w, nullptr) && window_w > 0 &&
        SDL_GetWindowSafeArea(m_window->sdl_window(), &safe)) {
        const double pixels = static_cast<double>(w) / window_w;
        m_hud->set_insets(static_cast<std::int32_t>(safe.x * pixels),
                          static_cast<std::int32_t>((window_w - safe.x - safe.w) * pixels));
    }
    const ui::Rect view =
        m_hud->layout(w, h, ui_scale_for(m_app_settings.display.ui_scale, w, h, m_window->display_scale()));
    m_camera.set_screen(view.w, view.h, m_camera.scale());
}

void MapViewer::follow_display_scale() {
    const std::int32_t scale = render::pixel_scale_for(m_window->display_scale(), kMaxPixelScale);
    if (scale == m_display_pixel_scale) {
        return;
    }
    std::int32_t w = 0;
    std::int32_t h = 0;
    m_window->output_size(w, h);
    if (m_app_settings.display.free_zoom) {
        // The same size on the new screen: the magnification grows or shrinks with its scale.
        const double m = m_camera.magnification() * scale / m_display_pixel_scale;
        m_display_pixel_scale = scale;
        m_zoom_target = 0.0;
        show_magnification(m, w / 2.0, h / 2.0);
    } else {
        // Ctrl +/- of the player stays on top of the screen's scale.
        const auto own = static_cast<std::int32_t>(std::lround(m_camera.scale())) - m_display_pixel_scale;
        m_display_pixel_scale = scale;
        m_camera.set_scale(std::clamp(scale + own, 1, kMaxPixelScale), w / 2.0, h / 2.0);
    }
    lay_out();  // the interface's size may follow the desktop's scale
    std::fprintf(stderr, "display scale %.2f: map scale %.2f\n", static_cast<double>(m_window->display_scale()),
                 m_camera.scale());
}

void MapViewer::apply_game_events() {
    const std::vector<sim::MilitaryEvent> military = m_state->simulation.take_military_events();
    m_sound->combat(m_state->world, m_figures, military, m_local_player, m_state->world.time_ms());
    m_combat.military(m_state->world, m_buildings, m_figures, military);
    m_events.set_rival_wars(m_app_settings.display.rival_wars);
    show_notices(m_events.diplomacy_notices(m_state->world, m_state->simulation.vision(), m_local_player,
                                            m_state->simulation.take_diplomacy_notices()));
    show_notices(m_events.game_events(m_state->world, m_local_player, m_state->simulation.take_game_events(),
                                      annokit::platform::ticks_ms()));
    apply_script_output();
}

void MapViewer::apply_script_output() {
    if (!m_state->scripts) {
        return;
    }
    for (const script::ScriptNote& note : m_state->scripts->take_notes()) {
        std::fprintf(stderr, "script %s: %s\n", note.package.c_str(), note.text.c_str());
        if (note.error) {
            // A scenario's own script is no mod's; its errors name it already ("scenario:7: ...").
            const bool own = note.package == script::kScenarioScript;
            const std::string text = ui::from_utf8(own ? note.text : note.package + ": " + note.text);
            m_events.notify(ui::tr(own ? "error.scenario_script" : "error.script", {text}),
                            "error.script " + note.package, annokit::platform::ticks_ms());
        }
    }
    for (const script::ScriptMessage& message : m_state->scripts->take_messages()) {
        if (message.player != sim::kNoPlayer && message.player != m_local_player) {
            continue;
        }
        std::vector<std::pair<std::string, std::string>> values;
        for (const auto& [name, value] : message.args) {
            values.emplace_back(name, ui::from_utf8(value));
        }
        MessageArgs args;
        for (const auto& [name, value] : values) {
            args.emplace_back(name, value);
        }
        if (!announce(message.id, args, std::nullopt,
                      message.about != sim::kNoPlayer ? std::optional<sim::PlayerId>(message.about) : std::nullopt)) {
            std::fprintf(stderr, "script: no message \"%s\" (messages.toml)\n", message.id.c_str());
            // On the screen too: a script's maker finds the typing error where it shows.
            m_events.notify(ui::tr("error.script_message", {ui::from_utf8(message.id)}),
                            "error.script_message " + message.id, annokit::platform::ticks_ms());
        }
    }
}

render::TilePos MapViewer::home_tile() const {
    for (const sim::City& c : m_state->world.cities()) {
        if (c.owner == m_local_player && c.warehouse_x && c.warehouse_y && c.island < m_state->world.islands().size()) {
            const sim::WorldIsland& island = m_state->world.islands()[c.island];
            return render::TilePos{island.x + *c.warehouse_x, island.y + *c.warehouse_y};
        }
    }
    for (const sim::Ship& s : m_state->world.ships()) {
        if (s.owner == m_local_player) {
            return render::TilePos{static_cast<std::uint32_t>(s.x), static_cast<std::uint32_t>(s.y)};
        }
    }
    if (!m_state->world.islands().empty()) {
        const auto& island = m_state->world.islands().front();
        return render::TilePos{island.x + island.map.width() / 2, island.y + island.map.height() / 2};
    }
    return render::TilePos{m_state->world.width() / 2, m_state->world.height() / 2};
}

std::string MapViewer::debug_title(double fps) {
    // For development (O1602_DEBUG_TITLE): what lies under the mouse and is selected, in English.
    const auto& view = m_camera.view();
    char scale[32];
    std::snprintf(scale, sizeof scale, " x%.2f%s", m_camera.scale(), m_map_canvas->used() ? " (canvas)" : "");
    std::string title = "Open1602 - " + game_title() + " | " + zoom_name(view.zoom) + scale + " | rotation " +
                        std::to_string(view.rotation) + " | " +
                        std::string(kSeasonNames[static_cast<std::size_t>(wanted_season())]);
    if (const auto tile = m_input->tile_at_mouse()) {
        title += " | tile " + std::to_string(tile->x) + "," + std::to_string(tile->y);
        const auto& cell = m_state->world.cell(tile->x, tile->y);
        if (cell.island != sim::World::kSea) {
            title += " (island " + std::to_string(cell.island);
            const auto& island = m_state->world.islands()[cell.island];
            const sim::MapCell& top = island.map.top(cell.local_x, cell.local_y);
            if (const sim::City* city = m_state->world.city(cell.island, top.city)) {
                title += ", " + ui::to_utf8(city->name);
            }
            if (const sim::Player* p = m_state->world.player(top.owner)) {
                title += ", " + player_label(*p, top.owner, m_banners, m_state->world);
            }
            title += ")";
        }
    }
    const ui::UnitSelection& units = m_input->units();
    const sim::Soldier* soldier = units.size() == 1 && units.kind() == ui::UnitRef::Kind::Soldier
                                      ? m_state->world.soldier(units.units().front().id)
                                      : nullptr;
    if (soldier != nullptr) {
        const assets::FigureType* type = m_figures.get(soldier->figure);
        const std::uint32_t max = type != nullptr ? std::max<std::uint32_t>(1, type->combat.max_health) : 1U;
        const std::uint32_t health = soldier->health != 0 ? soldier->health : max;
        title += " | unit #" + std::to_string(soldier->figure);
        if (const sim::Player* p = m_state->world.player(soldier->owner)) {
            title += " (" + player_label(*p, soldier->owner, m_banners, m_state->world) + ")";
        }
        title += " " + std::to_string(health * 100 / max) + " %";
    } else if (units.size() > 1) {
        title += " | " + std::to_string(units.size()) + " selected";
    }
    if (m_input->pick() != MapInput::Pick::None) {
        title += m_input->pick() == MapInput::Pick::Attack ? " | ATTACK" : " | PATROL";
    }
    const sim::Ship* selected_ship = units.size() == 1 && units.kind() == ui::UnitRef::Kind::Ship
                                         ? m_state->world.ship(units.units().front().id)
                                         : nullptr;
    if (const sim::Ship* ship = selected_ship) {
        title += " | ship " + ui::to_utf8(ship->name);
        if (const sim::Player* p = m_state->world.player(ship->owner)) {
            title += " (" + player_label(*p, ship->owner, m_banners, m_state->world) + ")";
        }
        char info[64];
        std::snprintf(info, sizeof info, " %.1f tiles/s", m_state->simulation.fleet().speed_milli(*ship) / 1000.0);
        title += info;
        for (const sim::CargoSlot& c : ship->cargo) {
            if (c.ware != 0) {
                title += ", " + std::to_string(c.amount / 32) + " t #" + std::to_string(c.ware);
            }
        }
        if (ship->route.active) {
            title += ", trade route";
        }
        if (ship->explore_steps != 0) {
            title += ", exploring " + std::to_string((11 - ship->explore_steps) * 100 / 11) + " %";
        } else if (ship->owner == m_local_player &&
                   m_state->simulation.fleet().explore_state(*ship, m_local_player) == sim::ExploreState::Possible) {
            title += ", X: explore island";
        }
    }
    // Over an island its player has explored: the crops, as in the original's help bar.
    if (const auto spot = m_input->spot_at_mouse()) {
        const sim::WorldIsland& isl = m_state->world.islands()[spot->island];
        if (isl.explored_by(m_local_player) || m_local_player == sim::kNoPlayer) {  // a spectator: every island
            title += " | " + crops_text(isl, m_state->world.balance().climates);
        }
    }
    if (m_tool.active()) {
        title += " | " + m_tool.describe();
        if (!m_tool_status.empty()) {
            title += ": " + m_tool_status;
        }
    }
    char perf[96];
    std::snprintf(perf, sizeof perf, " | %.0f fps, %zu sprites, %zu batches", fps, m_sprites_drawn, m_batches_drawn);
    title += perf;
    return title;
}

std::string MapViewer::game_title() const {
    // The game's own name, the same on every computer of a multiplayer game; else its file.
    // The History Edition writes a placeholder ("[[48]]" for "Endlosspiel").
    if (const std::string name = sim::game_identity(m_state->world).name; !name.empty()) {
        return ui::to_utf8(m_game.expand(name));
    }
    return annokit::core::path_to_utf8(m_options.scenario.stem());
}

void MapViewer::update_title(double fps) {
    // The window title: the game, its time and speed, in the player's language. With
    // O1602_DEBUG_TITLE set it also shows what lies under the mouse, the selection and the frame rate.
    // In the menus no game is played (the world behind them is only a backdrop): the name alone.
    m_fps = fps;
    const bool in_menu = m_hud && m_hud->menu_active() && !m_debug_title;
    if (in_menu) {
        m_title_real_ms = 0;  // the time in the menus does not count as a slow game
        m_window->set_title("Open1602" + session_title());
        return;
    }
    if (m_editor && !m_debug_title) {
        // The editor's world does not run: its map's name and whether it has unsaved changes.
        m_title_real_ms = 0;
        const std::string name =
            m_editor->source_name.empty() ? ui::tr("editor.untitled") : ui::to_utf8(m_editor->source_name);
        m_window->set_title(ui::tr("title.editor", {name}) + (m_editor->document.modified() ? " *" : ""));
        return;
    }
    std::string title = m_debug_title ? debug_title(fps) : "Open1602 - " + game_title();
    const std::uint64_t seconds = m_state->simulation.game_time_ms() / 1000;
    char clock[32];
    std::snprintf(clock, sizeof clock, " | %02llu:%02llu:%02llu", static_cast<unsigned long long>(seconds / 3600),
                  static_cast<unsigned long long>(seconds / 60 % 60), static_cast<unsigned long long>(seconds % 60));
    title += clock;
    if (m_state->simulation.paused()) {
        title += " | " + ui::tr("title.paused");
    } else if (m_state->simulation.speed() != 1) {
        title += " | " + ui::tr("title.speed", {std::to_string(m_state->simulation.speed())});
    }
    // A computer too slow for the speed lets the game run slower (Simulation::behind()): the speed
    // reached since the last title.
    const std::uint64_t now = annokit::platform::ticks_ms();
    const std::uint64_t game_ms = m_state->simulation.game_time_ms();
    // A multiplayer game that ended or waits for a player stands still on purpose (the title says
    // why), not because this computer is too slow.
    const bool stands = m_state->simulation.paused() || (m_session && (m_session->ended() || m_session->waiting()));
    if (!stands && now > m_title_real_ms && game_ms >= m_title_game_ms && m_title_real_ms != 0) {
        const double reached =
            static_cast<double>(game_ms - m_title_game_ms) / static_cast<double>(now - m_title_real_ms);
        if (reached < 0.9 * m_state->simulation.speed()) {
            char speed[16];
            std::snprintf(speed, sizeof speed, "%.1f", reached);
            title += " | " + ui::tr("title.too_slow", {speed});
        }
    }
    m_title_real_ms = now;
    m_title_game_ms = game_ms;
    m_window->set_title(title + session_title());
}

std::string MapViewer::session_title() const {
    if (!m_session) {
        return {};
    }
    std::size_t players = 0;
    for (const net::Member& m : m_session->roster()) {
        players += m.seat != sim::kNoPlayer ? 1 : 0;
    }
    std::string title = " | " + ui::tr("title.multiplayer", {std::to_string(players)});
    if (m_session->ended()) {
        title += ", " + ui::tr("title.multiplayer_ended");
    } else if (m_session->waiting()) {
        title += ", " + ui::tr("title.multiplayer_waiting");
    }
    return title;
}

std::filesystem::path MapViewer::data_folder() {
    std::filesystem::path folder = user_folder();
    if (folder.empty()) {
        // Never the working folder: started from the installation, the game would write into it.
        std::error_code ec;
        folder = std::filesystem::temp_directory_path(ec) / "Open1602";
        static bool warned = false;
        if (!std::exchange(warned, true)) {
            std::fprintf(stderr, "warning: no user data folder (%s), using %s\n", SDL_GetError(),
                         annokit::core::path_to_utf8(folder).c_str());
        }
    }
    return folder;
}

std::filesystem::path MapViewer::own_scenario_folder() {
    const std::filesystem::path folder = data_folder() / kOwnScenariosFolder;
    // Made empty at once, so that players find where their scenarios go.
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    return folder;
}

void MapViewer::present() {
    if (auto request = std::exchange(m_screenshot, std::nullopt)) {
        finish_screenshot(true);
        std::future<annokit::core::Status> written;
        if (auto started = start_screenshot(request->path)) {
            written = std::move(started).value();
        } else {
            std::promise<annokit::core::Status> failed;
            failed.set_value(started.error());
            written = failed.get_future();
        }
        const bool wait = !request->notify;  // a script's: it goes on once the file is there
        m_screenshot_job = ScreenshotJob{std::move(*request), std::move(written)};
        finish_screenshot(wait);
    }
    finish_screenshot(false);
    draw_cursor();
    m_between_steps = true;
    m_window->present();
    m_between_steps = false;
    if (m_hud) {
        m_hud->next_frame();
    }
    draw_map_picture();
}

}  // namespace o1602::app
