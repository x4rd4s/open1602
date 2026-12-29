// SPDX-License-Identifier: GPL-3.0-or-later
//
// The windows of the military mode: one
// ship (SKSHIP), one land unit (SKSOLDAT), a group of ships (MKSHIP) or of land units (MKSOLDAT).
// They work on the selection (filters, formations) and give orders; scuttling and disbanding are
// asked about by the map view (ADR 0010).
#include <algorithm>
#include <array>
#include <string_view>

#include "panel_common.hpp"

#include "o1602/sim/ships.hpp"
#include "o1602/ui/package_icons.hpp"
#include "o1602/ui/text_format.hpp"

namespace o1602::app {

namespace {

using namespace panel_detail;

constexpr std::uint8_t kCannonWare = sim::ware::kCannons;

/// The headings with the owner of someone else's ship or unit: the arms over the plate's round
/// left end; on SKSHIP the name ends before the anchor and its rope at the right end.
constexpr OwnerHeading kShipHeading{51002, 6, 0, 192};
constexpr OwnerHeading kSoldierHeading{65002, 6, 0, 0};

/// Open1602: the button that lands all soldiers aboard the selected ships, with how many of their
/// places for soldiers are taken ("14/24"), in the windows of one ship and of a fleet.
struct TroopButton {
    std::int32_t icon;
    std::int32_t count;
    std::array<std::int32_t, 2> icon_pos;
    std::array<std::int32_t, 2> count_pos;
    std::array<std::int32_t, 2> count_size;
};
constexpr TroopButton kShipTroops{51101, 51102, {97, 490}, {146, 518}, {70, 20}};
constexpr TroopButton kFleetTroops{50041, 50042, {180, 676}, {168, 735}, {80, 20}};

/// SKSHIP.GAD or MKSHIP.GAD with that button, the picture of the swordsmen's button of MKSOLDAT.
/// Layouts without the picture's constant or a text to take the font from stay as they are.
assets::GadgetLayout with_troop_button(assets::GadgetLayout layout, const TroopButton& b) {
    const auto font = std::ranges::find_if(layout.gadgets, [](const assets::Gadget& g) { return g.text(); });
    const auto gfx = layout.constant("GFXKAMPF");
    if (!gfx || font == layout.gadgets.end()) {
        return layout;
    }
    constexpr std::int32_t kSwordsman = 14;  // after GFXKAMPF: the kind buttons of MKSOLDAT
    assets::Gadget icon;
    icon.id = b.icon;
    icon.kind = assets::GadgetKind::Graphic;
    icon.gfx = *gfx + kSwordsman;
    icon.press_offset = 5;
    icon.pos = b.icon_pos;
    icon.size = {56, 79};
    assets::Gadget count;
    count.id = b.count;
    count.kind = assets::GadgetKind::TextCentre;
    count.block = font->block;  // in white, as the count of the cannons
    count.no_select = true;
    count.pos = b.count_pos;
    count.size = b.count_size;
    count.offset = {static_cast<std::int16_t>(b.count_size[0] / 2), static_cast<std::int16_t>(b.count_size[1] - 2)};
    layout.gadgets.push_back(icon);
    layout.gadgets.push_back(count);
    return layout;
}

void refresh_troops(ui::Panel& panel, const TroopButton& b, bool own, const PanelContext& c) {
    const ui::UnitSelection::Berths berths = c.units->berths(c.world(), c.figures);
    panel.set_visible(b.icon, own && berths.all != 0);
    panel.set_visible(b.count, own && berths.all != 0);
    panel.set_faded(b.icon, berths.soldiers == 0);
    panel.set_text(b.count, std::to_string(berths.soldiers) + "/" + std::to_string(berths.all));
}

void land_troops(const PanelContext& c, std::vector<sim::Command>& out) {
    for (sim::Command& o : c.units->land_orders(c.world(), c.local)) {
        out.push_back(std::move(o));
    }
}

std::string troops_help(const PanelContext& c) {
    const ui::UnitSelection::Berths berths = c.units->berths(c.world(), c.figures);
    return ui::tr("units.land_soldiers", {std::to_string(berths.soldiers), std::to_string(berths.all)});
}

const sim::Ship* the_ship(const PanelContext& c) {
    if (c.units == nullptr || c.units->size() != 1 || c.units->kind() != ui::UnitRef::Kind::Ship) {
        return nullptr;
    }
    return c.world().ship(c.units->units().front().id);
}

const sim::Soldier* the_soldier(const PanelContext& c) {
    if (c.units == nullptr || c.units->size() != 1 || c.units->kind() != ui::UnitRef::Kind::Soldier) {
        return nullptr;
    }
    return c.world().soldier(c.units->units().front().id);
}

/// SKSHIP: cannons, health, stop, patrol, white flag, goods overboard, holds.
class ShipUnitPanel final : public SimplePanel {
public:
    explicit ShipUnitPanel(assets::GadgetLayout layout) : SimplePanel(with_hold_counts(std::move(layout), kHoldIcon)) {
        m_gfx_ware = m_panel.layout().constant("GFXWARE").value_or(192);
        m_gfx_empty = m_panel.layout().constant("GFXWARELEER").value_or(188) + kEmptyHold;
    }

