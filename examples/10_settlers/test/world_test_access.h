#pragma once
/**
 * world_test_access.h - furtka dla testów (app_tests.cpp) do wnętrza World i AiPlanner.
 *
 * Testy muszą czasem zajrzeć głębiej niż gra (dokładny właściciel terenu, decyzja planisty AI, wyzerowanie
 * mgły przed testem). Zamiast dopisywać do interfejsu World metody "...Public" / "...ForTest", które gra
 * widziałaby i mogłaby przypadkiem wołać, wszystkie takie wejścia są tutaj - jedna klasa, "friend" World
 * i AiPlanner. Interfejs World opisuje wtedy tylko grę.
 */
#include <vector>

#include "world/settlers_world.h"

namespace settlers {

struct WorldTestAccess {
    // --- Terytorium i zapytania przestrzenne ---
    // Właściciel terenu liczony bez mapy komórek (do porównania z territoryOwnerAt).
    static int territoryOwnerExact(const World& w, const Vec3& p) { return w.territory_.ownerExact(p); }
    static int findEnemyUnitNear(const World& w, int faction, const Vec3& p, float radius, bool skipProtectedSettlers = false) {
        return w.findEnemyUnitNear(faction, p, radius, skipProtectedSettlers);
    }
    static int countNodesInRange(const World& w, NodeKind kind, const Vec3& p, float r) { return w.countNodesInRange(kind, p, r); }
    static bool findPlacementNear(World& w, BuildingType t, int faction, const Vec3& c, float minR, float maxR, Vec3& out) {
        return w.findPlacementNear(t, faction, c, minR, maxR, out);
    }

    // --- Mgła wojny ---
    // Frakcja zapomina odkryty teren (widoczność wróci w następnym kroku) - test nie zależy od poprzednich testów.
    static void forgetExplored(World& w, int faction) { w.setFogExploredRle(faction, ""); }

    // --- AI ---
    static bool aiKnows(const World& w, int faction, const Vec3& p) { return w.ai_.knows(faction, p); }
    static std::vector<int> aiKnownEnemyBuildings(const World& w, int faction) {
        return w.ai_.economyOf(faction).knownEnemyBuildings;
    }
    // Jaki budynek AI postawiłoby po brakujący towar (pamięć ekonomii z bieżącego stanu).
    static BuildingType aiPlanFor(World& w, int faction, CarryType good) {
        AiPlanner& ai = w.ai_;
        ai.eco_[faction] = ai.economyOf(faction);
        return ai.planFor(faction, ai.eco_[faction], good);
    }
    // Reakcja obronna AI od razu, bez czekania na pętlę AI.
    static void aiDefend(World& w, int faction) { w.ai_.defendTerritory(faction); }
    // Ile żołnierzy wymaga następna fala ataku AI (rośnie po porażce).
    static int aiRequiredWaveArmy(const World& w, int faction) { return w.ai_.requiredWaveArmy(faction); }
};

} // namespace settlers
