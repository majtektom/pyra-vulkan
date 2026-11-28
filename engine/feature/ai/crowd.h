#pragma once
/**
 * crowd.h - rozpychanie i ustępowanie miejsca w tłumie jednostek, liczone silnikiem fizyki (engine3d_physics).
 *
 * Do czego służy:
 * w grach RTS jednostki nie mogą stać dokładnie jedna w drugiej. Crowd dostaje listę "agentów" (pozycja + promień
 * + kilka flag stanu) i co ~0,05 s rozsuwa nakładające się. Nie zna klas Unit/Building ani świata gry - gra wypełnia
 * Agent w swoim adapterze.
 *
 * Jak (metoda Jacobiego na drzewie AABB silnika fizyki):
 * każdy agent jest kulą w osobnym, płaskim świecie fizyki (wszystkie kule na y = 0) - silnik fizyki trzyma je w drzewie
 * AABB i podaje sąsiadów. Każdy agent osobno sumuje, o ile wypychają go nakładające się kule sąsiadów, i przesuwa
 * tylko siebie, więc wszyscy liczą się równolegle (TaskSystem). O tym, kto komu ustępuje, decyduje masa - wypchnięcie
 * dzielone jest w proporcji odwrotności mas:
 *  - fixed (pracujący) - nieskończona masa: stoi w miejscu, inni go omijają,
 *  - idący - ciężki (masa kWalkerMass): przepycha się przez stojących,
 *  - stojący - lekki (masa 1): ustępuje idącemu i rozsuwa się z innymi stojącymi,
 *  - passThrough (przeciskający się) - nie zderza się z nikim,
 *  - poza siatką przechodnich komórek agent wychodzi na najbliższą wolną (trappedExempt wyłącza to, np. rolnik na
 *    polu wewnątrz farmy). Przesunięcie na zablokowaną komórkę jest odrzucane.
 * Pełny krok solvera fizyki (Sequential Impulses) nie jest tu potrzebny: kule nie tworzą stosu, liczy się tylko
 * rozsunięcie, a Jacobi daje się podzielić na wątki bez kolorowania kontaktów.
 * To samo drzewo AABB fizyki służy do szukania agentów w pobliżu (forEachNear) - np. wroga w zasięgu.
 */
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include "core/math.h"
#include "feature/ai/nav_grid.h"
#include "physics/physics_world.h"

namespace engine3d {

class Crowd {
public:
    struct Agent {
        Vec3* pos = nullptr;       // pozycja świata; Crowd może ją zmienić
        float radius = 1.0f;       // promień kolizji
        bool fixed = false;        // pracujący - nie ustępuje
        bool walking = false;      // ma ścieżkę (idący)
        Vec3* pathTarget = nullptr;   // następny punkt ścieżki (nieużywane przez fizykę, zostaje dla zgodności)
        bool passThrough = false;  // przeciska się - ignoruje kolizje
        bool trappedExempt = false;   // nie wypychaj z zablokowanej komórki (np. praca na polu)
    };
    using GatherAgents = std::function<void(std::vector<Agent>&)>;

    // cellSize - nieużywane (zostaje dla zgodności); sąsiadów znajduje drzewo AABB fizyki.
    explicit Crowd(NavGrid& nav, float cellSize = 8.0f);

    // Wołać raz na krok symulacji. gather jest wywoływane tylko wtedy, gdy wypada rozpychanie
    // (max. 20 razy/s), więc budowa listy agentów nie obciąża każdej klatki.
    void update(float dt, const GatherAgents& gather);

    // Agenci z ostatniego rozpychania, których kula może leżeć w kole (center, radius) - przegląd drzewa AABB fizyki
    // z zapasem `margin` na ruch od tamtej chwili. fn(indeks agenta w kolejności z gather). Dokładną odległość
    // sprawdza wywołujący (na bieżących pozycjach).
    void forEachNear(const Vec3& center, float radius, float margin, const std::function<void(int)>& fn) const;
    // Ilu agentów było w ostatnim rozpychaniu (0 - jeszcze nie było; wtedy forEachNear nic nie zwraca).
    [[nodiscard]] int agentCount() const { return activeCount_; }
    // Świat fizyki tłumu (np. do debugera fizyki).
    [[nodiscard]] const physics::PhysicsWorld& space() const { return space_; }
    // Pula wątków (np. &engine.getJobSystem()): agenci liczą swoje przesunięcia równolegle. nullptr - jeden wątek.
    void setTaskSystem(TaskSystem* tasks) { space_.setTaskSystem(tasks); }

    static constexpr float kWalkerMass = 8.0f;   // idący jest tyle razy cięższy od stojącego

private:
    void syncBody(int index, const Agent& a);
    [[nodiscard]] static float inverseMass(const Agent& a);
    void releaseTrapped(float dt, const std::vector<Agent>& agents);

    NavGrid& nav_;
    physics::PhysicsWorld space_;
    std::vector<physics::BodyId> bodies_;   // kula agenta i (ciała są ponownie używane między wywołaniami)
    std::vector<float> bodyRadius_;         // promień kuli i (zmiana = nowe ciało)
    std::vector<Vec3> pushes_;              // przesunięcie każdego agenta z bieżącego rozpychania (Jacobi)
    std::vector<Agent> agents_;             // pole klasy: bez alokacji przy każdym rozpychaniu
    int activeCount_ = 0;
    float timer_ = 0.0f;

    static constexpr float kSeparateInterval = 0.05f;
    static constexpr float kOverlap = 0.9f;   // kule mniejsze o 10%: lekki dotyk nie jest kolizją
    static constexpr float kQueryMargin = 1.0f;   // ruch agenta od poprzedniego wywołania (0,05 s) z zapasem
    static constexpr size_t kParallelFrom = 128;  // od tylu agentów liczymy na wątkach
    static constexpr float kRelax = 0.5f;     // część nakładania usuwana na wywołanie (Jacobi przy wielu sąsiadach nie przestrzeliwuje)
};

} // namespace engine3d
