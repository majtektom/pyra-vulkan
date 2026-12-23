#pragma once

#include "scene/scene.h"
#include "render/mesh_manager.h"

namespace engine3d {

/**
 * @brief System ECS aktualizujący poziomy szczegółowości terenu (Terrain System).
 */
class TerrainSystem : public ISceneSystem {
public:
    explicit TerrainSystem(MeshManager& meshManager) : meshManager_(meshManager) {}

    void update(Scene& scene, float deltaTime) override;
    const char* name() const override { return "TerrainSystem"; }

private:
    MeshManager& meshManager_;
};

} // namespace engine3d
