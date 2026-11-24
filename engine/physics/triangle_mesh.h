#pragma once
/**
 * triangle_mesh.h - siatka trójkątów jako kształt kolizji (ShapeType::Mesh).
 *
 * Do czego: nieruchome otoczenie o dowolnym kształcie - rampa, misa, skała, wnętrze budynku, teren z modelu.
 * Kształty wypukłe (kula, kapsuła, pudło) zderzają się z każdym trójkątem osobno; drzewo AABB nad
 * trójkątami (to samo co faza szeroka świata) wybiera tylko trójkąty w pobliżu - siatka może mieć
 * dziesiątki tysięcy trójkątów.
 *
 * Siatka jest tylko statyczna albo kinematyczna (nie ma masy ani wnętrza - to sama powierzchnia).
 * Trójkąty są dwustronne: normalna kontaktu zawsze patrzy w stronę kształtu, który dotyka trójkąta.
 *
 * Jeden TriangleMesh może służyć wielu ciałom (Shape trzyma shared_ptr) - np. ta sama skała w kilku
 * miejscach. Współrzędne wierzchołków są w układzie ciała (pozycja i obrót ciała przesuwają całość).
 */
#include <cstdint>
#include <memory>
#include <vector>

#include "physics/aabb_tree.h"

namespace engine3d::physics {

class TriangleMesh {
public:
    // indices: po 3 na trójkąt. Trójkąty zdegenerowane (zerowe pole) są pomijane.
    static std::shared_ptr<const TriangleMesh> create(std::vector<Vec3> vertices, const std::vector<uint32_t>& indices);

    [[nodiscard]] int triangleCount() const { return static_cast<int>(tris_.size()); }
    void triangle(int i, Vec3& a, Vec3& b, Vec3& c) const {
        a = vertices_[tris_[i].v[0]];
        b = vertices_[tris_[i].v[1]];
        c = vertices_[tris_[i].v[2]];
    }
    // Normalna jednostkowa (z kolejności wierzchołków: (b - a) x (c - a)).
    [[nodiscard]] const Vec3& normal(int i) const { return tris_[i].normal; }
    [[nodiscard]] const Vec3& boundsLo() const { return lo_; }
    [[nodiscard]] const Vec3& boundsHi() const { return hi_; }
    [[nodiscard]] const std::vector<Vec3>& vertices() const { return vertices_; }

    // Trójkąty, których AABB przecina [lo, hi] (układ siatki): fn(numer trójkąta).
    template <class Fn>
    void query(const Vec3& lo, const Vec3& hi, Fn&& fn) const {
        tree_.query(lo, hi, [&](int t) {
            fn(t);
            return true;
        });
    }

    // Najbliższe trafienie promienia origin + t * dir (dir jednostkowy, układ siatki), t <= maxT.
    // Zwraca numer trójkąta albo -1.
    int raycast(const Vec3& origin, const Vec3& dir, float maxT, float& tHit) const;

private:
    struct Tri {
        uint32_t v[3];
        Vec3 normal;
    };
    std::vector<Vec3> vertices_;
    std::vector<Tri> tris_;
    AabbTree tree_;
    Vec3 lo_{}, hi_{};
};

// Przecięcie promienia z trójkątem (Möller-Trumbore): t >= 0 albo false. Dwustronne.
bool rayTriangle(const Vec3& origin, const Vec3& dir, const Vec3& a, const Vec3& b, const Vec3& c, float& t);
// Najbliższy punkt trójkąta do p (Ericson, "Real-Time Collision Detection" 5.1.5). interior = punkt leży
// we wnętrzu trójkąta (nie na krawędzi ani w wierzchołku).
Vec3 closestPointOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c, bool* interior = nullptr);

} // namespace engine3d::physics
