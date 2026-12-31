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
| `GET lobby?rev=R&chat=C&note=N&friends=F&at=A` | | news, see below |
| `PUT game` | `code`, `title`, `game`, `build`, `players`, `slots`, `started`, `password`, `join_running`, `spectators`, `mods`, `friends_only` | 204; again at least every 60 s, or the game leaves the list after 90 s |
| `DELETE game` | | 204 |
| `POST chat` | `text`, up to 200 characters | 204 |
| `POST friends` | `name`, `action`: `add` (ask, or accept), `remove` (end, take back, decline or unblock), `block` | 204. Says nothing about having been declined or blocked |
| `POST notes` | `to` (a friend), and `text`, up to 200 characters, or `code` and `build` of a game to invite to | 204; only while the friend is there |
| `POST reports` | `line` (of the chat), `note` (that came) or `host` (of a game), `reason` | 204 |

**News.** The first request has none of the numbers, each further one the `rev`, `chat`, `note` and
`friends_rev` (as `friends`) of the last answer. `at` is where the player is, for its friends: `lobby` (or nothing),
`game`, or `away` (elsewhere in the program). Only `lobby` gets games, people and chat.
The service answers at once if there is something new, otherwise when there is, at the latest after 25 s.
`games`, `people` and `friends` come whole, or are missing when nothing changed; `lines` are the new chat lines,
`notes` the new messages and invitations between friends, the own ones too.

```json
{"rev": 7, "chat": 12, "games": [{"host": "Anna", "code": "ABCD1234", "...": "..."}], "people": ["Anna", "Bernd"],
 "lines": [{"id": 12, "time": 1798700000, "name": "Bernd", "text": "Hello"}], "note": 3, "friends_rev": "9ae1",
 "friends": [{"name": "Bernd", "state": "friend", "at": "game", "game": {"host": "Bernd", "...": "..."}},
             {"name": "Carla", "state": "asks", "at": ""}],
 "notes": [{"id": 3, "time": 1798700000, "from": "Bernd", "to": "Anna", "text": "", "code": "ABCD1234", "build": "..."}]}
```

`code` leads into the game's relay room. `build` is the hash of the simulation; only the same one can
join. A game with `mods` other than 0 is refused: strangers' computers would fetch them. With `friends_only` it
may have mods and is shown in the host's friends' lists only.

A friend's `state` is `friend`, `asked` (by the player), `asks` (the player) or `blocked`. Only for `friend` are
there `at` (empty: not there) and `game` (the one the friend hosts).

| Error | Meaning |
|---|---|
| `signed_out` | no valid token: sign in again |
| `wrong_password`, `unconfirmed`, `banned` (with `until`, `reason`) | sign-in |
| `name_taken`, `name_invalid`, `mail_invalid`, `password_length` | registration |
| `muted`, `mods`, `bad_request`, `not_found` | refused |
| `no_player`, `self`, `full` (200 at most), `friend_offline` | friends |
| `too_many`, `busy`, `internal` | later again |
