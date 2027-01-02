// SPDX-License-Identifier: GPL-3.0-or-later
//
// First interactive program: shows the world map of a scenario or savegame and lets the user
// scroll, zoom and rotate it. Becomes the in-game map view once the simulation runs.
#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "app_settings.hpp"
#include "autosave.hpp"
#include "build_tool.hpp"
#include "catchment_view.hpp"
#include "command_sink.hpp"
#include "event_presenter.hpp"
#include "frame_pacer.hpp"
#include "game_folder_dialog.hpp"
#include "game_sound.hpp"
#include "game_state.hpp"
#include "gamepad_input.hpp"
#include "hud.hpp"
#include "map_input.hpp"
#include "map_picture.hpp"
#include "mod_rules.hpp"
#include "mods_menu.hpp"
#include "multiplayer_menu.hpp"
#include "names.hpp"
#include "stock_notes.hpp"
#include "templates.hpp"
#include "touch_input.hpp"
#include "updater.hpp"
#include "video_controller.hpp"
#include "viewer_options.hpp"
#include "zoom_graphics.hpp"

#include "annokit/core/file.hpp"
#include "annokit/core/result.hpp"
#include "annokit/net/enet_transport.hpp"
#include "annokit/platform/mouse_cursor.hpp"
#include "annokit/platform/window.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/figure_looks.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/assets/game_content.hpp"
#include "o1602/assets/game_directory.hpp"
#include "o1602/assets/package_flags.hpp"
#include "o1602/assets/package_graphics.hpp"
#include "o1602/assets/package_scenarios.hpp"
#include "o1602/assets/palette.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/editor/document.hpp"
#include "o1602/editor/special_objects.hpp"
#include "o1602/editor/terrain.hpp"
#include "o1602/editor/units.hpp"
#include "o1602/net/lan.hpp"
#include "o1602/net/session.hpp"
#include "o1602/render/ambient.hpp"
#include "o1602/render/animation_clock.hpp"
#include "o1602/render/camera.hpp"
#include "o1602/render/cart_figures.hpp"
#include "o1602/render/combat_effects.hpp"
#include "o1602/render/day_light.hpp"
#include "o1602/render/graphics_preloader.hpp"
#include "o1602/render/land_figures.hpp"
#include "o1602/render/sdl_day_light.hpp"
#include "o1602/render/sdl_map_canvas.hpp"
#include "o1602/render/sdl_sprite_renderer.hpp"
#include "o1602/render/sdl_weather.hpp"
#include "o1602/render/sprite_atlas.hpp"
#include "o1602/render/sprite_hit_mask.hpp"
#include "o1602/render/walker_figures.hpp"
#include "o1602/render/world_graphics.hpp"
#include "o1602/sim/new_game.hpp"
#include "o1602/sim/save_game.hpp"
#include "o1602/sim/savegame_writer.hpp"
#include "o1602/sim/score.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/world.hpp"
#include "o1602/ui/key_bindings.hpp"
#include "o1602/ui/unit_selection.hpp"

union SDL_Event;

namespace o1602::app {

class MainMenu;

/// The running program: the window, the game and its presentation. Coordinates the parts that
/// take the input (MapInput), present the game's events (EventPresenter) and play the videos
/// (VideoController), and runs the frames.
class MapViewer : private MapInput::Host {
public:
    static annokit::core::Result<std::unique_ptr<MapViewer>> create(const assets::GameDirectory& game,
                                                                    const ViewerOptions& options);
    ~MapViewer() override;
    MapViewer(const MapViewer&) = delete;
    MapViewer& operator=(const MapViewer&) = delete;

    /// Main loop; returns the process exit code.
    int run();

    /// The user's data folder of Open1602 (settings; the savegames in "saves" below it).
    [[nodiscard]] static std::filesystem::path data_folder();
    /// A player as the editor's lists name it (Windows-1252): its own name, else its colour.
    [[nodiscard]] static std::string editor_player_label(const sim::Player& p);
    /// The owner of a city, ship or unit as the panel names it (Windows-1252): the natives, the
    /// pirates, the free trader and the neutral buildings by what they are; a dash for nobody.
    [[nodiscard]] static std::string editor_owner_label(const sim::World& world, sim::PlayerId owner);
    /// A building's or ground's name for the editor (Windows-1252): the build menu's, a house's by
    /// its inhabitants' class, else what kind of thing it is and its number.
    [[nodiscard]] static std::string editor_building_name(const assets::BuildingType& b,
                                                          const assets::BuildingTable& buildings,
                                                          const assets::TextTable* texts);
    /// The player's own scenarios (<data folder>/scenarios), listed after the game folder's;
    /// made if it is missing.
    [[nodiscard]] static std::filesystem::path own_scenario_folder();

    /// What starts the program again once run() has returned: "Restart now" after an update or a
    /// change of the installation.
    struct Restart {
        std::filesystem::path program;
        std::vector<std::string> arguments;
        /// The option of this start that is not given again: the player just chose otherwise.
        std::string_view without;
    };
    [[nodiscard]] const std::optional<Restart>& restart() const noexcept { return m_restart; }

private:
    MapViewer(assets::GameDirectory game, ModContent mods, sim::World world, assets::Palette palette,
              ViewerOptions options);

    /// Tables for the game about to start; nullptr: those of the game shown (m_mods) fit it.
    using SharedMods = std::shared_ptr<ModContent>;
    /// A game read, with the tables it was read with.
    struct LoadedGame {
        sim::World world;
        SharedMods mods;
    };
    /// Which packages' tables a savegame is read with.
    enum class GamePackages : std::uint8_t {
        Installed,  ///< those of the mods folder; those it names only where these do not fit it
        OfGame,     ///< exactly those it names, as every computer of a multiplayer game must
    };

    /// Starts loading the zoom levels in the background (window and banners must be there).
    void start_preloading();
    /// Starts loading the zoom levels for an explicit `(season, fade)` target; `hinted` marks a
    /// speculative target (e.g. lastgame.o1602 in the main menu or a savegame about to be read).
    void start_preloading_for(render::Season season, bool fade, bool hinted);
    /// Peeks the season and fade state of an Open1602 savegame from its header (without reading
    /// the whole file); nothing if seasons are off/forced or the file is not an Open1602 save.
    [[nodiscard]] std::optional<std::pair<render::Season, bool>> peek_save_season(
        const std::filesystem::path& path) const;
    /// Builds GraphicsOptions for a `(season, fade)` target (shared by preloading and fallback).
    [[nodiscard]] render::GraphicsOptions make_graphics_options(render::Season season, bool fade) const;
    /// The graphics of `zoom` on the GPU; waits for the background if it is not done yet.
    annokit::core::Status ensure_graphics(render::Zoom zoom);
    /// The menu is shown: no world is drawn.
    [[nodiscard]] bool in_menu() const noexcept { return m_hud && m_hud->menu_active(); }
    /// Every frame: uploads the zoom levels the background finished.
    void adopt_preloaded_graphics();
    annokit::core::Status install_graphics(render::Zoom zoom, render::PreparedGraphics prepared);
    /// The parts of the world's layers that do not change within a frame (graphics of the zoom
    /// level, figures, banners).
    [[nodiscard]] render::WorldLayers world_layers(const ZoomGraphics& graphics) const;
    /// The pictures of a unit as drawn (ship: hull and flag; land unit: body), with the row and
    /// depth that order them; nothing if it is not drawn.
    [[nodiscard]] std::optional<render::FigureSprites> unit_sprites(const ui::UnitRef& ref) const override;
    [[nodiscard]] const std::vector<render::CombatEffects::Wreck>& wrecks() const override { return m_combat.wrecks(); }
    /// The map tiles whose pictures cover a world pixel, the front-most first.
    void tiles_at_pixel(std::int32_t px, std::int32_t py, std::vector<render::TileHit>& out) const override;
    /// The graphics of the zoom level shown; null while they are not there.
    [[nodiscard]] const ZoomGraphics* graphics() const override;

    // What the input asks of the viewer (MapInput::Host).
    void quick_save() override;
    void quick_load() override;
    void request_screenshot() override;
    void request_map_picture() override;
    void quit() override;
    void open_game_menu() override;
    void toggle_owners() override { m_show_owners = !m_show_owners; }
    void toggle_fps() override { m_show_fps = !m_show_fps; }
    void toggle_coordinates() override { m_show_coordinates = !m_show_coordinates; }
    void toggle_unit_arms() override { m_show_unit_arms = !m_show_unit_arms; }
    /// Reads the packages' files again, for their makers: pictures, icons, sounds, music, texts,
    /// messages, the build menu and the scripts, which start anew as after loading. Not in a game of
    /// several computers, which must stay alike.
    void reload_packages() override;
    void toggle_fertility() override;
    void toggle_fullscreen() override;
    void toggle_pad_mouse() override;
    void refresh_display();  ///< the settings window, when it is open, shows what changed beside it
    void toggle_pause_video() override;
    void cycle_weather() override;
    void cycle_hour() override;
    void cycle_season() override;
    void save_template() override;
    void notify(std::string text, std::string_view log) override;
    void editor_key(ui::KeyAction action, std::uint8_t param = 0) override;
    void editor_pick(const EditorPick& pick) override;
    bool editor_place(const render::TilePos& tile) override;
    bool editor_cancel_place() override;
    bool editor_stroke(std::optional<render::TilePos> tile, Stroke phase, bool erase) override;

