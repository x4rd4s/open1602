// SPDX-License-Identifier: GPL-3.0-or-later
// EditorPanel: the pages of the selected city, ship or unit.
#include <algorithm>
#include <cctype>
#include <cmath>

#include "editor_panel.hpp"
#include "editor_panel_parts.hpp"

#include "o1602/assets/game_data.hpp"
#include "o1602/sim/ships.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/sim/world.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

constexpr std::size_t kGoodRows = 20;  ///< rows of the page "Stock" at most

constexpr std::size_t kHoldRows = 20;  ///< holds the page "Cargo" shows at most

constexpr std::size_t kRouteEntries = 8;  ///< entries of a stop the page shows at most

constexpr std::size_t kHoldChoices = 300;
constexpr std::uint32_t kPriceStep = 128 / 10;  ///< 10 % of the price, in 1/128

/// What a hold of the ship can take: the trade goods, then the land units.
std::vector<EditorGood> hold_goods(const EditorShip& ship) {
    std::vector<EditorGood> goods = ship.wares;
    goods.insert(goods.end(), ship.units.begin(), ship.units.end());
    return goods;
}

/// The request that gives hold `index` the ware `ware` (0: empties it). A ware takes over the tons
/// of the one before; an empty hold or one with a land unit is filled.
EditorRequest load_hold(const EditorShip& ship, std::size_t index, std::uint8_t ware) {
    const EditorGood& now = ship.holds[index];
    EditorRequest r{EditorRequest::Kind::ShipCargo};
    r.index = index;
    r.ware = ware;
    r.amount = ware == 0 ? 0 : now.amount > 0 && !assets::is_soldier_ware(now.ware) ? now.amount : ship.room;
    return r;
}

/// What a ware's row on the page "Trade" says of it: sold or bought, at which price.
std::string trade_state(const EditorTrade& t, bool natives) {
    switch (t.mode) {
        case EditorTradeMode::Sell:
            return natives ? ui::tr("editor.trade.sells") : ui::tr("editor.trade.sells_for", {count(t.price)});
        case EditorTradeMode::Buy:
            return natives ? ui::tr("editor.trade.buys") : ui::tr("editor.trade.buys_for", {count(t.price)});
        case EditorTradeMode::None:
            break;
    }
    return "-";
}

}  // namespace

