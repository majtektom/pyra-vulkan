/**
 * 15_lights_materials - światła i materiały: galeria kul z różnymi materiałami, samochodzik ToyCar i pokaz
 * ponad stu świateł (ruchomych, zmieniających barwę, z cieniami), domyślnie nocą.
 *
 * Pliki:
 *  - main.cpp              kroki budowy sceny (niebo i słońce, podłoga, galeria, samochód, pokaz), kamera, HUD,
 *  - material_gallery.cpp  galeria kul: szkło, metale, lakier, emisja, mapy tekstur, efekty forward (z napisami),
 *  - toy_car.cpp           ToyCar.glb obracający się w miejscu (lakier, szyby, meszek z rozszerzeń glTF),
 *  - light_show.cpp        lampy, karuzela kul, pierścień tęczy, reflektory, parkiet 8 x 8, świetliki.
 *
 * Czego się tu nauczysz: światła lokalne liczy renderer w klastrach (każdy piksel bierze tylko światła, które do
 * niego sięgają), mapy cieni dostają 4 światła lokalne (najpierw te z shadowPriority), światło można co klatkę
 * przesuwać i barwić (LightComponent: position przez transform, color, intensity, direction), a świecącą kulkę
 * przebarwia się podmianą materiału.
 *
 * Sterowanie: WASD + mysz, spacja / lewy Ctrl - góra / dół, N - dzień / noc, L - oświetlenie, P - pauza pokazu,
 * 1-4 - widoki (całość, galeria, samochód, parkiet), F6 - panel renderera, Esc - wyjście.
 * Zmienne: LM_DAY=1 - start w dzień, LM_VIEW=1..4 - widok startowy, LM_CAMERA=x,y,z,celX,celY,celZ - kamera,
 * LM_TIME=<s> - czas pokazu na starcie (zrzuty), LM_RENDER_DEBUG=1 - panel F6 otwarty od startu.
 * ENGINE_LIGHT_CLUSTERS_DEBUG=1 - mapa cieplna: ile świateł liczy każdy fragment ekranu.
 */
#include <SDL3/SDL.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "camera/camera_component.h"
#include "camera/fly_camera.h"
#include "app/engine.h"
#include "core/entity.h"
#include "core/light_component.h"
#include "scene/mesh_component.h"
#include "feature/gui/gui.h"
#include "feature/gui/render_debug_window.h"
#include "object/skybox_renderer.h"
#include "render/material_manager.h"
#include "render/renderer.h"
#include "scene/scene.h"

#include "light_show.h"
#include "material_gallery.h"
#include "toy_car.h"
#include "render/shader_path.h"
#include "core/env.h"

using namespace engine3d;

