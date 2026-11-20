// Faza wąska: kontakty par kształtów (kula, kapsuła, pudło) i kształtów z terenem.
#include "physics/collision.h"

#include <algorithm>
#include <cmath>

namespace engine3d::physics {

namespace {

constexpr float kEpsilon = 1e-6f;

// Pudło w świecie: środek, trzy osie (kolumny obrotu) i połówki boków.
struct WorldBox {
    Vec3 center;
    Vec3 axis[3];
    float half[3];
};

WorldBox worldBox(const ShapeInstance& s) {
    WorldBox b;
    b.center = s.position;
    b.axis[0] = rotateVector(s.orientation, {1.0f, 0.0f, 0.0f});
    b.axis[1] = rotateVector(s.orientation, {0.0f, 1.0f, 0.0f});
    b.axis[2] = rotateVector(s.orientation, {0.0f, 0.0f, 1.0f});
    b.half[0] = s.shape->halfExtents.x;
    b.half[1] = s.shape->halfExtents.y;
    b.half[2] = s.shape->halfExtents.z;
    return b;
}

// Końce odcinka kapsuły w świecie.
void capsuleSegment(const ShapeInstance& s, Vec3& p0, Vec3& p1) {
    const Vec3 up = rotateVector(s.orientation, {0.0f, s.shape->halfHeight, 0.0f});
    p0 = s.position - up;
    p1 = s.position + up;
}

// Najbliższe punkty dwóch odcinków (Ericson, "Real-Time Collision Detection", 5.1.9).
void closestPointsSegments(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2, Vec3& c1, Vec3& c2) {
    const Vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
    float s = 0.0f, t = 0.0f;
    if (a <= kEpsilon && e <= kEpsilon) {
        c1 = p1;
        c2 = p2;
        return;
    }
    if (a <= kEpsilon) {
        t = std::clamp(f / e, 0.0f, 1.0f);
    } else {
        const float c = dot(d1, r);
        if (e <= kEpsilon) {
            s = std::clamp(-c / a, 0.0f, 1.0f);
        } else {
            const float b = dot(d1, d2);
            const float denom = a * e - b * b;
            s = denom > kEpsilon ? std::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = std::clamp(-c / a, 0.0f, 1.0f);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = std::clamp((b - c) / a, 0.0f, 1.0f);
            }
        }
    }
    c1 = p1 + d1 * s;
    c2 = p2 + d2 * t;
}

// Dwie kule (środki ca, cb). Normalna od a do b.
bool spheres(const Vec3& ca, float ra, const Vec3& cb, float rb, Manifold& out) {
    const Vec3 d = cb - ca;
    const float dist2 = lengthSq(d);
    const float r = ra + rb;
    if (dist2 >= r * r) return false;
    const float dist = std::sqrt(dist2);
    const Vec3 n = dist > kEpsilon ? d * (1.0f / dist) : Vec3{0.0f, 1.0f, 0.0f};
    out.normal = n;
    out.add(ca + n * (ra - (r - dist) * 0.5f), r - dist);
    return true;
}

// Najbliższy punkt pudła do punktu p (zaciśnięcie współrzędnych w układzie pudła). inside = p we wnętrzu.
Vec3 closestPointOnBox(const WorldBox& b, const Vec3& p, bool& inside) {
    const Vec3 d = p - b.center;
    Vec3 q = b.center;
    inside = true;
    for (int i = 0; i < 3; ++i) {
        float t = dot(d, b.axis[i]);
        if (t > b.half[i]) { t = b.half[i]; inside = false; }
        if (t < -b.half[i]) { t = -b.half[i]; inside = false; }
        q += b.axis[i] * t;
    }
    return q;
}

// Kula (środek c, promień r) i pudło. Normalna od kuli do pudła. Zwraca głębokość albo < 0.
float sphereBoxContact(const Vec3& c, float r, const WorldBox& b, Vec3& normal, Vec3& point) {
    bool inside = false;
    const Vec3 q = closestPointOnBox(b, c, inside);
    if (!inside) {
        const Vec3 d = q - c;
        const float dist2 = lengthSq(d);
        if (dist2 >= r * r) return -1.0f;
        const float dist = std::sqrt(dist2);
        normal = dist > kEpsilon ? d * (1.0f / dist) : Vec3{0.0f, -1.0f, 0.0f};
        point = q;
        return r - dist;
    }
    // Środek kuli we wnętrzu pudła: wypychamy przez najbliższą ścianę.
    const Vec3 d = c - b.center;
    float best = 1e30f;
    int axis = 0;
    float sign = 1.0f;
    for (int i = 0; i < 3; ++i) {
        const float t = dot(d, b.axis[i]);
        const float toFace = b.half[i] - std::abs(t);
        if (toFace < best) {
            best = toFace;
            axis = i;
            sign = t >= 0.0f ? 1.0f : -1.0f;
        }
    }
    normal = b.axis[axis] * -sign;   // od kuli w głąb pudła
    point = c;
    return r + best;
}

bool sphereBox(const Vec3& c, float r, const WorldBox& b, Manifold& out) {
    Vec3 n, p;
    const float depth = sphereBoxContact(c, r, b, n, p);
    if (depth <= 0.0f) return false;
    out.normal = n;
    out.add(p, depth);
    return true;
}

// Kapsuła i pudło: kule na obu końcach odcinka i w punkcie odcinka najbliższym pudłu (leżąca kapsuła
// opiera się wtedy na dwóch punktach i nie kołysze). Normalna - z najgłębszego kontaktu.
bool capsuleBox(const Vec3& p0, const Vec3& p1, float r, const WorldBox& b, Manifold& out) {
    // Najbliższy punkt odcinka do pudła: kilka naprzemiennych rzutów (punkt pudła <-> punkt odcinka).
    Vec3 s = (p0 + p1) * 0.5f;
    for (int i = 0; i < 6; ++i) {
        bool inside = false;
        const Vec3 q = closestPointOnBox(b, s, inside);
        s = closestPointOnSegment(p0, p1, q);
    }
    float bestDepth = -1.0f;
    Vec3 bestNormal{0.0f, -1.0f, 0.0f};
    Vec3 pts[3];
    float depths[3];
    int count = 0;
    for (const Vec3& c : {p0, p1, s}) {
        Vec3 n, p;
        const float depth = sphereBoxContact(c, r, b, n, p);
        if (depth <= 0.0f) continue;
        bool duplicate = false;
        for (int i = 0; i < count; ++i) duplicate |= lengthSq(pts[i] - p) < 1e-4f;
        if (duplicate) continue;
        pts[count] = p;
        depths[count] = depth;
        ++count;
        if (depth > bestDepth) {
            bestDepth = depth;
            bestNormal = n;
        }
    }
    if (count == 0) return false;
    out.normal = bestNormal;
    for (int i = 0; i < count; ++i) out.add(pts[i], depths[i]);
    return true;
}

// Rzut pudła na oś: połowa długości "cienia" pudła na osi L.
float projectBox(const WorldBox& b, const Vec3& L) {
    return std::abs(dot(b.axis[0], L)) * b.half[0] + std::abs(dot(b.axis[1], L)) * b.half[1] +
           std::abs(dot(b.axis[2], L)) * b.half[2];
}

void boxVertices(const WorldBox& b, Vec3 out[8]) {
    for (int i = 0; i < 8; ++i) {
        const float sx = (i & 1) ? 1.0f : -1.0f, sy = (i & 2) ? 1.0f : -1.0f, sz = (i & 4) ? 1.0f : -1.0f;
        out[i] = b.center + b.axis[0] * (sx * b.half[0]) + b.axis[1] * (sy * b.half[1]) + b.axis[2] * (sz * b.half[2]);
    }
}

// Czy punkt leży w pudle (z tolerancją), pomijając oś `skip` (wzdłuż normalnej liczymy głębokość osobno).
bool insideBoxExcept(const WorldBox& b, const Vec3& p, const Vec3& n) {
    const Vec3 d = p - b.center;
    for (int i = 0; i < 3; ++i) {
        if (std::abs(dot(b.axis[i], n)) > 0.95f) continue;   // oś normalnej - głębokość sprawdzana osobno
        if (std::abs(dot(d, b.axis[i])) > b.half[i] * 1.02f + 0.01f) return false;
    }
    return true;
}

// Pudło-pudło metodą osi rozdzielających (SAT): 3 osie A, 3 osie B, 9 iloczynów wektorowych. Brak przerwy
// na którejkolwiek osi = przenikanie; oś z najmniejszym nakładaniem daje normalną. Punkty kontaktu:
// wierzchołki jednego pudła, które weszły w drugie (skrzynia na skrzyni: 4 narożniki - stabilny stos).
bool boxBox(const WorldBox& A, const WorldBox& B, Manifold& out) {
    const Vec3 T = B.center - A.center;
    float bestOverlap = 1e30f;
    Vec3 bestAxis{0.0f, 1.0f, 0.0f};
    bool faceAxis = true;
    auto test = [&](Vec3 L, bool isFace) {
        const float len2 = lengthSq(L);
        if (len2 < 1e-8f) return true;   // równoległe krawędzie - oś zdegenerowana
        L = L * (1.0f / std::sqrt(len2));
        const float overlap = projectBox(A, L) + projectBox(B, L) - std::abs(dot(T, L));
        if (overlap < 0.0f) return false;
        // Osie ścian lekko preferowane (stabilniejsze kontakty niż krawędź-krawędź przy podobnym wyniku).
        const float score = isFace ? overlap : overlap * 1.05f + 0.01f;
        if (score < bestOverlap) {
            bestOverlap = score;
            bestAxis = dot(T, L) < 0.0f ? -L : L;
            faceAxis = isFace;
        }
        return true;
    };
    for (int i = 0; i < 3; ++i) {
        if (!test(A.axis[i], true) || !test(B.axis[i], true)) return false;
    }
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            if (!test(cross(A.axis[i], B.axis[j]), false)) return false;
        }
    }
    const Vec3 n = bestAxis;   // od A do B
    out.normal = n;
    const float maxA = dot(A.center, n) + projectBox(A, n);   // najdalej wysunięty punkt A wzdłuż n
    const float minB = dot(B.center, n) - projectBox(B, n);   // najbardziej cofnięty punkt B wzdłuż n
    Vec3 verts[8];
    if (faceAxis) {
        boxVertices(B, verts);
        for (const Vec3& v : verts) {
            const float depth = maxA - dot(v, n);
            if (depth > 0.0f && insideBoxExcept(A, v, n)) out.add(v + n * (depth * 0.5f), depth);
        }
        boxVertices(A, verts);
        for (const Vec3& v : verts) {
            const float depth = dot(v, n) - minB;
            if (depth > 0.0f && insideBoxExcept(B, v, n)) out.add(v - n * (depth * 0.5f), depth);
        }
    }
    if (out.count == 0) {
        // Krawędź o krawędź (albo wierzchołki tuż poza tolerancją): jeden punkt między podporami obu pudeł.
        Vec3 sa = A.center, sb = B.center;
        for (int i = 0; i < 3; ++i) {
            sa += A.axis[i] * (A.half[i] * (dot(A.axis[i], n) >= 0.0f ? 1.0f : -1.0f));
            sb -= B.axis[i] * (B.half[i] * (dot(B.axis[i], n) >= 0.0f ? 1.0f : -1.0f));
        }
        out.add((sa + sb) * 0.5f, std::min(bestOverlap, maxA - minB));
    }
    return true;
}

