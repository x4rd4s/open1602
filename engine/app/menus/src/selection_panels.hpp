// SPDX-License-Identifier: GPL-3.0-or-later
//
// The windows of what the player clicked on the map: production
// buildings, public buildings, houses, the own Kontor, shipyards and castles, ships. Each window
// reads the game every frame and turns clicks into commands; it changes nothing itself.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "name_edit.hpp"
#include "number_window.hpp"
#include "selection.hpp"
#include "tutorial.hpp"

#include "o1602/assets/building_table.hpp"
#include "o1602/assets/figure_table.hpp"
#include "o1602/assets/game_directory.hpp"
#include "o1602/assets/own_figures.hpp"
#include "o1602/assets/text_table.hpp"
#include "o1602/render/banner.hpp"
#include "o1602/sim/simulation.hpp"
#include "o1602/ui/panel.hpp"
#include "o1602/ui/unit_selection.hpp"

namespace o1602::render {
class CombatEffects;
}  // namespace o1602::render

namespace o1602::app {

/// What the windows read.
struct PanelContext {
    const sim::Simulation& simulation;
    const assets::BuildingTable& buildings;
    const assets::FigureTable& figures;
    const assets::TextTable* texts;
    sim::PlayerId local = sim::kNoPlayer;
    /// The selected ships and land units (the military mode's windows change it: filters,
    /// formations).
    ui::UnitSelection* units = nullptr;
    /// How players are shown (coats of arms in their colour); without it the white ones.
    const render::BannerTable* banners = nullptr;
    /// The name being typed (a click on the name of an own ship or city starts it); without it the
    /// windows only show names.
    NameEdit* names = nullptr;
    /// What a window shows as the name of `target`: the world's, or the one being typed.
    [[nodiscard]] std::string shown_name(const NameTarget& target, std::string_view world_name) const {
        return names != nullptr ? names->shown(target, world_name) : std::string(world_name);
    }
    /// Shows the caret and the selection in gadget `id` of `panel` while the name of `target` is
    /// typed there, nothing otherwise.
    void show_mark(ui::Panel& panel, std::int32_t id, const NameTarget& target) const {
        panel.set_mark(id, names != nullptr ? names->mark(target) : std::nullopt);
    }
    /// A click on the name of `target`: typing it starts if the local player may rename it.
    void start_rename(const NameTarget& target, std::vector<sim::Command>& out) const {
        if (names != nullptr) {
            if (auto kept = names->start(world(), local, target)) {
                out.push_back(std::move(*kept));
            }
        }
    }
    /// The goods trend under the stock of a Kontor (DisplaySettings::goods_trend).
    bool goods_trend = false;
    /// Ctrl is held (the unit windows' filters then remove a kind instead of keeping it).
    bool ctrl = false;
    /// Shift is held (a click on the cannons in a ship's hold mounts as many as fit, one on a
    /// workshop's stop button switches all of its type on the island).
    bool shift = false;
    /// The unit families of the packages, which a castle trains beside the original's.
    std::span<const assets::OwnUnit> own_units{};
    /// The ships of the packages, which a shipyard builds beside the original's.
    std::span<const assets::OwnShip> own_ships{};
    /// Real time in milliseconds, for what blinks (the diplomacy window's open offers).
    std::uint64_t now_ms = 0;
    /// Size of sprite `gfx` of sheet `block` (render::SdlUiRenderer::sprite_size); empty: unknown.
    std::function<std::optional<std::pair<std::int32_t, std::int32_t>>(std::int32_t block, std::int32_t gfx)>
        sprite_size{};
    /// The wrecks of ships sunk a moment ago (their windows show them to read); none without it.
    const render::CombatEffects* wrecks = nullptr;
    /// The key that plants a farm's fields as the key overview names it; empty for none.
    std::function<std::string()> plant_key{};
    /// The controller works in the window (Hud::pad_in_panel): in an exchange of goods a click on a good loads it, one
    /// on a hold unloads it.
    bool quick = false;
    [[nodiscard]] const sim::World& world() const noexcept { return simulation.world(); }
    /// A ship of the world or, gone from it, the ship whose wreck is still on the water.
    [[nodiscard]] const sim::Ship* ship(std::uint32_t id) const;
    /// Whether ship `id` has gone down and only its wreck is left.
    [[nodiscard]] bool wreck(std::uint32_t id) const { return world().ship(id) == nullptr && ship(id) != nullptr; }
    /// The banner of a player, nothing if there is no such player or table.
    [[nodiscard]] const render::Banner* banner(sim::PlayerId p) const {
        const sim::Player* player = world().player(p);
        return banners != nullptr && player != nullptr ? banners->get(player->banner) : nullptr;
    }
    /// A line of a Text.cod section, empty if there is none.
    [[nodiscard]] std::string text(std::string_view section, std::size_t line) const;
    /// The name of class `resident_class` of inhabitants: the one a package gave it, else Text.cod's
    /// ([GAME] 3 and on, for the original's five).
    [[nodiscard]] std::string class_name(std::size_t resident_class) const;
};

/// One window: one or more layouts (sub-pages) and what fills them.
class SelectionPanel {
public:
    SelectionPanel() = default;
    virtual ~SelectionPanel() = default;
    SelectionPanel(const SelectionPanel&) = delete;
    SelectionPanel& operator=(const SelectionPanel&) = delete;

