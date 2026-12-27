#include "core/env.h"
#include "render/renderer_impl.h"
#include "render/descriptor_layouts.h"
#include "render/ambient_occlusion.h"
#include "render/bloom.h"
#include "render/final_pass.h"
#include "render/fog_of_war.h"
#include "render/image_based_lighting.h"
#include "render/occlusion_culler.h"
#include "render/ray_tracer.h"
#include "render/screenshot_writer.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace engine3d {

// Zapamiętuje zależności renderera; zasoby GPU powstają dopiero w initialize. Podsystemy (RT, IBL, GTAO, bloom...)
// istnieją od razu, jeszcze bez potoków - gra może ustawić ich przełączniki przed initialize.
Renderer::RendererImpl::RendererImpl(Platform* platform, MaterialManager* materialManager,
                                     std::shared_ptr<VulkanContext> context, AssetRegistry* assetRegistry)
    : platform_(platform),
      materialManager_(materialManager),
      vulkanContext_(std::move(context)),
      assetRegistry_(assetRegistry),
      ibl_(std::make_unique<ImageBasedLighting>()),
      ambientOcclusion_(std::make_unique<AmbientOcclusion>()),
      bloom_(std::make_unique<Bloom>()),
      occlusion_(std::make_unique<OcclusionCuller>()),
      fogOfWar_(std::make_unique<FogOfWar>()),
      screenshot_(std::make_unique<ScreenshotWriter>()),
      rayTracer_(std::make_unique<RayTracer>()),
      finalPass_(std::make_unique<FinalPass>()) {}

