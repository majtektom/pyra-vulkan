#include "scene/render_extraction_system.h"

#include <cstdlib>

#include "core/entity.h"
#include "core/mesh_component.h"
#include "object/terrain/terrain_component.h"
#include "core/asset_registry.h"
#include "core/mesh_manager.h"
#include "core/job_system.h"
#include "profiling/profiler.h"
#include "render/material_manager.h"
#include "render/material_system.h"
#include "render/renderer.h"

namespace engine3d {

RenderExtractionSystem::RenderExtractionSystem(
    MaterialManager& materialManager,
    MaterialSystem& materialSystem,
    MeshManager& meshManager,
    AssetRegistry& assetRegistry,
    JobSystem& jobs,
    const Renderer& renderer)
    : materialManager_(materialManager),
      materialSystem_(materialSystem),
      meshManager_(meshManager),
      assetRegistry_(assetRegistry),
      jobs_(jobs),
      renderer_(renderer) {}

void RenderExtractionSystem::update(Scene& scene, float /*deltaTime*/) {
    scene.clearRenderPackets();
    if (scene.getEntities().empty()) return;

    // Poziomy szczegółów (MeshComponent::lods) wg odległości od kamery tej klatki (CameraExtractionSystem jest
    // wcześniej). ENGINE_LOD=0 - zawsze pełne siatki, ENGINE_LOD_SCALE=<x> - mnożnik odległości poziomów,
    // ENGINE_LOD_FADE=0 - przeskok poziomów zamiast płynnego przejścia (dithering).
    // Odrzucanie: ENGINE_RENDER_CELLS=0 - bez komórek (każda encja co klatkę), ENGINE_FRUSTUM_CULL=0 - paczki spoza
    // kadru też w G-Bufferze (jak dawniej; porównania).
    auto envOff = [](const char* name) {
        const char* v = std::getenv(name);
        return v && v[0] == '0';
    };
    static const bool lodEnabled = !envOff("ENGINE_LOD");
    static const bool lodFade = !envOff("ENGINE_LOD_FADE");
    static const bool cellsEnabled = !envOff("ENGINE_RENDER_CELLS");
    static const bool frustumCull = !envOff("ENGINE_FRUSTUM_CULL");
    static const float lodScale = [] {
        const char* v = std::getenv("ENGINE_LOD_SCALE");
        const float s = v ? static_cast<float>(std::atof(v)) : 1.0f;
        return s > 0.0f ? s : 1.0f;
    }();
    const bool hasView = scene.hasFrameView();
    const Vec3 viewPoint = scene.frameView().cameraPosition;
    const Vec3* lodView = lodEnabled && hasView ? &viewPoint : nullptr;
    const ViewFrustum frustum =
        ViewFrustum::fromViewProjection(multiply(scene.frameView().projection, scene.frameView().view));
    const ViewFrustum* cullFrustum = hasView && frustumCull ? &frustum : nullptr;

    // ------------------------------------------------------------------
    // Krok 0: lista obiektów do odwiedzenia - komórki nieruchomych obiektów poza kadrem i poza obszarem cieni
    // odpadają w całości (scene/render_cells.h), reszta encji jest odwiedzana co klatkę.
    // ------------------------------------------------------------------
    {
        PROFILE_SCOPE("ekstrakcja.komórki");
        if (cellsEnabled) {
            cells_.update(scene, meshManager_);
            cells_.gather(visits_, cullFrustum, viewPoint, hasView ? &scene.frameView().view : nullptr,
                          renderer_.shadowCullVolumes(), lodScale, lodEnabled);
            const RenderCellStats& st = cells_.stats();
            Profiler::get().count("komórki w kadrze", st.cameraCells);
            Profiler::get().count("komórki tylko cieni", st.shadowCells);
            Profiler::get().count("komórki pominięte", st.cells - st.cameraCells - st.shadowCells);
        } else {
            visits_.clear();
            for (const auto& e : scene.getEntities()) visits_.push_back({e.get(), false});
        }
        Profiler::get().count("encje odwiedzone", static_cast<double>(visits_.size()));
    }
    const size_t visitCount = visits_.size();

    // ------------------------------------------------------------------
    // Krok 1 (single-thread): Rozwiązywanie materiałów.
    // resolveMaterialIfNeeded() modyfikuje MeshComponent::materialInstance.
    // Musi być sekwencyjne – shared_ptr assignment nie jest thread-safe.
    // ------------------------------------------------------------------
    {
        PROFILE_SCOPE("ekstrakcja.materiały");
        for (const RenderVisit& visit : visits_) {
            Entity* entity = visit.entity;
            if (!entity->isActive()) continue;
            if (auto* mc = entity->getComponent<MeshComponent>()) {
                resolveMaterialIfNeeded(*mc);
                // Poziomy LOD z własnym materiałem (impostor).
                for (MeshLod& lod : mc->lods)
                    if (lod.material.isValid() && !lod.materialInstance)
                        if (const Material* m = materialManager_.get(lod.material))
                            lod.materialInstance = materialSystem_.getOrCreateMaterialInstance(*m);
            }
            if (auto* tc = entity->getComponent<TerrainComponent>()) {
                resolveMaterialIfNeeded(*tc);
            }
        }
    }

    // ------------------------------------------------------------------
    // Krok 2 (multi-thread): Równoległa ekstrakcja paczek renderowania.
    //
    // Każdy wątek roboczy JobSystem ma STAŁY indeks (0..N-1) przypisany raz
    // przy starcie puli. JobSystem::currentWorkerIndex() zwraca ten indeks.
    // To eliminuje wszelkie wyścigi przy przypisywaniu buforów lokalnych.
    //
    // Bezpieczeństwo wątkowe:
    //  a) localBuffers[i] – wyłącznie wątek i pisze do swojego bufora.
    //  b) getMesh() – tylko odczyt z mapy (brak zapisu w tym czasie).
    //  c) getWorldMatrix() – tylko odczyt (TransformSystem zakończył).
    //  d) materialInstance – tylko odczyt (Krok 1 zakończył).
    //  e) registerTexture() – thread-safe (shared_mutex w AssetRegistry).
    // ------------------------------------------------------------------
    // Bufor na każdy wątek roboczy + jeden dla wątku wywołującego (on też przetwarza kawałki) - JobSystem::currentSlot.
    // Wektory są polem systemu: pamięć zostaje między klatkami (clear nie zwalnia pojemności).
    const size_t nSlots = jobs_.threadCount() + 1;
    auto& localBuffers = localBuffers_;
    localBuffers.resize(nSlots);
    {
        const size_t estPerBuf = std::max<size_t>(4, visitCount / nSlots + 4);
        for (auto& buf : localBuffers) {
            buf.clear();
            buf.reserve(estPerBuf);
        }
    }

    {
    PROFILE_SCOPE("ekstrakcja.równoległa");
    jobs_.parallelFor(visitCount, [&](size_t begin, size_t end) {
        // Bufor tego wątku: indeks wątku roboczego albo ostatni (wątek wywołujący) - stały dla wątku.
        auto& myBuf = localBuffers[jobs_.currentSlot()];

        for (size_t i = begin; i < end; ++i) {
            const RenderVisit& visit = visits_[i];
            Entity* entity = visit.entity;
            if (!entity->isActive()) continue;

            if (auto* mc = entity->getComponent<MeshComponent>()) {
                // Komórka tylko do cieni: obiekt bez cienia nie ma tu nic do zrobienia.
                if (mc->isActive() && (!visit.shadowOnly || mc->castShadows)) {
                    const size_t prevCount = myBuf.size();
                    mc->collectRenderPackets(myBuf, meshManager_, lodView, lodScale, lodFade);

                    for (size_t pi = prevCount; pi < myBuf.size(); ++pi) {
                        RenderPacket& packet = myBuf[pi];
                        // Poza kadrem kamery: paczka tylko do map cieni (G-Buffer jej nie rysuje; renderer sam
                        // odrzuci ją w kaskadach, w które nie trafia). Bez cienia RenderScene ją pominie.
                        if (visit.shadowOnly ||
                            (cullFrustum && packet.hasBounds && !cullFrustum->intersects(packet.boundsMin, packet.boundsMax))) {
                            packet.shadowOnly = true;
                        }
                        resolvePacketAssetHandles(packet);   // materialHandle ustawia już paczka (poziom LOD)
                        renderer_.prepareRenderPacket(packet);
                    }
                }
            }

            if (auto* tc = entity->getComponent<TerrainComponent>()) {
                if (tc->isActive()) {
                    const size_t prevCount = myBuf.size();
                    const bool tessActive = renderer_.isTessellationEnabled() && renderer_.isTessellationSupported();
                    const float tessLevel = renderer_.getTessellationLevel();
                    tc->collectRenderPackets(myBuf, meshManager_, tessActive, tessLevel);

                    for (size_t pi = prevCount; pi < myBuf.size(); ++pi) {
                        // Paczki debug: nie nadpisujemy materialHandle, chyba że to główna paczka terenu
                        if (!myBuf[pi].materialHandle.isValid()) {
                            // ustawione już w collectRenderPackets (ramka debug)
                        } else {
                            myBuf[pi].materialHandle = tc->materialHandle;
                        }
                        resolvePacketAssetHandles(myBuf[pi]);
                        renderer_.prepareRenderPacket(myBuf[pi]);
                    }
                }
            }
        }
    });
    }

    // ------------------------------------------------------------------
    // Krok 3 (single-thread): Scalanie lokalnych buforów wątków.
    // ------------------------------------------------------------------
    PROFILE_SCOPE("ekstrakcja.scalanie");
    auto& packets = scene.mutableRenderPackets();
    size_t total = 0;
    for (const auto& buf : localBuffers) total += buf.size();
    packets.reserve(total);
    for (auto& buf : localBuffers) {
        for (auto& p : buf) packets.push_back(std::move(p));
    }
}

void RenderExtractionSystem::resolveMaterialIfNeeded(MeshComponent& meshComponent) {
    if (meshComponent.materialInstance) return;

    const Material* material = meshComponent.materialHandle.isValid()
        ? materialManager_.get(meshComponent.materialHandle)
        : nullptr;
    if (!material) return;

    meshComponent.materialInstance = materialSystem_.getOrCreateMaterialInstance(*material);
}

void RenderExtractionSystem::resolveMaterialIfNeeded(TerrainComponent& tc) {
    if (!tc.materialInstance) {
        const Material* material = tc.materialHandle.isValid()
            ? materialManager_.get(tc.materialHandle)
            : nullptr;
        if (material) {
            tc.materialInstance = materialSystem_.getOrCreateMaterialInstance(*material);
        }
    }
}

void RenderExtractionSystem::resolvePacketAssetHandles(RenderPacket& packet) {
    if (!packet.material) return;

    packet.diffuseTextureHandle = packet.material->getDiffuseHandle();
    packet.normalTextureHandle = packet.material->getNormalHandle();
    packet.metallicRoughnessTextureHandle = packet.material->getMetallicRoughnessHandle();
    packet.occlusionTextureHandle = packet.material->getOcclusionHandle();
    packet.emissiveTextureHandle = packet.material->getEmissiveHandle();
}

} // namespace engine3d