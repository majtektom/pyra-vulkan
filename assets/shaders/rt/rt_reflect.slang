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
import shared.noise;
import shared.material_data;
import shared.surface_lighting;   // ambientLight - światło nieba (te same harmoniki co deferred)
import shared.light_types;
import shared.globals;
import rt.rt_push_common;

[[vk::binding(4, 1)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> reflectionOut;  // rgb - światło z kierunku odbicia, a - chropowatość (< 0 - bez promienia)
[[vk::binding(5, 1)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> pixelGeometry;  // xyz - normalna piksela, w - głębokość (0 - tło)

static const float kMaxTracedRoughness = 0.7;   // = koniec przejścia RT -> IBL w rt_reflect_denoise.slang

// Kierunek odbicia rozrzucony wg rozkładu GGX: losujemy normalną mikrościanki H (u - dwie liczby 0..1; przy
// chropowatości 0 zawsze H = N) i odbijamy względem niej kierunek do kamery. Promień pod powierzchnię (zdarza się
// przy dużej chropowatości i patrzeniu pod kątem) zastępujemy zwykłym odbiciem.
float3 sampleReflection(float3 N, float3 V, float roughness, float2 u)
{
    const float a = max(roughness * roughness, 1e-4);
    const float a2 = a * a;
    const float cosTheta = sqrt((1.0 - u.x) / (1.0 + (a2 - 1.0) * u.x));
    const float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
    const float phi = 2.0 * PI_RT * u.y;
    const float3 t = normalize(abs(N.y) < 0.99 ? cross(N, float3(0.0, 1.0, 0.0)) : cross(N, float3(1.0, 0.0, 0.0)));
    const float3 b = cross(N, t);
    const float3 H = normalize(t * (sinTheta * cos(phi)) + b * (sinTheta * sin(phi)) + N * cosTheta);
    float3 R = reflect(-V, H);
    if (dot(R, N) <= 0.0) R = reflect(-V, N);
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
        reflectionOut[q] = float4(0.0, 0.0, 0.0, -1.0);
        return;
    }
    const float4 normalRoughness = gbufferNormalIn.Load(int3(p, 0));
    const float3 N = normalize(normalRoughness.xyz * 2.0 - 1.0);
    const float roughness = normalRoughness.w;
    pixelGeometry[q] = float4(N, depth);
    if (roughness > kMaxTracedRoughness)
    {
        reflectionOut[q] = float4(0.0, 0.0, 0.0, -1.0);
        return;
    }
    const float3 pos = pixelWorldPosition(p, depth);
    const float3 V = normalize(cameraPos.xyz - pos);

    // Rozrzut z ciągu R2 (jak kierunki oświetlenia RT) - kolejne klatki równomiernie pokrywają płat odbicia.
    uint pixelSeed = pcgHash(q.x * 7919u + q.y * 104729u);
    const float2 offset = float2(random01(pixelSeed), random01(pixelSeed));
    const float2 u = frac(offset + float(rt.frame % 4096u) * float2(0.7548776662, 0.5698402910));
    const float3 R = sampleReflection(N, V, roughness, u);
    uint seed = pcgHash(q.x * 7919u + q.y * 104729u + rt.frame * 26699u);   // losowanie światła lokalnego

    RayDesc ray;
    ray.Origin = pos + N * rayBias(depth);
    ray.Direction = R;
    ray.TMin = 0.0;
    ray.TMax = rt.rayLength;
    RayQuery<RAY_FLAG_NONE> rq;
    rq.TraceRayInline(sceneTlas, RAY_FLAG_NONE, 0xFF, ray);
    while (rq.Proceed())
    {
        if (rq.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE && acceptCurrentCandidate(rq, terrainSkipDistance(depth)))
            rq.CommitNonOpaqueTriangleHit();
    }
    if (rq.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
    {
        reflectionOut[q] = float4(skyRadiance(R, roughness), roughness);
        return;
    }

    // Trafienie: kolor i normalna punktu (jak w oświetleniu RT), potem jego światło.
    const RtInstance inst = rtInstances[rq.CommittedInstanceID()];
    const HitVertex h = fetchHit(inst, rq.CommittedPrimitiveIndex(), rq.CommittedTriangleBarycentrics());
    const float t = rq.CommittedRayT();
    float3 hitN = normalize(mul(h.normal, (float3x3)rq.CommittedWorldToObject3x4()));
    if (dot(hitN, R) > 0.0) hitN = -hitN;
    const float3 albedo = hitAlbedoOf(inst, h);
    const float3 emission = materialEmissiveFactor();   // rekord materiału ustawiony w hitAlbedoOf
    const float3 hitPos = ray.Origin + R * t;

    float3 radiance;
    if (lightingEnabled == 0u)
    {
        radiance = albedo;   // tryb bez oświetlenia: sam kolor (jak deferred)
    }
    else
    {
        // Słońce (drugi promień: czy widzi punkt) i jedno światło lokalne - rozproszone (kolor / PI).
        float3 direct = float3(0.0, 0.0, 0.0);
        if (directionalLightCount > 0u)
        {
            const LightData sun = sceneLights[0];
            const float3 L = normalize(sun.direction.xyz);
            const float NdotL = dot(hitN, L);
            if (NdotL > 0.0)
                direct = sun.color.rgb * sun.color.w * NdotL *
                         traceVisibility(hitPos + hitN * rayBias(t), L, rt.rayLength, 0.0);
        }
        direct += localLightAt(hitPos, hitN, t, seed);
        radiance = albedo * (direct / PI_RT + ambientLight(hitN) * rt.hitSkyScale) + emission;
    }
    reflectionOut[q] = float4(max(radiance, 0.0), roughness);
}
