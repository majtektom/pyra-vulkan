#ifndef SHARED_SURFACE_LIGHTING_HLSL
#define SHARED_SURFACE_LIGHTING_HLSL

// =====================================================================================
// JEDNO miejsce oświetlenia sceny. Używają go:
//   - przebieg deferred - cała scena nieprzezroczysta (budynki, modele, teren),
//   - shadery forward - obiekty przezroczyste (materiał domyślny z alfą, roślinność) i woda.
// Nowy efekt (rodzaj światła, cienie, mgła, pogoda) dopisany tutaj działa od razu w całej scenie.
// =====================================================================================

#include "shared/globals.hlsl"
#include "shared/surface.hlsl"
#include "shared/light_eval.hlsl"
#include "shared/shadow_pcf.hlsl"
#include "shared/fog_of_war.hlsl"

// Odbicie otoczenia bez pełnego IBL (prefiltered environment jest w TODO): niebo brane z barwy otoczenia
// (góra - ambientColor, dół - ambientGroundColor) plus słońce jako plama odbicia. Dzięki temu metale i gładkie
// powierzchnie (lakier samochodu, woda, szkło) odbijają jasne niebo i słońce - na ekranie HDR daje to piksele
// jaśniejsze od bieli, których wcześniej w ogóle nie było (oświetlenie miało tylko światło bezpośrednie).
float3 environmentSpecular(SurfaceData s, float3 V, float NdotV, float3 F0)
{
    float3 R = reflect(-V, s.normal);
    float3 Fenv = FresnelSchlick(NdotV, F0);
    const float smoothness = saturate(1.0 - s.roughness);
    // Odbicia dostają tylko gładkie powierzchnie (lakier, metal, szkło). Liście, trawa, kora i inne matowe
    // materiały mają roughness >= 0.5 - dla nich waga spada do zera, inaczej odbijały niebo i słońce plackami
    // (jasne i niebieskawe łaty na liściach).
    const float gloss = smoothness * smoothness * (1.0 - smoothstep(0.30, 0.62, s.roughness));
    // Niebo: góra - ambientColor, dół - ambientGroundColor.
    const float3 sky = lerp(ambientGroundColor.rgb, ambientColor.rgb, saturate(R.y * 0.5 + 0.5));
    float3 result = sky * Fenv * gloss * s.ao;
    // Słońce: plama wokół kierunku odbicia. Wykładnik rośnie z gładkością (ostry błysk na lakierze),
    // a jasność bierzemy z pierwszego światła kierunkowego (radiance = kolor * intensywność).
    const uint count = min(lightCount, 16u);
    for (uint i = 0; i < count; i++)
    {
        if (uint(lights[i].direction.w) != 1u) continue;
        const float3 L = normalize(lights[i].direction.xyz);
        const float3 radiance = lights[i].color.rgb * lights[i].color.w;
        const float cosR = saturate(dot(R, L));
        const float exponent = exp2(9.0 * smoothness);           // gładkie: 512, chropowate: 1
        const float lobe = pow(cosR, exponent) * gloss;
        result += radiance * Fenv * lobe * 1.5 * s.ao;
    }
    return result;
}

// Światło padające na powierzchnię: wszystkie źródła (PBR Cook-Torrance) z cieniami + światło otoczenia + emisja.
// shadowMap / shadowCmp: tablica map cieni (deferred ma ją w set 1, forward - globalShadowMap z set 0).
float3 shadeSurface(SurfaceData s, Texture2DArray<float> shadowMap, SamplerComparisonState shadowCmp)
{
    float3 N = s.normal;
    if (lightingEnabled == 0u)
    {
        // Bez oświetlenia: sama tekstura; cień tylko przyciemnia, z siłą zależną od siły słońca (noc - bez cieni).
        float3 color = s.albedo;
        if (shadowsEnabled != 0u && lightCount > 0u)
        {
            float shadow = sampleShadowPcf(shadowMap, shadowCmp, lights[0], s.worldPos, N);
            float strength = saturate(lights[0].color.w * 0.5);
            color *= lerp(1.0, lerp(0.35, 1.0, shadow), strength);
        }
        return color;
    }

    float3 V = normalize(cameraPos.xyz - s.worldPos);
    float NdotV = max(dot(N, V), 0.0);
    float roughness = max(s.roughness, 0.04);
    float3 F0 = lerp(float3(0.04, 0.04, 0.04), s.albedo, s.metallic);

    float3 Lo = float3(0.0, 0.0, 0.0);
    uint count = min(lightCount, 16u);
    for (uint i = 0; i < count; i++)
    {
        float3 L;
        float3 radiance;
        uint valid;
        unpackDirectLight(lights[i], s.worldPos, L, radiance, valid);
        if (valid == 0u) continue;
        // Światło padające od tyłu powierzchni (N·L <= 0) i tak jej nie oświetla - nie marnuj próbek mapy cieni.
        if (dot(N, L) <= 0.0) continue;
        float shadow = (shadowsEnabled != 0u) ? sampleShadowPcf(shadowMap, shadowCmp, lights[i], s.worldPos, N) : 1.0;
        Lo += pbrDirectLight(N, V, s.albedo, s.metallic, roughness, NdotV, F0, L, radiance) * shadow;
    }
    // Ambient hemisferyczny: powierzchnia patrząca w górę widzi niebo (ambientColor), w dół - ziemię
    // (ambientGroundColor), pionowa po trochu z obu. Zbocze odwrócone od słońca dostaje więc światło
    // nieba z odcieniem i nie wygląda jak płaska, czarna plama (którą łatwo wziąć za rzucony cień).
    float3 hemisphere = lerp(ambientGroundColor.rgb, ambientColor.rgb, N.y * 0.5 + 0.5);
    float3 ambient = s.albedo * ambientStrength * hemisphere * s.ao;
    const float3 envSpecular = environmentSpecular(s, V, NdotV, F0);
    // Bez obcinania do 1: scena jest w HDR (R16G16B16A16_SFLOAT), jasne miejsca (słońce w metalu, ogień)
    // zachowują jasność do mgły, mieszania przezroczystych i tonemapowania (post/tonemap.hlsl) - dopiero ono
    // zamienia ją na kolor ekranu. max(0) - bez ujemnych wartości z przybliżeń BRDF.
    return max(ambient + Lo + envSpecular + s.emissive, 0.0);
}

// To, co leży między kamerą a powierzchnią: mgła odległości i mgła wojny (nieodkryty teren).
float3 applyAtmosphere(float3 color, float3 worldPos)
{
    if (fogEnabled != 0u)
    {
        float dist = distance(cameraPos.xyz, worldPos);
        float fogFactor = saturate((fogEnd - dist) / (fogEnd - fogStart));
        color = lerp(fogColor.rgb, color, fogFactor);
    }
    if (fowEnabled != 0u)
    {
        float vis = fogOfWarVisibility(textures[fowTextureIndex], globalSampler,
                                       fogOfWarUv(worldPos, fowOriginX, fowOriginZ, fowSize));
        color = applyFogOfWar(color, vis, fowExplored);
    }
    return color;
}

// Shadery forward: oświetlenie + atmosfera w jednym wywołaniu.
float3 shadeSurfaceForward(SurfaceData s)
{
    return applyAtmosphere(shadeSurface(s, globalShadowMap, globalShadowSampler), s.worldPos);
}

#endif
