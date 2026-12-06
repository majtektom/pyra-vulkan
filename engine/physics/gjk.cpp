// GJK - odległość dwóch brył wypukłych.
#include "physics/gjk.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace engine3d::physics {

Vec3 ConvexCore::support(const Vec3& dir) const {
    const Vec3 local = rotateVector(conjugate(orientation), dir);
    int best = 0;
    float bd = dot(points[0], local);
    for (int i = 1; i < count; ++i) {
        const float d = dot(points[i], local);
        if (d > bd) {
            bd = d;
            best = i;
        }
    }
    return position + rotateVector(orientation, points[best]);
}

namespace {

// Wierzchołek różnicy Minkowskiego: w = a - b, pamiętamy też a i b (do najbliższych punktów).
struct SupportPoint {
    Vec3 w, a, b;
};

// Punkt podparcia różnicy Minkowskiego A - B w kierunku dir: najdalszy punkt A w dir minus najdalszy punkt B w -dir.
// Pamiętamy też oba punkty składowe - z nich na końcu liczymy najbliższe punkty brył.
SupportPoint supportAB(const ConvexCore& A, const ConvexCore& B, const Vec3& dir) {
    const Vec3 a = A.support(dir), b = B.support(-dir);
    return {a - b, a, b};
}

// Najbliższy początkowi punkt sympleksu (1-4 wierzchołki) i jego wagi barycentryczne. Sympleks jest
// redukowany do wierzchołków o dodatniej wadze (reszta nie jest potrzebna). Zwraca false, gdy
// czworościan zawiera początek.
struct Simplex {
    SupportPoint v[4];
    float w[4] = {};
    int n = 0;
};

// Zostawia w sympleksie tylko wybrane wierzchołki (z podanymi wagami barycentrycznymi).
void keep(Simplex& s, std::initializer_list<int> ids, std::initializer_list<float> weights) {
    SupportPoint nv[4];
    float nw[4];
    int k = 0;
    auto wi = weights.begin();
    for (int id : ids) {
        nv[k] = s.v[id];
        nw[k] = *wi++;
        ++k;
    }
    for (int i = 0; i < k; ++i) {
        s.v[i] = nv[i];
        s.w[i] = nw[i];
    }
    s.n = k;
}

// Najbliższy początkowi punkt odcinka ab: rzut początku na prostą (t = -a·ab / |ab|^2) obcięty do odcinka; gdy wypada
// poza koniec, sympleks zmniejsza się do jednego wierzchołka.
void closestSegment(Simplex& s, int i, int j) {
    const Vec3 a = s.v[i].w, b = s.v[j].w;
    const Vec3 ab = b - a;
    const float t = dot(-a, ab);
    const float len2 = lengthSq(ab);
    if (t <= 0.0f || len2 < 1e-20f) {
        keep(s, {i}, {1.0f});
    } else if (t >= len2) {
        keep(s, {j}, {1.0f});
    } else {
        const float u = t / len2;
        keep(s, {i, j}, {1.0f - u, u});
    }
}

// Trójkąt: obszary Woronoja jak w closestPointOnTriangle, ale z wagami.
void closestTriangle(Simplex& s, int ia, int ib, int ic) {
    const Vec3 a = s.v[ia].w, b = s.v[ib].w, c = s.v[ic].w;
    const Vec3 ab = b - a, ac = c - a, ap = -a;
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) return keep(s, {ia}, {1.0f});
    const Vec3 bp = -b;
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) return keep(s, {ib}, {1.0f});
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        const float v = d1 / (d1 - d3);
        return keep(s, {ia, ib}, {1.0f - v, v});
    }
    const Vec3 cp = -c;
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) return keep(s, {ic}, {1.0f});
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        const float w = d2 / (d2 - d6);
        return keep(s, {ia, ic}, {1.0f - w, w});
    }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return keep(s, {ib, ic}, {1.0f - w, w});
    }
    const float denom = 1.0f / (va + vb + vc);
    keep(s, {ia, ib, ic}, {va * denom, vb * denom, vc * denom});
}

