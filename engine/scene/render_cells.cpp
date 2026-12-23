// Komórki renderu: odrzucanie całych grup nieruchomych obiektów (opis w render_cells.h).
#include "scene/render_cells.h"
#include "render/hiz_occlusion.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "core/entity.h"
#include "scene/mesh_component.h"
#include "render/mesh_manager.h"
#include "object/terrain/terrain_component.h"
#include "render/renderer.h"
#include "scene/scene.h"

namespace engine3d {

// Sześć płaszczyzn bryły widzenia (lewa, prawa, dół, góra, blisko, daleko) wyjętych wprost z macierzy widok*rzut.
// Każda płaszczyzna (a, b, c, d): punkt p jest po jej wewnętrznej stronie, gdy a*x + b*y + c*z + d >= 0.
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

// Klucz komórki (albo bloku) z dwóch numerów całkowitych: x w górnych 32 bitach, z w dolnych. Liczymy na
// uint64_t - numery bywają ujemne (świat po obu stronach zera), a przesuwanie ujemnej liczby ze znakiem było
// przed C++20 niezdefiniowane; na liczbach bez znaku zapis jest jednoznaczny w każdej wersji języka.
uint64_t cellKey(int64_t x, int64_t z) {
    return (static_cast<uint64_t>(x) << 32) | (static_cast<uint64_t>(z) & 0xffffffffu);
}

// Czy prostopadłościan leży w zasięgu BVH śledzenia promieni (kula wokół kamery, ShadowCullVolumes::rayTracingReach):
// poza kadrem nie widać go na ekranie, ale promień odbicia albo oświetlenia może w niego trafić.
bool withinRayTracingReach(const Vec3& min, const Vec3& max, const Vec3& camera, const ShadowCullVolumes& v) {
    if (v.rayTracingReach <= 0.0f) return false;
    const Vec3 nearest{std::clamp(camera.x, min.x, max.x), std::clamp(camera.y, min.y, max.y), std::clamp(camera.z, min.z, max.z)};
    return lengthSq(nearest - camera) <= v.rayTracingReach * v.rayTracingReach;
}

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
        const GpuMesh* gpu = meshes.findMesh(name);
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

// Przebudowa podziału sceny (po zmianie układu encji): nieruchome modele trafiają do komórek siatki kCellSize x kCellSize
// wg środka swoich granic, a komórka zbiera granice wszystkich swoich obiektów - ekstrakcja sprawdza wtedy jedną
// komórkę zamiast setek encji. Reszta (ruchome, animowane, teren) idzie na listę `dynamic_`, odwiedzaną co klatkę.
// Klucz komórki: dwa 32-bitowe numery (x, z) złożone w jedną liczbę 64-bitową.
void RenderCells::rebuild(Scene& scene, MeshManager& meshes) {
    builtVersion_ = scene.structureVersion();
    scene.noteRenderCellsRebuilt();   // zmienią się flagi inRenderCells (TransformSystem - lista nieruchomych)
    cells_.clear();
    dynamic_.clear();
    std::unordered_map<uint64_t, size_t> cellIndex;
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
        auto [it, inserted] = cellIndex.emplace(cellKey(ix, iz), cells_.size());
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
        const Matrix4& world = t.getWorldMatrix();
        cell.entities.push_back({e, Vec3{world.values[12], world.values[13], world.values[14]}, drawDistance});
        t.inRenderCells = true;
    }
    // Obiekty komórki od najdalej widocznego: gather kończy przegląd komórki na pierwszym, który jest za daleko
    // nawet w najbliższym punkcie komórki. stable_sort - kolejność równych jak na liście encji (powtarzalność).
    for (Cell& cell : cells_) {
        std::stable_sort(cell.entities.begin(), cell.entities.end(),
                         [](const CellEntity& a, const CellEntity& b) { return a.drawDistance > b.drawDistance; });
    }
    buildBlocks();
    stats_.cells = static_cast<uint32_t>(cells_.size());
    stats_.dynamicEntities = static_cast<uint32_t>(dynamic_.size());
    stats_.cellEntities = static_cast<uint32_t>(scene.getEntities().size() - dynamic_.size());
}

