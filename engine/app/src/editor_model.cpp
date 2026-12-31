// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer's editor: what the panel shows of the document, its names, its check and the search.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "editor_mode_parts.hpp"
#include "endless_setup.hpp"
#include "map_viewer.hpp"
#include "names.hpp"

#include "o1602/assets/game_data.hpp"
#include "o1602/assets/resident_classes.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/editor/fairness.hpp"
#include "o1602/editor/goals.hpp"
#include "o1602/editor/islands.hpp"
#include "o1602/editor/original_check.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/sim/growth.hpp"
#include "o1602/sim/island_templates.hpp"
#include "o1602/sim/start_places.hpp"
#include "o1602/sim/validate.hpp"
#include "o1602/ui/build_menu.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

/// The name of a building as the build menu calls it, else by its number. A field in another
/// stage of growth than the one the build menu offers is named as that one.
std::string building_name(const assets::BuildingType& b, const assets::BuildingTable& buildings,
                          const assets::TextTable* texts) {
    if (texts != nullptr && b.prod_kind == assets::prod::kHouse && b.id != assets::id::kHouse) {
        // A house of another stage or class than the build menu's: the build menu's name and the
        // class of its inhabitants.
        if (const assets::BuildingType* house = buildings.by_id(assets::id::kHouse)) {
            const auto& classes = buildings.resident_classes();
            const std::size_t k = b.resident_class;
            std::string people = k < classes.size() ? assets::class_name(classes[k], ui::current_language()) : "";
            if (people.empty()) {
                const std::vector<std::string>& game = texts->section("GAME");
                people = k < assets::kResidentClasses && 3 + k < game.size() ? game[3 + k] : number(k + 1);
            }
            return ui::tr("editor.prop.house", {building_name(*house, buildings, texts), people});
        }
    }
    if (texts != nullptr) {
        // A beach or river mouth variant is named as the building on land it stands for.
        const assets::BuildingType* land =
            b.land_record != assets::BuildingType::kNoRecord ? buildings.by_record(b.land_record) : nullptr;
        for (const assets::BuildingType* t :
             {&b, sim::growing_record(buildings, b), sim::ripe_record(buildings, b), land}) {
            const ui::BuildCategory* cat = t != nullptr ? ui::build_menu().category_of(t->id) : nullptr;
            if (cat == nullptr) {
                continue;
            }
            std::string name = cat->name(cat->index_of(t->id).value_or(0), texts->section(cat->names));
            if (!name.empty()) {
                return name;
            }
        }
    }
    // Not in the build menu: what kind of thing it is, and its number to tell it apart.
    const char* what = nullptr;
    switch (b.kind) {
        case assets::kind::kRuin:
        case assets::kind::kBeachRuin:
            what = "editor.prop.kind.ruin";
            break;
        case assets::kind::kRock:
            what = "editor.prop.kind.rock";
            break;
        case assets::kind::kForest:
            what = "editor.prop.kind.forest";
            break;
        case assets::kind::kWall:
        case assets::kind::kWallBeach:
        case assets::kind::kTower:
        case assets::kind::kTowerBeach:
        case assets::kind::kGate:
            what = "editor.prop.kind.wall";
            break;
        case assets::kind::kRoad:
        case assets::kind::kBridge:
        case assets::kind::kSquare:
            what = "editor.prop.kind.road";
            break;
        case assets::kind::kPier:
        case assets::kind::kHarbour:
            what = "editor.prop.kind.pier";
            break;
        case assets::kind::kGround:
            what = "editor.prop.kind.ground";
            break;
        case assets::kind::kBeach:
        case assets::kind::kBeachMouth:
        case assets::kind::kBeachOuter:
        case assets::kind::kBeachInner:
        case assets::kind::kBeachVariant:
            what = "editor.prop.kind.beach";
            break;
        case assets::kind::kSea:
        case assets::kind::kSurf:
        case assets::kind::kSurfCorner:
            what = "editor.prop.kind.sea";
            break;
        case assets::kind::kRiver:
        case assets::kind::kRiverCorner:
        case assets::kind::kRiverMouth:
            what = "editor.prop.kind.river";
            break;
        case assets::kind::kSlope:
        case assets::kind::kSlopeCorner:
        case assets::kind::kSlopeSpring:
            what = "editor.prop.kind.slope";
            break;
        default:
            what = b.prod_kind == assets::prod::kPirateHouse ? "editor.prop.kind.pirates"
                   : b.destroyed                             ? "editor.prop.kind.ruin"
                                                             : nullptr;
            break;
    }
    if (what != nullptr) {
        return ui::tr("editor.prop.building_kind", {ui::tr(what), number(b.id)});
    }
    return ui::tr("editor.prop.building_number", {number(b.id)});
}