    void refresh(const Selection&, const PanelContext& c) override {
        const sim::Ship* ship = the_ship(c);
        if (ship == nullptr) {
            return;
        }
        const bool own = ship->owner == c.local;
        // Open1602: the name can be typed here too, as in the ship window.
        show_owner(m_panel, kShipHeading,
                   own ? c.shown_name(NameTarget::of(*ship), ship_name(*ship)) : ship_name(*ship), ship->owner, c);
        c.show_mark(m_panel, kShipHeading.name, NameTarget::of(*ship));
        m_panel.set_no_select(kName, !can_rename(c.world(), c.local, NameTarget::of(*ship)));
        const bool moving = !ship->target.empty() || ship->motion.path_index < ship->motion.path.size();
        for (const std::int32_t id : {kPatrol, kWhiteFlag, kDump}) {
            m_panel.set_visible(id, own);
        }
        // A spectator reads every ship's health and cannons, as its holds in the ship window; the
        // cannon button shows the cannons' picture for it but takes no click.
        for (const std::int32_t id : {kCannonsDown, kCannons, kHealthFrame, kHealth, kHealthHover}) {
            m_panel.set_visible(id, own || spectating(c));
        }
        m_panel.set_no_select(kCannonsDown, !own);
        m_panel.set_visible(kStop, own && moving);
        // Without cannons the picture is drawn faded (every second pixel), as in the original.
        m_panel.set_faded(kCannonsDown, ship->cannons == 0);
        m_panel.set_text(kCannons, std::to_string(ship->cannons));
        const double health = ui::unit_health(c.world(), c.figures, c.units->units().front()).value_or(1.0);
        m_panel.set_slider(kHealth, 0, static_cast<std::int32_t>(health * 1000.0), 1000);
        m_panel.set_selected(kPatrol, ship->route.patrol() || m_picking);
        m_panel.set_selected(kWhiteFlag, ship->held);
        refresh_troops(m_panel, kShipTroops, own, c);
        const std::size_t n = sim::usable_holds(*ship, c.figures);
        for (std::size_t h = 0; h < 8; ++h) {
            const auto k = static_cast<std::int32_t>(h);
            const bool hold = own && h < n;
            m_panel.set_visible(kHoldIcon + k, hold);
            m_panel.set_visible(kHoldButton + k, hold);
            const bool filled = hold && ship->cargo[h].ware != 0 && ship->cargo[h].amount != 0;
            m_panel.set_visible(kHoldBar + k, filled);
            const std::int32_t fill = h < ship->cargo.size() ? show_units(m_panel, kHoldIcon, k, ship->cargo[h], filled,
                                                                          sim::hold_capacity(*ship))
                                                             : 0;
            if (hold) {
                m_panel.set_graphic(
                    kHoldIcon + k,
                    filled ? ui::ware_sprite(m_gfx_ware, c.world().goods(), ship->cargo[h].ware) : m_gfx_empty, 0);
            }
            if (filled) {
                m_panel.set_slider(kHoldBar + k, 1, fill, static_cast<std::int32_t>(sim::hold_capacity(*ship)));
            }
        }
    }

