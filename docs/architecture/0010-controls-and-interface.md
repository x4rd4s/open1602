# 0010 – Controls and interface

Status: accepted · 2026-10-18 (key bindings confirmed as the default by the project owner)

## Context
The interface of the original has been rebuilt: side panel, build menu, the selection windows. Its
controls date from 1998: the left button gives commands, the right one cancels
(report on selection, to be moved into); many functions have no key, some keys no
function; sinking ships and declaring war happen without confirmation; some things the simulation could do
are not offered by the interface (exploring at the shipyard and the pirate warehouse, U-013).

The project owner wants to rework the interface so that new menus, settings and
information fit in and the controls follow today's real-time strategy games (2026-10-18).

## Decision
1. **The look stays, the controls become modern.** The graphics and layouts of the original are the
   basis; what the original hides or does not offer, the Open1602 interface may offer
   (example: exploring at the pirate warehouse and at the shipyard as a button, U-013). New windows and buttons
   are added as data (ADR 0007).
2. **Right-click gives commands** (default): move, attack, dock, trade depending on the target. A ship
   attacks another player's buildings, as in the original's military mode; their Kontor only when it may
   not trade there (a trade treaty; the pirates keep theirs at war), else it sails there to trade, and F
   first attacks it. The
   left-click controls of the original are a setting (below). The left button selects (click, box,
   Shift adds); Escape cancels and goes back one page. Dragging with the right or
   middle button still scrolls the map; with the right button only once the mouse is 8 pixels (times
   the display scale) from where it was pressed, so that a click with an unsteady hand stays a click.
3. **Commands via the minimap:** a right-click on the minimap sends the selection there.
4. **Command chains:** Shift + right-click appends a command to the unit's queue
   (waypoints). The queue belongs to the simulation (command with "append", deterministic,
   saved); a trade route stays separate from it.
5. **Freely assignable keys** in the settings menu. The default follows today's strategy games
   (below); keys may be bound twice in different contexts (building, units) if
   these never apply at the same time. The original's key bindings are available as a second preset.
6. **Confirmations** before consequences that cannot be undone: sinking a ship, disbanding a unit
   and declaring war through an attack. The confirmation can be switched off in the settings.
7. **Videos of messages play in the minimap window**, and the game keeps running; a click on the
   video ends it. Intro, credits, victory and defeat stay full-screen.

## Key bindings (default)

**Camera and game**

