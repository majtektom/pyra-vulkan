#pragma once
/**
 * unit_crowd.h - adapter Osadników do silnikowego Crowd (engine/feature/ai/crowd.h).
 *
 * UnitCrowd tłumaczy stan Unit na generyczne Crowd::Agent (pozycja, promień, pracujący,
 * idący, przeciskanie, wyjątek dla rolnika na polu). Cała geometria rozpychania i
 * wypychania z zablokowanych komórek jest w silniku.
 */
#include <cstdint>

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

private:
    World& w_;
    engine3d::Crowd movement_;
};

} // namespace settlers
