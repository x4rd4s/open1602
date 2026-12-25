// SPDX-License-Identifier: GPL-3.0-or-later
// The window "Diplomatie: alle Spieler" (relations_window.hpp): whose coat of arms stands in which
// column, whom it leaves out, the words at its foot and what a click does.

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <vector>

#include "../test_framework.hpp"
#include "panel_common.hpp"
#include "relations_window.hpp"

#include "o1602/sim/diplomacy.hpp"
#include "o1602/ui/localization.hpp"
#include "o1602/ui/package_icons.hpp"

using namespace o1602;
using app::RelationsWindow;
using sim::Treaty;

namespace {

constexpr std::array<const ui::Font*, ui::kFontSlots> kNoFonts{};
constexpr std::int32_t kArms = 548;
constexpr std::int32_t kCoin = 46;
constexpr ui::Form::Id kClose = 1;
constexpr ui::Form::Id kRow = 100;
// Where the columns start: the row's own player, war, alliance, trade.
constexpr std::array<std::int32_t, 5> kColumns = {0, 248, 448, 586, RelationsWindow::kWidth};

struct Table {
    sim::World world{200, 200};
    render::BannerTable banners = render::BannerTable::original();
    RelationsWindow window{app::GoodsStyle{}};

    /// `count` players in the original's four colours in turn, then the pirates, at war with all; the
    /// others at peace.
    explicit Table(std::size_t count) {
        std::vector<sim::Player> p(count + 1);
        for (std::size_t i = 0; i < count; ++i) {
            p[i].role = i == 0 ? sim::PlayerRole::Human : sim::PlayerRole::Computer;
            p[i].name = "P" + std::to_string(i);
            p[i].banner = static_cast<sim::BannerId>(i % 4);
        }
        sim::make_neutral(p[count], sim::faction::kPirates);
        world.set_players(std::move(p));
        world.diplomacy().resize(count + 1);
        window.set_graphics(kArms, kCoin);
    }
    void both(sim::PlayerId a, sim::PlayerId b, Treaty sim::Relation::*treaty, Treaty v) {
        world.diplomacy().relation(a, b).*treaty = v;
        world.diplomacy().relation(b, a).*treaty = v;
    }
    std::vector<ui::DrawItem> draw(sim::PlayerId local = 0) { return window.draw(world, local, &banners, kNoFonts); }
    /// The coats of arms in row `player` and column `column` (0 own, 1 war, 2 alliance, 3 trade).
    std::vector<std::int32_t> arms(sim::PlayerId player, std::size_t column) {
        const auto items = draw();
        const ui::Rect row = rect(kRow + player);
        std::vector<std::int32_t> out;
        for (const ui::DrawItem& d : items) {
            if (d.kind == ui::DrawItem::Kind::Sprite && d.y >= row.y && d.y < row.y + row.h &&
                d.x >= kColumns[column] && d.x < kColumns[column + 1]) {
                out.push_back(d.gfx - kArms);
            }
        }
        return out;
    }
    ui::Rect rect(ui::Form::Id id) const {
        const auto& list = window.form().widgets();
        const auto at = std::ranges::find(list, id, &ui::Form::Widget::id);
        REQUIRE(at != list.end());
        return at->rect;
    }
    RelationsWindow::Result click(ui::Form::Id id) {
        const ui::Rect r = rect(id);
        (void)window.mouse(r.x + r.w / 2, r.y + r.h / 2, true);
        return window.mouse(r.x + r.w / 2, r.y + r.h / 2, false);
    }
};

using Arms = std::vector<std::int32_t>;

bool draws_text(const std::vector<ui::DrawItem>& items, const std::string& text) {
    return std::ranges::any_of(
        items, [&](const ui::DrawItem& d) { return d.kind == ui::DrawItem::Kind::Text && d.text.starts_with(text); });
}

}  // namespace

TEST_CASE("relations window: every player's wars, alliances and trade treaties, others' too") {
    Table t(4);
    t.both(1, 2, &sim::Relation::peace, Treaty::None);
    t.both(1, 3, &sim::Relation::peace, Treaty::None);
    t.both(2, 3, &sim::Relation::alliance, Treaty::Signed);
    t.both(0, 1, &sim::Relation::trade, Treaty::Signed);
    // An offer is no treaty yet; the pirates are nobody's row.
    t.world.diplomacy().relation(0, 2).trade = Treaty::Offered;
    t.world.diplomacy().relation(2, 0).trade = Treaty::Received;
    CHECK(t.arms(0, 0) == Arms{0});
    CHECK(t.arms(0, 1).empty());
    CHECK(t.arms(0, 2).empty());
    CHECK(t.arms(0, 3) == Arms{1});
    CHECK((t.arms(1, 1) == Arms{2, 3}));
    CHECK(t.arms(1, 3) == Arms{0});
    CHECK(t.arms(2, 1) == Arms{1});
    CHECK(t.arms(2, 2) == Arms{3});
    CHECK(t.arms(2, 3).empty());
    CHECK(t.arms(3, 2) == Arms{2});
    CHECK(std::ranges::none_of(t.window.form().widgets(), [](const auto& w) { return w.id == kRow + 4; }));
}

