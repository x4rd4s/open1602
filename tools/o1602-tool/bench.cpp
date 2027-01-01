// SPDX-License-Identifier: GPL-3.0-or-later
//
// o1602-tool bench: runs a game headless as fast as it goes and measures the ticks, for estimating
// what a computer needs (docs/performance.md). Every player is handed to the computer so that the
// world keeps building without anyone at the controls.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <vector>

#include "army.hpp"
#include "mod_rules.hpp"
#include "tool.hpp"

#include "annokit/core/file.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/chunk_file.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/assets/game_content.hpp"
#include "o1602/assets/game_directory.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/sim/balance.hpp"
#include "o1602/sim/consumption.hpp"
#include "o1602/sim/new_game.hpp"
#include "o1602/sim/save_game.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/world.hpp"
#include "o1602/sim/world_plan.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// windows.h first
#include <psapi.h>
#else
#include <cstdlib>
#include <sys/resource.h>
#include <time.h>
#endif

namespace o1602::tool {

namespace {

using Clock = std::chrono::steady_clock;

double ms_since(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

/// CPU time of the calling thread in microseconds, which other threads and processes taking the
/// core do not inflate (BT-4); nothing where it is not available or too coarse (Windows counts
/// thread time in scheduler quanta).
std::optional<double> thread_cpu_us() {
#if !defined(_WIN32) && defined(CLOCK_THREAD_CPUTIME_ID)
    timespec t{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) == 0) {
        return static_cast<double>(t.tv_sec) * 1e6 + static_cast<double>(t.tv_nsec) / 1e3;
    }
#endif
    return std::nullopt;
}

/// The load average of the last minute where the system tells it.
std::optional<double> load_average() {
#if !defined(_WIN32)
    double load[1] = {};
    if (getloadavg(load, 1) == 1) {
        return load[0];
    }
#endif
    return std::nullopt;
}

/// The most memory the process has held so far, in MB; nothing where it cannot be asked.
std::optional<double> peak_memory_mb() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS counters{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof counters) == 0) {
        return std::nullopt;
    }
    return static_cast<double>(counters.PeakWorkingSetSize) / (1024.0 * 1024.0);
#else
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        return std::nullopt;
    }
#if defined(__APPLE__)
    return static_cast<double>(usage.ru_maxrss) / (1024.0 * 1024.0);  // bytes
#else
    return static_cast<double>(usage.ru_maxrss) / 1024.0;  // KB
#endif
#endif
}

/// A tick at speed 8 has 50 ms / 8 of real time.
constexpr double kBudgetUs = 6250.0;

/// Tick times of one report period in microseconds.
struct Period {
    std::vector<double> ticks;

    [[nodiscard]] double mean() const {
        double sum = 0.0;
        for (const double t : ticks) {
            sum += t;
        }
        return ticks.empty() ? 0.0 : sum / static_cast<double>(ticks.size());
    }
    /// The value below which the share `q` of the ticks lies (sorts the ticks).
    [[nodiscard]] double quantile(double q) {
        if (ticks.empty()) {
            return 0.0;
        }
        std::sort(ticks.begin(), ticks.end());
        const auto i = static_cast<std::size_t>(q * static_cast<double>(ticks.size()));
        return ticks[std::min(i, ticks.size() - 1)];
    }
};

void print_world_line(const sim::World& world, const sim::Simulation& simulation) {
    std::uint64_t inhabitants = 0;
    for (const sim::City& city : world.cities()) {
        for (const std::uint32_t n : city.inhabitants) {
            inhabitants += n;
        }
    }
    std::printf(" %7zu %8llu %6zu %5zu %8zu %7zu\n", world.houses().size(),
                static_cast<unsigned long long>(inhabitants), world.productions().size(), world.ships().size(),
                world.soldiers().size(), simulation.logistics().walkers().size());
}

