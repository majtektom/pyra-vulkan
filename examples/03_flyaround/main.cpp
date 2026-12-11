/**
 * 03_flyaround - swobodny lot kamerą po scenie z modelami w różnych formatach.
 *
 * Pokazuje kolejno: niebo (skybox), proste siatki z kodu (podłoga, kostki), modele 3DS, model MD2
 * z animacją klatkową na CPU, model glTF z materiałami PBR i modele glTF z animacją szkieletową na GPU
 * (CesiumMan w trzech wariantach zapisu: .gltf + .bin, .glb i .gltf z osadzonymi danymi,
 * Robot.glb, w którym część siatek jest sztywno przypięta do kości, goblin.glb z 13 animacjami,
 * hooded-blade.glb z 6 animacjami oraz statyczna sofa SheenWoodLeatherSofa.glb z teksturami PBR)
 * i galerię kul z różnymi materiałami (material_gallery.cpp: szkło czyste i matowe, metale, lakier, emisja,
 * mapy normalnych/chropowatości/metaliczności/emisji/AO, skala i przesuwanie UV, mapowanie trójplanarne, drewno,
 * granit, rdza, aksamit, wosk, opalizacja, rozszczepienie) z napisami nad kulami.
 * Sterowanie: WASD + mysz, spacja / lewy Ctrl - góra / dół, L - światło i cienie, N - dzień / noc (słaby księżyc
 * i lampy przy galerii - jak materiały wyglądają przy słabym świetle), Esc - wyjście.
 * FLY_NIGHT=1 - start w nocy.
 * FLY_CAMERA=x,y,z,celX,celY,celZ - położenie startowe kamery (do zrzutów, np. 0,6,-24,0,2,-44 - galeria).
 *
 * Każdy krok budowy sceny to osobna funkcja wołana z main() - można je czytać po kolei.
 */
#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "camera/camera_component.h"
#include "camera/fly_camera.h"
#include "core/engine.h"
#include "core/entity.h"
#include "core/light_component.h"
#include "core/logger.h"
#include "core/mesh_builder.h"
#include "core/mesh_component.h"
#include "object/gltf/model_gltf.h"
#include "object/model_3ds.h"
#include "object/model_md2.h"
#include "object/skybox_renderer.h"
#include "render/material_system.h"
#include "render/renderer.h"
#include "scene/scene.h"

#include "material_gallery.h"

using namespace engine3d;

