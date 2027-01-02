// SPDX-License-Identifier: GPL-3.0-or-later
#include "gamepad_input.hpp"

#include <algorithm>
#include <cstdio>
#include <optional>
#include <utility>

#include "map_input.hpp"
#include "touch_input.hpp"

#include "o1602/ui/pointer_targets.hpp"

namespace o1602::app {

namespace {

/// A face button by its label (A confirms also where it is printed on the right), the others by
/// their place.
std::optional<PadButton> pad_button(SDL_Gamepad* pad, SDL_GamepadButton button) {
    switch (button) {
        case SDL_GAMEPAD_BUTTON_SOUTH:
        case SDL_GAMEPAD_BUTTON_EAST:
        case SDL_GAMEPAD_BUTTON_WEST:
        case SDL_GAMEPAD_BUTTON_NORTH:
            switch (SDL_GetGamepadButtonLabel(pad, button)) {
                case SDL_GAMEPAD_BUTTON_LABEL_A:
                case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
                    return PadButton::A;
                case SDL_GAMEPAD_BUTTON_LABEL_B:
                case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE:
                    return PadButton::B;
                case SDL_GAMEPAD_BUTTON_LABEL_X:
                case SDL_GAMEPAD_BUTTON_LABEL_SQUARE:
                    return PadButton::X;
                case SDL_GAMEPAD_BUTTON_LABEL_Y:
                case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
                    return PadButton::Y;
                case SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN:
                    break;
            }
            // No label known: where an Xbox controller has them.
            return button == SDL_GAMEPAD_BUTTON_SOUTH  ? PadButton::A
                   : button == SDL_GAMEPAD_BUTTON_EAST ? PadButton::B
                   : button == SDL_GAMEPAD_BUTTON_WEST ? PadButton::X
                                                       : PadButton::Y;
        case SDL_GAMEPAD_BUTTON_BACK:
            return PadButton::Back;
        case SDL_GAMEPAD_BUTTON_START:
            return PadButton::Start;
        case SDL_GAMEPAD_BUTTON_LEFT_STICK:
            return PadButton::LeftStick;
        case SDL_GAMEPAD_BUTTON_RIGHT_STICK:
            return PadButton::RightStick;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
            return PadButton::LeftShoulder;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
            return PadButton::RightShoulder;
        case SDL_GAMEPAD_BUTTON_DPAD_UP:
            return PadButton::DpadUp;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
            return PadButton::DpadDown;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
            return PadButton::DpadLeft;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
            return PadButton::DpadRight;
        default:
            return std::nullopt;  // the guide button, paddles, touchpads: nothing
    }
}

/// Running on a Steam Deck (Steam tells it).
bool on_steam_deck() {
    const char* deck = SDL_getenv("SteamDeck");
    return deck != nullptr && SDL_strcmp(deck, "1") == 0;
}

/// How the controller prints its buttons; a Steam Deck is an Xbox controller to SDL.
PadStyle pad_style(SDL_Gamepad* pad) {
    switch (SDL_GetGamepadType(pad)) {
        case SDL_GAMEPAD_TYPE_PS3:
        case SDL_GAMEPAD_TYPE_PS4:
        case SDL_GAMEPAD_TYPE_PS5:
            return PadStyle::PlayStation;
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
            return PadStyle::Nintendo;
        default:
            break;
    }
    return on_steam_deck() ? PadStyle::SteamDeck : PadStyle::Xbox;
}

double axis_value(Sint16 v) {
    return std::clamp(static_cast<double>(v) / 32767.0, -1.0, 1.0);
}

std::uint64_t now_ms() {
    return SDL_GetTicks();
}

/// A move of the mouse this soon after the controller moved the pointer is that move.
constexpr std::uint64_t kWarpEchoMs = 250;
/// A window that opened is drawn, and sees the mouse, before its buttons are known.
constexpr std::int32_t kFramesToOpen = 3;

}  // namespace

GamepadInput::GamepadInput() : m_ready(SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
    if (!m_ready) {
        std::fprintf(stderr, "warning: no gamepads: %s\n", SDL_GetError());
    }
    m_navigate_event = SDL_RegisterEvents(2);
}

GamepadInput::~GamepadInput() {
    for (SDL_Gamepad* pad : m_pads) {
        SDL_CloseGamepad(pad);
    }
    if (m_virtual != nullptr) {
        const SDL_JoystickID id = SDL_GetJoystickID(m_virtual);
        SDL_CloseJoystick(m_virtual);
        SDL_DetachVirtualJoystick(id);
    }
    if (m_ready) {
        SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    }
}

bool GamepadInput::controller() const {
    return !m_pads.empty() || on_steam_deck();
}

bool GamepadInput::handle(const SDL_Event& event, MapInput& input, SDL_Window* window) {
    if (m_navigate_event != 0 && event.type == m_navigate_event) {
        navigate(static_cast<PadDirection>(event.user.code), input, window);
        return true;
    }
    if (m_navigate_event != 0 && event.type == m_navigate_event + 1) {
        const bool forward = static_cast<PadDirection>(event.user.code) == PadDirection::Right;
        if (const MapInput::PadTurned turned = input.pad_turn_group(forward); !turned.done) {
            if (const auto tab = ui::next_pointer_tab(forward)) {
                drag(*tab, *tab, window);
            }
        } else if (turned.to) {
            warp(turned.to->first, turned.to->second, window);
        }
        return true;
    }
    switch (event.type) {
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            // SDL tells of no button let go while another window has the focus.
            apply(m_mapper.release_all(), input, window);
            return false;
        case SDL_EVENT_MOUSE_MOTION:
            // The controller's own moves come back as the mouse's, some a little later.
            if (event.motion.which != kPadDeviceId && now_ms() > m_warped_ms + kWarpEchoMs) {
                m_points = false;
            }
            return false;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            m_points = event.button.which == kPadDeviceId;
            m_menu_started = m_menu_started || !m_points;
            // A finger is as inexact as the controller's pointer, and has no right button at hand either.
            // Only the controller's way through a window needs the button it is at marked.
            input.set_pad_points(m_points || from_finger(event.button.which), from_finger(event.button.which));
            return false;
        case SDL_EVENT_GAMEPAD_ADDED:
            if (std::any_of(m_pads.begin(), m_pads.end(),
                            [&](SDL_Gamepad* pad) { return SDL_GetGamepadID(pad) == event.gdevice.which; })) {
                return true;  // the scripted controller, opened when it was attached
            }
            if (SDL_Gamepad* pad = SDL_OpenGamepad(event.gdevice.which)) {
                std::fprintf(stderr, "gamepad connected: %s\n", SDL_GetGamepadName(pad));
                m_pads.push_back(pad);
            } else {
                std::fprintf(stderr, "warning: a gamepad could not be opened: %s\n", SDL_GetError());
            }
            return true;
        case SDL_EVENT_GAMEPAD_REMOVED: {
            const auto gone = std::find_if(m_pads.begin(), m_pads.end(), [&](SDL_Gamepad* pad) {
                return SDL_GetGamepadID(pad) == event.gdevice.which;
            });
            if (gone != m_pads.end()) {
                SDL_CloseGamepad(*gone);
                m_pads.erase(gone);
                std::fprintf(stderr, "gamepad disconnected\n");
            }
            apply(m_mapper.release_all(), input, window);  // no button stays held, whose ever it was
            return true;
        }
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP: {
            SDL_Gamepad* pad = SDL_GetGamepadFromID(event.gbutton.which);
            const auto button =
                pad ? pad_button(pad, static_cast<SDL_GamepadButton>(event.gbutton.button)) : std::nullopt;
            if (button) {
                if (event.gbutton.down) {
                    input.pad_used(pad_style(pad));
                    m_points = true;
                    input.set_pad_points(true);  // a page of the side panel takes this press already
                }
                sync(input);
                apply(m_mapper.button(*button, event.gbutton.down, input.key_context(), now_ms(), input.pad_place()),
                      input, window);
            }
            return true;
        }
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
            SDL_Gamepad* pad = SDL_GetGamepadFromID(event.gaxis.which);
            if (pad == nullptr) {
                return true;
            }
            const auto axis = [&](SDL_GamepadAxis a) { return axis_value(SDL_GetGamepadAxis(pad, a)); };
            switch (event.gaxis.axis) {
                case SDL_GAMEPAD_AXIS_LEFTX:
                case SDL_GAMEPAD_AXIS_LEFTY:
                    m_mapper.stick(false, axis(SDL_GAMEPAD_AXIS_LEFTX), axis(SDL_GAMEPAD_AXIS_LEFTY));
                    break;
                case SDL_GAMEPAD_AXIS_RIGHTX:
                case SDL_GAMEPAD_AXIS_RIGHTY:
                    m_mapper.stick(true, axis(SDL_GAMEPAD_AXIS_RIGHTX), axis(SDL_GAMEPAD_AXIS_RIGHTY));
                    break;
                case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
                case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: {
                    const bool right = event.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
                    if (axis_value(event.gaxis.value) > 0.5 && !m_points) {
                        m_points = true;  // as a button
                        input.set_pad_points(true);
                    }
                    sync(input);
                    apply(m_mapper.trigger(right, axis_value(event.gaxis.value), input.key_context(), now_ms(),
                                           input.pad_place()),
                          input, window);
                    break;
                }
                default:
                    break;
            }
            return true;
        }
        case SDL_EVENT_GAMEPAD_REMAPPED:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
        case SDL_EVENT_GAMEPAD_SENSOR_UPDATE:
        case SDL_EVENT_GAMEPAD_UPDATE_COMPLETE:
        case SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED:
            return true;
        default:
            return false;
    }
}

