// SPDX-License-Identifier: GPL-3.0-or-later
// settings.cfg, which players edit by hand: what is read is written so that it reads the same again.

#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>

#include "../../engine/app/menus/src/app_settings.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace o1602::app;
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    const std::string written = write_settings(parse_settings(text, {}));
    if (write_settings(parse_settings(written, {})) != written) {
        std::abort();
    }
    return 0;
}
