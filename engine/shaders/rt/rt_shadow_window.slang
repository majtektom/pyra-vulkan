// =====================================================================================
// Miękkie cienie RT, krok 2 (po mainShadows w rt_shadows.slang): dla świateł, których bity w oknie 4 x 4 piksela się
// różnią (półcień), część okna, która je widzi - do 4 świateł na piksel - i promień rozmycia półcienia dla kroku 3
// (rt_shadow_blur.slang) z odległości przeszkody (wzór jak w PCSS). Zapisuje też znacznik kafelka 8 x 8 z półcieniem.
// =====================================================================================

import rt.rt_common;
import rt.rt_pixel_common;
import rt.rt_push_common;
import rt.rt_shadow_common;
import shared.lighting.light_types;
import shared.lighting.light_clusters;
import shared.frame.globals;
import shared.raytracing.rt_shadow_encoding;
import shared.frame.scene_lights;

// Bity świateł kierunkowych (0..directionalLightCount-1). Tylko one mają ten sam numer w każdym klastrze, więc tylko
// dla nich sąsiad z innego klastra (granica klastrów świateł na ekranie) może się liczyć do półcienia - bez tego na
// granicy klastra brzeg cienia słońca dostawał "schodek" (piksele po obu stronach traciły połowę okna).
uint3 directionalBitMask()
{
    const uint n = min(directionalLightCount, kRtMaxShadowLights);
    uint3 m = uint3(0u, 0u, 0u);
    if (n >= 32u) m.x = 0xFFFFFFFFu;
    else m.x = (1u << n) - 1u;
    if (n >= 64u) m.y = 0xFFFFFFFFu;
    else if (n > 32u) m.y = (1u << (n - 32u)) - 1u;
    if (n > 64u) m.z = (1u << (n - 64u)) - 1u;
    return m;
}

// Maski i pozycje świata grupy 8 x 8 z obwódką okna (2 piksele z lewej/góry, 1 z prawej/dołu) = 11 x 11, wczytane
// raz do pamięci grupy - zamiast 16 odczytów obrazu na piksel. Klaster 0xFFFFFFFF - poza ekranem albo tło.
static const uint kTile = 11u;
groupshared uint tileHasPenumbra;   // czy któryś piksel grupy ma półcień (znacznik kafelka dla mainShadowBlur)
groupshared uint3 tileMask[kTile * kTile];
groupshared uint tileCluster[kTile * kTile];
groupshared float3 tilePos[kTile * kTile];
groupshared float2 tileOccluder[kTile * kTile];   // shadowOccluder sąsiadów (szerokość półcienia)

// Najwięcej świateł w półcieniu jednego piksela (kanały wyniku); dalsze dostają ostry bit piksela.
static const uint kSoftLights = 4u;

// Szerokość półcienia w pikselach ekranu dla przeszkody w odległości dOcc od punktu pos (normalna N, głębokość depth).
// Podobne trójkąty: tarcza światła o promieniu R widziana z punktu zasłania się na odcinku 2R razy dOcc / (D - dOcc)
// (D - odległość do światła); dla słońca D jest nieskończone, a R / D = tangens promienia kątowego. Na powierzchni
// ukośnej do światła półcień się wydłuża (dzielenie przez cos kąta), a piksel ma w świecie 2 x głębokość / (proj[1][1]
// x wysokość ekranu). Ten sam wzór co w PCSS (miękkie mapy cieni), tylko odległość przeszkody daje promień, nie mapa.
float penumbraPixels(LightData light, float3 pos, float3 N, float dOcc, float depth)
{
    const float size = lightSourceSize(light) * rt.softShadows;
    float3 L;
    float world;
    if (uint(light.direction.w) == 1u)
    {
        L = light.direction.xyz;   // jednostkowy (LightData)
        world = 2.0 * dOcc * size;
    }
    else
    {
        const float3 toLight = light.position.xyz - pos;
        const float D = max(length(toLight), 1e-4);
        L = toLight / D;
        world = 2.0 * min(size, D * 0.5) * dOcc / max(D - dOcc, 0.05 * D);
    }
    world /= max(dot(N, L), 0.2);
    const float pixel = 2.0 * depth / (abs(proj[1][1]) * float(rt.fullHeight));
    return world / max(pixel, 1e-6);
}

