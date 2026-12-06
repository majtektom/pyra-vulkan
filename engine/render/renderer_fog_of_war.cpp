#include "render/renderer_impl.h"

namespace engine3d {

// Obraz widoczności dla każdej klatki w locie. Aktualizacja: kopiowanie z CPU prosto do obrazu (Vulkan 1.4
// hostImageCopy) - bez bufora pośredniego, poleceń GPU i barier; obraz stale w układzie do odczytu (hostCopyLayout).
void Renderer::RendererImpl::createFogOfWarResources() {
    VkDevice device = vulkanContext_->device();
    VkPhysicalDevice phys = vulkanContext_->physicalDevice();
    fowSampler_ = VulkanSampler(vulkanContext_, vk::createSampler(device, phys, 1, TextureFilter::Linear, AddressMode::ClampToEdge));
    for (int f = 0; f < kMaxFrames; ++f) {
        fowImage_[f] = VulkanImage::create2D(vulkanContext_, kFowSize, kFowSize, 1, VK_FORMAT_R8_UNORM,
            VK_IMAGE_USAGE_HOST_TRANSFER_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        fowView_[f] = fowImage_[f].createView(VK_IMAGE_ASPECT_COLOR_BIT);
        vk::hostTransitionToCopyLayout(device, fowImage_[f].handle());
        vk::hostCopyToImage(device, fowImage_[f].handle(), fowData_.data(), kFowSize, kFowSize);   // start: wszystko widoczne
        fowUploaded_[f] = fowVersion_;
        const std::string name = "fog_of_war_" + std::to_string(f);
        registerTextureInBindless(name, fowView_[f], fowSampler_.handle(), vk::hostCopyLayout());
        fowBindless_[f] = getTextureIndex(name);
    }
}

// Na początku klatki (po osiągnięciu jej wartości timeline - GPU nie używa już obrazu tej klatki): gdy dane widoczności się
// zmieniły, kopiujemy je z CPU do obrazu tej klatki.
void Renderer::RendererImpl::uploadFogOfWarIfChanged() {
    const int f = currentFrame_;
    if (fowUploaded_[f] == fowVersion_) return;
    vk::hostCopyToImage(vulkanContext_->device(), fowImage_[f].handle(), fowData_.data(), kFowSize, kFowSize);
    fowUploaded_[f] = fowVersion_;
}

// Mgła wojny: kwadratowy obszar świata od (originX, originZ) o boku worldSize; exploredBrightness - jasność miejsc
// odkrytych, ale teraz niewidocznych (0 - czarne, 1 - jak widoczne).
void Renderer::RendererImpl::setFogOfWar(bool enabled, float originX, float originZ, float worldSize, float exploredBrightness) {
    fowEnabled_ = enabled;
    fowOriginX_ = originX;
    fowOriginZ_ = originZ;
    fowSize_ = std::max(1.0f, worldSize);
    fowExplored_ = exploredBrightness;
}

// Niszczy obrazy mgły wojny (po jednym na klatkę w locie) i sampler.
void Renderer::RendererImpl::destroyFogOfWarResources() {
    for (int f = 0; f < kMaxFrames; ++f) {
        fowImage_[f].reset();
        fowView_[f] = VK_NULL_HANDLE;
    }
    fowSampler_.reset();
}

} // namespace engine3d
