// SPDX-License-Identifier: GPL-3.0-or-later
//
// Input of the map view (ADR 0010): the key table, selecting ships and land units with the left
// button (click, rectangle, Shift, Ctrl, double click), orders with the right button (Shift: queued;
// also on the minimap), picks for attack and patrol, and the questions before what cannot be taken
// back. The original's mouse (orders with the left button) is an option. Owns what the mouse and
// the keys are doing and the selection; works on the viewer's camera, build tool and panel, and
// asks the viewer (Host) for what only it can do.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build_tool.hpp"
#include "cheat_console.hpp"
#include "command_sink.hpp"
#include "game_sound.hpp"
#include "game_state.hpp"
#include "hud.hpp"
#include "map_gestures.hpp"
#include "touch_gestures.hpp"
#include "zoom_graphics.hpp"

#include "annokit/platform/window.hpp"

#include "o1602/render/camera.hpp"
#include "o1602/render/combat_effects.hpp"
#include "o1602/render/world_renderer.hpp"
#include "o1602/sim/island_map.hpp"
#include "o1602/ui/key_bindings.hpp"
#include "o1602/ui/unit_selection.hpp"

union SDL_Event;

namespace o1602::app {

/// The largest pixel scale (Ctrl +, and the screen's scale).
inline constexpr std::int32_t kMaxPixelScale = 4;
/// Wheel notches a zoom key or button stands for (free zoom: two notches are half a level).
inline constexpr double kKeyZoomSteps = 2.0;

class MapInput {
public:
    /// What only the viewer can do; the input asks it.
    class Host {
    public:
        virtual ~Host() = default;
        /// What a click on the frame asked for (also the modes the input switches to).
        virtual void apply_hud(const Hud::Action& action) = 0;
        /// Zooms in (negative) or out around a screen point by notches of the mouse wheel (parts of
        /// one from a touchpad); the zoom level's graphics may have to be loaded.
        virtual void zoom_by(double steps, double sx, double sy) = 0;
        /// F4: back to the size the game starts with, around a screen point.
        virtual void reset_zoom(double sx, double sy) = 0;
        /// Ctrl +/-: the map twice as large or half as large (`direction` +1, -1).
        virtual void scale_by(int direction, double sx, double sy) = 0;
        /// F5 and F9: the quick savegame.
        virtual void quick_save() = 0;
        virtual void quick_load() = 0;
        /// F12: a screenshot of the next frame, said in the status line.
        virtual void request_screenshot() = 0;
        /// Shift+F12: a picture of the whole map, written in the background.
        virtual void request_map_picture() = 0;
        virtual void quit() = 0;
        /// The window "Einstellungen" with the game's save, load and quit (Escape with nothing to undo).
        virtual void open_game_menu() = 0;
        /// Ctrl+O: the ownership overlay.
        virtual void toggle_owners() = 0;
        /// Ctrl+B: the fertility view for the crop of the selected farm (fertility_view.hpp).
        virtual void toggle_fertility() = 0;
        /// Ctrl+F, Ctrl+K: the frame rate, the tile under the mouse in the corner of the map.
        virtual void toggle_fps() = 0;
        virtual void toggle_coordinates() = 0;
        /// Ctrl+S: asks for a name to keep the copy tool's piece in hand as a template; without
        /// one, opens the list of the templates.
        virtual void save_template() = 0;
        virtual void toggle_unit_arms() = 0;
        /// Reads the packages' files again (KeyAction::ReloadPackages).
        virtual void reload_packages() = 0;
        /// F11, Alt+Enter: window or full screen.
        virtual void toggle_fullscreen() = 0;
        /// The controller as a mouse, or with the controls of its own (DisplaySettings::pad_mouse).
        virtual void toggle_pad_mouse() = 0;
        /// The Pause key: the original's pause with its video (without videos the game still stops).
        virtual void toggle_pause_video() = 0;
        /// Shift+W with the cheats on: the next forced weather (rain, storm, snow, sunshine, as it comes).
        virtual void cycle_weather() = 0;
        /// Shift+N with the cheats on: the next forced hour (evening, night, dawn, as it comes).
        virtual void cycle_hour() = 0;
        /// Shift+J with the cheats on: the next forced season (spring to winter, as it comes).
        virtual void cycle_season() = 0;
        /// A short note in the status line (EventPresenter::notify).
        virtual void notify(std::string text, std::string_view log) = 0;
        /// A key of the editor (undo, redo, save) while it runs.
        /// `param`: the binding's (the bookmark's number).
        virtual void editor_key(ui::KeyAction action, std::uint8_t param = 0) = 0;
        /// A left click on the editor's map picked `pick`.
        virtual void editor_pick(const EditorPick& pick) = 0;
        /// A left click on the editor's map at `tile` while an island is being placed puts it
        /// there; false if nothing is being placed (the click picks).
        virtual bool editor_place(const render::TilePos& tile) = 0;
        /// A right click on the editor's map: what is being placed goes back, or the object in hand
        /// (the tool "Select" takes over); false if nothing was.
        virtual bool editor_cancel_place() = 0;
        /// The left button pressed on the editor's map at `tile`, the mouse moved there with it held,
        /// or the button let go (`tile` nothing if off the map): a stroke of a terrain tool. False
        /// if no terrain tool is out (a press picks). `erase`: the right button began it, which
        /// lays water for land and land for water (false if the tool has no such stroke: the
        /// right button drags the map).
        enum class Stroke : std::uint8_t { Begin, Continue, End };
        virtual bool editor_stroke(std::optional<render::TilePos> tile, Stroke phase, bool erase) = 0;
        /// Where Home goes without a selection.
        [[nodiscard]] virtual render::TilePos home_tile() const = 0;
        /// The graphics of the zoom level shown; null while they are not there.
        [[nodiscard]] virtual const ZoomGraphics* graphics() const = 0;
        /// The pictures of a unit as drawn; nothing if it is not drawn.
        [[nodiscard]] virtual std::optional<render::FigureSprites> unit_sprites(const ui::UnitRef& ref) const = 0;
        /// The map tiles whose pictures have a visible pixel at world pixel (px, py) of the zoom
        /// level shown, the front-most first (render::tiles_at_pixel); none while its graphics are
        /// not there.
        virtual void tiles_at_pixel(std::int32_t px, std::int32_t py, std::vector<render::TileHit>& out) const = 0;
        /// The wrecks of sunk ships on the water now.
        [[nodiscard]] virtual const std::vector<render::CombatEffects::Wreck>& wrecks() const = 0;