// Promień rozmycia piksela półcienia: ok. 1/3 szerokości półcienia, od 1 px (cień przy styku zostaje ostry) do
// kMaxShadowBlurRadius (szeroki półcień - ziarno 16 poziomów okna rozmyte mocniej). Bez danych o przeszkodzie
// (żaden sąsiad nie ma trafienia tego światła) - kDefaultBlurRadius.
static const float kDefaultBlurRadius = 3.0;
float blurRadiusFor(LightData light, float3 pos, float3 N, float dOcc, float depth)
{
    return clamp(penumbraPixels(light, pos, N, dOcc, depth) * 0.33, 1.0, float(kMaxShadowBlurRadius));
}

// Półcień piksela p (local - jego miejsce w grupie 8 x 8; w kafelku pamięci grupy local + 2) - patrz mainShadowWindow.
// radius - promień rozmycia w mainShadowBlur (blurRadiusFor; 0 - piksel bez półcienia).
float4 softWindowAt(uint2 p, uint2 local, out float radius)
{
    radius = 0.0;
    const float depth = gbufferDepthIn.Load(int3(p, 0)).x;
    const uint3 own = tileMask[(local.y + 2u) * kTile + local.x + 2u];
    const uint ownCluster = tileCluster[(local.y + 2u) * kTile + local.x + 2u];
    // Najpierw tanio - same maski: jest różnica w oknie? Sąsiad z innego klastra (nie tło) daje tylko bity świateł
    // kierunkowych (shared).
    const uint3 shared = directionalBitMask();
    uint sameCluster = 0u;
    uint otherCluster = 0u;
    uint3 anyLit = own;
    uint3 allLit = own;
    [unroll]
    for (uint i = 0u; i < 16u; ++i)
    {
        const uint t = (local.y + (i >> 2u)) * kTile + local.x + (i & 3u);
        const uint3 m = tileMask[t];
        if (tileCluster[t] == ownCluster)
        {
            sameCluster |= 1u << i;
            anyLit |= m;
            allLit &= m;
        }
        else if (tileCluster[t] != 0xFFFFFFFFu)
        {
            otherCluster |= 1u << i;
            anyLit |= m & shared;
            allLit &= m | ~shared;
        }
    }
    if (depth <= 0.0 || all((anyLit & ~allLit) == 0u)) return float4(0.0, 0.0, 0.0, 0.0);
    // Półcień możliwy - zostają tylko sąsiedzi na tej samej powierzchni (tolerancja rośnie z odległością).
    const float3 N = normalize(gbufferNormalIn.Load(int3(p, 0)).xyz * 2.0 - 1.0);
    const float3 pos = tilePos[(local.y + 2u) * kTile + local.x + 2u];
    const float tolerance = 0.01 * depth + 0.01;
    uint neighbors = 0u;        // sąsiedzi z tego samego klastra - wszystkie światła
    uint otherNeighbors = 0u;   // z innego klastra - tylko światła kierunkowe
    anyLit = own;
    allLit = own;
    for (uint i = 0u; i < 16u; ++i)
    {
        const bool same = (sameCluster & (1u << i)) != 0u;
        if (!same && (otherCluster & (1u << i)) == 0u) continue;
        const uint t = (local.y + (i >> 2u)) * kTile + local.x + (i & 3u);
        if (abs(dot(N, tilePos[t] - pos)) > tolerance) continue;
        const uint3 m = tileMask[t];
        if (same)
        {
            neighbors |= 1u << i;
            anyLit |= m;
            allLit &= m;
        }
        else
        {
            otherNeighbors |= 1u << i;
            anyLit |= m & shared;
            allLit &= m | ~shared;
        }
    }
    const uint3 penumbra = anyLit & ~allLit;
    // Do 4 świateł półcienia (od początku listy - słońce pierwsze): ile pikseli okna je widzi.
    float result[kSoftLights] = {0.0, 0.0, 0.0, 0.0};
    uint found = 0u;
    uint3 left = penumbra;   // światła półcienia jeszcze nie policzone - kolejne ustawione bity (firstbitlow)
    while (found < kSoftLights && any(left != 0u))
    {
        uint k;
        if (left.x != 0u)
        {
            k = firstbitlow(left.x);
            left.x &= left.x - 1u;
        }
        else if (left.y != 0u)
        {
            k = 32u + firstbitlow(left.y);
            left.y &= left.y - 1u;
        }
        else
        {
            k = 64u + firstbitlow(left.z);
            left.z &= left.z - 1u;
        }
        uint lit = 0u;
        uint count = 0u;
        uint usable = neighbors;
        if (k < directionalLightCount) usable |= otherNeighbors;
        float occluderSum = 0.0;   // odległości przeszkód tego światła u sąsiadów (tylko pierwsze światło półcienia)
        float occluderCount = 0.0;
        for (uint i = 0u; i < 16u; ++i)
        {
            if ((usable & (1u << i)) == 0u) continue;
            const uint t = (local.y + (i >> 2u)) * kTile + local.x + (i & 3u);
            lit += rtMaskBit(tileMask[t], k);
            count += 1u;
            if (found == 0u && tileOccluder[t].y == float(k + 1u))
            {
                occluderSum += tileOccluder[t].x;
                occluderCount += 1.0;
            }
        }
        if (found == 0u)
        {
            radius = kDefaultBlurRadius;
            if (occluderCount > 0.0)
                radius = blurRadiusFor(sceneLights[lightIndexIn(lightsInCluster(ownCluster), k)], pos, N,
                                       occluderSum / occluderCount, depth);
        }
        result[found] = rtEncodeSoft(k, float(lit) / float(count));
        found += 1u;
    }
    return float4(result[0], result[1], result[2], result[3]);
}

