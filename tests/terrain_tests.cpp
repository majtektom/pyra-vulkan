// Testy terenu bez okna i GPU: obraz mapy wysokości, granice kawałków drzewa czwórkowego, generatory, warstwy z JSON.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include <unistd.h>

#include "core/logger.h"
#include "object/terrain/terrain.h"
#include "object/terrain/terrain_heightmap_generator.h"

using namespace engine3d;

namespace {

int failures = 0;
std::filesystem::path directory;   // katalog plików tymczasowych testu

// Wynik sprawdzenia - przy błędzie wypisuje opis i liczy błędy.
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "[ OK ]" : "[BŁĄD]", what);
    if (!ok) ++failures;
}

// Zapisuje obraz TGA (24 bity, szary skos) i zwraca jego ścieżkę.
std::string writeImage(const char* name, int width, int height) {
    std::vector<uint8_t> tga(18, 0);
    tga[2] = 2;
    tga[12] = static_cast<uint8_t>(width & 255), tga[13] = static_cast<uint8_t>(width >> 8);
    tga[14] = static_cast<uint8_t>(height & 255), tga[15] = static_cast<uint8_t>(height >> 8);
    tga[16] = 24;
    for (int i = 0; i < width * height; ++i) tga.insert(tga.end(), 3, static_cast<uint8_t>((i % width + i / width) & 255));
    const auto path = directory / name;
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(tga.data()), static_cast<std::streamsize>(tga.size()));
    return path.string();
}

// Obraz, który nie jest kwadratem, jest odrzucany, a wcześniejszy teren zostaje cały.
void imageShapeTest() {
    Terrain terrain;
    check(terrain.loadFromImage(writeImage("kwadrat.tga", 128, 128), 2.0f, 1.0f), "kwadratowa mapa wysokości");
    const float before = terrain.getHeight(10.0f, 10.0f);
    check(!terrain.loadFromImage(writeImage("szeroka.tga", 128, 64), 2.0f, 1.0f), "mapa 128 x 64 odrzucona");
    check(terrain.getHeightmapSize() == 128 && terrain.getHeight(10.0f, 10.0f) == before, "odrzucona mapa nie psuje terenu");
}

// Pudełko węzła obejmuje cały jego kawałek: dzieci leżą w rodzicu i razem go wypełniają, a korzeń to cały teren.
void nodeBoundsTest() {
    Terrain terrain;
    if (!terrain.loadFromImage(writeImage("granice.tga", 128, 128), 2.0f, 1.0f) || !terrain.root()) return check(false, "teren do testu granic");
    bool filled = true;
    int parents = 0;
    const std::function<void(const Terrain::Node&)> visit = [&](const Terrain::Node& node) {
        if (!node.children[0]) return;
        ++parents;
        Vec3 lo{1e9f, 0, 1e9f}, hi{-1e9f, 0, -1e9f};
        for (const auto& child : node.children) {
            const Vec3 a = child->boundsMin(), b = child->boundsMax();
            lo = {std::min(lo.x, a.x), 0, std::min(lo.z, a.z)};
            hi = {std::max(hi.x, b.x), 0, std::max(hi.z, b.z)};
            visit(*child);
        }
        const Vec3 min = node.boundsMin(), max = node.boundsMax();
        filled = filled && lo.x == min.x && lo.z == min.z && hi.x == max.x && hi.z == max.z;
    };
    visit(*terrain.root());
    check(parents > 0 && filled, "granice dzieci wypełniają węzeł");
    const float size = terrain.worldSizeXZ();
    check(terrain.root()->boundsMin().x == 0.0f && terrain.root()->boundsMax().x == size && terrain.root()->boundsMax().z == size,
          "granice korzenia to cały teren");
}

// Generatory dla rozmiarów, które nie są potęgą dwójki, i dla najmniejszych.
void generatorsTest() {
    bool ok = true;
    for (const int size : {1, 2, 100, 256, 257}) {
        std::vector<float> heights;
        int result = 0;
        TerrainHeightmapGenerator::generatePlasma(size, 1.0f, heights, result);
        ok = ok && result == size && heights.size() == static_cast<size_t>(size) * static_cast<size_t>(size);
        ok = ok && (size < 100 || *std::max_element(heights.begin(), heights.end()) > *std::min_element(heights.begin(), heights.end()));
        TerrainHeightmapGenerator::generateFault(size, 4, 50, 2, 2, 0.5f, heights, result);
        ok = ok && result == size;
    }
    check(ok, "generatory: rozmiary 1, 2, 100, 256 i 257");
}

// Warstwa bez maski ma pustą ścieżkę maski, a warstwa bez tekstury jest pomijana.
void jsonLayersTest() {
    writeImage("mapa.tga", 64, 64);
    const auto path = directory / "terrain.json";
    std::ofstream(path) << R"({"heightMap": "mapa.tga", "layers": [
        {"texture": "trawa.bmp"}, {"mask": "m.tga", "texture": "skala.bmp"}, {"mask": "m.tga"}]})";
    Terrain terrain;
    const bool ok = terrain.loadFromJson(path.string());
    check(ok && terrain.layers.size() == 2 && terrain.layers[0].maskPath.empty() && terrain.layers[1].maskPath.ends_with("m.tga"),
          "warstwy z JSON: podkład bez maski");
}

} // namespace

// Testy terenu; kod wyjścia != 0 przy błędzie.
int main() {
    Logger::getInstance().setLevel(LogLevel::Critical);   // odrzucony obraz jest tu zamierzony
    directory = std::filesystem::temp_directory_path() / ("engine3d_terrain_tests_" + std::to_string(getpid()));
    std::filesystem::create_directories(directory);
    imageShapeTest();
    nodeBoundsTest();
    generatorsTest();
    jsonLayersTest();
    std::filesystem::remove_all(directory);
    std::printf("terrain_tests: błędów %d\n", failures);
    return failures == 0 ? 0 : 1;
}
