#ifndef SHARED_MATERIAL_PUSH_HLSL
#define SHARED_MATERIAL_PUSH_HLSL

// Push constants materiału - małe dane "na obiekt" wysyłane razem z poleceniem rysowania.
// Układ bajtów = struktura MaterialPushConstants w engine/render/push_constants.h (256 B) - nowe pole
// dopisujemy w OBU miejscach, w tej samej kolejności. Jeden blok dla wszystkich shaderów materiałów
// (default, G-Buffer, teren, roślinność, cząsteczki, sprite'y); pola terenu inne shadery po prostu pomijają.
[[vk::push_constant]]
cbuffer PushConstants
{
    column_major float4x4 model;            // macierz świata obiektu
    float4 baseColorFactor;                 // kolor bazowy materiału
    float metallicFactor;
    float roughnessFactor;
    float bumpIntensity;                    // siła mapy normalnych
    uint baseColorTextureSet;               // indeksy tekstur w tablicy bindless
    uint physicalDescriptorTextureSet;      // metallic-roughness
    uint normalTextureSet;
    uint occlusionTextureSet;
    uint emissiveTextureSet;
    float alphaMaskCutoff;                  // próg odrzucania przezroczystości (alpha clipping)
    // --- teren ---
    uint terrainFlags;                      // teren: bity 0-7 liczba warstw do mieszania (0 - bez), bit 8 - mapa wysokości
    float clearcoat;                        // siła warstwy lakieru (0 - brak)
    float layerWorldSize;                   // szerokość świata terenu (skala UV masek)
    // 12 warstw: w każdym uint indeks tekstury warstwy (młodsze 16 bitów) i maski przejścia (starsze 16 bitów)
    // - odczyt funkcjami layerBaseTextureSet / layerMaskTextureSet niżej. Zwykłe siatki: słowa 12..23 pakietu
    // parametrów materiału (materialHalf2(12..23)).
    uint4 layerTextureSets[3];
    // --- zwykłe siatki: 24 liczby half (emisja, UV, szkło, triplanar, meszek, rozpraszanie, opalizacja),
    // układ w packMaterialParams (render_types.h); odczyt funkcjami material*() niżej ---
    uint4 materialPack[3];
    uint heightmapTextureSet;               // teren teselowany: mapa wysokości; zwykłe siatki: mapa wysokości paralaksy
    float scaleY;                           // teren: skala wysokości; zwykłe siatki: głębokość paralaksy [jednostki świata]
    float tessellationFactor;
    float clearcoatRoughness;               // chropowatość lakieru
    float tessellationDistance;             // do tej odległości od kamery pełna teselacja (terrainEdgeTess)
    uint instanceBase;                      // instancing: pierwsza macierz w buforze instancji (shared/instancing.hlsl)
    uint useInstances;                      // != 0: macierz obiektu z bufora instancji zamiast pola model
    float lodFade;                          // płynne przejście poziomów LOD (shared/lod_fade.hlsl), 0 - wyłączone
};

// Dwie liczby half z jednego słowa pakietu materiału (młodsze 16 bitów, starsze 16 bitów). Słowa 0..11 leżą
// w materialPack, 12..23 w polach warstw terenu (tylko zwykłe siatki - teren ma tam indeksy swoich tekstur).
float2 materialHalf2(uint index)
{
    const uint v = index < 12u ? materialPack[index / 4u][index % 4u] : layerTextureSets[(index - 12u) / 4u][index % 4u];
    return float2(f16tof32(v & 0xFFFFu), f16tof32(v >> 16));
}

// Stała emisja (kolor * siła).
float3 materialEmissiveFactor() { return float3(materialHalf2(0u), materialHalf2(1u).x); }
// Mnożnik mapy emisji (barwa * siła) - słowa [1].y i [11].
float3 materialEmissiveTextureFactor() { return float3(materialHalf2(1u).y, materialHalf2(11u)); }
// xy - skala UV, zw - przesunięcie UV.
float4 materialUvTransform() { return float4(materialHalf2(2u), materialHalf2(3u)); }
// Przesuwanie UV (powtórzenia na sekundę).
float2 materialUvScroll() { return materialHalf2(4u); }
// x - przepuszczalność (szkło), y - IOR, z - siła załamania, w - triplanar (metry na powtórzenie, 0 - UV siatki).
float4 materialOptics() { return float4(materialHalf2(5u), materialHalf2(6u)); }
// Rozszczepienie światła w szkle (różnica IOR czerwieni i błękitu).
float materialDispersion() { return materialHalf2(7u).x; }
// Siła rozpraszania podpowierzchniowego.
float materialSubsurface() { return materialHalf2(7u).y; }
// rgb - kolor meszku, a - jego chropowatość.
float4 materialSheen() { return float4(materialHalf2(8u), materialHalf2(9u)); }
// x - siła opalizacji, y - grubość warstwy (nm).
float2 materialIridescence() { return materialHalf2(10u); }
// x - anizotropia 0..1 (metal szczotkowany), y - obrót kierunku odblasku względem osi u tekstury [rad].
// Tylko zwykłe siatki (terrainFlags == 0) - na terenie to słowo zajmują indeksy warstw.
float2 materialAnisotropy() { return terrainFlags == 0u ? materialHalf2(12u) : float2(0.0, 0.0); }
// Przemieszczenie z teselacją (shader displacement): x - wysokość reliefu [świat], y - poziom mapy, który zostaje na siatce.
float2 materialDisplacement() { return materialHalf2(13u); }
// Teselacja przemieszczenia: x - docelowa długość krawędzi po podziale [piksele], y - najwięcej kawałków na krawędź.
float2 materialTessellation() { return materialHalf2(14u); }

// Liczba warstw terenu do mieszania (0 - mieszanie wyłączone).
uint terrainLayerCount()
{
    return terrainFlags & 0xFFu;
}

// Czy teren bierze wysokość z mapy wysokości (teselacja).
bool terrainHeightmapEnabled()
{
    return (terrainFlags & 0x100u) != 0u;
}

// Indeks bindless tekstury warstwy terenu nr index (0..11).
uint layerBaseTextureSet(uint index)
{
    return layerTextureSets[index / 4u][index % 4u] & 0xFFFFu;
}

// Indeks bindless maski przejścia warstwy terenu nr index.
uint layerMaskTextureSet(uint index)
{
    return layerTextureSets[index / 4u][index % 4u] >> 16;
}

#endif
