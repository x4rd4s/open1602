// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer: the settings and what they change: display, sound, language.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>

#include "map_viewer.hpp"

#include "annokit/core/file.hpp"

#include "o1602/assets/text_table.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

void write_settings_file(const std::filesystem::path& path, const std::string& text) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    const auto* data = reinterpret_cast<const std::uint8_t*>(text.data());
    if (auto status = annokit::core::write_file_atomic(path, std::span<const std::uint8_t>(data, text.size()));
        !status) {
        std::fprintf(stderr, "settings: %s\n", status.error().message.c_str());
        return;
    }
    // It may hold the sign-in to the online service: nobody else on this computer needs to read it.
    std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, ec);
}

}  // namespace

void MapViewer::toggle_fullscreen() {
    DisplaySettings display = m_app_settings.display;
    display.fullscreen = !m_window->fullscreen();
    apply_display(display);
    refresh_display();
}

void MapViewer::refresh_display() {
    if (m_hud && m_hud->display_open()) {
        m_hud->refresh_display(display_model());
    }
}

void MapViewer::toggle_pad_mouse() {
    m_app_settings.display.pad_mouse = !m_app_settings.display.pad_mouse;
    save_settings();
    refresh_display();
    if (m_hud) {
        m_hud->close_quick_build();  // the stick aims in it with the one, and moves the pointer with the other
    }
    notify(ui::tr(m_app_settings.display.pad_mouse ? "notice.pad_mouse_on" : "notice.pad_mouse_off"),
           "controller as a mouse switched");
}

DisplayModel MapViewer::display_model() const {
    DisplayModel model;
    model.settings = m_app_settings.display;
    model.audio = m_app_settings.audio;
    m_window->window_size(model.window.width, model.window.height);
    std::int32_t uw = 0;
    std::int32_t uh = 0;
    m_window->usable_area(uw, uh);
    model.sizes = window_sizes_for(uw, uh);
    model.controller = m_gamepad.controller();
    model.in_game = m_hud && !m_hud->menu_active() && !m_hud->editing();
    model.multiplayer = m_session != nullptr;
    model.quick_quit = quick_quit();
    model.game_folder = annokit::core::path_to_utf8(m_game.root());
    model.folder_fixed = m_options.game_folder_fixed;
    model.language = ui::current_language();
    if (m_options.language.empty() && m_game.language_installation().empty()) {
        model.languages = m_game.languages();
    }
    model.installation_changeable = installation_changeable();
    return model;
}

void MapViewer::remember_window_size() {
    if (nothing_shown()) {
        return;  // minimised: the size it comes back with counts
    }
    if (m_hud) {
        WindowSize size;
        m_window->window_size(size.width, size.height);
        m_hud->set_display_window(size);
    }
    // Only a window the player sized: not full screen, not maximised (it comes back as it was).
    if (m_window->fullscreen() || m_window->maximized()) {
        return;
    }
    m_window->window_size(m_app_settings.display.window_width, m_app_settings.display.window_height);
}

void MapViewer::apply_display(const DisplaySettings& display) {
    const DisplaySettings before = m_app_settings.display;
    m_app_settings.display = display;
    if (display.fullscreen != m_window->fullscreen()) {
        m_window->set_fullscreen(display.fullscreen);
    }
    if (!display.fullscreen && display.window_width > 0 && display.window_height > 0 &&
        (display.window_width != before.window_width || display.window_height != before.window_height)) {
        m_window->set_window_size(display.window_width, display.window_height);
    }
    if (display.vsync != before.vsync) {
        m_window->set_vsync(display.vsync);
    }
    if (m_hud) {
        m_hud->set_goods_trend(display.goods_trend);
    }
    if (m_sound) {
        m_sound->set_offscreen_orders(display.offscreen_orders);
    }
    if (display.classic_graphics != before.classic_graphics || display.day_night != before.day_night ||
        display.indexed_textures != before.indexed_textures) {
        // The dithered sheets, lit windows and texture format are baked into the static pages.
        reload_graphics();
    } else if (display.seasons != before.seasons) {
        drop_other_seasons();
    }
    if (display.free_zoom != before.free_zoom) {
        m_zoom_target = 0.0;
        if (!display.free_zoom) {
            // Back to the original's levels: the current level at the screen's whole pixel scale.
            std::int32_t w = 0;
            std::int32_t h = 0;
            m_window->output_size(w, h);
            m_camera.set_scale(m_display_pixel_scale, w / 2.0, h / 2.0);
        }
    }
    // The window's size and full screen arrive as events (the layout follows them); the
    // interface's size is laid out now.
    lay_out();
    if (m_hud) {
        m_hud->options_model().fullscreen = display.fullscreen;
    }
    save_settings();
}