// Miękkie cienie, krok 2 (po mainShadows): dla świateł, których bity w oknie 4 x 4 piksela się różnią (półcień),
// część okna, która je widzi. Okno = przesunięcia -2..1 w obu osiach, więc zawiera każdy kawałek tarczy światła raz
// (lightDiskSample). Sąsiad liczy się, gdy ma ten sam klaster (te same światła pod tymi samymi bitami) - albo dla świateł
// kierunkowych dowolny klaster (directionalBitMask) - i leży na
// płaszczyźnie piksela - cień tła nie rozmywa się na obiekt przed nim. Wynik: do 4 świateł, każde jako liczba
// rtEncodeSoft (numer światła + widoczność, 0 - pusty kanał). Deferred (rtShadowValue w
// rt_lighting.slang) tylko porównuje numer światła - przebieg compute zamiast uśredniania w deferred, bo pętla po
// sąsiadach w dużym shaderze oświetlenia spowalniała go także tam, gdzie półcienia nie ma.
[numthreads(8, 8, 1)]
void mainShadowWindow(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint thread : SV_GroupIndex)
{
    const int2 tileOrigin = int2(group.xy * 8u) - 2;
    for (uint i = thread; i < kTile * kTile; i += 64u)
    {
        const int2 q = tileOrigin + int2(int(i % kTile), int(i / kTile));
        uint cluster = 0xFFFFFFFFu;
        uint3 m = uint3(0u, 0u, 0u);
        float3 pos = float3(0.0, 0.0, 0.0);
        float2 occluder = float2(0.0, 0.0);
        if (all(q >= 0) && q.x < int(rt.outWidth) && q.y < int(rt.outHeight))
        {
            const float d = gbufferDepthIn.Load(int3(q, 0)).x;
            if (d > 0.0)
            {
                m = loadMask(q, cluster);
                pos = pixelWorldPosition(uint2(q), d);
                occluder = shadowOccluder[q];
            }
        }
        tileMask[i] = m;
        tileCluster[i] = cluster;
        tilePos[i] = pos;
        tileOccluder[i] = occluder;
    }
    if (thread == 0u) tileHasPenumbra = 0u;
    GroupMemoryBarrierWithGroupSync();

    // Bez wcześniejszego return - wszystkie wątki muszą dojść do drugiej bariery (znacznik kafelka).
    const uint2 p = id.xy;
    const bool inside = p.x < rt.outWidth && p.y < rt.outHeight;
    float4 result = float4(0.0, 0.0, 0.0, 0.0);
    if (inside)
    {
        float radius;
        result = softWindowAt(p, p - group.xy * 8u, radius);
        shadowWindow[p] = result;
        shadowBlurRadius[p] = radius;
    }
    if (any(result != 0.0)) InterlockedOr(tileHasPenumbra, 1u);
    GroupMemoryBarrierWithGroupSync();
    if (thread == 0u) shadowTiles[group.xy] = float(tileHasPenumbra);
}
