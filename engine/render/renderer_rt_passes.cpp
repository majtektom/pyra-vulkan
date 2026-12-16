// renderer_rt_passes.cpp - przebiegi śledzenia promieni po G-Bufferze (BVH sceny: renderer_raytracing.cpp).
//
//   cienie RT     (rt/rt_shadows.slang):  maska widoczności świateł piksela - deferred używa jej zamiast map cieni,
//   oświetlenie RT (rt/rt_gi.slang + rt/rt_gi_denoise.slang): jeden promień na piksel w połowie rozdzielczości ->
//                  światło z jego kierunku -> średnia w czasie -> 4 rozmycia à-trous; deferred używa wyniku zamiast
//                  światła otoczenia (ambientLight x GTAO),
//   odbicia RT    (rt/rt_reflect.slang + rt/rt_reflect_denoise.slang): promień w kierunku odbicia (rozrzut GGX) ->
//                  średnia w czasie z przycięciem historii -> 2 rozmycia; deferred używa wyniku zamiast mapy nieba.
// Obrazy RT są wspólne dla wszystkich klatek w locie (kolejka wykonuje klatki po kolei) - bariery pamięci między
// krokami porządkują zapis i odczyt, także względem poprzedniej klatki (deferred czytał ten sam obraz).
#include "render/renderer_impl.h"

