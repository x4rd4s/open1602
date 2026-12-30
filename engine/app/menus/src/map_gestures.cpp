// SPDX-License-Identifier: GPL-3.0-or-later
#include "map_gestures.hpp"

#include <algorithm>

namespace o1602::app {

void LeftPress::move(double x, double y) {
    if (!m_at) {
        return;
    }
    const double dx = x - m_at->first;
    const double dy = y - m_at->second;
    m_rubber_band = m_rubber_band || dx * dx + dy * dy >= 25.0;  // 5 px
}

bool MapDrag::move(double dx, double dy) {
    if (!m_dragging) {
        return false;
    }
    m_dx += dx;
    m_dy += dy;
    m_moved = m_moved || m_dx * m_dx + m_dy * m_dy >= m_tolerance * m_tolerance;
    return m_moved;
}

bool MapDrag::held(std::uint32_t delta_ms, std::uint32_t hold_ms) noexcept {
    if (!m_dragging || m_moved) {
        return false;
    }
    m_held += delta_ms;
    if (m_held < hold_ms) {
        return false;
    }
    m_dragging = false;
    return true;
}

double finger_pull(double at, double low, double high, double margin) noexcept {
    if (margin <= 0.0 || high - low < 3.0 * margin) {
        return 0.0;  // no room for a middle that stands still
    }
    if (at < low + margin) {
        return -std::min(1.0, (low + margin - at) / margin);
    }
    return at > high - margin ? std::min(1.0, (at - high + margin) / margin) : 0.0;
}

EdgeScroll edge_scroll_at(double x, double y, std::int32_t width, std::int32_t height, double margin) noexcept {
    EdgeScroll e;
    if (width <= 0 || height <= 0) {
        return e;
    }
    const auto axis = [margin](double at, std::int32_t size) {
        if (at < margin) {
            return -1;
        }
        return at >= static_cast<double>(size) - margin ? 1 : 0;
    };
    e.dx = axis(x, width);
    e.dy = axis(y, height);
    return e;
}

bool GroupKey::press(std::size_t group, std::uint64_t now_ms) {
    const bool twice = m_last == group && now_ms - m_last_ms < kTwiceMs;
    m_last = group;
    m_last_ms = now_ms;
    return twice;
}

std::optional<std::size_t> next_idle(const std::vector<ui::UnitRef>& idle, std::optional<ui::UnitRef> selected) {
    if (idle.empty()) {
        return std::nullopt;
    }
    if (!selected) {
        return 0;
    }
    const auto it = std::find(idle.begin(), idle.end(), *selected);
    return it == idle.end() ? 0 : static_cast<std::size_t>(it - idle.begin() + 1) % idle.size();
}

std::optional<std::size_t> next_in_cycle(const std::vector<std::size_t>& items, std::optional<std::size_t> current) {
    if (items.empty()) {
        return std::nullopt;
    }
    if (!current) {
        return 0;
    }
    const auto it = std::find(items.begin(), items.end(), *current);
    return it == items.end() ? 0 : static_cast<std::size_t>(it - items.begin() + 1) % items.size();
}

}  // namespace o1602::app
