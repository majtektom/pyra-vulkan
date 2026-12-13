// renderer_ibl.cpp - odbicia otoczenia z prawdziwego nieba (IBL - image based lighting).
//
// Co kilka klatek (iblInterval_, domyślnie 30):
//   1. Przechwycenie: niebo (feature z drawsEnvironment - SkydomeRenderer, SkyboxRenderer) rysuje się 6 razy, raz na
//      ścianę sześcianu 128 x 128, do obrazu iblCaptureImage_ (6 warstw). Potem mipmapy blitami - źródło dla rozmycia.
//   2. Filtrowanie (compute, ibl/ibl_prefilter.slang): każdy poziom mip mapy otoczenia iblEnvImage_ to niebo rozmyte dla
//      innej chropowatości (0 - lustro, ostatni - 1). Pod horyzontem wstawiamy jasność ziemi (niebo nie ma terenu).
//   3. Światło otoczenia (compute mainSh): to samo niebo streszczone do 9 harmonik sferycznych (shared/sh9.slang) -
//      z nich shadeSurface liczy światło rozproszone dla kierunku normalnej (ENGINE_AMBIENT_SH=0 - stare dwie barwy).
//   4. Oświetlenie (environmentSpecular w surface_lighting.slang) czyta jedną próbkę: kierunek odbicia, poziom mip =
//      chropowatość * ostatni poziom - razy envBrdfApprox (ile odbija powierzchnia pod tym kątem).
// Mapa leży w bindingu 4 setu klatki (TextureCube) - deferred, forward i woda widzą ją bez zmian w swoich potokach.
#include "render/renderer_impl.h"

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
// obrazu). Ta sama tabela co cubeFaceDirection w assets/shaders/shared/cube_map.slang: kierunek = M + s * S + t * T.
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