    /// The window's events; the rest goes to the input.
    void handle_event(const SDL_Event& event);
    void update(std::uint32_t delta_ms);
    void render();
    /// The window is minimised or has no size: drawing would be wasted, or divide by nothing.
    [[nodiscard]] bool nothing_shown() const;
    void update_title(double fps);
    /// The frame rate and the tile under the mouse in the map's top right corner, as switched on.
    void draw_corner_info();
    /// The unit identification (M, History Edition): the coat of arms over every own land unit.
    void draw_unit_arms();
    /// The crop the fertility view shows now (0: none), and the island of the selected farm it
    /// comes from.
    [[nodiscard]] std::pair<std::uint8_t, std::optional<std::uint16_t>> fertility_view_crop() const;
    /// The fertility view's marks for this frame (fertility_view.hpp).
    void add_fertility_marks();
    /// The English developer readout under O1602_DEBUG_TITLE: the map under the mouse, the selection, fps.
    [[nodiscard]] std::string debug_title(double fps);
    /// Where the camera starts and Home goes: the local player's Kontor, else his first ship,
    /// else the first island.
    [[nodiscard]] render::TilePos home_tile() const override;
    /// Reads the drawn frame; a thread turns it into a PNG at `path`.
    annokit::core::Result<std::future<annokit::core::Status>> start_screenshot(const std::filesystem::path& path);
    /// Says how the screenshot being written went, once it is done (`wait`: waits for it).
    void finish_screenshot(bool wait);
    /// Shows the drawn frame. A screenshot asked for since the last one is read first: SDL can read
    /// the picture back only before it is presented.
    void present();
    /// Keeps the whole map as the player knows it now, without the interface, the weather and the
    /// hour's light: draw_map_picture() makes the picture of it.
    annokit::core::Status take_map_picture();
    /// Goes on with the map picture for a few milliseconds and says how it went once it is on the disk
    /// (`wait`: goes on until then).
    void draw_map_picture(bool wait = false);
    /// Before the graphics it is drawn with go.
    void give_up_map_picture();
    void map_picture_failed(const annokit::core::Error& error);
    /// Where F12 puts the next screenshot: screenshots/open1602-YYYYMMDD-HHMMSS.png in the user's
    /// data folder, never over an older one. Pictures of the map have another `name`.
    [[nodiscard]] static std::filesystem::path next_screenshot_path(const std::string& name = "open1602");
    /// Saves the game: Open1602's own savegame, or a .GAM the original loads if the path ends in
    /// .gam. Never into the game's installation. One still being written is finished
    /// first, so it never lands over a newer file.
    annokit::core::Status save_game(const std::filesystem::path& path);
    /// Where a savegame for `path` goes (absolute), unless that lies in the game's installation
    /// or cannot be checked; the groups of this computer's player go into the world.
    annokit::core::Result<std::filesystem::path> prepare_save(const std::filesystem::path& path);
    /// Saves the game into a slot of the savegame list and names it there (slots.cfg, the panel,
    /// the menu).
    annokit::core::Status save_slot(std::size_t slot, std::string name);
    /// The answers to "Ende", in the order of the question's buttons.
    enum class QuitChoice : std::uint8_t { KeepAsLastGame, SaveInSlot, Discard, Stay };
    void answer_quit_game(QuitChoice choice);
    /// A click on "Ende" keeps the game as lastgame and quits. A multiplayer game asks first: a
    /// wrong click would leave the others' game.
    [[nodiscard]] bool quick_quit() const;
    /// Keeps the game as lastgame; if that fails, says so in the status bar and returns false.
    bool keep_last_game();
    /// The end of the game without saving: its score sheet, then the menu (or the program ends).
    void leave_game();
    /// Names a slot whose file was just written: slots.cfg, the panel and the menu.
    void remember_slot(std::size_t slot, std::string name, std::uint8_t humans);
    /// m_slots changed: slots.cfg, the panel and the menu.
    void slots_changed();
    /// Phones: asks for the system's dialogs to export and import savegames when the settings want
    /// them, and takes in what they brought (SaveTransfer.java puts it into the folder "incoming").
    void transfer_saves();
    /// Phones: waits after a frame while the battery is spared (DisplaySettings::battery_saver).
    void spare_battery();
    /// Human players in the game now (the savegame list shows them).
    [[nodiscard]] std::uint8_t human_players() const;
    /// Keeps the game as lastgame when DisplaySettings::autosave_minutes of game time have passed
    /// (only while a game is played, not in the menus or while a multiplayer game stands). The game
    /// is captured in the frame; packing and writing the file run on a thread of their own.
    void autosave_if_due();
    /// Keeps the running game as lastgame before the system may end the program without a word
    /// (Android, in the background).
    void keep_for_background();
    /// SDL's event watch that calls it. SDL runs it on the game's own thread, from inside the calls
    /// that wait for the system.
    static bool SDLCALL on_background(void* viewer, SDL_Event* event);
    /// SDL_PollEvent(), during which the game may be kept.
    [[nodiscard]] bool poll_event(SDL_Event& event);
    /// run() without the watch.
    [[nodiscard]] int run_frames();
    /// Captures the game now and has a thread pack and write it to `path`; `done` hears how that
    /// went (finish_save()). An error if it did not even start: `done` is not called then.
    annokit::core::Status start_save(const std::filesystem::path& path,
                                     std::function<void(const annokit::core::Status&)> done);
    /// Waits for the savegame being written (if any) and tells whoever wanted it; `wait` false:
    /// only if it is done already.
    void finish_save(bool wait = true);
    /// The settings and savegame names of the user's data folder into the panel (at the start).
    void load_options();
    /// Chooses the language of Open1602's own texts: --language, else settings.cfg, else the
    /// installation's; the catalogues of the packages in use (<package>/locale) and then those in
    /// <data folder>/locale extend the built-in ones.
    void apply_language();
    /// What the settings panel asked for this frame (save, load, quit, sounds, window size).
    void apply_options();
    /// The settings panel's and the window "Einstellungen"'s sound events (Audio, PlayTrack, TestEffects), in
    /// a game and in the main menu.
    void apply_sound_option(const OptionsEvent& event);
    /// How often the scenery shows itself, from the settings.
    [[nodiscard]] render::Ambient::Config ambient_config() const;
    void save_settings();
    /// Writes a newly drawn player ID into settings.cfg, leaving the file's other lines as they are.
    static void remember_player_id(std::uint64_t id);
    /// Replaces the running game by a savegame (Open1602's own or the original's) while the
    /// program runs (F9); the game goes on as it was if the file cannot be read. `setup`: the
    /// settings chosen for a scenario (a savegame of Open1602 keeps its own), with its match.
    /// `banner`: the human chose it on the colour screen (a scenario of the editor that lets the
    /// human choose, sim::ScenarioInfo::choose_banner); the player who had it takes the human's.
    /// `new_start`: the file is a scenario that starts anew (from the scenario list, a tutorial's
    /// chapter), not a game saved while played: it draws its random numbers anew (start_seed).
    annokit::core::Status load_game(const std::filesystem::path& path, const EndlessSetup* setup = nullptr,
                                    std::optional<sim::BannerId> banner = std::nullopt, bool new_start = false);
    /// A game loaded alone that does not know this person and has several human players: they
    /// choose which one to play before it starts (ask_choice); the human players to choose from,
    /// empty if the game needs no choice.
    [[nodiscard]] std::vector<sim::PlayerId> player_choice(const sim::World& world) const;
    /// The answer to that question: the game starts with the chosen player; the option after the
    /// players cancels, and what was there before goes on.
    void finish_pending_load(std::size_t option);
    /// The players and the map of a scenario, for the start dialog's page of the match; nothing for a
    /// file that cannot be read (the start says why).
    [[nodiscard]] SetupMap scenario_map(const std::filesystem::path& file) const;
    /// A savegame or scenario as a world, not started.
    /// `warnings`: how many the loader gave (they are written to the log); the notes of the
    /// generator for islands made when the game starts are not among them (log_world_notes).
    /// `new_start_seed`: a scenario that starts anew with this number (start_seed()): where the
    /// players' ships start (start places at random), the crops and islands made at the start and
    /// every generator of the simulation (the computers' choices among them) follow it, not the
    /// numbers stored in the file, so that each start of the same scenario plays differently.
    /// Nothing: a game saved while played, which goes on with its own numbers.
    [[nodiscard]] annokit::core::Result<LoadedGame> read_world(
        const std::filesystem::path& path, std::size_t* warnings = nullptr,
        std::optional<std::uint64_t> new_start_seed = std::nullopt,
        GamePackages packages = GamePackages::Installed) const;
    /// Reads a savegame of Open1602 with the tables of `packages`; any thread may call it while the
    /// tables stay as they are.
    [[nodiscard]] annokit::core::Result<LoadedGame> read_saved(std::span<const std::uint8_t> bytes,
                                                               std::vector<std::string>& warnings,
                                                               GamePackages packages) const;
    /// The number a new start of a scenario draws its random numbers from: a new one each time,
    /// as the original draws them from the clock; that of --seed when it was given.
    [[nodiscard]] std::uint64_t start_seed() const;
    /// The game goes on in another world (a savegame, a scenario, a new game): the new game is
    /// built whole, then everything of the old one goes. `source`: the file it came from, for the
    /// window title when the game has no name of its own. Out of memory leaves the old game running.
    /// `rules`: the settings of a new game; else those of the command line (a loaded game brings its own).
    /// The state of a game with `world`: a new game takes the building values of `rules` under the
    /// mods' (a savegame of Open1602 keeps its own; the editor's document, `view_only`, takes none),
    /// and m_buildings gets the game's values.
    [[nodiscard]] std::unique_ptr<GameState> make_state(sim::World world, const sim::Rules& rules,
                                                        bool view_only = false);
    /// The presentation takes `next` as the game: everything of the old one goes. `source`: the file
    /// it came from.
    /// `mods_before`: what m_mods held before this game's (swap_mods), nullptr if they stayed.
    void adopt_state(std::unique_ptr<GameState> next, const std::filesystem::path& source,
                     const ModContent* mods_before = nullptr);
    annokit::core::Status replace_world(sim::World world, const std::filesystem::path& source = {},
                                        const sim::Rules* rules = nullptr, SharedMods mods = nullptr);
    /// The name of the game for the window title (UTF-8).
    [[nodiscard]] std::string game_title() const;
    /// The multiplayer part of the window title (players, ended, waiting), or nothing.
    [[nodiscard]] std::string session_title() const;
    /// Tells (on stderr) that a savegame's simulation state was damaged (Simulation::state_damaged).
    void warn_if_state_damaged() const;
    /// A game that loaded with `warnings` (parts skipped, other game data) or without its running
    /// state: a note in the status line, the details are in the log.
    void report_load_problems(std::size_t warnings);
    /// What the generator noted while it made a new world's islands (an island it found no room
    /// for, a start without a crop within reach): only in the log, since nothing failed to load.
    static void log_world_notes(const std::vector<std::string>& notes);
    /// What the mods give a game that does not bring its own (a new game, one from a file of the
    /// original): their factions and balance, and the installed packages as the game's.
    void give_mod_content(sim::World& world, const SharedMods& mods) const;
    /// The tables with the packages `wanted`, in that order, made anew if m_mods are not those.
    [[nodiscard]] annokit::core::Result<SharedMods> mods_for(std::span<const assets::ContentPackage> wanted) const;
    /// Those with the packages of the mods folder, for a new game.
    [[nodiscard]] annokit::core::Result<SharedMods> installed_mods() const;
    /// m_mods and `other` change places, and m_buildings and m_figures start from the new ones
    /// (apply_world_values() gives them a game's values).
    void swap_mods(ModContent& other);
    /// Pictures, sounds, music and windows take m_mods; `before`: what they showed. `again`: the
    /// pictures are read again even if the packages name the same.
    void show_mods(const ModRules& before, bool again);
    /// Loads what the game's packages give beside the game, its messages and build menu, from the
    /// packages it names (all installed for a game that names none); packages installed in addition
    /// are not used (ADR 0007 section 7). A missing or different package is noted in the status line.
    /// `again`: their catalogues are read again even if the packages are the same.
    void use_game_packages(bool again = false);
    bool m_scripts_failed = false;  ///< the game shown runs without its scripts: no memory for them
    /// What the main menu asked for this frame.
    void apply_menu();
    /// Updates (viewer_updates.cpp): the updater for this copy, its leftovers removed, and the
    /// check at the start when the player wants it.
    void start_updater();
    /// Every frame in the main menu: the screen "Updates" shown, and the questions at the start
    /// (whether to look for updates; a newer version found).
    void apply_updates(MainMenu& menu);
    /// An action of the screen "Updates".
    void handle_update(MainMenu& menu, UpdateMenu::Event::Kind action);
    /// The answer to one of the updates' questions; false if no such question was asked.
    bool answer_update_question(std::int32_t step);
    /// Whether the settings may change the installation now: from the main menu alone, because
    /// Open1602 starts again with it (viewer_installation.cpp).
    [[nodiscard]] bool installation_changeable() const;
    /// What the settings' rows "Anno 1602 folder" and "Language" asked for, and the folder dialog's
    /// answer (each frame of the main menu).
    void apply_installation();
    /// The answer to a question of these rows; false if no such question was asked.
    bool answer_installation_question(std::int32_t step);
    /// Ends this run and starts the program again, as `why` says in the log.
    void restart_program(const char* why, std::string_view without = {});
    /// The end screen of a decided game, when it is due (EventPresenter::end_screen_due). Called
    /// every frame the game runs.
    void check_end_screen(std::uint64_t now);
    /// The window of a blueprint: what it shows, and its clicks as commands.
    void update_blueprint_window();
    /// The templates in the user's folder "templates", read on first use.
    TemplateStore& template_store();
    /// The templates (templates.hpp): the list read again from the user's folder and shown.
    void open_templates();
    /// The templates' list as the window shows it (after a change of the templates).
    void show_templates();
    /// The template at `index` of the store into the copy tool's hand.
    void take_template(std::size_t index);
    /// The window of the templates: what was asked in it, saved, renamed, deleted or taken into
    /// the copy tool's hand.
    void update_template_window();
    /// The pipette: tints the building a click at `spot` would take.
    void preview_pipette(const BuildTool::Spot& spot);
    /// The move tool at `spot`: the building it would pick up, or the one in hand drawn where it
    /// would go and taken off its old place, with the status line. Every tile changed in the map
    /// goes to `keep` first, which puts it back after drawing.
    void preview_move(const BuildTool::Spot& spot,
                      const std::function<void(std::uint16_t island, std::uint32_t x, std::uint32_t y)>& keep);
    /// The score sheets: the final screen of a decided game, or the "Bewertung" of a running one.
    void show_end_screen(sim::GameOutcome outcome, bool view_only, bool every_player = false);
    /// The score sheets of a running game are open, every player's to choose: the game goes on
    /// behind them (Open1602, V3).
    [[nodiscard]] bool live_rating() const;
    /// Their figures anew, once a second while live_rating().
    void refresh_rating(std::uint64_t now);
    /// The high score list takes every human still playing, and `defeated` (who is
    /// out at this moment), enters the scenario's high score list.
    void update_high_scores(sim::PlayerId defeated);
    /// A won single player game opens the next mission.
    void record_progress();
    /// The game's identity, with the campaign and part of a scenario as the menu has them.
    [[nodiscard]] sim::GameIdentity game_identity() const;
    /// Whether the game is a match of fixed teams without missions (sim/match.hpp).
    [[nodiscard]] bool match_game() const;
    /// Humans that take part: more than one is a multiplayer game.
    [[nodiscard]] std::size_t humans() const;
    /// How the game stands for the local player now.
    [[nodiscard]] sim::GameOutcome local_outcome() const;
    /// Makes the start dialog's preview of a new world (its page of the islands).
    [[nodiscard]] GameSettingsMenu::PreviewMaker preview_maker(bool multiplayer) const;
    /// A new endless game of `level` (from the menu): name and banner of the human (one of the
    /// original's four or a further one), with the settings of the start dialog (rules, an own world).
    annokit::core::Status start_endless(std::uint8_t level, sim::BannerId banner, const std::string& name,
                                        const EndlessSetup& setup);
    /// Open1602's own folder for savegames (the user's data folder, not the installation).
    [[nodiscard]] static std::filesystem::path save_folder();