void GamepadInput::frame(std::uint32_t delta_ms, MapInput& input, SDL_Window* window) {
    if (m_pads.empty()) {
        return;
    }
    int w = 0;
    int h = 0;
    SDL_GetWindowSize(window, &w, &h);
    if (w <= 0 || h <= 0) {
        return;  // minimised: there is nowhere to point at
    }
    const bool mouse = input.pad_mouse();
    m_mapper.set_mouse(mouse);
    m_menu_started = m_menu_started || mouse;
    if (!m_menu_started && input.in_menu() && SDL_GetKeyboardFocus() == window) {
        // The first menu starts on its first button, wherever the pointer lies that nobody moved there.
        m_menu_started = true;
        m_points = true;
        m_pointed = true;
        m_first_in = kFramesToOpen;
    }
    const PadPlace place = input.pad_place();
    if (mouse) {
        // The pointer stays where the stick left it. The windows are still followed, so that it does not
        // jump when the controls are switched back in one.
        (void)m_trail.enter(input.pad_window(), pointer(window));
        m_place = place;
        m_pointed = m_points;
        m_first_in = 0;
        m_drop_step = false;
    } else {
        follow_windows(input, window);
    }
    // In a window without buttons the stick moves the pointer as over the map.
    const bool no_buttons = place == PadPlace::Window && ui::pointer_targets().empty();
    const PadMotion m = m_mapper.frame(delta_ms, h, no_buttons ? PadPlace::Map : place);
    m_points = m_points || m.aiming || m.step || m.tile_step || m.pointer_dx != 0 || m.pointer_dy != 0;
    input.set_pad_points(m_points);
    if (m_points && (place == PadPlace::Window || place == PadPlace::Popup)) {
        push_motion(window);  // what a click changed in the window: its buttons now
    }
    input.pad_zoom(m.zoom);
    if (m.quick_build) {
        input.pad_quick_build(true);
    }
    if (m.aiming) {
        input.pad_quick_build_aim(m.aim_x, m.aim_y);
    }
    if (m.step) {
        PadOutput step{PadOutput::Kind::Navigate};
        step.direction = *m.step;
        apply({step}, input, window);
    }
    if (m.tile_step) {
        if (const auto to = input.pad_tile_step(*m.tile_step)) {
            warp(to->first, to->second, window);
        }
    }
    if ((m.pointer_dx != 0 || m.pointer_dy != 0) && SDL_GetKeyboardFocus() == window) {
        float x = 0.0F;
        float y = 0.0F;
        SDL_GetMouseState(&x, &y);
        m_warped_ms = now_ms();
        SDL_WarpMouseInWindow(window, std::clamp(x + static_cast<float>(m.pointer_dx), 0.0F, static_cast<float>(w - 1)),
                              std::clamp(y + static_cast<float>(m.pointer_dy), 0.0F, static_cast<float>(h - 1)));
    }
    input.scroll_with_pad(m.scroll_x, m.scroll_y, delta_ms);
}

