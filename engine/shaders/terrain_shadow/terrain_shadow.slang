// Mapa cieni dla terenu teselowanego: ta sama teselacja i ta sama wysokość (shared/object/terrain_height.slang)
// co shader terenu na ekranie, tylko pozycja liczona macierzą światła. Cień powstaje więc z dokładnie
// tej geometrii, którą widać - bez "cieni znikąd" w dolinach.

struct PushConstants
{
    column_major float4x4 model;          // macierz terenu
    column_major float4x4 lightViewProj;  // widok-projekcja światła (kaskada / światło lokalne)
    uint heightmapTextureSet;             // indeks mapy wysokości w tablicy bindless
    float scaleY;
    float tessellationFactor;             // ten sam co na ekranie
    float layerWorldSize;                 // szerokość terenu w jednostkach
    float tessellationEdgePixels;         // ta sama co na ekranie (terrainEdgeTess, długość kawałka w pikselach)
};
[[vk::push_constant]] ConstantBuffer<PushConstants> push;

import shared.frame.globals;   // UBO klatki, tablica tekstur bindless i jej sampler (wspólne dla wszystkich shaderów)
import shared.object.terrain_height;   // wysokość i teselacja - wspólne z shaderem terenu (potrzebuje cameraPos z globals)
import shared.frame.bindless;

struct VertexInput
{
    [[vk::location(0)]] float3 position : POSITION;
};

struct ControlPoint
{
    float3 position : POSITION;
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

// Cienie terenu z teselacją: ta sama geometria co na ekranie, tylko głębokość. Wierzchołek - punkt kontrolny.
ControlPoint vertexMain(VertexInput input)
{
    ControlPoint o;
    o.position = input.position;
    return o;
}

// Podział krawędzi identyczny jak na ekranie (terrainEdgeTess) - inaczej cień nie pasowałby do terenu.
PatchConstants ConstantsHS(InputPatch<ControlPoint, 3> ip)
{
    PatchConstants o;
    // Ta sama funkcja co na ekranie (shared/object/terrain_height.slang) - cień z dokładnie tej geometrii, którą widać.
    o.EdgeTessFactor[0] = terrainEdgeTess(ip[1].position, ip[2].position, push.model, textures[push.heightmapTextureSet], push.layerWorldSize, push.tessellationEdgePixels);
    o.EdgeTessFactor[1] = terrainEdgeTess(ip[2].position, ip[0].position, push.model, textures[push.heightmapTextureSet], push.layerWorldSize, push.tessellationEdgePixels);
    o.EdgeTessFactor[2] = terrainEdgeTess(ip[0].position, ip[1].position, push.model, textures[push.heightmapTextureSet], push.layerWorldSize, push.tessellationEdgePixels);
    o.InsideTessFactor = max(o.EdgeTessFactor[0], max(o.EdgeTessFactor[1], o.EdgeTessFactor[2]));
    return o;
}

[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("ConstantsHS")]
// Punkt kontrolny bez zmian.
ControlPoint hullMain(InputPatch<ControlPoint, 3> ip, uint i : SV_OutputControlPointID)
{
    ControlPoint o;
    o.position = ip[i].position;
    return o;
}

[domain("tri")]
// Wierzchołek z teselatora podniesiony do wysokości z mapy i rzutowany macierzą światła.
DomainOutput domainMain(PatchConstants pc, float3 bary : SV_DomainLocation, const OutputPatch<ControlPoint, 3> patch)
{
    float3 p = patch[0].position * bary.x + patch[1].position * bary.y + patch[2].position * bary.z;
    p.y = terrainHeightAt(textures[push.heightmapTextureSet], globalSampler, p.xz, push.layerWorldSize, push.scaleY);
    DomainOutput o;
    o.position = mul(push.lightViewProj, mul(push.model, float4(p, 1.0)));
    return o;
}

// Tylko głębokość - fragment shader nic nie zapisuje.
void fragmentMain()
{
}
