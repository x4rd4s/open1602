// SPDX-License-Identifier: GPL-3.0-or-later

package mail

import (
	"encoding/base64"
	"io"
	"net/mail"
	"strings"
	"testing"
	"time"
)

func TestParseAddress(t *testing.T) {
	for typed, want := range map[string]string{
		" Anna@Example.org ":             "anna@example.org",
		"Anna <anna@example.org>":        "",
		"anna@example.org\r\nBcc: x@y.z": "",
		"anna@localhost":                 "",
		"anna":                           "",
		"a@b.c, d@e.f":                   "",
	} {
		if got, ok := ParseAddress(typed); ok != (want != "") || ok && got != want {
			t.Errorf("%q: %q %v", typed, got, ok)
		}
	}
}

func TestEncode(t *testing.T) {
	text := strings.Repeat("Schöne Grüße\n", 20)
	b, err := encode("no-reply@example.org", Message{To: "a@example.org", Subject: "Bestätigen", Text: text}, time.Unix(0, 0))
	if err != nil {
		t.Fatal(err)
	}
	m, err := mail.ReadMessage(strings.NewReader(string(b)))
	if err != nil {
		t.Fatal(err)
	}
	body, _ := io.ReadAll(base64.NewDecoder(base64.StdEncoding, m.Body))
	if string(body) != text {
		t.Errorf("text came out as %q", body)
	}
	if _, err := encode("x@example.org", Message{To: "a@example.org", Subject: "a\r\nBcc: b@example.org"}, time.Now()); err == nil {
		t.Error("a line break in the subject got through")
	}
}
