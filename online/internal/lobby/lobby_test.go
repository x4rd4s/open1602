// SPDX-License-Identifier: GPL-3.0-or-later

package lobby

import (
	"context"
	"slices"
	"testing"
	"testing/synctest"
	"time"
)

func ask(l *Lobby, account int64, name string, n News) News {
	ctx, cancel := context.WithTimeout(context.Background(), 25*time.Second)
	defer cancel()
	return look(ctx, l, account, name, InLobby, n.Seen)
}

func look(ctx context.Context, l *Lobby, account int64, name, at string, seen Seen, friends ...Friend) News {
	n, err := l.News(ctx, account, name, at, seen, func() ([]Friend, error) { return slices.Clone(friends), nil })
	if err != nil {
		panic(err)
	}
	return n
}

func TestLobby(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		l := New()
		n := ask(l, 1, "Anna", News{})
		if len(*n.Games) != 0 || len(*n.People) != 1 {
			t.Fatalf("%+v", n)
		}
		start := time.Now()
		if n = ask(l, 1, "Anna", n); n.Games != nil || len(n.Lines) != 0 || time.Since(start) != 25*time.Second {
			t.Fatalf("news without any after %v: %+v", time.Since(start), n)
		}
		go func() {
			time.Sleep(time.Second)
			l.Say(2, "bernd", "Hallo")
		}()
		start = time.Now()
		n = ask(l, 1, "Anna", n)
		if len(n.Lines) != 1 || n.Lines[0].Text != "Hallo" || n.Games != nil || time.Since(start) != time.Second {
			t.Fatalf("%+v", n)
		}
		g := Game{Host: "bernd", Code: "ABCDEFGH", Players: 1, Slots: 4}
		l.Offer(2, g)
		if n = ask(l, 1, "Anna", n); len(*n.Games) != 1 || len(n.Lines) != 0 {
			t.Fatalf("%+v", n)
		}
		rev := n.Rev
		time.Sleep(GameFor - time.Second)
		l.Offer(2, g) // a sign of life is no news
		time.Sleep(2 * time.Second)
		l.Sweep(nil)
		if _, there := l.GameOf("Bernd"); !there {
			t.Fatal("the game is gone")
		}
		if n = ask(l, 1, "Anna", n); n.Rev == rev {
			t.Fatal("Anna was away and came back")
		}
		time.Sleep(GameFor)
		l.Sweep(nil)
		if people, games := l.Counts(); people != 0 || games != 0 {
			t.Fatal(people, games)
		}
		// A client from before a restart gets everything.
		if n = look(context.Background(), l, 1, "Anna", InLobby, Seen{Rev: 5, Chat: n.Chat + 1000}); n.Games == nil || len(n.Lines) != 1 {
			t.Fatalf("%+v", n)
		}
	})
}

func TestReportAndBan(t *testing.T) {
	l := New()
	for range chatLines + 10 {
		l.Say(1, "Anna", "x")
	}
	l.Say(2, "Bernd", "rude")
	if len(l.lines) != chatLines {
		t.Fatal(len(l.lines))
	}
	who, lines, ok := l.Reported(l.chat)
	if !ok || who != "Bernd" || len(lines) != around+1 {
		t.Fatal(who, lines, ok)
	}
	l.Offer(2, Game{Host: "Bernd"})
	l.Sweep(map[int64]bool{2: true})
	if _, _, ok := l.Reported(l.chat); ok {
		t.Fatal("the line of a banned player stayed")
	}
	if _, games := l.Counts(); games != 0 {
		t.Fatal("the game of a banned player stayed")
	}
}

