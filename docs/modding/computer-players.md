# Computer players

The computer players build the production chains of the packages' goods without a file of their
own: what they build comes from the building table and the classes' needs. In which order each stage
of a city builds is a package's `computers.toml`; what they get from nowhere is a value of
`balance.toml`
([ADR 0007](../architecture/0007-extensibility-and-modding.md) section 3, item 5 of
[open-work.md](open-work.md), MD-4).

**Status:** Part 1 done on 2026-10-31: the producers of a package's goods that a class needs, down
to their farms and to the original's raw materials. Part 2 done on 2026-10-31: what they get from
nowhere, as values of `balance.toml`. Part 3 done on 2026-10-31: the stage orders, with the public
buildings, as data (`computers.toml`). Part 6 done on 2026-11-03: the original's producers
(`[producer.<name>]`): which building each builds, how often it tries, the crop and the producer it
needs first, how a stage goes on without it and which buildings count as it.

## What the computers build

A good of a package ([goods.md](goods.md)) that a class of inhabitants needs
([classes.md](classes.md)) gets a producer: the first building in the table that makes it and that
the computers can place:

| The producer | Placed as | Its raw material |
|---|---|---|
| a workshop (`HANDWERK`), any footprint | a workshop beside a road near the Kontor or a market | nothing, a good of the original or a good of a package |
| a plantation (`PLANTAGE`) of 2 x 2 tiles | a farm with its fields | a crop of the original (`anno1602:45` to `anno1602:51`): the island must grow it |
| a pasture (`WEIDETIER`) of 2 x 2 tiles | a farm with its grass | grass (`anno1602:52`) |

