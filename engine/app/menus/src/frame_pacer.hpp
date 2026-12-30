// SPDX-License-Identifier: GPL-3.0-or-later
//
// Fewer frames than the screen shows, to spare a phone's battery. Says how long to wait after each
// frame; needs no platform, so that the tests have it.
#pragma once

#include <cstdint>

namespace o1602::app {

class FramePacer {
public:
    /// After a frame, at `now_ns`: how long to wait for `fps` frames a second (0: no limit). The
    /// frames keep a fixed beat; after one that took longer the beat starts anew, nothing is made up.
    [[nodiscard]] std::uint64_t wait_ns(std::uint64_t now_ns, std::uint32_t fps) noexcept {
        if (fps == 0) {
            m_next = 0;
            return 0;
        }
        const std::uint64_t frame = 1'000'000'000 / fps;
        m_next += frame;
        if (m_next <= now_ns || m_next > now_ns + frame) {
            m_next = now_ns;
            return 0;
        }
        return m_next - now_ns;
    }

private:
    std::uint64_t m_next = 0;  ///< when the next frame begins
};

}  // namespace o1602::app
