// Tekstury terenu: 8 warstw z regułami (silnik: object/terrain/terrain_layers.h) - trawa, łąka, ściółka,
// plaża, ścieżka z wioski do obozu, bruk na placu, skały na stromiznach, śnieg na szczytach.
#include "app/rpg_app.h"

#include <cmath>

#include "core/noise.h"
#include "object/terrain/terrain.h"
#include "object/terrain/terrain_layers.h"

namespace rpg {

using namespace engine3d;

namespace {
// Odległość punktu od odcinka ab w płaszczyźnie XZ (ścieżka z wioski do obozu).
float distanceToSegment(float x, float z, const Vec3& a, const Vec3& b) {
    const float abx = b.x - a.x, abz = b.z - a.z;
    const float len2 = abx * abx + abz * abz;
    const float t = len2 > 0.0f ? std::clamp(((x - a.x) * abx + (z - a.z) * abz) / len2, 0.0f, 1.0f) : 0.0f;
    const float px = a.x + abx * t - x, pz = a.z + abz * t - z;
    return std::sqrt(px * px + pz * pz);
}

// Plama 0..1 z szumu: próg `edge` decyduje, ile terenu pokryje (wyżej = mniej), `soft` - miękkość brzegu.
float patches(const ValueNoise& n, float x, float z, float scale, float edge, float soft) {
    return smoothstep(edge, edge + soft, n.fbm(x / scale, z / scale, 4));
}
} // namespace

// Warstwy od spodu: późniejsza przykrywa wcześniejsze w miarę swojej wagi. Maski ścieżki i placu mają
// większą rozdzielczość (2048 na całą wyspę = ok. 10 jednostek na piksel), reszta wystarczy 1024.
void RpgApp::applyTerrainTextures() {
    if (!terrain_ || !terrainComponent_) return;
    const Vec3 village = world_.village, camp = world_.camp;
    const float water = waterLevel_;
    const ValueNoise noise{7};
    const ValueNoise noise2{19};

    std::vector<TerrainLayerRule> layers = {
        // 0. Podkład: soczysta trawa.
        {"assets/textures/trawa.dds", 0, {}},
        // 1. Łąka: duże plamy jaśniejszej, wypłowiałej trawy.
        {"assets/textures/grass.dds", 1024, [=](const TerrainSample& s) { return patches(noise, s.x, s.z, 420.0f, 0.05f, 0.35f) * 0.85f; }},
        // 2. Ściółka leśna: ciemne plamy w pasie lasu wzdłuż drogi i w dolinach.
        {"assets/textures/oldfores.dds", 1024, [=](const TerrainSample& s) {
             const float d = distanceToSegment(s.x, s.z, village, camp);
             const float band = 1.0f - smoothstep(150.0f, 230.0f, d);
             return patches(noise2, s.x, s.z, 160.0f, 0.0f, 0.3f) * std::max(band, 0.35f);
         }},
        // 3. Plaża: przy wodzie, z poszarpanym brzegiem.
        {"assets/textures/piasek.dds", 1024, [=](const TerrainSample& s) {
             const float h = s.height + noise.fbm(s.x / 90.0f, s.z / 90.0f, 3) * 6.0f;
             return 1.0f - smoothstep(water + 6.0f, water + 18.0f, h);
         }},
        // 4. Ziemia i żwir: ścieżka wioska-obóz (lekko kręta), udeptany plac obozu, ścieżki wokół domów.
        {"assets/textures/piasek.bmp", 2048, [=](const TerrainSample& s) {
             const float wobble = noise.fbm(s.x / 70.0f, s.z / 70.0f, 3) * 9.0f;
             const float path = 1.0f - smoothstep(9.0f, 17.0f, distanceToSegment(s.x, s.z, village, camp) + wobble);
             const float campGround = 1.0f - smoothstep(40.0f, 60.0f, distanceXZ({s.x, 0.0f, s.z}, camp) + wobble * 1.5f);
             const float villageRing = (1.0f - smoothstep(55.0f, 70.0f, distanceXZ({s.x, 0.0f, s.z}, village) + wobble)) *
                                       patches(noise2, s.x, s.z, 25.0f, -0.1f, 0.3f);
             return std::max({path, campGround, villageRing});
         }},
        // 5. Bruk: plac wioski przy studni.
        {"assets/teren/wyspa/5_pavement.bmp", 2048, [=](const TerrainSample& s) {
             return 1.0f - smoothstep(18.0f, 26.0f, distanceXZ({s.x, 0.0f, s.z}, village));
         }},
        // 6. Skała: strome zbocza (też tam, gdzie ścieżka - stromizna wygrywa).
        {"assets/teren/wyspa/3_rock_y.bmp", 1024, [=](const TerrainSample& s) {
             return smoothstep(0.32f, 0.55f, s.slope + noise2.fbm(s.x / 60.0f, s.z / 60.0f, 2) * 0.08f);
         }},
        // 7. Śnieg: najwyższe szczyty, ale nie na urwiskach (śnieg się nie trzyma).
        {"assets/textures/snieg.bmp", 1024, [=](const TerrainSample& s) {
             const float h = s.height + noise.fbm(s.x / 150.0f, s.z / 150.0f, 3) * 40.0f;
             return smoothstep(640.0f, 720.0f, h) * (1.0f - smoothstep(0.6f, 0.9f, s.slope));
         }},
    };
    applyTerrainLayers(engine_, *terrainComponent_, *terrain_, layers, "rpg_terrain_layers");
}

} // namespace rpg
