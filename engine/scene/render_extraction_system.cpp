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

// Ekstrakcja: zamienia encje sceny na listę paczek renderowania (RenderPacket - siatka, materiał, macierz, flagi),
// z której renderer rysuje klatkę, nie dotykając encji. Kroki opisane niżej: 0 - które encje w ogóle odwiedzić
// (komórki, kadr, zasłonięcie), 1 - paczki na wielu wątkach, 2 - encje bez materiału na jednym wątku, 3 - scalenie
// buforów wątków na listy przebiegów (Scene::frameRenderScene).
void RenderExtractionSystem::update(Scene& scene, float /*deltaTime*/) {
    RenderScene& renderScene = scene.frameRenderScene();
    renderScene.clear();
    renderScene.setCollectShadows(renderer_.shadowsEnabled());   // cienie wyłączone - bez listy cieni
    renderScene.setCollectRayTracing(renderer_.rayTracingSceneNeeded());   // BVH - osobna lista, też bez cieni
    const bool collectRayTracing = renderScene.collectsRayTracing();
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
            cells_.setDebugOutput(scene.renderCellsDebug() ? &scene.renderCellsDebugBoxes() : nullptr);
            // Test zasłonięcia komórek kaflami głębokości ukończonej klatki (renderer_occlusion.cpp).
            const bool hizReady = cullFrustum && renderer_.depthTilesSnapshot(hizFrame_, hizTiles_);
            const float hizMove = hizReady ? length(viewPoint - hizFrame_.cameraPosition) : 0.0f;
            cells_.gather(visits_, cullFrustum, viewPoint, hasView ? &scene.frameView().view : nullptr,
                          renderer_.shadowCullVolumes(), lodScale, lodEnabled, hizReady ? &hizFrame_ : nullptr, hizMove);
            const RenderCellStats& st = cells_.stats();
            Profiler::get().count("komórki w kadrze", st.cameraCells);
            Profiler::get().count("komórki tylko cieni", st.shadowCells);
            Profiler::get().count("komórki zasłonięte", st.occludedCells);
            Profiler::get().count("komórki pominięte", st.cells - st.cameraCells - st.shadowCells);
            Profiler::get().count("obiekty za daleko (w komórkach)", st.skippedFarEntities);
        } else {
            visits_.clear();
            for (const auto& e : scene.getEntities()) visits_.push_back({e.get(), false});
        }
        Profiler::get().count("encje odwiedzone", static_cast<double>(visits_.size()));
    }
    const size_t visitCount = visits_.size();

    // ------------------------------------------------------------------
    // Krok 1 (wiele wątków): paczki renderowania - każdy wątek do własnego bufora (localBuffers_[currentSlot]).
    //
    // Materiał encji (MeshComponent::materialInstance, też poziomów LOD) jest rozwiązywany raz - przy pierwszej
    // klatce obiektu. Przypisanie shared_ptr nie jest bezpieczne dla wątków, więc wątki tylko sprawdzają, czy
    // materiał już jest; encję bez materiału odkładają do listy `pending_`, a tę obsługuje krok 2 na jednym
    // wątku. Dawniej osobna jednowątkowa pętla sprawdzała co klatkę wszystkie encje (las 08_game: 0,31 ms).
    //
    // Bezpieczeństwo wątkowe: findMesh() i getWorldMatrix() tylko czytają (TransformSystem skończył), materiały
    // tylko czytane, registerTexture() ma własną blokadę (AssetRegistry).
    // ------------------------------------------------------------------
    // Bufor na każdy wątek roboczy + jeden dla wątku wywołującego (on też przetwarza kawałki) - JobSystem::currentSlot.
    // Wektory są polem systemu: pamięć zostaje między klatkami (clear nie zwalnia pojemności).
    const size_t nSlots = jobs_.threadCount() + 1;
    auto& localBuffers = localBuffers_;
    localBuffers.resize(nSlots);
    pending_.resize(nSlots);
    {
        const size_t estPerBuf = std::max<size_t>(4, visitCount / nSlots + 4);
        for (auto& buf : localBuffers) {
            buf.clear();
            buf.reserve(estPerBuf);
        }
        for (auto& p : pending_) p.clear();
    }

    // Paczki jednej encji do bufora `out`.
    auto collectEntity = [&](const RenderVisit& visit, std::vector<RenderPacket>& out) {
        Entity* entity = visit.entity;
        if (auto* mc = entity->getComponent<MeshComponent>()) {
            // Komórka poza kadrem: obiekt bez cienia potrzebny jest tylko w BVH śledzenia promieni.
            if (mc->isActive() && (!visit.shadowOnly || mc->castShadows || collectRayTracing)) {
                const size_t prevCount = out.size();
                mc->collectRenderPackets(out, meshManager_, lodView, lodScale, lodFade);
                for (size_t pi = prevCount; pi < out.size(); ++pi) {
                    RenderPacket& packet = out[pi];
                    // Poza kadrem kamery: paczka tylko do map cieni (G-Buffer jej nie rysuje; renderer sam
                    // odrzuci ją w kaskadach, w które nie trafia). Bez cienia i bez RT RenderScene ją pominie.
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
                const size_t prevCount = out.size();
                const bool tessActive = renderer_.isTessellationEnabled() && renderer_.isTessellationSupported();
                const float tessLevel = renderer_.getTessellationLevel();
                tc->collectRenderPackets(out, meshManager_, tessActive, tessLevel);
                for (size_t pi = prevCount; pi < out.size(); ++pi) {
                    // Paczki debug mają już własny materialHandle (ramka); główna paczka terenu - materiał terenu.
                    if (out[pi].materialHandle.isValid()) out[pi].materialHandle = tc->materialHandle;
                    resolvePacketAssetHandles(out[pi]);
                    renderer_.prepareRenderPacket(out[pi]);
                }
            }
        }
    };
    // Czy encja czeka na rozwiązanie materiału (komponent, poziom LOD z własnym materiałem albo teren).
    auto needsMaterial = [](Entity* entity) {
        if (auto* mc = entity->getComponent<MeshComponent>()) {
            if (!mc->materialInstance && mc->materialHandle.isValid()) return true;
            for (const MeshLod& lod : mc->lods)
                if (lod.material.isValid() && !lod.materialInstance) return true;
        }
        if (auto* tc = entity->getComponent<TerrainComponent>())
            if (!tc->materialInstance && tc->materialHandle.isValid()) return true;
        return false;
    };

    {
    PROFILE_SCOPE("ekstrakcja.równoległa");
    jobs_.parallelFor(visitCount, [&](size_t begin, size_t end) {
        // Bufor tego wątku: indeks wątku roboczego albo ostatni (wątek wywołujący) - stały dla wątku.
        const size_t slot = jobs_.currentSlot();
        auto& myBuf = localBuffers[slot];
        for (size_t i = begin; i < end; ++i) {
            const RenderVisit& visit = visits_[i];
            if (!visit.entity->isActive()) continue;
            if (needsMaterial(visit.entity)) {
                pending_[slot].push_back(i);
                continue;
            }
            collectEntity(visit, myBuf);
        }
    }, 64);
    }

    // ------------------------------------------------------------------
    // Krok 2 (jeden wątek): encje bez materiału - rozwiązanie i paczki (zwykle tylko w pierwszej klatce obiektu).
    // ------------------------------------------------------------------
    {
        PROFILE_SCOPE("ekstrakcja.materiały");
        size_t pendingCount = 0;
        for (const auto& list : pending_) {
            for (size_t i : list) {
                const RenderVisit& visit = visits_[i];
                if (auto* mc = visit.entity->getComponent<MeshComponent>()) {
                    resolveMaterialIfNeeded(*mc);
                    for (MeshLod& lod : mc->lods)
                        if (lod.material.isValid() && !lod.materialInstance)
                            if (const Material* m = materialManager_.get(lod.material))
                                lod.materialInstance = materialSystem_.getOrCreateMaterialInstance(*m);
                }
                if (auto* tc = visit.entity->getComponent<TerrainComponent>()) resolveMaterialIfNeeded(*tc);
                collectEntity(visit, localBuffers[0]);
                ++pendingCount;
            }
        }
        if (pendingCount > 0) Profiler::get().count("encje z nowym materiałem", static_cast<double>(pendingCount));
    }

    // ------------------------------------------------------------------
    // Krok 3 (jeden wątek): Scalanie lokalnych buforów wątków - od razu na listy przebiegów RenderScene
    // (nieprzezroczyste / przezroczyste / tylko cień). Paczka jest przenoszona raz; dawniej szła najpierw do
    // jednej listy sceny, a w Engine::renderFrame drugi raz do RenderScene.
    // ------------------------------------------------------------------
    PROFILE_SCOPE("ekstrakcja.scalanie");
    size_t total = 0;
    for (const auto& buf : localBuffers) total += buf.size();
    renderScene.reserve(total);
    for (auto& buf : localBuffers) {
        for (auto& p : buf) renderScene.addPacket(std::move(p));
    }
}

