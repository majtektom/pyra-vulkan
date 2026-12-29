#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "platform/gamepad_device.h"
#include "platform/gamepad_state.h"

struct SDL_Window;
struct SDL_Cursor;

namespace engine3d {

struct InputSnapshot {
    bool keys[256] = {};
    int mouseDeltaX = 0;
    int mouseDeltaY = 0;
    bool mouseButtons[5] = {};
    int mouseX = 0;
    int mouseY = 0;
    int mouseWheel = 0;          // pełne "ząbki" kółka (z akumulacją ułamków)
    float mouseWheelF = 0.0f;    // dokładna wartość (myszy wysokiej rozdzielczości, touchpady)
    GamepadState gamepad;        // pad (osie zużyte przez układ GamepadLayout są wyzerowane - gamepad_mapper.h)
    bool padCursor = false;      // mouseX/mouseY prowadzi teraz gałka pada - kursor systemowy stoi gdzie indziej
};

class Platform {
public:
    Platform(const std::string& title, uint32_t width, uint32_t height);
    ~Platform();

    void processEvents();
    bool shouldClose() const;
    bool wasResized() const;
    void clearResizeFlag();
    uint32_t width() const;
    uint32_t height() const;
    // Okno zminimalizowane — powierzchnia ma rozmiar 0, swapchaina nie da się utworzyć.
    bool isMinimized() const;

    SDL_Window* nativeWindow() const;
    // HDR ekranu, na którym jest okno (SDL3 pyta kompozytor): czy HDR jest włączony i zapas jasności - ile razy
    // jaśniej od bieli SDR ekran może świecić (1 = brak zapasu, ekran SDR). Zmienia się po przeniesieniu okna.
    bool windowHdrEnabled() const;
    float windowHdrHeadroom() const;

    void grabPointer(bool grab);
    // Czy kliknięcie w okno samo łapie kursor (domyślnie tak). GUI z kursorem systemowym wyłącza - kursor zostaje widoczny.
    void setGrabOnClick(bool enabled) { grabOnClick_ = enabled; }
    // GUI mówi, czy pokazuje kursor - pad działa wtedy układem okien, a nie gry (GamepadMapper).
    void setGuiCursorVisible(bool visible) { guiCursorVisible_ = visible; }
    bool guiCursorVisible() const { return guiCursorVisible_; }
    // Kursor systemowy znika, gdy GUI rysuje własny kursor pada.
    void showSystemCursor(bool show);
    InputSnapshot pollInput();
    // Wibracje pada: siła 0..1 (ciężki i lekki silnik), czas w sekundach.
    void rumble(float heavy, float light, float seconds) { gamepad_->rumble(heavy, light, seconds); }

    void setFullscreen(bool fullscreen);
    bool isFullscreen() const;

    // Rozmiar okna w trybie okienkowym; w pełnym ekranie wybiera najbliższy tryb fullscreen
    // (exclusive, jeśli sterownik go udostępnia) i od razu przebudowuje swapchain.
    void setWindowSize(uint32_t width, uint32_t height);
    // Użyteczny obszar ekranu, na którym jest okno (bez paska zadań).
    bool usableDisplaySize(uint32_t& width, uint32_t& height) const;
    // Tryby fullscreen zgłoszone przez SDL dla ekranu, na którym jest okno (bez duplikatów).
    std::vector<std::array<int, 2>> fullscreenDisplayModes() const;

private:
    SDL_Window* window_ = nullptr;
    SDL_Cursor* invisibleCursor_ = nullptr;
    bool shouldClose_ = false;
    bool resized_ = false;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t preferredWidth_ = 0;    // rozmiar wybrany przez grę (okno / tryb fullscreen)
    uint32_t preferredHeight_ = 0;
    bool applyFullscreenMode(uint32_t width, uint32_t height);

    InputSnapshot input_;
    std::unique_ptr<GamepadDevice> gamepad_;   // żyje między SDL_Init a SDL_Quit
    bool guiCursorVisible_ = false;
    bool systemCursorShown_ = true;
    bool pointerGrabbed_ = false;
    bool grabOnClick_ = true;
    float wheelRemainder_ = 0.0f;   // ułamki, które nie dały jeszcze pełnego ząbka / piksela (takeWholeSteps)
    float motionRemainderX_ = 0.0f, motionRemainderY_ = 0.0f;
    bool fullscreen_ = false;
};

} // namespace engine3d