    protected:
        Host() = default;
        Host(const Host&) = default;
        Host& operator=(const Host&) = default;
    };

    /// The viewer's parts the input works on. All outlive the input; the game in `state` and
    /// `local_player` change when another game is loaded.
    struct Parts {
        Host& host;
        const assets::BuildingTable& buildings;
        const assets::FigureTable& figures;
        const std::unique_ptr<GameState>& state;
        const sim::PlayerId& local_player;
        render::Camera& camera;
        BuildTool& tool;
        CommandSink& commands;
        GameSound& sound;
        annokit::platform::Window& window;
        Hud* hud;  ///< null without the panel
        /// Ask before scuttling, disbanding and declaring war by an attack.
        bool confirm = true;
        /// The key settings file of the command line (--keys); empty: the one in the user's folder.
        std::filesystem::path keys_file;
    };

    explicit MapInput(const Parts& parts);
    MapInput(const MapInput&) = delete;
    MapInput& operator=(const MapInput&) = delete;

    /// Applies the key settings file (--keys, else `default_file`) over the defaults, or writes
    /// `default_file` with them.
    void load_key_settings(const std::filesystem::path& default_file);
    /// The window of the keys (keys_menu.hpp): opens it when the window "Einstellungen" asks for it, and
    /// applies and keeps what it changed. Called once a frame.
    void update_key_settings();

