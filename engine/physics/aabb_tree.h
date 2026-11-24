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
 * Drzewo jest zwykłą wartością (wektory) - kopiuje się razem ze światem fizyki.
 */
#include <vector>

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

    [[nodiscard]] int userData(int proxy) const { return nodes_[proxy].user; }
    [[nodiscard]] const Vec3& fatLo(int proxy) const { return nodes_[proxy].lo; }
    [[nodiscard]] const Vec3& fatHi(int proxy) const { return nodes_[proxy].hi; }
    [[nodiscard]] int height() const { return root_ < 0 ? 0 : nodes_[root_].height; }
    [[nodiscard]] int leafCount() const { return leaves_; }

    // Wszystkie liście, których AABB przecina [lo, hi]: fn(userData) -> false przerywa.
    template <class Fn>
    void query(const Vec3& lo, const Vec3& hi, Fn&& fn) const {
        if (root_ < 0) return;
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

    std::vector<Node> nodes_;
    std::vector<int> free_;
    int root_ = -1;
    int leaves_ = 0;
};

} // namespace engine3d::physics
