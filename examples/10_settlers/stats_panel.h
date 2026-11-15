#pragma once
/**
 * stats_panel.h - dane i widget zakładki "Statystyki" w Osadnikach.
 *
 * Historia próbek (ludność, wojsko, budynki, surowce) jest zbierana w SettlersApp
 * i rysowana jako wykresy w czasie. StatsPanelWidget tylko czyta dane i rysuje aktywną zakładkę.
 */
#include <deque>
#include <string>

#include "feature/gui/gui.h"

namespace settlers {

class SettlersApp;

// Jedna próbka statystyk (co kilka sekund czasu gry).
struct StatsSample {
    float time = 0.0f;              // czas gry (s)
    int population = 0, popCap = 0;
    int settlers = 0, swordsmen = 0, archers = 0;
    int idleSettlers = 0, workers = 0, carriers = 0;
    int buildings = 0, built = 0, inProgress = 0, enemyBuilt = 0;
    int enemyPopulation = 0, enemyArmy = 0;
    int food = 0, wood = 0, stone = 0, planks = 0, weapons = 0;
    int enemiesKilled = 0, unitsLost = 0, buildingsDestroyed = 0, towersCaptured = 0;
};

class StatsPanelWidget : public engine3d::GuiWidget {
public:
    StatsPanelWidget(engine3d::GuiWindow* parent, const std::string& name, int x, int y, int w, int h, SettlersApp& app);

    void draw(engine3d::GuiRenderer& r, engine3d::TextDrawFn textFn, int winX, int winY, float sw, float sh) const override;

private:
    SettlersApp& app_;
    int x_, y_, w_, h_;
};

} // namespace settlers
