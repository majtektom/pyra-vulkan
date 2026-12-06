#include "feature/gui/gui_scroll_bar.h"
#include "feature/gui/gui_renderer.h"
#include <algorithm>

namespace engine3d {

// Pionowy pasek przewijania (szerokość 16 px), wartość 0..maxVal.
GuiScrollBar::GuiScrollBar(GuiWindow* parent, const std::string& name, int x, int y, int h, int maxVal)
    : GuiWidget(parent), name_(name), x_(x), y_(y), h_(h), max_(maxVal) {
    color_ = theme().controlActive;
}
GuiScrollBar::~GuiScrollBar() = default;

bool GuiScrollBar::isHovered(int mx, int my) const { return mx >= x_ && mx <= x_ + 16 && my >= y_ && my <= y_ + h_; }

// Kółko myszy albo przeciąganie zmienia wartość (pozycja kursora na pasku -> wartość proporcjonalnie).
void GuiScrollBar::update(int mx, int my, bool, bool leftDown, int wheelDelta) {
    bool h = isHovered(mx, my);
    if (h != hovered_) {
        hovered_ = h;
        color_ = h ? theme().controlHover : theme().controlActive;
    }
    if (isHovered(mx, my) && wheelDelta != 0) {
        value_ = std::clamp(value_ - wheelDelta, 0, max_);
        if (onChange_) onChange_(value_);
    }
    if (leftDown && isHovered(mx, my)) {
        float t = float(my - y_) / float(h_);
        value_ = int(t * float(max_));
        value_ = std::clamp(value_, 0, max_);
        if (onChange_) onChange_(value_);
    }
}

// Tor paska i suwak w miejscu odpowiadającym wartości.
void GuiScrollBar::draw(GuiRenderer& r, TextDrawFn, int winX, int winY, float sw, float sh) const {
    const GuiTheme& th = theme();
    int ax = winX + x_, ay = winY + y_;
    // Tło suwaka — obramowanie i wypełnienie
    r.addRectPx(ax - th.border, ay - th.border, 16 + th.border * 2, h_ + th.border * 2, th.controlBorder, sw, sh);
    r.addRectPx(ax, ay, 16, h_, th.trackBg, sw, sh);

    float t = max_ > 0 ? float(value_) / float(max_) : 0.0f;
    float thumbH = float(h_) * 0.2f;
    float thumbY = float(ay) + t * (float(h_) - thumbH);
    // Suwak (thumb) — obramowanie i wypełnienie
    r.addRectPx(ax - th.border, int(thumbY) - th.border, 16 + th.border * 2, int(thumbH) + th.border * 2,
                th.controlBorder, sw, sh);
    r.addRectPx(ax, int(thumbY), 16, int(thumbH), color_, sw, sh);
}

} // namespace engine3d
