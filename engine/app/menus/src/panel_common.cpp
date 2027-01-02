// SPDX-License-Identifier: GPL-3.0-or-later
#include "panel_common.hpp"

#include <algorithm>
#include <string_view>

#include "banner_graphic.hpp"
#include "goods_window.hpp"

#include "o1602/sim/ships.hpp"
#include "o1602/ui/font.hpp"
#include "o1602/ui/package_icons.hpp"
#include "o1602/ui/text_format.hpp"

namespace o1602::app::panel_detail {

namespace {
// LAGER.GAD: + ware number
constexpr std::int32_t kLTitle = 44002;
constexpr std::int32_t kLIcon = 44019;
constexpr std::int32_t kLBar = 44049;
constexpr std::int32_t kLFrame = 44079;
constexpr std::int32_t kLMarker = 44109;
constexpr std::int32_t kLCorner = 44139;
constexpr std::int32_t kLDeadSlider = 44171;
// Open1602's own: the goods trend under each icon, in green and in red, on a dark ground.
constexpr std::int32_t kLTrendUp = 44301;
constexpr std::int32_t kLTrendDown = 44331;
constexpr std::int32_t kLTrendGround = 44361;
// Open1602's own: the scroll bar right of the goods, its ground and its thumb.
constexpr std::int32_t kLScroll = 44391;
constexpr std::int32_t kLTrack = 44392;
constexpr std::int32_t kLThumb = 44393;
constexpr std::int32_t kScrollWidth = 6;
constexpr std::int32_t kThumbColour = 215;  // the gold of the original's arrows
constexpr std::int32_t kWhite = 0;          // text colour

/// LAGER.GAD with small text at the foot of every good's icon, left of its bar, in green or in
/// red, on a half dark ground so that it reads over the picture, and with a scroll bar.
assets::GadgetLayout with_trend(assets::GadgetLayout layout) {
    for (std::int32_t w = StockList::kFirstPlace; w <= StockList::kLastPlace; ++w) {
        const assets::Gadget* found = layout.find(kLIcon + w);
        if (found == nullptr) {
            continue;
        }
        const assets::Gadget icon = *found;  // copied: the gadgets grow below
        assets::Gadget ground;
        ground.id = kLTrendGround + w;
        ground.kind = assets::GadgetKind::Fill;
        ground.no_select = true;
        ground.half = true;
        ground.colour = {0, 0};  // black
        ground.pos = {icon.pos[0] + 2, icon.pos[1] + icon.size[1] - 15};
        ground.size = {38, 13};
        layout.gadgets.push_back(ground);
        assets::Gadget g;
        g.kind = assets::GadgetKind::TextLeft;
        g.no_select = true;
        g.block = 1;  // ZEILITTLE
        g.pos = icon.pos;
        g.size = {40, icon.size[1]};
        g.offset = {4, static_cast<std::int16_t>(icon.size[1] - 3)};
        g.id = kLTrendUp + w;
        g.colour = {ui::kTextBrightGreen, ui::kTextBrightGreen};
        layout.gadgets.push_back(g);
        g.id = kLTrendDown + w;
        g.colour = {ui::kTextBrightRed, ui::kTextBrightRed};
        layout.gadgets.push_back(g);
    }
    const assets::Gadget* first = layout.find(kLIcon + StockList::kFirstPlace);
    const assets::Gadget* last = layout.find(kLIcon + StockList::kLastPlace);
    if (first != nullptr && last != nullptr) {
        assets::Gadget track;
        track.id = kLTrack;
        track.kind = assets::GadgetKind::Fill;
        track.no_select = true;
        track.half = true;
        track.pos = {last->pos[0] + last->size[0] + 6, first->pos[1]};
        track.size = {kScrollWidth, last->pos[1] + last->size[1] - first->pos[1]};
        assets::Gadget thumb = track;
        thumb.id = kLThumb;
        thumb.half = false;
        // Wider than it looks, to be hit with the mouse or a finger.
        assets::Gadget area;
        area.id = kLScroll;
        area.kind = assets::GadgetKind::Area;
        area.slider = true;
        area.slider_y = true;
        area.pos = {track.pos[0] - 2, track.pos[1]};
        area.size = {kScrollWidth + 6, track.size[1]};
        area.slider_size = {0, static_cast<std::int16_t>(track.size[1])};
        layout.gadgets.insert(layout.gadgets.end(), {track, thumb, area});
    }
    return layout;
}
}  // namespace

StockList::StockList(assets::GadgetLayout layout) : m_panel(with_trend(std::move(layout)), 1.0) {
    const assets::GadgetLayout& l = m_panel.layout();
    m_gfx_ware = l.constant("GFXWARE").value_or(192);
    m_gfx_empty = l.constant("GFXWARELEER").value_or(188) + kEmptyHold;
    if (const assets::Gadget* g = l.find(kLCorner + 2)) {
        m_corner = g->gfx;
    }
    m_panel.set_visible(kLDeadSlider, false);
}

std::string StockList::trend_text(const sim::City& city, std::uint8_t ware) {
    const sim::FlowTotals t = city.ledger.totals(ware, kTrendMinutes);
    const std::string text = GoodsWindow::rate_text(t.net(), t.minutes, true);
    return text == "0" || text == "-" ? std::string() : text;
}

void StockList::refresh(const sim::City& city, const assets::Goods& goods, Mode mode, std::uint8_t chosen) {
    m_panel.set_text(kLTitle, city_name(city));
    m_wares = goods.trade_wares();
    if (mode == Mode::Picker) {
        m_wares.push_back(0);  // the empty frame that closes the picker
    }
    scroll(0);  // the list may have become shorter
    const auto cap = static_cast<std::int32_t>(std::max<std::uint32_t>(city.capacity, 1));
    for (std::int32_t place = kFirstPlace; place <= kLastPlace; ++place) {
        const std::optional<std::uint8_t> good = ware_of(kLFrame + place);
        const std::uint8_t w = good.value_or(0);
        m_panel.set_visible(kLIcon + place, good.has_value());
        m_panel.set_visible(kLFrame + place, good.has_value());
        m_panel.set_selected(kLFrame + place, w != 0 && w == chosen);
        m_panel.set_visible(kLBar + place, w != 0);
        std::string note;  // at the icon's foot
        bool up = true;
        const sim::City::Trade* t = nullptr;
        if (w == 0) {
            m_panel.set_graphic(kLIcon + place, m_gfx_empty, 0);
        } else {
            m_panel.set_graphic(kLIcon + place, ui::ware_sprite(m_gfx_ware, goods, w), 0);
            m_panel.set_slider(kLBar + place, 1, static_cast<std::int32_t>(city.stock(w)), cap);
            t = mode == Mode::RouteKeep ? nullptr : city.trade_of(w);
        }
        const bool buy = t != nullptr && t->buy;
        const bool sell = t != nullptr && t->sell;
        m_panel.set_visible(kLMarker + place, buy || sell);
        m_panel.set_visible(kLCorner + place, buy || sell);
        if (buy || sell) {
            m_panel.set_slider(kLMarker + place, 1, static_cast<std::int32_t>(buy ? t->limit : t->keep), cap);
            // Price level 0 (cheapest) .. 4 (base price).
            const std::int32_t base = goods.price(w);
            const auto min = static_cast<std::int32_t>(static_cast<std::uint32_t>(base) * 300U >> 10U);
            const std::int32_t price = buy ? t->buy_price : t->sell_price;
            const std::int32_t level = std::clamp(((price - min) * 5 - 1) / std::max(1, base - min), 0, 4);
            m_panel.set_graphic(kLCorner + place, m_corner + (buy ? 0 : 5) + level, 0);
        }
        if (w != 0 && mode == Mode::Trend) {
            note = trend_text(city, w);
            up = note.starts_with('+');
        } else if (const std::uint32_t keep = city.route_keep_of(w); mode == Mode::RouteKeep && keep != 0) {
            note = std::to_string(keep / sim::kStockUnitsPerTon);
            m_panel.set_visible(kLMarker + place, true);
            m_panel.set_slider(kLMarker + place, 1, static_cast<std::int32_t>(keep), cap);
        }
        m_panel.set_visible(kLTrendGround + place, !note.empty());
        m_panel.set_visible(kLTrendUp + place, !note.empty() && up);
        m_panel.set_visible(kLTrendDown + place, !note.empty() && !up);
        m_panel.set_colour(kLTrendUp + place, mode == Mode::RouteKeep ? std::optional(kWhite) : std::nullopt);
        m_panel.set_text(up ? kLTrendUp + place : kLTrendDown + place, note);
    }
    show_scroll_bar();
}

std::int32_t StockList::last_row() const noexcept {
    return std::max(0, (static_cast<std::int32_t>(m_wares.size()) + kColumns - 1) / kColumns - kRows);
}

void StockList::show_scroll_bar() {
    const bool scrolls = last_row() > 0;
    for (const std::int32_t id : {kLScroll, kLTrack, kLThumb}) {
        m_panel.set_visible(id, scrolls);
    }
    const assets::Gadget* track = m_panel.layout().find(kLTrack);
    if (!scrolls || track == nullptr) {
        return;
    }
    const std::int32_t height = track->size[1];
    const std::int32_t thumb = height * kRows / (kRows + last_row());
    m_panel.set_position(kLThumb, track->pos[0], track->pos[1] + (height - thumb) * m_row / last_row());
    m_panel.set_size(kLThumb, track->size[0], thumb);
    m_panel.set_colour(kLThumb, kThumbColour);
}

bool StockList::scroll(std::int32_t rows) noexcept {
    const std::int32_t before = m_row;
    m_row = std::clamp(m_row + rows, 0, last_row());
    return m_row != before;
}

bool StockList::slid(const ui::PanelEvent& e) {
    if (e.id != kLScroll) {
        return false;
    }
    if (e.kind == ui::PanelEvent::Kind::Slid) {
        m_row = last_row() - m_panel.slider(kLScroll, 1, last_row());
    }
    return true;
}

std::optional<std::uint8_t> StockList::ware_of(std::int32_t id) const {
    const std::int32_t place = id - kLFrame;
    if (place < kFirstPlace || place > kLastPlace) {
        return std::nullopt;
    }
    const auto i = static_cast<std::size_t>(m_row * kColumns + place - kFirstPlace);
    return i < m_wares.size() ? std::optional(m_wares[i]) : std::nullopt;
}

std::optional<std::int32_t> StockList::pad_scroll(std::int32_t rows) {
    if (!scroll(rows)) {
        return std::nullopt;
    }
    // On at the same place, or on the last good where the list ends before it.
    std::int32_t id = std::clamp(m_panel.hovered().value_or(0), first_frame(), kLFrame + kLastPlace);
    while (id > first_frame() && !ware_of(id)) {
        --id;
    }
    return id;
}

std::optional<std::int32_t> StockList::pad_step(bool down) {
    const std::int32_t place = m_panel.hovered().value_or(0) - kLFrame;
    const std::int32_t edge = down ? kLastPlace - kColumns + 1 : kFirstPlace;
    return place >= edge && place < edge + kColumns ? pad_scroll(down ? 1 : -1) : std::nullopt;
}

std::int32_t StockList::first_frame() noexcept {
    return kLFrame + kFirstPlace;
}

void set_city_plate(ui::Panel& panel, const sim::City& city, const PanelContext& c) {
    constexpr std::int32_t kHut = 4;  // GFXOVERHEAD + 4
    const auto plate = panel.layout().constant("GFXOVERHEAD");
    if (!plate) {
        return;
    }
    const std::int32_t gfx = *plate + (natives_city(city, c) ? kHut : 0);
    const std::vector<assets::Gadget>& gadgets = panel.layout().gadgets;
    for (std::size_t i = 0; i < gadgets.size(); ++i) {
        const assets::Gadget& g = gadgets[i];
        // Only a plate with an Id of its own: one sharing it with an earlier gadget is not reached by Id.
        if (g.kind == assets::GadgetKind::Graphic && g.gfx == *plate && panel.layout().index_of(g.id) == i) {
            panel.set_graphic(g.id, gfx, g.press_offset);
        }
    }
}

TradeLists::TradeLists(assets::GadgetLayout layout) : m_panel(std::move(layout), 1.0) {
    m_gfx_ware = m_panel.layout().constant("GFXWARE").value_or(192);
    m_gfx_empty = m_panel.layout().constant("GFXWARELEER").value_or(188) + kEmptyHold;
}

void TradeLists::refresh(const sim::City& city, const PanelContext& c) {
    set_city_plate(m_panel, city, c);
    m_panel.set_text(53002, city_name(city));
    m_panel.set_text(53003, c.text("GAME", 36));
    m_panel.set_text(53004, c.text("GAME", 35));
    const assets::BuildingType* k = sim::kontor_of(c.world(), c.buildings, city);
    fill(city, c.world().goods(), true, 53011, 53031, kDemandFrame, 11, k != nullptr ? k->max_wares2 : 0);
    fill(city, c.world().goods(), false, 53071, 53081, kOfferFrame, 8, k != nullptr ? k->max_wares : 0);
}

std::optional<std::pair<std::uint8_t, bool>> TradeLists::ware_of(std::int32_t id) const {
    if (id >= kDemandFrame && id < kDemandFrame + 11) {
        const auto k = static_cast<std::size_t>(id - kDemandFrame);
        return k < m_buy.size() ? std::optional(std::make_pair(m_buy[k], true)) : std::nullopt;
    }
    if (id >= kOfferFrame && id < kOfferFrame + 8) {
        const auto k = static_cast<std::size_t>(id - kOfferFrame);
        return k < m_sell.size() ? std::optional(std::make_pair(m_sell[k], false)) : std::nullopt;
    }
    return std::nullopt;
}

std::optional<std::string> TradeLists::help(std::int32_t id, const sim::City& city, const PanelContext& c) const {
    const auto w = ware_of(id);
    if (!w) {
        return std::nullopt;
    }
    const auto [ware, buy] = *w;
    const sim::City::Trade* t = city.trade_of(ware);
    const std::int64_t price = t == nullptr ? 0 : (buy ? t->buy_price : t->sell_price);
    return ui::format_text(c.text("GAME", 58), {std::int64_t{amount(city, ware, buy) >> 5U},
                                                std::string_view(c.text("WARE", ware)), price});
}

std::uint32_t TradeLists::amount(const sim::City& city, std::uint8_t w, bool buy) {
    const sim::City::Trade* t = city.trade_of(w);
    if (t == nullptr) {
        return 0;
    }
    const std::int64_t stock = city.stock(w);
    const std::int64_t reserved = city.reserved_of(w);
    const std::int64_t n = buy ? std::int64_t{t->limit} - stock + reserved : stock - std::int64_t{t->keep} - reserved;
    return n < 32 ? 0 : static_cast<std::uint32_t>(n);
}

void TradeLists::fill(const sim::City& city, const assets::Goods& goods, bool buy, std::int32_t icon, std::int32_t bar,
                      std::int32_t frame, std::int32_t gadgets, std::int32_t places) {
    auto& list = buy ? m_buy : m_sell;
    list.clear();
    for (const std::uint8_t w : goods.trade_wares()) {
        const sim::City::Trade* t = city.trade_of(w);
        if (t != nullptr && (buy ? t->buy : t->sell)) {
            list.push_back(w);
        }
    }
    const auto cap = static_cast<std::int32_t>(std::max<std::uint32_t>(city.capacity, 1));
    for (std::int32_t k = 0; k < gadgets; ++k) {
        const bool ware = k < static_cast<std::int32_t>(list.size());
        const bool place = ware || k < places;
        m_panel.set_visible(icon + k, place);
        m_panel.set_visible(frame + k, place);
        m_panel.set_visible(bar + k, ware);
        if (ware) {
            const std::uint8_t w = list[static_cast<std::size_t>(k)];
            m_panel.set_graphic(icon + k, ui::ware_sprite(m_gfx_ware, goods, w), 0);
            m_panel.set_slider(bar + k, 1,
                               static_cast<std::int32_t>(std::min<std::uint32_t>(amount(city, w, buy), city.capacity)),
                               cap);
        } else if (place) {
            m_panel.set_graphic(icon + k, m_gfx_empty, 0);
        }
    }
}

}  // namespace o1602::app::panel_detail

