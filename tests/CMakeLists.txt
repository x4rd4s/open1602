# SPDX-License-Identifier: GPL-3.0-or-later

add_executable(o1602_tests
    test_main.cpp
    unit/test_assets.cpp
    unit/test_cod_parser.cpp
    unit/test_history_edition.cpp
    unit/test_data_fixes.cpp
    unit/test_commands.cpp
    unit/test_island_render.cpp
    unit/test_world_render.cpp
    unit/test_banner_art.cpp
    unit/test_baked_shadow.cpp
    unit/test_graphics_preloader.cpp
    unit/test_players_ships.cpp
    unit/test_carts.cpp
    unit/test_ships.cpp
    unit/test_diplomacy.cpp
    unit/test_balance.cpp
    unit/test_editor.cpp
    unit/test_editor_fairness.cpp
    unit/test_editor_goals.cpp
    unit/test_editor_islands.cpp
    unit/test_editor_players.cpp
    unit/test_start_places.cpp
    unit/test_editor_random.cpp
    unit/test_editor_resources.cpp
    unit/test_editor_special.cpp
    unit/test_editor_terrain.cpp
    unit/test_computer_orders.cpp
    unit/test_climates.cpp
    unit/test_factions.cpp
    unit/test_diplomacy_strip.cpp
    unit/test_military.cpp
    unit/test_market_capture.cpp
    unit/test_neutral_buildings.cpp
    unit/test_naval.cpp
    unit/test_pirates.cpp
    unit/test_explore.cpp
    unit/test_vision.cpp
    unit/test_map_veil.cpp
    unit/test_day_light.cpp
    unit/test_flowers.cpp
    unit/test_season_fade.cpp
    unit/test_seasons.cpp
    unit/test_windows.cpp
    unit/test_weather.cpp
    unit/test_weather_sounds.cpp
    unit/test_world_plan.cpp
    unit/test_figures.cpp
    unit/test_production.cpp
    unit/test_logistics.cpp
    unit/test_raw_producers.cpp
    unit/test_consumption.cpp
    unit/test_goods_statistics.cpp
    unit/test_cheat_console.cpp
    unit/test_goods_window.cpp
    unit/test_relations_window.cpp
    unit/test_random.cpp
    unit/test_houses.cpp
    unit/test_island_events.cpp
    unit/test_island_shapes.cpp
    unit/test_construction.cpp
    unit/test_build_tool.cpp
    unit/test_tool_publish.cpp
    ${PROJECT_SOURCE_DIR}/tools/o1602-tool/publish.cpp
    unit/test_order_questions.cpp
    unit/test_name_edit.cpp
    unit/test_names.cpp
    unit/test_tile_status.cpp
    unit/test_app_settings.cpp
    unit/test_updater.cpp
    unit/test_json.cpp
    unit/test_online_service.cpp
    unit/test_command_line.cpp
    unit/test_game_folder.cpp
    unit/test_display_settings.cpp
    unit/test_command_sink.cpp
    unit/test_event_presenter.cpp
    unit/test_example_package.cpp
    unit/test_fertility_view.cpp
    unit/test_catchment_view.cpp
    unit/test_messages.cpp
    unit/test_map_gestures.cpp
    unit/test_touch_gestures.cpp
    unit/test_key_help.cpp
    unit/test_gamepad.cpp
    unit/test_keys_menu.cpp
    unit/test_screen_keyboard.cpp
    unit/test_selection.cpp
    unit/test_minimap_picture.cpp
    unit/test_minimap_sweep.cpp
    unit/test_selection_panels.cpp
    unit/test_side_panels.cpp
    unit/test_stock_notes.cpp
    unit/test_options_panel.cpp
    unit/test_drag_path.cpp
    unit/test_deer.cpp
    unit/test_disasters.cpp
    unit/test_volcanoes.cpp
    unit/test_ambient.cpp
    unit/test_combat_effects.cpp
    unit/test_units.cpp
    unit/test_save_game.cpp
    unit/test_limits.cpp
    unit/test_match.cpp
    unit/test_missions.cpp
    unit/test_scores.cpp
    unit/test_end_screen.cpp
    unit/test_audio.cpp
    unit/test_ui.cpp
    unit/test_build_menu.cpp
    unit/test_goods.cpp
    unit/test_resident_classes.cpp
    unit/test_package_graphics.cpp
    unit/test_package_icons.cpp
    unit/test_building_looks.cpp
    unit/test_mod_check.cpp
    unit/test_package_flags.cpp
    unit/test_package_interface.cpp
    unit/test_figure_looks.cpp
    unit/test_game_scripts.cpp
    unit/test_unlock_levels.cpp
    unit/test_own_buildings.cpp
    unit/test_own_figures.cpp
    unit/test_game_content.cpp
    unit/test_package_scenarios.cpp
    unit/test_tutorial.cpp
    unit/test_localization.cpp
    unit/test_unit_selection.cpp
    unit/test_video.cpp
    unit/test_net.cpp
    unit/test_cursor_resource.cpp
    unit/test_endless_setup.cpp
    unit/test_victory.cpp
    unit/test_multiplayer_menu.cpp
    unit/test_blueprint_window.cpp
    unit/test_touch_bar.cpp
    unit/test_templates.cpp
    unit/test_editor_chrome.cpp
    unit/test_editor_panel.cpp
    unit/test_chat_window.cpp
    unit/test_main_menu.cpp
    unit/test_sea_paths.cpp
    unit/test_land_paths.cpp
    unit/test_world_generator.cpp
    unit/test_new_game.cpp
    unit/test_ai.cpp
    unit/test_ai_crops.cpp
    unit/test_ai_arena.cpp
    unit/test_ai_military.cpp
    unit/test_ai_landing.cpp
    unit/test_ai_chains.cpp
    unit/test_ai_sheet.cpp
    unit/test_ai_budget.cpp
    unit/test_ai_debt.cpp
    unit/test_ai_ascent.cpp
    unit/test_ai_tables.cpp
    unit/test_save_fuzz.cpp
    unit/test_save_format.cpp
    unit/test_savegame_writer.cpp
    data/test_original_data.cpp
    data/test_new_game.cpp
    data/test_ai_data.cpp
    data/test_ships_data.cpp
    data/test_military_data.cpp
    data/test_missions_data.cpp
    data/test_audio_data.cpp
    data/test_ui_data.cpp
    data/test_video_data.cpp
    data/test_save_continuity.cpp
    data/test_food_chains.cpp
    data/test_goods_data.cpp
    data/test_net_data.cpp
)
target_link_libraries(o1602_tests PRIVATE o1602::assets o1602::sim o1602::render o1602::audio o1602::ui annokit::video o1602::net o1602::menus o1602::script o1602::editor)
o1602_set_warnings(o1602_tests)
# Stored savegames of earlier versions (DS-3), read by test_save_game.cpp.
target_compile_definitions(o1602_tests PRIVATE O1602_TEST_SAVES="${CMAKE_CURRENT_SOURCE_DIR}/unit/saves"
                                               O1602_TEST_SOUNDS="${CMAKE_CURRENT_SOURCE_DIR}/unit/sounds"
                                               O1602_EXAMPLE_MODS="${PROJECT_SOURCE_DIR}/data/mods"
                                               O1602_LOCALES="${PROJECT_SOURCE_DIR}/data/locale")
