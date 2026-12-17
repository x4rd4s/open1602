// SPDX-License-Identifier: GPL-3.0-or-later
#include "quick_build.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace o1602::app {

namespace {

constexpr std::int32_t kMiddleFrame = 1;  // the pop-up's icon frame around the middle's building
constexpr std::int32_t kMiddleIcon = 2;
constexpr std::int32_t kLabel = 3;
constexpr std::int32_t kPartIcon = 10;   // + part
constexpr std::int32_t kPartFrame = 20;  // + part
constexpr std::int32_t kTitle = 31033;   // BAU.GAD: the building's name, whose font the label takes
constexpr std::int32_t kIconW = 53;      // the pop-up's icons
constexpr std::int32_t kIconH = 50;
constexpr double kStickRest = 0.5;  // a stick tilted less points at the middle

std::int32_t part_of_angle(double dx, double dy) noexcept {
    // Clockwise from the top; each part 45 degrees wide around its direction.
    double a = std::atan2(dx, -dy) / (2.0 * std::numbers::pi);
    a = a < 0.0 ? a + 1.0 : a;
    return static_cast<std::int32_t>(std::floor(a * QuickBuildRing::kParts + 0.5)) % QuickBuildRing::kParts;
}

}  // namespace

std::int32_t QuickBuildRing::part_at(double dx, double dy, double scale) noexcept {
    if (!(std::hypot(dx, dy) > kInner * scale)) {  // also NaN
        return kMiddle;
    }
    return part_of_angle(dx, dy);
}

std::int32_t QuickBuildRing::part_of_stick(double x, double y) noexcept {
    if (!(std::hypot(x, y) >= kStickRest)) {
        return kMiddle;
    }
    return part_of_angle(x, y);
}

void QuickBuildRing::open(std::int32_t x, std::int32_t y, const ui::Rect& area, double scale,
                          const assets::GadgetLayout& bau, const std::array<std::optional<std::int32_t>, kParts>& icons,
                          std::optional<std::int32_t> middle_icon, std::int32_t gfx_bauhaus) {
    m_scale = scale > 0.0 ? scale : 1.0;
    const auto r = static_cast<std::int32_t>(std::lround(kRadius * m_scale));
    // The label stands over the ring: room for it above.
    const auto top = static_cast<std::int32_t>(std::lround(28 * m_scale));
    m_x = std::clamp(x, area.x + r, std::max(area.x + r, area.x + area.w - r));
    m_y = std::clamp(y, area.y + r + top, std::max(area.y + r + top, area.y + area.h - r));
    m_aimed = kMiddle;
    m_left_middle = false;
    m_has_middle = middle_icon.has_value();

    using assets::GadgetKind;
    assets::GadgetLayout layout;
    const auto place = [](assets::Gadget& g, double cx, double cy, std::int32_t w, std::int32_t h) {
        g.pos = {static_cast<std::int32_t>(std::lround(cx)) - w / 2,
                 static_cast<std::int32_t>(std::lround(cy)) - h / 2};
    };
    // The icons as in the build menu's pop-ups, each in its frame: the build menu's own buttons
    // carry the panel's parchment and shadows in their art, which do not belong over the map.
    const auto framed = [&](std::int32_t icon_id, std::int32_t frame_id, std::int32_t gfx, double cx, double cy) {
        assets::Gadget icon;
        icon.id = icon_id;
        icon.kind = GadgetKind::Graphic;
        icon.gfx = gfx;
        icon.size = {kIconW, kIconH};
        place(icon, cx, cy, kIconW, kIconH);
        layout.gadgets.push_back(icon);
        assets::Gadget frame = icon;
        frame.id = frame_id;
        frame.gfx = gfx_bauhaus + 3;
        frame.press_offset = 1;
        layout.gadgets.push_back(frame);
    };
    for (std::size_t i = 0; i < icons.size(); ++i) {
        if (!icons[i]) {
            continue;
        }
        const auto part = static_cast<std::int32_t>(i);
        const double angle = 2.0 * std::numbers::pi * static_cast<double>(i) / kParts;
        framed(kPartIcon + part, kPartFrame + part, *icons[i], kRadius + kIconRadius * std::sin(angle),
               kRadius - kIconRadius * std::cos(angle));
    }
    if (middle_icon) {
        framed(kMiddleIcon, kMiddleFrame, *middle_icon, kRadius, kRadius);
    }
    assets::Gadget label;
    if (const assets::Gadget* title = bau.find(kTitle)) {
        label.block = title->block;
        label.colour = title->colour;
    }
    label.id = kLabel;
    label.kind = GadgetKind::TextCentre;
    label.pos = {kRadius, -6};
    label.size = {2 * kRadius, 20};
    layout.gadgets.push_back(label);
    m_panel.emplace(std::move(layout), m_scale);
    aim(kMiddle);
}

void QuickBuildRing::aim(std::int32_t part) {
    if (!m_panel || part < kMiddle || part >= kParts) {
        return;
    }
    m_aimed = part;
    m_left_middle = m_left_middle || part != kMiddle;
    for (std::int32_t i = 0; i < kParts; ++i) {
        m_panel->set_selected(kPartFrame + i, i == part);
    }
    m_panel->set_selected(kMiddleFrame, part == kMiddle && m_has_middle);
}

std::optional<std::int32_t> QuickBuildRing::aimed_category() const noexcept {
    if (m_aimed == kMiddle) {
        return std::nullopt;
    }
    return kOrder[static_cast<std::size_t>(m_aimed)];
}

void QuickBuildRing::set_label(std::string text) {
    if (m_panel) {
        m_panel->set_text(kLabel, std::move(text));
    }
}

std::vector<ui::DrawItem> QuickBuildRing::draw(const std::array<const ui::Font*, ui::kFontSlots>& fonts) const {
    return m_panel ? m_panel->draw(fonts) : std::vector<ui::DrawItem>{};
}

std::int32_t QuickBuildRing::origin_x() const noexcept {
    return m_x - static_cast<std::int32_t>(std::lround(kRadius * m_scale));
}

std::int32_t QuickBuildRing::origin_y() const noexcept {
    return m_y - static_cast<std::int32_t>(std::lround(kRadius * m_scale));
}

}  // namespace o1602::app
