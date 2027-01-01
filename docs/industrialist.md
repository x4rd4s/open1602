# The Industrialist

The Industrialist is character 5 of the improved computers. It concentrates its housing in one large capital, settles other islands to supply it, sells surplus from the start and goes to war only for a reason of its own. This page says what it does and why. The other characters are described in [computer-players.md](modding/computer-players.md).

Three rules below hold for every improved computer: [refresh turns](#every-town-gets-its-refresh), [walls at peace](#walls-at-peace) and [army and colonies in debt](#army-and-colonies-in-debt).

## Founding

- While only the ship costs, its first ship looks for the best island it can find within ten minutes: contiguous building land, then ore and a quarry near it.
- With its first town standing, it founds a timber outpost of five foresters on an island at most 90 seconds away, so that the capital's land is free for houses. The outpost becomes a supplier once its island takes a crop the capital needs.
- Alcohol comes early: settlers who have it pay 45 % tax instead of 33 %, which carries the plantation and then the tool chain.

## Growth

- `growth_capital` picks the one town that grows: surveyed land plus four tiles for each house, ties within one district by the map's order. A second town grows only after the capital found no more sites, with supplies of its own and ships to spare.
- It has no standing goal of land. Colonies come from what the capital lacks, and islands are ranked by what they can supply.
- From the merchants on the capital may add up to one district (48 houses) beyond its order while in deficit, if the settlers' taxes cover their upkeep and the gold at hand carries the loss without them.
- Ascents wait while goods the people need fall short, except the last houses to a milestone. For imported goods the hold lasts through a single delivery, until a quarter of an hour passes without a shortfall. A good nobody supplies does not hold the town.

## Production

- Ore mine, smelter and toolsmith are looked for early. Other buildings wait for missing gold or materials at most 20 minutes, and for a mine or income at most 40 minutes of the stage. An ore outpost is priced by its own buildings.
- Producers that stand idle still cost upkeep. In lasting losses with less than an hour of gold left, `shed_crops` removes one idle plantation or workshop a minute, as long as the rest covers the demand and a quarter more.
- After a sale ends a debt, needed producers start again first, the others only within the income.
- When a colony is wanted and wood for its cargo is short, another woodcutter is built.

| Behaviour | Trigger | Exceptions |
|---|---|---|
| Another toolmaker (`smith_for_iron`, `iron_waits`) | The present ones made at least three quarters of their output over the last 15 minutes, and the iron that came in plus an eighth of the stock covers one more | No site, a full tool store, no gold or tools for the building |
| Toolmakers keep running near and in debt (`tools_pay`) | The computer may sell tools | Before that they stop at the old limit |
| Near debt the city sells tools down to its own need | As above | |

## Town plan

The Industrialist saves its service plots and derives the house blocks from the map. A 6 × 6 block fits a 3 × 3 grid of lots. One opening lets the road reach the middle house.

| Behaviour | Trigger | Action | Exceptions |
|---|---|---|---|
| Reserved plots (`service_areas`) | The growth capital has a market | Plans 8 × 6 tiles for church, bath house and theatre and up to four blocks of 5 × 6 for the small services, about the market built first, and keeps to that plan. Other roads stop before them. Houses, workshops, markets and other buildings take them only on the last search before their slot is given up, and a workshop then still takes any other site by a road and a market first, even one that scores nothing; farms also avoid them with their fields until that same last search, except that a forester may plant trees there while its hut stays off the plots. Services prefer their plot unless a site elsewhere reaches more than a quarter more houses | Fewer than 336 tiles of town land about the market, or no open ground outside the work circles: no plot, and the usual search along the roads. Little more land: fewer blocks. A service that reaches the whole plot releases its place |
| Blocks begun (`house_block`) | An Industrialist town of any size has a house on a lot of a 6 × 6 block whose road lies but for seven tiles at most | Completes the block before any other house site: the missing road, the way through the opening and the middle house | Water, a building, a plot or a farm's ground on the missing road, or too little gold: the usual search |
| Open blocks (`shuts_in`) | Any Industrialist town with 48 houses and the citizens' stage | Roads seven tiles apart (6 × 6 between them). No house where it would shut in itself, a neighbour or a free lot, so a full block has eight houses and an opening | The opening stays open ground. Another building takes it only on the last search before its slot is given up. The road to the middle house runs through it |
| Road to every house (`join_town`) | Any Industrialist town, from its first house on | No house without a road of the town's network at one of its sides. A lot off the roads, except in a block begun, comes after the lots beside a road and gets its own way first; in a town without room for the plots it waits until no other lot is left. The survey completes missing ways to standing houses and public buildings, one a look, then those by which the fire crew and the doctor get to houses in their circle | A way is at most seven tiles. A house shut in on every side stays as it is |
| Farm sites (`FieldFit`) | Every pasture, plantation and grain search | Adds the ground of the farm's reach that no other producer works, up to 11 grain or 26 plantation fields, and a processor whose reach covers the site | The minimum fields are unchanged, so marginal sites still count |
| Replaced services (`drop_replaced_service`) | Every house a chapel or school serves has the church or college. A fire station qualifies only when fires are disabled. | Removes the building and reopens the house search. The planner orders no other while that holds. | One uncovered house keeps its service. New pioneers on the reclaimed site would need fire protection even if every current house had reached citizens. |
| Industry for housing (`reclaim_industry`) | The mature capital has no house site left, is not heading for debt, and a consumer good's store is full although the capital makes less than it uses, with the other cities' surplus above its coming demand and proof of supply (below) | Pulls down that good's producer on house land | Never food. Raw materials and building materials have no consumer demand, so they stay too |

### Proof of supply

`made_elsewhere` keeps the capital from building a producer, and `reclaim_industry` pulls one down. A full store and a surplus in other cities no longer suffice. By the city's goods ledger, own ships must have landed at least the inhabitants' whole demand over the last hour, less what ships took away, with a landing in each half hour. Stranded stock, one big load, a route that stopped, or less than an hour of records all fail . Local output does not count towards it, so a workshop that covers part of the demand usually stays: cautious on purpose.

## Freight

Cargo already booked or on its way counts before another ship is sent, and the time of a run is estimated from where the ship is. A planned relay needs more ship time than a direct run, so a stronger ship takes cargo over only where the first one turned away from a danger and the goods are urgent. Colonies get bricks for their farms, and a planned colony waits at most 30 minutes for its bricks.

### Own goods before the free trader

A bid for alcohol, tobacco goods, spices, cocoa or clothes is left out while own freight covers the town (`Engine::own_freight_covers`). The check sits in `want`, which every buying rule of `buy_settings` goes through: the goods the residents lack, the goods for 170 settlers and for the higher classes, and the goods that hold a rise. Both of these must hold:

- **Enough goods.** Count current stock and timely deliveries of at least 10 t each. If they fall short of the bid target, a colony must have enough to cover the balance after its own reserve and other ships' bookings.
- **Enough time.** If another trip is needed, both ports must be safe and the town's stock plus timely deliveries must last until the ship returns. A ship bringing part of the order can fetch the rest after unloading. Its estimate includes both the time to unload and the next round trip. A ship busy elsewhere counts only while current stock meets the usual delivery target.

Ships under repair never count. When the player has a yard, the check requires at least 75% hull health for a new trip. A ship already en route can still finish its delivery at 25% hull health or above. Without a yard, damage alone does not disqualify a ship.

The bid stays open or opens again when:

- the stock would run out before the ship arrives;
- no ship can go, or a port is unsafe;
- the colony is at its reserve, or has less to spare than the bid asks for;
- no run would be sent for the good;
- own runs stop below five minutes of the next rise's use, which the rise asks for (`ascent_ready`);
- the stock stayed below what the runs fill up to for a quarter of an hour, so a town never waits longer than that for a ship that does not come.

Tools, building materials, food, cloth, ore and jewellery are bid for as before, and so is everything for the other characters.

## Diplomacy

| Behaviour | Trigger | Action | Exception |
|---|---|---|---|
| Peaceful start | Always | Starts a war only for a reason (`war_motive`): an attack, a crop it lacks, or land on its capital's full island. The hardest level no longer adds wars without one. | None |
| Allies' wars | An ally asks for help, or fights its enemy | Stays neutral. The request starts no war, and an ally's war is no reason to go on with one. It no longer looks at the treaty between its ally and the target, which a player cannot see. | With a reason of its own the war plan decides as without the request, with the same level, supply, gold and army checks. |
| Attack memory | A settler player declared war on it since its own last war ended | Remembers the declaration (`war_declared_on`), however long the war has been open. For about 43 minutes after it, the attacker is not welcome on shared land, even at peace. | A war the Industrialist began is no attack on it. Pirate wars do not count. |
| Retaliation | That war is still open, the attacker has at least two cities it knows of, and its own strength at least equals the attacker's | Takes the war up on every difficulty level, before any other target. It needs no affordable colony. An island its soldiers freed counts as the war's gain (`freed_islands`, which allows a city above the limit) only if it needs that island: for the deposit its goal looks for, or for a crop whose good it lacks and grows nowhere (`needs_island`). | Its supply, gold and army checks still come first, and half an hour of rest after its last war. The easiest level spares humans, as for every character. |
| One war at a time | It fights a war of its own, and another player is at war with it | Offers that player peace whatever its mood, and signs any offer. If that player declared the war, it is remembered (`Strategy::grievances`) until a war of the Industrialist's own with it ends. | None |
| Settling later | A remembered attacker, half an hour after the last war ended | The remembered attack alone is a reason for war and may break a peace signed meanwhile, with the same checks as any other retaliation: difficulty, `computer_wars`, supply, gold, army, strength and reach | A signed peace holds until all checks pass. An ally is never attacked, nor a former ally during the truce. The attacker's last known city is spared. An open offer of peace is signed first, and an offer during the settling war ends it. |
| Rival preservation | Retaliation, with one known city of the attacker left | Starts no war, or ends the running one and offers peace | It goes on if it needs that city's crop or land. |
| Peace when the objective ends | At each war look (10 minutes), and at once when the target offers peace | Without a reason left it ends the war. It signs any offer while it wages no war on that player, whatever its mood. | Goes on while the crop or land is still needed. |
| No war from mood | A human at peace, mood below -90 or falling by more than 60 | No declaration and no bribe to the pirates | None |
| Trade | Peace with a human that has an inhabited city it knows of | Offers trade whatever the mood or the partner's size, accepts any offer, and never cancels a treaty because of its mood | No new offer for about 16 minutes after the partner cancelled a treaty. A cancellation that came with a declaration of war does not count once peace is signed. |
| Shared land | A partner (alliance, or peace with trade) has or wants a city on its island, and the island has room for another (`room_beside`, 300 free tiles) | The shared mood penalty of 200 and the memory of the founding are left out. Asked, it tolerates the founding. | With less room the shared penalty returns, except for allies. Troops of the partner on the island still count. |
| Needed land | The capital's island has under 300 free tiles, a player it does not treat as a partner holds a city there, and is not stronger | Wars from level 2 on, as for a crop | Never on an ally. |

## War

- **Defence.** It tries to save every settlement. Trade ships carry cannons, and a stone tower is built near landed soldiers, with buildings and trees between that delay them.
- **Fleet.** At most eight ships go against a fleet, two or three lie off an enemy's yard. Ships fire at the biggest warship first and leave a fight at 28 % of their hull. It pays the pirates rather than attack their nests.
- **Landing.** Cannoneers land together. The force counts the towers over every market and the Kontor of the town, so that the party can carry out the orders it gets ashore.
- **Siege.** Towers that threaten the party fall first, one far off waits.
- **Afterwards.** The war's army is dismissed, the fleet stays. After losing its capital it rebuilds first.
- **Enemy teams.** A fixed enemy team is reason enough, fought as the other improved computers do. Ships with goods aboard join no attack, and none starts while goods its people run out of lack a ship.

## Every town gets its refresh

A busy town could take the shared clock over and over while others kept stale prices, taxes and production settings. This rule applies to every Improved computer.

Each town takes one refresh a round (`Engine::refresh_turn`):

- A town that had its refresh leaves the next one to a town that still waits, and goes on with its stage meanwhile.
- When no town waits any more, the round ends and the next refresh goes to whichever town is visited.
- Only towns the computer still owns and is not giving up count as waiting, so a lost or abandoned town cannot hold up a round. A new town joins at its first visit.
- The hourly new start begins a new round.

The shared clock stays, so there are never more refreshes than before. A computer with one town behaves as before.

## Walls at peace

Paying for a fresh run of walls as soon as the treasury recovered could put a town back in debt within minutes.

At peace an improved computer also needs its budget's consent (`builds_walls`), asked once per sweep:

- **Income:** the lower of the budget's income and taxes less running costs and army. Sales do not count, purchases do.
- **Reserves:** the gold of a founding planned or under way, and of the first small shipyard while it saves for one.
- **Cost:** the five walls or gates one sweep may order, at the dearer price of the two. They are paid together at its end.

The budget does not apply during a war with a human or another computer still playing, for 30 seconds after an attack on the town being visited, or while enemy soldiers stand in one of its towns. The pirates' war alone does not count: they are at war with everyone who does not pay.

The wartime rule (16 t of bricks), raid towers and market towers are untouched. The peacetime conditions of 4,000 gold and 40 t of bricks remain. Gates a computer would add at peace follow the same rule as walls.

## Army and colonies in debt

Without a war target an improved computer dismisses soldiers above its budget once its income is negative with and without trade. Under a threat it does so only when the debt passes 2,000 gold, and not between fixed teams. The smallest army and a scenario's forces stay, and nobody is dismissed while enemy soldiers stand in one of its towns. A colony without people can be given up at a smaller loss than others, unless it is the home or supplies it.

## Rules and savegames

The rule key 69 enables the character, which no new game does yet ([o1602-save.md](formats/o1602-save.md)); a saved game without it keeps its characters. The versions of the computers' state are listed in [o1602-chunk.md](formats/o1602-chunk.md#simu): each is written only while what it adds is in use. An unfinished refresh round is one of them, so any game in which an improved computer has several towns can need it, and an older Open1602 then lets its computers look at the world anew.

## Measuring a change

See [ai-measurement.md](ai-measurement.md). `o1602-tool bench --industrialists 0` leaves the character out of a new game, `1` lets it be dealt; `o1602-tool aggressor` shows who got which character. Compare the same seeds, start timings and seats.
