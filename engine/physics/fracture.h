#pragma once
/**
 * fracture.h - rozpad bryły na odłamki metodą komórek Voronoi.
 *
 * Wewnątrz bryły losujemy punkty-zarodki (część skupiona przy miejscu uderzenia - tam odłamki są drobne, dalej
 * duże). Komórka Voronoi zarodka to wszystkie punkty bryły, którym ten zarodek jest najbliższy: zaczynamy od całej
 * bryły (pudło albo otoczka wypukła) i obcinamy ją płaszczyzną dwusieczną z każdym innym zarodkiem
 * ("połowa drogi między mną a sąsiadem"). Bryła wypukła obcięta płaszczyzną dalej jest wypukła, więc każdy odłamek
 * to otoczka wypukła (`ConvexHull`) - zwykły kształt fizyki, który toczy się i leży jak kamień. Komórki razem
 * wypełniają bryłę bez szczelin i nakładania.
 *
 * Obcinanie płaszczyzną: każdą ścianę (wielokąt) przycinamy jak w Sutherlandzie-Hodgmanie, a punkty przecięcia
 * krawędzi z płaszczyzną tworzą nową ścianę - "przekrój" (wierzchołki ułożone kątem wokół ich środka).
 *
 *   FractureSettings fs;  fs.pieces = 14;
 *   const auto pieces = fractureBody(world, id, punktUderzenia, fs);   // ciało znika, powstają odłamki
 *   for (const FracturedBody& p : pieces) dodajModel(p.body, *p.piece.hull, p.piece.outerFace);
 *
 * Masa odłamka = masa bryły * jego objętość / objętość bryły; prędkość - prędkość punktu bryły (ruch i obrót)
 * plus rozrzut od miejsca uderzenia. Koszt: ok. 0,4 ms na pudło dzielone na 14 odłamków -
 * rozbicie kilkunastu brył w jednej klatce to już kilka ms.
 */
#include <cstdint>
#include <memory>
#include <vector>

#include "physics/physics_types.h"

namespace engine3d::physics {

class ConvexHull;
class PhysicsWorld;

struct FractureSettings {
    int pieces = 12;              // liczba zarodków (odłamków może być mniej - pomijamy okruchy)
    float impactFraction = 0.6f;  // część zarodków skupiona przy miejscu uderzenia (reszta - równo w całej bryle)
    float impactRadius = 0.35f;   // promień skupienia jako część największego wymiaru bryły
    float minVolumeFraction = 0.002f;   // odłamki mniejsze niż ta część bryły pomijamy (okruchy nic nie wnoszą)
    float burstSpeed = 2.0f;      // [m/s] rozrzut odłamków od miejsca uderzenia (słabnie z odległością)
    uint32_t seed = 1;            // ziarno losowania zarodków (ten sam = ten sam podział)
};

// Odłamek w układzie bryły źródłowej (jej środek masy = 0, bez obrotu).
struct FracturePiece {
    std::shared_ptr<const ConvexHull> hull;   // wierzchołki względem środka masy odłamka
    Vec3 center{};                            // środek masy odłamka w układzie bryły
    float volume = 0.0f;
    // Dla każdej ściany otoczki: true - ściana z powierzchni bryły, false - przełom (gra rysuje go innym kolorem).
    std::vector<bool> outerFace;
};

// Podział kształtu na komórki Voronoi. Obsługiwane: pudło i otoczka wypukła (inne - pusta lista).
// localImpact - miejsce uderzenia w układzie kształtu.
[[nodiscard]] std::vector<FracturePiece> voronoiFracture(const Shape& shape, const Vec3& localImpact,
                                                         const FractureSettings& settings);

struct FracturedBody {
    BodyId body = kInvalidBody;
    FracturePiece piece;
};

// Rozbija ciało dynamiczne: usuwa je ze świata i tworzy odłamki (ta sama warstwa, tarcie, sprężystość), które
// dziedziczą jego ruch. Zwraca utworzone ciała (pusta lista - kształt nieobsługiwany, ciało zostaje).
std::vector<FracturedBody> fractureBody(PhysicsWorld& world, BodyId id, const Vec3& worldImpact,
                                        const FractureSettings& settings);

} // namespace engine3d::physics