namespace {

constexpr const char* kActionToggleLighting = "render.toggle_lighting";
constexpr const char* kActionToggleNight = "render.toggle_night";
constexpr const char* kActionPause = "show.pause";

// Układ sceny: galeria na środku (rzędy w stronę -Z), samochód po prawej, parkiet po lewej.
const Vec3 kGalleryOrigin{0.0f, 0.0f, 0.0f};
const Vec3 kCarCenter{48.0f, 0.0f, -28.0f};
const Vec3 kPlazaCenter{-50.0f, 0.0f, -28.0f};

// Widoki pod klawiszami 1-4: położenie kamery i punkt, na który patrzy.
struct View {
    Vec3 position;
    Vec3 target;
};
const std::array<View, 4> kViews{{
    {{0.0f, 38.0f, 42.0f}, {0.0f, 0.0f, -30.0f}},         // 1: całość z góry
    {{0.0f, 6.0f, 9.0f}, {0.0f, 2.0f, -14.0f}},           // 2: galeria - pierwsze rzędy
    {{48.0f, 9.0f, 0.0f}, {48.0f, 2.5f, -28.0f}},         // 3: samochód
    {{-50.0f, 14.0f, 0.0f}, {-50.0f, 0.0f, -28.0f}},      // 4: parkiet
}};

// Słońce/księżyc i niebo - przełączane klawiszem N.
struct Sky {
    LightComponent* sun = nullptr;
    std::shared_ptr<SkyboxRenderer> skybox;
    bool night = true;
};

// Klawisze: ruch kamery (FlyCamera) i przełączniki przykładu.
void configureBindings(Engine& engine) {
    auto& map = engine.inputActions();
    map.clearAll();
    FlyCamera::bindDefaultKeys(map);
    map.bindKey(kActionToggleLighting, SDL_SCANCODE_L);
    map.bindKey(kActionToggleNight, SDL_SCANCODE_N);
    map.bindKey(kActionPause, SDL_SCANCODE_P);
}

// Dzień albo noc: w nocy słaby, chłodny księżyc, ciemne otoczenie i niebo - widać głównie światła pokazu
// i materiały świecące same (emisja). W dzień słońce zagłusza małe światła.
void applyDayNight(Engine& e, Sky& sky, bool night) {
    sky.night = night;
    sky.sun->intensity = night ? 0.12f : 3.2f;
    sky.sun->color = night ? Vec3{0.55f, 0.65f, 1.0f} : Vec3{0.9f, 0.9f, 0.7f};
    e.getRenderer()->setAmbientStrength(night ? 0.05f : 0.35f);
    e.getRenderer()->setAmbientColor(night ? 0.25f : 0.45f, night ? 0.3f : 0.48f, night ? 0.5f : 0.55f);
    sky.skybox->setExposure(night ? 0.12f : 0.5f);
}

// --- KROK 1: niebo, słońce, cienie -------------------------------------------------------------------------

// Słońce (nocą księżyc), cienie, skybox i tonemapowanie; startuje nocą, chyba że LM_DAY=1.
Sky setupSky(Engine& engine, Scene* scene) {
    Renderer* renderer = engine.getRenderer();
    renderer->setClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    engine.getRenderer()->setLightingEnabled(true);
    engine.getRenderer()->setShadowsEnabled(true);
    // Odcięcie na poświatę - kulki z emisją > 1 i jasne odblaski dostają bloom.
    renderer->setToneMapping(ToneMapping::Aces, 1.0f);

    Sky sky;
    sky.sun = scene->createDirectionalLight("sun_light", Vec3{2.3f, 2.8f, 2.5f}, Vec3{0.9f, 0.9f, 0.7f}, 3.2f)
                  ->getComponent<LightComponent>();
    engine.getRenderer()->configureDirectionalShadow(160.0f);

    // Skybox z 3 tekstur DDS (boki 1-2, boki 3-4, góra).
    const std::string dir = "assets/skybox/noc";
    sky.skybox = std::make_shared<SkyboxRenderer>();
    SkyboxConfig cfg;
    cfg.enabled = true;
    cfg.directory = dir;
    cfg.size = 3500;
    cfg.verticalOffset = 100;
    sky.skybox->configure(cfg, shaderPath("skybox"));
    sky.skybox->setTextureHandles(renderer->loadTexture("skybox_fb", dir + "/box_12.dds"),
                                  renderer->loadTexture("skybox_lr", dir + "/box_34.dds"),
                                  renderer->loadTexture("skybox_top", dir + "/box_5.dds"));
    sky.skybox->setEnabled(true);
    renderer->addFeature(sky.skybox);

    applyDayNight(engine, sky, !env::flag("LM_DAY").value_or(false));
    return sky;
}

// --- KROK 2: podłoga -----------------------------------------------------------------------------------------

// Duży kwadrat z piaskiem (UV > 1 = powtarzanie tekstury), normalna w górę.
void createFloor(Engine& engine, Scene* scene) {
    const float half = 600.0f;
    const float repeat = 120.0f;
    MeshData floor;
    floor.vertices = {
        {{{-half, 0.0f, -half}}, {{0, 1, 0}}, {{1, 1, 1}}, {{0, 0}}},
        {{{ half, 0.0f, -half}}, {{0, 1, 0}}, {{1, 1, 1}}, {{repeat, 0}}},
        {{{ half, 0.0f,  half}}, {{0, 1, 0}}, {{1, 1, 1}}, {{repeat, repeat}}},
        {{{-half, 0.0f,  half}}, {{0, 1, 0}}, {{1, 1, 1}}, {{0, repeat}}},
    };
    floor.indices = {0, 3, 2, 2, 1, 0};
    engine.getMeshManager()->loadMesh("floor", floor);

    Material sand;
    sand.name = "floor_sand";
    sand.textureHandle = engine.getRenderer()->loadTexture("floor_sand", "assets/textures/piasek.bmp");
    sand.roughnessFactor = 0.9f;
    Entity* e = scene->createEntity("floor");
    e->addComponent<MeshComponent>("floor")->materialHandle = engine.getMaterialManager()->add(sand);
}

// --- KROK 3: kamera ------------------------------------------------------------------------------------------

// Ustawia kamerę w widoku i przekazuje go sterowaniu FlyCamera (inaczej pierwszy ruch myszy wróciłby do starego).
void moveCamera(Engine& engine, CameraComponent* camera, const View& view) {
    camera->getOwner()->transform().position = view.position;
    camera->target = view.target;
    engine.getCameraController()->setPositionAndTarget(view.position, view.target);
}

// Kamera sceny: widok startowy z LM_VIEW (1-4) albo dowolny z LM_CAMERA, domyślnie widok 1 (całość z góry).
CameraComponent* setupCamera(Engine& engine, Scene* scene) {
    auto* camera = scene->createEntity("main_camera")->addComponent<CameraComponent>();
    camera->fieldOfViewDegrees = 55.0f;
    camera->nearPlane = 0.3f;
    // Daleka płaszczyzna musi objąć narożniki skyboxa: sześcian 3500 ma je w odległości do 3500 * sqrt(3) ~ 6060
    // (przy 4000 narożniki nieba były obcinane - czarne trójkąty przy patrzeniu w górę).
    camera->farPlane = 8000.0f;
    scene->setActiveCamera(camera);

    View view = kViews[0];
    if (const auto chosen = env::integer("LM_VIEW")) {
        const int i = *chosen;
        if (i >= 1 && i <= static_cast<int>(kViews.size())) view = kViews[i - 1];
    }
    if (const char* place = env::get("LM_CAMERA")) {
        View custom;
        if (std::sscanf(place, "%f,%f,%f,%f,%f,%f", &custom.position.x, &custom.position.y, &custom.position.z,
                        &custom.target.x, &custom.target.y, &custom.target.z) == 6) {
            view = custom;
        }
    }
    moveCamera(engine, camera, view);
    return camera;
}

// --- KROK 4: GUI (tylko panel F6) i HUD ------------------------------------------------------------------

// GuiMgr z tekstem silnika; kursor GUI włącza panel F6 (RenderDebugWindow), inaczej mysz obraca kamerę.
std::shared_ptr<GuiMgr> createGui(Engine& engine) {
    auto gui = std::make_shared<GuiMgr>();
    gui->setTextDrawFn([&engine](const std::string& text, float x, float y, float scale, std::array<float, 4> color,
                                 float z) { engine.setTextLabel(text, x, y, scale, color, z); });
    gui->setTextMeasureFn([&engine](const std::string& text, float scale) { return engine.measureText(text, scale); });
    gui->enableCursor(false);
    engine.getRenderer()->addFeature(gui);
    return gui;
}

// Napisy: FPS, liczba świateł, stan przełączników i lista klawiszy.
void drawHud(Engine& e, const LightShow& show, const Sky& sky, bool paused) {
    const std::array<float, 4> yellow{1.0f, 1.0f, 0.2f, 1.0f};
    const std::array<float, 4> white{0.9f, 0.92f, 1.0f, 1.0f};
    const std::array<float, 4> grey{0.65f, 0.68f, 0.75f, 1.0f};
    e.setTextLabel("FPS: " + std::to_string(static_cast<int>(e.getCurrentFPS())),
                   e.getRenderer()->width() - 190.0f, 35.0f, 1.0f, yellow);
    e.setTextLabel("Światła i materiały - świateł w scenie: " + std::to_string(show.lightCount() + 1), 10.0f,
                   30.0f, 0.75f, white);
    e.setTextLabel(std::string("Pora [N]: ") + (sky.night ? "noc" : "dzień") + "   Oświetlenie [L]: " +
                       (e.getRenderer()->isLightingEnabled() ? "wł." : "wył.") + "   Pokaz [P]: " + (paused ? "pauza" : "gra"), 10.0f, 60.0f, 0.65f, white);
    e.setTextLabel("WASD + mysz - lot,  1-4 - widoki (całość, galeria, samochód, parkiet),  F6 - panel renderera", 10.0f, 88.0f, 0.55f, grey);
}

} // namespace

