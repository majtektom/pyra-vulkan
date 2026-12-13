// =====================================================================================
// Wspólne dane wszystkich shaderów (set 0): bufor jednolity klatki, tablica tekstur bindless i jej sampler.
//
// JEDNO miejsce deklaracji - każdy shader importuje ten moduł (import shared.globals;) zamiast kopiować cbuffer. Nowe pole UBO:
// dopisać na końcu tutaj ORAZ w struct GlobalUBO w engine/render/renderer_impl.h (ta sama kolejność).
// Pola skalarne (float, uint) układają się w HLSL i C++ tak samo; float4/float4x4 wyrównane do 16 bajtów.
// =====================================================================================

import shared.light_types;

[[vk::binding(0, 0)]] cbuffer GlobalUniformBufferObject
{
    column_major float4x4 view;          // świat -> kamera
    column_major float4x4 proj;          // kamera -> ekran (rzutowanie)
    column_major float4x4 invViewProj;   // ekran -> świat (odtwarzanie pozycji z głębokości)
    float4 camRight;                     // wektory kamery w przestrzeni świata (cząsteczki, sprite'y zwrócone do kamery)
    float4 camUp;
    float4 cameraPos;
    float4 ambientColor;
    float ambientStrength;
    uint lightingEnabled;
    uint lightCount;                     // wszystkie światła w sceneLights (kierunkowe na początku tablicy)
    uint shadowsEnabled;
    float4 ambientGroundColor;           // otoczenie od ziemi (ambient hemisferyczny); ambientColor = od nieba
    float4 directionalShadowSplits;      // granice kaskad cieni słońca
    uint directionalShadowCascadeCount;
    uint shadowFilterQuality;            // 0 = 1 próbka, 1 = 4 (namiot 3x3), 2 = 9 blisko / 4 dalej
    uint rtReflectionTextureIndex;       // odbicia RT w bindless (połowa rozdzielczości jak oświetlenie RT, rt/rt_reflect.slang)
    float shadowPadding;
    float4 fogColor;                     // mgła odległości
    float fogStart;
    float fogEnd;
    float fogDensity;
    uint fogEnabled;
    float windTime;                      // wiatr (roślinność)
    float windStrength;
    float fowOriginX;                    // mgła wojny (shared/fog_of_war.slang)
    float fowOriginZ;
    float fowSize;
    float fowExplored;
    uint fowEnabled;
    uint fowTextureIndex;                // tekstura widoczności bieżącej klatki w tablicy bindless
    uint aoEnabled;                      // GTAO (ao/gtao.slang): 1 - włączone (podgląd AO: debugView)
    uint aoTextureIndex;                 // wynik GTAO bieżącej klatki w tablicy bindless (połowa rozdzielczości)
    float aoTexelX;                      // 1 / szerokość i 1 / wysokość obrazu AO
    float aoTexelY;
    uint sceneColorTextureIndex;         // kopia koloru sceny sprzed przezroczystych (szkło, woda) w bindless
    float screenTexelX;                  // 1 / szerokość i 1 / wysokość obrazu sceny
    float screenTexelY;
    float timeSeconds;                   // sekundy od startu renderera (przesuwanie UV materiałów)
    uint iblEnabled;                     // 1 - odbicia z mapy otoczenia environmentMap (renderer_ibl.cpp), 0 - przybliżenie
    float iblMaxLod;                     // ostatni poziom mip mapy otoczenia (= chropowatość 1)
    float iblIntensity;                  // mnożnik jasności odbić otoczenia
    uint ambientShIndex;                 // 9 współczynników SH nieba w bindless (renderer_ibl.cpp); 0xFFFFFFFF - otoczenie
                                         // hemisferyczne z ambientColor/ambientGroundColor
    uint directionalLightCount;          // ile pierwszych świateł sceneLights to światła kierunkowe (słońce, księżyc)
    uint lightClustersEnabled;           // 1 - światła lokalne z list klastrów (shared/light_clusters.slang), 0 - wszystkie
    float clusterNear;                   // głębokość widoku początku pierwszego plasterka klastrów
    float clusterLogScale;               // liczba plasterków / ln(daleko / blisko) - plasterek = ln(d / near) * skala
    uint lightClusterDebug;              // 1 - mapa cieplna liczby świateł w klastrze (ENGINE_LIGHT_CLUSTERS_DEBUG)
    float clusterFar;                    // daleka płaszczyzna kamery - ostatni plasterek klastrów sięga aż do niej
    uint debugView;                      // podgląd zamiast obrazu (RenderDebugView w renderer.h, shared/debug_view.slang)
    uint rtFlags;                        // śledzenie promieni: bit 0 - oświetlenie RT, bit 1 - cienie RT, bit 2 - odbicia RT, bit 3 - miękkie cienie RT (shared/rt_lighting.slang)
    uint rtShadowTextureIndex;           // maska cieni RT w bindless (rt/rt_shadows.slang)
    uint rtLightingTextureIndex;         // światło otoczenia RT w bindless (połowa rozdzielczości, rt/rt_gi.slang)
    float rtLightingTexelX;              // 1 / szerokość i 1 / wysokość obrazu oświetlenia RT (i odbić RT - ten sam rozmiar)
    float rtLightingTexelY;
    uint rtShadowWindowTextureIndex;     // miękkie cienie RT: półcień świateł piksela (mainShadowWindow w rt/rt_shadows.slang)
};

