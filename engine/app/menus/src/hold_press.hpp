// SPDX-License-Identifier: GPL-3.0-or-later
//
// A button held down that does something else than a click ("Ende": the other ways to quit).
#pragma once

#include <cstdint>
#include <optional>

namespace o1602::app {

class HoldPress {
public:
    /// Held this long, a press is no click any more.
    static constexpr std::uint64_t kHoldMs = 500;

    /// Every frame: whether the button is held now. True once it was held for kHoldMs; the caller
    /// then drops the press, so that letting go clicks nothing.
    [[nodiscard]] bool step(bool held, std::uint64_t now_ms) noexcept {
        if (!held) {
            m_since.reset();
            return false;
        }
        if (!m_since) {
            m_since = now_ms;
        }
        return now_ms - *m_since >= kHoldMs;
    }

private:
    std::optional<std::uint64_t> m_since;
};

}  // namespace o1602::app
