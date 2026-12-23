/**
 * contact_solver_wide.cpp - solver kontaktów SIMD: 8 kontaktów naraz (AVX2) albo 2 x 4 (SSE), wybór w czasie działania.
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
 *
 * KTÓRE INSTRUKCJE. Paczka ma zawsze 8 torów. Procesor z AVX2 liczy ją jednym rejestrem __m256, starszy - dwiema
 * połówkami SSE. Obliczenia są napisane raz (contact_solver_wide_kernel.inl) i włączone dwa razy: dla SSE i wewnątrz
 * `#pragma GCC target("avx2")` dla AVX2. Program jest skompilowany dla zwykłego x86-64, więc działa wszędzie,
 * a wariant AVX2 jest wołany tylko wtedy, gdy cpuFeatures() potwierdzi go na TYM komputerze (ENGINE_SIMD=sse wymusza SSE).
 */
#include <algorithm>
#include <cstddef>

#include "core/cpu_features.h"
#include "physics/physics_world.h"

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
#include <immintrin.h>
#define PHYS_WIDE_SSE 1
// AVX2 tylko w GCC/clang: wariant kompilowany z `#pragma GCC target`, reszta pliku zostaje dla zwykłego x86-64.
#if defined(__GNUC__) || defined(__clang__)
#define PHYS_WIDE_AVX2 1
#endif
#endif