SDL_Joystick* GamepadInput::virtual_pad() {
    if (m_virtual != nullptr || !m_ready) {
        return m_virtual;
    }
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Open1602 scripted controller";
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    m_virtual = id != 0 ? SDL_OpenJoystick(id) : nullptr;
    // Opened as a gamepad at once: its first button would be lost before SDL's "added" event.
    SDL_Gamepad* pad = m_virtual != nullptr ? SDL_OpenGamepad(id) : nullptr;
    if (pad == nullptr) {
        std::fprintf(stderr, "warning: no virtual controller for --input: %s\n", SDL_GetError());
        return m_virtual;
    }
    m_pads.push_back(pad);
    return m_virtual;
}

void GamepadInput::script_button(std::int32_t button, bool down) {
    if (SDL_Joystick* pad = virtual_pad()) {
        (void)SDL_SetJoystickVirtualButton(pad, button, down);
    }
}

void GamepadInput::script_axis(std::int32_t axis, std::int16_t value) {
    if (SDL_Joystick* pad = virtual_pad()) {
        (void)SDL_SetJoystickVirtualAxis(pad, axis, value);
    }
}

void GamepadInput::navigate(PadDirection direction, MapInput& input, SDL_Window* window) {
    const auto [px, py] = pointer(window);
    const auto x = static_cast<std::int32_t>(px);
    const auto y = static_cast<std::int32_t>(py);
    if (std::exchange(m_drop_step, false) ||
        (!m_pointed && m_place == PadPlace::Window && !ui::pointer_target_at(x, y, ui::pointer_targets()))) {
        return;  // follow_windows() goes to the window's first button
    }
    if (direction == PadDirection::Left || direction == PadDirection::Right) {
        if (const auto to = ui::pointer_step_at(x, y, direction == PadDirection::Right)) {
            if (*to != Place{x, y}) {
                drag({x, y}, *to, window);  // a slider's knob
            }
            return;
        }
    } else if (const auto to = input.pad_step(direction == PadDirection::Down)) {
        warp(to->first, to->second, window);
        return;
    }
    if (const auto to = pad_navigate(x, y, direction, ui::pointer_targets(), !input.pad_in_panel())) {
        warp(to->first, to->second, window);
    }
}

