// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the windows of the selections share (selection_panels.cpp, ship_panel.cpp).
#pragma once

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "names.hpp"
#include "selection_panels.hpp"

#include "o1602/sim/game_data.hpp"
#include "o1602/sim/ships.hpp"
#include "o1602/ui/localization.hpp"
#include "o1602/ui/text_format.hpp"

namespace o1602::app {

namespace panel_detail {

inline constexpr std::uint8_t kFirstTradeWare = sim::ware::kFirstTrade;
inline constexpr std::uint8_t kLastTradeWare = sim::ware::kLastTrade;
/// An empty hold or stock slot shows the water texture (GFXWARE + 1 = GFXWARELEER + 5), as in the
/// History Edition; the ware "Leer" itself (GFXWARE + 0) is sand. The four pictures from GFXWARELEER
/// are frames (green, yellow, black, wide yellow): the yellow one marks the chosen ware and is no
/// picture of its own.
inline constexpr std::int32_t kEmptyHold = 5;

/// A spectator of a multiplayer game: no player of its own. It reads every window as the owner
/// sees it; the windows give it no orders (Hud drops them) and hide what only orders.
[[nodiscard]] inline bool spectating(const PanelContext& c) noexcept {
    return c.local == sim::kNoPlayer;
}

/// A help line (LEISTE section of Text.cod).
inline std::string help_line(const PanelContext& c, std::size_t line) {
    return c.text("LEISTE", line);
}

/// A click on the cannons in hold `hold` of an own ship: one of them mounted, with Shift as many as
/// the free places and the cannons on board allow (Open1602), all in one command.
inline sim::ShipCommand mount_cannons(const sim::Ship& ship, std::size_t hold, const PanelContext& c) {
    sim::ShipCommand o;
    o.player = c.local;
    o.ship = ship.id;
    o.op = sim::ShipCommand::Op::MountCannon;
    if (c.shift) {
        o.count = sim::ShipCommand::kAllCannons;  // from every hold, the clicked one is no limit
    } else {
        o.hold = static_cast<std::uint8_t>(hold);
    }
    return o;
}

/// A click on the mounted cannons (or the button that takes one off) of an own ship: one of them
/// into a hold, with Shift as many as the holds have room for (Open1602), all in one command.
inline sim::ShipCommand unmount_cannons(const sim::Ship& ship, const PanelContext& c) {
    sim::ShipCommand o;
    o.player = c.local;
    o.ship = ship.id;
    o.op = sim::ShipCommand::Op::UnmountCannon;
    if (c.shift) {
        o.count = sim::ShipCommand::kAllCannons;
    }
    return o;
}

/// A click on the soldier in hold `hold` of an own ship: it goes ashore, with Shift all soldiers
/// aboard do (Open1602), in one command.
inline sim::UnloadOrder land_soldiers(const sim::Ship& ship, std::size_t hold, const PanelContext& c) {
    sim::UnloadOrder o{c.local, ship.id};
    if (!c.shift) {
        o.hold = static_cast<std::uint8_t>(hold);
    }
    return o;
}

/// The help line of the mounted cannons of a ship ("2 Kanonen"); with cannons on an own ship it
/// tells that Shift+click takes them all off (Open1602).
inline std::string mounted_cannons_help(const sim::Ship& ship, const PanelContext& c) {
    if (ship.cannons == 0) {
        return c.text("GAME", 24);
    }
    std::string text = ui::format_text(c.text("GAME", 23), {std::int64_t{ship.cannons}});
    return ship.owner == c.local ? ui::tr("ship.cannons_mounted", {text}) : text;
}

/// The help line of the button that takes a mounted cannon off, with how Shift takes them all (Open1602).
inline std::string unmount_cannon_help(const sim::Ship& ship, const PanelContext& c) {
    std::string text = help_line(c, 119);
    return ship.owner == c.local && ship.cannons > 0 ? ui::tr("ship.cannons_unmount", {text}) : text;
}

/// Open1602: the "2" on the picture of a hold that carries two units (sim::units_in): its id is the
/// picture's plus this, beyond every id of the original's windows.
inline constexpr std::int32_t kHoldCount = 100000;

/// A ship's window with those numbers on the eight hold pictures from `icon` on. A layout without a
/// text to take the font from stays as it is.
inline assets::GadgetLayout with_hold_counts(assets::GadgetLayout layout, std::int32_t icon) {
    const auto font = std::ranges::find_if(layout.gadgets, [](const assets::Gadget& g) { return g.text(); });
    if (font == layout.gadgets.end()) {
        return layout;
    }
    const std::int32_t block = font->block;
    for (std::int32_t k = 0; k < 8; ++k) {
        const assets::Gadget* hold = layout.find(icon + k);
        if (hold == nullptr) {
            continue;
        }
        constexpr std::array<std::int32_t, 2> kSize{20, 20};
        assets::Gadget count;
        count.id = icon + k + kHoldCount;
        count.kind = assets::GadgetKind::TextCentre;
        count.block = block;
        count.no_select = true;
        count.pos = {hold->pos[0] + hold->size[0] - kSize[0], hold->pos[1] + hold->size[1] - kSize[1]};
        count.size = kSize;
        count.offset = {static_cast<std::int16_t>(kSize[0] / 2), static_cast<std::int16_t>(kSize[1] - 2)};
        layout.gadgets.push_back(count);
    }
    return layout;
}

/// Shows it on hold `k`, for the units in `slot`; the bar's fill, their mean health or the goods' tons.
inline std::int32_t show_units(ui::Panel& p, std::int32_t icon, std::int32_t k, const sim::CargoSlot& slot, bool shown,
                               std::uint32_t capacity) {
    const std::uint32_t units = sim::units_in(slot);
    p.set_visible(icon + k + kHoldCount, shown && units > 1);
    p.set_text(icon + k + kHoldCount, std::to_string(units));
    const std::uint32_t amount = units > 1 ? (slot.amount + slot.second) / units : slot.amount;
    return static_cast<std::int32_t>(std::min(amount, capacity));
}

/// The help line of a hold of a ship: its goods ("10t Kanonen"), or empty. With `mounting` (a click
/// mounts them), cannons in an own ship with a free cannon place tell how (Open1602).
inline std::string hold_help(const sim::Ship& ship, std::size_t hold, const PanelContext& c, bool mounting) {
    const sim::CargoSlot& slot = ship.cargo[hold];
    if (slot.ware == 0 || slot.amount == 0) {
        return c.text("WARE", 0);
    }
    if (sim::is_soldier_ware(slot.ware)) {
        const assets::FigureType* soldier = c.figures.get(sim::hold_unit(slot));
        std::string unit =
            soldier != nullptr && soldier->kind >= 0 ? c.text("FIGKIND", static_cast<std::size_t>(soldier->kind)) : "";
        if (sim::units_in(slot) > 1) {
            unit = std::to_string(sim::units_in(slot)) + "x " + unit;
        }
        return ship.owner == c.local ? ui::tr("ship.soldier_hold", {unit}) : unit;
    }
    std::string goods = ui::format_text(c.text("GAME", 50),
                                        {std::int64_t{slot.amount >> 5U}, std::string_view(c.text("WARE", slot.ware))});
    const assets::FigureType* type = c.figures.get(ship.figure);
    const bool room = type != nullptr && ship.cannons < type->ship.max_cannons;
    if (slot.ware == sim::ware::kCannons && slot.amount >= sim::kStockUnitsPerTon && mounting && room &&
        ship.owner == c.local) {
        return ui::tr("ship.cannon_hold", {goods});
    }
    return goods;
}

/// The city of the tile of a selection, nothing if there is none.
inline const sim::City* city_at(const Selection& s, const PanelContext& c) {
    if (s.island >= c.world().islands().size()) {
        return nullptr;
    }
    const sim::IslandMap& map = c.world().islands()[s.island].map;
    return map.contains(s.x, s.y) ? c.world().city(s.island, map.top(s.x, s.y).city) : nullptr;
}

/// Whether a city is a native village.
inline bool natives_city(const sim::City& city, const PanelContext& c) {
    const sim::Player* p = c.world().player(city.owner);
    return p != nullptr && c.world().behaviour(*p) == sim::FactionBehaviour::Natives;
}

/// The name plate of a city in a window (every gadget of `panel` drawn with GFXOVERHEAD + 0, the
/// house): the hut (GFXOVERHEAD + 4) for a native village, the house for any other city, as in the
/// original.
void set_city_plate(ui::Panel& panel, const sim::City& city, const PanelContext& c);

/// LAGER: the stock of a city, also the ware picker of the Kontor lists and the route editor.
class StockList {
public:
    /// Minutes the goods trend is averaged over (the window "Warenbilanz" opens on the same).
    static constexpr std::uint32_t kTrendMinutes = 5;

