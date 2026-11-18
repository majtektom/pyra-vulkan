#pragma once
/**
 * economy_panel.h - zawartość okna "Gospodarka" (I) z zakładkami.
 *
 * Zakładki: Towary (limity zapasu), Magazyny (zapełnienie), Transport (tragarze)
 * i Warsztaty (przestoje / brak drogi). Statystyki ogólne są w osobnym oknie F2;
 * tutaj są tylko rzeczy potrzebne do ustawiania gospodarki.
 */
#include <string>

#include "feature/gui/gui.h"

namespace settlers {

class SettlersApp;

class EconomyPanelWidget : public engine3d::GuiWidget {
public:
    EconomyPanelWidget(engine3d::GuiWindow* parent, const std::string& name, int x, int y, int w, int h, SettlersApp& app);

    void update(int mx, int my, bool leftClicked, bool leftDown, int wheelDelta) override;
    void draw(engine3d::GuiRenderer& r, engine3d::TextDrawFn textFn, int winX, int winY, float sw, float sh) const override;

private:
    SettlersApp& app_;
    int x_, y_, w_, h_;
};

} // namespace settlers
