#include "render/ambient_occlusion.h"

#include "core/env.h"
#include "render/backend/vulkan_context.h"
#include "render/descriptor_layouts.h"
#include "render/pipeline_builder.h"
#include "render/render_types.h"
#include "render/shader_path.h"
#include "render/vulkan_util.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace engine3d {

namespace {

// Blok push constants z gtao.slang (AoPush).
struct AoPush {
    float view[16];
    float projX = 0.0f, projY = 0.0f;
    float radius = 0.0f, falloff = 0.0f;
    float strength = 1.0f, maxPixels = 0.0f;
    uint32_t fullW = 0, fullH = 0;
    uint32_t aoW = 0, aoH = 0;
    uint32_t pad0 = 0, pad1 = 0;
};
static_assert(sizeof(AoPush) == 112);

constexpr float kFalloff = 0.6f;             // na tej końcowej części promienia wpływ przeszkody wygasa do zera
constexpr float kMaxRadiusOnScreen = 0.08f;  // promień szukania najwyżej tyle wysokości obrazu (koszt z bliska)

// Obraz stale w układzie GENERAL zapisany przez compute -> odczyt w podanym etapie.
vk::ImageBarrier writtenToRead(const VulkanImage& image, VkPipelineStageFlags2 reader) {
    return {.image = image.handle(),
            .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            .srcAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
            .dstStage = reader,
            .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
}

}  // namespace

void AmbientOcclusion::create(std::shared_ptr<VulkanContext> context) {
    context_ = std::move(context);
    enabled_ = env::flag("ENGINE_AO").value_or(enabled_);
    radius_ = std::max(0.01f, env::number("ENGINE_AO_RADIUS").value_or(radius_));
    strength_ = std::max(0.1f, env::number("ENGINE_AO_STRENGTH").value_or(strength_));
    VkDevice device = context_->device();
    // Najbliższy sąsiad: Gather i tak nie filtruje, a sampler LINEAR wymagałby od karty filtrowania formatów 32-bitowych.
    gatherSampler_ = VulkanSampler(context_, vk::createClampSampler(device, VK_FILTER_NEAREST));
    sampler_ = VulkanSampler(context_, vk::createClampSampler(device, VK_FILTER_LINEAR));
    setLayout_ = createAoSetLayout(device);
    layout_ = vk::createPipelineLayout(device, {setLayout_}, sizeof(AoPush), VK_SHADER_STAGE_COMPUTE_BIT, "gtao");
    halfDepthPipeline_ = vk::createComputePipeline(device, layout_, shaderPath("ao/gtao_half_depth.comp.spv"), "mainHalfDepth");
    pipeline_ = vk::createComputePipeline(device, layout_, shaderPath("ao/gtao.comp.spv"), "mainAo");
    blurPipeline_ = vk::createComputePipeline(device, layout_, shaderPath("ao/gtao_blur.comp.spv"), "mainBlur");
}

void AmbientOcclusion::createImages(VkExtent2D screen) {
    screen_ = screen;
    size_ = {std::max(1u, screen.width / 2), std::max(1u, screen.height / 2)};
    constexpr VkImageUsageFlags kUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    for (Frame& frame : frames_) {
        frame.halfDepth = VulkanImage::create2D(context_, size_.width, size_.height, 1, VK_FORMAT_R32_SFLOAT, kUsage);
        frame.halfDepth.setName("GTAO głębokość");
        frame.halfDepthView = frame.halfDepth.createView(VK_IMAGE_ASPECT_COLOR_BIT);
        frame.raw = VulkanImage::create2D(context_, size_.width, size_.height, 1, VK_FORMAT_R32G32_SFLOAT, kUsage);
        frame.raw.setName("GTAO surowe");
        frame.rawView = frame.raw.createView(VK_IMAGE_ASPECT_COLOR_BIT);
        frame.result = VulkanImage::create2D(context_, size_.width, size_.height, 1, VK_FORMAT_R32_SFLOAT, kUsage);
        frame.result.setName("GTAO");
        frame.resultView = frame.result.createView(VK_IMAGE_ASPECT_COLOR_BIT);
        frame.ready = false;
    }
}

// Zwalnia obrazy (przed zmianą rozmiaru okna i przy zamknięciu; GPU już nic nie czyta).
void AmbientOcclusion::destroyImages() {
    for (Frame& frame : frames_) frame = Frame{};
}

// Zwalnia obrazy, potoki i sampler. Bez create() nie robi nic.
void AmbientOcclusion::destroy() {
    if (!context_) return;
    VkDevice device = context_->device();
    destroyImages();
    sampler_.reset();
    gatherSampler_.reset();
    vk::destroyPipeline(device, halfDepthPipeline_, pipeline_, blurPipeline_);
    vk::destroyPipelineLayout(device, layout_);
    vk::destroyDescriptorSetLayout(device, setLayout_);
}

void AmbientOcclusion::setSettings(bool enabled, float radius, float strength) {
    if (!env::isSet("ENGINE_AO")) enabled_ = enabled;
    if (radius > 0.0f && !env::isSet("ENGINE_AO_RADIUS")) radius_ = radius;
    if (strength > 0.0f && !env::isSet("ENGINE_AO_STRENGTH")) strength_ = strength;
}

void AmbientOcclusion::record(const AmbientOcclusionInputs& in) {
    Frame& frame = frames_[in.frame];
    const VkCommandBuffer cmd = in.cmd;
    const VkImageLayout from = frame.ready ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
    frame.ready = true;
    // Poprzednie odczyty obrazów slotu (rozmycie, deferred sprzed kilku klatek) przed nowym zapisem.
    const vk::ImageBarrier toWrite[3] = {
        {.image = frame.halfDepth.handle(), .oldLayout = from, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT},
        {.image = frame.raw.handle(), .oldLayout = from, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT},
        {.image = frame.result.handle(), .oldLayout = from, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT},
    };
    vk::imageBarriers(cmd, toWrite, 3);

    AoPush push{};
    std::memcpy(push.view, in.view->view.values.data(), sizeof(push.view));
    push.projX = std::abs(in.view->projection.values[0]);
    push.projY = std::abs(in.view->projection.values[5]);
    push.radius = radius_;
    push.falloff = kFalloff;
    push.strength = strength_;
    push.maxPixels = kMaxRadiusOnScreen * static_cast<float>(size_.height);
    push.fullW = screen_.width;
    push.fullH = screen_.height;
    push.aoW = size_.width;
    push.aoH = size_.height;

    // Jeden przebieg compute na cały obraz AO (grupy 8 x 8 pikseli).
    auto dispatch = [&](VkPipeline pipeline, const VkWriteDescriptorSet* writes, uint32_t count) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, count, writes);
        vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        vkCmdDispatch(cmd, (size_.width + 7) / 8, (size_.height + 7) / 8, 1);
    };

    // 1. Głębokość G-Buffera zmniejszona do rozmiaru obrazu AO.
    const VkDescriptorImageInfo fullDepth{gatherSampler_.handle(), in.depthView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo halfDepth{gatherSampler_.handle(), frame.halfDepthView, VK_IMAGE_LAYOUT_GENERAL};
    const VkWriteDescriptorSet depthWrites[2] = {vk::imageWrite(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &fullDepth),
                                                 vk::imageWrite(3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &halfDepth)};
    dispatch(halfDepthPipeline_, depthWrites, 2);
    vk::imageBarrier(cmd, writtenToRead(frame.halfDepth, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT));

    // 2. Surowe AO z małej głębokości i normalnych G-Buffera.
    const VkDescriptorImageInfo normal{VK_NULL_HANDLE, in.normalView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo raw{VK_NULL_HANDLE, frame.rawView, VK_IMAGE_LAYOUT_GENERAL};
    const VkWriteDescriptorSet aoWrites[3] = {vk::imageWrite(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &halfDepth),
                                              vk::imageWrite(1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &normal),
                                              vk::imageWrite(2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &raw)};
    dispatch(pipeline_, aoWrites, 3);
    vk::imageBarrier(cmd, writtenToRead(frame.raw, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT));

    // 3. Rozmycie 4 x 4 z wagą odległości -> obraz czytany w deferred.
    const VkDescriptorImageInfo out{VK_NULL_HANDLE, frame.resultView, VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo rawInput{gatherSampler_.handle(), frame.rawView, VK_IMAGE_LAYOUT_GENERAL};
    const VkWriteDescriptorSet blurWrites[2] = {vk::imageWrite(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &rawInput),
                                                vk::imageWrite(3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &out)};
    dispatch(blurPipeline_, blurWrites, 2);
    vk::imageBarrier(cmd, writtenToRead(frame.result, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT));
}

}  // namespace engine3d
