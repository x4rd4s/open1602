// SPDX-License-Identifier: GPL-3.0-or-later
//
// What a gamepad does in the game (Steam Deck, controllers on the PC): the left stick moves the
// mouse pointer, the right stick scrolls the map, the buttons click or press the keys of
// ui::KeyBindings, so everything a key or a click can do, a button can do the same way. Needs no
// platform, so that the tests have it; GamepadInput feeds it SDL's gamepad events.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "o1602/ui/key_bindings.hpp"
#include "o1602/ui/panel.hpp"

namespace o1602::app {

/// A button by its printed label, not its place: A confirms on every controller, also on those
/// that print it on the right (Nintendo). PlayStation's cross, circle, square and triangle count
/// as A, B, X and Y. The triggers count as buttons once pulled halfway.
enum class PadButton : std::uint8_t {
    A,
    B,
    X,
    Y,
    Back,
    Start,
    LeftStick,
    RightStick,
    LeftShoulder,
    RightShoulder,
    LeftTrigger,
    RightTrigger,
    DpadUp,
    DpadDown,
    DpadLeft,
    DpadRight,
};
inline constexpr std::size_t kPadButtons = 16;

/// What a button does: a mouse button (held as long as the button), Shift (held as long), the key of
/// an action, the pointer to the next button of a window in the D-pad's direction, or the pointer a
/// tile on over the map that way.
enum class PadDoes : std::uint8_t { LeftClick, RightClick, Shift, Key, Navigate, TileStep };

enum class PadDirection : std::uint8_t { Up, Down, Left, Right };

/// What the controller works on now: the map, the open quick build menu, the icons of the pop-up it
/// opened, or a menu or a window that takes the input.
enum class PadPlace : std::uint8_t { Map, Ring, Popup, Window };

/// A button's meaning in a context (ui::KeyContext::General applies where no other does), with
/// Shift held (`shift`, the left shoulder) or without.
struct PadBinding {
    PadButton button = PadButton::A;
    PadDoes does = PadDoes::Key;
    ui::KeyAction action = ui::KeyAction::Cancel;
    ui::KeyContext context = ui::KeyContext::General;
    bool shift = false;
    friend bool operator==(const PadBinding&, const PadBinding&) = default;
};

/// The keyboard and mouse id of the key and click events the controller sends, to tell them from a
/// real keyboard's (which X11 sends with id 0) and a real mouse's.
inline constexpr std::uint32_t kPadDeviceId = 0x0160'2000U;

/// The default buttons (docs/architecture/0010-controls-and-interface.md, "Gamepad").
[[nodiscard]] const std::vector<PadBinding>& default_pad_bindings();

/// Whether the player may give a button (with LB held: `shift`) to an action: not LB held, which is
/// Shift, nor LB with the D-pad, which moves between the buttons of a window. LB with `shift` is LB
/// tapped alone (pressed and let go without another button, within half a second).
[[nodiscard]] bool pad_assignable(PadButton button, bool shift) noexcept;
/// Whether two bindings are the same row of the window of the keys: an action (or a click) in a
/// context. Shift and the D-pad's steps are no row (they keep their buttons).
[[nodiscard]] bool pad_same_row(const PadBinding& a, const PadBinding& b) noexcept;
/// Gives `binding` its button in its context, after the bindings of `bindings`; the one that had the
/// button there (with Shift or not alike) is gone and returned.
std::optional<PadBinding> pad_bind(std::vector<PadBinding>& bindings, const PadBinding& binding);
/// Takes every button from a row (`row` names it: context, does, action).
void pad_unbind(std::vector<PadBinding>& bindings, const PadBinding& row);

/// The settings file of the buttons (pad.cfg beside keys.cfg, UTF-8): one line per row whose
/// buttons differ from `defaults`, "context action = buttons" ("general zoom_in = rt",
/// "general rotate_view_left = lb+rb", "general left_click = a", "= none": no button), "#" starts a
/// comment. Rows not in the file keep their defaults.
[[nodiscard]] std::string write_pad_changes(const std::vector<PadBinding>& bindings,
                                            const std::vector<PadBinding>& defaults);
/// Applies a settings file over `bindings`; returns what it could not read (line by line).
std::vector<std::string> read_pad_text(std::string_view text, std::vector<PadBinding>& bindings);

/// The way a controller prints its buttons: their names in the key overview and the window of the
/// keys follow the controller in hand.
enum class PadStyle : std::uint8_t { Xbox, PlayStation, Nintendo, SteamDeck };
/// A button's name as printed on controllers of `style` ("RB", "R1", "R"), in the player's language.
[[nodiscard]] std::string pad_button_name(PadButton button, PadStyle style);
/// A button with LB held or not ("LB+RB").
[[nodiscard]] std::string pad_chord_name(PadButton button, bool shift, PadStyle style);

/// What a button change asks of the platform layer.
struct PadOutput {
    /// Captured: a button pressed while the window of the keys waits for one (capture()).
    /// QuickBuildUp: picks what is aimed at in the quick build menu (its button let go, or A). Tab: the window's next
    /// tab to the `direction` (Left or Right). Turn: a zoom button in a window, its next value that way
    /// (zooming in: Right).
    enum class Kind : std::uint8_t {
        MouseDown,
        MouseUp,
        ShiftDown,
        ShiftUp,
        Key,
        Navigate,
        Tab,
        Turn,
        Captured,
        QuickBuildUp
    };
    Kind kind = Kind::Key;
    bool right = false;                            ///< MouseDown, MouseUp: the right button
    std::uint8_t clicks = 1;                       ///< MouseDown: 2 for a double click
    ui::KeyAction action = ui::KeyAction::Cancel;  ///< Key
    PadDirection direction = PadDirection::Up;     ///< Navigate, Tab, Turn
    PadButton button = PadButton::A;               ///< Captured
    bool shift = false;                            ///< Captured: with Shift (LB) held
};

/// The pointer's move in whole pixels and the map's scrolling (each -1..1) of a frame.
struct PadMotion {
    std::int32_t pointer_dx = 0;
    std::int32_t pointer_dy = 0;
    double scroll_x = 0.0;
    double scroll_y = 0.0;
    /// The quick build menu opens: its button is down, or the build menu's was held long enough.
    bool quick_build = false;
    /// While it is open the left stick aims in it (each -1..1, past the dead zone) and the pointer stays.
    bool aiming = false;
    double aim_x = 0.0;
    double aim_y = 0.0;
    /// Notches of the mouse wheel to zoom by (negative: in) while a zoom button is held.
    double zoom = 0.0;
    /// In a window and a pop-up the left stick steps from button to button instead of moving the
    /// pointer; with a click held it moves the pointer there too (a slider's knob).
    std::optional<PadDirection> step;
    /// The D-pad moves the pointer a tile on over the map.
    std::optional<PadDirection> tile_step;
};

/// How long the build menu's button is held before the quick build menu opens. The quick build menu's
/// own button let go sooner, with the stick at rest, leaves it open.
inline constexpr std::uint32_t kQuickBuildHoldMs = 250;
/// A zoom button held zooms evenly, by this many notches of the mouse wheel a second; let go sooner,
/// it still zooms by the step of a zoom key.
inline constexpr double kPadZoomPerSecond = 10.0;
inline constexpr double kPadZoomStep = 2.0;
/// The left stick held tilted and the D-pad over the map step again after the first time, then
/// every second one.
inline constexpr std::uint32_t kStickRepeatFirstMs = 400;
inline constexpr std::uint32_t kStickRepeatMs = 150;

class GamepadMapper {
public:
    explicit GamepadMapper(std::vector<PadBinding> bindings = default_pad_bindings());

