// SPDX-License-Identifier: GPL-3.0-or-later
#include "map_viewer.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <future>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <random>
#include <span>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>

#include "app_icon.hpp"
#include "diagnostics.hpp"
#include "endless_setup.hpp"
#include "fertility_view.hpp"
#include "mod_rules.hpp"
#include "tile_status.hpp"

#include "annokit/core/file.hpp"
#include "annokit/core/png_writer.hpp"
#include "annokit/core/text.hpp"

#include "o1602/assets/chunk_file.hpp"
#include "o1602/assets/cursor_resource.hpp"
#include "o1602/assets/data_fixes.hpp"
#include "o1602/assets/game_content.hpp"
#include "o1602/assets/game_data.hpp"
#include "o1602/assets/high_scores.hpp"
#include "o1602/assets/package_graphics.hpp"
#include "o1602/assets/package_sounds.hpp"
#include "o1602/assets/resident_classes.hpp"
#include "o1602/assets/sprite_sheet.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/assets/unlock_levels.hpp"
#include "o1602/audio/package_music.hpp"
#include "o1602/render/field_picture.hpp"
#include "o1602/render/river_holes.hpp"
#include "o1602/render/sdl_picture.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/sim/game_data.hpp"
#include "o1602/sim/growth.hpp"
#include "o1602/sim/new_game.hpp"
#include "o1602/sim/package_islands.hpp"
#include "o1602/sim/package_landscapes.hpp"
#include "o1602/sim/random.hpp"
#include "o1602/ui/build_menu.hpp"
#include "o1602/ui/localization.hpp"
#include "o1602/ui/package_icons.hpp"