/// The check list's line of a problem with the original's limits, in the player's language.
std::string limit_text(const editor::LimitProblem& p) {
    using Kind = editor::LimitProblem::Kind;
    const std::string island = number(p.island + 1);
    switch (p.kind) {
        case Kind::MapSize:
            return ui::tr("editor.limit.map_size", {number(p.width), number(p.height)});
        case Kind::Islands:
            return ui::tr("editor.limit.islands", {number(p.count), number(p.limit)});
        case Kind::Cities:
            return ui::tr("editor.limit.cities", {number(p.count), number(p.limit)});
        case Kind::Ships:
            return ui::tr("editor.limit.ships", {number(p.count), number(p.limit)});
        case Kind::Soldiers:
            return ui::tr("editor.limit.soldiers", {number(p.count), number(p.limit)});
        case Kind::Towers:
            return ui::tr("editor.limit.towers", {number(p.count), number(p.limit)});
        case Kind::Players:
            return ui::tr("editor.limit.players", {number(p.count), number(p.limit)});
        case Kind::IslandSize:
            return ui::tr("editor.limit.island_size", {island, number(p.width), number(p.height), number(p.limit)});
        case Kind::Deposits:
            return ui::tr("editor.limit.deposits", {island, number(p.count), number(p.limit)});
        case Kind::IslandCities:
            return ui::tr("editor.limit.island_cities", {island, number(p.count), number(p.limit)});
        case Kind::PackageContent:
            return ui::tr("editor.limit.package_content");
        case Kind::PackageClasses:
            return ui::tr("editor.limit.package_classes");
        case Kind::PackageFactions:
            return ui::tr("editor.limit.package_factions");
        case Kind::Balance:
            return ui::tr("editor.limit.balance");
        case Kind::Script:
            return ui::tr("editor.limit.script");
        case Kind::PiratePeace:
            return ui::tr("editor.limit.pirate_peace");
        case Kind::FirstIsland:
            return ui::tr("editor.limit.first_island");
        case Kind::StartPlaces:
            return ui::tr("editor.limit.start_places");
        case Kind::HoldPairs:
            return ui::tr("editor.limit.hold_pairs", {std::to_string(p.count)});
        case Kind::Crops:
            return ui::tr("editor.limit.crops", {island});
        case Kind::Alliances:
            return ui::tr("editor.limit.alliances");
        case Kind::Teams:
            return ui::tr("editor.limit.teams");
        case Kind::AiLevels:
            return ui::tr("editor.limit.ai_levels");
    }
    return {};
}

