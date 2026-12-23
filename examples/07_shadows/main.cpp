/**
 * 07_shadows - trzy rodzaje świateł z cieniami: kierunkowe (słońce), punktowe i reflektor.
 *
 * Scena (room_scene.cpp) to pokój z otwartym przodem: biała ściana z oknem z kratą, czerwona i zielona ściana
 * boczna (prawa ze szczelinami), sufit ze świetlikiem, podłoga w szachownicę, a w środku kolumny z łukiem, kręte
 * schody, parawan z kratą, wazon, torus z kulą, wieża, kula i stożek. Słońce wpada tylko przez otwory, żarówka
 * krąży wokół wieży, a reflektor spod sufitu omiata podłogę.
 * Światła to encje z komponentem LightComponent (scene->createDirectionalLight / createPointLight /
 * createSpotLight). Każde ma marker - małą siatkę w miejscu światła, która sama nie rzuca cienia.
 * Światła poruszają się, więc cienie przeszkód przesuwają się po podłodze.
 * Cienie i światło otoczenia mogą też pochodzić ze śledzenia promieni (karta z ray query): R - cienie RT zamiast
 * map cieni (promień z każdego piksela do światła), G - oświetlenie RT (światło nieba i odbite od podłogi i przeszkód
 * zamiast stałego otoczenia).
 * Odbicia RT (T): posadzka, metal i złoto odbijają pokój zamiast mapy nieba.
 * Sterowanie: WASD + mysz, L - oświetlenie, K - cienie, R - cienie RT, G - oświetlenie RT, T - odbicia RT,
 * P - pauza ruchu świateł,
 * 1/2/3 - poszczególne światła, F6 - panel renderera (czasy GPU, VSync, limit FPS), Esc - wyjście.
 */
#include <SDL3/SDL.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "camera/camera_component.h"
#include "camera/fly_camera.h"
#include "app/engine.h"
#include "core/entity.h"
#include "core/light_component.h"
#include "core/mesh_builder.h"
#include "scene/mesh_component.h"
#include "render/mesh_manager.h"
#include "feature/gui/gui.h"
#include "feature/gui/render_debug_window.h"
#include "render/renderer.h"
#include "room_scene.h"
#include "scene/scene.h"
#include "core/env.h"

using namespace engine3d;