namespace {

// Akcja przełączania światła (ruch kamery: akcje FlyCamera - W/S/A/D, spacja, lewy Ctrl).
constexpr const char* kActionToggleLighting = "render.toggle_lighting";
constexpr const char* kActionToggleNight = "render.toggle_night";

// Wspólne dane kroków budowy sceny.
struct SceneContext {
    Engine& engine;
    Renderer* renderer;
    MaterialManager* materials;
    MeshManager* meshes;
    Scene* scene;
};

// Mapuje klawisze fizyczne na abstrakcyjne akcje wejściowe.
void configureBindings(Engine& engine) {
    auto& map = engine.inputActions();
    map.clearAll();
    FlyCamera::bindDefaultKeys(map);
    map.bindKey(kActionToggleLighting, SDL_SCANCODE_L);
    map.bindKey(kActionToggleNight, SDL_SCANCODE_N);
}

// Encja z siatką i materiałem.
Entity* addMeshEntity(Scene* scene, const std::string& name, const std::string& meshName, MaterialHandle material,
                      const Vec3& position, const Vec3& scale, const Vec3& rotation = {0.0f, 0.0f, 0.0f}) {
    Entity* e = scene->createEntity(name);
    e->addComponent<MeshComponent>(meshName)->materialHandle = material;
    e->transform().position = position;
    e->transform().rotation = rotation;
    e->transform().scale = scale;
    return e;
}

// Materiał z jedną teksturą.
MaterialHandle addTexturedMaterial(SceneContext& ctx, const std::string& name, TextureHandle texture) {
    Material m;
    m.name = name;
    m.textureHandle = texture;
    return ctx.materials->add(m);
}

// --- KROK 1: światło, cienie i niebo ----------------------------------------------------------------------

// Rzeczy zmieniane przy przejściu dzień/noc: słońce, niebo i lampy (światło + świecąca żarówka).
struct DayNight {
    LightComponent* sun = nullptr;
    std::shared_ptr<SkyboxRenderer> skybox;
    std::vector<LightComponent*> lamps;
    std::vector<Entity*> bulbs;
    bool night = false;
};

// Słońce, światło otoczenia i niebo; zwraca uchwyty potrzebne do przełączania dnia i nocy.
DayNight setupLightingAndSky(SceneContext& ctx) {
    ctx.renderer->setClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    ctx.engine.setLightingEnabled(true);
    ctx.engine.setShadowsEnabled(true);
    ctx.engine.setAmbientStrength(0.35f);
    ctx.engine.setAmbientColor(0.45f, 0.48f, 0.55f);

    // Słońce: kierunek świecenia, kolor (ciepła biel), intensywność.
    DayNight dayNight;
    dayNight.sun = ctx.scene->createDirectionalLight("sun_light", Vec3{2.3f, 2.8f, 2.5f}, Vec3{0.9f, 0.9f, 0.7f}, 3.2f)
                       ->getComponent<LightComponent>();
    // Zasięg cieni słońca (obszar pokryty kaskadami).
    ctx.engine.configureDirectionalShadow(1200.0f);

    // Skybox z 3 tekstur DDS: box_12 - boki 1 i 2, box_34 - boki 3 i 4, box_5 - góra.
    const std::string dir = "assets/skybox/noc";
    auto skybox = std::make_shared<SkyboxRenderer>();
    SkyboxConfig cfg;
    cfg.enabled = true;
    cfg.directory = dir;
    cfg.size = 3500;
    cfg.verticalOffset = 100;
    skybox->configure(cfg, "bin/assets/shaders/skybox");
    skybox->setTextureHandles(ctx.renderer->loadTexture("skybox_fb", dir + "/box_12.dds"),
                              ctx.renderer->loadTexture("skybox_lr", dir + "/box_34.dds"),
                              ctx.renderer->loadTexture("skybox_top", dir + "/box_5.dds"));
    skybox->setEnabled(true);
    skybox->setExposure(0.5f);
    ctx.renderer->addFeature(skybox);   // dodanie skyboxa do potoku renderowania
    dayNight.skybox = skybox;
    return dayNight;
}

// --- KROK 2: podłoga i kostki zbudowane w kodzie --------------------------------------------------------

void createFloorMesh(MeshManager* meshes) {
    // Kwadrat 12400 x 12400 z teksturą powtórzoną 1280 razy (UV > 1 = powtarzanie).
    // Normalna w górę (0, 1, 0) - podłoga leży w płaszczyźnie XZ. (Dawniej (0, 0, 1): podłogę oświetlało tylko
    // światło stojące po stronie +Z, więc nocą każda lampa świeciła "w jedną stronę" z prostą krawędzią przez słup.)
    const float half = 6200.0f;
    const float repeat = 1280.0f;
    MeshData floor;
    floor.vertices = {
        {{{-half, 0.0f, -half}}, {{0, 1, 0}}, {{1, 1, 1}}, {{0, 0}}},
        {{{ half, 0.0f, -half}}, {{0, 1, 0}}, {{1, 1, 1}}, {{repeat, 0}}},
        {{{ half, 0.0f,  half}}, {{0, 1, 0}}, {{1, 1, 1}}, {{repeat, repeat}}},
        {{{-half, 0.0f,  half}}, {{0, 1, 0}}, {{1, 1, 1}}, {{0, repeat}}},
    };
    floor.indices = {0, 3, 2, 2, 1, 0};
    meshes->loadMesh("floor", floor);
}

// Sześcian z 6 ścian: każda ma własne 4 wierzchołki (z normalną ściany - ostre krawędzie oświetlenia) i 2 trójkąty.
void createCubeMesh(MeshManager* meshes) {
    MeshData cube;
    const float s = 0.75f;   // pół boku
    // Ściana: 4 wierzchołki (a, b, c, d - w kolejności obwodu) z jedną normalną i 2 trójkąty.
    auto face = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 n) {
        const auto base = static_cast<uint32_t>(cube.vertices.size());
        const Vec3 corners[4] = {a, b, c, d};
        const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        for (int i = 0; i < 4; ++i) {
            cube.vertices.push_back({{corners[i].x, corners[i].y, corners[i].z}, {n.x, n.y, n.z}, {1, 1, 1},
                                     {uv[i][0], uv[i][1]}});
        }
        cube.indices.insert(cube.indices.end(), {base, base + 1, base + 2, base + 2, base + 3, base});
    };
    face({-s, -s,  s}, { s, -s,  s}, { s,  s,  s}, {-s,  s,  s}, { 0,  0,  1});
    face({ s, -s, -s}, {-s, -s, -s}, {-s,  s, -s}, { s,  s, -s}, { 0,  0, -1});
    face({-s, -s, -s}, {-s, -s,  s}, {-s,  s,  s}, {-s,  s, -s}, {-1,  0,  0});
    face({ s, -s,  s}, { s, -s, -s}, { s,  s, -s}, { s,  s,  s}, { 1,  0,  0});
    face({-s,  s,  s}, { s,  s,  s}, { s,  s, -s}, {-s,  s, -s}, { 0,  1,  0});
    face({-s, -s, -s}, { s, -s, -s}, { s, -s,  s}, {-s, -s,  s}, { 0, -1,  0});
    meshes->loadMesh("cube", cube);
}

