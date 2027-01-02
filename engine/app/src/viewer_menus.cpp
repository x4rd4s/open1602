// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer: what the player chose in the interface, the menus and the windows for blueprints and templates.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "endless_setup.hpp"
#include "map_viewer.hpp"

#include "o1602/assets/data_fixes.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/ui/build_menu.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

void MapViewer::open_game_menu() {
    if (m_hud) {
        m_hud->open_display(display_model());
    }
}

void MapViewer::apply_hud(const Hud::Action& action) {
    const ui::Rect view = m_hud->game_view();
    const double cx = view.w / 2.0;
    const double cy = view.h / 2.0;
    switch (action.kind) {
        case Hud::Action::Kind::RotateLeft:
            m_camera.set_rotation(static_cast<std::uint8_t>(m_camera.view().rotation + 3), cx, cy);
            break;
        case Hud::Action::Kind::RotateRight:
            m_camera.set_rotation(static_cast<std::uint8_t>(m_camera.view().rotation + 1), cx, cy);
            break;
        case Hud::Action::Kind::ZoomIn:
            zoom_by(-kKeyZoomSteps, cx, cy);
            break;
        case Hud::Action::Kind::ZoomOut:
            zoom_by(kKeyZoomSteps, cx, cy);
            break;
        case Hud::Action::Kind::Minimap:
        case Hud::Action::Kind::Message:
            m_camera.center_on(render::TilePos{static_cast<std::uint32_t>(std::max(0.0, action.tile_x)),
                                               static_cast<std::uint32_t>(std::max(0.0, action.tile_y))});
            break;
        case Hud::Action::Kind::Rating:
            // "Bewertung" (INFO.GAD 57028): the score sheets while the game stands still. Open1602:
            // a spectator's and a multiplayer game's go on behind them, every player's to choose.
            show_end_screen(local_outcome(), true, m_session != nullptr || m_local_player == sim::kNoPlayer);
            m_rating_ms = annokit::platform::ticks_ms();
            break;
        case Hud::Action::Kind::SelectShip:
            // The ship list: look at the ship and select it.
            m_camera.center_on(render::TilePos{static_cast<std::uint32_t>(std::max(0.0, action.tile_x)),
                                               static_cast<std::uint32_t>(std::max(0.0, action.tile_y))});
            if (m_state->world.ship(action.ship) != nullptr) {
                m_input->units().select(m_state->world, ui::UnitRef{ui::UnitRef::Kind::Ship, action.ship});
                m_input->selection_changed(false);
            }
            break;
        case Hud::Action::Kind::Build:
            if (m_tool.select(action.building)) {
                m_tool.set_mode(BuildTool::Mode::Build);
                m_input->drop_units();
            } else {
                m_tool.set_mode(BuildTool::Mode::Off);  // not the building picked before
            }
            break;
        case Hud::Action::Kind::Demolish:
            m_tool.set_mode(BuildTool::Mode::Demolish);
            m_input->drop_units();
            break;
        case Hud::Action::Kind::Copy:
            m_tool.set_mode(BuildTool::Mode::Copy);
            m_input->drop_units();
            break;
        case Hud::Action::Kind::Move:
            m_tool.set_mode(BuildTool::Mode::Move);
            m_input->drop_units();
            break;
        case Hud::Action::Kind::Pipette:
            m_tool.set_mode(BuildTool::Mode::Pipette);
            m_input->drop_units();
            break;
        case Hud::Action::Kind::Templates:
            // The tools' pop-up: the copy tool, waiting for a piece or a template from the list.
            m_tool.set_mode(BuildTool::Mode::Copy);
            m_input->drop_units();
            open_templates();
            break;
        case Hud::Action::Kind::Template:
            take_template(action.index);
            break;
        case Hud::Action::Kind::Blueprint:
            // The switch in the tools' pop-up: the build menu went back to what is in hand.
            m_input->toggle_blueprint();
            if (const auto rearm = m_hud->set_mode(Hud::kModeBuild)) {
                apply_hud(*rearm);
            }
            break;
        case Hud::Action::Kind::TurnBuilding:
            m_tool.rotate(action.step);
            break;
        case Hud::Action::Kind::ToolOff:
            m_tool.set_mode(BuildTool::Mode::Off);
            break;
        case Hud::Action::Kind::OrientToRoad:
            m_tool.set_orient_to_road(action.step != 0);
            break;
        case Hud::Action::Kind::Answer:
            if (answer_update_question(action.step) || answer_installation_question(action.step)) {
                break;
            }
            if (auto pending = std::exchange(m_editor_pending, std::nullopt)) {
                // "Discard the changes?" of the editor.
                if (action.step == 0) {
                    if (pending->kind == EditorRequest::Kind::Recover) {
                        drop_editor_recovery();  // not wanted
                    }
                    break;
                }
                if (pending->kind == EditorRequest::Kind::Close && pending->name == "quit") {
                    drop_editor_recovery();
                    std::fprintf(stderr, "quit: the key for quitting (Ctrl+Q), the editor's changes discarded\n");
                    m_running = false;
                    break;
                }
                editor_request(*pending, true);
                break;
            }
            if (std::exchange(m_leave_pending, false)) {
                if (action.step != 0) {
                    leave_session();
                }
                break;
            }
            if (std::exchange(m_quit_pending, false)) {
                const bool in_menu = m_hud && m_hud->menu_active();
                if (in_menu || (m_test_play && m_test_play->running)) {
                    if (action.step == 0) {
                        break;
                    }
                    if (in_menu) {
                        std::fprintf(stderr, "quit: \"Beenden\" in the main menu\n");
                        m_running = false;
                    } else {
                        editor_end_test_play();  // a test game is not kept: back to the editor
                    }
                    break;
                }
                answer_quit_game(static_cast<QuitChoice>(action.step));
                break;
            }
            if (m_pending_load) {
                finish_pending_load(static_cast<std::size_t>(std::max(action.step, 0)));
                break;
            }
            // The question before scuttling, disbanding or war.
            m_input->answer(action.step != 0);
            break;
        case Hud::Action::Kind::EndTutorial: {
            // „Einführungsspiel beenden“: the voice stops, the next chapter is kept in
            // the settings and starts at once; after the last one the main menu, at chapter 0 again.
            if (m_sound) {
                m_sound->stop_voices();
            }
            const auto next = Tutorial::next_chapter(static_cast<std::uint8_t>(action.step));
            m_app_settings.tutorial_chapter = next.value_or(0);
            save_settings();
            MainMenu* menu = m_hud->menu();
            if (menu != nullptr) {
                menu->set_tutorial_chapter(m_app_settings.tutorial_chapter);
            }
            if (next && menu != nullptr) {
                const std::filesystem::path path = menu->tutorial_file(*next);
                const annokit::core::Status status = path.empty()
                                                         ? annokit::core::Status(annokit::core::make_error(
                                                               annokit::core::ErrorCode::NotFound, "no such chapter"))
                                                         : load_game(path, nullptr, std::nullopt, true);
                if (status) {
                    break;
                }
                std::fprintf(stderr, "tutorial: %s\n", status.error().message.c_str());
            }
            m_events.drop_end_screen();
            if (menu != nullptr) {
                m_hud->open_menu();
            } else {
                m_running = false;
            }
            break;
        }
        case Hud::Action::Kind::FoundKontor:
            if (m_tool.select_kontor(action.ship)) {
                m_tool.set_mode(BuildTool::Mode::Build);
                if (const assets::BuildingType* kontor = m_tool.selected()) {
                    m_hud->found_kontor(action.ship, kontor->id);
                }
            }
            break;
    }
}

