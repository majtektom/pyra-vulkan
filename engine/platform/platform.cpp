#include "platform/platform.h"
#include "core/math.h"
#include "core/logger.h"

#include <SDL3/SDL.h>
#if ENGINE3D_HAS_TTF
#include <SDL3_ttf/SDL_ttf.h>
#endif
#include <algorithm>
#include <stdexcept>

namespace engine3d {

// Uruchamia SDL3 (wideo i zdarzenia, opcjonalnie SDL3_ttf), tworzy okno z obsługą Vulkana (SDL_WINDOW_VULKAN -
// SDL przygotuje powierzchnię dla swapchaina) i niewidzialny kursor 1x1 do trybu "myszy w grze".
Platform::Platform(const std::string& title, uint32_t width, uint32_t height)
    : width_(width), height_(height), preferredWidth_(width), preferredHeight_(height) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        throw std::runtime_error(std::string("nie udało się uruchomić SDL3: ") + SDL_GetError());
    }
#if ENGINE3D_HAS_TTF
    TTF_Init();
#endif

    window_ = SDL_CreateWindow(title.c_str(), static_cast<int>(width), static_cast<int>(height),
                                SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    if (!window_) {
        SDL_Quit();
        throw std::runtime_error(std::string("nie udało się utworzyć okna SDL3: ") + SDL_GetError());
    }

    SDL_SetWindowRelativeMouseMode(window_, false);

    // Tworzenie niewidzialnego kursora (1x1 przezroczysta bitmapa)
    uint8_t blankData[4] = {0, 0, 0, 0};
    SDL_Surface* surface = SDL_CreateSurfaceFrom(1, 1, SDL_PIXELFORMAT_RGBA8888, blankData, 4);
    if (surface) {
        invisibleCursor_ = SDL_CreateColorCursor(surface, 0, 0);
        SDL_DestroySurface(surface);
    }

    SDL_ShowWindow(window_);
    gamepad_ = std::make_unique<GamepadDevice>();
}

// Sprząta w odwrotnej kolejności: kursor, okno, biblioteki SDL.
Platform::~Platform() {
    gamepad_.reset();
    if (invisibleCursor_) {
        SDL_DestroyCursor(invisibleCursor_);
    }
    if (window_) {
        SDL_DestroyWindow(window_);
    }
#if ENGINE3D_HAS_TTF
    TTF_Quit();
#endif
    SDL_Quit();
}

// Raz na klatkę: zbiera zdarzenia SDL do migawki wejścia `input_` (stan klawiszy i przycisków, ruch i kółko myszy -
// ruch i kółko zerowane na początku, bo to przyrosty z tej klatki), zmiany rozmiaru okna i żądanie zamknięcia.
// Stan klawiszy trzymamy sami (zdarzenia DOWN/UP), więc gra pyta o niego w dowolnej chwili klatki.
void Platform::processEvents() {
    input_.mouseDeltaX = 0;
    input_.mouseDeltaY = 0;
    input_.mouseWheel = 0;
    input_.mouseWheelF = 0.0f;

    gamepad_->beginFrame();
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        gamepad_->handleEvent(event);
        switch (event.type) {
        case SDL_EVENT_QUIT:
            shouldClose_ = true;
            break;
        case SDL_EVENT_WINDOW_RESIZED:
            width_ = static_cast<uint32_t>(event.window.data1);
            height_ = static_cast<uint32_t>(event.window.data2);
            if (!fullscreen_) {
                preferredWidth_ = width_;
                preferredHeight_ = height_;
            }
            resized_ = true;
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_RESTORED:
            // Rozmiar w pikselach (HiDPI) lub powrót z minimalizacji — swapchain do przebudowy.
            resized_ = true;
            break;
        case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
            fullscreen_ = true;
            break;
        case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
            fullscreen_ = false;
            break;
        case SDL_EVENT_KEY_DOWN: {
            SDL_Scancode sc = event.key.scancode;
            const int keyIndex = static_cast<int>(sc);
            if (keyIndex >= 0 && keyIndex < 256) {
                input_.keys[keyIndex] = true;
            }
            break;
        }
        case SDL_EVENT_KEY_UP: {
            SDL_Scancode sc = event.key.scancode;
            const int keyIndex = static_cast<int>(sc);
            if (keyIndex >= 0 && keyIndex < 256) {
                input_.keys[keyIndex] = false;
            }
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (!pointerGrabbed_ && grabOnClick_) {
                grabPointer(true);
            }
            if (event.button.button == SDL_BUTTON_LEFT)  input_.mouseButtons[0] = true;
            if (event.button.button == SDL_BUTTON_RIGHT) input_.mouseButtons[1] = true;
            if (event.button.button == SDL_BUTTON_MIDDLE) input_.mouseButtons[2] = true;
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (event.button.button == SDL_BUTTON_LEFT)  input_.mouseButtons[0] = false;
            if (event.button.button == SDL_BUTTON_RIGHT) input_.mouseButtons[1] = false;
            if (event.button.button == SDL_BUTTON_MIDDLE) input_.mouseButtons[2] = false;
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (pointerGrabbed_) {
                input_.mouseDeltaX += takeWholeSteps(motionRemainderX_, event.motion.xrel);
                input_.mouseDeltaY += takeWholeSteps(motionRemainderY_, event.motion.yrel);
            }
            input_.mouseX = static_cast<int>(event.motion.x);
            input_.mouseY = static_cast<int>(event.motion.y);
            break;
        case SDL_EVENT_MOUSE_WHEEL:
        {
            // SDL3 raportuje kółko jako float - precyzyjne myszy i touchpady dają ułamki,
            // które przy rzutowaniu na int ginęły. Akumulujemy resztę między zdarzeniami.
            float wy = event.wheel.y;
            if (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) wy = -wy;
            input_.mouseWheelF += wy;
            input_.mouseWheel += takeWholeSteps(wheelRemainder_, wy);
        }
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            if (pointerGrabbed_) {
                grabPointer(false);
            }
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            if (!pointerGrabbed_) {
                std::fill(std::begin(input_.keys), std::end(input_.keys), false);
            }
            break;
        }
    }
}

