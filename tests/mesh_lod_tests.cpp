// Testy upraszczania siatek (core/mesh_lod.h): przerzedzanie kartek liści i grupowanie wierzchołków.
#include "core/mesh_builder.h"
#include "scene/mesh_component.h"
#include "core/mesh_lod.h"

#include <cmath>
#include <cstdio>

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

} // namespace

// Testy poziomów szczegółów siatek (core/mesh_lod).
int main() {
    cardThinning();
    clustering();
    lodChoice();
    std::printf("mesh_lod_tests: %s (błędów: %d)\n", failures == 0 ? "OK" : "BŁĘDY", failures);
    return failures == 0 ? 0 : 1;
}