void EditorPanel::layout_selection(const EditorModel& model) {
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.selection.title"), Align::Left, Tone::Heading);
    y += 30;
    if (model.selection.empty()) {
        f.paragraph(Rect{m_x, y, m_w, 5 * 20}, ui::tr("editor.selection.none"), Tone::Dim, 20);
        y += 5 * 20 + 4;
    } else {
        f.paragraph(Rect{m_x, y, m_w, 2 * kLine}, model.selection, Tone::Normal, kLine);
        y += 2 * kLine + 4;
        // Room for the buttons below: back, and the rows of what is selected.
        const std::int32_t rows = model.ship                   ? (model.ship->for_sale ? 6 : 5)
                                  : model.placeholder          ? 5
                                  : model.island || model.city ? 4
                                  : model.unit                 ? 2
                                                               : 1;
        const std::int32_t bottom = m_top + m_height - rows * (kButtonH + kGap) - kGap;
        for (const EditorProperty& p : model.properties) {
            if (y + kLine > bottom) {
                break;
            }
            f.entry(Rect{m_x, y, m_w, kLine}, p.label, p.value, Tone::Dim);
            y += kLine;
        }
        y += kGap;
        if (model.island) {
            layout_island_actions(model, y);
        } else if (model.placeholder) {
            layout_placeholder_actions(model, y);
        } else if (model.city) {
            const std::int32_t half = (m_w - kGap) / 2;
            f.button(kCityNamePage, Rect{m_x, y, half, kButtonH}, ui::tr("editor.city.rename"));
            f.button(kCityGoodsPage, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.city.stock"),
                     model.city->room > 0);
            y += kButtonH + kGap;
            f.button(kCityTradePage, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.trade"), model.city->room > 0);
            y += kButtonH + kGap;
            f.cycle_button(kCityOwner, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.city.owner", {model.city->owner}));
            y += kButtonH + kGap;
        } else if (model.ship) {
            layout_ship_actions(model, y);
        } else if (model.unit) {
            const std::int32_t half = (m_w - kGap) / 2;
            f.button(kUnitPatrol, Rect{m_x, y, half, kButtonH}, ui::tr("editor.unit.patrol"), true,
                     model.unit->picking);
            f.button(kUnitPatrolOff, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.unit.patrol_off"),
                     model.unit->patrol);
            y += kButtonH + kGap;
        }
    }
    f.button(kBack, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.back"));
}

void EditorPanel::layout_ship_actions(const EditorModel& model, std::int32_t& y) {
    ui::Form& f = m_form;
    const EditorShip& ship = *model.ship;
    const std::int32_t half = (m_w - kGap) / 2;
    if (model.placing) {
        layout_placing("editor.ship.placing", y);
        return;
    }
    f.button(kShipCargoPage, Rect{m_x, y, half, kButtonH}, ui::tr("editor.ship.cargo"),
             !ship.holds.empty() && !ship.wares.empty());
    f.button(kShipRoutePage, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.ship.route"),
             ship.route_targets.size() > 1);
    y += kButtonH + kGap;
    f.button(kShipNamePage, Rect{m_x, y, half, kButtonH}, ui::tr("editor.ship.rename"));
    f.check(kShipSale, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.ship.sale"), ship.for_sale,
            ship.can_sell);
    y += kButtonH + kGap;
    f.button(kMove, Rect{m_x, y, half, kButtonH}, ui::tr("editor.islands.move"), !ship.cart);
    f.button(kCopy, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.islands.copy"), !ship.cart);
    y += kButtonH + kGap;
    f.cycle_button(kShipOwner, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.city.owner", {ship.owner}),
                   ship.can_change_owner);
    y += kButtonH + kGap;
    if (ship.for_sale) {
        // The price: in steps of 10 % of the type's, the right button back to it.
        constexpr std::int32_t kStep = 28;
        f.label(Rect{m_x, y, m_w - 2 * kStep - 4, kButtonH},
                ui::tr("editor.ship.price",
                       {std::to_string((ship.sale_factor * 100U + 64U) / 128U), std::to_string(ship.sale_price)}));
        f.cycle_button(kShipPriceLess, Rect{m_x + m_w - 2 * kStep - 2, y, kStep, kButtonH}, "-", ship.sale_factor > 0);
        f.cycle_button(kShipPriceMore, Rect{m_x + m_w - kStep, y, kStep, kButtonH}, "+",
                       ship.sale_factor < sim::ShipCommand::kMaxSaleFactor);
        y += kButtonH + kGap;
    }
}

void EditorPanel::layout_city_name(const EditorModel& model) {
    if (!model.city) {
        m_page = Page::Selection;  // the city is gone (undone)
        layout_selection(model);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.city.rename_title"), Align::Left, Tone::Heading);
    y += 34;
    f.label(Rect{m_x, y, m_w, kLine}, ui::tr("editor.city.name"));
    y += kLine;
    f.field(kField, Rect{m_x, y, m_w, 32}, m_text);
    y += 38;
    const bool valid = sim::valid_name(m_text, sim::CityOrder::kMaxNameLength);
    const std::int32_t half = (m_w - kGap) / 2;
    f.button(kStore, Rect{m_x, y, half, kButtonH}, ui::tr("editor.city.rename_ok"), valid);
    f.button(kCitySelection, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.cancel"));
}

void EditorPanel::layout_ship_name(const EditorModel& model) {
    if (!model.ship) {
        m_page = Page::Selection;  // the ship is gone (undone)
        layout_selection(model);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.ship.rename_title"), Align::Left, Tone::Heading);
    y += 34;
    f.label(Rect{m_x, y, m_w, kLine}, ui::tr("editor.ship.name"));
    y += kLine;
    f.field(kField, Rect{m_x, y, m_w, 32}, m_text);
    y += 38;
    const bool valid = sim::valid_name(m_text, sim::ShipCommand::kMaxNameLength);
    const std::int32_t half = (m_w - kGap) / 2;
    f.button(kStore, Rect{m_x, y, half, kButtonH}, ui::tr("editor.city.rename_ok"), valid);
    f.button(kCitySelection, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.cancel"));
}

void EditorPanel::layout_ship_cargo(const EditorModel& model) {
    if (!model.ship || model.ship->holds.empty()) {
        m_page = Page::Selection;  // the ship is gone (undone) or has no holds
        layout_selection(model);
        return;
    }
    ui::Form& f = m_form;
    const EditorShip& ship = *model.ship;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.ship.cargo_title", {ship.name}), Align::Left, Tone::Heading);
    y += 28;
    f.paragraph(Rect{m_x, y, m_w, 5 * 20}, ui::tr("editor.ship.room", {count(ship.room / 32)}), Tone::Dim, 20);
    y += 5 * 20 + 4;
    // Per hold: its ware (a click the next, a right click the one before), its tons, fewer, more.
    constexpr std::int32_t kHoldH = 30;
    constexpr std::int32_t kStep = 28;
    constexpr std::int32_t kAmount = 64;  // as on the page "Stock"
    // A ship that carries cannons has a row for them below the holds.
    const bool armed = ship.max_cannons != 0;
    const std::int32_t bottom = m_top + m_height - (kButtonH + kGap) - kGap - (armed ? kHoldH + 4 : 0);
    const std::int32_t ware_w = m_w - 2 * kStep - kAmount - 4;
    for (std::size_t i = 0; i < std::min(ship.holds.size(), kHoldRows) && y + kHoldH <= bottom; ++i) {
        const EditorGood& h = ship.holds[i];
        const auto id = static_cast<Id>(i);
        // A land unit fills its hold: no tons to change, but a second one where the hold takes it.
        const bool unit = assets::is_soldier_ware(h.ware);
        f.cycle_button(kFirstHoldWare + id, Rect{m_x, y, ware_w - 2, kHoldH - 4},
                       h.ware != 0 ? h.name : ui::tr("editor.ship.empty"));
        if (!unit) {
            f.label(Rect{m_x + ware_w, y, kAmount, kHoldH - 4}, ui::tr("editor.city.tons", {count(h.amount / 32)}),
                    Align::Right);
        } else if (ship.units_per_hold > 1 || h.units > 1) {
            f.label(Rect{m_x + ware_w, y, kAmount, kHoldH - 4}, ui::tr("editor.ship.units", {count(h.units)}),
                    Align::Right);
        }
        f.cycle_button(kFirstHoldLess + id, Rect{m_x + m_w - 2 * kStep - 2, y, kStep, kHoldH - 4}, "-",
                       unit ? h.units > 1 : h.ware != 0 && h.amount > 0);
        f.cycle_button(kFirstHoldMore + id, Rect{m_x + m_w - kStep, y, kStep, kHoldH - 4}, "+",
                       unit ? h.units < ship.units_per_hold : h.ware != 0 && h.amount < ship.room);
        y += kHoldH;
    }
    if (armed) {
        y += 4;
        f.label(Rect{m_x, y, ware_w + kAmount, kHoldH - 4},
                ui::tr("editor.ship.cannons", {count(ship.cannons), count(ship.max_cannons)}));
        f.cycle_button(kShipCannonsLess, Rect{m_x + m_w - 2 * kStep - 2, y, kStep, kHoldH - 4}, "-", ship.cannons > 0);
        f.cycle_button(kShipCannonsMore, Rect{m_x + m_w - kStep, y, kStep, kHoldH - 4}, "+",
                       ship.cannons < ship.max_cannons);
        y += kHoldH;
    }
    y += 4;
    f.button(kCitySelection, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.city.back"));
}

void EditorPanel::layout_ship_ware(const EditorModel& model) {
    if (!model.ship || m_hold >= model.ship->holds.size()) {
        m_page = Page::ShipCargo;  // the ship is gone (undone) or has fewer holds
        layout_ship_cargo(model);
        return;
    }
    ui::Form& f = m_form;
    const EditorShip& ship = *model.ship;
    const std::uint8_t now = ship.holds[m_hold].ware;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.ship.ware_title", {count(m_hold + 1)}), Align::Left, Tone::Heading);
    y += 34;
    f.button(kHoldEmpty, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.ship.empty"), true, now == 0);
    y += kButtonH + kGap;
    const std::vector<EditorGood> goods = hold_goods(ship);
    const std::int32_t name_h = kLine + 4;
    const std::int32_t room = m_top + m_height - kButtonH - 2 * kGap - name_h - y;
    // As large as the icons are, smaller only where a package brings so many goods that they need it.
    constexpr std::int32_t kSpace = 4;
    std::int32_t columns = 5;
    std::int32_t cell = 0;
    for (;; ++columns) {
        cell = (m_w - (columns - 1) * kSpace) / columns;
        const auto lines = (static_cast<std::int32_t>(goods.size()) + columns - 1) / columns;
        if (lines * (cell + kSpace) <= room || cell <= 20) {
            break;
        }
    }
    std::string name = ship.holds[m_hold].name;
    for (std::size_t i = 0; i < std::min(goods.size(), kHoldChoices); ++i) {
        const auto at = static_cast<std::int32_t>(i);
        const Rect r{m_x + at % columns * (cell + kSpace), y + at / columns * (cell + kSpace), cell, cell};
        const Id id = kFirstHoldChoice + static_cast<Id>(i);
        f.button(id, r, std::string(), true, goods[i].ware == now);
        // The one in the hold smaller, so that the button's selected colour frames it.
        const std::int32_t rim = goods[i].ware == now ? 7 : 3;
        f.icon(Rect{r.x + rim, r.y + rim, r.w - 2 * rim, r.h - 2 * rim}, goods[i].icon);
        if (f.hovered() == id) {
            name = goods[i].name;
        }
    }
    y += (static_cast<std::int32_t>(goods.size()) + columns - 1) / columns * (cell + kSpace);
    // The good under the mouse by name, else the one in the hold.
    f.label(Rect{m_x, y, m_w, kLine}, name, Align::Centre);
    y += name_h;
    f.button(kHoldBack, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.ship.ware_back"));
}

void EditorPanel::layout_ship_route(const EditorModel& model) {
    if (!model.ship || model.ship->stops.empty() || model.ship->route_targets.size() < 2) {
        m_page = Page::Selection;  // the ship is gone (undone) or has nowhere to go
        layout_selection(model);
        return;
    }
    ui::Form& f = m_form;
    const EditorShip& ship = *model.ship;
    m_route_stop = std::min(m_route_stop, ship.stops.size() - 1);
    const EditorRouteStop& stop = ship.stops[m_route_stop];
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.ship.route_title", {ship.name}), Align::Left, Tone::Heading);
    y += 28;
    f.paragraph(Rect{m_x, y, m_w, 3 * 20}, ui::tr(ship.cart ? "editor.ship.route_note_cart" : "editor.ship.route_note"),
                Tone::Dim, 20);
    y += 3 * 20 + 4;
    const bool any =
        std::any_of(ship.stops.begin(), ship.stops.end(), [](const EditorRouteStop& s) { return s.target != 0; });
    f.cycle_button(kRouteActive, Rect{m_x, y, m_w, kButtonH},
                   ui::tr(ship.route_active ? "editor.ship.route_on" : "editor.ship.route_off"), any);
    y += kButtonH + kGap;
    const auto target_name = [&](std::size_t t) {
        return t < ship.route_targets.size() ? ship.route_targets[t] : ship.route_targets.front();
    };
    f.cycle_button(kRouteStop, Rect{m_x, y, m_w, kButtonH},
                   ui::tr("editor.ship.route_stop", {count(m_route_stop + 1), count(ship.stops.size())}));
    y += kButtonH + kGap;
    f.label(Rect{m_x, y, m_w, 18}, ui::tr("editor.ship.route_city"));
    y += 18;
    f.cycle_button(kRouteTarget, Rect{m_x, y, m_w, kButtonH}, target_name(stop.target));
    y += kButtonH + kGap;
    // Per entry: its ware (a click the next, a right click the one before); below it whether the
    // stop loads or unloads it, and its tons.
    constexpr std::int32_t kRouteRowH = 28;
    constexpr std::int32_t kStep = 28;
    constexpr std::int32_t kAmount = 64;
    const std::int32_t bottom = m_top + m_height - (kButtonH + kGap) - kGap;
    for (std::size_t i = 0; i < std::min(stop.entries.size(), kRouteEntries) && y + 2 * kRouteRowH <= bottom; ++i) {
        const EditorRouteEntry& e = stop.entries[i];
        const auto id = static_cast<Id>(i);
        const bool set = stop.target != 0;
        f.cycle_button(kFirstRouteWare + id, Rect{m_x, y, m_w, kRouteRowH - 4},
                       e.ware != 0 ? e.name : ui::tr("editor.ship.route_no_ware"), set);
        y += kRouteRowH - 2;
        const std::int32_t mode_w = m_w - 2 * kStep - kAmount - 6;
        f.cycle_button(kFirstRouteMode + id, Rect{m_x + 12, y, mode_w - 12, kRouteRowH - 4},
                       ui::tr(e.unload ? "editor.ship.route_unload" : "editor.ship.route_load"), set && e.ware != 0);
        f.label(Rect{m_x + mode_w, y, kAmount, kRouteRowH - 4}, ui::tr("editor.city.tons", {count(e.amount / 32)}),
                Align::Right);
        f.cycle_button(kFirstRouteLess + id, Rect{m_x + m_w - 2 * kStep - 2, y, kStep, kRouteRowH - 4}, "-",
                       set && e.ware != 0 && e.amount > 0);
        f.cycle_button(kFirstRouteMore + id, Rect{m_x + m_w - kStep, y, kStep, kRouteRowH - 4}, "+",
                       set && e.ware != 0 && e.amount < ship.room);
        y += kRouteRowH + 2;
    }
    y += 4;
    f.button(kCitySelection, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.city.back"));
}

void EditorPanel::layout_city_goods(const EditorModel& model) {
    if (!model.city || model.city->room == 0) {
        m_page = Page::Selection;
        layout_selection(model);
        return;
    }
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.city.stock_title", {model.city->name}), Align::Left, Tone::Heading);
    y += 28;
    f.paragraph(Rect{m_x, y, m_w, 3 * 20}, ui::tr("editor.city.room", {count(model.city->room / 32)}), Tone::Dim, 20);
    y += 3 * 20 + 4;
    // As many rows as fit above the buttons below: back, and the pages.
    constexpr std::int32_t kGoodH = 26;
    const std::int32_t bottom = m_top + m_height - 2 * (kButtonH + kGap) - kGap;
    const std::size_t n = model.city->goods.size();
    const auto fit = static_cast<std::size_t>(std::max<std::int32_t>(1, (bottom - y) / kGoodH));
    m_page_rows = std::min({fit, kGoodRows, std::max<std::size_t>(n, 1)});
    // Pages of whole rows, the last with what is left, the buttons below at the same place.
    m_first = n == 0 ? 0 : std::min(m_first, (n - 1) / m_page_rows * m_page_rows);
    const std::int32_t top = y;
    constexpr std::int32_t kStep = 28;
    for (std::size_t row = 0; row < m_page_rows && m_first + row < n; ++row) {
        const EditorGood& g = model.city->goods[m_first + row];
        const auto id = static_cast<Id>(row);
        // "9999" tons and the padding on both sides in the widest of the panel's fonts (the smaller
        // screens', about 12 units a digit): with 40, amounts from 100 t on were cut.
        constexpr std::int32_t kAmount = 64;
        f.label(Rect{m_x, y, m_w - 2 * kStep - kAmount - 4, kGoodH - 2}, g.name);
        f.label(Rect{m_x + m_w - 2 * kStep - kAmount - 4, y, kAmount, kGoodH - 2},
                ui::tr("editor.city.tons", {count(g.amount / 32)}), Align::Right);
        // Cycle buttons: the right button takes a ton.
        f.cycle_button(kFirstGoodLess + id, Rect{m_x + m_w - 2 * kStep - 2, y, kStep, kGoodH - 2}, "-", g.amount > 0);
        f.cycle_button(kFirstGoodMore + id, Rect{m_x + m_w - kStep, y, kStep, kGoodH - 2}, "+",
                       g.amount < model.city->room);
        y += kGoodH;
    }
    y = top + static_cast<std::int32_t>(m_page_rows) * kGoodH + 4;
    const std::int32_t half = (m_w - kGap) / 2;
    f.button(kPrevious, Rect{m_x, y, half, kButtonH}, ui::tr("editor.previous"), m_first > 0);
    f.button(kNext, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.next"), m_first + m_page_rows < n);
    y += kButtonH + kGap;
    f.button(kCitySelection, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.city.back"));
}

void EditorPanel::layout_city_trade(const EditorModel& model) {
    if (!model.city || model.city->room == 0) {
        m_page = Page::Selection;
        layout_selection(model);
        return;
    }
    const EditorCity& city = *model.city;
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, ui::tr("editor.trade.title", {city.name}), Align::Left, Tone::Heading);
    y += 28;
    // Who trades how: a village for goodwill, the pirates choosing anew, a Kontor's slots.
    std::string note = city.natives   ? ui::tr("editor.trade.natives")
                       : city.pirates ? ui::tr("editor.trade.pirates")
                                      : ui::tr("editor.trade.hint");
    if (city.max_sells != 0 || city.max_buys != 0) {
        note += " " + ui::tr("editor.trade.slots",
                             {count(city.sells), count(city.max_sells), count(city.buys), count(city.max_buys)});
    }
    f.paragraph(Rect{m_x, y, m_w, 4 * 20}, note, Tone::Dim, 20);
    y += 4 * 20 + 4;
    // As many rows as fit above the buttons below: the pages, the start's trade, and back.
    const std::int32_t bottom = m_top + m_height - 3 * (kButtonH + kGap) - kGap;
    const std::size_t n = city.trade.size();
    const auto fit = static_cast<std::size_t>(std::max<std::int32_t>(1, (bottom - y) / kRowH));
    m_page_rows = std::min({fit, std::size_t{20}, std::max<std::size_t>(n, 1)});
    m_first = n == 0 ? 0 : std::min(m_first, (n - 1) / m_page_rows * m_page_rows);
    const std::int32_t top = y;
    for (std::size_t row = 0; row < m_page_rows && m_first + row < n; ++row) {
        const EditorTrade& t = city.trade[m_first + row];
        f.row(kFirstRow + static_cast<Id>(row), Rect{m_x, y, m_w, kRowH - 2}, false);
        f.entry(Rect{m_x + 4, y, m_w - 8, kRowH - 2}, t.name, trade_state(t, city.natives), Tone::Normal,
                t.mode == EditorTradeMode::None ? Tone::Dim : Tone::Normal);
        y += kRowH;
    }
    y = top + static_cast<std::int32_t>(m_page_rows) * kRowH + 4;
    const std::int32_t half = (m_w - kGap) / 2;
    f.button(kPrevious, Rect{m_x, y, half, kButtonH}, ui::tr("editor.previous"), m_first > 0);
    f.button(kNext, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.next"), m_first + m_page_rows < n);
    y += kButtonH + kGap;
    f.button(kTradeReset, Rect{m_x, y, m_w, kButtonH},
             ui::tr(city.natives ? "editor.trade.village" : "editor.trade.none"));
    y += kButtonH + kGap;
    f.button(kCitySelection, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.city.back"));
}

void EditorPanel::layout_city_ware(const EditorModel& model) {
    if (!model.city || model.city->room == 0 || m_ware >= model.city->trade.size()) {
        m_page = model.city && model.city->room > 0 ? Page::CityTrade : Page::Selection;
        if (m_page == Page::CityTrade) {
            layout_city_trade(model);
        } else {
            layout_selection(model);
        }
        return;
    }
    const EditorCity& city = *model.city;
    const EditorTrade& t = city.trade[m_ware];
    ui::Form& f = m_form;
    std::int32_t y = m_top + 6;
    f.label(Rect{m_x, y, m_w, 28}, t.name, Align::Left, Tone::Heading);
    y += 30;
    f.entry(Rect{m_x, y, m_w, kLine}, ui::tr("editor.trade.stock"), ui::tr("editor.trade.tons", {count(t.stock / 32)}),
            Tone::Dim);
    y += kLine + kGap;
    // Sell or buy, one at a time; the one chosen again stops the trade. A Kontor whose slots are
    // all taken offers no further ware.
    const bool sell = t.mode == EditorTradeMode::Sell;
    const bool buy = t.mode == EditorTradeMode::Buy;
    const bool sell_free = city.max_sells == 0 || city.sells < city.max_sells;
    const bool buy_free = city.max_buys == 0 || city.buys < city.max_buys;
    const std::int32_t half = (m_w - kGap) / 2;
    f.button(kTradeSell, Rect{m_x, y, half, kButtonH}, ui::tr("editor.trade.sell"), sell || sell_free, sell);
    f.button(kTradeBuy, Rect{m_x + half + kGap, y, half, kButtonH}, ui::tr("editor.trade.buy"), buy || buy_free, buy);
    y += kButtonH + kGap;
    std::string note;
    if (t.mode == EditorTradeMode::None) {
        note = ui::tr(!sell_free && !buy_free ? "editor.trade.full" : "editor.trade.off");
    } else if (city.natives) {
        note = ui::tr("editor.trade.goodwill");
    } else {
        note = ui::tr("editor.trade.range", {count(t.min_price), count(t.max_price)});
    }
    f.paragraph(Rect{m_x, y, m_w, 4 * 20}, note, Tone::Dim, 20);
    y += 4 * 20 + 4;
    // Rows with cycle buttons as the stock's: the left button 10, the right one 1.
    constexpr std::int32_t kStep = 28;
    constexpr std::int32_t kH = 26;
    const std::int32_t text_w = m_w - 2 * kStep - 6;
    if (t.mode != EditorTradeMode::None) {
        if (!city.natives) {
            f.entry(Rect{m_x, y, text_w, kH - 2}, ui::tr("editor.trade.price"),
                    ui::tr("editor.trade.gold", {count(t.price)}));
            f.cycle_button(kPriceLess, Rect{m_x + m_w - 2 * kStep - 2, y, kStep, kH - 2}, "-", t.price > t.min_price);
            f.cycle_button(kPriceMore, Rect{m_x + m_w - kStep, y, kStep, kH - 2}, "+", t.price < t.max_price);
            y += kH + 2;
        }
        f.entry(Rect{m_x, y, text_w, kH - 2}, ui::tr(sell ? "editor.trade.keep" : "editor.trade.limit"),
                ui::tr("editor.trade.tons", {count(t.amount / 32)}));
        f.cycle_button(kAmountLess, Rect{m_x + m_w - 2 * kStep - 2, y, kStep, kH - 2}, "-", t.amount > 0);
        f.cycle_button(kAmountMore, Rect{m_x + m_w - kStep, y, kStep, kH - 2}, "+", t.amount < city.room);
        y += kH + kGap;
    }
    if (!city.natives && !city.pirates) {  // neither has trade routes of its own
        f.entry(Rect{m_x, y, text_w, kH - 2}, ui::tr("editor.trade.route_keep"),
                ui::tr("editor.trade.tons", {count(t.route_keep / 32)}));
        f.cycle_button(kRouteKeepLess, Rect{m_x + m_w - 2 * kStep - 2, y, kStep, kH - 2}, "-", t.route_keep > 0);
        f.cycle_button(kRouteKeepMore, Rect{m_x + m_w - kStep, y, kStep, kH - 2}, "+", t.route_keep < city.room);
        y += kH + kGap;
    }
    f.button(kTradeBack, Rect{m_x, y, m_w, kButtonH}, ui::tr("editor.trade.back"));
}

std::optional<EditorRequest> EditorPanel::press_units(Id id, const EditorModel& model, bool forward, bool& known) {
    switch (id) {
        case kCityNamePage:
            if (model.city) {
                m_page = Page::CityName;
                m_text = model.city->name;
                m_form.set_focus(kField);
                m_form.select_all();
            }
            return std::nullopt;
        case kCityGoodsPage:
            m_page = Page::CityGoods;
            m_first = 0;
            return std::nullopt;
        case kCityTradePage:
            m_page = Page::CityTrade;
            m_first = 0;
            return std::nullopt;
        case kTradeBack:
            m_page = Page::CityTrade;
            return std::nullopt;
        case kTradeReset:
            return EditorRequest{EditorRequest::Kind::CityTradeReset};
        case kTradeSell:
        case kTradeBuy:
        case kPriceLess:
        case kPriceMore:
        case kAmountLess:
        case kAmountMore:
        case kRouteKeepLess:
        case kRouteKeepMore: {
            if (!model.city || m_ware >= model.city->trade.size()) {
                return std::nullopt;
            }
            const EditorTrade& t = model.city->trade[m_ware];
            EditorRequest r{EditorRequest::Kind::CityTrade, t.ware};
            r.trade.mode = t.mode;
            if (id == kTradeSell || id == kTradeBuy) {
                // The mode chosen again: no trade; another: its defaults.
                const EditorTradeMode mode = id == kTradeSell ? EditorTradeMode::Sell : EditorTradeMode::Buy;
                r.trade.mode = t.mode == mode ? EditorTradeMode::None : mode;
                return r;
            }
            // Down to whole steps, then by steps, as the stock goes.
            const auto down = [](std::uint32_t v, std::uint32_t step) {
                return v % step != 0 ? v / step * step : v - std::min(v, step);
            };
            if (id == kRouteKeepLess || id == kRouteKeepMore) {
                const std::uint32_t step = forward ? 10 * 32 : 32;
                r.kind = EditorRequest::Kind::CityRouteKeep;
                r.amount = id == kRouteKeepMore ? std::min(model.city->room, (t.route_keep / step + 1) * step)
                                                : down(t.route_keep, step);
                return r;
            }
            if (t.mode == EditorTradeMode::None) {
                return std::nullopt;
            }
            if (id == kPriceLess || id == kPriceMore) {
                const std::uint32_t step = forward ? 10 : 1;
                const std::uint32_t price = id == kPriceMore ? (t.price / step + 1) * step : down(t.price, step);
                r.trade.price = static_cast<std::uint16_t>(std::clamp<std::uint32_t>(price, t.min_price, t.max_price));
            } else {
                const std::uint32_t step = forward ? 10 * 32 : 32;
                r.trade.amount =
                    id == kAmountMore ? std::min(model.city->room, (t.amount / step + 1) * step) : down(t.amount, step);
            }
            return r;
        }
        case kShipOwner: {
            EditorRequest r{EditorRequest::Kind::ShipOwner};
            r.index = forward ? 1 : 0;
            return r;
        }
        case kHoldBack:
            m_page = Page::ShipCargo;
            return std::nullopt;
        case kHoldEmpty:
            m_page = Page::ShipCargo;
            return model.ship && m_hold < model.ship->holds.size() ? std::optional(load_hold(*model.ship, m_hold, 0))
                                                                   : std::nullopt;
        case kShipCargoPage:
            m_page = Page::ShipCargo;
            return std::nullopt;
        case kShipNamePage:
            if (model.ship) {
                m_page = Page::ShipName;
                m_text = model.ship->name;
                m_form.set_focus(kField);
                m_form.select_all();
            }
            return std::nullopt;
        case kShipSale: {
            if (!model.ship || !model.ship->can_sell) {
                return std::nullopt;
            }
            EditorRequest r{EditorRequest::Kind::ShipSale};
            r.index = model.ship->for_sale ? 0 : 1;
            r.amount = 128;
            return r;
        }
        case kShipPriceLess:
        case kShipPriceMore: {
            if (!model.ship || !model.ship->for_sale) {
                return std::nullopt;
            }
            const std::uint32_t factor = model.ship->sale_factor;
            EditorRequest r{EditorRequest::Kind::ShipSale};
            r.index = 1;
            r.amount = !forward ? 128U
                       : id == kShipPriceMore
                           ? std::min<std::uint32_t>(factor + kPriceStep, sim::ShipCommand::kMaxSaleFactor)
                           : factor - std::min(factor, kPriceStep);
            if (r.amount == factor) {
                return std::nullopt;
            }
            return r;
        }
        case kShipCannonsLess:
        case kShipCannonsMore: {
            if (!model.ship || model.ship->max_cannons == 0) {
                return std::nullopt;
            }
            // Left one, right all the way, as far as the ship takes them.
            const EditorShip& ship = *model.ship;
            const bool more = id == kShipCannonsMore;
            EditorRequest r{EditorRequest::Kind::ShipCannons};
            r.amount = more ? (forward ? std::min(ship.max_cannons, ship.cannons + 1) : ship.max_cannons)
                            : (forward ? ship.cannons - std::min(ship.cannons, 1U) : 0U);
            if (r.amount == ship.cannons) {
                return std::nullopt;
            }
            return r;
        }
        case kUnitPatrol:
            if (!model.unit) {
                return std::nullopt;
            }
            return EditorRequest{EditorRequest::Kind::UnitPatrol};
        case kUnitPatrolOff:
            if (!model.unit || !model.unit->patrol) {
                return std::nullopt;
            }
            return EditorRequest{EditorRequest::Kind::UnitPatrolOff};
        case kShipRoutePage:
            m_page = Page::ShipRoute;
            m_route_stop = 0;
            return std::nullopt;
        case kRouteStop:
            if (model.ship && !model.ship->stops.empty()) {
                m_route_stop = step(m_route_stop, model.ship->stops.size(), forward);
            }
            return std::nullopt;
        case kRouteActive:
        case kRouteTarget: {
            if (!model.ship || model.ship->stops.empty() || model.ship->route_targets.empty()) {
                return std::nullopt;
            }
            EditorRequest r{EditorRequest::Kind::ShipRoute};
            r.route.stop = std::min(m_route_stop, model.ship->stops.size() - 1);
            if (id == kRouteActive) {
                r.route.what = EditorRequest::Route::What::Active;
                r.route.on = !model.ship->route_active;
            } else {
                r.route.what = EditorRequest::Route::What::Target;
                r.route.target =
                    step(model.ship->stops[r.route.stop].target, model.ship->route_targets.size(), forward);
            }
            return r;
        }
        case kCitySelection:
            m_page = Page::Selection;
            m_form.set_focus(std::nullopt);
            return std::nullopt;
        case kCityOwner: {
            EditorRequest r{EditorRequest::Kind::CityOwner};
            r.index = forward ? 1 : 0;
            return r;
        }
        default:
            break;
    }
    if (id >= kFirstGoodLess && id < kFirstGoodMore + static_cast<Id>(kGoodRows) && model.city) {
        // Left 10 t, right 1 t; within the city's room.
        const bool more = id >= kFirstGoodMore;
        const std::size_t i = m_first + static_cast<std::size_t>(id - (more ? kFirstGoodMore : kFirstGoodLess));
        if (i >= model.city->goods.size()) {
            return std::nullopt;
        }
        const EditorGood& g = model.city->goods[i];
        const std::uint32_t step = forward ? 10 * 32 : 32;
        EditorRequest r{EditorRequest::Kind::CityGoods};
        r.index = g.ware;
        // Down to whole tons, then by steps.
        r.amount = more ? std::min(model.city->room, (g.amount / step + 1) * step)
                        : (g.amount % step != 0 ? g.amount / step * step : g.amount - std::min(g.amount, step));
        return r;
    }
    if (id >= kFirstRouteWare && id < kFirstRouteMore + static_cast<Id>(kRouteEntries) && model.ship &&
        !model.ship->stops.empty()) {
        const EditorShip& ship = *model.ship;
        const std::size_t s = std::min(m_route_stop, ship.stops.size() - 1);
        const auto part = (id - kFirstRouteWare) / 10;  // ware, mode, fewer, more
        const auto i = static_cast<std::size_t>((id - kFirstRouteWare) % 10);
        if (i >= ship.stops[s].entries.size() || i >= kRouteEntries) {
            return std::nullopt;
        }
        EditorRequest r{EditorRequest::Kind::ShipRoute};
        r.route.what = EditorRequest::Route::What::Entry;
        r.route.stop = s;
        r.route.entry = i;
        EditorRouteEntry& v = r.route.value;
        v = ship.stops[s].entries[i];
        if (part == 0) {
            // None, then the wares in their order and back to none; a new ware takes a full hold.
            const auto at = std::find_if(ship.wares.begin(), ship.wares.end(),
                                         [&](const EditorGood& g) { return g.ware == v.ware; });
            const std::size_t n = ship.wares.size() + 1;
            const std::size_t now = at == ship.wares.end() ? 0 : static_cast<std::size_t>(at - ship.wares.begin()) + 1;
            const std::size_t next = step(now, n, forward);
            v.ware = next == 0 ? 0 : ship.wares[next - 1].ware;
            v.amount = next == 0 ? 0 : (v.amount > 0 ? v.amount : ship.room);
            if (next == 0) {
                v.unload = false;
            }
        } else if (part == 1) {
            v.unload = !v.unload;
        } else {
            // Left 10 t, right 1 t, within a hold's room.
            const std::uint32_t unit = forward ? 10 * 32 : 32;
            v.amount = part == 3
                           ? std::min(ship.room, (v.amount / unit + 1) * unit)
                           : (v.amount % unit != 0 ? v.amount / unit * unit : v.amount - std::min(v.amount, unit));
        }
        return r;
    }
    if (id >= kFirstHoldWare && id < kFirstHoldMore + static_cast<Id>(kHoldRows) && model.ship) {
        const EditorShip& ship = *model.ship;
        const bool ware = id < kFirstHoldLess;
        const bool more = id >= kFirstHoldMore;
        const auto i = static_cast<std::size_t>(id - (ware ? kFirstHoldWare : more ? kFirstHoldMore : kFirstHoldLess));
        if (i >= ship.holds.size() || ship.wares.empty()) {
            return std::nullopt;
        }
        const EditorGood& h = ship.holds[i];
        EditorRequest r{EditorRequest::Kind::ShipCargo};
        r.index = i;
        r.ware = h.ware;
        r.amount = h.amount;
        if (ware) {
            if (forward) {
                m_hold = i;  // chosen from the icons
                m_page = Page::ShipWare;
                return std::nullopt;
            }
            // The one before: the land units and the wares backwards to empty, and round again.
            const std::vector<EditorGood> goods = hold_goods(ship);
            const auto at =
                std::find_if(goods.begin(), goods.end(), [&](const EditorGood& g) { return g.ware == h.ware; });
            const std::size_t n = goods.size() + 1;  // with "empty" at 0
            const std::size_t now = at == goods.end() ? 0 : static_cast<std::size_t>(at - goods.begin()) + 1;
            const std::size_t next = step(now, n, false);
            return load_hold(ship, i, next == 0 ? std::uint8_t{0} : goods[next - 1].ware);
        }
        if (assets::is_soldier_ware(h.ware)) {
            if (more ? h.units >= ship.units_per_hold : h.units <= 1) {
                return std::nullopt;
            }
            r.kind = EditorRequest::Kind::HoldUnits;
            r.amount = more ? h.units + 1 : h.units - 1;
            return r;
        }
        // Left 10 t, right 1 t; within the hold's room, as on the page "Stock".
        const std::uint32_t unit = forward ? 10 * 32 : 32;
        r.amount = more ? std::min(ship.room, (h.amount / unit + 1) * unit)
                        : (h.amount % unit != 0 ? h.amount / unit * unit : h.amount - std::min(h.amount, unit));
        return r;
    }
    if (id >= kFirstHoldChoice && id < kFirstHoldChoice + static_cast<Id>(kHoldChoices) && model.ship &&
        m_hold < model.ship->holds.size()) {
        const std::vector<EditorGood> goods = hold_goods(*model.ship);
        const auto i = static_cast<std::size_t>(id - kFirstHoldChoice);
        if (i >= goods.size()) {
            return std::nullopt;
        }
        m_page = Page::ShipCargo;  // where its tons are set
        return load_hold(*model.ship, m_hold, goods[i].ware);
    }
    if (id >= kFirstRow && id < kFirstRow + 20 && m_page == Page::CityTrade) {
        const std::size_t index = m_first + static_cast<std::size_t>(id - kFirstRow);
        if (model.city && index < model.city->trade.size()) {
            m_ware = index;
            m_page = Page::CityWare;
        }
        return std::nullopt;
    }
    known = false;
    return std::nullopt;
}

}  // namespace o1602::app