    void clicked(const ui::PanelEvent& e, const Selection&, const PanelContext& c,
                 std::vector<sim::Command>& out) override {
        const sim::Ship* ship = the_ship(c);
        if (ship == nullptr || ship->owner != c.local || e.kind != ui::PanelEvent::Kind::Clicked) {
            return;
        }
        const auto command = [&](sim::ShipCommand::Op op) {
            sim::ShipCommand o;
            o.player = c.local;
            o.ship = ship->id;
            o.op = op;
            return o;
        };
        switch (e.id) {
            case kName:
                c.start_rename(NameTarget::of(*ship), out);
                break;
            case kStop:
                out.emplace_back(sim::ShipOrder{c.local, ship->id, sim::Target{}});
                break;
            case kPatrol:
                if (ship->route.patrol()) {
                    out.emplace_back(sim::ShipOrder{c.local, ship->id, sim::Target{}});
                } else {
                    m_picking = !m_picking;  // the next click on the map is the far end
                }
                break;
            case kWhiteFlag: {
                sim::ShipCommand o = command(sim::ShipCommand::Op::WhiteFlag);
                o.on = !ship->held;
                out.emplace_back(o);
                break;
            }
            case kDump:
                out.emplace_back(command(sim::ShipCommand::Op::Dump));
                break;
            case kShipTroops.icon:
                land_troops(c, out);
                break;
            case kCannonsDown:
                if (ship->cannons > 0) {
                    out.emplace_back(unmount_cannons(*ship, c));
                }
                break;
            case kCannons:
                // Open1602: Shift+click on the mounted cannons takes them all off.
                if (c.shift && ship->cannons > 0) {
                    out.emplace_back(unmount_cannons(*ship, c));
                }
                break;
            default:
                if (e.id >= kHoldButton && e.id < kHoldButton + 8) {
                    const auto h = static_cast<std::size_t>(e.id - kHoldButton);
                    if (h >= ship->cargo.size()) {
                        break;
                    }
                    const sim::CargoSlot& slot = ship->cargo[h];
                    if (sim::is_soldier_ware(slot.ware) && slot.amount != 0) {
                        out.emplace_back(land_soldiers(*ship, h, c));
                    } else if (slot.ware == kCannonWare && slot.amount >= 32) {
                        out.emplace_back(mount_cannons(*ship, h, c));
                    }
                }
                break;
        }
    }

    [[nodiscard]] bool picking() const override { return m_picking; }
    void picked(std::uint32_t x, std::uint32_t y, const Selection&, const PanelContext& c,
                std::vector<sim::Command>& out) override {
        m_picking = false;
        if (const sim::Ship* ship = the_ship(c); ship != nullptr && ship->owner == c.local) {
            sim::ShipCommand o;
            o.player = c.local;
            o.ship = ship->id;
            o.op = sim::ShipCommand::Op::Patrol;
            o.x = static_cast<std::uint16_t>(x);
            o.y = static_cast<std::uint16_t>(y);
            out.emplace_back(o);
        }
    }
    bool back() override { return std::exchange(m_picking, false); }