// Numery podglądów danych (debugView w UBO) = RenderDebugView w engine/render/renderer.h. 1..kDebugLastSurfaceView
// zastępują kolor powierzchni (shadeSurface w surface_lighting.slang, overdraw - deferred.slang), dalsze - przebieg
// końcowy (post/tonemap.slang).
static const uint kDebugAlbedo = 1u;
static const uint kDebugNormals = 2u;
static const uint kDebugDepth = 3u;
static const uint kDebugRoughness = 4u;
static const uint kDebugMetallic = 5u;
static const uint kDebugOcclusion = 6u;
static const uint kDebugEmission = 7u;
static const uint kDebugClearcoat = 8u;
static const uint kDebugLightingOnly = 9u;
static const uint kDebugSunShadow = 10u;
static const uint kDebugCascades = 11u;
static const uint kDebugReflections = 12u;
static const uint kDebugOverdraw = 13u;          // ile razy shader G-Buffera policzył piksel (packGBuffer + mieszanie)
static const uint kDebugLastSurfaceView = 13u;

// Tablica wszystkich tekstur (bindless) - indeksy przychodzą w push constants / UBO.
[[vk::binding(1, 0)]] SamplerState globalSampler;
[[vk::binding(1, 0)]] Texture2D textures[];

// Tablica map cieni (kaskady słońca + atlas świateł lokalnych) - dla shaderów forward (przezroczyste, woda).
// Przebieg deferred ma tę samą mapę we własnym zestawie (set 1) i przekazuje ją do shadeSurface().
[[vk::binding(2, 0)]] Texture2DArray<float> globalShadowMap;
[[vk::binding(2, 0)]] SamplerComparisonState globalShadowSampler;

// Mapa otoczenia do odbić (IBL): niebo przechwycone co kilka klatek do sześcianu i rozmyte - poziom mip = chropowatość
// (renderer_ibl.cpp, ibl/ibl_prefilter.slang). Czyta ją environmentSpecular w surface_lighting.slang, gdy iblEnabled.
[[vk::binding(4, 0)]] TextureCube<float4> environmentMap;
[[vk::binding(4, 0)]] SamplerState environmentSampler;

// Dane obiektów rysowanych instancjami (jedno polecenie rysowania na wiele kopii tej samej siatki - las, trawa).
// Wypełnia renderer co klatkę (osobny bufor na każdą klatkę w locie); czyta shared/instancing.slang i lod_fade.slang.
// Układ = GpuInstanceData w render/push_constants.h (80 B).
struct InstanceData
{
    column_major float4x4 model;
    float4 extra;               // x - lodFade obiektu (przejście poziomów szczegółów), yzw - wolne
};
[[vk::binding(3, 0)]] StructuredBuffer<InstanceData> instanceData;

// Wszystkie światła sceny (do kRendererMaxLights), najpierw kierunkowe (directionalLightCount), potem lokalne.
// Osobny bufor na klatkę - zapisuje go CPU w updateUniformBuffer (renderer_core.cpp).
[[vk::binding(6, 0)]] StructuredBuffer<LightData> sceneLights;
// Listy świateł lokalnych na klaster widoku (shared/light_clusters.slang) - liczy je compute lighting/light_clusters.slang
// na początku klatki.
[[vk::binding(7, 0)]] StructuredBuffer<uint> lightClusters;
