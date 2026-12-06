#include "feature/gui/gui_combo_box.h"
#include "feature/gui/gui_renderer.h"

namespace engine3d {

namespace {
constexpr int kItemHeight = 25;
constexpr int kArrowGuard = 22;   // miejsce po prawej na strzałkę rozwijania

// Strzałka (chevron) z małych prostokątów - GUI rysuje tylko prostokąty.
void addChevron(GuiRenderer& r, int cx, int cy, float sw, float sh, std::array<float, 4> color, bool up) {
    for (int i = 0; i < 4; ++i) {
        const int y = up ? cy + 4 - i * 2 : cy - 4 + i * 2;
        r.addRectPx(cx - 7 + i * 2, y, 2, 2, color, sw, sh);
        r.addRectPx(cx + 5 - i * 2, y, 2, 2, color, sw, sh);
    }
}
} // namespace

// Lista rozwijana: pole z wybraną pozycją, po kliknięciu rozwija się lista pod nim.
GuiComboBox::GuiComboBox(GuiWindow* parent, const std::string& name, int x, int y, int w)
    : GuiWidget(parent), name_(name), x_(x), y_(y), w_(w) {
    color_ = theme().controlBg;
}

GuiComboBox::~GuiComboBox() = default;

bool GuiComboBox::isHovered(int mx, int my) const {
    return mx >= x_ && mx <= x_ + w_ && my >= y_ && my <= y_ + h();
}

// Obszar widgetu - rozwinięta lista sięga niżej niż samo pole.
bool GuiComboBox::isInside(int mx, int my) const {
    if (open_) {
        return mx >= x_ && mx <= x_ + w_ && my >= y_ && my <= y_ + h() + (int)items_.size() * kItemHeight;
    }
    return mx >= x_ && mx <= x_ + w_ && my >= y_ && my <= y_ + h();
}

// Klik w pole rozwija/zwija listę, klik w pozycję wybiera ją (onSelect) i zwija listę.
void GuiComboBox::update(int mx, int my, bool leftClicked, bool, int) {
    hovered_ = isHovered(mx, my);
    color_ = hovered_ ? theme().controlHover : theme().controlBg;

    hoveredIdx_ = -1;
    if (open_) {
        const int itemBaseY = y_ + h();
        const int idx = (my - itemBaseY) / kItemHeight;
        if (idx >= 0 && idx < (int)items_.size() && mx >= x_ && mx <= x_ + w_) {
            hoveredIdx_ = idx;
        }

        if (leftClicked) {
            if (hoveredIdx_ >= 0) {
                selected_ = hoveredIdx_;
                open_ = false;
                if (onSelect_) onSelect_(items_[selected_]);
            } else {
                open_ = false;
            }
        }
    } else if (hovered_ && leftClicked) {
        open_ = true;
    }
}

// Pole z wybraną pozycją i strzałką; rozwinięta lista rysowana bliżej (mniejsza głębokość) - nad innymi widgetami.
void GuiComboBox::draw(GuiRenderer& r, TextDrawFn textFn, int winX, int winY, float sw, float sh) const {
    const GuiTheme& t = theme();
    const int ax = winX + x_, ay = winY + y_;
    const float baseZ = r.getDepth();
    const int h = GuiComboBox::h();

    r.setDepth(baseZ);
    r.addRectPx(ax - t.border, ay - t.border, w_ + t.border * 2, h + t.border * 2, t.controlBorder, sw, sh);
    r.addRectPx(ax, ay, w_, h, open_ ? t.controlActive : color_, sw, sh);
    if (!items_.empty()) {
        const float baseline = float(ay) + (float(h) + 28.0f * 0.6f * 0.7f) * 0.5f;
        textFn(items_[selected_], float(ax + 6), baseline, 0.55f, t.text);
    }
    addChevron(r, ax + w_ - kArrowGuard / 2 - 4, ay + h / 2, sw, sh, t.accent, open_);

    if (open_) {
        r.setDepth(baseZ - 0.005f);
        const int totalH = (int)items_.size() * kItemHeight;
        r.addRectPx(ax - t.border, ay + h, w_ + t.border * 2, totalH + t.border, t.controlBorder, sw, sh);
        const float baselineOffset = (float(kItemHeight) + 28.0f * 0.55f * 0.7f) * 0.5f;
        for (int i = 0; i < (int)items_.size(); ++i) {
            const int iy = ay + h + i * kItemHeight;
            std::array<float, 4> itemColor = (i == selected_) ? t.listSelection
                                            : (i == hoveredIdx_) ? t.listHover
                                                                 : t.windowBg;
            r.addRectPx(ax, iy, w_, kItemHeight, itemColor, sw, sh);
            textFn(items_[i], float(ax + 6), float(iy) + baselineOffset, 0.55f,
                   i == selected_ ? t.accent : t.text);
        }
    }
    r.setDepth(baseZ);
}

} // namespace engine3d
