// Testy własnego silnika fizyki (engine/physics) - bez okna, bez GPU.
// Każdy test buduje mały świat, symuluje kilka sekund i sprawdza wynik, który da się przewidzieć.
#include <algorithm>
#include <atomic>
#include <functional>
#include <thread>
#include <vector>
#include <random>
#include <array>
#include <cmath>
#include <chrono>
#include <cstdio>

#include "core/math.h"
#include "core/cpu_features.h"
#include "physics/physics_world.h"
#include "physics/aabb_tree.h"
#include "physics/character_controller.h"
#include "physics/ragdoll.h"
#include "physics/triangle_mesh.h"
#include "physics/compound_shape.h"
#include "physics/convex_hull.h"
#include "physics/gjk.h"
#include "physics/collision.h"
#include "physics/vehicle.h"
#include "physics/cloth.h"
#include "physics/fracture.h"

using namespace engine3d;
using namespace engine3d::physics;

namespace {
int failures = 0;

// Wynik sprawdzenia - przy błędzie wypisuje opis i liczy błędy (kod wyjścia programu).
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "[ OK ]" : "[BŁĄD]", what);
    if (!ok) ++failures;
}

// Symulacja przez zadany czas stałymi krokami 1/60 s (jak w grze).
void simulate(PhysicsWorld& w, float seconds) {
    const int steps = static_cast<int>(seconds / PhysicsWorld::kFixedStep + 0.5f);
    for (int i = 0; i < steps; ++i) w.step(PhysicsWorld::kFixedStep);
}

// Statyczna płyta 100 x 100 m jako podłoże, górna ściana na y = 0.
BodyId addGroundBox(PhysicsWorld& w) {
    BodyDesc g;
    g.type = BodyType::Static;
    g.shape = Shape::box({50.0f, 1.0f, 50.0f});
    g.position = {0.0f, -1.0f, 0.0f};   // górna ściana na y = 0
    return w.createBody(g);
}

// Kula spada na płaski teren, zatrzymuje się na nim i zasypia.
void sphereRestsOnTerrain() {
    PhysicsWorld w;
    w.setTerrain([](float, float) { return 0.0f; });
    BodyDesc d;
    d.shape = Shape::sphere(0.5f);
    d.position = {0.0f, 5.0f, 0.0f};
    const BodyId id = w.createBody(d);
    simulate(w, 4.0f);
    const RigidBody& b = w.body(id);
    check(std::abs(b.position.y - 0.5f) < 0.05f, "kula leży na terenie (y = promień)");
    check(b.sleeping, "kula w spoczynku zasypia");
}

// Pudło postawione na ziemi stoi i nie obraca się (stabilny kontakt 4 narożników).
void boxRestsStable() {
    PhysicsWorld w;
    addGroundBox(w);
    BodyDesc d;
    d.shape = Shape::box({0.5f, 0.5f, 0.5f});
    d.position = {0.0f, 0.55f, 0.0f};
    d.mass = 10.0f;
    const BodyId id = w.createBody(d);
    simulate(w, 3.0f);
    const RigidBody& b = w.body(id);
    check(std::abs(b.position.y - 0.5f) < 0.05f, "pudło stoi na podłodze");
    check(std::abs(b.orientation.w) > 0.999f, "pudło się nie przewraca");
}

// Wieża z 3 skrzyń nie rozjeżdża się - test solvera (impulsy sumowane, wiele kontaktów).
void boxStackHolds() {
    PhysicsWorld w;
    addGroundBox(w);
    BodyId ids[3];
    for (int i = 0; i < 3; ++i) {
        BodyDesc d;
        d.shape = Shape::box({0.5f, 0.5f, 0.5f});
        d.position = {0.0f, 0.5f + 1.02f * static_cast<float>(i), 0.0f};
        d.mass = 5.0f;
        ids[i] = w.createBody(d);
    }
    simulate(w, 5.0f);
    const RigidBody& top = w.body(ids[2]);
    check(std::abs(top.position.x) < 0.1f && std::abs(top.position.z) < 0.1f, "wieża skrzyń stoi pionowo");
    check(std::abs(top.position.y - 2.5f) < 0.15f, "górna skrzynia na wysokości 2,5");
}

// Sprężysta kula odbija się od ziemi wysoko, niesprężysta prawie wcale.
void restitutionBounce() {
    auto maxBounce = [](float restitution) {
        PhysicsWorld w;
        addGroundBox(w);
        BodyDesc d;
        d.shape = Shape::sphere(0.5f);
        d.position = {0.0f, 5.5f, 0.0f};
        d.restitution = restitution;
        d.linearDamping = 0.0f;
        const BodyId id = w.createBody(d);
        float maxY = 0.0f;
        bool fell = false;
        for (int i = 0; i < 240; ++i) {
            w.step(PhysicsWorld::kFixedStep);
            const float y = w.body(id).position.y;
            if (y < 0.7f) fell = true;
            if (fell) maxY = std::max(maxY, y);
        }
        return maxY;
    };
    const float bouncy = maxBounce(0.8f);
    const float dead = maxBounce(0.0f);
    check(bouncy > 2.5f, "kula sprężysta odbija się wysoko");
    check(dead < 0.8f, "kula niesprężysta nie odbija się");
}

// Tarcie: pudło pchnięte po ziemi zwalnia i staje; bez tarcia jedzie dalej.
void frictionStopsSliding() {
    auto slide = [](float friction) {
        PhysicsWorld w;
        const BodyId ground = addGroundBox(w);
        w.body(ground).friction = friction;
        BodyDesc d;
        d.shape = Shape::box({0.5f, 0.5f, 0.5f});
        d.position = {-20.0f, 0.5f, 0.0f};
        d.linearVelocity = {6.0f, 0.0f, 0.0f};
        d.friction = friction;
        d.linearDamping = 0.0f;
        const BodyId id = w.createBody(d);
        simulate(w, 3.0f);
        return w.body(id).position.x + 20.0f;
    };
    const float withFriction = slide(0.8f);
    const float noFriction = slide(0.0f);
    // v^2 / (2 mu g) = 36 / (2 * 0,8 * 9,81) ~ 2,3
    check(withFriction > 1.5f && withFriction < 3.5f, "tarcie zatrzymuje pudło na ~2,3 j.");
    check(noFriction > 15.0f, "bez tarcia pudło jedzie dalej");
}

// Zderzenie czołowe równych kul (sprężyste): wymieniają się prędkościami (zachowanie pędu).
void headOnCollision() {
    PhysicsWorld w;
    w.setGravity({0.0f, 0.0f, 0.0f});
    BodyDesc d;
    d.shape = Shape::sphere(0.5f);
    d.restitution = 1.0f;
    d.linearDamping = 0.0f;
    d.canSleep = false;
    d.position = {-3.0f, 0.0f, 0.0f};
    d.linearVelocity = {4.0f, 0.0f, 0.0f};
    const BodyId a = w.createBody(d);
    d.position = {3.0f, 0.0f, 0.0f};
    d.linearVelocity = {0.0f, 0.0f, 0.0f};
    const BodyId b = w.createBody(d);
    bool hitEvent = false;
    for (int i = 0; i < 120; ++i) {
        w.step(PhysicsWorld::kFixedStep);
        for (const ContactEvent& e : w.contactEvents()) hitEvent |= (e.impulse > 3.5f);
    }
    const float va = w.body(a).linearVelocity.x, vb = w.body(b).linearVelocity.x;
    check(std::abs(va + vb - 4.0f) < 0.05f, "pęd zachowany w zderzeniu");
    check(va < 0.5f && vb > 3.5f, "kula uderzająca przekazuje prędkość");
    check(hitEvent, "zdarzenie zderzenia z prędkością uderzenia ~4");
}

