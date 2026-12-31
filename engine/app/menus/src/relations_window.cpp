// SPDX-License-Identifier: GPL-3.0-or-later
#include "relations_window.hpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

#include "banner_graphic.hpp"
#include "diplomacy_strip.hpp"
#include "names.hpp"
#include "parchment_painter.hpp"

#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

using ui::Align;
using ui::Rect;

constexpr ui::Form::Id kClose = 1;
constexpr ui::Form::Id kRow = 100;  // + the player's number

constexpr std::int32_t kMargin = 14;
constexpr std::int32_t kHeaderY = 54;
constexpr std::int32_t kTableY = 88;
constexpr std::int32_t kFooterH = 62;
constexpr std::int32_t kRowH = 46;
constexpr std::int32_t kLowRowH = 40;  // with more than kHighRows players
constexpr std::size_t kHighRows = 8;
constexpr std::int32_t kNameX = 58;

/// The columns of coats of arms: where they start and end, and their headings.
struct Column {
    std::int32_t x;
    std::int32_t end;
    std::string_view heading;
    std::int32_t ink;
};
constexpr std::array<Column, 3> kColumns = {{
    {248, 440, "relations.war", ui::kTextInkRed},
    {448, 578, "relations.alliance", ui::kTextInkGreen},
    {586, 726, "relations.trade", ui::kTextInk},
}};

// The signs over the columns, a character a design unit: '#' outline, 'o' the sign's colour.
using Sign = std::array<std::string_view, 16>;
constexpr Sign kSwords = {
    "###..........###", "#oo#........#oo#", "#ooo#......#ooo#", ".#ooo#....#ooo#.",
    "..#ooo#..#ooo#..", "...#ooo##ooo#...", "....#oooooo#....", ".....#oooo#.....",
    "..#..#oooo#..#..", "..##oooooooo##..", "...#ooo##ooo#...", "...##o#..#o##...",
    "..#oo##..##oo#..", ".#oo#.#..#.#oo#.", "#oo#........#oo#", "###..........###",
};
constexpr Sign kRings = {
    "................", "................", "................", "..#####..#####..",
    ".#ooooo##ooooo#.", "#oo###oooo###oo#", "#o#..#o##o#..#o#", "#o#..#o##o#..#o#",
    "#o#..#o##o#..#o#", "#o#..#o##o#..#o#", "#oo###oooo###oo#", ".#ooooo##ooooo#.",
    "..#####..#####..", "................", "................", "................",
};

void draw_sign(ParchmentPainter& p, const Sign& sign, std::int32_t x, std::int32_t y, std::uint8_t outline,
               std::uint8_t colour) {
    for (std::size_t row = 0; row < sign.size(); ++row) {
        const std::string_view line = sign[row];
        for (std::size_t first = 0; first < line.size();) {
            const std::size_t end = std::min(line.find_first_not_of(line[first], first), line.size());
            if (line[first] != '.') {
                p.fill(Rect{x + static_cast<std::int32_t>(first), y + static_cast<std::int32_t>(row),
                            static_cast<std::int32_t>(end - first), 1},
                       line[first] == '#' ? outline : colour);
            }
            first = end;
        }
    }
}

std::int32_t row_height(std::size_t players) noexcept {
    if (players <= kHighRows) {
        return kRowH;
    }
    constexpr std::int32_t kRoom = RelationsWindow::kMaxHeight - kTableY - kFooterH;
    return std::clamp(kRoom / static_cast<std::int32_t>(players), 1, kLowRowH);
}

}  // namespace

std::int32_t RelationsWindow::height_for(std::size_t players) noexcept {
    return std::min(kMaxHeight, kTableY + static_cast<std::int32_t>(players) * row_height(players) + kFooterH);
}