    // ---- The editor (editor_mode.cpp, ADR 0013) ----
    /// Shows `world` in the editor, as a new document of `file` (empty: a new map). The game that
    /// ran goes; out of memory leaves everything as it was.
    /// With a `slot` the world is that savegame, edited as a savegame (EditorSession::slot).
    annokit::core::Status enter_editor(sim::World world, const std::filesystem::path& file,
                                       std::optional<std::size_t> slot = std::nullopt,
                                       const SharedMods& mods = nullptr);
    /// The editor with an empty sea of `width` x `height` tiles.
    annokit::core::Status editor_sea(std::uint32_t width, std::uint32_t height);
    /// The editor with the file of the command line (--editor), or a new map.
    void start_editor();
    /// Opens `file` in the editor (a file of Open1602 or of the original).
    annokit::core::Status editor_open(const std::filesystem::path& file,
                                      std::optional<std::size_t> slot = std::nullopt);
    /// The slot of the savegame list whose file `file` is (named, not the last game), if any.
    [[nodiscard]] std::optional<std::size_t> editor_slot_of(const std::filesystem::path& file) const;
    /// Writes the savegame of the document back to its slot, marked as changed.
    void editor_save_game();
    /// The page "Markers": a click selects the marker under it or sets a point, a drag an area.
    bool editor_marker_stroke(std::optional<render::TilePos> tile, Stroke phase);
    void editor_markers_model(EditorModel& m) const;
    /// The dialog "Script": the scenario's script, its file and its first problem.
    void editor_script_model(EditorModel& m) const;
    void editor_markers_request(const EditorRequest& request);
    /// The marker chosen again after a step undone or done again changed the markers (`before`).
    void editor_markers_stepped(const std::vector<sim::ScenarioMarker>& before);
    /// The scenario's script from `file` (a step of undo); false with a notice if it cannot be.
    bool editor_load_script(const std::filesystem::path& file);
    /// The file the script was loaded from, kept in the editor's state (section EDIT) of the
    /// scenario when it is saved, and found there again when it is opened, so that "Reload" works.
    void editor_keep_script_file();
    void editor_find_script_file();
    /// A new map in the editor.
    annokit::core::Status editor_new(const EditorNewMap& map);
    /// Saves the document under `file`; what happened goes to the panel's notice. False if it
    /// could not be.
    bool editor_save(const std::filesystem::path& file);
    /// The dialogs "Packages" and "Save to a package" (editor_package.cpp).
    void editor_packages_model(EditorModel& m) const;
    /// Saves the document as the scenario `name` of the package `package` (a folder of mods):
    /// the map to its folder maps/<name>.o1602, the scenario's table in its scenarios.toml.
    void editor_save_to_package(const std::string& package, const std::string& name);
    /// The document's scenario (one of its package's) as the next part of the package's campaign
    /// `campaign`, a new one if the package has none of that name, or taken out of it as its last
    /// part (campaigns.toml).
    void editor_campaign(const std::string& campaign, bool add);
    /// The parts of the package campaign `campaign` all open from the start (`free`) or one after
    /// the other: `parts.free` in campaigns.toml.
    void editor_campaign_order(const std::string& campaign, bool free);
    /// After a package's files were written: its hash again, its scenarios and campaigns read again.
    void package_written(assets::ModPackage& package);
    /// The package and the scenario's name of a map in a package's folder maps, as
    /// editor_save_to_package writes it; nothing for another file.
    [[nodiscard]] std::optional<std::pair<std::string, std::string>> editor_package_of(
        const std::filesystem::path& file) const;
    /// Out of the editor, to the main menu.
    void leave_editor();
    /// A game of the editor's map as it is now, started as from its file; the editor waits aside
    /// with its document, its undo and its view until editor_end_test_play(). `as`: the player of
    /// the page "Players" it is played as (editor::test_as), else the first human.
    void editor_test_play(std::optional<sim::PlayerId> as = std::nullopt);
    /// Out of the test game, back into the editor as it was.
    void editor_end_test_play();
    /// The editor's recovery (a copy of the changed document, written a minute after a change,
    /// gone once it is saved or its changes discarded) and the file beside it with its file's path
    /// and name; editor_keep_recovery() every frame of the editor.
    [[nodiscard]] static std::filesystem::path editor_recovery_file();
    /// `now_or_never`: written at once if it is due at all (before a test game).
    void editor_keep_recovery(bool now_or_never = false);
    void drop_editor_recovery();
    /// The recovery a thread is writing: reports its failure once it is done (`wait`: waits for it).
    void finish_editor_recovery(bool wait);
    /// After the editor opened from the menu: the recovery of a session that ended without saving
    /// is offered.
    void editor_offer_recovery();
    void editor_recover();
    /// What the editor's page "Find" lists for `text`: islands, cities and ships, where the view
    /// goes and what is selected there.
    struct Found {
        std::string label;  ///< Windows-1252
        EditorPick pick;
        render::TilePos tile;
    };
    [[nodiscard]] std::vector<Found> editor_find(const std::string& text) const;

