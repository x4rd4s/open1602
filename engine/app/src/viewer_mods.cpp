// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer: the mods: which are on, what they add to the tables and to a game.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

#include "endless_setup.hpp"
#include "map_viewer.hpp"
#include "mod_rules.hpp"
#include "viewer_parts.hpp"

#include "annokit/core/file.hpp"

#include "o1602/assets/data_fixes.hpp"
#include "o1602/assets/game_content.hpp"
#include "o1602/assets/package_graphics.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/sim/package_islands.hpp"
#include "o1602/sim/package_landscapes.hpp"
#include "o1602/ui/build_menu.hpp"
#include "o1602/ui/localization.hpp"
#include "o1602/ui/package_icons.hpp"

namespace o1602::app {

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

}  // namespace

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

std::vector<sim::PackageIsland> logged_islands(std::span<const assets::ModPackage> packages) {
    std::vector<std::string> problems;
    std::vector<sim::PackageIsland> islands = sim::load_package_islands(packages, problems);
    log_mod_problems(problems);
    return islands;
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

}  // namespace o1602::app
