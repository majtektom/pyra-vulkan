#include "feature/gui/gui_button.h"
#include "feature/gui/gui_renderer.h"

namespace engine3d {

GuiButton::GuiButton(GuiWindow* parent, const std::string& name, int x, int y, int w, int h)
    : GuiWidget(parent), name_(name), text_(name), x_(x), y_(y), w_(w), h_(h) {
    color_ = theme().controlBg;
}

GuiButton::~GuiButton() = default;

bool GuiButton::isHovered(int mx, int my) const {
    return mx >= x_ && mx <= x_ + w_ && my >= y_ && my <= y_ + h_;
}

void GuiButton::update(int mx, int my, bool leftClicked, bool, int) {
    bool h = isHovered(mx, my);
    if (h != hovered_) {
        hovered_ = h;
        color_ = h ? theme().controlHover : theme().controlBg;
    }
    if (hovered_ && leftClicked && onClick_) onClick_();
}

void GuiButton::draw(GuiRenderer& r, TextDrawFn textFn, int winX, int winY, float sw, float sh) const {
    const GuiTheme& t = theme();
    int ax = winX + x_, ay = winY + y_;
    // Obramowanie
    r.addRectPx(ax - t.border, ay - t.border, w_ + t.border * 2, h_ + t.border * 2, t.controlBorder, sw, sh);
    // Wypełnienie
    r.addRectPx(ax, ay, w_, h_, color_, sw, sh);

    float fontAscent = 28.0f * 0.6f * 0.7f;
    float baseline = float(ay) + (float(h_) + fontAscent) * 0.5f;
    textFn(text_, float(ax + 5), baseline, 0.6f, t.text);
}

} // namespace engine3d
