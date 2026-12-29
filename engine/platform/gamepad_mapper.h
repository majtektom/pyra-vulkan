#pragma once

#include <array>
#include <vector>

#include "platform/gamepad_state.h"

namespace engine3d {

struct InputSnapshot;

/**
 * @brief Układ pada: który przycisk udaje który klawisz albo przycisk myszy i co robią gałki.
 *
 * Gra ma już kod reagujący na klawisze i mysz - pad tylko "wciska" je za gracza, więc każda funkcja gry działa z padem bez
 * drugiej ścieżki w kodzie. Płynny ruch (pół wychyłu = pół prędkości) idzie osobno: InputActionMap::bindPadAxis + actionValue.
 *
 * @code
 *   GamepadLayout pad;
 *   pad.key(PadButton::A, SDL_SCANCODE_SPACE).axisMouse(PadAxis::RT, 0).combo(PadButton::View, PadButton::A, SDL_SCANCODE_J);
 *   engine.gamepad().setGameLayout(pad);
 * @endcode
 */
struct GamepadLayout {
    enum class Stick : uint8_t { None, Left, Right };

    struct Binding {
        PadButton button = PadButton::None;       // przycisk...
        PadAxis axis = PadAxis::Count;            // ...albo spust (działa od połowy wciśnięcia)
        int key = -1;                             // SDL_Scancode
        int mouseButton = -1;                     // 0 lewy, 1 prawy, 2 środkowy
        PadButton modifier = PadButton::None;     // trzeba go trzymać (skrót dwuprzyciskowy)
    };
    std::vector<Binding> bindings;

    Stick look = Stick::None;      // gałka udaje ruch myszy (obrót kamery)
    Stick cursor = Stick::None;    // gałka przesuwa kursor po ekranie
    Stick wheel = Stick::None;     // gałka w pionie udaje kółko (przewijanie list)
    float lookSpeed = 600.0f;      // piksele "ruchu myszy" na sekundę przy pełnym wychyle
    float cursorSpeed = 1.0f;      // wysokości ekranu na sekundę przy pełnym wychyle

    GamepadLayout& key(PadButton button, int scancode) { return add({.button = button, .key = scancode}); }
    GamepadLayout& mouse(PadButton button, int mouseButton) { return add({.button = button, .mouseButton = mouseButton}); }
    GamepadLayout& axisKey(PadAxis trigger, int scancode) { return add({.axis = trigger, .key = scancode}); }
    GamepadLayout& axisMouse(PadAxis trigger, int mouseButton) { return add({.axis = trigger, .mouseButton = mouseButton}); }
    GamepadLayout& combo(PadButton modifier, PadButton button, int scancode) {
        return add({.button = button, .key = scancode, .modifier = modifier});
    }

    // Domyślna gra z kamerą: prawa gałka obraca, Menu = Esc.
    static GamepadLayout game();
    // Domyślne okna: lewa gałka prowadzi kursor, A klika, X - prawy przycisk, Menu = Esc, prawa gałka przewija.
    // B nie ma tu nic, bo w części programów Esc kończy program; gra, w której Esc to "wstecz", dodaje .key(PadButton::B, ...).
    static GamepadLayout menu();

private:
    GamepadLayout& add(const Binding& binding) {
        bindings.push_back(binding);
        return *this;
    }
};

/**
 * @brief Dopisuje pada do migawki wejścia według układu gry albo - gdy widać kursor GUI - układu okien.
 *
 * Osie użyte przez układ (gałka kursora, spust-klawisz) są w migawce zerowane: jedna gałka nie robi dwóch rzeczy naraz.
 */
class GamepadMapper {
public:
    void setGameLayout(GamepadLayout layout);
    void setCursorLayout(GamepadLayout layout);
    void apply(InputSnapshot& in, const GamepadState& pad, bool cursorVisible, float deltaSeconds, float screenW, float screenH);

private:
    void moveCursor(InputSnapshot& in, float x, float y, const GamepadLayout& layout, float deltaSeconds, float screenW, float screenH);

    GamepadLayout game_ = GamepadLayout::game();
    GamepadLayout cursor_ = GamepadLayout::menu();
    bool cursorWasVisible_ = false;
    bool layoutChanged_ = false;
    // Wciśnięte w chwili zmiany układu: nie działają aż do puszczenia. Inaczej A, które kliknęło "Graj", od razu by też skoczyło.
    std::array<bool, static_cast<size_t>(PadButton::Count)> blockedButtons_{};
    std::array<bool, static_cast<size_t>(PadAxis::Count)> blockedAxes_{};
    bool padMovesCursor_ = false;
    float cursorX_ = 0.0f, cursorY_ = 0.0f;
    int lastMouseX_ = 0, lastMouseY_ = 0;
    float remainderX_ = 0.0f, remainderY_ = 0.0f, wheelRemainder_ = 0.0f;   // ułamki pikseli między klatkami
};

} // namespace engine3d