/// Per player: cities, inhabitants, gold, units and castles (--per-player).
void print_players(const sim::World& world, const assets::BuildingTable& buildings) {
    static const bool trace_food = annokit::core::environment_variable("O1602_AI_LOG").has_value();
    const std::vector<std::int32_t> costs = sim::running_costs(world, buildings);
    for (std::size_t i = 0; i < world.players().size(); ++i) {
        const sim::Player& p = world.players()[i];
        if (p.role != sim::PlayerRole::Computer && p.role != sim::PlayerRole::Human) {
            continue;
        }
        std::size_t cities = 0;
        std::uint64_t inhabitants = 0;
        std::int64_t taxes = 0;
        std::int64_t running = 0;
        std::vector<std::uint64_t> classes;
        std::vector<std::uint64_t> content;  // satisfaction weighted by inhabitants
        std::vector<std::uint64_t> rates;    // tax rate weighted by inhabitants
        for (std::size_t k = 0; k < world.cities().size(); ++k) {
            const sim::City& c = world.cities()[k];
            if (c.owner != i) {
                continue;
            }
            ++cities;
            if (trace_food) {
                // Last closed minute, in 1/32 t. An order in the AI log does not imply a delivery.
                const auto food = buildings.food_ware();
                const auto totals = c.ledger.totals(food, 1);
                using enum sim::GoodsFlow;
                std::fprintf(stderr, "food %llu %zu %u/%u stock %u asked %llu ate %llu in %llu out %llu upkeep %d\n",
                             static_cast<unsigned long long>(world.time_ms() / 60000), i, c.island, c.index,
                             c.stock(food), static_cast<unsigned long long>(totals.of(Demand)),
                             static_cast<unsigned long long>(totals.of(Residents)),
                             static_cast<unsigned long long>(totals.of(ShippedIn)),
                             static_cast<unsigned long long>(totals.of(ShippedOut)), k < costs.size() ? costs[k] : 0);
            }
            taxes += sim::tax_income(c, buildings);
            running += k < costs.size() ? costs[k] : 0;
            classes.resize(std::max(classes.size(), c.inhabitants.size()));
            content.resize(classes.size());
            rates.resize(classes.size());
            for (std::size_t r = 0; r < c.inhabitants.size(); ++r) {
                inhabitants += c.inhabitants[r];
                classes[r] += c.inhabitants[r];
                content[r] += std::uint64_t{c.inhabitants[r]} * (r < c.satisfaction.size() ? c.satisfaction[r] : 0U);
                rates[r] += std::uint64_t{c.inhabitants[r]} * (r < c.tax_rate.size() ? c.tax_rate[r] : 128U);
            }
        }
        std::size_t soldiers = 0;
        for (const sim::Soldier& u : world.soldiers()) {
            soldiers += u.owner == i ? 1U : 0U;
        }
        std::size_t castles = 0;
        for (const sim::CostBuilding& b : world.cost_buildings()) {
            castles += b.kind == sim::CostBuilding::Kind::Castle && b.island < world.islands().size() &&
                               world.islands()[b.island].map.top(b.x, b.y).owner == i
                           ? 1U
                           : 0U;
        }
        std::printf("         player %zu: %zu cities, %llu inhabitants, %d gold, %zu units, %zu castles\n", i, cities,
                    static_cast<unsigned long long>(inhabitants), p.money, soldiers, castles);
        std::printf("           taxes %lld/min, running costs %lld/min, sales %lld/min, purchases %lld/min; classes",
                    static_cast<long long>(taxes), static_cast<long long>(running),
                    static_cast<long long>(p.sales / 480), static_cast<long long>(p.purchases / 480));
        for (std::size_t r = 0; r < classes.size(); ++r) {
            if (classes[r] != 0) {
                std::printf(" %zu:%llu (content %llu, tax %llu)", r, static_cast<unsigned long long>(classes[r]),
                            static_cast<unsigned long long>(content[r] / classes[r]),
                            static_cast<unsigned long long>(rates[r] / classes[r]));
            }
        }
        std::printf("\n");
    }
}

/// One tagged section (or SIMU part) of a savegame's sections: tag, version, flags, size, payload.
struct Piece {
    std::string tag;
    std::span<const std::uint8_t> body;
};

std::vector<Piece> split_pieces(std::span<const std::uint8_t> bytes) {
    std::vector<Piece> pieces;
    std::size_t at = 0;
    while (at + 12 <= bytes.size()) {
        std::string tag(reinterpret_cast<const char*>(bytes.data() + at), 4);
        const std::uint32_t size =
            static_cast<std::uint32_t>(bytes[at + 8]) | static_cast<std::uint32_t>(bytes[at + 9]) << 8 |
            static_cast<std::uint32_t>(bytes[at + 10]) << 16 | static_cast<std::uint32_t>(bytes[at + 11]) << 24;
        if (at + 12 + size > bytes.size()) {
            break;
        }
        pieces.push_back(Piece{std::move(tag), bytes.subspan(at + 12, size)});
        at += 12 + size;
    }
    return pieces;
}

