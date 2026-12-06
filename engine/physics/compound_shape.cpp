// Kształt złożony: masa i bezwładność z części (Steiner), środek masy w zerze.
#include "physics/compound_shape.h"

#include <algorithm>
#include <cmath>

#include "physics/collision.h"
#include "physics/convex_hull.h"

namespace engine3d::physics {

float convexVolume(const Shape& s) {
    constexpr float kPi = 3.14159265f;
    switch (s.type) {
    case ShapeType::Sphere: return 4.0f / 3.0f * kPi * s.radius * s.radius * s.radius;
    case ShapeType::Capsule: return kPi * s.radius * s.radius * (2.0f * s.halfHeight) + 4.0f / 3.0f * kPi * s.radius * s.radius * s.radius;
    case ShapeType::Box: return 8.0f * s.halfExtents.x * s.halfExtents.y * s.halfExtents.z;
    case ShapeType::Convex: return s.hull ? s.hull->volume() : 0.0f;
    case ShapeType::Compound: return s.compound ? s.compound->volume() : 0.0f;
    case ShapeType::Mesh: return 0.0f;
    }
    return 0.0f;
}

// Moment bezwładności części na 1 kg względem jej środka (osie główne): kula 2/5 r^2, pudło (b^2+c^2)/3 dla
// półwymiarów itd. Kształt złożony sumuje je potem przesunięte twierdzeniem Steinera.
Vec3 convexInertiaPerMass(const Shape& s) {
    switch (s.type) {
    case ShapeType::Sphere: {
        const float i = 0.4f * s.radius * s.radius;
        return {i, i, i};
    }
    case ShapeType::Box: {
        const Vec3& h = s.halfExtents;
        return {(h.y * h.y + h.z * h.z) / 3.0f, (h.x * h.x + h.z * h.z) / 3.0f, (h.x * h.x + h.y * h.y) / 3.0f};
    }
    case ShapeType::Capsule: {
        // Przybliżenie walcem o pełnej wysokości kapsuły (oś Y).
        const float H = 2.0f * (s.halfHeight + s.radius);
        const float side = (3.0f * s.radius * s.radius + H * H) / 12.0f;
        return {side, 0.5f * s.radius * s.radius, side};
    }
    case ShapeType::Convex: return s.hull ? s.hull->inertiaPerMass() : Vec3{};
    case ShapeType::Compound: return s.compound ? s.compound->inertiaPerMass() : Vec3{};
    case ShapeType::Mesh: return {};
    }
    return {};
}

std::shared_ptr<const CompoundShape> CompoundShape::create(std::vector<Child> children) {
    if (children.empty()) return nullptr;
    auto c = std::make_shared<CompoundShape>();
    float volume = 0.0f;
    Vec3 com{};
    c->thinnest_ = 1e30f;
    for (Child& ch : children) {
        if (ch.shape.type == ShapeType::Mesh || ch.shape.type == ShapeType::Compound) return nullptr;
        ch.orientation = normalize(ch.orientation);
        const float v = convexVolume(ch.shape);
        volume += v;
        com += ch.position * v;
        c->thinnest_ = std::min(c->thinnest_, shapeThickness(ch.shape));
    }
    if (volume <= 1e-12f) return nullptr;
    com = com * (1.0f / volume);
    // Tensor bezwładności całości (pełny 3x3, na jednostkę gęstości) względem środka masy.
    float I[3][3] = {};
    for (Child& ch : children) {
        ch.position -= com;
        const float m = convexVolume(ch.shape);   // gęstość 1: masa = objętość
        const Vec3 local = convexInertiaPerMass(ch.shape) * m;
        // Obrót tensora części: I' = R * diag(local) * R^T (kolumny R - osie części w układzie bryły).
        const Vec3 ax[3] = {rotateVector(ch.orientation, {1, 0, 0}), rotateVector(ch.orientation, {0, 1, 0}),
                            rotateVector(ch.orientation, {0, 0, 1})};
        const float li[3] = {local.x, local.y, local.z};
        const float d[3] = {ch.position.x, ch.position.y, ch.position.z};
        const float d2 = dot(ch.position, ch.position);
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                const float ai[3] = {ax[0].x, ax[0].y, ax[0].z}, bi[3] = {ax[1].x, ax[1].y, ax[1].z}, ci[3] = {ax[2].x, ax[2].y, ax[2].z};
                I[i][j] += li[0] * ai[i] * ai[j] + li[1] * bi[i] * bi[j] + li[2] * ci[i] * ci[j];
                // Steiner: m * (|d|^2 * 1 - d d^T).
                I[i][j] += m * ((i == j ? d2 : 0.0f) - d[i] * d[j]);
            }
        }
    }
    c->children_ = std::move(children);
    c->centerOffset_ = com;
    c->volume_ = volume;
    c->inertiaPerMass_ = Vec3{I[0][0], I[1][1], I[2][2]} * (1.0f / volume);   // przekątna - przybliżenie
    return c;
}

} // namespace engine3d::physics
