// renderer_effects.cpp - połączenie renderera z podsystemami, które mają własne klasy:
//   Bloom (bloom.h), AmbientOcclusion (ambient_occlusion.h), OcclusionCuller (occlusion_culler.h), FogOfWar (fog_of_war.h).
//
// Te klasy nie znają renderera. Tutaj podajemy im obrazy klatki, a ich wyniki wpisujemy do tablicy bindless i UBO.
// Na końcu pliku: metody publicznego Renderera, które przekazują do nich ustawienia gry.
#include "render/renderer_impl.h"

#include "render/ambient_occlusion.h"
#include "render/bloom.h"
#include "render/final_pass.h"
#include "render/fog_of_war.h"
#include "render/occlusion_culler.h"

namespace engine3d {

// Scena przechodzi z rysowania do odczytu (czyta ją próg bloomu i przebieg końcowy), potem poświata.
void Renderer::RendererImpl::recordBloomPass(VkCommandBuffer cmd) {
    vk::imageBarrier(cmd, {.image = hdrColorImages_[currentFrame_].handle(),
                           .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                           .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                           .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    bloom_->record(cmd, currentFrame_, hdrColorViews_[currentFrame_], finalPass_->exposure());
}

// GTAO z G-Buffera tej klatki; wynik do tablicy bindless pod nazwą "gtao" (set klatki jest wolny - timeline potwierdził
// koniec jego poprzedniego użycia).
void Renderer::RendererImpl::recordAmbientOcclusion(VkCommandBuffer cmd, const RenderView& view) {
    if (!ambientOcclusion_->active()) return;
    ambientOcclusion_->record({.cmd = cmd, .frame = currentFrame_, .depthView = gbufferViews_[3][currentFrame_],
                               .normalView = gbufferViews_[1][currentFrame_], .view = &view});
    writeBindlessImage(currentFrame_, ensureBindlessIndex("gtao"), ambientOcclusion_->view(currentFrame_),
                       ambientOcclusion_->sampler(), VK_IMAGE_LAYOUT_GENERAL);
}

// UBO klatki: czy deferred czyta GTAO, numer obrazu i rozmiar jego piksela. Bez oświetlenia AO widać tylko w podglądzie.
void Renderer::RendererImpl::fillAmbientOcclusionUbo(GlobalUBO& ubo) {
    const bool active = ambientOcclusion_->active();
    const VkExtent2D size = ambientOcclusion_->size();
    ubo.aoEnabled = active && (lightingEnabled_ || debugView_ == RenderDebugView::AmbientOcclusion) ? 1u : 0u;
    ubo.aoTextureIndex = active ? ensureBindlessIndex("gtao") : 0u;
    ubo.aoTexelX = size.width ? 1.0f / static_cast<float>(size.width) : 0.0f;
    ubo.aoTexelY = size.height ? 1.0f / static_cast<float>(size.height) : 0.0f;
}

static_assert(FogOfWar::kSize == Renderer::kFogOfWarSize, "gra podaje dane w rozmiarze z publicznego interfejsu");

// Mgła wojny: obraz każdej klatki w locie pod własną nazwą w tablicy bindless.
void Renderer::RendererImpl::createFogOfWar() {
    fogOfWar_->create(vulkanContext_);
    for (uint32_t f = 0; f < kMaxFrames; ++f) {
        const std::string name = "fog_of_war_" + std::to_string(f);
        registerTextureInBindless(name, fogOfWar_->view(f), fogOfWar_->sampler(), vk::hostCopyLayout());
        fogOfWarSlots_[f] = getTextureIndex(name);
    }
}

// UBO klatki: obszar mgły wojny i numer obrazu widoczności tej klatki.
void Renderer::RendererImpl::fillFogOfWarUbo(GlobalUBO& ubo) const {
    const FogOfWarArea& area = fogOfWar_->area();
    ubo.fowEnabled = area.enabled ? 1u : 0u;
    ubo.fowOriginX = area.originX;
    ubo.fowOriginZ = area.originZ;
    ubo.fowSize = area.worldSize;
    ubo.fowExplored = area.exploredBrightness;
    ubo.fowTextureIndex = fogOfWarSlots_[currentFrame_];
}

// --- Renderer (interfejs publiczny) ---

void Renderer::setBloomEnabled(bool enabled) { impl_->bloom().setEnabled(enabled); }
bool Renderer::bloomEnabled() const { return impl_->bloom().enabled(); }
void Renderer::setAmbientOcclusion(bool enabled, float radius, float strength) {
    impl_->ambientOcclusion().setSettings(enabled, radius, strength);
}
bool Renderer::ambientOcclusionEnabled() const { return impl_->ambientOcclusion().active(); }
bool Renderer::depthTilesSnapshot(HiZFrame& frame, std::vector<float>& tiles) const {
    return impl_->occlusion().snapshot(frame, tiles);
}
void Renderer::setFogOfWar(bool enabled, float originX, float originZ, float worldSize, float exploredBrightness) {
    impl_->fogOfWar().setArea({enabled, originX, originZ, worldSize, exploredBrightness});
}
void Renderer::updateFogOfWar(const std::vector<uint8_t>& visibility) { impl_->fogOfWar().setVisibility(visibility); }

}  // namespace engine3d