o1602_utf8_manifest(o1602_tests)  # UTF-8 paths and arguments on Windows, as in the game
# Tests dereference lookup results (world.player(0)->money) right after creating them; a null there
# crashes the test, which reports it as failed. GCC's -Wnull-dereference flags every such line at -O2,
# so it stays on for the engine but is off for the tests.
# MSVC's C4242/C4244 fire inside std::optional and std::pair when tests assign int literals to small
# fields (city.warehouse_x = 20); the engine keeps them.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(o1602_tests PRIVATE -Wno-null-dereference)
elseif(MSVC)
    target_compile_options(o1602_tests PRIVATE /wd4242 /wd4244)
endif()

# The unit tests in parts that ctest runs side by side, and the tests against the original game
# data, which skip without ANNO1602_DIR. Exit code 77 means every selected test skipped; ctest shows
# "Skipped".
set(_parts 8)
foreach(_part RANGE 1 ${_parts})
    add_test(NAME unit:${_part} COMMAND o1602_tests --no-data --shard ${_part}/${_parts})
    set_tests_properties(unit:${_part} PROPERTIES SKIP_RETURN_CODE 77)
endforeach()
# The computers' trace only writes: with it the arena still ends at its golden hash.
add_test(NAME ai-log COMMAND o1602_tests "ai arena: an hour of two")
set_tests_properties(ai-log PROPERTIES ENVIRONMENT "O1602_AI_LOG=1")
add_test(NAME data COMMAND o1602_tests --only-data)
set_tests_properties(data PROPERTIES SKIP_RETURN_CODE 77)
set_tests_properties(data PROPERTIES TIMEOUT 3600)  # it plays whole games of the original

