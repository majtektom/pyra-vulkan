#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "camera/camera_component.h"
#include "camera/camera_controller.h"
#include "render/material_manager.h"
#include "platform/platform.h"
#include "scene/scene_manager.h"
#include "render/backend/vulkan_context.h"
#include "render/material_system.h"
#include "render/render_pass.h"
#include "core/mesh_manager.h"
#include "core/asset_registry.h"
#include "core/input_actions.h"
#include "core/job_system.h"
#include "feature/font/text_overlay_renderer.h"
#include "feature/fog/volumetric_fog_renderer.h"
#include "core/types.h"
#include "render/shadow_quality.h"

namespace engine3d {
namespace physics { class PhysicsWorld; }
class SkydomeRenderer;
class OceanRenderer;
struct Md2ModelData;
struct Md2AnimationState;
class GltfSkinnedModel;
class GltfSkinnedInstance;

class Renderer;
class FontManager;
class ShaderHotReload;
class AudioSystem;
namespace vk { class ValidationDiagnostics; }

/**
 * @brief Główna klasa silnika (Orkiestrator).
 * 
 * Klasa Engine spina wszystkie podsystemy silnika (renderowanie, zasoby, sceny, wejście).
 * Jej głównym zadaniem jest zarządzanie cyklem życia aplikacji oraz sterowanie 
 * główną pętlą (Game Loop).
 * 
 * Wzorzec Orkiestratora:
 * Engine nie wykonuje całej pracy sam, ale deleguje ją do wyspecjalizowanych menedżerów:
 * - Renderer: odpowiada za komunikację z GPU.
 * - SceneManager: zarządza obiektami w świecie gry.
 * - AssetRegistry: kontroluje ładowanie tekstur i modeli.
 */
class Engine {
public:
    Engine();
    ~Engine();

    Engine(Engine&&) = delete;
    Engine& operator=(Engine&&) = delete;
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    using TimeDelta = engine3d::TimeDelta;

    /**
     * @brief Inicjalizuje okno, kontekst graficzny i menedżery zasobów.
     */
    bool initialize(const std::string& appName, int width, int height, bool enableValidationLayers = true);

    /**
     * @brief Uruchamia główną pętlę silnika.
     * Pętla działa do momentu zamknięcia okna lub wywołania sygnału wyjścia.
     */
    void run();

    /**
     * @brief Zwalnia zasoby GPU i niszczy podsystemy w odpowiedniej kolejności.
     */
    void cleanup();

    // Raport zachowuje ważność po cleanup(), aby test mógł sprawdzić również błędy niszczenia zasobów.
    std::shared_ptr<const vk::ValidationDiagnostics> validationDiagnostics() const;
    bool synchronizationValidationEnabled() const;

    Renderer* getRenderer() { return renderer.get(); }
    Platform* getPlatform() { return platform.get(); }
    MaterialManager* getMaterialManager() { return &materialManager; }
    AssetRegistry* getAssetRegistry() { return assetRegistry.get(); }
    SceneManager* getSceneManager() { return &sceneManager; }
    MaterialSystem* getMaterialSystem() { return materialSystem.get(); }
    MeshManager* getMeshManager() { return meshManager.get(); }
    // Pula wątków silnika - do równoległych obliczeń gry (parallelFor) zamiast tworzenia wątków co klatkę.
    JobSystem& getJobSystem() { return jobSystem_; }
    // Wstrzykuje silnikowi fizyki wspólną pulę wątków (jedna pula na Engine, bez adapterów w grach).
    void attachPhysics(physics::PhysicsWorld& world);
    CameraController* getCameraController() { return &cameraController; }
    // System dźwięku (zawsze dostępny; gdy brak urządzenia audio - wywołania są no-op).
    AudioSystem* getAudio() { return audio_.get(); }

    float getCurrentFPS() const { return currentFPS; }
    const InputSnapshot& input() const { return currentInput_; }
    bool actionDown(std::string_view action) const;
    bool actionPressed(std::string_view action) const;
    // Klawisz (SDL_Scancode) wciśnięty w tej klatce - bez akcji, np. Esc w małych przykładach.
    bool keyPressed(int scancode) const;
    // Kończy pętlę run() po bieżącej klatce (np. Esc w grze).
    void requestQuit() { running = false; }

