// SPDX-License-Identifier: GPL-3.0-or-later

package lobby

import (
	"context"
	"testing"
	"testing/synctest"
	"time"
)

func ask(l *Lobby, account int64, name string, n News) News {
	ctx, cancel := context.WithTimeout(context.Background(), 25*time.Second)
	defer cancel()
	return l.News(ctx, account, name, n.Rev, n.Chat)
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
		if n = l.News(context.Background(), 1, "Anna", 5, n.Chat+1000); n.Games == nil || len(n.Lines) != 1 {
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
