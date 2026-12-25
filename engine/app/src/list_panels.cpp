// SPDX-License-Identifier: GPL-3.0-or-later
//
// The ship list and the city list (SHIPLIST.GAD, STADTLST.GAD): opened from the player status or with L and
// Shift+L, 13 rows a page; a click on a name goes there (a ship is also selected). Open1602 (FB-6):
// the city list shows each city's inhabitants, the mouse wheel scrolls row by row, a click on the heading orders the
// list (ships by name, idle first or damaged first; cities by name, own first or largest first), the city list also
// shows the pirates' nests the player has discovered, and the list is gathered a few times a second rather than every
// frame.
#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "banner_graphic.hpp"
#include "panel_common.hpp"

#include "o1602/sim/mission.hpp"
#include "o1602/ui/localization.hpp"

namespace o1602::app {

namespace {

constexpr std::size_t kRows = 13;
constexpr std::int32_t kShipBase = 61000;
constexpr std::int32_t kCityBase = 63000;
constexpr std::uint64_t kCollectMs = 500;  ///< game time between two gatherings of an open list

// Gadgets of a row, + row, from the list's first Id.
constexpr std::int32_t kName = 31;
constexpr std::int32_t kCount = 71;  ///< Open1602: a city's inhabitants, right-aligned on the name's line

// The count's place in design units.
constexpr std::int32_t kCountInset = 5;  ///< from the right end of the name's gadget
constexpr std::int32_t kCountGap = 6;    ///< between a cut name and the count
constexpr std::int32_t kDigitWidth = 11;

/// The city list's layout with the inhabitants beside every name.
assets::GadgetLayout with_counts(assets::GadgetLayout layout, std::int32_t base) {
    for (std::int32_t row = 0; row < static_cast<std::int32_t>(kRows); ++row) {
        const assets::Gadget* name = layout.find(base + kName + row);
        if (name == nullptr) {
            continue;
        }
        assets::Gadget count = *name;
        count.id = base + kCount + row;
        count.kind = assets::GadgetKind::TextRight;
        count.no_select = true;  // a click on it is one on the name
        count.offset[0] = static_cast<std::int16_t>(name->size[0] - kCountInset);
        layout.gadgets.push_back(count);
    }
    return layout;
}

/// The orders of a list: the original's (the ship or city table), then Open1602's.
enum class Order : std::uint8_t { Table, Name, Idle, Damaged, Own, Largest };

/// The order after `order` for a click on the heading: ships by name, idle, damaged; cities by
/// name, own first, largest first; then back to the table's. A spectator orders the ships by
/// owner too ("own first" sorts by owner; a spectator owns nothing).
Order next_order(Order order, bool ships, bool spectating) noexcept {
    static constexpr std::array<Order, 4> kShips = {Order::Table, Order::Name, Order::Idle, Order::Damaged};
    static constexpr std::array<Order, 5> kWatchedShips = {Order::Table, Order::Name, Order::Own, Order::Idle,
                                                           Order::Damaged};
    static constexpr std::array<Order, 4> kCities = {Order::Table, Order::Name, Order::Own, Order::Largest};
    const std::span<const Order> cycle = !ships       ? std::span<const Order>(kCities)
                                         : spectating ? std::span<const Order>(kWatchedShips)
                                                      : std::span<const Order>(kShips);
    const auto at = std::find(cycle.begin(), cycle.end(), order);
    return at == cycle.end() || at + 1 == cycle.end() ? Order::Table : *(at + 1);
}

class ListPanel final : public SelectionPanel {
public:
    ListPanel(assets::GadgetLayout layout, bool ships)
        : m_panel(ships ? std::move(layout) : with_counts(std::move(layout), kCityBase), 1.0),
          m_ships(ships),
          m_base(ships ? kShipBase : kCityBase) {
        const assets::GadgetLayout& l = m_panel.layout();
        if (const auto g = l.index_of(m_base + kArms)) {
            m_arms = l.gadgets[*g].gfx;
        }
        if (const auto g = l.index_of(m_base + kIcon)) {
            m_icons = l.gadgets[*g].gfx;
        }
    }

    void set_scale(double scale) override { m_panel.set_scale(scale); }
    ui::Panel& panel() override { return m_panel; }

