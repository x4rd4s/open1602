# Playing Open1602 online: a guide for beginners

*[Deutsche Fassung](play-online.de.md)*

One of you is the **host**: the game runs on that person's PC and the others connect to it. There are two ways (a third one, [with an invite code](#with-an-invite-code-in-testing), is in testing):

| | Option 1: port forwarding | Option 2: Tailscale |
|---|---|---|
| What is it? | The host's router lets the other players in. | A free program connects your PCs as if they were in the same house. |
| Who has to set something up? | only the host | everyone |
| Does it work on every connection? | no, the host needs a public IPv4 address of their own | almost always |

**Our advice:** if you do not know your way around your router, take option 2.

## Preparation (all players)

1. Install Anno 1602. The GOG edition ("Königsedition") and the History Edition can play together, also mixed.
2. Download the newest version of Open1602: https://github.com/x4rd4s/open1602/releases. **Everyone needs the same version.** If you already have Open1602, update it in the main menu under "Updates".
3. Unpack the download and start Open1602 once to see that it runs.
4. If the host's firewall asks whether Open1602 may use the network: **allow it**, for private and public networks.

## Option 1: port forwarding on the router

Only the host does steps 1 to 3.

**Step 1: Check whether it works on your connection**
1. Open your router's page in the browser (FRITZ!Box: `http://fritz.box`) and sign in. The password is usually printed on the device.
2. Find your IPv4 address there, four numbers with dots (FRITZ!Box: "Internet" > "Online Monitor").
3. Open a page such as `https://whatismyipaddress.com` and compare the IPv4 address.
4. If both are the same, go on. If they differ, or the router says "DS-Lite" or "CGNAT", take **option 2**.

**Step 2: Forward port 16020**

The setting is called "port forwarding", "port sharing" or "virtual server", depending on the router. Enter:
- Name: **Open1602**
- Protocol: **UDP** (not TCP)
- Port, external and internal: **16020**
- Device or target: the PC you play on

On a FRITZ!Box (names may differ slightly between versions):
1. Open "Internet" > "Permit Access" > "Port Sharing".
2. Click "Add Device for Sharing" and choose the PC you play on.
3. Choose "New Sharing" > "Port Sharing" > "Other application" and enter the values above, 16020 in every port field.
4. Enable the sharing and save it with "OK" or "Apply".

**Step 3: Pass on the address**

Send the other players the IPv4 address from step 1, but only people you trust. It can change, for example when the router restarts, so check it before every session.

Go on with "Starting the game".

## Option 2: Tailscale

**Step 1: Install it (everyone)**
1. Download Tailscale: https://tailscale.com/download, and install it.
2. On Windows, right click the Tailscale icon at the bottom right beside the clock (it may be behind the small arrow) and choose "Log in".
3. Sign in in the browser, for example with a Google account. **Everyone uses an account of their own.** If Tailscale asks what you use it for, choose "Personal use". That is free.

**Step 2: Share the PC (only the host)**
1. Open https://console.tailscale.com/admin/machines. Your PC is in the list.
2. In its row, click "…" and then "Share".
3. Open "Copy invite link". With several players, switch on "Reusable link".
4. Click "Copy share link" and send the link to the other players. Treat it like a password: whoever has it can reach your PC through Tailscale.

**Step 3: Accept the invitation (all other players)**
1. Open the link, sign in with your Tailscale account and accept the invitation.
2. Open https://console.tailscale.com/admin/machines. The host's PC is now listed there.
3. Copy its address from the "Addresses" column. It starts with **100.** and is the address you need in the game.

You set this up only once. After that, Tailscale just has to be switched on for everyone while you play. Nothing changes on the router.

## Starting the game (both options)

**The host**
1. Click "Multiplayer" in the main menu and enter a name at the top right under "Your name".
2. Click "Create game".
3. Choose "New endless game", "Scenario" or "Savegame".
4. Enter a password on the right (recommended). "UDP port" stays at **16020**.
5. Click "Open lobby" and wait until everyone is there and ready.
6. Click "Start game". The computer plays the free slots.

**The other players**
1. Click "Multiplayer" in the main menu and enter your name.
2. On the right, under "Connect directly", enter the host's address and the password. The game does not appear in the list by itself; that is normal.
3. Click "Connect".
4. Click "Ready" in the lobby.

**Stopping and playing on later:** the host saves the game and leaves last. Next time, the host chooses "Create game" > "Savegame". Savegames stay on your own computers, no server keeps them. Any other player can do the same with a savegame of their own (also with "lastgame", which Open1602 keeps for everyone). Everyone gets back the place they played before.

## If it does not work

| Message | What to do |
|---|---|
| "The host cannot be reached." | Is the lobby open and the address right? Does the host's firewall allow Open1602? Option 1: is it UDP, and the right PC? Option 2: is Tailscale switched on for both? |
| "The host has another version of Open1602 …" | Everyone updates in the main menu under "Updates". |
| "The host has other game data." | Someone's Anno 1602 files are changed or very old. Install the game again there (GOG edition or History Edition). |
| "Wrong password." | Type the password again; upper and lower case matter. |
| "The game needs mods …" | Missing mods normally come from the host by themselves. If they are too large for that, install the same mods as the host. |

If the host still cannot be reached with option 1, switch to option 2.

## With an invite code (in testing)

With a relay server nobody has to set up a router or another program. There is no public server yet; if someone in your group runs [one](https://github.com/x4rd4s/annokit/blob/main/docs/relay.md), it goes like this:

1. **Everyone** closes Open1602 and adds the line `relay = <address of the server>/<its key>` to `settings.cfg` in Open1602's user data folder. Whoever runs the server knows both.
2. **The host** ticks "Over the internet" when creating the game, copies the invite code from the lobby and sends it to the others.
3. **The others** type the code under "Invite code" on the "Multiplayer" screen.

If the host leaves, the game goes on with another player, and the code stays the same. Whoever runs the server could read what you write in the chat.

### The online lobby

If the group's server also runs the [online service](../online/README.md), games can be found without sending codes around. Everyone also adds the line `online = https://<address of the service>` to `settings.cfg`; the "Multiplayer" screen then has the button "Online lobby".

- **Account:** name, email and a password of at least 10 characters. Open the link in the email, then sign in. Open1602 remembers the sign-in, never the password. "My account" opens the website, where you change the password or delete the account.
- **Join:** choose a game and click "Join"; a `*` marks games with a password.
- **Host:** "Create game" in the online lobby, or tick "Over the internet" and choose below it who sees the game: everyone, friends only, or nobody. Games with mods are shown to friends only; others need the invite code. If the host leaves, the game goes on but is no longer listed.
- **Friends:** click a name in the lobby, or open the page "Friends", and send a request. Once the other player accepts, you both see when the other is online, join each other's games with a click, write messages, and invite each other with "Invite friends" while a game waits to start. Messages and invitations also show up during a running game. Nobody is told that you declined or blocked them. Friends see you from the first time you open the online lobby or a game over the internet until you sign out or quit.
- **Report:** click a chat line, a friend's message or a game, then "Report".

Games by invite code, by address and on the local network need no account.