void MapViewer::apply_menu() {
    if (m_hud && m_hud->end_screen_active()) {
        if (const auto choice = m_hud->take_end_choice()) {
            m_hud->close_end_screen(*choice);
            const bool multiplayer = std::exchange(m_left_multiplayer, false) || m_session != nullptr;
            // A test game of the editor's map ends back in the editor, as its quit key does.
            if (*choice != EndScreen::Choice::Resume && m_test_play && m_test_play->running) {
                editor_end_test_play();
                return;
            }
            // To the menus: out of a multiplayer game too, as "Ende" in the settings does, and
            // without the game's voice messages.
            if (*choice != EndScreen::Choice::Resume && m_session) {
                end_session();
            }
            if (*choice != EndScreen::Choice::Resume && m_sound) {
                m_sound->stop_voices();
            }
            // "Neues Spiel": where the next game of the same kind is chosen.
            if (*choice == EndScreen::Choice::NewGame && m_hud->menu() != nullptr) {
                if (multiplayer) {
                    open_multiplayer_menu();
                } else {
                    m_hud->menu()->open_scenarios();
                }
            }
        }
        return;
    }
    MainMenu* menu = m_hud ? m_hud->menu() : nullptr;
    if (menu == nullptr) {
        return;
    }
    apply_updates(*menu);
    if (m_hud->multiplayer_open()) {
        apply_multiplayer_menu();
        return;
    }
    if (const auto display = m_hud->take_display_change()) {
        apply_display(*display);  // the window "Einstellungen" over the main menu
    }
    apply_installation();
    for (const OptionsEvent& e : m_hud->take_option_events()) {
        apply_sound_option(e);  // its tab "Sound"; without a game the others have nothing to act on
    }
    if (m_input) {
        m_input->update_key_settings();
    }
    // Only when they changed: a copy of thousands of names each frame costs (FB-15).
    if (menu != m_slots_menu || m_slots_shown != m_slots_revision) {
        menu->set_slots(m_slots);
        m_slots_menu = menu;
        m_slots_shown = m_slots_revision;
    }
    for (const MenuEvent& e : m_hud->take_menu_events()) {
        annokit::core::Status started =
            annokit::core::make_error(annokit::core::ErrorCode::NotFound, "nothing started");
        switch (e.kind) {
            case MenuEvent::Kind::Quit:
                // The original quits at once (U-036).
                m_quit_pending = true;
                if (m_options.confirm) {
                    m_hud->ask(ui::tr("dialog.quit_anno"));
                } else {
                    Hud::Action yes{Hud::Action::Kind::Answer};
                    yes.step = 1;
                    apply_hud(yes);
                }
                continue;
            case MenuEvent::Kind::Credits:
                m_video->request(10, 0, false, false, true);
                continue;
            case MenuEvent::Kind::Intro:
                m_video->request(58, 0, false, true);
                continue;
            case MenuEvent::Kind::Multiplayer:
                open_multiplayer_menu();
                return;  // the rest belongs to the main menu, which is gone
            case MenuEvent::Kind::NewEndless: {
                const EndlessSetup setup = e.setup.value_or(m_app_settings.endless);
                started = start_endless(e.level, e.banner, e.name, setup);
                if (started && !(setup == m_app_settings.endless)) {
                    m_app_settings.endless = setup;
                    save_settings();
                }
                break;
            }
            case MenuEvent::Kind::Scenario:
                if (e.tutorial_chapter) {
                    // The chapter is a setting, as the original's "Tutornr": the game reads it.
                    m_app_settings.tutorial_chapter = *e.tutorial_chapter;
                    save_settings();
                    menu->set_tutorial_chapter(*e.tutorial_chapter);
                }
                started = e.package_scenario.empty()
                              ? load_game(e.path, e.setup ? &*e.setup : nullptr, e.scenario_banner, true)
                              : start_package_scenario(e.package_scenario, e.setup ? &*e.setup : nullptr,
                                                       e.package_campaign, e.level, e.scenario_banner);
                if (started && e.setup && !e.scenario_rules && !(*e.setup == m_app_settings.scenario)) {
                    m_app_settings.scenario = *e.setup;
                    save_settings();
                }
                if (started && !e.name.empty()) {
                    // The stored name goes to the human.
                    m_command_sink.submit(sim::PlayerRename{m_local_player, e.name});
                }
                break;
            case MenuEvent::Kind::LoadSlot:
                started = load_game(slot_file(save_folder(), e.slot));
                break;
            case MenuEvent::Kind::ContinueLast:
                started = load_game(slot_file(save_folder(), kLastGameSlot));
                break;
            case MenuEvent::Kind::Display:
                m_hud->open_display(display_model());
                continue;
            case MenuEvent::Kind::Mods:
                menu->set_mods(mods_model());
                continue;
            case MenuEvent::Kind::Update:
                if (e.update) {
                    handle_update(*menu, *e.update);
                } else {
                    m_update_notice.clear();  // the screen was opened
                }
                if (!m_running) {
                    return;  // "Restart now"
                }
                continue;
            case MenuEvent::Kind::ToggleMod: {
                std::string notice = toggle_mod(e.name);
                ModsModel model = mods_model();
                model.notice = std::move(notice);
                menu->set_mods(std::move(model));
                continue;
            }
            case MenuEvent::Kind::AdoptMod: {
                std::string notice = adopt_mod(e.path);
                ModsModel model = mods_model();
                model.notice = std::move(notice);
                menu->set_mods(std::move(model));
                continue;
            }
            case MenuEvent::Kind::OpenModsFolder: {
                ModsModel model = mods_model();
                model.notice = open_mods_folder();
                menu->set_mods(std::move(model));
                continue;
            }
            case MenuEvent::Kind::Editor:
                if (m_test_play) {
                    editor_end_test_play();  // the editor that waits for its test game
                    return;
                }
                started = editor_sea(sim::World::kOriginalWidth, sim::World::kOriginalHeight);
                if (!started) {
                    break;
                }
                editor_offer_recovery();
                return;  // the editor took the menu's place
            case MenuEvent::Kind::NameEntered:
                // "Unter welcher Flagge wollt Ihr segeln?" and four more, one at random (Speech8
                // 107..115). The original speaks on entering the screen; Open1602 once the name is in.
                m_sound->speak(107, 5);
                continue;
        }
        if (!started) {
            // In the start dialog, where "Start" was clicked, else (the lists of games and missions)
            // in a window over the menu; error_text() also writes the log.
            const std::string why = ui::tr("menu.start_failed", {ui::error_text(started.error(), "menu")});
            if (!menu->show_start_error(why)) {
                m_hud->ask_choice(why, {Hud::ChoiceOption{ui::tr("display.close"), std::nullopt}});
            }
            continue;
        }
        if (!e.name.empty() && e.name != m_app_settings.player_name) {
            m_app_settings.player_name = e.name;
            save_settings();
        }
        m_hud->close_menu();
        if (const auto a = m_hud->set_mode(Hud::kModeInfo)) {
            apply_hud(*a);
        }
        break;  // the rest belongs to the menu that is gone
    }
}

