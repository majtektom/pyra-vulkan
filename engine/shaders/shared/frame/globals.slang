// =====================================================================================
// Bufor jednolity klatki (UBO, set 0 binding 0): kamera, światło otoczenia, mgła, cienie, numery tekstur klatki
// w bindless, przełączniki efektów. Pola czyta się bez prefiksu (cameraPos, fogColor) - to jedyny cbuffer w shaderach.
//
// JEDNO miejsce deklaracji - każdy shader importuje ten moduł (import shared.frame.globals;) zamiast kopiować cbuffer. Nowe pole UBO:
// dopisać na końcu tutaj ORAZ w struct GlobalUBO w engine/render/renderer_impl.h (ta sama kolejność).
// Pola skalarne (float, uint) układają się w Slangu i C++ tak samo; float4/float4x4 wyrównane do 16 bajtów.
//
// Pozostałe zasoby setu 0 - osobne moduły (import tylko tego, czego shader używa):
//   shared/frame/bindless.slang        - textures[] + globalSampler (binding 1),
//   shared/frame/shadow_map.slang      - globalShadowMap + globalShadowSampler (binding 2),
//   shared/frame/instance_data.slang   - instanceData (binding 3),
//   shared/frame/environment_map.slang - environmentMap + environmentSampler (binding 4),
//   shared/frame/scene_lights.slang    - sceneLights, lightClusters (bindingi 6 i 7; bufor materiałów 5 - material_data.slang),
//   shared/frame/debug_views.slang     - numery podglądów kDebug* (wartości debugView).
// =====================================================================================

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
    float shadowMapSize;                 // bok tablicy map cieni w pikselach (kShadowMapSize)
    float4 fogColor;                     // mgła odległości
    float fogStart;
    float fogEnd;
    float fogDensity;
    uint fogEnabled;
    float windTime;                      // wiatr (roślinność)
    float windStrength;
    float fowOriginX;                    // mgła wojny (shared/lighting/fog_of_war.slang)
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
    uint lightClustersEnabled;           // 1 - światła lokalne z list klastrów (shared/lighting/light_clusters.slang), 0 - wszystkie
    float clusterNear;                   // głębokość widoku początku pierwszego plasterka klastrów
    float clusterLogScale;               // liczba plasterków / ln(daleko / blisko) - plasterek = ln(d / near) * skala
    uint lightClusterDebug;              // 1 - mapa cieplna liczby świateł w klastrze (ENGINE_LIGHT_CLUSTERS_DEBUG)
    float clusterFar;                    // daleka płaszczyzna kamery - ostatni plasterek klastrów sięga aż do niej
    uint debugView;                      // podgląd zamiast obrazu (RenderDebugView w renderer.h, shared/debug_view.slang)
    uint rtFlags;                        // śledzenie promieni: bit 0 - oświetlenie RT, bit 1 - cienie RT, bit 2 - odbicia RT, bit 3 - miękkie cienie RT (shared/raytracing/rt_lighting.slang)
    uint rtShadowTextureIndex;           // maska cieni RT w bindless (rt/rt_shadows.slang)
    uint rtLightingTextureIndex;         // światło otoczenia RT w bindless (połowa rozdzielczości, rt/rt_gi.slang)
    float rtLightingTexelX;              // 1 / szerokość i 1 / wysokość obrazu oświetlenia RT (i odbić RT - ten sam rozmiar)
    float rtLightingTexelY;
    uint rtShadowWindowTextureIndex;     // miękkie cienie RT: półcień świateł piksela po rozmyciu (rt/rt_shadow_blur.slang)
    // Pudełko wokół wszystkich nieprzezroczystych obiektów w kadrze [świat], z zapasem; nieznane - ogromne. Promień po
    // obrazie, który z niego wyszedł, w nic już nie trafi. Osobne liczby, nie float3 - tak układa je C++ (GlobalUBO).
    float sceneMinX;
    float sceneMinY;
    float sceneMinZ;
    float sceneMaxX;
    float sceneMaxY;
    float sceneMaxZ;
    // Numery w sceneLights świateł lokalnych, które mają w tej klatce miejsce 0..3 w atlasie cieni (0xFFFFFFFF - miejsce wolne).
    uint shadowedLight0;
    uint shadowedLight1;
    uint shadowedLight2;
    uint shadowedLight3;
    // Te same światła jako kule zasięgu: xyz - środek, w - kwadrat promienia (0 - miejsce wolne). Szybki test, czy w ogóle liczyć cień.
    float4 shadowedLightSpheres[4];
};
