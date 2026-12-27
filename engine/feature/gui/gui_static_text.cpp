#include "feature/gui/gui_static_text.h"
namespace engine3d {
// Napis w oknie (bez obsługi myszy); x, y to lewy górny róg liter, tak jak w pozostałych widgetach.
GuiStaticText::GuiStaticText(GuiWindow* parent, const std::string& name, int x, int y)
    : GuiWidget(parent), name_(name), text_(name), x_(x), y_(y) {
    color_ = theme().text;
}
GuiStaticText::~GuiStaticText() = default;

// Funkcja tekstu chce linii bazowej, więc do górnej krawędzi dochodzi wysokość liter.
void GuiStaticText::draw(GuiRenderer&, TextDrawFn textFn, int winX, int winY, float, float) const {
    textFn(text_, float(winX + x_), float(winY + y_) + guiLetterHeight(scale_), scale_, color_);
}
} // namespace engine3d
