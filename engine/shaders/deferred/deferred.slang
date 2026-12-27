import shared.lighting.surface_lighting;   // oświetlenie i atmosfera - wspólne z shaderami forward
import shared.material.gbuffer_output;     // decodeClearcoat, gbufferWorldPosition - odczyt celu 3 G-Buffera
import shared.frame.globals;   // UBO klatki, tablica tekstur bindless i jej sampler (wspólne dla wszystkich shaderów)
import shared.raytracing.rt_lighting;
import shared.shadows.sun_shadow;
import shared.material.surface;
import shared.frame.bindless;
import shared.frame.debug_views;
import shared.frame.shader_variant;


// Powiązanie tekstur G-Buffera (Set 1 / space1)
[[vk::binding(0, 1)]] Texture2D<float4> gbufferAlbedo;             // Albedo + metalness
[[vk::binding(0, 1)]] SamplerState gbufferSampler;
[[vk::binding(1, 1)]] Texture2D<float4> gbufferNormal;             // Normal + roughness
[[vk::binding(2, 1)]] Texture2D<float4> gbufferOcclusion;          // AO + emissive strength
[[vk::binding(3, 1)]] Texture2D<float2> gbufferDepthClearcoat;     // głębokość w układzie kamery (0 - tło) + lakier
[[vk::binding(4, 1)]] Texture2DArray<float> shadowMapArray;        // Tablica map cieni słońca
[[vk::binding(4, 1)]] SamplerComparisonState shadowSampler;

// Barwa liczby fragmentów: 1 - granat, 2 - błękit, 3 - zieleń, 4 - żółć, 6 - pomarańcz, 8 - czerwień, 12+ - biel.
float3 overdrawHeat(float count)
{
    const float3 stops[7] = {float3(0.02, 0.02, 0.25), float3(0.0, 0.35, 1.0), float3(0.0, 0.8, 0.2), float3(1.0, 0.9, 0.0),
                             float3(1.0, 0.45, 0.0), float3(0.9, 0.0, 0.0), float3(1.0, 1.0, 1.0)};
    const float counts[7] = {1.0, 2.0, 3.0, 4.0, 6.0, 8.0, 12.0};
    float3 color = stops[0];
    [unroll]
    for (int i = 1; i < 7; ++i)
        color = lerp(color, stops[i], saturate((count - counts[i - 1]) / (counts[i] - counts[i - 1])));
    return pow(color, 2.2);   // ekran sRGB rozjaśnia wartości liniowe - barwy jak na legendzie
}

struct VertexOutput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

/**
 * @brief Vertex Shader dla drugiego kroku (Lighting Pass) - Fullscreen Triangle.
 * 
 * Zamiast przesyłać bufor wierzchołków dla prostokąta, używamy sztuczki 
 * generowania jednego wielkiego trójkąta zasłaniającego cały ekran 
 * na podstawie indeksu wierzchołka (SV_VertexID):
 * - Wierzchołek 0: UV (0, 0), Pos (-1, -1)
 * - Wierzchołek 1: UV (2, 0), Pos (3, -1)
 * - Wierzchołek 2: UV (0, 2), Pos (-1, 3)
 * Karta graficzna automatycznie przycina trójkąt do obszaru ekranu.
 * Trójkąt leży na końcu zakresu głębokości, a potok rysuje tylko tam, gdzie jest ona większa niż w buforze (GREATER) -
 * piksele nieba odrzuca sprzęt, bez uruchamiania shadera.
 */
VertexOutput vertexMain(uint vid : SV_VertexID)
{
    VertexOutput o;
    o.uv = float2((vid << 1) & 2, vid & 2);
    o.position = float4(o.uv * float2(2.0, 2.0) + float2(-1.0, -1.0), 1.0, 1.0);
    return o;
}

/**
 * @brief Fragment Shader dla drugiego kroku (Lighting Pass).
 * 
 * Odczytuje parametry fizyczne pikseli z tekstur G-Buffera i wykonuje
 * obliczenia oświetlenia PBR oraz próbkowania cieni.
 */