    /// Input events but the window's (mouse positions in output pixels).
    void handle_event(const SDL_Event& event);
    /// The left button went up while a video took the input.
    void release_left() noexcept { m_left_down = false; }
    /// Roads and walls with two clicks (DisplaySettings::click_roads); off: by a drag, as in the original.
    void set_click_roads(bool on) noexcept { m_click_roads = on; }
    /// The original's mouse (DisplaySettings::original_mouse, --original-mouse): the left button
    /// selects and gives orders, the right one goes back.
    void set_original_mouse(bool on) noexcept { m_original_mouse = on; }
    /// The controller as a mouse (DisplaySettings::pad_mouse): nothing of set_pad_points() counts for it.
    void set_pad_mouse(bool on) noexcept { m_pad_mouse = on; }
    [[nodiscard]] bool pad_mouse() const noexcept { return m_pad_mouse; }
    /// The right button held still on the map opens the quick build menu (DisplaySettings::quick_build).
    void set_quick_build_hold(bool on) noexcept { m_quick_build_hold = on; }
    /// The map zooms freely (DisplaySettings::free_zoom), not by the original's levels.
    void set_free_zoom(bool on) noexcept { m_free_zoom = on; }
    /// Every frame: the right button held still long enough opens the quick build menu.
    void quick_build_frame(std::uint32_t delta_ms);
    /// The controller's build menu button held (`down`) opens the quick build menu at the pointer;
    /// let go it picks what is aimed at (the middle: the building shown last).
    /// With a ship selected that lies at a Kontor it opens the exchange of goods there instead.
    void pad_quick_build(bool down);
    /// The controller's stick aims in the quick build menu it opened (each -1..1, down positive).
    void pad_quick_build_aim(double x, double y);
    /// Every frame: the map scrolls while its keys are held.
    void scroll_with_keys(std::uint32_t delta_ms);
    /// Every frame: the map scrolls by a gamepad's stick (`x`, `y` each -1..1) at the keys' speed,
    /// faster with Shift, unless typing takes the input. Over a menu or a window the stick is its
    /// mouse wheel instead (its lists scroll).
    void scroll_with_pad(double x, double y, std::uint32_t delta_ms);
    /// A menu, a question or a window over the map takes the input (the D-pad moves between its
    /// buttons).
    [[nodiscard]] bool window_takes_input() const noexcept;
    /// What the controller works on now.
    [[nodiscard]] PadPlace pad_place() const noexcept;
    /// The menu or window open (Hud::window_id), and where the pointer starts in one that opened.
    [[nodiscard]] std::uint32_t pad_window() const noexcept { return m_hud != nullptr ? m_hud->window_id() : 0; }
    [[nodiscard]] std::optional<std::pair<std::int32_t, std::int32_t>> pad_first_target() const {
        return m_hud != nullptr ? m_hud->pad_first_target() : std::nullopt;
    }
    /// Back in a window left before: the place to go to instead of where the pointer stood, if any.
    [[nodiscard]] std::optional<std::pair<std::int32_t, std::int32_t>> pad_return_target() const {
        return m_hud != nullptr ? m_hud->pad_return_target() : std::nullopt;
    }
    /// Whether (x, y) on the screen is the map, not a window or the panel over it.
    [[nodiscard]] bool over_map(double x, double y) const;
    /// Every frame: the controller moved the pointer last, not a mouse. Then clicks are less exact
    /// (click_unit_at), what a click would pick shows, and A also orders.
    void set_pad_points(bool on, bool finger = false) noexcept;
    /// What A would pick on the map now, for the map to show: a unit, or a building's tile (its origin).
    struct PadHover {
        std::optional<ui::UnitRef> unit;
        std::optional<BuildTool::Spot> building;
        bool enemy = false;  ///< at war with the player, whose units are selected: X attacks it
    };
    [[nodiscard]] PadHover pad_hover() const;
    /// The controller's D-pad while building: where the pointer goes to be on the middle of the next
    /// tile, in screen pixels: up is the tile up and to the right on the screen, right the one down
    /// and to the right, and so on round. Near the view's edge the map scrolls along. Nothing off the map.
    [[nodiscard]] std::optional<std::pair<double, double>> pad_tile_step(PadDirection direction);
    /// Every frame: the controller zooms by notches of the mouse wheel (negative: in; 0: no zoom
    /// button is held). The original's zoom levels change once per step of a zoom key.
    void pad_zoom(double notches);
    /// The same around (x, y) on the screen (two fingers on a touchscreen).
    void zoom_at(double notches, double x, double y);
    /// The left button dragged over the map draws or picks a place there (a building tool, the
    /// editor), so a finger must not move the map instead.
    [[nodiscard]] bool draws_on_map() const noexcept;
    /// What a finger put on (x, y), output pixels, does.
    [[nodiscard]] TouchTarget touch_target(double x, double y);
    /// The map moves on by (dx, dy) output pixels after a finger let it go.
    void glide(double dx, double dy);
    /// What the buttons for fingers show now (touch_bar.hpp), `shown` left to the caller;
    /// `can_confirm`: something of what is held can be done there.
    [[nodiscard]] TouchBarModel touch_bar(bool can_confirm) const;
    /// One of them was tapped.
    void touch_action(TouchBar::Action action);
    /// A zoom button in a window: the next or previous island of the window "Warenbilanz", in the side
    /// panel what its page sets (SelectionPanel::pad_turn).
    void pad_turn(bool forward);
    /// A shoulder button in a window without tabs: the score sheet of the next or previous player, in the
    /// side panel what its page goes through (SelectionPanel::pad_turn_group).
    struct PadTurned {
        bool done = false;                                        ///< else the shoulder buttons turn the tabs
        std::optional<std::pair<std::int32_t, std::int32_t>> to;  ///< where the pointer goes on the screen
    };
    PadTurned pad_turn_group(bool forward);
    /// The D-pad up or down in the side panel: scrolls a list at its edge (Hud::pad_step).
    std::optional<std::pair<std::int32_t, std::int32_t>> pad_step(bool down);
    /// The controller is on a page of the side panel, where left and right turn it.
    [[nodiscard]] bool pad_in_panel() const noexcept { return m_hud != nullptr && m_hud->pad_in_panel(); }
    /// The main menu, or a screen it leads to, is shown.
    [[nodiscard]] bool in_menu() const noexcept { return m_hud != nullptr && m_hud->menu_active(); }
    /// Where the game is for the keys now (building, units selected, the editor or else).
    [[nodiscard]] ui::KeyContext key_context() const;
    [[nodiscard]] const ui::KeyBindings& keys() const noexcept { return m_keys; }
    /// The controller's buttons (the window of the keys changes them, pad.cfg keeps them), and a
    /// number that changes with them.
    [[nodiscard]] const std::vector<PadBinding>& pad_bindings() const noexcept { return m_pad; }
    [[nodiscard]] std::uint32_t pad_revision() const noexcept { return m_pad_revision; }
    /// A button of a controller printed in `style` was pressed: the names of the buttons follow it,
    /// and a name typed next gets the keyboard on the screen (where the system has none).
    void pad_used(PadStyle style) noexcept {
        m_pad_style = style;
        m_pad_used = true;
    }
    /// The window of the keys waits for a button of the controller; `pad_captured` brings it.
    [[nodiscard]] bool pad_capture() const noexcept { return m_hud != nullptr && m_hud->keys_capture_pad(); }
    void pad_captured(PadButton button, bool shift) {
        if (m_hud != nullptr) {
            m_hud->keys_pad(button, shift);
        }
    }
    /// Every frame: a finger that drags something near the edge of the map (a building, a road, the
    /// selection rectangle) scrolls it, the faster the closer to the edge.
    void scroll_with_finger(std::uint32_t delta_ms);
    /// Every frame with edge scrolling on: the map scrolls at `speed_percent` of the keys' speed
    /// while the mouse rests at the screen's edge, where it cannot leave the window
    /// (Window::mouse_confined), and no window or menu takes the mouse.
    void scroll_at_edges(std::uint32_t delta_ms, std::int32_t speed_percent);
    /// A menu, a question or a window over the map takes the mouse, or a name is typed: no edge
    /// scrolling now.
    [[nodiscard]] bool edge_scroll_paused() const noexcept;
    /// How far the mouse may slip during a right click before it drags the map, in pixels of this screen.
    [[nodiscard]] double click_tolerance() const;
    /// Every frame, in the menu as in the game: the platform's text input runs exactly while a
    /// name is typed.
    void sync_text_input();
    /// Opens the phone's keyboard once the text being typed has shown where it is, so that Android can
    /// move it above the keyboard; again when another one is typed.
    void place_screen_keyboard();
    /// Every frame of the game: a window changed the selection (filters, formations), or units
    /// died, sank or changed hands: the windows follow.
    void follow_selection();
    /// Every frame of the game: blueprint mode ends with the build menu (the status button, a
    /// right click back to the player status, Escape, another mode), so the next building is a
    /// real one again.
    void end_blueprint_outside_build();