    void refresh(const Selection& /*selection*/, const PanelContext& c) override {
        const std::uint64_t now = c.world().time_ms();
        if (m_stale || now < m_collected_ms || now - m_collected_ms >= kCollectMs) {
            collect(c);
            m_collected_ms = now;
            m_stale = false;
        }
        // The page is kept within the list (it shrinks when ships sink or cities change hands).
        m_first = std::min(m_first, last_first());
        // The original leaves the heading empty; Open1602 names the list and counts its rows. An
        // order chosen takes the place of both: the banner holds about 185 px before the arms.
        const std::string heading = panel_detail::help_line(c, m_ships ? 214 : 215);
        const std::string count = std::to_string(m_rows.size());
        m_panel.set_text(
            m_base + kHeading,
            m_order == Order::Table
                ? heading + " (" + count + ")"
                : ui::tr("list.heading.ordered", {heading, count, order_name(m_order, panel_detail::spectating(c))}));
        const render::BannerArt arms = render::BannerArt::arms_at(m_arms);
        set_banner_graphic(m_panel, m_base + kArms, arms, c.banner(c.local));
        set_banner_graphic(m_panel, m_base + kArmsShadow, arms, c.banner(c.local));
        m_panel.set_visible(m_base + kPageDown, m_first + kRows < m_rows.size());
        m_panel.set_visible(m_base + kPageUp, m_first > 0);
        for (std::size_t k = 0; k < kRows; ++k) {
            const std::int32_t row = static_cast<std::int32_t>(k);
            const bool shown = m_first + k < m_rows.size();
            for (const std::int32_t id : {kBoard, kName, kIcon, kCount}) {
                m_panel.set_visible(m_base + id + row, shown);
            }
            if (!shown) {
                continue;
            }
            const Row& r = m_rows[m_first + k];
            m_panel.set_text(m_base + kName + row, r.name);
            if (!m_ships) {
                show_count(row, r.inhabitants);
            }
            if (r.owner) {
                // Cities, and a spectator's ships: the small coat of arms of the owner (icons 4..7).
                set_banner_graphic(m_panel, m_base + kIcon + row, render::BannerArt::arms_at(m_icons + kCityIcons),
                                   c.banner(*r.owner));
            } else {
                m_panel.set_graphic(m_base + kIcon + row, m_icons + r.icon, 0);
            }
        }
    }

    void clicked(const ui::PanelEvent& e, const Selection& /*selection*/, const PanelContext& c,
                 std::vector<sim::Command>& /*out*/) override {
        if (e.kind != ui::PanelEvent::Kind::Clicked) {
            return;
        }
        if (e.id == m_base + kPageDown && m_first + kRows < m_rows.size()) {
            m_first += kRows;
        } else if (e.id == m_base + kPageUp) {
            m_first -= std::min(m_first, kRows);
        } else if (e.id == m_base + kHeading) {
            m_order = next_order(m_order, m_ships, panel_detail::spectating(c));
            m_first = 0;
            m_stale = true;
        } else if (e.id >= m_base + kName && e.id < m_base + kName + static_cast<std::int32_t>(kRows)) {
            const std::size_t i = m_first + static_cast<std::size_t>(e.id - m_base - kName);
            if (i < m_rows.size()) {
                const Row& r = m_rows[i];
                Request q;
                q.kind = m_ships ? Request::Kind::SelectShip : Request::Kind::Centre;
                q.ship = r.ship;
                q.x = r.x;
                q.y = r.y;
                m_request = q;
            }
        }
    }

    [[nodiscard]] std::optional<std::string> help(std::int32_t id, const Selection& /*selection*/,
                                                  const PanelContext& c) const override {
        const std::int32_t k = id - m_base;
        if (k == kHeading) {
            if (panel_detail::spectating(c)) {
                return ui::tr(m_ships ? "list.order.help.ships_watched" : "list.order.help.cities_watched");
            }
            return ui::tr(m_ships ? "list.order.help.ships" : "list.order.help.cities");
        }
        if (k >= kName && k < kName + static_cast<std::int32_t>(kRows)) {
            return panel_detail::help_line(c, m_ships ? 221 : 223);
        }
        if (k >= kIcon && k < kIcon + static_cast<std::int32_t>(kRows)) {
            const std::size_t i = m_first + static_cast<std::size_t>(k - kIcon);
            if (!m_ships) {
                return panel_detail::help_line(c, 222);
            }
            if (i < m_rows.size()) {
                // 218 on a trade route, 219 under way, 220 at anchor.
                constexpr std::array<std::size_t, 3> kLines = {218, 220, 219};
                std::string line =
                    panel_detail::help_line(c, kLines[static_cast<std::size_t>(std::clamp(m_rows[i].icon, 0, 2))]);
                // A spectator's row shows the owner's arms: the owner's name above the state.
                const sim::Player* owner = m_rows[i].owner ? c.world().player(*m_rows[i].owner) : nullptr;
                return owner != nullptr ? player_name(*owner) + "\n" + line : line;
            }
        }
        return std::nullopt;
    }