// Pierwsza klatka obiektu: z uchwytu materiału (opis w MaterialManager) robimy instancję materiału (potok GPU +
// tekstury) - wspólną dla wszystkich encji z tym samym materiałem.
void RenderExtractionSystem::resolveMaterialIfNeeded(MeshComponent& meshComponent) {
    if (meshComponent.materialInstance) return;

    const Material* material = meshComponent.materialHandle.isValid()
        ? materialManager_.get(meshComponent.materialHandle)
        : nullptr;
    if (!material) return;

    meshComponent.materialInstance = materialSystem_.getOrCreateMaterialInstance(*material);
}

// To samo dla terenu (ma własny komponent i materiał).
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

// Kopiuje do paczki uchwyty tekstur materiału (rozproszona, normalna, metal/szorstkość, AO, emisja, wysokość
// paralaksy - z jej głębokością, przemieszczenie) - shader dostanie
// je jako indeksy w tablicy bindless.
void RenderExtractionSystem::resolvePacketAssetHandles(RenderPacket& packet) {
    if (!packet.material) return;

    packet.diffuseTextureHandle = packet.material->getDiffuseHandle();
    packet.normalTextureHandle = packet.material->getNormalHandle();
    packet.metallicRoughnessTextureHandle = packet.material->getMetallicRoughnessHandle();
    packet.occlusionTextureHandle = packet.material->getOcclusionHandle();
    packet.emissiveTextureHandle = packet.material->getEmissiveHandle();
    packet.heightTextureHandle = packet.material->getHeightMapHandle();
    packet.parallaxDepth = packet.material->getParallaxDepth();
    packet.displacementHeight = packet.material->getDisplacementHeight();
    packet.tessellated = packet.material->isTessellated();
}

} // namespace engine3d