void MapViewer::update_blueprint_window() {
    const auto& at = m_hud->blueprint_open();
    if (!at) {
        (void)m_hud->take_blueprint_clicks();
        return;
    }
    const sim::World& world = m_state->world;
    const auto index = sim::blueprint_at(world, m_buildings, m_local_player, at->island, {at->x, at->y});
    BlueprintModel model;
    const sim::Blueprint* b = index ? &world.blueprints()[*index] : nullptr;
    if (b == nullptr || b->x != at->x || b->y != at->y) {
        m_hud->set_blueprint_model(model);  // built, removed or replaced: the window closes
        return;
    }
    model.valid = true;
    const assets::BuildingType* type = m_buildings.by_id(b->building);
    if (type != nullptr) {
        model.cost.add(type->build_cost);
        if (const ui::BuildCategory* c = ui::build_menu().category_of(type->id); c != nullptr && m_hud->texts()) {
            model.name = c->name(c->index_of(type->id).value_or(0), m_hud->texts()->section(c->names));
        }
    }
    const std::uint8_t city_index = sim::blueprint_city(world, *b);
    if (const sim::City* city = world.city(b->island, city_index)) {
        model.city = city->name;
    }
    model.city_count = static_cast<std::size_t>(std::ranges::count_if(world.blueprints(), [&](const sim::Blueprint& o) {
        return o.player == m_local_player && o.island == b->island && sim::blueprint_city(world, o) == city_index;
    }));
    model.city_cost = sim::blueprint_costs(world, m_buildings, m_local_player, b->island, city_index);
    model.automatic = sim::blueprint_auto(world, m_local_player, b->island, city_index);
    // What was clicked, as commands: they reach every computer of the game.
    std::vector<sim::Command> orders;
    for (const BlueprintWindow::Result r : m_hud->take_blueprint_clicks()) {
        sim::BlueprintOrder order;
        order.player = m_local_player;
        order.island = b->island;
        switch (r) {
            case BlueprintWindow::Result::Build:
                order.kind = sim::BlueprintOrder::Kind::Build;
                order.from = {b->x, b->y};
                order.to = order.from;
                break;
            case BlueprintWindow::Result::BuildCity:
                order.kind = sim::BlueprintOrder::Kind::Build;
                order.city = city_index;
                break;
            case BlueprintWindow::Result::Automatic:
                order.kind = sim::BlueprintOrder::Kind::Auto;
                order.city = city_index;
                order.on = !model.automatic;
                break;
            case BlueprintWindow::Result::Remove:
                order.kind = sim::BlueprintOrder::Kind::Remove;
                order.from = {b->x, b->y};
                order.to = order.from;
                break;
            case BlueprintWindow::Result::None:
            case BlueprintWindow::Result::Close:
                continue;
        }
        orders.emplace_back(std::move(order));
    }
    if (!orders.empty()) {
        m_input->submit_orders(std::move(orders), true);
    }
    m_hud->set_blueprint_model(std::move(model));
}