    // Stan przycisków myszy: 0 = lewy, 1 = prawy, 2 = środkowy.
    bool mouseDown(int button) const;
    bool mousePressed(int button) const;   // wciśnięty w tej klatce
    bool mouseReleased(int button) const;  // puszczony w tej klatce
    InputActionMap& inputActions() { return inputActions_; }
    const InputActionMap& inputActions() const { return inputActions_; }

    void loadFont(const std::string& name, const std::string& path, uint32_t pixelHeight = 48);
    void setTextLabel(const std::string& text, const std::string& fontName,
                      float x, float y, float scale = 1.0f,
                      const std::array<float, 4>& color = {1.0f, 1.0f, 1.0f, 1.0f},
                      float depth = 0.0f);

    // Szerokość napisu w pikselach przy danej skali (do wyrównywania tekstu HUD).
    float measureText(const std::string& text, float scale = 1.0f) const;

    void enableShaderHotReload(bool enable);
    void reloadShader(const std::string& shaderName);

    void configureScene(Scene& scene);

    void setFrameRateLimit(int fps);
    // Bieżący limit klatek na sekundę (0 = bez limitu) - np. panel F6 zapamiętuje go przed wyłączeniem.
    [[nodiscard]] int frameRateLimit() const { return frameRateLimit_; }
    void setPresentMode(PresentMode mode);
    PresentMode presentMode() const;

    void setFullscreen(bool fullscreen);
    bool isFullscreen() const;
    // Rozdzielczość okna (tryb okienkowy) i użyteczny rozmiar ekranu.
    void setWindowSize(uint32_t width, uint32_t height);
    bool getDisplaySize(uint32_t& width, uint32_t& height) const;
    // Tryby fullscreen dostępne na ekranie okna (21:9, 16:9 itd. - to, co zgłasza SDL).
    std::vector<std::array<int, 2>> getFullscreenDisplayModes() const;

    void setShadowsEnabled(bool enabled);
    // Preset jakości cieni (Off/Low/Medium/High) - wygodne dla ustawień gracza.
    void setShadowQuality(ShadowQuality quality);
    bool shadowsEnabled() const;

    void setWireframeEnabled(bool enabled);
    // Podgląd danych renderera (panel F6): Renderer::setDebugView + potoki materiałów (overdraw zmienia ich mieszanie).
    void setRenderDebugView(RenderDebugView view);
    bool isWireframeEnabled() const;
    void setTessellationEnabled(bool enabled);
    bool isTessellationEnabled() const;
    bool isTessellationSupported() const;
    void setTessellationLevel(float level);
    float getTessellationLevel() const;
    void setTextureFilter(TextureFilter filter);
    TextureFilter getTextureFilter() const;

    // Zasięg cieni słońca; startDistance - od jakiej odległości od kamery zaczynają się kaskady;
    // splitLambda - rozkład kaskad (0 równomierny .. 1 logarytmiczny).
    void configureDirectionalShadow(float halfSize, float startDistance = 0.0f, float splitLambda = 0.6f);

    void setLightingEnabled(bool enabled);
    bool isLightingEnabled() const;

    void setAmbientStrength(float strength);
    void setAmbientColor(float r, float g, float b);          // otoczenie od nieba
    void setAmbientGroundColor(float r, float g, float b);    // otoczenie od ziemi (ambient hemisferyczny)

    void setFogEnabled(bool enabled);
    bool isFogEnabled() const;
    // Mgła wolumetryczna z mapy (pas mgły przy ziemi i w dolinach) - osobno od odległościowej (setFogEnabled), żeby je porównywać.
    void setVolumetricFogEnabled(bool enabled);
    bool isVolumetricFogEnabled() const { return volumetricFogEnabled_; }
    // Siła poświaty lamp i ognisk w mgle wolumetrycznej (VolumetricFogRenderer::setLocalLightGlow; mapa JSON:
    // fog.lightGlow). Zostaje po zmianie mapy, jeśli mapa jej nie podaje.
    void setVolumetricFogLightGlow(float strength);
    void setFogColor(float r, float g, float b);
    void setFogStart(float start);
    void setFogEnd(float end);
    void setFogDensity(float density);

    void setWindTime(float time);
    float getWindTime() const;
    void setWindStrength(float strength);
    float getWindStrength() const;