void GamepadInput::warp(double x, double y, SDL_Window* window) {
    // The windows' places are in output pixels (as the mouse's events reach them), the pointer is
    // warped in window coordinates.
    const double density = std::max(static_cast<double>(SDL_GetWindowPixelDensity(window)), 0.01);
    m_warped_ms = now_ms();
    SDL_WarpMouseInWindow(window, static_cast<float>(x / density), static_cast<float>(y / density));
}

std::pair<double, double> GamepadInput::pointer(SDL_Window* window) {
    const double density = std::max(static_cast<double>(SDL_GetWindowPixelDensity(window)), 0.01);
    float x = 0.0F;
    float y = 0.0F;
    SDL_GetMouseState(&x, &y);
    return {static_cast<double>(x) * density, static_cast<double>(y) * density};
}

void GamepadInput::push_motion(SDL_Window* window) {
    SDL_Event e{};
    e.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.timestamp = SDL_GetTicksNS();
    e.motion.windowID = SDL_GetWindowID(window);
    e.motion.which = kPadDeviceId;
    SDL_GetMouseState(&e.motion.x, &e.motion.y);
    SDL_PushEvent(&e);
}

void GamepadInput::follow_windows(const MapInput& input, SDL_Window* window) {
    m_drop_step = false;
    const PadTrail::Change change = m_trail.enter(input.pad_window(), pointer(window));
    if (change.opened || change.back) {
        push_motion(window);
        m_first_in = change.opened ? kFramesToOpen : 0;
    }
    const bool popup_closed = m_place == PadPlace::Popup && input.pad_place() == PadPlace::Map;
    m_place = input.pad_place();
    if (!m_points || SDL_GetKeyboardFocus() != window) {
        m_pointed = false;
        m_first_in = 0;  // the mouse stays where the player put it
        return;
    }
    if (!std::exchange(m_pointed, true) && input.pad_place() == PadPlace::Window && m_first_in == 0 && !change.back) {
        // The controller takes over from the mouse: with the pointer on no button, from the first one.
        const auto [x, y] = pointer(window);
        if (!ui::pointer_target_at(static_cast<std::int32_t>(x), static_cast<std::int32_t>(y), ui::pointer_targets())) {
            m_first_in = 1;
            m_drop_step = true;
        }
    }
    // A building picked in the pop-up is in hand now: not back onto the side panel with it.
    if (change.back && !(popup_closed && !input.over_map(change.back->first, change.back->second))) {
        const auto to = input.pad_return_target();
        warp(to ? to->first : change.back->first, to ? to->second : change.back->second, window);
    }
    if (m_first_in == 0) {
        // The button it was on is gone (a page turned, a ware left its list): on to the nearest.
        const auto [px, py] = pointer(window);
        const auto x = static_cast<std::int32_t>(px);
        const auto y = static_cast<std::int32_t>(py);
        const bool lost =
            m_place == PadPlace::Window && !m_mapper.clicking() && !ui::pointer_target_at(x, y, ui::pointer_targets());
        m_lost = lost ? m_lost + 1 : 0;
        if (m_lost >= kFramesToOpen) {
            m_lost = 0;
            if (const auto to = pad_nearest(x, y, ui::pointer_targets())) {
                warp(to->first, to->second, window);
            }
        }
        return;
    }
    --m_first_in;
    if (m_first_in == 0) {
        if (const auto to = input.pad_first_target()) {
            warp(to->first, to->second, window);
        }
    }
}