    /// The selection changed: the windows follow (a single ship in the info mode, groups and land
    /// units in the military mode).
    void selection_changed(bool box);
    /// The units are no longer selected: from the military mode back to the player status.
    void leave_military_mode();
    /// Orders to the simulation; those that cannot be taken back wait for an answer (ADR 0010).
    void submit_orders(std::vector<sim::Command> orders, bool sound = true);
    /// The field of the farm (plantation, forester) at the island tile on the open ground it
    /// reaches, as far as the money goes; nothing for another building.
    void plant_fields_at(std::uint16_t island, std::int32_t x, std::int32_t y);
    /// The answer to the question before the waiting orders.
    void answer(bool yes);
    /// Blueprint mode on or off (U, the build menu's switch): the build and copy tools then place
    /// blueprints. Switched on outside the build mode, it opens the build menu.
    void toggle_blueprint();
    /// A building (or the demolish tool) was taken from the menu: the selected ships and units
    /// are let go, so a right click puts the building away instead of giving them an order.
    void drop_units();
    /// Another game: no selection, pick, order or press of the old one is left.
    void reset_game();
    /// The editor runs (ADR 0013): the map scrolls, turns and zooms, but takes no selection, tool
    /// or order, and of the keys only the view's, the program's and the editor's count.
    void set_editor(bool on) noexcept { m_editor = on; }
    [[nodiscard]] bool editor() const noexcept { return m_editor; }
    /// Whether a key's action counts in the editor.
    [[nodiscard]] static bool editor_key(ui::KeyAction action) noexcept;
    /// The groups the player stored, for the savegame, and back from a loaded one.
    [[nodiscard]] sim::UnitGroups saved_groups() const { return m_units.saved_groups(); }
    void restore_groups(const sim::UnitGroups& groups) { m_units.restore_groups(groups); }

