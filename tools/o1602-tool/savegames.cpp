// SPDX-License-Identifier: GPL-3.0-or-later
//
// o1602-tool: scenarios and savegames (listing, state, islands) and writing new ones.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mod_rules.hpp"
#include "publish.hpp"
#include "tool.hpp"

#include "annokit/core/file.hpp"
#include "annokit/core/text.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/chunk_file.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/assets/game_content.hpp"
#include "o1602/assets/game_directory.hpp"
#include "o1602/assets/island.hpp"
#include "o1602/assets/original_names.hpp"
#include "o1602/assets/savegame.hpp"
#include "o1602/assets/scenario.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/sim/climates.hpp"
#include "o1602/sim/computer_orders.hpp"
#include "o1602/sim/growth.hpp"
#include "o1602/sim/houses.hpp"
#include "o1602/sim/island_map.hpp"
#include "o1602/sim/new_game.hpp"
#include "o1602/sim/package_islands.hpp"
#include "o1602/sim/pathfinding.hpp"
#include "o1602/sim/production_cycle.hpp"
#include "o1602/sim/save_game.hpp"
#include "o1602/sim/savegame_writer.hpp"
#include "o1602/sim/ships.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/world.hpp"
#include "o1602/sim/world_plan.hpp"

namespace o1602::tool {

namespace {

/// "none|few|normal|many" of the world options.
std::optional<sim::WorldSettings::Amount> amount(const Args& args, std::string_view name) {
    const auto it = args.options.find(name);
    if (it == args.options.end()) {
        return sim::WorldSettings::Amount::Normal;
    }
    static constexpr std::array<std::string_view, 4> kNames = {"none", "few", "normal", "many"};
    for (std::size_t i = 0; i < kNames.size(); ++i) {
        if (it->second == kNames[i]) {
            return static_cast<sim::WorldSettings::Amount>(i);
        }
    }
    return std::nullopt;
}

}  // namespace

int cmd_savegames(const Args& args) {
    if (!args.positional.empty()) {
        return usage();
    }
    auto game = assets::GameDirectory::from_environment();
    if (!game) {
        return fail(game.error());
    }
    const auto dat = game->resolve("Game.dat");
    if (!dat) {
        return fail(annokit::core::make_error(annokit::core::ErrorCode::NotFound,
                                              "Game.dat not found (the game was never started?)"));
    }
    auto bytes = annokit::core::read_file(*dat);
    if (!bytes) {
        return fail(bytes.error());
    }
    const std::string_view text(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    for (const auto& slot : assets::parse_savegame_slots(text)) {
        const auto path = game->resolve(slot.file);
        std::printf("%2u  %-24s %s", slot.slot, annokit::core::cp1252_to_utf8(slot.name).c_str(), slot.file.c_str());
        if (!path) {
            std::printf("  (missing)\n");
            continue;
        }
        auto file = assets::ChunkFile::load(*path);
        std::string scenario;
        std::string player;
        if (file) {
            if (const auto* name = file->find("NAME")) {
                const auto p = file->payload(*name);
                scenario.assign(p.begin(), std::find(p.begin(), p.end(), std::uint8_t{0}));
            }
            if (auto players = assets::load_players(*file); players && !players->empty()) {
                player = players->front().name;
            }
        }
        std::printf("  scenario \"%s\", player \"%s\"\n", annokit::core::cp1252_to_utf8(scenario).c_str(),
                    annokit::core::cp1252_to_utf8(player).c_str());
    }
    return 0;
}

/// A savegame of Open1602's own (.o1602) with the original's building table, which it needs to be
/// read (ANNO1602_DIR) and, with `mods`, the buildings of the packages of that folder; nullopt
/// when the file is none.
struct OwnSave {
    assets::BuildingTable buildings;
    sim::World world;
};
std::optional<annokit::core::Result<OwnSave>> read_own_save(const fs::path& path,
                                                            const std::string_view* mods = nullptr) {
    auto bytes = annokit::core::read_file(path);
    if (!bytes || !sim::is_open1602_save(*bytes)) {
        return std::nullopt;
    }
    auto game = assets::GameDirectory::from_environment();
    if (!game) {
        return annokit::core::Result<OwnSave>(game.error());
    }
    auto buildings = assets::BuildingTable::load(*game);
    if (!buildings) {
        return annokit::core::Result<OwnSave>(buildings.error());
    }
    std::vector<std::string> warnings;
    if (mods != nullptr) {
        auto figures = assets::FigureTable::load(*game);
        if (!figures) {
            return annokit::core::Result<OwnSave>(figures.error());
        }
        const std::vector<assets::ModPackage> packages =
            assets::load_mod_packages(fs::path(std::string(*mods)), warnings);
        (void)app::load_mod_rules(packages, *buildings, *figures, warnings);
    }
    auto world = sim::read_game(*bytes, *buildings, &warnings);
    for (const auto& text : warnings) {
        std::fprintf(stderr, "warning: %s\n", text.c_str());
    }
    if (!world) {
        return annokit::core::Result<OwnSave>(world.error());
    }
    return annokit::core::Result<OwnSave>(OwnSave{std::move(buildings).value(), std::move(world).value()});
}

/// Per human or computer player: cities, houses, inhabitants, woodcutters, trees on its land and the
/// building materials and food in its cities, to compare how far the computers got.
void player_summary(const sim::World& world, const assets::BuildingTable& buildings) {
    struct Sum {
        std::size_t cities = 0;
        std::size_t houses = 0;
        std::size_t inhabitants = 0;
        std::size_t woodcutter_tiles = 0;
        std::size_t woodcutter_size = 1;
        std::size_t trees = 0;
        std::array<std::uint64_t, 6> stock{};
    };
    static constexpr std::array<std::uint8_t, 6> kWares = {assets::ware::kWood,   assets::ware::kTools,
                                                           assets::ware::kBricks, assets::ware::kFood,
                                                           assets::ware::kCloth,  assets::ware::kAlcohol};
    std::map<unsigned, Sum> sums;
    for (const sim::City& c : world.cities()) {
        Sum& s = sums[c.owner];
        ++s.cities;
        for (std::size_t i = 0; i < kWares.size(); ++i) {
            s.stock[i] += kWares[i] < c.goods.size() ? c.goods[kWares[i]] : 0U;
        }
    }
    for (const sim::House& h : world.houses()) {
        const sim::City* c = world.city(h.island, h.city);
        if (c != nullptr) {
            Sum& s = sums[c->owner];
            ++s.houses;
            s.inhabitants += h.inhabitants();
        }
    }
    for (const sim::WorldIsland& island : world.islands()) {
        const sim::IslandMap& map = island.map;
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            for (std::uint32_t x = 0; x < map.width(); ++x) {
                const sim::MapCell& cell = map.top(x, y);
                const assets::BuildingType* b = cell.empty() ? nullptr : buildings.by_sprite(cell.sprite);
                if (b == nullptr || cell.city == sim::MapCell::kNoCity) {
                    continue;
                }
                Sum& s = sums[cell.owner];
                if (b->ware == assets::ware::kTree) {
                    ++s.trees;
                } else if (b->ware == assets::ware::kWood) {
                    ++s.woodcutter_tiles;
                    s.woodcutter_size = std::max<std::size_t>(b->tile_count(), 1);
                }
            }
        }
    }
    for (const auto& [owner, s] : sums) {
        const sim::Player* p = world.player(static_cast<sim::PlayerId>(owner));
        if (p == nullptr || (p->role != sim::PlayerRole::Human && p->role != sim::PlayerRole::Computer)) {
            continue;
        }
        std::printf(
            "summary of player %u: %zu cities, %zu houses, %zu inhabitants, %zu woodcutters, %zu trees; "
            "t wood %llu, tools %llu, bricks %llu, food %llu, cloth %llu, alcohol %llu; money %d\n",
            owner, s.cities, s.houses, s.inhabitants, s.woodcutter_tiles / s.woodcutter_size, s.trees,
            static_cast<unsigned long long>(s.stock[0] / 32), static_cast<unsigned long long>(s.stock[1] / 32),
            static_cast<unsigned long long>(s.stock[2] / 32), static_cast<unsigned long long>(s.stock[3] / 32),
            static_cast<unsigned long long>(s.stock[4] / 32), static_cast<unsigned long long>(s.stock[5] / 32),
            p->money);
    }
}

/// Per city with houses: how its town is laid out, to compare how well the computers build their
/// towns. Houses, inhabitants and their class, markets and public buildings, road tiles per house,
/// fields and pastures within two tiles of a house, houses without a market or without the public
/// buildings their class needs, and the free ground of the city's land.
void town_summary(const sim::World& world, const assets::BuildingTable& buildings, bool map_out) {
    namespace kind = assets::kind;
    namespace prod = assets::prod;
    // A field of a farm: a crop growing or ripe, not a tree, meadow or bare ground.
    const auto crop = [](const assets::BuildingType& b) {
        return (b.prod_kind == prod::kRipe || b.prod_kind == prod::kGrowing) && b.ware != 0 &&
               b.ware != assets::ware::kTree && b.ware != assets::ware::kGrass && b.kind != kind::kRock;
    };
    for (const sim::City& c : world.cities()) {
        const sim::Player* owner = world.player(c.owner);
        if (owner == nullptr || (owner->role != sim::PlayerRole::Human && owner->role != sim::PlayerRole::Computer)) {
            continue;
        }
        std::size_t houses = 0;
        std::size_t people = 0;
        std::size_t no_market = 0;
        std::size_t lacking = 0;
        std::array<std::size_t, 6> classes{};
        const sim::IslandMap& map = world.islands()[c.island].map;
        const auto w = static_cast<std::int32_t>(map.width());
        const auto h = static_cast<std::int32_t>(map.height());
        std::vector<std::uint8_t> house_tile(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
        for (const sim::House& hs : world.houses()) {
            if (hs.island != c.island || hs.city != c.index) {
                continue;
            }
            ++houses;
            people += hs.inhabitants();
            ++classes[std::min<std::size_t>(hs.resident_class, classes.size() - 1)];
            no_market += hs.market ? 0U : 1U;
            lacking += hs.services_complete ? 0U : 1U;
            for (std::int32_t dy = -2; dy <= 3; ++dy) {
                for (std::int32_t dx = -2; dx <= 3; ++dx) {
                    const std::int32_t x = hs.x + dx;
                    const std::int32_t y = hs.y + dy;
                    if (x >= 0 && y >= 0 && x < w && y < h) {
                        house_tile[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                                   static_cast<std::size_t>(x)] = 1;
                    }
                }
            }
        }
        if (houses == 0) {
            continue;
        }
        std::size_t market_tiles = 0;
        std::size_t market_size = 1;
        std::size_t public_tiles = 0;
        std::size_t roads = 0;
        std::size_t squares = 0;
        std::size_t fields = 0;
        std::size_t fields_in_town = 0;
        std::size_t free = 0;
        std::int32_t x0 = w;
        std::int32_t y0 = h;
        std::int32_t x1 = -1;
        std::int32_t y1 = -1;
        std::string picture;
        for (std::int32_t y = 0; y < h; ++y) {
            for (std::int32_t x = 0; x < w; ++x) {
                const sim::MapCell& cell = map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
                if (cell.city != c.index || cell.owner != c.owner) {
                    continue;
                }
                x0 = std::min(x0, x);
                y0 = std::min(y0, y);
                x1 = std::max(x1, x);
                y1 = std::max(y1, y);
                const assets::BuildingType* b = cell.empty() ? nullptr : buildings.by_sprite(cell.sprite);
                if (b == nullptr) {
                    continue;
                }
                if (b->prod_kind == prod::kMarket) {
                    ++market_tiles;
                    market_size = std::max<std::size_t>(b->tile_count(), 1);
                } else if (b->prod_kind >= prod::kPublicFirst && b->prod_kind <= prod::kPublicLast) {
                    ++public_tiles;
                }
                if (b->kind == kind::kRoad || b->kind == kind::kBridge) {
                    ++roads;
                } else if (b->kind == kind::kSquare) {
                    ++squares;
                } else if (b->kind == kind::kGround || (b->kind == kind::kForest && b->ware != assets::ware::kTree)) {
                    ++free;
                }
                const bool field = crop(*b) || b->prod_kind == prod::kFarm || b->prod_kind == prod::kPasture;
                if (field) {
                    ++fields;
                    fields_in_town += house_tile[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                                                 static_cast<std::size_t>(x)];
                }
            }
        }
        std::printf(
            "town of player %u island %u #%u: %zu houses, %zu inhabitants, classes %zu/%zu/%zu/%zu/%zu, %zu "
            "markets, %zu public tiles, %zu roads (%.2f a house), %zu squares, %zu fields (%zu by houses), "
            "%zu houses without market, %zu lacking services, %zu free ground, land %dx%d\n",
            static_cast<unsigned>(c.owner), c.island, c.index, houses, people, classes[0], classes[1], classes[2],
            classes[3], classes[4], market_tiles / market_size, public_tiles, roads,
            static_cast<double>(roads) / static_cast<double>(houses), squares, fields, fields_in_town, no_market,
            lacking, free, x1 - x0 + 1, y1 - y0 + 1);
        if (!map_out || houses < 8) {
            continue;
        }
        // H house, M market, K Kontor, P public building, W workshop, F farm or pasture, f field,
        // T tree, + road, = square, . free ground, ^ rock or mine, ~ water, o other city or owner.
        for (std::int32_t y = std::max(y0 - 1, 0); y <= std::min(y1 + 1, h - 1); ++y) {
            std::string line;
            for (std::int32_t x = std::max(x0 - 1, 0); x <= std::min(x1 + 1, w - 1); ++x) {
                const sim::MapCell& cell = map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
                const assets::BuildingType* b = cell.empty() ? nullptr : buildings.by_sprite(cell.sprite);
                char ch = ' ';
                if (b != nullptr) {
                    const bool mine = cell.city == c.index && cell.owner == c.owner;
                    if (b->kind == kind::kSea || b->kind == kind::kSurf || b->kind == kind::kRiver ||
                        b->kind == kind::kRiverCorner || b->kind == kind::kRiverMouth) {
                        ch = '~';
                    } else if (b->kind == kind::kRock || b->kind == kind::kMine || b->kind == kind::kSlope) {
                        ch = '^';
                    } else if (!mine && cell.city != sim::MapCell::kNoCity) {
                        ch = 'o';
                    } else if (b->prod_kind == prod::kHouse) {
                        ch = 'H';
                    } else if (b->prod_kind == prod::kMarket) {
                        ch = 'M';
                    } else if (b->prod_kind == prod::kKontor) {
                        ch = 'K';
                    } else if (b->prod_kind >= prod::kPublicFirst && b->prod_kind <= prod::kPublicLast) {
                        ch = 'P';
                    } else if (b->prod_kind == prod::kFarm || b->prod_kind == prod::kPasture) {
                        ch = 'F';
                    } else if (crop(*b)) {
                        ch = 'f';
                    } else if (b->ware == assets::ware::kTree) {
                        ch = 'T';
                    } else if (b->kind == kind::kRoad || b->kind == kind::kBridge) {
                        ch = '+';
                    } else if (b->kind == kind::kSquare) {
                        ch = '=';
                    } else if (b->kind == kind::kBuilding || b->kind == kind::kMill || b->kind == kind::kHarbour) {
                        ch = 'W';
                    } else if (b->kind == kind::kGround || b->kind == kind::kForest) {
                        ch = mine ? '.' : ',';
                    } else {
                        ch = '_';
                    }
                }
                line += ch;
            }
            std::printf("  %s\n", line.c_str());
        }
    }
}

/// `state` of a .o1602: players, cities with their goods, ships, the computers' producers a package
/// changed; with `buildings_of_players`, how many buildings of each Id every player owns; with
/// `summary`, player_summary().
/// `--city-metrics` of a .o1602: how each city of a human or computer player is built (PB.1).
/// Kinds, radii, needs and rates come from the building table; no building is named.
void city_metrics(const sim::World& world, const assets::BuildingTable& buildings, const assets::FigureTable* figures) {
    namespace kind = assets::kind;
    namespace prod = assets::prod;
    const auto grown = [](const assets::BuildingType& b) {
        return b.prod_kind == prod::kRipe || b.prod_kind == prod::kGrowing;
    };
    const auto producer = [&](const assets::BuildingType& b) { return b.interval != 0 && !grown(b); };
    const auto house = [](const assets::BuildingType& b) { return b.prod_kind == prod::kHouse; };
    const auto way = [](const assets::BuildingType& b) {
        return b.kind == kind::kRoad || b.kind == kind::kSquare || b.kind == kind::kBridge;
    };
    // A ware grows on the map when a growing record of the table carries it.
    std::set<std::uint8_t> grown_wares;
    for (const assets::BuildingType& b : buildings.types()) {
        if (grown(b) && b.ware != 0) {
            grown_wares.insert(b.ware);
        }
    }
    // The readable name of a building of the original (original_names.hpp), "-" for another.
    const auto name_of = [](std::uint32_t id) {
        for (const assets::OriginalName& n : assets::original_building_names()) {
            if (id >= n.first && id < n.first + n.count) {
                return std::string(n.name);
            }
        }
        return std::string("-");
    };
    struct Instance {
        const assets::BuildingType* type;
        std::int32_t x;
        std::int32_t y;
        std::uint32_t w;
        std::uint32_t h;
        std::uint8_t rotation;
    };
    for (const sim::City& c : world.cities()) {
        const sim::Player* owner = world.player(c.owner);
        if (owner == nullptr || (owner->role != sim::PlayerRole::Human && owner->role != sim::PlayerRole::Computer)) {
            continue;
        }
        const sim::IslandMap& map = world.islands()[c.island].map;
        const auto in_city = [&](const sim::MapCell& cell) { return cell.city == c.index && cell.owner == c.owner; };
        std::vector<Instance> instances;
        std::size_t town_tiles = 0;
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            for (std::uint32_t x = 0; x < map.width(); ++x) {
                const sim::MapCell& cell = map.top(x, y);
                if (cell.empty() || !in_city(cell)) {
                    continue;
                }
                const sim::SubTile sub = map.sub_tile(buildings, x, y);
                if (sub.building == nullptr) {
                    continue;
                }
                const assets::BuildingType& b = *sub.building;
                if (house(b) || way(b) || (b.kind == kind::kBuilding && !producer(b) && !grown(b))) {
                    ++town_tiles;
                }
                if (sub.origin_x == static_cast<std::int32_t>(x) && sub.origin_y == static_cast<std::int32_t>(y)) {
                    std::uint32_t w = 1;
                    std::uint32_t h = 1;
                    sim::rotated_size(b, cell.rotation, w, h);
                    instances.push_back(
                        Instance{&b, static_cast<std::int32_t>(x), static_cast<std::int32_t>(y), w, h, cell.rotation});
                }
            }
        }
        std::vector<const sim::House*> houses;
        std::vector<Instance> house_rects;
        std::size_t people = 0;
        for (const sim::House& hs : world.houses()) {
            if (hs.island != c.island || hs.city != c.index) {
                continue;
            }
            const sim::MapCell& cell = map.top(hs.x, hs.y);
            const assets::BuildingType* type = cell.empty() ? nullptr : buildings.by_sprite(cell.sprite);
            std::uint32_t w = 1;
            std::uint32_t h = 1;
            if (type != nullptr) {
                sim::rotated_size(*type, cell.rotation, w, h);
            }
            houses.push_back(&hs);
            house_rects.push_back(Instance{type, hs.x, hs.y, w, h, cell.rotation});
            people += hs.inhabitants();
        }
        if (houses.empty()) {
            continue;
        }
        const auto way_at = [&](std::int32_t x, std::int32_t y) {
            if (x < 0 || y < 0 || !map.contains(x, y)) {
                return false;
            }
            const sim::MapCell& cell = map.top(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
            const assets::BuildingType* b = cell.empty() ? nullptr : buildings.by_sprite(cell.sprite);
            return b != nullptr && way(*b);
        };
        // 1. Houses with a road or square on one of their edges.
        std::size_t on_road = 0;
        for (const Instance& r : house_rects) {
            bool any = false;
            for (std::uint32_t i = 0; i < r.w && !any; ++i) {
                const auto x = r.x + static_cast<std::int32_t>(i);
                any = way_at(x, r.y - 1) || way_at(x, r.y + static_cast<std::int32_t>(r.h));
            }
            for (std::uint32_t i = 0; i < r.h && !any; ++i) {
                const auto y = r.y + static_cast<std::int32_t>(i);
                any = way_at(r.x - 1, y) || way_at(r.x + static_cast<std::int32_t>(r.w), y);
            }
            on_road += any ? 1U : 0U;
        }
        // 4. The market.
        std::size_t no_market = 0;
        std::size_t distance = 0;
        for (const sim::House* hs : houses) {
            no_market += hs->market ? 0U : 1U;
            distance += hs->market ? hs->market_distance : 0U;
        }
        const std::size_t with_market = houses.size() - no_market;
        std::printf(
            "city of player %u, island %u #%u: %zu houses, %zu inhabitants; %zu houses on a road; %zu without "
            "market, market distance class %.2f; %.2f town tiles per inhabitant\n",
            static_cast<unsigned>(c.owner), static_cast<unsigned>(c.island), static_cast<unsigned>(c.index),
            houses.size(), people, on_road, no_market,
            with_market != 0 ? static_cast<double>(distance) / static_cast<double>(with_market) : 0.0,
            people != 0 ? static_cast<double>(town_tiles) / static_cast<double>(people) : 0.0);
        // A reservation is not a build. Report the last hour from closed minutes, without quarter rounding.
        const auto& materials = buildings.materials();
        for (const auto ware : {materials.wood, materials.tools, materials.bricks}) {
            const auto used = c.ledger.totals(ware, sim::GoodsLedger::kMinutes);
            std::printf("  construction ware %u: %llu units in %u closed minutes, %u free\n", unsigned{ware},
                        static_cast<unsigned long long>(used.of(sim::GoodsFlow::Construction)), used.minutes,
                        c.available(ware));
        }
        // 2. Buildings that reach houses (a radius and no production cycle): reach and houses each.
        std::map<std::uint32_t, std::vector<const Instance*>> reach_types;
        for (const Instance& in : instances) {
            if (in.type->radius != 0 && !producer(*in.type) && !grown(*in.type) && !house(*in.type)) {
                reach_types[in.type->id].push_back(&in);
            }
        }
        for (const auto& [id, list] : reach_types) {
            std::size_t covered = 0;
            for (const Instance& r : house_rects) {
                covered +=
                    std::any_of(list.begin(), list.end(),
                                [&](const Instance* s) {
                                    return sim::reaches(s->x, s->y, s->w, s->h, s->type->radius, r.x, r.y, r.w, r.h);
                                })
                        ? 1U
                        : 0U;
            }
            const assets::BuildingType& t = *list.front()->type;
            // The bits of the needs it serves: its service, and the market's need for a market.
            const assets::ServiceBits serves =
                sim::service_of(t) | (t.prod_kind == prod::kMarket ? assets::public_building::kMarket : 0U);
            std::printf(
                "  reach %u %s (radius %u, serves 0x%X): %zu built, %zu of %zu houses in reach, %.1f houses "
                "each\n",
                id, name_of(id).c_str(), static_cast<unsigned>(t.radius), static_cast<unsigned>(serves), list.size(),
                covered, houses.size(), static_cast<double>(covered) / static_cast<double>(list.size()));
        }
        // 3. The needs of each class, as its houses have them.
        for (std::size_t k = 0; k < buildings.resident_classes().size(); ++k) {
            const auto cls = static_cast<std::uint8_t>(k);
            std::size_t of_class = 0;
            for (const sim::House* hs : houses) {
                of_class += hs->resident_class == cls ? 1U : 0U;
            }
            if (of_class == 0) {
                continue;
            }
            std::printf("  needs of class %zu (%zu houses):", k, of_class);
            for (const assets::ServiceBits any : sim::class_needs(buildings, cls)) {
                if (any == 0) {
                    continue;
                }
                std::size_t have = 0;
                for (const sim::House* hs : houses) {
                    const assets::ServiceBits s = hs->services | (hs->market ? assets::public_building::kMarket : 0U);
                    have += hs->resident_class == cls && (s & any) != 0 ? 1U : 0U;
                }
                std::printf(" 0x%X %zu", static_cast<unsigned>(any), have);
            }
            std::printf("\n");
        }
        // 5. Work areas of producers whose raw material grows on the map: what stands on them.
        struct Work {
            std::size_t built = 0;
            std::size_t land = 0;
            std::size_t fields = 0;
            std::size_t by_houses = 0;
            std::size_t by_producers = 0;
            std::size_t by_ways = 0;
            double worst = 0.0;
        };
        std::map<std::uint32_t, Work> work;
        for (const Instance& in : instances) {
            const assets::BuildingType& b = *in.type;
            // A catchment over water (a fisher's) is no land the town could take.
            if (!producer(b) || b.radius == 0 || b.raw_ware == 0 || grown_wares.count(b.raw_ware) == 0 ||
                sim::catchment_covers_water(b)) {
                continue;
            }
            const sim::Catchment area = sim::catchment_of(b, in.rotation, sim::TilePos{in.x, in.y});
            const std::vector<std::uint8_t>& circle = sim::circle_table(static_cast<std::uint8_t>(area.radius));
            Work one;
            for (std::uint32_t j = 0; j < area.height(); ++j) {
                for (std::uint32_t i = 0; i < area.width(); ++i) {
                    const std::int32_t x = area.min().x + static_cast<std::int32_t>(i);
                    const std::int32_t y = area.min().y + static_cast<std::int32_t>(j);
                    const std::int32_t dx = std::max({0, area.centre.x - x, x - area.centre.x - area.parity_x});
                    const std::int32_t dy = std::max({0, area.centre.y - y, y - area.centre.y - area.parity_y});
                    if (dy > area.radius || dx > circle[static_cast<std::size_t>(dy)] || x < 0 || y < 0 ||
                        !map.contains(x, y)) {
                        continue;
                    }
                    const auto ux = static_cast<std::uint32_t>(x);
                    const auto uy = static_cast<std::uint32_t>(y);
                    if (map.top(ux, uy).empty()) {
                        ++one.land;
                        continue;
                    }
                    const sim::SubTile sub = map.sub_tile(buildings, ux, uy);
                    const assets::BuildingType* t = sub.building;
                    if (t == nullptr || (sub.origin_x == in.x && sub.origin_y == in.y)) {
                        continue;
                    }
                    if (grown(*t)) {
                        ++one.land;
                        // A growing or withered field counts as the ripe crop, as the computers see it.
                        const assets::BuildingType* ripe = t;
                        if (t->prod_kind == prod::kGrowing) {
                            ripe = t->withered ? sim::ripe_of_withered(buildings, *t) : sim::ripe_record(buildings, *t);
                        }
                        if ((ripe != nullptr ? ripe : t)->ware == b.raw_ware) {
                            ++one.fields;
                        } else {
                            ++one.by_producers;
                        }
                    } else if (t->kind == kind::kGround || t->kind == kind::kForest) {
                        ++one.land;
                    } else if (house(*t)) {
                        ++one.land;
                        ++one.by_houses;
                    } else if (producer(*t)) {
                        ++one.land;
                        ++one.by_producers;
                    } else if (way(*t) || t->kind == kind::kBuilding) {
                        ++one.land;
                        ++one.by_ways;
                    }
                }
            }
            Work& sum = work[b.id];
            ++sum.built;
            sum.land += one.land;
            sum.fields += one.fields;
            sum.by_houses += one.by_houses;
            sum.by_producers += one.by_producers;
            sum.by_ways += one.by_ways;
            if (one.land != 0) {
                sum.worst = std::max(sum.worst, static_cast<double>(one.by_houses + one.by_producers + one.by_ways) /
                                                    static_cast<double>(one.land));
            }
        }
        const auto share = [](std::size_t n, std::size_t of) {
            return of != 0 ? 100.0 * static_cast<double>(n) / static_cast<double>(of) : 0.0;
        };
        for (const auto& [id, s] : work) {
            std::printf(
                "  work area %u %s: %zu built, %zu land tiles, %zu of its raw material (%.1f each); blocked by houses "
                "%zu (%.1f%%), producers %zu (%.1f%%), roads and public %zu (%.1f%%), worst %.1f%%\n",
                id, name_of(id).c_str(), s.built, s.land, s.fields,
                static_cast<double>(s.fields) / static_cast<double>(s.built), s.by_houses, share(s.by_houses, s.land),
                s.by_producers, share(s.by_producers, s.land), s.by_ways, share(s.by_ways, s.land), 100.0 * s.worst);
        }
        // 6. Suppliers per processor, next to what the table's rates ask: the processor's raw use
        // over the supplier's output (both per second of their cycles).
        std::map<std::uint32_t, std::size_t> built;
        for (const Instance& in : instances) {
            ++built[in.type->id];
        }
        for (const auto& [id, n] : built) {
            const assets::BuildingType& b = *buildings.by_id(id);
            if (!producer(b) || b.raw_ware == 0 || b.raw_amount == 0) {
                continue;
            }
            std::size_t suppliers = 0;
            const assets::BuildingType* supplier = nullptr;
            for (const auto& [sid, sn] : built) {
                const assets::BuildingType& s = *buildings.by_id(sid);
                if (producer(s) && s.ware == b.raw_ware && s.produce_amount != 0) {
                    suppliers += sn;
                    supplier = supplier != nullptr ? supplier : &s;
                }
            }
            if (supplier == nullptr) {
                continue;
            }
            const double asks =
                (static_cast<double>(b.raw_amount) / static_cast<double>(b.interval)) /
                (static_cast<double>(supplier->produce_amount) / static_cast<double>(supplier->interval));
            std::printf("  supply %u %s (raw %u): %zu built, %zu suppliers, %.2f each; the table's rates ask %.2f\n",
                        id, name_of(id).c_str(), static_cast<unsigned>(b.raw_ware), n, suppliers,
                        static_cast<double>(suppliers) / static_cast<double>(n), asks);
        }
        // 7. What each producer type made against its full speed, the measure of the building window.
        struct Use {
            std::size_t n = 0;
            std::int64_t sum = 0;
            std::int64_t lowest = 100;
        };
        std::map<std::uint32_t, Use> use;
        for (const sim::Production& p : world.productions()) {
            if (!p.used || p.island != c.island || p.elapsed == 0 || !map.contains(p.x, p.y)) {
                continue;
            }
            const sim::MapCell& cell = map.top(p.x, p.y);
            const assets::BuildingType* b = cell.empty() ? nullptr : buildings.by_sprite(cell.sprite);
            if (b == nullptr || !in_city(cell) || !producer(*b)) {
                continue;
            }
            const std::uint32_t cycle = sim::full_speed_seconds(*b, figures);
            if (cycle == 0) {
                continue;
            }
            const std::int64_t full = std::int64_t{p.elapsed} * 32 / cycle;
            const std::int64_t u = full == 0 ? 100 : std::min<std::int64_t>(100, std::int64_t{p.produced} * 100 / full);
            Use& s = use[b->id];
            ++s.n;
            s.sum += u;
            s.lowest = std::min(s.lowest, u);
        }
        for (const auto& [id, s] : use) {
            std::printf("  use %u %s: %zu built, %.0f%% mean, %lld%% lowest\n", id, name_of(id).c_str(), s.n,
                        static_cast<double>(s.sum) / static_cast<double>(s.n), static_cast<long long>(s.lowest));
        }
    }
}

/// `--city-metrics`, the improved computers' land use (PB.3): each city's town zone, how much of its
/// free land lies in its producers' work circles (per producer type) and its house tiles outside it.
/// The game runs on a copy of the world and is not advanced; taking the land use draws nothing.
void land_use_metrics(const sim::World& world, const assets::BuildingTable& buildings,
                      const assets::FigureTable& figures) {
    sim::World copy = world;
    sim::Simulation simulation(copy, buildings, figures, world.saved_rules().value_or(sim::Rules::open1602()));
    const auto name_of = [](std::uint32_t id) {
        for (const assets::OriginalName& n : assets::original_building_names()) {
            if (id >= n.first && id < n.first + n.count) {
                return std::string(n.name);
            }
        }
        return std::string("-");
    };
    for (const sim::ComputerPlayers::LandUseView& v : simulation.computers().land_use()) {
        std::printf("land use P%u island %u city %u: ", unsigned{v.player}, unsigned{v.island}, unsigned{v.city});
        if (!v.zone_valid) {
            std::printf("no town zone");
        } else {
            std::printf("zone %d,%d r%d free %d in work circles %d (%.1f%%)", v.zone_x, v.zone_y, v.zone_radius,
                        v.zone_free, v.zone_work, v.zone_free > 0 ? 100.0 * v.zone_work / v.zone_free : 0.0);
            for (const auto& [type, tiles] : v.zone_work_by_type) {
                std::printf(" | %s %u: %d", name_of(type).c_str(), type, tiles);
            }
        }
        std::printf("; work circles %d; house tiles %d, outside the zone %d\n", v.work_circles, v.house_tiles,
                    v.house_tiles_outside_zone);
    }
}

/// `--town-instances` of a .o1602: every building on the land of a city of a human or computer
/// player, one line each, for drawing towns outside the tool (PB.2): its type's kind, production
/// kind, radius and the needs it serves (as --city-metrics prints them) as the table gives them, and
/// its catchment as the game measures it, with the circle of each radius.
void town_instances(const sim::World& world, const assets::BuildingTable& buildings) {
    namespace prod = assets::prod;
    // The circles of the radii in use, as the game measures them: the half width at each row.
    std::set<std::uint8_t> radii;
    for (const assets::BuildingType& b : buildings.types()) {
        if (b.radius != 0) {
            radii.insert(b.radius);
        }
    }
    for (const std::uint8_t r : radii) {
        std::printf("circle %u:", static_cast<unsigned>(r));
        for (const std::uint8_t half : sim::circle_table(r)) {
            std::printf(" %u", static_cast<unsigned>(half));
        }
        std::printf("\n");
    }
    for (std::size_t i = 0; i < world.islands().size(); ++i) {
        const sim::IslandMap& map = world.islands()[i].map;
        bool any = false;
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            for (std::uint32_t x = 0; x < map.width(); ++x) {
                const sim::MapCell& cell = map.top(x, y);
                if (cell.empty() || cell.city == sim::MapCell::kNoCity) {
                    continue;
                }
                const sim::City* city = world.city(static_cast<std::uint16_t>(i), cell.city);
                const sim::Player* owner = city != nullptr ? world.player(city->owner) : nullptr;
                if (owner == nullptr ||
                    (owner->role != sim::PlayerRole::Human && owner->role != sim::PlayerRole::Computer)) {
                    continue;
                }
                const sim::SubTile sub = map.sub_tile(buildings, x, y);
                if (sub.building == nullptr || sub.origin_x != static_cast<std::int32_t>(x) ||
                    sub.origin_y != static_cast<std::int32_t>(y)) {
                    continue;
                }
                if (!any) {
                    std::printf("island %zu size %ux%u\n", i, map.width(), map.height());
                    any = true;
                }
                const assets::BuildingType& b = *sub.building;
                std::uint32_t w = 1;
                std::uint32_t h = 1;
                sim::rotated_size(b, cell.rotation, w, h);
                const sim::Catchment area =
                    sim::catchment_of(b, cell.rotation, sim::TilePos{sub.origin_x, sub.origin_y});
                const sim::House* house = world.house(static_cast<std::uint16_t>(i), static_cast<std::uint16_t>(x),
                                                      static_cast<std::uint16_t>(y));
                std::printf(
                    "building island %zu city %u owner %u role %u id %u kind %d prod %d at %u,%u size %ux%u "
                    "radius %u serves 0x%X centre %d,%d parity %u,%u class %d\n",
                    i, static_cast<unsigned>(cell.city), static_cast<unsigned>(city->owner),
                    static_cast<unsigned>(owner->role), b.id, b.kind, b.prod_kind, x, y, w, h,
                    static_cast<unsigned>(b.radius),
                    static_cast<unsigned>(sim::service_of(b) |
                                          (b.prod_kind == prod::kMarket ? assets::public_building::kMarket : 0U)),
                    area.centre.x, area.centre.y, static_cast<unsigned>(area.parity_x),
                    static_cast<unsigned>(area.parity_y),
                    house != nullptr ? static_cast<int>(house->resident_class) : -1);
            }
        }
    }
}

int own_state(const sim::World& world, const assets::BuildingTable& buildings, bool buildings_of_players, bool summary,
              bool towns, bool town_maps) {
    for (std::size_t i = 0; i < world.players().size(); ++i) {
        const sim::Player& p = world.players()[i];
        std::printf("player %zu: role %u, banner %u, money %d %s\n", i, static_cast<unsigned>(p.role),
                    static_cast<unsigned>(p.banner), p.money, annokit::core::cp1252_to_utf8(p.name).c_str());
    }
    for (const sim::City& c : world.cities()) {
        std::size_t goods = 0;
        for (const std::uint32_t amount : c.goods) {
            goods += amount != 0 ? 1U : 0U;
        }
        std::printf("city: island %u #%u, owner %u, \"%s\", %zu goods in stock\n", c.island, c.index,
                    static_cast<unsigned>(c.owner), annokit::core::cp1252_to_utf8(c.name).c_str(), goods);
    }
    for (const sim::Ship& s : world.ships()) {
        std::printf("ship \"%s\": figure %u, owner %u, at %u,%u\n", annokit::core::cp1252_to_utf8(s.name).c_str(),
                    s.figure, static_cast<unsigned>(s.owner), s.x, s.y);
    }
    for (const sim::ComputerProducer& p : world.balance().computer_producers) {
        std::printf("computer producer changed: %s\n", sim::producer_text(p).c_str());
    }
    if (buildings_of_players) {
        // Tiles by owner and building, then buildings by their footprint.
        std::map<std::pair<unsigned, std::uint32_t>, std::size_t> tiles;
        for (const sim::WorldIsland& island : world.islands()) {
            const sim::IslandMap& map = island.map;
            for (std::uint32_t y = 0; y < map.height(); ++y) {
                for (std::uint32_t x = 0; x < map.width(); ++x) {
                    const sim::MapCell& cell = map.top(x, y);
                    const assets::BuildingType* b = cell.empty() ? nullptr : buildings.by_sprite(cell.sprite);
                    if (b != nullptr && cell.owner < world.players().size()) {
                        ++tiles[{static_cast<unsigned>(cell.owner), b->id}];
                    }
                }
            }
        }
        unsigned last = ~0U;
        for (const auto& [key, n] : tiles) {
            const assets::BuildingType* b = buildings.by_id(key.second);
            const std::size_t count = n / std::max<std::size_t>(b != nullptr ? b->tile_count() : 1, 1);
            if (key.first != last) {
                std::printf("%sbuildings of player %u:", last == ~0U ? "" : "\n", key.first);
                last = key.first;
            }
            std::printf(" %u(x%zu)", key.second, count);
        }
        if (last != ~0U) {
            std::printf("\n");
        }
    }
    if (summary) {
        player_summary(world, buildings);
    }
    if (towns || town_maps) {
        town_summary(world, buildings, town_maps);
    }
    std::printf("%zu players, %zu cities, %zu ships, %zu soldiers\n", world.players().size(), world.cities().size(),
                world.ships().size(), world.soldiers().size());
    return 0;
}

/// `islands` of a .o1602: size, position and the most common buildings on the top layer.
int own_islands(const sim::World& world, const assets::BuildingTable& buildings) {
    for (const sim::WorldIsland& island : world.islands()) {
        const sim::IslandMap& map = island.map;
        std::map<std::uint32_t, std::size_t> histogram;
        for (std::uint32_t y = 0; y < map.height(); ++y) {
            for (std::uint32_t x = 0; x < map.width(); ++x) {
                const sim::MapCell& cell = map.top(x, y);
                const assets::BuildingType* b = cell.empty() ? nullptr : buildings.by_sprite(cell.sprite);
                if (b != nullptr) {
                    ++histogram[b->id];
                }
            }
        }
        std::vector<std::pair<std::size_t, std::uint32_t>> top;
        for (const auto& [id, n] : histogram) {
            top.emplace_back(n, id);
        }
        std::sort(top.rbegin(), top.rend());
        std::printf("island #%u  size %ux%u  pos (%u,%u)  %zu distinct ids; most common:", island.header.number,
                    map.width(), map.height(), island.x, island.y, histogram.size());
        for (std::size_t i = 0; i < std::min<std::size_t>(5, top.size()); ++i) {
            std::printf(" %u(x%zu)", top[i].second, top[i].first);
        }
        std::printf("\n");
    }
    std::printf("%zu islands\n", world.islands().size());
    return 0;
}

int cmd_set_rules(const Args& args) {
    const auto kontors = args.options.find("--more-kontors");
    if (args.positional.size() != 2 || kontors == args.options.end() ||
        (kontors->second != "on" && kontors->second != "off")) {
        return usage();
    }
    const fs::path in(args.positional[0]);
    const fs::path out(args.positional[1]);
    std::error_code ec;
    if (fs::exists(out, ec)) {
        std::fprintf(stderr, "error: %s exists; the tool writes a new file only\n", out.string().c_str());
        return 1;
    }
    const auto mods = args.options.find("--mods");
    auto own = read_own_save(in, mods != args.options.end() ? &mods->second : nullptr);
    if (!own) {
        std::fprintf(stderr, "error: %s is no savegame of Open1602 (.o1602)\n", in.string().c_str());
        return 1;
    }
    if (!*own) {
        return fail(own->error());
    }
    sim::World& world = (*own)->world;
    if (!world.saved_rules()) {
        std::fprintf(stderr, "error: %s keeps no game settings (a new game takes those of its start)\n",
                     in.string().c_str());
        return 1;
    }
    sim::Rules rules = *world.saved_rules();
    rules.more_kontors = kontors->second == "on";
    if (!rules.more_kontors) {
        // Off with further Kontors, standing or ruined, would turn them into Kontors no rule knows:
        // ports nothing docks at, and ruins, that hold land in the next territory pass. Refused,
        // nothing written.
        world.set_more_kontors(true);
        if (const sim::City* c = sim::city_with_further_kontors(world, (*own)->buildings)) {
            std::fprintf(stderr,
                         "error: city %s (island %u) has a further Kontor or the ruin of one; the setting "
                         "cannot be switched off for this game\n",
                         annokit::core::cp1252_to_utf8(c->name).c_str(), static_cast<unsigned>(c->island));
            return 1;
        }
    }
    world.set_saved_rules(rules);
    // Saved as loaded, without running it: the figures and clocks stay as they were.
    auto bytes = sim::write_game(world, (*own)->buildings);
    if (!bytes) {
        return fail(bytes.error());
    }
    if (auto status = publish_file(out, *bytes, false); !status) {
        return fail(status.error());
    }
    std::printf("%s: several Kontors per city %s\n", out.string().c_str(), rules.more_kontors ? "on" : "off");
    return 0;
}

int cmd_aggressor(const Args& args) {
    if (args.positional.empty() || args.positional.size() > 2 ||
        (args.options.contains("--player") && !args.number("--player"))) {
        return usage();
    }
    // --character N: the character dealt (1 trader .. 5 industrialist), the aggressor without it.
    const std::size_t dealt = args.options.contains("--character") ? args.number("--character").value_or(0) : 4;
    if (dealt < 1 || dealt > 5) {
        std::fprintf(stderr, "error: --character takes 1 (trader) to 5 (industrialist)\n");
        return 1;
    }
    const fs::path in(args.positional[0]);
    const bool write = args.positional.size() == 2;
    const fs::path out = write ? fs::path(args.positional[1]) : fs::path();
    std::error_code ec;
    if (write && fs::exists(out, ec) && !args.flag("--overwrite")) {
        std::fprintf(stderr, "error: %s exists; pass --overwrite to replace it\n", out.string().c_str());
        return 1;
    }
    const auto mods = args.options.find("--mods");
    auto own = read_own_save(in, mods != args.options.end() ? &mods->second : nullptr);
    if (!own) {
        std::fprintf(stderr, "error: %s is no savegame of Open1602 (.o1602)\n", in.string().c_str());
        return 1;
    }
    if (!*own) {
        return fail(own->error());
    }
    sim::World& world = (*own)->world;
    if (!world.saved_rules()) {
        std::fprintf(stderr, "error: %s keeps no game settings (a new game takes those of its start)\n",
                     in.string().c_str());
        return 1;
    }
    if (world.saved_rules()->bugs.classic_ai) {
        std::fprintf(stderr,
                     "error: %s plays with the original's computers (classic AI); only improved computers have a "
                     "character\n",
                     in.string().c_str());
        return 1;
    }
    auto game = assets::GameDirectory::from_environment();
    if (!game) {
        return fail(game.error());
    }
    auto figures = assets::FigureTable::load(*game);
    if (!figures) {
        return fail(figures.error());
    }
    // The computers' state lives in the running game: loaded into a simulation (with the saved
    // rules), changed there and saved with it, without running a tick.
    sim::Simulation simulation(world, (*own)->buildings, *figures);
    if (simulation.state_damaged()) {
        std::fprintf(stderr, "error: the running game's state in %s could not be read\n", in.string().c_str());
        return 1;
    }
    static constexpr std::array<std::string_view, 6> kCharacters = {"none yet", "trader",    "conqueror",
                                                                    "settler",  "aggressor", "industrialist"};
    const auto chosen = static_cast<std::uint8_t>(dealt);  // ai::character values
    const auto character = [&](sim::PlayerId player) -> std::optional<std::uint8_t> {
        for (const sim::ComputerPlayers::View& v : simulation.computers().view()) {
            if (v.player == player) {
                return v.character;
            }
        }
        return std::nullopt;  // a computer seat without a state yet (a game saved after the host left)
    };
    const std::optional<std::size_t> only = args.number("--player");
    if (only && (*only >= world.players().size() || world.players()[*only].role != sim::PlayerRole::Computer)) {
        std::fprintf(stderr, "error: player %zu is no computer player\n", *only);
        return 1;
    }
    // A scripted faction's seat is its scripts' (Faction::scripted), not the computers'.
    const auto scripted = [&](std::size_t i) { return world.faction(world.players()[i]).scripted; };
    if (only && scripted(*only)) {
        std::fprintf(stderr, "error: player %zu is played by its faction's scripts\n", *only);
        return 1;
    }
    std::size_t switched = 0;
    for (std::size_t i = 0; i < world.players().size(); ++i) {
        const auto id = static_cast<sim::PlayerId>(i);
        if (world.players()[i].role != sim::PlayerRole::Computer) {
            continue;
        }
        if (scripted(i)) {
            std::printf("player %zu: scripted, no character\n", i);
            continue;
        }
        const std::optional<std::uint8_t> was = character(id);
        const bool pick = write && (!only || *only == i) && was != chosen;
        if (pick) {
            // A seat without a state is taken on first, as the computers' next step would.
            if (!simulation.computers().set_character(id, chosen)) {
                std::fprintf(stderr, "error: player %zu could not be made %s\n", i, kCharacters[chosen].data());
                return 1;
            }
            ++switched;
        }
        std::printf("player %zu: %s%s%s\n", i,
                    was ? kCharacters[std::min<std::size_t>(*was, kCharacters.size() - 1)].data() : "no state yet",
                    pick ? " -> " : "", pick ? kCharacters[chosen].data() : "");
    }
    if (!write) {
        return 0;
    }
    auto bytes = sim::write_game(world, (*own)->buildings, &simulation);
    if (!bytes) {
        return fail(bytes.error());
    }
    // Written whole under a name of its own beside it, then moved in: over a file there only with
    // --overwrite (the old file or the whole new one, also when out is in).
    if (auto status = publish_file(out, *bytes, args.flag("--overwrite")); !status) {
        std::fprintf(stderr, "error: %s%s\n", status.error().message.c_str(),
                     args.flag("--overwrite") ? "" : "; pass --overwrite to replace it");
        return 1;
    }
    std::printf("%s: %zu computer players made %s\n", out.string().c_str(), switched, kCharacters[chosen].data());
    return 0;
}

int cmd_state(const Args& args) {
    if (args.positional.size() != 1) {
        return usage();
    }
    const auto mods = args.options.find("--mods");
    if (auto own = read_own_save(fs::path(args.positional[0]), mods != args.options.end() ? &mods->second : nullptr)) {
        if (!*own) {
            return fail(own->error());
        }
        const int status = own_state((*own)->world, (*own)->buildings, args.flag("--buildings"), args.flag("--summary"),
                                     args.flag("--towns"), args.flag("--town-maps"));
        if (status == 0 && args.flag("--city-metrics")) {
            auto game = assets::GameDirectory::from_environment();
            if (!game) {
                return fail(game.error());
            }
            auto figures = assets::FigureTable::load(*game);
            if (!figures) {
                return fail(figures.error());
            }
            city_metrics((*own)->world, (*own)->buildings, &*figures);
            land_use_metrics((*own)->world, (*own)->buildings, *figures);
        }
        if (status == 0 && args.flag("--town-instances")) {
            town_instances((*own)->world, (*own)->buildings);
        }
        return status;
    }
    auto file = assets::ChunkFile::load(fs::path(args.positional[0]));
    if (!file) {
        return fail(file.error());
    }
    auto players = assets::load_players(*file);
    auto ships = assets::load_ships(*file);
    auto state = assets::load_game_state(*file);
    if (!players || !ships || !state) {
        return fail(!players ? players.error() : !ships ? ships.error() : state.error());
    }
    for (const auto& p : *players) {
        std::printf("player %u: kind 0x%02X, colour %u, money %d %s\n", p.slot, static_cast<unsigned>(p.kind),
                    static_cast<unsigned>(p.colour), p.money, annokit::core::cp1252_to_utf8(p.name).c_str());
    }
    for (const auto& c : state->cities) {
        std::printf("city: island %u #%u, owner %u, \"%s\"\n", c.island, c.index, c.owner,
                    annokit::core::cp1252_to_utf8(c.name).c_str());
    }
    for (const auto& w : state->warehouses) {
        std::size_t used = 0;
        for (const auto& s : w.wares) {
            used += (s.raw[0] | s.raw[1] | s.raw[2] | (s.raw[3] & 0xFFFFU)) != 0 ? 1U : 0U;
        }
        std::printf("warehouse: island %u #%u at %u,%u, %zu goods with data\n", w.island, w.city, w.x, w.y, used);
        if (args.flag("--wares")) {
            for (const auto& s : w.wares) {
                std::printf("  ware %2u (producer %u): %6.2f t   raw %08X %08X %08X %08X\n", s.ware, s.producer_id,
                            s.stock() / static_cast<double>(assets::kStockUnitsPerTon), s.raw[0], s.raw[1], s.raw[2],
                            s.raw[3]);
            }
        }
    }
    struct Counts {
        std::size_t buildings = 0;
        std::size_t working = 0;
        std::size_t disabled = 0;
    };
    std::map<unsigned, Counts> production;
    for (const auto& p : state->production) {
        Counts& c = production[p.island];
        ++c.buildings;
        c.working += p.enabled && p.rate != 0 ? 1U : 0U;
        c.disabled += p.enabled ? 0U : 1U;
        if (args.flag("--production")) {
            constexpr double kTon = assets::kStockUnitsPerTon;
            std::printf(
                "  production %u: %2u,%2u %-3s rate %3u, next %3u s, raw %5.2f/%5.2f t, stock %5.2f t, idle %2u, "
                "produced %5.2f t in %3u s\n",
                p.island, p.x, p.y, p.enabled ? "on" : "off", p.rate, p.countdown, p.raw / kTon, p.raw2 / kTon,
                p.stock / kTon, p.idle_cycles, p.produced / kTon, p.elapsed);
        }
    }
    for (const auto& [island, c] : production) {
        std::printf("production: island %u, %zu buildings, %zu working, %zu switched off\n", island, c.buildings,
                    c.working, c.disabled);
    }
    std::map<unsigned, std::size_t> deer;
    for (const auto& a : state->animals) {
        ++deer[a.island];
    }
    std::printf("deer: %zu on %zu islands\n", state->animals.size(), deer.size());
    for (const auto& s : *ships) {
        std::printf("ship \"%s\": figure %u, owner %u, at %u,%u, direction %u, island %s\n",
                    annokit::core::cp1252_to_utf8(s.name).c_str(), s.figure, s.owner, s.x, s.y, s.direction,
                    s.island == 0xFF ? "-" : std::to_string(s.island).c_str());
    }
    return 0;
}

int cmd_islands(const Args& args) {
    if (args.positional.size() != 1) {
        return usage();
    }
    if (auto own = read_own_save(fs::path(args.positional[0]))) {
        return *own ? own_islands((*own)->world, (*own)->buildings) : fail(own->error());
    }
    auto file = assets::ChunkFile::load(fs::path(args.positional[0]));
    if (!file) {
        return fail(file.error());
    }
    auto islands = assets::load_islands(*file);
    if (!islands) {
        return fail(islands.error());
    }
    for (const auto& island : *islands) {
        const auto& h = island.header;
        std::printf("%s #%u  size %ux%u  pos (%u,%u)  layers %zu\n", h.chunk_name.c_str(), h.number, h.width, h.height,
                    h.pos_x, h.pos_y, island.layers.size());
        for (std::size_t l = 0; l < island.layers.size(); ++l) {
            std::map<std::uint16_t, std::size_t> histogram;
            for (const auto& tile : island.layers[l]) {
                ++histogram[tile.id];
            }
            std::vector<std::pair<std::size_t, std::uint16_t>> top;
            for (const auto& [id, n] : histogram) {
                top.emplace_back(n, id);
            }
            std::sort(top.rbegin(), top.rend());
            std::printf("  layer %zu: %zu tiles, %zu distinct ids; most common:", l, island.layers[l].size(),
                        histogram.size());
            for (std::size_t i = 0; i < std::min<std::size_t>(5, top.size()); ++i) {
                std::printf(" %u(x%zu)", top[i].second + assets::IslandTile::kCodIdOffset, top[i].first);
            }
            std::printf("\n");
        }
    }
    std::printf("%zu islands\n", islands->size());
    return 0;
}

int cmd_new_world(const Args& args) {
    if (args.positional.size() != 1) {
        return usage();
    }
    auto game = assets::GameDirectory::from_environment();
    if (!game) {
        return fail(game.error());
    }
    auto buildings = assets::BuildingTable::load(*game);
    if (!buildings) {
        return fail(buildings.error());
    }
    auto texts = assets::TextTable::load(*game);
    if (!texts) {
        return fail(texts.error());
    }
    sim::NewGameOptions options;
    options.name = "Spieler";
    options.difficulty = static_cast<std::uint8_t>(std::min<std::size_t>(args.number("--level").value_or(0), 3));
    options.world.seed = args.number("--seed").value_or(1);
    options.world.guarantee_resources = true;
    if (const auto it = args.options.find("--mods"); it != args.options.end()) {
        // The island templates of the packages of a mods folder, drawn with the original's.
        std::vector<std::string> problems;
        const auto packages = assets::load_mod_packages(fs::path(it->second), problems);
        options.world.package_islands = sim::load_package_islands(packages, problems);
        // And their climates, which take a share of the islands (their forest of the original's trees).
        for (const assets::ModPackage& package : packages) {
            if (const auto bytes = annokit::core::read_file(package.folder / sim::kClimatesFile)) {
                const std::string_view text(reinterpret_cast<const char*>(bytes->data()), bytes->size());
                sim::apply_climates_file(options.world.climates, package.id, text, problems, &*buildings);
            }
        }
        for (const std::string& p : problems) {
            std::fprintf(stderr, "warning: %s\n", p.c_str());
        }
    }
    // A world for more than the original's players grows with them, as in the game's start dialog.
    sim::WorldSettings w = sim::settings_for_players(
        static_cast<std::uint8_t>(std::clamp<std::size_t>(args.number("--players").value_or(4), 1, sim::kMaxPlayers)));
    if (const auto size = args.pair("--world", 'x')) {
        w.width = static_cast<std::uint32_t>(std::max(0, size->first));
        w.height = static_cast<std::uint32_t>(std::max(0, size->second));
    }
    // A .o1602 holds any number of players; a .gam the original's seven slots, of which the natives
    // (two climates) and the pirates take three: told before the world is made.
    const fs::path out_path{std::string(args.positional[0])};
    const bool own_format = out_path.extension() == sim::kSaveExtension;
    constexpr std::size_t kGamPlayers = assets::kOriginalPlayerSlots - 3;
    if (!own_format && w.players > kGamPlayers) {
        std::fprintf(stderr,
                     "error: a .gam holds at most %zu players (with the natives and pirates); use %zu or fewer, "
                     "or write a %s\n",
                     kGamPlayers, kGamPlayers, std::string(sim::kSaveExtension).c_str());
        return 1;
    }
    const auto islands = amount(args, "--island-count");
    const auto villages = amount(args, "--villages");
    const auto volcanoes = amount(args, "--volcano-islands");
    if (!islands || !villages || !volcanoes) {
        return usage();
    }
    w.islands = *islands;
    w.natives = *villages;
    w.volcanoes = *volcanoes;
    if (const auto it = args.options.find("--island-sizes"); it != args.options.end()) {
        w.sizes = it->second == "small"   ? sim::WorldSettings::Sizes::Small
                  : it->second == "large" ? sim::WorldSettings::Sizes::Large
                                          : sim::WorldSettings::Sizes::Mixed;
    }
    if (const auto it = args.options.find("--island-shapes"); it != args.options.end()) {
        w.shapes = it->second == "own"     ? sim::WorldSettings::Shapes::Own
                   : it->second == "mixed" ? sim::WorldSettings::Shapes::Mixed
                                           : sim::WorldSettings::Shapes::Templates;
    }
    if (const auto it = args.options.find("--island-preset"); it != args.options.end()) {
        const auto preset = std::ranges::find(sim::landscape_presets(), it->second, &sim::LandscapePreset::name);
        if (preset == sim::landscape_presets().end()) {
            std::fprintf(stderr, "--island-preset: no preset %s\n", std::string(it->second).c_str());
            return usage();
        }
        w.shapes = sim::WorldSettings::Shapes::Own;
        w.landscape = preset->landscape;
    }
    for (const std::string_view key : sim::landscape_names::kKeys) {
        const std::string option = "--island-" + std::string(key);
        if (const auto it = args.options.find(option);
            it != args.options.end() && !sim::set_landscape(w.landscape, key, it->second)) {
            std::fprintf(stderr, "%s: bad value %s\n", option.c_str(), std::string(it->second).c_str());
            return usage();
        }
    }
    if (const auto gold = args.number("--gold-islands")) {
        w.gold_islands = static_cast<std::uint8_t>(std::min<std::size_t>(*gold, sim::WorldSettings::kMaxGoldIslands));
    }
    if (args.flag("--together")) {
        w.starts = sim::WorldSettings::Starts::Together;
    }
    options.custom = sim::fit_landscape(w);  // room for the largest island of its own size
    std::vector<std::string> warnings;
    auto world = sim::start_new_game(*game, *buildings, *texts, options, &warnings);
    if (!world) {
        return fail(world.error());
    }
    for (const auto& text : warnings) {
        std::fprintf(stderr, "warning: %s\n", text.c_str());
    }
    std::printf("world %ux%u, %zu islands, %zu ships\n", world->width(), world->height(), world->islands().size(),
                world->ships().size());
    std::size_t villages_made = 0;
    for (const sim::City& c : world->cities()) {
        const sim::Player* p = world->player(c.owner);
        villages_made += p != nullptr && world->behaviour(*p) == sim::FactionBehaviour::Natives ? 1U : 0U;
    }
    std::printf("native villages %zu\n", villages_made);
    std::size_t volcano_islands = 0;
    for (const sim::WorldIsland& island : world->islands()) {
        volcano_islands += island.craters.empty() ? 0U : 1U;
    }
    std::printf("islands with a volcano %zu\n", volcano_islands);
    for (std::size_t c = 0; c < world->balance().climates.size(); ++c) {
        const auto n =
            std::ranges::count(world->islands(), static_cast<std::uint8_t>(c + 1), &sim::WorldIsland::climate);
        std::printf("islands of climate %s %td\n", world->balance().climates[c].id.c_str(), n);
    }
    if (own_format && args.flag("--without-original")) {
        world->set_source(nullptr);  // no section ORIG: a map to pass on holds nothing of the original's files
    }
    auto bytes = own_format ? sim::write_game(*world, *buildings) : sim::write_savegame(*world, *buildings);
    if (!bytes) {
        return fail(bytes.error());
    }
    if (auto status = annokit::core::write_file(out_path, *bytes); !status) {
        return fail(status.error());
    }
    std::printf("-> %s\n", std::string(args.positional[0]).c_str());
    return 0;
}

/// A savegame of the original or of Open1602 exported as a .GAM; with --via-own first through
/// Open1602's own format (as a game saved and loaded again), to see what the export loses.
int cmd_export(const Args& args) {
    if (args.positional.size() != 2) {
        return usage();
    }
    auto game = assets::GameDirectory::from_environment();
    if (!game) {
        return fail(game.error());
    }
    auto buildings = assets::BuildingTable::load(*game);
    if (!buildings) {
        return fail(buildings.error());
    }
    auto bytes = annokit::core::read_file(fs::path(args.positional[0]));
    if (!bytes) {
        return fail(bytes.error());
    }
    std::vector<std::string> warnings;
    const auto load = [&]() -> annokit::core::Result<sim::World> {
        if (sim::is_open1602_save(*bytes)) {
            return sim::read_game(*bytes, *buildings, &warnings);
        }
        auto file = assets::ChunkFile::from_bytes(*bytes);
        if (!file) {
            return file.error();
        }
        return sim::load_world(*file, *buildings, *game, &warnings);
    };
    annokit::core::Result<sim::World> world = load();
    if (!world) {
        return fail(world.error());
    }
    if (args.flag("--via-own")) {
        auto own = sim::write_game(*world, *buildings);
        if (!own) {
            return fail(own.error());
        }
        world = sim::read_game(*own, *buildings, &warnings);
        if (!world) {
            return fail(world.error());
        }
    }
    for (const auto& text : warnings) {
        std::fprintf(stderr, "warning: %s\n", text.c_str());
    }
    auto out = sim::write_savegame(*world, *buildings);
    if (!out) {
        return fail(out.error());
    }
    if (auto status = annokit::core::write_file(fs::path(args.positional[1]), *out); !status) {
        return fail(status.error());
    }
    std::printf("-> %s\n", std::string(args.positional[1]).c_str());
    return 0;
}

}  // namespace o1602::tool
