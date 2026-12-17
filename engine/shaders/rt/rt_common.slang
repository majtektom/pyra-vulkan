// =====================================================================================
// ŚLEDZENIE PROMIENI (ray query) - wspólne dla przebiegów compute RT: rt_shadows.slang, rt_gi.slang i rt_reflect.slang.
//
// Ray query = zapytanie o promień z dowolnego shadera (tu compute), bez osobnego potoku RT: shader pyta
// strukturę przyspieszającą sceny (TLAS - drzewo BVH, renderer_raytracing.cpp), co leży na drodze promienia.
// Dane klatki (kamera, światła, klastry, materiały) to te same pliki co oświetlenie deferred - ten sam UBO,
// listy świateł klastrów, rekord materiału - więc RT widzi dokładnie te same światła i barwy co rasteryzacja.
// =====================================================================================

import shared.frame.globals;          // UBO klatki, tekstury bindless, sceneLights
import shared.lighting.light_clusters;   // lightsInCluster / clusterIndexAt - te same listy świateł co deferred
import shared.material.gbuffer_output;   // gbufferWorldPosition
import shared.object.terrain_height;    // terrainHeightAt - prawdziwa powierzchnia terenu teselowanego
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

// --- set 1: zasoby przebiegu RT (push descriptors, renderer_rt_passes.cpp) ---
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
[[vk::binding(2, 1)]] Texture2D<float4> gbufferNormalIn;   // normalna (rgb, 0..1) + chropowatość
[[vk::binding(3, 1)]] Texture2D<float2> gbufferDepthIn;    // x - głębokość w układzie kamery (0 - tło)

import rt.rt_push_common;   // parametry przebiegu (rt.*)
import shared.lighting.light_types;
import shared.frame.bindless;
import shared.frame.scene_lights;

static const uint kVertexFloats = 11u;   // sizeof(Vertex) / 4
static const uint kFlagAlphaTest = 1u;
static const uint kFlagTerrain = 2u;     // teren - w TLAS jako "nie pełny" (acceptCandidate)
static const uint kFlagTransparent = 4u; // przezroczysty materiał - zatrzymuje promień z szansą = alfa

// Próg dla przezroczystych obiektów (przezroczystość stochastyczna): trafienie liczy się, gdy alfa > próg. Ustawia go
// przebieg przed śledzeniem: cienie - stały próg piksela, różny w każdym pikselu okna 4 x 4 (uśrednienie półcienia
// daje cień o sile ~alfa), oświetlenie i odbicia - losowy co klatkę (średnia w czasie). 0,5 - jak próg map cieni.
static float rtAlphaThreshold = 0.5;

// Dane punktu na trójkącie: UV, normalna (układ obiektu) i kolor wierzchołków - z wag barycentrycznych.
struct HitVertex
{
    float2 uv;
    float3 normal;
    float3 color;
};
// Odczyt trzech wierzchołków trafionego trójkąta z bufora siatki (adres GPU instancji) i mieszanie ich wagami bary.
HitVertex fetchHit(RtInstance inst, uint primitive, float2 bary)
{
    const float3 w = float3(1.0 - bary.x - bary.y, bary.x, bary.y);
    HitVertex h;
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
// objectPos - punkt kandydata w układzie obiektu (dla terenu: lokalny układ mapy wysokości).
bool acceptCandidate(uint instanceId, uint primitive, float2 bary, float t, float3 objectPos, float terrainSkip)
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
                           q.CandidateObjectRayOrigin() + q.CandidateObjectRayDirection() * t, terrainSkip);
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

// Pozycja świata i normalna piksela G-Buffera (pełna rozdzielczość).
float3 pixelWorldPosition(uint2 p, float depth)
{
    return gbufferWorldPosition((float2(p) + 0.5) / float2(rt.fullWidth, rt.fullHeight), depth);
}

// Liczby losowe z pcgHash (shared/math/noise.slang): to samo ziarno = ta sama liczba; różne piksele i klatki - różne
// kierunki promieni.
float random01(inout uint seed)
{
    seed = pcgHash(seed);
    return float(seed) / 4294967296.0;
}

