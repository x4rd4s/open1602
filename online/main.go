// SPDX-License-Identifier: GPL-3.0-or-later

// open1602-online is the online service of Open1602: accounts, the lobby and the website.
package main

import (
	"context"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"log/slog"
	"net/http"
	"net/netip"
	"os"
	"os/signal"
	"strconv"
	"strings"
	"syscall"
	"time"

	"github.com/x4rd4s/open1602/online/internal/mail"
	"github.com/x4rd4s/open1602/online/internal/server"
	"github.com/x4rd4s/open1602/online/internal/store"
)

const usage = `open1602-online [-config FILE] COMMAND

  serve                        run the service
  reports [all]                show the open reports, or all of them
  done ID                      mark a report as dealt with
  mute NAME HOURS              keep a player from writing; 0 lifts it
  ban NAME HOURS [REASON]      lock a player out; 0 lifts it
  delete NAME                  delete an account
  backup FILE                  write a copy of the database while the service runs
`

// config is the file, in JSON; docs/operation.md explains it.
type config struct {
	Listen   string          `json:"listen"`
	BaseURL  string          `json:"base_url"`
	Database string          `json:"database"`
	Proxy    string          `json:"proxy"` // addresses whose X-Forwarded-For counts
	Operator server.Operator `json:"operator"`
	Mail     struct{ Server, User, Password, From string }
}

func main() {
	path := flag.String("config", "online.json", "the configuration file")
	flag.Usage = func() { fmt.Fprint(os.Stderr, usage) }
	flag.Parse()
	if flag.NArg() == 0 {
		flag.Usage()
		os.Exit(2)
	}
	if err := run(*path, flag.Args()); err != nil {
		fmt.Fprintln(os.Stderr, "open1602-online:", err)
		os.Exit(1)
	}
}

func load(path string) (config, error) {
	c := config{Listen: "127.0.0.1:16080", BaseURL: "http://127.0.0.1:16080", Database: "online.db", Proxy: "127.0.0.0/8"}
	b, err := os.ReadFile(path)
	if err != nil {
		return c, err
	}
	if err := json.Unmarshal(b, &c); err != nil {
		return c, fmt.Errorf("%s: %w", path, err)
	}
	c.BaseURL = strings.TrimSuffix(c.BaseURL, "/")
	public := !strings.HasPrefix(c.BaseURL, "http://127.0.0.1")
	if public && (!strings.HasPrefix(c.BaseURL, "https://") || c.Operator.Name == "" || c.Operator.Mail == "" ||
		c.Mail.Server == "" || c.Mail.From == "") {
		return c, errors.New("a public service needs an https base_url, operator (name, mail) and mail (server, from)")
	}
	return c, nil
}

func run(path string, args []string) error {
	c, err := load(path)
	if err != nil {
		return err
	}
	s, err := store.Open(c.Database)
	if err != nil {
		return err
	}
	defer s.Close()
	switch {
	case args[0] == "serve" && len(args) == 1:
		return serve(c, s)
	case args[0] == "reports" && len(args) <= 2:
		reports, err := s.Reports(len(args) == 2 && args[1] == "all")
		for _, r := range reports {
			fmt.Printf("#%d  %s  %s reports %s (%s): %s\n%s\n\n", r.ID, r.Created.UTC().Format(time.DateTime), r.Reporter,
				r.About, r.Kind, r.Reason, strings.TrimSpace(r.Content))
		}
		return err
	case args[0] == "done" && len(args) == 2:
		id, err := strconv.ParseInt(args[1], 10, 64)
		if err != nil {
			return err
		}
		return s.CloseReport(id)
	case (args[0] == "mute" || args[0] == "ban") && len(args) >= 3:
		hours, err := strconv.ParseUint(args[2], 10, 20)
		if err != nil {
			return err
		}
		until := time.Now().Add(time.Duration(hours) * time.Hour)
		if args[0] == "mute" {
			return s.Mute(args[1], until)
		}
		return s.Ban(args[1], until, strings.Join(args[3:], " "))
	case args[0] == "delete" && len(args) == 2:
		return s.DeleteNamed(args[1])
	case args[0] == "backup" && len(args) == 2:
		return s.Backup(args[1])
	}
	flag.Usage()
	return errors.New("no such command")
}

func serve(c config, s *store.Store) error {
	proxy, err := netip.ParsePrefix(c.Proxy)
	if err != nil {
		return fmt.Errorf("proxy: %w", err)
	}
	var sender mail.Sender = mail.SMTP{Server: c.Mail.Server, User: c.Mail.User, Password: c.Mail.Password, From: c.Mail.From}
	if c.Mail.Server == "" {
		slog.Warn("no mail server: mails go to the log (development only)")
		sender = mail.Log{}
	}
	app, err := server.New(server.Config{BaseURL: c.BaseURL, Proxy: proxy, Operator: c.Operator}, s, sender)
	if err != nil {
		return err
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	go app.Run(ctx)
	web := &http.Server{Addr: c.Listen, Handler: app.Handler(), ReadHeaderTimeout: 5 * time.Second,
		ReadTimeout: 10 * time.Second, WriteTimeout: 40 * time.Second, IdleTimeout: 90 * time.Second, MaxHeaderBytes: 16 << 10}
	go func() {
		<-ctx.Done()
		_ = web.Close() // clients that wait for news ask again
	}()
	slog.Info("listening", "address", c.Listen, "website", c.BaseURL)
	if err := web.ListenAndServe(); !errors.Is(err, http.ErrServerClosed) {
		return err
	}
	return nil
}
