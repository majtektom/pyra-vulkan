#pragma once

#include <memory>
#include <string>

namespace engine3d {

class Engine;
class Scene;
class Terrain;
class TerrainComponent;

/**
 * @brief Teren z pliku terrain.json jako gotowa encja sceny.
 *
 * Robi wszystko, czego potrzebuje teselowany teren z warstwami: wczytuje heightmapę i warstwy
 * (Terrain::loadFromJson), buduje siatkę, wysyła ją na GPU, tworzy materiał "terrain", ładuje tekstury
 * warstw z maskami oraz heightmapę jako teksturę (teselacja w shaderze), i dodaje encję z TerrainComponent.
 * Gdy pliku nie da się wczytać - teren z szumu plazmowego, żeby gra dalej działała.
 *
 * Scena musi mieć systemy terenu (TerrainSystem, TerrainPlacementSystem) - addTerrainSystems.
 * Nazwy tekstur i materiału zaczynają się od `name`, więc kilka terenów nie koliduje.
 * Wysokość w grze: terrain->getHeight(x, z); zasięg świata: worldOffset() i worldSizeXZ().
 */
// outComponent (opcjonalnie): komponent terenu, np. do podmiany warstw przez applyTerrainLayers.
std::shared_ptr<Terrain> spawnTerrainFromJson(Engine& engine, Scene& scene, const std::string& path,
                                              const std::string& name = "terrain", TerrainComponent** outComponent = nullptr);

// To samo dla terenu zbudowanego w programie (setHeightmap/generate... + setScale + buildMesh): siatka na GPU, materiał,
// mapa wysokości dla teselacji i encja. Tekstury: warstwy terenu albo potem applyTerrainLayers.
void spawnTerrain(Engine& engine, Scene& scene, const std::shared_ptr<Terrain>& terrain, const std::string& name = "terrain",
                  TerrainComponent** outComponent = nullptr);

// Systemy ECS terenu: siatka LOD + materiał (TerrainSystem) i przyklejanie obiektów do terenu (TerrainPlacementSystem).
void addTerrainSystems(Engine& engine, Scene& scene);

// Ścieżka do terrain.json z pliku mapy (sekcja "terrain": {"enabled": true, "path": ...}); pusta = mapa bez terenu.
std::string mapTerrainPath(const std::string& mapPath);

} // namespace engine3d
