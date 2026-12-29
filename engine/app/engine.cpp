/**
 * engine.cpp - główna klasa silnika: tworzy podsystemy, prowadzi pętlę gry (wejście -> update -> render) i sprząta.
 */
#include "app/engine.h"

#include "app/benchmark.h"
#include "app/json_map.h"
#include "core/cpu_features.h"
#include "core/crash_handler.h"
#include "core/entity.h"
#include "core/env.h"
#include "core/logger.h"
#include "feature/audio/audio_system.h"
#include "object/terrain/terrain_component.h"
#include "physics/physics_world.h"
#include "profiling/profiler.h"
#include "render/backend/validation_config.h"
#include "render/backend/vulkan_context.h"
#include "render/material_system.h"
#include "render/mesh_manager.h"
#include "render/renderer.h"
#include "render/shader_hot_reload.h"
#include "render/shader_path.h"
#include "scene/camera_extraction_system.h"
#include "scene/light_system.h"
#include "scene/mesh_component.h"
#include "scene/render_extraction_system.h"
#include "scene/render_frame_prep_system.h"
#include "scene/scene.h"
#include "scene/transform_system.h"

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <stdexcept>
#include <thread>
#include <utility>

namespace engine3d {

Engine::Engine() : map_(std::make_unique<JsonMap>(*this)) {}
Engine::~Engine() { cleanup(); }

void Engine::attachPhysics(physics::PhysicsWorld& world) {
    world.setTaskSystem(&jobSystem_);
}

bool Engine::initialize(const std::string& appName, int width, int height, bool enableValidationLayers) {
    Profiler::get().setLogSink([](const std::string& report) { LOG_INFO("[profil] {}", report); });
    // Awaria (błąd pamięci, abort, nieobsłużony wyjątek) - opis ze stosem wywołań do crash/<program>_<data>.log.
    installCrashHandler("crash");
    // Debug domyślnie sprawdza także zależności pamięci; Release wymaga jawnego przełącznika.
    try {
#ifdef NDEBUG
        constexpr bool debugBuild = false;
#else
        constexpr bool debugBuild = true;
#endif
        const auto validation = vk::ValidationConfig::resolve(enableValidationLayers, debugBuild,
            env::get("ENGINE_VALIDATION"), env::get("ENGINE_SYNC_VALIDATION"));
        enableValidationLayers = validation.enabled;
        platform = std::make_unique<Platform>(appName, static_cast<uint32_t>(width), static_cast<uint32_t>(height));

        // Dźwięk jest opcjonalny - brak urządzenia audio nie blokuje startu silnika.
        audio_ = std::make_unique<AudioSystem>();
        audio_->init();

        vulkanContext = std::make_shared<VulkanContext>();
        if (!vulkanContext->initialize(appName, validation.enabled, validation.synchronization)) {
            LOG_ERROR("nie udało się zainicjalizować Vulkana");
            return false;
        }
        vulkanContext->createSurface(platform->nativeWindow());

        materialSystem = std::make_unique<MaterialSystem>(vulkanContext, VK_FORMAT_UNDEFINED, VK_FORMAT_UNDEFINED);
        assetRegistry = std::make_unique<AssetRegistry>();
        meshManager = std::make_unique<MeshManager>(vulkanContext);

        renderer = std::make_unique<Renderer>(platform.get(), &materialManager, vulkanContext, assetRegistry.get());
        renderer->setJobSystem(&jobSystem_);

        materialManager.setAssetRegistry(assetRegistry.get());
        meshManager->setAssetRegistry(assetRegistry.get());

        if (!renderer->initialize(appName, enableValidationLayers)) {
            LOG_ERROR("nie udało się zainicjalizować renderera");
            return false;
        }
        // Śledzenie promieni trzyma BVH zbudowane z buforów siatek - zwolniony bufor = BVH do usunięcia.
        meshManager->setBufferRetiredCallback([r = renderer.get()](VkBuffer buffer) { r->forgetRayTracingBuffer(buffer); });

        materialSystem->setFormats(renderer->colorFormat(), renderer->depthFormat());
        // ENGINE_DEBUG_VIEW=<overdraw> przeczytał renderer - potoki materiałów muszą liczyć fragmenty od startu.
        materialSystem->setOverdrawCount(renderer->debugView() == RenderDebugView::Overdraw);

        textOverlayRenderer_ = std::make_shared<TextOverlayRenderer>();
        renderer->addFeature(textOverlayRenderer_);

        sceneManager.createScene("default");
        sceneManager.setActiveScene("default");
        if (auto* scene = sceneManager.activeScene()) {
            configureScene(*scene);
        }

        initialized = true;
        // Instrukcje wektorowe tego procesora - z nich wybierają warianty kodu (np. solver kontaktów AVX2/SSE).
        LOG_INFO("Silnik gotowy (procesor: {})", cpuFeatures().describe());
        // ENGINE_BENCHMARK=<s>: pomiar wydajności; domyślna etykieta = nazwa okna + data i godzina.
        {
            const std::time_t now = std::time(nullptr);
            char stamp[32];
            std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M", std::localtime(&now));
            benchmark_ = Benchmark::fromEnvironment(appName + " " + stamp);
            if (benchmark_) {
                renderer->forceImmediatePresent();   // z VSync karta czeka na monitor - czasy nic by nie mówiły
                renderer->enableGpuProfiling();
                LOG_INFO("[benchmark] pomiar: rozgrzewka, potem zbieranie klatek -> {}", benchmark_->outputPath);
            }
        }
        return true;
    } catch (const std::exception& e) {
        LOG_CRITICAL("Engine initialization failed: {}", e.what());
        return false;
    }
}

std::shared_ptr<const vk::ValidationDiagnostics> Engine::validationDiagnostics() const {
    return vulkanContext ? vulkanContext->validationDiagnostics() : nullptr;
}

bool Engine::synchronizationValidationEnabled() const {
    return vulkanContext && vulkanContext->synchronizationValidationEnabled();
}

void Engine::run() {
    if (!initialized) {
        LOG_ERROR("silnik nie jest zainicjalizowany");
        return;
    }

    platform->processEvents();
    readInput();
    previousInput_ = currentInput_;
    platform->grabPointer(true);
    running = true;
    clock_.start();

    // Główna pętla gry (Main Game Loop)
    // Jest to serce każdego silnika. Jej zadaniem jest synchronizacja 
    // wejścia użytkownika, symulacji świata oraz renderowania.
    while (running && !platform->shouldClose()) {
        const auto frameStart = std::chrono::steady_clock::now();
        Profiler::get().beginFrame();   // ENGINE_PROFILE=1: czasy sekcji klatki w logu
        
        // 1. Obsługa zdarzeń systemu operacyjnego i wejścia (Input)
        platform->processEvents();
        previousInput_ = currentInput_;
        readInput();
        if (platform->shouldClose()) break;
        Profiler::get().lap("wejście");

        // 2. Obliczenie Delta Time
        // Delta Time (dt) to czas, jaki upłynął od poprzedniej klatki.
        // Używamy go, aby ruch obiektów był niezależny od liczby FPS.
        // Bez dt, na szybszym komputerze postać poruszałaby się szybciej.
        clock_.tick();

        // 3. Aktualizacja logiki (Update)
        update(clock_.step());
        Profiler::get().lap("update");

        // 4. Renderowanie (Draw)
        renderFrame();
        // ENGINE_BENCHMARK: czas klatki i przebiegów GPU do statystyki; po pomiarze zapis i koniec programu.
        if (benchmark_ && benchmark_->frame(clock_.delta().count(), renderer->gpuProfile())) {
            finishBenchmark();
            break;
        }

        // Opcjonalne ograniczenie liczby klatek na sekundę (Frame Limiter)
        if (frameRateLimit_ > 0 && !benchmark_) {   // pomiar bez limitu - liczy się czas pracy, nie czekania
            const auto frameElapsed = std::chrono::steady_clock::now() - frameStart;
            const auto targetFrame = std::chrono::duration<double>(1.0 / static_cast<double>(frameRateLimit_));
            if (frameElapsed < targetFrame) {
                std::this_thread::sleep_for(targetFrame - frameElapsed);
            }
        }
        Profiler::get().lap("limiter FPS");
        Profiler::get().endFrame();
    }

    renderer->waitIdle();
}

// Koniec pomiaru wydajności: podsumowanie w logu i wiersze dopisane do CSV (ENGINE_BENCHMARK_OUT).
void Engine::finishBenchmark() {
    const BenchmarkResult result = benchmark_->result();
    const std::string text = Benchmark::summary(result);   // napis musi żyć, póki string_view po nim chodzi
    for (std::string_view rest = text; !rest.empty();) {     // log: linia po linii
        const size_t end = rest.find('\n');
        LOG_INFO("{}", rest.substr(0, end));
        rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
    }
    if (Benchmark::appendCsv(benchmark_->outputPath, result))
        LOG_INFO("[benchmark] wynik dopisany do {}", benchmark_->outputPath);
    else
        LOG_WARN("[benchmark] nie udało się zapisać {}", benchmark_->outputPath);
    running = false;
}

void Engine::cleanup() {
    // Audio przed platformą (SDL_Quit) - wątek miksera musi się zatrzymać wcześniej.
    if (audio_) audio_->shutdown();

    // Zwolnienie zasobów mapy przed zniszczeniem renderera i kontekstu Vulkan
    map_->clear();

    if (meshManager) meshManager->setBufferRetiredCallback({});   // renderer znika przed MeshManagerem
    if (renderer) {
        renderer->cleanup();
        renderer.reset();
    }

    textOverlayRenderer_.reset();
    meshManager.reset();
    assetRegistry.reset();
    materialSystem.reset();
    vulkanContext.reset();
    platform.reset();
    initialized = false;
    running = false;
}

Scene* Engine::activeScene() {
    return sceneManager.activeScene();
}

const Scene* Engine::activeScene() const {
    return sceneManager.activeScene();
}

// Dokłada scenie systemy silnika w ustalonej kolejności (transformacje na wątkach -> kamera -> ekstrakcja paczek ->
// światła...) - gra tworzy tylko encje, a o kolejność systemów dba silnik.
void Engine::configureScene(Scene& scene) {
    if (auto* transforms = dynamic_cast<TransformSystem*>(scene.getSystem("TransformSystem"))) {
        transforms->setJobSystem(&jobSystem_);
    }
    // Kamera przed ekstrakcją paczek: wybór poziomu szczegółów (MeshComponent::lods) potrzebuje jej pozycji
    // z tej samej klatki.
    if (!scene.hasSystem("CameraExtractionSystem")) {
        scene.addSystem(std::make_unique<CameraExtractionSystem>());
    }
    if (!scene.hasSystem("RenderExtractionSystem")) {
        scene.addSystem(std::make_unique<RenderExtractionSystem>(
            materialManager, *materialSystem, *meshManager, *assetRegistry, jobSystem_, *renderer));
    }
    if (!scene.hasSystem("LightSystem")) {
        scene.addSystem(std::make_unique<LightSystem>());
    }
    if (!scene.hasSystem("RenderFramePrepSystem")) {
        scene.addSystem(std::make_unique<RenderFramePrepSystem>(jobSystem_));
    }
}

// Przełączniki diagnostyczne ze zmiennych środowiskowych, które działają dopiero w trakcie gry: gra zdążyła zbudować
// scenę i zastosować swoje ustawienia, więc zmienna wygrywa z grą.
void Engine::applyDebugEnvironment() {
    // Teselacja terenu wymuszona (ENGINE_TESSELLATION=0 - podgląd ścieżki kart bez teselacji: sama siatka CPU z mapy
    // wysokości upraszczana z odległością) i tryb siatki do zrzutów (ENGINE_WIREFRAME=1).
    if (clock_.frame() == 30) {
        if (const std::optional<bool> tessellation = env::flag("ENGINE_TESSELLATION")) setTessellationEnabled(*tessellation);
        if (env::flag("ENGINE_WIREFRAME").value_or(false)) setWireframeEnabled(true);
    }

    // ENGINE_CRASH_TEST=segv|abort|throw: celowa awaria - sprawdzenie raportu w crash/.
    if (clock_.frame() == 60) {
        if (const std::optional<std::string> crash = env::string("ENGINE_CRASH_TEST")) {
            LOG_WARN("ENGINE_CRASH_TEST={} - celowa awaria (test raportu awarii)", *crash);
            if (*crash == "abort") std::abort();
            if (*crash == "throw") throw std::runtime_error("test nieobsłużonego wyjątku");
            volatile int* nothing = nullptr;
            *nothing = 42;   // segv
        }
    }
}

// Logika jednej klatki (przed rysowaniem): sprzątanie zasobów GPU, które GPU już skończyło używać, proporcje kamer,
// callback gry (onUpdate), animacje modeli (równolegle), komponenty encji i systemy sceny.
void Engine::update(TimeDelta deltaTime) {
    float dtSeconds = std::chrono::duration<float>(deltaTime).count();

    // Odzyskiwanie zastąpionych buforów i potoków po zakończeniu używających ich zgłoszeń GPU.
    if (meshManager) meshManager->beginFrame();
    if (materialSystem) materialSystem->collectGarbage();

    // Proporcje kamery zgodne z oknem (przed onUpdate, aby picking myszą liczył się poprawnie).
    if (renderer && renderer->height() > 0) {
        const float windowAspect = static_cast<float>(renderer->width()) / static_cast<float>(renderer->height());
        for (const auto& [sceneName, scenePtr] : sceneManager.scenes()) {
            if (!scenePtr) continue;
            if (auto* cam = scenePtr->activeCamera(); cam && cam->autoAspect) {
                cam->aspectRatio = windowAspect;
            }
        }
    }

    applyDebugEnvironment();

    // Callback użytkownika (np. skryptowanie w pętli głównej)
    if (onUpdate) {
        PROFILE_SCOPE("update.gra (onUpdate)");
        onUpdate(dtSeconds, *this);
    }

    if (shaderHotReload_) shaderHotReload_->check();

    map_->animate(dtSeconds);

    if (auto* scene = activeScene()) {
        // Logika ECS (Entity-Component-System):
        // 1. Najpierw komponenty aktualizują swój stan (np. animacja, fizyka).
        scene->updateEntities(deltaTime);
        
        // 2. Następnie systemy przetwarzają całą scenę (np. przeliczanie hierarchii transformacji).
        // Rozdzielenie tych kroków pozwala na lepszą optymalizację i porządek w danych.
    }

    {
        PROFILE_SCOPE("update.scena (ekstrakcja paczek)");
        sceneManager.update(dtSeconds);
    }
}

// Rysowanie klatki: ekstrakcja paczek aktywnej sceny (RenderScene), widok kamery, napisy HUD i przekazanie wszystkiego
// rendererowi. Renderer nie czyta encji - tylko paczki z tej klatki.
void Engine::renderFrame() {
    // Bez aktywnej sceny renderer dostaje pustą listę (emptyRenderScene_ nigdy nie jest wypełniana).
    RenderScene* renderScene = &emptyRenderScene_;
    RenderView renderView{};

    if (auto* scene = activeScene()) {
        // Proces Ekstrakcji Danych (Render Extraction):
        // W nowoczesnych silnikach faza renderowania nie odczytuje danych bezpośrednio z komponentów gry
        // w trakcie rysowania. Zamiast tego "ekstrahuje" niezbędne informacje (paczki renderowania)
        // do oddzielnej struktury (renderScene).
        // Dlaczego to robimy? Paczki tworzą równolegle wątki robocze, a renderer dostaje gotową, niezmienną listę -
        // nie musi znać encji ani pilnować, żeby nikt ich w tym czasie nie zmienił.

        // Renderer otrzymuje komplet swiatel przygotowany przez ECS.
        renderer->setLights(scene->frameLights());

        // Mgła wolumetryczna rozprasza światło słońca — kierunek z pierwszego światła kierunkowego.
        for (const auto& light : scene->frameLights()) {
            if (light.type != SceneLightType::Directional) continue;
            map_->setSunDirection(light.direction);
            break;
        }
        if (scene->hasFrameView()) renderView = scene->frameView();

        // Paczki przygotował równolegle RenderExtractionSystem - od razu na listach przebiegów, bez kopiowania.
        renderScene = &scene->frameRenderScene();
    } else {
        // Gdy nie ma aktywnej sceny, przekazujemy pusta liste, aby uniknac
        // pozostawienia swiatel z poprzedniej klatki.
        renderer->setLights({});
    }

    // Nowe siatki statyczne: kopie z buforów pośrednich do pamięci karty - przed renderem, na tej samej kolejce.
    if (meshManager) meshManager->flushUploads();
    // Szkło i materiały forward liczą światło same - ten sam wariant shadera co przebieg deferred.
    if (materialSystem) materialSystem->setRareLighting(renderer->rareLightingActive());
    // Nagranie poleceń Vulkana dla tej klatki i wysłanie ich do karty.
    renderer->render(*renderScene, renderView);
}

// Wczytuje czcionkę napisów HUD do atlasu glifów (po utworzeniu potoku tekstu); następna zastępuje poprzednią.
void Engine::loadFont(const std::string& path, uint32_t pixelHeight) {
    if (!textOverlayRenderer_ || !textOverlayRenderer_->isPipelineReady()) return;
    textOverlayRenderer_->loadFont(FontAsset{"hud", path, pixelHeight});
}

// Dodaje napis HUD na tę klatkę (pozycja w pikselach, skala, kolor RGBA, głębokość - mniejsza = bliżej).
void Engine::setTextLabel(const std::string& text, float x, float y, float scale, const std::array<float, 4>& color,
                          float depth) {
    if (!textOverlayRenderer_ || !textOverlayRenderer_->isReady()) return;
    textOverlayRenderer_->addText(text, x, y, scale, color, static_cast<float>(renderer->width()),
                                  static_cast<float>(renderer->height()), depth);
}

// Szerokość napisu w pikselach (0, dopóki nie ma czcionki).
float Engine::measureText(const std::string& text, float scale) const {
    if (!textOverlayRenderer_ || !textOverlayRenderer_->isReady()) return 0.0f;
    return textOverlayRenderer_->measureText(text, scale);
}

// Wysokość czcionki podana w loadFont (GUI przelicza z niej skalę i położenie napisów).
float Engine::fontHeight() const {
    return textOverlayRenderer_ ? textOverlayRenderer_->fontHeight() : 0.0f;
}

// Po zmianie shadera (hot reload, tryb siatki, teselacja): każdej encji odbudowujemy instancję materiału - dostanie
// nowy potok GPU.
void Engine::rebuildMaterialInstances() {
    if (!materialSystem) return;

    for (const auto& [name, scene] : sceneManager.scenes()) {
        if (!scene) continue;
        for (const auto& entity : scene->getEntities()) {
            auto* mc = entity->getComponent<MeshComponent>();
            if (mc && mc->materialInstance && mc->materialHandle.isValid()) {
                const Material* mat = materialManager.get(mc->materialHandle);
                if (mat) {
                    mc->materialInstance = materialSystem->getOrCreateMaterialInstance(*mat);
                }
            }

            auto* tc = entity->getComponent<TerrainComponent>();
            if (tc && tc->materialHandle.isValid()) {
                tc->materialInstance.reset();
                const Material* mat = materialManager.get(tc->materialHandle);
                if (mat) {
                    tc->materialInstance = materialSystem->getOrCreateMaterialInstance(*mat);
                }
            }
        }
    }
}

// Hot reload: obserwator plików engine/shaders - zmieniony shader jest kompilowany od nowa, a materiały z nim
// dostają nowe potoki bez restartu gry.
void Engine::enableShaderHotReload(bool enable) {
    if (enable) {
        shaderHotReload_ = std::make_unique<ShaderHotReload>(
            std::string(kShaderSourceDir), shaderPath());
        shaderHotReload_->setOnChanged([this](const std::string& shaderName) {
            if (materialSystem) materialSystem->invalidatePipelinesForShader(shaderName);
            rebuildMaterialInstances();
        });
    } else {
        shaderHotReload_.reset();
    }
}

void Engine::setFrameRateLimit(int fps) {
    frameRateLimit_ = fps > 0 ? fps : 0;
}

// Tryb siatki (wireframe): potoki z rysowaniem samych krawędzi trójkątów.
void Engine::setWireframeEnabled(bool enabled) {
    if (renderer) renderer->setWireframeEnabled(enabled);
    if (materialSystem) materialSystem->setWireframe(enabled);
    rebuildMaterialInstances();
}

// Podgląd danych: renderer przełącza widok (i swoje potoki G-Buffera), a potoki materiałów (teren, roślinność
// piszące G-Buffer) budują się od nowa z licznikiem overdrawu albo bez - jak przy trybie siatki.
void Engine::setRenderDebugView(RenderDebugView view) {
    if (!renderer) return;
    const bool before = renderer->debugView() == RenderDebugView::Overdraw;
    renderer->setDebugView(view);   // może odmówić (overdraw bez independentBlend) - liczy się stan po wywołaniu
    const bool overdraw = renderer->debugView() == RenderDebugView::Overdraw;
    if (overdraw != before && materialSystem) {
        materialSystem->setOverdrawCount(overdraw);
        rebuildMaterialInstances();
    }
}

// Teselacja terenu wł./wył. (potoki terenu z shaderami teselacji albo bez).
void Engine::setTessellationEnabled(bool enabled) {
    if (renderer) renderer->setTessellationEnabled(enabled);
    if (materialSystem) materialSystem->setTessellationEnabled(enabled);
    rebuildMaterialInstances();
}

// Kolor mgły odległościowej i wolumetrycznej (ta sama barwa - inaczej obie mgły nie pasowałyby do siebie). Gra
// przyciemnia go w nocy - pas mgły przy ziemi z dziennym kolorem świeciłby w ciemności.
void Engine::setFogColor(float r, float g, float b) {
    if (renderer) renderer->setFogColor(r, g, b);
    map_->setVolumetricFogColor({r, g, b});
}

bool Engine::actionDown(std::string_view action) const {
    return inputActions_.isDown(currentInput_, action);
}

// Siła akcji 0..1 (klawisz albo wychylenie gałki / spustu).
float Engine::actionValue(std::string_view action) const {
    return inputActions_.value(currentInput_, action);
}

// Migawka wejścia tej klatki: klawiatura i mysz od platformy, a na nie nałożony pad według układu gry.
void Engine::readInput() {
    currentInput_ = platform->pollInput();
    const GamepadState pad = currentInput_.gamepad;
    gamepadMapper_.apply(currentInput_, pad, platform->guiCursorVisible(), static_cast<float>(clock_.step().count()) * 0.001f,
                         static_cast<float>(platform->width()), static_cast<float>(platform->height()));
}

bool Engine::actionPressed(std::string_view action) const {
    return inputActions_.wasPressed(previousInput_, currentInput_, action);
}

bool Engine::mouseDown(int button) const {
    if (button < 0 || button >= 5) return false;
    return currentInput_.mouseButtons[button];
}

bool Engine::keyPressed(int scancode) const {
    if (scancode < 0 || scancode >= 256) return false;
    return currentInput_.keys[scancode] && !previousInput_.keys[scancode];
}

bool Engine::mousePressed(int button) const {
    if (button < 0 || button >= 5) return false;
    return currentInput_.mouseButtons[button] && !previousInput_.mouseButtons[button];
}

bool Engine::mouseReleased(int button) const {
    if (button < 0 || button >= 5) return false;
    return !currentInput_.mouseButtons[button] && previousInput_.mouseButtons[button];
}

} // namespace engine3d
