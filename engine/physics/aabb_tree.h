#pragma once
/**
 * aabb_tree.h - dynamiczne drzewo prostopadłościanów otaczających (BVH, "dynamic AABB tree").
 *
 * Liście to obiekty (ciała, trójkąty siatki) z ich AABB, węzły wewnętrzne - AABB obejmujące oba poddrzewa.
 * Zapytanie "co przecina ten prostopadłościan / ten promień" schodzi tylko do gałęzi, których AABB się
 * przecina - zamiast sprawdzać N obiektów, sprawdza ~log N węzłów (plus trafienia).
 *
 * Ruchome obiekty mają "gruby" AABB (z zapasem margin): dopóki prawdziwy AABB mieści się w grubym, drzewa
 * nie trzeba zmieniać - przebudowa liścia (usuń + wstaw) tylko co jakiś czas.
 *
 * Wstawianie wybiera miejsce o najmniejszym przyroście powierzchni (heurystyka SAH: koszt zapytania jest
 * proporcjonalny do powierzchni węzłów), a obroty jak w drzewie AVL utrzymują drzewo zbalansowane.
 * Ten sam algorytm co b2DynamicTree w Box2D, tu w 3D.
 *
 * Zapytania: drzewo binarne jest wygodne do zmian, ale schodzenie po nim to dużo skoków po pamięci (jeden węzeł =
 * jedno pudło). Dlatego prepareQueries() spłaszcza je do drzewa 4-kierunkowego (WideNode: 4 dzieci, ich pudła
 * w układzie "struktura tablic" - wszystkie x-y obok siebie), w którym jedna instrukcja SSE sprawdza 4 pudła naraz,
 * a drzewo jest dwa razy płytsze. Każda zmiana (insert/remove/move) unieważnia kopię - do następnego
 * prepareQueries() zapytania idą zwykłym drzewem binarnym (wynik ten sam, tylko wolniej). prepareQueries() woła
 * właściciel drzewa przed seriami zapytań (PhysicsWorld - w kroku, tłum - przed rozpychaniem), NIE wolno go wołać
 * równolegle z zapytaniami.
 *
 * Drzewo jest zwykłą wartością (wektory) - kopiuje się razem ze światem fizyki.
 */
#include <algorithm>
#include <cmath>
#include <vector>

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define ENGINE3D_AABB_TREE_SSE 1
#endif

#include "physics/physics_types.h"   // działania na Vec3 (+, -, *)

namespace engine3d::physics {

class AabbTree {
public:
    // Nowy liść; zwraca numer (proxy). AABB zostaje poszerzony o margin.
    int insert(const Vec3& lo, const Vec3& hi, int userData, float margin = 0.0f);
    void remove(int proxy);
    // Obiekt się przesunął: jeśli nowy AABB wychodzi poza gruby, liść jest wstawiany od nowa (z zapasem
    // margin w każdą stronę i dodatkowo w kierunku ruchu displacement). Zwraca true, gdy drzewo się zmieniło.
    bool move(int proxy, const Vec3& lo, const Vec3& hi, float margin, const Vec3& displacement = {});
    void clear();

    // Przebudowa szerokiej kopii do zapytań, jeśli drzewo zmieniło się od ostatniego razu (koszt liniowy w liczbie
    // węzłów, ok. 10 ns na liść). Wołać przed serią zapytań, nigdy równolegle z nimi.
    void prepareQueries();
    [[nodiscard]] bool wideReady() const { return !wideDirty_; }

    [[nodiscard]] int userData(int proxy) const { return nodes_[proxy].user; }
    [[nodiscard]] const Vec3& fatLo(int proxy) const { return nodes_[proxy].lo; }
    [[nodiscard]] const Vec3& fatHi(int proxy) const { return nodes_[proxy].hi; }
    [[nodiscard]] int height() const { return root_ < 0 ? 0 : nodes_[root_].height; }
    [[nodiscard]] int leafCount() const { return leaves_; }

    // Wszystkie liście, których AABB przecina [lo, hi]: fn(userData) -> false przerywa. Kolejność wyników zależy
    // od kształtu drzewa (jest powtarzalna, ale nie posortowana) - wołający, którzy potrzebują porządku, sortują.
    template <class Fn>
    void query(const Vec3& lo, const Vec3& hi, Fn&& fn) const {
        if (root_ < 0) return;
        if (!wideDirty_) {
            queryWide(lo, hi, fn);
            return;
        }
        int stack[256];
        int top = 0;
        stack[top++] = root_;
        while (top > 0) {
            const Node& n = nodes_[stack[--top]];
            if (!overlap(n.lo, n.hi, lo, hi)) continue;
            if (n.leaf()) {
                if (!fn(n.user)) return;
            } else if (top < 254) {
                stack[top++] = n.left;
                stack[top++] = n.right;
            }
        }
    }