namespace engine3d::physics {

namespace {

#if PHYS_WIDE_SSE
// Wariant SSE: rejestr __m128 = 4 kontakty. Paczka 8 torów liczona dwiema połówkami (tory 0-3 i 4-7).
namespace sse {
constexpr int kLanes = 4;
using F = __m128;
inline F load(const float* p) { return _mm_load_ps(p); }
inline void store(float* p, F v) { _mm_store_ps(p, v); }
inline F add(F a, F b) { return _mm_add_ps(a, b); }
inline F sub(F a, F b) { return _mm_sub_ps(a, b); }
inline F mul(F a, F b) { return _mm_mul_ps(a, b); }
inline F neg(F a) { return _mm_xor_ps(a, _mm_set1_ps(-0.0f)); }   // zmiana bitu znaku, jak jednoargumentowy minus
// max(0, x) jak std::max(x, 0.0f), clamp jak std::clamp - te same wyniki także dla zera ze znakiem.
inline F maxZero(F x) { return _mm_max_ps(_mm_setzero_ps(), x); }
inline F clamp(F v, F lo, F hi) { return _mm_min_ps(hi, _mm_max_ps(lo, v)); }
// Wiersze 4 ciał (po 16 liczb) -> 16 rejestrów "k-ta liczba wszystkich 4 ciał": 4 bloki 4 x 4, każdy transponowany
// w rejestrach (_MM_TRANSPOSE4_PS - same przestawienia, liczby się nie zmieniają).
inline void loadColumns(const float* rows, const int* ids, F* c) {
    const float* r[4];
    for (int lane = 0; lane < 4; ++lane) r[lane] = rows + static_cast<ptrdiff_t>(ids[lane]) * 16;
    for (int k = 0; k < 16; k += 4) {
        F a = _mm_load_ps(r[0] + k), b = _mm_load_ps(r[1] + k), cc = _mm_load_ps(r[2] + k), d = _mm_load_ps(r[3] + k);
        _MM_TRANSPOSE4_PS(a, b, cc, d);
        c[k] = a, c[k + 1] = b, c[k + 2] = cc, c[k + 3] = d;
    }
}
// Odwrotnie dla pierwszych 8 liczb wiersza; wiersz toru bez zapisu zostaje nietknięty.
inline void storeColumns(float* rows, const int* ids, const bool* write, const F* c) {
    for (int k = 0; k < 8; k += 4) {
        F a = c[k], b = c[k + 1], cc = c[k + 2], d = c[k + 3];
        _MM_TRANSPOSE4_PS(a, b, cc, d);
        const F out[4] = {a, b, cc, d};
        for (int lane = 0; lane < 4; ++lane) {
            if (write[lane]) _mm_store_ps(rows + static_cast<ptrdiff_t>(ids[lane]) * 16 + k, out[lane]);
        }
    }
}
#include "physics/contact_solver_wide_kernel.inl"
} // namespace sse
#else
// Bez SSE (inny procesor): te same działania na zwykłej tablicy 4 liczb - kompilator może je sam zwektoryzować.
namespace sse {
constexpr int kLanes = 4;
struct F { float v[4]; };
inline F load(const float* p) { return {{p[0], p[1], p[2], p[3]}}; }
inline void store(float* p, F a) { for (int i = 0; i < 4; ++i) p[i] = a.v[i]; }
#define PHYS_WIDE_OP(name, expr) inline F name(F a, F b) { F r; for (int i = 0; i < 4; ++i) { const float x = a.v[i], y = b.v[i]; r.v[i] = (expr); } return r; }
PHYS_WIDE_OP(add, x + y)
PHYS_WIDE_OP(sub, x - y)
PHYS_WIDE_OP(mul, x * y)
#undef PHYS_WIDE_OP
inline F neg(F a) { for (float& x : a.v) x = -x; return a; }
inline F maxZero(F a) { for (float& x : a.v) x = std::max(x, 0.0f); return a; }
inline F clamp(F v, F lo, F hi) { for (int i = 0; i < 4; ++i) v.v[i] = std::clamp(v.v[i], lo.v[i], hi.v[i]); return v; }
// Wersja SSE: 16 liczb wiersza ciała (prędkości, masy, tensor) dla 4 torów przepisane w kolumny - c[k] trzyma k-tą
// liczbę wszystkich 4 ciał paczki (układ "struktura tablic" potrzebny do liczenia 4 kontaktów naraz).
inline void loadColumns(const float* rows, const int* ids, F* c) {
    for (int k = 0; k < 16; ++k) {
        for (int lane = 0; lane < 4; ++lane) c[k].v[lane] = rows[static_cast<ptrdiff_t>(ids[lane]) * 16 + k];
    }
}
// Odwrotnie: pierwsze 8 liczb (prędkości) z kolumn z powrotem do wierszy ciał; `write` pomija puste tory.
inline void storeColumns(float* rows, const int* ids, const bool* write, const F* c) {
    for (int lane = 0; lane < 4; ++lane) {
        if (!write[lane]) continue;
        for (int k = 0; k < 8; ++k) rows[static_cast<ptrdiff_t>(ids[lane]) * 16 + k] = c[k].v[lane];
    }
}
#include "physics/contact_solver_wide_kernel.inl"
} // namespace sse
#endif

#if PHYS_WIDE_AVX2
// Wariant AVX2: rejestr __m256 = 8 kontaktów naraz. Wszystkie funkcje między push a pop kompilator może tłumaczyć
// na instrukcje AVX2 - dlatego wolno je wołać TYLKO, gdy cpuFeatures().avx2 (wybór w PhysicsWorld::wideLanes).
// Celowo bez FMA (mnożenie z dodawaniem w jednym kroku zaokrągla raz zamiast dwóch razy) - wynik musi być
// bit w bit taki sam jak zwykłego solvera i wariantu SSE.
#if defined(__clang__)
#pragma clang attribute push(__attribute__((target("avx2"))), apply_to = function)
#else
#pragma GCC push_options
#pragma GCC target("avx2")
#endif
namespace avx2 {
constexpr int kLanes = 8;
using F = __m256;
inline F load(const float* p) { return _mm256_load_ps(p); }
inline void store(float* p, F v) { _mm256_store_ps(p, v); }
inline F add(F a, F b) { return _mm256_add_ps(a, b); }
inline F sub(F a, F b) { return _mm256_sub_ps(a, b); }
inline F mul(F a, F b) { return _mm256_mul_ps(a, b); }
inline F neg(F a) { return _mm256_xor_ps(a, _mm256_set1_ps(-0.0f)); }
inline F maxZero(F x) { return _mm256_max_ps(_mm256_setzero_ps(), x); }
inline F clamp(F v, F lo, F hi) { return _mm256_min_ps(hi, _mm256_max_ps(lo, v)); }
// Transpozycja 8 x 8 w rejestrach: r[i] (wiersz i) -> r[k] (k-ta liczba wszystkich wierszy). Trzy etapy przestawień:
// przeplot par, przeplot czwórek, zamiana połówek 128-bit. Same przestawienia - liczby się nie zmieniają.
inline void transpose8(F* r) {
    const F t0 = _mm256_unpacklo_ps(r[0], r[1]), t1 = _mm256_unpackhi_ps(r[0], r[1]);
    const F t2 = _mm256_unpacklo_ps(r[2], r[3]), t3 = _mm256_unpackhi_ps(r[2], r[3]);
    const F t4 = _mm256_unpacklo_ps(r[4], r[5]), t5 = _mm256_unpackhi_ps(r[4], r[5]);
    const F t6 = _mm256_unpacklo_ps(r[6], r[7]), t7 = _mm256_unpackhi_ps(r[6], r[7]);
    const F u0 = _mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(1, 0, 1, 0)), u1 = _mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(3, 2, 3, 2));
    const F u2 = _mm256_shuffle_ps(t1, t3, _MM_SHUFFLE(1, 0, 1, 0)), u3 = _mm256_shuffle_ps(t1, t3, _MM_SHUFFLE(3, 2, 3, 2));
    const F u4 = _mm256_shuffle_ps(t4, t6, _MM_SHUFFLE(1, 0, 1, 0)), u5 = _mm256_shuffle_ps(t4, t6, _MM_SHUFFLE(3, 2, 3, 2));
    const F u6 = _mm256_shuffle_ps(t5, t7, _MM_SHUFFLE(1, 0, 1, 0)), u7 = _mm256_shuffle_ps(t5, t7, _MM_SHUFFLE(3, 2, 3, 2));
    r[0] = _mm256_permute2f128_ps(u0, u4, 0x20);
    r[1] = _mm256_permute2f128_ps(u1, u5, 0x20);
    r[2] = _mm256_permute2f128_ps(u2, u6, 0x20);
    r[3] = _mm256_permute2f128_ps(u3, u7, 0x20);
    r[4] = _mm256_permute2f128_ps(u0, u4, 0x31);
    r[5] = _mm256_permute2f128_ps(u1, u5, 0x31);
    r[6] = _mm256_permute2f128_ps(u2, u6, 0x31);
    r[7] = _mm256_permute2f128_ps(u3, u7, 0x31);
}
// Wersja AVX2: 8 wierszy wczytanych wprost rejestrami i transponowanych 8 x 8 w rejestrach (transpose8).
inline void loadColumns(const float* rows, const int* ids, F* c) {
    for (int half = 0; half < 16; half += 8) {
        for (int lane = 0; lane < 8; ++lane) c[half + lane] = _mm256_load_ps(rows + static_cast<ptrdiff_t>(ids[lane]) * 16 + half);
        transpose8(c + half);
    }
}
// AVX2: transpozycja z powrotem i zapis prędkości 8 ciał.
inline void storeColumns(float* rows, const int* ids, const bool* write, const F* c) {
    F r[8] = {c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7]};
    transpose8(r);
    for (int lane = 0; lane < 8; ++lane) {
        if (write[lane]) _mm256_store_ps(rows + static_cast<ptrdiff_t>(ids[lane]) * 16, r[lane]);
    }
}
#include "physics/contact_solver_wide_kernel.inl"
} // namespace avx2
#if defined(__clang__)
#pragma clang attribute pop
#else
#pragma GCC pop_options
#endif
#endif

} // namespace

