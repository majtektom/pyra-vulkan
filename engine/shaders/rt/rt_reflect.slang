// =====================================================================================
// Odbicia RT, krok 1 z 3: promienie odbicia (krok 2-3 - uśrednianie i rozmycie: rt/rt_reflect_denoise.slang).
//
// Bez RT powierzchnia odbija mapę nieba (IBL, environmentSpecular w surface_lighting.slang) - gładka posadzka w pokoju
// pokazuje wtedy niebo zamiast ścian. Tu z każdego piksela (połowa rozdzielczości) leci promień w kierunku odbicia:
//   * gładka powierzchnia (lustro) - dokładnie odbity kierunek,
//   * chropowata - kierunek rozrzucony wokół odbicia wg rozkładu mikrościanek GGX (ten sam model co odblaski świateł);
//     średnia z kolejnych klatek daje rozmyte odbicie, tym bardziej, im większa chropowatość.
// Promień, który nic nie trafił, widzi niebo (mapa IBL). Trafiona powierzchnia jest cieniowana jak w oświetleniu RT:
// słońce (promień cienia), jedno losowane światło lokalne (promień cienia), niebo i własne świecenie.
// Powierzchnie bardzo chropowate (> kMaxTracedRoughness) zostają przy IBL - ich odbicie to i tak rozmyta plama.
// =====================================================================================

import rt.rt_common;
import rt.rt_pixel_common;
import rt.rt_radiance_common;   // traceRadiance - trafienie i jego światło
import shared.math.noise;
import shared.lighting.environment_lighting;   // ambientLight (niebo w harmonikach) - bez całego shadeSurface
import shared.frame.globals;
import rt.rt_push_common;
import shared.frame.environment_map;

