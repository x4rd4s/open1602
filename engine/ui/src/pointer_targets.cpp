// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/ui/pointer_targets.hpp"

#include <algorithm>

namespace o1602::ui {

namespace {

/// The interface runs on one thread; the list lives from one mouse move to the next.
struct Targets {
    std::int32_t screen_x = 0;
    std::int32_t screen_y = 0;
    std::vector<Rect> rects;
};

Targets& targets() noexcept {
    static Targets t;
    return t;
}

/// More than any window has; a runaway caller cannot grow the list without end.
constexpr std::size_t kMostTargets = 1024;

}  // namespace

void begin_pointer_targets(std::int32_t screen_x, std::int32_t screen_y) noexcept {
    Targets& t = targets();
    t.screen_x = screen_x;
    t.screen_y = screen_y;
    t.rects.clear();
}

void add_pointer_target(std::int32_t x, std::int32_t y, const Rect& rect) {
    Targets& t = targets();
    const Rect on_screen{rect.x + t.screen_x - x, rect.y + t.screen_y - y, rect.w, rect.h};
    if (rect.w > 0 && rect.h > 0 && t.rects.size() < kMostTargets &&
        std::find(t.rects.begin(), t.rects.end(), on_screen) == t.rects.end()) {
        t.rects.push_back(on_screen);
    }
}

const std::vector<Rect>& pointer_targets() noexcept {
    return targets().rects;
}

}  // namespace o1602::ui
