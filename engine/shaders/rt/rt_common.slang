// =====================================================================================
// ŚLEDZENIE PROMIENI (ray query) - scena w BVH: trafienia, ich kolor i światło. Wspólne dla przebiegów compute RT
// (rt_shadows.slang, rt_gi.slang, rt_reflect.slang) i dla shadera pikseli oceanu (ocean.slang, reflectionRtMain).
// To, co dotyczy piksela G-Buffera, jest osobno w rt_pixel_common.slang - ocean w G-Bufferze nie leży.
//
// Ray query = zapytanie o promień z dowolnego shadera (compute, piksele), bez osobnego potoku RT: shader pyta
// strukturę przyspieszającą sceny (TLAS - drzewo BVH, renderer_raytracing.cpp), co leży na drodze promienia.
// Dane klatki (kamera, światła, klastry, materiały) to te same pliki co oświetlenie deferred - ten sam UBO,
// listy świateł klastrów, rekord materiału - więc RT widzi dokładnie te same światła i barwy co rasteryzacja.
// =====================================================================================

import shared.frame.globals;          // UBO klatki, tekstury bindless, sceneLights
import shared.lighting.light_clusters;   // lightsInCluster / clusterIndexAt - te same listy świateł co deferred
import shared.object.terrain_height;    // terrainHeightAt, terrainNormalAt - prawdziwa powierzchnia terenu teselowanego
import shared.lighting.light_eval;        // unpackDirectLight - te same wzory zasięgu i stożka co deferred

import shared.material.material_data;
import shared.math.noise;           // pcgHash - liczby losowe promieni

// Rekord materiału trafionego obiektu: material_data.slang czyta materials[currentMaterialIndex()] - tu numer
// to zmienna ustawiana przed odczytem (useMaterial), a nie pole push constants rysowanego obiektu.
static uint hitMaterialIndex = 0u;
export uint currentMaterialIndex()
{
    return hitMaterialIndex;
}

static const float PI_RT = 3.14159265;

// --- set 1: scena RT (push descriptors: RayTracer::traceRays, RayTracer::bindScene) ---
[[vk::binding(0, 1)]] RaytracingAccelerationStructure sceneTlas;

// Opis obiektu w TLAS (numer = InstanceID): gdzie leżą jego wierzchołki i indeksy (adresy GPU) i który rekord
// materiału go opisuje. Układ = RtInstanceData w renderer_impl.h. Wierzchołek = struct Vertex (11 liczb float).
struct RtInstance
{
    uint64_t vertexAddress;
    uint64_t indexAddress;
    uint materialIndex;
    uint flags;          // bit 0: test alfy (liście, siatki), bit 1: teren (barwa z pierwszej warstwy)
    uint pad0;
    uint pad1;
};
[[vk::binding(1, 1)]] StructuredBuffer<RtInstance> rtInstances;

import shared.lighting.light_types;
import shared.frame.bindless;
import shared.frame.scene_lights;
import shared.object.impostor_cards;

static const uint kVertexFloats = 11u;   // sizeof(Vertex) / 4
static const uint kFlagAlphaTest = 1u;
static const uint kFlagTerrain = 2u;     // teren - w TLAS jako "nie pełny" (acceptCandidate)
static const uint kFlagTransparent = 4u; // przezroczysty materiał - zatrzymuje promień z szansą = alfa

// Próg dla przezroczystych obiektów (przezroczystość stochastyczna): trafienie liczy się, gdy alfa > próg. Ustawia go
// przebieg przed śledzeniem: cienie - stały próg piksela, różny w każdym pikselu okna 4 x 4 (uśrednienie półcienia
// daje cień o sile ~alfa), oświetlenie i odbicia - losowy co klatkę (średnia w czasie). 0,5 - jak próg map cieni.
static float rtAlphaThreshold = 0.5;

