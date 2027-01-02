// SPDX-License-Identifier: GPL-3.0-or-later
#include "online_menu.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "multiplayer_texts.hpp"

#include "annokit/net/relay.hpp"

#include "o1602/net/protocol.hpp"
#include "o1602/ui/list_scroll.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

using Id = ui::Form::Id;
using Tone = ui::Form::Tone;
using ui::Align;
using ui::Rect;
using Status = OnlineService::Status;
using State = OnlineService::State;

// Beyond the Ids of the multiplayer menu, whose form this is.
constexpr Id kBack = 3000;
constexpr Id kName = 3001;
constexpr Id kPassword = 3002;
constexpr Id kSignIn = 3003;
constexpr Id kNewName = 3004;
constexpr Id kNewMail = 3005;
constexpr Id kNewPassword = 3006;
constexpr Id kRegister = 3007;
constexpr Id kForgot = 3008;
constexpr Id kPrivacy = 3009;
constexpr Id kChat = 3010;
constexpr Id kGamePassword = 3011;
constexpr Id kCreate = 3012;
constexpr Id kJoin = 3013;
constexpr Id kWatch = 3014;
constexpr Id kSignOut = 3015;
constexpr Id kAccount = 3016;
constexpr Id kReport = 3017;
constexpr Id kReason = 3018;
constexpr Id kSendReport = 3019;
constexpr Id kCancelReport = 3020;
constexpr Id kLobbyPage = 3021;
constexpr Id kFriendsPage = 3022;
constexpr Id kAddName = 3023;
constexpr Id kAdd = 3024;
constexpr Id kNote = 3025;
constexpr Id kAccept = 3026;
constexpr Id kRemove = 3027;
constexpr Id kBlock = 3028;
constexpr Id kGameRow = 3100;    ///< + row
constexpr Id kChatRow = 3200;    ///< + row, also of the messages
constexpr Id kPersonRow = 3300;  ///< + row
constexpr Id kFriendRow = 3400;  ///< + row

// What the service takes (online/docs/api.md).
constexpr std::size_t kMinPassword = 10;
constexpr std::size_t kMaxPassword = 128;
constexpr std::size_t kMinName = 3;
constexpr std::size_t kMaxName = 20;
constexpr std::size_t kMaxMail = 254;
constexpr std::size_t kMaxLine = 200;

constexpr std::int32_t kRowH = 32;
constexpr std::int32_t kChatRowH = 26;
constexpr std::int32_t kBottomY = 690;
constexpr std::size_t kGameRows = 8;
constexpr std::size_t kChatRows = 8;
constexpr std::size_t kPeopleRows = 9;
constexpr std::size_t kFriendRows = 8;
constexpr Rect kGames{40, 84, 644, 312};
constexpr Rect kChatBox{40, 406, 644, 264};
constexpr Rect kPeople{700, 84, 284, 312};
constexpr Rect kSide{700, 406, 284, 264};

std::string tr(std::string_view key) {
    return ui::tr(key);
}

bool same_build(const OnlineGame& game) {
    static const std::string own = online_build();
    return game.build == own;
}
bool can_play(const OnlineGame& game) {
    return same_build(game) && game.players < game.slots && (!game.started || game.join_running);
}
bool can_watch(const OnlineGame& game) {
    return same_build(game) && game.spectators;
}

std::string place_text(const OnlineFriend& f) {
    using FriendState = OnlineFriend::State;
    using Place = OnlineFriend::Place;
    switch (f.state) {
        case FriendState::Asks:
            return tr("online.friend_asks");
        case FriendState::Asked:
            return tr("online.friend_asked");
        case FriendState::Blocked:
            return tr("online.friend_blocked");
        case FriendState::Friend:
            break;
    }
    return tr(f.at == Place::Lobby  ? "online.at_lobby"
              : f.at == Place::Game ? "online.at_game"
              : f.at == Place::Away ? "online.at_away"
                                    : "online.at_offline");
}

/// "* Title": with a password.
std::string title_text(const OnlineGame& game) {
    return (game.password ? "* " : "") + ui::from_utf8(game.title);
}

Tone tone_of(const OnlineService::Notice& notice) {
    return notice.key.starts_with("online.error.") ? Tone::Warning : Tone::Normal;
}

std::string state_text(const OnlineGame& game) {
    if (!same_build(game)) {
        return mp_text(MpText::StateOtherVersion);
    }
    if (!game.started) {
        return mp_text(MpText::StateLobby);
    }
    return mp_text(can_play(game)    ? MpText::StateRunningJoin
                   : game.spectators ? MpText::StateRunningWatch
                                     : MpText::StateRunning);
}

}  // namespace

