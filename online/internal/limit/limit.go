// SPDX-License-Identifier: GPL-3.0-or-later

// Package limit says how often something may happen per key (an address, an account).
package limit

import (
	"net/netip"
	"sync"
	"time"
)

// Limiter lets each key do something Burst times at once and then once every Every. In memory only:
// nothing about an address is ever written down.
type Limiter struct {
	Burst int
	Every time.Duration
	Now   func() time.Time // for tests; time.Now if nil

	mu    sync.Mutex
	full  map[string]time.Time // when the key has all its attempts back
	swept time.Time
}

// New makes a limiter.
func New(burst int, every time.Duration) *Limiter { return &Limiter{Burst: burst, Every: every} }

// Allow takes one attempt of the key, if it has one left.
func (l *Limiter) Allow(key string) bool {
	now := time.Now()
	if l.Now != nil {
		now = l.Now()
	}
	l.mu.Lock()
	defer l.mu.Unlock()
	whole := time.Duration(l.Burst) * l.Every
	if l.full == nil {
		l.full = map[string]time.Time{}
	}
	if now.Sub(l.swept) > whole {
		l.swept = now
		for k, t := range l.full {
			if !t.After(now) {
				delete(l.full, k)
			}
		}
	}
	full := l.full[key]
	if full.Before(now) {
		full = now
	}
	full = full.Add(l.Every)
	if full.Sub(now) > whole {
		return false
	}
	l.full[key] = full
	return true
}

// AddressKey is the key of a client: an IPv4 address, or the /64 of an IPv6 address, as one
// household has that many.
func AddressKey(a netip.Addr) string {
	a = a.Unmap()
	if a.Is6() {
		if p, err := a.WithZone("").Prefix(64); err == nil {
			return p.String()
		}
	}
	return a.String()
}
