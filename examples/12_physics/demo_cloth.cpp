// demo_cloth.cpp - liny i tkaniny XPBD (physics/cloth.h): flaga na wietrze, hamak łapiący skrzynię, lina ze skrzynią.
// Strefa leży za mostem linowym (z = -24). Tkaniny liczą się przed krokiem świata (stepPhysics), a ich siatki są
// budowane od nowa co klatkę (MeshManager::updateMesh - stała nazwa, bez wycieku).
#include <algorithm>
#include <cmath>
#include <string>

#include "core/entity.h"
#include "scene/mesh_component.h"
#include "render/mesh_manager.h"
#include "physics_demo.h"
#include "scene/scene.h"

namespace physdemo {

namespace {
constexpr float kRopeRadius = 0.035f;
}

// Siatka tkaniny (obie strony - materiał bez odrzucania tylnych ścian) albo rura wokół liny.
static MeshData clothMesh(const Cloth& cloth, const ClothView& view) {
    MeshData m;
    const auto& x = cloth.positions();
    if (!cloth.isRope()) {
        std::vector<Vec3> normals;
        cloth.computeNormals(normals);
        m.vertices.reserve(x.size());
        for (int j = 0; j < cloth.rows(); ++j) {
            for (int i = 0; i < cloth.columns(); ++i) {
                const int k = cloth.index(i, j);
                const Vec3 c = view.colorAt(i, j, cloth.columns(), cloth.rows());
                m.vertices.push_back({{x[k].x, x[k].y, x[k].z}, {normals[k].x, normals[k].y, normals[k].z}, {c.x, c.y, c.z},
                                      {static_cast<float>(i), static_cast<float>(j)}});
            }
        }
        m.indices = cloth.triangles();
        return m;
    }
    // Lina: pierścień 6 wierzchołków wokół każdej cząstki, prostopadle do kierunku liny.
    constexpr int kSides = 6;
    const int n = cloth.particleCount();
    for (int k = 0; k < n; ++k) {
        const Vec3 dir = normalize(x[static_cast<size_t>(std::min(k + 1, n - 1))] - x[static_cast<size_t>(std::max(k - 1, 0))]);
        const Vec3 side = normalize(cross(dir, std::abs(dir.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}));
        const Vec3 up = cross(side, dir);
        for (int s = 0; s < kSides; ++s) {
            const float a = 6.2831853f * static_cast<float>(s) / kSides;
            const Vec3 nrm = side * std::cos(a) + up * std::sin(a);
            const Vec3 p = x[static_cast<size_t>(k)] + nrm * kRopeRadius;
            m.vertices.push_back({{p.x, p.y, p.z}, {nrm.x, nrm.y, nrm.z}, {view.color.x, view.color.y, view.color.z}, {0, 0}});
        }
    }
    for (int k = 0; k + 1 < n; ++k) {
        for (int s = 0; s < kSides; ++s) {
            const auto a = static_cast<uint32_t>(k * kSides + s), b = static_cast<uint32_t>(k * kSides + (s + 1) % kSides);
            const auto c = a + kSides, d = b + kSides;
            m.indices.insert(m.indices.end(), {a, b, d, a, d, c});
        }
    }
    return m;
}

// Kolor cząstki (i, j) siatki tkaniny wg wzoru: flaga (pasy i klin przy maszcie), pasy (hamak) albo jednolity (lina).
Vec3 ClothView::colorAt(int i, int j, int columns, int rows) const {
    if (pattern == Pattern::Flag) {   // flaga: dwa pasy i ukośna smuga przy maszcie
        const float v = static_cast<float>(j) / static_cast<float>(rows - 1);
        const float u = static_cast<float>(i) / static_cast<float>(columns - 1);
        if (u < 0.25f - 0.25f * std::abs(v - 0.5f) * 2.0f) return {0.95f, 0.8f, 0.15f};
        return v < 0.5f ? Vec3{0.1f, 0.3f, 0.85f} : Vec3{0.92f, 0.92f, 0.95f};
    }
    if (pattern == Pattern::Stripes) return (i / 3) % 2 == 0 ? color : color * 0.7f;   // hamak w pasy
    return color;
}

// Słup / belka jako ciało statyczne (zderzają się z nim też cząstki tkanin).
void PhysicsDemo::addClothView(Cloth cloth, const Vec3& color, ClothView::Pattern pattern) {
    ClothView v;
    v.color = color;
    v.pattern = pattern;
    v.mesh = "phys_cloth_" + std::to_string(cloths_.size());
    v.cloth = std::move(cloth);
    engine_.getMeshManager()->loadMesh(v.mesh, clothMesh(v.cloth, v));
    v.entity = scene_->createEntity(v.mesh);
    auto* mc = v.entity->addComponent<MeshComponent>(v.mesh);
    mc->materialHandle = groundMaterial_;   // obie strony (cullMode Disabled), kolor z wierzchołków
    cloths_.push_back(std::move(v));
}

// Strefa tkanin: flaga na maszcie z wiatrem, hamak na 4 słupkach (spada na niego skrzynia) i lina ze skrzynią pod belką.
void PhysicsDemo::createClothZone() {
    const Vec3 c = clothZone_ = {0.0f, 0.0f, -24.0f};
    // Flaga na maszcie: lewa krawędź przypięta, wiatr z porywami (updateCloths).
    const Vec3 pole{c.x - 8.0f, 0.0f, c.z};
    addStatic(Shape::box({0.07f, 2.6f, 0.07f}), pole + Vec3{0, 2.6f, 0}, {0, 0, 0, 1}, Vec3{0.75f, 0.78f, 0.82f});
    ClothSettings flagSettings;
    flagSettings.substeps = 16;
    flagSettings.bendCompliance = 0.05f;
    flagSettings.radius = 0.03f;
    Cloth flag = Cloth::sheet(pole + Vec3{0.08f, 5.0f, 0}, {2.2f, 0, 0}, {0, -1.4f, 0}, 18, 12, 0.5f, flagSettings);
    for (int j = 0; j < flag.rows(); ++j) flag.pin(flag.index(0, j), flag.position(flag.index(0, j)));
    addClothView(std::move(flag), {1, 1, 1}, ClothView::Pattern::Flag);

    // Hamak: 4 słupki, tkanina przypięta w rogach; skrzynia spada na nią na starcie.
    const Vec3 h{c.x - 1.5f, 0.0f, c.z};
    for (const Vec3 corner : {Vec3{-1.6f, 0, -1.1f}, Vec3{1.6f, 0, -1.1f}, Vec3{-1.6f, 0, 1.1f}, Vec3{1.6f, 0, 1.1f}})
        addStatic(Shape::box({0.08f, 1.0f, 0.08f}), h + corner + Vec3{0, 1.0f, 0}, {0, 0, 0, 1}, Vec3{0.5f, 0.33f, 0.18f});
    Cloth hammock = Cloth::sheet(h + Vec3{-1.5f, 1.9f, -1.0f}, {3.0f, 0, 0}, {0, 0, 2.0f}, 16, 11, 1.5f);   // oczko 20 cm
    for (const int k : {hammock.index(0, 0), hammock.index(15, 0), hammock.index(0, 10), hammock.index(15, 10)})
        hammock.pin(k, hammock.position(k));
    addClothView(std::move(hammock), {0.85f, 0.7f, 0.45f}, ClothView::Pattern::Stripes);
    BodyDesc crate;
    crate.mass = 5.0f;
    crate.shape = Shape::box({0.25f, 0.25f, 0.25f});
    crate.position = h + Vec3{0.3f, 3.5f, 0.1f};
    hammockCrate_ = addBody(crate, {0.72f, 0.5f, 0.28f});

    // Lina ze skrzynią 15 kg pod belką (szubienica): zaczep dwustronny - strzał w skrzynię ją rozhuśta.
    const Vec3 g{c.x + 5.0f, 0.0f, c.z};
    addStatic(Shape::box({0.1f, 2.75f, 0.1f}), g + Vec3{-1.2f, 2.75f, 0}, {0, 0, 0, 1}, Vec3{0.5f, 0.33f, 0.18f});
    addStatic(Shape::box({1.4f, 0.1f, 0.1f}), g + Vec3{0.1f, 5.5f, 0}, {0, 0, 0, 1}, Vec3{0.5f, 0.33f, 0.18f});
    BodyDesc box;
    box.mass = 15.0f;
    box.shape = Shape::box({0.3f, 0.3f, 0.3f});
    box.position = g + Vec3{0.8f, 2.6f, 0};   // lina startuje ukośnie - skrzynia zaczyna się huśtać
    ropeBox_ = addBody(box, {0.72f, 0.5f, 0.28f});
    Cloth rope = Cloth::rope(g + Vec3{0.6f, 5.4f, 0}, box.position + Vec3{0, 0.3f, 0}, 18, 0.6f);
    rope.pin(0, rope.position(0));
    rope.attach(rope.particleCount() - 1, ropeBox_, {0, 0.3f, 0});
    addClothView(std::move(rope), {0.75f, 0.65f, 0.45f}, ClothView::Pattern::Plain);
}

// Krok tkanin przed krokiem świata (ich impulsy zmieniają prędkości ciał). Wiatr flagi: stały + porywy.
void PhysicsDemo::updateCloths(float dt) {
    clothTime_ += dt;
    const float gust = 5.0f + 3.0f * std::sin(clothTime_ * 0.7f) + 1.5f * std::sin(clothTime_ * 2.3f);
    for (ClothView& v : cloths_) {
        if (v.pattern == ClothView::Pattern::Flag) v.cloth.settings().wind = {gust, 0.0f, 1.5f * std::sin(clothTime_ * 0.4f)};
        v.cloth.step(dt, physics_);
    }
}

// Siatki tkanin z bieżących pozycji cząstek (updateMesh - pamięć hosta, zmiana co klatkę).
void PhysicsDemo::syncCloths() {
    for (ClothView& v : cloths_) {
        engine_.getMeshManager()->updateMesh(v.mesh, clothMesh(v.cloth, v));
        v.entity->setActive(!hideModels_);
    }
}

// Usuwa tkaniny: encje i ich siatki.
void PhysicsDemo::clearCloths() {
    for (ClothView& v : cloths_) {
        scene_->removeEntity(v.entity);
        engine_.getMeshManager()->removeMesh(v.mesh);
    }
    cloths_.clear();
    heldCloth_ = -1;
    hammockCrate_ = ropeBox_ = kInvalidBody;
}

} // namespace physdemo
