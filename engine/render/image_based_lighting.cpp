// image_based_lighting.cpp - IBL: przechwycenie nieba do sześcianu, rozmycie dla chropowatości, harmoniki sferyczne.
// Opis kroków: image_based_lighting.h. Połączenie z rendererem (deskryptory, dane klatki): renderer_ibl.cpp.
#include "render/image_based_lighting.h"

#include "core/env.h"
#include "render/backend/vulkan_context.h"
#include "render/descriptor_layouts.h"
#include "render/pipeline_builder.h"
#include "render/render_feature.h"
#include "render/shader_path.h"
#include "render/vulkan_util.h"

#include <algorithm>
#include <stdexcept>

namespace engine3d {

namespace {

// Blok push constants z ibl/ibl_prefilter.slang (IblPrefilterPush).
struct IblPrefilterPush {
    float roughness = 0.0f;
    uint32_t faceSize = 0;
    float sourceSize = 0.0f;
    uint32_t sampleCount = 0;
    float groundColor[4] = {};
};
static_assert(sizeof(IblPrefilterPush) == 32);

// Osie ściany sześcianu w kolejności Vulkana: M - kierunek środka ściany, S i T - kierunki osi s (w prawo) i t (w dół
// obrazu). Ta sama tabela co cubeFaceDirection w engine/shaders/shared/math/cube_map.slang: kierunek = M + s * S + t * T.
struct CubeFaceAxes {
    Vec3 m, s, t;
};
constexpr CubeFaceAxes kCubeFaces[6] = {
    {{1, 0, 0}, {0, 0, -1}, {0, -1, 0}},    // +X
    {{-1, 0, 0}, {0, 0, 1}, {0, -1, 0}},    // -X
    {{0, 1, 0}, {1, 0, 0}, {0, 0, 1}},      // +Y
    {{0, -1, 0}, {1, 0, 0}, {0, 0, -1}},    // -Y
    {{0, 0, 1}, {1, 0, 0}, {0, -1, 0}},     // +Z
    {{0, 0, -1}, {-1, 0, 0}, {0, -1, 0}},   // -Z
};

// Macierz "kierunek -> ekran ściany" (rzut 90 stopni bez przesunięcia): clip = (S.d, T.d, 0.5 M.d, M.d), więc po
// podzieleniu przez w punkt ściany to (s, t) = (S.d / M.d, T.d / M.d), a głębokość stała 0.5. Kierunki za ścianą
// (M.d < 0) mają w < 0 i zostają obcięte. Zapis kolumnami, jak Matrix4 i column_major w shaderach.
Matrix4 cubeFaceViewProj(uint32_t face) {
    const CubeFaceAxes& a = kCubeFaces[face];
    const float sx[3] = {a.s.x, a.s.y, a.s.z};
    const float tx[3] = {a.t.x, a.t.y, a.t.z};
    const float mx[3] = {a.m.x, a.m.y, a.m.z};
    Matrix4 m{};
    for (int c = 0; c < 3; ++c) {
        m.values[c * 4 + 0] = sx[c];
        m.values[c * 4 + 1] = tx[c];
        m.values[c * 4 + 2] = 0.5f * mx[c];
        m.values[c * 4 + 3] = mx[c];
    }
    return m;
}

// Czy format głębokości ma też szablon (stencil) - wtedy bariera musi objąć oba aspekty obrazu.
bool hasStencil(VkFormat format) {
    return format == VK_FORMAT_D32_SFLOAT_S8_UINT || format == VK_FORMAT_D24_UNORM_S8_UINT ||
           format == VK_FORMAT_D16_UNORM_S8_UINT;
}

} // namespace

// Obrazy przechwycenia i mapy otoczenia, sampler, potoki filtrowania. Ustawienia z ENGINE_IBL* czytane raz tutaj.
void ImageBasedLighting::create(std::shared_ptr<VulkanContext> context, VkFormat colorFormat, VkFormat depthFormat) {
    context_ = std::move(context);
    depthFormat_ = depthFormat;
    enabled_ = env::flag("ENGINE_IBL").value_or(enabled_);
    intensity_ = std::max(0.0f, env::number("ENGINE_IBL_INTENSITY").value_or(intensity_));
    interval_ = std::max(1, env::integer("ENGINE_IBL_INTERVAL").value_or(interval_));
    ambientShEnabled_ = env::flag("ENGINE_AMBIENT_SH").value_or(ambientShEnabled_);
    VkDevice device = context_->device();
    createImages(colorFormat, depthFormat);

    // Sampler z liniowym przejściem między poziomami mip (chropowatość zmienia się płynnie) i bez ograniczenia maxLod.
    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerInfo.addressModeU = samplerInfo.addressModeV = samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.maxLod = static_cast<float>(kMipLevels);
    VkSampler sampler = VK_NULL_HANDLE;
    if (vkCreateSampler(device, &samplerInfo, nullptr, &sampler) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć samplera mapy otoczenia");
    }
    sampler_ = VulkanSampler(context_, sampler);

    setLayout_ = createIblPrefilterSetLayout(device);
    layout_ = vk::createPipelineLayout(device, {setLayout_}, sizeof(IblPrefilterPush), VK_SHADER_STAGE_COMPUTE_BIT,
                                       "ibl_prefilter");
    prefilterPipeline_ = vk::createComputePipeline(device, layout_, shaderPath("ibl/ibl_prefilter.comp.spv"),
                                                   "mainPrefilter");
    shPipeline_ = vk::createComputePipeline(device, layout_, shaderPath("ibl/ibl_sh.comp.spv"), "mainSh");
    clearResults();
    filled_ = false;
}

// Obrazy: przechwycenie nieba (6 ścian z mipmapami - cel rysowania i źródło rozmycia), głębokość do rysowania nieba,
// mapa otoczenia (zapis compute po poziomach mip) i obraz 9 x 1 harmonik sferycznych.
void ImageBasedLighting::createImages(VkFormat colorFormat, VkFormat depthFormat) {
    captureImage_ = VulkanImage::create2D(context_, kFaceSize, kFaceSize, kMipLevels, colorFormat,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
            VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        6, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT);
    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = captureImage_.handle();
    view.format = colorFormat;
    for (uint32_t face = 0; face < 6; ++face) {
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, face, 1};
        captureFaceViews_[face] = captureImage_.createView(view);
    }
    view.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, kMipLevels, 0, 6};
    captureCubeView_ = captureImage_.createView(view);

    depthImage_ = VulkanImage::create2D(context_, kFaceSize, kFaceSize, 1, depthFormat,
                                        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    depthView_ = depthImage_.createView(VK_IMAGE_ASPECT_DEPTH_BIT);

    envImage_ = VulkanImage::create2D(context_, kFaceSize, kFaceSize, kMipLevels, colorFormat,
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        6, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT);
    view.image = envImage_.handle();
    view.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, kMipLevels, 0, 6};
    envCubeView_ = envImage_.createView(view);
    for (uint32_t mip = 0; mip < kMipLevels; ++mip) {
        view.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;   // compute zapisuje 6 ścian jednego poziomu jako tablicę
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, 0, 6};
        envMipViews_[mip] = envImage_.createView(view);
    }

    // Harmoniki sferyczne światła otoczenia: 9 pikseli, jeden na współczynnik. Format jak mapa otoczenia (rgba16f -
    // ten sam atrybut formatu zapisu w shaderze), jedna warstwa obrazu - shader pisze do niej jak do tablicy.
    shImage_ = VulkanImage::create2D(context_, 9, 1, 1, VK_FORMAT_R16G16B16A16_SFLOAT,
                                     VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                         VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    shImage_.setName("harmoniki sferyczne nieba");
    view.image = shImage_.handle();
    view.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    shStorageView_ = shImage_.createView(view);
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    shSampledView_ = shImage_.createView(view);
}