    /// The building, class, infrastructure and figure values of `world` in the tables.
    void apply_world_values(const sim::World& world);
    /// Every frame of the editor: what its panel asked for, and the panel's model.
    void apply_editor();
    /// What the panel or a key asked for; a request that would lose changes asks first.
    void editor_request(const EditorRequest& request, bool confirmed = false);
    /// The page "Music and sound": the game's audio settings changed from the editor.
    void editor_sound_request(const EditorRequest& request);
    /// What the open page shows of files on disk, read when it opens and once a second.
    void editor_look_at_disk();
    /// The model of the editor's panel for this frame.
    [[nodiscard]] EditorModel editor_model() const;
    /// The files the page "Open" lists: the own scenarios, then the game's.
    void list_editor_files();
    /// The editor's note in its panel and the status line (and the log, in English).
    void editor_notice(std::string text, bool error, std::string_view log);
    /// What the panel shows of the object picked on the map: its name and properties; nothing if
    /// it is gone (undone, another map).
    void editor_properties(EditorModel& model) const;
    /// The check list of the document as it is now.
    [[nodiscard]] std::vector<EditorCheckLine> editor_check() const;
    /// Over the editor's map: the islands' numbers and the mark of what is picked.
    void draw_editor_marks();
    /// The requests of the editor's islands: a new one, moved, turned, copied, taken out.
    void editor_island_request(const EditorRequest& request);
    void editor_save_island(std::size_t index);
    void editor_placeholder_request(const EditorRequest& request);
    void editor_load_island(const std::filesystem::path& file, std::uint8_t climate);
    [[nodiscard]] static std::filesystem::path own_island_folder();
    /// `op` done as a step of the document; false (and a note why) if it could not be made.
    bool editor_perform(annokit::core::Result<std::unique_ptr<editor::Operation>> op);
    /// The terrain piece chosen on the page "Terrain" (nothing if its group has none).
    [[nodiscard]] const assets::BuildingType* editor_terrain_piece() const;
    /// The terrain tool lays at the world tile (x, y) into `stroke`; `going_on`: the mouse moved
    /// there with the button held (a piece of several tiles is not laid over the last one).
    void editor_paint(editor::TerrainStroke& stroke, std::int64_t x, std::int64_t y, bool going_on);
    /// Room for land painted at the world tiles (x0, y0) to (x1, y1): the island there, or the
    /// nearest, grows over them with a margin, or a new island of open sea is made there. Each is a
    /// step of its own; the stroke drawn so far is one before it.
    void editor_make_room(std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1);
    /// The stroke being drawn ends: one step of undo, or a note why nothing changed.
    void editor_end_stroke();
    /// The selection dragged from select_from to the world tile (x, y); false if they are not on one island.
    bool editor_select(std::int64_t x, std::int64_t y);
    /// The copy laid about the world tile (x, y) as one step.
    void editor_paste(std::int64_t x, std::int64_t y);
    /// The terrain tool's settings from the panel.
    void editor_terrain_request(const EditorRequest& request);
    /// The building chosen on the page "Buildings" (nothing if its group has none).
    [[nodiscard]] const assets::BuildingType* editor_object_piece() const;
    /// The special object chosen on the page "Buildings" (its last group), nothing for another group.
    [[nodiscard]] std::optional<editor::SpecialPiece> editor_special_piece() const;
    /// The island and the top-left tile of the special object in hand about the world tile (x, y),
    /// nothing off the islands.
    [[nodiscard]] std::optional<std::pair<std::uint16_t, sim::TilePos>> editor_special_origin(std::int64_t x,
                                                                                              std::int64_t y) const;
    /// Whether the special object in hand fits about the world tile (x, y).
    [[nodiscard]] editor::SpecialRefusal editor_special_fits(std::int64_t x, std::int64_t y) const;
    /// While a building is placed on the page "Buildings": its owner's land lit and the others'
    /// dimmed with dotted borders, the circle of the building at the mouse outlined, as in the game
    /// while the player builds; nothing otherwise (no owner with land to show, another tool).
    [[nodiscard]] std::optional<render::TileLighting> editor_lighting() const;
    /// The page "Buildings" of the model: its settings, groups, building and owner.
    void editor_object_model(EditorModel& m) const;
    /// The city of the building selected on the map, nullptr for none.
    [[nodiscard]] const sim::City* editor_picked_city() const;
    /// The selected building's city on the panel: its name, owner and stock.
    void editor_city_model(EditorModel& m) const;
    /// A city renamed, its stock, trade or owner changed (EditorRequest RenameCity, CityGoods, CityTrade,
    /// CityRouteKeep, CityTradeReset, CityOwner).
    void editor_city_request(const EditorRequest& request);
    /// The selected ship's holds for the page "Cargo".
    void editor_ship_model(EditorModel& m) const;
    void editor_ship_request(const EditorRequest& request);
    /// The ship in hand (Placing::of_ship) put down on a tile, or why it cannot go there.
    void editor_place_ship(const render::TilePos& tile);
    void editor_unit_model(EditorModel& m) const;
    /// The name of land unit figure `figure` as the game shows it (a package's own name, else the
    /// game's text of its kind); empty if it has none.
    [[nodiscard]] std::string editor_unit_name(std::uint16_t figure) const;
    void editor_unit_request(const EditorRequest& request);
    /// The selected unit's patrol to world tile `tile` (the map's click after "Patrol").
    void editor_set_patrol(const render::TilePos& tile);
    /// The humans' and computers' slots on the page "Players".
    void editor_players_model(EditorModel& m) const;
    /// A slot changed, added or taken away (EditorRequest SetPlayer, AddPlayer, RemovePlayer).
    void editor_players_request(const EditorRequest& request);
    /// The page "Rules": the scenario's game settings (editor_rules.cpp).
    /// The rules a game started from the edited map takes: the map's own (page "Rules"), else the
    /// player's settings for scenarios, as the start dialog begins from them.
    [[nodiscard]] sim::Rules editor_game_rules() const;
    void editor_rules_model(EditorModel& m) const;
    void editor_rules_request(const EditorRequest& request);
    /// The dialog "Goals": the missions, and a request of it.
    void editor_goals_model(EditorModel& m) const;
    void editor_goals_request(const EditorRequest& request);
    /// The dialog "Scenario": the scenario's description, and a request of it.
    void editor_scenario_model(EditorModel& m) const;
    void editor_scenario_request(const EditorRequest& request);
    /// The value of goal `field` (editor::GoalField) of `mission` as the dialog shows it.
    [[nodiscard]] std::string editor_goal_text(const sim::Mission& mission, std::size_t field) const;
    /// The dice preview: another roll of the plan shown on the map, or the plan back.
    void editor_roll();
    /// What the editor's frame shows besides the panel: the keys, where the mouse is.
    [[nodiscard]] EditorChromeModel editor_chrome() const;
    /// The key "rotate": the piece or object in hand a quarter on, the copy turned.
    void editor_rotate_tool();
    void editor_end_preview();
    /// The buildings' tools' settings from the panel.
    void editor_objects_request(const EditorRequest& request);
    /// The order that places the chosen building about the world tile (x, y) for the chosen owner,
    /// free; nothing on the open sea or without players.
    [[nodiscard]] std::optional<sim::BuildOrder> editor_object_order(std::int64_t x, std::int64_t y) const;
    /// The building of the editor's page "Objects" under the mouse, drawn into the map in its turn
    /// and look where a click puts it, checkered as the build menu shows one. Every tile changed in
    /// the map goes to `keep` first, which puts it back after drawing.
    void editor_object_ghost(const std::function<void(std::uint16_t island, std::uint32_t x, std::uint32_t y)>& keep);
    /// Places the chosen building about the world tile (x, y) into object_steps; `tell`: a note why
    /// not.
    bool editor_place_object(std::int64_t x, std::int64_t y, bool tell);
    /// Whether a step along x (`step_x`) or y onto a world tile runs with a river there (sim::river_along()).
    [[nodiscard]] bool editor_along_river(std::int64_t x, std::int64_t y, bool step_x) const;
    /// A click or drag of the page "Buildings" on the map.
    bool editor_objects_stroke(std::optional<render::TilePos> tile, Stroke phase);
    /// The drag of the page "Buildings" ends: what it placed is one step of undo.
    void editor_end_objects();
    /// The object in hand goes first among the ones placed lately.
    void editor_remember_object();
    /// Why the tool of the page "Objects" would not place at the world tile (x, y), empty if it
    /// would (or nothing is to be said).
    [[nodiscard]] std::string editor_hover_refusal(std::int64_t x, std::int64_t y) const;
    /// The ships (Tool::Ship) or land units (Tool::Unit) the page "Objects" offers: their figures,
    /// the original's first, then the packages'; the trade cart last among the land units.
    [[nodiscard]] std::vector<std::uint16_t> editor_figures(EditorObjects::Tool tool) const;
    /// The figure chosen for the tool Ship or Unit, 0 for none.
    [[nodiscard]] std::uint16_t editor_figure() const;
    /// Whether the tool Unit holds the trade cart.
    [[nodiscard]] bool editor_cart() const;
    /// The chosen owner of the page "Objects", kNoPlayer without players.
    [[nodiscard]] sim::PlayerId editor_object_owner() const;
    /// The neutral buildings' player added to the map when it is the owner chosen and the map has
    /// none yet (editor::add_neutral).
    void editor_neutral_owner();
    /// Whether the ship, land unit or trade cart in hand can go on the world tile (x, y).
    [[nodiscard]] editor::UnitRefusal editor_figure_fits(std::int64_t x, std::int64_t y) const;
    /// Why the ship, land unit or trade cart in hand cannot go on a tile, in the player's language;
    /// `why` (the operation's reason) where no words of its own fit.
    [[nodiscard]] std::string editor_figure_refusal(editor::UnitRefusal refused, const std::string& why = {}) const;
    /// A click of the tools Ship and Unit at the world tile (x, y): one step of undo, or a note why not.
    void editor_place_figure(std::int64_t x, std::int64_t y);
    /// The template chosen for the tool Template, none if the user has none.
    [[nodiscard]] const BuildTemplate* editor_template() const;
    /// The order that places the chosen template about the world tile (x, y) for the chosen owner,
    /// turned and free; nothing on the open sea, without players or without a template.
    [[nodiscard]] std::optional<sim::BuildOrder> editor_template_order(std::int64_t x, std::int64_t y) const;
    /// A click of the tool Template at the world tile (x, y): what fits of it, one step of undo, or a
    /// note why nothing.
    void editor_place_template(std::int64_t x, std::int64_t y);
    /// A click of the tool Resource at the world tile `tile`: one step of undo, or a note why not.
    void editor_place_resource(render::TilePos tile);
    /// A click of the tool Remove: the ship or unit under the mouse, else the treasure, deer or vein
    /// on `tile`, else the building there.
    void editor_remove_object(render::TilePos tile);
    /// The pipette at the world tile (x, y).
    void editor_pipette(std::uint32_t x, std::uint32_t y);
    /// The cities a stop of the route of `ship` can be in the editor, in the order of the world's
    /// cities: a ship's each with a Kontor, a trade cart's those of its island.
    [[nodiscard]] std::vector<sim::Target> editor_route_targets(const sim::Ship& ship) const;
    /// The city of the chosen owner on the island at the world tile (x, y), nothing on the sea or
    /// where the owner has none (the tool Territory paints its land).
    [[nodiscard]] std::optional<std::pair<std::uint16_t, std::uint8_t>> editor_claim_city(std::int64_t x,
                                                                                          std::int64_t y) const;
    /// The tool Territory's brush about the world tile (x, y): land given to the city there, or taken
    /// back (claim_take), into object_steps; `tell`: a note why nothing.
    void editor_claim(std::int64_t x, std::int64_t y, bool tell);
    /// The building at the world tile (x, y) as the page "Objects" would place it: its group and
    /// piece (a house's look as its class's house), turn and owner; nothing where none of the
    /// page's buildings stands.
    [[nodiscard]] std::optional<EditorObjects> editor_object_at(std::uint32_t x, std::uint32_t y) const;
    /// The islands changed: what the viewer keeps of them is made anew (flags, minimap), and what
    /// the panel shows of an island that is gone goes.
    void editor_islands_changed();
    /// Where an island being placed would lie with the mouse on `tile`: its top left.
    [[nodiscard]] std::pair<std::int64_t, std::int64_t> editor_place_origin(const render::TilePos& tile) const;
    /// An empty sea of `width` x `height` tiles with the mods' content, as behind the menu.
    [[nodiscard]] sim::World sea_world(std::uint32_t width, std::uint32_t height, const SharedMods& mods) const;

