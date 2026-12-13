// Samochodzik ToyCar z glTF obracający się w miejscu (materiały z rozszerzeń glTF: lakier, szkło, meszek).
#include "toy_car.h"

#include <string>

#include "core/engine.h"
#include "core/entity.h"
#include "core/logger.h"
#include "core/mesh_component.h"
#include "object/gltf/model_gltf.h"
#include "render/material_manager.h"
#include "render/renderer.h"
#include "scene/scene.h"

using namespace engine3d;

namespace {

constexpr const char* kCarPath = "assets/models/gLTF/toycar/bin/ToyCar.glb";
// ToyCar.glb ma węzły w milimetrach (skala 0.0001) - w scenie ok. 15 jednostek długości.
constexpr float kCarScale = 600.0f;
constexpr float kCarLift = 3.25f;          // środek modelu nad ziemią (spód tkaniny pod autem na podłodze)
constexpr float kTurnDegreesPerSecond = 3.0f;   // pełny obrót w 2 minuty

} // namespace

// Każdy prymityw glTF to osobna encja z własnym materiałem PBR; rozszerzenia materiałów (lakier, szkło,
// meszek) przenosi applyGltfMaterialExtensions. Zwykłe loadStaticModelGltf tego nie robi - dlatego tu ręcznie.
void ToyCar::build(Engine& engine, Scene* scene, const Vec3& center) {
    Renderer* renderer = engine.getRenderer();
    MeshManager* meshes = engine.getMeshManager();
    MaterialManager* materials = engine.getMaterialManager();

    const GltfModel model = loadGltfModel(kCarPath);
    LOG_INFO("Wczytano {}: {} siatek", kCarPath, model.primitives.size());
    for (size_t i = 0; i < model.primitives.size(); ++i) {
        const auto& prim = model.primitives[i];
        const std::string name = "toycar_" + std::to_string(i);
        meshes->loadMesh(name, prim.mesh);

        auto load = [&](const GltfTextureRef& source, const char* suffix) {
            return source.empty() ? TextureHandle{} : source.load(*renderer, name + suffix);
        };
        Material mat;
        mat.name = name;
        mat.color = prim.baseColor;
        mat.metallicFactor = prim.ormTexture.empty() ? 0.0f : prim.metallicFactor;
        mat.roughnessFactor = prim.roughnessFactor;
        mat.textureHandle = load(prim.baseColorTexture, "_tex");
        mat.normalMapHandle = load(prim.normalTexture, "_n");
        if (mat.normalMapHandle.isValid()) mat.bumpIntensity = 1.0f;
        mat.metallicRoughnessTextureHandle = load(prim.ormTexture, "_orm");
        mat.occlusionTextureHandle = load(prim.occlusionTexture, "_occ");
        mat.emissiveTextureHandle = load(prim.emissiveTexture, "_em");
        mat.cullMode = CullMode::Disabled;
        if (prim.alphaMode == "BLEND") {
            mat.blendMode = BlendMode::Alpha;
            mat.depthWrite = false;
        }
        applyGltfMaterialExtensions(prim, mat);

        Entity* e = scene->createEntity(name);
        e->addComponent<MeshComponent>(name)->materialHandle = materials->add(mat);
        e->transform().position = center + Vec3{0.0f, kCarLift, 0.0f};
        e->transform().scale = {kCarScale, kCarScale, kCarScale};
        parts_.push_back(e);
    }
}

// Wszystkie części obracają się wokół osi Y w swoim środku - mają wspólny środek modelu.
void ToyCar::update(float time) {
    // Kąt z czasu pokazu (sekundy zsumowane z dt), nie z liczby klatek - tempo nie zależy od FPS.
    // TransformComponent::rotation jest w RADIANACH, stąd radians().
    for (Entity* e : parts_) e->transform().rotation.y = radians(time * kTurnDegreesPerSecond);
}