namespace {

// Markery świateł (kolory > 1 świecą jaśniej niż oświetlona powierzchnia) - siatki pokoju tworzy room_scene.cpp.
void loadMarkerMeshes(MeshManager* meshes) {
    meshes->loadMesh("marker_dir", MeshBuilder::makeBox({0.6f, 0.6f, 0.6f}, {2.5f, 2.0f, 1.0f}));
    MeshBuilder point;
    point.uvSphere({0, 0, 0}, 0.15f, 12, 24, {2.5f, 1.4f, 0.5f});
    meshes->loadMesh("marker_point", point.build());
    meshes->loadMesh("marker_spot", MeshBuilder::makeBox({0.3f, 0.3f, 0.3f}, {1.2f, 1.6f, 2.5f}));
}

// Marker światła: siatka w miejscu światła, która nie rzuca cienia (inaczej zasłaniałaby własne światło).
void addMarker(Entity* light, const char* mesh, MaterialHandle material) {
    auto* marker = light->addComponent<MeshComponent>(mesh);
    marker->materialHandle = material;
    marker->castShadows = false;
}

struct SceneLights {
    Entity* sun = nullptr;
    Entity* point = nullptr;
    Entity* spot = nullptr;
    std::array<bool, 3> enabled{true, true, true};   // klawisze 1, 2, 3
    bool paused = false;                             // P - zatrzymanie ruchu świateł (wygodne do oglądania cieni)
};

// Trzy rodzaje świateł z cieniami: kierunkowe (słońce), punktowe (żarówka) i stożkowe (latarka) - każde z kolorowym znacznikiem.
SceneLights createLights(Scene* scene, MaterialHandle material) {
    SceneLights lights;
    // Kierunkowe (słońce): bez pozycji, wszystkie promienie równoległe; kierunek, kolor (ciepły), natężenie.
    // Do pokoju wpada tylko przez okno, szczeliny i świetlik - reszta wnętrza jest w cieniu ścian i sufitu.
    lights.sun = scene->createDirectionalLight("sun", Vec3{0.0f, 1.0f, 0.0f}, Vec3{1.0f, 0.82f, 0.6f}, 3.5f);
    addMarker(lights.sun, "marker_dir", material);

    // Punktowe (żarówka): świeci we wszystkie strony, słabnie z odległością; pozycja, kolor, natężenie, zasięg.
    lights.point = scene->createPointLight("bulb", Vec3{0.0f, 2.0f, 0.0f}, Vec3{1.0f, 0.55f, 0.2f}, 5.0f, 4.5f);
    addMarker(lights.point, "marker_point", material);

    // Reflektor (latarka) pod sufitem nad wejściem: stożek światła; w kącie wewnętrznym (16 st.) pełna jasność,
    // do zewnętrznego (28 st.) płynnie gaśnie. Pozycja, kierunek, kolor, natężenie, zasięg, kąty. Biały i mocny:
    // omiata ściany, a oświetlona czerwona/zielona ściana przy oświetleniu RT (G) barwi światłem podłogę i bryły.
    lights.spot = scene->createSpotLight("searchlight", Vec3{0.0f, 5.6f, -4.5f}, Vec3{0.0f, -1.0f, 0.0f},
                                         Vec3{1.0f, 0.95f, 0.88f}, 12.0f, 7.0f, 16.0f, 28.0f);
    addMarker(lights.spot, "marker_spot", material);
    return lights;
}

// Ruch świateł: słońce obiega pokój (i zmienia wysokość), więc jego plamy wędrują przez okno, szczeliny i świetlik;
// żarówka krąży wokół wieży na środku i podskakuje, a reflektor spod sufitu obraca się od czerwonej ściany przez
// tylną do zielonej i z powrotem (zatrzymując się dłużej przy bocznych - tam odbicie barwi pokój najmocniej).
void animateLights(SceneLights& lights, float time) {
    using shadows07::kPointOrbitCenter;
    using shadows07::kPointOrbitRadius;
    const float sunAngle = time * 0.25f;
    const Vec3 sun{std::cos(sunAngle) * 14.0f, 9.0f + std::sin(time * 0.17f) * 3.0f, std::sin(sunAngle) * 14.0f};
    lights.sun->transform().position = sun;
    lights.sun->setActive(lights.enabled[0]);
    if (lights.enabled[0]) lights.sun->getComponent<LightComponent>()->direction = normalize(sun);   // kierunek DO słońca

    const float bulbAngle = -time * 0.5f;
    lights.point->transform().position = {kPointOrbitCenter.x + std::cos(bulbAngle) * kPointOrbitRadius,
                                          1.9f + std::sin(time * 0.9f) * 0.7f,
                                          kPointOrbitCenter.z + std::sin(bulbAngle) * kPointOrbitRadius};
    lights.point->setActive(lights.enabled[1]);

    // Obrót wokół osi pionowej: -100..100 stopni od kierunku +z (sinus zwalnia na końcach ruchu, czyli przy ścianach).
    const float yaw = std::sin(time * 0.3f) * 100.0f * PI / 180.0f;
    lights.spot->setActive(lights.enabled[2]);
    if (lights.enabled[2]) {
        lights.spot->getComponent<LightComponent>()->direction = normalize(Vec3{-std::sin(yaw), -0.3f, std::cos(yaw)});
    }
}

// L - oświetlenie, K - cienie, R - cienie RT, G - oświetlenie RT, T - odbicia RT, P - pauza ruchu świateł,
// 1/2/3 - poszczególne światła.
// Bez śledzenia promieni w karcie R, G i T nic nie zmieniają (HUD pokazuje "brak RT w karcie").
void handleToggleKeys(Engine& e, SceneLights& lights) {
    if (e.keyPressed(SDL_SCANCODE_L)) e.getRenderer()->setLightingEnabled(!e.getRenderer()->isLightingEnabled());
    if (e.keyPressed(SDL_SCANCODE_K)) e.getRenderer()->setShadowsEnabled(!e.getRenderer()->shadowsEnabled());
    if (e.keyPressed(SDL_SCANCODE_P)) lights.paused = !lights.paused;
    Renderer* r = e.getRenderer();
    if (r->rayTracingSupported()) {
        if (e.keyPressed(SDL_SCANCODE_R)) r->setRayTracedShadows(!r->rayTracedShadows());
        if (e.keyPressed(SDL_SCANCODE_G)) r->setRayTracedLighting(!r->rayTracedLighting());
        if (e.keyPressed(SDL_SCANCODE_T)) r->setRayTracedReflections(!r->rayTracedReflections());
    }
    const int keys[3] = {SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3};
    for (int i = 0; i < 3; ++i) {
        if (e.keyPressed(keys[i])) lights.enabled[i] = !lights.enabled[i];
    }
}

// Napisy: FPS i stan każdego światła (kolor: włączone/wyłączone).
void drawHud(Engine& e, const SceneLights& lights) {
    using Color = std::array<float, 4>;
    const Color green{0.2f, 1.0f, 0.3f, 1.0f}, red{1.0f, 0.3f, 0.3f, 1.0f}, grey{0.6f, 0.6f, 0.6f, 1.0f};
    e.setTextLabel("FPS: " + std::to_string(static_cast<int>(e.getCurrentFPS())),
                   e.getRenderer()->width() - 190.0f, 35.0f, 1.0f, {1.0f, 1.0f, 0.2f, 1.0f});

    float y = 30.0f;
    auto line = [&](const std::string& text, const Color& color) {
        e.setTextLabel(text, 10.0f, y, 0.6f, color);
        y += 23.0f;
    };
    const bool lit = e.getRenderer()->isLightingEnabled();
    const bool shadows = e.getRenderer()->shadowsEnabled();
    line(std::string("Oświetlenie [L]: ") + (lit ? "WŁĄCZONE" : "WYŁĄCZONE"), lit ? green : red);
    line(std::string("Cienie     [K]: ") + (shadows ? "WŁĄCZONE" : "WYŁĄCZONE"), shadows ? green : red);
    const Renderer* r = e.getRenderer();
    if (r->rayTracingSupported()) {
        const bool rtShadows = r->rayTracedShadows();
        const bool rtLighting = r->rayTracedLighting();
        line(std::string("Cienie      [R]: ") + (rtShadows ? "RT (promienie)" : "mapy cieni"), rtShadows ? green : grey);
        line(std::string("Otoczenie [G]: ") + (rtLighting ? "RT (promienie)" : "klasyczne"), rtLighting ? green : grey);
        const bool rtReflections = r->rayTracedReflections();
        line(std::string("Odbicia    [T]: ") + (rtReflections ? "RT (promienie)" : "mapa nieba"), rtReflections ? green : grey);
    } else {
        line("Cienie/oświetlenie/odbicia RT [R/G/T]: brak RT w karcie", grey);
    }
    line("Panel renderera, czasy GPU, VSync [F6]", grey);
    y += 4.0f;

    int active = 0;
    for (bool on : lights.enabled) active += on ? 1 : 0;
    line("ŚWIATŁA: " + std::to_string(active) + " aktywne" + (lights.paused ? "  (pauza [P])" : "  (ruch, [P] - pauza)"),
         {0.8f, 0.8f, 1.0f, 1.0f});

    const char* names[3] = {"Kierunkowe (słońce)", "Punktowe   (żarówka)", "Reflektor  (biały)"};
    const Color colors[3] = {{1.0f, 0.85f, 0.5f, 1.0f}, {1.0f, 0.6f, 0.25f, 1.0f}, {0.85f, 0.9f, 1.0f, 1.0f}};
    for (int i = 0; i < 3; ++i) {
        line("  [" + std::to_string(i + 1) + "] " + names[i] + (lights.enabled[i] ? "  ON" : " OFF"),
             lights.enabled[i] ? colors[i] : grey);
    }
}

// GUI tylko dla panelu debugowania renderera (F6): napisy przez tekst silnika, kursor GUI pojawia się dopiero
// przy otwartym panelu (przełącza go RenderDebugWindow) - inaczej mysz obraca kamerę.
std::shared_ptr<GuiMgr> createGui(Engine& engine) {
    auto gui = std::make_shared<GuiMgr>();
    gui->setTextDrawFn([&engine](const std::string& text, float x, float y, float scale, std::array<float, 4> color,
                                 float z) { engine.setTextLabel(text, x, y, scale, color, z); });
    gui->setTextMeasureFn([&engine](const std::string& text, float scale) { return engine.measureText(text, scale); });
    gui->enableCursor(false);
    engine.getRenderer()->addFeature(gui);
    return gui;
}

} // namespace