void MapViewer::load_options() {
    // Defaults: the sounds as GameSound took them (the original's Game.dat, read only).
    if (m_sound) {
        m_app_settings.audio = m_sound->settings();
    }
    std::string file;
    if (auto bytes = annokit::core::read_file(data_folder() / "settings.cfg")) {
        file.assign(reinterpret_cast<const char*>(bytes->data()), bytes->size());
        m_app_settings = parse_settings(file, m_app_settings);
        // What the command line switched off stays off for this run only: GameSound applies it,
        // the settings keep the player's choice (a --no-sound run once saved sound as off).
        if (m_sound) {
            m_sound->set_settings(m_app_settings.audio);
            m_sound->set_offscreen_orders(m_app_settings.display.offscreen_orders);
        }
    }
    apply_language();
    if (!file.empty()) {
        m_app_settings.player_name = parse_settings(file, {}).player_name;  // in the language's code page
    }
    m_ambient.set_config(ambient_config());
    if (auto bytes = annokit::core::read_file(save_folder() / "slots.cfg")) {
        m_slots = parse_slots(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
    }
    find_last_game(m_slots, save_folder());
    read_slot_meta(m_slots, save_folder());
    ++m_slots_revision;
    if (!m_hud) {
        return;
    }
    m_hud->set_goods_trend(m_app_settings.display.goods_trend);
    OptionsModel& model = m_hud->options_model();
    model.audio = m_app_settings.audio;
    model.mission_window = m_app_settings.mission_window;
    model.tracks = m_sound ? m_sound->tracks() : std::vector<std::string>{};
    model.slot_names = m_slots.names;
    model.slot_humans = m_slots.humans;
    model.slot_details = slot_details(m_slots);
    model.reserved_slots = kLastGameSlot + 1;
    if (MainMenu* menu = m_hud->menu()) {
        menu->set_slots(m_slots);
        menu->set_score_folder(data_folder() / "scores");
        menu->set_progress_file(data_folder() / "progress.cfg");
        menu->set_own_scenario_folder(own_scenario_folder());
        menu->set_name(m_app_settings.player_name);
        menu->set_endless_setup(m_app_settings.endless);
        menu->set_scenario_setup(m_app_settings.scenario);
        menu->set_preview_maker(preview_maker(false));
        menu->set_map_reader([this](const std::filesystem::path& map) { return scenario_map(map); });
        menu->set_package_scenarios(m_package_scenarios, m_package_campaigns);
        menu->set_tutorial_chapter(m_app_settings.tutorial_chapter);
    }
    if (MultiplayerMenu* multiplayer = m_hud->multiplayer()) {
        multiplayer->set_preview_maker(preview_maker(true));
        multiplayer->set_map_reader([this](const std::filesystem::path& map) { return scenario_map(map); });
    }
}

void MapViewer::apply_language() {
    std::string code = m_options.language;
    if (code.empty() && m_app_settings.language != "auto") {
        code = m_app_settings.language;
    }
    if (code.empty()) {
        const auto texts = assets::TextTable::load(m_game);
        code = ui::installation_language(m_game, texts ? &texts.value() : nullptr);
    }
    const std::string name = ui::to_utf8(m_app_settings.player_name);
    ui::set_language(code, data_folder() / "locale", m_locale_packages);
    m_app_settings.player_name = ui::from_utf8(name);  // the other language may have another code page
    m_language_applied = true;
    std::fprintf(stderr, "language: %s\n", ui::current_language().c_str());
}

void MapViewer::remember_player_id(std::uint64_t id) {
    const std::filesystem::path path = data_folder() / "settings.cfg";
    std::string text;
    if (auto bytes = annokit::core::read_file(path)) {
        text.assign(reinterpret_cast<const char*>(bytes->data()), bytes->size());
    }
    text = set_setting_line(text, "player_id", player_id_text(id));
    write_settings_file(path, text);
}

void MapViewer::save_settings() {
    const std::string text = write_settings(m_app_settings);
    const std::filesystem::path path = data_folder() / "settings.cfg";
    write_settings_file(path, text);
}

render::Ambient::Config MapViewer::ambient_config() const {
    render::Ambient::Config config;
    config.sea_interval_ms = static_cast<std::uint32_t>(std::max(m_app_settings.sea_creatures_every, 0)) * 1000U;
    return config;
}

void MapViewer::apply_sound_option(const OptionsEvent& e) {
    if (e.kind == OptionsEvent::Kind::Audio) {
        OptionsModel& model = m_hud->options_model();
        m_app_settings.audio = model.audio;
        if (m_sound) {
            m_sound->set_settings(model.audio);
        }
        if (e.value != 0) {
            return;  // a volume slider is still held: heard now, saved when let go
        }
        if (m_sound) {
            model.tracks = m_sound->tracks();
        }
        save_settings();
    } else if (e.kind == OptionsEvent::Kind::PlayTrack && m_sound) {
        m_sound->play_track(e.text);
    } else if (e.kind == OptionsEvent::Kind::TestEffects && m_sound) {
        m_sound->test_effects();
    }
}

void MapViewer::apply_options() {
    if (!m_hud) {
        return;
    }
    OptionsModel& model = m_hud->options_model();
    if (m_sound) {
        model.playing = m_sound->playing();
    }
    model.fullscreen = m_app_settings.display.fullscreen;
    model.multiplayer = m_session != nullptr;  // no "Laden" in a multiplayer game
    model.quick_quit = quick_quit();
    if (const auto display = m_hud->take_display_change()) {
        apply_display(*display);
    }
    if (m_input) {
        m_input->update_key_settings();
    }
    for (const OptionsEvent& e : m_hud->take_option_events()) {
        switch (e.kind) {
            case OptionsEvent::Kind::Save: {
                const std::string name =
                    e.text.empty() ? ui::tr("save.default_name", {std::to_string(e.value + 1)}) : e.text;
                if (e.value == kLastGameSlot) {
                    break;  // kept by "Ende" alone
                }
                const auto status = save_slot(e.value, name);
                if (!status) {
                    m_events.notify(ui::tr("notice.save_failed", {ui::error_text(status.error(), "save")}),
                                    "notice.save_failed", annokit::platform::ticks_ms());
                    break;
                }
                if (e.then_quit) {
                    // lastgame too: "Spiel fortsetzen" goes on from here, not from an older autosave.
                    keep_last_game();
                    leave_game();
                    break;
                }
                // The voice confirms it (voice 0x79, 2: files 121 or 123).
                m_sound->speak(121, 2);
                // As the original: after saving, the info mode.
                if (const auto a = m_hud->set_mode(Hud::kModeInfo)) {
                    apply_hud(*a);
                }
                break;
            }
            case OptionsEvent::Kind::Load: {
                const std::filesystem::path path = slot_file(save_folder(), e.value);
                std::error_code ec;
                if (!std::filesystem::exists(path, ec)) {
                    std::fprintf(stderr, "load: slot %zu is empty\n", e.value + 1);
                    break;
                }
                if (const auto status = load_game(path); !status) {
                    m_events.notify(ui::tr("notice.load_failed", {ui::error_text(status.error(), "load")}),
                                    "notice.load_failed", annokit::platform::ticks_ms());
                } else {
                    std::fprintf(stderr, "game loaded: %s\n", annokit::core::path_to_utf8(path).c_str());
                }
                break;
            }
            case OptionsEvent::Kind::Quit:
                // A click leaves at once, as in the original; held, it offers the other ways.
                m_quit_pending = true;
                if (const bool test = m_test_play && m_test_play->running;
                    test ? !m_options.confirm : quick_quit() && e.value == 0) {
                    Hud::Action yes{Hud::Action::Kind::Answer};
                    yes.step = test ? 1 : static_cast<std::int32_t>(QuitChoice::KeepAsLastGame);
                    apply_hud(yes);
                } else if (test) {
                    m_hud->ask(ui::tr("dialog.quit_test_game"));
                } else {
                    // In the order of QuitChoice.
                    m_hud->ask_choice(ui::tr("dialog.quit_game"),
                                      {Hud::ChoiceOption{ui::tr("dialog.quit_game.last_game"), std::nullopt},
                                       Hud::ChoiceOption{ui::tr("dialog.quit_game.slot"), std::nullopt},
                                       Hud::ChoiceOption{ui::tr("dialog.quit_game.discard"), std::nullopt},
                                       Hud::ChoiceOption{ui::tr("dialog.quit_game.stay"), std::nullopt}},
                                      static_cast<std::size_t>(QuitChoice::Stay));
                }
                break;
            case OptionsEvent::Kind::Fullscreen: {
                // The original's three resolutions became window and full screen (and the window
                // "Einstellungen" for the rest).
                DisplaySettings display = m_app_settings.display;
                display.fullscreen = e.value != 0;
                apply_display(display);
                break;
            }
            case OptionsEvent::Kind::Display:
                m_hud->open_display(display_model());
                break;
            case OptionsEvent::Kind::Audio:
            case OptionsEvent::Kind::PlayTrack:
            case OptionsEvent::Kind::TestEffects:
                apply_sound_option(e);
                break;
            case OptionsEvent::Kind::MissionWindow:
                m_app_settings.mission_window = model.mission_window;
                save_settings();
                break;
        }
    }
}

}  // namespace o1602::app
