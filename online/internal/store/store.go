// SPDX-License-Identifier: GPL-3.0-or-later

// Package store keeps accounts, sessions, friends, sanctions and reports in one SQLite file.
package store

import (
	"context"
	"crypto/hmac"
	"crypto/rand"
	"crypto/sha256"
	"database/sql"
	"encoding/hex"
	"errors"
	"fmt"
	"net/url"
	"strings"
	"time"

	_ "modernc.org/sqlite" // the driver
)

// What a caller may tell the player.
var (
	ErrNotFound    = errors.New("not found")
	ErrNameTaken   = errors.New("the name is taken")
	ErrNameInvalid = errors.New("the name is not allowed")
	ErrPassword    = errors.New("the password is too short or too long")
	ErrWrong       = errors.New("wrong name or password")
	ErrUnconfirmed = errors.New("the mail address is not confirmed yet")
	ErrBanned      = errors.New("the account is banned")
	ErrBusy        = errors.New("too much going on, later again")
	ErrFull        = errors.New("the list is full")
	ErrSelf        = errors.New("that is the player's own name")
)

// How long things last.
const (
	PendingFor    = 48 * time.Hour
	ResetFor      = time.Hour
	GameSession   = 90 * 24 * time.Hour // without use
	WebSession    = 24 * time.Hour      // without use
	ReportsFor    = 90 * 24 * time.Hour
	touchInterval = time.Hour // how often the use of a session is written down
)

// Store is the database. Safe for use by several goroutines.
type Store struct {
	db     *sql.DB
	pepper []byte           // key of the hashes of banned addresses
	Now    func() time.Time // for tests
	hashes chan struct{}    // one element per password being hashed
}

// Account is one player.
type Account struct {
	ID          int64
	Name, Mail  string
	Created     time.Time
	MutedUntil  time.Time
	BannedUntil time.Time
	BanReason   string
}

// Each step is run once, in order; only ever add to the end.
var migrations = []string{`
CREATE TABLE accounts (
	id INTEGER PRIMARY KEY AUTOINCREMENT,
	name TEXT NOT NULL,
	name_key TEXT NOT NULL UNIQUE,
	mail TEXT NOT NULL UNIQUE,
	password TEXT NOT NULL,
	created INTEGER NOT NULL,
	muted_until INTEGER NOT NULL DEFAULT 0,
	banned_until INTEGER NOT NULL DEFAULT 0,
	ban_reason TEXT NOT NULL DEFAULT ''
) STRICT;
-- Registered, address not confirmed. "known": the address has an account already, so that the link in
-- its mail does not exist; nothing but the mail shows the difference.
CREATE TABLE pending (
	token BLOB PRIMARY KEY,
	name TEXT NOT NULL,
	name_key TEXT NOT NULL UNIQUE,
	mail TEXT NOT NULL,
	password TEXT NOT NULL,
	known INTEGER NOT NULL,
	expires INTEGER NOT NULL
) STRICT;
CREATE TABLE sessions (
	token BLOB PRIMARY KEY,
	account INTEGER NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
	web INTEGER NOT NULL,
	used INTEGER NOT NULL
) STRICT;
CREATE INDEX sessions_account ON sessions(account);
CREATE TABLE resets (
	token BLOB PRIMARY KEY,
	account INTEGER NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
	expires INTEGER NOT NULL
) STRICT;
CREATE TABLE banned_mails (hash BLOB PRIMARY KEY, until INTEGER NOT NULL) STRICT;
CREATE TABLE reports (
	id INTEGER PRIMARY KEY AUTOINCREMENT,
	created INTEGER NOT NULL,
	reporter TEXT NOT NULL,
	about TEXT NOT NULL,
	kind TEXT NOT NULL,
	reason TEXT NOT NULL,
	content TEXT NOT NULL,
	done INTEGER NOT NULL DEFAULT 0
) STRICT;
CREATE TABLE secrets (name TEXT PRIMARY KEY, value BLOB NOT NULL) STRICT;
`, `
-- What account made of other: 'friend' (then both ways), 'asked' for friendship, 'declined' (asked, and
-- other does not want to see it; account is not told) or 'blocked'.
CREATE TABLE friends (
	account INTEGER NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
	other INTEGER NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
	state TEXT NOT NULL,
	PRIMARY KEY (account, other)
) STRICT, WITHOUT ROWID;
CREATE INDEX friends_other ON friends(other, state);
`}