std::string online_text(const OnlineService::Notice& notice) {
    if (notice.key.empty()) {
        return {};
    }
    const auto value = [&](std::size_t i) {
        return i < notice.values.size() ? ui::from_utf8(notice.values[i]) : std::string{};
    };
    return ui::tr(notice.key, {value(0), value(1)});
}

void OnlineMenu::layout(const Status& status, const ui::Font* font, const std::string& notice) {
    if (font != nullptr) {
        m_font = font;
    }
    m_form.label(Rect{40, 28, 500, 40}, tr("online.title"), Align::Left, Tone::Heading);
    if (status.state == State::SignedOut || status.state == State::SigningIn) {
        m_in_lobby = false;
        layout_accounts(status);
    } else {
        // Signed in: the passwords typed are of no more use.
        m_password.clear();
        m_new_password.clear();
        layout_lobby(status, notice);
        if (!std::exchange(m_in_lobby, true)) {
            m_form.set_focus(resting_field(status));
        }
    }
    m_form.button(kBack, Rect{40, kBottomY, 180, 44}, mp_text(MpText::Back));
}

void OnlineMenu::layout_accounts(const Status& status) {
    ui::Form& f = m_form;
    const bool free = status.state == State::SignedOut;
    const auto field = [&](Id id, std::int32_t x, std::int32_t y, std::string_view label, const std::string& text,
                           bool secret = false) {
        f.label(Rect{x + 12, y, 440, 24}, tr(label), Align::Left, Tone::Dim);
        f.field(id, Rect{x + 16, y + 26, 432, 34}, text, secret);
    };
    f.panel(Rect{40, 84, 464, 420});
    f.label(Rect{52, 96, 440, 30}, tr("online.sign_in"), Align::Left, Tone::Heading);
    field(kName, 40, 136, "online.name", m_name);
    field(kPassword, 40, 208, "online.password", m_password, true);
    f.button(kSignIn, Rect{56, 290, 432, 44}, tr("online.sign_in"), free && !m_name.empty() && !m_password.empty(),
             true);
    f.paragraph(Rect{52, 356, 440, 130}, tr("online.sign_in_hint"), Tone::Dim);

    f.panel(Rect{520, 84, 464, 420});
    f.label(Rect{532, 96, 440, 30}, tr("online.new_account"), Align::Left, Tone::Heading);
    field(kNewName, 520, 136, "online.name", m_new_name);
    field(kNewMail, 520, 208, "online.mail", m_new_mail);
    field(kNewPassword, 520, 280, "online.new_password", m_new_password, true);
    const bool mail = m_new_mail.find('@') != std::string::npos;
    f.button(kRegister, Rect{536, 362, 432, 44}, tr("online.register"),
             free && m_new_name.size() >= kMinName && mail && m_new_password.size() >= kMinPassword);
    f.button(kForgot, Rect{536, 412, 432, 38}, tr("online.forgot"), free && mail);
    f.button(kPrivacy, Rect{536, 456, 432, 38}, tr("online.privacy"));

    const std::string notice = status.state == State::SigningIn ? tr("online.signing_in") : online_text(status.notice);
    f.paragraph(Rect{44, 524, 936, 80}, notice, status.state == State::SigningIn ? Tone::Dim : tone_of(status.notice));
    f.paragraph(Rect{44, 610, 936, 66}, tr("online.account_hint"), Tone::Dim);
}

const OnlineGame* OnlineMenu::chosen_game(const Status& status) const {
    const auto it = std::find_if(status.games.begin(), status.games.end(),
                                 [&](const OnlineGame& g) { return !m_game.empty() && g.code == m_game; });
    return it == status.games.end() ? nullptr : &*it;
}

OnlineMenu::Target OnlineMenu::target(const Status& status) const {
    const auto of = [](const OnlineGame& game) {
        return Target{game.code, can_play(game), can_watch(game), game.password, false};
    };
    if (!m_friends) {
        const OnlineGame* game = chosen_game(status);
        return game != nullptr ? of(*game) : Target{};
    }
    const OnlineFriend* f = chosen_friend(status);
    if (f == nullptr || f->state != OnlineFriend::State::Friend) {
        return {};
    }
    // The newest invitation, unless it is to the game the friend hosts, of which more is known.
    const auto note = std::find_if(status.notes.rbegin(), status.notes.rend(),
                                   [&](const OnlineNote& n) { return n.from == f->name && !n.code.empty(); });
    if (f->game && (note == status.notes.rend() || note->code == f->game->code)) {
        return of(*f->game);
    }
    if (note == status.notes.rend()) {
        return {};
    }
    const bool fits = note->build == online_build();
    return Target{note->code, fits, fits, false, true};
}

