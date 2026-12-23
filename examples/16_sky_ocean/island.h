#pragma once

#include <memory>

namespace engine3d {
class Engine;
class Scene;
class Terrain;
}

// Wyspa z zatoką: strome góry wokół wody, żeby było co odbijać. Wszystko z szumu, bez plików map.
namespace ocean_demo {

inline constexpr float kWaterLevel = 60.0f;   // poziom wody na starcie; dno leży na ok. 0-15 m
inline constexpr float kBayX = 0.0f;          // środek zatoki (świat, XZ)
inline constexpr float kBayZ = 300.0f;

// Buduje mapę wysokości, siatkę, warstwy tekstur (trawa, piasek, skała) i encję terenu na scenie.
std::shared_ptr<engine3d::Terrain> createIsland(engine3d::Engine& engine, engine3d::Scene& scene);

}  // namespace ocean_demo
