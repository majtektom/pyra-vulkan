#include "core/mesh_builder.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace engine3d {

namespace {

// Wierzchołek siatki z pozycji, normalnej, koloru i współrzędnych tekstury (pola Vertex to tablice float, nie Vec3).
Vertex makeVertex(const Vec3& p, const Vec3& n, const Vec3& c, float u, float v) {
    Vertex vert{};
    vert.position = {p.x, p.y, p.z};
    vert.normal = {n.x, n.y, n.z};
    vert.color = {c.x, c.y, c.z};
    vert.texCoord = {u, v};
    return vert;
}

} // namespace

void MeshBuilder::addTriangleFacing(const Vec3& a, const Vec3& b, const Vec3& c,
                                    const Vec3& normal, const Vec3& color) {
    Vec3 pa = a, pb = b, pc = c;
    const Vec3 n = normalize(normal);
    // Konwencja silnika: cross(b - a, c - a) wskazuje na zewnątrz (strona widoczna).
    const Vec3 geo = cross(pb - pa, pc - pa);
    if (dot(geo, n) < 0.0f) {
        std::swap(pb, pc);
    }
    const auto base = static_cast<uint32_t>(mesh_.vertices.size());
    if (uvScale_ > 0.0f) {
        // Mapowanie płaskie z położenia: rzut na płaszczyznę prostopadłą do dominującej osi normalnej
        // (jak "box mapping") - tekstura ma stałą wielkość w metrach na każdej ścianie, bez szwów między bryłami.
        const float ax = std::abs(n.x), ay = std::abs(n.y), az = std::abs(n.z);
        auto uv = [&](const Vec3& p) -> std::array<float, 2> {
            if (ay >= ax && ay >= az) return {p.x / uvScale_, p.z / uvScale_};
            if (ax >= az) return {p.z / uvScale_, -p.y / uvScale_};
            return {p.x / uvScale_, -p.y / uvScale_};
        };
        const auto ua = uv(pa), ub = uv(pb), uc = uv(pc);
        mesh_.vertices.push_back(makeVertex(pa, n, color, ua[0], ua[1]));
        mesh_.vertices.push_back(makeVertex(pb, n, color, ub[0], ub[1]));
        mesh_.vertices.push_back(makeVertex(pc, n, color, uc[0], uc[1]));
    } else {
        mesh_.vertices.push_back(makeVertex(pa, n, color, 0.0f, 0.0f));
        mesh_.vertices.push_back(makeVertex(pb, n, color, 1.0f, 0.0f));
        mesh_.vertices.push_back(makeVertex(pc, n, color, 0.0f, 1.0f));
    }
    mesh_.indices.push_back(base);
    mesh_.indices.push_back(base + 1);
    mesh_.indices.push_back(base + 2);
}

void MeshBuilder::addTriangle(const Vec3& a, const Vec3& b, const Vec3& c,
                              const Vec3& insidePoint, const Vec3& color) {
    Vec3 n = normalize(cross(b - a, c - a));
    const Vec3 centroid = (a + b + c) * (1.0f / 3.0f);
    if (dot(n, centroid - insidePoint) < 0.0f) {
        n = n * -1.0f;
    }
    addTriangleFacing(a, b, c, n, color);
}

MeshBuilder& MeshBuilder::box(const Vec3& center, const Vec3& size, const Vec3& color) {
    const float hx = size.x * 0.5f, hy = size.y * 0.5f, hz = size.z * 0.5f;
    const Vec3 p[8] = {
        {center.x - hx, center.y - hy, center.z - hz}, {center.x + hx, center.y - hy, center.z - hz},
        {center.x + hx, center.y + hy, center.z - hz}, {center.x - hx, center.y + hy, center.z - hz},
        {center.x - hx, center.y - hy, center.z + hz}, {center.x + hx, center.y - hy, center.z + hz},
        {center.x + hx, center.y + hy, center.z + hz}, {center.x - hx, center.y + hy, center.z + hz},
    };
    const int faces[6][4] = {
        {0, 1, 2, 3}, {5, 4, 7, 6}, {4, 0, 3, 7}, {1, 5, 6, 2}, {3, 2, 6, 7}, {4, 5, 1, 0},
    };
    for (const auto& f : faces) {
        addTriangle(p[f[0]], p[f[1]], p[f[2]], center, color);
        addTriangle(p[f[0]], p[f[2]], p[f[3]], center, color);
    }
    return *this;
}

