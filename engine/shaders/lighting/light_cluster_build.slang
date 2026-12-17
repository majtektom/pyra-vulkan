import shared.lighting.light_clusters;   // układ klastrów, UBO klatki (widok, rzut) i sceneLights
import shared.lighting.light_types;
import shared.frame.globals;
import shared.frame.scene_lights;

// =====================================================================================
// Budowa list świateł klastrów (renderer_lights.cpp, na początku klatki - przed cieniami i mgłą).
//
// Jeden wątek = jeden klaster. Klaster to wycinek ostrosłupa widoku: prostokąt ekranu (1/16 x 1/9) między dwiema
// głębokościami. Opisujemy go prostopadłościanem w układzie kamery (AABB z 8 narożników) i sprawdzamy, czy kula
// zasięgu światła (range * kLightReachFactor) go dotyka: najbliższy kuli punkt prostopadłościanu nie dalej niż
// promień. Test jest "ostrożny" - prostopadłościan jest trochę większy od klastra, więc czasem światło trafi na listę
// niepotrzebnie (policzy się i da zero), ale nigdy nie zginie światło, które powinno świecić.
// =====================================================================================

// Wynik: kClusterStride liczb na klaster (liczba świateł + ich numery). Push descriptor (set 1).
[[vk::binding(0, 1)]] RWStructuredBuffer<uint> clusterOut;

// Punkt w układzie kamery na głębokości depth, w miejscu ekranu ndc (odwrotność rzutu - jak gbufferWorldPosition).
float3 viewPointAt(float2 ndc, float depth)
{
    return float3((ndc.x + proj[0][2]) / proj[0][0] * depth, (ndc.y + proj[1][2]) / proj[1][1] * depth, -depth);
}

// Jeden wątek = jeden klaster: bryła klastra z ekranu i głębokości, test każdego światła lokalnego, zapis listy.
[numthreads(64, 1, 1)]
void mainClusters(uint3 id : SV_DispatchThreadID)
{
    const uint cluster = id.x;
    if (cluster >= kClusterCount) return;
    const uint cx = cluster % kClusterX;
    const uint cy = (cluster / kClusterX) % kClusterY;
    const uint cz = cluster / (kClusterX * kClusterY);

    // Prostopadłościan klastra w układzie kamery: 4 rogi prostokąta ekranu na bliższej i dalszej głębokości.
    // Pierwszy plasterek zaczyna się przy kamerze, ostatni sięga do dalekiej płaszczyzny (dalej punkty też do niego
    // trafiają - clusterIndexAt przycina numer plasterka).
    const float nearDepth = cz == 0u ? 0.0 : clusterSliceDepth(cz);
    const float farDepth = cz + 1u == kClusterZ ? max(clusterFar, clusterSliceDepth(cz + 1u)) : clusterSliceDepth(cz + 1u);
    const float2 ndcMin = float2(cx, cy) / float2(kClusterX, kClusterY) * 2.0 - 1.0;
    const float2 ndcMax = float2(cx + 1u, cy + 1u) / float2(kClusterX, kClusterY) * 2.0 - 1.0;
    float3 boxMin = float3(1e30, 1e30, 1e30);
    float3 boxMax = -boxMin;
    [unroll] for (uint c = 0u; c < 8u; ++c)
    {
        const float2 ndc = float2((c & 1u) != 0u ? ndcMax.x : ndcMin.x, (c & 2u) != 0u ? ndcMax.y : ndcMin.y);
        const float3 p = viewPointAt(ndc, (c & 4u) != 0u ? farDepth : nearDepth);
        boxMin = min(boxMin, p);
        boxMax = max(boxMax, p);
    }

    // Światła lokalne (za kierunkowymi): kula zasięgu w układzie kamery kontra prostopadłościan.
    const uint base = cluster * kClusterStride;
    uint count = 0u;
    for (uint i = directionalLightCount; i < lightCount && count < kClusterMaxLights; ++i)
    {
        const LightData light = sceneLights[i];
        const float radius = max(light.params.z, 0.001) * kLightReachFactor;
        const float3 center = mul(view, float4(light.position.xyz, 1.0)).xyz;
        const float3 closest = clamp(center, boxMin, boxMax);
        const float3 d = center - closest;
        if (dot(d, d) <= radius * radius)
        {
            clusterOut[base + 1u + count] = i;
            ++count;
        }
    }
    clusterOut[base] = count;
}
