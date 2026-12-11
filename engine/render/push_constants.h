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
    // Teren: bity 0-7 - liczba warstw do mieszania (0 - bez mieszania), bit 8 - mapa wysokości włączona.
    // Jedno pole zamiast trzech - zwolnione miejsce zajął lakier (clearcoat, clearcoatRoughness).
    uint32_t terrainFlags;
    float clearcoat;                            // siła warstwy lakieru (Material::clearcoat), 0 - brak
    float layerWorldSize;
    // Teren: 12 warstw, w każdym uint dwa indeksy bindless po 16 bitów: tekstura warstwy (młodsze bity) i maska
    // przejścia (starsze) - uint4[3] w HLSL. Limit bindless (1024) mieści się w 16 bitach z dużym zapasem.
    // Zwykłe siatki: słowa 12..23 pakietu parametrów materiału (packMaterialParams).
    uint32_t layerTextureSets[3][4];
    // Parametry materiału dla zwykłych siatek (Material -> MaterialShaderParams, render_types.h):
    // 24 liczby half (emisja, UV, szkło, triplanar, meszek, rozpraszanie, opalizacja) - układ w packMaterialParams.
    uint32_t materialPack[12];
    uint32_t heightmapTextureSet;               // teren teselowany (terrain.hlsl); zwykłe siatki - mapa wysokości paralaksy
    float scaleY;                               // teren - skala wysokości; zwykłe siatki - głębokość paralaksy [świat]
    float tessellationFactor;                   // teselacja: podział krawędzi blisko kamery (poziom T w 06_terrain)
    float clearcoatRoughness;                   // chropowatość lakieru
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

// Cienie materiałów z przemieszczeniem (displacement_shadow.hlsl): macierze + słowa pakietu parametrów materiału
// (MaterialShaderParams::packed) bez rozpakowywania - shader czyta z nich liczby half jak materialHalf2.
struct DisplacementShadowPushConstants {
    Matrix4 model;
    Matrix4 lightViewProj;
    uint32_t heightTextureSet;
    uint32_t displacementPacked;    // słowo [13]: wysokość, poziom środka
    uint32_t tessellationPacked;    // słowo [14]: piksele krawędzi, maks. podział
    uint32_t uvScalePacked;         // słowo [2]
    uint32_t uvOffsetPacked;        // słowo [3]
    uint32_t pad[3];
};
static_assert(sizeof(DisplacementShadowPushConstants) == 160, "układ jak w displacement_shadow.hlsl");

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
    static_assert(sizeof(push.materialPack) + sizeof(push.layerTextureSets) == kMaterialPackWords * sizeof(uint32_t));
    std::memcpy(push.materialPack, packet.shaderParams.packed.data(), sizeof(push.materialPack));
    push.clearcoat = packet.shaderParams.clearcoat;
    push.clearcoatRoughness = packet.shaderParams.clearcoatRoughness;
    if (const TerrainSurface* t = packet.terrain.get()) {
        push.terrainFlags = (t->layerBlendEnabled ? std::min(t->layerCount, 255u) : 0u) | (t->heightmapEnabled ? 0x100u : 0u);
        push.layerWorldSize = t->layerWorldSize;
        for (uint32_t i = 0; i < kMaxTerrainLayers; ++i) {
            push.layerTextureSets[i / 4][i % 4] = (t->layerTextureIndices[i] & 0xFFFFu) | (t->layerMaskIndices[i] << 16);
        }
        push.heightmapTextureSet = t->heightmapTextureIndex;
        push.scaleY = t->scaleY;
    } else {
        // Zwykła siatka: te same pola niosą mapę wysokości paralaksy i głębokość jej reliefu (material_sampling.hlsl).
        push.layerWorldSize = 1.0f;
        push.heightmapTextureSet = packet.heightTextureIndex;
        push.scaleY = packet.parallaxDepth;
        // Pola warstw terenu niosą dalsze słowa pakietu parametrów materiału (anizotropia...).
        std::memcpy(push.layerTextureSets, packet.shaderParams.packed.data() + 12, sizeof(push.layerTextureSets));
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
