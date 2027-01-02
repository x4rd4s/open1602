// SPDX-License-Identifier: GPL-3.0-or-later
// The keyboard on the screen (engine/app/menus/src/screen_keyboard.hpp).

#include <array>
#include <cctype>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include "../test_framework.hpp"
#include "screen_keyboard.hpp"

#include "o1602/ui/localization.hpp"

using namespace o1602;
using app::ScreenKeyboard;

namespace {

constexpr std::array<const ui::Font*, ui::kFontSlots> kNoFonts = {nullptr, nullptr, nullptr};

std::optional<ScreenKeyboard::Press> press(ScreenKeyboard& keyboard, const std::string& text) {
    std::optional<std::pair<std::int32_t, std::int32_t>> at;
    for (const ui::DrawItem& d : keyboard.draw(kNoFonts)) {
        if (d.kind == ui::DrawItem::Kind::Text && d.text == text) {
            at = std::pair{d.x, d.y - 4};
        }
    }
    REQUIRE(at.has_value());
    (void)keyboard.mouse(at->first, at->second, true);
    return keyboard.mouse(at->first, at->second, false);
}

}  // namespace

TEST_CASE("screen keyboard: letters, a capital after Shift, space, delete, enter and hide") {
    ui::set_language("de");
    ScreenKeyboard keyboard;
    keyboard.open();
    auto p = press(keyboard, "q");
    REQUIRE(p.has_value());
    CHECK(p->kind == ScreenKeyboard::Press::Kind::Text);
    CHECK(p->text == "q");
    CHECK(!press(keyboard, ui::tr("keyboard.shift")));
    CHECK(keyboard.shift());
    p = press(keyboard, "\xC4");  // Ä, shown as a capital while Shift is on
    REQUIRE(p.has_value());
    CHECK(p->text == "\xC4");
    CHECK(!keyboard.shift());  // one letter long
    CHECK(press(keyboard, ui::tr("keyboard.space"))->text == " ");
    CHECK(press(keyboard, ui::tr("keyboard.delete"))->key == ui::kKeyBackspace);
    CHECK(press(keyboard, ui::tr("keyboard.enter"))->key == ui::kKeyEnter);
    CHECK(press(keyboard, ui::tr("keyboard.hide"))->kind == ScreenKeyboard::Press::Kind::Hide);
    // The symbols hold every character of ASCII that is neither a letter nor a digit: a mail
    // address and any password can be typed.
    CHECK(!press(keyboard, "@#"));
    for (char c = '!'; c <= '~'; ++c) {
        if (std::isalnum(static_cast<unsigned char>(c)) == 0) {
            CHECK(press(keyboard, std::string(1, c))->text == std::string(1, c));
        }
    }
    CHECK(!press(keyboard, "@#"));
    CHECK(press(keyboard, "q")->text == "q");
    for (const std::string_view code : {"de", "en"}) {
        ui::set_language(code);
        for (const std::string& row : ScreenKeyboard::rows()) {
            CHECK(!row.empty());
            CHECK(row.size() <= static_cast<std::size_t>(ScreenKeyboard::kColumns));
        }
    }
    ui::set_language(ui::kFallbackLanguage);
}
