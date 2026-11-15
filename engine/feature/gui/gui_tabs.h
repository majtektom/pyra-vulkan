#pragma once
/**
 * @brief Pasek zakładek (tabs) dla okien GUI.
 *
 * Zakładki mają równą szerokość; kliknięcie wybiera jedną i woła setOnChange(index).
 * Treść zakładki rysuje aplikacja (np. własny widget albo inne kontrolki).
 */
#include "feature/gui/gui.h"
#include <functional>
#include <string>
#include <vector>

namespace engine3d {

class GuiTabs : public GuiWidget {
public:
    GuiTabs(GuiWindow* parent, const std::string& name, int x, int y, int w, int h,
            std::vector<std::string> labels);

    void setLabels(std::vector<std::string> labels) { labels_ = std::move(labels); }
    [[nodiscard]] int selected() const { return selected_; }
    void setSelected(int index);
    void setOnChange(std::function<void(int)> fn) { onChange_ = std::move(fn); }

    [[nodiscard]] const std::string& name() const { return name_; }
    int x() const { return x_; } int y() const { return y_; }
    int width() const { return w_; } int height() const { return h_; }
    bool isHovered(int mx, int my) const;

    void update(int mx, int my, bool leftClicked, bool leftDown, int wheelDelta) override;
    void draw(GuiRenderer& r, TextDrawFn textFn, int winX, int winY, float sw, float sh) const override;

private:
    std::string name_;
    int x_, y_, w_, h_;
    std::vector<std::string> labels_;
    int selected_ = 0;
    int hovered_ = -1;
    std::function<void(int)> onChange_;
};

} // namespace engine3d
