#include <SDL3/SDL.h>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include "core/engine.h"
#include "core/entity.h"
#include "core/mesh_component.h"
#include "camera/camera_component.h"
#include "platform/platform.h"
#include "render/renderer.h"
#include "render/backend/validation_diagnostics.h"

using namespace engine3d;
namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
MeshData triangle() {
    MeshData mesh;
    mesh.vertices = {
        {{{-0.5f, -0.5f, 0}}, {{0, 0, 1}}, {{1, 1, 1}}, {{0, 0}}},
        {{{ 0.5f, -0.5f, 0}}, {{0, 0, 1}}, {{1, 1, 1}}, {{1, 0}}},
        {{{ 0.0f,  0.5f, 0}}, {{0, 0, 1}}, {{1, 1, 1}}, {{0.5f, 1}}}
    };
    mesh.indices = {0, 1, 2};
    return mesh;
}
void reloadResources(Engine& engine, const MeshData& mesh, unsigned iteration) {
    auto* meshes = engine.getMeshManager();
    meshes->removeMesh("sync-triangle");
    meshes->loadMesh("sync-triangle", mesh);
    // Upload bez renderowania: usunięty cel kopii też musi przeżyć pracę GPU.
    meshes->loadMesh("upload-only", mesh);
    meshes->flushUploads();
    meshes->removeMesh("upload-only");
    const auto handle = engine.getRenderer()->loadTextureFromMemory("sync-texture", std::vector<float>(16, float(iteration % 256)), 4, 4);
    require(handle.isValid(), "texture reload failed");
    engine.setTextureFilter(iteration % 2 ? TextureFilter::Linear : TextureFilter::Nearest);
}
}

int main() {
    std::shared_ptr<const vk::ValidationDiagnostics> report;
    bool success = false;
    {
        Engine engine;
        try {
            require(engine.initialize("Synchronization Validation regression", 320, 240), "engine initialization failed");
            report = engine.validationDiagnostics();
            require(report && engine.synchronizationValidationEnabled(), "run with ENGINE_SYNC_VALIDATION=1 and ENGINE_VALIDATION=1");
            engine.setFrameRateLimit(120);
            engine.setShadowsEnabled(false);
            const auto mesh = triangle();
            engine.getMeshManager()->loadMesh("sync-triangle", mesh);
            Material material;
            material.name = "sync-material";
            material.textureHandle = engine.getRenderer()->loadTextureFromMemory("sync-texture", std::vector<float>(16, 180), 4, 4);
            material.cullMode = CullMode::Disabled;
            const auto materialHandle = engine.getMaterialManager()->add(material);
            auto* scene = engine.getSceneManager()->activeScene();
            auto* object = scene->createEntity("sync-object");
            object->addComponent<MeshComponent>("sync-triangle")->materialHandle = materialHandle;
            auto* cameraEntity = scene->createEntity("camera");
            cameraEntity->transform().position = {0, 0, 2};
            auto* camera = cameraEntity->addComponent<CameraComponent>();
            camera->target = {0, 0, 0};
            scene->setActiveCamera(camera);

            enum class Phase { Warmup, Resize, Reload, Minimize, Minimized, Restore, Finish };
            Phase phase = Phase::Warmup;
            unsigned ticks = 0, phaseTicks = 0, minimizedTicks = 0;
            bool resized = false, restored = false;
            const auto start = std::chrono::steady_clock::now();
            engine.onUpdate = [&](float, Engine& e) {
                require(std::chrono::steady_clock::now() - start < std::chrono::seconds(45), "scenario timed out (window manager may not support minimize)");
                ++ticks; ++phaseTicks;
                if (ticks == 1) e.getPlatform()->grabPointer(false);
                auto* window = e.getPlatform()->nativeWindow();
                if (phase == Phase::Warmup && phaseTicks >= 8) {
                    e.setWindowSize(384, 256);
                    phase = Phase::Resize; phaseTicks = 0;
                } else if (phase == Phase::Resize && e.getRenderer()->width() == 384 && e.getRenderer()->height() == 256) {
                    resized = true; phase = Phase::Reload; phaseTicks = 0;
                    std::cout << "[syncval-test] resize: OK" << std::endl;
                } else if (phase == Phase::Reload) {
                    reloadResources(e, mesh, ticks);
                    if (phaseTicks >= 8) {
                        require(SDL_MinimizeWindow(window), "SDL_MinimizeWindow failed");
                        phase = Phase::Minimize; phaseTicks = 0;
                    }
                } else if (phase == Phase::Minimize && e.getPlatform()->isMinimized()) {
                    phase = Phase::Minimized; phaseTicks = 0;
                } else if (phase == Phase::Minimized) {
                    require(e.getPlatform()->isMinimized(), "window restored before minimized scenario completed");
                    reloadResources(e, mesh, ticks);
                    ++minimizedTicks;
                    if (minimizedTicks >= 12) {
                        require(SDL_RestoreWindow(window), "SDL_RestoreWindow failed");
                        require(SDL_RaiseWindow(window), "SDL_RaiseWindow failed");
                        require(SDL_SyncWindow(window), "restore request timed out");
                        phase = Phase::Restore; phaseTicks = 0;
                        std::cout << "[syncval-test] reload and removal during 12 minimized iterations: OK" << std::endl;
                    }
                } else if (phase == Phase::Restore && !e.getPlatform()->isMinimized()) {
                    restored = true; phase = Phase::Finish; phaseTicks = 0;
                } else if (phase == Phase::Finish) {
                    reloadResources(e, mesh, ticks);
                    if (phaseTicks >= 8) e.requestQuit();
                }
            };
            engine.run();
            require(resized && restored && minimizedTicks >= 12 && phase == Phase::Finish && phaseTicks >= 8,
                    "scenario ended without covering every phase");
            success = true;
        } catch (const std::exception& e) {
            std::cerr << "[syncval-test] FAIL: " << e.what() << '\n';
        }
        if (!report) report = engine.validationDiagnostics();
        engine.cleanup(); // Błędy czasu życia podczas zamykania również są błędami testu.
    } // Odczyt raportu dopiero po destruktorze Engine i wszystkich jego podsystemów.
    if (report) {
        std::cout << "[syncval-test] validation errors=" << report->errors()
                  << ", synchronization errors=" << report->synchronizationErrors()
                  << ", warnings=" << report->warnings() << '\n';
        success = success && report->errors() == 0;
    }
    return success ? 0 : 1;
}
