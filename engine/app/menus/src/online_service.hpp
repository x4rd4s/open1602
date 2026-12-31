// SPDX-License-Identifier: GPL-3.0-or-later
//
// The game's side of the online service (online/docs/api.md): the player's account, the open games of
// others, the lobby's chat, the player's friends, and the own game's entry in the list. The requests run beside the
// game on two threads of their own, one that waits for news and one for everything else; the menu reads status() every
// frame. All texts here are UTF-8.
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "annokit/core/result.hpp"
#include "annokit/update/http.hpp"

#include "o1602/net/lan.hpp"

namespace o1602::app {

class Json;

/// A game in the list.
struct OnlineGame {
    std::string host;
    std::string code;  ///< the invite code
    std::string title;
    std::string game;
    std::string build;  ///< online_build(); only the same one can join
    int players = 0;
    int slots = 0;
    bool started = false;
    bool password = false;
    bool join_running = false;
    bool spectators = false;
    int mods = 0;               ///< (own game) with some, the service takes it for friends only
    bool friends_only = false;  ///< (own game) only friends see it
    friend bool operator==(const OnlineGame&, const OnlineGame&) = default;
};

struct OnlineLine {
    std::int64_t id = 0;
    std::string name;
    std::string text;
};

/// Another player in the player's list.
struct OnlineFriend {
    enum class State : std::uint8_t {
        Friend,
        Asked,  ///< the player asked for friendship; no answer yet, or none that is told
        Asks,   ///< asks the player
        Blocked,
    };
    enum class Place : std::uint8_t { Offline, Lobby, Game, Away };
    std::string name;
    State state = State::Friend;
    // Known of friends only:
    Place at = Place::Offline;
    std::optional<OnlineGame> game;  ///< the one the friend hosts
};

/// A message between two friends, or an invitation to a game.
struct OnlineNote {
    std::int64_t id = 0;
    std::string from;
    std::string to;
    std::string text;
    std::string code;   ///< the invite code; empty: a message
    std::string build;  ///< of the game invited to
    bool fresh = true;  ///< came while the player was there, not from before
};

/// The game of an own lobby for the list; `mods`: how many it needs.
[[nodiscard]] OnlineGame online_game(const net::GameInfo& info, std::string code, std::size_t mods);
/// This program's simulation as the list names it.
[[nodiscard]] std::string online_build();

class OnlineService {
public:
    enum class State : std::uint8_t {
        SignedOut,
        SigningIn,  ///< or checking the sign-in of last time
        SignedIn,
        Lost,  ///< signed in, but the service cannot be reached now; it tries again
    };
    /// Something to tell the player: a key of the catalogues ("online.registered",
    /// "online.error.wrong_password") and what goes into it.
    struct Notice {
        std::string key;
        std::vector<std::string> values;
        std::uint64_t serial = 0;  ///< counts up with each notice; 0: none yet
    };
    struct Status {
        State state = State::SignedOut;
        std::string name;  ///< of the account, once known
        Notice notice;
        std::vector<OnlineGame> games;
        std::vector<std::string> people;
        std::deque<OnlineLine> lines;  ///< newest last
        std::vector<OnlineFriend> friends;
        std::deque<OnlineNote> notes;  ///< newest last
    };
    using ClientFactory = std::function<annokit::core::Result<std::unique_ptr<annokit::update::HttpClient>>()>;
    struct Config {
        std::string url;    ///< "https://play.example.org"
        std::string token;  ///< of last time; empty: signed out
        std::string user_agent = "open1602";
        std::string lang = "en";  ///< of the mails
        ClientFactory client = annokit::update::system_http_client;
        std::chrono::milliseconds retry{2'000};      ///< after a failure, doubled each time up to a minute
        std::chrono::milliseconds alive{30'000};     ///< how often the own game is confirmed
        std::chrono::milliseconds offer_gap{2'000};  ///< changes of the own game are sent at most this often
    };

    explicit OnlineService(Config config);
    ~OnlineService();
    OnlineService(const OnlineService&) = delete;
    OnlineService& operator=(const OnlineService&) = delete;

    /// Copies the status if it changed since the last call; whether it did.
    bool update(Status& status);
    /// The sign-in to remember for next time (empty: none).
    [[nodiscard]] std::string token() const;

    /// Where the player is, as friends see it. In the lobby everyone sees the player, and its news come;
    /// elsewhere only those of friends, and Offline none.
    void go(OnlineFriend::Place place);
    void sign_in(const std::string& name, const std::string& password);
    /// An account becomes usable once the link in the mail is opened.
    void register_account(const std::string& name, const std::string& mail, const std::string& password);
    void forgot_password(const std::string& mail);
    void sign_out();
    void say(const std::string& text);
    void report_line(std::int64_t id, const std::string& reason);
    void report_note(std::int64_t id, const std::string& reason);
    void report_game(const std::string& host, const std::string& reason);
    /// Asks a player for friendship, or accepts.
    void add_friend(const std::string& name);
    /// Ends a friendship, takes a request back, declines one, or lifts a block.
    void remove_friend(const std::string& name);
    void block(const std::string& name);
    void send_note(const std::string& to, const std::string& text);
    /// To the game with this invite code.
    void invite(const std::string& to, const std::string& code);
    /// The own game for the list, or nothing any more. Cheap to call every frame.
    void offer(std::optional<OnlineGame> game);

private:
    struct Reply {
        int status = 0;  ///< 0: no answer
        std::string error;
        std::shared_ptr<const Json> body;
        [[nodiscard]] bool ok() const noexcept { return status >= 200 && status < 300; }
    };
    /// Something to do for the talking thread.
    using Job = std::function<void(annokit::update::HttpClient&)>;

    void listen();
    void talk();
    void add(Job job);
    /// A request of a signed-in player for the talking thread: `done` is told when it went well (empty:
    /// nothing), an error in any case.
    void request(std::string path, std::string body, Notice done);
    /// One request, with `token` if there is one. `on` stops it by returning false; without one it
    /// stops when the program ends.
    Reply call(annokit::update::HttpClient& http, std::string_view method, std::string_view path,
               const std::string& body, const std::string& token, const std::function<bool()>& on = {});
    /// A request of a signed-in player; an answer that the sign-in is over ends it.
    Reply call_signed_in(annokit::update::HttpClient& http, std::string_view method, std::string_view path,
                         const std::string& body, const std::function<bool()>& on = {});
    void check_sign_in(annokit::update::HttpClient& http);
    void send_offer(annokit::update::HttpClient& http);
    /// The program ends: the own game leaves the list at once, not only when nobody confirms it.
    void withdraw_at_end(annokit::update::HttpClient& http);
    void take_news(const Json& news);
    void set(const std::function<void(Status&)>& change);
    void tell(std::string key, std::vector<std::string> values = {});
    void tell_error(const Reply& reply);
    void signed_out(const std::string& token);

    const Config m_config;
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    // Guarded by m_mutex:
    Status m_status;
    bool m_changed = true;
    std::string m_token;
    OnlineFriend::Place m_place = OnlineFriend::Place::Offline;
    std::int64_t m_rev = 0;
    std::int64_t m_chat = 0;
    std::int64_t m_note = 0;
    std::string m_friends;  ///< which list of friends is here
    std::deque<Job> m_jobs;
    std::optional<OnlineGame> m_offer;
    bool m_offer_changed = false;
    bool m_refused = false;  ///< the service does not take the offer as it is
    bool m_listed = false;   ///< the service has, or may have, the offer
    std::atomic<bool> m_stop{false};
    std::thread m_listener;
    std::thread m_talker;
};

/// What happened among friends between two statuses that a player in a game should hear of: requests,
/// messages and invitations.
[[nodiscard]] std::vector<OnlineService::Notice> online_hints(const OnlineService::Status& before,
                                                              const OnlineService::Status& now);

}  // namespace o1602::app
