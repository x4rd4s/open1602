// SPDX-License-Identifier: GPL-3.0-or-later
#include "online_service.hpp"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <exception>
#include <utility>

#include "json.hpp"

#include "o1602/net/protocol.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

using annokit::update::HttpClient;
using Clock = std::chrono::steady_clock;

constexpr std::uint64_t kMaxAnswer = 512 * 1024;
constexpr std::size_t kMaxGames = 500;
constexpr std::size_t kMaxPeople = 2000;
constexpr std::size_t kMaxLines = 200;
constexpr std::size_t kMaxFriends = 1000;
constexpr std::size_t kMaxNotes = 200;
constexpr std::size_t kMaxText = 1000;  ///< bytes of any text of the service
// What the service takes (online/docs/api.md), characters.
constexpr std::size_t kMaxTitle = 60;
constexpr std::size_t kMaxGame = 60;
constexpr std::chrono::milliseconds kLongestRetry{60'000};
/// The program waits this long at its end for the own game to leave the list.
constexpr std::chrono::milliseconds kGoodbye{1'500};
/// Longer than the service lets a request for news wait (25 s).
constexpr std::chrono::seconds kStall{40};

/// A text of the service, as others wrote it: without control characters, not endless.
std::string clean(std::string text) {
    std::erase_if(text, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; });
    if (text.size() > kMaxText) {
        std::size_t end = kMaxText;
        while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0U) == 0x80U) {
            --end;  // not within a character
        }
        text.resize(end);
    }
    return text;
}

/// A whole number of the service, 0 if it is outside [0, most].
std::int64_t whole(std::int64_t number, std::int64_t most) {
    return number >= 0 && number <= most ? number : 0;
}
constexpr std::int64_t kMaxExact = 9007199254740991;  // what JSON holds for everyone: 2^53 - 1

std::string date(std::int64_t unix_seconds) {
    const std::chrono::sys_seconds time{std::chrono::seconds(unix_seconds)};
    const std::chrono::year_month_day day{std::chrono::floor<std::chrono::days>(time)};
    char text[32];
    std::snprintf(text, sizeof text, "%04d-%02u-%02u", static_cast<int>(day.year()), static_cast<unsigned>(day.month()),
                  static_cast<unsigned>(day.day()));
    return text;
}

/// The errors of the service that have a text of their own ("online.error.<code>").
constexpr std::array<std::string_view, 21> kErrors = {
    "name_taken", "name_invalid", "password_length", "wrong_password", "unconfirmed", "banned",         "busy",
    "not_found",  "mail_invalid", "too_many",        "signed_out",     "muted",       "mods",           "bad_request",
    "internal",   "no_https",     "offline",         "self",           "full",        "friend_offline", "no_player"};

std::string offer_body(const OnlineGame& g) {
    const auto flag = [](bool on) { return on ? "true" : "false"; };
    return "{\"code\":" + json_quote(g.code) + ",\"title\":" + json_quote(g.title) + ",\"game\":" + json_quote(g.game) +
           ",\"build\":" + json_quote(g.build) + ",\"players\":" + std::to_string(g.players) +
           ",\"slots\":" + std::to_string(g.slots) + ",\"mods\":" + std::to_string(g.mods) +
           ",\"started\":" + flag(g.started) + ",\"password\":" + flag(g.password) +
           ",\"join_running\":" + flag(g.join_running) + ",\"spectators\":" + flag(g.spectators) +
           ",\"friends_only\":" + flag(g.friends_only) + "}";
}

OnlineGame read_game(const Json& g) {
    OnlineGame game;
    game.host = clean(g.text("host"));
    game.code = clean(g.text("code"));
    game.title = clean(g.text("title"));
    game.game = clean(g.text("game"));
    game.build = clean(g.text("build"));
    game.players = static_cast<int>(whole(g.number("players"), 1000));
    game.slots = static_cast<int>(whole(g.number("slots"), 1000));
    game.started = g.flag("started");
    game.password = g.flag("password");
    game.join_running = g.flag("join_running");
    game.spectators = g.flag("spectators");
    return game;
}

