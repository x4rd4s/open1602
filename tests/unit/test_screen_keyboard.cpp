// SPDX-License-Identifier: GPL-3.0-or-later
// The keyboard on the screen (engine/app/src/screen_keyboard.hpp).

#include <array>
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
    for (const ui::DrawItem& d : keyboard.draw(kNoFonts)) {
        if (d.kind == ui::DrawItem::Kind::Text && d.text == text) {
            (void)keyboard.mouse(d.x, d.y - 4, true);
            return keyboard.mouse(d.x, d.y - 4, false);
        }
    }
    REQUIRE(!"no such key");
    return std::nullopt;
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
    for (const std::string_view code : {"de", "en"}) {
        ui::set_language(code);
        for (const std::string& row : ScreenKeyboard::rows()) {
            CHECK(!row.empty());
            CHECK(row.size() <= static_cast<std::size_t>(ScreenKeyboard::kColumns));
        }
    }
    ui::set_language(ui::kFallbackLanguage);
}
