#include "object/model_3ds.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include "core/byte_reader.h"
#include "core/logger.h"
#include "core/math.h"

namespace engine3d {

namespace {

// Numery chunków, które czytamy. Format ma ich setki - każdy inny przeskakujemy po jego długości.
enum ChunkId : std::uint16_t {
    kMainChunk = 0x4D4D,          // cały plik
    kVersion = 0x0002,
    kEditor = 0x3D3D,             // dane sceny: materiały i obiekty
    kColorFloat = 0x0010,         // kolor: 3 x float
    kColorFloatLinear = 0x0013,
    kColorByte = 0x0011,          // kolor: 3 bajty
    kColorByteLinear = 0x0012,
    kPercentInt = 0x0030,         // procent: liczba 16-bitowa 0..100
    kPercentFloat = 0x0031,       // procent: float
    kMaterial = 0xAFFF,
    kMaterialName = 0xA000,
    kMaterialAmbient = 0xA010,
    kMaterialDiffuse = 0xA020,
    kMaterialSpecular = 0xA030,
    kMaterialTransparency = 0xA050,
    kMaterialTwoSided = 0xA081,
    kMaterialTexture = 0xA200,
    kMaterialOpacityMap = 0xA210,
    kMapFile = 0xA300,
    kObject = 0x4000,
    kObjectMesh = 0x4100,
    kObjectVertices = 0x4110,
    kObjectFaces = 0x4120,
    kObjectFaceMaterial = 0x4130,
    kObjectUv = 0x4140,
};

struct Chunk {
    std::uint16_t id = 0;
    ByteReader body;
};

// Następny chunk: nagłówek to 2 bajty numeru i 4 bajty długości (razem z nagłówkiem), potem treść. std::nullopt - koniec
// poziomu. Długość wykraczająca poza rodzica (ucięty plik) jest przycinana do tego, co naprawdę jest.
std::optional<Chunk> nextChunk(ByteReader& parent) {
    constexpr std::uint32_t kHeaderSize = 6;
    if (parent.remaining() < kHeaderSize) return std::nullopt;
    const auto id = parent.read<std::uint16_t>();
    const auto length = parent.read<std::uint32_t>();
    if (length < kHeaderSize) return std::nullopt;   // bez tego pętla stałaby w miejscu
    return Chunk{id, parent.take(std::min<std::size_t>(length - kHeaderSize, parent.remaining()))};
}

// Kolor materiału leży w chunku potomnym: 3 bajty 0..255 albo 3 liczby float 0..1.
void readColor(ByteReader body, std::array<float, 4>& color) {
    std::optional<Chunk> value = nextChunk(body);
    if (!value) return;
    if (value->id == kColorByte || value->id == kColorByteLinear) {
        for (int i = 0; i < 3; ++i) color[i] = static_cast<float>(value->body.read<std::uint8_t>()) / 255.0f;
    } else if (value->id == kColorFloat || value->id == kColorFloatLinear) {
        for (int i = 0; i < 3; ++i) color[i] = value->body.read<float>();
    }
}

// Przezroczystość w pliku: 0% - pełny kolor. W silniku odwrotnie: 1 - nieprzezroczysty.
void readTransparency(ByteReader body, float& transparency) {
    std::optional<Chunk> value = nextChunk(body);
    if (!value) return;
    if (value->id == kPercentInt) transparency = 1.0f - static_cast<float>(value->body.read<std::uint16_t>()) / 100.0f;
    else if (value->id == kPercentFloat) transparency = 1.0f - value->body.read<float>();
}

// Nazwa pliku z chunka mapy (tekstury albo przezroczystości).
void readMapFile(ByteReader body, std::string& file) {
    while (std::optional<Chunk> chunk = nextChunk(body)) {
        if (chunk->id == kMapFile) file = chunk->body.readCString();
    }
}

// Materiał: nazwa, kolory, przezroczystość, pliki map.
Material3ds readMaterial(ByteReader body) {
    Material3ds material;
    while (std::optional<Chunk> chunk = nextChunk(body)) {
        switch (chunk->id) {
        case kMaterialName:         material.name = chunk->body.readCString(); break;
        case kMaterialAmbient:      readColor(chunk->body, material.ambientColor); break;
        case kMaterialDiffuse:      readColor(chunk->body, material.diffuseColor); break;
        case kMaterialSpecular:     readColor(chunk->body, material.specularColor); break;
        case kMaterialTransparency: readTransparency(chunk->body, material.transparency); break;
        case kMaterialTwoSided:     material.twoSided = true; break;
        case kMaterialTexture:      readMapFile(chunk->body, material.textureFile); break;
        case kMaterialOpacityMap:   readMapFile(chunk->body, material.opacityMapPath); break;
        default: break;
        }
    }
    return material;
}

// Obiekt w trakcie czytania: materiał jest w pliku podany nazwą, numer ustalamy po wczytaniu wszystkich materiałów.
struct ParsedObject {
    Object3ds object;
    std::vector<std::string> materialNames;
};

// Lista wierzchołków: liczba i po 3 float. 3DS ma oś Z w górę - (x, y, z) z pliku staje się (x, z, -y)
// (silnik: Y w górę, układ zostaje prawoskrętny).
void readVertices(ByteReader body, MeshData& mesh) {
    const auto count = body.read<std::uint16_t>();
    const auto positions = body.readArray<std::array<float, 3>>(count);
    mesh.vertices.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto& p = positions[i];
        mesh.vertices[i].position = {p[0], p[2], -p[1]};
        mesh.vertices[i].color = {1.0f, 1.0f, 1.0f};
    }
}

// Lista ścian: liczba, potem na trójkąt 3 numery wierzchołków i flagi (pomijamy). Za nią, w tym samym chunku, leżą
// chunki potomne z materiałami ścian.
void readFaces(ByteReader body, ParsedObject& parsed) {
    const auto count = body.read<std::uint16_t>();
    const auto faces = body.readArray<std::array<std::uint16_t, 4>>(count);
    parsed.object.mesh.indices.reserve(static_cast<std::size_t>(count) * 3);
    for (const auto& face : faces) {
        for (int corner = 0; corner < 3; ++corner) parsed.object.mesh.indices.push_back(face[corner]);
    }
    while (std::optional<Chunk> chunk = nextChunk(body)) {
        if (chunk->id == kObjectFaceMaterial) parsed.materialNames.push_back(chunk->body.readCString());
    }
}

// Siatka obiektu. UV odkładamy do końca: chunk UV może leżeć przed wierzchołkami, a ich liczba nie musi się zgadzać.
void readMesh(ByteReader body, ParsedObject& parsed) {
    std::vector<std::array<float, 2>> uvs;
    MeshData& mesh = parsed.object.mesh;
    while (std::optional<Chunk> chunk = nextChunk(body)) {
        switch (chunk->id) {
        case kObjectVertices: readVertices(chunk->body, mesh); break;
        case kObjectFaces:    readFaces(chunk->body, parsed); break;
        case kObjectUv: {
            const auto count = chunk->body.read<std::uint16_t>();
            uvs = chunk->body.readArray<std::array<float, 2>>(count);
            break;
        }
        default: break;
        }
    }
    const std::size_t uvCount = std::min(uvs.size(), mesh.vertices.size());
    for (std::size_t i = 0; i < uvCount; ++i) mesh.vertices[i].texCoord = {uvs[i][0], 1.0f - uvs[i][1]};
}

// Obiekt sceny: nazwa, a za nią siatka (albo światło/kamera - te zostają bez siatki).
ParsedObject readObject(ByteReader body) {
    ParsedObject parsed;
    parsed.object.name = body.readCString();
    while (std::optional<Chunk> chunk = nextChunk(body)) {
        if (chunk->id == kObjectMesh) readMesh(chunk->body, parsed);
    }
    return parsed;
}

// Usuwa trójkąty wskazujące nieistniejące wierzchołki - karta czytałaby spoza bufora.
void dropInvalidTriangles(MeshData& mesh) {
    std::vector<std::uint32_t> valid;
    valid.reserve(mesh.indices.size());
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const auto corner = mesh.indices.begin() + static_cast<std::ptrdiff_t>(i);
        if (std::all_of(corner, corner + 3, [&](std::uint32_t v) { return v < mesh.vertices.size(); }))
            valid.insert(valid.end(), corner, corner + 3);
    }
    mesh.indices = std::move(valid);
}

