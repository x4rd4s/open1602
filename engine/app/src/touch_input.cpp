// SPDX-License-Identifier: GPL-3.0-or-later
#include "touch_input.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "gamepad.hpp"
#include "map_input.hpp"

namespace o1602::app {

namespace {

/// The ring around a held finger, at a display scale of 1: it shows beside a fingertip.
constexpr double kHoldRadius = 34.0;
constexpr double kHoldWidth = 3.0;
constexpr std::uint64_t kHoldRingMs = 450;
/// A glide loses two thirds of its speed in this time, and ends below this speed (of a display
/// scale of 1, in units a millisecond).
constexpr double kGlideMs = 325.0;
constexpr double kGlideLeast = 0.03;
/// GameActivity.HOLD: the phone gives the short buzz of a long press.
[[maybe_unused]] constexpr Uint32 kHoldMessage = 0x8000;

double density(SDL_Window* window) {
    return std::max(static_cast<double>(SDL_GetWindowPixelDensity(window)), 0.01);
}

std::uint64_t now_ms() {
    return SDL_GetTicks();
}

SDL_Event button_event(SDL_Window* window, const TouchOutput& o, Uint8 button, bool down) {
    SDL_Event e{};
    e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    e.button.timestamp = SDL_GetTicksNS();
    e.button.windowID = SDL_GetWindowID(window);
    e.button.which = SDL_TOUCH_MOUSEID;
    e.button.button = button;
    e.button.down = down;
    e.button.clicks = o.clicks;
    e.button.x = static_cast<float>(o.x);
    e.button.y = static_cast<float>(o.y);
    return e;
}

SDL_Event motion_event(SDL_Window* window, const TouchOutput& o) {
    SDL_Event e{};
    e.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.timestamp = SDL_GetTicksNS();
    e.motion.windowID = SDL_GetWindowID(window);
    e.motion.which = SDL_TOUCH_MOUSEID;
    e.motion.x = static_cast<float>(o.x);
    e.motion.y = static_cast<float>(o.y);
    e.motion.xrel = static_cast<float>(o.dx);
    e.motion.yrel = static_cast<float>(o.dy);
    return e;
}

void push(SDL_Event e) {
    (void)SDL_PushEvent(&e);
}

}  // namespace

bool from_finger(SDL_MouseID which) noexcept {
    return touch_controls() && which == SDL_TOUCH_MOUSEID;
}

TouchInput::TouchInput() {
    if (!touch_controls()) {
        return;
    }
    // The fingers' own events only: SDL's mouse for the first finger would click as well.
    (void)SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    // Android's back button comes as a key instead of closing the app.
    (void)SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
}

bool TouchInput::handle(const SDL_Event& event, MapInput& input, SDL_Window* window) {
    if (!touch_controls()) {
        return false;
    }
    switch (event.type) {
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            m_used = from_finger(event.button.which);
            return false;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            if (event.key.key != SDLK_AC_BACK) {
                return false;
            }
            SDL_Event e = event;
            e.key.key = SDLK_ESCAPE;
            e.key.scancode = SDL_SCANCODE_ESCAPE;
            push(e);
            return true;
        }
        case SDL_EVENT_FINGER_CANCELED:
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            apply(m_gestures.cancel(), input, window);
            return event.type == SDL_EVENT_FINGER_CANCELED;
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_MOTION:
        case SDL_EVENT_FINGER_UP:
            break;
        default:
            return false;
    }
    if (event.tfinger.touchID == SDL_MOUSE_TOUCHID) {
        return true;  // a mouse as a finger: its own events come as well
    }
    int w = 0;
    int h = 0;
    SDL_GetWindowSize(window, &w, &h);
    // In window coordinates, as the mouse's events are.
    const double x = static_cast<double>(event.tfinger.x) * w;
    const double y = static_cast<double>(event.tfinger.y) * h;
    const double pixels = density(window);
    const std::uint64_t finger = event.tfinger.fingerID;
    const std::uint64_t ms = SDL_NS_TO_MS(event.tfinger.timestamp);  // several come in one frame
    if (event.type == SDL_EVENT_FINGER_DOWN) {
        m_used = true;
        m_gestures.set_tolerance(kTouchTolerance *
                                 std::max(static_cast<double>(SDL_GetWindowDisplayScale(window)), 1.0) / pixels);
        m_glide.reset();
        const TouchTarget target = input.touch_target(x * pixels, y * pixels);
        apply(m_gestures.down(finger, x, y, target, ms), input, window);
    } else if (event.type == SDL_EVENT_FINGER_MOTION) {
        apply(m_gestures.move(finger, x, y, ms), input, window);
    } else {
        apply(m_gestures.up(finger, x, y, ms), input, window);
    }
    return true;
}