    virtual void set_scale(double scale) = 0;
    /// The layout shown now.
    virtual ui::Panel& panel() = 0;
    /// Fills the gadgets from the game for this frame.
    virtual void refresh(const Selection& selection, const PanelContext& context) = 0;
    /// A press, click or slide; commands go to `out`.
    virtual void clicked(const ui::PanelEvent& event, const Selection& selection, const PanelContext& context,
                         std::vector<sim::Command>& out) = 0;
    /// Help text of the gadget under the mouse.
    [[nodiscard]] virtual std::optional<std::string> help(std::int32_t id, const Selection& selection,
                                                          const PanelContext& context) const = 0;
    /// Whether the window waits for a click on the map (a unit's destination, a route stop).
    [[nodiscard]] virtual bool picking() const { return false; }
    /// The click on the map while picking, world tile.
    virtual void picked(std::uint32_t /*x*/, std::uint32_t /*y*/, const Selection& /*selection*/,
                        const PanelContext& /*context*/, std::vector<sim::Command>& /*out*/) {}
    /// Escape: back one page or out of picking; false if there is nothing to go back from.
    virtual bool back() { return false; }
    /// Whether a right click goes back a page (as back()) instead of out to the player status: on
    /// pages that lead somewhere, such as a ship's exchange of goods or trade route editor (Open1602).
    [[nodiscard]] virtual bool steps_back() const { return false; }
    using CityKey = std::pair<std::uint16_t, std::uint8_t>;  ///< island, city
    /// Opens the exchange of goods with the Kontor the unit lies at (only with `city`, if given), as
    /// its button does; false if there is none.
    virtual bool open_exchange(const Selection& /*selection*/, const PanelContext& /*context*/,
                               const std::optional<CityKey>& /*city*/) {
        return false;
    }
    /// The page the controller works in as in a window, stepping from gadget to gadget (Hud::pad_in_panel):
    /// each such page has a number of its own; 0: none, the pointer moves freely.
    [[nodiscard]] virtual std::uint32_t pad_page() const { return 0; }
    /// There: whether the controller stops at gadget `id`; what its shoulder buttons do needs no stop.
    [[nodiscard]] virtual bool pad_target(std::int32_t /*id*/) const { return true; }
    /// There: the gadget the controller starts on.
    [[nodiscard]] virtual std::int32_t pad_start() const { return 0; }
    /// Back there from another page or window: the gadget the controller goes to; nothing: where it was.
    [[nodiscard]] virtual std::optional<std::int32_t> pad_return() const { return std::nullopt; }
    /// There: B goes back a page; false if it leaves the window.
    virtual bool pad_back() { return back(); }
    /// There: a trigger, less or `more` of what the page sets (the amount per click, a limit).
    virtual void pad_turn(bool /*more*/, const Selection& /*selection*/, const PanelContext& /*context*/,
                          std::vector<sim::Command>& /*out*/) {}
    /// There: a shoulder button, the next or previous of what the page goes through (goods, partners).
    /// Returns the gadget the pointer goes to, nothing if it stays.
    virtual std::optional<std::int32_t> pad_turn_group(bool /*forward*/, const Selection& /*selection*/,
                                                       const PanelContext& /*context*/,
                                                       std::vector<sim::Command>& /*out*/) {
        return std::nullopt;
    }
    /// There: the D-pad up or down where a list goes on beyond its edge: scrolls it. Returns the gadget
    /// the pointer goes to, nothing if there is no more to scroll to.
    virtual std::optional<std::int32_t> pad_step(bool /*down*/) { return std::nullopt; }
    /// Whether the window shows a city's stock, whose goods open their page in the window "Warenbilanz".
    [[nodiscard]] virtual bool shows_stock() const { return false; }
    /// The window was opened anew (lists start at their first page).
    virtual void opened() {}
    /// The mouse wheel over the window (`notches` up positive); false if the window does not scroll.
    virtual bool wheel(std::int32_t /*notches*/) { return false; }
    /// What the window asks of the interface beyond commands (once).
    struct Request {
        /// FoundKontor: the building tool places a Kontor; SelectShip: select `ship` and look at it;
        /// Centre: look at world tile (x, y); Goods: the page of `ware` in the window "Warenbilanz",
        /// for the cities on `island`; Relations: the window "Diplomatie: alle Spieler"; Number: the
        /// window that asks for `number`.
        enum class Kind : std::uint8_t { FoundKontor, SelectShip, Centre, Goods, Relations, Number };
        Kind kind = Kind::FoundKontor;
        std::uint32_t ship = 0;  ///< FoundKontor: the ship whose cargo pays
        std::uint8_t ware = 0;
        std::uint16_t island = 0;
        double x = 0.0;
        double y = 0.0;
        std::optional<NumberPrompt> number{};
    };
    [[nodiscard]] virtual std::optional<Request> take_request() { return std::nullopt; }
    /// What the tutorial reads of the window (the ship window's page and the ware it shows).
    virtual void describe(TutorialView& /*view*/) const {}
};

/// A window of one layout.
class SimplePanel : public SelectionPanel {
public:
    explicit SimplePanel(assets::GadgetLayout layout) : m_panel(std::move(layout), 1.0) {}
    void set_scale(double scale) override { m_panel.set_scale(scale); }
    ui::Panel& panel() override { return m_panel; }

protected:
    ui::Panel m_panel;
};

/// The house window (SIEDLER.GAD): the number of the class's inhabitants on a line of its own above
/// the class name, starting where the name starts, as in the History Edition. The older layout
/// ends the number left of the portrait, so that from five digits on it runs out of the panel into
/// the game view. Layouts that already place the number so (or have no such gadgets) stay as they are.
void fit_class_count(assets::GadgetLayout& layout);

/// All windows of the selections, loaded once.
class SelectionPanels {
public:
    SelectionPanels(const assets::GameDirectory& game);

    /// The window for a selection, nothing if it has none (the info mode then shows the player
    /// status).
    [[nodiscard]] SelectionPanel* panel_for(const Selection& selection, const PanelContext& context);
    /// The window of the military mode for the selected units:
    /// one ship, one land unit, a group of ships or of land units; nothing without a selection.
    [[nodiscard]] SelectionPanel* military_panel_for(const PanelContext& context);
    void set_scale(double scale);

private:
    std::map<std::string, std::unique_ptr<SelectionPanel>> m_panels;
};

}  // namespace o1602::app