/// A line of the check list for a problem of the missions.
std::string goal_problem_text(const sim::World& world, const editor::GoalProblem& p) {
    using Kind = editor::GoalProblem::Kind;
    const std::string mission = std::to_string(p.mission + 1);
    const sim::Player* player = world.player(p.player);
    const std::string who = player != nullptr ? MapViewer::editor_player_label(*player)
                                              : ui::tr("editor.goals.slot", {std::to_string(p.player + 1)});
    switch (p.kind) {
        case Kind::NobodyHolds:
            return ui::tr("editor.check.goal.nobody_holds", {mission});
        case Kind::NoGoals:
            return ui::tr("editor.check.goal.no_goals", {mission});
        case Kind::HumanWithout:
            return ui::tr("editor.check.goal.human_without", {who});
        case Kind::NoIsland:
            return ui::tr("editor.check.goal.no_island", {mission, std::to_string(p.detail + 1)});
        case Kind::UnknownGood:
            return ui::tr("editor.check.goal.unknown_good", {mission, std::to_string(p.detail + 1)});
        case Kind::NoPlayer:
            return ui::tr("editor.check.goal.no_player", {mission, who});
        case Kind::DefeatSelf:
            return ui::tr("editor.check.goal.defeat_self", {mission, who});
        case Kind::TooFewOpponents:
            return ui::tr("editor.check.goal.few_opponents", {mission, std::to_string(p.detail)});
        case Kind::TargetNoCity:
            return ui::tr("editor.check.goal.target_no_city", {mission});
    }
    return {};
}

}  // namespace

std::string MapViewer::editor_building_name(const assets::BuildingType& b, const assets::BuildingTable& buildings,
                                            const assets::TextTable* texts) {
    return building_name(b, buildings, texts);
}

std::vector<MapViewer::Found> MapViewer::editor_find(const std::string& text) const {
    std::vector<Found> out;
    if (!m_editor || text.empty()) {
        return out;
    }
    const auto low = [](std::string s) {
        for (char& c : s) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return s;
    };
    const std::string wanted = low(text);
    const auto holds = [&](const std::string& name) { return low(name).find(wanted) != std::string::npos; };
    const sim::World& world = m_editor->document.world();
    for (std::size_t i = 0; i < world.islands().size(); ++i) {
        const std::string name = ui::tr("editor.find.island", {number(i + 1)});
        if (number(i + 1).find(text) != std::string::npos) {  // by the number only: the word would match every island
            const sim::WorldIsland& island = world.islands()[i];
            out.push_back(
                Found{name, EditorPick{EditorPick::Kind::Island, static_cast<std::uint16_t>(i), island.x, island.y},
                      render::TilePos{island.x + island.map.width() / 2, island.y + island.map.height() / 2}});
        }
    }
    for (const sim::City& c : world.cities()) {
        if (!holds(c.name) || c.island >= world.islands().size() || !c.warehouse_x || !c.warehouse_y) {
            continue;
        }
        const sim::WorldIsland& island = world.islands()[c.island];
        const std::uint32_t x = island.x + *c.warehouse_x;
        const std::uint32_t y = island.y + *c.warehouse_y;
        out.push_back(Found{ui::tr("editor.find.city", {c.name}), EditorPick{EditorPick::Kind::Island, c.island, x, y},
                            render::TilePos{x, y}});
    }
    for (const sim::Ship& s : world.ships()) {
        // A ship or trade cart placed in the editor has no name of its own yet: by its number.
        const std::string name = ship_name(s);
        if (holds(name)) {
            const sim::Player* owner = world.player(s.owner);
            out.push_back(Found{
                ui::tr(s.name.empty() ? "editor.find.unnamed" : (s.cart() ? "editor.find.cart" : "editor.find.ship"),
                       {name, owner != nullptr ? editor_player_label(*owner) : std::string("-")}),
                EditorPick{EditorPick::Kind::Ship, 0, s.x, s.y, s.id}, render::TilePos{s.x, s.y}});
        }
    }
    return out;
}

