// SPDX-License-Identifier: GPL-3.0-or-later
// o1602-tool's publish_file (tools/o1602-tool/publish.hpp): a savegame written by the tool.

#include <filesystem>
#include <vector>

#include "../../tools/o1602-tool/publish.hpp"
#include "../test_framework.hpp"

#include "annokit/core/file.hpp"

TEST_CASE("o1602-tool: a file is published whole beside an input named like its staging, never over one") {
    namespace fs = std::filesystem;
    const fs::path dir = o1602::test::temp_path("o1602_test_publish");
    std::error_code ec;
    fs::remove_all(dir, ec);
    REQUIRE(fs::create_directories(dir));
    const fs::path out = dir / "result.o1602";
    const std::vector<std::uint8_t> input = {1, 2, 3};
    const std::vector<std::uint8_t> first = {4, 5, 6, 7};
    const std::vector<std::uint8_t> second = {8, 9};
    // The input named as the staging file of an earlier version was (<out>.part) stays as it was.
    REQUIRE(annokit::core::write_file(dir / "result.o1602.part", input).ok());
    REQUIRE(o1602::tool::publish_file(out, first, false).ok());
    CHECK(*annokit::core::read_file(out) == first);
    CHECK(*annokit::core::read_file(dir / "result.o1602.part") == input);
    // Not over a file without replace; with it, the whole new one.
    CHECK(!o1602::tool::publish_file(out, second, false).ok());
    CHECK(*annokit::core::read_file(out) == first);
    REQUIRE(o1602::tool::publish_file(out, second, true).ok());
    CHECK(*annokit::core::read_file(out) == second);
    // Nothing left behind but the two files.
    std::size_t files = 0;
    for ([[maybe_unused]] const auto& e : fs::directory_iterator(dir)) {
        ++files;
    }
    CHECK(files == 2);
    fs::remove_all(dir, ec);
}