// Zwraca uchwyt tekstury metalu - przyda się jako zapasowa tekstura modelu glTF.
TextureHandle createFloorAndCubes(SceneContext& ctx) {
    createFloorMesh(ctx.meshes);
    createCubeMesh(ctx.meshes);

    const TextureHandle metalTexture = ctx.renderer->loadTexture("metal", "assets/textures/metal.bmp");
    const MaterialHandle wood = addTexturedMaterial(ctx, "drewno", ctx.renderer->loadTexture("drewno", "assets/textures/drewno.dds"));
    const MaterialHandle sheet = addTexturedMaterial(ctx, "cegla", ctx.renderer->loadTexture("cegla", "assets/textures/blacha.dds"));
    const MaterialHandle metal = addTexturedMaterial(ctx, "metal", metalTexture);
    const MaterialHandle grass = addTexturedMaterial(ctx, "trawa", ctx.renderer->loadTexture("trawa", "assets/textures/trawa.dds"));
    const MaterialHandle sand = addTexturedMaterial(ctx, "podloga", ctx.renderer->loadTexture("podloga", "assets/textures/piasek.bmp"));

    const Vec3 scale{2.0f, 2.0f, 2.0f};
    addMeshEntity(ctx.scene, "floor", "floor", sand, {0, 0, 0}, scale);
    addMeshEntity(ctx.scene, "cube_drewno", "cube", wood, {0, 1, 0}, scale);
    addMeshEntity(ctx.scene, "cube_cegla", "cube", sheet, {-5, 1, -5}, scale);
    addMeshEntity(ctx.scene, "cube_metal", "cube", metal, {5, 1, 5}, scale);
    addMeshEntity(ctx.scene, "cube_trawa", "cube", grass, {-5, 1, 5}, scale);
    addMeshEntity(ctx.scene, "cube_drewno2", "cube", wood, {5, 1, -5}, scale);
    return metalTexture;
}

// --- KROK 3: modele 3DS ----------------------------------------------------------------------------------

// Ścieżka tekstury zapasowej: podana wprost albo sama nazwa pliku z katalogu assets/textures/.
std::string resolveFallbackTexture(const std::string& fallback) {
    if (fallback.empty() || std::filesystem::exists(fallback)) return fallback;
    if (fallback.find('/') == std::string::npos && std::filesystem::exists("assets/textures/" + fallback)) {
        return "assets/textures/" + fallback;
    }
    return {};
}

// Model 3DS: każdy obiekt w pliku to osobna encja; materiały z pliku (tekstura z pliku albo zapasowa).
void add3dsModel(SceneContext& ctx, const std::string& path, const std::string& prefix, const Vec3& position,
                 bool disableAlpha = false, const std::string& fallbackTexture = "") {
    Model3ds model;
    if (!model.load(path)) {
        LOG_ERROR("{}: nie udało się wczytać {}", prefix, path);
        return;
    }
    LOG_INFO("Wczytano {}: {} siatek, {} materiałów", prefix, model.objectList.size(), model.materialList.size());

    std::vector<MaterialHandle> materials(model.materialList.size());
    for (size_t i = 0; i < model.materialList.size(); ++i) {
        const auto& src = *model.materialList[i];
        std::string name = prefix + "_mat" + std::to_string(i) + (src.name.empty() ? "" : "_" + src.name);

        std::string texturePath = std::filesystem::exists(src.texturePath) ? src.texturePath : std::string{};
        if (texturePath.empty()) {
            texturePath = resolveFallbackTexture(fallbackTexture);
            if (!texturePath.empty()) name += "_fb";
        }

        Material material = Convert3dsMaterialToEngineMaterial(src);
        material.name = name;
        material.textureHandle = texturePath.empty()
            ? TextureHandle{}
            : ctx.renderer->loadTexture(name, texturePath, false, disableAlpha);
        materials[i] = ctx.materials->add(material);
    }

    for (size_t i = 0; i < model.objectList.size(); ++i) {
        const auto& object = *model.objectList[i];
        const std::string meshName = prefix + "_" + (object.strName.empty() ? std::to_string(i) : object.strName);
        ctx.meshes->loadMesh(meshName, object.mesh);

        MaterialHandle material{};
        if (!materials.empty()) {
            const int index = object.materialIndex;
            material = materials[(index >= 0 && index < static_cast<int>(materials.size())) ? index : 0];
        }
        addMeshEntity(ctx.scene, meshName, meshName, material, position, {0.3f, 0.3f, 0.3f});
    }
}

// Kilka modeli 3DS (broń, drzewa, trawa) w różnych miejscach sceny.
void add3dsModels(SceneContext& ctx) {
    add3dsModel(ctx, "assets/models/3ds/bronie/M4.3DS", "m4", {-20.0f, 10.0f, 0.0f}, true, "assets/models/3ds/bronie/m4.dds");
    add3dsModel(ctx, "assets/models/3ds/drzewko5.3DS", "DRZEWKO", {20.0f, 0.0f, 10.0f});
    add3dsModel(ctx, "assets/models/3ds/trawa/grass.3ds", "grass", {15.0f, 0.0f, 0.0f});
    add3dsModel(ctx, "assets/models/3ds/D1.3DS", "D1", {-5.0f, 0.0f, 10.0f});
    add3dsModel(ctx, "assets/models/3ds/drzewko.3DS", "Drzewko", {-10.0f, 0.0f, 10.0f});
}

