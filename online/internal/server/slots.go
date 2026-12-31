// SPDX-License-Identifier: GPL-3.0-or-later

package server

import "sync"

// slots counts the requests of an account that wait at the same time.
type slots struct {
	max  int
	mu   sync.Mutex
	used map[int64]int
}

func (s *slots) take(id int64) bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.used[id] >= s.max {
		return false
	}
	s.used[id]++
	return true
}

func (s *slots) give(id int64) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.used[id]--; s.used[id] == 0 {
		delete(s.used, id)
	}
}
