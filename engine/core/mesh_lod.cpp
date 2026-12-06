// Uproszczone wersje siatki: przerzedzanie kartek liści i grupowanie wierzchołków dużych kawałków (opis w mesh_lod.h).
#include "core/mesh_lod.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <unordered_map>
#include <unordered_set>

#include "core/math.h"
#include "core/noise.h"

namespace engine3d {

namespace {

Vec3 positionOf(const Vertex& v) { return {v.position[0], v.position[1], v.position[2]}; }

// Zbiory rozłączne (union-find): który kawałek siatki jest połączony z którym.
struct DisjointSets {
    std::vector<uint32_t> parent;
    explicit DisjointSets(size_t n) : parent(n) { std::iota(parent.begin(), parent.end(), 0u); }
    // Korzeń zbioru elementu x. Skracanie ścieżki (parent[x] = dziadek) spłaszcza drzewo - kolejne zapytania są szybsze.
    uint32_t find(uint32_t x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];   // skracanie ścieżki
            x = parent[x];
        }
        return x;
    }
    void unite(uint32_t a, uint32_t b) { parent[find(b)] = find(a); }
};

// Klucz komórki siatki (3 współrzędne po 20 bitów) + "ósemka" kierunku normalnej (3 bity) - ściany zwrócone
// w przeciwne strony (np. dwie strony cienkiej deski) nie zlewają się w jeden wierzchołek.
uint64_t cellKey(const Vec3& p, const Vec3& origin, float cell, const std::array<float, 3>& n) {
    auto c = [&](float v, float o) { return static_cast<uint64_t>(std::clamp((v - o) / cell, 0.0f, 1048575.0f)); };
    const uint64_t octant = (n[0] < 0.0f ? 1u : 0u) | (n[1] < 0.0f ? 2u : 0u) | (n[2] < 0.0f ? 4u : 0u);
    return (c(p.x, origin.x) << 43) | (c(p.y, origin.y) << 23) | (c(p.z, origin.z) << 3) | octant;
}

} // namespace

