#pragma once

#include <span>

#include "platform/platform.h"

namespace engine3d {

class GuiMgr;

// Wiersz pomocy pada: przycisk i co robi w tej grze.
struct GamepadHelpRow {
    const char* button;
    const char* action;
};

// Pomoc w grze ma dwie listy: klawiatury i pada. Ta, którą gracz otworzył (klawiszem czy przyciskiem View), jest pokazana;
// otwarcie drugiej podmienia listę zamiast ją zamykać.
inline void toggleHelp(bool& shown, bool& padList, const InputSnapshot& in) {
    const bool fromPad = in.gamepad.down(PadButton::View);
    shown = !shown || padList != fromPad;
    padList = fromPad;
}

// Okno z układem pada na środku ekranu, rysowane co klatkę (jak HUD). Wymaga GuiMgr::useEngineText.
void drawGamepadHelp(GuiMgr& gui, std::span<const GamepadHelpRow> rows, float screenW, float screenH);

} // namespace engine3d