func TestFriends(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		l := New()
		bernd, carla := Friend{Name: "Bernd", State: "friend", Account: 2}, Friend{Name: "Carla", State: "asked", Account: 3}
		anna := func(seen Seen) News {
			ctx, cancel := context.WithTimeout(context.Background(), 25*time.Second)
			defer cancel()
			return look(ctx, l, 1, "Anna", InGame, seen, bernd, carla)
		}
		if l.Send(1, 2, Note{From: "Anna", To: "Bernd", Text: "x"}) {
			t.Fatal("sent to nobody")
		}
		n := anna(Seen{})
		if n.Games != nil || n.People != nil || len(*n.Friends) != 2 || (*n.Friends)[0].At != "" {
			t.Fatalf("%+v", n)
		}
		// What strangers do in the lobby is no news in a game; a friend who comes is.
		go func() {
			time.Sleep(time.Second)
			l.Say(9, "Zoe", "Hallo")
			ask(l, 3, "Carla", News{})
			time.Sleep(time.Second)
			ask(l, 2, "Bernd", News{})
		}()
		start := time.Now()
		n = anna(n.Seen)
		if time.Since(start) != 2*time.Second || (*n.Friends)[0].At != InLobby || (*n.Friends)[1].At != "" {
			t.Fatalf("after %v: %+v", time.Since(start), n)
		}
		// Only friends see a game for friends.
		l.Offer(2, Game{Host: "Bernd", Code: "ABCDEFGH", FriendsOnly: true})
		l.Offer(3, Game{Host: "Carla", FriendsOnly: true})
		n = anna(n.Seen)
		if g := (*n.Friends)[0].Game; g == nil || g.Code != "ABCDEFGH" || (*n.Friends)[1].Game != nil {
			t.Fatalf("%+v", n)
		}
		if zoe := ask(l, 9, "Zoe", News{}); len(*zoe.Games) != 0 || !slices.Equal(*zoe.People, []string{"Bernd", "Carla", "Zoe"}) {
			t.Fatalf("%+v", zoe)
		}
		if _, there := l.GameOf("Bernd"); there {
			t.Fatal("found by a stranger")
		}

		if !l.Send(2, 1, Note{From: "Bernd", To: "Anna", Text: "rude"}) || !l.Send(2, 1, Note{From: "Bernd", To: "Anna", Code: "ABCDEFGH"}) {
			t.Fatal("not sent")
		}
		if n = anna(n.Seen); len(n.Notes) != 2 || n.Friends != nil {
			t.Fatalf("%+v", n)
		}
		who, notes, ok := l.NoteTo(1, n.Notes[1].ID)
		if !ok || who != "Bernd" || len(notes) != 2 {
			t.Fatal(who, notes, ok)
		}
		if _, _, ok := l.NoteTo(2, n.Notes[1].ID); ok {
			t.Fatal("the own one")
		}
		if _, _, ok := l.NoteTo(3, n.Notes[1].ID); ok {
			t.Fatal("told to a third player")
		}
		if n = anna(n.Seen); n.any() {
			t.Fatalf("again: %+v", n)
		}
		l.Leave(2)
		if n = anna(n.Seen); (*n.Friends)[0].At != "" || (*n.Friends)[0].Game != nil {
			t.Fatalf("%+v", n)
		}
		l.Leave(1)
		if l.notes[1] != nil || l.notes[2] != nil {
			t.Fatal("notes of players who left stay")
		}
	})
}

// Through the lobby within placeFor: friends learn of the last place, not of the one between.
func TestQuickChange(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		l := New()
		for _, at := range []string{InLobby, Away} {
			ctx, cancel := context.WithTimeout(context.Background(), 100*time.Millisecond)
			seen := look(ctx, l, 1, "Anna", at, Seen{}).Seen
			look(ctx, l, 1, "Anna", at, seen)
			cancel()
		}
		ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		go look(ctx, l, 1, "Anna", InGame, look(ctx, l, 1, "Anna", InGame, Seen{}).Seen)
		time.Sleep(placeFor + 100*time.Millisecond)
		l.mu.Lock()
		defer l.mu.Unlock()
		if at := l.people[1].at; at != InGame {
			t.Fatal(at)
		}
	})
}

// Two programs of one player in different places take turns no faster than placeFor.
func TestTwoPlaces(t *testing.T) {
	synctest.Test(t, func(t *testing.T) {
		l := New()
		ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
		defer cancel()
		answers := 0
		done := make(chan struct{})
		go func() {
			defer close(done)
			for seen := (Seen{}); ctx.Err() == nil; {
				seen = look(ctx, l, 1, "Anna", Away, seen).Seen
			}
		}()
		for seen := (Seen{}); ctx.Err() == nil; answers++ {
			seen = look(ctx, l, 1, "Anna", InLobby, seen).Seen
		}
		<-done
		if answers > 12 {
			t.Fatal(answers)
		}
	})
}