void OnlineMenu::layout_lobby(const Status& status, const std::string& notice) {
    ui::Form& f = m_form;
    // What the friends page is worth a look for: requests and messages not seen.
    const auto news = std::count_if(status.friends.begin(), status.friends.end(), [&](const OnlineFriend& one) {
        return one.state == OnlineFriend::State::Asks || unread(status, one.name) != nullptr;
    });
    f.tab(kLobbyPage, Rect{250, 28, 130, 40}, tr("online.page_lobby"), !m_friends);
    f.tab(kFriendsPage, Rect{386, 28, 170, 40},
          tr("online.page_friends") + (news > 0 ? " (" + std::to_string(news) + ")" : ""), m_friends);
    f.label(Rect{564, 32, 420, 32}, ui::tr("online.signed_in_as", {ui::from_utf8(status.name)}), Align::Right);
    if (m_friends) {
        layout_friends(status);
        layout_friend(status, notice);
    } else {
        layout_games(status);
        layout_side(status, notice);
    }
    layout_chat(status);
    const Target game = target(status);
    f.button(kSignOut, Rect{232, kBottomY, 160, 44}, tr("online.sign_out"));
    f.button(kAccount, Rect{404, kBottomY, 160, 44}, tr("online.account"));
    f.button(kWatch, Rect{612, kBottomY, 180, 44}, mp_text(MpText::Watch), game.watch);
    f.button(kJoin, Rect{804, kBottomY, 180, 44}, mp_text(MpText::Join), game.play, true);
    if (!f.focus()) {
        f.set_focus(resting_field(status));  // a field came with the news: a request was accepted
    }
}

void OnlineMenu::layout_games(const Status& status) {
    ui::Form& f = m_form;
    f.panel(kGames);
    constexpr std::array<std::pair<std::int32_t, std::int32_t>, 4> kCols = {
        {{48, 240}, {288, 160}, {448, 80}, {528, 148}}};
    constexpr std::array<MpText, 4> kHeads = {MpText::ColGame, MpText::ColHost, MpText::ColPlayers, MpText::ColState};
    for (std::size_t c = 0; c < kCols.size(); ++c) {
        f.label(Rect{kCols[c].first, 90, kCols[c].second, 28}, mp_text(kHeads[c]), Align::Left, Tone::Heading);
    }
    const std::size_t count = status.games.size();
    m_games_first = std::min(m_games_first, count > kGameRows ? count - kGameRows : 0);
    if (count == 0) {
        f.paragraph(Rect{48, 128, 620, 60}, tr("online.no_games"));
    }
    for (std::size_t r = 0; r < kGameRows && m_games_first + r < count; ++r) {
        const OnlineGame& game = status.games[m_games_first + r];
        const std::int32_t y = 122 + static_cast<std::int32_t>(r) * kRowH;
        f.row(kGameRow + static_cast<Id>(r), Rect{44, y, 636, kRowH}, game.code == m_game);
        f.label(Rect{kCols[0].first, y, kCols[0].second, kRowH}, title_text(game));
        f.label(Rect{kCols[1].first, y, kCols[1].second, kRowH}, ui::from_utf8(game.host));
        f.label(Rect{kCols[2].first, y, kCols[2].second, kRowH},
                std::to_string(game.players) + " / " + std::to_string(game.slots));
        f.label(Rect{kCols[3].first, y, kCols[3].second, kRowH}, state_text(game), Align::Left,
                same_build(game) ? Tone::Normal : Tone::Warning);
    }
    if (count > kGameRows) {
        f.label(Rect{48, 120 + static_cast<std::int32_t>(kGameRows) * kRowH, 620, 20},
                std::to_string(m_games_first + 1) + " - " + std::to_string(m_games_first + kGameRows) + " / " +
                    std::to_string(count),
                Align::Right, Tone::Dim);
    }
}

void OnlineMenu::wrap_chat(const Status& status) {
    const std::int64_t newest = m_friends ? (status.notes.empty() ? 0 : status.notes.back().id)
                                          : (status.lines.empty() ? 0 : status.lines.back().id);
    auto made_of =
        std::tuple(newest, m_friends ? status.notes.size() : status.lines.size(), m_friend, m_friends, m_font);
    if (made_of == m_rows_for) {
        return;
    }
    m_rows_for = std::move(made_of);
    m_rows.clear();
    const auto add = [&](std::int64_t id, const std::string& text) {
        for (std::string& row : ui::wrap_lines(m_font, text, kChatBox.w - 8 - 2.0 * ui::kTextPadding)) {
            m_rows.push_back(Row{id, std::move(row)});
        }
    };
    if (!m_friends) {
        for (const OnlineLine& line : status.lines) {
            add(line.id, ui::from_utf8(line.name + ": " + line.text));
        }
        return;
    }
    for (const OnlineNote& n : status.notes) {
        if (!m_friend.empty() && (n.from == m_friend || n.to == m_friend)) {
            add(n.id,
                ui::from_utf8(n.from) + ": " + (n.code.empty() ? ui::from_utf8(n.text) : tr("online.invitation")));
        }
    }
}

