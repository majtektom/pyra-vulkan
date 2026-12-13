#include "core/benchmark.h"
#include "render/renderer_impl.h"
#include "render/descriptor_layouts.h"
#include "platform/image_loader.h"
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace engine3d {

// Tworzy wszystko, czego potrzebuje renderer: swapchain, G-Buffer, mapy cieni, deskryptory, potoki przebiegów,
// tekstury domyślne, profiler GPU. Błąd - false i wpis w logu.
bool Renderer::RendererImpl::initialize(const std::string& appName, bool enableValidationLayers) {
    if (!vulkanContext_) {
        LOG_ERROR("brak kontekstu Vulkan przy inicjalizacji renderera");
        return false;
    }
    try {
        // ENGINE_NOVSYNC=1: bez synchronizacji pionowej niezależnie od ustawień gry - do pomiarów wydajności GPU.
        // Z VSync karta czeka na monitor i obniża zegary, więc czasy przebiegów (ENGINE_PROFILE) są zawyżone, a mniej
        // pracy często w ogóle nie skraca ich czasu (karta zwalnia jeszcze bardziej).
        // ENGINE_BENCHMARK (core/benchmark.h) - tak samo, i włącza też pomiar GPU.
        if (std::getenv("ENGINE_NOVSYNC") || Benchmark::requested()) presentMode_ = PresentMode::Immediate;
        swapchain_ = std::make_unique<VulkanSwapchain>(vulkanContext_, platform_->width(), platform_->height(),
                                                       presentMode_ == PresentMode::Immediate ? VK_PRESENT_MODE_IMMEDIATE_KHR :
                                                       presentMode_ == PresentMode::Mailbox ? VK_PRESENT_MODE_MAILBOX_KHR :
                                                       VK_PRESENT_MODE_FIFO_KHR);

        createUniformBuffers();
        createDescriptorResources();
        createDefaultTextures();
        createIblResources();   // mapa otoczenia (binding 4) musi być w setach, zanim cokolwiek zostanie narysowane
        createLightClusterResources();
        createRayTracingResources();   // przed G-Bufferem - obrazy RT powstają razem z nim

        defaultDiffuseIndex_ = getTextureIndex("default");
        defaultNormalIndex_ = getTextureIndex("default_normal");
        defaultOrmIndex_ = getTextureIndex("default_orm");
        defaultEmissiveIndex_ = getTextureIndex("default_black");
        defaultMaskIndex_ = getTextureIndex("default_black");

        opaquePass_ = std::make_unique<OpaquePass>();
        transparentDepthPrepass_ = std::make_unique<TransparentDepthPrepass>();
        transparentPass_ = std::make_unique<TransparentPass>();

        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(vulkanContext_->physicalDevice(), &properties);
        // Push constants: największy blok to cienie terenu/przemieszczenia (160 B); Vulkan 1.4 gwarantuje co najmniej
        // 256 B, więc nie sprawdzamy limitu. Parametry materiału leżą w buforze materiałów (binding 5), nie w push.
        gpuProfiler_ = std::make_unique<vk::GpuProfiler>(vulkanContext_->device(), properties.limits.timestampPeriod,
            vulkanContext_->graphicsTimestampValidBits(), kMaxFrames,
            Benchmark::requested() ||
                vk::GpuProfiler::requested(std::getenv("ENGINE_GPU_PROFILE"), std::getenv("ENGINE_PROFILE")));
        // Statystyki potoku (piksele = overdraw, trójkąty) razem z czasami; ENGINE_GPU_STATS=0 - same czasy.
        if (const char* stats = std::getenv("ENGINE_GPU_STATS"); !(stats && stats[0] == '0'))
            gpuProfiler_->enableStatistics(vulkanContext_->pipelineStatisticsSupported());
        createSyncObjects();
        createCommandBuffers();
        createShadowResources();
        createShadowPipeline();
        createShadowSkinnedPipeline();
        createTerrainShadowPipeline();
        createDisplacementShadowPipeline();
        createFogOfWarResources();
        createGBufferResources();
        createHdrTargets();
        createBloomResources();
        createBloomTargets();
        createSceneColorResources();
        createTonemapResources();
        createOcclusionResources();
        LOG_INFO("Renderer deferred PBR gotowy");
        return true;
    } catch (const std::exception& e) {
        LOG_CRITICAL("Renderer Init Error: {}", e.what());
        return false;
    }
}

// Jedna klatka: 1) czekanie na wolny slot klatki, 2) pobranie obrazu swapchaina, 3) UBO i przygotowanie,
// 4) nagranie przebiegów: cienie -> (mgła po cieniach) -> G-Buffer -> GTAO -> oświetlenie deferred -> kopia sceny ->
// kafle głębokości (test zasłonięcia następnej klatki) -> przezroczyste -> nakładki/GUI (warstwa) -> przebieg końcowy, 5) wysłanie i prezentacja.
// Dzięki kMaxFrames slotom CPU nagrywa klatkę N, a GPU w tym czasie liczy wcześniejsze.
void Renderer::RendererImpl::render(RenderScene& scene, const RenderView& view) {
    if (!vulkanContext_ || !vulkanContext_->device()) return;

    if (gpuProfiler_ && gpuProfiler_->enabled())
        gpuProfiler_->collect(vulkanContext_->graphicsTimeline().completedValue());

    // Bez blokowania: podmień deskryptory wolnych slotów i zwolnij zakończone zasoby, także po minimalizacji.
    applyDescriptorWrites();

    // Zminimalizowane okno ma powierzchnię 0x0 — swapchaina nie da się utworzyć ani użyć.
    if (platform_->isMinimized()) return;

    if (platform_->wasResized()) {
        platform_->clearResizeFlag();
        recreateSwapChain();
    }

    if (!swapchain_) return;
    Profiler::get().lap("render.paczki (renderFrame)");

    // Czekamy, aż GPU skończy klatkę, która używała tego slotu 3 klatki temu - dopiero wtedy wolno nadpisać jej UBO,
    // bufor poleceń i deskryptory. Tu CPU czeka, gdy GPU nie nadąża ("czekanie na GPU" w profilu).
    vulkanContext_->graphicsTimeline().wait(timelineCounters_[currentFrame_]);
    Profiler::get().lap("render.czekanie na GPU");
    if (gpuProfiler_ && gpuProfiler_->enabled())
        gpuProfiler_->collect(vulkanContext_->graphicsTimeline().completedValue());
    applyDescriptorWrites();   // timeline potwierdza zakończenie użycia setu tej klatki - zaległe podmiany tekstur

    // Obraz swapchaina do rysowania; nieaktualny swapchain (zmiana okna) - odtwarzamy go i pomijamy klatkę.
    uint32_t imageIndex = 0;
    try {
        imageIndex = swapchain_->acquireNextImage(imageAvailableSemaphores_[currentFrame_]);
    } catch (const std::runtime_error&) {
        recreateSwapChain();
        currentFrame_ = (currentFrame_ + 1) % kMaxFrames;
        return;
    }
    Profiler::get().lap("render.acquire");
    resolveTerrainSurfaces(scene);
    assignMaterialRecords(scene);   // po numerach tekstur terenu - rekord terenu je zawiera
    updateSceneColorNeeded(scene);
    forwardShadedInView_ = scene.forwardShadedCount() > 0;
    if (shadowsEnabled()) updateVisibleDepthRange(scene, view);   // służy tylko do rozłożenia kaskad cieni
    updateUniformBuffer(view);
    prepareOcclusion(view);
    Profiler::get().lap("render.przygotowanie");

    VkCommandBuffer cmd = commandBuffers_[currentFrame_];
    vkResetCommandBuffer(cmd, 0);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    vkBeginCommandBuffer(cmd, &beginInfo);

    gpuProfiler_->beginFrame(cmd, currentFrame_);
    {
        // "klatka" obejmuje wszystkie przebiegi - bez statystyk (zapytania statystyk nie mogą się zagnieżdżać).
        const VkExtent2D screen = swapchain_->extent();
        gpuProfiler_->setScreenPixels(static_cast<uint64_t>(screen.width) * screen.height);
        auto frameTiming = gpuProfiler_->scope(cmd, currentFrame_, "klatka", false);
        uploadFogOfWarIfChanged();

        // Etap przed rysowaniem (poza przebiegami, np. obliczenia compute)
        for (auto& feature : features_) {
            if (feature->isActive()) {
                auto timing = gpuProfiler_->scope(cmd, currentFrame_, feature->getName() + ".pre");
                feature->preRender(cmd, currentFrame_, view);
            }
        }

        {
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "klastry świateł");
            recordLightClusters(cmd);
        }
        {
            // BVH sceny dla przebiegów RT (budowa idzie na GPU w czasie cieni i G-Buffera).
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "RT: BVH sceny");
            recordRayTracingScene(cmd, scene);
        }
        instancesUsed_ = 0;   // bufor instancji tej klatki - od początku (GPU skończyło już poprzednie użycie slotu)
        if (shadowsEnabled()) {
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "cienie");
            recordShadowPass(cmd, scene);
        }
        {
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "IBL (niebo -> mapa otoczenia)");
            recordEnvironmentCapture(cmd, view);
        }
        {
            // Obliczenia czytające mapy cieni tej klatki (mgła wolumetryczna) - jeden wpis profilu na wszystkie.
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "po cieniach (mgła)");
            for (auto& feature : features_) {
                if (feature->isActive()) feature->afterShadows(cmd, currentFrame_, view);
            }
        }
        Profiler::get().lap("render.cienie (nagrywanie)");
        {
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "G-Buffer");
            recordGBufferPass(cmd, scene, imageIndex);
        }
        Profiler::get().lap("render.gbuffer (nagrywanie)");
        if (!rtLightingActive()) {   // oświetlenie RT zastępuje GTAO (deferred go wtedy nie czyta)
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "GTAO");
            recordAmbientOcclusion(cmd, view);
        }
        if (rtShadowsActive()) {
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "RT: cienie");
            recordRayTracedShadows(cmd);
        }
        if (rtLightingActive()) {
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "RT: oświetlenie");
            recordRayTracedLighting(cmd);
        }
        if (rtReflectionsActive()) {
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "RT: odbicia");
            recordRayTracedReflections(cmd);
        }
        // Reprojekcja historii (oświetlenie i odbicia RT) w następnej klatce: widok-rzut tej klatki.
        if (rtAnyActive()) rtPrevViewProj_ = multiply(view.projection, view.view);
        {
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "oświetlenie");
            recordLightingPass(cmd, scene, view, imageIndex);
        }
        {
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "kopia sceny");
            copySceneColor(cmd, imageIndex);
        }
        {
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "kafle głębokości");
            recordDepthTiles(cmd, imageIndex, view);
        }
        {
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "przezroczystość");
            recordTransparentPass(cmd, scene, view, imageIndex);
        }
        {
            // Poświata jasnych miejsc sceny (słońce, odbicia, emisja) - przed nakładkami GUI.
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "bloom");
            recordBloomPass(cmd);
        }
        bool uiDrawn = false;
        {
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "nakładki");
            uiDrawn = recordOverlayPass(cmd, view, imageIndex);   // do warstwy GUI, nie na ekran
        }
        {
            // Scena HDR (krzywa / kodowanie HDR) + warstwa GUI -> obraz ekranu (swapchain).
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "tonemapowanie");
            recordTonemapPass(cmd, imageIndex, uiDrawn);
        }

        const bool screenshot = screenshotDue();
        if (screenshot) recordScreenshotCopy(cmd, imageIndex);   // zostawia obraz w COLOR_ATTACHMENT_OPTIMAL
        // Gotowy obraz do prezentacji (dalej czeka semafor submit -> present, więc dst bez etapów).
        vk::imageBarrier(cmd, {.image = swapchain_->images()[imageIndex],
                               .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                               .newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                               .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                               .dstStage = VK_PIPELINE_STAGE_2_NONE, .dstAccess = VK_ACCESS_2_NONE});

    } // Timestamp końca klatki, przed vkEndCommandBuffer.

    vkEndCommandBuffer(cmd);
    Profiler::get().lap("render.deferred+przezr.+GUI (nagrywanie)");

    // Wysłanie: GPU czeka na semafor "obraz pobrany" dopiero przed zapisem koloru (wcześniejsze przebiegi - cienie,
    // G-Buffer - mogą ruszyć od razu), sygnalizuje "gotowy do pokazania" i nową wartość timeline tej klatki.
    VkSemaphoreSubmitInfo acquired{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    acquired.semaphore = imageAvailableSemaphores_[currentFrame_];
    acquired.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSemaphoreSubmitInfo presentReady{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    presentReady.semaphore = presentReadySemaphores_[imageIndex];
    presentReady.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    timelineCounters_[currentFrame_] = vulkanContext_->graphicsTimeline().submit(cmd, {&acquired, 1}, {&presentReady, 1});
    gpuProfiler_->submitted(currentFrame_, timelineCounters_[currentFrame_]);
    if (screenshotBuffer_ && !screenshotDone_) saveScreenshot(timelineCounters_[currentFrame_]);
    Profiler::get().lap("render.submit");
    if (!swapchain_->present(imageIndex, presentReadySemaphores_[imageIndex]))
        recreateSwapChain();
    Profiler::get().lap("render.present");
    currentFrame_ = (currentFrame_ + 1) % kMaxFrames;
}

// Sprzątanie przy zamknięciu: czekamy na GPU i niszczymy zasoby w odwrotnej kolejności do tworzenia.
void Renderer::RendererImpl::cleanup() {
    if (cleanedUp_ || !vulkanContext_ || !vulkanContext_->device()) return;
    VkDevice device = vulkanContext_->device();
    vkDeviceWaitIdle(device);
    if (gpuProfiler_) {
        gpuProfiler_->collect(vulkanContext_->graphicsTimeline().completedValue());
        gpuProfiler_.reset();
    }
    retiredTextures_.clear();
    pendingDescriptorWrites_.clear();

    features_.clear();
    opaquePass_.reset();
    transparentDepthPrepass_.reset();
    transparentPass_.reset();

    destroySceneColorResources();
    destroyIblResources();
    destroyLightClusterResources();
    destroyRayTracingResources();
    destroyTonemapPipeline();
    destroyBloomResources();
    destroyHdrTargets();
    destroyOcclusionResources();
    cleanupGBuffer();
    destroyFogOfWarResources();
    shadowMapLayerViews_.clear();
    shadowMapView_ = VK_NULL_HANDLE;
    shadowMapImage_.reset();
    shadowSampler_.reset();
    if (shadowPipeline_) { vkDestroyPipeline(device, shadowPipeline_, nullptr); shadowPipeline_ = VK_NULL_HANDLE; }
    if (shadowSunPipeline_) { vkDestroyPipeline(device, shadowSunPipeline_, nullptr); shadowSunPipeline_ = VK_NULL_HANDLE; }
    if (terrainShadowPipeline_) { vkDestroyPipeline(device, terrainShadowPipeline_, nullptr); terrainShadowPipeline_ = VK_NULL_HANDLE; }
    if (terrainShadowSunPipeline_) { vkDestroyPipeline(device, terrainShadowSunPipeline_, nullptr); terrainShadowSunPipeline_ = VK_NULL_HANDLE; }
    if (terrainShadowPipelineLayout_) { vkDestroyPipelineLayout(device, terrainShadowPipelineLayout_, nullptr); terrainShadowPipelineLayout_ = VK_NULL_HANDLE; }
    if (displacementShadowPipeline_) { vkDestroyPipeline(device, displacementShadowPipeline_, nullptr); displacementShadowPipeline_ = VK_NULL_HANDLE; }
    if (displacementShadowSunPipeline_) { vkDestroyPipeline(device, displacementShadowSunPipeline_, nullptr); displacementShadowSunPipeline_ = VK_NULL_HANDLE; }
    if (displacementShadowPipelineLayout_) { vkDestroyPipelineLayout(device, displacementShadowPipelineLayout_, nullptr); displacementShadowPipelineLayout_ = VK_NULL_HANDLE; }
    if (shadowSkinnedSunPipeline_) { vkDestroyPipeline(device, shadowSkinnedSunPipeline_, nullptr); shadowSkinnedSunPipeline_ = VK_NULL_HANDLE; }
    if (shadowPipelineLayout_) { vkDestroyPipelineLayout(device, shadowPipelineLayout_, nullptr); shadowPipelineLayout_ = VK_NULL_HANDLE; }
    if (shadowSkinnedPipeline_) { vkDestroyPipeline(device, shadowSkinnedPipeline_, nullptr); shadowSkinnedPipeline_ = VK_NULL_HANDLE; }
    if (shadowSkinnedPipelineLayout_) { vkDestroyPipelineLayout(device, shadowSkinnedPipelineLayout_, nullptr); shadowSkinnedPipelineLayout_ = VK_NULL_HANDLE; }

    textures_.clear();
    destroyPresentSemaphores();
    for (int i = 0; i < kMaxFrames; i++) {
        if (imageAvailableSemaphores_[i]) { vkDestroySemaphore(device, imageAvailableSemaphores_[i], nullptr); imageAvailableSemaphores_[i] = VK_NULL_HANDLE; }
    }
    uniformBuffers_.clear();
    instanceBuffers_.clear();
    materialBuffers_.clear();
    if (descriptorPool_) { vkDestroyDescriptorPool(device, descriptorPool_, nullptr); descriptorPool_ = VK_NULL_HANDLE; }
    if (descriptorSetLayout_) { vkDestroyDescriptorSetLayout(device, descriptorSetLayout_, nullptr); descriptorSetLayout_ = VK_NULL_HANDLE; }
    if (boneDescriptorSetLayout_) { vkDestroyDescriptorSetLayout(device, boneDescriptorSetLayout_, nullptr); boneDescriptorSetLayout_ = VK_NULL_HANDLE; }
    
    destroySolidTexture(defaultTex_);
    destroySolidTexture(defaultNormalTex_);
    destroySolidTexture(defaultOrmTex_);
    destroySolidTexture(defaultBlackTex_);

    cleanedUp_ = true;
}

// VSync: FIFO (czeka na odświeżenie monitora), Mailbox (bez rwania obrazu, najnowsza klatka), Immediate (bez
// czekania - może rwać obraz). Zmiana wymaga nowego swapchaina.
void Renderer::RendererImpl::setPresentMode(PresentMode mode) {
    if (std::getenv("ENGINE_NOVSYNC") || Benchmark::requested()) mode = PresentMode::Immediate;   // pomiary: wygrywa z grą
    if (presentMode_ == mode) return;
    presentMode_ = mode;
    if (swapchain_ && vulkanContext_) {
        // recreateSwapChain() sam czeka na GPU przed zniszczeniem zasobów.
        swapchain_->setPresentMode(mode == PresentMode::Immediate ? VK_PRESENT_MODE_IMMEDIATE_KHR :
                                   mode == PresentMode::Mailbox ? VK_PRESENT_MODE_MAILBOX_KHR :
                                   VK_PRESENT_MODE_FIFO_KHR);
        recreateSwapChain();
    }
}

// Tryb siatki: potoki G-Buffera z innym polygonMode - trzeba je zbudować od nowa.
void Renderer::RendererImpl::setWireframeEnabled(bool enabled) {
    if (wireframeEnabled_ == enabled) return;
    wireframeEnabled_ = enabled;
    rebuildGBufferPipelines();
}

// Podgląd danych. Przełączenie overdrawu zmienia mieszanie celu 1 G-Buffera (gbufferPipelineBase) - przebudowa
// potoków zwykłych siatek; potoki materiałów (teren) przebudowuje Engine::setRenderDebugView przez MaterialSystem.
void Renderer::RendererImpl::setDebugView(RenderDebugView view) {
    if (view == RenderDebugView::Overdraw && !vulkanContext_->isIndependentBlendSupported()) {
        LOG_WARN("Podgląd overdrawu wymaga independentBlend - karta go nie ma");
        return;
    }
    const bool overdrawChanged = (view == RenderDebugView::Overdraw) != (debugView_ == RenderDebugView::Overdraw);
    debugView_ = view;
    if (overdrawChanged && gbufferPipeline_) rebuildGBufferPipelines();
}

// Niszczy potoki G-Buffera zwykłych siatek i ich layouty (po waitIdle - mogą być w użyciu) i buduje nowe
// z bieżącymi ustawieniami (siatka, licznik overdrawu).
void Renderer::RendererImpl::rebuildGBufferPipelines() {
    waitIdle();
    VkDevice device = vulkanContext_->device();
    for (VkPipeline* pipeline : {&gbufferPipeline_, &gbufferDoubleSidedPipeline_, &gbufferSkinnedPipeline_}) {
        if (*pipeline) vkDestroyPipeline(device, *pipeline, nullptr);
        *pipeline = VK_NULL_HANDLE;
    }
    // create*Pipeline() tworzą też nowe layouty — stare trzeba zniszczyć, inaczej wyciekają.
    for (VkPipelineLayout* layout : {&gbufferPipelineLayout_, &gbufferSkinnedPipelineLayout_}) {
        if (*layout) vkDestroyPipelineLayout(device, *layout, nullptr);
        *layout = VK_NULL_HANDLE;
    }
    createGBufferPipeline();
    createGBufferSkinnedPipeline();
}

// Przepisuje światła sceny (najwyżej kMaxLights) do formatu tablicy świateł w UBO. Mapy cieni (kaskady słońca,
// ćwiartki atlasu dla świateł lokalnych) przydziela potem co klatkę assignShadowSlots.
void Renderer::RendererImpl::setLights(const std::vector<SceneLight>& lights) {
    // Renderer otrzymuje gotowy batch swiatel z ECS i konwertuje go
    // do formatu UBO wykorzystywanego przez deferred/PBR pass.
    storedLightCount_ = 0;
    memset(storedLights_, 0, sizeof(storedLights_));

    // Kierunkowe najpierw (shadery liczą je zawsze: numery 0..directionalLightCount-1), potem lokalne - te trafiają
    // do list klastrów. Kolejność w obrębie grupy - jak w scenie (pierwsze słońce dostaje kaskady cieni).
    std::vector<const SceneLight*> ordered;
    ordered.reserve(lights.size());
    for (const auto& l : lights) if (l.type == SceneLightType::Directional) ordered.push_back(&l);
    for (const auto& l : lights) if (l.type != SceneLightType::Directional) ordered.push_back(&l);
    if (ordered.size() > static_cast<size_t>(kMaxLights) && !lightLimitWarned_) {
        LOG_WARN("Scena ma {} świateł - renderer bierze pierwsze {} (kMaxLights)", ordered.size(), kMaxLights);
        lightLimitWarned_ = true;
    }
    for (const SceneLight* srcPtr : ordered) {
        if (storedLightCount_ >= kMaxLights) {
            break;
        }
        const SceneLight& src = *srcPtr;

        auto& dst = storedLights_[storedLightCount_];
        storedLightShadows_[storedLightCount_] = src.castShadows;
        storedLightPriority_[storedLightCount_] = src.shadowPriority;
        storedLightIds_[storedLightCount_] = src.id != 0 ? src.id : storedLightCount_ + 1u;
        dst.position[3] = -1.0f;   // warstwę mapy cieni przydziela assignShadowSlots (co klatkę)
        dst.params[3] = 1.0f;
        dst.position[0] = src.position.x;
        dst.position[1] = src.position.y;
        dst.position[2] = src.position.z;

        Vec3 dir = normalize(src.direction);
        dst.direction[0] = dir.x;
        dst.direction[1] = dir.y;
        dst.direction[2] = dir.z;

        dst.color[0] = src.color.x;
        dst.color[1] = src.color.y;
        dst.color[2] = src.color.z;
        dst.color[3] = src.intensity;

        // Rozmiar źródła dla miękkich cieni RT (lightSourceSize w light_types.slang): słońce - tangens promienia
        // kątowego w params.x (u świateł kierunkowych nieużywane), lokalne - promień w lightViewProj[1] na przekątnej
        // (ta macierz jest u nich wolna, element 0 to siła cienia z atlasu).
        switch (src.type) {
        case SceneLightType::Directional:
            dst.direction[3] = 1.0f;
            dst.params[3] = 1.0f;   // faktyczną liczbę kaskad wpisuje assignShadowSlots
            dst.params[0] = std::tan(radians(src.sourceSize >= 0.0f ? src.sourceSize : kDefaultSunAngularRadiusDeg));
            break;
        case SceneLightType::Point:
            dst.direction[3] = 2.0f;
            dst.params[2] = src.range;
            dst.lightViewProj[1].values[5] = src.sourceSize >= 0.0f ? src.sourceSize : kDefaultLightSourceRadius;
            break;
        case SceneLightType::Spot:
            dst.direction[3] = 3.0f;
            dst.params[0] = std::cos(src.innerAngleDeg * PI / 180.0f);
            dst.params[1] = std::cos(src.outerAngleDeg * PI / 180.0f);
            dst.params[2] = src.range;
            dst.lightViewProj[1].values[5] = src.sourceSize >= 0.0f ? src.sourceSize : kDefaultLightSourceRadius;
            break;
        }

        storedLightCount_++;
    }
}

// Dodatek renderowania (niebo, GUI, cząsteczki...) po nazwie; nullptr - nie ma takiego.
IRenderFeature* Renderer::RendererImpl::getFeature(const std::string& name) {
    for (auto& f : features_) {
        if (f->getName() == name) return f.get();
    }
    return nullptr;
}

// Usuwa dodatek renderowania po nazwie (wzorzec erase-remove).
void Renderer::RendererImpl::removeFeature(const std::string& name) {
    auto it = std::remove_if(features_.begin(), features_.end(),
        [&name](const std::shared_ptr<IRenderFeature>& f) {
            return f->getName() == name;
        });
    features_.erase(it, features_.end());
}

// Bufory na klatkę w locie: UBO (stałe klatki), macierze instancji i rekordy materiałów - w pamięci widocznej dla
// CPU, zapis wprost.
void Renderer::RendererImpl::createUniformBuffers() {
    const VkDeviceSize bufferSize = sizeof(GlobalUBO);
    uniformBuffers_.resize(kMaxFrames);
    instanceBuffers_.resize(kMaxFrames);
    materialBuffers_.resize(kMaxFrames);
    for (int i = 0; i < kMaxFrames; i++) {
        uniformBuffers_[i] = std::make_unique<VulkanBuffer>(
            vulkanContext_, bufferSize, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        // Dane instancji (GpuInstanceData): 80 B na obiekt, 5 MB na klatkę. Pamięć widoczna dla CPU - zapis wprost, bez kopii.
        instanceBuffers_[i] = std::make_unique<VulkanBuffer>(
            vulkanContext_, VkDeviceSize{kMaxInstancesPerFrame} * sizeof(GpuInstanceData), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        // Rekordy materiałów (GpuMaterialData): 240 B na RÓŻNY materiał w klatce, ok. 2 MB na klatkę.
        materialBuffers_[i] = std::make_unique<VulkanBuffer>(
            vulkanContext_, VkDeviceSize{kMaxMaterialsPerFrame} * sizeof(GpuMaterialData), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        // Światła klatki (LightData, 320 B; 256 świateł = 80 KB) i listy klastrów (VRAM, zapisuje compute; ok. 880 KB).
        lightBuffers_.push_back(std::make_unique<VulkanBuffer>(
            vulkanContext_, VkDeviceSize{kMaxLights} * sizeof(LightData), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT));
        clusterBuffers_.push_back(std::make_unique<VulkanBuffer>(
            vulkanContext_, VkDeviceSize{kLightClusterCount} * kLightClusterStride * sizeof(uint32_t),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
    }
    const char* inst = std::getenv("ENGINE_INSTANCING");
    instancingEnabled_ = !(inst && inst[0] == '0');
    if (const char* shot = std::getenv("ENGINE_SCREENSHOT")) screenshotPath_ = shot;
    if (const char* t = std::getenv("ENGINE_SCREENSHOT_TIME")) screenshotTime_ = std::atof(t);
    screenshotStartTicks_ = SDL_GetTicks();
}

// Czy w tej klatce zrobić zrzut ekranu (ENGINE_SCREENSHOT): ścieżka podana, jeszcze nie zrobiony, minął czas startu.
bool Renderer::RendererImpl::screenshotDue() const {
    if (screenshotPath_.empty() || screenshotDone_ || screenshotBuffer_) return false;
    return static_cast<double>(SDL_GetTicks() - screenshotStartTicks_) / 1000.0 >= screenshotTime_;
}

// Kopia gotowego obrazu swapchaina do bufora hosta (przed przejściem do prezentacji).
void Renderer::RendererImpl::recordScreenshotCopy(VkCommandBuffer cmd, uint32_t imageIndex) {
    const VkExtent2D ext = swapchain_->extent();
    const VkDeviceSize bytesPerPixel = swapchain_->imageFormat() == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4;   // scRGB: 4 x 16 bit
    screenshotBuffer_ = std::make_unique<VulkanBuffer>(vulkanContext_, VkDeviceSize{ext.width} * ext.height * bytesPerPixel,
                                                       VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                                           VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    const VkImage image = swapchain_->images()[imageIndex];
    vk::imageBarrier(cmd, {.image = image,
                           .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT});
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {ext.width, ext.height, 1};
    vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, screenshotBuffer_->handle(), 1, &region);
    vk::imageBarrier(cmd, {.image = image,
                           .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COPY_BIT, .srcAccess = VK_ACCESS_2_NONE,
                           .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .dstAccess = VK_ACCESS_2_NONE});
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT,
                      VK_ACCESS_2_HOST_READ_BIT);
}

namespace {
// Liczba zmiennoprzecinkowa połówkowej precyzji (16 bit: znak, 5 bitów wykładnika, 10 bitów mantysy) -> float.
float halfToFloat(uint16_t h) {
    const uint32_t sign = (h >> 15) & 1u, exponent = (h >> 10) & 31u, mantissa = h & 1023u;
    float v;
    if (exponent == 0) v = std::ldexp(static_cast<float>(mantissa), -24);              // liczby bardzo małe
    else if (exponent == 31) v = mantissa ? 0.0f : 65504.0f;                          // nieskończoność/NaN - obcięte
    else v = std::ldexp(static_cast<float>(mantissa + 1024u), static_cast<int>(exponent) - 25);
    return sign ? -v : v;
}

// Kolor liniowy 0..1 -> bajt sRGB (krzywa jak w swapchainie *_SRGB), wartości spoza zakresu obcięte.
uint8_t linearToSrgb8(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    const float s = c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    return static_cast<uint8_t>(s * 255.0f + 0.5f);
}

// Odwrotność krzywej PQ (HDR10): wartość 0..1 -> jasność względna 0..1 (1 = 10 000 nitów).
float decodePq(float e) {
    const float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
    const float p = std::pow(std::max(e, 0.0f), 1.0f / m2);
    return std::pow(std::max(p - c1, 0.0f) / (c2 - c3 * p), 1.0f / m1);
}
} // namespace

// Czeka na koniec klatki ze zrzutem (jednorazowo - tylko wtedy CPU stoi) i zapisuje PNG. Obraz HDR (scRGB, HDR10)
// zamieniamy na zwykły sRGB: biel papieru = biel PNG, jaśniejsze miejsca są obcinane (PNG nie ma jasności > 1).
void Renderer::RendererImpl::saveScreenshot(uint64_t timelineValue) {
    screenshotDone_ = true;
    vulkanContext_->graphicsTimeline().wait(timelineValue);
    const VkExtent2D ext = swapchain_->extent();
    ImageRgba img;
    img.width = ext.width;
    img.height = ext.height;
    img.pixels.resize(size_t{ext.width} * ext.height * 4);
    const auto* src = static_cast<const uint8_t*>(screenshotBuffer_->map());
    const VkFormat format = swapchain_->imageFormat();
    const size_t pixelCount = size_t{ext.width} * ext.height;
    const float paperWhite = effectiveHdrPaperWhiteNits();   // ta sama biel, którą dostał przebieg końcowy
    if (format == VK_FORMAT_R16G16B16A16_SFLOAT) {
        // scRGB: liniowy, 1,0 = 80 nitów -> dzielimy przez biel papieru (w jednostkach 80 nitów).
        const float scale = 80.0f / paperWhite;
        for (size_t i = 0; i < pixelCount; i++) {
            uint16_t h[4];
            std::memcpy(h, src + i * 8, sizeof(h));
            for (int c = 0; c < 3; c++) img.pixels[i * 4 + c] = linearToSrgb8(halfToFloat(h[c]) * scale);
            img.pixels[i * 4 + 3] = 255;
        }
    } else if (format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 || format == VK_FORMAT_A2R10G10B10_UNORM_PACK32) {
        // HDR10: PQ -> nity -> względem bieli papieru, barwy BT.2020 -> sRGB/BT.709 (odwrotna macierz z tonemap.slang).
        const bool redLow = format == VK_FORMAT_A2B10G10R10_UNORM_PACK32;   // A2B10G10R10: czerwony w najniższych bitach
        const float m[3][3] = {{1.6605f, -0.5876f, -0.0728f}, {-0.1246f, 1.1329f, -0.0083f}, {-0.0182f, -0.1006f, 1.1187f}};
        const float scale = 10000.0f / paperWhite;
        for (size_t i = 0; i < pixelCount; i++) {
            uint32_t v;
            std::memcpy(&v, src + i * 4, sizeof(v));
            const float lo = decodePq(static_cast<float>(v & 1023u) / 1023.0f) * scale;
            const float g = decodePq(static_cast<float>((v >> 10) & 1023u) / 1023.0f) * scale;
            const float hi = decodePq(static_cast<float>((v >> 20) & 1023u) / 1023.0f) * scale;
            const float rgb2020[3] = {redLow ? lo : hi, g, redLow ? hi : lo};
            for (int c = 0; c < 3; c++)
                img.pixels[i * 4 + c] = linearToSrgb8(m[c][0] * rgb2020[0] + m[c][1] * rgb2020[1] + m[c][2] * rgb2020[2]);
            img.pixels[i * 4 + 3] = 255;
        }
    } else {
        const bool bgra = format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_B8G8R8A8_UNORM;
        for (size_t i = 0; i < img.pixels.size(); i += 4) {
            img.pixels[i + 0] = src[i + (bgra ? 2 : 0)];
            img.pixels[i + 1] = src[i + 1];
            img.pixels[i + 2] = src[i + (bgra ? 0 : 2)];
            img.pixels[i + 3] = 255;
        }
    }
    if (saveImageRgbaPng(screenshotPath_, img)) LOG_INFO("Zrzut ekranu zapisany: {} ({}x{})", screenshotPath_, ext.width, ext.height);
    else LOG_ERROR("Nie udało się zapisać zrzutu ekranu: {}", screenshotPath_);
    screenshotBuffer_.reset();
}

// Miejsce na `count` macierzy w buforze instancji tej klatki; `base` - numer pierwszej (shader czyta
// instances[base + SV_InstanceID]). nullptr - bufor pełny, paczki rysuje się wtedy pojedynczo.
GpuInstanceData* Renderer::RendererImpl::allocateInstances(uint32_t count, uint32_t& base) {
    if (count > kMaxInstancesPerFrame - instancesUsed_) return nullptr;
    auto* mapped = static_cast<GpuInstanceData*>(instanceBuffers_[currentFrame_]->map());
    if (!mapped) return nullptr;
    base = instancesUsed_;
    instancesUsed_ += count;
    return mapped + base;
}

// Wypełnia UBO klatki (GlobalUBO, w shaderach `globals.slang`): kamera, macierze kaskad cieni, światła, mgła, niebo,
// ustawienia AO. Zapis do bufora slotu tej klatki - GPU skończyło go czytać (czekaliśmy na timeline).
void Renderer::RendererImpl::updateUniformBuffer(const RenderView& view) {
    GlobalUBO ubo{};
    ubo.view = view.view;
    ubo.proj = view.projection;
    ubo.invViewProj = inverse(multiply(ubo.proj, ubo.view));
    // Narożniki bryły widzenia raz na klatkę (z tej samej odwrotności co UBO) - potrzebne do podziału kaskad
    // i do macierzy każdego światła kierunkowego.
    const std::array<Vec3, 8> cameraCorners = buildCameraFrustumCorners(ubo.invViewProj);
    std::memcpy(ubo.camRight, &view.cameraRight, sizeof(Vec3));
    std::memcpy(ubo.camUp, &view.cameraUp, sizeof(Vec3));
    std::memcpy(ubo.cameraPos, &view.cameraPosition, sizeof(Vec3));
    
    ubo.lightingEnabled = lightingEnabled_ ? 1u : 0u;
    ubo.fowEnabled = fowEnabled_ ? 1u : 0u;
    ubo.fowOriginX = fowOriginX_;
    ubo.fowOriginZ = fowOriginZ_;
    ubo.fowSize = fowSize_;
    ubo.fowExplored = fowExplored_;
    ubo.fowTextureIndex = fowBindless_[currentFrame_];
    ubo.aoEnabled = aoActive() && (lightingEnabled_ || debugView_ == RenderDebugView::AmbientOcclusion) ? 1u : 0u;
    ubo.debugView = static_cast<uint32_t>(debugView_);
    ubo.aoTextureIndex = aoActive() ? ensureBindlessIndex("gtao") : 0u;
    ubo.aoTexelX = aoWidth_ ? 1.0f / static_cast<float>(aoWidth_) : 0.0f;
    ubo.aoTexelY = aoHeight_ ? 1.0f / static_cast<float>(aoHeight_) : 0.0f;
    // Szkło czyta kopię sceny tylko w klatkach, w których jest robiona (copySceneColor).
    ubo.sceneColorTextureIndex = sceneColorNeeded_ ? ensureBindlessIndex("ocean_scene_color") : 0u;
    ubo.screenTexelX = 1.0f / static_cast<float>(std::max(1u, swapchain_->extent().width));
    ubo.screenTexelY = 1.0f / static_cast<float>(std::max(1u, swapchain_->extent().height));
    // Czas dla animowanych materiałów; shader bierze frac(prędkość * czas), więc duże wartości nie psują UV.
    static const auto start = std::chrono::steady_clock::now();
    ubo.timeSeconds = std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
    ubo.iblEnabled = iblActive() ? 1u : 0u;
    ubo.iblMaxLod = static_cast<float>(kIblMipLevels - 1);
    ubo.iblIntensity = iblIntensity_;
    ubo.ambientShIndex = ambientShActive() ? ensureBindlessIndex("ibl_ambient_sh") : 0xFFFFFFFFu;
    ubo.shadowsEnabled = shadowsEnabled() ? 1u : 0u;
    ubo.ambientStrength = ambientStrength_;
    ubo.lightCount = std::min(storedLightCount_, (uint32_t)kMaxLights);
    assignShadowSlots(view.cameraPosition);
    ubo.directionalShadowCascadeCount = activeShadowCascades_;
    ubo.shadowFilterQuality = shadowPcfLevel_;
    {
        // Głębokości bliskiej i dalekiej płaszczyzny kamery (do podziału kaskad).
        const auto& corners = cameraCorners;
        const float nearDepth = std::abs(transformPoint(view.view, corners[0]).z);
        const float cameraFar = std::abs(transformPoint(view.view, corners[4]).z);
        float start = dirShadowStart_;
        float far = std::min(cameraFar, dirShadowHalfSize_);
        if (dirShadowStart_ <= 0.0f && visDepthValid_) {
            // Gra nie ustawiła początku kaskad - dopasowanie automatyczne: kaskady od najbliższej widocznej
            // geometrii, a zasięg (halfSize) liczony od niej, a nie od kamery.
            start = std::max(nearDepth, visMinDepth_);
            far = std::min({cameraFar, visMaxDepth_, start + dirShadowHalfSize_});
            far = std::max(far, start + 1.0f);
        }
        shadowFarDepth_ = far;
        computeCascadeSplits(nearDepth, start, far);
    }
    for (uint32_t i = 0; i < activeShadowCascades_; ++i) {
        ubo.directionalShadowSplits[i] = dirShadowSplitDepths_[i];
    }
    std::memcpy(ubo.ambientColor, ambientColor_, sizeof(ambientColor_));
    ubo.ambientColor[3] = 1.0f;
    std::memcpy(ubo.ambientGroundColor, hemisphereAmbient_ ? ambientGroundColor_ : ambientColor_, sizeof(ambientGroundColor_));
    ubo.ambientGroundColor[3] = 1.0f;

    ubo.fogColor[0] = fogColor_[0];
    ubo.fogColor[1] = fogColor_[1];
    ubo.fogColor[2] = fogColor_[2];
    ubo.fogColor[3] = 1.0f;
    ubo.fogStart = fogStart_;
    ubo.fogEnd = fogEnd_;
    ubo.fogDensity = fogDensity_;
    ubo.fogEnabled = fogEnabled_ ? 1u : 0u;
    ubo.windTime = windTime_;
    ubo.windStrength = windStrength_;

    for (uint32_t i = 0; i < ubo.lightCount; i++) {
        LightData& l = storedLights_[i];
        uint32_t type = (uint32_t)l.direction[3];
        Vec3 lPos = {l.position[0], l.position[1], l.position[2]};
        Vec3 lDir = {l.direction[0], l.direction[1], l.direction[2]};
        
        if (type == 1) { // Directional
            auto frustumCorners = cameraCorners;   // kopia - niżej przycinana do zasięgu cieni
            const float nearDepth = std::abs(transformPoint(view.view, frustumCorners[0]).z);
            for (int corner = 4; corner < 8; ++corner) {
                const Vec3 ray = frustumCorners[corner] - view.cameraPosition;
                const Vec3 farViewPosition = transformPoint(view.view, frustumCorners[corner]);
                const float farViewDepth = std::abs(farViewPosition.z);
                if (farViewDepth > shadowFarDepth_) {
                    // Kaskady i shader wybierają zakres według głębokości widoku,
                    // więc również narożniki frustum muszą być przycinane tą miarą.
                    frustumCorners[corner] = view.cameraPosition + ray * (shadowFarDepth_ / farViewDepth);
                }
            }
            // Narożniki dalekiej płaszczyzny leżą teraz na głębokości farUsed; punkt na promieniu
            // z parametrem t ma głębokość nearDepth + t * (farUsed - nearDepth).
            const float farUsed = std::abs(transformPoint(view.view, frustumCorners[4]).z);
            auto depthToT = [&](float depth) {
                return std::clamp((depth - nearDepth) / std::max(farUsed - nearDepth, 0.001f), 0.0f, 1.0f);
            };
            // Kierunek mapy cieni = bieżący kierunek światła (płynny ruch cieni razem ze słońcem).
            const Vec3 shadowDir = normalize(lDir);
            float previousSplit = depthToT(dirShadowSplitStart_);
            float lastReceiverNear = 0.0f, lastSplitFar = 1.0f;
            for (uint32_t cascade = 0; cascade < activeShadowCascades_; ++cascade) {
                const float splitFar = depthToT(dirShadowSplitDepths_[cascade]);
                l.lightViewProj[cascade] = buildDirectionalCascadeMatrix(frustumCorners, shadowDir, previousSplit, splitFar);
                // Odbiorcy tej kaskady (shadow_pcf.slang): kaskada 0 - od kamery (bliżej niż start też jej używa),
                // dalsze - od 90% poprzedniej (tam shader miesza obie).
                float receiverNear = 0.0f;
                if (cascade > 0) {
                    const float prevNear = cascade >= 2 ? dirShadowSplitDepths_[cascade - 2] : 0.0f;
                    receiverNear = depthToT(prevNear + (dirShadowSplitDepths_[cascade - 1] - prevNear) * 0.9f);
                }
                buildCascadeReceivers(cascadeReceivers_[i][cascade], frustumCorners, receiverNear, splitFar,
                                      l.lightViewProj[cascade], shadowDir);
                lastReceiverNear = receiverNear;
                lastSplitFar = splitFar;
                previousSplit = splitFar;
            }
            reuseFarCascade(i, l, frustumCorners, lastReceiverNear, lastSplitFar, shadowDir);
            Profiler::get().count("daleka kaskada z poprzedniej klatki (procent)", farCascadeReused_[i] ? 100.0 : 0.0);
        } else if (type == 3) { // Spot
            Vec3 target = lPos + lDir;
            Vec3 up = std::abs(lDir.y) > 0.99f ? Vec3{1,0,0} : Vec3{0,1,0};
            Matrix4 lView = lookAt(lPos, target, up);
            float outerAngle = std::acos(l.params[1]) * 2.0f;
            Matrix4 lProj = perspective(outerAngle, 1.0f, 0.1f, l.params[2] * kLightReachFactor);
            l.lightViewProj[0] = multiply(lProj, lView);
        } else if (type == 2) { // Point
            // Cień światła punktowego to kostka 6 widoków (pointShadowFaceMatrix w renderer_shadow_pass.cpp,
            // shader sam wybiera ścianę). Ta macierz zostaje tylko dla zgodności układu LightData.
            Vec3 target = {lPos.x, 0.0f, lPos.z};
            Matrix4 lView = lookAt(lPos, target, Vec3{0, 0, 1});
            Matrix4 lProj = perspective(radians(120.0f), 1.0f, 0.1f, l.params[2] * kLightReachFactor);
            l.lightViewProj[0] = multiply(lProj, lView);
        } else {
            l.lightViewProj[0] = Matrix4::identity();
        }
    }

    uploadLights(ubo, view);
    // Śledzenie promieni: które wyniki RT czyta deferred (rt_lighting.slang) i gdzie leżą w tablicy bindless.
    ubo.rtFlags = (rtLightingActive() ? 1u : 0u) | (rtShadowsActive() ? 2u : 0u) | (rtReflectionsActive() ? 4u : 0u) |
                  (rtShadowsActive() && rtSoftShadows_ ? 8u : 0u);
    ubo.rtReflectionTextureIndex = rtReflectionsActive() ? ensureBindlessIndex("rt_reflections") : 0u;
    ubo.rtShadowTextureIndex = rtShadowsActive() ? ensureBindlessIndex("rt_shadows") : 0u;
    ubo.rtShadowWindowTextureIndex = rtShadowsActive() && rtSoftShadows_ ? ensureBindlessIndex("rt_shadow_window") : 0u;
    ubo.rtLightingTextureIndex = rtLightingActive() ? ensureBindlessIndex("rt_lighting") : 0u;
    ubo.rtLightingTexelX = rtGiWidth_ ? 1.0f / static_cast<float>(rtGiWidth_) : 0.0f;
    ubo.rtLightingTexelY = rtGiHeight_ ? 1.0f / static_cast<float>(rtGiHeight_) : 0.0f;
    uniformBuffers_[currentFrame_]->upload(&ubo, sizeof(ubo));
    frameUbo_ = ubo;

    // Obszary cieni tej klatki - w następnej ekstrakcja odrzuci nimi komórki obiektów, które nie mogą rzucić
    // cienia w kadr (ShadowCullVolumes).
    shadowCullVolumes_.valid = true;
    shadowCullVolumes_.shadowsEnabled = shadowsEnabled();
    // Geometria poza kadrem do BVH: w zasięgu cieni słońca (gra dopasowuje go do swojej skali), ENGINE_RT_REACH wygrywa.
    static const float rtReachOverride = [] {
        const char* v = std::getenv("ENGINE_RT_REACH");
        return v ? static_cast<float>(std::atof(v)) : -1.0f;
    }();
    shadowCullVolumes_.rayTracingReach = rtAnyActive() ? (rtReachOverride >= 0.0f ? rtReachOverride : dirShadowHalfSize_) : 0.0f;
    shadowCullVolumes_.cameraView = view.view;
    shadowCullVolumes_.sunCascades.clear();
    shadowCullVolumes_.sunReceivers.clear();
    shadowCullVolumes_.localLights.clear();
    for (const ShadowCaster& caster : shadowCasters_) {
        const LightData& l = storedLights_[caster.lightIndex];
        if (caster.atlasSlot < 0) {
            for (uint32_t c = 0; c < caster.cascadeCount; ++c) {
                // Kaskada użyta ponownie: komórki dostają macierz, jaką miałaby w tej klatce (następne rysowanie
                // będzie z nowego widoku), nie starą z mapy.
                const bool reused = c + 1 == caster.cascadeCount && farCascadeReused_[caster.lightIndex];
                shadowCullVolumes_.sunCascades.push_back(reused ? farCascadeFresh_[caster.lightIndex] : l.lightViewProj[c]);
                // ENGINE_SHADOW_RECEIVER_CULL=0 (renderer_shadow_pass.cpp) - bez odbiorców także w komórkach.
                static const bool receiverCull = [] {
                    const char* v = std::getenv("ENGINE_SHADOW_RECEIVER_CULL");
                    return !(v && v[0] == '0');
                }();
                shadowCullVolumes_.sunReceivers.push_back(receiverCull ? cascadeReceivers_[caster.lightIndex][c]
                                                                       : CascadeReceivers{});
            }
        } else {
            shadowCullVolumes_.localLights.push_back({{l.position[0], l.position[1], l.position[2]}, l.params[2] * kLightReachFactor});
        }
    }
}

// Najdalsza kaskada słońca co farCascadeInterval_ klatek (FarCascadeCache w renderer_impl.h). Daleka kaskada
// obejmuje duży obszar w małej rozdzielczości: przesunięcie kamery albo słońca o klatkę zmienia w niej mniej niż
// teksel, a jej rysowanie (wszystkie dalekie drzewa) to sporo pracy GPU. Ponownie używamy mapy tylko, gdy wszyscy
// odbiorcy tej kaskady z nowego widoku leżą w obszarze, dla którego ją rysowano - inaczej na jej skraju zabrakłoby
// casterów. l.lightViewProj[ostatnia] dostaje wtedy starą macierz (shader czyta mapę tak, jak ją narysowano).
void Renderer::RendererImpl::reuseFarCascade(uint32_t lightIndex, LightData& l, const std::array<Vec3, 8>& frustumCorners,
                                             float receiverNear, float splitFar, const Vec3& shadowDir) {
    static const uint32_t interval = [] {
        const char* v = std::getenv("ENGINE_SHADOW_FAR_INTERVAL");
        const int n = v ? std::atoi(v) : 2;
        return static_cast<uint32_t>(std::max(1, n));
    }();
    const uint32_t last = activeShadowCascades_ - 1;
    FarCascadeCache& cache = farCascade_[lightIndex];
    farCascadeReused_[lightIndex] = false;
    farCascadeFresh_[lightIndex] = l.lightViewProj[last];
    if (interval <= 1 || activeShadowCascades_ < 2 || !shadowsEnabled()) {
        cache.valid = false;
        return;
    }
    // Słońce przesunięte o więcej niż 0,1 stopnia (przyspieszony czas) - cienie zmieniłyby kierunek skokiem.
    constexpr float kMaxSunTurnCos = 0.9999985f;
    if (cache.valid && cache.cascadeCount == activeShadowCascades_ && cache.age + 1 < interval &&
        dot(cache.direction, shadowDir) > kMaxSunTurnCos) {
        // Odbiorcy z nowego widoku w przestrzeni starej mapy: w obszarze, dla którego zebrano casterów (zapas
        // kFarCascadeReuseMargin + połowa zwykłego marginesu 16 tekseli), i w kwadracie mapy.
        CascadeReceivers now;
        buildCascadeReceivers(now, frustumCorners, receiverNear, splitFar, cache.matrix, shadowDir);
        const float texel = 2.0f / static_cast<float>(kShadowMapSize);
        bool inSquare = now.count >= 3;
        for (int k = 0; k < now.count; ++k)
            inSquare = inSquare && std::abs(now.hull[2 * k]) <= 1.0f - 2.0f * texel && std::abs(now.hull[2 * k + 1]) <= 1.0f - 2.0f * texel;
        // Głębokość: casterów zebrano z zapasem farCascadeDepthSlack (cullShadowCasters) - nowi odbiorcy mogą
        // sięgać o połowę tego zapasu dalej od słońca.
        CascadeReceivers deeper = cache.receivers;
        deeper.minLightDistance -= 0.5f * farCascadeDepthSlack(cache.matrix);
        if (inSquare && receiversInside(now, deeper, kFarCascadeReuseMargin + 8.0f * texel)) {
            l.lightViewProj[last] = cache.matrix;
            ++cache.age;
            farCascadeReused_[lightIndex] = true;
            return;
        }
    }
    cache.valid = true;
    cache.cascadeCount = activeShadowCascades_;
    cache.age = 0;
    cache.matrix = l.lightViewProj[last];
    cache.receivers = cascadeReceivers_[lightIndex][last];
    cache.direction = shadowDir;
}

// Pula i zestawy deskryptorów klatki (set 0): UBO, tablica tekstur bindless (UPDATE_AFTER_BIND - wolno podmieniać
// tekstury, gdy set jest podpięty), mapa cieni i bufor macierzy instancji. Jeden set na klatkę w locie.
void Renderer::RendererImpl::createDescriptorResources() {
    VkDevice device = vulkanContext_->device();
    
    VkDescriptorPoolSize poolSizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kMaxFrames},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, static_cast<uint32_t>(kMaxBindlessTextures * kMaxFrames + 2 * kMaxFrames)},   // + mapa cieni i mapa otoczenia
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4 * kMaxFrames}   // instancje (3), materiały (5), światła (6), klastry (7)
    };
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    poolInfo.poolSizeCount = 3;
    poolInfo.pPoolSizes = poolSizes;
    poolInfo.maxSets = kMaxFrames;
    if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptorPool_) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć puli deskryptorów");
    }

    // Set 0 i set 1 tworzymy wspólnymi funkcjami - ten sam układ obowiązuje w MaterialCompiler.
    descriptorSetLayout_ = createFrameDescriptorSetLayout(device, kMaxBindlessTextures);
    boneDescriptorSetLayout_ = createBoneDescriptorSetLayout(device);

    descriptorSets_.resize(kMaxFrames);
    std::vector<VkDescriptorSetLayout> layouts(kMaxFrames, descriptorSetLayout_);
    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descriptorPool_;
    allocInfo.descriptorSetCount = kMaxFrames;
    allocInfo.pSetLayouts = layouts.data();
    if (vkAllocateDescriptorSets(device, &allocInfo, descriptorSets_.data()) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się przydzielić zestawów deskryptorów");
    }

    for (int i = 0; i < kMaxFrames; i++) {
        VkDescriptorBufferInfo bufferInfo{};
        bufferInfo.buffer = uniformBuffers_[i]->handle();
        bufferInfo.offset = 0;
        bufferInfo.range = sizeof(GlobalUBO);

        VkDescriptorBufferInfo instanceInfo{};
        instanceInfo.buffer = instanceBuffers_[i]->handle();
        instanceInfo.offset = 0;
        instanceInfo.range = VK_WHOLE_SIZE;

        VkDescriptorBufferInfo materialInfo{};
        materialInfo.buffer = materialBuffers_[i]->handle();
        materialInfo.offset = 0;
        materialInfo.range = VK_WHOLE_SIZE;

        const VkDescriptorBufferInfo lightInfo{lightBuffers_[i]->handle(), 0, VK_WHOLE_SIZE};
        const VkDescriptorBufferInfo clusterInfo{clusterBuffers_[i]->handle(), 0, VK_WHOLE_SIZE};

        VkWriteDescriptorSet w[5]{};
        w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[0].dstSet = descriptorSets_[i];
        w[0].dstBinding = 0;
        w[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        w[0].descriptorCount = 1;
        w[0].pBufferInfo = &bufferInfo;
        w[1] = w[0];
        w[1].dstBinding = 3;
        w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w[1].pBufferInfo = &instanceInfo;
        w[2] = w[1];
        w[2].dstBinding = 5;
        w[2].pBufferInfo = &materialInfo;
        w[3] = w[1];
        w[3].dstBinding = 6;
        w[3].pBufferInfo = &lightInfo;
        w[4] = w[1];
        w[4].dstBinding = 7;
        w[4].pBufferInfo = &clusterInfo;
        vkUpdateDescriptorSets(device, 5, w, 0, nullptr);
    }
}

