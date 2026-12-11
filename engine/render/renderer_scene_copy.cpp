#include "render/renderer_impl.h"

namespace engine3d {

// Kopia koloru i głębokości sceny do tekstur (ocean czyta je do odbić/załamań), przejście głębokości w tryb odczytu.
void Renderer::RendererImpl::copySceneColor(VkCommandBuffer cmd, uint32_t imageIndex) {
    if (!sceneColorNeeded_) {
        // Nikt nie czyta kopii koloru (brak oceanu) - bez kopii. Część 2 wczytuje obraz (loadOp = LOAD),
        // więc zapisy części 1 muszą być dla niej widoczne.
        vk::imageBarrier(cmd, {.image = hdrColorImages_[currentFrame_].handle(),
                               .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                               .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                               .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                               .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                               .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT});
    } else {
        copySceneColorImage(cmd);
    }
    transitionDepthForSampling(cmd, imageIndex);
}

// Kopia jest potrzebna dodatkom z needsSceneColor() (ocean) i materiałom szkła - one widzą przez siebie scenę
// (załamaną i rozmytą), więc czytają jej kolor sprzed rysowania przezroczystych.
void Renderer::RendererImpl::updateSceneColorNeeded(const RenderScene& scene) {
    bool needed = false;
    for (const auto& f : features_) needed |= f->isActive() && f->needsSceneColor();
    if (!needed) {
        for (const RenderPacket& p : scene.getTransparentPackets()) {
            if (p.shaderParams.transmissive) {
                needed = true;
                break;
            }
        }
    }
    sceneColorNeeded_ = needed;
}

// Kopia obrazu HDR sceny do tekstury koloru sceny (ocean: odbicia i załamanie).
void Renderer::RendererImpl::copySceneColorImage(VkCommandBuffer cmd) {
    // Przed kopią: obraz HDR sceny (po rysowaniu) -> źródło kopii, kopia koloru sceny (czytana w poprzedniej klatce przez
    // ocean) -> cel kopii.
    const vk::ImageBarrier beforeCopy[2] = {
        {.image = hdrColorImages_[currentFrame_].handle(),
         .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT},
        {.image = sceneColorImages_[currentFrame_].handle(),
         .oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT},
    };
    vk::imageBarriers(cmd, beforeCopy, 2);

    // Kopia: obraz HDR -> kopia koloru sceny (ten sam format, więc zwykłe vkCmdCopyImage)
    VkImageCopy copyRegion{};
    copyRegion.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copyRegion.srcSubresource.layerCount = 1;
    copyRegion.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copyRegion.dstSubresource.layerCount = 1;
    copyRegion.extent = {swapchain_->extent().width, swapchain_->extent().height, 1};
    vkCmdCopyImage(cmd,
        hdrColorImages_[currentFrame_].handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        sceneColorImages_[currentFrame_].handle(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1, &copyRegion);

    // Po kopii: kopia koloru -> odczyt w shaderze (ocean), obraz HDR -> znowu cel rysowania (część 2 wczytuje go
    // przez loadOp = LOAD i blenduje, więc potrzebny jest też odczyt).
    const vk::ImageBarrier afterCopy[2] = {
        {.image = sceneColorImages_[currentFrame_].handle(),
         .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_COPY_BIT, .srcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT},
        {.image = hdrColorImages_[currentFrame_].handle(),
         .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_COPY_BIT, .srcAccess = VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
         .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT},
    };
    vk::imageBarriers(cmd, afterCopy, 2);

    // Zaległe zapisy deskryptorów bindless dla tej klatki
    registerSceneColorForFrame(currentFrame_);
}

// Głębokość: ATTACHMENT -> READ_ONLY (część 2 próbkuje ją w shaderach i dalej testuje głębokość).
void Renderer::RendererImpl::transitionDepthForSampling(VkCommandBuffer cmd, uint32_t imageIndex) {
    // Głębia jest w części 2 próbkowana przez shadery (ocean) ORAZ używana do testu głębokości (loadOp = LOAD).
    vk::imageBarrier(cmd, {.image = swapchain_->depthImage(imageIndex),
                           .oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                           .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                                       VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT |
                                       VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,   // kafle głębokości (renderer_occlusion.cpp)
                           .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
                           .aspect = VK_IMAGE_ASPECT_DEPTH_BIT});

    registerSceneDepthForFrame(currentFrame_, imageIndex);
    registerGBufferWorldPosForFrame(currentFrame_);
}

// Kopia koloru sceny (po deferred, przed przezroczystymi) - woda i szkło czytają ją do załamania światła.
void Renderer::RendererImpl::createSceneColorResources() {
    VkDevice device = vulkanContext_->device();
    VkPhysicalDevice pd = vulkanContext_->physicalDevice();
    VkExtent2D ext = swapchain_->extent();
    const VkFormat colorFmt = kHdrColorFormat;   // kopia obrazu HDR sceny - ocean dostaje jasność sprzed tonemapowania

    sceneColorSampler_ = VulkanSampler(vulkanContext_, vk::createSampler(device, pd, 1, TextureFilter::Linear, AddressMode::ClampToEdge));

    for (int f = 0; f < kMaxFrames; f++) {
        sceneColorImages_[f] = VulkanImage::create2D(vulkanContext_, ext.width, ext.height, 1, colorFmt,
            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        sceneColorViews_[f] = sceneColorImages_[f].createView(VK_IMAGE_ASPECT_COLOR_BIT);

        vk::transitionImageLayout(device, vulkanContext_->commandPool(), vulkanContext_->graphicsQueue(),
                                  sceneColorImages_[f].handle(), colorFmt,
                                  VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1);
    }
}

// Podpina kopię koloru tej klatki w bindless pod nazwą "ocean_scene_color".
void Renderer::RendererImpl::registerSceneColorForFrame(uint32_t frameIndex) {
    writeBindlessImage(frameIndex, ensureBindlessIndex("ocean_scene_color"), sceneColorViews_[frameIndex],
                       sceneColorSampler_.handle(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

// Niszczy kopie koloru sceny (zależą od rozdzielczości).
void Renderer::RendererImpl::destroySceneColorResources() {
    for (int f = 0; f < kMaxFrames; f++) {
        sceneColorImages_[f].reset();
        sceneColorViews_[f] = VK_NULL_HANDLE;
    }
    sceneColorSampler_.reset();
}

// Głębokość sceny w bindless ("ocean_scene_depth") - woda liczy z niej grubość warstwy (kolor głębiny, piana przy brzegu).
void Renderer::RendererImpl::registerSceneDepthForFrame(uint32_t frameIndex, uint32_t imageIndex) {
    writeBindlessImage(frameIndex, ensureBindlessIndex("ocean_scene_depth"), swapchain_->depthImageView(imageIndex),
                       sceneColorSampler_.handle(), VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
}

// Pozycja świata z G-Buffera w bindless ("gbuffer_world_pos") - dla efektów, które potrzebują położenia piksela.
void Renderer::RendererImpl::registerGBufferWorldPosForFrame(uint32_t frameIndex) {
    writeBindlessImage(frameIndex, ensureBindlessIndex("gbuffer_world_pos"), gbufferViews_[3][frameIndex],
                       gbufferSampler_.handle(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

} // namespace engine3d
