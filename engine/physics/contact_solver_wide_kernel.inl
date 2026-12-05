// contact_solver_wide_kernel.inl - obliczenia jednej paczki solvera SIMD, wspólne dla wszystkich szerokości rejestrów.
//
// Plik włączany KILKA razy przez contact_solver_wide.cpp, za każdym razem w innej przestrzeni nazw, w której są już:
//   F            - typ rejestru (__m128 = 4 x float dla SSE, __m256 = 8 x float dla AVX2),
//   kLanes       - liczba torów w rejestrze (4 albo 8),
//   load/store/add/sub/mul/neg/maxZero/clamp - działania na F,
//   loadColumns/storeColumns - transpozycja wierszy ciał (PhysicsWorld::WideBodyRow, 16 liczb) na rejestry i z powrotem.
// Wariant AVX2 jest włączany wewnątrz `#pragma GCC target("avx2")` - kompilator może tam użyć instrukcji AVX2, choć
// reszta programu jest skompilowana dla zwykłego x86-64. Który wariant liczy, wybiera PhysicsWorld::wideLanes() w czasie
// działania (core/cpu_features.h). Nie dopisywać tu #include ani funkcji spoza tej przestrzeni nazw.

// Wektor 3D z kLanes torów: x, y, z - każde po kLanes kontaktów.
struct V3 {
    F x, y, z;
};
inline V3 add(const V3& a, const V3& b) { return {add(a.x, b.x), add(a.y, b.y), add(a.z, b.z)}; }
inline V3 sub(const V3& a, const V3& b) { return {sub(a.x, b.x), sub(a.y, b.y), sub(a.z, b.z)}; }
inline V3 mul(const V3& a, F s) { return {mul(a.x, s), mul(a.y, s), mul(a.z, s)}; }
inline F dot(const V3& a, const V3& b) { return add(add(mul(a.x, b.x), mul(a.y, b.y)), mul(a.z, b.z)); }
inline V3 cross(const V3& a, const V3& b) {
    return {sub(mul(a.y, b.z), mul(a.z, b.y)), sub(mul(a.z, b.x), mul(a.x, b.z)), sub(mul(a.x, b.y), mul(a.y, b.x))};
}
inline V3 load3(const float* x, const float* y, const float* z) { return {load(x), load(y), load(z)}; }

// Macierz 3x3 z kLanes torów (kolumny jak Matrix3): wynik = kolumna0 * v.x + kolumna1 * v.y + kolumna2 * v.z.
struct M3 {
    V3 col[3];
};
inline V3 mul(const M3& m, const V3& v) { return add(add(mul(m.col[0], v.x), mul(m.col[1], v.y)), mul(m.col[2], v.z)); }

// Stan ciał jednej strony kontaktu (A albo B) dla kLanes torów.
struct WideBody {
    V3 v, w;
    F invMass;
    M3 invInertia;
};

// Pobranie ciał paczki do rejestrów: wiersz ciała (16 liczb) każdego toru, transponowany - rejestr c[k] trzyma k-tą
// liczbę wiersza ze wszystkich torów. Brak ciała (teren, puste miejsce) wskazuje wiersz zer: prędkość 0, masa
// nieskończona.
inline WideBody gatherBodies(const float* rows, const int* ids) {
    F c[16];
    loadColumns(rows, ids, c);
    WideBody wb;
    wb.v = {c[0], c[1], c[2]};
    wb.invMass = c[3];
    wb.w = {c[4], c[5], c[6]};
    wb.invInertia.col[0] = {c[7], c[8], c[9]};
    wb.invInertia.col[1] = {c[10], c[11], c[12]};
    wb.invInertia.col[2] = {c[13], c[14], c[15]};
    return wb;
}

