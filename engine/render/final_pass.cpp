#include "render/final_pass.h"

#include "core/env.h"
#include "render/backend/vulkan_context.h"
#include "render/descriptor_layouts.h"
#include "render/pipeline_builder.h"
#include "render/shader_path.h"
#include "render/shadow_layout.h"
#include "render/vulkan_util.h"

#include <iterator>
#include <optional>
#include <string>

namespace engine3d {

namespace {

// Push constants - ten sam układ co struktura TonemapPush w post/tonemap.slang.
struct TonemapPush {
    float exposure;
    uint32_t mode;              // ToneMapping
    uint32_t outputMode;        // OutputColorSpace
    uint32_t uiPresent;
    float paperWhiteNits;
    float peakNits;
    uint32_t debugView;         // 1 - mapa jasności HDR, 2 - mapy cieni
    float bloomIntensity;       // ile poświaty dodać (0 = bloom wyłączony)
    uint32_t antialiasing;      // 1 - FXAA (shared/post/fxaa.slang)
    uint32_t shadowCascades;    // podgląd map cieni: kaskady słońca w użyciu
    uint32_t shadowLocalLayer;  // podgląd map cieni: warstwa atlasu świateł lokalnych
    uint32_t upscale;           // 1 - scena mniejsza od ekranu (powiększenie z wyostrzeniem)
};
static_assert(sizeof(TonemapPush) == 48, "TonemapPush musi odpowiadać blokowi w tonemap.slang");

}  // namespace

void FinalPass::create(std::shared_ptr<VulkanContext> context) {
    context_ = std::move(context);
    if (const std::optional<std::string> mode = env::string("ENGINE_TONEMAP")) {
        toneMapping_ = *mode == "aces" ? ToneMapping::Aces : *mode == "agx" ? ToneMapping::AgX : ToneMapping::None;
    }
    exposure_ = env::number("ENGINE_EXPOSURE").value_or(exposure_);
    antialiasing_ = env::flag("ENGINE_FXAA").value_or(antialiasing_);

    VkDevice device = context_->device();
    linearSampler_ = VulkanSampler(context_, vk::createClampSampler(device, VK_FILTER_LINEAR));
    nearestSampler_ = VulkanSampler(context_, vk::createClampSampler(device, VK_FILTER_NEAREST));
    setLayout_ = createPushSamplerSetLayout(device, VK_SHADER_STAGE_FRAGMENT_BIT, 4);
    layout_ = vk::createPipelineLayout(device, {setLayout_}, sizeof(TonemapPush), VK_SHADER_STAGE_FRAGMENT_BIT, "tonemap");
}

void FinalPass::setTargetFormat(VkFormat format) {
    if (!context_ || format == targetFormat_) return;
    VkDevice device = context_->device();
    vk::destroyPipeline(device, pipeline_, upscalePipeline_, rarePipeline_);
    const vk::ShaderModule vert(device, shaderPath("post/tonemap.vert.spv"));
    const vk::ShaderModule frag(device, shaderPath("post/tonemap.frag.spv"));
    vk::GraphicsPipelineBuilder builder;
    builder.shaders(vert, frag).cull(VK_CULL_MODE_NONE).depth(false, false).colorFormat(format);
    rarePipeline_ = builder.build(device, layout_, "tonemap: wszystkie tryby");
    builder.fragmentConstant(vk::kShaderConstantFinalRareModes, false);
    upscalePipeline_ = builder.fragmentConstant(vk::kShaderConstantFinalUpscale, true).build(device, layout_, "tonemap: powiększanie");
    pipeline_ = builder.fragmentConstant(vk::kShaderConstantFinalUpscale, false).build(device, layout_, "tonemap");
    targetFormat_ = format;
}

void FinalPass::destroy() {
    if (!context_) return;
    VkDevice device = context_->device();
    linearSampler_.reset();
    nearestSampler_.reset();
    vk::destroyPipeline(device, pipeline_, upscalePipeline_, rarePipeline_);
    vk::destroyPipelineLayout(device, layout_);
    vk::destroyDescriptorSetLayout(device, setLayout_);
    targetFormat_ = VK_FORMAT_UNDEFINED;
}

void FinalPass::setToneMapping(ToneMapping mode, float exposure) {
    if (!env::isSet("ENGINE_TONEMAP")) toneMapping_ = mode;
    if (exposure > 0.0f && !env::isSet("ENGINE_EXPOSURE")) exposure_ = exposure;
}

void FinalPass::setAntialiasing(bool enabled) {
    if (!env::isSet("ENGINE_FXAA")) antialiasing_ = enabled;
}

// Jeden trójkąt na cały ekran.
void FinalPass::record(const FinalPassInputs& in) const {
    VkRenderingAttachmentInfo color{};
    color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color.imageView = in.target;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;   // trójkąt i tak zapisze każdy piksel
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    info.renderArea = {{0, 0}, in.size};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &color;
    vkCmdBeginRendering(in.cmd, &info);

    const VkViewport viewport{0.0f, 0.0f, static_cast<float>(in.size.width), static_cast<float>(in.size.height), 0.0f, 1.0f};
    const VkRect2D scissor{{0, 0}, in.size};
    vkCmdSetViewport(in.cmd, 0, 1, &viewport);
    vkCmdSetScissor(in.cmd, 0, 1, &scissor);
    const bool upscale = in.sceneSize.width != in.size.width || in.sceneSize.height != in.size.height;
    // Zwykłe podglądy z F6 to tylko inne wartości w obrazie sceny - pełnego potoku wymagają mapa jasności, mapy cieni i ekran HDR.
    const bool rare = in.colorSpace != OutputColorSpace::Sdr || in.debugView == RenderDebugView::HdrLuminance ||
                      in.debugView == RenderDebugView::ShadowMap;
    vkCmdBindPipeline(in.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, rare ? rarePipeline_ : upscale ? upscalePipeline_ : pipeline_);
    const VkDescriptorImageInfo images[4] = {
        {linearSampler_.handle(), in.scene, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {linearSampler_.handle(), in.ui, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {linearSampler_.handle(), in.bloom, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {nearestSampler_.handle(), in.shadowMaps, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };
    vk::pushImageSamplers(in.cmd, layout_, 0, images, 4);

    // Podgląd danych powierzchni: wartości na ekran wprost - bez krzywej, ekspozycji, poświaty i FXAA.
    const bool raw = in.debugView != RenderDebugView::None && in.debugView != RenderDebugView::HdrLuminance;
    TonemapPush push{};
    push.exposure = raw ? 1.0f : exposure_;
    push.mode = static_cast<uint32_t>(raw ? ToneMapping::None : toneMapping_);
    push.outputMode = static_cast<uint32_t>(in.colorSpace);
    push.uiPresent = in.uiDrawn ? 1u : 0u;
    push.paperWhiteNits = in.paperWhiteNits;
    push.peakNits = in.peakNits;
    push.debugView = in.debugView == RenderDebugView::HdrLuminance ? 1u : in.debugView == RenderDebugView::ShadowMap ? 2u : 0u;
    push.bloomIntensity = raw ? 0.0f : in.bloomStrength;
    push.antialiasing = antialiasing_ && !raw ? 1u : 0u;
    push.upscale = upscale ? 1u : 0u;
    push.shadowCascades = in.shadowCascades;
    push.shadowLocalLayer = kLocalShadowLayer;
    vkCmdPushConstants(in.cmd, layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vkCmdDraw(in.cmd, 3, 1, 0, 0);
    vkCmdEndRendering(in.cmd);
}

// Nazwy podglądów w kolejności RenderDebugView (lista wyboru w panelu F6).
const char* renderDebugViewName(RenderDebugView view) {
    static constexpr const char* kNames[] = {
        "Obraz (bez podglądu)", "Albedo", "Normalne", "Głębia", "Chropowatość", "Metaliczność",
        "AO (materiał x GTAO)", "Emisja", "Lakier", "Samo światło", "Cień słońca", "Kaskady cieni",
        "Odbicia (mapa IBL)", "Overdraw G-Buffera", "Mapy cieni", "Mapa jasności HDR"};
    static_assert(std::size(kNames) == static_cast<size_t>(RenderDebugView::Count), "nazwa dla każdego podglądu");
    const auto i = static_cast<size_t>(view);
    return i < std::size(kNames) ? kNames[i] : "?";
}

}  // namespace engine3d
