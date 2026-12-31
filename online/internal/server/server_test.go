// SPDX-License-Identifier: GPL-3.0-or-later

package server

import (
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/http/httptest"
	"net/netip"
	"net/url"
	"path/filepath"
	"regexp"
	"strings"
	"testing"
	"time"

	"github.com/x4rd4s/open1602/online/internal/mail"
	"github.com/x4rd4s/open1602/online/internal/store"
)

type outbox chan mail.Message

func (o outbox) Send(m mail.Message) error { o <- m; return nil }

type world struct {
	*testing.T
	http  *httptest.Server
	mails outbox
	store *store.Store
	app   *Server
	from  string // the address the requests seem to come from
}

func start(t *testing.T) *world {
	t.Helper()
	db, err := store.Open(filepath.Join(t.TempDir(), "o.db"))
	if err != nil {
		t.Fatal(err)
	}
	mails := make(outbox, 10)
	app, err := New(Config{BaseURL: "https://o.example", Proxy: netip.MustParsePrefix("127.0.0.0/8"),
		Operator: Operator{"Olga Operator", "olga@example.org"}}, db, mails)
	if err != nil {
		t.Fatal(err)
	}
	go app.Run(t.Context())
	h := httptest.NewUnstartedServer(app.Handler())
	h.Config.ReadTimeout = 300 * time.Millisecond
	h.Start()
	t.Cleanup(func() { h.CloseClientConnections(); h.Close(); _ = db.Close() })
	return &world{t, h, mails, db, app, "192.0.2.1"}
}

