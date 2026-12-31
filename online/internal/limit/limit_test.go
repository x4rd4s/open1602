// SPDX-License-Identifier: GPL-3.0-or-later

package limit

import (
	"net/netip"
	"testing"
	"time"
)

func TestLimiter(t *testing.T) {
	now := time.Unix(1000, 0)
	l := New(3, time.Minute)
	l.Now = func() time.Time { return now }
	for range 3 {
		if !l.Allow("a") {
			t.Fatal("refused within the burst")
		}
	}
	if l.Allow("a") {
		t.Fatal("allowed beyond the burst")
	}
	if !l.Allow("b") {
		t.Fatal("another key is held up")
	}
	now = now.Add(time.Minute)
	if !l.Allow("a") || l.Allow("a") {
		t.Fatal("one attempt comes back per minute")
	}
	now = now.Add(time.Hour)
	l.Allow("c")
	if len(l.full) != 1 {
		t.Fatalf("%d keys kept", len(l.full))
	}
}

func TestAddressKey(t *testing.T) {
	for a, want := range map[string]string{
		"192.0.2.7":         "192.0.2.7",
		"::ffff:192.0.2.7":  "192.0.2.7",
		"2001:db8:1:2:3::4": "2001:db8:1:2::/64",
	} {
		if got := AddressKey(netip.MustParseAddr(a)); got != want {
			t.Errorf("%s: %s", a, got)
		}
	}
}