// Nowy rozmiar okna / tryb prezentacji / wyjście HDR: czekamy na GPU, niszczymy zasoby zależne od rozdzielczości (G-Buffer, obraz
// HDR, kopia sceny), odtwarzamy swapchain i tworzymy je od nowa w nowym rozmiarze.
void Renderer::RendererImpl::recreateSwapChain() {
    VkDevice device = vulkanContext_->device();
    vkDeviceWaitIdle(device);
    destroySceneColorResources();
    destroyHdrTargets();
    destroyBloomTargets();
    cleanupGBuffer();
    swapchain_->recreate(platform_->width(), platform_->height());
    destroyPresentSemaphores();
    createPresentSemaphores();
    createGBufferResources();
    createHdrTargets();
    createBloomTargets();
    createSceneColorResources();
    // Włączenie/wyłączenie HDR zmienia format obrazów swapchaina - potok końcowy musi pisać w nowym formacie.
    if (tonemapLayout_ && swapchain_->imageFormat() != tonemapPipelineFormat_) createTonemapPipeline();
}

VkCommandBuffer Renderer::RendererImpl::beginSingleTimeCommands() {
    return vk::beginOneTimeCommands(vulkanContext_->device(), vulkanContext_->commandPool());
}

void Renderer::RendererImpl::endSingleTimeCommands(VkCommandBuffer cmd) {
    vk::endOneTimeCommands(vulkanContext_->device(), vulkanContext_->commandPool(), vulkanContext_->graphicsQueue(), cmd);
}

