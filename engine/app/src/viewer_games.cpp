// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer: starts, saves, loads and leaves games.
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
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

#include "endless_setup.hpp"
#include "local_time.hpp"
#include "map_viewer.hpp"
#include "mod_rules.hpp"
#include "viewer_parts.hpp"

#include "annokit/core/file.hpp"

#include "o1602/assets/chunk_file.hpp"
#include "o1602/assets/data_fixes.hpp"
#include "o1602/assets/game_content.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/editor/players.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/sim/match.hpp"
#include "o1602/sim/new_game.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

/// To GameActivity.java: the dialogs to export and import savegames.
[[maybe_unused]] constexpr Uint32 kSavegamesMessage = 0x8001;

/// Writes a packed savegame; a failed write (a full disk) never leaves half a file in place of
/// the last good one. Touches nothing but the file: any thread may call it.
annokit::core::Status write_save_file(const std::filesystem::path& target, std::span<const std::uint8_t> bytes) {
    if (target.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(target.parent_path(), ec);
    }
    return annokit::core::write_file_atomic(target, bytes);
}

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

/// The match of a new game alone (EndlessSetup::match) and the banners chosen for its seats.
void give_match(sim::World& world, const EndlessSetup& setup, const assets::BuildingTable& buildings) {
    if (!setup.match.on) {
        return;
    }
    const sim::PlayerId human = sim::first_human_player(world);
    (void)editor::test_as(world, human);  // a map for several people: the computer plays the others
    if (const std::vector<sim::PlayerId> seats = sim::match_seats(world); seats.size() == setup.match_banners.size()) {
        for (std::size_t k = 0; k < seats.size(); ++k) {
            if (sim::Player* p = world.player(seats[k])) {
                p->banner = setup.match_banners[k];
            }
        }
    }
    sim::apply_match(world, setup.match, buildings.infra_levels());
}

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

