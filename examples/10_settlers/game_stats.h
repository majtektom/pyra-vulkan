#pragma once
/**
 * game_stats.h - próbki statystyk partii niezależne od GUI.
 *
 * StatsTracker zbiera co 30 s gry liczby potrzebne do wykresów (ludność, wojsko,
 * budynki, surowce). Nie zna SettlersApp - można go użyć w testach i innych grach
 * po podmianie funkcji zbierającej próbkę. Presentacja jest w stats_panel.cpp.
 */
#include <deque>

#include "core/stats_tracker.h"

namespace settlers {

class World;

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

using StatsTracker = engine3d::StatsTracker<StatsSample>;

// Zbiera próbkę z bieżącego stanu świata (logika konkretnej gry, nie silnika).
StatsSample sampleWorld(const World& world);
} // namespace settlers