// Semafory "obraz pobrany ze swapchaina" (jeden na klatkę w locie) i liczniki timeline - wartość timeline zapisana
// przy wysłaniu klatki mówi potem CPU, kiedy GPU skończyło z jej zasobami.
void Renderer::RendererImpl::createSyncObjects() {
    VkDevice device = vulkanContext_->device();

    VkSemaphoreCreateInfo semaphoreInfo{};
    semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    timelineCounters_.fill(0);
    for (auto& semaphore : imageAvailableSemaphores_) {
        if (vkCreateSemaphore(device, &semaphoreInfo, nullptr, &semaphore) != VK_SUCCESS)
            throw std::runtime_error("create acquire semaphore");
    }
    createPresentSemaphores();
}

// Semafor "obraz gotowy do pokazania" - jeden na OBRAZ swapchaina, nie na klatkę: prezentacja może trzymać
// semafor dłużej niż trwa nasza klatka, więc ponowne użycie wg klatki mogłoby zasygnalizować zajęty semafor.
void Renderer::RendererImpl::createPresentSemaphores() {
    VkDevice device = vulkanContext_->device();
    VkSemaphoreCreateInfo semaphoreInfo{};
    semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    const size_t imageCount = swapchain_->images().size();
    presentReadySemaphores_.assign(imageCount, VK_NULL_HANDLE);
    for (size_t i = 0; i < imageCount; i++) {
        if (vkCreateSemaphore(device, &semaphoreInfo, nullptr, &presentReadySemaphores_[i]) != VK_SUCCESS)
            throw std::runtime_error("create present semaphore");
    }
}

