#pragma once

/**
 * push_constants.h - jedno miejsce na układ push constants (małe dane "na obiekt" przesyłane do shadera
 * razem z poleceniem rysowania, bez bufora). Układ bajtów MUSI się zgadzać z blokiem [[vk::push_constant]]
 * w shaderze - stąd static_assert na rozmiar i komentarz, który shader odpowiada której strukturze.
 * Nowe pole: dopisać tu i w odpowiednich shaderach (ta sama kolejność, wyrównanie do 16 B dla wektorów).
 */
#include <array>
#include <cstdint>
#include <cstring>

#include "core/math.h"
#include "render/render_types.h"

namespace engine3d {

/**
 * Materiał obiektu - w shaderach blok assets/shaders/shared/material_push.hlsl (include w default, G-Buffer,
 * terrain, vegetation, particle, sprite). Nowe pole: tu i w tym jednym pliku.
 * Zakres push constants w layoutach potoków: 256 B.
 */
struct MaterialPushConstants {
    Matrix4 model;                              // macierz świata obiektu
    std::array<float, 4> baseColorFactor;       // kolor bazowy materiału
    float metallicFactor;
    float roughnessFactor;
    float bumpIntensity;                        // siła mapy normalnych
    uint32_t baseColorTextureSet;               // indeksy tekstur w tablicy bindless
    uint32_t physicalDescriptorTextureSet;      // metallic-roughness
    uint32_t normalTextureSet;
    uint32_t occlusionTextureSet;
    uint32_t emissiveTextureSet;
    float alphaMaskCutoff;                      // próg odrzucania przezroczystości (alpha clipping)
    uint32_t layerBlendEnabled;                 // teren: mieszanie warstw tekstur
    uint32_t layerCount;
    float layerWorldSize;
    uint32_t layerBaseTextureSets[3][4];        // uint4[3] w HLSL - 12 warstw
    uint32_t layerMaskTextureSets[3][4];
    uint32_t heightmapTextureSet;               // teren teselowany (terrain.hlsl)
    float scaleY;
    float tessellationFactor;                   // teselacja: podział krawędzi blisko kamery (poziom T w 06_terrain)
    uint32_t heightmapEnabled;
    float tessellationDistance;                 // do tej odległości od kamery pełna teselacja, dalej maleje (terrainEdgeTess)
    // Instancing (G-Buffer zwykłych siatek): useInstances != 0 - macierz obiektu z bufora instancji klatki
    // (binding 3 setu 0, shared/instancing.hlsl) pod indeksem instanceBase + numer instancji, a nie z pola model.
    uint32_t instanceBase;
    uint32_t useInstances;
    float lodFade;                              // przejście poziomów LOD (RenderPacket::lodFade, shared/lod_fade.hlsl)
};
static_assert(sizeof(MaterialPushConstants) == 256, "układ musi odpowiadać blokowi push constants w shaderach");
static_assert(sizeof(MaterialPushConstants) <= 256, "zakres push constants w layoutach potoków to 256 B");

/**
 * Dane jednej instancji w buforze instancji klatki (binding 3 setu 0) - w shaderach `InstanceData` w
 * shared/globals.hlsl (czyta shared/instancing.hlsl i shared/lod_fade.hlsl). Pola, które różnią się między
 * obiektami jednej serii, muszą być TU, a nie w push constants (te są wspólne dla całego polecenia rysowania).
 */
struct GpuInstanceData {
    Matrix4 model;              // macierz świata obiektu
    float lodFade = 0.0f;       // przejście poziomów LOD obiektu (RenderPacket::lodFade) - per obiekt, nie per seria
    float pad[3] = {};          // wyrównanie do 16 B (float4 w HLSL) - miejsce na kolejne pola
};
static_assert(sizeof(GpuInstanceData) == 80, "układ jak InstanceData w shared/globals.hlsl");

/** Mapa cieni zwykłych i animowanych siatek - w shaderach shared/shadow_push.hlsl. */
struct ShadowPushConstants {
    Matrix4 model;
    Matrix4 lightViewProj;                      // kaskada słońca albo światło lokalne
    float alphaCutoff;                          // > 0: odrzucanie przezroczystych pikseli (liście)
    uint32_t baseColorTextureSet;
    uint32_t instanceBase;                      // instancing jak w MaterialPushConstants
    uint32_t useInstances;
};
static_assert(sizeof(ShadowPushConstants) == 144, "układ jak w shared/shadow_push.hlsl");

/** Cień terenu teselowanego (terrain_shadow.hlsl) - ta sama teselacja i wysokość co na ekranie. */
struct TerrainShadowPushConstants {
    Matrix4 model;
    Matrix4 lightViewProj;
    uint32_t heightmapTextureSet;
    float scaleY;
    float tessellationFactor;
    float layerWorldSize;
    float tessellationDistance;
    float pad[3];
};
static_assert(sizeof(TerrainShadowPushConstants) == 160, "układ jak w terrain_shadow.hlsl");

// Wypełnia push constants materiału z paczki (indeksy tekstur są już ustalone przez renderer).
// Nowe pole materiału = też w materialBatchHash niżej (inaczej instancing połączy paczki różniące się tym polem).
inline MaterialPushConstants makeMaterialPush(const RenderPacket& packet) {
    MaterialPushConstants push{};
    push.model = packet.transform;
    push.baseColorFactor = packet.materialColor;
    push.metallicFactor = packet.metallicFactor;
    push.roughnessFactor = packet.roughnessFactor;
    push.bumpIntensity = packet.bumpIntensity;
    push.baseColorTextureSet = packet.diffuseTextureIndex;
    push.physicalDescriptorTextureSet = packet.metallicRoughnessTextureIndex;
    push.normalTextureSet = packet.normalTextureIndex;
    push.occlusionTextureSet = packet.occlusionTextureIndex;
    push.emissiveTextureSet = packet.emissiveTextureIndex;
    push.alphaMaskCutoff = packet.material ? packet.material->getAlphaCutoff() : 0.5f;
    push.tessellationFactor = packet.tessellationFactor;
    push.tessellationDistance = packet.tessellationDistance;
    push.lodFade = packet.lodFade;
    if (const TerrainSurface* t = packet.terrain.get()) {
        push.layerBlendEnabled = t->layerBlendEnabled ? 1u : 0u;
        push.layerCount = t->layerCount;
        push.layerWorldSize = t->layerWorldSize;
        for (uint32_t i = 0; i < kMaxTerrainLayers; ++i) {
            push.layerBaseTextureSets[i / 4][i % 4] = t->layerTextureIndices[i];
            push.layerMaskTextureSets[i / 4][i % 4] = t->layerMaskIndices[i];
        }
        push.heightmapTextureSet = t->heightmapTextureIndex;
        push.scaleY = t->scaleY;
        push.heightmapEnabled = t->heightmapEnabled ? 1u : 0u;
    } else {
        push.layerWorldSize = 1.0f;
        push.scaleY = 1.0f;
    }
    return push;
}

// Skrót tych pól paczki, które makeMaterialPush wpisuje do push constants POZA macierzą obiektu i lodFade
// (kolor, tekstury, parametry, teren) - obie te wartości seria instancji bierze z GpuInstanceData. Ten sam skrót = te same push constants materiału, więc paczki tej samej
// siatki można narysować jednym poleceniem z instancjami (renderer_gbuffer_pass.cpp). Liczony z pól paczki,
// a nie z całej 256-bajtowej struktury - jest ok. 5 razy tańszy, a renderer liczy go dla każdej paczki co klatkę.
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
    pair(packet.material ? packet.material->getAlphaCutoff() : 0.5f, 0.0f);
    pair(packet.tessellationFactor, packet.tessellationDistance);
    mix(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(packet.terrain.get())));
    h ^= h >> 32;
    h *= 0x94D049BB133111EBull;
    return h ^ (h >> 29);
}

} // namespace engine3d
