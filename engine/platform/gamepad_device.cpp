#include "platform/gamepad_device.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>

#include "core/env.h"
#include "core/logger.h"

namespace engine3d {

namespace {
constexpr float kStickDeadZone = 0.18f;
constexpr float kTriggerDeadZone = 0.05f;
constexpr float kActivityThreshold = 0.5f;   // taki wychył gałki innego pada przełącza na niego grę

static_assert(static_cast<int>(PadButton::A) == SDL_GAMEPAD_BUTTON_SOUTH && static_cast<int>(PadButton::Y) == SDL_GAMEPAD_BUTTON_NORTH);
static_assert(static_cast<int>(PadButton::View) == SDL_GAMEPAD_BUTTON_BACK && static_cast<int>(PadButton::Menu) == SDL_GAMEPAD_BUTTON_START);
static_assert(static_cast<int>(PadButton::LeftStick) == SDL_GAMEPAD_BUTTON_LEFT_STICK && static_cast<int>(PadButton::LB) == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
static_assert(static_cast<int>(PadButton::Up) == SDL_GAMEPAD_BUTTON_DPAD_UP && static_cast<int>(PadButton::Right) == SDL_GAMEPAD_BUTTON_DPAD_RIGHT);

// Oś SDL (-32768..32767) jako -1..1.
float readAxis(SDL_Gamepad* pad, SDL_GamepadAxis axis) {
    return std::max(-1.0f, static_cast<float>(SDL_GetGamepadAxis(pad, axis)) / 32767.0f);
}

// Opis połączenia do logu: kabel czy bezprzewodowo i ile zostało baterii.
std::string describeConnection(SDL_Gamepad* pad) {
    const SDL_JoystickConnectionState connection = SDL_GetGamepadConnectionState(pad);
    std::string text = connection == SDL_JOYSTICK_CONNECTION_WIRED      ? "kabel"
                       : connection == SDL_JOYSTICK_CONNECTION_WIRELESS ? "bezprzewodowo"
                                                                        : "";   // sterownik nie podaje (np. xpad po kablu)
    int percent = -1;
    SDL_GetGamepadPowerInfo(pad, &percent);
    if (percent >= 0) text += (text.empty() ? "bateria " : ", bateria ") + std::to_string(percent) + "%";
    return text.empty() ? text : " (" + text + ")";
}
} // namespace

void applyStickDeadZone(float& x, float& y, float deadZone) {
    const float length = std::sqrt(x * x + y * y);
    if (length <= deadZone) {
        x = y = 0.0f;
        return;
    }
    const float scale = std::min(1.0f, (length - deadZone) / (1.0f - deadZone)) / length;
    x *= scale;
    y *= scale;
}

// Włącza obsługę padów w SDL. Brak (np. brak uprawnień do /dev/input) nie jest błędem gry - zostaje klawiatura.
// Pady podłączone przed startem SDL zgłasza tym samym zdarzeniem ADDED co podłączone później.
GamepadDevice::GamepadDevice() {
    if (!env::flag("ENGINE_GAMEPAD").value_or(true)) return;
    ready_ = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    if (!ready_) LOG_WARN("[pad] obsługa padów niedostępna: {}", SDL_GetError());
}

// Zamyka pady (to też wyłącza wibracje) i podsystem SDL.
GamepadDevice::~GamepadDevice() {
    for (SDL_Gamepad* pad : pads_) SDL_CloseGamepad(pad);
    if (ready_) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
}

// Początek klatki, przed zdarzeniami: zapomina stuknięcia z poprzedniej.
void GamepadDevice::beginFrame() { tapped_.fill(false); }

// Zdarzenia pada z kolejki SDL: podłączenie, odłączenie i dotknięcie (wybór aktywnego pada).
void GamepadDevice::handleEvent(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_GAMEPAD_ADDED:
        open(event.gdevice.which);
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        close(event.gdevice.which);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (SDL_Gamepad* pad = SDL_GetGamepadFromID(event.gbutton.which)) {
            if (pad != active_) tapped_.fill(false);
            active_ = pad;
        }
        if (event.gbutton.button < tapped_.size()) tapped_[event.gbutton.button] = true;
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (std::abs(static_cast<float>(event.gaxis.value)) > kActivityThreshold * 32767.0f) {
            if (SDL_Gamepad* pad = SDL_GetGamepadFromID(event.gaxis.which)) active_ = pad;
        }
        break;
    default:
        break;
    }
}

// Otwiera nowo podłączony pad i od razu oddaje mu sterowanie.
void GamepadDevice::open(uint32_t id) {
    if (SDL_GetGamepadFromID(id)) return;   // już otwarty
    SDL_Gamepad* pad = SDL_OpenGamepad(id);
    if (!pad) {
        LOG_WARN("[pad] nie można otworzyć pada: {}", SDL_GetError());
        return;
    }
    pads_.push_back(pad);
    active_ = pad;
    const char* name = SDL_GetGamepadName(pad);
    LOG_INFO("[pad] podłączony: {}{}", name ? name : "bez nazwy", describeConnection(pad));
}

// Pad odłączony (wyjęty kabel, koniec baterii): sterowanie przejmuje ostatni z pozostałych.
void GamepadDevice::close(uint32_t id) {
    SDL_Gamepad* pad = SDL_GetGamepadFromID(id);
    if (!pad) return;
    std::erase(pads_, pad);
    if (active_ == pad) {
        active_ = pads_.empty() ? nullptr : pads_.back();
        tapped_.fill(false);
    }
    SDL_CloseGamepad(pad);
    LOG_INFO("[pad] odłączony");
}

// Stan aktywnego pada na tę klatkę: przyciski (też stuknięcia krótsze niż klatka) i osie po martwej strefie.
GamepadState GamepadDevice::state() {
    GamepadState s;
    if (!active_) return s;
    s.connected = true;
    for (size_t i = 0; i < s.buttons.size(); ++i) {
        s.buttons[i] = tapped_[i] || SDL_GetGamepadButton(active_, static_cast<SDL_GamepadButton>(i));
    }
    auto stick = [&](PadAxis outX, PadAxis outY, SDL_GamepadAxis sdlX, SDL_GamepadAxis sdlY) {
        float x = readAxis(active_, sdlX), y = -readAxis(active_, sdlY);
        applyStickDeadZone(x, y, kStickDeadZone);
        s.axes[static_cast<size_t>(outX)] = x;
        s.axes[static_cast<size_t>(outY)] = y;
    };
    stick(PadAxis::LeftX, PadAxis::LeftY, SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY);
    stick(PadAxis::RightX, PadAxis::RightY, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY);
    auto trigger = [&](PadAxis out, SDL_GamepadAxis axis) {
        s.axes[static_cast<size_t>(out)] = std::clamp((readAxis(active_, axis) - kTriggerDeadZone) / (1.0f - kTriggerDeadZone), 0.0f, 1.0f);
    };
    trigger(PadAxis::LT, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    trigger(PadAxis::RT, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    return s;
}

// Wibracje aktywnego pada; SDL sam je wyłączy po podanym czasie.
void GamepadDevice::rumble(float heavy, float light, float seconds) {
    if (!active_) return;
    auto strength = [](float v) { return static_cast<Uint16>(std::clamp(v, 0.0f, 1.0f) * 65535.0f); };
    SDL_RumbleGamepad(active_, strength(heavy), strength(light), static_cast<Uint32>(std::max(0.0f, seconds) * 1000.0f));
}

} // namespace engine3d
