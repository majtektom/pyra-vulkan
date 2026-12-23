// Teren z terrain.json jako encja sceny - wspólne dla gier (08_game, 11_rpg).
#include "object/terrain/terrain_loader.h"

#include <algorithm>
#include <fstream>

#include <nlohmann/json.hpp>

#include "core/engine.h"
#include "core/entity.h"
#include "core/logger.h"
#include "object/terrain/terrain.h"
#include "object/terrain/terrain_component.h"
#include "object/terrain/terrain_placement_system.h"
#include "object/terrain/terrain_system.h"
#include "render/material_manager.h"
#include "render/renderer.h"
#include "scene/scene.h"

namespace engine3d {

std::shared_ptr<Terrain> spawnTerrainFromJson(Engine& engine, Scene& scene, const std::string& path, const std::string& name,
                                              TerrainComponent** outComponent) {
    auto terrain = std::make_shared<Terrain>();
    if (terrain->loadFromJson(path)) {
        terrain->buildMesh();
    } else {
        LOG_WARN("Nie udało się wczytać terenu {} - generuję teren plazmą", path);
        terrain->generatePlasma(256, 1.2f);
        terrain->setScale(15.0f, 2.0f, 20.0f, 6);   // jednostki świata na piksel, mnożnik wysokości, skala tekstur, LOD
        terrain->smoothEdges();
        terrain->buildMesh();
    }
    spawnTerrain(engine, scene, terrain, name, outComponent);
    return terrain;
}

// Gotowy teren (siatka już zbudowana) -> GPU i encja z materiałem, warstwami i mapą wysokości dla teselacji.
void spawnTerrain(Engine& engine, Scene& scene, const std::shared_ptr<Terrain>& terrain, const std::string& name,
                  TerrainComponent** outComponent) {
    terrain->uploadTo(*engine.getMeshManager());
    Renderer* renderer = engine.getRenderer();

    Material material;
    material.name = name + "_mat";
    material.shaderProgram = "terrain";
    material.cullMode = CullMode::Back;
    material.depthWrite = true;
    material.depthTest = true;
    if (!terrain->layers.empty() && !terrain->layers[0].texturePath.empty()) {
        material.textureHandle = renderer->loadTexture(name + "_mat_tex", terrain->layers[0].texturePath);
    }
    const MaterialHandle materialHandle = engine.getMaterialManager()->add(material);

    Entity* entity = scene.createEntity(name + "_entity");
    entity->transform().position = terrain->worldOffset();
    auto* comp = entity->addComponent<TerrainComponent>(terrain);
    comp->materialHandle = materialHandle;
    comp->castShadows = true;
    comp->layerBlendEnabled = true;
    comp->layerCount = std::min<uint32_t>(static_cast<uint32_t>(terrain->layers.size()), kMaxTerrainLayers);
    comp->layerWorldSize = terrain->worldSizeXZ();
    // Warstwa 0 to podkład, kolejne nakładają się według swoich masek.
    for (uint32_t i = 0; i < comp->layerCount; ++i) {
        comp->layerTextureHandles[i] = renderer->loadTexture(name + "_layer_tex_" + std::to_string(i), terrain->layers[i].texturePath);
        if (i > 0 && !terrain->layers[i].maskPath.empty()) {
            comp->layerMaskHandles[i] = renderer->loadTexture(name + "_layer_mask_" + std::to_string(i), terrain->layers[i].maskPath);
        }
    }
    // Heightmapa jako tekstura: shader teselacji podnosi z niej dodatkowe wierzchołki.
    comp->heightmapTextureHandle = renderer->loadTextureFromMemory(name + "_heightmap", terrain->getHeightmapData(),
                                                                   terrain->getHeightmapSize(), terrain->getHeightmapSize());
    comp->heightmapEnabled = true;
    if (outComponent) *outComponent = comp;
}

void addTerrainSystems(Engine& engine, Scene& scene) {
    scene.addSystem(std::make_unique<TerrainSystem>(*engine.getMeshManager(), *engine.getMaterialManager(), *engine.getMaterialSystem()));
    scene.addSystem(std::make_unique<TerrainPlacementSystem>());
}

std::string mapTerrainPath(const std::string& mapPath) {
    std::ifstream file(mapPath);
    if (!file.is_open()) return {};
    try {
        nlohmann::json root;
        file >> root;
        if (!root.contains("terrain")) return {};
        const auto& node = root["terrain"];
        return node.value("enabled", false) ? node.value("path", std::string()) : std::string();
    } catch (const std::exception& e) {
        LOG_ERROR("Błąd w pliku mapy (JSON) przy wczytywaniu terenu: {}", e.what());
        return {};
    }
}

} // namespace engine3d