MeshBuilder& MeshBuilder::cylinder(const Vec3& baseCenter, float radius, float height, int segments,
                                   const Vec3& color, float topRadius) {
    if (segments < 3) segments = 3;
    if (topRadius < 0.0f) topRadius = radius;
    const Vec3 top{baseCenter.x, baseCenter.y + height, baseCenter.z};
    const Vec3 inside{baseCenter.x, baseCenter.y + height * 0.5f, baseCenter.z};
    for (int i = 0; i < segments; ++i) {
        const float a0 = 2.0f * PI * static_cast<float>(i) / static_cast<float>(segments);
        const float a1 = 2.0f * PI * static_cast<float>(i + 1) / static_cast<float>(segments);
        const Vec3 b0{baseCenter.x + std::cos(a0) * radius, baseCenter.y, baseCenter.z + std::sin(a0) * radius};
        const Vec3 b1{baseCenter.x + std::cos(a1) * radius, baseCenter.y, baseCenter.z + std::sin(a1) * radius};
        const Vec3 t0{top.x + std::cos(a0) * topRadius, top.y, top.z + std::sin(a0) * topRadius};
        const Vec3 t1{top.x + std::cos(a1) * topRadius, top.y, top.z + std::sin(a1) * topRadius};

        addTriangle(b0, b1, t1, inside, color);
        if (topRadius > 0.0001f) {
            addTriangle(b0, t1, t0, inside, color);
            addTriangleFacing(top, t0, t1, {0.0f, 1.0f, 0.0f}, color);
        }
        addTriangleFacing(baseCenter, b1, b0, {0.0f, -1.0f, 0.0f}, color);
    }
    return *this;
}

MeshBuilder& MeshBuilder::cone(const Vec3& baseCenter, float radius, float height, int segments, const Vec3& color) {
    return cylinder(baseCenter, radius, height, segments, color, 0.0f);
}

MeshBuilder& MeshBuilder::sphere(const Vec3& center, float radius, int rings, int segments, const Vec3& color) {
    if (rings < 2) rings = 2;
    if (segments < 3) segments = 3;
    auto point = [&](int r, int s) {
        const float phi = PI * static_cast<float>(r) / static_cast<float>(rings);
        const float theta = 2.0f * PI * static_cast<float>(s) / static_cast<float>(segments);
        return Vec3{
            center.x + radius * std::sin(phi) * std::cos(theta),
            center.y + radius * std::cos(phi),
            center.z + radius * std::sin(phi) * std::sin(theta),
        };
    };
    for (int r = 0; r < rings; ++r) {
        for (int s = 0; s < segments; ++s) {
            const Vec3 p00 = point(r, s), p01 = point(r, s + 1);
            const Vec3 p10 = point(r + 1, s), p11 = point(r + 1, s + 1);
            if (r == 0) {
                addTriangle(p00, p11, p10, center, color);          // biegun północny
            } else if (r == rings - 1) {
                addTriangle(p00, p01, p10, center, color);          // biegun południowy
            } else {
                addTriangle(p00, p01, p11, center, color);
                addTriangle(p00, p11, p10, center, color);
            }
        }
    }
    return *this;
}

MeshBuilder& MeshBuilder::uvSphere(const Vec3& center, float radius, int rings, int segments, const Vec3& color) {
    rings = std::max(rings, 2);
    segments = std::max(segments, 3);
    const auto base = static_cast<uint32_t>(mesh_.vertices.size());
    // Siatka (rings + 1) x (segments + 1) wierzchołków: phi - kąt od bieguna północnego, theta - wokół osi Y.
    // Z = -sin(theta): u rośnie w prawo, gdy patrzymy na kulę z zewnątrz (napisy na teksturze nie są w lustrze).
    for (int r = 0; r <= rings; ++r) {
        const float v = static_cast<float>(r) / static_cast<float>(rings);
        const float phi = PI * v;
        for (int s = 0; s <= segments; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(segments);
            const float theta = 2.0f * PI * u;
            const Vec3 n{std::sin(phi) * std::cos(theta), std::cos(phi), -std::sin(phi) * std::sin(theta)};
            mesh_.vertices.push_back(makeVertex(center + n * radius, n, color, u, v));
        }
    }
    // Dwa trójkąty na każdy "prostokąt" siatki; kolejność wierzchołków daje cross(b - a, c - a) na zewnątrz.
    const auto row = static_cast<uint32_t>(segments + 1);
    for (uint32_t r = 0; r < static_cast<uint32_t>(rings); ++r) {
        for (uint32_t s = 0; s < static_cast<uint32_t>(segments); ++s) {
            const uint32_t i00 = base + r * row + s, i01 = i00 + 1, i10 = i00 + row, i11 = i10 + 1;
            mesh_.indices.insert(mesh_.indices.end(), {i00, i11, i01, i00, i10, i11});
        }
    }
    return *this;
}

