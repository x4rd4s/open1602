# Threat model: accounts, lobby and website

Written before the code; every pull request that adds a way in updates it.

## What is worth protecting

| Asset | Where |
|---|---|
| Passwords, mail addresses | database file |
| Session tokens | the player's computer; the database holds only their hashes |
| Names (who said what, who hosts) | database, lobby in memory |
| Who is whose friend, who blocked whom | database |
| When someone is there and in a game | memory only |
| The service itself being there | the server |
| The players' computers | they read what the service sends |

Not stored: IP addresses (only in memory, for limits), chat and messages between friends (only in memory,
except lines a player reported), games themselves. The relay is a separate program under a separate user and knows no accounts.

## Trust boundaries

1. Internet to the reverse proxy (HTTPS), proxy to this service (loopback only).
2. This service to the mail server.
3. Service to game: the game treats every answer as hostile input (sizes, types, characters).
4. Operator to the service: only on the server itself, over SSH. There is no administration over HTTP.

## Threats and answers

| Threat | Answer |
|---|---|
| Stolen database | Argon2id with a salt per password; tokens (sessions, mails) stored as SHA-256 of 256 random bits |
| Guessing passwords | limits per address and per account and address; at least 10 characters; no lockout of the owner by strangers |
| Finding out who has an account | the same answer and the same work for known and unknown mail addresses in registration, sign-in and "forgot password"; a registration with a known address holds its name like any other |
| Account under someone else's address | nothing exists until the link in the mail is confirmed with a button (mail scanners follow links, they do not press buttons) |
| Stolen session | revocable, listed nowhere else, ends after 90 days without use (website: 1 day); a new password ends all others |
| Memory exhaustion through password hashing | a fixed number of hashes at a time; the others wait briefly, then get "busy" |
| Mail bombing through this service | limits per receiving address and per sending IP address |
| Cross-site requests and scripts | cookies `HttpOnly`, `Secure`, `SameSite=Strict`; state changes check the origin; texts of users are escaped by `html/template`; strict Content-Security-Policy without scripts |
| SQL injection | only prepared statements with parameters |
| Header injection in mails | recipient and subject without line breaks; the recipient is parsed before use |
| Impersonation by similar names | names of letters, digits, `-`, `_`; compared without case; names of the operator reserved |
| Spam and abuse in chat | sign-in needed, limits per account, length limit, no control characters, reports, mutes, bans |
| Evading a ban with a new account | the hash of a banned address is kept for as long as the ban |
| Fake games in the list | sign-in needed, one game per account, disappears 90 s after its host's last sign of life; the code only leads into a relay room, where the game checks everything itself |
| Harmful mods for strangers | games with mods are not listed; they are for the host's friends and people with an invite code |
| Watching someone who does not want it | only friends see when a player is there, and what is hosted for friends; a friendship needs the consent of both and ends for both at once |
| Finding out about a refusal | declined, blocked and waiting requests look the same to who asked |
| Harassment through requests, messages, invitations | messages and invitations between friends only; limits per account; blocking keeps requests away; messages can be reported |
| Invitation to a harmful place | it holds a relay code and nothing else, checked by the service and the game; the player joins with a click, never by itself |
| Slow or huge requests | limits for header, body, time and open connections per account |
| A forged client address in `X-Forwarded-For` | read only from the configured proxy, and only its last entry |
| Known holes in dependencies | `govulncheck` in CI; two direct dependencies |
| Data loss | `backup` command writes a consistent copy; encryption and a second place are part of the operation guide |

## Accepted for now

- The operator can read the public lobby chat. The privacy notice says so.
- Messages between friends are not end-to-end encrypted: whoever runs the server could read them in passing.
  They are never written down unless their receiver reports them. The privacy notice says so.
- A changed game program can lie about the game it lists. It can annoy, not break in.
- No second factor for players yet. Operators need none, as they act over SSH.
- A denial of service beyond the limits is left to the provider's protection. Local network and single
  player games never need this service.
