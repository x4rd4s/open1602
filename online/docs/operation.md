# Running the service

A small server with a public address is enough (1 GB of memory for relay and service). In front of the
service stands a web server that speaks HTTPS; here [Caddy](https://caddyserver.com), which fetches and
renews the certificates itself.

## Setting it up

1. `CGO_ENABLED=0 go build -trimpath -o open1602-online .`, copy it to `/usr/local/bin/`.
2. `useradd --system --home-dir /var/lib/open1602-online --shell /usr/sbin/nologin open1602-online`.
   The relay runs under another user and has no access to this one's files.
3. `/etc/open1602-online.json`, owner root, group `open1602-online`, mode 0640. It holds the mail
   password and never belongs in a repository:

   ```json
   {
     "base_url": "https://play.example.org",
     "database": "/var/lib/open1602-online/online.db",
     "operator": {"name": "First Last", "mail": "contact@example.org"},
     "mail": {"server": "smtp.example.org:465", "user": "no-reply@example.org", "password": "...", "from": "no-reply@example.org"}
   }
   ```

   `operator` is shown in the legal notice and the privacy notice. Read both pages before you open the
   service; they describe what this program does, not what else you run.
4. `/etc/systemd/system/open1602-online.service`:

   ```ini
   [Unit]
   After=network-online.target
   Wants=network-online.target

   [Service]
   User=open1602-online
   StateDirectory=open1602-online
   StateDirectoryMode=0700
   ExecStart=/usr/local/bin/open1602-online -config /etc/open1602-online.json serve
   Restart=always
   MemoryMax=400M
   NoNewPrivileges=yes
   ProtectSystem=strict
   ProtectHome=yes
   PrivateTmp=yes
   PrivateDevices=yes
   ProtectKernelTunables=yes
   ProtectKernelModules=yes
   ProtectControlGroups=yes
   RestrictAddressFamilies=AF_INET AF_INET6
   SystemCallFilter=@system-service
   CapabilityBoundingSet=

   [Install]
   WantedBy=multi-user.target
   ```
5. `/etc/caddy/Caddyfile`. Without a `log` line Caddy keeps no access log, as the privacy notice says:

   ```
   play.example.org {
       reverse_proxy 127.0.0.1:16080
   }
   ```
6. Firewall: TCP 80 and 443, UDP 16022 for the relay, SSH with keys only. Automatic security updates on.

## Every day

Run as the service's user: `sudo -u open1602-online open1602-online -config /etc/open1602-online.json ...`

| Command | Does |
|---|---|
| `reports` | shows the open reports; the operator gets a mail when one comes in |
| `done 12` | marks report 12 as dealt with |
| `mute NAME 24` | no chat, messages or invitations for 24 hours; 0 lifts it |
| `ban NAME 720 reason` | locked out for 720 hours, the player reads the reason; 0 lifts it |
| `delete NAME` | deletes an account |
| `backup FILE` | writes a consistent copy while the service runs |

**Backups:** once a day `backup`, encrypt the copy (`age -r ...`), move it to a second place, delete the
local one. The database holds mail addresses and password hashes, so an unencrypted copy must not leave
the server. Try the way back now and then: stop the service, put the decrypted file in place, start it.

## If something goes wrong

1. `systemctl stop open1602-online` and, if games are concerned, the relay. Playing alone and on the local
   network goes on without them.
2. After a break-in: new mail password, restore onto a fresh server, `sqlite3 online.db "DELETE FROM sessions"`
   so that everyone signs in anew.
3. Personal data concerned: tell the data protection authority within 72 hours, and the players.
