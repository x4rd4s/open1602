# The editor

The editor makes and changes maps and scenarios for Open1602 ([ADR 0013](architecture/0013-editor.md)).
It runs in the game's window: **Editor** in the main menu opens it, and so does the command line:

```
open1602 --editor                          a new map
open1602 --editor "Szenes/Das Atoll.szs"   a scenario of the game (a relative path is looked up there)
open1602 --editor my-map.o1602             an Open1602 scenario or savegame
```

The editor shows the map as the game does: it scrolls, turns and zooms with the game's keys and
mouse. The world never runs while it is edited: no figure or ship moves, nothing is built, no time
passes. Only the pictures go on as they do (water, flags).

## The editor's screen

The editor has a frame of its own around the map instead of the game's panel:

- **The menu bar** above the map: **File** (new map, open, save, save as, test play, save the map as a picture, leave the editor), **Edit**
  (undo, redo, find), **View** (the overlays, music and sound), **Map** (islands, map size, random elements, dice preview),
  **Players**, **Scenario** (description, rules, goals), **Check** and **Help** (the keys). The menus name each command's key. At
  its right end it shows the map's name, with `*` while it has changes that are not saved.
- **The tool bar** down the map's left edge: a symbol for each tool, in groups: select; island and
  placeholder; land, water and tidy coast; the terrain pieces' brush, random fill, fill, replace,
  pipette, area and paste; buildings, building templates, ships, land units, resources, territory and remove.
  The mouse over a symbol shows the tool's name and key in the status line.
- **The seasons** beside the minimap: spring, summer, autumn and winter. A click shows the map in that season's
  colours (southern islands in their dry or rainy season). Only the view changes, nothing of it is saved; a map
  opens in summer.
- **The column** on the right: the minimap at its top, below it the page of the tool chosen or of
  the command (its settings, or what is selected).
- **The status line** below the map: what happened last (saved, or why something was refused), and
  the tile under the mouse with its island.
- **Dialogs** in the window's middle for the pages of the whole map: Players (with Diplomacy and Others), Rules
  (with Random elements), Map size and Check. A dialog takes every click until it is closed with
  its button **Close** or with Escape; a tool chosen meanwhile closes it too.

The window's title names the map instead of the game's time.

## The pages

Without a tool chosen, the column shows the map the editor has open: its name, its size, its
islands and its players. A scenario of the original that makes its islands when a game starts (the
endless games) shows how many islands its plan makes; they are made when a game of it starts, as in
the original. The menu bar's commands and the tools:

| Command or tool | What it does |
|---|---|
| New map | A map of one of the sizes offered (500 × 350 as the original, up to 4000 × 4000): only sea, or with islands, players and their ships as a new endless game makes them. Kind of islands chooses them as the endless game's setup does: the original's templates (with the packages' island templates), one of Open1602's kinds of islands of their own shape, or a package's (`landscapes.toml`); islands of their own shape may make the map larger where the largest would find no room. A world number gives the same world again. |
| Open | The own scenarios, then the scenarios of the game. |
| Save | Saves the map as an Open1602 scenario (`.o1602`). A map that has no such file yet asks for a name first. |
| Save as | Saves under a new name in the folder of own scenarios (`scenarios` in Open1602's user data folder), which the scenario list of the main menu shows. A name an own scenario has already replaces it. |
| Undo, Redo | Takes the last change back, or does it again. |
| Edit islands | New islands: one of the original's templates (or a package's, from `islands.toml`) or one of its own shape, north, south or of a package's climate (`climates.toml`; a placeholder: north, south or by its place), in the five sizes of the templates (30 × 30 up to 100 × 90); Another one picks the next template, the panel saying which (its number, or a package's island by name), or another shape. Place puts it in hand: its outline follows the mouse, green where it fits on open sea and red where not; a left click puts it down, a right click or Cancel puts it back. Load island lists the islands saved with Save (below) and the original's island files (`.scp`) put into the folder `islands` in Open1602's user data folder, and puts the one chosen in hand the same way; an `.scp` file, which does not tell its climate, gets the climate chosen on the page. |
| Placeholders | A scenario of the original that makes its islands when a game starts has a world plan: each of its islands is a placeholder, drawn as a yellow outline of its size class with its name. The shape Placeholder on Edit islands sets a new one (north, south or by its place on the map, a size class, its template drawn when the game starts); a click on a placeholder selects it (below). Islands cannot be put on a placeholder. When a game of the scenario starts, the world keeps what the editor left (its islands, cities, players and ships) and only the placeholders become islands, whatever the number of players and also with what is beyond the original's limits. A map without the natives gets them with the first village a placeholder brings. |
| Terrain tools | Land, water, tidy coast and the pieces' tools (below). |
| Object tools | Buildings, templates, ships, land units, resources, remove (below). |
| Change map size | Makes the map larger or smaller in steps of 50 tiles, or fits it to its content with some sea around. It grows or is cut at the right and the bottom, so everything keeps its place, and it cannot be cut below the islands, ships, land units and markers. |
| Overlays | What the map shows over the world: the players' land in their colours, the numbers of the islands, the coordinates of the tile under the mouse. |
| Music and sound | The game's music and effects in the editor: each switched on or off, its volume by the slider or by "-" and "+", and a test sound. The same settings as the game's music page, so a change holds in the game too. |
| Check | The check list: what keeps the scenario from being saved (the world must hold together, its description and markers be right), and what the original cannot have (its map size, more islands, cities, ships, land units, towers or players with a start than it holds, more than 7 cities on an island, larger islands, more ore deposits, content of a package, a script, two land units in a hold, allies). With two starts or more, the start areas: for each player, the islands up to 60 tiles around its start (its first warehouse, else its first ship), their land, the crops they are fertile for, their ore and gold, and how far the nearest rival starts; a warning where a start has much less land than the richest (below 70 percent), or lacks a crop, ore or gold that others have. The original's limits are a fault only for a scenario that is to keep to them. A click on a line leads to what it is about: the island on the map, or the dialog of the description, the goals (on the mission), the players or the map size. |
| Leave the editor | Back to the main menu. |