bool is_ready(const std::future<annokit::core::Status>& job) {
    return job.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

annokit::core::Status result_of(std::future<annokit::core::Status>& job) {
    try {
        return job.get();
    } catch (const std::exception& e) {
        return annokit::core::make_error(annokit::core::ErrorCode::PlatformError,
                                         std::string("the file could not be written: ") + e.what());
    }
}

void MapViewer::warn_if_state_damaged() const {
    if (m_state->simulation.state_damaged()) {
        std::fprintf(stderr,
                     "warning: the savegame's running state could not be read; the game continues "
                     "from the world alone (computer players, walkers and clocks start anew)\n");
    }
}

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

void MapViewer::keep_for_background() {
    finish_save();
    const bool playing = m_hud && !m_editor && !m_hud->menu_active() && !m_pending_load &&
                         !(m_session && (m_session->ended() || m_session->waiting()));
    if (!playing || (m_test_play && m_test_play->running) || m_app_settings.display.autosave_minutes == 0) {
        return;  // as autosave_if_due()
    }
    if (keep_last_game()) {
        std::fprintf(stderr, "autosave: kept as %s, the program goes into the background\n", kLastGameName.data());
    }
}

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

bool MapViewer::quick_quit() const {
    return !(m_test_play && m_test_play->running) && (m_session == nullptr || !m_options.confirm);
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
    slots_changed();
}

void MapViewer::slots_changed() {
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

void MapViewer::transfer_saves() {
    if (!handheld() || !m_hud) {
        return;
    }
    if (m_hud->take_savegames_request()) {
#ifdef SDL_PLATFORM_ANDROID
        (void)SDL_SendAndroidMessage(kSavegamesMessage, 0);
#endif
    }
    const std::uint64_t now = SDL_GetTicks();
    if (now - m_incoming_checked < 500 || m_hud->asking() || m_save_job) {
        return;
    }
    m_incoming_checked = now;
    const std::filesystem::path incoming = data_folder() / "incoming";
    std::error_code ec;
    if (!std::filesystem::is_directory(incoming, ec)) {
        return;
    }
    const ImportedSaves result = import_saves(m_slots, save_folder(), incoming);
    std::filesystem::remove_all(incoming, ec);
    if (result.added != 0) {
        read_slot_meta(m_slots, save_folder());
        slots_changed();
    }
    std::string text = ui::tr("saves.imported", {std::to_string(result.added)});
    if (result.known != 0) {
        text += "\n" + ui::tr("saves.known", {std::to_string(result.known)});
    }
    if (result.refused != 0) {
        text += "\n" + ui::tr("saves.refused", {std::to_string(result.refused)});
    }
    m_hud->ask_choice(text, {Hud::ChoiceOption{ui::tr("display.close"), std::nullopt}});
}

void MapViewer::spare_battery() {
    if (!handheld()) {
        return;
    }
    const BatterySaver saver = m_app_settings.display.battery_saver;
    if (const std::uint64_t now = SDL_GetTicks();
        saver == BatterySaver::Low && (m_battery_checked == 0 || now - m_battery_checked >= 10'000)) {
        m_battery_checked = std::max<std::uint64_t>(now, 1);
        int percent = -1;
        m_battery_low = SDL_GetPowerInfo(nullptr, &percent) == SDL_POWERSTATE_ON_BATTERY && percent >= 0 &&
                        percent <= kBatteryLowPercent;
    }
    const bool spare = saver == BatterySaver::On || (saver == BatterySaver::Low && m_battery_low);
    if (const std::uint64_t wait = m_frame_pacer.wait_ns(SDL_GetTicksNS(), spare ? kBatterySaverFps : 0)) {
        SDL_DelayNS(wait);
    }
}

annokit::core::Status MapViewer::load_game(const std::filesystem::path& path, const EndlessSetup* setup,
                                           std::optional<sim::BannerId> banner, bool new_start) {
    const sim::Rules* rules = setup != nullptr ? &setup->rules : nullptr;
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
    if (new_start && setup != nullptr) {
        give_match(*world, *setup, loaded->mods ? loaded->mods->buildings : m_buildings);
    }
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

annokit::core::Status MapViewer::start_package_scenario(const std::string& id, const EndlessSetup* setup,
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
    if (setup != nullptr) {
        give_match(*world, *setup, loaded->mods ? loaded->mods->buildings : m_buildings);
    }
    // A game saved as the map: its scripts start anew, as in any new game.
    world->set_script_states({});
    for (const std::string& w : warnings) {
        std::fprintf(stderr, "warning: %s\n", w.c_str());
    }
    if (auto replaced = replace_world(std::move(loaded->world), scenario->file,
                                      setup != nullptr ? &setup->rules : nullptr, std::move(loaded->mods));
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
    if (!world || !problem.empty()) {
        return load_error(
            world ? annokit::core::make_error(annokit::core::ErrorCode::NotFound, problem) : world.error(), named,
            assets::content_of(known_packages()));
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
    o.game_id = new_game_id_now(device());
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
        (void)sim::take_banner(*world, sim::first_human_player(*world), banner);
    }
    give_match(*world, setup, *mods ? (*mods)->buildings : m_buildings);
    if (further || !setup.match_banners.empty()) {
        for (const sim::PlayerId id : sim::match_seats(*world)) {
            if (sim::Player* p = world->player(id); p != nullptr && p->role == sim::PlayerRole::Computer) {
                p->name = colour_player_name(p->banner, texts->section("PLAYCOL"));
            }
        }
    }
    name_more_players(*world);
    return replace_world(std::move(world).value(), {}, &setup.rules, std::move(mods).value());
}

SetupMap MapViewer::scenario_map(const std::filesystem::path& file) const {
    SetupMap map;
    auto loaded = read_world(file, nullptr, start_seed());
    if (!loaded) {
        std::fprintf(stderr, "no players read from %s: %s\n", annokit::core::path_to_utf8(file).c_str(),
                     loaded.error().message.c_str());
        return map;
    }
    const sim::World& world = loaded->world;
    const sim::PlayerId human = sim::first_human_player(world);
    for (const sim::PlayerId id : sim::match_seats(world)) {
        map.slots.push_back(SetupSlot{world.players()[id].banner,
                                      {},
                                      id == human,
                                      sim::can_close(world, id),
                                      false,
                                      world.players()[id].team,
                                      world.players()[id].ai_level});
    }
    map.preview = sim::preview_of(world, loaded->mods ? loaded->mods->buildings : m_buildings);
    return map;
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

}  // namespace o1602::app
