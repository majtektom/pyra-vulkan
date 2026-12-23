// Laboratorium fizyki: rzut ukośny, wahadło proste, sprężyna i odbicia.
// Każda stacja to klasyczny eksperyment; poprawność liczą testy w tests/physics_tests.cpp
// (projectileMotion, pendulumPeriod, springPeriod, bounceRestitution).
#include <algorithm>
#include <cmath>

#include "core/entity.h"
#include "core/mesh_builder.h"
#include "scene/mesh_component.h"
#include "render/mesh_manager.h"
#include "physics_demo.h"
#include "scene/scene.h"

namespace physdemo {

namespace {
const Vec3 kLabSteel{0.62f, 0.66f, 0.72f};
const Vec3 kLabRed{0.85f, 0.22f, 0.2f};
const Vec3 kLabBlue{0.2f, 0.45f, 0.9f};
const Vec3 kLabGold{0.92f, 0.72f, 0.15f};
const Vec3 kLabGreen{0.2f, 0.78f, 0.35f};
const Vec3 kLabWood{0.5f, 0.33f, 0.18f};

// Siatka sprężyny: prawdziwa rurka wokół linii śrubowej (widoczna z każdej strony).
MeshData makeSpringMesh() {
    constexpr int kSamples = 160, kSides = 6, kTurns = 8;
    constexpr float kCoilRadius = 0.22f, kTubeRadius = 0.045f;
    constexpr float kPi = 3.14159265f;
    MeshData m;
    std::vector<Vec3> center, tangent, normal, binormal;
    for (int i = 0; i <= kSamples; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSamples);
        const float a = 2.0f * kPi * kTurns * t;
        center.push_back({kCoilRadius * std::cos(a), t, kCoilRadius * std::sin(a)});
        tangent.push_back(normalize(Vec3{-kCoilRadius * 2.0f * kPi * kTurns * std::sin(a), 1.0f,
                                          kCoilRadius * 2.0f * kPi * kTurns * std::cos(a)}));
        Vec3 n = cross(tangent.back(), {0.0f, 1.0f, 0.0f});
        n = lengthSq(n) > 1e-8f ? normalize(n) : Vec3{1.0f, 0.0f, 0.0f};
        normal.push_back(n);
        binormal.push_back(normalize(cross(tangent.back(), n)));
    }
    for (int i = 0; i <= kSamples; ++i) {
        for (int j = 0; j < kSides; ++j) {
            const float phi = 2.0f * kPi * static_cast<float>(j) / static_cast<float>(kSides);
            const Vec3 offset = normal[i] * (std::cos(phi) * kTubeRadius) + binormal[i] * (std::sin(phi) * kTubeRadius);
            const Vec3 p = center[i] + offset;
            m.vertices.push_back({{p.x, p.y, p.z}, {offset.x / kTubeRadius, offset.y / kTubeRadius, offset.z / kTubeRadius},
                                  {kLabGold.x, kLabGold.y, kLabGold.z}, {static_cast<float>(j) / kSides, static_cast<float>(i) / kSamples}});
        }
    }
    for (int i = 0; i < kSamples; ++i) {
        for (int j = 0; j < kSides; ++j) {
            const uint32_t a = static_cast<uint32_t>(i * kSides + j);
            const uint32_t b = static_cast<uint32_t>(i * kSides + (j + 1) % kSides);
            const uint32_t c = static_cast<uint32_t>((i + 1) * kSides + j);
            const uint32_t d = static_cast<uint32_t>((i + 1) * kSides + (j + 1) % kSides);
            m.indices.insert(m.indices.end(), {a, c, b, b, c, d});
        }
    }
    return m;
}

// Walec-model liny o wysokości 1, żeby móc go rozciągać skalą Y (jak linki kołysek).
void ensureRopeMesh(Engine& engine, std::vector<std::string>& builtMeshes) {
    if (std::find(builtMeshes.begin(), builtMeshes.end(), "phys_cradle_rope") != builtMeshes.end()) return;
    MeshBuilder b;
    b.cylinder({0.0f, 0.0f, 0.0f}, 0.03f, 1.0f, 6, {0.62f, 0.63f, 0.66f});
    engine.getMeshManager()->loadMesh("phys_cradle_rope", b.build());
    builtMeshes.push_back("phys_cradle_rope");
}

} // namespace