// Open opens or creates the database file.
func Open(path string) (*Store, error) {
	q := url.Values{"_pragma": {"foreign_keys(1)", "journal_mode(WAL)", "synchronous(NORMAL)", "busy_timeout(5000)",
		"secure_delete(1)"}, "_txlock": {"immediate"}}
	db, err := sql.Open("sqlite", (&url.URL{Scheme: "file", Opaque: url.PathEscape(path), RawQuery: q.Encode()}).String())
	if err != nil {
		return nil, err
	}
	s := &Store{db: db, Now: time.Now, hashes: make(chan struct{}, 4)}
	if err := s.migrate(); err != nil {
		return nil, errors.Join(err, db.Close())
	}
	return s, nil
}

// Close closes the file.
func (s *Store) Close() error { return s.db.Close() }

// Backup writes a consistent copy to a new file while the service runs.
func (s *Store) Backup(path string) error {
	_, err := s.db.Exec("VACUUM INTO ?", path)
	return err
}

func (s *Store) migrate() error {
	return s.write(func(tx *sql.Tx) error {
		var version int
		if err := tx.QueryRow("PRAGMA user_version").Scan(&version); err != nil {
			return err
		}
		if version > len(migrations) {
			return fmt.Errorf("store: the database is of a newer version (%d)", version)
		}
		for _, step := range migrations[version:] {
			if _, err := tx.Exec(step); err != nil {
				return err
			}
		}
		if _, err := tx.Exec(fmt.Sprintf("PRAGMA user_version = %d", len(migrations))); err != nil {
			return err
		}
		if _, err := tx.Exec("INSERT OR IGNORE INTO secrets VALUES ('pepper', ?)", random()); err != nil {
			return err
		}
		return tx.QueryRow("SELECT value FROM secrets WHERE name = 'pepper'").Scan(&s.pepper)
	})
}

func (s *Store) write(f func(*sql.Tx) error) error {
	tx, err := s.db.Begin()
	if err != nil {
		return err
	}
	if err := f(tx); err != nil {
		return errors.Join(err, tx.Rollback())
	}
	return tx.Commit()
}

// Sweep deletes what has expired.
func (s *Store) Sweep() error {
	now := s.Now()
	return s.write(func(tx *sql.Tx) error {
		for _, d := range []struct {
			query string
			arg   int64
		}{
			{"DELETE FROM pending WHERE expires <= ?", now.Unix()},
			{"DELETE FROM resets WHERE expires <= ?", now.Unix()},
			{"DELETE FROM banned_mails WHERE until <= ?", now.Unix()},
			{"DELETE FROM sessions WHERE web = 0 AND used <= ?", now.Add(-GameSession).Unix()},
			{"DELETE FROM sessions WHERE web = 1 AND used <= ?", now.Add(-WebSession).Unix()},
			{"DELETE FROM reports WHERE created <= ?", now.Add(-ReportsFor).Unix()},
		} {
			if _, err := tx.Exec(d.query, d.arg); err != nil {
				return err
			}
		}
		return nil
	})
}

// --- Names and tokens ---

var reserved = []string{"admin", "administrator", "moderator", "mod", "operator", "server", "system", "support",
	"open1602", "host", "gastgeber"}

// nameKey is what must be unique; false for a name nobody may have.
func nameKey(name string) (string, bool) {
	n := 0
	for _, r := range name {
		n++
		if !(r >= 'a' && r <= 'z' || r >= 'A' && r <= 'Z' || r >= '0' && r <= '9' || strings.ContainsRune("-_äöüÄÖÜß", r)) {
			return "", false
		}
	}
	key := strings.ToLower(name)
	for _, r := range reserved {
		if key == r {
			return "", false
		}
	}
	return key, n >= 3 && n <= 20
}

func random() []byte {
	b := make([]byte, 32)
	_, _ = rand.Read(b) // never fails
	return b
}

// newToken returns a secret for the player and the hash that is stored.
func newToken() (string, []byte) {
	secret := hex.EncodeToString(random())
	return secret, tokenHash(secret)
}

func tokenHash(secret string) []byte {
	h := sha256.Sum256([]byte(secret))
	return h[:]
}

func (s *Store) mailHash(mail string) []byte {
	h := hmac.New(sha256.New, s.pepper)
	h.Write([]byte(mail))
	return h.Sum(nil)
}

// --- Registration ---

// Registration says which mail to send.
type Registration struct {
	Token string // for the link that confirms; empty if the address has an account already
	Known string // the name of that account
}