// Tryb "mysz w grze" (kamera FPS): SDL podaje tylko ruch względny, kursor znika i nie wychodzi z okna.
void Platform::grabPointer(bool grab) {
    if (grab == pointerGrabbed_) return;
    pointerGrabbed_ = grab;
    if (grab) {
        SDL_SetWindowRelativeMouseMode(window_, true);
        if (invisibleCursor_) {
            SDL_SetCursor(invisibleCursor_);
        }
    } else {
        SDL_SetWindowRelativeMouseMode(window_, false);
        SDL_SetCursor(SDL_GetDefaultCursor());
    }
}

bool Platform::shouldClose() const { return shouldClose_; }
bool Platform::wasResized() const { return resized_; }
bool Platform::isMinimized() const {
    return window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0;
}
void Platform::clearResizeFlag() { resized_ = false; }
uint32_t Platform::width() const { return width_; }
uint32_t Platform::height() const { return height_; }

SDL_Window* Platform::nativeWindow() const { return window_; }

// Właściwości okna SDL3 aktualizowane przez SDL po zdarzeniu SDL_EVENT_WINDOW_HDR_STATE_CHANGED.
bool Platform::windowHdrEnabled() const {
    return window_ && SDL_GetBooleanProperty(SDL_GetWindowProperties(window_), SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false);
}
// Zapas jasności HDR (szczyt / biel SDR) ekranu z oknem; 1, gdy ekran nie ma HDR albo SDL tego nie wie.
float Platform::windowHdrHeadroom() const {
    if (!window_) return 1.0f;
    return SDL_GetFloatProperty(SDL_GetWindowProperties(window_), SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.0f);
}

// Pełny ekran w rozdzielczości wybranej przez grę (albo pełny ekran pulpitu, gdy takiego trybu nie ma); powrót do
// okna przywraca zapamiętany rozmiar i środkuje okno.
void Platform::setFullscreen(bool fullscreen) {
    if (!window_ || fullscreen_ == fullscreen) return;
    if (fullscreen) {
        // Przed wejściem ustawiamy tryb wybrany przez grę; bez tego SDL używa rozdzielczości pulpitu.
        if (!applyFullscreenMode(preferredWidth_, preferredHeight_)) {
            SDL_SetWindowFullscreenMode(window_, nullptr);   // borderless desktop jako bezpieczny fallback
        }
        fullscreen_ = true;
        SDL_SetWindowFullscreen(window_, true);
        SDL_SyncWindow(window_);
    } else {
        fullscreen_ = false;
        SDL_SetWindowFullscreen(window_, false);
        SDL_SetWindowFullscreenMode(window_, nullptr);
        SDL_SetWindowSize(window_, static_cast<int>(preferredWidth_), static_cast<int>(preferredHeight_));
        SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        SDL_SyncWindow(window_);
        width_ = preferredWidth_;
        height_ = preferredHeight_;
        resized_ = true;
    }
}