// Mapa otoczenia i harmoniki: czarne i w układzie GENERAL (w nim żyją stale - zapis compute i odczyt w shaderach),
// więc shadery mogą je czytać od pierwszej klatki (dopóki niebo ich nie wypełni, active() = false).
void ImageBasedLighting::clearResults() {
    VkDevice device = context_->device();
    VkCommandBuffer cmd = vk::beginOneTimeCommands(device, context_->commandPool());
    const VkClearColorValue black{};
    const VkImageSubresourceRange envRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, kMipLevels, 0, 6};
    const VkImageSubresourceRange shRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    for (VkImage image : {envImage_.handle(), shImage_.handle()}) {
        vk::imageBarrier(cmd, {.image = image, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                               .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                               .dstStage = VK_PIPELINE_STAGE_2_CLEAR_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT});
        vkCmdClearColorImage(cmd, image, VK_IMAGE_LAYOUT_GENERAL, &black, 1,
                             image == envImage_.handle() ? &envRange : &shRange);
        vk::imageBarrier(cmd, {.image = image, .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                               .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                               .srcStage = VK_PIPELINE_STAGE_2_CLEAR_BIT, .srcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                               .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                               .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    }
    vk::endOneTimeCommands(device, context_->commandPool(), context_->graphicsQueue(), cmd);
}

// Niszczy obrazy i potoki IBL (renderer już poczekał na GPU w cleanup).
void ImageBasedLighting::destroy() {
    if (!context_) return;
    VkDevice device = context_->device();
    captureImage_.reset();
    depthImage_.reset();
    envImage_.reset();
    shImage_.reset();
    shStorageView_ = shSampledView_ = VK_NULL_HANDLE;
    for (auto& v : captureFaceViews_) v = VK_NULL_HANDLE;
    for (auto& v : envMipViews_) v = VK_NULL_HANDLE;
    captureCubeView_ = envCubeView_ = depthView_ = VK_NULL_HANDLE;
    sampler_.reset();
    vk::destroyPipeline(device, prefilterPipeline_, shPipeline_);
    vk::destroyPipelineLayout(device, layout_);
    vk::destroyDescriptorSetLayout(device, setLayout_);
    filled_ = false;
}

// Ustawienie gry - zmienne ENGINE_IBL* (porównania) wygrywają.
void ImageBasedLighting::setSettings(bool enabled, float intensity, int updateInterval) {
    if (!env::isSet("ENGINE_IBL")) enabled_ = enabled;
    if (intensity > 0.0f && !env::isSet("ENGINE_IBL_INTENSITY")) intensity_ = intensity;
    if (updateInterval > 0 && !env::isSet("ENGINE_IBL_INTERVAL")) interval_ = updateInterval;
}

// Przełącznik panelu F6 - zmienna ENGINE_AMBIENT_SH wygrywa.
void ImageBasedLighting::setAmbientSh(bool enabled) {
    if (!env::isSet("ENGINE_AMBIENT_SH")) ambientShEnabled_ = enabled;
}

// Po cieniach, przed G-Bufferem (poza przebiegami rysowania). Co interval_ klatek: niebo -> 6 ścian -> mipmapy ->
// rozmycie compute do mapy otoczenia i harmoniki. Bez nieba, które umie się przechwycić, mapa przestaje być używana.
void ImageBasedLighting::capture(const IblCaptureInputs& in) {
    if (!enabled_ || !prefilterPipeline_) return;
    if (!in.sky) {
        filled_ = false;
        return;
    }
    const uint64_t frame = frameCounter_++;
    if (filled_ && frame % static_cast<uint64_t>(std::max(interval_, 1)) != 0) return;
    renderFaces(in);
    buildCaptureMips(in.cmd);
    filter(in);
    filled_ = true;
}

// 1. Ściany sześcianu: niebo rysuje się do każdej ściany poziomu 0 przechwycenia.
void ImageBasedLighting::renderFaces(const IblCaptureInputs& in) {
    VkCommandBuffer cmd = in.cmd;
    // Poziom 0 przechwycenia jako cel rysowania (poprzednie odczyty compute już dawno skończone,
    //    ale bariera porządkuje je jawnie), głębokość czyszczona na 1 - niebo rysuje się "na samym końcu".
    const VkImageAspectFlags depthAspect =
        VK_IMAGE_ASPECT_DEPTH_BIT | (hasStencil(depthFormat_) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
    const vk::ImageBarrier toDraw[2] = {
        {.image = captureImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
         .baseMip = 0, .mipCount = 1},
        {.image = depthImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .newLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
         .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         .aspect = depthAspect},
    };
    vk::imageBarriers(cmd, toDraw, 2);

    const VkViewport viewport{0.0f, 0.0f, static_cast<float>(kFaceSize), static_cast<float>(kFaceSize), 0.0f, 1.0f};
    const VkRect2D scissor{{0, 0}, {kFaceSize, kFaceSize}};
    for (uint32_t face = 0; face < 6; ++face) {
        VkRenderingAttachmentInfo color{};
        color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        color.imageView = captureFaceViews_[face];
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingAttachmentInfo depth{};
        depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depth.imageView = depthView_;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depth.clearValue.depthStencil = {1.0f, 0};
        VkRenderingInfo info{};
        info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        info.renderArea = scissor;
        info.layerCount = 1;
        info.colorAttachmentCount = 1;
        info.pColorAttachments = &color;
        info.pDepthAttachment = &depth;
        vkCmdBeginRendering(cmd, &info);
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        in.sky->renderEnvironmentFace(cmd, in.frame, EnvironmentFace{face, cubeFaceViewProj(face), in.cameraPosition});
        vkCmdEndRendering(cmd);
    }

}

// 2. Mipmapy przechwycenia blitami - źródło rozmycia dla szerokich stożków (duża chropowatość).
void ImageBasedLighting::buildCaptureMips(VkCommandBuffer cmd) {
    // Mipmapy przechwycenia (wszystkie 6 ścian naraz) - rozmycie czyta mniejsze poziomy dla szerokich stożków.
    vk::imageBarrier(cmd, {.image = captureImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                           .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_BLIT_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT,
                           .baseMip = 0, .mipCount = 1});
    vk::imageBarrier(cmd, {.image = captureImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                           .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
                           .dstStage = VK_PIPELINE_STAGE_2_BLIT_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                           .baseMip = 1, .mipCount = kMipLevels - 1});
    int32_t size = static_cast<int32_t>(kFaceSize);
    for (uint32_t mip = 1; mip < kMipLevels; ++mip) {
        VkImageBlit blit{};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 0, 6};
        blit.srcOffsets[1] = {size, size, 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, 6};
        blit.dstOffsets[1] = {size / 2, size / 2, 1};
        vkCmdBlitImage(cmd, captureImage_.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, captureImage_.handle(),
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        // Zapisany poziom staje się źródłem następnego blitu.
        vk::imageBarrier(cmd, {.image = captureImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               .srcStage = VK_PIPELINE_STAGE_2_BLIT_BIT, .srcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                               .dstStage = VK_PIPELINE_STAGE_2_BLIT_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT,
                               .baseMip = mip, .mipCount = 1});
        size /= 2;
    }
}

// 3. Rozmycie przechwycenia dla kolejnych chropowatości do mapy otoczenia i 4. harmoniki sferyczne światła otoczenia.
void ImageBasedLighting::filter(const IblCaptureInputs& in) {
    VkCommandBuffer cmd = in.cmd;
    // Całe przechwycenie -> odczyt w compute; mapa otoczenia: odczyty poprzednich klatek (fragmenty) przed zapisem.
    const vk::ImageBarrier toFilter[2] = {
        {.image = captureImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
         .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_BLIT_BIT, .srcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT},
        {.image = envImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_GENERAL, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         .srcAccess = VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT},
    };
    vk::imageBarriers(cmd, toFilter, 2);

    // 3. Rozmycie dla kolejnych chropowatości. Ziemia w odbiciu: albedo ok. 0,18 w barwie gruntu (ambientGroundColor),
    //    oświetlona słońcem (pierwsze światło kierunkowe, z wysokością nad horyzontem) i otoczeniem z nieba.
    IblPrefilterPush push{};
    const Vec3 ground = in.groundColor;
    const float groundMax = std::max({ground.x, ground.y, ground.z, 1e-4f});
    const float groundRgb[3] = {ground.x, ground.y, ground.z};
    const float lit[3] = {in.sunRadiance.x + in.skyAmbient.x, in.sunRadiance.y + in.skyAmbient.y,
                          in.sunRadiance.z + in.skyAmbient.z};
    for (int c = 0; c < 3; ++c) {
        const float tint = std::clamp(groundRgb[c] / groundMax, 0.2f, 1.0f);
        push.groundColor[c] = 0.18f * tint * lit[c];
    }
    push.sourceSize = static_cast<float>(kFaceSize);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, prefilterPipeline_);
    const VkDescriptorImageInfo source{sampler_.handle(), captureCubeView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    for (uint32_t mip = 0; mip < kMipLevels; ++mip) {
        const VkDescriptorImageInfo target{VK_NULL_HANDLE, envMipViews_[mip], VK_IMAGE_LAYOUT_GENERAL};
        const VkWriteDescriptorSet writes[2] = {vk::imageWrite(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &source),
                                                vk::imageWrite(1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &target)};
        vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 2, writes);
        push.faceSize = std::max(kFaceSize >> mip, 1u);
        push.roughness = static_cast<float>(mip) / static_cast<float>(kMipLevels - 1);
        push.sampleCount = mip == 0 ? 1u : 64u;
        vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        const uint32_t groups = (push.faceSize + 7) / 8;
        vkCmdDispatch(cmd, groups, groups, 6);
    }
    // 4. Światło otoczenia: niebo (z ziemią pod horyzontem, jak w odbiciach) streszczone do 9 harmonik sferycznych.
    //    Jedna grupa wątków; obraz harmonik czytały poprzednie klatki - bariera przed zapisem.
    vk::imageBarrier(cmd, {.image = shImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                           .srcAccess = VK_ACCESS_2_NONE,
                           .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                           .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT});
    {
        const VkDescriptorImageInfo target{VK_NULL_HANDLE, shStorageView_, VK_IMAGE_LAYOUT_GENERAL};
        const VkWriteDescriptorSet writes[2] = {vk::imageWrite(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &source),
                                                vk::imageWrite(1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &target)};
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, shPipeline_);
        vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 2, writes);
        vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        vkCmdDispatch(cmd, 1, 1, 1);
    }
    // Wyniki -> odczyt w oświetleniu (deferred, forward, woda) i w compute.
    const vk::ImageBarrier toRead[2] = {
        {.image = envImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_GENERAL, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT},
        {.image = shImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_GENERAL, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT},
    };
    vk::imageBarriers(cmd, toRead, 2);
}

}  // namespace engine3d