// Komórki ułożone blokami (sortowanie po numerze bloku), potem granice bloków.
void RenderCells::buildBlocks() {
    const float blockSize = kCellSize * static_cast<float>(kBlockCells);
    auto blockKey = [blockSize](const Cell& c) {
        const auto bx = static_cast<int64_t>(std::floor((c.min.x + c.max.x) * 0.5f / blockSize));
        const auto bz = static_cast<int64_t>(std::floor((c.min.z + c.max.z) * 0.5f / blockSize));
        return cellKey(bx, bz);
    };
    std::vector<std::pair<uint64_t, uint32_t>> order(cells_.size());
    for (uint32_t i = 0; i < cells_.size(); ++i) order[i] = {blockKey(cells_[i]), i};
    std::sort(order.begin(), order.end());
    std::vector<Cell> sorted;
    sorted.reserve(cells_.size());
    for (const auto& [key, index] : order) sorted.push_back(std::move(cells_[index]));
    cells_ = std::move(sorted);

    blocks_.clear();
    for (uint32_t i = 0; i < order.size(); ++i) {
        const Cell& c = cells_[i];
        if (i == 0 || order[i].first != order[i - 1].first) {
            blocks_.push_back({c.min, c.max, c.maxDrawDistance, c.anyShadows, i, i + 1});
            continue;
        }
        Block& b = blocks_.back();
        b.min = {std::min(b.min.x, c.min.x), std::min(b.min.y, c.min.y), std::min(b.min.z, c.min.z)};
        b.max = {std::max(b.max.x, c.max.x), std::max(b.max.y, c.max.y), std::max(b.max.z, c.max.z)};
        b.maxDrawDistance = std::max(b.maxDrawDistance, c.maxDrawDistance);
        b.anyShadows = b.anyShadows || c.anyShadows;
        b.endCell = i + 1;
    }
}

