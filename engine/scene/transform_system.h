#pragma once

#include <cstdint>
#include <vector>

#include "scene/scene.h"

namespace engine3d {

/**
 * @brief System ECS odpowiedzialny za przeliczanie transformacji w świecie (Space Transform System).
 *
 * Każdy obiekt trójwymiarowy (Entity) posiada lokalną transformację (TransformComponent),
 * czyli pozycję, rotację i skalę określoną względem swojego rodzica (przestrzeń lokalna).
 * Aby GPU mogło prawidłowo narysować scenę, obiekty muszą mieć wyliczoną macierz świata 
 * (World Matrix / Model Matrix), która definiuje ich ostateczną pozycję w przestrzeni globalnej.
 *
 * TransformSystem przetwarza drzewo hierarchii (Scene Graph) i wyznacza te macierze przed renderingiem.
 *
 * Duże nieruchome sceny (las: 200 tys. encji): drzewa encji, które w całości siedzą w komórkach renderu
 * (TransformComponent::inRenderCells - modele z spawnStaticModel), nie są sprawdzane co klatkę, tylko po kolei
 * - co klatkę 1/kStaticCheckFrames z nich (ENGINE_STATIC_CHECK=<n>, 1 = wszystkie co klatkę). Przesunięcie
 * takiego modelu widać więc z opóźnieniem do kilkunastu klatek, a potem jest on zwykłym obiektem (wypada
 * z komórek). Modele, które mają się ruszać, nie powinny być "stationary".
 */
class JobSystem;

class TransformSystem final : public ISceneSystem {
public:
    // Pula wątków (Engine::configureScene): poddrzewa różnych korzeni liczą się równolegle - każde pisze tylko
    // do własnych encji. Bez puli - jeden wątek.
    void setJobSystem(JobSystem* jobs) { jobs_ = jobs; }

    /**
     * @brief Aktualizuje macierze świata dla wszystkich aktywnych encji na scenie.
     * @param scene Referencja do przetwarzanej sceny.
     * @param deltaTime Czas od ostatniej klatki w sekundach (nieużywany w tym systemie).
     */
    void update(Scene& scene, float deltaTime) override;

    // Nazwa systemu do celów diagnostycznych.
    const char* name() const override { return "TransformSystem"; }

private:
    // Listy encji przebudowywane po zmianie układu sceny albo komórek renderu (nie co klatkę).
    void rebuildLists(Scene& scene);

    JobSystem* jobs_ = nullptr;
    uint64_t builtLayout_ = ~uint64_t{0};
    uint64_t builtCells_ = ~uint64_t{0};
    std::vector<Entity*> others_;        // encje sprawdzane co klatkę (korzenie - z poddrzewem; dzieci są pomijane)
    std::vector<Entity*> staticRoots_;   // korzenie drzew w całości w komórkach renderu - sprawdzane po kolei
    size_t staticCursor_ = 0;
    uint32_t staticCheckFrames_ = 16;
};

} // namespace engine3d