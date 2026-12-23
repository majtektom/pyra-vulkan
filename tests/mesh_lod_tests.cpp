// Testy upraszczania siatek: przerzedzanie kartek liści i grupowanie wierzchołków (core/mesh_lod.h), zwijanie krawędzi
// z kontrolowanym błędem (core/mesh_simplify.h), wybór uproszczonej wersji po pikselach (render/mesh_detail.h).
#include "core/mesh_builder.h"
#include "scene/mesh_component.h"
#include "core/mesh_lod.h"
#include "core/mesh_simplify.h"
#include "render/mesh_detail.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <utility>
#include <vector>

using namespace engine3d;

namespace {

int failures = 0;

// Wynik sprawdzenia - przy błędzie wypisuje opis i liczy błędy.
void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("BŁĄD: %s\n", what);
        ++failures;
    }
}

// Pole wszystkich trójkątów - przerzedzone i powiększone kartki powinny zasłaniać mniej więcej tyle samo.
float totalArea(const MeshData& m) {
    float area = 0.0f;
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        auto p = [&](uint32_t i) { const auto& v = m.vertices[i].position; return Vec3{v[0], v[1], v[2]}; };
        const Vec3 a = p(m.indices[t]), b = p(m.indices[t + 1]), c = p(m.indices[t + 2]);
        area += 0.5f * length(cross(b - a, c - a));
    }
    return area;
}

// Siatka "korony": 2000 osobnych kwadratów (każdy z 2 trójkątów, 4 wierzchołki) rozsianych w sześcianie.
MeshData leafCloud() {
    MeshData m;
    for (int i = 0; i < 2000; ++i) {
        const Vec3 c{static_cast<float>(i % 13), static_cast<float>((i / 13) % 11), static_cast<float>(i / 143)};
        const auto base = static_cast<uint32_t>(m.vertices.size());
        for (int k = 0; k < 4; ++k) {
            Vertex v{};
            v.position = {c.x + (k & 1 ? 0.2f : 0.0f), c.y + (k & 2 ? 0.2f : 0.0f), c.z};
            v.normal = {0.0f, 0.0f, 1.0f};
            m.vertices.push_back(v);
        }
        for (uint32_t idx : {0u, 1u, 2u, 2u, 1u, 3u}) m.indices.push_back(base + idx);
    }
    return m;
}

// Przerzedzanie kartek liści (buildMeshLod): zostaje zadana część kartek; mała siatka (poniżej minCardsToThin) bez zmian.
void cardThinning() {
    const MeshData leaves = leafCloud();
    MeshLodStats stats;
    const MeshData lod = buildMeshLod(leaves, {.keepCards = 0.25f, .seed = 3}, &stats);
    check(stats.cards == 2000, "2000 kartek rozpoznanych jako osobne kawałki");
    check(stats.cardsKept > 400 && stats.cardsKept < 600, "zostaje ok. 25% kartek");
    check(stats.trianglesAfter == stats.cardsKept * 2, "kartka zostaje cała albo znika cała");
    const float ratio = totalArea(lod) / totalArea(leaves);
    check(std::fabs(ratio - 1.0f) < 0.15f, "powiększone kartki mają ok. tego samego pola co wszystkie przed");
    // To samo ziarno - ten sam wybór (powtarzalność między uruchomieniami).
    MeshLodStats again;
    (void)buildMeshLod(leaves, {.keepCards = 0.25f, .seed = 3}, &again);
    check(again.cardsKept == stats.cardsKept, "wybór kartek powtarzalny");
    // Mało kartek - bez przerzedzania (minCardsToThin).
    MeshLodStats few;
    (void)buildMeshLod(leaves, {.keepCards = 0.25f, .minCardsToThin = 5000}, &few);
    check(few.cardsKept == 2000 && few.trianglesAfter == 4000, "poniżej minCardsToThin siatka bez zmian");
}

