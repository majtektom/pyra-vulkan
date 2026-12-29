#include "platform/gamepad_mapper.h"

#include <SDL3/SDL_scancode.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/math.h"
#include "platform/platform.h"

namespace engine3d {

namespace {
constexpr float kAxisPressed = 0.5f;     // od tylu spust liczy się jako wciśnięty
constexpr float kWheelSpeed = 12.0f;     // ząbki kółka na sekundę przy pełnym wychyle

// Osie X i Y wybranej gałki.
std::pair<PadAxis, PadAxis> axesOf(GamepadLayout::Stick stick) {
    return stick == GamepadLayout::Stick::Left ? std::pair{PadAxis::LeftX, PadAxis::LeftY} : std::pair{PadAxis::RightX, PadAxis::RightY};
}

// Krzywa czułości: kwadrat wychyłu ze znakiem - mały ruch gałki celuje precyzyjnie, pełny obraca szybko.
float curve(float v) { return v * std::abs(v); }
} // namespace

// Układ gry z kamerą obracaną myszą.
GamepadLayout GamepadLayout::game() {
    GamepadLayout layout;
    layout.look = Stick::Right;
    layout.key(PadButton::Menu, SDL_SCANCODE_ESCAPE);
    return layout;
}

// Układ okien i menu z kursorem.
GamepadLayout GamepadLayout::menu() {
    GamepadLayout layout;
    layout.cursor = Stick::Left;
    layout.wheel = Stick::Right;
    layout.mouse(PadButton::A, 0).mouse(PadButton::X, 1);
    layout.key(PadButton::Menu, SDL_SCANCODE_ESCAPE);
    return layout;
}

// Nowy układ gry; przyciski trzymane w chwili zmiany czekają na puszczenie.
void GamepadMapper::setGameLayout(GamepadLayout layout) {
    game_ = std::move(layout);
    layoutChanged_ = true;
}

// Nowy układ okien (działa, gdy GUI pokazuje kursor); reszta jak wyżej.
void GamepadMapper::setCursorLayout(GamepadLayout layout) {
    cursor_ = std::move(layout);
    layoutChanged_ = true;
}

// Kolejno: wybór układu, przyciski i spusty -> klawisze, gałki -> ruch myszy, kursor, kółko. Klawiatura i mysz działają
// cały czas - pad tylko dodaje swoje wciśnięcia.
void GamepadMapper::apply(InputSnapshot& in, const GamepadState& pad, bool cursorVisible, float deltaSeconds, float screenW, float screenH) {
    in.gamepad = pad;
    in.padCursor = false;
    const bool mouseMoved = in.mouseX != lastMouseX_ || in.mouseY != lastMouseY_;
    lastMouseX_ = in.mouseX;
    lastMouseY_ = in.mouseY;
    if (mouseMoved || !pad.connected) padMovesCursor_ = false;   // prawdziwa mysz odbiera kursor padowi

    const GamepadLayout& layout = cursorVisible ? cursor_ : game_;
    if (cursorVisible != cursorWasVisible_ || layoutChanged_) {
        blockedButtons_ = pad.buttons;
        for (size_t i = 0; i < blockedAxes_.size(); ++i) blockedAxes_[i] = pad.axes[i] > kAxisPressed;
        cursorWasVisible_ = cursorVisible;
        layoutChanged_ = false;
    }
    if (!pad.connected) return;
    for (size_t i = 0; i < blockedButtons_.size(); ++i) blockedButtons_[i] = blockedButtons_[i] && pad.buttons[i];
    for (size_t i = 0; i < blockedAxes_.size(); ++i) blockedAxes_[i] = blockedAxes_[i] && pad.axes[i] > kAxisPressed;

    auto buttonDown = [&](PadButton b) { return pad.down(b) && !blockedButtons_[static_cast<size_t>(b)]; };
    // Skrót z trzymanym przyciskiem ma pierwszeństwo: View + A nie może zadziałać też jako samo A.
    auto takenByCombo = [&](PadButton b) {
        return std::any_of(layout.bindings.begin(), layout.bindings.end(), [&](const GamepadLayout::Binding& other) {
            return other.button == b && other.modifier != PadButton::None && buttonDown(other.modifier);
        });
    };
    auto useAxis = [&](PadAxis a) { return std::exchange(in.gamepad.axes[static_cast<size_t>(a)], 0.0f); };

    for (const GamepadLayout::Binding& b : layout.bindings) {
        bool down = false;
        if (b.axis != PadAxis::Count) {
            const size_t axis = static_cast<size_t>(b.axis);
            down = pad.axes[axis] > kAxisPressed && !blockedAxes_[axis];
            useAxis(b.axis);
        } else if (b.modifier != PadButton::None) {
            down = buttonDown(b.modifier) && buttonDown(b.button);
        } else {
            down = buttonDown(b.button) && !takenByCombo(b.button);
        }
        if (!down) continue;
        if (b.key >= 0 && b.key < 256) in.keys[b.key] = true;
        if (b.mouseButton >= 0 && b.mouseButton < 5) in.mouseButtons[b.mouseButton] = true;
    }

    if (layout.look != GamepadLayout::Stick::None) {
        const auto [ax, ay] = axesOf(layout.look);
        in.mouseDeltaX += takeWholeSteps(remainderX_, curve(useAxis(ax)) * layout.lookSpeed * deltaSeconds);
        in.mouseDeltaY += takeWholeSteps(remainderY_, -curve(useAxis(ay)) * layout.lookSpeed * deltaSeconds);
    }
    if (layout.cursor != GamepadLayout::Stick::None) {
        const auto [ax, ay] = axesOf(layout.cursor);
        const float x = useAxis(ax), y = useAxis(ay);
        moveCursor(in, x, y, layout, deltaSeconds, screenW, screenH);
    }
    if (layout.wheel != GamepadLayout::Stick::None) {
        const float steps = curve(useAxis(axesOf(layout.wheel).second)) * kWheelSpeed * deltaSeconds;
        in.mouseWheelF += steps;
        in.mouseWheel += takeWholeSteps(wheelRemainder_, steps);
    }
}

// Kursor prowadzony gałką: rusza z miejsca, w którym zostawiła go mysz (albo ze środka, gdy mysz się jeszcze nie ruszyła),
// i nie wychodzi poza okno. Gra widzi go jak pozycję i ruch myszy.
void GamepadMapper::moveCursor(InputSnapshot& in, float x, float y, const GamepadLayout& layout, float deltaSeconds, float screenW, float screenH) {
    if (screenW < 1.0f || screenH < 1.0f) return;
    if (!padMovesCursor_) {
        if (x == 0.0f && y == 0.0f) return;
        padMovesCursor_ = true;
        const bool mouseUnused = in.mouseX == 0 && in.mouseY == 0;
        cursorX_ = mouseUnused ? screenW * 0.5f : static_cast<float>(in.mouseX);
        cursorY_ = mouseUnused ? screenH * 0.5f : static_cast<float>(in.mouseY);
    }
    const int oldX = static_cast<int>(cursorX_), oldY = static_cast<int>(cursorY_);
    const float step = layout.cursorSpeed * screenH * deltaSeconds;
    cursorX_ = std::clamp(cursorX_ + curve(x) * step, 0.0f, screenW - 1.0f);
    cursorY_ = std::clamp(cursorY_ - curve(y) * step, 0.0f, screenH - 1.0f);
    in.mouseX = static_cast<int>(cursorX_);
    in.mouseY = static_cast<int>(cursorY_);
    in.mouseDeltaX += in.mouseX - oldX;
    in.mouseDeltaY += in.mouseY - oldY;
    in.padCursor = true;
}

} // namespace engine3d
