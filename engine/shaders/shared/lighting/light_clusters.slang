// =====================================================================================
// Światła w klastrach (clustered shading): które światła lokalne trzeba liczyć w danym punkcie.
//
// Dawniej każdy piksel przechodził po wszystkich światłach (limit 16 w UBO). Przy 200 pochodniach to 200 obliczeń na
// piksel, choć do jednego miejsca dochodzi zwykle kilka. Dzielimy więc widok kamery na "klastry": 16 x 9 prostokątów
// ekranu i 24 plasterki głębokości (cieńsze blisko kamery, grubsze daleko - logarytmicznie). Compute
// (lighting/light_clusters.slang) raz na klatkę sprawdza dla każdego klastra, które kule zasięgu świateł go dotykają,
// i zapisuje ich numery. Shader oświetlenia znajduje klaster swojego punktu i liczy tylko jego listę.
// Światła kierunkowe świecą wszędzie - są na początku tablicy sceneLights i liczy się je zawsze.
//
// Układ bufora lightClusters: na klaster kClusterStride liczb - [0] liczba świateł, [1..] ich numery w sceneLights.
// =====================================================================================

import shared.frame.globals;
import shared.frame.scene_lights;

static const uint kClusterX = 16u;
static const uint kClusterY = 9u;
static const uint kClusterZ = 24u;
static const uint kClusterCount = kClusterX * kClusterY * kClusterZ;
static const uint kClusterStride = 64u;                 // = kLightClusterStride w renderer_impl.h
static const uint kClusterMaxLights = kClusterStride - 1u;

// Głębokość widoku początku plasterka z (z = kClusterZ - koniec ostatniego).
float clusterSliceDepth(uint z)
{
    return clusterNear * exp(float(z) / clusterLogScale);
}

// Numer klastra, w którym leży punkt świata (położenie na ekranie + głębokość widoku). Punkty poza kadrem trafiają do
// najbliższego brzegowego klastra - oświetla się tylko to, co widać, więc to wystarcza.
uint clusterIndexAt(float3 worldPos)
{
    const float4 viewPos = mul(view, float4(worldPos, 1.0));
    const float depth = max(-viewPos.z, clusterNear);
    const float4 clip = mul(proj, viewPos);
    const float2 ndc = clip.xy / max(clip.w, 1e-4);
    const int x = clamp(int((ndc.x * 0.5 + 0.5) * float(kClusterX)), 0, int(kClusterX) - 1);
    const int y = clamp(int((ndc.y * 0.5 + 0.5) * float(kClusterY)), 0, int(kClusterY) - 1);
    const int z = clamp(int(log(depth / clusterNear) * clusterLogScale), 0, int(kClusterZ) - 1);
    return (uint(z) * kClusterY + uint(y)) * kClusterX + uint(x);
}

// Czy punkt świata leży w siatce klastrów (w kadrze kamery, między bliską a daleką płaszczyzną). Tylko wtedy lista
// klastra jest pełną listą świateł sięgających punktu - poza kadrem clusterIndexAt daje najbliższy brzegowy klaster,
// do którego światło przy tym punkcie wcale nie musi sięgać (śledzenie promieni trafia też poza kadr).
bool insideClusterGrid(float3 worldPos)
{
    const float4 viewPos = mul(view, float4(worldPos, 1.0));
    const float depth = -viewPos.z;
    if (depth < clusterNear || depth > clusterFar) return false;
    const float4 clip = mul(proj, viewPos);
    const float2 ndc = clip.xy / clip.w;
    return all(abs(ndc) <= 1.0);
}

// Światła działające w punkcie: najpierw kierunkowe (numery 0..directional-1), potem lista klastra.
// Bez klastrów (ENGINE_LIGHT_CLUSTERS=0): wszystkie światła po kolei - jak dawniej.
struct LightRange
{
    uint directional;   // ile pierwszych pozycji to kolejne numery 0, 1, 2...
    uint clusterBase;   // początek listy klastra w lightClusters
    uint total;         // ile świateł razem
};

// Lista świateł działających w punkcie świata: klaster punktu (clusterIndexAt) albo - bez klastrów - wszystkie.
// Pętla: for (k < range.total) { light = sceneLights[lightIndexIn(range, k)]; }.
LightRange lightsAt(float3 worldPos)
{
    LightRange r;
    if (lightClustersEnabled == 0u)
    {
        r.directional = lightCount;
        r.clusterBase = 0u;
        r.total = lightCount;
        return r;
    }
    return lightsInCluster(clusterIndexAt(worldPos));
}

// Światła działające w danym klastrze (numer z clusterIndexAt). Cienie RT (rt/rt_shadows.slang) zapisują numer
// klastra, z którego wzięły listę, a oświetlenie deferred bierze tę samą listę - bity maski cieni odpowiadają wtedy
// dokładnie tym samym światłom, także na granicy klastrów.
LightRange lightsInCluster(uint cluster)
{
    LightRange r;
    if (lightClustersEnabled == 0u)
    {
        r.directional = lightCount;
        r.clusterBase = 0u;
        r.total = lightCount;
        return r;
    }
    r.directional = directionalLightCount;
    r.clusterBase = min(cluster, kClusterCount - 1u) * kClusterStride;
    r.total = directionalLightCount + lightClusters[r.clusterBase];
    return r;
}

// Numer w sceneLights k-tego światła z zakresu (k < r.total). Zwykłe if, nie "warunek ? a : b": w HLSL operator ?:
// liczy OBIE strony, więc dla świateł kierunkowych czytałby bufor pod indeksem k - directional < 0 (po przekręceniu
// ok. 4 miliardy) - odczyt daleko poza buforem zawieszał kartę.
uint lightIndexIn(LightRange r, uint k)
{
    if (k < r.directional)
        return k;
    return lightClusters[r.clusterBase + 1u + (k - r.directional)];
}

// Podgląd klastrów (ENGINE_LIGHT_CLUSTERS_DEBUG): barwa od liczby świateł lokalnych - 0 granat, 8 zieleń, 16+ czerwień,
// biel - lista pełna (kClusterMaxLights), kolejne światła w tym klastrze są pomijane.
float3 lightClusterHeat(uint count)
{
    if (count >= kClusterMaxLights)
        return float3(1.0, 1.0, 1.0);
    const float t = saturate(float(count) / 16.0);
    const float3 cold = float3(0.02, 0.05, 0.25);
    const float3 mid = float3(0.1, 0.9, 0.2);
    const float3 hot = float3(1.0, 0.15, 0.05);
    return t < 0.5 ? lerp(cold, mid, t * 2.0) : lerp(mid, hot, t * 2.0 - 1.0);
}
