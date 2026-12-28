// SPDX-License-Identifier: GPL-3.0-or-later
//
// The window "Diplomatie: alle Spieler" over the map, Open1602's own: for every human and computer
// still in the game the coats of arms of those it is at war with, allied with and trades with.
// Wars with the pirates and the natives show too, as a skull and a native
// on a shield.
// Whoever is not named lives in peace with it. A player's row under the mouse is put into words at
// the foot; a click on it opens the treaties with that player in the side panel. The window only
// reads the world. It is drawn on the parchment of the window "Warenbilanz" (goods_window.hpp).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "goods_window.hpp"

#include "o1602/render/banner.hpp"
#include "o1602/sim/world.hpp"
#include "o1602/ui/form.hpp"

namespace o1602::app {

class RelationsWindow {
public:
    /// Close the window; or open the treaties with partner().
    enum class Result : std::uint8_t { None, Close, Partner };
    static constexpr std::int32_t kWidth = GoodsWindow::kWidth;
    /// The highest it gets: with more players the rows are lower.
    static constexpr std::int32_t kMaxHeight = GoodsWindow::kHeight;

    explicit RelationsWindow(GoodsStyle style) : m_style(style), m_form(style.form) {}

    /// The sprites in TOOLS: the first coat of arms and the coin.
    void set_graphics(std::int32_t arms, std::int32_t coin) noexcept {
        m_arms = arms;
        m_coin = coin;
    }
    void set_scale(double scale) { m_form.set_scale(scale); }
    [[nodiscard]] double scale() const noexcept { return m_form.scale(); }
    void open() noexcept { m_form.forget_mouse(); }
    /// The mouse is elsewhere: no row stays highlighted.
    void leave() noexcept { m_form.forget_mouse(); }
    /// Its rows as targets of the controller while the mouse, at (x, y), is elsewhere.
    void add_targets(std::int32_t x, std::int32_t y) const { m_form.add_targets(x, y); }
    /// Forgets the button held (the game lost the focus: its release may never come).
    void cancel_press() noexcept { m_form.cancel_press(); }

    /// The window's height in design units for `players` rows, and as last laid out.
    [[nodiscard]] static std::int32_t height_for(std::size_t players) noexcept;
    [[nodiscard]] std::int32_t height() const noexcept { return m_height; }

    /// Everything to draw, relative to the window's top left, over the parchment. It lays the
    /// window out; mouse() answers what was drawn last. `local`: whose treaties a click opens, no
    /// player for a spectator.
    [[nodiscard]] std::vector<ui::DrawItem> draw(const sim::World& world, sim::PlayerId local,
                                                 const render::BannerTable* banners,
                                                 const std::array<const ui::Font*, ui::kFontSlots>& fonts);
    /// The mouse in pixels relative to the window's top left.
    Result mouse(std::int32_t x, std::int32_t y, bool down, ui::MouseButton button = ui::MouseButton::Left);
    /// The player whose row was clicked last (after Result::Partner).
    [[nodiscard]] sim::PlayerId partner() const noexcept { return m_partner; }

    [[nodiscard]] const ui::Form& form() const noexcept { return m_form; }

private:
    GoodsStyle m_style;
    ui::Form m_form;
    std::int32_t m_arms = 548;
    std::int32_t m_coin = 46;
    std::int32_t m_height = kMaxHeight;
    sim::PlayerId m_local = sim::kNoPlayer;    ///< as last laid out
    sim::PlayerId m_partner = sim::kNoPlayer;  ///< the row clicked
};

}  // namespace o1602::app
