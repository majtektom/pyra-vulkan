#include "feature/gui/gui_memo.h"
#include "feature/gui/gui_renderer.h"
#include <algorithm>

namespace engine3d {

GuiMemo::GuiMemo(GuiWindow* parent, const std::string& name, int x, int y, int w, int h)
    : GuiWidget(parent), name_(name), x_(x), y_(y), w_(w), h_(h) {}
GuiMemo::~GuiMemo() = default;

bool GuiMemo::isHovered(int mx, int my) const { return mx >= x_ && mx <= x_ + w_ && my >= y_ && my <= y_ + h_; }

// Łamanie tekstu na linie mieszczące się w polu: najpierw na znakach nowej linii, potem co maxChars znaków
// (przybliżona szerokość znaku 8 px; dzieli także w środku słowa).
std::vector<std::string> GuiMemo::wrappedLines() const {
    std::vector<std::string> out;
    if (text_.empty()) return out;

    const float charWidth = 8.0f;
    const int textAreaW = w_ - 20;
    const int maxChars = std::max(1, textAreaW / static_cast<int>(charWidth));

    size_t start = 0;
    while (start <= text_.size()) {
        size_t nl = text_.find('\n', start);
        std::string line = text_.substr(start, (nl == std::string::npos ? text_.size() : nl) - start);

        if (line.empty()) {
            out.push_back("");
        } else {
            size_t pos = 0;
            while (pos < line.size()) {
                int len = std::min(static_cast<int>(line.size() - pos), maxChars);
                out.push_back(line.substr(pos, len));
                pos += len;
            }
        }

        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return out;
}

// Kółko myszy przewija tekst o 3 linie.
void GuiMemo::update(int mx, int my, bool, bool, int wheelDelta) {
    if (wheelDelta == 0 || !isHovered(mx, my)) return;
    auto lines = wrappedLines();
    const float lineH = 16.0f;
    int visibleLines = std::max(1, (h_ - 8) / static_cast<int>(lineH));
    int maxScroll = std::max(0, static_cast<int>(lines.size()) - visibleLines);
    scroll_ = std::clamp(scroll_ - wheelDelta * 3, 0, maxScroll);
}

// Ramka, tło i widoczne linie od bieżącego przewinięcia.
void GuiMemo::draw(GuiRenderer& r, TextDrawFn textFn, int winX, int winY, float sw, float sh) const {
    const GuiTheme& t = theme();
    int ax = winX + x_, ay = winY + y_;
    r.addRectPx(ax - t.border, ay - t.border, w_ + t.border * 2, h_ + t.border * 2, t.controlBorder, sw, sh);
    r.addRectPx(ax, ay, w_, h_, t.windowBg, sw, sh);

    auto lines = wrappedLines();
    if (lines.empty()) return;

    const float fontScale = 0.5f;
    const float lineH = 16.0f;
    int visibleLines = std::max(1, (h_ - 8) / static_cast<int>(lineH));
    int totalLines = static_cast<int>(lines.size());
    int maxScroll = std::max(0, totalLines - visibleLines);
    scroll_ = std::clamp(scroll_, 0, maxScroll);

    float baseY = static_cast<float>(ay + 4) + lineH;
    for (int i = scroll_; i < totalLines; ++i) {
        float y = baseY + (i - scroll_) * lineH;
        if (y > ay + h_ + lineH) break;
        textFn(lines[i], static_cast<float>(ax + 4), y, fontScale, t.text);
    }

    if (maxScroll > 0) {
        int sbX = ax + w_ - 12;
        int sbH = h_ - 4;
        r.addRectPx(sbX, ay + 2, 8, sbH, t.trackBg, sw, sh);
        int thumbH = std::max(12, sbH * visibleLines / totalLines);
        int thumbY = ay + 2 + (sbH - thumbH) * scroll_ / maxScroll;
        r.addRectPx(sbX, thumbY, 8, thumbH, t.scrollThumb, sw, sh);
    }
}

} // namespace engine3d