// Czworościan: początek po zewnętrznej stronie którejś ściany -> najbliższy punkt tej ściany (najbliższa
// z takich ścian); po wewnętrznej stronie wszystkich - początek w środku (przenikanie).
bool closestTetra(Simplex& s) {
    static constexpr int kFaces[4][4] = {{0, 1, 2, 3}, {0, 3, 1, 2}, {0, 2, 3, 1}, {1, 3, 2, 0}};   // ściana + wierzchołek naprzeciw
    Simplex best;
    float bestDist = 1e30f;
    bool outside = false;
    for (const auto& f : kFaces) {
        const Vec3 a = s.v[f[0]].w, b = s.v[f[1]].w, c = s.v[f[2]].w, d = s.v[f[3]].w;
        Vec3 n = cross(b - a, c - a);
        if (dot(n, d - a) > 0.0f) n = -n;    // normalna od czwartego wierzchołka
        if (dot(n, -a) <= 0.0f) continue;    // początek po tej samej stronie co czwarty wierzchołek
        outside = true;
        Simplex t = s;
        closestTriangle(t, f[0], f[1], f[2]);
        Vec3 p{};
        for (int i = 0; i < t.n; ++i) p += t.v[i].w * t.w[i];
        const float dist = lengthSq(p);
        if (dist < bestDist) {
            bestDist = dist;
            best = t;
        }
    }
    if (!outside) return false;
    s = best;
    return true;
}

// Punkt sympleksu z wag barycentrycznych (suma wag = 1).
Vec3 simplexPoint(const Simplex& s) {
    Vec3 p{};
    for (int i = 0; i < s.n; ++i) p += s.v[i].w * s.w[i];
    return p;
}

} // namespace

// GJK: odległość dwóch brył wypukłych = odległość początku układu od różnicy Minkowskiego A - B (zbioru a - b).
// Budujemy sympleks (punkt, odcinek, trójkąt, czworościan) z punktów podparcia i w każdym kroku szukamy na nim
// punktu najbliższego początkowi; nowy punkt podparcia bierzemy w kierunku do początku. Gdy nie ma postępu -
// koniec; gdy początek jest w środku - bryły się przenikają (wtedy głębokość liczy EPA albo SAT).
GjkResult gjkDistance(const ConvexCore& A, const ConvexCore& B) {
    GjkResult r;
    Simplex s;
    Vec3 dir = B.position - A.position;
    if (lengthSq(dir) < 1e-12f) dir = {1.0f, 0.0f, 0.0f};
    s.v[0] = supportAB(A, B, -dir);
    s.w[0] = 1.0f;
    s.n = 1;
    Vec3 v = s.v[0].w;
    for (int iter = 0; iter < 64; ++iter) {
        const float v2 = lengthSq(v);
        if (v2 < 1e-12f) {
            r.overlap = true;   // początek na sympleksie - styk albo przenikanie
            return r;
        }
        const SupportPoint p = supportAB(A, B, -v);
        // Bez postępu: nowy punkt nie jest bliżej początku niż obecny sympleks (warunek zbieżności).
        if (v2 - dot(v, p.w) <= 1e-6f * v2) break;
        bool duplicate = false;
        for (int i = 0; i < s.n; ++i) duplicate |= lengthSq(s.v[i].w - p.w) < 1e-12f;
        if (duplicate) break;
        s.v[s.n++] = p;
        switch (s.n) {
        case 2: closestSegment(s, 0, 1); break;
        case 3: closestTriangle(s, 0, 1, 2); break;
        case 4:
            if (!closestTetra(s)) {
                r.overlap = true;
                return r;
            }
            break;
        default: break;
        }
        const Vec3 nv = simplexPoint(s);
        if (lengthSq(nv) >= v2) break;   // zabezpieczenie przed zapętleniem (błędy zaokrągleń)
        v = nv;
    }
    r.distance = length(v);
    for (int i = 0; i < s.n; ++i) {
        r.pointA += s.v[i].a * s.w[i];
        r.pointB += s.v[i].b * s.w[i];
    }
    return r;
}

} // namespace engine3d::physics
