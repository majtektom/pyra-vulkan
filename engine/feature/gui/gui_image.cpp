#include "feature/gui/gui_image.h"
#include "feature/gui/gui_renderer.h"

namespace engine3d {

GuiImage::GuiImage(GuiWindow* parent, const std::string& name, int x, int y, int w, int h, int imageId)
    : GuiWidget(parent), name_(name), x_(x), y_(y), w_(w), h_(h), imageId_(imageId) {}

GuiImage::~GuiImage() = default;

// Obrazek GUI (np. minimapa) w prostokącie widgetu, z wycinkiem UV i zabarwieniem.
void GuiImage::draw(GuiRenderer& r, TextDrawFn, int winX, int winY, float sw, float sh) const {
    if (imageId_ < 0 || w_ <= 0 || h_ <= 0 || sw <= 0.0f || sh <= 0.0f) return;
    const float nx = (float(winX + x_) / sw) * 2.0f - 1.0f;
    const float ny = (float(winY + y_) / sh) * 2.0f - 1.0f;
    r.addImageUV(imageId_, nx, ny, (float(w_) / sw) * 2.0f, (float(h_) / sh) * 2.0f, u0_, v0_, u1_, v1_,
                 r.getDepth(), tint_);
}

} // namespace engine3d