    [[nodiscard]] std::optional<std::string> help(std::int32_t id, const Selection&,
                                                  const PanelContext& c) const override {
        const sim::Ship* ship = the_ship(c);
        if (ship == nullptr) {
            return std::nullopt;
        }
        if (auto owner = owner_help(id, kShipHeading, ship->owner, c)) {
            return owner;
        }
        switch (id) {
            case kCannonsDown:
                return unmount_cannon_help(*ship, c);
            case kCannons:
                return mounted_cannons_help(*ship, c);
            case kHealthHover:
                return help_line(c, 121);
            case kStop:
                return help_line(c, 127);
            case kPatrol:
                return help_line(c, ship->route.patrol() ? 113 : 112);
            case kWhiteFlag:
                return help_line(c, ship->held ? 114 : 115);
            case kDump:
                return help_line(c, 126);
            case kShipTroops.icon:
                return troops_help(c);
            default:
                break;
        }
        if (id >= kHoldButton && id < kHoldButton + 8) {
            const auto h = static_cast<std::size_t>(id - kHoldButton);
            if (h < ship->cargo.size()) {
                return hold_help(*ship, h, c, true);
            }
        }
        return std::nullopt;
    }

private:
    static constexpr std::int32_t kName = 51002;
    static constexpr std::int32_t kCannonsDown = 51011;
    static constexpr std::int32_t kCannons = 51012;
    static constexpr std::int32_t kHealthFrame = 51013;
    static constexpr std::int32_t kHealth = 51014;
    static constexpr std::int32_t kHealthHover = 51015;
    static constexpr std::int32_t kStop = 51021;
    static constexpr std::int32_t kPatrol = 51022;
    static constexpr std::int32_t kWhiteFlag = 51023;
    static constexpr std::int32_t kDump = 51024;
    static constexpr std::int32_t kHoldIcon = 51051;
    static constexpr std::int32_t kHoldBar = 51071;
    static constexpr std::int32_t kHoldButton = 51091;
    std::int32_t m_gfx_ware = 192;
    std::int32_t m_gfx_empty = 192;
    bool m_picking = false;
};

/// SKSOLDAT: the unit's kind, stop, patrol, disband with its price.
class SoldierUnitPanel final : public SimplePanel {
public:
    explicit SoldierUnitPanel(assets::GadgetLayout layout) : SimplePanel(std::move(layout)) {}

    void refresh(const Selection&, const PanelContext& c) override {
        const sim::Soldier* s = the_soldier(c);
        if (s == nullptr) {
            return;
        }
        const bool own = s->owner == c.local;
        const assets::FigureType* t = c.figures.get(s->figure);
        // The kind of unit (FIGKIND); the natives' warriors have none there (LEISTE 227).
        const std::int32_t kind = t != nullptr ? t->kind : 0;
        show_owner(m_panel, kSoldierHeading,
                   kind >= 1 && kind <= 4 ? c.text("FIGKIND", static_cast<std::size_t>(kind)) : help_line(c, 227),
                   s->owner, c);
        m_panel.set_visible(kStop, own && !s->target.empty());
        for (const std::int32_t id : {kPatrol, kDisband, kCost, kCoin}) {
            m_panel.set_visible(id, own);
        }
        m_panel.set_selected(kPatrol, s->patrol.active || m_picking);
        m_panel.set_text(kCost, std::to_string(c.figures.disband_cost(s->figure)));
    }

    void clicked(const ui::PanelEvent& e, const Selection&, const PanelContext& c,
                 std::vector<sim::Command>& out) override {
        const sim::Soldier* s = the_soldier(c);
        if (s == nullptr || s->owner != c.local || e.kind != ui::PanelEvent::Kind::Clicked) {
            return;
        }
        sim::SoldierCommand o;
        o.player = c.local;
        o.soldier = s->id;
        switch (e.id) {
            case kStop:
                o.op = sim::SoldierCommand::Op::Stop;
                out.emplace_back(o);
                break;
            case kPatrol:
                if (s->patrol.active) {
                    o.op = sim::SoldierCommand::Op::Stop;
                    out.emplace_back(o);
                } else {
                    m_picking = !m_picking;
                }
                break;
            case kDisband:
                o.op = sim::SoldierCommand::Op::Disband;
                out.emplace_back(o);
                break;
            default:
                break;
        }
    }

    [[nodiscard]] bool picking() const override { return m_picking; }
    void picked(std::uint32_t x, std::uint32_t y, const Selection&, const PanelContext& c,
                std::vector<sim::Command>& out) override {
        m_picking = false;
        const sim::Soldier* s = the_soldier(c);
        if (s == nullptr || s->owner != c.local) {
            return;
        }
        // Two waypoints, where it stands and the click, and back and forth.
        sim::SoldierCommand o;
        o.player = c.local;
        o.soldier = s->id;
        o.op = sim::SoldierCommand::Op::SetWaypoint;
        o.index = 0;
        o.point = sim::Target::spot(static_cast<std::uint32_t>(s->cell_x()), static_cast<std::uint32_t>(s->cell_y()));
        out.emplace_back(o);
        o.index = 1;
        o.point = sim::Target::tile_spot(x, y);
        out.emplace_back(o);
        o.op = sim::SoldierCommand::Op::Patrol;
        o.on = true;
        out.emplace_back(o);
    }
    bool back() override { return std::exchange(m_picking, false); }