EditorModel MapViewer::editor_model() const {
    EditorModel m;
    if (!m_editor) {
        return m;
    }
    {
        const audio::AudioSettings& a = m_app_settings.audio;
        const auto shown = [](std::int32_t volume) {
            return static_cast<std::uint32_t>(std::clamp(volume, audio::kMinVolume, 0) - audio::kMinVolume) *
                   EditorModel::kVolumeRange / static_cast<std::uint32_t>(-audio::kMinVolume);
        };
        m.music = a.music;
        m.effects = a.effects;
        m.music_volume = shown(a.music_volume);
        m.effect_volume = shown(a.effect_volume);
    }
    const editor::Document& doc = m_editor->document;
    const sim::World& world = doc.world();
    // What only some pages show is made while one of them is open.
    using Page = EditorPanel::Page;
    const EditorPanel* panel = m_hud ? m_hud->editor_panel() : nullptr;
    const auto on = [panel](std::initializer_list<Page> pages) {
        return panel != nullptr && std::find(pages.begin(), pages.end(), panel->page()) != pages.end();
    };
    if (on({Page::Find})) {
        for (const Found& f : editor_find(m_hud->editor_panel()->find_text())) {
            m.found.push_back(f.label);
        }
    }
    m.file = m_editor->file.empty() ? m_editor->source_name : shown_name(m_editor->file);
    m.modified = doc.modified();
    m.savegame = m_editor->slot.has_value();
    if (on({Page::Markers, Page::MarkerName})) {
        editor_markers_model(m);
    }
    if (on({Page::Script})) {
        editor_script_model(m);
    }
    editor_packages_model(m);
    m.width = world.width();
    m.height = world.height();
    m.islands = world.islands().size();
    if (const auto& planned = world.planned_islands()) {
        m.planned_islands = planned->plan.islands.size();
    }
    m.players =
        static_cast<std::size_t>(std::count_if(world.players().begin(), world.players().end(), [](const auto& p) {
            return (p.role == sim::PlayerRole::Human || p.role == sim::PlayerRole::Computer) &&
                   p.status != sim::PlayerStatus::Absent;  // not a slot that only holds a place
        }));
    m.can_undo = doc.history().can_undo();
    m.can_redo = doc.history().can_redo();
    m.notice = m_editor->notice;
    m.notice_is_error = m_editor->notice_error;
    if (on({Page::Open, Page::IslandFiles, Page::ScriptFiles})) {
        m.files = m_editor_file_rows;
    }
    editor_properties(m);
    m.overlays = {m_show_owners, m_show_island_numbers, m_show_coordinates};
    if (on({Page::Check})) {
        m.check = m_editor->check;
    }
    if (m_editor->pick.kind == EditorPick::Kind::Island && m_editor->pick.island < world.islands().size()) {
        m.island = m_editor->pick.island;
        m.island_free = world.island_use(m_editor->pick.island) == sim::World::IslandUse::None;
        m.island_fertility = world.islands()[m_editor->pick.island].header.fertility;
        m.island_climate = world.islands()[m_editor->pick.island].header.climate;
        m.island_swapped_crops = world.islands()[m_editor->pick.island].swapped_crops;
        m.island_random_fertility = world.islands()[m_editor->pick.island].random_fertility;
        m.island_crops = sim::climate_crops(world.balance().climates, world.islands()[m_editor->pick.island]);
    }
    m.placing = m_editor->placing.has_value();
    if (on({Page::New})) {
        for (std::size_t i = 0; i < landscape_choices(); ++i) {
            m.landscapes.push_back(landscape_choice_name(i));
        }
    }
    for (const sim::Climate& c : world.balance().climates) {
        m.climates.push_back(c.name(ui::current_language()));
    }
    if (on({Page::Islands})) {
        const EditorNewIsland& wanted = panel->new_island();
        const std::uint8_t climate = new_island_climate(world, wanted.climate).first;
        const std::uint8_t size = std::min<std::uint8_t>(wanted.size, sim::templates::kSizeClasses - 1);
        const auto& packaged = m_options.world.package_islands;
        std::uint16_t count = sim::templates::kTemplateCount[climate][size];
        for (const sim::PackageIsland& p : packaged) {
            count = static_cast<std::uint16_t>(count + (p.climate == climate && p.size == size ? 1 : 0));
        }
        const auto chosen = static_cast<std::uint16_t>(wanted.seed % std::max<std::uint16_t>(count, 1));
        const sim::PackageIsland* p = sim::package_template(packaged, climate, size, chosen);
        m.island_template = p != nullptr ? ui::tr("editor.islands.template_package",
                                                  {p->name(ui::current_language()), number(chosen + 1U), number(count)})
                                         : ui::tr("editor.islands.template", {number(chosen + 1U), number(count)});
    }
    m.has_plan = world.planned_islands().has_value();
    if (m_editor->pick.kind == EditorPick::Kind::Placeholder &&
        editor::placeholder_open(world, m_editor->pick.island)) {
        const assets::ScenarioPlan::Island& e = world.planned_islands()->plan.islands[m_editor->pick.island];
        m.placeholder = m_editor->pick.island;
        m.placeholder_climate = e.climate;
        m.placeholder_size = e.size;
    }
    m.terrain = m_editor->terrain;
    if (on({Page::Terrain})) {
        const auto pieces =
            editor::terrain_pieces(m_buildings, static_cast<editor::TerrainGroup>(m_editor->terrain.group));
        m.terrain_pieces = pieces.size();
        if (const assets::BuildingType* b = editor_terrain_piece()) {
            m.terrain_id = b->id;
            // Its kind without the number (the pieces of a group are told apart by their place).
            m.terrain_name = editor_building_name(*b, m_buildings, m_hud ? m_hud->texts() : nullptr);
            const std::string own = " (" + std::to_string(b->id) + ")";
            if (m.terrain_name.ends_with(own)) {
                m.terrain_name.resize(m.terrain_name.size() - own.size());
            }
            // Ground: how much of an island's fertility it leaves a field. The map keeps the picture,
            // so a piece is worth what the first piece of that picture is.
            if (b->kind == assets::kind::kGround) {
                const assets::BuildingType* laid = m_buildings.by_sprite(b->gfx);
                const std::uint32_t edge =
                    m_state->world.fertile_fields() ? 128 : (laid != nullptr ? laid : b)->edge_growth;
                m.terrain_name =
                    ui::tr("editor.terrain.fertility", {m.terrain_name, std::to_string((edge * 100U + 64U) / 128U)});
            }
            m.terrain_width = b->size_x;
            m.terrain_height = b->size_y;
            m.terrain_turns = b->rotate > 0;
        }
    }
    m.objects = m_editor->objects;
    if (on({Page::Objects})) {
        editor_object_model(m);
    }
    if (m_input) {
        const auto mx = static_cast<std::int32_t>(m_input->mouse_x());
        const auto my = static_cast<std::int32_t>(m_input->mouse_y());
        if (const auto tile = m_hud && m_hud->covers(mx, my) ? std::nullopt : m_input->tile_at_mouse()) {
            m.object_hover = editor_hover_refusal(tile->x, tile->y);
        }
    }
    editor_city_model(m);
    editor_ship_model(m);
    editor_unit_model(m);
    if (on({Page::Players, Page::PlayerName, Page::PlayerMoney, Page::Attitude, Page::Relations, Page::Neutrals,
            Page::Goals, Page::TestAs})) {
        editor_players_model(m);
    }
    if (on({Page::Rules, Page::Random})) {
        editor_rules_model(m);
    }
    m.previewing = m_editor->preview_plan.has_value();
    m.preview_roll = m_editor->preview_rolls;
    m.preview_islands = m.previewing ? m_state->world.islands().size() : 0;
    if (on({Page::Goals, Page::GoalText})) {
        editor_goals_model(m);
    }
    if (on({Page::Scenario, Page::ScenarioText})) {
        editor_scenario_model(m);
    }
    m.terrain_selected = m_editor->selection.has_value();
    m.clip_width = m_editor->clip.width;
    m.clip_height = m_editor->clip.height;
    if (on({Page::WorldSize})) {
        const auto [w, h] = editor::used_size(world);
        m.used_width = w;
        m.used_height = h;
    }
    if (on({Page::SaveAs})) {
        m.own_names = m_editor_disk.own_names;
    }
    return m;
}