// Pokaz świateł i cieni: kierunkowe, punktowe i stożkowe w pokoju z oknami i bryłami o różnych kształtach.
int main() {
    Engine engine;
    if (!engine.initialize("engine3d: directional + point + spot lights", 1280, 800)) return 1;
    Scene* scene = engine.getSceneManager()->activeScene();
    if (!scene) return 1;

    engine.getRenderer()->setClearColor(0.30f, 0.42f, 0.62f, 1.0f);   // niebo widoczne przez okno i świetlik
    engine.getRenderer()->setShadowsEnabled(true);
    engine.getRenderer()->configureDirectionalShadow(30.0f);   // zasięg cieni słońca: 30 jednostek
    engine.getRenderer()->setLightingEnabled(true);
    engine.getRenderer()->setAmbientStrength(0.12f);           // słabe światło otoczenia - klimat ciemności
    engine.getRenderer()->setAmbientColor(0.25f, 0.25f, 0.35f);
    engine.loadFont("assets/fonts/LiberationSerif-Regular.ttf", 48);
    FlyCamera::bindDefaultKeys(engine.inputActions());

    loadMarkerMeshes(engine.getMeshManager());
    shadows07::loadRoomMeshes(engine.getMeshManager());
    Material markerMaterial;   // markery świateł (kolor > 1 w wierzchołkach - świecą bez emisji w materiale)
    markerMaterial.name = "light_markers";
    const MaterialHandle material = engine.getMaterialManager()->add(markerMaterial);
    shadows07::createRoom(scene, shadows07::createRoomMaterials(engine.getMaterialManager()));
    SceneLights lights = createLights(scene, material);

    auto* camera = scene->createEntity("camera")->addComponent<CameraComponent>();
    camera->getOwner()->transform().position = {0, 3.3f, -15};
    camera->fieldOfViewDegrees = 55;
    camera->farPlane = 1200;
    scene->setActiveCamera(camera);
    engine.getCameraController()->setPositionAndTarget(camera->getOwner()->transform().position, {0, 2.5f, 2});
    // SHADOWS_CAM=x,y,z,celX,celY,celZ - kamera do zrzutów (np. z zewnątrz pokoju na cień ścian na ziemi).
    if (const char* v = env::get("SHADOWS_CAM")) {
        Vec3 pos{};
        Vec3 target{};
        if (std::sscanf(v, "%f,%f,%f,%f,%f,%f", &pos.x, &pos.y, &pos.z, &target.x, &target.y, &target.z) == 6) {
            camera->getOwner()->transform().position = pos;
            engine.getCameraController()->setPositionAndTarget(pos, target);
        }
    }

    // F6 - panel debugowania renderera: wybór oświetlenia/cieni (klasyczne albo RT), VSync i limit FPS, czasy GPU
    // każdego przebiegu - tu najłatwiej porównać koszt RT. SHADOWS_RENDER_DEBUG=1 otwiera go od startu.
    auto gui = createGui(engine);
    RenderDebugWindow renderDebug(*gui, engine);
    if (env::flag("SHADOWS_RENDER_DEBUG").value_or(false)) renderDebug.toggle();

    // Do zrzutów i porównań: SHADOWS_LIGHTS=101 - które światła włączone (1/2/3), SHADOWS_TIME=<s> - stała chwila
    // animacji (światła stoją w tym miejscu, jak po pauzie P).
    if (const char* v = env::get("SHADOWS_LIGHTS")) {
        for (int i = 0; i < 3 && v[i]; ++i) lights.enabled[i] = v[i] == '1';
    }
    // SHADOWS_OFF=1 - start z wyłączonymi cieniami (jak klawisz K): oświetlenie i odbicia RT muszą nadal widzieć scenę.
    if (env::flag("SHADOWS_OFF").value_or(false)) engine.getRenderer()->setShadowsEnabled(false);
    float time = 0.0f;
    if (const auto t = env::number("SHADOWS_TIME")) {
        time = *t;
        lights.paused = true;
    }
    engine.onUpdate = [&](float dt, Engine& e) {
        if (e.keyPressed(SDL_SCANCODE_ESCAPE)) e.requestQuit();
        handleToggleKeys(e, lights);
        if (e.keyPressed(SDL_SCANCODE_F6)) renderDebug.toggle();
        renderDebug.update(dt);
        FlyCamera::update(e, dt, e.getCameraController()->moveSpeed, !renderDebug.visible());
        if (!lights.paused) time += dt;
        animateLights(lights, time);
        gui->update(e.input(), *e.getPlatform(), static_cast<float>(e.getRenderer()->width()),
                    static_cast<float>(e.getRenderer()->height()));
        gui->renderGui();
        if (!renderDebug.visible()) drawHud(e, lights);
    };

    engine.run();
    return 0;
}
