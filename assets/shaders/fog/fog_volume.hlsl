#define FROXEL_Z 64

#include "shared/globals.hlsl"   // set 0: UBO klatki (światła, kaskady cieni) i mapa cieni - promienie słońca

// Nazwy z przedrostkiem fog: globals.hlsl ma już pola invViewProj, cameraPos, fogColor, fogDensity (mgła odległości).
[[vk::push_constant]]
cbuffer FogPushConstants
{
    float4x4 fogInvViewProj;
    float4 fogCameraPos;    // w = 1 - promienie słońca (cień w mgle), 0 - wyłączone (ENGINE_FOG_SHADOWS=0)
    float4 fogTint;
    float4 lightDir;
    float fogBaseDensity;
    float fogHeightFalloff;
    float seaLevel;
    float fogRadius;
};

// RWTexture3D<float4> kompiluje się do formatu Rgba32f — obraz po stronie C++ musi mieć R32G32B32A32_SFLOAT.
[[vk::binding(0, 1)]] RWTexture3D<float4> fogVolume;

struct LocalFogVolume
{
    float4 centerDensity;
    float4 halfExtentsEdgeFade;
};

[[vk::binding(1, 1)]] StructuredBuffer<LocalFogVolume> localFogVolumes;

// Gęstość lokalnych obłoków mgły w punkcie: każdy obłok to elipsoida w pudle (odległość znormalizowana półwymiarami),
// z miękkim brzegiem (smoothstep w ostatnim ułamku fadeWidth).
float localFogDensity(float3 worldPos, uint volumeCount)
{
    float density = 0.0;
    [loop] for (uint i = 0; i < volumeCount; ++i)
    {
        LocalFogVolume volume = localFogVolumes[i];
        float3 normalizedOffset = abs(worldPos - volume.centerDensity.xyz)
            / max(volume.halfExtentsEdgeFade.xyz, 0.001);
        float boundaryDistance = length(normalizedOffset);
        float fadeWidth = max(volume.halfExtentsEdgeFade.w, 0.01);
        float weight = 1.0 - smoothstep(1.0 - fadeWidth, 1.0, boundaryDistance);
        density += volume.centerDensity.w * weight;
    }
    return density;
}

// Cień słońca w punkcie mgły (1 = oświetlony, 0 = w cieniu): kaskada wg odległości wzdłuż osi widoku jak w
// shadow_pcf.hlsl, jedna próbka porównująca (sprzęt i tak miesza 2x2 teksele; mgła jest potem rozmyta przez
// filtrowanie wolumenu). Za ostatnią kaskadą albo bez słońca z cieniem - 1.
float sunShadowInFog(float3 worldPos)
{
    [loop] for (uint i = 0u; i < min(lightCount, 16u); ++i)
    {
        LightData light = lights[i];
        if (light.direction.w != 1.0) continue;
        if (shadowsEnabled == 0u || light.position.w < 0.0) return 1.0;

        uint cascadeCount = min(max(1u, (uint)round(light.params.w)), max(directionalShadowCascadeCount, 1u));
        float viewDepth = abs(mul(view, float4(worldPos, 1.0)).z);
        float shadowEnd = directionalShadowSplits[cascadeCount - 1u];
        if (viewDepth > shadowEnd) return 1.0;
        uint cascade = 0u;
        [unroll] for (uint c = 0u; c < 3u; ++c)
            cascade += (c + 1u < cascadeCount && viewDepth > directionalShadowSplits[c]) ? 1u : 0u;

        float4 clip = mul(light.lightViewProj[cascade], float4(worldPos, 1.0));
        float3 p = clip.xyz / clip.w;
        float2 uv = p.xy * 0.5 + 0.5;
        if (any(uv < 0.0) || any(uv > 1.0) || p.z > 1.0) return 1.0;
        float shadow = globalShadowMap.SampleCmpLevelZero(globalShadowSampler, float3(uv, light.position.w + cascade),
                                                          p.z - 0.002);
        // Jak na powierzchniach: koniec zasięgu cieni łagodnie, przy horyzoncie cienie gasną.
        float horizon = light.params.z > 0.5 ? saturate(normalize(light.direction.xyz).y * 12.0) : 1.0;
        float fade = saturate((viewDepth - shadowEnd * 0.85) / max(shadowEnd * 0.15, 0.001));
        return lerp(1.0, shadow, horizon * (1.0 - fade));
    }
    return 1.0;
}

// Szum przeplatanego gradientu (Jimenez) - przesunięcie próbki cienia wewnątrz plasterka, żeby promienie nie
// układały się w schodki co plasterek (rozmycie wolumenu przy nakładaniu uśrednia szum).
float interleavedGradient(float2 p)
{
    return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
}

