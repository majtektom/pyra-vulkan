// Proceduralne maski warstw terenu: reguły gry (wysokość, nachylenie, własne kształty) -> tekstury masek.
#include "object/terrain/terrain_layers.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/engine.h"
#include "core/logger.h"
#include "object/terrain/terrain.h"
#include "object/terrain/terrain_component.h"
#include "render/renderer.h"

namespace engine3d {

namespace {
// Maska jednej warstwy: piksel (i, j) odpowiada punktowi świata, który shader terenu próbkuje UV = (i, j) / N
// (UV maski = pozycja lokalna terenu / rozmiar świata, teren zaczyna się w worldOffset).
std::vector<uint8_t> buildMask(Engine& engine, const Terrain& terrain, const TerrainLayerRule& rule) {
    const int n = std::max(16, rule.maskSize);
    const float size = terrain.worldSizeXZ();
    const Vec3 origin = terrain.worldOffset();
    const float cell = size / static_cast<float>(n);
    const float e = std::max(2.0f, cell * 0.5f);   // krok do liczenia nachylenia
    std::vector<uint8_t> rgba(static_cast<size_t>(n) * n * 4);
    engine.getJobSystem().parallelFor(static_cast<size_t>(n), [&](size_t begin, size_t end) {
        for (size_t j = begin; j < end; ++j) {
            for (int i = 0; i < n; ++i) {
                TerrainSample s;
                s.x = origin.x + (static_cast<float>(i) + 0.5f) * cell;
                s.z = origin.z + (static_cast<float>(j) + 0.5f) * cell;
                s.height = terrain.getHeight(s.x, s.z);
                const float dx = terrain.getHeight(s.x + e, s.z) - terrain.getHeight(s.x - e, s.z);
                const float dz = terrain.getHeight(s.x, s.z + e) - terrain.getHeight(s.x, s.z - e);
                s.slope = std::sqrt(dx * dx + dz * dz) / (2.0f * e);
                const float w = std::clamp(rule.weight ? rule.weight(s) : 0.0f, 0.0f, 1.0f);
                const auto v = static_cast<uint8_t>(std::lround(w * 255.0f));
                uint8_t* px = &rgba[(j * static_cast<size_t>(n) + static_cast<size_t>(i)) * 4];
                px[0] = px[1] = px[2] = v;
                px[3] = 255;
            }
        }
    });
    return rgba;
}
} // namespace

void applyTerrainLayers(Engine& engine, TerrainComponent& component, const Terrain& terrain,
                        const std::vector<TerrainLayerRule>& layers, const std::string& name) {
    Renderer* renderer = engine.getRenderer();
    const uint32_t count = std::min<uint32_t>(static_cast<uint32_t>(layers.size()), kMaxTerrainLayers);
    for (uint32_t i = 0; i < count; ++i) {
        const TerrainLayerRule& rule = layers[i];
        component.layerTextureHandles[i] = renderer->loadTexture(name + "_layer_" + std::to_string(i), rule.texture);
        if (i == 0) continue;   // podkład - bez maski
        const int n = std::max(16, rule.maskSize);
        component.layerMaskHandles[i] = renderer->loadTextureFromRgba8(name + "_mask_" + std::to_string(i),
                                                                       buildMask(engine, terrain, rule),
                                                                       static_cast<uint32_t>(n), static_cast<uint32_t>(n));
    }
    component.layerCount = count;
    component.layerBlendEnabled = true;
    component.layerWorldSize = terrain.worldSizeXZ();
    LOG_INFO("Teren {}: {} warstw z masek proceduralnych", name, count);
}

} // namespace engine3d
