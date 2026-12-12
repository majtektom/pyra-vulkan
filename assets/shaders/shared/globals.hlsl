#ifndef SHARED_GLOBALS_HLSL
#define SHARED_GLOBALS_HLSL

// =====================================================================================
// Wspólne dane wszystkich shaderów (set 0): bufor jednolity klatki, tablica tekstur bindless i jej sampler.
//
// JEDNO miejsce deklaracji - każdy shader dołącza ten plik zamiast kopiować cbuffer. Nowe pole UBO:
// dopisać na końcu tutaj ORAZ w struct GlobalUBO w engine/render/renderer_core.cpp (ta sama kolejność).
// Pola skalarne (float, uint) układają się w HLSL i C++ tak samo; float4/float4x4 wyrównane do 16 bajtów.
// =====================================================================================

#include "shared/light_types.hlsl"

cbuffer GlobalUniformBufferObject : register(b0, space0)
{
    column_major float4x4 view;          // świat -> kamera
    column_major float4x4 proj;          // kamera -> ekran (rzutowanie)
    column_major float4x4 invViewProj;   // ekran -> świat (odtwarzanie pozycji z głębokości)
    float4 camRight;                     // wektory kamery w przestrzeni świata (cząsteczki, sprite'y zwrócone do kamery)
    float4 camUp;
    float4 cameraPos;
    float4 ambientColor;
    float ambientStrength;
    uint lightingEnabled;
    uint lightCount;
    uint shadowsEnabled;
    float4 ambientGroundColor;           // otoczenie od ziemi (ambient hemisferyczny); ambientColor = od nieba
    LightData lights[16];
    float4 directionalShadowSplits;      // granice kaskad cieni słońca
    uint directionalShadowCascadeCount;
    uint shadowFilterQuality;            // 0 = 1 próbka, 1 = 4 (namiot 3x3), 2 = 9 blisko / 4 dalej
    float2 shadowPadding;
    float4 fogColor;                     // mgła odległości
    float fogStart;
    float fogEnd;
    float fogDensity;
    uint fogEnabled;
    float windTime;                      // wiatr (roślinność)
    float windStrength;
    float fowOriginX;                    // mgła wojny (shared/fog_of_war.hlsl)
    float fowOriginZ;
    float fowSize;
    float fowExplored;
    uint fowEnabled;
    uint fowTextureIndex;                // tekstura widoczności bieżącej klatki w tablicy bindless
    uint aoEnabled;                      // GTAO (ao/gtao.hlsl): 1 - włączone, 2 - podgląd samego AO (ENGINE_AO_DEBUG)
    uint aoTextureIndex;                 // wynik GTAO bieżącej klatki w tablicy bindless (połowa rozdzielczości)
    float aoTexelX;                      // 1 / szerokość i 1 / wysokość obrazu AO
    float aoTexelY;
    uint sceneColorTextureIndex;         // kopia koloru sceny sprzed przezroczystych (szkło, woda) w bindless
    float screenTexelX;                  // 1 / szerokość i 1 / wysokość obrazu sceny
    float screenTexelY;
    float timeSeconds;                   // sekundy od startu renderera (przesuwanie UV materiałów)
    uint iblEnabled;                     // 1 - odbicia z mapy otoczenia environmentMap (renderer_ibl.cpp), 0 - przybliżenie
    float iblMaxLod;                     // ostatni poziom mip mapy otoczenia (= chropowatość 1)
    float iblIntensity;                  // mnożnik jasności odbić otoczenia
    uint ambientShIndex;                 // 9 współczynników SH nieba w bindless (renderer_ibl.cpp); 0xFFFFFFFF - otoczenie
                                         // hemisferyczne z ambientColor/ambientGroundColor
};

// Tablica wszystkich tekstur (bindless) - indeksy przychodzą w push constants / UBO.
SamplerState globalSampler : register(s1, space0);
Texture2D textures[] : register(t1, space0);

// Tablica map cieni (kaskady słońca + atlas świateł lokalnych) - dla shaderów forward (przezroczyste, woda).
// Przebieg deferred ma tę samą mapę we własnym zestawie (set 1) i przekazuje ją do shadeSurface().
[[vk::binding(2, 0)]] Texture2DArray<float> globalShadowMap;
[[vk::binding(2, 0)]] SamplerComparisonState globalShadowSampler;

// Mapa otoczenia do odbić (IBL): niebo przechwycone co kilka klatek do sześcianu i rozmyte - poziom mip = chropowatość
// (renderer_ibl.cpp, ibl/ibl_prefilter.hlsl). Czyta ją environmentSpecular w surface_lighting.hlsl, gdy iblEnabled.
[[vk::binding(4, 0)]] TextureCube<float4> environmentMap;
[[vk::binding(4, 0)]] SamplerState environmentSampler;

// Dane obiektów rysowanych instancjami (jedno polecenie rysowania na wiele kopii tej samej siatki - las, trawa).
// Wypełnia renderer co klatkę (osobny bufor na każdą klatkę w locie); czyta shared/instancing.hlsl i lod_fade.hlsl.
// Układ = GpuInstanceData w render/push_constants.h (80 B).
struct InstanceData
{
    column_major float4x4 model;
    float4 extra;               // x - lodFade obiektu (przejście poziomów szczegółów), yzw - wolne
};
[[vk::binding(3, 0)]] StructuredBuffer<InstanceData> instanceData;

#endif
