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
	rev, _ := strconv.ParseInt(r.FormValue("rev"), 10, 64)
	chat, _ := strconv.ParseInt(r.FormValue("chat"), 10, 64)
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
	answer(w, s.lobby.News(ctx, a.ID, a.Name, rev, chat))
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
	if in.Mods != 0 {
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
