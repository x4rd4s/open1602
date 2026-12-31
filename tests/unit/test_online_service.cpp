// SPDX-License-Identifier: GPL-3.0-or-later
// The game's side of the online service (engine/app/menus/src/online_service.hpp) against a fake
// service: signing in and out, the lobby's news, the own game in the list, and answers nobody should trust.

#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../test_framework.hpp"
#include "online_service.hpp"

using namespace std::chrono_literals;
namespace update = annokit::update;
using o1602::app::OnlineGame;
using o1602::app::OnlineService;
using Place = o1602::app::OnlineFriend::Place;
using State = OnlineService::State;

namespace {

/// The service: answers by "METHOD path"; a request for news waits until there are some.
struct Fake {
    struct Answer {
        int status = 204;  ///< 0: cannot be reached
        std::string body;
    };
    std::mutex mutex;
    std::map<std::string, Answer> answers;
    std::vector<std::string> news;      ///< answers to requests for news, in order
    std::vector<std::string> requests;  ///< "METHOD path body", those for news without "body"
    std::vector<std::string> tokens;    ///< the Authorization header of each

    void answer(const std::string& what, int status, std::string body = {}) {
        const std::lock_guard lock(mutex);
        answers[what] = Answer{status, std::move(body)};
    }
    void add_news(std::string body) {
        const std::lock_guard lock(mutex);
        news.push_back(std::move(body));
    }
    int count(const std::string& start) {
        const std::lock_guard lock(mutex);
        int n = 0;
        for (const std::string& r : requests) {
            n += r.starts_with(start) ? 1 : 0;
        }
        return n;
    }
};

class FakeHttp final : public update::HttpClient {
public:
    explicit FakeHttp(std::shared_ptr<Fake> fake) : m_fake(std::move(fake)) {}

    annokit::core::Result<update::HttpAnswer> send(const update::HttpRequest& request) override {
        const std::string root = "https://play.example.org/api/v1/";
        CHECK(request.url.starts_with(root));
        const std::string path = request.url.substr(root.size());
        const bool lobby = path.starts_with("lobby?");
        std::string token;
        for (const std::string& h : request.headers) {
            if (h.starts_with("Authorization: ")) {
                token = h.substr(15);
            }
        }
        std::unique_lock lock(m_fake->mutex);
        m_fake->requests.push_back(request.method + " " + path + (request.body.empty() ? "" : " " + request.body));
        m_fake->tokens.push_back(token);
        while (lobby && m_fake->news.empty() && !m_fake->answers.contains("GET lobby")) {
            lock.unlock();
            if (!request.progress(0, 0)) {
                return annokit::core::make_error(annokit::core::ErrorCode::Cancelled, "cancelled");
            }
            std::this_thread::sleep_for(1ms);
            lock.lock();
        }
        Fake::Answer answer;
        if (lobby && !m_fake->answers.contains("GET lobby")) {
            answer = Fake::Answer{200, m_fake->news.front()};
            m_fake->news.erase(m_fake->news.begin());
        } else if (const auto it = m_fake->answers.find(lobby ? "GET lobby" : request.method + " " + path);
                   it != m_fake->answers.end()) {
            answer = it->second;
        }
        if (answer.status == 0) {
            return annokit::core::make_error(annokit::core::ErrorCode::PlatformError, "not reached");
        }
        return update::HttpAnswer{answer.status, {answer.body.begin(), answer.body.end()}};
    }

private:
    std::shared_ptr<Fake> m_fake;
};

OnlineService::Config config(const std::shared_ptr<Fake>& fake, std::string token = {}) {
    OnlineService::Config c;
    c.url = "https://play.example.org";
    c.token = std::move(token);
    c.client = [fake]() -> annokit::core::Result<std::unique_ptr<update::HttpClient>> {
        return std::unique_ptr<update::HttpClient>(std::make_unique<FakeHttp>(fake));
    };
    c.retry = 5ms;
    c.alive = 40ms;
    c.offer_gap = 1ms;
    return c;
}

bool wait_for(const std::function<bool()>& done) {
    for (int i = 0; i < 2000; ++i) {
        if (done()) {
            return true;
        }
        std::this_thread::sleep_for(5ms);
    }
    return false;
}

/// Waits until the status is as asked for.
bool until(OnlineService& service, OnlineService::Status& status,
           const std::function<bool(const OnlineService::Status&)>& as) {
    return wait_for([&] {
        (void)service.update(status);
        return as(status);
    });
}

OnlineGame game() {
    OnlineGame g;
    g.code = "ABCD1234";
    g.title = "Merles \"Runde\"";
    g.game = "Endlos";
    g.build = o1602::app::online_build();
    g.players = 1;
    g.slots = 4;
    return g;
}

}  // namespace

