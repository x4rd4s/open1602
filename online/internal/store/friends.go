// SPDX-License-Identifier: GPL-3.0-or-later

package store

import (
	"database/sql"
	"errors"
	"strings"
)

// maxFriends limits a player's list, and separately the requests of others that wait in it.
const maxFriends = 200

// Friend is another player in someone's list.
type Friend struct {
	ID    int64
	Name  string
	State string // "friend", "asked" (by the player), "asks" (the player) or "blocked"
}

// Friends is a player's list by name. That a request was declined is not in it.
func (s *Store) Friends(account int64) ([]Friend, error) {
	rows, err := s.db.Query(`SELECT a.id, a.name, CASE f.state WHEN 'declined' THEN 'asked' ELSE f.state END, a.name_key
			FROM friends f JOIN accounts a ON a.id = f.other WHERE f.account = ?1
		UNION ALL SELECT a.id, a.name, 'asks', a.name_key
			FROM friends f JOIN accounts a ON a.id = f.account WHERE f.other = ?1 AND f.state = 'asked'
		ORDER BY 4`, account)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	out := []Friend{}
	for rows.Next() {
		var f Friend
		var key string
		if err := rows.Scan(&f.ID, &f.Name, &f.State, &key); err != nil {
			return nil, err
		}
		out = append(out, f)
	}
	return out, rows.Err()
}

// FriendNamed finds a friend.
func (s *Store) FriendNamed(account int64, name string) (Friend, error) {
	f := Friend{State: "friend"}
	err := s.db.QueryRow(`SELECT a.id, a.name FROM friends f JOIN accounts a ON a.id = f.other
		WHERE f.account = ? AND f.state = 'friend' AND a.name_key = ?`, account, strings.ToLower(name)).Scan(&f.ID, &f.Name)
	return f, notFound(err)
}

// AddFriend asks a player for friendship, or accepts if that player asked. Someone who blocked or
// declined the asking player gets no request, and the asking player does not learn of it.
func (s *Store) AddFriend(account int64, name string) error {
	return s.withOther(account, name, func(tx *sql.Tx, other int64) error {
		mine, err := friendState(tx, account, other)
		if err != nil || mine == "friend" || mine == "asked" || mine == "declined" {
			return err
		}
		theirs, err := friendState(tx, other, account)
		if err != nil {
			return err
		}
		state := "asked"
		switch theirs {
		case "asked", "declined":
			state = "friend"
			if _, err := tx.Exec("UPDATE friends SET state = 'friend' WHERE account = ? AND other = ?", other, account); err != nil {
				return err
			}
		case "blocked":
			state = "declined"
		}
		if state == "asked" {
			var waiting int
			if err := tx.QueryRow("SELECT count(*) FROM friends WHERE other = ? AND state = 'asked'", other).Scan(&waiting); err != nil {
				return err
			}
			if waiting >= maxFriends {
				return ErrFull
			}
		}
		return setFriend(tx, account, other, state)
	})
}

// RemoveFriend ends a friendship, takes a request back, declines one, or lifts a block.
func (s *Store) RemoveFriend(account int64, name string) error {
	return s.withOther(account, name, func(tx *sql.Tx, other int64) error { return removeFriend(tx, account, other) })
}

// Block ends what there is between the two; requests of the other player do not arrive any more.
func (s *Store) Block(account int64, name string) error {
	return s.withOther(account, name, func(tx *sql.Tx, other int64) error {
		if err := removeFriend(tx, account, other); err != nil {
			return err
		}
		return setFriend(tx, account, other, "blocked")
	})
}

func (s *Store) withOther(account int64, name string, f func(*sql.Tx, int64) error) error {
	return s.write(func(tx *sql.Tx) error {
		var other int64
		if err := tx.QueryRow("SELECT id FROM accounts WHERE name_key = ?", strings.ToLower(name)).Scan(&other); err != nil {
			return notFound(err)
		}
		if other == account {
			return ErrSelf
		}
		return f(tx, other)
	})
}

func friendState(tx *sql.Tx, account, other int64) (string, error) {
	var state string
	err := tx.QueryRow("SELECT state FROM friends WHERE account = ? AND other = ?", account, other).Scan(&state)
	if errors.Is(err, sql.ErrNoRows) {
		return "", nil
	}
	return state, err
}

func setFriend(tx *sql.Tx, account, other int64, state string) error {
	var n int
	if err := tx.QueryRow("SELECT count(*) FROM friends WHERE account = ? AND other <> ?", account, other).Scan(&n); err != nil {
		return err
	}
	if n >= maxFriends {
		return ErrFull
	}
	_, err := tx.Exec("INSERT OR REPLACE INTO friends VALUES (?, ?, ?)", account, other, state)
	return err
}

func removeFriend(tx *sql.Tx, account, other int64) error {
	_, err := tx.Exec("DELETE FROM friends WHERE account = ? AND other = ?", account, other)
	if err == nil {
		_, err = tx.Exec("DELETE FROM friends WHERE account = ? AND other = ? AND state = 'friend'", other, account)
	}
	if err == nil {
		_, err = tx.Exec("UPDATE friends SET state = 'declined' WHERE account = ? AND other = ? AND state = 'asked'", other, account)
	}
	return err
}
