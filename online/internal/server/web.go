// SPDX-License-Identifier: GPL-3.0-or-later

package server

import (
	"bytes"
	"embed"
	"encoding/json"
	"errors"
	"fmt"
	"html/template"
	"io/fs"
	"log/slog"
	"net/http"
	"strings"
	"time"

	"github.com/x4rd4s/open1602/online/internal/mail"
	"github.com/x4rd4s/open1602/online/internal/store"
)

//go:embed site
var siteFiles embed.FS

// site is the website's texts and pages: site/pages holds the pages all languages share, with their
// texts from site/<language>/texts.json; site/<language>/*.html are pages that are mostly text.
type site struct {
	texts map[string]map[string]string
	pages map[string]*template.Template // "de/home"
}

const defaultLang = "en"

var languages = []string{"de", "en"}

func loadSite() (*site, error) {
	s := &site{texts: map[string]map[string]string{}, pages: map[string]*template.Template{}}
	for _, lang := range languages {
		b, err := siteFiles.ReadFile("site/" + lang + "/texts.json")
		if err != nil {
			return nil, err
		}
		var texts map[string]string
		if err := json.Unmarshal(b, &texts); err != nil {
			return nil, fmt.Errorf("site: %s: %w", lang, err)
		}
		s.texts[lang] = texts
		funcs := template.FuncMap{"t": func(key string) string { return s.text(lang, key) }}
		for _, dir := range []string{"site/pages", "site/" + lang} {
			files, err := fs.Glob(siteFiles, dir+"/*.html")
			if err != nil {
				return nil, err
			}
			for _, file := range files {
				page := strings.TrimSuffix(file[strings.LastIndex(file, "/")+1:], ".html")
				t, err := template.New("layout.html").Funcs(funcs).ParseFS(siteFiles, "site/layout.html", file)
				if err != nil {
					return nil, err
				}
				s.pages[lang+"/"+page] = t
			}
		}
	}
	return s, nil
}

func (s *site) lang(wanted string) string {
	for _, l := range languages {
		if l == wanted {
			return l
		}
	}
	return defaultLang
}

func (s *site) text(lang, key string) string {
	if t, ok := s.texts[lang][key]; ok {
		return t
	}
	return key // a test looks for missing ones
}

// mail fills one of the mails: "mail.<kind>.subject" and "mail.<kind>".
func (s *site) mail(lang, kind, to, name, link string) mail.Message {
	return mail.Message{To: to, Subject: s.text(lang, "mail."+kind+".subject"),
		Text: strings.NewReplacer("{name}", name, "{link}", link).Replace(s.text(lang, "mail."+kind))}
}

// view is what a page gets.
type view struct {
	Lang, Page string
	Account    string // signed in as
	Error      string // key of a text
	Notice     string // key of a text
	Token      string
	Form       struct{ Name, Mail, Text string } // what was typed, to correct it
	Operator   Operator
	Players    int
	Games      int
	Mail       string // of the account
	Created    string
	Until      string // of a ban
	Reason     string
}

const cookieName = "__Host-session"

func (s *Server) webRoutes(mux *http.ServeMux) {
	mux.Handle("GET /static/", cached(http.StripPrefix("/static/", http.FileServerFS(sub(siteFiles, "site/static")))))
	mux.HandleFunc("GET /{$}", func(w http.ResponseWriter, r *http.Request) {
		lang := defaultLang
		if strings.HasPrefix(strings.ToLower(r.Header.Get("Accept-Language")), "de") {
			lang = "de"
		}
		http.Redirect(w, r, "/"+lang+"/", http.StatusFound)
	})
	for _, lang := range languages {
		mux.HandleFunc("GET /"+lang+"/{$}", s.page("home"))
		for _, p := range []string{"guide", "online", "register", "signin", "forgot", "confirm", "reset", "contact", "imprint", "privacy"} {
			mux.HandleFunc("GET /"+lang+"/"+p, s.page(p))
		}
		mux.HandleFunc("POST /"+lang+"/register", s.webRegister)
		mux.HandleFunc("POST /"+lang+"/confirm", s.webConfirm)
		mux.HandleFunc("POST /"+lang+"/signin", s.webSignIn)
		mux.HandleFunc("POST /"+lang+"/forgot", s.webForgot)
		mux.HandleFunc("POST /"+lang+"/reset", s.webReset)
		mux.HandleFunc("POST /"+lang+"/contact", s.webContact)
		mux.HandleFunc("GET /"+lang+"/account", s.member(func(w http.ResponseWriter, r *http.Request, v view, _ store.Account) {
			s.show(w, v, http.StatusOK)
		}))
		mux.HandleFunc("GET /"+lang+"/account/data", s.member(s.webData))
		mux.HandleFunc("POST /"+lang+"/account/signout", s.member(s.webSignOut))
		mux.HandleFunc("POST /"+lang+"/account/password", s.member(s.webPassword))
		mux.HandleFunc("POST /"+lang+"/account/delete", s.member(s.webDelete))
	}
}

