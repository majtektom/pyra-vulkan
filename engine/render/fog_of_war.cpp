#include "render/fog_of_war.h"

#include "render/backend/vulkan_context.h"
#include "render/vulkan_util.h"

#include <algorithm>

namespace engine3d {

void FogOfWar::create(std::shared_ptr<VulkanContext> context) {
    context_ = std::move(context);
    VkDevice device = context_->device();
    sampler_ = VulkanSampler(context_, vk::createSampler(device, context_->physicalDevice(), 1, TextureFilter::Linear,
                                                         AddressMode::ClampToEdge));
    for (Frame& frame : frames_) {
        frame.image = VulkanImage::create2D(context_, kSize, kSize, 1, VK_FORMAT_R8_UNORM,
                                            VK_IMAGE_USAGE_HOST_TRANSFER_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        frame.image.setName("mgła wojny");
        frame.view = frame.image.createView(VK_IMAGE_ASPECT_COLOR_BIT);
        vk::hostTransitionToCopyLayout(device, frame.image.handle());
        upload(frame);
    }
}

// Zwalnia obrazy i sampler (zamykanie, GPU bezczynne).
void FogOfWar::destroy() {
    for (Frame& frame : frames_) frame = Frame{};
    sampler_.reset();
}

// Obszar świata przykryty teksturą mgły i jasność miejsc odkrytych.
void FogOfWar::setArea(const FogOfWarArea& area) {
    area_ = area;
    area_.worldSize = std::max(1.0f, area.worldSize);   // shader dzieli przez bok obszaru
}

void FogOfWar::setVisibility(const std::vector<uint8_t>& visibility) {
    if (visibility.size() != data_.size()) return;
    data_ = visibility;
    ++version_;
}

void FogOfWar::uploadIfChanged(uint32_t frame) {
    if (frames_[frame].version != version_) upload(frames_[frame]);
}

// Kopia bieżących danych do obrazu jednej klatki.
void FogOfWar::upload(Frame& frame) {
    vk::hostCopyToImage(context_->device(), frame.image.handle(), data_.data(), kSize, kSize);
    frame.version = version_;
}

}  // namespace engine3d