// Niszczy semafory prezentacji (przy zmianie swapchaina może zmienić się liczba obrazów).
void Renderer::RendererImpl::destroyPresentSemaphores() {
    VkDevice device = vulkanContext_->device();
    for (VkSemaphore sem : presentReadySemaphores_) if (sem) vkDestroySemaphore(device, sem, nullptr);
    presentReadySemaphores_.clear();
}

// Jeden bufor poleceń na klatkę w locie (kMaxFrames) - klatka N nagrywa swój, gdy GPU wykonuje jeszcze N-1 i N-2.
void Renderer::RendererImpl::createCommandBuffers() {
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = vulkanContext_->commandPool();
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = kMaxFrames;
    commandBuffers_.resize(kMaxFrames);
    vkAllocateCommandBuffers(vulkanContext_->device(), &allocInfo, commandBuffers_.data());
}


// Facade
Renderer::Renderer(
    Platform* platform,
    MaterialManager* materialManager,
    std::shared_ptr<VulkanContext> context,
    AssetRegistry* assetRegistry)
    : impl_(std::make_unique<RendererImpl>(platform, materialManager, context, assetRegistry)) {}
Renderer::~Renderer() = default;
bool Renderer::initialize(const std::string& appName, bool enableValidationLayers) {
    return impl_->initialize(appName, enableValidationLayers);
}
void Renderer::cleanup() { impl_->cleanup(); }
GpuProfileSnapshot Renderer::gpuProfile() const {
    return impl_->gpuProfile();
}

