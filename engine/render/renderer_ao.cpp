// renderer_ao.cpp - GTAO: zasłonięcie światła otoczenia liczone z G-Buffera (opis metody: assets/shaders/ao/gtao.hlsl).
//
// Kolejność w klatce: G-Buffer -> [GTAO: mainAo (połowa rozdzielczości) -> mainBlur] -> deferred. Wynik trafia do
// tablicy bindless pod nazwą "gtao" (osobny obraz na klatkę w locie), deferred czyta go w shadeSurface i mnoży
// przez niego tylko światło otoczenia - bezpośrednie światło słońca i lamp ma już własne cienie.
#include "render/renderer_impl.h"

namespace engine3d {

namespace {

// Blok push constants z gtao.hlsl (AoPush).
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

// Potok compute z pliku .spv; `entry` - nazwa funkcji HLSL (jeden plik może mieć kilka punktów wejścia).
VkPipeline createComputePipeline(VkDevice device, VkPipelineLayout layout, const std::string& path, const char* entry) {
    const vk::ShaderModule comp(device, path);
    VkComputePipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = comp;
    info.stage.pName = entry;   // nazwa funkcji z pliku .hlsl (add_shader_bundle: plik@funkcja)
    info.layout = layout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć potoku " + path);
    }
    return pipeline;
}

// Opis jednego obrazu dla push descriptors (binding + typ: obraz do próbkowania albo do zapisu z compute).
VkWriteDescriptorSet imageWrite(uint32_t binding, VkDescriptorType type, const VkDescriptorImageInfo* info) {
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstBinding = binding;
    w.descriptorType = type;
    w.descriptorCount = 1;
    w.pImageInfo = info;
    return w;
}

} // namespace

