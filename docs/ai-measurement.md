# Measuring the computer players

A change to the improved computers goes in when it is shown to do what it should, and when it makes
nothing worse. Games of the computers vary a lot by chance alone: delaying every computer's first
step by one to three steps (50 to 150 ms of game time) moved the inhabitants of 18 test games by
−7 to +0 % in all and by up to ±28 % in a single game, and made players collapse or recover. A
single run therefore says little, and the end totals least of all. The rules below, and the tools
that hold them, follow from that.

## Stages

1. **Mechanism.** A change first shows on two or three games chosen for it, in diagnostic runs,
   that it does what it is for: more farms where food runs short, more gold in hand at a founding,
   fewer orders that never end. At most 3 games and 400 minutes. When the effect lies later in a
   game, the runs start from a save written shortly before it; both arms start from the same save,
   and the 400 minutes count from there.
2. **Metric.** The decision metrics on short runs (at most 400 minutes, one phase each): numbers
   taken where the decision happens, such as the gold at a founding, a city's food balance an hour
   after its shortfall began, a new farm's output against its rate, the share of players who
   collapse. Not the inhabitants at the end.
3. **Final.** The changes that passed are measured together, at full length (600 minutes on the
   standard games, 1200 on the long ones), with at least 4 phases on standard games and 8 on long
   ones. Only when the bundle fails is it taken apart.

A phase is a run with every computer's first step delayed by that many steps
(`o1602-tool bench --ai-phase N`); phase 0 is the plain game.

## Verdict

Per set of games the verdict compares each arm with the base arm over the phases: the mean, and the
standard error of the difference from the spread of both. A difference of more than two standard
errors in the better direction is a gain, one of more than two in the other direction is worse, and
anything between is no measurable effect. The inhabitants are only checked for harm: an arm must not
be worse. Collapses count as a rate per player and run. A collapse is a player whose inhabitants end below
70 % of their peak: a measurement constant, the definition the noise band above and every earlier
run used, so that the rates stay comparable. A report with one phase (every mechanism run) says so
(`"evidence": "mechanism, n=1, no significance"`): it shows a direction, not a measured gain.
A metric marked `decides = false` is reported beside them but decides nothing, such as how often
the event a decision metric measures happens at all. A run with nothing to measure for a metric (a
mean over no events) gives it as `"n/a"`; the verdict leaves that run out of the metric and reports
how many runs per arm it left out, so that a mean per event does not hide its count.
A final run passes when no set and no decision metric is worse; a mechanism run passes when its
metrics move the right way.

## Tools

Set `O1602_AI_LOG=1` to trace the computers to stderr. Every decision is logged. For each player,
city and good, the log skips repeat `value build` or `value supply` lines for ten game minutes
after writing that kind of line. Valuations in one tick share the city's forecast without the
action. Use `O1602_AI_LOG=full` for every valuation with a fresh forecast each time.

- `tools/measure/measure.py` checks a plan (`check`), lists its runs (`jobs`), collects the
  results (`collect`) and gives the verdict (`verdict`). It refuses a plan that breaks its stage's
  rules, results of another plan or of a plan changed after the runs, runs or metrics that are
  missing, and a final plan whose changes do not name a passed mechanism report by its hash.
- `tools/measure/run.sh PLAN.toml ARM=/path/to/o1602-tool ...` runs a committed plan on this
  machine: not while the game runs (no new run starts while a person plays; the pause is logged), only into a new folder under `/tmp`, headless and silent, and
  without writing to any repository.
- `tools/check_ai_constants.py` fails a pull request that brings a new number or named value into
  the computer players' code, the balance values or the balance files. A value that follows from
  others goes into `tools/ai_constants_allowlist.txt` with what it is derived from.
- `tools/check_ai_view.py` fails a pull request that adds a read of the world's objects (cities,
  islands, units, ships, buildings, players) to the decision code outside `ai::View`. A read that
  is the computer's own, a rule or bookkeeping carries its class (eigen, gesehen, Regel, Buchung)
  in an `// ai-view: CLASS: why` comment or in `tools/ai_view_allowlist.txt`; what a human does
  not see goes through `View::omniscient_level()`.
- The golden hashes of the unit tests (one per platform, `ctest`) keep "as in the original" the same.

## A plan

```toml
stage = "mechanism"            # mechanism, metric or final
base = "main"
question = "Do hungry home cities find farm sites off their roads?"

[[arm]]
name = "main"
[[arm]]
name = "offroad"

[phases]
long = 1

[start]                        # optional: the save both arms start from
save = "l-g12-404-m400.o1602"
sha256 = "…"

[[game]]
name = "L-g12-404"
set = "long"
players = 12
world = "2500x1800"
seed = 404
level = 3                      # the difficulty, 0 to 3; required
minutes = 400

[[metric]]
name = "food_balance_gap60"    # t/min of the hungry home cities an hour after their shortfall
better = "higher"

# A final plan also names each change and its passed mechanism report:
# [[change]]
# name = "offroad"
# report = "reports/offroad-mechanism.json"
# sha256 = "…"
```

Every game names its difficulty `level` (0 to 3); `measure.py` refuses a plan without it. The level
changes more than what the computers see (below the hardest only what a player sees): the world's
ore, crops and treasures, droughts and the pirates' cannons, how often a computer looks at its
strategy and how hard it presses, its army and fleet targets, its iron mines and its city limit.
So a level has its own noise band, and a change is measured on the level its question is about.
Changes to what the computers may know are measured at level 2, with one game at level 3 as a
control that must stay identical.

`bench` seats no human: every human seat is handed to a computer. `--human-seat P` gives seat P back
to a person who gives no commands, so that the computers' rules about humans (their army and fleet
targets, the threat of a human, a war on a human) meet a human's city, army and ships. Such a human
is taken over from a savegame made by the computers at the same level, at a minute when the seat has
an army and a warship. It builds nothing and answers nothing, so it falls behind: decisions about it
are read in the first one or two hours after the save, and its inhabitants and gold are reported
over the run.
In a plan a game names its own start save and the seat (`save`, `sha256`, `human_seat`), so that
each game starts from its own computers' save. A final run otherwise starts with the world; a game
with a human seat starts from its save. A change about humans (what the computers know of them, war
and peace with them) passes its final gate only with such games, against a noise band of the same
games.

The evaluation that computes the decision metrics from the runs' logs writes them per run as
`ARM/PHASE/GAME.metrics.json` (`{"food_balance_gap60": 0.4}`); `measure.py collect` then binds them
to the plan's hash.
