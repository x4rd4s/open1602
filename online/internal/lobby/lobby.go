// SPDX-License-Identifier: GPL-3.0-or-later

// Package lobby is what players see of each other: open games, who is there, and the chat. All of
// it lives in memory only; after a restart the hosts' next signs of life bring the games back.
package lobby

import (
	"cmp"
	"context"
	"encoding/json"
	"hash/fnv"
	"slices"
	"strconv"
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
	notesKept = 50
	inviteFor = 10 * time.Minute
	// Two programs of one player in different places must not wake each other all the time.
	placeFor = 2 * time.Second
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
	// Only the host's friends see it.
	FriendsOnly bool `json:"friends_only"`
}

// Where a player is, as its friends see it. Away: the program runs, elsewhere than in the lobby.
const (
	InLobby = "lobby"
	InGame  = "game"
	Away    = "away"
)

// Friend is another player as one player's list has it. At and Game are for friends only; At is
// empty when the friend is not there.
type Friend struct {
	Name    string `json:"name"`
	State   string `json:"state"`
	At      string `json:"at"`
	Game    *Game  `json:"game,omitempty"`
	Account int64  `json:"-"`
}

// Note is a message between two friends, or with a code an invitation to the game it leads into.
type Note struct {
	ID    int64  `json:"id"`
	Time  int64  `json:"time"`
	From  string `json:"from"`
	To    string `json:"to"`
	Text  string `json:"text"`
	Code  string `json:"code"`
	Build string `json:"build"`
}

// Line is one chat line.
type Line struct {
	ID   int64  `json:"id"`
	Time int64  `json:"time"`
	Name string `json:"name"`
	Text string `json:"text"`

	account int64
}

// Seen is how far a client knows the news.
type Seen struct {
	Rev     int64  `json:"rev"`
	Chat    int64  `json:"chat"`
	Note    int64  `json:"note"`
	Friends string `json:"friends_rev"` // a hash of the list
}

// News is what changed since a client last asked. Games, people and friends come whole or, unchanged,
// not at all. Games, people and lines are for clients in the lobby.
type News struct {
	Seen
	Games   *[]Game   `json:"games,omitempty"`
	People  *[]string `json:"people,omitempty"`
	Lines   []Line    `json:"lines"`
	Friends *[]Friend `json:"friends,omitempty"`
	Notes   []Note    `json:"notes"`
}

func (n News) any() bool {
	return n.Games != nil || n.Friends != nil || len(n.Lines) > 0 || len(n.Notes) > 0
}

type listed struct {
	game Game
	seen time.Time
}

type person struct {
	name  string
	at    string
	since time.Time // there
	seen  time.Time
}

// Lobby is safe for use by several goroutines.
type Lobby struct {
	Now func() time.Time // for tests

	mu     sync.Mutex
	games  map[int64]listed // by account: one each
	people map[int64]person
	notes  map[int64][]Note // by account, of those who are there
	lines  []Line
	rev    int64 // of games and people
	chat   int64 // of the last line
	note   int64 // the last one
	change chan struct{}
}

// New makes an empty lobby.
func New() *Lobby {
	// Counting from the time: a client that was here before a restart does not take old for new.
	start := time.Now().UnixMilli()
	return &Lobby{Now: time.Now, games: map[int64]listed{}, people: map[int64]person{},
		notes: map[int64][]Note{}, rev: start, chat: start, note: start, change: make(chan struct{})}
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
		delete(l.notes, account)
		l.rev++
		l.changed()
	}
}

// Changed has every client's friends looked at again.
func (l *Lobby) Changed() {
	l.mu.Lock()
	defer l.mu.Unlock()
	l.changed()
}

// Send passes a note on to a friend; false if the friend is not there. The sender gets it as well.
func (l *Lobby) Send(from, to int64, n Note) bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	if _, here := l.people[to]; !here {
		return false
	}
	l.note++
	n.ID, n.Time = l.note, l.Now().Unix()
	for _, id := range []int64{from, to} {
		if _, here := l.people[id]; here {
			notes := append(l.notes[id], n)
			l.notes[id] = slices.Clone(notes[max(0, len(notes)-notesKept):])
		}
	}
	l.changed()
	return true
}

