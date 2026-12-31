// SPDX-License-Identifier: GPL-3.0-or-later

package store

import (
	"context"
	"errors"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

const password = "correct horse"

func open(t *testing.T) (*Store, *time.Time) {
	t.Helper()
	s, err := Open(filepath.Join(t.TempDir(), "with space.db"))
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() { _ = s.Close() })
	now := time.Unix(1_800_000_000, 0)
	s.Now = func() time.Time { return now }
	return s, &now
}

func account(t *testing.T, s *Store, name string) Account {
	t.Helper()
	r, err := s.Register(t.Context(), name, strings.ToLower(name)+"@example.org", password)
	if err != nil {
		t.Fatal(err)
	}
	if _, err := s.Confirm(r.Token); err != nil {
		t.Fatal(err)
	}
	a, err := scanAccount(s.db.QueryRow("SELECT "+accountFields+" FROM accounts a WHERE name = ?", name))
	if err != nil {
		t.Fatal(err)
	}
	return a
}

func want(t *testing.T, got, wanted error) {
	t.Helper()
	if !errors.Is(got, wanted) {
		t.Fatalf("got %v, want %v", got, wanted)
	}
}

func signIn(s *Store, who, pw string) error {
	_, _, err := s.SignIn(context.Background(), who, pw, false)
	return err
}

func TestNames(t *testing.T) {
	for name, ok := range map[string]bool{"Anna": true, "Jörg_1602": true, "ab": false, "a b c": false, "Admin": false,
		"<b>x</b>": false, "Аnna": false /* a Cyrillic letter */, strings.Repeat("x", 21): false, strings.Repeat("ü", 20): true} {
		if _, got := nameKey(name); got != ok {
			t.Errorf("%q: %v", name, got)
		}
	}
}

func TestRegisterAndSignIn(t *testing.T) {
	s, now := open(t)
	ctx := t.Context()
	r, err := s.Register(ctx, "Anna", "anna@example.org", password)
	want(t, err, nil)
	_, err = s.Register(ctx, "ANNA", "other@example.org", password)
	want(t, err, ErrNameTaken)
	_, err = s.Register(ctx, "Bernd", "b@example.org", "short")
	want(t, err, ErrPassword)
	want(t, signIn(s, "Anna", password), ErrUnconfirmed)
	want(t, signIn(s, "Anna", "wrong password"), ErrWrong)
	want(t, signIn(s, "anna@example.org", password), ErrWrong) // would tell whether the address is known
	_, err = s.Confirm(r.Token + "x")
	want(t, err, ErrNotFound)
	name, err := s.Confirm(r.Token)
	want(t, err, nil)
	if name != "Anna" {
		t.Fatal(name)
	}
	_, err = s.Confirm(r.Token)
	want(t, err, ErrNotFound)
	want(t, signIn(s, "nobody", password), ErrWrong)
	want(t, signIn(s, "anna@example.org", password), nil)

	secret, _, err := s.SignIn(ctx, "aNNa", password, false)
	want(t, err, nil)
	a, err := s.Session(ctx, secret, false)
	want(t, err, nil)
	if a.Name != "Anna" {
		t.Fatal(a.Name)
	}
	_, err = s.Session(ctx, secret, true)
	want(t, err, ErrNotFound) // a session of the game is none of the website
	*now = now.Add(GameSession - time.Hour)
	_, err = s.Session(ctx, secret, false)
	want(t, err, nil)
	*now = now.Add(GameSession - time.Hour) // used meanwhile
	_, err = s.Session(ctx, secret, false)
	want(t, err, nil)
	*now = now.Add(GameSession + time.Hour)
	_, err = s.Session(ctx, secret, false)
	want(t, err, ErrNotFound)
	want(t, s.Sweep(), nil)
}

func TestKnownAddress(t *testing.T) {
	s, now := open(t)
	account(t, s, "Anna")
	r, err := s.Register(t.Context(), "Mallory", "anna@example.org", password)
	want(t, err, nil)
	if r.Token != "" || r.Known != "Anna" {
		t.Fatalf("%+v", r)
	}
	// From outside it looks like any registration: the name is held and waits for its mail.
	_, err = s.Register(t.Context(), "Mallory", "x@example.org", password)
	want(t, err, ErrNameTaken)
	want(t, signIn(s, "Mallory", password), ErrUnconfirmed)
	*now = now.Add(PendingFor)
	_, err = s.Register(t.Context(), "Mallory", "x@example.org", password)
	want(t, err, nil)
}

