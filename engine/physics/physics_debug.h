#pragma once
/**
 * physics_debug.h - debuger fizyki: stan świata fizyki zamieniony na kolorowe odcinki 3D.
 *
 * Fizyka "nie widzi" modeli gry - ma swoje uproszczone kształty (kula, kapsuła, pudło), kontakty i przeguby.
 * Debuger rysuje właśnie je, więc widać rozjazd między modelem a kolizją, punkty styku, wyspy, uśpione ciała...
 *
 *   std::vector<DebugLine> lines;
 *   buildDebugLines(physics, options, lines);
 *   drawDebugLines3D(gui, camera, w, h, lines);     // feature/gui/debug_lines_overlay.h - linie na ekranie
 *
 * Kolory kształtów:
 *   zielony - ciało dynamiczne w ruchu,   niebieski - uśpione,   żółty - kinematyczne,   szary - statyczne,
 *   (colorByIsland: każda wyspa ma własny kolor, uśpione są przyciemnione).
 * Kontakty: czerwony krzyżyk w punkcie, pomarańczowa normalna (od A do B), dłuższa przy większym impulsie.
 * Przeguby: fioletowe odcinki środek A -> punkt przegubu -> środek B. AABB: turkusowe. Prędkości: białe.
 */
#include <array>
#include <vector>

#include "physics/physics_world.h"

namespace engine3d::physics {

struct DebugLine {
    Vec3 a{}, b{};
    std::array<float, 4> color{1.0f, 1.0f, 1.0f, 1.0f};
};

struct DebugDrawOptions {
    bool shapes = true;
    bool contacts = true;
    bool joints = true;
    bool aabbs = false;
    bool velocities = false;
    bool colorByIsland = false;
    bool terrainGrid = false;      // siatka terenu wokół terrainCenter (teren to tylko funkcja wysokości)
    Vec3 terrainCenter{};
    float terrainRadius = 20.0f;
    float terrainStep = 2.0f;
    float maxDistance = 1e9f;      // ciała dalej od terrainCenter (np. kamery) pomijamy - mniej linii
};

class Vehicle;
// Pojazd na promieniach: promień zawieszenia każdego koła (zielony - styk z ziemią, czerwony - w powietrzu),
// normalna podłoża i okrąg koła w miejscu, w którym jest rysowane.
void addVehicleLines(const PhysicsWorld& world, const Vehicle& vehicle, std::vector<DebugLine>& out);

void buildDebugLines(const PhysicsWorld& world, const DebugDrawOptions& options, std::vector<DebugLine>& out);

// Krawędzie jednego kształtu (np. podgląd kształtu przed postawieniem).
void addShapeLines(const Shape& shape, const Vec3& position, const Quaternion& orientation,
                   const std::array<float, 4>& color, std::vector<DebugLine>& out);

} // namespace engine3d::physics
