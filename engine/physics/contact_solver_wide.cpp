/**
 * contact_solver_wide.cpp - solver kontaktów SIMD: 4 kontakty naraz w jednej instrukcji SSE.
 *
 * SKĄD ZYSK. Zwykły solver (Sequential Impulses, physics_world.cpp) liczy kontakt po kontakcie: dla każdego punktu
 * prędkość względna, impuls, poprawa prędkości obu ciał. Procesor ma rejestry SSE na 4 liczby float - jedna instrukcja
 * dodaje albo mnoży 4 pary naraz. Pojedynczy wektor 3D marnowałby czwarte miejsce i wymagał dodawania "w poprzek"
 * rejestru, dlatego tu układamy dane inaczej: rejestr trzyma TĘ SAMĄ wielkość z 4 RÓŻNYCH kontaktów (np. normalna.x
 * kontaktów 0, 1, 2, 3). To układ SoA (struktura tablic) - Box2D v3 robi tak samo (po 4 albo 8 kontaktów).
 *
 * DLACZEGO WOLNO. Kontakty jednego koloru (buildContactColors) nie mają wspólnych ciał dynamicznych, więc 4 kontakty
 * w paczce nie wpływają na siebie - liczenie ich naraz daje ten sam wynik co po kolei. Prędkości ciał paczki pobieramy
 * raz (gather), liczymy wszystkie punkty i zapisujemy z powrotem (scatter) tylko ciałom dynamicznym - statyczne
 * i kinematyczne dzielone przez wiele kontaktów tylko czytamy, więc wątki się o nie nie ścigają.
 *
 * TEN SAM WYNIK. Każde działanie jest wykonywane w tej samej kolejności co w solveContact / applyImpulsePair, więc
 * wynik zgadza się ze zwykłym solverem z kolorowaniem (test `wideSolver` w tests/physics_tests.cpp).
 * Puste miejsca w paczce mają zerowe masy efektywne: impuls = prędkość * 0 = 0 i nic się nie zmienia.
 */
#include <algorithm>

#include "physics/physics_world.h"

#if defined(__SSE__) || defined(_M_X64)
#include <xmmintrin.h>
#define PHYS_WIDE_SSE 1
#endif

