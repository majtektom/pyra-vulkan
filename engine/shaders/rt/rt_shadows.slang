// =====================================================================================
// Cienie RT, krok 1: dla każdego piksela G-Buffera i każdego światła, które w nim działa (kierunkowe + lista klastra -
// ta sama kolejność co pętla w shadeSurface), jeden promień w stronę światła. Zasłonięty = bit 0 w masce.
// Zamiast map cieni (4 kaskady słońca + 4 światła lokalne w atlasie): cień ma każde światło (do 84 na piksel - cała
// lista klastra: 63 lokalne + kierunkowe), bez "trądziku" i bez granic kaskad.
//
// Miękkie cienie (rt.softShadows = 1): światło nie jest punktem, tylko tarczą (słońce) albo kulą (żarówka) o rozmiarze
// lightSourceSize. Punkt częściowo zasłonięty widzi część tarczy - to półcień, szerszy im dalej od rzucającego.
// Jeden promień na piksel nie zmierzy "jaka część tarczy", więc piksele bloku 4 x 4 celują w 16 RÓŻNYCH kawałków
// tarczy (próbkowanie przeplatane - kawałek zależy od (x % 4, y % 4)): każde okno 4 x 4 pikseli zawiera
// wszystkie kawałki raz. Krok 2 (rt_shadow_window.slang) uśrednia bity okna - 16 poziomów półcienia z jednego
// promienia na piksel, bez historii; krok 3 (rt_shadow_blur.slang) rozmywa półcień wg jego szerokości. Wzór jest
// stały w czasie, więc bez migotania; poza półcieniem (wszystkie bity okna równe) cień zostaje ostry co do piksela.
//
// Moduły: rt_shadow_ray_common.slang (punkt tarczy, promień do światła), rt_shadow_common.slang (obrazy przebiegów),
// shared/raytracing/rt_shadow_encoding.slang (format maski). Deferred bierze listę świateł z klastra zapisanego w masce -
// bez ryzyka, że zaokrąglenie na granicy klastrów da inną listę niż tu. Odczyt: rtShadowValue (shared/raytracing/rt_lighting.slang).
// =====================================================================================

import rt.rt_common;
import rt.rt_pixel_common;
import rt.rt_push_common;
import rt.rt_shadow_common;
import rt.rt_shadow_ray_common;
import shared.lighting.light_types;
import shared.lighting.light_clusters;
import shared.frame.globals;
import shared.raytracing.rt_shadow_encoding;
import shared.frame.scene_lights;

// Jeden wątek = jeden piksel ekranu: promienie do świateł jego klastra, wynik jako maska bitów.
[numthreads(8, 8, 1)]
void mainShadows(uint3 id : SV_DispatchThreadID)
{
    const uint2 p = id.xy;
    if (p.x >= rt.outWidth || p.y >= rt.outHeight) return;
    const float depth = gbufferDepthIn.Load(int3(p, 0)).x;
    if (depth <= 0.0)   // tło - nic do cieniowania
    {
        // = rtPackShadowMask(wszystkie bity 1, klaster 0) - wszystkie światła widzą; gotowa stała, bez liczenia.
        shadowMask[p] = float4(16777215.0, 16777215.0, 16777215.0, 4095.0 * 4096.0);
        shadowOccluder[p] = float2(0.0, 0.0);
        return;
    }
    const float3 N = normalize(gbufferNormalIn.Load(int3(p, 0)).xyz * 2.0 - 1.0);
    const float3 pos = pixelWorldPosition(p, depth);
    const uint cluster = lightClustersEnabled != 0u ? clusterIndexAt(pos) : 0u;
    const LightRange range = lightsInCluster(cluster);
    const uint total = min(range.total, kRtMaxShadowLights);
    const float3 origin = pos + N * rayBias(depth);
    const float terrainSkip = terrainSkipDistance(depth);
    const float2 disk = lightDiskSample(p) * rt.softShadows;   // 0 - ostre: promień do środka światła
    // Próg przezroczystości: 16 różnych wartości w oknie 4 x 4 (macierz Bayera przesunięta względem kawałków tarczy,
    // żeby próg nie szedł w parze z kawałkiem) - szkło o alfie 0,3 zatrzymuje ~30% promieni okna, półcień je uśrednia.
    rtAlphaThreshold = (float(kBayer4[((p.x + 2u) & 3u) + ((p.y + 1u) & 3u) * 4u]) + 0.5) / 16.0;

    uint3 bits = uint3(0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu);   // bity 0..31, 32..63, 64..95
    float2 occluder = float2(0.0, 0.0);   // pierwsze zasłonięte światło: odległość przeszkody, numer + 1
    for (uint k = 0u; k < total; ++k)
    {
        float hitT;
        if (lightRayVisibility(sceneLights[lightIndexIn(range, k)], origin, N, disk, terrainSkip, hitT) == 0u)
        {
            if (k < 32u) bits.x &= ~(1u << k);
            else if (k < 64u) bits.y &= ~(1u << (k - 32u));
            else bits.z &= ~(1u << (k - 64u));
            if (occluder.y == 0.0 && hitT > 0.0) occluder = float2(hitT, float(k + 1u));
        }
    }
    shadowOccluder[p] = occluder;
    // 84 bity w czterech liczbach po 24 bity (ostatnia dzielona z numerem klastra) - każda mieści się w mantysie float.
    shadowMask[p] = rtPackShadowMask(bits, cluster);
}