// Zapis prędkości z powrotem - pierwsze 8 liczb wiersza (v, 1/masa bez zmian, w, pierwsza liczba tensora bez zmian),
// tylko torom z ciałem dynamicznym: wiersze statycznych i kinematycznych czyta naraz wiele wątków.
inline void scatterBodies(float* rows, const int* ids, const bool* write, const WideBody& wb) {
    const F c[8] = {wb.v.x, wb.v.y, wb.v.z, wb.invMass, wb.w.x, wb.w.y, wb.w.z, wb.invInertia.col[0].x};
    storeColumns(rows, ids, write, c);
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

// Jedna iteracja dla torów [lane0, lane0 + kLanes) paczki: najpierw tarcie wszystkich punktów, potem impulsy normalne,
// punkty na zmianę od przodu i od tyłu - dokładnie jak solveContact. Tor z mniejszą liczbą punktów ma w brakujących
// miejscach zerowe masy, więc przegląd od tyłu (od ostatniego miejsca paczki) daje dla niego tę samą kolejność co od
// jego ostatniego punktu. Batch - prywatny typ PhysicsWorld::WideBatch (wywnioskowany z argumentu), rows - początek
// wideBodies_ (16 liczb na ciało).
template <class Batch>
void solveLanes(Batch& wb, float* rows, int iteration, int lane0) {
    WideBody A = gatherBodies(rows, wb.bodyA + lane0);
    WideBody B = gatherBodies(rows, wb.bodyB + lane0);
    const V3 n = load3(wb.nx + lane0, wb.ny + lane0, wb.nz + lane0);
    const F friction = load(wb.friction + lane0);
    const bool reverse = (iteration & 1) != 0;
    const int count = wb.pointCount;
    for (int kk = 0; kk < count; ++kk) {
        auto& q = wb.points[reverse ? count - 1 - kk : kk];
        const V3 rA = load3(q.rAx + lane0, q.rAy + lane0, q.rAz + lane0), rB = load3(q.rBx + lane0, q.rBy + lane0, q.rBz + lane0);
        const F maxFriction = mul(friction, load(q.normalImpulse + lane0));
        const F minFriction = neg(maxFriction);
        // Tarcie wzdłuż dwóch kierunków stycznych: impuls sumaryczny w stożku Coulomba |t| <= mu * n.
        const V3 tangents[2] = {load3(q.t0x + lane0, q.t0y + lane0, q.t0z + lane0), load3(q.t1x + lane0, q.t1y + lane0, q.t1z + lane0)};
        float* tangentMass[2] = {q.tangentMass0 + lane0, q.tangentMass1 + lane0};
        float* tangentImpulse[2] = {q.tangentImpulse0 + lane0, q.tangentImpulse1 + lane0};
        for (int t = 0; t < 2; ++t) {
            const F vt = dot(relativeVelocity(A, B, rA, rB), tangents[t]);
            F lambda = mul(neg(vt), load(tangentMass[t]));
            const F old = load(tangentImpulse[t]);
            const F total = clamp(add(old, lambda), minFriction, maxFriction);
            store(tangentImpulse[t], total);
            lambda = sub(total, old);
            applyWideImpulse(A, B, rA, rB, mul(tangents[t], lambda));
        }
    }
    for (int kk = 0; kk < count; ++kk) {
        auto& q = wb.points[reverse ? count - 1 - kk : kk];
        const V3 rA = load3(q.rAx + lane0, q.rAy + lane0, q.rAz + lane0), rB = load3(q.rBx + lane0, q.rBy + lane0, q.rBz + lane0);
        const F vn = dot(relativeVelocity(A, B, rA, rB), n);
        F lambda = mul(add(neg(vn), load(q.bias + lane0)), load(q.normalMass + lane0));
        const F old = load(q.normalImpulse + lane0);
        const F total = maxZero(add(old, lambda));   // kontakt tylko odpycha
        store(q.normalImpulse + lane0, total);
        lambda = sub(total, old);
        applyWideImpulse(A, B, rA, rB, mul(n, lambda));
    }
    scatterBodies(rows, wb.bodyA + lane0, wb.writeA + lane0, A);
    scatterBodies(rows, wb.bodyB + lane0, wb.writeB + lane0, B);
}