// Włącza pomiar czasów GPU w trakcie gry (panel debugowania), gdy nie włączyła go zmienna środowiskowa.
// Wyłączony profiler nie ma pul zapytań, więc można go podmienić między klatkami bez czekania na GPU.
// Nowy nie pisze raportu do logu co 3 s - wyniki pokazuje panel przez gpuProfile().
void Renderer::RendererImpl::enableGpuProfiling() {
    if (gpuProfiler_ && gpuProfiler_->enabled()) return;
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(vulkanContext_->physicalDevice(), &properties);
    gpuProfiler_ = std::make_unique<vk::GpuProfiler>(vulkanContext_->device(), properties.limits.timestampPeriod,
                                                     vulkanContext_->graphicsTimestampValidBits(), kMaxFrames, true);
    gpuProfiler_->setLogReport(false);
    if (const char* stats = std::getenv("ENGINE_GPU_STATS"); !(stats && stats[0] == '0'))
        gpuProfiler_->enableStatistics(vulkanContext_->pipelineStatisticsSupported());
}
void Renderer::enableGpuProfiling() { impl_->enableGpuProfiling(); }
void Renderer::setShadowFocus(const Vec3& focus) { impl_->setShadowFocus(focus); }
void Renderer::clearShadowFocus() { impl_->clearShadowFocus(); }
void Renderer::setBloomEnabled(bool enabled) { impl_->setBloomEnabled(enabled); }
bool Renderer::bloomEnabled() const { return impl_->bloomEnabled(); }
void Renderer::setSkyAmbient(bool enabled) { impl_->setSkyAmbient(enabled); }
bool Renderer::skyAmbient() const { return impl_->skyAmbient(); }
bool Renderer::imageBasedLightingEnabled() const { return impl_->imageBasedLightingEnabled(); }
void Renderer::render(RenderScene& s, const RenderView& v) {
    impl_->render(s, v);
}
void Renderer::addFeature(std::shared_ptr<IRenderFeature> feature) {
    impl_->addFeature(feature, this);
}
IRenderFeature* Renderer::getFeature(const std::string& name) {
    return impl_->getFeature(name);
}
void Renderer::removeFeature(const std::string& name) {
    impl_->removeFeature(name);
}
void Renderer::waitIdle() {
    if (impl_) impl_->waitIdle();
}
void Renderer::setJobSystem(JobSystem* jobs) {
    if (impl_) impl_->setJobSystem(jobs);
}
uint32_t Renderer::width() const { return impl_->extent().width; }
uint32_t Renderer::height() const { return impl_->extent().height; }
VkFormat Renderer::colorFormat() const { return impl_->colorFormat(); }
VkFormat Renderer::depthFormat() const { return impl_->depthFormat(); }
TextureHandle Renderer::loadTexture(const std::string& n, const std::string& p, bool m, bool disableAlpha) { return impl_->loadTexture(n, p, m, disableAlpha); }
TextureHandle Renderer::loadTextureFromMemory(const std::string& n, const std::vector<float>& d, uint32_t w, uint32_t h, bool m) { return impl_->loadTextureFromMemory(n, d, w, h, m); }
TextureHandle Renderer::loadTextureFromRgba8(const std::string& n, std::vector<uint8_t> pixels, uint32_t w, uint32_t h, bool m) { return impl_->loadTextureFromRgba8(n, std::move(pixels), w, h, m); }
TextureHandle Renderer::loadTextureFromRgba8Mips(const std::string& n, const std::vector<std::vector<uint8_t>>& levels, uint32_t w, uint32_t h) {
    return impl_->loadTextureFromRgba8Mips(n, levels, w, h);
}
bool Renderer::bakeImpostor(const ImpostorBakeRequest& request, ImpostorBakeResult& result) { return impl_->bakeImpostor(request, result); }
uint32_t Renderer::getTextureIndex(TextureHandle handle) const {
    return impl_->getTextureIndex(handle);
}