// Upraszczanie przez grupowanie wierzchołków w komórkach: mniej trójkątów, a granice bryły prawie te same.
void clustering() {
    // Gęsta kula (jeden duży kawałek): grupowanie w komórkach zmniejsza liczbę trójkątów, granice prawie te same.
    MeshBuilder b;
    b.sphere({0.0f, 0.0f, 0.0f}, 1.0f, 64, 32, {1.0f, 1.0f, 1.0f});
    const MeshData sphere = b.build();
    MeshLodStats stats;
    const MeshData lod = buildMeshLod(sphere, {.clusterCell = 0.25f}, &stats);
    check(stats.trianglesAfter > 0 && stats.trianglesAfter * 4 < stats.trianglesBefore, "kula uproszczona co najmniej 4x");
    float maxR = 0.0f;
    for (const Vertex& v : lod.vertices) maxR = std::max(maxR, std::sqrt(v.position[0] * v.position[0] +
                                                                          v.position[1] * v.position[1] +
                                                                          v.position[2] * v.position[2]));
    check(maxR <= 1.001f && maxR > 0.8f, "wierzchołki uproszczonej kuli blisko jej powierzchni");
    // Komórka większa niż cały kawałek - kawałek znika (cienka gałązka w oddali).
    const MeshData gone = buildMeshLod(sphere, {.clusterCell = 10.0f});
    check(gone.indices.empty(), "kawałek mniejszy niż komórka znika");
}

// Wybór poziomu: poziom od 100 i od 300 ("nie rysuj"), strefa przejścia 20% odległości (90..110, 270..330).
void lodChoice() {
    MeshComponent mc("pelna");
    mc.lods = {{"uproszczona", 100.0f}, {"", 300.0f}};
    mc.lodFadeFraction = 0.2f;
    auto at = [&](float d, bool fade = true) { return mc.chooseLod(d, 1.0f, fade); };
    check(at(50).from == 0 && at(50).fade == 0.0f, "blisko - pełna siatka bez przejścia");
    check(at(95).from == 0 && std::fabs(at(95).fade - 0.25f) < 1e-4f, "w strefie: 25% drogi do następnego poziomu");
    check(at(100).from == 0 && std::fabs(at(100).fade - 0.5f) < 1e-4f, "na granicy poziomu przejście w połowie");
    check(at(120).from == 1 && at(120).fade == 0.0f, "za strefą - cały następny poziom");
    check(at(320).from == 1 && at(320).fade > 0.8f && mc.lodMeshName(2).empty(), "znikanie - przejście do pustego poziomu");
    check(at(400).from == 2, "daleko - poziom 'nie rysuj'");
    check(at(100, false).from == 1 && at(100, false).fade == 0.0f, "bez przejść: przeskok dokładnie na granicy");
    check(mc.chooseLod(150.0f, 2.0f, true).from == 0, "lodScale mnoży odległości poziomów");
}

// Położenie wierzchołka jako klucz mapy.
std::array<float, 3> positionOf(const MeshData& m, uint32_t vertex) { return m.vertices[vertex].position; }

// Ile krawędzi (liczonych po położeniach, bez szwów tekstury) ma tylko jeden trójkąt - 0 dla zamkniętej bryły.
size_t openEdges(const MeshData& m, const std::vector<uint32_t>& indices) {
    std::map<std::pair<std::array<float, 3>, std::array<float, 3>>, int> edges;
    for (size_t t = 0; t < indices.size(); t += 3)
        for (int e = 0; e < 3; ++e) {
            auto a = positionOf(m, indices[t + e]), b = positionOf(m, indices[t + (e + 1) % 3]);
            ++edges[{std::min(a, b), std::max(a, b)}];
        }
    return static_cast<size_t>(std::count_if(edges.begin(), edges.end(), [](const auto& e) { return e.second == 1; }));
}

// Gładka kula (wspólne wierzchołki sąsiednich trójkątów) ze szwem tekstury: pierwsza i ostatnia kolumna ma te same
// położenia, ale inne UV. MeshBuilder::sphere się tu nie nadaje - ma osobne wierzchołki każdej ściany (same szwy).
MeshData smoothSphere(uint32_t columns, uint32_t rows) {
    MeshData m;
    for (uint32_t r = 0; r <= rows; ++r)
        for (uint32_t c = 0; c <= columns; ++c) {
            const float a = 6.2831853f * static_cast<float>(c % columns) / static_cast<float>(columns);
            const float h = 3.1415927f * static_cast<float>(r) / static_cast<float>(rows);
            const float ring = r == 0 || r == rows ? 0.0f : std::sin(h);   // biegun - dokładnie jeden punkt
            Vertex v{};
            v.position = {ring * std::cos(a) + 0.0f, std::cos(h), ring * std::sin(a) + 0.0f};
            v.normal = v.position;
            v.texCoord = {static_cast<float>(c) / static_cast<float>(columns), static_cast<float>(r) / static_cast<float>(rows)};
            m.vertices.push_back(v);
        }
    for (uint32_t r = 0; r < rows; ++r)
        for (uint32_t c = 0; c < columns; ++c) {
            const uint32_t i = r * (columns + 1) + c, below = i + columns + 1;
            if (r > 0) m.indices.insert(m.indices.end(), {i, i + 1, below + 1});
            if (r + 1 < rows) m.indices.insert(m.indices.end(), {i, below + 1, below});
        }
    return m;
}

