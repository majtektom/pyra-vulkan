#include "scene/transform_system.h"

#include <functional>
#include <unordered_map>

#include "core/entity.h"
#include "core/hierarchy_component.h"
#include "core/transform_component.h"
#include "core/math.h"

namespace engine3d {

void TransformSystem::update(Scene& scene, float /*deltaTime*/) {
    // Bez mapy wskaźników i rekurencji przez std::function: przechodzimy drzewo od korzeni
    // (encje bez aktywnego rodzica). Każda encja jest liczona dokładnie raz, a wynik idzie
    // bezpośrednio do TransformComponent. Poprzednia wersja budowała unordered_map i liczyła
    // macierze przez std::function, co przy ~2 tys. encji dawało zauważalny koszt na CPU.
    const auto& entities = scene.getEntities();

    // Generic lambda zamiast std::function - rekurencja bez alokacji typu i bez cache.
    auto resolve = [&](auto&& self, Entity* entity, const Matrix4& parentWorld, bool hasParentWorld) -> void {
        if (!entity || !entity->isActive()) return;
        TransformComponent& transform = entity->transform();
        const Matrix4 local = transform.getLocalMatrix();
        const Matrix4 world = hasParentWorld ? multiply(parentWorld, local) : local;
        transform.setWorldMatrix(world);

        if (auto* hierarchy = entity->hierarchy()) {
            for (Entity* child : hierarchy->children) {
                if (child) self(self, child, world, true);
            }
        }
    };

    for (const auto& entity : entities) {
        if (!entity->isActive()) continue;
        // Encja z aktywnym rodzicem zostanie odwiedzona z rodzica. Rodzic nieaktywny lub brak
        // rodzica oznacza korzeń - liczmy go od macierzy lokalnej.
        const auto* hierarchy = entity->hierarchy();
        const bool hasActiveParent = hierarchy && hierarchy->parent && hierarchy->parent->isActive();
        if (hasActiveParent) continue;
        resolve(resolve, entity.get(), Matrix4::identity(), false);
    }
}

} // namespace engine3d