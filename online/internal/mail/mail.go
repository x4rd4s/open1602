// SPDX-License-Identifier: GPL-3.0-or-later

// Package mail sends the few mails of the service.
package mail

import (
	"bytes"
	"crypto/rand"
	"crypto/tls"
	"encoding/base64"
	"errors"
	"fmt"
	"log/slog"
	"mime"
	"net"
	"net/mail"
	"net/smtp"
	"strings"
	"time"
)

// Message is one mail in plain text.
type Message struct{ To, Subject, Text, ReplyTo string }

// Sender sends a mail; it may take as long as the mail server does.
type Sender interface{ Send(Message) error }

// SMTP sends over a mail server, always encrypted (port 465 at once, others with STARTTLS).
type SMTP struct {
	Server, User, Password string // Server as host:port
	From                   string // an address
}

const timeout = 30 * time.Second

// Send implements Sender.
func (s SMTP) Send(m Message) error {
	host, port, err := net.SplitHostPort(s.Server)
	if err != nil {
		return err
	}
	data, err := encode(s.From, m, time.Now())
	if err != nil {
		return err
	}
	conf := &tls.Config{ServerName: host, MinVersion: tls.VersionTLS12}
	conn, err := net.DialTimeout("tcp", s.Server, timeout)
	if err != nil {
		return err
	}
	defer conn.Close()
	if err := conn.SetDeadline(time.Now().Add(timeout)); err != nil {
		return err
	}
	if port == "465" {
		conn = tls.Client(conn, conf)
	}
	c, err := smtp.NewClient(conn, host)
	if err != nil {
		return err
	}
	defer c.Close()
	if port != "465" {
		if err := c.StartTLS(conf); err != nil {
			return err
		}
	}
	if s.User != "" {
		if err := c.Auth(smtp.PlainAuth("", s.User, s.Password, host)); err != nil {
			return err
		}
	}
	if err := errors.Join(c.Mail(s.From), c.Rcpt(m.To)); err != nil {
		return err
	}
	w, err := c.Data()
	if err != nil {
		return err
	}
	if _, err := w.Write(data); err != nil {
		return err
	}
	if err := w.Close(); err != nil {
		return err
	}
	return c.Quit()
}

// Log writes mails to the log instead: for development only, as they hold secret links.
type Log struct{}

// Send implements Sender.
func (Log) Send(m Message) error {
	slog.Info("mail (not sent)", "to", m.To, "subject", m.Subject, "text", m.Text)
	return nil
}

// ParseAddress takes a bare address someone typed, in lower case.
func ParseAddress(typed string) (string, bool) {
	typed = strings.ToLower(strings.TrimSpace(typed))
	a, err := mail.ParseAddress(typed)
	if err != nil || a.Address != typed || len(typed) > 254 || strings.ContainsAny(typed, "\r\n\"") {
		return "", false
	}
	_, domain, _ := strings.Cut(typed, "@")
	return typed, strings.Contains(domain, ".")
}

func encode(from string, m Message, now time.Time) ([]byte, error) {
	for _, header := range []string{from, m.To, m.Subject, m.ReplyTo} {
		if strings.ContainsAny(header, "\r\n") {
			return nil, errors.New("mail: a header with a line break")
		}
	}
	_, domain, _ := strings.Cut(from, "@")
	var b bytes.Buffer
	fmt.Fprintf(&b, "From: Open1602 <%s>\r\nTo: <%s>\r\n", from, m.To)
	if m.ReplyTo != "" {
		fmt.Fprintf(&b, "Reply-To: <%s>\r\n", m.ReplyTo)
	}
	fmt.Fprintf(&b, "Subject: %s\r\nDate: %s\r\nMessage-ID: <%s@%s>\r\n", mime.QEncoding.Encode("utf-8", m.Subject),
		now.Format(time.RFC1123Z), rand.Text(), domain)
	b.WriteString("Auto-Submitted: auto-generated\r\nMIME-Version: 1.0\r\nContent-Type: text/plain; charset=utf-8\r\n" +
		"Content-Transfer-Encoding: base64\r\n\r\n")
	text := base64.StdEncoding.EncodeToString([]byte(m.Text))
	for len(text) > 76 {
		b.WriteString(text[:76] + "\r\n")
		text = text[76:]
	}
	b.WriteString(text + "\r\n")
	return b.Bytes(), nil
}
