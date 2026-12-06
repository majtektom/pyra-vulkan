#include "feature/gui/gui_check_box.h"
#include "feature/gui/gui_renderer.h"

namespace engine3d {

// Pole wyboru z napisem obok.
GuiCheckBox::GuiCheckBox(GuiWindow* parent, const std::string& name, int x, int y)
    : GuiWidget(parent), name_(name), text_(name), x_(x), y_(y) {
    color_ = theme().controlBg;
}

GuiCheckBox::~GuiCheckBox() = default;

bool GuiCheckBox::isHovered(int mx, int my) const { return mx >= x_ && mx <= x_ + w() && my >= y_ && my <= y_ + 20; }

// Kliknięcie przełącza zaznaczenie i woła onToggle z nowym stanem.
void GuiCheckBox::update(int mx, int my, bool leftClicked, bool, int) {
    bool h = isHovered(mx, my);
    if (h != hovered_) { hovered_ = h; color_ = h ? theme().controlHover : theme().controlBg; }
    if (hovered_ && leftClicked) { checked_ = !checked_; if (onToggle_) onToggle_(checked_); }
}

// Kwadrat 18x18 (zaznaczony - z mniejszym kwadratem w środku) i napis po prawej.
void GuiCheckBox::draw(GuiRenderer& r, TextDrawFn textFn, int winX, int winY, float sw, float sh) const {
    const GuiTheme& t = theme();
    int ax = winX + x_, ay = winY + y_;
    int boxW = 18, boxH = 18;
    // Obramowanie kwadratu
    r.addRectPx(ax - t.border, ay - t.border, boxW + t.border * 2, boxH + t.border * 2, t.controlBorder, sw, sh);
    // Wypełnienie kwadratu
    r.addRectPx(ax, ay, boxW, boxH, color_, sw, sh);

    if (checked_) {
        r.addRectPx(ax + 4, ay + 4, 10, 10, t.checkMark, sw, sh);
    }

    float fontAscent = 28.0f * 0.6f * 0.7f;
    float baseline = float(ay) + (float(boxH) + fontAscent) * 0.5f;
    textFn(text_, float(ax + 22), baseline, 0.6f, t.text);
}

} // namespace engine3d
