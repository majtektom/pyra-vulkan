#include "scene/transform_system.h"

#include <functional>
#include <unordered_map>

#include "core/entity.h"
#include "core/hierarchy_component.h"
#include "core/transform_component.h"
#include "core/job_system.h"
#include "core/math.h"

namespace engine3d {

void TransformSystem::update(Scene& scene, float /*deltaTime*/) {
    // Bez mapy wskaźników i rekurencji przez std::function: przechodzimy drzewo od korzeni
    // (encje bez aktywnego rodzica). Każda encja jest liczona dokładnie raz, a wynik idzie
    // bezpośrednio do TransformComponent. Poprzednia wersja budowała unordered_map i liczyła
    // macierze przez std::function, co przy ~2 tys. encji dawało zauważalny koszt na CPU.
    const auto& entities = scene.getEntities();

    // Generic lambda zamiast std::function - rekurencja bez alokacji typu i bez cache.
    // Macierz liczymy tylko, gdy zmieniła się transformacja lokalna albo macierz rodzica (TransformComponent::WorldCache):
    // las 13 500 roślin (30 000 encji) - 3 ms -> ułamek, bo nieruchome rośliny tylko porównują 9 liczb.
    auto resolve = [&](auto&& self, Entity* entity, const TransformComponent* parent) -> void {
        if (!entity || !entity->isActive()) return;
        TransformComponent& transform = entity->transform();
        auto& c = transform.worldCache;
        const uint32_t parentVersion = parent ? parent->worldVersion : 0u;
        const bool unchanged = c.valid && c.parent == parent && c.parentVersion == parentVersion &&
                               c.position == transform.position && c.rotation == transform.rotation &&
                               c.scale == transform.scale;
        if (!unchanged) {
            const Matrix4 local = transform.getLocalMatrix();
            transform.setWorldMatrix(parent ? multiply(parent->getWorldMatrix(), local) : local);
            c = {true, transform.position, transform.rotation, transform.scale, parent, parentVersion};
            ++transform.worldVersion;
            if (transform.inRenderCells) {
                // Obiekt "stojący" jednak się ruszył: komórki renderu mają stare granice - przebudowa bez niego.
                transform.inRenderCells = false;
                transform.movedFromRenderCells = true;
                scene.markRenderCellsMoved();
            }
        }

        if (auto* hierarchy = entity->hierarchy()) {
            for (Entity* child : hierarchy->children) {
                if (child) self(self, child, &transform);
            }
        }
    };

    // Korzenie (encje bez aktywnego rodzica) - każdy z całym poddrzewem; encja z aktywnym rodzicem zostanie
    // odwiedzona z rodzica. Rodzic nieaktywny lub brak rodzica oznacza korzeń - liczymy go od macierzy lokalnej.
    // Duże sceny równolegle: koszt to głównie skoki po pamięci (encja -> komponent -> hierarchia), nie arytmetyka.
    auto visit = [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            Entity* entity = entities[i].get();
            if (!entity->isActive()) continue;
            const auto* hierarchy = entity->hierarchy();
            const bool hasActiveParent = hierarchy && hierarchy->parent && hierarchy->parent->isActive();
            if (hasActiveParent) continue;
            resolve(resolve, entity, nullptr);
        }
    };
    if (jobs_ && entities.size() >= 2048) jobs_->parallelFor(entities.size(), visit, 256);
    else visit(0, entities.size());
}

} // namespace engine3d