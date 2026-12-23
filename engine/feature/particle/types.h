#pragma once

#include <array>
#include "core/math.h"

namespace engine3d::particles {

// Parametr cząsteczki, który zmienia zdarzenie (ParticleEvent).
enum class EventType { Size, Mass, LifeTime, Color, Position, Velocity };

// Zakresy losowania: każda cząsteczka dostaje własną wartość między min a max.
struct ValueRange {
    float min = 0.0f;
    float max = 0.0f;
};
struct IntRange {
    int min = 0;
    int max = 0;
};
struct Vec3Range {
    Vec3 min{};
    Vec3 max{};
};
using ParticleColor = std::array<float, 4>;   // RGBA 0..1 (alfa ~ siła świecenia przy mieszaniu addytywnym)
struct ColorRange {
    ParticleColor min{1, 1, 1, 1};
    ParticleColor max{1, 1, 1, 1};
};

} // namespace engine3d::particles