uint32_t Renderer::getTextureIndex(const std::string& name) const {
    return impl_->getTextureIndex(name);
}
// Obraz dodatku pod stałym numerem tablicy bindless (numer z nazwy), wpisany do setu jednej klatki.
uint32_t Renderer::bindFeatureImage(const std::string& name, uint32_t frameIndex, VkImageView view, VkSampler sampler,
                                    VkImageLayout layout) {
    const uint32_t index = impl_->ensureBindlessIndex(name);
    impl_->writeBindlessImage(frameIndex, index, view, sampler, layout);
    return index;
}
void Renderer::setClearColor(float r, float g, float b, float a) { impl_->clearColor_ = {{r,g,b,a}}; }
void Renderer::setPresentMode(PresentMode mode) { impl_->setPresentMode(mode); }
PresentMode Renderer::presentMode() const { return impl_->presentMode(); }
void Renderer::setShadowsEnabled(bool enabled) { impl_->setShadowsEnabled(enabled); }
bool Renderer::shadowsEnabled() const { return impl_->shadowsEnabled(); }
void Renderer::setShadowQuality(ShadowQuality quality) { impl_->setShadowQuality(quality); }
ShadowQuality Renderer::shadowQuality() const { return impl_->shadowQuality(); }
void Renderer::setWireframeEnabled(bool enabled) { impl_->setWireframeEnabled(enabled); }
bool Renderer::isWireframeEnabled() const { return impl_->isWireframeEnabled(); }
void Renderer::setTessellationEnabled(bool enabled) { impl_->setTessellationEnabled(enabled); }
bool Renderer::isTessellationEnabled() const { return impl_->isTessellationEnabled(); }
const ShadowCullVolumes& Renderer::shadowCullVolumes() const { return impl_->shadowCullVolumes_; }
bool Renderer::depthTilesSnapshot(HiZFrame& frame, std::vector<float>& tiles) const {
    return impl_->depthTilesSnapshot(frame, tiles);
}
bool Renderer::isTessellationSupported() const { return impl_->isTessellationSupported(); }
void Renderer::setTessellationLevel(float level) { impl_->setTessellationLevel(level); }
float Renderer::getTessellationLevel() const { return impl_->getTessellationLevel(); }
void Renderer::setTextureFilter(TextureFilter filter) { impl_->setTextureFilter(filter); }
TextureFilter Renderer::getTextureFilter() const { return impl_->getTextureFilter(); }
void Renderer::configureDirectionalShadow(float halfSize, float startDistance, float splitLambda) {
    impl_->setDirectionalShadowConfig(halfSize, startDistance, splitLambda);
}
void Renderer::setSunHorizonEnabled(bool e) { impl_->setSunHorizonEnabled(e); }
void Renderer::setLightingEnabled(bool e) { impl_->setLightingEnabled(e); }
bool Renderer::isLightingEnabled() const { return impl_->isLightingEnabled(); }
void Renderer::setAmbientStrength(float s) { impl_->setAmbientStrength(s); }
void Renderer::setAmbientColor(float r, float g, float b) { impl_->setAmbientColor(r, g, b); }
void Renderer::setAmbientGroundColor(float r, float g, float b) { impl_->setAmbientGroundColor(r, g, b); }
void Renderer::setLights(const std::vector<SceneLight>& lights) { impl_->setLights(lights); }

