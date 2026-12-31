# Open1602 online spielen: Anleitung für Einsteiger

*[English version](play-online.md)*

Einer von euch ist der **Gastgeber**: Auf seinem PC läuft das Spiel, die anderen verbinden sich mit ihm. Es gibt zwei Wege (ein dritter, [mit Einladungscode](#mit-einladungscode-im-test), wird gerade getestet):

| | Variante 1: Portfreigabe | Variante 2: Tailscale |
|---|---|---|
| Was ist das? | Der Router des Gastgebers lässt Mitspieler herein. | Ein kostenloses Programm verbindet eure PCs, als stünden sie im selben Haus. |
| Wer muss etwas einrichten? | nur der Gastgeber | alle |
| Klappt an jedem Anschluss? | nein, der Gastgeber braucht eine eigene öffentliche IPv4-Adresse | fast immer |

**Unser Rat:** Wer sich mit dem Router nicht auskennt, nimmt Variante 2.

## Vorbereitung (alle Spieler)

1. Installiert Anno 1602. Königsedition und History Edition können zusammen spielen, auch gemischt.
2. Ladet die neueste Version von Open1602 herunter: https://github.com/x4rd4s/open1602/releases. **Alle brauchen dieselbe Version.** Wer Open1602 schon hat, aktualisiert im Hauptmenü unter „Updates“.
3. Entpackt die Datei und startet Open1602 einmal, um zu sehen, ob es läuft.
4. Fragt die Firewall beim Gastgeber, ob Open1602 ins Netzwerk darf: **zulassen**, für private und öffentliche Netzwerke.

## Variante 1: Portfreigabe am Router

Nur der Gastgeber macht die Schritte 1 bis 3.

**Schritt 1: Prüfen, ob es an deinem Anschluss geht**
1. Öffne im Browser die Seite deines Routers (FRITZ!Box: `http://fritz.box`) und melde dich an. Das Kennwort steht meist auf dem Gerät.
2. Suche dort deine IPv4-Adresse, vier Zahlen mit Punkten (FRITZ!Box: „Internet“ > „Online-Monitor“).
3. Öffne eine Seite wie `https://www.wieistmeineip.de` und vergleiche die IPv4-Adresse.
4. Sind beide gleich, geht es weiter. Sind sie verschieden oder steht im Router „DS-Lite“, nimm **Variante 2**.

**Schritt 2: Port 16020 freigeben**

Bei der FRITZ!Box (Namen können je nach Version leicht abweichen):
1. „Internet“ > „Freigaben“ > „Portfreigaben“ öffnen.
2. „Gerät für Freigaben hinzufügen“ anklicken und den PC auswählen, auf dem du spielst.
3. „Neue Freigabe“ > „Portfreigabe“ > „Andere Anwendung“ wählen.
4. Eintragen: Bezeichnung **Open1602**, Protokoll **UDP** (nicht TCP), alle Port-Felder **16020**.
5. Freigabe aktivieren und mit „OK“ bzw. „Übernehmen“ speichern.

Bei anderen Routern heißt der Punkt „Portfreigabe“, „Portweiterleitung“, „Portfreischaltung“ oder „Port Forwarding“. Die Werte sind dieselben: UDP, Port 16020 außen und innen, Ziel ist dein PC.

**Schritt 3: Adresse weitergeben**

Schicke deinen Mitspielern die IPv4-Adresse aus Schritt 1, aber nur Leuten, denen du vertraust. Sie kann sich ändern, etwa nach einem Neustart des Routers. Schau deshalb vor jeder Runde kurz nach.

Weiter bei „Spiel starten“.

## Variante 2: Tailscale

**Schritt 1: Installieren (alle)**
1. Lade Tailscale herunter: https://tailscale.com/download, und installiere es.
2. Klicke unter Windows mit der rechten Maustaste auf das Tailscale-Symbol unten rechts neben der Uhr (eventuell erst auf den kleinen Pfeil) und wähle „Log in“.
3. Melde dich im Browser an, z. B. mit einem Google-Konto. **Jeder nimmt sein eigenes Konto.** Fragt Tailscale nach dem Zweck, wähle „Personal use“. Das ist kostenlos.

**Schritt 2: PC teilen (nur der Gastgeber)**
1. Öffne https://console.tailscale.com/admin/machines. Dort steht dein PC in der Liste.
2. Klicke in seiner Zeile auf „…“ und dann auf „Share“.
3. Öffne „Copy invite link“. Bei mehreren Mitspielern schalte „Reusable link“ ein.
4. Klicke auf „Copy share link“ und schicke den Link deinen Mitspielern. Behandle ihn wie ein Kennwort: Wer ihn hat, kann deinen PC über Tailscale erreichen.

**Schritt 3: Einladung annehmen (alle Mitspieler)**
1. Öffne den Link, melde dich mit deinem Tailscale-Konto an und nimm die Einladung an.
2. Öffne https://console.tailscale.com/admin/machines. Dort steht jetzt der PC des Gastgebers.
3. Kopiere seine Adresse aus der Spalte „Addresses“. Sie beginnt mit **100.** und ist die Adresse, die du im Spiel brauchst.

Das Einrichten ist nur einmal nötig. Danach muss Tailscale beim Spielen nur bei allen eingeschaltet sein. Am Router ändert ihr nichts.

## Spiel starten (beide Varianten)

**Der Gastgeber**
1. Im Hauptmenü „Mehrspieler“ anklicken und oben rechts bei „Euer Name“ einen Namen eintragen.
2. „Spiel erstellen“ anklicken.
3. „Neues Endlosspiel“, „Szenario“ oder „Spielstand“ wählen.
4. Rechts ein Kennwort eintragen (empfohlen). „UDP-Port“ bleibt auf **16020**.
5. „Lobby öffnen“ anklicken und warten, bis alle da und bereit sind.
6. „Spiel starten“ anklicken. Freie Plätze übernimmt der Computer.

**Die Mitspieler**
1. Im Hauptmenü „Mehrspieler“ anklicken und den Namen eintragen.
2. Rechts unter „Direkt verbinden“ die Adresse des Gastgebers und das Kennwort eintragen. Das Spiel erscheint nicht von selbst in der Liste, das ist normal.
3. „Verbinden“ anklicken.
4. In der Lobby „Bereit“ anklicken.

**Aufhören und weiterspielen:** Der Gastgeber speichert und geht als Letzter. Beim nächsten Mal wählt er „Spiel erstellen“ > „Spielstand“. Spielstände bleiben auf euren eigenen Computern, kein Server bewahrt sie auf. Jeder andere Mitspieler kann das genauso mit einem eigenen Spielstand der Partie machen (auch mit „lastgame“, das Open1602 bei allen anlegt). Jeder bekommt den Platz zurück, den er vorher hatte.

## Wenn es nicht klappt

| Meldung | Lösung |
|---|---|
| „Der Gastgeber ist nicht erreichbar.“ | Ist die Lobby offen und die Adresse richtig? Lässt die Firewall des Gastgebers Open1602 zu? Variante 1: Ist UDP gewählt und der richtige PC? Variante 2: Ist Tailscale bei beiden eingeschaltet? |
| „Der Gastgeber hat eine andere Version von Open1602 …“ | Alle aktualisieren im Hauptmenü unter „Updates“. |
| „Der Gastgeber hat andere Spieldaten.“ | Bei jemandem sind Dateien von Anno 1602 verändert oder sehr alt. Installiert das Spiel dort neu (Königsedition oder History Edition). |
| „Falsches Kennwort.“ | Kennwort neu eintippen, Groß- und Kleinschreibung beachten. |
| „Das Spiel braucht Mods …“ | Fehlende Mods kommen normalerweise von selbst vom Gastgeber. Sind sie dafür zu groß, installiert dieselben Mods wie der Gastgeber. |

Bleibt der Gastgeber mit Variante 1 unerreichbar, wechselt zu Variante 2.

## Mit Einladungscode (im Test)

Mit einem Relay-Server muss niemand am Router oder mit einem weiteren Programm etwas einrichten. Einen öffentlichen Server gibt es noch nicht; betreibt jemand aus eurer Gruppe [einen eigenen](https://github.com/x4rd4s/annokit/blob/main/docs/relay.md) (Anleitung auf Englisch), geht es so:

1. **Alle** beenden Open1602 und tragen in `settings.cfg` im Benutzerordner von Open1602 die Zeile `relay = <Adresse des Servers>/<sein Schlüssel>` ein. Beides kennt, wer den Server betreibt.
2. **Der Gastgeber** setzt beim Erstellen des Spiels den Haken bei „Über das Internet“, kopiert in der Lobby den Einladungscode und schickt ihn den anderen.
3. **Die Mitspieler** geben den Code auf der Seite „Mehrspieler“ unter „Einladungscode“ ein.

Geht der Gastgeber, läuft das Spiel bei einem anderen Spieler weiter, und der Code bleibt derselbe. Wer den Server betreibt, könnte mitlesen, was ihr im Chat schreibt.

### Die Online-Lobby

Läuft auf dem Server eurer Gruppe auch der [Online-Dienst](../online/README.md) (Anleitung auf Englisch), findet ihr Partien, ohne Codes zu verschicken. Alle tragen zusätzlich die Zeile `online = https://<Adresse des Dienstes>` in `settings.cfg` ein; die Seite „Mehrspieler“ hat dann den Knopf „Online-Lobby“.

- **Konto:** Name, E-Mail und ein Passwort mit mindestens 10 Zeichen. Öffnet den Link in der E-Mail und meldet euch an. Open1602 merkt sich die Anmeldung, nie das Passwort. „Mein Konto“ öffnet die Website, wo ihr das Passwort ändert oder das Konto löscht.
- **Beitreten:** Partie auswählen und auf „Beitreten“ klicken; ein `*` steht vor Partien mit Kennwort.
- **Gastgeber:** „Spiel erstellen“ in der Online-Lobby, oder den Haken bei „Über das Internet“ setzen und darunter wählen, wer die Partie sieht: alle, nur Freunde oder niemand. Partien mit Mods sehen nur Freunde; andere brauchen den Einladungscode. Geht der Gastgeber, läuft das Spiel weiter, steht aber nicht mehr in der Liste.
- **Freunde:** Klickt in der Lobby auf einen Namen, oder öffnet die Seite „Freunde“, und schickt eine Anfrage. Nimmt der andere an, seht ihr beide, wann der andere online ist, tretet mit einem Klick den Partien des anderen bei, schreibt euch Nachrichten und ladet euch mit „Freunde einladen“ ein, solange eine Partie auf den Start wartet. Nachrichten und Einladungen erscheinen auch während einer laufenden Partie. Niemand erfährt, dass ihr abgelehnt oder ihn blockiert habt. Freunde sehen euch, sobald ihr die Online-Lobby oder eine Partie über das Internet öffnet, bis ihr euch abmeldet oder Open1602 beendet.
- **Melden:** auf eine Chatzeile, die Nachricht eines Freundes oder eine Partie klicken, dann auf „Melden“.

Partien mit Einladungscode, über eine Adresse und im lokalen Netz brauchen kein Konto.