// Szuka trybu fullscreen najbliższego żądanemu rozmiarowi. Zwraca false, gdy SDL nie zna trybów
// (wtedy zostaje borderless fullscreen pulpitu).
bool Platform::applyFullscreenMode(uint32_t width, uint32_t height) {
    if (!window_) return false;
    SDL_DisplayID display = SDL_GetDisplayForWindow(window_);
    if (display == 0) display = SDL_GetPrimaryDisplay();
    if (display == 0) return false;

    SDL_DisplayMode closest{};
    if (!SDL_GetClosestFullscreenDisplayMode(display, static_cast<int>(width), static_cast<int>(height), 0.0f,
                                             false, &closest)) {
        LOG_WARN("[platforma] brak trybu fullscreen dla {}x{}: {}", width, height, SDL_GetError());
        return false;
    }
    if (!SDL_SetWindowFullscreenMode(window_, &closest)) {
        LOG_WARN("[platforma] nie można ustawić trybu fullscreen {}x{}: {}", closest.w, closest.h, SDL_GetError());
        return false;
    }
    LOG_INFO("[platforma] pełny ekran: żądano {}x{}, wybrano {}x{}", width, height, closest.w, closest.h);
    width_ = static_cast<uint32_t>(closest.w);
    height_ = static_cast<uint32_t>(closest.h);
    resized_ = true;
    return true;
}

bool Platform::isFullscreen() const { return fullscreen_; }

void Platform::setWindowSize(uint32_t width, uint32_t height) {
    if (!window_ || width == 0 || height == 0) return;
    preferredWidth_ = width;
    preferredHeight_ = height;
    if (fullscreen_) {
        // W pełnym ekranie SDL_SetWindowSize nie zmienia trybu wyświetlania - wybieramy tryb fullscreen.
        if (applyFullscreenMode(width, height)) {
            SDL_SyncWindow(window_);
            resized_ = true;
        }
        return;
    }
    SDL_SetWindowSize(window_, static_cast<int>(width), static_cast<int>(height));
    SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_SyncWindow(window_);
    width_ = width;
    height_ = height;
    resized_ = true;
}

bool Platform::usableDisplaySize(uint32_t& width, uint32_t& height) const {
    if (!window_) return false;
    const SDL_DisplayID display = SDL_GetDisplayForWindow(window_);
    SDL_Rect r{};
    if (display == 0 || !SDL_GetDisplayUsableBounds(display, &r)) return false;
    width = static_cast<uint32_t>(r.w);
    height = static_cast<uint32_t>(r.h);
    return true;
}

std::vector<std::array<int, 2>> Platform::fullscreenDisplayModes() const {
    std::vector<std::array<int, 2>> modes;
    if (!window_) return modes;
    SDL_DisplayID display = SDL_GetDisplayForWindow(window_);
    if (display == 0) display = SDL_GetPrimaryDisplay();
    if (display == 0) return modes;
    int count = 0;
    SDL_DisplayMode** list = SDL_GetFullscreenDisplayModes(display, &count);
    if (!list) return modes;
    for (int i = 0; i < count; ++i) {
        if (!list[i] || list[i]->w <= 0 || list[i]->h <= 0) continue;
        const std::array<int, 2> mode{list[i]->w, list[i]->h};
        if (std::find(modes.begin(), modes.end(), mode) == modes.end()) modes.push_back(mode);
    }
    SDL_free(list);
    return modes;
}

// Migawka wejścia na tę klatkę: klawiatura i mysz zebrane w processEvents oraz bieżący stan pada.
InputSnapshot Platform::pollInput() {
    input_.gamepad = gamepad_->state();
    return input_;
}

// Pokazuje albo chowa kursor systemowy; SDL woła tylko przy zmianie.
void Platform::showSystemCursor(bool show) {
    if (show == systemCursorShown_) return;
    systemCursorShown_ = show;
    if (show) SDL_ShowCursor();
    else SDL_HideCursor();
}

}  // namespace engine3d
