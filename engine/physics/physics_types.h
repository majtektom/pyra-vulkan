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

enum class ShapeType { Sphere, Capsule, Box };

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

    static Shape sphere(float r) { return {ShapeType::Sphere, r, 0.0f, {r, r, r}}; }
    static Shape capsule(float r, float halfSegment) { return {ShapeType::Capsule, r, halfSegment, {r, halfSegment + r, r}}; }
    static Shape box(const Vec3& half) { return {ShapeType::Box, 0.0f, 0.0f, half}; }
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
};

// Identyfikator ciała: indeks w świecie (slot ponownie używany po destroyBody).
using BodyId = int;
using JointId = int;
constexpr int kInvalidJoint = -1;
constexpr BodyId kInvalidBody = -1;
// Teren jako "ciało" po drugiej stronie kontaktu.
constexpr BodyId kTerrainBody = -2;

/**
 * Przegub kulowy (jak bark albo biodro): punkt `anchor` ciała A i ten sam punkt ciała B zawsze się pokrywają,
 * a ciała mogą się wokół niego obracać. Ograniczenie wychylenia (stożek): oś `axis` zapisana w obu ciałach
 * w chwili tworzenia może się rozejść najwyżej o swingLimit (radiany). friction - "opór stawu": hamuje
 * względny obrót (bez niego ragdoll wiotczeje jak lina).
 */
struct JointDesc {
    BodyId a = -1;
    BodyId b = -1;
    Vec3 anchor{};                // punkt przegubu w świecie (w chwili tworzenia)
    Vec3 axis{0.0f, 1.0f, 0.0f};  // oś stożka w świecie (np. kierunek kości dziecka)
    float swingLimit = 3.2f;      // >= pi: bez ograniczenia
    float friction = 0.0f;        // maks. impuls oporu na sekundę
};

// Wynik rzutu promienia.
struct RaycastHit {
    bool hit = false;
    BodyId body = kInvalidBody;   // kTerrainBody - trafiono teren
    float distance = 0.0f;
    Vec3 point{};
    Vec3 normal{};
};

// Zdarzenie zderzenia z tego kroku (np. do dźwięków): siła = suma impulsów normalnych.
struct ContactEvent {
    BodyId a = kInvalidBody;
    BodyId b = kInvalidBody;
    Vec3 point{};
    float impulse = 0.0f;
};

} // namespace engine3d::physics