    /// Health bars over the selected units and the selection rectangle.
    void draw_overlay();

    /// World tile the player sees under a screen point: its ground diamond drawn at its height, so
    /// the land (raised above the sea) is picked where it is drawn.
    [[nodiscard]] std::optional<render::TilePos> tile_at(double sx, double sy) const;
    /// Map tile under the mouse; none while a window takes all of the mouse (a question).
    [[nodiscard]] std::optional<render::TilePos> tile_at_mouse() const;
    /// Map tile a building to place aims at under the mouse: every island tile counts as a flat
    /// meadow, the open sea as sea. None while a window takes all of the mouse.
    [[nodiscard]] std::optional<render::TilePos> build_tile_at_mouse() const;
    /// How high the tool in hand sees a tile: a building to place on flat ground, else as it is drawn.
    [[nodiscard]] std::int32_t tool_elevation(render::TilePos tile) const;
    /// The editor's right button draws a stroke (the brush shown in the colour of erasing).
    [[nodiscard]] bool right_stroke() const noexcept { return m_right_stroke; }
    /// Island tile under the mouse, nullopt over the sea and where the player has not explored the map.
    [[nodiscard]] std::optional<BuildTool::Spot> spot_at_mouse() const;
    /// What the pipette takes at `spot`, as the player can order it (a grown house as the first
    /// house, a road crossing as a road, a ripe field sown); in the fog of war the building the
    /// player last saw there. nullptr if there is nothing to build.
    [[nodiscard]] const assets::BuildingType* pipette_at(const BuildTool::Spot& spot) const;
    /// The ship or land unit under the mouse, as a click would pick it.
    [[nodiscard]] std::optional<ui::UnitRef> unit_at_mouse() const;
    [[nodiscard]] double mouse_x() const noexcept { return m_mouse_x; }
    [[nodiscard]] double mouse_y() const noexcept { return m_mouse_y; }
    [[nodiscard]] ui::UnitSelection& units() noexcept { return m_units; }
    [[nodiscard]] const ui::UnitSelection& units() const noexcept { return m_units; }
    /// The number line of the cheats (drawn by the viewer while open).
    [[nodiscard]] const CheatConsole& cheats() const noexcept { return m_cheats; }

