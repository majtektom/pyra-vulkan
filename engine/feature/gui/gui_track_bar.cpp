#include "feature/gui/gui_track_bar.h"
#include "feature/gui/gui_renderer.h"
#include <algorithm>

namespace engine3d {

// Suwak poziomy z wartością całkowitą minVal..maxVal (start - środek).
GuiTrackBar::GuiTrackBar(GuiWindow* parent, const std::string& name, int x, int y, int w, int minVal, int maxVal)
    : GuiWidget(parent), name_(name), x_(x), y_(y), w_(w), min_(minVal), max_(maxVal), value_((minVal+maxVal)/2) {
    color_ = theme().controlActive;
}
GuiTrackBar::~GuiTrackBar() = default;

bool GuiTrackBar::isHovered(int mx, int my) const { return mx >= x_ && mx <= x_ + w_ && my >= y_ - 5 && my <= y_ + 20; }

// Przytrzymany przycisk myszy nad suwakiem: wartość z pozycji kursora na torze (proporcja), onChange przy zmianie.
void GuiTrackBar::update(int mx, int my, bool, bool leftDown, int) {
    bool h = isHovered(mx, my);
    if (h != hovered_) {
        hovered_ = h;
        color_ = h ? theme().controlHover : theme().controlActive;
    }
    if (leftDown && isHovered(mx, my)) {
        float t = float(mx - x_) / float(w_);
        value_ = int(min_ + t * float(max_ - min_));
        value_ = std::clamp(value_, min_, max_);
        if (onChange_) onChange_(value_);
    }
}

// Tor i uchwyt w miejscu wartości.
void GuiTrackBar::draw(GuiRenderer& r, TextDrawFn, int winX, int winY, float sw, float sh) const {
    const GuiTheme& th = theme();
    int ax = winX + x_, ay = winY + y_;
    int trackH = 6, trackY = ay + 7;
    // Tor — obramowanie
    r.addRectPx(ax - th.border, trackY - th.border, w_ + th.border * 2, trackH + th.border * 2, th.controlBorder, sw, sh);
    // Tor — wypełnienie
    r.addRectPx(ax, trackY, w_, trackH, th.trackBg, sw, sh);

    float t = float(value_ - min_) / float(std::max(1, max_ - min_));
    float handleX = float(ax) + t * float(w_);
    int hw = 5, hh = 20;
    // Uchwyt — obramowanie
    r.addRectPx(int(handleX) - hw - th.border, ay - th.border, hw * 2 + th.border * 2, hh + th.border * 2,
                th.controlBorder, sw, sh);
    // Uchwyt — wypełnienie
    r.addRectPx(int(handleX) - hw, ay, hw * 2, hh, color_, sw, sh);
}

} // namespace engine3d