# The SDL layer has its own executable, built with the game (tests/sdl).
if(O1602_BUILD_GAME)
    add_subdirectory(sdl)
endif()

# The module layering of ADR 0005 on the sources (cmake/CheckLayering.cmake): no module includes
# headers of one it does not link, and no module below the game includes SDL.
add_test(NAME layering COMMAND ${CMAKE_COMMAND} -DENGINE_DIR=${PROJECT_SOURCE_DIR}/engine
                                -P ${PROJECT_SOURCE_DIR}/cmake/CheckLayering.cmake)

# The building records of haeuser.cod are named only in assets/game_data.hpp
# (cmake/CheckGameNumbers.cmake, MD-1).
add_test(NAME game_numbers COMMAND ${CMAKE_COMMAND} -DENGINE_DIR=${PROJECT_SOURCE_DIR}/engine
                                   -P ${PROJECT_SOURCE_DIR}/cmake/CheckGameNumbers.cmake)

# Smoke tests of o1602-tool on small synthetic files (tests/tool/write_tool_files.cpp), so they run
# without the original data: every command that can, and the errors for a missing, truncated or
# foreign file. tests/tool/expect.cmake checks the exit code and the output together.
if(TARGET o1602-tool)
    add_executable(o1602_tool_files tool/write_tool_files.cpp)
    target_link_libraries(o1602_tool_files PRIVATE o1602::assets)
    o1602_set_warnings(o1602_tool_files)

    set(_files "${CMAKE_CURRENT_BINARY_DIR}/tool-files")
    add_test(NAME tool:files COMMAND o1602_tool_files "${_files}")
    set_tests_properties(tool:files PROPERTIES FIXTURES_SETUP o1602_tool_files)

    # o1602_tool_test(NAME EXIT_CODE [STDOUT regex] [STDERR regex] ARGS ...): "\n" in a regex is a
    # line end; a regex must not contain ";".
    function(o1602_tool_test name exit_code)
        cmake_parse_arguments(PARSE_ARGV 2 arg "" "STDOUT;STDERR" "ARGS")
        set(expect "-DEXIT_CODE=${exit_code}")
        if(DEFINED arg_STDOUT)
            list(APPEND expect "-DSTDOUT=${arg_STDOUT}")
        endif()
        if(DEFINED arg_STDERR)
            list(APPEND expect "-DSTDERR=${arg_STDERR}")
        endif()
        add_test(NAME tool:${name}
                 COMMAND ${CMAKE_COMMAND} ${expect} -P "${CMAKE_CURRENT_SOURCE_DIR}/tool/expect.cmake"
                         -- $<TARGET_FILE:o1602-tool> ${arg_ARGS})
        set_tests_properties(tool:${name} PROPERTIES FIXTURES_REQUIRED o1602_tool_files)
    endfunction()

    o1602_tool_test(usage 2 STDERR "^usage:\\n  o1602-tool chunks ")
    o1602_tool_test(unknown-command 2 STDERR "^usage:\\n" ARGS no-such-command)
    o1602_tool_test(missing-argument 2 STDERR "^usage:\\n" ARGS chunks)
    o1602_tool_test(missing-file 1 STDERR "^error: [^\\n]*no-such-file.gam" ARGS chunks "${_files}/no-such-file.gam")
    o1602_tool_test(truncated-file 1 STDERR "^error: [^\\n]*truncated.gam: chunk at offset 0 exceeds file size\\n$" ARGS chunks "${_files}/truncated.gam")
    o1602_tool_test(chunks 0
        STDOUT "^name +offset +size\\nINSEL5 +20 +116\\nINSELHAUS +156 +16\\nPLAYER4 +192 +1072\\nWIFF +[0-9]+ +4\\n4 chunks\\n$"
        ARGS chunks "${_files}/world.gam")
    o1602_tool_test(islands 0
        STDOUT "^INSEL5 #3  size 20x15  pos \\(40,30\\)  layers 1\\n  layer 0: 2 tiles, 1 distinct ids. most common: 21201\\(x2\\)\\n1 islands\\n$"
        ARGS islands "${_files}/world.gam")
    o1602_tool_test(state 0
        STDOUT "^player 0: kind 0x00, colour 1, money 12345 Tester\\ndeer: 0 on 0 islands\\n$"
        ARGS state "${_files}/world.gam")
    o1602_tool_test(cod 0
        STDOUT "^Nahrung = 4\\nVersion: 2\\nObjekt: HAUS\\n  @Nummer: 0\\n  Id: 7\\n  @Nummer: \\+1\\n  Id: 8\\nEndObj.\\n$"
        ARGS cod "${_files}/haeuser.cod")
    o1602_tool_test(cod-dump 0
        STDOUT "^Version: 2\\n\\[HAUS #0\\]\\n  Id: 7\\n\\[HAUS #1\\]\\n  Id: 8\\n$"
        STDERR " 0 diagnostics \\(predefined: haeuser\\)\\n$"
        ARGS cod-dump "${_files}/haeuser.cod")
    o1602_tool_test(bsh-info 0
        STDOUT "^ index  width height  type   length     offset\\n     0      4      2     1       28          4\\n1 sprites\\n$"
        ARGS bsh-info "${_files}/sprites.bsh")
    o1602_tool_test(bsh-export 0
        STDOUT "^wrote [^\\n]*sprites_sheet.png \\(4x2, 1 sprites\\)\\n$"
        ARGS bsh-export "${_files}/sprites.bsh" "${_files}/sprites" --palette "${_files}/palette.col" --sheet)
    o1602_tool_test(bsh-export-too-large 1
        STDERR "^error: sheet too large. use --first and --count for a part of it\\n$"
        ARGS bsh-export "${_files}/wide.bsh" "${_files}/wide" --palette "${_files}/palette.col" --sheet)
    # set-rules: an unknown value, a file not of Open1602's, an output that exists (never overwritten).
    o1602_tool_test(set-rules-usage 2 STDERR "^usage:\\n" ARGS set-rules "${_files}/world.gam" "${_files}/out.o1602"
        --more-kontors maybe)
    o1602_tool_test(set-rules-not-own 1 STDERR "^error: [^\\n]*world.gam is no savegame of Open1602"
        ARGS set-rules "${_files}/world.gam" "${_files}/set-rules-out.o1602" --more-kontors on)
    o1602_tool_test(set-rules-exists 1 STDERR "^error: [^\\n]*world.gam exists"
        ARGS set-rules "${_files}/haeuser.cod" "${_files}/world.gam" --more-kontors on)
    # aggressor: a file not of Open1602's, an output that exists (only with --overwrite).
    o1602_tool_test(aggressor-usage 2 STDERR "^usage:\\n" ARGS aggressor)
    o1602_tool_test(aggressor-not-own 1 STDERR "^error: [^\\n]*world.gam is no savegame of Open1602"
        ARGS aggressor "${_files}/world.gam")
    o1602_tool_test(aggressor-exists 1 STDERR "^error: [^\\n]*world.gam exists; pass --overwrite"
        ARGS aggressor "${_files}/haeuser.cod" "${_files}/world.gam")
    o1602_tool_test(aggressor-unknown-option 2 STDERR "^error: aggressor has no option --plyer\\n$"
        ARGS aggressor "${_files}/world.gam" "${_files}/aggressor-out.o1602" --plyer 2)
    # Commands that need the installation say so.
    o1602_tool_test(new-world-without-data 1
        STDERR "^error: [^\\n]*does not look like an Anno 1602 installation \\(missing haeuser.cod\\)\\n$"
        ARGS new-world "${_files}/new.gam")
    set_tests_properties(tool:new-world-without-data PROPERTIES ENVIRONMENT "ANNO1602_DIR=${_files}/no-installation")
    # An Open1602 savegame is read with the original's building table.
    foreach(_command state islands)
        o1602_tool_test(${_command}-o1602-without-data 1
            STDERR "^error: [^\\n]*does not look like an Anno 1602 installation \\(missing haeuser.cod\\)\\n$"
            ARGS ${_command} "${_files}/own.o1602")
        set_tests_properties(tool:${_command}-o1602-without-data PROPERTIES
            ENVIRONMENT "ANNO1602_DIR=${_files}/no-installation")
    endforeach()
    # --city-metrics and --town-instances are flags: they take no value, so the file is still read.
    foreach(_flag city-metrics town-instances)
        o1602_tool_test(state-${_flag}-without-data 1
            STDERR "^error: [^\\n]*does not look like an Anno 1602 installation \\(missing haeuser.cod\\)\\n$"
            ARGS state "${_files}/own.o1602" --${_flag})
        set_tests_properties(tool:state-${_flag}-without-data PROPERTIES
            ENVIRONMENT "ANNO1602_DIR=${_files}/no-installation")
    endforeach()
    o1602_tool_test(check-mod-without-data 1
        STDERR "^error: [^\\n]*does not look like an Anno 1602 installation \\(missing haeuser.cod\\)\\n$"
        ARGS check-mod "${PROJECT_SOURCE_DIR}/data/mods")
    set_tests_properties(tool:check-mod-without-data PROPERTIES
        ENVIRONMENT "ANNO1602_DIR=${_files}/no-installation")
    o1602_tool_test(check-mod-no-folder 1
        STDERR "^error: [^\\n]*: no folder of packages\\n$"
        ARGS check-mod "${_files}/missing")
    o1602_tool_test(export-island-template 1
        STDERR "^error: island 3 keeps only its changes to a template of the original; [^\\n]*\\n$"
        ARGS export-island "${_files}/world.gam" 3 "${_files}/island.scp")
    o1602_tool_test(export-island-missing 1
        STDERR "^error: no island 9 in the file\\n$"
        ARGS export-island "${_files}/world.gam" 9 "${_files}/island.scp")
    o1602_tool_test(bench-without-data 1
        STDERR "^error: [^\\n]*does not look like an Anno 1602 installation \\(missing haeuser.cod\\)\\n$"
        ARGS bench --minutes 1)
    set_tests_properties(tool:bench-without-data PROPERTIES ENVIRONMENT "ANNO1602_DIR=${_files}/no-installation")
    # Scenarios: info reads Open1602's files alone, convert and check need the installation.
    o1602_tool_test(scenario-usage 2 STDERR "^usage:\\n  o1602-tool scenario info " ARGS scenario)
    o1602_tool_test(scenario-info-missing-file 1 STDERR "^error: [^\\n]*no-such-file.o1602\\n$"
        ARGS scenario info "${_files}/no-such-file.o1602")
    o1602_tool_test(scenario-info-not-own 1 STDERR "^error: not an Open1602 savegame\\n$"
        ARGS scenario info "${_files}/world.gam")
    o1602_tool_test(scenario-stars 2 STDERR "^error: --stars: 0 to 5\\n$"
        ARGS scenario convert "${_files}/world.gam" "${_files}/out.o1602" --stars 6)
    o1602_tool_test(scenario-check-without-data 1
        STDERR "^error: [^\\n]*does not look like an Anno 1602 installation \\(missing haeuser.cod\\)\\n$"
        ARGS scenario check "${_files}/world.gam")
    set_tests_properties(tool:scenario-check-without-data PROPERTIES ENVIRONMENT "ANNO1602_DIR=${_files}/no-installation")
    # An option of another command, and one that is only the start of an option.
    o1602_tool_test(foreign-option 2 STDERR "^error: state has no option --minutes\\n$"
        ARGS state "${_files}/world.gam" --minutes 5)
    o1602_tool_test(cut-option 2 STDERR "^error: bench has no option --reload\\n$" ARGS bench --reload 5)
    o1602_tool_test(bench-two-files 2 STDERR "^usage:\\n" ARGS bench a.gam b.gam)
    # Arguments: a number that is none, an option without its value, a flag before a file.
    o1602_tool_test(bad-number 2 STDERR "^error: --minutes: '6O' is not a whole number\\n$" ARGS bench --minutes 6O)
    foreach(_pair 120x 120 x80 120x80x 120,80)
        o1602_tool_test(bad-pair-${_pair} 2
            STDERR "^error: --world: '${_pair}' is not two whole numbers with 'x' between them\\n$"
            ARGS new-world out.gam --world ${_pair})
    endforeach()
    o1602_tool_test(missing-value 2 STDERR "^error: --seed needs a value\\n$" ARGS new-world out.gam --seed)
    o1602_tool_test(flag-before-file 0 STDOUT "^player 0: " ARGS state --wares "${_files}/world.gam")
endif()