// Gładkie normalne: wierzchołek dostaje sumę normalnych swoich trójkątów. Iloczyn wektorowy krawędzi ma długość
// podwojonego pola, więc większe trójkąty ważą więcej.
void computeNormals(MeshData& mesh) {
    const auto position = [&](std::uint32_t v) {
        const auto& p = mesh.vertices[v].position;
        return Vec3{p[0], p[1], p[2]};
    };
    std::vector<Vec3> sums(mesh.vertices.size());
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const Vec3 a = position(mesh.indices[i]);
        const Vec3 n = cross(position(mesh.indices[i + 1]) - a, position(mesh.indices[i + 2]) - a);
        for (std::size_t corner = 0; corner < 3; ++corner) {
            Vec3& sum = sums[mesh.indices[i + corner]];
            sum = sum + n;
        }
    }
    for (std::size_t v = 0; v < sums.size(); ++v) {
        const Vec3 n = normalize(sums[v]);
        mesh.vertices[v].normal = {n.x, n.y, n.z};
    }
}

// Pliki tekstur. Stare modele 3DS często wskazują plik, który dziś ma inną końcówkę (DREWNO.BMP -> drewno.dds) albo leży
// we wspólnym katalogu tekstur (assets/textures obok assets/models/3ds). Szukamy po kolei:
//   katalog modelu: nazwa z pliku, małymi literami, ta sama nazwa z innymi końcówkami;
//   ../../textures/ względem modelu: to samo.
void resolveTexturePaths(Model3ds& model, const std::string& modelPath) {
    const std::size_t slash = modelPath.find_last_of("/\\");
    const std::string dir = slash != std::string::npos ? modelPath.substr(0, slash + 1) : "./";
    const auto isFile = [](const std::string& path) {
        std::error_code ignored;
        return std::filesystem::is_regular_file(path, ignored);
    };
    const auto findTexture = [&](const std::string& file) -> std::string {
        std::string lower = file;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const std::string stem = lower.substr(0, lower.find_last_of('.'));   // bez kropki - cała nazwa
        for (const std::string& base : {dir, dir + "../../textures/"}) {
            for (const std::string& name : {file, lower}) {
                if (isFile(base + name)) return base + name;
            }
            for (const char* extension : {".dds", ".bmp", ".tga", ".png", ".jpg"}) {
                if (isFile(base + stem + extension)) return base + stem + extension;
            }
        }
        return {};
    };

    for (Material3ds& material : model.materials) {
        if (material.textureFile.empty()) continue;
        material.texturePath = findTexture(material.textureFile);
        if (material.texturePath.empty()) LOG_WARN("3DS {}: brak tekstury {}", modelPath, material.textureFile);
        if (!material.opacityMapPath.empty()) {
            const std::string path = dir + material.opacityMapPath;
            material.opacityMapPath = isFile(path) ? path : std::string{};
        }
    }
}

