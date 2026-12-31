// SPDX-License-Identifier: GPL-3.0-or-later
//
// Building and demolishing with the mouse: holds the building the build menu (or the keys) picked
// and its rotation, and turns a click or a drag into a build or demolish order of the local
// player. Roads and walls are dragged along a line, roads with bridges over rivers and piers over the
// shore (Open1602), fields and squares over a rectangle, houses in rows and blocks and piers along a
// line (the History Edition's „Mehrfachplatzierung“), everything else is placed where the mouse is
// let go.
//
// The copy tool (Open1602, as in later Anno games) takes a piece of the player's own city as a
// layout: a drag over it (or a click on one building) picks up its buildings, roads, walls and
// fields, which then hang at the mouse, turn with the building keys and are built as one order
// wherever the player clicks, as often as wanted.
//
// The move tool (Open1602, as in later Anno games; sim::Rules::moving) picks up one building of the
// player with a click; it then hangs at the mouse by its middle, turns with the building keys and
// goes where the next click puts it (sim::MoveOrder).
//
// The pipette (Open1602) waits for a click on a building, which the build tool then holds.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "o1602/assets/building_table.hpp"
#include "o1602/sim/blueprints.hpp"
#include "o1602/sim/construction.hpp"
#include "o1602/sim/drag_path.hpp"
#include "o1602/sim/world.hpp"

namespace o1602::app {

/// The look of `b` built at a tile: one of its RandAnz pictures for trees and the player's houses
/// (as the build menu draws one), else `b` itself. The same seed and tile always give the same look.
[[nodiscard]] std::uint32_t building_look(const assets::BuildingTable& buildings, const assets::BuildingType& b,
                                          std::uint32_t seed, std::uint16_t island, std::int32_t x,
                                          std::int32_t y) noexcept;

/// A wall on every beach tile by the sea of the player's own land in the rectangle from `from` to `to`
/// (any corners, clipped to the island); the shores of lakes (unless the rectangle keeps off the
/// sea's coast, then they are meant), inland ground, buildings, piers and walls there stay as
/// they are.
[[nodiscard]] std::vector<sim::BuildItem> coast_walls(const sim::IslandMap& map, const assets::BuildingTable& buildings,
                                                      sim::PlayerId player, const assets::BuildingType& wall,
                                                      sim::TilePos from, sim::TilePos to);

/// Whether a road over (x, y) goes on a new pier there: on the shore, where none stands yet.
[[nodiscard]] bool road_takes_pier(const sim::IslandMap& map, const assets::BuildingTable& buildings, std::int32_t x,
                                   std::int32_t y);

/// The bridge a road laid on (x, y) without a drag's direction becomes (the editor): across the river
/// there, stone for the paved road. nullopt off open straight river, except a wooden bridge the paved
/// road replaces.
[[nodiscard]] std::optional<sim::BuildItem> road_bridge(const sim::IslandMap& map,
                                                        const assets::BuildingTable& buildings,
                                                        const assets::BuildingType& road, std::int32_t x,
                                                        std::int32_t y);

class BuildTool {
public:
    enum class Mode : std::uint8_t { Off, Build, Demolish, Copy, Move, Pipette };

    explicit BuildTool(const assets::BuildingTable& buildings);

    [[nodiscard]] Mode mode() const noexcept { return m_mode; }
    void set_mode(Mode mode) noexcept;
    [[nodiscard]] bool active() const noexcept { return m_mode != Mode::Off; }