    /// A pick the next click on the map answers: an attack (A) or a patrol (P).
    enum class Pick : std::uint8_t { None, Attack, Patrol };
    [[nodiscard]] Pick pick() const noexcept { return m_pick; }
    /// F1: the keys as they are bound now, over the map.
    void show_key_help();
    /// The first key of `action` in the editor's context, as the overview names it ("Ctrl+S");
    /// empty: none.
    [[nodiscard]] std::string editor_keys(ui::KeyAction action) const;
    /// The first key of `action` in the game's general context, as the overview names it; empty: none.
    [[nodiscard]] std::string key_of(ui::KeyAction action) const;

private:
    /// The keys of ADR 0010.
    void setup_keys();
    [[nodiscard]] static ui::KeyBindings default_keys();
    /// Writes the key settings file: the defaults as comments, what differs from them as lines.
    void save_key_settings() const;
    /// `pad`: the action of a controller's button, which sent the key (nothing: a keyboard's key).
    void handle_key(int key, int scancode, std::uint16_t mod, std::optional<ui::KeyAction> pad);
    void run_action(const ui::KeyBinding& binding);
    /// Switches the panel to a mode (and what that asks of the viewer).
    void set_mode(std::int32_t mode);
    /// Tells the panel which building is under the mouse for its window (none: the player status).
    void select_building_at_mouse(const Selection& before);
    /// The key "Plant all farm fields": the selected farm's field on the open ground it reaches.
    void plant_fields();
    /// Shift+U: the local player's blueprints of the city under the mouse are built.
    void build_blueprints();
    /// A click on one of the local player's blueprints opens its window; false if there is none.
    bool open_blueprint_at_mouse();
    /// G: closes the local player's gates to foreign soldiers, or opens them again.
    void toggle_gates();
    /// The pipette: the building at `spot` becomes the order; nothing changes if there is none.
    void pick_building(const BuildTool::Spot& spot);
    /// Closes the open pop-up of a build category, else lays the building in hand away (the
    /// original's right click). False if there was neither.
    bool cancel_build_step();
    /// A right click on the panel, or on the map with nothing to order: straight back to the
    /// player status, the general status page, from any mode, window or page of one. False if it
    /// was showing already (the click is an order then).
    bool back_to_status();
    /// Pages a window or the settings go back at most in one click (a guard against a loop).
    static constexpr int kMaxBackSteps = 8;
    /// Screen position of a world position in tiles.
    [[nodiscard]] std::pair<double, double> screen_of(double tx, double ty) const;
    /// World pixel of the zoom level shown under a screen point.
    [[nodiscard]] std::pair<std::int32_t, std::int32_t> world_pixel(double sx, double sy) const;
    /// Which buildings a pick looks for: the tile of island `island` and what stands on it.
    using BuildingFilter = std::function<bool(std::uint16_t island, const sim::SubTile& tile)>;
    /// The building under a screen point by its picture: the front-most tile whose visible pixel is
    /// there and that `wanted` accepts. Pictures it does not accept (ground, trees, roads, ...) do
    /// not hide what stands behind them. Where no accepted picture is hit (the graphics not loaded
    /// yet, a gap in a picture), the tile under the point if accepted, with the row of
    /// kBehindEverything.
    [[nodiscard]] std::optional<render::TileHit> building_tile_at(double sx, double sy,
                                                                  const BuildingFilter& wanted) const;
    /// The building with a window (`selectable`) whose picture is at (sx, sy).
    [[nodiscard]] std::optional<render::TileHit> selectable_at(double sx, double sy) const;
    static constexpr std::int32_t kBehindEverything = std::numeric_limits<std::int32_t>::min();
    /// Where a unit is drawn on screen: its box (x, y, w, h).
    [[nodiscard]] std::optional<std::array<double, 4>> unit_box(const ui::UnitRef& ref) const;
    /// Ships and land units whose picture lies in the rectangle (screen), with the part inside.
    [[nodiscard]] std::vector<ui::UnitCandidate> units_in(double x0, double y0, double x1, double y1) const;
    [[nodiscard]] std::vector<ui::UnitCandidate> without_carts(std::vector<ui::UnitCandidate> units) const;
    /// The unit under a screen point: the one whose visible pixel is there, unless a map tile is
    /// drawn over it; zoomed out, else a small one near it, the local player's first.
    [[nodiscard]] std::optional<ui::UnitRef> unit_at(double sx, double sy) const;
    /// The unit a click at (sx, sy) selects: the one there; with the controller, over nothing else to
    /// click, also the nearest close by.
    [[nodiscard]] std::optional<ui::UnitRef> click_unit_at(double sx, double sy) const;
    /// The sunk ship whose wreck lies under a screen point (one the local player sees), by Ship::id.
    [[nodiscard]] std::optional<std::uint32_t> wreck_at(double sx, double sy) const;
    /// The editor's map clicked at the mouse: a unit, a building, an island or the sea.
    void editor_pick_at_mouse();
    /// A key for the cheats' number line or a cheat (cheat_console.hpp); whether it took it.
    bool cheat_key(int pressed, int scancode, std::uint16_t mod);
    /// Left button released on the map (no tool): a click or the end of a rectangle.
    void map_left_up(double x, double y, std::uint16_t mod, int clicks);
    /// An order of the selection to the screen point (right button; the left one with the
    /// original's mouse); `queue` with Shift, `on_object` with Ctrl (a tree or field is shot down).
    /// `attack_move`: onto free ground the units go fighting on the way, as with F first; a Kontor at
    /// war is attacked, also one to trade at.
    void map_order(double x, double y, bool queue, bool on_object = false, bool attack_move = false);
    /// The controller's A on a Kontor the only ship selected may trade or exchange goods at: opens that
    /// there, or sends the ship. False if it is something else.
    bool pad_visit_kontor(double x, double y, bool queue);
    /// Own units are selected, ready for orders.
    [[nodiscard]] bool commanding() const { return !m_units.empty() && m_units.owner(world()) == local(); }
    /// An order of the selection to a world position (the minimap).
    void order_to_tile(double tx, double ty, bool queue);
    /// Escape or the right button (original mouse): out of a pick, back a page, deselect.
    /// An event in place: a finger's press beside a button already counts for it.
    void dispatch(const SDL_Event& event);
    /// spot_at_mouse() without what is held: the tile at the pointer.
    [[nodiscard]] std::optional<BuildTool::Spot> pointed_spot() const;
    /// The spot of a world tile, nullopt over the sea and where the player has not explored the map.
    [[nodiscard]] std::optional<BuildTool::Spot> spot_of(render::TilePos tile) const;
    [[nodiscard]] std::optional<render::TilePos> tool_tile_at_mouse() const;
    /// A finger pressed on the map with something held: true if it takes that along (m_grab), false
    /// if it begins anew there.
    bool grab_held();
    /// Gives the order for what the tool shows at `spot` (the button let go, or confirmed).
    void finish_tool(const BuildTool::Spot& spot);
    [[nodiscard]] bool queues() const noexcept;
    /// Escape: the last thing begun is undone; false if there was nothing to undo.
    bool cancel_action();
    /// The orders as submit_orders() gives them, `ask` first if they cannot be taken back.
    void submit(std::vector<sim::Command> orders, bool sound, bool ask);

