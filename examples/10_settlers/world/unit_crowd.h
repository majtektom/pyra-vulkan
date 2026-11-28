#pragma once
/**
 * unit_crowd.h - adapter Osadników do silnikowego Crowd (engine/feature/ai/crowd.h).
 *
 * UnitCrowd tłumaczy stan Unit na generyczne Crowd::Agent (pozycja, promień, pracujący,
 * idący, przeciskanie, wyjątek dla rolnika na polu). Rozpychanie liczy silnik fizyki: każda jednostka jest
 * w nim kulą, a solver rozsuwa przenikające się (lżejsze - stojące - ustępują cięższym - idącym).
 * To samo drzewo AABB fizyki odpowiada na pytanie "kto jest w pobliżu" (forEachUnitNear - np. wróg w zasięgu).
 */
#include <cstdint>
#include <vector>

#include "feature/ai/crowd.h"
#include "model/world_state.h"

namespace settlers {

class World;

class UnitCrowd {
public:
    explicit UnitCrowd(World& world);

    // Raz na krok symulacji, PRZED aktualizacją jednostek: skraca czasy przeciskania.
    void beginStep(float dt);
    // Raz na krok symulacji, PO ruchu jednostek: silnikowe rozpychanie (max. 20 razy/s).
    void update(float dt);

    void passThrough(Unit& u, float seconds) {
        if (seconds > u.ghostTimer) u.ghostTimer = seconds;
    }
    void stopPassingThrough(Unit& u) { u.ghostTimer = 0.0f; }
    [[nodiscard]] static bool passesThrough(const Unit& u) { return u.ghostTimer > 0.0f; }
    [[nodiscard]] static bool isFixed(const Unit& u);
    [[nodiscard]] static bool isWalking(const Unit& u);
    // Pula wątków silnika dla fizyki rozpychania (World ustawia ją przy tworzeniu świata).
    void setTaskSystem(engine3d::TaskSystem* tasks) { movement_.setTaskSystem(tasks); }

    // Czy jest już stan z rozpychania (przed pierwszym - false; wtedy szukamy w pełnym przeglądzie).
    [[nodiscard]] bool hasSpatialIndex() const { return movement_.agentCount() > 0; }
    // Indeksy jednostek, których kula może leżeć w promieniu od p (z zapasem na ruch od ostatniego rozpychania).
    // Dokładną odległość i warunki sprawdza wywołujący - na bieżących pozycjach.
    template <class Fn>
    void forEachUnitNear(const engine3d::Vec3& p, float radius, Fn&& fn) const {
        movement_.forEachNear(p, radius, kQueryMargin, [&](int agent) { fn(agentUnit_[static_cast<size_t>(agent)]); });
    }

private:
    static constexpr float kQueryMargin = 8.0f;   // ruch jednostki między rozpychaniami (0,05 s gry) z dużym zapasem
    World& w_;
    engine3d::Crowd movement_;
    std::vector<int> agentUnit_;   // agent fizyki -> indeks jednostki (kolejność z ostatniego rozpychania)
};

} // namespace settlers