    [[nodiscard]] std::optional<std::string> help(std::int32_t id, const Selection&,
                                                  const PanelContext& c) const override {
        const sim::Soldier* s = the_soldier(c);
        if (s == nullptr) {
            return std::nullopt;
        }
        if (auto owner = owner_help(id, kSoldierHeading, s->owner, c)) {
            return owner;
        }
        switch (id) {
            case kStop:
                return help_line(c, 135);
            case kPatrol:
                return help_line(c, s->patrol.active ? 134 : 133);
            case kDisband:
                return help_line(c, 239);
            default:
                return std::nullopt;
        }
    }

private:
    static constexpr std::int32_t kStop = 65021;
    static constexpr std::int32_t kPatrol = 65022;
    static constexpr std::int32_t kDisband = 65023;
    static constexpr std::int32_t kCost = 65024;
    static constexpr std::int32_t kCoin = 65025;
    bool m_picking = false;
};

/// MKSHIP and MKSOLDAT: formations, scatter, stop all; the fleet's white flag; the land units'
/// filters by kind and by wounds (Ctrl: remove instead of keep only).
class GroupPanel final : public SimplePanel {
public:
    GroupPanel(assets::GadgetLayout layout, bool ships) : SimplePanel(std::move(layout)), m_ships(ships) {
        m_base = ships ? 50000 : 52000;
    }

    void refresh(const Selection&, const PanelContext& c) override {
        if (c.units == nullptr) {
            return;
        }
        // Open1602: how many are selected, in the heading; for land units also on each kind's button.
        m_panel.set_text(m_base + kHeading, ui::tr(m_ships ? "units.group.ships" : "units.group.soldiers",
                                                   {std::to_string(c.units->size())}));
        // Somebody else's group (or a spectator's): no orders, so neither formations nor stop nor flag.
        const bool own = c.units->owner(c.world()) == c.local;
        for (std::int32_t k = 11; k <= 14; ++k) {
            m_panel.set_visible(m_base + k, own);
        }
        m_panel.set_visible(m_base + 21, own && c.units->any_moving(c.world()));
        if (m_ships) {
            m_panel.set_visible(50022, own);
            m_panel.set_selected(50022, c.units->any_white_flag(c.world()));
            refresh_troops(m_panel, kFleetTroops, own, c);
            return;
        }
        const std::uint32_t mask = c.units->kind_mask(c.world(), c.figures);
        for (std::int32_t k = 0; k < 4; ++k) {
            const bool shown = (mask & (1U << static_cast<std::uint32_t>(k + 1))) != 0;
            // A kind not in the group: its button faded and not clickable, as in the original.
            m_panel.set_faded(52031 + k, !shown);
            m_panel.set_no_select(52031 + k, !shown);
            m_panel.set_visible(kKindCount + k, shown);
            if (shown) {
                m_panel.set_text(kKindCount + k, std::to_string(c.units->kind_count(c.world(), c.figures, k + 1)));
            }
        }
    }

    /// MKSOLDAT.GAD with a number on the foot of each kind's button (kKindCount + k), in the font of
    /// the heading. Layouts without the buttons stay as they are.
    static assets::GadgetLayout with_kind_counts(assets::GadgetLayout layout) {
        const assets::Gadget* heading = layout.find(52000 + kHeading);
        if (heading == nullptr) {
            return layout;
        }
        const assets::Gadget font = *heading;
        for (std::int32_t k = 0; k < 4; ++k) {
            const assets::Gadget* button = layout.find(52031 + k);
            if (button == nullptr) {
                continue;
            }
            assets::Gadget g;
            g.id = kKindCount + k;
            g.kind = assets::GadgetKind::TextCentre;
            g.block = font.block;
            g.no_select = true;
            constexpr std::int32_t kLine = 20;
            g.pos = {button->pos[0], button->pos[1] + button->size[1] - kLine};
            g.size = {button->size[0], kLine};
            g.offset = {static_cast<std::int16_t>(button->size[0] / 2), static_cast<std::int16_t>(kLine - 2)};
            layout.gadgets.push_back(g);
        }
        return layout;
    }