/// The sections of both games, SIMU split into its parts: the names of those that differ, with
/// their sizes and the first byte that differs.
std::vector<std::string> differing_pieces(std::span<const std::uint8_t> a, std::span<const std::uint8_t> b) {
    const auto expand = [](std::span<const std::uint8_t> bytes) {
        std::vector<Piece> out;
        for (Piece& p : split_pieces(bytes)) {
            if (p.tag == "SIMU" && p.body.size() > 2) {
                for (Piece& part : split_pieces(p.body.subspan(2))) {
                    out.push_back(Piece{"SIMU/" + part.tag, part.body});
                }
            } else {
                out.push_back(std::move(p));
            }
        }
        return out;
    };
    const std::vector<Piece> pa = expand(a);
    const std::vector<Piece> pb = expand(b);
    std::vector<std::string> lines;
    for (const Piece& x : pa) {
        const auto y = std::find_if(pb.begin(), pb.end(), [&](const Piece& p) { return p.tag == x.tag; });
        if (y == pb.end()) {
            lines.push_back(x.tag + " only in the game that ran on");
            continue;
        }
        if (std::equal(x.body.begin(), x.body.end(), y->body.begin(), y->body.end())) {
            continue;
        }
        const auto [ix, iy] = std::mismatch(x.body.begin(), x.body.end(), y->body.begin(), y->body.end());
        lines.push_back(x.tag + ": " + std::to_string(x.body.size()) + " vs " + std::to_string(y->body.size()) +
                        " bytes, first difference at byte " + std::to_string(ix - x.body.begin()));
    }
    for (const Piece& y : pb) {
        if (std::none_of(pa.begin(), pa.end(), [&](const Piece& p) { return p.tag == y.tag; })) {
            lines.push_back(y.tag + " only in the loaded game");
        }
    }
    return lines;
}

void drain_events(sim::Simulation& s) {
    (void)s.take_production_events();
    (void)s.take_construction_events();
    (void)s.take_military_events();
    (void)s.take_city_events();
    (void)s.take_ship_events();
    (void)s.take_diplomacy_notices();
    (void)s.take_command_results();
}

/// --out-stages: after a minute in which a city of a human or computer player first has houses of
/// a class higher than any before, the game as a savegame `m<minute>.o1602` in `dir`, and a line for
/// each such city. The stages are the classes of the table; writing the save leaves the game as it is.
int save_stages(const sim::World& world, const assets::BuildingTable& buildings, const sim::Simulation& simulation,
                const fs::path& dir, std::size_t minute,
                std::map<std::pair<std::uint16_t, std::uint8_t>, int>& stages) {
    bool any = false;
    for (const sim::House& h : world.houses()) {
        const sim::City* city = world.city(h.island, h.city);
        const sim::Player* owner = city != nullptr ? world.player(city->owner) : nullptr;
        if (owner == nullptr || (owner->role != sim::PlayerRole::Human && owner->role != sim::PlayerRole::Computer)) {
            continue;
        }
        const auto [it, added] = stages.try_emplace({h.island, h.city}, -1);
        if (static_cast<int>(h.resident_class) > it->second) {
            it->second = h.resident_class;
            any = true;
            std::printf("stage: minute %zu player %u island %u city %u class %u\n", minute,
                        static_cast<unsigned>(city->owner), static_cast<unsigned>(h.island),
                        static_cast<unsigned>(h.city), static_cast<unsigned>(h.resident_class));
        }
    }
    if (!any) {
        return 0;
    }
    auto save = sim::write_game(world, buildings, &simulation);
    if (!save) {
        return fail(save.error());
    }
    const fs::path file = dir / ("m" + std::to_string(minute) + ".o1602");
    if (auto status = annokit::core::write_file(file, *save); !status) {
        return fail(status.error());
    }
    return 0;
}