using Place = OnlineFriend::Place;

constexpr std::array<std::pair<std::string_view, OnlineFriend::State>, 4> kFriendStates = {
    {{"friend", OnlineFriend::State::Friend},
     {"asked", OnlineFriend::State::Asked},
     {"asks", OnlineFriend::State::Asks},
     {"blocked", OnlineFriend::State::Blocked}}};
/// By Place.
constexpr std::array<std::string_view, 4> kPlaces = {"", "lobby", "game", "away"};

/// Nothing for a state this program does not know.
std::optional<OnlineFriend> read_friend(const Json& f) {
    const std::string state = f.text("state");
    const std::string at = f.text("at");
    OnlineFriend out;
    out.name = clean(f.text("name"));
    if (out.name.empty()) {
        return std::nullopt;
    }
    if (const Json* game = f.find("game")) {
        out.game = read_game(*game);
    }
    out.at = Place::Away;
    for (std::size_t i = 0; i < kPlaces.size(); ++i) {
        if (kPlaces[i] == at) {
            out.at = static_cast<Place>(i);
        }
    }
    for (const auto& [text, known] : kFriendStates) {
        if (text == state) {
            out.state = known;
            return out;
        }
    }
    return std::nullopt;
}

}  // namespace

std::string online_build() {
    char text[17];
    std::snprintf(text, sizeof text, "%016" PRIx64, net::simulation_build());
    return text;
}

OnlineGame online_game(const net::GameInfo& info, std::string code, std::size_t mods) {
    // The game's texts have one byte per character: cut before they become UTF-8.
    OnlineGame g;
    g.code = std::move(code);
    g.title = ui::to_utf8(info.title.substr(0, kMaxTitle));
    g.game = ui::to_utf8(info.game.substr(0, kMaxGame));
    g.build = online_build();
    g.players = info.players;
    g.slots = info.slots;
    g.started = info.started;
    g.password = info.password;
    g.join_running = info.join_running;
    g.spectators = info.spectators;
    g.mods = static_cast<int>(mods);
    return g;
}

OnlineService::OnlineService(Config config) : m_config(std::move(config)), m_token(m_config.token) {
    if (!m_token.empty()) {
        m_status.state = State::SigningIn;
    }
    const auto run = [this](void (OnlineService::*work)()) {
        return std::thread([this, work] {
            try {
                (this->*work)();
            } catch (const std::exception& e) {
                std::fprintf(stderr, "online: %s\n", e.what());
                tell("online.error.internal");
            }
        });
    };
    m_talker = run(&OnlineService::talk);
    m_listener = run(&OnlineService::listen);
}