    // Liście, których AABB przecina promień origin + t * dir, t w [0, maxT]: fn(userData, maxT) zwraca
    // nowe maxT (np. odległość trafienia - dalsze gałęzie są pomijane), < 0 przerywa.
    template <class Fn>
    void raycast(const Vec3& origin, const Vec3& dir, float maxT, Fn&& fn) const {
        if (root_ < 0) return;
        const Vec3 inv{std::abs(dir.x) > 1e-12f ? 1.0f / dir.x : 1e12f, std::abs(dir.y) > 1e-12f ? 1.0f / dir.y : 1e12f,
                       std::abs(dir.z) > 1e-12f ? 1.0f / dir.z : 1e12f};
        if (!wideDirty_) {
            raycastWide(origin, inv, maxT, fn);
            return;
        }
        int stack[256];
        int top = 0;
        stack[top++] = root_;
        while (top > 0) {
            const Node& n = nodes_[stack[--top]];
            if (!rayHitsBox(origin, inv, n.lo, n.hi, maxT)) continue;
            if (n.leaf()) {
                maxT = fn(n.user, maxT);
                if (maxT < 0.0f) return;
            } else if (top < 254) {
                stack[top++] = n.left;
                stack[top++] = n.right;
            }
        }
    }

    static bool overlap(const Vec3& aLo, const Vec3& aHi, const Vec3& bLo, const Vec3& bHi) {
        return aLo.x <= bHi.x && aHi.x >= bLo.x && aLo.y <= bHi.y && aHi.y >= bLo.y && aLo.z <= bHi.z && aHi.z >= bLo.z;
    }
    // Metoda płyt: przedział t, w którym promień jest w każdej z trzech par płaszczyzn pudła.
    static bool rayHitsBox(const Vec3& o, const Vec3& inv, const Vec3& lo, const Vec3& hi, float maxT) {
        float t0 = 0.0f, t1 = maxT;
        const float os[3] = {o.x, o.y, o.z}, is[3] = {inv.x, inv.y, inv.z};
        const float ls[3] = {lo.x, lo.y, lo.z}, hs[3] = {hi.x, hi.y, hi.z};
        for (int i = 0; i < 3; ++i) {
            float a = (ls[i] - os[i]) * is[i], b = (hs[i] - os[i]) * is[i];
            if (a > b) std::swap(a, b);
            t0 = a > t0 ? a : t0;
            t1 = b < t1 ? b : t1;
            if (t0 > t1) return false;
        }
        return true;
    }

private:
    struct Node {
        Vec3 lo{}, hi{};
        int parent = -1, left = -1, right = -1;
        int user = -1;
        int height = 0;   // -1 = wolny węzeł
        [[nodiscard]] bool leaf() const { return left < 0; }
    };
    int allocate();
    void release(int node);
    void insertLeaf(int leaf);
    void removeLeaf(int leaf);
    int balance(int node);
    void refit(int node);   // od węzła w górę: AABB i wysokości
    static float area(const Vec3& lo, const Vec3& hi);

    // Węzeł drzewa 4-kierunkowego: pudła 4 dzieci jako kolumny (loX[k] = lo.x k-tego dziecka) - jeden odczyt
    // 16 bajtów daje tę samą współrzędną wszystkich czterech, gotową do porównania w rejestrze SSE. 128 bajtów =
    // dokładnie dwie linie pamięci podręcznej. child[k]: >= 0 - numer węzła w wide_, kLeafChild - liść (user[k]),
    // kEmptyChild - wolne miejsce (pudło w nieskończoności - nic go nie przecina).
    static constexpr int kLeafChild = -1, kEmptyChild = -2;
    struct alignas(64) WideNode {
        float loX[4], loY[4], loZ[4];
        float hiX[4], hiY[4], hiZ[4];
        int child[4];
        int user[4];
    };

    // Maska bitowa dzieci węzła, których pudło przecina [lo, hi] (bit k = dziecko k).
    static int overlapMask(const WideNode& w, const Vec3& lo, const Vec3& hi) {
#ifdef ENGINE3D_AABB_TREE_SSE
        // Ten sam warunek co overlap(): pudło.lo <= zapytanie.hi i pudło.hi >= zapytanie.lo na każdej osi.
        __m128 m = _mm_and_ps(_mm_cmple_ps(_mm_load_ps(w.loX), _mm_set1_ps(hi.x)), _mm_cmpge_ps(_mm_load_ps(w.hiX), _mm_set1_ps(lo.x)));
        m = _mm_and_ps(m, _mm_and_ps(_mm_cmple_ps(_mm_load_ps(w.loY), _mm_set1_ps(hi.y)), _mm_cmpge_ps(_mm_load_ps(w.hiY), _mm_set1_ps(lo.y))));
        m = _mm_and_ps(m, _mm_and_ps(_mm_cmple_ps(_mm_load_ps(w.loZ), _mm_set1_ps(hi.z)), _mm_cmpge_ps(_mm_load_ps(w.hiZ), _mm_set1_ps(lo.z))));
        return _mm_movemask_ps(m);
#else
        int mask = 0;
        for (int k = 0; k < 4; ++k) {
            if (overlap({w.loX[k], w.loY[k], w.loZ[k]}, {w.hiX[k], w.hiY[k], w.hiZ[k]}, lo, hi)) mask |= 1 << k;
        }
        return mask;
#endif
    }

