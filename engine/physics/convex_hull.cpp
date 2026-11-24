// Otoczka wypukła: budowa przyrostowa, łączenie trójkątów w ściany, masa i bezwładność.
#include "physics/convex_hull.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace engine3d::physics {

namespace {
struct Tri {
    int v[3];
    bool alive = true;
};

Vec3 triNormal(const std::vector<Vec3>& p, const Tri& t) {
    return cross(p[t.v[1]] - p[t.v[0]], p[t.v[2]] - p[t.v[0]]);
}

// Wierzchołki jednej płaszczyzny ułożone w wielokąt wypukły: rzut na płaszczyznę (baza u, w) i otoczka
// 2D metodą "monotone chain" (sortowanie po x, dolny i górny łańcuch). Kolejność przeciwna do wskazówek
// zegara patrząc od strony normalnej.
std::vector<int> planarLoop(const std::vector<Vec3>& p, std::vector<int> ids, const Vec3& n) {
    const Vec3 u = normalize(std::abs(n.x) > 0.57f ? Vec3{n.y, -n.x, 0.0f} : Vec3{0.0f, n.z, -n.y});
    const Vec3 w = cross(n, u);
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    auto uv = [&](int i) { return std::array<float, 2>{dot(p[i], u), dot(p[i], w)}; };
    std::sort(ids.begin(), ids.end(), [&](int a, int b) {
        const auto pa = uv(a), pb = uv(b);
        return pa[0] < pb[0] || (pa[0] == pb[0] && pa[1] < pb[1]);
    });
    auto turn = [&](int o, int a, int b) {
        const auto po = uv(o), pa = uv(a), pb = uv(b);
        return (pa[0] - po[0]) * (pb[1] - po[1]) - (pa[1] - po[1]) * (pb[0] - po[0]);
    };
    std::vector<int> hull(ids.size() * 2);
    size_t k = 0;
    for (int id : ids) {   // dolny łańcuch
        while (k >= 2 && turn(hull[k - 2], hull[k - 1], id) <= 0.0f) --k;
        hull[k++] = id;
    }
    for (size_t i = ids.size() - 1, lower = k + 1; i-- > 0;) {   // górny łańcuch
        while (k >= lower && turn(hull[k - 2], hull[k - 1], ids[i]) <= 0.0f) --k;
        hull[k++] = ids[i];
    }
    hull.resize(k > 1 ? k - 1 : k);
    return hull;
}
} // namespace