namespace engine3d {

namespace {

// Opis obrazu dla push descriptors (binding, rodzaj deskryptora, widok i układ obrazu).
VkWriteDescriptorSet imageDescriptor(uint32_t binding, VkDescriptorType type, const VkDescriptorImageInfo* info) {
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstBinding = binding;
    w.descriptorType = type;
    w.descriptorCount = 1;
    w.pImageInfo = info;
    return w;
}
// Opis bufora danych (storage buffer) dla push descriptors.
VkWriteDescriptorSet bufferDescriptor(uint32_t binding, const VkDescriptorBufferInfo* info) {
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstBinding = binding;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w.descriptorCount = 1;
    w.pBufferInfo = info;
    return w;
}
// Opis struktury przyspieszającej sceny (TLAS) dla push descriptors - uchwyt w strukturze pNext.
VkWriteDescriptorSet tlasDescriptor(uint32_t binding, const VkWriteDescriptorSetAccelerationStructureKHR* as) {
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.pNext = as;
    w.dstBinding = binding;
    w.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    w.descriptorCount = 1;
    return w;
}

// Zapis compute z poprzednich kroków (i poprzedniej klatki) widoczny dla odczytu i nowego zapisu w compute.
void computeToCompute(VkCommandBuffer cmd) {
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                      VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                      VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                          VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
}

constexpr VkFormat kRtShadowFormat = VK_FORMAT_R32G32B32A32_SFLOAT;   // maska świateł (bity w liczbach float)
constexpr VkFormat kRtColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;    // światło, trafienia
constexpr VkFormat kRtGeometryFormat = VK_FORMAT_R32G32B32A32_SFLOAT; // normalna + głębokość (32 bity - porównania głębokości)

}  // namespace

// Obrazy RT w rozmiarze ekranu (maska cieni) i połowy ekranu (oświetlenie) - tworzone razem z G-Bufferem.
void Renderer::RendererImpl::createRayTracingImages() {
    if (!rtPipelinesReady_) return;
    const VkExtent2D ext = swapchain_->extent();
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    auto make = [&](VulkanImage& image, VkImageView& view, uint32_t w, uint32_t h, VkFormat format, const char* name) {
        image = VulkanImage::create2D(vulkanContext_, w, h, 1, format, usage);
        view = image.createView(VK_IMAGE_ASPECT_COLOR_BIT);
        image.setName(name);
    };
    make(rtShadowImage_, rtShadowView_, ext.width, ext.height, kRtShadowFormat, "RT maska cieni");
    make(rtShadowWindowImage_, rtShadowWindowView_, ext.width, ext.height, VK_FORMAT_R32G32B32A32_SFLOAT, "RT półcień");
    make(rtShadowBlurImage_, rtShadowBlurView_, ext.width, ext.height, VK_FORMAT_R32G32B32A32_SFLOAT, "RT półcień: rozmycie");
    make(rtShadowTileImage_, rtShadowTileView_, (ext.width + 7) / 8, (ext.height + 7) / 8, VK_FORMAT_R32_SFLOAT,
         "RT półcień: kafelki");
    make(rtShadowOccluderImage_, rtShadowOccluderView_, ext.width, ext.height, VK_FORMAT_R16G16_SFLOAT,
         "RT cienie: przeszkoda");
    make(rtShadowRadiusImage_, rtShadowRadiusView_, ext.width, ext.height, VK_FORMAT_R16_SFLOAT,
         "RT półcień: promień rozmycia");
    rtGiWidth_ = std::max(1u, (ext.width + 1) / 2);
    rtGiHeight_ = std::max(1u, (ext.height + 1) / 2);
    const char* hitNames[3] = {"RT trafienia: barwa", "RT trafienia: normalna", "RT trafienia: świecenie"};
    for (int i = 0; i < 3; ++i) make(rtHitImages_[i], rtHitViews_[i], rtGiWidth_, rtGiHeight_, kRtColorFormat, hitNames[i]);
    for (int i = 0; i < 2; ++i) {
        make(rtGeometryImages_[i], rtGeometryViews_[i], rtGiWidth_, rtGiHeight_, kRtGeometryFormat, "RT geometria");
        make(rtHistoryImages_[i], rtHistoryViews_[i], rtGiWidth_, rtGiHeight_, kRtColorFormat, "RT historia");
    }
    make(rtRadianceImage_, rtRadianceView_, rtGiWidth_, rtGiHeight_, kRtColorFormat, "RT światło promieni");
    for (int i = 0; i < 3; ++i) make(rtFilterImages_[i], rtFilterViews_[i], rtGiWidth_, rtGiHeight_, kRtColorFormat, "RT rozmycie");
    make(rtReflectRawImage_, rtReflectRawView_, rtGiWidth_, rtGiHeight_, kRtColorFormat, "RT odbicia: promienie");
    for (int i = 0; i < 2; ++i) {
        make(rtReflectGeometryImages_[i], rtReflectGeometryViews_[i], rtGiWidth_, rtGiHeight_, kRtGeometryFormat,
             "RT odbicia: geometria");
        make(rtReflectHistoryImages_[i], rtReflectHistoryViews_[i], rtGiWidth_, rtGiHeight_, kRtColorFormat,
             "RT odbicia: historia");
        make(rtReflectFilterImages_[i], rtReflectFilterViews_[i], rtGiWidth_, rtGiHeight_, kRtColorFormat,
             "RT odbicia: rozmycie");
    }
    rtImagesFresh_ = true;
    rtGiHistoryValid_ = false;
    rtReflectHistoryValid_ = false;
}

// Zwolnienie obrazów RT (zmiana rozmiaru okna, zamknięcie).
void Renderer::RendererImpl::destroyRayTracingImages() {
    rtShadowImage_.reset();
    rtShadowView_ = VK_NULL_HANDLE;
    rtShadowWindowImage_.reset();
    rtShadowWindowView_ = VK_NULL_HANDLE;
    rtShadowBlurImage_.reset();
    rtShadowBlurView_ = VK_NULL_HANDLE;
    rtShadowTileImage_.reset();
    rtShadowTileView_ = VK_NULL_HANDLE;
    rtShadowOccluderImage_.reset();
    rtShadowOccluderView_ = VK_NULL_HANDLE;
    rtShadowRadiusImage_.reset();
    rtShadowRadiusView_ = VK_NULL_HANDLE;
    rtRadianceImage_.reset();
    rtRadianceView_ = VK_NULL_HANDLE;
    for (int i = 0; i < 3; ++i) {
        rtHitImages_[i].reset();
        rtHitViews_[i] = VK_NULL_HANDLE;
        rtFilterImages_[i].reset();
        rtFilterViews_[i] = VK_NULL_HANDLE;
    }
    for (int i = 0; i < 2; ++i) {
        rtGeometryImages_[i].reset();
        rtGeometryViews_[i] = VK_NULL_HANDLE;
        rtHistoryImages_[i].reset();
        rtHistoryViews_[i] = VK_NULL_HANDLE;
        rtReflectGeometryImages_[i].reset();
        rtReflectGeometryViews_[i] = VK_NULL_HANDLE;
        rtReflectHistoryImages_[i].reset();
        rtReflectHistoryViews_[i] = VK_NULL_HANDLE;
        rtReflectFilterImages_[i].reset();
        rtReflectFilterViews_[i] = VK_NULL_HANDLE;
    }
    rtReflectRawImage_.reset();
    rtReflectRawView_ = VK_NULL_HANDLE;
    rtGiHistoryValid_ = false;
    rtReflectHistoryValid_ = false;
}

// Parametry przebiegu RT (rt/rt_push_common.slang): rozmiary, numer klatki, historia oświetlenia, zasięg promieni.
void Renderer::RendererImpl::fillRtPush(RtPush& push, uint32_t outWidth, uint32_t outHeight) const {
    std::memcpy(push.prevViewProj, rtPrevViewProj_.values.data(), sizeof(push.prevViewProj));
    push.outWidth = outWidth;
    push.outHeight = outHeight;
    push.fullWidth = swapchain_->extent().width;
    push.fullHeight = swapchain_->extent().height;
    push.frame = static_cast<uint32_t>(rtFrameCounter_);
    push.filterStep = 1;
    push.historyValid = rtGiHistoryValid_ ? 1u : 0u;
    push.maxHistory = 32.0f;
    // Światło nieba na trafionej powierzchni: promień ma tylko jedno odbicie, więc nie wiemy, ile nieba ten punkt
    // naprawdę widzi (w pokoju - mało, na łące - całe). Pełne niebo (1) rozjaśniałoby wnętrza, zero - przyciemniało
    // otwarte miejsca; połowa to zgrubne "średnio zasłonięte" (jak AO punktu trafienia). ENGINE_RT_HIT_SKY - strojenie.
    static const float hitSky = [] {
        const char* v = std::getenv("ENGINE_RT_HIT_SKY");
        return v ? std::clamp(static_cast<float>(std::atof(v)), 0.0f, 1.0f) : 0.5f;
    }();
    push.hitSkyScale = hitSky;
    // Zasięg promienia: cień może rzucić góra daleko za daleką płaszczyzną kamery.
    push.rayLength = std::max(frameUbo_.clusterFar * 2.0f, 2000.0f);
    push.softShadows = rtSoftShadows_ ? 1.0f : 0.0f;
}

// Pierwsze użycie obrazów RT po utworzeniu: z UNDEFINED do GENERAL (zapis i odczyt w compute, odczyt w deferred).
// Woła go pierwszy przebieg RT klatki (cienie albo oświetlenie - każdy może być wyłączony).
void Renderer::RendererImpl::prepareRayTracingImages(VkCommandBuffer cmd) {
    if (!rtImagesFresh_) return;
    VulkanImage* all[] = {&rtShadowImage_, &rtShadowWindowImage_, &rtShadowBlurImage_, &rtShadowTileImage_,
                          &rtShadowOccluderImage_, &rtShadowRadiusImage_,
                          &rtHitImages_[0],
                          &rtHitImages_[1], &rtHitImages_[2], &rtGeometryImages_[0],
                          &rtGeometryImages_[1], &rtRadianceImage_, &rtHistoryImages_[0], &rtHistoryImages_[1],
                          &rtFilterImages_[0], &rtFilterImages_[1], &rtFilterImages_[2], &rtReflectRawImage_,
                          &rtReflectGeometryImages_[0], &rtReflectGeometryImages_[1], &rtReflectHistoryImages_[0],
                          &rtReflectHistoryImages_[1], &rtReflectFilterImages_[0], &rtReflectFilterImages_[1]};
    for (VulkanImage* image : all) {
        vk::imageBarrier(cmd, {.image = image->handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                               .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcStage = VK_PIPELINE_STAGE_2_NONE,
                               .srcAccess = VK_ACCESS_2_NONE, .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                               .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT});
    }
    rtImagesFresh_ = false;
    rtGiHistoryValid_ = false;
    rtReflectHistoryValid_ = false;
}

// Maska cieni RT (pełna rozdzielczość) - deferred czyta ją zamiast map cieni (rt_lighting.slang).
void Renderer::RendererImpl::recordRayTracedShadows(VkCommandBuffer cmd) {
    if (!rtShadowsActive() || !rtSceneBuilt_ || !rtShadowView_) return;
    const int f = currentFrame_;
    prepareRayTracingImages(cmd);
    RtPush push{};
    fillRtPush(push, swapchain_->extent().width, swapchain_->extent().height);

    VkWriteDescriptorSetAccelerationStructureKHR asInfo{};
    asInfo.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
    asInfo.accelerationStructureCount = 1;
    asInfo.pAccelerationStructures = &rtTlas_[f].handle;
    const VkDescriptorBufferInfo instances{rtInstanceData_[f]->handle(), 0, VK_WHOLE_SIZE};
    const VkDescriptorImageInfo normal{VK_NULL_HANDLE, gbufferViews_[1][f], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo depth{VK_NULL_HANDLE, gbufferViews_[3][f], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo out{VK_NULL_HANDLE, rtShadowView_, VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo window{VK_NULL_HANDLE, rtShadowWindowView_, VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo blur{VK_NULL_HANDLE, rtShadowBlurView_, VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo tiles{VK_NULL_HANDLE, rtShadowTileView_, VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo occluder{VK_NULL_HANDLE, rtShadowOccluderView_, VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo radius{VK_NULL_HANDLE, rtShadowRadiusView_, VK_IMAGE_LAYOUT_GENERAL};
    const VkWriteDescriptorSet writes[10] = {
        tlasDescriptor(0, &asInfo), bufferDescriptor(1, &instances),
        imageDescriptor(2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &normal),
        imageDescriptor(3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &depth),
        imageDescriptor(4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &out),
        imageDescriptor(5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &window),
        imageDescriptor(6, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &blur),
        imageDescriptor(7, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &tiles),
        imageDescriptor(8, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &occluder),
        imageDescriptor(9, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &radius)};

    computeToCompute(cmd);   // maskę czytał deferred poprzedniej klatki
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtShadowPipeline_);
    VkDescriptorSet frameSet = descriptorSets_[f];
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtTraceLayout_, 0, 1, &frameSet, 0, nullptr);
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtTraceLayout_, 1, 10, writes);
    vkCmdPushConstants(cmd, rtTraceLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vkCmdDispatch(cmd, (push.outWidth + 7) / 8, (push.outHeight + 7) / 8, 1);
    if (rtSoftShadows_) {
        // Miękkie cienie: drugi krok czyta maski sąsiadów (zapisane wyżej) i liczy półcień świateł piksela.
        auto timing = gpuProfiler_->scope(cmd, currentFrame_, "RT: półcień");
        vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                          VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtShadowWindowPipeline_);
        vkCmdDispatch(cmd, (push.outWidth + 7) / 8, (push.outHeight + 7) / 8, 1);
        // Rozmycie półcienia (promień 1-5 px wg szerokości półcienia; wygładza 16 poziomów okna 4 x 4) - wynik czyta deferred.
        auto blurTiming = gpuProfiler_->scope(cmd, currentFrame_, "RT: rozmycie półcienia");
        vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                          VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtShadowBlurPipeline_);
        vkCmdDispatch(cmd, (push.outWidth + 7) / 8, (push.outHeight + 7) / 8, 1);
        writeBindlessImage(f, ensureBindlessIndex("rt_shadow_window"), rtShadowBlurView_, rtPointSampler_.handle(),
                           VK_IMAGE_LAYOUT_GENERAL);
    }
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    writeBindlessImage(f, ensureBindlessIndex("rt_shadows"), rtShadowView_, rtPointSampler_.handle(), VK_IMAGE_LAYOUT_GENERAL);
}

// Oświetlenie RT: promienie -> światło -> średnia w czasie -> rozmycie; wynik w bindless "rt_lighting".
void Renderer::RendererImpl::recordRayTracedLighting(VkCommandBuffer cmd) {
    if (!rtLightingActive() || !rtSceneBuilt_ || !rtRadianceView_) return;
    const int f = currentFrame_;
    prepareRayTracingImages(cmd);
    const uint32_t cur = static_cast<uint32_t>(rtFrameCounter_ & 1u);
    const uint32_t prev = cur ^ 1u;
    const uint32_t groupsX = (rtGiWidth_ + 7) / 8, groupsY = (rtGiHeight_ + 7) / 8;
    VkDescriptorSet frameSet = descriptorSets_[f];

    RtPush push{};
    fillRtPush(push, rtGiWidth_, rtGiHeight_);
    // 1. Promienie: co trafił promień z każdego piksela (ray query).
    {
        VkWriteDescriptorSetAccelerationStructureKHR asInfo{};
        asInfo.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
        asInfo.accelerationStructureCount = 1;
        asInfo.pAccelerationStructures = &rtTlas_[f].handle;
        const VkDescriptorBufferInfo instances{rtInstanceData_[f]->handle(), 0, VK_WHOLE_SIZE};
        const VkDescriptorImageInfo normal{VK_NULL_HANDLE, gbufferViews_[1][f], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo depth{VK_NULL_HANDLE, gbufferViews_[3][f], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo hits[3] = {{VK_NULL_HANDLE, rtHitViews_[0], VK_IMAGE_LAYOUT_GENERAL},
                                               {VK_NULL_HANDLE, rtHitViews_[1], VK_IMAGE_LAYOUT_GENERAL},
                                               {VK_NULL_HANDLE, rtHitViews_[2], VK_IMAGE_LAYOUT_GENERAL}};
        const VkDescriptorImageInfo geometry{VK_NULL_HANDLE, rtGeometryViews_[cur], VK_IMAGE_LAYOUT_GENERAL};
        const VkWriteDescriptorSet writes[8] = {
            tlasDescriptor(0, &asInfo), bufferDescriptor(1, &instances),
            imageDescriptor(2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &normal),
            imageDescriptor(3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &depth),
            imageDescriptor(4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &hits[0]),
            imageDescriptor(5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &hits[1]),
            imageDescriptor(6, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &hits[2]),
            imageDescriptor(7, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &geometry)};
        computeToCompute(cmd);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtGiTracePipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtTraceLayout_, 0, 1, &frameSet, 0, nullptr);
        vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtTraceLayout_, 1, 8, writes);
        vkCmdPushConstants(cmd, rtTraceLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        vkCmdDispatch(cmd, groupsX, groupsY, 1);
    }

    // Kroki odszumiania (rt_gi_denoise.slang) - te same push constants.
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtGiShadePipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtGiLayout_, 0, 1, &frameSet, 0, nullptr);
    // Jeden krok odszumiania: obrazy do odczytu (binding -> widok) i obraz do zapisu.
    auto runGi = [&](VkPipeline pipeline, std::initializer_list<std::pair<uint32_t, VkImageView>> reads,
                     uint32_t outBinding, VkImageView out) {
        std::vector<VkDescriptorImageInfo> infos;
        infos.reserve(reads.size() + 1);
        std::vector<VkWriteDescriptorSet> writes;
        for (const auto& [binding, imageView] : reads) {
            infos.push_back({VK_NULL_HANDLE, imageView, VK_IMAGE_LAYOUT_GENERAL});
            writes.push_back(imageDescriptor(binding, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &infos.back()));
        }
        infos.push_back({VK_NULL_HANDLE, out, VK_IMAGE_LAYOUT_GENERAL});
        writes.push_back(imageDescriptor(outBinding, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &infos.back()));
        computeToCompute(cmd);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtGiLayout_, 1, static_cast<uint32_t>(writes.size()),
                              writes.data());
        vkCmdPushConstants(cmd, rtGiLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        vkCmdDispatch(cmd, groupsX, groupsY, 1);
    };
    // 2. Światło z kierunku promienia.
    runGi(rtGiShadePipeline_, {{0, rtHitViews_[0]}, {1, rtHitViews_[1]}, {2, rtHitViews_[2]}}, 3, rtRadianceView_);
    // 3. Średnia w czasie (poprzednia klatka: geometria i historia z drugiego obrazu pary).
    runGi(rtGiTemporalPipeline_, {{4, rtGeometryViews_[cur]}, {5, rtGeometryViews_[prev]}, {6, rtRadianceView_},
                                  {7, rtHistoryViews_[prev]}}, 8, rtHistoryViews_[cur]);
    // 4. Rozmycie à-trous: odstęp 1, 2, 4, 8 (zasięg ok. 60 pikseli obrazu GI - plamy szumu od rzadkich trafień
    // w małe źródła światła, jak okno czy lampa, są duże) - historia -> pośrednie na zmianę -> wynik. Piąty przebieg
    // (odstęp 16) prawie nic nie poprawiał, a kosztował ok. 0,1 ms (rzadkie odczyty gorzej trafiają w pamięć podręczną).
    constexpr uint32_t kFilterPasses = 4;
    VkImageView source = rtHistoryViews_[cur];
    for (uint32_t i = 0; i < kFilterPasses; ++i) {
        push.filterStep = 1u << i;
        const VkImageView target = i + 1 == kFilterPasses ? rtFilterViews_[2] : rtFilterViews_[i % 2];
        runGi(rtGiFilterPipeline_, {{4, rtGeometryViews_[cur]}, {6, source}}, 8, target);
        source = target;
    }
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    writeBindlessImage(f, ensureBindlessIndex("rt_lighting"), rtFilterViews_[2], rtLinearSampler_.handle(),
                       VK_IMAGE_LAYOUT_GENERAL);
    rtGiHistoryValid_ = true;   // rtPrevViewProj_ ustawia renderer_core.cpp po wszystkich przebiegach RT
}

// Odbicia RT: promienie odbicia -> średnia w czasie -> 2 rozmycia; wynik w bindless "rt_reflections" (deferred,
// environmentSpecular). Obrazy geometrii i historii na zmianę (bieżąca / poprzednia klatka), jak w oświetleniu RT.
void Renderer::RendererImpl::recordRayTracedReflections(VkCommandBuffer cmd) {
    if (!rtReflectionsActive() || !rtSceneBuilt_ || !rtReflectRawView_) return;
    const int f = currentFrame_;
    prepareRayTracingImages(cmd);
    const uint32_t cur = static_cast<uint32_t>(rtFrameCounter_ & 1u);
    const uint32_t prev = cur ^ 1u;
    const uint32_t groupsX = (rtGiWidth_ + 7) / 8, groupsY = (rtGiHeight_ + 7) / 8;
    VkDescriptorSet frameSet = descriptorSets_[f];

    RtPush push{};
    fillRtPush(push, rtGiWidth_, rtGiHeight_);
    push.historyValid = rtReflectHistoryValid_ ? 1u : 0u;
    // 1. Promienie odbicia (ray query) - te same zasoby co promienie oświetlenia RT.
    {
        VkWriteDescriptorSetAccelerationStructureKHR asInfo{};
        asInfo.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
        asInfo.accelerationStructureCount = 1;
        asInfo.pAccelerationStructures = &rtTlas_[f].handle;
        const VkDescriptorBufferInfo instances{rtInstanceData_[f]->handle(), 0, VK_WHOLE_SIZE};
        const VkDescriptorImageInfo normal{VK_NULL_HANDLE, gbufferViews_[1][f], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo depth{VK_NULL_HANDLE, gbufferViews_[3][f], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo raw{VK_NULL_HANDLE, rtReflectRawView_, VK_IMAGE_LAYOUT_GENERAL};
        const VkDescriptorImageInfo geometry{VK_NULL_HANDLE, rtReflectGeometryViews_[cur], VK_IMAGE_LAYOUT_GENERAL};
        const VkWriteDescriptorSet writes[6] = {
            tlasDescriptor(0, &asInfo), bufferDescriptor(1, &instances),
            imageDescriptor(2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &normal),
            imageDescriptor(3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &depth),
            imageDescriptor(4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &raw),
            imageDescriptor(5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &geometry)};
        computeToCompute(cmd);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtReflectPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtTraceLayout_, 0, 1, &frameSet, 0, nullptr);
        vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtTraceLayout_, 1, 6, writes);
        vkCmdPushConstants(cmd, rtTraceLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        vkCmdDispatch(cmd, groupsX, groupsY, 1);
    }

    // Kroki odszumiania (rt_reflect_denoise.slang): obrazy do odczytu (binding -> widok) i obraz do zapisu (binding 8).
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtGiLayout_, 0, 1, &frameSet, 0, nullptr);
    auto run = [&](VkPipeline pipeline, std::initializer_list<std::pair<uint32_t, VkImageView>> reads, VkImageView out) {
        std::vector<VkDescriptorImageInfo> infos;
        infos.reserve(reads.size() + 1);
        std::vector<VkWriteDescriptorSet> writes;
        for (const auto& [binding, imageView] : reads) {
            infos.push_back({VK_NULL_HANDLE, imageView, VK_IMAGE_LAYOUT_GENERAL});
            writes.push_back(imageDescriptor(binding, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &infos.back()));
        }
        infos.push_back({VK_NULL_HANDLE, out, VK_IMAGE_LAYOUT_GENERAL});
        writes.push_back(imageDescriptor(8, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &infos.back()));
        computeToCompute(cmd);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtGiLayout_, 1, static_cast<uint32_t>(writes.size()),
                              writes.data());
        vkCmdPushConstants(cmd, rtGiLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
        vkCmdDispatch(cmd, groupsX, groupsY, 1);
    };
    // 2. Średnia w czasie (poprzednia klatka: geometria i historia z drugiego obrazu pary).
    run(rtReflectTemporalPipeline_, {{4, rtReflectGeometryViews_[cur]}, {5, rtReflectGeometryViews_[prev]},
                                     {6, rtReflectRawView_}, {7, rtReflectHistoryViews_[prev]}},
        rtReflectHistoryViews_[cur]);
    // 3. Rozmycie: odstęp 1, potem 2; ostatni przebieg zapisuje wynik przemnożony przez wagę (pad0 = 1).
    push.filterStep = 1;
    push.pad0 = 0;
    run(rtReflectFilterPipeline_, {{0, rtReflectRawView_}, {4, rtReflectGeometryViews_[cur]}, {6, rtReflectHistoryViews_[cur]}},
        rtReflectFilterViews_[0]);
    push.filterStep = 2;
    push.pad0 = 1;
    run(rtReflectFilterPipeline_, {{0, rtReflectRawView_}, {4, rtReflectGeometryViews_[cur]}, {6, rtReflectFilterViews_[0]}},
        rtReflectFilterViews_[1]);
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    writeBindlessImage(f, ensureBindlessIndex("rt_reflections"), rtReflectFilterViews_[1], rtLinearSampler_.handle(),
                       VK_IMAGE_LAYOUT_GENERAL);
    rtReflectHistoryValid_ = true;
}

}  // namespace engine3d
