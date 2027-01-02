# Unlock levels

A content package may change when the original's unlock levels are reached (`BAUINFRA` of
`haeuser.cod`) and add levels after its 32 ([ADR 0007](../architecture/0007-extensibility-and-modding.md)
section 2, item 3 of [open-work.md](open-work.md)). A level counts the inhabitants of one class and
all classes above it in one city, so a level may ask for a class a package added
([classes.md](classes.md)), and a building a package added may need a level a package added
([own-buildings.md](own-buildings.md)).

**Status:** Done are the file `levels.toml`, levels after the 32nd, the field `level` of a package's
buildings, the savegame and the message a level gives when it is reached (`message`, 2026-11-01).
Still open: the computer players, who plan with the original's levels (item 5).

## The file

```
<user data folder>/mods/<package>/levels.toml
```

A table names the level it changes, or declares a new one:

- `["anno1602:<name or number>"]` changes a level of the original, by name or INFRA number (below).
- `["<package>:<name>"]` changes a level a package added, this one or one loaded before it.
- `[<name>]` adds the level `<package>:<name>` after the last, number 33 and up. It needs a `class`
  and `min_inhabitants`. A name holds lower case letters, digits and `_`.

```toml
# mods/spice/levels.toml
["anno1602:level_2a"]
min_inhabitants = 80             # the settlers' second step later

[harbour]
class = "spice:governors"
min_inhabitants = 400
```

| Field | Limits | Meaning |
|---|---|---|
| `class` | a class of inhabitants, `anno1602:<name or number>` or `<package>:<name>` | whose inhabitants count, with those of the classes above it (`BGruppe`) |
| `min_inhabitants` | 0 to 10000000 | how many of them one city of the player needs (`Minwohn`) |
| `message` | a message, `<package>:<name>` of [messages.toml](messages.md) or `anno1602:<number>`; `""` for none | what the player is told when a city reaches the level; without it the original's ("Euer Volk wünscht eine Schule") for its levels and none for a package's |

A table that names no level, with a field that is no field of a level or with a value outside its
limits is passed over with a warning that names the file and the line. A game has at most 255
levels: a building keeps its level in a byte.

A level, once reached, stays unlocked for the player, as in the original.

**Changed values apply only to games started afterwards**: new games, and scenarios or savegames of
the original. A game already begun keeps the levels it started with, also when it is loaded after
the package was changed, added or removed ([Savegames](#savegames)).

## The message of a level

When a city of the player reaches a level, the original tells what the people now wish for, for
the levels that have a building ("Euer Volk wünscht eine Schule"). `message` names a message of
its own: one of a package's `messages.toml`, with its text, icon, voice and video, or one of the
original's. `{city}` in its text is the city's name. `""` tells nothing.

```toml
# mods/spice/levels.toml
[harbour]
class = "spice:governors"
min_inhabitants = 400
message = "spice:harbour_open"

# mods/spice/messages.toml
[harbour_open]
like = 0x3C
text = "The governors of {city} want a harbour."
text.de = "Die Statthalter von {city} wünschen einen Hafen."
```

A message no package has is written to the log, and the level gives the original's message, if it
has one.

### The original's levels and their buildings

Inhabitants of higher classes count too. The buildings are named as in
[values.md](values.md#names); one of the build menu that is not listed can always be built.

| Number | Name | Reached at | Buildings |
|---|---|---|---|
| 1 | `market` | – | none |
| 2 | `chapel` | – | none |
| 3 | `school` | 100 settlers | `school` |
| 4 | `tavern` | 50 settlers | `tavern` |
| 5 | `church` | 150 citizens | `church` |
| 6 | `bathhouse` | 210 citizens | `bathhouse` |
| 7 | `theatre` | 300 merchants | `theatre` |
| 8 | `college` | 250 merchants | `college` |
| 9 | `doctor` | 50 citizens | `doctor` |
| 10 | `gallows` | 100 citizens | `gallows` |
| 11 | `castle` | 1,500 aristocrats | `palace` |
| 12 | `cathedral` | 2,500 aristocrats | `cathedral` |
| 13 | `triumphal_arch` | by allowance | `triumphal_arch` |
| 14 | `monument` | by allowance | `monument` |
| 15 | `level_1a` | 30 pioneers | `butcher`, `cattle_farm` |
| 16 | `level_2a` | 15 settlers | `paved_road`, `stone_bridge`, `quarry`, `stonemason`, `fire_station` |
| 17 | `level_2b` | 30 settlers | `warehouse_2`, `palisade`, `wooden_gate` |
| 18 | `level_2c` | 40 settlers | `tobacco_products`, `rum_distillery`, `tobacco_plantation`, `spice_plantation`, `winery`, `sugarcane_plantation` and their fields |
| 19 | `level_2d` | 75 settlers | `grain_farm`, `grain_field`, `grain_mill`, `water_mill`, `bakery` |
| 20 | `level_2e` | 100 settlers | `toolmaker` |
| 21 | `level_2f` | 120 settlers | `ore_mine`, `ore_smelter`, `small_shipyard` |
| 22 | `level_3a` | 100 citizens | `warehouse_3` |
| 23 | `level_2g` | 200 settlers | `castle`, `swordsmith`, `wall`, `gate`, `city_gate`, `watchtower`, `wooden_watchtower`, `square_1` |
| 24 | `level_3b` | 150 citizens | `gold_mine` |
| 25 | `level_3c` | 200 citizens | `tailor`, `weaving_mill`, `cotton_plantation`, `cocoa_plantation` and their fields |
| 26 | `level_3d` | 300 citizens | none |
| 27 | `level_3e` | 400 citizens | `cannon_foundry` |
| 28 | `level_3f` | 450 citizens | `deep_ore_mine` |
| 29 | `level_4a` | 250 merchants | `warehouse_4`, `goldsmith`, `square_2`, `square_3`, `ornamental_tree` |
| 30 | `level_4b` | 400 merchants | `large_castle`, `musket_maker` |
| 31 | `level_5a` | 500 merchants | `large_shipyard` |
| 32 | `level_5b` | 600 aristocrats | `fortress` |

Changing a level changes it for all of its buildings: `level_2f` at 300 settlers holds back the ore
smelter and the small shipyard along with the ore mine. Note that the level `castle` opens the
palace; the castles belong to `level_2g`, `level_4b` and `level_5b`.

The triumphal arch and the monument are reached by allowance in the original; their numbers in
`haeuser.cod` ask for 25,000 aristocrats.

## Buildings of a level

A building a package added needs the level `level` names ([own-buildings.md](own-buildings.md)):

```toml
# mods/spice/own_buildings.toml
[customs_house]
like = "anno1602:20531"
level = "spice:harbour"
```

`level = ""` lets it be built always. Without `level` it needs what `like` needs.

## Savegames

A game keeps its levels, the original's as the packages changed them and the new ones (section
`LEVL` of [o1602-save.md](../formats/o1602-save.md)), and what each player reached after the 32nd
(section `UNLK`). A game with more than 32 levels cannot be saved as a savegame of the original
(`.gam`).

## In the code

`engine/assets/include/o1602/assets/unlock_levels.hpp`: `apply_levels_file` and `level_of`;
`InfraLevel` (building_table.hpp) carries the id of a package's level. `sim::World::infra_levels()`
carries a game's levels; the game puts them into its building table (`sim::apply_infra_levels`),
which the simulation reads them from. `sim::Player::infra_more` holds the levels 33 to 255.
