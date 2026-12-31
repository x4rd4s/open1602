// SPDX-License-Identifier: GPL-3.0-or-later
// MapViewer: the online service with accounts and the lobby (online_service.hpp, online_menu.hpp).
#include <SDL3/SDL.h>
#include <cstdio>
#include <utility>

#include "map_viewer.hpp"

#include "annokit/platform/window.hpp"

#include "o1602/ui/localization.hpp"

#ifndef O1602_VERSION
#define O1602_VERSION "0.0.0"
#endif

namespace o1602::app {

namespace {

/// The own game goes to the service at most this often.
constexpr std::uint64_t kOfferEveryMs = 1000;

/// The language of the website and of the service's mails.
const char* online_language() {
    return ui::current_language() == "de" ? "de" : "en";
}

}  // namespace

const std::string& MapViewer::online_address() const {
    return m_options.online.empty() ? m_app_settings.online : m_options.online;
}

void MapViewer::start_online() {
    if (m_online || online_address().empty() || !relay_connector()) {
        return;
    }
    OnlineService::Config config;
    config.url = online_address();
    while (config.url.ends_with('/')) {
        config.url.pop_back();
    }
    if (m_options.online.empty()) {
        config.token = m_app_settings.online_token;  // never to a service given for this run only
    }
    config.user_agent = std::string("Open1602/") + O1602_VERSION;
    config.lang = online_language();
    m_online = std::make_unique<OnlineService>(std::move(config));
}

void MapViewer::update_online() {
    if (!m_online) {
        return;
    }
    const MultiplayerMenu* menu = m_hud && m_hud->multiplayer_open() ? m_hud->multiplayer() : nullptr;
    // Friends see the player from the first look into the lobby, or game over the internet, until the
    // program ends or the player signs out: only starting Open1602 tells nobody anything.
    using Place = OnlineFriend::Place;
    const bool lobby = menu != nullptr && menu->screen() == MultiplayerMenu::Screen::Online;
    m_online_used = m_online_used || lobby || (m_session && m_relay_room);
    m_online->go(lobby ? Place::Lobby : !m_online_used ? Place::Offline : m_session ? Place::Game : Place::Away);
    if (OnlineService::Status now; m_online->update(now)) {
        const OnlineService::Status before = std::exchange(m_online_status, std::move(now));
        for (OnlineService::Notice& hint : online_hints(before, m_online_status)) {
            if (m_session) {
                session_line(online_text(hint), hint.key);
            } else {
                if (hint.key == "online.hint_note") {
                    hint.key = "online.hint_note_short";  // the status line has no room for the message
                }
                m_online_hint = std::move(hint);
            }
        }
        if (std::string token = m_online->token(); m_options.online.empty() && token != m_app_settings.online_token) {
            m_app_settings.online_token = std::move(token);
            save_settings();
        }
        const OnlineService::Notice& notice = m_online_status.notice;
        if (notice.serial != before.notice.serial && m_session) {
            session_line(online_text(notice), notice.key);  // why the own game is not listed
        }
    }

    if (lobby) {
        m_online_hint.reset();  // the player sees it there
    } else if (m_online_hint && m_hud && !m_hud->menu_active()) {
        notify(online_text(*m_online_hint), m_online_hint->key);
        m_online_hint.reset();
    }

    const std::uint64_t now = annokit::platform::ticks_ms();
    if (now - m_online_offer_ms < kOfferEveryMs) {
        return;
    }
    m_online_offer_ms = now;
    const net::HostSession* host = host_session();
    std::optional<OnlineGame> game;
    using Listed = HostSetup::Listed;
    if (host != nullptr && m_hosted && m_hosted->listed != Listed::No && m_relay_room && m_relay_room->open) {
        if (m_hosted->listed == Listed::All && !host->packages().empty()) {
            // A stranger's click must not install files.
            m_hosted->listed = Listed::Friends;
            session_line(ui::tr("online.error.mods"), "a game with mods is listed for friends only");
        }
        const net::GameInfo info = net::game_info(host->lobby(), host->roster(), m_hosted->port);
        if (!info.started || info.join_running || info.spectators) {
            game = online_game(info, m_relay_room->code, host->packages().size());
            game->friends_only = m_hosted->listed == Listed::Friends;
        }
    }
    m_online->offer(std::move(game));
}

void MapViewer::handle_online(const OnlineEvent& e) {
    if (!m_online) {
        return;
    }
    using Kind = OnlineEvent::Kind;
    const auto open_page = [this](const char* page) {
        const std::string url =
            online_address() + (online_address().ends_with('/') ? "" : "/") + online_language() + "/" + page;
        if (!SDL_OpenURL(url.c_str())) {
            std::fprintf(stderr, "online: cannot open %s: %s\n", url.c_str(), SDL_GetError());
        }
    };
    switch (e.kind) {
        case Kind::SignIn:
            m_online->sign_in(ui::to_utf8(e.name), ui::to_utf8(e.password));
            break;
        case Kind::Register:
            m_online->register_account(ui::to_utf8(e.name), ui::to_utf8(e.mail), ui::to_utf8(e.password));
            break;
        case Kind::Forgot:
            m_online->forgot_password(ui::to_utf8(e.mail));
            break;
        case Kind::SignOut:
            m_online->sign_out();
            break;
        case Kind::Say:
            m_online->say(ui::to_utf8(e.text));
            break;
        case Kind::ReportLine:
            m_online->report_line(e.line, ui::to_utf8(e.text));
            break;
        case Kind::ReportGame:
            m_online->report_game(e.host, ui::to_utf8(e.text));
            break;
        case Kind::ReportNote:
            m_online->report_note(e.line, ui::to_utf8(e.text));
            break;
        case Kind::AddFriend:
            m_online->add_friend(e.host);
            break;
        case Kind::RemoveFriend:
            m_online->remove_friend(e.host);
            break;
        case Kind::Block:
            m_online->block(e.host);
            break;
        case Kind::Note:
            m_online->send_note(e.host, ui::to_utf8(e.text));
            break;
        case Kind::Invite:
            if (m_session && m_relay_room) {
                m_online->invite(e.host, m_relay_room->code);
            }
            break;
        case Kind::Account:
            open_page("account");
            break;
        case Kind::Privacy:
            open_page("privacy");
            break;
        case Kind::Back:
        case Kind::Create:
        case Kind::Join:
            break;  // the menu's own
    }
}

}  // namespace o1602::app