void OnlineMenu::layout_chat(const Status& status) {
    ui::Form& f = m_form;
    f.panel(kChatBox);
    wrap_chat(status);
    const OnlineFriend* one = m_friends ? chosen_friend(status) : nullptr;
    const bool writable = !m_friends || (one != nullptr && one->state == OnlineFriend::State::Friend);
    const std::size_t last = m_rows.size() > kChatRows ? m_rows.size() - kChatRows : 0;
    m_chat_back = std::min(m_chat_back, last);
    const std::size_t first = last - m_chat_back;
    if (m_rows.empty() && (writable || one == nullptr)) {
        f.label(Rect{48, 412, 620, kChatRowH},
                !m_friends ? tr("online.no_chat")
                : writable ? ui::tr("online.no_notes", {ui::from_utf8(m_friend)})
                           : tr("online.choose_friend"),
                Align::Left, Tone::Dim);
    }
    for (std::size_t r = 0; r < kChatRows && first + r < m_rows.size(); ++r) {
        const Rect box{44, 412 + static_cast<std::int32_t>(r) * kChatRowH, 636, kChatRowH};
        f.row(kChatRow + static_cast<Id>(r), box, m_line != 0 && m_rows[first + r].line == m_line);
        f.label(box, m_rows[first + r].text);
    }
    const Rect line{48, 628, 628, 34};
    if (!m_friends) {
        f.field(kChat, line, m_chat);
    } else if (writable && one->at != OnlineFriend::Place::Offline) {
        f.field(kNote, line, m_note);
    } else if (writable) {
        f.label(line, ui::tr("online.friend_away", {ui::from_utf8(m_friend)}), Align::Left, Tone::Dim);
    }
}

void OnlineMenu::layout_report() {
    ui::Form& f = m_form;
    f.label(Rect{708, 412, 268, 30}, tr("online.report"), Align::Left, Tone::Heading);
    f.paragraph(Rect{708, 442, 268, 90}, tr("online.report_hint"), Tone::Dim);
    f.field(kReason, Rect{712, 536, 260, 34}, m_reason);
    f.button(kSendReport, Rect{712, 580, 260, 38}, tr("online.report_send"), !m_reason.empty());
    f.button(kCancelReport, Rect{712, 624, 260, 38}, tr("online.cancel"));
}

bool OnlineMenu::layout_notice(const Status& status, const std::string& notice, Rect box) {
    if (status.state == State::Lost) {
        m_form.paragraph(box, tr("online.lost"), Tone::Warning);
    } else if (!notice.empty()) {
        m_form.paragraph(box, notice, Tone::Warning);
    } else if (!status.notice.key.empty() && status.notice.serial > m_notice_done) {
        m_form.paragraph(box, online_text(status.notice), tone_of(status.notice));
    } else {
        return false;
    }
    return true;
}

void OnlineMenu::layout_side(const Status& status, const std::string& notice) {
    ui::Form& f = m_form;
    f.panel(kPeople);
    f.label(Rect{708, 90, 268, 28}, ui::tr("online.people", {std::to_string(status.people.size())}), Align::Left,
            Tone::Heading);
    const std::size_t count = status.people.size();
    m_people_first = std::min(m_people_first, count > kPeopleRows ? count - kPeopleRows : 0);
    for (std::size_t r = 0; r < kPeopleRows && m_people_first + r < count; ++r) {
        const Rect box{704, 122 + static_cast<std::int32_t>(r) * 29, 276, 29};
        f.row(kPersonRow + static_cast<Id>(r), box, false);
        f.label(box, ui::from_utf8(status.people[m_people_first + r]));
    }

    f.panel(kSide);
    if (m_reporting) {
        layout_report();
        return;
    }
    const OnlineGame* game = chosen_game(status);
    if (game != nullptr && game->password) {
        f.label(Rect{708, 412, 268, 24}, mp_text(MpText::Password), Align::Left, Tone::Dim);
        f.field(kGamePassword, Rect{712, 438, 260, 34}, m_game_password, true);
    } else if (game != nullptr) {
        f.paragraph(Rect{708, 412, 268, 66}, ui::from_utf8(game->game), Tone::Dim);
    }
    const Rect box{708, 480, 268, 88};
    if (!layout_notice(status, notice, box) && game != nullptr && game->password) {
        f.paragraph(box, ui::from_utf8(game->game), Tone::Dim);
    }
    f.button(kReport, Rect{712, 574, 260, 38}, tr("online.report"), game != nullptr || m_line != 0);
    f.button(kCreate, Rect{712, 620, 260, 44}, mp_text(MpText::CreateGame), true, true);
}

