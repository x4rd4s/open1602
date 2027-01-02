// SPDX-License-Identifier: GPL-3.0-or-later
//
// A small window to type a number in (Open1602): the limits and amounts that the original sets with
// sliders only. It opens with the old number selected, so that typing replaces it at once; Enter or
// "OK" takes the number, Escape or "Cancel" closes the window and changes nothing.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "o1602/sim/simulation.hpp"
#include "o1602/ui/form.hpp"

namespace o1602::app {

/// A number a window asks for.
struct NumberPrompt {
    std::string title;
    std::uint32_t value = 0;  ///< the number now
    std::uint32_t most = 0;   ///< a larger one typed becomes this
    std::function<sim::Command(std::uint32_t)> order;
    std::uint32_t least = 0;             ///< a smaller one typed becomes this
    const char* range = "number.range";  ///< says what may be typed: {1} the most, {2} the least
};

class NumberWindow {
public:
    static constexpr std::int32_t kWidth = 420;
    static constexpr std::int32_t kHeight = 178;

    void set_style(const ui::FormStyle& style) { m_form.set_style(style); }
    void set_scale(double scale) { m_form.set_scale(scale); }
    [[nodiscard]] double scale() const noexcept { return m_form.scale(); }

    void open(NumberPrompt prompt);
    void close() noexcept { m_prompt.reset(); }
    [[nodiscard]] bool is_open() const noexcept { return m_prompt.has_value(); }
    void cancel_press() noexcept { m_form.cancel_press(); }
    [[nodiscard]] const std::string& text() const noexcept { return m_text; }
    [[nodiscard]] std::string selected_text() const { return m_form.selected_text(); }

    /// Everything to draw, relative to the window's top left.
    [[nodiscard]] std::vector<ui::DrawItem> draw(const std::array<const ui::Font*, ui::kFontSlots>& fonts);
    /// The mouse in pixels relative to the window's top left; the order of "OK".
    std::optional<sim::Command> mouse(std::int32_t x, std::int32_t y, bool down);
    /// Text typed: only its digits go in.
    void type(std::string_view text);
    /// A key of ui::TextCaret::edit(), Enter or Escape; the order of Enter.
    std::optional<sim::Command> key(int key);

private:
    void layout();
    /// Closes the window: the order, if a number stands in it.
    std::optional<sim::Command> confirm();

    std::optional<NumberPrompt> m_prompt;
    std::string m_text;
    ui::Form m_form;
};

}  // namespace o1602::app
