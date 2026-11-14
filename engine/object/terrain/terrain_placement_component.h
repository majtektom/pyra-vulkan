#pragma once
#include <cstdint>
#include "core/component.h"

namespace engine3d {

/**
 * @brief Komponent ECS odpowiadający za automatyczne przyklejanie obiektu do wysokości terenu (Terrain Placement).
 */
class TerrainPlacementComponent : public Component {
public:
    TerrainPlacementComponent() : Component("TerrainPlacement") {}
    explicit TerrainPlacementComponent(float offset) : Component("TerrainPlacement"), yOffset(offset) {}

    float yOffset = 0.0f;

    // Ostatnio użyta pozycja XZ - system nie liczy wysokości terenu ponownie, gdy obiekt się nie przesunął.
    float placedX = 0.0f;
    float placedZ = 0.0f;
    uint64_t placedVersion = 0;
    bool placed = false;
};

} // namespace engine3d
