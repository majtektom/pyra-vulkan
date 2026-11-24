// Pojazd na promieniach: zawieszenie (sprężyna + tłumik) i opony (koło tarcia) jako siły na nadwozie.
#include "physics/vehicle.h"

#include <algorithm>
#include <cmath>

namespace engine3d::physics {

Vehicle::Vehicle(BodyId chassis, const VehicleDesc& desc, std::vector<WheelDesc> wheels)
    : chassis_(chassis), desc_(desc), wheels_(std::move(wheels)), state_(wheels_.size()) {}

void Vehicle::setInput(float throttle, float steer, float brake, bool handbrake) {
    throttle_ = std::clamp(throttle, -1.0f, 1.0f);
    steer_ = std::clamp(steer, -1.0f, 1.0f);
    brake_ = std::clamp(brake, 0.0f, 1.0f);
    handbrake_ = handbrake;
}

int Vehicle::wheelsOnGround() const {
    int n = 0;
    for (const WheelState& s : state_) n += s.contact;
    return n;
}

float Vehicle::forwardSpeed(const PhysicsWorld& world) const {
    if (!world.valid(chassis_)) return 0.0f;
    const RigidBody& b = world.body(chassis_);
    return dot(b.linearVelocity, rotateVector(b.orientation, desc_.forwardAxis));
}

void Vehicle::update(PhysicsWorld& world, float dt) {
    if (!world.valid(chassis_) || dt <= 0.0f) return;
    // Gaz albo skręt budzą uśpione auto (śpiące ciało nie reaguje na siły).
    if (std::abs(throttle_) > 0.01f || std::abs(steer_) > 0.01f) world.wake(chassis_);
    const RigidBody& body = world.body(chassis_);
    const Quaternion q = body.orientation;
    const Vec3 up = rotateVector(q, desc_.upAxis);
    const Vec3 forwardBody = rotateVector(q, desc_.forwardAxis);
    const int driven = static_cast<int>(std::count_if(wheels_.begin(), wheels_.end(), [](const WheelDesc& w) { return w.drive; }));
    const float steerAngle = steer_ * desc_.maxSteerAngle;
    auto velocityAt = [&](const Vec3& p) { return body.linearVelocity + cross(body.angularVelocity, p - body.position); };

    // 1. Promienie i zawieszenie.
    int contacts = 0;
    for (size_t i = 0; i < wheels_.size(); ++i) {
        const WheelDesc& w = wheels_[i];
        WheelState& s = state_[i];
        s.steerAngle = w.steer ? steerAngle : 0.0f;
        const Vec3 origin = body.position + rotateVector(q, w.attach);
        const float reach = w.restLength + w.radius;
        const RaycastHit hit = world.raycast(origin, -up, reach, desc_.groundMask, true, chassis_);
        s.contact = hit.hit;
        if (!hit.hit) {
            s.compression = 0.0f;
            s.suspensionForce = 0.0f;
            s.groundBody = kInvalidBody;
            continue;
        }
        ++contacts;
        s.contactPoint = hit.point;
        s.contactNormal = hit.normal;
        s.groundBody = hit.body;
        s.compression = std::clamp(reach - hit.distance, 0.0f, w.restLength);
        // Prędkość ściskania: składowa prędkości punktu mocowania wzdłuż osi zawieszenia (w dół = ściskanie).
        const float compressSpeed = -dot(velocityAt(origin), up);
        float force = desc_.suspensionStiffness * s.compression + desc_.suspensionDamping * compressSpeed;
        force = std::clamp(force, 0.0f, desc_.maxSuspensionForce);   // sprężyna tylko pcha
        s.suspensionForce = force;
        world.applyForceAt(chassis_, up * force, hit.point);
    }

    // 2. Opony. Masa nadwozia "przypadająca" na koło - do siły, która w jednej klatce zgasi poślizg w bok.
    const float mass = body.invMass > 0.0f ? 1.0f / body.invMass : 0.0f;
    const float massShare = contacts > 0 ? mass / static_cast<float>(contacts) : 0.0f;
    for (size_t i = 0; i < wheels_.size(); ++i) {
        const WheelDesc& w = wheels_[i];
        WheelState& s = state_[i];
        s.skidding = false;
        if (!s.contact) {
            s.spinSpeed *= 0.99f;   // koło w powietrzu powoli się zatrzymuje
            s.spinAngle += s.spinSpeed * dt;
            continue;
        }
        // Kierunki koła na płaszczyźnie podłoża: przód (obrócony o skręt wokół osi "w górę") i bok.
        const Vec3 wheelForward = w.steer ? rotateVector(quaternionFromAxisAngle(up, s.steerAngle), forwardBody) : forwardBody;
        const Vec3 n = s.contactNormal;
        Vec3 fwd = wheelForward - n * dot(wheelForward, n);
        if (lengthSq(fwd) < 1e-8f) continue;
        fwd = normalize(fwd);
        const Vec3 side = cross(n, fwd);
        const Vec3 v = velocityAt(s.contactPoint);
        const float vFwd = dot(v, fwd), vSide = dot(v, side);
        // Boczna: siła gasząca poślizg w bok w jednej klatce (połowa - bez przeregulowania).
        float fSide = -vSide * massShare / dt * 0.5f;
        // Wzdłużna: napęd, hamulce (do zatrzymania, nie "wstecz"), opór toczenia.
        float fFwd = 0.0f;
        if (w.drive && driven > 0) fFwd += throttle_ * desc_.engineForce / static_cast<float>(driven);
        float brakeForce = brake_ * desc_.brakeForce / static_cast<float>(wheels_.size());
        if (handbrake_ && w.handbrake) brakeForce += desc_.handbrakeForce;
        brakeForce += desc_.rollingResistance * s.suspensionForce;
        const float stopForce = std::abs(vFwd) * massShare / dt;   // siła zatrzymująca koło w tej klatce
        fFwd -= std::copysign(std::min(brakeForce, stopForce), vFwd);
        // Koło tarcia: |F| <= mu * docisk. Za dużo - poślizg (siła obcięta, opona "piszczy").
        const float maxF = desc_.grip * s.suspensionForce;
        const float total = std::sqrt(fFwd * fFwd + fSide * fSide);
        if (total > maxF && total > 1e-6f) {
            const float k = maxF / total;
            fFwd *= k;
            fSide *= k;
            s.skidding = true;
        }
        // Przechył: siłę boczną przykładamy wyżej (w stronę wysokości środka masy).
        const Vec3 toCom = body.position - s.contactPoint;
        const Vec3 sidePoint = s.contactPoint + up * (dot(toCom, up) * (1.0f - desc_.rollInfluence));
        world.applyForceAt(chassis_, fwd * fFwd, s.contactPoint);
        world.applyForceAt(chassis_, side * fSide, sidePoint);
        // Reakcja na podłożu dynamicznym (auto na ruchomej platformie popycha ją w drugą stronę).
        if (s.groundBody >= 0 && world.body(s.groundBody).isDynamic()) {
            world.applyForceAt(s.groundBody, -(up * s.suspensionForce + fwd * fFwd + side * fSide), s.contactPoint);
        }
        s.spinSpeed = vFwd / w.radius;
        s.spinAngle += s.spinSpeed * dt;
    }
}

void Vehicle::wheelTransform(const PhysicsWorld& world, int i, Vec3& position, Quaternion& orientation) const {
    const RigidBody& body = world.body(chassis_);
    const WheelDesc& w = wheels_[i];
    const WheelState& s = state_[i];
    const Vec3 up = rotateVector(body.orientation, desc_.upAxis);
    // Środek koła: mocowanie - (długość spoczynkowa - ugięcie) wzdłuż osi zawieszenia.
    position = body.position + rotateVector(body.orientation, w.attach) - up * (w.restLength - s.compression);
    const Quaternion steer = quaternionFromAxisAngle(desc_.upAxis, s.steerAngle);
    const Vec3 axle = cross(desc_.upAxis, desc_.forwardAxis);   // oś koła (w układzie nadwozia)
    const Quaternion spin = quaternionFromAxisAngle(axle, s.spinAngle);
    orientation = normalize(multiply(body.orientation, multiply(steer, spin)));
}

} // namespace engine3d::physics
