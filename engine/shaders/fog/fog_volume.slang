import shared.frame.globals;   // set 0: UBO klatki (światła, kaskady cieni) i mapa cieni - promienie słońca
import shared.lighting.light_eval;       // unpackDirectLight - jasność światła lokalnego w punkcie (jak na powierzchni)
import shared.lighting.light_clusters;   // lightsAt - tylko światła lokalne sięgające tego miejsca
import shared.lighting.light_types;
import shared.frame.shadow_map;
import shared.frame.scene_lights;
import shared.frame.bindless;

// Nazwy z przedrostkiem fog: globals.slang ma już pola invViewProj, cameraPos, fogColor, fogDensity (mgła odległości).
struct FogPushConstants
{
    float4x4 fogInvViewProj;
    float4 fogCameraPos;    // w = 1 - promienie słońca (cień w mgle), 0 - wyłączone (ENGINE_FOG_SHADOWS=0)
    float4 fogTint;
    float4 lightDir;
    float fogBaseDensity;
    float fogHeightFalloff;
    float seaLevel;
    float fogRadius;
    float4 fogLocalLights;  // x - siła poświaty świateł lokalnych w mgle (0 - wyłączona), y - tekstura głębokości z G-Buffera (< 0 - brak)
};
[[vk::push_constant]] ConstantBuffer<FogPushConstants> push;

// Format jak obraz w C++ (R16G16B16A16_SFLOAT): połowa danych RGBA32F, a mgła jest gładka - precyzji wystarcza.
[[vk::binding(0, 1)]] [[vk::image_format("rgba16f")]] RWTexture3D<float4> fogVolume;

// Plastry w głąb = VolumetricFogRenderer::kFroxelZ. Stała, nie fogVolume.GetDimensions: na Intel UHD (Mesa) ten shader dostawał
// z niego ponad 2048 plastrów zamiast 64 i pętla zawieszała kartę. Szerokość i wysokość siatki - z obrazu 2D (gridSize).
static const uint kFroxelSlices = 64u;

struct LocalFogVolume
{
    float4 centerDensity;
    float4 halfExtentsEdgeFade;
};

[[vk::binding(1, 1)]] StructuredBuffer<LocalFogVolume> localFogVolumes;

// Jak daleko sięga scena w kolumnach siatki: lewa połowa - najdalszy piksel samej kolumny (mainColumnDepth), prawa -
// najdalszy z niej i ośmiu sąsiednich (mainColumnSpread). Głębokość w układzie kamery, kFogNoSurface - widać niebo.
[[vk::binding(2, 1)]] [[vk::image_format("r32f")]] RWTexture2D<float> columnDepth;
static const float kFogNoSurface = 1e9;

// Liczba kolumn i wierszy siatki froxeli (columnDepth jest dwa razy szerszy).
uint2 gridSize()
{
    uint w, h;
    columnDepth.GetDimensions(w, h);
    return uint2(w / 2u, h);
}

/**
 * @brief Krok 1: najdalszy piksel sceny w każdej kolumnie froxeli (jeden wątek = jedna kolumna).
 *
 * Mgły za najdalszym widocznym punktem nikt nie zobaczy, więc nie trzeba jej liczyć. Gdy kamera patrzy na pobliskie zbocze,
 * odpada większość plastrów. Bez głębokości G-Buffera renderer pomija kroki 1 i 2 (push.fogLocalLights.y < 0).
 */