MeshBuilder& MeshBuilder::gableRoof(const Vec3& baseCenter, float width, float depth, float height, const Vec3& color) {
    const float hx = width * 0.5f, hz = depth * 0.5f;
    const float y0 = baseCenter.y, y1 = baseCenter.y + height;
    const Vec3 a{baseCenter.x - hx, y0, baseCenter.z - hz};
    const Vec3 b{baseCenter.x + hx, y0, baseCenter.z - hz};
    const Vec3 c{baseCenter.x + hx, y0, baseCenter.z + hz};
    const Vec3 d{baseCenter.x - hx, y0, baseCenter.z + hz};
    const Vec3 r0{baseCenter.x - hx, y1, baseCenter.z};
    const Vec3 r1{baseCenter.x + hx, y1, baseCenter.z};
    const Vec3 inside{baseCenter.x, y0 + height * 0.3f, baseCenter.z};
    // Połacie dachu
    addTriangle(a, b, r1, inside, color);
    addTriangle(a, r1, r0, inside, color);
    addTriangle(d, c, r1, inside, color);
    addTriangle(d, r1, r0, inside, color);
    // Szczyty (trójkątne ściany) - lekko ciemniejsze
    const Vec3 gable = color * 0.85f;
    addTriangle(a, d, r0, inside, gable);
    addTriangle(b, c, r1, inside, gable);
    return *this;
}

MeshBuilder& MeshBuilder::pyramid(const Vec3& baseCenter, float width, float depth, float height, const Vec3& color) {
    const float hx = width * 0.5f, hz = depth * 0.5f;
    const Vec3 a{baseCenter.x - hx, baseCenter.y, baseCenter.z - hz};
    const Vec3 b{baseCenter.x + hx, baseCenter.y, baseCenter.z - hz};
    const Vec3 c{baseCenter.x + hx, baseCenter.y, baseCenter.z + hz};
    const Vec3 d{baseCenter.x - hx, baseCenter.y, baseCenter.z + hz};
    const Vec3 apex{baseCenter.x, baseCenter.y + height, baseCenter.z};
    const Vec3 inside{baseCenter.x, baseCenter.y + height * 0.25f, baseCenter.z};
    addTriangle(a, b, apex, inside, color);
    addTriangle(b, c, apex, inside, color);
    addTriangle(c, d, apex, inside, color);
    addTriangle(d, a, apex, inside, color);
    addTriangle(a, b, c, inside, color);
    addTriangle(a, c, d, inside, color);
    return *this;
}

MeshBuilder& MeshBuilder::ring(const Vec3& center, float innerRadius, float outerRadius, int segments, const Vec3& color) {
    if (segments < 3) segments = 3;
    const Vec3 up{0.0f, 1.0f, 0.0f};
    for (int i = 0; i < segments; ++i) {
        const float a0 = 2.0f * PI * static_cast<float>(i) / static_cast<float>(segments);
        const float a1 = 2.0f * PI * static_cast<float>(i + 1) / static_cast<float>(segments);
        const Vec3 i0{center.x + std::cos(a0) * innerRadius, center.y, center.z + std::sin(a0) * innerRadius};
        const Vec3 i1{center.x + std::cos(a1) * innerRadius, center.y, center.z + std::sin(a1) * innerRadius};
        const Vec3 o0{center.x + std::cos(a0) * outerRadius, center.y, center.z + std::sin(a0) * outerRadius};
        const Vec3 o1{center.x + std::cos(a1) * outerRadius, center.y, center.z + std::sin(a1) * outerRadius};
        addTriangleFacing(i0, o0, o1, up, color);
        addTriangleFacing(i0, o1, i1, up, color);
    }
    return *this;
}

MeshBuilder& MeshBuilder::disk(const Vec3& center, float radius, int segments, const Vec3& color) {
    if (segments < 3) segments = 3;
    const Vec3 up{0.0f, 1.0f, 0.0f};
    for (int i = 0; i < segments; ++i) {
        const float a0 = 2.0f * PI * static_cast<float>(i) / static_cast<float>(segments);
        const float a1 = 2.0f * PI * static_cast<float>(i + 1) / static_cast<float>(segments);
        const Vec3 o0{center.x + std::cos(a0) * radius, center.y, center.z + std::sin(a0) * radius};
        const Vec3 o1{center.x + std::cos(a1) * radius, center.y, center.z + std::sin(a1) * radius};
        addTriangleFacing(center, o0, o1, up, color);
    }
    return *this;
}

MeshBuilder& MeshBuilder::polygon(std::initializer_list<Vec3> points, const Vec3& insidePoint, const Vec3& color) {
    if (points.size() < 3) return *this;
    const Vec3* p = points.begin();
    for (size_t i = 1; i + 1 < points.size(); ++i) {
        addTriangle(p[0], p[i], p[i + 1], insidePoint, color);
    }
    return *this;
}

