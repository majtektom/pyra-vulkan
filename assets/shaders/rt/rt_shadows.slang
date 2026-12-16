// =====================================================================================
// Cienie RT: dla każdego piksela G-Buffera i każdego światła, które w nim działa (kierunkowe + lista klastra -
// ta sama kolejność co pętla w shadeSurface), jeden promień w stronę światła. Zasłonięty = bit 0 w masce.
// Zamiast map cieni (4 kaskady słońca + 4 światła lokalne w atlasie): cień ma każde światło (do 84 na piksel - cała
// lista klastra: 63 lokalne + kierunkowe), bez "trądziku" i bez granic kaskad.
//
// Miękkie cienie (rt.softShadows = 1): światło nie jest punktem, tylko tarczą (słońce) albo kulą (żarówka) o rozmiarze
// lightSourceSize. Punkt częściowo zasłonięty widzi część tarczy - to półcień, szerszy im dalej od rzucającego.
// Jeden promień na piksel nie zmierzy "jaka część tarczy", więc piksele bloku 4 x 4 celują w 16 RÓŻNYCH kawałków
// tarczy (próbkowanie przeplatane - kawałek zależy od (x % 4, y % 4)): każde okno 4 x 4 pikseli zawiera
// wszystkie kawałki raz. Deferred uśrednia bity okna (mainShadowWindow, odczyt rtShadowValue
// w rt_lighting.slang) - 16 poziomów półcienia z jednego promienia na piksel, bez historii. Wzór jest stały w czasie,
// więc bez migotania; poza półcieniem (wszystkie bity okna równe) cień zostaje ostry co do piksela.
//
// Wyjście (RGBA32F, liczby całkowite do 2^24 zapisane dokładnie w float): x - bity 0..23 maski, y - 24..47,
// z - 48..71, w - numer klastra (12 bitów, klastrów jest 3456) + bity 72..83 maski razy 4096. Deferred bierze listę
// świateł z tego samego klastra - bez ryzyka, że zaokrąglenie na granicy klastrów da inną listę niż tu.
// Odczyt: rtShadowValue (shared/rt_lighting.slang).
// =====================================================================================

import rt.rt_common;
import shared.light_types;
import shared.light_clusters;
import shared.globals;
import rt.rt_push_common;
import shared.noise;   // pcgHash - przesunięcie punktu na tarczy światła

