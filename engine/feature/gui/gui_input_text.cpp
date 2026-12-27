#include "feature/gui/gui_input_text.h"
#include "feature/gui/gui_renderer.h"

namespace engine3d {

// Pole tekstowe (np. konsola): pokazuje ostatnią linię historii.
GuiInputText::GuiInputText(GuiWindow* parent, const std::string& name, int x, int y, int w, int h)
    : GuiWidget(parent), name_(name), x_(x), y_(y), w_(w), h_(h) {
    color_ = theme().controlBg;
}

GuiInputText::~GuiInputText() = default;

bool GuiInputText::isHovered(int mx, int my) const {
    return mx >= x_ && mx <= x_ + w_ && my >= y_ && my <= y_ + h_;
}

// Tylko podświetlenie pod kursorem (tekst wpisuje gra przez zdarzenia klawiatury).
void GuiInputText::update(int mx, int my, bool, bool, int) {
    bool h = isHovered(mx, my);
    if (h != hovered_) {
        hovered_ = h;
        color_ = h ? theme().controlHover : theme().controlBg;
    }
}

// Ramka, tło i bieżący tekst.
void GuiInputText::draw(GuiRenderer& r, TextDrawFn textFn, int winX, int winY, float sw, float sh) const {
    const GuiTheme& t = theme();
    int ax = winX + x_, ay = winY + y_;
    r.addRectPx(ax - t.border, ay - t.border, w_ + t.border * 2, h_ + t.border * 2, t.controlBorder, sw, sh);
    r.addRectPx(ax, ay, w_, h_, color_, sw, sh);
    textFn(history_[0], float(ax + 5), guiCenteredBaseline(float(ay), float(h_), 0.6f), 0.6f, t.text);
}

} // namespace engine3d
