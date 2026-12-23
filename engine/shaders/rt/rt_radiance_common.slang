// Światło, które przychodzi promieniem odbicia: najbliższe trafienie w BVH i jego cieniowanie. Wspólne dla odbić
// powierzchni z G-Buffera (rt_reflect.slang) i odbić w wodzie (ocean.slang, reflectionRtMain).
import rt.rt_common;
import shared.material.material_data;
import shared.lighting.environment_lighting;   // ambientLight (niebo w harmonikach) - bez całego shadeSurface
import shared.lighting.light_types;
import shared.frame.globals;
import shared.frame.scene_lights;

// Co zobaczył promień.
struct RayRadiance
{
    float3 color;     // światło trafionej powierzchni w stronę początku promienia (pudło - zero)
    float distance;   // odległość trafienia; < 0 - pudło (niebo dobiera wywołujący)
};

// Czy kandydat zatrzymuje promień odbicia: jak acceptCurrentCandidate, ale teren z mapy wysokości ma dokładne
// przecięcie (terrainCrossing) zamiast samego sprawdzenia punktu siatki.
bool acceptReflectionCandidate<let Flags : uint>(RayQuery<Flags> q, float terrainSkip)
{
    const RtInstance inst = rtInstances[q.CandidateInstanceID()];
    if ((inst.flags & kFlagTerrain) != 0u)
    {
        const MaterialData m = materials[inst.materialIndex];
        if (terrainHeightmapEnabled(m))
        {
            const HitVertex h = fetchHit(inst, q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics());
            return terrainCrossing(m, q.CandidateObjectRayOrigin(), q.CandidateObjectRayDirection(),
                                   q.CandidateTriangleRayT(), h.normal) >= 0.0;
        }
    }
    return acceptCurrentCandidate(q, terrainSkip);
}

// Promień od origin w kierunku dir. Trafiona powierzchnia świeci słońcem (drugi promień: czy je widzi), światłami
// lokalnymi, światłem nieba x skyScale i własną emisją. averaged - wynik uśrednia się w czasie: wystarcza jedno losowane
// światło lokalne (seed); bez uśredniania liczą się wszystkie, żeby nie było ziarna.
// terrainSkip - patrz acceptCandidate; textureLod - rozmycie tekstur trafionej powierzchni.
RayRadiance traceRadiance(float3 origin, float3 dir, float rayLength, float terrainSkip, float textureLod, float skyScale,
                          bool averaged, inout uint seed)
{
    RayRadiance result;
    result.color = float3(0.0, 0.0, 0.0);
    result.distance = -1.0;

    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = dir;
    ray.TMin = 0.0;
    ray.TMax = rayLength;
    RayQuery<RAY_FLAG_NONE> rq;
    rq.TraceRayInline(sceneTlas, RAY_FLAG_NONE, 0xFF, ray);
    while (rq.Proceed())
    {
        if (rq.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE && acceptReflectionCandidate(rq, terrainSkip))
            rq.CommitNonOpaqueTriangleHit();
    }
    if (rq.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return result;

    const RtInstance inst = rtInstances[rq.CommittedInstanceID()];
    HitVertex h = fetchHit(inst, rq.CommittedPrimitiveIndex(), rq.CommittedTriangleBarycentrics());
    result.distance = rq.CommittedRayT();
    if ((inst.flags & kFlagTerrain) != 0u)
    {
        const MaterialData m = materials[inst.materialIndex];
        if (terrainHeightmapEnabled(m))   // z punktu rzadszej siatki na prawdziwą powierzchnię terenu
        {
            const float3 o = rq.CommittedObjectRayOrigin();
            const float3 d = rq.CommittedObjectRayDirection();
            result.distance = terrainCrossing(m, o, d, result.distance, h.normal);
            h.position = o + d * result.distance;
        }
    }
    const float3 albedo = hitAlbedoOf(inst, h, textureLod);
    if (lightingEnabled == 0u)
    {
        result.color = albedo;   // tryb bez oświetlenia: sam kolor (jak deferred)
        return result;
    }
    const float3 emission = materialEmissiveFactor();   // rekord materiału ustawiony w hitAlbedoOf
    float3 hitN = normalize(mul(hitNormalOf(inst, h), (float3x3)rq.CommittedWorldToObject3x4()));
    if (dot(hitN, dir) > 0.0) hitN = -hitN;
    const float3 hitPos = origin + dir * result.distance;

    // Słońce (drugi promień: czy widzi punkt) i światła lokalne - rozproszone (kolor / PI).
    float3 direct = float3(0.0, 0.0, 0.0);
    if (directionalLightCount > 0u)
    {
        const LightData sun = sceneLights[0];
        const float3 L = sun.direction.xyz;   // jednostkowy (LightData)
        const float NdotL = dot(hitN, L);
        if (NdotL > 0.0)
            direct = sun.color.rgb * sun.color.w * NdotL *
                     traceVisibility(hitPos + hitN * rayBias(result.distance), L, rayLength, 0.0);
    }
    if (averaged) direct += localLightAt(hitPos, hitN, result.distance, seed);
    else direct += allLocalLightsAt(hitPos, hitN, result.distance);
    result.color = max(albedo * (direct / PI_RT + ambientLight(hitN) * skyScale) + emission, 0.0);
    return result;
}
