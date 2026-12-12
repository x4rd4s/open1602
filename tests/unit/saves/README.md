# Stored savegames of the save tests

Small synthetic games, without any original data (a building table of three records written in
the test, two islands of grass, four players, a few ships and soldiers), saved by Open1602 as
it was on 2026-10-24 with the state of the running game (section SIMU) in each of its earlier
versions 1 to 6. `test_save_game.cpp` ("games of every earlier state version load") loads each
one, runs it 200 ticks and compares the world with the hash those versions gave.

They stand for files players keep: never regenerate them with the current code. When a format
changes, add the new version's file next to them instead.

`aist-v21.bin` is the computers' state alone (section AIST's payload) of version 21, written by
commit 944a9cb1 (the aggressor's first version) for the two computers of `test_ai_arena.cpp`'s
arena after a minute, the second made an aggressor. "the computers' state of version 21
(944a9cb1) loads and saves the same bytes" reads it.