// Zamknięcie renderera: zwalnia zasoby GPU (cleanup sprawdza, co już zwolniono).
Renderer::RendererImpl::~RendererImpl() { cleanup(); }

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
        if (env::isSet("ENGINE_NOVSYNC")) forceImmediatePresent();
        // Poziom jakości pasujący do karty - przed swapchainem, bo od niego zależy rozmiar obrazów sceny.
        setGraphicsQuality(recommendedQuality());
        swapchain_ = std::make_unique<VulkanSwapchain>(vulkanContext_, platform_->width(), platform_->height(),
                                                       presentMode_ == PresentMode::Immediate ? VK_PRESENT_MODE_IMMEDIATE_KHR :
                                                       presentMode_ == PresentMode::Mailbox ? VK_PRESENT_MODE_MAILBOX_KHR :
                                                       VK_PRESENT_MODE_FIFO_KHR, renderScale());

        createUniformBuffers();
        createDescriptorResources();
        createDefaultTextures();
        createIblResources();   // mapa otoczenia (binding 4) musi być w setach, zanim cokolwiek zostanie narysowane
        createLightClusterResources();
        createRayTracing();   // przed G-Bufferem - obrazy RT powstają razem z nim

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
            vk::GpuProfiler::requested(env::get("ENGINE_GPU_PROFILE"), env::get("ENGINE_PROFILE")));
        // Statystyki potoku (piksele = overdraw, trójkąty) razem z czasami; ENGINE_GPU_STATS=0 - same czasy.
        if (env::flag("ENGINE_GPU_STATS").value_or(true))
            gpuProfiler_->enableStatistics(vulkanContext_->pipelineStatisticsSupported());
        createSyncObjects();
        createCommandBuffers();
        createShadowResources();
        createShadowPipeline();
        createShadowSkinnedPipeline();
        createTerrainShadowPipeline();
        createDisplacementShadowPipeline();
        createFogOfWar();
        ambientOcclusion_->create(vulkanContext_);
        createGBufferResources();   // razem z obrazami GTAO i RT - zależą od tego samego rozmiaru
        createHdrTargets();
        bloom_->create(vulkanContext_);
        bloom_->createImages(sceneExtent());
        createSceneColorResources();
        createFinalPass();
        occlusion_->create(vulkanContext_);
        screenshot_->create(vulkanContext_);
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

    firstFrameStarted_ = true;
    if (platform_->wasResized() || rebuildPending_) {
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
    const std::optional<uint32_t> acquiredImage = swapchain_->acquireNextImage(imageAvailableSemaphores_[currentFrame_]);
    if (!acquiredImage) {
        recreateSwapChain();
        currentFrame_ = (currentFrame_ + 1) % kMaxFrames;
        return;
    }
    const uint32_t imageIndex = *acquiredImage;
    Profiler::get().lap("render.acquire");
    resolveTerrainSurfaces(scene);
    assignMaterialRecords(scene);   // po numerach tekstur terenu - rekord terenu je zawiera
    updateSceneColorNeeded(scene);
    forwardShadedInView_ = scene.forwardShadedCount() > 0;
    if (shadowsEnabled()) sunCascades_.setVisibleRange(visibleDepthRange(scene.getOpaquePackets(), view));
    updateSceneBounds(scene);
    gbufferDepthBound_ = false;
    updateUniformBuffer(view);
    occlusion_->beginFrame(view.cameraPosition);
    Profiler::get().lap("render.przygotowanie");

    VkCommandBuffer cmd = commandBuffers_[currentFrame_];
    vk::check(vkResetCommandBuffer(cmd, 0), "vkResetCommandBuffer");

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    vk::check(vkBeginCommandBuffer(cmd, &beginInfo), "vkBeginCommandBuffer");

    gpuProfiler_->beginFrame(cmd, currentFrame_);
    {
        // "klatka" obejmuje wszystkie przebiegi - bez statystyk (zapytania statystyk nie mogą się zagnieżdżać).
        const VkExtent2D screen = sceneExtent();
        gpuProfiler_->setScreenPixels(static_cast<uint64_t>(screen.width) * screen.height);
        auto frameTiming = gpuProfiler_->scope(cmd, currentFrame_, "klatka", false);
        fogOfWar_->uploadIfChanged(currentFrame_);

        // Etap przed rysowaniem (poza przebiegami, np. obliczenia compute). Znacznik "kamera pod wodą" ustawia
        // tu od nowa dodatek wody - usunięty ocean nie zostawi go włączonego.
        cameraUnderwater_ = false;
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
            // Obliczenia dodatków czytające mapy cieni tej klatki - jeden wpis profilu na wszystkie.
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "po cieniach");
            for (auto& feature : features_) {
                if (feature->isActive()) feature->afterShadows(cmd, currentFrame_, view);
            }
        }
        Profiler::get().lap("render.cienie (nagrywanie)");
        {
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "G-Buffer");
            recordGBufferPass(cmd, scene, view, imageIndex);
        }
        Profiler::get().lap("render.gbuffer (nagrywanie)");
        if (!rtLightingActive()) {   // oświetlenie RT zastępuje GTAO (deferred go wtedy nie czyta)
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "GTAO");
            recordAmbientOcclusion(cmd, view);
        }
        recordRayTracedPasses(cmd, view);   // cienie / oświetlenie / odbicia RT (renderer_raytracing.cpp)
        {
            // Praca dodatków, która potrzebuje G-Buffera tej klatki (mgła wolumetryczna, niebo w połowie rozdzielczości).
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "przed oświetleniem (niebo, mgła)");
            for (auto& feature : features_) {
                if (feature->isActive()) feature->beforeLighting(cmd, currentFrame_, view);
            }
        }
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
            occlusion_->recordTiles(cmd, currentFrame_, swapchain_->depthImageView(imageIndex), sceneExtent(), view);
        }
        {
            // Praca dodatków na gotowej kopii sceny (np. odbicia oceanu w połowie rozdzielczości) - jeden wpis profilu.
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "po kopii sceny (odbicia wody)");
            for (auto& feature : features_) {
                if (feature->isActive()) feature->afterSceneCopy(cmd, currentFrame_, view);
            }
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
            uiDrawn = recordOverlayPass(cmd, view);   // do warstwy GUI, nie na ekran
        }
        {
            // Scena HDR (krzywa / kodowanie HDR) + warstwa GUI -> obraz ekranu (swapchain).
            auto timing = gpuProfiler_->scope(cmd, currentFrame_, "tonemapowanie");
            recordFinalPass(cmd, imageIndex, uiDrawn);
        }

        if (screenshot_->due())   // zostawia obraz w COLOR_ATTACHMENT_OPTIMAL
            screenshot_->recordCopy(cmd, swapchain_->images()[imageIndex], swapchain_->extent(), swapchain_->imageFormat());
        // Gotowy obraz do prezentacji (dalej czeka semafor submit -> present, więc dst bez etapów).
        vk::imageBarrier(cmd, {.image = swapchain_->images()[imageIndex],
                               .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                               .newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                               .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                               .dstStage = VK_PIPELINE_STAGE_2_NONE, .dstAccess = VK_ACCESS_2_NONE});

    } // Timestamp końca klatki, przed vkEndCommandBuffer.

    vk::check(vkEndCommandBuffer(cmd), "vkEndCommandBuffer");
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
    occlusion_->submitted(currentFrame_, timelineCounters_[currentFrame_]);
    if (screenshot_->pending()) screenshot_->save(timelineCounters_[currentFrame_], hdrLuminance_.paperWhiteNits(hdrDisplay()));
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
    destroyRayTracing();
    finalPass_->destroy();
    bloom_->destroy();
    destroyHdrTargets();
    occlusion_->destroy();
    cleanupGBuffer();
    ambientOcclusion_->destroy();
    fogOfWar_->destroy();
    screenshot_->destroy();
    shadowMapLayerViews_.clear();
    shadowMapView_ = VK_NULL_HANDLE;
    shadowMapImage_.reset();
    shadowSampler_.reset();
    for (ShadowPipelines* p : {&shadowMesh_, &shadowSkinned_}) vk::destroyPipeline(device, p->local, p->sun, p->localCutout, p->sunCutout);
    vk::destroyPipeline(device, terrainShadowPipeline_, terrainShadowSunPipeline_);
    vk::destroyPipelineLayout(device, terrainShadowPipelineLayout_);
    vk::destroyPipeline(device, displacementShadowPipeline_, displacementShadowSunPipeline_);
    vk::destroyPipelineLayout(device, displacementShadowPipelineLayout_);
    vk::destroyPipelineLayout(device, shadowPipelineLayout_);
    vk::destroyPipelineLayout(device, shadowSkinnedPipelineLayout_);

    textures_.clear();
    destroyPresentSemaphores();
    for (uint32_t i = 0; i < kMaxFrames; i++) {
        if (imageAvailableSemaphores_[i]) { vkDestroySemaphore(device, imageAvailableSemaphores_[i], nullptr); imageAvailableSemaphores_[i] = VK_NULL_HANDLE; }
    }
    uniformBuffers_.clear();
    instanceBuffers_.clear();
    materialBuffers_.clear();
    if (descriptorPool_) { vkDestroyDescriptorPool(device, descriptorPool_, nullptr); descriptorPool_ = VK_NULL_HANDLE; }
    vk::destroyDescriptorSetLayout(device, descriptorSetLayout_, boneDescriptorSetLayout_);
    
    destroySolidTexture(defaultTex_);
    destroySolidTexture(defaultNormalTex_);
    destroySolidTexture(defaultOrmTex_);
    destroySolidTexture(defaultBlackTex_);

    cleanedUp_ = true;
}

