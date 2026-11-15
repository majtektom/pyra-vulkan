#pragma once
/**
 * crowd.h - rozpychanie i ustępowanie miejsca w tłumie jednostek.
 *
 * Do czego służy:
 * w grach RTS jednostki nie mogą stać dokładnie jedna w drugiej. Crowd dostaje listę
 * "agentów" (pozycja + promień + kilka flag stanu) i co ~0,05 s rozsuwa nakładające się
 * pary. Nie zna klas Unit/Building ani świata gry - gra wypełnia Agent w swoim adapterze.
 *
 * Zasady:
 *  - fixed (pracujący) stoi w miejscu, inni go omijają,
 *  - stojący ustępuje idącemu (odsunięcie na bok względem kierunku marszu),
 *  - passThrough (przeciskający się) ignoruje kolizje z innymi,
 *  - poza siatką przechodnich komórek agent wychodzi na najbliższą wolną (trappedExempt
 *    wyłącza to, np. rolnik na polu wewnątrz farmy).
 */
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include "core/math.h"
#include "feature/ai/nav_grid.h"

namespace engine3d {

class Crowd {
public:
    struct Agent {
        Vec3* pos = nullptr;       // pozycja świata; Crowd może ją zmienić
        float radius = 1.0f;       // promień kolizji
        bool fixed = false;        // pracujący - nie ustępuje
        bool walking = false;      // ma ścieżkę (idący)
        Vec3* pathTarget = nullptr;   // następny punkt ścieżki (kierunek ustępowania); może być nullptr
        bool passThrough = false;  // przeciska się - ignoruje kolizje
        bool trappedExempt = false;   // nie wypychaj z zablokowanej komórki (np. praca na polu)
    };
    using GatherAgents = std::function<void(std::vector<Agent>&)>;

    explicit Crowd(NavGrid& nav) : nav_(nav) {}

    // Wołać raz na krok symulacji. gather jest wywoływane tylko wtedy, gdy wypada rozpychanie
    // (max. 20 razy/s), więc budowa listy agentów nie obciąża każdej klatki.
    void update(float dt, const GatherAgents& gather);

private:
    void resolvePair(Agent& a, Agent& b);
    void releaseTrapped(float dt, const std::vector<Agent>& agents);

    NavGrid& nav_;
    std::vector<std::pair<int64_t, int>> keys_;   // (komórka siatki, indeks agenta)
    float timer_ = 0.0f;

    static constexpr float kSeparateInterval = 0.05f;
    static constexpr float kCellSize = 8.0f;
};

} // namespace engine3d
