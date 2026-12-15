# Aggressor war savings ? 2026-12-12

Completed the pending change after review-round-5 commit `d0b57657`. Only the aggressor's war declaration and periodic war review may count ten minutes of trade-adjusted earned income toward a room colony it is already saving for. Reservations and cushion still apply. Delivery and horizon forecasts are unchanged; actual founding still requires cash now. No odds or runway changes.

Validation: CI build passed; full unit suite (`o1602_tests --no-data`) ran 1,891 tests: 1,889 passed, two known failures (updater installation and history-edition user-folder discovery), 16 skipped. The extended savings regression passed, including unchanged founding, insufficient income, blocked island, city cap, other character, and failed delivery forecast. Both AI checks against `bfc6f5a0` and `git diff --check` passed. An initial broader data-inclusive run was stopped after installed-game-data mismatches; it is not counted as unit-suite evidence.

## Benchmarks

All four exited successfully. Same prior-session inputs: `base4.o1602` (pmix) and `aggr4.o1602` (paggr), each continued 280 minutes with period 70 and idle human seat 3; fresh seed 11 with eight players for 300 minutes, period 100; seed 5 with eight players on 1100x800 for 300 minutes, period 100. Fresh games hand the human seat to AI. Original save inputs remain in the prior session's scratchpad; they were read only. Commands used `o1602-tool bench`, `--per-player`, `ANNO1602_DIR=D:\GAMES\ANNO1602`, and `O1602_AI_LOG=1`. Raw outputs and the runner are in `build/ci/resume-benches` and `build/ci/resume-bench.py` (local, ignored).

| Scenario | Aggressor IDs | Surprise wars: human / AI | Final cities: aggressors / other active AI | Bankruptcies logged |
|---|---|---|---|---|
| pmix | 0, 2 | 0 / 0 | 8 / 11 | 0 |
| paggr | 0, 1, 2, 7, 8, 9, 10 | 0 / 0 | 22 / 0 | 0 |
| fresh11 | 8, 9 | 0 / 1 | 8 / 14 | 0 |
| large5 | 3, 10 | 0 / 0 | 6 / 13 | 0 |

City totals exclude idle human seat 3 in the savegame runs. In fresh11, aggressor 8 declared on AI 10 at 17,252 seconds; aggressor 9 joined its ally 10 against 8 at 17,742 seconds. Neither war logged an end before the 18,000-second cutoff. In pmix, conqueror 8 declared on aggressor 2 at 17,952 seconds and remained at war at cutoff. In large5, non-aggressors 2 and 0 declared on 10 and 1, respectively; each ended its war after ten minutes because it could not settle what it razed. Paggr had no declarations.

## Surprise-war blocking histogram

Counts are logged evaluations, not distinct wars or time percentages. The first failing gate is recorded.

| Gate | pmix | paggr | fresh11 | large5 |
|---|---:|---:|---:|---:|
| alcohol runway | 76 | 331 | 95 | 25 |
| an army its economy does not carry | 0 | 1 | 1 | 1 |
| arming | 48 | 168 | 91 | 106 |
| cloth runway | 2 | 18 | 0 | 0 |
| could not settle what it razes | 225 | 102 | 52 | 70 |
| home food | 8 | 0 | 0 | 0 |
| landing gold | 185 | 919 | 223 | 179 |
| no main city | 53 | 262 | 96 | 87 |
| out of gold | 76 | 554 | 122 | 236 |
| the roll | 0 | 0 | 2 | 0 |

## Debt

Counts below are repeated `in debt` log observations, not distinct insolvencies.

- pmix: player 0: 8, player 1: 12, player 2: 8, player 7: 5, player 8: 60, player 10: 11 (104 total).
- paggr: player 0: 4, player 2: 113, player 7: 16, player 8: 28, player 9: 29, player 10: 99 (289 total).
- fresh11: player 0: 24, player 2: 12, player 7: 55, player 9: 22, player 10: 18 (131 total).
- large5: player 0: 11, player 1: 12, player 2: 1, player 3: 52, player 7: 8, player 8: 13, player 9: 14, player 10: 100 (211 total).

All active AI players ended positive in pmix, paggr and fresh11. In large5, aggressor 10 ended with -1,965 gold and one city; aggressor 3 had six gold and five cities. The idle human in pmix/paggr ended with -3,523 gold. No bankruptcy was logged in any scenario.

Wars remain rare. This is the agreed stopping point; no further tuning was applied.
