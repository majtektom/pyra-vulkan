#include "feature/gui/gui_tabs.h"
#include "feature/gui/gui_renderer.h"
#include <algorithm>

namespace engine3d {

GuiTabs::GuiTabs(GuiWindow* parent, const std::string& name, int x, int y, int w, int h,
                 std::vector<std::string> labels)
    : GuiWidget(parent), name_(name), x_(x), y_(y), w_(w), h_(h), labels_(std::move(labels)) {}

// Wybiera kartę (indeks obcięty do istniejących).
void GuiTabs::setSelected(int index) {
    if (labels_.empty()) return;
    selected_ = std::clamp(index, 0, static_cast<int>(labels_.size()) - 1);
}

// Karta pod kursorem (szerokość karty = szerokość paska / liczba kart); kliknięcie innej woła onChange.
void GuiTabs::update(int mx, int my, bool leftClicked, bool, int) {
    hovered_ = -1;
    if (!labels_.empty() && my >= y_ && my <= y_ + h_ && mx >= x_ && mx <= x_ + w_) {
        const int tabW = std::max(1, w_ / static_cast<int>(labels_.size()));
        hovered_ = std::clamp((mx - x_) / tabW, 0, static_cast<int>(labels_.size()) - 1);
    }
    if (leftClicked && hovered_ >= 0 && hovered_ != selected_) {
        selected_ = hovered_;
        if (onChange_) onChange_(selected_);
    }
}

// Karty obok siebie - wybrana i najechana wyróżnione kolorem.
void GuiTabs::draw(GuiRenderer& r, TextDrawFn textFn, int winX, int winY, float sw, float sh) const {
    const GuiTheme& t = theme();
    const int ax = winX + x_, ay = winY + y_;
    r.addRectPx(ax - t.border, ay - t.border, w_ + t.border * 2, h_ + t.border * 2, t.controlBorder, sw, sh);
    if (labels_.empty()) return;
    const int count = static_cast<int>(labels_.size());
    const int tabW = std::max(1, w_ / count);
    for (int i = 0; i < count; ++i) {
        const bool active = i == selected_;
        const bool hovered = i == hovered_;
        const int tx = ax + i * tabW;
        const int tw = (i + 1 == count) ? (ax + w_ - tx) : tabW;
        std::array<float, 4> bg = active ? t.controlActive : (hovered ? t.controlHover : t.controlBg);
        r.addRectPx(tx, ay, tw, h_, bg, sw, sh);
        if (i > 0) r.addRectPx(tx, ay, 1, h_, t.controlBorder, sw, sh);
        const float baseline = float(ay) + (float(h_) + 28.0f * 0.6f * 0.7f) * 0.5f;
        textFn(labels_[i], float(tx + 8), baseline, 0.55f, active ? t.accent : t.text);
    }
}

} // namespace engine3d