// --- KROK 4: model MD2 (animacja klatkowa) ---------------------------------------------------------------

// MD2 (format z Quake 2) nie ma kości - animacja to płynne przejście (interpolacja liniowa) pozycji
// wierzchołków między kolejnymi klatkami kluczowymi, liczone na CPU co klatkę (updateGoblin).
struct Md2Character {
    Md2ModelData model;
    Md2AnimationState animation;
};

// Goblin z MD2 (animacja wierzchołkowa): wczytanie, siatka zmieniana co klatkę przez animateMd2 i updateMesh.
void addGoblins(SceneContext& ctx, Md2Character& goblin) {
    goblin.model = loadMd2Model("assets/models/md2/goblin/goblin.md2");
    if (goblin.model.frames.empty()) {
        LOG_ERROR("nie udało się wczytać modelu goblina (MD2)");
        return;
    }
    ctx.meshes->loadMesh("goblin_md2", goblin.model.triangles);
    LOG_INFO("Wczytano MD2: {} wierzchołków, {} trójkątów, {} klatek", goblin.model.frames[0].vertices.size(),
             goblin.model.tris.size(), goblin.model.frames.size());

    goblin.animation.startFrame = 0;
    goblin.animation.endFrame = static_cast<int>(goblin.model.frames.size()) - 1;
    goblin.animation.interpol = 0.0f;
    goblin.animation.speed = 10.0f;

    // Tekstura koloru i mapa normalnych (Dot3) - dwa gobliny: z wypukłościami i bez, dla porównania.
    const TextureHandle color = ctx.renderer->loadTexture("goblin_tex", "assets/models/md2/goblin/goblin.bmp");
    const TextureHandle normals = ctx.renderer->loadTexture("goblin_dot3", "assets/models/md2/goblin/goblinDOT3.bmp");

    Material bump;
    bump.name = "goblin_bump";
    bump.textureHandle = color;
    bump.normalMapHandle = normals;
    bump.bumpIntensity = 1.0f;
    bump.cullMode = CullMode::Disabled;

    Material flat = bump;
    flat.name = "goblin_flat";
    flat.normalMapHandle = {};
    flat.bumpIntensity = 0.0f;

    // Model MD2 jest "położony" (oś Z w górę) - obrót o -90 stopni wokół X stawia go pionowo.
    const Vec3 scale{0.4f, 0.4f, 0.4f};
    const Vec3 upright{-90.0f, 0.0f, 0.0f};
    addMeshEntity(ctx.scene, "goblin_bump", "goblin_md2", ctx.materials->add(bump), {-70.0f, 7.0f, -20.0f}, scale, upright);
    addMeshEntity(ctx.scene, "goblin_flat", "goblin_md2", ctx.materials->add(flat), {-50.0f, 7.0f, -20.0f}, scale, upright);
}

// Nowa klatka animacji MD2 liczona na CPU i wysłana do bufora siatki.
void updateGoblin(MeshManager* meshes, Md2Character& goblin, float dt) {
    if (goblin.model.frames.empty()) return;
    MeshData frame;
    animateMd2(goblin.model, goblin.animation, dt, frame);
    meshes->updateMesh("goblin_md2", frame);
}

// --- KROK 5: model glTF z materiałami PBR ----------------------------------------------------------------

// Statyczny model glTF: każdy primityw to osobna encja z materiałem PBR.
void addStaticGltf(SceneContext& ctx, const std::string& path, const std::string& prefix,
                   const Vec3& position, const Vec3& scale, TextureHandle fallbackTexture = {}) {
    GltfModel model = loadGltfModel(path);
    LOG_INFO("Wczytano {}: {} siatek", path, model.primitives.size());

    for (size_t i = 0; i < model.primitives.size(); ++i) {
        const auto& prim = model.primitives[i];
        const std::string name = prefix + "_" + std::to_string(i);
        ctx.meshes->loadMesh(name, prim.mesh);

        // PBR: kolor, normalne, ORM (occlusion/roughness/metallic) i emissive.
        auto load = [&](const GltfTextureRef& source, const char* suffix) {
            return source.empty() ? TextureHandle{} : source.load(*ctx.renderer, name + suffix);
        };
        Material mat;
        mat.name = name;
        mat.color = prim.baseColor;
        mat.metallicFactor = prim.ormTexture.empty() ? 0.0f : prim.metallicFactor;
        mat.roughnessFactor = prim.roughnessFactor;
        mat.textureHandle = prim.baseColorTexture.empty() ? fallbackTexture : load(prim.baseColorTexture, "_tex");
        mat.normalMapHandle = load(prim.normalTexture, "_n");
        if (mat.normalMapHandle.isValid()) mat.bumpIntensity = 1.0f;
        mat.metallicRoughnessTextureHandle = load(prim.ormTexture, "_orm");
        mat.occlusionTextureHandle = load(prim.occlusionTexture, "_occ");
        mat.emissiveTextureHandle = load(prim.emissiveTexture, "_em");
        mat.cullMode = CullMode::Disabled;
        if (prim.alphaMode == "BLEND") {
            mat.blendMode = BlendMode::Alpha;
            mat.depthWrite = false;
        }
        // Lakier, szkło i emisja z rozszerzeń glTF (ToyCar: lakierowana karoseria, szyby z KHR_materials_transmission).
        applyGltfMaterialExtensions(prim, mat);
        // Szkło nie dostaje zapasowej tekstury (szyby bez tekstury barwi sam kolor materiału).
        if (prim.transmission > 0.0f && prim.baseColorTexture.empty()) mat.textureHandle = {};
        addMeshEntity(ctx.scene, name, name, ctx.materials->add(mat), position, scale);
    }
}