namespace engine3d::physics {

namespace {

#if PHYS_WIDE_SSE
using F4 = __m128;
inline F4 load(const float* p) { return _mm_load_ps(p); }
inline void store(float* p, F4 v) { _mm_store_ps(p, v); }
inline F4 add(F4 a, F4 b) { return _mm_add_ps(a, b); }
inline F4 sub(F4 a, F4 b) { return _mm_sub_ps(a, b); }
inline F4 mul(F4 a, F4 b) { return _mm_mul_ps(a, b); }
inline F4 neg(F4 a) { return _mm_xor_ps(a, _mm_set1_ps(-0.0f)); }   // zmiana bitu znaku, jak jednoargumentowy minus
// max(0, x) jak std::max(x, 0.0f), clamp jak std::clamp - te same wyniki także dla zera ze znakiem.
inline F4 maxZero(F4 x) { return _mm_max_ps(_mm_setzero_ps(), x); }
inline F4 clamp(F4 v, F4 lo, F4 hi) { return _mm_min_ps(hi, _mm_max_ps(lo, v)); }
#else
// Bez SSE (inny procesor): te same działania na zwykłej tablicy 4 liczb - kompilator może je sam zwektoryzować.
struct F4 { float v[4]; };
inline F4 load(const float* p) { return {{p[0], p[1], p[2], p[3]}}; }
inline void store(float* p, F4 a) { for (int i = 0; i < 4; ++i) p[i] = a.v[i]; }
#define PHYS_WIDE_OP(name, expr) inline F4 name(F4 a, F4 b) { F4 r; for (int i = 0; i < 4; ++i) { const float x = a.v[i], y = b.v[i]; r.v[i] = (expr); } return r; }
PHYS_WIDE_OP(add, x + y)
PHYS_WIDE_OP(sub, x - y)
PHYS_WIDE_OP(mul, x * y)
#undef PHYS_WIDE_OP
inline F4 neg(F4 a) { for (float& x : a.v) x = -x; return a; }
inline F4 maxZero(F4 a) { for (float& x : a.v) x = std::max(x, 0.0f); return a; }
inline F4 clamp(F4 v, F4 lo, F4 hi) { for (int i = 0; i < 4; ++i) v.v[i] = std::clamp(v.v[i], lo.v[i], hi.v[i]); return v; }
#endif

// Wektor 3D z 4 torów: x, y, z - każde po 4 kontakty.
struct V3 {
    F4 x, y, z;
};
inline V3 add(const V3& a, const V3& b) { return {add(a.x, b.x), add(a.y, b.y), add(a.z, b.z)}; }
inline V3 sub(const V3& a, const V3& b) { return {sub(a.x, b.x), sub(a.y, b.y), sub(a.z, b.z)}; }
inline V3 mul(const V3& a, F4 s) { return {mul(a.x, s), mul(a.y, s), mul(a.z, s)}; }
inline F4 dot(const V3& a, const V3& b) { return add(add(mul(a.x, b.x), mul(a.y, b.y)), mul(a.z, b.z)); }
inline V3 cross(const V3& a, const V3& b) {
    return {sub(mul(a.y, b.z), mul(a.z, b.y)), sub(mul(a.z, b.x), mul(a.x, b.z)), sub(mul(a.x, b.y), mul(a.y, b.x))};
}
inline V3 load3(const float* x, const float* y, const float* z) { return {load(x), load(y), load(z)}; }

// Macierz 3x3 z 4 torów (kolumny jak Matrix3): wynik = kolumna0 * v.x + kolumna1 * v.y + kolumna2 * v.z.
struct M3 {
    V3 col[3];
};
inline V3 mul(const M3& m, const V3& v) { return add(add(mul(m.col[0], v.x), mul(m.col[1], v.y)), mul(m.col[2], v.z)); }

// Stan ciał jednej strony kontaktu (A albo B) dla 4 torów.
struct WideBody {
    V3 v, w;
    F4 invMass;
    M3 invInertia;
};

// Pobranie ciał paczki do rejestrów. Brak ciała (teren, puste miejsce) - zera: prędkość 0, masa nieskończona.
WideBody gatherBodies(const std::vector<RigidBody>& bodies, const int ids[4]) {
    alignas(16) float f[22][4];
    for (int lane = 0; lane < 4; ++lane) {
        if (ids[lane] < 0) {
            for (auto& row : f) row[lane] = 0.0f;
            continue;
        }
        const RigidBody& b = bodies[static_cast<size_t>(ids[lane])];
        const float vals[22] = {b.linearVelocity.x, b.linearVelocity.y, b.linearVelocity.z, b.angularVelocity.x, b.angularVelocity.y,
                                b.angularVelocity.z, b.invMass, b.invInertiaWorld.col[0].x, b.invInertiaWorld.col[0].y,
                                b.invInertiaWorld.col[0].z, b.invInertiaWorld.col[1].x, b.invInertiaWorld.col[1].y,
                                b.invInertiaWorld.col[1].z, b.invInertiaWorld.col[2].x, b.invInertiaWorld.col[2].y,
                                b.invInertiaWorld.col[2].z, 0, 0, 0, 0, 0, 0};
        for (int k = 0; k < 22; ++k) f[k][lane] = vals[k];
    }
    WideBody wb;
    wb.v = load3(f[0], f[1], f[2]);
    wb.w = load3(f[3], f[4], f[5]);
    wb.invMass = load(f[6]);
    wb.invInertia.col[0] = load3(f[7], f[8], f[9]);
    wb.invInertia.col[1] = load3(f[10], f[11], f[12]);
    wb.invInertia.col[2] = load3(f[13], f[14], f[15]);
    return wb;
}

// Zapis prędkości z powrotem - tylko ciałom dynamicznym.
void scatterBodies(std::vector<RigidBody>& bodies, const int ids[4], const bool write[4], const WideBody& wb) {
    alignas(16) float f[6][4];
    store(f[0], wb.v.x);
    store(f[1], wb.v.y);
    store(f[2], wb.v.z);
    store(f[3], wb.w.x);
    store(f[4], wb.w.y);
    store(f[5], wb.w.z);
    for (int lane = 0; lane < 4; ++lane) {
        if (!write[lane]) continue;
        RigidBody& b = bodies[static_cast<size_t>(ids[lane])];
        b.linearVelocity = {f[0][lane], f[1][lane], f[2][lane]};
        b.angularVelocity = {f[3][lane], f[4][lane], f[5][lane]};
    }
}

// Impuls P w punkcie (ramiona rA, rB) - jak applyImpulsePair: A dostaje -P, B dostaje +P (liniowo i obrotowo).
inline void applyWideImpulse(WideBody& A, WideBody& B, const V3& rA, const V3& rB, const V3& P) {
    A.v = sub(A.v, mul(P, A.invMass));
    A.w = sub(A.w, mul(A.invInertia, cross(rA, P)));
    B.v = add(B.v, mul(P, B.invMass));
    B.w = add(B.w, mul(B.invInertia, cross(rB, P)));
}

// Prędkość względna punktu: (vB + wB x rB) - (vA + wA x rA), jak velocityAt(b) - velocityAt(a).
inline V3 relativeVelocity(const WideBody& A, const WideBody& B, const V3& rA, const V3& rB) {
    return sub(add(B.v, cross(B.w, rB)), add(A.v, cross(A.w, rA)));
}

} // namespace

void PhysicsWorld::buildWideBatches() {
    wideBatches_.clear();
    wideColorStart_.assign(1, 0);
    for (const std::vector<int>& color : contactColors_) {
        for (size_t first = 0; first < color.size(); first += 4) {
            WideBatch& wb = wideBatches_.emplace_back();
            wb = WideBatch{};   // zera: puste miejsca mają masy 0 i impulsy 0
            for (int lane = 0; lane < 4; ++lane) {
                wb.contact[lane] = -1;
                wb.bodyA[lane] = wb.bodyB[lane] = -1;
                wb.writeA[lane] = wb.writeB[lane] = false;
                if (first + static_cast<size_t>(lane) >= color.size()) continue;
                const int ci = color[first + static_cast<size_t>(lane)];
                const SolverContact& c = contacts_[static_cast<size_t>(ci)];
                wb.contact[lane] = ci;
                wb.bodyA[lane] = c.a;
                wb.bodyB[lane] = c.b >= 0 ? c.b : -1;
                wb.writeA[lane] = bodies_[static_cast<size_t>(c.a)].isDynamic();
                wb.writeB[lane] = c.b >= 0 && bodies_[static_cast<size_t>(c.b)].isDynamic();
                wb.nx[lane] = c.normal.x;
                wb.ny[lane] = c.normal.y;
                wb.nz[lane] = c.normal.z;
                wb.friction[lane] = c.friction;
                wb.pointCount = std::max(wb.pointCount, c.pointCount);
                for (int k = 0; k < c.pointCount; ++k) {
                    const SolverPoint& p = c.points[k];
                    WidePoint& q = wb.points[k];
                    q.rAx[lane] = p.rA.x, q.rAy[lane] = p.rA.y, q.rAz[lane] = p.rA.z;
                    q.rBx[lane] = p.rB.x, q.rBy[lane] = p.rB.y, q.rBz[lane] = p.rB.z;
                    q.t0x[lane] = p.tangent[0].x, q.t0y[lane] = p.tangent[0].y, q.t0z[lane] = p.tangent[0].z;
                    q.t1x[lane] = p.tangent[1].x, q.t1y[lane] = p.tangent[1].y, q.t1z[lane] = p.tangent[1].z;
                    q.normalMass[lane] = p.normalMass;
                    q.tangentMass0[lane] = p.tangentMass[0];
                    q.tangentMass1[lane] = p.tangentMass[1];
                    q.bias[lane] = p.bias;
                    q.normalImpulse[lane] = p.normalImpulse;
                    q.tangentImpulse0[lane] = p.tangentImpulse[0];
                    q.tangentImpulse1[lane] = p.tangentImpulse[1];
                }
            }
        }
        wideColorStart_.push_back(static_cast<int>(wideBatches_.size()));
    }
}

// Jedna iteracja dla paczki: najpierw tarcie wszystkich punktów, potem impulsy normalne, punkty na zmianę od przodu
// i od tyłu - dokładnie jak solveContact. Tor z mniejszą liczbą punktów ma w brakujących miejscach zerowe masy,
// więc przegląd od tyłu (od ostatniego miejsca paczki) daje dla niego tę samą kolejność co od jego ostatniego punktu.
void PhysicsWorld::solveWideBatch(WideBatch& wb, int iteration) {
    WideBody A = gatherBodies(bodies_, wb.bodyA);
    WideBody B = gatherBodies(bodies_, wb.bodyB);
    const V3 n = load3(wb.nx, wb.ny, wb.nz);
    const F4 friction = load(wb.friction);
    const bool reverse = (iteration & 1) != 0;
    const int count = wb.pointCount;
    for (int kk = 0; kk < count; ++kk) {
        WidePoint& q = wb.points[reverse ? count - 1 - kk : kk];
        const V3 rA = load3(q.rAx, q.rAy, q.rAz), rB = load3(q.rBx, q.rBy, q.rBz);
        const F4 maxFriction = mul(friction, load(q.normalImpulse));
        const F4 minFriction = neg(maxFriction);
        // Tarcie wzdłuż dwóch kierunków stycznych: impuls sumaryczny w stożku Coulomba |t| <= mu * n.
        const V3 tangents[2] = {load3(q.t0x, q.t0y, q.t0z), load3(q.t1x, q.t1y, q.t1z)};
        float* tangentMass[2] = {q.tangentMass0, q.tangentMass1};
        float* tangentImpulse[2] = {q.tangentImpulse0, q.tangentImpulse1};
        for (int t = 0; t < 2; ++t) {
            const F4 vt = dot(relativeVelocity(A, B, rA, rB), tangents[t]);
            F4 lambda = mul(neg(vt), load(tangentMass[t]));
            const F4 old = load(tangentImpulse[t]);
            const F4 total = clamp(add(old, lambda), minFriction, maxFriction);
            store(tangentImpulse[t], total);
            lambda = sub(total, old);
            applyWideImpulse(A, B, rA, rB, mul(tangents[t], lambda));
        }
    }
    for (int kk = 0; kk < count; ++kk) {
        WidePoint& q = wb.points[reverse ? count - 1 - kk : kk];
        const V3 rA = load3(q.rAx, q.rAy, q.rAz), rB = load3(q.rBx, q.rBy, q.rBz);
        const F4 vn = dot(relativeVelocity(A, B, rA, rB), n);
        F4 lambda = mul(add(neg(vn), load(q.bias)), load(q.normalMass));
        const F4 old = load(q.normalImpulse);
        const F4 total = maxZero(add(old, lambda));   // kontakt tylko odpycha
        store(q.normalImpulse, total);
        lambda = sub(total, old);
        applyWideImpulse(A, B, rA, rB, mul(n, lambda));
    }
    scatterBodies(bodies_, wb.bodyA, wb.writeA, A);
    scatterBodies(bodies_, wb.bodyB, wb.writeB, B);
}

void PhysicsWorld::solveWide(int iteration) {
    for (size_t c = 0; c + 1 < wideColorStart_.size(); ++c) {
        const int first = wideColorStart_[c], count = wideColorStart_[c + 1] - first;
        runParallel(count, 8, [&](int begin, int end) {
            for (int k = begin; k < end; ++k) solveWideBatch(wideBatches_[static_cast<size_t>(first + k)], iteration);
        });
    }
    // Kontakty bez koloru (ciało w ponad 64 kolorach - rzadkie) zwykłym solverem, po kolorach.
    for (int idx : serialContacts_) solveContact(contacts_[static_cast<size_t>(idx)], iteration);
}

void PhysicsWorld::storeWideImpulses() {
    for (const WideBatch& wb : wideBatches_) {
        for (int lane = 0; lane < 4; ++lane) {
            if (wb.contact[lane] < 0) continue;
            SolverContact& c = contacts_[static_cast<size_t>(wb.contact[lane])];
            for (int k = 0; k < c.pointCount; ++k) {
                c.points[k].normalImpulse = wb.points[k].normalImpulse[lane];
                c.points[k].tangentImpulse[0] = wb.points[k].tangentImpulse0[lane];
                c.points[k].tangentImpulse[1] = wb.points[k].tangentImpulse1[lane];
            }
        }
    }
}

} // namespace engine3d::physics
