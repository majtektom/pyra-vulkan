#pragma once
/**
 * gui_graph.h - prosty wykres liniowy dla GUI (bez zależności od konkretnej gry).
 *
 * Do czego służy:
 * kilka serii liczb rysowanych jako linie, z osią Y, siatką, legendą i opisem osi X.
 * Wykres jest rysowany prostokątami (GuiRenderer nie ma linii), więc działa w tym samym
 * potoku co reszta GUI.
 *
 * Użycie:
 *   GuiGraph graph;
 *   graph.setTitle("Ludność");
 *   graph.setXLabels("0 min", "30 min");
 *   graph.setSeries({ {"ludność", {1, .85f, .45f, 1}, values}, ... });
 *   graph.draw(renderer, textFn, x, y, w, h, screenW, screenH);
 */
#include <array>
#include <string>
#include <vector>

#include "feature/gui/gui.h"

namespace engine3d {

class GuiGraph {
public:
    struct Series {
        std::string label;
        std::array<float, 4> color{1.0f, 1.0f, 1.0f, 1.0f};
        std::vector<float> values;
    };

    void setTitle(std::string title) { title_ = std::move(title); }
    void setXLabels(std::string left, std::string right) { xLeft_ = std::move(left); xRight_ = std::move(right); }
    void setSeries(std::vector<Series> series) { series_ = std::move(series); }
    // 0 = automatyczny zakres; >0 wymusza maksimum osi Y.
    void setYMax(float maxValue) { fixedMax_ = maxValue; }

    // Rysuje wykres w prostokącie (x,y,w,h) w pikselach ekranu.
    void draw(GuiRenderer& r, TextDrawFn textFn, int x, int y, int w, int h, float screenW, float screenH) const;

private:
    std::string title_, xLeft_, xRight_;
    std::vector<Series> series_;
    float fixedMax_ = 0.0f;
};

} // namespace engine3d
