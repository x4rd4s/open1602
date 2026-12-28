# SPDX-License-Identifier: GPL-3.0-or-later
# Fuzzers of everything that reads what comes from outside (libFuzzer, -DO1602_BUILD_FUZZERS=ON with
# Clang; best with the asan preset). See tests/README.md.

foreach(_name save net assets script settings)
    add_executable(fuzz_${_name} fuzz_${_name}.cpp)
    target_link_libraries(fuzz_${_name} PRIVATE o1602::sim o1602::net o1602::menus annokit::script)
    target_link_options(fuzz_${_name} PRIVATE -fsanitize=fuzzer)
    o1602_set_warnings(fuzz_${_name})
endforeach()