    /// Every opening starts at the first page, with the list as it is now.
    void opened() override {
        m_first = 0;
        m_stale = true;
    }

    /// A row per notch, within the list (FB-6): down to where the last row is the page's last.
    bool wheel(std::int32_t notches) override {
        const auto first = static_cast<std::int64_t>(m_first) - notches;
        // The page buttons may have left the last page further down; the wheel does not jump back.
        const auto last = std::max(static_cast<std::int64_t>(m_rows.size() > kRows ? m_rows.size() - kRows : 0),
                                   static_cast<std::int64_t>(m_first));
        m_first = static_cast<std::size_t>(std::clamp<std::int64_t>(first, 0, last));
        return true;
    }

    [[nodiscard]] std::optional<Request> take_request() override { return std::exchange(m_request, std::nullopt); }

private:
    static constexpr std::int32_t kHeading = 2;
    static constexpr std::int32_t kArmsShadow = 3;
    static constexpr std::int32_t kArms = 4;
    static constexpr std::int32_t kPageDown = 5;  ///< the next 13
    static constexpr std::int32_t kPageUp = 6;
    static constexpr std::int32_t kBoard = 11;
    static constexpr std::int32_t kIcon = 51;
    static constexpr std::int32_t kCityIcons = 4;  ///< the cities' small coats of arms after the ships' icons

    /// The inhabitants of a row's city, the name cut to end before them; nothing for a pirates' nest.
    void show_count(std::int32_t row, std::optional<std::uint32_t> inhabitants) {
        const std::string count = inhabitants ? std::to_string(*inhabitants) : std::string();
        m_panel.set_text(m_base + kCount + row, count);
        if (const assets::Gadget* name = m_panel.layout().find(m_base + kName + row)) {
            const std::int32_t taken =
                count.empty() ? 0 : kCountInset + kCountGap + kDigitWidth * static_cast<std::int32_t>(count.size());
            m_panel.set_fit(m_base + kName + row, true, name->size[0] - taken);
        }
    }

    /// The first row of the last page as the page buttons reach it.
    [[nodiscard]] std::size_t last_first() const noexcept {
        return m_rows.empty() ? 0 : (m_rows.size() - 1) / kRows * kRows;
    }

    /// The name of an order; "own first" is "by owner" for a spectator, who owns nothing.
    [[nodiscard]] static std::string order_name(Order order, bool spectating) {
        switch (order) {
            case Order::Name:
                return ui::tr("list.order.name");
            case Order::Idle:
                return ui::tr("list.order.idle");
            case Order::Damaged:
                return ui::tr("list.order.damaged");
            case Order::Own:
                return ui::tr(spectating ? "list.order.owner" : "list.order.own");
            case Order::Largest:
                return ui::tr("list.order.largest");
            case Order::Table:
                break;
        }
        return {};
    }

    struct Row {
        std::string name;
        std::int32_t icon = 0;                     ///< ships: 0 trade route, 1 anchored, 2 under way
        double health = 1.0;                       ///< ships: 0..1
        std::optional<sim::PlayerId> owner;        ///< cities: whose coat of arms
        std::optional<std::uint32_t> inhabitants;  ///< cities but the pirates' nests, with the workers
        bool own = false;                          ///< cities: the local player's
        std::uint32_t ship = 0;
        double x = 0.0;  ///< world tile to go to
        double y = 0.0;
    };