    [[nodiscard]] const sim::World& world() const noexcept { return m_state->world; }
    [[nodiscard]] const sim::Simulation& simulation() const noexcept { return m_state->simulation; }
    [[nodiscard]] sim::PlayerId local() const noexcept { return m_local_player; }

    // The viewer's parts (Parts).
    Host& m_host;
    const assets::BuildingTable& m_buildings;
    const assets::FigureTable& m_figures;
    const std::unique_ptr<GameState>& m_state;
    const sim::PlayerId& m_local_player;
    render::Camera& m_camera;
    BuildTool& m_tool;
    CommandSink& m_commands;
    GameSound& m_sound;
    annokit::platform::Window& m_window;
    Hud* m_hud;
    bool m_confirm;
    bool m_original_mouse = false;    ///< set_original_mouse
    bool m_click_roads = false;       ///< set_click_roads
    bool m_quick_build_hold = true;   ///< set_quick_build_hold
    bool m_right_hold = false;        ///< the right button went down on the map: held still, the quick build menu opens
    bool m_quick_build_held = false;  ///< the quick build menu opened by the right button, still held
    bool m_quick_build_pad = false;   ///< the quick build menu opened by the controller
    bool m_free_zoom = true;          ///< set_free_zoom
    double m_pad_zoom_rest = 0.0;     ///< pad_zoom: notches of a step not full yet
    std::filesystem::path m_keys_file;
    std::filesystem::path m_keys_path;  ///< the key settings file read (or written) at the start

