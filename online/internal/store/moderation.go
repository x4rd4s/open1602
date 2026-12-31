// SPDX-License-Identifier: GPL-3.0-or-later

package store

import (
	"database/sql"
	"errors"
	"strings"
	"time"
)

// Report is something a player told the operator about.
type Report struct {
	ID              int64
	Created         time.Time
	Reporter, About string // names
	Kind            string // "chat", "game" or "message"
	Reason          string // what the reporter wrote
	Content         string // what it is about, as the service had it
	Done            bool
}

// AddReport keeps a report for the operator.
func (s *Store) AddReport(r Report) error {
	_, err := s.db.Exec("INSERT INTO reports (created, reporter, about, kind, reason, content) VALUES (?, ?, ?, ?, ?, ?)",
		s.Now().Unix(), r.Reporter, r.About, r.Kind, r.Reason, r.Content)
	return err
}

// Reports lists the open reports, or all of them, oldest first.
func (s *Store) Reports(all bool) ([]Report, error) {
	rows, err := s.db.Query("SELECT id, created, reporter, about, kind, reason, content, done FROM reports WHERE done = 0 OR ? ORDER BY id", all)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var out []Report
	for rows.Next() {
		var r Report
		var created int64
		if err := rows.Scan(&r.ID, &created, &r.Reporter, &r.About, &r.Kind, &r.Reason, &r.Content, &r.Done); err != nil {
			return nil, err
		}
		r.Created = time.Unix(created, 0)
		out = append(out, r)
	}
	return out, rows.Err()
}

// ReportsBy lists what a player reported.
func (s *Store) ReportsBy(name string) ([]Report, error) {
	all, err := s.Reports(true)
	out := all[:0]
	for _, r := range all {
		if r.Reporter == name {
			out = append(out, r)
		}
	}
	return out, err
}

// CloseReport marks a report as dealt with.
func (s *Store) CloseReport(id int64) error {
	return one(s.db.Exec("UPDATE reports SET done = 1 WHERE id = ?", id))
}

// Mute keeps a player from writing until then; a past time lifts it.
func (s *Store) Mute(name string, until time.Time) error {
	return one(s.db.Exec("UPDATE accounts SET muted_until = ? WHERE name_key = ?", max(until.Unix(), 0), strings.ToLower(name)))
}

// Ban ends every session of a player and lets it in only after that time; a past time lifts the ban.
// The address cannot be used for a new account meanwhile.
func (s *Store) Ban(name string, until time.Time, reason string) error {
	return s.write(func(tx *sql.Tx) error {
		var id int64
		var mail string
		if err := tx.QueryRow("SELECT id, mail FROM accounts WHERE name_key = ?", strings.ToLower(name)).Scan(&id, &mail); err != nil {
			return notFound(err)
		}
		unix := max(until.Unix(), 0)
		_, err := tx.Exec("UPDATE accounts SET banned_until = ?, ban_reason = ? WHERE id = ?", unix, reason, id)
		if err == nil {
			_, err = tx.Exec("INSERT OR REPLACE INTO banned_mails VALUES (?, ?)", s.mailHash(mail), unix)
		}
		if err == nil && until.After(s.Now()) {
			_, err = tx.Exec("DELETE FROM sessions WHERE account = ?", id)
		}
		return err
	})
}

func one(res sql.Result, err error) error {
	if err != nil {
		return err
	}
	if n, err := res.RowsAffected(); err != nil || n == 0 {
		return errors.Join(err, ErrNotFound)
	}
	return nil
}

// Banned lists the accounts banned now.
func (s *Store) Banned() (map[int64]bool, error) {
	rows, err := s.db.Query("SELECT id FROM accounts WHERE banned_until > ?", s.Now().Unix())
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	out := map[int64]bool{}
	for rows.Next() {
		var id int64
		if err := rows.Scan(&id); err != nil {
			return nil, err
		}
		out[id] = true
	}
	return out, rows.Err()
}

// DeleteNamed deletes the account of that name.
func (s *Store) DeleteNamed(name string) error {
	return one(s.db.Exec("DELETE FROM accounts WHERE name_key = ?", strings.ToLower(name)))
}
