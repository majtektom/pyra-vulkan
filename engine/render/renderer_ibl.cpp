// renderer_ibl.cpp - połączenie renderera z odbiciami i światłem otoczenia z nieba (ImageBasedLighting,
// image_based_lighting.h - tam opis kroków i cała praca na GPU).
//
// Renderer tylko:
//   - tworzy IBL i wpisuje jego wyniki do deskryptorów klatki: mapę otoczenia do bindingu 4 setu 0 (TextureCube -
//     deferred, forward i woda widzą ją bez zmian w swoich potokach), harmoniki do tablicy bindless (iblShSlot_),
//   - co klatkę podaje mu niebo i światło sceny (IblCaptureInputs),
//   - przekazuje przełączniki z fasady Renderer (panel F6, gry) i wpisuje stan do UBO (fillIblUbo).
#include "render/renderer_impl.h"

#include "render/image_based_lighting.h"

namespace engine3d {

// IBL i jego wyniki w setach wszystkich klatek - shadery mogą je czytać od pierwszej klatki (dopóki niebo ich nie
// wypełni, iblEnabled w UBO = 0 i shader używa przybliżenia).
void Renderer::RendererImpl::createIblResources() {
    ibl_->create(vulkanContext_, colorFormat(), swapchain_->depthFormat());
    VkDevice device = vulkanContext_->device();
    const VkDescriptorImageInfo envInfo{ibl_->sampler(), ibl_->environmentView(), VK_IMAGE_LAYOUT_GENERAL};
    for (VkDescriptorSet set : descriptorSets_) {
        const VkWriteDescriptorSet w = vk::imageWrite(4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &envInfo, set);
        vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
    }
    // Harmoniki do tablicy bindless wszystkich klatek (shader czyta je Load - sampler nie ma znaczenia).
    iblShSlot_ = ensureBindlessIndex("ibl_ambient_sh");
    for (uint32_t f = 0; f < static_cast<uint32_t>(descriptorSets_.size()); ++f) {
        writeBindlessImage(f, iblShSlot_, ibl_->ambientShView(), ibl_->sampler(), VK_IMAGE_LAYOUT_GENERAL);
    }
}

// Zwolnienie IBL (renderer już poczekał na GPU w cleanup).
void Renderer::RendererImpl::destroyIblResources() { ibl_->destroy(); }

// Dane klatki dla przechwycenia nieba: pierwsze aktywne niebo, które umie się narysować do sześcianu, oraz światło
// ziemi pod horyzontem - słońce (pierwsze światło kierunkowe, z wysokością nad horyzontem) i otoczenie sceny.
void Renderer::RendererImpl::recordEnvironmentCapture(VkCommandBuffer cmd, const RenderView& view) {
    if (!ibl_->enabled()) return;
    IblCaptureInputs in;
    in.cmd = cmd;
    in.frame = currentFrame_;
    in.cameraPosition = view.cameraPosition;
    for (auto& feature : features_) {
        if (feature->isActive() && feature->drawsEnvironment()) {
            in.sky = feature.get();
            break;
        }
    }
    for (uint32_t i = 0; i < std::min(storedLightCount_, static_cast<uint32_t>(kMaxLights)); ++i) {
        const LightData& light = storedLights_[i];
        if (static_cast<int>(light.direction[3]) != 1) continue;
        const float up = std::max(light.direction[1], 0.0f);   // jak w shaderze: kierunek DO słońca
        const float scale = light.color[3] * up;
        in.sunRadiance = {light.color[0] * scale, light.color[1] * scale, light.color[2] * scale};
        break;
    }
    in.skyAmbient = {ambientColor_[0] * ambientStrength_, ambientColor_[1] * ambientStrength_,
                     ambientColor_[2] * ambientStrength_};
    in.groundColor = {ambientGroundColor_[0], ambientGroundColor_[1], ambientGroundColor_[2]};
    ibl_->capture(in);
}

// UBO klatki: czy odbicia czytają mapę otoczenia, jej ostatni poziom mip i jasność, numer harmonik w bindless.
void Renderer::RendererImpl::fillIblUbo(GlobalUBO& ubo) const {
    ubo.iblEnabled = ibl_->active() ? 1u : 0u;
    ubo.iblMaxLod = ibl_->maxLod();
    ubo.iblIntensity = ibl_->intensity();
    ubo.ambientShIndex = ibl_->ambientShActive() ? iblShSlot_ : 0xFFFFFFFFu;
}

// --- Renderer (interfejs publiczny) ---

// Włączenie odbić z mapy otoczenia, ich jasność i co ile klatek odświeżać mapę (pora dnia, chmury).
void Renderer::setImageBasedLighting(bool enabled, float intensity, int updateInterval) {
    impl_->ibl().setSettings(enabled, intensity, updateInterval);
}
// Czy w tej klatce oświetlenie używa mapy otoczenia (włączone i niebo choć raz ją wypełniło).
bool Renderer::imageBasedLightingActive() const { return impl_->ibl().active(); }
// Ustawienie gry (bez sprawdzania, czy mapa jest już wypełniona).
bool Renderer::imageBasedLightingEnabled() const { return impl_->ibl().enabled(); }
// Światło otoczenia z harmonik nieba (panel F6) - ENGINE_AMBIENT_SH wygrywa.
void Renderer::setSkyAmbient(bool enabled) { impl_->ibl().setAmbientSh(enabled); }
bool Renderer::skyAmbient() const { return impl_->ibl().ambientShEnabled(); }

}  // namespace engine3d