// Budowa sceny krokami, potem pętla: pokaz świateł, obrót auta, kamera, HUD.
int main() {
    Engine engine;
    if (!engine.initialize("engine3d: światła i materiały", 1440, 900)) return 1;
    Scene* scene = engine.getSceneManager()->activeScene();
    if (!scene) return 1;
    configureBindings(engine);
    engine.loadFont("assets/fonts/LiberationSerif-Regular.ttf", 48);

    Sky sky = setupSky(engine, scene);
    createFloor(engine, scene);
    const std::vector<GalleryLabel> galleryLabels = createMaterialGallery(engine, scene, kGalleryOrigin);
    ToyCar car;
    car.build(engine, scene, kCarCenter);
    LightShow show;
    LightShowLayout layout;
    layout.galleryOrigin = kGalleryOrigin;
    layout.car = kCarCenter;
    layout.plaza = kPlazaCenter;
    show.build(engine, scene, layout);

    CameraComponent* camera = setupCamera(engine, scene);
    auto gui = createGui(engine);
    RenderDebugWindow renderDebug(*gui, engine);
    if (env::flag("LM_RENDER_DEBUG").value_or(false)) renderDebug.toggle();

    float showTime = 0.0f;
    if (const auto t = env::number("LM_TIME")) showTime = *t;
    bool paused = false;

    engine.onUpdate = [&](float dt, Engine& e) {
        if (e.keyPressed(SDL_SCANCODE_ESCAPE)) e.requestQuit();
        if (e.actionPressed(kActionToggleNight)) applyDayNight(e, sky, !sky.night);
        if (e.actionPressed(kActionToggleLighting)) {
            const bool enabled = !e.getRenderer()->isLightingEnabled();
            e.getRenderer()->setLightingEnabled(enabled);
            e.getRenderer()->setShadowsEnabled(enabled);
        }
        if (e.actionPressed(kActionPause)) paused = !paused;
        for (int i = 0; i < static_cast<int>(kViews.size()); ++i) {
            if (e.keyPressed(static_cast<SDL_Scancode>(SDL_SCANCODE_1 + i))) moveCamera(e, camera, kViews[i]);
        }

        if (!paused) showTime += dt;
        show.update(showTime, sky.night);
        car.update(showTime);

        if (e.keyPressed(SDL_SCANCODE_F6)) renderDebug.toggle();
        renderDebug.update(dt);
        FlyCamera::update(e, dt, 15.0f, !renderDebug.visible());
        gui->update(e.input(), *e.getPlatform(), static_cast<float>(e.getRenderer()->width()),
                    static_cast<float>(e.getRenderer()->height()));
        gui->renderGui();
        drawHud(e, show, sky, paused);
        drawGalleryLabels(e, galleryLabels);
    };

    engine.run();
    return 0;
}