// Kula 128 x 64 (ze szwem tekstury): poziomy coraz prostsze, dalej zamknięte, a zgłoszony błąd zgadza się z prawdziwym
// (środek trójkąta wpisanego w kulę leży pod jej powierzchnią).
void simplifiedSphere() {
    const MeshData sphere = smoothSphere(128, 64);
    const size_t triangles = sphere.indices.size() / 3;
    const std::vector<SimplifiedLevel> levels = simplifyMesh(sphere, std::array{0.35f, 0.1f, 0.03f});
    check(levels.size() == 3, "kula ma trzy poziomy");
    check(openEdges(sphere, sphere.indices) == 0, "kula z testu jest zamknięta");
    float previousError = 0.0f;
    size_t previous = triangles;
    for (const SimplifiedLevel& level : levels) {
        const size_t left = level.indices.size() / 3;
        check(left < previous && level.error >= previousError, "kolejny poziom: mniej trójkątów, błąd nie mniejszy");
        check(openEdges(sphere, level.indices) == 0, "uproszczona kula nie ma dziur");
        float deviation = 0.0f;
        for (size_t t = 0; t < level.indices.size(); t += 3) {
            Vec3 c{};
            for (int k = 0; k < 3; ++k) {
                const auto p = positionOf(sphere, level.indices[t + k]);
                c = c + Vec3{p[0], p[1], p[2]} * (1.0f / 3.0f);
            }
            deviation = std::max(deviation, 1.0f - length(c));
        }
        check(deviation < 6.0f * level.error + 0.002f, "prawdziwe odejście od kuli tego samego rzędu co zgłoszony błąd");
        std::printf("  kula %zu -> %zu trójkątów: błąd %.4f, największe odejście %.4f\n", triangles, left, level.error, deviation);
        previousError = level.error;
        previous = left;
    }
}

// Płaska płachta: upraszcza się bez błędu, a brzeg i pole zostają.
void simplifiedPlane() {
    constexpr uint32_t n = 40;
    MeshData m;
    for (uint32_t y = 0; y <= n; ++y)
        for (uint32_t x = 0; x <= n; ++x) {
            Vertex v{};
            v.position = {static_cast<float>(x), 0.0f, static_cast<float>(y)};
            v.normal = {0.0f, 1.0f, 0.0f};
            m.vertices.push_back(v);
        }
    for (uint32_t y = 0; y < n; ++y)
        for (uint32_t x = 0; x < n; ++x) {
            const uint32_t i = y * (n + 1) + x;
            for (uint32_t k : {i, i + n + 1, i + 1, i + 1, i + n + 1, i + n + 2}) m.indices.push_back(k);
        }
    const auto levels = simplifyMesh(m, std::array{0.1f});
    check(levels.size() == 1 && levels[0].error < 1e-4f, "płachta upraszcza się bez błędu");
    if (levels.empty()) return;
    MeshData simple = m;
    simple.indices = levels[0].indices;
    check(std::fabs(totalArea(simple) - static_cast<float>(n * n)) < 0.5f, "brzeg płachty zostaje (to samo pole)");
}

