#include "render/renderer_impl.h"
#include "core/env.h"
#include "core/logger.h"
#include "render/bloom.h"
#include "render/final_pass.h"

namespace engine3d {

// HDR (High Dynamic Range) wewnątrz renderera: oświetlenie daje jasności większe niż 1 (słońce odbite w wodzie,
// ogień, jasne niebo). Scena rysuje więc do obrazu 16-bitowego zmiennoprzecinkowego (zakres do 65504), a dopiero
// przebieg końcowy (tonemap.slang) zamienia go na obraz ekranu:
//  - ekran SDR: krzywa tonemapowania ściska jasność do 0..1,
//  - ekran HDR (setHdrOutput, telewizor/monitor HDR): jasne miejsca zostają jaśniejsze od bieli - do jasności
//    szczytowej ekranu; swapchain ma wtedy przestrzeń barw scRGB albo HDR10 (vulkan_swapchain.cpp).
// GUI i tekst rysują do osobnej warstwy (uiImages_, stały format sRGB - potoki nakładek nie zależą od tego, czy
// ekran jest HDR), którą przebieg końcowy nakłada na scenę z jasnością bieli papieru.

// Obrazy po jednym na klatkę w locie: scena HDR w rozmiarze sceny (COLOR_ATTACHMENT - rysowanie, SAMPLED -
// przebieg końcowy, TRANSFER_SRC - kopia sceny dla oceanu) i warstwa GUI
// w rozmiarze ekranu (rysowanie + odczyt) z jedną wspólną głębokością.
void Renderer::RendererImpl::createHdrTargets() {
    const VkExtent2D ext = sceneExtent();
    const VkExtent2D screen = extent();
    for (uint32_t f = 0; f < kMaxFrames; f++) {
        hdrColorImages_[f] = VulkanImage::create2D(vulkanContext_, ext.width, ext.height, 1, kHdrColorFormat,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        hdrColorViews_[f] = hdrColorImages_[f].createView(VK_IMAGE_ASPECT_COLOR_BIT);
        hdrColorImages_[f].setName("scena HDR");
        uiImages_[f] = VulkanImage::create2D(vulkanContext_, screen.width, screen.height, 1, kUiColorFormat,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        uiViews_[f] = uiImages_[f].createView(VK_IMAGE_ASPECT_COLOR_BIT);
        uiImages_[f].setName("warstwa GUI");
    }
    uiDepthImage_ = VulkanImage::create2D(vulkanContext_, screen.width, screen.height, 1, depthFormat(),
                                          VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    uiDepthView_ = uiDepthImage_.createView(VK_IMAGE_ASPECT_DEPTH_BIT);
    uiDepthImage_.setName("głębokość GUI");
}

// Zwalnia obrazy sceny i GUI (przed zmianą rozmiaru okna i przy zamknięciu; GPU już nic nie rysuje).
void Renderer::RendererImpl::destroyHdrTargets() {
    for (uint32_t f = 0; f < kMaxFrames; f++) {
        hdrColorImages_[f].reset();
        hdrColorViews_[f] = VK_NULL_HANDLE;
        uiImages_[f].reset();
        uiViews_[f] = VK_NULL_HANDLE;
    }
    uiDepthImage_.reset();
    uiDepthView_ = VK_NULL_HANDLE;
}

// Przebieg końcowy (FinalPass) i ustawienia obrazu ze zmiennych środowiskowych: jasność HDR, podgląd danych od startu.
void Renderer::RendererImpl::createFinalPass() {
    finalPass_->create(vulkanContext_);
    hdrLuminance_.readEnvironment();
    // ENGINE_DEBUG_VIEW=<numer RenderDebugView> albo zmienne pojedynczych podglądów.
    if (env::flag("ENGINE_AO_DEBUG").value_or(false)) debugView_ = RenderDebugView::AmbientOcclusion;
    if (env::flag("ENGINE_IBL_DEBUG").value_or(false)) debugView_ = RenderDebugView::Reflections;
    if (env::flag("ENGINE_HDR_DEBUG").value_or(false)) debugView_ = RenderDebugView::HdrLuminance;
    if (const std::optional<int> view = env::integer("ENGINE_DEBUG_VIEW")) {
        // Przez setDebugView: overdraw przebuduje potoki G-Buffera, jeśli już powstały.
        if (*view >= 0 && *view < static_cast<int>(RenderDebugView::Count)) setDebugView(static_cast<RenderDebugView>(*view));
    }
    // Gra (albo ENGINE_HDR) mogła poprosić o HDR przed startem renderera - swapchain powstał jako SDR, odtwarzamy go.
    hdrRequested_ = env::flag("ENGINE_HDR").value_or(hdrRequested_);
    if (hdrRequested_) {
        swapchain_->setHdrRequested(true);
        recreateSwapChain();
    }
    finalPass_->setTargetFormat(swapchain_->imageFormat());
}

// Wyjście HDR na życzenie gry (opcja w ustawieniach); ENGINE_HDR=0/1 wygrywa. Nowy swapchain powstaje w przestrzeni barw
// HDR albo SDR; gdy ekran nie obsługuje HDR, zostaje SDR, a hdrOutputActive() zwraca false. Przed startem renderera tylko
// zapamiętujemy prośbę (createFinalPass).
void Renderer::RendererImpl::setHdrOutput(bool enabled) {
    if (env::isSet("ENGINE_HDR") || hdrRequested_ == enabled) return;
    hdrRequested_ = enabled;
    if (!swapchain_) return;
    swapchain_->setHdrRequested(enabled);
    recreateSwapChain();
}

// Czy obraz idzie teraz na ekran jako HDR / czy ekran z oknem w ogóle to umożliwia.
bool Renderer::RendererImpl::hdrOutputActive() const {
    return swapchain_ && swapchain_->outputColorSpace() != OutputColorSpace::Sdr;
}
bool Renderer::RendererImpl::hdrOutputSupported() const { return swapchain_ && swapchain_->hdrSupported(); }

// Stan ekranu z oknem - od niego zależy jasność (HdrLuminance).
HdrDisplay Renderer::RendererImpl::hdrDisplay() const {
    return {hdrOutputActive(), platform_->windowHdrEnabled(), platform_->windowHdrHeadroom()};
}

// Ile razy jaśniej od bieli może teraz świecić obraz (1 - brak HDR albo okno na ekranie SDR).
float Renderer::RendererImpl::hdrHeadroom() const {
    const HdrDisplay display = hdrDisplay();
    return display.outputActive ? hdrLuminance_.peakNits(display) / hdrLuminance_.paperWhiteNits(display) : 1.0f;
}

// Koniec klatki: bariery (scena i warstwa GUI -> odczyt w shaderze, swapchain -> cel rysowania: pierwszy zapis do niego
// w tej klatce, stąd UNDEFINED i srcStage COLOR_ATTACHMENT_OUTPUT - na tym etapie czeka semafor acquire) i FinalPass.
void Renderer::RendererImpl::recordFinalPass(VkCommandBuffer cmd, uint32_t imageIndex, bool uiDrawn) {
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

    const HdrDisplay display = hdrDisplay();
    const float paperWhite = hdrLuminance_.paperWhiteNits(display);
    const float peak = hdrLuminance_.peakNits(display);
    if (display.outputActive && peak != hdrMetadataPeakNits_) {
        hdrMetadataPeakNits_ = peak;
        swapchain_->setHdrLuminance(peak, paperWhite);   // telewizor/kompozytor dostaje bieżący szczyt
        LOG_INFO("HDR: biel {:.0f} nitów, szczyt {:.0f} nitów (zapas {:.2f}x)", paperWhite, peak, peak / paperWhite);
    }
    finalPass_->record({.cmd = cmd,
                        .target = swapchain_->imageView(imageIndex),
                        .size = extent(),
                        .sceneSize = sceneExtent(),
                        .colorSpace = swapchain_->outputColorSpace(),
                        .scene = hdrColorViews_[currentFrame_],
                        .ui = uiViews_[currentFrame_],
                        .uiDrawn = uiDrawn,
                        .bloom = bloom_->view(currentFrame_),
                        .bloomStrength = bloom_->strength(),
                        .shadowMaps = shadowMapView_,
                        .shadowCascades = sunCascades_.count(),
                        .paperWhiteNits = paperWhite,
                        .peakNits = peak,
                        .debugView = debugView_});
}

// --- Renderer (interfejs publiczny) ---

void Renderer::setToneMapping(ToneMapping mode, float exposure) { impl_->finalPass().setToneMapping(mode, exposure); }
ToneMapping Renderer::toneMapping() const { return impl_->finalPass().toneMapping(); }
void Renderer::setAntialiasing(bool enabled) { impl_->finalPass().setAntialiasing(enabled); }
bool Renderer::antialiasing() const { return impl_->finalPass().antialiasing(); }
void Renderer::setDebugView(RenderDebugView view) { impl_->setDebugView(view); }
RenderDebugView Renderer::debugView() const { return impl_->debugView(); }
VkFormat Renderer::overlayColorFormat() const { return impl_->overlayColorFormat(); }
void Renderer::setHdrOutput(bool enabled) { impl_->setHdrOutput(enabled); }
bool Renderer::hdrOutputActive() const { return impl_->hdrOutputActive(); }
bool Renderer::hdrOutputSupported() const { return impl_->hdrOutputSupported(); }
float Renderer::hdrHeadroom() const { return impl_->hdrHeadroom(); }
void Renderer::setHdrLuminance(float peakNits, float paperWhiteNits) { impl_->hdrLuminance().set(peakNits, paperWhiteNits); }

} // namespace engine3d