std::shared_ptr<const ConvexHull> ConvexHull::create(const std::vector<Vec3>& pts) {
    if (pts.size() < 4) return nullptr;
    // Skala chmury - tolerancje względne (otoczka kamyka i góry liczy się tak samo).
    Vec3 lo = pts[0], hi = pts[0];
    for (const Vec3& p : pts) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    const float scale = std::max(length(hi - lo), 1e-6f);
    const float eps = 1e-5f * scale;

    // 1. Czworościan startowy: skrajny punkt w X, najdalszy od niego, najdalszy od ich prostej, najdalszy od płaszczyzny.
    int i0 = 0;
    for (int i = 1; i < static_cast<int>(pts.size()); ++i) {
        if (pts[i].x < pts[i0].x) i0 = i;
    }
    auto farthest = [&](auto dist) {
        int best = -1;
        float bd = eps;
        for (int i = 0; i < static_cast<int>(pts.size()); ++i) {
            const float d = dist(pts[i]);
            if (d > bd) {
                bd = d;
                best = i;
            }
        }
        return best;
    };
    const int i1 = farthest([&](const Vec3& p) { return length(p - pts[i0]); });
    if (i1 < 0) return nullptr;
    const Vec3 dir01 = normalize(pts[i1] - pts[i0]);
    const int i2 = farthest([&](const Vec3& p) {
        const Vec3 r = p - pts[i0];
        return length(r - dir01 * dot(r, dir01));
    });
    if (i2 < 0) return nullptr;
    const Vec3 n012 = normalize(cross(pts[i1] - pts[i0], pts[i2] - pts[i0]));
    const int i3 = farthest([&](const Vec3& p) { return std::abs(dot(p - pts[i0], n012)); });
    if (i3 < 0) return nullptr;   // wszystkie punkty w jednej płaszczyźnie

    std::vector<Tri> tris;
    const Vec3 inside = (pts[i0] + pts[i1] + pts[i2] + pts[i3]) * 0.25f;
    auto addTri = [&](int a, int b, int c) {
        Tri t{{a, b, c}};
        if (dot(triNormal(pts, t), pts[a] - inside) < 0.0f) std::swap(t.v[1], t.v[2]);   // normalna na zewnątrz
        tris.push_back(t);
    };
    addTri(i0, i1, i2);
    addTri(i0, i1, i3);
    addTri(i0, i2, i3);
    addTri(i1, i2, i3);

    // 2. Kolejne punkty: ściany widoczne z punktu usuwamy, horyzont łączymy z punktem.
    std::vector<std::array<int, 2>> edges, horizon;
    for (int pi = 0; pi < static_cast<int>(pts.size()); ++pi) {
        if (pi == i0 || pi == i1 || pi == i2 || pi == i3) continue;
        edges.clear();
        bool anyVisible = false;
        for (Tri& t : tris) {
            if (!t.alive) continue;
            const Vec3 n = normalize(triNormal(pts, t));
            if (dot(n, pts[pi] - pts[t.v[0]]) <= eps) continue;
            t.alive = false;
            anyVisible = true;
            for (int k = 0; k < 3; ++k) edges.push_back({t.v[k], t.v[(k + 1) % 3]});
        }
        if (!anyVisible) continue;   // punkt wewnątrz
        horizon.clear();
        for (const auto& e : edges) {
            // Krawędź horyzontu: jej odwrotności nie ma wśród krawędzi widocznych ścian (sąsiad niewidoczny).
            const bool shared = std::any_of(edges.begin(), edges.end(), [&](const auto& o) { return o[0] == e[1] && o[1] == e[0]; });
            if (!shared) horizon.push_back(e);
        }
        for (const auto& e : horizon) tris.push_back(Tri{{e[0], e[1], pi}});   // kolejność krawędzi zachowuje kierunek normalnej
    }

    // 3. Trójkąty jednej płaszczyzny -> wielokąt.
    auto hull = std::make_shared<ConvexHull>();
    std::vector<int> remap(pts.size(), -1);
    struct Group {
        Vec3 n;
        float d;
        std::vector<int> ids;
    };
    std::vector<Group> groups;
    for (const Tri& t : tris) {
        if (!t.alive) continue;
        const Vec3 n = normalize(triNormal(pts, t));
        const float d = dot(n, pts[t.v[0]]);
        Group* g = nullptr;
        // Ta sama płaszczyzna: zgodna normalna i KAŻDY wierzchołek trójkąta w odległości < eps od płaszczyzny
        // grupy (prawie równoległe sąsiednie trójkąty kuli nie mogą się złączyć - ściana by "odstawała").
        for (Group& o : groups) {
            if (dot(o.n, n) < 0.9999f) continue;
            bool coplanar = true;
            for (int k = 0; k < 3; ++k) coplanar &= std::abs(dot(o.n, pts[t.v[k]]) - o.d) < eps;
            if (coplanar) {
                g = &o;
                break;
            }
        }
        if (!g) {
            groups.push_back({n, d, {}});
            g = &groups.back();
        }
        g->ids.insert(g->ids.end(), t.v, t.v + 3);
    }
    for (const Group& g : groups) {
        Face f;
        f.normal = g.n;
        for (int id : planarLoop(pts, g.ids, g.n)) {
            if (remap[id] < 0) {
                remap[id] = static_cast<int>(hull->vertices_.size());
                hull->vertices_.push_back(pts[id]);
            }
            f.loop.push_back(remap[id]);
        }
        if (f.loop.size() >= 3) hull->faces_.push_back(std::move(f));
    }

    // 4. Masa: czworościany (punkt odniesienia - średnia wierzchołków, trójkąty z wachlarza każdej ściany).
    Vec3 ref{};
    for (const Vec3& v : hull->vertices_) ref += v;
    ref = ref * (1.0f / static_cast<float>(hull->vertices_.size()));
    float volume = 0.0f;
    Vec3 com{};
    float C[3][3] = {};   // kowariancja (całka x_i x_j dV) względem ref
    for (const Face& f : hull->faces_) {
        for (size_t k = 1; k + 1 < f.loop.size(); ++k) {
            const Vec3 a = hull->vertices_[f.loop[0]] - ref, b = hull->vertices_[f.loop[k]] - ref, c = hull->vertices_[f.loop[k + 1]] - ref;
            const float det = dot(a, cross(b, c));   // 6 x objętość czworościanu (0, a, b, c)
            volume += det / 6.0f;
            com += (a + b + c) * (det / 24.0f);   // środek czworościanu (0+a+b+c)/4 razy objętość
            const float A[3] = {a.x, a.y, a.z}, B[3] = {b.x, b.y, b.z}, Cc[3] = {c.x, c.y, c.z};
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    C[i][j] += det / 120.0f *
                               (2.0f * (A[i] * A[j] + B[i] * B[j] + Cc[i] * Cc[j]) + A[i] * B[j] + A[j] * B[i] + A[i] * Cc[j] +
                                A[j] * Cc[i] + B[i] * Cc[j] + B[j] * Cc[i]);
                }
            }
        }
    }
    if (volume <= 1e-12f) return nullptr;
    com = com * (1.0f / volume);
    // Kowariancja względem środka masy (twierdzenie Steinera), tensor I = tr(C) * 1 - C, na jednostkę masy.
    const float c[3] = {com.x, com.y, com.z};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) C[i][j] -= volume * c[i] * c[j];
    }
    const float trace = C[0][0] + C[1][1] + C[2][2];
    hull->inertiaPerMass_ = Vec3{trace - C[0][0], trace - C[1][1], trace - C[2][2]} * (1.0f / volume);
    hull->volume_ = volume;
    hull->centerOffset_ = ref + com;

    // 5. Środek masy w zero: wierzchołki, płaszczyzny ścian, granice, promień wewnętrzny.
    for (Vec3& v : hull->vertices_) v -= hull->centerOffset_;
    hull->lo_ = hull->hi_ = hull->vertices_[0];
    for (const Vec3& v : hull->vertices_) {
        hull->lo_ = {std::min(hull->lo_.x, v.x), std::min(hull->lo_.y, v.y), std::min(hull->lo_.z, v.z)};
        hull->hi_ = {std::max(hull->hi_.x, v.x), std::max(hull->hi_.y, v.y), std::max(hull->hi_.z, v.z)};
    }
    // Krawędzie z obwodów ścian (każda należy do dwóch ścian - bierzemy raz) i ich różne kierunki.
    for (const Face& f : hull->faces_) {
        for (size_t k = 0; k < f.loop.size(); ++k) {
            int a = f.loop[k], b = f.loop[(k + 1) % f.loop.size()];
            if (a > b) std::swap(a, b);
            const std::array<int, 2> e{a, b};
            if (std::find(hull->edges_.begin(), hull->edges_.end(), e) != hull->edges_.end()) continue;
            hull->edges_.push_back(e);
            const Vec3 dir = normalize(hull->vertices_[b] - hull->vertices_[a]);
            int found = -1;
            for (int i = 0; i < static_cast<int>(hull->edgeDirs_.size()); ++i) {
                if (std::abs(dot(hull->edgeDirs_[i], dir)) > 0.9999f) found = i;
            }
            if (found < 0) {
                found = static_cast<int>(hull->edgeDirs_.size());
                hull->edgeDirs_.push_back(dir);
            }
            hull->edgeDirOf_.push_back(found);
        }
    }
    hull->innerRadius_ = 1e30f;
    for (Face& f : hull->faces_) {
        f.offset = -1e30f;   // płaszczyzna przez najdalszy wierzchołek ściany - żaden nie wystaje
        for (int id : f.loop) f.offset = std::max(f.offset, dot(f.normal, hull->vertices_[id]));
        hull->innerRadius_ = std::min(hull->innerRadius_, f.offset);
    }
    return hull;
}

int ConvexHull::supportVertex(const Vec3& dir) const {
    int best = 0;
    float bd = dot(vertices_[0], dir);
    for (int i = 1; i < static_cast<int>(vertices_.size()); ++i) {
        const float d = dot(vertices_[i], dir);
        if (d > bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

int ConvexHull::bestFace(const Vec3& dir) const {
    int best = 0;
    float bd = -2.0f;
    for (int i = 0; i < static_cast<int>(faces_.size()); ++i) {
        const float d = dot(faces_[i].normal, dir);
        if (d > bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

bool ConvexHull::contains(const Vec3& p) const {
    for (const Face& f : faces_) {
        if (dot(f.normal, p) > f.offset) return false;
    }
    return true;
}

} // namespace engine3d::physics