groupshared float densities[FROXEL_Z];
groupshared float3 inscatter[FROXEL_Z];
groupshared float distances[FROXEL_Z];

// Jedna grupa = jedna kolumna froxeli (piksel ekranu × FROXEL_Z plasterków wzdłuż promienia).
// Wynik w plasterku z: (światło rozproszone od kamery do plasterka, transmitancja do plasterka).
[numthreads(1, 1, FROXEL_Z)]
// Jedna kolumna froxeli (x, y ekranu): dla plastra z liczymy gęstość i światło (słońce z mapą cieni, światła
// lokalne), a potem sumujemy od kamery w głąb - przepuszczalność mnoży się przez exp(-gęstość * grubość plastra).
void main(uint3 id : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID)
{
    uint width, height, slices;
    fogVolume.GetDimensions(width, height, slices);

    uint x = id.x;
    uint y = id.y;
    uint z = gtid.z;

    // Macierz projekcji odwraca już Y pod Vulkana, więc NDC = uv * 2 - 1 bez dodatkowego odbicia
    // (ta sama konwencja co w ocean.hlsl i fog_composite.hlsl).
    float2 screenUV = (float2(x, y) + 0.5) / float2(width, height);
    float2 ndc = screenUV * 2.0 - 1.0;

    // Punkt na dalekiej płaszczyźnie (clip-space depth = 1.0) wyznacza kierunek promienia.
    float4 farWorld4 = mul(fogInvViewProj, float4(ndc, 1.0, 1.0));
    float3 farWorld = farWorld4.xyz / farWorld4.w;

    // Plasterki rozłożone równomiernie w odległości od kamery, do fogRadius.
    float t = (z + 0.5) / slices;
    float3 viewDir = normalize(farWorld - fogCameraPos.xyz);
    float maxDist = min(length(farWorld - fogCameraPos.xyz), fogRadius);
    float3 worldPos = fogCameraPos.xyz + viewDir * t * maxDist;
    distances[z] = t * maxDist;

    // Gęstość: globalna mgła wysokościowa + lokalne wolumeny (sumowane, nie zamiast).
    uint localVolumeCount = min((uint)round(lightDir.w), 32u);
    float density = fogBaseDensity * exp(-fogHeightFalloff * max(0.0, worldPos.y - seaLevel));
    if (localVolumeCount > 0u)
        density += localFogDensity(worldPos, localVolumeCount);

    float noise = 0.5 + 0.5 * sin(worldPos.x * 0.015 + worldPos.y * 0.025 + worldPos.z * 0.015);
    density *= (0.6 + 0.4 * noise);

    // lightDir = kierunek promieni słońca; patrząc pod słońce (viewDir ≈ -lightDir) rozpraszanie rośnie.
    // Część od nieba (0,15) świeci wszędzie, część od słońca tylko tam, gdzie słońce dociera - mgła w cieniu
    // drzew i gór jest ciemniejsza, a między nimi widać jasne smugi (promienie słońca, "god rays").
    float VdotL = dot(viewDir, -lightDir.xyz);
    float sunPhase = 0.85 * max(0.0, VdotL);
    float sunLit = 1.0;
    if (fogCameraPos.w > 0.5 && sunPhase > 0.0)
    {
        float jitter = interleavedGradient(float2(x, y) + float(z) * 5.588238) - 0.5;
        float sliceLength = maxDist / slices;
        float3 shadowPos = worldPos + viewDir * jitter * sliceLength;
        sunLit = sunShadowInFog(shadowPos);
    }
    float phase = 0.15 + sunPhase * sunLit;

    densities[z] = density;
    inscatter[z] = fogTint.rgb * phase; // radiancja rozpraszana przez ośrodek (bez gęstości)

    GroupMemoryBarrierWithGroupSync();

    // Całkowanie od kamery w głąb (front-to-back): światło z każdego odcinka jest tłumione
    // przez transmitancję WSZYSTKIEGO, co leży bliżej kamery. Odcinek o gęstości d i długości
    // ds dodaje inscatter * (1 - exp(-d*ds)) — tyle światła, ile ośrodek pochłania, tyle rozprasza.
    float transmittance = 1.0;
    float3 accumulatedLight = 0.0;
    for (uint s = 0; s <= z; s++)
    {
        float stepSize = (s == 0) ? distances[0] : distances[s] - distances[s - 1];
        float stepT = exp(-densities[s] * max(stepSize, 0.0));

        accumulatedLight += transmittance * inscatter[s] * (1.0 - stepT);
        transmittance *= stepT;
    }

    fogVolume[uint3(x, y, z)] = float4(accumulatedLight, transmittance);
}
