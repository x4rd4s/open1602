// SPDX-License-Identifier: GPL-3.0-or-later
//
// The editor's objects (ADR 0013): the page "Objects" places the build menu's buildings for a
// player without costs, ships and land units, and takes them away, each click or drag one step of
// undo.

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "build_tool.hpp"
#include "catchment_view.hpp"
#include "map_input.hpp"
#include "map_viewer.hpp"
#include "names.hpp"
#include "templates.hpp"

#include "o1602/assets/game_data.hpp"
#include "o1602/assets/own_figures.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/editor/cities.hpp"
#include "o1602/editor/islands.hpp"
#include "o1602/editor/objects.hpp"
#include "o1602/editor/operations.hpp"
#include "o1602/editor/players.hpp"
#include "o1602/editor/resources.hpp"
#include "o1602/editor/special_objects.hpp"
#include "o1602/editor/terrain.hpp"
#include "o1602/editor/units.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/sim/growth.hpp"
#include "o1602/sim/logistics.hpp"
#include "o1602/sim/ships.hpp"
#include "o1602/ui/build_menu.hpp"
#include "o1602/ui/localization.hpp"
#include "o1602/ui/package_icons.hpp"

namespace o1602::app {

namespace {

/// The seed of the looks of the houses the editor places (building_look).
constexpr std::uint32_t kEditorLookSeed = 1602;

/// The button number of the natives' and pirates' group (no button of the build menu has it).
constexpr std::int32_t kLandscapeGroup = 31099;

/// The group of the natives' and pirates' buildings, which no build menu lists: the original's
/// list after the menu's (Text.cod [LANDSCHAFT]) without its two forests, which the terrain has,
/// and with the pirates' buildings it leaves out (kLandscapeAdded).
const ui::BuildCategory& landscape_group() {
    static const ui::BuildCategory group = [] {
        ui::BuildCategory c;
        c.button = kLandscapeGroup;
        c.names = "LANDSCHAFT";
        std::vector<ui::BuildButton> row;
        for (std::size_t i = 0; i < assets::id::kLandscape.size(); ++i) {
            const std::uint32_t id = assets::id::kLandscape[i];
            if (id != assets::id::island_shape::kForestNorth.front() &&
                id != assets::id::island_shape::kForestSouth.front()) {
                row.push_back(ui::BuildButton{id, 0, static_cast<std::int32_t>(i), {}, {}});
            }
            if (id == assets::id::kLandscapeAddedAfter) {
                for (const std::uint32_t added : assets::id::kLandscapeAdded) {
                    row.push_back(ui::BuildButton{added, 0, -1, {}, {}});
                }
            }
        }
        c.rows.push_back(std::move(row));
        return c;
    }();
    return group;
}

/// The build menu's categories that list buildings (not the demolish tool), in the menu's order,
/// then the natives' and pirates' buildings.
std::vector<const ui::BuildCategory*> object_groups() {
    std::vector<const ui::BuildCategory*> groups;
    for (const ui::BuildCategory& c : ui::build_menu().categories) {
        if (!c.demolish && c.size() > 0) {
            groups.push_back(&c);
        }
    }
    groups.push_back(&landscape_group());
    return groups;
}

/// `c` as the editor lists it: the group of the house also has the houses of the higher classes
/// (settlers to aristocrats), which a game reaches only by its houses rising. Kept until the houses
/// of the game data change (a package's classes).
const ui::BuildCategory& editor_group(const ui::BuildCategory& c, const assets::BuildingTable& buildings) {
    if (!c.index_of(assets::id::kHouse)) {
        return c;
    }
    std::vector<std::uint32_t> houses;
    for (std::size_t k = 1; k < assets::kResidentClasses; ++k) {
        const assets::BuildingType* h = buildings.first_house(k);
        if (h != nullptr && h->id != assets::id::kHouse &&
            std::find(houses.begin(), houses.end(), h->id) == houses.end()) {
            houses.push_back(h->id);
        }
    }
    static std::vector<std::uint32_t> cached_houses;
    static std::int32_t cached_button = 0;
    static ui::BuildCategory cached;
    static std::size_t cached_size = 0;
    if (cached_houses != houses || cached_button != c.button || cached_size != c.size()) {
        cached = c;
        for (auto& row : cached.rows) {
            const auto at = std::find_if(row.begin(), row.end(),
                                         [](const ui::BuildButton& b) { return b.id == assets::id::kHouse; });
            if (at != row.end()) {
                const ui::BuildButton house = *at;
                std::vector<ui::BuildButton> more;
                for (const std::uint32_t id : houses) {
                    more.push_back(ui::BuildButton{id, house.icon, -1, {}, house.picture});
                }
                row.insert(at + 1, more.begin(), more.end());
                break;
            }
        }
        cached_houses = std::move(houses);
        cached_button = c.button;
        cached_size = c.size();
    }
    return cached;
}

/// The name of one of the natives' or pirates' buildings by what it is, where the original's list
/// calls most of them the same ("native hut"); empty for one it does not tell apart.
std::string landscape_name(const assets::BuildingType& b) {
    // The natives' buildings come first in the list, five of each of their two looks.
    constexpr std::ptrdiff_t kNativeLook = 5;
    if (b.id == assets::id::kPirateHouse3) {
        return ui::tr("editor.objects.pirate.tavern");
    }
    const auto at = std::find(assets::id::kLandscape.begin(), assets::id::kLandscape.end(), b.id);
    const std::ptrdiff_t index = at - assets::id::kLandscape.begin();
    if (at == assets::id::kLandscape.end() || index >= 2 * kNativeLook) {
        return {};
    }
    const char* key = nullptr;
    if (b.kind == assets::kind::kHq) {
        key = "editor.objects.native.chief";
    } else if (b.prod_kind == assets::prod::kMilitary) {
        key = "editor.objects.native.warriors";
    } else if (b.prod_kind == assets::prod::kFarm && b.ware == assets::ware::kTobaccoGoods) {
        key = "editor.objects.native.tobacco";
    } else if (b.prod_kind == assets::prod::kFarm && b.ware == assets::ware::kSpices) {
        key = "editor.objects.native.spices";
    } else if (b.prod_kind == assets::prod::kPirateHouse) {
        key = "editor.objects.native.hut";
    } else {
        return {};
    }
    return ui::tr("editor.objects.native.look", {ui::tr(key), index < kNativeLook ? "1" : "2"});
}

/// The number of groups of the tool "Build": the build menu's, the natives' and pirates', and last
/// the special objects (special_pieces()), which are placed without owner.
std::size_t object_group_count() {
    return object_groups().size() + 1;
}

/// Whether `group` is the group of the special objects.
bool special_group(std::size_t group) {
    return group % object_group_count() == object_group_count() - 1;
}

/// The name of a special object, in the player's language: a field by its crop and stage, a ruin or
/// building by its number.
std::string special_name(const editor::SpecialPiece& p, const assets::BuildingTable& buildings) {
    using Kind = editor::SpecialKind;
    const assets::BuildingType* b = buildings.by_id(p.id);
    const std::string number = std::to_string(p.id);
    if (p.kind == Kind::Growing || p.kind == Kind::Ripe || p.kind == Kind::Withered) {
        const std::uint8_t ware = b != nullptr ? sim::crop_ware(buildings, *b) : 0;
        const assets::BuildingType* ripe =
            b != nullptr && p.kind == Kind::Withered ? sim::ripe_of_withered(buildings, *b) : nullptr;
        const std::uint8_t crop = ripe != nullptr ? ripe->ware : ware;
        const std::string name = crop >= assets::ware::kCornField && crop <= assets::ware::kCocoaField
                                     ? ui::tr("editor.special.crop." + std::to_string(crop))
                                     : ui::tr("editor.special.crop", {number});
        if (p.kind == Kind::Growing) {
            return ui::tr("editor.special.growing", {name, std::to_string(p.stage + 1), std::to_string(p.stages)});
        }
        return ui::tr(p.kind == Kind::Ripe ? "editor.special.ripe" : "editor.special.withered", {name});
    }
    if (p.kind == Kind::Ruin) {
        return ui::tr(
            b != nullptr && b->kind == assets::kind::kBeachRuin ? "editor.special.beach_ruin" : "editor.special.ruin",
            {number});
    }
    if (p.kind == Kind::Destroyed && b != nullptr) {
        // kRuins: Kontor I-IV, then the chief's huts of the natives' two looks, then the market.
        const auto& r = assets::id::kRuins;
        const auto at = static_cast<std::size_t>(std::find(r.begin(), r.end(), p.id) - r.begin());
        if (b->prod_kind == assets::prod::kMarket) {
            return ui::tr("editor.special.destroyed_market", {number});
        }
        if (at >= 8 && at < 12) {
            return ui::tr("editor.special.destroyed_kontor", {std::to_string(at - 7), number});
        }
        return ui::tr("editor.special.destroyed_chief", {at == 12 ? "1" : "2", number});
    }
    if (p.id == assets::id::kUnusedBuildings[0]) {
        return ui::tr("editor.special.outpost", {number});
    }
    return ui::tr("editor.special.building", {number});
}

/// Why a special object is not placed, in the player's language.
std::string special_refusal(editor::SpecialRefusal refusal) {
    using R = editor::SpecialRefusal;
    switch (refusal) {
        case R::NoIsland:
            return ui::tr("editor.objects.refused.island");
        case R::Ground:
            return ui::tr("editor.objects.refused.special_ground");
        case R::Taken:
            return ui::tr("editor.objects.refused.special_taken");
        case R::Unit:
            return ui::tr("editor.objects.refused.unit_near");
        case R::None:
            break;
    }
    return {};
}

/// The natives and the pirates a map can still get (editor::can_add_party): their slots stand in
/// the list of owners before the world has them.
constexpr std::array<editor::Neutral, 2> kParties = {editor::Neutral::Natives, editor::Neutral::Pirates};

/// The party whose slot `owner` is while the world lacks it, if it is one.
std::optional<editor::Neutral> missing_party(const sim::World& world, sim::PlayerId owner) {
    for (const editor::Neutral party : kParties) {
        if (owner == editor::party_slot(party) && editor::can_add_party(world, party)) {
            return party;
        }
    }
    return std::nullopt;
}

/// The players a building, ship or unit can be placed for: humans and computers, then the natives
/// and the pirates; for a ship the free trader last, else the neutral buildings' player last. The
/// natives, the pirates and the neutral buildings' player stand there by their slots while the
/// world has none of them (a map of open sea): they come with the first choice of them,
/// MapViewer::editor_neutral_owner. A trade cart for humans, computers and the pirates the world has; `existing` only
/// players the world has.
std::vector<sim::PlayerId> object_owners(const sim::World& world, bool ship = false, bool cart = false,
                                         bool existing = false) {
    std::vector<sim::PlayerId> owners;
    for (std::size_t i = 0; i < world.players().size(); ++i) {
        const auto p = static_cast<sim::PlayerId>(i);
        const sim::PlayerRole role = world.players()[i].role;
        if ((role == sim::PlayerRole::Human || role == sim::PlayerRole::Computer) &&
            world.players()[i].status != sim::PlayerStatus::Absent) {  // not a slot that only holds a place
            owners.push_back(p);
        }
    }
    if (cart) {
        // Open1602: the pirates' carts too, from a nest the world has.
        for (std::size_t i = 0; i < world.players().size(); ++i) {
            const auto p = static_cast<sim::PlayerId>(i);
            if (world.players()[i].role == sim::PlayerRole::Neutral &&
                world.acts_as(p, sim::FactionBehaviour::Pirates)) {
                owners.push_back(p);
            }
        }
        return owners;
    }
    // The natives and the pirates by slot, those to come where they will stand: choosing one
    // keeps its place in the list.
    std::vector<sim::PlayerId> parties;
    for (std::size_t i = 0; i < world.players().size(); ++i) {
        const auto p = static_cast<sim::PlayerId>(i);
        if (world.players()[i].role == sim::PlayerRole::Neutral &&
            (world.acts_as(p, sim::FactionBehaviour::Natives) || world.acts_as(p, sim::FactionBehaviour::Pirates))) {
            parties.push_back(p);
        }
    }
    // The parties to come only beside a human or computer, whom they stand towards.
    for (const editor::Neutral party : kParties) {
        if (!owners.empty() && !existing && editor::can_add_party(world, party)) {
            parties.push_back(editor::party_slot(party));
        }
    }
    std::sort(parties.begin(), parties.end());
    owners.insert(owners.end(), parties.begin(), parties.end());
    if (ship) {
        const sim::PlayerId trader = world.first_of(sim::FactionBehaviour::Trader);
        if (trader != sim::kNoPlayer) {
            owners.push_back(trader);
        }
    } else if (!owners.empty()) {
        const sim::PlayerId neutral = editor::neutral_player(world);
        if (neutral != sim::kNoPlayer || !existing) {
            owners.push_back(neutral != sim::kNoPlayer ? neutral : editor::kNeutralSlot);
        }
    }
    return owners;
}

/// Whether `owner` is the neutral buildings' player, or its slot before the world has it.
bool neutral_owner(const sim::World& world, sim::PlayerId owner) {
    return world.acts_as(owner, sim::FactionBehaviour::Neutral) ||
           (owner == editor::kNeutralSlot && world.player(owner) == nullptr);
}

/// The owner as the column names it.
std::string owner_label(const sim::World& world, sim::PlayerId owner) {
    if (neutral_owner(world, owner)) {
        return ui::tr("editor.objects.owner_neutral");
    }
    const std::optional<editor::Neutral> missing = missing_party(world, owner);
    if (world.acts_as(owner, sim::FactionBehaviour::Natives) || missing == editor::Neutral::Natives) {
        return ui::tr("editor.objects.owner_natives");
    }
    if (world.acts_as(owner, sim::FactionBehaviour::Pirates) || missing == editor::Neutral::Pirates) {
        return ui::tr("editor.objects.owner_pirates");
    }
    if (world.acts_as(owner, sim::FactionBehaviour::Trader)) {
        return ui::tr("editor.objects.owner_trader");  // not by his colour: "Player 7"
    }
    const sim::Player* p = world.player(owner);
    return p != nullptr ? MapViewer::editor_player_label(*p) : std::string("-");
}

/// The name of a city the natives or pirates found in the editor; empty for the others, whose
/// cities take the next of the list of cities.
std::string own_city_name(const sim::World& world, sim::PlayerId owner) {
    if (world.acts_as(owner, sim::FactionBehaviour::Natives)) {
        return ui::tr("editor.city.natives");
    }
    if (world.acts_as(owner, sim::FactionBehaviour::Pirates)) {
        return ui::tr("editor.city.pirates");
    }
    if (world.acts_as(owner, sim::FactionBehaviour::Neutral)) {
        return ui::tr("editor.city.neutral");
    }
    return {};
}

/// Why a building is not placed, in the player's language.
std::string build_refusal(sim::BuildRefusal refusal) {
    using R = sim::BuildRefusal;
    switch (refusal) {
        case R::OutsideIsland:
            return ui::tr("editor.objects.refused.island");
        case R::Terrain:
        case R::Overlap:
        case R::UnitInTheWay:
        case R::Infertile:
            return ui::tr("editor.objects.refused.terrain");
        case R::Territory:
            return ui::tr("editor.objects.refused.territory");
        case R::ForeignCity:
            return ui::tr("editor.objects.refused.foreign");
        case R::CityLimit:
            return ui::tr("editor.objects.refused.city_limit");
        case R::SecondKontor:
            return ui::tr("editor.objects.refused.second_kontor");
        case R::NoCoast:
            return ui::tr("editor.objects.refused.coast");
        case R::NoDeposit:
        case R::NoRock:
            return ui::tr("editor.objects.refused.mine");
        case R::NoRiver:
            return ui::tr("editor.objects.refused.river");
        case R::Neutral:
            return ui::tr("editor.objects.refused.neutral");
        default:
            return ui::tr("editor.objects.refused.other", {sim::refusal_name(refusal)});
    }
}

}  // namespace

std::string MapViewer::editor_owner_label(const sim::World& world, sim::PlayerId owner) {
    return owner_label(world, owner);
}

std::optional<editor::SpecialPiece> MapViewer::editor_special_piece() const {
    if (!m_editor || m_editor->objects.tool != EditorObjects::Tool::Build || !special_group(m_editor->objects.group)) {
        return std::nullopt;
    }
    const std::vector<editor::SpecialPiece> pieces = editor::special_pieces(m_buildings);
    if (pieces.empty()) {
        return std::nullopt;
    }
    return pieces[std::min(m_editor->objects.piece, pieces.size() - 1)];
}

std::optional<std::pair<std::uint16_t, sim::TilePos>> MapViewer::editor_special_origin(std::int64_t x,
                                                                                       std::int64_t y) const {
    const sim::World& world = m_state->world;
    const auto piece = editor_special_piece();
    const assets::BuildingType* b = piece ? m_buildings.by_id(piece->id) : nullptr;
    if (b == nullptr || x < 0 || y < 0 || x >= world.width() || y >= world.height()) {
        return std::nullopt;
    }
    const sim::World::Cell& c = world.cell(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
    if (c.island == sim::World::kSea) {
        return std::nullopt;
    }
    std::uint32_t w = 1;
    std::uint32_t h = 1;
    sim::rotated_size(*b, m_editor->objects.rotation, w, h);
    // The footprint about the mouse, as for a building.
    return std::pair{c.island,
                     sim::TilePos{static_cast<std::int32_t>(c.local_x) - static_cast<std::int32_t>((w - 1) / 2),
                                  static_cast<std::int32_t>(c.local_y) - static_cast<std::int32_t>((h - 1) / 2)}};
}

editor::SpecialRefusal MapViewer::editor_special_fits(std::int64_t x, std::int64_t y) const {
    const auto piece = editor_special_piece();
    const auto origin = editor_special_origin(x, y);
    if (!piece || !origin) {
        return editor::SpecialRefusal::NoIsland;
    }
    return editor::special_fits(m_state->world, m_buildings, origin->first, origin->second, *piece,
                                m_editor->objects.rotation);
}

const assets::BuildingType* MapViewer::editor_object_piece() const {
    if (!m_editor) {
        return nullptr;
    }
    if (special_group(m_editor->objects.group)) {
        const auto piece = editor_special_piece();
        return piece ? m_buildings.by_id(piece->id) : nullptr;
    }
    const auto groups = object_groups();
    if (groups.empty()) {
        return nullptr;
    }
    const ui::BuildCategory& c = editor_group(*groups[m_editor->objects.group % groups.size()], m_buildings);
    const auto id = c.at(std::min(m_editor->objects.piece, c.size() - 1));
    return id ? m_buildings.by_id(*id) : nullptr;
}

void MapViewer::editor_object_model(EditorModel& m) const {
    m.objects = m_editor->objects;
    const auto groups = object_groups();
    m.object_groups = object_group_count();
    const bool special = special_group(m_editor->objects.group);
    if (special) {
        const std::vector<editor::SpecialPiece> pieces = editor::special_pieces(m_buildings);
        m.object_pieces = pieces.size();
        m.object_group = ui::tr("editor.objects.group.special");
        if (!pieces.empty()) {
            const editor::SpecialPiece& p = pieces[std::min(m_editor->objects.piece, pieces.size() - 1)];
            m.object_name = special_name(p, m_buildings);
        }
    } else if (!groups.empty()) {
        const ui::BuildCategory& c = editor_group(*groups[m_editor->objects.group % groups.size()], m_buildings);
        m.object_pieces = c.size();
        const std::size_t index = std::min(m_editor->objects.piece, c.size() - 1);
        const std::vector<std::string> none;
        const assets::TextTable* texts = m_hud ? m_hud->texts() : nullptr;
        std::string name = texts != nullptr ? c.name(index, texts->section(c.names)) : c.name(index, none);
        if (const assets::BuildingType* shown = m_buildings.by_id(c.at(index).value_or(0));
            shown != nullptr && c.button == kLandscapeGroup) {
            if (std::string own = landscape_name(*shown); !own.empty()) {
                name = std::move(own);
            }
        }
        if (name.empty()) {
            const assets::BuildingType* b = m_buildings.by_id(c.at(index).value_or(0));
            name = b != nullptr ? editor_building_name(*b, m_buildings, texts)
                                : ui::tr("editor.prop.building_number", {std::to_string(c.at(index).value_or(0))});
        }
        m.object_name = std::move(name);
        m.object_group = ui::tr("editor.objects.group." + std::to_string(c.button));
    }
    if (const assets::BuildingType* b = editor_object_piece()) {
        m.object_turns = b->rotate > 0 || b->size_x != b->size_y;
    }
    using Tool = EditorObjects::Tool;
    const Tool tool = m_editor->objects.tool;
    m.object_ownerless = tool == Tool::Build && special;
    if (tool == Tool::Template) {
        m.object_pieces = m_templates ? m_templates->all().size() : 0;
        m.object_turns = true;
        const BuildTemplate* t = editor_template();
        m.object_name = t != nullptr ? t->name : std::string();
    }
    if (tool == Tool::Territory) {
        const std::size_t side = editor::kBrushSizes[std::min(m.objects.brush, editor::kBrushSizes.size() - 1)];
        m.object_pieces = editor::kBrushSizes.size();
        m.object_turns = false;
        m.object_name = ui::tr("editor.objects.brush_size", {std::to_string(side)});
    }
    if (tool == Tool::Resource) {
        m.object_pieces = editor::kResources;
        m.object_turns = false;
        m.object_name =
            ui::tr("editor.objects.resource." + std::to_string(std::min(m.objects.resource, editor::kResources - 1)));
    }
    if (tool == Tool::Ship || tool == Tool::Unit) {
        const std::vector<std::uint16_t> figures = editor_figures(tool);
        m.object_pieces = figures.size();
        m.object_turns = true;
        m.object_name.clear();
        if (!figures.empty()) {
            const std::size_t index =
                std::min(tool == Tool::Ship ? m.objects.ship : m.objects.unit, figures.size() - 1);
            const std::uint16_t figure = figures[index];
            const char* key = tool == Tool::Ship ? "editor.objects.ship." : "editor.objects.unit.";
            if (const assets::OwnShip* own =
                    tool == Tool::Ship ? assets::find_own_ship(m_mods.rules.own_ships, figure) : nullptr) {
                m.object_name = own->name(ui::current_language());
            } else if (const assets::OwnUnit* unit =
                           tool == Tool::Unit ? assets::find_own_unit(m_mods.rules.own_units, figure) : nullptr) {
                m.object_name = unit->name(ui::current_language());
            } else if (figure == assets::figure::kPirate) {
                m.object_name = ui::tr("editor.objects.ship.pirate");
            } else if (figure == assets::figure::kTrader) {
                m.object_name = ui::tr("editor.objects.ship.trader");
            } else if (figure == assets::figure::kSpearman) {
                m.object_name = ui::tr("editor.objects.unit.spearman");
            } else if (tool == Tool::Unit && figure == assets::figure::kTradeCart) {
                m.object_name = ui::tr("editor.objects.unit.cart");
            } else if (const std::string name = tool == Tool::Unit ? editor_unit_name(figure) : std::string();
                       !name.empty()) {
                m.object_name = name;  // as the game names it (in the installed game's language)
            } else if (index < 4) {
                m.object_name = ui::tr(key + std::to_string(index));
            } else {
                m.object_name = std::to_string(figure);
            }
        }
    }
    m.recent_objects = m_editor->recent_objects;
    const auto owners = object_owners(m_editor->document.world(), tool == Tool::Ship, editor_cart());
    m.object_owners = owners.size();
    if (!owners.empty()) {
        const sim::World& world = m_editor->document.world();
        const sim::PlayerId owner = owners[m_editor->objects.owner % owners.size()];
        m.object_neutral = neutral_owner(world, owner);
        m.object_owner = owner_label(world, owner);
    }
}

std::optional<render::TileLighting> MapViewer::editor_lighting() const {
    const EditorPanel* panel = m_hud ? m_hud->editor_panel() : nullptr;
    if (m_editor->objects.tool != EditorObjects::Tool::Build || panel == nullptr ||
        panel->page() != EditorPanel::Page::Objects || m_editor->placing) {
        return std::nullopt;
    }
    const assets::BuildingType* b = editor_object_piece();
    if (b == nullptr || special_group(m_editor->objects.group)) {
        return std::nullopt;
    }
    const sim::World& world = m_editor->document.world();
    const auto owners = object_owners(world);
    if (owners.empty()) {
        return std::nullopt;
    }
    const sim::PlayerId owner = owners[m_editor->objects.owner % owners.size()];
    if (world.player(owner) == nullptr || neutral_owner(world, owner)) {
        return std::nullopt;  // the neutral buildings have no land of their own
    }
    render::TileLighting l = render::TileLighting::territory(owner);
    const auto tile = m_input->tile_at_mouse();
    if (tile && shows_catchment(*b) && world.contains(tile->x, tile->y) &&
        !m_hud->covers(static_cast<std::int32_t>(m_input->mouse_x()), static_cast<std::int32_t>(m_input->mouse_y()))) {
        const sim::World::Cell& c = world.cell(tile->x, tile->y);
        if (c.island != sim::World::kSea) {
            l.outline(world_catchment(c.island, sim::catchment_of(*b, m_editor->objects.rotation,
                                                                  sim::TilePos{static_cast<std::int32_t>(c.local_x),
                                                                               static_cast<std::int32_t>(c.local_y)})));
        }
    }
    return l;
}

const sim::City* MapViewer::editor_picked_city() const {
    if (!m_editor || m_editor->pick.kind != EditorPick::Kind::Building) {
        return nullptr;
    }
    const sim::World& world = m_editor->document.world();
    const EditorPick& pick = m_editor->pick;
    if (pick.island >= world.islands().size()) {
        return nullptr;
    }
    const auto at = sim::building_at(world, m_buildings, pick.island,
                                     {static_cast<std::int32_t>(pick.x), static_cast<std::int32_t>(pick.y)});
    return at ? world.city(pick.island, at->city) : nullptr;
}

void MapViewer::editor_city_model(EditorModel& m) const {
    const sim::City* c = editor_picked_city();
    if (c == nullptr) {
        return;
    }
    const sim::World& world = m_editor->document.world();
    EditorCity city;
    city.name = c->name;
    city.owner = owner_label(world, c->owner);
    const auto* panel = m_hud ? m_hud->editor_panel() : nullptr;
    const bool trading = panel != nullptr && (panel->page() == EditorPanel::Page::CityTrade ||
                                              panel->page() == EditorPanel::Page::CityWare);
    if (panel != nullptr && panel->page() != EditorPanel::Page::CityGoods &&
        panel->page() != EditorPanel::Page::Selection && !trading) {
        m.city = std::move(city);  // the stock only where it shows: its room takes a look at every building
        return;
    }
    city.room = editor::city_room(world, m_buildings, c->island, c->index);
    const assets::TextTable* texts = m_hud ? m_hud->texts() : nullptr;
    const std::vector<std::string> names = texts != nullptr ? texts->section("WARE") : std::vector<std::string>{};
    for (const std::uint8_t ware : world.goods().trade_wares()) {
        EditorGood g;
        g.ware = ware;
        if (const assets::OwnGood* own = world.goods().own(ware)) {
            g.name = own->name(ui::current_language());
        } else {
            g.name = ware < names.size() ? names[ware] : std::to_string(ware);
        }
        g.amount = ware < c->goods.size() ? c->goods[ware] : 0;
        if (trading) {
            EditorTrade t;
            t.ware = ware;
            t.name = g.name;
            t.stock = g.amount;
            t.route_keep = c->route_keep_of(ware);
            if (const sim::City::Trade* trade = c->trade_of(ware)) {
                t.mode = trade->sell  ? EditorTradeMode::Sell
                         : trade->buy ? EditorTradeMode::Buy
                                      : EditorTradeMode::None;
                t.price = trade->sell ? trade->sell_price : trade->buy_price;
                t.amount = trade->sell ? trade->keep : trade->limit;
            }
            const sim::TradePriceRange range = sim::trade_price_range(world, ware);
            t.min_price = range.min;
            t.max_price = range.max;
            city.trade.push_back(std::move(t));
        }
        city.goods.push_back(std::move(g));
    }
    city.natives = world.acts_as(c->owner, sim::FactionBehaviour::Natives);
    city.pirates = world.acts_as(c->owner, sim::FactionBehaviour::Pirates);
    if (trading) {
        const sim::TradeSlots slots = sim::trade_slots(world, m_buildings, *c);
        city.sells = slots.sells;
        city.buys = slots.buys;
        city.max_sells = slots.max_sells;
        city.max_buys = slots.max_buys;
    }
    m.city = std::move(city);
}

void MapViewer::editor_ship_model(EditorModel& m) const {
    if (m_editor->pick.kind != EditorPick::Kind::Ship) {
        return;
    }
    const sim::World& world = m_editor->document.world();
    const sim::Ship* s = world.ship(m_editor->pick.id);
    if (s == nullptr) {
        return;
    }
    const assets::TextTable* texts = m_hud ? m_hud->texts() : nullptr;
    const std::vector<std::string> names = texts != nullptr ? texts->section("WARE") : std::vector<std::string>{};
    const auto ware_name = [&](std::uint8_t ware) {
        if (const assets::OwnGood* own = world.goods().own(ware)) {
            return own->name(ui::current_language());
        }
        return ware < names.size() ? names[ware] : std::to_string(ware);
    };
    EditorShip ship;
    ship.name = ship_name(*s);
    ship.owner = owner_label(world, s->owner);
    ship.can_change_owner = editor::ship_transferable(world, s->id);
    const std::int32_t first_icon = m_hud ? m_hud->ware_icon() : 0;
    ship.room = sim::hold_capacity(*s);
    // The holds the ship has in the game (the rule "Large ships" adds two to the large merchant
    // ship): those it lacks yet are shown empty, and a hold the game drops only while it holds something.
    std::vector<sim::CargoSlot> cargo = s->cargo;
    if (!s->cart()) {
        const std::size_t holds = editor::game_holds(world, m_figures, editor_game_rules(), s->figure);
        std::size_t used = 0;
        for (std::size_t i = 0; i < cargo.size(); ++i) {
            used = cargo[i].ware != 0 ? i + 1 : used;
        }
        cargo.resize(std::max(holds, used));
    }
    for (const sim::CargoSlot& slot : cargo) {
        const std::string name = slot.ware == 0 ? std::string()
                                 : sim::is_soldier_ware(slot.ware)
                                     ? editor_unit_name(static_cast<std::uint16_t>(sim::hold_unit(slot)))
                                     : ware_name(slot.ware);
        ship.holds.push_back(EditorGood{slot.ware, name, slot.ware != 0 ? slot.amount : 0U, 0, sim::units_in(slot)});
    }
    for (const std::uint8_t ware : world.goods().trade_wares()) {
        ship.wares.push_back(EditorGood{ware, ware_name(ware), 0, ui::ware_sprite(first_icon, world.goods(), ware)});
    }
    // A ship (not a cart) takes the original's four kinds of land units, one to a hold, or two by the
    // rule "Troops on warships"; its cannons, and an offer for sale where its owner is a human or computer.
    if (!s->cart()) {
        ship.units_per_hold =
            static_cast<std::uint32_t>(editor::game_units_per_hold(world, m_figures, editor_game_rules(), s->figure));
        for (const std::uint32_t family : assets::figure::kUnitFamilies) {
            if (m_figures.get(family) != nullptr) {
                const std::uint8_t ware = sim::unit_ware(family);
                ship.units.push_back(EditorGood{ware, editor_unit_name(static_cast<std::uint16_t>(family)), 0,
                                                ui::ware_sprite(first_icon, world.goods(), ware)});
            }
        }
        if (const assets::FigureType* type = m_figures.get(s->figure)) {
            ship.max_cannons = type->ship.max_cannons;
        }
        ship.cannons = s->cannons;
        ship.for_sale = s->for_sale;
        ship.sale_factor = s->sale_factor;
        ship.sale_price =
            static_cast<std::int32_t>(std::uint64_t{m_figures.ship_value(s->figure)} * s->sale_factor / 128U);
        ship.can_sell = editor::ship_sellable(world, s->owner);
    }
    // The route: its stops by the cities it can go to, their wares.
    ship.cart = s->cart();
    const std::vector<sim::Target> targets = editor_route_targets(*s);
    ship.route_targets.push_back(ui::tr("editor.ship.route_none"));
    for (const sim::Target& t : targets) {
        const sim::City* c = world.city(t.island, t.city);
        ship.route_targets.push_back(c != nullptr ? c->name : std::string());
    }
    const std::size_t stops = s->cart() ? sim::kCartStops : sim::TradeRoute::kStops;
    const std::size_t entries = std::min(sim::usable_route_entries(*s, m_figures), sim::RouteStop::kEntries);
    for (std::size_t i = 0; i < stops; ++i) {
        const sim::RouteStop& from = s->route.stops[i];
        EditorRouteStop stop;
        const auto at = std::find(targets.begin(), targets.end(), from.target);
        stop.target = at == targets.end() ? 0 : static_cast<std::size_t>(at - targets.begin()) + 1;
        for (std::size_t e = 0; e < entries; ++e) {
            const sim::RouteEntry& v = from.entries[e];
            stop.entries.push_back(
                EditorRouteEntry{v.ware, v.ware != 0 ? ware_name(v.ware) : std::string(), v.unload, v.amount});
        }
        ship.stops.push_back(std::move(stop));
    }
    ship.route_active = s->route.active;
    m.ship = std::move(ship);
}

std::string MapViewer::editor_unit_name(std::uint16_t figure) const {
    if (const assets::OwnUnit* unit = assets::find_own_unit(m_mods.rules.own_units, figure)) {
        return unit->name(ui::current_language());
    }
    const assets::FigureType* type = m_figures.get(figure);
    const assets::TextTable* texts = m_hud ? m_hud->texts() : nullptr;
    if (type == nullptr || texts == nullptr || type->kind < 1 || type->kind > 4) {
        return {};
    }
    // [FIGKIND] by the figure's kind, as the game's unit panel names it.
    const std::vector<std::string>& lines = texts->section("FIGKIND");
    const auto kind = static_cast<std::size_t>(type->kind);
    return kind < lines.size() ? lines[kind] : std::string();
}

void MapViewer::editor_unit_model(EditorModel& m) const {
    if (m_editor->pick.kind != EditorPick::Kind::Soldier) {
        return;
    }
    const sim::Soldier* s = m_editor->document.world().soldier(m_editor->pick.id);
    if (s == nullptr) {
        return;
    }
    EditorUnit unit;
    unit.patrol = s->patrol.active;
    unit.picking = m_editor->patrol_for == s->id;
    m.unit = unit;
}

void MapViewer::editor_unit_request(const EditorRequest& request) {
    if (m_editor->pick.kind != EditorPick::Kind::Soldier ||
        m_editor->document.world().soldier(m_editor->pick.id) == nullptr) {
        return;
    }
    if (request.kind == EditorRequest::Kind::UnitPatrol) {
        if (m_editor->patrol_for) {
            m_editor->patrol_for.reset();  // the button again: no patrol set after all
            m_editor->notice.clear();
            return;
        }
        m_editor->placing.reset();
        m_editor->patrol_for = m_editor->pick.id;
        editor_notice(ui::tr("editor.unit.patrol_pick"), false, "choosing where a unit patrols to");
        return;
    }
    m_editor->patrol_for.reset();
    if (editor_perform(editor::stop_patrol(m_editor->document.world(), m_editor->pick.id))) {
        editor_notice(ui::tr("editor.unit.patrol_ended"), false, "patrol ended");
    }
}

void MapViewer::editor_set_patrol(const render::TilePos& tile) {
    const std::uint32_t id = *m_editor->patrol_for;
    m_editor->patrol_for.reset();
    auto op = editor::set_patrol(m_editor->document.world(), m_buildings, id, tile.x, tile.y);
    if (!op) {
        const bool no_way = op.error().code == annokit::core::ErrorCode::Unsupported;
        editor_notice(ui::tr(no_way ? "editor.unit.patrol_no_way" : "editor.unit.patrol_refused"), true,
                      op.error().message);
        return;
    }
    m_editor->document.perform(std::move(op).value());
    editor_notice(ui::tr("editor.unit.patrol_set"), false, "patrol set");
}

std::vector<sim::Target> MapViewer::editor_route_targets(const sim::Ship& ship) const {
    // A ship's: every city with a Kontor; a cart's: those of its island, as the game's route window.
    const sim::World& world = m_editor->document.world();
    std::optional<std::uint16_t> island;
    if (ship.cart()) {
        if (!world.contains(ship.x, ship.y) || world.cell(ship.x, ship.y).island == sim::World::kSea) {
            return {};
        }
        island = world.cell(ship.x, ship.y).island;
    }
    std::vector<sim::Target> out;
    for (const sim::City& c : world.cities()) {
        if (c.warehouse_x && c.warehouse_y && (!island || c.island == *island)) {
            out.push_back(sim::Target::city_of(c.island, c.index));
        }
    }
    return out;
}

void MapViewer::editor_ship_request(const EditorRequest& request) {
    if (m_editor->pick.kind != EditorPick::Kind::Ship) {
        return;
    }
    const sim::World& world = m_editor->document.world();
    if (request.kind == EditorRequest::Kind::ShipRoute) {
        const sim::Ship* s = world.ship(m_editor->pick.id);
        if (s == nullptr) {
            return;
        }
        using What = EditorRequest::Route::What;
        const EditorRequest::Route& r = request.route;
        sim::RouteEdit e;
        e.stop = static_cast<std::uint8_t>(std::min<std::size_t>(r.stop, sim::TradeRoute::kStops - 1));
        if (r.what == What::Active) {
            e.op = r.on ? sim::RouteEdit::Op::Start : sim::RouteEdit::Op::Stop;
        } else if (r.what == What::Target) {
            const std::vector<sim::Target> targets = editor_route_targets(*s);
            if (r.target == 0 || r.target > targets.size()) {
                e.op = sim::RouteEdit::Op::ClearStop;
            } else {
                e.op = sim::RouteEdit::Op::SetStop;
                e.target = targets[r.target - 1];
            }
        } else {
            e.op = sim::RouteEdit::Op::SetEntry;
            e.entry = static_cast<std::uint8_t>(std::min<std::size_t>(r.entry, sim::RouteStop::kEntries - 1));
            e.value = sim::RouteEntry{r.value.ware, r.value.unload, r.value.ware != 0 ? r.value.amount : 0U};
        }
        auto op = editor::edit_route(world, m_buildings, m_figures, m_editor->pick.id, e);
        if (!op) {
            const bool no_way = op.error().code == annokit::core::ErrorCode::OutOfRange;
            editor_notice(ui::tr(no_way ? "editor.ship.route_no_way" : "editor.ship.route_refused"), true,
                          op.error().message);
            return;
        }
        m_editor->document.perform(std::move(op).value());
        m_editor->notice.clear();
        return;
    }
    if (request.kind == EditorRequest::Kind::MoveShip || request.kind == EditorRequest::Kind::CopyShip) {
        const sim::Ship* s = world.ship(m_editor->pick.id);
        if (s == nullptr || s->cart()) {
            return;
        }
        EditorSession::Placing p;
        p.kind = request.kind == EditorRequest::Kind::MoveShip ? EditorSession::Placing::Kind::MoveShip
                                                               : EditorSession::Placing::Kind::CopyShip;
        p.ship = s->id;
        p.width = 1;
        p.height = 1;
        p.page = EditorPanel::Page::Selection;
        m_editor->placing = std::move(p);
        editor_notice(ui::tr("editor.ship.placing"), false, "placing a ship");
        return;
    }
    if (request.kind == EditorRequest::Kind::ShipOwner) {
        const sim::Ship* s = world.ship(m_editor->pick.id);
        if (s == nullptr || !editor::ship_transferable(world, s->id)) {
            return;
        }
        // The next player, the natives or the pirates, forward or back; not the free trader.
        std::vector<sim::PlayerId> owners = object_owners(world, true, false, true);
        std::erase_if(owners, [&](sim::PlayerId p) { return world.acts_as(p, sim::FactionBehaviour::Trader); });
        const auto now = std::find(owners.begin(), owners.end(), s->owner);
        if (owners.empty() || (owners.size() == 1 && now != owners.end())) {
            return;
        }
        std::size_t next = 0;
        if (now != owners.end()) {
            const auto at = static_cast<std::size_t>(now - owners.begin());
            next = (at + (request.index == 1 ? 1 : owners.size() - 1)) % owners.size();
        }
        if (editor_perform(editor::set_ship_owner(world, s->id, owners[next]))) {
            editor_notice(ui::tr("editor.ship.owner_changed", {owner_label(world, owners[next])}), false,
                          "ship owner changed");
        }
        return;
    }
    if (request.kind == EditorRequest::Kind::ShipName) {
        if (editor_perform(editor::rename_ship(world, m_editor->pick.id, request.name))) {
            editor_notice(ui::tr("editor.ship.renamed", {request.name}), false, "ship renamed");
        }
        return;
    }
    if (request.kind == EditorRequest::Kind::ShipCannons) {
        if (editor_perform(editor::set_ship_cannons(world, m_figures, m_editor->pick.id, request.amount))) {
            m_editor->notice.clear();
        }
        return;
    }
    if (request.kind == EditorRequest::Kind::HoldUnits) {
        const sim::Ship* s = world.ship(m_editor->pick.id);
        const std::size_t per_hold =
            s != nullptr ? editor::game_units_per_hold(world, m_figures, editor_game_rules(), s->figure) : 1U;
        if (editor_perform(editor::set_hold_units(world, m_editor->pick.id, request.index, request.amount, per_hold))) {
            m_editor->notice.clear();
        }
        return;
    }
    if (request.kind == EditorRequest::Kind::ShipSale) {
        const auto factor =
            static_cast<std::uint16_t>(std::min<std::uint32_t>(request.amount, sim::ShipCommand::kMaxSaleFactor));
        if (editor_perform(editor::set_ship_for_sale(world, m_editor->pick.id, request.index != 0, factor))) {
            m_editor->notice.clear();
        }
        return;
    }
    const sim::Ship* loaded = world.ship(m_editor->pick.id);
    const std::size_t holds = loaded != nullptr && !loaded->cart()
                                  ? editor::game_holds(world, m_figures, editor_game_rules(), loaded->figure)
                                  : 0U;
    auto op = editor::set_ship_cargo(world, m_editor->pick.id, request.index, request.ware, request.amount, holds);
    if (!op) {
        editor_notice(op.error().message, true, op.error().message);
        return;
    }
    m_editor->document.perform(std::move(op).value());
    m_editor->notice.clear();
}

void MapViewer::editor_place_ship(const render::TilePos& tile) {
    const EditorSession::Placing p = *m_editor->placing;
    const bool moving = p.kind == EditorSession::Placing::Kind::MoveShip;
    const sim::World& world = m_editor->document.world();
    auto op = moving ? editor::move_ship(world, m_buildings, p.ship, tile.x, tile.y)
                     : editor::copy_ship(world, m_buildings, p.ship, tile.x, tile.y);
    if (!op) {
        // Still in hand: another place may do.
        const bool taken =
            editor::ship_fits(world, m_buildings, tile.x, tile.y, moving ? p.ship : 0U) == editor::UnitRefusal::Taken;
        editor_notice(ui::tr(taken ? "editor.objects.refused.ship_near" : "editor.objects.refused.water"), true,
                      op.error().message);
        return;
    }
    m_editor->document.perform(std::move(op).value());
    editor_islands_changed();
    m_editor->placing.reset();
    if (!moving) {
        m_editor->pick.id = m_editor->document.world().ships().back().id;  // the copy is the one shown
    }
    editor_notice(ui::tr(moving ? "editor.ship.moved" : "editor.ship.copied"), false,
                  moving ? "ship moved" : "ship copied");
}

void MapViewer::editor_city_request(const EditorRequest& request) {
    const sim::City* c = editor_picked_city();
    if (c == nullptr) {
        return;
    }
    const sim::World& world = m_editor->document.world();
    const std::uint16_t island = c->island;
    const std::uint8_t index = c->index;
    using Kind = EditorRequest::Kind;
    if (request.kind == Kind::RenameCity) {
        auto op = editor::rename_city(world, island, index, request.name);
        if (!op) {
            editor_notice(op.error().message, true, op.error().message);
            return;
        }
        m_editor->document.perform(std::move(op).value());
        editor_notice(ui::tr("editor.city.renamed", {request.name}), false, "city renamed");
    } else if (request.kind == Kind::CityGoods) {
        auto op = editor::set_city_goods(world, m_buildings, island, index, static_cast<std::uint8_t>(request.index),
                                         request.amount);
        if (op) {
            m_editor->document.perform(std::move(op).value());
            m_editor->notice.clear();
        }
    } else if (request.kind == Kind::CityTrade) {
        sim::TradeSetting setting;
        setting.ware = static_cast<std::uint8_t>(request.index);
        setting.mode = request.trade.mode == EditorTradeMode::Sell  ? sim::TradeSetting::Mode::Sell
                       : request.trade.mode == EditorTradeMode::Buy ? sim::TradeSetting::Mode::Buy
                                                                    : sim::TradeSetting::Mode::None;
        setting.price = request.trade.price;
        setting.amount = request.trade.amount;
        auto op = editor::set_city_trade(world, m_buildings, island, index, setting);
        if (op) {
            m_editor->document.perform(std::move(op).value());
            m_editor->notice.clear();
        } else if (op.error().code == annokit::core::ErrorCode::Unsupported &&
                   setting.mode != sim::TradeSetting::Mode::None && !setting.price && !setting.amount) {
            editor_notice(ui::tr("editor.trade.no_slot"), true, op.error().message);
        }
    } else if (request.kind == Kind::CityRouteKeep) {
        auto op = editor::set_route_keep(world, m_buildings, island, index, static_cast<std::uint8_t>(request.index),
                                         request.amount);
        if (op) {
            m_editor->document.perform(std::move(op).value());
            m_editor->notice.clear();
        }
    } else if (request.kind == Kind::CityTradeReset) {
        auto op = editor::reset_city_trade(world, island, index);
        if (op) {
            m_editor->document.perform(std::move(op).value());
            editor_notice(ui::tr("editor.trade.reset"), false, "city trade reset");
        }
    } else if (request.kind == Kind::CityOwner) {
        // The next player, the natives or the pirates that can take the city, forward or back.
        const auto owners = object_owners(world, false, false, true);
        const auto now = std::find(owners.begin(), owners.end(), c->owner);
        const std::size_t start = now == owners.end() ? 0 : static_cast<std::size_t>(now - owners.begin());
        for (std::size_t step = 1; step < owners.size(); ++step) {
            const std::size_t i =
                request.index == 1 ? (start + step) % owners.size() : (start + owners.size() - step) % owners.size();
            auto op = editor::change_city_owner(world, island, index, owners[i]);
            if (op) {
                m_editor->document.perform(std::move(op).value());
                editor_islands_changed();
                editor_notice(ui::tr("editor.city.owner_changed", {owner_label(m_editor->document.world(), owners[i])}),
                              false, "city owner changed");
                return;
            }
        }
        editor_notice(ui::tr("editor.city.no_owner"), true, "no player can take the city");
    }
}

void MapViewer::editor_objects_request(const EditorRequest& request) {
    EditorObjects o = request.objects;
    o.rotation &= 3U;
    if (o.tool == EditorObjects::Tool::Template && m_editor->objects.tool != EditorObjects::Tool::Template) {
        template_store().load();  // saved in a game meanwhile
        show_templates();
    }
    m_editor->objects = o;
    m_editor->notice.clear();
    editor_neutral_owner();
}

void MapViewer::editor_neutral_owner() {
    const sim::World& world = m_editor->document.world();
    const sim::PlayerId owner = editor_object_owner();
    // The natives or the pirates chosen on a map without them: the world gets their slot.
    if (const std::optional<editor::Neutral> party = missing_party(world, owner)) {
        auto op = editor::add_party(world, *party);
        if (!op) {
            editor_notice(op.error().message, true, op.error().message);
            return;
        }
        m_editor->document.perform(std::move(op).value());
        return;
    }
    if (owner != editor::kNeutralSlot || world.player(owner) != nullptr) {
        return;
    }
    // The neutral buildings chosen for the first time: the world gets their player, which then
    // stands in the list of owners where its slot stood.
    auto op = editor::add_neutral(world);
    if (!op) {
        editor_notice(op.error().message, true, op.error().message);
        return;
    }
    m_editor->document.perform(std::move(op).value());
}

const BuildTemplate* MapViewer::editor_template() const {
    if (!m_editor || !m_templates || m_templates->all().empty()) {
        return nullptr;
    }
    const std::vector<BuildTemplate>& all = m_templates->all();
    return &all[std::min(m_editor->objects.stamp, all.size() - 1)];
}

std::optional<sim::BuildOrder> MapViewer::editor_template_order(std::int64_t x, std::int64_t y) const {
    const sim::World& world = m_editor->document.world();
    const BuildTemplate* t = editor_template();
    const sim::PlayerId owner = editor_object_owner();
    if (t == nullptr || owner == sim::kNoPlayer || x < 0 || y < 0 || x >= world.width() || y >= world.height()) {
        return std::nullopt;
    }
    const sim::World::Cell& c = world.cell(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
    if (c.island == sim::World::kSea) {
        return std::nullopt;
    }
    BuildTool::Layout layout = t->layout;
    layout.rotate(m_editor->objects.rotation & 3);
    // The template hangs at the mouse by its middle, as in the copy tool's hand, and keeps its
    // buildings' rotations.
    sim::BuildOrder order;
    order.player = owner;
    order.island = c.island;
    order.free = true;
    order.orient_to_road = false;
    const std::int32_t ox = static_cast<std::int32_t>(c.local_x) - (layout.width - 1) / 2;
    const std::int32_t oy = static_cast<std::int32_t>(c.local_y) - (layout.height - 1) / 2;
    for (const BuildTool::Layout::Item& item : layout.items) {
        if (m_buildings.by_id(item.building) != nullptr) {
            order.items.push_back(sim::BuildItem{item.building, ox + item.x, oy + item.y, item.rotation, 0});
        }
    }
    if (order.items.empty()) {
        return std::nullopt;
    }
    return order;
}

void MapViewer::editor_place_template(std::int64_t x, std::int64_t y) {
    (void)template_store();  // read on first use
    editor_neutral_owner();  // an undo took it away
    if (editor_object_owner() == sim::kNoPlayer) {
        editor_notice(ui::tr("editor.objects.note.no_players"), true, "no owner");
        return;
    }
    if (editor_template() == nullptr) {
        editor_notice(ui::tr("editor.objects.note.no_templates"), true, "no template");
        return;
    }
    const auto order = editor_template_order(x, y);
    if (!order) {
        editor_notice(ui::tr("editor.objects.refused.island"), true, "template not on an island");
        return;
    }
    const std::size_t items = order->items.size();
    editor::PlacedBuildings placed =
        editor::place_buildings(m_editor->document.world(), m_buildings, *order, m_city_names,
                                own_city_name(m_editor->document.world(), order->player));
    if (!placed.step) {
        if (!placed.plan.items.empty()) {
            editor_notice(build_refusal(placed.plan.items.front().refusal), true, "template refused");
        }
        return;
    }
    m_editor->document.perform(std::move(placed.step));
    editor_islands_changed();
    m_editor->notice.clear();
    editor_remember_object();
    if (placed.plan.placed < items) {
        // Some of it did not fit: say how much stands.
        editor_notice(
            ui::tr("editor.objects.template_part", {std::to_string(placed.plan.placed), std::to_string(items)}), false,
            "template placed in part");
    }
}

std::optional<sim::BuildOrder> MapViewer::editor_object_order(std::int64_t x, std::int64_t y) const {
    const sim::World& world = m_state->world;
    const assets::BuildingType* b = editor_object_piece();
    const auto owners = object_owners(world);
    if (special_group(m_editor->objects.group) || b == nullptr || owners.empty() || x < 0 || y < 0 ||
        x >= world.width() || y >= world.height()) {
        return std::nullopt;
    }
    if (m_editor->object_coast && m_editor->object_from) {
        // The island the drag began on; its other end may lie in the sea.
        const auto [from_x, from_y] = *m_editor->object_from;
        if (from_x < 0 || from_y < 0 || from_x >= world.width() || from_y >= world.height()) {
            return std::nullopt;
        }
        const std::uint16_t island =
            world.cell(static_cast<std::uint32_t>(from_x), static_cast<std::uint32_t>(from_y)).island;
        if (island == sim::World::kSea || b->kind != assets::kind::kWall) {
            return std::nullopt;
        }
        const sim::WorldIsland& isl = world.islands()[island];
        const auto local = [&](std::int64_t wx, std::int64_t wy) {
            return sim::TilePos{static_cast<std::int32_t>(wx - std::int64_t{isl.x}),
                                static_cast<std::int32_t>(wy - std::int64_t{isl.y})};
        };
        sim::BuildOrder walls;
        walls.player = owners[m_editor->objects.owner % owners.size()];
        walls.island = island;
        walls.free = true;
        walls.items = coast_walls(isl.map, m_buildings, walls.player, *b, local(from_x, from_y), local(x, y));
        return walls.items.empty() ? std::nullopt : std::optional(std::move(walls));
    }
    const sim::World::Cell& c = world.cell(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
    if (c.island == sim::World::kSea) {
        return std::nullopt;
    }
    std::uint32_t fw = 0;
    std::uint32_t fh = 0;
    sim::rotated_size(*b, m_editor->objects.rotation, fw, fh);
    sim::BuildOrder order;
    order.player = owners[m_editor->objects.owner % owners.size()];
    order.island = c.island;
    order.free = true;
    order.orient_to_road = false;  // the rotation chosen in the editor, also next to a road
    // The footprint about the mouse, as the build tool lays it.
    const auto item = [&](std::uint8_t rotation, std::int32_t dx, std::int32_t dy) {
        std::uint32_t w = 0;
        std::uint32_t h = 0;
        sim::rotated_size(*b, rotation, w, h);
        const std::int32_t ix = static_cast<std::int32_t>(c.local_x) - static_cast<std::int32_t>((w - 1) / 2) + dx;
        const std::int32_t iy = static_cast<std::int32_t>(c.local_y) - static_cast<std::int32_t>((h - 1) / 2) + dy;
        // A house in one of its looks, as the build menu lays it; the same tile keeps its look.
        return sim::BuildItem{building_look(m_buildings, *b, kEditorLookSeed, c.island, ix, iy), ix, iy, rotation, 0};
    };
    order.items.push_back(item(m_editor->objects.rotation, 0, 0));
    // A road over the shore becomes a pier turned to the sea, as a road dragged in the game does.
    const sim::IslandMap& map = world.islands()[c.island].map;
    sim::BuildItem& first = order.items.front();
    if (b->kind == sim::kind::kRoad && m_buildings.by_id(assets::id::kPier) != nullptr &&
        road_takes_pier(map, m_buildings, first.x, first.y)) {
        first.building = assets::id::kPier;
        first.rotation = sim::pier_rotation(map, m_buildings, first.x, first.y).value_or(first.rotation);
        return order;
    }
    // And a road over a river a bridge across it.
    if (const auto bridge = road_bridge(map, m_buildings, *b, first.x, first.y)) {
        first = *bridge;
        return order;
    }
    // A building that needs a coast, river or rock face where it stands exactly (a Kontor, a
    // shipyard, a mill, a mine): the nearest place and turn under the mouse where it fits.
    const sim::BuildRefusal refused = sim::plan_build(world, m_buildings, order).items.front().refusal;
    if (refused == sim::BuildRefusal::NoCoast || refused == sim::BuildRefusal::NoRiver ||
        refused == sim::BuildRefusal::NoRock) {
        const auto half = static_cast<std::int32_t>(std::max(fw, fh) / 2);
        for (std::int32_t d = 0; d <= half; ++d) {
            for (std::int32_t dy = -d; dy <= d; ++dy) {
                for (std::int32_t dx = -d; dx <= d; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) != d) {
                        continue;
                    }
                    for (std::uint8_t r = 0; r < 4; ++r) {
                        sim::BuildOrder tried = order;
                        tried.items.front() =
                            item(static_cast<std::uint8_t>((m_editor->objects.rotation + r) & 3U), dx, dy);
                        if (sim::plan_build(world, m_buildings, tried).placed > 0) {
                            return tried;
                        }
                    }
                }
            }
        }
    }
    return order;
}

const MapViewer::EditorHover& MapViewer::editor_object_hover(std::int64_t x, std::int64_t y) const {
    if (!m_editor_hover || m_editor_hover->tile != std::pair{x, y}) {
        EditorHover hover{{x, y}, editor_object_order(x, y), {}};
        if (hover.order) {
            hover.plan = sim::plan_build(m_state->world, m_buildings, *hover.order);
            (void)editor::refuse_second_city(m_state->world, *hover.order, hover.plan);
        }
        m_editor_hover = std::move(hover);
    }
    return *m_editor_hover;
}

std::optional<EditorObjects> MapViewer::editor_object_at(std::uint32_t x, std::uint32_t y) const {
    const sim::World& world = m_state->world;
    if (!m_editor || x >= world.width() || y >= world.height()) {
        return std::nullopt;
    }
    const sim::World::Cell& c = world.cell(x, y);
    if (c.island == sim::World::kSea) {
        return std::nullopt;
    }
    const auto at = sim::building_at(world, m_buildings, c.island,
                                     {static_cast<std::int32_t>(c.local_x), static_cast<std::int32_t>(c.local_y)});
    if (!at || at->type == nullptr) {
        return std::nullopt;
    }
    // A house in another look is the house of its class; a field the field of its crop.
    std::vector<std::uint32_t> ids{at->type->id};
    if (at->type->prod_kind == assets::prod::kHouse) {
        if (const assets::BuildingType* first = m_buildings.first_house(at->type->resident_class)) {
            ids.push_back(first->id);
        }
    }
    for (const assets::BuildingType* other :
         {sim::ripe_record(m_buildings, *at->type), sim::growing_record(m_buildings, *at->type)}) {
        if (other != nullptr) {
            ids.push_back(other->id);
        }
    }
    const auto groups = object_groups();
    for (std::size_t g = 0; g < groups.size(); ++g) {
        const ui::BuildCategory& cat = editor_group(*groups[g], m_buildings);
        for (const std::uint32_t id : ids) {
            const auto index = cat.index_of(id);
            if (!index) {
                continue;
            }
            EditorObjects o = m_editor->objects;
            o.tool = EditorObjects::Tool::Build;
            o.group = g;
            o.piece = *index;
            const sim::MapCell& cell = world.islands()[c.island].map.top(c.local_x, c.local_y);
            o.rotation = static_cast<std::uint8_t>(cell.rotation & 3U);
            const auto owners = object_owners(world);
            if (const auto it = std::find(owners.begin(), owners.end(), cell.owner); it != owners.end()) {
                o.owner = static_cast<std::size_t>(it - owners.begin());
            }
            return o;
        }
    }
    return std::nullopt;
}

void MapViewer::editor_object_ghost(
    const std::function<void(std::uint16_t island, std::uint32_t x, std::uint32_t y)>& keep) {
    const EditorPanel* panel = m_hud ? m_hud->editor_panel() : nullptr;
    if (!m_editor || panel == nullptr || panel->page() != EditorPanel::Page::Objects || m_editor->placing ||
        m_editor->preview_plan || m_editor->objects.tool != EditorObjects::Tool::Build ||
        special_group(m_editor->objects.group) ||
        m_hud->covers(static_cast<std::int32_t>(m_input->mouse_x()), static_cast<std::int32_t>(m_input->mouse_y()))) {
        return;
    }
    const auto tile = m_input->tile_at_mouse();
    if (!tile) {
        return;
    }
    const auto& [at_tile, order, plan] = editor_object_hover(tile->x, tile->y);
    if (!order) {
        return;
    }
    sim::World& world = m_state->world;
    sim::IslandMap& map = world.island(order->island).map;
    for (const sim::PlannedBuild& item : plan.items) {
        if (!item.ok() || item.type == nullptr) {
            continue;
        }
        std::uint32_t w = 1;
        std::uint32_t h = 1;
        sim::rotated_size(*item.type, item.rotation, w, h);
        if (!map.contains(item.x, item.y) ||
            !map.contains(item.x + static_cast<std::int32_t>(w) - 1, item.y + static_cast<std::int32_t>(h) - 1)) {
            continue;
        }
        for (std::uint32_t j = 0; j < h; ++j) {
            for (std::uint32_t i = 0; i < w; ++i) {
                keep(order->island, static_cast<std::uint32_t>(item.x) + i, static_cast<std::uint32_t>(item.y) + j);
            }
        }
        const sim::MapCell at = map.top(static_cast<std::uint32_t>(item.x), static_cast<std::uint32_t>(item.y));
        // A field is shown grown, a seedling would hardly be seen.
        const assets::BuildingType* shown = item.type;
        if (const assets::BuildingType* ripe = sim::ripe_record(m_buildings, *item.type)) {
            shown = ripe;
        }
        (void)map.build(*shown, item.x, item.y, item.rotation, 0, at.owner, at.city);
    }
}

bool MapViewer::editor_place_object(std::int64_t x, std::int64_t y, bool tell) {
    editor_neutral_owner();  // an undo took it away
    if (const auto piece = editor_special_piece()) {
        // A special object: without owner, on open land outside every city.
        const auto origin = editor_special_origin(x, y);
        if (!origin) {
            if (tell) {
                editor_notice(ui::tr("editor.objects.refused.island"), true, "special object not on an island");
            }
            return false;
        }
        auto op = editor::place_special(m_state->world, m_buildings, origin->first, origin->second, *piece,
                                        m_editor->objects.rotation);
        if (!op) {
            if (tell) {
                editor_notice(special_refusal(editor::special_fits(m_state->world, m_buildings, origin->first,
                                                                   origin->second, *piece, m_editor->objects.rotation)),
                              true, op.error().message);
            }
            return false;
        }
        (*op)->apply(m_state->world);
        editor::add_done_step(m_editor->object_steps, std::move(op).value());
        return true;
    }
    const auto order = editor_object_order(x, y);
    if (!order) {
        if (tell) {
            const bool owners = !object_owners(m_state->world).empty();
            editor_notice(ui::tr(owners ? "editor.objects.refused.island" : "editor.objects.note.no_players"), true,
                          "building not placed");
        }
        return false;
    }
    editor::PlacedBuildings placed = editor::place_buildings(m_state->world, m_buildings, *order, m_city_names,
                                                             own_city_name(m_state->world, order->player));
    if (!placed.step) {
        if (tell && !placed.plan.items.empty()) {
            editor_notice(build_refusal(placed.plan.items.front().refusal), true, "building refused");
        }
        return false;
    }
    placed.step->apply(m_state->world);
    editor::add_done_step(m_editor->object_steps, std::move(placed.step));
    return true;
}

bool MapViewer::editor_along_river(std::int64_t x, std::int64_t y, bool step_x) const {
    const sim::World& world = m_state->world;
    if (x < 0 || y < 0 || x >= world.width() || y >= world.height()) {
        return false;
    }
    const sim::World::Cell& c = world.cell(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
    return c.island != sim::World::kSea &&
           sim::river_along(world.islands()[c.island].map, m_buildings, static_cast<std::int32_t>(c.local_x),
                            static_cast<std::int32_t>(c.local_y), step_x);
}

bool MapViewer::editor_objects_stroke(std::optional<render::TilePos> tile, Stroke phase) {
    switch (phase) {
        case Stroke::Begin: {
            editor_end_objects();
            if (!tile) {
                return true;
            }
            if (m_editor->objects.tool == EditorObjects::Tool::Remove) {
                editor_remove_object(*tile);
                return true;
            }
            if (m_editor->objects.tool == EditorObjects::Tool::Territory) {
                m_editor->object_at = {tile->x, tile->y};
                m_editor->object_drag = true;
                editor_claim(tile->x, tile->y, true);
                return true;
            }
            if (m_editor->objects.tool == EditorObjects::Tool::Resource) {
                editor_place_resource(*tile);
                return true;
            }
            if (m_editor->objects.tool == EditorObjects::Tool::Template) {
                editor_place_template(tile->x, tile->y);  // one at a click
                return true;
            }
            if (m_editor->objects.tool != EditorObjects::Tool::Build) {
                editor_place_figure(tile->x, tile->y);  // one at a click, not dragged
                return true;
            }
            m_editor->object_at = {tile->x, tile->y};
            m_editor->object_from = {tile->x, tile->y};
            m_editor->object_drag = true;
            if (const assets::BuildingType* b = editor_object_piece();
                b != nullptr && b->kind == assets::kind::kWall && (SDL_GetModState() & SDL_KMOD_CTRL) != 0) {
                m_editor->object_coast = true;  // built when the button is let go
                return true;
            }
            (void)editor_place_object(tile->x, tile->y, true);
            if (!m_editor->object_steps.empty()) {
                editor_islands_changed();
            }
            return true;
        }
        case Stroke::Continue: {
            if (!m_editor->object_drag || !tile || !m_editor->object_at) {
                return m_editor->object_drag;
            }
            if (m_editor->objects.tool == EditorObjects::Tool::Territory) {
                // The brush along the way, a tile at a time.
                const auto [lx, ly] = *m_editor->object_at;
                for (const auto& [px, py] : editor::line_tiles(lx, ly, tile->x, tile->y)) {
                    if (px != lx || py != ly) {
                        editor_claim(px, py, false);
                    }
                }
                m_editor->object_at = {tile->x, tile->y};
                return true;
            }
            if (m_editor->object_coast) {
                m_editor->object_at = {tile->x, tile->y};
                return true;
            }
            const assets::BuildingType* b = editor_object_piece();
            if (b == nullptr) {
                return true;
            }
            std::uint32_t fw = 0;
            std::uint32_t fh = 0;
            sim::rotated_size(*b, m_editor->objects.rotation, fw, fh);
            const auto [lx, ly] = *m_editor->object_at;
            // Shift held: a straight row, along the way the drag went further from where it began.
            std::int64_t tx = tile->x;
            std::int64_t ty = tile->y;
            if ((SDL_GetModState() & SDL_KMOD_SHIFT) != 0 && m_editor->object_from) {
                const auto [fx, fy] = *m_editor->object_from;
                if (std::abs(tx - fx) >= std::abs(ty - fy)) {
                    ty = fy;
                } else {
                    tx = fx;
                }
            }
            // Dragged: the next one where it no longer covers the last, along the way.
            bool placed = false;
            for (const auto& [px, py] : editor::line_tiles(lx, ly, tx, ty)) {
                const auto [ax, ay] = *m_editor->object_at;
                if (std::abs(px - ax) < static_cast<std::int64_t>(fw) &&
                    std::abs(py - ay) < static_cast<std::int64_t>(fh)) {
                    continue;
                }
                m_editor->object_at = {px, py};
                if (b->kind == sim::kind::kRoad && editor_along_river(px, py, px != ax)) {
                    continue;  // a road dragged along a river does not cover it with bridges
                }
                placed = editor_place_object(px, py, false) || placed;
            }
            if (placed) {
                editor_islands_changed();
            }
            return true;
        }
        case Stroke::End:
            if (m_editor->object_coast && m_editor->object_at &&
                editor_place_object(m_editor->object_at->first, m_editor->object_at->second, false)) {
                editor_islands_changed();
            }
            editor_end_objects();
            return true;
    }
    return false;
}

std::vector<std::uint16_t> MapViewer::editor_figures(EditorObjects::Tool tool) const {
    std::vector<std::uint16_t> figures;
    if (tool == EditorObjects::Tool::Ship) {
        for (const std::uint16_t f : assets::figure::kShips) {
            figures.push_back(f);
        }
        for (const auto& [number, type] : m_figures.package_ships()) {
            figures.push_back(static_cast<std::uint16_t>(number));  // below kMaxFigures
        }
        if (m_figures.get(assets::figure::kPirate) != nullptr) {
            figures.push_back(assets::figure::kPirate);  // for the pirates
        }
        if (m_figures.get(assets::figure::kTrader) != nullptr &&
            m_editor->document.world().first_of(sim::FactionBehaviour::Trader) != sim::kNoPlayer) {
            figures.push_back(assets::figure::kTrader);  // for the free trader
        }
    } else if (tool == EditorObjects::Tool::Unit) {
        for (const std::uint32_t family : m_figures.unit_families()) {
            figures.push_back(static_cast<std::uint16_t>(family));
        }
        if (m_figures.get(assets::figure::kSpearman) != nullptr) {
            figures.push_back(assets::figure::kSpearman);  // the natives', for players too
        }
        if (m_figures.get(assets::figure::kTradeCart) != nullptr) {
            figures.push_back(assets::figure::kTradeCart);  // a player's trade cart, on its roads
        }
    }
    return figures;
}

std::uint16_t MapViewer::editor_figure() const {
    const EditorObjects& o = m_editor->objects;
    const std::vector<std::uint16_t> figures = editor_figures(o.tool);
    if (figures.empty()) {
        return 0;
    }
    return figures[std::min(o.tool == EditorObjects::Tool::Ship ? o.ship : o.unit, figures.size() - 1)];
}

bool MapViewer::editor_cart() const {
    return m_editor->objects.tool == EditorObjects::Tool::Unit && editor_figure() == assets::figure::kTradeCart;
}

sim::PlayerId MapViewer::editor_object_owner() const {
    const auto owners =
        object_owners(m_editor->document.world(), m_editor->objects.tool == EditorObjects::Tool::Ship, editor_cart());
    return owners.empty() ? sim::kNoPlayer : owners[m_editor->objects.owner % owners.size()];
}

editor::UnitRefusal MapViewer::editor_figure_fits(std::int64_t x, std::int64_t y) const {
    const sim::World& world = m_editor->document.world();
    if (m_editor->objects.tool == EditorObjects::Tool::Ship) {
        return editor::ship_fits(world, m_buildings, x, y);
    }
    if (editor_cart()) {
        return editor::cart_fits(world, m_buildings, editor_object_owner(), x, y);
    }
    return editor::unit_fits(world, m_buildings, x, y);
}

std::string MapViewer::editor_figure_refusal(editor::UnitRefusal refused, const std::string& why) const {
    using R = editor::UnitRefusal;
    const bool ship = m_editor->objects.tool == EditorObjects::Tool::Ship;
    switch (refused) {
        case R::None:
            return {};
        case R::NoWater:
            return ui::tr("editor.objects.refused.water");
        case R::NoGround:
        case R::Outside:
            return ui::tr(ship ? "editor.objects.refused.water" : "editor.objects.refused.ground");
        case R::Taken:
            return ui::tr(
                ship ? "editor.objects.refused.ship_near"
                     : (editor_cart() ? "editor.objects.refused.cart_near" : "editor.objects.refused.unit_near"));
        case R::NoRoad:
            return ui::tr("editor.objects.refused.cart_road");
        case R::NoMarket:
            return ui::tr("editor.objects.refused.cart_market");
        case R::CartLimit:
            return ui::tr("editor.objects.refused.cart_limit");
        case R::NoOwner:
            if (editor_cart()) {
                return ui::tr("editor.objects.refused.cart_owner");
            }
            break;
        case R::NoType:
            break;
    }
    if (!ship && editor_figure() == assets::figure::kSpearman &&
        (m_editor->document.world().acts_as(editor_object_owner(), sim::FactionBehaviour::Pirates) ||
         m_editor->document.world().acts_as(editor_object_owner(), sim::FactionBehaviour::Neutral))) {
        return ui::tr("editor.objects.refused.spearman");
    }
    if (ship && (editor_figure() == assets::figure::kTrader ||
                 m_editor->document.world().acts_as(editor_object_owner(), sim::FactionBehaviour::Trader))) {
        return ui::tr("editor.objects.refused.trader");  // his ship and no other, for him and no other
    }
    return ui::tr("editor.objects.refused.other", {why.empty() ? std::string(editor::refusal_name(refused)) : why});
}

void MapViewer::editor_place_figure(std::int64_t x, std::int64_t y) {
    editor_neutral_owner();  // an undo took it away
    const sim::World& world = m_editor->document.world();
    const bool ship = m_editor->objects.tool == EditorObjects::Tool::Ship;
    const sim::PlayerId owner = editor_object_owner();
    if (owner == sim::kNoPlayer) {
        editor_notice(ui::tr("editor.objects.note.no_players"), true, "no owner");
        return;
    }
    const auto direction = static_cast<std::uint8_t>((m_editor->objects.rotation & 3U) * 2U);
    const bool cart = editor_cart();
    auto op = ship   ? editor::place_ship(world, m_buildings, m_figures, owner, editor_figure(), x, y, direction)
              : cart ? editor::place_cart(world, m_buildings, m_figures, owner, x, y, direction)
                     : editor::place_unit(world, m_buildings, m_figures, owner, editor_figure(), x, y, direction);
    if (!op) {
        // Where the place would do, the type or its owner refused it.
        const editor::UnitRefusal refused = editor_figure_fits(x, y);
        const std::string text = editor_figure_refusal(
            refused == editor::UnitRefusal::None ? editor::UnitRefusal::NoType : refused, op.error().message);
        editor_notice(text, true, op.error().message);
        return;
    }
    m_editor->document.perform(std::move(op).value());
    editor_islands_changed();
    m_editor->notice.clear();
    editor_remember_object();
    // A computer disbands its soldiers on an island without a city of its own in peacetime: say so.
    const sim::World& placed = m_editor->document.world();
    const sim::Player* p = placed.player(owner);
    if (!ship && !cart && p != nullptr && p->role == sim::PlayerRole::Computer &&
        placed.contains(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y))) {
        const std::uint16_t island = placed.cell(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)).island;
        const bool city = std::any_of(placed.cities().begin(), placed.cities().end(),
                                      [&](const sim::City& c) { return c.owner == owner && c.island == island; });
        if (!city) {
            editor_notice(ui::tr("editor.objects.unit_disbanded"), false, "computer unit without a city");
        }
    }
}

void MapViewer::editor_place_resource(render::TilePos tile) {
    const sim::World& world = m_editor->document.world();
    const sim::World::Cell& c = world.cell(static_cast<std::uint32_t>(tile.x), static_cast<std::uint32_t>(tile.y));
    const auto resource = static_cast<editor::Resource>(std::min(m_editor->objects.resource, editor::kResources - 1));
    const sim::TilePos local{static_cast<std::int32_t>(c.local_x), static_cast<std::int32_t>(c.local_y)};
    if (c.island == sim::World::kSea) {
        editor_notice(ui::tr("editor.objects.refused.resource.0"), true, "resource not on an island");
        return;
    }
    auto op = editor::place_resource(world, m_buildings, c.island, local, resource);
    if (!op) {
        const editor::ResourceRefusal refused = editor::resource_fits(world, m_buildings, c.island, local, resource);
        editor_notice(ui::tr("editor.objects.refused.resource." + std::to_string(static_cast<int>(refused) - 1)), true,
                      op.error().message);
        return;
    }
    m_editor->document.perform(std::move(op).value());
    editor_islands_changed();
    m_editor->notice.clear();
    editor_remember_object();
}

void MapViewer::editor_remove_object(render::TilePos tile) {
    const sim::World& world = m_editor->document.world();
    if (const auto unit = m_input->unit_at_mouse()) {
        auto op = unit->kind == ui::UnitRef::Kind::Ship ? editor::remove_ship(world, unit->id)
                                                        : editor::remove_unit(world, unit->id);
        if (op) {
            m_editor->document.perform(std::move(op).value());
            editor_islands_changed();
            m_editor->notice.clear();
            return;
        }
    }
    const sim::World::Cell& c = world.cell(static_cast<std::uint32_t>(tile.x), static_cast<std::uint32_t>(tile.y));
    if (c.island == sim::World::kSea) {
        editor_notice(ui::tr("editor.objects.refused.nothing"), true, "nothing to take away");
        return;
    }
    const sim::TilePos local{static_cast<std::int32_t>(c.local_x), static_cast<std::int32_t>(c.local_y)};
    // A treasure, deer or vein there before the building over it.
    if (auto riches = editor::remove_resource(world, m_buildings, c.island, local)) {
        m_editor->document.perform(std::move(riches).value());
        editor_islands_changed();
        m_editor->notice.clear();
        return;
    }
    auto op = editor::remove_building(
        world, m_buildings, c.island,
        sim::TilePos{static_cast<std::int32_t>(c.local_x), static_cast<std::int32_t>(c.local_y)});
    if (!op) {
        editor_notice(ui::tr(op.error().code == annokit::core::ErrorCode::NotFound ? "editor.objects.refused.nothing"
                                                                                   : "editor.objects.refused.remove"),
                      true, op.error().message);
        return;
    }
    m_editor->document.perform(std::move(op).value());
    editor_islands_changed();
    m_editor->notice.clear();
}

void MapViewer::editor_end_objects() {
    if (!m_editor) {
        return;
    }
    m_editor->object_drag = false;
    m_editor->object_at.reset();
    m_editor->object_from.reset();
    m_editor->object_coast = false;
    if (m_editor->object_steps.empty()) {
        return;
    }
    const bool territory = m_editor->objects.tool == EditorObjects::Tool::Territory;
    if (!territory) {
        editor_remember_object();  // a brush is no object to place again
    }
    if (m_editor->object_steps.size() == 1) {
        m_editor->document.record(std::move(m_editor->object_steps.front()));
    } else {
        m_editor->document.record(std::make_unique<editor::Steps>(std::move(m_editor->object_steps),
                                                                  territory ? "territory" : "building_place"));
    }
    m_editor->object_steps.clear();
    m_editor->notice.clear();
}

void MapViewer::editor_remember_object() {
    // The object in hand first among the last ones placed; the same one again only once.
    EditorModel m;
    editor_object_model(m);
    if (m.object_name.empty()) {
        return;
    }
    // The same object: the same tool and piece, whatever its owner or turn.
    const auto key = [](const EditorObjects& o) {
        using Tool = EditorObjects::Tool;
        switch (o.tool) {
            case Tool::Template:
                return std::pair<std::size_t, std::size_t>{o.stamp, 0};
            case Tool::Ship:
                return std::pair<std::size_t, std::size_t>{o.ship, 0};
            case Tool::Unit:
                return std::pair<std::size_t, std::size_t>{o.unit, 0};
            case Tool::Resource:
                return std::pair<std::size_t, std::size_t>{o.resource, 0};
            default:
                return std::pair<std::size_t, std::size_t>{o.group, o.piece};
        }
    };
    const auto same = [&](const EditorRecent& r) {
        return r.objects.tool == m_editor->objects.tool && key(r.objects) == key(m_editor->objects);
    };
    auto& recent = m_editor->recent_objects;
    recent.erase(std::remove_if(recent.begin(), recent.end(), same), recent.end());
    recent.insert(recent.begin(), EditorRecent{m_editor->objects, m.object_name});
    if (recent.size() > kEditorRecent) {
        recent.resize(kEditorRecent);
    }
}

std::optional<std::pair<std::uint16_t, std::uint8_t>> MapViewer::editor_claim_city(std::int64_t x,
                                                                                   std::int64_t y) const {
    const sim::World& world = m_state->world;
    const sim::PlayerId owner = editor_object_owner();
    if (owner == sim::kNoPlayer || x < 0 || y < 0 || x >= world.width() || y >= world.height()) {
        return std::nullopt;
    }
    const sim::World::Cell& c = world.cell(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
    if (c.island == sim::World::kSea) {
        return std::nullopt;
    }
    // A player has one city on an island (editor::refuse_second_city).
    for (const sim::City& city : world.cities()) {
        if (city.island == c.island && city.owner == owner) {
            return std::pair<std::uint16_t, std::uint8_t>{c.island, city.index};
        }
    }
    return std::nullopt;
}

void MapViewer::editor_claim(std::int64_t x, std::int64_t y, bool tell) {
    sim::World& world = m_state->world;
    const auto city = editor_claim_city(x, y);
    if (!city) {
        if (tell) {
            editor_notice(ui::tr(object_owners(world).empty() ? "editor.objects.note.no_players"
                                                              : "editor.objects.refused.no_city"),
                          true, "no city to give land to");
        }
        return;
    }
    const auto [island, index] = *city;
    const std::uint32_t side = editor::kBrushSizes[std::min(m_editor->objects.brush, editor::kBrushSizes.size() - 1)];
    const auto shape = static_cast<editor::BrushShape>(m_editor->terrain.shape % editor::kBrushShapes);
    // The brush's tiles on this island, by the island's own coordinates.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> tiles;
    for (const auto& [wx, wy] : editor::brush_tiles(x, y, side, world.width(), world.height(), shape)) {
        const sim::World::Cell& c = world.cell(wx, wy);
        if (c.island == island) {
            tiles.emplace_back(c.local_x, c.local_y);
        }
    }
    auto op = editor::claim_land(world, m_buildings, island, index, tiles, m_editor->claim_take);
    if (!op) {
        // Nothing to give or take there: a note where the stroke begins, not at every tile of a drag.
        if (tell && m_editor->claim_take) {
            editor_notice(ui::tr("editor.objects.refused.territory_held"), true, "no painted land to take back");
        }
        return;
    }
    (*op)->apply(world);
    editor::add_done_step(m_editor->object_steps, std::move(op).value());
    m_editor->notice.clear();
}

std::string MapViewer::editor_hover_refusal(std::int64_t x, std::int64_t y) const {
    const EditorPanel* panel = m_hud ? m_hud->editor_panel() : nullptr;
    if (!m_editor || panel == nullptr || panel->page() != EditorPanel::Page::Objects || m_editor->placing ||
        m_editor->object_drag) {
        return {};
    }
    const sim::World& world = m_state->world;
    if (x < 0 || y < 0 || x >= world.width() || y >= world.height()) {
        return {};
    }
    using Tool = EditorObjects::Tool;
    const Tool tool = m_editor->objects.tool;
    if (tool == Tool::Build && special_group(m_editor->objects.group)) {
        return special_refusal(editor_special_fits(x, y));
    }
    if (tool == Tool::Build) {
        const auto& [at, order, plan] = editor_object_hover(x, y);
        if (!order) {
            return ui::tr(object_owners(world).empty() ? "editor.objects.note.no_players"
                                                       : "editor.objects.refused.island");
        }
        return !plan.items.empty() && !plan.items.front().ok() ? build_refusal(plan.items.front().refusal)
                                                               : std::string();
    }
    if (tool == Tool::Ship || tool == Tool::Unit) {
        if (editor_cart() && editor_object_owner() == sim::kNoPlayer) {
            return ui::tr("editor.objects.note.no_players");
        }
        return editor_figure_refusal(editor_figure_fits(x, y));
    }
    if (tool == Tool::Territory) {
        if (object_owners(world).empty()) {
            return ui::tr("editor.objects.note.no_players");
        }
        return editor_claim_city(x, y) ? std::string() : ui::tr("editor.objects.refused.no_city");
    }
    if (tool == Tool::Resource) {
        const sim::World::Cell& c = world.cell(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
        if (c.island == sim::World::kSea) {
            return ui::tr("editor.objects.refused.resource.0");
        }
        const auto resource =
            static_cast<editor::Resource>(std::min(m_editor->objects.resource, editor::kResources - 1));
        const sim::TilePos local{static_cast<std::int32_t>(c.local_x), static_cast<std::int32_t>(c.local_y)};
        const editor::ResourceRefusal refused = editor::resource_fits(world, m_buildings, c.island, local, resource);
        return refused == editor::ResourceRefusal::None
                   ? std::string()
                   : ui::tr("editor.objects.refused.resource." + std::to_string(static_cast<int>(refused) - 1));
    }
    return {};
}

}  // namespace o1602::app
