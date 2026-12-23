// Pochodnie i halogeny na brzegu zatoki.
#include "lamps.h"

#include <cmath>
#include <optional>
#include <string>

#include "core/engine.h"
#include "core/entity.h"
#include "core/light_component.h"
#include "core/mesh_builder.h"
#include "core/mesh_component.h"
#include "core/noise.h"
#include "island.h"
#include "object/terrain/terrain.h"
#include "scene/scene.h"

using namespace engine3d;

namespace ocean_demo {

namespace {

// Lampy są większe i mocniejsze od prawdziwych - zatoka ma ponad 700 m, zwykłej pochodni nie byłoby z drugiego brzegu widać.
constexpr float kTorchHeight = 5.0f;
constexpr float kTorchIntensity = 9.0f;
constexpr float kTorchRange = 32.0f;        // odległość połowy jasności [m]
constexpr float kMastHeight = 20.0f;
constexpr float kFloodlightIntensity = 7.0f;
constexpr float kFloodlightRange = 150.0f;
constexpr float kFloodlightTarget = 150.0f; // jak daleko od masztu stożek pada na wodę [m]

// Kierunki od środka zatoki (stopnie: 0 - wschód, 270 - w głąb zatoki, naprzeciw kamery startowej). Przesmyk na otwarte
// morze leży przy 90 stopniach - tam brzegu nie ma.
constexpr float kTorchAngles[] = {186.0f, 204.0f, 222.0f, 236.0f, 250.0f, 264.0f, 290.0f, 318.0f, 346.0f};
struct Floodlight {
    float angle;
    Vec3 color;
};
constexpr Floodlight kFloodlights[] = {
    {213.0f, {1.0f, 0.95f, 0.85f}},   // biały halogen
    {243.0f, {0.75f, 0.87f, 1.0f}},   // zimny
    {277.0f, {1.0f, 0.95f, 0.85f}},
    {304.0f, {1.0f, 0.72f, 0.35f}},   // żółta lampa sodowa
    {332.0f, {0.75f, 0.87f, 1.0f}},
};

// Kierunek od środka zatoki (poziomy, jednostkowy).
Vec3 directionAt(float degrees) {
    const float angle = radians(degrees);
    return {std::cos(angle), 0.0f, std::sin(angle)};
}

// Pierwsze miejsce od środka zatoki w danym kierunku, gdzie teren wystaje ponad wodę o clearance [m].
std::optional<Vec3> findShore(const Terrain& terrain, const Vec3& direction, float clearance) {
    for (float distance = 100.0f; distance < 1000.0f; distance += 1.0f) {
        const float x = kBayX + direction.x * distance, z = kBayZ + direction.z * distance;
        const float height = terrain.getHeight(x, z);
        if (height > kWaterLevel + clearance) return Vec3{x, height, z};
    }
    return std::nullopt;
}

// Siatki lamp; świecące części osobno, bo mają własny materiał. Oś +Z halogenu patrzy na wodę.
void buildLampMeshes(MeshManager& meshes) {
    const Vec3 wood{0.28f, 0.18f, 0.10f}, steel{0.30f, 0.31f, 0.33f};
    MeshBuilder torch;   // kij zaczyna się pod ziemią - na stoku nie wisi w powietrzu
    torch.cylinder({0.0f, -2.0f, 0.0f}, 0.14f, kTorchHeight + 1.2f, 6, wood);
    torch.cylinder({0.0f, kTorchHeight - 1.1f, 0.0f}, 0.28f, 0.7f, 8, {0.2f, 0.17f, 0.14f});
    meshes.loadMesh("lamp_torch", torch.build());
    MeshBuilder flame;
    flame.cone({0.0f, kTorchHeight - 0.5f, 0.0f}, 0.42f, 1.5f, 8, {1.0f, 1.0f, 1.0f});
    meshes.loadMesh("lamp_flame", flame.build());
    MeshBuilder mast;
    mast.cylinder({0.0f, -5.0f, 0.0f}, 0.22f, kMastHeight + 5.0f, 8, steel);
    mast.box({0.0f, kMastHeight, 0.0f}, {3.4f, 0.25f, 0.25f}, steel);
    for (float x : {-1.1f, 1.1f}) mast.box({x, kMastHeight, 0.45f}, {1.5f, 1.1f, 0.6f}, steel);
    meshes.loadMesh("lamp_mast", mast.build());
    MeshBuilder glass;
    for (float x : {-1.1f, 1.1f}) glass.box({x, kMastHeight, 0.78f}, {1.3f, 0.9f, 0.06f}, {1.0f, 1.0f, 1.0f});
    meshes.loadMesh("lamp_glass", glass.build());
}

// Materiał świecący (siła > 1 - wokół lampy pojawia się poświata).
MaterialHandle glowMaterial(Engine& engine, const std::string& name, const Vec3& color, float strength) {
    Material material;
    material.name = name;
    material.color = {color.x, color.y, color.z, 1.0f};
    material.metallicFactor = 0.0f;
    material.roughnessFactor = 0.9f;
    material.emissionColor = {color.x, color.y, color.z, 1.0f};
    material.emissionStrength = strength;
    return engine.getMaterialManager()->add(material);
}

}  // namespace

// Lampy co kilkanaście stopni brzegu; kierunek bez brzegu (przesmyk) jest pomijany.
ShoreLamps::ShoreLamps(Engine& engine, Scene& scene, const Terrain& terrain) {
    buildLampMeshes(*engine.getMeshManager());
    Material solid;
    solid.name = "lamp_solid";
    solid.metallicFactor = 0.0f;
    solid.roughnessFactor = 0.8f;
    const MaterialHandle solidMaterial = engine.getMaterialManager()->add(solid);

    int count = 0;
    const auto addPart = [&](const char* mesh, MaterialHandle material, const Vec3& position, float yaw, bool castShadows) {
        Entity* entity = scene.createEntity("lamp_part_" + std::to_string(++count));
        auto* component = entity->addComponent<MeshComponent>(mesh);
        component->materialHandle = material;
        component->castShadows = castShadows;
        entity->transform().position = position;
        entity->transform().rotation.y = yaw;
        return entity;
    };

    const Vec3 fire{1.0f, 0.5f, 0.17f};
    const MaterialHandle flameMaterial = glowMaterial(engine, "lamp_flame", fire, 6.0f);
    for (float angle : kTorchAngles) {
        const std::optional<Vec3> shore = findShore(terrain, directionAt(angle), 1.5f);
        if (!shore) continue;
        addPart("lamp_torch", solidMaterial, *shore, 0.0f, true);
        glowing_.push_back(addPart("lamp_flame", flameMaterial, *shore, 0.0f, false));
        Entity* light = scene.createPointLight("lamp_light_" + std::to_string(++count), *shore + Vec3{0.0f, kTorchHeight + 0.5f, 0.0f},
                                               fire, kTorchIntensity, kTorchRange);
        auto* component = light->getComponent<LightComponent>();
        component->castShadows = false;   // mapy cieni są cztery - zostają dla halogenów
        glowing_.push_back(light);
        torches_.push_back(component);
    }

    for (const Floodlight& flood : kFloodlights) {
        const Vec3 outward = directionAt(flood.angle);
        const std::optional<Vec3> shore = findShore(terrain, outward, 4.0f);
        if (!shore) continue;
        const float yaw = std::atan2(-outward.x, -outward.z);   // oś +Z modelu w stronę wody
        addPart("lamp_mast", solidMaterial, *shore, yaw, true);
        const MaterialHandle glass = glowMaterial(engine, "lamp_glass_" + std::to_string(count), flood.color, 8.0f);
        glowing_.push_back(addPart("lamp_glass", glass, *shore, yaw, false));
        const Vec3 head = *shore + Vec3{0.0f, kMastHeight, 0.0f} - outward * 1.4f;   // przed szybą, żeby maszt nie rzucał cienia na stożek
        const Vec3 target{shore->x - outward.x * kFloodlightTarget, kWaterLevel, shore->z - outward.z * kFloodlightTarget};
        Entity* light = scene.createSpotLight("lamp_light_" + std::to_string(++count), head, target - head, flood.color,
                                              kFloodlightIntensity, kFloodlightRange, 14.0f, 24.0f);
        glowing_.push_back(light);
    }
}

// Gaśnie światło razem ze świecącą częścią - zostaje ciemny słup.
void ShoreLamps::setEnabled(bool enabled) {
    for (Entity* entity : glowing_) entity->setActive(enabled);
}

// Ogień: wolne falowanie jasności i szybkie drgania z szumu, każda pochodnia w swoim rytmie.
void ShoreLamps::update(float time) {
    static const ValueNoise noise{4242u};
    float seed = 0.0f;
    for (LightComponent* torch : torches_) {
        seed += 17.3f;
        torch->intensity = kTorchIntensity * (1.0f + 0.25f * noise.value(time * 1.7f, seed) + 0.15f * noise.value(time * 11.0f, seed + 5.5f));
    }
}

}  // namespace ocean_demo