void Renderer::setFogEnabled(bool enabled) { if (impl_) impl_->setFogEnabled(enabled); }
void Renderer::setFogOfWar(bool enabled, float originX, float originZ, float worldSize, float exploredBrightness) {
    if (impl_) impl_->setFogOfWar(enabled, originX, originZ, worldSize, exploredBrightness);
}
void Renderer::updateFogOfWar(const std::vector<uint8_t>& visibility) {
    if (impl_) impl_->updateFogOfWar(visibility);
}
bool Renderer::isFogEnabled() const { return impl_ ? impl_->isFogEnabled() : false; }
void Renderer::setFogColor(float r, float g, float b) { if (impl_) impl_->setFogColor(r, g, b); }
void Renderer::setFogStart(float start) { if (impl_) impl_->setFogStart(start); }
void Renderer::setFogEnd(float end) { if (impl_) impl_->setFogEnd(end); }
void Renderer::setFogDensity(float density) { if (impl_) impl_->setFogDensity(density); }

void Renderer::prepareRenderPacket(RenderPacket& packet) const {
    impl_->prepareRenderPacket(packet);
}

std::shared_ptr<VulkanContext> Renderer::context() const { return impl_->context(); }
VkDevice Renderer::device() const { return impl_->device(); }
VkPhysicalDevice Renderer::physicalDevice() const { return impl_->physicalDevice(); }