// Strefa doświadczeń z wynikami do porównania ze wzorami: rzut ukośny, wahadło, sprężyna, trzy odbicia (sprężystość).
void PhysicsDemo::createExperiments() {
    for (Entity* e : labVisualEntities_) scene_->removeEntity(e);
    labVisualEntities_.clear();
    labProjectile_ = kInvalidBody;
    labPendulumBall_ = kInvalidBody;
    labSpringMass_ = kInvalidBody;
    labPendulumRope_ = labSpringRope_ = nullptr;
    labBounceBalls_.clear();
    labProjectileTimer_ = 0.0f;
    labBounceTimer_ = 0.0f;
    labSpringMinY_ = 1e9f;
    labSpringMaxY_ = -1e9f;
    ensureRopeMesh(engine_, builtMeshes_);

    // --- Rzut ukośny (45°) ---
    // Wystrzał z (-7,3; 1,1; 46) z prędkością 12 j./s; teoretyczny zasięg do wysokości środka kuli
    // (1,1 -> 0,25) to ~15,4 j. Tarcza leży w tym miejscu.
    labProjectileStart_ = {-7.3f, 1.1f, 46.0f};
    {
        addStatic(Shape::box({0.6f, 0.4f, 0.6f}), {-8.4f, 0.4f, 46.0f}, {0, 0, 0, 1}, kLabSteel);
        addStatic(Shape::capsule(0.2f, 0.4f), {-8.2f, 1.0f, 46.0f},
                  quaternionFromAxisAngle({0.0f, 0.0f, 1.0f}, 1.5708f), kLabSteel);
        BodyDesc d;
        d.shape = Shape::sphere(0.25f);
        d.position = labProjectileStart_;
        d.mass = 1.0f;
        d.restitution = 0.2f;
        d.friction = 0.5f;
        d.linearDamping = 0.0f;
        d.angularDamping = 0.0f;
        d.canSleep = false;
        const float v = 12.0f * 0.70710678f;
        d.linearVelocity = {v, v, 0.0f};
        labProjectile_ = addBody(d, kLabRed);
        const float y0 = labProjectileStart_.y, r = 0.25f;
        const float t = (v + std::sqrt(v * v + 2.0f * 9.81f * (y0 - r))) / 9.81f;
        const float targetX = labProjectileStart_.x + v * t;
        MeshData ring = MeshBuilder::makeRing(0.65f, 0.85f, 28, kLabRed);
        engine_.getMeshManager()->loadMesh("phys_lab_target", ring);
        Entity* target = scene_->createEntity("lab_target");
        target->transform().position = {targetX, 0.02f, 46.0f};
        target->addComponent<MeshComponent>("phys_lab_target")->materialHandle = groundMaterial_;
        labVisualEntities_.push_back(target);
    }

    // --- Wahadło proste (L = 2,5 j.) ---
    labPendulumAnchor_ = {-4.0f, 4.5f, 52.0f};
    {
        addStatic(Shape::box({2.0f, 0.08f, 0.08f}), {labPendulumAnchor_.x, labPendulumAnchor_.y, 52.0f}, {0, 0, 0, 1}, kLabSteel);
        for (float px : {-2.0f, 2.0f}) {
            addStatic(Shape::box({0.08f, 2.25f, 0.08f}), {labPendulumAnchor_.x + px, 2.25f, 52.0f}, {0, 0, 0, 1}, kLabSteel);
        }
        const BodyId pendulumAnchorBody = views_.back().id;   // statyczny zaczep (słupek); NIE kula!
        constexpr float L = 2.5f, theta = 0.35f;
        BodyDesc d;
        d.shape = Shape::sphere(0.3f);
        d.position = {labPendulumAnchor_.x - std::sin(theta) * L, labPendulumAnchor_.y - std::cos(theta) * L, 52.0f};
        d.mass = 1.0f;
        d.restitution = 0.0f;
        d.friction = 0.0f;
        d.linearDamping = 0.0f;
        d.angularDamping = 0.0f;
        d.lockRotation = true;
        d.canSleep = false;
        labPendulumBall_ = addBody(d, kLabBlue);
        JointDesc j;
        j.type = JointType::Distance;
        j.a = pendulumAnchorBody;
        j.b = labPendulumBall_;
        j.anchor = labPendulumAnchor_;
        j.anchorB = d.position;
        j.length = L;
        physics_.createJoint(j);
        Entity* rope = scene_->createEntity("lab_pendulum_rope");
        rope->addComponent<MeshComponent>("phys_cradle_rope")->materialHandle = material_;
        labPendulumRope_ = rope;
        labVisualEntities_.push_back(rope);
    }

    // --- Sprężyna (T = 1/f = 1,67 s) ---
    labSpringAnchor_ = {2.0f, 5.0f, 52.0f};
    {
        addStatic(Shape::box({2.0f, 0.08f, 0.08f}), {labSpringAnchor_.x, labSpringAnchor_.y, 52.0f}, {0, 0, 0, 1}, kLabSteel);
        for (float px : {-2.0f, 2.0f}) {
            addStatic(Shape::box({0.08f, 2.5f, 0.08f}), {labSpringAnchor_.x + px, 2.5f, 52.0f}, {0, 0, 0, 1}, kLabSteel);
        }
        const BodyId springAnchorBody = views_.back().id;   // statyczny zaczep; NIE masa!
        constexpr float restLength = 1.8f;
        BodyDesc d;
        d.shape = Shape::box({0.3f, 0.3f, 0.3f});
        d.position = {labSpringAnchor_.x, labSpringAnchor_.y - (restLength + 1.2f), 52.0f};
        d.linearVelocity = {0.0f, -1.0f, 0.0f};
        d.mass = 1.0f;
        d.friction = 0.0f;
        d.linearDamping = 0.0f;
        d.angularDamping = 0.0f;
        d.lockRotation = true;
        d.canSleep = false;
        labSpringMass_ = addBody(d, kLabGold);
        JointDesc j;
        j.type = JointType::Distance;
        j.a = springAnchorBody;
        j.b = labSpringMass_;
        j.anchor = labSpringAnchor_;
        j.anchorB = d.position;
        j.length = restLength;
        j.frequencyHz = 1.0f;   // okres 1 s - wyraźne, szybkie drgania
        j.dampingRatio = 0.02f;
        physics_.createJoint(j);
        engine_.getMeshManager()->loadMesh("phys_lab_spring", makeSpringMesh());
        Entity* spring = scene_->createEntity("lab_spring");
        spring->addComponent<MeshComponent>("phys_lab_spring")->materialHandle = groundMaterial_;
        labSpringRope_ = spring;
        labVisualEntities_.push_back(spring);
    }

    // --- Trzy odbicia (restitution 0,3 / 0,6 / 0,9) ---
    const float restitutions[3] = {0.3f, 0.6f, 0.9f};
    const Vec3 colors[3] = {kLabBlue, kLabGreen, kLabRed};
    for (int i = 0; i < 3; ++i) {
        BodyDesc d;
        d.shape = Shape::sphere(0.3f);
        d.position = {5.2f + static_cast<float>(i), 3.0f, 52.0f};
        d.mass = 1.0f;
        d.restitution = restitutions[i];
        d.friction = 0.0f;
        d.linearDamping = 0.0f;
        d.angularDamping = 0.0f;
        d.lockRotation = true;
        d.canSleep = false;
        labBounceBalls_.push_back(addBody(d, colors[i]));
    }
}