    // ---- Multiplayer (multiplayer.cpp, ADR 0011) ----
    /// Hosts or joins the multiplayer game of the command line.
    annokit::core::Status start_multiplayer();
    /// What the multiplayer session reported this frame: lines of the chat, the menu's screens.
    void apply_session_events();
    /// A chat line for each person's slot the computer took over since the last frame.
    void announce_take_overs();
    /// The game a host sent: replaces the world (also after a desync); nullptr if it cannot be read.
    sim::Simulation* load_from_host(std::span<const std::uint8_t> save);
    /// The same in two steps (net::ClientSession::load_in_background()): reads the game on a worker
    /// thread and returns what starts it on the game thread.
    [[nodiscard]] net::ClientSession::Finish prepare_host_game(std::vector<std::uint8_t> save);
    /// Starts the game a host sent, read as `world` (with the `warnings` of reading it).
    sim::Simulation* start_host_game(annokit::core::Result<LoadedGame> game, const std::vector<std::string>& warnings);
    /// Fingerprint of the game data the simulation depends on: computers of a multiplayer game
    /// must have the same.
    [[nodiscard]] std::uint64_t content_fingerprint() const;
    /// The multiplayer menu was opened from the main menu: the search starts.
    /// The original's cursors from Language.dll (the system's where it has none).
    void load_cursors();
    /// Arrow, target while something waits for a click on the map, none during a full-screen video.
    void update_cursor(bool video_full_screen);
    /// The cursor as part of the frame, where the system shows none for a pointer that the controller
    /// moves (phones and handhelds with fingers: SDL cannot move their pointer).
    void draw_cursor();
    void open_multiplayer_menu();
    /// The multiplayer menu: its model, what it asked for, the search on the local network.
    void apply_multiplayer_menu();
    /// How far the game from the host has come, into the multiplayer menu's model.
    void join_to_model();
    void handle_multiplayer(const MultiplayerEvent& e);
    /// Answers searches for the hosted game, in the menu and in the game.
    void update_lan_beacon();
    /// The online service: its address (empty: none), the connection once the multiplayer menu opens,
    /// each frame its news, the own game for its list, and what the menu asks of it.
    [[nodiscard]] const std::string& online_address() const;
    void start_online();
    void update_online();
    void handle_online(const OnlineEvent& e);
    /// Where a game is hosted: an address, or over the relay server a room with an invite code.
    struct HostAddress {
        std::string address;  ///< a name or IPv4 address, or the code
        std::uint16_t port = net::kDefaultPort;
        bool code = false;
        friend bool operator==(const HostAddress&, const HostAddress&) = default;
    };
    /// Connects to the relay server, if one is set and its address can be read.
    [[nodiscard]] std::optional<annokit::net::RelayConnector> relay_connector() const;
    /// The host's end of a new game or, with `room`, of one in that room (host migration): on `port`,
    /// or over the relay server.
    [[nodiscard]] annokit::core::Result<std::unique_ptr<annokit::net::Transport>> listen(
        std::uint16_t port, bool internet, std::shared_ptr<annokit::net::RelayRoom> room = nullptr);
    /// What connects this computer to a host, now and again after a broken connection.
    [[nodiscard]] net::ClientSession::Connect connect_to(const HostAddress& host);
    /// Tells the host of an internet game its code, and when the relay server is lost or back.
    void watch_relay();
    /// Opens a lobby for `setup` on its port or over the relay server.
    annokit::core::Status host_lobby(const HostSetup& setup);
    /// The host starts the game of its lobby: makes the world, gives the slots their players.
    annokit::core::Status start_hosted_game();
    /// The mods of a game this computer lacks and its host sends (docs/modding/packages.md).
    struct PackageOffer {
        std::vector<assets::ContentPackage> packages;
        std::uint64_t bytes = 0;
    };
    /// Joins the game at `host`; with `fetch` it asks the host for these packages first. With `watch`
    /// it asks for no slot, only to watch (if the game lets computers watch).
    annokit::core::Status join_game(const HostAddress& host, const std::string& password,
                                    std::optional<PackageOffer> fetch = std::nullopt, bool watch = false);
    /// The packages this computer has, its own and those received, as a host sends them to
    /// computers that lack them.
    [[nodiscard]] std::vector<net::SharedPackage> shared_packages() const;
    /// The screen "Mods": the packages of the mods folder with their state, then those received.
    [[nodiscard]] ModsModel mods_model() const;
    /// Loads the mods folder's packages anew after one was turned on or off or added: what new
    /// games get from them (a running game keeps what it has). `again`: the world's sprites are made
    /// again even if the packages name the same images (their files may have changed).
    void reload_mods(bool again = false);
    /// Copies the received package in `folder` into the mods folder; what the screen "Mods" says.
    std::string adopt_mod(const std::filesystem::path& folder);
    /// Shows the mods folder in the system's file browser; why not, if it cannot (Windows-1252).
    std::string open_mods_folder();
    /// Turns the package `id` of the mods folder on (with the packages it needs) or off, and
    /// reloads the packages; returns what the screen "Mods" tells about it (Windows-1252).
    std::string toggle_mod(const std::string& id);
    /// The scenarios and campaigns of m_packages (docs/modding/scenarios.md), for the menu.
    void load_package_scenarios();
    /// The map of package scenario `scenario`, read from its file, made the scenario: its money,
    /// goals and script (sim::apply_package_scenario), the package the one installed. The warnings.
    [[nodiscard]] std::vector<std::string> make_package_scenario(sim::World& world,
                                                                 const assets::PackageScenario& scenario) const;
    /// Starts the package scenario `id`: its map with its money and goals, its script with the
    /// packages' (`setup`: of the start dialog, else the options' rules). As part `part` (from 0) of the
    /// package campaign `campaign`, if not empty, with what the part before left.
    annokit::core::Status start_package_scenario(const std::string& id, const EndlessSetup* setup,
                                                 const std::string& campaign = {}, std::uint8_t part = 0,
                                                 std::optional<sim::BannerId> banner = std::nullopt);
    /// A won part of a package's campaign: opens the next part in `progress` and keeps what it
    /// leaves to it (campaign_carry_file).
    void record_campaign_part(assets::CampaignProgress& progress, const sim::World::CampaignPart& part);
    /// The packages a game may use here: those in `mods`, then those received from hosts.
    [[nodiscard]] std::vector<assets::ModPackage> known_packages() const;
    /// Drops the session, its beacon and the hosted game; the menus stay as they are.
    void end_session();
    /// Out of the session, back to the search (with `notice`, why).
    void leave_session(std::string notice = {});
    /// The host of the running game left: the game moves on to the successor the host named (host
    /// migration): this computer hosts it on its port, or follows the successor there. False if it
    /// cannot (no successor, the port is taken).
    bool migrate();
    /// The host of the running game left and the game cannot move on: the client saves the game it
    /// holds as a whole and says where; loaded, it plays on alone or is hosted anew.
    void save_after_host_left();
    /// A player's line for the chat (add_chat_line), to everyone or private; a notice of whom a
    /// private line of this computer's player missed.
    void chat_line(const net::SessionEvent& e);
    /// The names of slots, joined with commas (the lobby's, else the world's players').
    [[nodiscard]] std::string seat_names(const std::vector<sim::PlayerId>& seats) const;
    /// What the chat over the map shows besides its lines, and the lines it sent (every frame).
    void update_chat();
    /// A notice of the session in the chat, in the log by `log` ("multiplayer: <log>", English).
    void session_line(std::string text, std::string_view log, sim::PlayerId seat = sim::kNoPlayer);
    /// The same for a text of the multiplayer catalogue with its "{1}".
    void session_line(MpText id, std::string_view value = {}, sim::PlayerId seat = sim::kNoPlayer);
    [[nodiscard]] net::HostSession* host_session() const noexcept;
    [[nodiscard]] net::ClientSession* client_session() const noexcept;
    /// Closes the lobby for the game: it runs now on this computer.
    void close_lobby();