    void clicked(const ui::PanelEvent& e, const Selection&, const PanelContext& c,
                 std::vector<sim::Command>& out) override {
        if (c.units == nullptr || e.kind != ui::PanelEvent::Kind::Clicked || c.units->owner(c.world()) != c.local) {
            return;
        }
        ui::UnitSelection& units = *c.units;
        const auto form_up = [&] {
            // Around where the group stands.
            if (const auto centre = units.centre(c.world())) {
                for (sim::Command& o : units.move_orders(c.world(), c.local, centre->first, centre->second, false)) {
                    out.push_back(std::move(o));
                }
            }
        };
        const std::int32_t id = e.id - m_base;
        if (id >= 11 && id <= 13) {
            units.formation(c.world(), c.figures, static_cast<std::size_t>(id - 11));
            form_up();
        } else if (id == 14) {
            units.scatter(c.world());
            form_up();
        } else if (id == 21) {
            for (sim::Command& o : units.stop_orders(c.world(), c.local)) {
                out.push_back(std::move(o));
            }
        } else if (m_ships && e.id == 50022) {
            const bool on = !units.any_white_flag(c.world());
            for (const ui::UnitRef& r : units.units()) {
                sim::ShipCommand o;
                o.player = c.local;
                o.ship = r.id;
                o.op = sim::ShipCommand::Op::WhiteFlag;
                o.on = on;
                out.emplace_back(o);
            }
        } else if (m_ships && e.id == kFleetTroops.icon) {
            land_troops(c, out);
        } else if (!m_ships && id >= 31 && id <= 34) {
            // Keep only this kind, with Ctrl remove it.
            units.filter_kinds(c.world(), c.figures, 1U << static_cast<std::uint32_t>(id - 30), !c.ctrl);
        } else if (!m_ships && id == 35) {
            units.filter_wounded(c.world(), c.figures, !c.ctrl);
        }
    }

    [[nodiscard]] std::optional<std::string> help(std::int32_t id, const Selection&,
                                                  const PanelContext& c) const override {
        const std::int32_t k = id - m_base;
        if (k >= 11 && k <= 14) {
            return help_line(c, static_cast<std::size_t>((m_ships ? 129 : 137) + k - 11));
        }
        if (k == 21) {
            return help_line(c, m_ships ? 128 : 136);
        }
        if (m_ships && id == 50022) {
            return help_line(c, c.units != nullptr && c.units->any_white_flag(c.world()) ? 114 : 115);
        }
        if (m_ships && id == kFleetTroops.icon) {
            return troops_help(c);
        }
        if (!m_ships && k >= 31 && k <= 35) {
            return help_line(c, static_cast<std::size_t>(141 + k - 31));
        }
        return std::nullopt;
    }

private:
    static constexpr std::int32_t kHeading = 2;        ///< m_base + 2: the heading's text
    static constexpr std::int32_t kKindCount = 52041;  ///< + k: the number of kind k + 1 (Open1602)
    bool m_ships = true;
    std::int32_t m_base = 50000;
};

}  // namespace

std::unique_ptr<SelectionPanel> make_ship_unit_panel(assets::GadgetLayout layout) {
    return std::make_unique<ShipUnitPanel>(
        with_troop_button(with_owner_heading(std::move(layout), kShipHeading), kShipTroops));
}
std::unique_ptr<SelectionPanel> make_soldier_unit_panel(assets::GadgetLayout layout) {
    return std::make_unique<SoldierUnitPanel>(with_owner_heading(std::move(layout), kSoldierHeading));
}
std::unique_ptr<SelectionPanel> make_group_panel(assets::GadgetLayout layout, bool ships) {
    return std::make_unique<GroupPanel>(
        ships ? with_troop_button(std::move(layout), kFleetTroops) : GroupPanel::with_kind_counts(std::move(layout)),
        ships);
}

}  // namespace o1602::app