func sub(f fs.FS, dir string) fs.FS {
	d, err := fs.Sub(f, dir)
	if err != nil {
		panic(err) // the directory is built in
	}
	return d
}

func cached(h http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Cache-Control", "public, max-age=86400")
		h.ServeHTTP(w, r)
	})
}

// view starts the answer for a page, in the language its address starts with.
func (s *Server) view(r *http.Request, page string) (view, store.Account) {
	lang, _, _ := strings.Cut(r.URL.Path[1:], "/")
	v := view{Lang: lang, Page: page, Operator: s.config.Operator}
	v.Players, v.Games = s.lobby.Counts()
	var a store.Account
	if c, err := r.Cookie(cookieName); err == nil {
		if a, err = s.store.Session(r.Context(), c.Value, true); err == nil {
			v.Account, v.Mail, v.Created = a.Name, a.Mail, a.Created.UTC().Format(time.DateOnly)
		} else if !errors.Is(err, store.ErrNotFound) {
			slog.Error("session", "error", err)
		}
	}
	return v, a
}

func (s *Server) show(w http.ResponseWriter, v view, status int) {
	t, ok := s.site.pages[v.Lang+"/"+v.Page]
	if !ok {
		http.Error(w, "not found", http.StatusNotFound)
		return
	}
	var b bytes.Buffer
	if err := t.Execute(&b, v); err != nil {
		slog.Error("page", "page", v.Page, "error", err)
		http.Error(w, "internal error", http.StatusInternalServerError)
		return
	}
	w.Header().Set("Content-Type", "text/html; charset=utf-8")
	w.WriteHeader(status)
	_, _ = w.Write(b.Bytes()) // an error: the client is gone
}

func (s *Server) page(name string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		v, _ := s.view(r, name)
		v.Token = r.URL.Query().Get("token")
		s.show(w, v, http.StatusOK)
	}
}

// sorry shows the page again with what went wrong and what was typed, except passwords.
func (s *Server) sorry(w http.ResponseWriter, r *http.Request, v view, err error) {
	status, code := errorCode(err)
	v.Error, v.Token = "error."+code, r.PostFormValue("token")
	v.Form.Name, v.Form.Mail, v.Form.Text = r.PostFormValue("name"), r.PostFormValue("mail"), r.PostFormValue("text")
	s.show(w, v, status)
}

func (s *Server) webRegister(w http.ResponseWriter, r *http.Request) {
	v, _ := s.view(r, "register")
	if err := s.register(r, v.Lang, r.PostFormValue("name"), r.PostFormValue("mail"), r.PostFormValue("password")); err != nil {
		s.sorry(w, r, v, err)
		return
	}
	v.Page, v.Notice = "notice", "register.sent"
	s.show(w, v, http.StatusOK)
}

func (s *Server) webConfirm(w http.ResponseWriter, r *http.Request) {
	v, _ := s.view(r, "confirm")
	if _, err := s.store.Confirm(r.PostFormValue("token")); err != nil {
		s.sorry(w, r, v, err)
		return
	}
	v.Page, v.Notice = "signin", "confirm.done"
	s.show(w, v, http.StatusOK)
}

func (s *Server) webSignIn(w http.ResponseWriter, r *http.Request) {
	v, _ := s.view(r, "signin")
	token, a, err := s.signIn(r, r.PostFormValue("name"), r.PostFormValue("password"), true)
	if err != nil {
		if errors.Is(err, store.ErrBanned) {
			v.Until, v.Reason = a.BannedUntil.UTC().Format(time.DateOnly), a.BanReason
		}
		s.sorry(w, r, v, err)
		return
	}
	setCookie(w, token)
	http.Redirect(w, r, "/"+v.Lang+"/account", http.StatusSeeOther)
}

func setCookie(w http.ResponseWriter, token string) {
	c := &http.Cookie{Name: cookieName, Value: token, Path: "/", Secure: true, HttpOnly: true, SameSite: http.SameSiteStrictMode}
	if token == "" {
		c.MaxAge = -1
	}
	http.SetCookie(w, c)
}

func (s *Server) webForgot(w http.ResponseWriter, r *http.Request) {
	v, _ := s.view(r, "forgot")
	if err := s.forgot(r, v.Lang, r.PostFormValue("mail")); err != nil {
		s.sorry(w, r, v, err)
		return
	}
	v.Page, v.Notice = "notice", "forgot.sent"
	s.show(w, v, http.StatusOK)
}

