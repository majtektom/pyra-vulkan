// Upraszczanie siatek zwijaniem krawędzi i kolejność trójkątów dla pamięci wierzchołków (opis w mesh_simplify.h).
#include "core/mesh_simplify.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <numeric>
#include <string_view>
#include <unordered_map>

#include "core/math.h"

namespace engine3d {

namespace {

constexpr uint32_t kNone = UINT32_MAX;

// Kwadryka błędu: suma w * (n.p + d)^2 po płaszczyznach, zapisana jako 10 liczb symetrycznej macierzy 4 x 4.
// Policzona w punkcie p daje sumę kwadratów odległości p od tych płaszczyzn (ważoną polem trójkątów).
struct Quadric {
    double a00 = 0, a01 = 0, a02 = 0, a11 = 0, a12 = 0, a22 = 0;   // n * n^T
    double b0 = 0, b1 = 0, b2 = 0;                                 // n * d
    double c = 0;                                                  // d * d
    double weight = 0;                                             // suma wag - do średniej

    // Dodaje płaszczyznę przez punkt p o normalnej jednostkowej n.
    void addPlane(const DVec3& n, const DVec3& p, double w) {
        const double d = -dot(n, p);
        a00 += w * n.x * n.x; a01 += w * n.x * n.y; a02 += w * n.x * n.z;
        a11 += w * n.y * n.y; a12 += w * n.y * n.z; a22 += w * n.z * n.z;
        b0 += w * n.x * d; b1 += w * n.y * d; b2 += w * n.z * d;
        c += w * d * d;
        weight += w;
    }
    // Kwadryka zwiniętego wierzchołka przechodzi na ten, który go zastąpił.
    void add(const Quadric& q) {
        a00 += q.a00; a01 += q.a01; a02 += q.a02; a11 += q.a11; a12 += q.a12; a22 += q.a22;
        b0 += q.b0; b1 += q.b1; b2 += q.b2; c += q.c; weight += q.weight;
    }
    // p^T A p + 2 b.p + c - ważona suma kwadratów.
    [[nodiscard]] double valueAt(const DVec3& p) const {
        return a00 * p.x * p.x + a11 * p.y * p.y + a22 * p.z * p.z +
               2.0 * (a01 * p.x * p.y + a02 * p.x * p.z + a12 * p.y * p.z) +
               2.0 * (b0 * p.x + b1 * p.y + b2 * p.z) + c;
    }
    // Średni kwadrat odległości punktu od płaszczyzn.
    [[nodiscard]] double errorAt(const DVec3& p) const { return weight > 0.0 ? std::max(valueAt(p), 0.0) / weight : 0.0; }
};

// Kwadryka N atrybutów (Hoppe 1999). W trójkącie atrybut to funkcja liniowa położenia: s(p) = g.p + d. Suma
// w * (g.p + d - s)^2 mówi, jak bardzo wartość s w punkcie p nie pasuje do trójkątów, które ten wierzchołek zastępuje.
template <int N>
struct AttributeQuadric {
    using Values = std::array<double, N>;
    Quadric plane;                            // część bez s: suma w * (g.p + d)^2 po wszystkich atrybutach
    std::array<DVec3, N> gradient{};          // suma w * g
    Values offset{};                          // suma w * d

