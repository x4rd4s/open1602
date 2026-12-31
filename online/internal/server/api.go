// SPDX-License-Identifier: GPL-3.0-or-later

package server

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"log/slog"
	"net/http"
	"regexp"
	"strconv"
	"strings"
	"time"

	"github.com/x4rd4s/open1602/online/internal/lobby"
	"github.com/x4rd4s/open1602/online/internal/store"
)

// The interface of the game, described in docs/api.md. JSON both ways; an error is {"error": code}.

func (s *Server) apiRoutes(mux *http.ServeMux) {
	mux.HandleFunc("GET /api/v1/status", func(w http.ResponseWriter, _ *http.Request) {
		people, games := s.lobby.Counts()
		answer(w, map[string]int{"players": people, "games": games})
	})
	mux.HandleFunc("POST /api/v1/register", s.apiRegister)
	mux.HandleFunc("POST /api/v1/forgot", s.apiForgot)
	mux.HandleFunc("POST /api/v1/session", s.apiSignIn)
	mux.HandleFunc("DELETE /api/v1/session", s.signedIn(s.apiSignOut))
	mux.HandleFunc("GET /api/v1/me", s.signedIn(s.apiMe))
	mux.HandleFunc("GET /api/v1/lobby", s.signedIn(s.apiLobby))
	mux.HandleFunc("PUT /api/v1/game", s.signedIn(s.apiOffer))
	mux.HandleFunc("DELETE /api/v1/game", s.signedIn(s.apiWithdraw))
	mux.HandleFunc("POST /api/v1/chat", s.signedIn(s.apiChat))
	mux.HandleFunc("POST /api/v1/friends", s.signedIn(s.apiFriends))
	mux.HandleFunc("POST /api/v1/notes", s.signedIn(s.apiNote))
	mux.HandleFunc("POST /api/v1/reports", s.signedIn(s.apiReport))
	mux.HandleFunc("/api/", func(w http.ResponseWriter, _ *http.Request) { refuse(w, http.StatusNotFound, "not_found") })
}

func answer(w http.ResponseWriter, body any) {
	w.Header().Set("Content-Type", "application/json")
	if err := json.NewEncoder(w).Encode(body); err != nil {
		slog.Debug("answer", "error", err) // the client is gone
	}
}

func refuse(w http.ResponseWriter, status int, code string) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(status)
	_ = json.NewEncoder(w).Encode(map[string]string{"error": code})
}

// errorCodes are the errors a player can do something about.
var errorCodes = []struct {
	err    error
	status int
	code   string
}{
	{store.ErrNameTaken, http.StatusConflict, "name_taken"},
	{store.ErrNameInvalid, http.StatusUnprocessableEntity, "name_invalid"},
	{store.ErrPassword, http.StatusUnprocessableEntity, "password_length"},
	{store.ErrWrong, http.StatusForbidden, "wrong_password"},
	{store.ErrUnconfirmed, http.StatusForbidden, "unconfirmed"},
	{store.ErrBanned, http.StatusForbidden, "banned"},
	{store.ErrBusy, http.StatusServiceUnavailable, "busy"},
	{store.ErrNotFound, http.StatusNotFound, "not_found"},
	{store.ErrFull, http.StatusConflict, "full"},
	{store.ErrSelf, http.StatusUnprocessableEntity, "self"},
	{errText, http.StatusUnprocessableEntity, "text"},
	{errMail, http.StatusUnprocessableEntity, "mail_invalid"},
	{errTooMany, http.StatusTooManyRequests, "too_many"},
}

// errorCode finds the code; an unexpected error is logged and becomes "internal".
func errorCode(err error) (int, string) {
	for _, e := range errorCodes {
		if errors.Is(err, e.err) {
			return e.status, e.code
		}
	}
	slog.Error("request", "error", err)
	return http.StatusInternalServerError, "internal"
}

func fail(w http.ResponseWriter, err error) {
	status, code := errorCode(err)
	refuse(w, status, code)
}

// read takes the JSON of a request; false if it was refused.
func read(w http.ResponseWriter, r *http.Request, into any) bool {
	if err := json.NewDecoder(r.Body).Decode(into); err != nil {
		refuse(w, http.StatusBadRequest, "bad_request")
		return false
	}
	return true
}

func bearer(r *http.Request) string {
	token, _ := strings.CutPrefix(r.Header.Get("Authorization"), "Bearer ")
	return token
}

type handler func(http.ResponseWriter, *http.Request, store.Account)

func (s *Server) signedIn(h handler) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		a, err := s.store.Session(r.Context(), bearer(r), false)
		if errors.Is(err, store.ErrNotFound) {
			refuse(w, http.StatusUnauthorized, "signed_out")
			return
		} else if err != nil {
			fail(w, err)
			return
		}
		h(w, r, a)
	}
}