// Płachta płaska, ale zmienna w wyglądzie albo ruchu: kształt nie broni żadnego wierzchołka, bronią atrybuty.
void attributesCount() {
    MeshData bumpy = smoothSphere(64, 32), plain;
    for (Vertex& v : bumpy.vertices) {   // kula rozwinięta na płaszczyznę: u, v zamiast położenia
        v.position = {v.texCoord[0] * 2.0f, v.texCoord[1], 0.0f};
        v.normal = {0.0f, 0.0f, 1.0f};
    }
    plain = bumpy;
    for (Vertex& v : bumpy.vertices) {   // fale w obu kierunkach
        const Vec3 n = normalize(Vec3{std::sin(v.position[0] * 6.0f), std::sin(v.position[1] * 9.0f), 1.0f});
        v.normal = {n.x, n.y, n.z};
    }
    std::vector<Vec3> motion;
    for (const Vertex& v : plain.vertices) motion.push_back({0.1f * std::sin(v.position[0] * 6.0f), 0.1f * std::sin(v.position[1] * 9.0f), 0.0f});
    const std::array ratio{0.1f};
    const auto flat = simplifyMesh(plain, ratio), shaded = simplifyMesh(bumpy, ratio), moving = simplifyMesh(plain, ratio, motion);
    for (const auto* l : {&flat, &shaded, &moving})
        for (const SimplifiedLevel& level : *l)
            std::printf("  płachta -> %zu trójkątów: błąd %.4f\n", level.indices.size() / 3, level.error);
    check(flat.size() == 1 && flat[0].error < 1e-4f, "płaska, jednolita płachta - bez błędu");
    check(shaded.size() == 1 && shaded[0].error > 1e-3f, "zmiana normalnej to błąd, choć kształt zostaje");
    check(moving.size() == 1 && moving[0].error > 1e-3f, "różne wagi kości to błąd");
}

// Kula z osobnymi wierzchołkami każdej ściany (MeshBuilder - same szwy): na ekran nie da się jej uprościć, do cieni tak.
void shapeWithoutSeams() {
    MeshBuilder b;
    b.sphere({0.0f, 0.0f, 0.0f}, 1.0f, 64, 32, {1.0f, 1.0f, 1.0f});
    const MeshData faceted = b.build(), shape = shapeOnly(faceted);
    const std::array ratio{0.1f};
    check(shape.vertices.size() == faceted.vertices.size(), "te same numery wierzchołków");
    check(shape.vertices[shape.indices[5]].position == faceted.vertices[shape.indices[5]].position, "i te same położenia");
    check(std::fabs(totalArea(shape) - totalArea(faceted)) < 1e-3f, "sklejone szwy nie zmieniają kształtu");
    check(simplifyMesh(faceted, ratio).empty() && simplifyMesh(shape, ratio).size() == 1, "sam kształt upraszcza się mimo szwów");
}

// Korona z luźnych kartek: żadna nie może zniknąć ani się zmniejszyć, choć błąd jednej byłby mały.
void cardsStay() {
    const std::array ratio{0.35f, 0.1f};
    check(simplifyMesh(leafCloud(), ratio).empty(), "same kartki - bez uproszczonych wersji");
    MeshData tree = leafCloud();   // kartki + gładka kula jako pień
    const MeshData leaves = tree, trunk = smoothSphere(64, 32);
    const auto base = static_cast<uint32_t>(tree.vertices.size());
    tree.vertices.insert(tree.vertices.end(), trunk.vertices.begin(), trunk.vertices.end());
    for (uint32_t i : trunk.indices) tree.indices.push_back(base + i);
    const auto levels = simplifyMesh(tree, std::array{0.6f});
    check(levels.size() == 1, "pień się upraszcza");
    if (levels.empty()) return;
    const auto leafIndices = std::count_if(levels[0].indices.begin(), levels[0].indices.end(), [&](uint32_t i) { return i < base; });
    check(static_cast<size_t>(leafIndices) == leaves.indices.size(), "a wszystkie kartki zostają");
}

// Zamknięta bryła i ta sama z jednym trójkątem mniej albo odwróconym.
void closedMesh() {
    MeshData sphere = smoothSphere(24, 12);
    check(isClosedMesh(sphere), "kula jest zamknięta mimo szwu tekstury");
    std::swap(sphere.indices[0], sphere.indices[1]);
    check(!isClosedMesh(sphere), "odwrócony trójkąt - ściany niezgodne");
    sphere.indices.erase(sphere.indices.begin(), sphere.indices.begin() + 3);
    check(!isClosedMesh(sphere), "brak trójkąta - dziura");
}