// Kontakt kuli (środek c, promień r) z terenem: płaszczyzna styczna pod środkiem kuli.
bool sphereTerrain(const Vec3& c, float r, const HeightFunction& height, Manifold& out) {
    const float h = height(c.x, c.z);
    if (c.y - r > h + 0.01f) return false;   // szybki test: kula wyraźnie nad terenem
    const Vec3 n = terrainNormal(height, c.x, c.z);
    const float dist = dot(c - Vec3{c.x, h, c.z}, n);   // odległość środka od płaszczyzny stycznej
    const float depth = r - dist;
    if (depth <= 0.0f) return false;
    if (out.count == 0) out.normal = -n;
    out.add(c - n * (r - depth * 0.5f), depth);
    return true;
}

} // namespace

void Manifold::add(const Vec3& p, float depth) {
    if (count < 4) {
        points[count++] = {p, depth};
        return;
    }
    // Pełno: zastępujemy najpłytszy punkt, jeśli nowy jest głębszy.
    int shallow = 0;
    for (int i = 1; i < 4; ++i) {
        if (points[i].depth < points[shallow].depth) shallow = i;
    }
    if (depth > points[shallow].depth) points[shallow] = {p, depth};
}

Vec3 closestPointOnSegment(const Vec3& p, const Vec3& q, const Vec3& x) {
    const Vec3 d = q - p;
    const float len2 = lengthSq(d);
    if (len2 < kEpsilon) return p;
    const float t = std::clamp(dot(x - p, d) / len2, 0.0f, 1.0f);
    return p + d * t;
}

