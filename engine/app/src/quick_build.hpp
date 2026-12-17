// SPDX-License-Identifier: GPL-3.0-or-later
//
// The quick build menu (Open1602): the build menu's eight categories in a ring around the pointer,
// the building shown last in its middle. A right button held still on the map, the key of
// ui::KeyAction::QuickBuild or the build menu's controller button held open it; a category picked
// opens its pop-up there (BuildPanel::open_category), the middle puts its building in hand.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "o1602/assets/gad.hpp"
#include "o1602/ui/panel.hpp"

namespace o1602::app {

class QuickBuildRing {
public:
    /// Sizes in design units: the ring's outer edge, its middle's edge and where the icons stand.
    static constexpr std::int32_t kRadius = 118;
    static constexpr std::int32_t kInner = 40;
    static constexpr std::int32_t kIconRadius = 80;
    static constexpr std::int32_t kParts = 8;
    /// The categories' buttons (BAU.GAD) clockwise from the top: the roads first, the houses next
    /// to them, so that the most used lie up; their places never change.
    static constexpr std::array<std::int32_t, kParts> kOrder = {31002, 31008, 31006, 31005, 31007, 31003, 31001, 31004};
    /// The middle of the ring, as a part.
    static constexpr std::int32_t kMiddle = -1;

    /// The part at (dx, dy) pixels from the ring's middle at `scale`: kMiddle within the middle,
    /// else 0..7 clockwise from the top (beyond the ring as well, so that a quick flick counts).
    [[nodiscard]] static std::int32_t part_at(double dx, double dy, double scale) noexcept;
    /// The part a stick points at (x, y each -1..1, down positive): the middle while it is near rest.
    [[nodiscard]] static std::int32_t part_of_stick(double x, double y) noexcept;

    /// Opens around (x, y), moved so that the ring lies inside `area` (all in pixels). `bau` gives
    /// the font of the label; `icons` the TOOLS sprites of the categories in kOrder (their first
    /// building's icon of the pop-up, BuildPanel::category_icon; none: a part left empty);
    /// `middle_icon` that of the building in the middle (none: an empty middle). Every icon stands
    /// in the pop-up's frame (`gfx_bauhaus` + 3, lit when aimed at).
    void open(std::int32_t x, std::int32_t y, const ui::Rect& area, double scale, const assets::GadgetLayout& bau,
              const std::array<std::optional<std::int32_t>, kParts>& icons, std::optional<std::int32_t> middle_icon,
              std::int32_t gfx_bauhaus);
    void close() noexcept { m_panel.reset(); }
    [[nodiscard]] bool is_open() const noexcept { return m_panel.has_value(); }
    /// The ring's middle in pixels.
    [[nodiscard]] std::int32_t x() const noexcept { return m_x; }
    [[nodiscard]] std::int32_t y() const noexcept { return m_y; }
    [[nodiscard]] double scale() const noexcept { return m_scale; }

    /// Highlights a part (kMiddle or 0..7).
    void aim(std::int32_t part);
    /// The mouse at (x, y) pixels: aims at the part there.
    void aim_at(std::int32_t x, std::int32_t y) { aim(part_at(x - m_x, y - m_y, m_scale)); }
    [[nodiscard]] std::int32_t aimed() const noexcept { return m_aimed; }
    /// Whether a part of the ring (not the middle) was aimed at since it opened: a release then
    /// picks it, otherwise the ring stays open for a click.
    [[nodiscard]] bool left_middle() const noexcept { return m_left_middle; }
    /// The aimed part's category button; nothing for the middle.
    [[nodiscard]] std::optional<std::int32_t> aimed_category() const noexcept;
    /// Whether the middle has a building to pick.
    [[nodiscard]] bool has_middle() const noexcept { return m_has_middle; }

    /// The name over the ring (the aimed category or building).
    void set_label(std::string text);
    /// The icons and the label, relative to origin_x(), origin_y().
    [[nodiscard]] std::vector<ui::DrawItem> draw(const std::array<const ui::Font*, ui::kFontSlots>& fonts) const;
    [[nodiscard]] std::int32_t origin_x() const noexcept;
    [[nodiscard]] std::int32_t origin_y() const noexcept;

private:
    std::optional<ui::Panel> m_panel;
    std::int32_t m_x = 0;
    std::int32_t m_y = 0;
    double m_scale = 1.0;
    std::int32_t m_aimed = kMiddle;
    bool m_left_middle = false;
    bool m_has_middle = false;
};

}  // namespace o1602::app