    // Dodaje trójkąt o wierzchołkach p i wartościach s w nich.
    void addTriangle(const DVec3 (&p)[3], const Values (&s)[3], const DVec3& n, double w) {
        const DVec3 e1 = p[1] - p[0], e2 = p[2] - p[0];
        const double inv = 1.0 / dot(n, n);
        const DVec3 alongE1 = cross(e2, n) * inv, alongE2 = cross(n, e1) * inv;
        for (int k = 0; k < N; ++k) {
            const DVec3 g = alongE1 * (s[1][k] - s[0][k]) + alongE2 * (s[2][k] - s[0][k]);
            const double d = s[0][k] - dot(g, p[0]);
            plane.a00 += w * g.x * g.x; plane.a01 += w * g.x * g.y; plane.a02 += w * g.x * g.z;
            plane.a11 += w * g.y * g.y; plane.a12 += w * g.y * g.z; plane.a22 += w * g.z * g.z;
            plane.b0 += w * g.x * d; plane.b1 += w * g.y * d; plane.b2 += w * g.z * d;
            plane.c += w * d * d;
            gradient[k] = gradient[k] + g * w;
            offset[k] += w * d;
        }
        plane.weight += w;
    }
    // Jak Quadric::add.
    void add(const AttributeQuadric& q) {
        plane.add(q.plane);
        for (int k = 0; k < N; ++k) {
            gradient[k] = gradient[k] + q.gradient[k];
            offset[k] += q.offset[k];
        }
    }
    // Średni kwadrat różnicy między wartościami s w punkcie p a tym, co było tam przed zwinięciem.
    [[nodiscard]] double errorAt(const DVec3& p, const Values& s) const {
        if (plane.weight <= 0.0) return 0.0;
        double e = plane.valueAt(p);
        for (int k = 0; k < N; ++k) e += s[k] * (s[k] * plane.weight - 2.0 * (dot(gradient[k], p) + offset[k]));
        return std::max(e, 0.0) / plane.weight;
    }
};

// Upraszcza siatkę krok po kroku; po każdym `run` zostaje siatka, od której zaczyna następny poziom.
//
// Dwa rodzaje numerów: WIERZCHOŁEK (z normalną i UV - to on trafia do indeksów) i PUNKT (samo położenie). Na szwie
// tekstury w jednym punkcie leży kilka wierzchołków; punkt zwijamy zawsze z nimi wszystkimi, inaczej powstałaby dziura.
class Simplifier {
public:
    Simplifier(const MeshData& mesh, std::span<const Vec3> boneMotion);
    // Zwija krawędzie, aż zostanie najwyżej targetTriangles trójkątów albo nie ma już czego zwinąć.
    void run(size_t targetTriangles);
    [[nodiscard]] const std::vector<uint32_t>& indices() const { return indices_; }
    [[nodiscard]] float error() const { return static_cast<float>(std::sqrt(maxError_)); }

private:
    struct Collapse {
        uint32_t from, to;     // punkty
        double error;
        double reverseError;   // koszt w drugą stronę (gdy ta jest zabroniona)
    };
    using Motion = AttributeQuadric<3>;     // dokąd ciągną kości [jednostki siatki]
    using Texture = AttributeQuadric<2>;    // UV [jednostki siatki]
    using Shading = AttributeQuadric<3>;    // normalna
    // Wartości atrybutów i kwadryki wierzchołka (nie punktu: na szwie każda strona ma swoje).
    struct Wedge {
        Motion::Values motion{};
        Texture::Values uv{};
        Shading::Values normal{};
        Motion motionQuadric;
        Texture textureQuadric;
        Shading shadingQuadric;
    };

    [[nodiscard]] uint32_t pointOf(uint32_t vertex) const { return pointOf_[vertex]; }
    [[nodiscard]] double collapseCost(uint32_t fromVertex, uint32_t toVertex) const;
    void addTriangleQuadrics(size_t firstIndex);
    void buildAdjacency();
    void findBorders();
    void moveBorders();
    void freezeCards();
    void collectCollapses();
    bool tryCollapse(const Collapse& c, double maxCost);
    [[nodiscard]] bool flipsTriangle(const Collapse& c) const;
    void removeCollapsedTriangles();

    std::vector<uint32_t> indices_;
    std::vector<uint32_t> pointOf_;       // wierzchołek -> punkt
    std::vector<DVec3> positions_;        // punktów
    std::vector<Quadric> quadrics_;       // punktów
    std::vector<Wedge> wedgeData_;        // wierzchołków
    double maxError_ = 0.0;               // kwadrat długości

