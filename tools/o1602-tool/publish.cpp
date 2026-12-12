// SPDX-License-Identifier: GPL-3.0-or-later

#include "publish.hpp"

#include <cerrno>
#include <cstdio>
#include <random>
#include <string>
#include <system_error>

#include "annokit/core/file.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// windows.h first
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace o1602::tool {

namespace fs = std::filesystem;
using annokit::core::ErrorCode;
using annokit::core::make_error;

namespace {

/// Moves `from` to `to` in one step; over a file there only with `replace`. Once `to` holds the
/// new bytes it is done: a staging name left behind is only reported.
std::error_code move_in(const fs::path& from, const fs::path& to, bool replace) {
#if defined(_WIN32)
    const DWORD flags = MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0);
    if (MoveFileExW(from.c_str(), to.c_str(), flags) == 0) {
        return {static_cast<int>(GetLastError()), std::system_category()};
    }
    return {};
#else
    std::error_code ec;
    if (replace) {
        fs::rename(from, to, ec);
    } else if (::link(from.c_str(), to.c_str()) != 0) {  // fails when `to` exists
        ec = {errno, std::generic_category()};
    } else {
        std::error_code left;
        fs::remove(from, left);
        if (left) {
            std::fprintf(stderr, "warning: %s could not be removed: %s\n", annokit::core::path_to_utf8(from).c_str(),
                         left.message().c_str());
        }
    }
    if (!ec) {
        // The new name on the disk too: some file systems keep a directory entry only once the
        // directory is synced. The file is in place either way, so a failure is only reported.
        const fs::path dir = to.has_parent_path() ? to.parent_path() : fs::path(".");
        const int fd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY);
        if (fd < 0 || ::fsync(fd) != 0) {
            std::fprintf(stderr, "warning: %s could not be synced: %s\n", annokit::core::path_to_utf8(dir).c_str(),
                         std::generic_category().message(errno).c_str());
        }
        if (fd >= 0) {
            ::close(fd);
        }
    }
    return ec;
#endif
}

}  // namespace

annokit::core::Status publish_file(const fs::path& out, std::span<const std::uint8_t> data, bool replace) {
    std::random_device seed;
    for (int attempt = 0; attempt < 16; ++attempt) {
        fs::path staging = out;
        staging += "." + std::to_string(seed()) + ".part";
        // "x": created here, never a file that was there (C11).
#if defined(_WIN32)
        std::FILE* f = _wfopen(staging.c_str(), L"wbx");
#else
        std::FILE* f = std::fopen(staging.c_str(), "wbx");
#endif
        if (f == nullptr) {
            continue;  // a name taken; another one
        }
        // On the disk before it takes the name: a replaced file is the old one or the whole new one.
        bool ok = data.empty() || std::fwrite(data.data(), 1, data.size(), f) == data.size();
        ok = std::fflush(f) == 0 && ok;
#if defined(_WIN32)
        ok = _commit(_fileno(f)) == 0 && ok;
#else
        ok = ::fsync(fileno(f)) == 0 && ok;
#endif
        ok = std::fclose(f) == 0 && ok;
        std::error_code ec;
        if (!ok) {
            fs::remove(staging, ec);
            return make_error(ErrorCode::IoError, "cannot write " + annokit::core::path_to_utf8(staging));
        }
        if (const std::error_code moved = move_in(staging, out, replace)) {
            fs::remove(staging, ec);
            return make_error(ErrorCode::IoError,
                              "cannot write " + annokit::core::path_to_utf8(out) + ": " + moved.message());
        }
        return annokit::core::Ok{};
    }
    return make_error(ErrorCode::IoError, "cannot create a file beside " + annokit::core::path_to_utf8(out));
}

}  // namespace o1602::tool
