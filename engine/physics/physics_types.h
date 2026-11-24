#pragma once
/**
 * physics_types.h - typy silnika fizyki: kształty, opis ciała, kontakty, wyniki zapytań.
 *
 * Silnik fizyki (katalog engine/physics) jest napisany od zera i zależy tylko od core/math.h - nie zna
 * renderera, sceny ani SDL. Dzięki temu da się go testować bez okna (tests/physics_tests.cpp) i używać
 * w symulacji gry, która sama jest niezależna od grafiki (np. World w 11_rpg).
 *
 * Jednostki: dowolne, ale spójne (gra RPG: ~4,5 jednostki = 1 m). Grawitacja i masy w tych samych jednostkach.
 */
#include <cstdint>
#include <memory>

#include "core/math.h"

namespace engine3d::physics {

// --- Pomocnicze działania na wektorach (czytelniej niż add/subtract/multiply w długich wzorach) ---
inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator-(const Vec3& a) { return {-a.x, -a.y, -a.z}; }
inline Vec3 operator*(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(float s, const Vec3& a) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3& operator+=(Vec3& a, const Vec3& b) { a = a + b; return a; }
inline Vec3& operator-=(Vec3& a, const Vec3& b) { a = a - b; return a; }
inline float lengthSq(const Vec3& a) { return a.x * a.x + a.y * a.y + a.z * a.z; }
inline float length(const Vec3& a) { return std::sqrt(lengthSq(a)); }
// Składowe mnożone parami (np. odwrotny tensor bezwładności w układzie ciała razy wektor).
inline Vec3 mulPerAxis(const Vec3& a, const Vec3& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }

class TriangleMesh;    // physics/triangle_mesh.h
class ConvexHull;      // physics/convex_hull.h
class CompoundShape;   // physics/compound_shape.h

// Sphere, Capsule, Box, Convex - bryły wypukłe; Compound - złożony z kilku wypukłych; Mesh - siatka
// trójkątów (tylko ciała statyczne i kinematyczne). Kolejność ma znaczenie w collideShapes (para
// "mniejszy typ, większy typ").
enum class ShapeType { Sphere, Capsule, Box, Convex, Compound, Mesh };

/**
 * Kształt kolizji w układzie ciała (środek kształtu = pozycja ciała).
 *   Sphere  - radius,
 *   Capsule - odcinek wzdłuż lokalnej osi Y (od -halfHeight do +halfHeight) "obleczony" kulą o promieniu radius;
 *             całkowita wysokość = 2 * (halfHeight + radius). Typowy kształt postaci.
 *   Box     - prostopadłościan o połówkach boków halfExtents (OBB - obraca się razem z ciałem).
 */
struct Shape {
    ShapeType type = ShapeType::Sphere;
    float radius = 0.5f;
    float halfHeight = 0.5f;
    Vec3 halfExtents{0.5f, 0.5f, 0.5f};
    // Dane kształtów złożonych (wspólne dla wielu ciał - kopiowanie Shape kopiuje tylko wskaźnik).
    std::shared_ptr<const TriangleMesh> mesh;       // ShapeType::Mesh
    std::shared_ptr<const ConvexHull> hull;         // ShapeType::Convex
    std::shared_ptr<const CompoundShape> compound;  // ShapeType::Compound

    static Shape sphere(float r) {
        Shape s;
        s.type = ShapeType::Sphere;
        s.radius = r;
        s.halfHeight = 0.0f;
        s.halfExtents = {r, r, r};
        return s;
    }
    static Shape capsule(float r, float halfSegment) {
        Shape s;
        s.type = ShapeType::Capsule;
        s.radius = r;
        s.halfHeight = halfSegment;
        s.halfExtents = {r, halfSegment + r, r};
        return s;
    }
    static Shape box(const Vec3& half) {
        Shape s;
        s.type = ShapeType::Box;
        s.radius = 0.0f;
        s.halfHeight = 0.0f;
        s.halfExtents = half;
        return s;
    }
    // Siatka trójkątów (TriangleMesh::create). Ciało z siatką jest zawsze nieruchome albo kinematyczne.
    static Shape triangleMesh(std::shared_ptr<const TriangleMesh> m) {
        Shape s;
        s.radius = 0.0f;
        s.halfHeight = 0.0f;
        s.halfExtents = {};
        s.type = ShapeType::Mesh;
        s.mesh = std::move(m);
        return s;
    }
    // Otoczka wypukła (ConvexHull::create) - może być dynamiczna.
    static Shape convex(std::shared_ptr<const ConvexHull> h) {
        Shape s;
        s.radius = 0.0f;
        s.halfHeight = 0.0f;
        s.halfExtents = {};
        s.type = ShapeType::Convex;
        s.hull = std::move(h);
        return s;
    }
    // Kształt złożony (CompoundShape::create) - może być dynamiczny.
    static Shape compoundOf(std::shared_ptr<const CompoundShape> c) {
        Shape s;
        s.radius = 0.0f;
        s.halfHeight = 0.0f;
        s.halfExtents = {};
        s.type = ShapeType::Compound;
        s.compound = std::move(c);
        return s;
    }
};

// Statyczne nigdy się nie ruszają (ściany, skały), kinematyczne rusza kod gry (platformy) - oba mają
// nieskończoną masę; dynamiczne porusza symulacja (siły, zderzenia, grawitacja).
enum class BodyType { Static, Kinematic, Dynamic };

// Opis nowego ciała (PhysicsWorld::createBody).
struct BodyDesc {
    BodyType type = BodyType::Dynamic;
    Shape shape;
    Vec3 position{};
    Quaternion orientation{0.0f, 0.0f, 0.0f, 1.0f};
    Vec3 linearVelocity{};
    float mass = 1.0f;
    float friction = 0.6f;        // współczynnik tarcia (para ciał: średnia geometryczna)
    float restitution = 0.1f;     // sprężystość odbicia 0..1 (para: większa z dwóch)
    float linearDamping = 0.05f;  // opór powietrza (na sekundę)
    float angularDamping = 0.1f;
    float gravityScale = 1.0f;
    bool lockRotation = false;    // postać: nie przewraca się, obrót ustawia gra
    bool canSleep = true;         // usypianie ciał w spoczynku (oszczędza obliczenia)
    uint32_t layer = 1u;          // warstwa ciała (bit)
    uint32_t collidesWith = ~0u;  // z jakimi warstwami się zderza (maska bitów)
    int collisionGroup = 0;       // ciała z tej samej grupy (!= 0) nie zderzają się ze sobą (części jednego ragdolla)
    int userId = -1;              // identyfikator gry (np. indeks goblina) - fizyka go nie używa
    // Wyzwalacz (trigger): nie odpycha, tylko zgłasza wejście i wyjście ciał (triggerEvents). Np. strefa
    // celu misji, pułapka, zasięg podnoszenia przedmiotu.
    bool isTrigger = false;
};

// Zdarzenie wyzwalacza z ostatniego step(): ciało other weszło do (entered) albo wyszło z wyzwalacza.
struct TriggerEvent {
    int trigger = -1;
    int other = -1;
    bool entered = true;
};

/**
 * Woda: obszar (prostopadłościan XZ od min do max, dno min.y) z powierzchnią na wysokości level.
 * Ciało częściowo zanurzone dostaje siłę wyporu = gęstość wody * |g| * objętość zanurzonej części,
 * przyłożoną w środku zanurzonej części (dlatego przewrócona skrzynia się prostuje), oraz opór wody.
 * Ciało pływa, gdy jego gęstość (masa / objętość kształtu) jest mniejsza niż density wody.
 */
struct WaterVolume {
    float level = 0.0f;
    Vec3 min{-1e9f, -1e9f, -1e9f};
    Vec3 max{1e9f, 0.0f, 1e9f};    // max.y nieużywane (powierzchnia to level)
    float density = 1.0f;          // masa na jednostkę objętości (w jednostkach gry)
    float linearDrag = 1.5f;       // opór ruchu w wodzie (na sekundę, przy pełnym zanurzeniu)
    float angularDrag = 1.5f;
    Vec3 current{};                // nurt: woda płynie z tą prędkością i ciągnie ciała za sobą
};

// Identyfikator ciała: indeks w świecie (slot ponownie używany po destroyBody).
using BodyId = int;
using JointId = int;
constexpr int kInvalidJoint = -1;
constexpr BodyId kInvalidBody = -1;
// Teren jako "ciało" po drugiej stronie kontaktu.
constexpr BodyId kTerrainBody = -2;

/**
 * Rodzaje przegubów (wszystkie wiążą ciało A z ciałem B; A może być statyczne - wtedy B jest "przypięte do świata"):
 *   Ball     - kulowy (bark, biodro): punkt `anchor` obu ciał się pokrywa, obrót dowolny; opcjonalny stożek
 *              wychylenia osi `axis` (swingLimit) i opór stawu (friction),
 *   Hinge    - zawias (drzwi, koło, kolano): jak kulowy, ale obrót tylko wokół osi `axis`; limit kąta
 *              [lower, upper] (radiany, 0 = położenie z chwili tworzenia) i silnik (prędkość kątowa, maks. moment),
 *   Slider   - suwak (winda, tłok): bez obrotu, ruch tylko wzdłuż osi `axis`; limit przesunięcia [lower, upper]
 *              i silnik (prędkość, maks. siła),
 *   Distance - odległość punktów `anchor` (w A) i `anchorB` (w B): sztywny pręt, lina (rope - tylko
 *              rozciąganie do maxLength) albo sprężyna (frequencyHz > 0 - miękka, z tłumieniem dampingRatio).
 */
enum class JointType { Ball, Hinge, Slider, Distance };

struct JointDesc {
    JointType type = JointType::Ball;
    BodyId a = -1;
    BodyId b = -1;
    Vec3 anchor{};                // punkt przegubu w świecie (w chwili tworzenia); Distance - punkt na A
    Vec3 anchorB{};               // Distance: punkt na B (w świecie)
    Vec3 axis{0.0f, 1.0f, 0.0f};  // Ball - oś stożka; Hinge - oś obrotu; Slider - kierunek ruchu
    float swingLimit = 3.2f;      // Ball: >= pi - bez ograniczenia
    float friction = 0.0f;        // Ball: maks. impuls oporu na sekundę
    bool enableLimit = false;     // Hinge / Slider
    float lower = 0.0f, upper = 0.0f;
    bool enableMotor = false;     // Hinge / Slider
    float motorSpeed = 0.0f;      // rad/s albo j./s
    float maxMotorForce = 0.0f;   // maks. moment (Hinge) albo siła (Slider)
    float length = -1.0f;         // Distance: długość spoczynkowa (< 0 = odległość punktów przy tworzeniu)
    bool rope = false;            // Distance: lina - pilnuje tylko, żeby nie była DŁUŻSZA niż length
    float frequencyHz = 0.0f;     // Distance: > 0 - sprężyna (drgania na sekundę), 0 - sztywno
    float dampingRatio = 0.5f;    // Distance: tłumienie sprężyny (1 = krytyczne, bez drgań)
    // Zerwanie przeciążonego przegubu (0 = nigdy): reakcja liczona z impulsów solvera w podkroku / h.
    // breakForce - siła liniowa w punkcie (N), breakTorque - moment (N*m). Po przekroczeniu przegub znika
    // (jointBreakEvents), a ciała lecą dalej swobodnie - np. lina urywa się pod ciężarem.
    float breakForce = 0.0f;
    float breakTorque = 0.0f;
};

// Zerwany przegub: który, ciała, punkt i reakcja, która przekroczyła limit.
struct JointBreakEvent {
    JointId joint = kInvalidJoint;
    BodyId a = kInvalidBody;
    BodyId b = kInvalidBody;
    Vec3 anchor{};
    float force = 0.0f;
    float torque = 0.0f;
};

// Wynik rzutu promienia.
struct RaycastHit {
    bool hit = false;
    BodyId body = kInvalidBody;   // kTerrainBody - trafiono teren
    float distance = 0.0f;
    Vec3 point{};
    Vec3 normal{};
};

// Wynik rzutu kształtu (PhysicsWorld::shapeCast): pierwsze ciało na drodze.
struct ShapeCastHit {
    bool hit = false;
    BodyId body = kInvalidBody;   // kTerrainBody - teren
    float fraction = 1.0f;        // część drogi przebyta do styku (0..1)
    float distance = 0.0f;        // to samo w jednostkach świata
    Vec3 point{};
    Vec3 normal{};                // normalna trafionej powierzchni, zwrócona w stronę przesuwanego kształtu
    bool startOverlap = false;
};

// Przenikanie kształtu z ciałem/terenem: przesunięcie normal * depth wyciąga z niego kształt.
struct Penetration {
    BodyId body = kInvalidBody;
    Vec3 normal{};
    float depth = 0.0f;
};

// Podgląd stanu solvera (debuger fizyki, testy): kontakt z ostatniego kroku i przegub.
struct ContactInfo {
    BodyId a = kInvalidBody;
    BodyId b = kInvalidBody;      // kTerrainBody - teren
    Vec3 point{};
    Vec3 normal{};                // od A do B
    float depth = 0.0f;
    float impulse = 0.0f;         // impuls normalny w tym punkcie (siła docisku x krok)
};
struct JointInfo {
    BodyId a = kInvalidBody;
    BodyId b = kInvalidBody;
    Vec3 anchorA{}, anchorB{};    // punkt przegubu w ciele A i w ciele B (Ball / Hinge - powinny się pokrywać)
    JointType type = JointType::Ball;
    Vec3 axis{};                  // oś zawiasu / suwaka w świecie
};

// Zdarzenie zderzenia z tego kroku (np. do dźwięków): siła = suma impulsów normalnych.
struct ContactEvent {
    BodyId a = kInvalidBody;
    BodyId b = kInvalidBody;
    Vec3 point{};
    float impulse = 0.0f;
};

} // namespace engine3d::physics
