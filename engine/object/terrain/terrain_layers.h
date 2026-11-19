#pragma once

#include <functional>
#include <string>
#include <vector>

namespace engine3d {

class Engine;
class Terrain;
class TerrainComponent;

// Punkt terenu, dla którego reguła warstwy liczy wagę: pozycja świata, wysokość i nachylenie (tangens kąta:
// 0 = płasko, 1 = 45 stopni).
struct TerrainSample {
    float x = 0.0f, z = 0.0f;
    float height = 0.0f;
    float slope = 0.0f;
};

// Warstwa terenu: tekstura i reguła "ile tej warstwy w punkcie" (0..1). Warstwy nakładają się po kolei
// (późniejsza przykrywa wcześniejsze w miarę swojej wagi); warstwa 0 to podkład - jej reguła jest pomijana.
// maskSize: rozdzielczość maski na cały teren - drobne kształty (ścieżki, plac) potrzebują większej.
struct TerrainLayerRule {
    std::string texture;
    int maskSize = 1024;
    std::function<float(const TerrainSample&)> weight;
};

/**
 * @brief Maski warstw terenu liczone w programie zamiast z plików (proceduralny "splatting").
 *
 * Gra opisuje warstwy regułami - np. skała tam, gdzie stromo, piasek przy wodzie, śnieg na szczytach,
 * ścieżka wzdłuż drogi - a funkcja liczy maski (równolegle, JobSystem), wysyła je jako tekstury i podmienia
 * warstwy komponentu terenu. Shader terenu się nie zmienia: dalej miesza warstwy według masek.
 *
 *   applyTerrainLayers(engine, *terrainComponent, *terrain, {
 *       {"assets/textures/trawa.dds", 1024, {}},                                         // podkład
 *       {"assets/teren/wyspa/3_rock_y.bmp", 1024, [](auto& s) { return smoothstep(0.35f, 0.6f, s.slope); }},
 *   }, "moj_teren");
 */
void applyTerrainLayers(Engine& engine, TerrainComponent& component, const Terrain& terrain,
                        const std::vector<TerrainLayerRule>& layers, const std::string& name);

} // namespace engine3d