// --- Friends ---

const OnlineFriend* OnlineMenu::chosen_friend(const Status& status) const {
    const auto it = std::find_if(status.friends.begin(), status.friends.end(),
                                 [&](const OnlineFriend& f) { return !m_friend.empty() && f.name == m_friend; });
    return it == status.friends.end() ? nullptr : &*it;
}

const OnlineNote* OnlineMenu::unread(const Status& status, const std::string& name) const {
    const auto read = m_read.find(name);
    const std::int64_t seen = read == m_read.end() ? 0 : read->second;
    const auto it = std::find_if(status.notes.rbegin(), status.notes.rend(),
                                 [&](const OnlineNote& n) { return n.from == name && n.fresh && n.id > seen; });
    return it == status.notes.rend() ? nullptr : &*it;
}

std::vector<const OnlineFriend*> OnlineMenu::friends_shown(const Status& status) {
    std::vector<const OnlineFriend*> out;
    out.reserve(status.friends.size());
    for (const OnlineFriend& f : status.friends) {
        out.push_back(&f);
    }
    const auto rank = [](const OnlineFriend& f) {
        switch (f.state) {
            case OnlineFriend::State::Asks:
                return 0;
            case OnlineFriend::State::Friend:
                return f.at != OnlineFriend::Place::Offline ? 1 : 2;
            case OnlineFriend::State::Asked:
                return 3;
            case OnlineFriend::State::Blocked:
                break;
        }
        return 4;
    };
    std::stable_sort(out.begin(), out.end(),
                     [&](const OnlineFriend* a, const OnlineFriend* b) { return rank(*a) < rank(*b); });
    return out;
}

void OnlineMenu::layout_friends(const Status& status) {
    ui::Form& f = m_form;
    f.panel(kGames);
    constexpr std::array<std::pair<std::int32_t, std::int32_t>, 3> kCols = {{{48, 200}, {248, 212}, {460, 216}}};
    constexpr std::array<std::string_view, 3> kHeads = {"online.name", "online.friend_state", "online.friend_game"};
    for (std::size_t c = 0; c < kCols.size(); ++c) {
        f.label(Rect{kCols[c].first, 90, kCols[c].second, 28}, tr(kHeads[c]), Align::Left, Tone::Heading);
    }
    const std::vector<const OnlineFriend*> shown = friends_shown(status);
    m_friends_first = std::min(m_friends_first, shown.size() > kFriendRows ? shown.size() - kFriendRows : 0);
    if (shown.empty()) {
        f.paragraph(Rect{48, 128, 620, 60}, tr("online.no_friends"));
    }
    for (std::size_t r = 0; r < kFriendRows && m_friends_first + r < shown.size(); ++r) {
        const OnlineFriend& one = *shown[m_friends_first + r];
        const std::int32_t y = 122 + static_cast<std::int32_t>(r) * kRowH;
        const bool there = one.state == OnlineFriend::State::Friend && one.at != OnlineFriend::Place::Offline;
        f.row(kFriendRow + static_cast<Id>(r), Rect{44, y, 636, kRowH}, one.name == m_friend);
        f.label(Rect{kCols[0].first, y, kCols[0].second, kRowH}, ui::from_utf8(one.name));
        const OnlineNote* note = unread(status, one.name);
        const bool news = note != nullptr || one.state == OnlineFriend::State::Asks;
        f.label(Rect{kCols[1].first, y, kCols[1].second, kRowH},
                note == nullptr      ? place_text(one)
                : note->code.empty() ? tr("online.new_note")
                                     : tr("online.new_invitation"),
                Align::Left,
                news    ? Tone::Heading
                : there ? Tone::Normal
                        : Tone::Dim);
        if (one.game) {
            const bool fits = same_build(*one.game);
            f.label(Rect{kCols[2].first, y, kCols[2].second, kRowH},
                    fits ? title_text(*one.game) : state_text(*one.game), Align::Left,
                    fits ? Tone::Normal : Tone::Warning);
        }
    }
    if (shown.size() > kFriendRows) {
        f.label(Rect{48, 120 + static_cast<std::int32_t>(kFriendRows) * kRowH, 620, 20},
                std::to_string(m_friends_first + 1) + " - " + std::to_string(m_friends_first + kFriendRows) + " / " +
                    std::to_string(shown.size()),
                Align::Right, Tone::Dim);
    }
}