    // Stan jednego przejścia.
    std::vector<uint32_t> triangleStart_, triangleList_;   // punkt -> trójkąty, w których leży
    std::vector<uint64_t> borderEdges_;                    // krawędzie z jednym trójkątem (posortowane klucze)
    std::vector<uint8_t> onBorder_;                        // punkt leży na brzegu siatki
    std::vector<uint8_t> frozen_;                          // punkt luźnej kartki - nie wolno go zwijać (freezeCards)
    std::vector<Collapse> collapses_;
    std::vector<uint32_t> vertexRemap_, pointRemap_;       // na co zamieniono w tym przejściu
    std::vector<uint8_t> locked_;                          // punkt brał już udział w zwinięciu w tym przejściu
    std::vector<std::pair<uint32_t, uint32_t>> wedges_;    // pomocnicza tryCollapse
};

// Klucz krawędzi niezależny od kierunku.
uint64_t edgeKey(uint32_t a, uint32_t b) { return (static_cast<uint64_t>(std::min(a, b)) << 32) | std::max(a, b); }

// Numeruje różne wartości `size` bajtów z każdego wierzchołka: wynik[v] = pierwszy wierzchołek o tych samych bajtach.
std::vector<uint32_t> firstWithSameBytes(const std::vector<Vertex>& vertices, size_t size) {
    std::unordered_map<std::string_view, uint32_t> seen;
    seen.reserve(vertices.size());
    std::vector<uint32_t> first(vertices.size());
    for (size_t i = 0; i < vertices.size(); ++i) {
        const std::string_view bytes(reinterpret_cast<const char*>(&vertices[i]), size);
        first[i] = seen.emplace(bytes, static_cast<uint32_t>(i)).first->second;
    }
    return first;
}

// Przygotowanie: numery wierzchołków i punktów, trójkąty, wartości atrybutów w jednostkach siatki i kwadryki początkowe.
Simplifier::Simplifier(const MeshData& mesh, std::span<const Vec3> boneMotion) {
    static_assert(offsetof(Vertex, position) == 0, "położenie to pierwsze pole wierzchołka");
    // Identyczne wierzchołki zapisane w pliku kilka razy to jeden wierzchołek.
    std::vector<uint32_t> same = firstWithSameBytes(mesh.vertices, sizeof(Vertex));
    for (size_t i = 0; !boneMotion.empty() && i < same.size(); ++i)
        if (lengthSq(boneMotion[i] - boneMotion[same[i]]) > 0.0f) same[i] = static_cast<uint32_t>(i);
    pointOf_ = firstWithSameBytes(mesh.vertices, sizeof(Vertex::position));
    positions_.reserve(mesh.vertices.size());
    for (const Vertex& v : mesh.vertices) positions_.push_back({v.position[0], v.position[1], v.position[2]});
    quadrics_.resize(mesh.vertices.size());

    indices_.reserve(mesh.indices.size());
    for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const uint32_t v[3] = {same[mesh.indices[t]], same[mesh.indices[t + 1]], same[mesh.indices[t + 2]]};
        const uint32_t p[3] = {pointOf(v[0]), pointOf(v[1]), pointOf(v[2])};
        if (p[0] == p[1] || p[1] == p[2] || p[0] == p[2]) continue;
        indices_.insert(indices_.end(), v, v + 3);
    }

    // Ile jednostek siatki ma jednostka UV: z pól powierzchni w obu układach. Błąd UV staje się przesunięciem tekstury.
    double area = 0.0, uvArea = 0.0;
    for (size_t t = 0; t < indices_.size(); t += 3) {
        const uint32_t* v = &indices_[t];
        area += length(cross(positions_[v[1]] - positions_[v[0]], positions_[v[2]] - positions_[v[0]]));
        const auto &a = mesh.vertices[v[0]].texCoord, &b = mesh.vertices[v[1]].texCoord, &c = mesh.vertices[v[2]].texCoord;
        uvArea += std::abs(static_cast<double>(b[0] - a[0]) * (c[1] - a[1]) - static_cast<double>(b[1] - a[1]) * (c[0] - a[0]));
    }
    const double uvScale = uvArea > 1e-12 ? std::sqrt(area / uvArea) : 0.0;
    wedgeData_.resize(mesh.vertices.size());
    for (size_t i = 0; i < mesh.vertices.size(); ++i) {
        const Vertex& v = mesh.vertices[i];
        if (!boneMotion.empty()) wedgeData_[i].motion = {boneMotion[i].x, boneMotion[i].y, boneMotion[i].z};
        wedgeData_[i].uv = {v.texCoord[0] * uvScale, v.texCoord[1] * uvScale};
        wedgeData_[i].normal = {v.normal[0], v.normal[1], v.normal[2]};
    }

