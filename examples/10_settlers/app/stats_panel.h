#pragma once
/**
 * stats_panel.h - widget zakładki "Statystyki" w Osadnikach.
 *
 * Widok nie zna SettlersApp: dostaje świat (setWorld) i historię próbek (StatsTracker).
 * Dzięki temu można go później przenieść do silnika razem z generycznym wykresem.
 */
#include <string>

#include "feature/gui/gui.h"
#include "app/game_stats.h"

namespace settlers {

class World;

class StatsPanelWidget : public engine3d::GuiWidget {
public:
    StatsPanelWidget(engine3d::GuiWindow* parent, const std::string& name, int x, int y, int w, int h,
                     const StatsTracker& stats);

    void setWorld(const World* world) { world_ = world; }
    void setTab(int tab) { tab_ = tab; }

    void draw(engine3d::GuiRenderer& r, engine3d::TextDrawFn textFn, int winX, int winY, float sw, float sh) const override;

private:
    const World* world_ = nullptr;
    const StatsTracker& stats_;
    int x_, y_, w_, h_;
    int tab_ = 0;
};

} // namespace settlers