/// --reload-at: saves the running game, loads it into a second game and runs both side by side,
/// tick by tick. A game loaded from a savegame has to go on exactly as the one that was never
/// saved; the first tick at which their states differ, and which sections differ, show what the
/// savegame loses. Returns the exit code: 0 if they stayed the same, 1 if not.
int reload_check(sim::World& world, sim::Simulation& simulation, const assets::BuildingTable& buildings,
                 const assets::FigureTable& figures, std::size_t minutes, std::size_t every) {
    auto bytes = sim::write_game(world, buildings, &simulation);
    if (!bytes) {
        return fail(bytes.error());
    }
    std::vector<std::string> warnings;
    auto loaded = sim::read_game(*bytes, buildings, &warnings, &figures);
    if (!loaded) {
        return fail(loaded.error());
    }
    for (const auto& text : warnings) {
        std::fprintf(stderr, "warning (reload): %s\n", text.c_str());
    }
    sim::World twin = std::move(loaded).value();
    sim::Simulation twin_simulation(twin, buildings, figures);
    if (twin_simulation.state_damaged()) {
        std::printf("reload: the state of the running game could not be read back\n");
    }
    const std::uint64_t ticks_per_minute = 60'000 / sim::Simulation::kTickMs;
    const std::uint64_t ticks = minutes * ticks_per_minute;
    std::set<std::string> reported;
    std::optional<std::uint64_t> first;
    const auto compare = [&](std::uint64_t tick) {
        if (simulation.state_hash() == twin_simulation.state_hash()) {
            return;
        }
        if (!first) {
            first = tick;
        } else if (tick % every != 0) {
            return;
        }
        auto a = sim::encode_game(world, buildings, &simulation);
        auto b = sim::encode_game(twin, buildings, &twin_simulation);
        if (!a || !b) {
            return;
        }
        for (const std::string& line : differing_pieces(*a, *b)) {
            const std::string tag = line.substr(0, line.find(':'));
            if (reported.insert(tag).second) {
                std::printf("reload: tick %llu (%.2f s after loading): %s\n", static_cast<unsigned long long>(tick),
                            static_cast<double>(tick * sim::Simulation::kTickMs) / 1000.0, line.c_str());
            }
        }
        std::fflush(stdout);
    };
    std::printf("reload: saved at %llu ms of game time, %zu bytes; running both for %zu minutes\n",
                static_cast<unsigned long long>(world.time_ms()), bytes->size(), minutes);
    compare(0);
    for (std::uint64_t tick = 1; tick <= ticks; ++tick) {
        simulation.tick();
        twin_simulation.tick();
        drain_events(simulation);
        drain_events(twin_simulation);
        compare(tick);
        if (tick % ticks_per_minute == 0) {
            std::printf("reload: minute %llu, gold %s", static_cast<unsigned long long>(tick / ticks_per_minute),
                        first ? "(states differ):" : "and state the same");
            for (std::size_t p = 0; p < world.players().size(); ++p) {
                if (world.players()[p].money != twin.players()[p].money) {
                    std::printf(" P%zu %d/%d", p, world.players()[p].money, twin.players()[p].money);
                }
            }
            std::printf("\n");
        }
    }
    if (!first) {
        std::printf("reload: both games stayed the same for %zu minutes\n", minutes);
        return 0;
    }
    return 1;
}

}  // namespace

