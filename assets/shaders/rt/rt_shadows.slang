// =====================================================================================
// Cienie RT: dla każdego piksela G-Buffera i każdego światła, które w nim działa (kierunkowe + lista klastra -
// ta sama kolejność co pętla w shadeSurface), jeden promień w stronę światła. Zasłonięty = bit 0 w masce.
// Zamiast map cieni (4 kaskady słońca + 4 światła lokalne w atlasie): cień ma każde światło (do 64 na piksel),
// ostry na każdą odległość, bez "trądziku" i bez granic kaskad. Twardy - jeden promień do punktu światła.
//
// Wyjście (RGBA32F, liczby całkowite zapisane dokładnie w float): x - bity 0..23 maski, y - 24..47, z - 48..63,
// w - numer klastra użyty przez ten przebieg (deferred bierze listę świateł z tego samego klastra - bez ryzyka,
// że zaokrąglenie na granicy klastrów da inną listę niż tu). Odczyt: rtShadowBit (shared/rt_lighting.slang).
// =====================================================================================

import rt.rt_common;
import shared.light_types;
import shared.light_clusters;
import shared.globals;
import rt.rt_push_common;

[[vk::binding(4, 1)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> shadowMask;

// Najwięcej świateł z cieniem RT na piksel (bity maski); dalsze świecą bez cienia.
static const uint kMaxLightsInMask = 64u;

// Jeden wątek = jeden piksel ekranu: promienie do świateł jego klastra, wynik jako maska bitów.
[numthreads(8, 8, 1)]
void mainShadows(uint3 id : SV_DispatchThreadID)
{
    const uint2 p = id.xy;
    if (p.x >= rt.outWidth || p.y >= rt.outHeight) return;
    const float depth = gbufferDepthIn.Load(int3(p, 0)).x;
    if (depth <= 0.0)   // tło - nic do cieniowania
    {
        shadowMask[p] = float4(16777215.0, 16777215.0, 65535.0, 0.0);
        return;
    }
    const float3 N = normalize(gbufferNormalIn.Load(int3(p, 0)).xyz * 2.0 - 1.0);
    const float3 pos = pixelWorldPosition(p, depth);
    const uint cluster = lightClustersEnabled != 0u ? clusterIndexAt(pos) : 0u;
    const LightRange range = lightsInCluster(cluster);
    const uint total = min(range.total, kMaxLightsInMask);
    const float3 origin = pos + N * rayBias(depth);
    const float terrainSkip = terrainSkipDistance(depth);

    uint lo = 0xFFFFFFFFu;   // bity 0..31
    uint hi = 0xFFFFFFFFu;   // bity 32..63
    for (uint k = 0u; k < total; ++k)
    {
        const LightData light = sceneLights[lightIndexIn(range, k)];
        float3 dir;
        float tMax;
        if (uint(light.direction.w) == 1u)
        {
            dir = normalize(light.direction.xyz);
            tMax = rt.rayLength;
        }
        else
        {
            const float3 toLight = light.position.xyz - origin;
            const float dist = length(toLight);
            if (dist >= light.params.z * kLightReachFactor) continue;   // poza zasięgiem - i tak nie świeci
            dir = toLight / max(dist, 1e-4);
            // Bez samej lampy: klosz, żarówka czy płomień otaczają światło i byłyby w BVH przeszkodą. Jak mapa cieni,
            // która zaczyna się kPointShadowNear od światła (light_types.slang).
            tMax = max(dist - kPointShadowNear, 0.0);
        }
        // Światło z tyłu powierzchni jej nie oświetla (shadeSurface i tak pominie) - bez promienia.
        if (dot(N, dir) <= 0.0) continue;
        if (traceVisibility(origin, dir, tMax, terrainSkip) < 0.5)
        {
            if (k < 32u) lo &= ~(1u << k);
            else hi &= ~(1u << (k - 32u));
        }
    }
    // 64 bity w trzech liczbach po 24/24/16 bitów - każda dokładnie mieści się w mantysie float.
    const uint w0 = lo & 0xFFFFFFu;
    const uint w1 = (lo >> 24u) | ((hi & 0xFFFFu) << 8u);
    const uint w2 = hi >> 16u;
    shadowMask[p] = float4(float(w0), float(w1), float(w2), float(cluster));
}