// Obrazy przechwycenia i mapy otoczenia, sampler, potok filtrowania. Mapę od razu czyścimy na czarno i wpisujemy do
// bindingu 4 wszystkich setów klatki - shadery mogą ją czytać od pierwszej klatki (dopóki niebo jej nie wypełni,
// iblEnabled w UBO = 0 i shader używa przybliżenia).
void Renderer::RendererImpl::createIblResources() {
    if (const char* v = std::getenv("ENGINE_IBL")) iblEnabled_ = v[0] != '0';
    if (const char* v = std::getenv("ENGINE_IBL_INTENSITY")) iblIntensity_ = std::max(0.0f, static_cast<float>(std::atof(v)));
    if (const char* v = std::getenv("ENGINE_IBL_INTERVAL")) iblInterval_ = std::max(1, std::atoi(v));
    if (const char* v = std::getenv("ENGINE_AMBIENT_SH")) ambientShEnabled_ = v[0] != '0';
    VkDevice device = vulkanContext_->device();
    const VkFormat format = colorFormat();   // ten sam format HDR co scena - potoki nieba rysują do niego bez zmian

    iblCaptureImage_ = VulkanImage::create2D(vulkanContext_, kIblFaceSize, kIblFaceSize, kIblMipLevels, format,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
            VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        6, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT);
    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = iblCaptureImage_.handle();
    view.format = format;
    for (uint32_t face = 0; face < 6; ++face) {
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, face, 1};
        iblCaptureFaceViews_[face] = iblCaptureImage_.createView(view);
    }
    view.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, kIblMipLevels, 0, 6};
    iblCaptureCubeView_ = iblCaptureImage_.createView(view);

    const VkFormat depthFormat = swapchain_->depthFormat();
    iblDepthImage_ = VulkanImage::create2D(vulkanContext_, kIblFaceSize, kIblFaceSize, 1, depthFormat,
                                           VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    iblDepthView_ = iblDepthImage_.createView(VK_IMAGE_ASPECT_DEPTH_BIT);

    iblEnvImage_ = VulkanImage::create2D(vulkanContext_, kIblFaceSize, kIblFaceSize, kIblMipLevels, format,
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        6, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT);
    view.image = iblEnvImage_.handle();
    view.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, kIblMipLevels, 0, 6};
    iblEnvCubeView_ = iblEnvImage_.createView(view);
    for (uint32_t mip = 0; mip < kIblMipLevels; ++mip) {
        view.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;   // compute zapisuje 6 ścian jednego poziomu jako tablicę
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, 0, 6};
        iblEnvMipViews_[mip] = iblEnvImage_.createView(view);
    }

    // Sampler z liniowym przejściem między poziomami mip (chropowatość zmienia się płynnie) i bez ograniczenia maxLod.
    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerInfo.addressModeU = samplerInfo.addressModeV = samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.maxLod = static_cast<float>(kIblMipLevels);
    VkSampler sampler = VK_NULL_HANDLE;
    if (vkCreateSampler(device, &samplerInfo, nullptr, &sampler) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć samplera mapy otoczenia");
    }
    iblSampler_ = VulkanSampler(vulkanContext_, sampler);

    iblSetLayout_ = createIblPrefilterSetLayout(device);
    iblLayout_ = vk::createPipelineLayout(device, {iblSetLayout_}, sizeof(IblPrefilterPush), VK_SHADER_STAGE_COMPUTE_BIT,
                                          "ibl_prefilter");
    iblPrefilterPipeline_ = vk::createComputePipeline(device, iblLayout_,
                                                      "bin/assets/shaders/ibl/ibl_prefilter.comp.spv", "mainPrefilter");
    iblShPipeline_ = vk::createComputePipeline(device, iblLayout_, "bin/assets/shaders/ibl/ibl_sh.comp.spv", "mainSh");

    // Harmoniki sferyczne światła otoczenia: 9 pikseli, jeden na współczynnik. Format jak mapa otoczenia (rgba16f -
    // ten sam atrybut formatu zapisu w shaderze), jedna warstwa obrazu - shader pisze do niej jak do tablicy.
    iblShImage_ = VulkanImage::create2D(vulkanContext_, 9, 1, 1, VK_FORMAT_R16G16B16A16_SFLOAT,
                                        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                            VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    iblShImage_.setName("harmoniki sferyczne nieba");
    view.image = iblShImage_.handle();
    view.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    iblShStorageView_ = iblShImage_.createView(view);
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    iblShSampledView_ = iblShImage_.createView(view);

    // Mapa otoczenia: czarna i w układzie GENERAL (w nim żyje stale - zapis compute i odczyt w shaderach).
    VkCommandBuffer cmd = vk::beginOneTimeCommands(device, commandPool());
    vk::imageBarrier(cmd, {.image = iblEnvImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .dstStage = VK_PIPELINE_STAGE_2_CLEAR_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT});
    const VkClearColorValue black{};
    const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, kIblMipLevels, 0, 6};
    vkCmdClearColorImage(cmd, iblEnvImage_.handle(), VK_IMAGE_LAYOUT_GENERAL, &black, 1, &all);
    vk::imageBarrier(cmd, {.image = iblShImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .dstStage = VK_PIPELINE_STAGE_2_CLEAR_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT});
    const VkImageSubresourceRange shRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cmd, iblShImage_.handle(), VK_IMAGE_LAYOUT_GENERAL, &black, 1, &shRange);
    vk::imageBarrier(cmd, {.image = iblShImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .srcStage = VK_PIPELINE_STAGE_2_CLEAR_BIT, .srcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                           .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    vk::imageBarrier(cmd, {.image = iblEnvImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .srcStage = VK_PIPELINE_STAGE_2_CLEAR_BIT, .srcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                           .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    vk::endOneTimeCommands(device, commandPool(), graphicsQueue(), cmd);

    const VkDescriptorImageInfo envInfo{iblSampler_.handle(), iblEnvCubeView_, VK_IMAGE_LAYOUT_GENERAL};
    for (VkDescriptorSet set : descriptorSets_) {
        VkWriteDescriptorSet w{};
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = set;
        w.dstBinding = 4;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.descriptorCount = 1;
        w.pImageInfo = &envInfo;
        vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
    }
    // Harmoniki do tablicy bindless wszystkich klatek (shader czyta je Load - sampler nie ma znaczenia).
    const uint32_t shIndex = ensureBindlessIndex("ibl_ambient_sh");
    for (uint32_t f = 0; f < static_cast<uint32_t>(descriptorSets_.size()); ++f) {
        writeBindlessImage(f, shIndex, iblShSampledView_, iblSampler_.handle(), VK_IMAGE_LAYOUT_GENERAL);
    }
    iblFilled_ = false;
}

// Niszczy obrazy i potok IBL (renderer już poczekał na GPU w cleanup).
void Renderer::RendererImpl::destroyIblResources() {
    VkDevice device = vulkanContext_->device();
    iblCaptureImage_.reset();
    iblDepthImage_.reset();
    iblEnvImage_.reset();
    iblShImage_.reset();
    iblShStorageView_ = iblShSampledView_ = VK_NULL_HANDLE;
    if (iblShPipeline_) { vkDestroyPipeline(device, iblShPipeline_, nullptr); iblShPipeline_ = VK_NULL_HANDLE; }
    for (auto& v : iblCaptureFaceViews_) v = VK_NULL_HANDLE;
    for (auto& v : iblEnvMipViews_) v = VK_NULL_HANDLE;
    iblCaptureCubeView_ = iblEnvCubeView_ = iblDepthView_ = VK_NULL_HANDLE;
    iblSampler_.reset();
    if (iblPrefilterPipeline_) { vkDestroyPipeline(device, iblPrefilterPipeline_, nullptr); iblPrefilterPipeline_ = VK_NULL_HANDLE; }
    if (iblLayout_) { vkDestroyPipelineLayout(device, iblLayout_, nullptr); iblLayout_ = VK_NULL_HANDLE; }
    if (iblSetLayout_) { vkDestroyDescriptorSetLayout(device, iblSetLayout_, nullptr); iblSetLayout_ = VK_NULL_HANDLE; }
    iblFilled_ = false;
}

// Po cieniach, przed G-Bufferem (poza przebiegami rysowania). Co iblInterval_ klatek: niebo -> 6 ścian -> mipmapy ->
// rozmycie compute do mapy otoczenia. Bez nieba, które umie się przechwycić, mapa przestaje być używana.
void Renderer::RendererImpl::recordEnvironmentCapture(VkCommandBuffer cmd, const RenderView& view) {
    if (!iblEnabled_ || !iblPrefilterPipeline_) return;
    IRenderFeature* sky = nullptr;
    for (auto& feature : features_) {
        if (feature->isActive() && feature->drawsEnvironment()) {
            sky = feature.get();
            break;
        }
    }
    if (!sky) {
        iblFilled_ = false;
        return;
    }
    const uint64_t frame = iblFrameCounter_++;
    if (iblFilled_ && frame % static_cast<uint64_t>(std::max(iblInterval_, 1)) != 0) return;

    // 1. Ściany sześcianu. Poziom 0 przechwycenia jako cel rysowania (poprzednie odczyty compute już dawno skończone,
    //    ale bariera porządkuje je jawnie), głębokość czyszczona na 1 - niebo rysuje się "na samym końcu".
    const VkFormat depthFormat = swapchain_->depthFormat();
    const VkImageAspectFlags depthAspect =
        VK_IMAGE_ASPECT_DEPTH_BIT | (hasStencil(depthFormat) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
    const vk::ImageBarrier toDraw[2] = {
        {.image = iblCaptureImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
         .baseMip = 0, .mipCount = 1},
        {.image = iblDepthImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .newLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
         .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         .aspect = depthAspect},
    };
    vk::imageBarriers(cmd, toDraw, 2);

    const VkViewport viewport{0.0f, 0.0f, static_cast<float>(kIblFaceSize), static_cast<float>(kIblFaceSize), 0.0f, 1.0f};
    const VkRect2D scissor{{0, 0}, {kIblFaceSize, kIblFaceSize}};
    for (uint32_t face = 0; face < 6; ++face) {
        VkRenderingAttachmentInfo color{};
        color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        color.imageView = iblCaptureFaceViews_[face];
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingAttachmentInfo depth{};
        depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depth.imageView = iblDepthView_;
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
        sky->renderEnvironmentFace(cmd, currentFrame_, EnvironmentFace{face, cubeFaceViewProj(face), view.cameraPosition});
        vkCmdEndRendering(cmd);
    }

    // 2. Mipmapy przechwycenia (wszystkie 6 ścian naraz) - rozmycie czyta mniejsze poziomy dla szerokich stożków.
    vk::imageBarrier(cmd, {.image = iblCaptureImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                           .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_BLIT_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT,
                           .baseMip = 0, .mipCount = 1});
    vk::imageBarrier(cmd, {.image = iblCaptureImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                           .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
                           .dstStage = VK_PIPELINE_STAGE_2_BLIT_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                           .baseMip = 1, .mipCount = kIblMipLevels - 1});
    int32_t size = static_cast<int32_t>(kIblFaceSize);
    for (uint32_t mip = 1; mip < kIblMipLevels; ++mip) {
        VkImageBlit blit{};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 0, 6};
        blit.srcOffsets[1] = {size, size, 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, 6};
        blit.dstOffsets[1] = {size / 2, size / 2, 1};
        vkCmdBlitImage(cmd, iblCaptureImage_.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, iblCaptureImage_.handle(),
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        // Zapisany poziom staje się źródłem następnego blitu.
        vk::imageBarrier(cmd, {.image = iblCaptureImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               .srcStage = VK_PIPELINE_STAGE_2_BLIT_BIT, .srcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                               .dstStage = VK_PIPELINE_STAGE_2_BLIT_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT,
                               .baseMip = mip, .mipCount = 1});
        size /= 2;
    }
    // Całe przechwycenie -> odczyt w compute; mapa otoczenia: odczyty poprzednich klatek (fragmenty) przed zapisem.
    const vk::ImageBarrier toFilter[2] = {
        {.image = iblCaptureImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
         .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_BLIT_BIT, .srcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT},
        {.image = iblEnvImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_GENERAL, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         .srcAccess = VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT},
    };
    vk::imageBarriers(cmd, toFilter, 2);

    // 3. Rozmycie dla kolejnych chropowatości. Ziemia w odbiciu: albedo ok. 0,18 w barwie gruntu (ambientGroundColor),
    //    oświetlona słońcem (pierwsze światło kierunkowe, z wysokością nad horyzontem) i otoczeniem z nieba.
    IblPrefilterPush push{};
    {
        float sun[3] = {0.0f, 0.0f, 0.0f};
        for (uint32_t i = 0; i < std::min(storedLightCount_, static_cast<uint32_t>(kMaxLights)); ++i) {
            const LightData& light = storedLights_[i];
            if (static_cast<int>(light.direction[3]) != 1) continue;
            const float up = std::max(light.direction[1], 0.0f);   // jak w shaderze: kierunek DO słońca
            for (int c = 0; c < 3; ++c) sun[c] = light.color[c] * light.color[3] * up;
            break;
        }
        const float groundMax = std::max({ambientGroundColor_[0], ambientGroundColor_[1], ambientGroundColor_[2], 1e-4f});
        for (int c = 0; c < 3; ++c) {
            const float tint = std::clamp(ambientGroundColor_[c] / groundMax, 0.2f, 1.0f);
            push.groundColor[c] = 0.18f * tint * (sun[c] + ambientColor_[c] * ambientStrength_);
        }
    }
    push.sourceSize = static_cast<float>(kIblFaceSize);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, iblPrefilterPipeline_);
    const VkDescriptorImageInfo source{iblSampler_.handle(), iblCaptureCubeView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    for (uint32_t mip = 0; mip < kIblMipLevels; ++mip) {
        const VkDescriptorImageInfo target{VK_NULL_HANDLE, iblEnvMipViews_[mip], VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet writes[2]{};
        for (int i = 0; i < 2; ++i) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstBinding = static_cast<uint32_t>(i);
            writes[i].descriptorCount = 1;
        }
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[0].pImageInfo = &source;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[1].pImageInfo = &target;
        vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, iblLayout_, 0, 2, writes);
        push.faceSize = std::max(kIblFaceSize >> mip, 1u);
        push.roughness = static_cast<float>(mip) / static_cast<float>(kIblMipLevels - 1);
        push.sampleCount = mip == 0 ? 1u : 64u;
        vkCmdPushConstants(cmd, iblLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        const uint32_t groups = (push.faceSize + 7) / 8;
        vkCmdDispatch(cmd, groups, groups, 6);
    }
    // 4. Światło otoczenia: niebo (z ziemią pod horyzontem, jak w odbiciach) streszczone do 9 harmonik sferycznych.
    //    Jedna grupa wątków; obraz harmonik czytały poprzednie klatki - bariera przed zapisem.
    vk::imageBarrier(cmd, {.image = iblShImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                           .srcAccess = VK_ACCESS_2_NONE,
                           .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                           .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT});
    {
        const VkDescriptorImageInfo target{VK_NULL_HANDLE, iblShStorageView_, VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet writes[2]{};
        for (int i = 0; i < 2; ++i) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstBinding = static_cast<uint32_t>(i);
            writes[i].descriptorCount = 1;
        }
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[0].pImageInfo = &source;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[1].pImageInfo = &target;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, iblShPipeline_);
        vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, iblLayout_, 0, 2, writes);
        vkCmdPushConstants(cmd, iblLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        vkCmdDispatch(cmd, 1, 1, 1);
    }
    // Wyniki -> odczyt w oświetleniu (deferred, forward, woda) i w compute.
    const vk::ImageBarrier toRead[2] = {
        {.image = iblEnvImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_GENERAL, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT},
        {.image = iblShImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_GENERAL, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT},
    };
    vk::imageBarriers(cmd, toRead, 2);
    iblFilled_ = true;
}

// Publiczne API: włączenie odbić z mapy otoczenia, ich jasność i co ile klatek odświeżać mapę (pora dnia, chmury).
void Renderer::setImageBasedLighting(bool enabled, float intensity, int updateInterval) {
    impl_->setImageBasedLighting(enabled, intensity, updateInterval);
}
// Czy w tej klatce oświetlenie używa mapy otoczenia (włączone i niebo choć raz ją wypełniło).
bool Renderer::imageBasedLightingActive() const { return impl_->iblActive(); }

} // namespace engine3d
