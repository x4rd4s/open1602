// SPDX-License-Identifier: GPL-3.0-or-later
//
// The painter of the windows on a parchment ("Warenbilanz", "Diplomatie: alle Spieler"): what they
// draw below and above the widgets of their form.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "goods_window.hpp"

#include "o1602/ui/font.hpp"
#include "o1602/ui/form.hpp"
#include "o1602/ui/panel.hpp"

namespace o1602::app {

constexpr std::int32_t kFontNormal = 0;
constexpr std::int32_t kFontSmall = 1;   // column heads, axes, hints
constexpr std::int32_t kFontMedium = 3;  // the rows, with a shadow

/// Draw items in design units, turned into pixels of the form's scale.
class ParchmentPainter {
public:
    using Rect = ui::Rect;
    using Align = ui::Align;

    ParchmentPainter(double scale, const std::array<const ui::Font*, ui::kFontSlots>& fonts)
        : m_scale(scale), m_fonts(fonts) {}

    [[nodiscard]] std::vector<ui::DrawItem>& items() noexcept { return m_out; }

    /// A rectangle of a palette colour; `half`: at half strength over what lies below.
    void fill(Rect r, std::uint8_t colour, bool half = false) {
        if (r.w <= 0 || r.h <= 0) {
            return;
        }
        ui::DrawItem d;
        d.kind = ui::DrawItem::Kind::Fill;
        d.x = px(r.x);
        d.y = px(r.y);
        d.w = std::max(1, px(r.x + r.w) - d.x);
        d.h = std::max(1, px(r.y + r.h) - d.y);
        d.colour = colour;
        d.half = half;
        m_out.push_back(d);
    }
    /// An outline `width` thick.
    void outline(Rect r, std::uint8_t colour, std::int32_t width = 1) {
        fill(Rect{r.x, r.y, r.w, width}, colour);
        fill(Rect{r.x, r.y + r.h - width, r.w, width}, colour);
        fill(Rect{r.x, r.y + width, width, r.h - 2 * width}, colour);
        fill(Rect{r.x + r.w - width, r.y + width, width, r.h - 2 * width}, colour);
    }
    /// A triangle pointing left or right, its tip at (x, y).
    void arrow(std::int32_t x, std::int32_t y, bool left, std::int32_t size, std::uint8_t colour) {
        for (std::int32_t i = 0; i < size; ++i) {
            fill(Rect{left ? x + i : x - i, y - i, 1, 2 * i + 1}, colour);
        }
    }
    /// Text in the box, vertically centred and cut to its width.
    void text(Rect r, std::string t, Align align, std::int32_t colour, std::int32_t font = kFontNormal) {
        const ui::Font* f = m_fonts[static_cast<std::size_t>(font)];
        ui::DrawItem d;
        d.kind = ui::DrawItem::Kind::Text;
        d.block = font;
        d.colour = colour;
        d.align = align;
        d.text = ui::fit_text(f, std::move(t), std::max(r.w, 0), false);
        const std::int32_t x = align == Align::Left ? r.x : align == Align::Right ? r.x + r.w : r.x + r.w / 2;
        d.x = px(x);
        d.y = px(ui::text_bottom(f, r.y, r.h));
        m_out.push_back(std::move(d));
    }
    /// Text wrapped into lines `line` apart, as many as fit the box.
    void paragraph(Rect r, const std::string& t, std::int32_t colour, std::int32_t font, std::int32_t line) {
        const ui::Font* f = m_fonts[static_cast<std::size_t>(font)];
        const std::vector<std::string> lines =
            f != nullptr ? ui::wrap_text(*f, t, static_cast<std::uint32_t>(std::max(0.0, r.w * f->design_scale())))
                         : std::vector<std::string>{t};
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const std::int32_t y = r.y + static_cast<std::int32_t>(i) * line;
            if (y + line > r.y + r.h) {
                break;
            }
            text(Rect{r.x, y, r.w, line}, lines[i], Align::Left, colour, font);
        }
    }
    /// The window's frame: a dark outline, lit at the top left and shaded at the bottom right.
    void frame(std::int32_t w, std::int32_t h, const GoodsStyle& s) {
        outline(Rect{0, 0, w, h}, s.dark, 2);
        fill(Rect{2, 2, w - 4, 1}, s.light);
        fill(Rect{2, 3, 1, h - 5}, s.light);
        fill(Rect{2, h - 3, w - 4, 1}, s.shade);
        fill(Rect{w - 3, 3, 1, h - 5}, s.shade);
    }
    /// The cross of the close button, 30 x 30.
    void cross(Rect close, std::uint8_t colour) {
        for (std::int32_t i = 0; i < 15; ++i) {
            fill(Rect{close.x + 7 + i, close.y + 7 + i, 3, 3}, colour);
            fill(Rect{close.x + 7 + i, close.y + 21 - i, 3, 3}, colour);
        }
    }
    /// A sprite of TOOLS fitted into the box.
    void sprite(Rect r, std::int32_t gfx, std::optional<ui::ColourTint> tint = std::nullopt) {
        ui::DrawItem d;
        d.kind = ui::DrawItem::Kind::Sprite;
        d.block = 0;
        d.gfx = gfx;
        d.tint = std::move(tint);
        d.x = px(r.x);
        d.y = px(r.y);
        d.w = px(r.x + r.w) - d.x;
        d.h = px(r.y + r.h) - d.y;
        m_out.push_back(d);
    }

private:
    [[nodiscard]] std::int32_t px(std::int32_t v) const { return ui::to_pixels(v, m_scale); }

    std::vector<ui::DrawItem> m_out;
    double m_scale;
    const std::array<const ui::Font*, ui::kFontSlots>& m_fonts;
};

}  // namespace o1602::app
