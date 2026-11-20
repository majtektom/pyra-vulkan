// Testy własnego silnika fizyki (engine/physics) - bez okna, bez GPU.
// Każdy test buduje mały świat, symuluje kilka sekund i sprawdza wynik, który da się przewidzieć.
#include <cmath>
#include <cstdio>

#include "core/math.h"
#include "physics/physics_world.h"
#include "physics/ragdoll.h"

using namespace engine3d;
using namespace engine3d::physics;

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "[ OK ]" : "[BŁĄD]", what);
    if (!ok) ++failures;
}

void simulate(PhysicsWorld& w, float seconds) {
    const int steps = static_cast<int>(seconds / PhysicsWorld::kFixedStep + 0.5f);
    for (int i = 0; i < steps; ++i) w.step(PhysicsWorld::kFixedStep);
}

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
} // namespace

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
    std::printf("physics_tests: błędów %d\n", failures);
    return failures == 0 ? 0 : 1;
}