// Scena z pliku: chunk główny -> chunk edytora -> materiały i obiekty.
Model3ds parseModel(ByteReader file, const std::string& path) {
    const std::optional<Chunk> root = nextChunk(file);
    if (!root || root->id != kMainChunk) throw std::runtime_error("to nie jest plik 3DS");

    Model3ds model;
    std::vector<ParsedObject> parsedObjects;
    ByteReader main = root->body;
    while (std::optional<Chunk> chunk = nextChunk(main)) {
        if (chunk->id == kVersion) {
            const auto version = chunk->body.read<std::uint32_t>();
            if (version > 3) LOG_WARN("[Model3ds] {}: wersja pliku {} (znamy 3) - może wczytać się niepoprawnie", path, version);
        } else if (chunk->id == kEditor) {
            while (std::optional<Chunk> item = nextChunk(chunk->body)) {
                if (item->id == kMaterial) model.materials.push_back(readMaterial(item->body));
                else if (item->id == kObject) parsedObjects.push_back(readObject(item->body));
            }
        }
    }

    for (ParsedObject& parsed : parsedObjects) {
        // Obiekt z kilkoma materiałami dostaje ostatni znany - jedna siatka ma w silniku jeden materiał.
        for (const std::string& name : parsed.materialNames) {
            for (std::size_t i = 0; i < model.materials.size(); ++i) {
                if (model.materials[i].name == name) parsed.object.materialIndex = static_cast<int>(i);
            }
        }
        dropInvalidTriangles(parsed.object.mesh);
        computeNormals(parsed.object.mesh);
        model.objects.push_back(std::move(parsed.object));
    }
    return model;
}