| Key | Function |
|---|---|
| W A S D, arrow keys | scroll the map (Shift: faster) |
| Q / E | rotate view |
| Mouse wheel, Page Up / Page Down | zoom (free zoom: four notches or two key presses are one level) |
| F4 | zoom back to 100 %: the size the game starts with (Open1602) |
| Ctrl + / Ctrl − | the map twice / half as large |
| F11, Alt+Enter | window or full screen |
| Space | jump to the last message |
| Home | centre view on the selection |
| N | jump to the next own city (History Edition) |
| F3 | pause |
| Pause | pause with the original's pause video (U-018) |
| + / − (QWERTY: = / −), Num+ / Num− | game speed |
| F5 / F9 | quicksave / quickload |
| F10 | the side panel's settings with save, load and quit, as in the original |
| Escape (when there is nothing to cancel) | the window "Settings" with save, load and quit (Open1602) |
| F12, Print Screen | screenshot |
| Shift+F12 | picture of the whole map (Open1602) |
| F1 | help for the window under the mouse |
| Ctrl+F / Ctrl+K | frame rate / coordinates of the tile under the mouse in the map's corner (History Edition) |
| Ctrl+B | fertility view: the tiles of the island tinted green where the selected farm's crop bears and red where not (Open1602; with a field, plantation or farm in the build tool, for its crop; never on by itself) |
| M | unit identification: the coat of arms on a pole over each own land unit, on / off (History Edition; none over ships or other players' units) |
| Double-click (or a second click) on an own building with a catchment | the circles of all own buildings of its type on the island lit together, also while building (Open1602; one click: its own circle, as in the original) |
| Placing a public building (tavern, chapel, doctor, ...) | besides the yellow border of its own circle, a solid blue border around what the player's others of its type on the island reach (Open1602) |

**Windows**

| Key | Function |
|---|---|
| B | build menu |
| J | quick build menu at the mouse (Open1602) |
| K | military mode |
| I | status/info |
| O | options |
| L / Shift+L | ship list / city list |
| V | diplomacy (treaties; German „Verträge“) |
| Shift+V | how all players stand with each other, „Diplomatie: alle Spieler“ (Open1602); also a click on a partner's name or shield in the diplomacy window |
| F2, Tab | goods balance „Warenbilanz“ (Open1602, ADR 0012); with units selected Tab narrows the selection instead |

**Building**

| Key | Function |
|---|---|
| R | rotate building |
| Shift+R | rotate building the other way (History Edition) |
| hold Shift | keep building after placing |
| Shift + drag with the paved road | pave every dirt road of the own cities in the rectangle, wooden bridges become stone ones once unlocked; everything else stays as it is (Open1602). Also as the second of two clicks |
| Shift + drag with a wall or palisade | build it on every beach tile by the sea of the own cities in the rectangle; lake shores only if the rectangle keeps off the coast. Everything else stays as it is (Open1602). Also as the second of two clicks |
| C | pipette: the building under the mouse as the building order (a grown house as the first house); also outside the build menu, which it opens (Open1602), unless units are selected |
| Delete | demolish tool |
| Ctrl+C | copy tool (Open1602): drag over a piece of the own city, or click a building, and it hangs at the mouse to be built again elsewhere; R turns it |
| Ctrl+S | save the copy tool's piece in hand as a template under a name (Open1602); without one, open the list of templates |
| U | blueprint mode on or off (Open1602): what the build and copy tools place becomes the player's blueprints, built later |
| Shift+U | build the player's blueprints of the city under the mouse |
| Escape | put the tool away (the copy tool: first the piece in hand) |
| Right-click | put the tool away and return to the player status (the copy and move tools: only what is in hand). While a category pop-up is open, a right-click on an available icon picks it; anywhere else (map, build panel, minimap with no unit selected) it only closes the pop-up and keeps the build item. With the pop-up closed, a right-click on the build panel, status bar or minimap (no unit selected) returns to the player status. If a selected building's catchment is still lit and the category pop-up is closed, a click on the map, build panel or minimap first clears the highlight and keeps the build item. The next right-click on the map or blank build panel exits build mode. |

Every category's pop-up stands above both rows of category buttons (the original puts it right above
the button pressed, so the lower row's pop-ups covered the upper row); a press on another category
opens that one at once.

The build menu's demolish button opens a pop-up with the tools, like the other categories: demolish
and the copy tool (Open1602's icons). A copied piece is built as one order: roads and walls first,
then the buildings, then the fields, so what the means do not reach is the end of the order. Houses
come as the first house; fields and trees only with a building of the piece that harvests them.

The pop-up's third entry switches blueprint mode (as later Anno games): placed buildings and copied
pieces become blueprints, free of cost, only in the player's own cities and never a Kontor. Only
their owner sees them, as blue outlines; the demolish tool removes them; anything built over one
takes its place. A click on a blueprint opens its window: its costs and those of all blueprints of
its city, "Build", "Build all in this city", whether the city builds them by itself (every 5 s of
game time, as far as it can pay, in the order they were placed) and "Remove". Every change is a
command, so all computers of a multiplayer game keep the same blueprints; they are saved with the
game. With the setting "Blueprint if means are missing" (off by default) the build menu's buildings, roads
and fields work like a copied piece: what can be paid is built at once, the rest becomes blueprints.

The fourth entry is the move tool (as later Anno games; the game setting "Moving buildings"): a
click picks up one of the player's buildings, which then hangs at the mouse by its middle, turns
with the building keys and goes where the next click puts it, within its city and also over its
own old place. The border of its catchment moves with it, as while placing a building. It keeps its
level, inhabitants, stock and production; free by default, or paid as
a new building with the demolish refund for the old place. Kontors, markets, towers, castles, city
gates, a shipyard at work and burning or plague-struck buildings stay (a triumphal arch moves); the status line says why. A right
click puts the building in hand back.

The fifth entry, in a row above the tools, opens the templates (as later Anno games): pieces the
copy tool picked up, kept under a name with Ctrl+S to be built again in any game. Their window by
the side panel lists each with a small view from above, its size, number of buildings and costs;
"Take" puts it into the copy tool's hand, "Rename" types a new name in its row, "Delete" asks once
more. "Icon" chooses which of the build menu's icons stands for it; without a choice it is that of
the building the template holds most of. Each template is a small text file in the folder "templates" of the user's data folder, so
players can pass them on; they are never part of a savegame or a multiplayer game. Buildings the
game does not know (a mod not loaded) are left out when a template is taken.

With at least one template, a small button below the right turning arrow opens them as a pop-up of
icons like the buildings' (up to 24, the first by name; all are in the window). The name of the one
under the mouse stands in the status bar, a click puts it in hand.

The sixth entry, beside the templates in the row above the tools, is the pipette of the key C: the
building under the mouse is tinted, and a click on it puts it in hand to be built again.

**Settings dialogs** (start dialog of a game, window „Einstellungen“)

| Key | Function |
|---|---|
| Left-click on a value | the next value (after the last the first) |
| Right-click on a value | the previous value (before the first the last) |

**Selection**

| Key | Function |
|---|---|
| Left-click / drag | select / box |
| Shift + left-click | add to or remove from the selection |
| Double-click, Ctrl + left-click on a unit | all visible units of this type and owner (somebody else's group: its window without formation and order buttons) |
| Ctrl+1…0 | set group |
| Shift+1…0 | add to group |
| 1…0 | select group (twice: jump there) |
| . (full stop) | next idle trading ship |
| , (comma) | next idle combat unit |
| Tab | cycle through the types in the selection (ships, infantry, cavalry …) |
| Alt+1 / Alt+2 / Alt+3 / Alt+4 | all own swordsmen / musketeers / cavalry / cannons in view (History Edition) |

**Unit commands**

| Key | Function |
|---|---|
| Right-click (also on the minimap) | command depending on the target |
| Shift + right-click | append command |
| F + click | attack-move (attacks on the way; German „Feuer“, "fire"); on a tree or field: shoot it down; on another player's road, bridge or pier: attack it |
| Ctrl + right-click | on a tree or field: shoot it down; on another player's road, bridge or pier: attack it (original: Ctrl + click in military mode) |
| Ctrl + left-click | with own units selected: like right-click, a tree or field included (original: Ctrl + click); e.g. wounded soldiers onto an own doctor, who heals them |
| H | stop (German „Halt“) |
| G | hold position (does not pursue) |
| Ctrl+U | land all soldiers aboard the selected ships; the button with the soldier in the window of a ship or fleet does the same and shows how many places are taken (Open1602) |
| right-click on an own ship with soldiers selected | they board it; those it has no free hold for board own ships at rest beside it (Open1602) |
| P + click | patrol |
| C | change formation (line, column, block) |
| Shift+C | spread out |
| Y | raise / lower the white flag |
| X | explore island |
| T | trade / transfer at the warehouse |
| R | edit trade route (ship selected) |
| Delete | disband unit / sink ship (with confirmation) |
| Shift + click on the castle's send-out arrow | all trained units leave and line up in a block around the spot clicked next; units in training stay |
| Shift + click on a soldier in a ship's hold | all soldiers aboard land; without Shift only the one clicked |
| Shift + click on a ship's cannons in a hold | as many cannons mounted as there are free places and cannons on board |
| Shift + click on a ship's mounted cannons or the button that takes one off | as many cannons back into the holds as they have room for (a hold with cannons first, then an empty one) |
| Shift + click on a city window's trade cart button | another trade cart, up to one per Kontor and market of the player on the island (setting „Trade carts per island“); without Shift the button jumps from cart to cart, the nearest first |

Attack-move, hold position, jumping to idle units and sending a castle's units out all at once do not
exist in the original. The clicks with Shift in windows (send all units out, mount as many cannons as
fit, unmount them all, another trade cart) are listed with the unit keys in the F1 overview and in the
windows' help lines.

No unit key is also a general key (2026-10-18: attack moved from A to F, stop from
S to H, and in exchange hold position on G, formation on C, spread out on Shift+C), so W A S D always
scroll. Only keys in contexts that never apply at the same time are bound twice: R and Delete (building:
rotate, demolish; units: route, disband), C (general and building: pipette; units: formation) and Tab (general: goods
balance; units: the next type in the selection). Tab no longer steps through all buildings while
building (2026-10-31): that list ignored what the player had unlocked yet.

Keys that matter by their place are bound by scancode (2026-10-19, review point 25): W A S D, Q and E
and the digits of the groups lie where they are on a US keyboard on every layout (AZERTY: Z Q S D, A
and E; the number row without Shift). Keys that stand for a word stay bound by keycode, where the
layout prints them (B building, K military, F attack). In `keys.cfg` a key by its place is written in
brackets, `general scroll_up = [W]`; where a press matches both kinds, the one by place wins.

Done (2026-10-18): table `ui::KeyBindings` with this default and the settings file
`keys.cfg` in the user's data folder (to be edited by hand until the settings menu exists; F1 shows the
bindings in pages with tabs like the History Edition's shortcut list: map and game, windows, building,
units and ships, view; Tab and the arrows or a click on a tab turn the page, `app::key_help_pages`), box selection, pixel-exact like the original, groups with the original's number key,
formations, filtering and Tab (types of the selection one after another; `ui::UnitSelection`), right-click and
minimap commands, command chains in the simulation, the confirmations, the military mode windows, the
message videos in the minimap window, attack-move (ships and soldiers attack enemies in
range, pursue them and then continue; soldiers sent against a building fight an enemy unit within reach
before the building, and go after one that shoots at them from beyond their own range; in the savegame `STNC`), hold position (they
only shoot at enemies in range, do not pursue), quicksave and quickload (F5, F9) and the
explore button next to repair and pirates in the ship window (U-013), ship and city list (L,
Shift+L; the city list shows each city's inhabitants, as the city window counts them), diplomacy window with tribute (V; confirmation before breaking a peace treaty; with more
than the three partners VERTRAG.GAD has rows for, a strip of their coats of arms in the frames of
PIRATORD.GAD heads the window and the chosen partner's treaties, hand and tribute follow on the same
page; offers not answered yet stay in the status bar as the treaty message icon in the partner's
colour until they are, and a click there opens the window at that partner), the
settings of the side panel and the main menu for single player (scenarios, endless game, savegames),
the end screen after victory or defeat as in the original (ENDE.GAD; after a victory Escape goes
on with the game, which the original ends, with a hint over the buttons; with more players than its
four coats of arms, or players in further colours, these become a strip of all players in the order
of their points, with the rank under each, the scroll arrows of TRANSFER.GAD on both sides and the
shown player's rank under the name; Left and Right go through the players; "Neues Spiel" leads to
the scenario list, after a multiplayer game to the multiplayer menu). Buildings are picked by
their pictures as the units are (2026-10-22): a click on any visible pixel of a building selects it,
also where the picture reaches over the tiles behind it, and the front-most picture wins, a building
in front of a unit included (`render::tiles_at_pixel`). Pictures that cannot be selected (ground,
roads, trees, fields) do not hide a building behind them. The pixels come from the sprites' masks,
so buildings of mods are covered without data of their own. Escape with nothing to cancel opens the window "Settings" with a row of "Save game", "Load game" (not in a
multiplayer game) and "Quit game" (2026-12-20); save and load go to the side panel's savegames. Not yet: the original's key
bindings as a second preset; F1 as help for the window under the mouse (today F1 shows the keys). The original
has no game menu: save, load and quit are in the settings of the side panel (done
with a confirmation before „Ende“ ("Quit")).

## Display: window size, full screen, interface and free zoom (2026-10-22)

The original knows 640 x 480, 800 x 600 and 1024 x 768 and three zoom levels. Open1602:

- **Any window size.** The window can be dragged to any size; the settings offer common sizes that
  fit the screen. The size is remembered in `settings.cfg` (`display.window`), `--size` wins over it.
- **Full screen at the desktop's resolution** (F11, Alt+Enter, or the settings): no change of the
  screen's mode, so switching is quick and works the same on Windows, macOS, X11 and Wayland, and
  HiDPI screens get their full resolution. The original's three resolution buttons in the settings
  of the side panel became "Fenster", "Vollbild" and "Einstellungen …", the window with the rest.
- **The interface's size**: automatic (as large as the 1024 x 768 design fits, as before), or a
  percentage of the desktop's scale (100 %: the original's pixels on a normal screen, twice that on
  a HiDPI one), never larger than fits. A smaller interface leaves more of the window to the map;
  the side panel's parchment then goes on to the bottom. Full-screen menus (main menu, multiplayer,
  end screen) always fill the window as far as they fit.
