#pragma once
/**
 * game_stats.h - próbki statystyk partii niezależne od GUI.
 *
 * StatsTracker zbiera co 30 s gry liczby potrzebne do wykresów (ludność, wojsko,
 * budynki, surowce). Nie zna SettlersApp - można go użyć w testach i innych grach
 * po podmianie funkcji zbierającej próbkę. Prezentacja jest w stats_panel.cpp.
 */
#include <deque>

#include <nlohmann/json_fwd.hpp>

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

// Jedna lista pól dla zapisu i odczytu (jak fields(...) w world_save.cpp) - nowe pole StatsSample
// dopisuje się tylko tutaj. Krótkie klucze, bo historia ma próbkę co 30 s całej partii.
template <class A> void fields(A& a, StatsSample& s) {
    a("t", s.time);
    a("pop", s.population);          a("cap", s.popCap);
    a("set", s.settlers);            a("sw", s.swordsmen);         a("ar", s.archers);
    a("idle", s.idleSettlers);       a("work", s.workers);         a("car", s.carriers);
    a("bld", s.buildings);           a("built", s.built);          a("prog", s.inProgress);
    a("ebld", s.enemyBuilt);         a("epop", s.enemyPopulation); a("earmy", s.enemyArmy);
    a("food", s.food);               a("wood", s.wood);            a("stone", s.stone);
    a("planks", s.planks);           a("weap", s.weapons);
    a("kills", s.enemiesKilled);     a("lost", s.unitsLost);
    a("destroyed", s.buildingsDestroyed); a("captured", s.towersCaptured);
}

// Historia próbek <-> tablica JSON w pliku zapisu (brak pola = wartość domyślna, starsze zapisy działają).
nlohmann::json statsToJson(const std::deque<StatsSample>& samples);
std::deque<StatsSample> statsFromJson(const nlohmann::json& array);

using StatsTracker = engine3d::StatsTracker<StatsSample>;

// Zbiera próbkę z bieżącego stanu świata (logika konkretnej gry, nie silnika).
StatsSample sampleWorld(const World& world);
} // namespace settlers