TEST_CASE("online: signing in, the lobby's news and signing out") {
    const auto fake = std::make_shared<Fake>();
    fake->answer("POST session", 200, R"({"token":"secret","name":"Merle"})");
    fake->add_news(R"({"rev":3,"chat":7,"games":[{"host":"Ben","code":"AAAA1111","title":"Insel","game":"Endlos",
        "build":"0123456789abcdef","players":2,"slots":4,"password":true}],"people":["Ben","Merle"],
        "lines":[{"id":7,"time":1,"name":"Ben","text":"Moin"}]})");
    OnlineService service(config(fake));
    OnlineService::Status s;
    REQUIRE(service.update(s));
    CHECK(s.state == State::SignedOut);
    CHECK(!service.update(s));  // nothing new

    service.go(Place::Lobby);
    service.sign_in("Merle", "a long \"password\"");
    REQUIRE(until(service, s, [](const auto& now) { return !now.games.empty(); }));
    CHECK(s.state == State::SignedIn);
    CHECK(s.name == "Merle");
    CHECK(service.token() == "secret");
    CHECK(s.games[0].host == "Ben");
    CHECK(s.games[0].code == "AAAA1111");
    CHECK(s.games[0].password);
    CHECK(!s.games[0].started);
    CHECK(s.people.size() == 2);
    REQUIRE(s.lines.size() == 1);
    CHECK(s.lines[0].text == "Moin");
    CHECK(fake->count(R"(POST session {"name":"Merle","password":"a long \"password\""})") == 1);

    // The next request starts where the news ended; what they leave out stays.
    fake->add_news(R"({"rev":3,"chat":8,"lines":[{"id":8,"time":2,"name":"Merle","text":"Hallo"}]})");
    REQUIRE(until(service, s, [](const auto& now) { return now.lines.size() == 2; }));
    CHECK(s.games.size() == 1);
    CHECK(wait_for([&] { return fake->count("GET lobby?rev=3&chat=8&note=0&friends=&at=lobby") == 1; }));

    service.sign_out();
    CHECK(service.token().empty());
    REQUIRE(service.update(s));
    CHECK(s.state == State::SignedOut);
    CHECK(s.games.empty());
    REQUIRE(wait_for([&] { return fake->count("DELETE session") == 1; }));
    const std::lock_guard lock(fake->mutex);
    CHECK(fake->tokens.front().empty());
    CHECK(fake->tokens.back() == "Bearer secret");
}

TEST_CASE("online: refusals are told, a ban with its end and its reason") {
    const auto fake = std::make_shared<Fake>();
    OnlineService service(config(fake));
    OnlineService::Status s;
    const auto after = [&](std::uint64_t serial) {
        return until(service, s, [&](const auto& now) { return now.notice.serial == serial; });
    };
    fake->answer("POST session", 403, R"({"error":"banned","until":1798761600,"reason":"Beleidigung"})");
    service.sign_in("Merle", "0123456789");
    REQUIRE(after(1));
    CHECK(s.state == State::SignedOut);
    CHECK(s.notice.key == "online.error.banned");
    CHECK(s.notice.values == std::vector<std::string>({"2027-01-01", "Beleidigung"}));
    fake->answer("POST session", 502, "<html>Bad gateway</html>");
    service.sign_in("Merle", "0123456789");
    REQUIRE(after(2));
    CHECK(s.notice.key == "online.error.internal");
    fake->answer("POST session", 0);
    service.sign_in("Merle", "0123456789");
    REQUIRE(after(3));
    CHECK(s.notice.key == "online.error.offline");
    fake->answer("POST register", 409, R"({"error":"name_taken"})");
    service.register_account("Merle", "merle@example.org", "0123456789");
    REQUIRE(after(4));
    CHECK(s.notice.key == "online.error.name_taken");
    fake->answer("POST register", 204);
    service.register_account("Merle2", "merle@example.org", "0123456789");
    REQUIRE(after(5));
    CHECK(s.notice.key == "online.registered");
}

