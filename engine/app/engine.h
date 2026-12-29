#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "camera/camera_component.h"
#include "camera/camera_controller.h"
#include "render/material_manager.h"
#include "platform/platform.h"
#include "scene/scene_manager.h"
#include "render/backend/vulkan_context.h"
#include "render/material_system.h"
#include "render/render_pass.h"
#include "render/mesh_manager.h"
#include "core/asset_registry.h"
#include "platform/gamepad_mapper.h"
#include "platform/input_actions.h"
#include "core/job_system.h"
#include "feature/font/text_overlay_renderer.h"
#include "core/frame_clock.h"
#include "core/types.h"
#include "render/shadow_quality.h"

namespace engine3d {
namespace physics { class PhysicsWorld; }
class Renderer;
class JsonMap;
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
 * - JsonMap: mapa z pliku JSON (niebo, ocean, mgła, modele animowane).
 *
 * Zasada: Engine ma własną metodę tylko wtedy, gdy łączy ona kilka podsystemów (np. tryb siatki zmienia renderer i
 * potoki materiałów). Ustawienia jednego podsystemu woła się wprost na nim: getRenderer()->setShadowsEnabled(...),
 * getPlatform()->setFullscreen(...), map().setVolumetricFogEnabled(...).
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
    const Renderer* getRenderer() const { return renderer.get(); }
    const Platform* getPlatform() const { return platform.get(); }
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

    float getCurrentFPS() const { return clock_.fps(); }
    const InputSnapshot& input() const { return currentInput_; }
    bool actionDown(std::string_view action) const;
    bool actionPressed(std::string_view action) const;
    // Siła akcji 0..1: klawisz = 1, gałka albo spust pada = wychylenie (InputActionMap::bindPadAxis).
    float actionValue(std::string_view action) const;
    // Układ pada: które przyciski udają które klawisze (GamepadLayout). Wibracje: getPlatform()->rumble(...).
    GamepadMapper& gamepad() { return gamepadMapper_; }
    // Pad odłączony w tej klatce (wyjęty kabel, koniec baterii) - gra może włączyć pauzę.
    bool gamepadLost() const { return previousInput_.gamepad.connected && !currentInput_.gamepad.connected; }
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

    // Czcionka napisów HUD (jedna na grę).
    void loadFont(const std::string& path, uint32_t pixelHeight = 48);
    // Napis HUD na tę klatkę; x, y w pikselach, y = linia bazowa (litery stoją NA niej, w górę od y).
    void setTextLabel(const std::string& text, float x, float y, float scale = 1.0f,
                      const std::array<float, 4>& color = {1.0f, 1.0f, 1.0f, 1.0f}, float depth = 0.0f);

    // Szerokość napisu w pikselach przy danej skali (do wyrównywania tekstu HUD).
    float measureText(const std::string& text, float scale = 1.0f) const;
    // Wysokość wczytanej czcionki w pikselach (skala 1); 0, dopóki nie ma czcionki.
    float fontHeight() const;

    void enableShaderHotReload(bool enable);

    void configureScene(Scene& scene);

    void setFrameRateLimit(int fps);
    // Bieżący limit klatek na sekundę (0 = bez limitu) - np. panel F6 zapamiętuje go przed wyłączeniem.
    [[nodiscard]] int frameRateLimit() const { return frameRateLimit_; }

    // Tryb siatki: rysowane są same krawędzie trójkątów.
    void setWireframeEnabled(bool enabled);
    // Teselacja terenu (potoki z shaderami podziału trójkątów albo bez nich).
    void setTessellationEnabled(bool enabled);
    // Podgląd danych renderera (panel F6): Renderer::setDebugView + potoki materiałów (overdraw zmienia ich mieszanie).
    void setRenderDebugView(RenderDebugView view);
    // Kolor mgły odległościowej (renderer) i wolumetrycznej (mapa) naraz.
    void setFogColor(float r, float g, float b);

    // Mapa z pliku JSON: map().load(ścieżka, scena), map().skydome(), map().ocean()...
    JsonMap& map() { return *map_; }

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
    MaterialManager materialManager;
    SceneManager sceneManager;
    RenderScene emptyRenderScene_;   // gdy nie ma aktywnej sceny (paczki klatki trzyma Scene::frameRenderScene)

    bool initialized = false;
    bool running = false;

    FrameClock clock_;

    Scene* activeScene();
    const Scene* activeScene() const;

    void update(TimeDelta deltaTime);
    void renderFrame();
    void applyDebugEnvironment();
    void rebuildMaterialInstances();

    CameraController cameraController;
    InputSnapshot currentInput_{};
    InputSnapshot previousInput_{};
    InputActionMap inputActions_;
    GamepadMapper gamepadMapper_;
    void readInput();
    int frameRateLimit_ = 0;

    std::shared_ptr<TextOverlayRenderer> textOverlayRenderer_;
    std::unique_ptr<ShaderHotReload> shaderHotReload_;
    std::unique_ptr<AudioSystem> audio_;
    std::unique_ptr<class Benchmark> benchmark_;   // ENGINE_BENCHMARK - pomiar wydajności, potem wyjście (app/benchmark.h)
    void finishBenchmark();

    std::unique_ptr<JsonMap> map_;
};

} // namespace engine3d
