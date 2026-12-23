// ray_tracer.cpp - podsystem RT: potoki, obrazy wyników, przełączniki i wspólne parametry przebiegów.
// BVH sceny: ray_tracer_scene.cpp, przebiegi: ray_tracer_passes.cpp, połączenie z rendererem: renderer_raytracing.cpp.
#include "render/ray_tracer.h"

#include "core/env.h"
#include "core/logger.h"
#include "render/descriptor_layouts.h"
#include "render/pipeline_builder.h"
#include "render/vulkan_util.h"
#include "render/shader_path.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <string>

namespace engine3d {

namespace {
constexpr VkFormat kShadowFormat = VK_FORMAT_R32G32B32A32_SFLOAT;    // maska świateł (bity w liczbach float)
constexpr VkFormat kPenumbraFormat = VK_FORMAT_R32G32B32A32_SFLOAT;  // półcień do 4 świateł (rt_shadow_encoding.slang)
constexpr VkFormat kColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;     // światło, trafienia
constexpr VkFormat kGeometryFormat = VK_FORMAT_R16G16B16A16_SFLOAT;  // normalna + głębokość: filtry czytają
// ją po kilkanaście razy na piksel (pół przepustowości wersji 32-bitowej), a błąd głębokości 0,05% jest dużo mniejszy
// od ich tolerancji (2-5%)

// Rozmiar obrazu RT względem ekranu.
enum class TargetSize { Full, Half, Tiles8 };
}  // namespace

// Opis grupy obrazów RT: od numeru first, count kolejnych obrazów tego samego rozmiaru i formatu.
struct RayTracer::TargetSpec {
    TargetId first;
    uint32_t count;
    TargetSize size;
    VkFormat format;
    const char* name;
};

// Wszystkie obrazy RT w kolejności numerów - tworzenie, przejście układów i zwalnianie idą po tej tabeli i po
// targets_, więc nowy obraz to numer w TargetId + wiersz tutaj (static_assert w createImages pilnuje, że niczego nie brakuje).
constexpr RayTracer::TargetSpec RayTracer::kTargetSpecs[] = {
    {kShadowMask, 1, TargetSize::Full, kShadowFormat, "RT maska cieni"},
    {kShadowWindow, 1, TargetSize::Full, kPenumbraFormat, "RT półcień"},
    {kShadowBlur, 1, TargetSize::Full, kPenumbraFormat, "RT półcień: rozmycie"},
    {kShadowTiles, 1, TargetSize::Tiles8, VK_FORMAT_R32_SFLOAT, "RT półcień: kafelki"},
    {kShadowOccluder, 1, TargetSize::Full, VK_FORMAT_R16G16_SFLOAT, "RT cienie: przeszkoda"},
    {kShadowRadius, 1, TargetSize::Full, VK_FORMAT_R16_SFLOAT, "RT półcień: promień rozmycia"},
    {kHits, 1, TargetSize::Half, kColorFormat, "RT trafienia: barwa"},
    {TargetId(kHits + 1), 1, TargetSize::Half, kColorFormat, "RT trafienia: normalna"},
    {TargetId(kHits + 2), 1, TargetSize::Half, kColorFormat, "RT trafienia: świecenie"},
    {kGeometry, 2, TargetSize::Half, kGeometryFormat, "RT geometria"},
    {kRadiance, 1, TargetSize::Half, kColorFormat, "RT światło promieni"},
    {kHistory, 2, TargetSize::Half, kColorFormat, "RT historia"},
    {kFilter, 3, TargetSize::Half, kColorFormat, "RT rozmycie"},
    {kReflectRaw, 1, TargetSize::Half, kColorFormat, "RT odbicia: promienie"},
    {kReflectGeometry, 2, TargetSize::Half, kGeometryFormat, "RT odbicia: geometria"},
    {kReflectHistory, 2, TargetSize::Half, kColorFormat, "RT odbicia: historia"},
    {kReflectFilter, 2, TargetSize::Half, kColorFormat, "RT odbicia: rozmycie"},
};


// Obraz do zapisu w compute i odczytu w deferred, z widokiem i nazwą w RenderDoc.
void RayTracer::Target::create(const std::shared_ptr<VulkanContext>& context, uint32_t width, uint32_t height,
                               VkFormat format, const char* name) {
    // Nadpisanie istniejącego obrazu zwolniłoby go od razu, bez czekania na GPU - błąd wywołującego (createImages
    // tylko po destroyImages). W Debug zatrzymuje program, w Release zostawia stary obraz i pisze błąd do logu.
    assert(!image.handle() && "Target::create na istniejącym obrazie - najpierw destroyImages (po pracy GPU)");
    if (image.handle()) {
        LOG_ERROR("RayTracer: obraz '{}' już istnieje - pominięte (najpierw destroyImages)", name);
        return;
    }
    image = VulkanImage::create2D(context, width, height, 1, format,
                                  VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    view = image.createView(VK_IMAGE_ASPECT_COLOR_BIT);
    image.setName(name);
}

// Zwolnienie obrazu (widok znika razem z nim).
void RayTracer::Target::reset() {
    image.reset();
    view = VK_NULL_HANDLE;
}

// Potoki RT (raz przy starcie). Bez RT w karcie (albo ENGINE_RAYTRACING=0) nic nie tworzy - przełączniki w panelu
// są wtedy nieaktywne. ENGINE_RT_SHADOWS / ENGINE_RT_SOFT_SHADOWS / ENGINE_RT_GI / ENGINE_RT_REFLECTIONS = 0|1 -
// włączenie od startu (porównania, zrzuty).
void RayTracer::create(std::shared_ptr<VulkanContext> context, VkDescriptorSetLayout frameSetLayout) {
    context_ = std::move(context);
    shadowsEnabled_ = env::flag("ENGINE_RT_SHADOWS").value_or(shadowsEnabled_);
    softShadows_ = env::flag("ENGINE_RT_SOFT_SHADOWS").value_or(softShadows_);
    lightingEnabled_ = env::flag("ENGINE_RT_GI").value_or(lightingEnabled_);
    reflectionsEnabled_ = env::flag("ENGINE_RT_REFLECTIONS").value_or(reflectionsEnabled_);
    if (!context_->rayQueryEnabled()) return;
    VkDevice device = context_->device();
    if (!fn_.load(device)) {
        LOG_WARN("Śledzenie promieni: brak funkcji VK_KHR_acceleration_structure - RT wyłączone");
        return;
    }
    try {
        traceSetLayout_ = createPushSetLayout(device, {
            VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,   // G-Buffer: tylko Load, bez samplera
            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,   // 8-9: tylko cienie RT (przeszkoda, promień rozmycia)
            VK_DESCRIPTOR_TYPE_STORAGE_BUFFER},   // 10: rozmiar odszumiania odbić (reflectDispatch_)
            VK_SHADER_STAGE_COMPUTE_BIT, "RT: promienie");
        sceneSetLayout_ = createPushSetLayout(device, {
            VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER},
            VK_SHADER_STAGE_FRAGMENT_BIT, "RT: scena");
        skinSetLayout_ = createPushSetLayout(device, {
            VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, VK_SHADER_STAGE_COMPUTE_BIT, "RT: skinning");
        denoiseSetLayout_ = createPushSetLayout(device, {
            VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},
            VK_SHADER_STAGE_COMPUTE_BIT, "RT: odszumianie");
        traceLayout_ = vk::createPipelineLayout(device, {frameSetLayout, traceSetLayout_}, sizeof(RtPush),
                                                VK_SHADER_STAGE_COMPUTE_BIT, "rt_trace");
        skinLayout_ = vk::createPipelineLayout(device, {skinSetLayout_}, 16, VK_SHADER_STAGE_COMPUTE_BIT, "rt_skin");
        denoiseLayout_ = vk::createPipelineLayout(device, {frameSetLayout, denoiseSetLayout_}, sizeof(RtPush),
                                                  VK_SHADER_STAGE_COMPUTE_BIT, "rt_gi");
        auto compute = [&](VkPipelineLayout layout, const char* file, const char* entry) {
            return vk::createComputePipeline(device, layout, shaderPath(std::string("rt/") + file), entry);
        };
        shadowPipeline_ = compute(traceLayout_, "rt_shadows.comp.spv", "mainShadows");
        shadowWindowPipeline_ = compute(traceLayout_, "rt_shadow_window.comp.spv", "mainShadowWindow");
        shadowBlurPipeline_ = compute(traceLayout_, "rt_shadow_blur.comp.spv", "mainShadowBlur");
        giTracePipeline_ = compute(traceLayout_, "rt_gi_trace.comp.spv", "mainTrace");
        skinPipeline_ = compute(skinLayout_, "rt_skin.comp.spv", "mainSkin");
        giShadePipeline_ = compute(denoiseLayout_, "rt_gi_shade.comp.spv", "mainShade");
        giTemporalPipeline_ = compute(denoiseLayout_, "rt_gi_temporal.comp.spv", "mainTemporal");
        giFilterPipeline_ = compute(denoiseLayout_, "rt_gi_filter.comp.spv", "mainFilter");
        reflectPipeline_ = compute(traceLayout_, "rt_reflect.comp.spv", "mainReflect");
        reflectTemporalPipeline_ = compute(denoiseLayout_, "rt_reflect_temporal.comp.spv", "mainReflectTemporal");
        reflectFilterPipeline_ = compute(denoiseLayout_, "rt_reflect_filter.comp.spv", "mainReflectFilter");
        pointSampler_ = VulkanSampler(context_, vk::createClampSampler(device, VK_FILTER_NEAREST));
        linearSampler_ = VulkanSampler(context_, vk::createClampSampler(device, VK_FILTER_LINEAR));
        reflectDispatch_ = std::make_unique<VulkanBuffer>(
            context_, sizeof(VkDispatchIndirectCommand),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        reflectDispatch_->setName("RT odbicia: rozmiar odszumiania");
        pipelinesReady_ = true;
        LOG_INFO("Śledzenie promieni gotowe (cienie RT: {}, oświetlenie RT: {}, odbicia RT: {})",
                 shadowsEnabled_ ? "tak" : "nie", lightingEnabled_ ? "tak" : "nie", reflectionsEnabled_ ? "tak" : "nie");
    } catch (const std::exception& e) {
        LOG_WARN("Śledzenie promieni niedostępne: {}", e.what());
        destroy();
    }
}

// Wszystko, co należy do RT: potoki, struktury, bufory, obrazy. Wołane przy zamykaniu (GPU już bezczynne).
void RayTracer::destroy() {
    if (!context_) return;
    VkDevice device = context_->device();
    destroyImages();
    for (auto& [key, blas] : blas_) blas.accel.destroy(device, fn_);
    blas_.clear();
    for (auto& [key, skin] : skinned_) {
        for (uint32_t f = 0; f < kFrames; ++f) skin.accel[f].destroy(device, fn_);
    }
    skinned_.clear();
    for (auto& r : retired_) r.accel.destroy(device, fn_);
    retired_.clear();
    for (uint32_t f = 0; f < kFrames; ++f) {
        tlas_[f].destroy(device, fn_);
        tlasInstances_[f].reset();
        instanceData_[f].reset();
        scratch_[f].reset();
        tlasContent_[f] = {};
    }
    reflectDispatch_.reset();
    vk::destroyPipeline(device, shadowPipeline_, shadowWindowPipeline_, shadowBlurPipeline_, giTracePipeline_,
                        skinPipeline_, giShadePipeline_, giTemporalPipeline_, giFilterPipeline_, reflectPipeline_,
                        reflectTemporalPipeline_, reflectFilterPipeline_);
    vk::destroyPipelineLayout(device, traceLayout_, skinLayout_, denoiseLayout_);
    vk::destroyDescriptorSetLayout(device, traceSetLayout_, sceneSetLayout_, skinSetLayout_, denoiseSetLayout_);
    pointSampler_.reset();
    linearSampler_.reset();
    pipelinesReady_ = false;
}

// Obrazy RT w rozmiarze ekranu (cienie) i połowy ekranu (oświetlenie, odbicia) - tworzone razem z G-Bufferem.
void RayTracer::createImages(VkExtent2D screen) {
    // Tabela musi opisać każdy numer dokładnie raz, po kolei (grupy jedna za drugą, ostatnia kończy się na kTargetCount).
    static_assert([] {
        uint32_t next = 0;
        for (const TargetSpec& spec : kTargetSpecs) {
            if (static_cast<uint32_t>(spec.first) != next || spec.count == 0) return false;
            next += spec.count;
        }
        return next == kTargetCount;
    }(), "kTargetSpecs musi opisać wszystkie numery TargetId po kolei");
    if (!pipelinesReady_) return;
    const uint32_t w = screen.width, h = screen.height;
    halfWidth_ = std::max(1u, (w + 1) / 2);
    halfHeight_ = std::max(1u, (h + 1) / 2);
    for (const TargetSpec& spec : kTargetSpecs) {
        uint32_t tw = w, th = h;
        if (spec.size == TargetSize::Half) {
            tw = halfWidth_;
            th = halfHeight_;
        } else if (spec.size == TargetSize::Tiles8) {
            tw = (w + 7) / 8;
            th = (h + 7) / 8;
        }
        for (uint32_t i = 0; i < spec.count; ++i) targets_[spec.first + i].create(context_, tw, th, spec.format, spec.name);
    }
    imagesFresh_ = true;
    giHistoryValid_ = false;
    reflectHistoryValid_ = false;
}

// Zwolnienie obrazów RT (zmiana rozmiaru okna, zamknięcie).
void RayTracer::destroyImages() {
    for (Target& t : targets_) t.reset();
    giHistoryValid_ = false;
    reflectHistoryValid_ = false;
}

// Włączenie oświetlenia RT zaczyna średnią w czasie od nowa (historia sprzed wyłączenia pokazuje inną scenę).
void RayTracer::setLighting(bool enabled) {
    if (enabled && !lightingEnabled_) giHistoryValid_ = false;
    lightingEnabled_ = enabled;
}

// Włączenie odbić RT też zaczyna ich średnią w czasie od nowa.
void RayTracer::setReflections(bool enabled) {
    if (enabled && !reflectionsEnabled_) reflectHistoryValid_ = false;
    reflectionsEnabled_ = enabled;
}

// Parametry przebiegu RT (rt/rt_push_common.slang): rozmiary, numer klatki, historia oświetlenia, zasięg promieni.
void RayTracer::fillPush(RtPush& push, const RtFrameInputs& in, uint32_t outWidth, uint32_t outHeight) const {
    std::memcpy(push.prevViewProj, prevViewProj_.values.data(), sizeof(push.prevViewProj));
    push.outWidth = outWidth;
    push.outHeight = outHeight;
    push.fullWidth = in.screen.width;
    push.fullHeight = in.screen.height;
    push.frame = static_cast<uint32_t>(frameCounter_);
    push.filterStep = 1;
    push.historyValid = giHistoryValid_ ? 1u : 0u;
    push.maxHistory = 32.0f;
    // Światło nieba na trafionej powierzchni: promień ma tylko jedno odbicie, więc nie wiemy, ile nieba ten punkt
    // naprawdę widzi (w pokoju - mało, na łące - całe). Pełne niebo (1) rozjaśniałoby wnętrza, zero - przyciemniało
    // otwarte miejsca; połowa to zgrubne "średnio zasłonięte" (jak AO punktu trafienia). ENGINE_RT_HIT_SKY - strojenie.
    static const float hitSky = std::clamp(env::number("ENGINE_RT_HIT_SKY").value_or(0.5f), 0.0f, 1.0f);
    push.hitSkyScale = hitSky;
    // Zasięg promienia: cień może rzucić góra daleko za daleką płaszczyzną kamery.
    push.rayLength = std::max(in.clusterFar * 2.0f, 2000.0f);
    push.softShadows = softShadows_ ? 1.0f : 0.0f;
}

// Pierwsze użycie obrazów RT po utworzeniu: z UNDEFINED do GENERAL (zapis i odczyt w compute, odczyt w deferred).
// Woła go pierwszy przebieg RT klatki (cienie, oświetlenie albo odbicia - każdy może być wyłączony).
void RayTracer::prepareImages(VkCommandBuffer cmd) {
    if (!imagesFresh_) return;
    for (const Target& t : targets_) {
        vk::imageBarrier(cmd, {.image = t.image.handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                               .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcStage = VK_PIPELINE_STAGE_2_NONE,
                               .srcAccess = VK_ACCESS_2_NONE, .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                               .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT});
    }
    imagesFresh_ = false;
    giHistoryValid_ = false;
    reflectHistoryValid_ = false;
}

}  // namespace engine3d