    /// The buildings the tool can place, in the build menu's order.
    [[nodiscard]] const std::vector<const assets::BuildingType*>& buildings() const noexcept { return m_list; }
    /// Turns the building (and a copied layout) by a quarter.
    void rotate(int step) noexcept;
    [[nodiscard]] std::uint8_t rotation() const noexcept { return m_rotation; }
    /// Picks a building by its Id (the build menu); false if it is none the tool can place. A drag
    /// going on is dropped.
    bool select(std::uint32_t id) noexcept;
    /// Buildings with a door turn towards the nearest road (the build menu's switch 31023; off at
    /// the start of a game as in the original).
    void set_orient_to_road(bool on) noexcept { m_orient_to_road = on; }
    /// The History Edition's „Mehrfachplatzierung“, always on: a drag with a house lays them side
    /// by side over the dragged rectangle, from where the drag started; a drag with a pier lays one
    /// on every tile the mouse crossed (drag_to()) and on the way from the last of them to the
    /// mouse, never two on a tile and at most 512. What does not fit is left out, and what
    /// cannot be paid for any more stays unbuilt (sim::plan_build).
    [[nodiscard]] bool multi_drag() const noexcept;
    /// Picks the first Kontor to found from a ship (the ship window's button 38017): its cargo
    /// pays instead of the nearest ship's. False if there is no Kontor to place; else a drag going
    /// on is dropped.
    bool select_kontor(std::uint32_t ship) noexcept;

    /// Where the mouse is (island tile), nullopt over the sea.
    struct Spot {
        std::uint16_t island = 0;
        std::int32_t x = 0;
        std::int32_t y = 0;
    };
    void press(const Spot& spot);
    /// The mouse moved during a drag to `spot` (nullopt: off the map or over the panel). A pier
    /// drag keeps the tiles crossed on the way; after a gap or another island it goes on from the
    /// next spot without joining it to the last. Other drags ignore it.
    void drag_to(const std::optional<Spot>& spot);
    /// The mouse button is let go (the order went out): the next trees get new variants.
    void release() noexcept;
    [[nodiscard]] bool dragging() const noexcept { return m_drag_start.has_value(); }
    /// Roads with two clicks (DisplaySettings::click_roads): a click (the button let go at `spot`,
    /// where it was pressed) with a road or wall keeps its start and builds nothing; the next
    /// click builds to there. False (nothing changes) for anything else.
    bool anchor(const Spot& spot) noexcept;
    /// The start of a road or wall stays after its first click: the next press goes on from it.
    [[nodiscard]] bool anchored() const noexcept { return m_anchored && m_drag_start.has_value(); }
    /// For fingers (Open1602): what the drag would do stays shown instead of being done when the
    /// finger is let go at `spot`, until the player confirms it (release() after the order) or drops
    /// it (release()). True for what builds, demolishes or moves; false (nothing changes) for the
    /// drags that only pick something up.
    bool hold(const Spot& spot) noexcept;
    /// Where the held drag ends: what build_order(), demolish_order() and move_order() are asked with.
    [[nodiscard]] std::optional<Spot> held() const noexcept { return m_drag_start ? m_held : std::nullopt; }
    /// A finger takes the held drag again. A house or pier not dragged out is carried whole from now
    /// on; a road, a field or a row of houses keeps its start and moves its end.
    void grab_held() noexcept;
    /// The finger that took it moves it to `spot`.
    void move_held(const Spot& spot);
    /// Whether what is held covers the tile (x, y) of its island or ends within `margin` tiles of it.
    [[nodiscard]] bool held_at(std::uint16_t island, std::int32_t x, std::int32_t y,
                               std::int32_t margin) const noexcept;
    /// A held road or wall: a tap anywhere on its island leads it there.
    [[nodiscard]] bool held_line(std::uint16_t island) const noexcept;
    /// Where the next building may go after the single one held at `placed`, side by side with it: first
    /// on in the direction it stands from `before` (the one built last), then the other sides. Empty
    /// for what is dragged out, for Kontors and for the other tools.
    [[nodiscard]] std::vector<Spot> next_spots(const Spot& placed, const std::optional<Spot>& before) const;
    /// A road or wall being dragged that cannot get to the mouse goes as near to it as it can, instead
    /// of not at all: a finger does not see the tile it is on. As the drag was begun, until the next.
    void set_nearest(bool on) noexcept { m_nearest = on; }
    /// Such a road or wall is being dragged; it ends somewhere even with the finger on the sea.
    [[nodiscard]] bool nearest_line() const noexcept;
    /// What a finger drags hangs at it as one piece (a building, a copied layout, the building being
    /// moved), so that it may be shown beside the finger; else the drag draws from tile to tile.
    [[nodiscard]] bool carries() const noexcept;
    /// Shift held (Open1602): a drag with the paved road covers a rectangle and paves only the
    /// player's own dirt roads in it, wooden bridges becoming stone ones; the rest stays as it is.
    /// A wall dragged so goes on the own beach tiles in the rectangle only (coast_walls()).
    void set_pave_area(bool on) noexcept { m_pave_area = on; }
    /// A field or forest being dragged out: its rectangle is shown hatched instead of the crops
    /// or trees (History Edition).
    [[nodiscard]] bool hatched_drag() const noexcept;