TEST_CASE("online: the sign-in of last time holds until the service says otherwise") {
    const auto fake = std::make_shared<Fake>();
    fake->answer("GET me", 0);
    fake->answer("GET lobby", 0);
    OnlineService service(config(fake, "old"));
    OnlineService::Status s;
    service.go(Place::Lobby);
    // Not reached: kept, and tried again.
    REQUIRE(until(service, s, [](const auto& now) { return now.state == State::Lost; }));
    REQUIRE(wait_for([&] { return fake->count("GET lobby") >= 2; }));
    CHECK(service.token() == "old");
    // Refused: over.
    fake->answer("GET lobby", 401, R"({"error":"signed_out"})");
    REQUIRE(until(service, s, [](const auto& now) { return now.notice.serial > 0; }));
    CHECK(s.state == State::SignedOut);
    CHECK(s.notice.key == "online.error.signed_out");
    CHECK(service.token().empty());
}

TEST_CASE("online: the own game is listed, kept alive, changed and withdrawn") {
    const auto fake = std::make_shared<Fake>();
    fake->answer("GET me", 200, R"({"name":"Merle","muted_until":0})");
    OnlineService service(config(fake, "secret"));
    service.offer(game());
    REQUIRE(wait_for([&] { return fake->count(R"(PUT game {"code":"ABCD1234","title":"Merles \"Runde\"")") >= 3; }));
    CHECK(fake->count("GET lobby") == 0);  // nobody looks at the lobby

    OnlineGame running = game();
    running.started = true;
    service.offer(running);
    REQUIRE(wait_for([&] {
        const std::lock_guard lock(fake->mutex);
        return fake->requests.back().find("\"started\":true") != std::string::npos;
    }));

    service.offer(std::nullopt);
    REQUIRE(wait_for([&] { return fake->count("DELETE game") == 1; }));
    const int sent = fake->count("PUT game");
    std::this_thread::sleep_for(100ms);
    CHECK(fake->count("PUT game") == sent);
}

TEST_CASE("online: the own game leaves the list when the program ends") {
    const auto fake = std::make_shared<Fake>();
    fake->answer("GET me", 200, R"({"name":"Merle"})");
    {
        OnlineService service(config(fake, "secret"));
        service.offer(game());
        REQUIRE(wait_for([&] { return fake->count("PUT game") >= 1; }));
        service.offer(std::nullopt);  // perhaps not sent any more
    }
    CHECK(fake->count("DELETE game") == 1);
    { const OnlineService service(config(fake, "secret")); }
    CHECK(fake->count("DELETE game") == 1);  // nothing listed, nothing to withdraw
}

TEST_CASE("online: a game the service refuses is not sent again until it changes") {
    const auto fake = std::make_shared<Fake>();
    fake->answer("GET me", 200, R"({"name":"Merle"})");
    fake->answer("PUT game", 400, R"({"error":"mods"})");
    OnlineService service(config(fake, "secret"));
    OnlineService::Status s;
    OnlineGame modded = game();
    modded.mods = 2;
    for (int i = 0; i < 20; ++i) {  // as each frame does
        service.offer(modded);
        std::this_thread::sleep_for(5ms);
    }
    REQUIRE(until(service, s, [](const auto& now) { return now.notice.serial > 0; }));
    CHECK(s.notice.key == "online.error.mods");
    CHECK(fake->count("PUT game") == 1);
    fake->answer("PUT game", 204);
    service.offer(game());
    CHECK(wait_for([&] { return fake->count("PUT game") >= 3; }));
}

TEST_CASE("online: hostile news do no harm") {
    const auto fake = std::make_shared<Fake>();
    fake->answer("GET me", 200, R"({"name":"Merle"})");
    std::string games;
    for (int i = 0; i < 3000; ++i) {
        games += std::string(i > 0 ? "," : "") + "{}";
    }
    fake->add_news(R"({"rev":-5,"chat":1e300,"games":[)" + games +
                   R"(],"people":[1,null,"a\u0007b"],"lines":[{"id":"x","name":")" + std::string(999, 'n') +
                   "\xC3\xBC" + R"(","text":[]}]})");
    fake->add_news("not json");
    OnlineService service(config(fake, "secret"));
    OnlineService::Status s;
    service.go(Place::Lobby);
    REQUIRE(until(service, s, [](const auto& now) { return !now.games.empty(); }));
    CHECK(s.games.size() == 500);
    CHECK(s.people == std::vector<std::string>({"", "", "ab"}));
    REQUIRE(s.lines.size() == 1);
    CHECK(s.lines[0].name == std::string(999, 'n'));  // cut before the character that does not fit
    CHECK(s.lines[0].id == 0);
    CHECK(fake->count("GET lobby?rev=0&chat=0") >= 1);
    fake->add_news(R"({"rev":1,"chat":1,"games":{"host":"x"},"people":[]})");
    REQUIRE(until(service, s, [](const auto& now) { return now.games.empty(); }));
    CHECK(s.state == State::SignedIn);
}

