#include "object/terrain/terrain_placement_system.h"
#include "object/terrain/terrain_component.h"
#include "object/terrain/terrain_placement_component.h"
#include "object/terrain/terrain.h"
#include "core/entity.h"

namespace engine3d {

void TerrainPlacementSystem::update(Scene& scene, float) {
    // Znajdź TerrainComponent na scenie
    TerrainComponent* tc = nullptr;
    for (Entity* entity : scene.entitiesWith<TerrainComponent>()) {
        if (entity->isActive()) {
            tc = entity->getComponent<TerrainComponent>();
            if (tc && tc->terrain) {
                break;
            }
        }
    }

    if (!tc || !tc->terrain) {
        return; // Brak terenu na scenie
    }

    // Dopasuj wysokość wszystkich encji posiadających TerrainPlacementComponent
    for (Entity* entity : scene.entitiesWith<TerrainPlacementComponent>()) {
        if (!entity->isActive()) continue;
        
        if (auto* tpc = entity->getComponent<TerrainPlacementComponent>()) {
            auto& transform = entity->transform();
            const uint64_t version = tc->terrain->heightmapVersion();
            // Statyczne obiekty nie potrzebują zapytania o wysokość co klatkę; odświeżamy po zmianie XZ
            // albo po zmianie heightmapy/skali terenu.
            if (tpc->placed && tpc->placedVersion == version &&
                transform.position.x == tpc->placedX && transform.position.z == tpc->placedZ) continue;
            transform.position.y = tc->terrain->getHeight(transform.position.x, transform.position.z) + tpc->yOffset;
            tpc->placedX = transform.position.x;
            tpc->placedZ = transform.position.z;
            tpc->placedVersion = version;
            tpc->placed = true;
        }
    }
}

} // namespace engine3d