// Szerokość paczki: 8 torów z AVX2 (gdy procesor ma), inaczej 4 (SSE). simdLanes = 4 wymusza SSE.
int PhysicsWorld::wideLanes() const {
#if PHYS_WIDE_AVX2
    if (simdLanes != 4 && cpuFeatures().avx2) return 8;
#endif
    return 4;
}

// Wiersze wszystkich ciał (statyczne i kinematyczne też - kontakty je czytają) + wiersz zer na końcu.
void PhysicsWorld::loadWideVelocities() {
    for (size_t i = 0; i < bodies_.size(); ++i) {
        const RigidBody& b = bodies_[i];
        if (!b.isDynamic()) continue;
        float* f = wideBodies_[i].f;
        f[0] = b.linearVelocity.x, f[1] = b.linearVelocity.y, f[2] = b.linearVelocity.z;
        f[4] = b.angularVelocity.x, f[5] = b.angularVelocity.y, f[6] = b.angularVelocity.z;
    }
}

// Prędkości z wierszy szerokiego solvera wracają do ciał (bodies_).
void PhysicsWorld::storeWideVelocities() {
    for (size_t i = 0; i < bodies_.size(); ++i) {
        RigidBody& b = bodies_[i];
        if (!b.isDynamic()) continue;
        const float* f = wideBodies_[i].f;
        b.linearVelocity = {f[0], f[1], f[2]};
        b.angularVelocity = {f[4], f[5], f[6]};
    }
}