[[vk::binding(4, 1)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> reflectionOut;  // rgb - światło z kierunku odbicia, a - chropowatość (< 0 - bez promienia)
[[vk::binding(5, 1)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> pixelGeometry;  // xyz - normalna piksela, w - głębokość (0 - tło)
// Piksele bez promienia dostają tu od razu puste wyniki kroków 2-3 - gdy żaden piksel nie ma promienia, te kroki nie biegną.
[[vk::binding(6, 1)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> historyOut;     // średnia w czasie (mainReflectTemporal)
[[vk::binding(7, 1)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> resultOut;      // wynik dla deferred (mainReflectFilter)
[[vk::binding(10, 1)]] RWStructuredBuffer<uint> denoiseGroups;   // liczba grup x, y, z kroków 2-3; z = 0 - pominąć je

static const float kMaxTracedRoughness = 0.7;   // = koniec przejścia RT -> IBL w rt_reflect_denoise.slang

// Kierunek odbicia rozrzucony wg rozkładu GGX: losujemy normalną mikrościanki H i odbijamy względem niej kierunek do
// kamery V. H losujemy z rozkładu mikrościanek WIDOCZNYCH z kierunku V (VNDF, Heitz 2018), a nie wszystkich: przy
// patrzeniu pod kątem zwykłe losowanie często daje mikrościanki odwrócone od kamery, a ich odbicie ucieka pod
// powierzchnię - takie promienie trzeba było zastępować lustrem, co rozjaśniało brzegi. Z VNDF zdarza się to rzadko.
// u - dwie liczby 0..1; przy chropowatości 0 zawsze H = N (czyste lustro).
float3 sampleReflection(float3 N, float3 V, float roughness, float2 u)
{
    const float a = max(roughness * roughness, 1e-4);
    // Układ styczny: t, b w płaszczyźnie powierzchni, N - oś z.
    const float3 t = normalize(abs(N.y) < 0.99 ? cross(N, float3(0.0, 1.0, 0.0)) : cross(N, float3(1.0, 0.0, 0.0)));
    const float3 b = cross(N, t);
    const float3 Ve = float3(dot(V, t), dot(V, b), max(dot(V, N), 1e-4));
    // V w przestrzeni "rozciągniętej" (półkula zamiast elipsoidy mikrościanek) i baza wokół niego.
    const float3 Vh = normalize(float3(a * Ve.x, a * Ve.y, Ve.z));
    const float lensq = Vh.x * Vh.x + Vh.y * Vh.y;
    float3 T1 = float3(1.0, 0.0, 0.0);
    if (lensq > 0.0) T1 = float3(-Vh.y, Vh.x, 0.0) / sqrt(lensq);
    const float3 T2 = cross(Vh, T1);
    // Punkt na dysku, ściśnięty do części widocznej z V.
    const float r = sqrt(u.x);
    const float phi = 2.0 * PI_RT * u.y;
    const float t1 = r * cos(phi);
    const float s = 0.5 * (1.0 + Vh.z);
    const float t2 = lerp(sqrt(max(0.0, 1.0 - t1 * t1)), r * sin(phi), s);
    const float3 Nh = t1 * T1 + t2 * T2 + sqrt(max(0.0, 1.0 - t1 * t1 - t2 * t2)) * Vh;
    // Z powrotem do elipsoidy i do świata.
    const float3 He = normalize(float3(a * Nh.x, a * Nh.y, max(0.0, Nh.z)));
    const float3 H = normalize(t * He.x + b * He.y + N * He.z);
    float3 R = reflect(-V, H);
    if (dot(R, N) <= 0.0) R = reflect(-V, N);   // rzadkie przy VNDF - promień pod powierzchnią
    return R;
}

// Niebo w kierunku R (promień nic nie trafił): mapa IBL - lekko rozmyta (poziom mip z połowy chropowatości), bo
// rozrzut promieni sam rozmywa resztę; bez mapy IBL - światło nieba z harmonik.
float3 skyRadiance(float3 R, float roughness)
{
    if (iblEnabled != 0u)
        return environmentMap.SampleLevel(environmentSampler, R, roughness * 0.5 * iblMaxLod).rgb * iblIntensity;
    return ambientLight(R);
}

// Piksel bez promienia (tło albo powierzchnia zbyt chropowata): puste odbicie we wszystkich obrazach, które czyta ktoś dalej.
void writeNoReflection(uint2 q)
{
    reflectionOut[q] = float4(0.0, 0.0, 0.0, -1.0);
    historyOut[q] = float4(0.0, 0.0, 0.0, 0.0);
    resultOut[q] = float4(0.0, 0.0, 0.0, 0.0);
}

// Jeden wątek = jeden piksel obrazu odbić (połowa rozdzielczości).
[numthreads(8, 8, 1)]
void mainReflect(uint3 id : SV_DispatchThreadID)
{
    const uint2 q = id.xy;
    if (q.x >= rt.outWidth || q.y >= rt.outHeight) return;
    // Piksel pełnej rozdzielczości: lewy górny z bloku 2 x 2 (jak w oświetleniu RT).
    const uint2 p = min(q * 2u, uint2(rt.fullWidth, rt.fullHeight) - 1u);
    const float depth = gbufferDepthIn.Load(int3(p, 0)).x;
    if (depth <= 0.0)
    {
        pixelGeometry[q] = float4(0.0, 0.0, 0.0, 0.0);
        writeNoReflection(q);
        return;
    }
    const float4 normalRoughness = gbufferNormalIn.Load(int3(p, 0));
    const float3 N = normalize(normalRoughness.xyz * 2.0 - 1.0);
    const float roughness = normalRoughness.w;
    pixelGeometry[q] = float4(N, depth);
    if (roughness > kMaxTracedRoughness)
    {
        writeNoReflection(q);
        return;
    }
    if (WaveIsFirstLane()) denoiseGroups[2] = 1u;   // jest co odszumiać (jeden zapis na grupę wątków, nie na piksel)
    const float3 pos = pixelWorldPosition(p, depth);
    const float3 V = normalize(cameraPos.xyz - pos);

    // Rozrzut z ciągu R2 (jak kierunki oświetlenia RT) - kolejne klatki równomiernie pokrywają płat odbicia.
    uint pixelSeed = pcgHash(q.x * 7919u + q.y * 104729u);
    const float2 offset = float2(random01(pixelSeed), random01(pixelSeed));
    const float2 u = frac(offset + float(rt.frame % 4096u) * float2(0.7548776662, 0.5698402910));
    const float3 R = sampleReflection(N, V, roughness, u);
    uint seed = pcgHash(q.x * 7919u + q.y * 104729u + rt.frame * 26699u);   // losowanie światła lokalnego
    rtAlphaThreshold = random01(seed);   // przezroczyste obiekty: zasłaniają z szansą = alfa (średnia w czasie)

    const RayRadiance hit = traceRadiance(pos + N * rayBias(depth), R, rt.rayLength, terrainSkipDistance(depth), 4.0,
                                          rt.hitSkyScale, true, seed);
    if (hit.distance < 0.0)
        reflectionOut[q] = float4(skyRadiance(R, roughness), roughness);
    else
        reflectionOut[q] = float4(hit.color, roughness);
}