func TestTwoRegistrationsOneAddress(t *testing.T) {
	s, _ := open(t)
	one, err := s.Register(t.Context(), "Anna", "a@example.org", password)
	want(t, err, nil)
	two, err := s.Register(t.Context(), "Bernd", "a@example.org", password)
	want(t, err, nil)
	_, err = s.Confirm(one.Token)
	want(t, err, nil)
	_, err = s.Confirm(two.Token)
	want(t, err, ErrNotFound)
}

func TestReset(t *testing.T) {
	s, now := open(t)
	ctx := t.Context()
	account(t, s, "Anna")
	_, err := s.StartReset("nobody@example.org")
	want(t, err, ErrNotFound)
	old, err := s.StartReset("anna@example.org")
	want(t, err, nil)
	*now = now.Add(ResetFor)
	want(t, s.Reset(ctx, old, "a new password"), ErrNotFound)
	first, _ := s.StartReset("anna@example.org")
	second, _ := s.StartReset("anna@example.org")
	session, _, err := s.SignIn(ctx, "Anna", password, true)
	want(t, err, nil)
	want(t, s.Reset(ctx, first, "short"), ErrPassword)
	want(t, s.Reset(ctx, first, "a new password"), nil)
	want(t, s.Reset(ctx, second, "another password"), ErrNotFound)
	_, err = s.Session(ctx, session, true)
	want(t, err, ErrNotFound)
	want(t, signIn(s, "Anna", password), ErrWrong)
	want(t, signIn(s, "Anna", "a new password"), nil)
}

func TestBan(t *testing.T) {
	s, now := open(t)
	ctx := t.Context()
	a := account(t, s, "Anna")
	session, _, err := s.SignIn(ctx, "Anna", password, false)
	want(t, err, nil)
	want(t, s.Ban("nobody", *now, ""), ErrNotFound)
	want(t, s.Ban("anna", now.Add(24*time.Hour), "spam"), nil)
	_, err = s.Session(ctx, session, false)
	want(t, err, ErrNotFound)
	want(t, signIn(s, "Anna", "wrong password"), ErrWrong)
	want(t, signIn(s, "Anna", password), ErrBanned)
	want(t, s.Delete(a.ID), nil)
	r, err := s.Register(ctx, "Anna2", "anna@example.org", password)
	want(t, err, nil)
	_, err = s.Confirm(r.Token)
	want(t, err, ErrBanned)
	*now = now.Add(25 * time.Hour)
	_, err = s.Confirm(r.Token)
	want(t, err, nil)
}

func TestDeleteAndReports(t *testing.T) {
	s, now := open(t)
	a := account(t, s, "Anna")
	secret, _, err := s.SignIn(t.Context(), "Anna", password, false)
	want(t, err, nil)
	want(t, s.CheckPassword(t.Context(), a.ID, "wrong password"), ErrWrong)
	want(t, s.AddReport(Report{Reporter: "Anna", About: "Bernd", Kind: "chat", Reason: "rude", Content: "…"}), nil)
	want(t, s.Delete(a.ID), nil)
	_, err = s.Session(t.Context(), secret, false)
	want(t, err, ErrNotFound)
	open, err := s.Reports(false)
	want(t, err, nil)
	if len(open) != 1 || open[0].About != "Bernd" {
		t.Fatalf("%+v", open)
	}
	want(t, s.CloseReport(open[0].ID), nil)
	want(t, s.CloseReport(99), ErrNotFound)
	if open, _ = s.Reports(false); len(open) != 0 {
		t.Fatal("still open")
	}
	*now = now.Add(ReportsFor)
	want(t, s.Sweep(), nil)
	if all, _ := s.Reports(true); len(all) != 0 {
		t.Fatal("kept for too long")
	}
}

func TestBackupAndReopen(t *testing.T) {
	s, _ := open(t)
	account(t, s, "Anna")
	copyPath := filepath.Join(t.TempDir(), "copy.db")
	want(t, s.Backup(copyPath), nil)
	c, err := Open(copyPath)
	want(t, err, nil)
	defer c.Close()
	want(t, signIn(c, "Anna", password), nil)
	if string(c.pepper) != string(s.pepper) {
		t.Fatal("another key")
	}
}
