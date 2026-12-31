// SPDX-License-Identifier: GPL-3.0-or-later

package store

import (
	"fmt"
	"testing"
)

func TestFriends(t *testing.T) {
	s, _ := open(t)
	a, b := account(t, s, "Anna"), account(t, s, "Bernd")
	lists := func(anna, bernd string) {
		t.Helper()
		for id, wanted := range map[int64]string{a.ID: anna, b.ID: bernd} {
			list, err := s.Friends(id)
			want(t, err, nil)
			got := ""
			for _, f := range list {
				got += f.Name + " " + f.State
			}
			if got != wanted {
				t.Fatalf("%d: %q, want %q", id, got, wanted)
			}
		}
	}
	want(t, s.AddFriend(a.ID, "anna"), ErrSelf)
	want(t, s.AddFriend(a.ID, "nobody"), ErrNotFound)
	want(t, s.AddFriend(a.ID, "bernd"), nil)
	lists("Bernd asked", "Anna asks")
	_, err := s.FriendNamed(a.ID, "Bernd")
	want(t, err, ErrNotFound)

	// Declined: Anna is not told, and asking again without taking it back does nothing.
	want(t, s.RemoveFriend(b.ID, "Anna"), nil)
	lists("Bernd asked", "")
	want(t, s.AddFriend(a.ID, "Bernd"), nil)
	lists("Bernd asked", "")
	want(t, s.AddFriend(b.ID, "Anna"), nil)
	lists("Bernd friend", "Anna friend")
	f, err := s.FriendNamed(b.ID, "ANNA")
	want(t, err, nil)
	if f.ID != a.ID || f.Name != "Anna" {
		t.Fatal(f)
	}

	want(t, s.Block(b.ID, "Anna"), nil)
	lists("", "Anna blocked")
	want(t, s.AddFriend(a.ID, "Bernd"), nil)
	lists("Bernd asked", "Anna blocked")
	want(t, s.RemoveFriend(a.ID, "Bernd"), nil)
	lists("", "Anna blocked")
	want(t, s.RemoveFriend(b.ID, "Anna"), nil)
	want(t, s.AddFriend(a.ID, "Bernd"), nil)
	lists("Bernd asked", "Anna asks")
	want(t, s.Block(b.ID, "Anna"), nil)
	lists("Bernd asked", "Anna blocked")
	want(t, s.AddFriend(b.ID, "Anna"), nil) // thought better of it
	lists("Bernd friend", "Anna friend")
	want(t, s.RemoveFriend(a.ID, "Bernd"), nil)
	lists("", "")

	want(t, s.AddFriend(a.ID, "Bernd"), nil)
	want(t, s.Delete(b.ID), nil)
	var left int
	want(t, s.db.QueryRow("SELECT count(*) FROM friends").Scan(&left), nil)
	if left != 0 {
		t.Fatal("friends of a deleted account stay")
	}
}

func TestFriendsAreLimited(t *testing.T) {
	s, _ := open(t)
	a, b, c := account(t, s, "Anna"), account(t, s, "Bernd"), account(t, s, "Carla")
	for i := range maxFriends {
		_, err := s.db.Exec("INSERT INTO accounts (id, name, name_key, mail, password, created) VALUES (?1, ?2, ?2, ?2, '', 0)",
			1000+i, fmt.Sprintf("p%d", i))
		want(t, err, nil)
		_, err = s.db.Exec("INSERT INTO friends VALUES (?1, ?2, 'blocked'), (?2, ?3, 'asked')", a.ID, 1000+i, b.ID)
		want(t, err, nil)
	}
	want(t, s.AddFriend(a.ID, "Carla"), ErrFull)
	want(t, s.Block(a.ID, "Carla"), ErrFull)
	want(t, s.AddFriend(c.ID, "Bernd"), ErrFull)
	want(t, s.RemoveFriend(b.ID, "p0"), nil)
	want(t, s.AddFriend(c.ID, "Bernd"), nil)
}
