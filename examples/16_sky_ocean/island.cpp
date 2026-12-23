// Wyspa z zatoką: mapa wysokości z szumu i tekstury z reguł (wysokość, nachylenie).
#include "island.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/math.h"
#include "core/noise.h"
#include "object/terrain/terrain.h"
#include "object/terrain/terrain_layers.h"
#include "object/terrain/terrain_loader.h"

using namespace engine3d;

namespace ocean_demo {

namespace {

constexpr int kMapSize = 512;          // próbek na bok mapy wysokości
constexpr float kMetersPerSample = 6.0f;
constexpr float kMaxHeight = 330.0f;   // wysokość dla wartości 255 w mapie
constexpr float kSeabed = 12.0f;       // dno zatoki (ok. 48 m pod wodą)

// Odległość punktu od zatoki: koło plus szeroki przesmyk w stronę +Z (otwarte morze). Ujemna - wewnątrz zatoki.
float distanceToBay(float x, float z) {
    const float circle = std::hypot(x - kBayX, z - kBayZ) - 360.0f;
    const float channel = z > kBayZ ? std::fabs(x - kBayX) - 230.0f : circle;
    return std::min(circle, channel);
}

// Wysokość wyspy w punkcie świata [m].
float islandHeight(float x, float z) {
    const ValueNoise shape{11};
    const float wobble = shape.fbm(x / 420.0f, z / 420.0f, 4);

    // Ląd opada do dna przy brzegu mapy (poszarpana linia brzegowa dzięki szumowi).
    const float radius = std::hypot(x, z) / 1400.0f + wobble * 0.22f;
    const float land = 1.0f - smoothstep(0.55f, 0.92f, radius);

    // Góry: ostre granie na łagodnych wzgórzach.
    const float ridges = static_cast<float>(noise::ridged3(x, 0.0, z, 1.0 / 900.0, 4, 5));
    const float hills = 0.5f + 0.5f * shape.fbm(x / 260.0f + 40.0f, z / 260.0f, 4);
    const float mountains = 62.0f + hills * 50.0f + ridges * 165.0f;

    // Zbocze zatoki: miejscami klif (wąski pas), miejscami plaża (szeroki).
    const float slopeWidth = 130.0f + 260.0f * smoothstep(0.0f, 0.45f, shape.fbm(x / 340.0f - 9.0f, z / 340.0f + 3.0f, 2));
    const float shore = smoothstep(0.0f, slopeWidth, distanceToBay(x, z) + wobble * 90.0f);
    return kSeabed + (mountains - kSeabed) * land * shore;
}

}  // namespace

// Mapa wysokości (wartości 0..255, jak w plikach BMP) -> siatka -> encja -> tekstury według reguł.
std::shared_ptr<Terrain> createIsland(Engine& engine, Scene& scene) {
    std::vector<float> heights(static_cast<size_t>(kMapSize) * kMapSize);
    for (int iz = 0; iz < kMapSize; ++iz) {
        for (int ix = 0; ix < kMapSize; ++ix) {
            const float x = (static_cast<float>(ix) - kMapSize * 0.5f) * kMetersPerSample;
            const float z = (static_cast<float>(iz) - kMapSize * 0.5f) * kMetersPerSample;
            heights[static_cast<size_t>(iz) * kMapSize + ix] = std::clamp(islandHeight(x, z) / kMaxHeight, 0.0f, 1.0f) * 255.0f;
        }
    }
    auto terrain = std::make_shared<Terrain>();
    terrain->setHeightmap(heights, kMapSize);
    terrain->setScale(kMetersPerSample, kMaxHeight / 255.0f, 70.0f, 6);
    terrain->buildMesh();

    addTerrainSystems(engine, scene);
    TerrainComponent* component = nullptr;
    spawnTerrain(engine, scene, terrain, "island", &component);

    const ValueNoise noise{7};
    applyTerrainLayers(engine, *component, *terrain, {
        {"assets/textures/trawa.dds", 0, {}},   // podkład
        {"assets/textures/grass.dds", 1024, [=](const TerrainSample& s) {
             return smoothstep(0.05f, 0.4f, noise.fbm(s.x / 300.0f, s.z / 300.0f, 4)) * 0.8f;
         }},
        // Plaża i dno.
        {"assets/textures/piasek.dds", 1024, [=](const TerrainSample& s) {
             return 1.0f - smoothstep(kWaterLevel + 5.0f, kWaterLevel + 12.0f, s.height + noise.fbm(s.x / 70.0f, s.z / 70.0f, 3) * 5.0f);
         }},
        // Skała na stromych zboczach.
        {"assets/teren/wyspa/3_rock_y.bmp", 1024, [=](const TerrainSample& s) {
             return smoothstep(0.62f, 0.95f, s.slope + noise.fbm(s.x / 60.0f, s.z / 60.0f, 2) * 0.12f);
         }},
    }, "island_layers");
    return terrain;
}

}  // namespace ocean_demo