std::vector<ui::DrawItem> RelationsWindow::draw(const sim::World& world, sim::PlayerId local,
                                                const render::BannerTable* banners,
                                                const std::array<const ui::Font*, ui::kFontSlots>& fonts) {
    const GoodsStyle& s = m_style;
    const ui::FormStyle& st = s.form;
    m_local = local;
    const std::vector<sim::PlayerId> players = diplomacy::partners(world, sim::kNoPlayer);
    const std::int32_t height = m_height = height_for(players.size());
    m_form.clear();
    ParchmentPainter below(scale(), fonts);
    ParchmentPainter above(scale(), fonts);
    below.frame(kWidth, height, s);
    above.text(Rect{0, 10, kWidth, 30}, ui::tr("relations.title"), Align::Centre, st.text);
    const Rect close{kWidth - 40, 8, 30, 30};
    m_form.row(kClose, close, false);
    above.cross(close, s.dark);

    above.text(Rect{kMargin + 2, kHeaderY, 160, 24}, ui::tr("relations.player"), Align::Left, st.dim, kFontMedium);
    for (const Column& c : kColumns) {
        above.text(Rect{c.x + 26, kHeaderY, c.end - c.x - 26, 24}, ui::tr(c.heading), Align::Left, c.ink, kFontMedium);
    }
    draw_sign(above, kSwords, kColumns[0].x + 3, kHeaderY + 4, s.dark, s.light);
    draw_sign(above, kRings, kColumns[1].x + 3, kHeaderY + 4, s.dark, s.green);
    above.sprite(Rect{kColumns[2].x, kHeaderY + 1, 22, 22}, m_coin);
    below.fill(Rect{kMargin, kTableY - 5, kWidth - 2 * kMargin, 1}, s.shade);

    const render::BannerArt art = render::BannerArt::arms_at(m_arms);
    const std::int32_t row_h = row_height(players.size());
    const std::int32_t arms_h = std::max(1, row_h - 12);
    const std::int32_t arms_w = std::max(1, arms_h * 4 / 5);
    const auto arms = [&](sim::PlayerId p, std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) {
        const render::Banner* banner = banner_of(banners, world.player(p));
        // The original has no coat of arms for the pirates and the natives; a package may draw one.
        const char* own = world.acts_as(p, sim::FactionBehaviour::Pirates)   ? "open1602:pirate_arms"
                          : world.acts_as(p, sim::FactionBehaviour::Natives) ? "open1602:native_arms"
                                                                             : nullptr;
        if (own != nullptr && !package_arms_of(art, banner)) {
            if (const auto icon = ui::package_icon_sprite(own)) {
                above.sprite(Rect{x, y, w, h}, *icon);
                return;
            }
        }
        BannerSprite sprite = banner_sprite(art, banner);
        above.sprite(Rect{x, y, w, h}, sprite.gfx, std::move(sprite.tint));
    };
    const sim::Diplomacy& d = world.diplomacy();
    for (std::size_t i = 0; i < players.size(); ++i) {
        const sim::PlayerId a = players[i];
        const std::int32_t y = kTableY + static_cast<std::int32_t>(i) * row_h;
        const Rect row{kMargin, y, kWidth - 2 * kMargin, row_h};
        if (i % 2 != 0) {
            below.fill(row, s.band, true);
        }
        m_form.row(kRow + a, row, false);
        const std::int32_t arms_y = y + (row_h - arms_h) / 2;
        arms(a, kMargin + 6, arms_y, arms_w, arms_h);
        above.text(Rect{kNameX, y, kColumns[0].x - kNameX - 8, row_h}, player_name(*world.player(a)), Align::Left,
                   st.text, kFontMedium);
        std::array<std::vector<sim::PlayerId>, kColumns.size()> with;
        with[0] = diplomacy::enemies(world, a);
        for (const sim::PlayerId b : players) {
            if (a == b || a >= d.size() || b >= d.size()) {
                continue;
            }
            if (d.allied(a, b)) {
                with[1].push_back(b);
            }
            if (d.relation(a, b).trade == sim::Treaty::Signed) {
                with[2].push_back(b);
            }
        }
        for (std::size_t k = 0; k < with.size(); ++k) {
            const Column& c = kColumns[k];
            if (with[k].empty()) {
                above.text(Rect{c.x + 4, y, 20, row_h}, "-", Align::Left, st.dim, kFontMedium);
                continue;
            }
            // Side by side; if they do not fit, small ones in two lines, and only if there are more
            // still they overlap.
            const auto count = static_cast<std::int32_t>(with[k].size());
            const bool small = count * (arms_w + 5) - 5 > c.end - c.x;
            const std::int32_t h = small ? std::max(1, (row_h - 6) / 2) : arms_h;
            const std::int32_t w = small ? std::max(1, h * 4 / 5) : arms_w;
            const std::int32_t per_line = small ? (count + 1) / 2 : count;
            const std::int32_t room = c.end - c.x - w;
            const std::int32_t gap = small ? 3 : 5;
            for (std::int32_t n = 0; n < count; ++n) {
                const std::int32_t at = n % per_line;
                const std::int32_t x = (w + gap) * (per_line - 1) <= room ? (w + gap) * at : room * at / (per_line - 1);
                const std::int32_t top = small ? y + 2 + n / per_line * (h + 2) : arms_y;
                arms(with[k][static_cast<std::size_t>(n)], c.x + x, top, w, h);
            }
        }
    }

    // The foot: the player under the mouse in words, else how to read the window.
    const auto hovered = m_form.hovered();
    const auto shown = hovered && *hovered >= kRow
                           ? std::ranges::find(players, static_cast<sim::PlayerId>(*hovered - kRow))
                           : players.end();
    std::string words = ui::tr("relations.hint");
    if (shown != players.end()) {
        words = diplomacy::wars_text(world, *shown) + ".";
        if (const std::string team = diplomacy::team_text(*world.player(*shown)); !team.empty()) {
            words = player_name(*world.player(*shown)) + team + ": " + words;
        }
        std::string allies;
        for (const sim::PlayerId b : players) {
            if (b != *shown && *shown < d.size() && b < d.size() && d.allied(*shown, b)) {
                allies += (allies.empty() ? "" : ", ") + player_name(*world.player(b));
            }
        }
        if (!allies.empty()) {
            words += " " + ui::tr("relations.allies", {player_name(*world.player(*shown)), allies}) + ".";
        }
    }
    above.paragraph(Rect{kMargin + 2, height - kFooterH + 12, kWidth - 2 * kMargin - 4, 40}, words, st.dim, kFontMedium,
                    20);

    std::vector<ui::DrawItem> out = std::move(below.items());
    for (std::vector<ui::DrawItem> more : {m_form.draw(fonts), std::move(above.items())}) {
        out.insert(out.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
    }
    return out;
}

RelationsWindow::Result RelationsWindow::mouse(std::int32_t x, std::int32_t y, bool down, ui::MouseButton button) {
    const auto id = m_form.mouse(x, y, down, button);
    if (!id) {
        return Result::None;
    }
    if (*id == kClose) {
        return Result::Close;
    }
    m_partner = static_cast<sim::PlayerId>(*id - kRow);
    return m_partner == m_local ? Result::None : Result::Partner;  // no treaties with oneself
}

}  // namespace o1602::app
