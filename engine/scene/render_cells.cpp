// Komórki renderu: odrzucanie całych grup nieruchomych obiektów (opis w render_cells.h).
#include "scene/render_cells.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "core/entity.h"
#include "core/mesh_component.h"
#include "core/mesh_manager.h"
#include "object/terrain/terrain_component.h"
#include "render/renderer.h"
#include "scene/scene.h"

namespace engine3d {

ViewFrustum ViewFrustum::fromViewProjection(const Matrix4& m) {
    // Płaszczyzny z wierszy macierzy (metoda Gribba-Hartmanna): punkt jest w kadrze, gdy -w <= x <= w i -w <= y <= w
    // w przestrzeni clip. Wiersz i macierzy (kolumnowej) to m[i], m[4+i], m[8+i], m[12+i].
    auto row = [&](int i, float out[4]) {
        for (int k = 0; k < 4; ++k) out[k] = m.values[k * 4 + i];
    };
    float r0[4], r1[4], r3[4];
    row(0, r0);
    row(1, r1);
    row(3, r3);
    ViewFrustum f;
    for (int k = 0; k < 4; ++k) {
        f.planes[0][k] = r3[k] + r0[k];   // lewa:  x >= -w
        f.planes[1][k] = r3[k] - r0[k];   // prawa: x <= w
        f.planes[2][k] = r3[k] + r1[k];   // y >= -w
        f.planes[3][k] = r3[k] - r1[k];   // y <= w
    }
    return f;
}

bool ViewFrustum::intersects(const Vec3& min, const Vec3& max) const {
    for (const auto& p : planes) {
        // Róg prostopadłościanu najdalej "do środka" płaszczyzny - gdy nawet on jest na zewnątrz, cały jest.
        const float x = p[0] >= 0.0f ? max.x : min.x;
        const float y = p[1] >= 0.0f ? max.y : min.y;
        const float z = p[2] >= 0.0f ? max.z : min.z;
        if (p[0] * x + p[1] * y + p[2] * z + p[3] < 0.0f) return false;
    }
    return true;
}

namespace {

// Czy prostopadłościan może rzucić cień w kadr: trafia w kwadrat którejś kaskady słońca i w obszar jej odbiorców
// (shadow_receivers.h) albo w zasięg światła lokalnego z cieniem. Dane są z poprzedniej klatki (kamera mogła się
// przesunąć albo obrócić), więc zapas jest duży: 10% mapy w x/y i 10% szerokości kaskady w głębokości.
bool castsIntoShadowVolumes(const Vec3& min, const Vec3& max, const ShadowCullVolumes& v, bool useReceivers) {
    if (!v.valid) return true;
    if (!v.shadowsEnabled) return false;
    constexpr float kLimit = 1.1f;
    constexpr float kReceiverMargin = 0.1f;
    const Vec3 center = (min + max) * 0.5f, extent = (max - min) * 0.5f;
    for (size_t c = 0; c < v.sunCascades.size(); ++c) {
        const Matrix4& m = v.sunCascades[c];
        float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
        for (int i = 0; i < 8; ++i) {
            const Vec3 p{(i & 1) ? max.x : min.x, (i & 2) ? max.y : min.y, (i & 4) ? max.z : min.z};
            const float x = m.values[0] * p.x + m.values[4] * p.y + m.values[8] * p.z + m.values[12];
            const float y = m.values[1] * p.x + m.values[5] * p.y + m.values[9] * p.z + m.values[13];
            x0 = std::min(x0, x);
            x1 = std::max(x1, x);
            y0 = std::min(y0, y);
            y1 = std::max(y1, y);
        }
        if (x1 < -kLimit || x0 > kLimit || y1 < -kLimit || y0 > kLimit) continue;   // poza kwadratem kaskady
        if (!useReceivers || c >= v.sunReceivers.size()) return true;
        // Szerokość kaskady w świecie: wiersz x macierzy ortho to kierunek "w prawo" światła razy 2/szerokość.
        const float width = 2.0f / std::max(length(Vec3{m.values[0], m.values[4], m.values[8]}), 1e-6f);
        if (shadowReachesReceivers(center, extent, m, v.sunReceivers[c], kReceiverMargin, 0.1f * width)) return true;
    }
    for (const auto& [pos, reach] : v.localLights) {
        const Vec3 nearest{std::clamp(pos.x, min.x, max.x), std::clamp(pos.y, min.y, max.y), std::clamp(pos.z, min.z, max.z)};
        if (lengthSq(nearest - pos) <= reach * reach) return true;
    }
    return false;
}

// Granice obiektu w świecie: suma granic wszystkich jego siatek (główna + poziomy LOD - kartki liści na dalszych
// poziomach są powiększone i wystają poza pełny model). false - któraś siatka bez granic albo jeszcze nie wczytana.
bool entityBounds(const MeshComponent& mc, const Matrix4& world, MeshManager& meshes, Vec3& outMin, Vec3& outMax) {
    bool any = false;
    auto add = [&](const std::string& name) {
        if (name.empty()) return true;   // poziom "nie rysuj"
        auto gpu = meshes.getMesh(name);
        if (!gpu || !gpu->hasBounds || gpu->instanceBuffer) return false;
        Vec3 mn, mx;
        transformBounds(world, gpu->boundsMin, gpu->boundsMax, mn, mx);
        if (!any) {
            outMin = mn;
            outMax = mx;
            any = true;
        } else {
            outMin = {std::min(outMin.x, mn.x), std::min(outMin.y, mn.y), std::min(outMin.z, mn.z)};
            outMax = {std::max(outMax.x, mx.x), std::max(outMax.y, mx.y), std::max(outMax.z, mx.z)};
        }
        return true;
    };
    if (!add(mc.meshName)) return false;
    for (const MeshLod& lod : mc.lods)
        if (!add(lod.meshName)) return false;
    return any;
}

} // namespace

void RenderCells::update(Scene& scene, MeshManager& meshes) {
    const bool moved = scene.takeRenderCellsMoved();
    if (moved || builtVersion_ != scene.structureVersion()) rebuild(scene, meshes);
}

void RenderCells::rebuild(Scene& scene, MeshManager& meshes) {
    builtVersion_ = scene.structureVersion();
    cells_.clear();
    dynamic_.clear();
    std::unordered_map<int64_t, size_t> cellIndex;
    const float inf = std::numeric_limits<float>::infinity();
    for (const auto& owned : scene.getEntities()) {
        Entity* e = owned.get();
        TransformComponent& t = e->transform();
        t.inRenderCells = false;
        auto* mc = e->getComponent<MeshComponent>();
        // Do komórek tylko aktywne, nieruchome modele bez animacji; nieaktywna encja ma jeszcze niepoliczoną
        // macierz świata (TransformSystem ją pomija), więc jej granice byłyby złe.
        Vec3 mn, mx;
        const bool eligible = mc && mc->stationary && e->isActive() && mc->isActive() && !t.movedFromRenderCells &&
                              t.worldCache.valid && mc->skinVertexBuffer == VK_NULL_HANDLE &&
                              !e->getComponent<TerrainComponent>() && entityBounds(*mc, t.getWorldMatrix(), meshes, mn, mx);
        if (!eligible) {
            dynamic_.push_back(e);
            continue;
        }
        const Vec3 c = (mn + mx) * 0.5f;
        const auto ix = static_cast<int64_t>(std::floor(c.x / kCellSize));
        const auto iz = static_cast<int64_t>(std::floor(c.z / kCellSize));
        auto [it, inserted] = cellIndex.emplace((ix << 32) ^ (iz & 0xffffffff), cells_.size());
        if (inserted) {
            cells_.emplace_back();
            cells_.back().min = mn;
            cells_.back().max = mx;
        }
        Cell& cell = cells_[it->second];
        cell.min = {std::min(cell.min.x, mn.x), std::min(cell.min.y, mn.y), std::min(cell.min.z, mn.z)};
        cell.max = {std::max(cell.max.x, mx.x), std::max(cell.max.y, mx.y), std::max(cell.max.z, mx.z)};
        // Najdalsza odległość, z której obiekt jest jeszcze rysowany: koniec strefy przejścia do poziomu
        // "nie rysuj" (MeshComponent::chooseLod), bez takiego poziomu - zawsze.
        const float drawDistance = !mc->lods.empty() && mc->lods.back().meshName.empty()
                                       ? mc->lods.back().fromDistance * (1.0f + 0.5f * mc->lodFadeFraction)
                                       : inf;
        cell.maxDrawDistance = std::max(cell.maxDrawDistance, drawDistance);
        cell.anyShadows = cell.anyShadows || mc->castShadows;
        cell.entities.push_back(e);
        t.inRenderCells = true;
    }
    stats_.cells = static_cast<uint32_t>(cells_.size());
    stats_.dynamicEntities = static_cast<uint32_t>(dynamic_.size());
    stats_.cellEntities = static_cast<uint32_t>(scene.getEntities().size() - dynamic_.size());
}

void RenderCells::gather(std::vector<RenderVisit>& out, const ViewFrustum* frustum, const Vec3& camera,
                         const Matrix4* view, const ShadowCullVolumes& shadows, float lodScale, bool lodEnabled) {
    out.clear();
    for (Entity* e : dynamic_) out.push_back({e, false});
    stats_.cameraCells = stats_.shadowCells = 0;
    const bool useReceivers = view && shadows.receiversUsable(*view);
    for (const Cell& cell : cells_) {
        if (frustum) {
            // Odległość od kamery do najbliższego punktu komórki - dalej niż najdalszy poziom LOD: nic do rysowania.
            if (lodEnabled && std::isfinite(cell.maxDrawDistance)) {
                const Vec3 nearest{std::clamp(camera.x, cell.min.x, cell.max.x), std::clamp(camera.y, cell.min.y, cell.max.y),
                                   std::clamp(camera.z, cell.min.z, cell.max.z)};
                const float reach = cell.maxDrawDistance * lodScale;
                if (lengthSq(nearest - camera) > reach * reach) continue;
            }
            if (!frustum->intersects(cell.min, cell.max)) {
                if (!cell.anyShadows || !castsIntoShadowVolumes(cell.min, cell.max, shadows, useReceivers)) continue;
                ++stats_.shadowCells;
                for (Entity* e : cell.entities) out.push_back({e, true});
                continue;
            }
        }
        ++stats_.cameraCells;
        for (Entity* e : cell.entities) out.push_back({e, false});
    }
}

} // namespace engine3d