// News waits until something is new since seen, or until the context ends. at is where the player is;
// friends reads its list.
func (l *Lobby) News(ctx context.Context, account int64, name, at string, seen Seen, friends func() ([]Friend, error)) (News, error) {
	// Later once more if the player just came from elsewhere.
	settle := time.NewTimer(l.arrive(account, name, at))
	defer settle.Stop()
	for {
		l.mu.Lock()
		if p, here := l.people[account]; here { // or signed out meanwhile
			p.seen = l.Now()
			l.people[account] = p
		}
		change := l.change
		l.mu.Unlock()
		list, err := friends() // after change: what comes now is not missed
		if err != nil {
			return News{}, err
		}
		n := l.news(account, at, seen, list)
		if n.any() || ctx.Err() != nil {
			return n, nil
		}
		select {
		case <-change:
		case <-settle.C:
			if l.here(account) { // or signed out meanwhile
				settle.Reset(l.arrive(account, name, at))
			}
		case <-ctx.Done():
		}
	}
}

func (l *Lobby) here(account int64) bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	_, here := l.people[account]
	return here
}

// arrive notes where a player is and returns when to do it again.
func (l *Lobby) arrive(account int64, name, at string) time.Duration {
	l.mu.Lock()
	defer l.mu.Unlock()
	now := l.Now()
	old, here := l.people[account]
	if here && old.at == at {
		return time.Hour // longer than any request waits
	}
	if stays := placeFor - now.Sub(old.since); here && stays > 0 {
		return stays
	}
	l.people[account] = person{name, at, now, now}
	if at == InLobby || old.at == InLobby {
		l.rev++
	}
	l.changed()
	return time.Hour
}

func (l *Lobby) news(account int64, at string, seen Seen, friends []Friend) News {
	l.mu.Lock()
	defer l.mu.Unlock()
	for i := range friends {
		f := &friends[i]
		if f.State != "friend" {
			continue
		}
		f.At = l.people[f.Account].at
		if g, ok := l.games[f.Account]; ok {
			f.Game = &g.game
		}
	}
	h := fnv.New64a()
	_ = json.NewEncoder(h).Encode(friends) // neither can fail
	n := News{Seen: Seen{seen.Rev, seen.Chat, l.note, strconv.FormatUint(h.Sum64(), 16)}, Lines: []Line{}, Notes: []Note{}}
	if n.Seen.Friends != seen.Friends {
		n.Friends = &friends
	}
	for _, note := range l.notes[account] {
		if note.ID > seen.Note || seen.Note > l.note {
			n.Notes = append(n.Notes, note)
		}
	}
	if at == InLobby {
		l.lobbyNews(&n, seen.Rev, seen.Chat)
	}
	return n
}

func (l *Lobby) lobbyNews(n *News, rev, chat int64) {
	n.Rev, n.Chat = l.rev, l.chat
	if rev != l.rev {
		games := make([]Game, 0, len(l.games))
		for _, g := range l.games {
			if !g.game.FriendsOnly {
				games = append(games, g.game)
			}
		}
		slices.SortFunc(games, func(a, b Game) int { return cmp.Compare(a.Host, b.Host) })
		people := make([]string, 0, len(l.people))
		for _, p := range l.people {
			if p.at == InLobby {
				people = append(people, p.name)
			}
		}
		slices.SortFunc(people, func(a, b string) int { return cmp.Compare(strings.ToLower(a), strings.ToLower(b)) })
		n.Games, n.People = &games, &people
	}
	for _, line := range l.lines {
		if line.ID > chat || chat > l.chat {
			n.Lines = append(n.Lines, line)
		}
	}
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
			delete(l.notes, id)
		}
	}
	for id, notes := range l.notes {
		l.notes[id] = slices.DeleteFunc(notes, func(n Note) bool {
			return n.Code != "" && now.Sub(time.Unix(n.Time, 0)) >= inviteFor
		})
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

// NoteTo returns a note an account got, with those between the same two before it.
func (l *Lobby) NoteTo(account, id int64) (string, []Note, bool) {
	l.mu.Lock()
	defer l.mu.Unlock()
	notes := l.notes[account]
	i := slices.IndexFunc(notes, func(n Note) bool { return n.ID == id })
	if i < 0 {
		return "", nil, false
	}
	from, me := notes[i].From, notes[i].To
	if l.people[account].name != me {
		return "", nil, false // the player's own
	}
	var out []Note
	for _, n := range notes[:i+1] {
		if n.From == from || n.To == from {
			out = append(out, n)
		}
	}
	return from, out[max(0, len(out)-around-1):], true
}

// GameOf finds the game a player hosts for everyone.
func (l *Lobby) GameOf(host string) (Game, bool) {
	l.mu.Lock()
	defer l.mu.Unlock()
	for _, g := range l.games {
		if !g.game.FriendsOnly && strings.EqualFold(g.game.Host, host) {
			return g.game, true
		}
	}
	return Game{}, false
}