// Promienie: trafienie pudła (odległość, normalna) i terenu.
void raycasts() {
    PhysicsWorld w;
    w.setTerrain([](float x, float) { return 0.1f * x; });
    BodyDesc d;
    d.type = BodyType::Static;
    d.shape = Shape::box({1.0f, 1.0f, 1.0f});
    d.position = {0.0f, 5.0f, 0.0f};
    const BodyId box = w.createBody(d);
    const RaycastHit h = w.raycast({-10.0f, 5.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, 100.0f);
    check(h.hit && h.body == box && std::abs(h.distance - 9.0f) < 0.01f, "promień trafia pudło w odl. 9");
    check(h.hit && h.normal.x < -0.99f, "normalna trafienia skierowana do promienia");
    const RaycastHit t = w.raycast({20.0f, 50.0f, 3.0f}, {0.0f, -1.0f, 0.0f}, 100.0f);
    check(t.hit && t.body == kTerrainBody && std::abs(t.point.y - 2.0f) < 0.02f, "promień trafia pochyły teren");
    const RaycastHit miss = w.raycast({0.0f, 50.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 100.0f);
    check(!miss.hit, "promień w niebo nic nie trafia");
    // Krótki promień, którego koniec wypada między krokami marszu po terenie (0,25 - 0,5 - 0,75 przy długości 0,78):
    // teren 0,76 pod startem musi zostać trafiony (koło auta gubiło przez to kontakt z ziemią).
    PhysicsWorld flat;
    flat.setTerrain([](float, float) { return 0.0f; });
    const RaycastHit wheel = flat.raycast({0.0f, 0.76f, 0.0f}, {0.0f, -1.0f, 0.0f}, 0.78f);
    check(wheel.hit && std::abs(wheel.distance - 0.76f) < 0.001f, "krótki promień trafia teren w końcówce zasięgu");
}

// Postać (kapsuła z blokadą obrotu) na zboczu: nie przewraca się i stoi na powierzchni.
void lockedCapsuleOnSlope() {
    PhysicsWorld w;
    w.setTerrain([](float x, float) { return 0.3f * x; });
    BodyDesc d;
    d.shape = Shape::capsule(0.4f, 0.5f);
    d.position = {0.0f, 3.0f, 0.0f};
    d.lockRotation = true;
    d.friction = 1.0f;
    const BodyId id = w.createBody(d);
    simulate(w, 3.0f);
    const RigidBody& b = w.body(id);
    check(std::abs(b.orientation.w) > 0.9999f, "kapsuła z blokadą obrotu stoi pionowo");
    const float ground = 0.3f * b.position.x;
    check(b.position.y > ground + 0.5f && b.position.y < ground + 1.3f, "kapsuła stoi na zboczu");
    check(b.onGround, "kapsuła wie, że stoi na ziemi");
}

// Kąty Eulera z kwaternionu odtwarzają ten sam obrót co macierz silnika (Rz * Ry * Rx).
void eulerRoundTrip() {
    const Vec3 angles[] = {{0.3f, -0.7f, 1.1f}, {-1.2f, 0.4f, -2.5f}, {0.0f, 1.2f, 0.0f}, {2.8f, -0.1f, 0.6f}};
    bool ok = true;
    for (const Vec3& a : angles) {
        const Quaternion q = multiply(quaternionFromAxisAngle({0, 0, 1}, a.z),
                                      multiply(quaternionFromAxisAngle({0, 1, 0}, a.y),
                                               quaternionFromAxisAngle({1, 0, 0}, a.x)));
        const Vec3 e = quaternionToEuler(q);
        const Quaternion q2 = multiply(quaternionFromAxisAngle({0, 0, 1}, e.z),
                                       multiply(quaternionFromAxisAngle({0, 1, 0}, e.y),
                                                quaternionFromAxisAngle({1, 0, 0}, e.x)));
        const Vec3 probe{0.3f, 0.5f, -0.8f};
        const Vec3 r1 = rotateVector(q, probe), r2 = rotateVector(q2, probe);
        if (std::abs(r1.x - r2.x) + std::abs(r1.y - r2.y) + std::abs(r1.z - r2.z) > 1e-3f) ok = false;
        // Ta sama kolejność co macierz silnika (rotationZ * rotationY * rotationX).
        const Matrix4 m = multiply(rotationZ(e.z), multiply(rotationY(e.y), rotationX(e.x)));
        const Vec3 r3{m.values[0] * probe.x + m.values[4] * probe.y + m.values[8] * probe.z,
                      m.values[1] * probe.x + m.values[5] * probe.y + m.values[9] * probe.z,
                      m.values[2] * probe.x + m.values[6] * probe.y + m.values[10] * probe.z};
        if (std::abs(r1.x - r3.x) + std::abs(r1.y - r3.y) + std::abs(r1.z - r3.z) > 1e-3f) ok = false;
    }
    check(ok, "quaternionToEuler zgodny z macierzą Rz*Ry*Rx silnika");
}

// Uderzenie w róg pudła rozkręca je (impuls w punkcie), w środek - nie.
void impulseAtPointSpins() {
    PhysicsWorld w;
    w.setGravity({0.0f, 0.0f, 0.0f});
    BodyDesc d;
    d.shape = Shape::box({0.5f, 0.5f, 0.5f});
    const BodyId id = w.createBody(d);
    w.applyImpulseAt(id, {0.0f, 0.0f, 1.0f}, {0.5f, 0.0f, 0.0f});
    check(std::abs(w.body(id).angularVelocity.y) > 0.5f, "impuls poza środkiem obraca ciało");
    const std::vector<BodyId> near = w.overlapSphere({0.0f, 0.0f, 1.2f}, 0.8f);
    check(near.size() == 1 && near[0] == id, "overlapSphere znajduje pudło");
}
// Kapsuła postaci (jednostki gry RPG: g = 44) pchnięta w ramiona przewraca się i leży.
void capsuleTopples() {
    PhysicsWorld w;
    w.setGravity({0.0f, -44.0f, 0.0f});
    w.setTerrain([](float, float) { return 0.0f; });
    BodyDesc d;
    d.shape = Shape::capsule(1.8f, 2.2f);
    d.position = {0.0f, 4.0f, 0.0f};
    d.mass = 35.0f;
    d.friction = 0.9f;
    d.restitution = 0.0f;
    d.angularDamping = 2.0f;
    const BodyId id = w.createBody(d);
    w.applyImpulseAt(id, {13.0f * 35.0f, 0.0f, 0.0f}, {0.0f, 6.2f, 0.0f});
    float lyingAt = -1.0f;
    for (int i = 0; i < 240; ++i) {
        w.step(PhysicsWorld::kFixedStep);
        const Vec3 up = rotateVector(w.body(id).orientation, {0.0f, 1.0f, 0.0f});
        if (lyingAt < 0.0f && std::abs(up.y) < 0.2f) lyingAt = static_cast<float>(i) * PhysicsWorld::kFixedStep;
    }
    const RigidBody& b = w.body(id);
    std::printf("  przewrócenie po %.2f s, środek y=%.2f, x=%.2f\n", lyingAt, b.position.y, b.position.x);
    check(lyingAt > 0.0f && lyingAt < 1.5f, "kapsuła pchnięta w ramiona przewraca się w ciągu 1,5 s");
    check(std::abs(b.position.y - 1.8f) < 0.2f, "przewrócona kapsuła leży na boku");
}
// Prosty człowiek ~8 j. wzrostu (jak postać w RPG): miednica, tułów, głowa, ręce i nogi.
RagdollTemplate humanTemplate() {
    RagdollTemplate t;
    auto add = [&](const char* name, int parent, Vec3 a, Vec3 b, float r, float mass, float swing) {
        t.parts.push_back({name, parent, a, b, r, mass, swing});
        return static_cast<int>(t.parts.size()) - 1;
    };
    const int pelvis = add("pelvis", -1, {0, 4.0f, 0}, {0, 4.8f, 0}, 0.7f, 0.15f, 1.0f);
    const int chest = add("chest", pelvis, {0, 4.8f, 0}, {0, 6.6f, 0}, 0.8f, 0.25f, 0.5f);
    add("head", chest, {0, 6.6f, 0}, {0, 7.6f, 0}, 0.6f, 0.08f, 0.6f);
    for (float side : {-1.0f, 1.0f}) {
        const int arm = add("arm", chest, {side * 1.0f, 6.4f, 0}, {side * 1.2f, 5.0f, 0}, 0.3f, 0.04f, 1.4f);
        add("forearm", arm, {side * 1.2f, 5.0f, 0}, {side * 1.3f, 3.7f, 0}, 0.25f, 0.03f, 1.3f);
        const int thigh = add("thigh", pelvis, {side * 0.5f, 4.0f, 0}, {side * 0.5f, 2.1f, 0}, 0.4f, 0.1f, 1.2f);
        add("shin", thigh, {side * 0.5f, 2.1f, 0}, {side * 0.5f, 0.3f, 0}, 0.3f, 0.07f, 1.3f);
    }
    return t;
}

// Ragdoll pchnięty w pierś upada, leży na ziemi, części zostają złączone i całość zasypia.
void ragdollFallsAndRests() {
    PhysicsWorld w;
    w.setGravity({0.0f, -44.0f, 0.0f});
    w.setTerrain([](float, float) { return 0.0f; });
    w.sleepLinearSpeed = 0.6f;
    w.sleepAngularSpeed = 0.4f;
    RagdollOptions o;
    Ragdoll r = spawnRagdoll(w, humanTemplate(), {0.0f, 0.0f, 0.0f}, 0.7f, 1.0f, o);
    w.applyImpulse(r.bodies[1], {300.0f, 0.0f, 0.0f});
    float maxError = 0.0f;
    bool allAsleep = false;
    float sleptAt = -1.0f;
    for (int i = 0; i < 60 * 8; ++i) {
        w.step(PhysicsWorld::kFixedStep);
        for (JointId j : r.joints) maxError = std::max(maxError, w.jointError(j));
        allAsleep = true;
        for (BodyId b : r.bodies) allAsleep &= w.body(b).sleeping;
        if (allAsleep && sleptAt < 0.0f) sleptAt = static_cast<float>(i) * PhysicsWorld::kFixedStep;
    }
    float maxY = 0.0f, minY = 100.0f;
    for (BodyId b : r.bodies) {
        maxY = std::max(maxY, w.body(b).position.y);
        minY = std::min(minY, w.body(b).position.y);
    }
    std::printf("  ragdoll: najwyżej %.2f, najniżej %.2f, rozjechanie przegubów %.3f, zasnął po %.2f s\n", maxY, minY, maxError, sleptAt);
    check(maxY < 1.6f, "ragdoll leży na ziemi");
    check(minY > 0.0f, "ragdoll nie zapada się pod teren");
    check(maxError < 0.35f, "przeguby ragdolla trzymają części razem");
    check(allAsleep, "ragdoll w spoczynku zasypia cały");
    // Uderzenie w uśpioną nogę budzi cały ragdoll (przeguby przenoszą budzenie).
    w.applyImpulse(r.bodies[10], {0.0f, 50.0f, 0.0f});
    w.step(PhysicsWorld::kFixedStep);
    bool allAwake = true;
    for (BodyId b : r.bodies) allAwake &= !w.body(b).sleeping;
    check(allAwake, "impuls w jedną część budzi cały ragdoll");
    destroyRagdoll(w, r);
    check(w.bodyCount() == 0 && r.bodies.empty(), "destroyRagdoll usuwa ciała i przeguby");
}

// --- Rzut kształtu ---
void shapeCasts() {
    PhysicsWorld w;
    w.setTerrain([](float, float) { return 0.0f; });
    BodyDesc d;
    d.type = BodyType::Static;
    d.shape = Shape::box({1.0f, 1.0f, 1.0f});
    d.position = {0.0f, 3.0f, 0.0f};
    const BodyId box = w.createBody(d);
    const ShapeCastHit s = w.sphereCast({-10.0f, 3.0f, 0.0f}, 0.5f, {20.0f, 0.0f, 0.0f});
    check(s.hit && s.body == box && std::abs(s.distance - 8.5f) < 0.02f && s.normal.x < -0.95f,
          "sphereCast: kula zatrzymuje się na ścianie pudła (8,5 j., normalna do kuli)");
    const Shape capsule = Shape::capsule(0.4f, 0.5f);
    const ShapeCastHit t = w.shapeCast(capsule, {5.0f, 5.0f, 0.0f}, {0, 0, 0, 1}, {0.0f, -10.0f, 0.0f});
    check(t.hit && t.body == kTerrainBody && std::abs(t.distance - 4.1f) < 0.02f && t.normal.y > 0.99f,
          "shapeCast: kapsuła spadająca na teren (dół kapsuły na wysokości 0)");
    const ShapeCastHit miss = w.sphereCast({-10.0f, 3.0f, 5.0f}, 0.5f, {20.0f, 0.0f, 0.0f}, ~0u, false);
    check(!miss.hit, "sphereCast obok pudła nic nie trafia");
    const ShapeCastHit out = w.sphereCast({0.0f, 3.0f, 1.2f}, 0.5f, {0.0f, 0.0f, 3.0f}, ~0u, false);
    check(!out.hit, "kształt w przeszkodzie może z niej wyjść (ruch od przeszkody nie jest blokowany)");
}

// --- Kontroler postaci ---
void characterController() {
    PhysicsWorld w;
    w.setTerrain([](float, float) { return 0.0f; });
    CharacterSettings cs;
    cs.radius = 0.4f;
    cs.halfHeight = 0.5f;
    const float standY = 0.9f + cs.skinWidth;   // środek kapsuły stojącej na ziemi
    BodyDesc wall;
    wall.type = BodyType::Static;
    wall.shape = Shape::box({0.5f, 3.0f, 10.0f});
    wall.position = {2.0f, 3.0f, 0.0f};
    w.createBody(wall);
    {   // Ślizg wzdłuż ściany: ruch po skosie w ścianę zamienia się w ruch wzdłuż niej.
        Vec3 p{0.0f, standY, 0.0f};
        for (int i = 0; i < 30; ++i) p = moveCharacter(w, cs, p, {0.1f, 0.0f, 0.1f}).position;
        std::printf("  ślizg: x=%.2f z=%.2f\n", p.x, p.z);
        check(p.x < 2.0f - 0.5f - 0.4f + 0.01f && p.x > 1.0f && p.z > 2.9f, "kontroler: ślizg wzdłuż ściany zamiast zatrzymania");
    }
    BodyDesc step = wall;
    step.shape = Shape::box({1.0f, 0.125f, 3.0f});
    step.position = {-4.0f, 0.125f, 0.0f};
    w.createBody(step);
    BodyDesc tall = step;
    tall.shape = Shape::box({1.0f, 0.5f, 3.0f});
    tall.position = {-4.0f, 0.5f, 8.0f};
    w.createBody(tall);
    {   // Niski stopień (0,25 < stepHeight 0,3) - postać na niego wchodzi.
        Vec3 p{-6.5f, standY, 0.0f};
        for (int i = 0; i < 25; ++i) p = moveCharacter(w, cs, p, {0.1f, -0.2f, 0.0f}).position;
        std::printf("  stopień 0,25: x=%.2f y=%.2f\n", p.x, p.y);
        check(p.x > -4.5f && std::abs(p.y - (standY + 0.25f)) < 0.05f, "kontroler: wchodzi na niski stopień");
    }
    {   // Schody (4 stopnie po 0,25 m) przy różnej liczbie klatek na sekundę - krótki krok na klatkę (144 FPS)
        // nie może przeszkadzać we wchodzeniu (kapsuła opiera się wtedy o krawędź stopnia, nie o jego górę).
        PhysicsWorld st;
        st.setTerrain([](float, float) { return 0.0f; });
        for (int i = 0; i < 4; ++i) {
            const float h = 0.25f * static_cast<float>(i + 1);
            BodyDesc d;
            d.type = BodyType::Static;
            d.shape = Shape::box({0.35f, h * 0.5f, 1.5f});
            d.position = {0.7f * static_cast<float>(i), h * 0.5f, 0.0f};
            st.createBody(d);
        }
        bool all = true;
        for (float fps : {30.0f, 75.0f, 144.0f}) {
            Vec3 p{-3.0f, standY, 0.0f};
            float vy = 0.0f;
            for (int i = 0; i < static_cast<int>(fps * 2.0f); ++i) {
                const float dt = 1.0f / fps;
                vy -= 9.81f * dt;
                const CharacterMove m = moveCharacter(st, cs, p, {3.0f * dt, vy * dt, 0.0f});
                p = m.position;
                if (m.onGround && vy < 0.0f) vy = 0.0f;
                if (p.x > 2.0f) break;
            }
            std::printf("  schody przy %.0f FPS: x=%.2f y=%.2f\n", fps, p.x, p.y);
            all &= p.y > standY + 0.9f;
        }
        check(all, "kontroler: wchodzi po schodach przy 30, 75 i 144 FPS");
    }
    {   // Ruchoma platforma: kontroler zwraca ciało podłoża i jego prędkość, a gra może nieść postać.
        PhysicsWorld mp;
        mp.setTerrain([](float, float) { return 0.0f; });
        BodyDesc plat;
        plat.type = BodyType::Kinematic;
        plat.shape = Shape::box({2.0f, 0.25f, 2.0f});
        plat.position = {0.0f, 1.0f, 0.0f};
        const BodyId platform = mp.createBody(plat);
        mp.setVelocity(platform, {1.5f, 0.0f, 0.0f});   // platformę przesuwa gra; prędkość jest dla kontaktu
        const float top = 1.25f;
        Vec3 p{0.0f, top + cs.halfHeight + cs.radius + cs.skinWidth, 0.0f};
        CharacterMove m = moveCharacter(mp, cs, p, {0.0f, -0.05f, 0.0f});
        std::printf("  platforma: podłoże=%d (platforma %d), prędkość %.2f\n", m.groundBody, platform, m.groundVelocity.x);
        check(m.onGround && m.groundBody == platform && std::abs(m.groundVelocity.x - 1.5f) < 0.01f,
              "kontroler: zwraca ruchomą platformę i jej prędkość jako podłoże");
        for (int i = 0; i < 60; ++i) {   // 1 s: platforma jedzie +X, postać jedzie razem z nią
            const float dt = 1.0f / 60.0f;
            plat.position.x += 1.5f * dt;
            mp.setTransform(platform, plat.position, {0, 0, 0, 1});
            mp.setVelocity(platform, {1.5f, 0.0f, 0.0f});
            m = moveCharacter(mp, cs, m.position, {m.groundVelocity.x * dt, -0.02f * dt, 0.0f});
        }
        std::printf("  platforma: po 1 s x=%.2f, na ziemi=%d\n", m.position.x, m.onGround ? 1 : 0);
        check(std::abs(m.position.x - 1.5f) < 0.15f && m.onGround, "kontroler: postać jedzie na ruchomej platformie");
    }
    {   // Wysoki stopień (1,0) - zatrzymuje.
        Vec3 p{-6.5f, standY, 8.0f};
        for (int i = 0; i < 25; ++i) p = moveCharacter(w, cs, p, {0.1f, -0.2f, 0.0f}).position;
        check(p.x < -5.0f + 0.01f - 0.4f + 0.05f && std::abs(p.y - standY) < 0.05f, "kontroler: wysoki stopień zatrzymuje");
    }
    {   // Grawitacja: spadek z wysoka i lądowanie na ziemi.
        Vec3 p{8.0f, 6.0f, 0.0f};
        float vy = 0.0f;
        bool landed = false;
        for (int i = 0; i < 120 && !landed; ++i) {
            vy -= 9.81f / 60.0f;
            const CharacterMove m = moveCharacter(w, cs, p, {0.0f, vy / 60.0f, 0.0f});
            p = m.position;
            landed = m.onGround;
        }
        check(landed && std::abs(p.y - standY) < 0.03f, "kontroler: spada i ląduje na ziemi");
    }
    {   // Wypchnięcie: postać wewnątrz ściany (np. po odrzucie) wychodzi z niej.
        const CharacterMove m = moveCharacter(w, cs, {1.7f, standY, 0.0f}, {});
        check(m.position.x < 1.1f + 0.02f, "kontroler: wypycha postać z przeszkody");
    }
    {   // Zbocza: łagodne (0,3) da się wejść, strome (2,0 = 63 st.) nie.
        PhysicsWorld gentle;
        gentle.setTerrain([](float x, float) { return 0.3f * x; });
        PhysicsWorld steep;
        steep.setTerrain([](float x, float) { return x > 0.0f ? 2.0f * x : 0.0f; });
        Vec3 a{-2.0f, -0.6f + standY + 0.1f, 0.0f}, b{-2.0f, standY, 0.0f};
        for (int i = 0; i < 60; ++i) {
            a = moveCharacter(gentle, cs, a, {0.1f, -0.2f, 0.0f}).position;
            b = moveCharacter(steep, cs, b, {0.1f, -0.2f, 0.0f}).position;
        }
        std::printf("  zbocza: łagodne x=%.2f, strome x=%.2f\n", a.x, b.x);
        check(a.x > 3.5f && std::abs(a.y - (0.3f * a.x + 0.9f)) < 0.3f, "kontroler: wchodzi na łagodne zbocze");
        check(b.x < 0.6f, "kontroler: strome zbocze jest ścianą");
    }
    {   // Tryb "tylko ściany" (wysokość ustala gra): ruch poziomy z poślizgiem, y bez zmian.
        CharacterSettings ws = cs;
        ws.wallsOnly = true;
        ws.includeTerrain = false;
        Vec3 p{0.0f, 2.0f, 0.0f};
        for (int i = 0; i < 30; ++i) p = moveCharacter(w, ws, p, {0.1f, 0.0f, 0.1f}).position;
        check(p.x < 1.12f && p.z > 2.9f && p.y == 2.0f, "kontroler: tryb tylko ściany - ślizg, wysokość bez zmian");
    }
}

// --- CCD: szybka kula i cienka ściana ---
void continuousCollision() {
    auto shoot = [](bool ccd) {
        PhysicsWorld w;
        w.setGravity({0.0f, 0.0f, 0.0f});
        w.continuousCollision = ccd;
        BodyDesc wall;
        wall.type = BodyType::Static;
        wall.shape = Shape::box({0.05f, 2.0f, 2.0f});
        w.createBody(wall);
        BodyDesc d;
        d.shape = Shape::sphere(0.1f);
        d.position = {-5.0f, 0.0f, 0.0f};
        d.linearVelocity = {300.0f, 0.0f, 0.0f};   // 5 j. na krok - dużo więcej niż grubość ściany
        d.linearDamping = 0.0f;
        d.restitution = 0.0f;
        const BodyId id = w.createBody(d);
        for (int i = 0; i < 30; ++i) w.step(PhysicsWorld::kFixedStep);
        return w.body(id).position.x;
    };
    const float without = shoot(false), with = shoot(true);
    std::printf("  CCD: bez x=%.2f, z x=%.2f\n", without, with);
    check(without > 1.0f, "bez CCD szybka kula przelatuje przez cienką ścianę");
    check(with < -0.1f, "CCD zatrzymuje szybką kulę na cienkiej ścianie");
}

// --- Ciepły start: wysoki stos przy małej liczbie iteracji ---
void warmStartStack() {
    constexpr int kBoxes = 5;
    auto stack = [](bool warm) {
        PhysicsWorld w;
        w.substeps = 1;   // bez podkroków - widać sam wpływ ciepłego startu
        w.solverIterations = 4;
        w.warmStarting = warm;
        BodyDesc g;
        g.type = BodyType::Static;
        g.shape = Shape::box({20.0f, 1.0f, 20.0f});
        g.position = {0.0f, -1.0f, 0.0f};
        w.createBody(g);
        BodyId top = -1;
        for (int i = 0; i < kBoxes; ++i) {
            BodyDesc d;
            d.shape = Shape::box({0.5f, 0.5f, 0.5f});
            d.position = {0.0f, 0.5f + 1.0f * static_cast<float>(i), 0.0f};
            d.mass = 5.0f;
            d.canSleep = false;
            top = w.createBody(d);
        }
        for (int i = 0; i < 60 * 5; ++i) w.step(PhysicsWorld::kFixedStep);
        const Vec3 p = w.body(top).position;
        return std::array<float, 3>{std::abs(p.y - (0.5f + kBoxes - 1)), std::hypot(p.x, p.z), static_cast<float>(w.warmStartedPoints())};
    };
    const auto cold = stack(false), warm = stack(true);
    std::printf("  stos %d skrzyń (4 iteracje): bez ciepłego startu zapadnięcie %.3f, z: %.3f, dryf %.3f (dopasowane punkty %.0f)\n",
                kBoxes, cold[0], warm[0], warm[1], warm[2]);
    check(warm[2] >= 4.0f * (kBoxes - 1), "ciepły start dopasowuje kontakty z poprzedniego kroku (4 punkty na parę)");
    check(warm[0] < 0.05f && warm[1] < 0.3f, "ciepły start: stos 5 skrzyń stoi przy 4 iteracjach");
    check(cold[0] > 1.0f, "bez ciepłego startu ten sam stos się wali (4 iteracje to za mało)");
}

// --- Punkty kontaktu skrzynia-skrzynia: 4 narożniki także przy lekkim przechyle ---
void boxContactPoints() {
    const Shape box = Shape::box({0.5f, 0.5f, 0.5f});
    Manifold m;
    collideShapes({&box, {0.0f, 0.5f, 0.0f}, {0, 0, 0, 1}}, {&box, {0.0f, 1.49f, 0.0f}, {0, 0, 0, 1}}, m);
    check(m.count == 4, "skrzynia na skrzyni: 4 punkty kontaktu (narożniki na krawędzi obcinania nie giną)");
    const Quaternion tilt = quaternionFromAxisAngle({1.0f, 0.0f, 0.0f}, 0.02f);
    collideShapes({&box, {0.0f, 0.5f, 0.0f}, {0, 0, 0, 1}}, {&box, {0.0f, 1.49f, 0.0f}, tilt}, m);
    check(m.count == 4, "lekko przechylona skrzynia nadal ma 4 punkty podparcia (obcinanie ścian)");
}

// --- Zgniatanie: ciało kinematyczne wciska skrzynię w ścianę ---
// Nieskończona masa z obu stron - problem bez rozwiązania. Skrzynia ma zostać przyciśnięta, a nie wystrzelona
// (ciepły start przenosił rosnący impuls z kroku na krok: w grze RPG goblin wciskał beczkę w namiot i ta
// "wybuchała" z prędkością setek m/s).
void kinematicCrush() {
    PhysicsWorld w;
    w.setTerrain([](float, float) { return 0.0f; });
    BodyDesc wall;
    wall.type = BodyType::Static;
    wall.shape = Shape::box({0.5f, 2.0f, 3.0f});
    wall.position = {2.0f, 2.0f, 0.0f};
    w.createBody(wall);
    BodyDesc crate;
    crate.shape = Shape::box({0.5f, 0.5f, 0.5f});
    crate.position = {1.0f, 0.5f, 0.0f};
    crate.mass = 10.0f;
    const BodyId box = w.createBody(crate);
    BodyDesc pusher;
    pusher.type = BodyType::Kinematic;
    pusher.shape = Shape::capsule(0.4f, 0.5f);
    pusher.position = {0.2f, 0.9f, 0.0f};
    const BodyId kin = w.createBody(pusher);
    float maxSpeed = 0.0f;
    for (int i = 0; i < 180; ++i) {
        // Postać "idzie" w skrzynię i dalej w ścianę (kod gry przesuwa ją, choć skrzynia nie ma dokąd uciec).
        const float x = std::min(0.2f + 0.02f * static_cast<float>(i), 0.6f);
        w.setTransform(kin, {x, 0.9f, 0.0f}, {0, 0, 0, 1});
        w.setVelocity(kin, {1.2f, 0.0f, 0.0f});
        w.step(PhysicsWorld::kFixedStep);
        maxSpeed = std::max(maxSpeed, length(w.body(box).linearVelocity) + length(w.body(box).angularVelocity));
    }
    std::printf("  zgniatanie: największa prędkość skrzyni %.2f\n", maxSpeed);
    check(maxSpeed < 15.0f, "zgniatanie przez ciało kinematyczne nie wystrzeliwuje skrzyni");
}

// --- Wyspy: stos zasypia razem i budzi się razem ---
void islands() {
    PhysicsWorld w;
    BodyDesc g;
    g.type = BodyType::Static;
    g.shape = Shape::box({20.0f, 1.0f, 20.0f});
    g.position = {0.0f, -1.0f, 0.0f};
    w.createBody(g);
    BodyId ids[3];
    for (int i = 0; i < 3; ++i) {
        BodyDesc d;
        d.shape = Shape::box({0.5f, 0.5f, 0.5f});
        d.position = {0.0f, 0.5f + 1.01f * static_cast<float>(i), 0.0f};
        ids[i] = w.createBody(d);
    }
    BodyDesc far;
    far.shape = Shape::sphere(0.5f);
    far.position = {8.0f, 0.5f, 0.0f};
    w.createBody(far);
    for (int i = 0; i < 20; ++i) w.step(PhysicsWorld::kFixedStep);   // skrzynie osiadają na sobie
    check(w.islandCount() == 2, "wyspy: stos skrzyń to jedna wyspa, samotna kula - druga");
    for (int i = 0; i < 60 * 3; ++i) w.step(PhysicsWorld::kFixedStep);
    check(w.body(ids[0]).sleeping && w.body(ids[1]).sleeping && w.body(ids[2]).sleeping && w.islandCount() == 0,
          "wyspy: cały stos zasypia");
    w.applyImpulse(ids[0], {0.0f, 0.0f, 3.0f});   // pchnięcie dolnej skrzyni
    for (int i = 0; i < 3; ++i) w.step(PhysicsWorld::kFixedStep);
    check(!w.body(ids[1]).sleeping && !w.body(ids[2]).sleeping, "wyspy: pchnięcie dolnej skrzyni budzi cały stos");
}

// --- Wyzwalacze ---
void triggers() {
    PhysicsWorld w;
    w.setTerrain([](float, float) { return 0.0f; });
    BodyDesc t;
    t.type = BodyType::Static;
    t.shape = Shape::box({2.0f, 1.0f, 2.0f});
    t.position = {0.0f, 4.0f, 0.0f};
    t.isTrigger = true;
    const BodyId zone = w.createBody(t);
    BodyDesc d;
    d.shape = Shape::sphere(0.3f);
    d.position = {0.0f, 8.0f, 0.0f};
    const BodyId ball = w.createBody(d);
    bool entered = false, left = false, inside = false;
    for (int i = 0; i < 180; ++i) {
        w.step(PhysicsWorld::kFixedStep);
        for (const TriggerEvent& e : w.triggerEvents()) {
            if (e.trigger == zone && e.other == ball) (e.entered ? entered : left) = true;
        }
        const auto in = w.triggerOverlaps(zone);
        inside |= std::find(in.begin(), in.end(), ball) != in.end();
    }
    check(entered && left && inside, "wyzwalacz zgłasza wejście i wyjście kuli");
    check(std::abs(w.body(ball).position.y - 0.3f) < 0.05f, "wyzwalacz nie zatrzymuje ciała (kula spada na ziemię)");
    // Śpiące ciało w strefie nadal w niej jest (brak fałszywego "wyjścia").
    BodyDesc ground = t;
    ground.position = {10.0f, 0.5f, 0.0f};
    const BodyId zone2 = w.createBody(ground);
    BodyDesc box;
    box.shape = Shape::box({0.3f, 0.3f, 0.3f});
    box.position = {10.0f, 0.3f, 0.0f};
    const BodyId crate = w.createBody(box);
    for (int i = 0; i < 120; ++i) w.step(PhysicsWorld::kFixedStep);
    const auto in = w.triggerOverlaps(zone2);
    check(w.body(crate).sleeping && std::find(in.begin(), in.end(), crate) != in.end(), "uśpione ciało zostaje w wyzwalaczu");
    check(!w.raycast({10.0f, 5.0f, 0.0f}, {0, -1, 0}, 10.0f, ~0u, false).hit || w.raycast({10.0f, 5.0f, 0.0f}, {0, -1, 0}, 10.0f, ~0u, false).body == crate,
          "promień przechodzi przez wyzwalacz");
}

// --- Woda: wypór, prostowanie, tonięcie, nurt ---
void buoyancy() {
    auto pool = [](float crateMass, const Quaternion& q, const Vec3& current, Vec3 half = {0.5f, 0.5f, 0.5f}) {
        PhysicsWorld w;
        w.setTerrain([](float, float) { return -10.0f; });
        WaterVolume water;
        water.level = 0.0f;
        water.current = current;
        w.addWater(water);
        BodyDesc d;
        d.shape = Shape::box(half);   // sześcian 1 x 1 x 1: objętość 1 - gęstość = masa
        d.mass = crateMass;
        d.position = {0.0f, 1.0f, 0.0f};
        d.orientation = q;
        const BodyId id = w.createBody(d);
        for (int i = 0; i < 60 * 8; ++i) w.step(PhysicsWorld::kFixedStep);
        return w.body(id);
    };
    const RigidBody light = pool(0.5f, {0, 0, 0, 1}, {});
    const RigidBody heavy = pool(2.0f, {0, 0, 0, 1}, {});
    std::printf("  woda: lekka skrzynia y=%.2f, ciężka y=%.2f\n", light.position.y, heavy.position.y);
    check(std::abs(light.position.y) < 0.1f, "skrzynia o gęstości 0,5 pływa zanurzona do połowy");
    check(heavy.position.y < -9.0f, "skrzynia o gęstości 2 tonie");
    // Deska (szeroka i płaska) przechylona o 35 st. prostuje się: wypór działa w środku zanurzonej części,
    // a ta przesuwa się w stronę zanurzonego brzegu - moment obrotowy kładzie deskę płasko. (Sześcian o
    // gęstości 0,5 płasko NIE pływa - stabilnie układa się krawędzią do góry, i tak też robi w symulacji.)
    const RigidBody tilted = pool(0.4f * 0.5f, quaternionFromAxisAngle({0.0f, 0.0f, 1.0f}, 0.6f), {}, {1.0f, 0.1f, 1.0f});
    const Vec3 up = rotateVector(tilted.orientation, {0.0f, 1.0f, 0.0f});
    check(std::abs(up.y) > 0.98f, "przechylona deska prostuje się na wodzie (moment wyporu)");
    const RigidBody drifting = pool(0.5f, {0, 0, 0, 1}, {1.0f, 0.0f, 0.0f});
    check(drifting.position.x > 3.0f, "nurt niesie pływającą skrzynię");
}

// Analityczne zanurzenie: kula i pudło mają dokładną część objętości pod płaszczyzną wody (bez
// skoków próbkowania). Płaszczyzna przez środek bryły centralnie symetrycznej zawsze dzieli ją na pół.
void analyticBuoyancy() {
    PhysicsWorld w;
    w.setGravity({0.0f, 0.0f, 0.0f});
    WaterVolume water;
    water.level = 0.0f;
    water.min = {-10.0f, -10.0f, -10.0f};
    water.max = {10.0f, 0.0f, 10.0f};
    w.addWater(water);
    BodyDesc sphere;
    sphere.shape = Shape::sphere(0.5f);
    sphere.position = {0.0f, 0.0f, 0.0f};
    const BodyId ball = w.createBody(sphere);
    std::printf("  zanurzenie kuli: %.4f (środek na poziomie wody)\n", w.submergedFraction(ball));
    check(std::abs(w.submergedFraction(ball) - 0.5f) < 1e-4f, "wypór analityczny: kula do połowy zanurzona ma dokładnie 0,5");
    w.setTransform(ball, {0.0f, -2.0f, 0.0f}, {0, 0, 0, 1});
    check(w.submergedFraction(ball) > 0.9999f, "wypór analityczny: kula cała pod wodą ma 1,0");
    w.setTransform(ball, {0.0f, 2.0f, 0.0f}, {0, 0, 0, 1});
    check(w.submergedFraction(ball) < 1e-6f, "wypór analityczny: kula nad wodą ma 0,0");

    BodyDesc box;
    box.shape = Shape::box({0.5f, 0.5f, 0.5f});
    box.position = {3.0f, 0.0f, 0.0f};
    box.orientation = quaternionFromAxisAngle(normalize(Vec3{0.3f, 0.5f, 0.8f}), 0.7f);
    const BodyId tilted = w.createBody(box);
    std::printf("  zanurzenie przechylonego pudła: %.4f\n", w.submergedFraction(tilted));
    check(std::abs(w.submergedFraction(tilted) - 0.5f) < 2e-3f,
          "wypór analityczny: płaszczyzna przez środek przechylonego pudła dzieli je na pół");
    w.setTransform(tilted, {3.0f, -1.0f, 0.0f}, {0, 0, 0, 1});
    check(w.submergedFraction(tilted) > 0.9999f, "wypór analityczny: pudło całe pod wodą ma 1,0");
}

// --- Zawias, suwak, pręt, lina, sprężyna ---
void jointTypes() {
    auto staticAnchor = [](PhysicsWorld& w, const Vec3& p) {
        BodyDesc a;
        a.type = BodyType::Static;
        a.shape = Shape::box({0.1f, 0.1f, 0.1f});
        a.position = p;
        return w.createBody(a);
    };
    {   // Drzwi: pudło na zawiasie pionowym przy krawędzi. Pchnięte - obracają się tylko wokół osi.
        PhysicsWorld w;
        w.setGravity({0.0f, -9.81f, 0.0f});
        const BodyId post = staticAnchor(w, {0.0f, 1.0f, 0.0f});
        BodyDesc d;
        d.shape = Shape::box({0.5f, 1.0f, 0.05f});
        d.position = {0.5f, 1.0f, 0.0f};
        const BodyId door = w.createBody(d);
        JointDesc j;
        j.type = JointType::Hinge;
        j.a = post;
        j.b = door;
        j.anchor = {0.0f, 1.0f, 0.0f};
        j.axis = {0.0f, 1.0f, 0.0f};
        j.enableLimit = true;
        j.lower = -1.2f;
        j.upper = 1.2f;
        const JointId hinge = w.createJoint(j);
        w.applyImpulseAt(door, {0.0f, 0.0f, 4.0f}, {1.0f, 1.0f, 0.0f});
        float maxAngle = 0.0f, maxErr = 0.0f;
        for (int i = 0; i < 120; ++i) {
            w.step(PhysicsWorld::kFixedStep);
            maxAngle = std::max(maxAngle, std::abs(w.jointPosition(hinge)));
            maxErr = std::max(maxErr, w.jointError(hinge));
        }
        const Vec3 up = rotateVector(w.body(door).orientation, {0.0f, 1.0f, 0.0f});
        std::printf("  zawias: największy kąt %.2f, rozjechanie %.3f, oś drzwi y=%.3f\n", maxAngle, maxErr, up.y);
        check(up.y > 0.995f && maxErr < 0.05f, "zawias: drzwi obracają się tylko wokół osi (nie opadają mimo grawitacji)");
        check(maxAngle > 0.8f && maxAngle < 1.3f, "zawias: limit kąta zatrzymuje drzwi przy 1,2 rad");
        w.setJointMotor(hinge, true, -1.0f, 50.0f);
        for (int i = 0; i < 60; ++i) w.step(PhysicsWorld::kFixedStep);
        const float a0 = w.jointPosition(hinge);
        for (int i = 0; i < 30; ++i) w.step(PhysicsWorld::kFixedStep);
        const float speed = (w.jointPosition(hinge) - a0) * 2.0f;
        check(std::abs(speed + 1.0f) < 0.1f || w.jointPosition(hinge) < -1.1f, "zawias: silnik obraca drzwi z zadaną prędkością");
    }
    {   // Winda: skrzynia na suwaku pionowym z limitem [-2, 0] - opada do -2 i staje; silnik ją podnosi.
        PhysicsWorld w;
        const BodyId base = staticAnchor(w, {0.0f, 5.0f, 0.0f});
        BodyDesc d;
        d.shape = Shape::box({0.5f, 0.2f, 0.5f});
        d.position = {0.0f, 5.0f, 0.0f};
        d.mass = 5.0f;
        const BodyId cab = w.createBody(d);
        JointDesc j;
        j.type = JointType::Slider;
        j.a = base;
        j.b = cab;
        j.anchor = {0.0f, 5.0f, 0.0f};
        j.axis = {0.0f, 1.0f, 0.0f};
        j.enableLimit = true;
        j.lower = -2.0f;
        j.upper = 0.0f;
        const JointId slider = w.createJoint(j);
        w.applyImpulseAt(cab, {3.0f, 0.0f, 2.0f}, {0.5f, 5.0f, 0.0f});   // pchnięcie w bok i skrętne
        for (int i = 0; i < 120; ++i) w.step(PhysicsWorld::kFixedStep);
        const Vec3 p = w.body(cab).position;
        std::printf("  suwak: y=%.2f x=%.3f z=%.3f obrót w=%.4f\n", p.y, p.x, p.z, w.body(cab).orientation.w);
        check(std::abs(p.y - 3.0f) < 0.05f && std::hypot(p.x, p.z) < 0.05f && w.body(cab).orientation.w > 0.999f,
              "suwak: ruch tylko wzdłuż osi, bez obrotu, zatrzymany limitem");
        w.setJointMotor(slider, true, 1.0f, 500.0f);
        for (int i = 0; i < 60; ++i) w.step(PhysicsWorld::kFixedStep);
        check(w.jointPosition(slider) > -1.1f, "suwak: silnik podnosi windę");
    }
    {   // Pręt (wahadło), lina i sprężyna.
        PhysicsWorld w;
        const BodyId top = staticAnchor(w, {0.0f, 10.0f, 0.0f});
        auto hang = [&](const Vec3& start, bool rope, float freq) {
            BodyDesc d;
            d.shape = Shape::sphere(0.2f);
            d.position = start;
            d.mass = 2.0f;
            d.linearDamping = 0.0f;
            const BodyId ball = w.createBody(d);
            JointDesc j;
            j.type = JointType::Distance;
            j.a = top;
            j.b = ball;
            j.anchor = {0.0f, 10.0f, 0.0f};
            j.anchorB = start;
            j.length = 3.0f;
            j.rope = rope;
            j.frequencyHz = freq;
            j.dampingRatio = 0.7f;
            return std::pair{ball, w.createJoint(j)};
        };
        const auto rod = hang({3.0f, 10.0f, 0.0f}, false, 0.0f);       // poziomo - spadnie po łuku
        const auto rope = hang({0.0f, 9.0f, 3.0f}, true, 0.0f);        // lina luźna (1 m od zaczepu) - najpierw swobodny spadek
        const auto spring = hang({0.0f, 7.0f, -3.0f}, false, 1.0f);    // sprężyna 1 Hz
        float rodErr = 0.0f, ropeMax = 0.0f;
        for (int i = 0; i < 60 * 6; ++i) {
            w.step(PhysicsWorld::kFixedStep);
            rodErr = std::max(rodErr, std::abs(w.jointPosition(rod.second) - 3.0f));
            ropeMax = std::max(ropeMax, w.jointPosition(rope.second));
        }
        const float springLen = w.jointPosition(spring.second);
        const float expected = 3.0f + 9.81f / std::pow(2.0f * 3.14159265f, 2.0f);   // k = m w^2 -> wydłużenie g / w^2
        std::printf("  pręt: rozjechanie %.3f; lina: najdłużej %.2f; sprężyna: %.2f (oczekiwana %.2f)\n", rodErr, ropeMax, springLen, expected);
        check(rodErr < 0.08f, "pręt: wahadło trzyma długość 3 m");
        check(ropeMax < 3.1f && w.jointPosition(rope.second) > 2.9f, "lina: luźna nie działa, napięta trzyma 3 m");
        check(std::abs(springLen - expected) < 0.05f, "sprężyna: w spoczynku wydłużenie g / w^2 (1 Hz)");
    }
}

// --- Drzewo AABB: zapytania zgodne z przeglądaniem wszystkiego, balans, przesuwanie i usuwanie ---
// Drzewo AABB jako faza szeroka świata: dużo ciał (wiele śpiących), ciało przestawione ręcznie
// (setTransform) jest od razu widoczne dla zapytań, usunięte - znika z drzewa.
void broadphaseTree() {
    PhysicsWorld w;
    addGroundBox(w);
    // 20 x 20 skrzyń w rozstawie 2 m - leżą, szybko zasypiają.
    for (int x = 0; x < 20; ++x) {
        for (int z = 0; z < 20; ++z) {
            BodyDesc d;
            d.shape = Shape::box({0.4f, 0.4f, 0.4f});
            d.position = {-19.0f + 2.0f * x, 0.4f, -19.0f + 2.0f * z};
            w.createBody(d);
        }
    }
    // Kilka kul spada na skrzynie - budzą tylko sąsiadów.
    std::vector<BodyId> balls;
    for (int i = 0; i < 10; ++i) {
        BodyDesc d;
        d.shape = Shape::sphere(0.3f);
        d.position = {-19.0f + 4.0f * i, 3.0f, -19.0f + 4.0f * i};
        balls.push_back(w.createBody(d));
    }
    simulate(w, 1.0f);
    const auto t0 = std::chrono::steady_clock::now();
    simulate(w, 2.0f);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 120.0;
    std::printf("  faza szeroka: %d ciał, wysokość drzewa %d, %.3f ms na krok\n", w.bodyCount(),
                w.broadphaseTree().height(), ms);
    bool settled = true;
    for (BodyId b : balls) settled = settled && w.body(b).position.y > 0.5f && w.body(b).position.y < 1.2f;
    check(settled, "drzewo AABB w świecie: kule leżą na skrzyniach (nic nie przeleciało)");
    check(w.broadphaseTree().leafCount() == w.bodyCount(), "drzewo AABB w świecie: liść na każde ciało");

    // Statyczna przeszkoda przestawiona ręcznie - promień trafia ją w nowym miejscu.
    BodyDesc wall;
    wall.type = BodyType::Static;
    wall.shape = Shape::box({1.0f, 1.0f, 1.0f});
    wall.position = {0.0f, 10.0f, 0.0f};
    const BodyId wallId = w.createBody(wall);
    w.setTransform(wallId, {100.0f, 10.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f});
    const RaycastHit moved = w.raycast({90.0f, 10.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, 20.0f);
    const RaycastHit old = w.raycast({-10.0f, 10.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, 20.0f);
    check(moved.hit && moved.body == wallId && !old.hit, "drzewo AABB w świecie: setTransform przenosi liść");
    w.destroyBody(wallId);
    check(!w.raycast({90.0f, 10.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, 20.0f).hit, "drzewo AABB w świecie: usunięte ciało znika");
}

// Domino z usypianiem: rząd kostek zasypia, a popchnięcie pierwszej przewraca wszystkie - przewracająca się
// kostka musi obudzić śpiącą następną (dawniej 12_physics wyłączał sen domina, bo łańcuch stawał w połowie).
void sleepingDomino() {
    PhysicsWorld w;
    addGroundBox(w);
    std::vector<BodyId> row;
    for (int i = 0; i < 20; ++i) {
        BodyDesc d;
        d.shape = Shape::box({0.12f, 0.6f, 0.4f});
        d.position = {-6.0f + 0.6f * static_cast<float>(i), 0.61f, 0.0f};
        d.mass = 0.55f;
        d.friction = 0.75f;
        d.restitution = 0.0f;
        row.push_back(w.createBody(d));
    }
    simulate(w, 3.0f);
    int asleep = 0;
    for (BodyId id : row) asleep += w.body(id).sleeping ? 1 : 0;
    check(asleep == static_cast<int>(row.size()), "domino: wszystkie kostki zasypiają");
    const RigidBody& first = w.body(row[0]);
    w.applyImpulseAt(row[0], {0.5f, 0.0f, 0.0f}, first.position + Vec3{0.0f, 0.5f, 0.0f});   // słabe popchnięcie
    simulate(w, 10.0f);
    int fallen = 0;
    for (BodyId id : row) fallen += rotateVector(w.body(id).orientation, {0.0f, 1.0f, 0.0f}).y < 0.7f ? 1 : 0;
    std::printf("       domino: śpi przed popchnięciem %d, przewróconych %d z %zu\n", asleep, fallen, row.size());
    check(fallen == static_cast<int>(row.size()), "domino: fala budzi śpiące kostki i przewraca cały rząd");
}

// Wysoka wieża (8 skrzyń) przy domyślnych ustawieniach: stoi pionowo i zasypia. Przy jednym kroku
// 1/60 s i 10 iteracjach chwiała się i po kilku sekundach przewracała sama z siebie.
void tallTower() {
    PhysicsWorld w;
    addGroundBox(w);
    BodyId top = kInvalidBody;
    for (int i = 0; i < 8; ++i) {
        BodyDesc d;
        d.mass = 2.0f;
        d.shape = Shape::box({0.4f, 0.4f, 0.4f});
        d.position = {0.0f, 0.4f + i * 0.8f, 0.0f};
        top = w.createBody(d);
    }
    simulate(w, 10.0f);
    const RigidBody& b = w.body(top);
    std::printf("  wieża 8 skrzyń po 10 s: góra x=%.3f y=%.3f z=%.3f\n", b.position.x, b.position.y, b.position.z);
    check(std::hypot(b.position.x, b.position.z) < 0.05f && b.position.y > 5.9f, "wieża 8 skrzyń stoi po 10 s (podkroki)");
    check(b.sleeping, "wieża 8 skrzyń zasypia");
}

// --- Siatka trójkątów jako kształt kolizji ---

// Siatka n x n kwadratów (po 2 trójkąty) o boku size, wysokość z funkcji h(x, z), środek w (0, 0).
template <class H>
std::shared_ptr<const TriangleMesh> gridMesh(int n, float size, H h) {
    std::vector<Vec3> v;
    std::vector<uint32_t> idx;
    for (int iz = 0; iz <= n; ++iz) {
        for (int ix = 0; ix <= n; ++ix) {
            const float x = -size * 0.5f + size * static_cast<float>(ix) / static_cast<float>(n);
            const float z = -size * 0.5f + size * static_cast<float>(iz) / static_cast<float>(n);
            v.push_back({x, h(x, z), z});
        }
    }
    for (int iz = 0; iz < n; ++iz) {
        for (int ix = 0; ix < n; ++ix) {
            const uint32_t a = static_cast<uint32_t>(iz * (n + 1) + ix), b = a + 1, c = a + static_cast<uint32_t>(n + 1), d = c + 1;
            idx.insert(idx.end(), {a, c, b, b, c, d});
        }
    }
    return TriangleMesh::create(std::move(v), idx);
}

BodyId addMeshBody(PhysicsWorld& w, std::shared_ptr<const TriangleMesh> mesh, const Vec3& pos = {},
                   const Quaternion& q = {0.0f, 0.0f, 0.0f, 1.0f}) {
    BodyDesc d;
    d.type = BodyType::Static;
    d.shape = Shape::triangleMesh(std::move(mesh));
    d.position = pos;
    d.orientation = q;
    return w.createBody(d);
}

// Testy siatek trójkątów (statycznych): kula, kapsuła i skrzynia leżą na siatce, przejazd po szwach bez podskoków,
// rowek V, obrócona rampa, raycast, kule w misie, nic nie przelatuje przez dużą siatkę.
void triangleMeshes() {
    const auto flat = gridMesh(20, 40.0f, [](float, float) { return 0.0f; });
    {
        // Kula, pudło i kapsuła na płaskiej siatce: leżą na wysokości kształtu i zasypiają.
        PhysicsWorld w;
        addMeshBody(w, flat);
        BodyDesc d;
        d.shape = Shape::sphere(0.5f);
        d.position = {0.3f, 2.0f, 0.7f};
        const BodyId ball = w.createBody(d);
        d.shape = Shape::box({0.5f, 0.5f, 0.5f});
        d.position = {4.0f, 2.0f, 4.0f};   // narożnik kwadratu siatki pod środkiem
        const BodyId box = w.createBody(d);
        d.shape = Shape::capsule(0.3f, 0.6f);
        d.position = {-4.0f, 2.0f, 1.0f};
        d.orientation = quaternionFromAxisAngle({0.0f, 0.0f, 1.0f}, 1.5708f);   // leży
        const BodyId cap = w.createBody(d);
        simulate(w, 3.0f);
        std::printf("  siatka płaska: kula y=%.3f, pudło y=%.3f w=%.4f, kapsuła y=%.3f\n", w.body(ball).position.y,
                    w.body(box).position.y, w.body(box).orientation.w, w.body(cap).position.y);
        check(std::abs(w.body(ball).position.y - 0.5f) < 0.03f && w.body(ball).sleeping, "siatka: kula leży na płaskiej siatce i zasypia");
        check(std::abs(w.body(box).position.y - 0.5f) < 0.03f && std::abs(w.body(box).orientation.w) > 0.999f && w.body(box).sleeping,
              "siatka: pudło stoi na styku 4 trójkątów, prosto, i zasypia");
        check(std::abs(w.body(cap).position.y - 0.3f) < 0.03f, "siatka: leżąca kapsuła na siatce");
    }
    {
        // Kula tocząca się po siatce 2 m kwadratów: na szwach między trójkątami nie podskakuje
        // (normalna krawędzi wewnętrznej przyciągana do normalnej trójkąta).
        PhysicsWorld w;
        addMeshBody(w, flat);
        BodyDesc d;
        d.shape = Shape::sphere(0.4f);
        d.position = {-15.0f, 0.4f, 0.37f};
        d.linearVelocity = {8.0f, 0.0f, 3.0f};
        d.friction = 0.0f;   // bez tarcia - ślizga się, więc każdy "garb" od razu widać w prędkości pionowej
        d.linearDamping = 0.0f;
        const BodyId ball = w.createBody(d);
        float maxVy = 0.0f, minY = 10.0f, maxY = -10.0f;
        for (int i = 0; i < 180; ++i) {
            w.step(PhysicsWorld::kFixedStep);
            maxVy = std::max(maxVy, std::abs(w.body(ball).linearVelocity.y));
            minY = std::min(minY, w.body(ball).position.y);
            maxY = std::max(maxY, w.body(ball).position.y);
        }
        std::printf("  kula po szwach siatki: x=%.2f, |vy| max %.4f, y %.3f..%.3f\n", w.body(ball).position.x, maxVy, minY, maxY);
        check(maxVy < 0.05f && maxY - minY < 0.02f && w.body(ball).position.x > 5.0f, "siatka: kula sunie po szwach trójkątów bez podskoków");
    }
    {
        // Rowek w kształcie V (zbocza 45 st.): skrzynia dotyka obu zboczy naraz - dwa kontakty z różnymi
        // normalnymi. Ląduje w rowku, nie przelatuje.
        PhysicsWorld w;
        addMeshBody(w, gridMesh(10, 20.0f, [](float x, float) { return std::abs(x); }));
        BodyDesc d;
        d.shape = Shape::box({0.5f, 0.5f, 0.5f});
        d.position = {0.0f, 3.0f, 0.0f};
        d.orientation = quaternionFromAxisAngle({0.0f, 0.0f, 1.0f}, 0.7854f);   // krawędzią w dół - pasuje do V
        const BodyId box = w.createBody(d);
        simulate(w, 3.0f);
        int groups = 0;
        for (const ContactInfo& c : w.contactInfos()) groups += (c.a == box || c.b == box) && c.point.x > 0.05f;
        const Vec3 p = w.body(box).position;
        std::printf("  rowek V: pudło x=%.3f y=%.3f (oczekiwane ~0.707), punkty na prawym zboczu %d\n", p.x, p.y, groups);
        check(std::abs(p.x) < 0.05f && std::abs(p.y - 0.7071f) < 0.05f, "siatka: skrzynia leży w rowku V na obu zboczach");
    }
    {
        // Obrócona siatka (rampa 20 st.): pudło bez tarcia zsuwa się w dół.
        PhysicsWorld w;
        addGroundBox(w);
        const float angle = 0.349f;
        addMeshBody(w, gridMesh(4, 10.0f, [](float, float) { return 0.0f; }), {0.0f, 3.0f, 0.0f},
                    quaternionFromAxisAngle({0.0f, 0.0f, 1.0f}, angle));
        BodyDesc d;
        d.shape = Shape::box({0.3f, 0.3f, 0.3f});
        d.orientation = quaternionFromAxisAngle({0.0f, 0.0f, 1.0f}, angle);
        d.position = Vec3{2.0f * std::cos(angle), 3.0f + 2.0f * std::sin(angle), 0.0f} +
                     Vec3{-std::sin(angle), std::cos(angle), 0.0f} * 0.32f;
        d.friction = 0.0f;
        const BodyId box = w.createBody(d);
        const Vec3 start = w.body(box).position;
        simulate(w, 0.5f);
        const Vec3 p = w.body(box).position;
        std::printf("  rampa z siatki: pudło z x=%.2f do x=%.2f\n", start.x, p.x);
        check(p.x < start.x - 0.3f && p.y > 2.5f, "siatka: obrócona siatka (rampa) - pudło zsuwa się po niej");
        // Promień w dół na rampę: trafia siatkę, normalna prostopadła do rampy.
        const RaycastHit hit = w.raycast({-1.0f, 10.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 20.0f);
        const float expectY = 3.0f - std::tan(angle);
        std::printf("  promień w rampę: y=%.3f (oczekiwane %.3f), normalna %.3f %.3f\n", hit.point.y, expectY, hit.normal.x, hit.normal.y);
        check(hit.hit && std::abs(hit.point.y - expectY) < 0.01f && std::abs(hit.normal.x + std::sin(angle)) < 0.01f,
              "siatka: promień trafia obróconą siatkę z prawidłową normalną");
    }
    {
        // Misa (paraboloida z siatki): kule wrzucone przy brzegu staczają się na dno.
        PhysicsWorld w;
        addMeshBody(w, gridMesh(24, 16.0f, [](float x, float z) { return 0.08f * (x * x + z * z); }));
        std::vector<BodyId> balls;
        for (int i = 0; i < 6; ++i) {
            BodyDesc d;
            d.shape = Shape::sphere(0.3f);
            const float a = static_cast<float>(i) * 1.047f;
            d.position = {5.0f * std::cos(a), 3.5f, 5.0f * std::sin(a)};
            d.angularDamping = 1.0f;
            d.linearDamping = 0.3f;
            balls.push_back(w.createBody(d));
        }
        simulate(w, 12.0f);
        float worst = 0.0f;
        for (BodyId b : balls) worst = std::max(worst, std::hypot(w.body(b).position.x, w.body(b).position.z));
        std::printf("  misa: najdalsza kula %.2f od środka\n", worst);
        check(worst < 1.5f, "siatka: kule staczają się na dno misy");
    }
    {
        // Kontroler postaci na rampie z siatki (15 st.): wchodzi na górę.
        PhysicsWorld w;
        addMeshBody(w, gridMesh(8, 16.0f, [](float x, float) { return std::max(0.0f, x) * 0.268f; }));
        CharacterSettings cs;
        cs.includeTerrain = false;
        Vec3 pos{-4.0f, 0.4f + 0.5f + 0.05f, 0.0f};
        for (int i = 0; i < 150; ++i) {   // 10 m: z x = -4 na x = 6 (rampa kończy się na x = 8)
            const CharacterMove m = moveCharacter(w, cs, pos, {4.0f / 60.0f, -9.81f / 60.0f / 60.0f * 5.0f, 0.0f});
            pos = m.position;
        }
        const float ground = std::max(0.0f, pos.x) * 0.268f;
        std::printf("  postać na rampie z siatki: x=%.2f y=%.2f (ziemia %.2f)\n", pos.x, pos.y, ground);
        check(pos.x > 5.5f && pos.y - 0.9f - ground > -0.05f && pos.y - 0.9f - ground < 0.15f,
              "siatka: kontroler postaci wchodzi po rampie z siatki");
    }
    {
        // Duża siatka (80 000 trójkątów) i 100 ciał: drzewo trójkątów - koszt zależy od trójkątów w pobliżu.
        PhysicsWorld w;
        const auto big = gridMesh(200, 200.0f, [](float x, float z) { return 0.5f * std::sin(x * 0.3f) * std::cos(z * 0.3f); });
        addMeshBody(w, big);
        for (int i = 0; i < 100; ++i) {
            BodyDesc d;
            d.shape = (i % 2) ? Shape::sphere(0.4f) : Shape::box({0.4f, 0.4f, 0.4f});
            d.position = {-45.0f + 9.0f * static_cast<float>(i % 10), 3.0f, -45.0f + 9.0f * static_cast<float>(i / 10)};
            w.createBody(d);
        }
        simulate(w, 0.5f);
        const auto t0 = std::chrono::steady_clock::now();
        simulate(w, 1.0f);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 60.0;
        int above = 0;
        for (const RigidBody& b : w.bodies()) above += b.isDynamic() && b.position.y > -1.0f;
        std::printf("  duża siatka: %d trójkątów, 100 ciał, %.3f ms na krok, nad siatką %d\n", big->triangleCount(), ms, above);
        check(above == 100, "siatka: na dużej siatce żadne ciało nie przelatuje");
    }
}

// --- Otoczka wypukła, GJK/EPA, kształt złożony ---

std::vector<Vec3> cubePoints(float h, const Vec3& center = {}) {
    std::vector<Vec3> p;
    for (int i = 0; i < 8; ++i) p.push_back(center + Vec3{(i & 1) ? h : -h, (i & 2) ? h : -h, (i & 4) ? h : -h});
    return p;
}

// Testy otoczek wypukłych: budowa z punktów (ściany, objętość, bezwładność, odrzucenie punktów płaskich), GJK i EPA,
// przewracanie i stabilne leżenie, raycast, toczenie po siatce i leżenie na terenie.
void convexHulls() {
    {
        // Sześcian z punktów (+ punkty w środku i na ścianach, które otoczka ma pominąć).
        auto pts = cubePoints(1.0f, {5.0f, 0.0f, 0.0f});
        pts.push_back({5.0f, 0.0f, 0.0f});
        pts.push_back({5.3f, 0.2f, -0.1f});
        pts.push_back({5.0f, 1.0f, 0.0f});   // środek górnej ściany
        const auto hull = ConvexHull::create(pts);
        const bool ok = hull && hull->faces().size() == 6 && hull->vertices().size() == 8;
        std::printf("  otoczka sześcianu: ściany %zu, wierzchołki %zu, objętość %.3f, I/m %.3f, środek %.2f %.2f %.2f\n",
                    hull ? hull->faces().size() : 0, hull ? hull->vertices().size() : 0, hull ? hull->volume() : 0.0f,
                    hull ? hull->inertiaPerMass().x : 0.0f, hull ? hull->centerOffset().x : 0.0f, hull ? hull->centerOffset().y : 0.0f,
                    hull ? hull->centerOffset().z : 0.0f);
        check(ok, "otoczka: sześcian ma 6 ścian (kwadraty z 2 trójkątów) i 8 wierzchołków");
        check(hull && std::abs(hull->volume() - 8.0f) < 1e-3f && std::abs(hull->inertiaPerMass().y - 2.0f / 3.0f) < 1e-3f &&
                  std::abs(hull->centerOffset().x - 5.0f) < 1e-4f,
              "otoczka: objętość, bezwładność i środek masy sześcianu");
        check(!ConvexHull::create({{0, 0, 0}, {1, 0, 0}, {0, 0, 1}, {1, 0, 1}, {0.5f, 0, 0.5f}}), "otoczka: punkty w jednej płaszczyźnie - brak bryły");
    }
    {
        // Losowe punkty na kuli: każdy leży w otoczce, objętość mniejsza niż kuli.
        std::vector<Vec3> pts;
        unsigned seed = 7;
        auto rnd = [&]() {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<float>(seed >> 8) / static_cast<float>(1u << 24) * 2.0f - 1.0f;
        };
        while (pts.size() < 200) {
            const Vec3 p{rnd(), rnd(), rnd()};
            if (lengthSq(p) > 0.05f) pts.push_back(normalize(p) * 2.0f);
        }
        const auto hull = ConvexHull::create(pts);
        bool allInside = hull != nullptr;
        if (hull) {
            for (const Vec3& p : pts) {
                for (const auto& f : hull->faces()) allInside &= dot(f.normal, p - hull->centerOffset()) <= f.offset + 1e-3f;
            }
        }
        const float sphereV = 4.0f / 3.0f * 3.14159f * 8.0f;
        std::printf("  otoczka 200 punktów kuli: %zu ścian, objętość %.2f (kula %.2f)\n", hull ? hull->faces().size() : 0,
                    hull ? hull->volume() : 0.0f, sphereV);
        check(allInside && hull->volume() < sphereV && hull->volume() > 0.85f * sphereV, "otoczka: obejmuje wszystkie punkty kuli");
    }
    {
        // GJK: odległość dwóch pudeł (otoczka i zwykłe) i kuli od otoczki.
        const auto hull = ConvexHull::create(cubePoints(0.5f));
        const Shape hullShape = Shape::convex(hull), box = Shape::box({0.5f, 0.5f, 0.5f}), ball = Shape::sphere(0.5f);
        Manifold m;
        const bool apart = collideShapes({&hullShape, {0, 0, 0}}, {&box, {1.2f, 0, 0}}, m);
        const bool touch = collideShapes({&hullShape, {0, 0, 0}}, {&box, {0.9f, 0.3f, 0}}, m);
        std::printf("  GJK: pudło 0,2 obok - styk %d; nachodzi 0,1 - styk %d, głębokość %.3f, normalna %.2f %.2f %.2f, punktów %d\n",
                    apart, touch, m.count ? m.points[0].depth : 0.0f, m.normal.x, m.normal.y, m.normal.z, m.count);
        check(!apart && touch && std::abs(m.points[0].depth - 0.1f) < 0.01f && m.normal.x > 0.99f && m.count == 4,
              "GJK/EPA: otoczka-pudło - głębokość, normalna i 4 punkty z obcinania ścian");
        const bool sphereHit = collideShapes({&ball, {0, 0.9f, 0}}, {&hullShape, {0, 0, 0}}, m);
        check(sphereHit && std::abs(m.points[0].depth - 0.1f) < 0.01f && m.normal.y < -0.99f, "GJK: kula nad otoczką - odległość rdzeni minus promień");
        // EPA przy głębokim przenikaniu: rdzenie nachodzą o 0,4.
        const bool deep = collideShapes({&hullShape, {0, 0, 0}}, {&hullShape, {0.0f, 0.6f, 0.0f}}, m);
        check(deep && std::abs(m.points[0].depth - 0.4f) < 0.02f && m.normal.y > 0.99f, "EPA: głębokie przenikanie dwóch otoczek");
    }
    {
        // Otoczki w świecie: sześcian stoi prosto, ostrosłup ląduje na podstawie, stos 3 sześcianów stoi.
        PhysicsWorld w;
        addGroundBox(w);
        const auto cube = ConvexHull::create(cubePoints(0.5f));
        BodyDesc d;
        d.shape = Shape::convex(cube);
        d.position = {0.0f, 0.5f, 0.0f};
        const BodyId c0 = w.createBody(d);
        d.position = {0.0f, 1.5f, 0.0f};
        w.createBody(d);
        d.position = {0.0f, 2.5f, 0.0f};
        const BodyId c2 = w.createBody(d);
        const auto pyramid = ConvexHull::create({{-0.6f, 0, -0.6f}, {0.6f, 0, -0.6f}, {0.6f, 0, 0.6f}, {-0.6f, 0, 0.6f}, {0, 1.0f, 0}});
        d.shape = Shape::convex(pyramid);
        d.position = Vec3{4.0f, 2.0f, 0.0f};
        d.orientation = quaternionFromAxisAngle(normalize(Vec3{1, 0, 1}), 2.5f);   // prawie do góry nogami
        const BodyId pyr = w.createBody(d);
        simulate(w, 5.0f);
        const RigidBody& top = w.body(c2);
        const Vec3 up = rotateVector(w.body(pyr).orientation, {0, 1, 0});
        std::printf("  otoczki: stos góra y=%.3f x=%.3f, dół w=%.4f; ostrosłup oś y=%.2f, śpi %d\n", top.position.y, top.position.x,
                    w.body(c0).orientation.w, up.y, w.body(pyr).sleeping);
        check(std::abs(top.position.y - 2.5f) < 0.05f && std::abs(top.position.x) < 0.05f && top.sleeping,
              "otoczki: stos 3 sześcianów stoi i zasypia");
        check(w.body(pyr).sleeping && (up.y > 0.95f || up.y < -0.2f), "otoczki: ostrosłup przewraca się i leży stabilnie na ścianie");
        // Promień w otoczkę: trafienie w górną ścianę stosu.
        const RaycastHit hit = w.raycast({0.0f, 10.0f, 0.1f}, {0, -1, 0}, 20.0f);
        check(hit.hit && hit.body == c2 && std::abs(hit.point.y - 3.0f) < 0.05f && hit.normal.y > 0.99f, "otoczki: promień trafia górną ścianę");
    }
    {
        // Graniastosłup 16-kątny (prawie walec) na pochylni z siatki (27 st.) - toczy się w dół. Wielokąt o n
        // bokach toczy się dopiero na zboczu stromszym niż 180/n stopni (12 boków - 15 st.).
        PhysicsWorld w;
        addMeshBody(w, gridMesh(4, 20.0f, [](float x, float) { return -0.5f * x; }));
        std::vector<Vec3> pts;
        for (int i = 0; i < 16; ++i) {
            const float a = static_cast<float>(i) * 0.3927f;
            for (float z : {-0.6f, 0.6f}) pts.push_back({0.5f * std::cos(a), 0.5f * std::sin(a), z});
        }
        BodyDesc d;
        d.shape = Shape::convex(ConvexHull::create(pts));
        d.position = {-5.0f, 2.5f + 1.0f, 0.0f};
        const BodyId wheel = w.createBody(d);
        simulate(w, 1.5f);
        const RigidBody& b = w.body(wheel);
        std::printf("  walec z otoczki na pochylni z siatki: x=%.2f, prędkość kątowa %.2f\n", b.position.x, length(b.angularVelocity));
        // Toczenie: a = 2/3 g sin(27 st.) ~ 2,9 m/s^2 - w 1,5 s ok. 3 m po zboczu (start x = -5, spadek 1 m).
        check(b.position.x > -3.5f && length(b.angularVelocity) > 3.0f, "otoczka: walec toczy się po pochylni z siatki trójkątów");
    }
    {
        // Otoczka na terenie (funkcja wysokości).
        PhysicsWorld w;
        w.setTerrain([](float, float) { return 0.0f; });
        BodyDesc d;
        d.shape = Shape::convex(ConvexHull::create(cubePoints(0.5f)));
        d.position = {0.0f, 1.0f, 0.0f};
        const BodyId c = w.createBody(d);
        simulate(w, 3.0f);
        check(std::abs(w.body(c).position.y - 0.5f) < 0.03f && w.body(c).sleeping, "otoczka: sześcian leży na terenie");
    }
}

// Testy kształtów złożonych: środek masy i objętość z części, stół na 4 nogach (każda noga z własnym podparciem),
// skrzynia i hantla na blacie (kolizja część-część), raycast w części.
void compoundShapes() {
    // Stół: blat 2 x 0,1 x 1 na wysokości 1 m, 4 nogi 0,1 x 1 x 0,1.
    std::vector<CompoundShape::Child> parts;
    parts.push_back({Shape::box({1.0f, 0.05f, 0.5f}), {0.0f, 1.0f, 0.0f}, {0, 0, 0, 1}});
    for (int i = 0; i < 4; ++i) {
        parts.push_back({Shape::box({0.05f, 0.475f, 0.05f}), {(i & 1) ? 0.9f : -0.9f, 0.475f, (i & 2) ? 0.4f : -0.4f}, {0, 0, 0, 1}});
    }
    const auto table = CompoundShape::create(parts);
    const float expectCom = (0.2f * 1.0f + 4.0f * 0.0095f * 0.475f) / (0.2f + 4.0f * 0.0095f);
    std::printf("  stół: środek masy y=%.3f (oczekiwany %.3f), objętość %.4f\n", table->centerOffset().y, expectCom, table->volume());
    check(std::abs(table->centerOffset().y - expectCom) < 1e-3f && std::abs(table->volume() - 0.238f) < 1e-3f,
          "kształt złożony: środek masy i objętość stołu z części");
    PhysicsWorld w;
    addGroundBox(w);
    BodyDesc d;
    d.shape = Shape::compoundOf(table);
    d.position = Vec3{0.0f, 0.2f, 0.0f} + table->centerOffset();   // nogi 20 cm nad podłogą
    d.mass = 10.0f;
    const BodyId t = w.createBody(d);
    // Skrzynia spada na blat.
    BodyDesc crate;
    crate.shape = Shape::box({0.2f, 0.2f, 0.2f});
    crate.position = {0.5f, 2.0f, 0.0f};
    const BodyId c = w.createBody(crate);
    simulate(w, 0.4f);   // jeszcze nie śpi (śpiące ciała nie mają kontaktów)
    int legGroups = 0;
    for (const ContactInfo& ci : w.contactInfos()) legGroups += ci.a == 0 && ci.b == t && ci.point.y < 0.05f;
    simulate(w, 3.6f);
    const RigidBody& tb = w.body(t);
    const float topY = tb.position.y - table->centerOffset().y + 1.05f;
    std::printf("  stół na podłodze: góra blatu y=%.3f, w=%.4f, punkty nóg %d, skrzynia y=%.3f, śpi %d\n", topY, tb.orientation.w,
                legGroups, w.body(c).position.y, tb.sleeping);
    check(std::abs(topY - 1.05f) < 0.03f && std::abs(tb.orientation.w) > 0.9995f && tb.sleeping, "kształt złożony: stół stoi prosto na 4 nogach i zasypia");
    check(legGroups >= 8, "kształt złożony: każda noga ma własne punkty podparcia");
    check(std::abs(w.body(c).position.y - 1.25f) < 0.03f, "kształt złożony: skrzynia leży na blacie");
    // Promień między nogami trafia w spód blatu, promień w nogę - w nogę.
    const RaycastHit under = w.raycast({0.0f, 0.3f, 0.0f}, {0, 1, 0}, 5.0f);
    const RaycastHit leg = w.raycast({-3.0f, 0.5f, -0.4f}, {1, 0, 0}, 5.0f);
    check(under.hit && under.body == t && std::abs(under.point.y - 0.95f) < 0.02f && leg.hit && std::abs(leg.point.x + 0.95f) < 0.02f,
          "kształt złożony: promień trafia blat od spodu i nogę");
    // Kształt złożony ze sobą: hantla (2 kule + drążek) spada na stół - toczy się / leży, nie przenika.
    std::vector<CompoundShape::Child> db;
    db.push_back({Shape::sphere(0.15f), {-0.35f, 0, 0}, {0, 0, 0, 1}});
    db.push_back({Shape::sphere(0.15f), {0.35f, 0, 0}, {0, 0, 0, 1}});
    db.push_back({Shape::capsule(0.04f, 0.3f), {0, 0, 0}, quaternionFromAxisAngle({0, 0, 1}, 1.5708f)});
    BodyDesc dd;
    dd.shape = Shape::compoundOf(CompoundShape::create(db));
    dd.position = {-0.5f, 2.5f, 0.0f};
    dd.angularDamping = 0.5f;
    const BodyId bell = w.createBody(dd);
    simulate(w, 3.0f);
    std::printf("  hantla na stole: y=%.3f\n", w.body(bell).position.y);
    check(w.body(bell).position.y > 1.1f && w.body(bell).position.y < 1.35f, "kształt złożony: hantla leży na blacie (część-część)");
}

// --- Pojazd na promieniach ---

// Auto 1200 kg: nadwozie 1,8 x 0,6 x 4 m, koła r = 0,35 na sprężynach 0,35 m, napęd na tył.
Vehicle makeCar(PhysicsWorld& w, const Vec3& pos, const Quaternion& q = {0, 0, 0, 1}) {
    BodyDesc d;
    d.shape = Shape::box({0.9f, 0.3f, 2.0f});
    d.position = pos;
    d.orientation = q;
    d.mass = 1200.0f;
    d.canSleep = false;
    const BodyId chassis = w.createBody(d);
    std::vector<WheelDesc> wheels;
    for (int i = 0; i < 4; ++i) {
        WheelDesc wd;
        const bool front = i < 2;
        wd.attach = {(i % 2) ? -0.85f : 0.85f, -0.1f, front ? 1.4f : -1.4f};
        wd.restLength = 0.35f;
        wd.radius = 0.35f;
        wd.steer = front;
        wd.drive = !front;
        wd.handbrake = !front;
        wheels.push_back(wd);
    }
    return Vehicle(chassis, VehicleDesc{}, wheels);
}

// Jazda pojazdem przez zadany czas z ustalonym gazem, skrętem i hamulcem (Vehicle::update przed każdym krokiem).
void drive(PhysicsWorld& w, Vehicle& car, float seconds, float throttle, float steer, float brake = 0.0f, bool handbrake = false) {
    car.setInput(throttle, steer, brake, handbrake);
    const int steps = static_cast<int>(seconds * 60.0f + 0.5f);
    for (int i = 0; i < steps; ++i) {
        car.update(w, PhysicsWorld::kFixedStep);
        w.step(PhysicsWorld::kFixedStep);
    }
}

// Testy pojazdu na promieniach: stanie na zawieszeniu, przyspieszanie prosto, skręt bez przewrócenia, hamowanie,
// hamulec ręczny i luz na pochylni, przejazd przez wyboje.
void vehicles() {
    {
        PhysicsWorld w;
        w.setTerrain([](float, float) { return 0.0f; });
        Vehicle car = makeCar(w, {0.0f, 1.0f, 0.0f});
        drive(w, car, 2.0f, 0.0f, 0.0f);
        const RigidBody& b = w.body(car.chassis());
        // Ugięcie w spoczynku: m g / (4 k); środek nadwozia = promień koła + (długość - ugięcie) - mocowanie (-0,1).
        const float sag = 1200.0f * 9.81f / (4.0f * VehicleDesc{}.suspensionStiffness);
        const float expectY = 0.35f + (0.35f - sag) + 0.1f;
        std::printf("  auto w spoczynku: y=%.3f (oczekiwane %.3f), ugięcie %.3f, koła na ziemi %d\n", b.position.y, expectY,
                    car.wheel(0).compression, car.wheelsOnGround());
        check(car.wheelsOnGround() == 4 && std::abs(b.position.y - expectY) < 0.02f && std::abs(b.orientation.w) > 0.999f,
              "pojazd: zawieszenie ugina się o m*g/4k, nadwozie poziomo");
        // Gaz: przyspiesza wzdłuż osi Z bez znoszenia w bok.
        drive(w, car, 4.0f, 1.0f, 0.0f);
        const float speed = car.forwardSpeed(w);
        const Vec3 p = b.position;
        std::printf("  gaz 4 s: prędkość %.1f m/s, z=%.1f, x=%.3f, odchylenie w=%.4f\n", speed, p.z, p.x, b.orientation.w);
        check(speed > 12.0f && speed < 22.0f && p.z > 20.0f && std::abs(p.x) < 0.2f, "pojazd: przyspiesza prosto (napęd, bez znoszenia)");
        // Skręt w lewo: kierunek jazdy obraca się w stronę +X.
        const Vec3 before = rotateVector(b.orientation, {0, 0, 1});
        drive(w, car, 1.5f, 0.3f, 1.0f);
        const Vec3 after = rotateVector(b.orientation, {0, 0, 1});
        const float turned = std::atan2(cross(before, after).y, dot(before, after));
        const Vec3 vl = rotateVector(conjugate(b.orientation), b.linearVelocity);
        std::printf("  skręt 1,5 s: obrót %.0f st., prędkość boczna %.2f m/s, koła na ziemi %d\n", turned * 57.3f, vl.x, car.wheelsOnGround());
        check(turned > 0.5f && car.wheelsOnGround() >= 3, "pojazd: skręca w lewo i się nie przewraca");
        // Hamowanie: zatrzymuje się.
        drive(w, car, 4.0f, 0.0f, 0.0f, 1.0f);
        std::printf("  hamowanie 4 s: prędkość %.2f m/s\n", length(b.linearVelocity));
        check(length(b.linearVelocity) < 0.3f, "pojazd: hamulec zatrzymuje auto");
    }
    {
        // Pochylnia 10 st. z siatki: na ręcznym stoi, bez hamulca stacza się.
        auto slope = gridMesh(8, 80.0f, [](float, float z) { return -0.176f * z; });
        for (bool handbrake : {true, false}) {
            PhysicsWorld w;
            addMeshBody(w, slope);
            Vehicle car = makeCar(w, {0.0f, 1.1f, 0.0f}, quaternionFromAxisAngle({1, 0, 0}, 0.1745f));
            drive(w, car, 1.0f, 0.0f, 0.0f, 0.0f, true);   // osiadanie
            const Vec3 start = w.body(car.chassis()).position;
            drive(w, car, 3.0f, 0.0f, 0.0f, handbrake ? 1.0f : 0.0f, handbrake);
            const float moved = length(w.body(car.chassis()).position - start);
            std::printf("  pochylnia 10 st., %s: przesunięcie %.2f m\n", handbrake ? "hamulec" : "luz", moved);
            check(handbrake ? moved < 0.15f : moved > 3.0f, handbrake ? "pojazd: na hamulcu stoi na pochylni z siatki" : "pojazd: na luzie stacza się");
        }
    }
    {
        // Wyboje (siatka z sinusem): auto jedzie dalej i się nie przewraca.
        PhysicsWorld w;
        addMeshBody(w, gridMesh(80, 160.0f, [](float x, float z) { return 0.15f * std::sin(z * 1.3f) * std::cos(x * 0.9f); }));
        Vehicle car = makeCar(w, {0.0f, 1.3f, -60.0f});
        float minUp = 1.0f;
        for (int i = 0; i < 6 * 60; ++i) {
            drive(w, car, 1.0f / 60.0f, 0.6f, 0.0f);
            minUp = std::min(minUp, rotateVector(w.body(car.chassis()).orientation, {0, 1, 0}).y);
        }
        const Vec3 p = w.body(car.chassis()).position;
        std::printf("  wyboje: z=%.1f, najmniejsze 'w górę' %.3f\n", p.z, minUp);
        check(p.z > -35.0f && minUp > 0.9f, "pojazd: przejeżdża przez wyboje, nadwozie stabilne");
    }
}

// --- Split impulse: wypychanie z przenikania bez dodawania energii ---
void splitImpulse() {
    PhysicsWorld w;
    addGroundBox(w);
    BodyDesc d;
    d.shape = Shape::box({0.5f, 0.5f, 0.5f});
    d.position = {0.0f, 0.35f, 0.0f};   // 15 cm w podłodze
    const BodyId sunk = w.createBody(d);
    d.position = {3.0f, 0.45f, 0.0f};
    d.orientation = quaternionFromAxisAngle({0, 0, 1}, 0.3f);   // przechylona, narożnik głęboko w podłodze
    const BodyId tilted = w.createBody(d);
    float maxUp = 0.0f, maxY = 0.0f;
    for (int i = 0; i < 120; ++i) {
        w.step(PhysicsWorld::kFixedStep);
        maxUp = std::max(maxUp, w.body(sunk).linearVelocity.y);
        maxY = std::max(maxY, w.body(sunk).position.y);
    }
    std::printf("  split impulse: wypchnięta skrzynia y=%.3f (najwyżej %.3f), prędkość w górę najwyżej %.3f; przechylona w=%.4f\n",
                w.body(sunk).position.y, maxY, maxUp, w.body(tilted).orientation.w);
    check(std::abs(w.body(sunk).position.y - 0.5f) < 0.02f && maxUp < 0.05f && maxY < 0.52f,
          "split impulse: skrzynia wypchnięta z podłogi nie podskakuje (korekta bez prawdziwej prędkości)");
    check(std::abs(w.body(tilted).orientation.w) > 0.999f, "split impulse: przechylona skrzynia w podłodze prostuje się (korekta z obrotem)");
}

// Zerwanie przeciążonego przegubu: lina trzyma ciężar poniżej limitu, a impuls rozrywa ją; zawias
// z silnikiem zrywa się od momentu. Sprawdzamy też zdarzenia i to, że ciała lecą dalej swobodnie.
void breakableJoints() {
    PhysicsWorld w;
    BodyDesc anchor;
    anchor.type = BodyType::Static;
    anchor.shape = Shape::box({0.2f, 0.2f, 0.2f});
    anchor.position = {0.0f, 10.0f, 0.0f};
    const BodyId hook = w.createBody(anchor);
    BodyDesc load;
    load.shape = Shape::box({0.3f, 0.3f, 0.3f});
    load.position = {0.0f, 7.0f, 0.0f};
    load.mass = 5.0f;
    load.canSleep = false;   // reakcja przegubu jest liczona tylko dla ciał, które solver naprawdę trzyma
    const BodyId crate = w.createBody(load);
    JointDesc rope;
    rope.type = JointType::Distance;
    rope.a = hook;
    rope.b = crate;
    rope.anchor = {0.0f, 10.0f, 0.0f};
    rope.anchorB = {0.0f, 7.3f, 0.0f};
    rope.breakForce = 60.0f;   // ciężar 5 * 9,81 = 49 N - poniżej progu
    const JointId ropeId = w.createJoint(rope);
    simulate(w, 1.0f);
    std::printf("  zerwanie: lina trzyma, reakcja %.1f N (limit 60)\n", w.jointForce(ropeId));
    check(w.validJoint(ropeId) && std::abs(w.jointForce(ropeId) - 49.05f) < 6.0f,
          "przegub: reakcja liny równa ciężarowi, poniżej breakForce nie pęka");
    w.applyImpulse(crate, {0.0f, -500.0f, 0.0f});   // szarpnięcie: 100 m/s w dół
    bool broke = false;
    for (int i = 0; i < 20 && !broke; ++i) {
        w.step(PhysicsWorld::kFixedStep);
        for (const JointBreakEvent& e : w.jointBreakEvents()) broke |= e.joint == ropeId && e.force > 60.0f;
    }
    std::printf("  zerwanie: lina pękła=%d, w świecie=%d, zdarzeń %zu\n", broke ? 1 : 0, w.validJoint(ropeId) ? 1 : 0,
                w.jointBreakEvents().size());
    check(broke && !w.validJoint(ropeId), "przegub: przekroczenie breakForce zrywa linę i zgłasza zdarzenie");
    simulate(w, 1.0f);
    check(w.body(crate).position.y < 6.0f, "przegub: po zerwaniu ciało spada swobodnie");

    // Zawias z silnikiem: reakcja momentu powyżej breakTorque zrywa przegub.
    BodyDesc base;
    base.type = BodyType::Static;
    base.shape = Shape::box({0.2f, 0.2f, 0.2f});
    base.position = {5.0f, 5.0f, 0.0f};
    const BodyId post = w.createBody(base);
    BodyDesc door;
    door.shape = Shape::box({1.0f, 0.15f, 0.1f});
    door.position = {6.0f, 5.0f, 0.0f};
    door.mass = 2.0f;
    const BodyId arm = w.createBody(door);
    JointDesc hinge;
    hinge.type = JointType::Hinge;
    hinge.a = post;
    hinge.b = arm;
    hinge.anchor = {5.0f, 5.0f, 0.0f};
    hinge.axis = {0.0f, 1.0f, 0.0f};
    hinge.enableMotor = true;
    hinge.motorSpeed = 4.0f;
    hinge.maxMotorForce = 10.0f;
    hinge.breakTorque = 0.5f;
    const JointId hingeId = w.createJoint(hinge);
    w.step(PhysicsWorld::kFixedStep);
    std::printf("  zerwanie: moment zawiasu %.2f N*m (limit 0.5), przegub żyje=%d\n", w.jointTorque(hingeId),
                w.validJoint(hingeId) ? 1 : 0);
    check(!w.validJoint(hingeId), "przegub: przekroczenie breakTorque zrywa zawias z silnikiem");
}

// Kołyska Newtona: 5 kul na przegubach. Środkowe kule po uderzeniu powinny stać i zasnąć; sen
// zamraża drobny szum solvera, przez który rząd z czasem przesuwał się i psół kolejne odbicia.
// Skrajne kule nie zasypiają i mają dalej odbijać się na przemian także po wielu sekundach.
void newtonsCradle() {
    PhysicsWorld w;
    w.setGravity({0.0f, -9.81f, 0.0f});
    BodyDesc bar;
    bar.type = BodyType::Static;
    bar.shape = Shape::box({7.0f, 0.1f, 0.1f});
    bar.position = {0.0f, 4.0f, 0.0f};
    const BodyId barId = w.createBody(bar);
    constexpr float r = 0.5f, rodLength = 2.5f, gap = 0.005f;
    std::vector<BodyId> balls;
    std::vector<float> restX;
    for (int i = 0; i < 5; ++i) {
        const float x = (static_cast<float>(i) - 2.0f) * (2.0f * r + gap);
        BodyDesc d;
        d.shape = Shape::sphere(r);
        d.position = {x, 4.0f - rodLength, 0.0f};
        d.mass = 2.0f;
        d.restitution = 1.0f;
        d.friction = 0.0f;
        d.linearDamping = 0.0f;
        d.angularDamping = 0.0f;
        d.canSleep = i > 0 && i < 4;
        if (i == 0) {
            const float a = 0.87f;
            d.position = {x - std::sin(a) * rodLength, 4.0f - std::cos(a) * rodLength, 0.0f};
        }
        balls.push_back(w.createBody(d));
        restX.push_back(x);
        JointDesc j;
        j.a = barId;
        j.b = balls.back();
        j.anchor = {x, 4.0f, 0.0f};
        w.createJoint(j);
    }
    float middleDrift = 0.0f, middleSpeed = 0.0f, outerSpeed = 0.0f, lateOuterSpeed = 0.0f;
    const int steps = 30 * 60;
    for (int s = 0; s < steps; ++s) {
        w.step(PhysicsWorld::kFixedStep);
        for (int i = 1; i <= 3; ++i) {
            middleDrift = std::max(middleDrift, std::abs(w.body(balls[i]).position.x - restX[i]));
            middleSpeed = std::max(middleSpeed, length(w.body(balls[i]).linearVelocity));
        }
        for (int i : {0, 4}) {
            const float v = length(w.body(balls[i]).linearVelocity);
            outerSpeed = std::max(outerSpeed, v);
            if (s > steps - 5 * 60) lateOuterSpeed = std::max(lateOuterSpeed, v);
        }
    }
    std::printf("  kołyska 30 s: dryf środka %.3f, max v środka %.2f, skrajne %.2f, ostatnie 5 s %.2f\n",
                middleDrift, middleSpeed, outerSpeed, lateOuterSpeed);
    check(middleDrift < 0.12f, "kołyska: środkowe kule nie przesuwają się z czasem (bez dryfu)");
    check(outerSpeed > 3.0f && lateOuterSpeed > 1.0f, "kołyska: skrajne kule odbijają się także po 25 s");
}

// Kołyska na dwóch linach: dwie liny do dwóch belek trzymają kulę w płaszczyźnie X-Y, więc boczne
// pchnięcie nie rozhuśta jej na boki (tak jak w prawdziwej kołysce Newtonsa z podwójnym zawieszeniem).
void doubleRopeCradle() {
    PhysicsWorld w;
    w.setGravity({0.0f, -9.81f, 0.0f});
    BodyDesc beam;
    beam.type = BodyType::Static;
    beam.shape = Shape::box({1.0f, 0.1f, 0.08f});
    const Vec3 top{0.0f, 2.0f, 0.0f};
    const float ropeLength = std::sqrt(2.0f * 2.0f + 1.4f * 1.4f);
    BodyDesc ball;
    ball.shape = Shape::sphere(0.5f);
    ball.position = {0.0f, 1.5f, 0.0f};
    ball.mass = 2.0f;
    ball.restitution = 1.0f;
    ball.friction = 0.0f;
    ball.linearDamping = 0.0f;
    ball.angularDamping = 0.0f;
    ball.lockRotation = true;
    ball.canSleep = false;
    const BodyId ballId = w.createBody(ball);
    for (float z : {-1.4f, 1.4f}) {
        beam.position = {0.0f, 4.0f, z};
        const BodyId beamId = w.createBody(beam);
        JointDesc j;
        j.type = JointType::Distance;
        j.a = beamId;
        j.b = ballId;
        j.anchor = {0.0f, 4.0f, z};
        j.anchorB = top;
        j.length = ropeLength;
        j.rope = true;
        w.createJoint(j);
    }
    for (int i = 0; i < 30; ++i) w.step(PhysicsWorld::kFixedStep);
    w.applyImpulse(ballId, {0.0f, 0.0f, 4.0f});   // pchnięcie w bok
    float side = 0.0f;
    for (int i = 0; i < 120; ++i) {
        w.step(PhysicsWorld::kFixedStep);
        side = std::max(side, std::abs(w.body(ballId).position.z));
    }
    w.applyImpulse(ballId, {4.0f, 0.0f, 0.0f});   // pchnięcie wzdłuż rzędu
    float forward = 0.0f;
    for (int i = 0; i < 120; ++i) {
        w.step(PhysicsWorld::kFixedStep);
        forward = std::max(forward, std::abs(w.body(ballId).position.x));
        side = std::max(side, std::abs(w.body(ballId).position.z));
    }
    std::printf("  dwie liny: max |z| %.3f, max |x| %.2f\n", side, forward);
    check(side < 0.2f, "dwie liny tłumią boczne drgania kuli");
    check(forward > 0.5f, "kula na dwóch linach huśta się wzdłuż rzędu");
}

// Rzut ukośny: zasięg z równania paraboli. Sprawdzamy, gdzie kula pierwszy raz dotknie ziemi.
void projectileMotion() {
    PhysicsWorld w;
    w.setTerrain([](float, float) { return 0.0f; });
    constexpr float v0 = 12.0f, angle = 0.7853982f, y0 = 1.0f, r = 0.25f;
    BodyDesc d;
    d.shape = Shape::sphere(r);
    d.position = {0.0f, y0, 0.0f};
    d.mass = 1.0f;
    d.restitution = 0.2f;
    d.friction = 0.5f;
    d.linearDamping = 0.0f;
    d.angularDamping = 0.0f;
    d.canSleep = false;
    d.linearVelocity = {v0 * std::cos(angle), v0 * std::sin(angle), 0.0f};
    const BodyId ball = w.createBody(d);
    float hitX = 0.0f;
    bool hit = false;
    for (int i = 0; i < 300 && !hit; ++i) {
        w.step(PhysicsWorld::kFixedStep);
        if (w.body(ball).position.y <= r + 0.1f) {
            hitX = w.body(ball).position.x;
            hit = true;
        }
    }
    const float vx = v0 * std::cos(angle), vy = v0 * std::sin(angle);
    const float t = (vy + std::sqrt(vy * vy + 2.0f * 9.81f * (y0 - r))) / 9.81f;
    const float expected = vx * t;
    std::printf("  rzut 45°: zasięg %.2f, teoria %.2f\n", hitX, expected);
    check(hit && std::abs(hitX - expected) < 0.8f, "rzut ukośny: zasięg zgodny z równaniem paraboli");
}

// Wahadło proste: okres T = 2π√(L/g), mierzymy odstęp między przejściami przez środek.
void pendulumPeriod() {
    PhysicsWorld w;
    w.setGravity({0.0f, -9.81f, 0.0f});
    BodyDesc anchor;
    anchor.type = BodyType::Static;
    anchor.shape = Shape::box({0.1f, 0.1f, 0.1f});
    anchor.position = {0.0f, 4.0f, 0.0f};
    const BodyId hook = w.createBody(anchor);
    constexpr float L = 2.5f, theta = 0.15f;
    BodyDesc ball;
    ball.shape = Shape::sphere(0.2f);
    ball.position = {std::sin(theta) * L, 4.0f - std::cos(theta) * L, 0.0f};
    ball.mass = 1.0f;
    ball.restitution = 0.0f;
    ball.friction = 0.0f;
    ball.linearDamping = 0.0f;
    ball.angularDamping = 0.0f;
    ball.lockRotation = true;
    ball.canSleep = false;
    const BodyId bob = w.createBody(ball);
    JointDesc j;
    j.type = JointType::Distance;
    j.a = hook;
    j.b = bob;
    j.anchor = anchor.position;
    j.anchorB = ball.position;
    j.length = L;
    w.createJoint(j);
    std::vector<float> crossings;
    float prevX = ball.position.x;
    float time = 0.0f;
    for (int i = 0; i < 60 * 12; ++i) {
        w.step(PhysicsWorld::kFixedStep);
        time += PhysicsWorld::kFixedStep;
        const float x = w.body(bob).position.x;
        if (prevX < 0.0f && x >= 0.0f && w.body(bob).linearVelocity.x > 0.0f) crossings.push_back(time);
        prevX = x;
    }
    float period = 0.0f;
    int count = 0;
    for (size_t i = 1; i < crossings.size(); ++i) {
        period += crossings[i] - crossings[i - 1];
        ++count;
    }
    period = count > 0 ? period / static_cast<float>(count) : 0.0f;
    const float expected = 2.0f * 3.14159265f * std::sqrt(L / 9.81f);
    std::printf("  wahadło: okres %.3f s, teoria %.3f s (L=%.2f)\n", period, expected, L);
    check(count >= 2 && std::abs(period - expected) < 0.1f, "wahadło proste: okres T=2π√(L/g)");
}

// Sprężyna: okres drgań T = 1/frequencyHz (masa na sprężynie, bez grawitacji).
void springPeriod() {
    PhysicsWorld w;
    w.setGravity({0.0f, 0.0f, 0.0f});
    BodyDesc anchor;
    anchor.type = BodyType::Static;
    anchor.shape = Shape::box({0.1f, 0.1f, 0.1f});
    anchor.position = {0.0f, 4.0f, 0.0f};
    const BodyId hook = w.createBody(anchor);
    constexpr float restLength = 2.0f, freq = 0.5f;
    BodyDesc mass;
    mass.shape = Shape::sphere(0.3f);
    mass.position = {0.0f, 4.0f - (restLength + 0.5f), 0.0f};   // naciągnięta o 0,5 j.
    mass.mass = 1.0f;
    mass.friction = 0.0f;
    mass.linearDamping = 0.0f;
    mass.angularDamping = 0.0f;
    mass.lockRotation = true;
    mass.canSleep = false;
    const BodyId bob = w.createBody(mass);
    JointDesc j;
    j.type = JointType::Distance;
    j.a = hook;
    j.b = bob;
    j.anchor = anchor.position;
    j.anchorB = mass.position;
    j.length = restLength;
    j.frequencyHz = freq;
    j.dampingRatio = 0.0f;
    w.createJoint(j);
    const float equilibriumY = 4.0f - restLength;
    std::vector<float> crossings;
    float prevY = mass.position.y;
    float time = 0.0f;
    for (int i = 0; i < 60 * 12; ++i) {
        w.step(PhysicsWorld::kFixedStep);
        time += PhysicsWorld::kFixedStep;
        const float y = w.body(bob).position.y;
        if (prevY < equilibriumY && y >= equilibriumY && w.body(bob).linearVelocity.y > 0.0f) crossings.push_back(time);
        prevY = y;
    }
    float period = 0.0f;
    int count = 0;
    for (size_t i = 1; i < crossings.size(); ++i) {
        period += crossings[i] - crossings[i - 1];
        ++count;
    }
    period = count > 0 ? period / static_cast<float>(count) : 0.0f;
    const float expected = 1.0f / freq;
    std::printf("  sprężyna: okres %.3f s, teoria %.3f s (f=%.2f Hz)\n", period, expected, freq);
    check(count >= 2 && std::abs(period - expected) < 0.12f, "sprężyna: okres drgań 1/frequencyHz");
}

// Odbicie: wysokość pierwszego odbicia = r + (h - r) * e².
void bounceRestitution() {
    for (float e : {0.3f, 0.6f, 0.9f}) {
        PhysicsWorld w;
        w.setTerrain([](float, float) { return 0.0f; });
        BodyDesc d;
        d.shape = Shape::sphere(0.3f);
        d.position = {0.0f, 3.0f, 0.0f};
        d.mass = 1.0f;
        d.restitution = e;
        d.friction = 0.0f;
        d.linearDamping = 0.0f;
        d.angularDamping = 0.0f;
        d.lockRotation = true;
        d.canSleep = false;
        const BodyId ball = w.createBody(d);
        bool bounced = false;
        float apex = 0.0f;
        float prevVy = 0.0f;
        for (int i = 0; i < 400; ++i) {
            w.step(PhysicsWorld::kFixedStep);
            const float vy = w.body(ball).linearVelocity.y;
            if (!bounced && prevVy < 0.0f && vy > 0.0f) bounced = true;
            if (bounced) {
                apex = std::max(apex, w.body(ball).position.y);
                if (vy < 0.0f) break;
            }
            prevVy = vy;
        }
        const float expected = 0.3f + (3.0f - 0.3f) * e * e;
        std::printf("  odbicie e=%.1f: szczyt %.2f, teoria %.2f\n", e, apex, expected);
        check(bounced && std::abs(apex - expected) < 0.12f, "odbicie: wysokość szczytu rośnie jak e²");
    }
}

// Testy drzewa AABB: zapytania zgodne z przeglądem wszystkich, zbalansowanie, przesuwanie i usuwanie, promienie,
// szeroka kopia SIMD (te same wyniki co drzewo binarne, unieważnianie po zmianach).
void aabbTree() {
    std::vector<std::pair<Vec3, Vec3>> boxes;
    unsigned seed = 12345;
    auto rnd = [&](float lo, float hi) {
        seed = seed * 1664525u + 1013904223u;
        return lo + (hi - lo) * static_cast<float>(seed >> 8) / static_cast<float>(1u << 24);
    };
    AabbTree tree;
    std::vector<int> proxies;
    for (int i = 0; i < 1000; ++i) {
        const Vec3 c{rnd(-100, 100), rnd(-10, 10), rnd(-100, 100)};
        const Vec3 e{rnd(0.2f, 2.0f), rnd(0.2f, 2.0f), rnd(0.2f, 2.0f)};
        boxes.push_back({c - e, c + e});
        proxies.push_back(tree.insert(c - e, c + e, i));
    }
    auto brute = [&](const Vec3& lo, const Vec3& hi) {
        std::vector<int> out;
        for (int i = 0; i < static_cast<int>(boxes.size()); ++i) {
            if (proxies[i] >= 0 && AabbTree::overlap(boxes[i].first, boxes[i].second, lo, hi)) out.push_back(i);
        }
        return out;
    };
    auto viaTree = [&](const Vec3& lo, const Vec3& hi) {
        std::vector<int> out;
        tree.query(lo, hi, [&](int id) { out.push_back(id); return true; });
        std::sort(out.begin(), out.end());
        return out;
    };
    bool same = true;
    for (int q = 0; q < 200; ++q) {
        const Vec3 c{rnd(-100, 100), rnd(-10, 10), rnd(-100, 100)};
        const Vec3 e{rnd(1, 10), rnd(1, 10), rnd(1, 10)};
        same &= brute(c - e, c + e) == viaTree(c - e, c + e);
    }
    std::printf("  drzewo AABB: 1000 liści, wysokość %d\n", tree.height());
    check(same, "drzewo AABB: zapytania zgodne z przeglądaniem wszystkich");
    check(tree.height() <= 24, "drzewo AABB: zbalansowane (wysokość ~ 2 log2 N)");
    // Przesunięcie połowy obiektów i usunięcie co dziesiątego.
    for (int i = 0; i < 1000; i += 2) {
        const Vec3 d{rnd(-20, 20), 0.0f, rnd(-20, 20)};
        boxes[i] = {boxes[i].first + d, boxes[i].second + d};
        tree.move(proxies[i], boxes[i].first, boxes[i].second, 0.5f, d);
    }
    for (int i = 0; i < 1000; i += 10) {
        tree.remove(proxies[i]);
        proxies[i] = -1;
    }
    same = true;
    for (int q = 0; q < 200; ++q) {
        const Vec3 c{rnd(-100, 100), rnd(-10, 10), rnd(-100, 100)};
        const Vec3 e{rnd(1, 10), rnd(1, 10), rnd(1, 10)};
        // Gruby AABB po przesunięciu jest większy - drzewo może zwrócić więcej, ale nigdy mniej.
        const auto b = brute(c - e, c + e), t = viaTree(c - e, c + e);
        same &= std::includes(t.begin(), t.end(), b.begin(), b.end());
        for (int id : t) same &= proxies[id] >= 0;
    }
    check(same && tree.leafCount() == 900, "drzewo AABB: po przesunięciu i usunięciu nic nie ginie");
    // Promień: drzewo znajduje wszystkie pudła na drodze (te same co przegląd).
    same = true;
    for (int q = 0; q < 100; ++q) {
        const Vec3 o{rnd(-100, 100), rnd(-10, 10), -120.0f};
        const Vec3 d = normalize(Vec3{rnd(-0.3f, 0.3f), 0.0f, 1.0f});
        const Vec3 inv{std::abs(d.x) > 1e-12f ? 1.0f / d.x : 1e12f, 1e12f, 1.0f / d.z};
        std::vector<int> t, b;
        tree.raycast(o, d, 300.0f, [&](int id, float maxT) { t.push_back(id); return maxT; });
        for (int i = 0; i < 1000; ++i) {
            if (proxies[i] >= 0 && AabbTree::rayHitsBox(o, inv, boxes[i].first, boxes[i].second, 300.0f)) b.push_back(i);
        }
        std::sort(t.begin(), t.end());
        same &= std::includes(t.begin(), t.end(), b.begin(), b.end());
    }
    check(same, "drzewo AABB: promień znajduje wszystkie pudła na drodze");

    // Szeroka kopia (4 dzieci w węźle, SIMD): te same wyniki co drzewo binarne - zbiory trafień zapytań i promieni
    // oraz najbliższe trafienie, gdy fn skraca maxT (dalsze gałęzie są wtedy pomijane w innej kolejności).
    auto collect = [&](std::vector<std::vector<int>>& sets, std::vector<float>& nearest) {
        unsigned s2 = 777;
        auto r2 = [&](float lo, float hi) {
            s2 = s2 * 1664525u + 1013904223u;
            return lo + (hi - lo) * static_cast<float>(s2 >> 8) / static_cast<float>(1u << 24);
        };
        for (int q = 0; q < 200; ++q) {
            const Vec3 c{r2(-100, 100), r2(-10, 10), r2(-100, 100)};
            const Vec3 e{r2(1, 10), r2(1, 10), r2(1, 10)};
            sets.push_back(viaTree(c - e, c + e));
            const Vec3 o{r2(-100, 100), r2(-10, 10), -120.0f};
            const Vec3 d = normalize(Vec3{r2(-0.3f, 0.3f), r2(-0.05f, 0.05f), 1.0f});
            std::vector<int> all;
            tree.raycast(o, d, 300.0f, [&](int id, float maxT) { all.push_back(id); return maxT; });
            std::sort(all.begin(), all.end());
            sets.push_back(all);
            // Najbliższe trafienie: "trafienie" = wejście w pudło, maxT skracane do niego.
            const Vec3 inv{1.0f / d.x, 1.0f / d.y, 1.0f / d.z};
            float best = 300.0f;
            tree.raycast(o, d, best, [&](int id, float maxT) {
                for (float t = 0.0f; t <= maxT; t += 0.05f) {
                    if (AabbTree::rayHitsBox(o, inv, boxes[id].first, boxes[id].second, t)) {
                        best = std::min(best, t);
                        break;
                    }
                }
                return std::min(maxT, best);
            });
            nearest.push_back(best);
        }
    };
    std::vector<std::vector<int>> binarySets, wideSets;
    std::vector<float> binaryNearest, wideNearest;
    check(!tree.wideReady(), "drzewo AABB: po zmianach szeroka kopia nieaktualna (zapytania idą drzewem binarnym)");
    collect(binarySets, binaryNearest);
    tree.prepareQueries();
    check(tree.wideReady(), "drzewo AABB: prepareQueries buduje szeroką kopię");
    collect(wideSets, wideNearest);
    check(binarySets == wideSets, "drzewo AABB: szeroka kopia (SIMD) zwraca te same zbiory co drzewo binarne");
    check(binaryNearest == wideNearest, "drzewo AABB: najbliższe trafienie promienia takie samo w obu drzewach");
    tree.move(proxies[1], boxes[1].first + Vec3{500, 0, 0}, boxes[1].second + Vec3{500, 0, 0}, 0.5f);
    check(!tree.wideReady(), "drzewo AABB: przebudowa liścia unieważnia szeroką kopię");
}
// Przesunięcie początku układu w trakcie spadania wieży i zmiana układu odniesienia (prędkość): ruch względny ten sam
// co bez przesunięcia - górna skrzynia ląduje w tym samym miejscu względem podłogi.
void originShift() {
    auto build = [](PhysicsWorld& w, BodyId& top, BodyId& ground) {
        ground = addGroundBox(w);
        for (int i = 0; i < 3; ++i) {
            BodyDesc d;
            d.shape = Shape::box({0.5f, 0.5f, 0.5f});
            d.position = {0.0f, 0.5f + 1.3f * static_cast<float>(i), 0.0f};
            d.mass = 5.0f;
            top = w.createBody(d);
        }
    };
    PhysicsWorld a, b;
    BodyId topA, topB, groundA, groundB;
    build(a, topA, groundA);
    build(b, topB, groundB);
    simulate(a, 0.5f);
    simulate(b, 0.5f);
    b.shiftOrigin({300.0f, 0.0f, -200.0f});
    simulate(a, 3.0f);
    simulate(b, 3.0f);
    const Vec3 relA = a.body(topA).position - a.body(groundA).position;
    const Vec3 relB = b.body(topB).position - b.body(groundB).position;
    check(length(relA - relB) < 0.02f, "shiftOrigin: wieża ląduje tak samo względem podłogi");
    check(std::abs(b.body(groundB).position.x + 300.0f) < 1e-3f, "shiftOrigin: podłoga przesunięta o -offset");

    // Zmiana prędkości układu: swobodny lot dwóch kul w stanie nieważkości - odległość między nimi bez zmian.
    PhysicsWorld f;
    f.setGravity({});
    BodyDesc d;
    d.shape = Shape::sphere(0.5f);
    d.linearVelocity = {5.0f, 0.0f, 0.0f};
    const BodyId s1 = f.createBody(d);
    d.position = {0.0f, 3.0f, 0.0f};
    const BodyId s2 = f.createBody(d);
    simulate(f, 1.0f);
    f.shiftOrigin(f.body(s1).position, f.body(s1).linearVelocity);
    simulate(f, 1.0f);
    check(length(f.body(s1).position) < 1e-3f && length(f.body(s1).linearVelocity) < 1e-4f,
          "shiftOrigin z prędkością: kula w układzie z nią związanym stoi w miejscu");
    check(std::abs(length(f.body(s2).position - f.body(s1).position) - 3.0f) < 1e-3f, "shiftOrigin: odległość kul bez zmian (argumenty to pola ciała)");
}

// Pole grawitacji ku punktowi (mała "planeta" w środku układu): kula na orbicie kołowej wraca po okrążeniu w pobliże startu.
void gravityField() {
    PhysicsWorld w;
    const float mu = 400.0f;   // przyspieszenie mu / r^2
    w.setGravityField([mu](const Vec3& p) {
        const float r2 = lengthSq(p);
        return p * (-mu / (r2 * std::sqrt(r2)));
    });
    BodyDesc d;
    d.shape = Shape::sphere(0.2f);
    d.linearDamping = 0.0f;
    d.canSleep = false;
    const float r = 10.0f;
    d.position = {r, 0.0f, 0.0f};
    d.linearVelocity = {0.0f, 0.0f, std::sqrt(mu / r)};   // prędkość orbity kołowej
    const BodyId id = w.createBody(d);
    const float period = 2.0f * PI * std::sqrt(r * r * r / mu);
    float minR = 1e9f, maxR = 0.0f;
    const int steps = static_cast<int>(period / PhysicsWorld::kFixedStep + 0.5f);
    for (int i = 0; i < steps; ++i) {
        w.step(PhysicsWorld::kFixedStep);
        minR = std::min(minR, length(w.body(id).position));
        maxR = std::max(maxR, length(w.body(id).position));
    }
    std::printf("       orbita: r od %.3f do %.3f, po okresie %.3f od startu\n", minR, maxR, length(w.body(id).position - d.position));
    check(minR > 9.8f && maxR < 10.2f, "pole grawitacji: orbita kołowa (promień +-2%)");
    check(length(w.body(id).position - d.position) < 0.6f, "pole grawitacji: po okresie kula wraca do startu");
}

// Opór powietrza: spadające ciało osiąga prędkość graniczną v = sqrt(2 m g / (gęstość * dragArea)).
void airDrag() {
    PhysicsWorld w;
    BodyDesc d;
    d.shape = Shape::sphere(0.5f);
    d.mass = 2.0f;
    d.linearDamping = 0.0f;
    d.canSleep = false;
    d.position = {0.0f, 1000.0f, 0.0f};
    const BodyId id = w.createBody(d);
    const float rho = 1.2f, area = 0.4f;
    for (int i = 0; i < 600; ++i) {
        w.applyDrag(id, rho, area);
        w.step(PhysicsWorld::kFixedStep);
    }
    const float expected = std::sqrt(2.0f * 2.0f * 9.81f / (rho * area));
    const float v = -w.body(id).linearVelocity.y;
    std::printf("       prędkość graniczna %.2f (wzór %.2f)\n", v, expected);
    check(std::abs(v - expected) < 0.02f * expected, "opór powietrza: prędkość graniczna zgodna ze wzorem");
    // Wiatr: ciało w spoczynku w poziomie zaczyna płynąć z wiatrem, nie szybciej niż wiatr.
    PhysicsWorld g;
    g.setGravity({});
    d.position = {};
    const BodyId leaf = g.createBody(d);
    for (int i = 0; i < 600; ++i) {
        g.applyDrag(leaf, rho, area, {6.0f, 0.0f, 0.0f});
        g.step(PhysicsWorld::kFixedStep);
    }
    const float vx = g.body(leaf).linearVelocity.x;
    check(vx > 5.0f && vx <= 6.0f + 1e-3f, "opór powietrza: wiatr niesie ciało (do prędkości wiatru)");
}

// Pudła stykające się skrzyżowanymi krawędziami: dolne obrócone o 45° wokół Z (krawędź na górze biegnie wzdłuż Z),
// górne o 45° wokół X (krawędź na dole wzdłuż X). Punkt kontaktu ma leżeć tam, gdzie krawędzie się krzyżują,
// a nie na losowym końcu krawędzi (dawniej wybór końca zależał od zaokrągleń).
void boxEdgeEdgeContact() {
    const Shape box = Shape::box({0.5f, 0.5f, 0.5f});
    const float diag = 0.5f * std::sqrt(2.0f);   // od środka do krawędzi pudła obróconego o 45°
    const Quaternion qa = quaternionFromAxisAngle({0, 0, 1}, PI * 0.25f);
    const Quaternion qb = quaternionFromAxisAngle({1, 0, 0}, PI * 0.25f);
    float worst = 0.0f;
    bool allHit = true;
    for (int k = 0; k < 8; ++k) {
        // Kilka przesunięć wzdłuż krawędzi i lekkie przenikanie - punkt ma iść za skrzyżowaniem.
        const float sx = -0.3f + 0.08f * static_cast<float>(k), sz = 0.25f - 0.06f * static_cast<float>(k);
        Manifold m;
        const bool hit = collideShapes({&box, {sx, 0.0f, 0.0f}, qa}, {&box, {0.0f, 2.0f * diag - 0.01f, sz}, qb}, m);
        allHit = allHit && hit && m.count == 1;
        if (hit && m.count > 0) {
            const Vec3 p = m.points[0].position;
            // Krawędź dolnego pudła: x = sx, wzdłuż Z; krawędź górnego: z = sz, wzdłuż X - krzyżują się w (sx, diag, sz).
            worst = std::max({worst, std::abs(p.x - sx), std::abs(p.z - sz), std::abs(p.y - diag)});
        }
    }
    std::printf("       krawędź-krawędź: największy odstęp punktu od skrzyżowania %.4f\n", worst);
    check(allHit, "pudła krawędź o krawędź: jeden punkt kontaktu");
    check(worst < 0.02f, "pudła krawędź o krawędź: punkt w miejscu skrzyżowania krawędzi");
}

} // namespace

// --- Solver równoległy: kolorowanie grafu kontaktów ---

// Prosta pula wątków do testów: każdy run dzieli zakres na kawałki i liczy je na `threads` wątkach.
class TestTasks : public engine3d::TaskSystem {
public:
    explicit TestTasks(int threads) : threads_(threads) {}
    // Dzieli zakres [0, count) na kawałki po chunkSize; wątki biorą kolejne kawałki atomowym licznikiem (fetch_add).
    void run(int count, int chunkSize, const std::function<void(int, int)>& fn) override {
        std::atomic<int> next{0};
        auto worker = [&]() {
            for (int begin = next.fetch_add(chunkSize); begin < count; begin = next.fetch_add(chunkSize)) fn(begin, std::min(count, begin + chunkSize));
        };
        std::vector<std::thread> pool;
        for (int t = 1; t < threads_; ++t) pool.emplace_back(worker);
        worker();
        for (auto& th : pool) th.join();
    }
    [[nodiscard]] std::size_t threadCount() const override { return static_cast<std::size_t>(threads_); }

private:
    int threads_;
};

// Ściana 12 x 10 skrzyń to JEDNA wyspa (wszystkie się stykają) - podział na wyspy nic tu nie daje, więc solver
// koloruje kontakty. Ściana ma stać, a wynik nie może zależeć od liczby wątków (kolejność kontaktów jest stała).
void coloredSolver() {
    auto build = [](PhysicsWorld& w) {
        addGroundBox(w);
        for (int y = 0; y < 10; ++y) {
            for (int x = 0; x < 12; ++x) {
                BodyDesc d;
                d.mass = 2.0f;
                d.shape = Shape::box({0.4f, 0.4f, 0.4f});
                d.position = {(x - 5.5f) * 0.8f + (y % 2) * 0.4f, 0.4f + y * 0.8f, 0.0f};
                w.createBody(d);
            }
        }
    };
    TestTasks one(1), four(4);
    PhysicsWorld a, b;
    build(a);
    build(b);
    a.setTaskSystem(&one);
    b.setTaskSystem(&four);
    int colors = 0;
    for (int i = 0; i < 180; ++i) {   // 3 s
        a.step(1.0f / 60.0f);
        b.step(1.0f / 60.0f);
        colors = std::max(colors, b.contactColorCount());
    }
    float maxDiff = 0.0f, topY = 0.0f, drift = 0.0f;
    for (size_t i = 0; i < a.bodies().size(); ++i) {
        if (!a.bodies()[i].alive || !a.bodies()[i].isDynamic()) continue;
        maxDiff = std::max(maxDiff, length(a.bodies()[i].position - b.bodies()[i].position));
        topY = std::max(topY, b.bodies()[i].position.y);
        drift = std::max(drift, std::abs(b.bodies()[i].position.z));
    }
    std::printf("  ściana 120 skrzyń, kolorowanie: kolorów %d, różnica 1 vs 4 wątki %.6f, góra y=%.3f, wychylenie %.3f\n", colors,
                maxDiff, topY, drift);
    check(colors > 1, "jedna duża wyspa - solver koloruje kontakty");
    check(maxDiff == 0.0f, "kolorowanie: ten sam wynik na 1 i 4 wątkach");
    check(topY > 7.5f && drift < 0.1f, "ściana 120 skrzyń stoi przy solverze z kolorowaniem");
}

// Solver SIMD (4 kontakty naraz) ma dawać ten sam wynik co zwykły solver z kolorowaniem: kontakty jednego koloru nie
// dzielą ciał dynamicznych, a działania są wykonywane w tej samej kolejności. Mieszanka kształtów, kontakty z różną
// liczbą punktów (puste miejsca w paczkach) i ciało kinematyczne (czytane, nie zapisywane).
void wideSolver() {
    auto build = [](PhysicsWorld& w) {
        addGroundBox(w);
        for (int i = 0; i < 160; ++i) {
            BodyDesc d;
            d.mass = 1.0f + 0.1f * static_cast<float>(i % 7);
            d.shape = i % 3 == 0 ? Shape::sphere(0.4f) : (i % 3 == 1 ? Shape::capsule(0.25f, 0.3f) : Shape::box({0.4f, 0.35f, 0.4f}));
            d.position = {(i % 8) * 0.9f - 3.5f + (i / 8 % 2) * 0.3f, 0.5f + (i / 8) * 0.9f, (i % 3) * 0.2f};
            d.orientation = normalize(Quaternion{0.05f * (i % 5), 0.1f, 0.03f * (i % 4), 1.0f});
            w.createBody(d);
        }
        BodyDesc k;
        k.type = BodyType::Kinematic;
        k.shape = Shape::box({0.5f, 2.0f, 4.0f});
        k.position = {-5.0f, 2.0f, 0.0f};
        k.linearVelocity = {0.8f, 0.0f, 0.0f};   // spychacz wjeżdża w stos
        w.createBody(k);
        // Łańcuch na przegubach kulowych spada na stos: przeguby liczą na bodies_ przed kontaktami w każdej iteracji,
        // więc solver SIMD musi wczytywać od nowa prędkości swoich wierszy ciał (loadWideVelocities).
        BodyId prev = -1;
        for (int i = 0; i < 6; ++i) {
            BodyDesc d;
            d.shape = Shape::box({0.2f, 0.2f, 0.2f});
            d.position = {-1.0f + 0.45f * static_cast<float>(i), 17.0f, 0.1f};
            const BodyId id = w.createBody(d);
            if (prev >= 0) {
                JointDesc j;
                j.type = JointType::Ball;
                j.a = prev;
                j.b = id;
                j.anchor = d.position - Vec3{0.225f, 0.0f, 0.0f};
                w.createJoint(j);
            }
            prev = id;
        }
    };
    // Trzy światy: AVX2 (8 kontaktów jedną instrukcją, jeśli procesor go ma), SSE (dwie połówki po 4) i zwykły solver.
    // Wszystkie muszą dać bit w bit ten sam wynik - warianty różnią się tylko szerokością rejestru.
    TestTasks tasks(4);
    PhysicsWorld wide, sse, scalar;
    build(wide);
    build(sse);
    build(scalar);
    for (PhysicsWorld* w : {&wide, &sse, &scalar}) {
        w->setTaskSystem(&tasks);
        w->parallelSolver = PhysicsWorld::ParallelSolver::Coloring;
    }
    sse.simdLanes = 4;
    scalar.simdSolver = false;
    for (int i = 0; i < 240; ++i) {   // 4 s
        wide.step(1.0f / 60.0f);
        sse.step(1.0f / 60.0f);
        scalar.step(1.0f / 60.0f);
    }
    float maxDiff = 0.0f, sseDiff = 0.0f;
    for (size_t i = 0; i < wide.bodies().size(); ++i) {
        maxDiff = std::max(maxDiff, length(wide.bodies()[i].position - scalar.bodies()[i].position));
        sseDiff = std::max(sseDiff, length(sse.bodies()[i].position - scalar.bodies()[i].position));
    }
    std::printf("       solver SIMD (%d torów, procesor: %s) vs zwykły: różnica %.8f, SSE vs zwykły: %.8f, kolorów %d\n",
                wide.wideLanes(), engine3d::cpuFeatures().describe().c_str(), maxDiff, sseDiff, wide.contactColorCount());
    check(maxDiff == 0.0f, "solver SIMD (szerokość wg procesora): ten sam wynik co zwykły solver z kolorowaniem");
    check(sseDiff == 0.0f, "solver SIMD SSE (2 x 4 tory): ten sam wynik co zwykły solver z kolorowaniem");
}

// Ciepły start na terenie: kontakty z terenem są wplecione między pary ciał (lista posortowana kluczem pary), a kontakty
// z poprzedniego kroku znajduje jedno przejście obu list. Rząd stykających się skrzyń na terenie plus piramidka - leżące
// spokojnie ciała muszą dopasować (prawie) każdy punkt kontaktu, i z terenem, i między sobą.
void warmStartTerrain() {
    PhysicsWorld w;
    w.setTerrain([](float, float) { return 0.0f; });
    for (int i = 0; i < 12; ++i) {
        BodyDesc d;
        d.canSleep = false;
        d.shape = Shape::box({0.5f, 0.5f, 0.5f});
        d.position = {static_cast<float>(i) * 1.0f - 6.0f, 0.5f, 0.0f};   // ściany sąsiadów stykają się
        w.createBody(d);
    }
    for (int i = 0; i < 4; ++i) {   // druga warstwa na rzędzie: pary z teren-kontaktami i bez
        BodyDesc d;
        d.canSleep = false;
        d.shape = i % 2 == 0 ? Shape::box({0.45f, 0.45f, 0.45f}) : Shape::sphere(0.45f);
        d.position = {static_cast<float>(i) * 2.0f - 5.5f, 1.46f, 0.0f};
        w.createBody(d);
    }
    simulate(w, 2.0f);
    int points = 0, terrainPoints = 0;
    for (const ContactInfo& c : w.contactInfos()) {
        ++points;
        if (c.b == kTerrainBody) ++terrainPoints;
    }
    std::printf("       ciepły start na terenie: dopasowane %d z %d punktów (z terenem %d)\n", w.warmStartedPoints(), points, terrainPoints);
    check(terrainPoints > 0 && points > terrainPoints, "ciepły start: są kontakty z terenem i między ciałami");
    check(w.warmStartedPoints() * 10 >= points * 9, "ciepły start: leżące ciała dopasowują punkty z poprzedniego kroku (też z terenem)");
}

// Pamięć kolizji par (contactCaching): ściana skrzyń stojąca kilka sekund. Pary pudło-pudło biorą punkty z pamięci,
// a wynik ma być prawie taki sam jak z pełnym testem w każdym podkroku - bez dodatkowego dryfu ściany w bok (zamrożone
// punkty bez odświeżania co krok przesuwały ścianę o kilka-kilkanaście cm) i bez zapadania.
void contactCache() {
    auto build = [](PhysicsWorld& w) {
        addGroundBox(w);
        for (int i = 0; i < 360; ++i) {   // 30 rzędów - dryf bez odświeżania pamięci widać dopiero w wysokiej ścianie
            const int row = i / 12, col = i % 12;
            BodyDesc d;
            d.canSleep = false;
            d.shape = Shape::box({0.4f, 0.4f, 0.4f});
            d.position = {static_cast<float>(col) * 0.81f + static_cast<float>(row % 2) * 0.4f, 0.4f + static_cast<float>(row) * 0.8f, 0.0f};
            w.createBody(d);
        }
    };
    PhysicsWorld cached, full;
    build(cached);
    build(full);
    full.contactCaching = false;
    int reused = 0;
    for (int i = 0; i < 60 * 5; ++i) {
        cached.step(1.0f / 60.0f);
        full.step(1.0f / 60.0f);
        reused = std::max(reused, cached.cachedPairs());
    }
    Vec3 meanCached{}, meanFull{};
    float maxDiff = 0.0f;
    const auto count = static_cast<float>(cached.bodies().size());
    for (size_t i = 0; i < cached.bodies().size(); ++i) {
        meanCached += cached.bodies()[i].position * (1.0f / count);
        meanFull += full.bodies()[i].position * (1.0f / count);
        maxDiff = std::max(maxDiff, length(cached.bodies()[i].position - full.bodies()[i].position));
    }
    std::printf("       pamięć kolizji: par z pamięci %d, średnie położenie różni się o %.5f, największa różnica %.5f, z = %.5f (pełny test: %.5f)\n",
                reused, length(meanCached - meanFull), maxDiff, meanCached.z, meanFull.z);
    check(reused > 100, "pamięć kolizji: stojące pary pudeł nie liczą kolizji od nowa");
    // Wysoka ściana pełznie trochę także przy pełnym teście (ok. 2 cm w 5 s) - porównujemy z nim. Bez odświeżania pamięci
    // co krok różnica średniego położenia wynosiła 8,6 cm, z odświeżaniem ok. 0,4 cm.
    check(length(meanCached - meanFull) < 0.015f && maxDiff < 0.05f, "pamięć kolizji: ściana stoi jak przy pełnym teście");
    check(std::abs(meanCached.z - meanFull.z) < 0.015f, "pamięć kolizji: ściana nie dryfuje w bok bardziej niż przy pełnym teście");
}

// Trwała lista par fazy szerokiej: pary muszą powstać po każdej zmianie grubego AABB - nowe ciało w slocie
// po usuniętym, ciało statyczne zamienione na dynamiczne (wcześniej bez par z innymi statycznymi), teleport.
// Do tego wynik niezależny od liczby wątków (faza wąska w paczkach par, scalanych po kolei).
void broadphasePairs() {
    PhysicsWorld w;
    BodyDesc shelf;
    shelf.type = BodyType::Static;
    shelf.shape = Shape::box({2.0f, 0.2f, 2.0f});
    shelf.position = {0.0f, 3.0f, 0.0f};
    w.createBody(shelf);
    BodyDesc crate;
    crate.type = BodyType::Static;
    crate.shape = Shape::box({0.4f, 0.4f, 0.4f});
    crate.position = {0.0f, 3.6f, 0.0f};   // leży na półce, ale jako statyczna nie ma z nią pary
    const BodyId crateId = w.createBody(crate);
    simulate(w, 0.2f);
    w.setBodyType(crateId, BodyType::Dynamic, 1.0f);
    simulate(w, 1.0f);
    check(w.body(crateId).position.y > 3.4f, "pary: ciało statyczne zmienione na dynamiczne leży na półce");

    BodyDesc ball;
    ball.shape = Shape::sphere(0.3f);
    ball.position = {20.0f, 1.0f, 0.0f};
    const BodyId first = w.createBody(ball);
    simulate(w, 0.1f);
    w.destroyBody(first);
    ball.position = {0.0f, 5.0f, 0.0f};   // nowe ciało (ten sam slot) spada na skrzynię
    const BodyId second = w.createBody(ball);
    simulate(w, 1.5f);
    check(w.body(second).position.y > 4.0f, "pary: nowe ciało w zwolnionym slocie zatrzymuje się na skrzyni");

    w.setTransform(crateId, {0.0f, 3.6f, 1.2f}, {0.0f, 0.0f, 0.0f, 1.0f});   // przestawiona obok kuli
    simulate(w, 1.0f);
    check(w.body(crateId).position.y > 3.4f, "pary: przestawiona skrzynia nadal leży na półce");

    auto build = [](PhysicsWorld& world) {
        addGroundBox(world);
        for (int i = 0; i < 300; ++i) {
            BodyDesc d;
            d.shape = i % 3 == 0 ? Shape::sphere(0.4f) : (i % 3 == 1 ? Shape::capsule(0.25f, 0.3f) : Shape::box({0.4f, 0.35f, 0.4f}));
            d.position = {(i % 10) * 0.9f - 4.5f, 0.5f + (i / 10) * 0.9f, (i % 4) * 0.25f};
            d.orientation = normalize(Quaternion{0.05f * (i % 5), 0.1f, 0.03f * (i % 4), 1.0f});
            world.createBody(d);
        }
    };
    TestTasks tasks(4);
    PhysicsWorld single, threaded;
    build(single);
    build(threaded);
    threaded.setTaskSystem(&tasks);
    for (int i = 0; i < 180; ++i) {
        single.step(1.0f / 60.0f);
        threaded.step(1.0f / 60.0f);
    }
    float maxDiff = 0.0f;
    for (size_t i = 0; i < single.bodies().size(); ++i) {
        maxDiff = std::max(maxDiff, length(single.bodies()[i].position - threaded.bodies()[i].position));
    }
    std::printf("       faza szeroka: 1 wątek vs 4 wątki - różnica położeń %.8f\n", maxDiff);
    check(maxDiff == 0.0f, "pary: ten sam wynik na jednym wątku i na wielu");
}

// --- Liny i tkaniny XPBD (physics/cloth.h) ---

// Krok tkanin i świata jak w grze: tkaniny przed światem.
void simulateCloth(PhysicsWorld& w, std::vector<Cloth*> cloths, float seconds) {
    const int steps = static_cast<int>(seconds / PhysicsWorld::kFixedStep + 0.5f);
    for (int i = 0; i < steps; ++i) {
        for (Cloth* c : cloths) c->step(PhysicsWorld::kFixedStep, w);
        w.step(PhysicsWorld::kFixedStep);
    }
}

// Rozpad Voronoi: odłamki wypełniają bryłę (objętość, każdy punkt w dokładnie jednym odłamku), drobne przy uderzeniu,
// ten sam podział przy tym samym ziarnie; rozbite ciało zachowuje masę i pęd, odłamki leżą spokojnie na ziemi.
void fractureTests() {
    const Shape box = Shape::box({1.0f, 0.5f, 0.25f});
    FractureSettings fs;
    fs.pieces = 16;
    fs.minVolumeFraction = 0.0f;
    const Vec3 impact{0.9f, 0.4f, 0.25f};
    const auto pieces = voronoiFracture(box, impact, fs);
    float volume = 0.0f;
    int outerFaces = 0, innerFaces = 0;
    for (const auto& p : pieces) {
        volume += p.volume;
        for (bool o : p.outerFace) (o ? outerFaces : innerFaces)++;
    }
    // Rozłączność: losowe punkty bryły - w ilu odłamkach leży każdy.
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    int wrong = 0;
    const int samples = 4000;
    for (int i = 0; i < samples; ++i) {
        const Vec3 q{u(rng) * 0.98f, u(rng) * 0.49f, u(rng) * 0.24f};
        int inside = 0;
        for (const auto& p : pieces) inside += p.hull->contains(q - p.center) ? 1 : 0;
        wrong += inside != 1 ? 1 : 0;
    }
    float nearVol = 0.0f, farVol = 0.0f;
    int nearN = 0, farN = 0;
    for (const auto& p : pieces) {
        if (length(p.center - impact) < 0.6f) { nearVol += p.volume; ++nearN; }
        else { farVol += p.volume; ++farN; }
    }
    std::printf("       rozpad: %zu odłamków, objętość %.4f / 1.0000, ściany zewn. %d, przełomu %d, punkty poza jednym odłamkiem %d/%d, "
                "średnio przy uderzeniu %.4f (%d), dalej %.4f (%d)\n", pieces.size(), volume, outerFaces, innerFaces, wrong, samples,
                nearN ? nearVol / nearN : 0.0f, nearN, farN ? farVol / farN : 0.0f, farN);
    check(pieces.size() >= 12, "rozpad: co najmniej 12 odłamków z 16 zarodków");
    check(std::abs(volume - 1.0f) < 0.01f, "rozpad: odłamki razem mają objętość bryły");
    check(wrong <= samples / 200, "rozpad: odłamki się nie nakładają i nie zostawiają szczelin");
    check(outerFaces > 0 && innerFaces > 0, "rozpad: ściany zewnętrzne i przełomy rozpoznane");
    check(nearN > 0 && farN > 0 && nearVol / nearN < farVol / farN, "rozpad: przy uderzeniu odłamki są drobniejsze");
    {   // Koszt: średnio z 50 podziałów na 14 odłamków (jak w 12_physics).
        FractureSettings f14 = fs;
        f14.pieces = 14;
        const auto t0 = std::chrono::steady_clock::now();
        size_t made = 0;
        for (int i = 0; i < 50; ++i) {
            f14.seed = static_cast<uint32_t>(i + 1);
            made += voronoiFracture(box, impact, f14).size();
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 50.0;
        std::printf("       rozpad: %.3f ms na podział (14 zarodków, średnio %.1f odłamków)\n", ms, static_cast<double>(made) / 50.0);
    }
    const auto again = voronoiFracture(box, impact, fs);
    bool same = again.size() == pieces.size();
    for (size_t i = 0; same && i < again.size(); ++i) same = length(again[i].center - pieces[i].center) < 1e-6f;
    check(same, "rozpad: to samo ziarno daje ten sam podział");
    // Otoczka wypukła jako źródło (kryształ - ośmiościan).
    {
        auto hull = ConvexHull::create({{1, 0, 0}, {-1, 0, 0}, {0, 1.5f, 0}, {0, -1.5f, 0}, {0, 0, 1}, {0, 0, -1}});
        const auto hp = voronoiFracture(Shape::convex(hull), {0, 1.2f, 0}, fs);
        float hv = 0.0f;
        for (const auto& p : hp) hv += p.volume;
        std::printf("       rozpad otoczki: %zu odłamków, objętość %.4f / %.4f\n", hp.size(), hv, hull->volume());
        check(hp.size() >= 10 && std::abs(hv - hull->volume()) < 0.01f * hull->volume(), "rozpad: otoczka wypukła dzieli się bez strat");
    }
    // Ciało w świecie: masa i pęd zachowane (bez rozrzutu), odłamki spadają na ziemię i się uspokajają.
    {
        PhysicsWorld w;
        addGroundBox(w);
        BodyDesc d;
        d.shape = box;
        d.mass = 12.0f;
        d.position = {0, 2, 0};
        d.linearVelocity = {3, 0, 1};
        const BodyId id = w.createBody(d);
        FractureSettings f2 = fs;
        f2.burstSpeed = 0.0f;
        f2.minVolumeFraction = 0.002f;
        const auto bodies = fractureBody(w, id, {0, 2.5f, 0}, f2);
        float mass = 0.0f;
        Vec3 momentum{};
        for (const auto& b : bodies) {
            const float m = 1.0f / w.body(b.body).invMass;
            mass += m;
            momentum += w.body(b.body).linearVelocity * m;
        }
        std::printf("       rozbite ciało: %zu odłamków, masa %.3f / 12, pęd (%.3f, %.3f, %.3f) / (36, 0, 12), stare ciało %s\n",
                    bodies.size(), mass, momentum.x, momentum.y, momentum.z,
                    w.bodyCount() == static_cast<int>(bodies.size()) + 1 ? "usunięte" : "jest");
        // Slot usuniętego ciała może dostać pierwszy odłamek - liczymy ciała, nie sprawdzamy id.
        check(w.bodyCount() == static_cast<int>(bodies.size()) + 1 && std::abs(mass - 12.0f) < 1e-3f && length(momentum - Vec3{36, 0, 12}) < 1e-2f,
              "rozpad ciała: masa i pęd zachowane, stare ciało usunięte");
        for (int i = 0; i < 300; ++i) w.step(PhysicsWorld::kFixedStep);
        float minY = 1e9f, maxV = 0.0f;
        for (const auto& b : bodies) {
            const RigidBody& rb = w.body(b.body);
            for (const Vec3& v : rb.shape.hull->vertices()) minY = std::min(minY, rb.position.y + rotateVector(rb.orientation, v).y);
            maxV = std::max(maxV, length(rb.linearVelocity));
        }
        std::printf("       odłamki po 5 s: najniżej %.3f, największa prędkość %.3f\n", minY, maxV);
        check(minY > -0.05f && maxV < 0.1f, "rozpad ciała: odłamki leżą spokojnie na ziemi");
    }
}

// Chwyt tkaniny: promień trafia w środek, ciągnięcie w górę podnosi materiał, ale z zaczepów go nie wyrywa;
// po puszczeniu tkanina opada. Lina: promień trafia w odcinek.
void clothGrabTests() {
    PhysicsWorld w;
    Cloth sheet = Cloth::sheet({-1, 2, -1}, {2, 0, 0}, {0, 0, 2}, 11, 11, 1.0f);
    for (const int k : {sheet.index(0, 0), sheet.index(10, 0), sheet.index(0, 10), sheet.index(10, 10)}) sheet.pin(k, sheet.position(k));
    simulateCloth(w, {&sheet}, 3.0f);
    const ClothRayHit hit = sheet.raycast({0.05f, 5, 0.05f}, {0, -1, 0}, 20.0f);
    const float restY = hit.hit ? sheet.position(hit.particle).y : 0.0f;
    sheet.grab(hit.particle, {0, 4, 0});
    simulateCloth(w, {&sheet}, 2.0f);
    const float pulledY = hit.hit ? sheet.position(hit.particle).y : 0.0f;
    float cornerMove = 0.0f;
    for (const int k : {sheet.index(0, 0), sheet.index(10, 10)}) cornerMove = std::max(cornerMove, std::abs(sheet.position(k).y - 2.0f));
    sheet.release();
    simulateCloth(w, {&sheet}, 3.0f);
    const float releasedY = hit.hit ? sheet.position(hit.particle).y : 0.0f;
    std::printf("       chwyt tkaniny: trafienie %d (cząstka %d, odl. %.2f), środek y %.2f -> ciągnięty %.2f -> puszczony %.2f, rogi %.3f\n",
                hit.hit, hit.particle, hit.distance, restY, pulledY, releasedY, cornerMove);
    check(hit.hit && hit.particle == sheet.index(5, 5), "chwyt: promień trafia cząstkę na środku tkaniny");
    check(pulledY > restY + 0.5f && pulledY < 4.0f, "chwyt: tkanina naciąga się w stronę celownika");
    check(cornerMove < 1e-3f, "chwyt: przypięte rogi zostają na miejscu");
    check(std::abs(releasedY - restY) < 0.05f, "chwyt: puszczona tkanina wraca na miejsce");
    Cloth rope = Cloth::rope({0, 5, 0}, {0, 2, 0}, 10, 1.0f);
    const ClothRayHit rh = rope.raycast({-3, 3.5f, 0.03f}, {1, 0, 0}, 20.0f);
    check(rh.hit && std::abs(rh.distance - 3.0f) < 0.1f && std::abs(rope.position(rh.particle).y - 3.5f) < 0.2f, "chwyt: promień trafia w linę");
}

// Testy lin i tkanin XPBD: lina wisi i się nie rozciąga, trzyma skrzynię, tkanina nie przenika kuli ani podłogi,
// hamak łapie skrzynię, flaga odchyla się z wiatrem.
void clothTests() {
    // Lina przypięta za koniec opada i wisi pionowo, nie rozciąga się.
    {
        PhysicsWorld w;
        Cloth rope = Cloth::rope({0, 10, 0}, {4, 10, 0}, 20, 2.0f);
        rope.pin(0, {0, 10, 0});
        simulateCloth(w, {&rope}, 20.0f);
        const Vec3 end = rope.position(rope.particleCount() - 1);
        std::printf("       lina: koniec (%.3f, %.3f, %.3f), długość %.3f / %.3f\n", end.x, end.y, end.z, rope.currentLength(), rope.restLength());
        check(std::abs(end.x) < 0.05f && std::abs(end.y - 6.0f) < 0.1f, "lina: wisi pionowo pod zaczepem");
        check(rope.currentLength() < rope.restLength() * 1.01f, "lina: nierozciągliwa (do 1%)");
        check(length(rope.velocity(rope.particleCount() - 1)) < 0.05f, "lina: uspokaja się");
    }
    // Skrzynia 20 kg na linie 3 m: zaczep dwustronny - skrzynia wisi pod punktem, lina nie pęka.
    {
        PhysicsWorld w;
        BodyDesc d;
        d.mass = 20.0f;
        d.shape = Shape::box({0.3f, 0.3f, 0.3f});
        d.position = {1.0f, 7.0f, 0.0f};
        const BodyId box = w.createBody(d);
        Cloth rope = Cloth::rope({0, 10, 0}, {1.0f, 7.3f, 0}, 16, 0.5f);
        rope.pin(0, {0, 10, 0});
        rope.attach(rope.particleCount() - 1, box, {0, 0.3f, 0});
        simulateCloth(w, {&rope}, 10.0f);
        const RigidBody& b = w.body(box);
        const float hang = std::hypot(b.position.x, b.position.z);
        std::printf("       skrzynia na linie: x=%.3f y=%.3f, długość liny %.3f / %.3f\n", b.position.x, b.position.y, rope.currentLength(), rope.restLength());
        check(hang < 0.15f && b.position.y > 6.2f && b.position.y < 6.9f, "lina trzyma skrzynię 20 kg pod zaczepem");
        check(rope.currentLength() < rope.restLength() * 1.05f, "lina ze skrzynią rozciąga się najwyżej o 5%");
    }
    // Tkanina spada na kulę: nie przenika jej (każda cząstka poza kulą o promień cząstki), drapuje się wokół.
    {
        PhysicsWorld w;
        addGroundBox(w);
        BodyDesc s;
        s.type = BodyType::Static;
        s.shape = Shape::sphere(1.0f);
        s.position = {0, 1.0f, 0};
        w.createBody(s);
        Cloth cloth = Cloth::sheet({-1.5f, 2.5f, -1.5f}, {3, 0, 0}, {0, 0, 3}, 20, 20, 1.0f);
        simulateCloth(w, {&cloth}, 4.0f);
        float inside = 0.0f, lowest = 1e9f;
        for (const Vec3& p : cloth.positions()) {
            inside = std::max(inside, 1.0f - length(p - Vec3{0, 1.0f, 0}));
            lowest = std::min(lowest, p.y);
        }
        const Vec3 top = cloth.position(cloth.index(10, 10));
        std::printf("       tkanina na kuli: największe wejście w kulę %.3f, środek y=%.3f, najniżej %.3f\n", inside, top.y, lowest);
        check(inside < 0.03f, "tkanina nie przenika kuli");
        check(top.y > 1.95f && top.y < 2.2f, "środek tkaniny leży na szczycie kuli");
        check(lowest > -0.03f, "tkanina nie przenika podłogi");
    }
    // Hamak: tkanina przypięta w 4 rogach łapie skrzynię 5 kg - skrzynia zatrzymuje się nad ziemią, tkanina ugina się.
    {
        PhysicsWorld w;
        addGroundBox(w);
        Cloth hammock = Cloth::sheet({-1.5f, 2, -1}, {3, 0, 0}, {0, 0, 2}, 24, 16, 1.5f);
        for (const int k : {hammock.index(0, 0), hammock.index(23, 0), hammock.index(0, 15), hammock.index(23, 15)})
            hammock.pin(k, hammock.position(k));
        BodyDesc d;
        d.mass = 5.0f;
        d.shape = Shape::box({0.25f, 0.25f, 0.25f});
        d.position = {0, 3.5f, 0};
        const BodyId box = w.createBody(d);
        simulateCloth(w, {&hammock}, 10.0f);
        // Ostatnie 2 s: rozrzut wysokości skrzyni (prędkość po kroku świata zawiera g * dt, więc nie mówi, czy stoi).
        float lo = 1e9f, hi = -1e9f;
        for (int i = 0; i < 120; ++i) {
            simulateCloth(w, {&hammock}, PhysicsWorld::kFixedStep);
            lo = std::min(lo, w.body(box).position.y);
            hi = std::max(hi, w.body(box).position.y);
        }
        const RigidBody& b = w.body(box);
        std::printf("       hamak: skrzynia y=%.3f (rozrzut %.3f w 2 s), kontaktów %d\n", b.position.y, hi - lo, hammock.contactCount());
        check(b.position.y > 1.0f && b.position.y < 2.2f, "hamak łapie skrzynię nad ziemią i ugina się");
        check(hi - lo < 0.03f, "skrzynia w hamaku leży spokojnie");
    }
    // Wiatr: flaga przypięta krawędzią do masztu odchyla się z wiatrem.
    {
        PhysicsWorld w;
        Cloth flag = Cloth::sheet({0, 5, 0}, {0, 0, 1.5f}, {0, -1.0f, 0}, 16, 10, 0.4f);
        for (int j = 0; j < 10; ++j) flag.pin(flag.index(0, j), flag.position(flag.index(0, j)));
        flag.settings().wind = {8.0f, 0, 0};
        simulateCloth(w, {&flag}, 5.0f);
        float meanX = 0.0f;
        for (const Vec3& p : flag.positions()) meanX += p.x;
        meanX /= static_cast<float>(flag.particleCount());
        std::printf("       flaga: średnie odchylenie z wiatrem %.3f m\n", meanX);
        check(meanX > 0.3f, "flaga odchyla się z wiatrem");
    }
}

// Wszystkie testy fizyki po kolei; na końcu liczba błędów (kod wyjścia != 0 przy błędzie).
int main() {
    sphereRestsOnTerrain();
    boxRestsStable();
    boxStackHolds();
    restitutionBounce();
    frictionStopsSliding();
    headOnCollision();
    raycasts();
    lockedCapsuleOnSlope();
    eulerRoundTrip();
    impulseAtPointSpins();
    capsuleTopples();
    ragdollFallsAndRests();
    shapeCasts();
    characterController();
    continuousCollision();
    warmStartStack();
    boxContactPoints();
    islands();
    kinematicCrush();
    triggers();
    buoyancy();
    analyticBuoyancy();
    jointTypes();
    breakableJoints();
    newtonsCradle();
    doubleRopeCradle();
    projectileMotion();
    pendulumPeriod();
    springPeriod();
    bounceRestitution();
    aabbTree();
    broadphaseTree();
    tallTower();
    clothTests();
    clothGrabTests();
    fractureTests();
    sleepingDomino();
    triangleMeshes();
    convexHulls();
    compoundShapes();
    vehicles();
    splitImpulse();
    coloredSolver();
    wideSolver();
    broadphasePairs();
    warmStartTerrain();
    contactCache();
    originShift();
    gravityField();
    airDrag();
    boxEdgeEdgeContact();
    std::printf("physics_tests: błędów %d\n", failures);
    return failures == 0 ? 0 : 1;
}
