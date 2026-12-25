// SPDX-License-Identifier: GPL-3.0-or-later
#include "tile_status.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <ranges>
#include <span>
#include <string_view>
#include <vector>

#include "event_presenter.hpp"

#include "o1602/sim/construction.hpp"
#include "o1602/sim/game_data.hpp"
#include "o1602/ui/build_menu.hpp"
#include "o1602/ui/localization.hpp"
#include "o1602/ui/text_format.hpp"

namespace o1602::app {

namespace {

// [GAME] lines.
constexpr std::size_t kGameSuited = 22;    // "Geeignet für: %s: %d%% - ..."
constexpr std::size_t kGameWithered = 37;  // "Verdorrtes Feld"
// [LEISTE] lines of the units.
constexpr std::size_t kLeisteShip = 224;
constexpr std::size_t kLeistePirateShip = 225;
constexpr std::size_t kLeisteTraderShip = 226;
constexpr std::size_t kLeisteNativeWarrior = 227;
// [LANDSCHAFT] line of the natives' houses on a pirate island.
constexpr std::size_t kLandscapeNativeHut = 2;

/// The list the original keeps after the build menu's, named from [LANDSCHAFT].
constexpr auto kLandscapeIds = sim::id::kLandscape;

std::string line(const assets::TextTable& texts, std::string_view section, std::size_t i) {
    const std::vector<std::string>& lines = texts.section(section);
    return i < lines.size() ? lines[i] : std::string();
}

std::string name_of(const assets::BuildingType* b, const assets::TextTable& texts) {
    return b != nullptr ? menu_name(b->id, texts) : std::string();
}

/// "Geeignet für: ..." with the climate's three crops (Text.cod GAME 22). A climate of a package
/// names itself first and lists its own crops in the same way.
std::string crops_line(const sim::WorldIsland& island, std::span<const sim::Climate> climates,
                       const assets::TextTable& texts) {
    const std::vector<std::string>& raw = texts.section("ROHST");
    const auto crop = [&](std::uint8_t ware) {
        const std::size_t i = std::size_t{ware} - sim::ware::kCornField;  // [ROHST] starts with grain
        return i < raw.size() ? std::string_view(raw[i]) : std::string_view();
    };
    const auto crops = island_crops(island, climates);
    const std::string pattern = line(texts, "GAME", kGameSuited);
    if (pattern.empty()) {
        return {};
    }
    const sim::Climate* own = sim::island_climate(climates, island);
    if (own == nullptr && crops.size() == 3) {
        return ui::format_text(pattern,
                               {crop(crops[0].first), std::int64_t{crops[0].second}, crop(crops[1].first),
                                std::int64_t{crops[1].second}, crop(crops[2].first), std::int64_t{crops[2].second}});
    }
    // "Geeignet für: " and one "%s: %d%%" per crop, " - " between them, as the pattern has it.
    const std::size_t first = pattern.find("%s");
    const std::size_t next = first == std::string::npos ? first : pattern.find("%s", first + 2);
    if (next == std::string::npos) {
        return {};
    }
    const std::string one = pattern.substr(first, pattern.find(" - ", first) - first);
    std::string text =
        (own != nullptr ? own->name(ui::current_language()) + " - " : std::string()) + pattern.substr(0, first);
    for (std::size_t i = 0; i < crops.size(); ++i) {
        text += (i == 0 ? "" : " - ") + ui::format_text(one, {crop(crops[i].first), std::int64_t{crops[i].second}});
    }
    return text;
}

/// A raw material on the map (Kind ROHSTOFF, or the ripe record after a growing one).
std::string raw_material(const assets::BuildingType& ripe, const sim::WorldIsland& island,
                         std::span<const sim::Climate> climates, sim::PlayerId local, const assets::TextTable& texts) {
    const std::uint8_t w = ripe.ware;
    if (w == sim::ware::kGrass || w == sim::ware::kTree) {
        // Only who has explored the island learns what it grows; nothing to say otherwise.
        // Open1602: a spectator (no player of its own) knows every island.
        const bool known = island.header.climate < sim::climate::kCount || island.climate != 0;
        return (island.explored_by(local) || local == sim::kNoPlayer) && known ? crops_line(island, climates, texts)
                                                                               : std::string();
    }
    if (w == 0) {
        // The record after a withered field is the next crop's growing one, without a ware.
        return line(texts, "GAME", kGameWithered);
    }
    // [ROHSTFELD]: Getreidefeld ... Erze, Wild, Fischgründe.
    return w >= sim::ware::kCornField ? line(texts, "ROHSTFELD", std::size_t{w} - sim::ware::kCornField)
                                      : std::string();
}

bool named_by_kind(const assets::BuildingType& b) {
    return b.kind == sim::kind::kRoad || b.kind == sim::kind::kSquare || b.kind == sim::kind::kPier;
}

}  // namespace

std::string menu_name(std::uint32_t id, const assets::TextTable& texts) {
    if (const ui::BuildCategory* cat = ui::build_menu().category_of(id)) {
        return cat->name(cat->index_of(id).value_or(0), texts.section(cat->names));
    }
    for (std::size_t i = 0; i < kLandscapeIds.size(); ++i) {
        if (kLandscapeIds[i] == id) {
            return line(texts, "LANDSCHAFT", i);
        }
    }
    return {};
}

const sim::City* known_city_at(const sim::World& world, const sim::Vision& vision, sim::PlayerId local,
                               std::uint16_t island, std::uint32_t x, std::uint32_t y) {
    const sim::WorldIsland& isl = world.islands()[island];
    if ((local != sim::kNoPlayer && !isl.discovered_by(local)) ||
        !vision.explored(world, local, isl.x + x, isl.y + y)) {
        return nullptr;
    }
    const sim::MapCell* seen = vision.remembered(world, local, island, x, y);
    if (seen == nullptr) {
        return world.city(island, isl.map.top(x, y).city);
    }
    // A city founded or taken over in the fog since is not the one the player saw.
    const sim::City* city = world.city(island, seen->city);
    return city != nullptr && city->owner == seen->owner ? city : nullptr;
}

SeenGround::SeenGround(sim::World& world, const sim::Vision& vision, sim::PlayerId local, const sim::BuildOrder& order)
    : m_world(world), m_island(order.island) {
    if (!vision.fog() || !vision.tracks(local) || order.items.empty() || m_island >= world.islands().size()) {
        return;
    }
    // The largest footprint and the 4 tiles around it in which a building looks for a road.
    constexpr std::int32_t kAround = 12;
    const auto [left, right] = std::ranges::minmax(order.items | std::views::transform(&sim::BuildItem::x));
    const auto [top, bottom] = std::ranges::minmax(order.items | std::views::transform(&sim::BuildItem::y));
    sim::IslandMap& map = world.island(m_island).map;
    const std::int32_t x1 = std::min(right + kAround, static_cast<std::int32_t>(map.width()) - 1);
    const std::int32_t y1 = std::min(bottom + kAround, static_cast<std::int32_t>(map.height()) - 1);
    for (std::int32_t y = std::max(top - kAround, 0); y <= y1; ++y) {
        for (std::int32_t x = std::max(left - kAround, 0); x <= x1; ++x) {
            const auto ux = static_cast<std::uint32_t>(x);
            const auto uy = static_cast<std::uint32_t>(y);
            const sim::MapCell* seen = vision.remembered(world, local, m_island, ux, uy);
            const sim::MapCell now = map.top(ux, uy);
            if (seen != nullptr && (seen->sprite != now.sprite || seen->rotation != now.rotation ||
                                    seen->owner != now.owner || seen->city != now.city)) {
                m_kept.push_back({ux, uy, now});
                map.set_top_cell(ux, uy, *seen);
            }
        }
    }
}

SeenGround::~SeenGround() {
    for (const Kept& k : m_kept) {
        m_world.island(m_island).map.set_top_cell(k.x, k.y, k.cell);
    }
}

std::string unit_status(const sim::World& world, const ui::UnitRef& unit, const assets::FigureTable& figures,
                        const assets::TextTable& texts) {
    const auto behaviour = [&](sim::PlayerId owner) {
        const sim::Player* p = world.player(owner);
        return p != nullptr ? world.behaviour(*p) : sim::FactionBehaviour::Settlers;
    };
    if (unit.kind == ui::UnitRef::Kind::Ship) {
        const sim::Ship* s = world.ship(unit.id);
        if (s == nullptr) {
            return {};
        }
        if (s->cart()) {
            return ui::tr("unit.trade_cart");  // the game's texts have no line for it
        }
        switch (behaviour(s->owner)) {
            case sim::FactionBehaviour::Pirates:
                return line(texts, "LEISTE", kLeistePirateShip);
            case sim::FactionBehaviour::Trader:
                return line(texts, "LEISTE", kLeisteTraderShip);
            case sim::FactionBehaviour::Settlers:
            case sim::FactionBehaviour::Natives:
            case sim::FactionBehaviour::Neutral:
                break;
        }
        return line(texts, "LEISTE", kLeisteShip);
    }
    const sim::Soldier* s = world.soldier(unit.id);
    if (s == nullptr) {
        return {};
    }
    if (behaviour(s->owner) == sim::FactionBehaviour::Natives) {
        return line(texts, "LEISTE", kLeisteNativeWarrior);
    }
    // [FIGKIND] by the figure's kind (FIGUR record +4).
    const assets::FigureType* t = figures.get(s->figure);
    return t != nullptr && t->kind >= 0 ? line(texts, "FIGKIND", static_cast<std::size_t>(t->kind)) : std::string();
}

std::string tile_status(const sim::WorldIsland& island, std::int32_t x, std::int32_t y, sim::PlayerId local,
                        const assets::BuildingTable& buildings, const assets::TextTable& texts,
                        std::span<const sim::Climate> climates, const sim::MapCell* seen) {
    if (!island.map.contains(x, y)) {
        return {};
    }
    // Who has not discovered the island sees its terrain only. Open1602: a spectator (no player of
    // its own) has discovered every island.
    const auto ux = static_cast<std::uint32_t>(x);
    const auto uy = static_cast<std::uint32_t>(y);
    const bool discovered = local == sim::kNoPlayer || island.discovered_by(local);
    const sim::MapCell& cell = !discovered       ? island.map.ground(ux, uy)
                               : seen != nullptr ? *seen
                                                 : island.map.top(ux, uy);
    const assets::BuildingType* b = cell.empty() ? nullptr : buildings.by_sprite(cell.sprite);
    if (b == nullptr) {
        return {};
    }
    switch (b->prod_kind) {
        case sim::prod::kRipe:
            return raw_material(*b, island, climates, local, texts);
        case sim::prod::kGrowing: {
            const assets::BuildingType* ripe = buildings.by_record(b->record + 1);
            return ripe != nullptr ? raw_material(*ripe, island, climates, local, texts) : std::string();
        }
        case sim::prod::kHouse:
            return line(texts, "WOHNHAUS", 0);
        case sim::prod::kPirateHouse:
            return b->native ? line(texts, "LANDSCHAFT", kLandscapeNativeHut) : line(texts, "WOHNHAUS", 0);
        case sim::prod::kTower:
            // On the beach: the tower the player built (one record before).
            return name_of(b->kind == sim::kind::kTowerBeach ? buildings.by_record(b->record - 1) : b, texts);
        case sim::prod::kWall:
            // On the beach: the wall the player built (three records before).
            return name_of(b->kind == sim::kind::kWallBeach ? buildings.by_record(b->record - 3) : b, texts);
        case sim::prod::kOreMountain:
        case sim::prod::kHaupt:
            return named_by_kind(*b) ? name_of(b, texts) : std::string();
        default:
            if (b->prod_kind >= sim::prod::kWorkshop && b->prod_kind <= sim::prod::kWall) {
                return name_of(b, texts);  // the workshops, farms, public buildings, ...
            }
            return named_by_kind(*b) ? name_of(b, texts) : std::string();  // roads, squares, piers
    }
}

}  // namespace o1602::app