void MapViewer::editor_properties(EditorModel& m) const {
    const sim::World& world = m_editor->document.world();
    const EditorPick& pick = m_editor->pick;
    const auto add = [&](const char* label, std::string value) {
        m.properties.push_back(EditorProperty{ui::tr(label), std::move(value)});
    };
    using Kind = EditorPick::Kind;
    switch (pick.kind) {
        case Kind::None:
            return;
        case Kind::Placeholder: {
            if (!editor::placeholder_open(world, pick.island)) {
                return;
            }
            const assets::ScenarioPlan::Island& e = world.planned_islands()->plan.islands[pick.island];
            const auto [w, h] = editor::placeholder_size(e);
            m.selection = ui::tr("editor.placeholder.name", {number(pick.island + 1U)});
            add("editor.prop.position", tiles(e.x, e.y));
            add("editor.prop.size", ui::tr("editor.size", {number(w), number(h)}));
            add("editor.prop.climate", ui::tr(e.climate == 0   ? "editor.prop.north"
                                              : e.climate == 1 ? "editor.prop.south"
                                                               : "editor.placeholder.by_place"));
            add("editor.placeholder.template", e.template_number == assets::ScenarioPlan::kRandomTemplate
                                                   ? ui::tr("editor.placeholder.random")
                                                   : number(e.template_number));
            return;
        }
        case Kind::Sea:
            if (pick.x >= world.width() || pick.y >= world.height()) {
                return;
            }
            m.selection = ui::tr("editor.prop.sea");
            add("editor.prop.position", tiles(pick.x, pick.y));
            return;
        case Kind::Island:
        case Kind::Building: {
            if (pick.island >= world.islands().size()) {
                return;
            }
            const sim::WorldIsland& island = world.islands()[pick.island];
            if (pick.kind == Kind::Island) {
                m.selection = ui::tr("editor.prop.island", {number(pick.island + 1U)});
                add("editor.prop.position", tiles(island.x, island.y));
                add("editor.prop.size",
                    ui::tr("editor.size", {number(island.map.width()), number(island.map.height())}));
                const sim::Climate* own = sim::island_climate(world.balance().climates, island);
                add("editor.prop.climate", own != nullptr                   ? own->name(ui::current_language())
                                           : island.header.climate % 2 == 0 ? ui::tr("editor.prop.north")
                                                                            : ui::tr("editor.prop.south"));
                add("editor.prop.deposits", number(island.header.deposits.size()));
                std::size_t cities = 0;
                for (const sim::City& c : world.cities()) {
                    cities += c.island == pick.island ? 1U : 0U;
                }
                add("editor.prop.cities", number(cities));
                return;
            }
            if (pick.x >= island.map.width() || pick.y >= island.map.height()) {
                return;
            }
            const sim::SubTile t = island.map.sub_tile(m_buildings, pick.x, pick.y);
            if (t.building == nullptr || t.origin_x != static_cast<std::int32_t>(pick.x) ||
                t.origin_y != static_cast<std::int32_t>(pick.y)) {
                return;  // gone
            }
            m.selection = building_name(*t.building, m_buildings, m_hud ? m_hud->texts() : nullptr);
            add("editor.prop.island_number", number(pick.island + 1U));
            add("editor.prop.position", tiles(island.x + pick.x, island.y + pick.y));
            const std::uint8_t city = island.map.top(pick.x, pick.y).city;
            for (const sim::City& c : world.cities()) {
                if (c.island == pick.island && c.index == city) {
                    add("editor.prop.city", city_name(c));
                    add("editor.prop.owner", editor_owner_label(world, c.owner));
                    break;
                }
            }
            return;
        }
        case Kind::Ship: {
            const sim::Ship* ship = world.ship(pick.id);
            if (ship == nullptr) {
                return;
            }
            m.selection = ship_name(*ship);
            add("editor.prop.owner", editor_owner_label(world, ship->owner));
            add("editor.prop.position", tiles(ship->x, ship->y));
            add("editor.prop.cannons", number(ship->cannons));
            std::uint64_t load = 0;
            for (const sim::CargoSlot& slot : ship->cargo) {
                load += slot.ware != 0 ? slot.amount : 0U;
            }
            add("editor.prop.cargo", ui::tr("editor.prop.tons", {number(static_cast<std::size_t>(load / 32U))}));
            return;
        }
        case Kind::Soldier: {
            const sim::Soldier* soldier = world.soldier(pick.id);
            if (soldier == nullptr) {
                return;
            }
            if (soldier->figure == assets::figure::kSpearman) {
                m.selection = ui::tr("editor.objects.unit.spearman");
            } else if (std::string name = editor_unit_name(soldier->figure); !name.empty()) {
                m.selection = std::move(name);
            } else {
                m.selection = ui::tr("editor.prop.unit");
            }
            add("editor.prop.owner", editor_owner_label(world, soldier->owner));
            add("editor.prop.position", tiles(static_cast<std::uint32_t>(std::max(0, soldier->pos_x / 4096)),
                                              static_cast<std::uint32_t>(std::max(0, soldier->pos_y / 4096))));
            if (soldier->patrol.active) {
                const sim::Target& to = soldier->patrol.points[1];
                add("editor.prop.patrol", ui::tr("editor.prop.patrol_to", {number(to.x / 2), number(to.y / 2)}));
            }
            return;
        }
    }
}