TEST_CASE("online: the own game as the list takes it") {
    o1602::net::GameInfo info;
    info.title = std::string(64, '\xFC');  // the game's encoding, one byte each
    info.game = std::string(200, 'g');
    info.players = 2;
    info.slots = 4;
    info.password = true;
    const OnlineGame g = o1602::app::online_game(info, "ABCD1234", 3);
    CHECK(g.title.size() == 120);  // 60 characters of two bytes
    CHECK(g.title.starts_with("\xC3\xBC"));
    CHECK(g.game.size() == 60);
    CHECK(g.build.size() == 16);
    CHECK(g.code == "ABCD1234");
    CHECK(g.password);
    CHECK(g.mods == 3);
}

TEST_CASE("online: chat, reports and a forgotten password") {
    const auto fake = std::make_shared<Fake>();
    fake->answer("GET me", 200, R"({"name":"Merle"})");
    fake->answer("POST chat", 403, R"({"error":"muted"})");
    OnlineService service(config(fake, "secret"));
    OnlineService::Status s;
    service.say("Moin");
    REQUIRE(until(service, s, [](const auto& now) { return now.notice.key == "online.error.muted"; }));
    service.report_line(12, "rude");
    REQUIRE(until(service, s, [](const auto& now) { return now.notice.key == "online.reported"; }));
    service.report_game("Ben", "title");
    service.forgot_password("merle@example.org");
    REQUIRE(until(service, s, [](const auto& now) { return now.notice.key == "online.reset_sent"; }));
    CHECK(fake->count(R"(POST chat {"text":"Moin"})") == 1);
    CHECK(fake->count(R"(POST reports {"line":12,"reason":"rude"})") == 1);
    CHECK(fake->count(R"(POST reports {"host":"Ben","reason":"title"})") == 1);
}