TemplateStore& MapViewer::template_store() {
    if (!m_templates) {
        m_templates.emplace(data_folder() / "templates");
        m_templates->load();
    }
    return *m_templates;
}

void MapViewer::show_templates() {
    TemplatesModel model;
    for (const BuildTemplate& t : template_store().all()) {
        TemplateEntry& e = model.entries.emplace_back(template_entry(t.name, t.layout, m_buildings));
        e.icon = template_icon(t, ui::build_menu(), m_buildings);
        e.icon_chosen = t.icon != 0 && e.icon == t.icon;
    }
    if (const auto& layout = m_tool.layout(); layout && m_tool.mode() == BuildTool::Mode::Copy) {
        model.piece = template_entry({}, *layout, m_buildings);
    }
    m_hud->set_templates_model(std::move(model));
}

void MapViewer::open_templates() {
    if (!m_hud) {
        return;
    }
    template_store().load();  // another game may have saved some meanwhile
    show_templates();
    m_hud->open_templates();
}

void MapViewer::save_template() {
    if (!m_hud || m_hud->menu_active()) {
        return;
    }
    if (m_tool.mode() != BuildTool::Mode::Copy || !m_tool.layout()) {
        open_templates();  // nothing in hand: what there is to take
        return;
    }
    TemplateStore& store = template_store();
    store.load();
    show_templates();
    m_hud->open_template_save(store.next_name());
}

