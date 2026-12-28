// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer: another installation or language chosen in the window "Einstellungen" (display_menu.hpp).
#include <algorithm>
#include <cstdio>
#include <mutex>
#include <system_error>

#include "map_viewer.hpp"

#include "annokit/core/file.hpp"

#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

/// UTF-8 as the texts of the current language are drawn.
std::string shown(std::string_view utf8) {
    return ui::from_utf8(utf8, ui::text_encoding(ui::current_language()));
}

}  // namespace

bool MapViewer::installation_changeable() const {
    return m_hud && m_hud->menu_active() && !m_test_play && m_session == nullptr;
}

void MapViewer::apply_installation() {
    const auto request = m_hud->take_installation_request();
    if (!installation_changeable() || m_hud->asking()) {
        return;  // an answer of the folder dialog waits
    }
    using Option = Hud::ChoiceOption;
    if (request == DisplayMenu::Item::Language) {
        m_language_options = m_game.languages();
        std::erase(m_language_options, ui::current_language());
        std::vector<Option> options{Option{ui::tr("display.cancel"), std::nullopt}};
        for (const std::string& code : m_language_options) {
            // A History Edition installed in German alone has the English texts, but not the speech.
            assets::GameDirectory game = m_game;
            game.choose_language(code);
            const std::string name = DisplayMenu::language_name(code);
            options.push_back(
                Option{game.resolve("Speech8") ? name : ui::tr("display.language.no_speech", {name}), std::nullopt});
        }
        m_installation_question = InstallationQuestion::Language;
        m_hud->ask_choice(ui::tr("display.language.ask"), std::move(options));
        return;
    }
    if (request == DisplayMenu::Item::GameFolder && !m_folder_pick) {
        m_folder_tried = m_game.root();
        m_folder_pick = open_folder_dialog(m_folder_tried, m_window->sdl_window());
        return;
    }
    if (!m_folder_pick) {
        return;
    }
    {
        const std::lock_guard lock(m_folder_pick->mutex);
        if (!m_folder_pick->done) {
            return;
        }
    }
    const std::shared_ptr<FolderPick> pick = std::exchange(m_folder_pick, nullptr);
    if (pick->failed) {
        std::fprintf(stderr, "settings: no folder dialog: %s\n", pick->error.c_str());
        m_hud->ask_choice(ui::tr("display.game_folder.no_dialog"), {Option{ui::tr("display.cancel"), std::nullopt}});
        return;
    }
    if (pick->folder.empty()) {
        return;  // cancelled
    }
    const std::filesystem::path folder = annokit::core::path_from_utf8(pick->folder);
    auto game = open_chosen_folder(folder);
    if (!game) {
        m_folder_tried = folder;
        m_installation_question = InstallationQuestion::ChooseAgain;
        m_hud->ask_choice(shown(folder_problem(folder)), {Option{ui::tr("display.cancel"), std::nullopt},
                                                          Option{ui::tr("game_folder.choose"), std::nullopt}});
        return;
    }
    if (std::error_code ec; std::filesystem::equivalent(game->root(), m_game.root(), ec)) {
        return;  // the one in use
    }
    m_new_installation = std::move(game).value();
    m_installation_question = InstallationQuestion::UseFolder;
    m_hud->ask_choice(
        ui::tr("display.game_folder.ask", {shown(annokit::core::path_to_utf8(m_new_installation->root()))}),
        {Option{ui::tr("display.cancel"), std::nullopt}, Option{ui::tr("display.restart"), std::nullopt}});
}

bool MapViewer::answer_installation_question(std::int32_t step) {
    const InstallationQuestion question = std::exchange(m_installation_question, InstallationQuestion::None);
    if (question == InstallationQuestion::None) {
        return false;
    }
    if (step <= 0) {
        return true;  // cancelled
    }
    switch (question) {
        case InstallationQuestion::None:
            break;
        case InstallationQuestion::ChooseAgain:
            m_folder_pick = open_folder_dialog(m_folder_tried, m_window->sdl_window());
            break;
        case InstallationQuestion::UseFolder:
            m_app_settings.game_folder = annokit::core::path_to_utf8(m_new_installation->root());
            m_app_settings.language = language_after_change(m_game, *m_new_installation, m_app_settings.language);
            save_settings();
            restart_program("with another installation", "--game-dir");
            break;
        case InstallationQuestion::Language:
            if (static_cast<std::size_t>(step) <= m_language_options.size()) {
                m_app_settings.language = m_language_options[static_cast<std::size_t>(step) - 1];
                save_settings();
                restart_program("in another language", "--language");
            }
            break;
    }
    return true;
}

}  // namespace o1602::app