    findBorders();
    freezeCards();
    for (size_t t = 0; t < indices_.size(); t += 3) addTriangleQuadrics(t);
}

// Kwadryki początkowe: trójkąt dokłada swoją płaszczyznę (z wagą pola) i liniową zmianę atrybutów każdemu narożnikowi...
void Simplifier::addTriangleQuadrics(size_t firstIndex) {
    const uint32_t* v = &indices_[firstIndex];
    const uint32_t p[3] = {pointOf(v[0]), pointOf(v[1]), pointOf(v[2])};
    const DVec3 corners[3] = {positions_[p[0]], positions_[p[1]], positions_[p[2]]};
    const DVec3 n = cross(corners[1] - corners[0], corners[2] - corners[0]);
    const double doubleArea = length(n);
    if (doubleArea <= 0.0) return;
    const DVec3 unit = n * (1.0 / doubleArea);
    for (uint32_t k : p) quadrics_[k].addPlane(unit, corners[0], doubleArea * 0.5);
    Wedge* w[3] = {&wedgeData_[v[0]], &wedgeData_[v[1]], &wedgeData_[v[2]]};
    Motion motion;
    Texture texture;
    Shading shading;
    motion.addTriangle(corners, {w[0]->motion, w[1]->motion, w[2]->motion}, n, doubleArea * 0.5);
    texture.addTriangle(corners, {w[0]->uv, w[1]->uv, w[2]->uv}, n, doubleArea * 0.5);
    shading.addTriangle(corners, {w[0]->normal, w[1]->normal, w[2]->normal}, n, doubleArea * 0.5);
    for (Wedge* corner : w) {
        corner->motionQuadric.add(motion);
        corner->textureQuadric.add(texture);
        corner->shadingQuadric.add(shading);
    }
    // ...a na brzegu siatki także ścianę prostopadłą do trójkąta: bez niej brzeg płachty kurczyłby się "za darmo".
    for (int e = 0; e < 3; ++e) {
        const uint32_t a = p[e], b = p[(e + 1) % 3];
        if (!std::binary_search(borderEdges_.begin(), borderEdges_.end(), edgeKey(a, b))) continue;
        const DVec3 edge = positions_[b] - positions_[a];
        const DVec3 wall = cross(edge, unit);
        const double len = length(wall);
        if (len <= 0.0) continue;
        for (uint32_t k : {a, b}) quadrics_[k].addPlane(wall * (1.0 / len), positions_[a], len * len);
    }
}

// Koszt zastąpienia wierzchołka `fromVertex` przez `toVertex` (kwadraty długości). Zła normalna to nie przesunięcie, tylko
// inny odcień na obszarze wielkości zwijanej krawędzi - stąd mnożenie przez jej długość: mały albo prawie niewidoczny
// obszar kosztuje mało.
double Simplifier::collapseCost(uint32_t fromVertex, uint32_t toVertex) const {
    const Wedge &from = wedgeData_[fromVertex], &to = wedgeData_[toVertex];
    const DVec3& target = positions_[toVertex];
    const DVec3 edge = target - positions_[fromVertex];
    return quadrics_[pointOf(fromVertex)].errorAt(target) + from.motionQuadric.errorAt(target, to.motion) +
           from.textureQuadric.errorAt(target, to.uv) + dot(edge, edge) * from.shadingQuadric.errorAt(target, to.normal);
}

// Krawędzie należące do jednego trójkąta (brzeg płachty, dziura) i punkty, które na nich leżą.
void Simplifier::findBorders() {
    std::vector<uint64_t> edges;
    edges.reserve(indices_.size());
    for (size_t t = 0; t < indices_.size(); t += 3)
        for (int e = 0; e < 3; ++e) edges.push_back(edgeKey(pointOf(indices_[t + e]), pointOf(indices_[t + (e + 1) % 3])));
    std::sort(edges.begin(), edges.end());
    borderEdges_.clear();
    onBorder_.assign(positions_.size(), 0);
    for (size_t i = 0; i < edges.size();) {
        size_t end = i + 1;
        while (end < edges.size() && edges[end] == edges[i]) ++end;
        if (end - i == 1) {
            borderEdges_.push_back(edges[i]);
            onBorder_[edges[i] >> 32] = onBorder_[edges[i] & 0xFFFFFFFFu] = 1;
        }
        i = end;
    }
}

// Luźne kartki (liście, źdźbła: osobne otwarte kawałki po kilka trójkątów) zostają bez zmian. Błąd jednej znikającej kartki
// jest mały - tyle co jej rozmiar - ale tysiąc znikających to łysa korona. Rozrzedza je mesh_lod.h, które resztę powiększa.
void Simplifier::freezeCards() {
    constexpr uint32_t kCardTriangles = 8;
    // Spójne kawałki: łączenie zbiorów po krawędziach trójkątów (każdy punkt wskazuje "szefa" swojego kawałka).
    std::vector<uint32_t> parent(positions_.size());
    std::iota(parent.begin(), parent.end(), 0u);
    auto root = [&](uint32_t p) {
        while (parent[p] != p) p = parent[p] = parent[parent[p]];
        return p;
    };
    for (size_t t = 0; t < indices_.size(); t += 3) {
        const uint32_t a = root(pointOf(indices_[t]));
        parent[root(pointOf(indices_[t + 1]))] = a;
        parent[root(pointOf(indices_[t + 2]))] = a;
    }
    std::vector<uint32_t> triangles(positions_.size(), 0);
    std::vector<uint8_t> open(positions_.size(), 0);
    for (size_t t = 0; t < indices_.size(); t += 3) ++triangles[root(pointOf(indices_[t]))];
    for (uint64_t edge : borderEdges_) open[root(static_cast<uint32_t>(edge >> 32))] = 1;
    frozen_.resize(positions_.size());
    for (uint32_t p = 0; p < frozen_.size(); ++p) {
        const uint32_t piece = root(p);
        frozen_[p] = open[piece] && triangles[piece] <= kCardTriangles;
    }
}

// Brzeg po przejściu: te same krawędzie z przesuniętymi końcami (zwijanie nie tworzy nowych brzegów). Szukanie ich od nowa
// wymagałoby posortowania wszystkich krawędzi siatki - to była większość czasu całego upraszczania.
void Simplifier::moveBorders() {
    size_t out = 0;
    std::fill(onBorder_.begin(), onBorder_.end(), uint8_t{0});
    for (uint64_t edge : borderEdges_) {
        const uint32_t a = pointRemap_[edge >> 32], b = pointRemap_[edge & 0xFFFFFFFFu];
        if (a == b) continue;
        borderEdges_[out++] = edgeKey(a, b);
        onBorder_[a] = onBorder_[b] = 1;
    }
    borderEdges_.resize(out);
    std::sort(borderEdges_.begin(), borderEdges_.end());
}

// Lista trójkątów każdego punktu (dwa przebiegi: policz, wpisz).
void Simplifier::buildAdjacency() {
    triangleStart_.assign(positions_.size() + 1, 0);
    for (uint32_t v : indices_) ++triangleStart_[pointOf(v) + 1];
    std::partial_sum(triangleStart_.begin(), triangleStart_.end(), triangleStart_.begin());
    triangleList_.resize(indices_.size());
    std::vector<uint32_t> next(triangleStart_.begin(), triangleStart_.end() - 1);
    for (size_t i = 0; i < indices_.size(); ++i) triangleList_[next[pointOf(indices_[i])]++] = static_cast<uint32_t>(i / 3);
}

// Możliwe zwinięcia: każda krawędź w tańszą stronę. Punkt brzegowy wolno przesunąć tylko wzdłuż brzegu.
void Simplifier::collectCollapses() {
    collapses_.clear();
    for (size_t t = 0; t < indices_.size(); t += 3) {
        for (int e = 0; e < 3; ++e) {
            const uint32_t va = indices_[t + e], vb = indices_[t + (e + 1) % 3];
            const uint32_t a = pointOf(va), b = pointOf(vb);
            if (frozen_[a]) continue;   // kartka: wszystkie jej punkty są zamrożone
            const bool border = (onBorder_[a] || onBorder_[b]) &&
                                std::binary_search(borderEdges_.begin(), borderEdges_.end(), edgeKey(a, b));
            if (a > b && !border) continue;   // krawędź wewnętrzna jest w dwóch trójkątach - wystarczy raz
            const double ab = onBorder_[a] && !border ? 1e300 : collapseCost(va, vb);
            const double ba = onBorder_[b] && !border ? 1e300 : collapseCost(vb, va);
            const double best = std::min(ab, ba);
            if (best < 1e300) collapses_.push_back(ab <= ba ? Collapse{a, b, ab, ba} : Collapse{b, a, ba, ab});
        }
    }
}

// Czy przesunięcie punktu `from` do `to` odwróci albo mocno przekrzywi któryś z pozostających trójkątów.
bool Simplifier::flipsTriangle(const Collapse& c) const {
    for (uint32_t i = triangleStart_[c.from]; i < triangleStart_[c.from + 1]; ++i) {
        const uint32_t t = triangleList_[i] * 3;
        DVec3 before[3], after[3];
        bool vanishes = false;
        for (int k = 0; k < 3; ++k) {
            const uint32_t p = pointRemap_[pointOf(indices_[t + k])];
            vanishes |= p == c.to;
            before[k] = positions_[p];
            after[k] = positions_[p == c.from ? c.to : p];
        }
        if (vanishes) continue;
        const DVec3 n0 = cross(before[1] - before[0], before[2] - before[0]);
        const DVec3 n1 = cross(after[1] - after[0], after[2] - after[0]);
        if (dot(n0, n1) <= 0.25 * length(n0) * length(n1)) return true;
    }
    return false;
}

// Zwija jedną krawędź. Każdy wierzchołek punktu `from` musi mieć w punkcie `to` dokładnie jeden wierzchołek, z którym dzieli
// trójkąt - wtedy leżą po tej samej stronie szwu tekstury i UV się nie rozjadą. Koszt z listy dotyczy jednej strony szwu,
// więc tu sprawdzamy wszystkie (maxCost).
bool Simplifier::tryCollapse(const Collapse& c, double maxCost) {
    if (locked_[c.from] || locked_[c.to]) return false;
    wedges_.clear();
    bool anyLeft = false;   // kawałek nie może zniknąć cały
    for (uint32_t i = triangleStart_[c.from]; i < triangleStart_[c.from + 1]; ++i) {
        const uint32_t t = triangleList_[i] * 3;
        uint32_t from = kNone, to = kNone;
        for (int k = 0; k < 3; ++k) {
            const uint32_t v = indices_[t + k];
            if (pointOf(v) == c.from) from = v;
            if (pointRemap_[pointOf(v)] == c.to) to = vertexRemap_[v];
        }
        anyLeft |= to == kNone;
        auto it = std::find_if(wedges_.begin(), wedges_.end(), [&](const auto& w) { return w.first == from; });
        if (it == wedges_.end()) wedges_.push_back({from, to});
        else if (it->second == kNone) it->second = to;
        else if (to != kNone && to != it->second) return false;
    }
    if (!anyLeft) return false;
    double worst = 0.0;
    for (const auto& [from, to] : wedges_) {
        if (to == kNone) return false;
        worst = std::max(worst, collapseCost(from, to));
    }
    if (worst > maxCost) return false;
    if (flipsTriangle(c)) return false;

    for (const auto& [from, to] : wedges_) {
        vertexRemap_[from] = to;
        wedgeData_[to].motionQuadric.add(wedgeData_[from].motionQuadric);
        wedgeData_[to].textureQuadric.add(wedgeData_[from].textureQuadric);
        wedgeData_[to].shadingQuadric.add(wedgeData_[from].shadingQuadric);
    }
    pointRemap_[c.from] = c.to;
    quadrics_[c.to].add(quadrics_[c.from]);
    locked_[c.from] = locked_[c.to] = 1;
    maxError_ = std::max(maxError_, worst);
    return true;
}

// Przepisuje indeksy po przejściu i usuwa trójkąty zwinięte w odcinek.
void Simplifier::removeCollapsedTriangles() {
    size_t out = 0;
    for (size_t t = 0; t < indices_.size(); t += 3) {
        const uint32_t v[3] = {vertexRemap_[indices_[t]], vertexRemap_[indices_[t + 1]], vertexRemap_[indices_[t + 2]]};
        const uint32_t p[3] = {pointOf(v[0]), pointOf(v[1]), pointOf(v[2])};
        if (p[0] == p[1] || p[1] == p[2] || p[0] == p[2]) continue;
        for (uint32_t k : v) indices_[out++] = k;
    }
    indices_.resize(out);
}

// Przejścia: w każdym zwijamy naraz wiele niezależnych krawędzi (każdy punkt najwyżej raz), potem liczymy od nowa.
// Próg błędu przejścia pilnuje, żeby nie brać drogich krawędzi, gdy tańsze pojawią się w następnym.
void Simplifier::run(size_t targetTriangles) {
    while (indices_.size() / 3 > targetTriangles) {
        buildAdjacency();
        collectCollapses();
        if (collapses_.empty()) return;
        vertexRemap_.resize(pointOf_.size());
        std::iota(vertexRemap_.begin(), vertexRemap_.end(), 0u);
        pointRemap_ = vertexRemap_;
        locked_.assign(pointOf_.size(), 0);

        const size_t goal = (indices_.size() / 3 - targetTriangles) / 2 + 1;   // zwinięcie usuwa zwykle 2 trójkąty
        // Kolejności potrzebują tylko zwinięcia do progu - sortowanie całej listy kosztowałoby więcej niż samo zwijanie.
        const auto cheaper = [](const Collapse& x, const Collapse& y) { return x.error < y.error; };
        const auto errorOfRank = [&](size_t rank) {
            const auto nth = collapses_.begin() + static_cast<std::ptrdiff_t>(std::min(rank, collapses_.size() - 1));
            std::nth_element(collapses_.begin(), nth, collapses_.end(), cheaper);
            return nth->error;
        };
        const double maxCost = std::max(errorOfRank(goal) * 1.5, errorOfRank(collapses_.size() / 2)) * 4.0;
        const double limit = errorOfRank(goal) * 1.5;
        const auto affordable = std::partition(collapses_.begin(), collapses_.end(), [&](const Collapse& c) { return c.error <= limit; });
        collapses_.erase(affordable, collapses_.end());
        std::sort(collapses_.begin(), collapses_.end(), cheaper);
        size_t done = 0;
        for (const Collapse& c : collapses_) {
            if (done >= goal) break;
            // Tańsza strona bywa zabroniona (punkt na szwie nie może z niego zejść) - wtedy próbujemy w drugą.
            const bool collapsed = tryCollapse(c, maxCost) ||
                                   (c.reverseError <= limit && tryCollapse({c.to, c.from, c.reverseError, c.error}, maxCost));
            done += collapsed ? 1 : 0;
        }
        const size_t before = indices_.size();
        removeCollapsedTriangles();
        moveBorders();
        if (done == 0 || before - indices_.size() < before / 200) return;   // utknęło - reszta to szwy i brzegi
    }
}

}  // namespace