[numthreads(8, 8, 1)]
void mainColumnDepth(uint3 id : SV_DispatchThreadID)
{
    const uint2 grid = gridSize();
    if (any(id.xy >= grid)) return;
    float farthest = 0.0;
    Texture2D sceneDepth = textures[(uint)push.fogLocalLights.y];
    uint w, h;
    sceneDepth.GetDimensions(w, h);
    // Piksele kolumny (granice zaokrąglone na zewnątrz), po 2 x 2 na jeden Gather.
    const uint2 lo = id.xy * uint2(w, h) / grid;
    const uint2 hi = ((id.xy + 1u) * uint2(w, h) + grid - 1u) / grid;
    [loop] for (uint y = lo.y; y < hi.y; y += 2u)
    {
        [loop] for (uint x = lo.x; x < hi.x; x += 2u)
        {
            const float2 corner = min(float2(x, y) + 1.0, float2(w, h) - 1.0);   // styk czterech pikseli
            float4 d = sceneDepth.GatherRed(globalSampler, corner / float2(w, h));
            d = select(d <= 0.0, float4(kFogNoSurface), d);   // 0 - tło
            farthest = max(farthest, max(max(d.x, d.y), max(d.z, d.w)));
        }
    }
    columnDepth[id.xy] = farthest;
}

/**
 * @brief Krok 2: maksimum z kolumny i sąsiednich. Nakładanie mgły interpoluje między kolumnami, więc piksel przy brzegu
 * kolumny czyta też plastry obok - muszą być policzone tak samo daleko.
 */
[numthreads(8, 8, 1)]
void mainColumnSpread(uint3 id : SV_DispatchThreadID)
{
    const uint2 grid = gridSize();
    if (any(id.xy >= grid)) return;
    float farthest = 0.0;
    [loop] for (int y = -1; y <= 1; ++y)
    {
        [loop] for (int x = -1; x <= 1; ++x)
        {
            const int2 at = clamp(int2(id.xy) + int2(x, y), int2(0, 0), int2(grid) - 1);
            farthest = max(farthest, columnDepth[at]);
        }
    }
    columnDepth[id.xy + uint2(grid.x, 0u)] = farthest;
}

// Gęstość lokalnych obłoków mgły w punkcie: każdy obłok to elipsoida w pudle (odległość znormalizowana półwymiarami),
// z miękkim brzegiem (smoothstep w ostatnim ułamku fadeWidth).
float localFogDensity(float3 worldPos, uint volumeCount)
{
    float density = 0.0;
    [loop] for (uint i = 0; i < volumeCount; ++i)
    {
        LocalFogVolume volume = localFogVolumes[i];
        float3 normalizedOffset = abs(worldPos - volume.centerDensity.xyz)
            / max(volume.halfExtentsEdgeFade.xyz, 0.001);
        float boundaryDistance = length(normalizedOffset);
        float fadeWidth = max(volume.halfExtentsEdgeFade.w, 0.01);
        float weight = 1.0 - smoothstep(1.0 - fadeWidth, 1.0, boundaryDistance);
        density += volume.centerDensity.w * weight;
    }
    return density;
}

// Cień słońca w punkcie mgły (1 = oświetlony, 0 = w cieniu): kaskada wg odległości wzdłuż osi widoku jak w
// shadow_pcf.slang, jedna próbka porównująca (sprzęt i tak miesza 2x2 teksele; mgła jest potem rozmyta przez
// filtrowanie wolumenu). Za ostatnią kaskadą albo bez słońca z cieniem - 1.
float sunShadowInFog(float3 worldPos)
{
    [loop] for (uint i = 0u; i < directionalLightCount; ++i)   // kierunkowe są na początku sceneLights
    {
        // Same potrzebne pola - cały LightData to ponad 300 bajtów (cztery macierze), a ten odczyt powtarza się co plaster.
        const float4 direction = sceneLights[i].direction;
        if (direction.w != 1.0) continue;
        const float shadowLayer = sceneLights[i].position.w;
        if (shadowsEnabled == 0u || shadowLayer < 0.0) return 1.0;

        const float4 params = sceneLights[i].params;
        uint cascadeCount = min(max(1u, (uint)round(params.w)), max(directionalShadowCascadeCount, 1u));
        float viewDepth = abs(mul(view, float4(worldPos, 1.0)).z);
        float shadowEnd = directionalShadowSplits[cascadeCount - 1u];
        if (viewDepth > shadowEnd) return 1.0;
        uint cascade = 0u;
        [unroll] for (uint c = 0u; c < 3u; ++c)
            cascade += (c + 1u < cascadeCount && viewDepth > directionalShadowSplits[c]) ? 1u : 0u;

        float4 clip = mul(sceneLights[i].lightViewProj[cascade], float4(worldPos, 1.0));
        float3 p = clip.xyz / clip.w;
        float2 uv = p.xy * 0.5 + 0.5;
        if (any(uv < 0.0) || any(uv > 1.0) || p.z > 1.0) return 1.0;
        float shadow = globalShadowMap.SampleCmpLevelZero(globalShadowSampler, float3(uv, shadowLayer + cascade),
                                                          p.z - 0.002);
        // Jak na powierzchniach: koniec zasięgu cieni łagodnie, przy horyzoncie cienie gasną.
        float horizon = params.z > 0.5 ? saturate(direction.y * 12.0) : 1.0;
        float fade = saturate((viewDepth - shadowEnd * 0.85) / max(shadowEnd * 0.15, 0.001));
        return lerp(1.0, shadow, horizon * (1.0 - fade));
    }
    return 1.0;
}