// Samochodzik z glTF (model statyczny z teksturami osadzonymi w pliku .glb).
void addToyCar(SceneContext& ctx, TextureHandle fallbackTexture) {
    // ToyCar.glb ma węzły w milimetrach (scale 0.0001), więc skalujemy go w scenie do ~15 jednostek.
    addStaticGltf(ctx, "assets/models/gLTF/toycar/bin/ToyCar.glb", "toycar",
                  {-190.0f, 3.25f, 20.0f}, {600.0f, 600.0f, 600.0f}, fallbackTexture);
}

// Sofa z glTF: materiał PBR z transformacją UV i teksturami WebP.
void addSofa(SceneContext& ctx) {
    // SheenWoodLeatherSofa.glb: statyczny model PBR z KHR_texture_transform i teksturami WebP.
    addStaticGltf(ctx, "assets/models/gLTF/SheenWoodLeatherSofa.glb", "sofa",
                  {-20.0f, 2.3f, -20.0f}, {5.0f, 5.0f, 5.0f});
}

// --- KROK 6: glTF z animacją szkieletową -----------------------------------------------------------------

// Zamiast przesuwać wierzchołki na CPU (jak w MD2), do shadera trafiają macierze kości. Wierzchołki mają
// indeksy kości (joints) i wagi (weights) i są przekształcane na GPU w vertex shaderze.
// GltfSkinnedModel ładuje siatki, materiały i bufory wag/indeksów kości (dane wspólne), a GltfSkinnedInstance
// trzyma macierze kości jednej instancji i tworzy jej encje.
//
// Ten sam model można wczytać z trzech wariantów zapisu glTF:
//  - .gltf + osobne .bin i tekstury (ścieżki względne),
//  - .glb - wszystko w jednym pliku binarnym,
//  - .gltf z osadzonymi buforami i teksturami (data URI) - jeden plik, ale tekstowy.
bool addAnimatedGltf(SceneContext& ctx, GltfSkinnedModel& model, GltfSkinnedInstance& instance,
                     const std::string& name, const std::string& path, const Vec3& position, const Vec3& scale) {
    if (!model.load(ctx.renderer, ctx.meshes, ctx.materials, ctx.engine.getAssetRegistry(), path) ||
        !instance.initialize(ctx.renderer, model)) {
        LOG_ERROR("{}: nie udało się wczytać {}", name, path);
        return false;
    }
    const auto& data = model.getModel();
    LOG_INFO("Wczytano {} ({}): {} siatek, {} animacji, {} szkieletów", name, path, data.primitives.size(),
             data.animations.size(), data.skins.size());

    Entity* root = instance.instantiate(ctx.scene, name);
    root->transform().position = position;
    root->transform().scale = scale;
    return true;
}

// Odtwarza po kolei wszystkie klipy animacji danego modelu. GltfSkinnedInstance pozwala
// ustawić czas i wybrać klip, więc przykład sam pilnuje długości i przełącza animacje.
struct ClipPlaylist {
    GltfSkinnedInstance* instance = nullptr;
    const GltfModel* model = nullptr;
    int clip = 0;
    float time = 0.0f;
    float speed = 1.0f;

    // Następny klip animacji o niezerowej długości (pomija klipy jednoklatkowe, np. T-pose).
    void nextClip(int count) {
        for (int i = 0; i < count; ++i) {
            clip = (clip + 1) % count;
            if (getAnimationDuration(*model, clip) > 0.0001f) {
                time = 0.0f;
                return;
            }
        }
        time = 0.0f;
    }

