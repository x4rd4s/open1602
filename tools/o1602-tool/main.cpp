// SPDX-License-Identifier: GPL-3.0-or-later
//
// o1602-tool - inspect and convert original Anno 1602 data files, make own worlds, measure the
// simulation. usage() below lists every command with its options (o1602-tool without arguments
// prints it). The commands for the original's files:
//
//   o1602-tool chunks     <file>                         list chunks of any chunk container
//   o1602-tool cod        <file.cod> [out.txt]           decode a .cod script to UTF-8 text
//   o1602-tool cod-dump   <file.cod> [--predefined haeuser|figuren|none] [--type NAME]
//                                                        interpret a .cod script and print its records
//   o1602-tool bsh-info   <file.bsh|.zei>                list sprites
//   o1602-tool bsh-export <file.bsh|.zei> <outdir> [--palette FILE] [--sheet] [--first N] [--count N]
//   o1602-tool islands    <file.scp|.szs|.szm|.gam|.o1602> list islands and tile statistics
//   o1602-tool savegames                                 list savegames (names from Game.dat)
//   o1602-tool render-island <file.scp|.szs|.gam> <out.png> [--island N] [--zoom 0|1|2]
//                            [--rotation 0-3] [--anim N] [--no-template] [--base FILE.scp]
//                                                        render an island (needs ANNO1602_DIR)
//   o1602-tool render-world <file.szs|.gam> <out.png> [--zoom 0|1|2] [--rotation 0-3] [--time MS]
//                           [--tile X,Y] [--size WxH] [--owners]
//                                                        render the world map or a part of it
//   o1602-tool export, new-world, bench, scenario, smk, bk2, webm, state, check-mod,
//   export-island, window-sheet, season-sheet, aggressor see usage()
//
// The palette defaults to $ANNO1602_DIR/TOOLGFX/STADTFLD.COL.
//
// The commands live in formats.cpp, mods.cpp, savegames.cpp, render.cpp, scenario.cpp, templates.cpp,
// video.cpp, windows.cpp and seasons.cpp (declared in tool.hpp).

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <string>
#include <string_view>

#include "tool.hpp"

#include "o1602/assets/game_directory.hpp"

