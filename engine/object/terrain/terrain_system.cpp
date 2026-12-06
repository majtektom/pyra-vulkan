#include "object/terrain/terrain_system.h"
#include "object/terrain/terrain_component.h"
#include "camera/camera_component.h"
#include "object/terrain/terrain.h"
#include "core/entity.h"

namespace engine3d {

TerrainSystem::TerrainSystem(MeshManager& meshManager, MaterialManager& materialManager, MaterialSystem& materialSystem)
    : meshManager_(meshManager), materialManager_(materialManager), materialSystem_(materialSystem) {}

// Co klatkę: każdy teren wybiera poziomy szczegółów węzłów wg pozycji aktywnej kamery.
void TerrainSystem::update(Scene& scene, float) {
    CameraComponent* camera = scene.activeCamera();
    if (!camera) return;

    for (Entity* entity : scene.entitiesWith<TerrainComponent>()) {
        if (!entity->isActive()) continue;
        
        auto* tc = entity->getComponent<TerrainComponent>();
        if (!tc || !tc->terrain) continue;

        // Aktualizuj LOD terenu na podstawie pozycji kamery
        tc->terrain->update(camera, meshManager_, tc->terrain->meshName());
    }
}

} // namespace engine3d