    [[nodiscard]] const assets::BuildingType* selected() const noexcept;

    /// The order the current drag (or a click at `spot`) would give.
    [[nodiscard]] std::optional<sim::BuildOrder> build_order(const sim::World& world, sim::PlayerId player,
                                                             const Spot& spot) const;
    [[nodiscard]] std::optional<sim::DemolishOrder> demolish_order(sim::PlayerId player, const Spot& spot) const;

    /// A copied piece of a city: what a player orders to build it again, relative to its
    /// smallest corner. Tiles of the layout run from (0, 0) to (width - 1, height - 1).
    struct Layout {
        struct Item {
            std::uint32_t building = 0;  ///< a record the player can order (a tree: its variant)
            std::int32_t x = 0;          ///< footprint origin in the layout
            std::int32_t y = 0;
            std::uint8_t rotation = 0;
            std::int32_t width = 1;  ///< footprint as rotated
            std::int32_t height = 1;
        };
        std::vector<Item> items;
        std::int32_t width = 0;
        std::int32_t height = 0;
        sim::TilePos from;  ///< where the layout's corner was taken from on its island

        /// Turns the layout by `step` quarters, the way the building rotation turns: each step takes
        /// east to south, the buildings turning with it.
        void rotate(int step);
    };

    /// The copy tool still waits for the piece to copy (no layout in hand).
    [[nodiscard]] bool copy_selecting() const noexcept { return m_mode == Mode::Copy && !m_layout; }
    /// Whether a click places buildings: the build tool, or the copy tool with a layout in hand.
    [[nodiscard]] bool places() const noexcept {
        return (m_mode == Mode::Build && selected() != nullptr) || (m_mode == Mode::Copy && m_layout.has_value());
    }

    /// The building the move tool holds: where it stands and what it is.
    struct MoveHand {
        std::uint16_t island = 0;
        sim::TilePos origin;
        const assets::BuildingType* type = nullptr;
    };
    /// The move tool still waits for the building to move.
    [[nodiscard]] bool move_selecting() const noexcept { return m_mode == Mode::Move && !m_move; }
    [[nodiscard]] const std::optional<MoveHand>& move_hand() const noexcept { return m_move; }
    /// Picks up the player's building at `spot` (sim::movable_at); it keeps its rotation. The
    /// refusal if it cannot be moved, and nothing goes into the hand.
    sim::MoveRefusal take_move(const sim::World& world, const assets::BuildingTable& buildings, sim::PlayerId player,
                               const Spot& spot);
    /// Puts the building down where it stands: the move tool waits for another.
    void drop_move() noexcept { m_move.reset(); }
    /// The order that moves the building in hand to the mouse, which holds it by its middle; nothing
    /// off its island.
    [[nodiscard]] std::optional<sim::MoveOrder> move_order(sim::PlayerId player, const Spot& spot) const;
    [[nodiscard]] const std::optional<Layout>& layout() const noexcept { return m_layout; }
    /// The layout the drag of the copy tool (or a click at `spot`) covers: the player's own
    /// buildings that have a tile in the rectangle, as the build tool would order them. Houses
    /// come as the first house (they grow up again), fields and trees only with a building in the
    /// piece that harvests them, so that wild forest is not copied; Kontors, ruins and terrain never.
    [[nodiscard]] Layout copy_layout(const sim::World& world, sim::PlayerId player, const Spot& spot) const;
    /// Ends the drag of the copy tool: the piece goes into the hand. False (and nothing in hand)
    /// if it holds nothing to copy.
    bool take_layout(const sim::World& world, sim::PlayerId player, const Spot& spot);
    /// Switches to the copy tool with `layout` (a template, templates.hpp) in hand. Items whose
    /// building the table does not know (a template of a mod no longer loaded) are left out; false
    /// (and the copy tool waiting for a piece) if none is left.
    bool hold_layout(Layout layout);
    /// Puts the layout away: the copy tool waits for a new piece.
    void drop_layout() noexcept { m_layout.reset(); }
    /// Every tile of the buildings the drag of the copy tool covers, for the preview.
    [[nodiscard]] std::vector<sim::TilePos> copy_preview(const sim::World& world, sim::PlayerId player,
                                                         const Spot& spot) const;
    /// The record a player orders to build `placed` again (a road for its crossing, the growing
    /// field for a ripe one, the land wall for its beach piece, the first house for a grown one);
    /// nullptr if it is nothing the player can build.
    [[nodiscard]] const assets::BuildingType* orderable(const assets::BuildingType& placed) const noexcept;