func (w *world) do(method, path, token, contentType, body string, header ...string) (int, string, http.Header) {
	w.Helper()
	r, err := http.NewRequest(method, w.http.URL+path, strings.NewReader(body))
	if err != nil {
		w.Fatal(err)
	}
	r.Header.Set("X-Forwarded-For", "203.0.113.9, "+w.from)
	r.Header.Set("Content-Type", contentType)
	if token != "" {
		r.Header.Set("Authorization", "Bearer "+token)
	}
	for i := 0; i+1 < len(header); i += 2 {
		r.Header.Set(header[i], header[i+1])
	}
	client := http.Client{CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
	res, err := client.Do(r)
	if err != nil {
		w.Fatal(err)
	}
	defer res.Body.Close()
	b, _ := io.ReadAll(res.Body)
	return res.StatusCode, string(b), res.Header
}

// api sends JSON and wants this status.
func (w *world) api(status int, method, path, token string, body any) map[string]any {
	w.Helper()
	b, _ := json.Marshal(body)
	got, text, _ := w.do(method, "/api/v1/"+path, token, "application/json", string(b))
	if got != status {
		w.Fatalf("%s %s: %d %s", method, path, got, text)
	}
	var out map[string]any
	_ = json.Unmarshal([]byte(text), &out)
	return out
}

func (w *world) mail() mail.Message {
	w.Helper()
	select {
	case m := <-w.mails:
		return m
	case <-time.After(5 * time.Second):
		w.Fatal("no mail")
		return mail.Message{}
	}
}

var tokenIn = regexp.MustCompile(`token=([0-9a-f]{64})`)

func (w *world) player(name string) string {
	w.Helper()
	w.from = fmt.Sprintf("2001:db8:%x::1", len(name)*1000+int(name[0]))
	w.api(204, "POST", "register", "", map[string]string{"name": name, "mail": name + "@example.org", "password": "correct horse", "lang": "de"})
	token := tokenIn.FindStringSubmatch(w.mail().Text)[1]
	if status, body, _ := w.do("POST", "/de/confirm", "", "application/x-www-form-urlencoded", "token="+token); status != 200 {
		w.Fatal(status, body)
	}
	return w.api(200, "POST", "session", "", map[string]string{"name": name, "password": "correct horse"})["token"].(string)
}

func TestLobbyOverHTTP(t *testing.T) {
	w := start(t)
	anna, bernd := w.player("Anna"), w.player("Bernd")
	w.api(401, "GET", "lobby", "", nil)
	w.api(401, "GET", "lobby", anna+"0", nil)
	n := w.api(200, "GET", "lobby", anna, nil)
	next := func() string {
		return fmt.Sprintf("lobby?rev=%.0f&chat=%.0f&note=%.0f&friends=%s", n["rev"], n["chat"], n["note"], n["friends_rev"])
	}

	// Longer than the server's read timeout, which must not end the wait.
	go func() {
		time.Sleep(700 * time.Millisecond)
		w.app.lobby.Say(2, "Bernd", "Hallo")
	}()
	n = w.api(200, "GET", next(), anna, nil)
	if lines := n["lines"].([]any); len(lines) != 1 {
		t.Fatal(n)
	}
	game := map[string]any{"code": "ABCD1234", "title": "Bernds <b>Runde</b>\u202e", "build": "0123456789abcdef", "players": 1, "slots": 4, "host": "Anna"}
	w.api(204, "PUT", "game", bernd, game)
	n = w.api(200, "GET", next(), anna, nil)
	listed := n["games"].([]any)[0].(map[string]any)
	if listed["host"] != "Bernd" || listed["title"] != "Bernds <b>Runde</b>" {
		t.Fatal(listed)
	}
	for field, bad := range map[string]any{"mods": 1, "code": "../../x", "build": "x", "slots": 13, "players": 5, "title": " "} {
		wrong := map[string]any{}
		for k, v := range game {
			wrong[k] = v
		}
		wrong[field] = bad
		if status, body, _ := w.do("PUT", "/api/v1/game", bernd, "application/json", string(must(json.Marshal(wrong)))); status < 400 || status >= 500 {
			t.Errorf("%s: %d %s", field, status, body)
		}
	}
	w.api(204, "POST", "chat", bernd, map[string]string{"text": "rude"})
	n = w.api(200, "GET", next(), anna, nil)
	line := n["lines"].([]any)[0].(map[string]any)["id"]
	w.api(204, "POST", "reports", anna, map[string]any{"line": line, "reason": "why"})
	w.api(204, "POST", "reports", anna, map[string]any{"host": "Bernd", "reason": "title"})
	w.api(404, "POST", "reports", anna, map[string]any{"line": 1})
	if m := w.mail(); m.To != "olga@example.org" || strings.Contains(m.Text, "rude") {
		t.Fatal(m)
	}
	reports, err := w.store.Reports(false)
	if err != nil || len(reports) != 2 || reports[0].About != "Bernd" || !strings.Contains(reports[0].Content, "rude") {
		t.Fatal(reports, err)
	}
	if err := w.store.Mute("Bernd", time.Now().Add(time.Hour)); err != nil {
		t.Fatal(err)
	}
	if e := w.api(403, "POST", "chat", bernd, map[string]string{"text": "x"})["error"]; e != "muted" {
		t.Fatal(e)
	}
	if err := w.store.Ban("Bernd", time.Now().Add(time.Hour), "spam"); err != nil {
		t.Fatal(err)
	}
	w.api(401, "GET", "lobby", bernd, nil)
	if e := w.api(403, "POST", "session", "", map[string]string{"name": "Bernd", "password": "correct horse"}); e["reason"] != "spam" {
		t.Fatal(e)
	}
	w.api(204, "DELETE", "session", anna, nil)
	w.api(401, "GET", "me", anna, nil)
}

func TestFriendsOverHTTP(t *testing.T) {
	w := start(t)
	anna, bernd, carla := w.player("Anna"), w.player("Bernd"), w.player("Carla")
	friend := func(status int, token, name, action string) map[string]any {
		t.Helper()
		return w.api(status, "POST", "friends", token, map[string]string{"name": name, "action": action})
	}
	list := func(token string) []any {
		t.Helper()
		return w.api(200, "GET", "lobby?at=away", token, nil)["friends"].([]any)
	}
	note := func(status int, token string, body map[string]string) map[string]any {
		t.Helper()
		return w.api(status, "POST", "notes", token, body)
	}
	w.api(401, "POST", "friends", "", nil)
	friend(400, anna, "Bernd", "marry")
	friend(404, anna, "Nobody", "add")
	friend(422, anna, "Anna", "add")
	friend(204, anna, "Bernd", "add")
	note(404, anna, map[string]string{"to": "Bernd", "text": "Hallo"}) // not a friend yet
	if f := list(bernd)[0].(map[string]any); f["name"] != "Anna" || f["state"] != "asks" || f["at"] != "" {
		t.Fatal(f)
	}
	friend(204, bernd, "Anna", "add")
	if f := list(anna)[0].(map[string]any); f["state"] != "friend" || f["at"] != "away" {
		t.Fatal(f)
	}

	w.api(204, "PUT", "game", bernd, map[string]any{"code": "ABCD1234", "title": "Unter uns", "build": "0123456789abcdef",
		"players": 1, "slots": 4, "mods": 2, "friends_only": true})
	if g := list(anna)[0].(map[string]any)["game"].(map[string]any); g["code"] != "ABCD1234" {
		t.Fatal(g)
	}
	if n := w.api(200, "GET", "lobby", carla, nil); len(n["games"].([]any)) != 0 || len(n["friends"].([]any)) != 0 {
		t.Fatal(n)
	}
	w.api(404, "POST", "reports", carla, map[string]any{"host": "Bernd"})

	note(400, bernd, map[string]string{"to": "Anna", "text": " "})
	note(400, bernd, map[string]string{"to": "Anna", "code": "../x", "build": "0123456789abcdef"})
	note(404, carla, map[string]string{"to": "Anna", "text": "x"})
	note(204, bernd, map[string]string{"to": "anna", "text": "rude"})
	note(204, bernd, map[string]string{"to": "Anna", "code": "ABCD1234", "build": "0123456789abcdef"})
	notes := w.api(200, "GET", "lobby?at=game", anna, nil)["notes"].([]any)
	if len(notes) != 2 || notes[0].(map[string]any)["text"] != "rude" || notes[1].(map[string]any)["code"] != "ABCD1234" {
		t.Fatal(notes)
	}
	id := notes[0].(map[string]any)["id"]
	w.api(404, "POST", "reports", carla, map[string]any{"note": id})
	w.api(204, "POST", "reports", anna, map[string]any{"note": id, "reason": "why"})
	reports, err := w.store.Reports(false)
	if err != nil || len(reports) != 1 || reports[0].About != "Bernd" || reports[0].Kind != "message" || !strings.Contains(reports[0].Content, "rude") {
		t.Fatal(reports, err)
	}
	w.api(400, "GET", "lobby?at=home", anna, nil)

	w.api(204, "DELETE", "session", anna, nil)
	if e := note(409, bernd, map[string]string{"to": "Anna", "text": "x"})["error"]; e != "friend_offline" {
		t.Fatal(e)
	}
	friend(204, bernd, "Anna", "block")
	if f := list(bernd)[0].(map[string]any); f["state"] != "blocked" {
		t.Fatal(f)
	}
}

func must(b []byte, err error) []byte {
	if err != nil {
		panic(err)
	}
	return b
}

func TestAnswersDoNotTellAddresses(t *testing.T) {
	w := start(t)
	w.player("Anna")
	w.from = "192.0.2.50"
	register := func(name, address string) (int, string) {
		status, body, _ := w.do("POST", "/api/v1/register", "", "application/json",
			fmt.Sprintf(`{"name":%q,"mail":%q,"password":"correct horse"}`, name, address))
		return status, body
	}
	s1, b1 := register("New1", "Anna@example.org")
	s2, b2 := register("New2", "nobody@example.org")
	if s1 != s2 || b1 != b2 || s1 != 204 {
		t.Fatal(s1, b1, s2, b2)
	}
	if m := w.mail(); !strings.Contains(m.Text, "already have one") || tokenIn.MatchString(m.Text) {
		t.Fatal(m)
	}
	w.mail()
	w.api(204, "POST", "forgot", "", map[string]string{"mail": "missing@example.org"})
	w.api(204, "POST", "forgot", "", map[string]string{"mail": "anna@example.org", "lang": "de"})
	if m := w.mail(); m.To != "anna@example.org" || !strings.Contains(m.Text, "https://o.example/de/reset?token=") {
		t.Fatal(m)
	}
}

func TestLimits(t *testing.T) {
	w := start(t)
	last := 0
	for range 6 {
		last, _, _ = w.do("POST", "/api/v1/session", "", "application/json", `{"name":"Anna","password":"guess guess"}`)
	}
	if last != 429 {
		t.Fatal(last)
	}
	w.from = "192.0.2.2" // the owner, from elsewhere, is not locked out
	w.api(403, "POST", "session", "", map[string]string{"name": "Anna", "password": "x"})
	if status, _, _ := w.do("POST", "/api/v1/session", "", "application/json", `{"name":"`+strings.Repeat("x", maxBody)+`"}`); status != 400 {
		t.Fatal(status)
	}
}

func TestWebsite(t *testing.T) {
	w := start(t)
	w.player("Anna")
	form := func(path, body string, header ...string) (int, string, http.Header) {
		return w.do("POST", path, "", "application/x-www-form-urlencoded", body, header...)
	}
	if status, _, _ := form("/en/signin", "name=Anna&password=correct+horse", "Sec-Fetch-Site", "cross-site"); status != 403 {
		t.Fatal("a form of another website got through:", status)
	}
	status, _, h := form("/en/signin", "name=Anna&password=correct+horse", "Sec-Fetch-Site", "same-origin")
	set := h.Get("Set-Cookie")
	if status != 303 || !strings.Contains(set, "HttpOnly") || !strings.Contains(set, "Secure") || !strings.Contains(set, "SameSite=Strict") {
		t.Fatal(status, set)
	}
	cookie, _, _ := strings.Cut(set, ";")
	if _, page, _ := w.do("GET", "/en/account", "", "", "", "Cookie", cookie); !strings.Contains(page, "anna@example.org") {
		t.Fatal(page)
	}
	if _, data, _ := w.do("GET", "/en/account/data", "", "", "", "Cookie", cookie); !strings.Contains(data, `"name":"Anna"`) || !strings.Contains(data, `"friends":[]`) {
		t.Fatal(data)
	}
	if status, _, _ := form("/en/account/delete", "password=wrong", "Cookie", cookie); status != 403 {
		t.Fatal(status)
	}
	if status, page, _ := form("/en/account/password", "password=correct+horse&new=another+one", "Cookie", cookie); status != 200 {
		t.Fatal(status, page)
	}
	if status, _, _ := w.do("GET", "/en/account", "", "", "", "Cookie", cookie); status != 303 {
		t.Fatal("the old session still stands:", status)
	}
	w.from = "192.0.2.3" // where the attempts are not used up yet
	_, _, h = form("/en/signin", "name=Anna&password=another+one")
	cookie, _, _ = strings.Cut(h.Get("Set-Cookie"), ";")
	if status, _, _ := form("/en/account/delete", "password=another+one", "Cookie", cookie); status != 200 {
		t.Fatal(status)
	}
	if status, _, _ := form("/en/signin", "name=Anna&password=another+one"); status != 403 {
		t.Fatal(status)
	}
	// What someone typed comes back as text.
	_, page, _ := form("/en/register", url.Values{"name": {`"><script>x</script>`}, "mail": {"a@example.org"}, "password": {"correct horse"}}.Encode())
	if strings.Contains(page, "<script") || !strings.Contains(page, "3 to 20") {
		t.Fatal(page)
	}
	form("/de/contact", url.Values{"mail": {"x@example.org"}, "text": {"Hallo"}}.Encode())
	if m := w.mail(); m.ReplyTo != "x@example.org" || m.To != "olga@example.org" {
		t.Fatal(m)
	}
}

func TestPagesHaveAllTexts(t *testing.T) {
	w := start(t)
	missing := regexp.MustCompile(`>\s*[a-z]+\.[a-z_.]+\s*<`)
	for name := range w.app.site.pages {
		lang, page, _ := strings.Cut(name, "/")
		rec := httptest.NewRecorder()
		w.app.show(rec, view{Lang: lang, Page: page}, 200)
		if rec.Code != 200 || missing.MatchString(rec.Body.String()) {
			t.Errorf("%s: %d %q", name, rec.Code, missing.FindString(rec.Body.String()))
		}
	}
	de, en := w.app.site.texts["de"], w.app.site.texts["en"]
	for key := range de {
		if en[key] == "" {
			t.Errorf("%s is only in German", key)
		}
	}
	if len(de) != len(en) {
		t.Error("not the same texts in both languages")
	}
	for _, e := range errorCodes {
		if de["error."+e.code] == "" {
			t.Errorf("no text for %s", e.code)
		}
	}
	for path, want := range map[string]int{"/": 302, "/de/": 200, "/fr/": 404, "/de/nothing": 404, "/static/style.css": 200, "/api/v1/status": 200, "/api/v1/x": 404} {
		if status, _, _ := w.do("GET", path, "", "", ""); status != want {
			t.Errorf("%s: %d", path, status)
		}
	}
}