    // Odtwarzanie bieżącego klipu: czas rośnie, po końcu klipu - następny klip; poza kości do instancji.
    void update(float dt) {
        if (!instance || !model || model->animations.empty()) return;
        const int count = static_cast<int>(model->animations.size());
        if (clip < 0 || clip >= count) { clip = 0; time = 0.0f; }

        float duration = getAnimationDuration(*model, clip);
        if (duration <= 0.0001f) {
            // T-pose i inne jednoklatkowe akcje mają zerową długość - pomijamy je.
            nextClip(count);
            duration = getAnimationDuration(*model, clip);
            if (duration <= 0.0001f) return;
        }

        time += dt * speed;
        while (time >= duration) {
            time -= duration;
            const int previous = clip;
            nextClip(count);
            duration = getAnimationDuration(*model, clip);
            if (duration <= 0.0001f) return;
            if (clip == previous) {   // tylko jeden sensowny klip - zapętlamy go
                time = 0.0f;
                break;
            }
        }

        instance->setAnimationTime(time);
        instance->update(0.0f, clip, 1.0f);
    }
};

// --- KROK 7: kamera i sterowanie -------------------------------------------------------------------------

void setupCamera(SceneContext& ctx) {
    auto* camera = ctx.scene->createEntity("main_camera")->addComponent<CameraComponent>();
    camera->getOwner()->transform().position = {-60.0f, 15.0f, -62.0f};
    camera->target = {0.5f, 0.0f, 0.5f};
    // FLY_CAMERA=x,y,z,celX,celY,celZ - inne miejsce startu (zrzuty ekranu konkretnego fragmentu sceny).
    if (const char* env = std::getenv("FLY_CAMERA")) {
        Vec3 p{}, t{};
        if (std::sscanf(env, "%f,%f,%f,%f,%f,%f", &p.x, &p.y, &p.z, &t.x, &t.y, &t.z) == 6) {
            camera->getOwner()->transform().position = p;
            camera->target = t;
        }
    }
    camera->fieldOfViewDegrees = 50.0f;
    camera->nearPlane = 1.5f;
    camera->farPlane = 16000.0f;
    ctx.scene->setActiveCamera(camera);
    ctx.engine.getCameraController()->setPositionAndTarget(camera->getOwner()->transform().position, camera->target);
}

// Lampy na słupach przy galerii materiałów i przy samochodziku: światło punktowe (z cieniem) i żarówka - kula
// świecąca własnym światłem (emisja > 1 daje poświatę). W dzień zgaszone (jasność 0, żarówka ukryta).
void addLamps(SceneContext& ctx, DayNight& dayNight) {
    MeshBuilder bulbMesh;
    bulbMesh.uvSphere({}, 0.35f, 12, 24, {1, 1, 1});
    ctx.meshes->loadMesh("lamp_bulb", bulbMesh.build());
    MeshBuilder poleMesh;
    poleMesh.cylinder({}, 0.12f, 1.0f, 10, {0.15f, 0.15f, 0.17f});
    ctx.meshes->loadMesh("lamp_pole", poleMesh.build());

    Material bulb;
    bulb.name = "lamp_bulb";
    bulb.color = {1.0f, 0.9f, 0.7f, 1.0f};
    bulb.emissionColor = {1.0f, 0.8f, 0.5f, 1.0f};
    bulb.emissionStrength = 6.0f;
    const MaterialHandle bulbMat = ctx.materials->add(bulb);
    Material pole;
    pole.name = "lamp_pole";
    pole.metallicFactor = 1.0f;
    pole.roughnessFactor = 0.5f;
    const MaterialHandle poleMat = ctx.materials->add(pole);

    // Cztery lampy między rzędami galerii (galeria: środek x = 0, rzędy co 7,5 m od z = -34 w stronę -Z) i jedna przy aucie.
    const Vec3 positions[] = {{-9.0f, 5.5f, -37.75f}, {9.0f, 5.5f, -45.25f}, {-9.0f, 5.5f, -52.75f}, {9.0f, 5.5f, -60.25f},
                              {-178.0f, 10.0f, 8.0f}};
    int i = 0;
    for (const Vec3& p : positions) {
        const std::string id = std::to_string(i++);
        Entity* light = ctx.scene->createPointLight("lamp_light_" + id, p, {1.0f, 0.78f, 0.5f}, 0.0f, 7.0f);
        dayNight.lamps.push_back(light->getComponent<LightComponent>());
        Entity* b = addMeshEntity(ctx.scene, "lamp_bulb_" + id, "lamp_bulb", bulbMat, p, {1, 1, 1});
        b->getComponent<MeshComponent>()->castShadows = false;   // żarówka w środku światła zasłoniłaby je w mapie cieni
        b->setActive(false);
        dayNight.bulbs.push_back(b);
        addMeshEntity(ctx.scene, "lamp_pole_" + id, "lamp_pole", poleMat, {p.x, 0.0f, p.z}, {1.0f, p.y - 0.35f, 1.0f});
    }
}