    ui::KeyBindings m_keys;
    std::filesystem::path m_pad_path;  ///< pad.cfg beside the key settings file
    std::vector<PadBinding> m_pad = default_pad_bindings();
    std::uint32_t m_pad_revision = 0;
    PadStyle m_pad_style = PadStyle::Xbox;
    bool m_pad_mouse = false;      ///< set_pad_mouse
    bool m_pad_points = false;     ///< set_pad_points
    bool m_finger_points = false;  ///< of them a finger, not the controller
    bool m_pad_used = false;       ///< a controller's button came after the keyboard's last key
    PadWheel m_pad_wheel;          ///< the right stick over a menu or a window
    bool m_pad_click = false;      ///< the controller clicked while its keyboard on the screen was hidden
    void save_pad_settings() const;
    ui::UnitSelection m_units;  ///< the selected ships or land units
    CheatConsole m_cheats;
    Pick m_pick = Pick::None;
    LeftPress m_press;  ///< the left button pressed on the map
    MapDrag m_drag;     ///< the map dragged with the right or middle button
    GroupKey m_group_key;
    std::optional<std::size_t> m_last_city;            ///< the city the key N went to last (World::cities())
    std::size_t m_formation = 0;                       ///< the next formation of the F key
    std::vector<sim::Command> m_pending_orders;        ///< waiting for the answer to a question
    mutable std::vector<render::TileHit> m_tile_hits;  ///< working memory of picks
    double m_mouse_x = 0.0;                            ///< in output pixels
    double m_mouse_y = 0.0;
    bool m_left_down = false;     ///< the left mouse button, for the frame's buttons
    bool m_right_stroke = false;  ///< the editor's right button draws a stroke (land and water swapped)
    bool m_editor = false;        ///< the editor runs (set_editor)
    /// The speed the last + or - asked for and when: in a multiplayer game the order comes back
    /// from the host a moment later, and a second press meanwhile goes on from the speed asked.
    std::uint32_t m_asked_speed = 0;
    std::uint64_t m_asked_speed_ms = 0;
    /// The speed a press of + or - goes on from: the one asked for a moment ago, else the game's.
    [[nodiscard]] std::uint32_t speed_base();
    float m_wheel_rest = 0.0F;              ///< wheel notches begun (touchpads) the goods window did not scroll yet
    std::int32_t m_keyboard_wait = 0;       ///< frames until the phone's keyboard opens anyway; 0: not waiting
    std::optional<ui::Rect> m_keyboard_at;  ///< the text it was opened for
    bool m_text_input = false;              ///< the platform's text input is on (a name is typed)
    /// The finger that carries what is held: where it took it, and where that was then.
    struct Grab {
        render::TilePos finger;
        render::TilePos held;
    };
    std::optional<Grab> m_grab;
    /// The tick built a single building: the next one waits beside it, where it can be built.
    void propose_next(const BuildTool::Spot& placed, const std::vector<BuildTool::Spot>& spots);
    std::optional<BuildTool::Spot> m_line_end;  ///< where the finger that drags a road was on its island last
    std::optional<BuildTool::Spot> m_row;       ///< the building the tick built last
    bool m_proposed = false;                    ///< the held one was put there by propose_next(), not by the player
    std::optional<std::pair<float, float>> m_finger;  ///< where the finger pressing the left button is
    bool m_finger_inside = false;                     ///< it was away from the edges since it was put down
    float m_snap_x = 0.0F;  ///< from the finger to the button its press counts for, until let go
    float m_snap_y = 0.0F;
    bool m_finger_up = false;  ///< the pointer is a finger that is not on the map now: nothing hangs at it
    bool m_queue = false;      ///< orders are added to those before, as with Shift (the button for fingers)
    ui::Rect m_typing_area;    ///< the field the platform was told of
};

}  // namespace o1602::app
