#pragma once
/**
 * mesh_simplify.h - uproszczone wersje gęstej siatki, których NIE WIDAĆ: każda zna swój błąd (o ile jej powierzchnia
 * odbiega od oryginału), więc renderer bierze ją dopiero wtedy, gdy ten błąd jest mniejszy niż pół piksela.
 *
 * Postać z pliku glTF ma 100 000 trójkątów. Z kilku metrów to ma sens, ale z 40 m trójkąty są mniejsze od piksela, a karta
 * liczy je wszystkie - w G-Bufferze i w każdej z 4 kaskad cieni osobno.
 *
 * Czym to się różni od mesh_lod.h: tam poziomy są "na oko" (rzadsze liście, zgrubne bryły, odległości podaje gra), tu
 * kształt jest zachowany z podanym błędem i nic nie trzeba ustawiać. Wszystkie poziomy korzystają z TYCH SAMYCH
 * wierzchołków - różni je tylko lista indeksów - więc działają też dla postaci z kośćmi.
 *
 * Metoda: zwijanie krawędzi z kwadrykami błędu (Garland, Heckbert 1997). Każdy wierzchołek pamięta sumę kwadratów
 * odległości od płaszczyzn swoich trójkątów (kwadryka - symetryczna macierz 4 x 4). Zwinięcie krawędzi A-B przesuwa
 * wszystkie trójkąty z A do B, a kwadryka A policzona w punkcie B mówi, o ile popsuje to kształt. Zwijamy od
 * najtańszych: płaskie miejsca znikają pierwsze, ostre krawędzie zostają.
 *
 * Sam kształt nie wystarcza: na płaskim materiale może zmieniać się normalna albo tekstura, a wierzchołki mogą iść za
 * różnymi kośćmi. Dlatego każdy wierzchołek ma też kwadryki atrybutów (Hoppe 1999): w trójkącie normalna, UV i ruch
 * kości zmieniają się liniowo, a kwadryka mówi, jak daleko od tej liniowej zmiany leży wartość po zwinięciu.
 */
#include <cstdint>
#include <span>
#include <vector>

#include "core/math.h"
#include "core/types.h"

namespace engine3d {

struct SimplifiedLevel {
    std::vector<uint32_t> indices;   // trójkąty na wierzchołkach oryginalnej siatki
    // Największa różnica od oryginału [jednostki siatki] - renderer porównuje ją z rozmiarem piksela. Kształt (też po
    // ruchu kości), przesunięcie tekstury i zmiana oświetlenia z normalnych.
    float error = 0.0f;
};

// Coraz prostsze wersje siatki - poziom k ma ok. ratios[k] trójkątów oryginału. Poziom, którego nie dało się wyraźnie
// uprościć (siatka z luźnych trójkątów, same szwy tekstury), jest pominięty - wynik bywa krótszy niż `ratios`.
// `boneMotion` (postać z kośćmi, puste - siatka sztywna): dla każdego wierzchołka, dokąd ciągną go jego kości [jednostki
// siatki] - byle różne kości ciągnęły w różne strony; zwinięcie wierzchołków o różnych wagach ma wtedy swój koszt.
[[nodiscard]] std::vector<SimplifiedLevel> simplifyMesh(const MeshData& mesh, std::span<const float> ratios,
                                                        std::span<const Vec3> boneMotion = {});

// Ta sama siatka sprowadzona do kształtu: bez normalnych i UV, a wierzchołki w tym samym miejscu są jednym (pierwszym z nich).
// Mapa cieni zapisuje samą głębokość, więc szwy tekstury i ostre krawędzie nic w niej nie znaczą - a simplifyMesh musi
// je w zwykłej siatce omijać. Indeksy wskazują te same wierzchołki co w oryginale.
[[nodiscard]] MeshData shapeOnly(const MeshData& mesh);

// Czy siatka jest zamkniętą bryłą o zgodnie ustawionych ścianach: każda krawędź trójkąta ma sąsiada biegnącego w drugą
// stronę. Tylnych ścian takiej bryły nigdy nie widać z zewnątrz - nie trzeba ich rysować, nawet gdy materiał jest dwustronny.
[[nodiscard]] bool isClosedMesh(const MeshData& mesh);

// Ta sama lista trójkątów w kolejności dobrej dla pamięci wierzchołków karty (algorytm Tipsify, Sander i in. 2007).
// Karta pamięta kilkadziesiąt ostatnio policzonych wierzchołków - gdy kolejne trójkąty ze sobą sąsiadują, każdy
// wierzchołek liczy raz zamiast kilku razy. Obraz jest ten sam.
[[nodiscard]] std::vector<uint32_t> optimizeVertexCache(std::span<const uint32_t> indices, size_t vertexCount);

// Ile wierzchołków karta liczy na trójkąt przy pamięci na `cacheSize` ostatnich (FIFO): 3 - najgorzej, ok. 0,6 - bardzo dobrze.
[[nodiscard]] float vertexCacheMissRatio(std::span<const uint32_t> indices, size_t vertexCount, uint32_t cacheSize = 32);

}  // namespace engine3d
