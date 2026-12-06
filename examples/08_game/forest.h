#pragma once
/**
 * forest.h - gęsty las na mapie 08_game: drzewa, krzewy i trawa z tych samych modeli co 11_rpg.
 *
 * Las rośnie kępami (szum wartości - w środku kępy gęsto, między kępami polany), tylko na lądzie nad wodą i na
 * łagodnych zboczach, z dala od placu z obiektami mapy. Każda roślina to zwykła encja z modelem statycznym
 * (spawnStaticModel) - scena jest więc też testem wydajności: tysiące paczek do rysowania i cieni.
 *
 * Rośliny mają poziomy szczegółów (addStaticModelLods): w oddali mniej kartek liści i prostszy pień,
 * krzewy i trawa daleko znikają. GAME08_LOD=0 - zawsze pełne modele (porównania).
 *
 * GAME08_FOREST=<mnożnik> zmienia liczbę roślin (1 - domyślnie, 0 - bez lasu, 2 - dwa razy więcej).
 */
#include <memory>

namespace engine3d {
class Engine;
class Scene;
class Terrain;
} // namespace engine3d

namespace game08 {

struct ForestSettings {
    int trees = 3000;
    int bushes = 2500;
    int grass = 8000;
    float centerX = 350.0f, centerZ = 350.0f;   // środek obszaru lasu (przed kamerą startową)
    float radius = 1100.0f;                     // promień obszaru
    float clearRadius = 130.0f;                 // wolny plac wokół początku układu (obiekty mapy)
    float cameraX = -110.0f, cameraZ = -110.0f; // kamera startowa - wokół niej też wolno (widok na plac)
    float cameraClear = 70.0f;
    float waterLevel = 20.0f;                   // poniżej (+ zapas) nic nie rośnie
    // GAME08_FOREST_ALL=1: las na CAŁYM terenie (kwadrat terenu zamiast koła wokół centerX/Z) - do testów
    // odrzucania obiektów (komórki, kaskady cieni, zasłanianie - ENGINE_OCCLUSION=1). Teren demo.map ma ok. 20 km
    // boku: zwykła gęstość dałaby 1,5 mln roślin, więc liczby są stałe (wholeTerrain* razy GAME08_FOREST), a kępy
    // drzew rzadsze i przez to gęste w środku.
    bool wholeTerrain = false;
    int wholeTerrainTrees = 60000;
    int wholeTerrainBushes = 30000;
    int wholeTerrainGrass = 60000;
    float treeClump = -0.05f;                   // próg szumu kęp drzew (większy = mniej kęp, a w nich gęściej)
};

// Wczytuje modele roślin i sadzi las w scenie. Zwraca liczbę posadzonych roślin.
int spawnForest(engine3d::Engine& engine, engine3d::Scene& scene, const engine3d::Terrain& terrain,
                const ForestSettings& settings);

// Ustawienia z GAME08_FOREST (mnożnik liczby roślin) i GAME08_FOREST_ALL (las na całym terenie).
ForestSettings forestSettingsFromEnv();

} // namespace game08
