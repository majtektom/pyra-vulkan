// Mapa cieni dla materiałów z przemieszczeniem (Material::displacementHeight): ta sama teselacja i to samo
// przesunięcie co na ekranie (shared/displacement.hlsl), tylko pozycja liczona macierzą światła. Relief rzuca więc
// prawdziwy cień - wypukłości na siebie nawzajem i na sąsiednie obiekty.
// Układ push constants = DisplacementShadowPushConstants (push_constants.h).

[[vk::push_constant]]
cbuffer PushConstants
{
    column_major float4x4 model;          // macierz obiektu
    column_major float4x4 lightViewProj;  // widok-projekcja światła (kaskada / światło lokalne)
    uint heightTextureSet;                // mapa wysokości w tablicy bindless
    // Słowa pakietu parametrów materiału (packMaterialParams) bez zmian - po dwie liczby half:
    uint displacementPacked;              // [13] wysokość reliefu, poziom środka
    uint tessellationPacked;              // [14] piksele krawędzi, maks. podział (te same co na ekranie)
    uint uvScalePacked;                   // [2] skala UV
    uint uvOffsetPacked;                  // [3] przesunięcie UV
};

// Dwie liczby half z jednego słowa (młodsze i starsze 16 bitów).
float2 unpackHalf2(uint v)
{
    return float2(f16tof32(v & 0xFFFFu), f16tof32(v >> 16));
}

#include "shared/globals.hlsl"
#include "shared/normal_matrix.hlsl"
#include "shared/displacement.hlsl"

struct VertexInput
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(3)]] float2 texCoord : TEXCOORD0;
};

struct ControlPoint
{
    float3 worldPos : POSITION;
    float3 worldNormal : NORMAL;
    float2 texCoord : TEXCOORD0;
};

struct PatchConstants
{
    float EdgeTessFactor[3] : SV_TessFactor;
    float InsideTessFactor  : SV_InsideTessFactor;
};

struct DomainOutput
{
    float4 position : SV_Position;
};

// Punkt kontrolny w świecie, UV po transformacji materiału.
ControlPoint vertexMain(VertexInput input)
{
    ControlPoint o;
    o.worldPos = mul(model, float4(input.position, 1.0)).xyz;
    o.worldNormal = normalize(mul(normalMatrix(model), input.normal));
    o.texCoord = input.texCoord * unpackHalf2(uvScalePacked) + unpackHalf2(uvOffsetPacked);
    return o;
}

// Podział krawędzi jak na ekranie, ale kShadowCoarsen razy rzadszy: mapa cieni ma mniej tekseli na metr niż ekran
// pikseli, a każda z kaskad i świateł dzieli obiekt od nowa - pełna gęstość kosztowała ok. 2 razy więcej czasu cieni
// galerii. Różnicę kształtu między obrazem a cieniem (łagodniejsze zbocza) przykrywa przesunięcie głębokości cieni.
static const float kShadowCoarsen = 2.0;

PatchConstants ConstantsHS(InputPatch<ControlPoint, 3> ip, uint patchId : SV_PrimitiveID)
{
    float2 tess = unpackHalf2(tessellationPacked);
    tess.x *= kShadowCoarsen;
    const float2 disp = unpackHalf2(displacementPacked);
    PatchConstants o;
    // Trójkąt poza mapą cieni tej kaskady / światła - odrzucony (podział 0).
    if (displacementPatchOutside(lightViewProj, ip[0].worldPos, ip[1].worldPos, ip[2].worldPos,
                                 ip[0].worldNormal, ip[1].worldNormal, ip[2].worldNormal, disp.x, disp.y))
    {
        o.EdgeTessFactor[0] = o.EdgeTessFactor[1] = o.EdgeTessFactor[2] = o.InsideTessFactor = 0.0;
        return o;
    }
    o.EdgeTessFactor[0] = displacementEdgeTess(ip[1].worldPos, ip[2].worldPos, tess.x, tess.y);
    o.EdgeTessFactor[1] = displacementEdgeTess(ip[2].worldPos, ip[0].worldPos, tess.x, tess.y);
    o.EdgeTessFactor[2] = displacementEdgeTess(ip[0].worldPos, ip[1].worldPos, tess.x, tess.y);
    o.InsideTessFactor = max(o.EdgeTessFactor[0], max(o.EdgeTessFactor[1], o.EdgeTessFactor[2]));
    return o;
}

[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("ConstantsHS")]
// Punkt kontrolny bez zmian.
ControlPoint hullMain(InputPatch<ControlPoint, 3> ip, uint i : SV_OutputControlPointID, uint patchId : SV_PrimitiveID)
{
    return ip[i];
}

[domain("tri")]
// Wierzchołek po podziale, przesunięty jak na ekranie i rzutowany macierzą światła.
DomainOutput domainMain(PatchConstants pc, float3 bary : SV_DomainLocation, const OutputPatch<ControlPoint, 3> patch)
{
    // Gładka powierzchnia z rzadkiej siatki (teselacja Phonga), potem relief wzdłuż normalnej.
    const float3 worldPos = phongTessellation(bary, patch[0].worldPos, patch[1].worldPos, patch[2].worldPos,
                                              patch[0].worldNormal, patch[1].worldNormal, patch[2].worldNormal);
    const float3 normal = normalize(patch[0].worldNormal * bary.x + patch[1].worldNormal * bary.y + patch[2].worldNormal * bary.z);
    const float2 uv = patch[0].texCoord * bary.x + patch[1].texCoord * bary.y + patch[2].texCoord * bary.z;
    const float4 factors = float4(pc.EdgeTessFactor[0], pc.EdgeTessFactor[1], pc.EdgeTessFactor[2], pc.InsideTessFactor);
    const float lod = displacementLod(heightTextureSet, bary, patch[0].texCoord, patch[1].texCoord, patch[2].texCoord, factors);
    const float2 disp = unpackHalf2(displacementPacked);
    DomainOutput o;
    o.position = mul(lightViewProj, float4(displacePoint(worldPos, normal, heightTextureSet, uv, lod, disp.x, disp.y), 1.0));
    return o;
}

// Tylko głębokość - fragment shader nic nie zapisuje.
void fragmentMain()
{
}