func (s *Server) apiRegister(w http.ResponseWriter, r *http.Request) {
	var in struct{ Name, Mail, Password, Lang string }
	if !read(w, r, &in) {
		return
	}
	if err := s.register(r, s.site.lang(in.Lang), in.Name, in.Mail, in.Password); err != nil {
		fail(w, err)
		return
	}
	w.WriteHeader(http.StatusNoContent)
}

func (s *Server) apiForgot(w http.ResponseWriter, r *http.Request) {
	var in struct{ Mail, Lang string }
	if !read(w, r, &in) {
		return
	}
	if err := s.forgot(r, s.site.lang(in.Lang), in.Mail); err != nil {
		fail(w, err)
		return
	}
	w.WriteHeader(http.StatusNoContent)
}

func (s *Server) apiSignIn(w http.ResponseWriter, r *http.Request) {
	var in struct{ Name, Password string }
	if !read(w, r, &in) {
		return
	}
	token, a, err := s.signIn(r, in.Name, in.Password, false)
	if errors.Is(err, store.ErrBanned) {
		w.Header().Set("Content-Type", "application/json")
		w.WriteHeader(http.StatusForbidden)
		_ = json.NewEncoder(w).Encode(map[string]any{"error": "banned", "until": a.BannedUntil.Unix(), "reason": a.BanReason})
		return
	} else if err != nil {
		fail(w, err)
		return
	}
	answer(w, map[string]string{"token": token, "name": a.Name})
}

func (s *Server) apiSignOut(w http.ResponseWriter, r *http.Request, a store.Account) {
	if err := s.store.SignOut(bearer(r)); err != nil {
		fail(w, err)
		return
	}
	s.lobby.Leave(a.ID)
	w.WriteHeader(http.StatusNoContent)
}

func (s *Server) apiMe(w http.ResponseWriter, _ *http.Request, a store.Account) {
	answer(w, map[string]any{"name": a.Name, "muted_until": a.MutedUntil.Unix()})
}

func (s *Server) apiLobby(w http.ResponseWriter, r *http.Request, a store.Account) {
	seen := lobby.Seen{Friends: r.FormValue("friends")}
	seen.Rev, _ = strconv.ParseInt(r.FormValue("rev"), 10, 64)
	seen.Chat, _ = strconv.ParseInt(r.FormValue("chat"), 10, 64)
	seen.Note, _ = strconv.ParseInt(r.FormValue("note"), 10, 64)
	at := r.FormValue("at")
	switch at {
	case "":
		at = lobby.InLobby
	case lobby.InLobby, lobby.InGame, lobby.Away:
	default:
		refuse(w, http.StatusBadRequest, "bad_request")
		return
	}
	if !s.polls.take(a.ID) {
		refuse(w, http.StatusTooManyRequests, "too_many")
		return
	}
	defer s.polls.give(a.ID)
	// The server's limit for reading a request must not end the wait.
	if err := http.NewResponseController(w).SetReadDeadline(time.Now().Add(pollFor + 5*time.Second)); err != nil {
		fail(w, err)
		return
	}
	ctx, cancel := context.WithTimeout(r.Context(), pollFor)
	defer cancel()
	news, err := s.lobby.News(ctx, a.ID, a.Name, at, seen, func() ([]lobby.Friend, error) {
		list, err := s.store.Friends(a.ID)
		out := make([]lobby.Friend, len(list))
		for i, f := range list {
			out[i] = lobby.Friend{Name: f.Name, State: f.State, Account: f.ID}
		}
		return out, err
	})
	if err != nil {
		fail(w, err)
		return
	}
	answer(w, news)
}

func (s *Server) apiFriends(w http.ResponseWriter, r *http.Request, a store.Account) {
	var in struct{ Name, Action string }
	if !read(w, r, &in) {
		return
	}
	do := map[string]func(int64, string) error{"add": s.store.AddFriend, "remove": s.store.RemoveFriend, "block": s.store.Block}[in.Action]
	if do == nil {
		refuse(w, http.StatusBadRequest, "bad_request")
		return
	}
	if !s.limits.friends.Allow(strconv.FormatInt(a.ID, 10)) {
		refuse(w, http.StatusTooManyRequests, "too_many")
		return
	}
	if err := do(a.ID, in.Name); errors.Is(err, store.ErrNotFound) {
		refuse(w, http.StatusNotFound, "no_player")
		return
	} else if err != nil {
		fail(w, err)
		return
	}
	s.lobby.Changed()
	w.WriteHeader(http.StatusNoContent)
}