// Dzień albo noc: noc to słaby, chłodny księżyc (ten sam kierunek co słońce), ciemne otoczenie i niebo oraz
// zapalone lampy. Przy słabym świetle widać, które materiały świecą same (emisja), a które tylko odbijają.
void applyDayNight(Engine& e, DayNight& dn, bool night) {
    dn.night = night;
    if (dn.sun) {
        dn.sun->intensity = night ? 0.12f : 3.2f;
        dn.sun->color = night ? Vec3{0.55f, 0.65f, 1.0f} : Vec3{0.9f, 0.9f, 0.7f};
    }
    e.setAmbientStrength(night ? 0.05f : 0.35f);
    e.setAmbientColor(night ? 0.25f : 0.45f, night ? 0.3f : 0.48f, night ? 0.5f : 0.55f);
    if (dn.skybox) dn.skybox->setExposure(night ? 0.12f : 0.5f);
    for (LightComponent* lamp : dn.lamps) lamp->intensity = night ? 6.0f : 0.0f;
    for (Entity* bulb : dn.bulbs) bulb->setActive(night);
}

// Klawisz N przełącza dzień i noc; napis HUD pod stanem oświetlenia.
void toggleNight(Engine& e, DayNight& dn) {
    if (e.actionPressed(kActionToggleNight)) applyDayNight(e, dn, !dn.night);
    const std::array<float, 4> color{0.75f, 0.8f, 1.0f, 1.0f};
    e.setTextLabel(std::string("Pora [N]: ") + (dn.night ? "NOC (księżyc + lampy)" : "DZIEŃ"), "ui", 10.0f, 120.0f, 0.7f, color);
}

// Klawisz przełącza oświetlenie i cienie (widok samych kolorów materiałów).
void toggleLighting(Engine& e) {
    if (!e.actionPressed(kActionToggleLighting)) return;
    const bool enabled = !e.isLightingEnabled();
    e.setLightingEnabled(enabled);
    e.setShadowsEnabled(enabled);
}

// Napisy HUD: FPS, stan oświetlenia, pozycja i kierunek kamery.
void drawHud(Engine& e) {
    const std::array<float, 4> yellow{1.0f, 1.0f, 0.2f, 1.0f};
    const std::array<float, 4> green{0.2f, 1.0f, 0.3f, 1.0f};
    const std::array<float, 4> red{1.0f, 0.3f, 0.3f, 1.0f};
    const std::array<float, 4> lightBlue{0.7f, 0.7f, 1.0f, 1.0f};

    e.setTextLabel("FPS: " + std::to_string(static_cast<int>(e.getCurrentFPS())), "ui",
                   e.getRenderer()->width() - 190.0f, 35.0f, 1.0f, yellow);
    const bool lit = e.isLightingEnabled();
    e.setTextLabel(std::string("Oświetlenie [L]: ") + (lit ? "WŁĄCZONE" : "WYŁĄCZONE"), "ui", 10.0f, 90.0f, 0.7f,
                   lit ? green : red);

    Scene* scene = e.getSceneManager()->activeScene();
    CameraComponent* camera = scene ? scene->activeCamera() : nullptr;
    if (!camera) return;
    const Vec3 p = camera->getOwner()->transform().position;
    const Vec3 dir = normalize(camera->target - p);
    std::ostringstream pos, look;
    pos << "pos: " << std::fixed << std::setprecision(0) << p.x << " " << p.y << " " << p.z;
    look << "dir: " << std::fixed << std::setprecision(2) << dir.x << " " << dir.y << " " << dir.z;
    e.setTextLabel(pos.str(), "ui", 10.0f, 30.0f, 0.7f, lightBlue);
    e.setTextLabel(look.str(), "ui", 10.0f, 60.0f, 0.7f, lightBlue);
}

} // namespace

