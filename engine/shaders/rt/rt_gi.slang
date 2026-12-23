// =====================================================================================
// Oświetlenie RT (globalne oświetlenie, jedno odbicie), krok 1 z 4: promienie.
//
// Światło otoczenia w zwykłym renderze to "niebo z każdej strony" (ambientLight) przyciemnione przez GTAO, które
// widzi tylko to, co jest na ekranie. Tu z każdego piksela (w połowie rozdzielczości) leci jeden promień w losowym
// kierunku półsfery nad powierzchnią (rozkład cosinusowy - więcej promieni tam, skąd światło pada prostopadle):
//   * nie trafił - widzi niebo: światło nieba z tego kierunku,
//   * trafił - widzi inną powierzchnię: jej kolor oświetlony słońcem (drugi promień: czy słońce ją widzi),
//     jednym światłem lokalnym (losowanym - trzeci promień: czy to światło ją widzi), niebem i jej świeceniem. Czerwona ściana rzuca więc czerwonawe światło na podłogę, a pod dachem jest ciemno
//     także wtedy, gdy dachu nie widać na ekranie.
// Ten przebieg tylko śledzi promienie i zapisuje, co trafiły; światło liczy rt_gi_denoise.slang (mainShade), potem
// uśrednianie w czasie i rozmycie (szum jednego promienia).
// =====================================================================================

import rt.rt_common;
import rt.rt_pixel_common;
import shared.math.noise;
import shared.material.material_data;
import shared.frame.globals;
import rt.rt_push_common;
import shared.frame.scene_lights;

[[vk::binding(4, 1)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> hitAlbedo;    // rgb - kolor trafionej powierzchni, a - słońce ją widzi (0/1)
[[vk::binding(5, 1)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> hitNormal;    // xyz - jej normalna (pudło: kierunek promienia), w - odległość (< 0 - pudło)
[[vk::binding(6, 1)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> hitEmission;  // rgb - jej świecenie + odbite światła lokalne
[[vk::binding(7, 1)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> pixelGeometry; // xyz - normalna piksela, w - głębokość (0 - tło)

// Kierunek z rozkładu cosinusowego wokół normalnej N (u1, u2 - liczby losowe 0..1).
float3 cosineDirection(float3 N, float u1, float u2)
{
    const float r = sqrt(u1);
    const float phi = 2.0 * PI_RT * u2;
    const float3 t = normalize(abs(N.y) < 0.99 ? cross(N, float3(0.0, 1.0, 0.0)) : cross(N, float3(1.0, 0.0, 0.0)));
    const float3 b = cross(N, t);
    return normalize(t * (r * cos(phi)) + b * (r * sin(phi)) + N * sqrt(max(0.0, 1.0 - u1)));
}

// Jeden wątek = jeden piksel obrazu GI (połowa rozdzielczości): promień w losowym kierunku i opis tego, co trafił.
[numthreads(8, 8, 1)]
void mainTrace(uint3 id : SV_DispatchThreadID)
{
    const uint2 q = id.xy;
    if (q.x >= rt.outWidth || q.y >= rt.outHeight) return;
    // Piksel pełnej rozdzielczości: lewy górny z bloku 2 x 2 (stały - uśrednianie w czasie widzi ten sam punkt).
    const uint2 p = min(q * 2u, uint2(rt.fullWidth, rt.fullHeight) - 1u);
    const float depth = gbufferDepthIn.Load(int3(p, 0)).x;
    if (depth <= 0.0)
    {
        pixelGeometry[q] = float4(0.0, 0.0, 0.0, 0.0);
        hitNormal[q] = float4(0.0, 1.0, 0.0, -1.0);
        hitAlbedo[q] = float4(0.0, 0.0, 0.0, 0.0);
        hitEmission[q] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }
    const float3 N = normalize(gbufferNormalIn.Load(int3(p, 0)).xyz * 2.0 - 1.0);
    pixelGeometry[q] = float4(N, depth);
    const float3 pos = pixelWorldPosition(p, depth);

    // Kierunek promienia z ciągu R2 (niskiej rozbieżności): kolejne klatki dają punkty równomiernie pokrywające
    // kwadrat losowań, a nie przypadkowe (biały szum) - średnia w czasie zbiega się dużo szybciej, plamy szumu
    // znikają. Każdy piksel ma własne stałe przesunięcie ciągu (obrót Cranleya-Pattersona), żeby sąsiedzi nie
    // strzelali w tę samą stronę (to dałoby wzór zamiast szumu, którego rozmycie nie usunie).
    uint pixelSeed = pcgHash(q.x * 1973u + q.y * 9277u);
    const float2 offset = float2(random01(pixelSeed), random01(pixelSeed));
    const float2 u = frac(offset + float(rt.frame % 4096u) * float2(0.7548776662, 0.5698402910));
    const float3 dir = cosineDirection(N, u.x, u.y);
    uint seed = pcgHash(q.x * 1973u + q.y * 9277u + rt.frame * 26699u);   // losowanie światła lokalnego
    rtAlphaThreshold = random01(seed);   // przezroczyste obiekty: zasłaniają z szansą = alfa (średnia w czasie)
    const float3 origin = pos + N * rayBias(depth);

    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = dir;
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
        hitNormal[q] = float4(dir, -1.0);   // pudło - widać niebo w kierunku dir
        hitAlbedo[q] = float4(0.0, 0.0, 0.0, 0.0);
        hitEmission[q] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    // Trafienie: dane trójkąta (wierzchołki z bufora siatki po adresie) i materiału obiektu.
    const RtInstance inst = rtInstances[rq.CommittedInstanceID()];
    const HitVertex h = fetchHit(inst, rq.CommittedPrimitiveIndex(), rq.CommittedTriangleBarycentrics());
    const float t = rq.CommittedRayT();
    // Normalna do świata: odwrotna transpozycja macierzy obiektu = n * (świat -> obiekt).
    float3 hitN = normalize(mul(h.normal, (float3x3)rq.CommittedWorldToObject3x4()));
    if (dot(hitN, dir) > 0.0) hitN = -hitN;   // tylna strona (liście, kartki) - normalna w stronę promienia

    const float3 albedo = hitAlbedoOf(inst, h, 4.0);
    const float3 emission = materialEmissiveFactor();   // rekord materiału ustawiony w hitAlbedoOf

    // Czy słońce oświetla punkt trafienia (drugi promień).
    const float3 hitPos = origin + dir * t;
    float sunVisible = 0.0;
    if (directionalLightCount > 0u)
    {
        const float3 sunDir = sceneLights[0].direction.xyz;   // jednostkowy (LightData)
        if (dot(hitN, sunDir) > 0.0)
            sunVisible = traceVisibility(hitPos + hitN * rayBias(t), sunDir, rt.rayLength, 0.0);   // punkt na siatce BVH
    }
    // Światła lokalne odbite od trafionej powierzchni (matowej: kolor / PI) - dopisane do jej świecenia, bo mainShade
    // dodaje je tak samo (kolor przez światło + świecenie). Bez nich ściana oświetlona żarówką nic by nie odbijała.
    const float3 local = lightingEnabled != 0u ? localLightAt(hitPos, hitN, t, seed) : float3(0.0, 0.0, 0.0);
    hitAlbedo[q] = float4(albedo, sunVisible);
    hitNormal[q] = float4(hitN, t);
    hitEmission[q] = float4(emission + albedo * local / PI_RT, 0.0);
}
