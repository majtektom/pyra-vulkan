#ifndef SHARED_RT_LIGHTING_HLSL
#define SHARED_RT_LIGHTING_HLSL

// =====================================================================================
// Wyniki śledzenia promieni dla oświetlenia (renderer_rt_passes.cpp, shadery rt/):
//   * cienie RT - maska bitów "to światło widzi ten piksel" (rt/rt_shadows.slang) zamiast map cieni,
//   * oświetlenie RT - światło otoczenia zebrane promieniami (rt/rt_gi.slang + rt_gi_denoise.slang) zamiast
//     ambientLight x GTAO,
//   * odbicia RT - światło z kierunku odbicia (rt/rt_reflect.slang + rt_reflect_denoise.slang) zamiast mapy nieba.
// Deferred wpisuje je do SurfaceData (readRayTracing), shadeSurface używa ich, gdy flagi w SurfaceData są ustawione -
// obiekty forward (szkło, woda) zostają przy mapach cieni i niebie, bo nie mają swojego piksela w G-Bufferze.
// =====================================================================================

#include "shared/globals.hlsl"
#include "shared/surface.hlsl"

static const uint kRtLightingValid = 1u;   // rtFlags w UBO i SurfaceData: bit 0 - oświetlenie RT
static const uint kRtShadowsValid = 2u;    //                               bit 1 - cienie RT
static const uint kRtReflectionsValid = 4u; //                               bit 2 - odbicia RT
static const uint kRtMaxShadowLights = 64u;   // = kMaxLightsInMask w rt/rt_shadows.slang

// Dane RT piksela G-Buffera (pixel - współrzędne ekranu, uv - te same w 0..1). Maska cieni ma rozmiar ekranu (odczyt
// dokładnie tego piksela), oświetlenie - połowę (filtrowanie dwuliniowe, jak GTAO).
void readRayTracing(inout SurfaceData s, uint2 pixel, float2 uv)
{
    s.rtFlags = 0u;
    if ((rtFlags & kRtShadowsValid) != 0u)
    {
        const float4 m = textures[rtShadowTextureIndex].Load(int3(pixel, 0));
        // 64 bity w trzech liczbach po 24/24/16 bitów (zapis w rt_shadows.slang).
        const uint w0 = uint(m.x);
        const uint w1 = uint(m.y);
        const uint w2 = uint(m.z);
        s.rtShadowMask = uint2(w0 | (w1 << 24u), (w1 >> 8u) | (w2 << 16u));
        s.rtCluster = uint(m.w);
        s.rtFlags |= kRtShadowsValid;
    }
    if ((rtFlags & kRtLightingValid) != 0u)
    {
        const float2 edge = float2(rtLightingTexelX, rtLightingTexelY) * 0.5;
        s.rtIrradiance = textures[rtLightingTextureIndex].SampleLevel(globalSampler, clamp(uv, edge, 1.0 - edge), 0).rgb;
        s.rtFlags |= kRtLightingValid;
    }
    if ((rtFlags & kRtReflectionsValid) != 0u)
    {
        // Ten sam rozmiar co oświetlenie RT. Zapis "przemnożony przez wagę" - filtrowanie dwuliniowe na brzegu
        // powierzchni z odbiciem nie miesza go z czernią pikseli bez odbicia (environmentSpecular dzieli przez wagę).
        const float2 edge = float2(rtLightingTexelX, rtLightingTexelY) * 0.5;
        s.rtReflection = textures[rtReflectionTextureIndex].SampleLevel(globalSampler, clamp(uv, edge, 1.0 - edge), 0);
        s.rtFlags |= kRtReflectionsValid;
    }
}

// Czy powierzchnia ma cienie z promieni (wtedy lista świateł z klastra s.rtCluster i rtShadowBit zamiast map cieni).
bool rtShadowsValid(SurfaceData s) { return (s.rtFlags & kRtShadowsValid) != 0u; }
// Czy powierzchnia ma światło otoczenia z promieni (s.rtIrradiance).
bool rtLightingValid(SurfaceData s) { return (s.rtFlags & kRtLightingValid) != 0u; }
// Ile odbicia RT użyć zamiast mapy nieba (0..1) i jego barwa (rgb podzielone przez wagę).
float rtReflectionWeight(SurfaceData s)
{
    return (s.rtFlags & kRtReflectionsValid) != 0u ? saturate(s.rtReflection.a) : 0.0;
}
float3 rtReflectionColor(SurfaceData s) { return s.rtReflection.rgb / max(s.rtReflection.a, 1e-4); }

// Cień k-tego światła listy (ta sama kolejność co w rt_shadows.slang): 1 - oświetlone, 0 - w cieniu. Światła
// dalsze niż 64. pozycja listy promieni nie dostały - świecą bez cienia.
float rtShadowBit(SurfaceData s, uint k)
{
    if (k >= kRtMaxShadowLights) return 1.0;
    const uint word = k < 32u ? s.rtShadowMask.x : s.rtShadowMask.y;
    return float((word >> (k & 31u)) & 1u);
}

#endif
