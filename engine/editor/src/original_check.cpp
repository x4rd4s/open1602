// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/editor/original_check.hpp"

#include <algorithm>

#include "o1602/sim/faction.hpp"
#include "o1602/sim/original_limits.hpp"

namespace o1602::editor {

namespace {

using Kind = LimitProblem::Kind;

void at_most(std::vector<LimitProblem>& problems, Kind kind, std::size_t count, std::size_t limit) {
    if (count > limit) {
        problems.push_back(LimitProblem{kind, count, limit});
    }
}

}  // namespace

std::vector<LimitProblem> original_limit_problems(const sim::World& world) {
    namespace original = sim::original;
    std::vector<LimitProblem> problems;
    if (world.width() != original::kWorldWidth || world.height() != original::kWorldHeight) {
        LimitProblem p{Kind::MapSize};
        p.width = world.width();
        p.height = world.height();
        problems.push_back(p);
    }
    at_most(problems, Kind::Islands, world.islands().size(), original::kMaxIslands);
    for (std::size_t i = 0; i < world.islands().size(); ++i) {
        const sim::WorldIsland& island = world.islands()[i];
        if (island.map.width() > original::kMaxIslandSide || island.map.height() > original::kMaxIslandSide) {
            LimitProblem p{Kind::IslandSize};
            p.island = i;
            p.limit = original::kMaxIslandSide;
            p.width = island.map.width();
            p.height = island.map.height();
            problems.push_back(p);
        }
        if (island.header.deposits.size() > original::kMaxDeposits) {
            LimitProblem p{Kind::Deposits, island.header.deposits.size(), original::kMaxDeposits};
            p.island = i;
            problems.push_back(p);
        }
        if (island.swapped_crops != 0) {
            LimitProblem p{Kind::Crops};
            p.island = i;
            problems.push_back(p);
        }
    }
    // The cities of each island: the original numbers them in three bits. A gap left by a city that
    // is gone counts as well, since the numbers stay: the highest number tells, in whatever order
    // the cities come.
    std::vector<std::size_t> island_cities(world.islands().size(), 0);
    for (const sim::City& c : world.cities()) {
        if (c.island < island_cities.size()) {
            island_cities[c.island] = std::max(island_cities[c.island], std::size_t{c.index} + 1);
        }
    }
    for (std::size_t i = 0; i < island_cities.size(); ++i) {
        if (island_cities[i] > original::kMaxCitiesPerIsland) {
            LimitProblem p{Kind::IslandCities, island_cities[i], original::kMaxCitiesPerIsland};
            p.island = i;
            problems.push_back(p);
        }
    }
    at_most(problems, Kind::Cities, world.cities().size(), original::kMaxCities);
    at_most(problems, Kind::Ships, world.ships().size(), original::kMaxShips);
    at_most(problems, Kind::Soldiers, world.soldiers().size(), original::kMaxSoldiers);
    at_most(problems, Kind::Towers, world.towers().size(), original::kMaxTowers);
    std::size_t starting = 0;
    for (const sim::Player& p : world.players()) {
        // Not the trader, the pirates or the natives, nor a slot that only holds a place.
        starting += p.role == sim::PlayerRole::Neutral || p.status == sim::PlayerStatus::Absent ? 0U : 1U;
    }
    at_most(problems, Kind::Players, starting, original::kMaxStartPlayers);
    if (!world.own_buildings().empty() || !world.own_figures().empty() || !world.goods().own_goods().empty()) {
        problems.push_back(LimitProblem{Kind::PackageContent});
    }
    if (!world.resident_classes().empty() || !world.infra_levels().empty()) {
        problems.push_back(LimitProblem{Kind::PackageClasses});
    }
    if (world.factions() != sim::base_factions()) {
        problems.push_back(LimitProblem{Kind::PackageFactions});
    }
    if (world.balance() != sim::Balance{}) {
        problems.push_back(LimitProblem{Kind::Balance});
    }
    if (!world.scenario_script().empty()) {
        problems.push_back(LimitProblem{Kind::Script});
    }
    if (std::any_of(world.players().begin(), world.players().end(),
                    [](const sim::Player& p) { return p.scenario.has(sim::scenario_flag::kPiratePeace); })) {
        problems.push_back(LimitProblem{Kind::PiratePeace});
    }
    if (std::any_of(world.players().begin(), world.players().end(), [](const sim::Player& p) {
            return p.role == sim::PlayerRole::Computer && p.first_island != sim::FirstIsland::Original;
        })) {
        problems.push_back(LimitProblem{Kind::FirstIsland});
    }
    if (std::ranges::any_of(world.players(), [](const sim::Player& p) { return p.team != 0; })) {
        problems.push_back(LimitProblem{Kind::Teams});
    }
    if (std::ranges::any_of(world.players(), [](const sim::Player& p) {
            return p.role == sim::PlayerRole::Computer && p.ai_level != 0;
        })) {
        problems.push_back(LimitProblem{Kind::AiLevels});
    }
    if (const auto& info = world.scenario_info(); info && info->shuffle_starts) {
        problems.push_back(LimitProblem{Kind::StartPlaces});
    }
    std::size_t pairs = 0;
    for (const sim::Ship& s : world.ships()) {
        pairs += static_cast<std::size_t>(
            std::ranges::count_if(s.cargo, [](const sim::CargoSlot& c) { return sim::units_in(c) > 1; }));
    }
    at_most(problems, Kind::HoldPairs, pairs, 0);
    const std::size_t players = world.players().size();
    for (std::size_t i = 0; i < players * players; ++i) {
        if (world.diplomacy().allied(static_cast<sim::PlayerId>(i / players),
                                     static_cast<sim::PlayerId>(i % players))) {
            problems.push_back(LimitProblem{Kind::Alliances});
            break;
        }
    }
    return problems;
}

std::string describe(const LimitProblem& p, const sim::World& world) {
    namespace original = sim::original;
    const auto n = [](std::size_t v) { return std::to_string(v); };
    const auto counted = [&](const char* what) {
        return n(p.count) + " " + what + ", the original holds " + n(p.limit);
    };
    const std::string island =
        "island " + (p.island < world.islands().size() ? n(world.islands()[p.island].header.number) : n(p.island));
    switch (p.kind) {
        case Kind::MapSize:
            return "the map is " + n(p.width) + " x " + n(p.height) + " tiles, the original's is " +
                   n(original::kWorldWidth) + " x " + n(original::kWorldHeight);
        case Kind::Islands:
            return counted("islands");
        case Kind::Cities:
            return counted("cities");
        case Kind::Ships:
            return counted("ships");
        case Kind::Soldiers:
            return counted("soldiers");
        case Kind::Towers:
            return counted("towers");
        case Kind::Players:
            return counted("players");
        case Kind::IslandSize:
            return island + " is " + n(p.width) + " x " + n(p.height) + " tiles, the original's are at most " +
                   n(p.limit) + " a side";
        case Kind::Deposits:
            return island + " has " + n(p.count) + " deposits, the original's have at most " + n(p.limit);
        case Kind::IslandCities:
            return island + " has " + n(p.count) + " cities, the original's hold at most " + n(p.limit);
        case Kind::PackageContent:
            return "buildings, figures or goods of a content package";
        case Kind::PackageClasses:
            return "classes of inhabitants or unlock levels of a content package";
        case Kind::PackageFactions:
            return "factions of a content package";
        case Kind::Balance:
            return "values of the balance changed by a content package";
        case Kind::Script:
            return "a script";
        case Kind::PiratePeace:
            return "a lasting peace with the pirates";
        case Kind::FirstIsland:
            return "a computer's first island chosen";
        case Kind::StartPlaces:
            return "start places at random";
        case Kind::HoldPairs:
            return n(p.count) + " holds with two land units, the original's take one";
        case Kind::Crops:
            return island + " grows crops otherwise than its climate";
        case Kind::Alliances:
            return "players allied at the start";
        case Kind::Teams:
            return "fixed teams";
        case Kind::AiLevels:
            return "computers with a strength of their own";
    }
    return {};
}

std::vector<std::string> check_original_limits(const sim::World& world) {
    std::vector<std::string> lines;
    for (const LimitProblem& p : original_limit_problems(world)) {
        lines.push_back(describe(p, world));
    }
    return lines;
}

}  // namespace o1602::editor