void GamepadInput::drag(Place from, Place to, SDL_Window* window) {
    warp(to.first, to.second, window);
    const float density = std::max(SDL_GetWindowPixelDensity(window), 0.01F);
    const auto push = [&](Uint32 type, Place at) {
        const float x = static_cast<float>(at.first) / density;
        const float y = static_cast<float>(at.second) / density;
        SDL_Event e{};
        e.type = type;
        if (type == SDL_EVENT_MOUSE_MOTION) {
            e.motion.timestamp = SDL_GetTicksNS();
            e.motion.windowID = SDL_GetWindowID(window);
            e.motion.which = kPadDeviceId;
            e.motion.x = x;
            e.motion.y = y;
        } else {
            e.button.timestamp = SDL_GetTicksNS();
            e.button.windowID = SDL_GetWindowID(window);
            e.button.which = kPadDeviceId;
            e.button.button = SDL_BUTTON_LEFT;
            e.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            e.button.clicks = 1;
            e.button.x = x;
            e.button.y = y;
        }
        SDL_PushEvent(&e);
    };
    push(SDL_EVENT_MOUSE_MOTION, from);
    push(SDL_EVENT_MOUSE_BUTTON_DOWN, from);
    push(SDL_EVENT_MOUSE_BUTTON_UP, to);
}

