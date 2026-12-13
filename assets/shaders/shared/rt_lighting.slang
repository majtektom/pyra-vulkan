// =====================================================================================
// Wyniki śledzenia promieni dla oświetlenia (renderer_rt_passes.cpp, shadery rt/):
//   * cienie RT - maska bitów "to światło widzi ten piksel" (rt/rt_shadows.slang) zamiast map cieni,
//   * oświetlenie RT - światło otoczenia zebrane promieniami (rt/rt_gi.slang + rt_gi_denoise.slang) zamiast
//     ambientLight x GTAO,
//   * odbicia RT - światło z kierunku odbicia (rt/rt_reflect.slang + rt_reflect_denoise.slang) zamiast mapy nieba.
// Deferred wpisuje je do SurfaceData (readRayTracing), shadeSurface używa ich, gdy flagi w SurfaceData są ustawione -
// obiekty forward (szkło, woda) zostają przy mapach cieni i niebie, bo nie mają swojego piksela w G-Bufferze.
// =====================================================================================

import shared.globals;
import shared.surface;

static const uint kRtLightingValid = 1u;   // rtFlags w UBO i SurfaceData: bit 0 - oświetlenie RT
static const uint kRtShadowsValid = 2u;    //                               bit 1 - cienie RT
static const uint kRtReflectionsValid = 4u; //                               bit 2 - odbicia RT
static const uint kRtSoftShadows = 8u;      //                               bit 3 - miękkie cienie RT (rtShadowValue)
static const uint kRtMaxShadowLights = 84u;   // = kMaxLightsInMask w rt/rt_shadows.slang

// Maska cieni RT piksela: 84 bity w trzech liczbach po 24 bity + 12 starszych bitów w w obok numeru klastra
// (zapis w rt_shadows.slang). Zwraca maskę, klaster przez cluster.
uint3 rtLoadShadowMask(int2 pixel, out uint cluster)
{
    const float4 m = textures[rtShadowTextureIndex].Load(int3(pixel, 0));
    const uint w0 = uint(m.x);
    const uint w1 = uint(m.y);
    const uint w2 = uint(m.z);
    const uint w3 = uint(m.w);
    cluster = w3 & 0xFFFu;
    return uint3(w0 | (w1 << 24u), (w1 >> 8u) | (w2 << 16u), (w2 >> 16u) | ((w3 >> 12u) << 8u));
}

// Dane RT piksela G-Buffera (pixel - współrzędne ekranu, uv - te same w 0..1). Maska cieni ma rozmiar ekranu (odczyt
// dokładnie tego piksela), oświetlenie - połowę (filtrowanie dwuliniowe, jak GTAO).
void readRayTracing(inout SurfaceData s, uint2 pixel, float2 uv)
{
    s.rtFlags = 0u;
    if ((rtFlags & kRtShadowsValid) != 0u)
    {
        uint cluster;
        s.rtShadowMask = rtLoadShadowMask(int2(pixel), cluster);
        s.rtCluster = cluster;
        s.rtFlags |= kRtShadowsValid;
        // Miękkie cienie: półcień do 4 świateł piksela (mainShadowWindow w rt/rt_shadows.slang).
        if ((rtFlags & kRtSoftShadows) != 0u)
            s.rtSoft = textures[rtShadowWindowTextureIndex].Load(int3(int2(pixel), 0));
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

// Cień k-tego światła listy (ta sama kolejność co w rt_shadows.slang): 1 - oświetlone, 0 - w cieniu. Lista klastra
// (najwyżej 63 światła lokalne + kierunkowe) mieści się cała, gdy świateł kierunkowych jest najwyżej 21; dalsze
// pozycje (tylko bez klastrów, ENGINE_LIGHT_CLUSTERS=0) świecą bez cienia.
float rtShadowBit(SurfaceData s, uint k)
{
    if (k >= kRtMaxShadowLights) return 1.0;
    return float(rtMaskBit(s.rtShadowMask, k));
}

// Bit k maski 84-bitowej (słowo wybrane przez if - bez indeksowania wektora zmienną).
uint rtMaskBit(uint3 mask, uint k)
{
    uint word = mask.x;
    if (k >= 64u) word = mask.z;
    else if (k >= 32u) word = mask.y;
    return (word >> (k & 31u)) & 1u;
}

// Cień k-tego światła listy z półcieniem: dla świateł w półcieniu piksela (s.rtSoft - policzone w mainShadowWindow
// i rozmyte w mainShadowBlurH/V, rt/rt_shadows.slang) część tarczy światła, którą widzi okolica piksela; poza półcieniem
// bit piksela (jak rtShadowBit). Kanał (encodeSoft): część całkowita = k + 1, ułamek = widoczność x 0,999; 0 - pusty.
float rtShadowValue(SurfaceData s, uint k)
{
    if (k >= kRtMaxShadowLights) return 1.0;
    [unroll]
    for (uint c = 0u; c < 4u; ++c)
    {
        const float v = s.rtSoft[c];
        if (v != 0.0 && uint(v) == k + 1u) return saturate(frac(v) / 0.999);
    }
    return float(rtMaskBit(s.rtShadowMask, k));
}