float4 fragmentMain(VertexOutput input) : SV_Target0
{
    // KROK 1: ODCZYT POWIERZCHNI Z G-BUFFERA (zapisanej przez packGBuffer). Najpierw tylko położenie i normalna - wystarczą do
    // cieni, a materiał nie zajmuje jeszcze rejestrów (shadowsForLighting).
    // Cel 3 czytamy bez filtrowania (Load): średnia głębokości sąsiadów na krawędzi obiektu dałaby punkt w powietrzu.
    const float2 depthClearcoat = gbufferDepthClearcoat.Load(int3(int2(input.position.xy), 0));

    // Głębokość 0: w tym pikselu nie ma geometrii (tło / niebo) - nic do oświetlenia.
    if (depthClearcoat.x <= 0.0) discard;
    float4 normalRoughness = gbufferNormal.SampleLevel(gbufferSampler, input.uv, 0.0);
    // Podgląd overdrawu: cel normalnej trzyma liczbę fragmentów G-Buffera w tym pikselu (gbuffer_output.slang).
    if (kRareLightingModes && debugView == kDebugOverdraw) return float4(overdrawHeat(normalRoughness.r), 1.0);

    SurfaceData s = surfaceDefaults();
    s.normal = normalize(normalRoughness.rgb * 2.0 - 1.0);   // z [0, 1] z powrotem na [-1, 1]
    // Pozycja świata z głębokości i promienia przez środek piksela (ten sam punkt, który zapisał packGBuffer).
    s.worldPos = gbufferWorldPosition((floor(input.position.xy) + 0.5) * float2(screenTexelX, screenTexelY), depthClearcoat.x);
    s.roughness = normalRoughness.a;
    PointShadows shadows = noShadows();
    if (!kRareLightingModes || (rtFlags & kRtShadowsValid) == 0u)
        shadows = shadowsForLighting(shadowMapArray, shadowSampler, s.worldPos, s.normal, false);

    const float4 albedoMetallic = gbufferAlbedo.SampleLevel(gbufferSampler, input.uv, 0.0);
    const float4 occlusionEmissive = gbufferOcclusion.SampleLevel(gbufferSampler, input.uv, 0.0);
    s.albedo = albedoMetallic.rgb;
    s.alpha = 1.0;
    s.metallic = albedoMetallic.a;
    s.ao = occlusionEmissive.r;
    // GTAO (ao/gtao.slang): zasłonięcie światła otoczenia przez sąsiednią geometrię - tylko tu, bo potrzebuje
    // G-Buffera całej sceny (obiekty przezroczyste i woda go nie mają). Obraz AO ma połowę rozdzielczości,
    // UV przycięte do środków skrajnych tekseli (sampler powtarza teksturę). Oświetlenie RT zastępuje GTAO - promienie
    // same widzą, co zasłania niebo (także poza ekranem).
    if (aoEnabled != 0u && (rtFlags & kRtLightingValid) == 0u)
    {
        const float2 half = float2(aoTexelX, aoTexelY) * 0.5;
        const float ao = textures[aoTextureIndex].SampleLevel(globalSampler, clamp(input.uv, half, 1.0 - half), 0).r;
        s.ao *= ao;
    }
    s.emissive = occlusionEmissive.gba;
    decodeClearcoat(depthClearcoat.y, s.clearcoat, s.clearcoatRoughness);
    // Cienie i światło otoczenia ze śledzenia promieni (gdy włączone w panelu F6) - shared/raytracing/rt_lighting.slang.
    readRayTracing(s, uint2(input.position.xy), input.uv);

    // KROK 2: OŚWIETLENIE (wszystkie światła, cienie, otoczenie) I ATMOSFERA (mgła, mgła wojny) - wspólne funkcje.
    float3 color = applyAtmosphere(shadeSurface(s, shadowMapArray, shadowSampler, shadows), s.worldPos);
    return float4(color, 1.0);
}
