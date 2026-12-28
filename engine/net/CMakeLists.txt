# SPDX-License-Identifier: GPL-3.0-or-later
# Multiplayer: lockstep through the host over annokit::net's ENet transport (ADR 0011). Depends on
# sim only, never on platform, render, audio or ui, so that a dedicated server can run headless.

add_library(o1602_net
    src/client_session.cpp
    src/host_session.cpp
    src/lan.cpp
    src/protocol.cpp
    src/session.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/simulation_build.cpp"
)

# simulation_build(): a hash of the sources that decide how a game goes, made anew when one changes.
file(GLOB_RECURSE simulation_sources CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/engine/assets/*.[ch]pp"
    "${PROJECT_SOURCE_DIR}/engine/script/*.[ch]pp"
    "${PROJECT_SOURCE_DIR}/engine/sim/*.[ch]pp"
    "${PROJECT_SOURCE_DIR}/data/balance/*")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/simulation_build.cpp"
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/simulation_build.cpp"
            -P "${PROJECT_SOURCE_DIR}/cmake/SimulationBuild.cmake"
    DEPENDS ${simulation_sources} "${PROJECT_SOURCE_DIR}/CMakeLists.txt"
            "${PROJECT_SOURCE_DIR}/cmake/SimulationBuild.cmake"
    COMMENT "Hashing the simulation's sources"
    VERBATIM)
add_library(o1602::net ALIAS o1602_net)

target_include_directories(o1602_net PUBLIC include)
find_package(Threads REQUIRED)  # host names are looked up beside the game (lan.cpp)
# The LAN search uses ENet's sockets directly (lan.cpp).
target_link_libraries(o1602_net PUBLIC o1602::sim annokit::net PRIVATE annokit_enet Threads::Threads)
o1602_set_warnings(o1602_net)
if(WIN32)
    # enet.h pulls in windows.h: no min/max macros, and only what sockets need.
    target_compile_definitions(o1602_net PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
