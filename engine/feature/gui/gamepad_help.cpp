#include "feature/gui/gamepad_help.h"

#include <algorithm>

#include "feature/gui/gui.h"

namespace engine3d {

void drawGamepadHelp(GuiMgr& gui, std::span<const GamepadHelpRow> rows, float screenW, float screenH) {
    constexpr float kRow = 26.0f, kText = 0.5f, kHeader = 44.0f;
    const float w = std::min(760.0f, screenW - 20.0f), h = kHeader + kRow * static_cast<float>(rows.size()) + 12.0f;
    const float x = (screenW - w) * 0.5f, y = std::max(10.0f, (screenH - h) * 0.5f);
    gui.addOverlayRect(x, y, w, h, {0.03f, 0.035f, 0.05f, 0.94f}, 0.86f);
    gui.addOverlayText("Sterowanie padem", x + 18.0f, y + 12.0f + gui.letterHeight(0.62f), 0.62f, {1.0f, 0.88f, 0.55f, 1.0f}, 0.85f);
    float baseline = y + kHeader + gui.letterHeight(kText);
    for (const GamepadHelpRow& row : rows) {
        gui.addOverlayText(row.button, x + 18.0f, baseline, kText, {0.6f, 0.85f, 1.0f, 1.0f}, 0.85f);
        gui.addOverlayText(row.action, x + 235.0f, baseline, kText, {0.95f, 0.95f, 0.95f, 1.0f}, 0.85f);
        baseline += kRow;
    }
}

} // namespace engine3d