OnlineService::~OnlineService() {
    {
        const std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    m_listener.join();
    m_talker.join();
}

bool OnlineService::update(Status& status) {
    const std::lock_guard lock(m_mutex);
    if (!m_changed) {
        return false;
    }
    m_changed = false;
    status = m_status;
    return true;
}

std::string OnlineService::token() const {
    const std::lock_guard lock(m_mutex);
    return m_token;
}

void OnlineService::set(const std::function<void(Status&)>& change) {
    const std::lock_guard lock(m_mutex);
    change(m_status);
    m_changed = true;
}

void OnlineService::tell(std::string key, std::vector<std::string> values) {
    set([&](Status& s) { s.notice = Notice{std::move(key), std::move(values), s.notice.serial + 1}; });
}

void OnlineService::tell_error(const Reply& reply) {
    if (reply.error == "banned" && reply.body) {
        tell("online.error.banned",
             {date(whole(reply.body->number("until"), 253402300799)), clean(reply.body->text("reason"))});
        return;
    }
    const bool known = std::find(kErrors.begin(), kErrors.end(), reply.error) != kErrors.end();
    tell("online.error." + (known ? reply.error : std::string("internal")));
}

// --- What the menu asks for ---

void OnlineService::go(Place place) {
    const std::lock_guard lock(m_mutex);
    if (m_place != place) {
        m_place = place;
        m_wake.notify_all();
    }
}

void OnlineService::add(Job job) {
    const std::lock_guard lock(m_mutex);
    m_jobs.push_back(std::move(job));
    m_wake.notify_all();
}

void OnlineService::sign_in(const std::string& name, const std::string& password) {
    set([](Status& s) { s.state = State::SigningIn; });
    add([this,
         body = "{\"name\":" + json_quote(name) + ",\"password\":" + json_quote(password) + "}"](HttpClient& http) {
        const Reply r = call(http, "POST", "session", body, {});
        const std::string token = r.ok() && r.body ? r.body->text("token") : std::string{};
        if (token.empty() || token.size() > 200) {
            set([](Status& s) { s.state = State::SignedOut; });
            tell_error(r);
            return;
        }
        const std::lock_guard lock(m_mutex);
        m_token = token;
        m_rev = m_chat = m_note = 0;
        m_friends.clear();
        m_offer_changed = m_offer.has_value();
        m_refused = false;
        const std::uint64_t serial = m_status.notice.serial;
        m_status = {};
        m_status.state = State::SignedIn;
        m_status.name = clean(r.body->text("name"));
        m_status.notice.serial = serial;
        m_changed = true;
        m_wake.notify_all();
    });
}

void OnlineService::register_account(const std::string& name, const std::string& mail, const std::string& password) {
    add([this, body = "{\"name\":" + json_quote(name) + ",\"mail\":" + json_quote(mail) + ",\"password\":" +
                      json_quote(password) + ",\"lang\":" + json_quote(m_config.lang) + "}"](HttpClient& http) {
        const Reply r = call(http, "POST", "register", body, {});
        r.ok() ? tell("online.registered") : tell_error(r);
    });
}

void OnlineService::forgot_password(const std::string& mail) {
    add([this,
         body = "{\"mail\":" + json_quote(mail) + ",\"lang\":" + json_quote(m_config.lang) + "}"](HttpClient& http) {
        const Reply r = call(http, "POST", "forgot", body, {});
        r.ok() ? tell("online.reset_sent") : tell_error(r);
    });
}

void OnlineService::sign_out() {
    std::string token;
    {
        const std::lock_guard lock(m_mutex);
        token = m_token;
    }
    // Here at once, there as soon as it can be reached.
    signed_out(token);
    add([this, token](HttpClient& http) { (void)call(http, "DELETE", "session", {}, token); });
}

void OnlineService::request(std::string path, std::string body, Notice done) {
    add([this, path = std::move(path), body = std::move(body), done = std::move(done)](HttpClient& http) {
        if (const Reply r = call_signed_in(http, "POST", path, body); !r.ok()) {
            tell_error(r);
        } else if (!done.key.empty()) {
            tell(done.key, done.values);
        }
    });
}

void OnlineService::say(const std::string& text) {
    request("chat", "{\"text\":" + json_quote(text) + "}", {});
}

void OnlineService::report_line(std::int64_t id, const std::string& reason) {
    request("reports", "{\"line\":" + std::to_string(id) + ",\"reason\":" + json_quote(reason) + "}",
            {"online.reported", {}});
}

void OnlineService::report_note(std::int64_t id, const std::string& reason) {
    request("reports", "{\"note\":" + std::to_string(id) + ",\"reason\":" + json_quote(reason) + "}",
            {"online.reported", {}});
}

void OnlineService::report_game(const std::string& host, const std::string& reason) {
    request("reports", "{\"host\":" + json_quote(host) + ",\"reason\":" + json_quote(reason) + "}",
            {"online.reported", {}});
}

void OnlineService::add_friend(const std::string& name) {
    request("friends", "{\"name\":" + json_quote(name) + ",\"action\":\"add\"}", {});
}

void OnlineService::remove_friend(const std::string& name) {
    request("friends", "{\"name\":" + json_quote(name) + ",\"action\":\"remove\"}", {});
}

void OnlineService::block(const std::string& name) {
    request("friends", "{\"name\":" + json_quote(name) + ",\"action\":\"block\"}", {});
}

void OnlineService::send_note(const std::string& to, const std::string& text) {
    request("notes", "{\"to\":" + json_quote(to) + ",\"text\":" + json_quote(text) + "}", {});
}

void OnlineService::invite(const std::string& to, const std::string& code) {
    request("notes",
            "{\"to\":" + json_quote(to) + ",\"code\":" + json_quote(code) + ",\"build\":" + json_quote(online_build()) +
                "}",
            {"online.invited", {to}});
}

void OnlineService::offer(std::optional<OnlineGame> game) {
    const std::lock_guard lock(m_mutex);
    if (m_offer != game) {
        m_offer = std::move(game);
        m_offer_changed = true;
        m_refused = false;
        m_wake.notify_all();
    }
}

// --- Requests ---

OnlineService::Reply OnlineService::call(HttpClient& http, std::string_view method, std::string_view path,
                                         const std::string& body, const std::string& token,
                                         const std::function<bool()>& on) {
    annokit::update::HttpRequest request;
    request.url = m_config.url + "/api/v1/" + std::string(path);
    request.method = method;
    request.user_agent = m_config.user_agent;
    request.headers = {"Accept: application/json"};
    if (!token.empty()) {
        request.headers.push_back("Authorization: Bearer " + token);
    }
    if (!body.empty()) {
        request.headers.emplace_back("Content-Type: application/json");
        request.body = body;
    }
    request.max_size = kMaxAnswer;
    request.stall_timeout = kStall;
    request.progress = [&](std::uint64_t, std::uint64_t) { return on ? on() : !m_stop.load(); };
    auto answer = http.send(request);
    Reply reply;
    if (!answer) {
        if (answer.error().code != annokit::core::ErrorCode::Cancelled) {
            std::fprintf(stderr, "online: %s\n", answer.error().message.c_str());
        }
        reply.error = "offline";
        return reply;
    }
    reply.status = answer->status;
    if (auto json = Json::parse({reinterpret_cast<const char*>(answer->body.data()), answer->body.size()})) {
        reply.body = std::make_shared<const Json>(std::move(*json));
    }
    if (!reply.ok()) {
        reply.error = reply.body ? reply.body->text("error") : std::string{};
        std::fprintf(stderr, "online: %s %s: %d\n", std::string(method).c_str(),
                     std::string(path.substr(0, path.find('?'))).c_str(), reply.status);
    }
    return reply;
}

OnlineService::Reply OnlineService::call_signed_in(HttpClient& http, std::string_view method, std::string_view path,
                                                   const std::string& body, const std::function<bool()>& on) {
    const std::string token = this->token();
    if (token.empty()) {
        return Reply{401, "signed_out", nullptr};
    }
    Reply r = call(http, method, path, body, token, on);
    if (r.status == 401) {
        signed_out(token);
    }
    return r;
}

void OnlineService::signed_out(const std::string& token) {
    const std::lock_guard lock(m_mutex);
    if (m_token != token) {
        return;  // signed in anew meanwhile
    }
    m_token.clear();
    m_listed = false;
    Notice notice = std::move(m_status.notice);
    m_status = {};
    m_status.notice = std::move(notice);
    m_changed = true;
    m_wake.notify_all();
}

// --- The two threads ---

void OnlineService::listen() {
    auto http = m_config.client();
    if (!http) {
        return;  // the talking thread says so
    }
    auto retry = m_config.retry;
    while (true) {
        std::string path;
        std::string token;
        Place place = Place::Offline;
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [&] {
                return m_stop || (m_place != Place::Offline && !m_token.empty() && m_status.state != State::SigningIn);
            });
            if (m_stop) {
                return;
            }
            place = m_place;
            path = "lobby?rev=" + std::to_string(m_rev) + "&chat=" + std::to_string(m_chat) +
                   "&note=" + std::to_string(m_note) + "&friends=" + m_friends +
                   "&at=" + std::string(kPlaces[static_cast<std::size_t>(place)]);
            token = m_token;
        }
        const auto wanted = [&] {
            const std::lock_guard lock(m_mutex);
            return !m_stop && m_place == place && m_token == token;
        };
        const Reply r = call_signed_in(**http, "GET", path, {}, wanted);
        if (r.ok() && r.body) {
            retry = m_config.retry;
            if (wanted()) {
                take_news(*r.body);
            }
            continue;
        }
        if (r.status == 401) {
            tell("online.error.signed_out");
            continue;
        }
        std::unique_lock lock(m_mutex);
        if (m_place != place || m_token != token) {
            continue;
        }
        m_status.state = State::Lost;
        m_changed = true;
        m_wake.wait_for(lock, retry, [&] { return m_stop || m_place != place; });
        retry = std::min(retry * 2, kLongestRetry);
    }
}

