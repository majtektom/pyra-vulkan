// Testy wczytywania plików (3DS, MD2, TGA, DDS) bez okna i GPU: poprawne dane z repo, a potem te same pliki ucięte w
// różnych miejscach i z podmienionymi bajtami. Uszkodzony plik ma dać błąd albo niepełny model - nigdy zepsutą pamięć
// (najwięcej mówi ten test w buildzie z sanitizerem: -DENGINE3D_SANITIZE=address).
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include "core/byte_reader.h"
#include "core/logger.h"
#include "object/model_3ds.h"
#include "object/model_md2.h"
#include "render/texture_asset_loader.h"

using namespace engine3d;

namespace {

int failures = 0;

// Wynik sprawdzenia - przy błędzie wypisuje opis i liczy błędy.
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "[ OK ]" : "[BŁĄD]", what.c_str());
    if (!ok) ++failures;
}

// Zapisuje bajty do pliku tymczasowego i podaje jego ścieżkę funkcji wczytującej; wyjątek z niej to "false".
bool loadBytes(const std::vector<std::uint8_t>& bytes, const std::string& extension,
               const std::function<void(const std::string&)>& load) {
    const auto path = std::filesystem::temp_directory_path() / ("engine3d_asset_loader_tests" + extension);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    bool ok = true;
    try {
        load(path.string());
    } catch (const std::exception&) {
        ok = false;
    }
    std::filesystem::remove(path);
    return ok;
}

// Każdy trójkąt wskazuje istniejące wierzchołki.
bool indicesValid(const MeshData& mesh) {
    for (const std::uint32_t index : mesh.indices) {
        if (index >= mesh.vertices.size()) return false;
    }
    return mesh.indices.size() % 3 == 0;
}

// Wczytuje plik ucięty w wielu miejscach i z losowo podmienionymi bajtami. Liczy się samo dojście do końca.
void damagedFileTest(const std::string& path, const std::string& extension, const std::function<void(const std::string&)>& load) {
    const std::vector<std::uint8_t> bytes = readFileBytes(path);
    for (int i = 0; i < 40; ++i) {
        const std::size_t length = bytes.size() * static_cast<std::size_t>(i) / 40;
        loadBytes({bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(length)}, extension, load);
    }
    std::mt19937 random(1);   // stałe ziarno - ten sam przebieg za każdym razem
    for (int i = 0; i < 60; ++i) {
        std::vector<std::uint8_t> damaged = bytes;
        // Połowa zmian w nagłówku - tam są liczby elementów i przesunięcia.
        for (int k = 0; k < 6; ++k) {
            const std::size_t range = k < 3 ? std::min<std::size_t>(damaged.size(), 128) : damaged.size();
            damaged[random() % range] = static_cast<std::uint8_t>(random());
        }
        loadBytes(damaged, extension, load);
    }
    check(true, "uszkodzone warianty: " + path);
}

// Każdy plik 3DS i MD2 z repo się wczytuje i ma poprawne indeksy.
void repositoryModelsTest() {
    int count = 0, broken = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator("assets/models")) {
        std::string extension = entry.path().extension().string();
        for (char& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        bool ok = true;
        if (extension == ".3ds") {
            const auto model = load3dsModel(entry.path().string());
            ok = model.has_value();
            if (model) for (const Object3ds& object : model->objects) ok = ok && indicesValid(object.mesh);
        } else if (extension == ".md2") {
            ok = indicesValid(loadMd2Model(entry.path().string()).triangles);
        } else {
            continue;
        }
        ++count;
        if (!ok) {
            ++broken;
            std::printf("  nie wczytano: %s\n", entry.path().c_str());
        }
    }
    check(count > 10 && broken == 0, "modele 3DS i MD2 z repo (" + std::to_string(count) + ")");
}