void OnlineMenu::layout_friend(const Status& status, const std::string& notice) {
    ui::Form& f = m_form;
    f.panel(kPeople);
    f.label(Rect{708, 90, 268, 28}, tr("online.add_friend"), Align::Left, Tone::Heading);
    f.field(kAddName, Rect{712, 126, 260, 34}, m_add_name);
    f.button(kAdd, Rect{712, 170, 260, 38}, tr("online.ask_friend"), m_add_name.size() >= kMinName);
    f.paragraph(Rect{708, 218, 268, 176}, tr("online.friends_hint"), Tone::Dim);

    f.panel(kSide);
    if (m_reporting) {
        layout_report();
        return;
    }
    const OnlineFriend* one = chosen_friend(status);
    if (one != nullptr && one->state == OnlineFriend::State::Friend && unread(status, one->name) != nullptr) {
        m_read[one->name] = unread(status, one->name)->id;  // they are on the screen
    }
    const bool told = layout_notice(status, notice, Rect{708, 480, 268, 66});
    const Target game = target(status);
    if (game.password || game.may_have) {
        f.label(Rect{708, 412, 268, 24}, game.password ? mp_text(MpText::Password) : tr("online.password_if"),
                Align::Left, Tone::Dim);
        f.field(kGamePassword, Rect{712, 438, 260, 34}, m_game_password, true);
    } else if (one != nullptr) {
        f.label(Rect{708, 412, 268, 28}, ui::from_utf8(one->name), Align::Left, Tone::Heading);
        f.paragraph(Rect{708, 440, 268, told ? 44 : 104}, one->game ? ui::from_utf8(one->game->game) : place_text(*one),
                    Tone::Dim);
    }
    if (one == nullptr) {
        return;
    }
    using FriendState = OnlineFriend::State;
    const auto button = [&](Id id, std::int32_t y, std::string_view text, bool enabled = true, bool main = false) {
        f.button(id, Rect{712, y, 260, 36}, tr(m_sure == id ? "online.sure" : text), enabled, main);
    };
    switch (one->state) {
        case FriendState::Asks:
            button(kAccept, 548, "online.accept", true, true);
            button(kRemove, 588, "online.decline");
            button(kBlock, 628, "online.block");
            break;
        case FriendState::Friend:
            button(kReport, 548, "online.report", m_line != 0);
            button(kRemove, 588, "online.unfriend");
            button(kBlock, 628, "online.block");
            break;
        case FriendState::Asked:
            button(kRemove, 588, "online.take_back");
            button(kBlock, 628, "online.block");
            break;
        case FriendState::Blocked:
            button(kRemove, 628, "online.unblock");
            break;
    }
}

void OnlineMenu::show_friends(const Status& status, const std::string& name) {
    m_friends = true;
    m_reporting = false;
    m_notice_done = status.notice.serial;
    m_friend.clear();
    m_line = 0;
    m_chat_back = 0;
    m_game_password.clear();
    const bool known = std::any_of(status.friends.begin(), status.friends.end(),
                                   [&](const OnlineFriend& f) { return f.name == name; });
    if (known) {
        m_friend = name;
    } else if (name != status.name) {
        m_add_name = ui::from_utf8(name);
    }
}

std::optional<OnlineEvent> OnlineMenu::click_friends(const Status& status, Id id) {
    const std::optional<Id> sure = std::exchange(m_sure, std::nullopt);
    OnlineEvent e;
    if (id == kAdd) {
        return enter(status, kAddName);
    }
    const OnlineFriend* one = chosen_friend(status);
    if (one != nullptr && (id == kAccept || id == kRemove || id == kBlock)) {
        // What cannot be had back without the other's consent is asked for twice.
        if (one->state == OnlineFriend::State::Friend && sure != id) {
            m_sure = id;
            return std::nullopt;
        }
        e.kind = id == kAccept   ? OnlineEvent::Kind::AddFriend
                 : id == kRemove ? OnlineEvent::Kind::RemoveFriend
                                 : OnlineEvent::Kind::Block;
        e.host = one->name;
        return e;
    }
    if (id >= kFriendRow && id < kFriendRow + static_cast<Id>(kFriendRows)) {
        const std::vector<const OnlineFriend*> shown = friends_shown(status);
        const std::size_t i = m_friends_first + static_cast<std::size_t>(id - kFriendRow);
        if (i < shown.size()) {
            if (m_friend == shown[i]->name) {
                const Target game = target(status);
                return game.password || game.may_have ? std::nullopt : join(status, false);  // a second click joins
            }
            show_friends(status, shown[i]->name);
            m_note.clear();  // it was meant for another
        }
    }
    return std::nullopt;
}

std::optional<OnlineEvent> OnlineMenu::join(const Status& status, bool watch) const {
    const Target game = target(status);
    if (!(watch ? game.watch : game.play)) {
        return std::nullopt;
    }
    auto code = annokit::net::parse_room_code(game.code);
    if (!code) {
        return std::nullopt;
    }
    OnlineEvent e;
    e.kind = OnlineEvent::Kind::Join;
    e.text = std::move(*code);
    e.password = game.password || game.may_have ? m_game_password : std::string{};
    e.watch = watch;
    return e;
}