void OnlineService::take_news(const Json& news) {
    const std::lock_guard lock(m_mutex);
    m_status.state = State::SignedIn;
    if (m_status.notice.key == "online.error.offline") {
        m_status.notice.key.clear();  // it is there again
    }
    m_changed = true;
    m_rev = whole(news.number("rev"), kMaxExact);
    m_chat = whole(news.number("chat"), kMaxExact);
    if (news.find("games") != nullptr) {
        m_status.games.clear();
        for (const Json& g : news.list("games")) {
            if (m_status.games.size() == kMaxGames) {
                break;
            }
            m_status.games.push_back(read_game(g));
        }
    }
    if (news.find("people") != nullptr) {
        m_status.people.clear();
        for (const Json& name : news.list("people")) {
            if (m_status.people.size() == kMaxPeople) {
                break;
            }
            m_status.people.push_back(clean(name.text()));
        }
    }
    if (news.find("friends") != nullptr) {
        m_status.friends.clear();
        for (const Json& f : news.list("friends")) {
            if (m_status.friends.size() == kMaxFriends) {
                break;
            }
            if (auto one = read_friend(f)) {
                m_status.friends.push_back(std::move(*one));
            }
        }
    }
    m_friends = news.text("friends_rev");
    if (m_friends.size() > 40 || m_friends.find_first_not_of("0123456789abcdef") != std::string::npos) {
        m_friends.clear();  // it goes into the next address
    }
    for (const Json& n : news.list("notes")) {
        m_status.notes.push_back(OnlineNote{whole(n.number("id"), kMaxExact), clean(n.text("from")),
                                            clean(n.text("to")), clean(n.text("text")), clean(n.text("code")),
                                            clean(n.text("build")), m_note != 0});
        if (m_status.notes.size() > kMaxNotes) {
            m_status.notes.pop_front();
        }
    }
    m_note = whole(news.number("note"), kMaxExact);
    for (const Json& line : news.list("lines")) {
        m_status.lines.push_back(
            OnlineLine{whole(line.number("id"), kMaxExact), clean(line.text("name")), clean(line.text("text"))});
        if (m_status.lines.size() > kMaxLines) {
            m_status.lines.pop_front();
        }
    }
    // Who is blocked is not read either, nor what they wrote before.
    std::erase_if(m_status.lines, [&](const OnlineLine& line) {
        return std::any_of(m_status.friends.begin(), m_status.friends.end(), [&](const OnlineFriend& f) {
            return f.state == OnlineFriend::State::Blocked && f.name == line.name;
        });
    });
}

