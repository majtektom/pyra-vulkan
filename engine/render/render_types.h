#pragma once

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>
#include "core/asset_registry.h"
#include "core/math.h"
#include "core/half_float.h"
#include "core/types.h"

namespace engine3d {

constexpr uint32_t kMaxTerrainLayers = 12;

struct VulkanPipeline {
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
};

/**
 * Parametry materiału dla shaderów zwykłych siatek ponad podstawowe PBR (pola Material: emisja, UV, szkło,
 * triplanar, lakier, meszek, rozpraszanie podpowierzchniowe, opalizacja). Wartości domyślne niczego nie zmieniają.
 * Do shadera trafiają spakowane jako liczby 16-bitowe (packMaterialParams) - rekord materiału w buforze (GpuMaterialData::pack).
 */
struct MaterialParamValues {
    std::array<float, 3> emissive{0.0f, 0.0f, 0.0f};   // stała emisja (kolor * siła)
    std::array<float, 3> emissiveTexture{1.0f, 1.0f, 1.0f};  // mnożnik mapy emisji (barwa * siła)
    std::array<float, 2> uvScale{1.0f, 1.0f};
    std::array<float, 2> uvOffset{0.0f, 0.0f};
    std::array<float, 2> uvScroll{0.0f, 0.0f};          // przesuwanie UV w czasie (powtórzenia na sekundę)
    float transmission = 0.0f;                          // szkło
    float ior = 1.5f;
    float refractionStrength = 1.0f;
    float triplanarScale = 0.0f;
    float dispersion = 0.0f;                            // rozszczepienie światła w szkle
    float subsurface = 0.0f;                            // rozpraszanie podpowierzchniowe (wosk, skóra, jadeit)
    std::array<float, 3> sheenColor{0.0f, 0.0f, 0.0f};  // meszek tkaniny (aksamit)
    float sheenRoughness = 0.5f;
    float iridescence = 0.0f;                           // opalizacja (cienka warstwa: bańka, plama oleju)
    float iridescenceThickness = 400.0f;                // grubość warstwy w nanometrach
    float anisotropy = 0.0f;                            // metal szczotkowany: siła 0..1
    float anisotropyRotation = 0.0f;                    // obrót kierunku odblasku względem osi u tekstury [rad]
    float displacementHeight = 0.0f;                    // przemieszczenie z teselacją [jednostki świata]
    float displacementMidLevel = 0.5f;                  // wysokość z mapy, która zostaje na siatce
    float tessellationEdgePixels = 8.0f;                // docelowa długość krawędzi po podziale [piksele]
    float tessellationMaxFactor = 16.0f;                // najwięcej kawałków na krawędź
};

// Liczba słów pakietu parametrów w rekordzie materiału (GpuMaterialData::pack, push_constants.h). Liczby half
// zostały z czasów, gdy pakiet mieścił się w push constants; w buforze materiałów miejsca jest dość, więc
// nowe parametry można dopisywać kolejnymi słowami (wolne: 15..23) albo powiększyć tablicę.
inline constexpr size_t kMaterialPackWords = 24;

// Układ słów (uint4[6] pack w shared/material/material_data.slang), w każdym dwie liczby half:
//   [0] emisja r,g  [1] emisja b, mapa emisji r  [2] skala UV  [3] przesunięcie UV
//   [4] przesuwanie UV  [5] przepuszczalność, IOR  [6] siła załamania, triplanar  [7] rozszczepienie, rozpraszanie
//   [8] meszek r,g  [9] meszek b, chropowatość meszku  [10] opalizacja, grubość warstwy  [11] mapa emisji g,b
//   [12] anizotropia, jej obrót
//   [13] przemieszczenie, poziom środka  [14] piksele krawędzi, maks. podział  [15..23] wolne.
constexpr std::array<uint32_t, kMaterialPackWords> packMaterialParams(const MaterialParamValues& v) {
    return {packHalf2(v.emissive[0], v.emissive[1]), packHalf2(v.emissive[2], v.emissiveTexture[0]),
            packHalf2(v.uvScale[0], v.uvScale[1]), packHalf2(v.uvOffset[0], v.uvOffset[1]),
            packHalf2(v.uvScroll[0], v.uvScroll[1]), packHalf2(v.transmission, v.ior),
            packHalf2(v.refractionStrength, v.triplanarScale), packHalf2(v.dispersion, v.subsurface),
            packHalf2(v.sheenColor[0], v.sheenColor[1]), packHalf2(v.sheenColor[2], v.sheenRoughness),
            packHalf2(v.iridescence, v.iridescenceThickness), packHalf2(v.emissiveTexture[1], v.emissiveTexture[2]),
            packHalf2(v.anisotropy, v.anisotropyRotation), packHalf2(v.displacementHeight, v.displacementMidLevel),
            packHalf2(v.tessellationEdgePixels, v.tessellationMaxFactor)};
}

struct MaterialShaderParams {
    std::array<uint32_t, kMaterialPackWords> packed = packMaterialParams({});
    float clearcoat = 0.0f;                 // lakier: siła i chropowatość (osobne pola rekordu materiału)
    float clearcoatRoughness = 0.03f;
    bool transmissive = false;              // szkło - renderer musi zrobić kopię koloru sceny
    // Meszek / rozpraszanie / opalizacja / anizotropia nie mieszczą się w G-Bufferze - nieprzezroczysty obiekt z nimi
    // rysuje przebieg forward (OpaquePass) pełnym shaderem materiału, zamiast zapisu G-Buffera i deferred.
    bool forwardShading = false;
    bool impostorCards = false;             // prostokąty impostora (Material::impostorCards)
};

class MaterialInstance {
public:
    virtual ~MaterialInstance() = default;
    virtual const VulkanPipeline& getPipeline() const = 0;
    virtual bool isTransparent() const = 0;
    virtual TextureHandle getDiffuseHandle() const = 0;
    virtual float getBumpIntensity() const = 0;
    virtual std::array<float,4> getColor() const = 0;
    virtual int getRenderPriority() const = 0;
    virtual float getMetallicFactor() const = 0;
    virtual float getRoughnessFactor() const = 0;
    virtual float getAlphaCutoff() const { return 0.5f; }
    virtual TextureHandle getMetallicRoughnessHandle() const = 0;
    virtual TextureHandle getOcclusionHandle() const = 0;
    virtual TextureHandle getEmissiveHandle() const = 0;
    virtual TextureHandle getNormalHandle() const = 0;
    // Paralaksa (Material::heightMapHandle / parallaxDepth).
    virtual TextureHandle getHeightMapHandle() const { return {}; }
    virtual float getParallaxDepth() const { return 0.0f; }
    // Przemieszczenie z teselacją (Material::displacementHeight) - renderer powiększa granice i wybiera potok cieni.
    virtual float getDisplacementHeight() const { return 0.0f; }
    // Materiał z teselacją (relief albo samo wygładzanie Phonga) - cień liczy potok "displacement_shadow".
    virtual bool isTessellated() const { return false; }
    // Potok "tylko głębokość" dla przezroczystych materiałów z depthPrepass (nullptr = brak prepassu).
    virtual const VulkanPipeline* getDepthPrepassPipeline() const { return nullptr; }
    // Materiał dwustronny (Material::cullMode = Disabled): rysowane obie strony trójkąta, tylna z odwróconą normalną (shader).
    virtual bool isDoubleSided() const { return false; }
    // Emisja, transformacja UV, szkło i mapowanie trójplanarne (domyślnie wyłączone).
    virtual MaterialShaderParams getShaderParams() const { return {}; }
};

// G-Buffer (rendering odroczony), 28 bajtów na piksel:
//   0 - albedo + metaliczność: RGBA8 sRGB (barwa w 8 bitach jak tekstury, sRGB - bez pasów w ciemnych barwach),
//   1 - normalna + chropowatość, 2 - AO + świecenie (> 1 - bloom): RGBA16F,
//   3 - głębokość w układzie kamery + lakier: R32G32F. Pozycję świata odtwarza się z głębokości i promienia piksela
//       (gbufferWorldPosition w shared/material/gbuffer_output.slang). Musi być pełny float - pozycja w 16 bitach przy
//       współrzędnych ~300 dawała shadow acne; dawniej osobna tekstura RGBA32F (16 B) z całą pozycją.
constexpr int kGBufferAttachmentCount = 4;
// Format celu G-Buffera o numerze attachment (0..3) - wspólny dla tworzenia obrazów i potoków zapisujących G-Buffer.
inline VkFormat gbufferAttachmentFormat(int attachment) {
    if (attachment == 0) return VK_FORMAT_R8G8B8A8_SRGB;
    if (attachment == 3) return VK_FORMAT_R32G32_SFLOAT;
    return VK_FORMAT_R16G16B16A16_SFLOAT;
}

/**
 * Powierzchnia terenu: warstwy tekstur i mapa wysokości. Jedna na teren (albo siatkę z warstwami), wspólna
 * dla wszystkich jego paczek - paczka trzyma tylko wskaźnik, zamiast kopiować ~300 B danych w każdej klatce.
 * Indeksy bindless (część "uzupełnia renderer") ustala Renderer raz na klatkę na wątku renderowania.
 */
struct TerrainSurface {
    bool layerBlendEnabled = false;
    uint32_t layerCount = 0;
    std::array<TextureHandle, kMaxTerrainLayers> layerTextureHandles{};
    std::array<TextureHandle, kMaxTerrainLayers> layerMaskHandles{};
    float layerWorldSize = 1.0f;
    TextureHandle heightmapTextureHandle{};
    bool heightmapEnabled = false;
    float scaleY = 1.0f;
    // uzupełnia renderer:
    std::array<uint32_t, kMaxTerrainLayers> layerTextureIndices{};
    std::array<uint32_t, kMaxTerrainLayers> layerMaskIndices{};
    uint32_t heightmapTextureIndex = 0;
};

// Uproszczona wersja siatki: fragment tego samego bufora indeksów i jej błąd (render/mesh_detail.h).
struct MeshDetailLevel {
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
    float error = 0.0f;   // różnica od oryginału [jednostki siatki]
};
constexpr uint32_t kMaxMeshDetailLevels = 3;

// Uproszczone wersje jednej siatki, od najdokładniejszej. Osobno do cieni pełnych obiektów: tam liczy się sam kształt
// (shapeOnly w core/mesh_simplify.h), więc są prostsze, a pierwsza to cała siatka ze sklejonymi szwami (błąd 0).
struct MeshDetail {
    std::array<MeshDetailLevel, kMaxMeshDetailLevels> look{};
    uint32_t lookCount = 0;
    std::array<MeshDetailLevel, kMaxMeshDetailLevels + 1> shape{};
    uint32_t shapeCount = 0;
};

struct RenderPacket {
    VkBuffer vertexBuffer;
    VkBuffer indexBuffer;
    VkBuffer skinVertexBuffer = VK_NULL_HANDLE;
    VkBuffer instanceBuffer = VK_NULL_HANDLE;
    uint32_t instanceCount = 0;
    uint32_t indexCount;
    MeshDetail detail;   // uproszczone wersje siatki (MeshManager::loadDetailedMesh); wybiera je detailRange
    float detailErrorScale = 1.0f;   // jednostka siatki w jednostkach świata (skala obiektu i kości)
    uint32_t vertexCount = 0;   // wierzchołków w buforze (budowa BVH śledzenia promieni; 0 - nieznana, bez RT)
    Matrix4 transform;
    std::shared_ptr<MaterialInstance> material;
    MaterialHandle materialHandle{};
    TextureHandle diffuseTextureHandle{};
    uint32_t diffuseTextureIndex = 0;
    TextureHandle normalTextureHandle{};
    uint32_t normalTextureIndex = 0;
    TextureHandle metallicRoughnessTextureHandle{};
    uint32_t metallicRoughnessTextureIndex = 0;
    TextureHandle occlusionTextureHandle{};
    uint32_t occlusionTextureIndex = 0;
    TextureHandle emissiveTextureHandle{};
    uint32_t emissiveTextureIndex = 0;
    TextureHandle heightTextureHandle{};       // paralaksa: mapa wysokości materiału
    uint32_t heightTextureIndex = 0;
    float parallaxDepth = 0.0f;                // głębokość reliefu [jednostki świata], 0 - bez paralaksy
    float displacementHeight = 0.0f;           // przemieszczenie z teselacją [jednostki świata], 0 - brak
    bool tessellated = false;                  // teselacja (relief lub wygładzanie) - potok cieni "displacement_shadow"
    std::shared_ptr<TerrainSurface> terrain;   // teren / siatka z warstwami tekstur (nullptr - zwykła siatka)
    float bumpIntensity = 1.0f;
    float metallicFactor = 0.0f;
    float roughnessFactor = 1.0f;
    std::array<float,4> materialColor{1,1,1,1};
    MaterialShaderParams shaderParams;         // emisja, UV, szkło, triplanar (z MaterialInstance::getShaderParams)
    float tessellationFactor = 1.0f;
    float tessellationEdgePixels = 8.0f;       // teren: docelowa długość kawałka krawędzi na ekranie [px] (terrainEdgeTess)
    VkBuffer boneBuffer = VK_NULL_HANDLE;      // animacja szkieletowa: UBO z macierzami kości (push descriptor)
    VkDeviceSize boneOffset = 0;
    VkDeviceSize boneRange = 0;
    float distanceToCamera = 0.0f;
    // Płynne przejście poziomów szczegółów (MeshComponent::lods): 0 - bez ditheringu; t > 0 - rysowany ułamek t
    // pikseli (poziom, który się pojawia); -t - dopełnienie (poziom, który znika). shared/object/lod_fade.slang.
    float lodFade = 0.0f;
    // Rekord materiału w buforze materiałów klatki (push_constants.h: GpuMaterialData). materialHash - skrót pól
    // materiału (materialBatchHash, liczony w prepareRenderPacket), materialIndex - numer rekordu, ustala go
    // renderer na początku klatki (assignMaterialRecords) - paczki o tym samym skrócie dzielą jeden rekord.
    uint64_t materialHash = 0;
    uint32_t materialIndex = 0;
    int renderPriority = 0;
    float windTime = 0.0f;
    float windStrength = 0.0f;
    bool forwardOpaquePass = false;
    // Własny shader materiału, który zapisuje G-Buffer (np. teren z teselacją) - rysowany w przebiegu G-Buffer
    // swoim potokiem; oświetlenie, cienie i mgłę liczy dla niego przebieg deferred.
    bool gbufferMaterialPass = false;
    bool castShadows = true;
    bool closedMesh = false;   // zamknięta bryła (isClosedMesh) - tylnych ścian nie widać, chyba że przez dziury z alfy
    bool doubleSided = false;   // materiał dwustronny - wspólny potok G-Buffera w wersji bez odrzucania tylnych ścian
    // Tylko do mapy cieni (nie jest rysowana na ekranie) - np. teren poza kadrem, który rzuca cień w kadr.
    bool shadowOnly = false;
    // Prostopadłościan otaczający w układzie świata (false = nieznany, np. instancje) - do dopasowania cieni.
    bool hasBounds = false;
    Vec3 boundsMin{}, boundsMax{};