// Register notes a new account until its address is confirmed. The caller answers the same whether
// the address was known or not.
func (s *Store) Register(ctx context.Context, name, mail, password string) (Registration, error) {
	key, ok := nameKey(name)
	if !ok {
		return Registration{}, ErrNameInvalid
	}
	hash, err := s.hash(ctx, password)
	if err != nil {
		return Registration{}, err
	}
	var r Registration
	secret, token := newToken()
	now := s.Now()
	err = s.write(func(tx *sql.Tx) error {
		if _, err := tx.Exec("DELETE FROM pending WHERE expires <= ?", now.Unix()); err != nil {
			return err
		}
		var taken bool
		if err := tx.QueryRow(`SELECT EXISTS (SELECT 1 FROM accounts WHERE name_key = ?1)
			OR EXISTS (SELECT 1 FROM pending WHERE name_key = ?1)`, key).Scan(&taken); err != nil {
			return err
		}
		if taken {
			return ErrNameTaken
		}
		err := tx.QueryRow("SELECT name FROM accounts WHERE mail = ?", mail).Scan(&r.Known)
		if errors.Is(err, sql.ErrNoRows) {
			r.Token = secret
		} else if err != nil {
			return err
		}
		_, err = tx.Exec("INSERT INTO pending VALUES (?, ?, ?, ?, ?, ?, ?)", token, name, key, mail, hash,
			r.Token == "", now.Add(PendingFor).Unix())
		return err
	})
	return r, err
}

// Confirm makes the account whose mail held this token.
func (s *Store) Confirm(secret string) (string, error) {
	var name string
	now := s.Now()
	err := s.write(func(tx *sql.Tx) error {
		var key, mail, hash string
		err := tx.QueryRow("SELECT name, name_key, mail, password FROM pending WHERE token = ? AND known = 0 AND expires > ?",
			tokenHash(secret), now.Unix()).Scan(&name, &key, &mail, &hash)
		if errors.Is(err, sql.ErrNoRows) {
			return ErrNotFound
		} else if err != nil {
			return err
		}
		var banned bool
		if err := tx.QueryRow("SELECT EXISTS (SELECT 1 FROM banned_mails WHERE hash = ? AND until > ?)", s.mailHash(mail),
			now.Unix()).Scan(&banned); err != nil {
			return err
		}
		if banned {
			return ErrBanned
		}
		// Another registration with this address may have been confirmed meanwhile.
		res, err := tx.Exec(`INSERT INTO accounts (name, name_key, mail, password, created) VALUES (?, ?, ?, ?, ?)
			ON CONFLICT DO NOTHING`, name, key, mail, hash, now.Unix())
		if err != nil {
			return err
		}
		if n, err := res.RowsAffected(); err != nil || n == 0 {
			return errors.Join(err, ErrNotFound)
		}
		_, err = tx.Exec("DELETE FROM pending WHERE token = ?", tokenHash(secret))
		return err
	})
	return name, err
}

// --- Signing in ---

const accountFields = "a.id, a.name, a.mail, a.created, a.muted_until, a.banned_until, a.ban_reason"

func scanAccount(row *sql.Row, more ...any) (Account, error) {
	var a Account
	var created, muted, banned int64
	err := row.Scan(append([]any{&a.ID, &a.Name, &a.Mail, &created, &muted, &banned, &a.BanReason}, more...)...)
	if errors.Is(err, sql.ErrNoRows) {
		return a, ErrNotFound
	}
	a.Created, a.MutedUntil, a.BannedUntil = time.Unix(created, 0), time.Unix(muted, 0), time.Unix(banned, 0)
	return a, err
}

// SignIn checks the password for a name or mail address and opens a session.
func (s *Store) SignIn(ctx context.Context, who, password string, web bool) (string, Account, error) {
	key := strings.ToLower(strings.TrimSpace(who))
	var hash string
	a, err := scanAccount(s.db.QueryRowContext(ctx, "SELECT "+accountFields+
		", a.password FROM accounts a WHERE a.name_key = ?1 OR a.mail = ?1", key), &hash)
	pending := false
	if errors.Is(err, ErrNotFound) {
		// Only by name: with the address the answer would tell whether it has an account.
		err = s.db.QueryRowContext(ctx, "SELECT password FROM pending WHERE name_key = ? AND expires > ?", key,
			s.Now().Unix()).Scan(&hash)
		pending = err == nil
		if errors.Is(err, sql.ErrNoRows) {
			hash, err = noHash, nil // the same work as for an account
		}
	}
	if err != nil {
		return "", a, err
	}
	ok, err := s.verify(ctx, password, hash)
	switch {
	case err != nil:
		return "", a, err
	case !ok:
		return "", a, ErrWrong
	case pending:
		return "", a, ErrUnconfirmed
	case a.BannedUntil.After(s.Now()):
		return "", a, ErrBanned
	}
	secret, token := newToken()
	// The password may have been changed, or the account banned, during the check.
	res, err := s.db.ExecContext(ctx, `INSERT INTO sessions SELECT ?, id, ?, ? FROM accounts
		WHERE id = ? AND password = ? AND banned_until <= ?`, token, web, s.Now().Unix(), a.ID, hash, s.Now().Unix())
	if err != nil {
		return "", a, err
	}
	if n, err := res.RowsAffected(); err != nil || n == 0 {
		return "", a, errors.Join(err, ErrWrong)
	}
	return secret, a, nil
}

