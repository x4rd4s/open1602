// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer: draws a frame: the map, the build preview, marks and what lies over the map.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <tuple>
#include <utility>

#include "fertility_view.hpp"
#include "map_viewer.hpp"
#include "tile_status.hpp"

#include "annokit/core/file.hpp"

#include "o1602/assets/data_fixes.hpp"
#include "o1602/assets/game_data.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/sim/growth.hpp"
#include "o1602/ui/localization.hpp"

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

/// The status line under a still mouse is worked out again this often (FB-1).
constexpr std::uint64_t kTileStatusMs = 100;

}  // namespace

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
    layers.tropics = graphics.graphics.tropics;
    layers.docked_mouths = &graphics.graphics.docked_mouths;
    layers.wide_roads = &graphics.graphics.wide_roads;
    layers.flowers = &graphics.graphics.flowers;
    layers.tropical_flowers = seasons_shown() ? &graphics.graphics.tropical_flowers : nullptr;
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
        m_plan_possible = false;
        if (m_tool.places()) {
            m_tool.set_pave_area((SDL_GetModState() & SDL_KMOD_SHIFT) != 0);
            if (const auto spot = m_input->spot_at_mouse()) {
                if (const auto order = m_tool.build_order(m_state->world, m_local_player, *spot)) {
                    // Blueprints are placed as the buildings would be, without paying.
                    const bool blueprint = m_tool.blueprint() && !order->ship;
                    const sim::BuildPlan plan = [&] {
                        const SeenGround seen(m_state->world, m_state->simulation.vision(), m_local_player, *order);
                        return blueprint ? sim::plan_blueprints(m_state->world, m_buildings, *order)
                                         : sim::plan_build(m_state->world, m_buildings, *order);
                    }();
                    // Also what only lacks gold or goods, where that becomes a blueprint.
                    m_plan_possible = std::ranges::any_of(plan.items, [&](const sim::PlannedBuild& i) {
                        return i.ok() || (order->unpaid_as_blueprints && sim::short_of_means(i.refusal));
                    });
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
                m_plan_possible = demolish && !sim::plan_demolish(m_state->world, m_buildings, *demolish).empty();
            }
        }
        if (demolish) {
            // As in the original, what the click or drag would really remove is already gone from
            // the picture before letting go: its ground shows, under its outline in the yellow
            // checkerboard, at its own depth, so that what stays standing in front covers it.
            const sim::WorldIsland& isl = m_state->world.islands()[demolish->island];
            if (const sim::MovablePiece piece =
                    sim::movable_at(m_state->world, m_buildings, m_local_player, demolish->island, demolish->to);
                piece.type != nullptr &&
                sim::kept_by_disaster(m_state->world, m_buildings, m_local_player, demolish->island, piece.origin)) {
                m_tool_status = ui::tr("build.move.disaster");
            }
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
        TouchBarModel bar = m_input->touch_bar(m_plan_possible || m_tool.mode() == BuildTool::Mode::Move);
        bar.shown = m_touch.used();
        m_hud->set_touch_bar(bar, static_cast<double>(m_window->display_scale()));
        m_hud->draw(m_state->world, m_buildings, m_banners, corners, now, m_player_figures,
                    static_cast<std::uint8_t>(local != nullptr ? std::min<int>(local->banner, 255) : 0));
        if (m_video->in_minimap()) {
            // The video of a message over the minimap; the game goes on (ADR 0010).
            m_video->draw_in(m_hud->minimap_area());
        }
    }
    m_touch.draw(m_window->sdl_window(), m_window->sdl_renderer());
    present();
    if (std::exchange(m_map_picture_wanted, false)) {
        if (const auto status = take_map_picture(); !status) {
            map_picture_failed(status.error());
        }
    }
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

}  // namespace o1602::app
