# SPDX-License-Identifier: GPL-3.0-or-later
# The game's sounds and music on annokit::audio (decoding and the mixer). No platform dependency (the device is
# platform::AudioOutput), so tests run it headless.

add_library(o1602_audio
    src/game_audio.cpp
    src/sound_bank.cpp
    src/sound_loader.cpp
    src/package_music.cpp
    src/weather_sounds.cpp
)
add_library(o1602::audio ALIAS o1602_audio)

target_include_directories(o1602_audio PUBLIC include)
find_package(Threads REQUIRED)  # sounds are decoded beside the game (sound_loader.cpp)
target_link_libraries(o1602_audio PUBLIC o1602::sim o1602::assets annokit::audio annokit::core PRIVATE Threads::Threads)
o1602_set_warnings(o1602_audio)
# Open1602's own sounds (data/sounds, compiled in): the thunder's recording.
file(GLOB o1602_sounds CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/data/sounds/*.ogg")
annokit_embed_files(o1602_audio o1602::audio::sounds ${o1602_sounds})