    /// Tells the sound where the view is (every frame, before events are heard).
    void place_listener();
    /// Gives the map the window without the frame.
    void lay_out();
    /// The window went to a screen with another scale (or the desktop's scale changed): the map's
    /// pixel scale follows; a change the player made with the keys stays on top of it.
    void follow_display_scale();
    /// The render device was reset (a driver update, a GPU timeout, sleep on some laptops): every
    /// texture lost its contents, all are made again.
    void recreate_textures();
    /// The render device was lost: the window's renderer is made again, everything that draws
    /// takes the new one and makes its textures again. Without a renderer the game ends.
    void recreate_renderer();
    /// The world's sprites of every zoom level go and are loaded again in the background; the map
    /// stays black meanwhile (m_graphics_reloading).
    void reload_graphics();
    /// Another game or the seasons' switch: if a zoom level has the colours of another season, all are made again.
    /// Replaced one by one, as at a change of season, they would turn from green to snow and back while zooming.
    void drop_other_seasons();
    /// What a click on the frame asked for.
    void apply_hud(const Hud::Action& action) override;
    /// The resource bar: money, and goods and inhabitants of the city under the mouse.
    [[nodiscard]] Hud::Resources resources() const;
    /// Shots, hits, victory and defeat: sounds, messages and lines in the terminal.
    void apply_game_events();
    /// What the game's scripts posted and printed since the last frame: messages for this computer's
    /// player, script errors in the status line, everything in the log.
    void apply_script_output();
    /// Plays what the EventPresenter made of the events: messages with their voices (a message that
    /// asks for it slows the game to normal speed, flag 0x02) and videos, high score lists.
    void show_notices(const std::vector<Notice>& notices);
    /// Posts a message by its id ("mymod:lighthouse") with its placeholders filled, as the scripts
    /// do (game.message); false if there is no such message.
    bool announce(std::string_view id, const MessageArgs& args = {},
                  std::optional<std::pair<double, double>> tile = std::nullopt,
                  std::optional<sim::PlayerId> about = std::nullopt);
    void zoom_by(double steps, double sx, double sy) override;
    void scale_by(int direction, double sx, double sy) override;
    void reset_zoom(double sx, double sy) override;
    /// Free zoom: goes on towards the magnification asked for (smoothly, a few frames).
    void animate_zoom(std::uint32_t delta_ms);
    /// Shows a magnification of the free zoom around (sx, sy); its level's graphics may have to be
    /// loaded first.
    void show_magnification(double magnification, double sx, double sy);
    /// The map's sprites of this frame onto the screen: straight, or through m_map_canvas at a
    /// scale that is no whole number.
    void draw_map(ZoomGraphics& graphics);
    /// The game time the day's light shows: the game's, or the hour forced with Shift+N.
    [[nodiscard]] std::uint64_t day_light_time() const;
    /// Day and night over the map just drawn (m_day_light).
    void draw_day_light();
    /// The lit windows at night, added after the weather so rain and snow do not dim them.
    void draw_window_lights(ZoomGraphics& graphics);
    /// Rain or snow over the map just drawn (m_weather).
    void draw_weather();
    /// Measures m_tropics_in_view, m_tropical_in_view and m_drought_in_view from the land on screen
    /// (render::LandWeather).
    void update_land_in_view();
    /// Whether the seasons are switched on, or one is picked by hand.
    [[nodiscard]] bool seasons_on() const;
    /// Whether the map shows them (not in the editor).
    [[nodiscard]] bool seasons_shown() const;
    /// The season the map should show now (DisplaySettings::seasons; summer in the editor).
    [[nodiscard]] render::Season wanted_season() const;
    /// How far `season` has replaced the last one on the map (render::season_progress), 1: wholly.
    [[nodiscard]] float season_shown_progress(render::Season season) const;
    /// Applies how the game is shown (the window "Einstellungen", F11): full screen, the window's size,
    /// the interface's size, the zoom and vertical sync. Saved with the other settings.
    void apply_display(const DisplaySettings& display);
    /// Every frame: keeps the mouse in the window (DisplaySettings::grab_mouse, or full screen
    /// while edge scrolling can act) or lets it go.
    void follow_mouse_grab(bool video_full_screen);
    /// What the window "Einstellungen" shows: the settings and the window's size now.
    [[nodiscard]] DisplayModel display_model() const;
    /// The window's size went to the settings: remembered for the next start.
    void remember_window_size();
    /// What the world dims: while building the land the player cannot build on, or everything
    /// outside the circle of the building being placed or of the player's clicked building.
    [[nodiscard]] render::TileLighting tile_lighting() const;
    /// A catchment given in tiles of `island` in world tiles.
    [[nodiscard]] sim::Catchment world_catchment(std::uint16_t island, sim::Catchment area) const;
    /// Lighting of the local player's clicked building `clicked`: the land inside its circle (and a
    /// Kontor's harbour); clicked again, inside the circles of all the player's buildings of its type
    /// on the island. None for other buildings and those without a circle.
    [[nodiscard]] std::optional<render::TileLighting> building_lighting(const Selection& clicked) const;
    /// The status line over the map under the mouse: the unit or what stands on the tile.
    [[nodiscard]] std::string tile_status() const;
    /// Results of building and demolishing (messages, flags of new buildings).
    void apply_construction();
    /// Animation phases of buildings that started or stopped work and the texts over buildings
    /// whose store gained a ton or is full (presentation only).
    void apply_production_events();
    /// Game time of the frame for the texts over the buildings, with the share of the next tick.
    [[nodiscard]] double stock_note_time() const;
    /// The texts over the buildings (m_stock_notes), over the map and under the interface.
    void draw_stock_notes();
    /// Volcano fire and lava of the current game time (m_effects).
    void collect_effects();
    /// What is drawn: the box of the screen's corners in world tiles (also beyond the map's edge),
    /// widened by a few tiles for tall pictures and high ground.
    [[nodiscard]] render::TileBox drawn_tiles() const;
    /// Townsfolk, sea creatures and jugglers of the game time since the last frame.
    void update_ambient(const render::TileBox& drawn);

    /// The pixel scale the screen asked for, last time it was looked at.
    std::int32_t m_display_pixel_scale = 1;
    /// Free zoom: the magnification the wheel asked for and the screen point it keeps in place.
    double m_zoom_target = 0.0;  ///< 0: none asked for
    double m_zoom_anchor_x = 0.0;
    double m_zoom_anchor_y = 0.0;

    /// Declared first, so that every member with something of SDL's goes before them.
    std::unique_ptr<annokit::platform::SdlSystem> m_sdl;
    std::unique_ptr<annokit::platform::Window> m_window;
    assets::GameDirectory m_game;
    /// The tables of the packages the game shown is played with, without its balance's values; what a
    /// new game starts with (docs/modding/packages.md). In a game joined these are the host's
    /// packages, not those of the mods folder (m_packages).
    ModContent m_mods;
    /// The buildings as the running game has them: m_mods.buildings with the values of its balance
    /// (sim::apply_building_values, docs/modding/balance.md).
    assets::BuildingTable m_buildings;
    assets::Palette m_palette;
    /// The figures as the running game has them: m_mods.figures with the values of its balance
    /// (sim::apply_figure_values, docs/modding/values.md).
    assets::FigureTable m_figures;
    render::BannerTable m_banners;  ///< colours and flags of the players (ADR 0007)
    MessageTable m_messages;        ///< the original's messages and the mods' (docs/modding/messages.md)
    /// The folders of the packages whose catalogues tr() has (apply_language()).
    std::vector<std::filesystem::path> m_locale_packages;
    /// Whether apply_language() chose the language yet (load_options()).
    bool m_language_applied = false;
    /// The content packages installed in <data folder>/mods, in their load order (docs/modding/packages.md).
    std::vector<assets::ModPackage> m_packages;
    /// Packages received from hosts, in <data folder>/mods-cache: used only by games that name them.
    std::vector<assets::ModPackage> m_cached_packages;
    /// The scenarios of m_packages, in their load order.
    std::vector<assets::PackageScenario> m_package_scenarios;
    std::vector<assets::PackageCampaign> m_package_campaigns;
    /// Flags, smoke and icons: buildings do not move, so they are collected once at load.
    std::vector<render::BuildingFigure> m_building_figures;
    std::vector<std::string> m_city_names;  ///< Text.cod [STAEDTE], [SHIPS]: for every game loaded
    std::vector<std::string> m_ship_names;
    std::vector<std::string> m_campaign_labels;     ///< [KAMPAGNE]: the high score lists of campaign parts
    std::optional<CampaignPart> m_campaign_part;    ///< of the scenario loaded, as the original records it
    sim::PlayerId m_local_player = sim::kNoPlayer;  ///< whose buildings show status icons
    render::SoldierFigures m_soldiers;              ///< land units in their owners' colours
    render::WalkerFigures m_walkers;                ///< carriers, carts, workers, deer and hunters
    render::CartFigures m_carts;                    ///< the players' trade carts
    render::ShipTrail m_ship_trail;                 ///< ships drawn between two ticks
    double m_tick_fraction = 1.0;                   ///< share of the next tick that has passed
    std::uint64_t m_title_real_ms = 0;              ///< real and game time of the last title (the speed reached)
    std::uint64_t m_title_game_ms = 0;
    AutosaveTimer m_autosave;
    /// The campaign parts found by game id: finding one reads every scenario of the game.
    std::map<std::uint32_t, std::optional<CampaignPart>> m_campaign_parts;
    /// An autosave or quick save on its way to the disk (packing and writing on another thread).
    struct SaveJob {
        std::future<annokit::core::Status> written;
        std::function<void(const annokit::core::Status&)> done;  ///< called in a frame once it is written
    };
    std::optional<SaveJob> m_save_job;
    std::uint64_t m_incoming_checked = 0;  ///< transfer_saves(): when it looked last (ms)
    FramePacer m_frame_pacer;
    bool m_battery_low = false;
    std::uint64_t m_battery_checked = 0;  ///< spare_battery(): when it asked last (ms), 0: never
    bool m_debug_title = annokit::core::environment_variable("O1602_DEBUG_TITLE").has_value();
    ViewerOptions m_options;
    std::unique_ptr<GameState> m_state;  ///< the running game (after m_buildings, m_figures, m_options)
    /// Messages, the end screen and the notes of the status line (quick save, screenshot, errors).
    EventPresenter m_events;
    /// A multiplayer game: drives the simulation in place of Simulation::advance().
    std::unique_ptr<net::Session> m_session;
    std::uint64_t m_rating_ms = 0;                 ///< when the open score sheets were last refreshed (refresh_rating)
    bool m_host_game_loaded = false;               ///< this client runs the game its host sent
    std::vector<sim::PlayerRole> m_session_roles;  ///< who steered each player last frame (empty: not yet)
    HostAddress m_host_at;                         ///< the host joined; the successor hosts on its port too
    /// Of a game over the relay server, hosted or joined: its room. Null for any other.
    std::shared_ptr<annokit::net::RelayRoom> m_relay_room;
    std::unique_ptr<OnlineService> m_online;  ///< null: no service, or the multiplayer menu was never open
    OnlineService::Status m_online_status;    ///< as last told
    bool m_online_used = false;               ///< in the lobby or a game over the internet since the start
    /// The last from a friend, until a game shows it.
    std::optional<OnlineService::Notice> m_online_hint;
    std::uint64_t m_online_offer_ms = 0;  ///< when the own game was last looked at for the list
    std::optional<bool> m_relay_open;     ///< (host) what the player was told last: others can join, or not now
    std::uint64_t m_relay_lost_ms = 0;    ///< (host) when the player was told that
    bool m_relay_gone = false;            ///< (host) ... and is gone for good, which was said
    /// The slot this computer last played and its token, at the host it was taken in by: joining the
    /// same host again asks for that slot back (MS-4), for as long as the program runs.
    struct Rejoin {
        HostAddress host;
        sim::PlayerId seat = sim::kNoPlayer;
        std::uint64_t token = 0;
    };
    std::optional<Rejoin> m_rejoin;
    /// A game loaded alone that waits for the person to choose their player (player_choice).
    struct PendingLoad {
        LoadedGame game;
        std::filesystem::path path;
        std::optional<sim::Rules> rules;
        std::size_t warnings = 0;
        std::vector<sim::PlayerId> players;      ///< the options, in order
        std::vector<Hud::ChoiceOption> options;  ///< a button per player, then "Cancel"
        bool from_menu = false;                  ///< asked for in the main menu
    };
    std::optional<PendingLoad> m_pending_load;
    std::string m_join_password;             ///< of the game joined last, for joining it again with its packages
    bool m_join_watch = false;               ///< the game joined last only to watch, the same way again
    std::optional<PackageOffer> m_fetching;  ///< the packages the game joined last was asked for
    bool m_reconnecting = false;             ///< told that the connection to the host broke, and not yet back
    bool m_migrating = false;                ///< following a successor, its game not here yet
    std::string m_successor_name;            ///< the one followed
    bool m_left_multiplayer = false;         ///< the end screen shows a multiplayer game whose session was left
    /// The local player's commands: to m_state's simulation, or to m_session while there is one.
    CommandSink m_command_sink;
    std::unique_ptr<net::LanBrowser> m_lan_browser;  ///< while the multiplayer menu looks for games
    std::unique_ptr<net::LanBeacon> m_lan_beacon;    ///< while this computer hosts a game shown on the network
    std::uint64_t m_lan_search_ms = 0;               ///< real time of the last search
    std::uint64_t m_lan_update_ms = 0;               ///< real time of the last look at the answers
    std::optional<HostSetup> m_hosted;               ///< the game this computer hosts
    std::optional<LoadedGame> m_hosted_game;         ///< its scenario or savegame until the start