// Uproszczona wersja siatki do dalekich poziomów LOD: 1) spawanie wierzchołków w tym samym miejscu, 2) podział na
// połączone kawałki (union-find - np. pojedyncze liście), 3) przerzedzenie kawałków (rzadsze kartki liści, ale
// większe, żeby korona nie prześwitywała), 4) grupowanie wierzchołków w komórkach siatki (vertex clustering) -
// wierzchołki jednej komórki stają się jednym, a zdegenerowane trójkąty znikają. Kolejne kroki opisane w środku.
MeshData buildMeshLod(const MeshData& mesh, const MeshLodSettings& settings, MeshLodStats* stats) {
    MeshData out;
    const size_t triCount = mesh.indices.size() / 3;
    if (mesh.vertices.empty() || triCount == 0) return out;

    // 1. Spawanie po położeniu: pliki 3DS często mają osobne wierzchołki w tym samym miejscu (szwy tekstury) -
    //    bez tego jeden liść z dwóch trójkątów wyglądałby jak dwa osobne kawałki.
    Vec3 lo = positionOf(mesh.vertices[0]), hi = lo;
    for (const Vertex& v : mesh.vertices) {
        lo = {std::min(lo.x, v.position[0]), std::min(lo.y, v.position[1]), std::min(lo.z, v.position[2])};
        hi = {std::max(hi.x, v.position[0]), std::max(hi.y, v.position[1]), std::max(hi.z, v.position[2])};
    }
    const float weldCell = std::max(length(hi - lo) * 1e-5f, 1e-6f);
    std::unordered_map<uint64_t, uint32_t> welded;
    welded.reserve(mesh.vertices.size());
    std::vector<uint32_t> weldId(mesh.vertices.size());
    for (size_t i = 0; i < mesh.vertices.size(); ++i) {
        const uint64_t key = cellKey(positionOf(mesh.vertices[i]), lo, weldCell, {0.0f, 0.0f, 0.0f});
        weldId[i] = welded.emplace(key, static_cast<uint32_t>(welded.size())).first->second;
    }

    // 2. Kawałki: trójkąty połączone wspólnym (zespawanym) wierzchołkiem.
    DisjointSets sets(welded.size());
    for (size_t t = 0; t < triCount; ++t) {
        const uint32_t a = weldId[mesh.indices[t * 3]];
        sets.unite(a, weldId[mesh.indices[t * 3 + 1]]);
        sets.unite(a, weldId[mesh.indices[t * 3 + 2]]);
    }
    std::vector<uint32_t> triComponent(triCount);
    std::unordered_map<uint32_t, uint32_t> componentIndex;   // korzeń zbioru -> numer kawałka
    for (size_t t = 0; t < triCount; ++t) {
        const uint32_t root = sets.find(weldId[mesh.indices[t * 3]]);
        triComponent[t] = componentIndex.emplace(root, static_cast<uint32_t>(componentIndex.size())).first->second;
    }
    const size_t componentCount = componentIndex.size();
    std::vector<uint32_t> componentTris(componentCount, 0);
    std::vector<Vec3> componentCenter(componentCount, Vec3{});
    for (size_t t = 0; t < triCount; ++t) {
        ++componentTris[triComponent[t]];
        for (int k = 0; k < 3; ++k) componentCenter[triComponent[t]] += positionOf(mesh.vertices[mesh.indices[t * 3 + k]]);
    }
    for (size_t c = 0; c < componentCount; ++c) componentCenter[c] = componentCenter[c] / (3.0f * static_cast<float>(componentTris[c]));

    // 3. Decyzja dla każdego kawałka: kartka zostaje (z powiększeniem) albo znika; duży kawałek - grupowanie.
    const float keep = std::clamp(settings.keepCards, 0.0f, 1.0f);

    std::vector<uint8_t> isCard(componentCount), keepCard(componentCount);
    uint32_t cards = 0, cardsKept = 0;
    for (size_t c = 0; c < componentCount; ++c) {
        isCard[c] = componentTris[c] <= settings.cardMaxTriangles;
        cards += isCard[c];
    }
    const bool thin = cards >= settings.minCardsToThin;
    const float cardScale = thin && keep > 0.0f ? std::min(1.0f / std::sqrt(keep), settings.maxCardScale) : 1.0f;
    for (size_t c = 0; c < componentCount; ++c) {
        if (!isCard[c]) continue;
        keepCard[c] = !thin || noise::random01(static_cast<int>(c), 0, 0, static_cast<int>(settings.seed)) < keep;
        cardsKept += keepCard[c];
    }

    // Wierzchołki: kartki - kopia (powiększona) każdego użytego wierzchołka; duże kawałki - jeden na komórkę siatki
    // (atrybuty pierwszego wierzchołka komórki, położenie = średnia wszystkich).
    const bool cluster = settings.clusterCell > 0.0f;
    std::vector<uint32_t> remap(mesh.vertices.size(), UINT32_MAX);
    std::unordered_map<uint64_t, uint32_t> clusterVertex;
    std::vector<Vec3> clusterSum;
    std::vector<uint32_t> clusterCount;
    auto vertexFor = [&](uint32_t src, size_t component) -> uint32_t {
        if (remap[src] != UINT32_MAX) return remap[src];
        const Vertex& v = mesh.vertices[src];
        if (isCard[component] || !cluster) {
            Vertex copy = v;
            if (isCard[component]) {
                const Vec3 p = componentCenter[component] + (positionOf(v) - componentCenter[component]) * cardScale;
                copy.position = {p.x, p.y, p.z};
            }
            out.vertices.push_back(copy);
            return remap[src] = static_cast<uint32_t>(out.vertices.size() - 1);
        }
        const uint64_t key = cellKey(positionOf(v), lo, settings.clusterCell,
                                     settings.keepNormalSides ? v.normal : std::array<float, 3>{0.0f, 0.0f, 0.0f});
        auto [it, inserted] = clusterVertex.emplace(key, static_cast<uint32_t>(out.vertices.size()));
        if (inserted) {
            out.vertices.push_back(v);
            clusterSum.resize(out.vertices.size());
            clusterCount.resize(out.vertices.size());
        }
        clusterSum[it->second] += positionOf(v);
        ++clusterCount[it->second];
        return remap[src] = it->second;
    };

    // Grupowanie potrafi dać dwa razy ten sam trójkąt - drugi pomijamy.
    struct TriangleHash {
        size_t operator()(const std::array<uint32_t, 3>& t) const {
            return (size_t{t[0]} * 0x9E3779B97F4A7C15ull) ^ (size_t{t[1]} * 0xC2B2AE3D27D4EB4Full) ^ t[2];
        }
    };
    std::unordered_set<std::array<uint32_t, 3>, TriangleHash> seenTriangles;
    for (size_t t = 0; t < triCount; ++t) {
        const size_t c = triComponent[t];
        if (isCard[c] && !keepCard[c]) continue;
        uint32_t idx[3];
        for (int k = 0; k < 3; ++k) idx[k] = vertexFor(mesh.indices[t * 3 + k], c);
        if (idx[0] == idx[1] || idx[1] == idx[2] || idx[0] == idx[2]) continue;   // zwinięty w odcinek/punkt
        if (!isCard[c] && cluster) {
            // Ten sam trójkąt niezależnie od tego, od którego wierzchołka się zaczyna (obrót kolejności zachowuje stronę).
            const int first = static_cast<int>(std::min_element(idx, idx + 3) - idx);
            const std::array<uint32_t, 3> key{idx[first], idx[(first + 1) % 3], idx[(first + 2) % 3]};
            if (!seenTriangles.insert(key).second) continue;
        }
        out.indices.insert(out.indices.end(), idx, idx + 3);
    }
    // Położenie wierzchołka komórki = średnia zgrupowanych (kształt bryły zostaje, zamiast "przyciągania" do rogu).
    for (size_t v = 0; v < clusterCount.size(); ++v) {
        if (clusterCount[v] == 0) continue;
        const Vec3 p = clusterSum[v] / static_cast<float>(clusterCount[v]);
        out.vertices[v].position = {p.x, p.y, p.z};
    }

    if (stats) {
        stats->trianglesBefore = static_cast<uint32_t>(triCount);
        stats->trianglesAfter = static_cast<uint32_t>(out.indices.size() / 3);
        stats->cards = cards;
        stats->cardsKept = cardsKept;
    }
    return out;
}

} // namespace engine3d
