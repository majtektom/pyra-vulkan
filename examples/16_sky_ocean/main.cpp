/**
 * 16_sky_ocean - niebo i ocean sterowane suwakami, z wyspą odbijającą się w wodzie.
 *
 * Panel po prawej zmienia wszystkie ustawienia oceanu (OceanConfig) na żywo: wiatr (prędkość, kierunek, rozbieg),
 * wysokość, regularność i prędkość fal, pianę, poziom wody, a do tego niebo (pora dnia, chmury, burza) i odbicia terenu.
 * Lista "Odbicia w wodzie": samo niebo, z ekranu (SSR) albo promienie (RT, karta z ray query) - wtedy woda odbija także
 * góry spoza ekranu. Ptaszek "Światło otoczenia RT": zbocza dostają światło odbite od otoczenia. "Lampy na brzegu": pochodnie
 * i halogeny skierowane na wodę (najlepiej widać je przy nocnym niebie).
 * Przycisk "JSON mapy do logu" podaje w logu gotowe sekcje "ocean" i "skydome" do pliku mapy.
 *
 * Sterowanie: kursor klika w panel, przytrzymany prawy przycisk myszy obraca kamerę, WASD + spacja / lewy Ctrl - lot
 * (pod wodę też), dwie listy gotowych ustawień: ocean (także klawisze 1-9 i 0) i niebo (te same z Shiftem), Tab -
 * ukryj / pokaż panel (bez panelu mysz obraca kamerę od razu), Esc - wyjście.
 *
 * Pliki: main.cpp (silnik, niebo, kamera, pętla), island.cpp (teren), lamps.cpp (pochodnie i halogeny), ocean_panel.cpp (okno z suwakami).
 * Do zrzutów: OCEAN_PRESET=1..10 (ocean), OCEAN_SKY=1..11 (niebo), OCEAN_HOUR=<godzina>, OCEAN_PANEL=0 (bez panelu),
 * OCEAN_CAM=x,y,z,celX,celY,celZ; ENGINE_RT_REFLECTIONS=1, ENGINE_RT_GI=1 - śledzenie promieni od startu.
 */
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>

#include "camera/camera_component.h"
#include "camera/camera_controller.h"
#include "camera/fly_camera.h"
#include "app/engine.h"
#include "core/entity.h"
#include "core/env.h"
#include "feature/gui/gui.h"
#include "island.h"
#include "lamps.h"
#include "object/ocean_renderer.h"
#include "object/sky_sun.h"
#include "object/skydome_renderer.h"
#include "object/terrain/terrain.h"
#include "ocean_panel.h"
#include "render/renderer.h"
#include "render/shader_path.h"

using namespace engine3d;
using namespace ocean_demo;