namespace o1602::app {

namespace {

/// Why a building cannot go here, in the player's language, for the status line.
std::string refusal_text(sim::BuildRefusal refusal) {
    const char* key = [refusal] {
        switch (refusal) {
            case sim::BuildRefusal::None:
                return "build.refusal.ok";
            case sim::BuildRefusal::UnknownBuilding:
                return "build.refusal.unknown";
            case sim::BuildRefusal::OutsideIsland:
                return "build.refusal.outside_island";
            case sim::BuildRefusal::Terrain:
                return "build.refusal.terrain";
            case sim::BuildRefusal::Territory:
                return "build.refusal.territory";
            case sim::BuildRefusal::ForeignCity:
                return "build.refusal.foreign_city";
            case sim::BuildRefusal::CityLimit:
                return "build.refusal.city_limit";
            case sim::BuildRefusal::SecondKontor:
                return "build.refusal.second_kontor";
            case sim::BuildRefusal::NoCoast:
                return "build.refusal.no_coast";
            case sim::BuildRefusal::NoDeposit:
                return "build.refusal.no_deposit";
            case sim::BuildRefusal::NoRock:
                return "build.refusal.no_rock";
            case sim::BuildRefusal::NoRiver:
                return "build.refusal.no_river";
            case sim::BuildRefusal::UnitInTheWay:
                return "build.refusal.unit_in_the_way";
            case sim::BuildRefusal::Locked:
                return "build.refusal.locked";
            case sim::BuildRefusal::Limit:
                return "build.refusal.limit";
            case sim::BuildRefusal::Infertile:
                return "build.refusal.infertile";
            case sim::BuildRefusal::Overlap:
                return "build.refusal.overlap";
            case sim::BuildRefusal::Money:
                return "build.refusal.money";
            case sim::BuildRefusal::Tools:
                return "build.refusal.tools";
            case sim::BuildRefusal::Wood:
                return "build.refusal.wood";
            case sim::BuildRefusal::Bricks:
                return "build.refusal.bricks";
            case sim::BuildRefusal::Cannons:
                return "build.refusal.cannons";
            case sim::BuildRefusal::ShipTooFar:
                return "build.refusal.ship_too_far";
            case sim::BuildRefusal::Immovable:
                return "build.refusal.immovable";
            case sim::BuildRefusal::Neutral:
                return "build.refusal.neutral";
            case sim::BuildRefusal::EnemyNear:
                return "build.refusal.enemy_near";
            case sim::BuildRefusal::FoundFromShip:
                return "build.refusal.found_from_ship";
            case sim::BuildRefusal::KontorFromMenu:
                return "build.refusal.kontor_from_menu";
            case sim::BuildRefusal::MarketReach:
                return "build.refusal.market_reach";
        }
        return "build.refusal.unknown";
    }();
    return ui::tr(key);
}

/// Why a building cannot be moved, as the status line says it.
std::string_view move_refusal_key(sim::MoveRefusal refusal) {
    switch (refusal) {
        case sim::MoveRefusal::Holds:
            return "build.move.holds";
        case sim::MoveRefusal::Busy:
            return "build.move.busy";
        case sim::MoveRefusal::Disaster:
            return "build.move.disaster";
        case sim::MoveRefusal::None:
        case sim::MoveRefusal::Nothing:
        case sim::MoveRefusal::NoBuilding:
            break;
    }
    return "build.move.select";
}

/// Whether any tile of `item` lies in a city of `player` (the original's edge rule could take it).
bool touches_own_land(const sim::IslandMap& map, const sim::PlannedBuild& item, sim::PlayerId player) {
    std::uint32_t w = 1;
    std::uint32_t h = 1;
    sim::rotated_size(*item.type, item.rotation, w, h);
    for (std::uint32_t j = 0; j < h; ++j) {
        for (std::uint32_t i = 0; i < w; ++i) {
            const std::int32_t x = item.x + static_cast<std::int32_t>(i);
            const std::int32_t y = item.y + static_cast<std::int32_t>(j);
            if (map.contains(x, y) &&
                map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).owner == player) {
                return true;
            }
        }
    }
    return false;
}

/// A building in the build tool that only lacks gold or goods blinks: shown for this long, then
/// hidden for as long, as in the original.
constexpr std::uint64_t kShortOfMeansBlinkMs = 300;
/// The tint over what the copy tool's drag would take into the hand.
constexpr assets::Rgba kCopyMark{96, 160, 232, 110};
/// How the local player's blueprints are drawn: translucent, the ground showing through, as
/// planned buildings look in later Anno games.
constexpr assets::Rgba kBlueprintTint{255, 255, 255, 150};
/// And a light blue over their ground, which tells them apart from what stands there.
constexpr assets::Rgba kBlueprintMark{90, 150, 255, 100};
/// What the controller's A would select.
constexpr assets::Rgba kPadHoverMark{255, 224, 64, 90};
constexpr assets::Rgba kPadEnemyMark{255, 48, 32, 110};
/// Real time a frame may spend on ticks; the rest of the frame draws.
constexpr int kTickBudgetMs = 25;
/// The status line under a still mouse is worked out again this often (FB-1).
constexpr std::uint64_t kTileStatusMs = 100;
/// The renderer draws textures of one byte per pixel with a palette.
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

namespace {

/// What the mods' files say is wrong, in the log.
void log_mod_problems(const std::vector<std::string>& problems) {
    for (const std::string& p : problems) {
        std::fprintf(stderr, "mods: %s\n", p.c_str());
    }
}

ModRules logged_mod_rules(std::span<const assets::ModPackage> packages, assets::BuildingTable& buildings,
                          assets::FigureTable& figures) {
    std::vector<std::string> problems;
    ModRules rules = load_mod_rules(packages, buildings, figures, problems);
    log_mod_problems(problems);
    return rules;
}

/// The game's tables, read anew, with what `packages` add.
annokit::core::Result<ModContent> load_mod_content(const assets::GameDirectory& game, bool data_fixes,
                                                   std::span<const assets::ModPackage> packages) {
    auto buildings = assets::BuildingTable::load(game);
    if (!buildings) {
        return buildings.error();
    }
    auto figures = assets::FigureTable::load(game);
    if (!figures) {
        return figures.error();
    }
    if (data_fixes) {
        std::vector<std::string_view> fixed = assets::fixes::fix_buildings(*buildings);
        for (const std::string_view id : assets::fixes::fix_figures(*figures)) {
            fixed.push_back(id);
        }
        for (const std::string_view id : fixed) {
            std::fprintf(stderr, "data fix %.*s\n", static_cast<int>(id.size()), id.data());
        }
    }
    ModRules rules = logged_mod_rules(packages, *buildings, *figures);
    return ModContent{assets::content_of(packages), std::move(buildings).value(), std::move(figures).value(),
                      std::move(rules)};
}

/// `world` gets what `mods` give a game that does not bring its own.
void give_content(sim::World& world, const ModContent& mods) {
    world.set_factions(mods.rules.factions);
    world.replace_factions(mods.rules.faction_replacements);
    world.set_balance(mods.rules.balance);
    world.set_packages(mods.packages);
    world.set_own_buildings(mods.rules.own);
    world.set_own_figures(mods.rules.own_figures);
    world.set_goods(mods.rules.goods);
    world.set_resident_classes(mods.rules.classes);
    world.set_infra_levels(mods.rules.levels);
}

std::vector<sim::PackageLandscape> logged_landscapes(std::span<const assets::ModPackage> packages) {
    std::vector<std::string> problems;
    std::vector<sim::PackageLandscape> presets = load_package_landscapes(packages, problems);
    log_mod_problems(problems);
    return presets;
}

/// The packages' island templates, which new own worlds draw from (package_islands.hpp).
std::vector<sim::PackageIsland> logged_islands(std::span<const assets::ModPackage> packages) {
    std::vector<std::string> problems;
    std::vector<sim::PackageIsland> islands = sim::load_package_islands(packages, problems);
    log_mod_problems(problems);
    return islands;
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
            if (world) {
                if (const std::string problem = own_content_problem(*world, mods->rules); !problem.empty()) {
                    return annokit::core::make_error(annokit::core::ErrorCode::NotFound, "savegame: " + problem);
                }
            }
            if (world) {
                // A scenario that makes its islands or crops when the game starts (ADR 0013).
                world =
                    sim::start_scenario(std::move(world).value(), game, mods->buildings, options.world, &world_notes);
            }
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

void MapViewer::warn_if_state_damaged() const {
    if (m_state->simulation.state_damaged()) {
        std::fprintf(stderr,
                     "warning: the savegame's running state could not be read; the game continues "
                     "from the world alone (computer players, walkers and clocks start anew)\n");
    }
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

render::GraphicsOptions MapViewer::make_graphics_options(render::Season season, bool fade) const {
    render::GraphicsOptions options;
    options.page_size = m_window->max_texture_size() >= 4096 ? 4096U : 2048U;
    options.indexed_pages = m_app_settings.display.indexed_textures && indexed_textures(m_window->sdl_renderer());
    options.derive_missing_sheets = m_options.derive_small_figures;
    options.dither = m_app_settings.display.classic_graphics;
    options.season = season;
    options.fade_season = fade;
    options.dock_sprites = render::dock_sprites(m_buildings);
    options.mouth_sprites = render::mouth_sprites(m_buildings);
    if (m_app_settings.data_fixes && !m_options.original_data) {
        options.river_sprites = render::river_sprites(m_buildings);
    }
    if (season != render::Season::Summer || fade) {
        options.sea_sprites = render::sea_sprites(m_buildings);
        options.nature_sprites = render::nature_sprites(m_buildings);
        options.ground_sprites = render::ground_sprites(m_buildings);
        options.forest_sprites = render::forest_sprites(m_buildings);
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

namespace {
constexpr std::array<std::string_view, 4> kSeasonNames{"spring", "summer", "autumn", "winter"};  // render::Season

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
}  // namespace

render::Season MapViewer::wanted_season() const {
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

namespace {

/// The next page goes to the GPU, and its pixels go.
annokit::core::Status upload_page(ZoomGraphics& level, bool& done) {
    auto status = level.renderer->upload_step(level.graphics.atlas, done);
    level.graphics.atlas.drop_pixels(level.renderer->uploaded_pages());
    return status;
}

}  // namespace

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

void MapViewer::quit() {
    const bool changed =
        (m_editor && m_editor->document.modified()) || (m_test_play && m_test_play->editor.document.modified());
    if (changed && m_hud && !m_hud->asking()) {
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

int MapViewer::run() {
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
        while (SDL_PollEvent(&event)) {
            if (m_gamepad.handle(event, *m_input, m_window->sdl_window())) {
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
        m_gamepad.frame(delta, *m_input, m_window->sdl_window());
        m_input->set_click_roads(click_roads_on(m_app_settings.display, m_gamepad.controller()));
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

namespace {

/// Writes a packed savegame; a failed write (a full disk) never leaves half a file in place of
/// the last good one. Touches nothing but the file: any thread may call it.
annokit::core::Status write_save_file(const std::filesystem::path& target, std::span<const std::uint8_t> bytes) {
    if (target.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(target.parent_path(), ec);
    }
    return annokit::core::write_file_atomic(target, bytes);
}

/// Whether a job started with std::async is done.
[[nodiscard]] bool is_ready(const std::future<annokit::core::Status>& job) {
    return job.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

/// What such a job returns; an exception in it (no memory) is an error as well.
[[nodiscard]] annokit::core::Status result_of(std::future<annokit::core::Status>& job) {
    try {
        return job.get();
    } catch (const std::exception& e) {
        return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                         std::string("the file could not be written: ") + e.what());
    }
}

}  // namespace

void MapViewer::autosave_if_due() {
    finish_save(false);
    if (m_save_job) {
        return;  // the last one is still on its way to the disk: the next waits for it
    }
    // Not the world behind the menus, nor a multiplayer game that stands. Every computer of a
    // multiplayer game keeps its own copy (the same game, as on "Ende"): whoever hosts the next
    // one can go on from it.
    const bool playing = m_hud && !m_hud->menu_active() && !m_pending_load &&
                         !(m_session && (m_session->ended() || m_session->waiting()));
    if (!playing || (m_test_play && m_test_play->running) ||
        !m_autosave.due(m_state->simulation.game_time_ms(), m_app_settings.display.autosave_minutes)) {
        return;
    }
    const auto started = std::chrono::steady_clock::now();
    const auto since = [started] {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    };
    const auto in_frame = std::make_shared<double>(0.0);
    const auto status = start_save(
        slot_file(save_folder(), kLastGameSlot),
        [this, since, in_frame, humans = human_players(),
         minutes = m_app_settings.display.autosave_minutes](const annokit::core::Status& written) {
            if (!written) {
                std::fprintf(stderr, "autosave: %s\n", written.error().message.c_str());
                return;
            }
            remember_slot(kLastGameSlot, std::string(kLastGameName), humans);
            std::fprintf(stderr,
                         "autosave: kept as %s after %d minutes of game time (%.1f ms in the frame, %.0f ms in all)\n",
                         kLastGameName.data(), minutes, *in_frame, since());
        });
    *in_frame = since();
    if (!status) {
        std::fprintf(stderr, "autosave: %s\n", status.error().message.c_str());
    }
}

annokit::core::Status MapViewer::start_save(const std::filesystem::path& path,
                                            std::function<void(const annokit::core::Status&)> done) {
    finish_save();  // one at a time, in order
    const auto target = prepare_save(path);
    if (!target) {
        return target.error();
    }
    try {
        // In the frame only what has to see the game as it is now: its sections, unpacked. Packing
        // and writing the file read nothing of the game and run on a thread of their own.
        auto sections = sim::encode_game(m_state->world, m_buildings, &m_state->simulation);
        if (!sections) {
            return sections.error();
        }
        m_save_job = SaveJob{
            std::async(std::launch::async,
                       [file = *target, bytes = std::move(sections).value()]() -> annokit::core::Status {
                           auto packed = sim::pack_game(bytes, sim::SaveOptions{.compress = true, .fast = true});
                           if (!packed) {
                               return packed.error();
                           }
                           return write_save_file(file, *packed);
                       }),
            std::move(done)};
    } catch (const std::exception& e) {  // no memory or no thread: the game goes on without this save
        return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                         std::string("the savegame could not be written: ") + e.what());
    }
    return annokit::core::Ok{};
}

void MapViewer::finish_save(bool wait) {
    if (!m_save_job || (!wait && !is_ready(m_save_job->written))) {
        return;
    }
    SaveJob job = std::move(*m_save_job);
    m_save_job.reset();
    job.done(result_of(job.written));
}

std::string MapViewer::tile_status() const {
    if (!m_hud || m_hud->texts() == nullptr ||
        !m_hud->game_view().contains(static_cast<std::int32_t>(m_input->mouse_x()),
                                     static_cast<std::int32_t>(m_input->mouse_y()))) {
        return {};
    }
    // A unit drawn over the tile takes the line, as it would take the click.
    if (const auto unit = m_input->unit_at_mouse()) {
        return app::unit_status(m_state->world, *unit, m_figures, *m_hud->texts());
    }
    const auto spot = m_input->spot_at_mouse();
    if (!spot) {
        return {};
    }
    // In the fog of war what the player last saw there.
    const sim::WorldIsland& island = m_state->world.islands()[spot->island];
    const auto x = static_cast<std::uint32_t>(spot->x);
    const auto y = static_cast<std::uint32_t>(spot->y);
    const sim::Vision& vision = m_state->simulation.vision();
    return app::tile_status(island, spot->x, spot->y, m_local_player, m_buildings, *m_hud->texts(),
                            m_state->world.balance().climates,
                            vision.remembered(m_state->world, m_local_player, spot->island, x, y));
}

sim::Catchment MapViewer::world_catchment(std::uint16_t island, sim::Catchment area) const {
    const sim::WorldIsland& i = m_state->world.islands()[island];  // island tiles -> world tiles
    area.centre.x += static_cast<std::int32_t>(i.x);
    area.centre.y += static_cast<std::int32_t>(i.y);
    return area;
}

std::optional<render::TileLighting> MapViewer::building_lighting(const Selection& clicked) const {
    // A second click on the same building lights all of its type on the island (Open1602's own).
    const bool same_type = clicked.again > 0;
    CircleCache& cache = m_circle_cache;
    if (!cache.valid || !cache.clicked.same_object(clicked) || cache.clicked.serial != clicked.serial ||
        cache.same_type != same_type || cache.construction != m_construction_serial) {
        cache.clicked = clicked;
        cache.same_type = same_type;
        cache.construction = m_construction_serial;
        cache.circles = catchment_circles(m_state->world, m_buildings, m_local_player, clicked.island, clicked.x,
                                          clicked.y, same_type);
        cache.valid = true;
    }
    if (!cache.circles || cache.circles->origins.empty()) {
        return std::nullopt;
    }
    const CatchmentCircles& c = *cache.circles;
    // A further Kontor alone (Rules::more_kontors) has no circle: only its harbour stays lit.
    render::TileLighting l = c.circles.empty()
                                 ? render::TileLighting::harbours_only(c.owner)
                                 : render::TileLighting::circle(c.owner, world_catchment(clicked.island, c.circles[0]));
    for (std::size_t i = 1; i < c.circles.size(); ++i) {
        l.add_circle(world_catchment(clicked.island, c.circles[i]));
    }
    if (sim::catchment_covers_water(*c.type)) {
        l.water();  // where a fisher's boat fishes, or a tower shoots at ships
    }
    // A Kontor and a shipyard: also the water their ships come from, as in the original.
    if (c.type->prod_kind == sim::prod::kKontor || c.type->prod_kind == sim::prod::kShipyard) {
        for (const sim::TilePos& o : c.origins) {
            l.harbour(m_state->world, m_buildings, clicked.island, static_cast<std::uint32_t>(o.x),
                      static_cast<std::uint32_t>(o.y));
        }
    }
    return l;
}

render::TileLighting MapViewer::tile_lighting() const {
    if (m_editor) {
        render::TileLighting l = editor_lighting().value_or(render::TileLighting{});
        if (!m_app_settings.display.classic_graphics && l.active()) {
            l.foreign_borders();
        }
        return l;
    }
    const Selection* clicked =
        m_hud && m_hud->selection().kind == Selection::Kind::Building ? &m_hud->selection() : nullptr;
    const bool building = m_tool.places() || (m_hud && m_hud->mode() == Hud::kModeBuild);
    if (building) {
        // A building clicked before opening the build menu stays selected, and its circle stays
        // lit whatever is placed: the fields of a farm, another sheep farm beside its pasture,
        // houses around a chapel. Otherwise all the player's land.
        std::optional<render::TileLighting> lit;
        if (clicked != nullptr) {
            lit = building_lighting(*clicked);
        }
        render::TileLighting l = lit ? std::move(*lit) : render::TileLighting::territory(m_local_player);
        // Other players' land with a dotted border, as in the History Edition (the original only dims it).
        if (!m_app_settings.display.classic_graphics) {
            l.foreign_borders();
        }
        // A building with a catchment being placed or moved: the border of its circle at the mouse
        // (none for a further Kontor, which holds no land).
        const assets::BuildingType* b = m_tool.mode() == BuildTool::Mode::Build ? m_tool.selected() : nullptr;
        auto spot = m_input->spot_at_mouse();
        std::optional<sim::TilePos> moved_from;
        if (const auto order = spot ? m_tool.move_order(m_local_player, *spot) : std::nullopt) {
            b = m_tool.move_hand()->type;
            spot = BuildTool::Spot{order->island, order->x, order->y};  // the mouse holds it by its middle
            moved_from = order->from;
        }
        if (b != nullptr && spot && shows_catchment(*b) &&
            !planned_further_kontor(m_state->world, m_buildings, spot->island, *b, sim::TilePos{spot->x, spot->y})) {
            l.outline(world_catchment(spot->island,
                                      sim::catchment_of(*b, m_tool.rotation(), sim::TilePos{spot->x, spot->y})));
            // What the player's public buildings of its type already reach on the island.
            CoverageCache& cache = m_coverage_cache;
            if (cache.type != b || cache.island != spot->island || cache.player != m_local_player ||
                cache.moved_from != moved_from || cache.construction != m_construction_serial) {
                cache = CoverageCache{
                    b,
                    spot->island,
                    m_local_player,
                    moved_from,
                    m_construction_serial,
                    public_coverage(m_state->world, m_buildings, m_local_player, spot->island, *b, moved_from)};
            }
            for (const sim::Catchment& area : cache.areas) {
                l.cover(world_catchment(spot->island, area));
            }
        }
        return l;
    }
    if (clicked != nullptr && m_hud->mode() == Hud::kModeInfo) {
        if (auto l = building_lighting(*clicked)) {
            return *l;
        }
        // Another owner's Kontor with a trade treaty, a native village's too: the water where the
        // player's ships trade with it, as in the original.
        if (const std::vector<sim::TilePos> kontors = foreign_trade_kontors(m_state->world, m_buildings, m_local_player,
                                                                            clicked->island, clicked->x, clicked->y);
            !kontors.empty()) {
            render::TileLighting l = render::TileLighting::harbours_only(m_local_player);
            for (const sim::TilePos& k : kontors) {
                l.harbour(m_state->world, m_buildings, clicked->island, static_cast<std::uint32_t>(k.x),
                          static_cast<std::uint32_t>(k.y));
            }
            return l;
        }
    }
    return {};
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

render::WorldLayers MapViewer::world_layers(const ZoomGraphics& graphics) const {
    render::WorldLayers layers;
    const render::SpriteAtlas& atlas = graphics.graphics.atlas;
    layers.extent = render::SpriteExtent{atlas.max_sprite_width(), atlas.max_sprite_height()};
    layers.figures = &m_figures;
    layers.atlas = &atlas;
    layers.ship_base = graphics.graphics.sheet_base(assets::FigureSheet::Ship).value_or(0);
    layers.ship_trail = &m_ship_trail;
    layers.sheet_base = graphics.graphics.base;
    // The deer walk as figures of the simulation (m_walkers).
    layers.land_figures = {&m_soldiers.instances(), &m_walkers.instances(), &m_carts.instances(), &m_ambient.walkers()};
    layers.unit_tint = &graphics.graphics.unit_tint;
    layers.package_unit_tint = &graphics.graphics.package_unit_tint;
    layers.template_tint = &graphics.graphics.template_tint;
    layers.banners = &m_banners;
    layers.banner_flags = &graphics.graphics.banner_flags;
    layers.package_flags = &graphics.graphics.package_flags;
    layers.owner_tint = m_show_owners;
    layers.building_figures = &m_building_figures;
    layers.local_player = m_local_player;
    layers.production_phases = &m_production_phases;
    layers.ship_smoke = &m_combat.ship_smoke();
    layers.dither = graphics.graphics.dither.sheets.empty() ? nullptr : &graphics.graphics.dither;
    layers.south = graphics.graphics.south;
    layers.docked_mouths = &graphics.graphics.docked_mouths;
    layers.flowers = &graphics.graphics.flowers;
    layers.season_progress = season_shown_progress(graphics.graphics.season);
    return layers;
}

std::optional<render::FigureSprites> MapViewer::unit_sprites(const ui::UnitRef& ref) const {
    const auto& graphics = m_graphics[static_cast<std::size_t>(m_camera.view().zoom)];
    if (!graphics) {
        return std::nullopt;
    }
    const render::WorldLayers layers = world_layers(*graphics);
    render::FigureSprites out;
    const sim::Ship* cart = ref.kind == ui::UnitRef::Kind::Ship ? m_state->world.ship(ref.id) : nullptr;
    if (ref.kind == ui::UnitRef::Kind::Ship && (cart == nullptr || !cart->cart())) {
        const sim::Ship* ship = m_state->world.ship(ref.id);
        render::ShipSprites s;
        if (ship == nullptr ||
            !render::ship_sprites(*ship, m_state->world, m_camera.view(), layers, m_clock.figure_ms(), s)) {
            return std::nullopt;
        }
        out.row = s.row;
        out.depth = s.depth;
        out.parts[out.count++] = s.hull;
        if (s.has_flag) {
            out.parts[out.count++] = s.flag;
        }
        return out;
    }
    const render::FigureInstance* figure = cart != nullptr ? m_carts.find(ref.id) : m_soldiers.find(ref.id);
    if (figure == nullptr || !render::land_figure_sprites(*figure, m_state->world, m_camera.view(), layers, out)) {
        return std::nullopt;
    }
    // The shadow is not part of the unit.
    std::uint8_t kept = 0;
    for (std::uint8_t i = 0; i < out.count; ++i) {
        if (out.parts[i].mode != render::DrawCommand::Mode::Shadow) {
            out.parts[kept++] = out.parts[i];
        }
    }
    out.count = kept;
    return out.count > 0 ? std::optional<render::FigureSprites>(out) : std::nullopt;
}

void MapViewer::tiles_at_pixel(std::int32_t px, std::int32_t py, std::vector<render::TileHit>& out) const {
    out.clear();
    const auto& graphics = m_graphics[static_cast<std::size_t>(m_camera.view().zoom)];
    if (!graphics) {
        return;
    }
    render::tiles_at_pixel(m_state->world, m_buildings, m_clock, m_camera.view(), world_layers(*graphics),
                           graphics->hit_mask, px, py, out);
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

void MapViewer::render() {
    if (nothing_shown()) {
        SDL_Delay(16);  // the game goes on, and no present() waits for the screen
        return;
    }
    SDL_Renderer* r = m_window->sdl_renderer();
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);
    // The rain is heard only over a running game's map: not behind the menus (the main menu after
    // leaving a game), not in the editor, not with the precipitation off. A thunder still due stays
    // with the game it belongs to.
    const bool in_menu = m_hud && m_hud->menu_active();
    const bool map_weather = !in_menu && !m_editor && m_app_settings.display.precipitation && m_state;
    if (m_sound) {
        m_sound->set_rain(render::rain_heard(m_rain_shown, map_weather, m_state && m_state->simulation.paused()));
    }
    if (!map_weather) {
        m_thunder_due.reset();
    }
    if (in_menu) {
        m_hud->draw_menu();
        if (m_video->in_frame()) {
            m_video->draw_in(m_hud->menu_video_rect());
        }
        present();
        return;
    }

    auto& graphics = m_graphics[static_cast<std::size_t>(m_camera.view().zoom)];
    if (graphics) {
        // The camera moves while the game is paused too. Before the build preview changes the map.
        if (const render::TileBox drawn = drawn_tiles(); drawn != m_drawn_tiles) {
            m_drawn_tiles = drawn;
            m_walkers.show(m_state->world, m_buildings, m_drawn_tiles);
        }
        render::WorldLayers layers = world_layers(*graphics);
        collect_effects();
        layers.effects = &m_effects;
        // The building the tool would place, drawn into the map for this frame only. The guard puts
        // back every cell whole (random bits included) even if drawing throws, so that the world and
        // with it the savegame never depend on where the mouse was (ADR 0004).
        struct Saved {
            std::uint16_t island;
            std::uint32_t x;
            std::uint32_t y;
            sim::MapCell cell;
        };
        struct PreviewGuard {
            sim::World& world;
            std::vector<Saved> cells;
            explicit PreviewGuard(sim::World& w) : world(w) {}
            PreviewGuard(const PreviewGuard&) = delete;
            PreviewGuard& operator=(const PreviewGuard&) = delete;
            ~PreviewGuard() { restore(); }
            void restore() noexcept {
                for (auto it = cells.rbegin(); it != cells.rend(); ++it) {
                    world.island(it->island).map.set_top_cell(it->x, it->y, it->cell);
                }
                cells.clear();
            }
        };
        PreviewGuard preview{m_state->world};
        std::vector<Saved>& saved = preview.cells;
        m_tool_status.clear();
        m_tool_short_of_wood = false;
        m_pending_bill.reset();
        m_pending_city.reset();
        m_tile_marks.clear();
        layers.tile_marks = &m_tile_marks;
        m_sprite_tints.colour = kBlueprintTint;
        m_sprite_tints.tiles.clear();
        layers.sprite_tints = &m_sprite_tints;
        m_sprite_checker.colour = render::kDragHatch;
        m_sprite_checker.tiles.clear();
        layers.sprite_checker = &m_sprite_checker;
        m_ghost_cells.colour = render::kDragHatch;
        m_ghost_cells.cells.clear();
        layers.ghost_cells = &m_ghost_cells;
        // A tile of an island whose building is being placed: checkered yellow, as in the original.
        const auto checker = [&](std::uint16_t island, std::uint32_t x, std::uint32_t y) {
            const sim::WorldIsland& isl = m_state->world.islands()[island];
            m_sprite_checker.tiles.emplace_back(isl.x + x, isl.y + y);
        };
        // A tile of an island whose building is drawn as a blueprint: translucent, on blue ground.
        const auto tint = [&](std::uint16_t island, std::uint32_t x, std::uint32_t y) {
            const sim::WorldIsland& isl = m_state->world.islands()[island];
            m_sprite_tints.tiles.emplace_back(isl.x + x, isl.y + y);
            render::TileMark mark{island, static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y), kBlueprintMark};
            mark.on_top = true;
            m_tile_marks.push_back(mark);
        };
        // First, so that the build preview's marks lie over it.
        add_fertility_marks();
        m_lighting = tile_lighting();
        layers.lighting = &m_lighting;
        m_veil.follow(&m_state->simulation.vision(), m_local_player);
        m_veil.update(m_state->world, m_clock.elapsed_ms());
        layers.veil = &m_veil;
        if (m_tool.places()) {
            if (const auto spot = m_input->spot_at_mouse()) {
                if (const auto order = m_tool.build_order(m_state->world, m_local_player, *spot)) {
                    // Blueprints are placed as the buildings would be, without paying.
                    const bool blueprint = m_tool.blueprint() && !order->ship;
                    const sim::BuildPlan plan = [&] {
                        const SeenGround seen(m_state->world, m_state->simulation.vision(), m_local_player, *order);
                        return blueprint ? sim::plan_blueprints(m_state->world, m_buildings, *order)
                                         : sim::plan_build(m_state->world, m_buildings, *order);
                    }();
                    m_pending_bill = plan.shown;
                    if (plan.city != sim::MapCell::kNoCity) {
                        m_pending_city.emplace(order->island, plan.city);
                    }
                    sim::IslandMap& map = m_state->world.island(order->island).map;
                    // A field or forest being dragged (History Edition): of a field, the tiles it can
                    // take hatched on the ground, with no crops or trees on them; of a forest, its
                    // saplings checkered where they can go. Tiles it cannot take show nothing.
                    const bool hatched = m_tool.hatched_drag();
                    std::vector<std::pair<std::int32_t, std::int32_t>> fitted;  // road and wall tiles
                    // A tile of the item that carries trees or a crop shows bare meadow, as once
                    // cleared (put back after drawing like the rest).
                    const assets::BuildingType* meadow = m_buildings.by_id(assets::id::kMeadow);
                    const assets::BuildingType* pier = m_buildings.by_id(assets::id::kPier);
                    const auto clear_plants = [&](const sim::BuildOrder& o, const sim::PlannedBuild& item) {
                        if (meadow == nullptr) {
                            return;
                        }
                        std::uint32_t w = 1;
                        std::uint32_t h = 1;
                        sim::rotated_size(*item.type, item.rotation, w, h);
                        for (std::uint32_t j = 0; j < h; ++j) {
                            for (std::uint32_t i = 0; i < w; ++i) {
                                const std::int32_t tx = item.x + static_cast<std::int32_t>(i);
                                const std::int32_t ty = item.y + static_cast<std::int32_t>(j);
                                if (!map.contains(tx, ty)) {
                                    continue;
                                }
                                const auto ux = static_cast<std::uint32_t>(tx);
                                const auto uy = static_cast<std::uint32_t>(ty);
                                const sim::MapCell cell = map.top(ux, uy);
                                const assets::BuildingType* on =
                                    cell.empty() ? nullptr : m_buildings.by_sprite(cell.sprite);
                                if (on == nullptr || on->kind != sim::kind::kForest) {
                                    continue;
                                }
                                saved.push_back(Saved{o.island, ux, uy, cell});
                                (void)map.build(*meadow, tx, ty, 0, 0, cell.owner, cell.city);
                            }
                        }
                    };
                    const bool multi = m_tool.multi_drag();
                    const bool blink_off = (annokit::platform::ticks_ms() / kShortOfMeansBlinkMs) % 2 == 1;
                    for (const sim::PlannedBuild& item : plan.items) {
                        // What only lacks gold or goods blinks, on unmarked ground; anything else that
                        // cannot be built only shows its ground, marked (it might stand over a building
                        // or the sea).
                        const bool short_of_means =
                            item.refusal == sim::BuildRefusal::Money || item.refusal == sim::BuildRefusal::Tools ||
                            item.refusal == sim::BuildRefusal::Wood || item.refusal == sim::BuildRefusal::Bricks ||
                            item.refusal == sim::BuildRefusal::Cannons;
                        // Houses and piers dragged out: what does not fit there is left out, not
                        // shown (History Edition), and the gaps say nothing in the status line.
                        if (multi && !item.ok() && !short_of_means) {
                            continue;
                        }
                        if (!item.ok() && m_tool_status.empty()) {
                            m_tool_status = refusal_text(item.refusal);
                            // Where only Open1602's fix refuses, the text names the original setting
                            // that allows it (S-008 at the edge of the own land, S-003 on poor ground).
                            const sim::OriginalBugs& bugs = m_state->world.original_bugs();
                            if (item.refusal == sim::BuildRefusal::Infertile && !bugs.infertile_fields) {
                                m_tool_status = ui::tr("build.refusal.infertile.original");
                            } else if (item.refusal == sim::BuildRefusal::Territory && !bugs.building_radius &&
                                       item.type != nullptr && touches_own_land(map, item, m_local_player)) {
                                m_tool_status = ui::tr("build.refusal.territory.original");
                            }
                        }
                        m_tool_short_of_wood |= item.refusal == sim::BuildRefusal::Wood;
                        if (hatched && (item.type == nullptr || (!item.ok() && !short_of_means))) {
                            continue;
                        }
                        if (hatched && item.type->kind != sim::kind::kForest) {
                            // The trees and crops a dragged field would replace give way, so that only
                            // the hatched ground shows where it goes.
                            clear_plants(*order, item);
                            if (map.contains(item.x, item.y)) {
                                render::TileMark mark{order->island, static_cast<std::uint16_t>(item.x),
                                                      static_cast<std::uint16_t>(item.y), render::kDragHatch};
                                mark.hatched = true;
                                m_tile_marks.push_back(mark);
                            }
                            continue;
                        }
                        if (item.type == nullptr) {
                            continue;
                        }
                        // Ground that cannot be built on is checkered yellow, as in the original and the
                        // History Edition, on the ground: a building standing there covers it. A
                        // building that can go there is shown with every second pixel of its picture
                        // yellow, roof included, as the original shows it (blueprints have their own
                        // colour); one short of means only while it shows.
                        std::uint32_t w = 1;
                        std::uint32_t h = 1;
                        sim::rotated_size(*item.type, item.rotation, w, h);
                        bool inside = true;
                        for (std::uint32_t j = 0; j < h; ++j) {
                            for (std::uint32_t i = 0; i < w; ++i) {
                                const std::int32_t tx = item.x + static_cast<std::int32_t>(i);
                                const std::int32_t ty = item.y + static_cast<std::int32_t>(j);
                                if (!map.contains(tx, ty)) {
                                    inside = false;
                                    continue;
                                }
                                if (!item.ok() && !short_of_means) {
                                    render::TileMark mark{order->island, static_cast<std::uint16_t>(tx),
                                                          static_cast<std::uint16_t>(ty), render::kDragHatch};
                                    mark.hatched = true;
                                    m_tile_marks.push_back(mark);
                                }
                            }
                        }
                        if (!inside || (!item.ok() && (!short_of_means || blink_off))) {
                            continue;
                        }
                        for (std::uint32_t j = 0; j < h; ++j) {
                            for (std::uint32_t i = 0; i < w; ++i) {
                                const auto tx = static_cast<std::uint32_t>(item.x) + i;
                                const auto ty = static_cast<std::uint32_t>(item.y) + j;
                                saved.push_back(Saved{order->island, tx, ty, map.top(tx, ty)});
                                if (blueprint) {
                                    tint(order->island, tx, ty);  // what becomes a blueprint, in its colour
                                } else {
                                    checker(order->island, tx, ty);
                                }
                            }
                        }
                        const sim::MapCell& at =
                            map.top(static_cast<std::uint32_t>(item.x), static_cast<std::uint32_t>(item.y));
                        // A field is shown grown, a seedling would hardly be seen; a forest as the
                        // saplings it plants, as in the History Edition.
                        const assets::BuildingType* shown = item.type;
                        if (const assets::BuildingType* ripe = sim::ripe_record(m_buildings, *item.type);
                            ripe != nullptr && item.type->kind != sim::kind::kForest) {
                            shown = ripe;
                        }
                        // A new Kontor shows the piers it lays with it, before it covers the tiles.
                        const std::vector<sim::TilePos> piers =
                            sim::kontor_pier_tiles(m_state->world, m_buildings, order->island, *item.type, item.x,
                                                   item.y, item.rotation, at.city);
                        (void)map.build(*shown, item.x, item.y, item.rotation, 0, at.owner, at.city);
                        if (pier != nullptr) {
                            for (const sim::TilePos& t : piers) {
                                const auto ux = static_cast<std::uint32_t>(t.x);
                                const auto uy = static_cast<std::uint32_t>(t.y);
                                const sim::MapCell cell = map.top(ux, uy);
                                saved.push_back(Saved{order->island, ux, uy, cell});
                                if (blueprint) {
                                    tint(order->island, ux, uy);
                                } else {
                                    checker(order->island, ux, uy);
                                }
                                (void)map.build(*pier, t.x, t.y, item.rotation, 0, cell.owner, cell.city);
                            }
                        }
                        if (shown->kreuz_base > 0) {
                            fitted.push_back({item.x, item.y});
                        }
                    }
                    // Roads and walls fit their neighbours as they will once built, and the
                    // neighbours them (both put back after drawing like the rest).
                    for (const auto& [fx, fy] : fitted) {
                        sim::fit_connection(m_state->world, m_buildings, order->island, fx, fy);
                    }
                    for (const auto& [fx, fy] : fitted) {
                        for (const auto& [dx, dy] :
                             {std::pair{0, -1}, std::pair{1, 0}, std::pair{0, 1}, std::pair{-1, 0}}) {
                            const std::int32_t nx = fx + dx;
                            const std::int32_t ny = fy + dy;
                            if (map.contains(nx, ny)) {
                                const auto ux = static_cast<std::uint32_t>(nx);
                                const auto uy = static_cast<std::uint32_t>(ny);
                                saved.push_back(Saved{order->island, ux, uy, map.top(ux, uy)});
                                sim::fit_connection(m_state->world, m_buildings, order->island, nx, ny);
                            }
                        }
                    }
                    if (blueprint) {
                        // How much becomes a blueprint, and what it will cost once built; or why
                        // not, for one building.
                        const auto planned =
                            std::ranges::count_if(plan.items, [](const sim::PlannedBuild& item) { return item.ok(); });
                        if (planned != 0 || order->items.size() > 1) {
                            sim::BuildBill later;
                            for (const sim::PlannedBuild& item : plan.items) {
                                if (item.ok() && item.type != nullptr) {
                                    later.add(item.type->build_cost);
                                }
                            }
                            m_tool_status = ui::tr("build.blueprint.cost",
                                                   {std::to_string(planned), std::to_string(order->items.size()),
                                                    std::to_string(later.money)});
                        }
                    } else if (const auto unpaid = static_cast<std::size_t>(std::ranges::count_if(
                                   plan.items,
                                   [](const sim::PlannedBuild& item) { return sim::short_of_means(item.refusal); }));
                               m_tool.mode() == BuildTool::Mode::Copy || (order->unpaid_as_blueprints && unpaid > 0)) {
                        // A copied piece rarely fits whole: how much of it would be built, its price
                        // and, where the means run out, how much becomes blueprints and what is missing.
                        m_tool_status =
                            ui::tr("build.copy.cost", {std::to_string(plan.placed), std::to_string(order->items.size()),
                                                       std::to_string(plan.bill.money)});
                        if (unpaid > 0) {
                            m_tool_status += ", " + ui::tr("build.copy.planned", {std::to_string(unpaid)});
                        }
                        for (const sim::PlannedBuild& item : plan.items) {
                            if (sim::short_of_means(item.refusal)) {
                                m_tool_status += " - " + refusal_text(item.refusal);
                                break;
                            }
                        }
                    } else if (m_tool_status.empty()) {
                        m_tool_status = ui::tr("build.cost", {std::to_string(plan.bill.money)});
                    }
                }
            }
        }
        if (const auto pad = m_input->pad_hover(); const auto& hover = pad.building) {
            // What the controller's A would select: the building's tiles tinted yellow, an enemy's that X attacks red.
            const sim::IslandMap& map = m_state->world.islands()[hover->island].map;
            const sim::MapCell& top =
                map.top(static_cast<std::uint32_t>(hover->x), static_cast<std::uint32_t>(hover->y));
            std::uint32_t w = 1;
            std::uint32_t h = 1;
            if (const assets::BuildingType* type = m_buildings.by_sprite(top.sprite)) {
                sim::rotated_size(*type, top.rotation, w, h);
            }
            for (std::uint32_t i = 0; i < w * h; ++i) {
                render::TileMark mark{hover->island,
                                      static_cast<std::uint16_t>(hover->x + static_cast<std::int32_t>(i % w)),
                                      static_cast<std::uint16_t>(hover->y + static_cast<std::int32_t>(i / w)),
                                      pad.enemy ? kPadEnemyMark : kPadHoverMark};
                mark.on_top = true;
                m_tile_marks.push_back(mark);
            }
        }
        if (m_tool.copy_selecting()) {
            // The copy tool's drag: what would go into the hand is tinted, over the buildings.
            if (const auto spot = m_input->spot_at_mouse()) {
                for (const sim::TilePos& t : m_tool.copy_preview(m_state->world, m_local_player, *spot)) {
                    render::TileMark mark{spot->island, static_cast<std::uint16_t>(t.x),
                                          static_cast<std::uint16_t>(t.y), kCopyMark};
                    mark.on_top = true;
                    m_tile_marks.push_back(mark);
                }
                if (m_tool_status.empty()) {
                    m_tool_status = ui::tr("build.copy.select");
                }
            }
        }
        if (m_tool.mode() == BuildTool::Mode::Pipette) {
            if (const auto spot = m_input->spot_at_mouse()) {
                preview_pipette(*spot);
            }
        }
        if (m_tool.mode() == BuildTool::Mode::Move) {
            if (const auto spot = m_input->spot_at_mouse()) {
                preview_move(*spot, [&](std::uint16_t island, std::uint32_t x, std::uint32_t y) {
                    saved.push_back(Saved{island, x, y, m_state->world.island(island).map.top(x, y)});
                });
            }
        }
        if (m_editor) {
            editor_object_ghost([&](std::uint16_t island, std::uint32_t x, std::uint32_t y) {
                saved.push_back(Saved{island, x, y, m_state->world.island(island).map.top(x, y)});
                checker(island, x, y);
            });
        }
        // The demolish order under the mouse, taken before its preview changes what the mouse points at.
        std::optional<sim::DemolishOrder> demolish;
        if (m_tool.mode() == BuildTool::Mode::Demolish) {
            if (const auto spot = m_input->spot_at_mouse()) {
                demolish = m_tool.demolish_order(m_local_player, *spot);
            }
        }
        if (demolish) {
            // As in the original, what the click or drag would really remove is already gone from
            // the picture before letting go: its ground shows, under its outline in the yellow
            // checkerboard, at its own depth, so that what stays standing in front covers it.
            const sim::WorldIsland& isl = m_state->world.islands()[demolish->island];
            sim::show_demolished(m_state->world, m_buildings, *demolish, [&](std::uint32_t x, std::uint32_t y) {
                const sim::MapCell cell = isl.map.top(x, y);
                saved.push_back(Saved{demolish->island, x, y, cell});
                m_ghost_cells.cells.push_back({{isl.x + x, isl.y + y}, cell});
            });
        }
        // The local player's blueprints (only theirs, as later Anno games show them): drawn into
        // the map like the preview, tinted blue, where the preview does not stand. Put back with it.
        if (!m_state->world.blueprints().empty()) {
            std::vector<std::pair<std::uint16_t, sim::TilePos>> taken;
            taken.reserve(saved.size());
            for (const Saved& c : saved) {
                taken.emplace_back(c.island,
                                   sim::TilePos{static_cast<std::int32_t>(c.x), static_cast<std::int32_t>(c.y)});
            }
            std::sort(taken.begin(), taken.end(), [](const auto& a, const auto& b) {
                return std::tie(a.first, a.second.x, a.second.y) < std::tie(b.first, b.second.x, b.second.y);
            });
            const auto is_taken = [&](std::uint16_t island, std::int32_t x, std::int32_t y) {
                return std::binary_search(taken.begin(), taken.end(), std::pair{island, sim::TilePos{x, y}},
                                          [](const auto& a, const auto& b) {
                                              return std::tie(a.first, a.second.x, a.second.y) <
                                                     std::tie(b.first, b.second.x, b.second.y);
                                          });
            };
            // The demolish tool's drag also takes the blueprints in it: hatched like the buildings.
            std::vector<std::pair<std::uint16_t, sim::TilePos>> fitted;
            const render::TileBox drawn = drawn_tiles();  // none beside the view: a large plan costs only what shows
            for (const sim::Blueprint& b : m_state->world.blueprints()) {
                const assets::BuildingType* type = m_buildings.by_id(b.building);
                if (b.player != m_local_player || type == nullptr || b.island >= m_state->world.islands().size()) {
                    continue;
                }
                if (const sim::WorldIsland& isl = m_state->world.islands()[b.island];
                    !drawn.contains(static_cast<double>(isl.x) + b.x, static_cast<double>(isl.y) + b.y)) {
                    continue;
                }
                sim::IslandMap& map = m_state->world.island(b.island).map;
                std::uint32_t w = 1;
                std::uint32_t h = 1;
                sim::rotated_size(*type, b.rotation, w, h);
                bool free = map.contains(b.x, b.y) && map.contains(b.x + static_cast<std::int32_t>(w) - 1,
                                                                   b.y + static_cast<std::int32_t>(h) - 1);
                const bool doomed =
                    demolish && demolish->island == b.island && b.x <= std::max(demolish->from.x, demolish->to.x) &&
                    b.y <= std::max(demolish->from.y, demolish->to.y) &&
                    b.x + static_cast<std::int32_t>(w) - 1 >= std::min(demolish->from.x, demolish->to.x) &&
                    b.y + static_cast<std::int32_t>(h) - 1 >= std::min(demolish->from.y, demolish->to.y);
                bool covered = false;  // what the tool would place lies over it: it gives way
                for (std::uint32_t j = 0; free && j < h; ++j) {
                    for (std::uint32_t i = 0; free && i < w; ++i) {
                        covered =
                            is_taken(b.island, b.x + static_cast<std::int32_t>(i), b.y + static_cast<std::int32_t>(j));
                        free = !covered;
                    }
                }
                if (covered) {
                    // Its whole ground hatched, as what the demolish tool takes.
                    for (std::uint32_t j = 0; j < h; ++j) {
                        for (std::uint32_t i = 0; i < w; ++i) {
                            render::TileMark mark{
                                b.island, static_cast<std::uint16_t>(b.x + static_cast<std::int32_t>(i)),
                                static_cast<std::uint16_t>(b.y + static_cast<std::int32_t>(j)), render::kDragHatch};
                            mark.hatched = true;
                            mark.on_top = true;
                            m_tile_marks.push_back(mark);
                        }
                    }
                }
                if (!free) {
                    continue;
                }
                for (std::uint32_t j = 0; j < h; ++j) {
                    for (std::uint32_t i = 0; i < w; ++i) {
                        const auto tx = static_cast<std::uint32_t>(b.x) + i;
                        const auto ty = static_cast<std::uint32_t>(b.y) + j;
                        saved.push_back(Saved{b.island, tx, ty, map.top(tx, ty)});
                        tint(b.island, tx, ty);
                        if (doomed) {
                            render::TileMark mark{b.island, static_cast<std::uint16_t>(tx),
                                                  static_cast<std::uint16_t>(ty), render::kDragHatch};
                            mark.hatched = true;
                            mark.on_top = true;
                            m_tile_marks.push_back(mark);
                        }
                    }
                }
                const sim::MapCell& at = map.top(static_cast<std::uint32_t>(b.x), static_cast<std::uint32_t>(b.y));
                const assets::BuildingType* shown = type;
                if (const assets::BuildingType* ripe = sim::ripe_record(m_buildings, *type)) {
                    shown = ripe;  // a field or tree grown, as the preview shows it
                }
                (void)map.build(*shown, b.x, b.y, b.rotation, b.anim_phase, at.owner, at.city);
                if (shown->kreuz_base > 0) {
                    fitted.emplace_back(b.island, sim::TilePos{b.x, b.y});
                }
            }
            // Roads and walls of blueprints join each other; the real ones beside them stay as they are.
            for (const auto& [island, t] : fitted) {
                sim::fit_connection(m_state->world, m_buildings, island, t.x, t.y);
            }
        }
        // The editor's brush: the piece it would lay under the mouse, drawn for this frame only as
        // the build tool's; the guard takes it back even if drawing throws.
        std::optional<editor::TerrainStroke> terrain_preview;
        struct TerrainPreviewGuard {
            std::optional<editor::TerrainStroke>& stroke;
            explicit TerrainPreviewGuard(std::optional<editor::TerrainStroke>& s) : stroke(s) {}
            TerrainPreviewGuard(const TerrainPreviewGuard&) = delete;
            TerrainPreviewGuard& operator=(const TerrainPreviewGuard&) = delete;
            ~TerrainPreviewGuard() {
                if (stroke) {
                    stroke->cancel();
                }
            }
        } terrain_guard{terrain_preview};
        if (m_editor) {
            m_editor->paste_refused = false;
        }
        const bool previews =
            m_editor && (m_editor->terrain.tool == EditorTerrain::Tool::Brush ||
                         (m_editor->terrain.tool == EditorTerrain::Tool::Paste && !m_editor->clip.empty()));
        if (m_editor && previews && !m_editor->stroke && !m_editor->placing && m_hud != nullptr &&
            m_hud->editor_panel() != nullptr && m_hud->editor_panel()->page() == EditorPanel::Page::Terrain &&
            !m_hud->covers(static_cast<std::int32_t>(m_input->mouse_x()),
                           static_cast<std::int32_t>(m_input->mouse_y()))) {
            if (const auto tile = m_input->tile_at_mouse()) {
                terrain_preview.emplace(m_state->world, m_buildings);
                if (m_editor->terrain.tool == EditorTerrain::Tool::Paste) {
                    // The copy as a click would lay it (editor_paste), its middle under the mouse.
                    const sim::World::Cell& c = m_state->world.cell(tile->x, tile->y);
                    m_editor->paste_refused = true;
                    if (c.island != sim::World::kSea) {
                        const editor::TerrainClip& clip = m_editor->clip;
                        // A paste that changes nothing (the same copy laid again) is no refusal.
                        m_editor->paste_refused =
                            !terrain_preview->paste(c.island,
                                                    std::int64_t{c.local_x} - (std::int64_t{clip.width} - 1) / 2,
                                                    std::int64_t{c.local_y} - (std::int64_t{clip.height} - 1) / 2, clip,
                                                    m_editor->strokes + 1, m_editor->terrain.paste_water) &&
                            terrain_preview->first_refusal() != editor::TerrainStroke::Refusal::Free;
                    }
                } else {
                    editor_paint(*terrain_preview, tile->x, tile->y, false);
                }
            }
        }
        std::sort(m_sprite_tints.tiles.begin(), m_sprite_tints.tiles.end());
        std::sort(m_sprite_checker.tiles.begin(), m_sprite_checker.tiles.end());
        std::sort(m_ghost_cells.cells.begin(), m_ghost_cells.cells.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        render::build_world_draw_list(m_state->world, m_buildings, m_clock, m_camera.view(), m_camera.viewport(),
                                      layers, m_commands, m_draw_scratch);
        render::season_fade_commands(m_commands, graphics->graphics.season_fade,
                                     season_shown_progress(graphics->graphics.season), graphics->graphics.atlas,
                                     m_camera.view(), m_fade_scratch, !m_software_renderer);
        render::dock_snow_commands(m_commands, graphics->graphics.dock_snow);
        if (terrain_preview) {
            terrain_preview->cancel();
        }
        preview.restore();
        draw_map(*graphics);
        const bool day_night = m_app_settings.display.day_night && !m_editor;
        if (day_night) {
            draw_day_light();
        }
        if (m_app_settings.display.precipitation && !m_editor) {
            draw_weather();
        }
        if (day_night) {  // after the weather: the lit windows keep their full colour in rain and snow
            draw_window_lights(*graphics);
        }
        draw_unit_arms();
        draw_editor_marks();
        draw_stock_notes();
        draw_corner_info();
        m_input->draw_overlay();
    }
    if (m_hud) {
        // The corners of the visible map in world tiles, for the minimap's frame. A corner beyond
        // the map's edge stays where it is (the minimap clips the frame), so the frame keeps its shape.
        const ui::Rect& v = m_hud->game_view();
        std::array<std::pair<double, double>, 4> corners{};
        const std::array<std::pair<double, double>, 4> screen = {
            std::make_pair(0.0, 0.0), std::make_pair(static_cast<double>(v.w), 0.0),
            std::make_pair(static_cast<double>(v.w), static_cast<double>(v.h)),
            std::make_pair(0.0, static_cast<double>(v.h))};
        for (std::size_t i = 0; i < 4; ++i) {
            corners[i] = m_camera.point_at_screen(screen[i].first, screen[i].second);
        }
        const std::uint64_t now = annokit::platform::ticks_ms();
        if (const std::string* notice = m_events.notice(now);
            notice != nullptr && (!m_tool.active() || now < m_notice_over_tool_until)) {
            m_hud->set_status(*notice, true);
        } else {
            if (m_tool_status.empty() && !m_tool.active()) {
                const std::pair<double, double> mouse{m_input->mouse_x(), m_input->mouse_y()};
                if (mouse != m_tile_status_mouse || now >= m_tile_status_ms + kTileStatusMs || now < m_tile_status_ms) {
                    m_tile_status = tile_status();
                    m_tile_status_ms = now;
                    m_tile_status_mouse = mouse;
                }
                m_hud->set_status(m_tile_status);
            } else {
                m_tile_status_mouse = {-1.0, -1.0};  // worked out afresh once the tool is gone
                m_hud->set_status(m_tool_status);
            }
        }
        m_hud->set_rotation(m_camera.view().rotation);
        m_hud->set_building_rotation(m_tool.rotation());
        m_hud->set_build_tool(m_tool.places(), m_tool.places() && m_tool_short_of_wood);
        if (m_hud->mode() == Hud::kModeInfo && (now >= m_figures_ms + 1000 || now < m_figures_ms)) {
            // The player status: sums over all cities and units, once a second is enough.
            m_player_figures = sim::player_figures(m_state->world, m_buildings, m_figures, m_local_player);
            m_player_points = sim::player_score(m_state->world, m_buildings, m_local_player);
            m_figures_ms = now;
        }
        const sim::Player* local = m_state->world.player(m_local_player);
        m_hud->set_resources(resources());
        // "Bewertung" stops the game alone, as in the original. Open1602: in a multiplayer game
        // it shows the sheets while the game goes on (V3). Never in the tutorial.
        m_hud->set_points(m_player_points,
                          (humans() <= 1 || m_session != nullptr) && !m_state->world.game_settings().tutorial);
        m_hud->draw(m_state->world, m_buildings, m_banners, corners, now, m_player_figures,
                    static_cast<std::uint8_t>(local != nullptr ? std::min<int>(local->banner, 255) : 0));
        if (m_video->in_minimap()) {
            // The video of a message over the minimap; the game goes on (ADR 0010).
            m_video->draw_in(m_hud->minimap_area());
        }
    }
    present();
    if (std::exchange(m_map_picture_wanted, false)) {
        if (const auto status = take_map_picture(); !status) {
            map_picture_failed(status.error());
        }
    }
}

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

render::TileBox MapViewer::drawn_tiles() const {
    std::int32_t w = 0;
    std::int32_t h = 0;
    m_window->output_size(w, h);
    constexpr double kMargin = 6.0;
    double x0 = std::numeric_limits<double>::infinity();
    double y0 = x0;
    double x1 = -x0;
    double y1 = -x0;
    for (const auto& [u, v] : {std::pair{0.0, 0.0}, std::pair{1.0, 0.0}, std::pair{0.0, 1.0}, std::pair{1.0, 1.0}}) {
        const auto [px, py] = m_camera.point_at_screen(u * w, v * h);
        x0 = std::min(x0, px);
        y0 = std::min(y0, py);
        x1 = std::max(x1, px);
        y1 = std::max(y1, py);
    }
    return render::TileBox{x0 - kMargin, y0 - kMargin, x1 + kMargin, y1 + kMargin};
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

std::pair<std::uint8_t, std::optional<std::uint16_t>> MapViewer::fertility_view_crop() const {
    // Only after Ctrl+B: for the field, plantation or farm in the build tool, else the selected farm.
    if (!m_show_fertility) {
        return {std::uint8_t{0}, std::nullopt};
    }
    if (m_tool.mode() == BuildTool::Mode::Build) {
        if (const assets::BuildingType* t = m_tool.selected()) {
            if (const std::uint8_t crop = fertility_crop(m_buildings, *t); crop != 0) {
                return {crop, std::nullopt};
            }
        }
    }
    if (!m_hud || m_hud->selection().kind != Selection::Kind::Building) {
        return {std::uint8_t{0}, std::nullopt};
    }
    const Selection& sel = m_hud->selection();
    if (sel.island >= m_state->world.islands().size()) {
        return {std::uint8_t{0}, std::nullopt};
    }
    const sim::SubTile t = m_state->world.islands()[sel.island].map.sub_tile(m_buildings, sel.x, sel.y);
    return {t.building != nullptr ? fertility_crop(m_buildings, *t.building) : std::uint8_t{0}, sel.island};
}

void MapViewer::add_fertility_marks() {
    if (m_editor) {
        // The editor's view (Ctrl+B) stays in every tool: with a farm or field in hand, where its crop
        // bears on the island under the mouse; else the ground of every island, what share of the
        // island's fertility it leaves a field.
        if (!m_show_fertility) {
            return;
        }
        const sim::World& world = m_state->world;
        const render::TileBox drawn = drawn_tiles();
        const assets::BuildingType* piece = m_editor->objects.tool == EditorObjects::Tool::Build && m_hud != nullptr &&
                                                    m_hud->editor_panel() != nullptr &&
                                                    m_hud->editor_panel()->page() == EditorPanel::Page::Objects
                                                ? editor_object_piece()
                                                : nullptr;
        const std::uint8_t crop = piece != nullptr ? fertility_crop(m_buildings, *piece) : std::uint8_t{0};
        const auto spot = m_input->spot_at_mouse();
        if (crop != 0 && spot) {
            fertility_marks(world, m_buildings, m_local_player, spot->island, crop, m_tile_marks, true, drawn);
            return;
        }
        for (std::uint16_t i = 0; i < world.islands().size(); ++i) {
            ground_marks(world, m_buildings, i, m_tile_marks, drawn);
        }
        return;
    }
    const auto [crop, selected_island] = fertility_view_crop();
    if (crop == 0) {
        return;
    }
    // The island under the mouse, else the selected farm's.
    std::optional<std::uint16_t> island = selected_island;
    if (const auto spot = m_input->spot_at_mouse()) {
        island = spot->island;
    }
    if (island) {
        // A spectator (no player of its own) knows every island, and every player's fields.
        fertility_marks(m_state->world, m_buildings, m_local_player, *island, crop, m_tile_marks,
                        m_local_player == sim::kNoPlayer, drawn_tiles());
    }
}

void MapViewer::toggle_fertility() {
    m_show_fertility = !m_show_fertility;
    if (m_editor) {
        // The editor always has something to show: the ground.
        notify(ui::tr(m_show_fertility ? "overlay.ground_on" : "overlay.ground_off"), "editor ground view");
        return;
    }
    if (m_show_fertility && fertility_view_crop().first == 0) {
        // Nothing to show: it stays off, so the next Ctrl+B with a farm or field turns it on.
        m_show_fertility = false;
        notify(ui::tr("overlay.fertility_none"), "overlay.fertility_none");
    }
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

double MapViewer::stock_note_time() const {
    // Between the ticks, so that the texts rise smoothly.
    return static_cast<double>(m_state->world.time_ms()) + m_tick_fraction * sim::Simulation::kTickMs;
}

void MapViewer::draw_stock_notes() {
    const double now = stock_note_time();
    m_stock_notes.expire(now);
    if (m_hud == nullptr || m_stock_notes.notes().empty()) {
        return;
    }
    const render::WorldView view = render::fit_view(m_camera.view(), m_state->world);
    std::vector<ui::DrawItem> items;
    items.reserve(m_stock_notes.notes().size());
    for (const StockNote& n : m_stock_notes.notes()) {
        // Kind 7: centred, white with a black shadow (colour 0), in the
        // small font (ZEILITTLE) whatever the zoom.
        const auto [px, py] = render::text_figure_point(view, n.x, n.y, n.height(now));
        double sx = 0.0;
        double sy = 0.0;
        m_camera.world_to_screen(px, py, sx, sy);
        ui::DrawItem d;
        d.kind = ui::DrawItem::Kind::Text;
        d.block = 1;
        d.colour = 0;
        d.align = ui::Align::Centre;
        d.x = static_cast<std::int32_t>(std::floor(sx));
        d.y = static_cast<std::int32_t>(std::floor(sy));
        d.text = n.text;
        items.push_back(std::move(d));
    }
    m_hud->draw_over_map(items);
}

void MapViewer::draw_unit_arms() {
    const sim::Player* local = m_state->world.player(m_local_player);
    // A spectator (no player of its own) sees them over every player's units, each with its owner's.
    const bool watching = m_local_player == sim::kNoPlayer;
    if (m_hud == nullptr || !m_show_unit_arms || (local == nullptr && !watching)) {
        return;
    }
    // As the History Edition shows them: a small coat of arms on a thin pole over each of the
    // player's own units on land, none over ships or other players' units. Heights in half tile
    // widths over the figure's feet, so the mark grows and shrinks with the zoom.
    constexpr double kPoleFoot = 1.4;
    constexpr double kPoleTop = 2.0;
    constexpr double kArmsTop = 2.9;
    const render::WorldView view = render::fit_view(m_camera.view(), m_state->world);
    const ui::Rect& v = m_hud->game_view();
    const auto screen = [&](const render::FigureInstance& f, double z) {
        const auto [px, py] = render::text_figure_point(view, f.x, f.y, f.z + z);
        double sx = 0.0;
        double sy = 0.0;
        m_camera.world_to_screen(px, py, sx, sy);
        return std::pair{static_cast<std::int32_t>(std::floor(sx)), static_cast<std::int32_t>(std::floor(sy))};
    };
    std::map<sim::BannerId, std::vector<Hud::UnitArms>> marks;  // by the owner's banner
    for (const sim::Soldier& s : m_state->world.soldiers()) {
        const sim::Player* owner = watching ? m_state->world.player(s.owner) : local;
        if ((!watching && s.owner != m_local_player) || owner == nullptr || s.away()) {
            continue;
        }
        const render::FigureInstance* f = m_soldiers.find(s.id);
        if (f == nullptr) {
            continue;
        }
        const auto [x, foot] = screen(*f, kPoleFoot);
        const auto top = screen(*f, kPoleTop).second;
        const auto arms = screen(*f, kArmsTop).second;
        const std::int32_t h = std::max(4, top - arms);
        if (x < v.x - h || x > v.x + v.w + h || foot < v.y || arms > v.y + v.h) {
            continue;
        }
        marks[owner->banner].push_back(Hud::UnitArms{ui::Rect{x - h / 2, top - h, h, h}, x, top, foot});
    }
    for (const auto& [banner, of_banner] : marks) {
        m_hud->draw_unit_arms(of_banner, banner);
    }
}

void MapViewer::draw_corner_info() {
    const bool cheat_line = m_input != nullptr && m_input->cheats().open();
    if (m_hud == nullptr || (!m_show_fps && !m_show_coordinates && !cheat_line)) {
        return;
    }
    std::vector<std::string> lines;
    if (m_show_fps) {
        lines.push_back(ui::tr("overlay.fps", {std::to_string(static_cast<long>(std::lround(m_fps)))}));
    }
    if (m_show_coordinates) {
        if (const auto tile = m_input->tile_at_mouse()) {
            const sim::World::Cell& cell = m_state->world.cell(tile->x, tile->y);
            lines.push_back(
                cell.island == sim::World::kSea
                    ? ui::tr("overlay.coordinates", {std::to_string(tile->x), std::to_string(tile->y)})
                    : ui::tr("overlay.coordinates_island",
                             {std::to_string(tile->x), std::to_string(tile->y), std::to_string(cell.island + 1),
                              std::to_string(cell.local_x), std::to_string(cell.local_y)}));
        }
    }
    // Under the right end of the top bar, in the small font, white with a black shadow.
    const ui::Rect& v = m_hud->game_view();
    const double scale = m_hud->scale();
    std::vector<ui::DrawItem> items;
    std::int32_t y = v.y + ui::to_pixels(40, scale);
    for (std::string& line : lines) {
        ui::DrawItem d;
        d.kind = ui::DrawItem::Kind::Text;
        d.block = 1;
        d.colour = 0;
        d.align = ui::Align::Right;
        d.x = v.x + v.w - ui::to_pixels(8, scale);
        d.y = y;
        d.text = std::move(line);
        items.push_back(std::move(d));
        y += ui::to_pixels(14, scale);
    }
    if (cheat_line) {
        // The cheats' number line at the bottom left of the map, as in the original, with its cursor.
        ui::DrawItem d;
        d.kind = ui::DrawItem::Kind::Text;
        d.block = 1;
        d.colour = 0;
        d.align = ui::Align::Left;
        d.x = v.x + ui::to_pixels(8, scale);
        d.y = v.y + v.h - ui::to_pixels(20, scale);
        d.text = m_input->cheats().line() + "_";
        items.push_back(std::move(d));
    }
    m_hud->draw_over_map(items);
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
    float strength = m_drought_in_view ? 0.0F : render::precipitation(m_state->simulation.game_time_ms());
    bool storm = render::thunderstorm(m_state->simulation.game_time_ms());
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
    const auto strike = render::lightning(m_lightning_checked, game_ms, m_weather_cheat == WeatherCheat::Storm);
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
    // The drops keep their place over the map: they move with the screen point of the map's corner.
    double ax = 0.0;
    double ay = 0.0;
    m_camera.world_to_screen(0.0, 0.0, ax, ay);
    view.anchor_x = static_cast<float>(ax);
    view.anchor_y = static_cast<float>(ay);
    view.scale = render::drop_scale(m_camera.magnification(), static_cast<double>(m_display_pixel_scale));
    render::falling_drops(m_rain_shown * (1.0F + 0.7F * m_storm_shown), false, m_weather_ms, view, m_drops);
    render::falling_drops(m_snow_shown, true, m_weather_ms, view, m_flakes);
    m_weather->draw(m_rain_shown, m_drops, m_snow_shown, m_flakes, m_storm_shown);
    if (m_strike) {
        m_weather->flash(render::lightning_flash(m_weather_ms - m_strike_ms, m_strike->distance));
    }
}

void MapViewer::update_land_in_view() {
    // From a coarse grid of screen points; over open sea the share of snow-free land stays the last
    // land's, but a drought left behind no longer keeps the rain away.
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

void MapViewer::cycle_season() {
    // As it comes, then spring, summer, autumn, winter (render::Season's order), then as it comes again.
    static constexpr std::array<const char*, 4> kNotice{"notice.season_spring", "notice.season_summer",
                                                        "notice.season_autumn", "notice.season_winter"};
    const std::size_t next = m_season_cheat ? static_cast<std::size_t>(*m_season_cheat) + 1 : 0;
    m_season_cheat = next < kNotice.size() ? std::optional(static_cast<render::Season>(next)) : std::nullopt;
    const char* key = m_season_cheat ? kNotice[next] : "notice.season_off";
    notify(ui::tr(key), key);
}

void MapViewer::draw_map(ZoomGraphics& graphics) {
    // The canvas costs what is drawn into it: at most twice the window's pixels (and 16 million)
    // keeps weak GPUs fluent; just above a whole scale that means the scale below, stretched a
    // little (slightly softer) instead of the one above, shrunk. Without a GPU (SDL's software
    // renderer) never more than the window: the scale below, which is cheaper than drawing directly.
    std::int32_t w = 0;
    std::int32_t h = 0;
    m_window->output_size(w, h);
    // O1602_MAP_CANVAS=N: N times the window's pixels instead (to try it on a GPU, 0: no limit).
    static const std::optional<std::int64_t> wanted = [] {
        const auto value = annokit::core::environment_variable("O1602_MAP_CANVAS");
        return value ? std::optional<std::int64_t>(std::strtoll(value->c_str(), nullptr, 10)) : std::nullopt;
    }();
    const std::int64_t times = wanted ? std::max<std::int64_t>(*wanted, 0) : (m_software_renderer ? 1 : 2);
    const std::int32_t max_side = m_window->max_texture_size();
    const std::int64_t max_pixels = times == 0 ? 0 : std::min<std::int64_t>(std::int64_t{w} * h * times, 16'777'216);
    render::RenderPlan plan = m_camera.render_plan(max_pixels, max_side > 0 ? max_side : 8192);
    if (!plan.direct && !m_app_settings.display.smooth_zoom) {
        plan.direct = true;  // the player wants plain pixels: drawn straight at the scale, unevenly
    }
    if (plan.direct || !m_map_canvas || !m_map_canvas->begin(plan)) {
        double ox = 0.0;
        double oy = 0.0;
        m_camera.screen_origin(ox, oy);
        if (m_map_canvas) {
            m_map_canvas->idle();
        }
        // The night's light goes through a canvas the size of the screen, drawn the same way.
        m_map_plan = render::RenderPlan{false, 1, 0, 0, w, h, 0.0, 0.0, 1.0};
        m_map_origin_x = ox;
        m_map_origin_y = oy;
        m_map_scale = m_camera.scale();
        m_sprites_drawn = graphics.renderer->draw(m_commands, ox, oy, m_camera.scale());
        m_batches_drawn = graphics.renderer->batches();
        return;
    }
    m_map_plan = plan;
    m_map_origin_x = plan.origin_x;
    m_map_origin_y = plan.origin_y;
    m_map_scale = plan.scale;
    m_sprites_drawn = graphics.renderer->draw(m_commands, plan.origin_x, plan.origin_y, plan.scale);
    m_batches_drawn = graphics.renderer->batches();
    m_map_canvas->end();
}

void MapViewer::toggle_fullscreen() {
    DisplaySettings display = m_app_settings.display;
    display.fullscreen = !m_window->fullscreen();
    apply_display(display);
    if (m_hud && m_hud->display_open()) {
        m_hud->open_display(display_model());  // the window shows the change
    }
}

DisplayModel MapViewer::display_model() const {
    DisplayModel model;
    model.settings = m_app_settings.display;
    model.audio = m_app_settings.audio;
    m_window->window_size(model.window.width, model.window.height);
    std::int32_t uw = 0;
    std::int32_t uh = 0;
    m_window->usable_area(uw, uh);
    model.sizes = window_sizes_for(uw, uh);
    model.controller = m_gamepad.controller();
    model.in_game = m_hud && !m_hud->menu_active() && !m_hud->editing();
    model.multiplayer = m_session != nullptr;
    model.game_folder = annokit::core::path_to_utf8(m_game.root());
    model.folder_fixed = m_options.game_folder_fixed;
    model.language = ui::current_language();
    if (m_options.language.empty() && m_game.language_installation().empty()) {
        model.languages = m_game.languages();
    }
    model.installation_changeable = installation_changeable();
    return model;
}

void MapViewer::open_game_menu() {
    if (m_hud) {
        m_hud->open_display(display_model());
    }
}

void MapViewer::remember_window_size() {
    if (nothing_shown()) {
        return;  // minimised: the size it comes back with counts
    }
    if (m_hud) {
        WindowSize size;
        m_window->window_size(size.width, size.height);
        m_hud->set_display_window(size);
    }
    // Only a window the player sized: not full screen, not maximised (it comes back as it was).
    if (m_window->fullscreen() || m_window->maximized()) {
        return;
    }
    m_window->window_size(m_app_settings.display.window_width, m_app_settings.display.window_height);
}

void MapViewer::apply_display(const DisplaySettings& display) {
    const DisplaySettings before = m_app_settings.display;
    m_app_settings.display = display;
    if (display.fullscreen != m_window->fullscreen()) {
        m_window->set_fullscreen(display.fullscreen);
    }
    if (!display.fullscreen && display.window_width > 0 && display.window_height > 0 &&
        (display.window_width != before.window_width || display.window_height != before.window_height)) {
        m_window->set_window_size(display.window_width, display.window_height);
    }
    if (display.vsync != before.vsync) {
        m_window->set_vsync(display.vsync);
    }
    if (m_hud) {
        m_hud->set_goods_trend(display.goods_trend);
    }
    if (m_sound) {
        m_sound->set_offscreen_orders(display.offscreen_orders);
    }
    if (display.classic_graphics != before.classic_graphics || display.day_night != before.day_night ||
        display.indexed_textures != before.indexed_textures) {
        // The dithered sheets, lit windows and texture format are baked into the static pages.
        reload_graphics();
    } else if (display.seasons != before.seasons) {
        drop_other_seasons();
    }
    if (display.free_zoom != before.free_zoom) {
        m_zoom_target = 0.0;
        if (!display.free_zoom) {
            // Back to the original's levels: the current level at the screen's whole pixel scale.
            std::int32_t w = 0;
            std::int32_t h = 0;
            m_window->output_size(w, h);
            m_camera.set_scale(m_display_pixel_scale, w / 2.0, h / 2.0);
        }
    }
    // The window's size and full screen arrive as events (the layout follows them); the
    // interface's size is laid out now.
    lay_out();
    if (m_hud) {
        m_hud->options_model().fullscreen = display.fullscreen;
    }
    save_settings();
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
    const auto mismatched = [&](const std::optional<ZoomGraphics>& level) {
        return level && (level->graphics.season != season || (fade && level->graphics.season_fade.previous.empty()));
    };
    const auto mismatched_incoming = [&](const std::optional<IncomingGraphics>& inc) {
        return inc &&
               (inc->level.graphics.season != season || (fade && inc->level.graphics.season_fade.previous.empty()));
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
    const bool preloader_mismatch = !m_preloader || m_preload_season != season || (fade && !m_preload_fade);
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

void MapViewer::apply_hud(const Hud::Action& action) {
    const ui::Rect view = m_hud->game_view();
    const double cx = view.w / 2.0;
    const double cy = view.h / 2.0;
    switch (action.kind) {
        case Hud::Action::Kind::RotateLeft:
            m_camera.set_rotation(static_cast<std::uint8_t>(m_camera.view().rotation + 3), cx, cy);
            break;
        case Hud::Action::Kind::RotateRight:
            m_camera.set_rotation(static_cast<std::uint8_t>(m_camera.view().rotation + 1), cx, cy);
            break;
        case Hud::Action::Kind::ZoomIn:
            zoom_by(-kKeyZoomSteps, cx, cy);
            break;
        case Hud::Action::Kind::ZoomOut:
            zoom_by(kKeyZoomSteps, cx, cy);
            break;
        case Hud::Action::Kind::Minimap:
        case Hud::Action::Kind::Message:
            m_camera.center_on(render::TilePos{static_cast<std::uint32_t>(std::max(0.0, action.tile_x)),
                                               static_cast<std::uint32_t>(std::max(0.0, action.tile_y))});
            break;
        case Hud::Action::Kind::Rating:
            // "Bewertung" (INFO.GAD 57028): the score sheets while the game stands still. Open1602:
            // a spectator's and a multiplayer game's go on behind them, every player's to choose.
            show_end_screen(local_outcome(), true, m_session != nullptr || m_local_player == sim::kNoPlayer);
            m_rating_ms = annokit::platform::ticks_ms();
            break;
        case Hud::Action::Kind::SelectShip:
            // The ship list: look at the ship and select it.
            m_camera.center_on(render::TilePos{static_cast<std::uint32_t>(std::max(0.0, action.tile_x)),
                                               static_cast<std::uint32_t>(std::max(0.0, action.tile_y))});
            if (m_state->world.ship(action.ship) != nullptr) {
                m_input->units().select(m_state->world, ui::UnitRef{ui::UnitRef::Kind::Ship, action.ship});
                m_input->selection_changed(false);
            }
            break;
        case Hud::Action::Kind::Build:
            if (m_tool.select(action.building)) {
                m_tool.set_mode(BuildTool::Mode::Build);
                m_input->drop_units();
            } else {
                m_tool.set_mode(BuildTool::Mode::Off);  // not the building picked before
            }
            break;
        case Hud::Action::Kind::Demolish:
            m_tool.set_mode(BuildTool::Mode::Demolish);
            m_input->drop_units();
            break;
        case Hud::Action::Kind::Copy:
            m_tool.set_mode(BuildTool::Mode::Copy);
            m_input->drop_units();
            break;
        case Hud::Action::Kind::Move:
            m_tool.set_mode(BuildTool::Mode::Move);
            m_input->drop_units();
            break;
        case Hud::Action::Kind::Pipette:
            m_tool.set_mode(BuildTool::Mode::Pipette);
            m_input->drop_units();
            break;
        case Hud::Action::Kind::Templates:
            // The tools' pop-up: the copy tool, waiting for a piece or a template from the list.
            m_tool.set_mode(BuildTool::Mode::Copy);
            m_input->drop_units();
            open_templates();
            break;
        case Hud::Action::Kind::Template:
            take_template(action.index);
            break;
        case Hud::Action::Kind::Blueprint:
            // The switch in the tools' pop-up: the build menu went back to what is in hand.
            m_input->toggle_blueprint();
            if (const auto rearm = m_hud->set_mode(Hud::kModeBuild)) {
                apply_hud(*rearm);
            }
            break;
        case Hud::Action::Kind::TurnBuilding:
            m_tool.rotate(action.step);
            break;
        case Hud::Action::Kind::ToolOff:
            m_tool.set_mode(BuildTool::Mode::Off);
            break;
        case Hud::Action::Kind::OrientToRoad:
            m_tool.set_orient_to_road(action.step != 0);
            break;
        case Hud::Action::Kind::Answer:
            if (answer_update_question(action.step) || answer_installation_question(action.step)) {
                break;
            }
            if (auto pending = std::exchange(m_editor_pending, std::nullopt)) {
                // "Discard the changes?" of the editor.
                if (action.step == 0) {
                    if (pending->kind == EditorRequest::Kind::Recover) {
                        drop_editor_recovery();  // not wanted
                    }
                    break;
                }
                if (pending->kind == EditorRequest::Kind::Close && pending->name == "quit") {
                    drop_editor_recovery();
                    std::fprintf(stderr, "quit: the key for quitting (Ctrl+Q), the editor's changes discarded\n");
                    m_running = false;
                    break;
                }
                editor_request(*pending, true);
                break;
            }
            if (std::exchange(m_quit_pending, false)) {
                const bool in_menu = m_hud && m_hud->menu_active();
                if (in_menu || (m_test_play && m_test_play->running)) {
                    if (action.step == 0) {
                        break;
                    }
                    if (in_menu) {
                        std::fprintf(stderr, "quit: \"Beenden\" in the main menu\n");
                        m_running = false;
                    } else {
                        editor_end_test_play();  // a test game is not kept: back to the editor
                    }
                    break;
                }
                answer_quit_game(static_cast<QuitChoice>(action.step));
                break;
            }
            if (m_pending_load) {
                finish_pending_load(static_cast<std::size_t>(std::max(action.step, 0)));
                break;
            }
            // The question before scuttling, disbanding or war.
            m_input->answer(action.step != 0);
            break;
        case Hud::Action::Kind::EndTutorial: {
            // „Einführungsspiel beenden“: the voice stops, the next chapter is kept in
            // the settings and starts at once; after the last one the main menu, at chapter 0 again.
            if (m_sound) {
                m_sound->stop_voices();
            }
            const auto next = Tutorial::next_chapter(static_cast<std::uint8_t>(action.step));
            m_app_settings.tutorial_chapter = next.value_or(0);
            save_settings();
            MainMenu* menu = m_hud->menu();
            if (menu != nullptr) {
                menu->set_tutorial_chapter(m_app_settings.tutorial_chapter);
            }
            if (next && menu != nullptr) {
                const std::filesystem::path path = menu->tutorial_file(*next);
                const annokit::core::Status status = path.empty()
                                                         ? annokit::core::Status(annokit::core::make_error(
                                                               annokit::core::ErrorCode::NotFound, "no such chapter"))
                                                         : load_game(path, nullptr, std::nullopt, true);
                if (status) {
                    break;
                }
                std::fprintf(stderr, "tutorial: %s\n", status.error().message.c_str());
            }
            m_events.drop_end_screen();
            if (menu != nullptr) {
                m_hud->open_menu();
            } else {
                m_running = false;
            }
            break;
        }
        case Hud::Action::Kind::FoundKontor:
            if (m_tool.select_kontor(action.ship)) {
                m_tool.set_mode(BuildTool::Mode::Build);
                if (const assets::BuildingType* kontor = m_tool.selected()) {
                    m_hud->found_kontor(action.ship, kontor->id);
                }
            }
            break;
    }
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
    std::filesystem::path folder;
    if (char* pref = SDL_GetPrefPath(nullptr, "Open1602")) {
        folder = annokit::core::path_from_utf8(pref);
        SDL_free(pref);
    } else {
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

namespace {

/// Whether `path` lies in the folder `root`: by name, and by identity for the folders on the way
/// that exist (FB-27: on a file system that ignores case, "anno 1602" is "Anno 1602").
bool inside_folder(const std::filesystem::path& path, const std::filesystem::path& root) {
    const std::filesystem::path rel = path.lexically_relative(root);
    if (!rel.empty() && *rel.begin() != "..") {
        return true;
    }
    for (std::filesystem::path p = path; !p.empty(); p = p.parent_path()) {
        std::error_code ec;
        if (std::filesystem::equivalent(p, root, ec) && !ec) {
            return true;
        }
        if (p == p.parent_path()) {
            break;
        }
    }
    return false;
}

}  // namespace

std::filesystem::path MapViewer::save_folder() {
    return data_folder() / "saves";
}

annokit::core::Result<std::filesystem::path> MapViewer::prepare_save(const std::filesystem::path& path) {
    // The installation stays as it is: no savegame goes into it (nor into Game.dat). A path that
    // cannot be resolved is not written either.
    std::error_code ec;
    const std::filesystem::path absolute = std::filesystem::absolute(path, ec);
    const std::filesystem::path target = ec ? std::filesystem::path() : std::filesystem::weakly_canonical(absolute, ec);
    std::error_code root_ec;
    const std::filesystem::path root = std::filesystem::weakly_canonical(m_game.root(), root_ec);
    if (ec || root_ec || target.empty() || root.empty()) {
        return annokit::core::make_error(annokit::core::ErrorCode::NotFound,
                                         "cannot check the savegame's path " + annokit::core::path_to_utf8(path) +
                                             " against the installation: " + (ec ? ec : root_ec).message());
    }
    if (inside_folder(target, root)) {
        return annokit::core::make_error(
            annokit::core::ErrorCode::Unsupported,
            "will not write into the game's installation: " + annokit::core::path_to_utf8(target));
    }
    // The groups of this computer's player go with the game (the original forgets them).
    if (m_local_player != sim::kNoPlayer && m_input) {
        m_state->world.set_unit_groups(m_local_player, m_input->saved_groups());
    }
    return target;
}

annokit::core::Status MapViewer::save_game(const std::filesystem::path& path) {
    finish_save();  // its file must not land after this one
    const auto target = prepare_save(path);
    if (!target) {
        return target.error();
    }
    // Open1602's own savegame, or with the ending .gam one the original loads (as long as the game
    // fits its limits; without the file the game came from, the fields Open1602 does not keep are 0).
    std::string ending = annokit::core::path_to_utf8(target->extension());
    std::transform(ending.begin(), ending.end(), ending.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    auto bytes = ending == ".gam" ? sim::write_savegame(m_state->world, m_buildings, &m_state->simulation)
                                  : sim::write_game(m_state->world, m_buildings, &m_state->simulation,
                                                    sim::SaveOptions{.compress = true, .fast = true});
    if (!bytes) {
        return bytes.error();
    }
    return write_save_file(*target, *bytes);
}

std::uint8_t MapViewer::human_players() const {
    std::uint8_t humans = 0;
    for (const sim::Player& p : m_state->world.players()) {
        humans = static_cast<std::uint8_t>(humans + (p.role == sim::PlayerRole::Human ? 1 : 0));
    }
    return humans;
}

void MapViewer::answer_quit_game(QuitChoice choice) {
    switch (choice) {
        case QuitChoice::KeepAsLastGame:
            if (keep_last_game()) {
                leave_game();
            }
            break;
        case QuitChoice::SaveInSlot:
            if (const auto a = m_hud->open_savegames(true)) {
                apply_hud(*a);
            }
            break;
        case QuitChoice::Discard:
            leave_game();
            break;
        case QuitChoice::Stay:
            break;
    }
}

bool MapViewer::keep_last_game() {
    const auto status = save_slot(kLastGameSlot, std::string(kLastGameName));
    if (!status) {
        // The game goes on: it can be saved elsewhere, or left without saving.
        std::fprintf(stderr, "lastgame: %s\n", status.error().message.c_str());
        m_events.notify(ui::tr("notice.save_failed", {ui::error_text(status.error(), "save")}), "notice.save_failed",
                        annokit::platform::ticks_ms());
    }
    return static_cast<bool>(status);
}

void MapViewer::leave_game() {
    // Leaving a multiplayer game leaves its session: the others go on without us (or
    // learn that the host left), and the menu can open or join the next one.
    const bool multiplayer = m_session != nullptr;
    end_session();
    // The game's voice messages end with it, not in the main menu.
    if (m_sound) {
        m_sound->stop_voices();
    }
    if (!m_hud || !m_hud->menu()) {
        m_running = false;
        return;
    }
    // The score sheet (Open1602: the original goes straight to the main menu; no high score either way).
    m_events.drop_end_screen();
    if (sim::game_identity(m_state->world).mission_number == 0) {
        m_hud->open_menu();  // the tutorial has no score sheet
    } else {
        show_end_screen(local_outcome(), false, m_local_player == sim::kNoPlayer);
        m_left_multiplayer = multiplayer;
    }
}

annokit::core::Status MapViewer::save_slot(std::size_t slot, std::string name) {
    if (auto status = save_game(slot_file(save_folder(), slot)); !status) {
        return status;
    }
    remember_slot(slot, std::move(name), human_players());
    return annokit::core::Ok{};
}

void MapViewer::remember_slot(std::size_t slot, std::string name, std::uint8_t humans) {
    m_slots.set(slot, std::move(name), humans);
    read_slot_meta(m_slots, save_folder(), slot);
    ++m_slots_revision;
    if (m_hud) {
        OptionsModel& model = m_hud->options_model();
        model.slot_names = m_slots.names;
        model.slot_humans = m_slots.humans;
        model.slot_details = slot_details(m_slots);
    }
    const std::string text = write_slots(m_slots);
    const auto* data = reinterpret_cast<const std::uint8_t*>(text.data());
    if (auto written = annokit::core::write_file_atomic(save_folder() / "slots.cfg",
                                                        std::span<const std::uint8_t>(data, text.size()));
        !written) {
        std::fprintf(stderr, "slots: %s\n", written.error().message.c_str());
    }
}

void MapViewer::load_options() {
    // Defaults: the sounds as GameSound took them (the original's Game.dat, read only).
    if (m_sound) {
        m_app_settings.audio = m_sound->settings();
    }
    std::string file;
    if (auto bytes = annokit::core::read_file(data_folder() / "settings.cfg")) {
        file.assign(reinterpret_cast<const char*>(bytes->data()), bytes->size());
        m_app_settings = parse_settings(file, m_app_settings);
        // What the command line switched off stays off for this run only: GameSound applies it,
        // the settings keep the player's choice (a --no-sound run once saved sound as off).
        if (m_sound) {
            m_sound->set_settings(m_app_settings.audio);
            m_sound->set_offscreen_orders(m_app_settings.display.offscreen_orders);
        }
    }
    apply_language();
    if (!file.empty()) {
        m_app_settings.player_name = parse_settings(file, {}).player_name;  // in the language's code page
    }
    m_ambient.set_config(ambient_config());
    if (auto bytes = annokit::core::read_file(save_folder() / "slots.cfg")) {
        m_slots = parse_slots(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
    }
    find_last_game(m_slots, save_folder());
    read_slot_meta(m_slots, save_folder());
    ++m_slots_revision;
    if (!m_hud) {
        return;
    }
    m_hud->set_goods_trend(m_app_settings.display.goods_trend);
    OptionsModel& model = m_hud->options_model();
    model.audio = m_app_settings.audio;
    model.mission_window = m_app_settings.mission_window;
    model.tracks = m_sound ? m_sound->tracks() : std::vector<std::string>{};
    model.slot_names = m_slots.names;
    model.slot_humans = m_slots.humans;
    model.slot_details = slot_details(m_slots);
    model.reserved_slots = kLastGameSlot + 1;
    if (MainMenu* menu = m_hud->menu()) {
        menu->set_slots(m_slots);
        menu->set_score_folder(data_folder() / "scores");
        menu->set_progress_file(data_folder() / "progress.cfg");
        menu->set_own_scenario_folder(own_scenario_folder());
        menu->set_name(m_app_settings.player_name);
        menu->set_endless_setup(m_app_settings.endless);
        menu->set_scenario_setup(m_app_settings.scenario);
        menu->set_preview_maker(preview_maker(false));
        menu->set_package_scenarios(m_package_scenarios, m_package_campaigns);
        menu->set_tutorial_chapter(m_app_settings.tutorial_chapter);
    }
    if (MultiplayerMenu* multiplayer = m_hud->multiplayer()) {
        multiplayer->set_preview_maker(preview_maker(true));
    }
}

void MapViewer::apply_language() {
    std::string code = m_options.language;
    if (code.empty() && m_app_settings.language != "auto") {
        code = m_app_settings.language;
    }
    if (code.empty()) {
        const auto texts = assets::TextTable::load(m_game);
        code = ui::installation_language(m_game, texts ? &texts.value() : nullptr);
    }
    const std::string name = ui::to_utf8(m_app_settings.player_name);
    ui::set_language(code, data_folder() / "locale", m_locale_packages);
    m_app_settings.player_name = ui::from_utf8(name);  // the other language may have another code page
    m_language_applied = true;
    std::fprintf(stderr, "language: %s\n", ui::current_language().c_str());
}

void MapViewer::remember_player_id(std::uint64_t id) {
    const std::filesystem::path path = data_folder() / "settings.cfg";
    std::string text;
    if (auto bytes = annokit::core::read_file(path)) {
        text.assign(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    }
    text = set_setting_line(text, "player_id", player_id_text(id));
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    const auto* data = reinterpret_cast<const std::uint8_t*>(text.data());
    if (auto status = annokit::core::write_file_atomic(path, std::span<const std::uint8_t>(data, text.size()));
        !status) {
        std::fprintf(stderr, "settings: %s\n", status.error().message.c_str());
    }
}

void MapViewer::save_settings() {
    const std::string text = write_settings(m_app_settings);
    const std::filesystem::path path = data_folder() / "settings.cfg";
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    const auto* data = reinterpret_cast<const std::uint8_t*>(text.data());
    if (auto status = annokit::core::write_file_atomic(path, std::span<const std::uint8_t>(data, text.size()));
        !status) {
        std::fprintf(stderr, "settings: %s\n", status.error().message.c_str());
    }
}

render::Ambient::Config MapViewer::ambient_config() const {
    render::Ambient::Config config;
    config.sea_interval_ms = static_cast<std::uint32_t>(std::max(m_app_settings.sea_creatures_every, 0)) * 1000U;
    return config;
}

void MapViewer::apply_sound_option(const OptionsEvent& e) {
    if (e.kind == OptionsEvent::Kind::Audio) {
        OptionsModel& model = m_hud->options_model();
        m_app_settings.audio = model.audio;
        if (m_sound) {
            m_sound->set_settings(model.audio);
        }
        if (e.value != 0) {
            return;  // a volume slider is still held: heard now, saved when let go
        }
        if (m_sound) {
            model.tracks = m_sound->tracks();
        }
        save_settings();
    } else if (e.kind == OptionsEvent::Kind::PlayTrack && m_sound) {
        m_sound->play_track(e.text);
    } else if (e.kind == OptionsEvent::Kind::TestEffects && m_sound) {
        m_sound->test_effects();
    }
}

void MapViewer::apply_options() {
    if (!m_hud) {
        return;
    }
    OptionsModel& model = m_hud->options_model();
    if (m_sound) {
        model.playing = m_sound->playing();
    }
    model.fullscreen = m_app_settings.display.fullscreen;
    model.multiplayer = m_session != nullptr;  // no "Laden" in a multiplayer game
    if (const auto display = m_hud->take_display_change()) {
        apply_display(*display);
    }
    if (m_input) {
        m_input->update_key_settings();
    }
    for (const OptionsEvent& e : m_hud->take_option_events()) {
        switch (e.kind) {
            case OptionsEvent::Kind::Save: {
                const std::string name =
                    e.text.empty() ? ui::tr("save.default_name", {std::to_string(e.value + 1)}) : e.text;
                if (e.value == kLastGameSlot) {
                    break;  // kept by "Ende" alone
                }
                const auto status = save_slot(e.value, name);
                if (!status) {
                    m_events.notify(ui::tr("notice.save_failed", {ui::error_text(status.error(), "save")}),
                                    "notice.save_failed", annokit::platform::ticks_ms());
                    break;
                }
                if (e.then_quit) {
                    // lastgame too: "Spiel fortsetzen" goes on from here, not from an older autosave.
                    keep_last_game();
                    leave_game();
                    break;
                }
                // The voice confirms it (voice 0x79, 2: files 121 or 123).
                m_sound->speak(121, 2);
                // As the original: after saving, the info mode.
                if (const auto a = m_hud->set_mode(Hud::kModeInfo)) {
                    apply_hud(*a);
                }
                break;
            }
            case OptionsEvent::Kind::Load: {
                const std::filesystem::path path = slot_file(save_folder(), e.value);
                std::error_code ec;
                if (!std::filesystem::exists(path, ec)) {
                    std::fprintf(stderr, "load: slot %zu is empty\n", e.value + 1);
                    break;
                }
                if (const auto status = load_game(path); !status) {
                    m_events.notify(ui::tr("notice.load_failed", {ui::error_text(status.error(), "load")}),
                                    "notice.load_failed", annokit::platform::ticks_ms());
                } else {
                    std::fprintf(stderr, "game loaded: %s\n", annokit::core::path_to_utf8(path).c_str());
                }
                break;
            }
            case OptionsEvent::Kind::Quit:
                // The original leaves at once (M1 in the report); Open1602 asks first.
                m_quit_pending = true;
                if (const bool test = m_test_play && m_test_play->running; !m_options.confirm) {
                    Hud::Action yes{Hud::Action::Kind::Answer};
                    yes.step = test ? 1 : static_cast<std::int32_t>(QuitChoice::KeepAsLastGame);
                    apply_hud(yes);
                } else if (test) {
                    m_hud->ask(ui::tr("dialog.quit_test_game"));
                } else {
                    // In the order of QuitChoice.
                    m_hud->ask_choice(ui::tr("dialog.quit_game"),
                                      {Hud::ChoiceOption{ui::tr("dialog.quit_game.last_game"), std::nullopt},
                                       Hud::ChoiceOption{ui::tr("dialog.quit_game.slot"), std::nullopt},
                                       Hud::ChoiceOption{ui::tr("dialog.quit_game.discard"), std::nullopt},
                                       Hud::ChoiceOption{ui::tr("dialog.quit_game.stay"), std::nullopt}},
                                      static_cast<std::size_t>(QuitChoice::Stay));
                }
                break;
            case OptionsEvent::Kind::Fullscreen: {
                // The original's three resolutions became window and full screen (and the window
                // "Einstellungen" for the rest).
                DisplaySettings display = m_app_settings.display;
                display.fullscreen = e.value != 0;
                apply_display(display);
                break;
            }
            case OptionsEvent::Kind::Display:
                m_hud->open_display(display_model());
                break;
            case OptionsEvent::Kind::Audio:
            case OptionsEvent::Kind::PlayTrack:
            case OptionsEvent::Kind::TestEffects:
                apply_sound_option(e);
                break;
            case OptionsEvent::Kind::MissionWindow:
                m_app_settings.mission_window = model.mission_window;
                save_settings();
                break;
        }
    }
}

namespace {

/// The banner the human chose for a scenario: the first human takes it, the player who had it the
/// human's old one.
void give_chosen_banner(sim::World& world, std::optional<sim::BannerId> banner) {
    if (!banner) {
        return;
    }
    const sim::PlayerId human = sim::first_human_player(world);
    if (world.player(human) != nullptr) {
        (void)sim::take_banner(world, human, *banner);
    }
}

}  // namespace

annokit::core::Status MapViewer::load_game(const std::filesystem::path& path, const sim::Rules* rules,
                                           std::optional<sim::BannerId> banner, bool new_start) {
    finish_save();  // "continue" right after an autosave loads the file it wrote
    if (m_session && m_session->ended()) {
        end_session();  // one that ended in its game stood only to show the game
    }
    if (m_session) {
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported,
                                         "no other game while a multiplayer game runs");
    }
    if (m_sound) {
        m_sound->prefill();  // the frames stand still while the game loads
    }
    // Peek the save's season from its header (< 0.2 ms) so background graphics preparation overlaps
    // reading and decompressing the savegame, without disturbing m_graphics until adopt_state().
    bool hinted_for_load = false;
    if (!new_start) {
        if (const auto target = peek_save_season(path)) {
            const bool need_restart =
                !m_preloader || m_preload_season != target->first || (target->second && !m_preload_fade);
            const auto cur_zoom = static_cast<std::size_t>(m_camera.view().zoom);
            const bool cur_ready = m_graphics[cur_zoom] && m_graphics[cur_zoom]->graphics.season == target->first &&
                                   (!target->second || !m_graphics[cur_zoom]->graphics.season_fade.previous.empty());
            if (need_restart && !cur_ready) {
                start_preloading_for(target->first, target->second, true);
                hinted_for_load = true;
            }
        }
    }
    std::size_t warnings = 0;
    auto loaded = read_world(path, &warnings, new_start ? std::optional<std::uint64_t>(start_seed()) : std::nullopt);
    if (!loaded) {
        if (hinted_for_load) {
            m_preload_hinted = false;
        }
        return loaded.error();
    }
    sim::World* world = &loaded->world;
    give_chosen_banner(*world, banner);
    m_pending_load.reset();
    if (std::vector<sim::PlayerId> players = player_choice(*world); !players.empty()) {
        // The game does not know this person: they choose their player first. The game behind the
        // question stands still until then.
        std::vector<Hud::ChoiceOption> options;
        for (const sim::PlayerId id : players) {
            const sim::Player& p = world->players()[id];
            std::string text = player_name(p);
            if (const render::Banner* b = m_banners.get(p.banner)) {
                text += " (" + banner_name(b->id) + ")";
            }
            options.push_back(Hud::ChoiceOption{std::move(text), p.banner});
        }
        const std::size_t cancel = players.size();
        options.push_back(Hud::ChoiceOption{ui::tr("display.cancel"), std::nullopt});
        m_pending_load = PendingLoad{std::move(loaded).value(),
                                     path,
                                     rules != nullptr ? std::optional<sim::Rules>(*rules) : std::nullopt,
                                     warnings,
                                     std::move(players),
                                     options,
                                     m_hud && m_hud->menu_active()};
        if (m_hud) {
            m_hud->ask_choice(ui::tr("dialog.choose_player"), std::move(options), cancel);
        } else {
            finish_pending_load(0);
        }
        return annokit::core::Ok{};
    }
    if (auto replaced = replace_world(std::move(loaded->world), path, rules, std::move(loaded->mods)); !replaced) {
        if (hinted_for_load) {
            m_preload_hinted = false;
        }
        return replaced;
    }
    report_load_problems(warnings);
    return annokit::core::Ok{};
}

std::vector<sim::PlayerId> MapViewer::player_choice(const sim::World& world) const {
    const std::uint64_t own = net::player_verifier(m_app_settings.player_id);
    std::vector<sim::PlayerId> players = sim::human_players(world);
    const bool known =
        std::any_of(players.begin(), players.end(), [&](sim::PlayerId id) { return world.players()[id].owner == own; });
    if (own == 0 || players.size() < 2 || known) {
        return {};
    }
    return players;
}

void MapViewer::finish_pending_load(std::size_t option) {
    if (!m_pending_load) {
        return;
    }
    PendingLoad load = std::move(*m_pending_load);
    m_pending_load.reset();
    if (option >= load.players.size()) {  // "Cancel": the game behind the question goes on, or the main menu is back
        std::fprintf(stderr, "game not loaded, no player chosen: %s\n", annokit::core::path_to_utf8(load.path).c_str());
        if (load.from_menu) {
            m_hud->open_menu();
        }
        return;
    }
    const sim::PlayerId chosen = load.players[option];
    // From now on the game knows this person as the chosen player.
    sim::take_player(load.game.world, chosen, net::player_verifier(m_app_settings.player_id));
    if (auto replaced = replace_world(std::move(load.game.world), load.path, load.rules ? &*load.rules : nullptr,
                                      std::move(load.game.mods));
        !replaced) {
        m_events.notify(ui::tr("notice.load_failed", {ui::error_text(replaced.error(), "load")}), "notice.load_failed",
                        annokit::platform::ticks_ms());
        return;
    }
    report_load_problems(load.warnings);
    std::fprintf(stderr, "game loaded as player %u: %s\n", static_cast<unsigned>(chosen),
                 annokit::core::path_to_utf8(load.path).c_str());
    if (m_load_problems == 0) {
        const std::string file = annokit::core::path_to_utf8(load.path.filename());
        m_events.notify(ui::tr("notice.game_loaded", {ui::from_utf8(file)}), "notice.game_loaded " + file,
                        annokit::platform::ticks_ms());
    }
}

void MapViewer::load_package_scenarios() {
    std::vector<std::string> problems;
    m_package_scenarios = assets::load_package_scenarios(m_packages, problems);
    m_package_campaigns = assets::load_package_campaigns(m_packages, m_package_scenarios, problems);
    for (const std::string& p : problems) {
        std::fprintf(stderr, "mods: %s\n", p.c_str());
    }
}

annokit::core::Status MapViewer::start_package_scenario(const std::string& id, const sim::Rules* rules,
                                                        const std::string& campaign, std::uint8_t part,
                                                        std::optional<sim::BannerId> banner) {
    const assets::PackageScenario* scenario = assets::find_scenario(m_package_scenarios, id);
    if (scenario == nullptr) {
        return annokit::core::make_error(annokit::core::ErrorCode::NotFound, "no scenario " + id);
    }
    if (m_session) {
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported,
                                         "no other game while a multiplayer game runs");
    }
    std::size_t warning_count = 0;
    auto loaded = read_world(scenario->file, &warning_count, start_seed());
    if (!loaded) {
        return loaded.error();
    }
    sim::World* world = &loaded->world;
    std::vector<std::string> warnings = make_package_scenario(*world, *scenario);
    if (const assets::PackageCampaign* c = assets::find_campaign(m_package_campaigns, campaign)) {
        sim::World::CampaignPart state{c->id, part, {}};
        // What winning the part before left; nothing for the first part.
        std::optional<assets::CampaignCarry> carry;
        if (part > 0) {
            const std::filesystem::path file =
                data_folder() / "campaigns" / assets::campaign_carry_file(c->id, std::size_t{part} - 1);
            if (auto bytes = annokit::core::read_file(file)) {
                carry = assets::read_campaign_carry(*bytes);
            }
        }
        if (carry) {
            state.carried = std::move(carry->table);
            if (c->carry_money) {
                std::vector<sim::Player> players = world->players();
                for (sim::Player& p : players) {
                    if (p.role == sim::PlayerRole::Human) {
                        p.money = static_cast<std::int32_t>(
                            std::clamp<std::int64_t>(carry->money, std::numeric_limits<std::int32_t>::min(),
                                                     std::numeric_limits<std::int32_t>::max()));
                    }
                }
                world->set_players(std::move(players));
            }
        }
        world->set_campaign_part(std::move(state));
    }
    give_chosen_banner(*world, banner);
    // A game saved as the map: its scripts start anew, as in any new game.
    world->set_script_states({});
    for (const std::string& w : warnings) {
        std::fprintf(stderr, "warning: %s\n", w.c_str());
    }
    if (auto replaced = replace_world(std::move(loaded->world), scenario->file, rules, std::move(loaded->mods));
        !replaced) {
        return replaced;
    }
    report_load_problems(warning_count + warnings.size());
    return annokit::core::Ok{};
}

std::vector<std::string> MapViewer::make_package_scenario(sim::World& world,
                                                          const assets::PackageScenario& scenario) const {
    // A map saved into its package (the editor's "Save to a package") names the package as it was
    // before the map was written into it: the package of the scenario is the one installed.
    if (const auto& named = world.packages()) {
        std::vector<assets::ContentPackage> packages = *named;
        for (assets::ContentPackage& p : packages) {
            const auto it = std::find_if(m_packages.begin(), m_packages.end(),
                                         [&](const assets::ModPackage& m) { return m.id == p.id; });
            if (p.id == scenario.package && it != m_packages.end()) {
                p = it->content();
            }
        }
        world.set_packages(std::move(packages));
    }
    std::vector<std::string> warnings;
    sim::apply_package_scenario(world, scenario, ui::current_language(), &warnings);
    world.set_package_scenario(scenario.id);
    return warnings;
}

annokit::core::Result<MapViewer::SharedMods> MapViewer::mods_for(std::span<const assets::ContentPackage> wanted) const {
    if (std::ranges::equal(wanted, m_mods.packages)) {
        return SharedMods{};
    }
    std::vector<std::string> problems;
    const std::vector<assets::ModPackage> packages = assets::packages_for(known_packages(), wanted, problems);
    log_mod_problems(problems);
    if (assets::content_of(packages) == m_mods.packages) {
        return SharedMods{};
    }
    auto content = load_mod_content(m_game, m_app_settings.data_fixes && !m_options.original_data, packages);
    if (!content) {
        return content.error();
    }
    return std::make_shared<ModContent>(std::move(content).value());
}

annokit::core::Result<MapViewer::SharedMods> MapViewer::installed_mods() const {
    return mods_for(assets::content_of(m_packages));
}

void MapViewer::give_mod_content(sim::World& world, const SharedMods& mods) const {
    give_content(world, mods ? *mods : m_mods);
}

void MapViewer::swap_mods(ModContent& other) {
    std::swap(m_mods, other);
    m_buildings = m_mods.buildings;
    m_figures = m_mods.figures;
    assets::apply_figure_looks(m_figures, m_mods.figures, m_mods.rules.looks);
}

void MapViewer::show_mods(const ModRules& before, bool again) {
    if (m_hud) {
        m_hud->set_own_units(m_mods.rules.own_units);
        m_hud->set_own_ships(m_mods.rules.own_ships);
    }
    if (m_sound) {
        m_sound->set_package_music(m_mods.rules.music);
        m_sound->set_package_sounds(m_mods.rules.sounds);
    }
    if (again || before.images != m_mods.rules.images || before.redirects != m_mods.rules.redirects ||
        before.flags != m_mods.rules.flags) {
        // Other pictures: the zoom levels are made again with them.
        if (m_hud) {
            m_hud->forget_package_icons();  // a farm's button shows its field as the map does
        }
        reload_graphics();
    }
}

void MapViewer::use_game_packages(bool again) {
    std::vector<std::string> problems;
    const auto& wanted = m_state->world.packages();
    const std::vector<assets::ModPackage> known = known_packages();
    const std::vector<assets::ModPackage> used = wanted ? assets::packages_for(known, *wanted, problems) : m_packages;
    // Their catalogues first: the texts below are made in the language they give.
    std::vector<std::filesystem::path> locale_packages;
    for (const assets::ModPackage& package : used) {
        locale_packages.push_back(package.folder);
    }
    if (again || locale_packages != m_locale_packages) {
        m_locale_packages = std::move(locale_packages);
        if (m_language_applied) {
            apply_language();
        }
    }
    // The icons first: the messages and the build menu may name them.
    std::vector<assets::PackageIcon> icons = load_package_icons(used, problems);
    ui::set_package_arms(load_package_arms(used, icons, problems));
    ui::set_interface_sprites(load_package_interface(used, icons, !m_game.localized_root().empty(), problems));
    ui::set_package_icons(std::move(icons));
    if (m_hud) {
        m_hud->forget_package_icons();
    }
    m_messages = MessageTable();
    m_messages.load_mods(used, problems);
    if (m_video) {
        m_video->set_package_videos(m_messages.package_videos());
    }
    ui::set_build_menu(
        ui::load_build_menu_mods(ui::original_build_menu(), used, m_buildings, problems, m_mods.rules.own));
    if (m_hud) {
        show_templates();  // their icons are the menu's
    }
    try {
        std::vector<script::PackageScript> scripts = script::read_package_scripts(used, problems);
        // A package's scenario runs its own script after the packages'.
        if (const std::string& id = m_state->world.package_scenario(); !id.empty()) {
            const std::vector<assets::PackageScenario> scenarios = assets::load_package_scenarios(used, problems);
            if (const assets::PackageScenario* scenario = assets::find_scenario(scenarios, id)) {
                if (auto own = script::read_scenario_script(*scenario, problems)) {
                    scripts.push_back(std::move(*own));
                }
            } else {
                problems.push_back(id + ": the game's scenario is not installed; its script does not run");
            }
        }
        // A scenario of the editor carries its own script (section SLUA): it runs last, in a game
        // (the editor shows the world only).
        if (const std::string& own = m_state->world.scenario_script(); !own.empty() && !m_state->view_only) {
            scripts.push_back(
                script::PackageScript{std::string(script::kScenarioScript), own, std::string(script::kScenarioScript)});
        }
        m_state->use_scripts(std::move(scripts));
        m_scripts_failed = false;
    } catch (const std::bad_alloc&) {
        m_scripts_failed = true;
        problems.emplace_back("not enough memory for the scripts");
    }
    for (const std::string& p : problems) {
        std::fprintf(stderr, "mods: %s\n", p.c_str());
    }
    if (wanted) {
        std::string names;
        for (const assets::ContentPackage& p : assets::missing_packages(*wanted, assets::content_of(known))) {
            names += (names.empty() ? "" : ", ") + assets::package_label(p);
        }
        if (!names.empty()) {
            m_events.notify(ui::tr("notice.packages", {names}), "notice.packages " + names,
                            annokit::platform::ticks_ms());
        }
    }
}

ModsModel MapViewer::mods_model() const {
    using State = ModsModel::Entry::State;
    const std::filesystem::path mods = data_folder() / "mods";
    const std::vector<std::string>& off = m_app_settings.disabled_mods;
    // What load_mod_packages finds, here for why each package is not loaded (the log has it too).
    std::vector<std::string> ignored;
    std::vector<assets::PackageProblem> problems;
    const std::vector<assets::ModPackage> installed = assets::read_mod_packages(mods, ignored, &problems);
    const std::vector<assets::ModPackage> loadable = assets::order_packages(installed, ignored, off, &problems);
    ModsModel model;
    for (const assets::ModPackage& folder : assets::mod_packages(mods)) {
        const auto read = std::find_if(installed.begin(), installed.end(),
                                       [&](const assets::ModPackage& m) { return m.id == folder.id; });
        const assets::ModPackage& p = read != installed.end() ? *read : folder;
        ModsModel::Entry e;
        e.id = p.id;
        e.folder = p.folder;
        e.name = ui::from_utf8(p.name.empty() ? p.id : p.name);
        e.version = ui::from_utf8(p.version);
        e.description = ui::from_utf8(p.description);
        e.wanted = std::find(off.begin(), off.end(), p.id) == off.end();
        const auto problem = std::find_if(problems.begin(), problems.end(),
                                          [&](const assets::PackageProblem& m) { return m.package == p.id; });
        if (std::any_of(loadable.begin(), loadable.end(), [&](const assets::ModPackage& m) { return m.id == p.id; })) {
            e.state = State::On;
        } else if (!e.wanted) {
            e.state = State::Off;
        } else {
            e.state = State::Broken;
            if (problem != problems.end()) {
                e.short_problem = ModsMenu::short_problem_text(*problem);
                e.problem = ModsMenu::problem_text(*problem);
            }
        }
        model.entries.push_back(std::move(e));
    }
    for (const assets::ModPackage& p : m_cached_packages) {
        if (std::any_of(m_packages.begin(), m_packages.end(),
                        [&](const assets::ModPackage& m) { return m.content() == p.content(); })) {
            continue;  // the same files are among this computer's own
        }
        ModsModel::Entry e;
        e.id = p.id;
        e.folder = p.folder;
        e.name = ui::from_utf8(p.name.empty() ? p.id : p.name);
        e.version = ui::from_utf8(p.version);
        e.description = ui::from_utf8(p.description);
        e.state = State::Received;
        std::error_code ec;
        e.adoptable = !std::filesystem::exists(mods / annokit::core::path_from_utf8(p.id), ec) &&
                      !std::filesystem::exists(mods / annokit::core::path_from_utf8(p.id + ".zip"), ec);
        model.entries.push_back(std::move(e));
    }
    return model;
}

void MapViewer::reload_mods(bool again) {
    std::vector<std::string> problems;
    m_packages = assets::load_mod_packages(data_folder() / "mods", problems, m_app_settings.disabled_mods);
    for (const std::string& p : problems) {
        std::fprintf(stderr, "mods: %s\n", p.c_str());
    }
    load_package_scenarios();
    set_package_island_presets(logged_landscapes(m_packages));
    m_options.world.package_islands = logged_islands(m_packages);
    if (m_hud) {
        if (MainMenu* menu = m_hud->menu()) {
            menu->set_package_scenarios(m_package_scenarios, m_package_campaigns);
        }
    }
    // The packages' own buildings and figures go into tables without any, so that turning a package
    // on or off gives the same Ids again (docs/modding/own-buildings.md).
    auto content = load_mod_content(m_game, m_app_settings.data_fixes && !m_options.original_data, m_packages);
    if (!content) {
        std::fprintf(stderr, "mods: %s\n", content.error().message.c_str());
        return;
    }
    m_options.world.climates = content->rules.balance.climates;
    if (const std::string problem = own_content_problem(m_state->world, content->rules); !problem.empty()) {
        std::fprintf(stderr, "mods: the game shown needs its packages: %s\n", problem.c_str());
        if (again) {
            return;  // the running game goes on with what it has; the next one takes the new packages
        }
        // Packages are turned on and off in the main menu, where no game is running: the sea takes
        // the place of a game left there that the packages no longer fit.
        auto mods = std::make_shared<ModContent>(std::move(content).value());
        sim::World sea = sea_world(sim::World::kOriginalWidth, sim::World::kOriginalHeight, mods);
        if (const auto replaced = replace_world(std::move(sea), {}, nullptr, std::move(mods)); !replaced) {
            std::fprintf(stderr, "mods: %s\n", replaced.error().message.c_str());
        }
        return;
    }
    swap_mods(*content);
    apply_world_values(m_state->world);
    show_mods(content->rules, again);
}

void MapViewer::reload_packages() {
    if (m_session) {
        // Each computer of the game must draw on the same rules and scripts.
        m_events.notify(ui::tr("notice.reload_multiplayer"), "notice.reload_multiplayer",
                        annokit::platform::ticks_ms());
        return;
    }
    std::fprintf(stderr, "mods: reading the packages again\n");
    reload_mods(true);
    use_game_packages(true);
    m_events.notify(ui::tr("notice.packages_reloaded"), "notice.packages_reloaded", annokit::platform::ticks_ms());
}

std::string MapViewer::toggle_mod(const std::string& id) {
    std::vector<std::string>& off = m_app_settings.disabled_mods;
    std::vector<std::string> ignored;
    const std::vector<assets::ModPackage> installed = assets::read_mod_packages(data_folder() / "mods", ignored);
    const auto names = [&](std::span<const std::string> ids) {
        std::string list;
        for (const std::string& other : ids) {
            const auto p = std::find_if(installed.begin(), installed.end(),
                                        [&](const assets::ModPackage& m) { return m.id == other; });
            const std::string& name = p != installed.end() && !p->name.empty() ? p->name : other;
            list += (list.empty() ? "" : ", ") + ui::from_utf8(name);
        }
        return list;
    };
    const std::string name = names(std::span<const std::string>(&id, 1));
    std::string notice;
    if (std::erase(off, id) > 0) {
        // On, and with it what it needs: the load order puts them before it.
        const std::vector<std::string> with = assets::dependencies_to_turn_on(installed, id, off);
        for (const std::string& other : with) {
            std::erase(off, other);
        }
        if (!with.empty()) {
            std::fprintf(stderr, "mods: %s turned on with what it needs\n", id.c_str());
            notice = ui::tr("mods.turned_on_with", {name, names(with)});
        }
    } else {
        // Off; what needs it stays as the player set it, but is not loaded without it.
        off.push_back(id);
        std::vector<std::string> needing = assets::packages_needing(installed, id);
        std::erase_if(needing,
                      [&](const std::string& other) { return std::find(off.begin(), off.end(), other) != off.end(); });
        if (!needing.empty()) {
            notice = ui::tr("mods.turned_off_with", {name, names(needing)});
        }
    }
    save_settings();
    reload_mods();
    return notice;
}

std::string MapViewer::open_mods_folder() {
    const std::filesystem::path folder = data_folder() / "mods";
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);  // a new install has none yet
    const std::string url = file_url(folder);
    if (ec || !SDL_OpenURL(url.c_str())) {
        const std::string why = ec ? ec.message() : SDL_GetError();
        std::fprintf(stderr, "mods: cannot open %s: %s\n", url.c_str(), why.c_str());
        return ui::tr("mods.open_folder_failed", {ui::from_utf8(annokit::core::path_to_utf8(folder))});
    }
    return {};
}

std::string MapViewer::adopt_mod(const std::filesystem::path& folder) {
    const auto cached = std::find_if(m_cached_packages.begin(), m_cached_packages.end(),
                                     [&](const assets::ModPackage& p) { return p.folder == folder; });
    if (cached == m_cached_packages.end()) {
        return {};
    }
    const std::string name = ui::from_utf8(cached->name.empty() ? cached->id : cached->name);
    const auto adopted = assets::adopt_package(data_folder() / "mods", *cached);
    if (!adopted) {
        std::fprintf(stderr, "mods: %s\n", adopted.error().message.c_str());
        return ui::tr("mods.adopt_failed", {name, ui::error_text(adopted.error(), "mods")});
    }
    std::fprintf(stderr, "mods: %s added to the mods folder\n", cached->id.c_str());
    std::erase(m_app_settings.disabled_mods, cached->id);
    save_settings();
    reload_mods();
    return ui::tr("mods.adopted", {name});
}

std::vector<assets::ModPackage> MapViewer::known_packages() const {
    std::vector<assets::ModPackage> known = m_packages;
    known.insert(known.end(), m_cached_packages.begin(), m_cached_packages.end());
    return known;
}

void MapViewer::report_load_problems(std::size_t warnings) {
    m_load_problems = warnings + (m_state->simulation.state_damaged() ? 1 : 0);
    if (m_load_problems != 0) {
        const std::string count = std::to_string(m_load_problems);
        m_events.notify(ui::tr("notice.load_problems", {count}), "notice.load_problems " + count,
                        annokit::platform::ticks_ms());
    }
}

void MapViewer::log_world_notes(const std::vector<std::string>& notes) {
    for (const std::string& n : notes) {
        std::fprintf(stderr, "new world: %s\n", n.c_str());
    }
}

std::uint64_t MapViewer::start_seed() const {
    if (m_options.fixed_seed) {
        return m_options.world.seed;
    }
    std::random_device device;
    return (std::uint64_t{device()} << 32U) | device();
}

annokit::core::Result<MapViewer::LoadedGame> MapViewer::read_saved(std::span<const std::uint8_t> bytes,
                                                                   std::vector<std::string>& warnings,
                                                                   GamePackages packages) const {
    const std::vector<assets::ContentPackage> installed = assets::content_of(m_packages);
    SharedMods mods;
    std::string problem;
    annokit::core::Result<sim::World> world = annokit::core::make_error(annokit::core::ErrorCode::NotFound, "no game");
    const auto read = [&] {
        const ModContent& with = mods ? *mods : m_mods;
        warnings.clear();
        world = sim::read_game(bytes, with.buildings, &warnings, &with.figures);
        problem = world ? own_content_problem(*world, with.rules) : std::string();
    };
    if (packages == GamePackages::Installed) {
        auto own = mods_for(installed);
        if (!own) {
            return own.error();
        }
        mods = std::move(own).value();
    }
    read();
    // The tables of the packages the game names, in its order: where the ones at hand do not fit
    // it, and always for a game that every computer must play alike.
    std::optional<std::vector<assets::ContentPackage>> named = world ? world->packages() : sim::saved_packages(bytes);
    if (!named && packages == GamePackages::OfGame) {
        named = installed;
    }
    if (named && *named != (mods ? mods->packages : m_mods.packages) &&
        (!world || !problem.empty() || packages == GamePackages::OfGame)) {
        auto of_game = mods_for(*named);
        if (!of_game) {
            return of_game.error();
        }
        mods = std::move(of_game).value();
        read();
    }
    if (!world) {
        return world.error();
    }
    if (!problem.empty()) {
        return annokit::core::make_error(annokit::core::ErrorCode::NotFound, "savegame: " + problem);
    }
    return LoadedGame{std::move(world).value(), std::move(mods)};
}

annokit::core::Result<MapViewer::LoadedGame> MapViewer::read_world(const std::filesystem::path& path,
                                                                   std::size_t* warning_count,
                                                                   std::optional<std::uint64_t> new_start_seed,
                                                                   GamePackages packages) const {
    auto bytes = annokit::core::read_file(path);
    if (!bytes) {
        return bytes.error();
    }
    sim::WorldStart start = m_options.world;
    if (new_start_seed) {
        start.seed = *new_start_seed;
        std::fprintf(stderr, "scenario start: seed %llu\n", static_cast<unsigned long long>(start.seed));
    }
    std::vector<std::string> warnings;
    std::vector<std::string> world_notes;
    annokit::core::Result<sim::World> world = annokit::core::make_error(annokit::core::ErrorCode::NotFound, "no game");
    SharedMods mods;
    if (sim::is_open1602_save(*bytes)) {
        auto loaded = read_saved(*bytes, warnings, packages);
        if (!loaded) {
            return loaded.error();
        }
        mods = std::move(loaded->mods);
        if (new_start_seed) {
            // The file carries the generators and the settings as they stood when it was written: a
            // new start draws its own, as one of the original's files does (load_world), and takes
            // the rules chosen for it.
            sim::begin_new_start(loaded->world, start.seed);
        }
        // A scenario that makes its islands or crops when the game starts (ADR 0013).
        world = sim::start_scenario(std::move(loaded->world), m_game, mods ? mods->buildings : m_buildings, start,
                                    &world_notes);
    } else {
        auto file = assets::ChunkFile::from_bytes(std::move(bytes).value());
        if (!file) {
            return file.error();
        }
        auto own = installed_mods();
        if (!own) {
            return own.error();
        }
        mods = std::move(own).value();
        world = sim::load_world(*file, mods ? mods->buildings : m_buildings, m_game, &warnings, start);
        if (world) {
            give_mod_content(*world, mods);  // the original's files have none of their own
        }
    }
    if (!world) {
        return world.error();
    }
    for (const auto& w : warnings) {
        std::fprintf(stderr, "warning: %s\n", w.c_str());
    }
    log_world_notes(world_notes);
    if (warning_count != nullptr) {
        *warning_count = warnings.size();
    }
    return LoadedGame{std::move(world).value(), std::move(mods)};
}

std::unique_ptr<GameState> MapViewer::make_state(sim::World world, const sim::Rules& rules, bool view_only) {
    if (!world.saved_rules() && !view_only) {
        // A new game, or one from a file of the original: the rule's values under the mods'. Not
        // the editor's document (view only): a map keeps the packages' values alone, and the game
        // started from it takes the rules chosen then.
        sim::Balance balance = world.balance();
        sim::add_building_values(balance, sim::rule_building_values(rules));
        sim::add_figure_values(balance, sim::rule_figure_values(rules));
        world.set_balance(balance);
    }
    apply_world_values(world);
    if (view_only) {
        return std::make_unique<GameState>(std::move(world), m_buildings, m_figures, rules,
                                           sim::Simulation::ViewOnly{});
    }
    // A new game takes the rules of a new start; a saved one keeps its own (Simulation).
    const sim::Rules chosen = world.saved_rules() ? rules : rules.started();
    return std::make_unique<GameState>(std::move(world), m_buildings, m_figures, chosen);
}

annokit::core::Status MapViewer::replace_world(sim::World world, const std::filesystem::path& source,
                                               const sim::Rules* rules, SharedMods mods) {
    // The new game is built whole before anything of the old one goes: if memory runs out on the
    // way, the old game goes on.
    std::unique_ptr<GameState> next;
    // The old game's tables and building values come back if the new one does not start.
    const auto keep_old = [&] {
        if (mods) {
            swap_mods(*mods);
        }
        if (m_state) {
            apply_world_values(m_state->world);
        }
    };
    try {
        if (mods) {
            swap_mods(*mods);
        }
        if (!m_session) {
            // Alone: the human player this person played before (also of a multiplayer game);
            // the computer plays the other people's.
            (void)sim::take_single_player(world, net::player_verifier(m_app_settings.player_id));
        }
        next = make_state(std::move(world), rules != nullptr ? *rules : m_options.rules);
    } catch (const std::bad_alloc&) {
        keep_old();
        return annokit::core::make_error(annokit::core::ErrorCode::PlatformError, "not enough memory for the game");
    } catch (const std::exception& e) {
        keep_old();
        return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                         std::string("the game could not start: ") + e.what());
    }
    adopt_state(std::move(next), source, mods.get());
    return annokit::core::Ok{};
}

void MapViewer::adopt_state(std::unique_ptr<GameState> next, const std::filesystem::path& source,
                            const ModContent* mods_before) {
    // Another game than the test game: the editor still waits (the menu's "Editor" leads back to
    // it), the key of the test game no longer leads there.
    if (m_test_play) {
        m_test_play->running = false;
    }
    if (m_editor && !next->view_only) {
        // A game takes the editor's place: its document edits the world that goes now.
        m_editor.reset();
        m_editor_pending.reset();
        m_input->set_editor(false);
        if (m_hud) {
            m_hud->set_editing(false);
        }
    }
    // What belongs to the old game goes: videos, selection, orders waiting for an answer, tools.
    m_video->reset();
    m_events.reset_game();
    m_quit_pending = false;
    m_input->reset_game();
    m_ship_trail = render::ShipTrail{};
    m_tick_fraction = 1.0;
    m_tool.set_mode(BuildTool::Mode::Off);
    // Another game: nothing changed hands. The host's new game would otherwise be compared with
    // the one shown behind the lobby, whose people the computer plays in the new game.
    m_session_roles.clear();
    m_state = std::move(next);
    if (mods_before != nullptr) {
        show_mods(mods_before->rules, false);
    }
    m_campaign_part = source.empty() || m_state->view_only ? std::nullopt : campaign_part_of(source);
    if (!m_campaign_part && !source.empty() && !m_state->view_only) {
        // A savegame: the part whose file the game id came from.
        if (const auto folder = m_game.resolve("Szenes")) {
            const std::uint32_t id = sim::game_identity(m_state->world).game_id;
            const auto [known, first] = m_campaign_parts.try_emplace(id);
            if (first) {
                known->second = campaign_part_by_game_id(*folder, id);
            }
            m_campaign_part = known->second;
        }
    }
    use_game_packages();
    m_command_sink.set_simulation(&m_state->simulation);
    m_options.scenario = source;
    m_title_real_ms = 0;  // loading took real time the game did not run: no "too slow" for it
    m_autosave.restart(m_state->simulation.game_time_ms());
    warn_if_state_damaged();
    m_state->simulation.offer_names(m_city_names, m_ship_names);  // a saved game keeps its own
    m_state->simulation.set_tick_observer(
        [this](const sim::World& now) { m_ambient.tick(now, m_buildings, m_figures); });
    // In a multiplayer game the slot the host gave this computer (kNoPlayer: watching); nobody in
    // the editor's world. Alone with no human still in the game: watching too.
    m_local_player = m_state->view_only ? sim::kNoPlayer
                     : m_session        ? m_session->local_seat()
                                        : sim::playing_human(m_state->world);
    m_veil.set(&m_state->simulation.vision(), m_local_player);  // the islands known now show at once
    if (m_local_player < m_state->world.unit_groups().size()) {
        m_input->restore_groups(m_state->world.unit_groups()[m_local_player]);
    }
    m_building_figures = render::collect_building_figures(m_state->world, m_buildings, m_figures);
    m_production_phases.clear();
    m_stock_notes.clear();
    m_soldiers.reset(m_state->world, m_buildings, m_figures);
    m_walkers = render::WalkerFigures{};
    m_carts = render::CartFigures{};
    m_ambient = render::Ambient{1602, ambient_config()};
    m_ambient.tick(m_state->world, m_buildings, m_figures);
    m_combat.reset();
    m_effects.clear();
    m_player_figures = sim::PlayerFigures{};
    m_figures_ms = 0;
    if (m_hud) {
        m_hud->set_game(m_state->simulation, m_buildings, m_figures, m_local_player);
        m_hud->reset_game();
        // The tutorial: the chapter of the settings, its window open,
        // its speech once at the start. Not saved: a loaded tutorial
        // game starts its chapter again.
        if (m_state->world.game_settings().tutorial && !m_session && !m_state->view_only) {
            const std::uint8_t chapter = m_app_settings.tutorial_chapter;
            m_hud->set_tutorial(chapter);
            m_hud->options_model().mission_window = true;
            if (m_sound) {
                m_sound->speak(Tutorial::speech(chapter), 1);
            }
        }
    }
    m_camera.set_world_size(m_state->world.width(), m_state->world.height());
    m_camera.center_on(home_tile());
    drop_other_seasons();
}

namespace {

/// The world of a new endless game: from `seed`, the original's maps or one of its own.
void endless_world(sim::NewGameOptions& o, const sim::WorldStart& base, const EndlessSetup& setup, std::uint64_t seed) {
    o.world = base;
    o.world.seed = seed;
    o.layout = sim::layout_for_seed(o.world.seed);
    o.world.guarantee_resources = setup.rules.guarantee_resources;
    o.world.climate_crops = setup.rules.climate_crops;
    o.world.big_ore_veins = setup.rules.big_ore_veins;
    if (setup.own_world) {
        sim::WorldSettings custom = setup.world_settings();
        custom.players = static_cast<std::uint8_t>(std::min<std::size_t>(custom.players, sim::kMaxPlayers));
        o.custom = custom;
    }
}

}  // namespace

GameSettingsMenu::PreviewMaker MapViewer::preview_maker(bool multiplayer) const {
    // Copies: the preview is made on a thread of its own while the game's tables may change.
    return
        [game = m_game, buildings = std::make_shared<const assets::BuildingTable>(m_buildings), base = m_options.world,
         multiplayer](const EndlessSetup& setup, std::uint8_t level, GameSettingsMenu::PreviewStop stop) {
            auto texts = assets::TextTable::load(game);
            if (!texts) {
                return annokit::core::Result<sim::WorldPreview>(texts.error());
            }
            sim::NewGameOptions o;
            o.difficulty = std::min<std::uint8_t>(level, sim::NewGameOptions::kDifficulties - 1);
            endless_world(o, base, setup, setup.world_seed);
            o.world.stop = std::move(stop);
            o.multiplayer = multiplayer;  // a multiplayer game's level (start_hosted_game)
            return sim::preview_world(game, *buildings, *texts, o);
        };
}

annokit::core::Status MapViewer::start_endless(std::uint8_t level, sim::BannerId banner, const std::string& name,
                                               const EndlessSetup& setup) {
    if (m_session && m_session->ended()) {
        end_session();  // one that ended in its game stood only to show the game
    }
    if (m_session) {
        return annokit::core::make_error(annokit::core::ErrorCode::Unsupported,
                                         "no other game while a multiplayer game runs");
    }
    auto texts = assets::TextTable::load(m_game);
    if (!texts) {
        return texts.error();
    }
    // What the original rolls with rand() (map layout, start of the island table) and the game id
    // from the clock.
    std::random_device device;
    sim::NewGameOptions o;
    o.difficulty = std::min<std::uint8_t>(level, sim::NewGameOptions::kDifficulties - 1);
    // The level's file knows the original's four colours: a further one comes after the start.
    const bool further = banner >= sim::kOriginalPlayers;
    o.colour = further ? 0 : static_cast<std::uint8_t>(banner);
    o.name = name;
    // The world the islands' page showed, else a new one.
    const std::uint64_t seed = setup.world_seed != 0 ? setup.world_seed : (std::uint64_t{device()} << 32U) | device();
    endless_world(o, m_options.world, setup, seed);
    const std::time_t now = std::time(nullptr);
    if (const std::tm* t = std::localtime(&now)) {
        o.game_id =
            sim::new_game_id(static_cast<std::uint32_t>(t->tm_year + 1900), static_cast<std::uint32_t>(t->tm_mon + 1),
                             static_cast<std::uint32_t>(t->tm_mday), static_cast<std::uint32_t>(t->tm_hour),
                             static_cast<std::uint32_t>(t->tm_min), device());
    }
    std::vector<std::string> notes;
    auto mods = installed_mods();
    if (!mods) {
        return mods.error();
    }
    auto world = sim::start_new_game(m_game, *mods ? (*mods)->buildings : m_buildings, *texts, o, &notes);
    if (!world) {
        return world.error();
    }
    give_mod_content(*world, *mods);
    log_world_notes(notes);
    if (further) {
        // A computer with that colour takes the human's, and the name of its new colour.
        if (const auto other = sim::take_banner(*world, sim::first_human_player(*world), banner)) {
            if (sim::Player* p = world->player(*other); p != nullptr && p->role == sim::PlayerRole::Computer) {
                p->name = colour_player_name(p->banner, texts->section("PLAYCOL"));
            }
        }
    }
    name_more_players(*world);
    return replace_world(std::move(world).value(), {}, &setup.rules, std::move(mods).value());
}

void MapViewer::apply_menu() {
    if (m_hud && m_hud->end_screen_active()) {
        if (const auto choice = m_hud->take_end_choice()) {
            m_hud->close_end_screen(*choice);
            const bool multiplayer = std::exchange(m_left_multiplayer, false) || m_session != nullptr;
            // A test game of the editor's map ends back in the editor, as its quit key does.
            if (*choice != EndScreen::Choice::Resume && m_test_play && m_test_play->running) {
                editor_end_test_play();
                return;
            }
            // To the menus: out of a multiplayer game too, as "Ende" in the settings does, and
            // without the game's voice messages.
            if (*choice != EndScreen::Choice::Resume && m_session) {
                end_session();
            }
            if (*choice != EndScreen::Choice::Resume && m_sound) {
                m_sound->stop_voices();
            }
            // "Neues Spiel": where the next game of the same kind is chosen.
            if (*choice == EndScreen::Choice::NewGame && m_hud->menu() != nullptr) {
                if (multiplayer) {
                    open_multiplayer_menu();
                } else {
                    m_hud->menu()->open_scenarios();
                }
            }
        }
        return;
    }
    MainMenu* menu = m_hud ? m_hud->menu() : nullptr;
    if (menu == nullptr) {
        return;
    }
    apply_updates(*menu);
    if (m_hud->multiplayer_open()) {
        apply_multiplayer_menu();
        return;
    }
    if (const auto display = m_hud->take_display_change()) {
        apply_display(*display);  // the window "Einstellungen" over the main menu
    }
    apply_installation();
    for (const OptionsEvent& e : m_hud->take_option_events()) {
        apply_sound_option(e);  // its tab "Sound"; without a game the others have nothing to act on
    }
    if (m_input) {
        m_input->update_key_settings();
    }
    // Only when they changed: a copy of thousands of names each frame costs (FB-15).
    if (menu != m_slots_menu || m_slots_shown != m_slots_revision) {
        menu->set_slots(m_slots);
        m_slots_menu = menu;
        m_slots_shown = m_slots_revision;
    }
    for (const MenuEvent& e : m_hud->take_menu_events()) {
        annokit::core::Status started =
            annokit::core::make_error(annokit::core::ErrorCode::NotFound, "nothing started");
        switch (e.kind) {
            case MenuEvent::Kind::Quit:
                // The original quits at once (U-036).
                m_quit_pending = true;
                if (m_options.confirm) {
                    m_hud->ask(ui::tr("dialog.quit_anno"));
                } else {
                    Hud::Action yes{Hud::Action::Kind::Answer};
                    yes.step = 1;
                    apply_hud(yes);
                }
                continue;
            case MenuEvent::Kind::Credits:
                m_video->request(10, 0, false, false, true);
                continue;
            case MenuEvent::Kind::Intro:
                m_video->request(58, 0, false, true);
                continue;
            case MenuEvent::Kind::Multiplayer:
                open_multiplayer_menu();
                return;  // the rest belongs to the main menu, which is gone
            case MenuEvent::Kind::NewEndless: {
                const EndlessSetup setup = e.setup.value_or(m_app_settings.endless);
                started = start_endless(e.level, e.banner, e.name, setup);
                if (started && !(setup == m_app_settings.endless)) {
                    m_app_settings.endless = setup;
                    save_settings();
                }
                break;
            }
            case MenuEvent::Kind::Scenario:
                if (e.tutorial_chapter) {
                    // The chapter is a setting, as the original's "Tutornr": the game reads it.
                    m_app_settings.tutorial_chapter = *e.tutorial_chapter;
                    save_settings();
                    menu->set_tutorial_chapter(*e.tutorial_chapter);
                }
                started = e.package_scenario.empty()
                              ? load_game(e.path, e.setup ? &e.setup->rules : nullptr, e.scenario_banner, true)
                              : start_package_scenario(e.package_scenario, e.setup ? &e.setup->rules : nullptr,
                                                       e.package_campaign, e.level, e.scenario_banner);
                if (started && e.setup && !e.scenario_rules && !(e.setup->rules == m_app_settings.scenario.rules)) {
                    m_app_settings.scenario = *e.setup;
                    save_settings();
                }
                if (started && !e.name.empty()) {
                    // The stored name goes to the human.
                    m_command_sink.submit(sim::PlayerRename{m_local_player, e.name});
                }
                break;
            case MenuEvent::Kind::LoadSlot:
                started = load_game(slot_file(save_folder(), e.slot));
                break;
            case MenuEvent::Kind::ContinueLast:
                started = load_game(slot_file(save_folder(), kLastGameSlot));
                break;
            case MenuEvent::Kind::Display:
                m_hud->open_display(display_model());
                continue;
            case MenuEvent::Kind::Mods:
                menu->set_mods(mods_model());
                continue;
            case MenuEvent::Kind::Update:
                if (e.update) {
                    handle_update(*menu, *e.update);
                } else {
                    m_update_notice.clear();  // the screen was opened
                }
                if (!m_running) {
                    return;  // "Restart now"
                }
                continue;
            case MenuEvent::Kind::ToggleMod: {
                std::string notice = toggle_mod(e.name);
                ModsModel model = mods_model();
                model.notice = std::move(notice);
                menu->set_mods(std::move(model));
                continue;
            }
            case MenuEvent::Kind::AdoptMod: {
                std::string notice = adopt_mod(e.path);
                ModsModel model = mods_model();
                model.notice = std::move(notice);
                menu->set_mods(std::move(model));
                continue;
            }
            case MenuEvent::Kind::OpenModsFolder: {
                ModsModel model = mods_model();
                model.notice = open_mods_folder();
                menu->set_mods(std::move(model));
                continue;
            }
            case MenuEvent::Kind::Editor:
                if (m_test_play) {
                    editor_end_test_play();  // the editor that waits for its test game
                    return;
                }
                started = editor_sea(sim::World::kOriginalWidth, sim::World::kOriginalHeight);
                if (!started) {
                    break;
                }
                editor_offer_recovery();
                return;  // the editor took the menu's place
            case MenuEvent::Kind::NameEntered:
                // "Unter welcher Flagge wollt Ihr segeln?" and four more, one at random (Speech8
                // 107..115). The original speaks on entering the screen; Open1602 once the name is in.
                m_sound->speak(107, 5);
                continue;
        }
        if (!started) {
            // In the start dialog, where "Start" was clicked; error_text() also writes the log.
            const std::string why = ui::error_text(started.error(), "menu");
            menu->show_start_error(ui::tr("menu.start_failed", {why}));
            continue;
        }
        if (!e.name.empty() && e.name != m_app_settings.player_name) {
            m_app_settings.player_name = e.name;
            save_settings();
        }
        m_hud->close_menu();
        if (const auto a = m_hud->set_mode(Hud::kModeInfo)) {
            apply_hud(*a);
        }
        break;  // the rest belongs to the menu that is gone
    }
}

void MapViewer::load_cursors() {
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
        } else if (!m_cursors.set_image(shape, image->width, image->height, image->hot_x, image->hot_y, image->rgba)) {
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
    m_window->present();
    if (m_hud) {
        m_hud->next_frame();
    }
    draw_map_picture();
}

void MapViewer::quick_save() {
    if (m_test_play && m_test_play->running) {
        editor_end_test_play();  // a test game of the editor's map: its key leads back
        return;
    }
    const std::filesystem::path path = save_folder() / ("quicksave" + std::string(sim::kSaveExtension));
    const auto done = [this, file = annokit::core::path_to_utf8(path.filename())](const annokit::core::Status& status) {
        if (status) {
            m_events.notify(ui::tr("notice.game_saved", {ui::from_utf8(file)}), "notice.game_saved " + file,
                            annokit::platform::ticks_ms());
        } else {
            m_events.notify(ui::tr("notice.save_failed", {ui::error_text(status.error(), "save")}),
                            "notice.save_failed", annokit::platform::ticks_ms());
        }
    };
    if (const auto started = start_save(path, done); !started) {
        done(started);
    }
}

void MapViewer::quick_load() {
    const std::filesystem::path path = save_folder() / ("quicksave" + std::string(sim::kSaveExtension));
    const auto status = load_game(path);
    if (!status) {
        m_events.notify(ui::tr("notice.load_failed", {ui::error_text(status.error(), "load")}), "notice.load_failed",
                        annokit::platform::ticks_ms());
    } else if (m_load_problems == 0 && !m_pending_load) {  // else the note says what went wrong while loading
        // (or the game waits for its player: finish_pending_load says so)
        const std::string file = annokit::core::path_to_utf8(path.filename());
        m_events.notify(ui::tr("notice.game_loaded", {ui::from_utf8(file)}), "notice.game_loaded " + file,
                        annokit::platform::ticks_ms());
    }
}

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
    const std::time_t now = std::time(nullptr);
    char stamp[32] = "";
    if (const std::tm* local = std::localtime(&now)) {
        std::strftime(stamp, sizeof stamp, "-%Y%m%d-%H%M%S", local);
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

sim::GameOutcome MapViewer::local_outcome() const {
    const sim::Player* p = m_state->world.player(m_local_player);
    if (p != nullptr && p->won) {
        return sim::GameOutcome::Won;
    }
    if ((p != nullptr && p->status == sim::PlayerStatus::Defeated) || m_state->world.game_end()) {
        return sim::GameOutcome::Lost;
    }
    return sim::GameOutcome::Left;
}

std::size_t MapViewer::humans() const {
    std::size_t n = 0;
    for (const sim::Player& p : m_state->world.players()) {
        n += p.role == sim::PlayerRole::Human && p.status != sim::PlayerStatus::Absent ? 1U : 0U;
    }
    return n;
}

void MapViewer::preview_pipette(const BuildTool::Spot& spot) {
    const sim::World& world = m_state->world;
    const auto at = sim::building_at(world, m_buildings, spot.island, {spot.x, spot.y});
    // Not in the fog of war: the footprint would tell what stands there now.
    if (at && m_input->pipette_at(spot) != nullptr &&
        m_state->simulation.vision().remembered(world, m_local_player, spot.island, static_cast<std::uint32_t>(spot.x),
                                                static_cast<std::uint32_t>(spot.y)) == nullptr) {
        for (std::uint32_t j = 0; j < at->height; ++j) {
            for (std::uint32_t i = 0; i < at->width; ++i) {
                render::TileMark mark{
                    spot.island, static_cast<std::uint16_t>(at->origin.x + static_cast<std::int32_t>(i)),
                    static_cast<std::uint16_t>(at->origin.y + static_cast<std::int32_t>(j)), kCopyMark};
                mark.on_top = true;
                m_tile_marks.push_back(mark);
            }
        }
    }
    if (m_tool_status.empty()) {
        m_tool_status = ui::tr("build.pipette.select");
    }
}

void MapViewer::preview_move(const BuildTool::Spot& spot,
                             const std::function<void(std::uint16_t island, std::uint32_t x, std::uint32_t y)>& keep) {
    sim::World& world = m_state->world;
    const auto mark_tiles = [&](std::uint16_t island, const sim::MovablePiece& piece, assets::Rgba colour,
                                bool hatched) {
        for (std::uint32_t j = 0; j < piece.height; ++j) {
            for (std::uint32_t i = 0; i < piece.width; ++i) {
                render::TileMark mark{island, static_cast<std::uint16_t>(piece.origin.x + static_cast<std::int32_t>(i)),
                                      static_cast<std::uint16_t>(piece.origin.y + static_cast<std::int32_t>(j)),
                                      colour};
                mark.hatched = hatched;
                mark.on_top = true;
                m_tile_marks.push_back(mark);
            }
        }
    };
    const std::optional<BuildTool::MoveHand>& hand = m_tool.move_hand();
    if (!hand) {
        // What a click would pick up is tinted; what may not move says why.
        const sim::MovablePiece piece =
            sim::movable_at(world, m_buildings, m_local_player, spot.island, {spot.x, spot.y});
        if (piece.ok()) {
            mark_tiles(spot.island, piece, kCopyMark, false);
        } else if (piece.refusal != sim::MoveRefusal::Nothing && piece.refusal != sim::MoveRefusal::NoBuilding) {
            mark_tiles(spot.island, piece, render::kDragHatch, true);
            m_tool_status = ui::tr(move_refusal_key(piece.refusal));
        }
        if (m_tool_status.empty()) {
            m_tool_status = ui::tr("build.move.select");
        }
        return;
    }
    const auto order = m_tool.move_order(m_local_player, spot);
    const sim::MovablePiece piece = sim::movable_at(world, m_buildings, m_local_player, hand->island, hand->origin);
    if (!order || !piece.ok()) {
        return;
    }
    const sim::Rules& rules = m_state->simulation.rules();
    const bool pay = rules.moving == sim::Moving::Rebuild;
    const sim::BuildPlan plan = [&] {
        const SeenGround seen(world, m_state->simulation.vision(), m_local_player,
                              sim::move_build_order(piece, *order));
        return sim::plan_move(world, m_buildings, *order, pay);
    }();
    if (plan.items.size() != 1 || plan.items[0].type == nullptr) {
        return;
    }
    const sim::PlannedBuild& item = plan.items[0];
    m_pending_bill = pay ? plan.shown : sim::BuildBill{};
    if (plan.city != sim::MapCell::kNoCity) {
        m_pending_city.emplace(order->island, plan.city);
    }
    // The building leaves its old place, which shows its ground.
    sim::IslandMap& map = world.island(order->island).map;
    for (std::uint32_t j = 0; j < piece.height; ++j) {
        for (std::uint32_t i = 0; i < piece.width; ++i) {
            const auto x = static_cast<std::uint32_t>(piece.origin.x) + i;
            const auto y = static_cast<std::uint32_t>(piece.origin.y) + j;
            keep(order->island, x, y);
            map.restore_ground(x, y);
        }
    }
    const bool short_of_means = item.refusal == sim::BuildRefusal::Money || item.refusal == sim::BuildRefusal::Tools ||
                                item.refusal == sim::BuildRefusal::Wood || item.refusal == sim::BuildRefusal::Bricks ||
                                item.refusal == sim::BuildRefusal::Cannons;
    const bool blink_off = (annokit::platform::ticks_ms() / kShortOfMeansBlinkMs) % 2 == 1;
    std::uint32_t w = 1;
    std::uint32_t h = 1;
    sim::rotated_size(*item.type, item.rotation, w, h);
    bool inside = true;
    for (std::uint32_t j = 0; j < h; ++j) {
        for (std::uint32_t i = 0; i < w; ++i) {
            const std::int32_t tx = item.x + static_cast<std::int32_t>(i);
            const std::int32_t ty = item.y + static_cast<std::int32_t>(j);
            if (!map.contains(tx, ty)) {
                inside = false;
                continue;
            }
            if (!item.ok() && !short_of_means) {
                render::TileMark mark{order->island, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty),
                                      render::kDragHatch};
                mark.hatched = true;
                m_tile_marks.push_back(mark);
            }
        }
    }
    if (inside && (item.ok() || (short_of_means && !blink_off))) {
        for (std::uint32_t j = 0; j < h; ++j) {
            for (std::uint32_t i = 0; i < w; ++i) {
                keep(order->island, static_cast<std::uint32_t>(item.x) + i, static_cast<std::uint32_t>(item.y) + j);
                // Checkered yellow at its new place, as a building being placed.
                const sim::WorldIsland& isl = world.islands()[order->island];
                m_sprite_checker.tiles.emplace_back(isl.x + static_cast<std::uint32_t>(item.x) + i,
                                                    isl.y + static_cast<std::uint32_t>(item.y) + j);
            }
        }
        const sim::MapCell at = map.top(static_cast<std::uint32_t>(item.x), static_cast<std::uint32_t>(item.y));
        (void)map.build(*item.type, item.x, item.y, item.rotation, item.anim_phase, at.owner, at.city);
    }
    if (!item.ok()) {
        m_tool_status = refusal_text(item.refusal);
    } else if (pay) {
        const auto back = static_cast<std::int64_t>(piece.type->build_cost.money) * rules.refund_share() / 100;
        m_tool_status = ui::tr("build.move.cost", {std::to_string(plan.bill.money), std::to_string(back)});
    } else {
        m_tool_status = ui::tr("build.move.free");
    }
}

void MapViewer::update_blueprint_window() {
    const auto& at = m_hud->blueprint_open();
    if (!at) {
        (void)m_hud->take_blueprint_clicks();
        return;
    }
    const sim::World& world = m_state->world;
    const auto index = sim::blueprint_at(world, m_buildings, m_local_player, at->island, {at->x, at->y});
    BlueprintModel model;
    const sim::Blueprint* b = index ? &world.blueprints()[*index] : nullptr;
    if (b == nullptr || b->x != at->x || b->y != at->y) {
        m_hud->set_blueprint_model(model);  // built, removed or replaced: the window closes
        return;
    }
    model.valid = true;
    const assets::BuildingType* type = m_buildings.by_id(b->building);
    if (type != nullptr) {
        model.cost.add(type->build_cost);
        if (const ui::BuildCategory* c = ui::build_menu().category_of(type->id); c != nullptr && m_hud->texts()) {
            model.name = c->name(c->index_of(type->id).value_or(0), m_hud->texts()->section(c->names));
        }
    }
    const std::uint8_t city_index = sim::blueprint_city(world, *b);
    if (const sim::City* city = world.city(b->island, city_index)) {
        model.city = city->name;
    }
    model.city_count = static_cast<std::size_t>(std::ranges::count_if(world.blueprints(), [&](const sim::Blueprint& o) {
        return o.player == m_local_player && o.island == b->island && sim::blueprint_city(world, o) == city_index;
    }));
    model.city_cost = sim::blueprint_costs(world, m_buildings, m_local_player, b->island, city_index);
    model.automatic = sim::blueprint_auto(world, m_local_player, b->island, city_index);
    // What was clicked, as commands: they reach every computer of the game.
    std::vector<sim::Command> orders;
    for (const BlueprintWindow::Result r : m_hud->take_blueprint_clicks()) {
        sim::BlueprintOrder order;
        order.player = m_local_player;
        order.island = b->island;
        switch (r) {
            case BlueprintWindow::Result::Build:
                order.kind = sim::BlueprintOrder::Kind::Build;
                order.from = {b->x, b->y};
                order.to = order.from;
                break;
            case BlueprintWindow::Result::BuildCity:
                order.kind = sim::BlueprintOrder::Kind::Build;
                order.city = city_index;
                break;
            case BlueprintWindow::Result::Automatic:
                order.kind = sim::BlueprintOrder::Kind::Auto;
                order.city = city_index;
                order.on = !model.automatic;
                break;
            case BlueprintWindow::Result::Remove:
                order.kind = sim::BlueprintOrder::Kind::Remove;
                order.from = {b->x, b->y};
                order.to = order.from;
                break;
            case BlueprintWindow::Result::None:
            case BlueprintWindow::Result::Close:
                continue;
        }
        orders.emplace_back(std::move(order));
    }
    if (!orders.empty()) {
        m_input->submit_orders(std::move(orders), true);
    }
    m_hud->set_blueprint_model(std::move(model));
}

TemplateStore& MapViewer::template_store() {
    if (!m_templates) {
        m_templates.emplace(data_folder() / "templates");
        m_templates->load();
    }
    return *m_templates;
}

void MapViewer::show_templates() {
    TemplatesModel model;
    for (const BuildTemplate& t : template_store().all()) {
        TemplateEntry& e = model.entries.emplace_back(template_entry(t.name, t.layout, m_buildings));
        e.icon = template_icon(t, ui::build_menu(), m_buildings);
        e.icon_chosen = t.icon != 0 && e.icon == t.icon;
    }
    if (const auto& layout = m_tool.layout(); layout && m_tool.mode() == BuildTool::Mode::Copy) {
        model.piece = template_entry({}, *layout, m_buildings);
    }
    m_hud->set_templates_model(std::move(model));
}

void MapViewer::open_templates() {
    if (!m_hud) {
        return;
    }
    template_store().load();  // another game may have saved some meanwhile
    show_templates();
    m_hud->open_templates();
}

void MapViewer::save_template() {
    if (!m_hud || m_hud->menu_active()) {
        return;
    }
    if (m_tool.mode() != BuildTool::Mode::Copy || !m_tool.layout()) {
        open_templates();  // nothing in hand: what there is to take
        return;
    }
    TemplateStore& store = template_store();
    store.load();
    show_templates();
    m_hud->open_template_save(store.next_name());
}

void MapViewer::take_template(std::size_t index) {
    const std::vector<BuildTemplate>& all = template_store().all();
    if (index >= all.size()) {
        return;
    }
    if (m_hud->mode() != Hud::kModeBuild) {
        if (const auto rearm = m_hud->set_mode(Hud::kModeBuild)) {
            apply_hud(*rearm);
        }
    }
    if (m_tool.hold_layout(all[index].layout)) {
        m_hud->show_tool_in_build_menu(BuildPanel::Tool::Copy);
        m_input->drop_units();
        m_hud->close_templates();  // the map is free for placing it
    } else {
        notify(ui::tr("template.unknown"), "template holds nothing this game knows");
    }
}

void MapViewer::update_template_window() {
    // Saving closes the window before its request comes here: what was asked counts all the same.
    bool changed = false;
    for (const TemplateRequest& r : m_hud->take_template_requests()) {
        TemplateStore& store = template_store();
        switch (r.kind) {
            case TemplateRequest::Kind::Save:
                if (const auto& layout = m_tool.layout(); layout && m_tool.mode() == BuildTool::Mode::Copy) {
                    if (store.add(r.name, *layout)) {
                        notify(ui::tr("template.saved", {r.name}), "template saved");
                        changed = true;
                        // Said over the copy tool's costs, which the status line shows meanwhile.
                        m_notice_over_tool_until = annokit::platform::ticks_ms() + kNoticeOverToolMs;
                    } else {
                        notify(ui::tr("template.failed"), "template not saved");
                    }
                }
                break;
            case TemplateRequest::Kind::Rename:
                if (!store.rename(r.index, r.name)) {
                    notify(ui::tr("template.failed"), "template not renamed");
                }
                changed = true;
                break;
            case TemplateRequest::Kind::Icon:
                if (!store.set_icon(r.index, r.icon)) {
                    notify(ui::tr("template.failed"), "template's icon not saved");
                }
                changed = true;
                break;
            case TemplateRequest::Kind::Remove:
                (void)store.remove(r.index);
                changed = true;
                break;
            case TemplateRequest::Kind::Take:
                take_template(r.index);
                break;
        }
    }
    if (changed) {
        show_templates();
    }
}

void MapViewer::check_end_screen(std::uint64_t now) {
    if (!m_hud) {
        return;
    }
    const auto outcome = m_events.end_screen_due(now, m_video->busy(), m_state->simulation.paused());
    // Never in the tutorial (mission 0): it goes on.
    if (!outcome || sim::game_identity(m_state->world).mission_number == 0) {
        return;
    }
    show_end_screen(*outcome, false);
}

void MapViewer::show_end_screen(sim::GameOutcome outcome, bool view_only, bool every_player) {
    if (!m_hud) {
        return;
    }
    if (!view_only) {
        m_events.end_screen_shown();
    }
    m_hud->open_end_screen(sim::end_screen_summary(m_state->world, m_buildings, m_local_player, outcome), view_only,
                           every_player);
}

bool MapViewer::live_rating() const {
    // The sheets of a running game whose every player can be chosen go on with the game
    // (EndScreen::choosing): a spectator's alone too, a multiplayer game's always.
    return m_hud && m_hud->end_screen_active() && m_hud->end_screen().view_only() && m_hud->end_screen().choosing();
}

void MapViewer::refresh_rating(std::uint64_t now) {
    // Once a second, as the info panel's figures.
    if (!live_rating() || (now < m_rating_ms + 1000 && now >= m_rating_ms)) {
        return;
    }
    m_rating_ms = now;
    m_hud->refresh_end_screen(
        sim::end_screen_summary(m_state->world, m_buildings, m_local_player, m_hud->end_screen().summary().outcome));
}

sim::GameIdentity MapViewer::game_identity() const {
    sim::GameIdentity game = sim::game_identity(m_state->world);
    // The campaign and part as the menu has them, not the file's header (campaign_part_of); a
    // savegame exported as .gam and loaded again keeps no header, only the game id.
    if (m_campaign_part) {
        game.campaign = m_campaign_part->campaign;
        game.ranking = m_campaign_part->part;
    }
    // A test game of the editor counts for no list either.
    game.edited = game.edited || (m_test_play && m_test_play->running);
    return game;
}

void MapViewer::update_high_scores(sim::PlayerId defeated) {
    const sim::GameIdentity game = game_identity();
    const std::filesystem::path name = high_score_file(game, m_campaign_labels, humans() > 1);
    if (name.empty()) {
        return;
    }
    // Open1602's own list in the data folder; the first line starts from the original's (only read).
    const std::filesystem::path own = data_folder() / "scores" / name;
    auto bytes = annokit::core::read_file(own);
    if (!bytes) {
        const std::u8string relative = (std::filesystem::path(u8"Szenes") / name).generic_u8string();
        if (const auto original = m_game.resolve(std::string(relative.begin(), relative.end()))) {
            bytes = annokit::core::read_file(*original);
        }
    }
    std::vector<assets::HighScore> scores;
    if (bytes) {
        scores =
            assets::parse_high_scores(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
    }
    bool changed = false;
    for (std::size_t i = 0; i < m_state->world.players().size(); ++i) {
        const sim::Player& p = m_state->world.players()[i];
        const auto id = static_cast<sim::PlayerId>(i);
        if (p.role != sim::PlayerRole::Human || (p.status != sim::PlayerStatus::Playing && id != defeated)) {
            continue;  // computers never enter the list
        }
        assets::HighScore entry;
        entry.name = p.name;
        entry.points = sim::player_score(m_state->world, m_buildings, id);
        entry.stars = game.ranking == sim::GameIdentity::kNone ? 0 : game.ranking;
        entry.game_id = game.game_id;
        changed = assets::insert_high_score(scores, std::move(entry)).has_value() || changed;
    }
    if (!changed) {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(own.parent_path(), ec);
    const std::string text = assets::write_high_scores(scores);
    const auto* data = reinterpret_cast<const std::uint8_t*>(text.data());
    if (auto status = annokit::core::write_file_atomic(own, std::span<const std::uint8_t>(data, text.size()));
        !status) {
        std::fprintf(stderr, "high scores: %s\n", status.error().message.c_str());
    }
}

void MapViewer::record_progress() {
    const sim::Player* local = m_state->world.player(m_local_player);
    if (local == nullptr || !local->won || humans() != 1) {
        return;
    }
    // Open1602 keeps it in its own file instead of Game.dat.
    const std::filesystem::path file = data_folder() / "progress.cfg";
    assets::CampaignProgress progress;
    if (auto bytes = annokit::core::read_file(file)) {
        progress =
            assets::parse_progress(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
    }
    if (const auto& part = m_state->world.campaign_part()) {
        record_campaign_part(progress, *part);
    }
    const sim::GameIdentity game = game_identity();
    if (progress.ends_campaigns(game.campaign, game.ranking, game.mission_number)) {
        m_video->follow(assets::kCampaignsEndVideo);  // after the success video, whatever the switches
    }
    if (progress.record_win(game.campaign, game.ranking, game.mission_number) || m_state->world.campaign_part()) {
        const std::string text = assets::write_progress(progress);
        const auto* data = reinterpret_cast<const std::uint8_t*>(text.data());
        if (auto status = annokit::core::write_file_atomic(file, std::span<const std::uint8_t>(data, text.size()));
            !status) {
            std::fprintf(stderr, "progress: %s\n", status.error().message.c_str());
        }
    }
}

void MapViewer::record_campaign_part(assets::CampaignProgress& progress, const sim::World::CampaignPart& part) {
    progress.record_package_win(part.campaign, part.part);
    assets::CampaignCarry carry;
    if (const sim::Player* local = m_state->world.player(m_local_player)) {
        carry.money = local->money;
    }
    if (sim::ScriptHost* scripts = m_state->simulation.scripts()) {
        for (sim::ScriptState& s : scripts->save_states()) {
            // The part's script keeps the table: the scenario's own, or the one saved in its map.
            if (!s.campaign.empty()) {
                carry.table = std::move(s.campaign);
            }
        }
    }
    const std::filesystem::path file =
        data_folder() / "campaigns" / assets::campaign_carry_file(part.campaign, part.part);
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    if (auto status = annokit::core::write_file_atomic(file, assets::write_campaign_carry(carry)); !status) {
        std::fprintf(stderr, "campaign: %s\n", status.error().message.c_str());
    }
}

}  // namespace o1602::app