TEST_CASE("relations window: a war with the pirates shows their skull, not a player's coat of arms") {
    ui::set_package_icons(ui::builtin_icons());
    const auto pirate = ui::package_icon_sprite("open1602:pirate_arms");
    REQUIRE(pirate.has_value());
    Table t(3);
    t.both(0, 3, &sim::Relation::peace, Treaty::Signed);  // bought; the others are at war from the start
    CHECK(t.arms(1, 1).empty());                          // no pirates in this world
    sim::City nest;
    nest.owner = 3;
    t.world.set_cities({nest});
    CHECK((t.arms(1, 1) == Arms{*pirate - kArms}));
    CHECK(t.arms(0, 1).empty());
    ui::set_package_icons({});
}

TEST_CASE("relations window: a click on a player opens the treaties with it, not one's own row") {
    Table t(4);
    (void)t.draw();
    CHECK(t.click(kRow + 2) == RelationsWindow::Result::Partner);
    CHECK(t.window.partner() == 2);
    CHECK(t.click(kRow) == RelationsWindow::Result::None);
    CHECK(t.click(kClose) == RelationsWindow::Result::Close);
    // A spectator is none of the players: every row opens.
    (void)t.draw(sim::kNoPlayer);
    CHECK(t.click(kRow) == RelationsWindow::Result::Partner);
}

TEST_CASE("relations window: the player under the mouse in words at the foot") {
    Table t(3);
    t.both(1, 2, &sim::Relation::peace, Treaty::None);
    // Without a font the line is cut at its end: its start tells.
    const std::string hint = ui::tr("relations.hint").substr(0, 30);
    CHECK(draws_text(t.draw(), hint));
    const ui::Rect r = t.rect(kRow + 1);
    (void)t.window.mouse(r.x + 5, r.y + 5, false);
    CHECK(draws_text(t.draw(), ui::tr("diplomacy.wars", {"P1", "P2"}) + "."));
    // Its allies too; once the mouse is elsewhere, how to read the window again.
    t.both(1, 0, &sim::Relation::alliance, Treaty::Signed);
    CHECK(draws_text(t.draw(),
                     ui::tr("diplomacy.wars", {"P1", "P2"}) + ". " + ui::tr("relations.allies", {"P1", "P0"}) + "."));
    t.window.leave();
    CHECK(draws_text(t.draw(), hint));
}

TEST_CASE("relations window: many players stay inside the window, their arms inside the columns") {
    for (const std::size_t count : {std::size_t{2}, std::size_t{8}, std::size_t{12}, std::size_t{24}}) {
        Table t(count);
        for (std::size_t a = 0; a < count; ++a) {
            for (std::size_t b = 0; b < a; ++b) {
                t.both(static_cast<sim::PlayerId>(a), static_cast<sim::PlayerId>(b), &sim::Relation::peace,
                       Treaty::None);
            }
        }
        CHECK(t.arms(0, 1).size() == count - 1);
        CHECK(t.arms(0, 2).empty());
        CHECK(t.window.height() <= RelationsWindow::kMaxHeight);
        const ui::Rect last = t.rect(kRow + static_cast<ui::Form::Id>(count) - 1);
        CHECK(last.y + last.h <= t.window.height() - 50);  // above the foot
        for (const ui::DrawItem& d : t.draw()) {
            if (d.kind == ui::DrawItem::Kind::Sprite && d.x >= kColumns[1] && d.x < kColumns[2]) {
                CHECK(d.x + d.w <= kColumns[2]);
            }
        }
    }
}

TEST_CASE("relations window: the coats of arms move with the edition's sprite numbers") {
    assets::GadgetLayout layout;
    CHECK(app::coat_of_arms_gfx(layout) == kArms);
    layout.constants["GFXPIRAT"] = 548;  // five sprites more before it
    CHECK(app::coat_of_arms_gfx(layout) == kArms + 5);
}