New map, Open and Leave the editor ask before changes that are not saved are lost.

A left click on the map selects what is there: a ship, a land unit, a building, an island or the
sea. The panel then shows its properties (an island its position, size, climate, ore deposits and
cities; a building its island, position, city and owner; a ship its owner, position, cannons and
cargo), and a cross on the map marks it. Back to the map or Escape returns to the map's page.

A selected island has six more buttons:

| Button | What it does |
|---|---|
| Move | Takes the island in hand as a new one: a left click puts it down elsewhere. An island with cities moves with everything on it, and the ships in its rectangle (at its coast) go with it. Another ship where it would lie keeps it from that place (a red outline). |
| Turn | Turns the island a quarter clockwise about its centre, with its deposits, volcano, deer and growing trees. |
| Copy | A copy in hand, with a number of its own: a left click puts it down. Nobody knows the copy yet. |
| Delete | Takes the island out; the islands after it get the numbers one lower. |
| Crops | How well each of the six crops (tobacco, spices, sugar cane, cotton, wine, cocoa) grows on the island: 100, 50 or 0 percent, on with the left button and back with the right one. A new island grows the crops of its climate half (tobacco, sugar cane and wine in the north, spices, cotton and cocoa in the south, a package's climate those it names), the others not at all; the original knows no other 50 or 0 percent, which the check list tells. Each click is a step of undo. |
| Save | Saves the island alone into the folder `islands` (Island 1, Island 2, ...), with its tiles, deposits and fertility, for Load island. |

A selected placeholder has Move and Delete, **Place another**, which puts one of the same climate
and size class in hand, and its climate (north, south, or by its place on the
map, as the original's plans have it) and size class as two buttons that go through their values.
Each change is a step of undo.

Turn, Copy, Delete and Save need an island without a city, buildings or units of a game (they would have
to go with it, which is for later), and none of these works in a running game opened as a map
(a savegame), whose figures stand on the islands. Every change of an island is one step that Undo
takes back.

## Terrain

The terrain tools of the tool bar paint the islands' terrain from a palette of the game's own: ground,
forest, rock and ore mountains, slopes, rivers, beach, surf and sea. The column shows the tool's name
and only the settings it uses. **Kind** picks a group of the palette, **Piece** goes through its pieces
(a right click goes back; a ground piece names the share of the island's fertility it leaves a field, from 25 to 100 percent, as the game data gives it; the sand floor among the meadows, which the game data leaves at 100 percent, counts like the desert floor: bare sand 25, sand fraying into grass 50 or 75 percent) and **Turn** turns a piece that can turn. **Size** sets the brush's side,
from 1 to 17 tiles: with the buttons - and +, the slider between them, the keys + and -, or Ctrl and
the mouse wheel. **Shape** makes the brush round, square or a diamond (Land, Water, Tidy coast, Random
fill and the brush of a one-tile piece). A white dotted outline on the map shows the tiles the tool
lays, and the brush shows its piece there before the click.

Land, Water, the brush and Random fill draw the other way with the right button held: water where
they lay land or pieces, land where Water lays water, so that a mistake is painted over without
changing the tool; the outline turns orange meanwhile. A right click without dragging still drags
the map or puts back what is in hand. The tools:

| Tool | What it does |
|---|---|
| Brush | Paints the piece where the left button is pressed and where the mouse goes with it held. A piece of several tiles (a mountain, a river bend) is laid about the mouse. |
| Land | Paints land into the water and lays the coast about it as the game's islands have it: beach and its corners on the land's edge, surf before it, then light, middle and dark sea outwards. Land painted at an island's edge makes the island grow by open sea, and land painted on the open sea far from islands makes a new island there; either is one step of undo with the stroke. **At the map's edge**: **Coast, as every island** (the default) keeps a tile of sea between the land and the map's edge; **Land runs on, no coast** paints land right up to the map's edge with neither beach nor surf there, as if a continent ran on beyond the map (the island must reach the edge: land painted there grows it so). Ships, the free trader and the pirates come in through whatever water the edge still has. This does not exist in the original. |
| Water | Paints water into the land, with the surf and the beach about it. |
| Tidy coast | Lays the coast under the brush anew as Land and Water lay it: beach, surf and their corners fitting the land, beach left inland becomes meadow. |
| Random fill | Paints pieces of the kind, each tile its own drawn at random and turned at random: ground as the game's islands mix it, forest of the island's climate. |
| Fill | Paints every tile that is joined to the one clicked by its sides and looks like it. |
| Replace | Paints every tile of the island that looks like the one clicked; tiles that turn keep their turn. |
| Pipette | Takes the piece of the tile clicked, with its turn, and goes back to the brush. |
| Select | Drags a rectangle over an island (light blue). **Copy** keeps its land and inland pieces as the copy; **Turn copy** turns it a quarter clockwise, **Mirror copy** mirrors it left to right. |
| Paste | Lays the copy about the mouse, its land, the coast about its land laid anew, then its pieces; one step of undo. **Pasting** chooses what of the copy goes down: **Only its land** (the default) leaves the island's land and sea where the copy has water as they were, and the sea about it too; **Exactly** lays the copy's water as well. The map shows it before the click; where it cannot go, its frame turns red. |

Water, beach and land are three levels of the map's picture, and a piece fits only on its own level:
the brush leaves the coast as it is, and Land and Water change it. Where a coast would take a form the
game has no tiles for (a strip one tile wide, land touching land only at a corner), Land and Water
widen it on the tiles next to the brush, or refuse where they cannot. Land keeps a tile of water to its
island's edge; an island with a city does not grow. Land painted within three tiles of another island's
land joins both islands into one, so that the coast between them is one. If one of them has a city or
buildings, they are not joined: the brush stops four tiles short of the other island, and a notice says why.

A tile gets the piece on top and as the ground below. A mountain or river bend that a piece covers in
part becomes meadow where it is not covered, and its ore deposit or volcano goes with it. The terrain
tools paint only islands, not open sea, and leave buildings, the land of cities and the tiles under a
ship or a land unit as they are. Each stroke, fill or replacement is one step of undo.

## Objects

**Place objects** puts down the buildings of the build menu, ships and land units for a
player, without costs, and takes them away again. Each click, or each drag, is one step of undo.

| Setting | What it does |
|---|---|
| Tool | **Build**: a left click puts the building down about the mouse, for the owner; dragged, the next one goes where it no longer covers the last, so roads, walls and fields are dragged out. A road laid on a river becomes a bridge across it, on the shore a pier; dragged along a river it lays no bridges. **Template**: a left click builds one of the templates saved in games (the copy tool's pieces, kept in the folder "templates" of the user's data folder) about the mouse, for the owner; what does not fit is left out. **Ship**: a left click puts a new, empty ship on the water. **Unit**: a left click puts a land unit on an island, or a trade cart on a road of its owner's land. **Resource**: a left click puts a vein into an ore mountain, a treasure under open ground or deer into a forest. **Paint territory**: dragged over land, gives it to the owner's city on that island without a building that claims it (a city of its own needs its Kontor first); the right button takes it back, except where a market, Kontor or tower of the city covers it or one of its buildings stands. **Left button** switches the tool to taking land back with the left button; the right button then gives it. **Remove**: a left click takes the ship or unit under the mouse away, else the treasure, deer or vein there, else the building, as its owner demolishes it. |
| Group | The groups of the build menu (with the buildings packages add to it), then the natives' and pirates' buildings (the natives' huts named by what they are: chief's, warriors', tobacco growers', spice growers' and dwelling huts, each in the natives' two looks; the pyramid, the pirates' warehouse, houses, tavern and tower (Open1602: the original's list leaves the tavern out), ...), last the special objects (below); not for ships and units. |
| Building, Template, Ship, Unit, Resource, Brush | The group's buildings by name; the templates by name, read again from their folder each time the tool is chosen; the four ships of the shipyards (with those packages add), the pirates' ship and the free trader's ship, the four land units of the castle (with those packages add) the natives' spearman (for the natives, a human or a computer: a player's spearman cannot go on board or be trained, and disbanding him costs nothing; the computers count him with their swordsmen), and the trade cart; a big or small iron vein, gold, a treasure or deer; for Paint territory the brush's size (its shape is the terrain brush's) and which way the left button paints (Left button). |
| Rotation | A quarter clockwise, for a building that turns or a template; the way a ship or unit faces. |
| Owner | The player the building, template, ship or unit is for: one of the map's humans and computers, or the natives or the pirates where the map has them; for a ship also the free trader; for a trade cart the humans, the computers and the pirates (Open1602: the original has no carts of the pirates; theirs starts at their nest and runs the route the map gives it, trading also at the Kontors and markets of its island whose owner is at peace with the pirates, though they have no trade treaty with anyone). For buildings, templates and units the last is "Neutral": buildings for nobody on free land, without a Kontor, which soldiers take ([the neutral buildings](modding/factions.md#the-neutral-buildings)); the map gets their player when it is first chosen. |
| Placed lately | The last six objects placed, the last first: a click takes one in hand again (its tool, building or type and rotation), for the owner chosen now. |

The object stays in hand after it is placed, so the next click places another. A right click
without dragging, or Escape, puts it away and the tool Select takes over. Where the tool would not
place, the status line below the map and the column's note say why (no land of the owner there, no water for a ship, no
mountain for a vein, ...) before the click. With Shift held, a drag of Build places along a straight
row: across or down from where it began, whichever way the mouse went further. A wall or palisade
dragged with Ctrl held covers a rectangle instead and goes on every beach tile by the sea of the
owner's land in it (around a lake only if the rectangle keeps off the coast) once the button is let go, as Shift does in the game.

A building is placed as the game builds it, only without gold, goods, unlocked levels or limits
(castle, cathedral, monuments): it needs its ground, the owner's land (a Kontor at the coast founds a
city and claims its land), a coast, river or rock face where the game asks for one. A building on a
buried treasure leaves it in the ground. The outline under the mouse is green where the building can
stand and red where not, and where it can stand the building itself shows there, turned and checkered
as the build menu shows one. Houses come in each of their looks at random, as the build menu lays
them, and the group of the house also has the houses of the higher classes (settlers to
aristocrats); a Kontor, shipyard, mill or mine finds the coast, river or rock face near
the mouse and turns to it. A refused click says why. A Kontor goes only once its city has nothing
else, and its piers go with it.

The group **Special objects** holds pieces no build menu offers, placed without owner on open land
(ground or forest) outside every city: every crop field at each of its growing stages, ripe and
withered, as wild vegetation; the ruins of the land and of the beach (a beach ruin on the beach); the destroyed Kontors I to IV,
the destroyed market and the destroyed chief's huts of both looks (on land or beach; without a city a
destroyed market does not collapse, it stays as placed); and
the buildings of the game data no list uses (a wooden outpost, a 2 x 2 building). A growing field
grows on in the game. In a game they count like forest and ruins: a city that claims their land takes
them over. **Remove** takes them away again and the ground under them comes back.

Land painted with **Paint territory** is the city's as if a market claimed it: its owner builds
there in the game, a human as a computer, and the land stays the city's when a market or tower
nearby is demolished, as long as the city stands; a city that is dissolved gives it up. The scenario
keeps it. The brush shows white where it gives land, orange-red where it takes it back (the right
button, or the left one set to take land back), and red where the owner has no city on the island. A
stroke that begins where there is no painted land to take back says why: land a Kontor, market or
tower covers stays the city's while they stand. This does not exist in the original.

Each owner founds one city on an island, the natives and the pirates as well. Their cities are named
after what they are ("Native village", "Pirates' nest", with a number from the second on); the
others take the next name of the game's list of cities. The neutral buildings need no Kontor: each
stands on free land, and those on one island are one city of theirs ("Neutral buildings"), which
holds only the ground under them. They take no Kontor and no market.

A template is built as one step, each of its buildings as above; it hangs at the mouse by its
middle, and the outline shows each of its buildings green where it can stand and red where not.

A ship goes on water ships sail on, with no other ship on the tiles about it; it is new as a
shipyard launches it, at full strength with empty holds, and gets its name when a game of the map
starts. A land unit goes on ground soldiers walk on (open ground, roads, squares, ruins), one to a
tile, at full health. A trade cart goes on ground carts drive on (roads, squares, open ground) of its owner's land, empty and idle, at home in the city whose Kontor or market lies within two tiles, else in the owner's city on the island whose Kontor lies nearest, and named from the ship names when the game starts; one to a tile, and no more on an island than the game gives its owner there (one, or with the scenario's setting „Trade carts per island“ one for each of its Kontors and markets). Only the free trader sails the trader's ship, and he sails no other; one placed sails from Kontor to Kontor when the game starts, its goods empty, and the game sends more as the Kontors grow. A computer disbands its units on an island without a city of its own while it is at peace; the editor says so when one is placed there. Orders of other ships and units that name a ship or unit taken away are
forgotten with it.

Resources lie where a new game puts them, and nobody knows them at first:

| Resource | Where it goes |
|---|---|
| Iron ore, big vein | 240 t in any ore mountain. The ore mine digs it down to 120 t, only a deep mine (big mountain) digs the rest. |
| Iron ore, small vein | 80 t in any ore mountain. |
| Gold | 50 t in any ore mountain. |
| Treasure | 1000 gold under a tile of open ground; whoever builds on it finds it. |
| Deer | A spot in a forest where deer live, at most 8 on an island. |

A mountain holds one vein; a click anywhere on it puts the vein where the mines look for it. While the
page is open the map names the veins, treasures and deer of every island, an iron vein with its size.

## Cities

A building clicked on the map, outside the pages Terrain and Objects, shows its city's
buttons on the Selection page, each change one step of undo:

| Button | What it does |
|---|---|
| Name | Types a new name for the city, up to 40 characters, as a player may give it. |
| Stock | The city's trade goods with the tons in its warehouses: + and - change them by 10 t, with the right button by 1 t, up to the room its Kontor, markets and warehouses give (the game would lose what is above). |
| Trade | What the city's Kontor sells to and buys from other players' ships and the free trader, as its trade window in the game sets it. The list shows each trade good with what the Kontor does with it; a click on a good opens it: **Sell** or **Buy** (clicked again: not traded), the price per ton (from 300/1024 of the base price to the base price; + and - by 10 gold, with the right button by 1) and the tons the city keeps when selling or buys up to (by 10 t, with the right button by 1 t, up to its room). A player's Kontor trades in no more goods than its slots allow. A native village trades for goodwill instead of gold, so it has no prices; **Village goods** gives it the offer of a new game's villages again: tobacco goods in the north or spices in the south for sale, alcohol and cloth bought up to 10 t. A village founded in the editor starts with that offer. For any other city, **Trade nothing** switches all trade off. The pirates choose their offer anew during the game, so theirs holds only until then. |
| Owner | Gives the city with all its land and buildings to the next human or computer, or to the natives or the pirates where the map has them (the right button: the one before), as when a player takes a city over; one with a city on the island already is passed over. The neutral buildings, which have no Kontor, keep their owner. |

A selected ship has the button **Cargo**: a row for each hold it has in a game of the map (the
rule "Large ships" of the page "Rules", else the player's own setting for scenarios: the large
merchant ship 8 instead of 6, the large warship 6 instead of 8), with the ware in it (a click
shows the icons of all it can take, the right button takes the one before), and + and - for its tons, by
10 t, with the right button by 1 t, up to the 50 t a hold takes. A ware chosen for an empty hold
fills it. After the trade goods come the four land units of the castle (not on a trade cart): a
unit fills a hold at full health and lands where its ship unloads it in the game. Where the rule
"Troops on warships" lets a hold take two units of a type, + and - add and take away the second. A ship that
carries cannons has a row **Cannons** below the holds: + and - mount one more or one fewer, with
the right button as many as the ship takes or none. Each change is one step of undo.

**Move** takes the ship in hand: a left click puts it down on other water, a right click leaves it.
**Copy** does the same with another ship set up alike (owner, cargo, cannons, offer for sale, route),
which gets a name of its own when the game starts. **Owner** gives the ship with all on board to the
next human or computer, or to the natives or the pirates where the map has them (the right button:
the one before). The free trader's ship stays his; a trade cart, which belongs to its city, has none
of the three.

**Name** types a new name for the ship or trade cart, up to 40 characters, as its owner may give it
(a ship without one is named from the ship names when the game starts). **For sale** offers a
human's or computer's ship for sale from the start, as its owner offers it in the game; other
players, computers too, can buy it. A ship of the pirates or the natives can be offered too:
players buy it only while they are at peace with its owner (with the pirates after paying for
peace), and the pirates' ship is worth the price of the dearest ship a shipyard builds. The
pirates build new ships without it as they always do. **Price** below it sets what it costs, in steps of 10 % of the
ship type's price (- and +, from nothing to three times the price; the right button: the type's own
price again), as the price slider of the ship's window in the game.

Beside it, **Route** gives the ship or trade cart (select the cart on the map, as a ship) a trade route as its route window in the game
does: **Stop 1 of 8** (a cart: of 4) chooses the stop to change, **City** the city it goes to (a
ship's any city with a Kontor, a cart's only those of its island, its own or a foreign one it may
trade with, and only one it finds a way to; **No stop** empties it), and
below, for each ware the stop handles (as many as the ship has holds, at most eight), the ware,
whether the stop **loads** it until that much is on board or **unloads** up to that much, and the
tons (+ and - by 10 t, with the right button by 1 t). **Runs from the start** switches the route on:
the ship or cart sets off along it as soon as the game begins, from its first stop. Changed while
on, the route begins again from its first stop; without any stop it is off. Switched off, the ship
waits where it was placed. Each change is one step of undo. **Route** stays grey while there is no
city to go to: for a cart, while its island has no city with a Kontor.
In the game, a cart that finds no way to a stop of its route goes on to the next one; three rounds
like that warn its player as refused transfers do (Open1602).

## Players

**Players** lists the slots of the humans and computers, one row each (the free trader, the pirates
and the natives keep theirs and are not listed); a click on a value changes it, the right button
steps it back. Each change is one step of undo.

| Setting | What it does |
|---|---|
| Kind | Human or computer. |
| Colour | The player's colour; one another player has goes to it in exchange. |
| Starting money | The gold the player starts with: 1000 a click, 10 000 above 50 000; the right button takes it off again. **Type amount** (in the table the button "..." beside it) opens a field for the exact amount, to the gold: -99 000 (a debt) to 9 999 000. |
| Monuments, Arches | How many monuments and triumphal arches the player may build (0 to 9). |
| Buildings open from the start | How far the player's build menu is open when the game starts: **As in the game** (nothing beyond what the game opens itself), or up to the pioneers', settlers', citizens', merchants' or aristocrats' buildings, as if their inhabitants had already reached each step. Houses still go up only with the inhabitants they need; the triumphal arch and the monument still need their allowance (Monuments, Arches). A map whose players start with another choice of their own (a saved game, an original scenario) shows **Own choice**, and keeps it until a stage is chosen. |
| Name | A click on it renames the player; left empty, the game calls the player after its colour. |
| Faction | Shown only when a content package brings factions of the settlers' behaviour ([factions.md](modding/factions.md)): the slot's faction, the settlers or one of the packages'. The scenario keeps it, as `slot.<n>` of a package's scenario does. |
| Add, Remove | A computer player in the next slot (the fifth and those after it go behind the trader, the pirates and the natives), with the money of the first computer; a map without the free trader (a new one of open sea) gets him with it, as every new game has him, and a map saved without him gets him when it is opened; the last slot taken away again, as long as it owns no city, ship or soldier. One of the first four slots, which the trader, the pirates and the natives follow, stays empty in its place, as in a map of the original with fewer players; the next player added takes it again. |

A player without a city and a ship is out of the game (defeated) as soon as it starts: give a new player a ship or a Kontor on the
page **Place objects**.

The tab **Diplomacy** shows how the players stand with each other when the game starts, as a
table: the players down its left and, by their numbers, along its top. A click on a cell steps it
from war to peace, to peace with a trade treaty, to an alliance with one and back to war; the right
button goes the other way. A change applies to both sides, and clears what
the two remember of each other (tribute, trade, damage). A trade treaty and an alliance need peace; war ends them.
Allied computers start with some trust in each other and keep to the alliance or end it as in any game.
A game with the original's computer players has no alliances, so it starts with peace in their place.
The column **Team** (in a narrow window a button on the same page) puts a player into a fixed team, a
number a click steps through: the players of a team are allied for the whole game and at war with the
other teams, and their cells show that and cannot be changed. The original has no teams (the check
lists them), and with the original's computer players a game has none either. A map with teams starts
with them; played as "A fight to the death" the start dialog offers them first.
Adding a player keeps the relations of the others; the new one starts at peace with everyone.

The tab **Others** (in a narrow window the button "Other parties" on the page Players)
shows how each player starts towards the parties of their own behaviour, a column for each the
map has. A click steps a value, the right button goes back; each change clears what the two
remember of each other.

| Column | What it does |
|---|---|
| Natives | War, peace, or peace with trade at their villages, for every natives' slot. The natives trade only at peace, as in the game: a village that was attacked never trades with its attacker again. |
| Goodwill | Only with villages on the map: the natives' goodwill towards the player, the same in every village (0 to 5000; a new game starts at 200). The villages give goods for it, and it fades towards 49 over time. |
| Pirates | War, peace or lasting peace. The pirates make war and peace by their mood, so a peace holds as one the player bought at the start, and fades as that does; a lasting peace holds whatever their mood and their ships leave the player's alone, until the player attacks them (the original cannot have it: the check lists it). War forgets what the pirates liked about the player. |
| Trade at nests | Whether the player's ships may trade at the pirates' nests; they do at war too. |
| Trader calls | Whether the free trader calls at the player's Kontors: a scenario switch the original's scenario files have as well. |

The tab **Computers** (in a narrow window the button of that name on the page Players) sets when a
computer grows cross, as the original's editor does with the bounds of a computer's mood, and where
it founds its first city. Each threshold is off or a value; a click steps it from off through the
values and back to off, the right button the other way. A cross computer ends peace and treaties
sooner. The last column sets how strong a computer plays. Humans have none of these. Resting the mouse on a column's head, or on a first island, explains it
in a tooltip; so do **Start places at random** (Description) and **Make ship start place** (Markers).

| Column | What it does |
|---|---|
| Itself below level | Cross with everyone while its own best city is below a level: a class of inhabitants, or halfway to the next (Pioneers to Aristocrats). |
| Human above level | Cross with a human whose best city is beyond a level. |
| Itself below people | Cross with the humans while it has fewer inhabitants than this (50 to 10 000). |
| Human above people | Cross with a human who has more inhabitants than this. |
| First island | Where a computer that starts with ships but without a city founds its first one: **original** (it searches the islands in the order of their numbers, from one of the first sixteen at random, for one large enough that grows its first crop, so on a map of fixed islands it often takes the same one), **at random** (an island without a city drawn when the game starts, the medium and larger ones first, none another computer goes to unless it is a giant one), **large at random** (the same, drawn among the islands of the largest size free), or **Island n**, one of the map's islands (a click steps through them). The computer looks at that island first and founds its city there if it finds a site with room for it, even on an island the search would pass over; else it searches as always. It does so only for its first city, and not on an island that already has its city or one of a small rival. A giant island (20,000 tiles or more, with as much free land) is shared: several computers may found there, 150 tiles apart. A fixed island goes by its number, so it stays chosen when islands before it are taken out; one deleted shows "island gone", and the computer searches as always. This does not exist in the original. |
| Strength | How strong the computer plays: as the game (its difficulty) or one of the four difficulty levels, whatever the game's. The original has only the game's (the check lists it). |

The original's scenario files hold the same thresholds, so a scenario keeps them when it is
converted.

## Description

**Description** (menu Scenario) sets what the scenario list shows of the scenario: its name and
introduction in German and English, the difficulty in stars (0 to 5), the author and a version.
A click on a text opens a field to type it (Shift+Enter breaks a line in an introduction);
an empty text takes that language away. Without a
name the list shows the file's name, which still finds the scenario. Texts in other languages,
written by other tools, are kept. **The original's limits** switches the check of the original's
size, islands, players and buildings on or off. **Neutral buildings**, on a map that has them, makes
them hostile (the default: at war with every player, taken only by soldiers) or peaceful (at peace,
and taken without a fight by a city whose land comes to cover them; see
[the neutral buildings](modding/factions.md#the-neutral-buildings)). **Player picks the flag**
(off by default) shows the player the colour screen of the endless game, with the name the scenario gives its human offered, before the
scenario starts; the human takes the colour chosen, and the player who had it gets the human's.
**Start places at random** (off by default; this does not exist in the original) makes the players
who start with ships but without a city (humans and computers alike) draw their start places when
the game starts: each takes one place of the map at random, its ships going there together, as they
lie to each other. The places are where the first ship of each of these players lies, and every
point marker made a ship start place (page Markers), so that more places than players give more
variety. With at least as many such markers as these players, the markers alone are the places: the
author sets every one. A ship whose tile there is land or lies beside another ship goes to the nearest free water.
The row shows how many places there are for how many players; the check list warns when there are
fewer than two. A game saved of the scenario keeps the places it drew. Every start of the scenario, also after a restart from the scenario list or a test from the editor, draws anew; so do the computers' choices, such as a first island **at random**.

The introduction is the page shown before the scenario starts; the missions' own texts are set
under Goals.

**Packages** lists the content packages the scenario needs, with their versions and whether each is
installed here: those turned on when the map was made or opened (a saved map keeps them, section
`PACK`). A package that is missing is also a line of the check list. To make the scenario with
other packages, turn them on or off under Mods in the main menu and open the map again.

## Saving into a package

**Save to a package** (menu File, or in the dialog Description) saves the scenario as one of a
content package's own ([scenarios.md](modding/scenarios.md)): the map goes to
`mods/<package>/maps/<name>.o1602`, and the table `[<name>]` of the package's `scenarios.toml` gets
the map's file, the stars and the name and introduction in each language of the description. The
rest of `scenarios.toml` stays as it was: its comments, its order and the table's other keys (goals,
money, slots, a script). A `scenarios.toml` that cannot be read is not written over; the map is not
saved then either. The name is made of lower case letters, digits and `_`; it makes the scenario's
id `<package>:<name>`. Only a package that is a folder can be saved into, not a zip archive.

After that, **Save** writes the map and its table there again. **Open** lists the maps in the
packages' folders `maps` under their package's name; one opened from there is saved back into its
package. The scenario list of the main menu shows the new scenario at once.

**Campaign** (menu Scenario) puts a package's scenario into one of the package's campaigns
([scenarios.md](modding/scenarios.md#campaigns)): it lists the package's campaigns with their parts
and adds the map as the next part (`part.<n>` in `campaigns.toml`), up to five. A new campaign gets
a name of lower case letters, digits and `_`, and the scenario's German and English names with
"(Kampagne)" and "(campaign)" added, so the list tells the two apart, until the file gives others. **Take out** removes the map again while it is the last part and not the only one.
**Order** sets whether the parts open in turn, each won part opening the next, or are all open
from the start (`parts.free`).
The file's other tables, keys and comments stay as they are. It works once the map is saved into
the package.

## Markers

**Set markers** (the last tool, M) shows the scenario's markers on the map and lists them in the
column: named points and areas the scenario's script finds by their names (`game.marker`,
[scripts.md](modding/scripts.md)). A click on the open map sets a point, a drag an area; a click on
a marker, or on its row, selects it. A new marker is named `marker_1`, `marker_2`, ...; **Rename**
gives it a name of lower case letters, digits and `_`, **Delete** takes it away. **Make ship start
place** renames a point `ship_start_1`, `ship_start_2`, ...: every point whose name begins with
`ship_start` is a further start place for **Start places at random** (Description). Each is a step
of undo.

## Script

**Script** (menu Scenario) gives the scenario a Lua script of its own, saved with it, which runs in
the game like a package's script ([scripts.md](modding/scripts.md)), after the packages'. **Load**
lists the `.lua` files in the folder `scripts` in Open1602's user data folder; **Reload** reads the
file loaded last again after it was changed elsewhere (the scenario keeps where it came from, so
this works after it is opened again); **Remove** takes the script away. The dialog
shows the script's size and its first syntax error with the line; an error while the game runs is
shown in the status line with its line, as for a package's script. Test play runs the script too.

## Rules

**Rules** (menu Scenario) sets the game settings the scenario is made for, the same ones the start dialog offers
for a scenario: disasters, construction, ships and trade, limits, opponents, and the bugs of the
original. **The player's rules** leaves them to the player, as for any scenario; a click switches
to **The map's own rules**, which begin from those the player last started a scenario with. **As
original** sets every one as in the original, **Open1602** as Open1602 has them. Each setting goes
to its next value with the left button and back with the right one; one that does not matter with
the others as they are is greyed out. The settings stand in two columns, each beside its name. Each change is one step of undo.

The editor places fields by these settings too: with **Barren patches** on "Fertile" every tile takes a
field its island grows fully, and the ground view (Ctrl+B) shows all ground green. Without rules of the
map's own, the player's count.

When a player starts the scenario, the start dialog begins from its own rules; the player can still
change them, and they are not kept as the player's own for the next scenario.

### Random elements

On a map with a world plan, **Random elements** lists what the plan spreads at random when a game
starts: the native villages of the north and the south, iron (small and large veins), gold, the
treasures, and the islands fertile for each crop. Each entry reads "x at random, y fixed": x is
what the plan places at the start, y what the map already has in place. The left button adds one
to the random ones, the right button takes one away; each change is one step of undo.

**Dice preview** makes the islands as one start of a game makes them and shows them on the map.
**Roll again** makes another start, **Back to the plan** brings the plan back. The preview is never
saved and cannot be edited; undo, save and the other pages wait until the plan is back.

## Goals

**Goals** (menu Scenario) sets the scenario's missions. A mission is a set of goals that must all
hold at the same time, and up to two loss conditions; each human or computer holds one mission or
none, and several players can hold the same one. The tabs at the top choose the mission, **+** adds
one (up to 16), **-** takes the one shown away. Below them, a switch for each player says who holds
it; **Change text** types the text the player reads about the mission (Shift+Enter breaks a line).

| Goal | What it asks for |
|---|---|
| Number of cities | At least so many cities. |
| Inhabitants in all | At least so many inhabitants in all own cities together. |
| Balance, Trade balance | At least so much per minute (0 counts: no loss). |
| Opponents defeated | At least so many opponents out of the game. |
| Defeat player | That player out of the game; natives when their last village is destroyed by the mission's holder. |
| Build a castle, Build a cathedral | One built. |
| Good 1 and 2 in stock, Amount | So many tons of the good in the warehouses of all own cities. |
| All islands with 1 and 2 | Every island fertile for the crop, or with iron ore or gold, settled, with no human or computer opponent on it. |
| City 1 to 3, Every city | A city (or every own city) with so many inhabitants, of whom so many from a level up. The three cities are distinct ones. |
| Target player, City of the target player | A city of that player (or of any opponent) so large. |
| Lost: city below, Lost: cities below | The mission is lost when no city of the target player stays that large, or the target player keeps fewer cities. |
| Computers win too | Computers holding the mission can win by it too. |
| Message on winning | The message and its video for the winner: "Mission accomplished", or the multiplayer win in the winner's colour. |

Each value goes on with the left button and back with the right one, through **Off**; a detail
that does not matter as the rest is set is greyed out. Each change is one step of undo. A mission
without any goal never ends the game, as an endless game.

**Check** lists what the missions cannot meet or meet at once before the game starts: a mission
nobody holds, a human without one while others have one, an island goal no island can meet (it
counts as met at once), a good or a player that is not in the game, more opponents to defeat than
there are, a target player who starts without the cities the loss conditions ask for.

## Keys

| Key | What it does |
|---|---|
| Ctrl+N | New map |
| Ctrl+O | Open |
| Ctrl+S | Save |
| Ctrl+Shift+S | Save as |
| Ctrl+Z | Undo |
| Ctrl+Y, Ctrl+Shift+Z | Redo |
| V | Select |
| I | Island |
| H | Placeholder |
| L | Draw land |
| O | Draw water |
| K | Tidy coast |
| P | Brush for terrain pieces |
| Z | Random fill |
| F | Fill |
| Shift+F | Replace |
| C | Pipette |
| B | Select an area to copy |
| Ctrl+V | Paste |
| G | Place buildings |
| T | Place a building template |
| Shift+S | Place ships |
| U | Place land units |
| Shift+R | Place resources |
| Shift+G | Paint territory |
| X | Remove |
| M | Set markers |
| R | Turn the piece or object in hand |
| + and -, Ctrl and the mouse wheel | Larger and smaller brush |
| Right button dragged | Land, Water, the brush and Random fill draw the other way (water for land); Paint territory paints the other way than the left button |
| Right click | Puts back what is in hand (an island being placed, an object) |
| Shift and Build dragged | Places along a straight row |
| Ctrl and a wall dragged | Builds the wall on every beach tile of the owner in the rectangle |
| F5 | Test play; in the test game F5 leads back |
| Ctrl+F | Find an island, a city or a ship |
| Ctrl+1 to Ctrl+0 | Keeps the view as a bookmark (for this session) |
| 1 to 0 | Goes to the bookmark |
| F1 | The keys |
| Escape | Closes a menu, or goes back from a page of the column |

The view's keys are those of the game (WASD and the arrows, Q and E, Page Up and Page Down, F12 for a
screenshot, F11 for the full screen). F1 shows the keys the editor knows. All of them can be changed
in `keys.cfg`; the editor's are in the context `editor`.

## Find

**Find** (menu Edit, Ctrl+F) lists, while a name is typed, the islands (by their number), the
cities and the ships whose names hold it. A click on one, or Enter for the first, moves the view
there and selects it.

## Test play

**Test play** (menu File, F5) starts a game of the map as it is now, as the scenario list would
start it from its file: with the scenario's rules (else the player's), its random elements rolled, the missions held
as set. Nothing has to be saved first. In the test game F5 (the quick save's key) leads back to
the editor as it was: the same map, its undo and the same view. The main menu's **Editor** leads
back too, also after another game was loaded meanwhile. The test game is not saved automatically, and ending it in the game's menu leads back to the editor without keeping it as `lastgame`. Test play needs a human player.

**Save map as picture** (menu File) writes the map as a PNG into the screenshots folder: two pixels a tile, in the colours of the new game's preview, with the players' starts as white squares. **Shift+F12** saves it as the game draws it, in high resolution ([playing.md](playing.md#running)).

## Saved games

**Open** also lists the saved games of the game's save list (**Saved games**; not the last game,
which is never saved into by hand). A saved game opens with its running state: the cities, ships
and soldiers, the time and the money as they were. It is changed with the same tools as a
scenario, except what the running game holds fixed (the terrain, the map's size, islands that
are in use). **Save** writes it back to its slot as a saved game; the game goes on from there
when it is loaded. Saved by the editor, the game is marked as edited (section `EDTD`): the save
lists say so, and the game enters no high score list, also after it is saved again in the game.
A test game counts for no high score list either. **Save as** makes a scenario of it instead.

## Recovery

A minute after a change, and before every test game, the editor keeps a copy of the map in the
user's data folder (`editor-recovery.o1602`). It goes once the map is saved or its changes are
discarded. If the editor ended without either (a crash, a power cut), the next time the editor is
opened from the main menu it offers the copy. A recovered map counts as not saved until it is.

## Files

The editor always saves Open1602's own format. It never writes a file of the original: a scenario of
the game that was opened is saved as an own scenario. This format is also what makes extended
scenarios possible: it knows none of the original's limits (map size, islands, players, ships, land
units, towers, packages, scripts), and an island may hold up to 31 cities instead of 7. The editor
places as many as an island holds; in the game, the setting **Cities per island** (the scenario's own
rules, else the player's) decides how many may be founded. A scenario that keeps to the original's
limits shows what goes beyond them in the check list. The game's installation is never written to;
a package's folder only when the map is saved into it.
