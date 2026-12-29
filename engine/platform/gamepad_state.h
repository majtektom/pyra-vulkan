#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace engine3d {

// Przyciski pada w układzie Xbox. Numery są takie same jak w SDL_GamepadButton (pilnuje tego gamepad_device.cpp), dzięki czemu
// inne pady też działają: SDL sam wie, że krzyżyk PlayStation leży tam, gdzie A.
enum class PadButton : uint8_t {
    A = 0, B = 1, X = 2, Y = 3,
    View = 4,          // mały przycisk z lewej (dwa okienka)
    Guide = 5,         // logo Xbox - zwykle zabiera go system
    Menu = 6,          // mały przycisk z prawej (trzy kreski)
    LeftStick = 7,     // wciśnięcie gałki
    RightStick = 8,
    LB = 9, RB = 10,
    Up = 11, Down = 12, Left = 13, Right = 14,   // krzyżak
    Count = 15,
    None = 255
};

// Osie pada. Gałki -1..1 (prawo i GÓRA dodatnie - odwrotnie niż w SDL, gdzie dodatni jest dół), spusty 0..1.
enum class PadAxis : uint8_t { LeftX = 0, LeftY, RightX, RightY, LT, RT, Count };

// Stan pada w jednej klatce; bez pada wszystko jest zerem, więc gra nie musi sprawdzać, czy jest podłączony.
struct GamepadState {
    bool connected = false;
    std::array<bool, static_cast<size_t>(PadButton::Count)> buttons{};
    std::array<float, static_cast<size_t>(PadAxis::Count)> axes{};

    [[nodiscard]] bool down(PadButton b) const { return b < PadButton::Count && buttons[static_cast<size_t>(b)]; }
    [[nodiscard]] float axis(PadAxis a) const { return axes[static_cast<size_t>(a)]; }
};

} // namespace engine3d
