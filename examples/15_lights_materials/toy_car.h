#pragma once

/**
 * toy_car - obracający się samochodzik ToyCar (glTF, Khronos) w przykładzie 15_lights_materials.
 *
 * Model ma wiele ciekawych materiałów naraz: lakierowaną karoserię (KHR_materials_clearcoat), szyby ze
 * szkła (KHR_materials_transmission + ior), tkaninę z meszkiem (KHR_materials_sheen), chrom i gumę.
 * Obraca się powoli, więc odblaski świateł wędrują po lakierze i szybach.
 */
#include <vector>

#include "core/math.h"

namespace engine3d {
class Engine;
class Entity;
class Scene;
}

class ToyCar {
public:
    // Wczytuje ToyCar.glb (każdy prymityw = encja z materiałem PBR) i stawia go w `center` (na ziemi).
    void build(engine3d::Engine& engine, engine3d::Scene* scene, const engine3d::Vec3& center);
    // Obrót auta: kąt liczony wprost z czasu pokazu (stopnie).
    void update(float time);

private:
    std::vector<engine3d::Entity*> parts_;   // prymitywy auta - obracają się razem
};