    // Promień kontra 4 pudła naraz (metoda płyt jak rayHitsBox): maska trafionych, a w tEnter - odległość wejścia
    // w każde pudło (do odwiedzania bliższych najpierw i do odrzucenia, gdy w międzyczasie maxT zmalało).
    static int rayMask(const WideNode& w, const Vec3& o, const Vec3& inv, float maxT, float tEnter[4]) {
#ifdef ENGINE3D_AABB_TREE_SSE
        __m128 t0 = _mm_setzero_ps(), t1 = _mm_set1_ps(maxT);
        const auto axis = [&](const float* lo, const float* hi, float oc, float ic) {
            const __m128 ov = _mm_set1_ps(oc), iv = _mm_set1_ps(ic);
            const __m128 a = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(lo), ov), iv);
            const __m128 b = _mm_mul_ps(_mm_sub_ps(_mm_load_ps(hi), ov), iv);
            t0 = _mm_max_ps(t0, _mm_min_ps(a, b));
            t1 = _mm_min_ps(t1, _mm_max_ps(a, b));
        };
        axis(w.loX, w.hiX, o.x, inv.x);
        axis(w.loY, w.hiY, o.y, inv.y);
        axis(w.loZ, w.hiZ, o.z, inv.z);
        _mm_storeu_ps(tEnter, t0);
        return _mm_movemask_ps(_mm_cmple_ps(t0, t1));
#else
        int mask = 0;
        for (int k = 0; k < 4; ++k) {
            const Vec3 lo{w.loX[k], w.loY[k], w.loZ[k]}, hi{w.hiX[k], w.hiY[k], w.hiZ[k]};
            float t0 = 0.0f;
            const float os[3] = {o.x, o.y, o.z}, is[3] = {inv.x, inv.y, inv.z};
            const float ls[3] = {lo.x, lo.y, lo.z}, hs[3] = {hi.x, hi.y, hi.z};
            for (int i = 0; i < 3; ++i) t0 = std::max(t0, std::min((ls[i] - os[i]) * is[i], (hs[i] - os[i]) * is[i]));
            tEnter[k] = t0;
            if (rayHitsBox(o, inv, lo, hi, maxT)) mask |= 1 << k;
        }
        return mask;
#endif
    }

    // Zapytanie o pudełko na szerokiej kopii: każdy węzeł ma 4 dzieci, a jeden test SIMD sprawdza wszystkie 4 pudełka
    // naraz (overlapMask - bit na dziecko). Własny stos zamiast rekurencji.
    template <class Fn>
    void queryWide(const Vec3& lo, const Vec3& hi, Fn& fn) const {
        int stack[256];
        int top = 0;
        stack[top++] = 0;   // korzeń szerokiego drzewa
        while (top > 0) {
            const WideNode& w = wide_[static_cast<size_t>(stack[--top])];
            // Dzieci od ostatniego - na stos trafiają w odwrotnej kolejności, więc zdejmowane są od pierwszego.
            for (int mask = overlapMask(w, lo, hi); mask != 0;) {
                const int k = 31 - __builtin_clz(static_cast<unsigned>(mask));
                mask &= ~(1 << k);
                const int c = w.child[k];
                if (c >= 0) {
                    if (top < 255) stack[top++] = c;
                } else if (c == kLeafChild) {
                    if (!fn(w.user[k])) return;
                }
            }
        }
    }

    // Promień przez szeroką kopię drzewa (test płyt promień-pudło dla 4 dzieci naraz, `inv` = 1 / kierunek).
    template <class Fn>
    void raycastWide(const Vec3& origin, const Vec3& inv, float maxT, Fn& fn) const {
        // Na stosie także liście i odległość wejścia: najbliższe pudło zdejmowane pierwsze, a pudło, do którego
        // promień wchodzi dalej niż obecne maxT (fn je skróciło), jest pomijane bez ponownego testu.
        struct Entry {
            float t;
            int child, user;
        };
        Entry stack[256];
        int top = 0;
        stack[top++] = {0.0f, 0, 0};
        while (top > 0) {
            const Entry e = stack[--top];
            if (e.t > maxT) continue;
            if (e.child == kLeafChild) {
                maxT = fn(e.user, maxT);
                if (maxT < 0.0f) return;
                continue;
            }
            const WideNode& w = wide_[static_cast<size_t>(e.child)];
            float tEnter[4];
            const int mask = rayMask(w, origin, inv, maxT, tEnter);
            // Trafione dzieci od najdalszego do najbliższego (najbliższe na wierzch stosu).
            const int first = top;
            for (int k = 0; k < 4; ++k) {
                if ((mask & (1 << k)) == 0 || w.child[k] == kEmptyChild || top >= 255) continue;
                Entry n{tEnter[k], w.child[k], w.user[k]};
                int j = top++;
                while (j > first && stack[j - 1].t < n.t) {
                    stack[j] = stack[j - 1];
                    --j;
                }
                stack[j] = n;
            }
        }
    }

    void buildWide();

    std::vector<Node> nodes_;
    std::vector<int> free_;
    int root_ = -1;
    int leaves_ = 0;
    std::vector<WideNode> wide_;
    bool wideDirty_ = true;
};

} // namespace engine3d::physics
