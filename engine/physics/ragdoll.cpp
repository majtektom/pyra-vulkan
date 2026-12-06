// Ragdoll: części szablonu -> kapsuły w świecie, połączone przegubami kulowymi ze stożkiem wychylenia.
#include "physics/ragdoll.h"

#include <algorithm>
#include <cmath>

namespace engine3d::physics {

// Obrót, który przenosi oś Y na kierunek odcinka (oś obrotu = Y x d, kąt = acos(Y . d)).
Quaternion ragdollPartOrientation(const RagdollPart& part) {
    const Vec3 d = part.end - part.start;
    if (lengthSq(d) < 1e-10f) return {0.0f, 0.0f, 0.0f, 1.0f};
    const Vec3 dir = normalize(d);
    const Vec3 up{0.0f, 1.0f, 0.0f};
    const float c = std::clamp(dot(up, dir), -1.0f, 1.0f);
    const Vec3 axis = cross(up, dir);
    if (lengthSq(axis) < 1e-10f) {
        return c > 0.0f ? Quaternion{0.0f, 0.0f, 0.0f, 1.0f} : quaternionFromAxisAngle({1.0f, 0.0f, 0.0f}, 3.14159265f);
    }
    return quaternionFromAxisAngle(normalize(axis), std::acos(c));
}

Ragdoll spawnRagdoll(PhysicsWorld& world, const RagdollTemplate& tmpl, const Vec3& feet, float yaw, float scale,
                     const RagdollOptions& o) {
    Ragdoll r;
    const Quaternion yawQ = quaternionFromAxisAngle({0.0f, 1.0f, 0.0f}, yaw);
    auto toWorld = [&](const Vec3& p) { return feet + rotateVector(yawQ, p * scale); };
    float fractionSum = 0.0f;
    for (const auto& part : tmpl.parts) fractionSum += part.massFraction;
    if (fractionSum <= 0.0f) fractionSum = 1.0f;

    for (const auto& part : tmpl.parts) {
        const float len = length(part.end - part.start) * scale;
        BodyDesc d;
        d.shape = Shape::capsule(part.radius * scale, std::max(0.0f, len * 0.5f));
        d.position = toWorld((part.start + part.end) * 0.5f);
        d.orientation = multiply(yawQ, ragdollPartOrientation(part));
        d.linearVelocity = o.velocity;
        d.mass = o.totalMass * part.massFraction / fractionSum;
        d.friction = o.friction;
        d.restitution = 0.0f;
        d.linearDamping = 0.3f;
        d.angularDamping = 1.0f;
        d.layer = o.layer;
        d.collidesWith = o.collidesWith;
        d.collisionGroup = o.collisionGroup;
        r.bodies.push_back(world.createBody(d));
    }
    for (size_t i = 0; i < tmpl.parts.size(); ++i) {
        const RagdollPart& part = tmpl.parts[i];
        if (part.parent < 0) continue;
        JointDesc j;
        j.a = r.bodies[part.parent];
        j.b = r.bodies[i];
        j.anchor = toWorld(part.start);
        j.axis = rotateVector(yawQ, normalize(part.end - part.start));
        j.swingLimit = part.swingLimit;
        // Opór stawu proporcjonalny do masy części (lekka dłoń - mały, udo - duży).
        j.friction = o.jointFriction * part.massFraction / fractionSum * 10.0f * scale;
        r.joints.push_back(world.createJoint(j));
    }
    return r;
}

// Usuwa przeguby i ciała ragdolla (najpierw przeguby - odwołują się do ciał).
void destroyRagdoll(PhysicsWorld& world, Ragdoll& r) {
    for (JointId j : r.joints) world.destroyJoint(j);
    for (BodyId b : r.bodies) world.destroyBody(b);
    r.joints.clear();
    r.bodies.clear();
}

} // namespace engine3d::physics