// Model MD2 z jedną klatką: animacja stoi w miejscu, zamiast czytać nieistniejącą klatkę.
void singleFrameMd2Test() {
    Md2ModelData model;
    model.frames.resize(1);
    model.frames[0].vertices = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    model.frames[0].normals.assign(3, {0, 0, 1});
    model.tris = {{{0, 1, 2}, {0, 0, 0}}};
    model.texCoords = {{0, 0}};
    Md2AnimationState state;
    MeshData mesh;
    for (int i = 0; i < 10; ++i) animateMd2(model, state, 0.25f, mesh);
    check(state.currentFrame == 0 && state.nextFrame == 0 && mesh.vertices.size() == 3, "MD2 z jedną klatką");
}

// Pakiet RLE dłuższy niż obraz jest przycinany do jego rozmiaru.
void oversizedRlePacketTest() {
    std::vector<std::uint8_t> tga(18, 0);
    tga[2] = 10;             // RLE
    tga[12] = tga[14] = 2;   // 2 x 2
    tga[16] = 24;
    tga.insert(tga.end(), {0xFF, 1, 2, 3});   // jeden pakiet: 128 powtórzeń piksela
    TextureUploadData texture;
    const bool ok = loadBytes(tga, ".tga", [&](const std::string& path) { texture = TextureAssetLoader::load(path); });
    check(ok && texture.pixelBytes == std::vector<std::uint8_t>({3, 2, 1, 255, 3, 2, 1, 255, 3, 2, 1, 255, 3, 2, 1, 255}),
          "TGA: pakiet RLE dłuższy niż obraz");
}

// Rozmiar DDS z nagłówka, którego iloczyn przepełnia 32 bity, to błąd pliku, a nie za mały bufor.
void hugeDdsTest() {
    std::vector<std::uint8_t> dds(128 + 64, 0);
    const auto put = [&](std::size_t at, std::uint32_t value) { std::memcpy(dds.data() + at, &value, 4); };
    put(0, 0x20534444);    // "DDS "
    put(4, 124);
    put(12, 65536);        // wysokość
    put(16, 65536);        // szerokość
    put(76, 32);
    put(84, 0x31545844);   // "DXT1"
    check(!loadBytes(dds, ".dds", [](const std::string& path) { (void)TextureAssetLoader::load(path); }), "DDS: za duży rozmiar w nagłówku");
}

// Nagłówek DDS z większą liczbą mipmap, niż ma sens dla rozmiaru (Vulkan jej nie przyjmie), i obrazy bez pikseli.
void textureHeaderTest() {
    std::vector<std::uint8_t> dds(128 + 64, 0);
    const auto put = [&](std::size_t at, std::uint32_t value) { std::memcpy(dds.data() + at, &value, 4); };
    put(0, 0x20534444);    // "DDS "
    put(4, 124);
    put(12, 4);            // wysokość
    put(16, 4);            // szerokość
    put(28, 8);            // mipmapy; 4 x 4 ma ich najwyżej 3
    put(76, 32);
    put(84, 0x31545844);   // "DXT1"
    TextureUploadData texture;
    const auto load = [&](const std::string& path) { texture = TextureAssetLoader::load(path); };
    check(loadBytes(dds, ".dds", load) && texture.mipLevels == 3 && texture.copyRegions.size() == 3, "DDS: za dużo mipmap w nagłówku");
    put(16, 0);
    check(!loadBytes(dds, ".dds", load), "DDS o zerowej szerokości");
    std::vector<std::uint8_t> tga(18, 0);
    tga[2] = 2;
    tga[16] = 24;
    check(!loadBytes(tga, ".tga", load), "TGA o zerowym rozmiarze");
}

} // namespace

// Testy wczytywania plików; uruchamiać z katalogu głównego repo (ścieżki assets/).
int main() {
    engine3d::Logger::getInstance().setLevel(engine3d::LogLevel::Critical);   // błędy plików są tu zamierzone
    repositoryModelsTest();
    singleFrameMd2Test();
    oversizedRlePacketTest();
    hugeDdsTest();
    textureHeaderTest();
    damagedFileTest("assets/models/3ds/drzewko5.3DS", ".3ds", [](const std::string& path) { (void)load3dsModel(path); });
    damagedFileTest("assets/models/md2/pocisk.md2", ".md2", [](const std::string& path) { (void)loadMd2Model(path); });
    std::printf("asset_loader_tests: błędów %d\n", failures);
    return failures == 0 ? 0 : 1;
}