// --- Cieniowanie trafionej powierzchni (oświetlenie RT i odbicia RT) ---

// Kolor trafionej powierzchni: kolor materiału x kolor wierzchołków x tekstura z rozmytego poziomu mip (średni kolor
// okolicy - promień i tak uśrednia wiele pikseli). Teren - pierwsza warstwa (jego kolor powstaje z mieszania warstw,
// którego tu nie powtarzamy).
float3 hitAlbedoOf(RtInstance inst, HitVertex h)
{
    hitMaterialIndex = inst.materialIndex;
    const MaterialData m = material();
    uint tex = m.baseColorTextureSet;
    if ((inst.flags & kFlagTerrain) != 0u && terrainLayerCount() > 0u)
        tex = layerBaseTextureSet(0u);
    const float3 texColor = textures[NonUniformResourceIndex(tex)].SampleLevel(globalSampler, materialUvAt(h.uv), 4.0).rgb;
    return m.baseColorFactor.rgb * h.color * texColor;
}

// Jasność koloru (luminancja) - waga światła przy losowaniu.
float luminanceOf(float3 c)
{
    return dot(c, float3(0.2126, 0.7152, 0.0722));
}

// Światło lokalne (punktowe, reflektor), które pada na trafiony punkt i odbija się od niego w stronę piksela.
// Świateł może być ponad sto, a promień cienia na każde byłby za drogi - losujemy JEDNO, z prawdopodobieństwem
// proporcjonalnym do jego wkładu bez cienia (ważone losowanie "rezerwuarem" w jednym przejściu listy), i tylko
// do niego puszczamy promień cienia. Wynik dzielimy przez prawdopodobieństwo wyboru, więc średnia z wielu klatek
// (mainTemporal) to suma wszystkich świateł. Zwraca natężenie razy cos kąta padania (bez koloru powierzchni).
// Lista do przejrzenia: światła klastra punktu, gdy leży w kadrze (te same listy co deferred - kilka świateł zamiast
// wszystkich), poza kadrem albo przy pełnej liście klastra - wszystkie światła lokalne.
float3 localLightAt(float3 hitPos, float3 hitN, float t, inout uint seed)
{
    bool useCluster = lightClustersEnabled != 0u && insideClusterGrid(hitPos);
    LightRange range = lightsInCluster(0u);
    if (useCluster)
    {
        range = lightsInCluster(clusterIndexAt(hitPos));
        if (range.total - range.directional >= kClusterMaxLights) useCluster = false;   // lista ucięta - nie pełna
    }
    uint localCount = lightCount - directionalLightCount;
    if (useCluster) localCount = range.total - range.directional;
    float weightSum = 0.0;
    float chosenWeight = 0.0;
    float3 chosenLight = float3(0.0, 0.0, 0.0);
    float3 chosenL = float3(0.0, 1.0, 0.0);
    float chosenDist = 0.0;
    for (uint k = 0u; k < localCount; ++k)
    {
        uint i = directionalLightCount + k;
        if (useCluster) i = lightClusters[range.clusterBase + 1u + k];   // if, nie ?: - odczyt bufora tylko gdy trzeba
        const LightData light = sceneLights[i];
        float3 L;
        float3 radiance;
        uint valid;
        unpackDirectLight(light, hitPos, L, radiance, valid);
        const float3 contribution = radiance * saturate(dot(hitN, L));
        const float w = luminanceOf(contribution);
        if (valid == 0u || w <= 0.0) continue;
        weightSum += w;
        if (random01(seed) * weightSum <= w)   // to światło zastępuje dotychczasowy wybór z szansą w / suma
        {
            chosenWeight = w;
            chosenLight = contribution;
            chosenL = L;
            chosenDist = length(light.position.xyz - hitPos);
        }
    }
    if (chosenWeight <= 0.0) return float3(0.0, 0.0, 0.0);
    // Promień cienia kończy się przed lampą (jak cienie RT: klosz nie zasłania własnego światła).
    const float visible = traceVisibility(hitPos + hitN * rayBias(t), chosenL, max(chosenDist - kPointShadowNear, 0.0), 0.0);
    return chosenLight * (visible * weightSum / chosenWeight);
}
