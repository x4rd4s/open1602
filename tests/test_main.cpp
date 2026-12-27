// SPDX-License-Identifier: GPL-3.0-or-later
//
// o1602_tests [--no-data | --only-data] [--shard I/N] [filter]
//   --no-data    leaves out the tests against the original game data (names starting with "data:")
//   --only-data  runs only those
//   --shard I/N  runs every N-th test from the I-th on (1/8 ... 8/8), so that N processes share them
//   filter       runs the tests whose name contains this text
// Exit code: 0 all passed, 1 a test failed or nothing matched, 77 everything selected was skipped
// (ctest reports that as "Skipped", see tests/CMakeLists.txt).
#include <charconv>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <exception>
#include <map>
#include <string>
#include <string_view>
#include <system_error>

#include "test_framework.hpp"

namespace {

constexpr int kAllSkipped = 77;

enum class DataTests { Include, Exclude, Only };

struct Shard {
    std::size_t index = 0;  ///< from 0
    std::size_t count = 1;
};

/// "3/8": the third of eight.
bool parse_shard(std::string_view text, Shard& shard) {
    const char* const end = text.data() + text.size();
    std::size_t index = 0;
    const auto [slash, ec] = std::from_chars(text.data(), end, index);
    if (ec != std::errc{} || slash == end || *slash != '/') {
        return false;
    }
    const auto [last, ec2] = std::from_chars(slash + 1, end, shard.count);
    shard.index = index - 1;
    return ec2 == std::errc{} && last == end && index >= 1 && index <= shard.count;
}

}  // namespace

int main(int argc, char** argv) {
    using namespace o1602::test;
    DataTests data = DataTests::Include;
    Shard shard;
    const char* filter = nullptr;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--no-data") {
            data = DataTests::Exclude;
        } else if (arg == "--only-data") {
            data = DataTests::Only;
        } else if (arg == "--shard") {
            if (i + 1 >= argc || !parse_shard(argv[++i], shard)) {
                std::fprintf(stderr, "--shard needs I/N, such as 1/8\n");
                return 1;
            }
        } else {
            filter = argv[i];
        }
    }
    int run = 0;
    int skipped = 0;
    int failed_tests = 0;
    std::size_t selected = 0;
    std::map<std::string, int> skip_reasons;  // a summary at the end: which data was missing
    for (const auto& test : registry()) {
        const bool is_data = std::string_view(test.name).starts_with("data:");
        if ((data == DataTests::Exclude && is_data) || (data == DataTests::Only && !is_data) ||
            (filter != nullptr && std::strstr(test.name, filter) == nullptr)) {
            continue;
        }
        if (selected++ % shard.count != shard.index) {
            continue;
        }
        const int before = failures();
        bool skip = false;
        try {
            test.fn();
        } catch (const Skip& s) {
            std::printf("[ SKIP ] %s (%s)\n", test.name, s.reason.c_str());
            ++skip_reasons[s.reason];
            skip = true;
        } catch (const Failure&) {
            // already reported
        } catch (const std::exception& e) {
            std::fprintf(stderr, "  unexpected exception: %s\n", e.what());
            ++failures();
        } catch (...) {
            std::fprintf(stderr, "  unexpected exception\n");
            ++failures();
        }
        const bool ok = failures() == before;
        if (skip && ok) {
            ++skipped;
            continue;
        }
        // A test that failed a check before it skipped has failed.
        ++run;
        if (!ok) {
            ++failed_tests;
        }
        std::printf("[%s] %s\n", ok ? "  OK  " : " FAIL ", test.name);
        std::fflush(stdout);  // a crash in the next test must not lose it
    }
    if (!skip_reasons.empty()) {
        std::printf("\nskipped, by reason:\n");
        for (const auto& [reason, count] : skip_reasons) {
            std::printf("  %4d  %s\n", count, reason.c_str());
        }
    }
    std::printf("\n%d run, %d failed, %d skipped\n", run, failed_tests, skipped);
    if (failed_tests != 0) {
        return 1;
    }
    if (run == 0 && skipped == 0) {
        std::fprintf(stderr, "no test matches\n");
        return 1;
    }
    return run == 0 ? kAllSkipped : 0;
}