TEST_CASE("online: friends, their games, messages and invitations") {
    using o1602::app::OnlineFriend;
    const auto fake = std::make_shared<Fake>();
    fake->answer("GET me", 200, R"({"name":"Merle"})");
    // In a game: no lobby, but the friends, and what they wrote before the player came.
    fake->add_news(R"({"rev":0,"chat":0,"note":5,"friends_rev":"ab12","lines":[],
        "friends":[{"name":"Ben","state":"friend","at":"lobby","game":{"host":"Ben","code":"AAAA1111","title":"Insel",
        "players":1,"slots":4}},{"name":"Zoe","state":"asked","at":""},{"name":"X","state":"something new"}],
        "notes":[{"id":5,"time":1,"from":"Ben","to":"Merle","text":"Moin"}]})");
    OnlineService service(config(fake, "secret"));
    service.go(Place::Game);
    OnlineService::Status s;
    REQUIRE(until(service, s, [](const auto& now) { return !now.friends.empty(); }));
    REQUIRE(s.friends.size() == 2);
    CHECK(s.friends[0].at == Place::Lobby);
    REQUIRE(s.friends[0].game.has_value());
    CHECK(s.friends[0].game->code == "AAAA1111");
    CHECK(s.friends[1].state == OnlineFriend::State::Asked);
    CHECK(o1602::app::online_hints({}, s).empty());  // an old message is no news
    CHECK(wait_for([&] { return fake->count("GET lobby?rev=0&chat=0&note=5&friends=ab12&at=game") == 1; }));

    OnlineService::Status before = s;
    fake->add_news(R"({"note":8,"friends_rev":"../x","friends":[{"name":"Zoe","state":"asks"}],"notes":[
        {"id":6,"from":"Merle","to":"Ben","text":"Na?"},{"id":7,"from":"Ben","to":"Merle","text":"Komm"},
        {"id":8,"from":"Ben","to":"Merle","code":"AAAA1111","build":"0123456789abcdef"}]})");
    REQUIRE(until(service, s, [](const auto& now) { return now.notes.size() == 4; }));
    const auto hints = o1602::app::online_hints(before, s);
    REQUIRE(hints.size() == 3);
    CHECK(hints[0].key == "online.hint_asks");
    CHECK(hints[1].key == "online.hint_note");
    CHECK(hints[1].values == (std::vector<std::string>{"Ben", "Komm"}));
    CHECK(hints[2].key == "online.hint_invite");
    CHECK(wait_for([&] { return fake->count("GET lobby?rev=0&chat=0&note=8&friends=&at=game") == 1; }));

    // Who is blocked is not read in the lobby.
    service.go(Place::Lobby);
    REQUIRE(wait_for([&] { return fake->count("GET lobby?rev=0&chat=0&note=8&friends=&at=lobby") == 1; }));
    fake->add_news(R"({"rev":1,"chat":2,"note":8,"friends":[{"name":"Ben","state":"blocked"}],"lines":[
        {"id":1,"name":"Ben","text":"rude"},{"id":2,"name":"Zoe","text":"Hallo"}]})");
    REQUIRE(until(service, s, [](const auto& now) { return !now.lines.empty(); }));
    REQUIRE(s.lines.size() == 1);
    CHECK(s.lines[0].name == "Zoe");

    service.add_friend("Zoe");
    service.remove_friend("Zoe");
    service.block("Zoe");
    service.send_note("Zoe", "Hallo");
    service.report_note(7, "rude");
    fake->answer("POST notes", 409, R"({"error":"friend_offline"})");
    REQUIRE(wait_for([&] { return fake->count(R"(POST reports {"note":7,"reason":"rude"})") == 1; }));
    CHECK(fake->count(R"(POST friends {"name":"Zoe","action":"add"})") == 1);
    CHECK(fake->count(R"(POST friends {"name":"Zoe","action":"remove"})") == 1);
    CHECK(fake->count(R"(POST friends {"name":"Zoe","action":"block"})") == 1);
    CHECK(fake->count(R"(POST notes {"to":"Zoe","text":"Hallo"})") == 1);
    service.invite("Zoe", "ABCD1234");
    REQUIRE(until(service, s, [](const auto& now) { return now.notice.key == "online.error.friend_offline"; }));
    CHECK(fake->count(R"(POST notes {"to":"Zoe","code":"ABCD1234","build":")" + o1602::app::online_build()) == 1);
}