    bool layerBlendEnabled() const { return terrain && terrain->layerBlendEnabled; }
    bool heightmapEnabled() const { return terrain && terrain->heightmapEnabled; }
};

// Największe rozciągnięcie, jakie daje macierz (długość najdłuższej osi) - ile jednostek świata ma jednostka siatki.
inline float maxAxisScale(const Matrix4& m) {
    const auto& v = m.values;
    return std::sqrt(std::max({dot(Vec3{v[0], v[1], v[2]}, Vec3{v[0], v[1], v[2]}), dot(Vec3{v[4], v[5], v[6]}, Vec3{v[4], v[5], v[6]}),
                               dot(Vec3{v[8], v[9], v[10]}, Vec3{v[8], v[9], v[10]})}));
}

// Granice w świecie: 8 narożników lokalnego prostopadłościanu przekształconych macierzą.
inline void transformBounds(const Matrix4& m, const Vec3& localMin, const Vec3& localMax, Vec3& outMin, Vec3& outMax) {
    outMin = {1e30f, 1e30f, 1e30f};
    outMax = {-1e30f, -1e30f, -1e30f};
    for (int i = 0; i < 8; ++i) {
        const Vec3 c{(i & 1) ? localMax.x : localMin.x, (i & 2) ? localMax.y : localMin.y, (i & 4) ? localMax.z : localMin.z};
        const Vec3 w = transformPoint(m, c);
        outMin = {std::min(outMin.x, w.x), std::min(outMin.y, w.y), std::min(outMin.z, w.z)};
        outMax = {std::max(outMax.x, w.x), std::max(outMax.y, w.y), std::max(outMax.z, w.z)};
    }
}

struct RenderView {
    Matrix4 view;
    Matrix4 projection;
    Vec3 cameraPosition;
    Vec3 cameraRight;
    Vec3 cameraUp;
};

class MeshManager;

} // namespace engine3d
