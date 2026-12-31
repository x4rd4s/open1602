// SPDX-License-Identifier: GPL-3.0-or-later

package store

import (
	"context"
	"crypto/rand"
	"crypto/subtle"
	"encoding/base64"
	"errors"
	"fmt"
	"strings"
	"time"
	"unicode/utf8"

	"golang.org/x/crypto/argon2"
)

// OWASP's first choice for Argon2id. A stored hash names its own, so that these can grow.
const (
	argonMemory = 19 * 1024 // KiB
	argonTime   = 2
	argonLanes  = 1
	argonKey    = 32

	minPassword = 10  // characters
	maxPassword = 256 // bytes

	hashWait = 5 * time.Second
)

// noHash belongs to no password; checking it takes as long as any other.
var noHash = encodeHash(make([]byte, 16), make([]byte, argonKey))

func encodeHash(salt, key []byte) string {
	e := base64.RawStdEncoding
	return fmt.Sprintf("argon2id$%d$%d$%d$%s$%s", argonMemory, argonTime, argonLanes, e.EncodeToString(salt), e.EncodeToString(key))
}

// slot waits for one of the few hashes that may run at a time, as each takes 19 MiB.
func (s *Store) slot(ctx context.Context) (func(), error) {
	ctx, cancel := context.WithTimeout(ctx, hashWait)
	defer cancel()
	select {
	case s.hashes <- struct{}{}:
		return func() { <-s.hashes }, nil
	case <-ctx.Done():
		return nil, ErrBusy
	}
}

func (s *Store) hash(ctx context.Context, password string) (string, error) {
	if utf8.RuneCountInString(password) < minPassword || len(password) > maxPassword {
		return "", ErrPassword
	}
	done, err := s.slot(ctx)
	if err != nil {
		return "", err
	}
	defer done()
	salt := make([]byte, 16)
	_, _ = rand.Read(salt) // never fails
	return encodeHash(salt, argon2.IDKey([]byte(password), salt, argonTime, argonMemory, argonLanes, argonKey)), nil
}

func (s *Store) verify(ctx context.Context, password, hash string) (bool, error) {
	if len(password) > maxPassword {
		return false, nil
	}
	var memory, passes uint32
	var lanes uint8
	fields := strings.Split(hash, "$")
	if len(fields) != 6 || fields[0] != "argon2id" {
		return false, errors.New("store: a password hash that is none")
	}
	if _, err := fmt.Sscan(fields[1]+" "+fields[2]+" "+fields[3], &memory, &passes, &lanes); err != nil {
		return false, fmt.Errorf("store: a password hash that is none: %w", err)
	}
	salt, err := base64.RawStdEncoding.DecodeString(fields[4])
	if err != nil {
		return false, err
	}
	key, err := base64.RawStdEncoding.DecodeString(fields[5])
	if err != nil {
		return false, err
	}
	done, err := s.slot(ctx)
	if err != nil {
		return false, err
	}
	defer done()
	got := argon2.IDKey([]byte(password), salt, passes, memory, lanes, uint32(len(key)))
	return subtle.ConstantTimeCompare(got, key) == 1, nil
}
