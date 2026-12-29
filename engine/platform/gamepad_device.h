#pragma once

#include <vector>

#include "platform/gamepad_state.h"

union SDL_Event;
struct SDL_Gamepad;

namespace engine3d {

/**
 * @brief Pady podłączone do komputera (SDL3): po kablu USB, przez Bluetooth albo bezprzewodowy odbiornik Xbox.
 *
 * SDL ukrywa sposób połączenia, więc przejście z kabla na Bluetooth w trakcie gry to dla nas zwykłe "odłączono" i
 * "podłączono". Gdy padów jest kilka, gra dostaje ten, którego gracz ostatnio dotknął.
 */
class GamepadDevice {
public:
    GamepadDevice();
    ~GamepadDevice();
    GamepadDevice(const GamepadDevice&) = delete;
    GamepadDevice& operator=(const GamepadDevice&) = delete;

    void beginFrame();
    void handleEvent(const SDL_Event& event);
    [[nodiscard]] GamepadState state();
    // Wibracje: siła 0..1 (ciężki i lekki silnik), czas w sekundach. Bez pada nic nie robi.
    void rumble(float heavy, float light, float seconds);

private:
    void open(uint32_t id);
    void close(uint32_t id);

    std::vector<SDL_Gamepad*> pads_;
    SDL_Gamepad* active_ = nullptr;
    // Przyciski wciśnięte w tej klatce - krótkie stuknięcie (wciśnięcie i puszczenie między klatkami) też się liczy.
    std::array<bool, static_cast<size_t>(PadButton::Count)> tapped_{};
    bool ready_ = false;
};

// Martwa strefa gałki: mały wychył to luz mechaniczny (gałka nie wraca idealnie do zera), więc go zerujemy, a resztę
// rozciągamy z powrotem do 0..1 - ruch zaczyna się łagodnie, bez skoku. Liczona po długości wektora, nie osobno dla osi.
void applyStickDeadZone(float& x, float& y, float deadZone);

} // namespace engine3d
