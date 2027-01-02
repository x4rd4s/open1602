// SPDX-License-Identifier: GPL-3.0-or-later
//
// Open1602's own keyboard on the screen, for typing a name with a controller where the system
// offers none (Steam's keyboard on the Steam Deck comes by itself): a window of keys in the
// player's language, its buttons the menus' own. The D-pad moves between its keys, A presses one.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "o1602/ui/form.hpp"

namespace o1602::app {

class ScreenKeyboard {
public:
    static constexpr std::int32_t kKeyW = 64;
    static constexpr std::int32_t kKeyH = 52;
    static constexpr std::int32_t kGap = 6;
    static constexpr std::int32_t kMargin = 16;
    static constexpr std::int32_t kColumns = 11;  ///< keys of the widest row
    static constexpr std::int32_t kRows = 5;      ///< four of characters, one of the other keys
    /// The window's size in design units.
    static constexpr std::int32_t kWidth = 2 * kMargin + kColumns * kKeyW + (kColumns - 1) * kGap;
    static constexpr std::int32_t kHeight = 2 * kMargin + kRows * kKeyH + (kRows - 1) * kGap;

    /// A key pressed: characters to type (Windows-1252), a key of the text fields (ui::kKeyBackspace,
    /// ui::kKeyEnter), or the keyboard hidden.
    struct Press {
        enum class Kind : std::uint8_t { Text, Key, Hide };
        Kind kind = Kind::Text;
        std::string text;
        int key = 0;
    };

    explicit ScreenKeyboard(ui::FormStyle style = {}) : m_form(style) {}

    /// A button held now may be let go elsewhere: forgotten without a click.
    void cancel_press() noexcept { m_form.cancel_press(); }
    void set_style(const ui::FormStyle& style) { m_form.set_style(style); }
    void set_scale(double scale) { m_form.set_scale(scale); }
    [[nodiscard]] double scale() const noexcept { return m_form.scale(); }

    /// Shown anew: small letters.
    void open() noexcept { m_shift = m_symbols = false; }
    /// The next letter comes as a capital (Shift pressed; one letter long).
    [[nodiscard]] bool shift() const noexcept { return m_shift; }

    /// Everything to draw, relative to the window's top left.
    [[nodiscard]] std::vector<ui::DrawItem> draw(const std::array<const ui::Font*, ui::kFontSlots>& fonts);
    /// The mouse in pixels relative to the window's top left: the key clicked, if any.
    std::optional<Press> mouse(std::int32_t x, std::int32_t y, bool down);

    /// The rows of characters in the player's language (keyboard.row1 .. keyboard.row4).
    [[nodiscard]] static std::array<std::string, 4> rows();

private:
    void layout();
    /// The rows on the keys now: rows(), or the symbols.
    [[nodiscard]] std::array<std::string, 4> shown_rows() const;

    ui::Form m_form;
    bool m_shift = false;
    bool m_symbols = false;  ///< the symbols in place of the letters
};

}  // namespace o1602::app