VkDescriptorSetLayout Renderer::descriptorSetLayout() const { return impl_->descriptorSetLayout(); }
VkCommandPool Renderer::commandPool() const { return impl_->commandPool(); }
VkQueue Renderer::graphicsQueue() const { return impl_->graphicsQueue(); }
VkExtent2D Renderer::extent() const { return impl_->extent(); }
VkDescriptorSet Renderer::getTextureDescriptorSet(const std::string& n, uint32_t f) const {
    return impl_->getDescriptorSet(f); // zawsze globalny set (tablica bindless)
}
VkBuffer Renderer::getUniformBuffer(uint32_t f) const {
    return impl_->getUniformBuffer(f);
}
bool Renderer::getTextureInfo(const std::string& n, VkImageView& v, VkSampler& s) const {
    return impl_->getTextureInfo(n, v, s);
}

bool Renderer::getTextureInfo(TextureHandle handle, VkImageView& v, VkSampler& s) const {
    return impl_->getTextureInfo(handle, v, s);
}

void Renderer::setWindTime(float time) { if (impl_) impl_->setWindTime(time); }
float Renderer::getWindTime() const { return impl_ ? impl_->getWindTime() : 0.0f; }
void Renderer::setWindStrength(float strength) { if (impl_) impl_->setWindStrength(strength); }
float Renderer::getWindStrength() const { return impl_ ? impl_->getWindStrength() : 0.3f; }

} // namespace engine3d