std::vector<EditorCheckLine> MapViewer::editor_check() const {
    using Line = EditorCheckLine;
    std::vector<Line> lines;
    const editor::Document& doc = m_editor->document;
    const sim::World& world = doc.world();
    // What keeps the scenario from being saved: the world must hold together, its own parts be right.
    lines.push_back(Line{ui::tr("editor.check.saving"), Line::Kind::Heading});
    const std::size_t first = lines.size();
    if (auto valid = sim::validate(world); !valid) {
        lines.push_back(Line{ui::tr("editor.check.world", {ui::from_utf8(valid.error().message)}), Line::Kind::Error});
    }
    for (const std::string& p : doc.check_scenario()) {
        lines.push_back(
            Line{ui::tr("editor.check.scenario", {ui::from_utf8(p)}), Line::Kind::Error, Line::Target::Scenario});
    }
    // Packages the scenario needs that are not installed: what they bring is missing in the game.
    if (const auto& needed = world.packages()) {
        for (const assets::ContentPackage& p : *needed) {
            if (std::none_of(m_packages.begin(), m_packages.end(),
                             [&](const assets::ModPackage& q) { return q.id == p.id; })) {
                lines.push_back(Line{ui::tr("editor.check.package_missing", {ui::from_utf8(assets::package_label(p))}),
                                     Line::Kind::Warning, Line::Target::Scenario});
            }
        }
    }
    // Start places at random need two places at least, else every player starts where it is.
    if (const auto& info = world.scenario_info(); info && info->shuffle_starts && sim::start_places(world).size() < 2) {
        lines.push_back(Line{ui::tr("editor.check.start_places"), Line::Kind::Warning, Line::Target::Scenario});
    }
    if (lines.size() == first) {
        lines.push_back(Line{ui::tr("editor.check.fine"), Line::Kind::Fine});
    }
    // What the missions cannot meet, meet at once or leave out: worth knowing, not a fault.
    lines.push_back(Line{ui::tr("editor.check.goals"), Line::Kind::Heading});
    const auto goal_problems = editor::goal_problems(world);
    for (const editor::GoalProblem& p : goal_problems) {
        lines.push_back(Line{goal_problem_text(world, p), Line::Kind::Warning, Line::Target::Goals, p.mission});
    }
    if (goal_problems.empty()) {
        const bool any_goals = std::any_of(world.missions().begin(), world.missions().end(), [](const sim::Mission& m) {
            return (m.goals & ~sim::goal::kComputers) != 0;
        });
        lines.push_back(
            Line{ui::tr(any_goals ? "editor.check.goals_fine" : "editor.check.no_missions"), Line::Kind::Fine});
    }
    // What each player finds around its start, and what is uneven between them.
    const auto areas = editor::start_areas(world, m_buildings);
    if (areas.size() >= 2) {
        lines.push_back(Line{ui::tr("editor.check.starts"), Line::Kind::Heading});
        static constexpr std::array<const char*, editor::kStartCrops> kCrops = {
            "editor.crop.tobacco", "editor.crop.spices", "editor.crop.sugar",
            "editor.crop.cotton",  "editor.crop.wine",   "editor.crop.cocoa"};
        const auto who = [&](sim::PlayerId id) {
            const sim::Player* p = world.player(id);
            return p != nullptr ? editor_player_label(*p) : ui::tr("editor.goals.slot", {number(id + 1U)});
        };
        for (const editor::StartArea& a : areas) {
            std::string crops;
            for (std::size_t c = 0; c < editor::kStartCrops; ++c) {
                if (a.crops[c] != 0) {
                    crops += (crops.empty() ? "" : ", ") + ui::tr(kCrops[c]);
                }
            }
            if (a.random_crops != 0) {
                crops +=
                    (crops.empty() ? "" : ", ") + ui::tr("editor.check.start_random_crops", {number(a.random_crops)});
            }
            if (a.islands == 0) {
                lines.push_back(
                    Line{ui::tr("editor.check.start_sea", {who(a.player), number(a.rival)}), Line::Kind::Note});
                continue;
            }
            lines.push_back(Line{ui::tr("editor.check.start",
                                        {who(a.player),
                                         a.islands == 1 ? ui::tr("editor.check.start_islands.one")
                                                        : ui::tr("editor.check.start_islands", {number(a.islands)}),
                                         number(a.land), crops.empty() ? ui::tr("editor.check.start_no_crops") : crops,
                                         number(a.ore), number(a.gold), number(a.rival)}),
                                 Line::Kind::Note});
        }
        const auto uneven = editor::unfairness(areas);
        for (const editor::Unfairness& u : uneven) {
            using UK = editor::Unfairness::Kind;
            const std::string text = u.kind == UK::Land  ? ui::tr("editor.check.unfair.land", {who(u.player)})
                                     : u.kind == UK::Ore ? ui::tr("editor.check.unfair.ore", {who(u.player)})
                                     : u.kind == UK::Gold
                                         ? ui::tr("editor.check.unfair.gold", {who(u.player)})
                                         : ui::tr("editor.check.unfair.crop", {who(u.player), ui::tr(kCrops[u.crop])});
            lines.push_back(Line{text, Line::Kind::Warning});
        }
        if (uneven.empty()) {
            lines.push_back(Line{ui::tr("editor.check.fair"), Line::Kind::Fine});
        }
    }
    // What the original cannot have: a fault only while the scenario is to keep to its limits.
    const auto& info = world.scenario_info();
    const bool keep = info && info->original_limits;
    lines.push_back(Line{ui::tr(keep ? "editor.check.limits_kept" : "editor.check.limits"), Line::Kind::Heading});
    const auto problems = editor::original_limit_problems(world);
    for (const editor::LimitProblem& p : problems) {
        using LK = editor::LimitProblem::Kind;
        const bool on_island = p.kind == LK::IslandSize || p.kind == LK::Deposits || p.kind == LK::IslandCities;
        const bool of_players = p.kind == LK::Players || p.kind == LK::PiratePeace || p.kind == LK::FirstIsland;
        const Line::Target target = on_island                   ? Line::Target::Island
                                    : p.kind == LK::MapSize     ? Line::Target::WorldSize
                                    : of_players                ? Line::Target::Players
                                    : p.kind == LK::StartPlaces ? Line::Target::Scenario
                                                                : Line::Target::None;
        lines.push_back(Line{limit_text(p), keep ? Line::Kind::Warning : Line::Kind::Note, target, p.island});
    }
    if (problems.empty()) {
        lines.push_back(Line{ui::tr("editor.check.fits"), Line::Kind::Fine});
    }
    return lines;
}

}  // namespace o1602::app