    // Wczytuje mapę z pliku JSON (opis sekcji: engine_map.cpp). Usuwa elementy poprzedniej mapy.
    bool loadMap(const std::string& path, Scene* scene);
    std::shared_ptr<SkydomeRenderer> getSkydome() const { return currentSkydome_; }
    std::shared_ptr<OceanRenderer> getOcean() const { return currentOcean_; }
    std::shared_ptr<Md2ModelData> getMd2Model() const { return currentMd2Model_; }
    std::shared_ptr<Md2AnimationState> getMd2Anim() const { return currentMd2Anim_; }

    std::function<void(float, Engine&)> onUpdate;

private:
    std::unique_ptr<Platform> platform;
    std::shared_ptr<VulkanContext> vulkanContext;
    std::unique_ptr<MaterialSystem> materialSystem;
    std::unique_ptr<AssetRegistry> assetRegistry;
    std::unique_ptr<MeshManager> meshManager;
    std::unique_ptr<Renderer> renderer;
    // Pula wątków roboczych (Job System) - jeden na cały silnik, żyje do końca aplikacji.
    // Inicjalizowana z liczbą rdzeni logicznych - 1 (main thread + worker threads).
    JobSystem jobSystem_;
    std::unique_ptr<FontManager> fontManager;
    MaterialManager materialManager;
    SceneManager sceneManager;
    RenderScene emptyRenderScene_;   // gdy nie ma aktywnej sceny (paczki klatki trzyma Scene::frameRenderScene)

    bool initialized = false;
    bool running = false;

    TimeDelta deltaTimeMs{0};
    std::chrono::steady_clock::time_point lastFrameTime_{};

    uint64_t frameCount = 0;
    float fpsUpdateTimer = 0.0f;
    float currentFPS = 0.0f;
    uint64_t lastFPSUpdateFrame = 0;

    Scene* activeScene();
    const Scene* activeScene() const;

    void update(TimeDelta deltaTime);
    void renderFrame();

    // Sekcje pliku mapy (engine_map.cpp).
    void clearMapFeatures();
    void loadMapAtmosphere(const nlohmann::json& root);
    void loadMapSkyAndOcean(const nlohmann::json& root, Scene* scene);
    void loadMapVolumetricFog(const nlohmann::json& root);
    void loadMapCamera(const nlohmann::json& root, Scene* scene);
    void loadMap3dsModels(const nlohmann::json& root, Scene* scene);
    void loadMapMd2Characters(const nlohmann::json& root, Scene* scene);
    void loadMapGltfModels(const nlohmann::json& root, Scene* scene);
    void loadMapSkinnedModels(const nlohmann::json& root, Scene* scene);
    TimeDelta calculateDeltaTimeMs();

    CameraController cameraController;
    InputSnapshot currentInput_{};
    InputSnapshot previousInput_{};
    InputActionMap inputActions_;
    int frameRateLimit_ = 0;

    std::shared_ptr<TextOverlayRenderer> textOverlayRenderer_;
    std::shared_ptr<VolumetricFogRenderer> volumetricFogRenderer_;
    bool volumetricFogEnabled_ = true;
    float volumetricFogLightGlow_ = 1.0f;
    std::unique_ptr<ShaderHotReload> shaderHotReload_;
    std::unique_ptr<AudioSystem> audio_;
    std::unique_ptr<class Benchmark> benchmark_;   // ENGINE_BENCHMARK - pomiar wydajności, potem wyjście (core/benchmark.h)
    void finishBenchmark();

    std::shared_ptr<SkydomeRenderer> currentSkydome_;
    std::shared_ptr<OceanRenderer> currentOcean_;
    std::shared_ptr<Md2ModelData> currentMd2Model_;
    std::shared_ptr<Md2AnimationState> currentMd2Anim_;
    std::vector<std::unique_ptr<GltfSkinnedModel>> currentBrainModels_;
    std::vector<std::unique_ptr<GltfSkinnedInstance>> currentBrainInstances_;

    struct Md2Instance {
        std::string meshName;
        std::shared_ptr<Md2ModelData> model;
        std::shared_ptr<Md2AnimationState> anim;
    };
    std::vector<Md2Instance> md2Instances_;
    std::vector<MeshData> md2Results_;   // wyniki animacji MD2 z bieżącej klatki (pamięć zostaje między klatkami)

    float tessellationLevel_ = 4.0f;
};

} // namespace engine3d
