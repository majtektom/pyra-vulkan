// Testy pada: martwa strefa, układ przycisków, kursor z gałki i prawdziwa droga przez SDL na wirtualnym padzie (bez okna i sprzętu).
#include <SDL3/SDL.h>

#include <cmath>
#include <cstdio>

#include "platform/gamepad_device.h"
#include "platform/gamepad_mapper.h"
#include "platform/input_actions.h"
#include "platform/platform.h"

using namespace engine3d;

namespace {
int failures = 0;

// Wypisuje wynik jednego sprawdzenia i liczy błędy.
void check(const char* what, bool ok) {
    std::printf("[%s] %s\n", ok ? "ok" : "BŁĄD", what);
    if (!ok) ++failures;
}

bool near(float a, float b, float eps = 0.02f) { return std::abs(a - b) < eps; }

GamepadState connectedPad() {
    GamepadState s;
    s.connected = true;
    return s;
}
void press(GamepadState& s, PadButton b, bool down = true) { s.buttons[static_cast<size_t>(b)] = down; }
void tilt(GamepadState& s, PadAxis a, float v) { s.axes[static_cast<size_t>(a)] = v; }

// Jedna klatka mappera z czystą klawiaturą i nieruchomą myszą.
InputSnapshot frame(GamepadMapper& m, const GamepadState& pad, bool cursor = false, int mouseX = 0, int mouseY = 0) {
    InputSnapshot in;
    in.mouseX = mouseX;
    in.mouseY = mouseY;
    m.apply(in, pad, cursor, 0.1f, 1000.0f, 500.0f);
    return in;
}

void deadZoneTests() {
    float x = 0.1f, y = 0.1f;
    applyStickDeadZone(x, y, 0.18f);
    check("mały wychył to zero", x == 0.0f && y == 0.0f);
    x = 1.0f, y = 0.0f;
    applyStickDeadZone(x, y, 0.18f);
    check("pełny wychył zostaje pełny", near(x, 1.0f) && y == 0.0f);
    x = 1.0f, y = 1.0f;
    applyStickDeadZone(x, y, 0.18f);
    check("ukos nie jest szybszy niż prosto", near(std::sqrt(x * x + y * y), 1.0f));
    x = 0.19f, y = 0.0f;
    applyStickDeadZone(x, y, 0.18f);
    check("ruch zaczyna się bez skoku", x > 0.0f && x < 0.03f);
}

void layoutTests() {
    GamepadLayout layout = GamepadLayout::game();
    layout.key(PadButton::A, SDL_SCANCODE_SPACE).axisMouse(PadAxis::RT, 0).combo(PadButton::View, PadButton::A, SDL_SCANCODE_J);
    GamepadMapper m;
    m.setGameLayout(layout);
    GamepadState pad = connectedPad();
    frame(m, pad);

    press(pad, PadButton::A);
    InputSnapshot in = frame(m, pad);
    check("A wciska spację", in.keys[SDL_SCANCODE_SPACE] && !in.keys[SDL_SCANCODE_J]);
    press(pad, PadButton::View);
    in = frame(m, pad);
    check("View + A to J, a nie spacja", in.keys[SDL_SCANCODE_J] && !in.keys[SDL_SCANCODE_SPACE]);

    pad = connectedPad();
    tilt(pad, PadAxis::RT, 0.8f);
    in = frame(m, pad);
    check("spust to lewy przycisk myszy i nie działa drugi raz jako oś", in.mouseButtons[0] && in.gamepad.axis(PadAxis::RT) == 0.0f);

    pad = connectedPad();
    tilt(pad, PadAxis::RightX, 1.0f);
    tilt(pad, PadAxis::RightY, 1.0f);
    in = frame(m, pad);
    check("prawa gałka obraca kamerę (góra = mysz w górę)", in.mouseDeltaX == 60 && in.mouseDeltaY == -60);
    tilt(pad, PadAxis::RightX, 0.1f);
    tilt(pad, PadAxis::RightY, 0.0f);
    int total = 0;
    for (int i = 0; i < 10; ++i) total += frame(m, pad).mouseDeltaX;
    check("powolny obrót nie ginie w zaokrągleniach", total >= 5 && total <= 6);

    InputSnapshot plain;
    plain.keys[SDL_SCANCODE_W] = true;
    m.apply(plain, GamepadState{}, false, 0.1f, 1000.0f, 500.0f);
    check("bez pada klawiatura działa jak dawniej", plain.keys[SDL_SCANCODE_W] && !plain.gamepad.connected);
}

void cursorTests() {
    GamepadMapper m;
    GamepadState pad = connectedPad();
    InputSnapshot in = frame(m, pad, true, 200, 100);
    check("nieruchoma gałka zostawia kursor myszy", !in.padCursor && in.mouseX == 200);
    tilt(pad, PadAxis::LeftX, 1.0f);
    in = frame(m, pad, true, 200, 100);
    check("gałka przesuwa kursor od miejsca myszy", in.padCursor && in.mouseX == 250 && in.mouseY == 100 && in.mouseDeltaX == 50);
    for (int i = 0; i < 50; ++i) in = frame(m, pad, true, 200, 100);
    check("kursor nie wychodzi poza okno", in.mouseX == 999);
    in = frame(m, connectedPad(), true, 210, 100);
    check("ruch myszy odbiera kursor padowi", !in.padCursor && in.mouseX == 210);

    pad = connectedPad();
    press(pad, PadButton::A);
    in = frame(m, pad, true, 210, 100);
    check("A klika w oknie", in.mouseButtons[0]);
    GamepadLayout game = GamepadLayout::game();
    game.key(PadButton::A, SDL_SCANCODE_SPACE);
    m.setGameLayout(game);
    check("przytrzymane A nie skacze po zamknięciu okna", !frame(m, pad, false).keys[SDL_SCANCODE_SPACE]);
    frame(m, connectedPad(), false);
    check("po puszczeniu A działa znowu", frame(m, pad, false).keys[SDL_SCANCODE_SPACE]);
}

void actionTests() {
    InputActionMap map;
    map.bindKey("naprzod", SDL_SCANCODE_W);
    map.bindPadAxis("naprzod", PadAxis::LeftY, 1.0f);
    map.bindPadAxis("wstecz", PadAxis::LeftY, -1.0f);
    InputSnapshot in;
    tilt(in.gamepad, PadAxis::LeftY, 0.4f);
    check("pół gałki = część prędkości", near(map.value(in, "naprzod"), 0.4f) && map.value(in, "wstecz") == 0.0f);
    check("lekki wychył to jeszcze nie wciśnięcie", !map.isDown(in, "naprzod"));
    in.keys[SDL_SCANCODE_W] = true;
    check("klawisz daje pełną siłę", map.value(in, "naprzod") == 1.0f && map.isDown(in, "naprzod"));
}

// Przekazuje urządzeniu wszystkie czekające zdarzenia SDL - jak Platform::processEvents.
void pump(GamepadDevice& device) {
    device.beginFrame();
    SDL_Event e;
    while (SDL_PollEvent(&e)) device.handleEvent(e);
}

// Podłączenie, wciśnięcie, szybkie stuknięcie i odłączenie w trakcie gry - na wirtualnym padzie SDL.
void deviceTests() {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");   // test nie ma okna, więc nie ma też fokusu
    check("SDL startuje", SDL_Init(SDL_INIT_EVENTS));
    {
        GamepadDevice device;
        pump(device);
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.name = "Pad testowy";
        const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
        pump(device);
        check("pad podłączony w trakcie gry", id != 0 && device.state().connected);

        SDL_Joystick* joy = SDL_GetJoystickFromID(id);
        SDL_SetJoystickVirtualAxis(joy, SDL_GAMEPAD_AXIS_LEFTY, -32768);   // SDL: góra jest ujemna
        SDL_SetJoystickVirtualAxis(joy, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
        SDL_SetJoystickVirtualAxis(joy, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767);
        SDL_SetJoystickVirtualButton(joy, SDL_GAMEPAD_BUTTON_SOUTH, true);
        pump(device);
        GamepadState s = device.state();
        check("gałka w górę jest dodatnia", near(s.axis(PadAxis::LeftY), 1.0f));
        check("spusty 0..1", near(s.axis(PadAxis::RT), 1.0f) && s.axis(PadAxis::LT) == 0.0f);
        check("przycisk A", s.down(PadButton::A));

        SDL_SetJoystickVirtualButton(joy, SDL_GAMEPAD_BUTTON_SOUTH, false);
        pump(device);
        check("A puszczone", !device.state().down(PadButton::A));
        SDL_SetJoystickVirtualButton(joy, SDL_GAMEPAD_BUTTON_EAST, true);
        SDL_UpdateJoysticks();
        SDL_SetJoystickVirtualButton(joy, SDL_GAMEPAD_BUTTON_EAST, false);
        SDL_UpdateJoysticks();
        pump(device);
        check("stuknięcie krótsze niż klatka nie ginie", device.state().down(PadButton::B));
        pump(device);
        check("stuknięcie trwa jedną klatkę", !device.state().down(PadButton::B));

        SDL_DetachVirtualJoystick(id);
        pump(device);
        const GamepadState after = device.state();
        check("po odłączeniu sterowanie jest zerowe", !after.down(PadButton::A) && (!after.connected || after.axis(PadAxis::RT) == 0.0f));
    }
    SDL_Quit();
}
} // namespace

int main() {
    deadZoneTests();
    layoutTests();
    cursorTests();
    actionTests();
    deviceTests();
    std::printf("koniec, błędów: %d\n", failures);
    return failures == 0 ? 0 : 1;
}