// Kolejność dla pamięci wierzchołków: te same trójkąty (i ich zwrot), mniej chybień niż w kolejności przypadkowej.
void cacheOrder() {
    const MeshData sphere = smoothSphere(64, 32);
    std::vector<uint32_t> shuffled;
    const size_t triangles = sphere.indices.size() / 3;
    for (size_t t = 0; t < triangles; ++t) {
        const size_t from = t * 2503 % triangles;   // 2503 - liczba pierwsza: każdy trójkąt raz
        for (size_t k = 0; k < 3; ++k) shuffled.push_back(sphere.indices[from * 3 + k]);
    }
    const std::vector<uint32_t> ordered = optimizeVertexCache(shuffled, sphere.vertices.size());
    // Trójkąt od najmniejszego numeru - kolejność obiegu bez zmian.
    auto triangleSet = [](const std::vector<uint32_t>& indices) {
        std::multiset<std::array<uint32_t, 3>> set;
        for (size_t t = 0; t < indices.size(); t += 3) {
            std::array<uint32_t, 3> tri{indices[t], indices[t + 1], indices[t + 2]};
            std::rotate(tri.begin(), std::min_element(tri.begin(), tri.end()), tri.end());
            set.insert(tri);
        }
        return set;
    };
    check(triangleSet(ordered) == triangleSet(sphere.indices), "po zmianie kolejności te same trójkąty");
    const float before = vertexCacheMissRatio(shuffled, sphere.vertices.size());
    const float after = vertexCacheMissRatio(ordered, sphere.vertices.size());
    check(before > 2.0f && after < 0.95f, "wierzchołek liczony ok. raz zamiast 2-3 razy");
}

// Wybór wersji siatki: blisko pełna, daleko uproszczona, za kamerą pełna; w kaskadzie słońca liczy się teksel mapy.
void detailChoice() {
    RenderPacket packet;
    packet.indexCount = 900;
    packet.detail.look = {{{900, 300, 0.01f}, {1200, 90, 0.1f}, {}}};
    packet.detail.lookCount = 2;
    packet.detail.shape = {{{1290, 900, 0.0f}, {2190, 60, 0.01f}, {}, {}}};
    packet.detail.shapeCount = 2;
    auto at = [&](float distance, float pixels = 0.5f, DetailUse use = DetailUse::Look) {
        packet.hasBounds = true;
        packet.boundsMin = {-0.5f, -0.5f, -distance - 0.5f};
        packet.boundsMax = {0.5f, 0.5f, -distance + 0.5f};
        Matrix4 proj{};   // kąt 90 stopni: piksel w odległości d ma 2d / 1000
        proj.values[0] = proj.values[5] = 1.0f;
        proj.values[11] = -1.0f;
        return detailRange(packet, use, pixels, proj, 1000.0f, 1000.0f);
    };
    const IndexRange full{0, 900}, middle{900, 300}, coarse{1200, 90};
    check(at(5.0f) == full, "blisko: błąd 1 cm to ponad pół piksela - pełna siatka");
    check(at(12.0f) == middle, "z 12 m pół piksela to 1,15 cm - pierwszy poziom");
    check(at(12.0f, 0.5f, DetailUse::Shape) == IndexRange{2190, 60}, "do cieni - osobne wersje samego kształtu");
    check(at(-20.0f, 0.5f, DetailUse::Shape) == IndexRange{1290, 900}, "kształt bez błędu - zawsze dobry");
    check(at(150.0f) == coarse, "daleko - najprostszy poziom");
    check(at(0.0f) == full && at(-20.0f) == full, "obiekt sięgający za kamerę - pełna siatka");
    check(at(150.0f, 0.0f) == full, "ENGINE_MESH_DETAIL=0 - zawsze pełna");
    packet.detailErrorScale = 20.0f;
    check(at(150.0f) == full, "powiększony obiekt ma powiększony błąd");
    packet.detailErrorScale = 1.0f;
    packet.hasBounds = false;
    Matrix4 ortho{};
    ortho.values[0] = ortho.values[5] = 0.01f;   // kaskada 200 x 200 jednostek
    ortho.values[15] = 1.0f;
    check(detailRange(packet, DetailUse::Look, 0.5f, ortho, 1000.0f, 1000.0f) == full, "bez granic - pełna siatka");
    packet.hasBounds = true;
    check(detailRange(packet, DetailUse::Look, 0.5f, ortho, 1000.0f, 1000.0f) == coarse, "teksel kaskady 20 cm - najprostszy poziom");
}

} // namespace

// Testy poziomów szczegółów siatek (core/mesh_lod).
int main() {
    cardThinning();
    clustering();
    lodChoice();
    simplifiedSphere();
    simplifiedPlane();
    attributesCount();
    shapeWithoutSeams();
    cardsStay();
    closedMesh();
    cacheOrder();
    detailChoice();
    std::printf("mesh_lod_tests: %s (błędów: %d)\n", failures == 0 ? "OK" : "BŁĘDY", failures);
    return failures == 0 ? 0 : 1;
}
