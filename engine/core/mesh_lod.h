#pragma once
/**
 * mesh_lod.h - uproszczone wersje siatki (LOD - "level of detail", poziom szczegółów) dla obiektów w oddali.
 *
 * Daleki obiekt zajmuje na ekranie kilkadziesiąt pikseli, a karta i tak liczy każdy jego trójkąt (dwa razy:
 * w G-Bufferze i w mapach cieni). Drzewo z 18 000 trójkątów na 100 m to strata - wystarczy kilka tysięcy.
 *
 * buildMeshLod dzieli siatkę na spójne kawałki (trójkąty połączone wspólnymi wierzchołkami) i upraszcza je
 * na dwa sposoby:
 *  - małe kawałki (kartki liści, źdźbła - do cardMaxTriangles trójkątów): zostaje tylko część z nich
 *    (keepCards), a pozostałe są powiększone wokół swojego środka o 1/sqrt(keepCards) - korona zasłania tyle
 *    samo nieba, ale z mniejszej liczby większych liści. Tak upraszcza się roślinność w grach (kartek nie da się
 *    "zlać" w mniej trójkątów - każda jest osobnym płatkiem z teksturą liścia).
 *  - duże kawałki (pień, gałęzie, bryły): grupowanie wierzchołków w siatce sześcianów o boku clusterCell -
 *    wszystkie wierzchołki w jednej komórce stają się jednym, trójkąty, które się przy tym zwinęły w odcinek albo
 *    punkt, znikają. Kawałek mniejszy niż komórka (cienka gałązka) znika cały.
 *
 * Wybór kartek jest powtarzalny (szum z numeru kawałka i ziarna), więc kolejne poziomy z tym samym ziarnem
 * zostawiają podzbiory tych samych liści. Wynik: zwykła MeshData do MeshManager::loadMesh.
 */
#include <cstdint>

#include "core/types.h"

namespace engine3d {

struct MeshLodSettings {
    float keepCards = 0.3f;            // ułamek zostawionych małych kawałków (1 = wszystkie, bez powiększania)
    uint32_t cardMaxTriangles = 8;     // kawałek z najwyżej tyloma trójkątami to "kartka"
    float maxCardScale = 3.0f;         // górna granica powiększenia kartki
    // Siatka z mniejszą liczbą kartek zostaje bez przerzedzania: kilkaset dużych kartek (np. liście dębu glTF)
    // kosztuje mało, a po powiększeniu wyglądałyby jak płaskie talerze.
    uint32_t minCardsToThin = 300;
    float clusterCell = 0.0f;          // bok komórki grupowania dużych kawałków (jednostki siatki); 0 - bez zmian
    // true: w komórce osobno wierzchołki o normalnych w różnych "ósemkach" kierunku - dwie strony cienkiej ściany
    // się nie zlewają, ale też cienka gałąź (normalne dookoła) nie zwinie się w odcinek i nie zniknie.
    bool keepNormalSides = false;
    uint32_t seed = 1;                 // ziarno wyboru kartek
};

// Statystyka do logu: ile trójkątów było i zostało.
struct MeshLodStats {
    uint32_t trianglesBefore = 0;
    uint32_t trianglesAfter = 0;
    uint32_t cards = 0;                // liczba małych kawałków w siatce
    uint32_t cardsKept = 0;
};

[[nodiscard]] MeshData buildMeshLod(const MeshData& mesh, const MeshLodSettings& settings, MeshLodStats* stats = nullptr);

} // namespace engine3d
