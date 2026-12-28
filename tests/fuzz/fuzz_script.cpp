// SPDX-License-Identifier: GPL-3.0-or-later
// A package's script and the saved state of one: neither may do more than fail.

#include <cstdint>
#include <span>
#include <string_view>

#include "annokit/script/sandbox.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) {
        return 0;
    }
    const std::span bytes(data + 1, size - 1);
    annokit::script::Sandbox sandbox(
        annokit::script::Limits{.memory_bytes = std::size_t{4} << 20U, .instructions = 20'000});
    if (data[0] % 2 == 0) {
        (void)sandbox.run("fuzz", std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        (void)sandbox.call("on_start");
    } else if (sandbox.load_table("state", bytes)) {
        (void)sandbox.save_table("state");
    }
    return 0;
}
