#pragma once
/**
 * physics_world.h - świat fizyki: ciała sztywne, zderzenia, grawitacja, teren, zapytania.
 *
 *   PhysicsWorld physics;
 *   physics.setTerrain([&](float x, float z) { return terrain.getHeight(x, z); });
 *   BodyDesc crate;
 *   crate.shape = Shape::box({1, 1, 1});
 *   crate.position = {0, 50, 0};
 *   crate.mass = 20.0f;
 *   BodyId id = physics.createBody(crate);
 *   ...
 *   physics.step(dt);                          // co klatkę (wewnątrz stały krok 1/60 s)
 *   Vec3 p = physics.body(id).position;        // stan do narysowania
 *   physics.applyImpulse(id, {0, 0, 300});     // kopnięcie
 *
 * Krok symulacji (substep, stałe 1/60 s - wynik nie zależy od FPS):
 *   1. prędkości: grawitacja, siły, tłumienie,
 *   2. faza szeroka: prostopadłościany otaczające (AABB) posortowane po osi X, pary nakładające się ("sweep"),
 *   3. faza wąska: kontakty par (collision.h) i kontakty z terenem,
 *   4. solver: impulsy w punktach kontaktu (Sequential Impulses) - odbicie i tarcie Coulomba, 10 iteracji,
 *   5. pozycje i obroty z prędkości, potem wypchnięcie przenikających ciał (korekta położenia),
 *   6. usypianie ciał, które od 0,5 s prawie się nie ruszają (obudzi je zderzenie albo impuls).
 *
 * PhysicsWorld jest zwykłą wartością (kopiowalną) - nie trzyma wskaźników do gry ani callbacków z `this`;
 * zdarzenia zderzeń odczytuje się po kroku (contactEvents).
 */
#include <functional>
#include <vector>

#include "physics/collision.h"
#include "physics/physics_types.h"

namespace engine3d::physics {

// Ciało sztywne: stan (pozycja, obrót, prędkości) i stałe (masa, bezwładność, materiał).
struct RigidBody {
    bool alive = false;
    BodyType type = BodyType::Dynamic;
    Shape shape;
    Vec3 position{};
    Quaternion orientation{0.0f, 0.0f, 0.0f, 1.0f};
    Vec3 linearVelocity{};
    Vec3 angularVelocity{};
    Vec3 force{};                 // suma sił z bieżącego kroku (zerowana po kroku)
    float invMass = 0.0f;         // 0 = nieskończona masa (statyczne, kinematyczne)
    Vec3 invInertiaLocal{};       // odwrotność głównych momentów bezwładności w układzie ciała
    float friction = 0.6f;
    float restitution = 0.1f;
    float linearDamping = 0.05f;
    float angularDamping = 0.1f;
    float gravityScale = 1.0f;
    bool lockRotation = false;
    bool canSleep = true;
    bool sleeping = false;
    float sleepTimer = 0.0f;
    bool onGround = false;        // kontakt z terenem albo czymś pod spodem w ostatnim kroku (postacie)
    uint32_t layer = 1u;
    uint32_t collidesWith = ~0u;
    int collisionGroup = 0;
    int userId = -1;

    [[nodiscard]] bool isDynamic() const { return type == BodyType::Dynamic; }
};

class PhysicsWorld {
public:
    // --- Ciała ---
    BodyId createBody(const BodyDesc& desc);
    void destroyBody(BodyId id);
    [[nodiscard]] bool valid(BodyId id) const { return id >= 0 && id < static_cast<int>(bodies_.size()) && bodies_[id].alive; }
    [[nodiscard]] RigidBody& body(BodyId id) { return bodies_[id]; }
    [[nodiscard]] const RigidBody& body(BodyId id) const { return bodies_[id]; }
    [[nodiscard]] const std::vector<RigidBody>& bodies() const { return bodies_; }
    [[nodiscard]] int bodyCount() const;

    // --- Sterowanie ---
    void applyImpulse(BodyId id, const Vec3& impulse);                       // w środku masy
    void applyImpulseAt(BodyId id, const Vec3& impulse, const Vec3& point);  // w punkcie (też obrót)
    void applyForce(BodyId id, const Vec3& force);                           // przez bieżący krok
    void setVelocity(BodyId id, const Vec3& velocity);
    void setTransform(BodyId id, const Vec3& position, const Quaternion& orientation);
    void wake(BodyId id);
    // Zmiana blokady obrotu (np. pokonany przeciwnik: postać przestaje "stać" i może się przewrócić).
    void setRotationLocked(BodyId id, bool locked);
    // Zmiana rodzaju ciała, np. postać kinematyczna (prowadzi ją gra) -> dynamiczna (pada bezwładnie po śmierci).
    void setBodyType(BodyId id, BodyType type, float mass);
    // Warstwa ciała i maska warstw, z którymi się zderza.
    void setCollisionFilter(BodyId id, uint32_t layer, uint32_t collidesWith);

    // --- Przeguby (ragdoll) ---
    JointId createJoint(const JointDesc& desc);
    void destroyJoint(JointId id);
    [[nodiscard]] bool validJoint(JointId id) const { return id >= 0 && id < static_cast<int>(joints_.size()) && joints_[id].alive; }
    // Odległość między punktami przegubu w obu ciałach (0 = idealnie złączone) - diagnostyka i testy.
    [[nodiscard]] float jointError(JointId id) const;

