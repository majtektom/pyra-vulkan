#pragma once
/**
 * collision.h - faza wąska wykrywania zderzeń: czy dwa kształty się przenikają, gdzie i jak głęboko.
 *
 * Każda funkcja wypełnia Manifold: normalną (jednostkową, od ciała A do ciała B) i do 4 punktów kontaktu
 * z głębokością przenikania. Rozwiązywaniem (impulsy, tarcie) zajmuje się PhysicsWorld.
 *
 * Pary kształtów:
 *   kula-kula, kula-kapsuła, kapsuła-kapsuła - najbliższe punkty odcinków i dwie kule w tych punktach,
 *   kula-pudło, kapsuła-pudło               - najbliższy punkt pudła (zaciśnięcie w układzie pudła),
 *   pudło-pudło                              - SAT: 15 osi rozdzielających, punkty z obcinania ścian,
 *   kula/kapsuła/pudło-siatka trójkątów      - każdy trójkąt z drzewa osobno (najbliższy punkt trójkąta, SAT 13 osi),
 *   dowolny kształt-teren                    - teren jako pole wysokości: kule kapsuły / narożniki pudła vs. płaszczyzna styczna.
 *
 * Rzut kształtu (castShape): kształt przesuwany o wektor - gdzie pierwszy raz dotknie drugiego kształtu.
 * Bryły wypukłe (też trójkąty siatki i części kształtów złożonych): rzut postępowy z odległością GJK -
 * dokładny i szybki. Teren (funkcja wysokości): próbki co pół grubości kształtu + bisekcja.
 */
#include <functional>

#include "physics/physics_types.h"

namespace engine3d::physics {

struct ContactPoint {
    Vec3 position{};   // punkt kontaktu w świecie (mniej więcej w połowie przenikania)
    float depth = 0.0f;
};

struct Manifold {
    BodyId a = kInvalidBody;
    BodyId b = kInvalidBody;
    Vec3 normal{0.0f, 1.0f, 0.0f};   // od A do B
    ContactPoint points[4];
    int count = 0;
    void add(const Vec3& p, float depth);   // do 4 punktów - przy nadmiarze zostają najgłębsze
};

// Kształt postawiony w świecie (pozycja i orientacja ciała).
struct ShapeInstance {
    const Shape* shape = nullptr;
    Vec3 position{};
    Quaternion orientation{0.0f, 0.0f, 0.0f, 1.0f};
};

// Teren: wysokość w punkcie XZ (np. Terrain::getHeight). Normalna liczona z różnic wysokości.
using HeightFunction = std::function<float(float, float)>;

// Zderzenie dwóch kształtów; false = brak przenikania. Normalna od a do b.
// margin > 0: kontakty spekulacyjne - także kształty oddalone o mniej niż margin dają punkty, z ujemną
// głębokością (minus odstęp). Solver pozwala im się zbliżyć dokładnie o ten odstęp w jednym kroku, więc
// kontakt istnieje, zanim ciała się dotkną (stos skrzyń nie "podskakuje" przy każdym nowym styku).
bool collideShapes(const ShapeInstance& a, const ShapeInstance& b, Manifold& out, float margin = 0.0f);
// Kształt wypukły a z siatką trójkątów (ShapeType::Mesh): kontakty pogrupowane wg normalnej - skrzynia w
// rowku dotyka dwóch zboczy naraz, każde zbocze to osobny manifold (jedna normalna na manifold). Do maxOut
// grup; zwraca ich liczbę. Normalna od a do siatki.
int collideMesh(const ShapeInstance& a, const ShapeInstance& mesh, Manifold* out, int maxOut, float margin = 0.0f);
// Zderzenie kształtu z terenem; normalna od kształtu w głąb terenu (czyli w dół zbocza). margin - jak wyżej.
bool collideTerrain(const ShapeInstance& a, const HeightFunction& height, Manifold& out, float margin = 0.0f);
// Normalna terenu (w górę) z różnic wysokości w odległości e.
Vec3 terrainNormal(const HeightFunction& height, float x, float z, float e = 0.5f);

// Wynik rzutu kształtu: ułamek drogi (0..1) do pierwszego styku, normalna powierzchni trafionej (zwrócona
// w stronę przesuwanego kształtu) i punkt styku. startOverlap - kształty przenikały się już na starcie.
struct CastResult {
    float fraction = 1.0f;
    Vec3 normal{0.0f, 1.0f, 0.0f};
    Vec3 point{};
    bool startOverlap = false;
};

// Kształt a przesuwany o motion, b nieruchomy. false = droga wolna.
bool castShape(const ShapeInstance& a, const Vec3& motion, const ShapeInstance& b, CastResult& out);
bool castShapeTerrain(const ShapeInstance& a, const Vec3& motion, const HeightFunction& height, CastResult& out);

// Promień origin + t * dir (dir jednostkowy) z kształtem: pierwsze trafienie t <= maxT i normalna powierzchni.
// Promień zaczynający się wewnątrz bryły trafia w t = 0.
bool rayShape(const ShapeInstance& s, const Vec3& origin, const Vec3& dir, float maxT, float& t, Vec3& normal);
// Wszystkie grupy kontaktów pary (kształty złożone - każda część osobno, siatka - grupy normalnych);
// zwraca ich liczbę (<= maxOut). Pary zwykłych kształtów - jedna grupa, jak collideShapes.
int collideMulti(const ShapeInstance& a, const ShapeInstance& b, Manifold* out, int maxOut, float margin = 0.0f);
int collideTerrainMulti(const ShapeInstance& a, const HeightFunction& height, Manifold* out, int maxOut, float margin = 0.0f);

// Prostopadłościan otaczający kształt w osiach świata (AABB).
void shapeAabb(const ShapeInstance& s, Vec3& lo, Vec3& hi);
// Najmniejsza "grubość" kształtu (promień kuli/kapsuły, najkrótsza połówka pudła) - ciało szybsze niż to
// na krok symulacji może przeskoczyć przez cienką ścianę (stąd CCD w PhysicsWorld).
float shapeThickness(const Shape& s);

// Najbliższy punkt odcinka [p, q] do punktu x (pomocnicze, używane też w testach).
Vec3 closestPointOnSegment(const Vec3& p, const Vec3& q, const Vec3& x);

} // namespace engine3d::physics