int cmd_bench(const Args& args) {
    if (args.positional.size() > 1) {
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
    auto figures = assets::FigureTable::load(*game);
    if (!figures) {
        return fail(figures.error());
    }
    // The rules of the packages of a mods folder, as a new game of the game takes them.
    std::vector<assets::ModPackage> packages;
    std::optional<app::ModRules> rules;
    if (const auto it = args.options.find("--mods"); it != args.options.end()) {
        const fs::path mods(std::string(it->second));
        std::error_code ec;
        if (!fs::is_directory(mods, ec)) {
            return fail(annokit::core::make_error(annokit::core::ErrorCode::NotFound,
                                                  std::string(it->second) + ": no folder of packages"));
        }
        std::vector<std::string> problems;
        packages = assets::load_mod_packages(mods, problems);
        rules = app::load_mod_rules(packages, *buildings, *figures, problems);
        for (const std::string& p : problems) {
            std::fprintf(stderr, "mod problem: %s\n", p.c_str());
        }
        std::printf("%zu packages from %s, %zu problems\n", packages.size(), std::string(it->second).c_str(),
                    problems.size());
    }
    // The tables with the packages' buildings and figures, before a game's values change them.
    const assets::BuildingTable original_buildings = *buildings;
    const assets::FigureTable original_figures = *figures;
    std::vector<std::string> warnings;
    const auto use_rules = [&](annokit::core::Result<sim::World> world) {
        if (world && rules) {
            world->set_factions(rules->factions);
            world->replace_factions(rules->faction_replacements);
            world->set_balance(rules->balance);
            world->set_packages(assets::content_of(packages));
            world->set_own_buildings(rules->own);
            world->set_own_figures(rules->own_figures);
            world->set_goods(rules->goods);
            world->set_resident_classes(rules->classes);
            world->set_infra_levels(rules->levels);
        }
        return world;
    };
    const auto make_world = [&]() -> annokit::core::Result<sim::World> {
        if (!args.positional.empty()) {
            auto bytes = annokit::core::read_file(fs::path(args.positional[0]));
            if (!bytes) {
                return bytes.error();
            }
            if (sim::is_open1602_save(*bytes)) {
                return sim::read_game(*bytes, *buildings, &warnings, &*figures);
            }
            auto file = assets::ChunkFile::from_bytes(*bytes);
            if (!file) {
                return file.error();
            }
            return use_rules(sim::load_world(*file, *buildings, *game, &warnings));
        }
        auto texts = assets::TextTable::load(*game);
        if (!texts) {
            return texts.error();
        }
        sim::NewGameOptions options;
        options.name = "Bench";
        options.difficulty = static_cast<std::uint8_t>(std::min<std::size_t>(args.number("--level").value_or(1), 3));
        options.world.seed = args.number("--seed").value_or(1);
        options.world.guarantee_resources = true;
        // Without --world as large as a multiplayer game of that many players makes it.
        sim::WorldSettings settings = sim::settings_for_players(static_cast<std::uint8_t>(
            std::clamp<std::size_t>(args.number("--players").value_or(8), 1, sim::kMaxPlayers)));
        if (const auto size = args.pair("--world", 'x')) {
            settings.width = static_cast<std::uint32_t>(std::max(0, size->first));
            settings.height = static_cast<std::uint32_t>(std::max(0, size->second));
        }
        options.custom = settings;
        if (rules) {
            options.world.climates = rules->balance.climates;
        }
        return use_rules(sim::start_new_game(*game, *buildings, *texts, options, &warnings));
    };
    auto world = make_world();
    if (!world) {
        return fail(world.error());
    }
    for (const auto& text : warnings) {
        std::fprintf(stderr, "warning: %s\n", text.c_str());
    }

    const std::size_t minutes = std::max<std::size_t>(args.number("--minutes").value_or(600), 1);
    const std::size_t period_minutes = std::clamp<std::size_t>(args.number("--period").value_or(60), 1, minutes);
    const std::size_t repeats = std::clamp<std::size_t>(args.number("--repeat").value_or(1), 1, 100);
    const bool wall = args.flag("--wall") || !thread_cpu_us();
    const std::uint64_t ticks_per_minute = 60'000 / sim::Simulation::kTickMs;
    const std::size_t tick_count = minutes * ticks_per_minute;
    // The run is deterministic, so every repeat runs the same ticks: the fastest time of each tick
    // is what the code needs, the rest is the machine (BT-4).
    std::vector<double> best(tick_count, 0.0);
    const std::vector<std::string_view> steps = sim::Simulation::tick_step_names();
    std::vector<std::uint64_t> step_ns(steps.size(), 0);
    std::vector<std::uint64_t> step_total_ns(steps.size(), 0);
    std::vector<std::uint64_t> step_max_ns(steps.size(), 0);
    const auto now_us = [&]() { return wall ? ms_since(Clock::time_point{}) * 1000.0 : *thread_cpu_us(); };

    // --reload-at M: at the end of minute M (0: before the first tick), the game is saved, loaded
    // into a second one, and both run on side by side for --reload-minutes (default 10).
    const std::optional<std::size_t> reload_at = args.number("--reload-at");
    const std::size_t reload_minutes = std::max<std::size_t>(args.number("--reload-minutes").value_or(10), 1);
    const std::size_t reload_every = std::max<std::size_t>(args.number("--reload-every").value_or(20), 1);

    // --army N: N land units for every settler player, sent about in groups (F17).
    const std::size_t army_size = args.number("--army").value_or(0);
    std::optional<ArmyBench> army;

    std::optional<sim::Simulation> simulation;
    for (std::size_t run = 0; run < repeats; ++run) {
        const bool last = run + 1 == repeats;
        simulation.reset();
        if (run > 0) {
            auto again = make_world();
            if (!again) {
                return fail(again.error());
            }
            world = std::move(again);
        }
        // A new world runs Open1602's rules; --computer-cities original keeps the computers to the
        // original's four cities, to compare.
        // --ai classic plays the original's computers, to compare. --reveal and --reveal-resources
        // show towns and every island's resources from the start, as the game's settings do.
        const auto cities = args.options.find("--computer-cities");
        const auto ai = args.options.find("--ai");
        const auto reveal = args.options.find("--reveal");
        const bool reveal_resources = args.flag("--reveal-resources");
        // --victory-islands N, --victory-eliminate 0|1, --victory-computers 0|1, --victory-all 0|1: a new
        // world's victory conditions of an endless game (the islands share, all opponents), to measure the computers
        // against them.
        const auto victory_islands = args.number("--victory-islands");
        const auto victory_computers = args.number("--victory-computers");
        const auto victory_all = args.number("--victory-all");
        const auto victory_eliminate = args.number("--victory-eliminate");
        if (!world->saved_rules()) {
            sim::Rules r;
            if (cities != args.options.end()) {
                r.computer_cities =
                    cities->second == "original" ? sim::ComputerCities::Original : sim::ComputerCities::Scaled;
            }
            if (ai != args.options.end()) {
                r.bugs.classic_ai = ai->second == "classic";
            }
            if (reveal != args.options.end()) {
                r.reveal = reveal->second == "none"  ? sim::Reveal::None
                           : reveal->second == "all" ? sim::Reveal::All
                                                     : sim::Reveal::Original;
            }
            r.reveal_resources = reveal_resources;
            if (victory_islands) {
                r.victory.islands_percent = static_cast<std::uint8_t>(std::min<std::size_t>(*victory_islands, 100));
            }
            if (victory_eliminate) {
                r.victory.eliminate = *victory_eliminate != 0;
            }
            if (victory_computers) {
                r.victory.computers = *victory_computers != 0;
            }
            if (victory_all) {
                r.victory.all = *victory_all != 0;
            }
            // --more-kontors: a city may have further Kontors (off by default, as in the game).
            r.more_kontors = args.flag("--more-kontors");
            r = r.started();
            // --industrialists 0|1: a fresh game's pool without or with the industrialist, so one build
            // measures the legacy pool against the new one (default: as started(), on for improved).
            if (const auto industrialists = args.number("--industrialists")) {
                r.industrialists = *industrialists != 0 && !r.bugs.classic_ai;
            }
            // The rule's values under the mods', as in the game (MapViewer::make_state).
            sim::Balance balance = world->balance();
            sim::add_building_values(balance, sim::rule_building_values(r));
            sim::add_figure_values(balance, sim::rule_figure_values(r));
            world->set_balance(balance);
            world->set_saved_rules(r);
        }
        // The game's values, classes and levels in the tables, as the game sets them when it starts.
        sim::apply_building_values(*buildings, original_buildings, world->balance());
        sim::apply_resident_classes(*buildings, original_buildings, world->resident_classes());
        sim::apply_infra_levels(*buildings, original_buildings, world->infra_levels());
        sim::apply_figure_values(*figures, original_figures, world->balance());
        // --teams 1,1,2,2: the fixed teams of the settler players in the order of their slots.
        if (const auto teams = args.options.find("--teams"); teams != args.options.end()) {
            std::istringstream list{std::string(teams->second)};
            std::string team;
            for (std::size_t i = 0; i < world->players().size(); ++i) {
                sim::Player* p = world->player(static_cast<sim::PlayerId>(i));
                if (p != nullptr && p->role != sim::PlayerRole::Neutral && std::getline(list, team, ',')) {
                    p->team = static_cast<std::uint8_t>(std::clamp(std::atoi(team.c_str()), 0, 255));
                }
            }
        }
        simulation.emplace(*world, *buildings, *figures);
        // Resume before even --reload-at 0, without advancing the simulation by a tick.
        if (simulation->paused()) {
            if (!simulation->execute(sim::GameSpeedOrder{sim::kNoPlayer, sim::GameSpeedOrder::Op::Resume}).accepted) {
                return fail(
                    annokit::core::make_error(annokit::core::ErrorCode::Unsupported, "cannot resume paused savegame"));
            }
            if (run == 0) {
                std::printf("bench: resumed paused savegame\n");
            }
        }
        // A measurement's phase (tools/measure): the computers' first steps a few steps later.
        if (const auto phase = args.number("--ai-phase")) {
            simulation->computers().delay_first_step(static_cast<std::uint32_t>(*phase));
        }
        // A measurement's counterfactual (P2.9): no raw-material colonies.
        if (args.flag("--ai-no-raw-colonies")) {
            simulation->computers().forbid_raw_colonies(true);
        }
        std::size_t handed_over = 0;
        for (sim::PlayerId p = sim::first_human_player(*world); p != sim::kNoPlayer;
             p = sim::first_human_player(*world)) {
            if (!simulation->execute(sim::PlayerControl{p, true}).accepted) {
                return fail(
                    annokit::core::make_error(annokit::core::ErrorCode::Unsupported,
                                              "player " + std::to_string(p) + " cannot be handed to the computer"));
            }
            ++handed_over;
        }
        // --human-seat P: seat P is a person's who gives no commands (a "frozen human"), so that the
        // computers' rules about humans are measured against a city, an army and ships of a human.
        std::optional<sim::PlayerId> frozen;
        if (const auto seat = args.number("--human-seat")) {
            const auto p = static_cast<sim::PlayerId>(*seat);
            const sim::Player* pl = world->player(p);
            if (*seat >= world->players().size() || pl == nullptr ||
                world->behaviour(*pl) != sim::FactionBehaviour::Settlers ||
                !simulation->execute(sim::PlayerControl{p, false}).accepted) {
                return fail(annokit::core::make_error(annokit::core::ErrorCode::Unsupported,
                                                      "player " + std::to_string(*seat) + " cannot take a human seat"));
            }
            frozen = p;
        }
        army.reset();
        if (army_size > 0) {
            army.emplace();
            const std::size_t placed =
                army->place(*simulation, *world, *figures, army_size, args.number("--seed").value_or(1));
            if (run == 0) {
                std::printf("army: %zu units placed, %zu soldiers in the world\n", placed, world->soldiers().size());
            }
        }
        if (reload_at == std::size_t{0}) {
            return reload_check(*world, *simulation, *buildings, *figures, reload_minutes, reload_every);
        }
        if (run == 0) {
            std::printf(
                "world %ux%u, %zu islands, %zu players, all played by the computer (%zu human ones handed "
                "over); %zu game minutes",
                world->width(), world->height(), world->islands().size(), world->players().size(), handed_over,
                minutes);
            if (repeats > 1) {
                std::printf(", fastest of %zu runs per tick", repeats);
            }
            if (frozen) {
                std::printf(", player %u a human who gives no commands", unsigned{*frozen});
            }
            std::printf(
                "\n(%s in microseconds per tick of %u ms game time; 20 ticks per second at speed 1, %u at "
                "speed %u)\n",
                wall ? "wall-clock times" : "CPU times of the game thread", sim::Simulation::kTickMs,
                20 * simulation->rules().max_game_speed, simulation->rules().max_game_speed);
            std::printf("minute    mean    p50     p99     max  houses  inhabit.  prods ships soldiers walkers\n");
        }
        Period period;
        period.ticks.reserve(period_minutes * ticks_per_minute);
        std::size_t tick = 0;
        std::vector<bool> reported_wins(world->players().size(), false);
        // --out-stages: the highest class with houses each city has reached so far, by island and city.
        std::map<std::pair<std::uint16_t, std::uint8_t>, int> stages;
        for (std::size_t minute = 1; minute <= minutes; ++minute) {
            for (std::uint64_t t = 0; t < ticks_per_minute; ++t, ++tick) {
                std::fill(step_ns.begin(), step_ns.end(), 0);
                if (army) {
                    army->order(*simulation, *world, tick);
                    army->before_tick(*world);
                }
                const double start = now_us();
                simulation->tick_timed(step_ns);
                const double us = now_us() - start;
                if (army) {
                    army->after_tick(*world, *simulation);
                }
                // What the interface would take; left lying, the buffers only grow to their bound.
                drain_events(*simulation);
                best[tick] = run == 0 ? us : std::min(best[tick], us);
                if (last) {
                    period.ticks.push_back(best[tick]);
                    for (std::size_t i = 0; i < steps.size(); ++i) {
                        step_total_ns[i] += step_ns[i];
                        step_max_ns[i] = std::max(step_max_ns[i], step_ns[i]);
                    }
                }
            }
            // Each player's win, once, with its minute (victory conditions or a mission).
            for (std::size_t i = 0; last && i < world->players().size(); ++i) {
                if (world->players()[i].won && !reported_wins[i]) {
                    reported_wins[i] = true;
                    std::printf("won: player %zu at minute %zu\n", i, minute);
                }
            }
            if (const auto dir = args.options.find("--out-stages"); last && dir != args.options.end()) {
                if (const int status =
                        save_stages(*world, *buildings, *simulation, fs::path(dir->second), minute, stages);
                    status != 0) {
                    return status;
                }
            }
            if (last && reload_at && minute == *reload_at) {
                return reload_check(*world, *simulation, *buildings, *figures, reload_minutes, reload_every);
            }
            if (last && (minute % period_minutes == 0 || minute == minutes)) {
                const double mean = period.mean();
                const double max = *std::max_element(period.ticks.begin(), period.ticks.end());
                const double p50 = period.quantile(0.5);
                const double p99 = period.quantile(0.99);
                std::printf("%6zu %7.1f %6.0f %7.0f %7.0f", minute, mean, p50, p99, max);
                print_world_line(*world, *simulation);
                if (args.flag("--per-player")) {
                    print_players(*world, *buildings);
                }
                std::fflush(stdout);
                period.ticks.clear();
            }
        }
    }

    double total_us = 0.0;
    double max_us = 0.0;
    std::size_t over_budget = 0;
    for (const double us : best) {
        total_us += us;
        max_us = std::max(max_us, us);
        over_budget += us > kBudgetUs ? 1U : 0U;
    }
    const double ticks = static_cast<double>(tick_count);
    std::printf("\nall ticks: mean %.1f us, max %.0f us; at speed %u one core is %.1f%% busy with the game\n",
                total_us / ticks, max_us, simulation->rules().max_game_speed,
                total_us / ticks * 20.0 * simulation->rules().max_game_speed / 10'000.0);
    std::printf("ticks over %.2f ms (the budget at speed 8): %zu (%.3f%%)\n", kBudgetUs / 1000.0, over_budget,
                100.0 * static_cast<double>(over_budget) / ticks);
    if (const auto load = load_average()) {
        std::printf("load average %.2f%s\n", *load,
                    wall ? " (wall-clock times count the time other programs had the core)" : "");
    }
    std::printf("step (%s)    share    mean      max\n", repeats > 1 ? "last run, wall clock" : "wall clock");
    std::uint64_t all_ns = 0;
    for (const std::uint64_t n : step_total_ns) {
        all_ns += n;
    }
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const double step_us = static_cast<double>(step_total_ns[i]) / 1000.0;
        std::printf("%-13.*s %5.1f%% %7.1f %8.0f\n", static_cast<int>(steps[i].size()), steps[i].data(),
                    all_ns > 0 ? 100.0 * static_cast<double>(step_total_ns[i]) / static_cast<double>(all_ns) : 0.0,
                    step_us / ticks, static_cast<double>(step_max_ns[i]) / 1000.0);
    }

    if (army) {
        army->print();
    }

    // The savegame first, so that --out holds the game at the end of its last minute: a run loaded
    // from it lines up minute by minute with one that ran on. Then the multiplayer fingerprint
    // (net::Session, every hash_interval frames): the first one hashes every block of tiles; the
    // next one, 100 ticks (5 s of game time) later as in a session, only the blocks that changed in
    // between (TB-26).
    auto start = Clock::now();
    auto save = sim::write_game(*world, *buildings, &*simulation);
    const double save_ms = ms_since(start);
    if (!save) {
        return fail(save.error());
    }
    start = Clock::now();
    const auto first_hash = simulation->state_hash();
    const double first_hash_ms = ms_since(start);
    for (int t = 0; t < 100; ++t) {
        simulation->tick();
    }
    start = Clock::now();
    const auto hash = simulation->state_hash();
    const double hash_ms = ms_since(start);
    std::printf("state hash %016llx in %.1f ms, the first %.1f ms%s; savegame %zu bytes in %.1f ms\n",
                static_cast<unsigned long long>(hash), hash_ms, first_hash_ms,
                hash != 0 && first_hash != 0 ? "" : " (failed)", save->size(), save_ms);
    if (const auto memory = peak_memory_mb()) {
        std::printf("peak memory %.0f MB\n", *memory);
    }
    if (const auto it = args.options.find("--out"); it != args.options.end()) {
        if (auto status = annokit::core::write_file(fs::path(it->second), *save); !status) {
            return fail(status.error());
        }
        std::printf("-> %s\n", std::string(it->second).c_str());
    }
    return 0;
}

}  // namespace o1602::tool
