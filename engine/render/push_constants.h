#pragma once

/**
 * push_constants.h - jedno miejsce na układ push constants (małe dane "na obiekt" przesyłane do shadera
 * razem z poleceniem rysowania, bez bufora). Układ bajtów MUSI się zgadzać z blokiem [[vk::push_constant]]
 * w shaderze - stąd static_assert na rozmiar i komentarz, który shader odpowiada której strukturze.
 * Nowe pole: dopisać tu i w odpowiednich shaderach (ta sama kolejność, wyrównanie do 16 B dla wektorów).
 */
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

#include "core/math.h"
#include "render/render_types.h"

namespace engine3d {

/**
 * Dane "na polecenie rysowania" obiektu - w shaderach blok engine/shaders/shared/object/object_push.slang (moduł
 * importowany w default, G-Buffer, terrain, vegetation, particle, sprite, displacement). Tylko to, co różni się między
 * kolejnymi rysowaniami: macierz, numer rekordu materiału, instancing i przejście LOD. Parametry materiału
 * (kolor, tekstury, emisja, szkło, lakier, warstwy terenu...) leżą w buforze materiałów klatki (GpuMaterialData
 * niżej, binding 5 setu 0) - push constants mają tylko 128-256 B, a rekordów w buforze może być dowolnie dużo.
 */
struct ObjectPushConstants {
    Matrix4 model;                              // macierz świata obiektu
    uint32_t materialIndex = 0;                 // rekord w buforze materiałów klatki (RenderPacket::materialIndex)
    // Instancing (G-Buffer zwykłych siatek): useInstances != 0 - macierz obiektu z bufora instancji klatki
    // (binding 3 setu 0, shared/object/instancing.slang) pod indeksem instanceBase + numer instancji, a nie z pola model.
    uint32_t instanceBase = 0;
    uint32_t useInstances = 0;
    float lodFade = 0.0f;                       // przejście poziomów LOD (RenderPacket::lodFade, shared/object/lod_fade.slang)
};
static_assert(sizeof(ObjectPushConstants) == 80, "układ musi odpowiadać blokowi w shared/object/object_push.slang");

/**
 * Rekord materiału w buforze materiałów klatki (binding 5 setu 0) - w shaderach `MaterialData` w
 * shared/material/material_data.slang (ten sam układ, std430: wektory wyrównane do 16 B). Jeden rekord na każdy RÓŻNY
 * zestaw parametrów w klatce (renderer łączy paczki o tym samym materialBatchHash), więc 1000 drzew z jednym
 * materiałem zajmuje jeden rekord. Nowe pole materiału: tu, w MaterialData (HLSL) i w materialBatchHash.
 */
struct GpuMaterialData {
    std::array<float, 4> baseColorFactor{1, 1, 1, 1};   // kolor bazowy materiału
    float metallicFactor = 0.0f;
    float roughnessFactor = 1.0f;
    float bumpIntensity = 1.0f;                 // siła mapy normalnych
    float alphaMaskCutoff = 0.5f;               // próg odrzucania przezroczystości (alpha clipping)
    uint32_t baseColorTextureSet = 0;           // indeksy tekstur w tablicy bindless
    uint32_t physicalDescriptorTextureSet = 0;  // metallic-roughness (ORM)
    uint32_t normalTextureSet = 0;
    uint32_t occlusionTextureSet = 0;
    uint32_t emissiveTextureSet = 0;
    uint32_t heightTextureSet = 0;              // mapa wysokości materiału (paralaksa, przemieszczenie)
    float parallaxDepth = 0.0f;                 // głębokość paralaksy [świat], 0 - bez paralaksy
    float clearcoat = 0.0f;                     // siła warstwy lakieru, 0 - brak
    float clearcoatRoughness = 0.03f;           // chropowatość lakieru
    // --- teren (terrain.slang; zwykłe siatki mają tu zera) ---
    uint32_t terrainFlags = 0;                  // bity 0-7: liczba warstw do mieszania (0 - bez), bit 8: mapa wysokości
    float layerWorldSize = 1.0f;                // szerokość świata terenu (skala UV masek)
    uint32_t terrainHeightmapTextureSet = 0;    // teren teselowany: mapa wysokości
    float terrainScaleY = 0.0f;                 // teren: skala wysokości
    float tessellationFactor = 1.0f;            // teselacja terenu: podział krawędzi blisko kamery
    float tessellationEdgePixels = 8.0f;        // teselacja terenu: docelowa długość kawałka krawędzi na ekranie [px]
    uint32_t impostorCards = 0;                 // != 0: impostor - widać tylko prostokąt zwrócony do patrzącego
    // 12 warstw terenu: w każdym słowie indeks tekstury warstwy (młodsze 16 bitów) i maski przejścia (starsze).
    uint32_t layerTextureSets[kMaxTerrainLayers];
    // 48 liczb half (emisja, UV, szkło, triplanar, meszek, rozpraszanie, opalizacja, anizotropia, przemieszczenie)
    // w 24 słowach - układ w packMaterialParams (render_types.h), odczyt material*() w material_data.slang.
    uint32_t pack[kMaterialPackWords];
};
static_assert(kMaxTerrainLayers == 12 && kMaterialPackWords == 24, "uint4[3] i uint4[6] w shared/material/material_data.slang");
static_assert(sizeof(GpuMaterialData) == 240, "układ jak MaterialData w shared/material/material_data.slang");

/**
 * Dane jednej instancji w buforze instancji klatki (binding 3 setu 0) - w shaderach `InstanceData` w
 * shared/frame/instance_data.slang (czyta shared/object/instancing.slang i shared/object/lod_fade.slang). Pola, które różnią się między
 * obiektami jednej serii, muszą być TU, a nie w push constants (te są wspólne dla całego polecenia rysowania).
 */
struct GpuInstanceData {
    Matrix4 model;              // macierz świata obiektu
    float lodFade = 0.0f;       // przejście poziomów LOD obiektu (RenderPacket::lodFade) - per obiekt, nie per seria
    float pad[3] = {};          // wyrównanie do 16 B (float4 w HLSL) - miejsce na kolejne pola
};
static_assert(sizeof(GpuInstanceData) == 80, "układ jak InstanceData w shared/frame/instance_data.slang");

/** Mapa cieni zwykłych i animowanych siatek - w shaderach shared/object/shadow_push.slang. */
struct ShadowPushConstants {
    Matrix4 model;
    Matrix4 lightViewProj;                      // kaskada słońca albo światło lokalne
    float alphaCutoff;                          // > 0: odrzucanie przezroczystych pikseli (liście)
    uint32_t baseColorTextureSet;
    uint32_t instanceBase;                      // instancing jak w ObjectPushConstants
    uint32_t useInstances;
    uint32_t impostorCards;                     // != 0: impostor - cień rzuca tylko prostokąt zwrócony do światła
    uint32_t pad[3];                            // blok w shaderze ma rozmiar podzielny przez 16 B
};
static_assert(sizeof(ShadowPushConstants) == 160, "układ jak w shared/object/shadow_push.slang");

/** Cień terenu teselowanego (terrain_shadow.slang) - ta sama teselacja i wysokość co na ekranie. */
struct TerrainShadowPushConstants {
    Matrix4 model;
    Matrix4 lightViewProj;
    uint32_t heightmapTextureSet;
    float scaleY;
    float tessellationFactor;
    float layerWorldSize;
    float tessellationEdgePixels;
    float pad[3];
};
static_assert(sizeof(TerrainShadowPushConstants) == 160, "układ jak w terrain_shadow.slang");

// Cienie materiałów z przemieszczeniem (displacement_shadow.slang): macierze + numer rekordu materiału - wysokość,
// teselację i UV shader czyta z bufora materiałów (shared/material/material_data.slang), jak shader na ekranie.
struct DisplacementShadowPushConstants {
    Matrix4 model;
    Matrix4 lightViewProj;
    uint32_t materialIndex;
    uint32_t pad[3];
};
static_assert(sizeof(DisplacementShadowPushConstants) == 144, "układ jak w displacement_shadow.slang");

// Rekord materiału z paczki (indeksy tekstur są już ustalone przez renderer). Wołane raz na RÓŻNY materiał
// w klatce (Renderer: assignMaterialRecords), nie na paczkę.
// Nowe pole materiału = też w materialBatchHash niżej (inaczej paczki różniące się tym polem dostaną jeden rekord).
inline GpuMaterialData makeGpuMaterial(const RenderPacket& packet) {
    GpuMaterialData m{};
    m.baseColorFactor = packet.materialColor;
    m.metallicFactor = packet.metallicFactor;
    m.roughnessFactor = packet.roughnessFactor;
    m.bumpIntensity = packet.bumpIntensity;
    m.alphaMaskCutoff = packet.material ? packet.material->getAlphaCutoff() : 0.5f;
    m.baseColorTextureSet = packet.diffuseTextureIndex;
    m.physicalDescriptorTextureSet = packet.metallicRoughnessTextureIndex;
    m.normalTextureSet = packet.normalTextureIndex;
    m.occlusionTextureSet = packet.occlusionTextureIndex;
    m.emissiveTextureSet = packet.emissiveTextureIndex;
    m.heightTextureSet = packet.heightTextureIndex;
    m.parallaxDepth = packet.parallaxDepth;
    m.clearcoat = packet.shaderParams.clearcoat;
    m.clearcoatRoughness = packet.shaderParams.clearcoatRoughness;
    m.impostorCards = packet.shaderParams.impostorCards ? 1u : 0u;
    m.tessellationFactor = packet.tessellationFactor;
    m.tessellationEdgePixels = packet.tessellationEdgePixels;
    std::memcpy(m.pack, packet.shaderParams.packed.data(), sizeof(m.pack));
    for (uint32_t& layer : m.layerTextureSets) layer = 0;
    if (const TerrainSurface* t = packet.terrain.get()) {
        m.terrainFlags = (t->layerBlendEnabled ? std::min(t->layerCount, 255u) : 0u) | (t->heightmapEnabled ? 0x100u : 0u);
        m.layerWorldSize = t->layerWorldSize;
        for (uint32_t i = 0; i < kMaxTerrainLayers; ++i) {
            m.layerTextureSets[i] = (t->layerTextureIndices[i] & 0xFFFFu) | (t->layerMaskIndices[i] << 16);
        }
        m.terrainHeightmapTextureSet = t->heightmapTextureIndex;
        m.terrainScaleY = t->scaleY;
    }
    return m;
}

// Push constants obiektu: macierz, rekord materiału (ustalony przez renderer) i przejście LOD.
inline ObjectPushConstants makeObjectPush(const RenderPacket& packet) {
    ObjectPushConstants push{};
    push.model = packet.transform;
    push.materialIndex = packet.materialIndex;
    push.lodFade = packet.lodFade;
    return push;
}

// Skrót tych pól paczki, które makeGpuMaterial wpisuje do rekordu materiału (kolor, tekstury, parametry, teren).
// Ten sam skrót = ten sam rekord w buforze materiałów (jeden na wszystkie takie paczki), a paczki tej samej
// siatki z tym samym rekordem można narysować jednym poleceniem z instancjami (renderer_gbuffer_pass.cpp).
// Liczony z pól paczki, a nie z całego 240-bajtowego rekordu - jest kilka razy tańszy, a liczymy go dla każdej
// paczki co klatkę (w prepareRenderPacket, równolegle na wątkach).
// Teren porównujemy po adresie wspólnego TerrainSurface (ten sam teren = te same warstwy).
// Kolizja 64 bitów (różne dane, ten sam skrót) jest praktycznie niemożliwa; skutkiem byłby jeden obiekt
// z materiałem sąsiada przez jedną klatkę.
inline uint64_t materialBatchHash(const RenderPacket& packet) {
    uint64_t h = 0x9E3779B97F4A7C15ull;
    // Jeden krok: wymieszanie słowa 64-bitowego z dotychczasowym skrótem (mnożenie rozrzuca bity w górę).
    auto mix = [&h](uint64_t word) { h = (h ^ word) * 0xBF58476D1CE4E5B9ull; h ^= h >> 29; };
    // Dwie liczby 32-bitowe (float traktujemy jako bity - porównujemy dokładne wartości, jak memcmp).
    auto pair = [&mix](auto lo, auto hi) {
        uint32_t a, b;
        static_assert(sizeof(lo) == 4 && sizeof(hi) == 4);
        std::memcpy(&a, &lo, 4);
        std::memcpy(&b, &hi, 4);
        mix((static_cast<uint64_t>(b) << 32) | a);
    };
    pair(packet.materialColor[0], packet.materialColor[1]);
    pair(packet.materialColor[2], packet.materialColor[3]);
    pair(packet.metallicFactor, packet.roughnessFactor);
    pair(packet.bumpIntensity, packet.diffuseTextureIndex);
    pair(packet.metallicRoughnessTextureIndex, packet.normalTextureIndex);
    pair(packet.occlusionTextureIndex, packet.emissiveTextureIndex);
    // lodFade celowo pominięte: w serii instancji każdy obiekt ma własny (GpuInstanceData::lodFade).
    pair(packet.material ? packet.material->getAlphaCutoff() : 0.5f, packet.shaderParams.impostorCards ? 1.0f : 0.0f);
    pair(packet.tessellationFactor, packet.tessellationEdgePixels);
    pair(packet.heightTextureIndex, packet.parallaxDepth);
    pair(packet.shaderParams.clearcoat, packet.shaderParams.clearcoatRoughness);
    for (size_t i = 0; i < packet.shaderParams.packed.size(); i += 2) {
        pair(packet.shaderParams.packed[i], packet.shaderParams.packed[i + 1]);
    }
    mix(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(packet.terrain.get())));
    h ^= h >> 32;
    h *= 0x94D049BB133111EBull;
    return h ^ (h >> 29);
}

} // namespace engine3d