[[vk::binding(4, 1)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> shadowMask;
// Miękkie cienie: półcień do 4 świateł piksela (mainShadowWindow; encodeSoft, 0 - pusty kanał).
[[vk::binding(5, 1)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> shadowWindow;
// Ten sam półcień po rozmyciu (mainShadowBlur, promień 1-3 px wg szerokości półcienia) - czyta go deferred.
[[vk::binding(6, 1)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> shadowBlur;
// Znacznik kafelka 8 x 8 (1/8 rozdzielczości): 1 - któryś piksel ma półcień. Rozmycie pomija kafelki bez półcienia
// w okolicy, nie wczytując ich masek (przepustowość pamięci to tu główny koszt).
[[vk::binding(7, 1)]] [[vk::image_format("r32f")]] RWTexture2D<float> shadowTiles;
// Przeszkoda piksela (mainShadows): x - odległość od piksela do trafienia promienia cienia, y - numer światła listy + 1
// (pierwsze zasłonięte światło; 0 - żadne). Z niej mainShadowWindow szacuje szerokość półcienia.
[[vk::binding(8, 1)]] [[vk::image_format("rg16f")]] RWTexture2D<float2> shadowOccluder;
// Promień rozmycia półcienia piksela w pikselach (mainShadowWindow -> mainShadowBlur).
[[vk::binding(9, 1)]] [[vk::image_format("r16f")]] RWTexture2D<float> shadowBlurRadius;

// Najwięcej świateł z cieniem RT na piksel (bity maski); dalsze świecą bez cienia (tylko bez klastrów).
static const uint kMaxLightsInMask = 84u;

// Kolejność kawałków w bloku 4 x 4 (macierz Bayera): sąsiednie piksele celują w odległe kawałki tarczy, więc błąd
// uśrednienia nie układa się w schodki wzdłuż krawędzi półcienia.
static const uint kBayer4[16] = {0u, 8u, 2u, 10u, 12u, 4u, 14u, 6u, 3u, 11u, 1u, 9u, 15u, 7u, 13u, 5u};

// Punkt na tarczy o promieniu 1 dla piksela p: kawałek nr kBayer4[(p.x % 4, p.y % 4)] z siatki 4 x 4 + przesunięcie
// w kawałku stałe dla piksela (z mieszania jego współrzędnych). Kwadrat -> koło mapowaniem koncentrycznym
// (Shirley-Chiu), które zachowuje równe pola kawałków - 16 kawałków to 16 równych części tarczy.
float2 lightDiskSample(uint2 p)
{
    return diskPoint(kBayer4[(p.x & 3u) + (p.y & 3u) * 4u], pcgHash(p.x * 1973u + p.y * 9277u + 12345u));
}

// Punkt tarczy o promieniu 1 w kawałku cell (0..15, siatka 4 x 4) przesunięty w nim o liczbę losową hash.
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

// Jeden promień z punktu origin (normalna N) do punktu disk (tarcza o promieniu 1) światła: 1 - widzi, 0 - zasłonięty
// albo punkt tarczy jest już pod powierzchnią, 2 - bez promienia (światło z tyłu powierzchni albo poza zasięgiem -
// i tak nie świeci, shadeSurface je pominie; liczy się jak oświetlone).
uint lightRayVisibility(LightData light, float3 origin, float3 N, float2 disk, float terrainSkip, out float hitT)
{
    hitT = -1.0;
    float3 dir;
    float tMax;
    const float size = lightSourceSize(light);
    if (uint(light.direction.w) == 1u)
    {
        const float3 L = normalize(light.direction.xyz);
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

// Przesunięcie w płaszczyźnie prostopadłej do kierunku dir: punkt tarczy (disk, promień 1) razy jej promień.
float3 offsetAcross(float3 dir, float2 disk, float radius)
{
    const float3 t = normalize(abs(dir.y) < 0.99 ? cross(dir, float3(0.0, 1.0, 0.0)) : cross(dir, float3(1.0, 0.0, 0.0)));
    const float3 b = cross(dir, t);
    return (t * disk.x + b * disk.y) * radius;
}

// Jeden wątek = jeden piksel ekranu: promienie do świateł jego klastra, wynik jako maska bitów.
[numthreads(8, 8, 1)]
void mainShadows(uint3 id : SV_DispatchThreadID)
{
    const uint2 p = id.xy;
    if (p.x >= rt.outWidth || p.y >= rt.outHeight) return;
    const float depth = gbufferDepthIn.Load(int3(p, 0)).x;
    if (depth <= 0.0)   // tło - nic do cieniowania
    {
        shadowMask[p] = float4(16777215.0, 16777215.0, 16777215.0, 4095.0 * 4096.0);
        shadowOccluder[p] = float2(0.0, 0.0);
        return;
    }
    const float3 N = normalize(gbufferNormalIn.Load(int3(p, 0)).xyz * 2.0 - 1.0);
    const float3 pos = pixelWorldPosition(p, depth);
    const uint cluster = lightClustersEnabled != 0u ? clusterIndexAt(pos) : 0u;
    const LightRange range = lightsInCluster(cluster);
    const uint total = min(range.total, kMaxLightsInMask);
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
    const uint w0 = bits.x & 0xFFFFFFu;
    const uint w1 = (bits.x >> 24u) | ((bits.y & 0xFFFFu) << 8u);
    const uint w2 = (bits.y >> 16u) | ((bits.z & 0xFFu) << 16u);
    const uint w3 = (bits.z >> 8u) & 0xFFFu;
    shadowMask[p] = float4(float(w0), float(w1), float(w2), float(cluster | (w3 << 12u)));
}

// Kanał półcienia: część całkowita = numer światła listy + 1, ułamek = widoczność 0..1 (ściśnięta do 0,999, żeby nie
// przeskoczyć do następnej liczby całkowitej). 0 - pusty kanał. Odczyt: softLight / softVisibility (też rt_lighting.slang).
float encodeSoft(uint k, float visibility) { return float(k + 1u) + saturate(visibility) * 0.999; }
uint softLight(float c) { return uint(c) - 1u; }
float softVisibility(float c) { return saturate(frac(c) / 0.999); }

// Maska piksela q (84 bity) i jego klaster - odczyt zapisu mainShadows (ten sam układ co rtLoadShadowMask).
uint3 loadMask(int2 q, out uint cluster)
{
    const float4 m = shadowMask[q];
    const uint w1 = uint(m.y);
    const uint w2 = uint(m.z);
    const uint w3 = uint(m.w);
    cluster = w3 & 0xFFFu;
    return uint3(uint(m.x) | (w1 << 24u), (w1 >> 8u) | (w2 << 16u), (w2 >> 16u) | ((w3 >> 12u) << 8u));
}

// Bit k maski 84-bitowej.
uint maskBit(uint3 mask, uint k)
{
    uint word = mask.x;
    if (k >= 64u) word = mask.z;
    else if (k >= 32u) word = mask.y;
    return (word >> (k & 31u)) & 1u;
}

// Bity świateł kierunkowych (0..directionalLightCount-1). Tylko one mają ten sam numer w każdym klastrze, więc tylko
// dla nich sąsiad z innego klastra (granica klastrów świateł na ekranie) może się liczyć do półcienia - bez tego na
// granicy klastra brzeg cienia słońca dostawał "schodek" (piksele po obu stronach traciły połowę okna).
uint3 directionalBitMask()
{
    const uint n = min(directionalLightCount, kMaxLightsInMask);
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
        L = normalize(light.direction.xyz);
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
// kMaxBlurRadiusF (szeroki półcień - ziarno 16 poziomów okna rozmyte mocniej). Bez danych o przeszkodzie (żaden
// sąsiad nie ma trafienia tego światła) - kDefaultBlurRadius.
static const float kMaxBlurRadiusF = 3.0;   // = kBlurRadius (kafelek mainShadowBlur)
static const float kDefaultBlurRadius = 3.0;
float blurRadiusFor(LightData light, float3 pos, float3 N, float dOcc, float depth)
{
    return clamp(penumbraPixels(light, pos, N, dOcc, depth) * 0.33, 1.0, kMaxBlurRadiusF);
}

// Miękkie cienie, krok 2 (po mainShadows): dla świateł, których bity w oknie 4 x 4 piksela się różnią (półcień),
// część okna, która je widzi. Okno = przesunięcia -2..1 w obu osiach, więc zawiera każdy kawałek tarczy światła raz
// (lightDiskSample). Sąsiad liczy się, gdy ma ten sam klaster (te same światła pod tymi samymi bitami) - albo dla świateł
// kierunkowych dowolny klaster (directionalBitMask) - i leży na
// płaszczyźnie piksela - cień tła nie rozmywa się na obiekt przed nim. Wynik: do 4 świateł, każde jako liczba
// encodeSoft (numer światła + widoczność, 0 - pusty kanał). Deferred (rtShadowValue w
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
            lit += maskBit(tileMask[t], k);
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
        result[found] = encodeSoft(k, float(lit) / float(count));
        found += 1u;
    }
    return float4(result[0], result[1], result[2], result[3]);
}

// Miękkie cienie, krok 3: rozmycie półcienia z promieniem piksela (shadowBlurRadius z mainShadowWindow: 1-3 px wg
// szerokości półcienia; wagi namiotowe, np. promień 3: 1 2 3 4 3 2 1). 16 kawałków tarczy z okna 4 x 4 to tylko
// 16 poziomów i ziarno na szerokim półcieniu (cień daleko od rzucającego); stałe rozmycie albo zostawiało ziarno
// (5 x 5), albo rozmywało też cień przy styku (7 x 7). Grupa 8 x 8 wczytuje kafelek 14 x 14 (obwódka 3) do pamięci
// grupy raz, potem rozmywa rozdzielnie: poziomo 14 wierszy x 8 kolumn do pamięci grupy (promień wpisu), pionowo do
// wyniku (promień piksela). Kafelki bez półcienia (znacznik kafelka z mainShadowWindow) nic nie wczytują i zapisują 0.
// Próby: promień do 5 px (kafelek 18 x 18) - obraz prawie ten sam, a rozmycie 2 razy droższe (+0,3 ms); 8 dodatkowych
// promieni na piksel półcienia - podobnie gładko, ale 0,7-1,5 ms więcej w 15 i 08 (las to półcień prawie wszędzie).
// Sąsiad liczy się, gdy leży na płaszczyźnie piksela i ma ten sam klaster (dla świateł kierunkowych - dowolny). Wartość sąsiada dla światła k: jego kanał
// z tym światłem, a gdy sąsiad nie ma półcienia dla k - jego ostry bit (0 albo 1), więc półcień płynnie przechodzi
// w pełny cień i pełne światło. Wynik czyta deferred (rtShadowValue).
static const uint kBlurRadius = 3u;                     // największy promień (= kMaxBlurRadiusF)
static const uint kBlurTile = 8u + 2u * kBlurRadius;   // 14
groupshared float4 blurSoft[kBlurTile * kBlurTile];
groupshared uint3 blurMask[kBlurTile * kBlurTile];
groupshared uint blurCluster[kBlurTile * kBlurTile];
groupshared float4 blurPlane[kBlurTile * kBlurTile];   // xyz - normalna, w - głębokość (0 - tło)
groupshared float3 blurPos[kBlurTile * kBlurTile];
groupshared float blurRadius[kBlurTile * kBlurTile];   // promień rozmycia wpisu (0 - bez półcienia)
groupshared float4 blurRow[kBlurTile * 8u];            // po rozmyciu poziomym: wiersze kafelka x kolumny grupy

// Wartość światła k u sąsiada: jego kanał z tym światłem (soft), inaczej ostry bit z maski.
float neighborVisibility(float4 soft, uint3 mask, uint k)
{
    float v = float(maskBit(mask, k));
    [unroll]
    for (uint j = 0u; j < 4u; ++j)
        if (soft[j] != 0.0 && softLight(soft[j]) == k) v = softVisibility(soft[j]);
    return v;
}

// Czy wpis kafelka t leży na tej samej powierzchni co wpis c (płaszczyzna c; tło się nie liczy). Klaster sprawdza
// blurLine osobno - sąsiad z innego klastra liczy się tylko dla świateł kierunkowych.
bool samePlane(uint c, uint t)
{
    if (blurPlane[t].w <= 0.0) return false;
    const float tolerance = 0.01 * blurPlane[c].w + 0.01;
    return abs(dot(blurPlane[c].xyz, blurPos[t] - blurPos[c])) <= tolerance;
}

// Rozmycie 1D wpisu c kafelka wzdłuż kroku stride (1 - poziomo, kBlurTile - pionowo) z promieniem radius: dla każdego
// z kanałów c średnia ważona sąsiadów na tej samej powierzchni (waga namiotowa radius + 1 - odległość). Wartości:
// blurSoft (poziomo) albo blurRow (pionowo - wtedy wiersz wokół rowCenter).
float4 blurLine(uint c, float4 own, int stride, bool vertical, uint rowCenter, float radius)
{
    uint4 lights = uint4(0u, 0u, 0u, 0u);
    [unroll]
    for (uint ch = 0u; ch < 4u; ++ch)
        if (own[ch] != 0.0) lights[ch] = softLight(own[ch]);
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float4 weightSum = float4(0.0, 0.0, 0.0, 0.0);   // osobno na kanał - sąsiad z innego klastra tylko dla kierunkowych
    [unroll]
    for (int o = -int(kBlurRadius); o <= int(kBlurRadius); ++o)
    {
        const float w = radius + 1.0 - abs(float(o));   // namiot, np. promień 3: 1 2 3 4 3 2 1
        if (w <= 0.0) continue;
        const uint t = uint(int(c) + o * stride);
        if (o != 0 && !samePlane(c, t)) continue;
        const bool sameCluster = blurCluster[t] == blurCluster[c];
        const float4 soft = vertical ? blurRow[uint(int(rowCenter) + o * 8)] : blurSoft[t];
        [unroll]
        for (uint ch = 0u; ch < 4u; ++ch)
        {
            if (own[ch] == 0.0 || !(sameCluster || lights[ch] < directionalLightCount)) continue;
            sum[ch] += w * neighborVisibility(soft, blurMask[t], lights[ch]);
            weightSum[ch] += w;
        }
    }
    float4 result = float4(0.0, 0.0, 0.0, 0.0);
    [unroll]
    for (uint ch = 0u; ch < 4u; ++ch)
        if (own[ch] != 0.0) result[ch] = encodeSoft(lights[ch], sum[ch] / weightSum[ch]);
    return result;
}

[numthreads(8, 8, 1)]
void mainShadowBlur(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint thread : SV_GroupIndex)
{
    // Rozmywa się tylko piksel z własnym półcieniem, a taki leży w kafelku oznaczonym przez mainShadowWindow - grupa
    // bez znacznika (większość ekranu) zapisuje 0 bez wczytywania kafelka. Sąsiednie kafelki są tylko obwódką (próbki).
    // Warunek jest wspólny dla grupy, więc bariery niżej są bezpieczne.
    if (shadowTiles[group.xy] == 0.0)
    {
        if (id.x < rt.outWidth && id.y < rt.outHeight) shadowBlur[id.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    const int2 tileOrigin = int2(group.xy * 8u) - int(kBlurRadius);
    for (uint i = thread; i < kBlurTile * kBlurTile; i += 64u)
    {
        const int2 q = tileOrigin + int2(int(i % kBlurTile), int(i / kBlurTile));
        uint cluster = 0xFFFFFFFFu;
        uint3 m = uint3(0u, 0u, 0u);
        float4 soft = float4(0.0, 0.0, 0.0, 0.0);
        float4 plane = float4(0.0, 1.0, 0.0, 0.0);
        float3 pos = float3(0.0, 0.0, 0.0);
        float radius = 0.0;
        if (all(q >= 0) && q.x < int(rt.outWidth) && q.y < int(rt.outHeight))
        {
            const float d = gbufferDepthIn.Load(int3(q, 0)).x;
            if (d > 0.0)
            {
                m = loadMask(q, cluster);
                soft = shadowWindow[q];
                pos = pixelWorldPosition(uint2(q), d);
                if (any(soft != 0.0))   // normalna i promień potrzebne tylko wpisom, które same się rozmywają
                {
                    plane = float4(normalize(gbufferNormalIn.Load(int3(q, 0)).xyz * 2.0 - 1.0), d);
                    radius = shadowBlurRadius[q];
                }
                else
                    plane.w = d;
            }
        }
        blurSoft[i] = soft;
        blurRadius[i] = radius;
        blurMask[i] = m;
        blurCluster[i] = cluster;
        blurPlane[i] = plane;
        blurPos[i] = pos;
    }
    GroupMemoryBarrierWithGroupSync();

    // Poziomo: wszystkie kBlurTile wierszy kafelka (obwódka pionowa też), 8 kolumn grupy.
    for (uint i = thread; i < kBlurTile * 8u; i += 64u)
    {
        const uint c = (i / 8u) * kBlurTile + (i % 8u) + kBlurRadius;
        const float4 own = blurSoft[c];
        float4 row = own;
        if (any(own != 0.0)) row = blurLine(c, own, 1, false, 0u, blurRadius[c]);
        blurRow[i] = row;
    }
    GroupMemoryBarrierWithGroupSync();

    // Pionowo z wyników poziomych - wynik piksela.
    const uint2 p = id.xy;
    if (p.x >= rt.outWidth || p.y >= rt.outHeight) return;
    const uint2 local = p - group.xy * 8u;
    const uint c = (local.y + kBlurRadius) * kBlurTile + local.x + kBlurRadius;
    const uint rowCenter = (local.y + kBlurRadius) * 8u + local.x;
    const float4 own = blurRow[rowCenter];
    float4 result = own;
    if (any(own != 0.0)) result = blurLine(c, own, int(kBlurTile), true, rowCenter, blurRadius[c]);
    shadowBlur[p] = result;
}