    explicit StockList(assets::GadgetLayout layout);
    [[nodiscard]] ui::Panel& panel() noexcept { return m_panel; }
    /// Places of the grid (gadget Ids of LAGER.GAD + place): one per good of the original and one more.
    static constexpr std::int32_t kFirstPlace = kFirstTradeWare;
    static constexpr std::int32_t kLastPlace = kLastTradeWare + 1;

    enum class Mode : std::uint8_t {
        Stock,
        /// Under each good what came in more than went out per minute over the last kTrendMinutes
        /// (green), or the other way round (red); nothing while it is less than 0.05 t
        /// (DisplaySettings::goods_trend).
        Trend,
        Picker,     ///< after the goods the empty frame that chooses no ware
        RouteKeep,  ///< the minimum stocks for trade routes instead of what the Kontor buys and sells
    };
    /// Shows the goods from the row scrolled to, the packages' after the original's; the frame of
    /// `chosen` is marked.
    void refresh(const sim::City& city, const assets::Goods& goods, Mode mode, std::uint8_t chosen = 0);
    /// The trend of a good as shown: "+1.4", "-0.3"; empty if it is not shown.
    [[nodiscard]] static std::string trend_text(const sim::City& city, std::uint8_t ware);
    /// The ware of a frame, 0 for the empty frame, nothing for places without one and other gadgets.
    [[nodiscard]] std::optional<std::uint8_t> ware_of(std::int32_t id) const;
    /// Scrolls by rows, down positive; false if the list ends there.
    bool scroll(std::int32_t rows) noexcept;
    void scroll_to_top() noexcept { m_row = 0; }
    /// Takes an event of the scroll bar; false for any other.
    bool slid(const ui::PanelEvent& e);
    /// The controller's D-pad up or down at the grid's edge: a row further. Returns the frame the
    /// pointer goes to, nothing if it is not at the edge or the list ends there.
    std::optional<std::int32_t> pad_step(bool down);
    /// Its shoulder buttons: a screen of goods further, the frame as pad_step().
    std::optional<std::int32_t> pad_page(bool forward) { return pad_scroll(forward ? kRows : -kRows); }
    /// The frame of the first good shown, where the controller starts.
    [[nodiscard]] static std::int32_t first_frame() noexcept;

private:
    static constexpr std::int32_t kColumns = 4;
    static constexpr std::int32_t kRows = (kLastPlace - kFirstPlace + 1) / kColumns;