    /// The map at a scale that is no whole number.
    std::unique_ptr<render::SdlMapCanvas> m_map_canvas;
    /// Day and night over the map (DisplaySettings::day_night).
    std::unique_ptr<render::SdlDayLight> m_day_light;
    /// The lit windows at night (render::WindowLightSource), drawn into it where draw_map drew the map.
    std::unique_ptr<render::SdlMapCanvas> m_light_canvas;
    std::vector<render::DrawCommand> m_light_commands;
    /// Where draw_map drew this frame's map: the canvas's plan, origin and scale.
    render::RenderPlan m_map_plan;
    double m_map_origin_x = 0.0;
    double m_map_origin_y = 0.0;
    double m_map_scale = 1.0;
    /// Rain and snow over the map (DisplaySettings::precipitation), with the scratch of its drops.
    std::unique_ptr<render::SdlWeather> m_weather;
    std::vector<render::ScreenDrop> m_drops;
    std::vector<render::ScreenDrop> m_flakes;
    render::DropMotion m_drop_motion;
    /// The weather's clock (real time, stopped while the game is paused) and the real time it last
    /// moved; the rain and snow shown, eased towards what the weather wants.
    std::uint64_t m_weather_ms = 0;
    std::uint64_t m_weather_real_ms = 0;
    float m_rain_shown = 0.0F;
    float m_snow_shown = 0.0F;
    float m_tropics_in_view = 0.0F;   ///< share of the land on screen on snow-free islands (update_land_in_view)
    float m_tropical_in_view = 0.0F;  ///< the same for those with a dry and a rainy season (render::tropical)
    bool m_drought_in_view = false;   ///< an island on screen has a drought (update_land_in_view)
    float m_storm_shown = 0.0F;       ///< 0 .. 1: how much of a thunderstorm the rain is
    /// The game time the weather last looked for lightning; the last strike's flash (on the
    /// weather's clock) and the thunder still to come after it.
    std::uint64_t m_lightning_checked = 0;
    std::optional<render::Lightning> m_strike;
    std::uint64_t m_strike_ms = 0;
    std::optional<std::uint64_t> m_thunder_due;
    /// Shift+W with the cheats on: the weather as it comes, or always rain, a storm, snow or dry, to
    /// try it.
    enum class WeatherCheat : std::uint8_t { Off, Rain, Storm, Snow, Dry };
    WeatherCheat m_weather_cheat = WeatherCheat::Off;
    /// Shift+N with the cheats on: the hour as it comes, or always day, evening, night or dawn, to
    /// see day and night without waiting for them.
    enum class HourCheat : std::uint8_t { Off, Day, Evening, Night, Dawn };
    HourCheat m_hour_cheat = HourCheat::Off;
    /// Shift+J with the cheats on: the season as it comes, or always one of them, to see each
    /// without waiting a year.
    std::optional<render::Season> m_season_cheat;
    /// The season the zoom levels are made for (render::Season::Summer without seasons).
    render::Season m_preload_season = render::Season::Summer;
    bool m_preload_fade = false;      ///< with the last season's pictures, while it is still replaced
    bool m_preload_blossoms = false;  ///< with the seasons on (render::GraphicsOptions::blossoms)
    bool m_preload_hinted = false;    ///< target peeked from a savegame, not yet adopted into m_state
    /// Per zoom level: the next season's graphics while their pages are uploaded, one per frame.
    struct IncomingGraphics {
        ZoomGraphics level;
        bool seasonal_only = false;  ///< only seasonal pages staged; borrows static palettes from m_graphics
    };
    bool m_software_renderer = false;  ///< SDL draws without a GPU
    /// After a device reset: the game goes on with a black map and the interface until the
    /// background has the zoom level shown, instead of standing still for seconds (FB-11).
    bool m_graphics_reloading = false;
    annokit::platform::MouseCursors m_cursors;  ///< the original's arrow and target
    annokit::platform::MouseCursors::Shape m_cursor_shape = annokit::platform::MouseCursors::Shape::Arrow;
    /// For draw_cursor(), the arrow and the target: their dark and their light pixels, from the hot spot.
    std::array<std::array<std::vector<SDL_FRect>, 2>, 2> m_cursor_pixels;
    /// Season-independent CPU bases and parked GPU renderers (holding only static pages after
    /// drop_other_seasons()), kept so season transitions only rebuild/upload seasonal pages.
    /// Declared before m_graphics / m_incoming so reverse destruction destroys staging renderers
    /// before active renderers and parked static renderers.
    std::array<std::shared_ptr<const render::StaticWorldGraphics>, 3> m_static_graphics;
    std::array<std::unique_ptr<render::SdlSpriteRenderer>, 3> m_static_renderers;
    std::array<std::optional<ZoomGraphics>, 3> m_graphics;
    std::array<std::optional<IncomingGraphics>, 3> m_incoming;
    std::unique_ptr<render::GraphicsPreloader> m_preloader;  ///< the CPU side of the zoom levels

    render::Camera m_camera;
    render::AnimationClock m_clock;
    render::ProductionPhases m_production_phases;  ///< animation phases, presentation only
    StockNotes m_stock_notes;                     ///< "Lager: 3", "Lager voll" rising over the local player's buildings
    std::vector<render::DrawCommand> m_commands;  ///< reused every frame
    std::vector<render::DrawCommand> m_fade_scratch;
    render::DrawListScratch m_draw_scratch;  ///< reused every frame

