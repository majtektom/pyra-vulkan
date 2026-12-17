// =====================================================================================
// Promień cienia do światła o rozmiarze (miękkie cienie RT): punkt na tarczy światła wybrany dla piksela
// (próbkowanie przeplatane 4 x 4) i test widoczności tego punktu przez BVH. Używa go mainShadows (rt_shadows.slang).
// =====================================================================================

import rt.rt_common;
import rt.rt_push_common;
import shared.lighting.light_types;
import shared.math.noise;   // pcgHash - przesunięcie punktu na tarczy światła

// Kolejność kawałków w bloku 4 x 4 (macierz Bayera): sąsiednie piksele celują w odległe kawałki tarczy, więc błąd
// uśrednienia nie układa się w schodki wzdłuż krawędzi półcienia.
static const uint kBayer4[16] = {0u, 8u, 2u, 10u, 12u, 4u, 14u, 6u, 3u, 11u, 1u, 9u, 15u, 7u, 13u, 5u};

// Punkt tarczy o promieniu 1 w kawałku cell (0..15, siatka 4 x 4) przesunięty w nim o liczbę losową hash.
// Kwadrat -> koło mapowaniem koncentrycznym (Shirley-Chiu), które zachowuje równe pola kawałków - 16 kawałków
// to 16 równych części tarczy.
float2 diskPoint(uint cell, uint hash)
{
    const float2 jitter = float2(float(hash & 0xFFFFu), float(hash >> 16u)) * (1.0 / 65536.0);
    const float2 u = (float2(float(cell & 3u), float(cell >> 2u)) + jitter) * 0.25;   // 0..1
    const float2 o = u * 2.0 - 1.0;
    if (o.x == 0.0 && o.y == 0.0) return float2(0.0, 0.0);
    float r;
    float theta;
    if (abs(o.x) > abs(o.y))
    {
        r = o.x;
        theta = (PI_RT / 4.0) * (o.y / o.x);
    }
    else
    {
        r = o.y;
        theta = PI_RT / 2.0 - (PI_RT / 4.0) * (o.x / o.y);
    }
    return r * float2(cos(theta), sin(theta));
}

// Punkt na tarczy o promieniu 1 dla piksela p: kawałek nr kBayer4[(p.x % 4, p.y % 4)] z siatki 4 x 4 + przesunięcie
// w kawałku stałe dla piksela (z mieszania jego współrzędnych). Każde okno 4 x 4 pikseli zawiera wszystkie kawałki raz.
float2 lightDiskSample(uint2 p)
{
    return diskPoint(kBayer4[(p.x & 3u) + (p.y & 3u) * 4u], pcgHash(p.x * 1973u + p.y * 9277u + 12345u));
}

// Przesunięcie w płaszczyźnie prostopadłej do kierunku dir: punkt tarczy (disk, promień 1) razy jej promień.
float3 offsetAcross(float3 dir, float2 disk, float radius)
{
    const float3 t = normalize(abs(dir.y) < 0.99 ? cross(dir, float3(0.0, 1.0, 0.0)) : cross(dir, float3(1.0, 0.0, 0.0)));
    const float3 b = cross(dir, t);
    return (t * disk.x + b * disk.y) * radius;
}

// Jeden promień z punktu origin (normalna N) do punktu disk (tarcza o promieniu 1) światła: 1 - widzi, 0 - zasłonięty
// albo punkt tarczy jest już pod powierzchnią, 2 - bez promienia (światło z tyłu powierzchni albo poza zasięgiem -
// i tak nie świeci, shadeSurface je pominie; liczy się jak oświetlone). hitT - odległość przeszkody (-1 - brak).
uint lightRayVisibility(LightData light, float3 origin, float3 N, float2 disk, float terrainSkip, out float hitT)
{
    hitT = -1.0;
    float3 dir;
    float tMax;
    const float size = lightSourceSize(light);
    if (uint(light.direction.w) == 1u)
    {
        const float3 L = light.direction.xyz;   // jednostkowy (LightData)
        if (dot(N, L) <= 0.0) return 2u;
        // Kierunek do punktu tarczy słońca: size = tangens promienia kątowego.
        dir = normalize(L + offsetAcross(L, disk, size));
        tMax = rt.rayLength;
    }
    else
    {
        const float3 toCenter = light.position.xyz - origin;
        const float dist = length(toCenter);
        if (dist >= light.params.z * kLightReachFactor) return 2u;
        if (dot(N, toCenter) <= 0.0) return 2u;
        // Punkt kuli światła widoczny z piksela: tarcza o promieniu kuli prostopadła do kierunku na środek
        // (kula widziana z daleka wygląda jak koło). Promień nie większy niż pół odległości - przy samej lampie.
        const float3 toLight = toCenter + offsetAcross(toCenter / max(dist, 1e-4), disk, min(size, dist * 0.5));
        const float len = length(toLight);
        dir = toLight / max(len, 1e-4);
        // Bez samej lampy: klosz, żarówka czy płomień otaczają światło i byłyby w BVH przeszkodą. Jak mapa cieni,
        // która zaczyna się kPointShadowNear od światła (light_types.slang).
        tMax = max(len - kPointShadowNear, 0.0);
    }
    // Promień do brzegu tarczy może już zejść pod powierzchnię - ten kawałek światła jest za nią (zasłonięty).
    if (dot(N, dir) <= 0.0) return 0u;
    hitT = traceOccluderDistance(origin, dir, tMax, terrainSkip);
    return hitT < 0.0 ? 1u : 0u;
}