    /// The row at the top when scrolled to the end.
    [[nodiscard]] std::int32_t last_row() const noexcept;
    void show_scroll_bar();
    std::optional<std::int32_t> pad_scroll(std::int32_t rows);

    ui::Panel m_panel;
    std::vector<std::uint8_t> m_wares;  ///< the goods listed, 0 for the empty frame
    std::int32_t m_row = 0;             ///< the first row shown
    std::int32_t m_gfx_ware = 192;
    std::int32_t m_gfx_empty = 189;
    std::int32_t m_corner = 634;
};

/// HANDEL: what a foreign Kontor wants (up to its limit) and offers (above what it keeps), also
/// the ware picker of the route editor at a foreign city.
class TradeLists {
public:
    static constexpr std::int32_t kDemandFrame = 53051;  ///< + row, 11 rows
    static constexpr std::int32_t kOfferFrame = 53091;   ///< + row, 8 rows
    explicit TradeLists(assets::GadgetLayout layout);
    [[nodiscard]] ui::Panel& panel() noexcept { return m_panel; }
    void refresh(const sim::City& city, const PanelContext& c);
    /// The ware of a row as last refreshed: (ware, the city buys it), nothing if none.
    [[nodiscard]] std::optional<std::pair<std::uint8_t, bool>> ware_of(std::int32_t id) const;
    [[nodiscard]] std::optional<std::string> help(std::int32_t id, const sim::City& city, const PanelContext& c) const;
    /// What the city still buys or sells of a ware, 0 below 1 t.
    [[nodiscard]] static std::uint32_t amount(const sim::City& city, std::uint8_t w, bool buy);

private:
    void fill(const sim::City& city, const assets::Goods& goods, bool buy, std::int32_t icon, std::int32_t bar,
              std::int32_t frame, std::int32_t gadgets, std::int32_t places);
    ui::Panel m_panel;
    std::int32_t m_gfx_ware = 192;
    std::int32_t m_gfx_empty = 189;
    std::vector<std::uint8_t> m_buy;
    std::vector<std::uint8_t> m_sell;
};

}  // namespace panel_detail

/// The layouts of the ship's window and its pages.
struct ShipLayouts {
    assets::GadgetLayout ship;
    assets::GadgetLayout transfer;
    assets::GadgetLayout trade;
    assets::GadgetLayout route;
    assets::GadgetLayout lager;
    assets::GadgetLayout handel;
    assets::GadgetLayout pirat;
    assets::GadgetLayout piratord;
    /// MUSIK.GAD for its list arrows (the pages of the route editor); without it, four stops.
    std::optional<assets::GadgetLayout> musik;
    /// TRADER.GAD, the trade cart's window; without it a cart shows the ship's.
    std::optional<assets::GadgetLayout> trader;
};
/// The first coat of arms (red) in TOOLS, counted from GFXPIRAT: the editions number the sprites
/// differently, and TOOLS.INC has no constant for the arms themselves.
[[nodiscard]] std::int32_t coat_of_arms_gfx(const assets::GadgetLayout& layout);

/// Open1602: where a window's heading shows the owner of someone else's unit or ship. `name` is
/// the name's text gadget on the plate; `arms_x` the left edge of the coat of arms (32 x 40, with
/// its shadow, as the route's stops show a city's), from the plate's top 4 above the name; `cover`
/// a gadget of the plate the arms take the place of (0: none), hidden while they show.
struct OwnerHeading {
    std::int32_t name = 0;
    std::int32_t arms_x = 0;
    std::int32_t cover = 0;
    /// Where the name beside the arms ends at the latest (0: at the plate's end), before an
    /// ornament the plate keeps.
    std::int32_t text_end = 0;
};
/// The layout with the gadgets of the owner's heading added: a second name line, centred beside
/// the arms, the arms' shadow and the arms (Ids name + 900, + 901, + 902).
[[nodiscard]] assets::GadgetLayout with_owner_heading(assets::GadgetLayout layout, const OwnerHeading& h);
/// The heading: `name` alone for one's own unit, ship or cart; for someone else's (for a
/// spectator, everyone's) the owner's coat of arms beside it, as the colour of the figure alone is hard
/// to tell apart, with the owner's name as its help line.
void show_owner(ui::Panel& panel, const OwnerHeading& h, std::string name, sim::PlayerId owner, const PanelContext& c);
/// The help line of the owner's heading: the owner's name over the arms and the name beside them.
[[nodiscard]] std::optional<std::string> owner_help(std::int32_t id, const OwnerHeading& h, sim::PlayerId owner,
                                                    const PanelContext& c);

/// The ship's window with its pages (ship_panel.cpp).
/// SHIPLIST (`ships`) or STADTLST: the lists of the player status (list_panels.cpp).
std::unique_ptr<SelectionPanel> make_list_panel(assets::GadgetLayout layout, bool ships);
/// VERTRAG with its tribute page TRIBUT (diplomacy_panel.cpp).
std::unique_ptr<SelectionPanel> make_diplomacy_panel(assets::GadgetLayout vertrag, assets::GadgetLayout tribut);
std::unique_ptr<SelectionPanel> make_ship_panel(ShipLayouts layouts);

/// The windows of the military mode (unit_panels.cpp): SKSHIP, SKSOLDAT, MKSHIP, MKSOLDAT.
std::unique_ptr<SelectionPanel> make_ship_unit_panel(assets::GadgetLayout layout);
std::unique_ptr<SelectionPanel> make_soldier_unit_panel(assets::GadgetLayout layout);
std::unique_ptr<SelectionPanel> make_group_panel(assets::GadgetLayout layout, bool ships);

}  // namespace o1602::app
