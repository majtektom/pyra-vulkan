// Siatka trójkątów do kolizji: budowa (normalne, drzewo AABB), promień, najbliższy punkt trójkąta.
#include "physics/triangle_mesh.h"

#include <algorithm>
#include <cmath>

namespace engine3d::physics {

namespace {
Vec3 vmin(const Vec3& a, const Vec3& b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
Vec3 vmax(const Vec3& a, const Vec3& b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
} // namespace

std::shared_ptr<const TriangleMesh> TriangleMesh::create(std::vector<Vec3> vertices, const std::vector<uint32_t>& indices) {
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->vertices_ = std::move(vertices);
    const size_t n = mesh->vertices_.size();
    bool first = true;
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const uint32_t ia = indices[i], ib = indices[i + 1], ic = indices[i + 2];
        if (ia >= n || ib >= n || ic >= n) continue;
        const Vec3 &a = mesh->vertices_[ia], &b = mesh->vertices_[ib], &c = mesh->vertices_[ic];
        const Vec3 cr = cross(b - a, c - a);
        const float len = length(cr);
        if (len < 1e-10f) continue;   // zdegenerowany (punkty na jednej prostej)
        mesh->tris_.push_back({{ia, ib, ic}, cr * (1.0f / len)});
        const Vec3 lo = vmin(a, vmin(b, c)), hi = vmax(a, vmax(b, c));
        // Mały zapas: trójkąt leżący płasko w osi ma AABB o zerowej grubości.
        const Vec3 eps{1e-4f, 1e-4f, 1e-4f};
        mesh->tree_.insert(lo - eps, hi + eps, static_cast<int>(mesh->tris_.size()) - 1);
        mesh->lo_ = first ? lo : vmin(mesh->lo_, lo);
        mesh->hi_ = first ? hi : vmax(mesh->hi_, hi);
        first = false;
    }
    mesh->tree_.prepareQueries();   // siatka się nie zmienia - szeroka kopia drzewa raz, na zawsze
    return mesh;
}

int TriangleMesh::raycast(const Vec3& origin, const Vec3& dir, float maxT, float& tHit) const {
    int best = -1;
    tHit = maxT;
    tree_.raycast(origin, dir, maxT, [&](int t, float limit) {
        Vec3 a, b, c;
        triangle(t, a, b, c);
        float d = 0.0f;
        if (rayTriangle(origin, dir, a, b, c, d) && d < limit) {
            best = t;
            tHit = d;
            return d;   // dalsze gałęzie drzewa tylko bliżej niż to trafienie
        }
        return limit;
    });
    return best;
}

// Möller-Trumbore: punkt promienia o + t*d zapisany we współrzędnych barycentrycznych trójkąta (u, v)
// - jeden układ równań 3x3 rozwiązany wzorami Cramera (iloczyny mieszane).
bool rayTriangle(const Vec3& o, const Vec3& d, const Vec3& a, const Vec3& b, const Vec3& c, float& t) {
    const Vec3 e1 = b - a, e2 = c - a;
    const Vec3 p = cross(d, e2);
    const float det = dot(e1, p);
    if (std::abs(det) < 1e-12f) return false;   // promień równoległy do trójkąta
    const float inv = 1.0f / det;
    const Vec3 s = o - a;
    const float u = dot(s, p) * inv;
    if (u < 0.0f || u > 1.0f) return false;
    const Vec3 q = cross(s, e1);
    const float v = dot(d, q) * inv;
    if (v < 0.0f || u + v > 1.0f) return false;
    t = dot(e2, q) * inv;
    return t >= 0.0f;
}

// Najbliższy punkt trójkąta: sprawdzamy, w którym "obszarze Woronoja" leży p - przy wierzchołku, przy
// krawędzi czy nad wnętrzem - i rzutujemy na ten element.
Vec3 closestPointOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c, bool* interior) {
    if (interior) *interior = false;
    const Vec3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) return a;
    const Vec3 bp = p - b;
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) return a + ab * (d1 / (d1 - d3));
    const Vec3 cp = p - c;
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) return a + ac * (d2 / (d2 - d6));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    if (interior) *interior = true;
    const float denom = 1.0f / (va + vb + vc);
    return a + ab * (vb * denom) + ac * (vc * denom);
}

} // namespace engine3d::physics
