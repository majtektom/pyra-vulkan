#include "render/renderer_impl.h"
#include "render/descriptor_layouts.h"
#include "render/pipeline_builder.h"
#include "render/vulkan_util.h"
#include "core/logger.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace engine3d {

// Bloom (poświata jasnych miejsc): scena HDR (hdrColorImages_) -> próg jasności w połowie rozdzielczości ->
// naprzemienne rozmycia poziomo/pionowo (separowalny Gauss) -> obraz dodawany w przebiegu końcowym przed krzywą.
// Bez tego słońce (10x biel) i jasne odbicia były tylko małymi, ostrymi plamkami - HDR "nie było widać".

namespace {
constexpr int kBlurIterations = 2;   // pary H+V; więcej = szersza i słabsza poświata (koszt: 2 przebiegi na parę)
}

// Obrazy bloom w połowie rozdzielczości: [0] - jasny obraz po progu (potem wynik rozmycia), [1] - bufor H/V.
void Renderer::RendererImpl::createBloomTargets() {
    const VkExtent2D ext = swapchain_->extent();
    const uint32_t w = std::max(1u, ext.width / 2);
    const uint32_t h = std::max(1u, ext.height / 2);
    for (int f = 0; f < kMaxFrames; f++) {
        for (int i = 0; i < 2; i++) {
            bloomImages_[f][i] = VulkanImage::create2D(vulkanContext_, w, h, 1, kBloomFormat,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
            bloomViews_[f][i] = bloomImages_[f][i].createView(VK_IMAGE_ASPECT_COLOR_BIT);
        }
    }
}

// Zwalnia obrazy bloom (przy zmianie rozmiaru okna i zamknięciu; GPU już nic nie czyta).
void Renderer::RendererImpl::destroyBloomTargets() {
    for (int f = 0; f < kMaxFrames; f++) {
        for (int i = 0; i < 2; i++) {
            bloomImages_[f][i].reset();
            bloomViews_[f][i] = VK_NULL_HANDLE;
        }
    }
}

// Sampler, układ deskryptorów (jeden obraz przez push descriptor), układ potoku i dwa potoki: próg i rozmycie.
// Ustawienia z ENGINE_BLOOM (0 wyłącza), ENGINE_BLOOM_INTENSITY, ENGINE_BLOOM_THRESHOLD, ENGINE_BLOOM_KNEE.
void Renderer::RendererImpl::createBloomResources() {
    if (const char* env = std::getenv("ENGINE_BLOOM")) bloomEnabled_ = std::atoi(env) != 0;
    if (const char* env = std::getenv("ENGINE_BLOOM_INTENSITY")) bloomIntensity_ = static_cast<float>(std::atof(env));
    if (const char* env = std::getenv("ENGINE_BLOOM_THRESHOLD")) bloomThreshold_ = static_cast<float>(std::atof(env));
    if (const char* env = std::getenv("ENGINE_BLOOM_KNEE")) bloomKnee_ = static_cast<float>(std::atof(env));
    bloomIntensity_ = std::max(bloomIntensity_, 0.0f);
    bloomKnee_ = std::max(bloomKnee_, 0.0f);

    VkDevice device = vulkanContext_->device();
    bloomSampler_ = VulkanSampler(vulkanContext_, vk::createClampSampler(device, VK_FILTER_LINEAR));
    bloomSetLayout_ = createPushSamplerSetLayout(device, VK_SHADER_STAGE_FRAGMENT_BIT, 1);
    bloomLayout_ = vk::createPipelineLayout(device, {bloomSetLayout_}, sizeof(BloomPush), VK_SHADER_STAGE_FRAGMENT_BIT,
                                           "bloom");
    const vk::ShaderModule vert(device, "bin/assets/shaders/post/tonemap.vert.spv");
    const vk::ShaderModule prefilter(device, "bin/assets/shaders/post/bloom_prefilter.frag.spv");
    const vk::ShaderModule blur(device, "bin/assets/shaders/post/bloom_blur.frag.spv");
    bloomPrefilterPipeline_ = vk::GraphicsPipelineBuilder()
        .shader(VK_SHADER_STAGE_VERTEX_BIT, vert, "vertexMain")
        .shader(VK_SHADER_STAGE_FRAGMENT_BIT, prefilter, "prefilterMain")
        .cull(VK_CULL_MODE_NONE)
        .depth(false, false)
        .colorFormat(kBloomFormat)
        .build(device, bloomLayout_, "bloom_prefilter");
    bloomBlurPipeline_ = vk::GraphicsPipelineBuilder()
        .shader(VK_SHADER_STAGE_VERTEX_BIT, vert, "vertexMain")
        .shader(VK_SHADER_STAGE_FRAGMENT_BIT, blur, "blurMain")
        .cull(VK_CULL_MODE_NONE)
        .depth(false, false)
        .colorFormat(kBloomFormat)
        .build(device, bloomLayout_, "bloom_blur");
}

void Renderer::RendererImpl::destroyBloomResources() {
    VkDevice device = vulkanContext_->device();
    if (bloomPrefilterPipeline_) { vkDestroyPipeline(device, bloomPrefilterPipeline_, nullptr); bloomPrefilterPipeline_ = VK_NULL_HANDLE; }
    if (bloomBlurPipeline_) { vkDestroyPipeline(device, bloomBlurPipeline_, nullptr); bloomBlurPipeline_ = VK_NULL_HANDLE; }
    if (bloomLayout_) { vkDestroyPipelineLayout(device, bloomLayout_, nullptr); bloomLayout_ = VK_NULL_HANDLE; }
    if (bloomSetLayout_) { vkDestroyDescriptorSetLayout(device, bloomSetLayout_, nullptr); bloomSetLayout_ = VK_NULL_HANDLE; }
    bloomSampler_.reset();
    destroyBloomTargets();
}

// Przebieg bloom nagrywany po scenie (przezroczyste), przed nakładkami GUI. Zostawia hdrColor w układzie
// SHADER_READ_ONLY (czyta go potem tonemapowanie) i bloomImages_[f][0] z gotową poświatą.
void Renderer::RendererImpl::recordBloomPass(VkCommandBuffer cmd) {
    if (!swapchain_) return;
    const uint32_t frame = currentFrame_;
    const VkExtent2D ext = swapchain_->extent();
    const uint32_t bw = std::max(1u, ext.width / 2);
    const uint32_t bh = std::max(1u, ext.height / 2);

    // Scena po rysowaniu (COLOR_ATTACHMENT) -> źródło próbkowania dla progu bloom i dla tonemapowania.
    vk::imageBarrier(cmd, {.image = hdrColorImages_[frame].handle(),
                           .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                           .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                           .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    if (!bloomEnabled_ || !bloomImages_[frame][0]) {
        // Tonemapowanie ma bloom w deskryptorze, więc obraz musi mieć poprawny układ - treść nie jest czytana
        // (intensywność 0), ale walidacja Vulkan nie może zobaczyć UNDEFINED w deskryptorze.
        if (bloomImages_[frame][0]) {
            vk::imageBarrier(cmd, {.image = bloomImages_[frame][0].handle(),
                                   .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                                   .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   .srcStage = VK_PIPELINE_STAGE_2_NONE, .srcAccess = VK_ACCESS_2_NONE,
                                   .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                   .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
        }
        return;
    }

    // Jeden przebieg pełnoekranowy do obrazu bloom: wiąże obraz wejściowy i push constants, rysuje trójkąt.
    auto drawPass = [&](VkPipeline pipeline, VkImageView dstView, VkImageView srcView, const BloomPush& pc) {
        VkRenderingAttachmentInfo color{};
        color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        color.imageView = dstView;
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;   // trójkąt zapisuje każdy piksel
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo info{};
        info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        info.renderArea = {{0, 0}, {bw, bh}};
        info.layerCount = 1;
        info.colorAttachmentCount = 1;
        info.pColorAttachments = &color;
        vkCmdBeginRendering(cmd, &info);
        const VkViewport viewport{0.0f, 0.0f, static_cast<float>(bw), static_cast<float>(bh), 0.0f, 1.0f};
        const VkRect2D scissor{{0, 0}, {bw, bh}};
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        const VkDescriptorImageInfo input{bloomSampler_.handle(), srcView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        vk::pushImageSamplers(cmd, bloomLayout_, 0, &input, 1);
        vkCmdPushConstants(cmd, bloomLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
    };

    const float invW = 1.0f / static_cast<float>(bw);
    const float invH = 1.0f / static_cast<float>(bh);
    BloomPush pc{};
    pc.invSizeX = invW;
    pc.invSizeY = invH;
    pc.threshold = bloomThreshold_;
    pc.knee = bloomKnee_;
    pc.exposure = exposure_;

    // Próg jasności: scena (pełna rozdzielczość) -> bloomImages_[f][0] (połowa).
    {
        const vk::ImageBarrier barriers[1] = {
            {.image = bloomImages_[frame][0].handle(),
             .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
             .srcStage = VK_PIPELINE_STAGE_2_NONE, .srcAccess = VK_ACCESS_2_NONE,
             .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
             .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT},
        };
        vk::imageBarriers(cmd, barriers, 1);
        BloomPush thresholdPush = pc;
        thresholdPush.dirX = thresholdPush.dirY = 0.0f;
        drawPass(bloomPrefilterPipeline_, bloomViews_[frame][0], hdrColorViews_[frame], thresholdPush);
    }

    // Naprzemienne rozmycia: H (0->1), V (1->0), powtórzone kBlurIterations razy. Każdy zapis poprzedza
    // bariera COLOR_ATTACHMENT, a odczyt czyta obraz w SHADER_READ_ONLY po poprzednim przebiegu.
    for (int i = 0; i < kBlurIterations; i++) {
        // H: czytaj 0, pisz 1.
        const vk::ImageBarrier toH[2] = {
            {.image = bloomImages_[frame][0].handle(),
             .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
             .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
             .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
             .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT},
            {.image = bloomImages_[frame][1].handle(),
             .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
             .srcStage = VK_PIPELINE_STAGE_2_NONE, .srcAccess = VK_ACCESS_2_NONE,
             .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
             .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT},
        };
        vk::imageBarriers(cmd, toH, 2);
        BloomPush h = pc;
        h.dirX = 1.0f;
        h.dirY = 0.0f;
        drawPass(bloomBlurPipeline_, bloomViews_[frame][1], bloomViews_[frame][0], h);

        // V: czytaj 1, pisz 0.
        const vk::ImageBarrier toV[2] = {
            {.image = bloomImages_[frame][1].handle(),
             .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
             .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
             .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
             .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT},
            {.image = bloomImages_[frame][0].handle(),
             .oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
             .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .srcAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
             .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
             .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT},
        };
        vk::imageBarriers(cmd, toV, 2);
        BloomPush v = pc;
        v.dirX = 0.0f;
        v.dirY = 1.0f;
        drawPass(bloomBlurPipeline_, bloomViews_[frame][0], bloomViews_[frame][1], v);
    }

    // Gotowa poświata dla tonemapowania.
    vk::imageBarrier(cmd, {.image = bloomImages_[frame][0].handle(),
                           .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                           .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                           .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
}

} // namespace engine3d
