#include "render/renderer_impl.h"
#include "render/descriptor_layouts.h"

#include <cstdlib>
#include <cstring>

namespace engine3d {

// HDR (High Dynamic Range): oświetlenie daje jasności większe niż 1 (słońce odbite w wodzie, ogień, jasne niebo).
// Gdyby scena szła prosto do swapchaina (8 bitów na kanał, 0..1), wszystko powyżej 1 obcinało by się do bieli,
// a mieszanie przezroczystych obiektów odbywałoby się na już obciętych wartościach. Dlatego scena rysuje do obrazu
// 16-bitowego zmiennoprzecinkowego (zakres do 65504), a dopiero na końcu krzywa tonemapowania (tonemap.hlsl)
// ściska go do 0..1. Nakładki (GUI, tekst) rysujemy po tonemapowaniu - ich kolory nie przechodzą przez krzywą.

// Obrazy HDR w rozmiarze ekranu, jeden na klatkę w locie (klatka N+1 rysuje, gdy GPU jeszcze kończy N).
// COLOR_ATTACHMENT - rysowanie sceny, SAMPLED - odczyt w tonemapowaniu, TRANSFER_SRC - kopia sceny dla oceanu.
void Renderer::RendererImpl::createHdrTargets() {
    const VkExtent2D ext = swapchain_->extent();
    for (int f = 0; f < kMaxFrames; f++) {
        hdrColorImages_[f] = VulkanImage::create2D(vulkanContext_, ext.width, ext.height, 1, kHdrColorFormat,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        hdrColorViews_[f] = hdrColorImages_[f].createView(VK_IMAGE_ASPECT_COLOR_BIT);
    }
}

// Zwalnia obrazy HDR (przed zmianą rozmiaru okna i przy zamknięciu; GPU już nic nie rysuje).
void Renderer::RendererImpl::destroyHdrTargets() {
    for (int f = 0; f < kMaxFrames; f++) {
        hdrColorImages_[f].reset();
        hdrColorViews_[f] = VK_NULL_HANDLE;
    }
}

// Potok tonemapowania: trójkąt na cały ekran, obraz HDR przez push descriptor (set 0, binding 0), tryb i ekspozycja
// w push constants. Rysuje do swapchaina bez głębokości. Tu też odczyt ENGINE_TONEMAP / ENGINE_EXPOSURE.
void Renderer::RendererImpl::createTonemapPipeline() {
    VkDevice device = vulkanContext_->device();
    tonemapSetLayout_ = createPushSamplerSetLayout(device, VK_SHADER_STAGE_FRAGMENT_BIT);
    tonemapLayout_ = vk::createPipelineLayout(device, {tonemapSetLayout_}, 16, VK_SHADER_STAGE_FRAGMENT_BIT, "tonemap");
    const vk::ShaderModule vert(device, "bin/assets/shaders/post/tonemap.vert.spv");
    const vk::ShaderModule frag(device, "bin/assets/shaders/post/tonemap.frag.spv");
    tonemapPipeline_ = vk::GraphicsPipelineBuilder()
        .shaders(vert, frag)
        .cull(VK_CULL_MODE_NONE)
        .depth(false, false)
        .colorFormat(swapchain_->imageFormat())
        .build(device, tonemapLayout_, "tonemap");

    // Zmienne środowiskowe wygrywają z ustawieniem gry (setToneMapping je wtedy pomija).
    if (const char* env = std::getenv("ENGINE_TONEMAP")) {
        if (std::strcmp(env, "aces") == 0) toneMapping_ = ToneMapping::Aces;
        else if (std::strcmp(env, "agx") == 0) toneMapping_ = ToneMapping::AgX;
        else toneMapping_ = ToneMapping::None;
    }
    if (const char* env = std::getenv("ENGINE_EXPOSURE")) exposure_ = static_cast<float>(std::atof(env));
}

// Niszczy potok, układ i układ setu tonemapowania (przy zamknięciu renderera).
void Renderer::RendererImpl::destroyTonemapPipeline() {
    VkDevice device = vulkanContext_->device();
    if (tonemapPipeline_) { vkDestroyPipeline(device, tonemapPipeline_, nullptr); tonemapPipeline_ = VK_NULL_HANDLE; }
    if (tonemapLayout_) { vkDestroyPipelineLayout(device, tonemapLayout_, nullptr); tonemapLayout_ = VK_NULL_HANDLE; }
    if (tonemapSetLayout_) { vkDestroyDescriptorSetLayout(device, tonemapSetLayout_, nullptr); tonemapSetLayout_ = VK_NULL_HANDLE; }
}

// Ustawienie gry; zmienna środowiskowa (ENGINE_TONEMAP / ENGINE_EXPOSURE) ma pierwszeństwo - do porównań zrzutów.
void Renderer::RendererImpl::setToneMapping(ToneMapping mode, float exposure) {
    if (!std::getenv("ENGINE_TONEMAP")) toneMapping_ = mode;
    if (!std::getenv("ENGINE_EXPOSURE") && exposure > 0.0f) exposure_ = exposure;
}

// Koniec sceny: obraz HDR -> odczyt w shaderze, swapchain -> cel rysowania (pierwszy zapis do niego w tej klatce,
// stąd UNDEFINED i srcStage COLOR_ATTACHMENT_OUTPUT - na tym etapie czeka semafor acquire), potem jeden trójkąt.
void Renderer::RendererImpl::recordTonemapPass(VkCommandBuffer cmd, uint32_t imageIndex) {
    const vk::ImageBarrier barriers[2] = {
        {.image = hdrColorImages_[currentFrame_].handle(),
         .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT},
        {.image = swapchain_->images()[imageIndex],
         .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .srcAccess = VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT},
    };
    vk::imageBarriers(cmd, barriers, 2);

    VkRenderingAttachmentInfo color{};
    color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color.imageView = swapchain_->imageView(imageIndex);
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;   // trójkąt i tak zapisze każdy piksel
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

    VkRenderingInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    info.renderArea = {{0, 0}, swapchain_->extent()};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &color;
    vkCmdBeginRendering(cmd, &info);

    const VkViewport viewport = swapchainViewport();
    const VkRect2D scissor = swapchainScissor();
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, tonemapPipeline_);
    const VkDescriptorImageInfo input{sceneColorSampler_.handle(), hdrColorViews_[currentFrame_],
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    vk::pushImageSamplers(cmd, tonemapLayout_, 0, &input, 1);
    struct { float exposure; uint32_t mode; float pad[2]; } push{exposure_, static_cast<uint32_t>(toneMapping_), {}};
    static_assert(sizeof(push) == 16, "układ jak TonemapPush w tonemap.hlsl");
    vkCmdPushConstants(cmd, tonemapLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
}

// --- Publiczne API (Renderer -> RendererImpl) ---

void Renderer::setToneMapping(ToneMapping mode, float exposure) { impl_->setToneMapping(mode, exposure); }
ToneMapping Renderer::toneMapping() const { return impl_->toneMapping(); }
VkFormat Renderer::overlayColorFormat() const { return impl_->overlayColorFormat(); }

} // namespace engine3d
