// SPDX-License-Identifier: GPL-3.0-or-later
//
// The online lobby within the multiplayer menu: signing in to the online service or making an
// account, then the open games of others, who is there, the chat, and reporting what does not belong
// there; on a page of their own the player's friends. It lays itself out on the multiplayer menu's
// form and answers clicks with OnlineEvents.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "online_service.hpp"

#include "o1602/ui/form.hpp"

namespace o1602::app {

struct OnlineEvent {
    enum class Kind : std::uint8_t {
        Back,      ///< to the search
        Create,    ///< create a game that the lobby lists
        Join,      ///< the game with invite code `text`, its `password`; `watch`: only to watch
        SignIn,    ///< `name`, `password`
        Register,  ///< `name`, `mail`, `password`
        Forgot,    ///< a link for a new password to `mail`
        SignOut,
        Say,           ///< `text`
        ReportLine,    ///< chat line `line` for the reason `text`
        ReportNote,    ///< message `line` of a friend for the reason `text`
        ReportGame,    ///< the game of `host` for the reason `text`
        AddFriend,     ///< asks `host` for friendship, or accepts
        RemoveFriend,  ///< ends, takes back, declines or unblocks: `host`
        Block,         ///< `host`
        Note,          ///< message `text` to `host`
        Invite,        ///< `host` to the game this computer is in
        Account,       ///< the account's page of the website
        Privacy,       ///< the website's page about privacy
    };
    Kind kind = Kind::Back;
    // In the game's encoding, as typed; `host` is UTF-8 as the service has it.
    std::string name{};
    std::string mail{};
    std::string password{};
    std::string text{};
    std::string host{};
    std::int64_t line = 0;
    bool watch = false;
};

/// The text of a notice of the service in the game's language.
[[nodiscard]] std::string online_text(const OnlineService::Notice& notice);

class OnlineMenu {
public:
    explicit OnlineMenu(ui::Form& form) : m_form(form) {}
    OnlineMenu(const OnlineMenu&) = delete;
    OnlineMenu& operator=(const OnlineMenu&) = delete;

    /// The menu shows it anew: the keys go to the field for them once it is laid out.
    void open() noexcept { m_in_lobby = false; }
    /// `font` wraps the chat (nullptr: the last one). `notice` (why a game was not joined) goes before
    /// what the service said.
    void layout(const OnlineService::Status& status, const ui::Font* font, const std::string& notice = {});
    [[nodiscard]] std::optional<OnlineEvent> click(const OnlineService::Status& status, ui::Form::Id id);
    /// Enter in field `id`.
    [[nodiscard]] std::optional<OnlineEvent> enter(const OnlineService::Status& status, ui::Form::Id id);
    /// Tab in field `id`: the next one shown.
    void next_field(ui::Form::Id id);
    /// Escape: closes the report if one is being written.
    bool back();
    /// The wheel at (x, y), design units.
    void wheel(const OnlineService::Status& status, std::int32_t x, std::int32_t y, std::int32_t notches);
    /// The text of a field, nullptr for any other Id.
    [[nodiscard]] std::string* field_text(ui::Form::Id id);
    [[nodiscard]] static std::size_t field_limit(ui::Form::Id id);
    /// The field that keeps the keys after a click elsewhere.
    [[nodiscard]] std::optional<ui::Form::Id> resting_field(const OnlineService::Status& status) const;
    /// MultiplayerMenu::rest_in_fields().
    void rest_in_fields(bool on) noexcept { m_rest_in_fields = on; }

private:
    void layout_accounts(const OnlineService::Status& status);
    void layout_lobby(const OnlineService::Status& status, const std::string& notice);
    void layout_games(const OnlineService::Status& status);
    void layout_chat(const OnlineService::Status& status);
    void layout_side(const OnlineService::Status& status, const std::string& notice);
    void layout_report();
    /// The state of the connection, `notice` or what the service said, in `box`. False: none of them.
    bool layout_notice(const OnlineService::Status& status, const std::string& notice, ui::Rect box);
    // The page of friends
    void layout_friends(const OnlineService::Status& status);
    void layout_friend(const OnlineService::Status& status, const std::string& notice);
    void show_friends(const OnlineService::Status& status, const std::string& name);
    [[nodiscard]] const OnlineFriend* chosen_friend(const OnlineService::Status& status) const;
    /// The newest that friend `name` wrote, if it was not seen yet.
    [[nodiscard]] const OnlineNote* unread(const OnlineService::Status& status, const std::string& name) const;
    /// The friends in the order shown: requests, who is there, the others.
    [[nodiscard]] static std::vector<const OnlineFriend*> friends_shown(const OnlineService::Status& status);
    std::optional<OnlineEvent> click_friends(const OnlineService::Status& status, ui::Form::Id id);
    /// What Join would join: a game chosen in the list, a friend's or one a friend invites to.
    struct Target {
        std::string code;
        bool play = false;
        bool watch = false;
        bool password = false;  ///< it has one
        bool may_have = false;  ///< it may have one: an invitation does not tell
    };
    [[nodiscard]] Target target(const OnlineService::Status& status) const;
    [[nodiscard]] const OnlineGame* chosen_game(const OnlineService::Status& status) const;
    [[nodiscard]] std::optional<OnlineEvent> join(const OnlineService::Status& status, bool watch) const;
    /// The lobby's chat, or the messages with the chosen friend, in rows.
    void wrap_chat(const OnlineService::Status& status);

    ui::Form& m_form;
    const ui::Font* m_font = nullptr;
    bool m_rest_in_fields = true;
    bool m_in_lobby = false;  ///< the lobby was laid out last
    // Signing in and making an account
    std::string m_name;
    std::string m_password;
    std::string m_new_name;
    std::string m_new_mail;
    std::string m_new_password;
    // The lobby
    std::string m_chat;
    std::string m_game_password;
    std::string m_game;       ///< invite code of the chosen game; empty: none
    std::int64_t m_line = 0;  ///< the chosen chat line or message; 0: none
    bool m_reporting = false;
    std::string m_reason;
    std::size_t m_games_first = 0;
    std::size_t m_people_first = 0;
    std::size_t m_chat_back = 0;  ///< rows scrolled back from the newest
    struct Row {
        std::int64_t line;
        std::string text;
    };
    std::vector<Row> m_rows;  ///< the chat wrapped
    /// What m_rows was made of: the newest line, their count, the friend, the page, the font.
    std::tuple<std::int64_t, std::size_t, std::string, bool, const ui::Font*> m_rows_for{-1, 0, {}, false, nullptr};
    // The page of friends
    bool m_friends = false;  ///< shown in place of the lobby
    std::string m_friend;    ///< the chosen one, UTF-8; empty: none
    std::string m_add_name;
    std::string m_note;
    std::size_t m_friends_first = 0;
    std::map<std::string, std::int64_t> m_read;  ///< by friend: the newest message seen
    std::uint64_t m_notice_done = 0;             ///< notices up to this one belong to what was chosen before
    std::optional<ui::Form::Id> m_sure;          ///< the button that asks whether to go on
};

}  // namespace o1602::app
