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
 *   pudło-pudło                              - SAT: 15 osi rozdzielających, punkty = wierzchołki wewnątrz drugiego,
 *   dowolny kształt-teren                    - teren jako pole wysokości: kule kapsuły / narożniki pudła vs. płaszczyzna styczna.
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
bool collideShapes(const ShapeInstance& a, const ShapeInstance& b, Manifold& out);
// Zderzenie kształtu z terenem; normalna od kształtu w głąb terenu (czyli w dół zbocza).
bool collideTerrain(const ShapeInstance& a, const HeightFunction& height, Manifold& out);
// Normalna terenu (w górę) z różnic wysokości w odległości e.
Vec3 terrainNormal(const HeightFunction& height, float x, float z, float e = 0.5f);

// Najbliższy punkt odcinka [p, q] do punktu x (pomocnicze, używane też w testach).
Vec3 closestPointOnSegment(const Vec3& p, const Vec3& q, const Vec3& x);

} // namespace engine3d::physics