Vec3 terrainNormal(const HeightFunction& height, float x, float z, float e) {
    const float hl = height(x - e, z), hr = height(x + e, z);
    const float hd = height(x, z - e), hu = height(x, z + e);
    return normalize(Vec3{hl - hr, 2.0f * e, hd - hu});
}

bool collideShapes(const ShapeInstance& a, const ShapeInstance& b, Manifold& out) {
    out.count = 0;
    const ShapeType ta = a.shape->type, tb = b.shape->type;
    // Kolejność par: kula < kapsuła < pudło. Para odwrotna - zamieniamy i odwracamy normalną.
    if (static_cast<int>(ta) > static_cast<int>(tb)) {
        if (!collideShapes(b, a, out)) return false;
        out.normal = -out.normal;
        std::swap(out.a, out.b);
        return true;
    }
    if (ta == ShapeType::Sphere && tb == ShapeType::Sphere) {
        return spheres(a.position, a.shape->radius, b.position, b.shape->radius, out);
    }
    if (ta == ShapeType::Sphere && tb == ShapeType::Capsule) {
        Vec3 p0, p1;
        capsuleSegment(b, p0, p1);
        return spheres(a.position, a.shape->radius, closestPointOnSegment(p0, p1, a.position), b.shape->radius, out);
    }
    if (ta == ShapeType::Capsule && tb == ShapeType::Capsule) {
        Vec3 a0, a1, b0, b1, ca, cb;
        capsuleSegment(a, a0, a1);
        capsuleSegment(b, b0, b1);
        closestPointsSegments(a0, a1, b0, b1, ca, cb);
        return spheres(ca, a.shape->radius, cb, b.shape->radius, out);
    }
    if (ta == ShapeType::Sphere && tb == ShapeType::Box) {
        return sphereBox(a.position, a.shape->radius, worldBox(b), out);
    }
    if (ta == ShapeType::Capsule && tb == ShapeType::Box) {
        Vec3 p0, p1;
        capsuleSegment(a, p0, p1);
        return capsuleBox(p0, p1, a.shape->radius, worldBox(b), out);
    }
    return boxBox(worldBox(a), worldBox(b), out);
}

