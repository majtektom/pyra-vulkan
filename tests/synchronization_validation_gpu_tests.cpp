#include <SDL3/SDL.h>
#include <chrono>
#include <algorithm>
#include <cmath>
#include "feature/fog/volumetric_fog_renderer.h"
#include <iostream>
#include <stdexcept>
#include "app/engine.h"
#include "core/entity.h"
#include "scene/mesh_component.h"
#include "camera/camera_component.h"
#include "platform/platform.h"
#include "render/renderer.h"
#include "render/backend/validation_diagnostics.h"
#include "render/shader_path.h"

using namespace engine3d;
namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
// Najprostsza siatka testowa - jeden trójkąt.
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
// Podmienia zasoby w trakcie renderowania (siatka, siatka tylko wysłana i od razu usunięta, tekstura, filtr) -
// warstwa synchronizacji Vulkana zgłosi błąd, jeśli coś zwolnimy, zanim GPU skończy z tego korzystać.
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
    engine.getRenderer()->setTextureFilter(iteration % 2 ? TextureFilter::Linear : TextureFilter::Nearest);
}
}

// Test na prawdziwym GPU z walidacją synchronizacji (ENGINE_VALIDATION=1 ENGINE_SYNC_VALIDATION=1): renderuje scenę
// z cieniami i mgłą wolumetryczną, podmieniając zasoby w kolejnych klatkach; błąd = komunikat walidacji w raporcie.
int main() {
    std::shared_ptr<const vk::ValidationDiagnostics> report;
    bool success = false;
    {
        Engine engine;
        try {
            require(SDL_setenv_unsafe("ENGINE_GPU_PROFILE", "1", 1) == 0, "cannot enable GPU profiling in test");
            require(engine.initialize("Synchronization Validation regression", 320, 240), "engine initialization failed");
            report = engine.validationDiagnostics();
            require(report && engine.synchronizationValidationEnabled(), "run with ENGINE_SYNC_VALIDATION=1 and ENGINE_VALIDATION=1");
            engine.setFrameRateLimit(120);
            engine.getRenderer()->setShadowsEnabled(true);
            auto fog = std::make_shared<VolumetricFogRenderer>();
            fog->configure(shaderPath("fog"));
            fog->setEnabled(true);
            engine.getRenderer()->addFeature(fog);
            require(fog->isActive(), "fog must be active to test its GPU timestamps");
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
            uint64_t minimizedSamples = 0;
            const auto start = std::chrono::steady_clock::now();
            engine.onUpdate = [&](float, Engine& e) {
                require(std::chrono::steady_clock::now() - start < std::chrono::seconds(45), "scenario timed out (window manager may not support minimize)");
                ++ticks; ++phaseTicks;
                if (ticks == 1) e.getPlatform()->grabPointer(false);
                auto* window = e.getPlatform()->nativeWindow();
                if (phase == Phase::Warmup && phaseTicks >= 8) {
                    e.getPlatform()->setWindowSize(384, 256);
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
                    if (minimizedTicks == 4) minimizedSamples = e.getRenderer()->gpuProfile().completedSamples;
                    if (minimizedTicks > 4)
                        require(e.getRenderer()->gpuProfile().completedSamples == minimizedSamples,
                                "minimized CPU iterations must not add GPU frame samples");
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
            const auto gpu = engine.getRenderer()->gpuProfile();
            require(gpu.enabled && gpu.completedSamples > 0 && gpu.submissionValue > 0, "GPU timestamp samples were not collected");
            const auto uploads = engine.getMeshManager()->uploadStats();
            require(uploads.submittedBatches > 0 && uploads.submittedBytes > 0, "mesh uploads were not submitted in batches");
            std::cout << "[syncval-test] mesh uploads: queue="
                      << (uploads.dedicatedTransferQueue ? "transfer" : "graphics fallback")
                      << ", batches=" << uploads.submittedBatches
                      << ", bytes=" << uploads.submittedBytes
                      << ", completed=" << uploads.completedBatches
                      << ", last completion latency=" << uploads.lastCompletionLatencyMs << " ms\n";
            for (const char* label : {"klatka", "cienie", "G-Buffer", "oświetlenie", "VolumetricFogRenderer.pre", "VolumetricFogRenderer.draw"}) {
                const auto timing = std::find_if(gpu.timings.begin(), gpu.timings.end(), [&](const auto& t) { return t.name == label; });
                require(timing != gpu.timings.end() && std::isfinite(timing->milliseconds) && timing->milliseconds >= 0,
                        "missing or invalid GPU pass timing");
                std::cout << "[syncval-test] GPU " << timing->name << ": " << timing->milliseconds << " ms\n";
            }
            std::cout << "[syncval-test] GPU samples=" << gpu.completedSamples << '\n';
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
