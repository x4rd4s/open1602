# Online service

Accounts, friends, the lobby (open games, who is there, chat) and the website of Open1602: one program in Go
with one SQLite file. It never sees a game. Those run over the relay
([annokit-relay](https://github.com/x4rd4s/annokit/blob/main/docs/relay.md)), a separate program.
Games on the local network, alone or with an invite code need no account.

```sh
cd online
go test ./...
echo '{}' > online.json && go run . serve     # http://127.0.0.1:16080, mails go to the log
```

| | |
|---|---|
| [docs/api.md](docs/api.md) | what the game asks and gets |
| [docs/operation.md](docs/operation.md) | running it on a server, reports, bans, backups |
| [docs/threat-model.md](docs/threat-model.md) | what could be attacked and what stands against it |

| Package | Holds |
|---|---|
| `internal/store` | the database: accounts, sessions, friends, bans, reports |
| `internal/lobby` | games, people, chat and messages between friends, in memory |
| `internal/server` | HTTP: `api.go` for the game, `web.go` and `site/` for the website |
| `internal/mail`, `internal/limit` | mails; how often something may happen |

A language is a folder in `internal/server/site` and an entry in `languages` (`web.go`).