// Światło lokalnych lamp rozproszone w punkcie mgły: suma świateł z klastra punktu (te same listy co dla
// powierzchni), tłumienie i stożek reflektora z unpackDirectLight, rozpraszanie równomierne we wszystkie strony
// (1 / 4pi). Bez cieni - mgła wokół lampy świeci kulą także za ścianą (drobny błąd, za to tanio).
float3 localLightsInFog(float3 worldPos)
{
    float3 light = 0.0;
    const LightRange range = lightsAt(worldPos);
    [loop] for (uint k = range.directional; k < range.total; ++k)
    {
        float3 L, radiance;
        uint valid;
        unpackDirectLight(lightIndexIn(range, k), worldPos, L, radiance, valid);
        light += radiance;
    }
    return light * (1.0 / (4.0 * 3.14159265));
}

// Szum przeplatanego gradientu (Jimenez) - przesunięcie próbki cienia wewnątrz plasterka, żeby promienie nie
// układały się w schodki co plasterek (rozmycie wolumenu przy nakładaniu uśrednia szum).
float interleavedGradient(float2 p)
{
    return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
}

/**
 * @brief Krok 3: froxele. Jeden wątek = jedna kolumna (piksel siatki): idzie plastrami od kamery w głąb i od razu sumuje.
 *
 * W plastrze: gęstość i światło (słońce z mapą cieni, światła lokalne), a potem całkowanie front-to-back - przepuszczalność
 * mnoży się przez exp(-gęstość * grubość). Wynik w plastrze s: (światło rozproszone od kamery do plastra, transmitancja).
 * Dawniej plastry kolumny liczyło 64 wątków grupy z barierą przed sumowaniem, więc promień kolumny powstawał 64 razy.
 */
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const uint2 grid = gridSize();
    if (any(id.xy >= grid)) return;

    // Macierz projekcji odwraca już Y pod Vulkana, więc NDC = uv * 2 - 1 bez dodatkowego odbicia
    // (ta sama konwencja co w ocean.slang i fog_composite.slang).
    const float2 ndc = (float2(id.xy) + 0.5) / float2(grid) * 2.0 - 1.0;

    // Punkt na dalekiej płaszczyźnie (clip-space depth = 1.0) wyznacza kierunek promienia.
    const float4 farWorld = mul(push.fogInvViewProj, float4(ndc, 1.0, 1.0));
    const float3 farOffset = farWorld.xyz / farWorld.w - push.fogCameraPos.xyz;
    const float3 viewDir = normalize(farOffset);
    const float maxDist = min(length(farOffset), push.fogRadius);

    // Plastry za najdalszym widocznym punktem kolumny (i sąsiednich) pomijamy - nikt ich nie przeczyta. Zapas: 5% na różnicę
    // kątów w obrębie kolumny i dwa plastry na interpolację wzdłuż promienia. W pominiętych plastrach zostają stare dane:
    // nakładanie (fog_composite.slang) czyta najdalej plaster powierzchni, a to, co rysuje się później (woda, przezroczyste,
    // obiekty forward), może być tylko bliżej - albo na tle nieba, gdzie kolumna liczy się cała.
    float surfaceDepth = kFogNoSurface;
    if (push.fogLocalLights.y >= 0.0)
        surfaceDepth = columnDepth[uint2(id.x + grid.x, id.y)];
    const float surfaceDist = surfaceDepth / max(-mul((float3x3)view, viewDir).z, 0.05) * 1.05;
    const uint sliceCount = min(uint(ceil(sqrt(saturate(surfaceDist / max(maxDist, 1e-3))) * kFroxelSlices)) + 2u, kFroxelSlices);

    // lightDir = kierunek promieni słońca; patrząc pod słońce (viewDir ≈ -lightDir) rozpraszanie rośnie.
    // Część od nieba (0,15) świeci wszędzie, część od słońca tylko tam, gdzie słońce dociera - mgła w cieniu
    // drzew i gór jest ciemniejsza, a między nimi widać jasne smugi (promienie słońca, "god rays").
    const float sunPhase = 0.85 * max(0.0, dot(viewDir, -push.lightDir.xyz));
    const bool sunRays = push.fogCameraPos.w > 0.5 && sunPhase > 0.0;
    const uint localVolumeCount = min((uint)round(push.lightDir.w), 32u);

    float transmittance = 1.0;
    float3 accumulatedLight = 0.0;
    float prevDist = 0.0;
    [loop] for (uint s = 0u; s < sliceCount; ++s)
    {
        // Plasterki gęściej przy kamerze: odległość = t^2 * zasięg (fog_composite.slang liczy odwrotnie t = sqrt).
        // Przy zasięgu 1500 pierwszy plaster ma 0,4 m, na 20 m plaster ma ok. 5 m, a na 1000 m - ok. 38 m: poświata
        // lampy (kilkanaście metrów) mieści się w kilku plastrach, a daleka mgła i tak jest gładka.
        const float t = (float(s) + 0.5) / kFroxelSlices;
        const float dist = t * t * maxDist;
        const float3 worldPos = push.fogCameraPos.xyz + viewDir * dist;

        // Gęstość: globalna mgła wysokościowa + lokalne wolumeny (sumowane, nie zamiast).
        float density = push.fogBaseDensity * exp(-push.fogHeightFalloff * max(0.0, worldPos.y - push.seaLevel));
        if (localVolumeCount > 0u)
            density += localFogDensity(worldPos, localVolumeCount);
        density *= 0.8 + 0.2 * sin(worldPos.x * 0.015 + worldPos.y * 0.025 + worldPos.z * 0.015);

        // Próbka cienia i lamp przesunięta losowo wewnątrz plastra (grubość plastra = pochodna t^2 * zasięg).
        const float jitter = interleavedGradient(float2(id.xy) + float(s) * 5.588238) - 0.5;
        const float3 samplePos = worldPos + viewDir * jitter * (2.0 * t * maxDist / kFroxelSlices);
        float sunLit = 1.0;
        if (sunRays)
            sunLit = sunShadowInFog(samplePos);
        float3 inscatter = push.fogTint.rgb * (0.15 + sunPhase * sunLit);   // radiancja rozpraszana przez ośrodek (bez gęstości)
        if (push.fogLocalLights.x > 0.0)
            inscatter += localLightsInFog(samplePos) * push.fogLocalLights.x;

        // Światło z odcinka tłumi transmitancja WSZYSTKIEGO, co leży bliżej kamery. Odcinek dodaje
        // inscatter * (1 - exp(-gęstość * długość)) - tyle światła, ile ośrodek pochłania, tyle rozprasza.
        const float stepT = exp(-density * (dist - prevDist));
        prevDist = dist;
        accumulatedLight += transmittance * inscatter * (1.0 - stepT);
        transmittance *= stepT;
        fogVolume[uint3(id.xy, s)] = float4(accumulatedLight, transmittance);
    }
}
