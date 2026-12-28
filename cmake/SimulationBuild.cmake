# SPDX-License-Identifier: GPL-3.0-or-later
#
# Writes OUTPUT with net::simulation_build(): a hash of everything that decides how a game goes, so
# that only computers with the same simulation play together. These are the sources of the simulation,
# of the readers of the game's data and of the scripts, the balance data, and the commit of annokit
# (random numbers, Lua).
#
# Run: cmake -DSOURCE_DIR=<repo> -DOUTPUT=<file> -P cmake/SimulationBuild.cmake

file(GLOB_RECURSE files RELATIVE "${SOURCE_DIR}"
    "${SOURCE_DIR}/engine/assets/*.[ch]pp"
    "${SOURCE_DIR}/engine/script/*.[ch]pp"
    "${SOURCE_DIR}/engine/sim/*.[ch]pp"
    "${SOURCE_DIR}/data/balance/*")
list(SORT files COMPARE STRING CASE SENSITIVE)
set(hashes "")
foreach(name IN LISTS files)
    file(READ "${SOURCE_DIR}/${name}" text)
    string(REPLACE "\r" "" text "${text}")  # a checkout on Windows may have other line ends
    string(SHA256 hash "${text}")
    string(APPEND hashes "${name} ${hash}\n")
endforeach()
file(STRINGS "${SOURCE_DIR}/CMakeLists.txt" annokit REGEX "GIT_TAG [0-9a-f]+")
string(SHA256 hash "${hashes}${annokit}")
string(SUBSTRING "${hash}" 0 16 hash)
message(STATUS "Simulation build ${hash}")  # to compare the systems' in the build logs
file(WRITE "${OUTPUT}" "// Written by cmake/SimulationBuild.cmake.
#include \"o1602/net/protocol.hpp\"

namespace o1602::net {

std::uint64_t simulation_build() noexcept {
    return 0x${hash}ULL;
}

}  // namespace o1602::net
")