MeshBuilder& MeshBuilder::lathe(const std::vector<std::array<float, 2>>& profile, int segments, const Vec3& color, const Vec3& base,
                                float sharpDegrees) {
    const int n = static_cast<int>(profile.size());
    if (n < 2) return *this;
    segments = segments < 3 ? 3 : segments;
    // Normalne odcinków profilu (w płaszczyźnie promień-y): prostopadłe do odcinka, na zewnątrz.
    std::vector<std::array<float, 2>> seg(static_cast<size_t>(n - 1));
    for (int i = 0; i + 1 < n; ++i) {
        const float dr = profile[i + 1][0] - profile[i][0], dy = profile[i + 1][1] - profile[i][1];
        const float len = std::sqrt(dr * dr + dy * dy);
        seg[i] = len > 1e-6f ? std::array<float, 2>{dy / len, -dr / len} : std::array<float, 2>{1.0f, 0.0f};
    }
    const float cosSharp = std::cos(radians(sharpDegrees));
    auto vertexNormal = [&](int point, int segment) {
        const int other = point == segment ? segment - 1 : segment + 1;   // sąsiedni odcinek przy tym punkcie
        if (other < 0 || other >= n - 1) return seg[segment];
        const float d = seg[segment][0] * seg[other][0] + seg[segment][1] * seg[other][1];
        if (d < cosSharp) return seg[segment];
        std::array<float, 2> m{seg[segment][0] + seg[other][0], seg[segment][1] + seg[other][1]};
        const float len = std::sqrt(m[0] * m[0] + m[1] * m[1]);
        return std::array<float, 2>{m[0] / len, m[1] / len};
    };
    for (int i = 0; i + 1 < n; ++i) {
        const auto start = static_cast<uint32_t>(mesh_.vertices.size());
        for (int k = 0; k < 2; ++k) {
            const auto nrm = vertexNormal(i + k, i);
            for (int s = 0; s <= segments; ++s) {
                const float a = 2.0f * PI * static_cast<float>(s) / static_cast<float>(segments);
                const float c = std::cos(a), sn = std::sin(a);
                const Vec3 p{base.x + profile[i + k][0] * c, base.y + profile[i + k][1], base.z + profile[i + k][0] * sn};
                mesh_.vertices.push_back(makeVertex(p, {nrm[0] * c, nrm[1], nrm[0] * sn}, color,
                                                    static_cast<float>(s) / static_cast<float>(segments),
                                                    static_cast<float>(i + k) / static_cast<float>(n - 1)));
            }
        }
        const auto row = static_cast<uint32_t>(segments + 1);
        for (uint32_t s = 0; s < static_cast<uint32_t>(segments); ++s) {
            const uint32_t a = start + s, b = a + 1, c = a + row, d = c + 1;
            mesh_.indices.insert(mesh_.indices.end(), {a, c, b, b, c, d});
        }
    }
    return *this;
}

MeshBuilder& MeshBuilder::append(const MeshData& mesh) {
    const auto base = static_cast<uint32_t>(mesh_.vertices.size());
    for (const auto& v : mesh.vertices) {
        Vertex out = v;
        const Vec3 n = normalize(Vec3{v.normal[0], v.normal[1], v.normal[2]});
        out.normal = {n.x, n.y, n.z};
        mesh_.vertices.push_back(out);
    }
    for (uint32_t idx : mesh.indices) {
        mesh_.indices.push_back(base + idx);
    }
    return *this;
}

MeshData MeshBuilder::makeBox(const Vec3& size, const Vec3& color) {
    MeshBuilder b;
    b.box({0.0f, 0.0f, 0.0f}, size, color);
    return b.build();
}

// Gotowa siatka płaskiego pierścienia w płaszczyźnie XZ (np. znacznik zaznaczenia pod jednostką).
MeshData MeshBuilder::makeRing(float innerRadius, float outerRadius, int segments, const Vec3& color) {
    MeshBuilder b;
    b.ring({0.0f, 0.0f, 0.0f}, innerRadius, outerRadius, segments, color);
    return b.build();
}

MeshData MeshBuilder::makeQuad(bool flipV) {
    const float bottomV = flipV ? 0.0f : 1.0f;
    const float topV = flipV ? 1.0f : 0.0f;
    MeshData quad;
    quad.vertices = {
        {{{-0.5f, -0.5f, 0.0f}}, {{0, 0, 1}}, {{1, 1, 1}}, {{0, bottomV}}},
        {{{ 0.5f, -0.5f, 0.0f}}, {{0, 0, 1}}, {{1, 1, 1}}, {{1, bottomV}}},
        {{{ 0.5f,  0.5f, 0.0f}}, {{0, 0, 1}}, {{1, 1, 1}}, {{1, topV}}},
        {{{-0.5f,  0.5f, 0.0f}}, {{0, 0, 1}}, {{1, 1, 1}}, {{0, topV}}},
    };
    quad.indices = {0, 1, 2, 2, 3, 0};
    return quad;
}

} // namespace engine3d