- **Free zoom** (default; the original's three levels are a setting): the magnification is screen
  pixels per sprite pixel of the large level, 0.2 to 8. The camera shows it with the most detailed
  level whose sprites need not shrink below 0.75 (`render::zoom_for_magnification`) and scales them
  by the rest. A whole scale draws directly. Any other scale draws the sprites at the next whole
  scale into a texture, which is shrunk onto the screen with linear filtering
  (`render::SdlMapCanvas`): every sprite pixel keeps hard edges and only the screen pixels on its
  border mix two colours, so the art stays sharp without the uneven pixels of plain nearest
  scaling, and nothing shimmers while scrolling. The texture is at most twice the window's pixels
  (else one whole scale less, stretched a little and so a little softer; just above a whole scale
  that is the case), so that weak GPUs stay fluent; without a GPU (SDL's software renderer) at most
  the window's pixels. `O1602_MAP_CANVAS=N` allows N times the window's pixels (0: no limit) to try
  other limits. "einfache Pixel" draws straight at the scale instead. The wheel zooms by a quarter level per notch (touchpads finer), the
  zoom keys and buttons by half a level, Ctrl +/− by a whole one; the zoom glides there in about
  0.15 s and keeps the point under the mouse in place. Picking by the sprites' pixels works at any
  scale.

## Open1602's own windows (2026-10-31)

Every window that has no layout in the original game's files is a `ui::Form` in the shared
`ui::FormStyle` (gold frame, dark ground), so that settings, multiplayer, chat and questions in the
game look and answer the same: title in the heading tone, buttons 44 design units high, the default
button highlighted, Enter and Escape for the default and cancel. The rules for new windows are in
[CONTRIBUTING.md](../../CONTRIBUTING.md#user-interface).

## Gamepad (2026-12-15)

Controllers (an Xbox or PlayStation controller on the PC, the Steam Deck's own) play the game
through the mouse and the keys, so every window, the map and the menus take them without code of
their own (`app::GamepadMapper` in `gamepad.hpp`, SDL's side in `gamepad_input.hpp`):

- The **left stick moves the mouse pointer** (the platform's cursor is warped, so hovering, tooltips
  and the status line follow it). The tilt counts squared: slow and exact near the middle; at full
  tilt the pointer crosses the screen's height in about a second. The **right stick scrolls the
  map** at the speed of the keys; with the pointer over a menu or a window (the side panel too) it
  is the mouse wheel instead, about eight notches a second at full tilt, so the list under the
  pointer scrolls (`app::PadWheel`).
- **A** is the left button and **X** the right one, held as long as the button is held (a frame is
  drawn by holding A and moving), twice within half a second a double click. The face buttons go by
  their printed label: A confirms also where it is on the right (Nintendo); PlayStation's cross,
  circle, square and triangle count as A, B, X, Y.
- **LB held is Shift** (keep building, add to the selection, append orders, faster scrolling) and
  picks a button's second meaning. LB tapped alone (let go within half a second, no other button
  meanwhile) has an action of its own: the view, or the building, the other way round.
- The other buttons run an action, whether or not `keys.cfg` binds a key to it:

| Button | Action |
|---|---|
| B | cancel, back (as Escape, but with nothing to undo it opens no menu: Start does); from the settings in the side panel to the player status |
| Y / LB+Y | the quick build menu (see below) / the build menu |
| RB / LB tapped alone or LB+RB | rotate view right / left; while building: rotate building / the other way |
| RB / LB tapped in a window with tabs / on the score sheets | the next / previous tab / player's sheet |
| LT / RT in the window "Warenbilanz" | the previous / next island |
| RB / LB, LT / RT in a page of the side panel | see "Pages of the side panel" below |
| LT / RT | zoom out / in evenly while held; let go at once, by the step of a zoom key |
| D-pad up / down / left / right | goods balance / military mode / ship list / city list; while building the pointer to the next tile up right / down left / up left / down right, again and again while held |
| LB+D-pad; the D-pad alone in a menu or a window that takes the input | the pointer to the next button that way |
| Start | the window "Einstellungen" with save, load and quit, and back |
| LB+Start | the controller as a mouse, and back (see below) |
| Back / LB+Back | pause / the key overview (F1) |
| Left stick press / right stick press | jump to the last message / centre on the selection |
| LB+left stick press | the chat of a multiplayer game |

The quick build menu's button (Y by default, wherever the player put `quick_build`) opens it at the
pointer at once. While it is open the pointer stays and the left stick points at a category (tilted
less than half way: the middle). Letting go of the button picks it; only tapped, the menu stays open,
keeps what the stick pointed at last, and A or the button again picks (also in the pop-up), B closes (`GamepadMapper`,
`PadPlace::Ring`). The build menu's button (`mode_build`) answers its release outside of a menu: let
go within a quarter of a second it opens the build menu, held longer the quick build menu.

In windows, menus and the pop-up of a category the left stick, once back in its middle, steps from
button to button as the D-pad does (`PadMotion::step`), again and again while tilted. With A held it
moves the pointer freely, so that a slider's knob can be dragged; its step target is the knob, which
left and right move to its next value (`ui::pointer_step_at`). A window without buttons leaves the
stick the pointer.

**Pages of the side panel.** Some of its pages take the controller as a window does
(`SelectionPanel::pad_page`, `Hud::pad_in_panel`): the stick and the D-pad step between their goods,
treaties and buttons, B goes a page back, and a mouse or a finger ends it. What the shoulder buttons
and triggers do there is no stop on the way (`SelectionPanel::pad_target`):

| Page | Stops | LB / RB | LT / RT |
|---|---|---|---|
| exchange and trade of a ship at a Kontor | goods and holds | group of goods | amount per press |
| goods to buy or sell of the own Kontor | the places of the list, the price's arrows, "stop" | price, by a twentieth of its range | limit, by 5 t (in a large stock a twentieth of it) |
| stock, and every choice of a good (Kontor, trade route) | the goods | a screen of goods on | - |
| minimum stocks for trade routes | the goods, - and +, the number, the bin | a screen of goods on | minimum stock, as the limit above |
| diplomacy | names, treaties, tribute | previous / next partner | tribute |

Up and down at the edge of a list of goods longer than its window scroll it by a row
(`SelectionPanel::pad_step`).

While the controller steps, the button it is on has a yellow frame and the pointer is hidden; a move
of the mouse brings the pointer back. A window opens on its button at the top left (the tab shown,
where that is a tab), a question on "Nein", the pop-up of a category on the building picked there last; back in a window
left before, the pointer goes back to its button there (`app::PadTrail`, `Hud::window_id`). With a
controller connected, the first menu opens on its first button at once, unless a mouse was clicked before.

On the map the controller shows what A would select: yellow corners around a unit, a building's tiles
tinted. A stick is less exact than a mouse, so a unit close by counts too where there is nothing else to
click. With own units selected A orders where there is nothing to select; B deselects. X attacks,
whichever mouse button the player gives orders with: what it is on, in the info mode as in the military
one (an enemy at war is marked red instead of yellow), on free ground the units go there fighting on the
way. Its other orders stay: aboard one's own ship, to a trade partner's Kontor.

**Exchanging goods with the controller** (2026-12-26, issue #898). With one ship selected, A on a
Kontor it may use sends it there. Once it lies there, A on the Kontor, or Y anywhere, opens the ship's
page for the exchange of goods or the trade in the side panel, and the controller works in it as in a
window (`Hud::open_exchange`): the stick or the D-pad goes from good to good, A on a good loads it at
once, A on a hold unloads it (`PanelContext::quick`), LT and RT choose the amount, LB and RB the group
of goods, B goes back to the map with the pointer where it was. It is the page the mouse uses, not a
window of its own; a move of the mouse makes it that page again.

The D-pad's next button is the next clickable widget of a `ui::Form` or `ui::Panel` in that direction:
up and down the nearest row, then the button least to the side, but not over into a list that stands
beside; left and right the same row first.
The windows tell where theirs are when they see the mouse
(`ui::pointer_targets`), so every window has it without code of its own. On the Steam Deck SDL opens
Steam's keyboard while a name or a chat line is typed.

The key overview (F1) has a page "Controller" with the buttons as they are now, named as the
controller in hand prints them (`app::PadStyle`, from SDL's gamepad type): Xbox (A, RB, LT),
PlayStation (Cross, R1, L2, Options), Nintendo (L, ZR, Plus) and the Steam Deck (L1, R2, View,
Menu; Steam sets `SteamDeck=1`). Names, not pictures: the original's fonts have no symbols for
them, and pictures of our own would need artwork for every style.

**The controller as a mouse** (issue #898). „Einstellungen“, tab „Steuerung“, row „Controller“
(`display.pad_mouse` in settings.cfg, off by default), LB+Start or Ctrl+F11 switch between the controls
above and plain mouse use, at any time. As a mouse the left stick moves the pointer everywhere, in
windows too, and A and X are the left and the right button with their exact meaning for a mouse: no
yellow frames, no corners around what A would pick, no larger reach, no pages of the side panel of its
own, no extra orders of A and X. The quick build menu opens as by its key; the pointer aims, A picks.
The right stick, the triggers and all other buttons stay, and the D-pad still steps between a window's
buttons. Whoever wants a trigger as a mouse button gives it to the click in the window „Tastenbelegung“.
Android has no pointer that SDL could move, so the game draws the cursor itself there while the
controller moves it (`MapViewer::draw_cursor`), with either controls.

**Buttons of the player's own.** The window "Tastenbelegung" has a button "Controller" that shows
the buttons in place of the keys, page by page, the two clicks first. A click on an action's buttons
waits for the next button pressed on the controller (`GamepadMapper::capture`: the press does
nothing else), with LB held as LB+button; a right click adds a button, Backspace takes all, a button
another action had moves over. LB stays Shift and LB with the D-pad stays the step between buttons,
so the window refuses them. What differs from the defaults is kept in `pad.cfg` beside `keys.cfg`,
one line per action and context ("general zoom_in = lb+y", "general right_click = none"); an action
missing there keeps its defaults.

**Keyboard on the screen.** Where the system has none (`SDL_HasScreenKeyboardSupport`, true with
Steam on the Steam Deck), a name typed right after a controller's button gets Open1602's own
(`screen_keyboard.hpp`): the menus' buttons, letters of the player's language (`keyboard.row1..4`
of the catalogue), Shift for one capital, Space, Delete, Enter and Hide; "@#" puts
the symbols of ASCII in place of the letters, for mail addresses and passwords. It stands in the
half of the window away from the pointer, where the field is (with a game's chat open: at the top),
and the D-pad moves between its keys as in a
window. A key of a real keyboard hides it. The chat of the multiplayer lobbies, which
otherwise takes whatever is typed, waits for a click while a controller is in hand, so that the
keyboard does not stand over the lobby.

## Consequences
- Input runs through an action → key table (settings file), not through fixed keys in the
  code. The game's default keys are entries of that table (done, `keys.cfg`).
- The simulation needs a command queue per ship and unit as well as group commands with
  an offset per unit.
- Deviations from the original in the controls are not bugs in the sense of ADR 0006, but
  interface settings; the simulation is not affected by them.

## Voice messages one by one (2026-12-28)

The voice options of the side panel (issue #1217) keep the original's kinds, and a kind with more than
one message opens in place: its messages stand below it, each with a lamp (`audio::kSpeechLines`; a
new line there needs its text `options.speech.line.<name>`). One kind is open at a time, and the list
scrolls. Some messages off light half of the kind's lamp; a click on that lamp switches the whole kind.
Everything is on by default, as in the original. A message switched off by itself is silent and keeps
its text and icon; a kind switched off sounds the message sound instead, as in the original. The
messages about ships and soldiers of one's own, which only the original's master switch mutes, belong
to „Kommandos“, a kind without messages in the original. `muted_speech` in settings.cfg names the
messages that are off.

## Orders with the left button (2026-12-25)

„Einstellungen“, tab „Steuerung“, row „Befehle an Einheiten“ (issue #1042; `display.unit_orders` in
settings.cfg) chooses between Open1602's right click (the default) and the left click of the original.
It applies at once, to a controller's clicks too; `--original-mouse` switches the left click on whatever
the setting says. With the left click (`app::left_click_orders`), as in the original:

| Click with own units selected | Info mode | Military mode |
|---|---|---|
| Ground, water | order: go there | order: go there |
| Own unit | select it | select it |
| Another player's unit | select it | order: attack |
| Building | select it | order on the building |
| Ctrl + any of these | order on it | order on it |

The right button and Escape go back: a waiting target click, a page, the build tool, the selection.
Kept from Open1602: Shift appends the order, a double click selects all visible units of a kind,
dragging with the right button scrolls, a right click on the minimap sends the selection there, and
the right button held still opens the quick build menu while no units are selected.

## Quick build menu (2026-12-17)

Later Anno games open their buildings from a menu at the mouse; Open1602 has one as well (issue
#939), a ring around the pointer (`app::QuickBuildRing`, `quick_build.hpp`):

- **Opening:** the right button held still on the map for 250 ms (`MapDrag::held`), the key `J`
  (`quick_build`, its own row in the key settings), or the build menu's controller button held. Not
  in the editor, for a spectator, with a menu, question or window that takes the input open, nor
  with the right button while own units are selected (it gives their orders). A short right click
  and a drag with the right button are what they were; the held button can be turned off in the
  display window („Schnellbaumenü (Rechtsklick halten)“, on by default).
- **The ring:** the build menu's eight categories with their buttons' own art, without the
  shadows baked into it for the panel (`render::clear_baked_shadow`, `Panel::set_unshadowed`), at fixed places
  clockwise from the top: roads, public buildings, farms, craftsmen, harbour, mines, military,
  demolish (`QuickBuildRing::kOrder`), so that the hand learns them. The middle shows the building
  picked last in the build menu (`BuildPanel::last_building`), framed as in the pop-ups. Over the
  ring the name of what is pointed at, in the font of the build menu's title.
- **Picking:** a part is the 45 degrees around its direction, also beyond the ring, so a flick of
  the mouse is enough. Letting go of the held button over a part picks it; let go without having
  left the middle, the ring stays open for a click. A category opens its pop-up of the build menu
  where the ring was (`BuildPanel::open_category` with `Floating`): the same icons, locks and help
  lines as on the panel, moved over the map and kept inside it; the build mode goes on, and the
  category's remembered building is in hand at once, as a press on its button does. The middle puts
  its building in hand. A right click or Escape closes the ring, a click beside the pop-up closes
  the pop-up. The click that picks a category ends there: moving with the button still down
  selects nothing in the pop-up, its icons need a click of their own (issue #1052).

It changes only what is in hand, never the game: no command, nothing in a savegame or a
multiplayer game.

## Touchscreen (2026-12-26)

Fingers play the game on Android ([android/README.md](../../android/README.md) has the table) by
becoming the mouse, as controllers do: `app::TouchGestures` (`touch_gestures.hpp`, no platform, with
tests) says what they mean, `app::TouchInput` (`touch_input.hpp`) pushes SDL's mouse events. They are
built in with the CMake option `O1602_TOUCH`: always for Android, else only when it is switched on.
Without it a touchscreen is SDL's mouse, and nothing of this section shows.

- A drag on the map moves it, since that is what fingers do most; the selection rectangle takes a
  short hold first. With a building tool in hand, and in the editor, the drag draws instead, and two
  fingers move the map.
- Held still and let go is the right button. It counts only when let go, because until then it can still
  become the selection rectangle.
- A tap is as inexact as a controller's pointer and has no second button at hand, so it follows the
  controller's rules (`MapInput::set_pad_points`): units are picked with some tolerance, and with units
  selected a tap where nothing can be selected orders them there.
- On a window or the panel one finger scrolls (two do as well), except on what is dragged itself: a
  slider (`ui::pointer_drag_at`), the minimap, and everything in the editor. A press therefore shows
  only after 180 ms or when the finger is lifted; otherwise every scroll would begin with a click.
- The map and what scrolls glide on after a flick, with the finger's speed of its last 80 ms, and stop
  at the next touch. The camera moves on without going through the mouse, which stays where it was.
- "Interface size: for fingers" (`kFingerScale`, the default on a phone) makes the panel's buttons as
  large as the display's density asks, so far that all of the panel below the minimap still fits. The
  panel is then higher than the screen: it starts below the minimap and is dragged to it. Windows over
  the map take the same scale as far as they fit it. A button on the map puts the panel away; building,
  the settings and a selected building bring it back.
- In a tutorial the whole panel is on the screen instead, as its arrows point at all parts of it.
- The phone's keyboard covers most of the screen. The text being typed is marked where it is drawn
  (`ui::DrawItem::typed`), and the keyboard opens once its place is known (`ui::typed_text`,
  `SDL_SetTextInputArea`), so that Android moves the picture up to it.
- Buttons that go through values show an arrow at each end while fingers are used
  (`ui::set_steppers`), as the previous value otherwise takes a right click.
- The map goes on under a camera cutout; the panel, the figures at the top and the buttons on the map
  keep off it (`Hud::set_insets`). SDL's safe area on Android also leaves out the edges of the back
  gesture; `GameActivity` reports only the cutout, since that would cost a strip on both sides.
- A finger hides what it places and is easily put wrong, and building costs money at once. So with a
  finger the tools that build, demolish or move only leave their preview on the map
  (`BuildTool::hold()`); the tick on the map gives the order. A finger takes the preview along from
  anywhere near it, by as many tiles as the finger goes; one building dragged out for the first time is
  shown a little above the finger. A mouse or a controller builds at once, as before.
- Roads are built with a drag or two taps and that button.
- After the tick on a single building the next one waits beside it (`BuildTool::next_spots`), on in the
  row's direction, where it can be built and is on the screen: a row is one tap per house. The player did
  not put that one there, so the cross then ends building at once instead of only dropping it. Kontors,
  roads, fields and rows dragged out in one go have no next one.
- A finger that drags a building, a road or the selection rectangle scrolls the map within 40
  density-independent pixels of its edge, faster towards the edge (`finger_pull`). It must have been away
  from the edges first, as something may well be put down there. This does not depend on the setting for
  the mouse at the screen's edge, which a finger never rests at.
- A road or wall that a finger drags where it cannot go (past the city's border, onto a building, into the
  sea) ends on the nearest tile it reaches (`app::nearest_drag_path`, outside `engine/sim`, whose files decide who can play together); with the mouse it shows
  nothing there, as in the original.
- Holding and two fingers are hard to find by trying, so the first game with fingers on a phone opens a
  short introduction (`DisplayMenu::show_guide`, remembered as `display.touch_guide`). The button "Touch"
  in the settings shows it again.
- What a mouse has keys for stands on the map as buttons (`app::TouchBar`, `touch_bar.hpp`), as large as
  a fingertip whatever the interface's scale: always pause, speed and menu, and those of the
  situation. They are pictures (`data/icons/touch`), since words would cover the map and differ in
  length by language; a button shows its name while a finger is on it. They show while a finger was used last. "Queue" is a Shift that stays down until it is
  tapped again or nothing is selected.
- The original's buttons are smaller than a fingertip. A press beside one counts for the nearest within
  12 density-independent pixels (`ui::snap_to_pointer_target`), but never one on a button that cannot
  be pressed, on a slider's track or on the minimap.
- A held finger shows a ring and gives the phone's long-press buzz, so that the player knows when to let
  go or to draw the rectangle.
- In the list of savegames a finger's first tap on a savegame selects it and the next one renames it; with
  the mouse the first click does both, as in the original. The phone's keyboard would otherwise cover "Load".
- A phone's settings have two rows of their own. "Save battery" draws 30 frames a second
  (`app::FramePacer`), by default while the battery is at 20 % or less and not charging. "Savegames" takes
  the place of the installation's folder, which is fixed there: Android's own dialogs write all savegames
  into a ZIP file or read one (`SaveTransfer.java`), since Android deletes them with the app. An import is
  only unpacked in Java; `app::import_saves` checks the savegames and gives them free slots, so that
  nothing is overwritten and a savegame that is there already does not come twice.

## Screens that are not 4:3 (2026-12-26)

The original's menus are pictures of 1024 x 768. They stay whole and undistorted; the bars beside (or
above) them show the same picture mirrored outwards at its edges and blurred
(`SdlUiRenderer::draw_backdrop`), as bright as the picture where they touch it and darker outwards. Behind a
window of Open1602 the last picture stays, dark all over. The start dialog with a game's settings has no picture and grows with the screen
instead (`GameSettingsMenu::set_extra_width`, up to 480 design units); its values get the room, as they
were often cut short before. In 4:3 everything is as before.