    void collect(const PanelContext& c) {
        m_rows.clear();
        const sim::World& w = c.world();
        if (m_ships) {
            // All own ships that are not sinking, in the order of the ship table. A spectator (no
            // player of its own) gets every player's ships, each with its owner's coat of arms.
            const bool all = panel_detail::spectating(c);
            for (const sim::Ship& s : w.ships()) {
                if ((s.owner != c.local && !all) || s.sinking || (all && w.player(s.owner) == nullptr)) {
                    continue;
                }
                const sim::ShipMotion& m = s.motion;
                const bool moving = m.phase == sim::ShipMotion::Phase::Run || m.phase == sim::ShipMotion::Phase::Turn ||
                                    m.path_index < m.path.size();
                Row r;
                r.name = ship_name(s);
                r.icon = s.route.active && s.route.has_stops() ? 0 : (moving ? 2 : 1);
                r.ship = s.id;
                if (all) {
                    r.owner = s.owner;
                }
                r.x = s.x;
                r.y = s.y;
                const assets::FigureType* t = c.figures.get(s.figure);
                if (t != nullptr && t->ship.max_health != 0 && s.health != 0) {
                    r.health = std::min(1.0, static_cast<double>(s.health) / t->ship.max_health);
                }
                m_rows.push_back(std::move(r));
            }
            sort_rows();
            return;
        }
        // Cities of humans and computers: the player's own and those of trade partners. Open1602
        // adds the pirates' nests the player has discovered, while their Kontor stands (the
        // original lists no pirates). A spectator (no player of its own) sees every city.
        const bool watching = panel_detail::spectating(c);
        const std::vector<std::uint32_t> workers = sim::city_workers(w, c.buildings);
        for (std::size_t i = 0; i < w.cities().size(); ++i) {
            const sim::City& city = w.cities()[i];
            const sim::Player* owner = w.player(city.owner);
            if (owner == nullptr || city.island >= w.islands().size()) {
                continue;
            }
            const bool pirates = w.behaviour(*owner) == sim::FactionBehaviour::Pirates;
            if (pirates) {
                if ((!watching && !w.islands()[city.island].discovered_by(c.local)) ||
                    !sim::kontor_open(w, c.buildings, city)) {
                    continue;
                }
            } else if (owner->role != sim::PlayerRole::Human && owner->role != sim::PlayerRole::Computer) {
                continue;
            } else if (city.owner != c.local && !watching && !w.diplomacy().may_trade(c.local, city.owner)) {
                continue;
            }
            const sim::WorldIsland& island = w.islands()[city.island];
            Row r;
            r.name = city_name(city);
            r.owner = city.owner;
            r.own = city.owner == c.local;
            if (!pirates) {
                r.inhabitants = sim::city_einwohner(city, workers[i]);
            }
            r.x = island.x + (city.warehouse_x ? *city.warehouse_x : island.map.width() / 2.0);
            r.y = island.y + (city.warehouse_y ? *city.warehouse_y : island.map.height() / 2.0);
            m_rows.push_back(std::move(r));
        }
        sort_rows();
    }

    /// The chosen order; rows alike keep the table's.
    void sort_rows() {
        switch (m_order) {
            case Order::Table:
                break;
            case Order::Name:
                std::stable_sort(m_rows.begin(), m_rows.end(),
                                 [](const Row& a, const Row& b) { return a.name < b.name; });
                break;
            case Order::Idle:
                // Anchored first, then under way, then on a trade route.
                std::stable_sort(m_rows.begin(), m_rows.end(), [](const Row& a, const Row& b) {
                    constexpr std::array<std::int32_t, 3> kRank = {2, 0, 1};
                    return kRank[static_cast<std::size_t>(std::clamp(a.icon, 0, 2))] <
                           kRank[static_cast<std::size_t>(std::clamp(b.icon, 0, 2))];
                });
                break;
            case Order::Damaged:
                std::stable_sort(m_rows.begin(), m_rows.end(),
                                 [](const Row& a, const Row& b) { return a.health < b.health; });
                break;
            case Order::Own:
                // The player's own cities first, then the others by owner.
                std::stable_sort(m_rows.begin(), m_rows.end(), [](const Row& a, const Row& b) {
                    return std::make_pair(!a.own, a.owner.value_or(sim::kNoPlayer)) <
                           std::make_pair(!b.own, b.owner.value_or(sim::kNoPlayer));
                });
                break;
            case Order::Largest:
                std::stable_sort(m_rows.begin(), m_rows.end(),
                                 [](const Row& a, const Row& b) { return a.inhabitants > b.inhabitants; });
                break;
        }
    }

    ui::Panel m_panel;
    bool m_ships;
    std::int32_t m_base;
    std::int32_t m_arms = 548;
    std::int32_t m_icons = 622;
    std::size_t m_first = 0;
    std::vector<Row> m_rows;
    Order m_order = Order::Table;
    bool m_stale = true;               ///< gather the rows at the next refresh
    std::uint64_t m_collected_ms = 0;  ///< game time of the last gathering
    std::optional<Request> m_request;
};

}  // namespace

std::unique_ptr<SelectionPanel> make_list_panel(assets::GadgetLayout layout, bool ships) {
    return std::make_unique<ListPanel>(std::move(layout), ships);
}

}  // namespace o1602::app