    /// Blueprint mode (Open1602): what the build and copy tools place becomes the player's
    /// blueprints instead of buildings (sim::BlueprintOrder), to be built later. Stays as it is
    /// when the tool changes.
    [[nodiscard]] bool blueprint() const noexcept { return m_blueprint; }
    void set_blueprint(bool on) noexcept { m_blueprint = on; }
    /// The order of the current drag (or a click at `spot`) as blueprints: build_order() placed as
    /// sim::BlueprintOrder::Kind::Place. Nothing for a Kontor founded from a ship.
    [[nodiscard]] std::optional<sim::BlueprintOrder> blueprint_order(const sim::World& world, sim::PlayerId player,
                                                                     const Spot& spot) const;
    /// What the build tool places and the gold or goods do not reach becomes a blueprint, as with a
    /// copied piece (DisplaySettings::unpaid_blueprints); off: it stays unbuilt, as in the original.
    void set_unpaid_blueprints(bool on) noexcept { m_unpaid_blueprints = on; }
    /// One line for the window title.
    [[nodiscard]] std::string describe() const;

private:
    /// What paves the player's dirt roads and wooden bridges in the rectangle from `from` to `to`.
    [[nodiscard]] std::vector<sim::BuildItem> paving(const sim::World& world, sim::PlayerId player,
                                                     const assets::BuildingType& road, const Spot& from,
                                                     const Spot& to) const;

    const assets::BuildingTable* m_buildings;
    std::vector<const assets::BuildingType*> m_list;
    std::size_t m_selected = 0;
    std::uint8_t m_rotation = 0;
    Mode m_mode = Mode::Off;
    bool m_orient_to_road = false;
    bool m_blueprint = false;
    bool m_unpaid_blueprints = false;
    bool m_pave_area = false;
    std::optional<std::uint32_t> m_ship;  ///< the ship that founds, chosen in its window
    std::optional<Spot> m_drag_start;
    bool m_anchored = false;                              ///< m_drag_start stays after its click (anchor())
    std::optional<Spot> m_held;                           ///< the drag's end while it waits (hold())
    bool m_nearest = false;                               ///< set_nearest()
    bool m_carry = false;                                 ///< grab_held(): start and end move together
    std::vector<sim::TilePos> m_stroke;                   ///< the tiles a pier drag went over, in order
    std::optional<sim::TilePos> m_stroke_end;             ///< where the mouse of the drag was last, nullopt after a gap
    std::optional<Layout> m_layout;                       ///< the copy tool's piece in hand
    std::optional<MoveHand> m_move;                       ///< the move tool's building in hand
    const assets::BuildingType* m_first_house = nullptr;  ///< what a copied or picked house is built as
    std::uint32_t m_variant_seed = 0;  ///< picks the trees' variants, the same for every frame of a drag
};

}  // namespace o1602::app