std::optional<OnlineEvent> OnlineMenu::click(const Status& status, Id id) {
    OnlineEvent e;
    if (m_sure != id) {
        m_sure.reset();
    }
    switch (id) {
        case kBack:
            m_password.clear();
            m_new_password.clear();
            return e;
        case kSignIn:
            e.kind = OnlineEvent::Kind::SignIn;
            e.name = m_name;
            e.password = m_password;
            return e;
        case kRegister:
            e.kind = OnlineEvent::Kind::Register;
            e.name = m_new_name;
            e.mail = m_new_mail;
            e.password = m_new_password;
            m_name = m_new_name;  // for signing in once the link in the mail is opened
            return e;
        case kForgot:
            e.kind = OnlineEvent::Kind::Forgot;
            e.mail = m_new_mail;
            return e;
        case kPrivacy:
            e.kind = OnlineEvent::Kind::Privacy;
            return e;
        case kAccount:
            e.kind = OnlineEvent::Kind::Account;
            return e;
        case kSignOut:
            e.kind = OnlineEvent::Kind::SignOut;
            // The next one to sign in may be someone else.
            m_line = 0;
            m_game.clear();
            m_friends = false;
            m_friend.clear();
            m_note.clear();
            m_add_name.clear();
            m_read.clear();
            return e;
        case kLobbyPage:
            m_friends = false;
            m_reporting = false;
            m_notice_done = status.notice.serial;
            m_line = 0;
            m_chat_back = 0;
            m_game_password.clear();
            return std::nullopt;
        case kFriendsPage:
            if (!m_friends) {
                show_friends(status, m_friend.empty() ? status.name : m_friend);
            }
            return std::nullopt;
        case kCreate:
            e.kind = OnlineEvent::Kind::Create;
            return e;
        case kJoin:
            return join(status, false);
        case kWatch:
            return join(status, true);
        case kReport:
            m_reporting = true;
            m_reason.clear();
            return std::nullopt;
        case kCancelReport:
            m_reporting = false;
            return std::nullopt;
        case kSendReport:
            return enter(status, kReason);
        default:
            break;
    }
    if (id >= kPersonRow && id < kPersonRow + static_cast<Id>(kPeopleRows)) {
        const std::size_t i = m_people_first + static_cast<std::size_t>(id - kPersonRow);
        if (i < status.people.size() && status.people[i] != status.name) {
            show_friends(status, status.people[i]);
        }
    } else if (id >= kGameRow && id < kGameRow + static_cast<Id>(kGameRows)) {
        const std::size_t i = m_games_first + static_cast<std::size_t>(id - kGameRow);
        if (i < status.games.size()) {
            m_line = 0;  // a report means one or the other
            if (m_game == status.games[i].code && !status.games[i].password) {
                return join(status, false);  // a second click joins
            }
            if (m_game != status.games[i].code) {
                m_game = status.games[i].code;
                m_game_password.clear();
            }
        }
    } else if (id >= kChatRow && id < kChatRow + static_cast<Id>(kChatRows)) {
        const std::size_t last = m_rows.size() > kChatRows ? m_rows.size() - kChatRows : 0;
        const std::size_t i = last - std::min(m_chat_back, last) + static_cast<std::size_t>(id - kChatRow);
        if (i < m_rows.size()) {
            m_line = m_line == m_rows[i].line ? 0 : m_rows[i].line;
            m_game.clear();
        }
        if (m_friends && std::any_of(status.notes.begin(), status.notes.end(),
                                     [&](const OnlineNote& n) { return n.id == m_line && n.from == status.name; })) {
            m_line = 0;  // one's own is not reported
        }
    } else if (m_friends) {
        return click_friends(status, id);
    }
    return std::nullopt;
}

