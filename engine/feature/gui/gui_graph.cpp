#include "feature/gui/gui_graph.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "feature/gui/gui_renderer.h"

namespace engine3d {

namespace {
// Liczba na osi wykresu: od 1000 skrótem "1.5k".
std::string formatValue(float v) {
    char buf[32];
    if (v >= 1000.0f) std::snprintf(buf, sizeof(buf), "%.1fk", v / 1000.0f);
    else std::snprintf(buf, sizeof(buf), "%.0f", v);
    return buf;
}

// Odcinek z małych kwadratów 2x2 px (GuiRenderer ma tylko prostokąty) - krok co piksel wzdłuż dłuższej osi.
void drawLine(GuiRenderer& r, int x0, int y0, int x1, int y1, std::array<float, 4> color, float sw, float sh) {
    const int dx = std::abs(x1 - x0), dy = std::abs(y1 - y0);
    const int steps = std::max(dx, dy);
    if (steps <= 0) {
        r.addRectPx(x0, y0, 2, 2, color, sw, sh);
        return;
    }
    for (int i = 0; i <= steps; i += 2) {
        r.addRectPx(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps, 2, 2, color, sw, sh);
    }
}
} // namespace

void GuiGraph::draw(GuiRenderer& r, TextDrawFn textFn, int x, int y, int w, int h, float screenW, float screenH) const {
    const GuiTheme& t = GuiTheme::defaults();
    auto px = [&](int pxX, int pxY, int pxW, int pxH, std::array<float, 4> c) {
        r.addRectPx(x + pxX, y + pxY, pxW, pxH, c, screenW, screenH);
    };
    auto text = [&](const std::string& s, int tx, int ty, float scale, std::array<float, 4> c) {
        textFn(s, float(x + tx), float(y + ty), scale, c);
    };

    px(0, 0, w, h, {0.055f, 0.045f, 0.032f, 0.98f});
    px(0, 0, w, 1, t.controlBorder);
    px(0, h - 1, w, 1, t.controlBorder);
    px(0, 0, 1, h, t.controlBorder);
    px(w - 1, 0, 1, h, t.controlBorder);
    text(title_, 8, 18, 0.5f, t.accent);

    size_t sampleCount = 0;
    float maxV = fixedMax_;
    for (const auto& ser : series_) {
        sampleCount = std::max(sampleCount, ser.values.size());
        for (float v : ser.values) maxV = std::max(maxV, v);
    }
    if (sampleCount < 2) {
        text("Zbieram dane do wykresu...", 12, 44, 0.48f, t.textDim);
        return;
    }
    maxV = std::max(1.0f, maxV * 1.12f);

    const int plotX = 44, plotY = 28, plotW = w - 58, plotH = h - 62;
    for (int i = 0; i <= 4; ++i) {
        const int gy = plotY + plotH * i / 4;
        px(plotX, gy, plotW, 1, {0.25f, 0.22f, 0.16f, 1.0f});
        text(formatValue(maxV * (1.0f - static_cast<float>(i) / 4.0f)), 3, gy + 4, 0.4f, t.textDim);
    }

    const float denominator = static_cast<float>(sampleCount - 1);
    for (const auto& ser : series_) {
        if (ser.values.empty()) continue;
        for (size_t i = 1; i < ser.values.size(); ++i) {
            const int x0 = plotX + static_cast<int>(static_cast<float>(i - 1) / denominator * static_cast<float>(plotW));
            const int x1 = plotX + static_cast<int>(static_cast<float>(i) / denominator * static_cast<float>(plotW));
            const int y0 = plotY + plotH - static_cast<int>(ser.values[i - 1] / maxV * static_cast<float>(plotH));
            const int y1 = plotY + plotH - static_cast<int>(ser.values[i] / maxV * static_cast<float>(plotH));
            drawLine(r, x + x0, y + y0, x + x1, y + y1, ser.color, screenW, screenH);
        }
        px(plotX + static_cast<int>(static_cast<float>(ser.values.size() - 1) / denominator * static_cast<float>(plotW)),
           plotY + plotH - static_cast<int>(ser.values.back() / maxV * static_cast<float>(plotH)), 2, 2, ser.color);
    }

    if (!xLeft_.empty()) text(xLeft_, plotX, plotY + plotH + 15, 0.38f, t.textDim);
    if (!xRight_.empty()) text(xRight_, plotX + plotW - 44, plotY + plotH + 15, 0.38f, t.textDim);

    int lx = 8;
    for (const auto& ser : series_) {
        px(lx, h - 16, 9, 9, ser.color);
        text(ser.label, lx + 13, h - 8, 0.4f, t.text);
        lx += 13 + static_cast<int>(ser.label.size()) * 7 + 16;
    }
}

} // namespace engine3d