// Czy plik tekstury ma kanał alfa - z samego nagłówka, bez wczytywania obrazu (DDS: flagi formatu i rodzaj kompresji,
// TGA: 32 bity na piksel). Model z alfą (liście) dostaje materiał z przezroczystością.
bool textureHasAlpha(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    std::string extension = path.substr(path.find_last_of('.') + 1);
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::array<std::uint8_t, 128> header{};
    file.read(reinterpret_cast<char*>(header.data()), header.size());
    ByteReader reader{std::span<const std::uint8_t>(header).first(static_cast<std::size_t>(file.gcount()))};

    if (extension == "dds") {
        constexpr std::uint32_t kMagic = 0x20534444;   // "DDS "
        constexpr std::uint32_t kAlphaPixels = 1, kFourCC = 4;
        constexpr std::uint32_t kDxt3 = 0x33545844, kDxt5 = 0x35545844;
        if (reader.size() < header.size() || reader.read<std::uint32_t>() != kMagic) return false;
        reader.seek(80);   // opis formatu pikseli: flagi, a zaraz za nimi kod kompresji
        const auto flags = reader.read<std::uint32_t>();
        const auto fourCC = reader.read<std::uint32_t>();
        return (flags & kAlphaPixels) != 0 || ((flags & kFourCC) != 0 && (fourCC == kDxt3 || fourCC == kDxt5));
    }
    if (extension == "tga") {
        if (reader.size() < 18) return false;
        const bool trueColor = header[1] == 0 && (header[2] == 2 || header[2] == 10);
        return trueColor && header[16] == 32;
    }
    return false;
}

} // namespace

// Format 3DS to drzewo "chunków": każdy ma numer, długość i treść - dane albo kolejne chunki. Dzięki długości program
// może przeskoczyć chunki, których nie zna, więc stary program czyta pliki z nowszego.
std::optional<Model3ds> load3dsModel(const std::string& path) {
    try {
        const std::vector<std::uint8_t> bytes = readFileBytes(path);
        Model3ds model = parseModel(ByteReader(bytes), path);
        resolveTexturePaths(model, path);
        return model;
    } catch (const std::exception& e) {
        LOG_ERROR("[Model3ds] {}: {}", path, e.what());
        return std::nullopt;
    }
}

// Tekstura z alfą albo mapa przezroczystości - mieszanie i obie strony widoczne; inaczej zwykły materiał nieprzezroczysty.
Material materialFrom3ds(const Material3ds& source) {
    const bool usesAlpha = source.transparency < 0.99f || !source.opacityMapPath.empty() || textureHasAlpha(source.texturePath);
    Material material;
    material.name = source.name;
    material.shaderProgram = "default";
    material.depthTest = true;
    material.blendMode = usesAlpha ? BlendMode::Alpha : BlendMode::Disabled;
    material.depthWrite = !usesAlpha;
    material.cullMode = (usesAlpha || source.twoSided) ? CullMode::Disabled : CullMode::Back;
    return material;
}

} // namespace engine3d
