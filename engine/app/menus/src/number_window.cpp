// SPDX-License-Identifier: GPL-3.0-or-later
#include "number_window.hpp"

#include <algorithm>
#include <charconv>
#include <utility>

#include "o1602/ui/localization.hpp"
#include "o1602/ui/text_caret.hpp"

namespace o1602::app {

namespace {
constexpr ui::Form::Id kField = 1;
constexpr ui::Form::Id kOk = 2;
constexpr ui::Form::Id kCancel = 3;
constexpr std::int32_t kMargin = 24;
constexpr std::size_t kMostDigits = 6;
}  // namespace

void NumberWindow::open(NumberPrompt prompt) {
    m_text = std::to_string(prompt.value);
    m_prompt = std::move(prompt);
    layout();
    m_form.select_all();
    m_form.cancel_press();
}

void NumberWindow::layout() {
    ui::Form& f = m_form;
    f.clear();
    if (!m_prompt) {
        return;
    }
    constexpr std::int32_t kInner = kWidth - 2 * kMargin;
    constexpr std::int32_t kButtonW = 180;
    constexpr std::int32_t kButtonY = kHeight - kMargin - 44;
    f.panel(ui::Rect{0, 0, kWidth, kHeight});
    f.label(ui::Rect{kMargin, 20, kInner, 24}, m_prompt->title, ui::Align::Centre, ui::Form::Tone::Heading);
    f.field(kField, ui::Rect{kMargin, 56, kButtonW, 34}, m_text);
    f.set_focus(kField);
    f.label(ui::Rect{kMargin + kButtonW + 12, 56, kInner - kButtonW - 12, 34},
            ui::tr(m_prompt->range, {std::to_string(m_prompt->most), std::to_string(m_prompt->least)}));
    f.button(kOk, ui::Rect{kMargin, kButtonY, kButtonW, 44}, ui::tr("number.ok"), true, true);
    f.button(kCancel, ui::Rect{kWidth - kMargin - kButtonW, kButtonY, kButtonW, 44}, ui::tr("number.cancel"));
}

std::vector<ui::DrawItem> NumberWindow::draw(const std::array<const ui::Font*, ui::kFontSlots>& fonts) {
    layout();
    return m_form.draw(fonts);
}

std::optional<sim::Command> NumberWindow::mouse(std::int32_t x, std::int32_t y, bool down) {
    layout();
    const auto id = m_form.mouse(x, y, down);
    if (id == kOk) {
        return confirm();
    }
    if (id == kCancel) {
        close();
    }
    return std::nullopt;
}

void NumberWindow::type(std::string_view text) {
    std::string digits(text);
    std::erase_if(digits, [](char c) { return c < '0' || c > '9'; });
    if (!digits.empty()) {
        m_form.insert(m_text, digits, kMostDigits);
    }
}

std::optional<sim::Command> NumberWindow::key(int key) {
    if (key == ui::kKeyEnter) {
        return confirm();
    }
    if (key == ui::kKeyEscape) {
        close();
    } else {
        (void)m_form.edit(m_text, key);
    }
    return std::nullopt;
}

std::optional<sim::Command> NumberWindow::confirm() {
    const std::optional<NumberPrompt> prompt = std::exchange(m_prompt, std::nullopt);
    std::uint32_t typed = 0;
    // Nothing typed changes nothing.
    if (!prompt || std::from_chars(m_text.data(), m_text.data() + m_text.size(), typed).ec != std::errc{}) {
        return std::nullopt;
    }
    return prompt->order(std::clamp(typed, prompt->least, std::max(prompt->least, prompt->most)));
}

}  // namespace o1602::app