void OnlineService::talk() {
    auto http = m_config.client();
    if (!http) {
        std::fprintf(stderr, "online: %s\n", http.error().message.c_str());
        set([](Status& s) { s.state = State::SignedOut; });
        tell("online.error.no_https");
        return;
    }
    check_sign_in(**http);
    Clock::time_point offer_at = Clock::now();  // the next time the own game may, or must, be sent
    Clock::time_point changed_at = offer_at;
    while (true) {
        Job job;
        bool offer = false;
        {
            std::unique_lock lock(m_mutex);
            const auto stands = [&] { return m_offer && !m_refused && !m_token.empty(); };
            const auto due = [&] {
                return (m_offer_changed && Clock::now() >= changed_at) || (stands() && Clock::now() >= offer_at);
            };
            while (!m_stop && m_jobs.empty() && !due()) {
                if (m_offer_changed || stands()) {
                    m_wake.wait_until(lock, m_offer_changed ? changed_at : offer_at);
                } else {
                    m_wake.wait(lock);
                }
            }
            if (m_stop) {
                lock.unlock();
                withdraw_at_end(**http);
                return;
            }
            if (!m_jobs.empty()) {
                job = std::move(m_jobs.front());
                m_jobs.pop_front();
            } else {
                offer = true;
            }
        }
        if (offer) {
            send_offer(**http);
            changed_at = Clock::now() + m_config.offer_gap;
            offer_at = Clock::now() + m_config.alive;
        } else {
            job(**http);
        }
    }
}

