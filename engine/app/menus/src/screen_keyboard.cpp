// SPDX-License-Identifier: GPL-3.0-or-later
#include "screen_keyboard.hpp"

#include <algorithm>
#include <string_view>

#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

using Id = ui::Form::Id;
using ui::Rect;

constexpr Id kShift = 1;
constexpr Id kSpace = 2;
constexpr Id kDelete = 3;
constexpr Id kEnter = 4;
constexpr Id kHide = 5;
constexpr Id kSymbols = 6;
constexpr Id kChar = 100;  // + row * kRowIds + column
constexpr Id kRowIds = 32;

/// The other characters an address, a password or a message may have: every one of ASCII but letters
/// and digits, the same in every language.
constexpr std::array<std::string_view, 4> kSymbolRows = {"1234567890", "@-_.,:;!?'\"", "#$%&/\\*+=~|", "()[]{}<>^`"};

/// The capital of a Windows-1252 letter (ä gives Ä); others stay.
char capital(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    if (u >= 'a' && u <= 'z') {
        return static_cast<char>(u - 0x20);
    }
    if (u >= 0xE0 && u <= 0xFE && u != 0xF7) {
        return static_cast<char>(u - 0x20);
    }
    return c;
}

Rect key_rect(std::int32_t row, double column, std::int32_t width) {
    const double x = ScreenKeyboard::kMargin + column * (ScreenKeyboard::kKeyW + ScreenKeyboard::kGap);
    return Rect{static_cast<std::int32_t>(x),
                ScreenKeyboard::kMargin + row * (ScreenKeyboard::kKeyH + ScreenKeyboard::kGap),
                width * ScreenKeyboard::kKeyW + (width - 1) * ScreenKeyboard::kGap, ScreenKeyboard::kKeyH};
}

}  // namespace

std::array<std::string, 4> ScreenKeyboard::rows() {
    std::array<std::string, 4> out;
    for (std::size_t r = 0; r < out.size(); ++r) {
        out[r] = ui::tr("keyboard.row" + std::to_string(r + 1));
        out[r].resize(std::min<std::size_t>(out[r].size(), kColumns));  // a longer row of a catalogue is cut
    }
    return out;
}

std::array<std::string, 4> ScreenKeyboard::shown_rows() const {
    if (!m_symbols) {
        return rows();
    }
    std::array<std::string, 4> out;
    std::ranges::copy(kSymbolRows, out.begin());
    return out;
}

std::vector<ui::DrawItem> ScreenKeyboard::draw(const std::array<const ui::Font*, ui::kFontSlots>& fonts) {
    layout();
    return m_form.draw(fonts);
}

std::optional<ScreenKeyboard::Press> ScreenKeyboard::mouse(std::int32_t x, std::int32_t y, bool down) {
    layout();
    const auto id = m_form.mouse(x, y, down);
    if (!id) {
        return std::nullopt;
    }
    switch (*id) {
        case kShift:
            m_shift = !m_shift;
            return std::nullopt;
        case kSymbols:
            m_symbols = !m_symbols;
            m_shift = false;
            return std::nullopt;
        case kSpace:
            return Press{Press::Kind::Text, " ", 0};
        case kDelete:
            return Press{Press::Kind::Key, {}, ui::kKeyBackspace};
        case kEnter:
            return Press{Press::Kind::Key, {}, ui::kKeyEnter};
        case kHide:
            return Press{Press::Kind::Hide, {}, 0};
        default:
            break;
    }
    const std::array<std::string, 4> chars = shown_rows();
    const Id row = (*id - kChar) / kRowIds;
    const Id column = (*id - kChar) % kRowIds;
    if (*id < kChar || row >= static_cast<Id>(chars.size()) ||
        column >= static_cast<Id>(chars[static_cast<std::size_t>(row)].size())) {
        return std::nullopt;
    }
    char c = chars[static_cast<std::size_t>(row)][static_cast<std::size_t>(column)];
    if (m_shift) {
        c = capital(c);
        m_shift = false;
    }
    return Press{Press::Kind::Text, std::string(1, c), 0};
}

void ScreenKeyboard::layout() {
    ui::Form& f = m_form;
    f.clear();
    f.panel(Rect{0, 0, kWidth, kHeight});
    const std::array<std::string, 4> chars = shown_rows();
    for (std::size_t r = 0; r < chars.size(); ++r) {
        const std::string& row = chars[r];
        // Shorter rows in the middle, as on a keyboard.
        const double first = (kColumns - static_cast<double>(row.size())) / 2.0;
        for (std::size_t c = 0; c < row.size(); ++c) {
            const char shown = m_shift ? capital(row[c]) : row[c];
            f.button(kChar + static_cast<Id>(r) * kRowIds + static_cast<Id>(c),
                     key_rect(static_cast<std::int32_t>(r), first + static_cast<double>(c), 1), std::string(1, shown));
        }
    }
    constexpr std::int32_t kLast = kRows - 1;
    f.button(kShift, key_rect(kLast, 0, 2), ui::tr("keyboard.shift"), !m_symbols, m_shift);
    f.button(kSymbols, key_rect(kLast, 2, 1), "@#", true, m_symbols);
    f.button(kSpace, key_rect(kLast, 3, 2), ui::tr("keyboard.space"));
    f.button(kDelete, key_rect(kLast, 5, 2), ui::tr("keyboard.delete"));
    f.button(kEnter, key_rect(kLast, 7, 2), ui::tr("keyboard.enter"));
    f.button(kHide, key_rect(kLast, 9, 2), ui::tr("keyboard.hide"));
}

}  // namespace o1602::app
