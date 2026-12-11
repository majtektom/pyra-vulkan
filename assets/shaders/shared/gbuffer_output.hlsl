#ifndef SHARED_GBUFFER_OUTPUT_HLSL
#define SHARED_GBUFFER_OUTPUT_HLSL

#include "shared/surface.hlsl"

// =====================================================================================
// Wyjście shaderów zapisujących G-Buffer (rendering odroczony). Każdy taki shader (zwykły gbuffer, teren)
// zwraca packGBuffer(powierzchnia) - jedno kodowanie danych, które czyta przebieg deferred.
// =====================================================================================
struct GBufferOutput
{
    float4 albedoMetallic : SV_Target0;     // RGB = albedo, A = metaliczność
    float4 normalRoughness : SV_Target1;    // RGB = normalna świata z [-1, 1] na [0, 1], A = chropowatość
    float4 occlusionEmissive : SV_Target2;  // R = AO, GBA = samozjarzenie
    float4 worldPosition : SV_Target3;      // XYZ = pozycja świata, W >= 1 - jest geometria (0 - tło); lakier w W
};

// Zapis powierzchni do 4 tekstur G-Buffera: kolor + metaliczność, normalna (z -1..1 do 0..1) + chropowatość,
// zasłonięcie + świecenie, pozycja w świecie (pełny float - precyzja cieni).
// Lakier nie ma własnej tekstury G-Buffera - siedzi w W pozycji: W = 1 - bez lakieru, W = 2 + siła (0..255)
// + chropowatość (0..255) / 256. Float 32-bitowy trzyma te liczby dokładnie, a maska "W >= 0.5" działa dalej.
float encodeClearcoat(float clearcoat, float roughness)
{
    if (clearcoat <= 0.0) return 1.0;
    return 2.0 + round(saturate(clearcoat) * 255.0) + round(saturate(roughness) * 255.0) / 256.0;
}

// Odczyt lakieru z W pozycji (odwrotność encodeClearcoat).
void decodeClearcoat(float w, out float clearcoat, out float roughness)
{
    clearcoat = 0.0;
    roughness = 0.0;
    if (w < 1.5) return;
    const float v = w - 2.0;
    const float strength = floor(v);
    clearcoat = strength / 255.0;
    roughness = round((v - strength) * 256.0) / 255.0;
}

GBufferOutput packGBuffer(SurfaceData s)
{
    GBufferOutput o;
    o.albedoMetallic = float4(s.albedo, s.metallic);
    o.normalRoughness = float4(s.normal * 0.5 + 0.5, s.roughness);
    o.occlusionEmissive = float4(s.ao, s.emissive);
    o.worldPosition = float4(s.worldPos, encodeClearcoat(s.clearcoat, s.clearcoatRoughness));
    return o;
}

#endif