void GamepadInput::sync(const MapInput& input) {
    if (input.pad_revision() != m_revision) {
        m_mapper.set_bindings(input.pad_bindings());
        m_revision = input.pad_revision();
    }
    m_mapper.capture(input.pad_capture());
}

void GamepadInput::apply(const std::vector<PadOutput>& outputs, MapInput& input, SDL_Window* window) {
    for (const PadOutput& o : outputs) {
        SDL_Event e{};
        switch (o.kind) {
            case PadOutput::Kind::MouseDown:
            case PadOutput::Kind::MouseUp: {
                const bool down = o.kind == PadOutput::Kind::MouseDown;
                e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                e.button.timestamp = SDL_GetTicksNS();
                e.button.windowID = SDL_GetWindowID(window);
                e.button.which = kPadDeviceId;
                e.button.button = o.right ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
                e.button.down = down;
                e.button.clicks = o.clicks;
                SDL_GetMouseState(&e.button.x, &e.button.y);
                SDL_PushEvent(&e);
                break;
            }
            case PadOutput::Kind::Navigate:
            case PadOutput::Kind::Tab: {
                // A window may have opened since the mouse last moved: a move where it is lets the
                // windows tell their buttons first, then our event takes the step.
                push_motion(window);
                if (m_navigate_event != 0) {
                    SDL_Event step{};
                    step.type = m_navigate_event + (o.kind == PadOutput::Kind::Tab ? 1 : 0);
                    step.user.code = static_cast<Sint32>(o.direction);
                    SDL_PushEvent(&step);
                }
                break;
            }
            case PadOutput::Kind::Turn:
                input.pad_turn(o.direction == PadDirection::Right);
                break;
            case PadOutput::Kind::Captured:
                input.pad_captured(o.button, o.shift);
                break;
            case PadOutput::Kind::QuickBuildUp:
                input.pad_quick_build(false);
                break;
            case PadOutput::Kind::ShiftDown:
                SDL_SetModState(SDL_GetModState() | SDL_KMOD_LSHIFT);
                break;
            case PadOutput::Kind::ShiftUp:
                SDL_SetModState(static_cast<SDL_Keymod>(SDL_GetModState() & ~SDL_KMOD_SHIFT));
                break;
            case PadOutput::Kind::Key: {
                const ui::KeyBindings& keys = input.keys();
                std::vector<ui::KeyChord> chords = keys.keys(input.key_context(), o.action);
                if (chords.empty()) {
                    chords = keys.keys(ui::KeyContext::General, o.action);
                }
                // The key for the windows that know keys of their own (Escape); the game takes the action
                // itself, which on some keyboard layouts another key's place would hide.
                ui::KeyChord c = chords.empty() ? ui::KeyChord{} : chords.front();
                if (o.action == ui::KeyAction::Cancel) {
                    c = ui::KeyChord{SDLK_ESCAPE};  // also when the player took Escape from it
                }
                e.type = SDL_EVENT_KEY_DOWN;
                e.key.timestamp = SDL_GetTicksNS();
                e.key.windowID = SDL_GetWindowID(window);
                e.key.which = kPadDeviceId;
                e.key.raw = static_cast<Uint16>(o.action);
                if (c.physical) {
                    e.key.scancode = static_cast<SDL_Scancode>(c.key);
                    e.key.key = SDL_GetKeyFromScancode(e.key.scancode, SDL_KMOD_NONE, false);
                } else {
                    e.key.key = static_cast<SDL_Keycode>(c.key);
                    e.key.scancode = SDL_GetScancodeFromKey(e.key.key, nullptr);
                }
                e.key.mod = static_cast<SDL_Keymod>((c.ctrl ? SDL_KMOD_LCTRL : 0) | (c.shift ? SDL_KMOD_LSHIFT : 0) |
                                                    (c.alt ? SDL_KMOD_LALT : 0));
                e.key.down = true;
                SDL_PushEvent(&e);
                break;
            }
        }
    }
}

}  // namespace o1602::app