// Obrazy zależą od rozmiaru ekranu - tworzone razem z G-Bufferem (też po zmianie rozmiaru okna).
void Renderer::RendererImpl::createAoResources() {
    if (const char* v = std::getenv("ENGINE_AO")) aoEnabled_ = v[0] != '0';
    if (const char* v = std::getenv("ENGINE_AO_RADIUS")) aoRadius_ = std::max(0.01f, static_cast<float>(std::atof(v)));
    if (const char* v = std::getenv("ENGINE_AO_STRENGTH")) aoStrength_ = std::max(0.1f, static_cast<float>(std::atof(v)));
    VkDevice device = vulkanContext_->device();
    const VkExtent2D ext = swapchain_->extent();
    aoWidth_ = std::max(1u, ext.width / 2);
    aoHeight_ = std::max(1u, ext.height / 2);
    for (int f = 0; f < kMaxFrames; ++f) {
        aoRawImage_[f] = VulkanImage::create2D(vulkanContext_, aoWidth_, aoHeight_, 1, VK_FORMAT_R32G32_SFLOAT,
                                               VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        aoRawView_[f] = aoRawImage_[f].createView(VK_IMAGE_ASPECT_COLOR_BIT);
        aoImage_[f] = VulkanImage::create2D(vulkanContext_, aoWidth_, aoHeight_, 1, VK_FORMAT_R32_SFLOAT,
                                            VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        aoView_[f] = aoImage_[f].createView(VK_IMAGE_ASPECT_COLOR_BIT);
        aoImageReady_[f] = false;
    }
    aoSampler_ = VulkanSampler(vulkanContext_, vk::createClampSampler(device, VK_FILTER_LINEAR));
    aoSetLayout_ = createAoSetLayout(device);
    aoLayout_ = vk::createPipelineLayout(device, {aoSetLayout_}, sizeof(AoPush), VK_SHADER_STAGE_COMPUTE_BIT, "gtao");
    aoPipeline_ = createComputePipeline(device, aoLayout_, "bin/assets/shaders/ao/gtao.comp.spv", "mainAo");
    aoBlurPipeline_ = createComputePipeline(device, aoLayout_, "bin/assets/shaders/ao/gtao_blur.comp.spv", "mainBlur");
}

// Niszczy obrazy GTAO (surowy i rozmyty, po jednym na klatkę), sampler i potoki compute.
void Renderer::RendererImpl::destroyAoResources() {
    VkDevice device = vulkanContext_->device();
    for (int f = 0; f < kMaxFrames; ++f) {
        aoRawImage_[f].reset();
        aoImage_[f].reset();
        aoRawView_[f] = aoView_[f] = VK_NULL_HANDLE;
        aoImageReady_[f] = false;
    }
    aoSampler_.reset();
    if (aoPipeline_) { vkDestroyPipeline(device, aoPipeline_, nullptr); aoPipeline_ = VK_NULL_HANDLE; }
    if (aoBlurPipeline_) { vkDestroyPipeline(device, aoBlurPipeline_, nullptr); aoBlurPipeline_ = VK_NULL_HANDLE; }
    if (aoLayout_) { vkDestroyPipelineLayout(device, aoLayout_, nullptr); aoLayout_ = VK_NULL_HANDLE; }
    if (aoSetLayout_) { vkDestroyDescriptorSetLayout(device, aoSetLayout_, nullptr); aoSetLayout_ = VK_NULL_HANDLE; }
}

// Po G-Bufferze (jego obrazy są już w SHADER_READ_ONLY, dostępne dla compute), przed oświetleniem deferred.
void Renderer::RendererImpl::recordAmbientOcclusion(VkCommandBuffer cmd, const RenderView& view) {
    if (!aoActive()) return;
    const int f = currentFrame_;
    const VkImageLayout from = aoImageReady_[f] ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
    aoImageReady_[f] = true;
    // Obrazy slotu: poprzednie odczyty (rozmycie, deferred sprzed kMaxFrames klatek) przed nowym zapisem.
    const vk::ImageBarrier toWrite[2] = {
        {.image = aoRawImage_[f].handle(), .oldLayout = from, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT},
        {.image = aoImage_[f].handle(), .oldLayout = from, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT},
    };
    vk::imageBarriers(cmd, toWrite, 2);

    AoPush push{};
    std::memcpy(push.view, view.view.values.data(), sizeof(push.view));
    push.projX = std::abs(view.projection.values[0]);
    push.projY = std::abs(view.projection.values[5]);
    push.radius = aoRadius_;
    push.falloff = 0.6f;
    push.strength = aoStrength_;
    push.maxPixels = 0.08f * static_cast<float>(aoHeight_);
    push.fullW = swapchain_->extent().width;
    push.fullH = swapchain_->extent().height;
    push.aoW = aoWidth_;
    push.aoH = aoHeight_;
    const uint32_t groupsX = (aoWidth_ + 7) / 8, groupsY = (aoHeight_ + 7) / 8;

    // 1. Surowe AO z pozycji i normalnych G-Buffera.
    VkDescriptorImageInfo worldPos{VK_NULL_HANDLE, gbufferViews_[3][f], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo normal{VK_NULL_HANDLE, gbufferViews_[1][f], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo raw{VK_NULL_HANDLE, aoRawView_[f], VK_IMAGE_LAYOUT_GENERAL};
    const VkWriteDescriptorSet aoWrites[3] = {imageWrite(0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &worldPos),
                                              imageWrite(1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &normal),
                                              imageWrite(2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &raw)};
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, aoPipeline_);
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, aoLayout_, 0, 3, aoWrites);
    vkCmdPushConstants(cmd, aoLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vkCmdDispatch(cmd, groupsX, groupsY, 1);

    vk::imageBarrier(cmd, {.image = aoRawImage_[f].handle(), .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});

    // 2. Rozmycie 4 x 4 z wagą odległości -> obraz czytany w deferred.
    VkDescriptorImageInfo rawRead{VK_NULL_HANDLE, aoRawView_[f], VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo out{VK_NULL_HANDLE, aoView_[f], VK_IMAGE_LAYOUT_GENERAL};
    const VkWriteDescriptorSet blurWrites[2] = {imageWrite(0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &rawRead),
                                                imageWrite(3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &out)};
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, aoBlurPipeline_);
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, aoLayout_, 0, 2, blurWrites);
    vkCmdPushConstants(cmd, aoLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vkCmdDispatch(cmd, groupsX, groupsY, 1);

    vk::imageBarrier(cmd, {.image = aoImage_[f].handle(), .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    // Set bindless tej klatki nie jest używany przez GPU (timeline potwierdził koniec poprzedniego użycia slotu).
    writeBindlessImage(f, ensureBindlessIndex("gtao"), aoView_[f], aoSampler_.handle(), VK_IMAGE_LAYOUT_GENERAL);
}

void Renderer::setAmbientOcclusion(bool enabled, float radius, float strength) {
    impl_->setAmbientOcclusion(enabled, radius, strength);
}
bool Renderer::ambientOcclusionEnabled() const { return impl_->aoActive(); }

} // namespace engine3d