bool collideTerrain(const ShapeInstance& a, const HeightFunction& height, Manifold& out) {
    out.count = 0;
    if (!height) return false;
    switch (a.shape->type) {
    case ShapeType::Sphere:
        return sphereTerrain(a.position, a.shape->radius, height, out);
    case ShapeType::Capsule: {
        Vec3 p0, p1;
        capsuleSegment(a, p0, p1);
        bool any = sphereTerrain(p0, a.shape->radius, height, out);
        any |= sphereTerrain(p1, a.shape->radius, height, out);
        return any;
    }
    case ShapeType::Box: {
        // Narożniki pudła pod powierzchnią terenu (głębokość wzdłuż normalnej).
        Vec3 verts[8];
        boxVertices(worldBox(a), verts);
        Vec3 nSum{};
        for (const Vec3& v : verts) {
            const float h = height(v.x, v.z);
            if (v.y >= h) continue;
            const Vec3 n = terrainNormal(height, v.x, v.z);
            const float depth = (h - v.y) * n.y;
            if (depth <= 0.0f) continue;
            nSum += n;
            out.add(v + n * (depth * 0.5f), depth);
        }
        if (out.count == 0) return false;
        out.normal = -normalize(nSum);
        return true;
    }
    }
    return false;
}

} // namespace engine3d::physics