void MapViewer::take_template(std::size_t index) {
    const std::vector<BuildTemplate>& all = template_store().all();
    if (index >= all.size()) {
        return;
    }
    if (m_hud->mode() != Hud::kModeBuild) {
        if (const auto rearm = m_hud->set_mode(Hud::kModeBuild)) {
            apply_hud(*rearm);
        }
    }
    if (m_tool.hold_layout(all[index].layout)) {
        m_hud->show_tool_in_build_menu(BuildPanel::Tool::Copy);
        m_input->drop_units();
        m_hud->close_templates();  // the map is free for placing it
    } else {
        notify(ui::tr("template.unknown"), "template holds nothing this game knows");
    }
}

void MapViewer::update_template_window() {
    // Saving closes the window before its request comes here: what was asked counts all the same.
    bool changed = false;
    for (const TemplateRequest& r : m_hud->take_template_requests()) {
        TemplateStore& store = template_store();
        switch (r.kind) {
            case TemplateRequest::Kind::Save:
                if (const auto& layout = m_tool.layout(); layout && m_tool.mode() == BuildTool::Mode::Copy) {
                    if (store.add(r.name, *layout)) {
                        notify(ui::tr("template.saved", {r.name}), "template saved");
                        changed = true;
                        // Said over the copy tool's costs, which the status line shows meanwhile.
                        m_notice_over_tool_until = annokit::platform::ticks_ms() + kNoticeOverToolMs;
                    } else {
                        notify(ui::tr("template.failed"), "template not saved");
                    }
                }
                break;
            case TemplateRequest::Kind::Rename:
                if (!store.rename(r.index, r.name)) {
                    notify(ui::tr("template.failed"), "template not renamed");
                }
                changed = true;
                break;
            case TemplateRequest::Kind::Icon:
                if (!store.set_icon(r.index, r.icon)) {
                    notify(ui::tr("template.failed"), "template's icon not saved");
                }
                changed = true;
                break;
            case TemplateRequest::Kind::Remove:
                (void)store.remove(r.index);
                changed = true;
                break;
            case TemplateRequest::Kind::Take:
                take_template(r.index);
                break;
        }
    }
    if (changed) {
        show_templates();
    }
}

}  // namespace o1602::app
