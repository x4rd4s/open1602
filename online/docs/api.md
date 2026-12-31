# Interface of the game

JSON over HTTPS below `/api/v1`. Signed-in requests carry `Authorization: Bearer TOKEN`. An answer
without content is `204`; an error has a 4xx or 5xx status and `{"error": "code"}`.

| Request | Body | Answer |
|---|---|---|
| `GET status` | | `{"players", "games"}`; no account needed |
| `POST register` | `name`, `mail`, `password`, `lang` (`de`, `en`) | 204; a mail with the link that confirms follows. Says nothing about whether the address has an account |
| `POST forgot` | `mail`, `lang` | 204, likewise |
| `POST session` | `name` (or mail address), `password` | `{"token", "name"}` |
| `DELETE session` | | 204: signed out |
| `GET me` | | `{"name", "muted_until"}` |
| `GET lobby?rev=R&chat=C` | | news, see below |
| `PUT game` | `code`, `title`, `game`, `build`, `players`, `slots`, `started`, `password`, `join_running`, `spectators`, `mods` | 204; again at least every 60 s, or the game leaves the list after 90 s |
| `DELETE game` | | 204 |
| `POST chat` | `text`, up to 200 characters | 204 |
| `POST reports` | `line` (of the chat) or `host` (of a game), `reason` | 204 |

**News.** The first request has `rev=0&chat=0`, each further one the `rev` and `chat` of the last answer.
The service answers at once if there is something new, otherwise when there is, at the latest after 25 s.
`games` and `people` come whole, or are missing when nothing changed; `lines` are the new chat lines.

```json
{"rev": 7, "chat": 12, "games": [{"host": "Anna", "code": "ABCD1234", "...": "..."}], "people": ["Anna", "Bernd"],
 "lines": [{"id": 12, "time": 1798700000, "name": "Bernd", "text": "Hello"}]}
```

`code` leads into the game's relay room. `build` is the hash of the simulation; only the same one can
join. A game with `mods` other than 0 is refused: strangers' computers would fetch them.

| Error | Meaning |
|---|---|
| `signed_out` | no valid token: sign in again |
| `wrong_password`, `unconfirmed`, `banned` (with `until`, `reason`) | sign-in |
| `name_taken`, `name_invalid`, `mail_invalid`, `password_length` | registration |
| `muted`, `mods`, `bad_request`, `not_found` | refused |
| `too_many`, `busy`, `internal` | later again |