namespace o1602::tool {

int fail(const annokit::core::Error& error) {
    std::fprintf(stderr, "error: %s\n", error.message.c_str());
    return 1;
}

int usage() {
    std::fputs(
        "usage:\n"
        "  o1602-tool chunks     <file>\n"
        "  o1602-tool cod        <file.cod> [out.txt]\n"
        "  o1602-tool cod-dump   <file.cod> [--predefined haeuser|figuren|none] [--type NAME]\n"
        "  o1602-tool bsh-info   <file.bsh|.zei>\n"
        "  o1602-tool bsh-export <file.bsh|.zei> <outdir> [--palette FILE] [--sheet] [--first N] [--count N]\n"
        "  o1602-tool islands    <file.scp|.szs|.szm|.gam|.o1602>  (.o1602 needs ANNO1602_DIR)\n"
        "  o1602-tool template-stats [--count N]           (the island templates' tiles, rivers and rocks;\n"
        "                                                   N maps of templates with rivers, needs ANNO1602_DIR)\n"
        "  o1602-tool savegames                               (names from Game.dat, needs ANNO1602_DIR)\n"
        "  o1602-tool export    <in.gam|in.o1602> <out.gam> [--via-own]  (needs ANNO1602_DIR)\n"
        "  o1602-tool set-rules <in.o1602> <out.o1602> --more-kontors on|off [--mods FOLDER]\n"
        "                       (a copy of a savegame with a game setting changed, otherwise as saved;\n"
        "                        out must not exist; needs ANNO1602_DIR; --mods: a game with packages)\n"
        "  o1602-tool aggressor <in.o1602> [<out.o1602>] [--player N] [--character 1-5] [--overwrite]\n"
        "                       [--mods FOLDER]\n"
        "                       (lists the computer players and their characters; with out, a copy of the\n"
        "                        savegame with every computer, or player N, an aggressor or --character N\n"
        "                        (1 trader, 2 conqueror, 3 settler, 4 aggressor, 5 industrialist); improved computers\n"
        "                        only, not a scripted faction's; out must not exist unless --overwrite;\n"
        "                        needs ANNO1602_DIR)\n"
        "  o1602-tool new-world <out.gam|out.o1602> [--level 0-3] [--seed N] [--world WxH] [--players N]\n"
        "                       [--island-count C] [--villages C] [--volcano-islands C] [--island-sizes S]\n"
        "                       [--gold-islands N] [--together] [--island-shapes templates|mixed|own]\n"
        "                       [--island-preset P] [--island-land PERCENT] [--island-min N] [--island-max N]\n"
        "                       [--island-spread S] [--island-gap G] [--island-coast C] [--island-outline O]\n"
        "                       [--island-forest F] [--island-mountains M] [--without-original]\n"
        "                       [--mods FOLDER]\n"
        "                       (an own world as a new game, 1-4 players in a .gam, more in a .o1602; C "
        "none|few|normal|many, S small|mixed|large,\n"
        "                        N islands with gold, default by the level; shapes: the original's templates,\n"
        "                        islands of their own shape or both; the landscape of islands of their own\n"
        "                        shape as in open1602 --help; written as a savegame; --without-original: a .o1602\n"
        "                        without the original's file it was made from, for a map to pass on; --mods:\n"
        "                        the island templates of the packages of that folder too)\n"
        "  o1602-tool bench     [<file.gam|.o1602>] [--players N] [--world WxH] [--seed N] [--level 0-3]\n"
        "                       [--minutes M] [--period M] [--repeat N] [--wall] [--out file.o1602]\n"
        "                       [--mods FOLDER] [--computer-cities original|scaled] [--ai classic|open1602]\n"
        "                       [--per-player] [--reveal none|original|all] [--reveal-resources] [--ai-phase N]\n"
        "                       [--ai-no-raw-colonies] [--industrialists 0|1] [--more-kontors]\n"
        "                       [--reload-at M] [--reload-minutes N] [--reload-every T] [--human-seat P] [--army N]\n"
        "                       [--victory-islands N] [--victory-eliminate 0|1] [--victory-computers 0|1] "
        "[--victory-all 0|1]\n"
        "                       [--out-stages DIR] [--teams 1,1,2,2]\n"
        "                       (runs a game headless, every player a computer; tick times per period and step,\n"
        "                        CPU time of the game thread unless --wall, the fastest of N runs per tick;\n"
        "                        state hash, savegame, peak memory; default: new own world, 8 players, 600 min;\n"
        "                        without --world as large as a multiplayer game of that many players; --mods: with\n"
        "                        the rules of the packages of that folder, a savegame keeps its own; "
        "--computer-cities:\n"
        "                        a new world's computers found four cities as in the original, or scaled;\n"
        "                        --ai classic: a new world's computers as the original's; --per-player: each\n"
        "                        player's cities, inhabitants, gold, units and castles per period; --reveal,\n"
        "                        --reveal-resources: a new world's towns or every island's resources known;\n"
        "                        --ai-phase: each computer's first step N steps later, for tools/measure;\n"
        "                        --ai-no-raw-colonies: improved computers found no colony without houses (P2.9);\n"
        "                        --more-kontors: a new world's cities may have further Kontors;\n"
        "                        --industrialists: a new world's improved computers can draw the industrialist (1,\n"
        "                        default) or not (0, the legacy pool);\n"
        "                        --human-seat: player P a human who gives no commands, to measure the\n"
        "                        computers against a human's city, army and ships (best from a savegame);\n"
        "                        --reload-at: at the end of minute M saves, loads and runs both games side by side\n"
        "                        for N minutes (default 10), naming the sections that come to differ; --army: N land\n"
        "                        units for each settler player at its warehouse, sent across their islands in\n"
        "                        groups every 30 s, with how they walk: stops on the way, tempo, arrival;\n"
        "                        --victory-*: a new world's victory conditions, the islands share in percent, all "
        "opponents\n"
        "                        defeated, whether\n"
        "                        computers can win, all conditions or any; each win prints \"won: player P at minute "
        "M\";\n"
        "                        --teams: the fixed teams of the players by slot, 0 for none;\n"
        "                        --out-stages: a savegame DIR/m<minute>.o1602 after each minute in which a city\n"
        "                        first has houses of a higher class, with a \"stage:\" line for each such city)\n"
        "  o1602-tool scenario  info|convert|check ...  (Open1602's scenarios; o1602-tool scenario lists the options)\n"
        "  o1602-tool smk        <file.smk> [--png DIR] [--every N] [--wav TRACK OUT.wav]\n"
        "                        (Smacker video: header, decode all frames; frames as PNG, a track as WAVE)\n"
        "  o1602-tool bk2        <file.bk2> [--png DIR] [--every N] [--wav TRACK OUT.wav]\n"
        "  o1602-tool webm       <file.webm> [--png DIR] [--every N] [--wav TRACK OUT.wav]\n"
        "                        (Bink 2 video: header, decode all frames and their time; frames as PNG, a\n"
        "                         track as WAVE)\n"
        "  o1602-tool state      <file.gam|.szs|.o1602> [--wares] [--production] [--buildings] [--summary]\n"
        "                        [--towns] [--town-maps] [--city-metrics] [--town-instances]\n"
        "                        [--mods FOLDER]\n"
        "                        (players, cities, warehouses, production, ships, deer; .o1602 needs\n"
        "                        ANNO1602_DIR; --buildings: a .o1602's buildings of each player; --summary: a\n"
        "                        .o1602's cities, houses, inhabitants, woodcutters, trees and stock of each player;\n"
        "                        --towns: each town's houses, markets, roads, fields by houses, houses without\n"
        "                        market or services; --town-maps: and a map of each town as text;\n"
        "                        --city-metrics: how each city is built (roads, reach, needs, work areas,\n"
        "                        suppliers, use of its producers); --town-instances: every building of the towns, one\n"
        "                        line each, with its kind, radius, service and catchment;\n"
        "                        --mods: with the buildings of the packages of that folder)\n"
        "  o1602-tool render-island <file.scp|.szs|.gam> <out.png> [--island N] [--zoom 0|1|2] [--rotation 0-3]\n"
        "                           [--anim N] [--no-template] [--base FILE.scp]\n"
        "  o1602-tool render-world <file.szs|.gam> <out.png> [--zoom 0|1|2] [--rotation 0-3] [--time MS]\n"
        "                          [--season 0-3]  (0 spring, 1 summer (default), 2 autumn, 3 winter)\n"
        "                          [--season-change P]  (P percent of the way from the season before)\n"
        "                          [--tile X,Y] [--size WxH] [--owners] [--original-sheets] [--original-flags]\n"
        "                          [--original-data] [--banner P:RRGGBB] [--simulate SECONDS] [--walkers]\n"
        "                          [--reveal none|original|all] [--mods FOLDER]\n"
        "                          [--build \"ID@X,Y[,R];...\"]  (world tiles, for the first human player)\n"
        "                          (default: whole world at zoom 2; --simulate: run the economy first; "
        "--original-sheets: no figures where the\n"
        "                          original has no graphics for them; --original-flags: the original flag\n"
        "                          images instead of the tinted generic flag; --original-data: without the\n"
        "                          corrections of the original's data, D-001 ...; --mods: with the pictures of\n"
        "                          the packages of that folder)\n"
        "  o1602-tool window-sheet <out dir>  (a picture per lit building: its sprites, and below\n"
        "                       them the windows found, in magenta; needs ANNO1602_DIR)\n"
        "  o1602-tool season-sheet <out dir> [--zoom 0|1|2] [--season 0-3] [--nature]  (a picture per\n"
        "                       building, with --nature per field, forest and coast: its sprites in summer,\n"
        "                       below in the season, 3 winter by default; in winter also docks.png, a field\n"
        "                       of docks in summer and in winter; needs ANNO1602_DIR)\n"
        "  o1602-tool check-mod <mods folder> [--json]  (reads its packages as the game does and lists\n"
        "                       every problem; exit code 1 if there is one; needs ANNO1602_DIR; --json:\n"
        "                       packages and problems as one JSON object, with file and line)\n"
        "  o1602-tool export-island <in.gam|.szs> <island number> <out.scp>  (an island of its own shape\n"
        "                       with all its tiles as an island file of a package, islands.toml)\n",
        stderr);
    return 2;
}

annokit::core::Result<assets::Palette> load_palette(const Args& args) {
    if (const auto it = args.options.find("--palette"); it != args.options.end()) {
        return assets::Palette::load(fs::path(it->second));
    }
    auto dir = assets::GameDirectory::from_environment();
    if (!dir) {
        return annokit::core::make_error(annokit::core::ErrorCode::NotFound,
                                         "no --palette given and " + dir.error().message);
    }
    const auto path = dir->resolve("toolgfx/stadtfld.col");
    if (!path) {
        return annokit::core::make_error(annokit::core::ErrorCode::NotFound, "TOOLGFX/STADTFLD.COL not found");
    }
    return assets::Palette::load(*path);
}

/// A command and the options it knows, each with a blank after it.
struct Command {
    std::string_view name;
    int (*run)(const Args&);
    std::string_view options;
};
constexpr Command kCommands[] = {
    {"chunks", cmd_chunks, ""},
    {"cod", cmd_cod, ""},
    {"cod-dump", cmd_cod_dump, "--predefined --type "},
    {"bsh-info", cmd_bsh_info, ""},
    {"bsh-export", cmd_bsh_export, "--count --first --palette --sheet "},
    {"islands", cmd_islands, ""},
    {"template-stats", cmd_template_stats, "--count "},
    {"savegames", cmd_savegames, ""},
    {"export", cmd_export, "--via-own "},
    {"set-rules", cmd_set_rules, "--mods --more-kontors "},
    {"aggressor", cmd_aggressor, "--character --mods --overwrite --player "},
    {"new-world", cmd_new_world,
     "--gold-islands --island-coast --island-count --island-forest --island-gap --island-lakes --island-land "
     "--island-max --island-min --island-mountains --island-outline --island-preset --island-shapes --island-sizes "
     "--island-spread --island-veins --level --mods --players --seed --together --villages --volcano-islands "
     "--without-original --world "},
    {"bench", cmd_bench,
     "--ai --ai-no-raw-colonies --ai-phase --army --computer-cities --human-seat --industrialists --level --minutes "
     "--mods "
     "--more-kontors --out --out-stages --per-player --period --players --reload-at --reload-every --reload-minutes "
     "--repeat --reveal "
     "--reveal-resources --seed --teams --victory-all --victory-computers --victory-eliminate --victory-islands --wall "
     "--world "},
    {"scenario", cmd_scenario, "--author --language --name --original-limits --stars "},
    {"smk", cmd_smk, "--every --png --wav "},
    {"bk2", cmd_bk2, "--every --png --wav "},
    {"webm", cmd_webm, "--every --png --wav "},
    {"state", cmd_state,
     "--buildings --city-metrics --mods --production --summary --town-instances --town-maps --towns --wares "},
    {"render-island", cmd_render_island, "--anim --base --island --no-template --rotation --zoom "},
    {"render-world", cmd_render_world,
     "--banner --build --mods --original-data --original-flags --original-sheets --owners --reveal --rotation --season "
     "--season-change --simulate --size --tile --time --walkers --zoom "},
    {"window-sheet", cmd_window_sheet, ""},
    {"season-sheet", cmd_season_sheet, "--nature --season --zoom "},
    {"check-mod", cmd_check_mod, "--json "},
    {"export-island", cmd_export_island, ""},
};

}  // namespace o1602::tool

int main(int argc, char** argv) {
    using namespace o1602::tool;
    if (argc < 2) {
        return usage();
    }
    const std::string_view command = argv[1];
    const Args args(argc, argv);
    if (!args.problems.empty()) {
        for (const std::string& p : args.problems) {
            std::fprintf(stderr, "error: %s\n", p.c_str());
        }
        return 2;
    }
    const auto it = std::ranges::find(kCommands, command, &Command::name);
    if (it == std::end(kCommands)) {
        return usage();
    }
    // A mistyped option would otherwise do nothing, and the command something else than asked for.
    for (const auto& [option, value] : args.options) {
        if (it->options.find(std::string(option) + " ") == std::string_view::npos) {
            std::fprintf(stderr, "error: %s has no option %s\n", argv[1], std::string(option).c_str());
            return 2;
        }
    }
    return it->run(args);
}
