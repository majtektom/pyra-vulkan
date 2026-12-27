#include "object/gltf/model_gltf.h"
#include "core/math.h"
#include "core/logger.h"
#include "render/renderer.h"
#include "render/mesh_manager.h"
#include "render/material_manager.h"
#include "core/asset_registry.h"
#include "scene/scene.h"
#include "core/entity.h"
#include "scene/mesh_component.h"
#include "platform/image_loader.h"
#include "render/vulkan_util.h"
#include <algorithm>
#include <cmath>


// Obrazy (tekstury w plikach glTF) dekoduje SDL3_image - tiny_gltf bez wbudowanego stb_image.
#define TINYGLTF_NO_STB_IMAGE
#define TINYGLTF_NO_STB_IMAGE_WRITE
#define TINYGLTF_NO_EXTERNAL_IMAGE
#define TINYGLTF_IMPLEMENTATION

#include <cstring>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>
#include "object/gltf/tiny_gltf.h"

namespace engine3d {
namespace {

// Dekoder obrazów dla tiny_gltf: bajty pliku (PNG/JPG z glTF) -> SDL3_image -> RGBA 8 bitów na kanał.
bool loadGltfImage(tinygltf::Image* image, const int, std::string* err, std::string*, int, int,
                   const unsigned char* bytes, int size, void*) {
    try {
        ImageRgba decoded = decodeImageRgba(bytes, static_cast<size_t>(size), "obraz glTF");
        image->width = static_cast<int>(decoded.width);
        image->height = static_cast<int>(decoded.height);
        image->component = 4;
        image->bits = 8;
        image->pixel_type = TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE;
        image->image = std::move(decoded.pixels);
        return true;
    } catch (const std::exception& e) {
        if (err) *err += std::string(e.what()) + "\n";
        return false;
    }
}

// Dane akcesora glTF po sprawdzeniu zakresów: skąd czytać, co ile bajtów i jakiego typu są liczby.
struct AccessorView {
    const uint8_t* data = nullptr;   // nullptr - akcesora nie ma
    size_t count = 0;                // liczba elementów (np. wierzchołków)
    size_t stride = 0;               // odstęp między elementami; większy od elementu, gdy atrybuty leżą na przemian
    int components = 0;              // liczb na element (VEC3 - 3)
    int componentType = 0;
    bool normalized = false;         // liczby całkowite znaczą 0..1 (bez znaku) albo -1..1 (ze znakiem)
};

// Szuka danych akcesora. Łańcuch: akcesor (typ, liczba elementów, przesunięcie) -> bufferView (wycinek bufora, krok)
// -> bufor (bajty pliku). Indeks -1 = brak atrybutu (pusty wynik); numer spoza pliku albo dane wychodzące poza bufor =
// uszkodzony plik (wyjątek) - bez tego czytalibyśmy cudzą pamięć.
AccessorView accessorView(const tinygltf::Model& model, int accessorIdx) {
    if (accessorIdx < 0) return {};
    if (accessorIdx >= (int)model.accessors.size()) throw std::runtime_error("glTF: numer akcesora spoza pliku");
    const auto& acc = model.accessors[accessorIdx];
    if (acc.bufferView < 0) return {};
    if (acc.bufferView >= (int)model.bufferViews.size()) throw std::runtime_error("glTF: numer bufferView spoza pliku");
    const auto& view = model.bufferViews[acc.bufferView];
    if (view.buffer < 0 || view.buffer >= (int)model.buffers.size()) throw std::runtime_error("glTF: numer bufora spoza pliku");
    const auto& bytes = model.buffers[view.buffer].data;

    const int componentSize = tinygltf::GetComponentSizeInBytes(static_cast<uint32_t>(acc.componentType));
    const int components = tinygltf::GetNumComponentsInType(static_cast<uint32_t>(acc.type));
    const int stride = componentSize > 0 && components > 0 ? acc.ByteStride(view) : 0;
    if (stride <= 0) throw std::runtime_error("glTF: nieznany typ danych akcesora");
    AccessorView out{nullptr, acc.count, static_cast<size_t>(stride), components, acc.componentType, acc.normalized};
    if (acc.count == 0) return out;

    // Odejmowanie zamiast dodawania i mnożenia: ogromne liczby z uszkodzonego pliku nie przepełnią wyniku.
    const size_t elementSize = static_cast<size_t>(componentSize) * static_cast<size_t>(components);
    const bool fits = view.byteOffset <= bytes.size() && acc.byteOffset <= bytes.size() - view.byteOffset &&
                      elementSize <= bytes.size() - view.byteOffset - acc.byteOffset &&
                      acc.count - 1 <= (bytes.size() - view.byteOffset - acc.byteOffset - elementSize) / out.stride;
    if (!fits) throw std::runtime_error("glTF: dane akcesora wychodzą poza bufor");
    out.data = bytes.data() + view.byteOffset + acc.byteOffset;
    return out;
}

// Liczba typu T spod adresu, który nie musi być wyrównany (memcpy zamiast rzutowania wskaźnika).
template <typename T>
T readScalar(const uint8_t* bytes) {
    T value;
    std::memcpy(&value, bytes, sizeof(T));
    return value;
}

// Jedna liczba akcesora jako float. Znormalizowane liczby całkowite dzielimy przez największą wartość typu
// (bajt 255 -> 1,0) - tak pliki zapisują kolory, wagi i UV, żeby zajmowały mniej miejsca.
float readComponent(const AccessorView& view, const uint8_t* bytes) {
    const auto integer = [&](auto value) {
        using T = decltype(value);
        const float number = static_cast<float>(value);
        return view.normalized ? std::max(number / static_cast<float>(std::numeric_limits<T>::max()), -1.0f) : number;
    };
    switch (view.componentType) {
        case TINYGLTF_COMPONENT_TYPE_FLOAT: return readScalar<float>(bytes);
        case TINYGLTF_COMPONENT_TYPE_BYTE: return integer(readScalar<int8_t>(bytes));
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE: return integer(readScalar<uint8_t>(bytes));
        case TINYGLTF_COMPONENT_TYPE_SHORT: return integer(readScalar<int16_t>(bytes));
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: return integer(readScalar<uint16_t>(bytes));
        default: throw std::runtime_error("glTF: nieobsługiwany typ liczb w akcesorze");
    }
}

// Akcesor jako ciasno ułożone liczby float, `components` na element (nadmiarowe, np. alfę koloru, pomija).
// minCount - ile elementów musi mieć (atrybut krótszy niż lista wierzchołków to błąd pliku). Pusty wynik - akcesora nie ma.
std::vector<float> readFloats(const tinygltf::Model& model, int accessorIdx, int components, size_t minCount = 0) {
    const AccessorView view = accessorView(model, accessorIdx);
    if (!view.data) return {};
    if (view.components < components || view.count < minCount) throw std::runtime_error("glTF: akcesor ma za mało danych");
    const size_t componentSize = static_cast<size_t>(tinygltf::GetComponentSizeInBytes(static_cast<uint32_t>(view.componentType)));
    const size_t perElement = static_cast<size_t>(components);
    std::vector<float> out(view.count * perElement);
    for (size_t i = 0; i < view.count; ++i) {
        const uint8_t* element = view.data + i * view.stride;
        for (size_t c = 0; c < perElement; ++c) out[i * perElement + c] = readComponent(view, element + c * componentSize);
    }
    return out;
}

// Indeksy trójkątów z akcesora - w pliku 8, 16 albo 32-bitowe, u nas zawsze uint32. Każdy musi wskazywać wierzchołek.
std::vector<uint32_t> readIndices(const tinygltf::Model& model, int accessorIdx, size_t vertexCount) {
    const AccessorView view = accessorView(model, accessorIdx);
    if (!view.data) return {};
    std::vector<uint32_t> out(view.count / 3 * 3);   // tylko pełne trójkąty
    for (size_t i = 0; i < out.size(); ++i) {
        const uint8_t* bytes = view.data + i * view.stride;
        if (view.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) out[i] = *bytes;
        else if (view.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) out[i] = readScalar<uint16_t>(bytes);
        else if (view.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT) out[i] = readScalar<uint32_t>(bytes);
        else throw std::runtime_error("glTF: nieobsługiwany typ indeksów");
        if (out[i] >= vertexCount) throw std::runtime_error("glTF: indeks spoza listy wierzchołków");
    }
    return out;
}

// Skąd wziąć teksturę: obraz osadzony w pliku (bajty w pamięci) albo plik obok modelu. WebP przez rozszerzenie
// EXT_texture_webp.
GltfTextureRef textureSource(const tinygltf::Model& model, int texIdx, const std::string& baseDir) {
    GltfTextureRef out;
    if (texIdx < 0 || texIdx >= (int)model.textures.size()) return out;
    const auto& tex = model.textures[texIdx];

    // Tekstury WebP są zapisane w rozszerzeniu EXT_texture_webp, a nie w polu `source`.
    int imageIndex = tex.source;
    if (imageIndex < 0) {
        const auto it = tex.extensions.find("EXT_texture_webp");
        if (it != tex.extensions.end() && it->second.IsObject() && it->second.Has("source")) {
            const auto& src = it->second.Get("source");
            if (src.IsNumber()) imageIndex = src.GetNumberAsInt();
        }
    }
    if (imageIndex < 0 || imageIndex >= (int)model.images.size()) return out;
    const auto& img = model.images[imageIndex];

    // Tekstura z pliku zewnętrznego: ścieżka względna wobec katalogu modelu.
    if (!img.uri.empty()) {
        if (img.uri.find("://") == std::string::npos && img.uri[0] != '/')
            out.path = baseDir + "/" + img.uri;
        else
            out.path = img.uri;
        return out;
    }

    // Tekstura osadzona w pliku: tiny_gltf oddał już zdekodowane RGBA8 (loadGltfImage).
    out.rgba = img.image;
    out.width = static_cast<uint32_t>(img.width);
    out.height = static_cast<uint32_t>(img.height);
    return out;
}

// Indeks akcesora atrybutu wierzchołka (np. "POSITION"), -1 gdy siatka go nie ma.
int attributeAccessor(const tinygltf::Primitive& prim, const char* name) {
    const auto it = prim.attributes.find(name);
    return it != prim.attributes.end() ? it->second : -1;
}

// Obrót z kwaternionu węzła jako macierz 4x4 (kolumny = obrócone osie X, Y, Z).
Matrix4 rotationMatrix(const std::vector<double>& rotation) {
    const Quaternion q{(float)rotation[0], (float)rotation[1], (float)rotation[2], (float)rotation[3]};
    const Vec3 x = rotateVector(q, Vec3{1, 0, 0});
    const Vec3 y = rotateVector(q, Vec3{0, 1, 0});
    const Vec3 z = rotateVector(q, Vec3{0, 0, 1});
    Matrix4 r = Matrix4::identity();
    r.values[0] = x.x; r.values[1] = x.y; r.values[2] = x.z;
    r.values[4] = y.x; r.values[5] = y.y; r.values[6] = y.z;
    r.values[8] = z.x; r.values[9] = z.y; r.values[10] = z.z;
    return r;
}

// Rodzic węzła w hierarchii glTF (węzły znają tylko dzieci - szukamy węzła, który ma nas na liście); -1 - korzeń.
int parentOf(const tinygltf::Model& model, int nodeIdx) {
    for (int pi = 0; pi < (int)model.nodes.size(); ++pi) {
        for (int c : model.nodes[pi].children) {
            if (c == nodeIdx) return pi;
        }
    }
    return -1;
}

// Sprawdza drzewo węzłów, zanim zaczniemy po nim chodzić: numery dzieci z pliku, jeden rodzic, bez pętli
// (węzeł będący swoim przodkiem zapętliłby liczenie macierzy).
void validateNodes(const tinygltf::Model& model) {
    const int count = (int)model.nodes.size();
    std::vector<int> parent(count, -1);
    for (int ni = 0; ni < count; ++ni) {
        for (int c : model.nodes[ni].children) {
            if (c < 0 || c >= count) throw std::runtime_error("glTF: numer dziecka węzła spoza pliku");
            if (parent[c] >= 0) throw std::runtime_error("glTF: węzeł ma dwóch rodziców");
            parent[c] = ni;
        }
    }
    // Idąc od korzeni w dół, odwiedzimy każdy węzeł - chyba że część z nich tworzy pętlę bez korzenia.
    std::vector<int> open;
    for (int ni = 0; ni < count; ++ni)
        if (parent[ni] < 0) open.push_back(ni);
    int visited = 0;
    while (!open.empty()) {
        const int ni = open.back();
        open.pop_back();
        ++visited;
        open.insert(open.end(), model.nodes[ni].children.begin(), model.nodes[ni].children.end());
    }
    if (visited != count) throw std::runtime_error("glTF: węzły tworzą pętlę");
}

// Macierz świata węzła używana do "wypalenia" siatek statycznych w wierzchołki: obrót, potem przesunięcie,
// złożone z rodzicami. (Animacja szkieletowa używa osobnych macierzy lokalnych - nodeLocalTransforms.)
Matrix4 staticNodeWorldMatrix(const tinygltf::Model& model, int nodeIdx) {
    if (nodeIdx < 0 || nodeIdx >= (int)model.nodes.size()) return Matrix4::identity();
    const auto& node = model.nodes[nodeIdx];
    Matrix4 local = Matrix4::identity();
    if (node.matrix.size() == 16) {
        for (int i = 0; i < 16; ++i) local.values[i] = (float)node.matrix[i];
    } else {
        // Kolejność jak w glTF: T * R * S. Skala musi być uwzględniona - modele
        // (np. Robot.glb) mają części sztywno przypięte do kości ze skalą węzła.
        if (node.rotation.size() == 4) local = rotationMatrix(node.rotation);
        if (node.scale.size() == 3) {
            local = multiply(local, scale((float)node.scale[0], (float)node.scale[1], (float)node.scale[2]));
        }
        if (node.translation.size() == 3) {
            local = multiply(translation((float)node.translation[0], (float)node.translation[1], (float)node.translation[2]), local);
        }
    }
    const int parent = parentOf(model, nodeIdx);
    return parent < 0 ? local : multiply(staticNodeWorldMatrix(model, parent), local);
}

// Macierz lokalna węzła w kolejności glTF: T * R * S (skala, potem obrót, potem przesunięcie).
Matrix4 localTRS(const tinygltf::Node& node) {
    Matrix4 local = Matrix4::identity();
    if (node.matrix.size() == 16) {
        for (int i = 0; i < 16; ++i) local.values[i] = (float)node.matrix[i];
        return local;
    }
    if (node.rotation.size() == 4) local = rotationMatrix(node.rotation);
    if (node.scale.size() == 3) local = multiply(local, scale((float)node.scale[0], (float)node.scale[1], (float)node.scale[2]));
    if (node.translation.size() == 3) {
        local = multiply(translation((float)node.translation[0], (float)node.translation[1], (float)node.translation[2]), local);
    }
    return local;
}

// KHR_texture_transform z TextureInfo (offset/scale/rotation). Współrzędne UV wpiekamy w siatkę,
// bo silnik ma jeden zestaw UV na materiał, a nie osobne transformacje per tekstura.
GltfUvTransform readUvTransform(const tinygltf::TextureInfo& info) {
    GltfUvTransform transform;
    const auto it = info.extensions.find("KHR_texture_transform");
    if (it == info.extensions.end() || !it->second.IsObject()) return transform;
    const auto& ext = it->second;
    auto readPair = [&](const char* name, float& a, float& b) {
        const auto& value = ext.Get(name);
        if (!value.IsArray() || value.ArrayLen() < 2) return;
        const auto& first = value.Get(0);
        const auto& second = value.Get(1);
        if (first.IsNumber()) a = static_cast<float>(first.GetNumberAsDouble());
        if (second.IsNumber()) b = static_cast<float>(second.GetNumberAsDouble());
    };
    readPair("scale", transform.scaleU, transform.scaleV);
    readPair("offset", transform.offsetU, transform.offsetV);
    const auto& rotation = ext.Get("rotation");
    if (rotation.IsNumber()) transform.rotation = static_cast<float>(rotation.GetNumberAsDouble());
    return transform;
}

// Materiał siatki: kolor bazowy i źródła tekstur PBR (ścieżka albo dane osadzone w pliku).
void readPrimitiveMaterial(const tinygltf::Model& model, const tinygltf::Primitive& prim, const std::string& baseDir,
                           GltfPrimitive& out) {
    out.materialIndex = prim.material;
    if (prim.material < 0 || prim.material >= (int)model.materials.size()) return;
    const auto& mat = model.materials[prim.material];
    const auto& pbr = mat.pbrMetallicRoughness;
    out.materialName = mat.name;
    out.baseColor = {(float)pbr.baseColorFactor[0], (float)pbr.baseColorFactor[1], (float)pbr.baseColorFactor[2],
                     (float)pbr.baseColorFactor[3]};
    out.metallicFactor = (float)pbr.metallicFactor;
    out.roughnessFactor = (float)pbr.roughnessFactor;
    out.baseColorUv = readUvTransform(pbr.baseColorTexture);
    out.alphaMode = mat.alphaMode.empty() ? "OPAQUE" : mat.alphaMode;
    auto source = [&](int textureIndex) {
        return textureIndex >= 0 ? textureSource(model, textureIndex, baseDir) : GltfTextureRef{};
    };
    out.baseColorTexture = source(pbr.baseColorTexture.index);
    // Pliki często mają zero alfy w nieużywanych miejscach atlasu - bez tego postać szłaby wolną ścieżką obiektów z dziurami.
    out.baseColorTexture.ignoreAlpha = out.alphaMode == "OPAQUE";
    out.ormTexture = source(pbr.metallicRoughnessTexture.index);
    out.normalTexture = source(mat.normalTexture.index);
    out.occlusionTexture = source(mat.occlusionTexture.index);
    out.emissiveTexture = source(mat.emissiveTexture.index);
    for (size_t i = 0; i < 3 && i < mat.emissiveFactor.size(); ++i) out.emissiveFactor[i] = (float)mat.emissiveFactor[i];

    // Rozszerzenia materiału: liczba z obiektu rozszerzenia (brak pola - wartość domyślna ze specyfikacji).
    auto number = [&](const char* extension, const char* field, float fallback) {
        const auto it = mat.extensions.find(extension);
        if (it == mat.extensions.end() || !it->second.IsObject() || !it->second.Has(field)) return fallback;
        const auto& v = it->second.Get(field);
        return v.IsNumber() ? static_cast<float>(v.GetNumberAsDouble()) : fallback;
    };
    const bool hasCoat = mat.extensions.count("KHR_materials_clearcoat") > 0;
    out.clearcoat = hasCoat ? number("KHR_materials_clearcoat", "clearcoatFactor", 0.0f) : 0.0f;
    out.clearcoatRoughness = number("KHR_materials_clearcoat", "clearcoatRoughnessFactor", 0.0f);
    out.transmission = number("KHR_materials_transmission", "transmissionFactor", 0.0f);
    out.ior = number("KHR_materials_ior", "ior", 1.5f);
    out.emissiveStrength = number("KHR_materials_emissive_strength", "emissiveStrength", 1.0f);
    // Kolor (tablica 3 liczb) z obiektu rozszerzenia; brak pola - wartość domyślna.
    auto color3 = [&](const char* extension, const char* field, std::array<float, 3> fallback) {
        const auto it = mat.extensions.find(extension);
        if (it == mat.extensions.end() || !it->second.IsObject() || !it->second.Has(field)) return fallback;
        const auto& v = it->second.Get(field);
        if (!v.IsArray() || v.ArrayLen() < 3) return fallback;
        for (int i = 0; i < 3; ++i)
            if (v.Get(i).IsNumber()) fallback[static_cast<size_t>(i)] = static_cast<float>(v.Get(i).GetNumberAsDouble());
        return fallback;
    };
    if (mat.extensions.count("KHR_materials_sheen")) {
        out.sheenColor = color3("KHR_materials_sheen", "sheenColorFactor", {0.0f, 0.0f, 0.0f});
        out.sheenRoughness = number("KHR_materials_sheen", "sheenRoughnessFactor", 0.0f);
    }
    if (mat.extensions.count("KHR_materials_iridescence")) {
        out.iridescence = number("KHR_materials_iridescence", "iridescenceFactor", 0.0f);
        out.iridescenceThickness = number("KHR_materials_iridescence", "iridescenceThicknessMaximum", 400.0f);
    }
    if (mat.extensions.count("KHR_materials_volume")) {
        out.thickness = number("KHR_materials_volume", "thicknessFactor", 0.0f);
        out.attenuationColor = color3("KHR_materials_volume", "attenuationColor", {1.0f, 1.0f, 1.0f});
        out.attenuationDistance = number("KHR_materials_volume", "attenuationDistance", 0.0f);
    }
    out.dispersion = number("KHR_materials_dispersion", "dispersion", 0.0f);
    out.anisotropy = number("KHR_materials_anisotropy", "anisotropyStrength", 0.0f);
    out.anisotropyRotation = number("KHR_materials_anisotropy", "anisotropyRotation", 0.0f);
}


// Wierzchołki siatki. Siatki animowane zostają w układzie lokalnym - całe przekształcenie z pozy spoczynkowej
// robią macierze kości na GPU (przemnożenie tu przez worldMat rozrzuciłoby części modelu). Siatkom statycznym
// wliczamy przekształcenie węzła od razu w wierzchołki.
void readPrimitiveVertices(const tinygltf::Model& model, const tinygltf::Primitive& prim, const Matrix4& worldMat,
                           const GltfUvTransform& uvTransform, int vertexCount, MeshData& mesh) {
    const auto attribute = [&](const char* name, int components) {
        return readFloats(model, attributeAccessor(prim, name), components, static_cast<size_t>(vertexCount));
    };
    const std::vector<float> positions = attribute("POSITION", 3);
    const std::vector<float> normals = attribute("NORMAL", 3);
    const std::vector<float> uvs = attribute("TEXCOORD_0", 2);
    const std::vector<float> colors = attribute("COLOR_0", 3);   // RGB albo RGBA (alfy wierzchołki silnika nie mają)
    const bool skinned = attributeAccessor(prim, "JOINTS_0") >= 0;
    const auto& w = worldMat.values;
    // Normalne przez macierz dopełnień (iloczyny wektorowe osi): przy nierównej skali węzła zostają prostopadłe do powierzchni.
    const Vec3 axisX{w[0], w[1], w[2]}, axisY{w[4], w[5], w[6]}, axisZ{w[8], w[9], w[10]};
    const float handedness = dot(cross(axisX, axisY), axisZ) < 0.0f ? -1.0f : 1.0f;   // odbicie lustrzane odwraca iloczyny
    const Vec3 normalX = cross(axisY, axisZ) * handedness, normalY = cross(axisZ, axisX) * handedness,
               normalZ = cross(axisX, axisY) * handedness;

    mesh.vertices.resize(vertexCount);
    for (int i = 0; i < vertexCount; ++i) {
        auto& v = mesh.vertices[i];
        const float px = positions[i * 3], py = positions[i * 3 + 1], pz = positions[i * 3 + 2];
        const Vec3 n = normals.empty() ? Vec3{} : Vec3{normals[i * 3], normals[i * 3 + 1], normals[i * 3 + 2]};
        if (skinned) {
            v.position = {px, py, pz};
            v.normal = {n.x, n.y, n.z};
        } else {
            v.position = {px * w[0] + py * w[4] + pz * w[8] + w[12],
                          px * w[1] + py * w[5] + pz * w[9] + w[13],
                          px * w[2] + py * w[6] + pz * w[10] + w[14]};
            const Vec3 worldNormal = normalize(normalX * n.x + normalY * n.y + normalZ * n.z);
            v.normal = {worldNormal.x, worldNormal.y, worldNormal.z};
        }
        v.color = colors.empty() ? std::array<float, 3>{1, 1, 1}
                                 : std::array<float, 3>{colors[i * 3], colors[i * 3 + 1], colors[i * 3 + 2]};
        // Tekstury w silniku są przechowywane od góry (SDL/BMP/TGA/DDS), tak jak glTF,
        // więc współrzędne UV z pliku używamy bez odwracania V. Transformacja
        // KHR_texture_transform (scale/offset/rotation) jest wpiekana w UV.
        float u = uvs.empty() ? 0.0f : uvs[i * 2];
        float uv = uvs.empty() ? 0.0f : uvs[i * 2 + 1];
        u *= uvTransform.scaleU;
        uv *= uvTransform.scaleV;
        if (uvTransform.rotation != 0.0f) {
            const float c = std::cos(uvTransform.rotation);
            const float s = std::sin(uvTransform.rotation);
            const float rotatedU = c * u - s * uv;
            const float rotatedV = s * u + c * uv;
            u = rotatedU;
            uv = rotatedV;
        }
        v.texCoord = {u + uvTransform.offsetU, uv + uvTransform.offsetV};
    }
}

// Dane skóry wierzchołków: JOINTS_0 (4 numery kości - bajty albo short) i WEIGHTS_0 (4 wagi: float albo znormalizowane
// liczby całkowite).
void readPrimitiveSkinning(const tinygltf::Model& model, const tinygltf::Primitive& prim, int vertexCount, GltfPrimitive& out) {
    const size_t count = static_cast<size_t>(vertexCount);
    const std::vector<float> joints = readFloats(model, attributeAccessor(prim, "JOINTS_0"), 4, count);
    const std::vector<float> weights = readFloats(model, attributeAccessor(prim, "WEIGHTS_0"), 4, count);
    if (joints.empty() || weights.empty()) return;
    out.joints.resize(count);
    out.weights.resize(count);
    for (size_t i = 0; i < count; ++i) {
        for (size_t j = 0; j < 4; ++j) {
            const float joint = joints[i * 4 + j];
            if (!(joint >= 0.0f && joint <= 255.0f)) throw std::runtime_error("glTF: numer kości spoza zakresu 0-255");
            out.joints[i][j] = static_cast<uint8_t>(joint);
            out.weights[i][j] = weights[i * 4 + j];
        }
    }
}

// Siatka bez normalnych w pliku: płaskie normalne trójkątów, jak każe specyfikacja glTF. Każdy trójkąt dostaje własne
// wierzchołki, bo wspólny wierzchołek ma tylko jedną normalną. Bez tego siatka byłaby czarna.
void makeFlatNormals(GltfPrimitive& prim) {
    MeshData flat;
    std::vector<std::array<uint8_t, 4>> joints;
    std::vector<std::array<float, 4>> weights;
    for (const uint32_t index : prim.mesh.indices) {
        flat.indices.push_back(static_cast<uint32_t>(flat.vertices.size()));
        flat.vertices.push_back(prim.mesh.vertices[index]);
        if (!prim.joints.empty()) {
            joints.push_back(prim.joints[index]);
            weights.push_back(prim.weights[index]);
        }
    }
    for (size_t t = 0; t + 2 < flat.vertices.size(); t += 3) {
        const auto corner = [&](size_t k) {
            const auto& p = flat.vertices[t + k].position;
            return Vec3{p[0], p[1], p[2]};
        };
        const Vec3 n = normalize(cross(corner(1) - corner(0), corner(2) - corner(0)));
        for (size_t k = 0; k < 3; ++k) flat.vertices[t + k].normal = {n.x, n.y, n.z};
    }
    prim.mesh = std::move(flat);
    prim.joints = std::move(joints);
    prim.weights = std::move(weights);
}

// Wszystkie siatki z trójkątów, z każdego węzła, który ma siatkę.
void readPrimitives(const tinygltf::Model& model, const std::string& baseDir, GltfModel& result) {
    for (int ni = 0; ni < (int)model.nodes.size(); ++ni) {
        const auto& node = model.nodes[ni];
        if (node.mesh < 0 || node.mesh >= (int)model.meshes.size()) continue;
        const Matrix4 worldMat = staticNodeWorldMatrix(model, ni);

        for (const auto& prim : model.meshes[node.mesh].primitives) {
            if (prim.mode != TINYGLTF_MODE_TRIANGLES && prim.mode != -1) continue;
            const AccessorView positions = accessorView(model, attributeAccessor(prim, "POSITION"));
            if (!positions.data) continue;
            const int vertexCount = (int)positions.count;

            GltfPrimitive out;
            out.nodeIndex = ni;
            readPrimitiveMaterial(model, prim, baseDir, out);
            readPrimitiveVertices(model, prim, worldMat, out.baseColorUv, vertexCount, out.mesh);
            readPrimitiveSkinning(model, prim, vertexCount, out);

            out.mesh.indices = readIndices(model, prim.indices, positions.count);
            if (out.mesh.indices.empty()) {   // siatka bez indeksów: wierzchołki po kolei
                out.mesh.indices.resize(positions.count / 3 * 3);
                std::iota(out.mesh.indices.begin(), out.mesh.indices.end(), 0u);
            }
            if (attributeAccessor(prim, "NORMAL") < 0) makeFlatNormals(out);
            result.primitives.push_back(std::move(out));
        }
    }
}

// Hierarchia węzłów dla animacji: rodzic, macierz lokalna (T*R*S), przesunięcie i skala, macierz świata.
void readNodeHierarchy(const tinygltf::Model& model, GltfModel& result) {
    const int count = (int)model.nodes.size();
    result.nodeParents.assign(count, -1);
    result.nodeLocalTransforms.assign(count, Matrix4::identity());
    result.nodeTranslations.assign(count, {0, 0, 0});
    result.nodeScales.assign(count, {1, 1, 1});
    result.nodeRotations.assign(count, Quaternion{});
    result.nodeNames.assign(count, std::string{});
    for (int ni = 0; ni < count; ++ni) {
        const auto& node = model.nodes[ni];
        result.nodeNames[ni] = node.name;
        if (node.rotation.size() == 4) {
            result.nodeRotations[ni] = {(float)node.rotation[0], (float)node.rotation[1], (float)node.rotation[2], (float)node.rotation[3]};
        }
        for (int c : node.children) result.nodeParents[c] = ni;
        result.nodeLocalTransforms[ni] = localTRS(node);
        if (node.translation.size() == 3) {
            result.nodeTranslations[ni] = {(float)node.translation[0], (float)node.translation[1], (float)node.translation[2]};
        }
        if (node.scale.size() == 3) result.nodeScales[ni] = {(float)node.scale[0], (float)node.scale[1], (float)node.scale[2]};
    }

    // Macierze świata: rodzic przed dzieckiem - w każdym przejściu liczymy węzły, których rodzic jest już gotowy.
    result.nodeTransforms.assign(count, Matrix4::identity());
    std::vector<bool> done(count, false);
    for (int pass = 0; pass < count; ++pass) {
        bool any = false;
        for (int i = 0; i < count; ++i) {
            const int p = result.nodeParents[i];
            if (done[i] || (p >= 0 && !done[p])) continue;
            result.nodeTransforms[i] = p >= 0 ? multiply(result.nodeTransforms[p], result.nodeLocalTransforms[i])
                                              : result.nodeLocalTransforms[i];
            done[i] = true;
            any = true;
        }
        if (!any) break;
    }
}

// Szkielety: lista węzłów-kości i macierze odwrotne pozy spoczynkowej (inverse bind matrices).
void readSkins(const tinygltf::Model& model, GltfModel& result) {
    for (const auto& skin : model.skins) {
        GltfSkin gs;
        gs.joints = skin.joints;
        const std::vector<float> matrices = readFloats(model, skin.inverseBindMatrices, 16, skin.joints.size());
        gs.inverseBindMatrices.resize(matrices.size() / 16);
        for (size_t i = 0; i < matrices.size(); ++i) gs.inverseBindMatrices[i / 16].values[i % 16] = matrices[i];
        result.skins.push_back(std::move(gs));
    }
}

// Część modeli (np. Robot.glb) ma siatki sztywno podpięte pod węzły-kości bez JOINTS_0/WEIGHTS_0.
// Przypisujemy taką siatkę do najbliższej kości przodka z wagą 1. Wierzchołki są już w układzie
// modelu (readPrimitiveVertices wypiekł worldMat dla siatek nieanimowanych), a inverseBindMatrix
// kości cofa je do pozy spoczynkowej - dalej działa zwykły skinning na GPU.
void attachRigidPrimitivesToJoints(GltfModel& result) {
    if (result.skins.empty()) return;
    const auto& skin = result.skins.front();
    std::vector<int> jointIndexByNode(result.nodeParents.size(), -1);
    for (size_t j = 0; j < skin.joints.size(); ++j) {
        const int node = skin.joints[j];
        if (node >= 0 && node < static_cast<int>(jointIndexByNode.size())) {
            jointIndexByNode[node] = static_cast<int>(j);
        }
    }

    size_t attached = 0;
    for (auto& prim : result.primitives) {
        if (!prim.joints.empty() || prim.nodeIndex < 0) continue;
        int node = prim.nodeIndex;
        int joint = -1;
        while (node >= 0 && node < static_cast<int>(result.nodeParents.size())) {
            joint = jointIndexByNode[node];
            if (joint >= 0) break;
            node = result.nodeParents[node];
        }
        if (joint < 0 || joint > 255) continue;
        prim.joints.assign(prim.mesh.vertices.size(), {static_cast<uint8_t>(joint), 0, 0, 0});
        prim.weights.assign(prim.mesh.vertices.size(), {1.0f, 0.0f, 0.0f, 0.0f});
        ++attached;
    }
    if (attached > 0) LOG_INFO("glTF: {} sztywnych siatek przypięto do kości", attached);
}

// Animacje: dla każdego kanału (węzeł + przesunięcie/obrót/skala) czasy klatek kluczowych, wartości i sposób przejścia
// między nimi. Kanały innych rodzajów (weights - kształty twarzy) pomijamy, silnik ich nie ma.
void readAnimations(const tinygltf::Model& model, GltfModel& result) {
    for (const auto& anim : model.animations) {
        GltfAnimation ga;
        ga.name = anim.name;
        for (const auto& ch : anim.channels) {
            if (ch.target_path != "translation" && ch.target_path != "rotation" && ch.target_path != "scale") continue;
            if (ch.sampler < 0 || ch.sampler >= (int)anim.samplers.size()) throw std::runtime_error("glTF: numer próbnika animacji spoza pliku");
            const auto& sampler = anim.samplers[ch.sampler];
            GltfAnimChannel gc;
            gc.nodeIndex = ch.target_node;
            gc.path = ch.target_path;
            if (sampler.interpolation == "STEP") gc.interpolation = GltfInterpolation::Step;
            else if (sampler.interpolation == "CUBICSPLINE") gc.interpolation = GltfInterpolation::CubicSpline;
            gc.times = readFloats(model, sampler.input, 1);
            const size_t valuesPerKey = gc.interpolation == GltfInterpolation::CubicSpline ? 3 : 1;
            gc.values = readFloats(model, sampler.output, gc.path == "rotation" ? 4 : 3, gc.times.size() * valuesPerKey);
            if (!gc.times.empty() && !gc.values.empty()) ga.channels.push_back(std::move(gc));
        }
        result.animations.push_back(std::move(ga));
    }
}

} // namespace

// Rozszerzenia glTF -> pola Material (opis w model_gltf.h).
void applyGltfMaterialExtensions(const GltfPrimitive& prim, Material& material) {
    // glTF: emisja = mapa emisji * emissiveFactor (rgb) * emissive_strength. Silnik: z mapą - barwa mapy
    // emissionTextureColor, bez mapy - stały kolor emissionColor; siła w obu przypadkach emissionStrength.
    const float factorMax = std::max({prim.emissiveFactor[0], prim.emissiveFactor[1], prim.emissiveFactor[2]});
    if (!prim.emissiveTexture.empty()) {
        material.emissionTextureColor = {prim.emissiveFactor[0], prim.emissiveFactor[1], prim.emissiveFactor[2]};
        material.emissionStrength = prim.emissiveStrength;
    } else if (factorMax > 0.0f) {
        material.emissionColor = {prim.emissiveFactor[0], prim.emissiveFactor[1], prim.emissiveFactor[2], 1.0f};
        material.emissionStrength = prim.emissiveStrength;
    }
    material.clearcoat = prim.clearcoat;
    material.clearcoatRoughness = prim.clearcoatRoughness;
    if (prim.transmission > 0.0f) {
        // Szkło rysuje przebieg przezroczystych (czyta kopię sceny za sobą), więc potrzebuje mieszania.
        material.transmission = prim.transmission;
        material.ior = prim.ior;
        material.blendMode = BlendMode::Alpha;
        material.depthWrite = false;
        material.refractionStrength = 0.3f;   // cienkie szyby: obraz za nimi przesunięty tylko trochę
        if (prim.thickness > 0.0f) {
            // KHR_materials_volume: bryła szkła (kula, butelka) - głębsze przesunięcie obrazu za nią, a barwa
            // szkła po drodze: attenuationColor ^ (grubość / attenuationDistance), jak w specyfikacji glTF.
            material.refractionStrength = prim.thickness;
            if (prim.attenuationDistance > 0.0f) {
                for (size_t c = 0; c < 3; ++c)
                    material.color[c] *= std::pow(std::max(prim.attenuationColor[c], 1e-4f),
                                                  prim.thickness / prim.attenuationDistance);
            }
        }
        // KHR_materials_dispersion = 20 / liczba Abbego; rozrzut IOR między czerwienią a fioletem to ok.
        // (IOR - 1) / liczba Abbego (silnik: Material::dispersion = różnica IOR kanałów R i B).
        material.dispersion = (prim.ior - 1.0f) * prim.dispersion / 20.0f;
    }
    material.sheenColor = prim.sheenColor;
    material.sheenRoughness = prim.sheenRoughness;
    material.iridescence = prim.iridescence;
    material.iridescenceThickness = prim.iridescenceThickness;
    material.anisotropy = prim.anisotropy;
    material.anisotropyRotation = prim.anisotropyRotation;
}

TextureHandle GltfTextureRef::load(Renderer& renderer, const std::string& name, bool mirroredRepeat) const {
    if (!path.empty()) return renderer.loadTexture(name, path, mirroredRepeat, ignoreAlpha);
    if (!rgba.empty()) return renderer.loadTextureFromRgba8(name, rgba, width, height, mirroredRepeat, ignoreAlpha);
    return {};
}

// Wczytuje glTF (.gltf - JSON + osobne pliki, .glb - jeden plik binarny) przez tinygltf; obrazy dekoduje SDL3_image
// (loadGltfImage). Potem siatki, materiały, węzły i animacje do naszych struktur.
GltfModel loadGltfModel(const std::string& path) {
    tinygltf::Model model;
    tinygltf::TinyGLTF loader;
    loader.SetImageLoader(loadGltfImage, nullptr);
    std::string err, warn;
    const bool binary = path.size() >= 4 && path.substr(path.size() - 4) == ".glb";
    const bool ok = binary ? loader.LoadBinaryFromFile(&model, &err, &warn, path)
                           : loader.LoadASCIIFromFile(&model, &err, &warn, path);
    if (!warn.empty()) LOG_WARN("glTF ostrzeżenie: {}", warn);
    if (!err.empty()) throw std::runtime_error("błąd glTF: " + err);
    if (!ok) throw std::runtime_error("nie udało się wczytać glTF: " + path);

    // Ścieżki tekstur w pliku są względne wobec katalogu modelu.
    const auto slash = path.find_last_of("/\\");
    const std::string baseDir = slash != std::string::npos ? path.substr(0, slash) : std::string{};

    validateNodes(model);
    GltfModel result;
    readPrimitives(model, baseDir, result);
    readNodeHierarchy(model, result);
    readSkins(model, result);
    readAnimations(model, result);
    attachRigidPrimitivesToJoints(result);
    return result;
}

// Wartość kanału w chwili `time`: 3 liczby (przesunięcie, skala) albo 4 (kwaternion obrotu). Przed pierwszą i po
// ostatniej klatce kluczowej trzyma wartość skrajną, więc kanał z jedną klatką to stała.
static std::array<float, 4> sampleChannel(const GltfAnimChannel& ch, float time) {
    const size_t components = ch.path == "rotation" ? 4 : 3;
    const bool cubic = ch.interpolation == GltfInterpolation::CubicSpline;
    // CUBICSPLINE ma na klatkę trzy wartości: styczną wejściową (0), samą wartość (1) i styczną wyjściową (2).
    const auto value = [&](size_t key, size_t part, size_t c) {
        return ch.values[(cubic ? key * 3 + part : key) * components + c];
    };
    // Klatka kluczowa k0 przed chwilą `time` i następna k1.
    const auto next = std::upper_bound(ch.times.begin(), ch.times.end(), time);
    const size_t k1 = std::min(static_cast<size_t>(next - ch.times.begin()), ch.times.size() - 1);
    const size_t k0 = next == ch.times.begin() || next == ch.times.end() ? k1 : k1 - 1;

    std::array<float, 4> out{};
    const float span = ch.times[k1] - ch.times[k0];
    const float t = span > 0.0f ? (time - ch.times[k0]) / span : 0.0f;
    if (t <= 0.0f || ch.interpolation == GltfInterpolation::Step) {
        for (size_t c = 0; c < components; ++c) out[c] = value(k0, 1, c);
        return out;
    }
    if (cubic) {
        // Krzywa Hermite'a: przechodzi przez obie wartości, a na końcach ma zadane styczne (nachylenia na sekundę).
        const float t2 = t * t, t3 = t2 * t;
        for (size_t c = 0; c < components; ++c)
            out[c] = (2.0f * t3 - 3.0f * t2 + 1.0f) * value(k0, 1, c) + span * (t3 - 2.0f * t2 + t) * value(k0, 2, c) +
                     (3.0f * t2 - 2.0f * t3) * value(k1, 1, c) + span * (t3 - t2) * value(k1, 0, c);
        return out;
    }
    // Liniowo. Kwaterniony q i -q to ten sam obrót - bierzemy znak dający krótszą drogę.
    float sign = 1.0f;
    if (components == 4) {
        float cosine = 0.0f;
        for (size_t c = 0; c < 4; ++c) cosine += value(k0, 1, c) * value(k1, 1, c);
        if (cosine < 0.0f) sign = -1.0f;
    }
    for (size_t c = 0; c < components; ++c) out[c] = value(k0, 1, c) * (1.0f - t) + sign * value(k1, 1, c) * t;
    return out;
}

// Próbkuje klip w chwili `time`: lokalne T/R/S każdego węzła poruszanego przez klip. Węzły bez kanałów mają
// animated=false i zachowują swoją macierz z pliku (nodeLocalTransforms).
void sampleAnimationPose(const GltfModel& model, int animIdx, float time, GltfPose& pose) {
    const int ncount = static_cast<int>(model.nodeTransforms.size());
    pose.assign(ncount, GltfNodePose{});
    if (animIdx < 0 || animIdx >= static_cast<int>(model.animations.size())) return;

    for (const auto& ch : model.animations[animIdx].channels) {
        if (ch.nodeIndex < 0 || ch.nodeIndex >= ncount) continue;
        const std::array<float, 4> v = sampleChannel(ch, time);
        auto& l = pose[ch.nodeIndex];
        l.animated = true;
        if (ch.path == "translation") {
            l.hasT = true;
            l.t = {v[0], v[1], v[2]};
        } else if (ch.path == "rotation") {
            l.hasR = true;
            l.r = normalize(Quaternion{v[0], v[1], v[2], v[3]});   // mieszanie skraca kwaternion
        } else {
            l.hasS = true;
            l.s = {v[0], v[1], v[2]};
        }
    }

    // Węzły animowane: brakujące T, R i S bierzemy z oryginalnych danych węzła (nie z rozłożonej macierzy!)
    for (int i = 0; i < ncount; ++i) {
        if (!pose[i].animated) continue;
        if (!pose[i].hasT) pose[i].t = model.nodeTranslations[i];
        if (!pose[i].hasR) pose[i].r = model.nodeRotations[i];
        if (!pose[i].hasS) pose[i].s = model.nodeScales[i];
    }
}

// Szuka węzła (kości) po końcówce nazwy, np. "LeftArm" w "mixamorig:LeftArm".
int findNodeBySuffix(const GltfModel& model, const std::string& suffix) {
    for (size_t i = 0; i < model.nodeNames.size(); ++i) {
        const std::string& n = model.nodeNames[i];
        if (n.size() >= suffix.size() && n.compare(n.size() - suffix.size(), suffix.size(), suffix) == 0) {
            // Cała nazwa albo część po ':' / '_' (żeby "Arm" nie pasował do "ForeArm").
            if (n.size() == suffix.size()) return static_cast<int>(i);
            const char before = n[n.size() - suffix.size() - 1];
            if (before == ':' || before == '_' || before == '|') return static_cast<int>(i);
        }
    }
    return -1;
}

// Mieszanie dwóch póz tego samego szkieletu: weight = 0 -> a, 1 -> b. Pozycja i skala liniowo, rotacja
// znormalizowanym lerpem po krótszej drodze. Węzeł animowany tylko w jednej pozie bierzemy z niej.
void blendPoses(const GltfPose& a, const GltfPose& b, float weight, GltfPose& out) {
    const size_t n = std::min(a.size(), b.size());
    out.resize(n);
    const float w = std::clamp(weight, 0.0f, 1.0f);
    for (size_t i = 0; i < n; ++i) {
        const GltfNodePose& pa = a[i];
        const GltfNodePose& pb = b[i];
        if (!pa.animated || !pb.animated) {
            out[i] = pa.animated ? pa : pb;
            continue;
        }
        GltfNodePose r = pa;
        r.hasT = pa.hasT || pb.hasT;
        r.hasR = pa.hasR || pb.hasR;
        r.hasS = pa.hasS || pb.hasS;
        r.t = lerp(pa.t, pb.t, w);
        r.s = lerp(pa.s, pb.s, w);
        Quaternion qb = pb.r;
        if (pa.r.x * qb.x + pa.r.y * qb.y + pa.r.z * qb.z + pa.r.w * qb.w < 0.0f) qb = {-qb.x, -qb.y, -qb.z, -qb.w};
        r.r = normalize(Quaternion{pa.r.x + w * (qb.x - pa.r.x), pa.r.y + w * (qb.y - pa.r.y),
                                   pa.r.z + w * (qb.z - pa.r.z), pa.r.w + w * (qb.w - pa.r.w)});
        out[i] = r;
    }
}

// Poza -> macierze kości dla shadera skinningu: macierz świata każdego węzła (rodzic * lokalna),
// potem dla każdej kości skóry: świat * odwrotna macierz wiązania.
void poseToJointMatrices(const GltfModel& model, const GltfPose& pose, std::vector<Matrix4>& jointMatrices) {
    const int ncount = static_cast<int>(model.nodeTransforms.size());
    if (static_cast<int>(pose.size()) < ncount) return;

    std::vector<Matrix4> worldMats(ncount, Matrix4::identity());
    std::vector<bool> done(ncount, false);
    for (int pass = 0; pass < ncount; ++pass) {
        bool anyChange = false;
        for (int i = 0; i < ncount; ++i) {
            if (done[i]) continue;
            int p = model.nodeParents[i];
            if (p >= 0 && !done[p]) continue;
            Matrix4 localMat;
            const auto& l = pose[i];
            if (!l.animated || (!l.hasT && !l.hasR && !l.hasS)) {
                localMat = model.nodeLocalTransforms[i];
            } else {
                Matrix4 S = scale(l.s.x, l.s.y, l.s.z);
                Matrix4 R = Matrix4::identity();
                Vec3 v{1,0,0}; v = rotateVector(l.r, v);
                Vec3 v2{0,1,0}; v2 = rotateVector(l.r, v2);
                Vec3 v3{0,0,1}; v3 = rotateVector(l.r, v3);
                R.values[0]=v.x; R.values[1]=v.y; R.values[2]=v.z;
                R.values[4]=v2.x; R.values[5]=v2.y; R.values[6]=v2.z;
                R.values[8]=v3.x; R.values[9]=v3.y; R.values[10]=v3.z;
                Matrix4 T = translation(l.t.x, l.t.y, l.t.z);
                // GLTF: local = T * R * S
                localMat = multiply(T, multiply(R, S));
            }
            worldMats[i] = (p >= 0) ? multiply(worldMats[p], localMat) : localMat;
            done[i] = true;
            anyChange = true;
        }
        if (!anyChange) break;
    }

    if (!model.skins.empty()) {
        const auto& skin = model.skins[0];
        jointMatrices.resize(skin.joints.size());
        for (size_t j = 0; j < skin.joints.size(); ++j) {
            int ni = skin.joints[j];
            Matrix4 wm = (ni >= 0 && ni < ncount) ? worldMats[ni] : Matrix4::identity();
            Matrix4 ibm = (j < skin.inverseBindMatrices.size()) ? skin.inverseBindMatrices[j] : Matrix4::identity();
            jointMatrices[j] = multiply(wm, ibm);
        }
    }
}

void evaluateAnimation(const GltfModel& model, int animIdx, float time, std::vector<Matrix4>& jointMatrices) {
    if (animIdx < 0 || animIdx >= (int)model.animations.size()) return;
    GltfPose pose;
    sampleAnimationPose(model, animIdx, time, pose);
    poseToJointMatrices(model, pose, jointMatrices);
}

int findAnimation(const GltfModel& model, const std::string& name) {
    for (size_t i = 0; i < model.animations.size(); ++i) {
        if (model.animations[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

// Długość klipu = czas ostatniej klatki kluczowej we wszystkich kanałach.
float getAnimationDuration(const GltfModel& model, int animIdx) {
    if (animIdx < 0 || animIdx >= (int)model.animations.size()) return 0.0f;
    const auto& anim = model.animations[animIdx];
    float maxTime = 0.0f;
    for (const auto& ch : anim.channels) {
        if (!ch.times.empty()) {
            float last = ch.times.back();
            if (last > maxTime) maxTime = last;
        }
    }
    return maxTime;
}

std::vector<JointBounds> computeJointBounds(const GltfPrimitive& prim) {
    std::vector<JointBounds> out;
    std::array<int, 64> slot;   // kość -> miejsce w out; tyle kości czyta shader
    slot.fill(-1);
    for (size_t v = 0; v < prim.joints.size() && v < prim.mesh.vertices.size(); ++v) {
        const auto& pos = prim.mesh.vertices[v].position;
        const Vec3 p{pos[0], pos[1], pos[2]};
        const auto& w = prim.weights[v];
        const bool noWeights = w[0] + w[1] + w[2] + w[3] <= 0.0001f;   // shader bierze wtedy pierwszą kość
        for (int k = 0; k < 4; ++k) {
            if (noWeights ? k > 0 : w[k] <= 0.0f) continue;
            const uint32_t joint = std::min<uint32_t>(static_cast<uint32_t>(prim.joints[v][k]), 63u);
            if (slot[joint] < 0) {
                slot[joint] = static_cast<int>(out.size());
                out.push_back({joint, p, p});
            }
            JointBounds& b = out[static_cast<size_t>(slot[joint])];
            b.min = {std::min(b.min.x, p.x), std::min(b.min.y, p.y), std::min(b.min.z, p.z)};
            b.max = {std::max(b.max.x, p.x), std::max(b.max.y, p.y), std::max(b.max.z, p.z)};
        }
    }
    return out;
}

// "Ruch kości" wierzchołków do simplifyMesh: każda kość ciągnie w inną stronę (kierunki rozłożone równo na kuli), wagi
// mieszają te kierunki. Długość = 5% przekątnej modelu - tyle mniej więcej różni się ruch sąsiednich kości przy stawie.
static std::vector<Vec3> computeBoneMotion(const GltfPrimitive& prim) {
    if (prim.mesh.vertices.empty() || prim.joints.size() != prim.mesh.vertices.size()) return {};
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const Vertex& v : prim.mesh.vertices) {
        lo = {std::min(lo.x, v.position[0]), std::min(lo.y, v.position[1]), std::min(lo.z, v.position[2])};
        hi = {std::max(hi.x, v.position[0]), std::max(hi.y, v.position[1]), std::max(hi.z, v.position[2])};
    }
    const float reach = 0.05f * length(hi - lo);
    std::array<Vec3, 64> pull;
    for (size_t j = 0; j < pull.size(); ++j) {   // spirala Fibonacciego
        const float y = 1.0f - 2.0f * (static_cast<float>(j) + 0.5f) / static_cast<float>(pull.size());
        const float ring = std::sqrt(1.0f - y * y), angle = 2.3999632f * static_cast<float>(j);
        pull[j] = Vec3{ring * std::cos(angle), y, ring * std::sin(angle)} * reach;
    }
    std::vector<Vec3> motion(prim.joints.size());
    for (size_t v = 0; v < motion.size(); ++v)
        for (int k = 0; k < 4; ++k)
            motion[v] = motion[v] + pull[std::min<size_t>(static_cast<size_t>(prim.joints[v][k]), 63)] * prim.weights[v][k];
    return motion;
}

// GltfSkinnedModel implementation
GltfSkinnedModel::~GltfSkinnedModel() {
    cleanup();
}

bool GltfSkinnedModel::load(Renderer* renderer, MeshManager* meshManager, MaterialManager* materialManager, AssetRegistry* assets, const std::string& path) {
    cleanup();

    try {
        model_ = loadGltfModel(path);
    } catch (const std::exception& e) {
        LOG_ERROR("nie udało się wczytać modelu glTF ({}): {}", path, e.what());
        return false;
    }

    if (model_.primitives.empty()) {
        LOG_WARN("model glTF nie ma siatek: {}", path);
        return false;
    }

    primitives_.resize(model_.primitives.size());

    for (size_t i = 0; i < model_.primitives.size(); ++i) {
        const auto& prim = model_.primitives[i];
        std::string meshName = path + "_mesh_" + std::to_string(i);
        meshManager->loadDetailedMesh(meshName, prim.mesh, computeBoneMotion(prim));
        primitives_[i].jointBounds = computeJointBounds(prim);

        std::string texName = path + "_prim_" + std::to_string(i) + "_tex";

        Material mat;
        mat.name = path + "_prim_" + std::to_string(i) + "_mat";
        mat.color = prim.baseColor;
        mat.metallicFactor = prim.metallicFactor;
        mat.roughnessFactor = prim.roughnessFactor;
        mat.cullMode = CullMode::Disabled;
        if (prim.alphaMode == "BLEND") {
            mat.blendMode = BlendMode::Alpha;
            mat.depthWrite = false;
        }
        applyGltfMaterialExtensions(prim, mat);

        auto loadTexture = [&](const GltfTextureRef& source, const char* suffix) {
            return source.empty() ? TextureHandle{} : source.load(*renderer, texName + suffix);
        };
        mat.textureHandle = loadTexture(prim.baseColorTexture, "");
        mat.normalMapHandle = loadTexture(prim.normalTexture, "_n");
        if (mat.normalMapHandle.isValid()) mat.bumpIntensity = 1.0f;
        mat.metallicRoughnessTextureHandle = loadTexture(prim.ormTexture, "_orm");
        mat.occlusionTextureHandle = loadTexture(prim.occlusionTexture, "_occ");
        mat.emissiveTextureHandle = loadTexture(prim.emissiveTexture, "_em");

        MaterialHandle handle = materialManager->add(mat);

        primitives_[i].meshName = meshName;
        primitives_[i].materialHandle = handle;

        // Tworzenie bufora wierzchołków dla wag i indeksów kości (Skinning Vertex Buffer)
        if (!prim.joints.empty()) {
            // Układ jak SkinVertex (core/types.h) - ten sam opis czytają potoki animowanych siatek.
            std::vector<SkinVertex> skinData(prim.joints.size());
            for (size_t v = 0; v < prim.joints.size(); ++v) {
                for (int k = 0; k < 4; ++k) {
                    skinData[v].joints[k] = static_cast<uint32_t>(prim.joints[v][k]);
                    skinData[v].weights[k] = prim.weights[v][k];
                }
            }
            // W pamięci karty: shader wierzchołków czyta te dane przy każdym rysowaniu postaci (G-Buffer i każda mapa cieni) -
            // z pamięci hosta szłyby za każdym razem przez PCIe.
            primitives_[i].skinVertexBuffer = VulkanBuffer::createDeviceLocal(
                renderer->context(), skinData.data(), skinData.size() * sizeof(SkinVertex),
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        }
    }

    return true;
}

void GltfSkinnedModel::cleanup() {
    primitives_.clear();
}

// GltfSkinnedInstance implementation
static_assert(GltfSkinnedInstance::kBoneSlots == Renderer::kMaxFrames + 1,
              "slotów kości musi być o jeden więcej niż klatek w locie");

GltfSkinnedInstance::~GltfSkinnedInstance() {
    cleanup();
}

GltfSkinnedInstance::GltfSkinnedInstance(GltfSkinnedInstance&& other) noexcept {
    *this = std::move(other);
}

GltfSkinnedInstance& GltfSkinnedInstance::operator=(GltfSkinnedInstance&& other) noexcept {
    if (this != &other) {
        cleanup();
        renderer_ = other.renderer_;
        model_ = other.model_;
        boneBuffer_ = std::move(other.boneBuffer_);
        boneSlot_ = other.boneSlot_;
        rootEntity_ = other.rootEntity_;
        partEntities_ = std::move(other.partEntities_);
        animTime_ = other.animTime_;

        other.renderer_ = nullptr;
        other.model_ = nullptr;
        other.rootEntity_ = nullptr;
        other.animTime_ = 0.0f;
    }
    return *this;
}

// Postać animowana: bufor macierzy kości z osobnym slotem na każdą klatkę w locie (CPU pisze klatkę N, gdy GPU
// czyta N-1).
bool GltfSkinnedInstance::initialize(Renderer* renderer, const GltfSkinnedModel& model) {
    cleanup();
    renderer_ = renderer;
    model_ = &model;

    // UBO na macierze kości (max 64 kości) — kBoneSlots slotów, po jednym na klatkę w locie + 1.
    // Rozmiar slotu (4096 B) jest wielokrotnością minUniformBufferOffsetAlignment.
    boneBuffer_ = std::make_unique<VulkanBuffer>(
        renderer->context(), kSlotSize * kBoneSlots, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    std::vector<uint8_t> zeros(static_cast<size_t>(kSlotSize * kBoneSlots), 0);
    boneBuffer_->upload(zeros.data(), static_cast<VkDeviceSize>(zeros.size()));
    boneSlot_ = 0;

    return true;
}

// Tworzy encje postaci: korzeń i dziecko z siatką na każdą część (prymityw) modelu.
Entity* GltfSkinnedInstance::instantiate(Scene* scene, const std::string& namePrefix) {
    if (!model_) return nullptr;
    rootEntity_ = scene->createEntity(namePrefix + "_root");
    
    const auto& prims = model_->getPrimitives();
    for (size_t i = 0; i < prims.size(); ++i) {
        Entity* part = scene->createEntity(namePrefix + "_part_" + std::to_string(i));
        scene->setParent(part, rootEntity_);
        
        auto* mc = part->addComponent<MeshComponent>(prims[i].meshName);
        mc->materialHandle = prims[i].materialHandle;
        mc->skinVertexBuffer = prims[i].skinVertexBuffer ? prims[i].skinVertexBuffer->handle() : VK_NULL_HANDLE;
        mc->boneBuffer = boneBuffer_->handle();
        mc->boneOffset = boneSlot_ * kSlotSize;
        mc->boneRange = kSlotSize;
        
        partEntities_.push_back(part);
    }
    return rootEntity_;
}

// Prosta animacja bez animatora: czas klipu (zapętlony), poza kości z klatek kluczowych, macierze do bufora tej klatki.
void GltfSkinnedInstance::update(float dt, int animIdx, float speed) {
    if (!model_ || !renderer_) return;
    
    animTime_ += dt * speed;
    float dur = getAnimationDuration(model_->getModel(), animIdx);
    if (dur > 0.001f) {
        animTime_ = fmodf(animTime_, dur);
    }
    
    std::vector<Matrix4> jointMats;
    evaluateAnimation(model_->getModel(), animIdx, animTime_, jointMats);
    setJointMatrices(jointMats);
}

namespace {
// Granice części postaci w nowej pozie: suma pudełek kości przekształconych ich macierzami.
void updatePoseBounds(MeshComponent& mc, const std::vector<JointBounds>& bounds, const std::vector<Matrix4>& joints) {
    mc.hasPoseBounds = false;
    mc.poseScale = 0.0f;
    for (const JointBounds& b : bounds) {
        if (b.joint >= joints.size()) {   // shader czyta macierz, której poza nie podała - granic nie znamy
            mc.hasPoseBounds = false;
            return;
        }
        const Matrix4& m = joints[b.joint];
        Vec3 lo, hi;
        transformBounds(m, b.min, b.max, lo, hi);
        if (!mc.hasPoseBounds) {
            mc.poseBoundsMin = lo;
            mc.poseBoundsMax = hi;
            mc.hasPoseBounds = true;
        }
        Vec3 &mn = mc.poseBoundsMin, &mx = mc.poseBoundsMax;
        mn = {std::min(mn.x, lo.x), std::min(mn.y, lo.y), std::min(mn.z, lo.z)};
        mx = {std::max(mx.x, hi.x), std::max(mx.y, hi.y), std::max(mx.z, hi.z)};
        mc.poseScale = std::max(mc.poseScale, maxAxisScale(m));
    }
}
}  // namespace

void GltfSkinnedInstance::setJointMatrices(const std::vector<Matrix4>& jointMats) {
    if (!jointMats.empty() && boneBuffer_) {
        // Piszemy do kolejnego slotu — poprzednie mogą być jeszcze czytane przez klatki w locie.
        boneSlot_ = (boneSlot_ + 1) % kBoneSlots;
        const size_t copySize = std::min(jointMats.size(), (size_t)64) * sizeof(Matrix4);
        boneBuffer_->uploadAt(boneSlot_ * kSlotSize, jointMats.data(), copySize);

        // Paczki renderowania tej klatki muszą wskazywać na właśnie zapisany slot.
        for (size_t i = 0; i < partEntities_.size(); ++i) {
            auto* mc = partEntities_[i]->getComponent<MeshComponent>();
            if (!mc) continue;
            mc->boneOffset = boneSlot_ * kSlotSize;
            updatePoseBounds(*mc, model_->getPrimitives()[i].jointBounds, jointMats);
        }
    }
}

void GltfSkinnedInstance::setVisible(bool visible) {
    if (rootEntity_) rootEntity_->setActive(visible);
    for (Entity* part : partEntities_) part->setActive(visible);
}

// Zwalnia bufor kości i zapomina encje (encje usuwa scena).
void GltfSkinnedInstance::cleanup() {
    if (renderer_) {
        boneBuffer_.reset();
        renderer_ = nullptr;
    }
    model_ = nullptr;
    rootEntity_ = nullptr;
    partEntities_.clear();
    animTime_ = 0.0f;
}

} // namespace engine3d