std::vector<SimplifiedLevel> simplifyMesh(const MeshData& mesh, std::span<const float> ratios, std::span<const Vec3> boneMotion) {
    std::vector<SimplifiedLevel> levels;
    const size_t triangles = mesh.indices.size() / 3;
    if (triangles == 0) return levels;
    Simplifier simplifier(mesh, boneMotion);
    size_t previous = triangles;
    for (float ratio : ratios) {
        simplifier.run(static_cast<size_t>(static_cast<float>(triangles) * ratio));
        const size_t left = simplifier.indices().size() / 3;
        if (left == 0 || left > previous * 3 / 4) break;   // prawie nic nie ubyło - poziom nie jest wart miejsca
        levels.push_back({optimizeVertexCache(simplifier.indices(), mesh.vertices.size()), simplifier.error()});
        previous = left;
    }
    return levels;
}

MeshData shapeOnly(const MeshData& mesh) {
    const std::vector<uint32_t> point = firstWithSameBytes(mesh.vertices, sizeof(Vertex::position));
    MeshData shape;
    shape.vertices.resize(mesh.vertices.size());
    for (size_t i = 0; i < mesh.vertices.size(); ++i) {
        shape.vertices[i] = Vertex{};
        shape.vertices[i].position = mesh.vertices[i].position;
    }
    shape.indices.reserve(mesh.indices.size());
    for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const uint32_t v[3] = {point[mesh.indices[t]], point[mesh.indices[t + 1]], point[mesh.indices[t + 2]]};
        if (v[0] == v[1] || v[1] == v[2] || v[0] == v[2]) continue;   // odcinek - nie rzuca cienia
        shape.indices.insert(shape.indices.end(), v, v + 3);
    }
    return shape;
}