    // --- Świat ---
    void setGravity(const Vec3& g) { gravity_ = g; }
    [[nodiscard]] const Vec3& gravity() const { return gravity_; }
    // Teren jako pole wysokości (pusta funkcja = bez terenu).
    void setTerrain(HeightFunction height) { terrain_ = std::move(height); }
    [[nodiscard]] bool hasTerrain() const { return static_cast<bool>(terrain_); }

    // Symulacja o dt sekund: stałe kroki 1/60 s (resztę przenosi na następne wywołanie), najwyżej 8 na raz.
    void step(float dt);
    static constexpr float kFixedStep = 1.0f / 60.0f;

    // --- Zapytania ---
    // Pierwsze trafienie promienia (kierunek nie musi być znormalizowany). mask - warstwy ciał do sprawdzenia.
    [[nodiscard]] RaycastHit raycast(const Vec3& origin, const Vec3& direction, float maxDistance,
                                     uint32_t mask = ~0u, bool includeTerrain = true) const;
    // Ciała, których kształt przecina kulę (np. zasięg wybuchu, kopnięcia).
    [[nodiscard]] std::vector<BodyId> overlapSphere(const Vec3& center, float radius, uint32_t mask = ~0u) const;
    // Zderzenia z ostatniego wywołania step (impuls większy niż minImpulse).
    [[nodiscard]] const std::vector<ContactEvent>& contactEvents() const { return events_; }
    void setContactEventThreshold(float minImpulse) { eventThreshold_ = minImpulse; }

    // Parametry solvera (domyślne wystarczą większości gier).
    int solverIterations = 10;
    float penetrationSlop = 0.02f;     // przenikanie tolerowane bez korekty (mniej drgań w spoczynku)
    float correctionFactor = 0.6f;     // jaka część przenikania jest usuwana w jednym kroku
    float sleepLinearSpeed = 0.15f;
    float sleepAngularSpeed = 0.15f;
    float sleepDelay = 0.5f;

private:
    struct SolverPoint {
        Vec3 rA, rB;              // od środków mas do punktu kontaktu
        Vec3 tangent[2];
        float normalMass = 0.0f, tangentMass[2] = {0.0f, 0.0f};
        float bias = 0.0f;        // prędkość odbicia (restitution)
        float normalImpulse = 0.0f, tangentImpulse[2] = {0.0f, 0.0f};
        float depth = 0.0f;
        Vec3 position;
    };
    struct SolverContact {
        BodyId a, b;              // b może być kTerrainBody
        Vec3 normal;
        float friction, restitution;
        int pointCount = 0;
        SolverPoint points[4];
    };

    // Przegub: punkty i osie w układach ciał + dane solvera z bieżącego kroku.
    struct Joint {
        bool alive = false;
        BodyId a = -1, b = -1;
        Vec3 localA, localB;          // punkt przegubu w układach A i B
        Vec3 axisA, axisB;            // oś stożka w układach A i B
        float swingLimit = 3.2f;
        float friction = 0.0f;
        // solver
        Vec3 rA, rB;
        Vec3 kInv[3];                 // odwrotność macierzy masy efektywnej 3x3 (wiersze)
        Vec3 bias, impulse;
        bool swingActive = false;
        Vec3 swingAxis;
        float swingMass = 0.0f, swingBias = 0.0f, swingImpulse = 0.0f;
        float frictionMass = 0.0f, maxFriction = 0.0f;
        Vec3 frictionImpulse;
    };

    void substep(float h);
    void prepareJoints(float h);
    void solveJoints();
    void correctJoints();
    void integrateVelocities(float h);
    void detectContacts();
    void prepareContacts(float h);
    void solveVelocities();
    void integratePositions(float h);
    void correctPositions();
    void updateSleep(float h);
    void addContact(const Manifold& m);
    void computeMassProperties(RigidBody& b, float mass) const;
    [[nodiscard]] Vec3 applyInvInertia(const RigidBody& b, const Vec3& v) const;   // I^-1 w świecie razy v
    [[nodiscard]] Vec3 velocityAt(BodyId id, const Vec3& r) const;
    void applyImpulsePair(SolverContact& c, const SolverPoint& p, const Vec3& impulse);
    [[nodiscard]] bool canCollide(const RigidBody& a, const RigidBody& b) const;
    [[nodiscard]] ShapeInstance instance(const RigidBody& b) const { return {&b.shape, b.position, b.orientation}; }
    void bodyAabb(const RigidBody& b, Vec3& lo, Vec3& hi) const;

    std::vector<RigidBody> bodies_;
    std::vector<BodyId> freeSlots_;
    std::vector<SolverContact> contacts_;
    std::vector<Joint> joints_;
    std::vector<JointId> freeJoints_;
    std::vector<ContactEvent> events_;
    std::vector<std::pair<float, BodyId>> sweep_;   // faza szeroka (pamięć wielokrotnego użytku)
    std::vector<Vec3> aabbLo_, aabbHi_;
    HeightFunction terrain_;
    Vec3 gravity_{0.0f, -9.81f, 0.0f};
    float accumulator_ = 0.0f;
    float eventThreshold_ = 1.0f;
};

// Kwaternion -> kąty Eulera w kolejności silnika (TransformComponent: R = Rz * Ry * Rx), radiany (x, y, z).
Vec3 quaternionToEuler(const Quaternion& q);

} // namespace engine3d::physics