    /// The editor's document while the editor runs (ADR 0013): it edits m_state's world.
    struct EditorSession {
        editor::Document document;
        std::filesystem::path file;  ///< where Save writes; empty: not saved as Open1602's yet
        std::string source_name;     ///< the name of the file opened (Windows-1252), empty: a new map
        std::string notice;          ///< Windows-1252
        bool notice_error = false;
        EditorPick pick{};                     ///< what the panel's page "Selection" shows
        std::vector<EditorCheckLine> check{};  ///< the check list, made when its page opened
        /// An island being placed: the map's next click puts it down.
        struct Placing {
            enum class Kind : std::uint8_t { New, Move, Copy, NewPlaceholder, MovePlaceholder, MoveShip, CopyShip };
            /// Whether a ship is in hand (`ship`), not an island or a placeholder.
            [[nodiscard]] bool of_ship() const noexcept { return kind == Kind::MoveShip || kind == Kind::CopyShip; }
            std::uint32_t ship = 0;  ///< MoveShip, CopyShip: the ship's id
            Kind kind = Kind::New;
            std::size_t index = 0;                       ///< Move, Copy: the island; MovePlaceholder: the placeholder
            assets::ScenarioPlan::Island placeholder{};  ///< NewPlaceholder, MovePlaceholder
            std::optional<sim::WorldIsland> island;      ///< New: the island made
            std::uint32_t width = 0;
            std::uint32_t height = 0;
            EditorPanel::Page page = EditorPanel::Page::Islands;  ///< leaving it puts the island back
        };
        std::optional<Placing> placing{};
        /// The land unit whose patrol the map's next click sets (the page "Selection").
        std::optional<std::uint32_t> patrol_for{};
        EditorTerrain terrain{};  ///< the terrain tools' settings
        /// A stroke of the brush being drawn, where it laid last and the last piece of several
        /// tiles laid (its world tile).
        std::unique_ptr<editor::TerrainStroke> stroke{};
        /// What the stroke did before it made room for its land, and the room made: one step with it.
        std::vector<std::unique_ptr<editor::Operation>> stroke_steps{};
        std::optional<std::pair<std::int64_t, std::int64_t>> stroke_at{};
        bool stroke_erases = false;  ///< the stroke drawn with the right button: land and water swapped
        std::optional<std::pair<std::int64_t, std::int64_t>> stroke_large{};
        std::uint64_t strokes = 0;  ///< strokes drawn, for the random fill's pieces
        /// The terrain selected (tool Select): the island and its tiles x0..x1, y0..y1; the world
        /// tile the drag began at; the copy (the clipboard).
        struct TerrainSelection {
            std::uint16_t island = 0;
            std::uint32_t x0 = 0;
            std::uint32_t y0 = 0;
            std::uint32_t x1 = 0;
            std::uint32_t y1 = 0;
        };
        std::optional<TerrainSelection> selection{};
        std::optional<std::pair<std::int64_t, std::int64_t>> select_from{};
        editor::TerrainClip clip{};
        bool paste_refused = false;  ///< the preview: a click where the mouse is would be refused
        EditorObjects objects{};     ///< the buildings' tools' settings
        /// What a drag of the page "Buildings" placed so far (done already), and where it placed last.
        std::vector<std::unique_ptr<editor::Operation>> object_steps{};
        std::optional<std::pair<std::int64_t, std::int64_t>> object_at{};
        bool object_drag = false;
        bool claim_take = false;  ///< the tool Territory's stroke takes land back (the right button)
        /// Where the drag began: with Shift held the drag places along a straight row from there.
        std::optional<std::pair<std::int64_t, std::int64_t>> object_from{};
        /// A wall dragged with Ctrl: on the owner's beach tiles from object_from to object_at (coast_walls()).
        bool object_coast = false;
        std::vector<EditorRecent> recent_objects{};  ///< the objects placed lately, the last first
        /// The dice preview (the page "Random elements"): the document's world with its plan while
        /// the map shows a roll of it, and the rolls made since the preview began.
        std::optional<sim::World> preview_plan{};
        std::uint32_t preview_rolls = 0;
        /// The views kept with Ctrl and a digit, for this session.
        std::array<std::optional<render::Camera>, 10> bookmarks{};  ///< the keys 1..9, 0
        /// A savegame opened as such (from the list of savegames): its slot, which Save writes
        /// back as a savegame marked as changed. Nothing for a scenario or a new map.
        std::optional<std::size_t> slot{};
        /// The marker selected (the page "Markers"), and the drag that makes a new one: where it
        /// began and where the mouse is.
        std::optional<std::size_t> marker{};
        std::optional<std::pair<std::int64_t, std::int64_t>> marker_from{};
        std::optional<std::pair<std::int64_t, std::int64_t>> marker_to{};
        /// The file the scenario's script was loaded from, for "Reload"; empty: none.
        std::filesystem::path script_file{};
        /// The package and the scenario's name the document is a scenario of (saved there, or
        /// opened from its folder maps): Save writes it there again. Empty: none.
        std::string package{};
        std::string package_scenario{};
        render::Season season = render::Season::Summer;  ///< the map is shown in; not saved
    };
    std::optional<EditorSession> m_editor;
    /// The building in hand at the tile under the mouse: where a click puts it and whether it fits.
    /// Several places of a frame ask, and finding a coast tries up to 200 places.
    struct EditorHover {
        std::pair<std::int64_t, std::int64_t> tile;
        std::optional<sim::BuildOrder> order;  ///< nothing: not on an island, or nobody to build for
        sim::BuildPlan plan;
    };
    mutable std::optional<EditorHover> m_editor_hover;  ///< of this frame
    [[nodiscard]] const EditorHover& editor_object_hover(std::int64_t x, std::int64_t y) const;
    /// What editor_look_at_disk() found.
    struct EditorDisk {
        std::optional<EditorPanel::Page> page;
        std::uint64_t at_ms = 0;
        std::vector<std::string> own_names;  ///< EditorModel::own_names
        bool script_there = false;           ///< the script's file can be read again
        /// The maps in the folders of the packages ("<package>:<name>"), listed as scenarios or not.
        std::vector<std::string> package_maps;
    };
    EditorDisk m_editor_disk;
    /// The script last checked and what is wrong with it (EditorModel::script_problem).
    mutable std::optional<std::pair<std::string, std::string>> m_editor_script_checked;
    /// The editor aside while a test game of its map runs: its world (view only), its document,
    /// the view and the source the editor had.
    struct TestPlay {
        std::unique_ptr<GameState> state;
        EditorSession editor;
        render::Camera camera;
        std::filesystem::path source;
        std::vector<assets::ContentPackage> packages;  ///< whose tables the editor's world has
        bool running = true;                           ///< the game is the test game (not one loaded since)
    };
    std::optional<TestPlay> m_test_play;
    std::uint64_t m_editor_recovery_ms = 0;     ///< real time of the last recovery written; 0: none yet
    std::uint64_t m_editor_recovery_state = 0;  ///< the history's state it holds
    std::future<annokit::core::Status> m_editor_recovery_job;
    bool m_editor_recovery_written = false;  ///< written for the document open now
    /// A request of the editor waiting for the answer to "discard the changes?".
    std::optional<EditorRequest> m_editor_pending;
    /// The files of the page "Open", in the order of the panel's list.
    std::vector<std::filesystem::path> m_editor_files;
    std::vector<EditorFile> m_editor_file_rows;
    EditorNewMap m_editor_new;  ///< the settings of the last new map
    bool m_running = true;
    bool m_show_owners = false;          ///< ownership overlay (key O)
    bool m_show_island_numbers = false;  ///< the islands' numbers over the map (editor)
    bool m_show_fps = false;             ///< the frame rate in the map's corner (Ctrl+F)
    bool m_show_coordinates = false;     ///< the tile under the mouse in the map's corner (Ctrl+K)
    bool m_show_unit_arms = false;       ///< coats of arms over the own land units (M)
    bool m_show_fertility = false;       ///< fertility view (Ctrl+B): the build tool's or selected farm's crop
    double m_fps = 0.0;                  ///< frames a second, measured for the title
    bool m_quit_pending = false;         ///< "Ende" waits for the answer to its question
    bool m_leave_pending = false;        ///< the host's "Leave" waits for the answer to its question
    std::unique_ptr<Updater> m_updater;  ///< the menu "Updates"; null in runs without the menu
    /// Which question of the updates waits for its answer.
    enum class UpdateQuestion : std::uint8_t { None, CheckAtStart, Offer };
    UpdateQuestion m_update_question = UpdateQuestion::None;
    bool m_update_offered = false;  ///< the newer version found at the start was offered once
    std::string m_update_notice;    ///< what the last action of the screen "Updates" did
    std::optional<Restart> m_restart;
    /// Which question about the installation waits for its answer.
    enum class InstallationQuestion : std::uint8_t { None, UseFolder, ChooseAgain, Language };
    InstallationQuestion m_installation_question = InstallationQuestion::None;
    std::shared_ptr<FolderPick> m_folder_pick;                ///< the folder dialog while it is open
    std::filesystem::path m_folder_tried;                     ///< where the folder dialog starts again
    std::optional<assets::GameDirectory> m_new_installation;  ///< waits for "Restart now"
    std::vector<std::string> m_language_options;              ///< of the question for the language
    AppSettings m_app_settings;                               ///< settings.cfg in the user's data folder
    SaveSlots m_slots;                                        ///< names of the savegames of the panel DISK
    std::uint64_t m_slots_revision = 0;                       ///< counts the changes of m_slots
    std::uint64_t m_slots_shown = 0;                          ///< the revision the menu has
    const MainMenu* m_slots_menu = nullptr;                   ///< the menu that has it
    std::size_t m_sprites_drawn = 0;
    std::size_t m_batches_drawn = 0;  ///< draw calls of the map's sprites in the last frame (FB-7)
    BuildTool m_tool;
    std::optional<TemplateStore> m_templates;  ///< made on first use (template_store)
    /// Until then a note in the status line goes before what the build tool would do (a template saved).
    std::uint64_t m_notice_over_tool_until = 0;
    static constexpr std::uint64_t kNoticeOverToolMs = 3000;
    std::string m_tool_status;          ///< what the build tool would do at the mouse
    bool m_tool_short_of_wood = false;  ///< ... and that it lacks wood for it (the tutorial's bubble)
    std::size_t m_load_problems = 0;    ///< of the game loaded last (report_load_problems)
    struct ScreenshotRequest {
        std::filesystem::path path;
        bool notify = false;  ///< say in the status line how it went (F12)
    };
    std::optional<ScreenshotRequest> m_screenshot;  ///< read in the next present()
    std::optional<std::string> m_screenshot_error;  ///< why the last one failed
    struct ScreenshotJob {
        ScreenshotRequest request;
        std::future<annokit::core::Status> written;
    };
    std::optional<ScreenshotJob> m_screenshot_job;
    std::unique_ptr<MapPicture> m_map_picture;    ///< being drawn (after m_graphics and the window)
    bool m_map_picture_wanted = false;            ///< taken after the next frame
    std::vector<render::EffectFigure> m_effects;  ///< volcano fire, lava, fights, scenery of this frame
    render::Ambient m_ambient;                    ///< life in the picture, no part of the game
    render::CombatEffects m_combat;               ///< hits, cannon smoke and wrecks, only a picture
    std::unique_ptr<GameSound> m_sound;           ///< effects, voices and music (after the window)
    std::unique_ptr<Hud> m_hud;                   ///< panel and status bar (after the window), may be null
    /// Mouse and keys on the map, the selection (after the window, the sound and the panel).
    std::unique_ptr<MapInput> m_input;
    GamepadInput m_gamepad;                      ///< controllers as mouse and keys (gamepad.hpp)
    bool m_controller = false;                   ///< one is connected, as the settings window shows it
    bool m_between_steps = false;                ///< the game is whole: on_background() may keep it
    TouchInput m_touch;                          ///< fingers as the mouse (touch_gestures.hpp)
    bool m_plan_possible = false;                ///< something of the build preview can be built (this frame)
    std::vector<render::TileMark> m_tile_marks;  ///< red ground under what cannot be built, a dragged field
    render::SpriteTints m_sprite_tints;          ///< the blueprints and the blueprint preview, this frame
    render::SpriteTints m_sprite_checker;        ///< buildings being placed or moved, this frame
    render::GhostCells m_ghost_cells;            ///< what the demolish tool would remove, this frame
    render::TileLighting m_lighting;             ///< tiles drawn darker this frame
    render::MapVeil m_veil;                      ///< the darkness over the unexplored map
    /// The circles of the clicked building (catchment_circles), kept while the selection and the
    /// buildings stay the same: for a type without production entries (towers) they come from a
    /// search of the whole island.
    struct CircleCache {
        Selection clicked;
        bool same_type = false;
        std::uint64_t construction = 0;
        std::optional<CatchmentCircles> circles;
        bool valid = false;
    };
    mutable CircleCache m_circle_cache;
    /// public_coverage() of the last frame that asked for it, and for what.
    struct CoverageCache {
        const assets::BuildingType* type = nullptr;
        std::uint16_t island = 0;
        sim::PlayerId player = sim::kNoPlayer;
        std::optional<sim::TilePos> moved_from;
        std::uint64_t construction = 0;
        std::vector<sim::Catchment> areas;
    };
    mutable CoverageCache m_coverage_cache;
    std::uint64_t m_construction_serial = 0;       ///< counts the frames in which buildings came or went
    std::optional<sim::BuildBill> m_pending_bill;  ///< costs of the order the build tool shows
    /// The city that order builds in (island, city): the resource bar shows its goods even where
    /// the mouse lies outside it.
    std::optional<std::pair<std::uint16_t, std::uint8_t>> m_pending_city;
    sim::PlayerFigures m_player_figures;  ///< the info panel's figures, refreshed once a second
    std::int64_t m_player_points = 0;     ///< the info panel's "Punkte", refreshed with them
    std::uint64_t m_figures_ms = 0;
    /// The status line under the mouse, worked out when the mouse moves or 10 times a second
    /// (FB-1: it picks the unit under the mouse).
    std::string m_tile_status;
    render::TileBox m_drawn_tiles;  ///< drawn_tiles() of the last frame (FB-9, FB-10)
    std::uint64_t m_tile_status_ms = 0;
    std::pair<double, double> m_tile_status_mouse{-1.0, -1.0};
    /// The videos (after the window and the sound); plays none without videos.
    std::unique_ptr<VideoController> m_video;
};

}  // namespace o1602::app
