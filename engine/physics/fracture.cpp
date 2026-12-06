// fracture.cpp - rozpad bryły na komórki Voronoi (opis metody: physics/fracture.h).
#include "physics/fracture.h"

#include <algorithm>
#include <cmath>
#include <random>

#include "physics/convex_hull.h"
#include "physics/physics_world.h"
#include "profiling/profiler.h"

namespace engine3d::physics {

namespace {

// Półprzestrzeń dot(n, x) <= d.
struct Plane {
    Vec3 n;
    float d;
};

// Wielościan wypukły jako lista ścian (wielokątów). Wystarczy do obcinania - topologię odtworzy ConvexHull::create.
using Polygon = std::vector<Vec3>;
using Polyhedron = std::vector<Polygon>;

constexpr float kEps = 1e-5f;

// Obcina wielościan półprzestrzenią: zostaje część dot(n, x) <= d. Ściany przycinamy po kolei, a punkty przecięcia
// (leżące na płaszczyźnie) zbieramy w nową ścianę - przekrój.
Polyhedron clip(const Polyhedron& poly, const Plane& pl) {
    Polyhedron out;
    std::vector<Vec3> cut;
    for (const Polygon& face : poly) {
        Polygon kept;
        const size_t n = face.size();
        for (size_t i = 0; i < n; ++i) {
            const Vec3& a = face[i];
            const Vec3& b = face[(i + 1) % n];
            const float da = dot(pl.n, a) - pl.d, db = dot(pl.n, b) - pl.d;
            if (da <= kEps) kept.push_back(a);
            if ((da < -kEps && db > kEps) || (da > kEps && db < -kEps)) {
                const Vec3 p = a + (b - a) * (da / (da - db));
                kept.push_back(p);
                cut.push_back(p);
            } else if (std::abs(da) <= kEps) {
                cut.push_back(a);
            }
        }
        if (kept.size() >= 3) out.push_back(std::move(kept));
    }
    if (cut.size() >= 3) {
        // Przekrój: punkty ułożone kątem wokół środka w płaszczyźnie cięcia (kolejność nie musi mieć zwrotu -
        // otoczka i tak liczy ściany od nowa; ważne, żeby punkty tworzyły wielokąt do dalszych cięć).
        Vec3 c{};
        for (const Vec3& p : cut) c += p;
        c = c * (1.0f / static_cast<float>(cut.size()));
        const Vec3 u = normalize(cross(pl.n, std::abs(pl.n.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}));
        const Vec3 v = cross(pl.n, u);
        std::sort(cut.begin(), cut.end(), [&](const Vec3& a, const Vec3& b) {
            return std::atan2(dot(a - c, v), dot(a - c, u)) < std::atan2(dot(b - c, v), dot(b - c, u));
        });
        Polygon cap;
        for (const Vec3& p : cut)
            if (cap.empty() || lengthSq(p - cap.back()) > kEps * kEps) cap.push_back(p);
        if (cap.size() >= 3) out.push_back(std::move(cap));
    }
    return out;
}

// Płaszczyzny brzegu kształtu (w jego układzie) i wielościan startowy.
bool sourcePlanes(const Shape& shape, std::vector<Plane>& planes, Polyhedron& poly, Vec3& lo, Vec3& hi) {
    if (shape.type == ShapeType::Box) {
        const Vec3 h = shape.halfExtents;
        lo = h * -1.0f;
        hi = h;
        const Vec3 c[8] = {{-h.x, -h.y, -h.z}, {h.x, -h.y, -h.z}, {h.x, h.y, -h.z}, {-h.x, h.y, -h.z},
                           {-h.x, -h.y, h.z},  {h.x, -h.y, h.z},  {h.x, h.y, h.z},  {-h.x, h.y, h.z}};
        poly = {{c[0], c[3], c[2], c[1]}, {c[4], c[5], c[6], c[7]}, {c[0], c[1], c[5], c[4]},
                {c[3], c[7], c[6], c[2]}, {c[0], c[4], c[7], c[3]}, {c[1], c[2], c[6], c[5]}};
        planes = {{{0, 0, -1}, h.z}, {{0, 0, 1}, h.z}, {{0, -1, 0}, h.y}, {{0, 1, 0}, h.y}, {{-1, 0, 0}, h.x}, {{1, 0, 0}, h.x}};
        return true;
    }
    if (shape.type == ShapeType::Convex && shape.hull) {
        const ConvexHull& hull = *shape.hull;
        lo = hull.boundsLo();
        hi = hull.boundsHi();
        for (const auto& f : hull.faces()) {
            planes.push_back({f.normal, f.offset});
            Polygon p;
            for (int id : f.loop) p.push_back(hull.vertices()[static_cast<size_t>(id)]);
            poly.push_back(std::move(p));
        }
        return true;
    }
    return false;
}

// Czy punkt leży wewnątrz bryły (po wewnętrznej stronie wszystkich płaszczyzn) z zapasem `margin` od brzegu.
bool insidePlanes(const std::vector<Plane>& planes, const Vec3& p, float margin) {
    for (const Plane& pl : planes)
        if (dot(pl.n, p) > pl.d - margin) return false;
    return true;
}

} // namespace

std::vector<FracturePiece> voronoiFracture(const Shape& shape, const Vec3& localImpact, const FractureSettings& settings) {
    PROFILE_SCOPE("fizyka.rozpad");
    std::vector<FracturePiece> pieces;
    std::vector<Plane> planes;
    Polyhedron start;
    Vec3 lo, hi;
    if (!sourcePlanes(shape, planes, start, lo, hi)) return pieces;
    const Vec3 size = hi - lo;
    const float extent = std::max({size.x, size.y, size.z});
    const float margin = 0.01f * extent;

    // Zarodki: część w kuli wokół uderzenia (punkt uderzenia przesunięty do wnętrza), reszta równo w bryle.
    std::mt19937 rng(settings.seed);
    std::uniform_real_distribution<float> u01(0.0f, 1.0f);
    auto uniformInBounds = [&] { return Vec3{lo.x + size.x * u01(rng), lo.y + size.y * u01(rng), lo.z + size.z * u01(rng)}; };
    const int count = std::max(2, settings.pieces);
    const int nearCount = static_cast<int>(std::lround(static_cast<float>(count) * std::clamp(settings.impactFraction, 0.0f, 1.0f)));
    Vec3 impact{std::clamp(localImpact.x, lo.x, hi.x), std::clamp(localImpact.y, lo.y, hi.y), std::clamp(localImpact.z, lo.z, hi.z)};
    std::vector<Vec3> seeds;
    for (int attempt = 0; static_cast<int>(seeds.size()) < count && attempt < count * 200; ++attempt) {
        Vec3 p;
        if (static_cast<int>(seeds.size()) < nearCount) {
            // Punkt w kuli (losowanie z odrzucaniem), gęstszy przy środku (promień * u^2).
            Vec3 dir{u01(rng) * 2 - 1, u01(rng) * 2 - 1, u01(rng) * 2 - 1};
            if (lengthSq(dir) > 1.0f || lengthSq(dir) < 1e-6f) continue;
            const float t = u01(rng);
            p = impact + normalize(dir) * (settings.impactRadius * extent * t * t);
        } else {
            p = uniformInBounds();
        }
        if (!insidePlanes(planes, p, margin)) continue;
        bool tooClose = false;   // dwa prawie równe zarodki dają płaską, zdegenerowaną komórkę
        for (const Vec3& s : seeds) tooClose = tooClose || lengthSq(s - p) < margin * margin * 4.0f;
        if (!tooClose) seeds.push_back(p);
    }
    if (seeds.size() < 2) return pieces;

    float totalVolume = 0.0f;
    if (shape.type == ShapeType::Box) totalVolume = size.x * size.y * size.z;
    else totalVolume = shape.hull->volume();

    for (size_t i = 0; i < seeds.size(); ++i) {
        Polyhedron cell = start;
        for (size_t j = 0; j < seeds.size() && !cell.empty(); ++j) {
            if (j == i) continue;
            const Vec3 n = normalize(seeds[j] - seeds[i]);
            cell = clip(cell, {n, dot(n, (seeds[i] + seeds[j]) * 0.5f)});
        }
        if (cell.size() < 4) continue;
        std::vector<Vec3> points;
        for (const Polygon& f : cell) points.insert(points.end(), f.begin(), f.end());
        auto hull = ConvexHull::create(points);
        if (!hull || hull->volume() < settings.minVolumeFraction * totalVolume) continue;
        FracturePiece piece;
        piece.center = hull->centerOffset();
        piece.volume = hull->volume();
        // Ściana z powierzchni bryły: leży na jednej z płaszczyzn brzegu (w układzie odłamka d przesunięte o środek).
        for (const auto& f : hull->faces()) {
            bool outer = false;
            for (const Plane& pl : planes) {
                if (dot(pl.n, f.normal) > 0.999f && std::abs((pl.d - dot(pl.n, piece.center)) - f.offset) < margin) {
                    outer = true;
                    break;
                }
            }
            piece.outerFace.push_back(outer);
        }
        piece.hull = std::move(hull);
        pieces.push_back(std::move(piece));
    }
    return pieces;
}

std::vector<FracturedBody> fractureBody(PhysicsWorld& world, BodyId id, const Vec3& worldImpact, const FractureSettings& settings) {
    std::vector<FracturedBody> out;
    if (!world.valid(id) || !world.body(id).isDynamic()) return out;
    const RigidBody src = world.body(id);   // kopia - destroyBody unieważnia slot
    const Vec3 localImpact = rotateVector(conjugate(src.orientation), worldImpact - src.position);
    std::vector<FracturePiece> pieces = voronoiFracture(src.shape, localImpact, settings);
    if (pieces.empty()) return out;

    float usedVolume = 0.0f;
    for (const FracturePiece& p : pieces) usedVolume += p.volume;
    const float mass = src.invMass > 0.0f ? 1.0f / src.invMass : 1.0f;
    float extent = 0.0f;
    for (const FracturePiece& p : pieces) extent = std::max(extent, length(p.center - localImpact));
    world.destroyBody(id);

    for (FracturePiece& p : pieces) {
        BodyDesc d;
        d.shape = Shape::convex(p.hull);
        d.position = src.position + rotateVector(src.orientation, p.center);
        d.orientation = src.orientation;
        d.mass = mass * p.volume / usedVolume;
        d.friction = src.friction;
        d.restitution = src.restitution;
        d.linearDamping = src.linearDamping;
        d.angularDamping = src.angularDamping;
        d.gravityScale = src.gravityScale;
        d.layer = src.layer;
        d.collidesWith = src.collidesWith;
        d.collisionGroup = src.collisionGroup;
        d.userId = src.userId;
        // Ruch bryły w punkcie odłamka + rozrzut od uderzenia (bliższe odłamki szybciej).
        Vec3 away = rotateVector(src.orientation, p.center - localImpact);
        const float dist = length(away);
        away = dist > 1e-4f ? away * (1.0f / dist) : Vec3{0.0f, 1.0f, 0.0f};
        const float falloff = extent > 0.0f ? 1.0f - 0.6f * dist / extent : 1.0f;
        d.linearVelocity = src.linearVelocity + cross(src.angularVelocity, d.position - src.position) +
                           away * (settings.burstSpeed * falloff);
        const BodyId nb = world.createBody(d);
        world.body(nb).angularVelocity = src.angularVelocity;
        out.push_back({nb, std::move(p)});
    }
    return out;
}

} // namespace engine3d::physics