namespace {

// Kopuła nieba (chmury, tarcza słońca, barwy zależne od godziny). Światło dla sceny to osobna encja - addSkySun.
std::shared_ptr<SkydomeRenderer> addSkydome(Renderer* renderer) {
    auto skydome = std::make_shared<SkydomeRenderer>();
    SkydomeConfig cfg;
    cfg.enabled = true;
    cfg.enableSunLight = true;
    cfg.cloudSpeed1 = 0.15f;
    cfg.cloudScale1 = 800.0f;
    skydome->configure(cfg, shaderPath("skydome"), "skydome");
    skydome->setEnabled(true);
    renderer->addFeature(skydome);
    return skydome;
}

// Ocean z ustawieniami startowymi; dalej zmienia je panel (OceanRenderer::setConfig).
std::shared_ptr<OceanRenderer> addOcean(Renderer* renderer, const OceanConfig& config) {
    auto ocean = std::make_shared<OceanRenderer>();
    ocean->configure(config, shaderPath("ocean"), "ocean");
    ocean->setEnabled(true);
    renderer->addFeature(ocean);
    return ocean;
}

// Kamera nisko nad wodą w wejściu do zatoki, patrzy na góry po drugiej stronie - tak odbicia widać najlepiej.
void setupCamera(Engine& engine, Scene* scene) {
    auto* camera = scene->createEntity("main_camera")->addComponent<CameraComponent>();
    Vec3 position{kBayX + 60.0f, kWaterLevel + 9.0f, kBayZ + 260.0f};
    Vec3 target{kBayX - 40.0f, kWaterLevel + 22.0f, kBayZ - 300.0f};
    if (const char* place = env::get("OCEAN_CAM")) {
        Vec3 p{}, t{};
        if (std::sscanf(place, "%f,%f,%f,%f,%f,%f", &p.x, &p.y, &p.z, &t.x, &t.y, &t.z) == 6) {
            position = p;
            target = t;
        }
    }
    camera->getOwner()->transform().position = position;
    camera->target = target;
    camera->fieldOfViewDegrees = 60.0f;
    camera->nearPlane = 0.5f;
    camera->farPlane = 18000.0f;
    camera->autoAspect = true;
    scene->setActiveCamera(camera);
    engine.getCameraController()->setPositionAndTarget(position, target);
}

// Przesuwa kamerę w pionie razem z wodą (suwak "Poziom wody" zatapiałby widok), a kamerę tuż nad taflą podnosi ponad
// grzbiety nowych fal - sztorm przelewałby się przez nią. Kamera pod wodą zostaje pod wodą.
void keepCameraAboveWaves(Engine& engine, const OceanConfig& before, const OceanConfig& now) {
    CameraComponent* camera = engine.getSceneManager()->activeScene()->activeCamera();
    if (!camera) return;
    const float height = camera->getOwner()->transform().position.y - before.waterLevel;
    const float wanted = height > 0.0f ? std::max(height, significantHeight(now) * 1.3f) : height;
    const Vec3 offset{0.0f, now.waterLevel + wanted - (before.waterLevel + height), 0.0f};
    if (offset.y == 0.0f) return;
    engine.getCameraController()->setPositionAndTarget(camera->getOwner()->transform().position + offset, camera->target + offset);
}

// GUI z tekstem silnika i kursorem w oknie gry.
std::shared_ptr<GuiMgr> createGui(Engine& engine) {
    auto gui = std::make_shared<GuiMgr>();
    gui->useEngineText(engine);
    engine.getRenderer()->addFeature(gui);
    return gui;
}

// FPS i lista klawiszy w lewym górnym rogu.
void drawHud(Engine& e) {
    e.setTextLabel("FPS: " + std::to_string(static_cast<int>(e.getCurrentFPS())), 10, 28, 0.6f, {1.0f, 1.0f, 0.3f, 1.0f});
    e.setTextLabel("WASD, spacja / Ctrl - lot | prawy przycisk myszy - obrót | 1-0 - gotowe morza, z Shiftem nieba | Tab - panel", 10, 54,
                   0.42f, {0.9f, 0.95f, 1.0f, 1.0f});
}

}  // namespace