void TouchInput::frame(MapInput& input, SDL_Window* window) {
    apply(m_gestures.frame(now_ms()), input, window);
    if (!m_glide) {
        return;
    }
    const std::uint64_t now = now_ms();
    const double ms = static_cast<double>(now - std::min(now, m_glide->ms));
    m_glide->ms = now;
    TouchOutput& by = m_glide->by;
    if (by.kind == TouchOutput::Kind::PanEnd) {
        const double pixels = density(window);
        input.glide(by.dx * ms * pixels, by.dy * ms * pixels);
    } else {
        apply({{.kind = TouchOutput::Kind::Wheel, .x = by.x, .y = by.y, .amount = by.amount * ms}}, input, window);
    }
    const double left = std::exp(-ms / kGlideMs);
    by.dx *= left;
    by.dy *= left;
    by.amount *= left;
    const double least = kGlideLeast * std::max(static_cast<double>(SDL_GetWindowDisplayScale(window)), 1.0);
    if (std::hypot(by.dx, by.dy) < least && std::abs(by.amount) * kTouchTolerance * TouchGestures::kWheelStep < least) {
        m_glide.reset();
    }
}

void TouchInput::apply(const std::vector<TouchOutput>& outputs, MapInput& input, SDL_Window* window) {
    for (const TouchOutput& o : outputs) {
        switch (o.kind) {
            case TouchOutput::Kind::Move:
            case TouchOutput::Kind::PanMove:
                push(motion_event(window, o));
                break;
            case TouchOutput::Kind::LeftDown:
            case TouchOutput::Kind::LeftUp:
                push(button_event(window, o, SDL_BUTTON_LEFT, o.kind == TouchOutput::Kind::LeftDown));
                break;
            case TouchOutput::Kind::RightClick:
                push(button_event(window, o, SDL_BUTTON_RIGHT, true));
                push(button_event(window, o, SDL_BUTTON_RIGHT, false));
                break;
            case TouchOutput::Kind::PanBegin:
            case TouchOutput::Kind::PanEnd:
                // The middle button drags the map at once and has no click of its own.
                push(button_event(window, o, SDL_BUTTON_MIDDLE, o.kind == TouchOutput::Kind::PanBegin));
                if (o.kind == TouchOutput::Kind::PanEnd && std::hypot(o.dx, o.dy) > 0.0) {
                    m_glide = Glide{o, now_ms()};
                }
                break;
            case TouchOutput::Kind::WheelEnd:
                if (o.amount != 0.0) {
                    m_glide = Glide{o, now_ms()};
                }
                break;
            case TouchOutput::Kind::Hold:
                m_hold = Hold{o.x, o.y, now_ms()};
#ifdef SDL_PLATFORM_ANDROID
                (void)SDL_SendAndroidMessage(kHoldMessage, 0);
#endif
                break;
            case TouchOutput::Kind::Zoom: {
                const double pixels = density(window);
                input.zoom_at(-o.amount, o.x * pixels, o.y * pixels);
                break;
            }
            case TouchOutput::Kind::Wheel: {
                SDL_Event e{};
                e.type = SDL_EVENT_MOUSE_WHEEL;
                e.wheel.timestamp = SDL_GetTicksNS();
                e.wheel.windowID = SDL_GetWindowID(window);
                e.wheel.which = SDL_TOUCH_MOUSEID;
                e.wheel.y = static_cast<float>(o.amount);
                e.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
                e.wheel.mouse_x = static_cast<float>(o.x);
                e.wheel.mouse_y = static_cast<float>(o.y);
                push(e);
                break;
            }
        }
    }
}

void TouchInput::draw(SDL_Window* window, SDL_Renderer* renderer) const {
    const std::uint64_t now = now_ms();
    if (!m_hold || now - m_hold->ms >= kHoldRingMs) {
        return;
    }
    const double age = static_cast<double>(now - m_hold->ms) / static_cast<double>(kHoldRingMs);
    const double pixels = density(window);
    const double scale = std::max(static_cast<double>(SDL_GetWindowDisplayScale(window)), 1.0);
    const double inner = kHoldRadius * scale * (1.0 + 0.3 * age);
    const double outer = inner + kHoldWidth * scale;
    const SDL_FColor gold{0.87F, 0.75F, 0.43F, static_cast<float>(1.0 - age)};
    constexpr int kSteps = 48;
    std::array<SDL_Vertex, 2 * (kSteps + 1)> ring{};
    std::vector<int> corners;
    corners.reserve(std::size_t{6} * kSteps);
    for (int i = 0; i <= kSteps; ++i) {
        const double a = 2.0 * SDL_PI_D * i / kSteps;
        const auto at = static_cast<std::size_t>(i) * 2;
        for (const auto& [k, r] : {std::pair{at, inner}, std::pair{at + 1, outer}}) {
            ring[k].position = {static_cast<float>(m_hold->x * pixels + r * std::cos(a)),
                                static_cast<float>(m_hold->y * pixels + r * std::sin(a))};
            ring[k].color = gold;
        }
        if (i < kSteps) {
            for (const int c : {0, 1, 2, 1, 3, 2}) {
                corners.push_back(2 * i + c);
            }
        }
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(renderer, nullptr, ring.data(), static_cast<int>(ring.size()), corners.data(),
                       static_cast<int>(corners.size()));
}

}  // namespace o1602::app