// Session finds the account a session belongs to.
func (s *Store) Session(ctx context.Context, secret string, web bool) (Account, error) {
	now := s.Now()
	idle := GameSession
	if web {
		idle = WebSession
	}
	var used int64
	a, err := scanAccount(s.db.QueryRowContext(ctx, "SELECT "+accountFields+`, s.used FROM sessions s
		JOIN accounts a ON a.id = s.account WHERE s.token = ? AND s.web = ? AND s.used > ? AND a.banned_until <= ?`,
		tokenHash(secret), web, now.Add(-idle).Unix(), now.Unix()), &used)
	if err == nil && now.Unix()-used > int64(touchInterval.Seconds()) {
		_, err = s.db.ExecContext(ctx, "UPDATE sessions SET used = ? WHERE token = ?", now.Unix(), tokenHash(secret))
	}
	return a, err
}

// SignOut ends one session.
func (s *Store) SignOut(secret string) error {
	_, err := s.db.Exec("DELETE FROM sessions WHERE token = ?", tokenHash(secret))
	return err
}

// CheckPassword asks for the password again before something that cannot be undone.
func (s *Store) CheckPassword(ctx context.Context, account int64, password string) error {
	var hash string
	if err := s.db.QueryRowContext(ctx, "SELECT password FROM accounts WHERE id = ?", account).Scan(&hash); err != nil {
		return err
	}
	ok, err := s.verify(ctx, password, hash)
	if err == nil && !ok {
		err = ErrWrong
	}
	return err
}

// SetPassword changes the password and ends every session.
func (s *Store) SetPassword(ctx context.Context, account int64, password string) error {
	hash, err := s.hash(ctx, password)
	if err != nil {
		return err
	}
	return s.write(func(tx *sql.Tx) error { return setPassword(tx, account, hash) })
}

func setPassword(tx *sql.Tx, account int64, hash string) error {
	_, err := tx.Exec("UPDATE accounts SET password = ? WHERE id = ?", hash, account)
	for _, table := range []string{"sessions", "resets"} {
		if err == nil {
			_, err = tx.Exec("DELETE FROM "+table+" WHERE account = ?", account)
		}
	}
	return err
}

// StartReset returns the token for the mail to an address; ErrNotFound if it has no account.
func (s *Store) StartReset(mail string) (string, error) {
	secret, token := newToken()
	res, err := s.db.Exec("INSERT INTO resets SELECT ?, id, ? FROM accounts WHERE mail = ?", token,
		s.Now().Add(ResetFor).Unix(), mail)
	if err != nil {
		return "", err
	}
	if n, err := res.RowsAffected(); err != nil || n == 0 {
		return "", errors.Join(err, ErrNotFound)
	}
	return secret, nil
}

// Reset sets a new password with the token of a mail and ends every session.
func (s *Store) Reset(ctx context.Context, secret, password string) error {
	now := s.Now().Unix()
	var account int64
	const find = "SELECT account FROM resets WHERE token = ? AND expires > ?"
	// Before the work of hashing.
	if err := s.db.QueryRowContext(ctx, find, tokenHash(secret), now).Scan(&account); err != nil {
		return notFound(err)
	}
	hash, err := s.hash(ctx, password)
	if err != nil {
		return err
	}
	return s.write(func(tx *sql.Tx) error {
		if err := tx.QueryRow(find, tokenHash(secret), now).Scan(&account); err != nil {
			return notFound(err)
		}
		return setPassword(tx, account, hash)
	})
}

func notFound(err error) error {
	if errors.Is(err, sql.ErrNoRows) {
		return ErrNotFound
	}
	return err
}

// Delete removes the account and all that belongs to it. Reports about it stay until they expire.
func (s *Store) Delete(account int64) error {
	_, err := s.db.Exec("DELETE FROM accounts WHERE id = ?", account)
	return err
}
