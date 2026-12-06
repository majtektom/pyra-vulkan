// Gęsty las 08_game - modele roślin jak w 11_rpg (app_vegetation.cpp), rozmieszczenie kępami z szumu.
#include "forest.h"

#include <array>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/engine.h"
#include "core/logger.h"
#include "core/math.h"
#include "core/noise.h"
#include "object/impostor.h"
#include "object/static_model.h"
#include "object/terrain/terrain.h"
#include "scene/scene.h"

namespace game08 {

using namespace engine3d;

namespace {

// Model rośliny z docelową wysokością w świecie (postacie mapy mają ok. 10 jednostek).
struct Plant {
    StaticModel model;
    float height = 1.0f;
};

Plant plant(Engine& engine, const std::string& path, float height) {
    return {loadStaticModel(engine, path), height};
}

// Poziomy szczegółów (odległości w jednostkach świata, drzewa mają 20-40 j. wysokości). Z bliska pełny model,
// dalej coraz mniej (powiększonych) kartek liści i coraz grubsze grupowanie wierzchołków pnia - drobne gałązki
// znikają. GAME08_LOD=0 - bez poziomów (porównania; to samo dla całego silnika: ENGINE_LOD=0).
bool lodsEnabled() {
    const char* v = std::getenv("GAME08_LOD");
    return !(v && v[0] == '0');
}

// Poziomy szczegółów drzewa: od 70, 180 i 450 m coraz mniej kartek liści (keepCards), ale większych (maxCardScale -
// korona nie prześwituje), i coraz grubsze grupowanie wierzchołków.
std::vector<StaticModelLodLevel> treeLods() {
    return {
        {.distance = 70.0f, .mesh = {.keepCards = 0.5f, .seed = 11}, .clusterCellOfHeight = 0.01f},
        {.distance = 180.0f, .mesh = {.keepCards = 0.25f, .maxCardScale = 1.8f, .seed = 11}, .clusterCellOfHeight = 0.025f},
        {.distance = 450.0f, .mesh = {.keepCards = 0.1f, .maxCardScale = 2.5f, .seed = 11}, .clusterCellOfHeight = 0.05f},
    };
}

// Krzewy: dwa uproszczone poziomy, od 600 m krzew znika (hide) - z daleka i tak go nie widać.
std::vector<StaticModelLodLevel> bushLods() {
    return {
        {.distance = 60.0f, .mesh = {.keepCards = 0.5f, .minCardsToThin = 100, .seed = 5}, .clusterCellOfHeight = 0.03f},
        {.distance = 180.0f, .mesh = {.keepCards = 0.25f, .maxCardScale = 1.8f, .minCardsToThin = 100, .seed = 5},
         .clusterCellOfHeight = 0.06f},
        {.distance = 600.0f, .hide = true},
    };
}

// Trawa: 18 trójkątów, więc tylko granica widoczności - dalej kępy i tak mają poniżej piksela.
std::vector<StaticModelLodLevel> grassLods() { return {{.distance = 500.0f, .hide = true}}; }

// Impostory drzew (object/impostor.h): od tej odległości drzewo to 7 prostokątów z wypieczonym obrazem modelu
// zamiast setek kartek liści. GAME08_IMPOSTOR=<odległość> - inna granica, 0 - bez impostorów (porównania).
float impostorDistance() {
    const char* v = std::getenv("GAME08_IMPOSTOR");
    return v ? static_cast<float>(std::atof(v)) : 300.0f;
}

// Drzewa jak w 11_rpg (dąb glTF i drzewka 3DS), trochę wyższe - na tej mapie postacie są większe.
std::vector<Plant> loadTrees(Engine& engine) {
    std::vector<Plant> trees;
    trees.push_back(plant(engine, "assets/models/gLTF/oaktree.gltf", 32.0f));
    trees.push_back(plant(engine, "assets/models/3ds/drzewko.3DS", 26.0f));
    trees.push_back(plant(engine, "assets/models/3ds/drzewko1.3DS", 29.0f));
    trees.push_back(plant(engine, "assets/models/3ds/drzewko2.3DS", 23.0f));
    trees.push_back(plant(engine, "assets/models/3ds/drzewko5.3DS", 25.0f));
    if (lodsEnabled()) {
        const float impostorFrom = impostorDistance();
        for (Plant& t : trees) {
            addStaticModelLods(engine, t.model, treeLods());
            if (impostorFrom > 0.0f) addStaticModelImpostor(engine, t.model, {.distance = impostorFrom});
        }
    }
    return trees;
}

// Krzewy: krzaczek 3DS i rośliny z plants.gltf (plik bez tekstur - barwione jak w 11_rpg). Palmę (#11) pomijamy.
std::vector<Plant> loadBushes(Engine& engine) {
    std::vector<Plant> bushes;
    bushes.push_back(plant(engine, "assets/models/3ds/krzaczek.3DS", 8.0f));
    if (lodsEnabled()) addStaticModelLods(engine, bushes.back().model, bushLods());
    const std::array<float, 4> bush{0.55f, 1.05f, 0.45f, 1.0f}, tropical{0.7f, 1.3f, 0.55f, 1.0f};
    const std::array<float, 4> flower{1.15f, 0.8f, 1.35f, 1.0f}, thistle{0.85f, 1.05f, 0.8f, 1.0f};
    std::vector<StaticModel> pieces = loadStaticModelGltfPieces(engine, "assets/models/gLTF/plants.gltf");
    // Poziomy przed barwieniem - barwiona kopia dzieli siatki (i ich poziomy) z oryginałem.
    if (lodsEnabled())
        for (size_t i = 0; i < pieces.size() && i < 11; ++i) addStaticModelLods(engine, pieces[i], bushLods());
    for (size_t i = 0; i < pieces.size() && i < 11; ++i) {
        const bool isBush = i == 1 || i == 2 || i == 4 || i == 5;
        const auto& tint = i == 3 ? flower : (i == 10 ? thistle : (isBush ? bush : tropical));
        bushes.push_back({tintStaticModel(engine, pieces[i], tint, "g08"), isBush ? 6.0f : (i == 3 ? 3.0f : 4.5f)});
    }
    return bushes;
}

// Roślina na ziemi: skala z wysokości modelu, środek podstawy modelu dokładnie w punkcie `ground`
// (początek układu pliku 3DS bywa daleko od obiektu - przesuwamy o obrócony i przeskalowany środek podstawy).
bool spawnPlant(Scene& scene, const Plant& p, const std::string& name, const Vec3& ground, float yaw, float size,
                bool shadows) {
    if (!p.model.valid() || p.model.height() <= 0.0001f) return false;
    const float s = p.height * size / p.model.height();
    const Vec3 c = rotateY(p.model.baseCenter() * s, yaw);
    return spawnStaticModel(scene, p.model, name, ground - c, {0.0f, yaw, 0.0f}, {s, s, s}, shadows) != nullptr;
}

} // namespace

ForestSettings forestSettingsFromEnv() {
    ForestSettings s;
    if (const char* v = std::getenv("GAME08_FOREST_ALL"); v && v[0] == '1') {
        s.wholeTerrain = true;
        s.trees = s.wholeTerrainTrees;
        s.bushes = s.wholeTerrainBushes;
        s.grass = s.wholeTerrainGrass;
        s.treeClump = 0.05f;
    }
    if (const char* v = std::getenv("GAME08_FOREST")) {
        const float k = std::max(0.0f, static_cast<float>(std::atof(v)));
        s.trees = static_cast<int>(static_cast<float>(s.trees) * k);
        s.bushes = static_cast<int>(static_cast<float>(s.bushes) * k);
        s.grass = static_cast<int>(static_cast<float>(s.grass) * k);
    }
    return s;
}

int spawnForest(Engine& engine, Scene& scene, const Terrain& terrain, const ForestSettings& settings) {
    const float half = terrain.worldSizeXZ() * 0.5f - 2.0f;   // połowa boku terenu (z marginesem)
    if (settings.wholeTerrain) LOG_INFO("Las na całym terenie: {:.0f} x {:.0f} jednostek", 2.0f * half, 2.0f * half);
    if (settings.trees + settings.bushes + settings.grass <= 0) return 0;
    const std::vector<Plant> trees = loadTrees(engine);
    const std::vector<Plant> bushes = loadBushes(engine);
    Plant grass = plant(engine, "assets/models/3ds/trawa.3DS", 2.4f);
    if (lodsEnabled()) addStaticModelLods(engine, grass.model, grassLods());

    // Stałe ziarno - ten sam las przy każdym uruchomieniu (porównania wydajności, zrzuty).
    uint32_t rng = 0x5EED1234u;
    auto rnd = [&rng]() {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<float>(rng >> 8) / static_cast<float>(1u << 24);
    };
    const ValueNoise density{7};

    // Losowy punkt obszaru, przyjęty z prawdopodobieństwem "gęstości lasu" w tym miejscu: szum > próg = kępa lasu,
    // brzeg kępy rzadszy (smoothstep). Odrzucany nad wodą, na stromym zboczu i na placu przy początku układu i przy kamerze startowej.
    auto spot = [&](float minDensity, Vec3& out) {
        for (int attempt = 0; attempt < 64; ++attempt) {
            float x = 0.0f, z = 0.0f;
            if (settings.wholeTerrain) {   // równomiernie na kwadracie terenu
                x = (rnd() * 2.0f - 1.0f) * half;
                z = (rnd() * 2.0f - 1.0f) * half;
            } else {                       // równomiernie w kole (sqrt - bez zagęszczenia przy środku)
                const float a = rnd() * 6.2831853f, r = std::sqrt(rnd()) * settings.radius;
                x = settings.centerX + std::cos(a) * r;
                z = settings.centerZ + std::sin(a) * r;
            }
            if (x * x + z * z < settings.clearRadius * settings.clearRadius) continue;
            const float cx = x - settings.cameraX, cz = z - settings.cameraZ;
            if (cx * cx + cz * cz < settings.cameraClear * settings.cameraClear) continue;
            const float d = smoothstep(minDensity, minDensity + 0.25f, density.fbm(x / 260.0f, z / 260.0f, 3));
            if (rnd() > d) continue;
            const float y = terrain.getHeight(x, z);
            if (y < settings.waterLevel + 3.0f || terrain.getNormal(x, z).y < 0.8f) continue;
            out = {x, y, z};
            return true;
        }
        return false;
    };

    int planted = 0;
    Vec3 p;
    // Drzewa tylko w kępach, krzewy też na ich skraju, trawa prawie wszędzie (polany).
    for (int i = 0; i < settings.trees; ++i) {
        if (!spot(settings.treeClump, p)) continue;
        const Plant& m = trees[static_cast<size_t>(rnd() * static_cast<float>(trees.size())) % trees.size()];
        planted += spawnPlant(scene, m, "forest_t" + std::to_string(i), p, rnd() * 6.28f, 0.75f + rnd() * 0.5f, true);
    }
    for (int i = 0; i < settings.bushes; ++i) {
        if (!spot(-0.2f, p)) continue;
        const Plant& m = bushes[static_cast<size_t>(rnd() * static_cast<float>(bushes.size())) % bushes.size()];
        planted += spawnPlant(scene, m, "forest_b" + std::to_string(i), p, rnd() * 6.28f, 0.7f + rnd() * 0.6f, true);
    }
    // Trawa nie rzuca cieni (tysiące małych kęp - drogie cienie, prawie niewidoczne), jak w 11_rpg.
    for (int i = 0; i < settings.grass; ++i) {
        if (!spot(-0.6f, p)) continue;
        planted += spawnPlant(scene, grass, "forest_g" + std::to_string(i), p, rnd() * 6.28f, 0.7f + rnd() * 0.7f, false);
    }
    LOG_INFO("Las: {} roślin (drzewa {}, krzewy {}, trawa {} - zamówione)", planted, settings.trees, settings.bushes,
             settings.grass);
    return planted;
}

} // namespace game08
