#include "render/bloom.h"

#include "core/env.h"
#include "render/backend/vulkan_context.h"
#include "render/descriptor_layouts.h"
#include "render/pipeline_builder.h"
#include "render/shader_path.h"
#include "render/vulkan_util.h"

#include <algorithm>

namespace engine3d {

namespace {

constexpr int kBlurIterations = 2;   // pary H+V; więcej = szersza i słabsza poświata (koszt: 2 przebiegi na parę)
constexpr VkFormat kFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

// Obraz po zapisie jako cel koloru -> gotowy do próbkowania w shaderze pikseli.
vk::ImageBarrier writtenToSampled(const VulkanImage& image) {
    return {.image = image.handle(),
            .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
}

// Obraz -> cel koloru. Dawna treść jest zbędna (UNDEFINED), ale zapis czeka, aż skończą się wcześniejsze odczyty.
vk::ImageBarrier toTarget(const VulkanImage& image) {
    return {.image = image.handle(),
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .srcAccess = VK_ACCESS_2_NONE,
            .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
}

}  // namespace

// Push constants - ten sam układ co blok w post/bloom.slang.
struct Bloom::Push {
    float invSizeX = 0.0f;   // 1 / szerokość obrazu bloom
    float invSizeY = 0.0f;   // 1 / wysokość obrazu bloom
    float dirX = 0.0f;       // kierunek rozmycia (1,0 / 0,1); próg: 0,0
    float dirY = 0.0f;
    float threshold = 0.0f;
    float knee = 0.0f;
    float exposure = 1.0f;
    float pad = 0.0f;
};

// Wybór gry; zmienna środowiskowa z wiersza poleceń wygrywa (porównania zrzutów i czasów).
void Bloom::setEnabled(bool enabled) {
    enabled_ = env::flag("ENGINE_BLOOM").value_or(enabled);
}

// Sampler, układ deskryptorów (jeden obraz przez push descriptor), układ potoku i dwa potoki: próg i rozmycie.
void Bloom::create(std::shared_ptr<VulkanContext> context) {
    static_assert(sizeof(Push) == 32, "Bloom::Push musi odpowiadać blokowi w bloom.slang");
    context_ = std::move(context);
    enabled_ = env::flag("ENGINE_BLOOM").value_or(enabled_);
    threshold_ = env::number("ENGINE_BLOOM_THRESHOLD").value_or(threshold_);
    intensity_ = std::max(env::number("ENGINE_BLOOM_INTENSITY").value_or(intensity_), 0.0f);
    knee_ = std::max(env::number("ENGINE_BLOOM_KNEE").value_or(knee_), 0.0f);

    VkDevice device = context_->device();
    sampler_ = VulkanSampler(context_, vk::createClampSampler(device, VK_FILTER_LINEAR));
    setLayout_ = createPushSamplerSetLayout(device, VK_SHADER_STAGE_FRAGMENT_BIT, 1);
    layout_ = vk::createPipelineLayout(device, {setLayout_}, sizeof(Push), VK_SHADER_STAGE_FRAGMENT_BIT, "bloom");
    const vk::ShaderModule vert(device, shaderPath("post/tonemap.vert.spv"));
    // Oba potoki różnią się tylko shaderem pikseli: trójkąt na cały ekran, bez głębokości.
    auto fullscreenPipeline = [&](const char* file, const char* entry, const char* name) {
        const vk::ShaderModule frag(device, shaderPath(file));
        return vk::GraphicsPipelineBuilder()
            .shader(VK_SHADER_STAGE_VERTEX_BIT, vert, "vertexMain")
            .shader(VK_SHADER_STAGE_FRAGMENT_BIT, frag, entry)
            .cull(VK_CULL_MODE_NONE)
            .depth(false, false)
            .colorFormat(kFormat)
            .build(device, layout_, name);
    };
    prefilterPipeline_ = fullscreenPipeline("post/bloom_prefilter.frag.spv", "prefilterMain", "bloom_prefilter");
    blurPipeline_ = fullscreenPipeline("post/bloom_blur.frag.spv", "blurMain", "bloom_blur");
}

// Para obrazów w połowie rozdzielczości ekranu dla każdej klatki w locie.
void Bloom::createImages(VkExtent2D screen) {
    size_ = {std::max(1u, screen.width / 2), std::max(1u, screen.height / 2)};
    for (Frame& frame : frames_) {
        for (size_t i = 0; i < frame.images.size(); ++i) {
            frame.images[i] = VulkanImage::create2D(context_, size_.width, size_.height, 1, kFormat,
                                                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
            frame.images[i].setName(i == 0 ? "bloom" : "bloom (rozmycie H)");
            frame.views[i] = frame.images[i].createView(VK_IMAGE_ASPECT_COLOR_BIT);
        }
    }
}

// Zwalnia obrazy (przy zmianie rozmiaru okna i zamknięciu; GPU już nic nie czyta).
void Bloom::destroyImages() {
    for (Frame& frame : frames_) frame = Frame{};
}

// Zwalnia obrazy, potoki i sampler. Bez create() nie robi nic.
void Bloom::destroy() {
    if (!context_) return;
    VkDevice device = context_->device();
    vk::destroyPipeline(device, prefilterPipeline_, blurPipeline_);
    vk::destroyPipelineLayout(device, layout_);
    vk::destroyDescriptorSetLayout(device, setLayout_);
    sampler_.reset();
    destroyImages();
}

// Jeden przebieg pełnoekranowy: czyta `source`, zapisuje `target` (cały obraz bloom).
void Bloom::drawPass(VkCommandBuffer cmd, VkPipeline pipeline, VkImageView target, VkImageView source, const Push& push) const {
    VkRenderingAttachmentInfo color{};
    color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color.imageView = target;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;   // trójkąt zapisuje każdy piksel
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    info.renderArea = {{0, 0}, size_};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &color;
    vkCmdBeginRendering(cmd, &info);
    const VkViewport viewport{0.0f, 0.0f, static_cast<float>(size_.width), static_cast<float>(size_.height), 0.0f, 1.0f};
    const VkRect2D scissor{{0, 0}, size_};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    const VkDescriptorImageInfo input{sampler_.handle(), source, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    vk::pushImageSamplers(cmd, layout_, 0, &input, 1);
    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
}

void Bloom::record(VkCommandBuffer cmd, uint32_t frameIndex, VkImageView sceneView, float exposure) {
    const Frame& frame = frames_[frameIndex];
    const VulkanImage& result = frame.images[0];
    const VulkanImage& temp = frame.images[1];
    if (!result) return;
    if (!enabled()) {
        // Przebieg końcowy ma ten obraz w deskryptorze także przy wyłączonym bloomie (siła 0), więc układ musi być
        // poprawny, choć treść jest dowolna.
        vk::imageBarrier(cmd, {.image = result.handle(),
                               .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                               .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                               .srcStage = VK_PIPELINE_STAGE_2_NONE, .srcAccess = VK_ACCESS_2_NONE,
                               .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                               .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
        return;
    }

    Push push;
    push.invSizeX = 1.0f / static_cast<float>(size_.width);
    push.invSizeY = 1.0f / static_cast<float>(size_.height);
    push.threshold = threshold_;
    push.knee = knee_;
    push.exposure = exposure;

    // Próg jasności: scena (pełna rozdzielczość) -> wynik (połowa).
    vk::imageBarrier(cmd, toTarget(result));
    drawPass(cmd, prefilterPipeline_, frame.views[0], sceneView, push);

    for (int i = 0; i < kBlurIterations; ++i) {
        const vk::ImageBarrier horizontal[2] = {writtenToSampled(result), toTarget(temp)};
        vk::imageBarriers(cmd, horizontal, 2);
        push.dirX = 1.0f;
        push.dirY = 0.0f;
        drawPass(cmd, blurPipeline_, frame.views[1], frame.views[0], push);

        const vk::ImageBarrier vertical[2] = {writtenToSampled(temp), toTarget(result)};
        vk::imageBarriers(cmd, vertical, 2);
        push.dirX = 0.0f;
        push.dirY = 1.0f;
        drawPass(cmd, blurPipeline_, frame.views[0], frame.views[1], push);
    }
    vk::imageBarrier(cmd, writtenToSampled(result));   // gotowa poświata dla przebiegu końcowego
}

}  // namespace engine3d
