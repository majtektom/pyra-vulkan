// Modele: rakieta (bryły obrotowe), nogi, spadochron, wyrzutnia, odłamki - i ustawianie ich w miejscach brył fizyki.
#include <algorithm>
#include <cmath>

#include "app/space_app.h"
#include "core/entity.h"
#include "core/mesh_builder.h"
#include "scene/mesh_component.h"
#include "render/mesh_manager.h"
#include "render/material_manager.h"
#include "render/renderer.h"
#include "scene/scene.h"

namespace space {

using namespace engine3d;

namespace {
const Vec3 kWhite{0.86f, 0.87f, 0.88f}, kGrey{0.42f, 0.43f, 0.45f}, kDark{0.10f, 0.10f, 0.115f}, kOrange{0.85f, 0.33f, 0.07f},
    kMetal{0.55f, 0.53f, 0.50f}, kGlass{0.04f, 0.06f, 0.09f}, kGold{0.75f, 0.55f, 0.18f};

// Kwadratowy słupek między dwoma punktami (kratownice, nogi).
void strut(MeshBuilder& b, const Vec3& a, const Vec3& c, float w, const Vec3& color) {
    const Vec3 d = engine3d::normalize(c - a);
    const Vec3 side = engine3d::normalize(engine3d::cross(d, std::abs(d.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0})) * w;
    const Vec3 up = engine3d::cross(d, side);
    const Vec3 mid = (a + c) * 0.5f;
    const Vec3 p[8] = {a - side - up, a + side - up, a + side + up, a - side + up, c - side - up, c + side - up, c + side + up, c - side + up};
    b.polygon({p[0], p[1], p[5], p[4]}, mid, color);
    b.polygon({p[1], p[2], p[6], p[5]}, mid, color);
    b.polygon({p[2], p[3], p[7], p[6]}, mid, color);
    b.polygon({p[3], p[0], p[4], p[7]}, mid, color);
    b.polygon({p[0], p[1], p[2], p[3]}, mid, color);
    b.polygon({p[4], p[5], p[6], p[7]}, mid, color);
}

// Dysza w kształcie dzwonu: dwie bryły obrotowe (lathe) - jasna zewnętrzna i ciemna wewnętrzna, od wylotu (exit)
// do gardzieli (throat). y = wysokość wylotu.
MeshData bellNozzle(float y, float throat, float exit, float length) {
    MeshBuilder b;
    b.lathe({{exit, 0.0f}, {exit * 0.93f, length * 0.25f}, {exit * 0.74f, length * 0.55f}, {throat * 1.25f, length * 0.88f}, {throat, length}}, 28,
            {0.20f, 0.17f, 0.15f}, {0.0f, y, 0.0f}, 60.0f);
    b.lathe({{throat * 0.9f, length}, {throat * 1.1f, length * 0.88f}, {exit * 0.68f, length * 0.55f}, {exit * 0.88f, length * 0.25f}, {exit * 0.96f, 0.02f}}, 28,
            {0.07f, 0.06f, 0.06f}, {0.0f, y, 0.0f}, 60.0f);
    return b.build();
}

// Stopień 1: dolny, y = 0 na dole (dysza chowa się w osłonie).
MeshData stage1Mesh() {
    const StageDef& d = stageDefs()[0];
    const float r = static_cast<float>(d.radius), L = static_cast<float>(d.length);
    MeshBuilder b;
    b.lathe({{r * 1.02f, 0.6f}, {r * 1.02f, 2.2f}, {r, 2.6f}, {r, 3.2f}}, 40, kGrey, {}, 50.0f);
    b.lathe({{r, 3.2f}, {r, 6.4f}}, 40, kWhite);
    b.lathe({{r * 1.004f, 6.4f}, {r * 1.004f, 7.0f}}, 40, kOrange);
    b.lathe({{r, 7.0f}, {r, L - 1.7f}}, 40, kWhite);
    b.lathe({{r * 1.004f, L - 1.7f}, {r * 1.004f, L - 1.2f}}, 40, kDark);
    b.lathe({{r, L - 1.2f}, {r, L}, {1.53f, L + 2.05f}}, 40, kGrey);      // osłona dyszy drugiego stopnia (odpada z pierwszym)
    b.lathe({{1.50f, L + 2.05f}, {r - 0.05f, L}, {r - 0.05f, L - 1.0f}}, 40, kDark);
    b.lathe({{0.0f, 0.6f}, {r * 1.02f, 0.6f}}, 40, kDark);
    for (int i = 0; i < 4; ++i) {   // dysze
        const float a = PI * 0.5f * (static_cast<float>(i) + 0.5f);
        MeshData n = bellNozzle(0.0f, 0.22f, 0.58f, 1.2f);
        for (Vertex& v : n.vertices) {
            v.position[0] += std::cos(a) * 0.85f;
            v.position[2] += std::sin(a) * 0.85f;
        }
        b.append(n);
    }
    for (int i = 0; i < 4; ++i) {   // stateczniki: trapez
        const float a = PI * 0.5f * static_cast<float>(i);
        const Vec3 o{std::cos(a), 0, std::sin(a)}, t{-std::sin(a) * 0.09f, 0, std::cos(a) * 0.09f};
        const Vec3 p0 = o * (r - 0.05f) + Vec3{0, 0.5f, 0}, p1 = o * (r + 1.55f) + Vec3{0, 0.15f, 0}, p2 = o * (r + 1.55f) + Vec3{0, 1.35f, 0},
                   p3 = o * (r - 0.05f) + Vec3{0, 3.3f, 0};
        const Vec3 mid = (p0 + p1 + p2 + p3) * 0.25f;
        b.polygon({p0 + t, p1 + t, p2 + t, p3 + t}, mid, kOrange);
        b.polygon({p0 - t, p1 - t, p2 - t, p3 - t}, mid, kOrange);
        b.polygon({p1 - t, p1 + t, p2 + t, p2 - t}, mid, kDark);
        b.polygon({p2 - t, p2 + t, p3 + t, p3 - t}, mid, kDark);
        b.polygon({p0 - t, p0 + t, p1 + t, p1 - t}, mid, kDark);
    }
    // Kanał kablowy wzdłuż kadłuba - widać obrót.
    b.box({r + 0.06f, L * 0.48f, 0.0f}, {0.2f, L * 0.62f, 0.34f}, kGrey);
    return b.build();
}

// Stopień 2: dysza, przejściówka i zbiornik według wymiarów z stageDefs (te same liczby co fizyka).
MeshData stage2Mesh() {
    const StageDef& d = stageDefs()[1];
    const float r = static_cast<float>(d.radius), L = static_cast<float>(d.length);
    MeshBuilder b;
    b.append(bellNozzle(0.05f, 0.2f, 0.72f, 1.35f));
    b.lathe({{0.35f, 1.3f}, {r * 0.8f, 1.6f}, {r, 2.0f}}, 40, kDark);
    b.lathe({{r, 2.0f}, {r, 2.3f}}, 40, kGold);
    b.lathe({{r, 2.3f}, {r, L - 1.1f}}, 40, kWhite);
    b.lathe({{r * 1.004f, L - 1.9f}, {r * 1.004f, L - 1.55f}}, 40, kOrange);
    b.lathe({{r, L - 1.1f}, {r, L}, {1.38f, L + 0.8f}}, 40, kGrey);
    b.lathe({{1.36f, L + 0.8f}, {r - 0.05f, L}, {r - 0.05f, L - 0.6f}}, 40, kDark);
    for (int i = 0; i < 4; ++i) {   // silniczki obrotowe
        const float a = PI * 0.5f * static_cast<float>(i);
        b.box({std::cos(a) * (r + 0.06f), L - 2.6f, std::sin(a) * (r + 0.06f)}, {0.3f, 0.4f, 0.3f}, kDark);
    }
    return b.build();
}

// Stopień 3 (lądownik z kabiną): dysza, dno i korpus według wymiarów z stageDefs.
MeshData landerMesh() {
    const StageDef& d = stageDefs()[2];
    const float r = static_cast<float>(d.radius), L = static_cast<float>(d.length);
    MeshBuilder b;
    b.append(bellNozzle(-0.35f, 0.16f, 0.52f, 0.95f));
    b.lathe({{0.0f, 0.3f}, {0.8f, 0.32f}, {r, 0.75f}, {r, 1.0f}}, 36, kDark);
    b.lathe({{r, 1.0f}, {r, 2.25f}}, 36, kGold);          // folia termiczna na zbiornikach
    b.lathe({{r * 1.005f, 1.55f}, {r * 1.005f, 1.65f}}, 36, kDark);
    b.lathe({{r, 2.25f}, {r, 2.9f}}, 36, kGrey);
    b.lathe({{r, 2.9f}, {r * 0.86f, 3.5f}, {0.62f, L - 0.45f}, {0.45f, L - 0.1f}, {0.0f, L}}, 36, kWhite, {}, 50.0f);
    b.lathe({{r * 1.004f, 2.84f}, {r * 0.985f, 3.02f}}, 36, kOrange);
    for (int i = 0; i < 3; ++i) {   // okna kapsuły
        const float a = PI * 0.5f + (static_cast<float>(i) - 1.0f) * 0.75f;
        const Vec3 n = engine3d::normalize(Vec3{std::cos(a), 0.42f, std::sin(a)});
        const Vec3 c{std::cos(a) * 0.93f, 3.85f, std::sin(a) * 0.93f};
        const Vec3 u = engine3d::normalize(engine3d::cross({0, 1, 0}, n)) * 0.24f, v = engine3d::cross(n, u) * 1.2f;
        const Vec3 o = c + n * 0.06f;
        b.polygon({o - u - v, o + u - v, o + u + v, o - u + v}, c - n, kGlass);
    }
    for (int i = 0; i < 4; ++i) {
        const float a = PI * 0.5f * static_cast<float>(i);
        b.box({std::cos(a) * (r + 0.08f), 2.55f, std::sin(a) * (r + 0.08f)}, {0.24f, 0.3f, 0.24f}, kDark);
    }
    return b.build();
}

// Nogi w pozycji rozłożonej (skala od 0 - schowane); te same miejsca co bryły kolizji.
MeshData legsMesh() {
    MeshBuilder b;
    for (int i = 0; i < 4; ++i) {
        const float a = PI * (0.25f + 0.5f * static_cast<float>(i));
        const Vec3 o{std::cos(a), 0, std::sin(a)}, t{-std::sin(a), 0, std::cos(a)};
        const Vec3 foot = o * 2.7f + Vec3{0, -0.8f, 0};
        strut(b, o * 1.3f + Vec3{0, 1.3f, 0}, foot, 0.09f, kMetal);
        strut(b, o * 1.25f + t * 0.5f + Vec3{0, 0.8f, 0}, foot, 0.05f, kGrey);
        strut(b, o * 1.25f - t * 0.5f + Vec3{0, 0.8f, 0}, foot, 0.05f, kGrey);
        b.cylinder(foot - Vec3{0, 0.08f, 0}, 0.46f, 0.13f, 16, kDark);
    }
    return b.build();
}

// Czasza spadochronu: ćwierć kuli spłaszczonej w pionie z pasów w dwóch kolorach i linki do statku.
MeshData chuteMesh() {
    MeshBuilder b;
    const int n = 16;
    for (int i = 0; i < n; ++i) {
        const float a0 = 2.0f * PI * static_cast<float>(i) / n, a1 = 2.0f * PI * static_cast<float>(i + 1) / n;
        const Vec3 color = (i % 2) ? kOrange : kWhite;
        for (int k = 0; k < 5; ++k) {
            const float p0 = 0.5f * PI * static_cast<float>(k) / 5.0f, p1 = 0.5f * PI * static_cast<float>(k + 1) / 5.0f;
            auto pt = [](float a, float p) { return Vec3{std::cos(a) * std::cos(p) * 8.0f, 21.0f + std::sin(p) * 4.6f, std::sin(a) * std::cos(p) * 8.0f}; };
            // Jedna warstwa - widać ją z obu stron, bo materiał spadochronu jest dwustronny (cullMode = Disabled w buildMeshes).
            b.polygon({pt(a0, p0), pt(a1, p0), pt(a1, p1), pt(a0, p1)}, {0, 18, 0}, color);
        }
        strut(b, {0, 0, 0}, {std::cos(a0) * 8.0f, 21.0f, std::sin(a0) * 8.0f}, 0.025f, kDark);
    }
    return b.build();
}

// Płomień: stożek o długości 1 i promieniu 1 w dół (-Y); UV wzdłuż osi steruje gradientem tekstury.
MeshData plumeMesh() {
    MeshBuilder b;
    b.lathe({{0.02f, -1.0f}, {0.35f, -0.82f}, {0.75f, -0.5f}, {0.98f, -0.18f}, {0.8f, 0.0f}}, 24, {1, 1, 1}, {}, 80.0f);
    return b.build();
}

// Wyrzutnia: platforma z kanałem, wieża kratownicowa. Układ: Y w górę, X - wschód, 0 = poziom gruntu.
MeshData padMesh() {
    MeshBuilder b;
    const Vec3 concrete{0.40f, 0.40f, 0.385f}, steel{0.36f, 0.12f, 0.09f};
    b.box({0, 2.0f, 0}, {18, 4, 18}, concrete);
    b.box({0, 3.99f, 0}, {18.3f, 0.3f, 18.3f}, {0.33f, 0.33f, 0.32f});
    b.ring({0, 4.16f, 0}, 2.6f, 3.2f, 48, {0.85f, 0.68f, 0.1f});
    b.box({0, 0.3f, 0}, {46, 0.9f, 46}, {0.34f, 0.335f, 0.32f});
    for (int i = -1; i <= 1; i += 2) b.box({0, 0.7f, 16.0f * static_cast<float>(i)}, {7, 1.6f, 12}, concrete);
    // Wieża (zachód)
    const float x0 = -8.0f, h = 4.0f;
    for (int c = 0; c < 4; ++c) {
        const float sx = (c & 1) ? 1.4f : -1.4f, sz = (c & 2) ? 1.4f : -1.4f;
        strut(b, {x0 + sx, h, sz}, {x0 + sx, h + 32.0f, sz}, 0.16f, steel);
    }
    for (int k = 0; k < 10; ++k) {
        const float y0 = h + 3.2f * static_cast<float>(k), y1 = y0 + 3.2f;
        for (int s = 0; s < 4; ++s) {
            const Vec3 p[4] = {{x0 - 1.4f, 0, -1.4f}, {x0 + 1.4f, 0, -1.4f}, {x0 + 1.4f, 0, 1.4f}, {x0 - 1.4f, 0, 1.4f}};
            const Vec3 a = p[s], c = p[(s + 1) % 4];
            strut(b, a + Vec3{0, y0, 0}, c + Vec3{0, y1, 0}, 0.07f, steel);
            strut(b, a + Vec3{0, y1, 0}, c + Vec3{0, y1, 0}, 0.08f, steel);
        }
        if (k % 3 == 1) b.box({x0, y0, 0}, {3.4f, 0.14f, 3.4f}, {0.25f, 0.24f, 0.24f});
    }
    strut(b, {x0, h + 32.0f, 0}, {x0, h + 38.0f, 0}, 0.06f, {0.8f, 0.8f, 0.8f});
    b.box({-30, 2.2f, 24}, {10, 4.4f, 7}, {0.62f, 0.60f, 0.55f});
    b.box({-30, 4.6f, 24}, {10.6f, 0.4f, 7.6f}, {0.3f, 0.16f, 0.12f});
    for (int i = 0; i < 3; ++i) {
        std::vector<std::array<float, 2>> profile;
        for (int k = 0; k <= 16; ++k) profile.push_back({3.2f * std::sin(PI * static_cast<float>(k) / 16.0f), 3.4f - 3.2f * std::cos(PI * static_cast<float>(k) / 16.0f)});
        b.lathe(profile, 28, {0.6f, 0.61f, 0.62f}, {-34.0f + 8.0f * static_cast<float>(i), 0.0f, -28.0f});
    }
    b.box({18, 0.45f, 0}, {30, 0.3f, 6}, {0.22f, 0.22f, 0.22f});
    return b.build();
}

// Ramię wieży startowej: kratownica z prętów (strut) i zaczep na końcu.
MeshData armMesh() {
    MeshBuilder b;
    for (int i = 0; i < 4; ++i) {
        const float y = (i & 1) ? 0.28f : -0.28f, z = (i & 2) ? 0.42f : -0.42f;
        strut(b, {-1.9f, y, z}, {1.9f, y, z}, 0.06f, {0.5f, 0.5f, 0.48f});
    }
    for (int k = 0; k < 5; ++k) {
        const float x0 = -1.9f + 0.76f * static_cast<float>(k);
        for (float z : {-0.42f, 0.42f}) strut(b, {x0, -0.28f, z}, {x0 + 0.76f, 0.28f, z}, 0.04f, {0.5f, 0.5f, 0.48f});
    }
    b.box({1.75f, 0, 0}, {0.3f, 0.8f, 1.2f}, {0.85f, 0.68f, 0.1f});
    return b.build();
}

void setPose(Entity* e, const Vec3& p, const Quaternion& q, const Vec3& scale = {1, 1, 1}) {
    e->setActive(true);
    e->transform().position = p;
    e->transform().rotation = physics::quaternionToEuler(q);
    e->transform().scale = scale;
}
} // namespace

// Tworzy encję z siatką i materiałem - na początku ukrytą; syncModels pokazuje tylko to, czego potrzeba.
Entity* SpaceApp::entity(const std::string& name, const std::string& mesh, MaterialHandle material, bool shadows) {
    Entity* e = scene_->createEntity(name);
    auto* mc = e->addComponent<MeshComponent>(mesh);
    mc->materialHandle = material;
    mc->castShadows = shadows;
    e->setActive(false);
    return e;
}

// Materiały (poszycie, wyrzutnia, dwustronny spadochron, płomień i jego jądro), siatki statku, wyrzutni i odłamków
// oraz ich encje - wszystko raz przy starcie.
void SpaceApp::createModels() {
    auto* mm = engine_.getMaterialManager();
    Material hull;
    hull.name = "space_hull";
    hull.roughnessFactor = 0.42f;
    hull.metallicFactor = 0.12f;
    hullMaterial_ = mm->add(hull);
    Material pad;
    pad.name = "space_pad";
    pad.roughnessFactor = 0.92f;
    padMaterial_ = mm->add(pad);
    Material chute = pad;
    chute.name = "space_chute";
    chute.cullMode = CullMode::Disabled;   // materiał dwustronny: czaszę widać też od spodu (shader odwraca normalną tylnej strony)
    chuteMaterial_ = mm->add(chute);
    // Płomień: przezroczysty, świecący (tekstura emisji), alfa z gradientu wzdłuż osi.
    auto gradient = [&](const std::string& name, const Vec3& hot, const Vec3& cold, bool emissive) {
        std::vector<uint8_t> px(4 * 64 * 4);
        for (int y = 0; y < 64; ++y) {
            const float t = static_cast<float>(y) / 63.0f;   // 0 - koniec płomienia, 1 - dysza
            const float a = std::pow(t, 1.35f);
            for (int x = 0; x < 4; ++x) {
                const size_t i = static_cast<size_t>(y * 4 + x) * 4;
                const Vec3 c = engine3d::lerp(cold, hot, t * t);
                px[i] = static_cast<uint8_t>((emissive ? c.x : 0.0f) * 255.0f);
                px[i + 1] = static_cast<uint8_t>((emissive ? c.y : 0.0f) * 255.0f);
                px[i + 2] = static_cast<uint8_t>((emissive ? c.z : 0.0f) * 255.0f);
                px[i + 3] = static_cast<uint8_t>(a * 255.0f);
            }
        }
        return engine_.getRenderer()->loadTextureFromRgba8(name, px, 4, 64);
    };
    Material plume;
    plume.name = "space_plume";
    plume.blendMode = BlendMode::Alpha;
    plume.alphaCutoff = 0.0f;   // miękki zanik aż do zera
    plume.depthWrite = false;
    plume.cullMode = CullMode::Disabled;
    plume.textureHandle = gradient("space_plume_a", {1, 1, 1}, {1, 1, 1}, false);
    plume.emissiveTextureHandle = gradient("space_plume_e", {1.0f, 0.78f, 0.45f}, {1.0f, 0.26f, 0.05f}, true);
    plume.color = {1.0f, 1.0f, 1.0f, 0.5f};
    plumeMaterial_ = mm->add(plume);
    Material core = plume;
    core.name = "space_plume_core";
    core.emissiveTextureHandle = gradient("space_plume_ce", {1.0f, 0.97f, 0.9f}, {0.75f, 0.65f, 1.0f}, true);
    core.color = {1.0f, 1.0f, 1.0f, 0.9f};
    plumeCoreMaterial_ = mm->add(core);

    auto* meshes = engine_.getMeshManager();
    meshes->loadMesh("space_stage0", stage1Mesh());
    meshes->loadMesh("space_stage1", stage2Mesh());
    meshes->loadMesh("space_stage2", landerMesh());
    meshes->loadMesh("space_legs", legsMesh());
    meshes->loadMesh("space_chute", chuteMesh());
    meshes->loadMesh("space_plume", plumeMesh());
    meshes->loadMesh("space_pad", padMesh());
    meshes->loadMesh("space_arm", armMesh());
    meshes->loadMesh("space_fragment", MeshBuilder::makeBox({2.0f, 2.0f, 2.0f}, {0.35f, 0.33f, 0.31f}));

    for (int i = 0; i < kStageCount; ++i) {
        const std::string mesh = "space_stage" + std::to_string(i);
        stageEntity_[static_cast<size_t>(i)] = entity("ship_stage_" + std::to_string(i), mesh, hullMaterial_);
        debrisStage_[static_cast<size_t>(i)] = entity("debris_stage_" + std::to_string(i), mesh, hullMaterial_);
    }
    parkedEntity_ = entity("parked_stage", "space_stage1", hullMaterial_);
    legsEntity_ = entity("ship_legs", "space_legs", hullMaterial_);
    chuteEntity_ = entity("ship_chute", "space_chute", chuteMaterial_);
    plume_ = entity("ship_plume", "space_plume", plumeMaterial_, false);
    plumeCore_ = entity("ship_plume_core", "space_plume", plumeCoreMaterial_, false);
    padEntity_ = entity("launch_pad", "space_pad", padMaterial_);
    armEntity_ = entity("launch_arm", "space_arm", padMaterial_);
    for (int i = 0; i < 24; ++i) fragments_.push_back(entity("fragment_" + std::to_string(i), "space_fragment", padMaterial_));
    engineLight_ = scene_->createPointLight("engine_light", {}, {1.0f, 0.72f, 0.42f}, 0.0f, 30.0f);
}

// Co klatkę: najpierw ukrywa wszystkie modele, potem ustawia i pokazuje te, które istnieją w symulacji - stopnie
// statku (pozycja z ciała fizyki + przesunięcie wzdłuż osi), nogi, spadochron, płomień, czekający stopień, odłamki, wyrzutnię.
void SpaceApp::syncModels() {
    for (Entity* e : stageEntity_) e->setActive(false);
    for (Entity* e : debrisStage_) e->setActive(false);
    for (Entity* e : fragments_) e->setActive(false);
    for (Entity* e : {parkedEntity_, legsEntity_, chuteEntity_, plume_, plumeCore_, padEntity_, armEntity_}) e->setActive(false);

    const PhysicsWorld& w = sim_.physics();
    const float lead = static_cast<float>(sim_.renderLead());
    const Vessel& v = sim_.vessel();
    if (w.valid(sim_.shipBody())) {
        const auto& b = w.body(sim_.shipBody());
        const Vec3 pos = shipRenderPosition();
        const double base0 = v.stageBase(v.activeStage());
        for (int i = v.activeStage(); i < kStageCount; ++i) {
            const Vec3 local{0.0f, static_cast<float>(v.stageBase(i) - base0), 0.0f};
            setPose(stageEntity_[static_cast<size_t>(i)], pos + rotateVector(b.orientation, local - sim_.shipCenterOffset()), b.orientation);
        }
        const Vec3 shipBase = pos - rotateVector(b.orientation, sim_.shipCenterOffset());
        if (v.activeStage() == kLanderStage && legsShown_ > 0.02f) {
            // Składane nogi: rosną na boki i w dół.
            setPose(legsEntity_, shipBase + rotateVector(b.orientation, {0.0f, 0.9f * (1.0f - legsShown_), 0.0f}), b.orientation,
                    {0.5f + 0.5f * legsShown_, legsShown_, 0.5f + 0.5f * legsShown_});
        }
        if (chuteShown_ > 0.02f) {
            // Czasza ustawia się przeciwnie do kierunku lotu.
            const DVec3 vel = sim_.state().v;
            const DVec3 d = length(vel) > 0.5 ? normalize(vel) * -1.0 : sim_.up();
            const float k = chuteShown_;
            setPose(chuteEntity_, shipBase + rotateVector(b.orientation, {0.0f, static_cast<float>(v.def(kLanderStage).length), 0.0f}), rotationTo(d),
                    {0.25f + 0.75f * k, 0.6f + 0.4f * k, 0.25f + 0.75f * k});
        }
        // Płomień: w powietrzu wąski i długi, w próżni rozlewa się szeroko.
        if (thrustShown_ > 0.01f) {
            const int s = v.activeStage();
            const float p = static_cast<float>(std::clamp(sim_.pressure(), 0.0, 1.0));
            const float flick = 1.0f + 0.06f * std::sin(clock_ * 57.0f) + 0.04f * std::sin(clock_ * 91.0f);
            const float width = (s == 0 ? 1.5f : s == 1 ? 0.75f : 0.5f) * (1.0f + (1.0f - p) * 1.1f);
            const float len = (s == 0 ? 17.0f : s == 1 ? 10.0f : 6.0f) * (0.35f + 0.65f * thrustShown_) * flick;
            const float y = s == 0 ? 0.1f : s == 1 ? 0.15f : -0.3f;
            const Vec3 at = shipBase + rotateVector(b.orientation, {0.0f, y, 0.0f});
            setPose(plume_, at, b.orientation, {width, len, width});
            setPose(plumeCore_, at, b.orientation, {width * 0.5f, len * 0.5f, width * 0.5f});
        }
    }
    // Stopień czekający na orbicie.
    if (sim_.parkedHere()) {
        const ParkedStage& ps = sim_.parked();
        const Quaternion q = sim_.parkedOrientation();
        const DVec3 rel = sim_.parkedRenderPosition() - sim_.renderOrigin();
        const bool near = length(rel) < 15000.0;
        const Vec3 center = toFloat(rel);
        if (near) setPose(parkedEntity_, center - rotateVector(q, ps.centerOffset), q);
    }
    // Odrzucone stopnie i odłamki.
    size_t frag = 0;
    for (const Debris& d : sim_.debris()) {
        if (!w.valid(d.id)) continue;
        const auto& b = w.body(d.id);
        const Vec3 p = b.position + b.linearVelocity * lead;
        if (d.stage >= 0) {
            setPose(debrisStage_[static_cast<size_t>(d.stage)], p - rotateVector(b.orientation, d.centerOffset), b.orientation);
        } else if (frag < fragments_.size()) {
            setPose(fragments_[frag++], p, b.orientation, d.size);
        }
    }
    // Wyrzutnia: rysowana, gdy jesteśmy nad planetą domową w pobliżu (także bez koliderów).
    if (sim_.refBody() == kHome) {
        const DVec3 upD = sim_.terrain(kHome).launchDir();
        const DVec3 ground = upD * (sim_.ref().radius + sim_.terrain(kHome).launchHeight());
        const DVec3 rel = ground - sim_.renderOrigin();
        if (length(rel) < 14000.0) {
            const DVec3 east = cross(DVec3{0.0, 1.0, 0.0}, upD);
            const Quaternion q0 = rotationTo(upD);
            const Vec3 xAxis = rotateVector(q0, {1.0f, 0.0f, 0.0f});
            setPose(padEntity_, toFloat(rel), multiply(rotationBetween(xAxis, toFloat(east)), q0));
        }
    }
    for (const PadBody& p : sim_.pad()) {
        if (p.arm && w.valid(p.id)) setPose(armEntity_, w.body(p.id).position, w.body(p.id).orientation);
    }
}

} // namespace space