// Pomiar wydajności: od teraz bez VSync, a setPresentMode gry (i jej ustawień) nic nie zmienia.
void Renderer::RendererImpl::forceImmediatePresent() {
    immediateForced_ = true;
    setPresentMode(PresentMode::Immediate);
}

// VSync: FIFO (czeka na odświeżenie monitora), Mailbox (bez rwania obrazu, najnowsza klatka), Immediate (bez
// czekania - może rwać obraz). Zmiana wymaga nowego swapchaina.
void Renderer::RendererImpl::setPresentMode(PresentMode mode) {
    if (immediateForced_) mode = PresentMode::Immediate;
    if (presentMode_ == mode) return;
    presentMode_ = mode;
    if (swapchain_ && vulkanContext_) {
        swapchain_->setPresentMode(mode == PresentMode::Immediate ? VK_PRESENT_MODE_IMMEDIATE_KHR :
                                   mode == PresentMode::Mailbox ? VK_PRESENT_MODE_MAILBOX_KHR :
                                   VK_PRESENT_MODE_FIFO_KHR);
        requestSwapChainRebuild();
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
    vk::destroyPipeline(device, gbufferPipeline_, gbufferOpaquePipeline_, gbufferDoubleSidedPipeline_, gbufferSkinnedPipeline_,
                        gbufferSkinnedDoubleSidedPipeline_);
    // create*Pipeline() tworzą też nowe layouty — stare trzeba zniszczyć, inaczej wyciekają.
    vk::destroyPipelineLayout(device, gbufferPipelineLayout_, gbufferSkinnedPipelineLayout_);
    createGBufferPipeline();
    createGBufferSkinnedPipeline();
}

// Przepisuje światła sceny (najwyżej kMaxLights) do formatu tablicy świateł w UBO. Mapy cieni (kaskady słońca,
// ćwiartki atlasu dla świateł lokalnych) przydziela potem co klatkę assignShadowSlots.
void Renderer::RendererImpl::setLights(const std::vector<SceneLight>& lights) {
    // Renderer otrzymuje gotowy batch swiatel z ECS i konwertuje go
    // do formatu UBO wykorzystywanego przez deferred/PBR pass.
    storedLightCount_ = 0;
    std::fill(std::begin(storedLights_), std::end(storedLights_), LightData{});

    // Kierunkowe najpierw (shadery liczą je zawsze: numery 0..directionalLightCount-1), potem lokalne - te trafiają
    // do list klastrów. Kolejność w obrębie grupy - jak w scenie (pierwsze słońce dostaje kaskady cieni).
    std::vector<const SceneLight*>& ordered = orderedLights_;   // pole - bez alokacji, gdy gra woła co klatkę
    ordered.clear();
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
        // Zgaszona lampa (latarnia w dzień) nie zajmuje miejsca w klastrach ani w atlasie cieni.
        if (src.type != SceneLightType::Directional && src.intensity <= 0.0f) continue;

        auto& dst = storedLights_[storedLightCount_];
        storedLightShadows_[storedLightCount_] = src.castShadows;
        storedLightPriority_[storedLightCount_] = src.shadowPriority;
        // Zapasowy numer to miejsce na liście gry, nie w tablicy: zgaszenie innej lampy nie zmienia numerów pozostałych
        // (inaczej ich miejsca w atlasie cieni przechodziłyby na siebie).
        storedLightIds_[storedLightCount_] = src.id != 0 ? src.id : static_cast<uint64_t>(srcPtr - lights.data()) + 1u;
        dst.position[3] = -1.0f;   // warstwę mapy cieni przydziela assignShadowSlots (co klatkę)
        dst.params[3] = 1.0f;
        dst.position[0] = src.position.x;
        dst.position[1] = src.position.y;
        dst.position[2] = src.position.z;

        // Kierunek zawsze jednostkowy - shadery używają LightData.direction bez normalize (light_types.slang).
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
    for (uint32_t i = 0; i < kMaxFrames; i++) {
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
    instancingEnabled_ = env::flag("ENGINE_INSTANCING").value_or(true);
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
    std::memcpy(ubo.camRight, &view.cameraRight, sizeof(Vec3));
    std::memcpy(ubo.camUp, &view.cameraUp, sizeof(Vec3));
    std::memcpy(ubo.cameraPos, &view.cameraPosition, sizeof(Vec3));
    
    ubo.lightingEnabled = lightingEnabled_ ? 1u : 0u;
    fillFogOfWarUbo(ubo);
    fillAmbientOcclusionUbo(ubo);
    ubo.debugView = static_cast<uint32_t>(debugView_);
    // Szkło czyta kopię sceny tylko w klatkach, w których jest robiona (copySceneColor).
    ubo.sceneColorTextureIndex = sceneColorNeeded_ ? ensureBindlessIndex("ocean_scene_color") : 0u;
    ubo.screenTexelX = 1.0f / static_cast<float>(std::max(1u, sceneExtent().width));
    ubo.screenTexelY = 1.0f / static_cast<float>(std::max(1u, sceneExtent().height));
    // Czas dla animowanych materiałów; shader bierze frac(prędkość * czas), więc duże wartości nie psują UV.
    static const auto start = std::chrono::steady_clock::now();
    ubo.timeSeconds = std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
    fillIblUbo(ubo);
    ubo.shadowsEnabled = shadowsEnabled() ? 1u : 0u;
    ubo.ambientStrength = ambientStrength_;
    ubo.lightCount = std::min(storedLightCount_, (uint32_t)kMaxLights);
    assignShadowSlots(view.cameraPosition);
    // Shader liczy cienie lamp przed pętlą po światłach (shadowsForLighting) - z tej listy wie, których.
    for (uint32_t slot = 0; slot < kLocalShadowSlots; ++slot) {
        const LocalShadowSlots::Slot& s = localShadowSlots_.slots()[slot];
        ubo.shadowedLights[slot] = s.used ? s.lightIndex : UINT32_MAX;
        if (!s.used) continue;
        const LightData& light = storedLights_[s.lightIndex];
        const float reach = light.params[2] * kLightReachFactor;
        std::copy_n(light.position, 3, ubo.shadowedLightSpheres[slot]);
        ubo.shadowedLightSpheres[slot][3] = reach * reach;
    }
    // Zapas: teselacja terenu i relief w shaderze mogą wyjść odrobinę poza granice z CPU.
    const Vec3 margin = (sceneBoundsMax_ - sceneBoundsMin_) * 0.02f + Vec3{2.0f, 2.0f, 2.0f};
    const Vec3 lo = sceneBoundsKnown_ ? sceneBoundsMin_ - margin : Vec3{-1e9f, -1e9f, -1e9f};
    const Vec3 hi = sceneBoundsKnown_ ? sceneBoundsMax_ + margin : Vec3{1e9f, 1e9f, 1e9f};
    for (int i = 0; i < 3; ++i) {
        ubo.sceneBoundsMin[i] = (&lo.x)[i];
        ubo.sceneBoundsMax[i] = (&hi.x)[i];
    }
    ubo.directionalShadowCascadeCount = sunCascades_.count();
    ubo.shadowFilterQuality = shadowPcfLevel_;
    ubo.shadowMapSize = static_cast<float>(kShadowMapSize);
    updateShadowMatrices(view, ubo.invViewProj);
    for (uint32_t i = 0; i < sunCascades_.count(); ++i) ubo.directionalShadowSplits[i] = sunCascades_.splitDepth(i);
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

    uploadLights(ubo, view);
    // Śledzenie promieni: które wyniki RT czyta deferred (rt_lighting.slang) i gdzie leżą w tablicy bindless.
    fillRayTracingUbo(ubo);
    uniformBuffers_[currentFrame_]->upload(&ubo, sizeof(ubo));
    frameUbo_ = ubo;

    updateShadowCullVolumes(view);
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

    // Bufory klatki w secie 0: UBO (0), dane instancji (3), rekordy materiałów (5), światła (6), klastry świateł (7).
    constexpr VkDescriptorType kStorage = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    for (uint32_t i = 0; i < kMaxFrames; i++) {
        const VkDescriptorBufferInfo uboInfo{uniformBuffers_[i]->handle(), 0, sizeof(GlobalUBO)};
        const VkDescriptorBufferInfo instanceInfo{instanceBuffers_[i]->handle(), 0, VK_WHOLE_SIZE};
        const VkDescriptorBufferInfo materialInfo{materialBuffers_[i]->handle(), 0, VK_WHOLE_SIZE};
        const VkDescriptorBufferInfo lightInfo{lightBuffers_[i]->handle(), 0, VK_WHOLE_SIZE};
        const VkDescriptorBufferInfo clusterInfo{clusterBuffers_[i]->handle(), 0, VK_WHOLE_SIZE};
        const VkDescriptorSet set = descriptorSets_[i];
        const VkWriteDescriptorSet w[5] = {vk::bufferWrite(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &uboInfo, set),
                                           vk::bufferWrite(3, kStorage, &instanceInfo, set),
                                           vk::bufferWrite(5, kStorage, &materialInfo, set),
                                           vk::bufferWrite(6, kStorage, &lightInfo, set),
                                           vk::bufferWrite(7, kStorage, &clusterInfo, set)};
        vkUpdateDescriptorSets(device, 5, w, 0, nullptr);
    }
}

// Nowy rozmiar okna / tryb prezentacji / wyjście HDR: czekamy na GPU, niszczymy zasoby zależne od rozdzielczości (G-Buffer, obraz
// HDR, kopia sceny), odtwarzamy swapchain i tworzymy je od nowa w nowym rozmiarze.
void Renderer::RendererImpl::recreateSwapChain() {
    rebuildPending_ = false;
    VkDevice device = vulkanContext_->device();
    vkDeviceWaitIdle(device);
    destroySceneColorResources();
    destroyHdrTargets();
    bloom_->destroyImages();
    cleanupGBuffer();
    swapchain_->recreate(platform_->width(), platform_->height());
    destroyPresentSemaphores();
    createPresentSemaphores();
    createGBufferResources();
    createHdrTargets();
    bloom_->createImages(sceneExtent());
    createSceneColorResources();
    // Włączenie/wyłączenie HDR zmienia format obrazów swapchaina - potok końcowy musi pisać w nowym formacie.
    finalPass_->setTargetFormat(swapchain_->imageFormat());
}

// Przebudowa po zmianie ustawienia (jakość, VSync) - przed pierwszą klatką odłożona do niej (renderer_impl.h).
void Renderer::RendererImpl::requestSwapChainRebuild() {
    if (firstFrameStarted_) recreateSwapChain();
    else rebuildPending_ = true;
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
    vk::check(vkAllocateCommandBuffers(vulkanContext_->device(), &allocInfo, commandBuffers_.data()), "vkAllocateCommandBuffers");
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
    if (env::flag("ENGINE_GPU_STATS").value_or(true))
        gpuProfiler_->enableStatistics(vulkanContext_->pipelineStatisticsSupported());
}
void Renderer::enableGpuProfiling() { impl_->enableGpuProfiling(); }
void Renderer::setShadowFocus(const Vec3& focus) { impl_->setShadowFocus(focus); }
void Renderer::clearShadowFocus() { impl_->clearShadowFocus(); }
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
TextureHandle Renderer::loadTextureFromRgba8(const std::string& n, std::vector<uint8_t> pixels, uint32_t w, uint32_t h, bool m, bool disableAlpha) { return impl_->loadTextureFromRgba8(n, std::move(pixels), w, h, m, disableAlpha); }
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
// Głębokość z G-Buffera w tablicy bindless jednej klatki - patrz renderer.h.
uint32_t Renderer::bindGBufferDepth(uint32_t frameIndex) { return impl_->bindGBufferDepth(frameIndex); }
void Renderer::setClearColor(float r, float g, float b, float a) { impl_->clearColor_ = {{r,g,b,a}}; }
void Renderer::setPresentMode(PresentMode mode) { impl_->setPresentMode(mode); }
void Renderer::forceImmediatePresent() { impl_->forceImmediatePresent(); }
PresentMode Renderer::presentMode() const { return impl_->presentMode(); }
void Renderer::setShadowsEnabled(bool enabled) { impl_->setShadowsEnabled(enabled); }
bool Renderer::shadowsEnabled() const { return impl_->shadowsEnabled(); }
void Renderer::setShadowQuality(ShadowQuality quality) { impl_->setShadowQuality(quality); }
ShadowQuality Renderer::shadowQuality() const { return impl_->shadowQuality(); }
void Renderer::setWireframeEnabled(bool enabled) { impl_->setWireframeEnabled(enabled); }
bool Renderer::isWireframeEnabled() const { return impl_->isWireframeEnabled(); }
// Kamera pod wodą w tej klatce (ustawia ocean w preRender, czytają przebiegi mgły i chmur).
void Renderer::setCameraUnderwater(bool underwater) { impl_->cameraUnderwater_ = underwater; }
// Czy dodatek wody zgłosił w tej klatce kamerę pod wodą.
bool Renderer::isCameraUnderwater() const { return impl_->cameraUnderwater_; }
void Renderer::setTessellationEnabled(bool enabled) { impl_->setTessellationEnabled(enabled); }
bool Renderer::isTessellationEnabled() const { return impl_->isTessellationEnabled(); }
const ShadowCullVolumes& Renderer::shadowCullVolumes() const { return impl_->shadowCullVolumes_; }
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
