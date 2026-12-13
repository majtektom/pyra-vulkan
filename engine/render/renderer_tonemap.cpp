#include "render/renderer_impl.h"
#include "render/descriptor_layouts.h"
#include "core/logger.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace engine3d {

// HDR (High Dynamic Range) wewnątrz renderera: oświetlenie daje jasności większe niż 1 (słońce odbite w wodzie,
// ogień, jasne niebo). Scena rysuje więc do obrazu 16-bitowego zmiennoprzecinkowego (zakres do 65504), a dopiero
// przebieg końcowy (tonemap.slang) zamienia go na obraz ekranu:
//  - ekran SDR: krzywa tonemapowania ściska jasność do 0..1,
//  - ekran HDR (setHdrOutput, telewizor/monitor HDR): jasne miejsca zostają jaśniejsze od bieli - do jasności
//    szczytowej ekranu; swapchain ma wtedy przestrzeń barw scRGB albo HDR10 (vulkan_swapchain.cpp).
// GUI i tekst rysują do osobnej warstwy (uiImages_, stały format sRGB - potoki nakładek nie zależą od tego, czy
// ekran jest HDR), którą przebieg końcowy nakłada na scenę z jasnością bieli papieru.

// Obrazy w rozmiarze ekranu, po jednym na klatkę w locie: scena HDR (COLOR_ATTACHMENT - rysowanie, SAMPLED -
// przebieg końcowy, TRANSFER_SRC - kopia sceny dla oceanu) i warstwa GUI (rysowanie + odczyt).
void Renderer::RendererImpl::createHdrTargets() {
    const VkExtent2D ext = swapchain_->extent();
    for (int f = 0; f < kMaxFrames; f++) {
        hdrColorImages_[f] = VulkanImage::create2D(vulkanContext_, ext.width, ext.height, 1, kHdrColorFormat,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        hdrColorViews_[f] = hdrColorImages_[f].createView(VK_IMAGE_ASPECT_COLOR_BIT);
        hdrColorImages_[f].setName("scena HDR");
        uiImages_[f] = VulkanImage::create2D(vulkanContext_, ext.width, ext.height, 1, kUiColorFormat,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        uiViews_[f] = uiImages_[f].createView(VK_IMAGE_ASPECT_COLOR_BIT);
        uiImages_[f].setName("warstwa GUI");
    }
}

// Zwalnia obrazy sceny i GUI (przed zmianą rozmiaru okna i przy zamknięciu; GPU już nic nie rysuje).
void Renderer::RendererImpl::destroyHdrTargets() {
    for (int f = 0; f < kMaxFrames; f++) {
        hdrColorImages_[f].reset();
        hdrColorViews_[f] = VK_NULL_HANDLE;
        uiImages_[f].reset();
        uiViews_[f] = VK_NULL_HANDLE;
    }
}

// Układ przebiegu końcowego (dwa obrazy przez push descriptor: scena i GUI, 32 B push constants) i odczyt
// ustawień ze zmiennych środowiskowych. Sam potok zależy od formatu swapchaina - createTonemapPipeline.
void Renderer::RendererImpl::createTonemapResources() {
    VkDevice device = vulkanContext_->device();
    // Wejścia: scena HDR, warstwa GUI, bloom i mapy cieni (podgląd F6 - sampler bez porównania).
    tonemapSetLayout_ = createPushSamplerSetLayout(device, VK_SHADER_STAGE_FRAGMENT_BIT, 4);
    shadowPreviewSampler_ = VulkanSampler(vulkanContext_, vk::createClampSampler(device, VK_FILTER_NEAREST));
    tonemapLayout_ = vk::createPipelineLayout(device, {tonemapSetLayout_}, sizeof(TonemapPush), VK_SHADER_STAGE_FRAGMENT_BIT,
                                              "tonemap");
    // Zmienne środowiskowe wygrywają z ustawieniem gry (setToneMapping / setHdrOutput je wtedy pomijają).
    if (const char* env = std::getenv("ENGINE_TONEMAP")) {
        if (std::strcmp(env, "aces") == 0) toneMapping_ = ToneMapping::Aces;
        else if (std::strcmp(env, "agx") == 0) toneMapping_ = ToneMapping::AgX;
        else toneMapping_ = ToneMapping::None;
    }
    if (const char* env = std::getenv("ENGINE_EXPOSURE")) exposure_ = static_cast<float>(std::atof(env));
    if (const char* env = std::getenv("ENGINE_FXAA")) antialiasing_ = std::atoi(env) != 0;
    if (const char* env = std::getenv("ENGINE_HDR_PEAK")) {
        hdrPeakNits_ = static_cast<float>(std::atof(env));
        hdrPeakFixed_ = true;
    }
    if (const char* env = std::getenv("ENGINE_HDR_PAPER_WHITE")) {
        hdrPaperWhiteNits_ = static_cast<float>(std::atof(env));
        hdrPaperWhiteFixed_ = true;
    }
    swapchain_->setHdrLuminance(hdrPeakNits_, hdrPaperWhiteNits_);
    // Podgląd danych od startu: ENGINE_DEBUG_VIEW=<numer RenderDebugView> albo dawne zmienne pojedynczych podglądów.
    if (const char* env = std::getenv("ENGINE_AO_DEBUG")) if (env[0] != '0') debugView_ = RenderDebugView::AmbientOcclusion;
    if (const char* env = std::getenv("ENGINE_IBL_DEBUG")) if (env[0] != '0') debugView_ = RenderDebugView::Reflections;
    if (const char* env = std::getenv("ENGINE_HDR_DEBUG")) if (env[0] != '0') debugView_ = RenderDebugView::HdrLuminance;
    if (const char* env = std::getenv("ENGINE_DEBUG_VIEW")) {
        const int view = std::atoi(env);
        // Przez setDebugView: overdraw przebuduje potoki G-Buffera, jeśli już powstały.
        if (view >= 0 && view < static_cast<int>(RenderDebugView::Count)) setDebugView(static_cast<RenderDebugView>(view));
    }
    if (const char* env = std::getenv("ENGINE_HDR")) hdrRequested_ = std::atoi(env) != 0;
    if (hdrRequested_) {
        // Gra (albo ENGINE_HDR) poprosiła o HDR przed startem renderera - swapchain powstał jako SDR, odtwarzamy go.
        swapchain_->setHdrRequested(true);
        recreateSwapChain();   // zbuduje też potok końcowy (format inny niż tonemapPipelineFormat_)
    }
    if (!tonemapPipeline_) createTonemapPipeline();
}

// Potok przebiegu końcowego dla bieżącego formatu swapchaina (zmienia się przy włączeniu/wyłączeniu HDR).
void Renderer::RendererImpl::createTonemapPipeline() {
    VkDevice device = vulkanContext_->device();
    if (tonemapPipeline_) vkDestroyPipeline(device, tonemapPipeline_, nullptr);
    const vk::ShaderModule vert(device, "bin/assets/shaders/post/tonemap.vert.spv");
    const vk::ShaderModule frag(device, "bin/assets/shaders/post/tonemap.frag.spv");
    tonemapPipeline_ = vk::GraphicsPipelineBuilder()
        .shaders(vert, frag)
        .cull(VK_CULL_MODE_NONE)
        .depth(false, false)
        .colorFormat(swapchain_->imageFormat())
        .build(device, tonemapLayout_, "tonemap");
    tonemapPipelineFormat_ = swapchain_->imageFormat();
}

// Niszczy potok, układ i układ setu przebiegu końcowego (przy zamknięciu renderera).
void Renderer::RendererImpl::destroyTonemapPipeline() {
    VkDevice device = vulkanContext_->device();
    shadowPreviewSampler_.reset();
    if (tonemapPipeline_) { vkDestroyPipeline(device, tonemapPipeline_, nullptr); tonemapPipeline_ = VK_NULL_HANDLE; }
    if (tonemapLayout_) { vkDestroyPipelineLayout(device, tonemapLayout_, nullptr); tonemapLayout_ = VK_NULL_HANDLE; }
    if (tonemapSetLayout_) { vkDestroyDescriptorSetLayout(device, tonemapSetLayout_, nullptr); tonemapSetLayout_ = VK_NULL_HANDLE; }
}

// Ustawienie gry; zmienna środowiskowa (ENGINE_TONEMAP / ENGINE_EXPOSURE) ma pierwszeństwo - do porównań zrzutów.
void Renderer::RendererImpl::setToneMapping(ToneMapping mode, float exposure) {
    if (!std::getenv("ENGINE_TONEMAP")) toneMapping_ = mode;
    if (!std::getenv("ENGINE_EXPOSURE") && exposure > 0.0f) exposure_ = exposure;
}

// Wygładzanie krawędzi FXAA (opcja gry, GameSettings::antialiasing); ENGINE_FXAA=0|1 wygrywa - porównania zrzutów.
void Renderer::RendererImpl::setAntialiasing(bool enabled) {
    if (!std::getenv("ENGINE_FXAA")) antialiasing_ = enabled;
}

// Włączenie wyjścia HDR z gry (opcja w ustawieniach); ENGINE_HDR=0/1 wygrywa.
void Renderer::RendererImpl::setHdrOutput(bool enabled) {
    if (std::getenv("ENGINE_HDR")) return;
    setHdrOutputNow(enabled);
}

// Nowy swapchain w przestrzeni barw HDR albo SDR (recreateSwapChain czeka na GPU i odbudowuje potok końcowy,
// jeśli zmienił się format). Brak obsługi HDR - swapchain zostaje SDR, a hdrOutputActive() zwraca false.
// Przed startem renderera tylko zapamiętujemy prośbę - zastosuje ją createTonemapResources.
void Renderer::RendererImpl::setHdrOutputNow(bool enabled) {
    if (hdrRequested_ == enabled) return;
    hdrRequested_ = enabled;
    if (!swapchain_ || !tonemapLayout_) return;
    swapchain_->setHdrRequested(enabled);
    recreateSwapChain();
}

// Jasność ekranu HDR: szczytowa (np. 600-1000 nitów telewizora) i biel papieru (zwykła biel, GUI; 100-300).
void Renderer::RendererImpl::setHdrLuminance(float peakNits, float paperWhiteNits) {
    if (!std::getenv("ENGINE_HDR_PEAK") && peakNits > 0.0f) {
        hdrPeakNits_ = peakNits;
        hdrPeakFixed_ = true;   // gra podała szczyt wprost - nie bierzemy go z ekranu
    }
    if (!std::getenv("ENGINE_HDR_PAPER_WHITE") && paperWhiteNits > 0.0f) {
        hdrPaperWhiteNits_ = paperWhiteNits;
        hdrPaperWhiteFixed_ = true;   // gra podała biel papieru wprost
    }
    hdrPaperWhiteNits_ = std::min(hdrPaperWhiteNits_, hdrPeakNits_);
    // Metadane dla telewizora trafią do swapchaina przy jego następnym utworzeniu; shader bierze nowe wartości od razu.
    if (swapchain_) swapchain_->setHdrLuminance(hdrPeakNits_, hdrPaperWhiteNits_);
}

// Biel papieru (1,0 sceny i GUI) w nitach. Domyślnie trochę jaśniejsza (260) od bieli odniesienia 203, żeby
// HDR było wyraźnie jaśniejsze od SDR. Na ekranie z małym zapasem jasności (np. monitor udający HDR, zapas 1.3x)
// wracamy do 203 - inaczej cały obraz byłby przepalony, a i tak nie ma gdzie rozłożyć jasnych miejsc.
// ENGINE_HDR_PAPER_WHITE / setHdrLuminance ustawiają biel na stałe (bez tej korekty).
float Renderer::RendererImpl::effectiveHdrPaperWhiteNits() const {
    if (hdrPaperWhiteFixed_) return hdrPaperWhiteNits_;
    if (hdrOutputActive() && platform_->windowHdrEnabled() && platform_->windowHdrHeadroom() < 1.5f)
        return 203.0f;
    return hdrPaperWhiteNits_;
}

// Szczyt jasności dla przebiegu końcowego: z ENGINE_HDR_PEAK / setHdrLuminance, a bez nich - zakres treści
// wynikający z ekranu. Sterownik (NVIDIA WSI) opisuje scRGB kompozytorowi z bielą odniesienia 203 nity, a KWin
// mapuje ją na systemową jasność SDR ekranu; dlatego zakres treści = 203 nity x zapas jasności ekranu
// (SDL3 pyta kompozytor). NIE zależy od bieli papieru: podniesienie bieli papieru rozjaśnia obraz, ale nie
// rozciąga zakresu ponad możliwości telewizora.
float Renderer::RendererImpl::effectiveHdrPeakNits() const {
    constexpr float kHdrContentReferenceNits = 203.0f;
    if (hdrPeakFixed_) return hdrPeakNits_;
    if (!platform_->windowHdrEnabled()) return hdrPaperWhiteNits_;
    return kHdrContentReferenceNits * std::max(1.0f, platform_->windowHdrHeadroom());
}

// Ile razy jaśniej od bieli może teraz świecić obraz (1 - brak HDR albo okno na ekranie SDR).
float Renderer::RendererImpl::hdrHeadroom() const {
    if (!hdrOutputActive()) return 1.0f;
    return effectiveHdrPeakNits() / effectiveHdrPaperWhiteNits();
}

// Czy obraz idzie teraz na ekran jako HDR / czy ekran z oknem w ogóle to umożliwia.
bool Renderer::RendererImpl::hdrOutputActive() const {
    return swapchain_ && swapchain_->outputColorSpace() != OutputColorSpace::Sdr;
}
bool Renderer::RendererImpl::hdrOutputSupported() const { return swapchain_ && swapchain_->hdrSupported(); }
float Renderer::hdrHeadroom() const { return impl_->hdrHeadroom(); }

// Koniec klatki: obraz HDR sceny i warstwa GUI -> odczyt w shaderze, swapchain -> cel rysowania (pierwszy zapis
// do niego w tej klatce, stąd UNDEFINED i srcStage COLOR_ATTACHMENT_OUTPUT - na tym etapie czeka semafor acquire),
// potem jeden trójkąt. uiDrawn = false: nakładek nie było, warstwy GUI nie czytamy.
void Renderer::RendererImpl::recordTonemapPass(VkCommandBuffer cmd, uint32_t imageIndex, bool uiDrawn) {
    vk::ImageBarrier barriers[3] = {
        // Scenę do układu odczytu przestawił już przebieg bloom (albo on sam, gdy wyłączony). Tutaj tylko
        // porządkujemy dostęp: próbkowanie zakończone -> próbkowanie w shaderze tonemapowania.
        {.image = hdrColorImages_[currentFrame_].handle(),
         .oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .srcAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT},
        {.image = swapchain_->images()[imageIndex],
         .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .srcAccess = VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT},
        {.image = uiImages_[currentFrame_].handle(),
         .oldLayout = uiDrawn ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
         .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
         .srcAccess = uiDrawn ? VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT : VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT},
    };
    vk::imageBarriers(cmd, barriers, 3);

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
    // Mapa cieni jest po przebiegu deferred w SHADER_READ_ONLY_OPTIMAL (tak samo podaje ją renderer_deferred_pass).
    const VkDescriptorImageInfo inputs[4] = {
        {sceneColorSampler_.handle(), hdrColorViews_[currentFrame_], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {sceneColorSampler_.handle(), uiViews_[currentFrame_], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {bloomSampler_.handle(), bloomViews_[currentFrame_][0], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {shadowPreviewSampler_.handle(), shadowMapView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };
    vk::pushImageSamplers(cmd, tonemapLayout_, 0, inputs, 4);
    const float paperWhite = effectiveHdrPaperWhiteNits();
    const float peak = effectiveHdrPeakNits();
    if (hdrOutputActive() && peak != hdrMetadataPeakNits_) {
        hdrMetadataPeakNits_ = peak;
        swapchain_->setHdrLuminance(peak, paperWhite);   // telewizor/kompozytor dostaje bieżący szczyt
        LOG_INFO("HDR: biel {:.0f} nitów, szczyt {:.0f} nitów (zapas {:.2f}x)", paperWhite, peak, peak / paperWhite);
    }
    // Podgląd danych powierzchni: wartości na ekran wprost - bez krzywej, ekspozycji, poświaty i FXAA.
    const bool rawView = debugView_ != RenderDebugView::None && debugView_ != RenderDebugView::HdrLuminance;
    const uint32_t finalView = debugView_ == RenderDebugView::HdrLuminance ? 1u
                               : debugView_ == RenderDebugView::ShadowMap  ? 2u : 0u;
    const TonemapPush push{rawView ? 1.0f : exposure_,
                           rawView ? static_cast<uint32_t>(ToneMapping::None) : static_cast<uint32_t>(toneMapping_),
                           static_cast<uint32_t>(swapchain_->outputColorSpace()), uiDrawn ? 1u : 0u,
                           paperWhite, peak, finalView,
                           bloomEnabled_ && !rawView ? bloomIntensity_ : 0.0f, antialiasing_ && !rawView ? 1u : 0u,
                           activeShadowCascades_, kLocalShadowLayer, 0u};
    vkCmdPushConstants(cmd, tonemapLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
}

// --- Publiczne API (Renderer -> RendererImpl) ---

void Renderer::setToneMapping(ToneMapping mode, float exposure) { impl_->setToneMapping(mode, exposure); }
ToneMapping Renderer::toneMapping() const { return impl_->toneMapping(); }
void Renderer::setAntialiasing(bool enabled) { impl_->setAntialiasing(enabled); }
void Renderer::setDebugView(RenderDebugView view) { impl_->setDebugView(view); }
RenderDebugView Renderer::debugView() const { return impl_->debugView(); }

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
bool Renderer::antialiasing() const { return impl_->antialiasing(); }
VkFormat Renderer::overlayColorFormat() const { return impl_->overlayColorFormat(); }
void Renderer::setHdrOutput(bool enabled) { impl_->setHdrOutput(enabled); }
bool Renderer::hdrOutputActive() const { return impl_->hdrOutputActive(); }
bool Renderer::hdrOutputSupported() const { return impl_->hdrOutputSupported(); }
void Renderer::setHdrLuminance(float peakNits, float paperWhiteNits) { impl_->setHdrLuminance(peakNits, paperWhiteNits); }

} // namespace engine3d
