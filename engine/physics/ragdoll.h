#pragma once
/**
 * ragdoll.h - "szmaciana lalka": ciało postaci z kapsuł połączonych przegubami kulowymi.
 *
 * Szablon (RagdollTemplate) opisuje części w układzie postaci stojącej w pozie spoczynkowej: stopy w (0,0,0),
 * twarz w stronę +Z. Każda część to odcinek start -> end obleczony kapsułą o promieniu radius, a z rodzicem
 * łączy ją przegub w punkcie `start` (np. udo z miednicą w biodrze). spawnRagdoll stawia szablon w świecie
 * (pozycja stóp, obrót yaw, skala) i tworzy ciała + przeguby.
 *
 * Szablon nie zależy od grafiki - buduje go np. engine/object/gltf/gltf_ragdoll.h ze szkieletu modelu,
 * a symulacja gry (bez grafiki) tylko go przechowuje i używa w chwili śmierci postaci.
 *
 *   Ragdoll r = spawnRagdoll(physics, tmpl, stopy, yaw, 1.0f, opcje);
 *   physics.applyImpulse(r.bodies[0], pchnięcie);   // np. cios
 *   ...
 *   destroyRagdoll(physics, r);
 */
#include <string>
#include <vector>

#include "physics/physics_world.h"

namespace engine3d::physics {

struct RagdollPart {
    std::string name;            // np. "pelvis", "thigh_l" (diagnostyka)
    int parent = -1;             // indeks części-rodzica (-1 = korzeń, miednica)
    Vec3 start{}, end{};         // odcinek w układzie szablonu; start = punkt przegubu z rodzicem
    float radius = 0.1f;
    float massFraction = 0.1f;   // część masy całego ciała
    float swingLimit = 1.0f;     // maks. wychylenie względem rodzica (radiany)
};

struct RagdollTemplate {
    std::vector<RagdollPart> parts;
    [[nodiscard]] bool empty() const { return parts.empty(); }
};

// Orientacja części w szablonie: lokalna oś Y ciała wzdłuż odcinka start -> end (kapsuła leży na osi Y).
Quaternion ragdollPartOrientation(const RagdollPart& part);

struct RagdollOptions {
    float totalMass = 35.0f;
    float friction = 0.8f;
    float jointFriction = 60.0f;  // opór stawów (impuls na sekundę przy masie ~35)
    uint32_t layer = 1u;
    uint32_t collidesWith = ~0u;
    int collisionGroup = 1;       // jedna grupa na ragdoll - części nie zderzają się ze sobą
    Vec3 velocity{};              // prędkość początkowa wszystkich części (np. ruch postaci w chwili śmierci)
};

struct Ragdoll {
    std::vector<BodyId> bodies;   // indeks = część szablonu
    std::vector<JointId> joints;
    [[nodiscard]] bool active() const { return !bodies.empty(); }
};

// Ciała i przeguby ragdolla. feet - pozycja stóp w świecie, yaw - obrót wokół Y (0 = twarz w +Z).
Ragdoll spawnRagdoll(PhysicsWorld& world, const RagdollTemplate& tmpl, const Vec3& feet, float yaw, float scale,
                     const RagdollOptions& options);
void destroyRagdoll(PhysicsWorld& world, Ragdoll& ragdoll);

} // namespace engine3d::physics