// Scena do swobodnego latania: modele 3DS, MD2 i glTF (także animowane), teren, niebo. Budowa sceny w funkcjach-krokach.
int main() {
    Engine engine;
    if (!engine.initialize("engine3d: flyaround", 1024, 768)) return 1;
    Scene* scene = engine.getSceneManager()->activeScene();
    if (!scene) return 1;

    configureBindings(engine);
    engine.loadFont("ui", "assets/fonts/LiberationSerif-Regular.ttf", 48);

    SceneContext ctx{engine, engine.getRenderer(), engine.getMaterialManager(), engine.getMeshManager(), scene};
    DayNight dayNight = setupLightingAndSky(ctx);
    addLamps(ctx, dayNight);
    if (const char* night = std::getenv("FLY_NIGHT"); night && night[0] == '1') applyDayNight(engine, dayNight, true);
    const TextureHandle metal = createFloorAndCubes(ctx);
    // Galeria materiałów za kostkami (pięć rzędów kul w stronę -Z, ściana na końcu).
    const std::vector<GalleryLabel> galleryLabels = createMaterialGallery(engine, scene, {0.0f, 0.0f, -34.0f});
    add3dsModels(ctx);

    Md2Character goblin;
    addGoblins(ctx, goblin);
    addToyCar(ctx, metal);
    addSofa(ctx);

    // Modele i instancje animowanych glTF-ów są zadeklarowane po silniku, więc zostaną zniszczone przed nim
    // (po engine.run(), który kończy się czekaniem na GPU).
    // CesiumMan w trzech wariantach zapisu: tekstowy .gltf + .bin + JPG, binarny .glb i .gltf z danymi w środku.
    const std::string cesiumDir = "assets/models/gLTF/CesiumMan";
    GltfSkinnedModel cesiumGltfModel;
    GltfSkinnedInstance cesiumGltf;
    addAnimatedGltf(ctx, cesiumGltfModel, cesiumGltf, "cesium_gltf",
        cesiumDir + "/glTF/CesiumMan.gltf", {-45.0f, 0.0f, -5.0f}, {8.0f, 8.0f, 8.0f});

    GltfSkinnedModel cesiumGlbModel;
    GltfSkinnedInstance cesiumGlb;
    addAnimatedGltf(ctx, cesiumGlbModel, cesiumGlb, "cesium_glb",
        cesiumDir + "/glTF-Binary/CesiumMan.glb", {-57.0f, 0.0f, 0.0f}, {8.0f, 8.0f, 8.0f});

    GltfSkinnedModel cesiumEmbeddedModel;
    GltfSkinnedInstance cesiumEmbedded;
    addAnimatedGltf(ctx, cesiumEmbeddedModel, cesiumEmbedded, "cesium_embedded",
        cesiumDir + "/glTF-Embedded/CesiumMan.gltf", {-69.0f, 0.0f, 5.0f}, {8.0f, 8.0f, 8.0f});

    // Robot.glb (Quaternius, CC0): ręce mają JOINTS_0/WEIGHTS_0, a reszta części jest sztywno
    // przypięta do węzłów-kości - loader przypisuje je do najbliższej kości, więc animuje się całe ciało.
    GltfSkinnedModel quaterniusRobotModel;
    GltfSkinnedInstance quaterniusRobot;
    addAnimatedGltf(ctx, quaterniusRobotModel, quaterniusRobot, "quaternius_robot",
        "assets/models/gLTF/animated-robot/Robot.glb", {-30.0f, 0.0f, 40.0f}, {3.0f, 3.0f, 3.0f});

    // Goblin.glb: klasyczny skinning (22 kości, 13 animacji), tekstury WebP (baseColor + ORM).
    // Model ma środek w połowie wysokości, więc Y podnosi go tak, aby stopy były na podłodze.
    GltfSkinnedModel goblinGlbModel;
    GltfSkinnedInstance goblinGlb;
    addAnimatedGltf(ctx, goblinGlbModel, goblinGlb, "goblin_glb",
        "assets/models/gLTF/goblin/goblin.glb", {-20.0f, 3.8f, 10.0f}, {8.0f, 8.0f, 8.0f});

    // Hooded Blade (AutoSprite, CC0): 22 kości, 6 animacji (idle, jog, kick, punch, sprint, walk).
    GltfSkinnedModel hoodedBladeModel;
    GltfSkinnedInstance hoodedBlade;
    addAnimatedGltf(ctx, hoodedBladeModel, hoodedBlade, "hooded_blade",
        "assets/models/gLTF/hooded-blade/hooded-blade.glb", {-32.0f, 0.0f, 10.0f}, {8.0f, 8.0f, 8.0f});

    // Każdy model odtwarza wszystkie swoje klipy po kolei.
    ClipPlaylist cesiumGltfPlaylist{&cesiumGltf, &cesiumGltfModel.getModel(), 0, 0.0f, 0.8f};
    ClipPlaylist cesiumGlbPlaylist{&cesiumGlb, &cesiumGlbModel.getModel(), 0, 0.0f, 1.0f};
    ClipPlaylist cesiumEmbeddedPlaylist{&cesiumEmbedded, &cesiumEmbeddedModel.getModel(), 0, 0.0f, 1.2f};
    ClipPlaylist quaterniusRobotPlaylist{&quaterniusRobot, &quaterniusRobotModel.getModel(), 0, 0.0f, 1.0f};
    ClipPlaylist goblinGlbPlaylist{&goblinGlb, &goblinGlbModel.getModel(), 0, 0.0f, 1.0f};
    ClipPlaylist hoodedBladePlaylist{&hoodedBlade, &hoodedBladeModel.getModel(), 0, 0.0f, 1.0f};

    setupCamera(ctx);

    // Logika co klatkę.
    engine.onUpdate = [&](float dt, Engine& e) {
        if (e.keyPressed(SDL_SCANCODE_ESCAPE)) e.requestQuit();

        // Animacja szkieletowa: każdy model odtwarza wszystkie swoje klipy po kolei.
        cesiumGltfPlaylist.update(dt);
        cesiumGlbPlaylist.update(dt);
        cesiumEmbeddedPlaylist.update(dt);
        quaterniusRobotPlaylist.update(dt);
        goblinGlbPlaylist.update(dt);
        hoodedBladePlaylist.update(dt);
        updateGoblin(e.getMeshManager(), goblin, dt);
        toggleLighting(e);
        toggleNight(e, dayNight);
        FlyCamera::update(e, dt, 15.0f);
        drawHud(e);
        drawGalleryLabels(e, galleryLabels);
    };

    engine.run();
    return 0;
}
