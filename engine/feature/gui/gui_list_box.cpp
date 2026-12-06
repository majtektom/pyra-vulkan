#include "feature/gui/gui_list_box.h"
#include "feature/gui/gui_renderer.h"
#include <algorithm>

namespace engine3d {

GuiListBox::GuiListBox(GuiWindow* parent, const std::string& name, int x, int y, int w, int h)
    : GuiWidget(parent), name_(name), x_(x), y_(y), w_(w), h_(h) {}

GuiListBox::~GuiListBox() = default;

bool GuiListBox::isHovered(int mx, int my) const {
    return mx >= x_ && mx <= x_ + w_ && my >= y_ && my <= y_ + h_;
}

int GuiListBox::visibleItems() const {
    return std::max(1, h_ / kItemHeight);
}

// Zaznacza pozycję i przewija listę tak, żeby była widoczna (-1 - brak zaznaczenia).
void GuiListBox::setSelected(int index) {
    if (index < 0 || index >= (int)items_.size()) {
        selected_ = -1;
        return;
    }
    selected_ = index;
    const int visible = visibleItems();
    if (selected_ < scroll_) scroll_ = selected_;
    else if (selected_ >= scroll_ + visible) scroll_ = selected_ - visible + 1;
}

// Kółko myszy przewija listę, kliknięcie zaznacza wiersz pod kursorem (wiersz = (y - góra) / wysokość wiersza + przewinięcie).
void GuiListBox::update(int mx, int my, bool leftClicked, bool, int wheelDelta) {
    if (!isHovered(mx, my)) { hoveredIdx_ = -1; return; }
    const int visible = visibleItems();
    const int maxScroll = std::max(0, (int)items_.size() - visible);
    if (wheelDelta != 0) scroll_ = std::clamp(scroll_ - wheelDelta, 0, maxScroll);

    const int row = (my - y_) / kItemHeight;
    hoveredIdx_ = (row >= 0 && row < visible) ? scroll_ + row : -1;
    if (hoveredIdx_ >= (int)items_.size()) hoveredIdx_ = -1;
    if (leftClicked && hoveredIdx_ >= 0) {
        selected_ = hoveredIdx_;
        if (onSelect_) onSelect_(items_[selected_]);
    }
}

// Ramka, tło i widoczne wiersze (zaznaczony i najechany wyróżnione kolorem).
void GuiListBox::draw(GuiRenderer& r, TextDrawFn textFn, int winX, int winY, float sw, float sh) const {
    const GuiTheme& t = theme();
    int ax = winX + x_, ay = winY + y_;
    // Obramowanie
    r.addRectPx(ax - t.border, ay - t.border, w_ + t.border * 2, h_ + t.border * 2, t.controlBorder, sw, sh);
    // Wypełnienie
    r.addRectPx(ax, ay, w_, h_, t.windowBg, sw, sh);

    const float fontAscent = 28.0f * 0.5f * 0.7f;
    const float baselineOffset = (float(kItemHeight) + fontAscent) * 0.5f;
    const int visible = visibleItems();

    for (int row = 0; row < visible; ++row) {
        const int i = scroll_ + row;
        if (i >= (int)items_.size()) break;
        const float iy = float(ay + row * kItemHeight);
        if (i == selected_) {
            r.addRectPx(ax, (int)iy, w_, kItemHeight, t.listSelection, sw, sh);
        } else if (i == hoveredIdx_) {
            r.addRectPx(ax, (int)iy, w_, kItemHeight, t.listHover, sw, sh);
        }
        textFn(items_[i], float(ax + 5), iy + baselineOffset, 0.5f, i == selected_ ? t.accent : t.text);
    }

    // Pasek przewijania, gdy pozycji jest więcej niż miejsca.
    const int count = static_cast<int>(items_.size());
    if (count > visible) {
        const int barH = std::max(20, h_ * visible / count);
        const int barY = ay + (h_ - barH) * scroll_ / std::max(1, count - visible);
        r.addRectPx(ax + w_ - 6, barY, 4, barH, t.scrollThumb, sw, sh);
    }
}

} // namespace engine3d