The raw material of a workshop that is a package's good gets its producer the same way, and so on
down the chain. A workshop that uses a good of the original waits for the original's producer of it
and asks for one when the city has none (the tools of a package's workshop bring a toolsmith). A
chain that comes round to itself (`a` from `b`, `b` from `a`) does not wait for itself: the first of
its producers is built without its raw material.

Mines, fisheries, hunters and farms of another size are not built for a package's good; the good
then has to come by trade. Only the first raw material (`raw`) is followed, not the second (`raw2`).

A workshop goes where it scores best: near a market or the Kontor and its raw material, away from
the coast and the fields. The original takes only a site that scores above nothing, so in a full
town or on a small island it may find none however much room there is. An improved computer takes
any free site by a road in a market's reach for its smelter, toolsmith and sword smith, after every
site that scores; houses and the other workshops keep the original's rule.

## How many

A city wants as many producers of a good as its inhabitants use of it, together with what the
producers that use the good take, at full rate: a producer that makes 1 t every 20 s (3 t a minute)
serves 3 t of the inhabitants' needs a minute. At most eight producers of a good per city. The
values come from the building's `Prodmenge`, `Rohmenge` and `Interval` ([values.md](values.md)) and
the class's `need` ([classes.md](classes.md)).

## When

A city asks for these producers after each list of its stage, once the
original's buildings of the list are there or cannot be built: a producer is planned when the city
can pay for it (a farm also for its fields) and has unlocked it. As with the original's buildings, a
site that cannot be found is tried again a few times, then the city waits until land on its island
becomes free or it starts anew.

The computers count the producers of a package's goods in slots after the original's 55 (section
`AIST` of the savegame, version 5), at most 150 producers; a game of the original has no such
slots, and its computers play as before. Version 6 holds the "covered" flags of the public
buildings of a kind of their own beyond the 32nd bit; the writer takes it only when a city has one.

## When a city moves on

A computer's city goes through its stages ([in which order](#in-which-order)) by its inhabitants,
the computer's gold and the free land of its island: a city just founded becomes the pioneers' with
two inhabitants, the settlers' with 22, and so on. These numbers are values of `balance.toml`'s
table `[computer_stages]` ([balance.md](balance.md#the-values)), with the original's as defaults:

```toml
# mods/eager/balance.toml: computers that hurry on to the merchants.
[computer_stages]
merchants_citizens = 200
merchants_rich_money = 15000
```

The same table holds the rest of a stage's numbers: when a city just founded becomes a colony or is
given up, how many farms and fields a colony lays out, when the settlers start on workshops and
luxury, and the luxury goods in stock and Kontor levels the later stages wait for. A game keeps them
(savegame `BALA` version 3, version 4 for those from `colony_buildings` on).

The gold the stages ask for is what the original's computers hoard with the money they get from
nowhere. Improved computers (not `classic_ai`) live from what they earn and move on with a share of
it, `rival_money_percent` (25 by default): a city that waits for 8001 gold moves on with 2000. The
share also counts for the build orders that wait for 4000, 5000 or 8000 gold. A game keeps it with
its other balance values (savegame `BALA` version 6).
An improved computer's main city whose houses have risen to half the citizens of
`citizens2_citizens` already moves on to the citizens' stage while it earns gold, with a quarter of
that share in hand, without waiting for a luxury good in store or a colony first. While it earns
gold with its trade (purchases count against it) and its food suffices, its home city grows its
houses with its land at every stage, as long as its houses move up
to the next class, and it builds them with a quarter of the original's 1000 gold in hand.

The home city of an improved computer grows from 1000 tiles of free land on (others from 2000), and
it keeps its supply in step with its houses:

- **Growth.** It builds houses beyond its order only while its cities earn more than they cost
  (with trade and without), its own food comes in with a quarter to spare, and every class living
  in it is content (100 of 128). The same holds once its order is through. A settler without
  cloth or a citizen without alcohol turns discontent, and the houses fall back to a class that
  pays a fraction.
- **Food and cloth.** While its own food falls short of what its people eat (by a quarter while it
  is to grow) and the stock is under 40 t, it plans the food producer that pays best; while its
  cloth falls short and runs out, another sheep farm (cotton where it grows fully), as long as the
  weaving keeps up with the farms. Short of gold (under 500) it does so only where its own supply
  covers less than four fifths.
- **Costly public buildings.** A church, a bath or a college (1000 gold and more) waits while a
  discontent class lacks one of its goods: the gold goes to the goods first.
- **The first yard.** While it wants another ship and has none, its houses wait until the gold
  covers the small yard and 250 more.

## Taxes

The original's computers keep every class at the normal tax rate. Improved computers set the taxes
as a player does: each class pays as much as it bears while it stays fully content, with a step to
spare, so that its houses go on growing. A class short of goods pays less while the computer has
4000 gold or more. A computer almost out of gold and earning less than it spends raises the taxes
of every class to where its inhabitants are just content enough to stay.

## In which order

Each stage of a city (task 5) goes through its lists of what it needs, in
order, and stops at the first entry that finds something to do. A package's `computers.toml` gives
a list anew (`order`) or adds entries after it (`append`); a list it does not name stays the
original's, and a later package changes what an earlier one gave:

```toml
# mods/pepper/computers.toml: the settlers build their pepper mills early, and no chapel
[settlers]
order = "market 0, woodcutter 2, pepper:pepper 2, sheep 2, weaving_hut 1, fisher 2, houses 18, quarry 1, stonemason 1, houses 24"

# the aristocrats also want a theatre without 8000 gold
[aristocrats]
append = "theatre 1"
```

The lists and when a stage goes through them:

| List | Stage |
|---|---|
| `founded` | a city just founded |
| `colony`, then `colony_materials` | a colony (between them its farms by the island's crops) |
| `pioneers`, `settlers` | the home city's first two stages |
| `second`, `second_luxury`, `second_farming` | a second city: first, then with luxury crops, else farming |
| `main`, then `main_rich` | the main city (`main_rich` holds only with 4000 gold, its entries say so) |
| `main2`, `citizens`, `citizens2`, `citizens_small` | the main city on to the citizens; `citizens_small` with little land |
| `merchants`, `merchants_luxury`, `merchants_tail` | the merchants; `merchants_luxury` once their luxury goods are in stock |
| `merchants2`, `merchants2_tail` | the second stage of merchants |
| `merchants_small`, `merchants_small_tail` | merchants with little land, who stay there |
| `aristocrats`, `aristocrats2` | the aristocrats |

An order is a string of entries separated by commas; an entry is a name, its number and its
conditions, separated by spaces:

| Entry | Builds |
|---|---|
| `woodcutter n`, `hunter`, `grain_farm`, `mill`, `bakery`, `quarry`, `stonemason`, `cotton`, `weaving_hut`, `weaving_mill`, `wine`, `spices`, `cocoa`, `cattle`, `butcher`, `tobacco`, `tobacco_goods`, `iron_mine`, `smelter`, `toolsmith`, `tailor`, `sheep`, `sugar`, `rum`, `fisher`, `swords`, `muskets`, `cannons`, `gold_mine`, `goldsmith` | producers until the city has `n` (the original's Needs: a weaving hut becomes a weaving mill and sheep cotton where cotton grows fully) |
| `chapel n`, `tavern`, `school`, `doctor`, `gallows`, `fire_brigade`, `church`, `bath_house`, `college`, `theatre` | public buildings until the city has `n`; with `covered` also where houses lack its service (the chapel, the gallows and the fire brigade always look) |
| `<package>:<good> n` | producers of a package's good until the city has `n`, if the computers build any ([below](#what-the-computers-build): a class needs it or a producer uses it) |
| `market n` | markets until the land reaches its houses (`n`: the original's parameter, 0 or 1) |
| `houses n` | houses until the city has `n` |
| `kontor n` | the Kontor up to level `n` (1 to 4) |
| `tower n` | towers until the city has `n` |
| `storehouse n` | storehouses of packages (`storehouse` in [own-buildings.md](own-buildings.md)) until the city has `n`, and their steps up ([below](#storehouses)) |
| `luxury n` | `n` fields of luxury crops; with `one_crop` of one crop only |
| `colony_luxury n` | a colony's luxury fields: one per `n` tiles of its land |
| `colony n` | a new colony (`n`: the original's mode, 1 to 4) |
| `castle`, `monument`, `shipyard` | one of them |
| `processing`, `iron_tools`, `weapons` | the workshops of the raw materials the city has; iron and tools; weapons |
| `roads_if_mason` | stone roads once the city has a stonemason |

Numbers go up to 1000, an order has at most 64 entries. A condition on the money of the computer:
`gold_4000`, `gold_5000` or `gold_8000` after an entry tries it only with as much gold, `never` not
at all; `covered` and `one_crop` take the same endings (`covered_4000`: also where covered, with
4000 gold). An entry that cannot be read is passed over with a warning that names the file and the
line, the rest of the order is kept.

A game keeps the orders that differ from the original's (section `AIOR` of the savegame), so it
plays with them whatever the packages installed later say.

<a id="storehouses"></a>**Storehouses.** The original's orders name no storehouse, so a package that adds one names it in the
lists of the stages that are to build it:

```toml
# mods/stores/computers.toml: the main city builds one storehouse, the merchants a second
[main]
append = "storehouse 1"
[merchants]
append = "storehouse 2"
```

The computer builds one once a good fills three quarters of the city's room, and only when it can
pay for it and keep 2000 gold: an entry never makes the city wait. It takes the first storehouse of
the building table that is unlocked, and sets it by a road near a market, outside the houses' land
where it can. The next step of a standing storehouse (`upgrade_of`) comes before another one and
needs no entry of its own; the entry's list has to be one of the city's stage at that time.

**The first colony.** One more list is no stage: `first_crops`, the crop the island of a computer's
first colony has to grow. The computer of player `p` takes entry `p` modulo their number; without
entries it takes any island. Its entries are `crop_ore` (an island with ore), `crop_tobacco`,
`crop_spices`, `crop_sugar`, `crop_cotton`, `crop_wine` and `crop_cocoa`, without numbers or
conditions; the original's list is `crop_ore, crop_spices, crop_tobacco, crop_wine`. A crop in
another list or something else in this one is passed over with a warning.

```toml
# mods/sweet/computers.toml: every computer founds its first colony on sugar or cocoa
[first_crops]
order = "crop_sugar, crop_cocoa"
```

**Large islands.** The numbers of an order were made for the original's islands, where no city
has 2000 tiles of free land. Once a stage's orders have nothing more to do, a city past the settlers
(the lists from `second` and `main` on) with more than 2000 tiles of free land on its island goes
through them again with the numbers of its `houses`, producers, public buildings, `luxury`, `tower`
and package entries multiplied by its land / 1000, up to eight times, rounded up; houses beyond the
order's own number only while at most an eighth of the city's houses hold pioneers, so that the city
moves up before it spreads. A colony does the same with its caps on luxury fields and farms. So a
computer fills an island of 3000 free tiles with up to three times as many houses and the farms and
workshops to feed them. On the original's large islands a city at the aristocrats' last stage that
earns at least 50 gold a minute more than it pays grows the same way from 1000 tiles of free land,
once there is no next stage its growing could hold up. The original's computer players (`Rules::bugs.classic_ai`, `--ai classic`) keep the plain numbers.

**More cities.** The original's computers found further cities only for a plantation crop that no
computer's island grows fully, and never more than four. With the setting "Cities of computers"
scaled (`computer_cities`, Open1602's default) the limit is the world's islands of more than the
smallest size for each human and computer player who plays, at least four and at most 6, 8, 10 or 12
by the difficulty (easy to hard). Beyond the crops, a computer settles a further island for room to
grow once one of its cities reached the citizens, it has 20 000 gold and earns at least 100 gold a
minute per city more than it pays (an improved computer: once its budget carries a colony that
brings nothing, see the budget below), its home city's orders are done, and ten minutes have passed since
its last settlement (or failed search). Its fleet grows with its cities up to that limit instead of
four. "4, as in the original" keeps the original's way.

**Following what the inhabitants need.** Open1602's computers fit their economy to their cities:

- *Food first.* A city with less than 20 t of food whose own producers make less than its
  inhabitants eat plus an eighth (what the producers made in their statistics window, half the full
  rate for one that has run less than a minute) builds no new houses and plans a food producer
  before its order. It takes the way that brings the most food for the gold it costs to run: a
  fisher; a butcher or bakery, which costs only its own upkeep where the city's pastures or mills
  have food for one more, else a new chain with its two pastures, or its two mills and four grain
  farms where grain grows. What a building makes counts as what the city's own buildings of its
  kind make, so a fisher by a sea with few fish loses to a pasture. Each way counts for less the
  more of its kind the city has (four of them halve it), and one of the ways at least two thirds as
  good as the best is taken at random, so cities build a mix rather than one kind only. So a city
  feeds itself from its own land before it waits for food from a far island. A kind whose buildings
  make nothing on the island (a fisher by a sea without fish) is not chosen. A city with no way to
  more food (its farms not yet open to it) builds houses all the same while its stock feeds every
  house, full, for 15 minutes.
- *A fisher from the start.* On an island with fish, a computer sets its Kontor where a fishing hut
  within 6 tiles finds more than 13 shoals and no other hut; where no beach has that much fish, any
  site will do. When no road's end leads to fish (a town's first roads run inland), the fishing hut
  gets a road of up to 12 tiles from the city's roads or Kontor to the nearest beach with fish
  (the city's first hut only; later ones wait for the roads).
- *Workshops by their raw material.* A workshop whose producer waits for another (`after`, such as
  a weaving hut for sheep, or a mill for grain) is built only as often as that other's producers keep
  busy: one for every two (rounded up; two stonemasons for each quarry), and one more while the city
  has 20 t of the raw material in stock.
- *No goods for nobody.* No further producer of a good that fills three quarters of the city's
  room, and an order's producers grow with the land (above) only while the city has less than 20 t
  of their good.
- *A main city stays one.* A city with more than 2000 tiles of free land does not become a second
  city when another city of the computer has more land, and a second city with that much land moves
  on to the main city's orders. The original makes the city with less land a second city that grows
  goods for the other, which on large islands far apart left the first city short of food while its
  land lay empty. A colony's pastures are no longer built for a home city with that much land.
- *A colony with room is settled.* An improved rival's city founded with more than 2000 tiles of
  free land gets houses however many cities the computer has. The original makes every city it
  founds beside two cities with people (or beside one of 1200) a colony without houses, for good,
  so that from its third city on its colonies only grew goods and their land lay empty. A city with
  less land stays such a colony, as in the original.
- *Pulling down what the city has no use for.* The maintenance sweep pulls down a producer that is
  switched off or out of raw material when the city has no use for it: a workshop more than one
  above what the producers of its raw material keep busy (above) while none of that is in store. A
  producer switched off because its good fills the warehouse stays standing, switched off: the city
  asks for it again as soon as the stock goes down, and for more of it as it grows.
  It does so only when that pays by the game's refund on demolition: what the building costs to keep
  while switched off over an hour and what the refund gives back must reach half of what building it
  again would cost (its gold and its materials at about the trader's prices), a quarter where the
  city has more than twice what it can use. Without refund only buildings that cost enough to keep
  while switched off go, and the more so the more of them are too many.
- *Moving farms that lack room.* A farm or plantation (not a woodcutter) with a road but too
  little room for its fields is moved, as the game's setting for moving buildings allows, when the
  city plans its next building: to the best site its farm task finds, where its fields are planted.
  Where moving costs as a new building, only when the city can afford that. Where moving is off, the
  city cannot afford it or no site is found, it is pulled down as by the original's computers, which
  then build a new one.

**Towns.** Open1602's computers also lay out their towns with more care:

- *A town zone.* A new city builds its first 12 houses as in the original, next to its market, so
  that it reaches the settlers in time. From then on it plans a disc for its houses about the market
  nearest its Kontor, as large as the free and town land the houses there are and a dozen more need,
  with their roads and public buildings. Houses go into the zone, the nearer its middle the better;
  a house outside it is built only where the zone has no site left. Farms, plantations, pastures and
  grain farms go outside it, workshops at its edge or outside. A further market in the zone that
  claims little new land keeps 12 tiles from the others instead of 8, so that the house land is not
  taken up by markets. The zone follows from the island's tiles alone, so it is the same after a
  game is loaded.
- *A style of its own.* Each computer draws a number at random once per game (kept in the
  savegame, section `AIST` version 8). From it and the island each city takes how much room a house
  wants (dense or spacious towns), how far inland of the first market the zone's middle lies, the
  length of the roads that open new blocks (roads every 8 to 10 tiles) and how far fields keep beyond
  the zone. So two computers' towns, and the same computer's towns in two games, look different;
  the style has nothing to do with a computer's colour.
- *Fields at the edge of the town.* A farm, plantation, pasture or grain farm counts against its site
  the houses and public buildings within five tiles of it and a market within seven, so that fields
  go to the edge of the markets' reach and the middle stays for houses. Where no other site is left,
  the farm still goes into the town.
- *Public buildings amid the houses.* Of two sites for a chapel, tavern or another public building
  that serve as many houses without it, the one with more houses in its reach wins, so that the
  building stands in the middle of the town, where it also serves the houses built later; and a
  small random part makes towns differ from one another. In test games of three hours the towns
  reached the next stage sooner and had about a tenth more inhabitants.

The original's computer players keep the original's ways.

## The producers

Each producer an order names (`woodcutter` to `goldsmith`) is one of the original's Needs: a
building, how often a stage tries to place it, the crop its island must grow, the producer of its
raw material the city must have first and how the stage goes on when it is not built. A table
`[producer.<name>]` of `computers.toml` changes these; a field it leaves out stays the original's,
and a later package changes the fields an earlier one gave:

```toml
# mods/bread/computers.toml: the computers bake in a package's bakery, three tries a stage, and
# count the original's bakery as theirs too
[producer.bakery]
building = "bread:stone_oven"
attempts = 3
after = "mill"
counts = "anno1602:bakery"
```

| Field | Value | Meaning |
|---|---|---|
| `building` | `anno1602:<name or number>` or `<package>:<name>` ([own-buildings.md](own-buildings.md)) | the building it builds, placed as the producer's own is (a fisher's at the coast, a mine's on its deposit); without it the original's (for most producers the first building that makes its good from its raw material) |
| `attempts` | 1 to 255 | how often a stage tries to place it before it goes on (the original: 2, quarry, stonemason and gold mine 1) |
| `fertile` | `grain`, `tobacco`, `spices`, `sugar`, `cotton`, `wine`, `cocoa` or `""` | the crop the city's island must grow; `""` none |
| `after` | another producer, or `""` | the producer the city must have first: the original's workshops wait for their farms (`weaving_hut` for `sheep`, `butcher` for `cattle`, `bakery` for `mill`, the iron workshops for `smelter`, ...); `""` none |
| `wait` | `none`, `money`, `unlock` or `placed` | how the stage goes on without it: `none` goes on to the next entry when the producer is locked or too dear; `money` waits while the money lacks; `unlock` also while it is locked; `placed` also goes on when it found no place (the original's types A to D) |
| `counts` | a list of up to 16 buildings | buildings the city counts as this producer besides its own, such as a package's second bakery |

A `building` should be one the stage that orders it can build: a building that is still locked
there is never built, and a city whose next stage waits for that producer stays where it is (a
weaving hut replaced by the tailor, locked for settlers, keeps the computers at the settlers).

The survey counts a production building as the producer whose `building` or `counts` names it,
before it looks at its good and raw material. A field that cannot be read or an unknown producer is
passed over with a warning that names the file and the line.

The rules of single producers are fields of their slots (below). A game keeps the changed
producers (section `AIPR` of the savegame).

## The slots

A computer's city keeps what it has in slots: one for each producer an order names, for each public
building, for its Kontor, market, houses, towers and castle, and the counters `food` and `alcohol`
that its stages look at. A package's `slots.toml` changes the rules of a slot or removes it; a table
names the slot by its name in the orders, a field it leaves out stays as it was:

```toml
# mods/rome/slots.toml: no weaving mill, olive oil counts as food, a church needs 20 houses
[weaving_mill]
remove = true

[food]
counts = "rome:oil"

[church]
min_houses = 20

# two stonemasons for each quarry at most, three with the original's rule
[stonemason]
process_max = 3
```

`remove = true` removes a producer, a tower or a public building: the computers neither build nor
count it, the orders that name it go on to their next entry, and the rules of other slots that name
it are dropped (a producer that waited for it waits for none). A removed slot keeps its number, so
the orders can still name it; a later table cannot change it.

| Field | Slots | Meaning |
|---|---|---|
| `counts` | `food`, `alcohol` | a list of up to 16 goods (`<package>:<name>` or `anno1602:<name>`) whose producers count as the city's food or alcohol producers besides the original's |
| `min_houses` | public buildings | how many houses a site must reach that lack its service (the original: chapel 3, fire brigade 6, tavern, school, doctor and bath house 8, college, theatre and gallows 10, church 16) |
| `roads_on_fail` | public buildings | `true`: the computer lays roads where it found no site |
| `instead`, `instead_crop`, `instead_unlocked` | producers | build producer `instead` where the crop `instead_crop` (grain, tobacco, spices, sugar, cotton, wine, cocoa) grows fully, once the building of `instead_unlocked` is unlocked (without it: at once); the original: `cotton` for `sheep`, `weaving_mill` for `weaving_hut`; `instead = ""` none |
| `single_below_stock`, `single_below_users` | producers | at most one unless the city has as many tons of its raw material and as many producers that wait for it (`after`); the original's smelter: 30 and 3; 0 no limit |
| `raw_stock` | producers | built only while the city has more tons of its raw material (the original's goldsmith: 1); 0 no test |
| `process_from`, `process_per`, `process_round_up`, `process_rank` | producers | the order `processing` builds one for every `process_per` producers of `process_from`, rounded down or up, in the order of their ranks (1 first; 0 not in it); the original: mill, bakery, weaving hut, weaving mill, butcher, tobacco goods, rum, stonemason |
| `process_max` | producers | at most so many for each producer of `process_from` (the original's stonemason: 2); 0 no limit |
| `subsidy_ware`, `subsidy_tons`, `subsidy_above` | producers | a city of 50 citizens and above gets `subsidy_tons` of the good while it has less than 3 t and more than `subsidy_above` of these producers (the original: a ton of spices, tobacco, alcohol, sugar, wool and cocoa above 3 farms, 4 t of ore above none); `subsidy_ware = ""` none |
| `subsidy_class`, `subsidy_people` | producers | the subsidy only with as many inhabitants of this class and above (`anno1602:pioneers` to `anno1602:aristocrats`; the original's cocoa: 100 merchants); 0 no test |

### Public buildings of a kind of their own

A table with a name of its own and `kind = "public"` adds a public building the computers plan: a
building of a package with a service of its own (`service = true` in
[own-buildings.md](own-buildings.md)), at most 50 in a game. The orders name it by the table's name
(`court 1 covered`) once the slots are read; packages read their `slots.toml` before any
`computers.toml`.

```toml
# mods/rome/slots.toml: the computers build courts where 8 houses lack one
[court]
kind = "public"
building = "rome:court"
min_houses = 8          # the default
roads_on_fail = true    # the default

# mods/rome/computers.toml
[citizens]
append = "court 1 covered"
```

A new house that lacks its service asks for it again, as for the chapel, school, tavern and doctor.

What stays in the code: the mines look for their deposits, and the Kontor, market, houses, shipyard,
towers and castle are counted by their kind of building. The producers of packages' goods
([goods.md](goods.md)) are derived from the building table and count in slots after the original's.
A field that cannot be read or an unknown slot is passed over with a warning that names the file and
the line. A game keeps the changed slots (section `SLOT` of the savegame).

## Armies and castles

The original's computers arm only against the human players: an army half again as strong as the
strongest human one (more on harder levels), and a castle only while they trail the leading human
in inhabitants or units. Improved computers (not `classic_ai`) reckon with every other player as a
rival. They also keep an army by their own inhabitants and at least a share of the strongest army
of another computer, at peace with them or not; the share stays below the whole, so that two computers
arming against each other settle at their inhabitants' army. An Aggressor arms like the original
against the human, but against the strongest settler rival of either role: half again as strong,
more on harder levels, while it is solvent: its cash above the gold kept for a colony under way is
at least the war reserve (1000) and its income does not fall. Otherwise it keeps only the share
above, so that two Aggressors do not outbid each other into debt. Its army budgets, its war gold
and the gold a conquest needs (`ai_war_money`) do not count the gold kept for a colony under way.
Normally a home city builds its first castle once it has grown and can spare the gold.
From the settlers stage an improved Aggressor tries for its first castle before seeking
a colony for extra room, after urgent food and crop needs. It needs no threat. It tries
unlocked castles from largest to smallest until it can supply the materials and paving,
pay upkeep from both pre-trade and projected income and keep `castle_reserve` after
colony commitments.
The normal building budget and placement rules still apply. Setting `castle_inhabitants`
to zero disables this priority. Existing defensive exceptions still apply in the usual
building orders. Further castles depend on growth and a shortfall in the army. Every castle of an
improved computer recruits, on whatever island: a city without a smithy arms its units from its stock,
and a castle on an island shared with an enemy comes before those on islands without one. The numbers are the table `[computer_military]` of
[`balance.toml`](balance.md#the-values):

```toml
# mods/peaceful/balance.toml: computers that arm only against the humans' armies
[computer_military]
inhabitants_per_unit = 0
rival_army_percent = 0
castle_inhabitants = 0
```

A game keeps them with its other balance values (section `BALA` version 5 of the savegame).

## What they see and how their units fight

The original's computers know the whole map: they choose islands, crops and targets anywhere, and
their soldiers and ships attack every enemy near them on their own. Improved computers (not
`classic_ai`) see what a player sees and command their units as a player does:

- **Islands.** A computer founds and attacks only on islands its ships have discovered (a ship within
  five tiles of the island), and it knows an island's crops only once a ship has explored it or it
  has a city there. The settings that show towns or every island's resources from the start count
  for the computers as for the players: with "island resources known" a computer makes no trip.
- **Exploring.** A ship with nothing else to do, even a computer's only one, sails to the nearest
  island the computer has not explored and explores it before it patrols, one ship at a time. When
  no known island suits the island search, the settlement's ship sails to the nearest unknown one
  first, and explores every unexplored island it stops at.
- **Partners' Kontors.** Below the hardest level a computer buys at a partner's Kontor only on an
  island it has discovered, and counts there on what the Kontor's window offers a player: the stock
  less what the Kontor keeps and what its carriers have reserved, nothing under a ton. On the hardest
  level it knows every partner's Kontor and its stock less what it keeps.
- **Other players' forces.** Below the hardest level a computer weighs another player's army
  (its stance, a war, how far it arms) by what a player sees: the soldiers on islands it has
  discovered, and each ship afloat by what it can tell of its cannons, since a foreign ship's window
  shows none, its hull only the type. It expects another player's warships to be armed as its own
  warships are, and its merchant ships as its own merchant ships, by the share of their most cannons
  they carry; with no ship of the class of its own it counts the most the type carries. A fight shows
  more: a hit's damage tells the fewest cannons that fire it, and a ship shot at within its own range that stands
  without an order or the white flag and has not fired back after a reload (its type's Worktime)
  carries none. What it learnt of a ship holds until the ship lies at a Kontor, its owner's or
  another's, where it can load cannons to mount them from its holds. Soldiers in holds or castles and on islands it has not discovered count for
  nothing. On the hardest level, as the original's computers do, it counts every unit and every
  mounted cannon.
- **Units.** Soldiers and warships no longer chase enemies of their own accord; a human's units do
  not either. The computer gives them attack moves instead (`attack_move` of the orders): to a
  target city, against soldiers on its islands and on the ships' attack missions.
- **Targets in a city.** The original's soldiers go for a city's markets, its Kontor and houses.
  An improved computer's go for those they can walk up to, and cut or break their way through
  trees and walls where they can reach none. With the markets and the Kontor gone, a city with a
  tower is still defended and cannot be taken over: they go for its towers then, all of them for
  the nearest one, before its houses. A tower whose range covers their way to the market (or the
  Kontor) they take first, all of them, rather than walk on under its fire.
- **Taking a razed city over.** With the markets, the Kontor and every tower gone, an improved
  computer takes the city over as a player can, houses, land and stock, instead of razing the
  houses. A free ship (or an empty one on a supply run that is not urgent) loads what a Kontor and a
  market cost at the home city and builds the Kontor on the ruin; the soldiers wait there and stay
  as its garrison. It needs people still living there, room for another city (`computer_cities`)
  and the gold a new colony takes; else the houses are razed as before. The ship waits at home up to
  five minutes for goods the city lacks. It is called back by peace, a rebuilt Kontor, or once nobody
  lives there any more. After its last failed try the computer leaves the island alone for 45
  minutes and razes the houses.
- **Towers over the beach.** A landing goes to the beach farthest from the city's towers, soldiers
  and ships. An improved computer then looks at the hostile towers whose own range (their
  `Shotradius`) covers the landing cell or the straight way from it to the market or Kontor. Those
  its warships can reach, from the open water nearest to each and within the ships' own
  `Shotradius`, it shells first, while the troops wait aboard at home. It sends as many free
  warships (healthy, with cannons, no troops aboard) as it takes, the strongest first. The fire
  they take counts every hostile tower that reaches the water they shoot from, the coast's too.
  Each ship turns for the yard once it is no longer healthy, so a fleet goes only when what its
  ships can spare outlasts the shelling. It goes only when that pays in gold, too: the towers'
  build value, and the soldiers aboard (their cost by the `Soldat:` line) when no covering tower
  is left, must be worth more than the price of the ships the towers' fire would sink. A ship
  still sailing up to its tower spends no try. With no warship free the troop ship shells them
  itself, its soldiers counted with its price. Where no fleet of its ships can wreck the towers
  (none in reach, or they would turn away first, or it does not pay), the soldiers may storm
  them on land. They do so only when the party is big enough: the towers' fire, and that of the
  hostile soldiers on the island, kills one unit after the other, and the units fire on the
  towers (non-cannon shots do 51/128 on towers, as in the game) and on those soldiers until then.
  A tower inland, out of the ships' reach, the party storms once the others fall, so a shelling
  that leaves one goes, and the attack starts, only with a party big enough for it.
  The computer attacks such a city only when the soldiers at its home are enough for that, as
  many as its ships take, with those still aboard a ship back from a called-off landing: where
  one ship's holds are too few it sends a convoy, as many ships (healthy and well armed, the
  strongest first) as it takes. Only when these are too few does it take an armed supply ship
  lying empty between two loads off its route, as a player would. Each boards at home, the ships wait
  there for each other, and they sail to the beach together. Off the beach the first ship waits
  for the others, up to its tries; when they run out it lands alone only if its own soldiers are
  enough, and otherwise the whole convoy turns home: no ships one by one. The party's size counts
  the walk through the towers' reach to its own, under their fire before it can shoot: the
  shortest walk over open land from the beach (the straight line where none leads there, as
  through a forest), at the land's `Wegspeed`, every unit after the first slowed by the crowd on
  the way as the soldiers are.
  A city without towers over the landing it attacks the same way: with as many ships as the hostile
  soldiers it knows on the island take, about half as many again as guards of the same strength.
  It sails from the island of its own with the most soldiers, which need not be its home. Those at guard
  posts there are called to the port for it, and stay there while the
  ships board. When all of them are too few it starts nothing. At least a third of them stays
  at home as long as four go. A party has to be enough for the whole city: after the towers over its
  way it goes for the others, so each of them counts with its walk there and its fire, and twice as many go as
  that takes: on the way from one tower to the next few of them fire.
  The soldiers it has ashore for one attack are at most 8, 16, 24 or 40 by the difficulty (as many
  as it takes against a city with towers), and while there are fewer
  another convoy may follow. The original's computers land with one ship at a time and at most 8.
  In a war, or arming for one, it orders the ships whose holds those soldiers lack: up to 0, 1, 2
  or 4 beyond its peacetime fleet by the difficulty, from its budget and never in debt. After the
  war they carry goods.
  When a war leaves its soldiers on an island without a city of its own, a ship takes them home: a
  free one, else a supply ship lying empty between two loads whose goods no city waits for;
  only without gold are they disbanded there, as the original's computers do. After an attack whose ship reached the beach but landed nobody the city is left be at once.
  An army beyond its budget shrinks as soon as the gold would be gone within half an hour, not only
  in debt, though never while a war of its own gets anywhere.
  A city with no market and no Kontor standing falls with its towers, which its soldiers go for
  wherever they stand: then all its towers count as over the landing, whether or not they cover
  the beach or a way. A troop ship whose soldiers are too few calls the landing off and
  takes them home rather than land them under the towers: in the gate games every party too small
  for them died without taking the city. It does the same when its tries run out.
  In a war of its own (its war plan), a city it passes over because the soldiers at home are too
  few for its towers makes it arm for those lacking, as many as its landing ships take, until an
  attack on that city starts or the war ends. While its gold above the broke line (2000) pays
  their upkeep and its cities' deficit for half an hour, it trains them beyond its budget, several
  at once; otherwise within its budget like any unit.
  After three attacks on one city that landed no soldier (called off at the beach, or turned home
  before it), the computer leaves that city be for 45 minutes, as long as an island it turned back
  from, and logs it. A landing against the city's owner ends the wait, and so do the 45 minutes.
- **Walled coasts.** Where every beach near the city is walled or sealed by trees behind it, a
  warship shoots a gap into the wall on the beach, or into the trees or walls behind it. With no
  beach within 24 tiles of the market an improved computer takes one farther away, the soldiers
  walking the rest; and with no wall on a beach it shoots one standing on any other coast and
  lands through that gap.

## Ships, ways and colonies

The original's computers keep about one ship per city, fetch goods from the first own city with
some to spare or the cheapest partner wherever it lies, and choose a colony's island by its number.
Improved computers weigh the way at sea:

- **Sources.** A supply ship fetches from the nearest own city with goods to spare; else from the
  partner with a trade treaty whose price, raised by the time at sea, is lowest (ten minutes away
  count as the price twice).
- **Stock and loads.** The home city keeps more of a ware the further away it comes from (a round
  trip of ten minutes doubles the stock it keeps, at most four times as much), and the ship brings
  what lasts until it is back, up to half its holds per ware.
- **Which city, which ware.** A supply ship serves the own city with people whose goods run out
  soonest, the home city first among equals; another city gets only what it runs out of. Of the
  wares it brings the one that runs out first. A good the people use (food and its chain, cloth,
  alcohol and the other goods it lacks) keeps being made while the computer is in debt.
- **Ships per route.** Where a ware's source lies far away, several ships run for it: as many as
  the shortfall a minute times the round trip (with two minutes at the Kontors) takes, counted in
  half holds, at most four per ware. A source counts only for what it can spare: an own city with
  people only what it makes beyond its own use, keeping 20 t and ten minutes of what it uses; a
  partner only what it sells beyond what it keeps and 5 t, less what the computer's ships are
  already on their way to load there; natives only as far as the goodwill pays. No ship sails for
  less than 10 t. When the source makes too little, no further ship sails; the shortfall shows as
  a lacking good, and the city builds the producer instead.
- **Colonies for a crowded home.** When the home island has no site left for pastures and fields
  (or sheep farms) and the home city makes too little food (a quarter to spare) or cloth, the
  colonies build food producers or sheep farms for the rest, beyond their own use, and the supply
  ships bring it home. Without a colony that can, the home city founds one.
- **Fleet.** One ship guards each city; on top come as many ships as the supply takes: half the
  supply runs its cities need (above), at most eight, and in all at most eight more than its
  cities; none while it is in debt. The target falls
  only after ten minutes of lower needs. A ship is ordered at the yard once the gold covers its
  price (the original's computers order with half of it), or bought as before.
- **Colonies.** The island search of a computer with a home city looks at the islands nearest to
  it first, so that its colonies lie within reach of its ships. It founds one only with 3000 gold
  in hand, passes over an island it gave a city up on for 45 minutes, and a young colony (before
  its settlers) no longer makes the older city a second city. A rival founds one colony after
  the other, twenty minutes apart. Once its home city has 300 inhabitants and its people use a
  good none of its islands grows the crop for, it saves the colony's gold (its houses wait), from
  then until the Kontor stands, also while the ship goes home to load.
- **One colony decision.** An improved rival decides on its next colony once a step, whichever of
  its orders asks for one, among the crops the original's order of motives offers (its goal's gold
  or ore, the good its people run out of soonest, the crops none of its islands grows, then the
  workshops it lacks) and that its budget carries. Of those it takes the one that ranks highest: the
  taxes of the city the colony becomes (as many houses as the free land of the nearest island it
  knows for the crop holds beside the fields, as densely as its home city's houses stand, full of
  the highest class whose goods it will have; none for a city founded as a colony without houses),
  less the running costs of the crop's chain, plus the houses of the home city that rise with the
  good. The rank refuses nothing. The plan keeps its gold and a ship that no supply run takes from
  then on; another crop takes its place only while no ship is kept for it, and the plan ends when
  its crop is no longer wanted or its budget no longer carries it. An island of its own grows a crop for it
  only while the city's farm for the crop finds a site there: one that found none after repeated
  tries (until land changes) no longer counts, and the colony for the crop may be founded.
- **Colony crops.** An improved computer founds its next colony for the good its people use, make
  too little of and run out of soonest, where none of its cities has an island for it yet (alcohol
  from wine, else sugar; tobacco; spices; cocoa), after its goal's gold or ore. The original goes
  for spices and tobacco before wine. In a city's fields it plants the crops in the same order,
  alcohol and cloth (which all its cities together lack) first, with up to two fields beyond the
  order for them.
- **Kontor sites.** An improved computer tries a Kontor on every side of each beach tile, so that
  its Kontors face any side of an island; before, almost all stood on two of the four sides.
- **Land power.** A colony follows the goal: with gold as its goal a computer without gold looks
  for an island with a free gold vein, arming one without ore for an island with a free ore vein,
  once its budget carries a colony that brings nothing within its horizon; it puts the Kontor by the vein, so that a market
  can take the mountain in. Such a colony may go to an island where a small rival (two cities at
  most) lives, as the original's computers never do, but not next to a partner, an ally or a rival
  stronger than itself; the rival takes it ill.
- **Colony ships.** An improved computer calls its colony ship home only once the home city holds
  the whole load, loads everything there at once, sets out with two thirds of the original's load
  (20 t of wood, tools and bricks, or 10 t of food) or nine tenths of it, and unloads other goods
  aboard first. A ship that has not been loaded after ten minutes goes back to work. The loaded
  ship looks for its island at every look of the city's order.
- **Big shipyard.** The original's computers tear their small yard down and put the big one in
  its place; where it did not fit or the gold fell short, they were left without a yard for good.
  An improved computer builds the big yard on a site of its own. Where demolishing gives something
  back (the game's refund setting), it counts the small yard's refund in the big one's price and
  tears the small one down first, once the big one's site is found; without a refund it tears it
  down only once the big one stands.
- **Shipyard within reach of a store.** The original's computers place a yard at the coast nearest
  to a road, also where none of its carriers reaches a market or the Kontor of the city; such a yard
  takes a ship order and never gets the material for it. An improved computer takes only a site
  from whose door the yard's own carriers find a store within the yard's circle.
- **Ships without a job.** A ship of an improved computer that has nothing to do guards the home
  island as a patrol (the supply takes it again at the end of a leg), and no new ship is ordered
  while one lies idle.
- **Hourly new start.** The original's computers start again every hour and walk every city
  through the founding stages anew; improved ones keep each city's stage and forget only their
  failed site searches.

- **Pirates.** An improved computer's armed ship fights a pirate off as a human's does, while it
  has at least half its health and no pirate ship within twelve tiles has more cannons; else it
  surrenders its cargo as the original's computers do.

## Land for farms

The original's computers search a farm's site only beside their roads and keep it five rings away
from any other farm or plantation; in a grown town that leaves no site however much free land the
city or its island has. Improved computers keep their farms apart only within three rings, where
their fields would overlap. A rival whose city makes less food than it eats and finds no site
for a pasture or grain farm beside its roads takes one off them, with a road to it over the
city's open ground (up to 40 tiles, as for a market towards open land), scored as beside the
roads. The original takes a market or Kontor within twelve rings of a farm's site as its market;
an improved rival takes only one whose carts would reach the farm: its circle holds a tile of the
farm and the road the farm brings, and the carts reach it over roads inside the circle, as the
city's catchment view shows. When the houses still find sites but a farm or plantation does not,
the next road the city builds leads where the land ahead is open instead of along the town. When
a farm finds no site at all, the computer looks for the place of its island with the most
unclaimed land that fields can take (60 tiles within six of it at least), near its markets, and
builds a market at the edge of its land towards it, with a road there over its own ground (up to
40 tiles); failing that, a market along its roads that comes nearer. The farm then searches anew.
A mine is built only where a Kontor's or market's carts reach it, of its placements around the
slope first one they reach (the others only when none of those can be built); a slope out of their
reach waits for a market towards it. A mine no
cart reaches any longer, its market pulled down or destroyed, gets a market towards it the same way
when the city has no other mine of its kind the carts reach; when no market site comes nearer, the
city gives it up, as a slope.

## Trade and treaties

All computers fill their Kontor's trade list as in the original: they buy the wares their cities
lack and offer what lies in store beyond what they keep, so that humans, the free trader and the
other computers' ships trade with them. An improved computer puts the consumer goods its people use and its city makes too little of
on its buy list as soon as they use them, the one that runs out first ahead, before ore and iron
take the Kontor's few buying places; the original's computers list alcohol last and only from 170
settlers on. The free trader brings far less than a big city uses, so the colonies above matter
more. They offer each other a trade treaty, and an improved
computer's supply ship fetches from a partner's Kontor where it is cheapest by the way at sea
(see below).

The original's computers never touch the peace among themselves. Improved computers offer peace
to another computer whose mood toward them is not below 0 and not falling, and sign a peace offer
as long as the mood is above -20, as they do with humans; war among computers comes with their war
plans.

## Strategy

The original's computers have no strategy of their own: they build, and they arm against the
humans. Improved computers each draw a character at the start of a game, with the computers'
random numbers, so that it is saved with the game and the same on every machine of a network
game. Each computer draws from the eligible characters the fewest others have. Ties use
ascending character IDs and a seeded draw. Seats with a character keep it across reloads.
Fresh Improved games, including scenarios and multiplayer, deal the first four; the Industrialist
is not dealt yet, only `o1602-tool bench --industrialists 1` turns it on. Saved games keep
their pool even before the first draw. Aggressor and Industrialist have independent
[saved rules](../formats/o1602-save.md). Classic computers draw no character.

- **Trader:** economy and diplomacy. A partner of everyone with a trade treaty it is not angry with;
  a smaller army (`trader_army_percent`).
- **Conqueror:** military might. A larger army (`conqueror_army_percent`), presses weaker
  neighbours sooner and arms to do so.
- **Settler:** land. Goes after new colonies with less gold in hand (`land_colony_money`).
- **Aggressor:** land and surprise wars. Settles like a settler, but up to 25 cities whatever the
  level (still the world's islands shared among the players, at least four; the scaled city
  limit only), with four minutes instead of ten between settlements, ten minutes instead of
  twenty between two foundings, a colony for room from its main city's second stage on (not
  only from the citizens), asked for at every look of its home city before its routine
  construction (`room colony: ...` in the log), and a looser colony budget: the land gold (`land_colony_money`)
  in hand whatever its goal and half the budget's cushion (`cushion_minutes`), while the
  gold must still last now, at the delivery and at the horizon. For the war decision only,
  a room colony it is saving for may count ten minutes of income including trade towards
  the cash needed now; delivery and horizon must still pass their unchanged forecasts.
  Actually founding the colony still needs all three checks. Once only the gold holds its room colony back
  (below its city limit, with an island to found it on, and its income with its trade
  positive), it keeps the colony's gold back from its other spending, houses
  included, until the colony can be founded. Its stances come about as everyone's, but its
  wars do not follow them (below). Dealt in every new game of improved computers, whatever
  preset the other settings come from (`Rules::aggressors`, set when the game starts): a game
  saved before deals the three characters it dealt, and a game of the original's computers
  (`classic_ai`) saves no such setting. `o1602-tool aggressor` lists a savegame's computers and
  makes them aggressors (not a scripted faction's seats, which its scripts play); a game with an
  aggressor saves the computers' state in version 21, 22 while an appeasement waits, or 23
  while staging or raiding. Version 24 stores a cash-backed raid's deadline, including
  the remaining wait after a withdrawal. An older build that cannot read the version skips the AI state
  and lets its computers look at the world anew, as after loading a game of the original.
  Leaving the Aggressor character clears pending appeasements.
- **Industrialist (5).** Concentrates housing in a large capital and seeks suppliers for its
  industry. See the [Industrialist guide](../industrialist.md).
  A game with an Industrialist requires computer state version 29, including
  when another computer is raiding. The eligibility rule alone does not require version 29.

Every minute on the easiest level, ten seconds sooner per level (`[computer_strategy]` in
[balance.md](balance.md)), a computer looks at every rival, human or computer:

- **Stance.** Hostile when its mood towards the rival is below -60; a partner when it is above 20
  (a trader: from 0 on with a trade treaty); pressed when the rival is near (a city on its home
  island or within four minutes at sea), not liked (mood 0 or below) and so much weaker (`pressure_percent`); else neutral. A
  rival it presses it keeps pressing while the mood stays up to a partner's, and while the rival is near and weaker: a
  sale at the rival's Kontor lifts the mood a little above 0 for a while, and the pressure, with the war plan, came and
  went with the trade. A computer offers no peace to one it presses or is hostile to. On the harder levels a human
  counts as stronger than its army (`human_threat_percent`) except to an Aggressor, which
  compares the visible strength of both roles directly.
- **Goal.** The economy in debt or with a falling income; military against a stronger rival
  nearby that is hostile or at war with it, or as a conqueror that presses someone (a larger army,
  `military_army_percent`); gold when a city nears the aristocrats without a gold mine; land as a
  settler, or with 8000 gold and fewer than three cities, once the home city is past its second
  stage; else the economy. A goal holds ten minutes, unless debt or a threat end it sooner.

The stances and the goal steer the army, the colonies and the peace offers.

**Wars.** An improved computer plans a war on a rival it presses: a conqueror on any level, a
settler from the third level on, a trader only on the hardest; humans are spared on the easiest.
From its main city on, with half an hour of peace since its last war, it first arms (its goal
is military); once it has an army of six soldiers (`war_units`) and 1500 gold in hand
(`war_money`), and once the soldiers and ships it has there could take a city of the rival it knows, it declares war
(short of ships alone, it orders those first), keeps arming while the war lasts, and attacks the rival's cities as it attacks a human's: its ships land troops, its
soldiers on an island fight the enemy's and take its Kontor and houses. It makes no peace with its
target and offers no trade while the war lasts. Every ten minutes it looks whether the war gets
anywhere: the target has lost a twentieth of its inhabitants (a city counts as fifty), or troops
of its landed since the last look. After three
looks without progress, in debt, or once the target is gone, it offers peace; the other side signs
it as long as its mood is above -20. The original's computers never fight each other; with the
game setting "Wars among computers" off (`computer_wars`), improved ones, the Aggressor
included, start no war on another computer either, nor join an ally's.

An Aggressor can stage an expedition once it has a main city. After a war it rests for
30, 20, 15 or 10 minutes from easiest to hardest; the same rest holds before it joins an ally's
war. During the rest it can already replace its expedition. When its supply and army budget
allow, it keeps four soldiers at the castle port even without a ship or a known target.
Recruits in the castle, soldiers on their way to the Kontor and troops returning by ship
reduce the shortfall. Only soldiers within boarding range and those aboard the selected ship
count for departure. Two can still raid an exposed market. The normal army may be larger.

When four can board, the Aggressor prefers a ship that can take all four. This can delay
exploration or a non-urgent delivery. Otherwise it keeps a free ship ahead of a scout and
a scout ahead of a supply ship, even for one fewer seat. Only an empty scout or non-urgent
supply ship can be recalled, and only with at least two ready. Colony ships, other missions
and urgent supply runs keep their ships. Enemy troops in its cities take priority.
During boarding, routine guard assignments leave up to four soldiers at a staging port
without a castle. The ship waits for soldiers walking to that port or to the ship itself
within the existing boarding limit. With a transport and troops ready, its chance to look
for a landing at each strategy update rises from one in four to four in four.
It considers nearby known settlements of both humans and computers, at peace with it or
already at war: one that declared war on it, or ignores its offer of peace after a raid. It
spares allies, players that appeased it while its offer waits, players it likes at least 30
without counting trade, and on easy humans at peace with it. Passive scenarios prevent new
expeditions. It prefers lightly defended coasts within four minutes of the boarding port,
known resources, large cities and rivals with many known cities, and avoids rivals much stronger
than itself: a quarter of the four minutes for each multiple of its own visible strength. It
prefers a dominant rival: by the power it knows of each settler rival (the inhabitants of its
known cities and fifty per known city), one above the average gets sailing time in proportion to
its lead over that average, the whole four minutes from a lead of half the average on, human or
computer alike. Near-equal rivals get next to nothing, so distance and guards decide between them.
The distance, guards and beach of each city still decide which cities can be attacked at all. A recent
request for help against a rival or troops seen abroad suggests that rival is distracted.

The ship boards where recruits gather, at the castle city's Kontor or the home port, and
sails under signed peace. The Aggressor checks the target,
its own budget, and diplomacy on the way. It returns if the landing is cut off, the route
or objectives are covered by towers, or the party no longer outnumbers visible defenders.
A successful hostile unload starts ordinary war in the same tick; against a rival already at
war it takes that war up without a declaration. The Aggressor uses the same rules against either
role and gives neither an advance declaration based on mood; a human it hates and cannot beat it
may still set the pirates on, as other computers do.

A raid uses one existing transport and at least two soldiers. It needs twenty minutes of
food at home, cloth and alcohol. The usual budget requires the economy to carry the
army and cover twenty minutes of projected losses. If that fails, an Aggressor can still
send an existing party when it can cover ten minutes of losses and keep 2,000 gold
for emergencies. Both checks set aside colony commitments and use the lower of income
before and after trade. This exception cannot authorize recruitment, replacements,
purchases or conquest. On this exception the ten minutes start with the order and
include gathering, sailing and combat. The ship turns back if it is still gathering
after four minutes. After withdrawal the Aggressor can launch a fully funded attack
immediately, but must wait out the original window to use the exception again.
At each mission check, and at strategy checks after landing, free cash must still
cover the remaining losses rounded up to whole minutes and the emergency reserve.
A raid needs no replacement colony.
Its soldiers go for the markets first, never towers, and for the Kontor only once no
market of its city stands, so they do not sail off and leave a razed city's Kontor behind. With
both gone and no tower standing they go on to the houses while the raid lasts, or the city is
taken over (below). A raid
is still never sent against a rival's outpost without a market, which is left to a conquest; a raid
whose target has lost its markets by the landing is called off. Even on a shared island the raid
targets only these. Soldiers can still raze an
outpost there in defence against a rival that declared war. It offers peace at its first ten-minute review or
earlier if its cash runs out. Peace still needs acceptance; the soldiers it landed stay
until then and go on taking markets (and then the Kontor), even if the offer is ignored. A landing that also meets the
full army, money, supply and replacement-colony checks opens a conquest instead. This can
send reinforcements and uses the normal progress reviews, including the Aggressor's
two-review settlement grace. Tribute appeases it: a rival it likes from
30 on is no target, and at war it ends the war once its mood towards the target reaches 40: it
signs the target's offer of peace, or offers peace itself, which a human accepts in the diplomacy
window and a computer signs whatever its mood, unless it wages its own war on the aggressor.
While its offer waits it attacks that rival no more, nor joins an ally's war on it, for every
rival that appeased it. Until the peace is signed both sides are still at war: towers and ships
fire on each other. With `O1602_AI_LOG` the Aggressor logs missing transports or troops, staging,
the target it picks with its score and dominance, withdrawals with their reason, declarations
marked as a raid or conquest, open wars taken up, and
how each raid ended. A room colony refused by
`want_colony` logs the check that refused it, and a scenario that forbids colonies logs `room colony: no colonies`.

**Alliances.** With improved computers (not `classic_ai`) players at peace can make an alliance: the
diplomacy window's tribute page (and the strip of coats of arms) has a line below the treaties to
offer one, withdraw the offer, accept one or end it. An improved computer offers an alliance to a
partner (stance) it likes well (mood 40 and more), accepts one from a mood of 20 (tribute counts for
neither: gold buys no alliance), keeps two allies at most and ends an alliance when its mood falls
below -10 or it plans a war on the ally. It also wants trust: for each player it keeps 0 to 100
points, one more for every minute at peace with a trade treaty and trade of late. An ended trade
treaty costs 10, an ended alliance half, war all of it. It neither offers nor accepts an alliance
below 20 points on the easiest level and 10 more per level (`alliance_trust` and
`alliance_trust_level` in [balance.md](balance.md)). A human whose offer it refuses gets a message
with the reason, and the alliance's help line in the diplomacy window tells how far it trusts the
player.

No one, human or computer, can declare war on an ally. The alliance has to be ended first, and after
it peace holds for five minutes of truce: the shared sight ends at once, the troops can go home. Who
ended the alliance and declares war within 30 minutes breaks their word: every player gets a
message, the other computers trust them half as much, and for an hour no computer makes an alliance
with them. A computer counts a stronger neighbour that ended their alliance as a threat for those 30
minutes and arms.

Allies are partners: a computer never presses or attacks its ally, and its cities and troops on the
computer's islands do not spoil the mood as a stranger's would. Unless the whole map is visible
(`map_visibility`), allies also share what they see and the islands they discovered. When a rival
declares war on a computer, it asks each of its allies for help (a human ally gets a message). An
ally at war with that rival within half an hour gains 20 points of its trust, another loses 15,
unless a treaty keeps it from that war or the rival offers peace first. Below half the trust it
wants of an ally the computer ends the alliance. A computer whose ally had war declared on it within
the last half hour joins that war with a war plan of its own, unless it fights one already, rests
after a war of its own, is short of gold or is allied with the enemy too. Scripts see alliances in
`game.relation` and `on_diplomacy`.

**Ore running low.** Where veins run out, an improved computer that mines iron watches the ore
left in the veins of its own islands (a big vein its deep mines dig for good counts as endless).
Below 80 t, or with no vein on its islands at all once a city is past the settlers, it looks for a
colony on an island with a free vein, as for its goals, and keeps twice
as much ore and iron in store by buying, so that its iron works go on when its own vein is gone.
A mine site search that failed through and through is not taken up again by new roads.

**War economy.** Improved computers pay their army's upkeep as a human does: soldiers, units in
their castles and aboard, and cannon towers (the original's computers pay nothing). They add a unit
or a tower only while its upkeep stays within a budget: in peace a third of what their cities
earn with their trade (taxes less running costs, sales less purchases) and what their gold above
1000 pays for twelve hours; with a stronger enemy nearby three quarters of it and besides what their gold above 1000
pays for an hour and a half; in a war of their own three quarters and three hours of that gold;
arming for one, six hours of it. Half the army their inhabitants call for they keep up as long as
they have gold and their cities' income pays for it, to defend themselves; beyond that they keep a
quarter of the budget to spare, and they train one unit at a time, and their sword smiths are never switched off for savings. A cannon
tower of a build order costs upkeep too and is built only within the budget. Paying upkeep, they order one unit a look. A war plan starts only if that budget carries the soldiers it needs, and is
declared only while its cities earn more than they cost. While a war of its own gets somewhere, or
under threat, a computer accepts a deficit and gives up only at 2000 gold in debt; a war that
failed a look ends in debt as before. Beyond half the army its inhabitants call for it also trains
nobody whose upkeep would use up its gold within an hour. An army beyond its budget otherwise only stops
growing: disbanding costs gold, so a computer disbands only in debt (below) or when its gold would be gone
within half an hour, and only a soldier whose upkeep pays that cost back within half an hour.
While it is at its army's budget arming or at war, or its gold runs out (it loses gold, and at that
rate would be in debt within an hour), it switches off the producers of
what none of its cities needs now (no inhabitants want it, nothing of its own works it into a
wanted good, no building material, no weapons while it arms or fights) until it can afford them
again. While its gold only runs out, before it is 1000 in debt, what the next class of one of its cities will
want, ore and iron, and what its cities sold in the last hour stay on.

More than 1000 gold in debt with a falling purse, an improved computer cuts its running costs: it
disbands soldiers beyond half the army its inhabitants allow (not at war or under threat), and
switches off every producer with 10 t of its ware in stock until the stock is down to 4 t.
While its gold runs out, it also weighs switching off against tearing down:
a producer whose ware the next class of one of its cities will want, ore, iron, or a weapon at war, only goes
off; another is torn down where the idle costs it would go on costing and what the game refunds
for it (the demolish refund rule) outweigh building it again, a few per visit of a city. A workshop
goes too when it stands idle and none of its cities makes its raw material (a butcher without
cattle). More than 10,000 gold in debt, whatever no city needs now goes, whatever it refunds. It also gives up the city that costs it most (its
running costs above its taxes), if that saves 50 gold a minute and a quarter of the deficit, a
quarter of an hour after the last; never its home city or its largest, nor a city that makes what
another of its cities lacks.
A `weapons` entry builds no workshop that this would tear down again: in peace, with none of its
ware sold in the last hour, no musket maker or cannon foundry that would run its gold out within
the hour.

**The budget.** An improved rival spends its gold from one budget, reckoned from what its own statistics windows
show. A plan that costs gold, a building other than a house, producer, market or Kontor, a ship, a
colony, is made only while its gold stays at the cushion or above with the plan: now, after paying
for it; when the plan begins to bring something; and at the horizon (`horizon_minutes`, 30). Ahead,
the gold changes a minute by what the computer earns with everything it buys and sells (taxes and
sales less running costs, its army's upkeep and every purchase), less the plan's running costs, and
from when it delivers, plus what it brings. The cushion is `cushion_minutes` (5) of what it pays out
without the trade it could do without (running costs, upkeep and the goods its inhabitants use that
it buys) beyond the taxes it can count on, those of its cities whose inhabitants have their food: a
growing city whose taxes pay its outflow keeps none. Five minutes of the whole outflow grew ahead
of the gold of growing cities and held back chapels, colonies and ships for hours; in a test of 27
games the computers had 30 % fewer inhabitants. A colony whose statistics cover fewer minutes than
the horizon counts with the upkeep of the computer's grown colonies, not with its first costs: it
reaches its upkeep 30 to 60 minutes after the founding, and seen at its Kontor's running costs, the
next colony followed minutes later. A founding under way keeps the colony's gold aside from when its ship is called home until
the Kontor stands; nothing else spends it. A colony costs its gold, and a minute what one of the
computer's colonies costs beyond its taxes (at least a Kontor's running costs); a colony for a crop
whose good a class of the home city waits for brings, from half the horizon on (an interim guess for when it delivers), the taxes of the
half of the class below that rises, less what those risen inhabitants' other new goods cost bought
where the computer's cities do not make them. Houses, producers, markets and Kontors are not
weighed: they bring the taxes or the goods, and held back the markets alone stood still for 2000
computer minutes in a test of ten worlds; their gold leaves all the same, and the next plan sees
it gone. For now its first yard, the small one, needs only its price in hand
beside what a founding keeps: the budget does not yet weigh what ships bring, and small towns that
lost a few coins a minute never built one. Before the budget, fixed amounts held the gold: five minutes of the purchases beyond the
sales, five minutes of the loss for a building of 750 gold or more and a ship, an hour of the loss
with one more colony, 20,000 gold for a colony while the cities earned little, 10,000 gold and 100
a minute for a gold or ore colony. Without any, the gold went into churches, baths and the big yard
down to a few coins, the computer could buy no more cloth and tobacco, and its merchants left within
half an hour. The budget is the computer's own; the army's shares and the debt measures below are
not yet part of it.

An improved rival starts or joins a war only while none of
its cities lacks alcohol or cloth, its home city makes the food it eats, and it has 5000 gold or an
income that carries the army at war (its cities earn more than they cost, and the army's upkeep stays
within what a war may cost): a growing economy spends its income as it comes and kept its gold below
the 5000 for hours. On its income it still needs the gold its first landing costs: 2000, below which
a war ends as soon as its gold falls once a look has found no progress (until then it may run to
2000 in debt), and the price of the warship its yard builds unless an idle
armed ship can carry the troops, and its gold must not be falling.

In debt, an improved computer locks the building material of a city (the city window's switch)
while the city has less than 1 t of food, or of a good its citizens or higher classes want and
it does not make enough of itself: houses that rise without their goods only lose their people again. The lock holds until the goods are
back or the gold is above 3000.

An improved rival plans the rise of its classes ahead. For each class whose class below lives in a
city it counts what the class would use more once half the class below has risen, and grows its
luxury fields for that, keeps that much in its Kontor instead of selling it and brings it with its
supply runs. The public building that lets houses rise into a class from the citizens on (the
tavern for the citizens, the bath house and the church for the merchants, the theatre and the
college for the aristocrats) waits until that class is ready: the city's food is not short, and of
each good of the class the computer's cities make three quarters of what they will use after the
rise, or a partner sells it, and the city has five minutes of its use after the rise in store (at
least 10 t, at most a quarter of its Kontor; from the merchants on twice that for a bought good). A
good that none of its cities makes and no partner sells it gets from a colony founded for that
crop when its budget carries it. The rise from pioneers to settlers does
not wait: the settlers' goods are planned once the first settlers live there. Without this, houses
rose to citizens where no alcohol or tobacco was made or sold, and five hundred citizens left
within the hour.

Its colonies give what they make beyond their own use and 20 t to the other cities; only the home
city keeps ten minutes of its own use. A colony that makes less than it uses still gives what it
holds beyond ten minutes of its use. A good the computer only buys needs twice the store before a
class may rise, and the held gate asks for a colony that grows it: partners' Kontors ran empty, and
the class fell back. When all its ships patrol, the supply takes one under way, the one with the
fewest cannons: a patrol never waits at the end of a leg long enough to be taken there. A supply ship goes to the home city while one of its goods
lasts less than ten minutes there, before any colony.
It tells a trade ship from a warship by its type, not by the cannons on board: the supply takes a trade
ship before a warship, a patrol takes a warship first, and only a warship without a job guards the home
island; an idle trade ship waits for the next supply run. Once its trade ships were armed, the
supply passed them over for an unarmed one, and the guards lay on the Kontor's berth.

An improved computer arms every warship that lies at one of its Kontors with the cannons that city
has, all the places it can fill at once, as a player mounts them, but leaves in store what a stone
tower or castle costs while the city may still build one. The original arms only the ship
that gets the supply job at the home Kontor, one cannon each time: its warships on patrol or supply
runs carried a tenth of their cannons, while the cannons piled up in store.

An improved computer's home city is the one the original would choose (the last with ten citizens,
unless a later one has more free land), but only among its cities where 50 people live, once it has
one; a city reaching a new stage does not take it over. By the original's rule a new colony with
much free land became the home while nobody lived there yet, and the capital's food went there.
Its colonies grow the home city's food as soon as its pastures or its fields have no room left, not
only once both have none. A supply run goes first to a city whose food runs out within ten minutes
while the home city's own food lasts; food counts as running out while the city makes less than a
quarter beyond what it eats, and a food run brings ten minutes of what the city eats (at most half
its Kontor) straight there, without a second ware from elsewhere. Its only ship does not leave to
found a city while a city runs out of food. A city gives a ware to another of its cities only when
it does not use more of it than it makes while the other makes more, and no ship brings it the same
ware: the goods went back and forth between two cities a minute apart. A good of a class
whose gate is held that the city can work from its store (the tailor's clothes from cloth) gets its
workshop before a colony is sought.

While its gold runs out, it also tears down a public building that only citizens or better use
(tavern, school, bath house, church, theatre, college, gallows) when nobody of such a class lives in
the city any more, one a visit. It keeps a building that houses still depend on (a church in place
of a chapel), one whose class can rise now, and one that costs less to keep than to build again;
more than 10,000 gold in debt only the first counts. It builds no gallows where no citizens live. A repair that has had no material for fifteen of the yard's cycles while
neither the yard nor the city holds any is stopped, and no repair starts there until it does. A
ship on a route that surrendered to the pirates sails on once they plundered it or none lies within
24 tiles: the white flag stays up until a ship's next job, and a ship on a route gets none.

A city past the pioneers looks for more food while its own producers make less than it eats and its
stock would run dry within half an hour at that shortfall, whatever its ships may yet bring; where
no pasture site has room for 19 fields, a second search takes one with 12. A further colony goes by
the budget (above), counting its uninhabited plantations and mines; this is weighed before
the ship is called home, not after. The 12 fields are interim and stay in the code. Improved
computers' cities keep the figures of the statistics windows as a player's do, and the computer can
read them as an overview of its own cities (goods, producers, inhabitants, finances, per island and
in all).

## What they get from nowhere

Only the original's computers (`classic_ai`, computer opponents "as in the original") get anything
from nowhere. Improved computers live from their taxes and trade, as a player does: no steady money,
no founding money or bricks, no subsidy, droughts as long as on a player's island, and no small
veins of ore kept for them.
An improved computer whose Kontor was razed buys the wood and tools for a new one at the ruin, which
still trades a little, and builds it again at any stage. The original's computer gets the goods as
gifts and builds it again only from its second stage on.
A city with neither a woodcutter nor the wood for a market builds a woodcutter first, whatever its
order says: it takes tools and gold only, and the ruin of a Kontor still sends its cart for the wood.
A colony whose Kontor stands is left out, as ships supply it. Until a razed Kontor can be paid for,
its city builds nothing else of its order.

So that a player can still sell to their Kontors, an improved computer keeps 1000 gold that the
free trader and its own ships' purchases do not touch; a player's ship selling to its Kontor is paid
from all of its gold.

The original gives its computer players money and goods on every difficulty: steady money while
they are poor, money and bricks for a new city, and money, wood, tools, food and bricks while they are
behind the others. The amounts are values of the table `[computers]` of a package's
[`balance.toml`](balance.md#the-values), the original's by default:

```toml
# mods/fair/balance.toml: computers without gifts
[computers]
steady_money = 0
founding_money = 0
founding_bricks = 0
subsidy_poor_money = 0
subsidy_money = 0
subsidy_wood = 0
subsidy_tools = 0
colony_wood = 0
colony_tools = 0
colony_food = 0
colony_bricks = 0
```

A game keeps them with its other balance values (section `BALA` version 2 of the savegame).

## In the code

`engine/sim/include/o1602/sim/computer_orders.hpp`: the orders (`ComputerNeed`, `ComputerList`,
`default_order`, `apply_computers_file`), kept in `Balance::computer_orders`; `Engine::run_stage`
and `Engine::first_need` in `ai_planner.cpp` go through them. The producers' changes
(`ComputerProducer`) are kept in `Balance::computer_producers`; `need_def` and `counted_slot`
(`ai_tables.hpp`) lay them over the Needs and the survey of the slots.

`engine/sim/include/o1602/sim/computer_slots.hpp`: the slots (`ComputerSlot`,
`original_computer_slots`, `apply_slots_file`), kept in `Balance::computer_slots` (empty: the
original's) and read by the computers through `Engine::slots()`.

`engine/sim/src/ai/ai_chains.hpp`: `package_needs` (the producers from the building table),
`package_wanted` (how many a city wants); `Engine::package_chains` in `ai_planner.cpp` plans them,
the survey counts them (`Engine::package_slot`). The cheats: `Balance::ai_*`
(`engine/sim/include/o1602/sim/balance.hpp`), read by `Engine::cheats()` through `cheats_of`
(`ai_tables.hpp`).