func (s *Server) webReset(w http.ResponseWriter, r *http.Request) {
	v, _ := s.view(r, "reset")
	if err := s.store.Reset(r.Context(), r.PostFormValue("token"), r.PostFormValue("password")); err != nil {
		s.sorry(w, r, v, err)
		return
	}
	v.Page, v.Notice = "signin", "password.changed"
	s.show(w, v, http.StatusOK)
}

var errText = errors.New("the text is empty or too long")

func (s *Server) webContact(w http.ResponseWriter, r *http.Request) {
	v, _ := s.view(r, "contact")
	from, valid := mail.ParseAddress(r.PostFormValue("mail"))
	text := strings.TrimSpace(r.PostFormValue("text"))
	switch {
	case !valid:
		s.sorry(w, r, v, errMail)
	case text == "" || len(text) > 8000:
		s.sorry(w, r, v, errText)
	case !s.limits.mailFrom.Allow(s.address(r)):
		s.sorry(w, r, v, errTooMany)
	default:
		s.later(func() {
			s.send(mail.Message{To: s.config.Operator.Mail, ReplyTo: from, Subject: "Open1602: contact form", Text: "From: " + from + "\n\n" + text})
		})
		v.Page, v.Notice = "notice", "contact.sent"
		s.show(w, v, http.StatusOK)
	}
}

// tellOperator says that a report waits. What it is about stays on the server.
func (s *Server) tellOperator() {
	if s.config.Operator.Mail == "" || !s.limits.mailTo.Allow("operator") {
		return // the next one says so
	}
	s.later(func() {
		s.send(mail.Message{To: s.config.Operator.Mail, Subject: "Open1602: a new report",
			Text: "A player reported something. On the server: open1602-online reports\n"})
	})
}

// --- The account ---

func (s *Server) member(h func(http.ResponseWriter, *http.Request, view, store.Account)) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		v, a := s.view(r, "account")
		if v.Account == "" {
			http.Redirect(w, r, "/"+v.Lang+"/signin", http.StatusSeeOther)
			return
		}
		h(w, r, v, a)
	}
}

// again checks the password before something that cannot be undone.
func (s *Server) again(r *http.Request, a store.Account) error {
	if !s.limits.account.Allow(s.address(r) + " " + strings.ToLower(a.Name)) {
		return errTooMany
	}
	return s.store.CheckPassword(r.Context(), a.ID, r.PostFormValue("password"))
}

func (s *Server) webSignOut(w http.ResponseWriter, r *http.Request, v view, _ store.Account) {
	if c, err := r.Cookie(cookieName); err == nil {
		if err := s.store.SignOut(c.Value); err != nil {
			s.sorry(w, r, v, err)
			return
		}
	}
	setCookie(w, "")
	http.Redirect(w, r, "/"+v.Lang+"/", http.StatusSeeOther)
}

func (s *Server) webPassword(w http.ResponseWriter, r *http.Request, v view, a store.Account) {
	err := s.again(r, a)
	if err == nil {
		err = s.store.SetPassword(r.Context(), a.ID, r.PostFormValue("new"))
	}
	if err != nil {
		s.sorry(w, r, v, err)
		return
	}
	setCookie(w, "")
	v.Page, v.Notice, v.Account = "signin", "password.changed", ""
	s.show(w, v, http.StatusOK)
}

func (s *Server) webDelete(w http.ResponseWriter, r *http.Request, v view, a store.Account) {
	err := s.again(r, a)
	if err == nil {
		err = s.store.Delete(a.ID)
	}
	if err != nil {
		s.sorry(w, r, v, err)
		return
	}
	s.lobby.Leave(a.ID)
	setCookie(w, "")
	v.Page, v.Notice, v.Account = "notice", "account.deleted", ""
	s.show(w, v, http.StatusOK)
}

// webData is everything stored about an account, as a file.
func (s *Server) webData(w http.ResponseWriter, r *http.Request, v view, a store.Account) {
	reports, err := s.store.ReportsBy(a.Name)
	if err != nil {
		s.sorry(w, r, v, err)
		return
	}
	list, err := s.store.Friends(a.ID)
	if err != nil {
		s.sorry(w, r, v, err)
		return
	}
	type friend struct{ Name, State string }
	friends := make([]friend, len(list))
	for i, f := range list {
		friends[i] = friend{f.Name, f.State}
	}
	type report struct{ Created, About, Reason string }
	written := []report{}
	for _, r := range reports {
		written = append(written, report{r.Created.UTC().Format(time.RFC3339), r.About, r.Reason})
	}
	w.Header().Set("Content-Disposition", `attachment; filename="open1602-account.json"`)
	answer(w, map[string]any{"name": a.Name, "mail": a.Mail, "created": a.Created.UTC(), "muted_until": a.MutedUntil.UTC(),
		"friends": friends, "reports_written": written})
}