void RenderCells::gather(std::vector<RenderVisit>& out, const ViewFrustum* frustum, const Vec3& camera,
                         const Matrix4* view, const ShadowCullVolumes& shadows, float lodScale, bool lodEnabled,
                         const HiZFrame* hiz, float hizCameraMove) {
    out.clear();
    for (Entity* e : dynamic_) out.push_back({e, false});
    stats_.cameraCells = stats_.shadowCells = stats_.occludedCells = 0;
    const bool useReceivers = view && shadows.receiversUsable(*view);
    // Za daleko na wszystkie poziomy LOD (najbliższy punkt pudełka dalej niż najdalej rysowany obiekt).
    auto tooFar = [&](const Vec3& mn, const Vec3& mx, float maxDrawDistance) {
        if (!lodEnabled || !std::isfinite(maxDrawDistance)) return false;
        const Vec3 nearest{std::clamp(camera.x, mn.x, mx.x), std::clamp(camera.y, mn.y, mx.y), std::clamp(camera.z, mn.z, mx.z)};
        const float reach = maxDrawDistance * lodScale;
        return lengthSq(nearest - camera) > reach * reach;
    };
    // Obiekty odwiedzanej komórki, które z tej odległości jeszcze są rysowane. Ten sam warunek co chooseLod
    // (odległość od początku układu obiektu), więc pominięty obiekt i tak nie dałby paczki - ani na ekran, ani do cieni.
    // Komórka ma obiekty od najdalej widocznego: pierwszy za daleki nawet w najbliższym punkcie komórki kończy pętlę.
    uint32_t skippedFar = 0;
    auto addEntities = [&](const Cell& cell, bool shadowOnly) {
        if (!lodEnabled) {
            for (const CellEntity& ce : cell.entities) out.push_back({ce.entity, shadowOnly});
            return;
        }
        const Vec3 nearest{std::clamp(camera.x, cell.min.x, cell.max.x), std::clamp(camera.y, cell.min.y, cell.max.y),
                           std::clamp(camera.z, cell.min.z, cell.max.z)};
        const float nearestSq = lengthSq(nearest - camera);
        for (size_t i = 0; i < cell.entities.size(); ++i) {
            const CellEntity& ce = cell.entities[i];
            if (!std::isfinite(ce.drawDistance)) {
                out.push_back({ce.entity, shadowOnly});
                continue;
            }
            const float reach = ce.drawDistance * lodScale;
            if (reach * reach < nearestSq) {   // ten i wszystkie dalsze (bliżej znikające) - za daleko
                skippedFar += static_cast<uint32_t>(cell.entities.size() - i);
                break;
            }
            if (lengthSq(ce.origin - camera) > reach * reach) {
                ++skippedFar;
                continue;
            }
            out.push_back({ce.entity, shadowOnly});
        }
    };
    if (debugOut_) debugOut_->clear();
    auto debugBox = [&](const Vec3& mn, const Vec3& mx, RenderCellDebugState state, bool block) {
        if (debugOut_) debugOut_->push_back({mn, mx, state, block});
    };
    for (const Block& block : blocks_) {
        bool blockInView = true;   // false - blok poza kadrem (komórki mogą jeszcze rzucać cień)
        if (frustum) {
            // Komórka leży w pudełku bloku, więc odrzucenie bloku odrzuca każdą jego komórkę.
            if (tooFar(block.min, block.max, block.maxDrawDistance)) continue;
            // Poza kadrem albo w kadrze, ale zasłonięty w całości - na ekranie go nie ma.
            const bool outside = !frustum->intersects(block.min, block.max);
            const bool occluded = !outside && hiz && hizOccluded(*hiz, block.min, block.max, hizCameraMove);
            if (outside || occluded) {
                const bool casts = (block.anyShadows && castsIntoShadowVolumes(block.min, block.max, shadows, useReceivers)) ||
                                   withinRayTracingReach(block.min, block.max, camera, shadows);
                if (occluded || casts)
                    debugBox(block.min, block.max, occluded ? RenderCellDebugState::Occluded : RenderCellDebugState::ShadowOnly, true);
                if (!casts) {
                    stats_.occludedCells += occluded ? block.endCell - block.firstCell : 0;
                    continue;
                }
                blockInView = false;
            } else {
                debugBox(block.min, block.max, RenderCellDebugState::InView, true);
            }
        }
        for (uint32_t ci = block.firstCell; ci < block.endCell; ++ci) {
            const Cell& cell = cells_[ci];
            if (frustum) {
                if (tooFar(cell.min, cell.max, cell.maxDrawDistance)) continue;
                bool hidden = !blockInView || !frustum->intersects(cell.min, cell.max);
                bool occluded = false;
                if (!hidden && hiz && hizOccluded(*hiz, cell.min, cell.max, hizCameraMove)) {
                    hidden = occluded = true;
                    ++stats_.occludedCells;
                }
                if (hidden) {
                    const bool casts = (cell.anyShadows && castsIntoShadowVolumes(cell.min, cell.max, shadows, useReceivers)) ||
                                       withinRayTracingReach(cell.min, cell.max, camera, shadows);
                    if (occluded || casts)
                        debugBox(cell.min, cell.max, occluded ? RenderCellDebugState::Occluded : RenderCellDebugState::ShadowOnly, false);
                    if (!casts) continue;
                    ++stats_.shadowCells;
                    addEntities(cell, true);
                    continue;
                }
            }
            debugBox(cell.min, cell.max, RenderCellDebugState::InView, false);
            ++stats_.cameraCells;
            addEntities(cell, false);
        }
    }
    stats_.skippedFarEntities = skippedFar;
}

} // namespace engine3d