// Reset eksperymentów cyklicznych: pocisk i piłki do odbić startują co 6 s od nowa.
void PhysicsDemo::updateExperiments(float dt) {
    if (paused_ && !stepOnce_) return;
    const float v = 12.0f * 0.70710678f;
    labProjectileTimer_ += dt;
    if (labProjectileTimer_ >= 6.0f) {
        labProjectileTimer_ = 0.0f;
        if (physics_.valid(labProjectile_)) {
            physics_.setTransform(labProjectile_, labProjectileStart_, {0, 0, 0, 1});
            physics_.setVelocity(labProjectile_, {v, v, 0.0f});
        }
    }
    if (physics_.valid(labSpringMass_)) {
        const float y = physics_.body(labSpringMass_).position.y;
        labSpringMinY_ = std::min(labSpringMinY_, y);
        labSpringMaxY_ = std::max(labSpringMaxY_, y);
    }
    labBounceTimer_ += dt;
    if (labBounceTimer_ >= 6.0f) {
        labBounceTimer_ = 0.0f;
        for (size_t i = 0; i < labBounceBalls_.size(); ++i) {
            if (!physics_.valid(labBounceBalls_[i])) continue;
            physics_.setTransform(labBounceBalls_[i], {5.2f + static_cast<float>(i), 3.0f, 52.0f}, {0, 0, 0, 1});
            physics_.setVelocity(labBounceBalls_[i], {});
        }
    }
}

// Linka wahadła i sprężyna: walec/helisa od zaczepu do środka ciała (środek ukryty w kuli/masie).
void PhysicsDemo::updateExperimentVisuals() {
    auto pointRope = [&](Entity* entity, const Vec3& anchor, BodyId bodyId) {
        if (!entity) return;
        if (!physics_.valid(bodyId)) {
            entity->setActive(false);
            return;
        }
        const Vec3 center = physics_.body(bodyId).position;
        Vec3 dir = center - anchor;
        const float len = length(dir);
        if (len < 1e-4f) {
            entity->setActive(false);
            return;
        }
        dir = dir * (1.0f / len);
        const Vec3 up{0.0f, 1.0f, 0.0f};
        const float c = std::clamp(dot(up, dir), -1.0f, 1.0f);
        const Vec3 axis = cross(up, dir);
        const Quaternion q = lengthSq(axis) < 1e-10f
                                 ? (c > 0.0f ? Quaternion{0, 0, 0, 1} : quaternionFromAxisAngle({1.0f, 0.0f, 0.0f}, 3.14159265f))
                                 : quaternionFromAxisAngle(normalize(axis), std::acos(c));
        entity->setActive(!hideModels_);
        entity->transform().position = anchor;
        entity->transform().rotation = quaternionToEuler(q);
        entity->transform().scale = {1.0f, len, 1.0f};
    };
    pointRope(labPendulumRope_, labPendulumAnchor_, labPendulumBall_);
    pointRope(labSpringRope_, labSpringAnchor_, labSpringMass_);
    // Tarcza rzutu jest statyczna - ukrywamy ją razem z modelami po V.
    for (Entity* e : labVisualEntities_) {
        if (e != labPendulumRope_ && e != labSpringRope_) e->setActive(!hideModels_);
    }
}

} // namespace physdemo
