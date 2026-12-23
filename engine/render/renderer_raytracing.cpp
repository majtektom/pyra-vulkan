// renderer_raytracing.cpp - połączenie renderera z podsystemem śledzenia promieni (RayTracer, ray_tracer.h).
//
// RayTracer robi całą pracę RT (BVH, promienie, odszumianie), a renderer tylko:
//   - podaje mu dane klatki (RtFrameInputs: set klatki, widoki G-Buffera, rozmiar ekranu, profiler GPU),
//   - wpisuje jego wyniki do tablicy bindless (numery z createRayTracing), a ich numery do UBO (fillRayTracingUbo),
//     skąd czyta je deferred (shared/raytracing/rt_lighting.slang),
//   - przekazuje przełączniki z fasady Renderer (panel F6, gry).
#include "render/renderer_impl.h"

#include "render/ray_tracer.h"

namespace engine3d {

// Potoki RT i numery jego wyników w tablicy bindless - jedyne miejsce z nazwami tych wpisów. Numery dostają tylko
// karty z RT (bez niego tablica nie traci miejsc).
void Renderer::RendererImpl::createRayTracing() {
    rayTracer_->create(vulkanContext_, descriptorSetLayout_);
    if (!rayTracer_->available()) return;
    rtSlots_.shadows = ensureBindlessIndex("rt_shadows");
    rtSlots_.shadowWindow = ensureBindlessIndex("rt_shadow_window");
    rtSlots_.lighting = ensureBindlessIndex("rt_lighting");
    rtSlots_.reflections = ensureBindlessIndex("rt_reflections");
}

// Zwolnienie wszystkiego, co należy do RT (zamykanie, GPU bezczynne).
void Renderer::RendererImpl::destroyRayTracing() { rayTracer_->destroy(); }

// Cienie RT działają też bez oświetlenia (tryb "sama tekstura + cień" - lightingEnabled == 0 w shadeSurface).
bool Renderer::RendererImpl::rtShadowsActive() const { return rayTracer_->shadowsEnabled() && rayTracer_->available(); }

// Oświetlenie RT zastępuje światło otoczenia, więc bez oświetlenia sceny nie ma czego zastępować.
bool Renderer::RendererImpl::rtLightingActive() const {
    return rayTracer_->lightingEnabled() && rayTracer_->available() && lightingEnabled_;
}

// Odbicia RT zastępują mapę nieba w odbiciach otoczenia - też tylko z oświetleniem.
bool Renderer::RendererImpl::rtReflectionsActive() const {
    return rayTracer_->reflectionsEnabled() && rayTracer_->available() && lightingEnabled_;
}

// Półcień miękkich cieni RT czyta deferred tylko przy włączonych miękkich cieniach RT.
bool Renderer::RendererImpl::rtSoftShadowsActive() const { return rtShadowsActive() && rayTracer_->softShadows(); }

// UBO klatki: które wyniki RT czyta deferred (rtFlags), pod jakimi numerami bindless i rozmiar teksela obrazów
// połowy rozdzielczości (oświetlenie, odbicia).
void Renderer::RendererImpl::fillRayTracingUbo(GlobalUBO& ubo) const {
    ubo.rtFlags = (rtLightingActive() ? 1u : 0u) | (rtShadowsActive() ? 2u : 0u) | (rtReflectionsActive() ? 4u : 0u) |
                  (rtSoftShadowsActive() ? 8u : 0u);
    ubo.rtReflectionTextureIndex = rtReflectionsActive() ? rtSlots_.reflections : 0u;
    ubo.rtShadowTextureIndex = rtShadowsActive() ? rtSlots_.shadows : 0u;
    ubo.rtShadowWindowTextureIndex = rtSoftShadowsActive() ? rtSlots_.shadowWindow : 0u;
    ubo.rtLightingTextureIndex = rtLightingActive() ? rtSlots_.lighting : 0u;
    const uint32_t rtWidth = rayTracer_->halfWidth(), rtHeight = rayTracer_->halfHeight();
    ubo.rtLightingTexelX = rtWidth ? 1.0f / static_cast<float>(rtWidth) : 0.0f;
    ubo.rtLightingTexelY = rtHeight ? 1.0f / static_cast<float>(rtHeight) : 0.0f;
}

// BVH sceny tej klatki - tylko gdy któryś przebieg RT biegnie (inaczej RayTracer jedynie sprząta wycofane struktury).
void Renderer::RendererImpl::recordRayTracingScene(VkCommandBuffer cmd, const RenderScene& scene) {
    const auto alphaTest = [this](const RenderPacket& p) { return alphaTested(p); };
    rayTracer_->buildScene(cmd, currentFrame_, scene, rtAnyActive(), alphaTest);
}

// Przebiegi RT po G-Bufferze, każdy we własnej sekcji profilu GPU; gotowy wynik trafia do bindless tej klatki.
// Na końcu widok-rzut klatki do reprojekcji historii oświetlenia i odbić w następnej.
void Renderer::RendererImpl::recordRayTracedPasses(VkCommandBuffer cmd, const RenderView& view) {
    if (!rtAnyActive()) return;
    const uint32_t f = currentFrame_;
    RtFrameInputs in;
    in.cmd = cmd;
    in.frame = f;
    in.screen = swapchain_->extent();
    in.frameSet = descriptorSets_[f];
    in.gbufferNormal = gbufferViews_[1][f];
    in.gbufferDepth = gbufferViews_[3][f];
    in.clusterFar = frameUbo_.clusterFar;
    in.profiler = gpuProfiler_.get();
    auto publish = [&](uint32_t slot, VkImageView view, VkSampler sampler) {
        writeBindlessImage(f, slot, view, sampler, VK_IMAGE_LAYOUT_GENERAL);
    };

    if (rtShadowsActive()) {
        auto timing = gpuProfiler_->scope(cmd, f, "RT: cienie");
        if (rayTracer_->recordShadows(in)) {
            publish(rtSlots_.shadows, rayTracer_->shadowMaskView(), rayTracer_->pointSampler());
            if (rayTracer_->softShadows())
                publish(rtSlots_.shadowWindow, rayTracer_->penumbraView(), rayTracer_->pointSampler());
        }
    }
    if (rtLightingActive()) {
        auto timing = gpuProfiler_->scope(cmd, f, "RT: oświetlenie");
        if (rayTracer_->recordLighting(in)) publish(rtSlots_.lighting, rayTracer_->lightingView(), rayTracer_->linearSampler());
    }
    if (rtReflectionsActive()) {
        auto timing = gpuProfiler_->scope(cmd, f, "RT: odbicia");
        if (rayTracer_->recordReflections(in))
            publish(rtSlots_.reflections, rayTracer_->reflectionsView(), rayTracer_->linearSampler());
    }
    rayTracer_->endFrame(multiply(view.projection, view.view));
}

// --- Renderer (interfejs publiczny) ---
// Czy karta i sterownik mają śledzenie promieni (potoki RT gotowe) - bez tego przełączniki nic nie zmieniają.
bool Renderer::rayTracingSupported() const { return impl_->rayTracer().available(); }
// Oświetlenie RT zamiast nieba x GTAO (panel F6).
void Renderer::setRayTracedLighting(bool enabled) { impl_->rayTracer().setLighting(enabled); }
bool Renderer::rayTracedLighting() const { return impl_->rayTracer().lightingEnabled(); }
// Odbicia RT zamiast mapy nieba (panel F6).
void Renderer::setRayTracedReflections(bool enabled) { impl_->rayTracer().setReflections(enabled); }
bool Renderer::rayTracedReflections() const { return impl_->rayTracer().reflectionsEnabled(); }
bool Renderer::rayTracedReflectionsActive() const { return impl_->rtReflectionsActive(); }
// Scena RT w potoku dodatku (odbicia w wodzie - OceanRenderer).
VkDescriptorSetLayout Renderer::rayTracingSceneSetLayout() const { return impl_->rayTracer().sceneSetLayout(); }
bool Renderer::bindRayTracingScene(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex) const {
    return impl_->rayTracer().bindScene(cmd, layout, frameIndex);
}
// Któryś przebieg RT włączony (i karta go ma) - ekstrakcja zbiera geometrię do BVH.
bool Renderer::rayTracingSceneNeeded() const { return impl_->rtAnyActive(); }
// Cienie RT zamiast map cieni (panel F6).
void Renderer::setRayTracedShadows(bool enabled) { impl_->rayTracer().setShadows(enabled); }
bool Renderer::rayTracedShadows() const { return impl_->rayTracer().shadowsEnabled(); }
// Miękkie cienie RT (półcień z rozmiaru źródła światła) albo ostre - panel F6.
void Renderer::setRayTracedSoftShadows(bool enabled) { impl_->rayTracer().setSoftShadows(enabled); }
bool Renderer::rayTracedSoftShadows() const { return impl_->rayTracer().softShadows(); }
// Bufor siatki wycofany przez MeshManager - usuwa zbudowane z niego BVH.
void Renderer::forgetRayTracingBuffer(VkBuffer buffer) { impl_->rayTracer().forgetBuffer(buffer); }

}  // namespace engine3d