    /// The player's buttons (the window of the keys changed them). Held buttons let go of what
    /// they held as before.
    void set_bindings(std::vector<PadBinding> bindings) { m_bindings = std::move(bindings); }
    /// While on, a button pressed (other than Shift) does nothing but come back as Captured: the
    /// window of the keys waits for it.
    void capture(bool on) noexcept { m_capture = on; }

    /// The controller as a mouse (DisplaySettings::pad_mouse): the left stick moves the pointer in windows
    /// too, and the quick build menu opens as by its key instead of taking the stick. The D-pad still
    /// steps between the buttons of a window.
    void set_mouse(bool on) noexcept { m_mouse = on; }

    /// A button went down or up at `now_ms` while the game is in `context`. A button's release
    /// lets go of what its press held (a mouse button, Shift), whatever the context is by then. In
    /// a window and in a pop-up (`place`) the D-pad moves between the buttons; in a window RB and LB
    /// tapped turn its tabs. Outside of a window the build menu's button (ui::KeyAction::ModeBuild)
    /// answers its release: let go at once it opens the build menu, held it opened the quick build
    /// menu (frame()). The quick build menu's button opens it at once; let go it picks, unless it was
    /// only tapped: then the menu stays, and A or the button again picks.
    [[nodiscard]] std::vector<PadOutput> button(PadButton button, bool down, ui::KeyContext context,
                                                std::uint64_t now_ms, PadPlace place = PadPlace::Map);
    /// A stick's position (each axis -1..1, down and right positive).
    void stick(bool right, double x, double y) noexcept;
    /// A trigger's position (0..1): a button once pulled more than half, let go below a third.
    [[nodiscard]] std::vector<PadOutput> trigger(bool right, double value, ui::KeyContext context, std::uint64_t now_ms,
                                                 PadPlace place = PadPlace::Map);
    /// The motion of a frame of `delta_ms` on a screen `screen_height` pixels high: at full tilt the
    /// pointer crosses the screen's height in about a second; the fraction of a pixel is kept for
    /// the next frame.
    [[nodiscard]] PadMotion frame(std::uint32_t delta_ms, std::int32_t screen_height,
                                  PadPlace place = PadPlace::Map) noexcept;
    /// Whether a button holds a mouse button now.
    [[nodiscard]] bool clicking() const noexcept;
    /// The controller is gone: everything it held is let go.
    [[nodiscard]] std::vector<PadOutput> release_all();
    /// LB let go within this time, with no other button meanwhile, is a tap: its own action.
    static constexpr std::uint64_t kTapMs = 500;