// Budowa sceny krokami, potem pętla: panel -> ustawienia -> ocean i niebo.
int main() {
    Engine engine;
    if (!engine.initialize("engine3d: niebo i ocean", 1440, 900)) return 1;
    Scene* scene = engine.getSceneManager()->activeScene();
    if (!scene) return 1;
    engine.inputActions().clearAll();
    FlyCamera::bindDefaultKeys(engine.inputActions());
    // Pad: Y pokazuje i chowa panel suwaków. Z panelem lewa gałka prowadzi kursor (A klika), bez niego - lata kamera.
    GamepadLayout padCursor = GamepadLayout::menu();
    std::erase_if(padCursor.bindings, [](const GamepadLayout::Binding& b) { return b.mouseButton == 1; });   // X chowałby kursor
    engine.gamepad().setCursorLayout(padCursor.key(PadButton::Y, SDL_SCANCODE_TAB));
    engine.gamepad().setGameLayout(GamepadLayout::game().key(PadButton::Y, SDL_SCANCODE_TAB));
    engine.loadFont("assets/fonts/LiberationSerif-Regular.ttf", 40);
    engine.setTessellationEnabled(true);
    engine.getRenderer()->setLightingEnabled(true);   // domyślnie wyłączone - teren miałby jasność tekstury o każdej porze dnia
    engine.getRenderer()->setShadowsEnabled(true);    // też domyślnie wyłączone; granie rzucają cień na klify i wodę
    engine.getRenderer()->configureDirectionalShadow(900.0f);

    DemoSettings settings;
    settings.ocean.waterLevel = kWaterLevel;
    applyOceanPreset(settings, std::clamp(env::integer("OCEAN_PRESET").value_or(4), 1, kOceanPresetCount) - 1);
    applySkyPreset(settings, std::clamp(env::integer("OCEAN_SKY").value_or(2), 1, kSkyPresetCount) - 1);
    settings.hour = env::number("OCEAN_HOUR").value_or(settings.hour);

    // Silnik mógł już włączyć RT zmiennymi środowiskowymi - panel zaczyna od tego stanu.
    Renderer* renderer = engine.getRenderer();
    if (renderer->rayTracedReflections() && renderer->rayTracingSupported()) settings.reflections = Reflections::RayTraced;
    settings.quality = renderer->graphicsQuality();   // dobrana do karty albo z ENGINE_QUALITY
    settings.rtLighting = renderer->rayTracedLighting() && renderer->rayTracingSupported();

    auto skydome = addSkydome(renderer);
    auto ocean = addOcean(renderer, settings.ocean);
    const std::shared_ptr<Terrain> island = createIsland(engine, *scene);
    ShoreLamps lamps(engine, *scene, *island);
    setupCamera(engine, scene);
    LightComponent* sun = addSkySun(*scene, *skydome);

    // Jedno miejsce, w którym ustawienia panelu trafiają do silnika.
    const auto applySettings = [&] {
        keepCameraAboveWaves(engine, ocean->config(), settings.ocean);
        ocean->setConfig(settings.ocean);
        ocean->setReflectionsEnabled(settings.reflections != Reflections::SkyOnly);
        // Zmiana poziomu tworzy od nowa obrazy sceny, więc tylko gdy gracz wybrał inny (suwaki wołają tę funkcję bez przerwy).
        if (settings.quality != renderer->graphicsQuality()) {
            renderer->setGraphicsQuality(settings.quality);
            settings.quality = renderer->graphicsQuality();   // ENGINE_QUALITY wygrywa z listą
        }
        // Niska jakość (domyślna na zintegrowanej karcie) wyłącza odbicia sceny w wodzie. Tutaj są głównym tematem, więc decyduje
        // lista w panelu; reszta poziomu (rozdzielczość, chmury) zostaje.
        GraphicsQualityPreset quality = renderer->qualityPreset();
        quality.waterReflections = settings.reflections != Reflections::SkyOnly;
        renderer->setQualityPreset(quality);
        renderer->setRayTracedReflections(settings.reflections == Reflections::RayTraced);
        renderer->setRayTracedLighting(settings.rtLighting);
        lamps.setEnabled(settings.lamps);
        SkydomeConfig sky = skydome->getConfig();
        sky.cloudCoverage = settings.clouds;
        sky.storminess = settings.storm;
        sky.cirrus = settings.cirrus;
        sky.cloudScale0 = settings.cloudSize;
        sky.cloudHeight = settings.cloudHeight;
        sky.cloudSpeed0 = settings.cloudSpeed / kCloudUnitSpeed;
        skydome->setConfig(sky);
        skydome->setTimeOfDay(settings.hour);
    };
    auto gui = createGui(engine);
    OceanPanel panel(*gui, settings, renderer->rayTracingSupported(), applySettings);
    panel.setVisible(env::flag("OCEAN_PANEL").value_or(true));
    applySettings();

    float time = 0.0f;
    engine.onUpdate = [&](float dt, Engine& e) {
        if (e.keyPressed(SDL_SCANCODE_ESCAPE)) e.requestQuit();
        if (e.keyPressed(SDL_SCANCODE_TAB)) panel.setVisible(!panel.visible());
        // Klawisze 1-9 i 0 (w SDL leżą po kolei): gotowe morza, z Shiftem - nieba.
        for (int i = 0; i < 10; ++i) {
            if (!e.keyPressed(SDL_SCANCODE_1 + i)) continue;
            const bool sky = e.input().keys[SDL_SCANCODE_LSHIFT] || e.input().keys[SDL_SCANCODE_RSHIFT];
            if (sky) applySkyPreset(settings, i);
            else applyOceanPreset(settings, i);
            panel.sync();
            applySettings();
        }

        time += dt;
        ocean->setTime(time);
        skydome->setCloudTime(time);
        updateSkySun(e, *skydome, *sun);
        lamps.update(time);
        // Mgła w kolorze nieba przy horyzoncie - morze w oddali łączy się z niebem bez ostrej kreski.
        const Vec3 horizon = skydome->getHorizonColor();
        e.setFogColor(horizon.x, horizon.y, horizon.z);

        // Widoczny panel: mysz prowadzi kursor, a kamerę obraca dopiero z prawym przyciskiem.
        const bool look = !panel.visible() || e.mouseDown(1);
        gui->enableCursor(!look);
        FlyCamera::update(e, dt, 60.0f, look);

        const auto width = static_cast<float>(e.getRenderer()->width());
        panel.layout(width);
        panel.showSeaWind(ocean->currentWind().speed);
        gui->update(e.input(), *e.getPlatform(), width, static_cast<float>(e.getRenderer()->height()));
        gui->renderGui();
        drawHud(e);
    };
    engine.run();
    return 0;
}