// Dane punktu na trójkącie: położenie, normalna (układ obiektu), UV i kolor wierzchołków - z wag barycentrycznych.
struct HitVertex
{
    float3 position;
    float2 uv;
    float3 normal;
    float3 color;
};
// Odczyt trzech wierzchołków trafionego trójkąta z bufora siatki (adres GPU instancji) i mieszanie ich wagami bary.
HitVertex fetchHit(RtInstance inst, uint primitive, float2 bary)
{
    const float3 w = float3(1.0 - bary.x - bary.y, bary.x, bary.y);
    HitVertex h;
    h.position = float3(0.0, 0.0, 0.0);
    h.uv = float2(0.0, 0.0);
    h.normal = float3(0.0, 0.0, 0.0);
    h.color = float3(0.0, 0.0, 0.0);
    [unroll]
    for (uint k = 0u; k < 3u; ++k)
    {
        // Indeks wierzchołka z bufora indeksów i sam wierzchołek z bufora wierzchołków - odczyt po adresie GPU
        // (wskaźnik Slanga z liczby 64-bitowej; pola po jednej liczbie float - wierzchołek ma 44 B, bez wyrównania 16).
        const uint index = ((uint*)inst.indexAddress)[primitive * 3u + k];
        let v = (float*)(inst.vertexAddress + uint64_t(index) * (kVertexFloats * 4u));
        h.position += float3(v[0], v[1], v[2]) * w[k];
        h.normal += float3(v[3], v[4], v[5]) * w[k];
        h.color += float3(v[6], v[7], v[8]) * w[k];
        h.uv += float2(v[9], v[10]) * w[k];
    }
    return h;
}

// UV tekstury materiału (skala i przesunięcie z rekordu - jak materialUv, bez przesuwania w czasie).
float2 materialUvAt(float2 uv)
{
    const float4 t = materialUvTransform();
    return uv * t.xy + t.zw;
}

// Czy kandydat na trafienie zatrzymuje promień. Do shadera trafiają tylko obiekty oznaczone w TLAS jako
// "nie całkiem pełne" (renderer_raytracing.cpp):
//   * test alfy (liście, siatki) - alfa tekstury * alfa koloru >= próg, jak odrzucanie w G-Bufferze; przezroczyste
//     materiały - alfa > rtAlphaThreshold (zatrzymują promień z szansą równą alfie),
//   * teren - BVH ma siatkę CPU, a na ekranie jest teren teselowany z mapy wysokości (siatka CPU jest wtedy o poziom
//     rzadsza - jej duże trójkąty potrafią wystawać nad prawdziwą powierzchnię). Teselowany: trafienie liczy się tylko
//     wtedy, gdy punkt leży pod prawdziwą powierzchnią (ta sama terrainHeightAt co ekran i mapy cieni). Bez teselacji
//     siatka jest ta sama co na ekranie - pomijamy tylko trafienia bliżej niż terrainSkip (rzadsze LOD w oddali).
// objectDir - kierunek promienia w tym układzie (wybór prostokąta impostora).
// objectPos - punkt kandydata w układzie obiektu (dla terenu: lokalny układ mapy wysokości).
bool acceptCandidate(uint instanceId, uint primitive, float2 bary, float t, float3 objectPos, float3 objectDir, float terrainSkip)
{
    const RtInstance inst = rtInstances[instanceId];
    hitMaterialIndex = inst.materialIndex;
    if ((inst.flags & kFlagTerrain) != 0u)
    {
        if (terrainHeightmapEnabled())
        {
            const MaterialData tm = material();
            const float h = terrainHeightAt(textures[NonUniformResourceIndex(tm.terrainHeightmapTextureSet)], globalSampler,
                                            objectPos.xz, tm.layerWorldSize, tm.terrainScaleY);
            return objectPos.y <= h + 0.05;
        }
        return t > terrainSkip;
    }
    const HitVertex h = fetchHit(inst, primitive, bary);
    const MaterialData m = material();
    // Impostor: promień widzi tylko prostokąt zwrócony do swojego początku (jak kamera i mapa cieni).
    if (m.impostorCards != 0u && !impostorCardChosen(impostorCardOffset(h.normal, -objectDir), float2(0.0, 0.0)))
        return false;
    const float alpha = textures[NonUniformResourceIndex(m.baseColorTextureSet)]
                            .SampleLevel(globalSampler, materialUvAt(h.uv), 0.0).a * m.baseColorFactor.a;
    if ((inst.flags & kFlagTransparent) != 0u) return alpha > rtAlphaThreshold;
    return alpha >= m.alphaMaskCutoff;
}