    /// The binding a button has in `context` with or without Shift: the context's own first, then
    /// the general one; with Shift and no binding for it, the one without.
    [[nodiscard]] std::optional<PadBinding> find(PadButton button, ui::KeyContext context, bool shift) const;
    [[nodiscard]] const std::vector<PadBinding>& bindings() const noexcept { return m_bindings; }

private:
    std::vector<PadBinding> m_bindings;
    /// What each held button did at its press, to be let go at its release.
    std::array<std::optional<PadDoes>, kPadButtons> m_held{};
    std::array<bool, 2> m_trigger_down{};
    std::array<double, 4> m_stick{};  ///< left x, y, right x, y
    double m_rest_x = 0.0;            ///< the fraction of a pixel not moved yet
    double m_rest_y = 0.0;
    std::uint64_t m_last_click_ms = 0;
    bool m_last_click_right = false;
    std::uint8_t m_clicks = 0;
    std::int32_t m_shift_held = 0;  ///< buttons holding Shift
    bool m_capture = false;
    bool m_mouse = false;             ///< set_mouse
    bool m_shift_tap = false;         ///< Shift pressed, nothing else since: its release may be a tap
    std::uint64_t m_shift_since = 0;  ///< when Shift was pressed
    /// The step of the left stick in a window in this frame, if it is due.
    std::optional<PadDirection> stick_step(double x, double y, std::uint32_t delta_ms) noexcept;

    std::optional<PadButton> m_zoom_button;  ///< the zoom button held
    double m_zoom_sign = 0.0;                ///< its direction: -1 in, +1 out
    double m_zoom_done = 0.0;                ///< notches zoomed since its press
    double m_zoom_rest = 0.0;                ///< of a step let go early, for the next frame
    /// The left stick in a window: tilted since before it opened (it must come back first), the
    /// direction it stepped in and the time until it steps again.
    bool m_stick_used = true;
    std::optional<PadDirection> m_stick_direction;
    std::uint32_t m_stick_wait_ms = 0;
    std::optional<PadButton> m_tile_button;  ///< the D-pad's button that steps, over the map or in a window
    std::uint32_t m_tile_wait_ms = 0;        ///< until its next step
    bool m_tile_due = false;                 ///< its first step, also when it is let go before the frame
    PadDirection m_tile_direction = PadDirection::Up;
    /// The build menu's button held: its binding, how long, and whether the quick build menu opened.
    std::optional<PadBinding> m_build_held;
    std::uint32_t m_build_held_ms = 0;
    bool m_quick_build = false;
};

/// Where the D-pad sends the pointer at (x, y): the middle of the next target in `direction` from the
/// one under the pointer. Up and down the next row counts, then the target there least to the side;
/// left and right the same row first, then anything that way. Nothing when there is none.
/// `sideways`: left and right step here too, so up and down do not go over into a column beside.
[[nodiscard]] std::optional<std::pair<std::int32_t, std::int32_t>> pad_navigate(std::int32_t x, std::int32_t y,
                                                                                PadDirection direction,
                                                                                const std::vector<ui::Rect>& targets,
                                                                                bool sideways = true);

/// The middle of the target nearest to (x, y), for a pointer whose own is gone. Nothing without targets.
[[nodiscard]] std::optional<std::pair<std::int32_t, std::int32_t>> pad_nearest(std::int32_t x, std::int32_t y,
                                                                               const std::vector<ui::Rect>& targets);

/// Where the pointer stood in the menus and windows the controller went through, each named by a
/// number (Hud::window_id): back in one, the pointer goes back to its button there.
class PadTrail {
public:
    using Point = std::pair<double, double>;
    /// The window (0: the map) in this frame, and the pointer before it changed.
    struct Change {
        bool opened = false;        ///< a new one: the pointer goes to its first button
        std::optional<Point> back;  ///< back in one left before: the pointer stood here
    };
    [[nodiscard]] Change enter(std::uint32_t window, Point pointer);

private:
    std::vector<std::pair<std::uint32_t, Point>> m_windows{{0U, Point{}}};  ///< the last one is open
};

/// The right stick over a menu or a window: a mouse wheel for its lists. At full tilt about eight
/// notches a second; the part of a notch is kept for the next frame.
class PadWheel {
public:
    /// The notches of a frame of `delta_ms` with the stick at `y` (-1..1, down positive, past the
    /// dead zone): down scrolls down, as the wheel turned towards the player (negative notches).
    [[nodiscard]] std::int32_t step(double y, std::uint32_t delta_ms) noexcept;

private:
    double m_rest = 0.0;
};

/// A stick's position past the dead zone (a radius of 0.15), scaled back to 0..1.
[[nodiscard]] std::pair<double, double> pad_dead_zone(double x, double y) noexcept;

}  // namespace o1602::app