// Bez listy krawędzi i sortowania: krawędź A->B dodaje do sumy losową liczbę przypisaną parze {A, B}, a B->A ją odejmuje.
// Suma wychodzi zero, gdy każda krawędź ma parę (przypadkowe zero przy 64 bitach praktycznie się nie zdarza).
bool isClosedMesh(const MeshData& mesh) {
    if (mesh.indices.empty()) return false;
    const std::vector<uint32_t> point = firstWithSameBytes(mesh.vertices, sizeof(Vertex::position));
    uint64_t sum = 0;
    for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        for (int e = 0; e < 3; ++e) {
            const uint32_t a = point[mesh.indices[t + e]], b = point[mesh.indices[t + (e + 1) % 3]];
            if (a == b) continue;
            uint64_t h = edgeKey(a, b) * 0x9E3779B97F4A7C15ull;   // splitmix64 - rozprasza bity klucza
            h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ull;
            h = (h ^ (h >> 27)) * 0x94D049BB133111EBull;
            h ^= h >> 31;
            sum += a < b ? h : 0 - h;
        }
    }
    return sum == 0;
}

// Tipsify: bierzemy wierzchołek i wypisujemy wszystkie jego pozostałe trójkąty (wachlarz), następny wybieramy spośród
// wierzchołków tego wachlarza - taki, który po wypisaniu swoich trójkątów wciąż będzie w pamięci karty.
std::vector<uint32_t> optimizeVertexCache(std::span<const uint32_t> indices, size_t vertexCount) {
    constexpr int64_t kCache = 24;   // ostrożnie mniej, niż mają karty
    std::vector<uint32_t> start(vertexCount + 1, 0);
    for (uint32_t v : indices) ++start[v + 1];
    std::partial_sum(start.begin(), start.end(), start.begin());
    std::vector<uint32_t> list(indices.size()), next(start.begin(), start.end() - 1);
    for (size_t i = 0; i < indices.size(); ++i) list[next[indices[i]]++] = static_cast<uint32_t>(i / 3);

    std::vector<uint32_t> live(vertexCount);   // ile trójkątów wierzchołka czeka na wypisanie
    for (size_t v = 0; v < vertexCount; ++v) live[v] = start[v + 1] - start[v];
    std::vector<int64_t> stamp(vertexCount, 0);   // kiedy wierzchołek wszedł do pamięci karty
    std::vector<uint8_t> emitted(indices.size() / 3, 0);
    std::vector<uint32_t> out, deadEnd, ring;
    out.reserve(indices.size());
    int64_t time = kCache + 1;
    size_t cursor = 0;

    for (uint32_t fan = vertexCount > 0 ? 0 : kNone; fan != kNone;) {
        ring.clear();
        for (uint32_t i = start[fan]; i < start[fan + 1]; ++i) {
            const uint32_t t = list[i];
            if (emitted[t]) continue;
            emitted[t] = 1;
            for (int k = 0; k < 3; ++k) {
                const uint32_t v = indices[t * 3 + k];
                out.push_back(v);
                ring.push_back(v);
                deadEnd.push_back(v);
                --live[v];
                if (time - stamp[v] > kCache) stamp[v] = time++;
            }
        }
        fan = kNone;
        int64_t best = -1;
        for (uint32_t v : ring) {
            if (live[v] == 0) continue;
            const int64_t age = time - stamp[v];
            const int64_t priority = age + 2 * static_cast<int64_t>(live[v]) <= kCache ? age : 0;
            if (priority > best) { best = priority; fan = v; }
        }
        // Ślepy zaułek: ostatnio użyty wierzchołek, któremu coś zostało, a gdy takiego nie ma - pierwszy z listy.
        while (fan == kNone && !deadEnd.empty()) {
            if (live[deadEnd.back()] > 0) fan = deadEnd.back();
            deadEnd.pop_back();
        }
        for (; fan == kNone && cursor < vertexCount; ++cursor)
            if (live[cursor] > 0) fan = static_cast<uint32_t>(cursor);
    }
    return out;
}

float vertexCacheMissRatio(std::span<const uint32_t> indices, size_t vertexCount, uint32_t cacheSize) {
    if (indices.size() < 3) return 0.0f;
    std::vector<uint64_t> stamp(vertexCount, 0);
    uint64_t time = cacheSize + 1, misses = 0;
    for (uint32_t v : indices) {
        if (time - stamp[v] <= cacheSize) continue;
        stamp[v] = time++;
        ++misses;
    }
    return 3.0f * static_cast<float>(misses) / static_cast<float>(indices.size());
}

}  // namespace engine3d