// apiNote passes a message or an invitation on to a friend.
func (s *Server) apiNote(w http.ResponseWriter, r *http.Request, a store.Account) {
	var in struct{ To, Text, Code, Build string }
	if !read(w, r, &in) {
		return
	}
	n := lobby.Note{From: a.Name, Code: in.Code, Build: in.Build}
	ok := false
	if in.Code != "" {
		ok = in.Text == "" && roomCode.MatchString(in.Code) && buildHash.MatchString(in.Build)
	} else {
		n.Text, ok = clean(in.Text, 200)
		ok = ok && in.Build == ""
	}
	switch {
	case !ok:
		refuse(w, http.StatusBadRequest, "bad_request")
		return
	case a.MutedUntil.After(time.Now()):
		refuse(w, http.StatusForbidden, "muted")
		return
	case !s.limits.chat.Allow(strconv.FormatInt(a.ID, 10)):
		refuse(w, http.StatusTooManyRequests, "too_many")
		return
	}
	to, err := s.store.FriendNamed(a.ID, in.To)
	if err != nil {
		fail(w, err)
		return
	}
	n.To = to.Name
	if !s.lobby.Send(a.ID, to.ID, n) {
		refuse(w, http.StatusConflict, "friend_offline")
		return
	}
	w.WriteHeader(http.StatusNoContent)
}

var (
	roomCode  = regexp.MustCompile(`^[0-9A-Z]{8}$`)
	buildHash = regexp.MustCompile(`^[0-9a-f]{8,64}$`)
)

func (s *Server) apiOffer(w http.ResponseWriter, r *http.Request, a store.Account) {
	var in struct {
		lobby.Game
		Mods int `json:"mods"`
	}
	if !read(w, r, &in) {
		return
	}
	if in.Mods != 0 && !in.FriendsOnly {
		refuse(w, http.StatusUnprocessableEntity, "mods") // for strangers only without; see the threat model
		return
	}
	g, title, game := in.Game, false, false
	g.Host = a.Name
	g.Title, title = clean(g.Title, 60)
	g.Game, game = clean(g.Game, 60)
	if !title || !game && g.Game != "" || !roomCode.MatchString(g.Code) || !buildHash.MatchString(g.Build) ||
		g.Players < 0 || g.Slots < 1 || g.Slots > 12 || g.Players > g.Slots {
		refuse(w, http.StatusBadRequest, "bad_request")
		return
	}
	s.lobby.Offer(a.ID, g)
	w.WriteHeader(http.StatusNoContent)
}

func (s *Server) apiWithdraw(w http.ResponseWriter, _ *http.Request, a store.Account) {
	s.lobby.Withdraw(a.ID)
	w.WriteHeader(http.StatusNoContent)
}

func (s *Server) apiChat(w http.ResponseWriter, r *http.Request, a store.Account) {
	var in struct{ Text string }
	if !read(w, r, &in) {
		return
	}
	text, ok := clean(in.Text, 200)
	switch {
	case !ok:
		refuse(w, http.StatusBadRequest, "bad_request")
	case a.MutedUntil.After(time.Now()):
		refuse(w, http.StatusForbidden, "muted")
	case !s.limits.chat.Allow(strconv.FormatInt(a.ID, 10)):
		refuse(w, http.StatusTooManyRequests, "too_many")
	default:
		s.lobby.Say(a.ID, a.Name, text)
		w.WriteHeader(http.StatusNoContent)
	}
}

func (s *Server) apiReport(w http.ResponseWriter, r *http.Request, a store.Account) {
	var in struct {
		Line   int64  // a chat line, or
		Note   int64  // a message of a friend, or
		Host   string // who hosts the game
		Reason string
	}
	if !read(w, r, &in) {
		return
	}
	reason, ok := clean(in.Reason, 500)
	if !ok && in.Reason != "" {
		refuse(w, http.StatusBadRequest, "bad_request")
		return
	}
	report := store.Report{Reporter: a.Name, Reason: reason}
	if in.Line != 0 {
		about, lines, ok := s.lobby.Reported(in.Line)
		if !ok {
			refuse(w, http.StatusNotFound, "not_found")
			return
		}
		report.Kind, report.About = "chat", about
		for _, line := range lines {
			report.Content += fmt.Sprintf("%s %s: %s\n", time.Unix(line.Time, 0).UTC().Format(time.DateTime), line.Name, line.Text)
		}
	} else if in.Note != 0 {
		about, notes, ok := s.lobby.NoteTo(a.ID, in.Note)
		if !ok {
			refuse(w, http.StatusNotFound, "not_found")
			return
		}
		report.Kind, report.About = "message", about
		for _, n := range notes {
			report.Content += fmt.Sprintf("%s %s: %s%s\n", time.Unix(n.Time, 0).UTC().Format(time.DateTime), n.From, n.Text, n.Code)
		}
	} else {
		g, ok := s.lobby.GameOf(in.Host)
		if !ok {
			refuse(w, http.StatusNotFound, "not_found")
			return
		}
		report.Kind, report.About, report.Content = "game", g.Host, g.Title+" / "+g.Game
	}
	if !s.limits.report.Allow(strconv.FormatInt(a.ID, 10)) {
		refuse(w, http.StatusTooManyRequests, "too_many")
		return
	}
	if err := s.store.AddReport(report); err != nil {
		fail(w, err)
		return
	}
	s.tellOperator()
	w.WriteHeader(http.StatusNoContent)
}
