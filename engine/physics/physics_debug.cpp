// Debuger fizyki: kształty, kontakty, przeguby, AABB, prędkości i siatka terenu jako odcinki 3D.
#include "physics/physics_debug.h"

#include "physics/compound_shape.h"
#include "physics/convex_hull.h"
#include "physics/triangle_mesh.h"
#include "physics/vehicle.h"

#include <algorithm>
#include <cmath>

namespace engine3d::physics {

namespace {
using Color = std::array<float, 4>;
constexpr float kTwoPi = 6.2831853f;
constexpr int kSegments = 16;

const Color kStaticColor{0.6f, 0.6f, 0.6f, 1.0f};
const Color kKinematicColor{1.0f, 0.85f, 0.2f, 1.0f};
const Color kAwakeColor{0.3f, 1.0f, 0.35f, 1.0f};
const Color kSleepColor{0.35f, 0.55f, 1.0f, 1.0f};
const Color kContactColor{1.0f, 0.2f, 0.2f, 1.0f};
const Color kNormalColor{1.0f, 0.6f, 0.1f, 1.0f};
const Color kJointColor{0.9f, 0.3f, 1.0f, 1.0f};
const Color kAabbColor{0.2f, 0.9f, 0.9f, 0.6f};
const Color kVelocityColor{1.0f, 1.0f, 1.0f, 1.0f};
const Color kTerrainColor{0.45f, 0.4f, 0.3f, 0.7f};

void line(std::vector<DebugLine>& out, const Vec3& a, const Vec3& b, const Color& c) { out.push_back({a, b, c}); }

// Okrąg o środku c w płaszczyźnie wyznaczonej przez osie u, v (części łuku: od kąta a0 do a1).
void arc(std::vector<DebugLine>& out, const Vec3& c, const Vec3& u, const Vec3& v, float r, float a0, float a1, int segs,
         const Color& color) {
    Vec3 prev = c + u * (std::cos(a0) * r) + v * (std::sin(a0) * r);
    for (int i = 1; i <= segs; ++i) {
        const float a = a0 + (a1 - a0) * static_cast<float>(i) / static_cast<float>(segs);
        const Vec3 p = c + u * (std::cos(a) * r) + v * (std::sin(a) * r);
        line(out, prev, p, color);
        prev = p;
    }
}

// Kolor wyspy: stały dla numeru (złoty podział kąta barwy daje dobrze rozróżnialne kolory).
Color islandColor(int island, bool sleeping) {
    const float h = std::fmod(static_cast<float>(island) * 0.618034f, 1.0f) * 6.0f;
    const float x = 1.0f - std::abs(std::fmod(h, 2.0f) - 1.0f);
    Color c{0, 0, 0, 1};
    switch (static_cast<int>(h)) {
    case 0: c = {1, x, 0, 1}; break;
    case 1: c = {x, 1, 0, 1}; break;
    case 2: c = {0, 1, x, 1}; break;
    case 3: c = {0, x, 1, 1}; break;
    case 4: c = {x, 0, 1, 1}; break;
    default: c = {1, 0, x, 1}; break;
    }
    const float k = sleeping ? 0.45f : 1.0f;
    return {0.25f + c[0] * 0.75f * k, 0.25f + c[1] * 0.75f * k, 0.25f + c[2] * 0.75f * k, 1.0f};
}

// 12 krawędzi pudła z 8 narożników.
void boxEdges(std::vector<DebugLine>& out, const Vec3 corners[8], const Color& color) {
    // Narożnik i: bit 0 = x, bit 1 = y, bit 2 = z - krawędzie łączą narożniki różniące się jednym bitem.
    for (int i = 0; i < 8; ++i) {
        for (int bit : {1, 2, 4}) {
            if (!(i & bit)) line(out, corners[i], corners[i | bit], color);
        }
    }
}
} // namespace

void addShapeLines(const Shape& s, const Vec3& pos, const Quaternion& q, const Color& color, std::vector<DebugLine>& out) {
    const Vec3 ax = rotateVector(q, {1.0f, 0.0f, 0.0f});
    const Vec3 ay = rotateVector(q, {0.0f, 1.0f, 0.0f});
    const Vec3 az = rotateVector(q, {0.0f, 0.0f, 1.0f});
    switch (s.type) {
    case ShapeType::Sphere:
        arc(out, pos, ax, ay, s.radius, 0.0f, kTwoPi, kSegments, color);
        arc(out, pos, ax, az, s.radius, 0.0f, kTwoPi, kSegments, color);
        arc(out, pos, ay, az, s.radius, 0.0f, kTwoPi, kSegments, color);
        line(out, pos, pos + ax * s.radius, color);   // znacznik obrotu - widać, że kula się toczy
        break;
    case ShapeType::Capsule: {
        const Vec3 top = pos + ay * s.halfHeight, bottom = pos - ay * s.halfHeight;
        arc(out, top, ax, az, s.radius, 0.0f, kTwoPi, kSegments, color);
        arc(out, bottom, ax, az, s.radius, 0.0f, kTwoPi, kSegments, color);
        for (const Vec3& side : {ax, -ax, az, -az}) line(out, top + side * s.radius, bottom + side * s.radius, color);
        // Półkule: łuki w dwóch płaszczyznach pionowych.
        arc(out, top, ax, ay, s.radius, 0.0f, kTwoPi * 0.5f, kSegments / 2, color);
        arc(out, top, az, ay, s.radius, 0.0f, kTwoPi * 0.5f, kSegments / 2, color);
        arc(out, bottom, ax, ay, s.radius, kTwoPi * 0.5f, kTwoPi, kSegments / 2, color);
        arc(out, bottom, az, ay, s.radius, kTwoPi * 0.5f, kTwoPi, kSegments / 2, color);
        break;
    }
    case ShapeType::Box: {
        Vec3 corners[8];
        for (int i = 0; i < 8; ++i) {
            corners[i] = pos + ax * ((i & 1) ? s.halfExtents.x : -s.halfExtents.x) +
                         ay * ((i & 2) ? s.halfExtents.y : -s.halfExtents.y) + az * ((i & 4) ? s.halfExtents.z : -s.halfExtents.z);
        }
        boxEdges(out, corners, color);
        break;
    }
    case ShapeType::Convex: {
        if (!s.hull) break;
        for (const auto& e : s.hull->edges()) {
            line(out, pos + rotateVector(q, s.hull->vertices()[e[0]]), pos + rotateVector(q, s.hull->vertices()[e[1]]), color);
        }
        break;
    }
    case ShapeType::Compound: {
        if (!s.compound) break;
        for (const auto& ch : s.compound->children()) {
            addShapeLines(ch.shape, pos + rotateVector(q, ch.position), multiply(q, ch.orientation), color, out);
        }
        break;
    }
    case ShapeType::Mesh: {
        // Krawędzie trójkątów (każda krawędź wspólna rysowana dwa razy - prościej, a dla debugera bez znaczenia).
        // Limit: bardzo duża siatka zalałaby nakładkę liniami.
        if (!s.mesh) break;
        const int n = std::min(s.mesh->triangleCount(), 20000);
        for (int t = 0; t < n; ++t) {
            Vec3 a, b, c;
            s.mesh->triangle(t, a, b, c);
            a = pos + rotateVector(q, a);
            b = pos + rotateVector(q, b);
            c = pos + rotateVector(q, c);
            line(out, a, b, color);
            line(out, b, c, color);
            line(out, c, a, color);
        }
        break;
    }
    }
}

// Linie podglądu fizyki: kształty ciał (kolor wg stanu: uśpione, statyczne albo wg wyspy), AABB, punkty i normalne
// kontaktów, przeguby, teren wokół kamery - opcje w DebugDrawOptions. Rysuje je drawDebugLines3D.
void buildDebugLines(const PhysicsWorld& world, const DebugDrawOptions& o, std::vector<DebugLine>& out) {
    out.clear();
    const auto& bodies = world.bodies();
    const std::vector<int> islands = o.colorByIsland ? world.islandIds() : std::vector<int>{};
    auto nearEnough = [&](const Vec3& p) { return lengthSq(p - o.terrainCenter) <= o.maxDistance * o.maxDistance; };

    for (size_t i = 0; i < bodies.size(); ++i) {
        const RigidBody& b = bodies[i];
        if (!b.alive || !nearEnough(b.position)) continue;
        if (o.shapes) {
            Color c = b.type == BodyType::Static ? kStaticColor : b.type == BodyType::Kinematic ? kKinematicColor
                                                                  : b.sleeping              ? kSleepColor
                                                                                            : kAwakeColor;
            if (o.colorByIsland && islands[i] >= 0) c = islandColor(islands[i], b.sleeping);
            addShapeLines(b.shape, b.position, b.orientation, c, out);
        }
        if (o.aabbs) {
            Vec3 lo, hi;
            shapeAabb({&b.shape, b.position, b.orientation}, lo, hi);
            Vec3 corners[8];
            for (int k = 0; k < 8; ++k) corners[k] = {(k & 1) ? hi.x : lo.x, (k & 2) ? hi.y : lo.y, (k & 4) ? hi.z : lo.z};
            boxEdges(out, corners, kAabbColor);
        }
        if (o.velocities && b.isDynamic() && !b.sleeping) {
            line(out, b.position, b.position + b.linearVelocity * 0.25f, kVelocityColor);
        }
    }
    if (o.contacts) {
        for (const ContactInfo& c : world.contactInfos()) {
            if (!nearEnough(c.point)) continue;
            const float s = 0.08f;
            line(out, c.point - Vec3{s, 0, 0}, c.point + Vec3{s, 0, 0}, kContactColor);
            line(out, c.point - Vec3{0, s, 0}, c.point + Vec3{0, s, 0}, kContactColor);
            line(out, c.point - Vec3{0, 0, s}, c.point + Vec3{0, 0, s}, kContactColor);
            const float len = std::clamp(0.3f + c.impulse * 0.05f, 0.3f, 1.5f);
            line(out, c.point, c.point + c.normal * len, kNormalColor);
        }
    }
    if (o.joints) {
        for (const JointInfo& j : world.jointInfos()) {
            line(out, bodies[j.a].position, j.anchorA, kJointColor);
            line(out, j.anchorB, bodies[j.b].position, kJointColor);
            line(out, j.anchorA, j.anchorB, kContactColor);   // rozjechanie przegubu (zwykle niewidoczne)
        }
    }
    if (o.terrainGrid && world.terrain()) {
        const HeightFunction& h = world.terrain();
        const float r = o.terrainRadius, st = o.terrainStep;
        const float x0 = std::floor((o.terrainCenter.x - r) / st) * st, z0 = std::floor((o.terrainCenter.z - r) / st) * st;
        const int n = static_cast<int>(2.0f * r / st);
        for (int i = 0; i <= n; ++i) {
            for (int k = 0; k <= n; ++k) {
                const float x = x0 + static_cast<float>(i) * st, z = z0 + static_cast<float>(k) * st;
                const Vec3 p{x, h(x, z), z};
                if (i < n) line(out, p, {x + st, h(x + st, z), z}, kTerrainColor);
                if (k < n) line(out, p, {x, h(x, z + st), z + st}, kTerrainColor);
            }
        }
    }
}

void addVehicleLines(const PhysicsWorld& world, const Vehicle& v, std::vector<DebugLine>& out) {
    if (!world.valid(v.chassis())) return;
    const RigidBody& body = world.body(v.chassis());
    const Vec3 up = rotateVector(body.orientation, {0.0f, 1.0f, 0.0f});
    for (int i = 0; i < v.wheelCount(); ++i) {
        const WheelDesc& d = v.wheelDesc(i);
        const WheelState& s = v.wheel(i);
        const Vec3 attach = body.position + rotateVector(body.orientation, d.attach);
        const Color color = s.contact ? (s.skidding ? Color{1.0f, 0.8f, 0.1f, 1.0f} : Color{0.3f, 1.0f, 0.4f, 1.0f}) : Color{1.0f, 0.3f, 0.3f, 1.0f};
        const Vec3 end = s.contact ? s.contactPoint : attach - up * (d.restLength + d.radius);
        line(out, attach, end, color);
        if (s.contact) line(out, s.contactPoint, s.contactPoint + s.contactNormal * 0.5f, Color{0.4f, 0.6f, 1.0f, 1.0f});
        Vec3 center;
        Quaternion q;
        v.wheelTransform(world, i, center, q);
        const Vec3 a = rotateVector(q, {0.0f, 1.0f, 0.0f}), b = rotateVector(q, {0.0f, 0.0f, 1.0f});
        arc(out, center, a, b, d.radius, 0.0f, kTwoPi, kSegments, color);
        line(out, center, center + a * d.radius, color);   // szprycha - widać obrót koła
    }
}

} // namespace engine3d::physics