namespace o1602::app {

namespace {
constexpr std::int32_t kOwnerName = 900;  ///< offsets from the name's Id
constexpr std::int32_t kOwnerShadow = 901;
constexpr std::int32_t kOwnerArms = 902;
constexpr std::int32_t kArmsWidth = 32;
constexpr std::int32_t kArmsHeight = 40;
}  // namespace

std::int32_t coat_of_arms_gfx(const assets::GadgetLayout& layout) {
    return layout.constant("GFXPIRAT").value_or(543) + 5;
}

assets::GadgetLayout with_owner_heading(assets::GadgetLayout layout, const OwnerHeading& h) {
    const assets::Gadget* found = layout.find(h.name);
    if (found == nullptr) {
        return layout;
    }
    const assets::Gadget name = *found;
    const std::int32_t gfx = coat_of_arms_gfx(layout);
    // The name line beside the arms: from after the plate's round left end to a gap before them
    // (or from after them to the plate's end, if they stand left of its middle).
    constexpr std::int32_t kKnob = 24;
    assets::Gadget line = name;
    line.id = h.name + kOwnerName;
    line.no_select = true;
    const std::int32_t middle = name.pos[0] + name.size[0] / 2;
    if (h.arms_x >= middle) {
        line.pos[0] = name.pos[0] + kKnob;
        line.size[0] = std::max(0, h.arms_x - 6 - line.pos[0]);
    } else {
        line.pos[0] = h.arms_x + kArmsWidth + 6;
        const std::int32_t end = h.text_end > 0 ? h.text_end : name.pos[0] + name.size[0];
        line.size[0] = std::max(0, end - line.pos[0]);
    }
    line.offset[0] = static_cast<std::int16_t>(line.size[0] / 2);
    layout.gadgets.push_back(line);
    assets::Gadget shadow;
    shadow.id = h.name + kOwnerShadow;
    shadow.kind = assets::GadgetKind::GraphicRaster;
    shadow.no_select = true;
    shadow.gfx = gfx;
    shadow.pos = {h.arms_x, name.pos[1] - 4};
    shadow.offset = {7, 7};
    shadow.size = {kArmsWidth, kArmsHeight};
    layout.gadgets.push_back(shadow);
    assets::Gadget arms = shadow;
    arms.id = h.name + kOwnerArms;
    arms.kind = assets::GadgetKind::Graphic;
    arms.offset = {0, 0};
    layout.gadgets.push_back(arms);
    return layout;
}

void show_owner(ui::Panel& panel, const OwnerHeading& h, std::string name, sim::PlayerId owner, const PanelContext& c) {
    // A spectator (no player of its own) sees every owner's arms: nothing is its own.
    const sim::Player* p = owner != c.local ? c.world().player(owner) : nullptr;
    const assets::Gadget* arms = panel.layout().find(h.name + kOwnerArms);
    const bool shown = p != nullptr && arms != nullptr;
    panel.set_visible(h.name, !shown);
    if (h.cover != 0) {
        panel.set_visible(h.cover, !shown);
    }
    for (const std::int32_t id : {h.name + kOwnerName, h.name + kOwnerShadow, h.name + kOwnerArms}) {
        panel.set_visible(id, shown);
    }
    if (!shown) {
        panel.set_text(h.name, std::move(name));
        return;
    }
    // The name alone, cut to fit beside the arms; the owner's name is their help line.
    const assets::Gadget* line = panel.layout().find(h.name + kOwnerName);
    panel.set_text(h.name + kOwnerName, std::move(name));
    if (line != nullptr) {
        panel.set_fit(h.name + kOwnerName, true, line->offset[0] + line->size[0]);
    }
    panel.set_hover_only(h.name + kOwnerArms, true);
    const render::BannerArt art = render::BannerArt::arms_at(arms->gfx);
    set_banner_graphic(panel, h.name + kOwnerShadow, art, c.banner(owner));
    set_banner_graphic(panel, h.name + kOwnerArms, art, c.banner(owner));
}

std::optional<std::string> owner_help(std::int32_t id, const OwnerHeading& h, sim::PlayerId owner,
                                      const PanelContext& c) {
    if (id != h.name + kOwnerArms && id != h.name + kOwnerName) {
        return std::nullopt;
    }
    const sim::Player* p = owner != c.local ? c.world().player(owner) : nullptr;
    return p != nullptr ? std::optional<std::string>(player_name(*p)) : std::nullopt;
}

}  // namespace o1602::app
