#pragma once
/**
 * unit_crowd.h - zarządzanie grupą jednostek na mapie.
 *
 * Jedno miejsce na wszystkie reguły tłumu:
 *  - kto ustępuje komu (pracujący stoją, stojący odsuwają się idącym),
 *  - kto może się przeciskać (ghostTimer) i kto kogo ignoruje,
 *  - rozpychanie par w siatce przestrzennej,
 *  - wypychanie jednostek uwięzionych w zablokowanej komórce (np. pod budynkiem).
 *
 * Dzięki temu wojsko, osadnicy i tragarze zachowują się w tłumie według tych samych zasad,
 * a "przeciskanie" nie jest rozrzucone po transport_carrier.cpp i world_update.cpp.
 */
#include <cstdint>
#include <utility>
#include <vector>

#include "world_state.h"

namespace settlers {

class World;

class UnitCrowd {
public:
    explicit UnitCrowd(World& world) : w_(world) {}

    // Raz na krok symulacji, PRZED aktualizacją jednostek: skraca czasy przeciskania.
    void beginStep(float dt);
    // Raz na krok symulacji, PO ruchu jednostek: rozpychanie par (max. 20 razy na sekundę gry).
    void update(float dt);

    // Jednostka może chwilowo przenikać innych (wąskie drogi, wychodzenie z tłumu).
    void passThrough(Unit& u, float seconds) {
        if (seconds > u.ghostTimer) u.ghostTimer = seconds;
    }
    void stopPassingThrough(Unit& u) { u.ghostTimer = 0.0f; }
    [[nodiscard]] static bool passesThrough(const Unit& u) { return u.ghostTimer > 0.0f; }
    [[nodiscard]] static bool isFixed(const Unit& u);
    [[nodiscard]] static bool isWalking(const Unit& u);

private:
    void resolvePair(Unit& a, Unit& b);
    void releaseTrapped(float dt);

    World& w_;
    std::vector<std::pair<int64_t, int>> keys_;   // (komórka siatki, jednostka), posortowane
    float timer_ = 0.0f;

    static constexpr float kSeparateInterval = 0.05f;   // 20 razy na sekundę czasu gry
    static constexpr float kCellSize = 8.0f;            // bok komórki siatki przestrzennej
};

} // namespace settlers