void OnlineService::check_sign_in(HttpClient& http) {
    if (token().empty()) {
        return;
    }
    const Reply r = call_signed_in(http, "GET", "me", {});
    if (r.status == 401) {
        tell("online.error.signed_out");
        return;
    }
    // Not reached now: the lobby tries on.
    set([&](Status& s) {
        s.state = r.ok() ? State::SignedIn : State::Lost;
        s.name = r.ok() && r.body ? clean(r.body->text("name")) : std::string{};
    });
    m_wake.notify_all();
}

void OnlineService::send_offer(HttpClient& http) {
    std::optional<OnlineGame> game;
    bool listed = false;
    {
        const std::lock_guard lock(m_mutex);
        m_offer_changed = false;
        game = m_offer;
        listed = m_listed;
        if (m_token.empty()) {
            return;  // sign_in() sends it
        }
        m_listed = listed || game.has_value();  // from the request on, whether or not an answer comes
    }
    if (!game) {
        if (listed) {
            const Reply r = call_signed_in(http, "DELETE", "game", {});
            const std::lock_guard lock(m_mutex);
            m_listed = !r.ok();
        }
        return;
    }
    const Reply r = call_signed_in(http, "PUT", "game", offer_body(*game));
    if (!r.ok() && r.status != 0 && r.status < 500 && r.status != 429) {
        tell_error(r);
        const std::lock_guard lock(m_mutex);
        m_refused = m_offer == game;  // not asked again until the game changes
    }
}

void OnlineService::withdraw_at_end(HttpClient& http) {
    std::string token;
    {
        const std::lock_guard lock(m_mutex);
        token = m_listed ? m_token : std::string{};
    }
    if (!token.empty()) {
        const auto until = Clock::now() + kGoodbye;
        (void)call(http, "DELETE", "game", {}, token, [until] { return Clock::now() < until; });
    }
}

std::vector<OnlineService::Notice> online_hints(const OnlineService::Status& before, const OnlineService::Status& now) {
    std::vector<OnlineService::Notice> out;
    const auto asks = [](const OnlineService::Status& s, const std::string& name) {
        return std::any_of(s.friends.begin(), s.friends.end(), [&](const OnlineFriend& f) {
            return f.state == OnlineFriend::State::Asks && f.name == name;
        });
    };
    for (const OnlineFriend& f : now.friends) {
        if (f.state == OnlineFriend::State::Asks && !asks(before, f.name)) {
            out.push_back({"online.hint_asks", {f.name}});
        }
    }
    const std::int64_t known = before.notes.empty() ? 0 : before.notes.back().id;
    for (const OnlineNote& n : now.notes) {
        if (n.id > known && n.fresh && n.from != now.name) {
            out.push_back(n.code.empty() ? OnlineService::Notice{"online.hint_note", {n.from, n.text}}
                                         : OnlineService::Notice{"online.hint_invite", {n.from}});
        }
    }
    return out;
}

}  // namespace o1602::app
