// SPDX-License-Identifier: GPL-3.0-or-later

// Package lobby is what players see of each other: open games, who is there, and the chat. All of
// it lives in memory only; after a restart the hosts' next signs of life bring the games back.
package lobby

import (
	"cmp"
	"context"
	"slices"
	"strings"
	"sync"
	"time"
)

const (
	// GameFor is how long a game stays listed without a sign of life of its host.
	GameFor = 90 * time.Second
	// hereFor is how long a player counts as present after its last request.
	hereFor   = 60 * time.Second
	chatLines = 100
	around    = 5 // lines before a reported one that go with it
)

// Game is an open game as its host describes it. The code leads into its relay room.
type Game struct {
	Host       string `json:"host"`
	Code       string `json:"code"`
	Title      string `json:"title"`
	Game       string `json:"game"`
	Build      string `json:"build"` // only the same build can join
	Players    int    `json:"players"`
	Slots      int    `json:"slots"`
	Started    bool   `json:"started"`
	Password   bool   `json:"password"`
	Running    bool   `json:"join_running"`
	Spectators bool   `json:"spectators"`
}

// Line is one chat line.
type Line struct {
	ID   int64  `json:"id"`
	Time int64  `json:"time"`
	Name string `json:"name"`
	Text string `json:"text"`

	account int64
}

// News is what changed since a client last asked. Games and people come whole or, unchanged, not at all.
type News struct {
	Rev    int64     `json:"rev"`
	Chat   int64     `json:"chat"`
	Games  *[]Game   `json:"games,omitempty"`
	People *[]string `json:"people,omitempty"`
	Lines  []Line    `json:"lines"`
}

type listed struct {
	game Game
	seen time.Time
}

type person struct {
	name string
	seen time.Time
}

// Lobby is safe for use by several goroutines.
type Lobby struct {
	Now func() time.Time // for tests

	mu     sync.Mutex
	games  map[int64]listed // by account: one each
	people map[int64]person
	lines  []Line
	rev    int64 // of games and people
	chat   int64 // of the last line
	change chan struct{}
}

// New makes an empty lobby.
func New() *Lobby {
	// Counting from the time: a client that was here before a restart does not take old for new.
	start := time.Now().UnixMilli()
	return &Lobby{Now: time.Now, games: map[int64]listed{}, people: map[int64]person{}, rev: start, chat: start,
		change: make(chan struct{})}
}

func (l *Lobby) changed() {
	close(l.change)
	l.change = make(chan struct{})
}

// Offer lists a player's game, or notes that it is still there.
func (l *Lobby) Offer(account int64, g Game) {
	l.mu.Lock()
	defer l.mu.Unlock()
	old, had := l.games[account]
	l.games[account] = listed{g, l.Now()}
	if !had || old.game != g {
		l.rev++
		l.changed()
	}
}

// Withdraw takes a player's game off the list.
func (l *Lobby) Withdraw(account int64) {
	l.mu.Lock()
	defer l.mu.Unlock()
	if _, had := l.games[account]; had {
		delete(l.games, account)
		l.rev++
		l.changed()
	}
}

// Say adds a chat line.
func (l *Lobby) Say(account int64, name, text string) {
	l.mu.Lock()
	defer l.mu.Unlock()
	l.chat++
	l.lines = append(l.lines, Line{ID: l.chat, Time: l.Now().Unix(), Name: name, Text: text, account: account})
	if len(l.lines) > chatLines {
		l.lines = slices.Clone(l.lines[len(l.lines)-chatLines:])
	}
	l.changed()
}

// Leave takes a player out at once: signed out, deleted.
func (l *Lobby) Leave(account int64) {
	l.Withdraw(account)
	l.mu.Lock()
	defer l.mu.Unlock()
	if _, here := l.people[account]; here {
		delete(l.people, account)
		l.rev++
		l.changed()
	}
}

// News waits until something is new since rev and chat, or until the context ends.
func (l *Lobby) News(ctx context.Context, account int64, name string, rev, chat int64) News {
	for {
		l.mu.Lock()
		if _, here := l.people[account]; !here {
			l.rev++
			l.changed()
		}
		l.people[account] = person{name, l.Now()}
		n, change := l.news(rev, chat), l.change
		l.mu.Unlock()
		if n.Games != nil || len(n.Lines) > 0 || ctx.Err() != nil {
			return n
		}
		select {
		case <-change:
		case <-ctx.Done():
		}
	}
}

func (l *Lobby) news(rev, chat int64) News {
	n := News{Rev: l.rev, Chat: l.chat, Lines: []Line{}}
	if rev != l.rev {
		games := make([]Game, 0, len(l.games))
		for _, g := range l.games {
			games = append(games, g.game)
		}
		slices.SortFunc(games, func(a, b Game) int { return cmp.Compare(a.Host, b.Host) })
		people := make([]string, 0, len(l.people))
		for _, p := range l.people {
			people = append(people, p.name)
		}
		slices.SortFunc(people, func(a, b string) int { return cmp.Compare(strings.ToLower(a), strings.ToLower(b)) })
		n.Games, n.People = &games, &people
	}
	for _, line := range l.lines {
		if line.ID > chat || chat > l.chat {
			n.Lines = append(n.Lines, line)
		}
	}
	return n
}

// Sweep drops games and players without a sign of life, and all of banned accounts.
func (l *Lobby) Sweep(banned map[int64]bool) {
	l.mu.Lock()
	defer l.mu.Unlock()
	now, before := l.Now(), len(l.games)+len(l.people)
	for id, g := range l.games {
		if banned[id] || now.Sub(g.seen) >= GameFor {
			delete(l.games, id)
		}
	}
	for id, p := range l.people {
		if banned[id] || now.Sub(p.seen) >= hereFor {
			delete(l.people, id)
		}
	}
	l.lines = slices.DeleteFunc(l.lines, func(line Line) bool { return banned[line.account] })
	if len(l.games)+len(l.people) != before {
		l.rev++
		l.changed()
	}
}

// Counts are the players and games there are now.
func (l *Lobby) Counts() (people, games int) {
	l.mu.Lock()
	defer l.mu.Unlock()
	return len(l.people), len(l.games)
}

// Reported returns who wrote a line, and it with the lines before it.
func (l *Lobby) Reported(id int64) (string, []Line, bool) {
	l.mu.Lock()
	defer l.mu.Unlock()
	i := slices.IndexFunc(l.lines, func(line Line) bool { return line.ID == id })
	if i < 0 {
		return "", nil, false
	}
	return l.lines[i].Name, slices.Clone(l.lines[max(0, i-around) : i+1]), true
}

// GameOf finds the game a player hosts.
func (l *Lobby) GameOf(host string) (Game, bool) {
	l.mu.Lock()
	defer l.mu.Unlock()
	for _, g := range l.games {
		if strings.EqualFold(g.game.Host, host) {
			return g.game, true
		}
	}
	return Game{}, false
}