std::optional<OnlineEvent> OnlineMenu::enter(const Status& status, Id id) {
    OnlineEvent e;
    if (id == kChat && !m_chat.empty() && status.state == State::SignedIn) {  // else the line stays
        e.kind = OnlineEvent::Kind::Say;
        e.text = std::exchange(m_chat, {});
        m_chat_back = 0;  // to see one's own line
        return e;
    }
    if (id == kNote && !m_note.empty() && status.state == State::SignedIn) {
        const OnlineFriend* one = chosen_friend(status);
        if (one == nullptr || one->at == OnlineFriend::Place::Offline) {
            return std::nullopt;  // the line stays
        }
        e.kind = OnlineEvent::Kind::Note;
        e.host = one->name;
        e.text = std::exchange(m_note, {});
        m_chat_back = 0;
        return e;
    }
    if (id == kAddName && m_add_name.size() >= kMinName) {
        e.kind = OnlineEvent::Kind::AddFriend;
        e.host = ui::to_utf8(std::exchange(m_add_name, {}));
        return e;
    }
    if (id == kReason && !m_reason.empty()) {
        m_reporting = false;
        m_form.set_focus(resting_field(status));
        e.text = std::exchange(m_reason, {});
        const OnlineGame* game = chosen_game(status);
        if (m_line != 0) {
            e.kind = m_friends ? OnlineEvent::Kind::ReportNote : OnlineEvent::Kind::ReportLine;
            e.line = m_line;
        } else if (game != nullptr) {
            e.kind = OnlineEvent::Kind::ReportGame;
            e.host = game->host;
        } else {
            return std::nullopt;  // the game is gone meanwhile
        }
        return e;
    }
    if (id == kGamePassword) {
        return join(status, false);
    }
    if ((id == kName || id == kPassword) && status.state == State::SignedOut && !m_name.empty() &&
        !m_password.empty()) {
        return click(status, kSignIn);
    }
    return std::nullopt;
}

void OnlineMenu::next_field(Id id) {
    constexpr std::array<Id, 10> kOrder = {kName, kPassword,     kNewName, kNewMail, kNewPassword,
                                           kChat, kGamePassword, kReason,  kAddName, kNote};
    const auto at = static_cast<std::size_t>(std::find(kOrder.begin(), kOrder.end(), id) - kOrder.begin());
    const auto& shown = m_form.widgets();
    for (std::size_t n = 1; n <= kOrder.size(); ++n) {
        const Id next = kOrder[(at + n) % kOrder.size()];
        if (std::any_of(shown.begin(), shown.end(), [&](const auto& w) { return w.id == next; })) {
            m_form.set_focus(next);
            return;
        }
    }
}

bool OnlineMenu::back() {
    return std::exchange(m_reporting, false);
}

void OnlineMenu::wheel(const Status& status, std::int32_t x, std::int32_t y, std::int32_t notches) {
    if (m_friends && kGames.contains(x, y)) {
        m_friends_first = ui::wheel_scroll(m_friends_first, status.friends.size(), kFriendRows, notches);
    } else if (m_friends && kPeople.contains(x, y)) {
        return;
    } else if (kGames.contains(x, y)) {
        m_games_first = ui::wheel_scroll(m_games_first, status.games.size(), kGameRows, notches);
    } else if (kPeople.contains(x, y)) {
        m_people_first = ui::wheel_scroll(m_people_first, status.people.size(), kPeopleRows, notches);
    } else if (kChatBox.contains(x, y)) {
        const std::size_t last = m_rows.size() > kChatRows ? m_rows.size() - kChatRows : 0;
        m_chat_back = last - ui::wheel_scroll(last - std::min(m_chat_back, last), m_rows.size(), kChatRows, notches);
    }
}

std::string* OnlineMenu::field_text(Id id) {
    switch (id) {
        case kName:
            return &m_name;
        case kPassword:
            return &m_password;
        case kNewName:
            return &m_new_name;
        case kNewMail:
            return &m_new_mail;
        case kNewPassword:
            return &m_new_password;
        case kChat:
            return &m_chat;
        case kGamePassword:
            return &m_game_password;
        case kReason:
            return &m_reason;
        case kAddName:
            return &m_add_name;
        case kNote:
            return &m_note;
        default:
            return nullptr;
    }
}

std::size_t OnlineMenu::field_limit(Id id) {
    switch (id) {
        case kName:
        case kNewName:
        case kAddName:
            return kMaxName;
        case kNewMail:
            return kMaxMail;
        case kPassword:
        case kNewPassword:
            return kMaxPassword;
        case kGamePassword:
            return net::kMaxPasswordLength;
        case kChat:
        case kReason:
        case kNote:
            return kMaxLine;
        default:
            return 0;
    }
}

std::optional<Id> OnlineMenu::resting_field(const Status& status) const {
    if (!m_rest_in_fields || status.state == State::SignedOut || status.state == State::SigningIn) {
        return std::nullopt;
    }
    if (m_reporting) {
        return kReason;
    }
    // A game with a password was chosen: what is typed next is that, and never belongs in the chat.
    if (const Target game = target(status); game.password || game.may_have) {
        return kGamePassword;
    }
    if (!m_friends) {
        return kChat;
    }
    const OnlineFriend* one = chosen_friend(status);
    if (one == nullptr) {
        return kAddName;
    }
    return one->at != OnlineFriend::Place::Offline ? std::optional(kNote) : std::nullopt;
}

}  // namespace o1602::app
