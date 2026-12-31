// SPDX-License-Identifier: GPL-3.0-or-later

// Package server is the service over HTTP: the interface of the game (api.go) and the website (web.go).
package server

import (
	"context"
	"errors"
	"log/slog"
	"net"
	"net/http"
	"net/netip"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"

	"github.com/x4rd4s/open1602/online/internal/limit"
	"github.com/x4rd4s/open1602/online/internal/lobby"
	"github.com/x4rd4s/open1602/online/internal/mail"
	"github.com/x4rd4s/open1602/online/internal/store"
)

// Config is what differs between installations.
type Config struct {
	BaseURL  string       // of the website, without a slash at the end
	Proxy    netip.Prefix // whose X-Forwarded-For counts
	Operator Operator
}

// Operator is who runs the service, as the website names them.
type Operator struct{ Name, Mail string }

// Server answers the requests.
type Server struct {
	config Config
	store  *store.Store
	lobby  *lobby.Lobby
	mail   mail.Sender
	jobs   chan func() // mails, one after the other
	site   *site
	limits limits
	polls  slots
}

type limits struct {
	any, register, signIn, account, mailTo, mailFrom, chat, report, friends *limit.Limiter
}

const (
	maxBody  = 16 << 10
	pollFor  = 25 * time.Second
	maxPolls = 3 // per account
)

// New makes the service; Run does its regular work.
func New(c Config, s *store.Store, m mail.Sender) (*Server, error) {
	site, err := loadSite()
	if err != nil {
		return nil, err
	}
	return &Server{config: c, store: s, lobby: lobby.New(), mail: m, jobs: make(chan func(), 100), site: site,
		limits: limits{
			any:      limit.New(200, 200*time.Millisecond), // everything, by address
			register: limit.New(5, 10*time.Minute),         // by address
			signIn:   limit.New(20, 30*time.Second),        // by address
			account:  limit.New(5, time.Minute),            // passwords, by address and account
			mailTo:   limit.New(3, 30*time.Minute),         // by receiving address
			mailFrom: limit.New(5, 10*time.Minute),         // by address
			chat:     limit.New(5, 3*time.Second),          // by account
			report:   limit.New(5, 10*time.Minute),         // by account
			friends:  limit.New(30, 30*time.Second),        // by account
		}, polls: slots{max: maxPolls, used: map[int64]int{}}}, nil
}

// Run sends the mails and drops what has expired, until the context ends.
func (s *Server) Run(ctx context.Context) {
	go func() {
		for {
			select {
			case job := <-s.jobs:
				job()
			case <-ctx.Done():
				return
			}
		}
	}()
	tick := time.NewTicker(10 * time.Second)
	defer tick.Stop()
	for n := 0; ; n++ {
		if n%360 == 0 {
			if err := s.store.Sweep(); err != nil {
				slog.Error("sweep", "error", err)
			}
		}
		banned, err := s.store.Banned()
		if err != nil {
			slog.Error("bans", "error", err)
		}
		s.lobby.Sweep(banned)
		select {
		case <-tick.C:
		case <-ctx.Done():
			return
		}
	}
}

// Handler answers all requests.
func (s *Server) Handler() http.Handler {
	mux := http.NewServeMux()
	s.apiRoutes(mux)
	s.webRoutes(mux)
	guard := http.NewCrossOriginProtection()
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		h := w.Header()
		h.Set("Content-Security-Policy", "default-src 'none'; style-src 'self'; img-src 'self'; form-action 'self'; frame-ancestors 'none'; base-uri 'none'")
		h.Set("X-Content-Type-Options", "nosniff")
		h.Set("Referrer-Policy", "no-referrer")
		h.Set("Cache-Control", "no-store")
		if strings.HasPrefix(s.config.BaseURL, "https://") {
			h.Set("Strict-Transport-Security", "max-age=31536000")
		}
		if !s.limits.any.Allow(s.address(r)) {
			http.Error(w, "too many requests", http.StatusTooManyRequests)
			return
		}
		r.Body = http.MaxBytesReader(w, r.Body, maxBody)
		guard.Handler(mux).ServeHTTP(w, r)
	})
}

// address is the key of the client for the limits.
func (s *Server) address(r *http.Request) string {
	host, _, _ := net.SplitHostPort(r.RemoteAddr)
	a, err := netip.ParseAddr(host)
	if err != nil {
		return host
	}
	if s.config.Proxy.IsValid() && s.config.Proxy.Contains(a.Unmap()) {
		// Only the last entry is the proxy's; what stands before it may be made up.
		all := strings.Split(strings.Join(r.Header.Values("X-Forwarded-For"), ","), ",")
		if client, err := netip.ParseAddr(strings.TrimSpace(all[len(all)-1])); err == nil {
			a = client
		}
	}
	return limit.AddressKey(a)
}

// later runs a job after the answer: how long it takes tells the client nothing.
func (s *Server) later(job func()) {
	select {
	case s.jobs <- job:
	default:
		slog.Error("too many mails waiting; one is dropped")
	}
}

func (s *Server) send(m mail.Message) {
	if err := s.mail.Send(m); err != nil {
		slog.Error("mail", "error", err) // without the receiver
	}
}

var errTooMany = errors.New("too many attempts")

// register is what the game and the website share.
func (s *Server) register(r *http.Request, lang, name, address, password string) error {
	to, ok := mail.ParseAddress(address)
	if !ok {
		return errMail
	}
	from := s.address(r)
	if !s.limits.register.Allow(from) || !s.limits.mailTo.Allow(to) {
		return errTooMany
	}
	reg, err := s.store.Register(r.Context(), name, to, password)
	if err != nil {
		return err
	}
	s.later(func() {
		if reg.Token != "" {
			s.send(s.site.mail(lang, "confirm", to, name, s.config.BaseURL+"/"+lang+"/confirm?token="+reg.Token))
		} else {
			s.send(s.site.mail(lang, "known", to, reg.Known, s.config.BaseURL+"/"+lang+"/forgot"))
		}
	})
	return nil
}

var errMail = errors.New("not a mail address")

func (s *Server) signIn(r *http.Request, who, password string, web bool) (string, store.Account, error) {
	from := s.address(r)
	if !s.limits.signIn.Allow(from) || !s.limits.account.Allow(from+" "+strings.ToLower(who)) {
		return "", store.Account{}, errTooMany
	}
	return s.store.SignIn(r.Context(), who, password, web)
}

func (s *Server) forgot(r *http.Request, lang, address string) error {
	to, ok := mail.ParseAddress(address)
	if !ok {
		return errMail
	}
	if !s.limits.mailFrom.Allow(s.address(r)) || !s.limits.mailTo.Allow(to) {
		return errTooMany
	}
	s.later(func() {
		token, err := s.store.StartReset(to)
		if err == nil {
			s.send(s.site.mail(lang, "reset", to, "", s.config.BaseURL+"/"+lang+"/reset?token="+token))
		} else if !errors.Is(err, store.ErrNotFound) {
			slog.Error("reset", "error", err)
		}
	})
	return nil
}

// clean takes a text of a user: one line of up to `most` characters that can be seen. False if it is
// too long or nothing.
func clean(text string, most int) (string, bool) {
	if !utf8.ValidString(text) {
		return "", false
	}
	text = strings.Join(strings.FieldsFunc(text, func(r rune) bool { return !unicode.IsGraphic(r) || unicode.IsSpace(r) }), " ")
	return text, text != "" && utf8.RuneCountInString(text) <= most
}