// Przygotowanie szerokiego solvera: wiersze ciał (64 B: prędkości, masa, odwrotny tensor) i paczki kontaktów -
// w obrębie koloru (kolorowanie grafu) żadne dwa kontakty nie dzielą ciała, więc 4/8 kontaktów paczki można
// liczyć naraz bez wyścigu o prędkość tego samego ciała. Puste tory paczki mają masy 0 (nic nie zmieniają).
void PhysicsWorld::buildWideBatches() {
    const int noBody = static_cast<int>(bodies_.size());   // wiersz zer
    wideBodies_.resize(bodies_.size() + 1);
    for (size_t i = 0; i < bodies_.size(); ++i) {
        const RigidBody& b = bodies_[i];
        const Matrix3& I = b.invInertiaWorld;
        wideBodies_[i] = WideBodyRow{{b.linearVelocity.x, b.linearVelocity.y, b.linearVelocity.z, b.invMass,
                                      b.angularVelocity.x, b.angularVelocity.y, b.angularVelocity.z, I.col[0].x, I.col[0].y,
                                      I.col[0].z, I.col[1].x, I.col[1].y, I.col[1].z, I.col[2].x, I.col[2].y, I.col[2].z}};
    }
    wideBodies_[bodies_.size()] = WideBodyRow{};
    wideBatches_.clear();
    wideColorStart_.assign(1, 0);
    for (const std::vector<int>& color : contactColors_) {
        for (size_t first = 0; first < color.size(); first += kWideLanes) {
            WideBatch& wb = wideBatches_.emplace_back();
            wb = WideBatch{};   // zera: puste miejsca mają masy 0 i impulsy 0
            for (int lane = 0; lane < kWideLanes; ++lane) {
                wb.contact[lane] = -1;
                wb.bodyA[lane] = wb.bodyB[lane] = noBody;
                wb.writeA[lane] = wb.writeB[lane] = false;
                if (first + static_cast<size_t>(lane) >= color.size()) continue;
                const int ci = color[first + static_cast<size_t>(lane)];
                const SolverContact& c = contacts_[static_cast<size_t>(ci)];
                wb.contact[lane] = ci;
                wb.bodyA[lane] = c.a;
                wb.bodyB[lane] = c.b >= 0 ? c.b : noBody;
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

// Jedna iteracja dla paczki 8 torów: AVX2 liczy całą naraz, SSE - dwiema połówkami po 4 (druga tylko, gdy w paczce
// jest piąty kontakt). Połówki nie mają wspólnych ciał dynamicznych (ten sam kolor), więc kolejność nie zmienia wyniku.
void PhysicsWorld::solveWideBatch(WideBatch& wb, int iteration, int lanes) {
#if PHYS_WIDE_AVX2
    if (lanes == 8) {
        static_assert(avx2::kLanes == kWideLanes, "jeden rejestr AVX2 = cała paczka");
        avx2::solveLanes(wb, wideBodies_.data()->f, iteration, 0);
        return;
    }
#endif
    (void)lanes;
    sse::solveLanes(wb, wideBodies_.data()->f, iteration, 0);
    if (wb.contact[sse::kLanes] >= 0) sse::solveLanes(wb, wideBodies_.data()->f, iteration, sse::kLanes);
}

// Jedna iteracja solvera kontaktów paczkami: kolory po kolei, w kolorze paczki (równolegle na wątkach, gdy duże).
void PhysicsWorld::solveWide(int iteration) {
    const int lanes = wideLanes();
    // Wiersze ciał zbudował buildWideBatches; od tamtej chwili prędkości w bodies_ mogły zmienić przeguby (liczone
    // przed kontaktami w każdej iteracji) albo kontakty bez koloru z poprzedniej iteracji - wtedy wczytujemy je od nowa.
    if (!joints_.empty() || !serialContacts_.empty()) loadWideVelocities();
    for (size_t c = 0; c + 1 < wideColorStart_.size(); ++c) {
        const int first = wideColorStart_[c], count = wideColorStart_[c + 1] - first;
        runParallel(count, 8, [&](int begin, int end) {
            for (int k = begin; k < end; ++k) solveWideBatch(wideBatches_[static_cast<size_t>(first + k)], iteration, lanes);
        });
    }
    storeWideVelocities();   // przeguby, kontakty bez koloru, split impulse i całkowanie liczą na bodies_
    // Kontakty bez koloru (ciało w ponad 64 kolorach - rzadkie) zwykłym solverem, po kolorach.
    for (int idx : serialContacts_) solveContact(contacts_[static_cast<size_t>(idx)], iteration);
}

// Impulsy z paczek wracają do kontaktów (ciepły start następnego kroku zaczyna od nich).
void PhysicsWorld::storeWideImpulses() {
    for (const WideBatch& wb : wideBatches_) {
        for (int lane = 0; lane < kWideLanes; ++lane) {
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
