// SPDX-License-Identifier: GPL-3.0-or-later
#include "o1602/ui/pointer_targets.hpp"

#include <algorithm>
#include <cstdint>

namespace o1602::ui {

namespace {

/// The knob of a slider and its middle a step on, either way.
struct Step {
    Rect knob;
    std::pair<std::int32_t, std::int32_t> less;
    std::pair<std::int32_t, std::int32_t> more;
};

/// The interface runs on one thread; the list lives from one mouse move to the next.
struct Targets {
    std::int32_t screen_x = 0;
    std::int32_t screen_y = 0;
    std::vector<Rect> rects;
    std::vector<PointerTab> tabs;
    std::vector<Rect> blocks;
    std::vector<Rect> drags;
    std::vector<Step> steps;
    std::optional<Rect> typed;  ///< not of the mouse: drawn
    Rect covered;
    Rect typing;
};

Targets& targets() noexcept {
    static Targets t;
    return t;
}

bool hidden(const Targets& t, const Rect& on_screen) noexcept {
    return t.covered.contains(on_screen.x + on_screen.w / 2, on_screen.y + on_screen.h / 2);
}

/// More than any window has; a runaway caller cannot grow the list without end.
constexpr std::size_t kMostTargets = 1024;

Rect to_screen(const Targets& t, std::int32_t x, std::int32_t y, const Rect& rect) noexcept {
    return Rect{rect.x + t.screen_x - x, rect.y + t.screen_y - y, rect.w, rect.h};
}

}  // namespace

void begin_pointer_targets(std::int32_t screen_x, std::int32_t screen_y) noexcept {
    Targets& t = targets();
    t.screen_x = screen_x;
    t.screen_y = screen_y;
    t.rects.clear();
    t.tabs.clear();
    t.blocks.clear();
    t.drags.clear();
    t.steps.clear();
    t.covered = Rect{};
}

void add_pointer_target(std::int32_t x, std::int32_t y, const Rect& rect) {
    Targets& t = targets();
    const Rect on_screen = to_screen(t, x, y, rect);
    if (rect.w > 0 && rect.h > 0 && t.rects.size() < kMostTargets && !hidden(t, on_screen) &&
        std::find(t.rects.begin(), t.rects.end(), on_screen) == t.rects.end()) {
        t.rects.push_back(on_screen);
    }
}

void cover_pointer_targets(const Rect& rect) noexcept {
    targets().covered = rect;
}

void set_typing_area(std::int32_t x, std::int32_t y, const Rect& rect) noexcept {
    targets().typing = to_screen(targets(), x, y, rect);
}

Rect typing_area() noexcept {
    return targets().typing;
}

const std::vector<Rect>& pointer_targets() noexcept {
    return targets().rects;
}

std::optional<Rect> pointer_target_at(std::int32_t x, std::int32_t y, const std::vector<Rect>& targets) noexcept {
    std::optional<Rect> best;
    for (const Rect& r : targets) {
        if (r.contains(x, y) && (!best || std::int64_t{r.w} * r.h < std::int64_t{best->w} * best->h)) {
            best = r;
        }
    }
    return best;
}

void add_pointer_block(std::int32_t x, std::int32_t y, const Rect& rect) {
    Targets& t = targets();
    const Rect on_screen = to_screen(t, x, y, rect);
    if (rect.w > 0 && rect.h > 0 && t.blocks.size() < kMostTargets && !hidden(t, on_screen) &&
        std::ranges::find(t.blocks, on_screen) == t.blocks.end()) {
        t.blocks.push_back(on_screen);
    }
}

void note_typed_text(const Rect& rect) noexcept {
    targets().typed = rect;
}

void forget_typed_text() noexcept {
    targets().typed.reset();
}

std::optional<Rect> typed_text() noexcept {
    return targets().typed;
}

void add_pointer_drag(std::int32_t x, std::int32_t y, const Rect& rect) {
    Targets& t = targets();
    const Rect on_screen = to_screen(t, x, y, rect);
    if (rect.w > 0 && rect.h > 0 && t.drags.size() < kMostTargets && !hidden(t, on_screen)) {
        t.drags.push_back(on_screen);
    }
}

bool pointer_drag_at(std::int32_t x, std::int32_t y) noexcept {
    return std::ranges::any_of(targets().drags, [&](const Rect& r) { return r.contains(x, y); });
}

std::pair<std::int32_t, std::int32_t> snap_to_pointer_target(std::int32_t x, std::int32_t y,
                                                             std::int32_t reach) noexcept {
    const Targets& t = targets();
    const std::pair here{x, y};
    const auto on = [&](const Rect& r) { return r.contains(x, y); };
    if (std::ranges::any_of(t.rects, on) || std::ranges::any_of(t.blocks, on)) {
        return here;
    }
    std::pair best = here;
    std::int64_t least = std::int64_t{reach} * reach;
    for (const Rect& r : t.rects) {
        // A pixel inside the edge: the widgets round their places to units of their own.
        const std::int32_t in_x = r.w > 2 ? 1 : 0;
        const std::int32_t in_y = r.h > 2 ? 1 : 0;
        const std::int32_t nx = std::clamp(x, r.x + in_x, r.x + r.w - 1 - in_x);
        const std::int32_t ny = std::clamp(y, r.y + in_y, r.y + r.h - 1 - in_y);
        const std::int64_t dx = nx - x;
        const std::int64_t dy = ny - y;
        if (const std::int64_t away = dx * dx + dy * dy; away <= least) {
            least = away;
            best = {nx, ny};
        }
    }
    return best;
}

void add_pointer_step(std::int32_t x, std::int32_t y, const Rect& rect, std::pair<std::int32_t, std::int32_t> less,
                      std::pair<std::int32_t, std::int32_t> more) {
    add_pointer_target(x, y, rect);
    Targets& t = targets();
    if (t.steps.size() < kMostTargets) {
        const auto on_screen = [&](std::pair<std::int32_t, std::int32_t> p) {
            return std::pair{p.first + t.screen_x - x, p.second + t.screen_y - y};
        };
        t.steps.push_back(Step{to_screen(t, x, y, rect), on_screen(less), on_screen(more)});
    }
}

std::optional<std::pair<std::int32_t, std::int32_t>> pointer_step_at(std::int32_t x, std::int32_t y,
                                                                     bool more) noexcept {
    const Targets& t = targets();
    const auto at = pointer_target_at(x, y, t.rects);
    const auto step = at ? std::ranges::find(t.steps, *at, &Step::knob) : t.steps.end();
    if (step == t.steps.end()) {
        return std::nullopt;
    }
    return more ? step->more : step->less;
}

void add_pointer_tab(std::int32_t x, std::int32_t y, const Rect& rect, bool selected) {
    add_pointer_target(x, y, rect);
    Targets& t = targets();
    const Rect on_screen = to_screen(t, x, y, rect);
    const auto known =
        std::find_if(t.tabs.begin(), t.tabs.end(), [&](const PointerTab& p) { return p.rect == on_screen; });
    if (known != t.tabs.end()) {
        known->selected = selected;
    } else if (t.tabs.size() < kMostTargets && !hidden(t, on_screen)) {
        t.tabs.push_back(PointerTab{on_screen, selected});
    }
}

std::optional<std::pair<std::int32_t, std::int32_t>> next_pointer_tab(bool forward) noexcept {
    const std::vector<PointerTab>& tabs = targets().tabs;
    if (tabs.empty()) {
        return std::nullopt;
    }
    const auto shown = static_cast<std::size_t>(
        std::find_if(tabs.begin(), tabs.end(), [](const PointerTab& p) { return p.selected; }) - tabs.begin());
    std::size_t next = 0;  // none shown: the first
    if (shown < tabs.size()) {
        next = (shown + (forward ? 1 : tabs.size() - 1)) % tabs.size();
    }
    const Rect& r = tabs[next].rect;
    return std::pair{r.x + r.w / 2, r.y + r.h / 2};
}

std::optional<std::pair<std::int32_t, std::int32_t>> first_pointer_target() noexcept {
    const Targets& t = targets();
    // Rather the top one than the left one.
    const auto first = std::ranges::min_element(t.rects, {}, [](const Rect& r) { return r.x + 2 * r.y; });
    if (first == t.rects.end()) {
        return std::nullopt;
    }
    Rect at = *first;
    if (std::ranges::find(t.tabs, at, &PointerTab::rect) != t.tabs.end()) {
        if (const auto shown = std::ranges::find(t.tabs, true, &PointerTab::selected); shown != t.tabs.end()) {
            at = shown->rect;
        }
    }
    return std::pair{at.x + at.w / 2, at.y + at.h / 2};
}

}  // namespace o1602::ui