// Wywołanie acceptCandidate dla bieżącego kandydata zapytania (punkt w układzie obiektu z promienia obiektu).
bool acceptCurrentCandidate<let Flags : uint>(RayQuery<Flags> q, float terrainSkip)
{
    const float t = q.CandidateTriangleRayT();
    return acceptCandidate(q.CandidateInstanceID(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics(), t,
                           q.CandidateObjectRayOrigin() + q.CandidateObjectRayDirection() * t, q.CandidateObjectRayDirection(), terrainSkip);
}

// Wysokość punktu nad prawdziwą powierzchnią terenu z mapy wysokości (układ terenu; ujemna - pod ziemią).
float heightAboveTerrain(MaterialData m, float3 p)
{
    return p.y - terrainHeightAt(textures[NonUniformResourceIndex(m.terrainHeightmapTextureSet)], globalSampler, p.xz,
                                 m.layerWorldSize, m.terrainScaleY);
}

// Przejście promienia przez powierzchnię terenu w pobliżu odległości t: znad ziemi idziemy naprzód, spod ziemi wstecz,
// krokami rosnącymi od ułamka teksela mapy (unit), a znalezione przejście zawęża połowienie. -1 - nie ma go w zasięgu kroków.
float walkToTerrain(MaterialData m, float3 origin, float3 dir, float t, float unit)
{
    const bool above = heightAboveTerrain(m, origin + dir * t) > 0.0;
    float previous = t;
    for (int step = 1; step <= 16; ++step)
    {
        const float next = max(t + (above ? unit : -unit) * float(step * step), 0.0);
        if ((heightAboveTerrain(m, origin + dir * next) > 0.0) != above)
        {
            float outside = above ? previous : next;   // punkt nad powierzchnią
            float inside = above ? next : previous;    // punkt pod nią
            for (int r = 0; r < 5; ++r)
            {
                const float middle = (outside + inside) * 0.5;
                if (heightAboveTerrain(m, origin + dir * middle) > 0.0) outside = middle;
                else inside = middle;
            }
            return outside;
        }
        previous = next;
    }
    return -1.0;
}

// Gdzie promień naprawdę przecina teren z mapy wysokości, gdy w BVH trafił rzadszą siatkę CPU w odległości t (promień
// w układzie terenu, meshNormal - normalna siatki w trafieniu). Siatka leży raz nad, raz pod prawdziwą powierzchnią, więc
// szukamy przejścia w pobliżu t. Promień znad wody przy samym klifie potrafi zacząć się już ZA siatką (wystaje ona przed
// klif) i trafia ją dopiero od środka, po drugiej stronie góry - wtedy przejścia szukamy najpierw od początku promienia.
// -1 - promień minął teren.
// Zwykłe acceptCandidate odrzuca punkty nad powierzchnią bez szukania - to zostawia dziury w stokach; cieniom
// i rozproszonemu światłu nie szkodzą, w lustrzanym odbiciu byłoby przez nie widać niebo.
float terrainCrossing(MaterialData m, float3 origin, float3 dir, float t, float3 meshNormal)
{
    uint width, height;
    textures[NonUniformResourceIndex(m.terrainHeightmapTextureSet)].GetDimensions(width, height);
    const float unit = 0.2 * m.layerWorldSize / max(float(width), 1.0) / max(length(dir), 1e-6);
    if (dot(meshNormal, dir) > 0.0)
    {
        const float nearOrigin = walkToTerrain(m, origin, dir, 0.0, unit);
        if (nearOrigin >= 0.0) return nearOrigin;
    }
    const float nearHit = walkToTerrain(m, origin, dir, t, unit);
    if (nearHit >= 0.0 || heightAboveTerrain(m, origin + dir * t) > 0.0) return nearHit;
    return t;
}

// Jak daleko od piksela ekranu pomijać teren (patrz acceptCandidate): siatka CPU dalekich kawałków terenu jest
// rzadsza (LOD), więc odchyłka rośnie z odległością od kamery.
float terrainSkipDistance(float viewDepth) { return 1.0 + viewDepth * 0.01; }

// Promień cienia: 1 - nic go nie zasłania do odległości tMax, 0 - zasłonięty. Pierwsze trafienie kończy szukanie.
// terrainSkip - patrz acceptCandidate (0 - promień z punktu na samej siatce BVH).
float traceVisibility(float3 origin, float3 dir, float tMax, float terrainSkip)
{
    return traceOccluderDistance(origin, dir, tMax, terrainSkip) < 0.0 ? 1.0 : 0.0;
}

// Promień cienia z odległością przeszkody: -1 - nic go nie zasłania, inaczej odległość od początku promienia do
// trafienia. Pierwsze znalezione trafienie kończy szukanie, więc to nie zawsze NAJBLIŻSZA przeszkoda - do szacowania
// szerokości półcienia (rt_shadows.slang) to wystarcza.
float traceOccluderDistance(float3 origin, float3 dir, float tMax, float terrainSkip)
{
    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = dir;
    ray.TMin = 0.0;
    ray.TMax = tMax;
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
    q.TraceRayInline(sceneTlas, RAY_FLAG_NONE, 0xFF, ray);
    while (q.Proceed())
    {
        if (q.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE && acceptCurrentCandidate(q, terrainSkip))
            q.CommitNonOpaqueTriangleHit();
    }
    if (q.CommittedStatus() == COMMITTED_NOTHING) return -1.0;
    return q.CommittedRayT();
}

// Przesunięcie początku promienia od powierzchni: siatka w BVH (teren - rzadsza siatka CPU, bez teselacji) nie leży
// dokładnie tam, gdzie piksel G-Buffera - bez odsunięcia promień trafiałby we własną powierzchnię (plamy cienia).
float rayBias(float viewDepth) { return 0.02 + viewDepth * 0.003; }

// Liczby losowe z pcgHash (shared/math/noise.slang): to samo ziarno = ta sama liczba; różne piksele i klatki - różne
// kierunki promieni.
float random01(inout uint seed)
{
    seed = pcgHash(seed);
    return float(seed) / 4294967296.0;
}

// --- Cieniowanie trafionej powierzchni (oświetlenie RT i odbicia RT) ---

// Kolor terenu w trafionym punkcie: te same warstwy i maski co na ekranie (terrain.slang, fragmentMain) - skała zostaje
// skałą, a plaża plażą. Maski leżą na całym terenie (UV z położenia w układzie terenu), warstwy mają UV siatki.
float3 terrainAlbedoAt(MaterialData m, HitVertex h, float lod)
{
    const float2 maskUv = h.position.xz / max(m.layerWorldSize, 0.0001);
    float3 color = textures[NonUniformResourceIndex(layerBaseTextureSet(m, 0u))].SampleLevel(globalSampler, h.uv, lod).rgb;
    const uint layers = min(terrainLayerCount(m), 12u);
    for (uint i = 1u; i < layers; ++i)
    {
        const float mask = saturate(
            textures[NonUniformResourceIndex(layerMaskTextureSet(m, i))].SampleLevel(globalSampler, maskUv, 0.0).r);
        if (mask > 0.001)
        {
            const float3 layer =
                textures[NonUniformResourceIndex(layerBaseTextureSet(m, i))].SampleLevel(globalSampler, h.uv, lod).rgb;
            color = lerp(color, layer, mask);
        }
    }
    return color;
}

// Kolor trafionej powierzchni: kolor materiału x kolor wierzchołków x tekstura z rozmytego poziomu mip lod (średni
// kolor okolicy - promień i tak uśrednia wiele pikseli); teren - mieszanka jego warstw.
float3 hitAlbedoOf(RtInstance inst, HitVertex h, float lod)
{
    hitMaterialIndex = inst.materialIndex;
    const MaterialData m = material();
    if ((inst.flags & kFlagTerrain) != 0u && terrainLayerCount(m) > 0u) return terrainAlbedoAt(m, h, lod);
    const float3 texColor =
        textures[NonUniformResourceIndex(m.baseColorTextureSet)].SampleLevel(globalSampler, materialUvAt(h.uv), lod).rgb;
    return m.baseColorFactor.rgb * h.color * texColor;
}

// Normalna trafionego punktu w układzie obiektu. Teren z mapy wysokości: ta sama funkcja co na ekranie - normalne
// rzadszej siatki z BVH gubiłyby załamania zboczy. Wołać po hitAlbedoOf (ustawia rekord materiału).
float3 hitNormalOf(RtInstance inst, HitVertex h)
{
    if ((inst.flags & kFlagTerrain) != 0u && terrainHeightmapEnabled())
    {
        const MaterialData m = material();
        return terrainNormalAt(textures[NonUniformResourceIndex(m.terrainHeightmapTextureSet)], globalSampler, h.position.xz,
                               m.layerWorldSize, m.terrainScaleY);
    }
    return h.normal;
}

// Jasność koloru (luminancja) - waga światła przy losowaniu.
float luminanceOf(float3 c)
{
    return dot(c, float3(0.2126, 0.7152, 0.0722));
}

// Światła lokalne, które trzeba sprawdzić w trafionym punkcie: lista klastra, gdy punkt leży w kadrze (te same listy co
// deferred - kilka świateł zamiast wszystkich), poza kadrem albo przy pełnej liście klastra - wszystkie światła lokalne.
struct HitLights
{
    uint count;
    uint clusterBase;   // początek listy klastra w lightClusters
    bool useCluster;
};
// Wybór listy dla punktu: klaster w kadrze, w pozostałych przypadkach wszystkie światła lokalne.
HitLights hitLightsAt(float3 hitPos)
{
    HitLights lights;
    lights.count = lightCount - directionalLightCount;
    lights.clusterBase = 0u;
    lights.useCluster = false;
    if (lightClustersEnabled != 0u && insideClusterGrid(hitPos))
    {
        const LightRange range = lightsInCluster(clusterIndexAt(hitPos));
        const uint local = range.total - range.directional;
        if (local < kClusterMaxLights)   // pełna lista mogła zostać ucięta
        {
            lights.count = local;
            lights.clusterBase = range.clusterBase;
            lights.useCluster = true;
        }
    }
    return lights;
}

// Numer w sceneLights k-tego światła listy (if, nie ?: - odczyt bufora tylko gdy trzeba).
uint hitLightIndex(HitLights lights, uint k)
{
    if (lights.useCluster) return lightClusters[lights.clusterBase + 1u + k];
    return directionalLightCount + k;
}

// Czy światło w kierunku L, odległe o dist, widzi punkt. Promień cienia kończy się przed lampą (jak cienie RT: klosz
// nie zasłania własnego światła).
float localLightVisible(float3 hitPos, float3 hitN, float t, float3 L, float dist)
{
    return traceVisibility(hitPos + hitN * rayBias(t), L, max(dist - kPointShadowNear, 0.0), 0.0);
}

// Światło lokalne (punktowe, reflektor), które pada na trafiony punkt i odbija się od niego w stronę piksela.
// Świateł może być ponad sto, a promień cienia na każde byłby za drogi - losujemy JEDNO, z prawdopodobieństwem
// proporcjonalnym do jego wkładu bez cienia (ważone losowanie "rezerwuarem" w jednym przejściu listy), i tylko
// do niego puszczamy promień cienia. Wynik dzielimy przez prawdopodobieństwo wyboru, więc średnia z wielu klatek
// (mainTemporal) to suma wszystkich świateł. Zwraca natężenie razy cos kąta padania (bez koloru powierzchni).
float3 localLightAt(float3 hitPos, float3 hitN, float t, inout uint seed)
{
    const HitLights lights = hitLightsAt(hitPos);
    float weightSum = 0.0;
    float chosenWeight = 0.0;
    float3 chosenLight = float3(0.0, 0.0, 0.0);
    float3 chosenL = float3(0.0, 1.0, 0.0);
    float chosenDist = 0.0;
    for (uint k = 0u; k < lights.count; ++k)
    {
        const uint lightIndex = hitLightIndex(lights, k);
        float3 L;
        float3 radiance;
        uint valid;
        unpackDirectLight(lightIndex, hitPos, L, radiance, valid);
        const float3 contribution = radiance * saturate(dot(hitN, L));
        const float w = luminanceOf(contribution);
        if (valid == 0u || w <= 0.0) continue;
        weightSum += w;
        if (random01(seed) * weightSum <= w)   // to światło zastępuje dotychczasowy wybór z szansą w / suma
        {
            chosenWeight = w;
            chosenLight = contribution;
            chosenL = L;
            chosenDist = length(sceneLights[lightIndex].position.xyz - hitPos);
        }
    }
    if (chosenWeight <= 0.0) return float3(0.0, 0.0, 0.0);
    return chosenLight * (localLightVisible(hitPos, hitN, t, chosenL, chosenDist) * weightSum / chosenWeight);
}

// Suma wszystkich świateł lokalnych w trafionym punkcie, bez losowania - dla przebiegu, którego nikt nie uśrednia
// w czasie (odbicia w wodzie): jedno losowane światło dawałoby tam ziarno. Promienie cienia dostaje najwyżej
// kMaxShadowRays świateł, które naprawdę coś dają; dalsze świecą bez cienia.
float3 allLocalLightsAt(float3 hitPos, float3 hitN, float t)
{
    static const uint kMaxShadowRays = 8u;
    const HitLights lights = hitLightsAt(hitPos);
    float3 sum = float3(0.0, 0.0, 0.0);
    uint rays = 0u;
    for (uint k = 0u; k < lights.count; ++k)
    {
        const uint lightIndex = hitLightIndex(lights, k);
        float3 L;
        float3 radiance;
        uint valid;
        unpackDirectLight(lightIndex, hitPos, L, radiance, valid);
        float3 contribution = radiance * saturate(dot(hitN, L));
        if (valid == 0u || luminanceOf(contribution) <= 0.001) continue;
        if (rays < kMaxShadowRays)
        {
            ++rays;
            contribution *= localLightVisible(hitPos, hitN, t, L, length(sceneLights[lightIndex].position.xyz - hitPos));
        }
        sum += contribution;
    }
    return sum;
}
