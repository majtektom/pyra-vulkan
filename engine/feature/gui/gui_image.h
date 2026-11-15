#pragma once
#include "feature/gui/gui.h"
#include <array>
#include <string>

namespace engine3d {

/**
 * @brief Obrazek/tekstura wewnątrz okna GUI (np. portret, logo, tło panelu, ikona).
 *
 * Obraz tworzy się raz przez GuiMgr::createImage (dane RGBA po stronie CPU),
 * a GuiImage tylko go rysuje. Można podać wycinek tekstury (UV) i zabarwienie.
 *
 *   const int id = gui.createImage(256, 128);
 *   gui.updateImage(id, rgba);
 *   auto* img = new GuiImage(window, "portret", 12, 40, 128, 64, id);
 *   img->setTint({0.8f, 0.8f, 0.8f, 1.0f});   // przyciemnienie
 *   img->setUv(0.0f, 0.0f, 0.5f, 1.0f);       // lewa połowa atlasu
 */
class GuiImage : public GuiWidget {
public:
    GuiImage(GuiWindow* parent, const std::string& name, int x, int y, int w, int h, int imageId = -1);
    ~GuiImage() override;

    void setImage(int imageId) { imageId_ = imageId; }
    [[nodiscard]] int image() const { return imageId_; }
    void setBounds(int x, int y, int w, int h) { x_ = x; y_ = y; w_ = w; h_ = h; }
    void setUv(float u0, float v0, float u1, float v1) { u0_ = u0; v0_ = v0; u1_ = u1; v1_ = v1; }
    void setTint(std::array<float, 4> tint) { tint_ = tint; }
    [[nodiscard]] const std::array<float, 4>& tint() const { return tint_; }

    const std::string& name() const { return name_; }
    int x() const { return x_; } int y() const { return y_; }
    int width() const { return w_; } int height() const { return h_; }

    void draw(GuiRenderer& r, TextDrawFn textFn, int winX, int winY, float sw, float sh) const override;

private:
    std::string name_;
    int x_, y_, w_, h_;
    int imageId_ = -1;
    float u0_ = 0.0f, v0_ = 0.0f, u1_ = 1.0f, v1_ = 1.0f;
    std::array<float, 4> tint_{1.0f, 1.0f, 1.0f, 1.0f};
};

} // namespace engine3d
